# RC Revenge Pro: Re-Amped

A native PC port of the PlayStation 2 game *RC Revenge Pro* (2000), built from a static recompilation of the PS2
executable with all of the game's own code decompiled into C++. It runs at high frame rates and resolutions, in
widescreen, with modern controllers. It plays from a USA (SLUS-20153) or a Europe (SLES-50077) disc, the same game from either.
**Windows 10 or 11, 64-bit.**

## Getting started

1. Download the latest zip from [Releases](https://github.com/BTTFForever/rc-revenge-pro-re-amped/releases) and unzip
   it anywhere.
2. Run `rc-launcher.exe` and choose a disc image of **your own** copy of the game (`.iso`, or `.bin`/`.cue`).

No game files are included. You need a CPU with AVX2 (most from about 2013 on) and a graphics card with Vulkan 1.1
(NVIDIA GTX 600 series or later, AMD and Intel with current drivers); OpenGL 4.6 is the fallback. Saves are kept in
`%LOCALAPPDATA%\rc-revenge-pro\<usa or eu>\game\`, settings in `%APPDATA%\rc-revenge-pro\settings.ini`.

## Features

Everything is set up in the game's own menus, under **Game Options**, and applies at once, mid-race too.

**Picture**
- A native Vulkan renderer, the default: the game's 3D and 2D drawn on the graphics card from the game's own data,
  instead of an emulation of the PS2's graphics chip. If Vulkan cannot start, the game falls back to the emulated chip on
  OpenGL by itself, and **Game Options > Graphics > Renderer** chooses OpenGL (Emulated) for good (at the next start).
- Widescreen (16:9, 16:10, 21:9, or Auto to follow your window or monitor, up to 32:9) that shows more of the track instead of stretching, with the HUD pinned to the
  corners and menus kept in shape.
- Drawn at your window's or monitor's full resolution, with anti-aliasing (FXAA, 2x, 4x) and texture filtering
  options for the 3D world and for text and the HUD. On Vulkan, a graphics card too slow for the chosen anti-aliasing
  at your frame rate gets less of it while it needs to, instead of the picture stalling (your setting is kept).
- High frame rates (up to 240) with Smooth motion, which draws cars and cameras between the game's physics steps.
  Game speed is unchanged.
- V-Sync, adaptive V-Sync and variable refresh (G-SYNC / FreeSync); borderless or exclusive fullscreen at a choice of
  resolutions, down to the PS2's own; no black border.
- HUD and menu scale, split screen side by side, and the intro and movies kept at 4:3.

**Controls**
- Keyboard and gamepads through SDL3, with hot-plugging and full rebinding for every player. Menus always use the
  standard layout, so a driving binding never confirms a menu.
- Analog throttle and brake on the triggers, through the game's own throttle curve.
- Button prompts that match your controller (PlayStation, Xbox or keyboard), or the original PS2 ones.
- DualSense and DualShock 4 light bar, DualSense adaptive triggers that feel the ground, menu haptics, and the Steam
  Controller's speaker playing the game's sound effects.

**Game**
- English, French, German and Spanish from either disc (**Game Options > Language**; Windows' language until you choose).
- Split screen for up to 4 players, and [online races](docs/ONLINE.md) for up to 8 people (home network, virtual network or by address).
- Up to 8 cars in multiplayer races, the developers' hidden debug menus, and a Cheats page with the game's own cheats
  as separate switches (never written to your memory card).
- Native sound: the game's sound drivers and mixer rebuilt for the PC, the same sound with about a third of the
  delay (about 115 ms down to 35-45).
- Safer saves: the memory card is a folder of files written whole or not at all, and a save that fails (a full disk,
  a crash) keeps your previous one.
- **Quit Game** at the end of the main menu, with an "Are you sure?" page.
- The opening movie can be skipped like the logo screens after it, and Back works in the pause menu.
- A loading-screen setting (the original timing, or at least 2 seconds so each one can be seen).
- Fixes for bugs found along the way: see the [release notes](https://github.com/BTTFForever/rc-revenge-pro-re-amped/releases).

## More detail

| Page | What's in it |
|---|---|
| [Display and game settings](docs/DISPLAY.md) | Every Display and Graphics setting, the pause menu, car counts, cheats |
| [Sound](docs/AUDIO.md) | Native sound and what it changes, the Audio latency setting |
| [Controls and controller features](docs/CONTROLS.md) | Devices, bindings, analog triggers, light bar, adaptive triggers, haptics, speaker |
| [Online races](docs/ONLINE.md) | Hosting, joining, what is needed |
| [Environment variables and test aids](docs/TESTING.md) | One-run overrides, logs and the test hooks |
| [Building from source](docs/BUILDING.md) | How the port works, building, the launcher, release builds, checking the decompilation, repository layout |
| [NOTES.md](NOTES.md) | The working notes: how everything works, findings and history |
| [Using this project for your own PS2 port](docs/PORTING_FROM_THIS_PROJECT.md) | What other ports can take from this one, how the work was done, and a starting `CLAUDE.md`; with the [reuse audit](PORTING_REUSE_AUDIT.md) |

## Status

All of the game's own code (1,730 functions) is native C++, checked against the original on both discs' versions. What
remains recompiled is the console SDK and C library. The PS2's I/O processor is no longer emulated in normal play:
pads, memory card and sound are PC code (development builds keep the emulated one as a reference; the releases from 0.5 leave it out). The picture is drawn by
a native Vulkan renderer by default; the
emulation of the PS2's graphics chip on OpenGL stays as the fallback and the reference. The `decomp-exact` branch
keeps the accuracy-first decompilation (tag `decomp-exact-2026-11-22`); `main` is the enhanced port. This is a work in progress: please report problems with your
`session.log`, and after a crash the `crash-<date>-<time>.txt` beside it (in `%LOCALAPPDATA%\rc-revenge-pro\<usa or eu>\logs\`).
The game writes that file itself; nothing is sent anywhere.

## Licence

GPL-3.0 (see [`LICENSE`](LICENSE)), because the PS2Recomp runtime this links against is GPL-3.0.

Some of the project's own files may also be used under the MIT licence: [`LICENSE-MIT-PARTS.md`](LICENSE-MIT-PARTS.md) lists them.

Third-party code in this repository keeps its own licence:

- `third_party/ps2recomp/`: PS2Recomp, GPL-3.0.
- `third_party/ico_platform/`: from ico-pc, MIT; `minicoro/` inside it, MIT or public domain (Unlicense).
- `third_party/ico_rhi/`: from ico-pc, MIT.
- `third_party/port_engine/`: from ps2-port-engine, MIT; `gpu/third_party/smaa/`, SMAA, MIT.

Dependencies fetched at build time (raylib, imgui, rlImGui, ELFIO, toml11, fmt, libdwarf, rabbitizer, Vulkan-Headers,
volk; SDL3 and glslang when no system copy is found) are under their own licences.

The Windows release zip also ships these DLLs, unmodified, from MSYS2:

- `SDL3.dll`: [SDL](https://www.libsdl.org/) 3, zlib licence (sound output, gamepads).
- `libz-1.dll`: zlib, zlib licence.
- `libiconv-2.dll`: GNU libiconv, LGPL-2.1-or-later.
- `libwinpthread-1.dll`: the mingw-w64 winpthreads library, MIT and BSD 3-clause.

The game executable links a minimal FFmpeg 7.1.1 statically (only the MPEG-2 decoder the movies need), under the
LGPL-2.1-or-later, built unmodified from the signature-checked source release by `tools/release/ffmpeg-windows.sh`.
The release zip includes `THIRD-PARTY-NOTICES.txt` (sources, build options, how to rebuild with a modified FFmpeg)
and a `licenses` folder with the LGPL-2.1 text and the DLLs' licences.

## Credits

- [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j and contributors: the static recompiler and runtime.
- The Shadow of the Colossus PS2Recomp fork by LightVelox ([github.com/LightVelox/PS2Recomp](https://github.com/LightVelox/PS2Recomp)):
  the VU1 recompiler, GPU GS backend and threading this project builds on.
- The God of War recomp by KIexster: the render-target renderer and Linux EGL context code in the runtime.
- [ico-pc](https://github.com/nathanialf/ico-pc): the reference for the decompilation approach and the renderer
  plan, and the source of the fiber layer and the render hardware interface (RHI).
- [ps2-port-engine](https://github.com/danielgomesvieira2000/ps2-port-engine): the experimental Vulkan GS renderer.
- [SDL](https://www.libsdl.org/) (SDL3, zlib licence) by Sam Lantinga and contributors: the sound output and the
  gamepads.
- [FFmpeg](https://ffmpeg.org/) (LGPL-2.1-or-later) by the FFmpeg developers: the movies' MPEG-2 decoding.
- ghidra-emotionengine-reloaded: Ghidra support for the Emotion Engine, used during analysis (not needed to build).

## Disclaimer

This is an unofficial fan project. It is not affiliated with, endorsed by or connected to the original developers,
publishers or rights holders of *RC Revenge Pro*, or to Sony Interactive Entertainment. "RC Revenge Pro" and
"PlayStation" are trademarks of their respective owners. No copyrighted game data is included or distributed; you
must own the game to use this.
