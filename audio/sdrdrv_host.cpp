#include "sdrdrv_host.h"

#include <cstring>

// Addresses in the comments are the modules' own (their load images from 0): "sdrdrv 0x16c" is SDRDRV.IRX's RPC
// handler, "libsd 0x2fb0" LIBSD.IRX's sceSdSetParam. The order of the writes and reads below is the order of the
// stores and loads in that code; keep it so, the shadow check compares it write by write.

namespace rc::audio
{
    namespace
    {
        // SPU2 registers (offsets from 0x1F900000; core 1 at +0x400).
        constexpr uint32_t kCoreStride = 0x400u;
        constexpr uint32_t kRegisterEnd = 0x800u;
        constexpr uint32_t kMmix = 0x198u;
        constexpr uint32_t kAttr = 0x19Au;
        constexpr uint32_t kKeyOn = 0x1A0u;
        constexpr uint32_t kKeyOff = 0x1A4u;
        constexpr uint32_t kTransferAddressHigh = 0x1A8u;
        constexpr uint32_t kTransferAddressLow = 0x1AAu;
        constexpr uint32_t kData = 0x1ACu;
        constexpr uint32_t kAutoDma = 0x1B0u;
        constexpr uint32_t kVoiceStart = 0x1C0u; // SSA, 12 bytes a voice
        constexpr uint32_t kEffectStart = 0x2E0u; // ESA
        constexpr uint32_t kEffectEnd = 0x33Cu;   // EEA (the high half only)
        constexpr uint32_t kEndFlags = 0x340u;
        constexpr uint32_t kStatus = 0x344u;
        constexpr uint32_t kMasterVolume = 0x760u; // MVOLL; +0x28 for core 1
        constexpr uint32_t kSharedStride = 0x28u;
        constexpr uint32_t kSpdifOut = 0x7C0u;
        constexpr uint32_t kSpdifMode = 0x7C6u;
        constexpr uint32_t kSpdifMedia = 0x7C8u;
        constexpr uint32_t kSpdifUnknown = 0x7CAu;

        constexpr uint16_t kAttrTransferMask = 0x30u; // 0x10 data port, 0x20 DMA write, 0x30 DMA read
        constexpr uint16_t kAttrEffectEnable = 0x80u;
        constexpr uint16_t kStatusDmaReady = 0x80u;
        constexpr uint16_t kStatusWriteBusy = 0x400u;

        // libsd's poll limits (0xf01 in its data-port and reset waits; 0x1000000 in the interrupt handler, cut here:
        // a port that never shows the bit must not hold the game for seconds).
        constexpr uint32_t kPollLimit = 3841u;
        constexpr uint32_t kDmaReadyPollLimit = 4096u;

        // libsd 0x3cb0: the register each entry's high byte names. An entry is (register << 8) | (voice << 1) | core,
        // with 0x80 set for the registers that sit 0x28 apart per core (the volumes from 0x760).
        constexpr uint16_t kRegisterTable[] = {
            0x000, 0x002, 0x004, 0x006, 0x008, 0x00a, 0x00c, 0x00e, // 00 VOLL VOLR PITCH ADSR1 ADSR2 ENVX VOLXL VOLXR
            0x198, 0x760, 0x762, 0x764, 0x766, 0x768, 0x76a, 0x76c, // 08 MMIX MVOLL MVOLR EVOLL EVOLR AVOLL AVOLR BVOLL
            0x76e, 0x770, 0x772, 0x180, 0x184, 0x1a0, 0x1a4, 0x340, // 10 BVOLR MVOLXL MVOLXR PMON NON KON KOFF ENDX
            0x188, 0x18c, 0x190, 0x194, 0x2e0, 0x33c, 0x1a8, 0x19c, // 18 VMIXL VMIXEL VMIXR VMIXER ESA EEA TSA IRQA
            0x1c0, 0x1c4, 0x1c8, 0x19a, 0x1a8, 0x1ac, 0x1ae, 0x1b0, // 20 SSA LSAX NAX ATTR TSA DATA DATA2 ADMAS
            0x344,                                                  // 28 STATX
        };

        // libsd 0x466e: the ATTR bit sceSdSetCoreAttr sets, by (entry & 0xe) >> 1. Entry 2 is the effect enable, 4 the
        // IRQ enable, 6 the mute; 0 (the game's SfxInitFirst sends entry 0x800) lands on the zero before the table.
        constexpr uint8_t kCoreAttrShift[8] = {0, 7, 6, 14, 8, 0, 0, 0};

        // libsd 0x3dd8: the reverb work area of each mode, in 8-byte units. Only off and room are carried.
        constexpr uint32_t kEffectModes = 10u;
        constexpr uint32_t kEffectSizeOff = 2u;
        constexpr uint32_t kEffectSizeRoom = 0x4d8u;
        // libsd 0x3e00 + 68: the room preset (mode 1). Its flag word is 0: every register is written. The values are
        // the ones tools/audio_ref/libsd_tables.txt shows on the wire (the address registers hold these times 4).
        constexpr uint16_t kRoomPreset[32] = {
            0x007d, 0x005b,                                                 // FB_SRC_A, FB_SRC_B
            0x6d80, 0x54b8, 0xbed0, 0x0000, 0x0000, 0xba80, 0x5800, 0x5300, // IIR_ALPHA .. FB_X
            0x04d6, 0x0333, 0x03f0, 0x0227, 0x0374, 0x01ef, 0x0336, 0x01b7, // IIR_DEST_A0 .. ACC_SRC_B1
            0x0335, 0x01b6, 0x0334, 0x01b5, 0x0334, 0x01b5, 0x0334, 0x01b5, // IIR_SRC_A0 .. ACC_SRC_D1
            0x01b4, 0x0136, 0x00b8, 0x005c,                                 // IIR_SRC_B1 .. MIX_DEST_B1
            0x8000, 0x8000,                                                 // IN_COEF_L, IN_COEF_R
        };

        // libsd 0x4680: what sceSdInit puts at sound RAM 0x5000 for the voices to idle on: an ADPCM block of 0x07
        // bytes (flags 7: loop to itself), then the 16 bytes that follow it in the module's data: a pointer the loader
        // relocated (the module at 0x41100, where the game's boot always loads it, + 0x3d90) and its version word.
        // The game's first sample transfer overwrites all 32 bytes.
        constexpr uint32_t kIdleBlockAddress = 0x2800u; // halfwords
        constexpr uint32_t kLibsdBase = 0x41100u;
        constexpr uint16_t kIdleBlock[16] = {
            0x0707, 0x0707, 0x0707, 0x0707, 0x0707, 0x0707, 0x0707, 0x0707,
            static_cast<uint16_t>(kLibsdBase + 0x3d90u), static_cast<uint16_t>((kLibsdBase + 0x3d90u) >> 16),
            0x0104, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
        };

        // libsd 0x40b0: the zeros sceSdClearEffectWorkArea sends, 1024 bytes at a time.
        constexpr uint32_t kClearChunk = 1024u;
        const uint8_t kZeros[kClearChunk]{};

        constexpr uint32_t kDmaBlock = 64u;

        uint32_t word(const uint8_t *send, size_t bytes, size_t index)
        {
            uint32_t value = 0u;
            if ((index + 1u) * 4u <= bytes)
                std::memcpy(&value, send + index * 4u, 4u);
            return value;
        }

        uint32_t registerBase(uint16_t entry, uint64_t &unsupported)
        {
            const uint32_t index = entry >> 8;
            if (index < std::size(kRegisterTable))
                return kRegisterTable[index];
            ++unsupported; // past libsd's table: the IRX would take whatever follows it as an address
            return kRegisterEnd;
        }
    }

    void SdrdrvHost::write(uint32_t offset, uint16_t value)
    {
        // libsd also stores outside the SPU2's 0x800 bytes of registers (the reset's 0xB60); nothing answers there.
        if (offset < kRegisterEnd)
            m_spu->write16(offset, value);
    }

    uint16_t SdrdrvHost::read(uint32_t offset)
    {
        return offset < kRegisterEnd ? m_spu->read16(offset) : uint16_t{0};
    }

    // sdrdrv 0x16c: the RPC handler. It switches on function & 0xfff0, calls libsd with arguments from the buffer's
    // words 1 up, stores the result (if the libsd call has one) in a static word and returns that word's address: the
    // reply is the 16 bytes there, of which only the first four are ever written.
    std::array<uint8_t, SdrdrvHost::kReplyBytes> SdrdrvHost::call(uint32_t function, const uint8_t *send, size_t sendBytes)
    {
        const auto arg = [&](size_t index) { return word(send, sendBytes, index); };
        bool result = true;
        switch (function & 0xfff0u)
        {
        case kInit:
            m_result = static_cast<uint32_t>(init(arg(1)));
            break;
        case kSetParam:
            setParam(static_cast<uint16_t>(arg(1)), static_cast<uint16_t>(arg(2)));
            result = false;
            break;
        case kGetParam:
            m_result = getParam(static_cast<uint16_t>(arg(1)));
            break;
        case kSetSwitch:
            setSwitch(static_cast<uint16_t>(arg(1)), arg(2));
            result = false;
            break;
        case kGetSwitch:
            m_result = getSwitch(static_cast<uint16_t>(arg(1)));
            break;
        case kSetAddr:
            setAddr(static_cast<uint16_t>(arg(1)), arg(2));
            result = false;
            break;
        case kGetAddr:
            m_result = getAddr(static_cast<uint16_t>(arg(1)));
            break;
        case kSetCoreAttr:
            setCoreAttr(static_cast<uint16_t>(arg(1)), static_cast<uint16_t>(arg(2)));
            result = false;
            break;
        case kProcBatch:
            m_result = static_cast<uint32_t>(procBatch(arg(1), arg(2), arg(3)));
            break;
        case kVoiceTrans:
            m_result = static_cast<uint32_t>(voiceTrans(static_cast<int16_t>(arg(1)), static_cast<uint16_t>(arg(2)), arg(3),
                                                        nullptr, arg(4), arg(5)));
            break;
        case kVoiceTransStatus:
            m_result = voiceTransStatus(static_cast<int16_t>(arg(1)), static_cast<int16_t>(arg(2)));
            break;
        case kSetEffectAttr:
            // The attribute block is the buffer itself (core, mode, depths, delay, feedback); the core comes from
            // the function number.
            m_result = static_cast<uint32_t>(setEffectAttr(function & 0xfu, send, sendBytes));
            break;
        case kClearEffectWorkArea:
            m_result = static_cast<uint32_t>(clearEffectWorkArea(arg(1), arg(2), arg(3)));
            break;
        default:
            ++m_unsupported;
            result = false;
            break;
        }
#ifdef RC_AUDIO_FAULTS
        if (m_fault == Fault::StaleReply && !result)
            m_result = 0u;
#endif
        (void)result;
        std::array<uint8_t, kReplyBytes> reply{};
        std::memcpy(reply.data(), &m_result, 4u);
        return reply;
    }

    // libsd 0x2fb0 sceSdSetParam, 0x300c sceSdGetParam.
    void SdrdrvHost::setParam(uint16_t entry, uint16_t value)
    {
        const uint32_t stride = (entry & 0x80u) ? kSharedStride : kCoreStride;
        write(registerBase(entry, m_unsupported) + (entry & 1u) * stride + ((entry & 0x3eu) << 3), value);
    }

    uint16_t SdrdrvHost::getParam(uint16_t entry)
    {
        const uint32_t stride = (entry & 0x80u) ? kSharedStride : kCoreStride;
        return read(registerBase(entry, m_unsupported) + (entry & 1u) * stride + ((entry & 0x3eu) << 3));
    }

    // libsd 0x306c sceSdSetSwitch: the low 16 bits, then bits 16-23. 0x30b0 sceSdGetSwitch reads in the same order.
    void SdrdrvHost::setSwitch(uint16_t entry, uint32_t value)
    {
        const uint32_t offset = registerBase(entry, m_unsupported) + (entry & 1u) * kCoreStride;
#ifdef RC_AUDIO_FAULTS
        if (m_fault == Fault::SwitchOrder)
        {
            write(offset + 2u, static_cast<uint16_t>((value >> 16) & 0xffu));
            write(offset, static_cast<uint16_t>(value));
            return;
        }
#endif
        write(offset, static_cast<uint16_t>(value));
        write(offset + 2u, static_cast<uint16_t>((value >> 16) & 0xffu));
    }

    uint32_t SdrdrvHost::getSwitch(uint16_t entry)
    {
        const uint32_t offset = registerBase(entry, m_unsupported) + (entry & 1u) * kCoreStride;
        const uint32_t low = read(offset);
        const uint32_t high = read(offset + 2u);
#ifdef RC_AUDIO_FAULTS
        if (m_fault == Fault::EndxReply)
            return low;
#endif
        return low | (high << 16);
    }

    // libsd 0x30e8 sceSdSetAddr: a byte address as two halfword-address registers, 12 bytes a voice. Entry 0x1d00
    // (EEA) has a high half only. 0x315c sceSdGetAddr is its inverse. Both take the "voice" from entry bits 1-5, so
    // an index past 23 reaches the registers after the voice addresses (the game's NAX misreads in Dolby mode do).
    void SdrdrvHost::setAddr(uint16_t entry, uint32_t value)
    {
        const uint32_t offset = registerBase(entry, m_unsupported) + (entry & 1u) * kCoreStride + (entry & 0x3eu) * 6u;
        write(offset, static_cast<uint16_t>(value >> 17));
        if ((entry & 0xff00u) != 0x1d00u)
        {
#ifdef RC_AUDIO_FAULTS
            if (m_fault == Fault::AddrMask)
            {
                write(offset + 2u, static_cast<uint16_t>(value >> 1));
                return;
            }
#endif
            write(offset + 2u, static_cast<uint16_t>((value >> 1) & 0xfff8u));
        }
    }

    uint32_t SdrdrvHost::getAddr(uint16_t entry)
    {
        const uint32_t offset = registerBase(entry, m_unsupported) + (entry & 1u) * kCoreStride + (entry & 0x3eu) * 6u;
        uint32_t value = static_cast<uint32_t>(read(offset)) << 17;
        if ((entry & 0xff00u) != 0x1d00u)
            value += static_cast<uint32_t>(read(offset + 2u)) << 1;
        return value;
    }

    // libsd 0x3578 sceSdSetCoreAttr: reads the core's ATTR, then by entry & ~1: 10 the S/PDIF mode (0x3410), 8 the
    // noise clock (ATTR bits 8-13), anything else one ATTR bit from the table (0x3524).
    void SdrdrvHost::setCoreAttr(uint16_t entry, uint16_t value)
    {
        const uint16_t attrEntry = static_cast<uint16_t>(0x2300u | (entry & 1u));
        const uint16_t attr = getParam(attrEntry);
        const uint32_t what = entry & 0xfffeu;
        if (what == 10u)
            setSpdifMode(value);
        else if (what == 8u)
            setParam(attrEntry, static_cast<uint16_t>((attr & 0xc0ffu) | ((value & 0x3fu) << 8)));
        else
        {
            const uint32_t shift = kCoreAttrShift[(entry & 0xeu) >> 1];
            setParam(attrEntry, static_cast<uint16_t>((attr & ~(1u << shift)) | ((value & 1u) << shift)));
        }
    }

    // libsd 0x3410.
    void SdrdrvHost::setSpdifMode(uint16_t value)
    {
        uint16_t out = read(kSpdifOut);
        uint16_t mode = read(kSpdifMode);
        switch (value & 0xfu)
        {
        case 0u:
            mode &= 0xfffdu;
            out = static_cast<uint16_t>((out & 0xfef7u) | 0x20u);
            break;
        case 1u:
            mode |= 2u;
            out = static_cast<uint16_t>((out & 0xffd7u) | 0x100u);
            break;
        case 2u:
            out &= 0xfed7u;
            break;
        default:
            return;
        }
        mode = (value & 0xf0u) == 0x80u ? static_cast<uint16_t>(mode | 0x8000u) : static_cast<uint16_t>(mode & 0x7fffu);
        switch (value & 0xf00u)
        {
        case 0x800u:
            write(kSpdifMedia, 0x200u);
            mode |= 0x1800u;
            break;
        case 0x400u:
            write(kSpdifMedia, 0u);
            mode &= 0xe7ffu;
            break;
        default:
            write(kSpdifMedia, 0x200u);
            mode = static_cast<uint16_t>((mode & 0xe7ffu) | 0x800u);
            break;
        }
        write(kSpdifOut, out);
        write(kSpdifMode, mode);
        m_spdifMode = value;
    }

    // libsd 0x2a38 sceSdProcBatch: count records of 8 bytes (function, entry, value) at an IOP address; each result
    // goes to returns[i] if returns is not 0. An unknown function ends the batch with -(index + 1).
    int32_t SdrdrvHost::procBatch(uint32_t batch, uint32_t returns, uint32_t count)
    {
        if (count == 0u)
            return 0;
        m_scratch.assign(static_cast<size_t>(count) * 8u, 0u);
        if (!m_ram->read(batch, m_scratch.data(), m_scratch.size()))
        {
            ++m_unsupported;
            return static_cast<int32_t>(count);
        }
        const std::vector<uint8_t> records = m_scratch; // a nested call may reuse the scratch
        uint32_t done = 0u;
#ifdef RC_AUDIO_FAULTS
        if (m_fault == Fault::DropBatchEntry && count > 1u)
            --count, done = 1u;
#endif
        for (uint32_t index = 0u; index < count; ++index)
        {
            uint16_t function, entry;
            uint32_t value;
            std::memcpy(&function, records.data() + index * 8u, 2u);
            std::memcpy(&entry, records.data() + index * 8u + 2u, 2u);
            std::memcpy(&value, records.data() + index * 8u + 4u, 4u);
            uint32_t result = 0u;
            switch (function)
            {
            case 0x01u:
                setParam(entry, static_cast<uint16_t>(value));
                break;
            case 0x02u:
                setSwitch(entry, value);
                break;
            case 0x03u:
                setAddr(entry, value);
                break;
            case 0x04u:
                setCoreAttr(entry, static_cast<uint16_t>(value));
                break;
            case 0x05u: // a word written into IOP RAM
            {
                const uint32_t data = entry;
                if (!m_ram->write(value, &data, 4u))
                    ++m_unsupported;
                break;
            }
            case 0x06u: // a word, 0x07 the results so far, sent to the EE by SIF DMA
            case 0x07u:
            case 0x14u: // sceSdGetCoreAttr
                ++m_unsupported;
                break;
            case 0x11u:
                result = getParam(entry);
                break;
            case 0x12u:
                result = getSwitch(entry);
                break;
            case 0x13u:
                result = getAddr(entry);
                break;
            default:
                return -1 - static_cast<int32_t>(index);
            }
            if (returns != 0u && !m_ram->write(returns + index * 4u, &result, 4u))
                ++m_unsupported;
        }
        return static_cast<int32_t>(count + done);
    }

    // libsd 0x14e0 sceSdVoiceTrans. Mode bits 0-1: 0 write, 1 read; bit 3: through the data port instead of DMA.
    // hostData replaces the IOP address for libsd's own zeros.
    int32_t SdrdrvHost::voiceTrans(int16_t channel, uint16_t mode, uint32_t iopAddress, const uint8_t *hostData,
                                   uint32_t spuAddress, uint32_t size)
    {
        const uint32_t core = static_cast<uint32_t>(channel) & 1u;
        setAddr(static_cast<uint16_t>(0x1e00u | core), spuAddress);
        m_transferAddress[core] = static_cast<uint32_t>(static_cast<int32_t>(spuAddress) >> 1);
        m_pio[core] = (mode & 8u) != 0u;
        int32_t result = -1;
        if ((mode & 3u) == 0u)
        {
            if (!m_pio[core])
            {
                // libsd 0x2150 -> 0x1f4c: the transfer address again (low half first, unmasked), ATTR to "DMA
                // write", then the IOP's DMA channel: whole 64-byte blocks, so up to 63 bytes past size go too.
                const uint32_t base = core * kCoreStride;
                write(base + kTransferAddressLow, static_cast<uint16_t>(m_transferAddress[core]));
                write(base + kTransferAddressHigh, static_cast<uint16_t>(m_transferAddress[core] >> 16));
                write(base + kAttr, static_cast<uint16_t>((read(base + kAttr) & ~kAttrTransferMask) | 0x20u));
                const size_t bytes = (static_cast<size_t>(size >> 6) + ((size & 0x3fu) ? 1u : 0u)) * kDmaBlock;
                if (hostData)
                    m_spu->dmaWrite(core, hostData, bytes);
                else
                {
                    m_scratch.assign(bytes, 0u);
                    if (!m_ram->read(iopAddress, m_scratch.data(), bytes))
                        ++m_unsupported;
                    m_spu->dmaWrite(core, m_scratch.data(), bytes);
                }
                m_dmaPending[core] = true;
            }
            else
            {
                const size_t bytes = (static_cast<size_t>(size) + 1u) & ~size_t{1};
                m_scratch.assign(bytes, 0u);
                if (!m_ram->read(iopAddress, m_scratch.data(), bytes))
                    ++m_unsupported;
                transferPio(m_scratch.data(), size, core);
            }
            result = static_cast<int32_t>(size);
        }
        else if ((mode & 3u) == 1u)
        {
            ++m_unsupported; // a read from sound RAM into IOP RAM
            result = static_cast<int32_t>(size);
        }
        m_transferDone[core] = 0u;
        return result;
    }

    // libsd 0x1aa0: up to 64 bytes through the data port, ATTR to "data port write", wait for the SPU2, repeat.
    void SdrdrvHost::transferPio(const uint8_t *data, uint32_t size, uint32_t core)
    {
        const uint32_t base = core * kCoreStride;
        write(base + kTransferAddressLow, static_cast<uint16_t>(m_transferAddress[core]));
        write(base + kTransferAddressHigh, static_cast<uint16_t>(m_transferAddress[core] >> 16));
        while (size != 0u)
        {
            const uint32_t run = size < 65u ? size : 64u;
            for (uint32_t done = 0u; done < run; done += 2u, data += 2u)
                write(base + kData, static_cast<uint16_t>(data[0] | (data[1] << 8)));
            write(base + kAttr, static_cast<uint16_t>((read(base + kAttr) & ~kAttrTransferMask) | 0x10u));
            for (uint32_t polls = 0u; (read(base + kStatus) & kStatusWriteBusy) != 0u;)
                if (++polls >= kPollLimit)
                {
                    ++m_timeouts;
                    break;
                }
            size -= run;
        }
        write(base + kAttr, static_cast<uint16_t>(read(base + kAttr) & ~kAttrTransferMask));
    }

    // libsd 0x1c30, the DMA channels' interrupt handler, for a voice transfer: wait for the SPU2's "DMA ready",
    // clear ATTR's transfer bits, wait until they read clear, then (no callback is set through sdrdrv) raise the
    // flag sceSdVoiceTransStatus looks at.
    void SdrdrvHost::transferInterrupt(uint32_t core)
    {
        core &= 1u;
        const uint32_t base = core * kCoreStride;
        for (uint32_t polls = 0u; (read(base + kStatus) & kStatusDmaReady) == 0u;)
            if (++polls >= kDmaReadyPollLimit)
            {
                ++m_timeouts;
                break;
            }
        write(base + kAttr, static_cast<uint16_t>(read(base + kAttr) & ~kAttrTransferMask));
        for (uint32_t polls = 0u; (read(base + kAttr) & kAttrTransferMask) != 0u;)
            if (++polls >= kPollLimit)
                break;
        m_transferFlag[core] = true;
        m_dmaPending[core] = false;
    }

    // libsd 0x1610 sceSdVoiceTransStatus: 1 once the core's transfer is done; with wait = 1 it spins until the
    // interrupt has set the flag.
    uint32_t SdrdrvHost::voiceTransStatus(int16_t channel, int16_t wait)
    {
        const uint32_t core = static_cast<uint32_t>(channel) & 1u;
        if (channel != static_cast<int16_t>(core))
            ++m_unsupported; // libsd indexes its tables with the channel as it is
        if (m_pio[core] || m_transferDone[core] == 1u)
            return 1u;
        // The interrupt is the host's to deliver by now ("Timing" in the header).
        if (!m_transferFlag[core] && m_dmaPending[core])
            transferInterrupt(core);
        if (wait == 1)
        {
            if (!m_transferFlag[core])
                ++m_unsupported; // the IRX would wait for ever: nothing was started
            m_transferDone[core] = 1u;
            m_transferFlag[core] = false;
            return 1u;
        }
        if (m_transferFlag[core])
        {
            m_transferDone[core] = 1u;
            m_transferFlag[core] = false;
        }
        return m_transferDone[core];
    }

    // libsd 0xd74: the last byte of the core's effect area, from EEA; also makes the core the current one.
    uint32_t SdrdrvHost::effectEnd(uint32_t core)
    {
        const uint32_t high = read(core * kCoreStride + kEffectEnd);
        m_core = core;
        return (high << 17) | 0x1ffffu;
    }

    // libsd 0x28a4 (mode 1): ESA of the current core from a byte address.
    void SdrdrvHost::setEffectStart(uint32_t address)
    {
        const uint32_t offset = m_core * kCoreStride + kEffectStart;
        write(offset, static_cast<uint16_t>(address >> 17));
        write(offset + 2u, static_cast<uint16_t>(address >> 1));
    }

    // libsd 0x0: a preset's registers on the current core, each if its flag bit is set or the flag word is 0. Bits
    // 0-1 and 10-29 are addresses (0x2870: the value times 4 as a high and a low half), the rest plain values.
    void SdrdrvHost::writePreset(const uint16_t *preset, uint32_t flags)
    {
        const auto wanted = [flags](uint32_t bit) { return flags == 0u || (flags & (1u << bit)) != 0u; };
        const auto address = [this](uint32_t offset, uint16_t value) {
            const uint32_t scaled = static_cast<uint32_t>(value) << 2;
            write(m_core * kCoreStride + offset, static_cast<uint16_t>(scaled >> 16));
            write(m_core * kCoreStride + offset + 2u, static_cast<uint16_t>(scaled));
        };
        for (uint32_t bit = 0u; bit < 2u; ++bit)
            if (wanted(bit))
                address(0x2e4u + bit * 4u, preset[bit]);
        for (uint32_t bit = 2u; bit < 10u; ++bit)
            if (wanted(bit))
                write(0x774u + (bit - 2u) * 2u + m_core * kSharedStride, preset[bit]);
        for (uint32_t bit = 10u; bit < 30u; ++bit)
            if (wanted(bit))
                address(0x2ecu + (bit - 10u) * 4u, preset[bit]);
        for (uint32_t bit = 30u; bit < 32u; ++bit)
            if (wanted(bit))
                write(0x784u + (bit - 30u) * 2u + m_core * kSharedStride, preset[bit]);
    }

    // libsd 0x810 sceSdSetEffectAttr. The attribute block: +4 mode (0x100: also clear the work area), +8 and +10 the
    // depths (EVOLL, EVOLR), +12 delay and +16 feedback (used by the echo and delay modes only).
    int32_t SdrdrvHost::setEffectAttr(uint32_t core, const uint8_t *attr, size_t attrBytes)
    {
        core &= 1u;
        uint32_t mode = word(attr, attrBytes, 1u);
        const uint32_t depths = word(attr, attrBytes, 2u);
        m_core = core;
        bool clear = false;
        uint32_t oldMode = 0u;
        if (mode & 0x100u)
        {
            mode &= ~0x100u;
            clear = true;
            oldMode = m_effects[core].mode;
        }
        if (mode >= kEffectModes)
            return -1;
        if (mode != 1u)
        {
            ++m_unsupported; // only the room preset is carried
            return 0;
        }
        m_effects[core].mode = mode;
        m_effectStart[core] = effectEnd(core) - (kEffectSizeRoom * 8u - 2u);
        m_effects[core].delay = 0u;
        m_effects[core].feedback = 0u;
        // The effect is switched off while its registers change.
        const uint32_t attrOffset = m_core * kCoreStride + kAttr;
        const bool enabled = (read(attrOffset) & kAttrEffectEnable) != 0u;
        if (enabled)
            write(attrOffset, static_cast<uint16_t>(read(attrOffset) & ~kAttrEffectEnable));
        if (enabled && clear)
            clearEffectWorkArea(core, 0u, oldMode);
        m_effects[core].depthLeft = static_cast<uint16_t>(depths);
        m_effects[core].depthRight = static_cast<uint16_t>(depths >> 16);
        write(0x764u + m_core * kSharedStride, m_effects[core].depthLeft);
        write(0x766u + m_core * kSharedStride, m_effects[core].depthRight);
        writePreset(kRoomPreset, 0u);
        setEffectStart(m_effectStart[core]);
        if (clear)
            clearEffectWorkArea(core, 0u, mode);
        if (enabled)
        {
            const uint32_t offset = m_core * kCoreStride + kAttr;
            write(offset, static_cast<uint16_t>(read(offset) | kAttrEffectEnable));
        }
        return 0;
    }

    // libsd 0x510 sceSdClearEffectWorkArea: zeros over the core's work area (which ends at EEA) by DMA on the given
    // channel, 1024 bytes at a time with a wait after each; a size that is not a multiple of 64 gets a 64-byte piece
    // over its start first.
    int32_t SdrdrvHost::clearEffectWorkArea(uint32_t core, uint32_t channel, uint32_t mode)
    {
        if (mode >= kEffectModes)
            return -1;
        if (mode == 0u)
            return 0;
        if (mode != 1u || core > 1u || channel > 1u)
        {
            ++m_unsupported;
            return 0;
        }
        uint32_t size = kEffectSizeRoom * 8u;
        uint32_t start = (effectEnd(core) - (size - 2u)) >> 1; // in halfwords
        uint32_t alignedStart = 0u;
        if (size & 0x3fu)
        {
            size &= ~0x3fu;
            alignedStart = (effectEnd(core) - (size - 2u)) >> 1;
        }
        const bool pio = m_pio[channel];
        m_pio[channel] = false;
        if (alignedStart != 0u)
        {
            voiceTrans(static_cast<int16_t>(channel), 0u, 0u, kZeros, start << 1, 64u);
            voiceTransStatus(static_cast<int16_t>(channel), 1);
            start = alignedStart;
        }
        for (bool more = true; more;)
        {
            uint32_t chunk = kClearChunk;
            if (size <= kClearChunk)
            {
                chunk = size;
                more = false;
            }
            voiceTrans(static_cast<int16_t>(channel), 0u, 0u, kZeros, start << 1, chunk);
            voiceTransStatus(static_cast<int16_t>(channel), 1);
            size -= kClearChunk;
            start += kClearChunk / 2u;
        }
        if (pio)
            m_pio[channel] = true;
        return 0;
    }

    // libsd 0x1428 sceSdInit: the S/PDIF set-up (0xe24), the reset and libsd's own state (0x11a0), the voices
    // (0x3780), the mix (0xe8c). The low four bits of the flag: 0 a cold start, anything else keeps the sound RAM
    // and the effect set-up.
    int32_t SdrdrvHost::init(uint32_t flag)
    {
        const bool cold = (flag & 0xfu) == 0u;
        write(kSpdifMode, 0x900u);
        write(kSpdifMedia, 0x200u);
        write(kSpdifUnknown, 8u);
        if (cold)
            coldReset();
        m_transferDone = {1u, 1u};
        m_transferFlag = {};
        m_dmaPending = {};
        m_effects = {};
        if (cold)
            for (uint32_t core = 0u; core < 2u; ++core)
            {
                m_effectStart[core] = effectEnd(core) - (kEffectSizeOff * 8u - 2u);
                setEffectStart(m_effectStart[core]);
            }
        m_pio = {};
        initVoices();
        initMix(flag & 0xfu);
        return 0;
    }

    // libsd 0x1890: the SPU2's reset. The master volumes are zeroed for the core libsd last worked on (and two
    // addresses 0x400 on, outside the registers); PMON and NON are zeroed for core 1 twice and never for core 0.
    void SdrdrvHost::coldReset()
    {
        write(kSpdifOut, 0u);
        write(kSpdifOut, 0x8000u);
        const uint32_t last = m_core;
        m_core = 0u;
        write(kMasterVolume + last * kSharedStride, 0u);
        write(kMasterVolume + 2u + last * kSharedStride, 0u);
        write(kMasterVolume + 0x400u + last * kSharedStride, 0u);
        write(kMasterVolume + 0x402u + last * kSharedStride, 0u);
        while (m_core < 2u)
        {
            const uint32_t core = m_core;
            const uint32_t base = core * kCoreStride;
            m_pio[core] = false;
            m_transferAddress[core] = 0u;
            write(base + kAutoDma, 0u);
            write(base + kAttr, 0u);
            write(base + kAttr, 0x8000u);
            write(kMasterVolume + core * kSharedStride, 0u);
            write(kMasterVolume + 2u + core * kSharedStride, 0u);
            for (uint32_t polls = 0u; (read(base + kStatus) & 0x7ffu) != 0u;)
                if (++polls >= kPollLimit)
                {
                    ++m_timeouts;
                    break;
                }
            m_core = core + 1u;
            write(base + kKeyOff, 0xffffu);
            write(base + kKeyOff + 2u, 0xffffu);
        }
        for (uint32_t pass = 0u; pass < 2u; ++pass)
            for (uint32_t offset = 0x580u; offset < 0x588u; offset += 2u)
                write(offset, 0u);
        m_core = 0u;
    }

    // libsd 0x3780: the idle block into sound RAM by core 0's data port, then every voice's registers: each value is
    // written to core 1, read back and written to core 0.
    void SdrdrvHost::initVoices()
    {
        write(kTransferAddressHigh, 0u);
        write(kTransferAddressLow, static_cast<uint16_t>(kIdleBlockAddress));
        for (const uint16_t value : kIdleBlock)
            write(kData, value);
        write(kAttr, static_cast<uint16_t>((read(kAttr) & ~kAttrTransferMask) | 0x10u));
        for (uint32_t polls = 0u; (read(kStatus) & kStatusWriteBusy) != 0u;)
            if (++polls >= kDmaReadyPollLimit) // libsd has no limit here
            {
                ++m_timeouts;
                break;
            }
        write(kAttr, static_cast<uint16_t>(read(kAttr) & ~kAttrTransferMask));
        const auto both = [this](uint32_t offset, uint16_t value) {
            write(kCoreStride + offset, value);
            write(offset, read(kCoreStride + offset));
        };
        for (uint32_t voice = 0u; voice < 24u; ++voice)
        {
            both(voice * 0x10u, 0u);           // VOLL
            both(voice * 0x10u + 2u, 0u);      // VOLR
            both(voice * 0x10u + 4u, 0x3fffu); // PITCH
            both(voice * 0x10u + 6u, 0u);      // ADSR1
            both(voice * 0x10u + 8u, 0u);      // ADSR2
            both(kVoiceStart + voice * 12u, 0u);
            both(kVoiceStart + voice * 12u + 2u, static_cast<uint16_t>(kIdleBlockAddress));
        }
        both(kKeyOn, 0xffffu);
        both(kKeyOn + 2u, 0xffu);
        both(kKeyOff, 0xffffu);
        both(kKeyOff + 2u, 0xffu);
        write(kEndFlags + 2u, 0u);
        write(kEndFlags, read(kEndFlags + 2u));
    }

    // libsd 0xe8c: output and mix. A cold start also zeroes the master and effect volumes and sets the effect areas'
    // ends (EEA 0xE and 0xF: 0x1DFFFF and 0x1FFFFF); core 1 takes core 0's output at full volume (AVOL).
    void SdrdrvHost::initMix(uint32_t flag)
    {
        write(kSpdifOut, 0xc032u);
        write(kAttr, flag == 0u ? 0xc000u : 0xc080u);
        write(kCoreStride + kAttr, flag == 0u ? 0xc001u : 0xc081u);
        for (uint32_t core = 0u; core < 2u; ++core)
            for (const uint32_t offset : {0x188u, 0x190u, 0x18cu, 0x194u}) // VMIXL, VMIXR, VMIXEL, VMIXER
            {
                write(core * kCoreStride + offset, 0xffffu);
                write(core * kCoreStride + offset + 2u, 0xffu);
            }
        write(kMmix, 0xff0u);
        write(kCoreStride + kMmix, 0xffcu);
        if (flag == 0u)
        {
            for (const uint32_t offset : {0x760u, 0x762u, 0x788u, 0x78au, 0x764u, 0x766u, 0x78cu, 0x78eu})
                write(offset, 0u);
            write(kEffectEnd, 14u);
            write(kCoreStride + kEffectEnd, 15u);
        }
        write(0x768u, 0u);
        write(0x76au, 0u);
        write(0x790u, 0x7fffu);
        write(0x792u, 0x7fffu);
        for (const uint32_t offset : {0x76cu, 0x76eu, 0x794u, 0x796u})
            write(offset, 0u);
    }
}
