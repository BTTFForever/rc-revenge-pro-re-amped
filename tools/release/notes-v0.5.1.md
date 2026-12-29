# RC Revenge Pro: Re-Amped v0.5.1

A smaller update that helps the game run on more PCs, with new screen options and a round of fixes.

## Runs on more PCs

- **Intel Arc and 11th generation Intel graphics** can now use the Vulkan (Native) renderer. Before, the game always fell back to OpenGL on them, because they lack a feature that a small part of the renderer asked for. They work the 3D out on the processor instead of the graphics card, which costs some speed. We could only imitate such a card here, so please tell us how it runs on yours.
- **Windows user names with accents** (José, Müller) no longer stop the game from starting.
- **The launcher tells you what went wrong** when the game stops with an error, and warns you if your processor is too old or your disc image is incomplete.

## Screen and picture

- **New: Resolution**, in Game Options > Display: Auto, 480p to 2160p, or Original PS2 (640 x 480).
- **Screen mode** is now Window, Borderless or Exclusive. Borderless leaves your monitor as it is and scales the picture. Exclusive switches the monitor to the resolution you chose, if it has it.
- **The mouse pointer hides** after two seconds without moving.
- **Europe:** the picture was about 6% too flat. It now has the same shape as the USA version's.
- **Split screen in the rain:** player 2 now gets rain everywhere. Before, it only fell near player 1.
- **OpenGL (Emulated) on AMD and Intel cards** now draws track textures in a safer way.

## Controllers and keyboard

- **The race pauses** if the controller you are using disconnects, or if you switch to another window.
- **With two controllers connected, both work** in a one-player race. The second one did nothing before.
- **On Vulkan, more keys can be assigned**: the numpad, Caps Lock, Scroll Lock, Num Lock, Print Screen, Pause and Menu.

## Fixes

- With the window minimised, the game slowed to a crawl and used more and more memory.
- If the graphics driver stops or is reset, the game now closes with a message instead of freezing on the last picture.
- A crash or a full disk while settings are being saved can no longer lose them.
- Saving a track whose name differs only in capitals (TRACK1 and Track1) replaced the first one without asking.
- More than 16 tracks on one memory card could damage the game's memory. The game lists the first 16.
- Your Windows user name is taken out of the log files, since we ask you to post them.
- Vulkan starts a little faster from the second start on.

## Upgrading from v0.5.0 or earlier

Unzip the new version into its own folder, or over the old one, and start `rc-launcher.exe`. Your disc choice, saves, tracks and settings are kept: they are stored outside the program folder.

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

1. Download `RC_Revenge_Pro_Re-Amped-v0.5.1-windows-x86_64.zip` and unzip it anywhere.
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
| Crash reports | `%LOCALAPPDATA%\rc-revenge-pro\<usa or eu>\logs\crash-<date>-<time>.txt` |

When reporting a problem, please include `session.log`, and the crash report if there is one.

## AMD and Intel players: we need you

The Vulkan renderer has only been tested on one machine so far: Windows 11 with an NVIDIA RTX 2070 SUPER. If you have an **AMD or Intel** graphics card, a laptop or a handheld, please tell us how it runs, good or bad. Your graphics card, driver version and `session.log` help most. If Vulkan gives you trouble, try **OpenGL (Emulated)**.

## Known issues

- With 4x anti-aliasing, the game can stutter for a moment when several cars change into boats close to the camera.
- A single frame can still come late now and then at high frame rates.
- **Black rain** was reported by one player. We have not been able to make it happen yet. If you see it, please tell us your graphics card, driver version and renderer, and attach `session.log`.
- A crash was reported when saving a Track Editor track that uses the whole size allowance. Full tracks saved without a crash in both versions in our tests. If it happens to you, please send the crash report.
- Xbox controllers' impulse triggers are not used yet: they need testing on a real Xbox controller first. Rumble works as before.

## Licences

The zip includes `THIRD-PARTY-NOTICES.txt` and a `licenses` folder: FFmpeg (LGPL 2.1, used to play the game's movies), SDL3, zlib, iconv and winpthreads.

## Checksum

SHA-256 of the zip: see the attached `.sha256` file.
