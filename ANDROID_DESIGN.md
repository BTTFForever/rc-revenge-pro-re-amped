# Android port: study and staged plan

Status: the study and stage 0 are done (2026-12-30, study at commit 75b3d34). `adb` is installed and the phone has been
read. Nothing is built yet. Stage 1 starts when the project's owner says so.

The aim is an Android app beside the Windows version, with a Pixel 9 as the first phone. Windows keeps working as it does
now. As on Windows, the goal is the version the developers would make today, not PS2 accuracy. Both game versions (USA and
Europe) are in scope, and players' saves, tracks and settings must carry over.

How each fact was found:

- **Code**: read in this repository.
- **ico-pc**: read in the ico-pc project (MIT), which this project already takes its renderer and fibers from and which
  ships an Android app. It is a working example of most of section 5.
- **Report**: a public Vulkan report for a Pixel 9 (gpuinfo.org report 51222: Android 17, API 1.4.343, Mali-G715, driver
  r54p3).
- **Phone**: read from the test phone itself with `adb` in stage 0. It has the same Vulkan version and driver as the
  report, and every value in 5.1 agrees.
- **Expected**: judgement, not measured.

## 1. Summary

The port looks feasible, and nothing found rules it out.

- **Processor**: no hard blocker. All game code of our own is already plain C++, the PS2 memory is an ordinary block, and
  the runtime already has a place for the ARM version of the Intel instructions.
- **Graphics**: the phone's Vulkan has nearly everything our renderer asks for. One gap matters: **the GPU has no 64-bit
  floats in shaders**, which our fast path (`RC_DRAW3D=gpu`) requires today. The slower CPU path should work first, and
  the shader can be rewritten without 64-bit floats.
- **The real work** is performance and heat. Our render passes and antialiasing were designed for desktop cards, and a
  phone GPU pays for memory traffic that a desktop card does not notice.
- **Android itself** (pausing, file picking, storage) is well understood and mostly answered by ico-pc.

## 2. What is tied to Intel/AMD processors

### 2.1 Instructions

`CMakeLists.txt` passes `-mavx2 -msse4.2` everywhere, but no shipped code uses 256-bit AVX by hand. All hand-written vector
code is 128-bit SSE to SSE4.1, about 150 different instructions, none of them the approximate reciprocals.

| Where | What it does | Plan for ARM |
|---|---|---|
| `ps2_runtime_macros.h` and the recompiled code (`output/`, `vu1/`) | the PS2's 128-bit integer and vector instructions | sse2neon, through the `USE_SSE2NEON` switch already there |
| `render/shape/*`, `decomp/vu1/vu_lean.h`, `vu_shape.h` | 3D vertex work on the CPU | sse2neon first; NEON by hand only where the phone's profile says so |
| `render/frame`, `render/vif`, `render/live`, `render/record` | reading and packing draws | sse2neon |
| a few files in `decomp/src` (collision, rdr, vifpk, effects) | copies and small vector sums | sse2neon |
| `ps2_runtime.cpp`, `ps2_memory.cpp`, VIF/VU interpreters, CPU rasteriser | runtime support | sse2neon |
| `third_party/port_engine` | experimental renderer, has one AVX user | left out on Android |
| `__rdtsc` (three places, timing only) | cheap clock | the ARM counter `cntvct_el0` |

sse2neon is one MIT-licensed header. It must be built with `SSE2NEON_PRECISE_MINMAX=1`, or min/max treat NaN differently
from Intel. Its add, multiply, divide and square root are the ARM instructions themselves, so they give the same bits.

### 2.2 Exact results

Races must play out the same on the phone, or replays, ghosts and our own tests stop meaning anything.

Already safe: `ee_float` and the runtime's float helpers are ordinary IEEE operations with explicit checks; float to integer
goes through a helper that saturates by itself; the game's own sine and similar functions are our C++. `-ffp-contract=off`
must stay, since ARM compilers otherwise merge multiply and add.

The vector unit code runs with "round toward zero, flush tiny numbers to zero". ARM has the same modes in its FPCR
register. ARM cannot separate flushing inputs from flushing outputs; our code always sets both together, so that is enough.

Things that differ quietly and need a check or fix:

| Trap | Effect if missed | Remedy |
|---|---|---|
| NaN made by an invalid sum is negative on Intel, positive on ARM | `PS2_VADD`/`PS2_VSUB` clamp could give the largest positive number instead of the largest negative | test it; a small fix in the clamp |
| Out-of-range float to integer casts in plain C++ | other values; about 95 candidate lines outside the checked helpers | review each; use the helpers |
| `char` is unsigned on ARM | wrong signs | `-fsigned-char` |
| Clang instead of GCC: order of evaluating function arguments | random numbers drawn in another order | search for calls with two draws |
| The compiler moving sums across a rounding mode change | rare last-bit errors | barriers or `-frounding-math` |
| ARM lets other cores see writes in another order | rare freezes or corruption | review about 30 files that use explicit atomics; thread checker runs |
| sin/cos/pow of the system library in presentation code (camera blending, HUD, sound table) | last-bit differences in pictures or sound, not in race logic | compare; bake the sound table if needed |

NOTES.md records that an earlier Clang build on the PC was slower and froze once. The cause was not found, so a freeze on the
phone should not be assumed to be an ARM problem.

## 3. What is tied to Windows

Most of it already has a non-Windows branch from the time of the Linux builds.

| Part | On Android |
|---|---|
| Window, input events (`platform/vk_host.cpp`) | SDL3 covers it; background, surface loss and rotation handling must be added |
| Sound output (`audio/native_sound.cpp`) | already SDL3, which uses Android's own low-latency sound |
| Clocks, thread priority, file replace, settings folder | existing POSIX branches; folders set at start by the app |
| raylib (runtime, debug panel, old sound path) | left out: its Android start-up clashes with SDL's. Only its key numbers are used by `vk_host.cpp` |
| `ps2_runtime.cpp`, code under `__linux__` | that name is also defined on Android, so the desktop GL parts must be excluded |
| DXGI present, `win_gpu`, icon, crash report, Steam haptics, manifest, `build.ps1` | Windows only, left out. Crashes go to Android's log at first |
| Launcher (separate program that starts `rc_revenge_pro_usa` or `_eu`) | becomes a start screen in the app. `launcher/disc_image.cpp` (checks the disc, extracts the executable) can be reused |
| OpenGL (Emulated) renderer | needs desktop OpenGL 4.6, which phones do not have. **Android is Vulkan only** |

## 4. Recompiled code, fibers, memory

- 1,730 of 2,486 functions are native, including all of the game's own code. By file count, 458 recompiled functions remain
  in use without a native or stubbed version. They are Sony library and C library code.
- The recompiled originals of functions that are already native are still compiled in. They are about 40 of the 45 MB of
  generated source. On Android they can go later, which would shrink the app and the build. They stay at first, because
  the offline comparison needs them.
- The generated code is C++ and needs no new recompilation: the same `output/` and `output_eu/` build with the NDK's Clang.
- Fibers (`third_party/ico_platform`) already contain the ARM64 switch, and ico-pc uses the same code on Android. Two
  things to check: phones with 16 KB memory pages, and calls into Java from a fiber's stack, which Android may
  reject. Java calls should be made from ordinary threads.
- The PS2's memory is a normal 32 MB block with an address mask. Both processors store numbers in the same byte order.

## 5. The renderer on the phone

### 5.1 What it needs and what the Pixel 9 has

| Needed by Vulkan (Native) | Pixel 9 (phone and report) |
|---|---|
| Dynamic rendering, synchronization2, timeline semaphores (older phones have a fallback in `ico_rhi`) | yes |
| Two-output blending (`dualSrcBlend`), required by `gs2d_vk.cpp` | yes. Only about 65% of Android reports have it |
| Depth clamp, 32-bit float depth, indirect draws with first instance | yes |
| Compute, storage buffers | yes: 1,024 invocations, 2 GB range, 64-byte alignment |
| Shader rounding toward zero, flush to zero, 64-bit integers | yes |
| **64-bit floats in shaders**, required by `shape_gpu.cpp` | **no**. About 4% of Android reports have it |
| GPU timestamps, for the quality guard | yes |
| Colour, integer and depth picture formats we use | yes |
| Multisampling | 4x, 8x and 16x; **no 2x** |
| Refresh rates | 60 and 120 Hz, 1080 x 2424 |
| Present modes | not read: they need a window, so stage 2 |

Without 64-bit floats the game already falls back by itself to doing the 3D vertex work on the CPU. That path is
good enough for the first pictures. On the PC (level 18 at 120 fps) it cost about 2.4 CPU-seconds per second against about
1.0 for the GPU path, so the phone needs the GPU path for heat and battery.

`shape.comp` uses doubles in three small helpers (divide, reciprocal length, reading a position). They can be rewritten
with 64-bit integers for the same bits, or with plain floats if tiny differences on screen are acceptable. The exact
640x256 PS2 picture in `gs2d.frag` also needs doubles. It is a testing picture and would not be offered on the phone.

Other facts from the phone: Android 17, 64-bit apps only, 12 GB of memory, 4 KB memory pages, one 3.1 GHz core, three at
2.6 GHz and four at 1.95 GHz. The slow cores matter: our worker threads should not wait on one. During the reading Android
held the screen at 60 Hz, so 120 Hz also depends on the phone's own settings.

### 5.2 Why the same passes cost more on a phone

A phone GPU draws the picture in small tiles in fast memory of its own. It is quick inside a pass; loading and storing the
whole picture between passes is slow and hot. Expected, in likely order of gain:

1. **Passes.** `gs2d_vk.cpp` loads and stores both colour and depth in every pass, and ends the pass at each change of
   target or copy. Clear instead of load where possible, never store depth that is not read, join passes.
2. **Antialiasing.** 2x and 4x draw a picture of two or four times the pixels. Phone GPUs do real multisampling inside the
   tile at low cost, here from 4x up. It would be a new antialiasing path and may look slightly different, so it would be shown for approval.
3. **Blending.** The Pixel 9 can read the current pixel inside the tile. ico-pc uses this on this GPU family. It would also
   help phones without two-output blending.
4. **Shaders.** Every pixel reads a 44-word record from memory; pass the needed values from the vertex step instead. The
   compute step's group size (32) was tuned for NVIDIA; this GPU works in groups of 16.
5. **Waiting threads.** Several threads spin while waiting, which costs battery. Use sleeps sooner on the phone.

The quality guard (`platform/gpu_guard.h`) already lowers antialiasing and then render scale when the GPU falls behind.

## 6. Android itself

| Topic | Plan |
|---|---|
| Leaving the app | Pause the game and sound, let the drawing surface go, and rebuild it on return. If Android ends the app, only the unfinished race is lost: saves are written when made |
| Screen | Landscape. Picture shape rules as on Windows, clear of the camera hole and rounded corners |
| Choosing the disc image | Android's own file picker; no storage permission. The disc is checked by checksum as in the launcher. An image is about 617 MB |
| Reading the disc | Either in place, with a permission that lasts, or copied into the app. In place saves space; copying is safer if the file moves. Measure in stage 2 |
| Saves and settings | The app's own folder: `Android/data/<app>/files`, reachable over USB. **Uninstalling deletes it**, so the app needs an export and import. Memory cards and settings keep the Windows format |
| Gamepads and rumble | SDL3 handles Bluetooth and USB pads. Rumble depends on the pad and Android; controller enhancements such as triggers are unknown until tried |
| Touch controls | None exist. A phone without a pad cannot use the menus. A first set could be steering, accelerate, brake, weapon and pause, on the overlay code ico-pc has as a model |
| Sound delay | Windows is about 35 to 45 ms. Bluetooth headphones will add much more, which no app can remove. Measure |
| Frame rate | Game logic is separate from drawn frames, so 60 and 120 are both possible |
| Heat | Android reports it. Lower quality one step when hot instead of letting frames drop |

## 7. Films, licences, packaging

- **FFmpeg 7.1.1**: the recipe in `tools/release/ffmpeg-windows.sh` (MPEG-2 video only) carries over with the NDK's compiler.
  The runtime switches FFmpeg off on Android by default; that must be turned on.
- **Notices in the app**: GPL-3.0 for the project with a link to the source, LGPL-2.1 for FFmpeg with its build recipe, SDL3,
  zlib, sse2neon, ico-pc and ps2-port-engine (MIT), minicoro, Vulkan headers and loader, the NDK's C++ library. The Windows
  notice file is the starting point.
- **No game data**: no disc files, icons or pictures from the game. The app holds compiled code as the Windows release does.
- **One app** can hold both versions as two libraries and pick one after checking the disc.
- **Signing**: updates must be signed with the same key for ever. If it is lost, players must uninstall, which deletes saves.
- **Google's developer verification**: started in four countries on 30 September 2026 and is due worldwide in 2027. After that,
  apps from unregistered developers need `adb` or a longer install route. Google offers a free limited account for hobbyists
  without an identity check, and a full one that needs identity. It does not affect testing on the owner's phone.

## 8. Stages

Each stage ends with a check and a report, and the next one waits for it. Any stage that changes shared code also ends with
the Windows quick corpus for USA and Europe.

| Stage | Work | Done when |
|---|---|---|
| **0. Phone facts (done)** | Install `adb`. Ask the phone for its Vulkan features, driver, page size and refresh rates | Section 5.1 is confirmed or corrected from the real phone |
| **1. ARM64 core, no app** | Build runtime, recompiled and native code for ARM64 as command-line programs. Fix the traps in 2.2 | The tests below agree between PC and phone |
| **2. App, window, menus** | Gradle project, SDL3, Vulkan surface, disc picker, start screen. 3D work on the CPU | USA and Europe menus run on the phone with a gamepad |
| **3. A race** | Full races, pause and return, surface loss | The quick corpus on the phone gives the PC's race results; every difference in pictures is explained |
| **4. Sound, saves, pads** | Sound, films, memory cards, settings, export and import, rumble, and touch controls if chosen | A PC save loads on the phone and goes back; ten switches away and back without loss |
| **5. Speed and heat** | GPU path without doubles, passes, antialiasing, spin waits | The chosen frame rate holds on the heaviest levels for 30 minutes |
| **6. Packaging** | Notices, icon, signing, build script, player guide | A test app installs on a clean phone. Releasing needs a separate OK |

Tests for stage 1. Game data goes only to the owner's phone:

- **Offline oracle** (`tools/oracle.sh`): compares recompiled and native code on memory dumps. It needs `fork`, so it does
  not run on Windows today but can on the phone. It compares two versions on the *same* processor, so agreement does
  not prove the phone matches the PC. It needs an added checksum of the results, and a way to run the same cases on the PC.
- `rc_vumul_test`, `rc_tex_test`, `rc_record_test`, `rc_gs2d_test`: small tests.
- `rc_replay` on recorded frames: compare the draw lists byte for byte.
- `rc_audio_replay`, `rc_music_replay`, `rc_sdrdrv_replay`: compare the sound output.

A first stage 1 step within reach is one small program that runs the float and vector helpers on fixed inputs, on both
machines, and compares checksums. It tests most of 2.2 before the large build.

## 9. What must be installed

Nothing is installed or downloaded without an OK.

| Item | Size | Needed from |
|---|---|---|
| Android platform-tools (`adb`) | 8.2 MB (37.0.3), installed | stage 0 |
| Android NDK (r30, or r28c as ico-pc uses) | r30 is 728 MB | stage 1 |
| `sse2neon.h` | one source file | stage 1 |
| Android command-line tools, SDK platform, build tools | not looked up | stage 2 |
| Gradle and the Android plugin | not looked up | stage 2 |
| SDL3 source, same version as Windows | not looked up | stage 2 |
| FFmpeg 7.1.1 source | already used for Windows | stage 4 |

Already present on the build PC: CMake, Ninja, Python, Java 21, a shader compiler.

**The phone** connects by USB or Wi-Fi (wireless debugging, paired once). In Settings, About phone, tap Build number seven times. Then in System, Developer
options, switch on USB debugging, connect a USB data cable, and accept the question on the phone. Nothing on it is
unlocked or erased. USB debugging can be switched off between sessions.

## 10. Decisions for the owner

| Decision | Recommendation | Needed by |
|---|---|---|
| Install the NDK and sse2neon, and start stage 1 | Yes | now |
| Gamepad only, or touch controls too | Gamepad first; touch before any public release | stage 4 |
| Frame rate | A steady 60 first, 120 as an option if heat allows | stage 5 |
| Tiny differences in 3D from the PC in return for speed | Try the exact rewrite first; show pictures if it is too slow | stage 5 |
| Disc image read in place or copied | In place if it is fast enough, else copy with a progress bar | stage 2 |
| Which phones | Pixel 9 only until it runs well. Many others lack features we use | stage 6 |
| Signing key and Google's verification | Decide only if it will be shared | stage 6 |

## 11. Not known yet

- The phone's present modes.
- Speed, heat and sound delay. No number in this document was measured on a phone.
- Whether the NaN sign, argument order or memory order traps actually occur in our code.
- Why the earlier Clang build was slower and froze.
- How well controller enhancements work through Android.

## Sources

- Pixel 9 report: https://vulkan.gpuinfo.org/displayreport.php?id=51222
- sse2neon: https://github.com/DLTcollab/sse2neon
- NDK downloads: https://developer.android.com/ndk/downloads
- Platform-tools: https://developer.android.com/tools/releases/platform-tools
- Developer verification: https://developer.android.com/developer-verification/guides and
  https://support.google.com/android-developer-console/answer/16561738
