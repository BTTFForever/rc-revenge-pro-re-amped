RC Revenge Pro: Re-Amped (Windows)
==================================

A native PC port of the PlayStation 2 game RC Revenge Pro, built from the decompilation at
https://github.com/BTTFForever/rc-revenge-pro-re-amped

It contains no game data. You need your own copy of the game: a disc image of the USA (SLUS-20153) or
Europe (SLES-50077) release, as a .iso or a raw .bin/.cue dumped from your disc.

Playing
-------
1. Unzip this folder anywhere (keep the files together).
2. Start rc-launcher.exe. On the first run it asks for your disc image, checks it is the USA or Europe
   release, and copies only the game's executable from it. A .bin is converted to an .iso once.
3. Later runs go straight into the game. Both releases play the same, each with its own saves. To use another
   image: rc-launcher.exe --choose-disc (or --version usa / --version eu once both are set up).

Settings are in the game's own menus, and in a race under the pause menu's Game Options:
- Game Options > Display: window or fullscreen, aspect ratio (Auto follows your window or monitor), HUD and menu size,
  split screen, button prompts, loading screens
- Game Options > Graphics: renderer (Vulkan (Native), or OpenGL (Emulated) if Vulkan gives trouble; applies at the next
  start), frame rate, smooth motion, V-Sync, variable refresh, anti-aliasing, texture filters
- Game Options > Language: English, French, German or Spanish (Windows' language until you choose)
- Game Options > Controls: keyboard and gamepads for each player, light bar, trigger effects, menu haptics, controller
  speaker
- Game Options > Audio Setup: volume, audio latency
- Game Options > Cheats...: the game's own cheats as switches
F11 toggles fullscreen. During the opening movie and logos, Cross goes to the next screen and Start skips them all.
In the pause menu Triangle goes back, and from its first page resumes the race. On an Xbox-style gamepad Cross is A and
Triangle is Y.

Steam Controller: if it still moves the mouse or types while you play, exit Steam (tray icon) and start the game
again. Steam's Desktop Layout does this while Steam is running, and the game can't turn it off.

Requirements: Windows 10 or 11 (64-bit), a CPU with AVX2 (about 2013 or later), a graphics card with Vulkan 1.1 (NVIDIA GTX 600 series or later, AMD and Intel with current drivers); OpenGL 4.6 is the fallback.

Files
-----
- Settings: %APPDATA%\rc-revenge-pro\ (settings.ini, launcher.ini)
- Saves (memory cards), logs, shader cache: %LOCALAPPDATA%\rc-revenge-pro\usa or \eu
  (game\mc0, game\mc1; logs\session.log, the previous run's in session.prev.log, crash reports beside them)
  game\replaced-tracks, if there: old versions of Track Editor tracks you overwrote, left over from earlier versions;
  the game does not use them
- Icon: the game draws its window icon from your disc's memory card icon (icon.ico in that folder) on the
  first run; the launcher then adds a Start menu shortcut, "RC Revenge Pro Re-Amped", with it.
If the game stops unexpectedly, the launcher says so and names a crash report (logs\crash-<date>-<time>.txt). Nothing is
sent anywhere; please include that file, and session.log, when reporting it.

Some antivirus programs flag new, unsigned programs like this one by heuristics. If yours quarantines a file,
you can restore it and allow this folder.

Licence: GPL-3.0 (LICENSE.txt). RC Revenge Pro is a trademark of its owners; this project is not affiliated with them.
SDL3.dll is SDL (https://www.libsdl.org/, zlib licence): the sound output and the gamepads.
The movies are decoded by FFmpeg (https://ffmpeg.org/, LGPL-2.1-or-later), linked statically. See
THIRD-PARTY-NOTICES.txt and the licenses folder for every third-party component, its licence and its source.
