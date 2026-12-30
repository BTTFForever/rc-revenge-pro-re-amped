// The native sound path (AUDIO_DESIGN.md 3.5 and 3.6, NOTES.md "Native sound batch 5"): the default since batch 8;
// RC_AUDIO=emu or settings.ini audio_engine=emu selects the emulated path instead. This file joins audio/native_sound.h (the host drivers, the mixer and the SDL3
// output) to the runtime's host sound hooks (ps2x/iop/host_sound.h):
// - LIBSD.IRX, SDRDRV.IRX and MUSICIRX.IRX are answered as loaded and not run on the IOP (the other four modules,
//   SIO2MAN, PADMAN, MCMAN and MCSERV, load and run as before);
// - the game's RPCs to SID 0x80000701 (sdrdrv) and 0x12345 (MUSICIRX) go to NativeSound::rpc;
// - the emulated SPU2 stops rendering (nothing drives it), and the runtime's raylib audio stream is never opened
//   (PS2AudioBackend::setHostOutput, set with the settings before the runtime starts).
// PS2X_AUDIO_DUMP and PS2X_AUDIO_STATS work as on the emulated path (the mixer's output; a stats line every 2 s);
// PS2X_AUDIO_MUTE sends silence. RC_AUDIO_DEVICE_TEST=<seconds> (a test aid) closes the output device at that time as
// if it had been removed: the sound goes on on the worker's clock and the device is reopened a second later.
// RC_AUDIO_MARK (decomp/rc_audio_mark.h): the latency marks; the pull that hands a mark's first sample to SDL logs it.
// RC_AUDIO_NATIVE_GAIN=<0..4> (a test aid): the output level, default 0.6875, the emulated path's (native_sound.h).
// With emu nothing is installed: the hooks stay null.

#include "../audio/music_disc.h"
#include "runtime/ps2_check_log.h"
#include "runtime/ps2_test_clock.h"
#include "../audio/native_sound.h"
#include "../decomp/rc_audio_mark.h"
#include "../decomp/rc_sound_pace.h"
#include "../decomp/rc_settings.h"
#include "../decomp/rc_spatial.h"
#include "../platform/vr.h"

#include "ps2_runtime.h"
#include "ps2x/iop/host_sound.h"
#include "runtime/ps2_audio.h"
#include "runtime/ps2_cd_image.h"

#include <SDL3/SDL.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace
{
    class RuntimeDisc final : public rc::audio::MusicDisc
    {
    public:
        bool readSectors(uint32_t lsn, uint32_t count, void *destination) override
        {
            PS2CdImage &image = PS2CdImage::instance();
            return (image.isOpen() || image.ensureOpenFromIoPaths()) && image.readSectors(lsn, count, destination);
        }
    };

    class Host final : public ps2x::iop::HostSound
    {
    public:
        explicit Host(rc::audio::NativeSound &sound) : m_sound(sound) {}

        bool replacesModule(std::string_view path) override
        {
            // The leaf, upper case, without the ";1" version.
            size_t start = path.find_last_of("\\/:");
            start = start == std::string_view::npos ? 0u : start + 1u;
            std::string leaf(path.substr(start));
            if (const size_t semicolon = leaf.find(';'); semicolon != std::string::npos)
                leaf.resize(semicolon);
            for (char &c : leaf)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return leaf == "LIBSD.IRX" || leaf == "SDRDRV.IRX" || leaf == "MUSICIRX.IRX";
        }
        bool servesSid(uint32_t sid) override
        {
            return sid == rc::audio::SdrdrvHost::kSid || sid == rc::audio::MusicHost::kSid;
        }
        void rpc(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes, uint8_t *reply,
                 size_t replyBytes) override
        {
            m_sound.rpc(sid, function, send, sendBytes, reply, replyBytes);
        }

    private:
        rc::audio::NativeSound &m_sound;
    };

    bool flag(const char *name)
    {
        const char *value = std::getenv(name);
        return value && *value && *value != '0';
    }
}

// Called once at start-up (applyRcRevengePro), before the game loads its IOP modules.
void rcInstallNativeAudio(PS2Runtime &runtime)
{
    if (!rc::settings::get().nativeAudio)
        return;
    rc::audio::NativeSoundConfig config;
    config.readIop = [&runtime](uint32_t address, void *destination, size_t bytes) {
        return runtime.readIopMemory(address, destination, bytes);
    };
    config.writeIop = [&runtime](uint32_t address, const void *source, size_t bytes) {
        return runtime.writeIopMemory(address, source, bytes);
    };
    static RuntimeDisc disc;
    config.disc = &disc;
    config.gameClock = [&runtime]() { return runtime.memory().gs().vsyncTick.load(std::memory_order_relaxed); };
    config.lowLatency = [] { return PS2AudioBackend::lowLatency(); };
    config.head = []
    {
        const rc::vr::Head h = rc::vr::head();
        rc::audio::SpatialHead s;
        for (int i = 0; i < 3; ++i)
        {
            for (int k = 0; k < 3; ++k)
                s.axis[i][k] = h.axis[i][k];
            s.at[i] = h.at[i];
        }
        return s;
    };
    if (ps2x::testclock::on())
    {
        config.testNs = [] { return ps2x::testclock::fieldNanoseconds(); };
        if (ps2x::checklog::on())
            config.testSecond = [](uint64_t second, uint64_t samples, uint64_t rpcs, uint64_t calls)
            {
                ps2x::checklog::line("A %llu %016llx %llu %016llx", static_cast<unsigned long long>(second),
                                     static_cast<unsigned long long>(samples), static_cast<unsigned long long>(rpcs),
                                     static_cast<unsigned long long>(calls));
            };
    }
    if (const char *dump = std::getenv("PS2X_AUDIO_DUMP"); dump && *dump)
        config.dumpPath = dump;
    config.stats = flag("PS2X_AUDIO_STATS");
    config.mute = flag("PS2X_AUDIO_MUTE");
    if (const char *test = std::getenv("RC_AUDIO_DEVICE_TEST"); test && *test)
        config.deviceTestSeconds = std::atof(test);
    if (const char *wait = std::getenv("RC_AUDIO_BURST_WAIT"); wait && *wait == '0')
        config.burstWait = false; // a test aid: pulls may fall between the RPCs of one sound frame, as in batch 5
    config.marks = rc::audiomark::on(); // RC_AUDIO_MARK: the latency marks (decomp/rc_audio_mark.h)
    if (const char *gain = std::getenv("RC_AUDIO_NATIVE_GAIN"); gain && *gain)
    {
        // A test aid: 1.0 is the mixer's own level (3.25 dB above the emulated path's and 0.3's).
        char *end = nullptr;
        const double value = std::strtod(gain, &end);
        if (end != gain && value >= 0.0 && value <= 4.0)
            config.outputGain = static_cast<float>(value);
        else
            std::fprintf(stderr, "[audio] native: RC_AUDIO_NATIVE_GAIN=%s ignored (0 to 4)\n", gain);
    }

    // SDL's audio subsystem here, on the thread that starts the game, before the window loop's gamepad set-up runs
    // (SDL_InitSubSystem from two threads at once is not safe); the device itself is opened by NativeSound's worker.
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
    {
        std::fprintf(stderr, "[audio] native: SDL audio unavailable (%s): the sound runs on its own clock, unheard\n",
                     SDL_GetError());
        config.openDevice = false;
    }

    static std::unique_ptr<rc::audio::NativeSound> sound;
    static std::unique_ptr<Host> host;
    sound = std::make_unique<rc::audio::NativeSound>(std::move(config));
    host = std::make_unique<Host>(*sound);
    ps2x::iop::g_hostSound = host.get();
    ps2x::iop::g_spu2Silent = true;
    if (rc::audiomark::on())
        rc::audiomark::setNativeSink([](int number) { sound->armMark(number); });
    rc::soundpace::setLeadSink([](uint32_t samples) { sound->setTickLead(samples); });
    rc::spatial::setSink([](const rc::audio::SpatialScene &scene) { sound->setSpatial(scene); });
    sound->start();
    std::fprintf(stderr, "[audio] native sound path: LIBSD, SDRDRV and MUSICIRX not run; SID 0x80000701 and 0x12345 on "
                         "the host, Spu2Mixer, SDL3 output%s\n",
                 flag("PS2X_AUDIO_STATS") ? " (stats every 2 s)" : "");
}
