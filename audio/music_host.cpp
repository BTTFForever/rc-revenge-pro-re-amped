#include "music_host.h"

#include <cstdio>
#include <cstring>

// Routine names and addresses are MUSICIRX.IRX's (module offsets; the module's .mdebug names them). The libsd calls
// are LIBSD.IRX's, as SdrdrvHost has them (sdrdrv_host.cpp names their addresses); this file keeps its own copy of
// the few it needs, with its own transfer state, as the music module's calls are the module's own.

#ifdef RC_AUDIO_FAULTS
#define RC_FAULT(name) (m_fault == Fault::name)
#else
#define RC_FAULT(name) false
#endif

namespace rc::audio
{
    namespace
    {
        // The module's data, by module offset (.data from 0x2d50, .bss from 0x52fd0).
        constexpr uint32_t kCdStreamVar = 0x2d54u;  // cdstreamVarG
        constexpr uint32_t kCdStreamBuf = 0x2d90u;  // cdstream_buf: 120 sectors
        constexpr uint32_t kModeG = 0x3ed90u;       // the sceCdRead mode bytes
        constexpr uint32_t kThreadIdG = 0x3edd0u;
        constexpr uint32_t kSemaG = 0x3edd4u;
        constexpr uint32_t kRetG = 0x3eddcu;        // the reply: retG, ct, testt, then musicirxVarG's first 13 words
        constexpr uint32_t kMusicirxVar = 0x3ede8u; // musicirxVarG
        constexpr uint32_t kMainBuf = 0x3ef90u;     // int32[18432]: the chunk buffer the rings are filled from
        constexpr uint32_t kMainBufBytes = 18432u * 4u;
        constexpr uint32_t kBufG = 0x50f90u;        // int32[2048]: the header sector

        constexpr uint32_t kSector = 2048u;
        constexpr int32_t kStreamSectors = 120;
        constexpr int32_t kCdStatusReady = 0x0a; // the emulated drive's sceCdStatus: never 18 (seeking) or 6 (reading)
        constexpr int32_t kSemaId = 1;           // the kernel's semaphore id: only tested against 0
        constexpr int32_t kRingStart = 0x1e1000;

        // musicirxClass, by byte offset.
        enum : uint32_t
        {
            kStatus = 0u, kDbStatus = 4u, kDbStatusRight = 8u, kFileDef = 12u, kXa2Buffer = 20u, kCurXa2Buffer = 84u,
            kFileSize = 148u, kFileStatus = 212u, kStartBufferAddr = 276u, kCurFilePos = 280u, kNoSources = 284u,
            kNoSourcesActive = 288u, kNoChannels = 292u, kInputFile = 296u, kInputBuffer = 300u, kInputSector = 304u,
            kCurrentSector = 308u, kLastSector = 312u, kSectorSize = 316u, kFile = 320u, kChannel = 324u,
            kHeaderSize = 328u, kHeaderSkip = 332u, kStreamInit = 336u, kStorePos = 340u, kPauseCd = 344u,
            kRatio = 348u, kPriority = 352u, kVol = 356u, kVoldelay = 360u, kSectorsToRead = 364u,
            kSeekFinishRetries = 368u, kLoopPosition = 372u, kBufferSize = 376u, kBufferHalf = 380u,
            kBufferLeft = 384u, kBufferRight = 388u,
        };
        // cdstreamClass.
        enum : uint32_t
        {
            kCsStatus = 0u, kReadyToBegin = 4u, kReadFromSector = 8u, kCsLastSector = 12u, kFirstSector = 16u,
            kOutputFrom = 20u, kInputTo = 24u, kInputSize = 28u, kHowFarBehind = 32u, kLoopPoint = 36u,
            kLoopPointCtr = 40u, kLoopPointLocation = 44u, kSectorFudge = 48u,
        };

        // SPU2 registers (from 0x1F900000), as sdrdrv_host.cpp has them.
        constexpr uint32_t kCoreStride = 0x400u;
        constexpr uint32_t kSharedStride = 0x28u;
        constexpr uint32_t kRegisterEnd = 0x800u;
        constexpr uint32_t kAttr = 0x19Au;
        constexpr uint32_t kTransferAddressHigh = 0x1A8u;
        constexpr uint32_t kTransferAddressLow = 0x1AAu;
        constexpr uint32_t kData = 0x1ACu;
        constexpr uint32_t kStatusX = 0x344u;
        constexpr uint16_t kAttrTransferMask = 0x30u;
        constexpr uint16_t kStatusDmaReady = 0x80u;
        constexpr uint16_t kStatusWriteBusy = 0x400u;
        constexpr uint32_t kPollLimit = 3841u;
        constexpr uint32_t kDmaReadyPollLimit = 4096u;
        constexpr uint32_t kDmaBlock = 64u;
        constexpr uint32_t kAddressMask = 0xFFFFFu;

        constexpr uint16_t kRegisterTable[] = {
            0x000, 0x002, 0x004, 0x006, 0x008, 0x00a, 0x00c, 0x00e, 0x198, 0x760, 0x762, 0x764, 0x766, 0x768, 0x76a, 0x76c,
            0x76e, 0x770, 0x772, 0x180, 0x184, 0x1a0, 0x1a4, 0x340, 0x188, 0x18c, 0x190, 0x194, 0x2e0, 0x33c, 0x1a8, 0x19c,
            0x1c0, 0x1c4, 0x1c8, 0x19a, 0x1a8, 0x1ac, 0x1ae, 0x1b0, 0x344,
        };
        constexpr uint8_t kCoreAttrShift[8] = {0, 7, 6, 14, 8, 0, 0, 0};

        constexpr int32_t wrapMul(int32_t a, int32_t b)
        {
            return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
        }
        constexpr int32_t wrapShl(int32_t a, uint32_t s) { return static_cast<int32_t>(static_cast<uint32_t>(a) << s); }
        constexpr int32_t wrapAdd(int32_t a, int32_t b)
        {
            return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
        }
    }

    MusicHost::MusicHost(Spu2Port &spu, MusicDisc &disc)
        : m_spu(&spu), m_disc(&disc), m_image(kImageEnd / 4u, 0u)
    {
    }

    int32_t MusicHost::status() const noexcept
    {
        return static_cast<int32_t>(m_image[(kMusicirxVar + kStatus) >> 2]);
    }

    uint8_t *MusicHost::at(uint32_t address, size_t count)
    {
        const uint32_t offset = address - kModuleBase;
        if (address < kModuleBase || offset > kImageEnd || count > kImageEnd - offset)
        {
            ++m_unsupported; // the IRX would read or write IOP RAM outside its own data
            return nullptr;
        }
        return bytes() + offset;
    }

    int32_t &MusicHost::mv(uint32_t field)
    {
        static int32_t sink;
        if (kMusicirxVar + field + 4u > kImageEnd)
        {
            ++m_unsupported;
            sink = 0;
            return sink;
        }
        return word(kMusicirxVar + field);
    }

    int32_t &MusicHost::cs(uint32_t field) { return word(kCdStreamVar + field); }

    // IRXTrace (0x820): four stores to the caller's argument area, no output; here the line it was asked for.
    void MusicHost::log(const char *format, int32_t a1, int32_t a2, int32_t a3)
    {
        if (!m_log)
            return;
        char line[256];
        std::snprintf(line, sizeof(line), format, a1, a2, a3);
        m_log(line);
    }

    void MusicHost::patch(uint32_t address, uint8_t value)
    {
        if (uint8_t *p = at(address, 1u))
            *p = value;
    }

    // sceCdRead + sceCdSync: the emulated drive reads in the call; 1 when the sectors are there, 0 (and the
    // destination as it was) when not.
    bool MusicHost::cdRead(int32_t lsn, int32_t count, uint32_t address)
    {
        if (count <= 0)
            return true;
        uint8_t *destination = at(address, static_cast<size_t>(count) * kSector);
        if (!destination || lsn < 0)
        {
            ++m_discFailures;
            return false;
        }
        m_scratch.resize(static_cast<size_t>(count) * kSector);
        if (!m_disc->readSectors(static_cast<uint32_t>(lsn), static_cast<uint32_t>(count), m_scratch.data()))
        {
            ++m_discFailures;
            return false;
        }
        std::memcpy(destination, m_scratch.data(), m_scratch.size());
        m_sectorsRead += static_cast<uint64_t>(count);
        return true;
    }

    // ---- libsd

    void MusicHost::write(uint32_t offset, uint16_t value)
    {
        if (offset < kRegisterEnd)
            m_spu->write16(offset, value);
    }

    uint16_t MusicHost::read(uint32_t offset) { return offset < kRegisterEnd ? m_spu->read16(offset) : uint16_t{0}; }

    void MusicHost::setParam(uint16_t entry, uint16_t value)
    {
        const uint32_t index = entry >> 8;
        const uint32_t base = index < std::size(kRegisterTable) ? kRegisterTable[index] : kRegisterEnd;
        const uint32_t stride = (entry & 0x80u) ? kSharedStride : kCoreStride;
        write(base + (entry & 1u) * stride + ((entry & 0x3eu) << 3), value);
    }

    void MusicHost::setSwitch(uint16_t entry, uint32_t value)
    {
        const uint32_t index = entry >> 8;
        const uint32_t offset = (index < std::size(kRegisterTable) ? kRegisterTable[index] : kRegisterEnd) + (entry & 1u) * kCoreStride;
        write(offset, static_cast<uint16_t>(value));
        write(offset + 2u, static_cast<uint16_t>((value >> 16) & 0xffu));
        // A key-on moves the voice to its start: its next position is not a step from the last one.
        if (index == 0x15u && (value & (1u << 23)) != 0u)
            m_lastValid[entry & 1u] = false;
    }

    void MusicHost::setAddr(uint16_t entry, uint32_t value)
    {
        const uint32_t index = entry >> 8;
        const uint32_t offset = (index < std::size(kRegisterTable) ? kRegisterTable[index] : kRegisterEnd) +
                                (entry & 1u) * kCoreStride + (entry & 0x3eu) * 6u;
        const uint16_t high = static_cast<uint16_t>(value >> 17);
        const uint16_t low = static_cast<uint16_t>((value >> 1) & 0xfff8u);
        write(offset, high);
        if ((entry & 0xff00u) != 0x1d00u)
            write(offset + 2u, low);
        if (index == 0x1fu) // IRQA: kept for the position test
            m_irqAddress[entry & 1u] = ((static_cast<uint32_t>(high) << 16) | low) & kAddressMask;
    }

    void MusicHost::setCoreAttr(uint16_t entry, uint16_t value)
    {
        const uint32_t core = entry & 1u;
        const uint32_t attrOffset = kAttr + core * kCoreStride;
        const uint16_t attr = read(attrOffset);
        const uint32_t what = entry & 0xfffeu;
        if (what == 10u || what == 8u)
        {
            ++m_unsupported; // the S/PDIF mode and noise clock: not called by this module
            return;
        }
        const uint32_t shift = kCoreAttrShift[(entry & 0xeu) >> 1];
        write(attrOffset, static_cast<uint16_t>((attr & ~(1u << shift)) | ((value & 1u) << shift)));
        if (what == 4u) // the IRQ enable: writing 0 also clears the core's IRQ latch
        {
            m_irqEnabled[core] = (value & 1u) != 0u;
            if (!m_irqEnabled[core])
                m_irqLatched[core] = false;
        }
    }

    // libsd 0x14e0 sceSdVoiceTrans, a write: by DMA (mode 0) or the data port (mode 8).
    void MusicHost::voiceTrans(int16_t channel, uint16_t mode, uint32_t iopAddress, uint32_t spuAddress, uint32_t size)
    {
        const uint32_t core = static_cast<uint32_t>(channel) & 1u;
        setAddr(static_cast<uint16_t>(0x1e00u | core), spuAddress);
        m_transferAddress[core] = static_cast<uint32_t>(static_cast<int32_t>(spuAddress) >> 1);
        m_pio[core] = (mode & 8u) != 0u;
        if ((mode & 3u) != 0u)
        {
            ++m_unsupported;
            return;
        }
        if (!m_pio[core])
        {
            const uint32_t base = core * kCoreStride;
            write(base + kTransferAddressLow, static_cast<uint16_t>(m_transferAddress[core]));
            write(base + kTransferAddressHigh, static_cast<uint16_t>(m_transferAddress[core] >> 16));
            write(base + kAttr, static_cast<uint16_t>((read(base + kAttr) & ~kAttrTransferMask) | 0x20u));
            const size_t count = (static_cast<size_t>(size >> 6) + ((size & 0x3fu) ? 1u : 0u)) * kDmaBlock;
            m_scratch.assign(count, 0u);
            if (const uint8_t *source = at(iopAddress, count))
                std::memcpy(m_scratch.data(), source, count);
            m_spu->dmaWrite(core, m_scratch.data(), count);
            m_dmaPending[core] = true;
        }
        else
        {
            const size_t count = (static_cast<size_t>(size) + 1u) & ~size_t{1};
            m_scratch.assign(count, 0u);
            if (const uint8_t *source = at(iopAddress, count))
                std::memcpy(m_scratch.data(), source, count);
            transferPio(m_scratch.data(), size, core);
        }
        m_transferDone[core] = 0u;
    }

    void MusicHost::transferPio(const uint8_t *data, uint32_t size, uint32_t core)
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
            for (uint32_t polls = 0u; (read(base + kStatusX) & kStatusWriteBusy) != 0u;)
                if (++polls >= kPollLimit)
                {
                    ++m_timeouts;
                    break;
                }
            size -= run;
        }
        write(base + kAttr, static_cast<uint16_t>(read(base + kAttr) & ~kAttrTransferMask));
    }

    // libsd 0x1c30: the end of a DMA.
    void MusicHost::transferInterrupt(uint32_t core)
    {
        const uint32_t base = core * kCoreStride;
        for (uint32_t polls = 0u; (read(base + kStatusX) & kStatusDmaReady) == 0u;)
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

    // libsd 0x1610 sceSdVoiceTransStatus; the module always waits (wait = 1), so the DMA's end is taken here.
    void MusicHost::voiceTransStatus(int16_t channel, int16_t wait)
    {
        const uint32_t core = static_cast<uint32_t>(channel) & 1u;
        if (m_pio[core] || m_transferDone[core] == 1u)
            return;
        if (!m_transferFlag[core] && m_dmaPending[core])
            transferInterrupt(core);
        if (wait == 1)
        {
            m_transferDone[core] = 1u;
            m_transferFlag[core] = false;
        }
        else if (m_transferFlag[core])
        {
            m_transferDone[core] = 1u;
            m_transferFlag[core] = false;
        }
    }

    // ---- the RPC server

    // 0x193c dispatch: function & 0xfff0, the data word from the buffer; the reply is the 64 bytes from retG.
    std::array<uint8_t, MusicHost::kReplyBytes> MusicHost::call(uint32_t function, const uint8_t *send, size_t sendBytes)
    {
        int32_t data = 0;
        if (sendBytes >= 4u)
            std::memcpy(&data, send, 4u);
        switch (function & 0xfff0u)
        {
        case kInit: word(kRetG) = init(); break;
        case kOpenCd: word(kRetG) = openCd(data); break;
        case kOpen: word(kRetG) = static_cast<int32_t>(kOpen); break; // MusicirxOpen is "jr ra": v0 is still the case value
        case kClose: close(); break;
        case kTerm: break; // FreeSysMemory(startBufferAddr): nothing the host holds
        case kStart: start(data); break;
        case kSwitchChannel: mv(kChannel) = data; break;
        case kStop: stop(); break;
        case kSetVol: setVol(data); break;
        case kFileSize: fileSize(data); break;
        case kLastSector: mv(kLastSector) = data; break;
        case kSwitch: switchTrack(data); break;
        case kPause: pause(data); break;
        case kSwitchFront: switchFront(data); break;
        case kStreamMode: break;
        default:
            log("MUSicirx driver error: unknown command %d \n", static_cast<int32_t>(function & 0xfff0u));
            ++m_unsupported;
            break;
        }
        std::array<uint8_t, kReplyBytes> reply{};
        std::memcpy(reply.data(), bytes() + kRetG, kReplyBytes);
        return reply;
    }

    // 0x838 MusicirxInit.
    int32_t MusicHost::init()
    {
        if (word(kSemaG) == 0)
            word(kSemaG) = kSemaId;
        if (word(kThreadIdG) == 0)
        {
            word(kThreadIdG) = static_cast<int32_t>(kThreadId);
            log("Musicirx: create thread ID= 0x%x\n", static_cast<int32_t>(kThreadId));
            m_threadStarted = true; // StartThread: it waits on the semaphore straight away
            m_woken = m_semaphore > 0;
            m_semaphore = 0;
        }
        mv(kStartBufferAddr) = static_cast<int32_t>(kModuleBase + kMainBuf);
        mv(kXa2Buffer) = static_cast<int32_t>(kModuleBase + kMainBuf + 0x800u);
        mv(kCurXa2Buffer) = mv(kXa2Buffer);
        mv(kChannel) = 0; // then sceSdSetIRQCallback(MusicirxCallbackHandler), sceSdSetTransCallback(0, MusicirxDmaInt)
        mv(kStatus) = 6;
        log("End of musicirx \n");
        setParam(0x980u, 0x3fffu);
        setParam(0xa80u, 0x3fffu);
        setParam(0x981u, 0x3fffu);
        setParam(0xa81u, 0x3fffu);
        return word(kThreadIdG);
    }

    // 0xf60 MusicirxOpenCD: the file's header sector (the number of sources, each source's size).
    int32_t MusicHost::openCd(int32_t sector)
    {
        const bool read = cdRead(sector, 1, kModuleBase + kBufG);
        mv(kInputFile) = read ? 1 : 0;
        if (read)
            mv(kInputSector) = sector + 1;
        const int32_t sources = word(kBufG);
        mv(kNoSources) = sources;
        mv(kNoSourcesActive) = sources;
        mv(kNoChannels) = sources / 2;
        for (int32_t i = 0; i < sources && kMusicirxVar + kFileSize + 4u * static_cast<uint32_t>(i) + 4u <= kImageEnd &&
                            kBufG + 4u * static_cast<uint32_t>(i) + 8u <= kImageEnd;
             ++i)
            mv(kFileSize + 4u * static_cast<uint32_t>(i)) = word(kBufG + 4u + 4u * static_cast<uint32_t>(i));
        int32_t bytesTotal = wrapMul(mv(kFileSize), mv(kNoSources));
        if (bytesTotal < 0)
            bytesTotal += 2047;
        mv(kLastSector) = mv(kInputSector) + (bytesTotal >> 11);
        log("LAST SECTOR %d, \n", mv(kLastSector));
        // headerSize: (sources + 1) rounded up to 4, in words (never read).
        const int32_t n = mv(kNoSources);
        const int32_t plusOne = n + 1;
        const int32_t quarter = (plusOne >= 0 ? plusOne : n + 4) >> 2;
        int32_t rounded = quarter << 2;
        if (plusOne - (quarter << 2) != 0)
            rounded += 4;
        mv(kHeaderSize) = rounded << 2;
        if (mv(kNoSources) >= 17)
        {
            log("Too many interleaved files \n");
            return 0;
        }
        // MusicirxInitStream: modeG = {255, 1, 0}, streamInit = 0.
        bytes()[kModeG] = 255u;
        bytes()[kModeG + 1u] = 1u;
        bytes()[kModeG + 2u] = 0u;
        mv(kStreamInit) = 0;
        return 1;
    }

    // 0x10f8 MusicirxClose.
    void MusicHost::close()
    {
        if (mv(kFileDef) >= 0)
            log("Closed Left Channel file\n");
        if (mv(kFileDef + 4u) >= 0)
            log("Closed Right Channel file\n");
    }

    // 0xa94 MusicirxStart.
    void MusicHost::start(int32_t channel)
    {
        log("Start channel = %d \n", channel);
        mv(kStatus) = 2;
        for (int32_t i = 0; i < mv(kNoSources) && kFileStatus + 4u * static_cast<uint32_t>(i) < 392u; ++i)
            mv(kFileStatus + 4u * static_cast<uint32_t>(i)) = 0;
        mv(kChannel) = channel;
        mv(kPauseCd) = 0;
        mv(kPriority) = 0;
        mv(kVoldelay) = 0;
        mv(kSeekFinishRetries) = 0;
        const int32_t sources = mv(kNoSources);
        if (sources == 2 || sources == 16)
        {
            mv(kSectorsToRead) = sources == 2 ? 4 : 8;
            mv(kBufferSize) = sources == 2 ? 4096 : 1024;
            mv(kBufferHalf) = sources == 2 ? 2048 : 512;
            mv(kLoopPosition) = mv(kFileSize) - wrapShl(mv(kBufferSize), 1u);
        }
        else
            log("Unknown music file format\n");
        mv(kBufferLeft) = kRingStart;
        mv(kBufferRight) = wrapAdd(mv(kBufferSize), kRingStart);
        for (int32_t i = 1; i < mv(kNoSources) && kXa2Buffer + 4u * static_cast<uint32_t>(i) < kCurXa2Buffer; ++i)
        {
            mv(kXa2Buffer + 4u * static_cast<uint32_t>(i)) = wrapAdd(mv(kXa2Buffer), wrapMul(mv(kBufferSize), i));
            mv(kCurXa2Buffer + 4u * static_cast<uint32_t>(i)) = mv(kXa2Buffer + 4u * static_cast<uint32_t>(i));
        }
        if (mv(kStreamInit) == 0)
        {
            mv(kStreamInit) = 1;
            cdStreamStart(mv(kInputSector), mv(kLastSector));
            cdStreamUpdate();
        }
        const int32_t got = cdStreamRead(mv(kSectorsToRead), static_cast<uint32_t>(mv(kXa2Buffer)));
        log("START: read %d bytes \n", wrapShl(got, 11u));
        mv(kCurFilePos) = 0;
        mv(kCurrentSector) = mv(kInputSector) + mv(kSectorsToRead);
        mv(kCurFilePos) = mv(kBufferSize);
        setupVoices();
        signal(); // SignalSema
    }

    // 0xa28 MusicirxSetupVoices: left on core 1, right on core 0, both voice 23, pitch 0xe63 (37.8 kHz).
    void MusicHost::setupVoices()
    {
        setParam(0x22fu, 0xe63u);
        setAddr(0x206fu, static_cast<uint32_t>(mv(kBufferLeft)));
        setAddr(0x216fu, static_cast<uint32_t>(mv(kBufferLeft)));
        setParam(0x22eu, 0xe63u);
        setAddr(0x206eu, static_cast<uint32_t>(mv(kBufferRight)));
        setAddr(0x216eu, static_cast<uint32_t>(mv(kBufferRight)));
    }

    // 0x1c2c MusicirxStop: nothing at all when already stopped.
    void MusicHost::stop()
    {
        log("MUSICIRX: Stop request \n");
        if (mv(kStatus) == 6)
            return;
        log("MUSICIRX: not already stopped, so stopping now \n");
        mv(kStatus) = 0;
        log("MUSICIRX: stopping now \n");
        cs(kCsStatus) = 4; // CDStreamStop
        log("MUSICIRX: Stream stopped, cd ready\n");
        setParam(47u, 0u);
        setParam(303u, 0u);
        setParam(46u, 0u);
        setParam(302u, 0u);
        setSwitch(0x1601u, 0x800000u);
        setSwitch(0x1600u, 0x800000u);
        setCoreAttr(5u, 0u);
        setCoreAttr(4u, 0u);
        mv(kStatus) = 6;
    }

    // 0x1d18 MusicirxPause.
    void MusicHost::pause(int32_t how)
    {
        if (how == 1)
            mv(kPauseCd) = 0;
        else if (how == 0)
        {
            setVol(0);
            if (!RC_FAULT(IgnorePause))
                mv(kPauseCd) = 1;
        }
        else if (how == 2)
        {
            log("RESUME START FILE \n");
            log("***************** \n");
            mv(kCurFilePos) = 0;
            mv(kCurrentSector) = mv(kInputSector);
            cdStreamSeek(mv(kInputSector), mv(kLastSector));
            mv(kHeaderSkip) = 1;
            mv(kPauseCd) = 0;
        }
    }

    // 0x1de0 MusicirxSwitch: another track. With a ratio (data > 0xfffff) at the place in it that matches the place
    // in this one (the last-lap and alternate versions of a track); without, from its start.
    void MusicHost::switchTrack(int32_t data)
    {
        if (data > 0xfffff)
        {
            const int32_t ratio = data >> 20;
            const int32_t sector = data & 0xfffff;
            log("Old Input sector %d \n", mv(kInputSector));
            mv(kInputSector) = sector + 1;
            log("Input sector %d \n", mv(kInputSector));
            log("Ratio %d \n", ratio);
            log("Cur File Pos %d \n", mv(kCurFilePos));
            log("Cur   sector %d \n", mv(kCurrentSector));
            const int32_t divisor = RC_FAULT(WrongRatio) ? ratio + 1 : ratio;
            mv(kCurFilePos) = wrapShl(wrapShl(mv(kCurFilePos), 1u) / divisor, 8u);
            log("Cur File Pos Resume from %d \n", mv(kCurFilePos));
            if (mv(kBufferSize) == 0)
                ++m_unsupported; // the IRX's div would trap
            else if (const int32_t rest = mv(kCurFilePos) % mv(kBufferSize); rest != 0)
                mv(kCurFilePos) -= rest;
            log("Corrected File Pos Resume from %d \n", mv(kCurFilePos));
            int32_t position = mv(kCurFilePos);
            if (position < 0)
                position += 1023;
            mv(kCurrentSector) = mv(kInputSector) + (position >> 10);
            log("Resuming from sector %d \n", mv(kCurrentSector));
            mv(kPriority) = 1;
            cdStreamSeek(mv(kCurrentSector), mv(kLastSector));
            // CDStreamSetFirstSector
            cs(kFirstSector) = mv(kInputSector);
            cs(kSectorFudge) = 0;
            log("FUDGE = %d \n", 0);
        }
        else
        {
            mv(kInputSector) = data + 1;
            mv(kCurFilePos) = 0;
            mv(kCurrentSector) = data + 1;
            setParam(47u, 0u);
            setParam(302u, 0u);
            cdStreamSeek(mv(kCurrentSector), mv(kLastSector));
            mv(kPriority) = 1;
        }
    }

    // 0x1fcc MusicirxSwitchFront: to a 16-source file at once. The rings stay where Start put them.
    void MusicHost::switchFront(int32_t data)
    {
        mv(kInputSector) = data + 1;
        mv(kCurFilePos) = 0;
        mv(kCurrentSector) = data + 1;
        setParam(47u, 0u);
        setParam(302u, 0u);
        cdStreamSeek(mv(kCurrentSector), mv(kLastSector));
        mv(kNoSources) = 16;
        mv(kSectorsToRead) = 8;
        mv(kBufferSize) = 1024;
        mv(kBufferHalf) = 512;
        for (int32_t i = 1; i < mv(kNoSources); ++i)
        {
            mv(kXa2Buffer + 4u * static_cast<uint32_t>(i)) = wrapAdd(mv(kXa2Buffer), wrapMul(mv(kBufferSize), i));
            mv(kCurXa2Buffer + 4u * static_cast<uint32_t>(i)) = mv(kXa2Buffer + 4u * static_cast<uint32_t>(i));
        }
        mv(kFileSize) = mv(kFileSize) / 8;
        mv(kPriority) = 1;
        mv(kLoopPosition) = mv(kFileSize) - wrapShl(mv(kBufferSize), 1u);
    }

    // 0x20c4 MusicirxFileSize: the size in bytes of the file the next switch goes to (the header sector included).
    void MusicHost::fileSize(int32_t size)
    {
        mv(kFileSize) = (size - 2048) / 2;
        if (mv(kNoSources) == 2 || mv(kNoSources) == 16)
            mv(kLoopPosition) = mv(kFileSize) - wrapShl(mv(kBufferSize), 1u);
    }

    // 0x1860 MusicirxSetVol: held while a seek's first chunk is pending (headerSkip, voldelay); the value is kept.
    void MusicHost::setVol(int32_t vol)
    {
        if (mv(kVoldelay) != 0)
            log("Trapped case where vol was being set, when we wanted it to be zero\n");
        if (mv(kHeaderSkip) == 0 && mv(kVoldelay) == 0)
        {
            log("Musicirx set vol to %d\n", vol);
            setParam(47u, static_cast<uint16_t>(vol));
            setParam(303u, 0u);
            setParam(46u, 0u);
            setParam(302u, static_cast<uint16_t>(vol));
        }
        mv(kVol) = vol;
    }

    // ---- the stream thread

    // 0x978 MusicirxCallbackHandler, the SPU2 IRQ callback: both rings move on, the thread is signalled.
    void MusicHost::irqCallback()
    {
        ++m_callbacks;
        signal(); // iSignalSema
        const int32_t left = mv(kDbStatus);
        if (left == 4)
            mv(kDbStatus) = 0;
        else if (left == 5)
            mv(kDbStatus) = 1;
        else
            log("CALLBACK!!!!!!!!!!! %d \n", left);
        const int32_t right = mv(kDbStatusRight);
        if (right == 4)
            mv(kDbStatusRight) = 2;
        else if (right == 5)
            mv(kDbStatusRight) = 3;
        else
            log("CALLBACK!!!!!!!!!!! %d \n", mv(kDbStatus));
    }

    void MusicHost::poll(uint32_t nax0, uint32_t nax1)
    {
        // Each core's IRQ address is in its own voice's ring (left: core 1, right: core 0), so each is tested against
        // that voice only; the test's wrap rule (a smaller block is the ring's wrap) holds only inside the ring.
        // libsd's SPU2 interrupt handler calls the module's callback once per interrupt, with both cores' IRQ bits
        // (IRQINFO & 0xc): the two voices pass their IRQ addresses together, so one callback for the cores passed
        // since the last call (a second one would find the ring states moved on and log "CALLBACK!!!").
        const uint32_t nax[2] = {nax0, nax1};
        bool interrupt = false;
        for (uint32_t core = 0u; core < 2u; ++core)
        {
            const uint32_t block = (nax[core] - 1u) & ~7u & kAddressMask;
            if (m_lastValid[core] && block != m_lastBlock[core] && m_threadStarted && m_irqEnabled[core] && !m_irqLatched[core])
            {
                const uint32_t from = m_lastBlock[core], to = block, irq = m_irqAddress[core] & ~7u;
                const bool passed = to > from ? (irq > from && irq <= to) : (irq > from || irq <= to);
                if (passed)
                {
                    m_irqLatched[core] = true;
                    interrupt = true;
                }
            }
            m_lastBlock[core] = block;
            m_lastValid[core] = true;
        }
        if (interrupt)
            irqCallback();
    }

    // The IOP kernel's semaphore (max 1): a signal while the thread waits wakes it (the count stays 0); a signal while
    // it is awake (or not yet waiting) raises the count to 1, so its next WaitSema returns at once. Two signals before
    // the thread runs (two IRQ callbacks, or Start's and a callback) are therefore two iterations, as on the IOP.
    void MusicHost::signal()
    {
        if (m_threadStarted && !m_woken)
            m_woken = true;
        else
            m_semaphore = 1;
    }

    uint32_t MusicHost::runPending()
    {
        if (!iterationPending())
            return 0u;
        m_woken = false;
        iteration();
        if (m_semaphore > 0) // back at WaitSema: a signal that came while it ran lets it straight through
        {
            m_semaphore = 0;
            m_woken = true;
        }
        return 1u;
    }

    // 0x116c MusicirxDo, once round: WaitSema, then by status (2 start, 5 playing; anything else nothing).
    void MusicHost::iteration()
    {
        ++m_iterations;
        const int32_t status = mv(kStatus);
        if (status == 5)
        {
            cdStreamUpdate();
            doubleBuffer();
            return;
        }
        if (status != 2)
            return;
        const auto buffer = [this](int32_t index) -> uint32_t {
            const uint32_t field = kXa2Buffer + 4u * static_cast<uint32_t>(index);
            return static_cast<uint32_t>(mv(field));
        };
        const auto flags = [this](uint32_t base, uint8_t second) {
            patch(base + 1u, 6u);
            patch(base + 17u, second);
            patch(base + static_cast<uint32_t>(mv(kBufferSize)) - 15u, 3u);
        };
        log("LOADLEFT \n");
        uint32_t left = buffer(mv(kChannel) * 2);
        flags(left, 2u);
        voiceTrans(1, 0u, left, static_cast<uint32_t>(mv(kBufferLeft)), static_cast<uint32_t>(mv(kBufferSize)));
        voiceTransStatus(1, 1);
        log("LOADRIGHT \n");
        uint32_t right = buffer(mv(kChannel) * 2 + 1);
        flags(right, 2u);
        voiceTrans(1, 0u, right, static_cast<uint32_t>(mv(kBufferRight)), static_cast<uint32_t>(mv(kBufferSize)));
        voiceTransStatus(1, 1);
        mv(kStatus) = 4;
        mv(kDbStatus) = 4;
        mv(kDbStatusRight) = 4;
        log("STARTPLAYING \n");
        mv(kStatus) = 5;
        streamFromFile(4);
        flags(buffer(mv(kChannel) * 2), 2u);
        flags(buffer(mv(kChannel) * 2 + 1), 2u);
        setAddr(0x1f01u, static_cast<uint32_t>(mv(kBufferLeft) + mv(kBufferHalf)));
        setCoreAttr(5u, 1u);
        setSwitch(0x1501u, 0x800000u);
        setAddr(0x1f00u, static_cast<uint32_t>(mv(kBufferRight) + mv(kBufferHalf)));
        setCoreAttr(4u, 1u);
        setSwitch(0x1500u, 0x800000u);
        doubleBuffer();
    }

    // 0x14d8 MusicirxDoubleBuffer: the right ring, then the left, each by its state: 2/0 refill the first half
    // (the voice has just passed the second half's start), 3/1 the second (the voice has wrapped). The refills go
    // through core 0's data port. The left ring's second-half refill also takes the next chunk from the disc.
    void MusicHost::doubleBuffer()
    {
        const auto buffer = [this](int32_t index) -> uint32_t {
            return static_cast<uint32_t>(mv(kXa2Buffer + 4u * static_cast<uint32_t>(index)));
        };
        const int32_t right = mv(kDbStatusRight);
        if (right == 3)
        {
            const uint32_t half = static_cast<uint32_t>(mv(kBufferHalf));
            const uint32_t source = buffer(mv(kChannel) * 2 + 1);
            patch(source + half + 1u, 2u);
            patch(source + half + 17u, 2u);
            patch(source + half + half - 15u, 3u);
            setCoreAttr(4u, 0u);
            const uint32_t target = static_cast<uint32_t>(mv(kBufferRight)) + (RC_FAULT(HalfSwap) ? 0u : half);
            voiceTrans(0, 8u, source + half, target, half);
            setAddr(0x1f00u, static_cast<uint32_t>(mv(kBufferRight)) + half);
            setCoreAttr(4u, 1u);
            mv(kDbStatusRight) = 4;
        }
        else if (right == 2)
        {
            const uint32_t source = buffer(mv(kChannel) * 2 + 1);
            patch(source + 1u, 6u);
            patch(source + 17u, 2u);
            patch(source - 15u, 2u); // sic: the byte before this buffer (the left source's last block)
            setCoreAttr(4u, 0u);
            const uint32_t half = static_cast<uint32_t>(mv(kBufferHalf));
            const uint32_t target = static_cast<uint32_t>(mv(kBufferRight)) + (RC_FAULT(HalfSwap) ? half : 0u);
            voiceTrans(0, 8u, source, target, half);
            mv(kDbStatusRight) = 5;
            setAddr(0x1f00u, static_cast<uint32_t>(mv(kBufferRight)));
            setCoreAttr(4u, 1u);
        }
        const int32_t left = mv(kDbStatus);
        if (left == 1)
        {
            const uint32_t half = static_cast<uint32_t>(mv(kBufferHalf));
            const uint32_t source = buffer(mv(kChannel) * 2);
            patch(source + half + 1u, 2u);
            patch(source + half + 17u, 2u);
            patch(source + half + half - 15u, 3u);
            setCoreAttr(5u, 0u);
            voiceTrans(0, 8u, source + half, static_cast<uint32_t>(mv(kBufferLeft)) + half, half);
            mv(kDbStatus) = 4;
            setAddr(0x1f01u, static_cast<uint32_t>(mv(kBufferLeft)) + half);
            setCoreAttr(5u, 1u);
            streamFromFile(4);
        }
        else if (left == 0)
        {
            const uint32_t source = buffer(mv(kChannel) * 2);
            patch(source + 1u, 6u);
            patch(source + 17u, 2u);
            patch(source - 15u, 2u); // sic
            setCoreAttr(5u, 0u);
            voiceTrans(0, 8u, source, static_cast<uint32_t>(mv(kBufferLeft)), static_cast<uint32_t>(mv(kBufferHalf)));
            mv(kDbStatus) = 5;
            setAddr(0x1f01u, static_cast<uint32_t>(mv(kBufferLeft)));
            setCoreAttr(5u, 1u);
        }
    }

    // 0xc94 MusicirxStreamFromFile: the next chunk from the cd-stream buffer into the chunk buffer, unless paused;
    // at the loop position the stream is told to go back to the file's start.
    void MusicHost::streamFromFile(int32_t flags)
    {
        if (!(mv(kCurFilePos) < mv(kLoopPosition)))
        {
            log("Loop, seeking to sector %d \n", mv(kInputSector));
            cs(kLoopPointCtr) = 8; // CDStreamLoopNow
            log("END OF ORIGINAL DATA, so BEGIN PLAYING AGAIN NOW \n");
            mv(kCurFilePos) = 0;
            resetStreams();
            clearSramBuffers();
        }
        if ((flags & 4) == 0 || mv(kPauseCd) != 0)
            return;
        if (mv(kHeaderSkip) != 0)
        {
            mv(kHeaderSkip) -= 1;
            if (mv(kHeaderSkip) == 0)
            {
                if (kCdStatusReady == 18)
                {
                    log("still seeking!! \n");
                    mv(kHeaderSkip) = 1;
                    if (++mv(kSeekFinishRetries) >= 21)
                        log("TERMINATE SEEKING \n");
                }
                else
                {
                    mv(kSeekFinishRetries) = 0;
                    mv(kVoldelay) = 4;
                }
            }
        }
        else
        {
            if (mv(kVoldelay) != 0)
            {
                mv(kVoldelay) -= 1;
                if (mv(kVoldelay) == 0)
                    setVol(mv(kVol));
            }
            const int32_t got = cdStreamRead(mv(kSectorsToRead), static_cast<uint32_t>(mv(kXa2Buffer)));
            if (got != (mv(kNoSources) == 2 ? 4 : 8))
            {
                log("Not read in correct no of sectors, read in %d dodgy disk? \n", got);
                log("Error %d \n", 0);
            }
            mv(kHeaderSkip) = 0;
        }
        mv(kCurrentSector) = mv(kCurrentSector) + mv(kSectorsToRead);
        mv(kCurFilePos) = mv(kCurFilePos) + mv(kBufferSize);
    }

    // 0xf1c MusicirxResetStreams.
    void MusicHost::resetStreams()
    {
        mv(kNoSourcesActive) = mv(kNoSources);
        for (int32_t i = 0; i < mv(kNoSources) && kFileStatus + 4u * static_cast<uint32_t>(i) < 392u; ++i)
            mv(kFileStatus + 4u * static_cast<uint32_t>(i)) = 0;
    }

    // 0x216c MusicirxClearSramBuffers (stereo files only): the chunk buffer zeroed, the current pair's flags set.
    void MusicHost::clearSramBuffers()
    {
        if (mv(kNoSources) != 2)
            return;
        std::memset(bytes() + kMainBuf, 0, kMainBufBytes);
        for (int32_t side = 0; side < 2; ++side)
        {
            const uint32_t source = static_cast<uint32_t>(mv(kXa2Buffer + 4u * static_cast<uint32_t>(mv(kChannel) * 2 + side)));
            patch(source + 1u, 6u);
            patch(source + 17u, 2u);
            patch(source + static_cast<uint32_t>(mv(kBufferSize)) - 15u, 3u);
        }
    }

    // ---- CDStream (module offsets 0x20-0x810): a 120-sector ring between the disc and the chunk buffer.

    // 0x20 CDStreamStart.
    void MusicHost::cdStreamStart(int32_t first, int32_t last)
    {
        bytes()[kModeG] = 255u;
        bytes()[kModeG + 1u] = 1u;
        bytes()[kModeG + 2u] = 0u;
        cs(kReadyToBegin) = 0;
        cs(kOutputFrom) = 0;
        cs(kInputTo) = 0;
        cs(kReadFromSector) = first;
        cs(kFirstSector) = first;
        cs(kLoopPoint) = 254;
        cs(kLoopPointCtr) = 0;
        cs(kLoopPointLocation) = 0;
        cs(kCsLastSector) = last;
        cs(kSectorFudge) = 0;
        m_disc->streamHint(static_cast<uint32_t>(first), static_cast<uint32_t>(last));
        if (!cdRead(first, kStreamSectors, kModuleBase + kCdStreamBuf))
            log("Couldn't read in the initial data for cd-stream buffer \n");
        else
        {
            cs(kReadyToBegin) = 1;
            cs(kCsStatus) = 1;
            cs(kReadFromSector) = cs(kReadFromSector) + kStreamSectors;
        }
        cs(kSectorFudge) = last - first < 20001 ? 0 : 16;
    }

    // 0x128 CDStreamUpdate: back to the first sector at the end; otherwise up to 8 sectors into the free part.
    void MusicHost::cdStreamUpdate()
    {
        if (cs(kCsStatus) == 4)
            return;
        if (!(cs(kReadFromSector) < cs(kCsLastSector) - cs(kSectorFudge)))
        {
            // sceCdSeek(firstSector)
            log("Readytobegin %d \n", cs(kReadyToBegin), cs(kInputTo));
            cs(kCsStatus) = 3;
            cs(kReadFromSector) = cs(kFirstSector);
            cs(kLoopPointLocation) = cs(kInputTo);
            log("outputFrom = %d \n", cs(kOutputFrom));
            log("inputTo = %d \n", cs(kInputTo));
            log("readFromSector= %d \n", cs(kReadFromSector));
            log("firstSector= %d \n", cs(kFirstSector));
            log("loopPoint = %d \n", cs(kLoopPoint));
            log("loopPointCtr = %d \n", cs(kLoopPointCtr));
            log("loopPointLocat= %d \n", cs(kLoopPointLocation));
            log("lastSector = %d \n", cs(kCsLastSector));
            log("CDSTREAM: Loop back to %d :Lastsector is %d\n", cs(kFirstSector), cs(kCsLastSector));
            return;
        }
        if (cs(kCsStatus) == 1)
        {
            log("CDSTREAM: Finished reading in initial data \n");
            cs(kCsStatus) = 2;
        }
        if (cs(kCsStatus) == 3)
        {
            if (kCdStatusReady == 18)
            {
                log("CDSTREAM: Still seeking \n");
                return;
            }
            cs(kCsStatus) = 2;
            if (cs(kLoopPoint) == 255)
            {
                cs(kLoopPointCtr) = 2;
                cs(kLoopPoint) = 254;
                cs(kLoopPointLocation) = cs(kInputTo);
            }
        }
        log("Output from %d, input to %d \n", cs(kOutputFrom), cs(kInputTo));
        int32_t behind = cs(kOutputFrom) - cs(kInputTo);
        cs(kHowFarBehind) = behind;
        if (behind < 0)
            cs(kHowFarBehind) = behind + kStreamSectors;
        cs(kInputSize) = cs(kHowFarBehind);
        if (!(cs(kInputTo) + cs(kHowFarBehind) < 121))
            cs(kInputSize) = kStreamSectors - cs(kInputTo);
        if (!(cs(kInputSize) < 9))
            cs(kInputSize) = 8;
        log("%d sectors behind, reading in %d now from %d\n", cs(kHowFarBehind), cs(kInputSize), cs(kReadFromSector));
        if (cs(kInputSize) == 0)
            return;
        // sceCdStatus is never 18 or 6 and sceCdSync(1) never busy on the emulated drive.
        const auto target = [this]() {
            return kModuleBase + kCdStreamBuf + static_cast<uint32_t>(wrapShl(cs(kInputTo), 11u));
        };
        if (!(cs(kInputTo) + cs(kInputSize) < 121))
        {
            cs(kInputSize) = kStreamSectors - cs(kInputTo);
            cdRead(cs(kReadFromSector), cs(kInputSize), target());
            cs(kInputTo) = 0;
        }
        else
        {
            cdRead(cs(kReadFromSector), cs(kInputSize), target());
            cs(kInputTo) = cs(kInputTo) + cs(kInputSize);
            if (!(cs(kInputTo) < 121))
                log("CDSTREAM: !!!!INPUT BUFFER OVERRUN!!!!\n");
            if (cs(kInputTo) == kStreamSectors)
                cs(kInputTo) = 0;
        }
        cs(kReadFromSector) = cs(kReadFromSector) + cs(kInputSize);
        if (cs(kLoopPointCtr) == 8)
        {
            log("Loop track, playing from %d \n", cs(kLoopPointLocation));
            cs(kLoopPointCtr) = 0;
            cs(kOutputFrom) = cs(kLoopPointLocation);
        }
        if (cs(kLoopPointCtr) != 0)
        {
            cs(kLoopPointCtr) -= 1;
            if (cs(kLoopPointCtr) == 0)
            {
                log("New track, playing from %d \n", cs(kLoopPointLocation));
                cs(kOutputFrom) = cs(kLoopPointLocation);
            }
        }
    }

    // 0x554 CDStreamRead: sectors from the ring to destination (0 while the first read is not finished).
    int32_t MusicHost::cdStreamRead(int32_t sectors, uint32_t destination)
    {
        if (cs(kCsStatus) == 1)
            return 0;
        const int32_t from = cs(kOutputFrom);
        const auto copy = [this](uint32_t to, int32_t sector, int32_t count) {
            if (count <= 0)
                return;
            const size_t length = static_cast<size_t>(count) * kSector;
            uint8_t *target = at(to, length);
            const uint8_t *source = at(kModuleBase + kCdStreamBuf + static_cast<uint32_t>(sector) * kSector, length);
            if (target && source)
                std::memmove(target, source, length);
        };
        if (!(from + sectors < 121))
        {
            const int32_t first = kStreamSectors - from;
            copy(destination, from, first);
            const int32_t rest = sectors - first;
            copy(destination, 0, rest); // sic: over the start of the destination, not after the first part
            cs(kOutputFrom) = rest;
            return sectors;
        }
        copy(destination, from, sectors);
        cs(kOutputFrom) = from + sectors;
        if (!(cs(kOutputFrom) < 121))
            log("CDSTREAM: !!!! ERROR OVERRUN BUFFER !!!! \n");
        if (cs(kOutputFrom) == kStreamSectors)
            cs(kOutputFrom) = 0;
        return sectors;
    }

    // 0x664 CDStreamSeek: reading goes on from sector; the ring's contents play out first (loopPoint 255: the
    // next update marks where the new data starts, the one after next moves the output there).
    void MusicHost::cdStreamSeek(int32_t sector, int32_t last)
    {
        cdStreamUpdate();
        cs(kCsStatus) = 3;
        cs(kReadFromSector) = RC_FAULT(SectorOffByOne) ? sector + 1 : sector;
        if (cs(kCsLastSector) != last)
        {
            log("NEW TRACK NEW TRACK\n");
            cs(kCsLastSector) = last;
            cs(kFirstSector) = sector;
        }
        else
        {
            log("SAME TRACK SAME TRACK\n");
            log("VOL SET TO ZERO\n");
            setParam(47u, 0u);
            setParam(302u, 0u);
        }
        log("Seek request to %d \n ", cs(kReadFromSector));
        log("Last sector is %d \n ", cs(kCsLastSector));
        m_disc->streamHint(static_cast<uint32_t>(cs(kFirstSector) < sector ? cs(kFirstSector) : sector),
                           static_cast<uint32_t>(cs(kCsLastSector)));
        log("Seek command finished \n");
        cs(kSectorFudge) = last - sector < 20001 ? 0 : 16;
        log("FUDGE = %d \n", cs(kSectorFudge));
        cs(kLoopPoint) = 255;
    }
}
