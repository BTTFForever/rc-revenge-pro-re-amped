#pragma once

// Spu2Mixer (AUDIO_DESIGN.md 3.3, native sound batch 2): the SPU2 voice, envelope, interpolation and mix model of the
// emulated path's IopSpu2 (third_party/ps2recomp/ps2xIOP/src/emulator/devices/iop_spu2.cpp), copied so that it renders
// the same samples, driven by a queue of register writes and transfers instead of IOP cycles. Differences from the
// reference, none of which changes a sample or a register the game can read:
// - events are stamped in output samples and applied when the render reaches them ("after n frames rendered", as
//   RC_AUDIO_TRACE stamps them), or at the next render's start (kNow);
// - render() works in spans between events; per span the voices' volumes and masks are read once;
// - idle voices (phase off) are not run per sample. An off voice with a pitch still walks sound RAM (it sets ENDX bits
//   and loop addresses the game reads back), so its walk is caught up in whole blocks before any event and any read;
// - per-voice taps (each voice's left/right contribution before the core mix) for the later surround buses.
// Not thread-safe: the caller holds the audio lock (batch 5). Not in the game yet: rc_audio_replay is its only user.

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace rc::audio
{
    class Spu2Mixer
    {
    public:
        static constexpr uint32_t kCores = 2u;
        static constexpr uint32_t kVoices = 24u;
        static constexpr uint32_t kRamHalfwords = 0x100000u;
        static constexpr uint64_t kNow = ~0ull;

#ifdef RC_AUDIO_FAULTS
        // Planted faults for rc_audio_replay_faults only: each must make the replay's comparison fail.
        enum class Fault
        {
            None,
            InterpOffByOne, // the interpolation phase one step late
            AttackStep,     // the attack's rate index one off
            ReleaseStep,    // the release's rate index 4 off (half the rate)
            DropKeyOff,     // key-offs ignored
            NaiveIdleSkip,  // idle voices skipped without catching up their walk
        };
        void plantFault(Fault fault) { m_fault = fault; }
#endif

        Spu2Mixer();

        // Events, applied in the order queued. at: the output sample (frames since construction) the event comes
        // after, or kNow. offset: from 0x1F900000, the data port (0x1AC + core * 0x400) included.
        void queueWrite(uint64_t at, uint32_t offset, uint16_t value);
        void queueDmaWrite(uint64_t at, uint32_t core, const uint8_t *bytes, size_t count);
        void queueDmaRead(uint64_t at, uint32_t core, size_t count); // moves the transfer address only
        void queueDmaStart(uint64_t at, uint32_t core);
        void queueReset(uint64_t at);

        // Renders frames of interleaved S16 stereo at 48 kHz.
        void render(int16_t *out, size_t frames);
        [[nodiscard]] uint64_t position() const noexcept { return m_position; }
        [[nodiscard]] size_t queued() const noexcept { return m_events.size() - m_eventHead; }

        // State as IopSpu2 reads it at the current position: the events due by now applied (a write stamped at the
        // position came before the read), idle walks caught up. read16: a register read as IopSpu2::read16 answers it
        // (offset from 0x1F900000), for the host sdrdrv's ENDX and NAX (batch 3).
        uint16_t read16(uint32_t offset);
        uint32_t endFlags(uint32_t core);
        // The voices (bits 0-23) of a core with a key-on queued for a later sample.
        [[nodiscard]] uint32_t pendingKeyOns(uint32_t core) const;
        uint32_t nextAddress(uint32_t core, uint32_t voice);
        int32_t envelope(uint32_t core, uint32_t voice);
        [[nodiscard]] bool active(uint32_t core, uint32_t voice) const noexcept { return m_voices[core][voice].phase != 0u; }

        // false: every voice runs every sample, as IopSpu2 does (for timing and checks).
        void setIdleSkip(bool skip) { m_idleSkip = skip; }
        // Taps: after render(), tap(core, voice) holds frames x {left, right} of that voice's contribution (its
        // volume and VMIX masks applied, before the core's saturation and master volume); zero for silent voices.
        void setTaps(bool taps) { m_taps = taps; }
        [[nodiscard]] const int32_t *tap(uint32_t core, uint32_t voice) const noexcept
        {
            return m_tapData.data() + (core * kVoices + voice) * m_tapFrames * 2u;
        }
        // The voices (core * 24 + voice, a bit each) left out of the mix from the next render on, to be placed by the caller
        // (audio/binaural.h): apart(voice) then holds the last render's samples of each, one channel, at the level its two
        // would have had together in the output. nullptr: not one of them.
        void setApart(uint64_t voices) { m_apart = voices; }
        [[nodiscard]] const float *apart(uint32_t voice) const noexcept
        {
            return (m_apartRendered >> voice) & 1u ? m_apartData.data() + voice * m_apartFrames : nullptr;
        }
        // Called with the IRQINFO value when a voice or transfer reaches an enabled IRQ address. Voices are tested
        // as they step (an idle voice when its walk is caught up), so the sample can be later than IopSpu2's.
        void setIrqSink(std::function<void(uint64_t sample, uint16_t irqInfo)> sink) { m_irqSink = std::move(sink); }

    private:
        struct Voice
        {
            uint32_t startA = 0u;
            uint32_t loopStartA = 0u;
            uint32_t nextA = 0u;
            uint32_t sampleIndex = 28u;
            int32_t counter = 0;
            uint8_t loopFlags = 0u;
            bool manualLoop = false;
            int32_t envelope = 0;
            uint8_t phase = 0u;
            uint64_t idleFrom = 0u; // the position its idle walk has been caught up to
        };

        struct Decoder
        {
            std::array<int16_t, 28> pcm{};
            int32_t history1 = 0;
            int32_t history2 = 0;
            int32_t previous = 0;
            int32_t current = 0;
        };

        enum class EventType : uint8_t
        {
            Write,
            DmaWrite,
            DmaRead,
            DmaStart,
            Reset
        };

        struct Event
        {
            uint64_t at;
            EventType type;
            uint32_t a;     // offset or core
            uint32_t b;     // value or byte count
            size_t data;    // DmaWrite: start in m_eventBytes
        };

        [[nodiscard]] uint16_t &reg(uint32_t offset) noexcept { return m_regs[(offset & 0x7FEu) >> 1u]; }
        [[nodiscard]] uint16_t reg(uint32_t offset) const noexcept { return m_regs[(offset & 0x7FEu) >> 1u]; }

        void push(const Event &event);
        void applyDue();
        void settle();
        void apply(const Event &event);
        void reset();
        void write16(uint32_t offset, uint16_t value);
        void dmaWrite(uint32_t core, const uint8_t *source, size_t bytes);
        void dmaRead(uint32_t core, size_t bytes);
        void renderSpan(int16_t *out, size_t frames, size_t tapBase);
        void catchUpIdle();
        void walkIdle(uint32_t core, uint32_t index, uint64_t samples);
        void blockStart(uint32_t core, uint32_t index, Voice &voice);

        void testIrqAddress(uint32_t first, uint32_t count);
        void keyOn(uint32_t core, uint32_t voice);
        void keyOff(uint32_t core, uint32_t voice);
        int32_t runVoice(uint32_t core, uint32_t voice);
        void stepAddress(uint32_t core, uint32_t voice);
        void stepEnvelope(Voice &voice, uint16_t adsr1, uint16_t adsr2);
        void decodeBlock(uint32_t core, uint32_t voice, uint32_t address);

        std::array<uint16_t, 0x400> m_regs{};
        std::vector<uint16_t> m_ram;
        std::array<std::array<Voice, kVoices>, kCores> m_voices{};
        std::array<uint32_t, kCores> m_endx{};
        std::array<uint32_t, kCores> m_transferAddress{};
        std::array<std::array<Decoder, kVoices>, kCores> m_decoders{};
        std::array<std::array<std::array<int16_t, 4>, kVoices>, kCores> m_interpolation{};

        uint64_t m_position = 0u;
        uint64_t m_clock = 0u; // the sample being rendered, for the IRQ sink
        std::vector<Event> m_events; // a FIFO: m_eventHead is the next to apply
        size_t m_eventHead = 0u;
        std::vector<uint8_t> m_eventBytes;
        bool m_idleSkip = true;
        bool m_taps = false;
        std::vector<int32_t> m_tapData;
        size_t m_tapFrames = 0u;
        uint64_t m_apart = 0u, m_apartRendered = 0u;
        std::vector<float> m_apartData;
        size_t m_apartFrames = 0u;
        std::function<void(uint64_t, uint16_t)> m_irqSink;
#ifdef RC_AUDIO_FAULTS
        Fault m_fault = Fault::None;
#endif
    };
}
