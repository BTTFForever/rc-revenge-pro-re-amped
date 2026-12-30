#pragma once

// NativeSound (AUDIO_DESIGN.md 3.5 and 3.6, native sound batch 5): the native sound path, live. The game's sound RPCs
// go to the host drivers in place of the disc's IRX (SdrdrvHost for SID 0x80000701, MusicHost for SID 0x12345), both
// in front of one Spu2Mixer, which an SDL3 audio stream pulls on the audio device's clock.
//
// Threads and the lock (NOTES.md "Native sound batch 5" lists them for the threading review):
// - The EE thread calls rpc() inside the game's sceSifCallRpc. It takes the audio lock (blocking) for the call:
//   the driver's register writes and transfers go into the mixer's queue (stamped "now": applied before the next
//   rendered sample, and before any read), its reads (ENDX, NAX, ATTR, STATX) see the mixer as it is.
// - SDL's audio thread calls pull() when the device wants data. It tries the lock for a quarter period; with it, it
//   renders what the device asked for plus one period of lead, in chunks of at most kChunkFrames, and after each
//   chunk gives MusicHost voice 23's positions and runs the music's stream iterations (ring refills, disc reads from
//   the stream cache) that are due. Without the lock in time (a miss) it gives the device only what it needs now,
//   as silence, and the next pull renders again from where the mixer stopped: nothing the game sent is lost.
//   A pull does not cut a burst of RPCs in two (native sound batch 6): the game sends a frame's sound work as RPCs a
//   few microseconds apart, and on the emulated path no output sample passes between them. A render between two of
//   them would put 10 ms between their effects: a Dolby pair's second voice, started "where the first has got to"
//   (a NAX read, then SSA and KON), would start 10 ms behind it. So the pull waits, inside the same quarter period,
//   until the last RPC ended kBurstGapNs ago ("burst waits"); "bursts cut" counts the renders that still fell
//   between two RPCs of a burst.
// - The worker thread opens and reopens the device (never the game's or the window's thread: an open may be slow),
//   follows device loss and the period setting, prints the stats, and is the clock when no device pulls (not open
//   yet, lost, or not pulling for kStallMs): then it renders at wall-clock speed and drops the sound.
// - The stream cache's loader thread (music_disc.h) reads the music tracks from the disc ahead of the stream.
// The mixer, SdrdrvHost, MusicHost and the dump file are touched only with the audio lock held; the counters are
// atomics; the SDL stream pointer is the worker's (the callback gets it as its argument).
//
// The bound: the mixer may not run more than kBoundFrames (120 ms) past where it was when the game last stepped a
// vertical blank (gameClock() changed), so a stalled game (a load, a hitch) does not let its sounds play on ahead of
// it; the device then gets silence (counted) until the game steps again. In steady play the mixer runs about one
// period plus the lead ahead of what is heard, far inside the bound.
//
// Each host keeps its own libsd transfer state (the music's ring refills and the effects' sample bank DMAs never share
// a transfer flag or a pending interrupt) and talks to the mixer through a port of its own; as each RPC and each music
// iteration runs whole under the lock, their register sequences (transfer address, data port, ATTR) never interleave.

#include "binaural.h"
#include "music_host.h"
#include "sdrdrv_host.h"
#include "spu2_mixer.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct SDL_AudioStream;
union SDL_Event;

namespace rc::audio
{
    class MusicStreamCache;

    inline constexpr float kEmulatedPathGain = 0.6875f; // -3.25 dB: raylib's centre pan law on the emulated path

    struct NativeSoundConfig
    {
        std::function<bool(uint32_t address, void *destination, size_t bytes)> readIop;
        std::function<bool(uint32_t address, const void *source, size_t bytes)> writeIop;
        MusicDisc *disc = nullptr;                 // the disc image by sector (the stream cache sits on it)
        std::function<uint64_t()> gameClock;       // a count the game steps: its vertical blanks
        std::function<bool()> lowLatency;          // the period: 5 ms when true, else 10 ms; followed live
        std::string dumpPath;                      // PS2X_AUDIO_DUMP: the mixer's output as rendered (WAV)
        bool stats = false;                        // PS2X_AUDIO_STATS: a line every 2 s
        bool mute = false;                         // PS2X_AUDIO_MUTE: silence to the device (the clock runs)
        bool openDevice = true;                    // false: the worker's clock only (headless)
        double deviceTestSeconds = 0.0;            // RC_AUDIO_DEVICE_TEST: act as if the device were removed then
        bool burstWait = true;                     // RC_AUDIO_BURST_WAIT=0 (a test aid): pulls may cut an RPC burst
        bool marks = false;                        // RC_AUDIO_MARK (a test aid): the mark voice is watched (armMark)
        // The level at the device, as a gain on the SDL stream (RC_AUDIO_NATIVE_GAIN). The emulated path's raylib
        // stream plays the SPU2's output through a centre pan law of 0.6875 (raudio.c MixAudioFrames:
        // 0.5 * x * (3 - x * x) at x = 0.5), and so did 0.3; native plays at that same level (NOTES "Native sound
        // batch 8"). After the mixer and the dump, which stay the SPU2's own level and comparable with emu's.
        float outputGain = kEmulatedPathGain;
        // The player's head, asked before each 5 ms while sounds are placed (setSpatial).
        std::function<SpatialHead()> head;
        // PS2X_TEST_CLOCK (a test aid, the reference corpus): the game's own time in ns. With it there is no device and
        // no worker: the EE thread renders up to that time before each RPC, so the sound is the same in every run.
        std::function<int64_t()> testNs;
        // Called with every whole second rendered that way: its number, a hash of its samples, the RPCs so far and a
        // hash of them (functions and arguments).
        std::function<void(uint64_t second, uint64_t samples, uint64_t rpcs, uint64_t calls)> testSecond;
    };

    class NativeSound
    {
    public:
        static constexpr uint32_t kRate = 48000u;
        static constexpr size_t kChunkFrames = 240u;    // 5 ms: the music is serviced between chunks
        static constexpr uint64_t kBoundFrames = 5760u; // 120 ms
        static constexpr uint32_t kStallMs = 250u;      // no pull for this long: the worker's clock takes over
        static constexpr int64_t kBurstGapNs = 200000;  // RPCs closer than this belong to one burst (one sound frame)

        explicit NativeSound(NativeSoundConfig config);
        ~NativeSound();
        NativeSound(const NativeSound &) = delete;
        NativeSound &operator=(const NativeSound &) = delete;

        // Starts the worker (which opens the device). Call once SDL's audio subsystem is initialised.
        void start();
        void stop();

        // EE thread: one RPC to SID 0x80000701 or 0x12345.
        void rpc(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes, uint8_t *reply, size_t replyBytes);

        // The latency mark (RC_AUDIO_MARK, AUDIO_DESIGN.md 4.2; config.marks). EE thread, just before the game keys on
        // mark `number` on the mark voice: the pull that hands that voice's first non-zero sample to SDL logs the
        // time (QPC), where the sample is in what it hands over and what SDL had queued.
        static constexpr uint32_t kMarkCore = 1u, kMarkVoice = 22u;
        void armMark(int number) { m_markArmed.store(number, std::memory_order_relaxed); }

        // EE thread (0.5 stage 1, the Dolby rear voice below 60 fps): the sound effects' register writes from now on
        // take effect `samples` output samples after the next render's start instead of at it, until set back to 0.
        // The game's sound service sets k x 16.7 ms for the k-th of the 59.94 Hz ticks a slow frame runs back to back
        // (rc_sound_pace.h lead()), so each tick's key-ons and volume steps play at their own tick's time. The
        // effects' port keeps its order (anything it queues after a delayed write waits for it); the music's writes and
        // all reads are not delayed, and reads of the end flags answer as if the queued key-ons had happened
        // (Spu2Mixer::endFlags).
        void setTickLead(uint32_t samples) { m_tickLead.store(samples, std::memory_order_relaxed); }

        // Any thread: the sounds with a place in the world, taken by the next render (audio/binaural.h).
        void setSpatial(const SpatialScene &scene);

    private:
        // A driver's way into the mixer (one per driver: their own transfer path).
        class MixerPort final : public Spu2Port
        {
        public:
            explicit MixerPort(Spu2Mixer &mixer, const std::atomic<uint32_t> *lead = nullptr) : m_mixer(mixer), m_lead(lead) {}
            void write16(uint32_t offset, uint16_t value) override;
            uint16_t read16(uint32_t offset) override;
            void dmaWrite(uint32_t core, const uint8_t *bytes, size_t count) override;
            uint64_t dmaBytes = 0u;

        private:
            Spu2Mixer &m_mixer;
            uint64_t stamp(); // the sample a write or transfer takes effect at (kNow unless delayed)
            const std::atomic<uint32_t> *m_lead; // the effects' port only: setTickLead's samples
            uint64_t m_leadAt = 0u;              // the last delayed write's sample: later writes never come before it
        };

        class Ram final : public IopRam
        {
        public:
            explicit Ram(NativeSoundConfig &config) : m_config(config) {}
            bool read(uint32_t address, void *destination, size_t bytes) override;
            bool write(uint32_t address, const void *source, size_t bytes) override;

        private:
            NativeSoundConfig &m_config;
        };

        static void pullThunk(void *self, SDL_AudioStream *stream, int additional, int total);
        static bool eventThunk(void *self, SDL_Event *event);
        void pull(SDL_AudioStream *stream, int additional, int total);
        void worker();
        bool openDevice();
        void closeDevice();
        void printStats(double seconds);

        // With the lock held: frames into out (interleaved S16 stereo). The mixer renders what the bound allows, the
        // rest is silence. Returns the frames the mixer rendered.
        size_t renderLocked(int16_t *out, size_t frames);
        void mixLocked(int16_t *out, size_t frames); // the mixer, and the placed sounds; at most kChunkFrames
        void serviceMusicLocked();
        void renderTestLocked(); // up to config.testNs
        void silence(int16_t *out, size_t frames);
        void openDump();
        void finishDump();

        NativeSoundConfig m_config;
        std::mutex m_lock; // the audio lock
        Spu2Mixer m_mixer;
        std::atomic<uint32_t> m_tickLead{0u};
        MixerPort m_effectPort;
        MixerPort m_musicPort;
        Ram m_ram;
        SdrdrvHost m_sdr;
        std::unique_ptr<MusicStreamCache> m_cache;
        std::unique_ptr<MusicHost> m_music;
        std::mutex m_sceneLock; // m_sceneNew only
        SpatialScene m_sceneNew, m_scene; // (m_scene: lock held)
        Binaural m_binaural;

        // Render state (lock held).
        uint64_t m_lastTick = ~0ull;
        uint64_t m_anchor = 0u;
        bool m_held = false;           // the last render ended in silence (bound or miss): fade the sound back in
        uint32_t m_fadeIn = 0u;
        std::array<int16_t, 2> m_last{};
        uint64_t m_testHash = kTestSeed, m_testCalls = kTestSeed, m_testRpcs = 0u; // config.testSecond
        static constexpr uint64_t kTestSeed = 14695981039346656037ull;
        std::FILE *m_dump = nullptr;
        uint64_t m_dumpBytes = 0u;
        std::vector<int16_t> m_pullBuffer; // the audio thread's
        std::vector<int16_t> m_clockBuffer; // the worker's

        // Output (worker; the callback reads the atomics).
        SDL_AudioStream *m_stream = nullptr;
        std::atomic<uint32_t> m_deviceId{0u};
        std::atomic<bool> m_deviceLost{false};
        std::atomic<uint32_t> m_periodFrames{480u};
        std::atomic<uint32_t> m_leadFrames{480u};
        std::atomic<int64_t> m_lastPullNs{0};
        std::atomic<uint32_t> m_lastOut{0u};  // the last frame handed to the device (left | right << 16)
        std::atomic<bool> m_missed{false};    // a pull missed the lock: the next render fades in
        std::atomic<int64_t> m_startedNs{0};  // the worker's start: SDL's first device enumeration follows it
        std::atomic<int64_t> m_lastRpcNs{0};  // when the last RPC ended (set with the lock held)
        uint64_t m_lastRpcPosition = 0u;      // the mixer's position then (lock held)
        std::atomic<int> m_markArmed{-1};     // the mark waited for, -1 none
        int m_markFound = -1;                 // its number, once seen in a render (lock held, then the pull's)
        size_t m_markFrame = 0u;              // the frame of that render's output it starts at
        bool m_naxRead = false;               // a NAX read not yet followed by a key-on (lock held)
        uint64_t m_naxPosition = 0u;
        bool m_lowLatency = false;
        bool m_watching = false;

        std::thread m_worker;
        std::mutex m_workerMutex;
        std::condition_variable m_workerWake;
        bool m_quit = false;
        bool m_started = false;

        // Counters (relaxed atomics): since the last stats line, and in all.
        struct Counters
        {
            std::atomic<uint64_t> rendered{0u}, put{0u}, missing{0u}, misses{0u}, held{0u}, late{0u}, clock{0u},
                rpcs{0u}, rpcNs{0u}, iterations{0u}, iterationNs{0u}, iterationMaxNs{0u}, renderMaxNs{0u}, pulls{0u},
                burstCuts{0u}, burstWaits{0u}, pairCuts{0u};
        };
        Counters m_now;
        Counters m_total;
        std::atomic<uint64_t> m_deviceOpens{0u}, m_deviceLosses{0u};
    };
}
