# Environment variables and test aids

[Back to the README](../README.md)

For one run, an environment variable overrides the settings file, and several switches exist for testing and comparing. `PERF_INVESTIGATION.md` records each performance change, how it was checked and what it gained.

Overrides: `RC_ASPECT=16:9` (`4:3`, `16:9`, `16:10`, `21:9` or `auto`: the window's shape; `PS2X_WINDOW_SIZE=1280x360` gives a 32:9 window), `RC_DRAW3D=records` (Vulkan: the 3D's triangles computed on the processor, way A, instead of on the graphics card, way B, the default; `gpu`: way B by name, `RC_DRAW3D_GPU=trdr,env,water,terdr,skin` limits it to some programs; `packets`: the 3D as PS2 packets; `check`: records, each compared with its packet at every use, differences in the log), `RC_DRAW2D=packets` (the HUD, fonts and menu boxes as PS2 packets instead of native draws, to compare; `records`: native even beside the emulated GS, for clips), `RC_WHOLE_PIXELS=1` (Vulkan, to compare: things that move keep the PS2's steps of whole pixels, the Track Editor's grid lines, the drawn camera, the cars' shadows, the effects, the HUD's slide-in; the cars at their exact places), `RC_HUD_SCALE=<50..100>`, `RC_HUD_PLACE=1` (a line whenever a HUD element's place on the screen changes), `RC_CRASH_TEST=<game|reader|window>-<null|call|stack|abort|terminate|heap|fastfail>[@<n>]` (Windows: the game crashes on purpose, on that thread and in that way, the n-th time it gets there, 600 by default; `game` only in a race), `RC_VFX_TRACE=countdown` (where each picture of 3-2-1-GO lands: x, y and width in PS2 pixels), `RC_MENU_SCALE=<50..100>`, `RC_BUTTON_PROMPTS=ps2|match|off`, `RC_ANTIALIAS=off|fxaa|2x|4x`, `RC_HUD_FILTER=original|sharp|nearest`, `RC_TEXTURE_FILTER=original|nearest|aniso2|aniso4|aniso8|aniso16`,
`PS2X_FULLSCREEN=1`, `PS2X_REFRESH_HZ=<n>`, `RC_INTERP=0`, `RC_OVERSCAN=0` (the PS2 picture with its black border, see below), `RC_FULL_FRAME=1`, `PS2X_VSYNC=off|on|adaptive`, `PS2X_VRR=0|1`,
`PS2X_PAD1_DEVICE`/`PS2X_PAD2_DEVICE=auto|keyboard|pad1|...|keyboard+pad1|none`, `PS2X_BIND_<BUTTON>=<key>` (player 1's keyboard),
`PS2X_GAMECONTROLLERDB=<gamecontrollerdb.txt>` (extra SDL mappings).
`PS2X_VRR_LOCK=0` presents each picture as it comes under variable refresh instead of on the game's field grid. `PS2X_VSYNC_LOCK=0`: with V-Sync on or adaptive, the game's fields no longer kept in step with the screen (`PS2X_VSYNC_LOCK_LOG=1` logs each picture: seconds, how far off in fields, the interval in us). `RC_EXACT_WAIT=0`: the game thread waits for a field with a condition variable as before, not the high-resolution timer. `RC_HITCH_LOG=<ms>` logs every stage of a picture (the game's work, its waits, the reader, the window's drawing) that took longer, with the part of it spent on a processor. `PS2X_PAD_TIMING=1` logs any gamepad update taking 2 ms or more and each Steam Controller lizard-mode send (frame
dips); `PS2X_STEAM_LIZARD_REFRESH=<seconds>` resends the lizard-mode-off reports at that interval (default: once, on connect).
`PS2X_PRESENT_LOG=<file>` writes the window's presentation once a second (presents and game fields per second, mean
and longest gap, swap interval, VRR, monitor rate, then the path: `gl` or `dxgi`; with `dxgi` also the longest
present in ms (the copy and `Present`) and, from the swap chain's frame statistics, pictures that reached the screen
per second, the screen's refreshes per second, refreshes that showed no new picture (`stale_refreshes`: with
variable refresh working, near 0), presents that were never shown (`dropped`) and `composition` (0 composed by the
desktop, 1 overlay, 2 none, -1 unknown)). `PS2X_PRESENT_DXGI=0` presents with OpenGL's own SwapBuffers instead of the
DXGI flip-model swap chain (the default on Windows when the driver has WGL_NV_DX_interop2; the session log's
`[present] DXGI flip model ...` or `[present] OpenGL SwapBuffers (...)` line says which and why; NOTES "DXGI
presentation"); with DXGI a `shot <name>` also saves what the swap chain was given as `<name>.dxgi.png`. Under
`RC_RENDERER=vk` (the Vulkan window, NOTES "Vulkan R1") the path column is `vk`, followed by the longest present call in
ms (the frame's GPU submission and the swapchain's present), four `-` and, in the composition column, the swapchain's
present mode (`fifo`, `fifo_relaxed`, `immediate`, `mailbox`); `PS2X_FRAME_TIMES` has the same columns there, with
`source_sequence` the native picture's display cycle (the emulated GS picture's sequence when that is shown, F7),
`new_source` 0 for a repeated picture, and `shared` 0; a `shot <name>` reads back the window as drawn. With
`RC_VK_PICTURE=native` the emulated GS draws nothing and VU1 programs are not run (NOTES "Vulkan R2"; the log's
`[gs-off]` lines): `RC_VK_GS=on` keeps the emulated GS beside the native renderer (F7 then shows its picture, and
`RC_VK_SHOT_DIR` writes pairs; `RC_FRAME_RECORD` and `RC_VK_GS_PICTURE=always` keep it too, `RC_VK_GS=off` turns it off
even then), `RC_VK_VU1=on` keeps the VU1 programs running with the GS off, and `RC_GS_PATH1_CHECK=1` (any renderer)
counts the PATH1 packets, the SIGNAL / FINISH / LABEL writes in them and the EE's accesses to VU1 memory
(`[path1-check]` lines: the evidence that VU1's output reaches nothing the game reads). The frame reader of
`RC_VK_PICTURE=native` works on several threads inside a VIF1 kick (NOTES "Vulkan R3"; the log's `[vk-native] inside a
VIF1 kick: ...` line says what it chose, and the `[vk-native] cycles a-b: stages ...` lines give the time by stage):
`RC_VK_READER_PIPE=0` keeps the VIF1 reader on the reader's own thread (`=1` forces the second thread; by default on
with 3 or more logical processors), `RC_VK_READER_WORKERS=<0-8>` sets the number of worker threads for the track's
triangles (by default 3 with 12 or more logical processors, 2 with 8, 1 with 4, else 0); both at 0 is the reader of
R2. `RC_VK_READER_PLAN=vif|reader|own` chooses the thread that decodes a kick into the workers' plan while the
VIF thread executes it (its own thread `rc-plan` by default with 8 or more logical processors, else the reader's;
`vif`: the VIF thread first decodes, then executes). `RC_TEST_AFFINITY_MASK=<hex>` (a test switch) confines the process to those logical processors when the native
picture starts (the default counts follow it), for runs that stand in for a smaller machine. `rc_replay <dump> --consumer lists` takes `--workers <n>`,
`--pipe` and `--plan vif|reader|own` for the same threads offline. The native picture is drawn at the picture's size in
the window by default (the enhanced picture, NOTES "Vulkan R4: picture features"; the log's `[vk-native] render scale
...` line gives the scale and the targets, `[vk-host] native picture ... shown ...` how it reaches the window: one to
one, with FXAA, the supersampling resolve, or scaled): `RC_VK_RESOLUTION=native` draws the exact picture instead (640 x
240, 256 in Europe, as the PS2 draws it; the Anti-aliasing and texture filter settings do not apply to it),
`PS2X_GS_HW_TARGET=<w>x<h>`, `RC_ANTIALIAS`, `RC_HUD_FILTER`, `RC_TEXTURE_FILTER` and `RC_OVERSCAN=0` act as on the GL
path, and `RC_VK_BLEND=read` keeps the exact blend at the larger size (slow: a barrier a triangle). The `[vk-native]
presenter cycles ...` line ends with the time of the window's own pass and the targets' size. The renderer (NOTES
"Vulkan as the default"): `RC_RENDERER=vk|gs` for a run, else settings.ini's `renderer=vulkan|opengl`, else Vulkan
(the log's `[vk-host] renderer: ...` line says which and why). Not named by `RC_RENDERER`, Vulkan is the full native
picture (`RC_VK_PICTURE=native`, `RC_VK_READER=fast`; each may still be set, `RC_VK_PICTURE=gs` or
`RC_VK_READER=strict` for the old pieces); `RC_RENDERER=vk` keeps every `RC_VK_*` at its old default (the emulated GS
picture in the Vulkan window unless `RC_VK_PICTURE=native`), so older test scripts mean what they meant.
`RC_VK_TEST_LOST=<n>` ends the game as if the graphics device were lost at the n-th picture (exit status 4);
`ICO_VK_FAKE_NO_FLOAT64=1` plays a card without 64-bit floats in shaders (Intel Arc). `PS2X_PAUSE_ON_FOCUS=0|1`: whether losing the
focus pauses a race (off by default when a test plays the pads).
`RC_VK_TEST_FAIL=init` (Vulkan not started) or `=native` (the native renderer refused after the device was made) fakes
a failure: the run falls back to OpenGL (`[vk-host] Vulkan could not start ...`), as it does when the Vulkan loader
finds no driver (`VK_LOADER_DRIVERS_SELECT=*none*` shows that one for real). The slow-GPU guard of the enhanced
picture (`[vk-guard]` lines; `platform/gpu_guard.h`): `RC_VK_GPU_GUARD=0` turns it off, and
`RC_VK_GPU_GUARD_TEST_SLOW=<ms>` plays a slower GPU (that many ms more for each list per million target pixels, waited
for in the frame: 2.5 takes level 18 at 4x on a fast card from 4x to FXAA). `rc_replay <dump>
--consumer live2d` draws the enhanced picture with `RC_REPLAY_SCALE=<x>[x<y>]` in the environment (not judged: there is
no reference at another size; `RC_REPLAY_HUD_FILTER=<0-2>`, `RC_REPLAY_TEX_FILTER=<0-5>` the filter options) and with
`RC_REPLAY_SCALE_DIR=<dir>` writes every `RC_REPLAY_SCALE_EVERY`'th (default 60) cycle's picture there as
`c<cycle>.png`, scaled or exact, so the two can be compared on the same lists. With V-Sync off (and no variable refresh) the window presents once per game field,
half way into it, which reduces repeated and skipped pictures (`PS2X_PRESENT_PHASE=<0-0.99>` another point
in the field, `off` the old fixed-rate cap; see NOTES "Frame pacing"). `PS2X_PAD_LIVE=<file>` drives a running game from a test: lines
`<buttons hex> <hold ms> <gap ms> [port]` appended to the file are pressed in order on pad port 0 (or 1, player 2)
(0x0008 start, 0x4000 cross, 0x1000 triangle, 0x0010/0x0040/0x0080/0x0020 up/down/left/right); with
`PS2X_SDL_VIRTUAL_PADS=<n>` the game also gets n virtual SDL gamepads, pressed by lines `pad<n> <SDL button or
+/-axis> <hold ms> <gap ms>` (`pad1 a 100 300`, `pad2 +righttrigger 2000 100`, `pad1 +righttrigger:40 500 100` for a
trigger pulled or a stick pushed 40% of the way; `pad3 unplug` and `pad3 plug`
disconnect and reconnect one; `key <name> <hold ms> <gap ms>`, a settings-file key name, holds a key inside the game
only, nothing reaches the desktop), through the whole gamepad path (`PS2X_SDL_VIRTUAL_PAD_TYPE=ps4|xbox` gives them a DualShock 4's
or an Xbox 360 controller's ids, so SDL labels their buttons that way; `steam` a 2026 Steam Controller's, and logs the feature
reports sent to it; `ps5` a DualSense's, with a light bar whose colours are logged, `[gamepad] virtual pad 0 LED ...`; `RC_PROMPTS_LOG=1` logs what each button prompt shows); `focus off` and `focus on` play the window losing and gaining the focus (with `PS2X_PAUSE_ON_FOCUS=1`); a line `quit` ends the game as the window's close
button does; a line `shot <name>` saves the window's picture as
`<name>.png` in `PS2X_SCREENSHOT_DIR` (in order with port 0's lines). `PS2X_WATCH_RECT=<x0>,<y0>,<x1>,<y1>` (fractions of the
window) with `PS2X_WATCH_LOG=<file>` logs that rectangle's mean colour at every present, to count a brief flash without
watching (NOTES "Speedometer bar flashed to full"; `tools/watch_flashes.py`). `RC_MENU_DUMP=2` dumps the menus' texts in all
four languages.
`PS2X_RUMBLE_LOG=1` logs the game's motor values and what the virtual gamepads receive (with the time). Switches for comparing or bypassing the other enhancements
(all on by default): `RC_FE_INTERP=0` (menus at the video rate), `RC_FRAME_TICK=0` (races above the video rate step
their per-frame logic every picture, as before; `RC_TICK_LOG=1` logs passes, logic ticks and the rates of what they
step, and `=2` a race-state hash per logic tick, `[tick-hash]`, and `[race-result]` lines as cars finish (NOTES "Pacing B0a", "Pacing B0b"); `RC_REALTIME=0` (real-time pacing off: the logic tick at the video rate, 50 Hz in Europe, and the effects drawing from the simulation's random numbers, as before pacing B0b; `RC_SHADOW` and `RC_SHADOW_FUZZ` imply it, their comparisons expecting the original random draws); `RC_RAND_AUDIT=1` (every `rand()`, `RandomGet*`, `RandomGetND*` and presentation `prand*` draw counted by caller, `[rand-audit]` lines a second; `tools/rand_audit.py <session.log> <exe>` tabulates them per second of game time); `RC_PRAND_SEED=<n>` (a fixed seed for the presentation random source); `RC_TEST_PASS_SLEEP_MS=<ms>` (each race, front-end or Track Editor pass sleeps that long: low frame rates); `RC_FE_INTERP_LOG=1|2` and `RC_FE_TRACE=<file>` the menus' blending and their state per tick), `RC_WATER_SHADER=0` (water on the CPU), `PS2X_GS_DIRECT_PRESENT=0` (frames copied through RAM; much slower at high internal resolutions),
`PS2X_GS_HW_TRACK_MULTITEX=0` and `..._DIRECT=0` (fewer draws), `PS2X_GS_HW_MULTIPASS=0`. `RC_BOOT_LEVEL=<n>` starts
the attract demo on level n, `RC_DEMO_SECS=<n>` lengthens it, `tools/track_sweep.sh` measures every track's frame rate
over a lap.

Pads and card (NOTES "Pads and card PC1", "C2", "P3"): `RC_PAD_TRACE=<file>` and `RC_CARD_TRACE=<file>` log every
libpad / libmc call by logic frame (`tools/pad_trace_diff.py`, `tools/card_tree.py` compare them).
`PS2X_PAD_RECORD=<file.pad>` records both pads as they change, one line per change: `<epoch> <frame> <buttons> <lx>
<ly> <rx> <ry> <port> <throttle> <brake>` (version 2; the throttle and brake are the analog triggers' 0-255).
`PS2X_PAD_REPLAY=<file.pad>` plays one back, version 1 files (`<epoch> <frame> <buttons> <4 axes>`, port 0, and the
oldest without the epoch) too; by default it applies at most one change per 35 ms of wall time, as the old recordings
need, and `PS2X_PAD_REPLAY_EXACT=1` applies each change at its own logic frame (made for version 2 files: a recorded
session then plays back frame for frame). A replayed port takes no gamepad or keyboard input (`PS2X_PAD_LIVE` presses still go on top). `RC_CARD_FAULT=<port>:<state>[,...]`
gives a card a state the host card never has by itself, to see the game's own page for it: `none` (no card),
`unformatted` (until the game formats it, which writes nothing), `new` (a changed card, once), `full` or `full=<KB
free>`, `writefail` (a write fails half way; the card file keeps what it had), `readfail`, `pull@<n>` (the card is taken
out at its n-th command; the `[MC] RC_CARD_FAULT ... pulled` line), `off`. `RC_CARD_FAULT=@<file>` reads the states
from a file, again whenever it changes (a card taken out or put back during a run). The card host writes through a hidden `.rctmp` and keeps a hidden `.rcbak` of a save the game deletes to rewrite it, restoring it if the rewrite fails or is never closed (NOTES "Pads and card C2"). The old version of a track overwritten under a new name, where an earlier version left it in the track's folder, moves to `replaced-tracks` beside `mc0` at the next start (NOTES "Track overwritten under a new name").

## Sound

`RC_AUDIO=native|emu` picks the sound path for a run (`audio_engine=` in the settings file; `native` is the default,
`emu` is the emulated PS2 sound chip as in 0.3, kept as the reference; [Sound](AUDIO.md)). `RC_AUDIO_LATENCY=low|normal`
is the Audio latency row for a run. `RC_AUDIO_NATIVE_GAIN=<0..4>` sets the native path's output level for a run: the
default is 0.6875, the level the emulated path and 0.3 play at; `1.0` is the mixer's own level, 3.25 dB louder.
`RC_IOP=host|emu` picks the IOP for a run (`iop=` in the settings file; `host`, the default, runs without the IOP
emulator; `emu` runs the disc's modules on it, as in 0.3, the reference; `RC_AUDIO=emu` implies it; NOTES "Pads and
card I1"). The `[iop]` line in session.log says which ran.
Save states (F5 saves, F9 loads `states/quick.state`; `PS2X_STATE_SAVE_AT=<field>:<path>` and `PS2X_STATE_LOAD_AT` do it
at a field) are in development builds only: the release builds are made with `-DRC_SAVE_STATES=OFF` (CMake, default ON),
where the keys do nothing and the variables are ignored with a `[savestate]` line. Loading one mid-race freezes the game
(NOTES "Save states: development builds only"); saving works. In host mode a state made with `RC_IOP=emu` is refused,
and the reverse.
`RC_IOP_EMULATOR=OFF` (CMake, default ON) builds the game without the IOP emulator (`cmake -S . -B build-iopoff -G
Ninja -DRC_IOP_EMULATOR=OFF`). The release builds are made that way (`tools/release/build.ps1`); development builds keep
the emulator as the reference. In that build
`RC_IOP=emu`, `iop=emu`, `RC_AUDIO=emu` and `audio_engine=emu` are reported as unavailable in session.log
(`[settings] ... unavailable (built without the IOP emulator ...): using host` / `native`) and the run uses the host
IOP and the native sound. `RC_GAME_BUILD=<folder>` makes `tools\play.ps1` run another build folder (for example
`build-iopoff`); its `play` sandbox is that folder's own.
`PS2X_AUDIO_STATS=1` logs the output's state every 2 s, `PS2X_AUDIO_DUMP=<file.wav>` writes the game's sound as
rendered, `PS2X_AUDIO_MUTE=1` plays silence; `tools/audio_compare.py` compares two dumps.

Measuring the sound's delay (NOTES "Native sound batch 7 (latency)"):

- `RC_AUDIO_MARK=<every>[,<first>[,<count>]]` plays a short tick (4.7 ms, 1 kHz, about -25 dBFS) every `<every>`
  sound frames (60 a second, 50 on Europe) from frame `<first>` (default 600), on either sound path, and logs the time
  of each call (`[mark] n=... qpc=...`, QueryPerformanceCounter ticks) and where the path saw the tick's first sample
  (native: handed to SDL; emulated: into and out of its ring). The game's own effects and music then play at volume 0
  so the ticks are alone (every sound call is still made); `RC_AUDIO_MARK_SOLO=0` leaves them on,
  `RC_AUDIO_MARK_VOL=<1..16383>` sets the tick's volume (default 1024).
- `audio_latency.exe` (`cmake --build build-decomp --target audio_latency`, source `tools/audio_latency/`):
  `audio_latency record <out.wav> <out.idx> [--seconds N] [--stop-file F]` records what Windows sends to the default
  playback device (a WASAPI loopback capture: it only listens, and changes no device, volume or mode), with the time of
  every packet; `audio_latency analyze <rec.wav> <rec.idx> <session.log> [--csv out.csv]` finds each tick in the
  recording and prints the median, 90th percentile and largest delay from the call to the device's mix, and per
  stage. Start the recording, then the game with `RC_AUDIO_MARK=31`, let it race, quit, stop the recording, analyze.
  Keep other programs silent meanwhile: a tick with another sound just before it is left out.

## The reference corpus

`tools/corpus/corpus.py` runs the game on recorded input and checks it against what an earlier build did: the race state
of every tick, every picture's draw list, every second of sound, race results, scenes and the memory card's files.

```
python tools/corpus/corpus.py run quick --jobs 3          # the short set, both versions
python tools/corpus/corpus.py run full --jobs 3           # everything
python tools/corpus/corpus.py run cup level-05 --version usa --build build-mychange
python tools/corpus/corpus.py list
```

One line per entry, pass or FAIL, then what differs first (the race tick, the display cycle, the second of sound) and the
run's folder. A build with another FFmpeg than the development
builds', as the releases have, decodes the movies a little differently: use `--only game,picture,sound,card` for it.
`--build` takes a build folder or an exe (`{version}` in it becomes usa or eu), `--only game,sound` leaves
kinds of check out, `--set NAME=VALUE` adds a variable. It needs a version set up (`game/<version>`) and changes nothing of
yours: each run has its own cards, settings and shader cache, no controller is opened and the sound is muted.

The runs use `RC_DRAW3D=records`, because the recorded draw lists hold the triangles made on the processor. The game's default
makes them on the graphics card, so a change to the 3D is checked that way too, without the lists:
`python tools/corpus/corpus.py run full --jobs 3 --set RC_DRAW3D=gpu --only game,movie,sound,card`.

After a change that is meant to alter what is checked, look at the difference, then `record` the entries it touches and
commit `tools/corpus/expected`. `record` runs each entry twice and refuses one that does not repeat. The repository holds the
input, hashes and race results only. Recording also writes frame records, sound, cards and full logs to the data folder
(`../corpus`, `--data` or `RC_CORPUS`). **That folder holds the game's content: never commit it.** Without it the checks still
run, except the entries that start from another entry's card (`record card-save` makes it).

How it can be exact (NOTES "The reference corpus"):

- `PS2X_TEST_CLOCK=1`: the game's time is its own vertical blanks instead of the computer's clock, the random seeds are
  fixed and the sound is rendered in step, so a run repeats exactly and goes as fast as the computer can. For tests only; the
  game is not playable so. `PS2X_TEST_CLOCK_PACE=1` holds it to real time. `PS2X_TEST_CLOCK_DIV=<n>` (default 16) divides the
  EE cycles charged for the code; results must not depend on it.
- `RC_CHECK_LOG=<file>`: one line a check. `R` race tick, game time, state hash; `P` race tick, hash of every car's
  place and turn, hash of its whole physics state (a recording made before this line is compared without it); `F` finishes and final order; `S` scene
  changes; `L` display cycle, VIF1 kicks, commands, payload bytes, draw-list hash;
  `N` display cycle, native 2D vertices, hash of their positions past the list's 1/16 pixel; `A` second, sound hash, sound calls, their
  hash; `E` the end. `corpus.py compare A.log B.log` compares two.
- `RC_TEST_END=<level loads>:<logic frame>` ends the run there, as closing the window does.
- `RC_HEAP_CHECK=1` checks the game's whole heap once a frame and logs `[heap-check] DAMAGED` with the first bad block, `FULL`
  when an allocation does not fit, and the heap's use every 3600 frames.
- `RC_GROUND_UPDATES=original` lets a race depend on what the cameras see again, as before 0.5 (NOTES "A race no longer
  depends on the view"); `RC_SCENERY_ANIM=original` draws the levels' animated objects with the original's
  code, `steps` at whole key frames as with Smooth motion off.

## Running from the source tree

Useful settings (environment variables): `PS2X_GS_HW_SCALE=<n>` fixes the internal resolution at a
multiple of the PS2's instead of the window's size (a test aid);
`RC_BOOT_LEVEL=<n>` starts the attract-mode demo on level n; with `RC_BOOT_RACE=1` a race there instead, `RC_BOOT_SPLIT=1` the
split-screen one, `RC_BOOT_SPLIT=2` a split race player 2 can pause (as the menus set it up), `RC_BOOT_PLAYERS=3` or `4` with either that many
people in the race (a quarter of the screen each; a `.pad` recording takes ports 0 to 3), `RC_BOOT_CARTYPES=4,4,12` the first cars' types (1 to 19, boats add 19 by themselves); `RC_SKIP_INTRO=1` skips the intro movies;
`RC_DECOMP=0` runs the recompiled original of every function instead of the native code. More in `NOTES.md`.

## Online races on one PC

Two or more copies of the game can race each other (docs/ONLINE.md, NOTES.md "Online races"). From the menus, or at once:
`RC_NET=host` or `RC_NET=join:127.0.0.1` starts a race with the host's `RC_BOOT_LEVEL`, `RC_BOOT_LAPS`, `RC_NET_CARS`, `RC_NET_REVERSE=1` and
`RC_NET_MIRROR=1` as soon as `RC_NET_PEOPLE` (2) are there; `RC_NET_SEATS` is how many of them sit at this copy, `RC_NET_CAR` its first
car. `RC_NET_PORT` is the port (5510), `RC_NET_LAG` and `RC_NET_JITTER` hold this copy's packets back by milliseconds and `RC_NET_LOSS` drops a
percentage of them, `RC_NET_DELAY` fixes the ticks between a press and its use, `RC_NET_SEED` the race's seed, `RC_NET_LOG=1` writes who came and
left and how often the race waited. With `RC_CHECK_LOG` on, the R lines and the first hash of the P lines must be the same on
every copy, tick for tick.

To find out why two copies of an online race differ: `RC_TEST_RECORD=<path>` writes what everyone pressed to `<path>.drives`, and at a difference
every car's state of the last 256 ticks to `<path>.cars` (`RC_TEST_RECORD_ALL=1`: every tick to `<path>.all`); shots and hits go to the log.
`RC_TEST_REPLAY=<path>.drives` races it again with the same seed, level and cars. `RC_TEST_PERSON=<n>` drives this copy's person (1 up: random
buttons and weapons, 1000 up: rams the nearest person, 2000 up: stands still). `RC_NET_SPEED=1` to `8` runs the race faster. `RC_NET_SEED2=0` leaves
the second random sequence as it was and `RC_NET_CLEAN=0` the leftover memory (the old behaviour); `RC_NET_CLEAN=2` fills it with junk. Give the
copies different pasts too: one left at the main menu until its demo race has played.

## Vulkan validation layer

The Khronos validation layer checks every Vulkan call the renderer makes. On Windows it comes from MSYS2
(`pacman -S mingw-w64-x86_64-vulkan-validation-layers`, giving `C:\msys64\mingw64\bin\VkLayer_khronos_validation.dll`
and `.json`). It is not registered with Windows, so a run names its folder. Set both of these:

    ICO_VK_VALIDATION=1
    VK_ADD_LAYER_PATH=C:\msys64\mingw64\bin

The session log then has `rhi_vk validation error [VUID-... 0x...]: <text>` (or `warning`) once for each message ID
(the first 20 IDs; later ones are only counted), and at the end `rhi_vk validation: N error(s), M warning(s), K
message ID(s)` with a count line per ID, and `[vk-host] closed: ... N validation error(s), M warning(s)`. When that
last line ends in `(no validation layer)` the layer was not loaded and the zero means nothing
(`VK_LOADER_DEBUG=layer` shows what the loader found).

More checks through the layer's own settings (add to the two above):

- synchronisation validation (missing barriers, hazards between draws and copies; what most often breaks on other
  vendors' drivers): `VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT`;
- best practices (warnings, many of them only advice): `VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT`.

The MSYS2 build of the layer (1.4.363) crashes inside vkQueueSubmit after several minutes of play (NOTES.md,
"Vulkan validation on Windows"); keep validation runs to about 3 minutes. With `ICO_VK_VALIDATION=1` a crash ends
the game with a `rhi_vk: crash under the validation test run` line instead of a Windows error box.

The layer slows the game a lot (more with synchronisation validation): do not measure frame times with it on. Other
layers on the PC (OBS's capture hook, NVIDIA's) can add messages of their own; such a message names that layer.
