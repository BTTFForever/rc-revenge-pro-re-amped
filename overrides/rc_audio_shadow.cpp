// RC_AUDIO_SHADOW (AUDIO_DESIGN.md 3.6, NOTES.md "Native sound batch 3"): the emulated sound path plays as always,
// and every sdrdrv RPC is also run through the host driver (audio/sdrdrv_host.h) and compared with what SDRDRV.IRX
// and LIBSD.IRX did. This file only joins the runtime's audio trace hooks to audio/sdrdrv_shadow.h. A test aid: off
// (the variable unset) nothing here is created and the hooks stay a null pointer test.
//   RC_AUDIO_SHADOW=1        the result in the log ([audioshadow] lines, one every 600 game frames)
//   RC_AUDIO_SHADOW=<file>   also rewrites <file> with the per-command table every 600 game frames
// A build configured with RC_AUDIO_SHADOW_FAULTS=ON (CMakeLists.txt) also takes RC_AUDIO_SHADOW_FAULT=<name>.

#include "../audio/sdrdrv_shadow.h"

#include "ps2x/iop/audio_trace.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace
{
    class ShadowTap final : public ps2x::iop::AudioTap
    {
    public:
        ShadowTap(ps2x::iop::AudioTrace &trace, const char *report) : m_shadow(report)
        {
            m_shadow.setIopReader([&trace](uint32_t address, void *destination, size_t bytes) {
                return trace.readIop(address, destination, bytes);
            });
        }

        void rpcCall(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes) override
        {
            if (sid == rc::audio::SdrdrvHost::kSid)
                m_shadow.rpcCall(function, send, sendBytes);
        }
        void rpcReply(uint32_t sid, uint32_t, const uint8_t *recv, size_t recvBytes) override
        {
            if (sid == rc::audio::SdrdrvHost::kSid)
                m_shadow.rpcReply(recv, recvBytes);
        }
        void spuWrite(uint32_t offset, uint16_t value) override { m_shadow.spuWrite(offset, value); }
        void spuRead(uint32_t offset, uint16_t value) override { m_shadow.spuRead(offset, value); }
        void spuDmaStart(uint32_t core) override { m_shadow.spuDmaStart(core); }
        void spuDma(uint32_t core, bool toSpu, const uint8_t *data, size_t bytes) override
        {
            m_shadow.spuDma(core, toSpu, data, bytes);
        }
        void spuReset() override { m_shadow.spuReset(); }
        void frame(uint32_t gameFrame) override { m_shadow.frame(gameFrame); }
#ifdef RC_AUDIO_FAULTS
        rc::audio::SdrdrvShadow &shadow() { return m_shadow; }
#endif

    private:
        rc::audio::SdrdrvShadow m_shadow;
    };
}

// Called once at start-up (applyRcRevengePro), before the game's first sound RPC.
void rcInstallAudioShadow()
{
    const char *shadow = std::getenv("RC_AUDIO_SHADOW");
    ps2x::iop::AudioTrace *const trace = ps2x::iop::g_audioTrace;
    if (!trace || !shadow || !*shadow || *shadow == '0')
        return;
    static std::unique_ptr<ShadowTap> tap;
    const bool file = !(shadow[0] == '1' && shadow[1] == '\0');
    tap = std::make_unique<ShadowTap>(*trace, file ? shadow : "");
#ifdef RC_AUDIO_FAULTS
    // A build with RC_AUDIO_SHADOW_FAULTS=ON only: RC_AUDIO_SHADOW_FAULT plants a fault in the host.
    using Fault = rc::audio::SdrdrvHost::Fault;
    const std::string name = std::getenv("RC_AUDIO_SHADOW_FAULT") ? std::getenv("RC_AUDIO_SHADOW_FAULT") : "";
    const Fault fault = name == "switch-order" ? Fault::SwitchOrder : name == "drop-batch" ? Fault::DropBatchEntry
                        : name == "endx-reply" ? Fault::EndxReply : name == "stale-reply" ? Fault::StaleReply
                        : name == "addr-mask" ? Fault::AddrMask : Fault::None;
    tap->shadow().plantFault(fault);
    std::fprintf(stderr, "[audioshadow] TEST BUILD with planted faults: %s\n",
                 name.empty() ? "none chosen" : name.c_str());
#endif
    trace->setTap(tap.get());
}
