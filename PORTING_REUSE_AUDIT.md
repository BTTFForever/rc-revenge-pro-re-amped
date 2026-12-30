# Porting reuse audit: what RC Revenge Pro: Re-Amped can give the next PS2 port

Status: read-only study (2026-12-10, Opus). Nothing was built or run for it. Based on the committed tree at
`14c263d` plus the uncommitted work visible in the tree at the time. Two agents were working in parallel:
**the host IOP mode (batch I1)** (uncommitted: `IopSubsystem::setHostMode`, `RPC.cpp` unknown-SID failure,
`ps2_save_state.cpp`, debug panel, `rcInstallHostIopModules`'s `setIopHostMode`) and **Quit Game**
(uncommitted: `rc_enhance_menu.cpp`, `rc_settings.*`, `ps2_display_options.h` `requestQuit`). Claims about those
areas are marked *in flux*.

Classes used below:
- **generic**: works for any PS2 game as it is (Sony SDK libraries, PS2 hardware, host platform).
- **adaptable**: the method and most of the code carry over; some parts name this game.
- **game-specific**: only the method carries over.

Sizes for splitting out: **S** a few hours, **M** a day or two, **L** several days.

## 0. Summary

The project is three layers stacked on PS2Recomp:

1. **The vendored runtime** (`third_party/ps2recomp`, GPL-3.0, LightVelox's SotC fork at `d06a4ab`), with about
   15,000 lines of local change marked `RC:` (`git diff e091bb1 -- third_party/ps2recomp`). Most of it is generic
   host work (SDL3 gamepads, bindings, padfx, Steam Controller speaker, DXGI present, pacing, libmc hardening, pad
   and card traces, frame-record hooks, the GL render-target backend's scaling/AA/filters, the host platform hooks,
   the host sound seam, the host IOP mode). A handful of RC constants leak into it (section 11.1).
2. **Host libraries in the fork** (`platform/`, `render/`, `audio/`, `launcher/`): no guest symbol is referenced
   (`grep sym::` finds none), but the renderer's VU1 stage and the sound drivers are written for this game's
   microprograms and IRX.
3. **The game** (`decomp/`, `overrides/`, `config*.toml`, `vu1/`): the decompilation, the enhancements, the settings
   and menus. The decomp *method* (`rc_guest.h`, `rc_decomp.h`, oracle, tools) is generic; its tools assume an ELF
   with stabs debug data, which RC happens to ship and most retail games do not.

The biggest reusable assets, by value:
- the **decomp harness** (`rc_guest.h`, `rc_decomp.h/.cpp`, `RC_SHADOW`, the oracle): it is what made 1,730 functions
  native with bit-exact proof;
- the **frame record** (`ps2_capture_hooks.h`, `render/record`, `rc_replay`): a generic PS2 graphics recorder and
  replayer with an emulated machine for verification;
- the **2D GS-to-Vulkan path** (`render/gs2d`, `render/tex`, `ico_rhi`) and the **Vulkan host** (`platform/vk_host.cpp`);
- the **host platform pieces in the runtime** (input, gamepads, padfx, libpad/libmc stubs, pacing, DXGI);
- **Spu2Mixer** and the **host sound seam** (`host_sound.h`), with SdrdrvHost as a partial Sony libsd/sdrdrv host;
- the **playbook** of section 10 (trace, baseline, replace, prove).

## 1. Pads and memory card

| Part | Where | Class | Size |
|---|---|---|---|
| Host libpad stub | `third_party/ps2recomp/ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp`, `ps2_pad.cpp` | generic | S |
| Host libmc stub, hardening, faults, backups | `.../Kernel/Stubs/MemoryCard.cpp` (36 `RC:` marks) | generic | S |
| Pad/card traces | `.../include/runtime/ps2_io_trace.h`, `src/lib/ps2_io_trace.cpp`; hooks in Pad.cpp, MemoryCard.cpp | generic (one game hook) | S |
| Recording/replay, `.pad`, `PS2X_PAD_*` | `.../src/lib/ps2_host_input.cpp` (PadRecordLine, padReplay, `PS2X_PAD_RECORD/REPLAY/REPLAY_EXACT/SCRIPT/LIVE`) | adaptable | M |
| Bindings, two players | `.../include/runtime/ps2_input_bindings.h`, `ps2_host_input.cpp` | adaptable | M |
| Trace diff, card tree | `tools/pad_trace_diff.py`, `tools/card_tree.py` | generic (`T` lines RC-flavoured) | S |
| Game hooks | `decomp/src/input.cpp` (calls `ps2_io_trace::beginLogicFrame`/`padState` from InputSnapshot), `config.toml` stub list | game-specific | - |

How it works: `config.toml` maps every libpad entry (`scePadInit@0x001C64F0` ... `scePadGetModVersion`, 28) and
every libmc entry (`sceMcInit@0x001CA980` ... `sceMcGetEntSpace`, plus `mce*` helpers) to the runtime's host stubs,
so pads and card never reach the IOP (PADS_CARD_DESIGN.md section 0). That is the key finding for the next port: **do
the same from day one**; PADMAN/MCMAN/SIO2MAN then only need to be answered as loaded.

RC dependencies:
- `.pad` v2 lines (`epoch frame buttons lx ly rx ry [port [accelerate brake]]`) carry the analog throttle, an RC
  enhancement (`ps2_input_bindings::AnalogAccelerate/AnalogBrake`, `throttle()`). The **epoch** is advanced by the
  game at "points where time taken varies" (finished level load): a game hook in `overrides/rc_revenge_pro_overrides.cpp`
  (`setInputFrameCounter(&g_inputClock)`, `mainGameLevelInit`).
- The pad trace's `F`/`S` lines need the game's logic-frame point (`beginLogicFrame` from `InputSnapshot`) and the
  game's key/analog/pressure buffers (`padState`). The `T` throttle lines are RC-only.
- Card: root folders `mc0`/`mc1` beside the ELF folder (`getMcRootPath`, from `PS2Runtime::IoPaths`); the RC-specific
  part is only where the launcher and `tools/play.ps1` put them (`%LOCALAPPDATA%\rc-revenge-pro\<usa|eu>\game\`).
  Temp/backup names `.rctmp`/`.rcbak` are RC-branded but harmless; `_pcsx2_*` index files are hidden (generic).
- `RC_CARD_FAULT` (full, none/pull, readfail, writefail, new) and `RC_PAD_TRACE`/`RC_CARD_TRACE` use the `RC_` prefix.

To split out: rename the env prefix to `PS2X_`, make the throttle an optional "extra analog axes" block in the
`.pad` format (count in a header line), make the epoch/logic-frame hooks a documented two-call API
(`ps2_io_trace::beginLogicFrame`, `ps2_host_input::setInputFrameCounter`). Upstream candidates as they are.

## 2. The IOP: host modules and host IOP mode *(in flux)*

| Part | Where | Class | Size |
|---|---|---|---|
| Host modules (`setHostModules`, HLE ids) | `ps2xIOP/src/iop_subsystem.cpp`, `iop_subsystem.h`; `PS2Runtime::setIopHostModules` | generic | S |
| Host IOP mode (`setHostMode`, unknown SID fails) | same files, `iop_types.h` (`RpcReply::failed`, `DebugSnapshot::hostMode`), `RPC.cpp`, `ps2_runtime.cpp`, `ps2_save_state.cpp`, `ps2_debug_panel.cpp` | generic | M (wait for I1) |
| Host sound seam | `ps2xIOP/include/ps2x/iop/host_sound.h` (`HostSound`: `replacesModule`, `servesSid`, `rpc`; `g_spu2Silent`) | generic | S |
| Exit report, `RC_IOP_PROFILE` | `iop_subsystem.cpp` `statsReport`, `iop_emulator.cpp` | generic | S |
| Which modules | `overrides/rc_revenge_pro_overrides.cpp` `rcInstallHostIopModules` (`{"sio2man","padman","mcman","mcserv"}`), `overrides/rc_audio_native.cpp` (LIBSD, SDRDRV, MUSICIRX) | game-specific list | - |

Committed: host modules (batch PC2, `fb75e99`). Uncommitted at the time of writing: the whole host mode (I1). The
design (PADS_CARD_DESIGN.md 4.2) is generic: IOP RAM kept as a plain 2 MB block with the same allocator, SIF DMA and
RPC routed to HLE services, every module load an HLE id, `runEeCycles` a no-op, an unbound SID logged once and failed.

RC leaks in the IOP code: `iop_memory.h` heap base `0xA0000` ("set for this game's modules and sound banks");
`audio_trace.h` names SIDs `0x80000701`/`0x12345` (`soundSid`) and MUSICIRX's `IRXTrace` at `0x46a00 + 0x820`;
`RPC.cpp` special-cases sdrdrv ProcBatch (`sid == 0x80000701u && (rpcNum & 0xfff0u) == 0x80b0u`); `iop_emulator.cpp`
formats MUSICIRX's IRXTrace. To split out: a per-game `IopProfile` (heap base, host module keys, traced SIDs and their
"IOP memory named by the call" decoders, IRX trace hook addresses). Size M.

## 3. Native sound

| Part | Where | Class | Size |
|---|---|---|---|
| Spu2Mixer (SPU2 voices, ADSR, interpolation, mix, event queue, taps) | `audio/spu2_mixer.{h,cpp}` (copied from `ps2xIOP/src/emulator/devices/iop_spu2.cpp`) | generic | S |
| NativeSound (SDL3 pull, lock, burst wait, bound, device loss, worker clock) | `audio/native_sound.{h,cpp}` | adaptable | M |
| SdrdrvHost (Sony libsd + sdrdrv "sdr driver 1.4.0" on SID 0x80000701) | `audio/sdrdrv_host.{h,cpp}` | adaptable (partial SDK) | M |
| MusicHost (MUSICIRX, XA2 streams, ring refill), MusicDisc | `audio/music_host.*`, `audio/music_disc.*` | game-specific | - |
| Shadows (live compare vs emulated IRX) | `audio/sdrdrv_shadow.*`, `audio/music_shadow.*`, `overrides/rc_audio_shadow.cpp` | adaptable | M |
| Wiring | `overrides/rc_audio_native.cpp` | game-specific | - |
| Trace and tools | `ps2xIOP/src/audio_trace.cpp`, `tools/rc_audio_replay/*.cpp`, `tools/audio_trace.py`, `tools/audio_compare.py`, `tools/audio_latency/` (WASAPI loopback), `decomp/rc_audio_mark.*` | adaptable | S-M |
| Runtime hooks | `ps2_audio.cpp` (`setHostOutput`, `armMark`, sid check at line 480) | generic but SID hard-coded | S |

Spu2Mixer is the gem: a hardware model, driven by register writes and transfers stamped in samples, independent of
the IOP. Any game whose sound ends at the SPU2 can use it. It is GPL (derived from IopSpu2).

SdrdrvHost implements the Sony sound-data RPC driver, but only the subset RC uses: no block transfers/AutoDMA, IRQ
callbacks, GetCoreAttr, pitch/note conversions, ProcBatchEx, reverb modes other than off/room
(`sdrdrv_host.h` "Not here"). Unsupported calls are counted (`unsupported()`), which makes it safe to try on another
game: the counter says what is missing. A game that uses libsd through `sceSdRemote` gets far; one with its own
sound IRX (most big titles) needs its own host, like MusicHost.

NativeSound's RC parts: it owns one SdrdrvHost and one MusicHost and routes `0x80000701`/`0x12345`; voice 23's NAX
feeds MusicHost's refill trigger; `gameClock()` is the vblank. To split: a `HostDriver` interface
(`servesSid`, `rpc`, `service(mixer)` after each render chunk), NativeSound holding a list of them. Size M.

Method that carries over regardless: write the host driver from the IRX's R3000 code, check it RPC by RPC against
the emulated IRX on recorded traces (`RC_AUDIO_TRACE` -> `rc_*_replay`) and live (`RC_AUDIO_SHADOW`), with
planted-fault builds (`rc_audio_faults`, `RC_AUDIO_FAULTS=1`) to prove the checks bite.

## 4. Movies

| Part | Where | Class |
|---|---|---|
| libmpeg/IPU stubs decoding with FFmpeg's MPEG-2 decoder | `ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`, `IPU.cpp`; `PS2X_ENABLE_FFMPEG`, `PS2X_FFMPEG_STATIC` in `ps2xRuntime/CMakeLists.txt` | generic (upstream) |
| Minimal static FFmpeg build | `tools/release/ffmpeg-windows.sh` (7.1.1, signature-checked, `--disable-everything --enable-decoder=mpeg2video --enable-parser=mpegvideo`) | generic |
| Fixes for whole-file movies | `overrides/rc_revenge_pro_overrides.cpp` `mpegAddBsInChunks`, `mpegIsEnd`, `mpegGetPicture` | adaptable |

RC passes whole `.M2V` files to `sceMpegAddBs`; the stub's sequence-header search buffer shrinks past 2 MB and
`sceMpegIsEnd` only knows CD-streamed movies. These are runtime bugs, patched per game in the overrides. Move them into
`MPEG.cpp` (feed in chunks internally; end-of-stream for buffer-fed movies). Size S. The movie *field rate* fix for
PAL (`fieldRate` in `EeScheduler.cpp`, `CD.cpp`, `MPEG.cpp`) is already generic. PSS audio is not covered here.

## 5. The renderer

### 5.1 Map and classes

| Part | Where | Class | Depends on RC VU1 / draw structure? |
|---|---|---|---|
| GS frontend, CPU backend, survey | `ps2xRuntime/src/lib/gs/*` (`gs_frontend.cpp` GIF tag across DMA, latch fixes; `gs_survey.cpp` `RC_GS_SURVEY`) | generic | no |
| GL render-target backend + scaling, AA, filters | `gs/gpu/gs_hw_backend.cpp` (+4,565 lines; God of War's, then RC's window-based resolution, FXAA/SSAA, `setTextureFilters`), `gs_texture_store.*`, `ps2_display_options.h` | adaptable | overlay marker: the game writes Q = `0x3f800001` (`decomp/src/hud.cpp`, `sprite.cpp`) |
| Track batch GS escape | `include/runtime/gs/gs_track_batch.h` (reg 0x7E) | game-specific in the runtime | yes (track shader, car textures) |
| gs_off (GS backend that drops draws, VU1 off) | `platform/gs_off.{h,cpp}`, `ps2_host_platform::g_vu1ProgramsOff` | generic | no |
| Vulkan host (SDL3 window, swapchain, present, input in raylib codes, fallback to GL) | `platform/vk_host.cpp`, `present*.frag/vert` | generic (some RC_ switches) | no |
| RHI | `third_party/ico_rhi` (MIT, ico-pc, 2 `RC:` edits: `shaderFloat64`, `rhi_prefer_fifo_relaxed`) | generic | no |
| Frame record (hooks, page shadow, chain walk, writer/reader, `.rcfr`) | `ps2xRuntime/include/ps2_capture_hooks.h`, `render/record/*` | generic (triggers adaptable) | no |
| Side tags | `render/gfx/tags.*` | generic mechanism; tags placed in RC native code | - |
| GS memory, layout, texture shadow and cache, decode | `render/tex/*` | generic | assumes texture writes are PATH3 only |
| Frame blit (pictures from uploads + DISPFB2) | `render/blit/*` | adaptable | CT32, DISPFB2 only |
| Gif2dReader, GsState/plan/model/cover, Gs2dVk | `render/gs2d/*`, shaders `gs2d*.frag/vert` | adaptable | targets fixed at 640x256, FBP 0x0 / 0x50 (`Gs2dVk::kWidth/kHeight`) |
| VIF1 reader | `render/vif/vif1_reader.*` | adaptable | runs `decomp/vu1` references; eight VIF codes |
| VU1 program table | `render/vif/vu1_programs.*` | game-specific | yes: six programs by FNV hash |
| VU1 C++ references | `decomp/vu1/*_shape.cpp`, `vu_shape.*`, `vu_lean.h`, `vu1_check.cpp` | game-specific | yes |
| Fast paths, shape workers | `render/shape/fast_*`, `render/vif/fast_pool.*` | game-specific | yes: TRdr/Env/TERdr/Skin families |
| Frame reader | `render/frame/frame_reader.*` | adaptable | K1/K2 split by channel |
| Live presenter, reader thread (KickQueue), stale-list dropping | `render/live/live2d.*`, `kick_queue.*`, `live_host.*` | adaptable | through FrameReader only |
| GPU guard | `platform/gpu_guard.h` (header only) | generic | no |
| GL track shader (old path) | `decomp/vu1/track_draw.cpp`, `decomp/shaders/trdr_shape.vert` | game-specific | yes |
| port_engine Vulkan GS (experimental, `PS2X_GS_VK=1`) | `third_party/port_engine` | generic, unused | no |

### 5.2 What depends on this game's VU1 microprograms or draw structure

- **VU1**: everything from `Vif1Reader::run` down. The reader recognises a program by the FNV-1a hash of micro memory
  (`vu1Program`, six entries, `kVu1ProgramCount = 6`), knows its entry points (`isEntry`, `isDirectEntry`: e.g.
  `kTrdr` direct at `0x2050`) and runs `rc::vu1::run(program, io)` / `rc::vu1l::run`. The references are hand
  transcriptions of RC's microcode; the fast paths are SSE transcriptions of their common paths; `notReproduced` lane
  masks were measured on RC dumps. A new game needs its own `vu1_programs` table, references and (optionally) fast
  paths. **What carries over is the frame**: `Io` (VU data memory, VF registers, XGKICK sink), the `Path1Sink`, the
  poisoning of unreproduced lanes, the lean build (`RC_VU1_LEAN`, FTZ/DAZ), the check (a)/(b)/(c)/(e) harness.
- **Draw structure**: RC draws everything through two kicks per display cycle (K1 = 2D GIF buffer on channel 2,
  K2 = VIF1 chain on channel 1), two 640x256 CT32 buffers at FBP 0x0 and 0x50, texture uploads on PATH3 only, the
  3D of frame N-1 under the 2D of frame N, and pictures without draws only from uploads (logos, movies, splash).
  `Gs2dVk` (fixed target size and FBPs), `FrameBlit`, `TexShadow` and `Gif2dReader::Options::frameUploads` are
  built on these facts (stated in their headers). A game that renders to textures, reads back, uses PATH2, or more
  framebuffers needs a general target allocator in Gs2dVk (targets keyed by FBP/PSM/size) and a full VIF decoder.
- **Not RC-dependent**: the GS pipeline semantics in `gs_plan.h`/`gs_model.h`/`gs2d.frag` (texture function, alpha
  test, Z, blend incl. the exact blend by local read, `gs_cover` barrier rule), texture decode, the chain walker, the
  frame record format and the emulated-machine replay (`tools/rc_replay/emu.cpp`).

### 5.3 To split out
1. **`ps2gs-vk` library** (adaptable -> generic): `render/tex`, `render/gs2d` (with a target table replacing
   `kWidth/kHeight` and the two FBPs), `render/record`, `render/blit`, `render/live` presenter with a
   `ListSource` interface. Size L.
2. **VU1 plug-in interface**: `struct Vu1Program { hash, length, entries, run(Io&), runLean(Io&), fast? }` registered by
   the game; `vif1_reader` takes a registry instead of `rc::vu1`. Size M.
3. **Per-game enhancement hooks**: overlay marker value (Q bits), HUD/world filter classes. Size S.
4. Move the `gs_track_batch.h` escape out of the runtime into a "GS escape register" registry. Size S.

Enhanced picture (Vulkan R4): `Gs2dVk::Options::scaled` (GS2D_SCALED shader builds), render request from
`ps2_host_display::layoutPicture`, `present_native.frag` (FXAA, SS resolve), `RC_VK_RESOLUTION`; guard steps
AA 4x -> 2x -> FXAA -> off, then scale 1 -> 0.75 -> 0.5 (`gpu_guard.h`). Generic once targets are general.
Stale-list dropping (`live2d.h` `Options::dropSuperseded`): only TEXTURE commands of a list a later list of the
same frame wholly redraws: generic logic.

## 6. Host platform layer

| Part | Where | Class | Size |
|---|---|---|---|
| Host platform hooks (window/input/present seam) | `ps2xRuntime/include/ps2_host_platform.h` | generic | S |
| SDL3 gamepads (4 slots, hot-plug, rumble), Steam Controller lizard mode | `src/lib/ps2_host_gamepad.{h,cpp}` | generic | S |
| Bindings, devices, prompts device | `include/runtime/ps2_input_bindings.h`, `ps2_host_input.cpp` | adaptable (throttle controls) | M |
| Controller effects, runtime side (light bar, rumble merge) | `include/runtime/ps2_padfx.h`, `src/lib/ps2_host_padfx.cpp` | generic | S |
| Steam Controller speaker | `include/runtime/ps2_steamhap.h`, `src/lib/ps2_host_steamhap.cpp` | generic | S |
| Controller effects, game side (surfaces, menu ticks, speaker sounds) | `decomp/rc_padfx.*`, `decomp/rc_speaker.*` | game-specific | - |
| Settings file and menus | `decomp/rc_settings.{h,cpp}` (`%APPDATA%\rc-revenge-pro\settings.ini`), `decomp/rc_enhance_menu.cpp` *(in flux: Quit Game)* | adaptable / game-specific | M |
| Display options, pacing (field grid, VRR, present phase) | `include/runtime/ps2_display_options.h`, `ps2_runtime.cpp` (`PresentPacing`, line ~3058) | generic | S |
| DXGI flip-model present for the GL window | `include/ps2_dxgi_present.h`, `src/lib/ps2_dxgi_present.cpp` | generic | S |
| Discrete-GPU exports, launcher hand-off | `platform/win_gpu.cpp` | adaptable (exe names) | S |
| Window icon from the card icon | `platform/win_icon.cpp`, `decomp/rc_save_icon.*`, `rc_save_icon_draw.h` (PS2 icon decoder, .ico/.png writer, no deps) | adaptable | S |
| Logic tick vs draw passes | `decomp/rc_frame_tick.*` (`rc::frametick`) | adaptable (method) | - |
| Smooth motion blending | `decomp/rc_front_interp.*`, `RcInterpBeginDraw/EndDraw` in `decomp/src/gametask.cpp` | game-specific | - |
| Widescreen, HUD/menu scale, split screen | `decomp/rc_widescreen.*`, `rc_split.*` | game-specific (method adaptable) | - |

Notes:
- `rc_settings` is game code but most keys are generic (`aspect`, `fullscreen`, `antialias`, `hud_filter`,
  `texture_filter`, `vsync`, `vrr`, `audio_latency`, `audio_engine`, `iop`, `renderer`, bindings). Game keys:
  `race_fps`, `smooth_motion`, `hud`, `hud_scale`, `menu_scale`, `split`, `button_prompts`, cheats. Split into a
  generic `HostSettings` (in the host library, its own `[host]` section) and a game section. The menus stay per game
  (they are drawn by the game's own menu code, `amenu`).
- `rc::frametick` is the reusable idea: run the vblank faster than the video mode, mark one pass per video period as
  a logic tick, let the loops skip per-pass logic on the others, and blend. The gates are inside RC's loops.
- The Vulkan host sees input in **raylib codes** (`ps2_host_platform.h`), a historical choice so bindings mean the same
  in both windows. A clean kit would use SDL scancodes and drop raylib once GL is not needed.

## 7. The decompilation approach

| Part | Where | Class |
|---|---|---|
| Guest data model: `ptr32<T>`, `ee_float` (FPU_* macros), `ee_int128`, `guest_host`/`guest_addr`, scratchpad | `decomp/rc_guest.h` (113 lines; needs only `ps2_runtime_macros.h`, `ps2_memory.h`) | generic |
| Registration, `guest_call`, `guest_checkpoint`, `RC_DECOMP_FN[_BLOCKING][_SETUP]`, `RC_DIVERT_IF_CHANGED`, `RC_VERSION_VARIANT`, shadow compare, fuzz | `decomp/rc_decomp.{h,cpp}` | generic (needs generated `rc::fns`) |
| Runtime support | `EeScheduler.cpp` `callGuestFromNative`, `checkpointFromNative`, `freezeClock`; `g_ps2HardwareStoreHook`; fibers (`third_party/ico_platform`) | generic |
| Offline oracle | `decomp/oracle/rc_oracle.cpp`, `ram_dump.h`, `tools/oracle.sh`, `oracle_known.txt`; dumps from `RC_RAMDUMP`/`RC_RAMDUMP_FRAME` (overrides) | adaptable |
| Headers from debug data | `tools/stabs2c.py` (ECOFF `.mdebug` stabs -> `rc_types.h`, globals, per-file signatures, `symbols.json`) | generic **only if the ELF has stabs** |
| Address headers per version | `tools/gen_addrs.py`, `tools/rcelf.py` (`ELF_NAMES`), `.lit4` map | adaptable |
| Address hygiene | `tools/addr_convert.py` (report/check), `tools/addr_review.txt`, `tools/check_addr_mapping.py` | adaptable |
| Order and progress | `tools/decomp_order.py` (`TEXT_BASE, TEXT_OFFSET, GAME_END = 0x100000, 0x1000, 0x1B0430`), `tools/decomp_progress.py` (reads Ghidra's `pseudo_all.c`) | adaptable |
| Region diff | `tools/version_diff.py`, `tools/config_for_version.py`, `tools/function_map_from_elf.py`, `tools/asm_listing.py --diff`, `tools/asm_facts.py` | adaptable |
| VU1 listing/images | `tools/vu1dis.py`, `tools/make_vu1_images.py` | generic |
| Library code natively | `decomp/src/libm_float.cpp` (newlib float sin/cos), `inflate.cpp`, `infblock.cpp`, `infcodes.cpp`, `inffast.cpp`, `inftrees.cpp`, `infutil.cpp`, `zutil.cpp` (zlib 1.1.3), `zlib_fuzz.cpp`, `ee_math.h` | adaptable (same SDK/zlib version) |

How library functions are handled today: the Ghidra export classifies names into `stubs` (runtime handlers, e.g.
`memcpy`, `malloc`, `sceIpuInit`, all of libpad/libmc) and `untracked_stubs` (library-like, no handler) in
`config.toml`; everything else of the SDK stays **recompiled** (773 functions, TRUE_NATIVE_PLAN.md section 2), "the
policy of keeping GS/DMA libraries as original code" from the SotC fork. Only library code the game's natives call in
hot or comparable paths was decompiled (newlib float trig, zlib inflate). The plan is to stub what host layers make
dead rather than decompile it.

RC dependencies: `rc::fns`/`sym::`/`G()` come from generated per-version headers; `rc_decomp.cpp` is game-agnostic
apart from that (one `sym::` use); `rc_oracle.cpp` takes `--elf <SLUS_201.53>` and the level/menu/tedit dump names
(`tools/oracle.sh`). Fuzz setups (`decomp/src/*_fuzz.cpp`) are per game. `stabs2c.py` is the big caveat: **without
debug data there are no types or names**, and the decomp starts from Ghidra (ghidra-emotionengine-reloaded) instead;
the harness still works because it only needs addresses and sizes.

To split: rename `rc::` namespace pieces to `ps2n::`, move `rc_guest.h`, `rc_decomp.{h,cpp}` and the oracle driver to
a `ps2decomp` kit with `gen_addrs.py`/`addr_convert.py` parameterised by a `game.toml` (ELF names per region, text
base and end, non-blocking library regex). Size M.

## 8. Test and verification tools

| Tool | Where | Class |
|---|---|---|
| `rc_replay` consumers: stats, emu (headless runtime replays stores/kicks, `--verify` bit-exact), tex, blit, gif2d, vif, vk, live2d, lists (check (e)), dlst, surveys | `tools/rc_replay/*` (~15k lines) | adaptable: stats/emu/tex/blit/gif2d generic, vif/shape/lists RC |
| `.rcfr` format (RCFR, KEYF, CYCL, REFI, INDX, ENDF; zlib) | `render/record/format.h` (normative) | generic |
| Capture triggers | `render/record/capture.h` (`boot`, `cycle:`, `game:`, `level:`, `scene:`) | adaptable (`game:`/`level:` need the game's frame hook) |
| Checks (a)-(e) | RENDERER_3D_DESIGN.md 11: (a) VIF1/VU state at keyframes, (b) GIF bytes, (c) picture vs emulated GS, (d) chained replay, (e) fast reader's lists = strict reader's | method generic |
| Pad/card traces and diff | section 1 | generic |
| Audio | `rc_audio_replay`, `rc_sdrdrv_replay`, `rc_music_replay` (+ `_faults`), `audio_compare.py`, `audio_latency` | adaptable |
| Play/record/replay script | `tools/play.ps1` (record/replay `.pad`, card sandbox, session log) | adaptable (names, paths) |
| Virtual-pad driving | `PS2X_PAD_LIVE` (file of `<buttons> <hold> <gap> [port]`, `pad<n> <SDL button>`, `key`, `shot`, `quit`), `PS2X_SDL_VIRTUAL_PADS`, `PS2X_SDL_VIRTUAL_PAD_TYPE=ps4|xbox|steam|ps5` (docs/TESTING.md) | generic |
| Shots and flashes | `tools/shot_compare.py`, `PS2X_WATCH_RECT`/`tools/watch_flashes.py` | generic |
| Perf | `tools/perf_*.sh/py`, `tools/thread_cpu.py`, `tools/profile/` | adaptable |
| Fault builds | `rc_audio_faults`, `rc_replay --fault ...`, `RC_CARD_FAULT`, `RC_VK_TEST_FAIL`, `RC_VK_GPU_GUARD_TEST_SLOW` | method generic |

The virtual-pad approach is worth copying exactly: SDL3 virtual joysticks go through the whole real gamepad path
(mapping, rumble, LED, Steam HID), scripted from a file the test appends to while the game runs, with screenshots and
quit in the same stream. Every enhancement check in NOTES.md is built on it.

## 9. Build and packaging

| Part | Where | Class |
|---|---|---|
| CMake: runtime as subdirectories, unity build of recompiled code (`UNITY_BUILD_BATCH_SIZE 32`, `-O1`), decomp at `-O2 -fwrapv -fno-strict-aliasing`, `-ffp-contract=off -mavx2`, `-mno-ms-bitfields`, `--whole-archive` VU1 code, PGO (`RC_PGO`) | `CMakeLists.txt` | adaptable |
| Two regions: `RC_VERSION=usa|eu` -> `output/` or `output_eu/`, `decomp/generated/<version>`, `RC_VERSION_EU`, `RC_ELF_NAME` | `CMakeLists.txt` 55-72, `config.toml`, `config_eu.toml` | adaptable |
| Disc to build | `tools/setup.ps1`/`setup.sh` (iso_extract, SHA-1 check, recompiler, stabs2c, gen_addrs, make_vu1_images, vu1_recomp) | adaptable |
| Release | `tools/release/build.ps1` (both regions, static libstdc++/FFmpeg, DLL checks with objdump, zip + sha256) | adaptable |
| Launcher (disc picker, SHA-1 per release, data folders, Start menu shortcut) | `launcher/main.cpp` (release table at line 65), `launcher/disc_image.*` (bin/cue/iso reader, generic) | adaptable |
| Disc overrides | `overrides/rc_revenge_pro_overrides.cpp` (`indexIso`, `searchFileOnIso`, heap/stack layout, boot skips) | game-specific (indexIso generic) |

To split: a `game.cmake` with the game name, regions (ELF name, output dir, config, generated dir) and the list of
game source globs; the launcher's release table, title and folder name from the same file. Size M.

## 10. Method: a porting playbook

Order of work that this project converged on (TRUE_NATIVE_PLAN.md, RENDERER_PLAN.md, AUDIO_DESIGN.md,
PADS_CARD_DESIGN.md, REALTIME_PACING_DESIGN.md, NOTES.md), rearranged for a new game:

1. **Boot the recompiled game** with PS2Recomp. Fix runtime gaps in the runtime, marked `RC:` (or your tag), each with
   a NOTES entry. Overrides only for game facts (disc layout, heap, boot shortcuts).
2. **Host stubs for pads and card from the start** (config `stubs`), so the IOP's SIO2 modules sit idle. Add
   pad recording/replay and the virtual-pad driver before any other change: they are the regression corpus.
3. **Decomp harness**: generate headers (stabs if present, Ghidra otherwise), `ptr32`/`ee_float`, `RC_DECOMP_FN`,
   `RC_SHADOW` live compare, RAM dumps and the offline oracle. Leaf-first order (`decomp_order.py`). Each region built
   from the same source with symbolic addresses and an `addr_convert check` gate.
4. **Survey before designing**: GS survey (`RC_GS_SURVEY`), VIF/shape survey, audio trace, pad/card traces. Every
   design doc opens with "how it works today" measured, not assumed (PADS_CARD_DESIGN section 0 overturned its premise).
5. **Renderer, option C**: read the packets first (frame record -> reader -> Vulkan), native API later per path. Record
   kicks, prove the replay reproduces the emulated GS bit for bit, then each reader stage against it (checks a-e).
6. **Sound**: trace the RPCs and SPU2 traffic, host mixer from the emulator's model, host drivers per IRX checked RPC
   by RPC, then live with a switch back (`RC_AUDIO=emu`), then latency.
7. **IOP out**: host modules, then host IOP mode with an unknown-SID failure.
8. **PC features** on top: resolution, AA, filters, widescreen, frame rate (logic ticks + blending, then real-time
   presentation), controller effects, settings in the game's menus.
9. **True native** (the plan, not done here): SDK native, host kernel/disc/movies, native render API, then the data
   model (native pointers, plain floats), which ends bit-exact checking and therefore comes last.

The pattern for every piece: **trace, baseline, replace, prove it matches.**
- *Trace*: an env-switched, off-by-default trace at the boundary you will replace (one null-pointer test when off).
  Text, flushed per frame, stamped with logic frame and field.
- *Baseline*: record the trace (and `.pad`, `.rcfr`, card trees) on the reference path for a fixed scenario list,
  both regions. Two runs of the same script must already be identical; if not, fix determinism first.
- *Replace*: the new piece behind a switch that keeps the reference path (`RC_AUDIO=emu`, `RC_IOP=emu`,
  `RC_RENDERER=gs`, `RC_DECOMP=0`, `RC_FRAME_TICK=0`).
- *Prove*: offline replay against the baseline (bit for bit where possible), a live shadow running both side by side,
  and a fault build that plants errors to show the check fails. Then an independent re-check by another agent and a
  NOTES entry. Only then make it the default, with automatic fallback (Vulkan -> GL).
- *Batches*: one agent session each, sized S/M/L, with a named check, logged in `AGENT_USAGE.md`.

## 11. Leaks and loose ends found

### 11.1 RC constants in the vendored runtime (fix before upstreaming)
- `ps2xRuntime/src/main.cpp:182-184` window title "RC Revenge Pro: Re-Amped".
- `ps2xRuntime/src/lib/ps2_audio.cpp:480` `sid != 0x80000701u`; `Kernel/Syscalls/RPC.cpp:583-590` sdrdrv ProcBatch.
- `ps2xIOP/include/ps2x/iop/audio_trace.h:140,180` SIDs and MUSICIRX address; `iop_memory.h` heap base 0xA0000.
- `include/runtime/gs/gs_track_batch.h` (GS reg 0x7E), `gs_texture_bank.h` (0x7D): RC features as GS escapes.
- `ps2_input_bindings.h` `AnalogAccelerate/AnalogBrake`; `.pad` v2 throttle fields.
- `ps2_vu1.h:326` comment only (run budget fix is generic).
- `RC_*` environment names in runtime code (`RC_PAD_TRACE`, `RC_CARD_TRACE`, `RC_CARD_FAULT`, `RC_IOP_PROFILE`,
  `RC_GS_SURVEY`, `RC_AUDIO_TRACE`).

### 11.2 Other
- `decomp/rc_settings.h` header comment still says `$XDG_CONFIG_HOME/...`; the code uses `%APPDATA%` on Windows.
- `launcher/main.cpp` header still documents Linux paths; `tools/*.sh` and `tools/release/appimage.sh` remain although the
  project is Windows-only since 2026-11-26.
- The release statically links FFmpeg (LGPL) but `tools/release/windows-readme.txt` and README's "ships" list do not
  mention it (section 15).
- README lists `libiconv-2.dll` as shipped; `build.ps1`'s header lists SDL3, zlib, winpthread only. Check which is true.

## 12. Recommended kit structure

**A. Upstream to PS2Recomp** (GPL-3.0, generic runtime fixes and seams; offer as PRs to the SotC fork / ran-j):
- GIF tag across DMA, latch fixes, VU1 run budget, PATH1 MXCSR, `PS2_VMUL` clamp, printf `%a`/`%F`, `dispatchIrq`
  latch, `fieldRate` for PAL, `freezeClock`, `callGuestFromNative`/`checkpointFromNative`, fibers option.
- Hooks: `ps2_host_platform.h`, `ps2_capture_hooks.h`, `host_sound.h`, `g_ps2HardwareStoreHook`, `g_vu1ProgramsOff`.
- Host libpad/libmc stubs with traces, faults and atomic writes; `ps2_io_trace`; pad record/replay (`.pad` v3 with
  optional extra axes); `PS2X_PAD_LIVE`, virtual SDL pads.
- IOP host modules and host IOP mode (after I1 lands), with an `IopProfile`.
- MPEG whole-buffer fixes from section 4; `PS2X_FFMPEG_STATIC`.
- GS survey; `ps2_display_options`, present pacing, DXGI present.

**B. A separate "ps2 native host" library** (the fork's own code; licence see section 15):
- `host/platform`: Vulkan host (`vk_host.cpp`), `gpu_guard.h`, `gs_off`, `win_gpu`, `win_icon`, icon decoder,
  generic settings (`HostSettings`), SDL3 gamepads, bindings, padfx, Steam speaker (moved out of the runtime).
- `host/rhi`: `ico_rhi` as vendored.
- `host/gs`: `render/tex`, `render/gs2d` (general targets), `render/blit`, `render/record`, `render/live`,
  `render/frame`, `render/vif` frame with a VU1 program registry, `render/gfx` tags.
- `host/audio`: `Spu2Mixer`, `NativeSound` with a driver list, `SdrdrvHost` (Sony libsd/sdrdrv, grown as games need),
  shadow framework, `audio_trace` readers, replay tools.
- `host/decomp`: `rc_guest.h`, `rc_decomp.{h,cpp}`, oracle driver, `rc_frame_tick` as a library (tick gate + blend).
- `tools/`: rc_replay core (stats/emu/tex/blit/gif2d), pad/card/audio tools, stabs2c, gen_addrs, addr_convert,
  decomp_order, vu1dis, make_vu1_images, iso_extract, play script, release script, launcher skeleton.

**C. Per game**: recompiler config(s), overrides, `decomp/src`, fuzz setups, VU1 references and fast paths,
host IRX drivers for the game's own modules (MusicHost-like), settings menus, enhancements (widescreen, split, padfx
game side, smooth motion), side-tag placement, launcher text and SHA-1s.

**Per-game config surface** (`game.toml` read by CMake, tools and the launcher, plus a C++ `GameProfile` registered
by the game's override):
- identity: name, data folder name, window title, icon; regions: `{id, ELF name, disc label, ELF SHA-1, ISO name,
  config, output dir}`;
- ELF facts: text base/offset/end, non-blocking library regex, stabs present or not;
- IOP: host module keys, host drivers and their SIDs, IOP heap base, traced SIDs, IRX trace addresses;
- input: extra analog controls (names, `.pad` fields), logic-frame hook, input epoch hook, default bindings;
- card: card folder names, temp/backup suffixes;
- renderer: VU1 program registry, kick classification (which channels/kicks make a cycle), frame buffers (FBP, size,
  PSM), overlay marker, GS escape registers;
- sound: driver list and the vblank clock;
- settings: game keys and the menu adapter;
- env prefix (`PS2X_` for kit, game prefix for the game).

## 13. Extraction order (highest value, lowest effort first)

1. **Decomp harness kit** (S-M): `rc_guest.h`, `rc_decomp.{h,cpp}`, oracle driver, `gen_addrs.py`, `addr_convert.py`,
   `decomp_order.py` with `game.toml` parameters. Highest value: it is the backbone of every later step and has
   almost no RC code in it.
2. **Pads/card/test drivers to upstream** (S): rename env vars, optional extra axes in `.pad`, document the two game
   hooks. Gives the next port deterministic replays and safe saves on day one.
3. **Spu2Mixer + host sound seam + NativeSound driver list** (M): the mixer is already standalone; `NativeSound`
   needs the driver interface. SdrdrvHost then works for any libsd/sdrdrv game up to its unsupported list.
4. **Frame record + rc_replay core** (M): `ps2_capture_hooks.h` upstream, `render/record` and the stats/emu/tex
   consumers as a tool; triggers `game:`/`level:` through a hook.
5. **Host platform library** (M): `vk_host.cpp` + `gpu_guard.h` + `gs_off` + gamepad/padfx/steamhap moved out of the
   runtime; `HostSettings`.
6. **IOP profile** (M, after I1 is committed and checked).
7. **General GS-on-Vulkan** (L): targets keyed by FBP/PSM/size, a VU1 program registry, full VIF decode. Only when the
   next game is far enough to have its own VU1 references; until then copy and adapt.
8. **Real-time pacing kit** (L, after REALTIME_PACING_DESIGN batches land here).

## 14. Day-one reuse by copying (no extraction)

Copy the vendored `third_party/ps2recomp` (with all `RC:` changes) and patch the four constants of 11.1, then:
- `third_party/ico_platform`, `third_party/ico_rhi` as they are;
- `decomp/rc_guest.h`, `decomp/rc_decomp.{h,cpp}`, `decomp/oracle/*` (rename `--elf`, dump names);
- `tools/`: `iso_extract.py`, `stabs2c.py` (if the ELF has stabs), `gen_addrs.py` + `rcelf.py` (edit `ELF_NAMES`),
  `addr_convert.py`, `decomp_order.py` (edit the three constants), `vu1dis.py`, `make_vu1_images.py`,
  `pad_trace_diff.py`, `card_tree.py`, `audio_compare.py`, `shot_compare.py`, `watch_flashes.py`, `setup.ps1`,
  `play.ps1`, `release/build.ps1`, `release/ffmpeg-windows.sh` (all with name edits);
- `audio/spu2_mixer.*` unchanged; `audio/native_sound.*` with the two hosts swapped for the game's;
- `platform/vk_host.cpp`, `gpu_guard.h`, `gs_off.*`, `win_gpu.cpp`, `win_icon.cpp`, `decomp/rc_save_icon_draw.h`;
- `render/record`, `render/tex`, `render/gfx`, `tools/rc_replay` stats/emu/tex consumers: the frame record works for
  any game as soon as the capture is installed;
- `launcher/disc_image.*` unchanged, `launcher/main.cpp` with a new release table;
- `CMakeLists.txt` as a template; the planning documents' structure (study, decisions, batches, checks, risks).
`render/gs2d` and `render/live` can be tried as they are if the game also uses two 640x256/512 CT32 buffers and draws
3D through VIF1 only; otherwise they need the target generalisation first.

## 15. Licensing

(2026-12-30: which files are also offered under MIT, and why others are not, is now in `LICENSE-MIT-PARTS.md`; where this
section differs, that file holds.)

| Piece | Licence | Effect on reuse |
|---|---|---|
| `third_party/ps2recomp` (PS2Recomp, SotC fork, GoW renderer parts) | GPL-3.0 | Anything linked with the runtime is distributed as GPL-3.0; the reason the whole repo is GPL-3.0 |
| `third_party/ico_rhi`, `third_party/ico_platform` (ico-pc), `minicoro` | MIT (minicoro MIT or Unlicense) | Reusable anywhere; keep the notices and the `RC:` edit list (`VENDORED.md`) |
| `third_party/port_engine` (ps2-port-engine), SMAA | MIT | Reusable anywhere |
| SDL3 | zlib | Ships as `SDL3.dll`; reusable anywhere, notice appreciated |
| FFmpeg 7.1.1, static, configured without `--enable-gpl` | LGPL-2.1-or-later | Allowed inside a GPL-3.0 program. Ship its licence text and the source (or a written offer) with the release; static linking is fine because the whole program's source is available. **Not mentioned in `windows-readme.txt` or README today.** |
| raylib (zlib), imgui (MIT), rlImGui (zlib), Vulkan-Headers (Apache-2.0/MIT), volk (MIT), zlib, libiconv (LGPL), winpthreads | various permissive / LGPL | No constraint beyond notices |
| The fork's own code (`render/`, `audio/`, `platform/`, `decomp/`, tools) | GPL-3.0 as part of this repo | The user can relicense code they own for a separate kit (e.g. MIT), **except** code derived from GPL sources: `audio/spu2_mixer.*` (copied from IopSpu2), anything copied from the runtime (e.g. parts of `gs_off.cpp` if derived from backends), and all `RC:` changes inside `third_party/ps2recomp`. `render/gs2d/gs_model.h` says it was written from the design, not copied from the runtime. |
| Game-derived code (`decomp/src`, `decomp/vu1`, `audio/music_host.cpp`, `audio/sdrdrv_host.cpp`) | GPL-3.0 here | Reimplementations of the game's and Sony's object code; ship no game data. `sdrdrv_host`/libsd behaviour is Sony SDK behaviour, written from the IRX's machine code: treat as clean-room-ish and keep the provenance notes. |

Practical consequence: the "ps2 native host" library can be MIT if it is assembled from MIT pieces and the user's
own non-derived code, and linked into a GPL game only by the game. If it includes `Spu2Mixer` or anything moved out of
the runtime (gamepads, padfx, steamhap, libmc stubs, pacing), that library is GPL-3.0. The simplest honest choice is
to keep the kit GPL-3.0 like the runtime and let only the MIT third-party parts stay MIT.
