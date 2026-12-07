#pragma once

// MusicShadow (AUDIO_DESIGN.md 3.6 "shadow", native sound batch 4): the check of MusicHost in the running game. With
// RC_MUSIC_SHADOW set the emulated path plays as always (MUSICIRX.IRX on the IOP interpreter), and a MusicHost runs
// beside it on the same disc, its SPU2 being this object, which only records. It compares
// - per MUSICIRX RPC (SID 0x12345): the host's register writes and transfers with the ones the IRX made between the
//   call and its reply, and the reply's bytes (status words 3-5 counted apart: timing, the game reads word 0);
// - the stream thread's work: each host iteration (its writes, ring loads and refills) against the IRX's SPU2 events
//   outside the RPCs, in order (music_check.h GroupMatcher), so a refill of the wrong half, from the wrong sector or
//   at the wrong time in the stream shows;
// - the IRX's IRXTrace lines (the IOP witness hook) against the host's: the RPCs' lines (those between a call and its
//   reply) and the stream thread's and callback's apart, since how the two interleave is timing.
//
// Timing. The host is given the emulated voice 23's position (NAX, read without effects) at every SPU2 render batch
// (AudioTap::clock), and refills when its own IRQ address has been passed, as in the game it would from its own
// voices; never inside a MUSICIRX RPC, and not before the emulated path has made the key-on the host made (until then
// the emulated voice is not yet the host's). An RPC runs on the host at the emulated reply, on the send bytes copied
// at the call. An iteration the IRX ran after an RPC that stops, holds or switches the stream (Stop, Pause, Close, Term,
// Switch, SwitchFront, SwitchChannel), or never ran, where the host ran it before, is accepted when that RPC came
// within kPreempted samples after the host's iteration; so is the IRX's extra callback and empty iteration when one
// IRQ pair came as two interrupts (and the host's, the other way round). All counted (music_check.h).
//
// Register reads. MusicHost reads ATTR (read-modify-write) and the status register (transfer busy, DMA ready). The
// shadow answers ATTR with the emulated register's other bits and the transfer and IRQ-enable bits (0x70) of the
// host's own last write, and the status register as idle and DMA-ready: the host's transfers are instant.
//
// The host never touches the emulated SPU2 or IOP RAM. Costs nothing when off: the hooks are the RC_AUDIO_TRACE
// ones, which test one pointer.

#include "music_check.h"
#include "music_host.h"
#include "sdrdrv_check.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace rc::audio
{
    class MusicShadow final : private Spu2Port
    {
    public:
        using ReadSpu = std::function<uint16_t(uint32_t offset)>;
        static constexpr uint64_t kPreempted = 512u;

        // reportPath: a file the result is rewritten to every 600 game frames (empty: the log only).
        MusicShadow(std::string reportPath, MusicDisc &disc);
        void setSpuReader(ReadSpu reader) { m_readSpu = std::move(reader); }

        // The emulated path's side, from the trace hooks (every SID: an sdrdrv RPC's events are not the music's).
        void rpcCall(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes);
        void rpcReply(uint32_t sid, const uint8_t *reply, size_t replyBytes);
        void spuWrite(uint32_t offset, uint16_t value);
        void spuDmaStart(uint32_t core);
        void spuDma(uint32_t core, bool toSpu, const uint8_t *bytes, size_t count);
        void spuReset();
        void clock(uint64_t sample);
        void witness(const char *line);
        void frame(uint32_t gameFrame);

        [[nodiscard]] bool pass() const;
        void writeReport() const;
#ifdef RC_AUDIO_FAULTS
        void plantFault(MusicHost::Fault fault) { m_host.plantFault(fault); } // test builds: the comparison must fail
#endif

    private:
        struct Tally
        {
            uint64_t calls = 0u, same = 0u, writes = 0u, replies = 0u, status = 0u;
        };

        void write16(uint32_t offset, uint16_t value) override;
        uint16_t read16(uint32_t offset) override;
        void dmaWrite(uint32_t core, const uint8_t *bytes, size_t count) override;

        void stream(const SpuEvent &event);
        bool excused(uint64_t sample) const;
        std::string summary() const;

        MusicHost m_host;
        ReadSpu m_readSpu;
        std::string m_reportPath;
        uint64_t m_sample = 0u;

        // The emulated path's RPC in progress.
        bool m_inMusic = false, m_inSdr = false;
        uint32_t m_function = 0u;
        std::vector<uint8_t> m_send;
        std::vector<SpuEvent> m_irxUnit;
        std::array<bool, 2> m_foreignDma{}; // a DMA started outside the RPCs (the music's) has not ended
        std::array<uint16_t, 2> m_attr{};   // the emulated ATTR as last written
        std::array<uint64_t, 2> m_irxKeyOns{}, m_hostKeyOns{};
        std::vector<std::pair<uint64_t, uint32_t>> m_stops; // samples of the RPCs that end or hold the stream

        // The host's side.
        std::vector<SpuEvent> *m_unit = nullptr;
        std::array<uint16_t, 2> m_hostAttr{};
        std::vector<std::string> m_hostLines;
        GroupMatcher<SpuEvent> m_stream;
        GroupMatcher<std::string> m_lines;    // the stream thread's and the IRQ callback's
        GroupMatcher<std::string> m_rpcLines; // the RPCs' 
        bool m_sawLines = false, m_sawRpc = false;
        uint64_t m_startupLines = 0u;
        uint64_t m_iterations = 0u, m_reportedLines = 0u;

        std::map<uint32_t, Tally> m_tallies;
        Tally m_total;
        uint32_t m_frame = 0u;
        int m_reported = 0;
    };
}
