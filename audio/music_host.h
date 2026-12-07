#pragma once

// MusicHost (AUDIO_DESIGN.md 3.4, native sound batch 4): the game's music driver on the host. It answers the RPCs the
// EE's MusicRPC sends to SID 0x12345 as the disc's MUSICIRX.IRX does, and does what the IRX's stream thread does: the
// same SPU2 register writes in the same order with the same values, the same ring transfers, the same reply bytes.
// Written from the module's R3000 code (the notes in the .cpp name the routines; the disassembly is in NOTES.md
// "Native sound batch 4") and checked against the emulated path: offline against RC_AUDIO_TRACE files
// (tools/rc_audio_replay/rc_music_replay.cpp) and live in the shadow mode (music_shadow.h, RC_MUSIC_SHADOW).
//
// What the IRX is. An XA2 file is one header sector (the number of interleaved sources, then each source's size in
// bytes), then chunks: per chunk each source's next piece of ADPCM, bufferSize bytes each (4096 for the stereo race
// tracks, 2 sources; 1024 for FRONTEND.XA2, 16 sources = 8 stereo pairs the menus switch between). Voice 23 of core 1
// plays the left source of the current pair from a ring at 0x1E1000, voice 23 of core 0 the right one from the ring
// after it. Each ring is two halves; the IRX loads both at the start (DMA on core 1), keys the voices on with an IRQ
// address at each ring's second half and, at each IRQ, refills the half the voice has just left through core 0's
// transfer address and data port, moving the IRQ address to the other half. Disc data goes through a 120-sector
// buffer (CDStream*): the stream thread reads up to 8 sectors at a time ahead of the chunk it copies out.
//
// The module image. Its .data and .bss (the cd-stream buffer, the 72 KB chunk buffer the rings are filled from, the
// state structs) are kept as the bytes the IRX has in IOP RAM, at its load address (0x46a00, where the game's boot
// always puts it), so that its pointer arithmetic, its byte patches of the ADPCM loop flags, and its two known
// slips (CDStreamRead's second memcpy overwrites the start of its destination; DoubleBuffer patches byte -15 of the
// buffer, which is the previous source's last block) give the same bytes. The reply is the 64 bytes the IRX sends:
// its result word, two zeros, the state struct's first 13 words (status, the two ring states, the file handles, the
// chunk pointers).
//
// The refill trigger. The IRX's refill comes from the SPU2 IRQ of a voice reaching the IRQ address. Here it comes
// from the voices' positions: service(nax0, nax1) is given voice 23's next address (NAX) on each core, sampled as
// often as the owner can (every render block); a crossing is a voice's current block, (NAX - 1) & ~7, moving past the
// block of an enabled IRQ address since the last call (forward, with the ring's wrap). A crossing runs the IRX's IRQ
// callback (the ring states move on, the stream thread's semaphore is signalled) and service() then runs the stream
// thread's iteration. The host keeps its own IRQ address, enable and latch per core, from its own libsd calls;
// nothing of the SPU2's IRQ machinery or SdrdrvHost's libsd state is used. RPCs return at once; a command that
// signals the thread (Start) leaves the iteration to the next service().
//
// The disc. Sectors come from a MusicDisc (music_disc.h): in the game a cache over the runtime's ISO reader with a
// loader thread; offline a file. The emulated CD the IRX ran on is instant (sceCdRead completes in the call,
// sceCdStatus never reports a seek), so its stream is a function of the RPC order and the stream thread's iterations;
// the host does the same. A real drive's seek times are not modelled (AUDIO_DESIGN.md decision 10).
//
// The log. The IRX's IRXTrace lines (a no-op on the IOP: the module imports no printf) are made here with the same
// format and arguments and given to the log sink, so they can be compared with what the IRX passed to IRXTrace
// (the IOP witness hook, RC_MUSIC_SHADOW).

#include "sdrdrv_host.h" // Spu2Port

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rc::audio
{
    // Sectors of the disc by logical sector number (2048 bytes each), as sceCdRead gives them.
    class MusicDisc
    {
    public:
        virtual ~MusicDisc() = default;
        virtual bool readSectors(uint32_t lsn, uint32_t count, void *destination) = 0;
        // The stream about to be read: sectors [first, last). A cache may load it ahead; nothing else changes.
        virtual void streamHint(uint32_t first, uint32_t last)
        {
            (void)first;
            (void)last;
        }
    };

    class MusicHost
    {
    public:
        static constexpr uint32_t kSid = 0x12345u;
        static constexpr size_t kReplyBytes = 64u;
        static constexpr uint32_t kModuleBase = 0x46a00u; // where the game's boot loads MUSICIRX.IRX
        static constexpr uint32_t kThreadId = 0xeu;       // the IOP kernel's id for its stream thread in that boot

        enum : uint32_t
        {
            kStart = 0x0050u,        // play channel (the pair's index)
            kClose = 0x0030u,
            kSwitch = 0x0090u,       // switch track: (ratio << 20) + header sector, or the header sector
            kPause = 0x00a0u,        // 0 pause, 1 resume, 2 resume from the file's start
            kSetVol = 0x00b0u,
            kFileSize = 0x00c0u,
            kLastSector = 0x00d0u,
            kSwitchFront = 0x7ff0u,  // switch at once to a 16-source file
            kInit = 0x8000u,
            kOpen = 0x8020u,
            kTerm = 0x8040u,
            kSwitchChannel = 0x8060u,
            kStop = 0x8070u,
            kStreamMode = 0x80e0u,   // no-op in this module
            kOpenCd = 0x8100u,       // select file: its header sector
        };

#ifdef RC_AUDIO_FAULTS
        // Planted faults for rc_music_replay_faults and the faults build of the shadow: each must fail the check.
        enum class Fault
        {
            None,
            WrongRatio,     // a switch with a ratio divides by ratio + 1
            SectorOffByOne, // a seek reads from the sector after the one asked for
            HalfSwap,       // the right ring's refills go to the other half
            IgnorePause,    // pause mutes but keeps reading the disc
        };
        void plantFault(Fault fault) { m_fault = fault; }
#endif

        MusicHost(Spu2Port &spu, MusicDisc &disc);

        // One RPC: function is the command (the RPC's function number), send the buffer the EE sent (the data word
        // first). Returns the IRX's 64-byte reply.
        std::array<uint8_t, kReplyBytes> call(uint32_t function, const uint8_t *send, size_t sendBytes);

        // Voice 23's NAX on core 0 and core 1 now (halfword addresses). Runs the IRQ callback (once, as libsd's
        // interrupt handler does for the cores whose IRQ came) if an IRQ address was passed since the last call, then the stream thread's iteration if its semaphore is signalled. Returns the
        // number of iterations run (0 or 1).
        uint32_t service(uint32_t nax0, uint32_t nax1)
        {
            poll(nax0, nax1);
            return runPending();
        }
        // The two halves of service(): the position test (and the callbacks), and the iteration if one is due.
        // After the host keys a voice on, poll() must not be given that voice's position from before the key-on took
        // effect on the SPU2 (a driver that delays the host's writes waits; the shadow waits for the emulated key-on):
        // the jump to the ring's start would read as a pass over the IRQ address.
        void poll(uint32_t nax0, uint32_t nax1);
        uint32_t runPending();
        [[nodiscard]] bool iterationPending() const noexcept { return m_threadStarted && m_woken; }

        // The IRX's IRXTrace lines, formatted as printf would (with their trailing spaces and newline).
        void setLog(std::function<void(const std::string &)> log) { m_log = std::move(log); }

        void attach(Spu2Port &spu) noexcept { m_spu = &spu; }

        // Counters for the reports.
        [[nodiscard]] uint64_t unsupported() const noexcept { return m_unsupported; }
        [[nodiscard]] uint64_t callbacks() const noexcept { return m_callbacks; }
        [[nodiscard]] uint64_t iterations() const noexcept { return m_iterations; }
        [[nodiscard]] uint64_t discFailures() const noexcept { return m_discFailures; }
        [[nodiscard]] uint64_t sectorsRead() const noexcept { return m_sectorsRead; }
        [[nodiscard]] uint64_t timeouts() const noexcept { return m_timeouts; }
        [[nodiscard]] int32_t status() const noexcept;

    private:
        // The module image: .data and .bss, by module offset (the IRX's addresses minus kModuleBase).
        static constexpr uint32_t kImageEnd = 0x53010u;

        int32_t &word(uint32_t offset) { return reinterpret_cast<int32_t &>(m_image[offset >> 2]); }
        uint8_t *bytes() { return reinterpret_cast<uint8_t *>(m_image.data()); }
        // IOP RAM at address, if it lies in the image (null otherwise: counted, ignored).
        uint8_t *at(uint32_t address, size_t count);
        int32_t &mv(uint32_t field);
        int32_t &cs(uint32_t field);

        void log(const char *format, int32_t a1 = 0, int32_t a2 = 0, int32_t a3 = 0);
        void patch(uint32_t address, uint8_t value);
        bool cdRead(int32_t lsn, int32_t count, uint32_t address);

        // libsd, the calls MUSICIRX makes, with this module's own copy of libsd's transfer state.
        void write(uint32_t offset, uint16_t value);
        uint16_t read(uint32_t offset);
        void setParam(uint16_t entry, uint16_t value);
        void setSwitch(uint16_t entry, uint32_t value);
        void setAddr(uint16_t entry, uint32_t value);
        void setCoreAttr(uint16_t entry, uint16_t value);
        void voiceTrans(int16_t channel, uint16_t mode, uint32_t iopAddress, uint32_t spuAddress, uint32_t size);
        void voiceTransStatus(int16_t channel, int16_t wait);
        void transferPio(const uint8_t *data, uint32_t size, uint32_t core);
        void transferInterrupt(uint32_t core);

        // MUSICIRX, by routine.
        int32_t init();
        int32_t openCd(int32_t sector);
        void close();
        void start(int32_t channel);
        void stop();
        void pause(int32_t how);
        void switchTrack(int32_t data);
        void switchFront(int32_t data);
        void fileSize(int32_t size);
        void setVol(int32_t vol);
        void setupVoices();
        void streamFromFile(int32_t flags);
        void resetStreams();
        void clearSramBuffers();
        void doubleBuffer();
        void irqCallback();
        void signal();
        void iteration(); // MusicirxDo, once round its loop
        void cdStreamStart(int32_t first, int32_t last);
        void cdStreamUpdate();
        int32_t cdStreamRead(int32_t sectors, uint32_t destination);
        void cdStreamSeek(int32_t sector, int32_t last);

        Spu2Port *m_spu;
        MusicDisc *m_disc;
        std::vector<uint32_t> m_image;
        std::function<void(const std::string &)> m_log;

        // The IOP kernel's side: the stream thread, whether it is past WaitSema (woken), and the semaphore's count (max 1).
        bool m_threadStarted = false;
        bool m_woken = false;
        int32_t m_semaphore = 0;

        // libsd's transfer state for the module's calls.
        std::array<uint32_t, 2> m_transferAddress{};
        std::array<bool, 2> m_pio{};
        std::array<bool, 2> m_transferFlag{};
        std::array<bool, 2> m_dmaPending{};
        std::array<uint32_t, 2> m_transferDone{};

        // The IRQ as the module set it up, per core, and the voices' last blocks.
        std::array<uint32_t, 2> m_irqAddress{}; // halfwords, as the register holds it
        std::array<bool, 2> m_irqEnabled{};
        std::array<bool, 2> m_irqLatched{};
        std::array<uint32_t, 2> m_lastBlock{};
        std::array<bool, 2> m_lastValid{};

        uint64_t m_unsupported = 0u;
        uint64_t m_callbacks = 0u;
        uint64_t m_iterations = 0u;
        uint64_t m_discFailures = 0u;
        uint64_t m_sectorsRead = 0u;
        uint64_t m_timeouts = 0u;
        std::vector<uint8_t> m_scratch;
#ifdef RC_AUDIO_FAULTS
        Fault m_fault = Fault::None;
#endif
    };
}
