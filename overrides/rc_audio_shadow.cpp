// The shadow checks of the host sound drivers (AUDIO_DESIGN.md 3.6): the emulated sound path plays as always, and the
// RPCs are also run through a host driver and compared with what the IRXs did. This file only joins the runtime's
// audio trace hooks to the checks. A test aid: off (the variables unset) nothing here is created and the hooks stay a
// null pointer test.
//   RC_AUDIO_SHADOW=1|<file>  sdrdrv (NOTES.md "Native sound batch 3", audio/sdrdrv_shadow.h): [audioshadow] lines
//                             every 600 game frames; <file> is also rewritten with the per-command table
//   RC_MUSIC_SHADOW=1|<file>  MUSICIRX (batch 4, audio/music_shadow.h): [musicshadow] lines, the same way; the
//                             host's disc is the runtime's CD image, read through a stream cache with its own thread
// A build configured with RC_AUDIO_SHADOW_FAULTS=ON (CMakeLists.txt) also takes RC_AUDIO_SHADOW_FAULT=<name>, a
// fault of either host (sdrdrv: switch-order, drop-batch, endx-reply, stale-reply, addr-mask; music: wrong-ratio,
// sector-off-by-one, half-swap, ignore-pause).

#include "../audio/music_disc.h"
#include "../audio/music_shadow.h"
#include "../audio/sdrdrv_shadow.h"
#include "../decomp/rc_settings.h"

#include "ps2x/iop/audio_trace.h"
#include "runtime/ps2_cd_image.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace
{
    // The runtime's disc image, by sector.
    class RuntimeDisc final : public rc::audio::MusicDisc
    {
    public:
        bool readSectors(uint32_t lsn, uint32_t count, void *destination) override
        {
            PS2CdImage &image = PS2CdImage::instance();
            return (image.isOpen() || image.ensureOpenFromIoPaths()) && image.readSectors(lsn, count, destination);
        }
    };

    class ShadowTap final : public ps2x::iop::AudioTap
    {
    public:
        ShadowTap(ps2x::iop::AudioTrace &trace, const char *sdrReport, const char *musicReport)
        {
            if (sdrReport)
            {
                m_sdr = std::make_unique<rc::audio::SdrdrvShadow>(sdrReport);
                m_sdr->setIopReader([&trace](uint32_t address, void *destination, size_t bytes) {
                    return trace.readIop(address, destination, bytes);
                });
            }
            if (musicReport)
            {
                m_cache = std::make_unique<rc::audio::MusicStreamCache>(m_disc);
                m_music = std::make_unique<rc::audio::MusicShadow>(musicReport, *m_cache);
                m_music->setSpuReader([&trace](uint32_t offset) { return trace.readSpu(offset); });
            }
        }

        void rpcCall(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes) override
        {
            if (m_sdr && sid == rc::audio::SdrdrvHost::kSid)
                m_sdr->rpcCall(function, send, sendBytes);
            if (m_music)
                m_music->rpcCall(sid, function, send, sendBytes);
        }
        void rpcReply(uint32_t sid, uint32_t, const uint8_t *recv, size_t recvBytes) override
        {
            if (m_sdr && sid == rc::audio::SdrdrvHost::kSid)
                m_sdr->rpcReply(recv, recvBytes);
            if (m_music)
                m_music->rpcReply(sid, recv, recvBytes);
        }
        void spuWrite(uint32_t offset, uint16_t value) override
        {
            if (m_sdr)
                m_sdr->spuWrite(offset, value);
            if (m_music)
                m_music->spuWrite(offset, value);
        }
        void spuRead(uint32_t offset, uint16_t value) override
        {
            if (m_sdr)
                m_sdr->spuRead(offset, value);
        }
        void spuDmaStart(uint32_t core) override
        {
            if (m_sdr)
                m_sdr->spuDmaStart(core);
            if (m_music)
                m_music->spuDmaStart(core);
        }
        void spuDma(uint32_t core, bool toSpu, const uint8_t *data, size_t bytes) override
        {
            if (m_sdr)
                m_sdr->spuDma(core, toSpu, data, bytes);
            if (m_music)
                m_music->spuDma(core, toSpu, data, bytes);
        }
        void spuReset() override
        {
            if (m_sdr)
                m_sdr->spuReset();
            if (m_music)
                m_music->spuReset();
        }
        void frame(uint32_t gameFrame) override
        {
            if (m_sdr)
                m_sdr->frame(gameFrame);
            if (m_music)
                m_music->frame(gameFrame);
        }
        void clock(uint64_t sample) override
        {
            if (m_music)
                m_music->clock(sample);
        }
        void witness(const char *line) override
        {
            if (m_music)
                m_music->witness(line);
        }
#ifdef RC_AUDIO_FAULTS
        rc::audio::SdrdrvShadow *sdr() { return m_sdr.get(); }
        rc::audio::MusicShadow *music() { return m_music.get(); }
#endif

    private:
        RuntimeDisc m_disc;
        std::unique_ptr<rc::audio::MusicStreamCache> m_cache;
        std::unique_ptr<rc::audio::SdrdrvShadow> m_sdr;
        std::unique_ptr<rc::audio::MusicShadow> m_music;
    };

    // The variable's report file: null when off, "" for the log only.
    const char *reportOf(const char *name)
    {
        const char *value = std::getenv(name);
        if (!value || !*value || *value == '0')
            return nullptr;
        return value[0] == '1' && value[1] == '\0' ? "" : value;
    }
}

// Called once at start-up (applyRcRevengePro), before the game's first sound RPC.
void rcInstallAudioShadow()
{
    ps2x::iop::AudioTrace *const trace = ps2x::iop::g_audioTrace;
    const char *sdrReport = reportOf("RC_AUDIO_SHADOW");
    const char *musicReport = reportOf("RC_MUSIC_SHADOW");
    if (!trace || (!sdrReport && !musicReport))
        return;
    if (rc::settings::get().nativeAudio)
    {
        // The shadows compare the host drivers with the IRX, which the native path does not run.
        std::fprintf(stderr, "[audioshadow] not installed: the native sound path runs no IRX to compare with\n");
        return;
    }
    static std::unique_ptr<ShadowTap> tap;
    tap = std::make_unique<ShadowTap>(*trace, sdrReport, musicReport);
#ifdef RC_AUDIO_FAULTS
    // A build with RC_AUDIO_SHADOW_FAULTS=ON only: RC_AUDIO_SHADOW_FAULT plants a fault in a host.
    using Fault = rc::audio::SdrdrvHost::Fault;
    using MusicFault = rc::audio::MusicHost::Fault;
    const std::string name = std::getenv("RC_AUDIO_SHADOW_FAULT") ? std::getenv("RC_AUDIO_SHADOW_FAULT") : "";
    const Fault fault = name == "switch-order" ? Fault::SwitchOrder : name == "drop-batch" ? Fault::DropBatchEntry
                        : name == "endx-reply" ? Fault::EndxReply : name == "stale-reply" ? Fault::StaleReply
                        : name == "addr-mask" ? Fault::AddrMask : Fault::None;
    const MusicFault musicFault = name == "wrong-ratio" ? MusicFault::WrongRatio
                                  : name == "sector-off-by-one" ? MusicFault::SectorOffByOne
                                  : name == "half-swap" ? MusicFault::HalfSwap
                                  : name == "ignore-pause" ? MusicFault::IgnorePause : MusicFault::None;
    if (tap->sdr())
        tap->sdr()->plantFault(fault);
    if (tap->music())
        tap->music()->plantFault(musicFault);
    std::fprintf(stderr, "[audioshadow] TEST BUILD with planted faults: %s\n",
                 name.empty() ? "none chosen" : name.c_str());
#endif
    trace->setTap(tap.get());
}
