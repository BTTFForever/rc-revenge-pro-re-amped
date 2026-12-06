// RC: the 2026 Steam Controller as a speaker (runtime/ps2_steamhap.h). Ported from Motor Mash's
// tools/mmcda/steamhap.h (same author), with a device per gamepad slot.
//
// The protocol, as documented by the open-source LiveHaptics (MIT) and SteamHapticsPlayer tools:
//   0x86 mode report [0x86, op, side, format]: op 1 off, 2 on, for sides 2 and 5 (the two pads); format 8 is 8-bit
//        mu-law at 8 kHz (the puck and wireless), 0 is 16-bit at 8 kHz (wired, 28de:1302). The controller wants about
//        200 ms after it is switched on.
//   0x88 audio report, 64 bytes: mu-law [0x88, 31, 31 left samples, 31 right samples], one every 31 / 8000 s
//        (3.875 ms); 16-bit [0x88, 30, 15 left samples (little-endian), 15 right samples from byte 33], one every
//        1.875 ms.
// SDL's driver for the controller (SDL_hidapi_steam_triton.c, 3.4.22) writes only feature reports (report id 1: lizard
// mode and the IMU mode, every 3 s) and the rumble's output report 0x80 (resent every 40 ms while a motor is on); it
// never writes 0x86 or 0x88, so nothing of its own switches the audio mode off.
#include "runtime/ps2_steamhap.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <setupapi.h>
extern "C"
{
#include <hidsdi.h>
}
#endif

namespace ps2_steamhap
{
    uint8_t muLaw(int s)
    {
        const int sign = s < 0 ? 0x80 : 0;
        if (sign)
            s = -s;
        if (s > 32635)
            s = 32635;
        s += 0x84;
        int exponent = 7;
        for (int mask = 0x4000; exponent > 0 && !(s & mask); --exponent, mask >>= 1)
        {
        }
        return static_cast<uint8_t>(~(sign | (exponent << 4) | ((s >> (exponent + 3)) & 0x0f)));
    }

    int muLawDecode(uint8_t code)
    {
        code = static_cast<uint8_t>(~code);
        const int exponent = (code >> 4) & 7, mantissa = code & 0x0f;
        const int magnitude = (((mantissa << 3) + 0x84) << exponent) - 0x84;
        return (code & 0x80) ? -magnitude : magnitude;
    }

#ifdef _WIN32
    namespace
    {
        constexpr int kSlots = 4;  // ps2_host_gamepad::kSlots
        constexpr int kVoices = 4;
        constexpr int kFade = 48;  // samples of a fade (6 ms): a loop nobody keeps
        constexpr uint64_t kIdleOffMs = 4000;
        constexpr uint64_t kKeepMs = 300;

        uint64_t nowUs()
        {
            static const auto start = std::chrono::steady_clock::now();
            return static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
        }
        uint64_t nowMs() { return nowUs() / 1000u; }

        const char *dryRun()
        {
            static const char *v = [] { const char *e = std::getenv("PS2X_STEAMHAP_DRYRUN"); return e && *e ? e : nullptr; }();
            return v;
        }
        bool logOn()
        {
            static const bool on = [] {
                const char *v = std::getenv("PS2X_STEAMHAP_LOG");
                return (v && *v && *v != '0') || dryRun();
            }();
            return on;
        }
        // 0: by the product id; 1: mu-law; 2: 16-bit.
        int formatOverride()
        {
            static const int f = [] {
                const char *v = std::getenv("PS2X_STEAMHAP_FORMAT");
                return !v ? 0 : std::strcmp(v, "ulaw") == 0 ? 1 : std::strcmp(v, "pcm16") == 0 ? 2 : 0;
            }();
            return f;
        }

        struct Voice
        {
            ClipRef clip;      // null: free
            double pos = 0, step = 1;
            float gain = 0;
            bool loop = false;
            uint32_t tag = 0;
            uint64_t keepUntil = 0; // a loop: nowMs after which it ends
            int fade = -1;          // >= 0: stopping, the samples of the fade left
            int fadeOf = kFade;     // and its length
        };

        struct Device
        {
            int slot = 0;
            std::mutex mutex; // the voices and what the slot holds
            std::condition_variable wake;
            Voice voices[kVoices];
            bool present = false; // a 2026 Steam Controller is in the slot
            uint16_t pid = 0;
            std::string path;     // SDL's device path for it ("" unknown)
            uint32_t generation = 0; // grows when the slot's controller changes: the thread reopens
            std::atomic<uint8_t> ports{0};
            std::atomic<bool> listening{false}; // present (for the game thread, without the mutex)
            std::thread thread;
            bool started = false;

            // The thread's own.
            HANDLE handle = INVALID_HANDLE_VALUE;
            HANDLE writeEvent = nullptr;
            USHORT outLen = 64;
            bool open = false, modeOn = false, pcm16 = false;
            uint16_t openPid = 0;
            uint32_t openGeneration = 0;
            uint64_t openTriedAt = 0;
            bool openTried = false;
            std::FILE *dryReports = nullptr, *dryWav = nullptr;
            uint32_t drySamples = 0;
            uint64_t reports = 0, modeOnAt = 0, streamReports = 0;
            uint64_t activeUs = 0, stretchUs = 0; // the time reports were being streamed since the mode went on
            int writeFailures = 0;
        };
        Device g_devices[kSlots];
        std::atomic<int> g_volume{100};
        std::atomic<bool> g_quit{false};
        std::mutex g_startMutex;

        void wavHeader(std::FILE *f, uint32_t samples)
        {
            const uint32_t bytes = samples * 2u, rate = 8000u, byteRate = 16000u, riff = 36u + bytes, fmtSize = 16u;
            const uint16_t pcm = 1, channels = 1, align = 2, bits = 16;
            std::fseek(f, 0, SEEK_SET);
            std::fwrite("RIFF", 1, 4, f);
            std::fwrite(&riff, 4, 1, f);
            std::fwrite("WAVEfmt ", 1, 8, f);
            std::fwrite(&fmtSize, 4, 1, f);
            std::fwrite(&pcm, 2, 1, f);
            std::fwrite(&channels, 2, 1, f);
            std::fwrite(&rate, 4, 1, f);
            std::fwrite(&byteRate, 4, 1, f);
            std::fwrite(&align, 2, 1, f);
            std::fwrite(&bits, 2, 1, f);
            std::fwrite("data", 1, 4, f);
            std::fwrite(&bytes, 4, 1, f);
            std::fseek(f, 0, SEEK_END);
            std::fflush(f);
        }

        // One 64-byte report to the controller (or the dry run's file). False: the write failed.
        bool writeReport(Device &d, const uint8_t report[64])
        {
            if (dryRun())
            {
                if (d.dryReports)
                {
                    const uint64_t t = nowUs();
                    std::fwrite(&t, 8, 1, d.dryReports);
                    std::fwrite(report, 1, 64, d.dryReports);
                }
                return true;
            }
            if (d.handle == INVALID_HANDLE_VALUE)
                return false;
            uint8_t buffer[256] = {};
            std::memcpy(buffer, report, 64);
            const DWORD length = std::min<DWORD>(sizeof(buffer), std::max<DWORD>(d.outLen, 64));
            OVERLAPPED ov{};
            ov.hEvent = d.writeEvent;
            ResetEvent(d.writeEvent);
            DWORD done = 0;
            if (WriteFile(d.handle, buffer, length, &done, &ov))
                return true;
            if (GetLastError() != ERROR_IO_PENDING)
                return false;
            // A controller that stops answering must not hold the thread (and the game's end) for ever.
            if (WaitForSingleObject(d.writeEvent, 250) != WAIT_OBJECT_0)
            {
                CancelIoEx(d.handle, &ov);
                GetOverlappedResult(d.handle, &ov, &done, TRUE);
                SetLastError(ERROR_TIMEOUT);
                return false;
            }
            return GetOverlappedResult(d.handle, &ov, &done, FALSE) != 0;
        }

        // A HID path opened for writing, shared; INVALID_HANDLE_VALUE unless it is a 2026 Steam Controller's vendor
        // interface (usage page 0xFF00 or above) with output reports.
        HANDLE openHid(const char *path, uint16_t wantPid, USHORT &outLen, uint16_t &pid)
        {
            HANDLE h = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                   OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return h;
            HIDD_ATTRIBUTES attributes{};
            attributes.Size = sizeof(attributes);
            PHIDP_PREPARSED_DATA parsed = nullptr;
            bool good = false;
            if (HidD_GetAttributes(h, &attributes) && attributes.VendorID == 0x28de && attributes.ProductID >= 0x1302 &&
                attributes.ProductID <= 0x1305 && (wantPid == 0 || attributes.ProductID == wantPid) &&
                HidD_GetPreparsedData(h, &parsed))
            {
                HIDP_CAPS caps{};
                good = HidP_GetCaps(parsed, &caps) == HIDP_STATUS_SUCCESS && caps.UsagePage >= 0xff00 &&
                       caps.OutputReportByteLength != 0;
                HidD_FreePreparsedData(parsed);
                outLen = caps.OutputReportByteLength;
                pid = attributes.ProductID;
            }
            if (!good)
            {
                CloseHandle(h);
                return INVALID_HANDLE_VALUE;
            }
            return h;
        }

        // The paths the other slots hold, so two controllers do not share one interface.
        bool pathTaken(const Device &self, const std::string &path)
        {
            for (Device &o : g_devices)
                if (&o != &self)
                {
                    std::lock_guard<std::mutex> lock(o.mutex);
                    if (o.present && !o.path.empty() && _stricmp(o.path.c_str(), path.c_str()) == 0)
                        return true;
                }
            return false;
        }

        bool openDevice(Device &d, const std::string &path, uint16_t pid)
        {
            const int force = formatOverride();
            if (dryRun())
            {
                char name[512];
                std::snprintf(name, sizeof(name), "%s-slot%d.rep", dryRun(), d.slot + 1);
                if (!d.dryReports)
                    d.dryReports = std::fopen(name, "wb");
                std::snprintf(name, sizeof(name), "%s-slot%d.wav", dryRun(), d.slot + 1);
                if (!d.dryWav)
                {
                    d.dryWav = std::fopen(name, "wb");
                    d.drySamples = 0;
                    if (d.dryWav)
                        wavHeader(d.dryWav, 0);
                }
                d.openPid = pid;
                d.pcm16 = force ? force == 2 : pid == 0x1302;
                d.open = true;
                std::fprintf(stderr, "[steamhap] slot %d: dry run, no device opened (28de:%04x, %s); reports to %s-slot%d.rep\n",
                             d.slot + 1, pid, d.pcm16 ? "16-bit" : "mu-law", dryRun(), d.slot + 1);
                return true;
            }
            const uint64_t now = nowMs();
            if (d.openTried && now - d.openTriedAt < 5000)
                return false; // again every 5 s
            d.openTried = true;
            d.openTriedAt = now;
            const char *how = "SDL's path";
            std::string found = path;
            if (!path.empty())
                d.handle = openHid(path.c_str(), pid, d.outLen, d.openPid);
            if (d.handle == INVALID_HANDLE_VALUE)
            {
                // SDL's path is not the vendor interface (or unknown): look for it among the HID interfaces. A puck
                // has one vendor interface for each controller it can hold (USB interfaces mi_02 to mi_05): the one
                // of SDL's path's USB interface is this controller's.
                how = "found among the HID interfaces";
                std::string usbInterface;
                {
                    std::string lower = path;
                    for (char &c : lower)
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (const size_t at = lower.find("&mi_"); at != std::string::npos)
                        usbInterface = lower.substr(at, 6);
                }
                GUID hid;
                HidD_GetHidGuid(&hid);
                HDEVINFO set = SetupDiGetClassDevsA(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
                if (set != INVALID_HANDLE_VALUE)
                {
                    SP_DEVICE_INTERFACE_DATA ifd{};
                    ifd.cbSize = sizeof(ifd);
                    for (DWORD i = 0; d.handle == INVALID_HANDLE_VALUE && SetupDiEnumDeviceInterfaces(set, nullptr, &hid, i, &ifd); ++i)
                    {
                        alignas(8) uint8_t buffer[1024];
                        auto *detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_A *>(buffer);
                        detail->cbSize = sizeof(*detail);
                        if (!SetupDiGetDeviceInterfaceDetailA(set, &ifd, detail, sizeof(buffer), nullptr, nullptr))
                            continue;
                        if (pathTaken(d, detail->DevicePath))
                            continue;
                        if (!usbInterface.empty())
                        {
                            std::string lower = detail->DevicePath;
                            for (char &c : lower)
                                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                            if (lower.find(usbInterface) == std::string::npos)
                                continue;
                        }
                        found = detail->DevicePath;
                        d.handle = openHid(detail->DevicePath, pid, d.outLen, d.openPid);
                    }
                    SetupDiDestroyDeviceInfoList(set);
                }
            }
            if (d.handle == INVALID_HANDLE_VALUE)
            {
                std::fprintf(stderr, "[steamhap] slot %d: no haptics interface found for the Steam Controller (28de:%04x); "
                                     "trying again in 5 s\n", d.slot + 1, pid);
                return false;
            }
            if (!d.writeEvent)
                d.writeEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
            d.pcm16 = force ? force == 2 : d.openPid == 0x1302;
            d.open = true;
            d.writeFailures = 0;
            std::fprintf(stderr, "[steamhap] slot %d: haptics interface opened (28de:%04x, %s, output reports %u bytes, %s): %s\n",
                         d.slot + 1, d.openPid, how, d.outLen, d.pcm16 ? "16-bit" : "mu-law", found.c_str());
            return true;
        }

        void setMode(Device &d, bool on, const char *why)
        {
            uint8_t r[64] = {};
            bool ok = true;
            for (int side = 2; side <= 5; side += 3)
            {
                r[0] = 0x86, r[1] = 1, r[2] = static_cast<uint8_t>(side), r[3] = 0;
                ok = writeReport(d, r) && ok;
            }
            if (on)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                for (int side = 2; side <= 5; side += 3)
                {
                    r[0] = 0x86, r[1] = 2, r[2] = static_cast<uint8_t>(side), r[3] = static_cast<uint8_t>(d.pcm16 ? 0 : 8);
                    ok = writeReport(d, r) && ok;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            if (logOn() || !ok)
            {
                if (on)
                    std::fprintf(stderr, "[steamhap] slot %d: audio mode on (%s) at %llu ms%s\n", d.slot + 1, why,
                                 static_cast<unsigned long long>(nowMs()), ok ? "" : ": a write failed");
                else
                    std::fprintf(stderr, "[steamhap] slot %d: audio mode off (%s) at %llu ms: %llu audio reports in %.2f s "
                                         "of sound (%.1f a second)%s\n", d.slot + 1, why, static_cast<unsigned long long>(nowMs()),
                                 static_cast<unsigned long long>(d.streamReports), (d.activeUs + d.stretchUs) / 1e6,
                                 d.activeUs + d.stretchUs ? d.streamReports * 1e6 / (d.activeUs + d.stretchUs) : 0.0,
                                 ok ? "" : ": a write failed");
            }
            if (on)
                d.modeOnAt = nowMs(), d.streamReports = 0, d.activeUs = d.stretchUs = 0;
            d.modeOn = on;
            if (!on && d.dryWav)
                wavHeader(d.dryWav, d.drySamples);
            if (d.dryReports)
                std::fflush(d.dryReports);
        }

        void closeDevice(Device &d, bool stillThere, const char *why)
        {
            if (d.open && d.modeOn && stillThere)
                setMode(d, false, why);
            d.modeOn = false;
            if (d.handle != INVALID_HANDLE_VALUE)
            {
                CloseHandle(d.handle);
                d.handle = INVALID_HANDLE_VALUE;
                std::fprintf(stderr, "[steamhap] slot %d: haptics interface closed (%s)\n", d.slot + 1, why);
            }
            else if (d.open && logOn())
                std::fprintf(stderr, "[steamhap] slot %d: closed (%s)\n", d.slot + 1, why);
            if (d.dryWav)
                wavHeader(d.dryWav, d.drySamples);
            d.open = false;
            d.openTried = false;
        }

        // The next sample of a voice at 8 kHz: the clip stepped through at its rate, the samples a step covers averaged
        // (a sound played faster than 8 kHz would otherwise fold its high notes down into the pads' range).
        float voiceSample(Voice &v, uint64_t now)
        {
            const Clip &c = *v.clip;
            const int n = static_cast<int>(c.pcm.size());
            if (v.loop && v.fade < 0 && now > v.keepUntil)
                v.fade = v.fadeOf = kFade;
            if (v.pos >= n)
            {
                if (!v.loop || n <= 0)
                {
                    v.clip.reset();
                    return 0.0f;
                }
                const int start = c.loopStart > 0 && c.loopStart < n ? c.loopStart : 0;
                const double span = n - start;
                while (v.pos >= n)
                    v.pos -= span;
            }
            const int first = static_cast<int>(v.pos);
            float value;
            if (v.step <= 1.0)
            {
                const int next = first + 1 < n ? first + 1 : first;
                const float k = static_cast<float>(v.pos - first);
                value = c.pcm[first] + (c.pcm[next] - c.pcm[first]) * k;
            }
            else
            {
                const int last = std::min(n, std::max(first + 1, static_cast<int>(v.pos + v.step)));
                int sum = 0;
                for (int i = first; i < last; ++i)
                    sum += c.pcm[i];
                value = static_cast<float>(sum) / static_cast<float>(last - first);
            }
            v.pos += v.step;
            value *= v.gain;
            if (v.fade >= 0)
            {
                value *= static_cast<float>(v.fade) / static_cast<float>(v.fadeOf);
                if (--v.fade < 0)
                    v.clip.reset();
            }
            return value;
        }

        void run(Device &d)
        {
            HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                                                  TIMER_ALL_ACCESS);
            const auto nap = [&](double seconds) {
                if (seconds <= 0)
                    return;
                LARGE_INTEGER due;
                due.QuadPart = -static_cast<LONGLONG>(seconds * 1e7);
                if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(timer, 50);
                else
                    Sleep(1);
            };
            uint64_t streamStart = 0, packets = 0, lastAudio = 0;
            for (;;)
            {
                bool present, any = false;
                std::string path;
                uint16_t pid;
                uint32_t generation;
                {
                    std::unique_lock<std::mutex> lock(d.mutex);
                    present = d.present;
                    path = d.path;
                    pid = d.pid;
                    generation = d.generation;
                    // A voice at no volume (a loop the game holds silent: the engine before the start, any loop while
                    // paused) waits where it is and does not keep the pads in audio mode; a loop nobody keeps ends.
                    const uint64_t now = nowMs();
                    for (Voice &v : d.voices)
                    {
                        if (v.clip && v.loop && v.fade < 0 && v.gain <= 0.0005f && now > v.keepUntil)
                            v.clip.reset();
                        any = any || (v.clip && (v.gain > 0.0005f || v.fade >= 0));
                    }
                    const bool quit = g_quit.load();
                    const int volume = g_volume.load();
                    if (quit || !present || volume <= 0 || (d.open && generation != d.openGeneration))
                    {
                        for (Voice &v : d.voices)
                            v.clip.reset();
                        lock.unlock();
                        if (d.open)
                            closeDevice(d, present && generation == d.openGeneration,
                                        quit ? "the game's end" : !present ? "the controller left the slot"
                                             : volume <= 0 ? "speaker off" : "another controller in the slot");
                        if (quit)
                            break;
                        lock.lock();
                        if (!g_quit.load() && (!d.present || g_volume.load() <= 0))
                            d.wake.wait_for(lock, std::chrono::milliseconds(200));
                        packets = 0;
                        continue;
                    }
                    if (!any)
                    {
                        const bool idleOff = d.modeOn && nowMs() - lastAudio >= kIdleOffMs;
                        if (!idleOff)
                            d.wake.wait_for(lock, std::chrono::milliseconds(10));
                        lock.unlock();
                        if (idleOff)
                            setMode(d, false, "4 s of silence");
                        packets = 0;
                        continue;
                    }
                }
                if (!d.open)
                {
                    d.openGeneration = generation;
                    if (!openDevice(d, path, pid))
                    {
                        // Nothing to play on: the sounds asked for now are dropped, not played late.
                        std::lock_guard<std::mutex> lock(d.mutex);
                        for (Voice &v : d.voices)
                            v.clip.reset();
                        continue;
                    }
                }
                if (!d.modeOn)
                {
                    setMode(d, true, "a sound");
                    packets = 0;
                }
                const int per = d.pcm16 ? 15 : 31;
                const double period = per / 8000.0;
                if (packets == 0)
                {
                    d.activeUs += d.stretchUs;
                    d.stretchUs = 0;
                    streamStart = nowUs();
                }
                uint8_t r[64] = {};
                int16_t mixed[31];
                r[0] = 0x88;
                r[1] = static_cast<uint8_t>(d.pcm16 ? 30 : 31);
                {
                    std::lock_guard<std::mutex> lock(d.mutex);
                    const uint64_t now = nowMs();
                    const float volume = g_volume.load() / 100.0f;
                    for (int i = 0; i < per; ++i)
                    {
                        float sum = 0.0f;
                        for (Voice &v : d.voices)
                            if (v.clip && (v.gain > 0.0005f || v.fade >= 0))
                                sum += voiceSample(v, now);
                        const int s = static_cast<int>(std::clamp(sum * volume, -32768.0f, 32767.0f));
                        mixed[i] = static_cast<int16_t>(s);
                        if (d.pcm16)
                        {
                            r[2 + i * 2] = r[33 + i * 2] = static_cast<uint8_t>(s);
                            r[3 + i * 2] = r[34 + i * 2] = static_cast<uint8_t>(s >> 8);
                        }
                        else
                            r[2 + i] = r[33 + i] = muLaw(s);
                    }
                }
                if (!writeReport(d, r))
                {
                    if (d.writeFailures++ < 5)
                        std::fprintf(stderr, "[steamhap] slot %d: audio write failed (error %lu)\n", d.slot + 1, GetLastError());
                    d.modeOn = false;
                    closeDevice(d, false, "a write failed");
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    continue;
                }
                if (d.dryWav)
                {
                    std::fwrite(mixed, 2, static_cast<size_t>(per), d.dryWav);
                    d.drySamples += static_cast<uint32_t>(per);
                }
                ++d.reports;
                ++d.streamReports;
                ++packets;
                lastAudio = nowMs();
                // Paced by the clock: the next report is due packets * period after the stream began. Far behind (the
                // thread was held up): start counting again rather than send a burst.
                for (;;)
                {
                    const double elapsed = (nowUs() - streamStart) / 1e6, due = packets * period;
                    if (elapsed >= due)
                    {
                        d.stretchUs = static_cast<uint64_t>(due * 1e6);
                        if (elapsed - due > 0.1)
                            packets = 0;
                        break;
                    }
                    nap(due - elapsed > 0.0015 ? due - elapsed - 0.0005 : 0.0);
                    if (due - elapsed <= 0.0015)
                        std::this_thread::yield();
                }
            }
            if (timer)
                CloseHandle(timer);
            if (d.dryReports)
                std::fclose(d.dryReports), d.dryReports = nullptr;
            if (d.dryWav)
                std::fclose(d.dryWav), d.dryWav = nullptr;
        }

        void start(Device &d)
        {
            std::lock_guard<std::mutex> lock(g_startMutex);
            if (d.started || g_quit.load())
                return;
            d.started = true;
            d.slot = static_cast<int>(&d - g_devices);
            d.thread = std::thread([&d] { run(d); });
        }
    }

    void setVolume(int percent)
    {
        percent = std::clamp(percent, 0, 100);
        if (g_volume.exchange(percent) != percent)
            for (Device &d : g_devices)
                d.wake.notify_all();
    }

    bool listening(unsigned portMask)
    {
        if (g_volume.load(std::memory_order_relaxed) <= 0)
            return false;
        for (const Device &d : g_devices)
            if (d.listening.load(std::memory_order_relaxed) && (d.ports.load(std::memory_order_relaxed) & portMask))
                return true;
        return false;
    }

    void play(unsigned portMask, ClipRef clip, double hz, float gain, uint32_t tag, bool loop, const char *reason)
    {
        if (!clip || clip->pcm.empty() || g_volume.load() <= 0 || hz <= 0 || g_quit.load())
            return;
        for (Device &d : g_devices)
        {
            if (!d.listening.load() || !(d.ports.load() & portMask))
                continue;
            start(d);
            {
                std::lock_guard<std::mutex> lock(d.mutex);
                // A free voice, else the one nearest its end (a loop counts as far from it).
                int pick = 0;
                double least = 1e30;
                for (int i = 0; i < kVoices; ++i)
                {
                    const Voice &v = d.voices[i];
                    if (!v.clip)
                    {
                        pick = i;
                        break;
                    }
                    const double left = v.fade >= 0 ? 0.0 : v.loop ? 1e9 : (v.clip->pcm.size() - v.pos) / v.step;
                    if (left < least)
                        least = left, pick = i;
                }
                Voice &v = d.voices[pick];
                v.clip = clip;
                v.pos = 0;
                v.step = hz / 8000.0;
                v.gain = gain;
                v.loop = loop;
                v.tag = tag;
                v.keepUntil = nowMs() + kKeepMs;
                v.fade = -1;
                v.fadeOf = kFade;
            }
            d.wake.notify_all();
            if (logOn())
                std::fprintf(stderr, "[steamhap] slot %d: play %s (tag %x, %zu samples at %.0f Hz, %.2f s, gain %.2f%s) at %llu ms\n",
                             d.slot + 1, reason ? reason : "", tag, clip->pcm.size(), hz, clip->pcm.size() / hz, gain,
                             loop ? ", loop" : "", static_cast<unsigned long long>(nowMs()));
        }
    }

    void keep(uint32_t tag, double hz, float gain)
    {
        const uint64_t until = nowMs() + kKeepMs;
        for (Device &d : g_devices)
        {
            if (!d.started)
                continue;
            std::lock_guard<std::mutex> lock(d.mutex);
            for (Voice &v : d.voices)
                if (v.clip && v.loop && v.tag == tag && v.fade < 0)
                {
                    v.keepUntil = until;
                    if (hz > 0)
                        v.step = hz / 8000.0;
                    v.gain = gain;
                }
        }
    }

    void stop(uint32_t tag, uint32_t fadeMs)
    {
        const int samples = std::max(1, static_cast<int>(fadeMs * 8u));
        for (Device &d : g_devices)
        {
            if (!d.started)
                continue;
            std::lock_guard<std::mutex> lock(d.mutex);
            for (Voice &v : d.voices)
                if (v.clip && v.tag == tag && v.fade < 0)
                    v.fade = v.fadeOf = samples;
        }
    }

    void setSlot(int slot, bool steamController, uint16_t productId, const char *path, uint8_t ports)
    {
        if (slot < 0 || slot >= kSlots)
            return;
        Device &d = g_devices[slot];
        static const uint8_t testPorts = [] {
            const char *v = std::getenv("PS2X_STEAMHAP_TEST_PORTS");
            return static_cast<uint8_t>(v ? std::atoi(v) & 3 : 0);
        }();
        d.ports.store(static_cast<uint8_t>(ports | (steamController ? testPorts : 0)), std::memory_order_relaxed);
        // The dry run takes any 2026 Steam Controller (a virtual pad has no path); a real one needs no path either
        // (the interface is looked for), but must not be a virtual pad: those have no path and no device.
        const bool usable = steamController && (dryRun() || (path && *path));
        const std::string p = usable && path ? path : "";
        if (d.listening.load(std::memory_order_relaxed) == usable && (!usable || (d.pid == productId && d.path == p)))
            return;
        {
            std::lock_guard<std::mutex> lock(d.mutex);
            d.present = usable;
            d.pid = productId;
            d.path = p;
            ++d.generation;
        }
        d.listening.store(usable);
        d.wake.notify_all();
        if (logOn())
            std::fprintf(stderr, "[steamhap] slot %d: %s\n", slot + 1,
                         usable ? "a Steam Controller: its pads can play the game's sounds" : "no Steam Controller");
    }

    void shutdown()
    {
        g_quit.store(true);
        for (Device &d : g_devices)
        {
            d.wake.notify_all();
            std::lock_guard<std::mutex> lock(g_startMutex);
            if (d.started && d.thread.joinable())
                d.thread.join();
        }
    }
#else
    void setVolume(int) {}
    bool listening(unsigned) { return false; }
    void play(unsigned, ClipRef, double, float, uint32_t, bool, const char *) {}
    void keep(uint32_t, double, float) {}
    void stop(uint32_t, uint32_t) {}
    void setSlot(int, bool, uint16_t, const char *, uint8_t) {}
    void shutdown() {}
#endif
}
