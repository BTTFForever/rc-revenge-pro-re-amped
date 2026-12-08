// audio_latency (AUDIO_DESIGN.md 4.2, NOTES.md "Native sound batch 7"): the game's sound latency up to the output
// device, measured from outside the game.
//
//   audio_latency record <out.wav> <out.idx> [--seconds N] [--stop-file F]
//       Records what the Windows mixer sends to the default playback device (a WASAPI loopback capture, shared mode:
//       it only listens; no device, volume or mode is changed and nothing is played) until N seconds have passed
//       (default 120) or the file F exists. out.wav: the first two channels as 32-bit float. out.idx: a line per
//       capture packet, "<first frame> <frames> <QPC time of the first frame, 100 ns units> <flags>".
//   audio_latency analyze <rec.wav> <rec.idx> <session.log> [--csv out.csv] [--threshold 0.25] [--window-ms 400]
//       Reads the game's "[mark]" lines (RC_AUDIO_MARK: the QueryPerformanceCounter time of each mark's key-on call,
//       and where each path saw its first sample), finds each mark's onset in the recording and prints, per stage,
//       the median, the 90th percentile and the largest delay in milliseconds.
//
// The onset of a mark is the first sample, from 5 ms before its call, whose level passes `threshold` times the largest
// level in the window after the call. A mark is left out when the 20 ms before its call are not quiet (another sound
// is playing: run the marks alone, the default) or when nothing is found. The part after the endpoint buffer (the
// driver, the DAC, the speakers) is the same for every path and is not measured.
//
// Build: cmake --build build-decomp --target audio_latency (Windows only).

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace
{
    struct Packet
    {
        long long first = 0;   // the first frame's index in the WAV
        long long frames = 0;
        long long qpc100 = 0;  // its time, 100 ns units of the performance counter
        unsigned flags = 0;
    };

    void put32(std::FILE *f, uint32_t v) { std::fwrite(&v, 4, 1, f); }
    void put16(std::FILE *f, uint16_t v) { std::fwrite(&v, 2, 1, f); }

    void writeHeader(std::FILE *f, uint32_t rate, uint32_t dataBytes)
    {
        std::fseek(f, 0, SEEK_SET);
        std::fwrite("RIFF", 1, 4, f);
        put32(f, dataBytes + 36u);
        std::fwrite("WAVEfmt ", 1, 8, f);
        put32(f, 16u);
        put16(f, 3u); // IEEE float
        put16(f, 2u);
        put32(f, rate);
        put32(f, rate * 8u);
        put16(f, 8u);
        put16(f, 32u);
        std::fwrite("data", 1, 4, f);
        put32(f, dataBytes);
    }

    int fail(const char *what, HRESULT hr)
    {
        std::fprintf(stderr, "audio_latency: %s failed (0x%08lx)\n", what, static_cast<unsigned long>(hr));
        return 1;
    }

    int record(const char *wavPath, const char *idxPath, double seconds, const char *stopFile)
    {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(hr))
            return fail("CoInitializeEx", hr);
        IMMDeviceEnumerator *enumerator = nullptr;
        hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                              reinterpret_cast<void **>(&enumerator));
        if (FAILED(hr))
            return fail("MMDeviceEnumerator", hr);
        IMMDevice *device = nullptr;
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (FAILED(hr))
            return fail("GetDefaultAudioEndpoint", hr);
        IAudioClient *client = nullptr;
        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&client));
        if (FAILED(hr))
            return fail("Activate", hr);
        WAVEFORMATEX *format = nullptr;
        hr = client->GetMixFormat(&format);
        if (FAILED(hr))
            return fail("GetMixFormat", hr);
        bool isFloat = format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        {
            // SubFormat's first field: 3 for IEEE float, 1 for PCM.
            const auto *extensible = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(format);
            isFloat = extensible->SubFormat.Data1 == 3u;
        }
        const unsigned channels = format->nChannels, bits = format->wBitsPerSample, rate = format->nSamplesPerSec;
        if (!((isFloat && bits == 32u) || (!isFloat && (bits == 16u || bits == 32u))) || channels < 1u)
        {
            std::fprintf(stderr, "audio_latency: mix format not handled (%u bits, float %d, %u channels)\n", bits, isFloat, channels);
            return 1;
        }
        // Shared mode, loopback: a capture of the endpoint's mix. 0.5 s of buffer; the endpoint itself is untouched.
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 5000000, 0, format, nullptr);
        if (FAILED(hr))
            return fail("IAudioClient::Initialize (loopback)", hr);
        IAudioCaptureClient *capture = nullptr;
        hr = client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void **>(&capture));
        if (FAILED(hr))
            return fail("GetService", hr);
        REFERENCE_TIME defaultPeriod = 0, minimumPeriod = 0;
        client->GetDevicePeriod(&defaultPeriod, &minimumPeriod);

        std::FILE *wav = std::fopen(wavPath, "wb");
        std::FILE *idx = std::fopen(idxPath, "wb");
        if (!wav || !idx)
        {
            std::fprintf(stderr, "audio_latency: cannot write %s or %s\n", wavPath, idxPath);
            return 1;
        }
        writeHeader(wav, rate, 0u);
        LARGE_INTEGER frequency, start, now;
        QueryPerformanceFrequency(&frequency);
        std::fprintf(idx, "# rate %u channels %u bits %u float %d device_period_100ns %lld minimum %lld qpc_frequency %lld\n",
                     rate, channels, bits, isFloat ? 1 : 0, static_cast<long long>(defaultPeriod),
                     static_cast<long long>(minimumPeriod), static_cast<long long>(frequency.QuadPart));
        std::fprintf(stderr, "audio_latency: recording the default playback device's mix: %u Hz, %u channels, %u bits%s, "
                             "device period %.2f ms (minimum %.2f)\n",
                     rate, channels, bits, isFloat ? " float" : "", defaultPeriod / 1e4, minimumPeriod / 1e4);
        hr = client->Start();
        if (FAILED(hr))
            return fail("Start", hr);
        QueryPerformanceCounter(&start);
        long long total = 0;
        std::vector<float> out;
        for (;;)
        {
            Sleep(2);
            UINT32 next = 0;
            while (SUCCEEDED(capture->GetNextPacketSize(&next)) && next != 0u)
            {
                BYTE *data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                UINT64 position = 0, qpc = 0;
                hr = capture->GetBuffer(&data, &frames, &flags, &position, &qpc);
                if (FAILED(hr))
                    break;
                out.assign(static_cast<size_t>(frames) * 2u, 0.0f);
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0u)
                    for (UINT32 f = 0; f < frames; ++f)
                        for (unsigned c = 0; c < 2u; ++c)
                        {
                            const unsigned source = c < channels ? c : 0u;
                            const BYTE *p = data + (static_cast<size_t>(f) * channels + source) * (bits / 8u);
                            float v;
                            if (isFloat)
                                std::memcpy(&v, p, 4);
                            else if (bits == 16u)
                            {
                                int16_t s;
                                std::memcpy(&s, p, 2);
                                v = s / 32768.0f;
                            }
                            else
                            {
                                int32_t s;
                                std::memcpy(&s, p, 4);
                                v = static_cast<float>(s / 2147483648.0);
                            }
                            out[static_cast<size_t>(f) * 2u + c] = v;
                        }
                std::fwrite(out.data(), sizeof(float), out.size(), wav);
                std::fprintf(idx, "%lld %u %llu %lu\n", total, frames, static_cast<unsigned long long>(qpc),
                             static_cast<unsigned long>(flags));
                total += frames;
                capture->ReleaseBuffer(frames);
            }
            QueryPerformanceCounter(&now);
            if (static_cast<double>(now.QuadPart - start.QuadPart) / frequency.QuadPart >= seconds)
                break;
            if (stopFile && GetFileAttributesA(stopFile) != INVALID_FILE_ATTRIBUTES)
                break;
        }
        client->Stop();
        writeHeader(wav, rate, static_cast<uint32_t>(std::min<long long>(total * 8, 0xFFFFFF00ll)));
        std::fclose(wav);
        std::fclose(idx);
        std::fprintf(stderr, "audio_latency: %lld frames (%.1f s) recorded\n", total, static_cast<double>(total) / rate);
        capture->Release();
        client->Release();
        device->Release();
        enumerator->Release();
        CoTaskMemFree(format);
        CoUninitialize();
        return 0;
    }

    // ---- analysis

    struct Mark
    {
        bool call = false;
        long long qpc = 0, done = 0, frequency = 0;
        int frame = 0;
        bool handover = false; // native
        long long handoverQpc = 0;
        long long offset = 0, put = 0, queued = 0, asked = 0, period = 0, lead = 0;
        bool ring = false, out = false; // emulated
        long long ringQpc = 0, ringOffset = 0, ringQueued = 0, outQpc = 0, outOffset = 0;
        int primed = 1;
    };

    bool field(const char *line, const char *name, long long &value)
    {
        const std::string key = std::string(" ") + name + "=";
        const char *at = std::strstr(line, key.c_str());
        if (!at)
            return false;
        value = std::strtoll(at + key.size(), nullptr, 10);
        return true;
    }

    struct Column
    {
        const char *name;
        std::vector<double> values;
    };

    void printColumn(const Column &column)
    {
        if (column.values.empty())
            return;
        std::vector<double> v = column.values;
        std::sort(v.begin(), v.end());
        const auto at = [&v](double q) {
            const double position = q * static_cast<double>(v.size() - 1u);
            const size_t low = static_cast<size_t>(position);
            const size_t high = std::min(low + 1u, v.size() - 1u);
            return v[low] + (v[high] - v[low]) * (position - static_cast<double>(low));
        };
        double sum = 0.0;
        for (const double x : v)
            sum += x;
        std::printf("  %-44s n=%-4zu median %7.2f  90th %7.2f  max %7.2f  min %7.2f  mean %7.2f ms\n", column.name, v.size(),
                    at(0.5), at(0.9), v.back(), v.front(), sum / static_cast<double>(v.size()));
    }

    int analyze(const char *wavPath, const char *idxPath, const char *logPath, const char *csvPath, double threshold,
                double windowMs)
    {
        // The recording.
        std::FILE *wav = std::fopen(wavPath, "rb");
        if (!wav)
        {
            std::fprintf(stderr, "audio_latency: cannot read %s\n", wavPath);
            return 1;
        }
        uint8_t header[44];
        if (std::fread(header, 1, 44, wav) != 44u)
            return 1;
        uint32_t rate;
        std::memcpy(&rate, header + 24, 4);
        std::vector<float> level; // per frame: the larger of |left| and |right|
        {
            std::vector<float> buffer(1u << 16);
            size_t got;
            while ((got = std::fread(buffer.data(), sizeof(float), buffer.size(), wav)) != 0u)
                for (size_t i = 0; i + 1u < got; i += 2u)
                    level.push_back(std::max(std::fabs(buffer[i]), std::fabs(buffer[i + 1u])));
            std::fclose(wav);
        }
        std::vector<Packet> packets;
        {
            std::FILE *idx = std::fopen(idxPath, "rb");
            if (!idx)
            {
                std::fprintf(stderr, "audio_latency: cannot read %s\n", idxPath);
                return 1;
            }
            char line[512];
            while (std::fgets(line, sizeof(line), idx))
            {
                if (line[0] == '#')
                    continue;
                Packet p;
                unsigned long long qpc = 0;
                if (std::sscanf(line, "%lld %lld %llu %u", &p.first, &p.frames, &qpc, &p.flags) == 4)
                {
                    p.qpc100 = static_cast<long long>(qpc);
                    packets.push_back(p);
                }
            }
            std::fclose(idx);
        }
        if (packets.empty() || level.empty())
        {
            std::fprintf(stderr, "audio_latency: the recording is empty\n");
            return 1;
        }
        // A frame's time: its packet's time plus its place in the packet. The packet times of one unbroken stretch
        // lie on a line (the device's clock); how far single packets are off it is printed as the jitter.
        const double framePeriod100 = 1e7 / rate;
        const auto frameTime = [&](long long frame) {
            auto it = std::upper_bound(packets.begin(), packets.end(), frame,
                                       [](long long f, const Packet &p) { return f < p.first; });
            const Packet &p = it == packets.begin() ? packets.front() : *(it - 1);
            return static_cast<double>(p.qpc100) + static_cast<double>(frame - p.first) * framePeriod100;
        };
        const auto timeFrame = [&](double qpc100) {
            auto it = std::upper_bound(packets.begin(), packets.end(), qpc100,
                                       [](double t, const Packet &p) { return t < static_cast<double>(p.qpc100); });
            const Packet &p = it == packets.begin() ? packets.front() : *(it - 1);
            return p.first + static_cast<long long>(std::floor((qpc100 - static_cast<double>(p.qpc100)) / framePeriod100));
        };
        {
            std::vector<double> off;
            size_t breaks = 0;
            for (size_t i = 1; i < packets.size(); ++i)
            {
                const double expected = static_cast<double>(packets[i - 1u].qpc100) +
                                        static_cast<double>(packets[i - 1u].frames) * framePeriod100;
                const double d = (static_cast<double>(packets[i].qpc100) - expected) / 1e4;
                if (std::fabs(d) > 5.0 || (packets[i].flags & 1u) != 0u)
                    ++breaks;
                else
                    off.push_back(std::fabs(d));
            }
            std::sort(off.begin(), off.end());
            std::printf("recording: %.1f s at %u Hz, %zu packets, %zu breaks; packet time against the one before: median "
                        "%.3f ms, 99th %.3f ms off\n",
                        static_cast<double>(level.size()) / rate, rate, packets.size(), breaks,
                        off.empty() ? 0.0 : off[off.size() / 2u], off.empty() ? 0.0 : off[off.size() * 99u / 100u]);
        }

        // The marks.
        std::map<int, Mark> marks;
        {
            std::FILE *log = std::fopen(logPath, "rb");
            if (!log)
            {
                std::fprintf(stderr, "audio_latency: cannot read %s\n", logPath);
                return 1;
            }
            char line[2048];
            while (std::fgets(line, sizeof(line), log))
            {
                const char *at = std::strstr(line, "[mark] n=");
                if (!at)
                    continue;
                const int n = std::atoi(at + 9);
                Mark &m = marks[n];
                long long v = 0;
                if (std::strstr(at, " native-handover "))
                {
                    m.handover = field(at, "qpc", m.handoverQpc) && field(at, "offset", m.offset) &&
                                 field(at, "frames", m.put) && field(at, "queued", m.queued) && field(at, "asked", m.asked);
                    field(at, "period", m.period);
                    field(at, "lead", m.lead);
                }
                else if (std::strstr(at, " emu-ring "))
                {
                    m.ring = field(at, "qpc", m.ringQpc) && field(at, "offset", m.ringOffset) && field(at, "ring", m.ringQueued);
                    if (field(at, "primed", v))
                        m.primed = static_cast<int>(v);
                }
                else if (std::strstr(at, " emu-out "))
                    m.out = field(at, "qpc", m.outQpc) && field(at, "offset", m.outOffset);
                else if (field(at, "frame", v))
                {
                    m.frame = static_cast<int>(v);
                    m.call = field(at, "qpc", m.qpc) && field(at, "done", m.done) && field(at, "freq", m.frequency);
                }
            }
            std::fclose(log);
        }

        std::FILE *csv = csvPath ? std::fopen(csvPath, "wb") : nullptr;
        if (csv)
            std::fprintf(csv, "n,frame,call_to_onset_ms,rpc_ms,call_to_handover_ms,queue_ahead_ms,handover_to_onset_ms,"
                              "call_to_ring_ms,ring_ahead_ms,ring_to_out_ms,out_to_onset_ms,peak\n");
        Column total{"mark call to loopback onset"}, rpc{"the key-on RPC itself"},
            toHandover{"native: call to handover to SDL"}, ahead{"native: queued in SDL ahead of the mark"},
            afterHandover{"native: handover to loopback onset"}, toRing{"emu: call to the ring (SPU2 chunk)"},
            ringAhead{"emu: queued in the ring ahead of the mark"}, ringToOut{"emu: in the ring until the stream takes it"},
            afterOut{"emu: stream callback to loopback onset"};
        size_t noisy = 0, missing = 0, outside = 0, calls = 0;
        const long long window = static_cast<long long>(windowMs * rate / 1000.0);
        const long long before = static_cast<long long>(0.005 * rate), quiet = static_cast<long long>(0.020 * rate);
        std::vector<double> peaks;
        for (auto &[n, m] : marks)
        {
            if (!m.call || m.frequency <= 0)
                continue;
            ++calls;
            const double ticks = 1e7 / static_cast<double>(m.frequency); // QPC ticks to 100 ns
            const double call = static_cast<double>(m.qpc) * ticks;
            if (call < static_cast<double>(packets.front().qpc100) + 3e5 ||
                call > frameTime(static_cast<long long>(level.size()) - 1) - windowMs * 1e4)
            {
                ++outside;
                continue;
            }
            const long long at = timeFrame(call);
            if (at - quiet < 0 || at + window >= static_cast<long long>(level.size()))
            {
                ++outside;
                continue;
            }
            float peak = 0.0f;
            for (long long f = at; f < at + window; ++f)
                peak = std::max(peak, level[static_cast<size_t>(f)]);
            if (peak < 1e-4f)
            {
                ++missing;
                continue;
            }
            const float limit = static_cast<float>(threshold) * peak;
            float lead = 0.0f;
            for (long long f = at - quiet; f < at - before; ++f)
                lead = std::max(lead, level[static_cast<size_t>(f)]);
            if (lead >= limit)
            {
                ++noisy;
                continue;
            }
            long long onset = -1;
            for (long long f = at - before; f < at + window; ++f)
                if (level[static_cast<size_t>(f)] >= limit)
                {
                    onset = f;
                    break;
                }
            if (onset < 0)
            {
                ++missing;
                continue;
            }
            peaks.push_back(peak);
            const double onsetTime = frameTime(onset);
            const double totalMs = (onsetTime - call) / 1e4;
            total.values.push_back(totalMs);
            const double rpcMs = static_cast<double>(m.done - m.qpc) * ticks / 1e4;
            rpc.values.push_back(rpcMs);
            double handoverMs = NAN, aheadMs = NAN, afterMs = NAN, ringMs = NAN, ringAheadMs = NAN, ringOutMs = NAN, outMs = NAN;
            if (m.handover)
            {
                handoverMs = (static_cast<double>(m.handoverQpc) * ticks - call) / 1e4;
                aheadMs = static_cast<double>(m.queued + m.offset) * 1000.0 / 48000.0;
                afterMs = (onsetTime - static_cast<double>(m.handoverQpc) * ticks) / 1e4;
                toHandover.values.push_back(handoverMs);
                ahead.values.push_back(aheadMs);
                afterHandover.values.push_back(afterMs);
            }
            if (m.ring)
            {
                ringMs = (static_cast<double>(m.ringQpc) * ticks - call) / 1e4;
                ringAheadMs = static_cast<double>(m.ringQueued + m.ringOffset) * 1000.0 / 48000.0;
                toRing.values.push_back(ringMs);
                ringAhead.values.push_back(ringAheadMs);
                if (m.out)
                {
                    ringOutMs = static_cast<double>(m.outQpc - m.ringQpc) * ticks / 1e4;
                    outMs = (onsetTime - static_cast<double>(m.outQpc) * ticks) / 1e4;
                    ringToOut.values.push_back(ringOutMs);
                    afterOut.values.push_back(outMs);
                }
            }
            if (csv)
                std::fprintf(csv, "%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.5f\n", n, m.frame, totalMs, rpcMs,
                             handoverMs, aheadMs, afterMs, ringMs, ringAheadMs, ringOutMs, outMs, peak);
        }
        if (csv)
            std::fclose(csv);
        std::sort(peaks.begin(), peaks.end());
        std::printf("marks: %zu called, %zu measured; left out: %zu outside the recording, %zu not quiet before, %zu not "
                    "found; peak level median %.4f (%.1f dBFS)\n",
                    calls, total.values.size(), outside, noisy, missing, peaks.empty() ? 0.0 : peaks[peaks.size() / 2u],
                    peaks.empty() ? 0.0 : 20.0 * std::log10(peaks[peaks.size() / 2u]));
        for (const Column *c : {&total, &rpc, &toHandover, &ahead, &afterHandover, &toRing, &ringAhead, &ringToOut, &afterOut})
            printColumn(*c);
        return total.values.empty() ? 2 : 0;
    }

    int usage()
    {
        std::fprintf(stderr, "audio_latency record <out.wav> <out.idx> [--seconds N] [--stop-file F]\n"
                             "audio_latency analyze <rec.wav> <rec.idx> <session.log> [--csv out.csv] [--threshold 0.25] "
                             "[--window-ms 400]\n");
        return 64;
    }
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return usage();
    const std::string mode = argv[1];
    if (mode == "record")
    {
        double seconds = 120.0;
        const char *stopFile = nullptr;
        for (int i = 4; i + 1 < argc; i += 2)
        {
            if (std::strcmp(argv[i], "--seconds") == 0)
                seconds = std::atof(argv[i + 1]);
            else if (std::strcmp(argv[i], "--stop-file") == 0)
                stopFile = argv[i + 1];
            else
                return usage();
        }
        return record(argv[2], argv[3], seconds, stopFile);
    }
    if (mode == "analyze" && argc >= 5)
    {
        const char *csv = nullptr;
        double threshold = 0.25, windowMs = 400.0;
        for (int i = 5; i + 1 < argc; i += 2)
        {
            if (std::strcmp(argv[i], "--csv") == 0)
                csv = argv[i + 1];
            else if (std::strcmp(argv[i], "--threshold") == 0)
                threshold = std::atof(argv[i + 1]);
            else if (std::strcmp(argv[i], "--window-ms") == 0)
                windowMs = std::atof(argv[i + 1]);
            else
                return usage();
        }
        return analyze(argv[2], argv[3], argv[4], csv, threshold, windowMs);
    }
    return usage();
}
