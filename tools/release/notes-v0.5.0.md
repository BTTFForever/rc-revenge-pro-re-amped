# RC Revenge Pro: Re-Amped v0.5.0

A big update: the Vulkan renderer is now fully native, races are much smoother, and split screen has had a lot of attention.

## Native Vulkan renderer

- On Vulkan, the game's 3D and 2D are now drawn straight from its own data on your graphics card, instead of through an emulation of the PS2's graphics chip.
- The renderers have new names: **Vulkan (Native)**, the default, and **OpenGL (Emulated)**, the fallback. Choose with **Game Options > Graphics > Renderer**.

## Smoother at high frame rates

- **No more repeated frames with V-Sync.** When the frame rate matched the monitor's refresh rate, the game's clock drifted against the screen, so frames were shown twice and others skipped. The game now stays in step. On our test PC at 120 fps, level 4 went from about 540 late frames a lap in v0.4.2 to none in the lap and a half we measured.
- **Better at 240 fps**: far fewer late frames, thanks to a more accurate timer and less work for the graphics driver.
- **Animated scenery moves on every frame**: creatures, trees and machines, and the cars' aerials. Before, they moved in steps.
- **No more wobble or jitter** in distant scenery, car shadows, particles, effects that follow a car, weapons in flight and the race panels sliding in. These were placed on whole PS2 pixels or world units.

## Split screen

- **3-2-1-GO** is one countdown in the middle of the screen in both layouts. It used to slide in from the right one above the other, and was drawn twice side by side.
- **Side by side**: the two halves meet with no black bar, and the map no longer shifts about when cars drive near its edge.
- **One above the other**: the race displays keep their shape on wide screens instead of being stretched.
- Split screen uses less of your processor.

## Screen and menus

- **Aspect ratio: Auto** follows your window or monitor, from 4:3 to 32:9.
- **Graphics** is now its own page in Game Options. Display holds the layout on screen; Graphics holds quality and smoothness.
- **The opening movie can be skipped**: Cross goes to the next screen, Start skips them all. The black line across the opening logos on Vulkan is gone.
- **Back** works in the pause menu, and resumes the race from its first page.

## Track Editor

- The grid lines no longer wobble as the view moves.
- The panels sit at the sides of the screen on wide displays.
- **Multiplayer Race**: the page where each player picks a car shows its list again. With split screen set to Vertical, the list was missing and the box was broken in two.
- After a side-by-side race on your own track, the editor fills the screen again. The grid used to cover only a strip in the middle.
- Overwriting a track under a new name no longer leaves a stray backup on the memory card.

## Races: one change to know about

Computer cars used to get simpler ground physics when no camera could see them, so a race could go differently on a wider screen. Every car now always gets the full physics. In our tests the computer cars' total times moved by up to about 4%, some faster and some slower.

## If the game crashes

The game now writes a crash report, `crash-<date>-<time>.txt`, next to its log. It says what the game was doing, where it failed, and your graphics card and settings. **Nothing is sent anywhere**, and your Windows user name is left out of the paths. Please attach it if you report a crash.

## Also changed

- The F5 and F9 save states are gone from the release, because loading one during a race could freeze the game. Normal saving is not affected.
- The emulated PS2 sound processor is no longer included. Sound has been native since v0.4.

## Upgrading from v0.4.2 or earlier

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

1. Download `RC_Revenge_Pro_Re-Amped-v0.5.0-windows-x86_64.zip` and unzip it anywhere.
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

The new renderer has only been tested on one machine so far: Windows 11 with an NVIDIA RTX 2070 SUPER. If you have an **AMD or Intel** graphics card, a laptop or a handheld, please tell us how it runs, good or bad. Your graphics card, driver version and `session.log` help most. If Vulkan gives you trouble, try **OpenGL (Emulated)**.

## Known issues

- With 4x anti-aliasing, the game can stutter for a moment when several cars change into boats close to the camera.
- A single frame can still come late now and then at high frame rates.
- The Europe version's picture is about 6% flatter than the USA version's. We plan to correct it in a later version.
- A crash was reported when saving a Track Editor track that uses the whole size allowance. Full tracks saved without a crash in both versions in our tests. If it happens to you, please send the crash report.
- Xbox controllers' impulse triggers are not used yet: they need testing on a real Xbox controller first. Rumble works as before.

## Licences

The zip includes `THIRD-PARTY-NOTICES.txt` and a `licenses` folder: FFmpeg (LGPL 2.1, used to play the game's movies), SDL3, zlib, iconv and winpthreads.

## Checksum

SHA-256 of the zip: see the attached `.sha256` file.
