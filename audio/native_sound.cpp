#include "native_sound.h"

#include "music_disc.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace rc::audio
{
    namespace
    {
        constexpr uint32_t kMusicVoice = 23u;
        constexpr uint32_t kFadeFrames = 128u; // as the emulated path's ring fades back in after a gap
        constexpr uint32_t kMaxIterationsPerPoll = 4u;
        constexpr uint64_t kTestPrime = 1099511628211ull;
        constexpr uint64_t kClockMaxFrames = 4800u; // the worker's clock renders at most 100 ms at once

        int64_t nowNs()
        {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now().time_since_epoch())
                .count();
        }

        // The latency mark's clock: QueryPerformanceCounter ticks, as the game's mark lines and
        // tools/audio_latency use.
        long long markQpc()
        {
#ifdef _WIN32
            LARGE_INTEGER t;
            QueryPerformanceCounter(&t);
            return t.QuadPart;
#else
            return nowNs();
#endif
        }

        void raiseMax(std::atomic<uint64_t> &max, uint64_t value)
        {
            uint64_t seen = max.load(std::memory_order_relaxed);
            while (value > seen && !max.compare_exchange_weak(seen, value, std::memory_order_relaxed))
                ;
        }

        void putLe(uint8_t *p, uint32_t value)
        {
            for (int i = 0; i < 4; ++i)
                p[i] = static_cast<uint8_t>(value >> (8 * i));
        }
    }

#define RC_COUNT(field, n)                                                                                             \
    do                                                                                                                 \
    {                                                                                                                  \
        const uint64_t count_ = (n);                                                                                   \
        m_now.field.fetch_add(count_, std::memory_order_relaxed);                                                      \
        m_total.field.fetch_add(count_, std::memory_order_relaxed);                                                    \
    } while (0)

    // ---- the ports

    uint64_t NativeSound::MixerPort::stamp()
    {
        // setTickLead: a later tick of a slow frame plays at its own time. Whatever the port queues after delayed
        // writes (the rest of the tick, the next frame's, a transfer after its address) waits for them: the port's
        // order is kept.
        if (!m_lead)
            return Spu2Mixer::kNow;
        const uint32_t lead = m_lead->load(std::memory_order_relaxed);
        const uint64_t position = m_mixer.position();
        if (lead != 0u)
            return m_leadAt = std::max(m_leadAt, position + lead);
        return m_leadAt > position ? m_leadAt : Spu2Mixer::kNow;
    }

    void NativeSound::MixerPort::write16(uint32_t offset, uint16_t value)
    {
        m_mixer.queueWrite(stamp(), offset, value);
    }

    uint16_t NativeSound::MixerPort::read16(uint32_t offset)
    {
        return m_mixer.read16(offset);
    }

    void NativeSound::MixerPort::dmaWrite(uint32_t core, const uint8_t *bytes, size_t count)
    {
        const uint64_t at = stamp();
        m_mixer.queueDmaStart(at, core);
        m_mixer.queueDmaWrite(at, core, bytes, count);
        dmaBytes += count;
    }

    bool NativeSound::Ram::read(uint32_t address, void *destination, size_t bytes)
    {
        return m_config.readIop && m_config.readIop(address, destination, bytes);
    }

    bool NativeSound::Ram::write(uint32_t address, const void *source, size_t bytes)
    {
        return m_config.writeIop && m_config.writeIop(address, source, bytes);
    }

    // ---- set-up

    NativeSound::NativeSound(NativeSoundConfig config)
        : m_config(std::move(config)), m_effectPort(m_mixer, &m_tickLead), m_musicPort(m_mixer), m_ram(m_config),
          m_sdr(m_effectPort, m_ram)
    {
        m_cache = std::make_unique<MusicStreamCache>(*m_config.disc);
        m_music = std::make_unique<MusicHost>(m_musicPort, *m_cache);
        m_pullBuffer.resize(48000u * 2u);
        m_clockBuffer.resize(kClockMaxFrames * 2u);
        m_mixer.setTaps(m_config.marks);
        openDump();
    }

    NativeSound::~NativeSound()
    {
        stop();
        std::lock_guard<std::mutex> lock(m_lock);
        finishDump();
    }

    void NativeSound::start()
    {
        if (m_started || m_config.testNs)
            return;
        m_started = true;
        m_worker = std::thread([this] { worker(); });
    }

    void NativeSound::stop()
    {
        if (!m_started)
            return;
        {
            std::lock_guard<std::mutex> lock(m_workerMutex);
            m_quit = true;
        }
        m_workerWake.notify_all();
        if (m_worker.joinable())
            m_worker.join();
        m_started = false;
    }

    // ---- the EE side

    void NativeSound::rpc(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes, uint8_t *reply,
                          size_t replyBytes)
    {
        const int64_t started = nowNs();
        static const uint8_t kNothing[64]{};
        if (!send)
        {
            send = kNothing;
            sendBytes = 0u;
        }
        {
            std::lock_guard<std::mutex> lock(m_lock);
            if (m_config.testNs)
            {
                renderTestLocked();
                ++m_testRpcs;
                m_testCalls = (m_testCalls ^ sid ^ (static_cast<uint64_t>(function) << 32)) * kTestPrime;
                for (size_t i = 0u; i < sendBytes; ++i)
                    m_testCalls = (m_testCalls ^ send[i]) * kTestPrime;
            }
            // A render since the last RPC, which ended less than a burst gap before this one was made: the burst was
            // cut (its two parts take effect a render apart). `started` is from before the lock, so the wait for a
            // render in progress does not count as a gap.
            const uint64_t position = m_mixer.position();
            const int64_t last = m_lastRpcNs.load(std::memory_order_relaxed);
            if (last != 0 && started - last < kBurstGapNs && position != m_lastRpcPosition)
                RC_COUNT(burstCuts, 1u);
            if (sid == SdrdrvHost::kSid)
            {
                // A Dolby pair's start (sfx.cpp startPartner): GetAddr NAX of the playing voice, then SSA and KON of
                // the new one. A render between the two puts the pair out of step by what it rendered.
                if (function == 0x8060u)
                {
                    m_naxRead = true;
                    m_naxPosition = position;
                }
                else if (function == 0x8030u && m_naxRead && sendBytes >= 8u && (send[5] & 0xffu) == 0x15u)
                {
                    m_naxRead = false;
                    if (position != m_naxPosition)
                        RC_COUNT(pairCuts, 1u);
                }
                const auto answer = m_sdr.call(function, send, sendBytes);
                if (reply)
                {
                    const size_t n = std::min(replyBytes, answer.size());
                    std::memcpy(reply, answer.data(), n);
                    std::memset(reply + n, 0, replyBytes - n);
                }
            }
            else if (sid == MusicHost::kSid)
            {
                const auto answer = m_music->call(function, send, sendBytes);
                if (reply)
                {
                    const size_t n = std::min(replyBytes, answer.size());
                    std::memcpy(reply, answer.data(), n);
                    std::memset(reply + n, 0, replyBytes - n);
                }
            }
            else if (reply)
                std::memset(reply, 0, replyBytes);
            m_lastRpcPosition = m_mixer.position();
            m_lastRpcNs.store(nowNs(), std::memory_order_relaxed);
        }
        RC_COUNT(rpcs, 1u);
        RC_COUNT(rpcNs, static_cast<uint64_t>(nowNs() - started));
    }

    void NativeSound::setSpatial(const SpatialScene &scene)
    {
        std::lock_guard<std::mutex> lock(m_sceneLock);
        m_sceneNew = scene;
    }

    // ---- rendering (lock held)

    void NativeSound::mixLocked(int16_t *out, size_t frames)
    {
        static_assert(kChunkFrames <= Binaural::kMaxFrames);
        {
            std::lock_guard<std::mutex> lock(m_sceneLock);
            m_scene = m_sceneNew;
        }
        uint64_t placed = 0u;
        if (m_scene.on)
            for (uint32_t v = 0u; v < SpatialScene::kVoices; ++v)
                placed |= m_scene.source[v].placed ? 1ull << v : 0u;
        m_mixer.setApart(placed);
        m_mixer.render(out, frames);
        if (placed)
            m_binaural.mix(m_mixer, m_scene, m_config.head ? m_config.head() : SpatialHead{}, out, frames);
    }

    void NativeSound::serviceMusicLocked()
    {
        // Positions after the render: any key-on the music host queued has taken effect (reads apply queued writes),
        // so the jump to a ring's start is never mistaken for a pass over the IRQ address (music_host.h, poll()).
        m_music->poll(m_mixer.nextAddress(0u, kMusicVoice), m_mixer.nextAddress(1u, kMusicVoice));
        for (uint32_t i = 0u; i < kMaxIterationsPerPoll && m_music->iterationPending(); ++i)
        {
            const int64_t started = nowNs();
            m_music->runPending();
            const uint64_t took = static_cast<uint64_t>(nowNs() - started);
            RC_COUNT(iterations, 1u);
            RC_COUNT(iterationNs, took);
            raiseMax(m_now.iterationMaxNs, took);
            raiseMax(m_total.iterationMaxNs, took);
        }
    }

    void NativeSound::renderTestLocked()
    {
        const uint64_t target = static_cast<uint64_t>(m_config.testNs()) / 1000u * kRate / 1000000u;
        while (m_mixer.position() < target)
        {
            // Whole chunks between whole seconds, so that a second's samples never depend on when the RPCs came.
            const uint64_t position = m_mixer.position();
            const size_t n = static_cast<size_t>(std::min<uint64_t>({target - position, kChunkFrames, kRate - position % kRate}));
            int16_t *const out = m_clockBuffer.data();
            mixLocked(out, n);
            serviceMusicLocked();
            for (size_t f = 0u; f < n; ++f)
            {
                uint32_t both;
                std::memcpy(&both, out + f * 2u, 4u);
                m_testHash = (m_testHash ^ both) * kTestPrime;
            }
            if (m_dump)
            {
                std::fwrite(out, sizeof(int16_t) * 2u, n, m_dump);
                m_dumpBytes += n * 4u;
            }
            if (m_mixer.position() % kRate == 0u)
            {
                if (m_config.testSecond)
                    m_config.testSecond(m_mixer.position() / kRate, m_testHash, m_testRpcs, m_testCalls);
                m_testHash = kTestSeed;
            }
        }
    }

    void NativeSound::silence(int16_t *out, size_t frames)
    {
        // From the last sample to zero over a short ramp, then zeros.
        for (size_t f = 0u; f < frames; ++f)
        {
            const int32_t k = f < kFadeFrames ? static_cast<int32_t>(kFadeFrames - f) : 0;
            out[f * 2u] = static_cast<int16_t>(m_last[0] * k / static_cast<int32_t>(kFadeFrames));
            out[f * 2u + 1u] = static_cast<int16_t>(m_last[1] * k / static_cast<int32_t>(kFadeFrames));
        }
        m_last = {};
        m_held = true;
    }

    size_t NativeSound::renderLocked(int16_t *out, size_t frames)
    {
        const int64_t started = nowNs();
        // The bound: anchored to the mixer's position whenever the game steps a vertical blank.
        const uint64_t tick = m_config.gameClock ? m_config.gameClock() : 0u;
        if (tick != m_lastTick)
        {
            m_lastTick = tick;
            m_anchor = m_mixer.position();
        }
        const uint64_t limit = m_anchor + kBoundFrames;
        const uint64_t position = m_mixer.position();
        const size_t allowed = position >= limit ? 0u : static_cast<size_t>(std::min<uint64_t>(frames, limit - position));
        size_t done = 0u;
        while (done < allowed)
        {
            const size_t n = std::min(allowed - done, kChunkFrames);
            mixLocked(out + done * 2u, n);
            if (m_config.marks && m_markFound < 0 && m_markArmed.load(std::memory_order_relaxed) >= 0)
            {
                // The mark voice's first non-zero sample (its tap: the voice alone, whatever else plays).
                const int32_t *tap = m_mixer.tap(kMarkCore, kMarkVoice);
                for (size_t f = 0u; f < n; ++f)
                    if (tap[f * 2u] != 0 || tap[f * 2u + 1u] != 0)
                    {
                        m_markFound = m_markArmed.exchange(-1, std::memory_order_relaxed);
                        m_markFrame = done + f;
                        break;
                    }
            }
            done += n;
            serviceMusicLocked();
        }
        if (m_dump && done != 0u)
        {
            std::fwrite(out, sizeof(int16_t) * 2u, done, m_dump);
            m_dumpBytes += done * 4u;
        }
        if (m_missed.exchange(false, std::memory_order_relaxed))
        {
            m_held = true;
            m_last = {};
        }
        if (done != 0u)
        {
            if (m_held)
            {
                m_held = false;
                m_fadeIn = 0u;
            }
            for (size_t f = 0u; f < done && m_fadeIn < kFadeFrames; ++f, ++m_fadeIn)
                for (size_t c = 0u; c < 2u; ++c)
                    out[f * 2u + c] = static_cast<int16_t>(out[f * 2u + c] * static_cast<int32_t>(m_fadeIn) /
                                                           static_cast<int32_t>(kFadeFrames));
            m_last = {out[(done - 1u) * 2u], out[(done - 1u) * 2u + 1u]};
        }
        if (done < frames)
        {
            silence(out + done * 2u, frames - done);
            RC_COUNT(held, frames - done);
        }
        RC_COUNT(rendered, done);
        raiseMax(m_now.renderMaxNs, static_cast<uint64_t>(nowNs() - started));
        raiseMax(m_total.renderMaxNs, static_cast<uint64_t>(nowNs() - started));
        return done;
    }

    // ---- SDL's audio thread

    void NativeSound::pullThunk(void *self, SDL_AudioStream *stream, int additional, int total)
    {
        static_cast<NativeSound *>(self)->pull(stream, additional, total);
    }

    void NativeSound::pull(SDL_AudioStream *stream, int additional, int total)
    {
        (void)additional;
        const int64_t now = nowNs();
        const int64_t last = m_lastPullNs.exchange(now, std::memory_order_relaxed);
        const uint32_t period = m_periodFrames.load(std::memory_order_relaxed);
        if (last != 0 && now - last > static_cast<int64_t>(period) * 1000000000ll / kRate * 5 / 2)
            RC_COUNT(late, 1u);
        RC_COUNT(pulls, 1u);
        // Keep one lead's worth queued after the device takes what it asked for.
        const int queued = SDL_GetAudioStreamQueued(stream);
        const int lead = static_cast<int>(m_leadFrames.load(std::memory_order_relaxed)) * 4;
        const int want = lead + total - std::max(queued, 0);
        if (want <= 0)
            return;
        size_t frames = static_cast<size_t>(want + 3) / 4u;
        frames = std::min(frames, m_pullBuffer.size() / 2u);
        int16_t *const out = m_pullBuffer.data();

        // The lock, and not in the middle of a burst of RPCs (native_sound.h): both within a quarter period. At the
        // deadline a free lock is taken whatever the game is sending.
        const int64_t deadline = now + static_cast<int64_t>(period) * 1000000000ll / kRate / 4;
        bool locked = false;
        bool waited = false;
        for (;;)
        {
            const int64_t t = nowNs();
            const bool late = t >= deadline;
            const auto inBurst = [this] {
                return m_config.burstWait && nowNs() - m_lastRpcNs.load(std::memory_order_relaxed) < kBurstGapNs;
            };
            if (late || !inBurst())
            {
                if (m_lock.try_lock())
                {
                    if (late || !inBurst()) // an RPC may have ended just before the lock was taken
                    {
                        locked = true;
                        break;
                    }
                    m_lock.unlock();
                    waited = true;
                }
                if (late)
                    break;
            }
            else
                waited = true;
            std::this_thread::yield();
        }
        if (waited)
            RC_COUNT(burstWaits, 1u);
        int mark = -1;
        size_t markFrame = 0u;
        if (locked)
        {
            renderLocked(out, frames);
            mark = m_markFound;
            markFrame = m_markFrame;
            m_markFound = -1;
            m_lock.unlock();
        }
        else
        {
            // A miss: only what the device needs now, as silence; the lead already queued plays first.
            RC_COUNT(misses, 1u);
            const int need = total - std::max(queued, 0);
            if (need <= 0)
                return;
            frames = std::min(frames, static_cast<size_t>(need + 3) / 4u);
            // m_last and m_held are the render's (lock held): the ramp starts from the last sample handed over, and
            // the next render fades back in.
            const uint32_t packed = m_lastOut.load(std::memory_order_relaxed);
            const int32_t last[2] = {static_cast<int16_t>(packed & 0xffffu), static_cast<int16_t>(packed >> 16)};
            for (size_t f = 0u; f < frames; ++f)
            {
                const int32_t k = f < kFadeFrames ? static_cast<int32_t>(kFadeFrames - f) : 0;
                out[f * 2u] = static_cast<int16_t>(last[0] * k / static_cast<int32_t>(kFadeFrames));
                out[f * 2u + 1u] = static_cast<int16_t>(last[1] * k / static_cast<int32_t>(kFadeFrames));
            }
            m_lastOut.store(0u, std::memory_order_relaxed);
            m_missed.store(true, std::memory_order_relaxed);
            RC_COUNT(missing, frames);
        }
        if (locked && frames != 0u)
            m_lastOut.store(static_cast<uint16_t>(out[(frames - 1u) * 2u]) |
                                (static_cast<uint32_t>(static_cast<uint16_t>(out[(frames - 1u) * 2u + 1u])) << 16),
                            std::memory_order_relaxed);
        if (m_config.mute)
            std::memset(out, 0, frames * 4u);
        SDL_PutAudioStreamData(stream, out, static_cast<int>(frames * 4u));
        RC_COUNT(put, frames);
        if (mark >= 0)
        {
            // Handed to SDL now. The device takes `asked` frames from the front of SDL's queue when this callback
            // returns: the mark is `queued + offset` frames from the front.
            const long long handed = markQpc();
            std::fprintf(stderr,
                         "[mark] n=%d native-handover qpc=%lld offset=%zu frames=%zu queued=%d asked=%d period=%u "
                         "lead=%u pull_us=%.1f\n",
                         mark, handed, markFrame, frames, std::max(queued, 0) / 4, total / 4, period,
                         m_leadFrames.load(std::memory_order_relaxed), (nowNs() - now) / 1e3);
        }
    }

    bool NativeSound::eventThunk(void *self, SDL_Event *event)
    {
        auto *sound = static_cast<NativeSound *>(self);
        if (event->type == SDL_EVENT_AUDIO_DEVICE_REMOVED && !event->adevice.recording)
        {
            const uint32_t ours = sound->m_deviceId.load(std::memory_order_relaxed);
            std::fprintf(stderr, "[audio] native: playback device %u removed%s\n", event->adevice.which,
                         ours != 0u && event->adevice.which == ours ? " (ours: reopening on the default)" : "");
            if (ours != 0u && event->adevice.which == ours)
            {
                sound->m_deviceLost.store(true, std::memory_order_relaxed);
                sound->m_workerWake.notify_all();
            }
        }
        else if (nowNs() - sound->m_startedNs.load(std::memory_order_relaxed) > 3000000000ll)
        {
            // Not SDL's first enumeration (every device is "added" when the subsystem starts).
            if (event->type == SDL_EVENT_AUDIO_DEVICE_ADDED && !event->adevice.recording)
                std::fprintf(stderr, "[audio] native: playback device %u added\n", event->adevice.which);
            else if (event->type == SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED && !event->adevice.recording)
                std::fprintf(stderr, "[audio] native: device %u changed format (SDL converts)\n", event->adevice.which);
        }
        return true;
    }

    // ---- the worker

    bool NativeSound::openDevice()
    {
        m_lowLatency = m_config.lowLatency && m_config.lowLatency();
        const uint32_t asked = m_lowLatency ? 240u : 480u;
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, m_lowLatency ? "240" : "480");
        const SDL_AudioSpec spec{SDL_AUDIO_S16LE, 2, static_cast<int>(kRate)};
        const int64_t started = nowNs();
        SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &pullThunk, this);
        const double tookMs = (nowNs() - started) / 1e6;
        if (!stream)
        {
            std::fprintf(stderr, "[audio] native: no output device (%s); the sound runs on its own clock, unheard\n",
                         SDL_GetError());
            return false;
        }
        const SDL_AudioDeviceID id = SDL_GetAudioStreamDevice(stream);
        SDL_AudioSpec device{};
        int frames = 0;
        SDL_GetAudioDeviceFormat(id, &device, &frames);
        const uint32_t period = frames > 0 ? static_cast<uint32_t>(frames) : asked;
        m_periodFrames.store(period, std::memory_order_relaxed);
        // The lead is the period asked (10 or 5 ms), not the device's: Windows' shared mode rounds 5 ms up to 10, and the
        // Low setting should still cut what is queued.
        m_leadFrames.store(std::min(period, asked), std::memory_order_relaxed);
        m_deviceId.store(id, std::memory_order_relaxed);
        m_deviceLost.store(false, std::memory_order_relaxed);
        m_lastPullNs.store(0, std::memory_order_relaxed);
        // The output level (config.outputGain): SDL scales what the callback puts, so the mixer's output, the dump
        // and the fades stay at the SPU2's level. Set before the device runs: no pull has put anything yet.
        if (m_config.outputGain != 1.0f && !SDL_SetAudioStreamGain(stream, m_config.outputGain))
            std::fprintf(stderr, "[audio] native: the output gain could not be set (%s)\n", SDL_GetError());
        m_stream = stream;
        SDL_ResumeAudioStreamDevice(stream);
        m_deviceOpens.fetch_add(1u, std::memory_order_relaxed);
        const char *name = SDL_GetAudioDeviceName(id);
        std::fprintf(stderr,
                     "[audio] native output: SDL %d.%d.%d %s, device \"%s\" (%u) %d Hz %d ch, period %d frames (asked "
                     "%u, %s latency), lead %u frames, gain %.4f; opened in %.1f ms\n",
                     SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION, SDL_GetCurrentAudioDriver(),
                     name ? name : "?", id, device.freq, device.channels, frames, asked, m_lowLatency ? "low" : "normal",
                     std::min(period, asked), static_cast<double>(SDL_GetAudioStreamGain(stream)), tookMs);
        return true;
    }

    void NativeSound::closeDevice()
    {
        if (!m_stream)
            return;
        SDL_DestroyAudioStream(m_stream); // returns once the callback is not running
        m_stream = nullptr;
        m_deviceId.store(0u, std::memory_order_relaxed);
    }

    void NativeSound::worker()
    {
        using namespace std::chrono;
        const int64_t begun = nowNs();
        m_startedNs.store(begun, std::memory_order_relaxed);
        if (m_config.openDevice)
        {
            SDL_AddEventWatch(&eventThunk, this);
            m_watching = true;
            openDevice();
        }
        int64_t lastStats = nowNs();
        int64_t lastClock = nowNs();
        int64_t retryAt = 0;
        bool testDone = m_config.deviceTestSeconds <= 0.0;
        for (;;)
        {
            {
                std::unique_lock<std::mutex> lock(m_workerMutex);
                m_workerWake.wait_for(lock, milliseconds(5), [this] { return m_quit; });
                if (m_quit)
                    break;
            }
            const int64_t now = nowNs();
            if (m_config.openDevice)
            {
                // RC_AUDIO_DEVICE_TEST: as if the device had been removed (the clock takes over, then a reopen).
                if (!testDone && now - begun >= static_cast<int64_t>(m_config.deviceTestSeconds * 1e9))
                {
                    testDone = true;
                    std::fprintf(stderr, "[audio] native: device test: closing the device as if it were removed\n");
                    m_deviceLost.store(true, std::memory_order_relaxed);
                }
                if (m_deviceLost.load(std::memory_order_relaxed) && m_stream)
                {
                    closeDevice();
                    m_deviceLosses.fetch_add(1u, std::memory_order_relaxed);
                    retryAt = now + 1000000000ll;
                }
                const bool low = m_config.lowLatency && m_config.lowLatency();
                if (m_stream && low != m_lowLatency)
                {
                    std::fprintf(stderr, "[audio] native: latency %s: reopening the device\n", low ? "low" : "normal");
                    closeDevice();
                    retryAt = now;
                }
                if (!m_stream && now >= retryAt)
                {
                    if (!openDevice())
                        retryAt = now + 2000000000ll;
                }
            }
            // The clock when nothing pulls: render at wall-clock speed and drop the sound.
            const int64_t lastPull = m_lastPullNs.load(std::memory_order_relaxed);
            const bool pulling = m_stream && lastPull != 0 && now - lastPull < static_cast<int64_t>(kStallMs) * 1000000ll;
            const bool starting = m_stream && lastPull == 0 && now - lastClock < static_cast<int64_t>(kStallMs) * 1000000ll;
            if (pulling || starting)
                lastClock = now;
            else
            {
                const uint64_t frames = std::min<uint64_t>(static_cast<uint64_t>(now - lastClock) * kRate / 1000000000ull,
                                                           kClockMaxFrames);
                if (frames != 0u)
                {
                    {
                        std::lock_guard<std::mutex> lock(m_lock);
                        renderLocked(m_clockBuffer.data(), static_cast<size_t>(frames));
                        if (m_markFound >= 0)
                        {
                            std::fprintf(stderr, "[mark] n=%d native-unheard (no device pulling)\n", m_markFound);
                            m_markFound = -1;
                        }
                    }
                    RC_COUNT(clock, frames);
                    lastClock += static_cast<int64_t>(frames * 1000000000ull / kRate);
                    if (now - lastClock > 200000000ll)
                        lastClock = now; // a long stall of this thread: do not catch up
                }
            }
            if (now - lastStats >= 2000000000ll)
            {
                if (m_config.stats)
                    printStats((now - lastStats) / 1e9);
                lastStats = now;
                {
                    std::lock_guard<std::mutex> lock(m_lock);
                    if (m_dump)
                        std::fflush(m_dump);
                }
            }
        }
        closeDevice();
        if (m_watching)
        {
            SDL_RemoveEventWatch(&eventThunk, this);
            m_watching = false;
        }
    }

    void NativeSound::printStats(double seconds)
    {
        const auto take = [](std::atomic<uint64_t> &a) { return a.exchange(0u, std::memory_order_relaxed); };
        const auto get = [](const std::atomic<uint64_t> &a) { return a.load(std::memory_order_relaxed); };
        const uint64_t rendered = take(m_now.rendered), put = take(m_now.put), missing = take(m_now.missing),
                       misses = take(m_now.misses), held = take(m_now.held), late = take(m_now.late),
                       clock = take(m_now.clock), rpcs = take(m_now.rpcs), rpcNs = take(m_now.rpcNs),
                       iterations = take(m_now.iterations), iterationNs = take(m_now.iterationNs),
                       iterationMax = take(m_now.iterationMaxNs), renderMax = take(m_now.renderMaxNs),
                       burstCuts = take(m_now.burstCuts), burstWaits = take(m_now.burstWaits);
        take(m_now.pairCuts);
        take(m_now.pulls);
        SDL_AudioStream *stream = m_stream;
        const int queued = stream ? SDL_GetAudioStreamQueued(stream) : 0;
        std::fprintf(stderr,
                     "[audio] native: %.0f rendered/s, %.0f to the device/s, %.2f ms queued (period %u, lead %u), %llu "
                     "missing frames, %llu lock misses, %llu frames held by the bound, %llu late pulls, %llu clock "
                     "frames; RPCs %.0f/s taking %.3f ms/s, %llu bursts cut, %llu pulls waited for a burst; music %llu "
                     "iterations (%.3f ms, longest %.3f), disc cache %llu hits %llu misses; longest render %.3f ms | in "
                     "all: %llu missing, %llu misses, %llu held, %llu late, %llu clock, %llu device opens, %llu losses, "
                     "%llu bursts cut (%llu Dolby pair starts), %llu burst waits\n",
                     rendered / seconds, put / seconds, std::max(queued, 0) / 192.0,
                     m_periodFrames.load(std::memory_order_relaxed), m_leadFrames.load(std::memory_order_relaxed),
                     static_cast<unsigned long long>(missing), static_cast<unsigned long long>(misses),
                     static_cast<unsigned long long>(held), static_cast<unsigned long long>(late),
                     static_cast<unsigned long long>(clock), rpcs / seconds, rpcNs / seconds / 1e6,
                     static_cast<unsigned long long>(burstCuts), static_cast<unsigned long long>(burstWaits),
                     static_cast<unsigned long long>(iterations), iterationNs / 1e6, iterationMax / 1e6,
                     static_cast<unsigned long long>(m_cache->hits()), static_cast<unsigned long long>(m_cache->misses()),
                     renderMax / 1e6, static_cast<unsigned long long>(get(m_total.missing)),
                     static_cast<unsigned long long>(get(m_total.misses)), static_cast<unsigned long long>(get(m_total.held)),
                     static_cast<unsigned long long>(get(m_total.late)), static_cast<unsigned long long>(get(m_total.clock)),
                     static_cast<unsigned long long>(m_deviceOpens.load()),
                     static_cast<unsigned long long>(m_deviceLosses.load()),
                     static_cast<unsigned long long>(get(m_total.burstCuts)),
                     static_cast<unsigned long long>(get(m_total.pairCuts)),
                     static_cast<unsigned long long>(get(m_total.burstWaits)));
    }

    // ---- the dump (PS2X_AUDIO_DUMP): the mixer's output as rendered, as the emulated path's dump is the SPU2's

    void NativeSound::openDump()
    {
        if (m_config.dumpPath.empty())
            return;
        m_dump = std::fopen(m_config.dumpPath.c_str(), "wb");
        if (!m_dump)
            return;
        std::setvbuf(m_dump, nullptr, _IOFBF, 1u << 20);
        const uint8_t header[44]{};
        std::fwrite(header, 1u, sizeof(header), m_dump);
        m_dumpBytes = 0u;
    }

    void NativeSound::finishDump()
    {
        if (!m_dump)
            return;
        uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0};
        const uint32_t data = static_cast<uint32_t>(std::min<uint64_t>(m_dumpBytes, 0xFFFFFF00u));
        putLe(h + 4, data + 36u);
        putLe(h + 24, kRate);
        putLe(h + 28, kRate * 4u);
        h[32] = 4;
        h[34] = 16;
        std::memcpy(h + 36, "data", 4);
        putLe(h + 40, data);
        std::fseek(m_dump, 0, SEEK_SET);
        std::fwrite(h, 1u, sizeof(h), m_dump);
        std::fclose(m_dump);
        m_dump = nullptr;
    }
}
