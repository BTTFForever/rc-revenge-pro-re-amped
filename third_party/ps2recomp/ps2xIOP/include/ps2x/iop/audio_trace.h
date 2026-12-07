#pragma once

// RC_AUDIO_TRACE=<file>: a reference trace of the emulated sound path (AUDIO_DESIGN.md, batch 1). The sound RPCs the EE
// makes (sdrdrv 0x80000701, MUSICIRX 0x12345) with their send and reply buffers, every SPU2 register write and RAM
// transfer stamped in output samples, the SPU2's IRQs, and per game frame the host time spent in the IOP and in the
// SPU2 render. RC_AUDIO_TRACE_PCM=1 also writes <file>.pcm, the SPU2's output (S16LE stereo, 48 kHz) from trace
// sample 0, so sample n of the PCM is trace time n. Off (g_audioTrace null) the hooks cost a pointer test each.
// RC_AUDIO_SHADOW (batch 3) and RC_MUSIC_SHADOW (batch 4) use the same hooks through an AudioTap, with or without a
// file. Since batch 4 the trace also holds MUSICIRX.IRX's IRXTrace lines (text records "irx ..."): the module's
// IRXTrace is a stub that prints nothing, so the IOP interpreter formats its arguments when it is entered
// (g_audioWitnessPc) and hands the line here.
//
// File: a 64-byte header, then records. Header: char magic[8] "RCAUDTR1", u32 version (1), u32 header size (64),
// u32 sample rate (48000), u32 IOP cycles per sample (768), u64 host start time (ns, steady clock), then zero.
// Record: u8 type, u8 flags, u16 zero, u32 payload bytes, the payload (little endian). Types and payloads below
// (kRec*); tools/audio_trace.py reads them.

#include <chrono>
#include <cstddef>
#include <cstdint>

namespace ps2x::iop
{
    // A listener on the same hooks (native sound batch 3: the game's SdrdrvShadow, RC_AUDIO_SHADOW). It also gets the
    // SPU2 register reads, which the file does not hold.
    class AudioTap
    {
    public:
        virtual ~AudioTap() = default;
        virtual void rpcCall(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes) = 0;
        virtual void rpcReply(uint32_t sid, uint32_t function, const uint8_t *recv, size_t recvBytes) = 0;
        virtual void spuWrite(uint32_t offset, uint16_t value) = 0; // the data port's halfwords included
        virtual void spuRead(uint32_t offset, uint16_t value) = 0;
        virtual void spuDmaStart(uint32_t core) = 0;
        virtual void spuDma(uint32_t core, bool toSpu, const uint8_t *data, size_t bytes) = 0;
        virtual void spuReset() = 0;
        virtual void frame(uint32_t gameFrame) = 0;
        // Batch 4. clock: the SPU2 has rendered up to this trace sample (once per render batch). witness: a line the
        // IRX gave its IRXTrace, formatted (its newline kept).
        virtual void clock(uint64_t sample) { (void)sample; }
        virtual void witness(const char *line) { (void)line; }
    };

    class AudioTrace
    {
    public:
        static constexpr uint32_t kVersion = 1u;
        static constexpr uint64_t kCyclesPerSample = 768u;

        enum : uint8_t
        {
            kRecFrame = 1,     // u32 frame, u64 eeCycle, u64 sample, u64 hostNs, u64 iopNs, u64 spuNs, u64 rpcNs,
                               // u32 soundRpcs (the times: host ns since the last frame record)
            kRecRpcCall = 2,   // u32 seq, u32 frame, u64 eeCycle, u64 sample, u32 sid, u32 function, u32 mode,
                               // u32 sendAddr, u32 sendSize, u32 recvAddr, u32 recvSize, then the send bytes
            kRecRpcReply = 3,  // u32 seq, u32 frame, u64 eeCycle, u64 sample, u32 sid, u32 function, u32 handled,
                               // u32 recvSize, u64 hostNs (the call), then the receive bytes
            kRecSpuWrite = 4,  // u64 sample, u16 offset (from 0x1F900000), u16 value
            kRecSpuPio = 5,    // u64 sample, u32 core, u32 address (halfwords, the transfer address at the first
                               // write), then the halfwords written to the core's data port (0x1AC), in order
            kRecSpuDma = 6,    // u64 sample, u32 core, u32 toSpu, u32 address (halfwords), u32 bytes, then the bytes
                               // (to the SPU2 only)
            kRecSpuDmaStart = 7, // u64 sample, u32 core, u32 autoDma
            kRecSpuReset = 8,  // u64 sample (the SPU2's clock restarts at 0 here; trace time goes on)
            kRecSpuIrq = 9,    // u64 sample (the end of the render batch it fell in), u16 irqInfo, u16 zero
            kRecText = 10,     // u64 sample, then text (a label)
            kRecIopMem = 11,   // u64 sample, u32 address, u32 bytes, then the bytes: IOP RAM a sound RPC names (the
                               // records of an sdrdrv ProcBatch), written before the call record (since batch 3)
        };

        // Set once before the first game frame when RC_AUDIO_TRACE names a writable file, or when RC_AUDIO_SHADOW or
        // RC_MUSIC_SHADOW is set (then without a file, for the tap alone).
        static AudioTrace *open();

        void setTap(AudioTap *tap) noexcept { m_tap = tap; }
        // IOP RAM for the trace and the tap: the runtime gives the reader with the first sound RPC.
        using IopReader = bool (*)(void *context, uint32_t address, void *destination, size_t size);
        void setIopReader(IopReader reader, void *context) noexcept
        {
            m_iopReader = reader;
            m_iopContext = context;
        }
        bool readIop(uint32_t address, void *destination, size_t size) const
        {
            return m_iopReader && m_iopReader(m_iopContext, address, destination, size);
        }
        // The SPU2's registers as the IRX would read them, without the read's effects (IopSpu2 registers itself).
        using SpuReader = uint16_t (*)(void *context, uint32_t offset);
        void setSpuReader(SpuReader reader, void *context) noexcept
        {
            m_spuReader = reader;
            m_spuContext = context;
        }
        uint16_t readSpu(uint32_t offset) const { return m_spuReader ? m_spuReader(m_spuContext, offset) : uint16_t{0}; }
        // Before rpcCall: the IOP RAM the call names (an sdrdrv ProcBatch: count records of 8 bytes at address).
        void rpcMemory(uint32_t address, uint32_t bytes);

        // SPU2 side (IopSpu2): its own cycle count, converted to trace samples here.
        void spuReset(uint64_t cycle, const int16_t *pending, size_t frames);
        void spuWrite(uint64_t cycle, uint32_t offset, uint16_t value);
        void spuRead(uint32_t offset, uint16_t value)
        {
            if (m_tap)
                m_tap->spuRead(offset, value);
        }
        void spuPio(uint64_t cycle, uint32_t core, uint32_t address, uint16_t value);
        void spuDmaStart(uint64_t cycle, uint32_t core, bool autoDma);
        void spuDma(uint64_t cycle, uint32_t core, bool toSpu, uint32_t address, const uint8_t *data, size_t bytes);
        void spuIrq(uint64_t cycle, uint16_t irqInfo);
        void spuPcm(const int16_t *samples, size_t frames);
        void spuClock(uint64_t cycle)
        {
            m_spuCycle = cycle;
            if (m_tap)
                m_tap->clock(sample(cycle));
        }
        // An IRXTrace line (IOP side): a text record "irx <line>" at the SPU2's clock, and the tap's witness.
        void witness(const char *line);
        [[nodiscard]] uint64_t spuSample() const noexcept { return sample(m_spuCycle); }

        // EE side. rpcCall returns the sequence number for rpcReply.
        uint32_t rpcCall(uint64_t eeCycle, uint32_t sid, uint32_t function, uint32_t mode, uint32_t sendAddr,
                         uint32_t sendSize, uint32_t recvAddr, uint32_t recvSize, const uint8_t *send, size_t sendBytes);
        void rpcReply(uint32_t seq, uint64_t eeCycle, uint32_t sid, uint32_t function, bool handled, uint32_t recvSize,
                      uint64_t hostNs, const uint8_t *recv, size_t recvBytes);
        void frame(uint32_t gameFrame, uint64_t eeCycle);
        void text(const char *label);

        // Host time, for the per-frame totals. iop: IopEmulator's runEeCycles and handleRpc (the interpreter, with the
        // SPU2 render inside it); spu: IopSpu2's render loop; rpc: the sound RPCs as the EE sees them.
        static uint64_t nowNs() noexcept
        {
            return static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
                    .count());
        }
        void addIopNs(uint64_t ns) noexcept { m_iopNs += ns; }
        void addSpuNs(uint64_t ns) noexcept { m_spuNs += ns; }

        static bool soundSid(uint32_t sid) noexcept { return sid == 0x80000701u || sid == 0x12345u; }

        void close();

    private:
        AudioTrace() = default;
        uint64_t sample(uint64_t cycle) const noexcept { return m_sampleBase + cycle / kCyclesPerSample; }
        void record(uint8_t type, const void *head, size_t headBytes, const void *tail = nullptr, size_t tailBytes = 0u);
        void flushPio();

        AudioTap *m_tap = nullptr;
        IopReader m_iopReader = nullptr;
        void *m_iopContext = nullptr;
        SpuReader m_spuReader = nullptr;
        void *m_spuContext = nullptr;
        void *m_file = nullptr;
        void *m_pcm = nullptr;
        uint64_t m_sampleBase = 0u;
        uint64_t m_spuCycle = 0u;
        uint64_t m_pcmFrames = 0u;
        uint32_t m_seq = 0u;
        uint32_t m_frame = 0u;
        // The data port's halfwords are gathered into one record while they come at the same sample, core and address.
        uint64_t m_pioSample = 0u;
        uint32_t m_pioCore = 0u;
        uint32_t m_pioStart = 0u;
        uint32_t m_pioNext = 0u;
        uint16_t m_pioData[4096]{};
        uint32_t m_pioCount = 0u;
        // Per-frame totals and the run's totals for the summary line.
        uint64_t m_iopNs = 0u, m_spuNs = 0u, m_rpcNs = 0u;
        uint32_t m_soundRpcs = 0u;
        uint64_t m_lastFrameNs = 0u;
        uint64_t m_sumFrames = 0u, m_sumHostNs = 0u, m_sumIopNs = 0u, m_sumSpuNs = 0u, m_sumRpcNs = 0u, m_sumRpcs = 0u;
        uint64_t m_bytes = 0u;
    };

    // Null unless RC_AUDIO_TRACE is set (set by the runtime at start-up).
    extern AudioTrace *g_audioTrace;

    // The IOP address of MUSICIRX.IRX's IRXTrace where the game's boot loads it (module base 0x46a00 + 0x820), while
    // g_audioTrace is set; ~0 (never executed) otherwise. The interpreter checks the code there before trusting it.
    extern uint32_t g_audioWitnessPc;
}
