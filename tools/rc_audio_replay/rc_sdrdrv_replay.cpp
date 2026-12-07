// rc_sdrdrv_replay (native sound batch 3, AUDIO_DESIGN.md 4.1 "driver"): drives SdrdrvHost with the sdrdrv RPCs of an
// RC_AUDIO_TRACE and compares, RPC by RPC, the SPU2 register writes and transfers it makes with the ones the trace
// holds between that call and its reply (what SDRDRV.IRX + LIBSD.IRX made on the emulated path), and its reply bytes
// with the trace's. No game is needed, so the traces are a regression test for the host driver.
//
// The SPU2 behind the host is a Spu2Mixer that is fed the trace itself, record by record at the record's sample (as
// rc_audio_replay feeds it), so the host's register reads (ENDX, NAX, ATTR, the read-backs of sceSdInit) see the
// state the IRX saw. Inside an RPC each host write is matched with the trace's next record; a match moves the mixer
// to that record's sample, so the reads that follow are taken where the IRX took them.
//
// Timing, the two places it shows:
// - The SPU2's clock moves inside an RPC, and a GetSwitch (ENDX) or GetAddr (NAX) reply depends on the sample it was
//   read at, which the trace does not hold (only the call's and the reply's sample). A reply that differs at the
//   call's sample is tried again at each later sample up to the reply's; "later" in the result counts those.
// - A DMA ends with libsd's interrupt handler clearing ATTR's transfer bits. That write falls in the RPC that
//   started the DMA or in the VoiceTransStatus that waits for it; the host is given its interrupt where the trace
//   shows it (transferInterrupt), or runs it in the status call.
// - The music driver (MUSICIRX) starts DMAs of its own through libsd. The interrupt that ends one can be served while
//   an sdrdrv RPC runs: its ATTR write (the transfer bits of a DMA started outside the sdrdrv RPCs, cleared) is then
//   inside that RPC without being sdrdrv's. It is left out of the comparison and counted.
//
// IOP RAM: a trace written since batch 3 holds each ProcBatch's records (record type 11). For an older trace the
// batch is rebuilt from the trace's own writes, which checks the count and the reply only ("batches inferred").
// VoiceTrans's sample data is the trace's own DMA record: its address and length are checked, its bytes trivially.
//
// rc_sdrdrv_replay <trace.rcat> [--quiet] [--report <n>]     n: differences printed in full (default 10)
// rc_sdrdrv_replay_faults (SdrdrvHost built with RC_AUDIO_FAULTS) also takes --fault <switch-order|drop-batch|
// endx-reply|stale-reply|addr-mask>.
//
// Exit status: 0 when every sdrdrv RPC's writes, transfers and reply are identical, 1 otherwise.

#include "../../audio/sdrdrv_check.h"
#include "../../audio/sdrdrv_host.h"
#include "../../audio/spu2_mixer.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace
{
    using rc::audio::SdrdrvHost;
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
    constexpr uint32_t kDataPort = 0x1ACu;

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

    // One SPU2 record of the trace as the mixer and the comparison need it.
    struct Item
    {
        SpuEvent event;
        uint64_t sample = 0u;
        const uint8_t *data = nullptr; // Dma: the bytes
        bool reset = false;
        bool foreign = false; // inside an sdrdrv RPC, but the end of a DMA the music driver started
    };

    struct Replay : rc::audio::Spu2Port, rc::audio::IopRam
    {
        Spu2Mixer mixer;
        std::vector<int16_t> scratch = std::vector<int16_t>(2u * 4096u);

        // The RPC being replayed: the trace's records in it, how many the host has matched, the host's own list.
        std::vector<Item> window;
        size_t matched = 0u;
        bool diverged = false;
        std::vector<SpuEvent> hostEvents;
        uint64_t reads = 0u;

        std::map<uint32_t, std::vector<uint8_t>> iopMemory; // the latest type 11 record per address
        std::vector<uint8_t> inferredBatch;                 // an old trace: the batch rebuilt from the window
        uint32_t inferredAddress = 0u;

        void renderTo(uint64_t sample)
        {
            while (mixer.position() < sample)
            {
                const size_t frames = static_cast<size_t>(std::min<uint64_t>(sample - mixer.position(), scratch.size() / 2u));
                mixer.render(scratch.data(), frames);
            }
        }

        void feed(const Item &item)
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

        // A host event: if it is the trace's next one, the mixer takes the trace's record and moves to its sample.
        void host(const SpuEvent &event)
        {
            hostEvents.push_back(event);
            while (matched < window.size() && window[matched].foreign && !(window[matched].event == event))
            {
                feed(window[matched]);
                renderTo(window[matched].sample);
                ++matched;
            }
            if (!diverged && matched < window.size() && window[matched].event == event)
            {
                feed(window[matched]);
                renderTo(window[matched].sample);
                ++matched;
            }
            else
                diverged = true;
        }

        void write16(uint32_t offset, uint16_t value) override { host({SpuEvent::Write, offset, value, 0u}); }
        uint16_t read16(uint32_t offset) override
        {
            ++reads;
            return mixer.read16(offset);
        }
        void dmaWrite(uint32_t core, const uint8_t *bytes, size_t count) override
        {
            host({SpuEvent::DmaStart, core, 0u, 0u});
            host({SpuEvent::Dma, core, static_cast<uint32_t>(count), rc::audio::hashBytes(bytes, count)});
        }

        bool read(uint32_t address, void *destination, size_t bytes) override
        {
            if (const auto it = iopMemory.find(address); it != iopMemory.end() && it->second.size() >= bytes)
            {
                std::memcpy(destination, it->second.data(), bytes);
                return true;
            }
            if (address == inferredAddress && inferredBatch.size() >= bytes && bytes != 0u)
            {
                std::memcpy(destination, inferredBatch.data(), bytes);
                return true;
            }
            // Sample data: the trace's own DMA record stands in for the IOP RAM it was read from.
            for (size_t i = matched; i < window.size(); ++i)
                if (window[i].event.kind == SpuEvent::Dma && window[i].event.b == bytes)
                {
                    std::memcpy(destination, window[i].data, bytes);
                    return true;
                }
            return false;
        }
        bool write(uint32_t, const void *, size_t) override { return false; }
    };

    // A batch that would make the window's writes, for a trace without the batch's bytes: SetParam records of the
    // voice registers (all the game's batches are). False if a write is not one of those.
    bool inferBatch(const std::vector<Item> &window, std::vector<uint8_t> &batch)
    {
        batch.clear();
        for (const Item &item : window)
        {
            const uint32_t offset = item.event.a;
            if (item.reset || item.event.kind != SpuEvent::Write || offset >= 0x760u || (offset & 0x3ffu) >= 0x180u)
                return false;
            const uint16_t record[2] = {1u, static_cast<uint16_t>(((offset & 0xeu) >> 1) << 8 | ((offset & 0x1f0u) >> 4) << 1 |
                                                                 (offset >> 10))};
            const uint32_t value = item.event.b;
            batch.insert(batch.end(), reinterpret_cast<const uint8_t *>(record), reinterpret_cast<const uint8_t *>(record) + 4u);
            batch.insert(batch.end(), reinterpret_cast<const uint8_t *>(&value), reinterpret_cast<const uint8_t *>(&value) + 4u);
        }
        return true;
    }

    struct Tally
    {
        uint64_t calls = 0u, same = 0u, writes = 0u, replies = 0u, later = 0u;
    };

    const char *commandName(uint32_t function)
    {
        switch (function & 0xfff0u)
        {
        case 0x8000u: return "Init";
        case 0x8010u: return "SetParam";
        case 0x8020u: return "GetParam";
        case 0x8030u: return "SetSwitch";
        case 0x8040u: return "GetSwitch";
        case 0x8050u: return "SetAddr";
        case 0x8060u: return "GetAddr";
        case 0x8070u: return "SetCoreAttr";
        case 0x80b0u: return "ProcBatch";
        case 0x80d0u: return "VoiceTrans";
        case 0x80f0u: return "VoiceTransStatus";
        case 0x8130u: return "SetEffectAttr";
        case 0x8150u: return "ClearEffectWorkArea";
        default: return "?";
        }
    }
}

int main(int argc, char **argv)
{
    std::string tracePath;
    bool quiet = false;
    int reportMax = 10;
#ifdef RC_AUDIO_FAULTS
    SdrdrvHost::Fault fault = SdrdrvHost::Fault::None;
#endif
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
        if (a == "--quiet")
            quiet = true;
        else if (a == "--report")
            reportMax = std::atoi(next().c_str());
#ifdef RC_AUDIO_FAULTS
        else if (a == "--fault")
        {
            const std::string f = next();
            fault = f == "switch-order" ? SdrdrvHost::Fault::SwitchOrder : f == "drop-batch" ? SdrdrvHost::Fault::DropBatchEntry
                    : f == "endx-reply" ? SdrdrvHost::Fault::EndxReply : f == "stale-reply" ? SdrdrvHost::Fault::StaleReply
                    : f == "addr-mask" ? SdrdrvHost::Fault::AddrMask : SdrdrvHost::Fault::None;
            if (fault == SdrdrvHost::Fault::None)
            {
                std::fprintf(stderr, "unknown fault %s\n", f.c_str());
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
    if (tracePath.empty() || !readFile(tracePath, trace) || trace.size() < 64u || std::memcmp(trace.data(), "RCAUDTR1", 8u) != 0)
    {
        std::fprintf(stderr, "usage: rc_sdrdrv_replay <trace.rcat> [--quiet] [--report n]\n");
        return 2;
    }

    Replay replay;
    SdrdrvHost host(replay, replay);
#ifdef RC_AUDIO_FAULTS
    host.plantFault(fault);
#endif
    std::map<uint32_t, Tally> tallies;
    Tally total;
    uint64_t inferred = 0u, batches = 0u, foreign = 0u;
    // A DMA started outside the sdrdrv RPCs (MUSICIRX fills its rings' first halves that way) ends, like any, with
    // libsd's interrupt handler clearing ATTR's transfer bits; the interrupt can be served while an sdrdrv RPC runs.
    bool foreignDma[2] = {false, false};
    uint16_t attr[2] = {0u, 0u};
    int reported = 0;

    bool inCall = false;
    uint32_t callFunction = 0u, callSeq = 0u;
    uint64_t callSample = 0u;
    std::vector<uint8_t> callSend;

    size_t pos = get<uint32_t>(trace.data() + 12);
    while (pos + 8u <= trace.size())
    {
        const uint8_t type = trace[pos];
        const uint32_t size = get<uint32_t>(trace.data() + pos + 4u);
        pos += 8u;
        if (pos + size > trace.size())
            break;
        const uint8_t *body = trace.data() + pos;
        pos += size;

        std::vector<Item> items;
        switch (type)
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
            if (get<uint32_t>(body + 12) != 0u) // to the SPU2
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
        case kRecIopMem:
            replay.iopMemory[get<uint32_t>(body + 8)].assign(body + 16, body + 16 + get<uint32_t>(body + 12));
            break;
        case kRecRpcCall:
            if (get<uint32_t>(body + 24) == SdrdrvHost::kSid)
            {
                inCall = true;
                callSeq = get<uint32_t>(body);
                callSample = get<uint64_t>(body + 16);
                callFunction = get<uint32_t>(body + 28);
                callSend.assign(body + 52, body + size);
                replay.window.clear();
            }
            break;
        case kRecRpcReply:
            if (get<uint32_t>(body + 24) == SdrdrvHost::kSid && inCall)
            {
                inCall = false;
                const uint64_t replySample = get<uint64_t>(body + 16);
                const uint32_t replySize = std::min<uint32_t>(get<uint32_t>(body + 36), size - 48u);
                const uint8_t *replyBytes = body + 48;

                // An old trace: the batch's records are not in it.
                replay.inferredBatch.clear();
                if ((callFunction & 0xfff0u) == SdrdrvHost::kProcBatch && callSend.size() >= 16u)
                {
                    ++batches;
                    const uint32_t address = get<uint32_t>(callSend.data() + 4);
                    const uint32_t count = get<uint32_t>(callSend.data() + 12);
                    const auto it = replay.iopMemory.find(address);
                    if (it == replay.iopMemory.end() || it->second.size() < static_cast<size_t>(count) * 8u)
                    {
                        ++inferred;
                        replay.iopMemory.erase(address);
                        replay.inferredAddress = address;
                        if (!inferBatch(replay.window, replay.inferredBatch) || replay.inferredBatch.size() != static_cast<size_t>(count) * 8u)
                            replay.inferredBatch.assign(static_cast<size_t>(count) * 8u, 0u);
                    }
                }

                replay.renderTo(callSample);
                const SdrdrvHost before = host;
                const auto run = [&]() {
                    replay.matched = 0u;
                    replay.diverged = false;
                    replay.hostEvents.clear();
                    return host.call(callFunction, callSend.data(), callSend.size());
                };
                auto reply = run();
                // The DMA's interrupt came inside this RPC: the trace goes on after the host's events.
                for (uint32_t core = 0u; core < 2u; ++core)
                    if (!replay.diverged && replay.matched < replay.window.size() && host.transferPending(core) &&
                        replay.window[replay.matched].event.kind == SpuEvent::Write &&
                        replay.window[replay.matched].event.a == core * 0x400u + 0x19Au)
                        host.transferInterrupt(core);
                bool replySame = replySize <= reply.size() && std::memcmp(reply.data(), replyBytes, replySize) == 0;
                // A reply read from the SPU2's state: taken somewhere between the call's sample and the reply's.
                bool later = false;
                if (!replySame && replay.hostEvents.empty() && replay.window.empty())
                    while (!replySame && replay.mixer.position() < replySample)
                    {
                        replay.renderTo(replay.mixer.position() + 1u);
                        host = before;
                        reply = run();
                        replySame = replySize <= reply.size() && std::memcmp(reply.data(), replyBytes, replySize) == 0;
                        later = replySame;
                    }
                // The rest of the trace's records in the window (none when the host matched them all).
                std::vector<SpuEvent> irxEvents;
                for (const Item &item : replay.window)
                    if (!item.foreign)
                        irxEvents.push_back(item.event);
                for (size_t i = replay.matched; i < replay.window.size(); ++i)
                    replay.feed(replay.window[i]);
                const bool writesSame = rc::audio::firstDifference(replay.hostEvents, irxEvents) < 0;

                for (Tally *tally : {&tallies[callFunction & 0xfff0u], &total})
                {
                    ++tally->calls;
                    tally->same += writesSame && replySame ? 1u : 0u;
                    tally->writes += writesSame ? 0u : 1u;
                    tally->replies += replySame ? 0u : 1u;
                    tally->later += later ? 1u : 0u;
                }
                if ((!writesSame || !replySame) && reported < reportMax)
                {
                    ++reported;
                    std::printf("  differs: rpc %u %04x %s at sample %llu, args", callSeq, callFunction, commandName(callFunction),
                                static_cast<unsigned long long>(callSample));
                    for (size_t i = 4u; i + 4u <= callSend.size() && i < 28u; i += 4u)
                        std::printf(" %x", get<uint32_t>(callSend.data() + i));
                    std::printf("\n");
                    if (!writesSame)
                        std::printf("    %s\n", rc::audio::describeDifference(replay.hostEvents, irxEvents).c_str());
                    if (!replySame)
                        std::printf("    reply: host %08x, IRX %08x (%u bytes)\n", get<uint32_t>(reply.data()),
                                    replySize >= 4u ? get<uint32_t>(replyBytes) : 0u, replySize);
                }
                replay.window.clear();
            }
            break;
        default:
            break;
        }
        for (Item &item : items)
        {
            if (item.reset)
                attr[0] = attr[1] = 0u;
            else if (item.event.kind == SpuEvent::DmaStart && !inCall)
                foreignDma[item.event.a & 1u] = true;
            else if (item.event.kind == SpuEvent::Write && (item.event.a & ~0x400u) == 0x19Au)
            {
                const uint32_t core = item.event.a >> 10;
                if (foreignDma[core] && (attr[core] & 0x30u) != 0u && item.event.b == (attr[core] & 0xffcfu))
                {
                    foreignDma[core] = false;
                    item.foreign = inCall;
                    foreign += inCall ? 1u : 0u;
                }
                attr[core] = static_cast<uint16_t>(item.event.b);
            }
            if (inCall)
                replay.window.push_back(item);
            else
                replay.feed(item);
        }
    }

    if (!quiet)
    {
        std::printf("%-20s %8s %8s %8s %8s %8s\n", "command", "calls", "same", "writes", "reply", "later");
        for (const auto &[function, tally] : tallies)
            std::printf("%04x %-15s %8llu %8llu %8llu %8llu %8llu\n", function, commandName(function),
                        static_cast<unsigned long long>(tally.calls), static_cast<unsigned long long>(tally.same),
                        static_cast<unsigned long long>(tally.writes), static_cast<unsigned long long>(tally.replies),
                        static_cast<unsigned long long>(tally.later));
    }
    const bool pass = total.calls != 0u && total.same == total.calls && host.unsupported() == 0u;
    std::printf("%s: %llu sdrdrv RPCs, %llu identical, %llu with other writes, %llu with another reply; %llu replies matched "
                "after the call's sample; %llu of %llu batches inferred; %llu DMA interrupts of the music's inside an RPC; host: %llu unsupported, %llu status timeouts; %llu "
                "register reads: %s\n",
                tracePath.c_str(), static_cast<unsigned long long>(total.calls), static_cast<unsigned long long>(total.same),
                static_cast<unsigned long long>(total.writes), static_cast<unsigned long long>(total.replies),
                static_cast<unsigned long long>(total.later), static_cast<unsigned long long>(inferred),
                static_cast<unsigned long long>(batches), static_cast<unsigned long long>(foreign),
                static_cast<unsigned long long>(host.unsupported()),
                static_cast<unsigned long long>(host.timeouts()), static_cast<unsigned long long>(replay.reads),
                pass ? "PASS" : "FAIL");
    return pass ? 0 : 1;
}
