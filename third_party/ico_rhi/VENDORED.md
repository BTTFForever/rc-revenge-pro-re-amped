# ico_rhi: ico-pc's render hardware interface (Vulkan backend)

- Upstream: https://github.com/nathanialf/ico-pc (MIT, see `LICENSE`, copied from the repository root unchanged)
- Commit: `4e62244959841c9ff87f4cb2b8968f0499fd7865` (2026-11-09)
- Upstream folder: `port/rhi/`. Documentation upstream: `docs/port/RHI.md`.
- Vendored 2026-11-19 for the native Vulkan renderer (`RENDERER_PLAN.md`, P0 step 2).

## What was taken

25 files, 16,614 lines, byte-identical to upstream at that commit, at the same relative paths (so the `../rhi.h`
style includes resolve unchanged):

| here | upstream `port/rhi/` |
|---|---|
| `rhi.h` | the interface (C, `extern "C"` guarded) |
| `rhi_native.h` | native handles for external compute (the Vulkan backend includes it) |
| `rhi_backend.c`, `rhi_backend.h`, `rhi_backend_names.h` | the dispatcher: `rhi.h` entry points forwarded to the selected backend |
| `rhi_pipeline_pool.h`, `rhi_bind_cache.c/.h`, `rhi_adapter.c/.h`, `rhi_driver_version.c/.h` | helpers the Vulkan backend links |
| `vk/` (12 files) | the Vulkan backend: `rhi_vk.h`, `vk_cmd.c`, `vk_device.c`, `vk_enums.h`, `vk_internal.h`, `vk_memory.c`, `vk_native.c`, `vk_pipeline.c`, `vk_present_mode.c`, `vk_renderpass.c`, `vk_resource.c`, `vk_swapchain.c`, `vk_sync.c` |

Left out: the D3D12 (`d3d12/`), Direct3D 11 (`d3d11/`) and OpenGL (`gl/`) backends, AMD FidelityFX glue (`ffx/`),
the Android surface (`vk/vk_surface_android.c`), upstream's tests (`test/`, which need ico-pc's DXC-built shader
headers and its thread library) and upstream's `CMakeLists.txt` (it builds every backend and finds its dependencies
under ico-pc's `tools/toolchain/deps`).

## Local changes

- **Source files:** every `.c`/`.h` file is upstream's but for the edits below. Keep it that way where possible; if one
  must change, mark the edit with an `RC:` comment and list it here.
  - **`shaderFloat64` (2026-11-20, `RENDERER_2D_DESIGN.md` decision U2, renderer P1 step 7 batch 2):** the device is
    created with Vulkan's `shaderFloat64` feature where the physical device offers it, and `RhiLimits.shaderFloat64`
    reports it (the 2D shader, `render/gs2d/gs2d.frag`, computes the software GS's interpolation weights in doubles).
    `rhi.h`: the field at the end of `RhiLimits`; `vk/vk_internal.h`: `g_vkr.shaderFloat64`; `vk/vk_device.c`: set
    from the features next to `vertexStores`, passed in `VkPhysicalDeviceFeatures2.features`, copied in
    `vkr_fill_limits`. Each line is marked `RC:`. Nothing else changes: a shader without 64-bit arithmetic is
    unaffected by the feature being on.
  - **`rhi_prefer_fifo_relaxed` (2026-12-08, Vulkan R1: the game's adaptive V-Sync):** with vsync on, a swapchain
    (re)creation presents `VK_PRESENT_MODE_FIFO_RELAXED_KHR` instead of FIFO where the surface offers it (not with the
    FIFO fallback). `rhi.h` (the declaration after `rhi_present_mailbox`), `rhi_backend.h` (the table entry after
    `prefer_mailbox`), `rhi_backend_names.h`, `rhi_backend.c` (the forwarder), `vk/vk_swapchain.c` (`s_preferRelaxed`,
    the choice after `vkr_choose_present_mode`, the setter); each marked `RC`.
  - **`depthClamp` (2026-12-09, Vulkan R4: the enhanced 2D picture):** the device is created with Vulkan's
    `depthClamp` feature where offered, `RhiLimits.depthClamp` reports it, and a pipeline made with
    `RhiPipelineDesc.depthClamp` clamps a fragment's depth to the viewport's range instead of clipping at the near and
    far planes (`render/gs2d`: the GPU interpolates the GS Z, and a Z beyond 24 bits saturates per pixel as the
    software GS's does). `rhi.h` (the two fields, each at the end of its struct), `vk/vk_internal.h`
    (`g_vkr.depthClamp`), `vk/vk_device.c` (set from the features, passed in `VkPhysicalDeviceFeatures2.features`,
    copied in `vkr_fill_limits`), `vk/vk_pipeline.c` (`depthClampEnable`); each marked `RC:`. A pipeline without the
    field set is unchanged.
  - **`rhi_frame_number` (2026-12-19, 0.5: textures used again):** the number of the frame `rhi_wait_frame` last started,
    so that `render/gs2d` knows when the frames that may read a replaced texture are done. `rhi.h` (after
    `rhi_frame_slot`), `vk/vk_cmd.c`; marked `RC:`. Not in the dispatcher's table: the backend's own function.
  - **`rhi_vk_set_makers` (2026-12-30, experimental VR):** the instance, the choice of the physical device and the device can
    be a headset runtime's (OpenXR's `XR_KHR_vulkan_enable2`; `platform/xr.cpp`). `vk/rhi_vk.h`, `vk/vk_device.c`; marked
    `RC:`. Not set, nothing changes.
- **`CMakeLists.txt`: written for RC** (not upstream's). Two static C libraries as upstream's `ico_rhi_vulkan` and
  `ico_rhi`: `rc_ico_rhi_vulkan` (the backend, compiled with `RHI_BACKEND_PREFIX=vk`, `VK_NO_PROTOTYPES`,
  `ICO_RHI_HAVE_SDL=1`, and `ICO_RHI_DEBUG_DEFAULT=1` in Debug builds, as upstream) and `rc_ico_rhi` (the dispatcher,
  `ICO_RHI_HAVE_VK=1` only, so Vulkan is the only backend in the table). Compile options are upstream's semantic set
  (`-fno-strict-aliasing -fwrapv -ffp-contract=off -fno-fast-math`) and its warnings without `-Werror`.
- **Dependencies, found differently from upstream:**
  - Vulkan-Headers `v1.4.363` and volk `vulkan-sdk-1.4.363.0`: FetchContent (sources only; `volk.c` is compiled into
    the backend as upstream does), the same pins as `third_party/port_engine`. An including project can pass
    `RC_VULKAN_INCLUDE_DIR` / `RC_VOLK_DIR` instead, and `RC_VOLK_TARGET` to link a volk library it already builds
    instead of compiling `volk.c` (the game passes port_engine's `volk::volk`, so the program has one volk; added
    2026-11-19 for `RC_RENDERER=vk`).
  - SDL3: the system's (`find_package(SDL3 CONFIG)`, e.g. pacman `sdl3`), else FetchContent of `RC_SDL3_TAG`
    (default `release-3.4.20`); `RC_RHI_FETCH_SDL3=ON` forces the source build.
  - The backend loads `libvulkan` at run time through volk; nothing links a Vulkan library.

## Things to know when using it

- **Clip space is y-up** (D3D convention): `rhi_cmd_set_viewport` sets a negative-height Vulkan viewport
  (`vk/vk_cmd.c`). GLSL written for OpenGL's y-up clip space draws the right way up; GLSL written for Vulkan's y-down
  convention comes out upside down.
- **Binding model** (`rhi.h`, "bind groups"): descriptor set = bind group (0 per-frame, 1 per-draw, 2 textures and
  samplers); binding = slot + 0 for uniform buffers, + 16 for textures, + 32 for samplers, + 48 for storage writes
  (upstream's DXC `-fvk-*-shift` flags). In GLSL: texture slot 1 of group 2 is `layout(set = 2, binding = 17)`,
  sampler slot 1 is `binding = 33`. Shaders are SPIR-V blobs passed to `rhi_create_shader`; RC compiles GLSL with
  `glslangValidator` (no DXC).
- **Validation:** `RhiDeviceDesc.debugLayers` (or `ICO_VK_VALIDATION=1`, or a Debug build) enables
  `VK_LAYER_KHRONOS_validation` if the loader finds it; messages go to stderr as `rhi_vk validation error:` /
  `rhi_vk validation warning:`; `rhi_vk_validation_error_count()` (`vk/rhi_vk.h`) counts the errors.
- **Device choice:** the highest-scoring device (discrete over integrated); `ICO_VK_DEVICE=<index or name part>`
  forces one. The chosen device is logged as `rhi_vk: <name> (Vulkan ...; device <vendor>:<id>; driver ...)`.
- Many `ICO_VK_*` environment switches (fake limits, fallbacks) are documented in upstream's `docs/port/RHI.md`.

## Updating

Copy the same files from a newer ico-pc `port/rhi/`, re-check that nothing new outside this list is included
(`grep '#include' *.c *.h vk/*`), update the commit above, and rebuild and run `tools/rhi_triangle/run.sh`.
