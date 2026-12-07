#pragma once

// SdrdrvShadow (AUDIO_DESIGN.md 3.6 "shadow", native sound batch 3): the check of SdrdrvHost in the running game.
// With RC_AUDIO_SHADOW set the emulated path plays as always, and every sdrdrv RPC (SID 0x80000701) is also given
// to an SdrdrvHost whose SPU2 is this object. Per RPC it compares
// - the host's register writes and transfers, in order, with the ones SDRDRV.IRX + LIBSD.IRX made on the emulated
//   SPU2 between the call and its reply (from IopSpu2's trace hooks; DMA bytes by hash),
// - the host's reply bytes with the bytes the IRX sent back,
// - the registers the host read with the ones the IRX read, in order.
//
// Register reads. The IRX's answers depend on what it read from the SPU2 and when: ENDX and NAX move with every
// sample. Each read the IRX makes during the RPC is recorded with its value (the snapshot), and the host's reads are
// answered from that list in order. So the host is asked: given the same register values at the same points, do you
// make the same writes and the same reply? When the host reads a register the IRX did not read next, that is a
// difference ("reads"), and the read is answered from the last value seen in that register.
//
// The DMA interrupt. libsd ends a DMA in its interrupt handler (ATTR's transfer bits cleared), which runs on the IOP
// some time after the transfer was started: inside the same RPC for the 1 KB pieces of ClearEffectWorkArea, inside
// the following VoiceTransStatus(wait) for sample banks. The host runs its handler in the status call; when the IRX's
// events show the handler's ATTR write already inside the RPC that started the DMA, the host is given the interrupt
// there (SdrdrvHost::transferInterrupt). An interrupt between two RPCs would show as a difference; none was seen.
// MUSICIRX starts DMAs of its own through libsd, and the interrupt that ends one can be served while an sdrdrv RPC
// runs: the handler's reads and its ATTR write (the transfer bits of a DMA started outside the sdrdrv RPCs, cleared)
// are then taken out of that RPC's lists and counted (musicInterrupts in the report).
//
// The host works after the IRX, at the reply, on the send bytes copied at the call. It never writes IOP RAM: a
// ProcBatch result it would store is compared with what the IRX stored. Costs nothing when off: the hooks are the
// RC_AUDIO_TRACE ones, which test one pointer.

#include "sdrdrv_check.h"
#include "sdrdrv_host.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace rc::audio
{
    class SdrdrvShadow final : private Spu2Port, private IopRam
    {
    public:
        using ReadIop = std::function<bool(uint32_t address, void *destination, size_t bytes)>;

        // reportPath: a file the result table is rewritten to every 600 game frames (empty: the log only).
        explicit SdrdrvShadow(std::string reportPath);
        void setIopReader(ReadIop reader) { m_readIop = std::move(reader); }

        // The emulated path's side, from the trace hooks.
        void rpcCall(uint32_t function, const uint8_t *send, size_t sendBytes);
        void rpcReply(const uint8_t *reply, size_t replyBytes);
        void spuWrite(uint32_t offset, uint16_t value);
        void spuRead(uint32_t offset, uint16_t value);
        void spuDmaStart(uint32_t core);
        void spuDma(uint32_t core, bool toSpu, const uint8_t *bytes, size_t count);
        void spuReset();
        void frame(uint32_t gameFrame);

        [[nodiscard]] uint64_t calls() const noexcept { return m_total.calls; }
        [[nodiscard]] uint64_t differing() const noexcept { return m_total.calls - m_total.same; }
        void writeReport() const;
#ifdef RC_AUDIO_FAULTS
        void plantFault(SdrdrvHost::Fault fault) { m_host.plantFault(fault); } // test builds: the comparison must fail
#endif

    private:
        struct Tally
        {
            uint64_t calls = 0u, same = 0u, writes = 0u, replies = 0u, reads = 0u;
        };

        void write16(uint32_t offset, uint16_t value) override;
        uint16_t read16(uint32_t offset) override;
        void dmaWrite(uint32_t core, const uint8_t *bytes, size_t count) override;
        bool read(uint32_t address, void *destination, size_t bytes) override;
        bool write(uint32_t address, const void *source, size_t bytes) override;

        SdrdrvHost m_host;
        ReadIop m_readIop;
        std::string m_reportPath;

        // The RPC in progress on the emulated path.
        bool m_inCall = false;
        uint32_t m_function = 0u;
        std::vector<uint8_t> m_send;
        struct Access
        {
            SpuEvent event; // a read: Write with the value read
            bool read = false;
            bool foreign = false;
        };
        std::vector<Access> m_irxLog; // the IRX's reads, writes and transfers in order
        std::vector<SpuEvent> m_irxEvents;
        std::vector<std::pair<uint16_t, uint16_t>> m_irxReads; // offset, value
        std::array<bool, 2> m_foreignDma{}; // a DMA started outside the sdrdrv RPCs has not ended
        uint64_t m_musicInterrupts = 0u;
        // The host's side of it.
        std::vector<SpuEvent> m_hostEvents;
        size_t m_readCursor = 0u;
        uint64_t m_readMisses = 0u;
        uint64_t m_iopDifferences = 0u;

        std::array<uint16_t, 0x400> m_registers{}; // the last value written to or read from each register
        std::map<uint32_t, Tally> m_tallies;
        Tally m_total;
        uint64_t m_outside = 0u; // SPU2 writes between sdrdrv RPCs (the music's)
        uint32_t m_frame = 0u;
        int m_reported = 0;
    };
}
