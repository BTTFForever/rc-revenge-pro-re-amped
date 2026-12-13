# RC Revenge Pro: Re-Amped v0.4.2

A minor update and bug fix release.

## Fixes

- **Spinning scenery turns the right way** (issue #2). Some objects the game rotates by its own matrix, such as the tornado, were rebuilt from their angles and turned on the wrong axis. They now keep the game's own rotation.
- **Effects drawn at the frame's time.** Weapon effects, dust, rain, splashes and the other visual effects now move evenly at any frame rate, like the cars and scenery already did in 0.4.1. Their timing and the races themselves are unchanged.
- **Vulkan validation** (for testers): loader messages are counted apart from validation messages, and validation runs no longer stop on a crash box when the validation layer itself fails. See docs/TESTING.md.

## Track Editor: see the whole track

- The editor now draws the whole 16 x 16 grid and your whole track while you build, not only the 7 x 7 area around the cursor.
- **Track Editor > Options > View range** switches between **Whole track** (the new default) and **Original**. The choice is saved in settings.ini.

## Upgrading from v0.4.1 or earlier

Unzip the new version into its own folder, or over the old one, and start `rc-launcher.exe`. Your disc choice, saves and settings are kept: they are stored outside the program folder. Your existing memory cards are read as before.

Coming from v0.3 or earlier: the old **Scale** setting is replaced by **Anti-aliasing**, since the resolution now follows the window.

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

1. Download `RC_Revenge_Pro_Re-Amped-v0.4.2-windows-x86_64.zip` and unzip it anywhere.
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
- A crash was reported when saving a Track Editor track that uses the whole size allowance. We could not make it happen: full-size tracks, with and without special pieces, saved and loaded in both versions. If it happens to you, please report your exact steps.
- Xbox controllers' impulse triggers are not used yet: they need testing on a real Xbox controller first. Rumble works as before.

## Licences

The zip includes `THIRD-PARTY-NOTICES.txt` and a `licenses` folder: FFmpeg (LGPL 2.1, used to play the game's movies), SDL3, zlib, iconv and winpthreads.

## Checksum

SHA-256 of the zip: see the attached `.sha256` file.
