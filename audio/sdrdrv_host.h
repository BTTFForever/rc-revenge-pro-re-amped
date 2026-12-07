#pragma once

// SdrdrvHost (AUDIO_DESIGN.md 3.2, native sound batch 3): the game's effects driver on the host. It answers the RPCs
// the EE's sceSdRemote sends to SID 0x80000701 as the disc's SDRDRV.IRX ("sdr driver 1.4.0") and LIBSD.IRX do: the
// same SPU2 register writes in the same order with the same values, the same transfers, the same reply bytes. Written
// from the two modules' R3000 code (the notes in the .cpp name the routines by their module addresses) and checked
// against the emulated path, RPC by RPC: live in the shadow mode (sdrdrv_shadow.h, RC_AUDIO_SHADOW) and offline against
// RC_AUDIO_TRACE files (tools/rc_audio_replay/rc_sdrdrv_replay.cpp).
//
// It talks to the SPU2 through Spu2Port (the mixer later, a recorder in the checks) and reads the data the EE put
// into IOP RAM with sceSdTransToIOP (ProcBatch's records, VoiceTrans's sample data) through IopRam. It keeps libsd's
// own state (the transfer addresses and flags, the effect modes, the core the last effect call named) and sdrdrv's one
// static result word: calls without a result (SetParam, SetSwitch, SetAddr, SetCoreAttr) answer with the last result
// any call left there, as the IRX does.
//
// Timing. Everything inside one RPC is issued at once; the IRX's delay loops and status polls only move the SPU2's
// clock. The one thing that happens later on the IOP is the end of a DMA: libsd's interrupt handler clears the
// transfer bits of ATTR and sets the flag sceSdVoiceTransStatus waits for. Here that is transferInterrupt(): the
// owner may call it when its transfer is done; if it has not by the next VoiceTransStatus for that core, the status
// call runs it first (with wait = 1 the IRX cannot return before the interrupt either).
//
// Not here (the game uses none of it): block transfers and AutoDMA, the IRQ and transfer callbacks, GetCoreAttr,
// GetEffectAttr, the pitch/note conversions, ProcBatchEx, DMA reads, the reverb modes other than off and room and
// their delay/feedback arithmetic. Such a call is counted (unsupported()) and answered with the stale result word.

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rc::audio
{
    // The SPU2 as libsd sees it. Offsets are from 0x1F900000 (core 1's registers at +0x400, the shared ones from
    // 0x760); the data port (0x1AC + core * 0x400) is a register write like any other.
    class Spu2Port
    {
    public:
        virtual ~Spu2Port() = default;
        virtual void write16(uint32_t offset, uint16_t value) = 0;
        virtual uint16_t read16(uint32_t offset) = 0;
        // A DMA to the SPU2 from the core's transfer address: the channel is started, then carries the bytes.
        virtual void dmaWrite(uint32_t core, const uint8_t *bytes, size_t count) = 0;
    };

    // IOP RAM, where sceSdTransToIOP leaves what the commands name by address.
    class IopRam
    {
    public:
        virtual ~IopRam() = default;
        virtual bool read(uint32_t address, void *destination, size_t bytes) = 0;
        virtual bool write(uint32_t address, const void *source, size_t bytes) = 0;
    };

    class SdrdrvHost
    {
    public:
        static constexpr uint32_t kSid = 0x80000701u;
        static constexpr size_t kReplyBytes = 16u;

        enum : uint32_t
        {
            kInit = 0x8000u,
            kSetParam = 0x8010u,
            kGetParam = 0x8020u,
            kSetSwitch = 0x8030u,
            kGetSwitch = 0x8040u,
            kSetAddr = 0x8050u,
            kGetAddr = 0x8060u,
            kSetCoreAttr = 0x8070u,
            kProcBatch = 0x80b0u,
            kVoiceTrans = 0x80d0u,
            kVoiceTransStatus = 0x80f0u,
            kSetEffectAttr = 0x8130u, // + core in the low four bits
            kClearEffectWorkArea = 0x8150u,
        };

#ifdef RC_AUDIO_FAULTS
        // Planted faults for rc_sdrdrv_replay_faults only: each must make the comparison fail.
        enum class Fault
        {
            None,
            SwitchOrder,    // SetSwitch writes the high half before the low one
            DropBatchEntry, // ProcBatch leaves out its last record
            EndxReply,      // GetSwitch answers with the low half only
            StaleReply,     // a call without a result answers 0 instead of the last result
            AddrMask,       // SetAddr keeps the low three bits of the address
        };
        void plantFault(Fault fault) { m_fault = fault; }
#endif

        SdrdrvHost(Spu2Port &spu, IopRam &ram) : m_spu(&spu), m_ram(&ram) {}

        // One RPC: function is the command (sceSdRemote's second argument, the RPC's function number), send the
        // 64-byte buffer libsdr sends (a word it does not set, then the arguments). Returns sdrdrv's reply buffer:
        // the result word, then zeros; the EE takes as many bytes of it as it asked for.
        std::array<uint8_t, kReplyBytes> call(uint32_t function, const uint8_t *send, size_t sendBytes);

        // The end of a DMA (libsd's interrupt handler); see "Timing" above.
        [[nodiscard]] bool transferPending(uint32_t core) const noexcept { return m_dmaPending[core & 1u]; }
        void transferInterrupt(uint32_t core);

        // Calls and batch records this host does not carry out, and the SPU2 status waits it gave up on.
        [[nodiscard]] uint64_t unsupported() const noexcept { return m_unsupported; }
        [[nodiscard]] uint64_t timeouts() const noexcept { return m_timeouts; }

        // The ports can be swapped (the checks run a copy of the host against another port).
        void attach(Spu2Port &spu, IopRam &ram) noexcept
        {
            m_spu = &spu;
            m_ram = &ram;
        }

    private:
        struct Effect
        {
            uint32_t mode = 0u;
            uint16_t depthLeft = 0u;
            uint16_t depthRight = 0u;
            uint32_t delay = 0u;
            uint32_t feedback = 0u;
        };

        void write(uint32_t offset, uint16_t value);
        uint16_t read(uint32_t offset);

        // libsd (LIBSD.IRX), by export.
        int32_t init(uint32_t flag);
        void setParam(uint16_t entry, uint16_t value);
        uint16_t getParam(uint16_t entry);
        void setSwitch(uint16_t entry, uint32_t value);
        uint32_t getSwitch(uint16_t entry);
        void setAddr(uint16_t entry, uint32_t value);
        uint32_t getAddr(uint16_t entry);
        void setCoreAttr(uint16_t entry, uint16_t value);
        int32_t procBatch(uint32_t batch, uint32_t returns, uint32_t count);
        int32_t voiceTrans(int16_t channel, uint16_t mode, uint32_t iopAddress, const uint8_t *hostData, uint32_t spuAddress,
                           uint32_t size);
        uint32_t voiceTransStatus(int16_t channel, int16_t wait);
        int32_t setEffectAttr(uint32_t core, const uint8_t *attr, size_t attrBytes);
        int32_t clearEffectWorkArea(uint32_t core, uint32_t channel, uint32_t mode);

        // libsd's internals.
        void coldReset();
        void initVoices();
        void initMix(uint32_t flag);
        void setSpdifMode(uint16_t value);
        uint32_t effectEnd(uint32_t core);
        void setEffectStart(uint32_t address);
        void writePreset(const uint16_t *preset, uint32_t flags);
        void transferPio(const uint8_t *data, uint32_t size, uint32_t core);

        Spu2Port *m_spu;
        IopRam *m_ram;

        uint32_t m_result = 0u;                // sdrdrv's static result word
        uint32_t m_core = 0u;                  // the core libsd's effect and reset code last worked on
        std::array<uint32_t, 2> m_transferAddress{}; // in halfwords, per core
        std::array<bool, 2> m_pio{};           // the core's last VoiceTrans asked for the data port
        std::array<uint32_t, 2> m_transferDone{};    // VoiceTransStatus's answer
        std::array<bool, 2> m_transferFlag{};  // set by the interrupt, taken by VoiceTransStatus
        std::array<bool, 2> m_dmaPending{};    // a DMA was started and its interrupt has not come
        std::array<Effect, 2> m_effects{};
        std::array<uint32_t, 2> m_effectStart{};
        uint32_t m_spdifMode = 0u;
        uint64_t m_unsupported = 0u;
        uint64_t m_timeouts = 0u;
        std::vector<uint8_t> m_scratch;
#ifdef RC_AUDIO_FAULTS
        Fault m_fault = Fault::None;
#endif
    };
}
