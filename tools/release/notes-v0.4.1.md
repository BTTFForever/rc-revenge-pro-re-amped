# RC Revenge Pro: Re-Amped v0.4.1

A minor update and bug fix release.

## Fixes

- **The monitor no longer goes to sleep while you play** (issue #1). Controller input doesn't count as activity to Windows, so the screensaver and display sleep could kick in mid-race, mostly on the OpenGL renderer. The game now keeps the display awake while it runs, and lets go when it's minimised or closed.
- **Adaptive triggers stay free when you drive with buttons** (issue #1). The DualSense trigger resistance and vibration went to the triggers even if you accelerated with Cross and braked with Square. They now only apply while you actually drive with the triggers: pull one and they come on straight away; after about 3 seconds of driving with buttons they go slack and quiet.
- **Vulkan validation logging** now counts warnings as well as errors, logs each message once with its text, and says when the validation layer isn't installed (for testers; see docs/TESTING.md).

## Smoother at any refresh rate

- The game's logic now runs at a steady 59.94 Hz in both versions (the European version used to run at 50), while everything you see moves at your monitor's own rate.
- Cars, wheels, scenery, rockets and other projectiles, the camera, smoke, glow, rain, dust, texture animations, menus, the podium, credits and the HUD now move evenly at 60, 120, 144 or 240 fps, and still look right at low frame rates.
- Sound fades, rumble and the engine pitch keep their original timing at any frame rate.
- Races themselves are unchanged. `RC_REALTIME=0` brings back the old timing.

## Sharper Vulkan picture

- The 3D world, cars and effects are now drawn from the game's exact positions instead of the PS2's 1/16-pixel grid, so distant geometry and slow camera moves no longer step, most visibly at 1440p and 4K. No measurable cost. `RC_VK_SUBPIXEL=0` turns it off.

## Upgrading from v0.4.0 or earlier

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

1. Download `RC_Revenge_Pro_Re-Amped-v0.4.1-windows-x86_64.zip` and unzip it anywhere.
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
