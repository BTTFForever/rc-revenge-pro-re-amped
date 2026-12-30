# Building from source, and how the port works

[Back to the README](../README.md)

Players don't need any of this: download a release instead (see the README). This page is for building the game
yourself and for working on it. The project is Windows only.

## How it works

1. **Static recompilation as the scaffold.** [PS2Recomp](https://github.com/ran-j/PS2Recomp) translates the game's
   MIPS R5900 executable into C++ ahead of time. The result, linked against PS2Recomp's runtime, plays the game
   from start to finish. This gave a working build on day one and a reference for everything that followed.
2. **Function-by-function decompilation.** Each of the game's own functions was then rewritten as readable native
   C++ (`decomp/src/`) and swapped in for its recompiled version (registered with `RC_DECOMP_FN*`). The rewritten
   functions match the original's behaviour, not just its general effect: the same results, the same writes to
   memory, the same float rounding.
3. **Verification.** Every native function is checked against its recompiled original in two ways:
   - an **offline oracle** (`tools/oracle.sh`): both versions run on the same RAM snapshots of real game states with
     random inputs, and their results, all of guest memory and any hardware register writes are compared;
   - **live shadow comparisons** (`RC_SHADOW=1`): while the game runs, sampled calls are run both ways and compared.
4. **USA and Europe from one source.** The native code never writes a raw address. It names symbols, and per-version
   headers generated from each executable give their addresses. Functions that differ between the two releases have
   both variants in one body under `#if RC_VERSION_EU`. Every function that differs (101) runs native in both builds, so fixes and enhancements reach
   both releases (`tools/variant_status.py`).

## Requirements

- Windows 10 or 11, 64-bit, with a CPU that has AVX2.
- [MSYS2](https://www.msys2.org) in `C:\msys64` (`$env:RC_MSYS2` names another folder) with, from its MSYS2 shell:
  `pacman -S --needed mingw-w64-x86_64-{gcc,cmake,ninja,pkgconf,sdl3,ffmpeg,glslang,xxhash,zlib}`.
- Python 3 for Windows (python.org or the Microsoft Store), as `python`.
- Network access the first time you configure: CMake downloads raylib, imgui, rlImGui, ELFIO, toml11, fmt, libdwarf,
  rabbitizer, Vulkan-Headers, volk and the OpenXR loader.
- About 2-3 GB of disk space per version (extracted disc, recompiled code and build), and a few GB of RAM to compile.
- **Your own RC Revenge Pro disc image**: USA (SLUS-20153) or Europe (SLES-50077), as a `.iso` or a raw `.bin`/`.cue`
  dumped from your disc. The setup checks that the executable on it is the expected one.
- Some antivirus programs quarantine MSYS2's assembler or the freshly built game as "AI"/heuristic detections; add
  `C:\msys64` and this folder to its allow list.

## Building

In PowerShell from this folder:

```powershell
tools\setup.ps1 "C:\path\to\RC Revenge Pro (USA).iso"     # -Oracle, -NoBuild, -Jobs N
```

`tools\setup.ps1` reads the version from the disc, then:

1. puts the image and its extracted files in `game/usa/` or `game/eu/`;
2. builds the recompiler (`third_party/ps2recomp/ps2xRecomp`) and recompiles the executable into `output/` or `output_eu/`;
3. generates the headers the native code compiles against from the executable's debug data;
4. converts the VU1 microprograms;
5. builds the game in `build-decomp/` (USA) or `build-eu/` (Europe).


An `.iso` is read where it is (its path is kept in `game\<version>\disc-image.txt` and passed to the game as
`RC_DISC_IMAGE`); a `.bin` is converted once into `game\<version>\`.

The first build takes a while (the recompiled code is large; roughly 15 minutes on 8 cores). Run it once for each
version you own. Everything it creates is ignored by git. Details and the manual steps are in `NOTES.md`, "Rebuilding".

## Running

```powershell
tools\play.ps1                  # USA
tools\play.ps1 -Version eu      # Europe
tools\play.ps1 record <name>    # record the controller; replay <name> plays it back
```

`play.ps1` keeps the memory cards in `%LOCALAPPDATA%\rc-revenge-pro\<version>\game\mc0, mc1` (the launcher's;
`RC_CARDS=<folder>` uses another, `RC_FRESH_CARD=1` starts from empty cards for one run), the settings file is
`%APPDATA%\rc-revenge-pro\settings.ini`, and the log goes to `<build folder>\play\session.log`. Recordings are kept in
`decomp\recordings\`. More switches: [TESTING.md](TESTING.md).

## The launcher (`launcher/`)

`rc-launcher` is what a release starts. It contains no game code and builds on its own (it needs only SDL3):
`cmake -S launcher -B build-launcher -G Ninja && ninja -C build-launcher`. On the first run it asks for your disc image
(`.iso`, or `.bin`/`.cue`; a raw `.bin` is converted to an `.iso` once), checks it is the USA or Europe release with the
expected executable, copies only that executable, and starts the matching game binary: `rc_revenge_pro_usa.exe` or
`rc_revenge_pro_eu.exe` beside it, or in this source tree `build-decomp\` or `build-eu\`. Later runs go straight into
the game. Its choice is kept in `%APPDATA%\rc-revenge-pro\launcher.ini`, everything else in
`%LOCALAPPDATA%\rc-revenge-pro\<usa|eu>\` (`game\` with the executable and the memory cards, `logs\` with
`session.log` and the previous run's `session.prev.log`, `shaders\`); an `.iso` is read where it is. After a crash the
game leaves `crash-<date>-<time>.txt` in `logs\` too (NOTES.md, "Crash reports"), and the launcher's message names it.
`python tools/crash_lookup.py <report> <unstripped program>` turns its offsets into functions; `tools\release\build.ps1` keeps
the unstripped programs of a package in `dist\symbols-<version>\`.
The window and taskbar icon is the game save's memory card icon (the van the PS2's memory card browser shows), drawn by
the game from the player's disc once the front end has loaded and kept as `icon.ico` in that folder (nothing from the
game ships); from the next start the window has it at once, and the launcher adds a Start menu shortcut
(`RC Revenge Pro Re-Amped`) with it. The `.exe` files keep a plain icon.
A disc image as the only argument (`rc-launcher.exe "<image>"`, as a launcher such as Quiver may pass the player's game copy) plays it, setting it up first if it is not the one set up already. On Windows a game executable started with no arguments (`rc_revenge_pro_usa.exe`) hands over to `rc-launcher.exe` beside it.
Options: `--choose-disc` (another image or release), `--version usa|eu`, `--disc <image> [--setup-only]` (no dialogs,
for scripts). `RC_GAME_BINARY=<path>` starts another game binary.


## Release builds

`tools\release\build.ps1 [-Versions usa,eu]` (MSYS2 as for `setup.ps1`, plus `make` and `diffutils`) builds the
launcher and both games with a minimal static FFmpeg (built once from ffmpeg.org into `C:\msys64\opt\rc-ffmpeg-7.1.1`)
and static libstdc++, collects them with the few DLLs they need in `dist\rc-revenge-pro-windows\`, and zips that folder
(`dist\RC_Revenge_Pro_Re-Amped-<version>-windows-x86_64.zip` and its `.sha256`). These files contain the compiled game
code: they are for releases, never for the repository.

## Checking the decompilation

From an MSYS2 shell:

```sh
tools/setup.sh --oracle <image>   # builds build-oracle (or build-oracle-eu) as well
tools/capture_dumps.sh            # runs the game on a few levels and saves RAM snapshots (game data: kept local)
tools/oracle.sh --all             # every native function against its recompiled original
tools/shadow.sh <level> <seconds> # live comparison during a demo race
```

Prefix with `RC_VERSION=eu` for the Europe version. See `NOTES.md`, "Offline oracle".

## Repository layout

| Path | Contents |
|---|---|
| `decomp/src/` | The decompiled game code, one file per original source unit, plus the oracle setups (`*_fuzz.cpp`) |
| `decomp/vu1/`, `decomp/shaders/` | C++ references of the VU1 programs and the track shader |
| `decomp/oracle/` | The offline oracle |
| `decomp/rc_decomp.*`, `decomp/rc_guest.h` | Registration, guest memory access and the shadow checker |
| `decomp/recordings/` | Controller recordings used in testing |
| `overrides/` | Game-specific runtime overrides (disc access, memory layout, movie streaming) |
| `tools/` | Setup, run, check and analysis scripts |
| `third_party/ps2recomp/` | PS2Recomp's recompiler and runtime, vendored with local changes (`VENDORED.md`) |
| `third_party/ico_platform/` | The fiber layer from ico-pc |
| `third_party/ico_rhi/` | ico-pc's render hardware interface, Vulkan backend (`VENDORED.md`); checked by `tools/rhi_triangle` |
| `third_party/port_engine/` | ps2-port-engine's experimental Vulkan GS renderer (`PS2X_GS_VK=1`) |
| `config.toml`, `config_eu.toml`, `functions_*.csv` | Recompiler configuration and function maps (names and addresses) |
| `docs/` | The detail pages linked from the README |
| `NOTES.md` | The working notes: how everything works, findings, history |
| `RENDERER_PLAN.md`, `ICO_RENDER_STUDY.md` | The native renderer plan and the study behind it |
| `AGENT_USAGE.md` | Log of AI-assisted work on the project |
