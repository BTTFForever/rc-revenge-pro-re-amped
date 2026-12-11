**RC Revenge Pro: Re-Amped** is a native PC port of the PlayStation 2 game *RC Revenge Pro* (2000), built from a static recompilation of the PS2 executable with all of the game's own code decompiled into C++. It runs at high frame rates and resolutions, in widescreen, with modern controllers.

**New in v0.4.0: a native Vulkan renderer, a much clearer picture, and native sound, controllers and memory cards.** Windows only (Windows 10 or 11, 64-bit).

## A clearer picture

- **Drawn at your window's full resolution.** The PS2 drew half-height fields (640x224 in the USA version, 640x256 in Europe) that were stretched to fill the screen. The game is now drawn at the full size it takes up in the window or on your monitor, so vertical detail is no longer halved. Edges, text and distant scenery are far sharper than in v0.3.0.
- **Anti-aliasing** (**Game Options → Display → Graphics... → Anti-aliasing**): Off, FXAA, 2x or 4x. It replaces the old 1x-6x scale.
- **Texture filters** (**Graphics... → Texture filter** and **Text and HUD filter**). The 3D world can use the game's own filtering, nearest, or anisotropic filtering from 2x to 16x, which keeps roads and floors sharp into the distance. Text, the HUD and menus can be the original soft look, sharp, or nearest.

## A native Vulkan renderer

- **The game's 3D and 2D are drawn on the graphics card from the game's own data,** instead of through an emulation of the PS2's graphics chip. It is the new default.
- **OpenGL stays as a fallback.** If Vulkan cannot start, the game switches to OpenGL by itself. **Graphics... → Renderer** chooses OpenGL for good (from the next start).
- **Slow graphics cards are looked after.** If the card can't keep up with the chosen anti-aliasing, the game steps it down (4x → 2x → FXAA → off) instead of stuttering.
- **Smoother presentation.** Frames are shown through a modern flip-model swap chain, and Variable refresh now paces frames evenly on FreeSync and G-SYNC screens.

## Native sound, controllers and memory cards

The PS2's I/O processor is no longer emulated in normal play: sound, controllers and memory cards are now PC code.

- **Native sound** through SDL3, matched to the original's levels and mix. The emulated sound engine stays available as a fallback: set `audio_engine=emu` in `settings.ini`.
- **Safer saves.** Each memory card file is written whole or not at all, and the game keeps a backup of your previous save. A save interrupted by a full disk or a crash leaves your last good save in place.

## Also new

- **Quit Game** at the end of the main menu, with an "Are you sure?" page.
- **Movies and splash screens at 4:3** with black bars, whatever the aspect ratio.
- **Loading screens** (**Game Options → Display → Loading screens**). A loading movie now stays at least 2 seconds (it often flashed by in a few frames). Choose **Original** for the old behaviour.

## Fixes

- **After the last race of a championship cup, the game no longer gets stuck at the trophy stand.** The podium was built from the wrong data: the cars were missing from the pedestals, and the camera path back to the menus was overwritten, so the menus never came back. This affected v0.3.0 too.
- At frame rates above 60, effects and HUD animations ran too fast: the bouncy bomb and rocket spun faster, glows pulsed faster, and flickers and fades ended early. They now keep the game's speed at any frame rate.
- At high frame rates, colour tints on cars could build up, and the shield shimmer ran too fast.
- At high frame rates, race positions were worked out on every drawn frame. They are now worked out once per game step, as on the PS2.
- The menu music no longer starts under a loading screen.
- The Steam Controller's "lizard mode off" message is sent once, instead of every 3 seconds.

## Upgrading from v0.3.0

Unzip the new version into its own folder, or over the old one, and start `rc-launcher.exe`. Your disc choice, saves and settings are kept: they are stored outside the program folder. Your existing memory cards are read as before.

The old **Scale** setting is replaced by **Anti-aliasing**, since the resolution now follows the window.

## You need your own copy of the game

No game files are included. On the first start the launcher asks for a disc image of **your own** RC Revenge Pro disc:

- **USA** (SLUS-20153) or **Europe** (SLES-50077)
- `.iso`, or `.bin`/`.cue`. A `.bin` is converted to an `.iso` once, which needs about 700 MB of free space. An `.iso` is read where it is.

The launcher checks the image is one of those two releases and copies only the game's executable from it. It keeps that copy with your saves. After the first start it goes straight into the game.

## Requirements

- **Windows 10 or 11, 64-bit.**
- **A CPU with AVX2.** That's most CPUs from about 2013 on: Intel Haswell or AMD Ryzen and newer.
- **Vulkan 1.1 graphics**: NVIDIA GTX 600 series or later, or AMD and Intel with current drivers. OpenGL 4.6 is the fallback. On laptops with hybrid graphics, the dedicated GPU is requested automatically.

## Getting started

1. Download `RC_Revenge_Pro_Re-Amped-v0.4.0-windows-x86_64.zip` and unzip it anywhere.
2. Run `rc-launcher.exe`.
3. Choose your disc image when asked.

To switch to another disc image or release later, run `rc-launcher.exe --choose-disc`.

Windows may show a SmartScreen warning because the program is not signed (More info → Run anyway). Some antivirus programs flag new unsigned programs by heuristics; if yours quarantines a file, restore it and allow the folder.

## Where things are kept

| What | Where |
|---|---|
| Saves (memory cards) | `%LOCALAPPDATA%\rc-revenge-pro\<usa or eu>\game\mc0`, `mc1` |
| Settings | `%APPDATA%\rc-revenge-pro\settings.ini` |
| Last run's log | `%LOCALAPPDATA%\rc-revenge-pro\<usa or eu>\logs\session.log` |

When reporting a problem, please include `session.log`. If the game crashes, the launcher shows where it is.

## Known issues

- Tested on one machine so far (Windows 11, NVIDIA RTX 2070 SUPER), with a DualSense and a Steam Controller. Reports from AMD and Intel graphics, and from other controllers, are especially welcome.
- Xbox controllers' impulse triggers are not used yet: they need testing on a real Xbox controller first. Rumble works as before.

## Licences

The zip includes `THIRD-PARTY-NOTICES.txt` and a `licenses` folder: FFmpeg (LGPL 2.1, used to play the game's movies), SDL3, zlib, iconv and winpthreads.

## Checksum

SHA-256 of the zip: see the attached `.sha256` file.
