// Spu2Mixer: see spu2_mixer.h. The voice model below (keyOn, keyOff, runVoice, stepAddress, decodeBlock,
// stepEnvelope, testIrqAddress, the register writes, the mix) is IopSpu2's, line for line; keep it that way, since
// rc_audio_replay checks it sample for sample against the emulated path.
#include "spu2_mixer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>

#ifdef RC_AUDIO_FAULTS
#define RC_FAULT(name) (m_fault == Fault::name)
#else
#define RC_FAULT(name) false
#endif

namespace rc::audio
{
    namespace
    {
        constexpr uint32_t kCoreStride = 0x400u;
        constexpr uint32_t kSharedBase = 0x760u;
        constexpr uint32_t kVoiceParamsEnd = 0x180u;
        constexpr uint32_t kVoiceAddressBase = 0x1C0u;
        constexpr uint32_t kVoiceAddressStride = 0xCu;
        constexpr uint32_t kVoiceAddressEnd = kVoiceAddressBase + Spu2Mixer::kVoices * kVoiceAddressStride;
        constexpr uint32_t kKeyOn0 = 0x1A0u;
        constexpr uint32_t kKeyOn1 = 0x1A2u;
        constexpr uint32_t kKeyOff0 = 0x1A4u;
        constexpr uint32_t kKeyOff1 = 0x1A6u;
        constexpr uint32_t kTransferAddressHigh = 0x1A8u;
        constexpr uint32_t kTransferAddressLow = 0x1AAu;
        constexpr uint32_t kTransferData = 0x1ACu;
        constexpr uint32_t kAttr = 0x19Au;
        constexpr uint32_t kIrqAddressHigh = 0x19Cu;
        constexpr uint32_t kIrqAddressLow = 0x19Eu;
        constexpr uint16_t kAttrIrqEnable = 0x40u;
        constexpr uint32_t kIrqInfo = 0x7C2u;
        constexpr uint32_t kEndFlags0 = 0x340u;
        constexpr uint32_t kEndFlags1 = 0x342u;
        constexpr uint32_t kStatus = 0x344u;

        constexpr uint32_t kParamPitch = 2u;
        constexpr uint32_t kParamAdsr1 = 3u;
        constexpr uint32_t kParamAdsr2 = 4u;
        constexpr uint32_t kParamEnvelope = 5u;

        constexpr uint32_t kAddressMask = 0xFFFFFu;
        constexpr uint8_t kLoopEnd = 0x1u;
        constexpr uint8_t kLoopRepeat = 0x2u;
        constexpr uint8_t kLoopStart = 0x4u;
        constexpr uint32_t kSamplesPerBlock = 28u;
        constexpr int32_t kPitchStep = 4096;
        constexpr int32_t kMaxPitch = 0x3FFF;
        constexpr int64_t kEnvelopeMax = 0x7FFFFFFF;
        constexpr uint16_t kStatusDmaReady = 0x80u;

        constexpr uint8_t kPhaseOff = 0u;
        constexpr uint8_t kPhaseAttack = 1u;
        constexpr uint8_t kPhaseDecay = 2u;
        constexpr uint8_t kPhaseSustain = 3u;
        constexpr uint8_t kPhaseSustainEnd = 4u;
        constexpr uint8_t kPhaseRelease = 5u;

        constexpr std::array<int32_t, 8> kInverseExpOffsets{0, 4, 6, 8, 9, 10, 11, 12};

        int64_t envelopeRate(int32_t index)
        {
            const int32_t shift = index >> 2;
            int64_t rate = (index & 3) + 4;
            if (shift < 0)
                rate >>= std::min(-shift, 62);
            else
                rate <<= std::min(shift, 40);
            return std::min<int64_t>(rate, 0x3FFFFFFF);
        }

        int32_t volume(uint16_t value)
        {
            if (value & 0x8000u)
                return 0;
            return static_cast<int16_t>(value << 1u);
        }

        int32_t scale(int32_t sample, int32_t gain)
        {
            return static_cast<int32_t>((static_cast<int64_t>(sample) * gain) >> 15);
        }

        int32_t saturate(int32_t sample)
        {
            return std::clamp(sample, -32768, 32767);
        }

        // IopSpu2's kernel, built the same way (the same doubles, the same rounding), so the table is identical.
        const auto kInterpolationWeights = []
        {
            std::array<double, 512> kernel{};
            double total = 0.0;
            for (size_t index = 0u; index < kernel.size(); ++index)
            {
                const double position = static_cast<double>(index) + 0.5;
                const double window = 1.0 + (std::cos(std::numbers::pi * position / 511.5) - 1.0) * 0.5
                                          + (std::cos(std::numbers::pi * position / 255.75) - 1.0) * 0.08;
                const double value = std::sin(std::numbers::pi * position / 500.0) * window / position;
                kernel[511u - index] = value;
                total += value;
            }
            const double normalization = 32640.0 * 128.0 / total;
            std::array<std::array<int16_t, 4>, 256> result{};
            for (size_t phase = 0u; phase < result.size(); ++phase)
            {
                const std::array<size_t, 4> indices{255u - phase, 511u - phase, phase + 256u, phase};
                double sum = 0.0;
                for (const size_t index : indices)
                    sum += kernel[index] * normalization;
                const double correction = (sum - 32640.0) / 4.0;
                for (size_t tap = 0u; tap < indices.size(); ++tap)
                    result[phase][tap] = static_cast<int16_t>(std::lround(kernel[indices[tap]] * normalization - correction));
            }
            return result;
        }();
    }

    Spu2Mixer::Spu2Mixer()
        : m_ram(kRamHalfwords)
    {
        reset();
    }

    // ---- the queue

    void Spu2Mixer::push(const Event &event)
    {
        m_events.push_back(event);
        if (event.at != kNow && event.at < m_position)
            m_events.back().at = m_position; // stamped in the past: applied at once, in order
    }

    void Spu2Mixer::queueWrite(uint64_t at, uint32_t offset, uint16_t value)
    {
        push({at, EventType::Write, offset, value, 0u});
    }

    void Spu2Mixer::queueDmaWrite(uint64_t at, uint32_t core, const uint8_t *bytes, size_t count)
    {
        const size_t start = m_eventBytes.size();
        m_eventBytes.insert(m_eventBytes.end(), bytes, bytes + count);
        push({at, EventType::DmaWrite, core, static_cast<uint32_t>(count), start});
    }

    void Spu2Mixer::queueDmaRead(uint64_t at, uint32_t core, size_t count)
    {
        push({at, EventType::DmaRead, core, static_cast<uint32_t>(count), 0u});
    }

    void Spu2Mixer::queueDmaStart(uint64_t at, uint32_t core)
    {
        push({at, EventType::DmaStart, core, 0u, 0u});
    }

    void Spu2Mixer::queueReset(uint64_t at)
    {
        push({at, EventType::Reset, 0u, 0u, 0u});
    }

    void Spu2Mixer::applyDue()
    {
        bool caughtUp = false;
        // In the order queued; an event stamped later than now waits for its sample without holding up the due ones
        // behind it (the sound effects' writes of a slow frame's later ticks, NativeSound::setTickLead: the music's
        // and the transfers' writes behind them are not theirs to wait for). The waiting ones keep their order.
        size_t kept = m_eventHead;
        for (size_t i = m_eventHead; i < m_events.size(); ++i)
        {
            const Event event = m_events[i];
            if (event.at != kNow && event.at > m_position)
            {
                m_events[kept++] = event;
                continue;
            }
            if (!caughtUp)
            {
                catchUpIdle(); // an event may change RAM, a pitch or a voice: idle walks first reach this point
                caughtUp = true;
            }
            apply(event);
        }
        m_events.resize(kept);
        if (m_eventHead == m_events.size())
        {
            m_events.clear();
            m_eventBytes.clear();
            m_eventHead = 0u;
        }
    }

    uint32_t Spu2Mixer::pendingKeyOns(uint32_t core) const
    {
        uint32_t bits = 0u;
        for (size_t i = m_eventHead; i < m_events.size(); ++i)
        {
            const Event &event = m_events[i];
            if (event.type != EventType::Write || (event.a & 0x7FEu) / kCoreStride != core)
                continue;
            const uint32_t local = (event.a & 0x7FEu) % kCoreStride;
            if (local == kKeyOn0)
                bits |= event.b & 0xFFFFu;
            else if (local == kKeyOn1)
                bits |= (event.b & 0xFFu) << 16;
        }
        return bits;
    }

    void Spu2Mixer::apply(const Event &event)
    {
        switch (event.type)
        {
        case EventType::Write:
            write16(event.a, static_cast<uint16_t>(event.b));
            break;
        case EventType::DmaWrite:
            dmaWrite(event.a, m_eventBytes.data() + event.data, event.b);
            break;
        case EventType::DmaRead:
            dmaRead(event.a, event.b);
            break;
        case EventType::DmaStart:
            reg(event.a * kCoreStride + kStatus) |= kStatusDmaReady;
            break;
        case EventType::Reset:
            reset();
            break;
        }
    }

    // ---- reads

    // A read sees the events due by now (an event stamped at the position was queued before the read) and the idle
    // walks up to now.
    void Spu2Mixer::settle()
    {
        applyDue();
        catchUpIdle();
    }

    uint16_t Spu2Mixer::read16(uint32_t offset)
    {
        settle();
        offset &= 0x7FEu;
        if (offset >= kSharedBase)
            return reg(offset);
        const uint32_t core = offset / kCoreStride;
        const uint32_t local = offset % kCoreStride;
        if (local < kVoiceParamsEnd)
        {
            const uint32_t voice = local >> 4u;
            if (((local & 0xFu) >> 1u) == kParamEnvelope && voice < kVoices)
                return static_cast<uint16_t>(std::max(m_voices[core][voice].envelope, 0) >> 16);
            return reg(offset);
        }
        if (local >= kVoiceAddressBase && local < kVoiceAddressEnd)
        {
            const Voice &voice = m_voices[core][(local - kVoiceAddressBase) / kVoiceAddressStride];
            switch (((local - kVoiceAddressBase) % kVoiceAddressStride) >> 1u)
            {
            case 0:
                return static_cast<uint16_t>(voice.startA >> 16);
            case 1:
                return static_cast<uint16_t>(voice.startA);
            case 2:
                return static_cast<uint16_t>(voice.loopStartA >> 16);
            case 3:
                return static_cast<uint16_t>(voice.loopStartA);
            case 4:
                return static_cast<uint16_t>(voice.nextA >> 16);
            default:
                return static_cast<uint16_t>(voice.nextA);
            }
        }
        switch (local)
        {
        case kTransferAddressHigh:
            return static_cast<uint16_t>(m_transferAddress[core] >> 16);
        case kTransferAddressLow:
            return static_cast<uint16_t>(m_transferAddress[core]);
        case kEndFlags0:
            return static_cast<uint16_t>(m_endx[core] & ~pendingKeyOns(core));
        case kEndFlags1:
            return static_cast<uint16_t>((m_endx[core] & ~pendingKeyOns(core)) >> 16);
        default:
            return reg(offset);
        }
    }

    uint32_t Spu2Mixer::endFlags(uint32_t core)
    {
        settle();
        // A key-on queued for a later sample (NativeSound::setTickLead) clears its voice's flag when it is applied:
        // answered as if it had been, so the game does not free a voice it has just keyed on.
        return m_endx[core] & ~pendingKeyOns(core);
    }

    uint32_t Spu2Mixer::nextAddress(uint32_t core, uint32_t voice)
    {
        settle();
        return m_voices[core][voice].nextA;
    }

    int32_t Spu2Mixer::envelope(uint32_t core, uint32_t voice)
    {
        settle();
        return m_voices[core][voice].envelope;
    }

    // ---- IopSpu2's state changes

    void Spu2Mixer::reset()
    {
        m_regs.fill(0u);
        std::fill(m_ram.begin(), m_ram.end(), uint16_t{0});
        for (auto &core : m_voices)
            core.fill(Voice{});
        for (auto &core : m_voices)
            for (Voice &voice : core)
                voice.idleFrom = m_position;
        m_endx.fill(0u);
        m_transferAddress.fill(0u);
        for (auto &core : m_decoders)
            core.fill(Decoder{});
        m_interpolation = {};
    }

    void Spu2Mixer::write16(uint32_t offset, uint16_t value)
    {
        offset &= 0x7FEu;
        reg(offset) = value;
        if (offset >= kSharedBase)
        {
            for (uint32_t sharedCore = 0u; sharedCore < kCores; ++sharedCore)
            {
                const uint32_t shared = kSharedBase + sharedCore * 0x28u;
                if (offset == shared || offset == shared + 2u)
                    reg(offset + 0x10u) = static_cast<uint16_t>(volume(value));
            }
            return;
        }
        const uint32_t core = offset / kCoreStride;
        if ((offset % kCoreStride) == kAttr && (value & kAttrIrqEnable) == 0u)
            reg(kIrqInfo) = static_cast<uint16_t>(reg(kIrqInfo) & ~(4u << core));
        const uint32_t local = offset % kCoreStride;
        if (local < kVoiceParamsEnd)
        {
            const uint32_t voice = local >> 4u;
            if ((local & 0xFu) <= 2u && voice < kVoices)
                reg(offset + 0xCu) = static_cast<uint16_t>(volume(value));
            if (((local & 0xFu) >> 1u) == kParamEnvelope && voice < kVoices)
                m_voices[core][voice].envelope = static_cast<int32_t>((static_cast<uint32_t>(value) << 16) | value) & 0x7FFFFFFF;
            return;
        }
        if (local >= kVoiceAddressBase && local < kVoiceAddressEnd)
        {
            Voice &voice = m_voices[core][(local - kVoiceAddressBase) / kVoiceAddressStride];
            const uint32_t high = (static_cast<uint32_t>(value) & 0xFu) << 16;
            switch (((local - kVoiceAddressBase) % kVoiceAddressStride) >> 1u)
            {
            case 0:
                voice.startA = high | (voice.startA & 0xFFF8u);
                break;
            case 1:
                voice.startA = (voice.startA & 0xF0000u) | (value & 0xFFF8u);
                break;
            case 2:
                voice.loopStartA = high | (voice.loopStartA & 0xFFF8u);
                voice.manualLoop = true;
                break;
            case 3:
                voice.loopStartA = (voice.loopStartA & 0xF0000u) | (value & 0xFFF8u);
                voice.manualLoop = true;
                break;
            case 4:
                voice.nextA = high | (voice.nextA & 0xFFFFu);
                voice.sampleIndex = kSamplesPerBlock;
                break;
            default:
                voice.nextA = (voice.nextA & 0xF0000u) | value;
                voice.sampleIndex = kSamplesPerBlock;
                break;
            }
            return;
        }
        switch (local)
        {
        case kKeyOn0:
        case kKeyOn1:
        {
            const uint32_t first = local == kKeyOn0 ? 0u : 16u;
            for (uint32_t bit = 0; bit < 16u && first + bit < kVoices; ++bit)
                if ((value >> bit) & 1u)
                    keyOn(core, first + bit);
            break;
        }
        case kKeyOff0:
        case kKeyOff1:
        {
            const uint32_t first = local == kKeyOff0 ? 0u : 16u;
            for (uint32_t bit = 0; bit < 16u && first + bit < kVoices; ++bit)
                if ((value >> bit) & 1u)
                    keyOff(core, first + bit);
            break;
        }
        case kTransferAddressHigh:
            m_transferAddress[core] = ((static_cast<uint32_t>(value) & 0xFu) << 16) | (m_transferAddress[core] & 0xFFFFu);
            break;
        case kTransferAddressLow:
            m_transferAddress[core] = (m_transferAddress[core] & 0xF0000u) | value;
            break;
        case kTransferData:
            m_ram[m_transferAddress[core]] = value;
            m_transferAddress[core] = (m_transferAddress[core] + 1u) & kAddressMask;
            break;
        case kEndFlags0:
            m_endx[core] &= 0xFF0000u;
            break;
        case kEndFlags1:
            m_endx[core] &= 0xFFFFu;
            break;
        default:
            break;
        }
    }

    void Spu2Mixer::dmaWrite(uint32_t core, const uint8_t *source, size_t bytes)
    {
        uint32_t address = m_transferAddress[core];
        testIrqAddress(address, static_cast<uint32_t>(bytes / 2u));
        for (size_t i = 0; i + 2u <= bytes; i += 2u)
        {
            m_ram[address] = static_cast<uint16_t>(source[i] | (source[i + 1u] << 8));
            address = (address + 1u) & kAddressMask;
        }
        m_transferAddress[core] = address;
    }

    void Spu2Mixer::dmaRead(uint32_t core, size_t bytes)
    {
        const uint32_t address = m_transferAddress[core];
        testIrqAddress(address, static_cast<uint32_t>(bytes / 2u));
        m_transferAddress[core] = (address + static_cast<uint32_t>(bytes / 2u)) & kAddressMask;
    }

    void Spu2Mixer::testIrqAddress(uint32_t first, uint32_t count)
    {
        bool raised = false;
        for (uint32_t core = 0u; core < kCores; ++core)
        {
            const uint32_t base = core * kCoreStride;
            if ((reg(base + kAttr) & kAttrIrqEnable) == 0u)
                continue;
            const uint16_t bit = static_cast<uint16_t>(4u << core);
            if ((reg(kIrqInfo) & bit) != 0u)
                continue;
            const uint32_t irqAddress =
                ((static_cast<uint32_t>(reg(base + kIrqAddressHigh)) << 16) | reg(base + kIrqAddressLow)) & kAddressMask;
            if (((irqAddress - first) & kAddressMask) < count)
            {
                reg(kIrqInfo) = static_cast<uint16_t>(reg(kIrqInfo) | bit);
                raised = true;
            }
        }
        if (raised && m_irqSink)
            m_irqSink(m_clock, reg(kIrqInfo));
    }

    // ---- rendering

    void Spu2Mixer::render(int16_t *out, size_t frames)
    {
        if (m_taps)
        {
            m_tapFrames = frames;
            m_tapData.assign(kCores * kVoices * frames * 2u, 0);
        }
        m_apartRendered = m_apart;
        if (m_apart)
        {
            m_apartFrames = frames;
            m_apartData.assign(kCores * kVoices * frames, 0.0f);
        }
        size_t done = 0u;
        while (done < frames)
        {
            applyDue();
            size_t span = frames - done;
            for (size_t i = m_eventHead; i < m_events.size(); ++i) // all waiting for later samples: up to the first
                span = static_cast<size_t>(std::min<uint64_t>(span, m_events[i].at - m_position));
            renderSpan(out + done * 2u, span, done);
            done += span;
        }
        // Walked here as well as before events, so a long stretch without events (23 s of intro screens in the boot
        // trace) costs a little per block, not 140 ms at the next event.
        catchUpIdle();
    }

    // frames samples with no event between them: each core's volumes and masks are read once.
    void Spu2Mixer::renderSpan(int16_t *out, size_t frames, size_t tapBase)
    {
        struct CoreMix
        {
            uint32_t leftMask, rightMask;
            uint16_t mixer, attr;
            int32_t external[2], master[2];
            std::array<int32_t, kVoices> left, right;
            std::array<uint8_t, kVoices> run;
            uint32_t runCount;
        };
        std::array<CoreMix, kCores> mix;
        for (uint32_t core = 0u; core < kCores; ++core)
        {
            CoreMix &m = mix[core];
            const uint32_t base = core * kCoreStride;
            const uint32_t shared = kSharedBase + core * 0x28u;
            m.leftMask = reg(base + 0x188u) | (static_cast<uint32_t>(reg(base + 0x18Au)) << 16u);
            m.rightMask = reg(base + 0x190u) | (static_cast<uint32_t>(reg(base + 0x192u)) << 16u);
            m.mixer = reg(base + 0x198u);
            m.attr = reg(base + 0x19Au);
            for (uint32_t channel = 0u; channel < 2u; ++channel)
            {
                m.external[channel] = static_cast<int16_t>(reg(shared + 8u + channel * 2u));
                m.master[channel] = volume(reg(shared + channel * 2u));
            }
            m.runCount = 0u;
            for (uint32_t index = 0u; index < kVoices; ++index)
            {
                const uint32_t params = base + index * 0x10u;
                m.left[index] = (m.leftMask & (1u << index)) ? volume(reg(params)) : 0;
                m.right[index] = (m.rightMask & (1u << index)) ? volume(reg(params + 2u)) : 0;
                // Idle voices wait for catchUpIdle; a voice that ends inside the span runs on to its end.
                if (!m_idleSkip || m_voices[core][index].phase != kPhaseOff)
                    m.run[m.runCount++] = static_cast<uint8_t>(index);
            }
        }

        // What the masks, the masters and the way from core 0 through core 1 would make of a voice's two channels together.
        std::array<float, kCores> apart{};
        if (m_apart)
            for (uint32_t channel = 0u; channel < 2u; ++channel)
            {
                const CoreMix &first = mix[0], &last = mix[1];
                const float out1 = (last.attr & 0x4000u) ? static_cast<float>(last.master[channel]) / 32768.0f : 0.0f;
                const float through = (last.mixer & (0x80u >> channel)) ? static_cast<float>(last.external[channel]) / 32768.0f : 0.0f;
                if (last.mixer & (0x800u >> channel))
                    apart[1] += 0.25f * out1;
                if ((first.mixer & (0x800u >> channel)) && (first.attr & 0x4000u))
                    apart[0] += 0.25f * static_cast<float>(first.master[channel]) / 32768.0f * through * out1;
            }

        for (size_t frame = 0u; frame < frames; ++frame)
        {
            m_clock = m_position + frame;
            std::array<int32_t, 2> external{};
            for (uint32_t core = 0u; core < kCores; ++core)
            {
                const CoreMix &m = mix[core];
                std::array<int32_t, 2> output{};
                for (uint32_t i = 0u; i < m.runCount; ++i)
                {
                    const uint32_t index = m.run[i];
                    const int32_t sample = runVoice(core, index);
                    if (sample == 0)
                        continue;
                    const int32_t left = scale(sample, m.left[index]);
                    const int32_t right = scale(sample, m.right[index]);
                    if ((m_apart >> (core * kVoices + index)) & 1u)
                        m_apartData[(core * kVoices + index) * m_apartFrames + tapBase + frame] = static_cast<float>(left + right) * apart[core];
                    else
                    {
                        output[0] += left;
                        output[1] += right;
                    }
                    if (m_taps)
                    {
                        int32_t *tap = m_tapData.data() + ((core * kVoices + index) * m_tapFrames + tapBase + frame) * 2u;
                        tap[0] = left;
                        tap[1] = right;
                    }
                }
                for (uint32_t channel = 0u; channel < 2u; ++channel)
                {
                    if (!(m.mixer & (0x800u >> channel)))
                        output[channel] = 0;
                    if (m.mixer & (0x80u >> channel))
                        output[channel] += scale(external[channel], m.external[channel]);
                    output[channel] = scale(saturate(output[channel]), m.master[channel]);
                    if (!(m.attr & 0x4000u))
                        output[channel] = 0;
                }
                external = output;
            }
            out[frame * 2u] = static_cast<int16_t>(external[0]);
            out[frame * 2u + 1u] = static_cast<int16_t>(external[1]);
        }

        m_position += frames;
        for (uint32_t core = 0u; core < kCores; ++core)
            for (uint32_t i = 0u; i < mix[core].runCount; ++i)
                m_voices[core][mix[core].run[i]].idleFrom = m_position;
    }

    // Each idle voice's walk from idleFrom to now, in whole blocks: what runVoice would have done sample by sample
    // with the voice off (no decode, no envelope), at the pitch it has had since (a pitch write catches up first).
    void Spu2Mixer::catchUpIdle()
    {
        for (uint32_t core = 0u; core < kCores; ++core)
            for (uint32_t index = 0u; index < kVoices; ++index)
            {
                Voice &voice = m_voices[core][index];
                if (voice.idleFrom >= m_position)
                    continue;
                const uint64_t samples = m_position - voice.idleFrom;
                voice.idleFrom = m_position;
                if (voice.phase == kPhaseOff && !RC_FAULT(NaiveIdleSkip))
                    walkIdle(core, index, samples);
            }
    }

    void Spu2Mixer::walkIdle(uint32_t core, uint32_t index, uint64_t samples)
    {
        Voice &voice = m_voices[core][index];
        const int32_t pitch = std::min<int32_t>(reg(core * kCoreStride + index * 0x10u + kParamPitch * 2u), kMaxPitch);
        if (pitch == 0)
            return;
        // Sample by sample the counter gains the pitch and loses 4096 per step while above 0, so after n samples it
        // is in (-4096, 0] and the steps taken are the whole count.
        const int64_t counter = voice.counter + static_cast<int64_t>(samples) * pitch;
        uint64_t steps = counter > 0 ? static_cast<uint64_t>((counter + kPitchStep - 1) / kPitchStep) : 0u;
        voice.counter = static_cast<int32_t>(counter - static_cast<int64_t>(steps) * kPitchStep);
        m_clock = m_position;
        while (steps != 0u)
        {
            if (voice.sampleIndex >= kSamplesPerBlock)
                blockStart(core, index, voice);
            // stepAddress with the voice off: the index counts, the address moves every 4th, a block end loops.
            const uint32_t from = voice.sampleIndex;
            const uint32_t to = from + static_cast<uint32_t>(std::min<uint64_t>(steps, kSamplesPerBlock - from));
            steps -= to - from;
            for (uint32_t at = (from / 4u + 1u) * 4u; at <= to; at += 4u)
            {
                voice.nextA = (voice.nextA + 1u) & kAddressMask;
                if ((voice.nextA & 7u) != 0u)
                    continue;
                if (voice.loopFlags & kLoopEnd)
                {
                    m_endx[core] |= 1u << index;
                    voice.nextA = voice.loopStartA;
                    if (!(voice.loopFlags & kLoopRepeat))
                    {
                        voice.envelope = 0;
                        voice.phase = kPhaseOff;
                    }
                }
            }
            voice.sampleIndex = to;
        }
    }

    // The first part of stepAddress: a new block's flags (and its samples when the voice is on).
    void Spu2Mixer::blockStart(uint32_t core, uint32_t index, Voice &voice)
    {
        const uint32_t block = voice.nextA & ~7u & kAddressMask;
        testIrqAddress(block, 8u);
        if (voice.phase != kPhaseOff)
            decodeBlock(core, index, block);
        voice.loopFlags = static_cast<uint8_t>(m_ram[block] >> 8);
        if ((voice.loopFlags & kLoopStart) && !voice.manualLoop)
            voice.loopStartA = block;
        voice.sampleIndex = 0u;
        voice.nextA = (block + 1u) & kAddressMask;
    }

    void Spu2Mixer::keyOn(uint32_t core, uint32_t index)
    {
        // RC_AUDIO_KON_LOG=1 (a test aid): the output sample each voice keys on at (the Dolby pair's spacing).
        static const bool konLog = [] { const char *v = std::getenv("RC_AUDIO_KON_LOG"); return v && *v == '1'; }();
        if (konLog)
            std::fprintf(stderr, "[kon] %llu %u %u\n", static_cast<unsigned long long>(m_position), core, index);
        Voice &voice = m_voices[core][index];
        if (voice.startA & 7u)
            voice.startA = ((voice.startA + 8u) & ~7u) & kAddressMask;
        voice.nextA = voice.startA;
        voice.sampleIndex = kSamplesPerBlock;
        voice.counter = 0;
        voice.loopFlags = 0u;
        voice.manualLoop = false;
        voice.envelope = 0;
        voice.phase = kPhaseAttack;
        m_decoders[core][index] = {};
        m_interpolation[core][index] = {};
        m_endx[core] &= ~(1u << index);
    }

    void Spu2Mixer::keyOff(uint32_t core, uint32_t index)
    {
        if (RC_FAULT(DropKeyOff))
            return;
        Voice &voice = m_voices[core][index];
        if (voice.phase != kPhaseOff)
            voice.phase = kPhaseRelease;
    }

    int32_t Spu2Mixer::runVoice(uint32_t core, uint32_t index)
    {
        Voice &voice = m_voices[core][index];
        const uint32_t params = core * kCoreStride + index * 0x10u;
        const int32_t pitch = std::min<int32_t>(reg(params + kParamPitch * 2u), kMaxPitch);
        if (voice.phase == kPhaseOff && pitch == 0)
            return 0;
        if (voice.phase != kPhaseOff)
        {
            const uint16_t adsr1 = reg(params + kParamAdsr1 * 2u);
            const uint16_t adsr2 = reg(params + kParamAdsr2 * 2u);
            stepEnvelope(voice, adsr1, adsr2);
        }
        voice.counter += pitch;
        while (voice.counter > 0)
        {
            stepAddress(core, index);
            voice.counter -= kPitchStep;
        }
        if (voice.phase == kPhaseOff || voice.envelope == 0)
            return 0;
        const int32_t fraction = voice.counter + kPitchStep;
        const int32_t phase = std::min((fraction >> 4) + (RC_FAULT(InterpOffByOne) ? 1 : 0), 255);
        const auto &weights = kInterpolationWeights[phase];
        const auto &history = m_interpolation[core][index];
        int32_t pcm = 0;
        for (size_t tap = 0u; tap < history.size(); ++tap)
            pcm += scale(history[tap], weights[tap]);
        return scale(saturate(pcm), voice.envelope >> 16);
    }

    void Spu2Mixer::decodeBlock(uint32_t core, uint32_t index, uint32_t address)
    {
        Decoder &decoder = m_decoders[core][index];
        constexpr std::array<int32_t, 5> first{0, 60, 115, 98, 122};
        constexpr std::array<int32_t, 5> second{0, 0, -52, -55, -60};
        const uint16_t header = m_ram[address];
        const uint32_t predictor = (header >> 4u) & 0xFu;
        const int32_t c1 = predictor < first.size() ? first[predictor] : 0;
        const int32_t c2 = predictor < second.size() ? second[predictor] : 0;
        const uint32_t shift = header & 0xFu;
        int32_t h1 = decoder.history1;
        int32_t h2 = decoder.history2;
        uint32_t sample = 0u;
        for (uint32_t word = 0u; word < 7u; ++word)
        {
            uint32_t packed = m_ram[(address + 1u + word) & kAddressMask];
            for (uint32_t sub = 0u; sub < 4u; ++sub)
            {
                const int32_t nibble = static_cast<int32_t>(packed & 0xFu);
                packed >>= 4u;
                const int32_t signedNibble = nibble >= 8 ? nibble - 16 : nibble;
                const int32_t raw = (signedNibble * 4096) >> shift;
                const int32_t filtered = raw + ((h1 * c1 + h2 * c2 + 32) >> 6);
                const int32_t decoded = saturate(filtered);
                decoder.pcm[sample++] = static_cast<int16_t>(decoded);
                h2 = h1;
                h1 = decoded;
            }
        }
        decoder.history1 = h1;
        decoder.history2 = h2;
    }

    void Spu2Mixer::stepAddress(uint32_t core, uint32_t index)
    {
        Voice &voice = m_voices[core][index];
        if (voice.sampleIndex >= kSamplesPerBlock)
            blockStart(core, index, voice);
        if (voice.phase != kPhaseOff)
        {
            Decoder &decoder = m_decoders[core][index];
            decoder.previous = decoder.current;
            decoder.current = decoder.pcm[voice.sampleIndex];
            auto &history = m_interpolation[core][index];
            history[0] = history[1];
            history[1] = history[2];
            history[2] = history[3];
            history[3] = static_cast<int16_t>(decoder.current);
        }
        ++voice.sampleIndex;
        if ((voice.sampleIndex & 3u) != 0u)
            return;
        voice.nextA = (voice.nextA + 1u) & kAddressMask;
        if ((voice.nextA & 7u) != 0u)
            return;
        if (voice.loopFlags & kLoopEnd)
        {
            m_endx[core] |= 1u << index;
            voice.nextA = voice.loopStartA;
            if (!(voice.loopFlags & kLoopRepeat))
            {
                voice.envelope = 0;
                voice.phase = kPhaseOff;
            }
        }
    }

    void Spu2Mixer::stepEnvelope(Voice &voice, uint16_t adsr1, uint16_t adsr2)
    {
        const bool attackExp = (adsr1 & 0x8000u) != 0u;
        const int32_t attackRate = (adsr1 >> 8) & 0x7F;
        const int32_t decayRate = (adsr1 >> 4) & 0xF;
        const int32_t sustainLevel = adsr1 & 0xF;
        const bool sustainExp = (adsr2 & 0x8000u) != 0u;
        const bool sustainDown = (adsr2 & 0x4000u) != 0u;
        const int32_t sustainRate = (adsr2 >> 6) & 0x7F;
        const bool releaseExp = (adsr2 & 0x20u) != 0u;
        const int32_t releaseRate = adsr2 & 0x1F;
        int64_t value = voice.envelope;
        const int32_t expOffset = kInverseExpOffsets[(value >> 28) & 7];

        switch (voice.phase)
        {
        case kPhaseAttack:
            if (value >= kEnvelopeMax)
            {
                voice.phase = kPhaseDecay;
                break;
            }
            value += envelopeRate((attackRate ^ 0x7F) - ((attackExp && value >= 0x60000000) ? 0x18 : 0x10)
                                  - (RC_FAULT(AttackStep) ? 1 : 0));
            if (value >= kEnvelopeMax)
            {
                value = kEnvelopeMax;
                voice.phase = kPhaseDecay;
            }
            break;
        case kPhaseDecay:
        {
            value -= envelopeRate(((decayRate ^ 0x1F) * 4) - 0x18 + expOffset);
            const int64_t level = sustainLevel == 0xF ? kEnvelopeMax : (static_cast<int64_t>(sustainLevel) + 1) << 27;
            if (value <= level)
            {
                value = std::max<int64_t>(value, 0);
                voice.phase = kPhaseSustain;
            }
            break;
        }
        case kPhaseSustain:
            if (sustainDown)
            {
                value -= sustainExp ? envelopeRate((sustainRate ^ 0x7F) - 0x1B + expOffset)
                                    : envelopeRate((sustainRate ^ 0x7F) - 0xF);
                if (value <= 0)
                {
                    value = 0;
                    voice.phase = kPhaseSustainEnd;
                }
            }
            else
            {
                value += envelopeRate((sustainRate ^ 0x7F) - ((sustainExp && value >= 0x60000000) ? 0x18 : 0x10));
                if (value >= kEnvelopeMax)
                {
                    value = kEnvelopeMax;
                    voice.phase = kPhaseSustainEnd;
                }
            }
            break;
        case kPhaseSustainEnd:
            value = sustainDown ? 0 : kEnvelopeMax;
            break;
        case kPhaseRelease:
            value -= releaseExp ? envelopeRate(((releaseRate ^ 0x1F) * 4) - 0x18 + expOffset)
                                : envelopeRate(((releaseRate ^ 0x1F) * 4) - 0xC - (RC_FAULT(ReleaseStep) ? 4 : 0));
            if (value <= 0)
            {
                value = 0;
                voice.phase = kPhaseOff;
            }
            break;
        default:
            value = 0;
            break;
        }
        voice.envelope = static_cast<int32_t>(value);
    }
}
