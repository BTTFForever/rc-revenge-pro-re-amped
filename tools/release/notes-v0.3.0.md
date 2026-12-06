**RC Revenge Pro: Re-Amped** is a native PC port of the PlayStation 2 game *RC Revenge Pro* (2000), built from a static recompilation of the PS2 executable with all of the game's own code decompiled into C++. It runs at high frame rates and resolutions, in widescreen, with modern controllers.

**New in v0.3.0: controller features, cheats and smoother high frame rates.** Windows only (Windows 10 or 11, 64-bit).

## Controllers

The light bar, triggers, menu haptics and speaker can each be switched off or adjusted in **Game Options → Controls**.

- **Light bar (DualSense / DualShock 4).** It shows each player's car colour and the start lights, flashes for pickups, hits and laps, and strobes for heavy weapons. At the finish it turns gold, silver or bronze. It dims when paused and is lime in the menus.
- **Adaptive triggers (DualSense).** Both triggers get heavier with speed and with the car's suspension, and are free at a standstill. The ground changes the feel: sand and loose ground are heavier, slippery ground lighter, and the triggers go slack in the air. They vibrate for boost, weapon hits and crashes.
- **Analog throttle and brake.** Accelerate and Brake are analog by default on RT and LT, so the game's own throttle curve, start boost and brake lights apply. Older settings are moved over automatically.
- **Separate menu controls.** Menus always use the standard layout, so a trigger bound to Cross for driving never confirms in a menu. Your own bindings apply while driving.
- **Menu haptics.** A light tick on the pad that pressed, for moving, changing values, confirming and going back. One strength setting. Race rumble is exactly as the game sends it.
- **Steam Controller speaker.** The game's sound effects also play through the Steam Controller's haptic pads.

## Also new

- **Cheats page** (**Game Options → Cheats...**). The game's own cheats as separate switches: Every vehicle, Every track, Reversed tracks, Mirror mode and Every championship. Unlock what you want and earn the rest, or start from scratch. They apply at once, lock again when switched off, and never change your memory card.
- **Low-latency audio** (**Audio Setup → Audio latency: Low**). Keeps about 21 ms of sound buffered instead of 43, so the game's sound is closer to the picture and to the controller. On a slow PC, Normal may click less.
- **Smoother high frame rates.** Frames now reach the window directly on the GPU instead of being copied through RAM. On the test machine (fullscreen, 4x resolution, V-Sync, 120 fps) the window went from about 45–58 to 120 frames a second.
- **Icon.** The window, taskbar and Start menu shortcut use the van from the game's memory card icon, read from your own disc on the first run. No game art is included.
- **Window title** now reads "RC Revenge Pro: Re-Amped", with the version you are playing and its disc code.

## Fixes

- The speedometer bar no longer flashes to full during races.
- On the pause menu's Controls page, Left and Right no longer change the row above the highlighted one.

## Upgrading from v0.2.0

Unzip the new version into its own folder, or over the old one, and start `rc-launcher.exe`. Your disc choice, saves and settings are kept: they are stored outside the program folder.

## You need your own copy of the game

No game files are included. On the first start the launcher asks for a disc image of **your own** RC Revenge Pro disc:

- **USA** (SLUS-20153) or **Europe** (SLES-50077)
- `.iso`, or `.bin`/`.cue`. A `.bin` is converted to an `.iso` once, which needs about 700 MB of free space. An `.iso` is read where it is.

The launcher checks the image is one of those two releases and copies only the game's executable from it. It keeps that copy with your saves. After the first start it goes straight into the game.

## Requirements

- **Windows 10 or 11, 64-bit.**
- **A CPU with AVX2.** That's most CPUs from about 2013 on: Intel Haswell or AMD Ryzen and newer.
- **OpenGL 4.6 graphics**, which current NVIDIA, AMD and Intel drivers provide. On laptops with hybrid graphics, the dedicated GPU is requested automatically.

## Getting started

1. Download `RC_Revenge_Pro_Re-Amped-v0.3.0-windows-x86_64.zip` and unzip it anywhere.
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

## Checksum

SHA-256 of the zip: see the attached `.sha256` file.
