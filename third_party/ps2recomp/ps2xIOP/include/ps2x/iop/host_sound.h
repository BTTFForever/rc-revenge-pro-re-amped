#pragma once

// The native sound path (RC, AUDIO_DESIGN.md 3.6, native sound batch 5): host code in place of the disc's sound IRX.
// With g_hostSound set (the default since batch 8; not with RC_AUDIO=emu or settings.ini audio_engine=emu), the runtime
// - answers sceSifLoadModule of the modules the host replaces as loaded, without running them on the IOP;
// - lets sceSifBindRpc bind the SIDs the host serves, and sends their sceSifCallRpc calls to rpc() in place of the IOP
//   (on the EE thread, inside the call, as the IRX's server ran inside it on the emulated path);
// and g_spu2Silent stops the emulated SPU2's per-sample render (it would only render silence: nothing drives it).
// Null and false (RC_AUDIO=emu): nothing changes; the hooks are a null pointer test each.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ps2x::iop
{
    class HostSound
    {
    public:
        virtual ~HostSound() = default;
        // A module path as the EE gives it (e.g. "cdrom0:\IRX\SDRDRV.IRX;1"): true when the host replaces it.
        virtual bool replacesModule(std::string_view path) = 0;
        virtual bool servesSid(uint32_t sid) = 0;
        // One RPC: the send buffer as the EE left it, the reply to fill (replyBytes as the EE asked; zero what the
        // server does not answer).
        virtual void rpc(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes, uint8_t *reply,
                         size_t replyBytes) = 0;
    };

    extern HostSound *g_hostSound;
    extern bool g_spu2Silent;
}
