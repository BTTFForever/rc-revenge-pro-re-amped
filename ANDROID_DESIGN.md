# Android port: study and staged plan

Status: the study and stages 0, 1 and 2 are done (2026-12-31; the study was made at commit 75b3d34). An app with both game
versions starts on the phone and shows their menus (section 13), with a real gamepad and the films. Stage 3, races,
starts when the project's owner says so.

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
| `__rdtsc` (timing only) | cheap clock | the ARM counter `cntvct_el0`; it does not count processor cycles, so per-stage tick figures need its own scale |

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

| Trap | Effect if missed | After stage 1 |
|---|---|---|
| NaN made by an invalid sum is negative on Intel, positive on ARM | `PS2_VADD`/`PS2_VSUB` clamp could give the largest positive number instead of the largest negative | **Real, fixed** in `ps2_runtime_macros.h`, for ARM only |
| The compiler moving sums across a rounding mode change | rare last-bit errors | **Real, fixed**: Clang did it (1.8 % of one kind of sum a last bit off). `-frounding-math`, and sse2neon's mode switch is a call |
| A 2 or 4 byte access at the last byte of PS2 memory (a wild pointer) runs past its end | Android has a guard page there and ends the program; Windows lets it pass | **Real, fixed**: 64 spare bytes after the block. Found by the function checker, on made-up input |
| Android's C++ library orders equal elements of `std::sort` differently | another order of results | Searched: only one test set-up depended on it |
| Out-of-range float to integer casts in plain C++ | other values | The function checker covers the decompiled code. The rest is about 15 lines (screen positions, controller strength), read one by one: no race logic |
| `char` is unsigned on ARM | wrong signs | `-fsigned-char` |
| Clang instead of GCC: order of evaluating function arguments | random numbers drawn in another order | Searched: no statement in the game's code draws two in an open order |
| ARM lets other cores see writes in another order | rare freezes or corruption | The hand-overs between the reader threads were read and use release and acquire; the threaded replay gives the same lists. A thread checker run waits for the app |
| sin/cos/pow of the system library in presentation code (camera blending, HUD) | last-bit differences in pictures, not in race logic | Not compared yet: needs the running game (stage 3). The sound replays match bit for bit |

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
| **1. ARM64 core, no app (done)** | Build runtime, recompiled and native code for ARM64 as command-line programs. Fix the traps in 2.2 | The tests below agree between PC and phone |
| **2. App, window, menus (done)** | App package, SDL3, Vulkan surface, disc picker, start screen. 3D work on the CPU | USA and Europe menus run on the phone with a gamepad |
| **3. A race** | Full races, pause and return, surface loss | The quick corpus on the phone gives the PC's race results; every difference in pictures is explained |
| **4. Sound, saves, pads** | Sound, films, memory cards, settings, export and import, rumble, and touch controls if chosen | A PC save loads on the phone and goes back; ten switches away and back without loss |
| **5. Speed and heat** | GPU path without doubles, passes, antialiasing, spin waits | The chosen frame rate holds on the heaviest levels for 30 minutes |
| **6. Packaging** | Notices, icon, signing, build script, player guide | A test app installs on a clean phone. Releasing needs a separate OK |

The tests of stage 1 and their results are in section 12.

### Stage 2 in steps

1. **Packaging without Gradle.** A script compiles SDL's few Java files and one activity of ours with the installed Java,
   and packs them with Google's `aapt2`, `d8`, `zipalign` and `apksigner`. That avoids Gradle, its Android plugin and the
   libraries it fetches by itself. A test key made on the PC signs it; it is not a release key.
2. **Native side.** The game becomes a shared library beside the real `libSDL3.so`. As in ico-pc, SDL starts it on Android's thread
   and the game's `main` runs on a thread of its own with a large stack. One library per game version.
3. **Window.** `platform/vk_host.cpp` already uses SDL3 and Vulkan only. The raylib fallback does not exist on Android, so
   a phone without the needed Vulkan features gets a message instead.
4. **Disc image.** The first start opens Android's file picker, checks the image as the launcher does, and picks USA or
   Europe. Reading in place is tried first and measured.
5. **Check.** Menus of both versions on the phone with a gamepad, 3D work on the CPU, films skipped (FFmpeg is stage 4). Then
   the Windows quick corpus for both versions.

## 9. What must be installed

Nothing is installed or downloaded without an OK.

| Item | Size | Needed from |
|---|---|---|
| Android platform-tools (`adb`) | 8.2 MB (37.0.3), installed | stage 0 |
| Android NDK r30 | 728 MB download, installed outside the repository | stage 1 |
| `sse2neon.h` 1.9.1 | in `third_party/sse2neon` | stage 1 |
| Android build tools 37.0.0 (packaging and signing) | 61 MB | stage 2 |
| Android platform 37.0 (the system's Java interface) | 67 MB | stage 2 |
| SDL3 3.4.22 source, same version as Windows | 16 MB | stage 2 |
| FFmpeg 7.1.1 source | already used for Windows | stage 4 |

Already present on the build PC: CMake, Ninja, Python, Java 21, a shader compiler.

**The phone** connects by USB or Wi-Fi (wireless debugging, paired once). In Settings, About phone, tap Build number seven times. Then in System, Developer
options, switch on USB debugging, connect a USB data cable, and accept the question on the phone. Nothing on it is
unlocked or erased. USB debugging can be switched off between sessions.

## 10. Decisions for the owner

| Decision | Recommendation | Needed by |
|---|---|---|
| Start stage 3 (races on the phone, compared with the PC) | Yes | now |
| Gamepad only, or touch controls too | Gamepad first; touch before any public release | stage 4 |
| Frame rate | A steady 60 first, 120 as an option if heat allows | stage 5 |
| Tiny differences in 3D from the PC in return for speed | Try the exact rewrite first; show pictures if it is too slow | stage 5 |
| Which phones | Pixel 9 only until it runs well. Many others lack features we use | stage 6 |
| Signing key and Google's verification | Decide only if it will be shared | stage 6 |

## 11. Not known yet

- Speed and heat in races, and sound delay. The stage 1 runs say nothing about speed: with the screen off the phone's processor runs at
  0.4 to 1 GHz.
- Why the earlier Clang build was slower and froze.
- How well controller enhancements work through Android.

## 12. Stage 1: what was built and compared

Every check runs the same input on the PC and on the Pixel 9 and compares the results. The scripts are in `tools/arm_check`.

| Check | What it covers | Result |
|---|---|---|
| `run.sh` (`num_check`) | the float, vector and integer helpers in three rounding modes | 253 checksums agree |
| `rc_vu1_test`, `rc_vumul_test` | the vector unit's arithmetic | 125 million results, 0 differ |
| `rc_tex_test`, `rc_record_test` | textures, frame records | pass |
| `replay.sh lists` | the 86 recorded scenes (USA and Europe) turned into draw lists | 86 of 86 the same, byte for byte |
| `replay.sh "lists --workers 3 --pipe"` | the same on several threads | 86 of 86 the same |
| `replay.sh "vif --vu1 strict"`, `tex` | graphics data and textures | 86 of 86 the same each |
| `replay.sh emu` | the recompiled vector unit programs | the same, but for level 8 (below) |
| `rc_audio_replay` | the sound mix of 8 recordings | the same samples |
| `rc_sdrdrv_replay`, `rc_music_replay` | sound driver and disc music | the same |
| `oracle.sh usa`, `oracle.sh eu` | each decompiled function against its recompiled original on random input, then phone against PC | Europe: 6,516 of 6,528 results the same. USA: 6,452, and the 16 collision functions behind 64 of the others agree since their set-ups were corrected (rerun on one dump). The last 12 are explained below |

`rc_gs2d_test` stops on the phone: the exact picture needs 64-bit floats in shaders, which its GPU lacks (section 5).

The function checker runs 1,632 functions on four memory dumps with 20 inputs each. The phone and the PC pass and fail the
same ones: 1,560 match their original and 72 do not for USA, 1,533 and 99 for Europe. Those that do not are functions such as
the HUD, the menus, the camera cone and the car and track counts. The checker last ran in November, and these areas were
changed on purpose since, which is the likely reason. They were not gone through one by one: what this stage needed is that
both machines give the same results.

Three functions give other results on the phone, in both versions:

- `Rdr_SetupCamera`: the system library's `tan` and `atan` set the edges of the drawn view. Not race logic.
- `ResCompType`: `strcmp` returns another number with the same sign, and only the sign is used.
- `FrontEndInit`: the button names in the controls menu come from SDL, which is a stand-in in this build.

Level 8's difference is the PC's, not the phone's: there GCC's build of the recompiled environment-map program is a last bit
off our native version, on the phone the two agree. PC builds from 10 December do the same. The game draws with the native
version, whose lists are the same on both.

To build (paths are examples; `RC_SDL3_HEADERS` is a folder with SDL3's headers in `SDL3/` and `xxhash.h`):

```
cmake -S . -B build-android-usa -G Ninja -DCMAKE_BUILD_TYPE=Release -DRC_SDL3_HEADERS=<folder>
      -DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake
      -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static
ninja -C build-android-usa rc_replay rc_oracle
```

`oracle.sh` compares with a PC build made by Clang, `PC_BUILD=build-pc-clang`. GCC works out function arguments in another
order, so the checker's set-ups draw other random inputs. Clang for Windows works with MSYS2's libraries:

```
cmake -S . -B build-pc-clang -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSROOT=<msys64>/mingw64
      -DCMAKE_C_COMPILER=<LLVM>/bin/clang.exe -DCMAKE_CXX_COMPILER=<LLVM>/bin/clang++.exe
      -DCMAKE_C_COMPILER_TARGET=x86_64-w64-mingw32 -DCMAKE_CXX_COMPILER_TARGET=x86_64-w64-mingw32
      -DCMAKE_C_FLAGS=-frounding-math -DCMAKE_CXX_FLAGS=-frounding-math -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld
```

SDL3 and raylib are stand-ins in this build (`tools/arm_check/sdl_tests.cpp`, `ps2_android_raylib.cpp`): the tests need only
threads and clocks. Stage 2 replaces the first with the real SDL3.

## 13. Stage 2: the app

Built on 2026-12-31. One app holds both game versions. On the Pixel 9 (Android 17) the menus of the USA and Europe versions
run at 60 new pictures a second at the screen's full height, 3D scene included, with the 3D vertex work on the CPU.

**Build it.** `ANDROID_TOOLS` names a folder with Google's tools and SDL3 (listed in `tools/android/package.sh`):

    tools/android/ffmpeg.sh                 # FFmpeg 7.1.1 once, the films' decoder only (on Windows in MSYS2's bash)
    tools/android/build_app.sh usa sdl3     # SDL3 once, then the USA library (build-app-usa/librc_usa.so)
    tools/android/build_app.sh eu
    tools/android/package.sh                # build-apk/rc-reamped-test.apk (71 MB), signed with a test key

**Parts.**

- `android/java`, `StartActivity`: the start screen. It opens Android's file picker at Downloads, makes the launcher's checks
  (an ISO file system, complete, the right boot file with the right SHA-1), saves the game file and offers "Play USA" and
  "Play Europe". An `.iso` lying in the app's own folder is found too. After a crash it says so.
- `GameActivity`: SDL's activity, in a process of its own, so that each start is a fresh one and the game's end returns to the
  start screen. It sets the environment the Windows launcher sets, before the game's library loads and reads it.
- `platform/android_main.cpp`: SDL's entry. The game's `main` runs on a thread with a 32 MB stack; the other threads get 4 MB
  (Android's default is 1).
- `runtime/ps2_disc_file.h`: the picker grants an open file, not a path, so the readers of the image share its descriptor.
  Reading in place is enough: nothing is copied but the 8 MB game file.
- `platform/vk_host.cpp`: always the whole screen. In the background the surface is given back, nothing is drawn and the
  sound is silent. Without usable Vulkan the game says so and ends.

**Folders.** `Android/data/io.github.bttfforever.rcreamped/files` holds `rc-revenge-pro/settings.ini` (shared, as on Windows)
and per version `usa` or `eu`: `game` (the game file, the memory cards `mc0` and `mc1`) and `logs/session.log`. Removing the app
removes them; Android asks first whether to keep the data. For tests, `env.txt` there holds `NAME=value` lines, the switches a
Windows run gets from its environment.

**Found with the first real gamepad and the sound on.**

- A Steam Controller on Bluetooth is a keyboard and a mouse to Android (the d-pad and a few keys). SDL reads the rest itself, for
  which it needs the "Nearby devices" permission (`BLUETOOTH_CONNECT`). The start screen asks for it only with such a
  controller connected. SDL looks at its Steam hint once, when `platform/vk_host.cpp` starts it and before the game's gamepad
  code sets the hint, so `GameActivity` sets it in the environment.
- The films play with the decoder the Windows release uses; the intro film runs at its 30 pictures a second (brought
  forward from stage 4).
- Loading the menu's scene keeps the game's thread busy for about 330 ms, and the sound is held once it is 120 ms past the
  game's last vertical blank: 210 ms of silence. The bound is 500 ms on Android (`audio/native_sound.h`).

**Left for later stages.**

- `.bin` images are refused with a message (stage 4).
- The system turns the picture to landscape (`ICO_VK_PREROTATE=0`). Drawing it turned saves the phone that work (stage 5).
- The slow-GPU guard lowered the resolution once while the app was hidden, before hidden drawing stopped. A phone's GPU clocks
  itself down when idle, so its time per picture alone is a poor measure there (stage 5).
- One picture's reading takes about 10 ms on its thread in the menus, of 16.7 available. Races need measuring (stage 3).

## Sources

- Pixel 9 report: https://vulkan.gpuinfo.org/displayreport.php?id=51222
- sse2neon: https://github.com/DLTcollab/sse2neon
- NDK downloads: https://developer.android.com/ndk/downloads
- Platform-tools: https://developer.android.com/tools/releases/platform-tools
- Developer verification: https://developer.android.com/developer-verification/guides and
  https://support.google.com/android-developer-console/answer/16561738
