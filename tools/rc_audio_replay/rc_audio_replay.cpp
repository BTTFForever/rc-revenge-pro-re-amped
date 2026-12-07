// rc_audio_replay (native sound batch 2, AUDIO_DESIGN.md 4.1 "mixer"): renders an RC_AUDIO_TRACE through Spu2Mixer
// and compares it with the PCM the emulated SPU2 (IopSpu2) produced while the trace was made (<trace>.pcm, frame n =
// trace sample n). The trace's SPU2 writes, data-port runs, DMAs, DMA starts and resets are queued at their samples;
// rendering runs in blocks that the queue splits at the events. Also checked: every sdrdrv GetSwitch (ENDX) and
// GetAddr (NAX) reply against the mixer's registers between the call's sample and the reply's, and the IRQ count.
//
// rc_audio_replay <trace.rcat> [options]
//   --pcm <file>      the reference PCM (default <trace>.pcm)
//   --out <file>      write the rendered PCM (S16LE stereo)
//   --block <frames>  render block (default 800, 1/60 s)
//   --no-skip         run every voice every sample (as IopSpu2 does)
//   --ref             also replay into IopSpu2 itself (linked from ps2xIOP) and compare and time it
//   --taps            per-voice taps on: renders up to each event and rebuilds every output sample from the taps
//   --quiet           the result lines only
// rc_audio_replay_faults (the same tool on a mixer built with RC_AUDIO_FAULTS) also takes --fault <interp|attack|
// release|keyoff|naive-skip>.
//
// Exit status: 0 when the PCM is identical over the reference's length and every reply matched, 1 otherwise.

#include "../../audio/spu2_mixer.h"
#include "emulator/devices/iop_spu2.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using rc::audio::Spu2Mixer;
    using Clock = std::chrono::steady_clock;

    enum : uint8_t
    {
        kRecFrame = 1,
        kRecRpcCall = 2,
        kRecRpcReply = 3,
        kRecSpuWrite = 4,
        kRecSpuPio = 5,
        kRecSpuDma = 6,
        kRecSpuDmaStart = 7,
        kRecSpuReset = 8,
        kRecSpuIrq = 9,
        kRecText = 10,
    };
    constexpr uint32_t kSdrSid = 0x80000701u;
    constexpr uint32_t kSpuBase = 0x1F900000u;
    constexpr uint64_t kCyclesPerSample = 768u;

    template <typename T>
    T get(const uint8_t *p)
    {
        T value;
        std::memcpy(&value, p, sizeof(T));
        return value;
    }

    bool readFile(const std::string &path, std::vector<uint8_t> &out)
    {
        std::FILE *file = std::fopen(path.c_str(), "rb");
        if (!file)
            return false;
        std::fseek(file, 0, SEEK_END);
        const long size = std::ftell(file);
        std::fseek(file, 0, SEEK_SET);
        out.resize(static_cast<size_t>(std::max(size, 0L)));
        const size_t got = out.empty() ? 0u : std::fread(out.data(), 1u, out.size(), file);
        std::fclose(file);
        out.resize(got);
        return true;
    }

    double msSince(Clock::time_point t0)
    {
        return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    }

    // IopSpu2 fed the same records at the same samples (cycles from its last reset), for --ref.
    struct Reference
    {
        ps2x::iop::detail::IopSpu2 spu;
        std::vector<int16_t> pcm;
        uint64_t base = 0u; // trace sample of the last reset
        double ms = 0.0;
        uint64_t cycle(uint64_t sample) const { return (sample - base) * kCyclesPerSample; }
        Reference()
        {
            spu.setAudioSink([this](std::span<const int16_t> s) { pcm.insert(pcm.end(), s.begin(), s.end()); });
        }
    };

    struct Percentiles
    {
        std::vector<double> v;
        double at(double q)
        {
            if (v.empty())
                return 0.0;
            std::sort(v.begin(), v.end());
            return v[std::min(v.size() - 1u, static_cast<size_t>(q * static_cast<double>(v.size())))];
        }
    };
}

int main(int argc, char **argv)
{
    std::string tracePath, pcmPath, outPath;
    size_t block = 800u;
    bool skip = true, useRef = false, taps = false, quiet = false;
#ifdef RC_AUDIO_FAULTS
    Spu2Mixer::Fault fault = Spu2Mixer::Fault::None;
#endif
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
        if (a == "--pcm")
            pcmPath = next();
        else if (a == "--out")
            outPath = next();
        else if (a == "--block")
            block = static_cast<size_t>(std::max(1, std::atoi(next().c_str())));
        else if (a == "--no-skip")
            skip = false;
        else if (a == "--ref")
            useRef = true;
        else if (a == "--taps")
            taps = true;
        else if (a == "--quiet")
            quiet = true;
#ifdef RC_AUDIO_FAULTS
        else if (a == "--fault")
        {
            const std::string f = next();
            fault = f == "interp" ? Spu2Mixer::Fault::InterpOffByOne : f == "attack" ? Spu2Mixer::Fault::AttackStep
                  : f == "release" ? Spu2Mixer::Fault::ReleaseStep : f == "keyoff" ? Spu2Mixer::Fault::DropKeyOff
                  : f == "naive-skip" ? Spu2Mixer::Fault::NaiveIdleSkip : Spu2Mixer::Fault::None;
            if (fault == Spu2Mixer::Fault::None)
            {
                std::fprintf(stderr, "unknown fault %s\n", f.c_str());
                return 2;
            }
        }
#endif
        else if (tracePath.empty() && a[0] != '-')
            tracePath = a;
        else
        {
            std::fprintf(stderr, "unknown argument %s\n", a.c_str());
            return 2;
        }
    }
    if (tracePath.empty())
    {
        std::fprintf(stderr, "usage: rc_audio_replay <trace.rcat> [--pcm file] [--out file] [--block n] [--no-skip] [--ref] [--taps] [--quiet]\n");
        return 2;
    }
    if (pcmPath.empty())
        pcmPath = tracePath + ".pcm";

    std::vector<uint8_t> trace, refBytes;
    if (!readFile(tracePath, trace) || trace.size() < 64u || std::memcmp(trace.data(), "RCAUDTR1", 8u) != 0)
    {
        std::fprintf(stderr, "%s: not an RC_AUDIO_TRACE file\n", tracePath.c_str());
        return 2;
    }
    const bool haveRef = readFile(pcmPath, refBytes);
    const size_t refFrames = refBytes.size() / 4u;
    const int16_t *refPcm = reinterpret_cast<const int16_t *>(refBytes.data());

    Spu2Mixer mixer;
    mixer.setIdleSkip(skip);
    mixer.setTaps(taps);
#ifdef RC_AUDIO_FAULTS
    mixer.plantFault(fault);
#endif
    uint64_t irqs = 0u, traceIrqs = 0u;
    mixer.setIrqSink([&](uint64_t, uint16_t) { ++irqs; });
    std::unique_ptr<Reference> ref = useRef ? std::make_unique<Reference>() : nullptr;

    std::vector<int16_t> out;
    out.reserve(refFrames * 2u + block * 2u);
    Percentiles blockMs;
    double longestMs = 0.0;
    uint64_t longestAt = 0u;
    double renderMs = 0.0;
    uint64_t tapChecked = 0u, tapBad = 0u;

    // Renders n frames in one call (one block, or up to an event in --taps mode) and checks the taps.
    std::vector<int16_t> chunk;
    const auto renderCall = [&](size_t frames) {
        if (frames == 0u)
            return;
        chunk.resize(frames * 2u);
        const auto t0 = Clock::now();
        mixer.render(chunk.data(), frames);
        const double ms = msSince(t0);
        renderMs += ms;
        if (frames == block)
        {
            blockMs.v.push_back(ms);
            if (ms > longestMs)
            {
                longestMs = ms;
                longestAt = mixer.position();
            }
        }
        out.insert(out.end(), chunk.begin(), chunk.end());
        if (!taps)
            return;
        // One span (the caller renders up to each event): rebuild each core's mix from the taps and the registers.
        for (size_t f = 0u; f < frames; ++f)
        {
            int32_t external[2] = {0, 0};
            for (uint32_t core = 0u; core < 2u; ++core)
            {
                int32_t sum[2] = {0, 0};
                for (uint32_t v = 0u; v < Spu2Mixer::kVoices; ++v)
                {
                    sum[0] += mixer.tap(core, v)[f * 2u];
                    sum[1] += mixer.tap(core, v)[f * 2u + 1u];
                }
                const uint32_t base = core * 0x400u, shared = 0x760u + core * 0x28u;
                const uint16_t mmix = mixer.read16(base + 0x198u), attr = mixer.read16(base + 0x19Au);
                for (uint32_t c = 0u; c < 2u; ++c)
                {
                    int64_t o = (mmix & (0x800u >> c)) ? sum[c] : 0;
                    if (mmix & (0x80u >> c))
                        o += (static_cast<int64_t>(external[c]) * static_cast<int16_t>(mixer.read16(shared + 8u + c * 2u))) >> 15;
                    const uint16_t mv = mixer.read16(shared + c * 2u);
                    const int32_t master = (mv & 0x8000u) ? 0 : static_cast<int16_t>(mv << 1u);
                    o = (std::clamp<int64_t>(o, -32768, 32767) * master) >> 15;
                    external[c] = (attr & 0x4000u) ? static_cast<int32_t>(o) : 0;
                }
            }
            ++tapChecked;
            if (external[0] != chunk[f * 2u] || external[1] != chunk[f * 2u + 1u])
                ++tapBad;
        }
    };
    const auto renderTo = [&](uint64_t sample) {
        while (mixer.position() < sample)
            renderCall(static_cast<size_t>(std::min<uint64_t>(block, sample - mixer.position())));
    };

    uint64_t records = 0u, events = 0u, replies = 0u, replyBad = 0u, replyLater = 0u, naxReads = 0u, naxOutside = 0u;
    struct Call
    {
        uint32_t seq, fn, entry;
    };
    std::vector<Call> calls;
    uint64_t lastSample = 0u;
    size_t pos = 64u;
    const auto t0 = Clock::now();
    while (pos + 8u <= trace.size())
    {
        const uint8_t type = trace[pos];
        const uint32_t size = get<uint32_t>(&trace[pos + 4u]);
        pos += 8u;
        if (pos + size > trace.size())
            break; // a run cut off mid-record
        const uint8_t *body = &trace[pos];
        pos += size;
        ++records;
        const bool event = type == kRecSpuWrite || type == kRecSpuPio || type == kRecSpuDma || type == kRecSpuDmaStart ||
                           type == kRecSpuReset;
        if (event)
        {
            const uint64_t at = get<uint64_t>(body);
            lastSample = std::max(lastSample, at);
            // Queue it; render the blocks that end at or before it first (taps: render up to it exactly).
            if (taps)
                renderTo(at);
            else
                while (at >= mixer.position() + block)
                    renderCall(block);
            ++events;
            if (ref && at < ref->base)
                std::fprintf(stderr, "record before the last reset at %llu\n", static_cast<unsigned long long>(at));
            switch (type)
            {
            case kRecSpuWrite:
            {
                const uint16_t offset = get<uint16_t>(body + 8u), value = get<uint16_t>(body + 10u);
                mixer.queueWrite(at, offset, value);
                if (ref)
                {
                    const auto r0 = Clock::now();
                    ref->spu.write16(kSpuBase + offset, value, ref->cycle(at));
                    ref->ms += msSince(r0);
                }
                break;
            }
            case kRecSpuPio:
            {
                const uint32_t core = get<uint32_t>(body + 8u);
                const uint32_t count = (size - 16u) / 2u;
                for (uint32_t i = 0u; i < count; ++i)
                    mixer.queueWrite(at, core * 0x400u + 0x1ACu, get<uint16_t>(body + 16u + i * 2u));
                if (ref)
                {
                    const auto r0 = Clock::now();
                    for (uint32_t i = 0u; i < count; ++i)
                        ref->spu.write16(kSpuBase + core * 0x400u + 0x1ACu, get<uint16_t>(body + 16u + i * 2u), ref->cycle(at));
                    ref->ms += msSince(r0);
                }
                break;
            }
            case kRecSpuDma:
            {
                const uint32_t core = get<uint32_t>(body + 8u), toSpu = get<uint32_t>(body + 12u);
                const uint32_t bytes = get<uint32_t>(body + 20u);
                if (toSpu)
                    mixer.queueDmaWrite(at, core, body + 24u, bytes);
                else
                    mixer.queueDmaRead(at, core, bytes);
                if (ref)
                {
                    const auto r0 = Clock::now();
                    if (toSpu)
                        ref->spu.dmaWrite(core, body + 24u, bytes, ref->cycle(at));
                    else
                    {
                        std::vector<uint8_t> scratch(bytes);
                        ref->spu.dmaRead(core, scratch.data(), bytes, ref->cycle(at));
                    }
                    ref->ms += msSince(r0);
                }
                break;
            }
            case kRecSpuDmaStart:
                mixer.queueDmaStart(at, get<uint32_t>(body + 8u));
                if (ref)
                {
                    const auto r0 = Clock::now();
                    ref->spu.advanceTo(ref->cycle(at));
                    ref->spu.dmaStarted(get<uint32_t>(body + 8u));
                    ref->ms += msSince(r0);
                }
                break;
            case kRecSpuReset:
                mixer.queueReset(at);
                if (ref)
                {
                    const auto r0 = Clock::now();
                    ref->spu.advanceTo(ref->cycle(at));
                    ref->spu.flushAudio();
                    ref->spu.reset();
                    ref->base = at;
                    ref->ms += msSince(r0);
                }
                break;
            }
            continue;
        }
        if (type == kRecSpuIrq)
            ++traceIrqs;
        else if (type == kRecRpcCall && get<uint32_t>(body + 24u) == kSdrSid && size >= 60u)
        {
            const uint32_t fn = get<uint32_t>(body + 28u);
            if (fn == 0x8040u || fn == 0x8060u)
            {
                // The IOP reads the registers somewhere between the call's sample and the reply's (the SPU2's clock
                // can move on inside the call): the check walks that range a sample at a time.
                renderTo(get<uint64_t>(body + 16u));
                calls.push_back({get<uint32_t>(body), fn, get<uint32_t>(body + 52u + 4u)});
            }
        }
        else if (type == kRecRpcReply && get<uint32_t>(body + 24u) == kSdrSid && size >= 52u)
        {
            const uint32_t seq = get<uint32_t>(body);
            const auto call = std::find_if(calls.begin(), calls.end(), [&](const Call &c) { return c.seq == seq; });
            if (call == calls.end())
                continue;
            const uint64_t replySample = get<uint64_t>(body + 16u);
            const uint32_t reply = get<uint32_t>(body + 48u);
            const uint32_t core = call->entry & 1u;
            // libsd reads NAX at 0x1C0 + voice * 0xC + 8; the game can ask for a "voice" past 23 (its unreduced
            // index, sfx.cpp startPartner), which reads whatever register lies there.
            const uint32_t voice = (call->entry >> 1u) & 0x1Fu;
            const auto expected = [&]() -> uint32_t {
                if (call->fn == 0x8040u)
                    return (static_cast<uint32_t>(mixer.read16(core * 0x400u + 0x342u)) << 16 | mixer.read16(core * 0x400u + 0x340u)) & 0xFFFFFFu;
                const uint32_t at = core * 0x400u + 0x1C0u + voice * 0xCu + 8u;
                return ((static_cast<uint32_t>(mixer.read16(at)) << 16) | mixer.read16(at + 2u)) << 1u;
            };
            uint32_t expect = expected();
            bool matched = expect == reply;
            if (mixer.position() < replySample)
                ++replyLater;
            while (!matched && mixer.position() < replySample)
            {
                renderCall(1u);
                expect = expected();
                matched = expect == reply;
            }
            if (call->fn == 0x8060u)
            {
                ++naxReads;
                if (voice >= Spu2Mixer::kVoices)
                    ++naxOutside;
            }
            ++replies;
            if (!matched)
            {
                if (!quiet && replyBad < 10u)
                    std::printf("  reply %s c%u entry %04x at sample %llu: trace %06x, mixer %06x\n",
                                call->fn == 0x8040u ? "ENDX" : "NAX", core, call->entry,
                                static_cast<unsigned long long>(replySample), reply, expect);
                ++replyBad;
            }
            calls.erase(call);
        }
    }
    // To the end of the reference PCM (the trace's last chunk of PCM is lost when the game quits), or the last event.
    const uint64_t end = std::max<uint64_t>(haveRef ? refFrames : 0u, lastSample);
    renderTo(end);
    const double wallMs = msSince(t0);
    if (ref)
    {
        const auto r0 = Clock::now();
        ref->spu.advanceTo(ref->cycle(end));
        ref->spu.flushAudio();
        ref->ms += msSince(r0);
    }

    const size_t frames = out.size() / 2u;
    std::printf("%s: %llu records, %llu SPU2 events, %zu frames rendered (%.1f s)%s\n", tracePath.c_str(),
                static_cast<unsigned long long>(records), static_cast<unsigned long long>(events), frames, frames / 48000.0,
                skip ? "" : ", no idle skip");
    bool pass = true;
    const auto compare = [&](const char *what, const int16_t *a, size_t aFrames, const int16_t *b, size_t bFrames) {
        const size_t n = std::min(aFrames, bFrames);
        size_t first = n, bad = 0u;
        int maxDiff = 0;
        for (size_t i = 0u; i < n * 2u; ++i)
            if (a[i] != b[i])
            {
                if (first == n)
                    first = i / 2u;
                ++bad;
                maxDiff = std::max(maxDiff, std::abs(a[i] - b[i]));
            }
        if (bad == 0u)
            std::printf("  %s: identical over %zu frames (from frame 0)\n", what, n);
        else
        {
            std::printf("  %s: DIFFERENT: %zu samples of %zu differ, first at frame %zu (%.4f s), largest difference %d\n",
                        what, bad, n * 2u, first, first / 48000.0, maxDiff);
            pass = false;
        }
    };
    if (haveRef)
        compare("mixer vs trace PCM", out.data(), frames, refPcm, refFrames);
    else
        std::printf("  no reference PCM (%s)\n", pcmPath.c_str());
    if (ref)
    {
        if (haveRef)
            compare("IopSpu2 replay vs trace PCM", ref->pcm.data(), ref->pcm.size() / 2u, refPcm, refFrames);
        compare("mixer vs IopSpu2 replay", out.data(), frames, ref->pcm.data(), ref->pcm.size() / 2u);
    }
    std::printf("  sdrdrv replies: %llu ENDX/NAX reads, %llu differ (NAX %llu, of them %llu past voice 23; %llu replies "
                "stamped after their call)\n",
                static_cast<unsigned long long>(replies), static_cast<unsigned long long>(replyBad),
                static_cast<unsigned long long>(naxReads), static_cast<unsigned long long>(naxOutside),
                static_cast<unsigned long long>(replyLater));
    if (replyBad != 0u)
        pass = false;
    std::printf("  IRQs: mixer %llu, trace %llu\n", static_cast<unsigned long long>(irqs), static_cast<unsigned long long>(traceIrqs));
    if (taps)
    {
        std::printf("  taps: %llu frames rebuilt from the voice taps, %llu differ\n", static_cast<unsigned long long>(tapChecked),
                    static_cast<unsigned long long>(tapBad));
        if (tapBad != 0u)
            pass = false;
    }
    const double perFrame = renderMs / (static_cast<double>(frames) / 800.0);
    std::printf("  render: %.1f ms for %.1f s of audio, %.4f ms per 1/60 s", renderMs, frames / 48000.0, perFrame);
    if (!blockMs.v.empty())
        std::printf(" (blocks of %zu: median %.4f, 99th percentile %.4f, longest %.4f ms at %.1f s)", block, blockMs.at(0.5),
                    blockMs.at(0.99), longestMs, longestAt / 48000.0);
    std::printf("; whole replay %.0f ms\n", wallMs);
    if (ref)
        std::printf("  IopSpu2 replay: %.1f ms, %.4f ms per 1/60 s\n", ref->ms,
                    ref->ms / (static_cast<double>(ref->pcm.size() / 2u) / 800.0));
    if (!outPath.empty())
        if (std::FILE *f = std::fopen(outPath.c_str(), "wb"))
        {
            std::fwrite(out.data(), sizeof(int16_t), out.size(), f);
            std::fclose(f);
        }
    std::printf("  %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
