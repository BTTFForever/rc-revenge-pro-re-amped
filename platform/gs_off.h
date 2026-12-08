// (Vulkan R2, NOTES.md "Vulkan R2: the emulated GS off") The emulated GS without a rasteriser under
// RC_RENDERER=vk RC_VK_PICTURE=native.
//
// The native renderer draws from the game's DMA kicks (the frame reader), so nothing shows the emulated GS's picture
// and nothing reads its local memory: the game makes no local-to-host transfer (no sceGsExecStoreImage; the runtime
// has no other reader), and the runtime's VRAM readers are debug and record paths. The GS front end keeps running
// as before on the GIF thread (registers, CSR FINISH / SIGNAL / LABEL, the GIF arbiter), so what the game can observe
// is unchanged; only its backend is replaced by one that drops draws, uploads and transfers. No GS thread is made and
// no GL context.
//
// VU1 microprograms are not run either (ps2_host_platform::g_vu1ProgramsOff; RC_VK_VU1=on runs them): their only
// output is PATH1 packets for the GS, the frame reader computes the same vertices from the kicks, and the game reads
// neither VU1 memory nor anything a program sets (the runtime reports it if it ever does). VIF1 is still interpreted
// on the VU1 thread (registers, MARK, unpacks, PATH2) and PATH2 / PATH3 still pass the GIF thread and the front end.
//
// RC_VK_GS=on keeps the emulated GS (its picture on F7, RC_VK_SHOT_DIR's pairs); so do RC_FRAME_RECORD (the exact
// record needs the software GS; RC_VK_GS=off turns it off all the same, for a plain record) and
// RC_VK_GS_PICTURE=always. If the native renderer cannot be made, revert() gives the emulated GS and VU1 back before
// the game starts.
#pragma once

namespace rc::gsoff
{
    // From vk_host's static initializer, once RC_VK_PICTURE=native is known: installs the backend factory unless the
    // environment keeps the emulated GS. True when the emulated GS is off.
    bool installFromEnvironment();
    // The emulated GS draws nothing now.
    bool active();
    // The default backend from the next GS call on (the native renderer failed to start). Call before the game runs.
    void revert();
}
