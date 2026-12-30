// rc_music_replay (native sound batch 4, AUDIO_DESIGN.md 4.1 "music"): drives MusicHost with the MUSICIRX RPCs of an
// RC_AUDIO_TRACE, with the disc image for its reads, and compares what it does with what MUSICIRX.IRX did on the
// emulated path, as the trace holds it:
// - per RPC (SID 0x12345): the SPU2 register writes and transfers between the call and its reply, and the reply's 64
//   bytes (the three status words apart: they depend on when the stream thread last ran, and are counted on their own);
// - the stream thread's work (the ring loads, key-ons, refills, IRQ address moves: everything the music does outside
//   the RPCs, and the ends of its DMAs where they fall inside an sdrdrv RPC), iteration by iteration in order
//   (music_check.h GroupMatcher), with when each iteration ran against when the IRX's did;
// - the IRX's IRXTrace lines, if the trace holds them (text records "irx ..." from RC_MUSIC_SHADOW's witness hook);
// - the music itself: voice 23 of both cores, sample by sample, rendered from the host's events against the trace's.
//
// Two Spu2Mixers run side by side in blocks of --block samples: "ref" is fed the whole trace (the emulated path's
// SPU2, as rc_audio_replay shows it is), "host" the trace's records that are not the music's plus MusicHost's events.
// After each block the host is given voice 23's position on the host mixer (MusicHost::poll), so its refills are
// triggered by its own voices; an iteration Start asked for runs after the Start's reply, at the next block (the IRX's
// stream thread runs when the IOP gets time after the RPC, not in it).
//
// Alignment (default; --no-align turns it off): while MusicHost's events are the same as the IRX's, each is stamped
// at the sample of its IRX counterpart when that is later than the host's own: the stream thread's events against the
// IRX's stream-thread events in order, an RPC's against that RPC's (the IRX's writes come some samples into the RPC;
// its stream thread waits for its DMAs, the host's are instant), so that the two renders of voice 23 can be compared
// sample by sample. The key-on offsets (host's own - IRX's) are reported either way. The host is not polled while a
// key-on of its own is still queued (music_host.h, poll()).
//
// Pass: every RPC's writes and reply the same (status words 3-5 apart, counted: timing), every iteration the same, less
// than one iteration's worth of the IRX's stream left at the end, voice 23 within 1 (aligned), log lines the same if
// present, nothing unsupported, no disc failures.
//
// rc_music_replay <trace.rcat> --iso <image> [--block n] [--report n] [--no-align] [--no-pcm] [--quiet]
// rc_music_replay_faults (MusicHost built with RC_AUDIO_FAULTS) also takes --fault <wrong-ratio|sector-off-by-one|
// half-swap|ignore-pause>.
// Exit status: 0 when every check passes, 1 otherwise, 2 on bad arguments.

#include "../../audio/music_check.h"
#include "../../audio/music_disc.h"
#include "../../audio/music_host.h"
#include "../../audio/spu2_mixer.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#ifndef _WIN32
#define _fseeki64 fseeko // off_t has 64 bits on ARM64
#define _ftelli64 ftello
#endif

namespace
{
    using rc::audio::GroupMatcher;
    using rc::audio::MusicHost;
    using rc::audio::Spu2Mixer;
    using rc::audio::SpuEvent;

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
        kRecIopMem = 11,
    };
    constexpr uint32_t kSdrSid = 0x80000701u;
    constexpr uint32_t kDataPort = 0x1ACu;
    constexpr uint32_t kAttr = 0x19Au;
    constexpr uint32_t kKonHigh = 0x1A2u;
    constexpr uint32_t kMusicVoice = 23u;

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
        _fseeki64(file, 0, SEEK_END);
        const long long size = _ftelli64(file);
        _fseeki64(file, 0, SEEK_SET);
        out.resize(static_cast<size_t>(std::max(size, 0LL)));
        const size_t got = out.empty() ? 0u : std::fread(out.data(), 1u, out.size(), file);
        std::fclose(file);
        out.resize(got);
        return true;
    }

    struct Item
    {
        SpuEvent event;
        uint64_t sample = 0u;
        const uint8_t *data = nullptr;
        bool reset = false;
    };

    void feed(Spu2Mixer &mixer, const Item &item)
    {
        if (item.reset)
            mixer.queueReset(item.sample);
        else if (item.event.kind == SpuEvent::Write)
            mixer.queueWrite(item.sample, item.event.a, static_cast<uint16_t>(item.event.b));
        else if (item.event.kind == SpuEvent::DmaStart)
            mixer.queueDmaStart(item.sample, item.event.a);
        else
            mixer.queueDmaWrite(item.sample, item.event.a, item.data, item.event.b);
    }

    // MusicHost's SPU2: its events are recorded (for the comparison) and queued on the host mixer, stamped at the
    // mixer's position (or later: alignment), merged in time order with the trace's other records. Reads see the
    // host's own writes that are queued but not yet applied.
    struct HostPort final : rc::audio::Spu2Port
    {
        struct Pending
        {
            uint64_t at;
            SpuEvent event;
            std::vector<uint8_t> data;
        };

        Spu2Mixer &mixer;
        std::vector<SpuEvent> *unit = nullptr;
        std::deque<Pending> pending;
        std::map<uint32_t, std::pair<uint16_t, uint32_t>> pendingRegisters; // offset: last value, writes queued
        uint64_t floor = 0u;
        bool align = true;
        // Alignment: the IRX's stream-thread events in order with their samples; while the host's stream-thread
        // events are the same, each is stamped at its counterpart's sample (never earlier than the host's own).
        const std::vector<std::pair<SpuEvent, uint64_t>> *irxStream = nullptr;
        size_t streamCursor = 0u;
        bool streamUnit = false;
        // The same for an RPC's events: the IRX's events of the RPC being run, and how far the host's have matched.
        const std::vector<std::pair<SpuEvent, uint64_t>> *irxCall = nullptr;
        size_t callCursor = 0u;
        std::array<std::vector<uint64_t>, 2> irxKeyOns;
        std::array<size_t, 2> keyOns{};
        std::vector<int64_t> keyOnOffsets; // host (natural) - IRX, per key-on
        uint64_t reads = 0u, aligned = 0u, realigned = 0u;
        // An iteration's events are held here while it runs and stamped at its end, once the whole group has been
        // found in the IRX's stream (so that one differing iteration does not leave the rest unaligned).
        bool deferring = false;
        std::vector<Pending> deferred;

        static bool isKeyOn(const SpuEvent &event)
        {
            return event.kind == SpuEvent::Write && (event.a & ~0x400u) == kKonHigh && (event.b & (1u << (kMusicVoice - 16u))) != 0u;
        }
        bool keyOnPending() const
        {
            for (const Pending &p : pending)
                if (isKeyOn(p.event))
                    return true;
            return false;
        }

        explicit HostPort(Spu2Mixer &m) : mixer(m) {}

        // Stream-thread events: at the IRX's counterpart's sample when aligned, in order among themselves. An RPC's
        // events: at the call's sample, or at the IRX's counterpart's sample in the RPC when aligned (the IRX's RPC can
        // come in the middle of its stream thread's iteration, so they are not ordered after the stream's).
        uint64_t stamp(const SpuEvent &event)
        {
            uint64_t at = mixer.position();
            if (!streamUnit)
            {
                if (irxCall && callCursor < irxCall->size() && (*irxCall)[callCursor].first == event)
                {
                    if (align)
                        at = std::max(at, (*irxCall)[callCursor].second);
                    ++callCursor;
                }
                else
                    irxCall = nullptr; // the host's RPC differs: the rest at the call's sample
                return at;
            }
            at = std::max(at, floor);
            if (irxStream && streamCursor < irxStream->size() && (*irxStream)[streamCursor].first == event)
            {
                if (align)
                {
                    at = std::max(at, (*irxStream)[streamCursor].second);
                    ++aligned;
                }
                ++streamCursor;
            }
            floor = at;
            return at;
        }

        // Into the queue in time order (after the events stamped at the same sample).
        void enqueue(Pending &&p)
        {
            auto it = pending.end();
            while (it != pending.begin() && std::prev(it)->at > p.at)
                --it;
            pending.insert(it, std::move(p));
        }

        void record(const SpuEvent &event)
        {
            if (unit)
                unit->push_back(event);
        }

        void write16(uint32_t offset, uint16_t value) override
        {
            const SpuEvent event{SpuEvent::Write, offset, value, 0u};
            record(event);
            if ((offset & ~0x400u) == kKonHigh && (value & (1u << (kMusicVoice - 16u))) != 0u)
            {
                const uint32_t core = offset >> 10;
                const size_t n = keyOns[core]++;
                if (n < irxKeyOns[core].size())
                    keyOnOffsets.push_back(static_cast<int64_t>(mixer.position()) -
                                           static_cast<int64_t>(irxKeyOns[core][n]));
            }
            if (deferring)
                deferred.push_back({0u, event, {}});
            else
                enqueue({stamp(event), event, {}});
            auto &reg = pendingRegisters[offset];
            reg.first = value;
            ++reg.second;
        }

        uint16_t read16(uint32_t offset) override
        {
            ++reads;
            if (const auto it = pendingRegisters.find(offset); it != pendingRegisters.end())
                return it->second.first;
            flush(mixer.position());
            return mixer.read16(offset);
        }

        void dmaWrite(uint32_t core, const uint8_t *bytes, size_t count) override
        {
            const SpuEvent start{SpuEvent::DmaStart, core, 0u, 0u};
            const SpuEvent dma{SpuEvent::Dma, core, static_cast<uint32_t>(count), rc::audio::hashBytes(bytes, count)};
            record(start);
            record(dma);
            if (deferring)
            {
                deferred.push_back({0u, start, {}});
                deferred.push_back({0u, dma, std::vector<uint8_t>(bytes, bytes + count)});
                return;
            }
            enqueue({stamp(start), start, {}});
            enqueue({stamp(dma), dma, std::vector<uint8_t>(bytes, bytes + count)});
        }

        // The end of an iteration: where the IRX's stream has the same events, from there on.
        void placeDeferred()
        {
            deferring = false;
            if (align && irxStream && !deferred.empty())
            {
                const auto &irx = *irxStream;
                const size_t n = deferred.size();
                for (size_t k = streamCursor; k + n <= irx.size() && k < streamCursor + 400000u; ++k)
                {
                    size_t i = 0u;
                    while (i < n && irx[k + i].first == deferred[i].event)
                        ++i;
                    if (i == n)
                    {
                        realigned += k != streamCursor ? 1u : 0u;
                        streamCursor = k;
                        break;
                    }
                }
            }
            for (Pending &p : deferred)
            {
                p.at = stamp(p.event);
                enqueue(std::move(p));
            }
            deferred.clear();
        }

        // The host's events stamped up to sample, onto the mixer's queue.
        void flush(uint64_t sample)
        {
            while (!pending.empty() && pending.front().at <= sample)
            {
                const Pending &p = pending.front();
                if (p.event.kind == SpuEvent::Write)
                {
                    mixer.queueWrite(p.at, p.event.a, static_cast<uint16_t>(p.event.b));
                    const auto it = pendingRegisters.find(p.event.a);
                    if (it != pendingRegisters.end() && --it->second.second == 0u)
                        pendingRegisters.erase(it);
                }
                else if (p.event.kind == SpuEvent::DmaStart)
                    mixer.queueDmaStart(p.at, p.event.a);
                else
                    mixer.queueDmaWrite(p.at, p.event.a, p.data.data(), p.data.size());
                pending.pop_front();
            }
        }
    };

    const char *commandName(uint32_t function)
    {
        switch (function & 0xfff0u)
        {
        case MusicHost::kStart: return "Start";
        case MusicHost::kClose: return "Close";
        case MusicHost::kSwitch: return "Switch";
        case MusicHost::kPause: return "Pause";
        case MusicHost::kSetVol: return "SetVol";
        case MusicHost::kFileSize: return "FileSize";
        case MusicHost::kLastSector: return "LastSector";
        case MusicHost::kSwitchFront: return "SwitchFront";
        case MusicHost::kInit: return "Init";
        case MusicHost::kOpen: return "Open";
        case MusicHost::kTerm: return "Term";
        case MusicHost::kSwitchChannel: return "SwitchChannel";
        case MusicHost::kStop: return "Stop";
        case MusicHost::kStreamMode: return "StreamMode";
        case MusicHost::kOpenCd: return "OpenCD";
        default: return "?";
        }
    }

    struct Tally
    {
        uint64_t calls = 0u, same = 0u, writes = 0u, replies = 0u, status = 0u;
    };

    struct Pcm
    {
        uint64_t frames = 0u, music = 0u, differ = 0u, firstDiffer = ~0ull, accepted = 0u;
        int32_t maxDiff = 0;
        std::vector<std::pair<uint64_t, uint64_t>> runs; // differing frames: first sample, last sample, merged over gaps < 64
        std::vector<uint64_t> runCounts;
        void add(uint64_t sample)
        {
            if (!runs.empty() && sample <= runs.back().second + 64u)
            {
                runs.back().second = sample;
                ++runCounts.back();
                return;
            }
            runs.push_back({sample, sample});
            runCounts.push_back(1u);
        }
    };
}

int main(int argc, char **argv)
{
    std::string tracePath, isoPath;
    bool quiet = false, align = true, pcm = true;
    int reportMax = 10;
    uint32_t block = 16u;
    uint64_t listFrom = ~0ull, listTo = 0u; // --list from,to: the host's iterations and the IRX's stream events there
#ifdef RC_AUDIO_FAULTS
    MusicHost::Fault fault = MusicHost::Fault::None;
    std::string faultName;
#endif
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
        if (a == "--quiet")
            quiet = true;
        else if (a == "--iso")
            isoPath = next();
        else if (a == "--report")
            reportMax = std::atoi(next().c_str());
        else if (a == "--block")
            block = static_cast<uint32_t>(std::max(1, std::atoi(next().c_str())));
        else if (a == "--no-align")
            align = false;
        else if (a == "--no-pcm")
            pcm = false;
        else if (a == "--list")
        {
            const std::string range = next();
            listFrom = std::strtoull(range.c_str(), nullptr, 10);
            const size_t comma = range.find(',');
            listTo = comma == std::string::npos ? listFrom : std::strtoull(range.c_str() + comma + 1u, nullptr, 10);
        }
#ifdef RC_AUDIO_FAULTS
        else if (a == "--fault")
        {
            faultName = next();
            fault = faultName == "wrong-ratio" ? MusicHost::Fault::WrongRatio
                    : faultName == "sector-off-by-one" ? MusicHost::Fault::SectorOffByOne
                    : faultName == "half-swap" ? MusicHost::Fault::HalfSwap
                    : faultName == "ignore-pause" ? MusicHost::Fault::IgnorePause : MusicHost::Fault::None;
            if (fault == MusicHost::Fault::None)
            {
                std::fprintf(stderr, "unknown fault %s\n", faultName.c_str());
                return 2;
            }
        }
#endif
        else if (!a.empty() && a[0] != '-')
            tracePath = a;
        else
        {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            return 2;
        }
    }
    std::vector<uint8_t> trace;
    if (tracePath.empty() || isoPath.empty() || !readFile(tracePath, trace) || trace.size() < 64u ||
        std::memcmp(trace.data(), "RCAUDTR1", 8u) != 0)
    {
        std::fprintf(stderr, "usage: rc_music_replay <trace.rcat> --iso <disc image> [--block n] [--report n] [--no-align] [--no-pcm] [--quiet]\n");
        return 2;
    }
    rc::audio::MusicImageFile image(isoPath);
    if (!image.isOpen())
    {
        std::fprintf(stderr, "cannot read %s\n", isoPath.c_str());
        return 2;
    }

    // The records, once: their offsets, and the IRX's key-ons of voice 23 (outside the sdrdrv RPCs).
    struct Record
    {
        uint8_t type;
        uint32_t size;
        const uint8_t *body;
    };
    std::vector<Record> records;
    std::array<std::vector<uint64_t>, 2> irxKeyOns;
    std::vector<std::pair<SpuEvent, uint64_t>> irxStream; // the IRX's stream-thread events (as pass 2 classes them)
    std::vector<std::vector<std::pair<SpuEvent, uint64_t>>> irxRpc; // each MUSICIRX RPC's own events, in call order
    std::vector<std::pair<uint64_t, uint32_t>> musicCallList;          // each MUSICIRX RPC's call sample and command
    bool irxLines = false;
    {
        bool inSdr = false, inRpc = false, inMusicRpc = false;
        bool dmaOpen[2] = {false, false};
        uint16_t attrNow[2] = {0u, 0u};
        const auto streamEvent = [&](const SpuEvent &event, uint64_t sample) {
            bool isForeign = false;
            if (event.kind == SpuEvent::DmaStart && !inRpc)
                dmaOpen[event.a & 1u] = true;
            else if (event.kind == SpuEvent::Write && (event.a & ~0x400u) == kAttr)
            {
                const uint32_t core = event.a >> 10;
                if (dmaOpen[core] && (attrNow[core] & 0x30u) != 0u && event.b == (attrNow[core] & 0xffcfu))
                {
                    dmaOpen[core] = false;
                    isForeign = inRpc;
                }
                attrNow[core] = static_cast<uint16_t>(event.b);
            }
            if (!inRpc || isForeign)
                irxStream.push_back({event, sample});
            else if (inMusicRpc)
                irxRpc.back().push_back({event, sample});
        };
        size_t pos = get<uint32_t>(trace.data() + 12);
        while (pos + 8u <= trace.size())
        {
            const uint8_t type = trace[pos];
            const uint32_t size = get<uint32_t>(trace.data() + pos + 4u);
            if (pos + 8u + size > trace.size())
                break;
            const uint8_t *body = trace.data() + pos + 8u;
            records.push_back({type, size, body});
            pos += 8u + size;
            if (type == kRecRpcCall)
            {
                inRpc = true;
                inMusicRpc = get<uint32_t>(body + 24) == MusicHost::kSid;
                if (inMusicRpc)
                {
                    irxRpc.emplace_back();
                    musicCallList.push_back({get<uint64_t>(body + 16), get<uint32_t>(body + 28) & 0xfff0u});
                }
            }
            else if (type == kRecRpcReply)
                inRpc = inMusicRpc = false;
            else if (type == kRecText && size > 12u && std::memcmp(body + 8, "irx ", 4u) == 0)
                irxLines = true;
            else if (type == kRecSpuWrite)
                streamEvent({SpuEvent::Write, get<uint16_t>(body + 8), get<uint16_t>(body + 10), 0u}, get<uint64_t>(body));
            else if (type == kRecSpuPio)
                for (uint32_t i = 16u; i + 2u <= size; i += 2u)
                    streamEvent({SpuEvent::Write, get<uint32_t>(body + 8) * 0x400u + kDataPort, get<uint16_t>(body + i), 0u},
                                get<uint64_t>(body));
            else if (type == kRecSpuDma && get<uint32_t>(body + 12) != 0u)
                streamEvent({SpuEvent::Dma, get<uint32_t>(body + 8), get<uint32_t>(body + 20),
                             rc::audio::hashBytes(body + 24, get<uint32_t>(body + 20))},
                            get<uint64_t>(body));
            else if (type == kRecSpuDmaStart)
                streamEvent({SpuEvent::DmaStart, get<uint32_t>(body + 8), 0u, 0u}, get<uint64_t>(body));
            else if (type == kRecSpuReset)
                dmaOpen[0] = dmaOpen[1] = false, attrNow[0] = attrNow[1] = 0u;
            if (type == kRecRpcCall && get<uint32_t>(body + 24) == kSdrSid)
                inSdr = true;
            else if (type == kRecRpcReply && get<uint32_t>(body + 24) == kSdrSid)
                inSdr = false;
            else if (type == kRecSpuWrite && !inSdr)
            {
                const uint32_t offset = get<uint16_t>(body + 8);
                if ((offset & ~0x400u) == kKonHigh && (get<uint16_t>(body + 10) & (1u << (kMusicVoice - 16u))) != 0u)
                    irxKeyOns[offset >> 10].push_back(get<uint64_t>(body));
            }
        }
    }

    Spu2Mixer refMixer, hostMixer;
    refMixer.setTaps(pcm);
    hostMixer.setTaps(pcm);
    HostPort port(hostMixer);
    port.align = align;
    port.irxKeyOns = irxKeyOns;
    port.irxStream = &irxStream;
    rc::audio::MusicStreamCache cache(image);
    MusicHost host(port, cache);
#ifdef RC_AUDIO_FAULTS
    host.plantFault(fault);
#endif
    const auto report = [](const std::string &line) { std::printf("  %s\n", line.c_str()); };
    GroupMatcher<SpuEvent> stream("stream thread", report, reportMax);
    // An iteration the IRX ran after an RPC that stops, holds or switches the stream (or never ran), where the host ran
    // it before, is accepted when that RPC came within kPreempted samples after the host's: the IRX's IRQ was taken
    // (its reply's ring states show it) but the RPC ran before its stream thread's iteration. The trace's IRQ records
    // come up to one render batch (about 400 samples) late, so which came first is not known that closely. Aligned,
    // the host's iteration is held behind such an RPC when the trace shows the IRX's after it (advance()), so these
    // are met with --no-align or in the shadow.
    constexpr uint64_t kPreempted = 512u;
    const auto overtaken = [&musicCallList](uint64_t sample) {
        for (const auto &[at, function] : musicCallList)
            if (at >= sample && at <= sample + kPreempted && rc::audio::overtakesIteration(function))
                return true;
        return false;
    };
    // An RPC can also come in the middle of the IRX's iteration (the RPC thread has the higher priority): a channel
    // switch then takes effect between its right ring's refill and its left's, which the host, whose iteration is one
    // piece, cannot do; the host's refill is all of the old channel. The voice 23 samples of that half then differ
    // until it is refilled: accepted within kRingWindow samples (a race track's whole ring, the longest) after such
    // an iteration, counted.
    constexpr uint64_t kRingWindow = 20000u;
    std::vector<uint64_t> overtakenAt;
    stream.setExcuse([&overtaken, &overtakenAt](uint64_t sample) {
        const bool excused = overtaken(sample);
        if (excused)
            overtakenAt.push_back(sample);
        return excused;
    });
    // The log in two: the stream thread's and the IRQ callback's lines, and the RPCs' (how the two interleave is timing:
    // a SetVol every frame during a fade comes between the iterations at a different point on the host).
    GroupMatcher<std::string> lines("log", report, reportMax);
    GroupMatcher<std::string> rpcLines("rpc log", report, reportMax);
    lines.setExcuse(overtaken);
    lines.setSkipExcuse(rc::audio::splitInterruptLines);
    lines.setLooseEqual(rc::audio::samePlayPositionAside);
    std::vector<std::string> hostLines;
    host.setLog([&](const std::string &line) { hostLines.push_back(rc::audio::normalizeLine(line)); });

    std::map<uint32_t, Tally> tallies;
    Tally total;
    Pcm pcmStats;
    int reported = 0;
    uint64_t iterationsRun = 0u, foreign = 0u, musicIrqs = 0u;
    std::vector<int16_t> scratch(2u * 4096u);

    // The RPC in progress.
    bool inMusic = false, inSdr = false;
    uint32_t callFunction = 0u, callSeq = 0u;
    uint64_t callSample = 0u;
    size_t musicCalls = 0u;
    uint64_t heldBehindRpc = 0u;
    bool heldNow = false;
    size_t heldFor = 0u;
    uint64_t startupLines = 0u;
    std::vector<uint8_t> callSend;
    std::vector<SpuEvent> irxUnit, hostUnit;
    std::array<uint8_t, MusicHost::kReplyBytes> hostReply{};
    uint64_t holdUntil = 0u; // an iteration Start asked for waits for the end of the RPC
    bool foreignDma[2] = {false, false};
    uint16_t attr[2] = {0u, 0u};

    const auto runIteration = [&]() {
        std::vector<SpuEvent> events;
        port.unit = &events;
        port.streamUnit = true;
        port.deferring = true;
        hostLines.clear();
        host.runPending();
        port.placeDeferred();
        port.unit = nullptr;
        port.streamUnit = false;
        ++iterationsRun;
        if (hostMixer.position() >= listFrom && hostMixer.position() <= listTo)
        {
            std::printf("  list: host iteration %llu at %llu, %zu events:", static_cast<unsigned long long>(iterationsRun),
                        static_cast<unsigned long long>(hostMixer.position()), events.size());
            for (size_t i = 0u; i < events.size() && i < 8u; ++i)
                std::printf(" %s", rc::audio::describe(events[i]).c_str());
            std::printf("\n");
        }
        char label[48];
        std::snprintf(label, sizeof(label), "iteration %llu", static_cast<unsigned long long>(iterationsRun));
        stream.host(std::move(events), hostMixer.position(), label);
        if (irxLines && !hostLines.empty())
            lines.host(std::move(hostLines), hostMixer.position(), label);
        hostLines.clear();
    };

    const auto advance = [&](uint64_t sample) {
        while (refMixer.position() < sample)
        {
            const uint64_t from = refMixer.position();
            const size_t frames = static_cast<size_t>(std::min<uint64_t>(sample - from, block));
            port.flush(from + frames);
            refMixer.render(scratch.data(), frames);
            hostMixer.render(scratch.data(), frames);
            if (pcm)
                for (uint32_t core = 0u; core < 2u; ++core)
                {
                    const int32_t *a = refMixer.tap(core, kMusicVoice);
                    const int32_t *b = hostMixer.tap(core, kMusicVoice);
                    for (size_t f = 0u; f < frames; ++f)
                    {
                        bool music = false, differ = false;
                        for (size_t c = 0u; c < 2u; ++c)
                        {
                            const int32_t x = a[f * 2u + c], y = b[f * 2u + c];
                            music |= x != 0 || y != 0;
                            const int32_t d = x > y ? x - y : y - x;
                            pcmStats.maxDiff = std::max(pcmStats.maxDiff, d);
                            differ |= d > 1;
                        }
                        ++pcmStats.frames;
                        pcmStats.music += music ? 1u : 0u;
                        if (differ)
                        {
                            ++pcmStats.differ;
                            pcmStats.firstDiffer = std::min<uint64_t>(pcmStats.firstDiffer, from + f);
                            pcmStats.add(from + f);
                        }
                    }
                }
            // Positions from before the host's last key-on took effect are not the host's voice (MusicHost::poll).
            if (!port.keyOnPending())
                host.poll(hostMixer.nextAddress(0u, kMusicVoice), hostMixer.nextAddress(1u, kMusicVoice));
            // The IRQ callback's lines are a group of their own: the IRX's RPC can log between them and the iteration.
            if (irxLines && !hostLines.empty())
                lines.host(std::move(hostLines), hostMixer.position(), "callback");
            hostLines.clear();
            // Aligned: the IRX's next iteration comes after the next MUSICIRX RPC in the trace, so it ran after that RPC
            // (which may stop, hold or switch the stream); the host's waits for it too.
            // Only behind that one RPC: once it is done the IRX's thread runs (a stop's iteration does nothing).
            const bool behindRpc = align && musicCalls < musicCallList.size() && port.streamCursor < irxStream.size() &&
                                   musicCallList[musicCalls].first <= irxStream[port.streamCursor].second &&
                                   (!heldNow || musicCalls == heldFor);
            if (host.iterationPending() && hostMixer.position() > holdUntil)
            {
                if (!behindRpc)
                    runIteration();
                else if (!heldNow)
                {
                    ++heldBehindRpc;
                    heldFor = musicCalls;
                }
                heldNow = behindRpc;
            }
        }
    };

    for (const Record &r : records)
    {
        const uint8_t *body = r.body;
        const uint32_t size = r.size;
        std::vector<Item> items;
        switch (r.type)
        {
        case kRecSpuWrite:
            items.push_back({{SpuEvent::Write, get<uint16_t>(body + 8), get<uint16_t>(body + 10), 0u}, get<uint64_t>(body)});
            break;
        case kRecSpuPio:
        {
            const uint32_t core = get<uint32_t>(body + 8);
            for (uint32_t i = 16u; i + 2u <= size; i += 2u)
                items.push_back({{SpuEvent::Write, core * 0x400u + kDataPort, get<uint16_t>(body + i), 0u}, get<uint64_t>(body)});
            break;
        }
        case kRecSpuDma:
            if (get<uint32_t>(body + 12) != 0u)
            {
                const uint32_t bytes = get<uint32_t>(body + 20);
                items.push_back({{SpuEvent::Dma, get<uint32_t>(body + 8), bytes, rc::audio::hashBytes(body + 24, bytes)},
                                 get<uint64_t>(body), body + 24});
            }
            break;
        case kRecSpuDmaStart:
            items.push_back({{SpuEvent::DmaStart, get<uint32_t>(body + 8), 0u, 0u}, get<uint64_t>(body)});
            break;
        case kRecSpuReset:
            items.push_back({{}, get<uint64_t>(body), nullptr, true});
            break;
        case kRecSpuIrq:
            musicIrqs += inSdr || inMusic ? 0u : 1u;
            break;
        case kRecText:
            // The module's start (its loader and RPC server thread) logs before the first RPC; the host has none.
            if (size > 12u && std::memcmp(body + 8, "irx ", 4u) == 0 && musicCalls == 0u)
                ++startupLines;
            else if (size > 12u && std::memcmp(body + 8, "irx ", 4u) == 0)
            {
                // Inside a MUSICIRX RPC the lines are the RPC's (but an IRQ callback's, an interrupt, can come there too).
                std::string line = rc::audio::normalizeLine(std::string(reinterpret_cast<const char *>(body + 12), size - 12u));
                if (inMusic && !rc::audio::isCallbackLine(line))
                    rpcLines.reference(std::move(line), get<uint64_t>(body));
                else
                    lines.reference(std::move(line), get<uint64_t>(body));
            }
            break;
        case kRecRpcCall:
        {
            const uint32_t sid = get<uint32_t>(body + 24);
            if (sid == MusicHost::kSid && get<uint64_t>(body + 16) >= listFrom && get<uint64_t>(body + 16) <= listTo)
                std::printf("  list: rpc %04x(%d) at %llu\n", get<uint32_t>(body + 28), get<int32_t>(body + 52),
                            static_cast<unsigned long long>(get<uint64_t>(body + 16)));
            if (sid == kSdrSid)
                inSdr = true;
            else if (sid == MusicHost::kSid)
            {
                callSample = get<uint64_t>(body + 16);
                advance(callSample);
                inMusic = true;
                callSeq = get<uint32_t>(body);
                callFunction = get<uint32_t>(body + 28);
                callSend.assign(body + 52, body + size);
                irxUnit.clear();
                hostUnit.clear();
                hostLines.clear();
                port.unit = &hostUnit;
                port.irxCall = musicCalls < irxRpc.size() ? &irxRpc[musicCalls] : nullptr;
                port.callCursor = 0u;
                ++musicCalls;
                hostReply = host.call(callFunction, callSend.data(), callSend.size());
                port.unit = nullptr;
                port.irxCall = nullptr;
                if (irxLines && !hostLines.empty())
                {
                    char label[48];
                    std::snprintf(label, sizeof(label), "rpc %u %04x", callSeq, callFunction);
                    rpcLines.host(std::move(hostLines), callSample, label);
                }
                hostLines.clear();
                if (host.iterationPending())
                    holdUntil = ~0ull;
            }
            break;
        }
        case kRecRpcReply:
        {
            const uint32_t sid = get<uint32_t>(body + 24);
            if (sid == kSdrSid)
                inSdr = false;
            else if (sid == MusicHost::kSid && inMusic)
            {
                inMusic = false;
                const uint64_t replySample = get<uint64_t>(body + 16);
                if (holdUntil == ~0ull)
                    holdUntil = replySample;
                const uint32_t replySize = std::min<uint32_t>(std::min<uint32_t>(get<uint32_t>(body + 36), size - 48u),
                                                              static_cast<uint32_t>(MusicHost::kReplyBytes));
                const uint8_t *replyBytes = body + 48;
                const bool writesSame = rc::audio::firstDifference(hostUnit, irxUnit) < 0;
                bool replySame = true, statusSame = true;
                for (uint32_t w = 0u; w * 4u + 4u <= replySize; ++w)
                {
                    const bool same = std::memcmp(hostReply.data() + w * 4u, replyBytes + w * 4u, 4u) == 0;
                    if (w >= 3u && w <= 5u)
                        statusSame &= same;
                    else
                        replySame &= same;
                }
                for (Tally *tally : {&tallies[callFunction & 0xfff0u], &total})
                {
                    ++tally->calls;
                    tally->same += writesSame && replySame && statusSame ? 1u : 0u;
                    tally->writes += writesSame ? 0u : 1u;
                    tally->replies += replySame ? 0u : 1u;
                    tally->status += statusSame ? 0u : 1u;
                }
                if ((!writesSame || !replySame || !statusSame) && reported < reportMax)
                {
                    ++reported;
                    int32_t data = 0;
                    if (callSend.size() >= 4u)
                        std::memcpy(&data, callSend.data(), 4u);
                    std::printf("  rpc %u %04x %s(%d) at sample %llu differs\n", callSeq, callFunction, commandName(callFunction), data,
                                static_cast<unsigned long long>(callSample));
                    if (!writesSame)
                        std::printf("    writes: %s\n", rc::audio::describeDifference(hostUnit, irxUnit).c_str());
                    if (!replySame || !statusSame)
                    {
                        std::printf("    reply: host");
                        for (uint32_t w = 0u; w < 8u; ++w)
                            std::printf(" %x", get<uint32_t>(hostReply.data() + w * 4u));
                        std::printf(" | IRX");
                        for (uint32_t w = 0u; w < 8u && w * 4u + 4u <= replySize; ++w)
                            std::printf(" %x", get<uint32_t>(replyBytes + w * 4u));
                        std::printf("\n");
                    }
                }
            }
            break;
        }
        default:
            break;
        }
        for (Item &item : items)
        {
            advance(item.sample);
            feed(refMixer, item);
            bool music = false, toStream = false;
            if (item.reset)
            {
                attr[0] = attr[1] = 0u;
                foreignDma[0] = foreignDma[1] = false;
            }
            else
            {
                bool isForeign = false;
                if (item.event.kind == SpuEvent::DmaStart && !inMusic && !inSdr)
                    foreignDma[item.event.a & 1u] = true;
                else if (item.event.kind == SpuEvent::Write && (item.event.a & ~0x400u) == kAttr)
                {
                    const uint32_t core = item.event.a >> 10;
                    if (foreignDma[core] && (attr[core] & 0x30u) != 0u && item.event.b == (attr[core] & 0xffcfu))
                    {
                        foreignDma[core] = false;
                        isForeign = inSdr || inMusic;
                        foreign += isForeign ? 1u : 0u;
                    }
                    attr[core] = static_cast<uint16_t>(item.event.b);
                }
                if (inMusic)
                {
                    music = true;
                    toStream = isForeign;
                    if (!isForeign)
                        irxUnit.push_back(item.event);
                }
                else if (inSdr)
                    music = toStream = isForeign;
                else
                    music = toStream = true;
            }
            if (toStream)
            {
                if (item.sample >= listFrom && item.sample <= listTo && (item.event.kind != SpuEvent::Write || item.event.a != kDataPort))
                    std::printf("  list: IRX at %llu %s\n", static_cast<unsigned long long>(item.sample), rc::audio::describe(item.event).c_str());
                stream.reference(item.event, item.sample);
            }
            if (!music)
            {
                port.flush(item.sample);
                feed(hostMixer, item);
            }
        }
    }
    stream.finish();
    lines.finish();
    rpcLines.finish();
    for (size_t i = 0u; i < pcmStats.runs.size(); ++i)
        for (const uint64_t at : overtakenAt)
            if (pcmStats.runs[i].first >= at && pcmStats.runs[i].second <= at + kRingWindow)
            {
                pcmStats.accepted += pcmStats.runCounts[i];
                break;
            }

    const auto &s = stream.stats();
    const auto &l = lines.stats();
    if (!quiet)
    {
        std::printf("%-20s %8s %8s %8s %8s %8s\n", "command", "calls", "same", "writes", "reply", "status");
        for (const auto &[function, tally] : tallies)
            std::printf("%04x %-15s %8llu %8llu %8llu %8llu %8llu\n", function, commandName(function),
                        static_cast<unsigned long long>(tally.calls), static_cast<unsigned long long>(tally.same),
                        static_cast<unsigned long long>(tally.writes), static_cast<unsigned long long>(tally.replies),
                        static_cast<unsigned long long>(tally.status));
        std::printf("stream thread: %llu iterations, %llu the same, %llu differ (%llu found further on, %llu not found; accepted: %llu "
                    "overtaken by an RPC within %llu samples and %llu resyncs after them); %llu SPU2 events matched, %llu of the IRX's "
                    "skipped (%llu of them accepted), %llu left at the end; host - IRX start: min %lld, max %lld, mean %.1f samples; "
                    "%llu iterations held behind an RPC, %llu realigned\n",
                    static_cast<unsigned long long>(s.groups), static_cast<unsigned long long>(s.same),
                    static_cast<unsigned long long>(s.differ), static_cast<unsigned long long>(s.resynced),
                    static_cast<unsigned long long>(s.unmatched), static_cast<unsigned long long>(s.excused),
                    static_cast<unsigned long long>(kPreempted), static_cast<unsigned long long>(s.excusedResynced),
                    static_cast<unsigned long long>(s.items), static_cast<unsigned long long>(s.referenceSkipped),
                    static_cast<unsigned long long>(s.excusedSkipped), static_cast<unsigned long long>(s.referenceLeft),
                    static_cast<long long>(s.latencyMin), static_cast<long long>(s.latencyMax),
                    s.latencyCount ? s.latencySum / static_cast<double>(s.latencyCount) : 0.0,
                    static_cast<unsigned long long>(heldBehindRpc), static_cast<unsigned long long>(port.realigned));
        std::printf("key-ons of voice 23: host %zu/%zu, IRX %zu/%zu (core 0/1); host - IRX:", port.keyOns[0], port.keyOns[1],
                    irxKeyOns[0].size(), irxKeyOns[1].size());
        for (size_t i = 0u; i < port.keyOnOffsets.size() && i < 12u; ++i)
            std::printf(" %lld", static_cast<long long>(port.keyOnOffsets[i]));
        std::printf("%s (%s)\n", port.keyOnOffsets.size() > 12u ? " ..." : "", align ? "aligned to the IRX's" : "not aligned");
        if (pcm)
            std::printf("voice 23 PCM: %llu frames, %llu with music, %llu differ by more than 1 (first at sample %lld), largest difference %d; %llu "
                        "of them within %llu samples after an iteration an RPC overtook (accepted)\n",
                        static_cast<unsigned long long>(pcmStats.frames), static_cast<unsigned long long>(pcmStats.music),
                        static_cast<unsigned long long>(pcmStats.differ),
                        pcmStats.firstDiffer == ~0ull ? -1LL : static_cast<long long>(pcmStats.firstDiffer), pcmStats.maxDiff,
                        static_cast<unsigned long long>(pcmStats.accepted), static_cast<unsigned long long>(kRingWindow));
        if (irxLines)
        {
            const auto &r = rpcLines.stats();
            std::printf("log lines of the RPCs: %llu groups, %llu the same, %llu differ (%llu found further on, %llu not found); %llu lines "
                        "matched, %llu of the IRX's skipped, %llu left\n",
                        static_cast<unsigned long long>(r.groups), static_cast<unsigned long long>(r.same),
                        static_cast<unsigned long long>(r.differ), static_cast<unsigned long long>(r.resynced),
                        static_cast<unsigned long long>(r.unmatched), static_cast<unsigned long long>(r.items),
                        static_cast<unsigned long long>(r.referenceSkipped), static_cast<unsigned long long>(r.referenceLeft));
        }
        if (irxLines)
            std::printf("log lines of the stream thread: %llu groups, %llu the same, %llu differ (%llu found further on, %llu not found; accepted: %llu "
                        "overtaken, %llu resyncs after them, %llu split interrupts, %llu play position only); %llu lines matched, %llu of the IRX's skipped (%llu "
                        "of them accepted), %llu left; %llu start-up lines (before the first RPC) not compared\n",
                        static_cast<unsigned long long>(l.groups), static_cast<unsigned long long>(l.same),
                        static_cast<unsigned long long>(l.differ), static_cast<unsigned long long>(l.resynced),
                        static_cast<unsigned long long>(l.unmatched), static_cast<unsigned long long>(l.excused),
                        static_cast<unsigned long long>(l.excusedResynced), static_cast<unsigned long long>(l.split),
                        static_cast<unsigned long long>(l.loose), static_cast<unsigned long long>(l.items), static_cast<unsigned long long>(l.referenceSkipped),
                        static_cast<unsigned long long>(l.excusedSkipped), static_cast<unsigned long long>(l.referenceLeft),
                        static_cast<unsigned long long>(startupLines));
        else
            std::printf("log lines: none in this trace (RC_MUSIC_SHADOW's witness writes them)\n");
        std::printf("host: %llu IRQ callbacks, %llu iterations, %llu sectors read (cache %llu hits, %llu misses), %llu disc failures, "
                    "%llu unsupported, %llu status timeouts; IRX: %llu IRQs outside the RPCs, %llu DMA ends inside an RPC\n",
                    static_cast<unsigned long long>(host.callbacks()), static_cast<unsigned long long>(host.iterations()),
                    static_cast<unsigned long long>(host.sectorsRead()), static_cast<unsigned long long>(cache.hits()),
                    static_cast<unsigned long long>(cache.misses()), static_cast<unsigned long long>(host.discFailures()),
                    static_cast<unsigned long long>(host.unsupported()), static_cast<unsigned long long>(host.timeouts()),
                    static_cast<unsigned long long>(musicIrqs), static_cast<unsigned long long>(foreign));
    }
    // The trace's last iteration can be cut off by the end of the run: what is left after the last host iteration
    // is not a failure if it is less than one iteration's worth (reported above as "left at the end").
    const bool streamPass = s.differ == s.excused + s.excusedResynced + s.split && s.unmatched == s.excused &&
                            s.referenceSkipped == s.excusedSkipped && s.referenceLeft < 2400u;
    // Status words 3-5 of a reply (the state struct's status and ring states) depend on whether the IRX's stream
    // thread had run its iteration when the RPC came: a timing difference, accepted and counted. The game reads only
    // word 0 (MusicRPC returns the reply's first word).
    const bool rpcPass = total.calls != 0u && total.writes == 0u && total.replies == 0u;
    const uint64_t statusOnly = total.calls - total.same;
    const bool pcmPass = !pcm || !align || pcmStats.differ == pcmStats.accepted;
    const bool linesPass = !irxLines || (lines.pass() && rpcLines.pass());
    const bool pass = rpcPass && streamPass && pcmPass && linesPass && host.unsupported() == 0u && host.discFailures() == 0u;
    const std::string pcmText = !pcm ? "not compared" : !align ? "not aligned" : !pcmPass ? "DIFFERS" : pcmStats.accepted == 0u ? "within 1" :
        "within 1 but for " + std::to_string(pcmStats.accepted) + " frames after overtaken iterations (accepted)";
    std::printf("%s: %llu MUSICIRX RPCs, %llu identical, %llu%s with only status words differing (accepted); stream thread %llu/%llu "
                "iterations identical (%llu overtaken by an RPC, accepted); PCM %s; log %s (%llu split interrupts, %llu overtaken, "
                "%llu play position only, accepted): %s\n",
                tracePath.c_str(), static_cast<unsigned long long>(total.calls), static_cast<unsigned long long>(total.same),
                static_cast<unsigned long long>(rpcPass ? statusOnly : total.status), rpcPass ? "" : " at most",
                static_cast<unsigned long long>(s.same), static_cast<unsigned long long>(s.groups),
                static_cast<unsigned long long>(s.excused + s.excusedResynced),
                pcmText.c_str(),
                irxLines ? (linesPass ? "same" : "DIFFERS") : "absent", static_cast<unsigned long long>(lines.stats().split),
                static_cast<unsigned long long>(lines.stats().excused + lines.stats().excusedResynced),
                static_cast<unsigned long long>(lines.stats().loose), pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
