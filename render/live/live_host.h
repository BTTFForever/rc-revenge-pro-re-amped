#pragma once

// The vk host's side of live 2D (renderer plan P1 step 7 batch 5; live2d.h). platform/vk_host.cpp calls these; the
// header names nothing but the RHI.
//
//   RC_VK_PICTURE=native   (with RC_RENDERER=vk) present the native picture: the frame reader on the EE thread, the cycle's
//                          list (uploads, the clear, K2, K1) drawn through Gs2dVk, target[DISPFB2.FBP] presented (step 8
//                          batch 4: the whole picture). F7 toggles to the emulated GS picture and back (the window title
//                          says which). Unset or "gs": the emulated GS picture as before, and nothing of this runs.
//   RC_VK_BLEND=ff|read    the fractional blends by fixed function (divergence D-2D-1) or by the local read; default
//                          the read where the device has it (Gs2dVk::kBlendAuto)
//   RC_VK_SHOT_DIR=<dir>   with RC_VK_SHOT_AT=<cycle>[,<cycle>...]: the native picture of the first presented cycle at or
//                          after each, read back, as <dir>/native_<cycle>.png and .rgba (640 x lines, RGBA as stored), and
//                          the emulated GS picture handed to the same present as gs_<cycle>.png and .rgba (its own size)
//   RC_VK_NATIVE_REPORT=<n> a reader line every n display cycles and a presenter line every n frames with lists (GPU time,
//                          K2's GPU time a VIF1 kick; default 600; 0 none)
//   RC_VK_READER=fast      (P2 step 9) the fast reader (the same lists as the strict one; check (e))
//   RC_VK_READER_THREAD=0  (P2 step 9 batch 6) the reader on the EE thread, as in P1; default: on its own thread behind a
//                          KickQueue (render/live/kick_queue.h; the EE thread waits when it is more than two cycles behind)
//   RC_VK_READER_VIEWS=0   (batch 6) the fast reader without its TOPS views (FrameReader::Options::views), to time them
//   RC_FRAME_RECORD_DRAWLISTS=1 (with RC_FRAME_RECORD) each recorded cycle's list into the dump as DLST (the live check;
//                          with the reader thread the chunk follows its cycle by up to a few cycles)
//   RC_VK_PRESENT_FILTER=nearest  (vk_host) the native picture sampled nearest instead of linear when presented
//   RC_VK_RESOLUTION=native|window  (Vulkan R4, NOTES "Vulkan R4: picture features") native: the exact picture, 640 x 240
//                          (256 in Europe) as the PS2 draws it, shown scaled; no anti-aliasing or texture filter option
//                          applies. window (the default): the enhanced picture, the same lists drawn at the picture's
//                          size in the window (the GL path's render request; PS2X_GS_HW_TARGET=<w>x<h> asks for another
//                          size), with the Anti-aliasing and the texture filter settings as on the GL path.

#include "../gs2d/stereo.h"
#include "rhi.h"

#include <cstdint>
#include <string>

namespace rc::live
{
    // From a static initializer (vk_host's, when RC_RENDERER=vk): RC_VK_PICTURE=native makes the reader and adds it to
    // the capture's live consumers. True when native is on.
    // (Vulkan as the default, 2026-12-10) fullNativeByDefault: the renderer was not named by RC_RENDERER (the default or
    // settings.ini), so an unset RC_VK_PICTURE means native and an unset RC_VK_READER fast (the full native picture);
    // with RC_RENDERER=vk each keeps its old default (gs, strict), so test scripts mean what they meant.
    bool installFromEnvironment(bool fullNativeByDefault = false);
    bool nativeEnabled();
    // (Vulkan as the default) Undoes installFromEnvironment before the runtime runs (the host could not start and the run
    // falls back to OpenGL): the reader leaves the capture's consumers, its thread ends, nativeEnabled() is false.
    void uninstall();

    // After rhi_init (the window's device). False (and why) when Gs2dVk cannot run here; the host then shows the GS picture.
    bool createGpu(std::string *why);
    void destroyGpu();

    struct HostView
    {
        RhiTexture texture{};
        RhiTexture right{}; // (VR_DESIGN.md) the right eye's picture (texture is the left one's), or none
        uint32_t width = 0, height = 0, texHeight = 0; // rows [0, height) of a texHeight-row texture, 640 wide
        uint64_t cycle = 0; // the display cycle of the picture (Vulkan R1: the host loop's repeated-picture count)
        bool valid = false;
        // (Vulkan R4) The enhanced picture: the texture is texWidth x texHeight host pixels, the picture its top left
        // pictureWidth x pictureHeight (not whole numbers). The exact picture: 640 x 256, the picture 640 x height.
        uint32_t texWidth = 0;
        float pictureWidth = 0.0f, pictureHeight = 0.0f;
        // (Vulkan as the default: the slow-GPU guard) The GPU time of the frame slot recycled this frame, when it had lists
        // with timestamps: its lists' time in ms (gpuLists of them) and the host's own pass into the window.
        bool gpuFresh = false;
        double gpuListsMs = 0.0, gpuPresentMs = 0.0;
        uint32_t gpuLists = 0;
    };
    // (Vulkan R4) What the window asks of the enhanced picture this frame: the whole picture's size in pixels (the
    // picture's place in the window plus the overscan crop), the supersampling factor per axis (anti-aliasing 2x: 1.41421,
    // 4x: 2, else 1) and the texture filter options (ps2_display_options.h values).
    struct HostRequest
    {
        uint32_t width = 0, height = 0;
        float supersample = 1.0f;
        int overlayFilter = 0, worldFilter = 0;
        const rc::rd::Stereo *stereo = nullptr; // (VR_DESIGN.md) lists with 3D drawn once an eye
    };
    // The enhanced picture is on (RC_VK_RESOLUTION is not native).
    bool enhanced();
    // The frame slot's timestamps around the host's own pass (the picture into the window), for the presenter's report.
    uint32_t presentStamp();
    // In the host's frame, after rhi_wait_frame: everything published since the last frame recorded into cl.
    HostView recordFrame(RhiCommandList cl, const HostRequest *request = nullptr);
    // After the frame's present: screenshots that came due (RC_VK_SHOT_*); the emulated GS picture of the same present beside
    // them when given.
    void afterPresent(const uint8_t *gsPixels = nullptr, uint32_t gsWidth = 0, uint32_t gsHeight = 0);
    // A screenshot pair (RC_VK_SHOT_*) is waiting for the emulated GS picture.
    bool shotPending();
    // The closing report (reader and presenter figures).
    void report();
}
