
## Online races (2027-01-02)

How it works and what made two PCs differ: MULTIPLAYER_DESIGN.md section 4; for players: docs/ONLINE.md; trying it on one PC: docs/TESTING.md.

- `rc_net.*` knows nothing of the game: people, lobby, presses by tick, checksums. `rc_online.*` is the race's side: the tick clock, the
  presses in and out, seeds, who is gone. `rc_online_menu.h` is what the front end draws.
- Anything in a race that asks `splitScreen`, `playerType`, the pause menu or a pad differs between the PCs of one race. It may decide what is
  drawn, heard or felt, never what happens.
- The pause menu opens over the running race. The game's own "paused" (`mainVarG.pauseMenu`) is set then, so code that stops a race must
  ask `!online::on()` too.

- The PCs of the user's first race drifted apart, and a race of eight froze (2027-01-03): the game's second random sequence, and a packet of effects
  that ran over the heap. MULTIPLAYER_DESIGN.md section 4.

## Labels at the start and in the pause, an even split (2027-01-02)

- P1 to P4 with the device's name: until the countdown is over, and again while the race is paused (the panels are away then, so
  they sit at the edge). Gone during the race (user).
- **Player 1's picture was smaller than player 2's** one above the other (user): the USA game cuts at line 112 of 240 with the
  centres 56 from the middle, 109 lines against 126. Its map, wrong-way signs and unused frame offset are placed for a cut at 120. Now
  the middle in both versions (`rc_split.h` `kSecondHalfTop`, `kSecondViewDown`); Europe's numbers are the same as before.
- The split-screen recordings of both versions passed without pictures (races, films, sound, cards), then were recorded again.
- `RC_HUD_TEST=1` shows a black weapon box: it skips the pickup, which loads the picture. Real pickups are right.

## Shader preparation (2026-12-29)

Planned for the loading screens, not needed there: both renderers make what a race draws with at the start (`Gs2dVk::create`, every
pipeline; `gs_hw_backend.cpp` `ensure`), and only OpenGL's palette-from-a-target program waits for its first use. The start itself:
Vulkan's 176 pipelines took 136-170 ms on an RTX 2070 SUPER. They are now kept in the shader folder
(`pipelines-<link time and size>.vkcache`, 1.2 MB, one file a build; `RC_VK_PIPELINE_CACHE=0`: not): 19 ms. Not measured on AMD or Intel.

`focus off` / `focus on` (`PS2X_PAD_LIVE`) play the window losing the focus: the race pauses, Start resumes it.

## A check of everything before 1.0 (2026-12-26)

Four independent read-throughs (renderer, game additions, saves and launcher, sound, input and window), the full corpus, and long
runs with a new heap check. Fixed here:

- **Split-screen rain** (`Vfx3Rain`): player 2's view started no drops of its own since 38e1f10, an `else` that had come off its
  `if`. It had rain only near player 1. Races are the same.
- **More than 16 tracks on a card** (`trackNames`): the original wrote the names past their table, over the points for each place.
  16 are listed.
- `TEditSetTrackUnit` refuses a fourth layer, past the end of the grid.
- `RC_HEAP_CHECK=1` (docs/TESTING.md). 46 demo races one after another, 8 cars in split screen at 32:9 on levels 5, 14 and 18, and
  level 3 in the rain: no damage and no full heap. The longest draw list was 444 of 1000. The level 3 demo's freeze parked on
  2026-11-09 did not come back.
- USA's `drive-split` was recorded again: its 3-2-1-GO still was the one from before 0483d07.

Found by reading the code (R) or in a test (C), and fixed the same day:

1. C: a path with a letter outside ASCII before the game's folder (a Windows user name such as José) ended the game at once.
   `platform/windows.manifest` (a resource of the game and the launcher) makes UTF-8 the code page of every narrow path; a .cue
   that is not UTF-8 is read in the computer's own code page.
2. R: the launcher said nothing when the game ended with code 0 or 1 because of an error. The game now ends with a status of
   `ps2_host_display::ExitStatus` (1 an error, 3 no usable graphics, 4 the device lost), and the launcher says what it means and
   where the log is. It also checks for AVX2 before it starts the game.
3. C: minimised on Vulkan nobody took the draw lists: they were merged again and again, 12 frames a second instead of 60, and memory
   doubled. The window loop now takes them (`present` draws them and shows nothing).
4. R: a lost graphics device left the last picture for good. The game ends with status 4 (`RC_VK_TEST_LOST=<n>` fakes it).
5. R: no `shaderFloat64` (Intel 11th generation and Arc) meant no Vulkan renderer, though those cards have Vulkan. The scaled
   `gs2d.frag` used a double in one place, `exactLroundInt` beyond 2^23; it is integer shifts now, equal to the old one over a third
   of all floats of that range. Only the exact picture and `shape.comp` still need it: such a card draws the 3D's triangles from
   the CPU (way A). `ICO_VK_FAKE_NO_FLOAT64=1` plays one: its pictures are way A's to the byte. Not tried on an Intel card.
6. R: settings.ini and launcher.ini are written to a file beside them, which then takes their place; spaces round a key or a value
   are ignored.
7. R: the race pauses when a driving player's gamepad drops out (not one laid aside for the keyboard) and when the window loses the
   focus (`takePauseRequest`; player 1's pause menu, which the keyboard and any gamepad can leave). Focus pauses are off when a
   test plays the pads (`PS2X_PAUSE_ON_FOCUS=0|1` says so itself).
8. R: in a race with one human player, player 1 now reads every gamepad nobody chose (player 2's Auto one did nothing).
9. R: the numpad, Caps / Scroll / Num Lock, Print Screen, Pause and Menu can be bound on Vulkan.
10. R: track names are compared without capitals, as the card's folders are Windows'.
11. R: an image that ends before the disc's last file is refused, with its size and the size it should have.
12. R: OpenGL's track textures picked per triangle only on NVIDIA (`PS2X_GS_HW_TRACK_MULTITEX=1` tries them elsewhere).
13. R: the launcher takes the Windows user name out of session.log and session.prev.log.
, e.g. `tGS_BGCOLOR.p0` at 4 instead of 3). The whole build uses
  `-mno-ms-bitfields` on MinGW (top-level CMakeLists).
- **`std::mutex` is not constant-initialised on MinGW-w64** (no constexpr constructor; glibc's is). The settings load
  (`rc_settings.cpp`, `constructor(101)`, before every dynamic initialiser) locks `ps2_host_input`'s bindings mutex:
  `std::system_error` (EINVAL) at start. That mutex is now `ps2x::StaticMutex` (`runtime/static_mutex.h`: an SRWLOCK
  on Windows, `std::mutex` elsewhere). Any other global mutex code under `load()` reaches needs the same.
- **Disc image without links**: `RC_DISC_IMAGE=<image>` (overrides/rc_revenge_pro_overrides.cpp) names the image the
  game reads instead of `<elf folder>/../<name>.iso`. The memory cards stay beside the executable copy; `play.ps1` makes
  them directory junctions (no privileges needed) to the launcher's cards.
- `rc_addrs.h`: guest symbols `_iob` and `__mb_cur_max` are macros in MinGW's stdio; `gen_addrs.py` now pushes/undefines
  and pops them around the namespace (regenerate the headers: they are not tracked).
- FFmpeg: the runtime's Windows branch downloads an MSVC prebuilt; under MinGW it now uses pkg-config (MSYS2's FFmpeg).
- Settings file `%APPDATA%\rc-revenge-pro\settings.ini`; `setenv` shim in rc_settings.cpp; `pread` in res_fuzz.cpp.
- Launcher: Windows folders (`%APPDATA%`, `%LOCALAPPDATA%`), CreateProcess with the log as stdout/stderr and a
  kill-on-close job object, no console windows, an `.iso` read in place (`image_<id>` in launcher.ini), `--disc`
  messages to the console it was started from, UTF-8 paths. Built, not yet run through its dialogs.
Checked (RTX 2070 SUPER, 120 Hz screen, scale 2, 4:3): USA and Europe each started with `RC_BOOT_LEVEL=5` from
`tools/play.ps1`, driven and quit through `PS2X_PAD_LIVE` (no desktop input), in-process screenshots at fields 600,
1500 and 2400 show the level 5 demo race correctly (water, boats, HUD "DEMO"); intro movie decoded, audio device up,
clean exit. Europe's `PS2X_PRESENT_LOG`: 60.0 presents/s throughout the race, longest gap 17 ms after the first second.
Not yet done on Windows: `setup.ps1` from scratch (recompiler, stabs2c, VU1 conversion; the `output*/`, `vu1/` and
generated headers used were the Linux ones), a played race by hand, the oracle, the Vulkan renderer (`RC_RENDERER=vk`),
gamepads, and a release (step after this one). Debugging tip: gdb (`mingw-w64-x86_64-gdb`) from an MSYS2 bash did not
pass `APPDATA`/`RC_DISC_IMAGE` through to the game; run from PowerShell instead.
Clean clone (2026-11-26): a fresh clone of e5b12ce, `tools\setup.ps1 "..\RC Revenge Pro (USA).iso"`: exit 0, every step
on Windows (recompiler, recompile, stabs2c, gen_addrs, VU1 images and vu1_recomp, game). `output\`, `vu1\`,
`vu1_images\` and `decomp\generated\usa\` are identical to the Linux-made ones (ignoring CR: Python on Windows writes
CRLF). PowerShell 5.1 note: with `$ErrorActionPreference='Stop'`, a native program's stderr line (a CMake warning)
is fatal under redirection; the scripts run native programs with 'Continue' and judge them by exit code.

### Play-test fixes (2026-11-26, user report on Windows)
- **Fullscreen re-synced the monitor**: GLFW's true fullscreen takes the display exclusively, so Windows switches
  mode even at the same resolution. On Windows it is now raylib's borderless windowed mode (ps2_runtime.cpp's window
  loop; F11 and the settings both). Linux keeps true fullscreen.
- **Black border round the picture**: the game's 3D scissor is x 3..0x27d, y 3..lines-3 (rc_decomp.h), so the frame
  has an unpainted edge (measured on 640x480 shots: USA 6 rows top, 4 bottom, 3 and 2 columns; Europe 5, 3, 3, 2).
  First tried: the scissor opened to the whole frame (`RC_FULL_FRAME=1`): the edge fills, but geometry the renderer
  squashes into the first lines shows at the top of level 1's trees (columns smeared down ~3 field lines): the
  border hid that. Then cropping at present alone: a 2% zoom, the edge of the view lost. Kept: the PS2 scissor,
  the 3D projection scaled by `overscanZoom()` = (lines-6)/lines about the centre (rdr.cpp Rdr_SetupCamera's dValX/Y
  and side/top planes, shape.cpp's alphaCamera incl. vertDrawOffset, visfx6.cpp's sprite depths, display.cpp's view
  cone), and the window crops (1-zoom)/2 from every edge (`ps2_host_display::setOverscanCrop`, set by the settings
  load). Checked with `tools/play.ps1 replay playtest2` at fields 4000/5000, `RC_OVERSCAN=0` against the default:
  the same 3D view edge to edge with no border; the HUD 2.5% larger and up to ~12 px nearer the edges. Not done: the
  2D shrunk the same way (the HUD would then match exactly; the movies cannot be, a different path); a horizontal
  split screen loses about a line and a half at its halves' outer edges (their projection centres are not scaled).
- **Stick bindings did not reload** (all platforms): `parsePadSource` lowered the text first, and `lower()` turns '-'
  into '_' (for key names), so `-leftx`, `-lefty`, `-rightx`, `-righty` were "unknown, kept the default". Now the
  sign is read first; the user's settings file loads with no warnings.
- **Quiver**: it unpacks a release zip and picks the program to start itself unless the catalog names one, and its
  "Easy setup" can pass the player's game copy to the program. So the game exe started with no arguments hands over
  to `rc-launcher.exe --version <id>` beside it (platform/win_gpu.cpp, a constructor; nothing changes without the
  launcher beside it), and the launcher plays a disc image given as its only argument (set up first unless it is the
  one set up). Both checked with the release build on a fresh profile. Launcher arguments are read as UTF-8 on Windows.

### Windows release (2026-11-26)
`tools\release\build.ps1` (README "Release builds"): launcher and both games in `build-release-win-<usa|eu|launcher>`,
collected in `dist\rc-revenge-pro-windows\` and zipped with a .sha256. FFmpeg 7.1.1 static, only the MPEG-2 decoder,
parser, swscale and swresample (the Linux release's set), built once by `tools/release/ffmpeg-windows.sh` (signature
checked against FFmpeg's release key FCF986EA...D67658D8) into `C:\msys64\opt\rc-ffmpeg-7.1.1` (no spaces allowed:
FFmpeg's configure and .pc files; run in an MSYS2 MINGW64 login shell, TMPDIR=/tmp); linked with
`-DPS2X_FFMPEG_STATIC=ON` (pkg-config's static flags: bcrypt). libstdc++/libgcc static. Bundled DLLs: SDL3, zlib,
libiconv, winpthread; the rest is Windows' own (opengl32, msvcrt, bcrypt, ...). The game exports NvOptimusEnablement and
AmdPowerXpressRequestHighPerformance (platform/win_gpu.cpp). Checked from an empty profile (APPDATA and LOCALAPPDATA
pointed at a scratch folder, PATH only Windows' folders): `rc-launcher --disc <iso> --setup-only` for both images,
then `rc-launcher --version usa|eu`, level 5 demo (RC_BOOT_LEVEL and PS2X_PAD_LIVE inherited through the launcher),
screenshots correct, intro movie through the static FFmpeg, `quit` ends game and launcher (exit 0). Note: the launcher
is a windowed program, so PowerShell's `&` does not wait for it; use `Start-Process -Wait` in scripts (two set-ups run
at once overwrite each other's launcher.ini).
Seen on the way, not explained: a hitch of 22-28 ms about every 6 s in races (PS2X_PRESENT_LOG longest gap). Not seen
again in later runs; the cause was never found. 60-70 ms gaps on level loads remain (the game's own fields stop).

## Aspect Auto and the split-screen HUD (2026-12-17, 0.5 stage 4a)

**Audit** (4e981b2; every kind of 2D screen at 16:9 and 21:9 from `PS2X_TEST_CLOCK` runs, USA, Europe in English and
German): the one thing out of shape was a horizontal split's HUD, which kept the original layout stretched to the
picture's width. Race HUD, time trial, pause, results, ranking, podium, front end, Track Editor, vertical split and quit
page were in shape, nothing overlapping or cut off.

- **Horizontal split**: `AnchorScope` corrects each half's HUD about the screen's sides like the single player's. The
  weapon and the signs (`kAuto`) keep to the side they are at, by thirds (one player's weapon is in the middle, a
  half's at its left edge). `menuScissor` still leaves a half's own 2D alone.
- **`aspect=auto`** (Display page: Auto, after 21:9; the default and the saved names are as they were):
  `ps2_host_display::setAspect(0)`, `autoAspect()` = the window's shape held to 4:3 .. 32:9. The game takes it once a
  frame (`settings::latchAspect`, in the `GfxP2_SwapBuffers` override), so one frame's 3D and 2D agree; the window's
  layout uses its own size. `settings::widescreen()` is now "wider than 4:3", since Auto can be 4:3.

**Checked.** Lists old against new over 3,127 pictures of the split race: identical at 4:3 and at 16:9 with
`hud=stretched`, so only the corrected HUD changed; race, sound and card hashes as recorded. Auto at 4:3 and 32:9
windows, both splits, the front end, the pause menu in a split, changed from the Display page mid-race, a live resize
mid-race, and on OpenGL; a horizontal split in Europe; HUD scale 60%.

**A wider view changed the race**: found here, fixed in "A race no longer depends on the view" below.

**Not a defect**: the view cone looked as if it kept its old width after an aspect change mid-race (`Init3dFrame`
rebuilds it only for another window). It does not: the window pointer is cleared in between; lists with and without a
forced rebuild were identical over 2,430 pictures.

## A race no longer depends on the view (2026-12-17, 0.5)

**For the release notes: computer cars drive slightly differently from 0.4 and the PS2 game** (they always get the updates
a car near the camera gets), and a race goes the same way at every aspect ratio and in every split screen layout.

The same recorded race went differently at 21:9 and 32:9 than at 4:3 (level 3 from tick 1373), and on some levels between
4:3 and 16:9. The user decided (2026-12-17): always give cars you can't see full updates. Four places read what the cameras
saw; all four are off with `RC_GROUND_UPDATES=original` (a test aid) and under `RC_SHADOW`, `RC_SHADOW_FUZZ` and the oracle
(`raceIgnoresView`, decomp/rc_realtime.h):

1. **The ground under a car.** `GameTaskGetShadowMaterialInfo` stopped updating the ground height and the surface under the
   wheels of a car that had been out of sight (`RendObjRender`: 0x7fff away outside the side planes), or past 0x2000, for
   three ticks. Now every car, every time.
2. **The wheels.** `ObjectRender` places the wheels of a car it draws near the camera (`FPhysLibUpdateCarSpheres`), and the
   next physics step starts from those places. Now every car's wheels are placed after the draw (`placeEveryCarsWheels`,
   gametask.cpp).
3. **Where an oil slick lies.** The weapon's slick is put where its first blob of the effect lands (`VfxHandler_OilDump`),
   and the blob flew with the effects' shared random numbers, which effects near the camera and every picture also draw
   from. It has its own now, from the car's place (visfx10.cpp). USA level 1 parted at tick 1879 by this alone.
4. **Objects that move with an animation's bone.** A moving object's collision can sit on a posed bone
   (`AnimSetOcolPosition`: the dolphins of levels 6, 12, 18 and 24, and five objects of `move` type 4 on levels 5 and
   17), and the object was only posed in view. Now the pose is made
   for every boned object after the draw of each logic tick (rc_scenery_anim.cpp, `poseForGame`).

**How it was seen.** The corpus's `R` line holds the race order and distances only, which missed most of this: level 1
looked the same for 1,879 ticks while wheels differed from the first seconds. The check log has a `P` line now: a hash of every
car's place and turn, and one of its whole physics block, each tick. `corpus.py` compares it like `R`.

**Checked**: 40 s of a race with 8 cars on all 24 USA levels at 4:3, 16:9 and 32:9, on Europe levels 1, 6, 11, 18 and 24, and
both split screens and a driven split race in both versions, at 4:3, 16:9, 21:9 and 32:9: every car's whole physics state
the same at every tick.

**The races, before and after.** Whole three-lap races with 8 cars, the test clock, the same start; before is both changes off
(`RC_GROUND_UPDATES=original`, `RC_SCENERY_ANIM=original`). Seconds of race time; the last column is the new finishing order,
with the cars lettered by the old one:

| Race | Winner before | after | Mean of 8 before | after | Last before | after | Order after |
|---|---|---|---|---|---|---|---|
| USA level 3 | 102.4 | 103.9 | 113.1 | 114.8 | 122.2 | 120.0 | ACBGFEDH |
| USA level 5 | 164.5 | 157.0 | 172.3 | 169.3 | 185.1 | 185.8 | BCEAFHGD |
| USA level 8 | 209.0 | 214.7 | 223.9 | 233.0 | 237.9 | 249.2 | BAEFDGCH |
| USA level 14 | 282.4 | 286.8 | 296.8 | 298.0 | 309.5 | 313.4 | DABCFGEH |
| USA level 18 | 394.0 | 394.0 | 411.9 | 411.9 | 427.9 | 427.9 | ABCDEFGH |
| USA level 24 | 382.7 | 380.1 | 398.2 | 393.9 | 415.7 | 409.4 | ACHBFEGD |
| Europe level 5 | 150.4 | 153.6 | 172.9 | 166.2 | 227.0 | 177.9 | ADCBGFHE |
| Europe level 20 | 273.6 | 273.4 | 299.3 | 293.5 | 320.1 | 308.9 | AEDBFHCG |

Every car finishes in all of them. The mean time moves by 0 to 4%, in both directions. One race a row: a small difference early on
changes who meets whom, so a row shows that the races stay normal, not that a level became faster or slower.

**What it costs**: 2,400 race ticks as fast as the PC goes, 8 cars, one game at a time, four runs each. The ground updates:
level 18 20.83 s before, 20.75 s after; level 5 14.78 s and 14.78 s; level 6 19.75 s and 19.68 s: nothing to measure. The pose of
the boned objects for the game (point 4), on level 16 with the most of them (103): 10.83 s and 11.06 s, 0.1 ms a tick.

**The corpus.** With both changes off, all 80 old recordings still match. With them on, the 12 entries without a race still match,
and the 68 with one were recorded again (35 entries in each version with the new `editor-race`; each run twice, and the same
as an earlier run of the same build). What differs in them: the race's order or distances in 26 and its results in 5; in the
others the cars' places by small amounts or only what the pictures show of them.


## The 3D on the graphics card, way B (2026-12-17, 0.5 stage 4b)

`NATIVE_3D_DESIGN.md` section 6. The default since 2026-12-18; by name `RC_DRAW3D=gpu` (Vulkan, the enhanced picture, a device with round-toward-zero floats and
doubles in shaders; the session log's `3D triangles:` line says which) hands the TRdr program's texture blocks (track,
objects, car bodies, effects and the transparent list: everything TRdr draws) to a compute shader, `render/gs2d/shape.comp`,
instead of the fast path's triangle loop. `RC_DRAW3D=records` is way A, the default until then; `RC_DRAW3D_GPU=trdr,...`
names the programs (only TRdr in B1).

- B1: the triangles streamed every picture (160 bytes each, about 2 MB a picture on level 18), the run's constants with
  each batch. The shader repeats `Classifier::classify` and `quickTriangle` in the same order under round toward zero and
  writes the two records Gs2dVk would have made (float positions with the 4-bit sub-pixel code); the ordinary `gs2d`
  shaders draw them.
- The GS's 16-bit window coordinates are not copied: a corner beyond the guard band (which the CPU path hands to the
  program's own clipper) would wrap into a triangle across the picture. The first build had that (screen-wide shards and
  the deck hidden behind huge near triangles on level 18).
- The near plane: a triangle with corners behind it is cut as the program cuts it (`vu_shape.cpp` clipOneInFront and
  clipTwoInFront after drawTriangle's rotation), not as a generic polygon clip: a cut corner moves in x and y and in its
  texture's S and T only, keeps the behind corner's colour, z, w and Q, and the two-in-front case gives (P0, P1, cut 0-2)
  and (P1, cut 1-2, cut 0-2). A generic clip (colours interpolated) lightened the ground near the camera on level 1
  (3.9% of pixels more than 24 apart); the program's cut matches (0.000% over 8). The guard-band clipper after it is the
  GPU's own.
- Only with the fixed-function blend: the exact blend (`RC_VK_BLEND=read`) keeps the fast path (a batch has no read path).
- Session log: `[vk-native] 3D on the GPU: N batches, N triangles, N batches dropped` (dropped: the GS state could not
  take a batch; it is then not drawn; 0 everywhere so far).
- Checks (B1): the full corpus under `RC_DRAW3D=gpu`, 82 of 82 with race, cars, results, scenes, movies, sound and card
  identical (picture lines differ by design); A against B on the same cycle at 1920x1080 on 12 entries (levels 18, 6, 5,
  1, 12, 20, mirror, reverse, editor race, both splits, the driven split): at most 0.001% of pixels more than 8 apart
  (scattered single pixels: a sum rounded once more or less); validation with synchronisation 0 errors on level 18.
- Cost (B1, 1920x1080, real time, medians of two races; A then B; reader thread ms a cycle, GPU ms a frame):
  120 fps: level 18 6.0 / 10.1 and 1.33 / 2.07 (second race; the first had a 6.4 ms GPU outlier); level 6 4.9 / 8.9 and
  1.46 / 2.08; level 5 3.9 / 4.9 and 1.95 / 2.03; level 4 split, 8 cars 3.7 / 6.9 and 1.66 / 2.07.
  240 fps: level 18 6.0 / 9.6 and 1.44 / 3.73; level 6 5.3 / 8.7 and 1.35 / 2.63; level 5 4.4 / 5.4 and 1.25 / 1.50;
  split 4.1 / 7.3 and 1.24 / 1.72. The game thread's renderer work and the GPU's K2 time per kick hardly change.
  B1 costs the reader thread more than A (on level 18 more than one picture's time at 120): the TRdr runs no longer go
  to the workers (their classification was the part the workers took), and each of about 1,900 texture blocks a cycle
  (about 26 triangles each) carries its state and its 320 bytes of constants through the pipe, the list and the upload.
  Reading the blocks in place instead of gathering them changed nothing. The cure is B2: the meshes kept on the
  graphics card and named, not streamed; B1 stays off by default.
- B2 (the meshes kept on the graphics card): a mesh kept from picture to picture gets a serial when it is taken apart
  (`rc_draw3d.cpp`; never one a packet built each picture, a template, or a mesh rewritten while it is drawn: the
  vertex-animated objects, found by `meshChanged` within two pictures of a draw, keep being streamed). The VIF1
  reader's views remember the mesh their bytes lie in; a texture block whose triangles lie in one (also across its
  UNPACKs of 256 quadwords, which the mesh keeps in one piece: before that only 14% of level 18's blocks were found) goes
  through the pipe as the mesh's pointer and an offset, and into the list as `SHAPE_MESH` (serial, offset, count), with
  `SHAPE_CONSTS` only when the run's twenty constant quadwords change. The reader thread keeps the named meshes alive
  (`draw3d::keepMesh`, let go after 1,200 cycles unnamed); `Gs2dVk` uploads one the first time a list names it into a
  device buffer (the mesh store, grown by copying, or started again when less than half of it was drawn in the last
  600 pictures) and the batch reads its triangles there.
- The compute shader works one batch per group of 32 and writes only the records drawn, in order and without gaps;
  each batch's draw is a `vkCmdDrawIndirect` whose count the shader writes (`rhi_cmd_draw_indirect`, new in ico_rhi).
  B1 drew two records for every triangle, culled ones included. Loads and stores by quadwords.
- Level 18: 82% of the batches from kept meshes (the rest: effects, the transparent list, vertex-animated objects,
  B3); the level's meshes are 25, 7.7 MB on the card.
- Cost (B2, as B1's table: 1920x1080, real time, medians of two races; A then B2; reader thread ms a cycle, GPU ms a
  frame): 120 fps: level 18 5.04 / 3.73 and 1.449 / 1.431; level 6 4.65 / 3.21 and 1.506 / 1.418; level 5 3.85 / 3.37
  and 2.026 / 1.765; level 4 split, 8 cars 3.74 / 2.89 and 1.550 / 1.460. 240 fps: level 18 5.37 / 3.83 and 1.327 /
  1.251; level 6 5.03 / 3.46 and 1.312 / 1.248; level 5 3.98 / 3.62 and 1.289 / 1.272; split 3.67 / 3.08 and 1.264 /
  1.234. The process's cores (level 18): 2.28 / 1.61 at 120, 3.67 / 2.89 at 240. With 64-lane groups and loads by words
  the GPU was 0.05 - 0.13 ms over A; dispatching twice showed the shader at about 0.12 ms a frame on level 18.
- B2's checks: full corpus under `RC_DRAW3D=gpu` 82 of 82, quick corpus on the default path 27 of 27; A against B2 on
  13 entries (levels 1, 5, 6, 12, 18, 20, mirror, reverse, editor race, both splits, the drive split, the cup) at most
  0.001% of pixels more than 8 apart (the largest single differences: six pixels of one edge row on level 18); the
  store's growing and starting again forced every 7 pictures (a test build: 25 - 30 times a race) changed no picture;
  validation with synchronisation clean on levels 1 and 18, the forced store included.
- B3 (the triangles made each picture): after B2, 18% of level 18's batches were still streamed, nearly all of one
  triangle (the effects and the sorted transparent list, `Rdr_AddFrameCall`; the Draw records carry constants, not
  triangles), and 90% of them right after a batch of the same program and constants. Their constants now go through the
  pipe once while they stay the same (kConsts, as B2's), and the GIF reader joins such a batch to the SHAPE_BATCH before
  it when nothing was written between (the same state), up to 64 triangles (one group of 32 lanes works a batch: longer
  joined batches cost the GPU about 0.03 ms a frame). 467,000 of 521,000 streamed blocks joined on level 18.
- Each run of mesh batches in one state is one multi-draw indirect command (`rhi_cmd_draw_indirect` takes a count;
  multiDrawIndirect enabled where offered, else one command each): a list's draws on level 18 from about 3,070 to 1,790
  (A: 1,710).
- Times, A and B3 measured strictly in turn (A, B, A, B; averages of the two; reader ms a cycle, GPU ms a frame): 120 fps:
  level 18 5.11 / 3.61 and 1.306 / 1.411; level 6 4.42 / 3.09 and 1.311 / 1.389; level 5 4.00 / 3.34 and 1.697 / 1.758;
  8-car split 3.43 / 2.84 and 1.337 / 1.446. 240 fps: level 18 5.40 / 3.75 and 1.321 / 1.245; level 6 4.99 / 3.51 and
  1.304 / 1.236; level 5 4.08 / 3.64 and 1.324 / 1.301; split 3.63 / 2.78 and 1.242 / 1.248. So at 120 fps B's GPU time
  is 0.06 - 0.11 ms above A's (the compute shader, about 0.12 ms, most of it the doubles kept for exactness with A); at
  240 it is level or below. B2's table above had A's GPU times from runs not alternated with B's; the GPU's times drift
  by about 0.1 ms between sessions, so only alternated runs compare.
- One gpu timing race ended with heap corruption (0xc0000374) 2.9 s after its start, during boot; not seen again in 146
  gpu starts (and 51 records starts alternated with them), and a reading of the code that runs at start-up found nothing.
- B3's checks: full corpus under `RC_DRAW3D=gpu` 82 of 82, quick corpus 27 of 27; A against B3 on levels 1, 5, 6, 12, 18,
  20, reverse, the vertical split, the drive split and the cup at most 0.001% of pixels over 8 except one drive-split
  picture (0.002%: one row of 39 pixels along a rail's top edge, the same in B2's picture, an edge's rounding);
  validation with synchronisation clean on level 18.
- B4 (the Track Editor's pieces, TERdr_VUShapeProg): the same batches as TRdr's (its texture blocks, kept or streamed),
  flag bit 1 in the shader's batch: the corners lit (lightCorners: the colour slot's normal through the four lights of
  VU memory 18 - 20, negatives 0, then the colour matrix of 21 - 24; w 127) instead of tinted, and the depth bias added
  to z on the quick path only (after the clip flags; a triangle cut at the near plane has none, as the program).
  lightCorners leaves VF24 - VF30 for later packets: a GPU block counts as lit (the run's end reloads them, as before)
  when one of its triangles faces the viewer, found from its last. `RC_DRAW3D_GPU=trdr,terdr`.
- Exact pictures of the editor need real time (`PS2X_TEST_CLOCK=0`): under the test clock the presenter shows one
  cycle in ten or so and the two runs rarely show the same one. In real time A and B4 match exactly (0 pixels apart) at
  cycles 900 - 2,300 of the editor and the editor race (pieces on screen); the front end's butterflies differ between
  two real-time runs whatever the path (B3 the same), so the menus' pictures are not compared that way.
- B5 (boned models, Rdr_VUSkinProg; `RC_DRAW3D_GPU=...,skin`): a texture block's triangles (sixteen quadwords each: the
  usual ten, then per corner a second position and two bone addresses with their weights) go to the shader with flag bit
  2: each corner's second position through one bone and its first through the other (all four lanes), each by its
  weight, summed, less VU memory 12, then through VF05 - VF08 (VF08.xyz the near test), as the fast path; colours as
  read, no facing test, no depth bias; the near cut and the quick path as TRdr's. The run's last triangle stays the
  CPU's step (it leaves every register the program writes). The constants grow a variable part: the bones the run's
  triangles name (VU memory from 256, where Rdr_VUSkin's packet puts them; q19 gives the first quadword and the count),
  rounded up to eight bones; a model's next runs reuse the entry when their bones are inside it with the same bytes, so
  a model's bones go through the pipe, the list and the upload once (level 18: 832-byte entries). The constants are
  now `constBytes` long everywhere (the pipe's kConsts, SHAPE_CONSTS, SHAPE_BATCH's head, Gs2dVk's table by word);
  the skin program's triangles are 256 bytes (`shapeTriangleBytes`).
- The skin program's input is an UNPACK to VU memory 512 without TOPS, which made no view, so its blocks were streamed
  (2.5 M triangles in 600 cycles of level 18). With the skin program on the GPU such UNPACKs (512 and up) are views too
  and the run names its blocks in the kept mesh before it copies the views in (it reads its bones from VU memory):
  level 18's kept meshes 25 -> 40 (9.0 MB).
- B5's checks: full corpus under `RC_DRAW3D=gpu` 82 of 82, quick corpus on the default path 27 of 27; A against B5 at
  1920x1080 on levels 18, 24, 6, 5, 14, the cup and the horizontal split (17 pairs) at most 0.001% of pixels over 8
  (edge pixels of thin ropes); synchronisation validation clean on levels 18 and 24. Level 18, test clock, one run each:
  the skin program's reader time 0.92 -> 0.34 ms a cycle (the CPU still does each run's last triangle, the bone scan
  and the copy of the views), the cycle's median 5.68 -> 4.99 ms.
  Times alternated strictly with A (two rounds each, medians of the two; reader ms a cycle / GPU ms a frame):
  at 120 fps level 18 A 5.22 / 1.26, B 3.46 / 1.66; level 6 A 4.89 / 1.44, B 3.17 / 1.86; level 5 A 3.93 / 1.84,
  B 3.27 / 2.03; the 8-car split A 3.83 / 1.58, B 2.92 / 1.20 (one B run); at 240 fps level 18 A 5.61 / 1.34, B 3.56 /
  1.08; level 6 A 5.07 / 1.33, B 3.46 / 1.02; level 5 A 4.23 / 1.10, B 3.39 / 1.12; the split A 3.92 / 1.18, B 2.80 /
  1.18. The GPU at 120 fps sat 0.2 - 0.4 ms above A on this day's runs, but not from the skin program: level 18 run
  A, B without skin (RC_DRAW3D_GPU=trdr,terdr), B with it, twice, gave GPU 1.30 / 1.76 / 1.67 and 1.61 / 1.99 / 1.66
  (B with the skin program at or below B without it). A second pipeline for skin batches (a specialisation constant,
  so the track programs' variant keeps its registers) was tried and measured no better (1.82, 1.86): not kept.
- **B6, reflections** (EnvRdr_VUShapeProg, the shiny pass of cars and other models, entries 0 and 0x78): its texture
  blocks go to the compute shader as TRdr's (flag bit 3), the same corners and depth bias, so the depths are the base
  pass's. Without the map the colours are the integers of the colour slot's floats, tinted. Under the map (VU memory
  10.z) the corners are environmentCorners': the normal packed in the colours' fractions, the direction from VF21, two
  reciprocal lengths a corner, emulated exactly (the lanes normalised as `norm`, the sum of squares in floats cut toward
  zero, its square root from the double root put right by exact float squares, one over it as `vuDivide`), and one
  tinted colour a block from the intensity; the block's VF31.w goes in constants quadword 13 (unused by Env), so blocks
  with another factor make another constant set (level 18: 31 k -> 56 k sets in 700 ticks). An env-mapped run's last
  triangle stays the CPU's step (VF26.w reaches the water program's packets). Level 18 in 700 ticks: 232 k batches and
  5.2 M triangles more on the GPU; the Env program's reader time 0.24 -> 0.19 ms a cycle.
- B6's checks: full corpus under `RC_DRAW3D=gpu` 82 of 82, quick corpus 27 of 27; A against B6 at 1920x1080 on levels
  18, 5, 24, 14, the cup and the horizontal split (12 pairs) at most 0.002% of pixels over 8; synchronisation validation
  clean on levels 18 and 5.
  Times alternated strictly with A (two rounds, means of the two; reader ms a cycle / GPU ms a frame), with the GPU's
  clocks sampled read-only (`nvidia-smi`, every 0.5 s, median graphics / memory MHz): at 120 fps level 18 A 5.34 /
  1.40, B 3.22 / 1.68; level 6 A 4.74 / 1.52, B 2.89 / 1.84; level 5 A 3.64 / 1.99, B 3.16 / 2.03; the 8-car split A
  3.70 / 1.72, B 2.03 / 1.92; at 240 fps level 18 A 5.62 / 1.39, B 3.32 / 1.12; level 6 A 4.94 / 1.32, B 3.07 / 1.12;
  level 5 A 4.10 / 1.28, B 3.17 / 1.25; the split A 3.78 / 1.20, B 2.09 / 1.14. At 120 fps both ways ran at low clocks
  (960 - 1,170 MHz, memory mostly 5,000, the card stepping P0 - P8 within a run); at 240 B ran at 1,605 - 1,860 MHz
  and memory 7,000, A at 1,155 - 1,740. The GPU's milliseconds at 120 follow the card's clock state more than the
  work: at 240, busier, B is below A everywhere. Either way 1.1 - 2.1 ms against a frame of 8.3 or 4.2 ms.
- **B7, water** (Rdr_VUWaterProg, which had no CPU fast path: every run was the lean reference, 1.5 - 1.9 ms a cycle of
  the reader on levels 18 and 5). The program draws each triangle three times with GS state kicked between the passes:
  as stored; in VU memory 10's colour (after the header packet with VU memory 12 as its first quadword, and the packet
  at 17); in that colour with its texture's x and y pushed from the point at VU memory 11 (the direction in x and z by
  its reciprocal length, by VU memory 9's x and y; after the packet at 14); then the header and the packet at 20 put
  the state back. `render/shape/fast_water.cpp` (only with the GPU bit; without it the run is the reference's) reads
  the input through the views and sends a block's triangles as three batches, one a pass, with the same kicks between
  them; the pass rides in the program number's second byte so the three share their constants. Every pass is drawn in
  the GS state it has in the program (the kicks write the same values each time); only triangles of one block that
  overlap on the screen change order. The block's first triangle joins the group when a model of the kicks' register
  writes (PACKED PRIM, TEX0, CLAMP, A+D: the header writes PRIM, PABE, ALPHA, CLAMP, TEX0 and three A+D, the packets at
  14, 17 and 20 ALPHA and TEST) shows that the state before it is the others' (in every run seen), else it is a group
  of its own; the run's last triangle is the reference's step (`waterStep`, the lean build's copy of the triangle
  loop). The shader: flag bit 4, the pass in bits 8 - 9; TRdr's corners without the depth bias or the tint, drawn when
  facing (no winding flag), the colour slot's words as read or VU memory 10's, the push with B6's exact reciprocal
  length. Not reproduced: VF26.xyz when the run's last triangle's last pass is not the quick path's (poisoned in
  checks); the quick path's w lanes (VF25.w, VF26.w, VF29.w), which reach the packets' ADC bit, are not read by the
  batches (VF29.w, the only one that decides a triangle, is VU memory 11's w, 0, after the first triangle's third pass).
- B7's checks: full corpus under `RC_DRAW3D=gpu`: all 82 the same in the race, cars, results, scenes, native 2D, movie,
  sound and card lines. Their picture-list lines differ from the first 3D picture (display cycle 60) on, in every
  entry and with B6's build alike: the lists are A's, and under B the triangles leave them by design, which is why
  B's steps run the full corpus with `--only game,movie,sound,card` (B1 - B6 did; nothing was re-recorded); quick corpus (default) 27 of 27; A against B7 at 1920x1080 on levels 18, 24,
  6, 5, the cup and the horizontal split (10 pairs; the test clock's presents rarely meet on level 5, so every cycle
  was asked there) at most 0.002% of pixels over 8. The water near the camera differs by 1 - 3 levels on up to 21% of
  the picture (level 5; level 18's ground 2.3% by 1): only on the near triangles that cross the guard band, which A's
  CPU clipper cuts into smaller triangles (new corners, their S T Q rounded) and B hands whole to the GPU (the design's
  "the same shape, not the same rounding", since B1); the far water, through the same three passes and the push, is
  identical, so the program's arithmetic is copied exactly. The water's rippled texture and its two blended passes
  make the sub-texel difference show over a larger area than TRdr's ground. Synchronisation validation clean on levels 18 and 5 (0 errors; the
  layer's own settings warning).
  Times (alternated A, B without water, B7; 120 fps, two rounds; reader ms a cycle / GPU ms a frame): level 5 A 4.01 /
  1.84 and 3.80 / 1.96, B6 3.40 / 1.99 and 3.01 / 2.07, B7 1.40 / 1.95 and 1.40 / 1.89; level 18 A 5.58 / 1.47 and
  5.45 / 1.46, B6 3.26 / 1.60 and 3.07 / 1.69, B7 1.83 / 1.58 and 1.86 / 1.60. The process's CPU seconds a second:
  level 5 1.59 (A), 1.27 (B6), 0.77 (B7); level 18 2.37, 1.41, 1.02. The water program's reader time 1.94 -> 0.16 ms
  a cycle (level 5), 1.46 -> 0.10 (level 18).

## The 3D as records: track, objects, cars, boned models, reflections, water and effects (2026-12-17, 0.5 stage 4b)

`NATIVE_3D_DESIGN.md`, way A. On Vulkan (the emulated GS off) the 3D's states, meshes, VU1 programs and constants reach the
renderer as records (`decomp/rc_draw3d.h`, `render/gfx/draw3d_record.h`) instead of DMA packets; OpenGL, the emulated GS,
frame records and the comparisons with the recompiled originals keep the packets (`rc::draw3d::native()`).

- The frame's list of calls stays the draws' order. `Rdr_AddMeshCall` and `Rdr_AddConstantsCall` (rdr.cpp) leave a record
  for their entry and a call to address 0; the runtime's DMA walk (`chainRecord`), the capture's chain walk and the VIF1
  reader take the record there. A record counts the stream bytes of its packet, so the draw lists' offsets do not move.
- A mesh or program packet is taken apart the first time it is drawn (its codes, its data in one piece) and reused; the
  vertex-animated objects' meshes (`TSORender`), a level's end (1,200 frames unused) and a loaded save state drop it.
- Constants (camera, tint, lights, a skin's bones, the water's light; `TRdr_VUShape`, `TRdr_VUShapeCell`, `TERdr_VUShape`,
  `Rdr_VUSkin`, `Rdr_Water`, the transparent list's camera, `RdrPolyInitCamera`) are a template packet's codes with the
  copy's bytes. The water's template is also the game's scratch for the light and texture values (`Rdr_Water` writes them
  there, then into its copy), so a template is checked by its codes only.
- State blocks (`RdrState_ForceApplyStateBlock`): the six registers as the record, sent through the loaded program's direct
  entry as the packet did.
- Batch 5: the packets built anew every picture, the effects' triangles (`RdrPolyFlush`) and the sorted transparent
  triangles (`RdrAlphaAddToDmaChain`, whose `ref` tags point at each triangle), are taken apart at once into reused buffers
  (`Rdr_AddFrameCall`; a new buffer every picture cost 1% of a race tick on level 18). `Rdr_VUShape` (version 2 shapes, no
  level uses them) is its own template.
- Still packets: textures (GIF uploads by GS address, `GfxP2_LoadTex*`, 30 a picture on level 18 from the animated ones);
  the page comparison covers what is left (0.2 MB a picture on level 18).

`RC_DRAW3D=packets` turns it off; `RC_DRAW3D=check` compares every use of a mesh with its packet and logs a packet it cannot
take. Checks: the whole corpus in check mode (82 entries, both versions): every draw list identical to the recordings,
nothing logged. The old and new builds' check lines identical at 21:9 (level 18; Europe level 5 split), 32:9 (level 18;
level 6 split side by side) and 16:9 at 120 fps (level 13). Vulkan validation: 0 errors, 0 warnings (level 18). OpenGL: the
race state and sound lines identical to the old build; its screenshots are taken off the game's clock, so pictures were
compared by eye (level 18, level 6 split): the same.

Times (`frames.py`: real time, 120 fps, 1920x1080 window, 8 cars, 3 runs each, medians of the 600-cycle windows; before ->
after):

| level | game thread, renderer's share (ms a cycle) | pages compared | reader thread (ms a cycle) | GPU (ms a frame) | process, cores |
|---|---|---|---|---|---|
| 18 | 1.72 -> 0.16 | 9.7 -> 0.4 MB | 5.91 -> 5.39 | 1.33 -> 1.30 | 3.00 -> 2.29 |
| 5 | 0.56 -> 0.11 | 4.5 -> 0.4 MB | 3.81 -> 3.91 | 1.75 -> 1.68 | 1.74 -> 1.62 |
| 6 | 1.40 -> 0.13 | 8.8 -> 0.3 MB | 5.26 -> 4.65 | 1.30 -> 1.32 | 2.70 -> 2.17 |

Under the test clock (`cost2.py`: the same 2,400 ticks of level 18 or 6 as fast as they go, 3 runs each, medians; wall and
CPU seconds of the whole process): before the records 20.85 s and 86.1 s (level 18), 19.58 s and 78.6 s (level 6); batches
1-4 18.97 s and 61.1 s, 17.94 s and 58.3 s; with batch 5 18.94 s and 61.5 s, 17.91 s and 57.6 s. The real-time table above
is batches 1-4; batch 5 lowers the game thread's share to 0.12, 0.09 and 0.10 ms and the pages compared to 0.2 MB.

The game thread's saving is the page comparison and the runtime's copy of the whole stream (11 MB a picture on level 18)
for the emulated VIF1, which Vulkan never used. Level 5's reader: six runs each, alternating builds, 3.67-4.10 before and
3.62-3.91 after (medians 3.78 and 3.90): within the runs' spread.

## The levels' animated objects move every picture (2026-12-17, 0.5)

User request: "a lot of animated objects in the levels still arent smoothed, some of them seem to run at 30fps". Four kinds
of scenery move by themselves:

| Kind | Objects | Before |
|---|---|---|
| boned (TSO flag 0x80): creatures, plants, trees, machines | 693 on the 24 USA levels, 1 to 103 a level | **stepped**: key frames 25 to 54 a second, most 30, at any frame rate |
| movers (`anim.cpp`: along a path, spinning, swinging) | 261 | every picture |
| vertex-animated (flag 0x40; levels 2, 7, 8, 14, 19, 20) | 155 | blended between key frames every picture, at the pass's game time |
| flip-book textures (`GfxTex_Update`, a new frame every 3 of 59.94 Hz) | below | 20 a second; **left as they are** |

`rc_scenery_anim.cpp`: with **Smooth motion** on (and `RC_REALTIME`) a boned object is drawn at the blend of the two key
frames around its time. A bone's turn goes along the shortest arc, so nothing shrinks; its place follows the curve through
the neighbouring frames. A looping animation blends from its last frame to its first. Where one step is far longer than the
animation's others (an object put back to its start: `findCuts`), nothing is drawn between. The time is the cars'
presentation time. Vertex-animated objects take that time too.

Drawing only: the pose the collision reads stays the whole key frame, on the logic ticks (the section above), and the
sounds are timed by the whole frame as before. With Smooth motion off whole key frames are drawn
(`RC_SCENERY_ANIM=steps` forces that; `original` runs the original's code).

**Flip-book textures**, which still change 20 times a second: the water (levels 1, 5, 6, 9, 11, 12 and their sequels) and
waterfalls (8, 9), the lava cracks of level 3, the wavy floor, arrows and TV screens of level 4 (TV screens on 10 too), the
wall waves of level 10, the lab and ship screens of levels 2, 8 and 11, the arrow sign of level 5, the flock of birds of level 7, and
the weapon effects on every level. The frames are whole pictures: blending two would blur them, not move them.

**Measured** (`RC_VFX_TRACE=boned,vertexanim`, 600 ticks of a race, share of pictures in which an object's pose changed;
median over the level's objects, stepped -> smooth):

| | 60 fps | 120 fps | 240 fps |
|---|---|---|---|
| level 1, 16 boned objects | 73% -> 100% | 55% -> 100% | 41% -> 100% |
| level 8, 1 boned object | 79% -> 100% | 54% -> 100% | 37% -> 100% |
| level 16, 87 boned objects | | 25% -> 100% (85 at 100%) | |
| level 8, 10 vertex-animated | 100% -> 100% | 100% -> 100% | 100% -> 100% |

Vertex-animated objects were already blended every picture (the game advances them by the milliseconds since their last
draw, and bit 0x400 stops a second advance in a picture); they now take the cars' presentation time as well. In both splits
level 8's vertex objects and level 4's boned ones change every picture (level 4 horizontal: 26 of 28 at 100%); the rest are
parts that hardly move. Smooth motion off on level 4 at 120: 25%, as before. Level 20's eight vertex objects play once and
stop; Europe's level 8 has no running vertex animation at a race's start (the same 49 idle objects as the USA level, which
adds 10 that run). Europe levels 1, 4, 7, 8, 16, 19, 20 measure as the USA's. The front end's and the podium's scenery go
through the same code: at 120 fps the menus' 21 moving boned objects 24% -> 100% median (18 at 100%), the cup with its
podium 24% -> 100% median; the objects below 100% hold still in their own data for a while or stand while the game's clock
does.

Corpus: with `RC_SCENERY_ANIM=steps` all 82 entries match the earlier recordings; with smooth motion all 82 differ only in
their 3D lists and in the 2D lines of the same pictures (the 2D hash holds each command's number in the frame); race state,
cars, results, scenes, sound and card files are unchanged everywhere. Recorded again, each run twice.
Cost (`cost.py`, 2,400 ticks under the test clock, 4 runs each, median wall time, stepped -> smooth): level 16 (103 boned
objects) 11.08 -> 11.00 s, level 4 (89) 11.96 -> 12.02 s: within the runs' spread.

## The cars' aerials move every picture (2026-12-18, 0.5)

User report: the aerials on top of the cars "seem to be still animating around 30fps". Each car's aerial is an effect
(`VfxHandler_Aerial`, visfx10.cpp) whose handler runs on the effects' 25 ms clock (B2) and sets the six section offsets
(+0x40 to +0x9f, from the aerial's base in the world) by its spring and bend. Every renderer drawing from them held the
shape between runs, so at 120 fps the shape changed in one picture of three.

`rc_vfx_pace` (`aerialRan` / `aerialDrawn` / `aerialSection`): the handler gives the offsets before its run, the table
keeps both by effect address, and the renderers read the offsets blended one run behind with the handlers' factor (as the
weapons' values, `valueDrawn`), only with Smooth motion and `RC_REALTIME` on. No blend for a first run, offsets no longer
the run's (the effect gone or reused), a record over 100 ms old, or a step of over 200 units (a reset). Drawing only: the
stored offsets are never written, the handler and everything else read them as before. Readers changed: the aerial
(`VfxRenderer_Aerial`), the lightning along it and its sparks (`VfxRenderer_AerialLightning`), the damage lightning
(`VfxRenderer_DamageLightning`, base and points), the heat ray's tip (visfx6), the terror's and the heat-ray blast's
(visfx11), the rocket on the aerial (visfx4) and the blast lightning between two aerials (visfx.cpp), through
`VfxCarAerialValDrawn` where they used `VfxCarAerialVal`; the handlers keep `VfxCarAerialVal`. The two views of a split
take the same blend (made once a picture).

Measured (`RC_VFX_TRACE=aerial`, level 5 in real time, 8 aerials, share of drawn pictures in which an aerial's tip moved,
stored -> drawn): 120 fps 31.8% -> 96.1% (25,802 pictures), 240 fps 15.8% -> 95.2% (49,850); the rest is an aerial at rest.
Corpus: with `RC_REALTIME=0` and with `RC_INTERP=0` seven race entries (reverse, both splits' drives, level 5, race-120,
drive, level 24) match the earlier build's runs exactly; with the defaults 70 of 82 entries differ only in their picture
lists (3D and the 2D lines of the same pictures); race state, cars, results, scenes, sound and card files unchanged.
Recorded again, each run twice.

## Back in the pause menu (2026-12-17, 0.5)

User decision: the pause menu shows **Back** in its hint bar on every page, as the front end does, and on its first page Back
resumes the race as Resume Race does, for the player who paused. In the confirm boxes Back is No.

- `rc_enhance_menu.cpp`, `showBackHints`: the hint texts of the pause menu and every page below it get the front end's Back
  before them, in each language. The results and the cup ranking are not below it and keep theirs.
- `main2.cpp`: Back on the first page resumes. `InputHoldMenuBack` (input.cpp) keeps that press from the race until the
  button is let go, so it neither drives the car nor opens the menu again.
- `amenu_process.cpp`: the back sound.
- **The debug pages in French**: most of their French texts on the Europe disc are just "D" (German and Spanish are the English
  words). `fillMissingTexts` uses the English text wherever a language has a single letter, on the Debug Menus row and every
  page below it.

Checked by picture, USA: single race, time trial, championship race, Track Editor race, both split layouts with either player
pausing, keyboard prompts for both players, prompts off, menu scale 0.5x, 4:3. Europe: 4:3 in all four languages, a
vertical split at 32:9. `RC_BOOT_SPLIT=2` (a test aid) boots a split race that player 2 can pause.

## The 2D as native draws (2026-12-17, 0.5 stage 4a)

Design and reasons: HUD_NATIVE_DESIGN.md. Under the default renderer the triangles of the HUD, fonts, sprites and menu
boxes are records inside the 2D packet (`render/gfx/draw2d_record.h`: a PACKED NOP tag with a magic number, one place an
element, float positions) instead of GIF vertices. `decomp/rc_draw2d.*` writes them, `GifWalker` hands them to
`Gif2dReader::draw2d`. Lines and register writes are still packets.

- **When**: `rc::draw2d::native()`: the emulated GS is off and no recompiled function can share the open GIF tag
  (`RC_DECOMP=0`, `RC_DECOMP_SKIP`, `RC_SHADOW`, the oracle). OpenGL and `RC_VK_GS=on` keep the packets.
  `RC_DRAW2D=packets` forces them; `RC_DRAW2D=records` forces the records beside the emulated GS, for `RC_FRAME_RECORD`
  (a clip recorded with the GS off has no texture memory: `rc_replay` draws it black).
- **Positions**: the list holds the same 1/16 pixel as before; what rounding drops goes to `SubpixSide`, in spans marked
  `centred` (the 2D rounds, the VU1 programs cut off). Only the enhanced picture uses it.
- **Corpus**: the list hash (`L`) does not cover that rest, so the check log has an `N` line a display cycle for it.

**Measured.** Draw lists with records against packets: identical in the quick corpus as recorded before the change, level
18's whole race (27,152 pictures), a split race at 32:9 with HUD scale 60%, the menus at 21:9 with menu scale 70%, the
editor at 16:9 and Europe's menus at 4:3. Pixels (one clip of 8 cycles, `rc_replay` at 3.3x4.5): identical with
sub-pixel positions off; with them 100 to 195 of 6.8 million colour samples differ. Level 18: the reader 6.22 to 6.26 ms a
cycle, before 6.22 to 6.23. Vulkan validation: 0 errors in a split race and the menus.

## Display and Graphics, two pages of Game Options (2026-12-17)

User decisions. The renderers are named **Vulkan (Native)** and **OpenGL (Emulated)** (`renderer=vulkan|opengl` as before), and
OpenGL stays in the game for good. **Graphics** is a row of Game Options, below Display, in the front end and the pause menu
("Graphismes", "Grafik", "Gráficos"; the accented letter is in both fonts).

**Where an option goes** (check every new one): Display is what is on the screen and how it is laid out; Graphics is how the
picture is drawn, its quality and its smoothness; sound goes under Audio, devices under Controls. A new setting goes beside
the rows it belongs with, in both the front end and the pause menu.
- Display: Screen mode, Aspect ratio, HUD and menus, HUD scale, Menu scale, Split screen, Button prompts, Loading screens.
- Graphics: Renderer, Frame rate, Smooth motion, V-Sync, Variable refresh, Anti-aliasing, Texture filter, Text and HUD filter.

`rc_enhance_menu.cpp`: a setting's number is its `Setting` (its entry in `kChoices`); the pages' rows and their order are
`kDisplayRows` and `kGraphicsRows` alone. The menu code returns from a page to the first row; for these pages (and Cheats, the
pause menu's Audio Setup and Controls) `poll()` puts the highlight back on their own row, as for Quit Game. The game's own
pages (Game Setup, Audio options, Controls in the front end) still return to the first row.

The renderer row is the widest of its page, and the menu code does not measure a list's last choice: "OpenGL (Emulated)" fits
because the panel is padded (about 15 of 640 pixels left); a longer name would not be allowed for. Labels on one line do not
pass through `AmenuRemovePercentS`, so "next start" keeps its s.

Checked (both versions): every row of both pages changed with the pad in the front end and in a race's pause menu, then
settings.ini read: each changed its own key and no other, live; Screen mode was not changed (it would cover the desktop). 4:3 and
16:9, menu scale 1.0x, all four languages in the front end, Spanish in the pause menu. Corpus: the card plans step over the
new row (card files as before); `menus` now walks both pages; those four entries were recorded again.

**The race HUD beyond 21:9** (decided 2026-12-17): it follows the screen's corners at every width, as it does. Looked at again at
32:9 with one player and both splits: position, laps, speed and map at their corners (the vertical split's map on the dividing
line); no weapon was held in those pictures.

## Window icon from the memory card icon (2026-12-03)

The PS2 memory card browser shows a game save as a 3D model: for RC Revenge Pro the black van with red flames (the
track saves show a piece of track with a chequered flag). The front end hands the load/save code its icons
(`LoadSaveSetupClass`, from FrontEndSetupMenus): pointers at `loadSaveVarG + 0x100..0x10c`, sizes `iconSize1G[0..2]`
(the game save, as the three icon.sys slots: the same van, the other two in livelier poses) and `iconSize2G` (the
track save). `rc::saveIcon::capture()` (decomp/rc_save_icon.cpp), called right after, decodes the first
(decomp/rc_save_icon_draw.h: the .ico format, a small textured z-buffered rasterizer, PNG and ICO writers), draws shape
0 from the front three-quarters (yaw 30, pitch 15) at 16, 24, 32, 48, 64 and 256 pixels and writes `icon.ico` into the
working folder when it changed. platform/win_icon.cpp posts WM_SETICON to the game's window (posted: the window's
thread may be waiting on the game's), at start from an existing `icon.ico` and again after the capture. The launcher
writes `%APPDATA%\Microsoft\Windows\Start Menu\Programs\RC Revenge Pro Re-Amped.lnk` (to itself, icon
`<data folder>\icon.ico`) before and after the game runs, when the icon exists and the shortcut points elsewhere.
No game art is in the repo or the release (`icon.ico` is in .gitignore).

The .ico format, as decoded: header (0x00010000, shape count, texture type (bit 3: compressed), 1.0f, vertex count);
per vertex shape count x int16 xyzw (4096 = 1), a normal (4 x int16), u, v (int16, 4096 = 1), rgba; then the
animation: 5 words (id, frame length, speed, offset, frame count), per frame a shape and a key count and key count x
(time, weight) floats; then the texture: a u32 size and RLE u16 words (bit 15 set: 0x8000 - (code ^ 0x8000) literal
words; else the next word repeated `code` times), 128 x 128, 5:5:5 colour.

Checked (2026-12-03): USA (tools/play.ps1) and Europe (the release launcher, empty data folder): `icon.ico` written
1.5 s after start with RC_SKIP_INTRO=1, WM_GETICON returns the van at 32 and 16 px; a second start with the file has the
icon 0.5 s after the window opens (before the intro); the launcher's shortcut points at itself with the icon. Not
checked: what Explorer shows for the shortcut, and DPI scales above 100%.

## Frame pacing (presenting in step with the game)

What the stutter really was: the window loop presented at its own fixed rate (raylib's SetTargetFPS, or the screen's
V-Sync) while the game makes a field on its own clock (EeScheduler, 59.94 or the race rate). The picture is grabbed
once per field (UploadFrame latches when the field number changes), so a grab just after a field starts, before the
game has flipped to the new picture, shows the old one again, and the next grab skips one. With two clocks of nearly
the same rate the grab drifts slowly through the field: bursts of repeat/skip pairs lasting 0.2-4 s every 10-20 s.
Measured with PS2X_FRAME_TIMES + PS2X_FRAME_HASH=1 (image_changed 0 = a repeated picture; new column field_phase: where
in the field the picture was grabbed): USA level 5, 60 fps, V-Sync off, 163 repeated pictures in 34 s of race.

Now (ps2_runtime.cpp, lockToFields): unless variable refresh is on, the loop waits until a set part of the way into
the current field (PS2X_PRESENT_PHASE, default 0.5; `off` restores the fixed-rate cap) and presents once per field.
EeScheduler::fieldStartNanoseconds() gives the field's scheduled start (the steady grid, not when the game thread got
to it). Sleep to 2 ms before, then yield.

**Re-measured 2026-12-03** (this replaces the first results, which were windowed at 1x-2x with PS2X_FRAME_HASH=1 and
compared different stretches; "163 -> 0" and "60 fps V-Sync before: 0" were not like-for-like, and the V-Sync 60 "before"
and Europe "before" were never measured). All on the RC_BOOT_LEVEL=5 demo, not a driven race; Ryzen 7 3700X, RTX 2070
Super, 120 Hz. Fullscreen, 4x, V-Sync on, the user's settings; seconds 14-28 and 33-43 of each run:
- 120 fps, read-back (what v0.2.0 ships): about 45-58 presents/s, 17-24 ms a present spent preparing the picture, lock on
  or off alike (differences between runs are as large). At 1x 108/s and at 2x 106/s: the cost comes with the resolution.
- 120 fps, PS2X_GS_DIRECT_PRESENT=1 (shared GPU textures, off by default on Windows, on by default on Linux): 119.5/s,
  0.6 ms. Three runs each, pictures by source_sequence: lock off 4.5-6.9% repeated, 1.8-2.8% skipped, interval sd 0.08 ms;
  lock on 4.8-5.5% repeated, 2.8-4.6% skipped, sd 0.9-2.0 ms. The lock does not help there and spaces presents worse.
- 60 fps, V-Sync on: direct, lock on or off: no repeats or skips. Read-back: 41 repeated pictures without the lock, 12 with.
- The shot at field 2400 with direct presentation looks right (orientation, colours, full frame).
Windowed, V-Sync off, 60 fps, read-back, the lock does remove most repeats (p-off/p-lock 149 -> 14 in a run, the 14 at a
level load). Earlier windowed 120 and 144 runs: fewer repeated pictures (388 -> 171, 422 -> 269) but more irregular field
steps (394 -> 717, 287 -> 725); the field number is read after the swap, so the second figure may be partly an artefact.
Done (2026-12-03, user's choice): direct presentation on by default on Windows too (gs_gl.cpp; PS2X_GS_DIRECT_PRESENT=0
reads back as before, and a driver that cannot share the contexts falls back to it, logged), and the lock only with
V-Sync off (swap interval 0). Checked after the change, demo level 5, seconds 14-40, pictures by source_sequence:
USA fullscreen 4x V-Sync 120: 119.7/s, 6.7% repeated, 2.0% skipped, sd 0.08 ms; Europe the same: 118.0/s, 5.9% / 2.1%
(one 375 ms gap at a level load); USA windowed V-Sync off 60: 60.0/s, 0.6% / 0.1%; V-Sync off 120: 119.4/s, 2.6% / 1.2%;
the intro movies present normally (shot right); read-back for comparison: 39.2/s, 62% skipped. Not checked: switching
fullscreen with F11 (cannot be driven from PS2X_PAD_LIVE), other GPUs or drivers, the read-back fallback being chosen.

## DXGI presentation (2026-12-08)

Why: on a 120 Hz FreeSync/G-SYNC Compatible screen in borderless fullscreen with variable refresh on, the monitor's
own counter dipped from 120 to 107-115 every few seconds although the game hands its pictures over evenly
(PS2X_FRAME_TIMES: 117/s, none over 13.3 ms). NVIDIA's "Vulkan/OpenGL present method = Prefer layered on DXGI
swapchain" cures it: an OpenGL window's SwapBuffers is not a flip-model present, so the window does not get independent
flip (the screen scanning out the game's buffer directly, which variable refresh needs) as reliably as a D3D game.
Players should not have to change driver settings, so the game now does what that option does.

How (`third_party/ps2recomp/ps2xRuntime/src/lib/ps2_dxgi_present.cpp`, `include/ps2_dxgi_present.h`; Windows MinGW
builds only, `PS2X_DXGI_PRESENT` defined by the runtime's CMakeLists, with d3d11 and dxgi linked):
- `ps2_dxgi_present::initialize()` runs in `PS2Runtime::initialize` after the window and its GL context exist (not
  with a host platform or headless): a D3D11 device on the adapter OpenGL uses (matched by the GL device's LUID from
  GL_EXT_memory_object_win32, else the high-performance adapter), a `DXGI_SWAP_EFFECT_FLIP_DISCARD` swap chain on the
  window (3 buffers, R8G8B8A8, `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING` when the system supports it, maximum frame
  latency 2, Alt+Enter and window changes left to the game), and a D3D11 texture registered with OpenGL through
  WGL_NV_DX_interop2 and attached to a GL framebuffer.
- Everything is still drawn by OpenGL into the window's default framebuffer as before (the picture, the debug panel,
  the F3 overlay, the save-state message); screenshots and PS2X_WATCH_RECT read it as before. Only the swap changes:
  raylib's EndDrawing calls glfwSwapBuffers, which the runtime's link option `-Wl,--wrap=glfwSwapBuffers` (INTERFACE
  on ps2_runtime) sends to `__wrap_glfwSwapBuffers`. With DXGI active that locks the shared texture, blits GL's back
  buffer into it upside down (GL's rows run bottom up, D3D's top down), unlocks, copies it to the swap chain's back
  buffer and calls Present; OpenGL never swaps the window. Otherwise it calls the real glfwSwapBuffers. raylib's own
  frame timing (GetFrameTime, SetTargetFPS) is untouched, so nothing else in the loop changed.
- Modes (`setMode` each loop from the settings): V-Sync on Present(1, 0); off Present(0, ALLOW_TEARING); variable
  refresh with V-Sync off or adaptive Present(0, ALLOW_TEARING), with V-Sync on Present(1, 0), the loop's existing
  pacing unchanged (each new game field presented as it comes, the race capped 3 below the screen's rate by
  rc::settings::raceRefreshHz). Adaptive without variable refresh (DXGI has no such mode): Present(1, 0) when the
  picture comes within 1.05 refreshes of the last present, Present(0, ALLOW_TEARING) when later, like
  WGL_EXT_swap_control_tear. GL's swap interval is still set too, for a fall-back mid-run.
- The window's client size is checked at every present; a change (F11, the Screen mode setting, a resize, a move to a
  monitor of another size) unregisters the shared texture, calls ResizeBuffers and registers a new one (logged
  `[present] DXGI swap chain resized to WxH`). Minimised: nothing is presented. Device lost (DEVICE_REMOVED/RESET/HUNG)
  or any failed call: everything released and OpenGL's SwapBuffers used for the rest of the run, logged once
  (`[present] DXGI presentation stopped: ...`). Released before the window closes.
- Fallback at start, logged once as `[present] OpenGL SwapBuffers (DXGI flip model not used: <why>)`:
  PS2X_PRESENT_DXGI=0, no WGL_NV_DX_interop2, missing functions, D3D11 device creation, swap chain creation (it fails
  if the driver already presents the window through its own DXGI swap chain, for example with NVIDIA's "Prefer layered
  on DXGI swapchain" set), wglDXOpenDeviceNV or the registration failing. Success: `[present] DXGI flip model (flip
  discard, 3 buffers, tearing allowed) on <adapter> (<how it was picked>), WxH, OpenGL picture shared through
  WGL_NV_DX_interop2`. This machine (RTX 2070 Super) takes the DXGI path, adapter by LUID.
- PS2X_PRESENT_LOG gained columns (docs/TESTING.md): path, the longest present (ms), and from
  IDXGISwapChain::GetFrameStatistics per second: pictures shown, the screen's refreshes, refreshes with no new
  picture, presents never shown; and the composition mode from IDXGISwapChainMedia::GetFrameStatisticsMedia. With DXGI
  a `shot` also writes `<name>.dxgi.png`, a read-back of the texture the swap chain was given.

Measured (USA, RC_BOOT_LEVEL=5 demo, race_fps 120, the scratch runner: PS2X_GS_HW_SCALE=2, 21:9; one run each, seconds
22-30 of the present log, the steady part of the race; RTX 2070 Super, 120 Hz VRR screen):

| | presents/s | longest gap | longest swap/present | DXGI: shown/s, refreshes/s, composition |
|---|---|---|---|---|
| fullscreen VRR, GL | 115.7 (min 111) | 55.6 ms | 54.3 ms | |
| fullscreen VRR, DXGI | 117.0 (min 116.9) | 11.5 ms | 3.3 ms | 117.0, 113.0, 1 |
| fullscreen V-Sync on, GL | 119.7 | 9.1 ms | 8.6 ms | |
| fullscreen V-Sync on, DXGI | 118.8 | 9.5 ms | 9.1 ms | 118.8, 123.1, 1 |
| fullscreen V-Sync off, GL | 120.0 | 8.4 ms | 0.2 ms | |
| fullscreen V-Sync off, DXGI | 120.0 | 8.6 ms | 3.4 ms | 120.0, 115.5, 1 |
| windowed VRR, GL / DXGI | 117.0 / 117.0 | 12.0 / 11.5 ms | 3.1 / 3.3 ms | 117.0, 120.1, 0 |
| windowed V-Sync on, GL / DXGI | 119.8 / 118.8 | 9.2 / 10.2 ms | 9.0 / 9.1 ms | 118.8, 120.0, 0 |
| windowed V-Sync off, GL / DXGI | 120.0 / 120.0 | 8.5 / 8.4 ms | 0.2 / 3.2 ms | 120.0, 120.0, 0 |

Over seconds 6-26 (which include the demo's first 15 s, where both paths present only 100-107 a second while the game
makes 116 fields: field steps of 2 in the frame times, the window loop missing fields, not the presentation):
fullscreen VRR GL longest gap 74.9 ms (swaps of 44, 70 ms), DXGI 15.0 ms (presents at most 3.2 ms).
- The point: in fullscreen with variable refresh, OpenGL's SwapBuffers stalled now and then for 40-70 ms (one run:
  swaps of 44, 54 and 70 ms in 25 s; windowed, and fullscreen without VRR, none over 9 ms), which fits the monitor's
  counter dips; through DXGI no present took over 3.7 ms in any run (16 runs).
- composition 1 (DXGI_FRAME_PRESENTATION_MODE_OVERLAY) in every fullscreen DXGI run and 0 (composed) windowed: the
  fullscreen window's buffers go to the screen without the desktop composing them. In fullscreen the refreshes per
  second follow the pictures (98-123, not a fixed 120): the screen is running variable refresh, also with V-Sync on
  or off (the driver's G-SYNC applies to any independent-flip window); windowed it stays at 120.
- The present costs about 0.6 ms a picture (median; the lock, blit, copy and Present), now and then 3 ms, where GL's
  swap with V-Sync off took 0.1-0.4 ms.
- `.dxgi.png` against the GL screenshot: pixel for pixel the same in every shot taken (the demo race windowed and
  fullscreen 1920x1080, the intro movies and the main menu (run-usa-intro, 6 shots), a vertical split-screen race
  with both HUDs and the map); so orientation, colours, the whole frame and the HUD reach the swap chain unchanged.
- Adaptive without VRR, fullscreen: 118.2 presents/s, longest gap 11.3 ms, presents at most 3.3 ms.
- Presents never shown (`dropped`): 0-6 in 20 s; SyncRefreshCount under variable refresh counts the screen's
  actual refreshes, so "refreshes with no new picture" is only meaningful at a fixed rate (windowed: 120 against 117
  shown at the VRR cap, about 3 a second, as expected).

Not checked: AMD and Intel drivers (they expose WGL_NV_DX_interop2 but nothing here ran on them; the fallback is
logged if they refuse), hybrid laptops (the adapter match by LUID), HDR and 10-bit output (the swap chain is 8-bit
SDR, as the GL window was), multiple monitors and moving the window between monitors of different rates, F11 and
the Screen mode setting mid-run (the resize path ran at start-up when PS2X_FULLSCREEN=1 resized the window from
1680x720 to 1920x1080, logged), minimising, device loss (no way to cause one here), what the monitor's own counter
shows (the user should look: VRR on, borderless fullscreen, without the NVIDIA present-method setting; the
setting can now be left at Auto, and with "Prefer layered on DXGI" set the game falls back to GL, logged).

## Draw-time animations at high frame rates (2026-12-08)

The user saw the bouncy bomb spin faster as the frame rate went up. Above the video rate the race loop draws several
passes per logic tick (rc_frame_tick.h), and some draw functions step state every call. An audit of the draw path
(an Opus subagent, read-only) found them; each now steps only on a logic pass (`frametick::logicPass()`):
`VfxRenderer_Bomb` (spin, drawn part of the way to the next step with `blend()` between ticks),
`VfxRenderer_RocketSmoke` (rocket spin, the same), `Vfx2Renderer_LightGlow` (pulse), `VfxRenderer_HeatRayDamage`
(flash countdown), `Vfx2Renderer_RouteFinder` (chase lights), `ObjectRenderLights` (brake/head-light blips),
`PickupRenderAll` (respawn flicker), `WeaponRenderAll` (fake pickup flicker: between ticks drawn as the tick left it),
`HudMiddle` (weapon icon fade), `holdPodiumCar` (hop roll), `Vfx3Renderer_RocketCar` (front-end exhaust puffs).
The race loop also puts the game's `rand()` state back after the drawing on passes between ticks (main.cpp), so the
effects' per-draw rolls no longer change the AI's random route choices with the frame rate. Outside the fast loops
`logicPass()` is true, so the oracle and the 60 Hz game are unchanged. Checked: USA level 5 demo at 240 and 60, no
errors, picture right at 240. Not checked: TaskProcess / TBoxProcess, which still run every pass (tasks reschedule by
time; anything inside counting frames would also run fast).

Frame drops (same day, the user's 120 Hz VRR setup, windowed tests): in the session's first race the race loop managed
80-110 passes/s for its first ~16 s with one thread at a full core and a second thread busy only then, plus one 46-57 ms
gap; the same level raced again straight after held 117/s with no gap over 14 ms. The GL renderer links its programs
once at start, so it is not shader compilation; a first-sight cost (textures?) is the guess. Not found yet.

## Even presentation time for the blends (2026-12-11)

Follows B3's finding (the game clock jitters against the frame clock). **Done** (two points for the user, below). Files: decomp/rc_frame_tick.h/.cpp
(`rc::presenttime`), decomp/src/gametask.cpp (`interp::blendFactor`, a trace), decomp/src/main.cpp (the call),
decomp/rc_vfx_pace.cpp (the shared handler phase and the projectile blend).
- **What:** every draw-time blend in the race (cars, wheel spin, scenery, rocket and bomb, the effects' handler phase,
  B1's cameras through the car's blended pose, the step-mode camera blends) takes its factor from one presentation time
  per pass, `presenttime::ms()`, instead of the pass's game time (`TimerGet`, whole ms, read at the pass's start).
- **How it is derived:** each pass (`update(game ms)`, in the race loop right after `TimerGet`) it advances by the
  frame's `frametime::dt()` times the game clock's rate against the frame clock (decaying sums over ~0.3 s: 1 above
  ~30 fps, lower where game time slows, B0b), then is pulled towards the game time by `1 - exp(-dt / 120 ms)` of the
  gap (drift is pulled back gently), held within 5 ms ahead and 10 ms behind the game time, and never goes backwards.
  A gap over 40 ms (a hitch) or a loop's first frame takes the game time at once. Paused: the timer stops and dt is 0,
  so it is held; nothing drifts across a pause.
- **Held to the steps:** the blend factor `(ms - step) / period` is at most 1 (never past the latest simulated state:
  a hold) and at least -0.25 (a time a little before the latest step draws the state that far back along that step,
  the same linear blend, instead of a hold); the handler phase stays 0..1 (the `ahead` helpers hold at 0).
- **Off:** `RC_REALTIME=0`, Smooth motion off, or `RC_PRESENT_TIME=0` (test aid, the "before" runs): the game time as
  before, exactly (the old factor code path).
- Test aid: `RC_VFX_TRACE=present`: per frame the presented time, latest step and factor. Scratchpad `pttools/`.

**Checks** (scratchpad `b8/pt-*`, `pt-batch1.sh` / `pt-batch2.sh`; level 5 autopilot races as B3 (`b3-set1.sh`), windowed,
`PS2X_VRR=0 PS2X_VSYNC=off`, every `[settings]` line names its own folder; "old" = `RC_PRESENT_TIME=0`, the code path
before this change; analysis `pttools/pt.py`, `proj.py`, `eff.py`, `pause.py`):
- **Smoothness against the frame clock** (frame-to-frame speed jump / mean speed, 90th percentile per track or per 1 s
  window, median; old -> new):

| | USA 60 | USA 144 | USA 240 | EU 60 | EU 144 | EU 240 |
|---|---|---|---|---|---|---|
| player's car (as drawn, `[cam]`) | 0.06 -> 0.01 | 0.14 -> 0.00 | 0.47 -> 0.02 | 0.07 -> 0.01 | 0.00 -> 0.00 | 0.47 -> 0.02 |
| rocket / bomb (tracks at >= 1000 units/s) | - -> 0.04 | 0.13 -> 0.06 | 0.31 -> 0.10 | 0.07 -> 0.02 | 0.06 -> 0.06 | 0.41 -> 0.12 |
| scenery (3 tracks) | 0.15 -> 0.12 | 0.14 -> 0.10 | 0.66 -> 0.10 | 0.15 -> 0.12 | 0.12 -> 0.10 | 0.66 -> 0.10 |
| car's place on screen (wobble +-25 ms of frame time, x1000, p50 / p95) | .103/.233 -> .099/.216 | .108/.235 -> .109/.234 | .112/.239 -> .117/.269 | .103/.251 -> .099/.226 | .112/.244 -> .113/.274 | .112/.248 -> .112/.250 |

  Runs `pt-u60(-old)`, `pt-u144(-old)`, `pt-u240(-old)`, `pt-e60(-old)`, `pt-e144(-old)`, `pt-e240(-old)`. The
  remaining ~0.1 for scenery and projectiles is their whole-unit positions (a few units a frame at 240). The car's
  place on screen was already steady (camera and car both followed the same game time) and stays so (same presentation
  time for both); the p95 moves within run-to-run spread.
- **Lag** (the latest step's end, step + period, minus the presented time, ms; mean / p50 / p99 / max; old = game time):
  USA 240 10.49/10.0/20/20 -> 10.69/10.69/21.5/24.9; EU 240 10.46/10.0/20/20 -> 10.62/10.63/21.3/24.1; USA 144
  10.51/11/20/20 -> 10.54/10.43/20.4/20.9; EU 144 10.52 -> 10.51 (max 20.6); USA 60 10.57 -> 10.53 (max 20.4); EU 60
  10.50 -> 10.50 (max 20.4). The mean grows by at most 0.2 ms (240). The maximum passes a step only on the frames where
  the presented time is a little before the latest step (240: 4.6% of frames, at most 0.25 step); the factor reaches 1
  (a hold at the latest state) on 1.0-1.2% of frames at 240, 0.1-0.4% at 60-144.
- **Why the -0.25 (`eff.py`, the drawn time's speed jump p90 / p99):** USA 240 0.035 / 0.15 as built; with a hold at 0
  instead 0.118 / 0.78; with game time 0.62 / 1.16.
- **Wheels** (level 1, `pt-w240-old` -> `pt-w240`, B3's `wheel.py` against the frame clock, `pttools/wheelf.py`:
  |drawn turn rate / expected - 1| median / 90th percentile): 0.062 / 0.632 (one frame backwards) -> 0.012 / 0.043 (none
  backwards). Same runs: car 0.91 -> 0.04, scenery (18 tracks) 0.63 -> 0.05.
- **Low rates and pause** (`pause.py`): ~6.6 fps (`pt-ulow`, `RC_TEST_PASS_SLEEP_MS=150`, 100 ms frames, 33 ms of game
  time each): the rate estimate follows the slowed game time (presented time 33.2 ms a frame median, 95% within 2.3 ms
  of the game time; once a game second the game time itself moves 2 ms in a frame and then 33, drawn 6.9 then 27.5),
  never held or backwards; two pauses in it and two at 240 (`pt-p240`, 618 and 643 paused frames): the
  presented time is held while paused and goes on at the game's rate on resume (game time - presented 0.5 / 1.3 ms in
  the frames after; no drift). The frame that enters the pause (frametime 0, game time +5 ms) takes the game time.
- **~30 fps** (`RC_TEST_PASS_SLEEP_MS=30`, two pairs, `pt-u30(-old)`, `pt-u30b(-old)`; runs at this rate vary a lot):
  the drawn time's jump p90 0.126 / 0.257 -> 0.094 / 0.119; scenery 0.25 / 0.35 -> 0.20 / 0.17; car 0.05 / 0.19 ->
  0.09 / 0.10. Lag mean 8.9 / 9.0 -> 10.2 / 10.0 ms (+1 ms: the game time jitters most here, and the presented time
  stays up to 5 ms behind its spikes); the drawn lag at most 25 ms.
- **Split screen** (`pt-split240`, level 4, 4 cars, ~188 fps): car 0.02, scenery (8 tracks) 0.08; lag mean 10.49 ->
  10.84 ms. Both views draw at the one presentation time.
- **Looks right:** shots at 240 (`pt-s240`, level 5: boats, wakes, rockets) and split screen at 240 in both versions
  (`pt-split240`, `pt-esplit240`): cars, scenery and effects in place; nothing doubled or frozen.
- **Off is off:** `RC_REALTIME=0` (`pt-u240-rt0`) and Smooth motion off (`pt-u240-sm0`): presented = game time on every
  frame.
- **Simulation untouched** (`pt-a60`, `pt-a240`, level 5, `RC_TICK_LOG=2 RC_RAND_AUDIT=1 RC_HASH_PARTS=1`, seed 15750
  both): the tick hashes agree for 535 ticks (the race start) between 60 and 240, as B1-B3; the simulation streams are
  drawn only by B0b's S callers (`AINodeChooseNodeRoute`, `AINodeCreateLinkInfo` 168, `MainSetCars` 27, `PickupAllSpawn`
  22, `AIWeaponDecideToFire`, `PickupGiveWeapon`, `WeaponHitCar`, `pickupRounds`).
- **For the user:** (1) the presented time's lag behind the latest step: mean +0.2 ms at 240 (none at 60/144), +1 ms at
  ~30 fps; its maximum passes one step by up to 0.25 step (5 ms) on the ~5% of frames at 240 that fall just before a
  step that the game time had already crossed, drawn by extending the step's blend backwards. A hold there instead
  keeps the maximum at one step but brings back p99 jumps of 0.78 (`eff.py`): `presenttime::kBackShare` (0.25 / 0).
  (2) The front end's blends (`rc::frontinterp`) already use `frametick::blend()`, on the emulated vblank clock, the
  same clock as frametime; not changed.

## Pacing B3: animated textures, lights and blends in real time (2026-12-11)

REALTIME_PACING_DESIGN.md batch B3, decisions D2, D7. **Done** (one finding for the user, below). Behind `RC_REALTIME`
(default on; `=0` the behaviour before B3, exactly). Changed: decomp/rc_frame_tick.h/.cpp, rc_vfx_pace.h/.cpp,
decomp/src/rdr.cpp, gfx_p2.cpp, misc.cpp, object.cpp, object3.cpp, pickup.cpp, weapon.cpp, gametask.cpp, main.cpp,
ai.cpp (the test hash). No visfx file, camera.cpp, hud.cpp or menu file was touched.

**Clock per item:**
- **Presentation frame clock** (`frametick::presentTicks()`, called once per picture by `Rdr_EndFrame`): the original's
  59.94 Hz frames the picture stands for, from the emulated vblank's time (the host clock's when a pass outlasts it),
  the part carried, at most 6 (the 100 ms clamp). Not stopped by the pause (the original kept these going while
  paused), so it is not `frametime`. It drives: the **animated textures** (`framecount` steps by it; frame =
  framecount / 3, 20 a second), the **shield shimmer** (`RendObjRender`: `presentFrameNumber() % 13`; B0a's
  `tickFrameNumber` with `RC_REALTIME=0`), and the **vblank counter's per-picture half** (`GfxP2_SwapBuffers` adds the
  picture's frames, not 1 per logic tick: the **menu border shimmer**, `HudMenuBorder`, reads it; hud.cpp unchanged).
  With `RC_REALTIME=0` it is 1 on a logic pass and 0 between, so all three step exactly as before.
- **`vfxpace::ticks` per object and view** (the loop's `frametime`, 0 while paused), each view its own clock as the
  original's per-view draws: the **tint** (`ObjectRenderAll`: `ObjectInterpolateTint` n times, 4 a frame = 240 a
  second), the **light blips** (`ObjectRenderLights`: the brake / head counters down by n, never below 0: 20 frames =
  334 ms), the **pickup flicker** (`PickupRenderAll`) and the **fake-pickup flicker** (`WeaponRenderAll`: the original's
  step run per frame; a picture with none draws the state the last one left). The two flickers step at most once a
  picture: a 30 Hz blink sampled at 30 pictures a second shows the same half every time (found at ~30 fps: the pickup
  always or never drawn), so below 60 they blink at the picture rate, as the original did when it ran slow.
- **Tint and B0a.** The tint boxes still add to the target once per tick: between ticks the race loop still holds the
  target (obj+8..b) from before `TBoxProcess` and puts it back after the draw; with `RC_REALTIME` on it no longer puts
  the current tint (obj+4..7) back, since the draws now step it in real time. The race-state hash (`RC_TICK_LOG=2`)
  leaves the current tint out in real time (it is drawn state); the target stays in.
- **Blends between fixed steps** (Smooth motion and `RC_REALTIME` on; one step behind, by the same factor as the cars,
  `(game ms - step) / period`):
  - **wheel spin** (gametask.cpp `blendFields`: angPos, wheel +0x38, 0..65535 a turn): the wrapped difference taken to
    the turn nearest angVel x spinToAngle, so a wheel turning near half a turn a step (level 1: 22-27 turns a second)
    still goes forwards; the car block is put back after the draw as before.
  - **animated scenery in the race** (gametask.cpp `sceneryStep` / `sceneryBlend` / `sceneryRestore`): the state of
    each scenery object (tsoVarG, +0x10..+0x3c) before each physics step; at the draw the position is blended and the
    rotation rebuilt from the blended angle (angle-axis objects: `AngleAxisToMatrix` with angle +0x36; Euler:
    `Mat3nBuild` with +0x1c), else the matrix blended; an object due a matrix rebuild (flag 2) has the flag cleared for
    the draw. `RcInterpEndDraw` first puts the real position and matrix back and, for those, builds the matrix and
    clears the flag as the original's draw would (`TSO_UpdateMatrix`), so the step, the collision (OCol type 4) and
    the shadow / wheel re-runs see the original's state. A step of over 400 units is drawn as it stands.
  - **the rocket and the bouncy bomb** (weapon.cpp `WeaponProcess` records the effect's svHookPos before and after each
    25 ms run, `vfxpace::projectileRan`; main.cpp puts each at its blended position around each `VfxRender`,
    `projectilesDraw` / `projectilesRestore`). Their effects' renderers (visfx6, visfx9) are untouched; the handlers
    and hit tests see the run's positions.
- Test aids: `RC_VFX_TRACE` takes a comma list: `tint`, `blip`, `flicker`, `fake`, `wheelspin`, `scenery`,
  `projectile` (every mode); `[tick]` ends with the level's animated-texture count. Scratchpad `b3tools/b3.py`,
  `fade.py`, `wheel.py`; runs `b8/b3-*` (`b3-set1.sh`, `b3-batch1.sh`, `b3-batch2.sh`).

**Open points settled by reading:**
- **5:** the target tint (obj+8..b) is written by `TBoxTintCallback`, `ObjectResetAllTint`, `ObjectInitObject` (and
  B0a's hold); read by `ObjectInterpolateTint`, the test hash and log. The current tint (obj+4..7) is written by
  `ObjectInterpolateTint` and `ObjectInitObject` and read only by `ObjectRender` (into the model's tint, +0x64, for
  `RendObjRender`): drawn state, no simulation reader. `bodgeHeadLightOn` (obj+0x223) has no writer but the countdown
  (never set: dead); `bodgeRearLightOn` (+0x222) is set to 20 only by `ObjectSfxDoAll` (computer cars on a type-2
  surface, on the logic tick); both and `lightsOn` are read only by `ObjectRenderLights` (and the throttle log).
- **3:** the vertex-animation code (`VertAnim*`, `_sVertAnimInstance`) is referenced only by tso.cpp, skinanim.cpp,
  level.cpp and main.cpp, not by the collision, OCol, ACol or physics code: vertex animation does not feed collision
  (in the native code; open point 8's caveat stands). B3 does not touch it; the scenery blend moves only position and
  matrix, during the draw.
- **4:** not touched by B3 (B1's `[tbox-cam]` probe stands).

**Checks** (scratchpad `b8/b3-*`, windowed, `PS2X_VRR=0 PS2X_VSYNC=off`, every `[settings]` line names its own folder;
autopilot boot races, `RC_PRAND_SEED=1`; level 5 (17 animated textures, pickups, rockets, bombs, 3 moving scenery
objects) unless noted, level 1 for the wheels (14 textures, 18 moving scenery objects); ~30 fps by
`RC_TEST_PASS_SLEEP_MS=30`, ~6.5 by 150, ~3.3 by 300):

| Item (original at 60) | old 60 | 60 | 144 | 240 | ~30 | EU 60 | EU 240 | EU old 60 |
|---|---|---|---|---|---|---|---|---|
| texture frames/s (19.98) | 19.99 | 19.98 | 19.98 | 20.04 | 20.02 | 20.00 | 19.97 | 16.70 |
| shimmer clock, vblank counter /s (59.94) | 60.0 | 59.9 | 59.9 | 60.1 | 60.0 | 60.0 | 59.9 | 50.1 |
| tint: ms per 4-unit step (16.68) | 16.67 | 16.98 | 16.67 | 16.30 | 17.65 | 16.67 | 15.91 | 20.10 |
| brake blip, first to last lit frame (19 frames: 317) | 317 | 317 | 340 | 325 | - | 317 | 325 | 383 |
| pickup flicker toggles/s (59.94) | 60.0 | 60.0 | 60.0 | 60.0 | 27.9* | 60.0 | 60.0 | 49.7 |
| fake-pickup flicker toggles/s | 60.0 | - | 59.8 | 59.5 | - | - | - | - |
| rocket travel units/s | 3123 | (bombs) | 3171 | 3153 | 2863 | 3198 | 3190 | 3155 |
| scenery travel units/s | 1465 | 1463 | 1462 | 1461 | 1415 | 1473 | 1473 | 1475 |

  Runs: `b3-u60-rt0`, `b3-u60`, `b3-u144`, `b3-u240`, `b3-u30`, `b3-e60`, `b3-e240`, `b3-e60-rt0`. Medians of the
  `[tick]` seconds and per track. *Flicker at ~30 fps after the once-a-picture rule (`b3-u30b`; before it, `b3-u30`,
  2.0: frozen on one half); at 240 after it 60.0 (`b3-u240b`). Europe equals USA (D2); Europe's old 60 is its 50 Hz tick. The blip at 144 / 240 is
  within a frame of its own rate (the countdown's frame lands on a 59.94 Hz edge). The ~30 fps run's rockets and
  scenery slow with its game time (load hitches; the race's game time slows below ~30, B0b).
- **Wheels** (level 1; per frame the drawn turn against game time over the step's angVel x spinToAngle: |ratio - 1|
  median / 90th percentile; frames turning backwards): old 60 0.176 / 1.000 (frames repeat or jump), 60 0.002 /
  0.014, 144 0.000 / 0.009, 240 0.000 / 0.007, ~30 0.006 / 0.033, ~6.3 0.003 / 0.017, Europe 240 0.000 / 0.008;
  none backwards in any run (`b3-w60-rt0`, `b3-w60`, `b3-w144`, `b3-w240`, `b3-w30`, `b3-wlow`, `b3-we240`).
- **Smoothness** (the drawn speed's jump from one frame to the next over the track's mean speed, 90th percentile per
  track, median over tracks; against game time):

| | old 60 | 60 | 144 | 240 | EU 60 | EU 240 | EU old 60 | level 1 EU 240 |
|---|---|---|---|---|---|---|---|---|
| rocket / bomb | 1.59 | 0.18 | 0.05 | 0.09 | 0.03 | 0.09 | 1.55 | 0.05 |
| scenery | 1.32 | 0.12 | 0.10 | 0.09 | 0.12 | 0.08 | 1.30 | 0.02 (18 tracks) |

- **Finding (for the user): the game clock jitters against the frame clock at 240.** Against the frames' own clock
  (frametime) the same tracks give 0.6-0.8 at 240 (0.12-0.15 at 144, 0.15-0.27 at 60). The blends follow the pass's
  game time (`TimerGet`, whole ms, read when the pass starts), and at 240 that moves 4.2 ms a frame with a spread of
  1.2 ms (5-95%: -3.1 to +1.8 ms; 0.34 at 144, 0.5 at 60; `b3-u240`). The cars' blend uses the same factor, so they
  have the same unevenness today; B3's items match the cars. Drawing the blends at a frame-clock time (frametime, kept
  in step with game time) would remove it for cars, scenery and projectiles together: not done here (it changes the
  cars' blend, gametask.cpp's shared factor).
- **Low rates** (`b3-ulow` 6.5 fps, `b3-ulow300` 3.3 fps): the presentation clock gives at most 6 frames a picture,
  so textures and shimmers run at 13.0 / 6.6 texture frames a second (the clamp, as every real-time item); the tint
  finished its fades (20 ms of fade per 4 units: the race's game time slows there too); wheels, scenery and projectiles
  follow game time (wheels 0.003 off at 6.3 fps). Nothing raced or stalled.
- **Split screen** (level 4, 4 cars, 240: `b3-split240`, old `b3-split240-rt0`, Europe `b3-esplit240`): the tint steps
  per view as the original's draws (482 units/s against old 493; 8.33 ms per 4-unit step, two views), the pickup
  flicker toggles once per view's frame (108 / 113 a second for the bit both views share), textures 19.93 frames/s.
- **Simulation untouched** (`b3-a60`, `b3-a240`, level 5, `RC_TICK_LOG=2 RC_RAND_AUDIT=1 RC_HASH_PARTS=1`): the seed-free
  tick hashes agree for 535 ticks (the race start) between 60 and 240, as B1 / B2 / B4. (Not comparable with earlier
  batches' hashes: in real time the hash leaves out the current tint, now drawn state.) The simulation streams are drawn
  only by B0b's S callers (`AINodeChooseNodeRoute`, `AINodeCreateLinkInfo` 168, `MainSetCars` 27, `PickupAllSpawn` 22,
  `AIWeaponDecideToFire`, `PickupGiveWeapon`, `WeaponHitCar`, `pickupRounds`).
- **Looks right** (shots in each run's `shots/`, one every 5 s): level 5 at 60 / 240 in both versions (`b3-s60`,
  `b3-s240`, `b3-se60`, `b3-se240`: animated water, wakes, boats, pickups, rockets), split screen at 240 both ways and
  in Europe (brake lights, tints, weapon trails): nothing missing, frozen or doubled.

**Left, with reasons:**
- The water balloon and the other weapons moved in `WeaponProcess` (shockwave, lightning, skull, dump tug's rock,
  fake pickup's fall): the batch named the rocket and the bomb; the same `projectileRan` call takes any of them whose
  drawn position is its effect's svHookPos (the fake pickup and rock draw from rendObj instead).
- The front end's scenery is blended by `rc::frontinterp` already (unchanged); the race's camera is B1's.
- The game clock's jitter against the frame clock (above): a decision, since the fix changes the cars' blend too.

## Pacing B4: HUD, menus and fades in real time (2026-12-11)

REALTIME_PACING_DESIGN.md batch B4, decisions D2, D6, D9. **Done** (the k1 replay kept: a decision, below). Behind
`RC_REALTIME` (`=0`: as before, k1 replay included). New: `decomp/rc_ui_pace.h/.cpp` (`rc::uipace`). Changed:
decomp/src/amenu.cpp, amenu_process.cpp, amenu_prog.cpp, front.cpp, front_menu.cpp, credits.cpp, hud.cpp, main.cpp,
main2.cpp, visfx12.cpp (the podium only), decomp/rc_sound_pace.h (an item).

**Plan.** Menu flow and input stay on the logic tick (S). The per-tick counters of the menus, the banner, the podium,
the credits and the front-end path camera step the original's 59.94 Hz ticks that the logic pass stands for
(`rc::uipace`, like B5's `soundpace::take`: 1 per tick at 60 fps and above, so nothing changes there; n below 60).
The race HUD's slide is drawn at the frame's game time; the weapon icon fade steps on a `vfxpace` clock.

**k1 replay: kept (needs a decision).** The menus cannot draw from real-time state as the code stands: the menu code
draws and steps in one call (`AMenuProcessAll` = `AMenuDisplayAll` + the input handler; `DisplayRCRevengeBanner`,
`DisplayVehicleStats`, `ShowMessage`, `ProcessRewardMessage`, `BuildProgress` / `BuildTimeTrials` / `PS2ScrollMenu`,
`PauseMenuProcess`'s results steps likewise). Drawing the 2D on the passes between ticks would mean running all of
those per drawn frame with input masked, after auditing every per-call counter in amenu*, front*, main2 (anything
missed would run at the frame rate), or splitting draw from logic in each. With the counters now on 59.94 Hz ticks the
2D moves exactly as the original's at any frame rate; what per-frame 2D would add is smoothness above 60 for the page
scroll (up to 25 px a tick), the banner (3 / 5 px) and the smooth scroll (2 px). The race HUD is not replayed (it is
drawn every pass) and moves per frame now (the slide). So the front end's and the pause menu's k1 replay stay.

**Smooth motion and the menus.** Unchanged meaning: on, with the frame rate above 60, the front end draws at the frame
rate, its 3D (path camera, turntable, scenery, podium cars) blended between the 59.94 Hz ticks and its 2D sent again
from the tick (k1); off, it draws one picture per tick (59.94 Hz, both versions since B0b). B4 adds the same pace in
both: at 60 fps and above n = 1 a tick, so nothing changes in either; below 60 (a slow machine, or `RC_TEST_PASS_SLEEP_MS`)
each pass is a tick in both modes and its counters, path camera, scenery, podium and sound step the n ticks it stands
for, where before they all slowed with the frame rate. So the setting still means "extra, blended pictures between
ticks" and never changes speeds.

**Checks** (scratchpad `b8/b4-*`, windowed, `PS2X_VRR=0 PS2X_VSYNC=off`, every `[settings]` line naming its own
folder). Menu walk `b4-menu.plan` (Europe: `b4-menu-eu.plan`, the language page first; ~10 fps: `b4-menu-low.plan`,
300 ms presses): Game Options > Audio Setup, music volume held right 2 s and left 2 s; back to the main menu (banner in
and out); Race! (path camera to the car select) and back; Game Progress, held down 3 s and up 3 s (page scroll);
Options > Credits for 15 s. Numbers from `[ui-pace]` (`b4tools/ui.py`), ms:

| Item (old 60) | old 60 | 60 | 144 | 240 | ~30 | ~9 | EU 60 / 240 | old ~30 | old ~9 | EU old 60 |
|---|---|---|---|---|---|---|---|---|---|---|
| banner in, 35 steps (567) | 565-571 | 554-568 | 548-571 | 540-566 | 566-588 | 516-637 | 599-606* | 1221-1534 | 3526 | 717-736* |
| banner out, 34 steps (550) | 549-550 | 549-550 | 547-554 | 550 | 533-535 | 515-517 | 582-585* | 1434-1566 | 3404 | 699-700* |
| path camera, main menu to car select | 1083 | 1068-1069 | 1061 | 1051 | 1069 | 1166 | 1067 / 1082 | 2334 | 6636 | 1286 |
| slider held (units/s; 64 a tick) | 3872-3873 | 3872-3876 | 3869-3872 | 3874 | 3907-3910 | 3926-3931 | 3866-3875 | 1456-1626 | 656-657 | 3233-3234 |
| page scroll down / up (px/s) | 656 / 1355 | 655-656 / 1370-1372 | 658 / 1368 | 659 / 1365 | 669 / 1381 | 691 / 1374 | 643 / 1364-1366* | 473 / 493 | stuck | 643 / 1138 |
| credits line / firework | 533.7 / 266.9 | 533.6 / 267.0 | 533.8 / 266.9 | 533.8 / 266.8 | 533.8 / 266.8 | 533.8 / 266.9 | 533.6-533.9 / 266.9 | 533.7 | 533.7 | 639.9 / 320.0 |

  Runs: old 60 `b4-m60-rt0`; 60 `b4-m60`, `b4-m60b`; 144 `b4-m144`; 240 `b4-m240`, `b4-m240b` (credits); ~30 `b4-m30`
  (`RC_TEST_PASS_SLEEP_MS=30`), ~9 `b4-mlow100` (100); Europe `b4-e60`, `b4-e240`, `b4-e60-rt0`; old `b4-m30-rt0`,
  `b4-mlow100-rt0`. *Europe's banner ends 6 lines lower (layout) and its pages are shorter: the same 3 px a tick. At
  ~9 fps a pass stands for 6 ticks at most (the 100 ms clamp), so a pass of a bit over 100 ms loses the rest (the path
  camera 9% slower); old: 3-6 times slower, the page scroll did not move in 3 s. The credits' own loop runs at the
  vblank rate whatever the sleep, so the old credits keep their pace at ~30; the first 240 run had the field rate at
  twice the counter's (fixed; `b4-m240b`, `b4-m60c` after it).
- **Menus behave the same** (`RC_FE_TRACE`, `b4tools/fe.py`: the sequence of distinct menu / selection / status / active
  states): `b4-m60c-rt0`, `b4-m60c`, `b4-m240b`, `b4-m144`, `b4-m30`, `b4-m30-rt0`, `b4-mlow100`, `b4-mlow100-rt0`: the same 25 states; Europe `b4-e60`,
  `b4-e240`, `b4-e60-rt0`: the same 26. The slider repeats once a tick at 60 and above (120-121 calls in 2 s at 60,
  144, 240 and Europe), and a slow pass steps the ticks it stands for (50-53 calls at ~30 giving the same units).

- **Race, results, podium** (`b4-race.sh`: a Bronze Cup from the front end, X every 4 s, the autopilot driving, ended
  after its first race by `RC_TEST_PODIUM=1`; a pause ~80 s in; the podium left alone to its hand-over):

| Item (expected) | old 60 | 60 | 240 | ~30 | EU 240 |
|---|---|---|---|---|---|
| podium: options menu / hand-over (597 / 3840 ticks: 9960 / 64065) | 9933 / 64031 | 9918 / 63966 | 9924 / 64028 | 9931 / 64038 | 9928 / 64031 |
| path camera: main menu to car select, podium to menus | 1084, 6411 | 1066, 6394 | 1066, 6398 | 1089, 6419 | 1066, 6400 |
| HUD slide: 448 to 0 (task, game ms) | 1800 | 1800 | 1800 | 1800 | 1800 |
| HUD slide drawn: largest step a frame (px) | 56 (25 Hz) | 28 | 14 | 73** | 14 |
| weapon icon fade 0xfd to 0x7f (63 ticks: 1051) | 1049-1067 | 1049-1050 | 1038-1046 | 1032-1052 | 1039-1049 |

  Runs `b4-r60-rt0`, `b4-r60`, `b4-r240`, `b4-r30`, `b4-e240`. The HUD task's slide is on game time (40 ms) in every
  mode; the drawn slide follows it to the frame (it reaches 0 one task phase, up to 40 ms, before the task does: drawn
  at the frame's time towards the next run, as B2's effects). **At ~30 the race start has load hitches (frames over
  33 ms), so the largest drawn step is a long frame's share of the same curve. The weapon fade at 240 is up to 13 ms
  short of 63 ticks (the frame clock's phase at the start; within a 60 Hz frame).

- **Simulation untouched** (`b4-sim.sh`: level 5 autopilot boot race, `RC_RAND_AUDIT=1 RC_HASH_PARTS=1`, seed 15750):
  the seed-free tick hashes agree for 534 ticks (the race start) between `b4-a60` and `b4-a240` and against B2's
  `b2-a240`, for 2343 against B2's `b2-a60` (B2's own 60 / 240 pair: 535), and to the ~30 fps run's start (273,
  `b4-a30`). The simulation streams are drawn only by B0b's S callers at 60 and 240 (route choice, `AINodeCreateLinkInfo`
  168, `MainSetCars` 27, `PickupAllSpawn` 22, `AIWeaponDecideToFire`, `PickupGiveWeapon`, `WeaponHitCar`, `pickupRounds`).
- **Low rates:** menus at ~9 fps (`b4-mlow100`, 300 ms presses) reach the same 25 states and keep the pace (table);
  race at ~6.6 fps (`b4-alow`, 150 ms sleeps): the race's game time slows there (B0b), the HUD slide follows it, its
  largest drawn step 50 px against the task's 56 (no jump); the podium and credits were not run below 30.
- **Looks right** (shots in each run's `shots/`): main menu, Audio options with the slider, Game Progress, credits,
  Quit Game page (Up from the top item lands on it; Down to Yes; Triangle back: `b4-tq60`, `b4-tq240`, `b4-tq60-rt0`,
  the same 12 states), the Track Editor's entry prompt and editor at 240; the race HUD (`hud1`, `hud2`, `r0xx`), the
  pause menu, the podium with its place and fireworks (`pod3`, `pod13`, `pod40`) at 60, 240, ~30 and Europe 240, and
  the camera's flight to the menus after the hand-over (`after`). Not caught by a shot: the results pages (X every 4 s
  passes them between the 20 s shots); their logic has no per-tick counter (steps on key hits; S).

**Left, with reasons:**
- The k1 replay (front end, pause menu, results): a decision (above).
- Converted but not exercised by the walks (no menu on the way uses them): the smooth scroll (menus with flag 0x2000),
  NewScroll's list scroll, the name grid's repeat lockout, the stats holdoff (car select; drawn by it), the re-pause
  lockout (one pause only), the Track Editor's menus and camera (n = 1 at 60 fps and above: the editor never runs
  fast). Each is the same n-tick step as the measured ones.
- Not B4's: the carousel hop (once per front-end tick, 1/11; slow below 60 only), animated textures (`GfxTex_Update`,
  B3), the front end's effects (B2). The HUD blink and press-to-continue count are already game time (40 ms task).
- The Track Editor's Complete Track loop (`tedit_autocomp.cpp`) draws its own frames inside one editor pass: its menu
  counters use that pass's n (1 at 60 fps and above).

**Progress (a restart picks up here):**
- [x] `rc::uipace` (decomp/rc_ui_pace.h/.cpp): `Pass` per logic pass of the front end, the pause menu (main.cpp,
  around `PauseMenuProcess`), the Track Editor (main.cpp) and the credits' loop; `ticks()` read by the counters.
- [x] HUD (hud.cpp): slide drawn at the frame's game time (`SlideAtFrame`); weapon icon fade on `vfxpace::ticks`.
  Blink `u8Flash`: already game time (40 ms task), drawn per pass: no change.
- [x] menus: smoothScroll, specialStatsHoldoff (amenu_process.cpp `AMenuProcess`), NewScroll's list scroll, the name
  grid's `areaMenuPauseG`, `PS2ScrollMenu` (amenu_prog.cpp, the whole speed/position step n times), slider hold
  (amenu.cpp `AMenuChangeMVAR`: 4 x n units), re-pause lockout `kPauseDelay` (main2.cpp).
- [x] banner (front_menu.cpp, n steps); front-end path camera and `AnimUpdateAnims` n times a logic pass (front.cpp;
  `CameraProcess` ignores its time argument, so n calls are n of the original's ticks; the path callbacks fire inside
  them, on the tick).
- [x] podium (visfx12.cpp): `Vfx2PodiumPlay` runs the original's body (`podiumTick`) n times; `holdPodiumCar`'s hop
  rolls on `vfxpace::ticks`. Credits (credits.cpp): fields from real time at 2 x 59.94 a second (to verify against
  the counter), fireworks' handlers n times, the end wait in fields.
- [x] front.cpp sound block (`soundpace::Item::FrontService`, as the race's) and exit fade (`Item::ExitFade`).
- [x] Track Editor (main.cpp): its pass is a `uipace::Pass` (its menus) and runs `CameraProcess` n times (mode 12's
  per-pass damping; camera.cpp untouched).
- [x] test aids: `RC_UI_PACE_LOG=1` (`[ui-pace]` lines), `RC_TEST_PODIUM=1` (main2.cpp `MainRaceOver`: a single race
  ends on the podium, as a cup does). Analysis: scratchpad `b4tools/ui.py <session.log>`, `b4tools/fe.py <fe.trace>...`.
- [x] builds (USA, Europe). Checks: scratchpad `b8/b4-*` (scripts `b4-mset.sh`, `b4-mset2.sh`, `b4-race.sh`).
- [x] menu walk at 60 / 240 against old 60 (`b4-m60-rt0`, `b4-m60`, `b4-m240`): equal (below). Found: the credits'
  counter steps once a pass (534 ms a line), not twice: fixed to 1 field a tick; the music slider steps 64 a tick (its
  var has no 0x300 flag; the item has): the slider scaling now goes by the item's flag.
- [x] menu walk 144, ~30, ~9, Europe; race + podium runs; simulation check; shots (all below).
- [x] k1 replay: kept (a decision, below).

## Pacing B5: sound fades, pitch and controller timers in real time (2026-12-11)

REALTIME_PACING_DESIGN.md batch B5. **Done.** Behind `RC_REALTIME` (default on; `=0` the behaviour before B5;
`RC_SOUND_PACE=0`, a test aid, turns B5 alone off). New: `decomp/rc_sound_pace.h/.cpp` (`rc::soundpace`). Changed:
decomp/src/main.cpp (race sound block, `fadeMusicOut`, the Track Editor's `SfxDoSfx`), revsfx.cpp (ambient start
fade; log), object2.cpp (engine slide), input.cpp (rumble), sfx.cpp and rcmusic.cpp (logs only), decomp/rc_padfx.cpp.

**How.** The original services its sound once per video field (59.94 Hz): every per-tick counter in 2.6 is "N
services". Since the frame-rate work they ran once per logic tick, which is 59.94 Hz at 60 fps and above but once per
drawn frame below that (at 30 fps every fade and rumble took twice as long). `soundpace::take(item)` gives the
59.94 Hz ticks a call stands for, from the host clock since that item's last call: rounded, at least 1, the remainder
carried (-0.5..1.5 ticks), at most 30, and a gap over 0.5 s (a load) restarts it. The call sites run the tick's work
that many times, or a step inside a function that many times (`Steps`, `EngineSteps`). So:
- **at 60 fps and above nothing changes**: one service per logic tick, one `sceSdProcBatch` per service, one music
  volume RPC per fade step, one motor update per tick, exactly as `RC_REALTIME=0` (n > 1 only after a hitch: 1-3 times
  a race at 60/144/240); never more than one update per tick at 240;
- below 60 fps a frame runs the ticks it stands for, so every count keeps its length in ms (quantised to the frame);
  the sound thread still gets at most one batch per tick of real time.
- **Clocks.** Host real time for the sound and the rumble (they play in real time; the pause fades run while the race
  timer is stopped). The race's game time (`takeGame`, mainVarG.time) for what follows the car: the engine slide in
  the air and padfx's crash and surface tests, so below ~30 fps (game time slows, B0b) they follow the slowed race.

| Item (original, per service tick) | Now |
|---|---|
| `SfxDoSfx` key-on delay 1 (Dolby rear voice 2) | 1 / 2 services: <= 16.7 / 33 ms; below 60 fps both in the same frame (the frame is the finest step) |
| `SfxDoSfx` no-click stop fade, 5 (vol -= vol/n) | 5 services = 83 ms (4 steps after the stop: 67 ms) |
| ambient start fade / ready-go fade, 10 (`RevSfxReadyGoFade(+-10)`) | 10 steps = 167 ms (9 logged: 150 ms) |
| pause fade, fadeCt 10 (out and in) | 10 services = 167 ms |
| music fades, volstore per service over 15 / 25 / 10; front-end wait 26 | 250 / 417 / 167 ms; 433 ms; the chain still follows the fade's last step in the same service |
| engine pitch in the air +0xc / -5 (+1 every 3rd near max) | per game-time tick: 719 / 300 a second |
| rumble: large count <= 32, small through vState, -1 each | per tick of real time: 59.94 steps a second, <= 533 ms |
| padfx crash: speed drop > 1800 per frame | per game-time tick (drop / n): 108,000 a second |
| padfx surface debounce 3 frames; settle filter 0.08; survey 600 frames | 3 game-time ticks (50 ms); 1 - 0.92^n; counts weighted by n |
| `fadeMusicOut` (after a race / Track Editor): per video field (50 Hz in Europe) | per tick of real time (the same length in Europe) |

Not changed (already in ms or once per event): `speaker::frame` (kStopMs 80), padfx flashes, menu haptics, ambient
intervals, the scrape sound's choice. Left in other batches' files (not edited): the front end's sound block
(`front.cpp` ~355-368: ambient, `SfxDoSfx`, music and the 26-tick wait, once per front-end tick, so slow below 60
fps) and its exit fade loop (`front.cpp` ~638-645, per video field: 50 Hz in Europe after `leave()`): B4 can wrap them
in `soundpace::take()` loops as main.cpp does. The fade lengths at the call sites (`main2.cpp`, `front_menu.cpp:46`,
`front.cpp:936`, `hud.cpp:255`, `visfx8.cpp:716`) are tick counts that the service now runs in time: no edit needed.

**Test aid** `RC_SOUND_PACE_LOG=1`: `[snd-pace] <host ms> <event> a b c` for `play`, `keyon`, `stop-fade`,
`ambient-fade`, `pause-fade`, `music-out` / `music-in` / `music-chain` / `music-wait`, `engine-air` (player 0),
`rumble` (pad, counts), `take` / `take-game` (when n > 1). Analysis: scratchpad `b5tools/sp.py`, `b5tools/motors.py`
(`PS2X_RUMBLE_LOG=1` motor outputs).

**Checks** (scratchpad `b8/b5-*`, `b5-set1.sh`..`b5-set3.sh`; level 1 autopilot races with a pause / resume /
pause / Continue plan, `PS2X_VRR=0 PS2X_VSYNC=off`, every `[settings]` line naming its own folder):
- **Same pace** (median, ms; old = `RC_REALTIME=0` at 60):

| Item (expected) | old 60 | 30 | 60 | 144 | 240 | old 30 | EU 60 / 240 | EU old 60 |
|---|---|---|---|---|---|---|---|---|
| ambient fade down / up, 9 steps (150) | 150 / 154 | 137 / 134 | 150 / 149 | 154 / 153 | 150 / 150 | 299 / 298 | 150 / 151 | 182 / 166 |
| pause fade out / in (167) | 166 / 167 | 166 / 167 | 166 / 167 | 167 / 165 | 165 / 164 | 333 / 340 | 167 / 167 | 201 / 199 |
| music out 15 / in 14 / Continue in 24 (233 / 233 / 400) | 233 / 234 / 399 | 232 / 233 / 410 | 233 / 232 / 400 | 236 / 236 / 403 | 230 / 232 / 397 | 464 / 477 / 827 | 233 / 233 / 401 | 283 / 282 / 462 |
| stop fade 4 steps (67) | 67.0 | 67.2 | 66.5 | 63.5 | 67.1 | 133 | 66.8 / 66.7 | 82.8 |
| rumble large steps a second (59.9) | 59.6 | 59.6 | 59.9 | 68* | 59.9 | 30.3 | 59.9 / 59.7 | 58.9 |
| engine rise a second (719) | 718 | 714 | 726 | 795* | 717 | 363 | 722 / 718 | 704 |

  Runs `b5-u60-rt0a`, `b5-u30`, `b5-u60a`, `b5-u144`, `b5-u240a`, `b5-u30-rt0`, `b5-e60`, `b5-e240`, `b5-e60-rt0`
  (the Europe old run ticks at 50 Hz, as before B0b). *At 144 the log's stamps fall on 144 Hz vblanks (13.9 / 20.8 ms
  apart), which skews a per-interval median; 144 takes the same path as 60 and 240 (n = 1 per tick). Key-on: a play
  keys on at the next service (median 0.1 ms after the play in the same tick; plays from tasks between ticks wait for
  the next tick, up to 15 ms at 144/240, as before). The music chain: no chained fade happened in these races; the
  chain call sits after the fade's last step in the same service, unchanged.
- **Sound at 60** (`tools/audio_compare.py`, 3 floor pairs each): B5 on against B5 off (`b5-p60-off-a` vs `b5-p60-a`,
  floors `p60-off` a/b, b/c, a/c): **inside the floor** (RMS median 0.31 dB). 240 against 60 (`b5-p60-b` vs
  `b5-p240-a`, floors `p60` a/b, b/c, `p240` a/b): **inside the floor**. `RC_REALTIME=1` against `=0` at 60
  (`b5-u60-rt0a` vs `b5-p60-c`, floors rt0 a/b, b/c, a/c): **outside** (RMS 90th percentile 3.74 against 2.93 + 0.5;
  bands median 4.54 against 3.85): not B5's doing: with real time off the race itself differs from tick 12 on level 1
  (the seed-free hash, below), so the two are different races; B5 alone changes nothing measurable.
- **Low rates** (`b5-low150b` 6.5 fps, `b5-low300b` 3.3 fps, `b5-low150b-rt0`): every fade finishes in 1-2 frames
  (pause 156 ms, music out 156, Continue in 310, stop fade in the frame; old at 6.5 fps: 1.53 s, 2.14 s, 3.68 s, 614
  ms); rumble counts run down to 0 and stop (`b5-low150b`'s last rumble line count 1, nothing after); nothing stuck.
- **Controller** (`PS2X_RUMBLE_LOG`, `RC_PADFX_LOG`): motor outputs at 60 and 240 on and off: large bursts 11-13 a
  race, medians 351-565 ms either way (the autopilot re-raises them; the count rate above is the clean measure);
  padfx surface changes 25-37 and crash knocks 3-12 a run at every rate (run-to-run spread); old at 30 fps 9 knocks
  against 3 (the per-frame drop over two ticks).
- **Simulation untouched:** random audit (`b5-u60a`, `b5-u240a`, `b5-u30`): only B0b's S callers draw the simulation
  streams. Seed-free tick hashes (`RC_HASH_PARTS`, seed 15750): B5 on against off at 60 agree for 541-882 ticks (the
  race start), as off against off (542) and 60 against 240 (542-560). `RC_REALTIME=0` against `=1` parts at tick 12 on
  level 1 in every pair, with B5 on or off: earlier batches' (B1 camera trigger boxes or B2; the hash holds tints), not
  investigated here.

**Orchestrator's reading of the level-1 parting (2026-12-11).** `RC_REALTIME=0` is not the same race as `=1` by
design: with it off, effects, ambient sounds and the camera shake draw from the simulation's `rand()` again (B0b), so
the AI's draws, and everything after them, differ as soon as a presentation caller draws before an AI caller. Level 5
happens to have none before the start; level 1 does (rain, ambient). So the rt0-vs-rt1 sound pair outside the floor is
two different races, not a B5 or B1/B2 bug. Same-mode pairs (B5 on vs off, 60 vs 240) are the valid sound checks, and
both are inside the floor.

## Pacing B2: effects and particles in real time (2026-12-11)

REALTIME_PACING_DESIGN.md batch B2, decision D7. **Done** (part 1 d70220d, part 2 below). Behind `RC_REALTIME` (default on; `=0` the behaviour
before B2). New: `decomp/rc_vfx_pace.h/.cpp` (`rc::vfxpace`, included by `visfx.h`).
- **`vfxpace::ticks(key, slot)`**: a 59.94 Hz sub-clock per item (an effect's address and a slot), stepped by
  `rc::frametime::dt()` once per drawn frame: the whole ticks of the original this frame stands for (0..6 at the 100 ms
  clamp); a second call in the same frame (split screen's second view, same key) gives 0. `between()` is the part of
  the next tick already gone (0..1), to draw a step part done. `RC_REALTIME=0`: `ticks()` = 1 on a logic pass else 0,
  `between()` = 0, which is exactly the gating before B2.
- **`vfxpace::handlerPhase()` / `tsfxPhase()`**: the frame's game time into the 25 ms period after `VfxUpdate` /
  `Vfx2UpdateTSFX` last ran (0..1; 0 with `RC_REALTIME=0`), for renderers to draw what the handlers move per run where
  it is at the frame's time.
- **`RC_TICK_LOG=1`** adds a `[vfx-pace]` line per second: rocket-smoke spin units, bomb spin steps, glow steps,
  route-finder steps, heat-ray flash steps, rocket-car puffs, glint ages and starts, rain steps and starts, per second.

**What was converted:**
- Tick-gated renderers to rates (section 2.5 C): RocketSmoke spin (visfx6), Bomb spin (visfx9), LightGlow (visfx8),
  RouteFinder (visfx5), rocket-car puffs (visfx5), HeatRayDamage flash (visfx4), Vfx3Glint (visfx7), Vfx3Rain
  (visfx12): **converted.** Rain and glint step per view, as the original (each view's call steps its own clock, so
  split screen ages them twice per tick, as the PS2 did); the spins, glow, route finder, flash and puffs once per
  frame (the second view draws them as the first left them; the original stepped them per draw, so twice per tick in
  split screen). Rain: a frame of n ticks falls n steps (never past life 0), starts up to 2n drops, takes the
  camera's motion over the n ticks / n and squares the turn 5 - log2(n) times (the look-ahead stays 32 ticks). `holdPodiumCar`'s hop: left to B4 (the whole `Vfx2PodiumPlay` runs
  on the logic tick, `visfx.cpp` `VfxRender`; the podium timeline is B4's, D6).
- Handlers (25 ms): the handlers themselves are unchanged (their runs keep every life, spawn, random choice and the M
  handlers' simulation parts on the 25 ms task, so lifetimes, spawn counts and travel per second are the original's
  by construction); their renderers draw what the run moves where it is at the frame's time (`vfx::phase()` for
  VfxUpdate's list, `vfx::tsfxPhase()` for the scenery list; `vfx::ahead*`, visfx.h; the user chose this for D7,
  2026-12-11). With `RC_REALTIME=0` the phase is 0 and every helper gives the stored value, so the draws are exact.
  Per renderer: the stored value plus its change in one run x phase (position by the stored velocity at the
  renderer's scale, `>>4` = vel/16 and so on; spins by their speed; sizes by velSize; life-driven fades and colours by
  their step per life). The stored velocity is the next run's change wherever gravity or decay comes after the move;
  where it comes first the exact next step is used (Kaboom/Firework `v - (v>>5)`, OilDump `vy + gravity`).
  Converted (part 1): WheelDust, HeatRayDamage, CarSmoke, Sparks, Explosion, RocketSmoke's puffs. Part 2:
  - visfx.cpp BlastMoonrover (beam ends); visfx3.cpp Steaming, Feathers, Bees, Flies, Gulls, TumbleWeed (height to the
    exact next step), SkullFart (on VfxUpdate's list: `phase()`), OilCovered, Spray (far end).
  - visfx4.cpp CarFire, ArmCannon, BargeOil, Kaboom, Firework, CarRocket, OilDump (phase 0 on its last run), SpeedUp /
    BoostSpeedUp, CarRespawn, CarChangeOver, SargeLights, CarSkidMark (fade, only when the next run ages the marks),
    Quake (centre and wave quad corners).
  - visfx5.cpp MonkeySmoke, BigVolcano, Fountain, MobyDick, PipeSteam, SciFiBubbles, SciFiSteam, Smoking, Gargoyle,
    ScifiRocket(Old), CartoonTrainSmoke, LavaSpit, Cannon, JungleFire, CarRight, SkullWave, UFOBurner (swing), TTclock,
    rocket-car puffs.
  - visfx6.cpp CarHeatRayAerial, Quake2, WaterSploosh, OilSlick (fade), SpinPickup, WaterBallFlying, ReadySteadyGo;
    visfx7.cpp Butterflies (VfxUpdate's list; y and flap by their average step, the rest exact), PirateLava,
    CarSplash.
  - visfx9.cpp CarWaterBall, TakeTerror (sparks), DamageLightning (fade), BoatWake (quad corners, age fade);
    visfx11.cpp GiveTerror (sparks, glow), CarHeatRayBlast (scroll, pulse), CarWaterCovered, Invincible (scroll,
    waves), FinishPosition.
  Nothing to draw ahead (left as they are): Milk and Bats (empty), BlastLightning, AerialLightning and the bolts
  (random per draw, ends on the cars), Aerial (rebuilt from the car each run), LightCandle, LightFlare, ShadowFoam,
  RouteFinder (recomputed per draw; its counter is on a clock). Small approximations: a drop that lands or a feather
  that resets this run is drawn up to one step past it; the scenery handlers' random nudges (bubbles, bees) are not
  predicted. Weapon projectiles (rocket, bomb) are B3's projectile blend. Open point 1 (Quake obj+0x1dc..0x1e4,
  OilDump obj+0x1d0/0x1d4): not needed by this design (the handlers keep writing them on the step), not settled.
- Test aid `RC_VFX_TRACE=<name>` (`wheeldust`, `carsmoke`, `rocketspin`, `bombspin`, `glow`, `weapon` (every weapon
  effect's drawn life per frame, `VfxCallRenderers`; `b2tools/weapon.py`); `all`): a
  `[vfx-trace]` line per draw. Analysis: scratchpad `b2tools/ptrace.py <session.log> <name>`.

**Checks, part 1** (scratchpad `b8/b2-*`, windowed, `PS2X_VRR=0 PS2X_VSYNC=off`, every `[settings]` line names its own
folder; autopilot races, `RC_PRAND_SEED=1`; analysis `b2tools/ptrace.py`, `b2tools/spin.py`):
- **Rates** (`[vfx-pace]`, `spin.py`): rocket smoke spin 1918.6 units/s at 30 fps (`b2-h30`), 1919.7-1920.2 at 60
  (`b2-d60`, `b2-r60`; the original 0x20 x 59.94 = 1918); light glow 7672/s at 60, 144, 240 and Europe 240
  (`b2-h60`, `b2-h144`, `b2-h240`, `b2-e240`) against 7668.5 with `RC_REALTIME=0` at 60 (`b2-h60-rt0`), its frame
  steps on the rate (0.00 ticks off) where the old one stepped a whole tick; rain 60.0 steps/s at 60, 59.7-60.9 at 240
  (`b2-r60`, `b2-r240`; old at 240: 59.8, `b2-r240-rt0`).
- **Particles** (wheel dust, level 1; the handler is unchanged, so lifetimes and spawns are the original's): drawn
  travel 493-606 units/s median at 30/60/144/240 and Europe 240 against 582 old (sample spread); the largest per-frame
  step off a straight line: median 0.96-2.36 units real time against 9.71 old at 60 (40 Hz steps). At 6.6 fps
  (`b2-hlow`, 150 ms sleeps): smooth (0.95), no bursts (spawns are the handler's, on game time, which slows there).
- **Simulation untouched** (`b2-a60`, `b2-a240`, level 5, `RC_RAND_AUDIT=1 RC_HASH_PARTS=1`): the simulation streams
  are drawn only by B0b's S callers (route choice, `AINodeCreateLinkInfo` 168, `MainSetCars` 27, `PickupAllSpawn` 22,
  `AIWeaponDecideToFire`, `PickupGiveWeapon`, `WeaponHitCar`, `pickupRounds`); seed 15750 in both; the seed-free tick
  hashes agree for 535 ticks (the race start), as B1.
- **Looks right:** shots at 60/240 and old at 240 on level 3 (rain, dust, smoke: `b2-r60`, `b2-r240`, `b2-r240-rt0`),
  split screen level 4 at 240 both ways (`b2-split240`, `b2-split240-rt0`): nothing missing or bursting.

**Checks, part 2** (2026-12-13, after the rest of the renderers; scratchpad `b8/b2r-*`, `b2r-set5.sh` to `b2r-set7.sh`,
windowed, `PS2X_VRR=0 PS2X_VSYNC=off PS2X_AUDIO_MUTE=1`, every `[settings]` line names its own folder; `b2r-w60-rt0`'s
first try was invalid (its log not copied) and was run again; analysis `b2tools/weapon.py`, `ptrace.py`, `spin.py`):
- **Weapon effects** (`RC_VFX_TRACE=weapon`, level 5 autopilot; the drawn life of each weapon effect per frame): the
  drawn life falls 40.0 a second at 30, 60, 144, 240 and Europe 240 (`b2r-w30`, `b2r-w60`, `b2r-w144`, `b2r-w240`,
  `b2r-s-e240`), as the 25 ms runs; the largest frame-to-frame fall off 40/s x the frame's game ms is 0.02-0.24 runs
  at 60-240 (0.5 at 30 fps, frames of 33 ms against the smoothed presentation time) against 0.68 old (`b2r-w60-rt0`,
  whole-run steps). Lives seen (first to last frame plus what the last frame still drew): kaboom 1573-1597 ms (old
  1616), spin pickup 1549-1563 (1573), explosion 4961-4999 (5008), heat-ray damage 1978-1997 (2007), oil dump / slick
  4987-5000; the handlers are unchanged, so the lives are the same runs, and the 10-30 ms differences are the old
  path's last frame counting a whole run. Kinds seen: bomb, car rocket, explosion, heat-ray aerial / blast / damage,
  kaboom, oil dump, oil slick, quake, rocket smoke, spin pickup, water ball and its flight. (Rocket smoke and the
  heat-ray aerial count their life through 0 and the "until deleted" kinds read 0xffff: no fall to time.)
- **Particles** (wheel dust, level 1): largest per-frame step off a straight line, median / 90%: 0.84 / 1.03 units at 60
  (`b2r-d60`), 0.96 / 2.85 at 240 (`b2r-d240b`, 166 frames/s), 1.10 / 11.5 at ~24 fps (`b2r-h30`), against 9.46 /
  17.9 old at 60 (`b2r-d60-rt0`); travel 568-625 units/s in every run. Glow 7672/s at 60-240 and ~24 fps, old 7667.
  (`b2r-d240` ran beside another agent's game at 63 frames/s and is not used.)
- **Low rates** (`b2r-hlow`, 150 ms sleeps, 6.3 frames/s): dust smooth (median 0.91 units), no bursts; effects follow the
  slowed game time, the fades finish.
- **Simulation untouched** (`b2r-b60`, `b2r-b240`, level 5, `RC_RAND_AUDIT=1 RC_HASH_PARTS=1`): only B0b's S callers on
  the simulation streams (route choice, `AINodeCreateLinkInfo` 168, `MainSetCars` 27, `PickupAllSpawn` 22,
  `AIWeaponDecideToFire`, `PickupGiveWeapon`, `WeaponHitCar`, `pickupRounds`); the seed-free tick hashes agree for 546
  ticks, to the race start (the two runs' `rand()` seeds differed, 15750 / 31500).
- **Looks right:** shots at 240 of rain (level 3, `b2r-s-r240`; old `b2r-s-r240-rt0`), water tunnels and wakes
  (level 20, `b2r-s-l20-240`), split screen (level 4, `b2r-s-split240`) and Europe level 1 (`b2r-s-e240`): rain, dust,
  smoke, wakes and spray as before; nothing missing, stretched or bursting.
- **Reviewed before the checks** (part 2 came partly from sub-agents and was parked on `wip-b2-2026-12-11`): every
  renderer edit only wraps the drawn value or writes the sprite, the GT4 quad or the renderer's own frame locals
  (no effect state, handler, ring or random source); both versions build clean.

## Pacing B1: the camera in real time (2026-12-11)

REALTIME_PACING_DESIGN.md batch B1, decision D5. Done. Behind `RC_REALTIME` (default on); `RC_REALTIME=0` runs the
camera on the physics step and blends it between steps, as before. Files: decomp/src/camera.cpp (`rtcam`,
`CameraProcessStep`, `CameraProcessFrame`), gametask.cpp (`RcCameraFrame`, the test aids), main.cpp (the call), tbox.cpp
and ai.cpp (test aids only).
- **Where it runs.** `GameTaskProcess` (gametask.cpp) calls `CameraProcessStep` in real time: only the modes that stay
  on the 20 ms step run there: the start-grid fly-by (11: its path progress, its skip button and
  `CameraEndOfStartGridPathCallBack`, which sets `readySteadyGo` and so starts the countdown), the debug cameras (2, 5,
  13), the Track Editor's (12), the spin (16) and the empty modes (6, 9, ...). `RcInterpBeginCamera` still blends
  those. The race loop (main.cpp) calls `RcCameraFrame` after `TaskProcess` each drawn frame: it puts each camera's
  target car at its blended pose (the one `RcInterpBeginDraw` will draw; `interp::blendFields`, shared with it), runs
  `CameraProcessFrame` (camera.cpp) for the modes that run per frame (0 follow, 3/8/10 trackside, 4/7 car-fixed;
  `rtcam::frameMode`), and puts the car block back byte for byte. Those cameras are not blended. A paused frame or a
  loop's first frame (`frametime::dt()` 0) runs nothing.
- **The follow camera's constants** (`rtcam` in camera.cpp, `f.rt` in the `Follow` phases): every per-step filter in the
  exact form, `share(f) = 1 - (1 - f)^(dt / 20 ms)`, so its response is the same at any rate; the camera's state keeps
  the fractions the integer fields drop (`rtcam::State`, one per race camera, reset in `CameraLvlInit`).

| Item (original, per 20 ms step) | Real time |
|---|---|
| x/z towards the desired point by 1/gotoSpeed (base 10) | `share(1/g)`, g with its fraction |
| y towards it by 1/10 | `share(0.1)` |
| onto the ring around the car: at once when outside, else by 1/(g - 10) (at once at g 10) | the same, `share`; the ring in full precision (the original's whole-unit direction moves the camera up to a unit sideways per step) |
| spinCounter 60 when spinning, -1 a step; g = 10 + spinCounter | 1.2 s timer; g = 10 + seconds left / 20 ms |
| timeCounter 60 on a wall hit or push, -1 a step; g += timeCounter / 3 | 1.2 s timer; g += (seconds left / 20 ms) / 3 |
| backwardsCount 10 when reversing, -1 a step (held while spinning) | 0.2 s timer, held while spinning |
| inTunnelDelta +125 / -63 a step (0..0x1000) | +6250 / -3150 a second |
| ceiling ray hit: inTunnelDelta + 500 a step, at most 1800 | + 25000 a second, at most 1800 |
| wall push: 5/8 of the way, each axis at most collided/2 + 2 units | `share(0.625)`, the limit x dt / 20 ms; in 1/256 units from the camera's own position (whole units would round a 240 fps push to nothing) |
| collided +-1 a step, 0..16 | +-50 a second |
| ground lift 0.15625 of the way when under 150 units (80 a hard floor) | `share(0.15625)`; the floor stays instant |
| weapon-9 shake: `prand() % 0xff` per axis per step | drawn again every 20 ms of real time, held between |
| `lookBackwards`: set by the player task every 20 ms, cleared by the look-back placement | latched: a frame that sees it set keeps looking back for 21 ms of game time, so the frames between two control runs look back too |

- **Test aids** (all off by default): `RC_CAM_TRACE=1` writes a `[cam]` line per drawn race frame (camera 0 and its car
  as drawn, the car's direction in the camera's axes, the camera's distance, the car's heading and the camera's bearing
  from it; gametask.cpp `RcCameraTrace`) and a `[tbox-cam]` line the first time a camera fires each kind of trigger box
  (tbox.cpp). `RC_CAM_KICK=1` knocks follow camera 0 60 degrees round its car and 200 units up, at most every 4 s and
  only after 300 ms of straight driving, to time its return. `RC_HASH_PARTS=1` adds `[tick-hash-norand]` (the tick hash
  without the `rand()` state) and `[rand-seed]`: `AINodeCreateLinkInfo` seeds `rand()` from the system timer at the
  level load, so two runs only compare through the race start when that seed is the same. Analysis scripts in the
  scratchpad's `b1tools/` (`camstat.py`, `kick2.py`, `hashcmp.py`).

**Checks** (scratchpad `b8/b1-*`, windowed, `PS2X_VRR=0 PS2X_VSYNC=off`, every run's `[settings]` line naming its own
folder; level 5 autopilot races, `RC_TICK_LOG=2 RC_RAND_AUDIT=1 RC_PRAND_SEED=1`):
- **Same pace.** The filters in closed form close a step change in the same time at any rate (to the frame):

| Filter (per 20 ms step) | 90% of a step change: original steps | per frame at 30 / 60 / 120 / 144 / 240 fps |
|---|---|---|
| x/z and height, 1/10 | 440 ms | 467 / 450 / 442 / 437 / 437 ms |
| ground lift, 0.15625 | 280 ms | 300 / 283 / 275 / 278 / 275 ms |
| wall push, 5/8 | 60 ms | 67 / 50 / 50 / 49 / 50 ms |
| while spinning, 1/70 | 3220 ms | 3233 / 3217 / 3208 / 3201 / 3204 ms |

  In the game, the kicked camera's height offset (the 1/10 filter alone; `kick2.py`, 150 to 40 units, 251 ms in theory)
  takes: old camera at 60 233 ms (`b1-j60-rt0`, `b1-k60-rt0`); real time 30 fps 233 (`b1-k30`), 60 249 / 250
  (`b1-j60`, `b1-k60`), 120 241 (`b1-k120`), 240 242 / 245 (`b1-j240`, `b1-k240`), "uncapped" 242 (`b1-kunc`). Halving
  takes 130-133 ms in every real-time run (132 in theory) and 150 ms with the old camera: its blend draws it a step late.
  The bearing returns at the same rate frame by frame (side by side, the bearing shrinks by 0.74, 0.73, 0.72, 0.71, 0.70
  per 33 ms in both `b1-j60-rt0` and `b1-j60`, the old camera's curve one step later), but the car's own motion pulls
  the camera into line as well, so per-kick times depend on its speed and medians scatter (40 to 10 degrees: 145-267 ms
  across all runs, 167 and 267 in the two old-camera runs).
  At steady speed the camera sits 446.5 units from the car with the car at view (0.001, -0.210) in every run, old and new,
  60 to 240 (`b1-u60-rt0`, `b1-u60`, `b1-u120`, `b1-u144`, `b1-u240`, `b1-u240-rt0`, `camstat.py`).
- **"Uncapped":** `PS2X_REFRESH_HZ=500` does not lift the race above the 240 setting (`b1-uunc`, `b1-kunc`: 217-222
  frames/s), so 240 is the highest rate tested.
- **Low rates.** `b1-klow150` (`RC_TEST_PASS_SLEEP_MS=150`, 6.5 frames/s, every frame at the 100 ms clamp; and
  `b1-u30` / `b1-k30`, ~30 fps): after a kick the bearing (-38.7 to -0.9 degrees) and height (+117 to +1 units) fall
  monotonically within 4 frames, no overshoot or ringing. Note: at such rates game time advances only ~33 ms a frame
  (B0b: the emulated vblank does not catch up) while `frametime` says 100 ms, so the camera catches up three times
  faster than the slowed race moves (see the decisions below).
- **Jitter.** The car's place on screen against its own average over +-25 ms (`camstat.py` "wobble"): median 0.12 and
  95th percentile 0.28-0.36 (x1000, view units) in real time at 120-240, against 0.11 and 0.38 for the old camera at 240.
  No step-rate wobble.
- **Simulation untouched.** Random audit (`tools/rand_audit.py`, `b1-j60`): the simulation's streams are drawn only by
  B0b's S callers (route choice 3.56/s, `AINodeCreateLinkInfo` 168, `MainSetCars` 27, `PickupAllSpawn` 22,
  `AIWeaponDecideToFire`, `PickupGiveWeapon`, `pickupRounds`, `WeaponHitCar`); the camera draws only `prand`
  (`CameraFollowPlayer`, the shake). Tick hashes: with the same seed (15750), real time at 60 and 240 agree for 535 ticks
  (the race start, as B0b); the seed-free hash of the old camera (`RC_REALTIME=0`, whose effects draw `rand()` again)
  against real time at 60 and 240: 540 and 535 ticks. Earlier runs with other seeds part at tick 0 by the seed alone
  (the same `rand()` counts, `[hash-parts]`).
- **Europe** (`b1-ej60`, `b1-ej60-rt0`): the race camera was on the 20 ms step in both versions already, so nothing is
  regional. Kicked height 150 to 40 units: 248 ms real time, 251 ms old camera; distance 446.6 / 446.5, view y -0.210.
- **Looks right.** Shots at 240 (`b1-u240-sanity`, `b1-split240`, `b1-l1-240`, `b1-l13-240`, `b1-l20-240`) and with the
  old camera (`b1-split240-rt0`): the car framed as before on level 5 (water), level 1 (the house: stairs, narrow
  corridors), level 13 (an 830-unit drop: the camera trails the fall to 395 units above the car and settles back to
  ~180 smoothly, no dip below) and level 20 (water tunnels). The shot plan's "sequences" came out ~200 ms apart, not
  consecutive frames, so frame-to-frame steadiness rests on the trace ("wobble"): level 1 0.37, level 13 0.34, level
  20 0.89 (95th percentile; waves; no old-camera run of that level to compare).
- **Split screen** (`b1-split240` against `b1-split240-rt0`, level 4, 4 cars, ~188 frames/s): both cameras behind their
  cars; camera 0 at 585.7 / 586.2 units, view y -0.155 both, wobble 95th percentile 0.28 / 0.24. One frame shows
  player 2's camera beside a wall in a corner (the old camera's run took another line, the seeds differ): worth the
  user's eye in play.
- **Camera readers in the simulation.** `TBoxProcess` tests both cameras' positions against the trigger boxes
  (`TBoxUpdate`, masks ff000001/ff000002). On level 5 the cameras fire only callback 0 (reverb). A level whose
  camera-mask box held the collision (10) or animation (5) callback would let the camera feed the simulation; that was
  already so before B1 (the boxes saw the blended camera); `[tbox-cam]` reports it. Levels 1, 4, 5, 13 and 20: callback
  0 only. Also known (B0a): `ObjectRender`'s drawn distance feeds `GameTaskGetShadowMaterialInfo` (a car not drawn for 3
  steps skips its ground-material pass), so what the camera sees still reaches grip, as before B1.
- **Not changed:** the front-end path camera (mode 1, `CameraFollowPath` on the front end's tick, blended by
  `frontinterp`; its speed is batch B4's), the Track Editor's camera (mode 12, its own loop at the tick rate), the
  debug cameras, the spin (16, no setter found) and the start-grid fly-by's path (blended as before). The pause menu
  draws with dt 0: the cameras hold. There is no replay; the post-race and trackside views are the trigger boxes' modes
  3, 8, 9 and 10, which run per frame (9 is empty).

**For the user (feel):** (1) the follow camera now leads the old one by the blend's 20 ms step (its halving time 132 ms
against 150): slightly more responsive, the same filter. (2) Below ~30 fps game time slows (B0b) while the camera runs in
real time, so at 6 fps it catches up three times faster than the race moves; using game time for the camera's dt
instead would keep it in step with the slowed race (one line in `RcCameraFrame`). (3) Split-screen wall corners (above).

## Pacing B0b: the shared clock and presentation random source (2026-12-10)

REALTIME_PACING_DESIGN.md batch B0b, decisions D1 (a presentation random source), D2/D3 (USA's 60 Hz timings and a
fixed logic tick in both versions) and D9 (the Track Editor in scope). `RC_REALTIME=0` gives the behaviour before B0b.
- **`rc::frametime`** (`decomp/rc_frame_tick.h`): `dt()` is the elapsed time of the drawn frame in seconds, clamped to
  0.1, 0 on a loop's first frame and while the race timer is stopped (paused); `seconds()` is its sum for the loop,
  `frames()` the count. One clock per loop (race, front end, Track Editor), stepped by `frametick::beginPass(paused)`;
  it is the emulated vblank's time, as the tick clock's, so it agrees with the ticks and `blend()`, or the host clock's
  when a pass outlasts the vblanks it counts (a slow machine). Nothing reads it
  yet (B1-B5 will). `RC_TICK_LOG=1` adds its per-second sum and largest frame; `RC_TEST_PASS_SLEEP_MS=<ms>` (test aid)
  sleeps at the top of each loop pass to see low frame rates.
- **Fixed logic tick:** 16683 us (USA's video period, 59.94 Hz) in both versions. `frametick::logicPeriodUs()`; the
  race ticks on it above the tick rate as before. While a loop runs, Europe's vblank is at least that rate: the front
  end without Smooth motion (and its card, load/save, credits and exit-fade passes), and the Track Editor
  (`MainTrackEdProcess` now calls `setFast(Owner::Editor, false)` and `beginPass()` per pass) run at 59.94 Hz instead of
  50. `frametick::leave()` puts the video mode's rate back when a loop ends (it was `setFast(owner, false)`). In Europe
  the front end's vblank counter (`uiVSyncInc`: menu border shimmer, credits) and animated textures follow (USA's rate).
  USA: nothing changes (its video period is the tick).
- **`rc::prand`** (`decomp/rc_realtime.h/.cpp`): `prand()`, `prand15()`, `prandND()`, `prandNDRange()`, `prandRange()`,
  newlib's LCG on a state of its own, seeded from the host clock or `RC_PRAND_SEED=<n>`. With `RC_REALTIME=0` each calls
  the original generator. Routed (see the list below).
- **`RC_RAND_AUDIT=1`**: counts every draw of `rand()`, `RandomGet*`, `RandomGetND*` and `prand*` by caller, a
  `[rand-audit]` line per caller per second; `tools/rand_audit.py` names the callers.

**Routed to `rc::prand*`** (everything classed P in REALTIME_PACING_DESIGN.md 2.5, 2.6, 2.8 and 2.3's shake):
- `visfx*.cpp`: every draw. `visfx.h`'s `random15()` (and visfx12.cpp's own copy) now calls `prand15()`, and the 65
  direct `rand()` calls became `prand()`; with the per-file `rnd()` helpers on `random15()` that is about 360 call
  sites in about 95 effect handlers, renderers and helpers (the 37 + 38 P handlers, the M handlers' visual parts, the
  ~30 per-draw renderers, the podium's fireworks and hop, rain, glint). None of these draws reaches the simulation: the
  M handlers' simulation parts (2.5 A) use no random number except the spin pickup's rounds (below).
- `VfxRenderer_CarHeatRayBlast` (visfx11.cpp): its 3 `RandomGetNDRange` per draw -> `prandNDRange`.
- The camera shake (`lookAtCar`, camera.cpp): `rand()` per physics step -> `prand()`.
- Sounds: `RevSfxUpdateAmbient` and its helpers (revsfx.cpp, 5 `RandomGetND`), `ObjectUpdateScrape`'s sound choice
  (object2.cpp), `ObjectWeaponAffect`'s water-balloon sound chance and pitch (object.cpp; the force it applies has no
  random part), the music's odd/even variant (`rcmusic.cpp`, front end and race tunes) -> `prandND*`.
- Front end: the carousel's hop (`RandomGetRange`, carousel.cpp) -> `prandRange`; the credits' fireworks (3 `rand()`)
  -> `prand()`.

**Left on the simulation's streams** (S): `rand()`: `AINodeChooseNodeRoute` (route choice), `AINodeCreateLinkInfo`
(load), `MainSetCars` and the demo choice (front.cpp; both through `guest_call`), `Math_Test` (start-up, result
unused). `RandomGet*`: `AIWeaponDecideToFire`, `PickupGiveWeapon`/pickup tables, the Track Editor's random track and
cursor (`tedit_autocomp.cpp`, `tedit_level.cpp`: content, seeded by the editor). `RandomGetND*`: `AIWeaponDecideToFire`
and `ai.cpp:2044`, `PickupAllSpawn`'s delays, `WeaponHitCar` (bouncy bomb force point), `pickupRounds` (spin pickup's
weapon rounds, visfx10.cpp). The ND stream keeps its name but is now simulation only. No site was both S and P.
`RC_SHADOW`, `RC_SHADOW_FUZZ` and the oracle turn real time off (their comparisons expect the original draws).

**Checks** (runs in the scratchpad's `b8/b0b-*`, windowed, `PS2X_VRR=0 PS2X_VSYNC=off`, each run's `[settings]` line
naming its own folder; races `RC_BOOT_LEVEL=5 RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1 RC_TICK_LOG=2 RC_RAND_AUDIT=1`, ~30 fps
by `RC_TEST_PASS_SLEEP_MS=30` at the 60 setting):
- **Tick rates.** Races: 59.9 ticks/s at 60, 144, 240 in both versions (Europe was 50.0); at ~30 fps one tick per pass
  (28.6/s). Europe front end without Smooth motion: 60.0 passes and ticks/s (`RC_REALTIME=0`: 50.0). Europe Track
  Editor (`tools/tedit_walk.py 1 7000 eu`): 59.3 passes and ticks/s over 98 s (`RC_REALTIME=0`: 49.5). Europe's
  front-end vblank counter (`uiVSyncInc`, menu border shimmer) and animated textures now step at the 60 Hz rate too.
- **One pad snapshot per logic frame (P3)**: every pad trace checked has exactly one snapshot per frame (USA 60 race
  13766 frames, Europe 60 race 13789, Europe front end 2082, Europe Track Editor 7800, USA 120 demo 3547).
- **Random audit.** After B0b the simulation's streams are drawn only by the S callers listed above, at every rate and
  in split screen (`b0b-u240-split`, level 4, 4 cars). Per second of game time (USA 60 x2 / 240; Europe 60 / 240 /
  ~30): route choice `rand()` 3.68, 3.57 / 3.86; 4.26 / 3.24 / 3.59. Fixed counts per race identical at every rate:
  `AINodeCreateLinkInfo` 168, `MainSetCars` 27, `PickupAllSpawn` 22. `AIWeaponDecideToFire` varies with the race
  (3.9-9.7/s) between runs at one rate as much as between rates. With `RC_REALTIME=0` (USA 240) the effects come back on
  the simulation's streams: `RevSfxUpdateAmbient` 726 ND draws/s, `VfxRenderer_Kaboom` 1017 `rand()`/s, and so on.
- **Same results across frame rates: not provable run by run.** Game time comes from the host clock, so two runs at
  the same rate already finish in different orders (USA 60, three runs: winners 0bc0, 24c0, fe80; winner's time
  147-160 s). The 30/60/144/240 runs in both versions fall in the same spread (winners at 151-165 s, last cars
  183-216 s); no rate stands out. The tick hashes include the lap timers, so they part at the start (tick ~535) in
  any two runs. Before the start they now agree across rates (60, 144, 240: equal to tick 535; ~30 fps: to its start,
  tick 274), where before B0b the effects' draws parted them after 30-48 ticks.
- **`RC_REALTIME=0` against the pre-B0b executables** (attract demo, level 5, the 60 setting, two runs each, tick hashes):
  USA pre/pre agree for 66 ticks, rt0/rt0 30, pre/rt0 30, 783, 66, 30 (as far as two runs of one build agree).
  Europe (50 Hz ticks in both): pre/pre 35, rt0/rt0 35, pre/rt0 35, 35, **all 2731** and 1835. Real time on, two
  USA runs agree for 1624 ticks (27 s), against pre-B0b from tick 0 (the AI's sequence differs, D1).
- **Shots.** Low rate (`b0b-u-low150`, 150 ms sleep, 6.6 fps), high rate (`b0b-u240-shots`, 225 fps), split screen at
  240 (`b0b-u240-split`, 187 fps): HUD, spray, wakes, minimap right; no stuck or bursting effects seen. The low-rate run
  showed that the emulated vblank does not catch up when passes are slow (its count gave 33 ms frames at 150 ms
  passes), so `frametime` takes the host clock's time when a pass outlasts the vblanks it counts.
  After that change (`b0b-u-low150b`, `b0b-e-low150`): 6.6 frames/s, frametime 0.70 s a second, every frame at the
  100 ms clamp; at 240 (`b0b-u240-ft`) 1.000-1.004 s a second, largest frame 4.2 ms.

**Corpus (D1).** The recordings the tools and NOTES use are `decomp/recordings/playtest2.pad` (`tools/play.sh replay
playtest2`, the scene and live checks, both versions) and `flicker_A.pad` (P3's replay check); the rest are history.
Both are version 1 files replayed on wall time (one change per 35 ms), and all epoch 0, so only their menu walk applies:
the level load starts epoch 1 and the later lines never play (known, above). Re-recorded on the B0b build with the
project's recorder (the old file replayed while `PS2X_PAD_RECORD` wrote version 2): `playtest2.b0b-usa.pad`,
`playtest2.b0b-eu.pad` (Europe's walk differs: the language page), `flicker_A.b0b-usa.pad`. Replayed with
`PS2X_PAD_REPLAY_EXACT=1`, each reaches the same scenes at the same frames as its recording run (USA playtest2: 1020 at
551, race 3020 at 552; flicker_A: 3020 at 810; Europe playtest2: 3020 at 773). The old files stay in place under their
names: `tools/play.sh replay <name>` expects them, they serve both versions, and they are the `RC_REALTIME=0`
reference. Being wall-time menu walks they do not drift with B0b; what drifts is any frame-exact version 2 recording
of a race made before B0b (the AI's sequence changes, and in Europe the logic frames are now 60 a second), such as P3's
two-player and trigger recordings in the scratchpad: re-record those before using them as references.

**Open, for later batches:** the same race does not repeat run to run (game time from the host clock), so frame-rate
independence of results can only be judged statistically; a deterministic test clock would make it exact. Below the
tick rate there is still one tick per pass (never two), so at ~30 fps the S items (input, race order, menus) run at
the frame rate, as before B0b.

## Pacing B0a: three high-frame-rate bugs (2026-12-10)

REALTIME_PACING_DESIGN.md batch B0a, decision D4. These are plain fixes with no switch. They change only the passes
between logic ticks; `RC_FRAME_TICK=0` makes every pass a tick, which is the old behaviour.
- **Race order** (`MainGameProcess`, main.cpp): `AIDoRaceOrder` now runs on logic passes only. Before, it ran on
  every pass. It does one bubble-sort pass per call and toggles `bOvertaking`, so the order's catch-up, the overtaking
  flags, the nearest-car pointers and the race end ran at the frame rate.
- **Tint build-up** (main.cpp `holdTints` / `releaseTints`): on passes between ticks, each object's current tint
  (+4..7) and target tint (+8..b) are now held from before `TBoxProcess` and put back after the draw. Before, only the
  current tint was held, from after the boxes, so `TBoxTintCallback` added to the target on every pass. The reset only
  ran on ticks, so at 120 the target reached up to twice the box's amount (clamped at 255).
- **Shield shimmer** (`RendObjRender`, misc.cpp): `gEnvRamp` now comes from `frametick::tickFrameNumber(frameNumber)`
  instead of `gRdr.frameNumber`. That is frameNumber less the passes between ticks drawn since `Rdr_Init`
  (`Rdr_EndFrame` counts them; rc_frame_tick.cpp). It is the same value whenever every pass is a tick.
- **Logging:** `RC_TICK_LOG=1` gained columns: race order/s, tint adds/s, the largest target tint per second, the
  shimmer clock/s, and shimmer draws and steps/s. `RC_TICK_LOG=2` adds `[tick-hash] <tick> <game ms> <hash>` per
  logic tick. The hash covers the race order, positions, raced distance, overtaking, lap time, finish time, tints and
  the `rand()` state (`RcRaceStateHash`, ai.cpp).
- **The 60 setting is not the video rate.** Frame rate 60 gives a 16666 µs vblank, against USA's 16683 µs field, so
  the USA race loop is "fast" at 60. The second pass of each race is a pass between ticks, and after that about 1 in
  1000 passes is: 5 in a 70 s demo. Europe has no 50 setting (the settings are 60-240), so a Europe race always runs
  gated. At USA 60 these rare passes now skip the race order and the tint add, as at higher rates.

Checked (level 5 attract demo, `RC_TICK_LOG=2`, windowed, V-Sync and VRR off; the race seconds 5-55 averaged; runs in
the scratchpad's `b8/b0a-*`):

| Run | passes/s | ticks/s | race order/s | largest target tint per second | shimmer clock/s |
|---|---|---|---|---|---|
| USA 60, before | 60.0 | 60.0 | 60.0 | 40-140, one 160 and one 220 | 60.0 |
| USA 120, before | 120.0 | 59.9 | 120.0 | 80-255 (mostly 140-220; 255 in 3 s) | 120.0 |
| USA 60, after | 60.0 | 60.0 | 60.0 | 40-140 | 60.0 |
| USA 120, after | 120.0 | 60.0 | 59.9 | 40-110 | 60.0 |
| USA 240, after (220.8 reached) | 220.8 | 59.9 | 59.9 | 40-140 | 59.9 |
| Europe 60, before | 60.0 | 50.0 | 60.0 | 70-255 (mostly 160-220) | 60.0 |
| Europe 120, before | 120.0 | 50.0 | 120.0 | 70-255 (255 in 26 of 51 s) | 120.0 |
| Europe 60, after | 60.0 | 50.0 | 50.0 | 40-140 | 50.0 |
| Europe 120, after | 120.0 | 50.0 | 50.0 | 40-110 | 50.0 |

- **Shimmer, on screen.** The demo shows a shield only now and then. USA 120 before, in one second: 6.5 draws/s and
  6.5 clock steps/s, a new value at every draw. USA 120 after: 87.3 draws/s with 44.6 steps/s, and 70.4 with 34.7: two
  draws per step. USA 60: one step per draw (60.0 and 60.0).
- **Same behaviour when every pass is a tick.** The game is not deterministic run to run: game time comes from the
  host clock, so two runs of the same build agree for the first 30-48 ticks and then drift. With
  `RC_FRAME_TICK=0` at 60, before against after agree as far as two runs of one build do: 49 ticks, and 904 ticks for
  one pair. At USA 60 with gating, before and after differ from tick 1 on, because of the race's second pass above.
- **HUD.** A USA 120 race (`RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1`, level 5, `b0a-post-u120-race`, a shot every 8 s): the
  place on the HUD changes during the race (6, then 8, then 5), the lap timer runs, and the race ends with the
  results' "Press X to continue" in 5th. "Best lap" stays blank, because the autopilot's cars run `AIControl`, which
  records no best lap.
- **Not checked:** the oracle (no `rc_oracle.exe` or RAM dumps on Windows). The changed decomp functions differ from
  the original only through the host-side counter, which is 0 when every pass is a tick. Also not checked: split screen.

## Variable refresh on the field grid (2026-12-08)

With DXGI presentation every picture reached the screen (117 shown a second, none dropped) but the user's monitor
counter still dipped: the intervals were 4-13 ms around 8.55 (sd 1.33), because the variable-refresh path waited for the
next field in 250 us sleeps that Windows stretches. Under variable refresh the screen refreshes when a picture comes,
so its rate wandered with them. `lockToFields` (the V-Sync-off grid, PS2X_PRESENT_PHASE) now also applies under
variable refresh (ps2_runtime.cpp; `PS2X_VRR_LOCK=0` for the old wait). Fullscreen VRR demo race, seconds 22-34:
sd 1.28 -> 0.38 ms, longest 13.1 -> 11.7 ms, repeated pictures 10 -> 0. The user: "slightly better", good enough for
now. DXGI's refresh counts under VRR are not meaningful (they fell to ~95/s with 117 shown).

## Vulkan R1: the window at parity (2026-12-08)

RENDERER_PLAN "Restart on Windows", R1: the `RC_RENDERER=vk` window (SDL3 + the vendored RHI's swapchain) now behaves
like the default raylib/DXGI window. Nothing about the native picture itself changed (still 640x240/256 letterboxed
at the aspect setting; the emulated GS still runs beside it, R2).
- **Pacing shared with the raylib loop** (`ps2_runtime.cpp`): `PresentPacing` holds the field-grid lock
  (`PS2X_PRESENT_PHASE`, `PS2X_VRR_LOCK`; the old VRR wait) and the cap rule (no cap on the field grid or under VRR,
  else the frame-rate setting, `hostTargetFps`); `FrameTimesLog` writes `PS2X_FRAME_TIMES`; `PresentLog`
  (`PS2X_PRESENT_LOG`) gained a `vk` path. The raylib loop uses the same three, its output unchanged. The host loop
  (`runHostPlatformLoop`) no longer holds 60/s: it applies swap interval, VRR and target-fps requests, waits on the
  field grid or caps at the race rate (sleep to 2 ms before, then yield), samples the monitor's rate every 64 frames
  (so `raceRefreshHz`'s VRR cap 3 below the screen works: 117 on 120 Hz), takes fullscreen requests from the settings
  / `PS2X_FULLSCREEN` and F11, and `shot <name>`. `PS2X_FULLSCREEN` and the raylib window's first size (the aspect at
  720 lines, `PS2X_WINDOW_SIZE`) now reach the host too (`ps2_host_platform::g_initialWidth/Height`).
- **New optional host hooks** (`ps2_host_platform.h`): `setPresentMode(swapInterval, vrr)`, `presentModeName`,
  `monitorRefreshHz`, `fullscreen`, `pictureSequence` (the native picture's display cycle, for repeated-picture
  counts), `requestCapture` / `takeCapture` (a window screenshot). `ps2_host_input::windowKeyPressed` lets a
  `PS2X_PAD_LIVE` `key F11` line switch fullscreen on the vk path (a test aid; the key queue runs apart from port 0's
  lines, so a `shot` does not wait for it).
- **Present modes** (`platform/vk_host.cpp` `setPresentMode`, the same mapping as the DXGI path): V-Sync on FIFO (with
  or without VRR); off IMMEDIATE (the RHI falls back to MAILBOX where there is none); adaptive FIFO_RELAXED (new in the
  RHI: `rhi_prefer_fifo_relaxed`, VENDORED.md; FIFO where not offered); adaptive with VRR IMMEDIATE. A change makes the
  swapchain again (`rhi_resize_swapchain`), logged `[vk-host] V-Sync ..., variable refresh ...: present mode ...`.
  The RTX 2070 Super offers fifo, fifo_relaxed, mailbox, immediate and fifo latest ready. `RC_VK_VSYNC` is gone.
- **Window:** borderless fullscreen (`SDL_SetWindowFullscreenMode(nullptr)`, synced), the size change logged and the
  swapchain remade; monitor moves (`SDL_EVENT_WINDOW_DISPLAY_CHANGED`) logged with the new rate; minimised: nothing
  presented (as before). The title is the raylib window's; with `RC_VK_PICTURE=native` a note is added only while F7
  shows the emulated GS picture. The icon: `platform/win_icon.cpp` already finds the SDL window (`EnumWindows`,
  logged now: `[icon] window icon set (SDL_app window)` / `(GLFW30 window)`).
- **Screenshots:** `shot <name>` draws the frame a second time into a texture of the swapchain's size and format and
  reads it back (BGRA swapped, alpha 255): the window as shown, black bars included. It costs a ~200 ms hitch (the
  read-back, a wait-idle and the PNG), as the GL path's. `RC_VK_SHOT_*` unchanged.

Measured (USA, `RC_BOOT_LEVEL=5` demo, `RC_VK_PICTURE=native RC_VK_READER=fast`, the scratch runner, 21:9; seconds
10-24 of `PS2X_FRAME_TIMES`, one run each; RTX 2070 Super, 120 Hz VRR screen; repeated = presents whose native picture
had no new list):

| race fps, mode | windowed: presents/s, longest, sd, repeated | fullscreen: presents/s, longest, sd, repeated | present mode |
|---|---|---|---|
| 120, V-Sync on | 120.1, 14.5 ms, 2.26, 25.7% | 120.1, 16.6 ms, 2.28, 25.7% | fifo |
| 120, off | 120.1, 14.4 ms, 2.22, 25.3% | 120.1, 14.2 ms, 2.26, 25.5% | immediate |
| 120, adaptive | 120.1, 13.7 ms, 2.15, 22.7% | 120.0, 13.9 ms, 2.19, 23.9% | fifo_relaxed |
| 120, VRR | 117.0, 13.7 ms, 2.28, 26.5% | 117.1, 13.6 ms, 2.14, 24.5% | immediate |
| 60, V-Sync on | 60.1, 19.4 ms, 0.76, 0 | 60.1, 19.1 ms, 0.85, 0 | fifo |
| 60, off | 60.1, 18.7 ms, 0.70, 0 | 60.1, 18.5 ms, 0.71, 0 | immediate |
| 60, adaptive | 60.1, 19.4 ms, 0.97, 0 | 60.1, 18.6 ms, 0.73, 0 | fifo_relaxed |
| 60, VRR | 60.1, 18.5 ms, 0.66, 0 | 60.1, 19.1 ms, 0.72, 0 | immediate |

Fields/s equal presents/s in every run (117.0 under VRR: the cap). The repeats at 120 are the game's, not the
window's: the demo's first ~25 s repeat on the GL path too (gl-def, the same window: 36.9% repeated, sd 3.66 ms;
v0.3's w-dx-voff 39.3%), and later seconds (23-29) are 2.2% on vk against 0 on GL. On vk the reader holds them: the
fast reader thread 7.9 ms a cycle on level 5 (the game made ~82 pictures a second over a 120 fps run), 11.9 ms on level
18 (2,365 waits at a cycle close in 40 s; 36% repeated), split screen level 5 58% repeated: R3. Present calls take
2-3 ms median, at most 6-10 ms (`rhi_wait_frame` and the native list's submission), where DXGI took 0.6; the interval
sd in the steady seconds is 1.05 ms against GL's 0.44-0.58. Front end at 120 (smooth motion): 120.1/s, 0 repeated, sd
1.13 ms. Screenshots looked right: front end (main menu), demo race windowed 1680x720 and fullscreen 1920x1080 (21:9
letterboxed in 16:9), vertical split screen. The default path checked after the change: DXGI chosen, same log lines,
120.1/s, frame times as before (above).

Not checked: switching V-Sync / VRR from the Display menu mid-run (the same request path as at start, where the
swapchain is remade fifo -> immediate), F11 by hand (driven by `key F11`, which went fullscreen and back), minimising,
monitor moves, what the monitor's own VRR counter shows, the validation layer. Not done (R4 and later): the overscan
crop ("no black border": the native picture still shows the PS2's 3-pixel edge), 4:3 movies, resolution, AA, filters.
For R2: the host loop asks `wantsGsPicture` before reading the emulated picture back; with the GS off,
`pictureSequence` already gives the repeated-picture count from the native cycle.

## Vulkan R2: the emulated GS off (2026-12-08)

RENDERER_PLAN "Restart on Windows", R2. Under `RC_RENDERER=vk RC_VK_PICTURE=native` the emulated GS now draws nothing
and VU1 microprograms are not run; the default (GL/DXGI) path is as it was (the same threads, figures and log lines
after the change, below).

**What the native path needs from the emulated side** (read from the code, then checked):
- The frame reader takes everything from the capture hooks on the EE thread (`Consumer::kick`, `hw`, `cycleBegin/End`,
  a keyframe only after a save-state load): the DMA kicks with the RAM they read, the privileged-register stores, the
  flip. Textures come from the kicks' own uploads. `render/` holds no reference to the runtime's GS, VU1 or VIF1 state.
- The game reads back: the DMA channel registers (set on the EE thread at the kick), the VIF1 registers (STAT, MARK:
  kept by the VIF1 interpreter on the VU1 thread; a read waits for it, `asyncvif::sync`), the GS privileged registers
  (CSR FINISH / SIGNAL, SIGLBLID: set by the GS front end on the GIF thread from PATH2 / PATH3 data) and VPU_STAT. Its
  frame end is `sceGsSyncPath` + `sceGsSyncV` (gfx_p2.cpp), not a FINISH wait. `PS2X_VU1_TIMING=0` (play.ps1, the
  launcher), so the EE does not wait by VU1's cycle count.
- It never reads GS local memory: there is no `sceGsExecStoreImage` in the game (decomp or function lists), the stub is
  the runtime's only local-to-host consumer, and a plain record of boot + a level 18 race holds 0 odd events
  (local-to-host is one). Other readers of GS memory are debug paths, save states and the exact frame record.
- It never reads VU1 memory (`mapVuMemory` from the EE side: 0 accesses with `RC_GS_PATH1_CHECK=1` over the intro,
  the front end walk, the level 5 and 18 demos), and no VU1 program writes SIGNAL, FINISH or LABEL: 0 such A+D writes
  in 23.7 M PATH1 packets (level 18 demo, 50 s), 41.7 M (front end walk to the car select and back) and 28.8 M (intro,
  front end, level 5 demo). So a VU1 program's output reaches the GS backend only.

**The cut.**
- `platform/gs_off.cpp/.h` (the game only): `rc::gsoff::installFromEnvironment`, from vk_host's static initializer
  once `RC_VK_PICTURE=native` is known, sets `GSThreadedBackend::s_backendFactory` to a `GSRasterBackend` that drops
  draws, uploads, CLUT loads and transfers (it frees the track shader's batches; that leak, PERF_INVESTIGATION item 4,
  was already fixed for every dropping consumer). No `GSThreadedBackend` is made, so no GS thread, no hidden GL window
  or context, no hardware renderer. The GS front end is untouched: registers, CSR bits, the GIF arbiter and PATH3
  masking behave as before. `wantsGsPicture` is false, so the host loop never drains, latches or reads back. F7 logs
  that there is no emulated picture. If the native renderer cannot be made at start (`createGpu` fails), `revert()`
  makes the default backend at the backend's next call and VU1 runs again (not exercised: it needs a failing device).
- VU1: `ps2_host_platform::g_vu1ProgramsOff` (runtime, false in every other run); the MSCAL / MSCNT callbacks
  (`ps2_runtime.cpp`) return before `m_vu1.execute` / `resume` while it is set. VIF1 is still interpreted (registers,
  TOPS / DBF, MARK, unpacks into VU memory, MPG, PATH2). An EE access to VU1 memory while it is set is logged
  (`[gs-off] VU1 memory accessed ...`, the first and every 4,096th): none seen.
- Switches (docs/TESTING.md): `RC_VK_GS=on` keeps the emulated GS (F7, `RC_VK_SHOT_DIR` pairs: checked, pairs of
  cycles 1201 and 1802 written); `RC_FRAME_RECORD` and `RC_VK_GS_PICTURE=always` keep it too; `RC_VK_GS=off` turns it
  off even then (a plain record); `RC_VK_VU1=on` runs the VU1 programs with the GS off; VU1 also stays on unless
  `PS2X_VU1_TIMING` is set to 0; `RC_GS_PATH1_CHECK=1` (any renderer) is the count above.
- Not built on: `PS2X_GS_DISCARD_DRAWS` (the GS thread, the hardware backend's context and its uploads stay),
  `RC_GS_NO_RASTER` / the CPU backend (a thread and the uploads' swizzle for memory nobody reads).

**The memory growth** of batch 7's "off" runs (12 GB on Linux) was the track-batch leak, found and fixed on
2026-11-22 after those runs (PERF_INVESTIGATION item 4: `gsFreeTrackBatch` in every consumer that drops the marker);
RENDERER_P2_DESIGN 21 still says "not found". The new backend frees them too. A 5-minute level 18 demo at 120
(`RC_DEMO_SECS=290`), private bytes every 16 s: 629, 638, 645, 644, 644, 644, 644, 644, 645, 646, 646, 645, 646, 645,
645, 646, 641, 650 MB: flat.

**Measured** (USA, `RC_BOOT_LEVEL` demo, 8 cars, windowed 1680x720, V-Sync off, RTX 2070 Super, seconds 12-32 of one
run each; cores = share of one core, sampled each second by thread name; "main" and "GL" are the two unnamed busy threads, taken to be the host loop and
the GL driver's own thread (the second is gone with the GS off); repeated = presents with no new native picture; passes = `RC_TICK_LOG`; reader = ms a cycle
on the reader thread, with its waits at a cycle close in the first 1,800 cycles):

| level, race fps | emulated side | process cores | GS / GL / VU1 / GIF / reader / EE / main | GPU busy | private MB | presents/s, repeated | passes/s | reader ms (waits) |
|---|---|---|---|---|---|---|---|---|
| 5, 60 | on (`RC_VK_GS=on`) | 2.07 | 0.59 / 0.35 / 0.18 / 0.04 / 0.48 / 0.16 / 0.23 | 33% | 946-1073 | 60.1, 0 | 60.0 | 7.2 (0) |
| 5, 60 | GS off (`RC_VK_VU1=on`) | 1.06 | - / - / 0.15 / 0.04 / 0.47 / 0.13 / 0.23 | 13% | 505-512 | 60.1, 0 | 60.0 | 7.4 (0) |
| 5, 60 | GS and VU1 off (default) | 0.95 | - / - / 0.02 / 0.00 / 0.50 / 0.12 / 0.26 | 12% | 505-506 | 60.1, 0 | 60.0 | 7.3 (0) |
| 5, 120 | on | 2.99 | 0.85 / 0.30 / 0.28 / 0.09 / 0.75 / 0.25 / 0.42 | 40% | 977-1188 | 120.0, 18.1% | 111.5 | 8.1 (0) |
| 5, 120 | GS off | 2.00 | - / - / 0.26 / 0.08 / 0.90 / 0.26 / 0.43 | 23% | 546-562 | 120.1, 5.5% | 120.0 | 9.1 (599) |
| 5, 120 | GS and VU1 off | 1.64 | - / - / 0.05 / 0.00 / 0.87 / 0.21 / 0.43 | 24% | 548-564 | 120.1, 4.9% | 119.9 | 8.9 (541) |
| 18, 60 | on | 2.72 | 0.64 / 0.32 / 0.31 / 0.07 / 0.71 / 0.26 / 0.35 | 38% | 1007-1026 | 60.1, 0 | 60.0 | 11.6 (0) |
| 18, 60 | GS off | 1.55 | - / - / 0.21 / 0.06 / 0.70 / 0.23 / 0.30 | 12% | 593-596 | 60.1, 0.1% | 60.0 | 11.1 (0) |
| 18, 60 | GS and VU1 off | 1.35 | - / - / 0.07 / 0.00 / 0.69 / 0.23 / 0.32 | 12% | 589-592 | 60.1, 0 | 60.0 | 11.0 (0) |
| 18, 120 | on | 3.72 | 0.82 / 0.41 / 0.43 / 0.10 / 0.99 / 0.37 / 0.54 | 51% | 1019-1040 | 120.1, 34.8% | 79.5 | 13.0 (596) |
| 18, 120 | GS off | 2.31 | - / - / 0.32 / 0.09 / 0.98 / 0.35 / 0.50 | 19% | 655-670 | 120.1, 31.0% | 84.1 | 12.8 (592) |
| 18, 120 | GS and VU1 off | 2.01 | - / - / 0.10 / 0.00 / 0.99 / 0.35 / 0.50 | 19% | 631-642 | 120.1, 31.7% | 79.5 | 12.9 (599) |
| 18, 120 | default renderer (GL/DXGI), before / after the runtime's part of the change | 2.39 / 2.42 | 0.89 / 0.24 / 0.44 / 0.08 / - / 0.26 / 0.35 | 57% / 58% | 747 / 744 | 120.1, 23.2% / 18.0% | 107.4 | |
| 5, 120 | default renderer | 1.80 | 0.78 / 0.21 / 0.24 / 0.06 / - / 0.15 / 0.24 | 39% | 700 | 120.1, 22.5% | 118.2 | |

So on level 18 at 120 the native path went from 3.7 to 2.0 cores and from 51% to 19% of the GPU, 390 MB less memory,
and is now cheaper than the default renderer (2.4 cores, 57%); at 60 it is 1.35 cores against 2.7. The frame rate
is the reader's in every row: level 5 at 120 reaches 120 passes a second (it was 111 with the GS thread beside it)
with 5% of the presents repeated; level 18 stays at about 80 (R3).

**Checks.**
- The live check, on Windows for the first time (`rc_replay` now builds there: `setenv` in `tools/rc_replay/emu.cpp`,
  `--allow-multiple-definition` for MinGW's inline thread_local `vu1_impl::packetSink`): a plain record from boot with
  the GS and VU1 off (`RC_VK_GS=off RC_BOOT_LEVEL=18 RC_FRAME_RECORD=<file> RC_FRAME_RECORD_AT=boot+800
  RC_FRAME_RECORD_DRAWLISTS=1 RC_FRAME_RECORD_REF=off`), then `rc_replay <file> --consumer dlst --quiet`: 800 cycles
  (boot, the load, 681 race cycles), 800 lists equal byte for byte, PASS. `--consumer stats`: 0 odd events (+2 known
  start-up VIF1 FIFO stores). This shows the lists are what the kicks define with the emulated side off; it does not
  compare two runs (the game's timing differs from run to run under host pacing).
- Screenshots (`shot`), all right: the intro movie and logos (uploads-only pictures), the loading screen, the front
  end's main menu and car select (the scripted walk), level 18 demo races.
- `RC_TICK_LOG`: 59.9-60.0 logic ticks a second in every run of the table.
- `[gs-off]` warnings (local-to-host transfer, EE access to VU1 memory): none in any run.

**Not checked / left.** Europe (not built here after the change; nothing version-specific was touched). Split screen,
the Track Editor, a whole championship, the results and podium screens with VU1 off (the two runtime warnings would
name a use of VU1 memory or a GS read-back if a screen had one). The revert when the native renderer fails to start.
F7 by hand with `RC_VK_GS=on` (the pair screenshots use the same read-back). What still runs for nothing: the VU1
thread's VIF1 unpacks (0.02-0.10 of a core) and the GIF thread's front end for PATH2 / PATH3 (under 0.01); the
EE-side copy of each chain into the VU1 thread's job. Dropping those means keeping the VIF1 registers and the CSR
bits on the EE thread instead; not worth it before the reader is faster.

**For R3.** With the GS thread gone the reader thread is the only limit: it is at 0.87-0.99 of a core at 120 (level 5:
8.9 ms a cycle, 541 waits in 1,800 cycles, yet 120 passes a second; level 18: 12.9 ms, about 80 passes). The EE
thread's share is 0.8 ms (level 5) / 1.8 ms (level 18) a cycle and the main thread 0.43-0.50 of a core at 120 (its
pacing spin and the present, 2-3 ms). The process is at 1.6-2.0 cores of this machine's 16 logical processors, so
reader threads have room. The GPU is at 19-24% with the list alone; batch 7 saw the Linux driver fall to its lowest
clock with an idle GPU and K2 rise to 10-16 ms a kick: here K2 rose from 0.59 to 0.91 ms a kick on level 18 at 120
(1.26 on level 5; the list 0.94 / 1.31 ms a frame), far from mattering. The reader's ms a cycle rose slightly at 120
on level 5 once it ran flat out (8.1 -> 8.9).

## Vulkan R3: the reader at 120 (2026-12-09)

RENDERER_PLAN "Restart on Windows", R3. Under `RC_RENDERER=vk RC_VK_PICTURE=native RC_VK_READER=fast` the frame
reader's cycle on level 18 went from 12.1 ms to 5.6 ms (16 logical processors), by threads inside a VIF1 kick; the
draw lists are the strict reader's, byte for byte, as before. The picture, the GL path and the strict reader are
unchanged. Nothing of this runs without `RC_VK_PICTURE=native`.

**Where the time went** (level 18 at 120, one thread, the new `stages` log line): cycle median 11.9 ms, 95th
percentile 15.1; the VIF1 walk 0.9, the VU1 references 6.7 (TRdr 4.5, water 1.1, Env 0.6, skin 0.5), the sink (the
GIF reader: register file, primitive assembly, list emission) 3.4. So two things of about equal weight had to come
off the reader's thread: the track's triangle arithmetic and the GIF side.

**What changed.**
- *Workers for the track's triangles* (`render/vif/fast_pool.h/.cpp`, `FastPool`, threads `rc-shape-N`;
  `render/shape/fast_run.h`, `fast_track.h`, `fast_trdr.cpp`, `fast_env.cpp`, `fast_terdr.cpp`, `fast_simd.h`;
  `render/vif/vif1_reader.cpp`). A channel-1 kick is first decoded whole into a plan (`planData`, `planBytes`,
  `planView`, `planRun`, then `executePlan`): the same VIF walk, but writing an op list and keeping a shadow of VU
  memory and of the registers the track programs load, so that for each TRdr / Env / TERdr run it can predict the 20
  constant quadwords the run will read (`FastConsts`, `predictConsts`) and the views of its input. Workers then
  classify each run's triangles (`classifyFast`: an outcome byte per triangle and nine quadwords for a drawn one, the
  w lanes left out), and the executor replays the ops in order. It uses a worker's result only if the constants it
  holds at that point compare equal (memcmp) to the predicted ones and the input segments are the same; otherwise it
  computes the run itself, as before. Hard, odd and last triangles still go through the lean reference step in
  order. On level 18: about 1,600 tasks a cycle, all taken, none rejected for constants or input.
- *The VIF1 reader beside the GIF reader* (`render/frame/frame_reader.h/.cpp`: `Pipe`, `pipedKick`, `gifPacket`;
  thread `rc-vif`). For the length of one channel-1 kick the VIF1 reader runs on a helper thread and writes events
  (run begin, packet, triangle, end) into a single-writer chunk chain; the reader's thread drains them into the GIF
  reader in the same order. `kickPath1` returns when both are done, so nothing is deferred past the kick and PATH3
  kicks, keyframes and the tap of the strict comparison see the order they always saw.
- *Switches* (`render/live/live_host.cpp`): `RC_VK_READER_PIPE` (0 off, 1 forced; on by default with 3 or more
  logical processors), `RC_VK_READER_WORKERS=<0-8>` (default 3 with 12 or more logical processors, 2 with 8, 1 with
  4, else 0), `RC_TEST_AFFINITY_MASK=<hex>` (test: the process on those processors only). Log: `[vk-native] inside a
  VIF1 kick: ...` once, and with each report `[vk-native] cycles a-b: stages, ms a cycle: ...` (cycle median / 95th /
  99th, VIF walk, references by program, sink, pipeline wait, worker counts; `render/live/live2d.cpp`). `rc_replay
  --consumer lists` takes `--workers <n>` and `--pipe` (`tools/rc_replay/lists.cpp`).

**Figures** (USA, windowed, V-Sync off, demo races from `RC_BOOT_LEVEL`, steady part of a 45 s run; reader ms a cycle;
"95th" is the worst 600-cycle window's; repeated = presents without a new picture; cores from the thread sampler).

| level, rate | before: mean / max | waits | repeated | cores | after: mean / 95th / max | waits | repeated | cores |
|---|---|---|---|---|---|---|---|---|
| 18, 120 | 12.07 / 29.0 | 1185 of 1200 | 34.3% | 1.93 | 5.55 / 6.94 / 8.68 | 0 of 2400 | 0.7 - 1.6% | 3.31 |
| 24, 120 | 11.47 | 1187 of 1200 | 30.8% | | 5.30 / 7.32 / 8.56 | 0 | 2.3% | 3.11 |
| 17, 120 | 8.81 | 1805 of 2400 | 12.4% | | 4.62 / 6.07 / 7.88 | 0 | 0% | 2.33 |
| 5, 120 | 7.19 | 477 of 2400 | 5.1% | | 3.90 / 5.72 / 7.67 | 0 | 0% | 1.99 |
| 18, 60 | 11.18 | 0 | 0% | 1.34 | 5.05 / 5.97 / 6.50 | 0 | 0% | 1.65 |
| 24 / 17 / 5, 60 | 9.99 / 8.72 / 7.23 | 0 | 0% | | 4.99 / 4.20 / 3.80 | 0 | 0% | |
| 1 split, 120 | 7.77 / 13.7 | 382 of 1800 | 7.3% | 1.87 | 3.85 / 6.70 / 9.15 | 0 | 0.2% | 2.50 |
| 18 split, 120 | | | | | 11.27 / 14.52 / 17.6 | 459 of 1200 | 29.7% | 4.76 |

Other heavy levels at 120, after: 6: 4.83 / 6.83 / 7.81, 0%; 8: 3.63 / 5.10 / 7.46, 0%; 12: 5.06 / 6.56 / 7.47, 0%;
9: 6.33 / 9.03 / 12.03, 39 waits of 2400, 4.1%. Passes are 120.0/s wherever waits are 0 (79.8/s on level 18 before).
Level 18 at 120 after, by thread: rc-reader 0.69, main 0.67, rc-vif 0.58, GameThread 0.51, three rc-shape 0.20 each;
stages: VIF walk 1.2 (the plan 1.05), references 3.2 (TRdr 1.4, water 1.2, skin 0.4, Env 0.15), sink 0.6, and 1.3 ms
of the kick's 5.3 is the GIF side waiting for the VIF thread. Screenshots looked at (levels 18 and 24, split screen on level 1) are right; a GL run of level 18 (no `RC_RENDERER`)
starts no reader thread and presents as before.

**Sensitivity** (level 18 at 120). Each half alone is not enough: the second thread without workers 8.62 ms (8%
repeated), 3 workers without it 9.23 (16%). With it: 1 worker 6.94 (7.8%), 2: 6.28 (3.9%), 3: 5.55, 4: 5.25 (0.2%),
6: 5.62; 3 and above are within run-to-run noise. Confined by `RC_TEST_AFFINITY_MASK`: 8 logical processors on 4
cores (0xff, 2 workers) 6.94 ms, 95th 9.7, 46 waits of 2400, 10.7% repeated; 4 processors on 4 cores (0x55, 1
worker) 7.77, 272 waits of 1800, 8.4% (without the threads 13.74, 38%; 0 workers 8.98, 2 workers 8.06); 4 processors
on 2 cores (0x0f) 10.46, 20.9%. So a 4-core machine gets most of the gain but not a clean 120 on level 18.

**Check (e)** on live dumps recorded with the threads on, GS and VU1 off (`RC_FRAME_RECORD_DRAWLISTS=1`):
- USA level 18 at 120, 1,500 cycles from boot: `--consumer dlst` 1,500 of 1,500 lists equal byte for byte, PASS;
  `--consumer lists --from-reset` with `--workers 3 --pipe`, with `--workers 2` and with `--pipe`: each 1,500 lists
  and the six lanes equal after 2,418,423 runs, PASS (2.22 M tasks, none rejected).
- USA level 17 at 120, 1,200 cycles: `dlst` 1,200 of 1,200, PASS; `lists --workers 3 --pipe` PASS (875,469 tasks).
- Europe level 24, two-player split screen, at 120, 1,200 cycles: `dlst` 1,200 of 1,200, PASS; `lists --workers 3
  --pipe` PASS (3,376,805 tasks, none rejected).
A planted fault (`--fault round-x@trdr:900 --workers 3 --pipe`) fails from cycle 900, so the check sees through the
threads.

**R3b, the same day: the plan beside the runs, and the GIF side asleep while it waits.** Asked for: workers for water
and skin, level 18 in split screen under 8.3 ms, better figures on 4 processors, fewer cores spent waiting. What was
done, and what was found instead:
- *The plan is decoded while it is executed* (`render/vif/vif1_reader.h/.cpp`: `kickBegin`, `kickDecode`,
  `kickExecute`, `kickEnd`, `pushOp`; `kick()` is the four in a row). R3 decoded a kick whole into the plan (about
  1 ms on level 18, 1.7 ms in split screen) before any run started and before a worker had a task. The operations are
  now a queue (blocks of 2,048, published one by one), the pool takes tasks as they are added (`FastPool::add`
  publishes, `close` ends; fixed storage, so nothing moves under a worker: 16,384 tasks a kick, beyond that a run
  computes itself), and the decoder may be another thread than the executor: `FrameReader::Options::planThread` 0 the
  VIF thread (R3's order, but the workers start at once), 1 the reader's thread before it reads the events, 2 a third
  thread, `rc-plan`. The reader's members are grouped by the thread that writes them, each group on its own cache
  lines, and the decoder counts into its own counters during a kick; without that the plan took twice as long beside
  the runs (1.9 ms instead of 1.0) as the two threads passed the same lines back and forth.
- *The GIF side sleeps* (`render/frame/frame_reader.cpp`, `Pipe::publish`, `kWakeEvery`): when it has read all that
  is published it spins 64 times, then waits on a condition variable; the VIF thread wakes it every 128 KB of events
  and at the end. It used to spin and yield for the whole wait.
- *Switch*: `RC_VK_READER_PLAN=vif|reader|own` (default `own` with 8 or more logical processors, else `reader`);
  `rc_replay --plan vif|reader|own`. The log's stages line now gives the plan's decoding, the reader's sleeps, and
  the GIF reader's time by kind of event (triangles, packets, scopes; sampled one event in eight).

| level 18 at 120 (16 processors unless said) | R3: mean / 95th / max | repeated | cores | R3b: mean / 95th / max | repeated | cores |
|---|---|---|---|---|---|---|
| one player | 5.55 / 6.94 / 8.68 | 0.7 - 1.6% | 3.31 | 4.76 - 5.32 / 7.3 - 7.8 / 9.1 | 0.5 - 2.0% | 3.26 - 3.47 |
| split screen | 11.27 / 14.52 / 17.6, 459 waits of 1200, 86 passes/s | 29.7% | 4.76 | 9.29 - 9.40 / 12.8 - 13.6 / 16 - 20, 141 - 186 waits of 1800, 100 - 104 passes/s | 16 - 18% | 5.07 |
| 4 processors on 4 cores (0x55) | 7.77 / 10.27 / 13.06, 272 waits of 1800 | 8.4% | 3.20 | 6.2 - 6.5 / 8.0 - 9.8 / 10 - 12, 0 - 23 waits of 2400 | 4.0 - 4.3% | 3.0 |
| 8 processors on 4 cores (0xff) | 6.94 / 9.73 / 11.15, 46 waits | 10.7% | 3.78 | 5.64 / 7.77 / 8.77, 0 waits | 1.9% | 3.30 |
| 4 processors on 2 cores (0x0f) | 10.46 / 12.30 / 13.90, 916 waits of 1200 | 20.9% | 3.32 | 9.05 / 11.80 / 13.78, 786 waits of 1800 | 18.1% | 3.31 |
| at 60 | 5.05 / 5.97 / 6.50 | 0% | 1.65 | 4.32 / 5.37 / 5.81 | 0% | 1.38 |

Other levels at 120, R3b (mean / 95th / max, repeated): 24: 4.80 / 6.97 / 9.09, 1.5%; 17: 4.17 / 5.79 / 7.92, 0%;
5: 3.86 / 5.55 / 7.36, 0%; 6: 4.74 / 7.02 / 8.08, 0.1%; 8: 3.04 / 4.36 / 6.77, 0%; 12: 4.35 / 6.35 / 7.66, 0%;
9: 5.97 / 9.15 / 11.67, 0 waits (39 before), 4.5%; level 1 in split screen 3.45 / 6.44 / 8.52, 0.2%. The plan's
thread on level 18: `own` 4.76, `reader` 5.30, `vif` 5.63; in split screen 9.3, 10.5, 11.0; on 4 processors the three
are within noise of one another (6.1 - 6.2). Workers 2 / 3 / 4: 5.06 / 4.8 - 5.3 / 5.15. By thread on level 18:
main 0.66, rc-reader 0.60 (0.69 in R3, with the spinning), GameThread 0.56, rc-vif 0.53, three rc-shape 0.22,
rc-plan 0.19: the cores at 120 are R3's, because the plan's thread takes what the reader's thread gave up; at 60 they
are 1.38 against 1.65.

Check (e) with R3b: `lists --from-reset --workers 3 --pipe --plan own` and `--workers 1 --pipe --plan reader` on the
three dumps above (USA 18, USA 17, Europe 24 split): every list equal, PASS, six times; `--workers 3` without
`--pipe` and `--workers 3 --pipe` (plan on the VIF thread) on USA 18: PASS; the planted fault `round-x@trdr:900` with
`--plan own` fails from cycle 900; a new live dump with the three threads and three workers (USA level 18, split
screen, 120, 1,200 cycles): `dlst` 1,200 of 1,200 equal, PASS. A GL run of level 18 starts none of this.

**What R3b found about water, skin and split screen** (the stages line, level 18 in split screen, ms a kick):
- The VIF thread: the runs 6.2 (TRdr 2.9, water 2.2, skin 0.7, Env 0.3), its queue writes 1.2, the rest 0.4: 7.7.
- The reader's thread, which R3 took for nearly idle: the GIF reader's triangles 4.4 and packets 3.4: 7.7, then
  0.9 a cycle outside the kick. R3's "sink 0.6" was only the VIF thread's cost of writing an event; reading them into
  the list costs about 110 ns a triangle and 340 ns a packet whichever thread it is on (3.4 ms on one thread in R3's
  first measurement). A prefetch of the workers' quadwords a few events ahead changed nothing: it is work, not cache
  misses.
- So in split screen both threads are at 7.7 ms and neither waits for the other (the reader's thread waits 0.9 ms a
  kick, 0.45 on level 18 with one player). Taking water and skin off the VIF thread would not shorten the kick by
  itself; the GIF reader would have to come down as well. That is why they were not done here.
- Water cannot be a worker's task the way the track is. The track's task is a pure function of the run's input and
  twenty constant quadwords. A water run is the lean reference whole: three passes a triangle that rewrite the input
  in VU memory, packets from VU memory between them, registers left that the next run's packets carry (VF25.w,
  VF26.w, VF29.w), and the 31 runs (62 in split screen) come in one chain near the kick's end with 70 track runs
  after it that read what it leaves. Run ahead on another thread, its result could only be used if every register
  lane and quadword it read had been predicted, and nothing predicts what the earlier runs' hard triangles left. What
  would work is a fast path for water in the track's manner (a pass is the track's step without the tint; the
  classification of the three passes is then a worker's task and the run replays it): a piece of work the size of
  P2 step 9's batch 4, with its own planted faults.
- Of TRdr's 2.9 ms on the VIF thread about half is the hard triangles' steps (1,080 a kick in split screen at about
  1.5 us), which are the lean reference's and have the same dependence.

**Left.**
- Level 18 in split screen is at 9.3 ms (100 passes/s, 17% repeated), not 8.3. It needs both: water as a fast path
  with workers (and skin's triangles to workers, which is the track's scheme with sixteen quadwords and the bones),
  about 2.5 ms of the VIF thread's 7.7; and the GIF reader's 7.7 down by as much, for which nothing is designed yet
  (the candidates: the workers hand over the three vertices in the list's own form with their bounds, so the reader's
  thread only tests the scissor and appends; a second GIF-side thread is not possible as the reader is written, since
  the register file and the list are one sequence).
- Single cycles above 8.3 ms still repeat 0.5 - 2% of the pictures on levels 18 and 24 and 4.5% on level 9 (water
  1.8 ms and skin 0.9 ms a kick there, all on the VIF thread).
- A machine with 4 processors holds 120 passes/s on level 18 now but repeats 4% of the pictures; with 2 cores it
  does not hold it.
- 3.3 cores at 120 on level 18, as in R3 (1.9 before R3).
- Not run with the threads: the Track Editor and the less common screens (boot, loading and races are in the dumps).

## Vulkan R4: picture features (2026-12-09)

RENDERER_PLAN "Restart on Windows", R4. Under `RC_RENDERER=vk RC_VK_PICTURE=native` the native picture now has the GL
path's picture features: it is drawn at the picture's size in the window (the *enhanced* picture, the default), with
the overscan crop (no black border) and 4:3 movies, the Anti-aliasing setting (off, FXAA, 2x, 4x) and the two texture
filter settings (HUD: Original / Sharp / Nearest; world: Original / Nearest / Aniso 2x - 16x). The exact picture (640 x
240, 256 in Europe, the software GS's pixels) is still there, `RC_VK_RESOLUTION=native`, with its shaders and
pipelines untouched (the generated SPIR-V of `gs2d.vert`, `gs2d.frag` and its read and probe builds is byte for byte
what it was). The reader is not touched: the draw lists are the same in both modes, and check (e) passes as before.
The GL path is unchanged.

**How the enhanced picture is drawn** (`render/gs2d/gs2d_vk.h/.cpp`, `Gs2dVk::Options::scaled`, `setScale`).
- The same draw lists, the same records. The targets are `ceil(640 * sx)` by `ceil(256 * sy)` host pixels; a GS
  coordinate x lands on host `x * scale + 0.5` (the GL path's convention: a GS pixel edge x is the host pixel edge
  `ceil(x * scale)`), scissors and clears by the same rule. The scale per axis is the GL path's: the picture's size in
  the window (its rectangle plus the overscan crop: `ps2_host_display::layoutPicture`, now declared in
  `ps2_display_options.h` with `publishLayout` and `overscanCropFraction`) times the anti-aliasing factor (1, 1.41421
  for 2x, 2 for 4x) over 640 x the version's lines, at least 1. `PS2X_GS_HW_TARGET=<w>x<h>` asks for another size as
  on GL; `PS2X_GS_HW_SCALE` is not read. A new size is taken after three frames asking for it; the old targets'
  pictures are resampled into the new ones (bilinear) and depth is cleared (`Presenter::applyRequest`,
  `render/live/live2d.cpp`). A 4:3 movie or startup screen changes the layout, so the targets are made again there
  (the log's `[vk-native] render scale ...` lines).
- Separate shader builds (`-DGS2D_SCALED`: `gs2d_scaled_vert`, `gs2d_scaled_frag`, `gs2d_scaled_read_frag`). The vertex
  shader places the vertex in the target (the viewport is the target, the GPU clips: the exact build's 8192-pixel
  viewport would pass the device's limit at these scales) and hands the fragment shader the barycentric weights; the
  fragment shader takes the GPU's coverage and those weights in place of the edge functions in doubles, and everything
  after them (colour, STQ, texel fetch and bilinear by hand, texture function, alpha test, blend terms) is the exact
  build's arithmetic. No double is left in the scaled build.
- *Depth is the GPU's.* The vertex shader gives the vertex Z over 2^24 as the position's depth and the fragment
  shader writes no depth, so hidden pixels are rejected before the shader runs. A triangle reaching the near plane has
  a vertex Z far beyond 24 bits, which the software GS interpolates as it is and saturates per pixel: the pipelines of
  the scaled build clamp depth instead of clipping (`RhiPipelineDesc.depthClamp`, a local addition to the vendored
  RHI, `third_party/ico_rhi/VENDORED.md`). Without it (first try: the vertex Z limited to 24 bits) the road next to
  the camera lost the depth test to what lies under it. This was the large cost: with the depth written by the
  fragment shader, level 18 took 3.2 ms of GPU a frame at 1724 x 790, 5.4 ms at 1080p and could not hold 120 from
  1440p (the presenter fell behind and showed 3 - 6 pictures a second); with the GPU's depth 1.4, 1.7 and 2.3 ms.
- *Blend is fixed function* in the enhanced picture (`Presenter::create`: `kBlendAuto` becomes `kBlendFixed` when
  scaled). The exact blend's barriers go by the GS pixels a primitive may touch; at a larger size neighbouring
  triangles share those, and the first run had 2,100 barriers and 48 ms of GPU a frame. Fixed function is within a
  level a layer of the GS's rule (divergence D-2D-1), which an enhanced picture does not promise anyway.
  `RC_VK_BLEND=read` keeps the read (for comparisons; slow).
- Lines and points: each GS pixel of one is drawn as its cell's rectangle (two flat triangles), so they keep their GS
  width at any size. None of the scenes run draws any (the `Gs2dVk: ... line pixels` log line), so this is by
  construction, not looked at. Uploads (IMAGE_BLIT, the movies and loading pictures) are drawn as a bilinear picture
  into the rectangle's host pixels (`gs2d_blit.vert/.frag`); the exact picture keeps the copy.
- The filters (record word 40 bits 8 - 14, set in `build()` per triangle; the GL path's functions ported into
  `gs2d.frag`): the overlay is known by the Q marker 0x3F800001 on its vertices as on GL; Sharp is sharp bilinear,
  Nearest turns the record's bilinear bit off, Aniso is footprint sampling with up to 2 - 16 bilinear taps.

**How it reaches the window** (`platform/vk_host.cpp` `drawNative`, `platform/present_native.frag`). The layout is the
raylib loop's (the aspect setting's rectangle in whole pixels, 4:3 while `setKeepFourThree` is on, the overscan crop
taken off each side), published as the render request each frame. The shader has four modes, the log's `[vk-host]
native picture ... shown ...` line saying which: *one to one* (the picture has the size asked for: each window pixel
fetches its own), *one to one with FXAA* (the GL path's FXAA, ported), *supersampling resolve* (2x and 4x: the
area-weighted mean of the pixels under each window pixel, in linear light, as GL's), and *scaled* (bilinear with the
crop as a fraction: the exact picture, a picture from before a resize, a `PS2X_GS_HW_TARGET` size). The exact picture
is now cropped like the enhanced one (it had the PS2's black border before; `RC_OVERSCAN=0` shows it). The emulated
GS picture (F7, `RC_VK_PICTURE` unset) keeps the old pass.

**Measured** (level 18 single player at 120, 1680 x 720 window, V-Sync and VRR off, RTX 2070 SUPER, 16 logical
processors; reader = ms a cycle mean / worst-window 95th percentile; GPU = the presenter's ms a frame with lists, the
two last 600-frame windows; the window's pass in ms; before = the build before R4, exact picture):

| | targets | reader | GPU a frame | window's pass | repeated |
|---|---|---|---|---|---|
| before R4 (exact) | 640x256 | 4.85 / 6.57 | 0.97 - 1.63 | (not timed) | 0.3% |
| exact (`RC_VK_RESOLUTION=native`) | 640x256 | 4.93 / 6.86 | 1.25 - 1.34 | 0.03 | 0.9% |
| enhanced, AA off | 1724x790 | 4.91 / 6.67 | 1.32 - 1.59 | 0.03 | 0.5% |
| FXAA | 1724x790 | 4.92 / 6.63 | 1.36 - 1.58 | 0.14 - 0.15 | 0.1% |
| 2x | 2439x1117 | 4.95 / 6.83 | 1.98 - 2.10 | 0.16 | 0.5% |
| 4x | 3448x1579 | 5.03 / 7.36 | 3.55 - 3.89 | 0.10 - 0.15 | 1.6% |
| `PS2X_GS_HW_TARGET=1920x1080` | 1920x1152 | 4.67 / 6.34 | 1.56 - 1.81 | 0.05 | 0.1% |
| 2560x1440 | 2560x1536 | 4.76 / 6.47 | 2.28 | 0.04 | 0.4% |
| 3840x2160 | 3840x2304 | 4.68 / 6.47 | 3.22 - 3.83 | 0.05 | 0.2% |
| HUD Sharp | 1724x790 | 4.86 / 6.73 | 1.25 - 1.49 | 0.03 | 0.6% |
| HUD Nearest + world Nearest | 1724x790 | 4.71 / 6.26 | 1.13 - 1.48 | 0.03 | 0.2% |
| world Aniso 4x | 1724x790 | 4.86 / 6.50 | 1.40 - 1.58 | 0.03 | 0.5% |
| world Aniso 16x | 1724x790 | 4.70 / 6.42 | 2.34 - 2.42 | 0.03 | 0.2% |

120 passes a second and no reader wait at a cycle close in every row; the reader's time does not depend on the
picture (it never sees the scale). Other scenes, enhanced, AA off: level 24 reader 4.88, GPU 1.7; split screen on
level 1 3.35, 0.85 - 0.98; the front end 2.45, 1.9 - 2.0; Europe level 24 4.59, 1.5 - 1.7 (targets 1722x738 for 640 x
256). The GL path on level 18 in the same window: the system's GPU load 85% (25 - 50% here), GS thread a full core.
No validation error, no failed list in any run.

**Checks.** Check (e): `rc_replay --consumer lists --from-reset --workers 3 --pipe --plan own` on the four R3 dumps
(USA 18, USA 17, Europe 24 split, USA 18 split): PASS; `--consumer dlst` on USA 18: PASS. A new live dump recorded
with this build and the enhanced picture on (USA level 18 at 120, Anti-aliasing 4x, Aniso 16x, 1,200 cycles): `dlst`
1,200 of 1,200 equal byte for byte, PASS; `lists --workers 3 --pipe --plan own`: PASS. The same lists drawn exact and at twice the size (`rc_replay
--consumer live2d` with `RC_REPLAY_SCALE=2`, `RC_REPLAY_SCALE_DIR`; level 18 split-screen dump, 20 cycles): the
enhanced picture averaged down 2 x 2 against the exact one differs by 3 - 6 levels on average (edges and texture
detail), 0.03 - 0.26% of the pixels by more than 96, and the figures are the same with the fragment shader's depth
and with the GPU's. Screenshots looked at: levels 18 and 24, the main menu, the intro movie and loading screen (4:3,
bars at the sides), split screen, Europe level 24, each AA mode, each filter (crops side by side), the exact picture.

**Found, not R4's.** In split screen on level 18 the native picture shows horizontal streaks from some triangles next
to the camera, in the exact picture as in the enhanced one (the same dump drawn both ways shows them in the same
places), and the GL path's picture of the same level does not. The lists are the strict reader's, so the question is
what the two renderers do with those triangles' coordinates; not looked into.

**Left.**
- *Sub-pixel positions.* RENDERER_PLAN P3 wants the VU1 references to hand over float positions before the GS's
  1/16-pixel rounding. Not done: the records and the vertex shader are ready for it (`kPrimFloatPos`, flags bit 12),
  but the positions would have to travel from the fast paths and the workers through the GIF reader beside the lists
  (which must stay byte for byte the strict reader's). As it is the enhanced picture has the GL path's precision: 1/16
  of a PS2 pixel, 3/16 of a window pixel at 720 lines, 9/16 at 2160.
- *A GPU that cannot draw a list in 8.3 ms.* The presenter draws every list published, so past that point it falls
  behind and the pictures shown drop to a few a second instead of the frame rate falling gently (seen here only
  before the depth change). Skipping lists is not safe in general (uploads, pictures kept between cycles).
- Lines and points in the enhanced picture are not exercised by any scene run. Fullscreen and a window being
  resized by hand were not run under R4 (the 4:3 / wide changes at the startup screens and movies go through the same
  resampling). `RC_OVERSCAN=0` was: the PS2's border is back, the picture one to one at 1680 x 720.

## Vulkan: near-camera streaks (2026-12-10)

Two separate faults of the native Vulkan picture (`RC_RENDERER=vk RC_VK_PICTURE=native`), each with its own cause.

**A. Pale gaps in far ground, camera low (single player; the enhanced picture only).** Seen at the start grid of
level 3 (USA, `RC_BOOT_LEVEL=3 RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1`): pale horizontal slivers where the ground runs
away from the camera at a grazing angle, with a far light's glow showing through. Cause: the reader's
`cullOffscreen` early exit (`Gif2dReader::primitive`) leaves a triangle out of the list when its bounds hold none of
the GS's sample points (integer pixel centres). That is the software GS's own rule and right for the exact picture, but
far ground seen edge-on is rows of strips 0.4 to 1 GS pixel tall, and the enhanced picture's host pixels sample between
the GS's points. R4 widened `Gs2dVk`'s own box for this (`grow`) but the reader had already dropped the triangle. In a
3x replay every host row at an integer GS y matched the exact picture and the two rows between showed the glow.
Fix: `Gif2dReader::Options::cullKeepsSubpixel` (the box one GS pixel wider to the left and up, as `Gs2dVk`'s), set by
the live reader when the picture is the enhanced one (`Reader`'s new last argument; `live_host.cpp`) and by
`rc_replay --consumer live2d` under `RC_REPLAY_SCALE`. The exact picture (`RC_VK_RESOLUTION=native`) and its lists are
unchanged. Cost: the enhanced picture's lists hold about 20 to 40% more triangles (level 18 split screen: GPU 0.97 to
1.31 ms a frame).
- Not vertex snapping: the lists' X, Y and Z are the VU1 programs' own (check (e) equal byte for byte; the exact
  picture equal to the emulated GS's on every pixel of the cycles compared), and the GL path draws the same snapped
  positions for everything but the track. The grid did matter, as the cull's rounding of the bounds to it.
- What is left at that spot is the game's own: the ground triangles under the far cars are drawn only by the shadow
  pass (blended, after the glow), so a thin tan line shows there on the GL path and in the exact picture too.
- A dump recorded with the enhanced picture now needs `RC_REPLAY_SUBPIXEL=1` for `rc_replay --consumer dlst` (and
  `lists` takes it too); without it dlst reports the extra triangles as differences. Dumps recorded before this change,
  and dumps of the exact picture, are checked as before.

**B. Full-width streaks flashing in side-by-side split screen (exact and enhanced; before R4 too).** The VU1 shape
programs send a triangle to their clipper only when a corner is further than a limit from the view centre (the w
beside the centre in the packet: 1980, `Rdr_VUShape` 2046), which keeps the GS's 12.4 coordinates inside 0 to 4096 for
a centre at 2048. The port's side-by-side halves put the x centre at 2048 -/+ 160 (`rc::split::centreX`) and kept the
limit, so corners between the two went out unclipped at a GS x below 0 or above 4096. The GS keeps 16 bits: the corner
lands 4,096 pixels away and the triangle crosses the whole half as a thin streak, with the real one missing. The
emulated VU1 and software GS draw the same streaks (`rc_replay --consumer emu` on a split-screen dump, cycle 240: raw
X 0xfffffff3 beside 0x1e2; picture equal to the native exact one on all 153,600 pixels), so this was the game's
geometry, not the renderer. Fix: `rc::split::clipLimit` lowers the limit by the same 160 for a half drawn side by side
(`writeShapeCamera`, `Rdr_VUShape`, the skin packet in `shape.cpp`; `RdrPolyInitCamera` in `rdr.cpp`). Nothing changes
outside side-by-side split screen. The reader now counts such vertices (`path1VerticesBeyond16`; the
`[vk-native] PATH1 triangle vertices ... outside the GS's 16 bits` line at exit, and in `lists` / `live2d`): 120,039 and
121,148 in the two old split-screen dumps, 0 in every single-player dump and 0 in split screen after the fix.

Check (e) after both: `lists --from-reset --workers 3 --pipe --plan own` PASS (every list equal byte for byte) and
`dlst` PASS on the five earlier dumps (r3-rec-17, r3-rec-18, r3c-rec-s18, r3-rec-eu24s, r4-rec-18), on two level 3
dumps recorded before fix A, and on new dumps of level 18 split screen (fix B) and the level 3 start (both fixes;
dlst and lists with `RC_REPLAY_SUBPIXEL=1`, and dlst FAILs without it as it should: 584 / 617 commands in a cycle).

## Vulkan: the screens before default (2026-12-10)

Phase 0 of TRUE_NATIVE_PLAN.md: the screens the native Vulkan picture had never been run on
(`RC_RENDERER=vk RC_VK_PICTURE=native RC_VK_READER=fast`, the enhanced picture), each run on GL as the reference, USA
throughout and Europe as a spot check. Driven by virtual pads only, 1680 x 720 window, 21:9, `PS2X_VRR=0
PS2X_VSYNC=off`. Every Vulkan run ended with 0 validation errors, 0 failed lists, 0 guarded VIF1 kicks and 0 PATH1
vertices beyond the GS's 16 bits; no crash or hang that GL does not share.

| Screen | Vulkan | GL |
| --- | --- | --- |
| Track Editor: build, "Track is complete", test race to results, save, load | right (after the line fix below) | right |
| Championship (Bronze Cup, 6 races): results, rankings after each race | right; 225,500 lists, 0 failed | right |
| After the cup's last race | castle camera over empty pedestals, then the front end with no menu (see below) | the same |
| Single race results ("Press X to continue", position table) | right | right |
| Time trial ("Trials from the Crypt", target time, laps 1-3) | right (the game has no ghost) | the same |
| Pause menu; Display and Graphics changed mid-race (AA Off/FXAA/2x/4x, HUD filter, texture filter to Aniso 16x, aspect 21:9 -> 16:10 -> 16:9 -> 4:3 and back) | all live; render scale follows (`render scale ... window changed, targets resampled`) | all live |
| Memory card: Save Game, overwrite prompt, "Save successful", Load Game | right | right |
| Credits | right | right |
| Boot movies (Acclaim logos, intro), loading screen, main menu | right | right |
| Attract-mode demo (idle at the main menu) | right (the demo's level is random) | right |
| Two players, side by side and over-under, to the results | right; level 1 split GPU 1.2 - 1.6 ms a frame | right |
| Europe: language select, main menu, Track Editor race; level 18 split screen | right | right |

**Fixed: GS lines in the enhanced picture were staircases.** The Track Editor's grid (untextured GS lines) was drawn as
a run of GS-pixel cells scaled up, so slanted lines were thin, broken staircases beside GL's smooth ones. `Gs2dVk`
(`render/gs2d/gs2d_vk.cpp`, `kOpScreenPrims`) now draws an untextured line in the enhanced picture as GL does
(`gs_hw_backend.cpp`): a quad one GS pixel wide from the centre of its first pixel to the centre of its last, half a
pixel longer at each end, with the end points' colours and Z (the last one's when flat). The exact picture and the
lists are unchanged, so check (e) is not affected: re-run on r3-rec-18, `dlst` PASS (1500 / 1500 equal byte for byte)
and `lists --from-reset --workers 3 --pipe --plan own` PASS. Textured lines keep the cell path. Europe rebuilt and
its editor grid checked against GL.

**Not the renderer, both paths: no menu after the cup.** After the Bronze Cup's last race the autopilot finished 4th
(Vulkan) and 5th (GL); the castle camera showed the position over empty pedestals, then the front end sat at the trophy
stand with no menu for over six minutes while X was pressed every 5 s. GL does the same, so it is the game or the port
(a camera path or front-end state that does not end when the player is off the podium), not the picture. The podium
with cars (a top-3 finish) was not reached: the autopilot does not win. (Fixed: "Cup end off the podium", 161ea62 on
main, 91e7ff8 on the release branch, shipped in v0.4.0.)

Not covered: the podium with cars (the game has no time-trial ghost; 0.5 stage 1, item 5), the Europe championship.
Screenshots and logs: scratchpad `b8/vd-*` (runs) and `b8/vd/*.png` (montages).

## Vulkan as the default (2026-12-10)

The native Vulkan picture is the default renderer: a run with nothing set is what `RC_RENDERER=vk
RC_VK_PICTURE=native RC_VK_READER=fast` was (the enhanced picture at the window's size, the GS and VU1 off). OpenGL
(the emulated GS, raylib window) stays as the fallback and the reference.

**Choosing the renderer.** `RC_RENDERER=vk|gs` for a run, else settings.ini's `renderer=vulkan|opengl`
(then Game Options > Display > Graphics..., since 2026-12-17 Game Options > Graphics, "Renderer (next start)": Vulkan / OpenGL; `gl` is read as `opengl`), else
Vulkan. An unknown `RC_RENDERER` value is ignored. The choice is made by the static installer in `platform/vk_host.cpp`
(before `main`); the settings file is read first (`rc_settings.cpp` runs at constructor priority 101) and hands its
value over in `ps2_host_platform::g_rendererSetting` (-1 when the file has no `renderer=` line). The log says which
and why: `[settings] renderer: vulkan (no renderer= line: the default)` and `[vk-host] renderer: Vulkan (the default;
settings.ini has no renderer= line)`, or `(settings.ini renderer=opengl)`, `(RC_RENDERER=gs)`. Only the menu writes
the key; an env var never does. A settings file from before this change has no `renderer=` line and gets Vulkan; it is
written with the line the next time a setting changes.

Not named by `RC_RENDERER`, Vulkan means the full native picture: `live::installFromEnvironment(true)` takes
`RC_VK_PICTURE` and `RC_VK_READER` as native and fast when they are unset (they can still be set, e.g.
`RC_VK_PICTURE=gs`). `RC_RENDERER=vk` keeps the old defaults (the emulated GS picture in the Vulkan window, the strict
reader), so test scripts written before today mean what they meant.

**Falling back to OpenGL.** When the renderer was not named by `RC_RENDERER=vk` and Vulkan cannot start, `open()`
takes down what it made (live GPU objects, the RHI, the window, SDL), takes the frame reader off the capture
(`live::uninstall`), gives the emulated GS and VU1 back (`gsoff::revert`) and withdraws the host
(`install(nullptr)`); `PS2Runtime::initialize` sees the hooks gone and opens the raylib window as on any GL run. The
cases: SDL video init, the Vulkan window (`SDL_CreateWindow` with `SDL_WINDOW_VULKAN`: no loader or no driver),
`rhi_init` (instance, device or swapchain), and the native renderer's GPU objects. The log line:
`[vk-host] Vulkan could not start (<why>): this run falls back to OpenGL (the emulated GS); settings.ini is unchanged,
so the next start tries Vulkan again`. With `RC_RENDERER=vk` a failure stays a failure, as before (a test asked for
Vulkan). `RC_VK_TEST_FAIL=init` fakes the `rhi_init` failure, `=native` the native renderer's (after the device is
made, to test the take-down).

**The slow-GPU guard** (`platform/gpu_guard.h`, used by `vk_host.cpp`'s present). Without it a GPU that cannot draw a
list in the frame time falls behind: the mailbox fills, the presenter merges up to 16 lists into one frame, that frame
takes longer still, and the picture drops to a few frames a second until the scene gets lighter (measured below). The
guard reads the presenter's GPU timestamps (`Live2dPresenter::lastGpuSample()`: the lists' time and the window pass,
read after the frame's fence) and takes the cost of one frame as the lists' time divided by the lists drawn plus the
window pass, against the budget 1000 / the host loop's frame rate (8.33 ms at 120, `targetFrameRate()`). It steps
down one level when 60% of a window of frames (48 frames, or at least 6 spanning 0.5 s, so a GPU at a few frames a
second still acts within a second) are over 90% of the budget, two levels when the median is over twice the budget;
after a step it waits 36 frames (or 6 frames and 0.25 s) before judging again. It steps back up one level when the
90th percentile has stayed under 40% of the budget for 10 s; a step down within 30 s of a step up doubles that wait
(to 320 s at most), so a scene on the edge does not see-saw. The levels: the anti-aliasing setting, then lower ones
(4x, 2x, FXAA, off), then the render scale 0.75 and 0.5 of the window's picture (the targets drawn smaller and shown
scaled with bilinear filtering). The player's anti-aliasing is the ceiling, the guard never writes settings.ini, and
changing a Graphics setting resets it. Only the enhanced native picture is guarded: the exact picture
(`RC_VK_RESOLUTION=native`, with its no-border crop) is unchanged, as is a GPU without timestamp queries. Each step is
logged with its time, the median, the 90th percentile and the reason (`[vk-guard] 5.8 s: GPU over budget: 10.22 ms a
frame ...: anti-aliasing 4x, render scale 1.00 -> anti-aliasing 2x, render scale 1.00 (the settings are
unchanged; back up after 10 s with room)`), and the run ends with `[vk-guard] n steps down, m up; at exit ...`.
`RC_VK_GPU_GUARD=0` turns it off. `RC_VK_GPU_GUARD_TEST_SLOW=<ms>` plays a slower GPU: each frame costs that many ms
more for each list per million target pixels, both counted in the samples and waited for in the present (a sleep), so
it scales with anti-aliasing and render scale as a real GPU's fill cost does. (A first fake multiplied the measured
time instead; the real GPU clocks down when the frame rate collapses, the measured time grows, and the fake spiralled
to scale 0.5 on its own. The pixel model does not feed back.)

**Tests** (USA unless said, 1680 x 720 window, 21:9, race_fps 120, `PS2X_VRR=0 PS2X_VSYNC=off`, scratch APPDATA and
LOCALAPPDATA, virtual pads; runs in scratchpad `b8/vdef-*`). Every Vulkan run: 0 validation errors, 0 failed lists.
- No settings file, nothing set (`vdef-fresh`, level 18 at 120 by `PS2X_REFRESH_HZ=120`): the default lines above,
  the native picture one to one, the guard on and no step; race screenshots right.
- `renderer=opengl` in the file (`vdef-gl-ini`) and `RC_RENDERER=gs` with an old file (`vdef-gs-env`, level 24): the
  GL window (`[present] DXGI flip model ... OpenGL picture`), settings unchanged.
- `RC_VK_TEST_FAIL=init` (`vdef-fail-init`), `=native` (`vdef-fail-native`) and a real failure,
  `VK_LOADER_DRIVERS_SELECT=*no_such_driver*` (`vdef-fail-loader`: SDL reports "Installed Vulkan doesn't implement
  VK_KHR_surface"): the fallback line, "the emulated GS is on again", the GL window, the race runs to the end; the
  settings file unchanged.
- The menu round trip through the virtual pad (`vdef-menu1` -> `menu2` -> `menu3`, an old file): START, Game Options,
  Display, Graphics..., Renderer right: `renderer=opengl` saved; the next start is GL (`settings.ini
  renderer=opengl`); there Renderer left: `renderer=vulkan` saved; the next start is Vulkan.
- Europe (build-eu) with no settings file (`vdef-eu-def`, level 24): Vulkan, the native picture one to one, the
  guard on and no step, 60 fps (a fresh player's race_fps), race screenshot right.
- Fake slow GPU: 4x and Aniso 16x on level 18. `RC_VK_GPU_GUARD_TEST_SLOW=2.5` (`vdef-guard-slow-2.5`):
  4x -> 2x at 0.9 s (loading), -> FXAA at 6.0 s (the race start), -> off at 14.5 s, -> scale 0.75 at 17.6 s, then
  120 for the rest of the race. `=6` (`vdef-guard-slow-6`): 4x -> FXAA at 0.9 s (two steps: median over twice the
  budget), -> off 6.0 s, -> scale 0.75 9.0 s, -> 0.5 14.2 s, back up to 0.75 at 46.8 s and down again at 60.7 s
  (the next wait for a step up doubled to 20 s), 120 in between. In both, from the race start until the last step the
  window showed 4 - 7 pictures a second (the backlog of merged lists drains slowly): the guard ends a stall within
  10 - 15 s instead of 30 s and more, it does not prevent the first one.
- The real GPU (RTX 2070 SUPER), targets 3448 x 1579 at 4x: with 4x and Aniso 16x the guard steps to 2x at the race
  start, 5.7 - 6.1 s in, on level 18 (median 10.22 ms; `vdef-guard-fast18`), level 18 split screen (11.60 ms;
  `vdef-guard-fast18s`) and level 24 (10.39 ms; `vdef-guard-fast24`), then holds 120. With the guard off
  (`vdef-noguard-18`, `vdef-noguard-24`) the same starts fall to 6 - 16 presents a second for 30 - 37 s (GPU 40 - 150
  ms a frame with 10 - 16 merged lists) before reaching 120: that setting is over the budget on this card, the guard
  is right to step. 4x without the anisotropic filter on level 18 (`vdef-g4x-18`) and 2x with Aniso 16x
  (`vdef-g2xa-18`) never step; 4x alone on level 24 (`vdef-g4x-24`) stepped to 2x at 15.5 s (median 8.30 ms) and
  back to 4x at 53.7 s.
- Check (e) on r3-rec-18 after the change: `rc_replay --consumer dlst` PASS (1500 / 1500 DLST chunks equal byte for byte) and
  `--consumer lists --from-reset --workers 3 --pipe --plan own` PASS (1500 lists equal); rc_replay rebuilt.

Left open: the presenter's catch-up (it draws every list a backlog holds, so a falling-behind GPU gets further behind;
the guard avoids it rather than fixing it; since fixed, see "The presenter drops stale lists"); after a step down at a race start the guard steps back up only with 10 s
under 40% of the budget, so 4x + Aniso 16x on this card usually stays at 2x for the race; a fresh player's race_fps is
60, not the screen's rate.

## Vulkan: the presenter drops stale lists (2026-12-10)

The presenter (`render/live/live2d.cpp`, `Presenter::record`) used to draw every list a backlog held, so a GPU that fell
behind fell further behind: at the level 18 race start with 4x + Aniso 16x it showed 4 - 16 pictures a second for
10 - 20 s. It now skips lists that a newer one has wholly redrawn.

- How a list is judged (`dropSuperseded` / `analyse`): for each of the two colour targets (FBP 0x0, 0x50) and the shared
  depth (ZBP 0xa0) the presenter works out the box a list writes, the box it reads or writes, and how it first touches
  the target: not at all, a covering overwrite (an opaque no-blend CLEAR or sprite with the colour or depth mask fully on,
  or a frame upload), or anything else. Draw boxes are the vertex bounds +-2 px cut by the scissor; the scissor alone made
  70% of lists look like they wrote rows 253-255. A list is dropped when, for every target it writes, the next list that
  touches that target starts with an overwrite holding everything it wrote. A list that a later one reads (render to
  texture, half of a split screen, a blend over the old picture) is never dropped. A dropped list's TEXTURE commands are
  still applied, so texture uploads carry on.
- Dropping alone left two lists a frame (the newest and the other buffer's last one, which the newest does not touch), and
  the guard then saw each list's cost inside the budget and stayed at 45 - 60 pictures a second. So the list before the
  newest is held back a frame when its target is not the one shown, nothing later in the frame touches it, it and the
  newest are self-contained, no later list uploads a texture, and it was not held back already. Next frame it goes first
  and the new list's clear normally drops it; if it has to be drawn and its depth writes would be read, the previous
  newest list is drawn again after it, which gives the exact same picture.
- `RC_VK_DROP_STALE=0` draws every list as before. The exit line counts them: "N lists dropped (... M held back a frame,
  K of them with the list after drawn again; F frames had more than one list ...)", and the periodic presenter line has
  dropped / held back. The guard (`platform/gpu_guard.h`) still sees the cost of one list; its lists count is lists drawn.
- rc_replay draws every list as before. `RC_REPLAY_BATCH=<n>` draws n lists a frame (a backlog), `RC_REPLAY_DROP=1` turns
  the dropping on, `RC_REPLAY_DROP=2` is a test that never drops a held-back list and always draws the list after it again.
  On r3-rec-18 (`live2d`, fast reader, a picture every 12 cycles, 125 pictures) against batch 1: batch 12 without dropping,
  batch 4 / 12 at scale 2 with dropping (1017 / 1328 dropped, 271 / 90 held back), batch 3 exact (856 dropped, 359 held
  back) and the forced test (batch 4, 150 held back and all 150 drawn with the list after again) are all identical byte for byte.

Measured (USA, level 18 demo from boot, 4x + Aniso 16x, 1680 x 720 at 120, RTX 2070 SUPER; `pb-*` runs in the b8 scratch
folder; "under 100" counts seconds after the first 4 s with fewer than 100 presents, including the 4 s level reload at 60):

| Run | Before (every list) | After |
| --- | --- | --- |
| Fake slow GPU x2.5 | first race start 4 - 15/s for 5 - 23 s, back to 120 at 29 s; 36 s under 100, 32.7/s in them; GPU largest 110 ms | worst second 49/s, mostly 55 - 120; 27 s under 100, 71.6/s in them; GPU largest 9.9 ms; 975 dropped, 820 held back |
| Fake slow GPU x6 | 4 - 5/s for 6 - 10 s, again 9 - 32/s at 15 - 18 s; 28 s under 100, 31.8/s; GPU largest 76 ms | worst second 41/s, mostly 60 - 120; 39 s under 100, 73.1/s; 1364 dropped, 1103 held back |
| Guard off | 7 - 24/s at 5 - 13 s, 10 - 29/s at 17 - 19 s, 6 - 11/s at 38 - 48 s; 36 s under 100, 36.7/s; GPU largest 160 ms | worst second 89/s; 13 s under 100, 83.7/s; GPU largest 19.5 ms; 279 dropped |

With the fake slow GPU the guard still steps (2 steps at x2.5, 3 at x6), since its fake cost per list is real; the pictures
a second no longer collapse while it does. Without slowness: level 18 (`pb-n18`) 214 dropped of 5395, split screen
(`pb-s18`) 96, the front end through the menus (`pb-fe`) 109. Those are not 0 because at 120 the reader sometimes
publishes two lists between presents (352 / 90 / 16 frames had two); the older one is dropped or held back exactly as above,
which is the point. 0 failed lists, 0 validation errors, and the screenshots (g1-g3, f1-f7) are right.
Check (e) on r3-rec-18: `--consumer dlst` PASS (1500 / 1500 DLST chunks equal) and `--consumer lists --from-reset --workers 3 --pipe --plan own` PASS.

Save states on the OpenGL fall-back: after Vulkan fails and `revert()` runs, `GsOffBackend` (`platform/gs_off.cpp`)
wraps the real backend, and `ps2_save_state.cpp` casts the backend to `GSBackendStateAccess`, which the wrapper was not.
It now forwards `ExportState` / `ImportState` to the backend it wraps. F5 / F9 and `PS2X_STATE_SAVE_AT` / `_LOAD_AT` reach
it in normal play. In practice it changed nothing yet, since the release's GL backend (`PS2X_GS_HW=1`, `GSHwBackend`
under the threaded backend) does not export its state either. gs_frontend.cpp's check (is the backend already a
`GSRecordingBackend`) is fine, and the recording backend's casts on its inner backend go through the forwarding too.
Tested with `RC_VK_TEST_FAIL=init` (`pb-state-gl`), on Vulkan (`pb-state-vk`) and on OpenGL by choice (`pb-state-gs`):
save at field 1200 and load at 2400 log "State saved" / "State loaded" and the picture after the load is textured and
right on all three (no blank VRAM on Vulkan). On all three the picture then stays frozen (three screenshots 12 and 5 s apart are
identical and the pad effects stop), so loading a state mid-race does not resume the game on any renderer; that predates
this work (cause and decision: "Save states: development builds only", 2026-12-16).

## Vulkan: sub-pixel positions (2026-12-11)

RENDERER_PLAN P3 / R4 "Left: sub-pixel positions". The enhanced Vulkan picture now places the vertices the VU1
programs compute at the positions they computed, not at the GS's 1/16 pixel: what the programs' FTOI4 drops travels
from the references, the fast paths and the workers to the record builder through a channel of its own beside the draw
lists. The lists are the strict reader's byte for byte, as before; the exact picture never reads the channel.
`RC_VK_SUBPIXEL=0` turns it off (A/B). The GL path is not touched.

**The channel.**
- *The code.* `decomp/vu1/vu_shape.h` `subpixCode(x, y, xWord, yWord)`: the fractions of X * 16 and Y * 16 below the
  integer words FTOI4 wrote, 15 bits each (X in bits 16-30, Y in 0-14), bit 31 set; 0 when a word is not that
  truncation of the float (negative, clamped, odd). The product by 16 and the difference are exact and the last
  conversion truncates, so the code is the same in any rounding mode and in both builds of the references. A float
  position near 2,048 + 640 has 12 bits below the pixel, so 15 bits below the 1/16 pixel keep all of it.
- *Where codes are made.* The references (`ShapeProgram::kickTriangle`, `writeQuickTriangle`: every screen position of
  the six programs goes through one of the two) note each position they store in a shadow of VU data memory (4 words
  a quadword: the X and Y words, the code), `ShapeProgram::storePosition`; at a kick, `subpixPacketCodes` gives the
  packet one code a quadword where the shadow's X and Y words are the packet's (a quadword written since by anything
  else no longer matches). The fast paths' quick triangle (`fast_simd.h` `quickTriangle`) writes its three corners'
  codes after the nine quadwords (words 36 - 38; the nine-quadword buffers of the paths and the workers are now
  `kNineStride` = 40 words), and its in-place kicks (`kickPacket`) read the shadow like the references.
- *How they travel.* Beside every entry that carries a packet or a triangle, an entry with codes:
  `FastSink`/`Path1Sink::packetSub`, `triangleSub`, `triangleWSub` (the plain ones are the defaults: a sink that does
  not know the channel gets what it got before), `rc::vu1::Io::subpix` / `packetSub` for the references' kicks. The
  shadow is the VIF1 reader's (`Vif1Reader::Options::subpix`). Through R3's pipe (`frame_reader.cpp`): a `kCodes`
  event before a packet that has codes (4 bytes a quadword), the triangle events' spare header word saying the codes
  follow the nine quadwords (copied, 12 bytes) or sit at word 36 of the worker's buffer (by pointer, as the
  quadwords).
- *Into the GIF reader.* `feedPath1(data, bytes, codes)`, `feedPath1Triangle(nine, codes)`: a PACKED XYZ2 / XYZ3 /
  XYZF2 / XYZF3 write from a quadword with a code gives the vertex that code (`GifWalker::packedAt`), the vertex queue
  keeps them with the vertices, and a primitive put into the list appends its vertices' codes to `SubpixSide`
  (`gs_state.h`: per SCREEN_PRIMS command with any code, its index and one code a vertex), cleared with the list.
  `FrameReader::subpix()`, `Published::subpix`; the mailbox's and the presenter's merges of lists carry it
  (`SubpixSide::append` with the command shift).
- *Into the records* (`Gs2dVk::record(..., subpix)`, scaled only). A triangle with a code at any vertex gets
  `kPrimFloatPos` and float positions in pixels: the window coordinate (X - OFX) plus the code's fraction, for each
  vertex with a code; a vertex without one keeps its 1/16-pixel position (the float the shader makes of the integer).
  So a vertex shared by triangles is the same float in each of them (the programs compute a shared corner with the
  same arithmetic each time), and edges meet as before. The vertex shader's float branch was there since R4.
- *Bits drawn.* The builder keeps the code's top 4 bits a coordinate (1/256 of a GS pixel: 0.023 x 0.035 of a window
  pixel at 2160 lines; `RC_VK_SUBPIXEL_BITS=1-15` for tests). Measured on the level 18 dump (`rc_replay lists`, below):
  34.5 M of 46.8 M coded vertices repeat the X, Y and Z words of an earlier vertex of the cycle (shared corners, second
  passes), and 674 K of those (2.0%) came with another code: the same corner reached by other arithmetic (another path
  or program) lands on the same 1/16 pixel but not on the same float. In the top 8 bits 444 K still differ, in the top
  4 bits 70 K (0.2%). Where two such floats differ, the triangles that share the corner can leave a sliver between
  them as wide as the difference (at most 1/256 of a GS pixel with 4 bits); none was seen in the screenshots.

**What is covered, and what is not.** Every vertex the six VU1 programs write: the track and scenery (TRdr, TERdr in
the Track Editor, Rdr), the env-mapped passes (Env), water (the reference: it has no fast path), the cars and other
skinned models (Skin, fast and reference), effects drawn through those programs; through the fast paths, the
workers, the hard / odd / last triangles' reference steps and R3's pipe alike. On the dumps 99.97% of the triangle
vertices in the lists have a code (level 18: 46,821,273 of 46,834,065). Not covered, and why:
- PATH3's draws (the HUD, menus, 2D art, movies, the loading screens) and the packets a direct entry sends unchanged
  (TRdr 0x2050, Env 0x2370, TERdr 0x2198): their positions were made on the EE as integers; there is no float to
  hand over. 2D art stays on its pixels anyway (RENDERER_PLAN P3).
- Lines, points and sprites (none come from the VU1 programs in the dumps), and vertices whose word is not a
  truncation of the float (negative or clamped: 0.07% of the split-screen dump's).
- The strict reader (`RC_VK_READER=strict`) and the exact picture: off (the channel needs the fast reader in the
  game; `rc_replay` runs it on both readers to compare them).

**Switches.** `RC_VK_SUBPIXEL=0` turns the channel off in the game (A/B; the log says `[vk-native] sub-pixel
positions: on/off`). `RC_VK_SUBPIXEL_BITS=1-15` (default 4) sets the fraction's bits drawn. In `rc_replay`,
`RC_REPLAY_SUBPIX=1` turns it on for `--consumer lists` (both readers, channels compared) and for live2d's scaled
pictures (`RC_REPLAY_SCALE`, with `RC_REPLAY_SCALE_RANGE=a-b` for the cycles drawn to PNG).

**Checks (2026-12-11; runs in scratchpad `b8/sp-*`, every run's `[settings]` line names its own folder; all runs
with `PS2X_VRR=0;PS2X_VSYNC=off`, the later ones also `PS2X_AUDIO_MUTE=1`).**
- Check (e), `--workers 3 --pipe --plan own --from-reset`, with `RC_REPLAY_SUBPIX=1` and without: PASS on r3-rec-18
  (1500/1500 lists), r3-rec-17, r3-rec-eu24s, r3c-rec-s18 (split screen) and r4-rec-18; lists byte for byte the
  strict reader's both ways (so the channel does not change them), strict and fast channels equal on every cycle,
  0 spans not fitting their command (`b8/sp-e/*.sub.txt`, `*.plain.txt`).
- Precision: a code moves a vertex by its truncated fraction, mean 0.031 GS pixel in x and y, at most 0.0624 (just
  under 1/16). At 1920 x 1080 (x3, x4.5) that is 0.09 x 0.14 window pixel on average, at 3840 x 2160
  (x6, x9) 0.19 x 0.28. Replay at 6x9 (r4-rec-18 cycle 650, `b8/sp-r/d-on`, `d-off`, `diff.png`,
  `crop_balusters.png`, `crop_car.png`): the on / off difference sits on edges and on texture across grazing
  surfaces (the deck shifts its grain by up to 3 window pixels sideways there), no whole-region shift elsewhere,
  no gaps and no background showing through between triangles.
- Screenshots, USA and Europe, on and off: level 18, level 5 (water) and split screen on level 18
  (`b8/sp-s-{usa,eu}-{on,off}-{18,5,split}`; Europe's off runs repeated as `sp-s-eu-off2-*` after a clash with a
  running game), the exact picture (`sp-s-usa-exact-18`, channel off as designed), GL (`sp-s-usa-gl-18`, untouched:
  the GS path has no hook), AA 4x + Aniso 16x + HUD sharp (`sp-s-usa-on-aa4`) and FXAA + nearest
  (`sp-s-usa-on-fxaa`): all right, no cracks or seams, 0 failed lists. The validation count reads 0 in every run,
  but the Khronos layer is not installed on this Windows machine (`rhi_vk: debugLayers: VK_LAYER_KHRONOS_validation
  not installed; continuing without`), so 0 means unchecked.
- Speed, level 18 at 120 fps, 1680 x 720, AA off (`r3_sum.py`, reader mean / p95 / cores; GPU from the presenter's
  timestamps): off 5.49 / 4.92 / 5.84 ms, on 5.59 / 5.61 / 6.12 ms (`sp-p-{off,on}{1,2,3}-18`): about +0.3 ms a
  cycle on the reader side, within the runs' own spread (0.9 ms between the off runs); GPU 0.7 - 0.98 ms a frame
  both ways. 3840 x 2160 targets: GPU off 2.65 - 3.21, on 2.47 - 2.77 ms (`sp-p-off{2,3,4,6}-4k`,
  `sp-p-on{3,5,6}-4k`); AA 4x + Aniso 16x: GPU off 3.22 / 3.28, on 3.14 / 2.91 (`sp-p-off2-aa4`, `sp-p-on2-aa4`).
  Two early 4K runs with all 15 bits (`sp-p-on-4k`, `sp-p-on2-4k`) showed 5.1 ms of GPU; a run with the fractions
  zeroed showed 2.6 (`sp-t-zero-4k`), but a later run with all 15 bits showed 2.68 / 2.54 (`sp-p-on3-4k`), and
  with 4 or 8 bits 2.8 - 2.96 (`sp-t-q{4,8}-4k`): the 5.1 did not come back and is not explained; worth a look if
  it is seen again.

## Where to pick up (2026-12-07): v0.3.0 published
- Done: GitHub release v0.3.0, latest (https://github.com/BTTFForever/rc-revenge-pro-re-amped/releases/tag/v0.3.0):
  the Windows zip (26.9 MB) and its .sha256, notes `tools/release/notes-v0.3.0.md`. Release folders built with
  `ninja -j 6` first, then packed by `tools
eleaseuild.ps1` (its own ninja calls then have nothing to do). Checked from
  the unzipped package with an empty profile: USA and Europe start through the launcher (`--disc`), titles
  "RC Revenge Pro: Re-Amped - USA (SLUS-20153)" / "... - Europe (SLES-50077)", intro movie, menus, Cheats page.
- Next: 0.4/0.5 (native renderer, OpenAL audio). Still open: Xbox impulse triggers on a real Xbox pad. The v0.2.0
  release page's frame-pacing line was corrected on 2026-12-07 (now as notes-v0.2.0.md).

## Where to pick up (2026-11-26): v0.2.0 (Windows) published; Windows only from here
- Done: GitHub release v0.2.0, latest (https://github.com/BTTFForever/rc-revenge-pro-re-amped/releases/tag/v0.2.0):
  the Windows zip and its .sha256 (`tools/release/build.ps1`), notes `tools/release/notes-v0.2.0.md`. Created with the
  GitHub CLI (installed with winget, signed in as BTTFForever). Submitted to Quiver Launcher on 2026-11-26 as a game
  port (decompilation, PS2, start program `rc-launcher.exe`). The form's automatic check failed, with no reason given;
  a Quiver maintainer will check it again. Waiting for their answer.
- The project has been removed from the Linux PC (user, 2026-11-26). Windows is the only build and test platform now:
  no new Linux AppImage will be made, so v0.1.0 stays the last Linux release. The Linux scripts (tools/setup.sh,
  play.sh, release/build.sh, release/appimage.sh) and the Linux code paths stay in the tree but are no longer built or
  tested; check them before relying on them. Release notes should say Windows only.

## Where to pick up (2026-11-26): first release, v0.1.0, published
- Done 2026-11-26: repo made public; GitHub release v0.1.0 created with the AppImage and .sha256
  (https://github.com/BTTFForever/rc-revenge-pro-re-amped/releases/tag/v0.1.0). Still to do: Quiver submission.
- Tag `v0.1.0` is pushed. `dist/RC_Revenge_Pro_Re-Amped-v0.1.0-x86_64.AppImage` and its `.sha256` are built and tested
  on this machine: USA and Europe to a race, a first run from empty folders. `dist/` is local only (game code). To
  rebuild: `tools/release/build.sh`, then `APPIMAGETOOL=~/tools/appimagetool/appimagetool-x86_64.AppImage
  tools/release/appimage.sh`.
- Release notes, a draft for the user to review: `tools/release/notes-v0.1.0.md`.
- The user's steps, none done yet: make the GitHub repo public; create the release (`gh release create v0.1.0 <AppImage>
  <.sha256> --title "RC Revenge Pro: Re-Amped v0.1.0" --notes-file tools/release/notes-v0.1.0.md`); install it through
  Quiver Launcher, take a screenshot, and submit it as a static recompilation. Quiver's reviewers may still say whether
  prebuilt binaries (option B) are acceptable; option A (build on the player's machine) is the fallback.
- Worth doing: run it once on another distribution or GPU (only tested on Arch with NVIDIA). Open from the way: the GS
  shader cache writes nothing (each run compiles its shaders again).
- Details: "Release: the launcher" and "Release: portable game binaries" near the end.

## Where to pick up (2026-11-09)
`tools/play.sh` uses the God of War renderer (`PS2X_GS_HW=1`) at `PS2X_GS_HW_SCALE=2`; enlarge the window to see the extra detail. (The old `run.sh`, removed on 2026-11-19, ran the recompiled `build/` with the default renderer at native 240 lines.)
Open decisions and work:
1. Make the God of War renderer at 3x the default, and decide whether to lock heavy levels to a steady 30 fps. With `PS2X_VU1_TIMING=1`, level 18 runs at about 30 fps, so a real PS2 probably did too.
2. A real race has not been tested. The memory card works with the runtime's stubs as they are (save and load of the game and of Track Editor tracks, autoload at boot; 2026-11-18, see CARD, LOADSAVE at the end of "Where to resume").
3. The rain-level freeze has not recurred since `rand` was fixed, but that is not proven. `RC_BOOT_LEVEL=3` reaches that level directly.
4. Dynamic resolution and widescreen are still to do. Vulkan (`PS2X_GS_VK=1`) renders correctly but is slow.
5. A faster VU1 generator without the cycle-accurate timing might gain 20-30%.

## Branches
`main` holds the decompilation. It still contains the whole recompilation, which it runs beside the C as its
reference and which fills in every function not decompiled. The old recompilation-only `main` (it ended at c94065e,
"Add level boot and sweep tools, speed up heavy levels on the God of War renderer", an ancestor of the decompilation
branch) was deleted on 2026-11-19, when the `decomp` branch was renamed `main` and pushed to the private GitHub repo. Before that push every commit was rewritten (author identity, and old home-folder paths in early `config*.toml`), so commit hashes quoted in older notes and logs no longer exist; the pre-rewrite history is in a local backup bundle.
The runtime is built with
`PS2X_EE_FIBERS=1` (each EE thread on a fiber).

## Decompilation (started 2026-11-10)
The goal is a full behaviour-matching decompilation in the style of ico-pc (`../ico-pc`): native C with no recompiled code left. Decompiled functions replace recompiled ones one at a time in the running game.
- `tools/stabs2c.py game/usa/disc/SLUS_201.53 decomp/generated` writes the types, globals and per-file signatures from the ELF's debug data. `decomp/generated/symbols/<file>.txt` is the reference to read while decompiling.
- `tools/decomp_order.py game/usa/disc/SLUS_201.53 functions_filtered.csv decomp/generated/symbols.json decomp/generated/order.txt` lists the functions that cannot block, leaf first. These can be compared call by call.
- `decomp/src/*.cpp` holds the decompiled code. Add `RC_DECOMP_FN(name)` under each function, or `RC_DECOMP_FN_BLOCKING(name)` for one that can block (the name is the recompiled function's, without `_0x<address>`; the address comes from `rc::fns`). Call code not yet decompiled with `guest_call`. Build with `ninja -C build-decomp rc_revenge_pro`; `build/` stays the profile-guided recompiled build.
- Version-independent code (2026-11-18; see "Europe version"): the same native source is built for the USA and the Europe executables, so it never writes a guest address as a number. Write `sym::name` or `sym::name + offset` (`decomp/generated/<version>/rc_addrs.h`: every symbol of that version's ELF; `sym::lit4_<usa address>` for a `.lit4` float, `sym::sec_rodata + offset` for an unnamed string, `sym::image_end`), `guest_call(sym::Function, ...)`, `G(name)` for globals, and `rc::fns::Name.original` for a recompiled function (never `Name_0x<address>`). `tools/asm_facts.py` prints USA addresses: convert them with `tools/addr_convert.py report` (it names each one). Before every commit run `tools/addr_convert.py check`: it fails on a hex literal in the image's range (0x100000 to the end of .bss) that is neither a symbol nor listed as a non-address in `tools/addr_review.txt` (colours, sizes, masks, GS and SPU addresses that fall in the range: add a `keep` line with a reason), and on a `Name_0x<address>` reference. A native of a function that differs in another version (`decomp/generated/eu/changed_functions.txt`) is not registered there; if other native code calls it directly, its first statement is `RC_DIVERT_IF_CHANGED(Name, args...)`, which sends such calls to that version's recompiled function (since 2026-11-24 every changed function's native is a Europe variant, so none has it left; the macro stays for a future version). Check both versions: `tools/oracle.sh` and `RC_VERSION=eu tools/oracle.sh`.
- Europe variants (2026-11-18, from the FRONT batch on): a native of a function that differs in Europe can follow both executables. Write `RC_VERSION_VARIANT(Name)` near the top of the file (before anything asks whether the function is registered: its registration line, any `RC_DIVERT_IF_CHANGED`) and put the Europe-only parts of the one body under `#if RC_VERSION_EU` (`RC_VERSION_EU` is always defined, 0 or 1: never `#ifdef`). Such a native is registered in both builds (`rc::registeredHere<>` in `rc_decomp.h`) and needs no `RC_DIVERT_IF_CHANGED`. Read the Europe instructions with `RC_VERSION=eu tools/asm_facts.py Name` (output_eu/, the Europe symbols, globals and $gp). Before writing a variant, diff the two listings with the addresses normalised (`tools/asm_listing.py Name --diff`; `tools/asm_listing.py Name [usa|eu]` gives one annotated listing, jump tables decoded): `version_diff.py`'s first note can mislead (ParseSelectionTags' "new language variable" is two swapped stores of the same two statics), and a function changed only in register use, store order or relocated constants takes the shared body unchanged (still marked RC_VERSION_VARIANT so Europe runs it). Check both oracles: `tools/oracle.sh` and `RC_VERSION=eu tools/oracle.sh`.
- `RC_DECOMP_FN_BLOCKING_SETUP(_HEAP)` (2026-11-16): a function that blocks or writes hardware registers in the game (no live comparison, which would run its waits and DMA kicks twice) but whose waits the oracle setup replaces (`Entry::offlineOnly`; the live random test skips it). `stack_arg<T>(i)` reads arguments past the eighth (at $sp + 8i; a native caller stores them in a `GuestFrame`), `hw_write32` writes a hardware register as recompiled code does.
- A native loop whose original polls memory through calls to leaf functions (no scheduling point inside) calls `guest_checkpoint()` once per call, as the original's `jal` is one.
- Rules: structs keep the PS2 layout (`ptr32`, `ee_float`) and globals are `G(name)`. A loop that polls memory set by an interrupt must call guest code or it never sees the change, because interrupts are serviced only at guest scheduling points.
- Threads: each EE thread runs on an ico-pc fiber (`third_party/ico_platform`, MIT). `EeScheduler` still decides what runs. A guest wait unwinds only as far as the nearest native frame and then yields, so a native frame survives blocking (`callGuestFromNative`). Blocking functions cannot be compared call by call, since that runs them twice; they currently have only whole-game checks.
- Native code charges no EE cycles yet, so the game's emulated clock will drift as more code goes native. Charge an estimate in `Thunk::run` before large areas are converted.
- Checking: `RC_SHADOW=1` compares sampled live calls against the recompiled originals, including all of guest RAM; `RC_SHADOW_FUZZ=<n>` also runs each function on n random inputs; `RC_SHADOW_LOG=<file>` keeps totals; `RC_DECOMP=0` turns every decompiled function off. `RC_SHADOW_LIVE_ONLY=name,name` samples only those functions' calls (a unit under test gets the whole comparison rate). Pass `RC_BOOT_LEVEL=<n>` to reach a race quickly. Offline first: `tools/oracle.sh` (see "Offline oracle"); `RC_RAMDUMP=<file> RC_RAMDUMP_FRAME=<n>` writes the dumps it runs on.
- The random test fills guest pointers with random bytes, so a function that follows pointers stored in its data needs a hand-written setup instead.
- Function sizes in `functions_filtered.csv` are cut short at internal labels. Use `symbols.json`.
- VU1: `tools/vu1dis.py game/usa/disc/SLUS_201.53 decomp/generated/vusrc` writes a labelled listing of each microprogram, keeping the labels in the ELF. The plan follows ico-pc's: a checked C reference of each program, then one shader per program driven by the data the game already uploads. Programs and their recompiled files: `Rdr_VUShapeProg` 6ec8b9ff8fa44221, `TRdr_VUShapeProg` (track) c3952c0faeb52ead, `TERdr_VUShapeProg` bac581270f262987, `EnvRdr_VUShapeProg` ab0e7743a9ba7393, `Rdr_VUSkinProg` ec08b22243d4dc8c, `Rdr_VUWaterProg` e96770e4143d2da7.
- `decomp/vu1/trdr_shape.cpp` is the track program in C++. `RC_VU1_REF=1` runs it beside the original on every launch and compares each GS packet and the final VU memory; `decomp/vu1/vu1_check.cpp` does the comparing, and the game still draws from the original. On 2026-11-10 levels 1, 3 and 18 matched with no differences over about 32 million packets. Two rules matter for the other programs: the VU rounds a multiply-add's product to single precision before the sum, and a program can store registers it left set in an earlier run, so C versions start from the real register state.
- Track shader: `decomp/shaders/trdr_shape.vert` reads the triangle data as the game sends it to VU1. `tools/shader_check.cpp` compares it with `trdr_shape.cpp` on runs captured with `RC_VU1_REF=1 RC_VU1_CAPTURE=<file>`, on the GPU through transform feedback. On 2026-11-10, over levels 1, 3 and 18: 156,497 triangles, no facing test disagreements, and on the 48,057 comparable triangles the worst errors were 1.13/16 of a pixel, 7 GS depth units out of 16.7 million, and no colour difference. Triangles cut by the near plane or crossing the guard band are left to the GPU's clipper and are not compared; the original keeps the colours of cut corners unchanged, which the GPU will interpolate. `RC_TRACK_SHADER=1` with `PS2X_GS_HW=1` draws track geometry with it in the game (`decomp/vu1/track_draw.cpp`): non-triangle packets still go to the GS as before, each texture block's triangles reach the render-target backend in order as one write to an unused GS register, and consecutive batches with the same state are merged. On 2026-11-10 at 2x, level 18 ran at 36-42 fps against 28-36 fps through VU1, with the VU1 thread falling from about 80% to under 50% of a core and the GS thread becoming the limit. The other five VU1 programs still run as before.
- Track shader near plane (2026-11-24, user report: water triangles near the camera vanished near shores, e.g. level 9's river banks). Not a dropped triangle: a corner behind the near plane got its clip-space depth from the GS depth clamped to 0..1 (behind the viewer the GS depth is negative), so the depth across the part of the triangle kept by `gl_ClipDistance[0]` was bent, by a median 0.1 and up to 0.96 of the depth range on level 9's 29,746 cut water triangles (dumped batches, recomputed offline). Water there came out behind the shore just under it and failed the depth test; land and track cut by the near plane had the same error. Corners behind the plane now take the linear clip-space position (GS x, y and depth times view z, no divide, no clamp); corners in front are computed as before, so uncut triangles are unchanged, and the GS backend turns on `GL_DEPTH_CLAMP` for track batches (depth past the buffer's range clamped per pixel, as the GS saturates it, instead of clipped). The original VU1 program and `RC_WATER_SHADER=0` cut at the near plane exactly and never had this. Independent of frame rate and smooth motion. Checked on level 9's demo (USA, 144 Hz, 16:9, smooth motion, shots every 25 fields, two runs each, a dark-bank detector then by eye): before, dark wedges of bank through the water next to the camera in several shots of each run; after, none in 358 shots, nor in Europe (179) or USA 60 Hz 4:3 without smooth motion (93); what the detector still flags are real rock walls.
- Ghidra: `../ghidra_ee` is a project made with ghidra-emotionengine-reloaded v2.1.39, installed under `~/.config/ghidra/ghidra_12.1.2_PUBLIC/Extensions`. Run it with `JAVA_HOME=~/tools/jdk21`. Its STABS analyzer gives typed pseudo-C with the original names, which is a starting point only: it read `Sqr32`'s unsigned divide as signed, for example.
- Track viewer: `python3 -I tools/track_viewer/build.py game/usa/disc decomp/generated/gs_tables.bin ../viewer`, then open `../viewer/index.html`. It reads the disc's `BB/<n>/<n>.BBK` files directly and does not need the game to run; the output stays outside the repository because it is disc data. `decomp/generated/gs_tables.bin` comes from building and running `tools/gs_tables_export.cpp`. A BBK is a 0x14EC-byte header, then zlib sections in order: sound, a GS memory image uploaded as 64x64 32-bit tiles from 0x1E0000, a game data image with absolute addresses already applied, and handles. Level 98 is the front-end world. `?shot` on the page's URL is for automatic screenshots.
- File formats stay as they are during the decompilation. Modern assets can come later as an optional override layer.

## What lives where
| Path | Contents | Keep? |
|---|---|---|
| Your disc image (`.iso`, or `.bin`/`.cue`), anywhere | The source of everything; `tools/setup.sh <image>` reads it | Yes |
| `game/usa/`, `game/eu/` (ignored) | Per version: the disc image the game reads at run time (a link to your `.iso`, or one converted from a `.bin`, named `RC Revenge Pro (USA).iso` / `RC Revenge Pro (Europe).iso`) and `disc/`, every file extracted from it (the ELF `SLUS_201.53` / `SLES_500.77`) plus empty `mc0`/`mc1` | Required at run time |
| `CMakeLists.txt`, `config.toml`, `overrides/`, `tools/`, `decomp/` (except `generated/`), `platform/`, `render/`, `audio/` | Hand-written project files, the decompiled code, the host platform, the native renderer's parts and the native sound's (`audio/`: Spu2Mixer, "Native sound batch 2") | Tracked in git |
| `third_party/ps2recomp/` | The runtime and recompiler (PS2Recomp, SotC fork at d06a4ab, with the local changes); see its `VENDORED.md` | Tracked in git |
| `functions_filtered.csv` | The recompiler's function map (name, start, end, size), from the Ghidra export (`tools/filter_function_map.py`) | Tracked in git |
| `decomp/generated/eu/changed_functions.txt` | Which functions differ in Europe's executable (`tools/version_diff.py`), for `tools/addr_convert.py` | Tracked in git |
| `output/`, `vu1/`, `vu1_images/` | Recompiled code (the USA executable's); VU1 microcode and its recompiled code (shared: the microcode is byte-identical) | Regenerable (`tools/setup.sh`) |
| `decomp/generated/` (rest) | Per-version headers the native code compiles against (`usa/`, `eu/`: `rc_addrs.h`, `rc_fns.h`, `rc_globals.h`, `rc_types.h`) and the USA reference listings | Regenerable |
| `build-tools/ps2recomp/` | The recompiler build | Regenerable |
| `build-decomp/`, `build-oracle/` (USA); `build-eu/`, `build-oracle-eu/` (Europe) | Decomp game and offline oracle builds per version; the oracle's RAM dumps in `<oracle build>/dumps` | Regenerable |
| `tools/addr_review.txt` (tracked) | The reviewed hex literals: which in-range values are not addresses | Keep |
| `gs_shaders/`, `<build>/shader-cache` | Compiled shader cache | Regenerates as you play |

Nothing outside this folder is needed apart from the disc image. The first configure fetches the runtime's and recompiler's dependencies (raylib, imgui, rlImGui, ELFIO, toml11, fmt, libdwarf, rabbitizer, Vulkan-Headers, volk) with CMake's FetchContent; `-DRC_FETCH_CACHE=<folder of <name>-src checkouts>` builds offline. Before 2026-11-19 the discs lived beside this folder (`../disc`, `../disc_eu`, `../RC Revenge Pro (USA).iso`) and the Ghidra project in `../ghidra`; earlier notes below still name those paths.

### Clean-clone check (2026-11-19, USA)
A fresh `git clone` of the repository, then `tools/setup.sh --oracle -j 6 "<USA .cue>"` (the raw .bin path): exit 0 in
about 19 minutes, all FetchContent dependencies downloaded from their repositories. The ISO it converted from the .bin
has the same SHA-1 as the ISO made earlier by hand; `output/`, `vu1/` and `decomp/generated/usa/{rc_addrs,rc_fns,
rc_globals,rc_types}.h` are byte-identical to the ones in the working tree. `build-decomp/rc_revenge_pro` and
`build-oracle/rc_oracle` built. `tools/play.sh replay playtest2` booted the game (113 files indexed from the image), went
through the menus into a race (screenshot at field 4000: level, HUD, car correct) and ran at 50-59 fps on the RTX 2060
over 2 minutes, while the oracle was still compiling.

Second clean clone (2026-11-19, both versions): `tools/setup.sh --oracle -j 8` from the Europe .iso and the USA .cue
(both exit 0), `tools/capture_dumps.sh` (fresh dumps), `tools/oracle.sh --all`. USA: 1629 ok, 0 FAIL. Europe: 1559 ok,
**1 FAIL: FCollisionResponseCarCar**, every input on all four fresh Europe dumps. Crossing builds and dumps shows the
cause is the dumps, not the build: the working-tree oracle fails on the fresh dumps and the clean-clone oracle passes on
the old ones. Original and native differ on the fresh dumps (car field at +0x94 written 0x67 by the original, 0 by
the native).

Cause and fix (2026-11-19): not a Europe difference (the function is identical in both executables). When no car-car
contact is at depth 0 or more, the original's best sphere stays -1 and it never sets two locals: the normal is read
from its stack frame (sp+0 of 0x50) and the other car pointer is whatever its caller left in `$t6`. The native started
them at zero and null. The old dumps happened to hold zeros there, so both agreed; the fresh dumps held other values
there (the impulse at +0x94 came out 0x67 in the original). The native now reads them as the original does
(`stale_stack`, the running context's `$t6`). The setup (`varyCarContacts` in `physics_fuzz.cpp`, used by all three
FCollisionResponse functions) no longer depends on what the dump captured. A third of the inputs keep the dump's
contacts, a third make every car-car contact shallower than 0, and a third insert one to three contacts (other car,
the car itself or garbage) before a sphere's others. It also varies the stale normal and `$t6`. With this setup the
old native fails on the old dumps too (11 of 40 on level 5), and contact-path mutations fail on every fresh dump.
`FCollisionResponseOther` already read its stale normal; no other native uses this pattern. Afterwards `--all` gave
USA 1629 ok, 0 FAIL; Europe 1560 ok, 0 FAIL on both the old and the fresh dumps. The fresh dumps are now also in
`build-oracle-eu/dumps/` as `level<n>_cc.bin` (oracle.sh runs every `level*.bin`, so `--all` uses all eight;
`--level N` picks only the old one).

### New-seed failures (2026-11-19, seeds 4242 USA and 4243 Europe)
`--all --seed 4242` (USA) failed `RdrZedsWriteOn`, `SpriteConstructDaemon` and `sceVif1PkAddUpkData64`, and
`RC_VERSION=eu --all --seed 4243` failed `VfxRenderer_RocketSmoke`, each on 1 input of 20. None was a native bug.
- **Wild addresses that fault (harness).** All three USA inputs sent the original to an address in KSEG2/3
  (`RdrZedsWriteOn`: channel 0xd34cc2 puts the channel at 0xc649d270; `SpriteConstructDaemon`: an unaligned sprite
  pointer whose texture word read as 0xc1c780bc; `sceVif1PkAddUpkData64`: a scratch cursor 0xf03cbbaa). The runtime has
  no TLB entry there, so the original's load or store raises an address error: the store is dropped, the load reads
  0, EXL is set in the context and the code carries on. Native code wraps the address into RAM. On a console the
  game would take the exception and stop, so there is no behaviour to match. With 300 inputs about 1.3% of each
  function's inputs do this (more for the VIF packet functions); other seeds happened to miss them in 20. The runtime
  now counts address errors (`g_ps2AddressErrors`, in `SignalException`). `rc::fuzzCase` does not compare an input on
  which the original raised more of them than the native run did (`FuzzCaseResult::faulted`). The native run is part of
  the rule because a callee both runs share can fault the same way in both. A first version that counted the
  original's errors alone made `ScreenAdjust` fault on all 60 draws: its `AMenuDrawBox` tail call faults on the
  level 17 dump either way. When it skips an input, `fuzzCase` puts the scratch area, low page, globals and, for a
  whole-RAM function, RAM back. The oracle then draws another input (up to 3x the inputs asked for in all) and prints
  `(N redrawn: the original faulted)` on the `ok` line. If every draw faults the function is a skip. The live test
  counts these as `faulted`. The seven functions in `tools/oracle_known.txt` mostly failed for this reason. Without the
  list they all passed 300 inputs on seeds 0, 4242, 4243, 11 and 12 on both versions, except `sceVif1PkTerminate` on
  seed 0 (iteration 317). That input is the other half of the old reason: a wild pointer into the I/O registers
  (0x10000eb0), which the runtime accepts as a register write and does not fault. The harness does not capture
  register state, so the list stays, with its header updated. Nothing was added to it.
- **The iteration 13 in two functions is a coincidence.** Each function's generator starts from its own address
  (`0x5EED + address + seed * K`). The two inputs share nothing: a random channel number in one, a random scratch word
  in the other. With 300 inputs the failing iterations were 13/33/75/176 (`sceVif1PkAddUpkData64`), 13/190
  (`RdrZedsWriteOn`) and 9/85/93/197 (`SpriteConstructDaemon`). The odd `v0` in the reports is a void function's
  scratch register: the original's last value (here the faulting pointer + 4) against the input's `v0`, which the native
  never touches. `v0` is not compared for void functions.
- **`VfxRenderer_RocketSmoke` (setup bug).** `vfxRocketSmokeRenderer` read `visFxVarG.pVfxRes` before
  `restoreGlobals()`. From the second input on, that was the previous input's stand-in resource in scratch, whose +0x88
  had just been refilled with a random word. So the "real" rocket shape the renderer rewrites (matrix and position)
  was a random pointer. Both runs wrote the same random RAM, except when the pointer faulted or reached the
  I/O registers. The setup now restores the globals first. It fails on USA seeds 1-3 before the fix and has no
  redrawn inputs after it. The other `realRes` readers (`vfxArmCannonRenderer`, `vfxCarRocket`, `vfxBombRenderer`)
  already restored first.

**Why Europe seed 4243 said "0 known, 3 skipped"** (default seed: "2 known, 1 skipped"). Both counts depend on the
seed, and two things were wrong in the tooling.
- `known` counts listed functions that failed this run. With seed 4243 the two VIF functions passed, so 0. This is
  correct.
- Two of the three skips were setup bugs that a seed reached:
  - `TBoxProcess` (level 20): the setup moved a car or camera off the trigger grid. `TBoxUpdate` does not check the
    cell index, so it read a "cell" past the grid's table and called through a garbage callback slot (0x800e). The
    original's error message looped until the child's 4 MB log limit cut off its `@@RESULT` line. The parent then saw
    a child that "exited 0" with no phase and blamed the setup. The setups (`tboxRace`, `tboxUpdate`) now keep the
    points they move on the grid (`onGrid`, the same cell arithmetic plus the end of the cell table; after 8 tries
    they fall back to camera 0's position).
  - `TEditDisplayMainMenus` (level 18): `standIn` had one static "installed" flag. `teditMainMenus` calls
    `searchStandIns()` and then its own list, so its own stand-ins (`LoadSaveProcess`, `BuildTrackEditorHelp`,
    `AMenuProcessAll`...) were never installed. The real help builder sometimes wrapped a garbage string with the
    host's `strcat` past the end of RAM (SIGSEGV). Every `standIn` call now installs its list.
- `sceVif1PkAddUpkData32N` was skipped because a later input timed out. That skip hid a difference on input 0 of the
  default seed: counts of millions of words copy RAM over itself and through the I/O registers.
- Oracle fixes:
  - A job that crashes or times out in the setup or the original after inputs that differed is now a FAIL (`...,
    after inputs that differed`), not a skip.
  - A child whose log is full cuts it to make room for `@@RESULT`.
  - A child that crashes or exits through the runtime carries its phase in the exit status as well (10+phase,
    20+phase), so a full log no longer turns it into "setup exited 0".
- `sceVif1PkAddUpkData32N` now has a setup (`rc::fuzz::vifUpkData32N`): the cursor is in scratch or the globals, the
  data in scratch or RAM, and the count is up to 0x1000 words, kept inside the area. The harness only puts scratch
  and the globals back between the two runs. A first version let the copy write past the end of scratch and read
  that back, so the native saw what the original had written (seen on 2 of 300 inputs). It is no longer skipped.

Checks after the fixes:
- Without the known list, 300 inputs on seeds 0, 4242, 4243, 11 and 12 on both versions (USA 4 dumps, Europe 8):
  all 16 functions above (the four that failed, the seven listed, `sceVif1PkAddUpkData32N`, `TBoxProcess`,
  `TBoxUpdate`, `TEditDisplayMainMenus`, `ScreenAdjust`) pass. The one exception is the listed I/O input of
  `sceVif1PkTerminate` (USA, seed 0).
- `--all` results:
  - USA seed 4242: 1632 ok, 0 FAIL, 0 known, 0 skipped, 98 without a setup (470 s).
  - Europe seed 4243: 1563 ok, 0 FAIL, 0 known, 0 skipped, 90 without a setup (857 s).
  - USA default seed: 1632 ok, 0 FAIL, 0 known, 0 skipped (471 s).
  - Europe default seed: 1563 ok, 0 FAIL, 0 known, 0 skipped (856 s).
- 15-23 functions per run report redrawn inputs.

### FrontEndProcess, seed 7170 (2026-11-19): the runtime's sprintf knew %a, the game's does not
`--only FrontEndProcess --seed 7170` (USA) failed 1 input of 40 on every dump: 3 bytes of the front end's string
buffer (scratch+0x2d7f, " pi" against "(nu"). Neither the native code nor the setup was wrong; the runtime's `sprintf`
replacement read an argument the game never passes.
- The input: French text (`workingLanguage` 1), a two-player race (0x10000200) with reverse or mirror on, so
  `BuildConfirmText` formats general string 0x1c. The game's own French text (in the dumps of both versions) has a
  typo: `"Concourez sur le circuit '%s' en mode %s% avec la voiture %s ... et la voiture %s ..."`. The original passes
  five arguments (`$a2`-`$t2`, BuildConfirmText at 0x11fc28-0x11fc40) and never sets `$t3`.
- The game's libc (newlib `_vfprintf_r`, its conversion jump table at 0x325b50 USA / 0x325dd0 Europe) has no `%a`,
  `%A` or `%F`: they go to the same case as unknown characters (0x1b9dac USA), which prints the character and takes no
  argument. So the console prints "...Inversé avec la voiture ..." and reads five arguments.
- The runtime's formatter (`formatPs2StringCore`, `Support.h`) took `% a` as C99 hex float: it read 8 bytes from the
  next two argument slots (`$t0`, `$t1`), so the last `%s` read `$t3`. In the original run `$t3` was 0x2e, left by the
  recompiled `SpriteRender` under `DisplayRCRevengeBanner` (a sprite's u coordinate; a string at 0x2e is empty); the
  native banner calls the native `SpriteRender`, so `$t3` was still 0 ("(null)"). Live, the Europe game in French
  would have shown a hex float (two pointers read as a double) and a stale register's string in that text.
- Fix (runtime, see "Local changes to the runtime"): `%a`, `%A`, `%F` and every conversion the formatter does not know
  print the character, padded to the width (zeros with `0`, on the right with `-`), and take no argument, as newlib
  does. Before, an unknown conversion copied the whole `%...` text.
- Checks: seed 7170 passes; `--only FrontEndProcess,BuildConfirmText` seeds 7170-7174 and 8800 on both versions,
  0 FAIL. `--all`: USA seed 7175: 1632 ok, 0 FAIL, 0 known, 0 skipped, 98 without a setup (481 s). Europe seed 7176: 1563 ok,
  0 FAIL, 0 known, 0 skipped, 90 without a setup (862 s).

### AMenuDisplayMIT, seed 9494 (2026-11-20): closed
`--all --seed 9494` (USA) failed `AMenuDisplayMIT` on 1 input of 20 on each of the four dumps (iteration 11: `a0`
0x1f00000, `a1` 0x1f00360, `a2` 0x1f00200, `f12` 1.5708, `f13` 4096; return value, scratchpad and globals equal; one
RAM byte at 0x550714: original 00, native 31). The same with the runtime as it was before renderer P1 step 4 batch 4
(`--only AMenuDisplayMIT --seed 9494`), so it is not that batch's (the oracle calls none of its code). Seed 9496: 1631 ok, 0 FAIL, 1 skipped (`PathBuilder`'s original timed out on a level 17 input).
- Cause (a native error, not the setup): the item is a half-width slider whose text is only "}b" (a colour change),
  so FontPrint draws nothing and DisplayUIbar's frame rectangle takes its flags word (frame + 0x20) and fix byte
  (+ 0x37) from the stack as it was. The flags word was the setup's random dead stack in both runs (bit 0 set: drawn
  blended, so the fix byte reaches the packet: 0x550714 (0x550c24 on level 5) is that byte in the rectangle's packet). The fix byte is the
  top byte of the $s0 that the original FontSpecialCharacterOrColourChange saves at 0 of its 0x20 frame in its
  prologue (it also saves $ra at 0x10), on every path; the native wrote neither, so the stack's random 0x31 stayed.
  Found by swapping the native's callees for the originals through `guest_call` (DisplayUIbar: still failed;
  FontPrint: passed) and printing the stack from 0xff600 to the frame after each FontPrint.
- Fix (`font.cpp`): FontSpecialCharacterOrColourChange's body is `fontSpecial(x, y, string, savedS0, savedRa)`,
  which stores both words where the original's prologue does. FontPrint and FontPrintFX pass the original's $s0 at
  each call (FontPrint: 1 in the fixed-width font; in the proportional one, and in FontPrintFX, the caller's $s0
  until a character is drawn, then that character's width address) and the return address of their call
  (FontPrint + 0x1bc / + 0x358, FontPrintFX + 0x218 / + 0x3a0). The caller's $s0 is read from the running context,
  which is right when the caller is guest code; under a native caller (AMenuDisplayMIT from the native AMenuDisplay)
  the low word can differ from the original's (AMenuDisplay's pHeader, or MIT's own " - P1" buffer or key count),
  but DisplayUIbar overwrites that word, and the top byte is 0 for every value $s0 holds there. The registered
  function (entered from guest code) saves the context's $s0 and $ra. Europe: the same AMenuDisplayMIT (unchanged),
  but its FontSpecialCharacterOrColourChange is a changed function and runs recompiled (it saves its own registers),
  so Europe passed seed 9494 before the fix too.
- Checks: seed 9494 passes on both versions. AMenuDisplayMIT, AMenuDisplay, DisplayUIbar, FontPrint, FontPrintFX,
  FontPrintRight, FontCentre and AMenuDisplayTitle (and FontSpecialCharacterOrColourChange in USA) on seeds 9494 and
  9501-9540 over the four level dumps and the menu dump (whole-RAM functions are capped at 40 inputs per dump, so
  more seeds instead of `--cases 1000`: 8,200 AMenuDisplayMIT inputs per version): USA 369 ok, Europe 328 ok, 0 FAIL.
  Three planted errors (no saved $s0; $s0 saved at 8; FontPrint's proportional $s0 starting at -1) each failed
  AMenuDisplayMIT on seed 9494 only (seeds 9501-9505 passed them): the input is rare (a slider whose text is only a
  colour change: 1 of the 240 inputs per dump that the six seeds drew). `--all`: USA seed 9601 1632 ok, Europe seed 9602 1563 ok, 0 FAIL, 0 known,
  0 skipped. Live (`tools/front_live.sh 7301 120`, USA, AMenuDisplay and the drivers in `RC_DECOMP_SKIP` so the
  recompiled AMenuDisplay calls the native AMenuDisplayMIT): 1,300 of 1,585 calls compared, 0 mismatches.

## The runtime (vendored, 2026-11-19)
PS2Recomp lives in `third_party/ps2recomp/` (see its `VENDORED.md`): ps2xRecomp, ps2xRuntime and ps2xIOP from the SotC fork
at d06a4ab, with this project's changes applied. It used to be a separate checkout (`~/PS2Recomp-sotc`) with the changes
kept as `patches/ps2recomp-sotc-local.patch`; both are retired. Edit the runtime in place. The commit that vendored the
upstream files unchanged ("Vendor PS2Recomp (upstream d06a4ab, unmodified)") is the base:
`git diff <that commit> -- third_party/ps2recomp` shows every local change.

## Rebuilding
`tools/setup.sh [--oracle] <disc image>` does everything below for a USA disc (checked from a clean clone on 2026-11-19),
and step 1 alone for a Europe one: one program, made from the USA executable, runs both (2027-01-02). By hand, from this
folder (`<elf>` is `game/usa/disc/SLUS_201.53`):
1. Disc: `tools/iso_extract.py extract <image> game/<version>/disc` and the image as `game/<version>/RC Revenge Pro (USA).iso`
   (or `(Europe).iso`; `tools/iso_extract.py to-iso` converts a raw `.bin`).
2. Recompiler: `cmake -S third_party/ps2recomp/ps2xRecomp -B build-tools/ps2recomp -G Ninja && ninja -C build-tools/ps2recomp ps2_recomp`.
3. Recompiled code: `mkdir -p output && build-tools/ps2recomp/ps2_recomp config.toml`.
4. Headers: `tools/stabs2c.py <elf> decomp/generated/usa` (also into `decomp/generated` for the reference files), then
   `tools/gen_addrs.py <elf> output decomp/generated/usa`.
5. `cmake -S . -B build-decomp -G Ninja`, `ninja -C build-decomp vu1_recomp`,
   `tools/make_vu1_images.py <elf> vu1_images`, `build-decomp/vu1_recomp vu1_images vu1`, `cmake -S . -B build-decomp` again.
6. `ninja -C build-decomp rc_revenge_pro`; the oracle: `cmake -S . -B build-oracle -G Ninja && ninja -C build-oracle rc_oracle`.
   Each recompiled-code build takes about 15 minutes.
7. Profile-guided build: configure with `-DRC_PGO=generate`, run a scripted game session, then reconfigure with `-DRC_PGO=use`
   and rebuild (the helper script `tools/pgo.sh` was removed on 2026-11-19). `-DRC_PGO=off` returns to a plain build.

Regenerating the tracked version files (needs both executables, so `game/usa` and `game/eu` set up):
- USA map from a Ghidra export: `tools/filter_function_map.py game/usa/disc/SLUS_201.53 <ghidra>/functions.csv functions_filtered.csv`.
  (`tools/function_map_from_elf.py` on the USA executable alone gives the same functions but without the 5 `entry_*` rows Ghidra adds.)
- Europe: `tools/version_diff.py game/usa/disc/SLUS_201.53 game/eu/disc/SLES_500.77 decomp/generated/eu` (the changed list)
  and `tools/disc_table.py` (the table that moves its data, `decomp/rc_disc_table.inc`).
- Running with the Europe disc: `RC_VERSION=eu` before `tools/play.sh`, `tools/shadow.sh`, `tools/capture_dumps.sh` or
  `tools/oracle.sh` (`-Version eu` for `tools/play.ps1`). `tools/version.sh` holds each disc's paths.

## Compiler findings
- GCC with the profile: menu 45-55 fps. GCC without: 40-43 fps. With VU1 flag skipping added: a steady 60 fps at the menu.
- Clang without a profile: 34-36 fps, and one run froze during a load. Not used.
- `-O2` game code with `-O3` VU1 code gave no gain over `-O1` and `-O2`.
- VU1 flag skipping (`planDeadFlags` in `vu1_recomp`, `PS2X_VU1_DEAD_FLAGS=0` when generating disables it): 744 of 890 FMACs drop
  flags no instruction can see. It applies to programs that never read STATUS. Check it with `PS2X_VU1_VERIFY=1 PS2X_VU1_VERIFY_NOFLAGS=1`.
- Keep `-ffp-contract=off`: the PS2's float results depend on each operation being rounded separately.

## Run-time switches
Set by `tools/play.sh` (which also sets `PS2X_GS_HW=1`, `RC_TRACK_SHADER=1` and the E/R pad bindings): `PS2X_GS_GPU=1`, `PS2X_GS_THREAD=1`, `PS2X_MTVU=1`, `PS2X_VU1_TIMING=0`, `PS2X_EE_HOST_PACING=1`,
`PS2X_GS_SHADER_PRELOAD=0`, `PS2X_GS_SHADER_CACHE=1`, `PS2X_GS_SHADER_CACHE_DIR`.

Do not enable `PS2X_GS_SHADER_PRELOAD`: compiling every cached shader at startup makes the opening video stutter.

Debugging:
- `RC_DEBUG_DUMP=<file>` writes threads, heap, GS registers and `gameframes` lines; `tools/fps.py <file>` turns them into fps.
- `PS2X_VU1_VERIFY=1` runs each VU1 program natively and in the interpreter and compares them. It runs at 2-3 fps by design.
- `PS2X_SCREENSHOT_DIR` and `PS2X_SCREENSHOT_FIELDS` save frames; `PS2X_AUDIO_STATS=1` prints audio rates.
- `RC_AUDIO_TRACE=<file>` (with `RC_AUDIO_TRACE_PCM=1` for `<file>.pcm`) records the emulated sound path: section
  "Native sound batch 1" below; read with `tools/audio_trace.py`; rendered again by `rc_audio_replay` ("Native sound
  batch 2").
- `RC_AUDIO_SHADOW=1|<file>` (test aid): every sdrdrv RPC also runs through the host driver (`SdrdrvHost`) and its
  SPU2 writes, transfers and reply are compared with the emulated path's; `[audioshadow]` lines, and the table in
  `<file>`. "Native sound batch 3" below. The sound is the emulated path's either way.
- `RC_AUDIO=emu|native` (or `audio_engine=` in settings.ini; `emu` the default): `native` plays the sound through
  the host drivers, `Spu2Mixer` and an SDL3 output instead of the IOP interpreter's LIBSD, SDRDRV and MUSICIRX and
  raylib's stream ("Native sound batch 5" below). Native only: `RC_AUDIO_DEVICE_TEST=<seconds>` closes the output
  device at that time as if removed; `RC_AUDIO_BURST_WAIT=0` lets a render fall between the sound RPCs of one frame
  again ("Native sound batch 6"). `PS2X_AUDIO_DUMP=<file.wav>`, `PS2X_AUDIO_STATS=1` and `PS2X_AUDIO_MUTE=1` work
  on both paths.
- `RC_PAD_TRACE=<file>`, `RC_CARD_TRACE=<file>`: every libpad call per logic frame (arguments, return, the 32 bytes
  read), the input snapshot and the throttle reads; every libmc call (arguments, paths, results, data hashes, directory
  entries). `tools/pad_trace_diff.py A B` compares two pad traces (`--card` two card traces, `--summary` one);
  `tools/card_tree.py <folder> [-o file]` lists a card folder as path, size, SHA-256 (`--diff A B`). Section "Pads and
  card PC1: evidence and traces".
- `RC_IOP_PROFILE=1`: the exit report (`[iop-stats]` lines, always printed) adds each IOP module's share of the
  interpreter's instructions and the host time the IOP took per field.
- `RC_IOP=host|emu` (default host): host answers SIO2MAN, PADMAN, MCMAN and MCSERV as loaded without running them;
  `emu` (also implied by `RC_AUDIO=emu` / `audio_engine=emu`) runs them on the IOP as before. Section "Pads and card
  PC2: host modules".
- `tools/audio_compare.py EMU.wav NATIVE.wav [--floor X.wav Y.wav]... [-v]` compares two `PS2X_AUDIO_DUMP` files
  against AUDIO_DESIGN.md 4.1 (per-second RMS, octave bands, clicks); "Native sound batch 6" below.
- `RC_SOUND_MODE=0|1|2` (test aid): the game's sound mode (mono, stereo, Dolby Surround) set at start-up, as a fresh
  card leaves it at stereo; a loaded save sets its own. For Dolby traces of `RC_BOOT_LEVEL` races.
- `PS2X_PAD_SCRIPT` plays scripted input as comma-separated `start[v]:BTN+BTN[:hold]`, where `v` means fields rather than seconds.
- `PS2X_DEBUG_PANEL=1` shows the debugger.
- `RC_RENDERER=vk`: SDL3 window and input, Vulkan presentation, raylib audio only (section "RC_RENDERER=vk" below);
  with `RC_VK_PICTURE=native` the native picture, 3D and 2D (sections "Live 2D" and "Live 3D" below);
  `gs`, the raylib window. Unset: settings.ini's `renderer=vulkan|opengl`, else Vulkan with the full native picture
  (section "Vulkan as the default"; `RC_VK_GPU_GUARD=0`, `RC_VK_GPU_GUARD_TEST_SLOW=<ms>` and
  `RC_VK_TEST_FAIL=init|native` there). `RC_SCENE_LOG=<file>` writes a line at each scene change (game frame,
  input clock, field, seconds, scene) to compare two runs of a recording.
- `RC_VK_GS=on|off`, `RC_VK_VU1=on`, `RC_GS_PATH1_CHECK=1`: with `RC_VK_PICTURE=native` the emulated GS draws nothing and
  VU1 programs are not run; these keep them or count what VU1's output could reach (section "Vulkan R2" above).
- `RC_GS_SURVEY=<file>` records every DMA kick and GS register write by path, per frame and scene (`RENDERER_SURVEY.md`); use it with `RC_TRACK_SHADER=0 PS2X_MTVU=0` (tools/play.sh passes both through), read with `tools/gs_survey.py`.
- `RC_FRAME_RECORD=<file.rcfr>` with `RC_FRAME_RECORD_AT=<trigger>` records the frame record (the DMA kicks, hardware stores and the guest RAM they read, per display cycle) for `rc_replay` and `tools/frame_dump.py`: section "Frame record" below.
- `eeCycle` in the dump is not a reliable speed gauge. Use `gameframes`.
- In zsh, unquoted variables do not word-split, so pass env settings one by one.

## Local changes to the runtime
All are in `third_party/ps2recomp/` (against upstream d06a4ab; see "The runtime" above).
- `gs_frontend.*`: a GIF tag can continue across DMA transfers. Without this, image pixels were read as GS registers.
- `gs_frontend.cpp` (`latchHostPresentationFrame`): reads the display registers after the GS queue drains and retries if
  a swap landed during the copy. Without this, a just-cleared buffer is presented as a black frame.
- `ps2_runtime.cpp` (`UploadFrame`): waits for the VU1 thread before presenting.
- `EeScheduler.cpp` (`hostCatchUp`): host pacing no longer depends on the VU1 thread existing.
- `EeScheduler.cpp` (`callGuestFromNative`): off a fiber (the offline oracle only), resumes an early-returning recompiled function in place and throws instead of yielding.
- `EeScheduler.cpp` (`checkpointFromNative`, 2026-11-16): a scheduling point for native code (`guest_checkpoint()` in `decomp/rc_decomp.h`): charges a call's cycles and, if an interrupt or thread switch is due, yields the fiber with the context at the native return address so the dispatcher runs it first. A guest call to a leaf function never yields by itself, so a native loop polling another thread's flag through one would spin for ever (BackdropDoInitialScreens waiting for the movie). Does nothing off a fiber.
- `EeScheduler.cpp`, `CD.cpp`, `MPEG.cpp` (`fieldRate`, 2026-11-18): the CD stream production and the MPEG picture interval use the display's field rate (50 Hz after a PAL `GsSetCrt`, 59.94 Hz otherwise) instead of always 59.94 Hz, for the Europe version.
- `EeScheduler.cpp` (`dispatchIrq`, 2026-11-18): an interrupt whose handler run is already queued and not started is not queued again (an INTC/DMAC cause is a latch). Events that arrive while the scheduler can't run were each queued as a handler run; when released, each preempted the one before on a new dispatcher thread, and each dispatcher thread takes one of the 22 invocation stacks (0x48000-0x74000) for good. A live shadow comparison of `uncompress` holds the scheduler for ~11 vblanks per level section, so two compares ran out ("EE invocation stack space exhausted") and level loads under `RC_SHADOW` stopped on the loading screen. In ordinary play nothing was queued twice (2 stacks used).
- `ps2_host_platform.h` (`g_vu1ProgramsOff`), `ps2_runtime.cpp` (the MSCAL / MSCNT callbacks), `ps2_memory.cpp`
  (`path1Check`, `vu1MemoryAccess`; 2026-12-08, "Vulkan R2"): a host can have VU1 programs not run (false by default);
  `RC_GS_PATH1_CHECK=1` counts PATH1 packets, their SIGNAL / FINISH / LABEL writes and EE accesses to VU1 memory.
- `ps2_host_platform.h` (`g_rendererSetting`), `ps2_runtime.cpp` (`initialize`, `targetFrameRate`; 2026-12-10,
  "Vulkan as the default"): the settings file's renderer reaches the host's installer (-1 when the file has no line);
  a host whose `open` fails and calls `install(nullptr)` has withdrawn, and `initialize` goes on into the raylib
  window instead of failing (a failed `open` that leaves its hooks installed fails as before); `targetFrameRate()`
  (declared in `include/runtime/ps2_display_options.h`) gives the host loop's frame rate for the slow-GPU guard's
  budget.
- `gs_gl.cpp`, `gs_gl_api_load.inl`: Linux OpenGL context through EGL.
- `gs_gpu_backend.cpp`: the `PS2X_GS_SHADER_PRELOAD=0` switch.
- `iop_memory.h`: IOP heap base 0xA0000, set for this game's modules and sound banks.
- `iop_spu2.*`, `iop_emulator.cpp`: SPU2 IRQ address, which the streamed music relies on.
- `iop_pad.h`: missing `<cstddef>`. `state_io.h`: a form Clang also accepts. `ps2_debug_panel.h`: `PS2X_DEBUG_PANEL=0` hides the debugger.
- `gs/gs_survey.cpp` (2026-11-19, renderer P0 step 1): the GS usage survey, on with `RC_GS_SURVEY=<file>`; hooks in `ps2_memory.cpp` (DMA kicks, chain tags, `submitGifPacket`, the native GIF fast paths, GS privileged register and FIFO stores), `gs_frontend.cpp` (`GS::writeRegister`), `System.cpp` (`SetGsCrt`), `ps2_runtime.cpp` (`Store32/64`: the caller's address). Unset, each hook is one test of a false global. Findings and the record format: `RENDERER_SURVEY.md`; summariser `tools/gs_survey.py`.
- `include/ps2_host_platform.h`, `ps2_runtime.cpp` (`initialize`, `run`, `runHostPlatformLoop`, `UploadFrame`), `ps2_host_input.cpp` (2026-11-19, renderer P0 step 3): host platform hooks. Null unless the game installs them (`platform/vk_host.cpp` for `RC_RENDERER=vk`); then no raylib window, a std::chrono host loop and input through the hooks in raylib's codes. With no hooks every path is the old one (one test of a null pointer per call).
- `Kernel/Stubs/Helpers/Support.h` (`formatPs2StringCore`, 2026-11-19): the guest `printf`/`sprintf` family formats as
  the game's newlib does for conversions newlib lacks: `%a`, `%A`, `%F` and unknown characters print the character
  (padded to the width) and take no argument. Upstream read a double for `%a`/`%F` and copied unknown specs whole. See
  "FrontEndProcess, seed 7170".
- `EeScheduler.cpp`, `ee_scheduler.h` (`freezeClock`, 2026-11-19): while frozen, cycles advance neither the EE clock,
  the EE timers nor the IOP (cap 10 s of EE time). The live shadow comparison freezes it around both runs; see "Frame
  record", the Europe shadow stall.
- `ps2_runtime.cpp`, `ps2_save_state.cpp`, `include/ps2_capture_hooks.h` (2026-11-20, renderer P1 step 4 batch 4): F10 in
  the raylib loop and in `runHostPlatformLoop` calls the frame record's `hotkey` hook; `EeScheduler::serviceStateRequests`
  calls `stateLoading` just before a save state replaces the machine and `stateLoaded` after (both null unless
  `RC_FRAME_RECORD` installs them).
- `ps2_save_state.cpp` (`GSStateAccess::serialize`, 2026-11-20): takes the backend lifetime mutex before the GS state
  mutex, as the presentation latch (`GS::latchHostPresentationFrame`, main thread) does. Upstream's order (state first)
  deadlocked a save against the latch: with the frame record in exact mode a `PS2X_STATE_SAVE_AT` save never finished in
  2 runs of 3 (`playtest2`, field 1700); after the change 3 of 3 saved.
- `ps2_runtime.cpp` (`Store32`): `g_ps2HardwareStoreHook`, null except in the offline oracle, sees each 32-bit store sent to a hardware register and can drop it (the oracle logs them so both runs' DMA kicks are compared).
- `include/ps2_capture_hooks.h` (2026-11-19, renderer P1 step 4 batch 1): the frame record's hooks, null unless `RC_FRAME_RECORD` installs them (one null test per site): `ps2_memory.cpp` (each DMA kick on channels 0-2 with every byte range its stream is read from, GS privileged, VIF1 and GIF register stores, FIFO stores, PATH2 packets, `submitGifPacket`), `ps2_runtime.cpp` (`attach` at the end of `initialize`, the store caller in `Store32/64`, the native GIF fast paths), `System.cpp` (`SetGsCrt`), `gs_frontend.cpp` (`GS::writeRegister`, local->host transfers, and `g_gsRawRegs`: every GS register write kept as written, always on), `ps2_save_state.cpp` (`snapshotGs`: GS memory and registers for keyframes, as a save state takes them). See "Frame record".
- `ps2_save_state.cpp`, `include/ps2_capture_hooks.h` (2026-11-19, renderer P1 step 4 batch 2): `ps2x::savestate::saveGraphics` / `loadGraphics` (the graphics machine's state but GS memory as one versioned blob: GS front end including a GIF tag in progress, which upstream's save state leaves out, backend state, privileged registers and the register shadow, VU1 memory and registers, VIF1 and DMA registers, PATH3 mask and FIFO, pending transfers, the I/O register map) and `ps2x::capture::exactCapable` (bare software GS and no VU1/GIF thread), for the frame record's exact mode and `rc_replay --consumer emu`. Nothing changes when they are not called.
- `vu/ps2_vu1_core.cpp` (`runLoopWith`), `vu/ps2_vu1_impl.inl` (`finishXgkick`), `include/runtime/ps2_vu1.h` (2026-11-20,
  renderer P1 step 8 batch R): **PATH1 is handed to the GS under the rounding mode the VU1 run was entered with.** A run
  sets MXCSR to round toward zero (the VU arithmetic needs it) and XGKICK passed its packet to the GS from inside the run,
  so the software GS (floats on the calling thread, its band and GS threads take the caller's MXCSR) set up and shaded
  every PATH1 triangle truncating and every PATH3 one rounding to nearest. `runLoopWith` keeps the entering thread's
  rounding bits in the interpreter (`m_runRounding`, nested runs restore the outer one) and `finishXgkick` switches to
  them around `submitGifPacket` and back. Effect: the `gs` renderer's software path (and every exact-mode picture) draws
  3D about one level brighter on a third of the pixels (`RENDERER_3D_DESIGN.md` 3.11 and section 17); the GPU back ends
  are unchanged. Not covered: the game's own native VU1 wrappers (`decomp/vu1/track_draw.cpp`, `RC_TRACK_SHADER`, which
  draws through the GL back end) submit their packets themselves inside the run.
- `ps2_runtime.cpp` (the MSCAL / MSCNT callbacks), `include/runtime/ps2_vu1.h` (`ps2x::vu1run`, 2026-11-20, batch R):
  **a VU1 run is no longer cut at 65,536 cycles.** Upstream stopped every run there and never resumed it, which cut
  1,095 water runs of the exact dumps short (the hardware and the C++ references finish them; the longest in the
  dumps is 99,261 cycles). The budget is now `kRunGuardCycles` (2^22, about a frame of VU1 time), a guard for a runaway
  program only; `accountRun` counts runs, the largest, those over the old limit and guard stops (`runStats()`; `rc_replay
  emu` prints them) and logs `[vu1] a run took N cycles` at the first run over 65,536 and each of the first eight guard
  stops. `VU1Interpreter::lastRunCycles()` is the cycles of the last run.
- `include/ps2_runtime_macros.h` (`PS2_VMUL`, `PS2_VMULQ`, 2026-12-06): the operands are clamped as well as the
  product. The VU has no infinities or NaNs; zero times a word with exponent 255 is zero there, and was the largest
  number here. See "Speedometer bar flashed to full".
- `ps2_runtime.cpp` (`run`, 2026-12-06): a test aid, `PS2X_WATCH_RECT=<x0>,<y0>,<x1>,<y1>` (fractions of the window)
  with `PS2X_WATCH_LOG=<file>`: a line per present (present number, field, picture sequence, the rectangle's mean red,
  green and blue, ` jump` when a mean moved by `PS2X_WATCH_JUMP`, default 25, since the present before); a jump also
  saves the window as `watch-<present>.png` in `PS2X_SCREENSHOT_DIR`, at most `PS2X_WATCH_SHOTS` times (default 40; 0
  for none: saving stalls the window for a quarter of a second). Windows, the raylib window only. Off unless both are set.
- `ps2xIOP/include/ps2x/iop/audio_trace.h`, `src/audio_trace.cpp`, hooks in `iop_spu2.cpp` (writes, data port, DMA,
  IRQ, reset, PCM, render time), `iop_emulator.cpp` (`runEeCycles`, `handleRpc` time) and `Kernel/Syscalls/RPC.cpp`
  (the sound RPCs) (2026-12-07): `RC_AUDIO_TRACE`, a test aid; off, each hook is a test of a null pointer. See
  "Native sound batch 1".
- The same files and `iop_spu2.cpp`'s `read16` (2026-12-07, batch 3): `AudioTap` (a listener on the trace hooks, used
  by `RC_AUDIO_SHADOW`; a trace object without a file when only the shadow is on), the register-read hook, trace
  record type 11 (IOP memory an RPC names: ProcBatch's records, from `RPC.cpp`). See "Native sound batch 3".
- `ps2xIOP/include/ps2x/iop/host_sound.h`, `audio_trace.cpp` (the two globals), `iop_spu2.cpp` (`advanceTo`),
  `Kernel/Syscalls/RPC.cpp` (`sceSifLoadModule`, `BindRpc`, `CallRpc`), `ps2_audio.*` and `ps2_runtime.cpp`
  (2026-12-07, batch 5): `g_hostSound` replaces modules and serves SIDs on the host (`[SIF module] load-host`),
  `g_spu2Silent` stops IopSpu2's rendering, `PS2AudioBackend::setHostOutput` keeps raylib's audio device and stream
  closed. All off unless `RC_AUDIO=native`. See "Native sound batch 5".
- `ps2_audio.*` (2026-12-08, batch 7): `PS2AudioBackend::armMark`, the latency mark's two log lines on the emulated
  path (its first sample into the ring in `submitPcm`, and out of it in the stream's callback). Nothing unless
  `RC_AUDIO_MARK` is set. See "Native sound batch 7 (latency)".
- `gs_hw_backend.cpp`, `gs_gl.h`, `gs_gl_api_load.inl` (glBlitFramebuffer and glGetIntegerv, optional loads),
  `include/runtime/ps2_display_options.h`, `ps2_runtime.cpp` (2026-12-07): the render-target renderer draws at the size
  of the picture in the window: a scale per axis, not a whole number, from the window loop's render request
  (`renderRequest`: the picture's place in window pixels plus the overscan crop, `PS2X_GS_HW_TARGET` as a test aid),
  followed at a present by resampling the targets; every use of the old integer scale (vertices, lines, the track
  batch, scissors, render targets sampled as textures, reinterpretation, the 16-bit shuffle, the present) takes the two
  factors; anti-aliasing (`setAntiAliasing`: FXAA, or supersampling resolved by an area filter); the window draws the
  composed picture one to one when it has the requested size. `PS2X_GS_HW_SCALE=<n>` is now a fixed scale (a test
  aid). See "Window-based render resolution and anti-aliasing".
- `include/runtime/gs/gs_types.h` (`GSDrawState::overlay`), `gs_frontend.cpp` (`buildDrawBatch`), `gs_hw_backend.cpp`,
  `include/runtime/ps2_display_options.h`, `ps2_runtime.cpp` (2026-12-07): texture filter options. A primitive whose
  vertices all have Q = 0x3f800001 (the game's 2D overlay marks itself so when an option is on) is flagged as overlay;
  the renderer filters overlay and world textures from GS memory as `setTextureFilters` asks (sharp bilinear, nearest,
  footprint sampling in the shader); `PS2X_GS_HW_OVERLAY_TINT=1` tints marked draws (a test aid). See "Texture
  filtering options".
- Experimental, off by default: God of War's render-target renderer (`gs_hw_backend.cpp`, `gs_texture_store.*`, `gs_gpu_helpers.h`,
  `gs_tri_groups.h`, `gs_upload24.h`, `gs_colour_runs.h`, additions to `gs_gl.h`, `gs_gl_api_load.inl` and `ps2_gs_memory.*`).
  Enable with `PS2X_GS_HW=1 PS2X_GS_HW_SCALE=<n>`.
- `runtime/ps2_test_clock.h`, `runtime/ps2_check_log.h` (new), `EeScheduler.cpp` / `ee_scheduler.h` (`advanceCycles`,
  `waitForEvent`, `processDueDeadlines`), `ps2_host_input.*` (`requestLiveQuit`) (2026-12-16, "The reference corpus"):
  `PS2X_TEST_CLOCK=1` makes the latest vertical blank's EE time the only clock; `RC_CHECK_LOG=<file>` the check lines.
- `ps2xIOP/src/iop_subsystem.cpp` (2026-12-16): the host IOP mode no longer logs "physical IRX unavailable" for modules it
  never looks for.

## Game overrides (`overrides/rc_revenge_pro_overrides.cpp`)
Real disc positions for CD reads, reserved heap and stack layout, MPEG streaming and end detection, `sceGsSyncV` through
the runtime stub (the real one polls INTC_STAT, which is not modelled), `sceGsSetHalfOffset` without the field offset, and
a frame counter on `GfxP2_SwapBuffers`. A wrapper around a function that can block must set `ctx->pc = ra` first.

## Where the time goes (menu, VU1 on its own thread)
VU1 thread about 62% of a core, GS thread about 50% (much of it waiting), game thread about 25%, GIF thread about 18%.
No core is saturated; each frame waits for VU1 and GS work to finish, and a frame that misses the 16.7 ms refresh waits
for the next one.

## Known limits and open questions
- Output is the game's native 240 lines per frame, scaled to the window. The half-line bob is removed.
- Memory card kept between runs (2026-11-25): `tools/play.sh` links `~/.local/share/rc-revenge-pro/<version>/mc0`, `mc1`
  (`RC_CARDS` in tools/version.sh) into its sandbox, which it still rebuilds each run; before, every start wiped the cards.
  Record/replay, `RC_FRESH_CARD=1` and the test scripts (shadow, front_live, tedit_live, capture_dumps) keep clean cards.
  Checked: a save put on the card is found after a restart (`GetDir ... result=1`) and kept.
- Memory card (2026-11-18): saving and loading work through the runtime's sceMc* stubs (files under the sandbox's `mc0`; both cards always present and formatted, commands finish at once). Unformatted, missing or full cards are reached only in the oracle.
- Attract-mode freeze, parked 2026-11-09: one rainy jungle demo (level 3) stops the game in `VfxCallHandlers`. The effects list
  loops because a block is handed out while still on the heap's free list. No double free was detected; a free-list link goes bad
  first, around the `VfxUpdate` and `Vfx2RenderTSFX` temporary allocations. Forcing level 3 alone loads a boat variant without
  rain and does not freeze, so the rain and vehicle choice comes from elsewhere. Next step if it matters in real play: walk every
  heap block's header at each allocation to find the block overwritten, and the allocation just before it.
- Measured performance comes from the attract-mode demo race, not from driven races.
- Game speed is tied to frame rate, so the game runs slower below 60 fps (reported by the user).

### Stub audit (2026-11-09)
`config.toml` replaces 304 game functions with runtime stubs. A counting run through the intro, menu and demo called 52 of them. `sqrt` is the only math stub left: its stub reads a float from f12 while the game's takes a soft-float double in $a0/$a1, but no generated code calls it. `memcpy`, `memset`, `memmove` and `strncpy` were read and look right; the pad, CD, memory card and SIF stubs were not reviewed line by line, and memory card saving is still untested.

### Graphical bugs to check later
- Main menu butterflies and random effect values: fixed 2026-11-09. The runtime `rand` stub returned 15 bits while the game expects 31 and uses `rand() >> 15`, so every random value was stuck. `rand` and `srand` now run the game's own code.
- Races: 2D effects behind vehicles, such as water spray, tire dirt and skid marks, are not drawn properly.
- Other minor graphical bugs the user has seen since the start; details still to be collected.

### State of `PS2X_GS_HW=1`
The God of War render-target renderer now draws this game correctly at 1x and 3x: videos, logos, menu and races. Two fixes were needed:
PABE support (the game's zero-alpha textures rely on it to draw opaque), and presenting from video memory when the displayed buffer was last written by an upload.
After caching uniforms, streaming vertices through one buffer and reading frames back through pixel buffers: about 60 fps at the menu at 1x and 55-59 fps at 3x (one 1x race ran at 23-35 fps). The profile-guided build was trained on the default renderer, so the profile did not cover this code. The window opens at 640x480 and is resizable;
it must be enlarged to show the extra detail. One run stopped at 0 fps during a demo with the heap reading 576 bytes free, like the parked freeze.

### State of `PS2X_GS_VK=1` (ps2-port-engine's Vulkan renderer)
`third_party/port_engine` holds a subset of that engine (MIT), and `rc_backend.cpp` feeds it the raw GIF packets. `PS2X_GS_VK_SCALE=<n>` sets the
internal resolution. On 2026-11-09 the logos, video, loading screen, menu and a race rendered correctly at 1x and 2x.
It is too slow to use yet. With a synchronous read-back: about 22 fps at 1x, 4 fps at 2x. With the asynchronous read-back now in place
(`ReadTargetAsync`): about 27 fps at 1x, 5 fps at 2x, with audio starving at 2x. Each present still blocks for 12 ms at 1x and 46 ms at 2x, so the copy was
not the main cost; where that time goes (recording, or waiting for the GPU) has not been measured. Set aside on 2026-11-09 until more bugs are fixed.
Presenting straight to the window was not tried. The window is a GLFW X11 window under Wayland, so a Vulkan surface would need a child X11 window.

### Native renderer: the vendored RHI (2026-11-19)
`third_party/ico_rhi/` is ico-pc's render hardware interface (`rhi.h`, the dispatcher and the Vulkan backend, MIT,
upstream files unchanged; `VENDORED.md` has the commit, the file list and how the dependencies are found). It is not
linked into the game yet. `tools/rhi_triangle` is its stand-alone check (own CMake project, build folder
`build-rhi`): an SDL3 window, a checkerboard-textured triangle, the backbuffer read back and checked pixel by pixel,
optionally saved as PNG/PPM. `tools/rhi_triangle/run.sh build-rhi` runs it on the RTX 2060 with the validation layer
and synchronisation validation and fails on any validation message or another device. First run: RTX 2060, 120
frames, 0 wrong pixels, 0 validation errors or warnings, clean shutdown. Things learnt: the RHI's clip space is
y-up (it flips the Vulkan viewport), and its binding numbers are slot + 16 for textures, + 32 for samplers. The
validation layer comes from the system package `vulkan-validation-layers` (installed 2026-11-19; the first runs used
another copy of the layer through `RC_VVL_LIB`, which still works where the package is missing: the script writes a
manifest for it into the build folder).

### RC_RENDERER=vk: SDL3 window and input (2026-11-19, renderer P0 step 3)
`RC_RENDERER=vk tools/play.sh [record|replay <name>]` (any run of the game binary; `RC_VERSION=eu` as usual) opens an
SDL3 window with a Vulkan swapchain made by the RHI (`third_party/ico_rhi`) instead of the raylib window. Unset or
`RC_RENDERER=gs`: unchanged.
- **How:** the runtime has host platform hooks (`third_party/ps2recomp/ps2xRuntime/include/ps2_host_platform.h`),
  null by default. `platform/vk_host.cpp`, linked into the game only (not the oracle), installs them from a static
  initializer when `RC_RENDERER=vk`. The runtime then skips `InitWindow` (and the debug UI), still calls
  `InitAudioDevice`, and runs `runHostPlatformLoop` in place of the raylib loop: latest GS picture -> `present`, hold
  the loop to 1/60 s with std::chrono (raylib's `SetTargetFPS(60)`/`EndDrawing` wait; raylib's timer needs its window),
  pump SDL events, `ps2_host_input::sample()`, F5/F9/F11. `ps2_host_input.cpp` reads keys, mouse and pads through the
  hooks in raylib's codes (`GetFrameTime` from the loop's own clock), so `PS2X_BIND_*`, pad scripts, `PS2X_PAD_RECORD`
  and `PS2X_PAD_REPLAY` are the same code in both modes. Game pacing (`EeScheduler`, `PS2X_EE_HOST_PACING`) never
  used raylib and is untouched.
- **What it shows:** not blind after all: the emulated GS still renders (its GL backend makes its own EGL context, on
  the RTX 2060), and the runtime's latched presentation frame (the image the raylib window shows) is uploaded each
  new field into an RHI texture and drawn letterboxed at the display aspect (`platform/present.vert/.frag`, compiled
  by glslangValidator at build time). That is a stand-in until the P1 renderer draws the frame itself.
- **Input:** SDL3 keyboard (scancodes for raylib's key codes, US positions as GLFW), mouse (relative mode for the
  runtime's mouse capture) and up to 4 gamepads in raylib's slot order (lowest free slot at connection; SDL gamepad
  buttons for raylib's face/shoulder/middle/thumb buttons, triggers as buttons above raylib's 0.1 threshold on the
  -1..1 axis, sticks -1..1, no dead zone as raylib).
- **Switches:** `RC_VK_VSYNC=0` (FIFO by default; the host loop is 60/s either way; gone since Vulkan R1, 2026-12-08: the
  settings' V-Sync and frame rate apply), the RHI's `ICO_VK_*` (e.g.
  `ICO_VK_DEVICE`). `RC_VK_VALIDATION=1 [RC_VVL_LIB=<libVkLayer_khronos_validation.so>] tools/play.sh ...` loads the
  Khronos layer with synchronisation validation (play.sh writes the manifest as `tools/rhi_triangle/run.sh` does); on
  close the game logs `[vk-host] closed: N presents, N picture uploads, N skipped; N validation error(s)`.
- **Not in vk mode (stubbed or left out):** the debug panel (`PS2X_DEBUG_PANEL`, rlImGui), the performance overlay's
  drawing (F3), the save-state on-screen message (F5/F9 still save and load), `PS2X_FRAME_TIMES`, the window's
  start-maximised option, the God of War renderer's shared GL presentation (Windows only anyway).
  `PS2X_SCREENSHOT_DIR` saves the GS picture at its own size (e.g. 1280x480 at HW scale 2) rather than the window.
  ESC does not quit in either mode (raylib's exit key is off); closing the window or SIGINT (SDL's quit event) ends the
  run cleanly. Do not combine with `PS2X_GS_VK=1`: port_engine and the RHI share one volk, whose global device
  table each would load.
- **Build:** the game target links `rc_ico_rhi` (SDL3 from the system, Vulkan-Headers and port_engine's `volk::volk`,
  so the program has one volk; `RC_VOLK_TARGET` in `third_party/ico_rhi/CMakeLists.txt`). Adding it changed the game
  target's compile line, so the first build after it recompiles all the recompiled code once.
- **Checks (2026-11-19, RTX 2060 by PRIME offload; RHI log "NVIDIA GeForce RTX 2060 ... device 10de:1f15", GS GL
  "EGL: NVIDIA GeForce RTX 2060"):** `tools/play.sh replay playtest2`, 180 s, `RC_SCENE_LOG`, `RC_DEBUG_DUMP`,
  `PS2X_AUDIO_STATS=1`, default and vk on both versions.
  Scene logs: identical frames, input clocks and scenes in all six runs of a version (USA: frame 1 boot, 5 front end
  at clock 0:255, 657 at 0:907, race scene 3020 at frame 658, clock 1:0; fields of the race start 1520 and 1517 in two
  default runs, 1515 and 1512 in two vk runs. Europe: frames 1, 5, 1166, race at 1167; race field 2013 default, 2009
  vk). Screenshots at field 3000 show the same race moment in both modes; at field 10000 the idle camera differs
  between two default runs as much as between default and vk. Frame rate (`tools/fps.py`): 60.0 every 5 s sample
  in USA, 50.0-50.2 in Europe, both modes. Audio (48 kHz): mean 47,846 produced/s default vs 47,845 vk (USA),
  47,870 vs 47,883 (Europe); 7-9 underruns per run in both modes, all around loads. Validation: 140 s vk run with
  the layer (mapped into the process), 0 errors and 0 warnings; 8,035 presents.
  Live input, no physical pad attached: a uinput virtual Xbox 360 pad and a uinput keyboard (the keys sent only while
  the game logged keyboard focus), recorded with `play.sh record`: all 16 buttons, both triggers, the d-pad and the
  left stick from the pad, and every default key binding plus play.sh's E/R overrides from the keyboard, arrived as
  the expected pad bits and axes.
  Default mode after the change: the default replays above (60.0 / 50.0 fps, same scene logs); the oracle links the
  runtime and overrides, so `--all` with new seeds: USA seed 5150 1632 ok, 0 FAIL, 98 without a setup; Europe seed
  5151 1563 ok, 0 FAIL, 90 without a setup (8 dumps).
- Known, not new: `playtest2` is all epoch 0 and the level load at frame 658 moves the clock to epoch 1, so the replay's
  driving inputs are skipped and the player sits on the grid (both modes); a later recording needs a fresh `record`.

### Frame record (2026-11-19/20, renderer P1 step 4, batches 1-4)
The kick record of `RENDERER_FRAME_RECORD.md`: per display cycle (DISPFB2 store to DISPFB2 store, one shown picture)
every DMA kick on channels 1 and 2 as its registers, every GS privileged / VIF1 / GIF register store, and the 4 KB pages
of guest RAM the kicks read, each stored when it is new or changed (a sparse page shadow), with keyframes (GS memory and
registers, VU1 memory and registers, VIF1) every 300 cycles. Off-line consumers (the readers of renderer steps 5-8)
replay it with the guest RAM rebuilt. Any renderer records in plain mode; exact mode (batch 2: the synchronous software
GS) adds the emulated GS's picture per cycle, its register file before every kick and a hash of every kick's GIF
output, and `rc_replay --consumer emu` replays a dump through the runtime's own VIF1, VU1 and GS bit for bit. Batch 3
adds side tags (below); batch 4 the F10 key, the in-memory ring and the segment break at a save-state load.
- **Record:** any run of the game, e.g.
  `RC_FRAME_RECORD=build-decomp/frame-dumps/l17.rcfr RC_FRAME_RECORD_AT=level:300+120 RC_BOOT_LEVEL=17 tools/play.sh`
  (`RC_VERSION=eu` as usual). Triggers (count in display cycles, default 120): `key[+n]` (the default when
  `RC_FRAME_RECORD_AT` is unset: F10 in the game window starts, F10 again or the count stops, the next F10 records
  again), `ring:<n>` (below), `boot[+n]`, `cycle:<n>[+n]`, `game:<n>[+n]` (game frames since boot), `level:<n>[+n]`
  (game frames since the last level start; not before one), `scene:<hex>[+n]` (the GS survey's scene id).
  `RC_FRAME_RECORD_KEY=<n>` sets the cycles per segment (300; 120 in ring mode). Successive dumps of one run (each F10
  recording, each ring dump) are numbered: `%d` in the name becomes 0, 1, 2...; without `%d` the second and later get
  `-1`, `-2`... before the extension. The game logs `[frame-record]` lines to `session.log`: when it starts (and in which
  mode), each F10, and at the end of a dump sizes by record type and the recorder's time.
- **Ring:** `RC_FRAME_RECORD_AT=ring:<n>` records from boot and keeps the last n display cycles in memory, encoded and
  compressed, whole segments at a time (a segment is a keyframe and the cycles after it; the oldest goes when the others
  hold n), so a dump holds n to n + 120 cycles. F10 writes the ring and a final keyframe to the next numbered file (on the
  writer's thread; the game only takes the keyframe) and recording goes on. Exact mode keeps only the pictures' hashes
  unless `RC_FRAME_RECORD_REF` says otherwise. At every new segment the game logs a `ring:` line (the last segment's
  bytes a cycle by record type, raw and stored, the recorder's time, the ring's memory).
- **F10:** the raylib loop and `RC_RENDERER=vk`'s loop pass it to the capture (a counter the EE thread reads at the next
  cycle close), so the dump ends (or a key recording starts) at a cycle boundary. Keys reach the game only while its
  window has focus. Without a keyboard (scripted checks): `RC_FRAME_RECORD_F10=<cycle>[,<cycle>...]` acts as if F10 was
  pressed at the close of those display cycles; or a uinput keyboard, see "How to take and check a dump".
- **Save states:** loading one (F9, `PS2X_STATE_LOAD_AT`) while recording closes the cycle in progress just before the
  machine is replaced and starts a new segment with a keyframe flagged `afterStateLoad` right after, so a dump that spans
  a load replays and verifies (`rc_replay emu` loads that keyframe instead of comparing against it). The runtime's save
  state serialisation now takes the GS mutexes in the presentation latch's order (it deadlocked the game 2 runs in 3 in
  exact mode when a timed save came due; see "Local changes to the runtime").
- **Exact mode:** `RC_FRAME_RECORD=<file> RC_FRAME_RECORD_AT=<trigger> tools/frame_record.sh [play.sh arguments]`:
  `play.sh` with `PS2X_GS_GPU=0 PS2X_GS_HW=0 PS2X_GS_THREAD=0 PS2X_MTVU=0 RC_TRACK_SHADER=0 RC_VU1_REF=0` (the
  track shader replaces VU1 programs, so it rules exact mode out) and `RC_FRAME_RECORD_STRICT=1` (stop if exact mode is
  not possible). The game runs at about real speed on a race even so (a 120-cycle race dump takes 40-50 s with the
  level load). `RC_FRAME_RECORD_REF=<n>|hash|off`: a stored picture every n-th cycle (default 1; `hash`: only its
  hash; `off`: neither). A pad file outside `decomp/recordings` plays with `tools/frame_record.sh replay <path.pad>`.
  Dumps used for the batch 2 check (both versions): `RC_BOOT_LEVEL=5/17/18/20 RC_FRAME_RECORD_AT=level:300+120`;
  `RC_SKIP_INTRO=1 RC_FRAME_RECORD_AT=game:600+120`; `RC_FRAME_RECORD_AT=boot+900 RC_FRAME_RECORD_REF=10`;
  `RC_BOOT_LEVEL=17 RC_FRAME_RECORD_AT=boot+400` (the loading splash is cycles 1 and 3); the Track Editor with
  `RC_SKIP_INTRO=1 RC_FRAME_RECORD_AT=game:2400+120` and a `tools/tedit_walk.py 1 7000 [eu]` pad. Keep dumps in a build folder or a scratch folder: they hold game
  data and are never committed (`*.rcfr` is ignored).
- **Check and read:** `ninja -C build-decomp rc_replay` (links the runtime and the VU1 library, no recompiled game
  code; one build reads both versions' dumps), then `build-decomp/rc_replay <dump> --verify [--quiet] [--cycles a-b]`:
  per cycle and in total the kicks, stream bytes, DMA tags, pages, stores; `--verify` walks every kick's DMA chain over
  the rebuilt RAM with the host's walker (`render/record/chain_walk.cpp`) and must reproduce every recorded stream
  hash, read no page the dump lacks, and find no `ODD` event (traffic outside the planned kicks; the two start-up VIF1
  FIFO stores are counted apart). Exit 0 pass, 1 fail, 2 unusable dump. `tools/frame_dump.py info|list|kick|tags|png|
  verify <dump> ...` (standard library only) prints the header and sizes, the events of a cycle, one kick with its first
  stream bytes, and checks every chunk's CRC and the index.
- **Emulated replay:** `build-decomp/rc_replay <dump> --consumer emu --verify` builds a headless runtime (as the oracle
  does: no window, no ELF, no game code; forced to the bare software GS), loads each keyframe's `EMUS` (the runtime's
  graphics state, `ps2x::savestate::saveGraphics`) and `GSVR`, and re-makes every recorded page, store and kick. On an
  exact dump it must reproduce every kick's GIF output (hash and length), the GS register file before every kick,
  every picture's hash and every stored picture byte for byte, and all 4 MB of GS memory and the register file at
  every later keyframe and the final one; the first difference is named by cycle and kick. `--cycles a-b` replays from
  the segment's keyframe and writes pictures from a on; `--png <dir>` writes the replayed pictures (on a mismatch also
  `_ref` and `_diff`); `--picture-before <cycle>:<kick> <out.png>` the frame buffer (FRAME_1) just before a kick;
  `--path1 <cycle>:<kick> <out.bin>` the GIF bytes a kick produced; `--kick-hashes` a GS memory hash after every kick
  (for bisection); `--fault page|kick|hw:<cycle>[:<n>]` plants one fault (a flipped byte in the cycle's first page,
  a dropped kick, a store with bit 0 flipped) to show the checks catch it. The last line is `replay digest <hash>`:
  two replays (or `PS2X_GS_BANDS=1` against the default band count) must print the same. A plain dump replays without
  verifying.
- **Re-referencing** (renderer P1 step 8 batch R, 2026-11-20; `RENDERER_3D_DESIGN.md` section 17):
  `build-decomp/rc_replay <exact dump> --consumer emu --rereference <out.rcfr>` replays the whole dump on this build's
  machine and writes a copy whose references are that machine's: every `KICK`'s register file and GIF hash and length,
  every `END.refHash` and `REFI`, and the `GSVR`, `GSRG`, `VU1M`, `VU1R`, `VIF1` and `EMUS` of every keyframe but the
  first and those after a save-state load (the machine runs on through them; `GSPR` and `TAGP` are kept). Everything
  the game sent is copied. The header gets `kFileRereferenced` ("exact, re-referenced") and the first cycle a `NOTE`
  naming the build. It prints what changed and a difference histogram of the stored pictures. Use it after a runtime
  change that changes what the machine draws; then `--consumer emu --verify` must pass on the copy. **The 67 exact
  dumps were re-referenced on 2026-11-20 (PATH1 rounding, no cut VU1 runs) and are at their old paths; the originals
  are under `build-decomp/frame-dumps/pre-r/` and `build-eu/frame-dumps/pre-r/` (same relative paths) until step 8 is
  closed.** A dump recorded by a game built after batch R needs nothing: the recorder's machine is already the new one.
- **Side tags** (batch 3; `render/gfx/tags.h`, `RENDERER_FRAME_RECORD.md` sections 5 and 15): native code marks what
  it puts into the frame's packets. `rc::gfx::Span2D` / `SpanChain` open a begin anchored to the 2D packet's write
  position / the next chain slot and close it at scope end; `SpanKicks` labels the kicks made while it is open;
  `scene()` / `view()` set frame state. Sites so far: `Scene` (the swap override), `View` (`MainGameProcess`), kick
  labels (K1, K2, flip, texture upload, animated texture, backdrop, movie picture), `Draw` spans in `TRdr_VUShape`,
  `Rdr_VUSkin` (chain) and `FontPrint` (2D), `Hud` spans in the HUD panel functions. The recorder resolves anchors at
  the kick into each `KICK`'s spans (stream offsets) and labels; the dump holds `TAG` records, `TNAM` (names) and
  `TAGP` (tags waiting at a keyframe). Rules for a new site (they keep the oracle and the game untouched): only in
  native code after `RC_DIVERT_IF_CHANGED`; arguments from values the function has, built under `rc::gfx::live()` or
  by a `Span*` constructor; nothing written to guest RAM, no guest call, no hardware access. `RC_GFX_TAGS` is 1 only
  for the game target's build of the native and override sources (CMake generator expression), so the oracle compiles
  every tag to nothing; comparisons switch the channel off (`setComparing` / `setInComparedNative` in
  `rc_decomp.cpp`). The channel is on while `RC_FRAME_RECORD` is set (`RC_FRAME_RECORD_TAGS=0`: off). In the Europe
  build the changed functions run recompiled, so `View`, `Hud`, the animated-texture and backdrop labels are missing
  there. Read them: `build-decomp/rc_replay <dump> --verify` prints tags by kind, kicks by label, spans by tag and
  kick and unresolved anchored tags, and checks each span against the walk (stream offset delivers the tag's guest
  address, begin and end in one kick); `tools/frame_dump.py tags <dump> <cycle>` lists a cycle's tags decoded, each
  kick's labels and spans (stream offset of stream size, guest address), pairs and unresolved tags.
- **Container test:** `ninja -C build-decomp rc_record_test && build-decomp/rc_record_test <scratch folder>` writes a
  synthetic dump (chains with every tag kind, the scratchpad, wrap at the end of RAM, two segments), reads it back,
  cuts it at five points (each reads up to its last whole chunk) and checks a flipped byte and a dropped page are
  caught; (batch 4) a ring of 5 cycles in 3-cycle segments dumped twice, each dump read back whole.
- **How to take and check a dump** (batch 4):
  1. Glitch hunting in normal play: `RC_FRAME_RECORD='build-decomp/frame-dumps/ring%d.rcfr' RC_FRAME_RECORD_AT=ring:300
     tools/play.sh [replay <name>]` (any renderer, `RC_RENDERER=vk` too); press F10 after the glitch. A plain-mode dump:
     `build-decomp/rc_replay build-decomp/frame-dumps/ring0.rcfr --verify --quiet` must end `PASS` (A1), and
     `tools/frame_dump.py verify <dump>` must say `ok`.
  2. For the emulated replay record in exact mode: `RC_FRAME_RECORD=... RC_FRAME_RECORD_AT=ring:300
     tools/frame_record.sh [replay <name>]` (or `key`, or any trigger), then `build-decomp/rc_replay <dump> --consumer emu
     --verify --quiet` must end `PASS` (A2: every kick's GIF output, register file and picture hash, GS memory at every
     keyframe but those after a state load, and the final one).
  3. F10 without a hand on the keyboard: a uinput keyboard (`python-evdev`; `/dev/uinput` is writable for the user)
     pressing F10 every few seconds until `session.log` shows `[frame-record] F10`; a press counts only while the
     game window has keyboard focus.
- **Code:** `render/record/` (format, consumer interface `rc::rec::Consumer`, page tracker, chain walker, writer
  (batch 4: also the ring, `Writer::Ring`), reader, `capture.cpp` = the hooks, cycles, triggers, F10 and state loads, linked into the game only and installed only when
  `RC_FRAME_RECORD` is set; `emu_state.cpp` = keyframe state from and into the runtime; `picture.h` = the reference
  picture's read-out), `render/gfx/tags.{h,cpp}` (the tag channel, in `rc_record`) and `decomp/rc_gfx_tags.cpp` (the
  game's anchor readers), `tools/rc_replay/` (`emu.cpp`: the emu consumer), the runtime's
  `include/ps2_capture_hooks.h` (above, "Local changes to the runtime"). The oracle links none of it.
- **Europe shadow stall at the level-load movie (found by batch 3's check; fixed 2026-11-19).** The Europe sampled
  shadow run (`RC_VERSION=eu RC_SHADOW_RATE=20 RC_SHADOW_FIRST=1 tools/shadow.sh 17 115 0`) stopped after about 140
  compares (last log line the movie's `sceMpegAddBs`); it ran to 2,594 on 2026-11-18 (TEDIT part 2). Culprit:
  LEFTOVERS (cc8964c), which made `BBLoad` native; with `RC_DECOMP_SKIP=BBLoad` (or `uncompress`) HEAD ran normally,
  with any other LEFTOVERS function skipped it still stalled. Cause: a shadow-harness problem, not a native difference.
  The game had not frozen in the movie: gdb showed the game thread in `FrontEndInit` -> `CarouselSetUp` -> a compared
  `ObjectCreate`'s original, spinning in `TaskCachedInsert` with checkpoints held, inserting a task at time -554
  (`gameTimer.time`) below the list's header (-1), so the backward search circles the list for ever. The clock had gone
  backwards: (1) `BBLoad`'s `uncompress` call is compared; the comparison runs the original with checkpoints held,
  and the scheduler still counted its cycles, so timer 0 ran about 0.55 s past its compare while its interrupt
  waited. (2) The native `BBLoad` and the native front-end code after it reach no scheduling point, so the interrupt
  was still pending when `FrontEndInit`'s `TimerSetup` read the clock. (3) In Europe `SysTimerGet` is a changed
  function and runs recompiled: it reads the count and `tickTime`, then calls `__divdi3`, a scheduling point where the
  late interrupt ran; `SysTimerHandler` adds only the compare value to `tickTime` and zeroes the count, dropping the
  overrun, so `TimerSetup` saw 1554 ms and the `TimerGet` right after it 1000 ms. USA's native `SysTimerGet` has no
  scheduling point inside, and before LEFTOVERS the recompiled `BBLoad` serviced the interrupt right after the
  comparison. Fix: a live comparison takes no emulated time. The runtime's `EeScheduler::freezeClock` (nested) stops
  `accountCycles` from advancing the EE clock, the EE timers and the IOP; `runOriginal` and `runComparedNative` in
  `rc_decomp.cpp` freeze it in the game (not in the offline oracle) while they run with checkpoints held. A frozen
  stretch over 10 s of EE time (code waiting for time to pass) lets time pass again with a warning. After the fix:
  Europe 2,551 compares, USA 2,539 (2,565 before), only the known `TaskProcess`, `InputSnapshot` and `AIControl`
  (`svGlob`'s pad byte) artefacts; `--all --seed 8282` USA 1632 ok, 0 FAIL; Europe `--seed 8283` 1563 ok, 0 FAIL (8
  dumps). The `playtest2` replays were not re-run (stopped for a reboot); without `RC_SHADOW` no comparison runs, so
  the clock is never frozen and normal play is unchanged.
- **Sizes and cost** (plain mode, both versions; details in `RENDERER_FRAME_RECORD.md` 6.3): a race cycle 0.46-0.54 MB
  raw, 86-102 KB stored; front end 0.29-0.34 MB / 63-75 KB; a movie picture 0.35 MB / 93 KB; a keyframe 4.1 MB raw,
  1.2-1.4 MB stored; 120 race cycles 14-18 MB on disc, `boot+900` 72-80 MB. The recorder costs the EE thread 2.6-6.8 ms
  a cycle while it records (page compare and the stream hash; compression runs on its own thread). Measured with the
  ring in normal play (batch 4, A9 in `RENDERER_FRAME_RECORD.md` 6.3): 63-75 KB stored a cycle (front end, race),
  2.9-4.2 ms on the EE thread a cycle on average (largest 14 ms), `ring:300` 22-37 MB of memory (peak 44 MB), no frame
  rate lost (60.0 / 50.0 fps).

### Shadow texture memory and decode (2026-11-20, renderer P1 step 5)
The host's copy of GS texture memory and the texture decode the Vulkan renderer will draw from (`render/tex/`, library
`rc_tex`), and `rc_replay`'s `tex` consumer that proves them on dumps. Design, results and what it changed in the plan:
`RENDERER_FRAME_RECORD.md` section 17; the alpha histogram and the PABE answer: `RENDERER_PLAN.md`, step 5.
- **What it is:** `GsMemory` holds 4 MB in the GS's own layout and takes host-to-local transfers (BITBLTBUF, TRXPOS,
  TRXREG, TRXDIR, IMAGE data) in CT32, CT24, CT16/16S, T8 and T4; each 256-byte block remembers the last transfer that
  changed it. `TexShadow` is the `rc::rec::Consumer` that feeds it from the PATH3 kicks (DMA channel 2, normal mode or
  chain) through `GifWalker`. `decodeTexels` / `Clut` turn a TEX0 (and MIPTBP level) into RGBA8 with the GS's raw
  alpha; `TextureCache` keys textures by place, format, size and palette and decodes one again only when a block of
  its texels or palette changed (its `generation` tells an uploader what to refresh). Nothing of it is linked into the
  game or the oracle yet.
- **Self test:** `ninja -C build-decomp rc_tex_test && build-decomp/rc_tex_test decomp/generated/gs_tables.bin` (the
  layout against the runtime's tables, 600 random uploads in six formats against a model built from those tables, the
  GIF walker, CLD, decode of every format, mip levels, the cache; must end `PASS`). `rc_tex_test bench` times a 64x64
  upload and decode per format.
- **Shadow check on a dump** (any dump; exact-mode ones are judged):
  `build-decomp/rc_replay <dump> --consumer tex --verify --quiet` applies every transfer and must equal `GSVR` on all
  texture blocks (0x1e00 up, 2,228,224 bytes) at every later keyframe and the final one, and have the recorded
  BITBLTBUF/TRXPOS/TRXREG/TRXDIR before every kick; it takes a few seconds. Without `--quiet` it prints each
  cycle's transfers, how many changed memory, and the textures decoded.
- **Behind the emulated GS:** add `--with-emu` (it replays the dump as `--consumer emu` does, about 10 cycles a
  second): texture memory is compared with the emulated GS's after every kick, every texture a draw of any path names
  is decoded, and at the end each decoded texture (mip levels too) is compared texel for texel with what the emulated
  rasteriser samples from it (a point-sampled DECAL sprite into the emulated frame buffer, read back). It prints the
  alpha summary (textures with a texel alpha above 0x80, as decoded when drawn with), the draw states with how many
  primitives could put a source alpha of 0x80 or more on the colour output, the mipmapped textures, and the cost per
  cycle. `--png <dir>` writes the decoded textures.
- **Decode against the track viewer:** `python3 -I tools/tex_check.py game/usa/disc decomp/generated/gs_tables.bin
  build-decomp/rc_tex_test` (`game/eu/disc` for Europe): every texture the level files' worlds and placed objects list,
  decoded by `tools/bbk_export.py` and by `render/tex` from the file's GS memory image, byte for byte; also each
  level's textures with alpha above 0x80.
- **Planted faults** (`--fault`, to show the checks fail): `transfer:<cycle>:<n>` (transfer n of the cycle loses its
  data), `kick:<cycle>:<n>` (the shadow skips a kick), `swizzle:<cycle>:<bits>` (two entries of the 32/16/8/4-bit
  column table swapped from that cycle on), `decode:0:<bits>` (the same swap made only before the final decode, with
  `--with-emu`). A dropped animated-texture upload heals at the next cycle (the game uploads it again), so it shows
  only in the per-kick comparison of `--with-emu` or at the dump's last cycle; a dropped load-time transfer stays.
- **Dumps used** (exact mode, `RC_FRAME_RECORD_REF=hash`, both versions, in `build-decomp/frame-dumps/s5/` and
  `build-eu/frame-dumps/s5/`): `RC_BOOT_LEVEL=<1..24> RC_FRAME_RECORD_AT=boot+700` (the level load with its splash, then
  the demo race; keyframes at 300 and 600), `RC_SKIP_INTRO=1 RC_FRAME_RECORD_AT=boot+900` (the front end from its load),
  `RC_FRAME_RECORD_AT=boot+900` (logos, the publisher movie, the title, the first attract demo), the Track Editor
  (`RC_SKIP_INTRO=1 RC_FRAME_RECORD_AT=game:1900+700 tools/frame_record.sh replay <pad>` with a `tools/tedit_walk.py 1
  7000 [eu]` pad). 4.8 GB in all; they are not committed and can be deleted (each takes about a minute to record).
- **Result:** all 54 dumps pass alone and behind `emu`; no texture has a texel alpha above 0x80 when drawn with and no
  draw a vertex alpha above 0x80 (the GS survey's count of those was its counter's artefact), and the PABE states'
  alpha test discards every pixel PABE would blend, so PABE needs no special handling in the Vulkan renderer.

### Uploads into the frame buffer and the flip (2026-11-20, renderer P1 step 6)
The displayed picture built from host-to-local transfers into frame memory and DISPFB2, on the CPU and through the
RHI (`render/blit/`, libraries `rc_blit` and `rc_blit_vk`), and `rc_replay`'s `blit` consumer that checks it on dumps.
Design and results: `RENDERER_FRAME_RECORD.md` section 18. Nothing of it is linked into the game or the oracle.
- **What it is:** `FrameBlit` (a consumer on step 5's shadow of GS memory) follows DISPFB2 and at each cycle's close
  reads the 640 x H rectangle it shows, R G B A as stored. `GsMemory::trackOrigins` keeps, per 32-bit word, whether it
  was loaded, uploaded (CT32) or possibly drawn (FrameBlit marks a PATH3 draw's frame and Z pages, or all memory for a
  VIF1 kick or a draw whose context is unknown), so a picture is *upload-only* (logos, movie pictures, the loading
  splash) or *not applicable* (steps 7-9). `BlitPresenter` uploads the picture into an RHI texture, draws it one texel
  a pixel with the presentation transform (R, G, B as stored, alpha 255) into an off-screen target and reads it back.
- **Check on a dump** (exact dumps are judged): `ninja -C build-decomp rc_replay`, then
  `__NV_PRIME_RENDER_OFFLOAD=1 __VK_LAYER_NV_optimus=NVIDIA_only build-decomp/rc_replay <dump> --consumer blit
  --verify --quiet [--validation]`: every upload-only picture must equal `REFI` byte for byte (or `END.refHash` where
  the dump kept only hashes), the GPU's read-back the reference with alpha 255, the GPU's uploaded texture the CPU
  picture, and DISPFB2's FBP the recorded one in every cycle; it prints the classes, the runs of cycles
  (`U` upload-only, `-` not applicable), the cost, and must end `PASS`. A few seconds a dump (a headless Vulkan device
  on the RTX 2060; `--no-gpu` for the CPU alone; `--validation` loads the Khronos layer, 0 errors expected). Without
  `--quiet` each cycle's transfers, draws and picture origins are printed; `--png <dir>` writes the upload-only
  pictures (and the reference and the GPU's picture on a mismatch).
- **Planted faults:** `--fault tile:<cycle>:<n>` (transfer n of the cycle dropped: a movie tile), `dispfb:<cycle>`
  (DISPFB2's FBP xor 0x50), `byte:<cycle>:<pixel>` (a displayed byte flipped in the shadow's memory),
  `gpubyte:<cycle>:<pixel>` (flipped in the GPU's upload only).
- **Dumps:** step 5's (`frame-dumps/s5/`, hash references) and two per version with every reference picture
  (`frame-dumps/s6/`: `RC_FRAME_RECORD_REF=1 RC_FRAME_RECORD_AT=boot+900 tools/frame_record.sh`, and the same with
  `RC_BOOT_LEVEL=17` and `boot+400`; 0.2-0.33 GB each, not committed). All pass on both versions (section 18.2).

### The 2D packet: reader, draw list, encoder (2026-11-20, renderer P1 step 7 batch 1)
PATH3's packets (the flip's clear and the 2D packet K1) read into a draw list per display cycle (`render/gs2d/`, library
`rc_gs2d` on `rc_tex`), and `rc_replay`'s `gif2d` consumer that checks it on dumps. Design: `RENDERER_2D_DESIGN.md`;
what was built and the results: its section 14. Nothing of it is linked into the game or the oracle.
- **What it is:** `Gif2dReader` (an `rc::rec::Consumer`) owns step 5's `TexShadow` and `TextureCache`, keeps one GS
  register file with a provenance per register (stream, seeded from a recorded file, default, unknown), assembles
  primitives as the GS does (XYZ3 / ADC vertices included) and emits `STATE` (the 128-byte `GsState`, only when it
  changes), `TEXTURE` (a cache entry's texels when its generation was not sent yet), `SCREEN_PRIMS`, `CLEAR` and scope
  commands (side-tag spans) into `DrawList` (`gs_state.h`). `planState` (`gs_plan.h`) derives the drawing decisions
  and guards; `encodeDrawList` (`gs2d_encode.h`) writes a list back as GIF packets.
- **Check on a dump** (exact dumps are judged): `ninja -C build-decomp rc_replay`, then
  `build-decomp/rc_replay <dump> --consumer gif2d --verify --quiet` (check (a): every register the reader knows equals
  every kick's recorded register file; a second or so a dump), and
  `build-decomp/rc_replay <dump> --consumer gif2d --with-emu --verify --quiet` (check (b): every drawing PATH3 kick is
  replaced by its draw list encoded back into GIF packets in front of the emulated GS; `emu --verify` must still hold
  for every picture, every register file before a kick and GS memory at keyframes and at the end; about as fast as
  `--consumer emu`). Both end `PASS`. The output names the registers a VIF1 kick changed, the draws that needed a
  seeded or default register (by register, and whether the default would have been right), the guards that fired,
  and with `--with-emu` the kicks substituted. `H` lines are the tables of the design's section 3 counted from the
  draw lists (`python3 tools/gif2d_agg.py <outputs>` sums them; `--no-tables` leaves them out); `gif2dstat` remains
  the measuring tool they are compared with.
- **Planted faults:** `--fault reg:<cycle>:<addr>` (every write of GS register `addr`, decimal, in that cycle is lost:
  (a) fails at the next kick), `prim:<cycle>:<n>` (primitive n of the cycle left out of the encoded stream: (b)),
  `field:<cycle>:<k>` (`GsState` field k, `gs2d_encode.h` `GsField`, written as 0 in every `STATE` from that cycle on:
  (b)).
- **Dumps:** step 5's (`frame-dumps/s5/`), step 6's (`frame-dumps/s6/`) and step 4's exact ones (`b4-key*`, `b4-x2-*`),
  both versions. Plain dumps run without judging (no recorded register files).

### The 2D packet on Vulkan: model, Gs2dVk, rc_gs2d_test (2026-11-20, renderer P1 step 7 batch 2)
The draw list of batch 1 drawn through the vendored RHI (`render/gs2d/gs2d_vk`, library `rc_gs2d_vk`), the CPU model of
the reference's pixel pipeline (`render/gs2d/gs_model`, in `rc_gs2d`) and their test, `rc_gs2d_test`. Design and results:
`RENDERER_2D_DESIGN.md` section 15. Nothing of it is linked into the game or the oracle.
- **What it is:** `Gs2dVk` replays TEXTURE / STATE / SCREEN_PRIMS / CLEAR into two RGBA8 targets (FBP 0x0, 0x50) and a
  D32F depth (Z * 2^-24). Each primitive is a 44-word record in one storage buffer; `gs2d.frag` computes the software
  GS's per-pixel arithmetic from it (weights in doubles, needing `shaderFloat64`, the RHI's `RC:` edit in
  `third_party/ico_rhi/VENDORED.md`), the blend is fixed function with dual-source factors, 288 pipelines are made at
  start, lines become one point a pixel, RGB_ONLY with Z write is two draws per group of non-overlapping primitives.
  `seed()` / `readColour()` / `readDepth()` / `probe()` serve the tests and check (c).
- **The exact blend (batch 4b, 2026-11-20, `RENDERER_2D_DESIGN.md` sections 18-19):** where the device has dynamic
  rendering local read (`RhiLimits.localRead`: the RTX 2060 and the Vega), the plans with a fractional blend factor
  (text `0x09`, panels `0x01`, dimming boxes `0x21` FIX f, ...) are drawn by 64 READ pipelines: blend off, the
  `GS2D_DSTREAD` build of `gs2d.frag` reads its own pixel as an input attachment and computes the GS rule in
  integers; their batches are cut into groups of non-overlapping primitives with a by-region barrier
  (`rhi_cmd_local_read_barrier`) before each group, and the passes are begun readable. Everything else stays fixed
  function in the same pass. `Gs2dVk::Options::blend`: `kBlendAuto` (default: the read where available),
  `kBlendFixed` (fixed function with the source bias, now on by default: divergence D-2D-1), `kBlendRead`.
  Result: every plane equal to the emulated GS in every test and on every exact dump.
- **Check:** `ninja -C build-decomp rc_gs2d_test` (also builds in `build-eu`), then `__NV_PRIME_RENDER_OFFLOAD=1
  __VK_LAYER_NV_optimus=NVIDIA_only VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true build-decomp/rc_gs2d_test [--validation]
  [--quiet] [--only model,T1,...,T8] [--blend read|ff|both] [--no-faults]`: the model's self-check, T1-T8 through
  the emulated GS (the runtime's `GS` alone), the model and Vulkan, then the planted faults (each must fail its
  test). `--blend both` (the default with local read) runs T1 in read mode (equality) and fixed function with the
  bias on and off (D-2D-1's bound), T2 in both; T3-T6 and T8 in read mode. About 6 min with the validation layer;
  ends `PASS` on the RTX 2060. With `--validation` it first checks that synchronisation validation is on (a planted
  hazard must be reported; `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true` turns it on). `--only blenddbg` prints a small
  table of the fixed-function blender's results.
- **Learnt:** the float division in a shader is not correctly rounded on the RTX 2060 (1/Q in double instead); the
  double multiply and its rounding to float are; `rhi_readback_texture` reads a D32F depth back. The fixed-function
  blender takes the source and the dual-source factor at 8 bits (hence the read). A by-region local-read barrier
  costs about 20 us on the RTX 2060 (batch 4b). Synchronisation validation (layer 1.4.363) does not model
  input-attachment reads under local read: a missing barrier is caught by the pictures (T8, check (c)), not by the
  layer.
- **The RHI edit and the game:** `rc_ico_rhi` changed, so the games were rebuilt (nothing else in them changed) and
  checked (2026-11-20): `tools/oracle.sh --all` USA seed 7311 1632 ok, 0 FAIL, 98 without a setup; Europe seed 7312
  1563 ok, 0 FAIL, 90 without a setup; `tools/play.sh replay playtest2` (70 s, `RC_SCENE_LOG`): USA race scene 3020
  at frame 658, Europe at 1167; `RC_RENDERER=vk RC_VK_VALIDATION=1` USA: scene 3020 at frame 658, 3,762 presents,
  0 validation errors.

### Check (c): the 2D packet on Vulkan against the emulated GS (2026-11-20, renderer P1 step 7 batch 3)
`rc_replay`'s `gif2d` consumer with `--vk` (`tools/rc_replay/gif2d_vk.{h,cpp}`): every drawing PATH3 kick of a dump
(the flip's clear and K1) drawn through `Gs2dVk` over the emulated GS's own frame and Z buffers and compared with what
the emulated GS drew. Design 10.3; what was built and the results: `RENDERER_2D_DESIGN.md` section 16. Nothing of it is
linked into the game or the oracle.
- **Run:** `ninja -C build-decomp rc_replay`, then `__NV_PRIME_RENDER_OFFLOAD=1 __VK_LAYER_NV_optimus=NVIDIA_only
  build-decomp/rc_replay <exact dump> --consumer gif2d --vk --verify --quiet [--vk-blend read|ff|both] [--vk-bias
  off|on|both] [--validation] [--no-tables]` (implies `--with-emu`, so checks (a) and (b) run in the same pass). Ends
  `PASS` or `FAIL`; 1.5-3 min a 700-cycle dump with the validation layer, about 10-13 ms of wall time a kick per
  setting (seed, draw, read-back). `rc_replay` does not depend on the game version; it is built in both trees
  (`build-eu/rc_replay` is current since batch 4b) and either serves both versions' dumps.
- **Settings (batch 4b):** `--vk-blend read` (default where the device has local read): the exact blend, pass = every
  pixel equal in R, G, B, A and Z; `ff` (default without local read): fixed function, D-2D-1's bound below, with
  `--vk-bias` (default `on`); `both`. Report lines per setting: `(c) <setting>: GPU time of the draws ... ms a kick`
  (timestamps around the kick's passes) and the wall time; `(c) read: ... reading primitives in ... groups, ...
  barriers; largest in a kick ...`.
- **What it does:** at each drawing kick the consumer (in front of `emu`) reads the colour target(s) the kick draws
  into (CT32, FBP 0x0 / 0x50, 640 x 256) and the Z buffer (ZBP 0xa0, the Z32 layout now in `gs_layout`, low 24 bits)
  from the emulated GS memory; `emu` runs the kick and calls back (`Emu::setAfterKick`); the same planes read again are
  the reference. For each bias setting (`--vk-bias off|on|both`, default both) the targets and depth are seeded, the
  kick's commands (with the state in force and every TEXTURE not yet uploaded) are drawn and read back. Pass per pixel:
  alpha and Z equal, R/G/B within `-L..+2L` (bias off) or `-L..+L` (bias on), L = inexactly blended primitives
  covering the pixel (D-2D-1). Guards firing also fail it.
- **Report lines:** `(c) L ...` (the largest L and pixel-kicks by L), per bias `(c) bias off|on ...` (pixels compared,
  equal, within the bound, out of it; alpha and depth differences; the worst differences and where; the largest
  |d|/L), and tab-separated `C` lines: per bias the difference histogram by draw state (the state of the last inexact
  primitive over the pixel; `L=0` where none) and by L. `FAIL (c)` lines name the cycle, kick, pixel, the three values
  and every primitive over the pixel; `--vk-png <dir>` writes the first failing kick's before / Vulkan / reference /
  difference pictures.
- **Planted faults:** `--vk-fault atst-less|drop-fail|split-per-batch|z-gequal|fix|colour-swap|no-half-pixel|
  bias-always|texel-row|no-barrier|one-group|texa` (comma-separated; `Gs2dVk::Fault`, and `texa` the reader's;
  `no-barrier` and `one-group` act in read mode).
- **Z layouts:** `gs_layout` has Z32/Z24/Z16/Z16S (the colour twin's block order with the top two block bits
  inverted), checked by `rc_tex_test` against the runtime's tables: `tools/gs_tables_export.cpp` now also writes CT16S
  and the Z formats into `decomp/generated/gs_tables.bin` (rebuild it with the command in that file's header).
- **Result (2026-11-20):** all 67 exact dumps of both versions (s5, s6, the exact b4 ones) `PASS` with both bias
  settings and the validation layer on (0 errors): 88,421 kicks, alpha and Z equal everywhere, largest L 7, worst
  -1..+2 (bias off) / -2..+1 (on); bias on 82.3 M differing channels against 93.0 M off. Tables and the faults:
  `RENDERER_2D_DESIGN.md` 16.2-16.3.
- **The game:** nothing new links, but the CMake re-run regenerated a shader header by timestamp and relinked
  `rc_revenge_pro` in both trees, so the checks were run: `tools/oracle.sh --all` USA seed 7331 1632 ok, Europe seed
  7332 1563 ok, 0 FAIL; `playtest2` scene 3020 at frame 658 (USA) and 1167 (Europe).
- **Result with the exact blend (batch 4b, 2026-11-20):** all 67 exact dumps `PASS` in read mode with the validation
  layer and synchronisation validation (0 errors): 88,421 kicks, 14.49 G pixel-kicks, **every pixel equal** in R, G,
  B, A and Z. The fixed-function fallback (`--vk-blend ff`, bias on) passes D-2D-1's bound on `s5/front`, `boot`,
  `tedit`, `l17` of both versions. In read mode the faults fail on the front end (FIX off by one on 6.1 M pixels, the
  barrier left out on 0.98 M, a batch as one group on 71 K). Cost: the draws take about 6x fixed function's GPU time
  on menu kicks (largest 3.6 ms; ~20 us a barrier), 1.5x in races; open (`RENDERER_2D_DESIGN.md` 19.5). Runner used:
  each dump's command line as above with `--vk-blend read --validation`, 4 at a time, 33 min. The game relinked (CMake re-run, `git describe` in
  `capture.cpp`): `tools/oracle.sh --all` USA seed 7451 1632 ok, Europe seed 7452 1563 ok, 0 FAIL; `playtest2` scene
  3020 at frame 658 (USA) and 1167 (Europe). Under heavy CPU load (the oracle running) the replay drifts: one Europe
  run reached the race at 1168; run it on an idle machine.

### VIF1 and PATH1 survey: vifstat (2026-11-20, renderer P1 step 8's design)
`rc_replay <dump> --consumer vifstat [--with-emu] > out.txt`, then `tools/vif_agg.py out1.txt out2.txt ...` (sums the
`V <category> <key> <n> <m>` lines, takes the maximum of the `X` lines; `--per-dump "<total key>"` for one row a
dump). Measurement only (`tools/rc_replay/vif_survey.{h,cpp}`); the design it served and every table it produced:
`RENDERER_3D_DESIGN.md` section 3.
- Without `--with-emu`: the VIF codes of every channel 1 kick (UNPACK formats, write cycle, mode, mask, the TOPS
  double buffer, MPG uploads, which program each MSCAL starts), from a model of the VIF1 registers seeded at the
  keyframe and compared with the next keyframe's.
- With `--with-emu` (about two minutes a 700-cycle race dump): each run of a generated VU1 program is repeated by
  its C++ reference (`decomp/vu1`, linked as the library `rc_vu1_ref`) and compared packet by packet and in VU memory;
  which register lanes of an earlier run reach the packets; every PATH1 and PATH3 packet walked into draw states,
  geometry counts and, per kick, the reading primitives and the barriers six grouping rules would issue.
- `--vif-round-nearest` (with `--with-emu`): PATH1's packets reach the machine's GS under the kick's rounding mode
  instead of the VU1's round toward zero. `RC_VIFSTAT_PICTURES=<file>`: a plain run writes every cycle's picture
  to the file, a `--vif-round-nearest` run reads them back and prints the per-channel difference histogram.

### Shape survey: shapestat (2026-11-22, renderer P2 step 9's design)
`rc_replay <dump> --consumer shapestat > out.txt`, then `tools/vif_agg.py out1.txt out2.txt ...` (the same `V` and
`X` lines as `vifstat`). No emulated machine; a 700-cycle race dump takes one to three minutes. Measurement only
(`tools/rc_replay/shape_survey.{h,cpp}`, `shape_lean.{h,cpp}`); the design it served and its tables:
`RENDERER_P2_DESIGN.md` section 3.
- Units: every packet a VIF1 chain calls from the tag array, by address and a hash of what it delivers: fixed (the
  triangle lists) or rewritten (the rings, the polygon and alpha buffers), with their bytes, runs and triangles.
- Per run: what each triangle read does in its program (culled, all behind, beyond one guard-band edge, quick,
  hard), plain runs, the bounding-box test, constants changes, texture blocks.
- The lean build: `shape_lean.cpp` includes the sources of `decomp/vu1` as text under the namespace `rc::vu1lean`
  with the four arithmetic operations replaced (the host's own under RZ + FTZ + DAZ, the reference's operation for
  the cases that mode cannot give; since step 9 batch 1 they are `decomp/vu1/vu_lean.h`'s, the library
  `rc_vu1_lean`'s), repeats every run with it and compares packets, VU memory and registers; a
  self-test of the operations on 16 M random results runs first. `fastTrdr` in the same file is the track
  program's common path in SSE intrinsics, compared triangle by triangle in every run without a hard triangle.
- The last line prints the references', the lean build's and the SSE path's time a cycle (time single runs on an
  idle machine).

### The VIF1 reader and the frame reader (2026-11-20, renderer P1 step 8 batch 1)
`render/vif` (library `rc_vif`): `Vif1Reader` walks a channel 1 kick with the chain walker, decodes the eight VIF
codes into its own VIF1 registers, VU data and micro memory, and at each MSCAL runs the C++ reference of the
loaded program (`vu1_programs.h`: recognised by the FNV-1a hash of the image prefix) through the references' new
`rc::vu1::run(Program, Io&)` entry (`decomp/vu1/vu1_ref.h`: VU memory and the 32 registers changed in place, each
XGKICK to a callback; the old `run*Shape` functions are wrappers). Anything else stops the kick with a guard
(`VIF_CODE`, `VIF_UNPACK`, `VIF_TRUNCATED`, `VIF_PAGE`, `VU_PROGRAM`, `VU_ENTRY`). After every run the register lanes
the references do not reproduce (`vu1_programs.cpp`, `RC_VU1_NOT_REPRODUCED`) are overwritten with a signalling NaN
naming the lane. `render/frame` (`rc_frame`): `FrameReader`, the VIF1 reader feeding step 7's `Gif2dReader` as PATH1
(`beginPath1Kick` / `feedPath1` / `endPath1Kick`), one register file and one draw list a cycle; `Gif2dReader::Options::
cullOffscreen` leaves out triangles of no area or outside the scissor. Seeded from the first keyframe's `VIF1`, `VU1M`,
`VU1R`. Neither library includes a runtime header; neither is linked into the game or the oracle.
- `rc_replay <dump> --consumer vif --verify [--quiet]`: (a) VIF1 registers, both VU memories and the vector registers
  at every later keyframe, the GS register file at every kick and against `GSRG`; (b) every channel 1 kick's PATH1
  bytes against the recorded GIF hash. About 20 s a race dump; prints the reader's time a K2 kick (references, VIF
  walk, GIF walk and list). Since batch R (the runtime no longer cuts VU1 runs, the dumps re-referenced) every kick
  of all 67 dumps passes (b) and the register file is equal at every kick here too.
- `--with-emu`: behind the emulated machine, whose six generated VU1 programs are wrapped (every run's packets, VU
  memory and registers kept); the reader then runs the same kick and is compared run by run and packet by packet
  (the first difference is named; `--vif-out <dir>` writes that run as `tools/shader_check`'s run record plus both
  packet lists). A run the machine cut short is compared up to the cut, the reader's packets after it left out and
  the machine's state taken (listed). `--vif-substitute bytes` (default) hands the reader's bytes to the GS in place
  of the machine's (`Emu::setPath1Substitute`; the recorded GIF hash is still checked), `list` / `list-cull` the
  kick's K2 draw list encoded back (cullOffscreen off / on), `none` leaves the machine's packets. About two minutes a
  race dump. `--vif-no-poison` keeps the references' own values in the unreproduced lanes (to measure them; it prints
  `L` lines per program and lane). `RC_VIF_LIST_TRACE=1` (list modes) compares the register file at every triangle of
  the raw and the encoded stream.
- `--fault unpack|tops|dbf|mpg|mscal|mxcsr|lane|packet|vumem:<cycle>[:<n>]`: the planted faults of the design's 11.6.
- `--reader fast` (2026-11-22, P2 step 9 batch 2): the fast reader (`FrameReader::Options::fast`, `RENDERER_P2_DESIGN.md`
  16) for timing; no check (b) (it keeps no PATH1 hash). Its check is `--consumer lists` (check (e)), next to this one.
- `--vu1 strict|lean` (2026-11-22, P2 step 9 batch 1): the build of the references the reader runs
  (`Vif1Reader::Options::library`); lean is `rc_vu1_lean` (`decomp/vu1/vu_lean.h`, `RENDERER_P2_DESIGN.md` 4.1 and
  15). `--fault mxcsr` has no effect on lean (it sets its mode itself). `build-*/rc_vu1_test` checks its operations.
- The `gif2d` consumer now drives a `FrameReader` (PATH1 from the references, nothing excused after a channel 1 kick);
  with `--with-emu` a vif consumer behind the machine runs its channel 1 kicks beside it.
- Checking the references in the game after a change: `RC_BOOT_LEVEL=17 RC_VU1_REF=1 RC_VU1_SYNTH=decomp/generated/vusrc
  RC_TRACK_SHADER=0 PS2X_MTVU=0 tools/play.sh` (with the VU1 thread on, `RC_VU1_REF` reported no run on 2026-11-20).
- Found on the way: the reference GS gives a vertex the Q of the last PACKED ST or register RGBAQ and resets it to 1.0
  at every GIF tag (`GifSink::vertexQ`; the frame record's RGBAQ register keeps its own convention); the draw list
  encoder therefore ends a tag only before a PRIM.

### K2 on Vulkan per kick, barriers by covered pixels (2026-11-20/21, renderer P1 step 8 batch 2)
The 3D packet (K2, PATH1's triangles from the C++ VU1 references) drawn through `Gs2dVk` and judged per kick against the
emulated GS, check (d); the exact blend's barriers and the split's groups now go by covered pixels. Design and results:
`RENDERER_3D_DESIGN.md` sections 10 and 18.
- **The pixel rule:** `render/gs2d/gs_cover` (`GsCoverMap`, in `rc_gs2d`): two 16-bit stamps a pixel with epochs; a reading
  primitive gets a by-region barrier only when a pixel it covers was written since the last one (or it is the pass's first
  reading primitive and something was drawn before it); a split group ends only at a shared pixel. Coverage is the
  reference's (`gsTriCovers`), per row as a span. Default in `Gs2dVk` (`Options::grouping kGroupPixels`); batch 4b's box
  groups stay as `kGroupBoxes`. Stamping stops after the list's last reading primitive.
- **Gs2dVk changes:** viewport 8192 x 8192 at -4096 (PATH1 sends vertices up to 2,368 pixels from the window origin; every
  16-bit GS coordinate minus the offset now lies inside, the GPU never clips); only the pipeline, bind groups and scissor
  that changed between draws are recorded; `ListStats` has draws, binds, primitives, the list build's and the cover map's
  CPU time, vertices beyond the viewport, triangles with a vertex Z >= 2^24.
- **Fixes found by check (d):** the reference GS reads Q 0.0 as 1.0 at every RGBAQ and PACKED ST write (PATH1's clipping
  sends vertices with S, T, Q all 0): `GifWalker` gives vertices that Q (`gif_walk.cpp referenceQ`). The reader keeps the
  GS's CLUT buffer (loaded at TEX0 writes as CLD says, step 5's `Clut`) and reads indexed textures through it. Float to
  int as the reference's x86 build (`cvtt`: 0x80000000 out of range) and its bilinear rounding beyond 2^23
  (`exactLroundInt`), in `gs2d.frag` and `gs_model.cpp` (clipped triangles reach texture coordinates of 1e10).
- **Fix in the box rule (2026-11-21):** `rectangleHalves` took two triangles on a rectangle's corners that share a side
  (not the diagonal) for the halves of a quad; they overlap, and PATH1 sends such pairs (3 wrong pixels in 2 of 44,200 kicks
  with `--vk-boxes`; K1 never has them). The shared corners must be opposite. The pixel rule never used the test.
- **Check (d):** `rc_replay <dump> --consumer gif2d --vk [--vk-blend read|ff|both] [--vk-boxes] --verify --quiet --no-tables
  [--validation]` judges channel 1 kicks too (the emulated memory kept before the machine runs the kick; the frame reader's
  K2 commands drawn over it; every pixel equal in R, G, B, A, Z). Report lines `(c) K1 ...` and `(d) K2 ...` (GPU time,
  draws, binds, the cover map's CPU time, barriers and their histogram a kick). `--vk-boxes` adds the read with box groups
  for comparison. MIPMAP (MXL > 0) is counted, no longer a failure: level 0 is drawn as the reference draws it (D-3D-2).
  A failing pixel's line lists every primitive over it with its vertices; a triangle with a vertex Z >= 2^24 is printed
  with the pixels it covers and how many get a pixel Z >= 2^24 (the one in the dumps: none).
  New faults: `--vk-fault no-first-barrier|cover-own-batch|no-stamp-other|epoch-no-barrier|gequal-greater|z-plus-one|
  repeat-clamp|no-q|draw-culled|cull-drawn` (`draw-culled` must pass: the cull is the reference's own early exit).
- **`--vk-nofill`** is a measurement, not a check (the run ends `FAIL`): every draw's scissor is one pixel, so the GPU time
  printed is the draws, binds and barriers without fragments.
- **rc_gs2d_test** gains T9 (per-vertex Z under GREATER / GEQUAL, every PATH1 state on an alpha-ramped 256 x 128 texture,
  REPEAT to +-1,000 texels, big triangles, ADC vertices, a vertex with Q 0, S/Q to 1e10) and T10 (water's three passes over
  a mesh with exactly the predicted barriers, reading and exact triangles interleaved, a pass per target, pairs sharing a
  rectangle's side, GsCoverMap's spans against `gsTriCovers`, the box rule on the same scenes) and their faults;
  `--only T9,T10`. Synchronisation validation needs `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true` in the environment with
  `--validation` (the test prints whether its planted hazard was reported; `rc_replay --validation` takes the same variable).
- **Result (2026-11-21):** all 67 exact dumps (the re-referenced ones) `PASS` in read mode with the pixel rule, validation
  and synchronisation validation on, 0 errors: (c) 88,421 K1 kicks, 14,486,896,640 pixels; (d) **44,200 K2 kicks,
  7,241,728,000 pixels; every pixel equal** in R, G, B, A and Z. Barriers a K2 kick 16.15 on average and 85 at most (box
  rule 173.4 and 879); K1 at most 97 (119). `s5/l2` and `s5/l14` pass with 177,492 MIPMAP primitives counted.
  `rc_gs2d_test --validation` T1-T10 `PASS`. Faults: `RENDERER_3D_DESIGN.md` 18.3. Runner: one command per dump as above
  with `--vk-blend read --vk-boxes --validation`, four at a time from a copy of `rc_replay`, 61 minutes.
- **GPU time (10.4):** K2 in read mode 2.7-4.0 ms a kick on `s5/l17`, `l18`, `l23`, `front` and 9.05 ms on `s5/l21` (over
  10.4's 8 ms), fixed function 2.2-7.8, the box rule 4.6-14.8. Nearly all of it is fragments (level 21 covers 2.2 M pixels a
  kick; without fragments the same lists take 0.3-0.6 ms), not draws or barriers. **These times depend on the GPU's
  clock:** the off-line replays leave the RTX 2060 in P8 at 300-525 MHz of 2,100, and the same level 21 measures 21.9 ms
  alone with one setting, 9.05 with three, 6.0 with four replays sharing the GPU. The acceptance is therefore open
  (`RENDERER_3D_DESIGN.md` 18.5, 18.7). Sample `nvidia-smi --query-gpu=pstate,clocks.gr,utilization.gpu --format=csv`
  beside any GPU timing.
- **Don't rebuild `rc_replay` while a batch of replays runs from `build-decomp/rc_replay`:** the link replaces the file and
  every replay started afterwards fails to exec. Copy the binary for long runs. `ninja -C build-eu` alone does not build
  `rc_replay` or `rc_gs2d_test` (they are not in `all`): name them.
- **The game:** `rc_tex` and `rc_gs2d_vk` are in the game through `rc_live`, so it relinked in both trees; `rc_oracle` links
  none of it and was not rebuilt. Checked 2026-11-21: `tools/oracle.sh --all` USA seed 2111 1632 ok, Europe seed
  2112 1563 ok, 0 FAIL; `playtest2` scene 3020 at frame 658 (USA, 60.0 fps) and 1167 (Europe, 50 fps), default and
  `RC_RENDERER=vk`; `RC_VK_PICTURE=native` with validation 0 errors; `live2d --verify --validation` 8 / 8 dumps `PASS`.

### The chained replay: rc_replay --consumer vk (2026-11-21, renderer P1 step 8 batch 3)
The whole frame through the new renderer with no emulated machine: the frame reader (VIF1 reader, the C++ VU1 references,
the GIF reader) and `Gs2dVk` on an exact dump, seeded once, every flipped picture compared with the dump's reference.
Design and results: `RENDERER_3D_DESIGN.md` 11.5 and section 19. Code: `tools/rc_replay/frame_vk.{h,cpp}` only; no library,
shader or game source changed.
- **Run:** `ninja -C build-decomp rc_replay`, then `__NV_PRIME_RENDER_OFFLOAD=1 __VK_LAYER_NV_optimus=NVIDIA_only
  build-decomp/rc_replay <exact dump> --consumer vk --verify [--quiet] [--validation] [--vk-blend read|ff] [--png <dir>]
  [--cycles a-b]` (`VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true` with `--validation` for synchronisation validation). It makes
  no runtime machine, so a race dump takes 30-50 s (the references are three quarters of it), the Track Editor 4 s.
- **What it does:** at the first keyframe (and at one after a save-state load) both colour targets and the depth buffer
  come from `GSVR`, texture memory goes to the reader's shadow, the register file comes from `GSRG`, VU1 and VIF1 state
  from `VU1M` / `VU1R` / `VIF1`. Nothing is seeded after that: later keyframes are compared, not loaded, and no kick's
  recorded register file is read. Each cycle's list (uploads into the frame buffers as `IMAGE_BLIT`, the clear, K2, K1) is
  drawn and waited for. **Pass:** at every cycle close the top rows of `target[DISPFB2.FBP]` hash to `END.refHash` (and
  equal `REFI` pixel by pixel where the dump stores it); at every later keyframe, the final one included, both targets
  (R, G, B, A) and Z (24 bits) equal `GSVR` over 640 x 256; no guard, unsupported state, unplaced upload, vertex beyond
  the viewport or validation error. Without `--quiet` a line a cycle: FBP, the cycle's kicks in order (`u` an upload into
  a frame buffer, `c` the clear, `1` a VIF1 kick, `3` a PATH3 kick with primitives), commands, the result.
- **On a mismatch:** the `FAIL vk cycle ...` line gives the first differing pixel (with `REFI`) or both hashes and the
  `rc_replay <dump> --consumer emu --cycles n-n --png <dir>` command that writes the reference picture; `--png <dir>` writes
  `fail_<cycle>_vk.png` (and `_ref.png`, `_diff.png` with `REFI`) and, for a keyframe, the planes that differ. The summary
  names the first failing cycle and the last equal one before it; `gif2d --vk` (check (d)) on that cycle then finds the kick.
- **Faults:** `--fault depth|clear|texture|flip:<cycle>[:<cycles>]` (cycles: default 1, 0 to the end): the depth buffer
  zeroed after each VIF1 kick's draws, the clear left out, a `TEXTURE` command for an id sent before left out, the
  picture read from the other target. `clear` and `flip` fail on every scene; `texture` wherever a texture is re-sent (not
  in the Track Editor dump: none is); `depth` changes pictures only in the Track Editor and is caught elsewhere by the Z
  plane at the next keyframe (in races and the front end K2's depth rejects no K1 pixel).
- **Result (2026-11-21):** all 67 exact dumps of both versions `PASS` at the first run, with validation and
  synchronisation validation on (0 errors) and again without: **45,619 flipped pictures hash equal, 2,860 stored pictures
  equal on all 453.9 M pixels, 198 later keyframes equal in both targets and Z**; 44,200 VIF1 kicks and 1.56 M PATH3 kicks
  in chains of up to 2,700 cycles from one seed. Nothing had to be fixed. 26 barriers a cycle on average, 126 at most.
  All 67, four at a time from a copy of the binary: 661 s with validation, 545 s without.
- **Fixed function** (`--vk-blend ff`) fails, as D-2D-1 says it must: a race differs on 41% of its pixels by a level (largest
  8), the front end on 4-7%; alpha and Z never, and nothing accumulates across cycles.
- **GPU times** it prints are off-line times with the GPU at 300-375 MHz (4-9 ms a level cycle alone, 1.4-6 ms with four
  replays sharing it): not a measure of the live cost (U3, batch 4).
- **Rebuilding the game after a commit:** `render/record/capture.cpp` carries the build's `git describe`, so after any
  commit the next configure recompiles it and relinks the game although no source changed.
- **The game and the oracle (2026-11-21):** the game relinked (the build string, a comment in `frame_reader.h`), the
  oracle did not rebuild. `playtest2`: USA scene 3020 at frame 658 at 60.0 fps, Europe 1167 at 50 fps. Oracle `--all`:
  USA seed 3371 1632 ok, 0 FAIL; **Europe seed 3372 1562 ok, 1 FAIL: `WeaponProcess` on `level17_cc`, 1 of 20 inputs**
  (the original stores 0xdb at address 0x8, the native does not; `v0` 5 against 8; repeats with `RC_VERSION=eu
  tools/oracle.sh --only WeaponProcess --seed 3372 --cases 20`, passes with seed 2112). Not the renderer's (the oracle
  binary is batch R's and links nothing of `render/`): open, in the native or the harness's setup, not looked into.
- **Solved (2026-11-21): the harness, not a native.** Draw 0 on `level17_cc` was an input whose original faulted. For a
  whole-RAM function `fuzzCase`'s faulted path reverted RAM to the step's start and then copied the setup's globals
  (`globalsStart`, taken after the setup) back over it, so `memVarG`, `visFxVarG` and `weaponVarG` described the heap as
  draw 0's setup had left it while the heap itself was back to before it. Draw 1's setup then built on that: the
  heap handed 0x10cdb40 to the shockwave's effect and then again to the battery's, so the battery reached
  `WeaponProcess` with its effect already freed (inside a free block, its old header still saying used, size 0x6c0).
  Ending, it called `VfxDelete` -> `MemBlockFree` on that stale header, whose "next" was weapon data (type 1,
  pNext 0xffffffff); the original then stored the block address at 0xffffffff + 8 = 0x7 (an unaligned word store: an
  address error on a console), the native did not. Found by calling the original from the native one callee at a time
  (`WeaponRemove` -> `WeaponDestroy` -> `VfxDelete` -> `MemBlockFree`) and walking the heap at entry (consistent, the
  effect inside the free block 0x10cda40). Not a reachable game state, so `MemBlockFree` is left as it is (its load
  order differs from the original's only when a header aliases another). Fix in `decomp/rc_decomp.cpp`: a whole-RAM
  input that faulted or was cut short goes back to RAM as the step began, globals included; other inputs as before.
  USA had the same harness bug, its seed-3371 draws just did not hit it (its dumps are another four). Checks: the
  repro passes (160 inputs over 8 dumps, 5 redrawn); `--only WeaponProcess --cases 300` seeds 11-40 pass on both
  versions (whole-RAM: 40 inputs a dump); `--all` USA seed 5151 1631 ok, 0 FAIL, 1 skipped (`DisplayProgressEntry`
  setup timed out; alone on the same seed it passes 80 inputs), Europe seed 5152 1563 ok, 0 FAIL. The game is
  unchanged outside `RC_SHADOW_FUZZ` (`fuzzCase` runs only there and in the oracle); the `playtest2` replays were not
  run (the RTX 2060 was not responding, nvidia-smi "Unknown Error").

### Live 2D: RC_VK_PICTURE=native (2026-11-20, renderer P1 step 7 batch 5)
`RC_RENDERER=vk RC_VK_PICTURE=native tools/play.sh [replay <name>]` (`RC_VERSION=eu` as usual) presents the native picture:
step 8's frame reader runs on the EE thread as a live consumer of the frame record's capture (`render/live`, library
`rc_live`, linked into the game; nothing of it runs without the switch), the cycle's draw list (the flip's clear,
uploads into the frame buffers, K1) is drawn through `Gs2dVk` with the exact blend and `target[DISPFB2.FBP]` is shown.
K2 (the 3D) was not drawn in this batch; since step 8 batch 4 it is ("Live 3D" below). Design and results:
`RENDERER_2D_DESIGN.md` section 20.
- **Keys and switches:** F7 toggles the emulated GS picture and back (the window title says which; `[vk-host] F7 key
  down` is logged). `RC_VK_BLEND=ff|read` (default: the read where the device has it), `RC_VK_PRESENT_FILTER=nearest`,
  `RC_VK_SHOT_DIR=<dir> RC_VK_SHOT_AT=<cycle>[,...]` (native screenshots, `.png` and raw `.rgba`, 640 x lines, RGBA as
  stored), `RC_VK_NATIVE_REPORT=<n>` (a reader line every n display cycles; default 600). At close the game logs
  `[vk-native] reader: ...` (EE time a cycle, VIF1 kicks) and `[vk-native] presenter: ...` (GPU time, barriers).
- **Native resolution:** the picture is the PS2's 640 x 240 / 256, letterboxed exactly as the GS picture; it matches the
  emulated picture at `PS2X_GS_HW_SCALE=1` in size and placement and looks softer than play.sh's default scale 2. Higher
  resolution and widescreen are P3's.
- **Speed:** the frame reader runs the C++ VU1 references for every K2 kick (about 20-30 ms a cycle), so the game runs at
  roughly 30-35 fps (USA) wherever 3D is drawn (front end, races): decision U2 of `RENDERER_3D_DESIGN.md`. `gs` stays the
  default.
- **Check on a dump:** `rc_replay <exact dump> --consumer live2d --verify [--validation] [--live-shots <dir>] [--png <dir>]
  [--vk-blend read|ff]`: the live reader and presenter on the dump, behind nothing and in front of the emulated machine;
  every displayed picture must equal `REFI` on every pixel K2 did not change, and every live screenshot in `<dir>`
  (`native_<cycle>.rgba`) the off-line picture of its cycle. A live session and its dump together: add
  `RC_FRAME_RECORD=<dir>/ring%d.rcfr RC_FRAME_RECORD_AT=ring:300 RC_FRAME_RECORD_REF=1 RC_FRAME_RECORD_F10=<cycle>` and run
  through `tools/frame_record.sh` (exact mode; keep the shots and F10 early, exact mode with the reader is slow).
- **Capture:** `rc::rec::addLiveConsumer` installs the capture hooks without a recording; live consumers see every event
  from boot whether a dump is recorded or not.

### Live 3D: the whole native picture, the DLST check (2026-11-22, renderer P1 step 8 batch 4)
`RC_RENDERER=vk RC_VK_PICTURE=native tools/play.sh [replay <name>]` now presents the whole native picture: the live frame
reader (above) puts K2's triangles in the cycle's list too, and the presenter draws uploads, the clear, K2 and K1 through
`Gs2dVk` and shows `target[DISPFB2.FBP]`. `gs` stays the default (frame rates, below); F7 toggles as before. Design and
results: `RENDERER_3D_DESIGN.md` section 20.
- **Every picture from the target:** pictures made only of uploads (logos, movies, splashes) are no longer taken from
  `FrameBlit` (it does not run live any more) but from the target the uploads were drawn into, as the chained replay does
  (`RENDERER_3D_DESIGN.md` 19.7, 20.1). When the presenter falls 16 lists behind, the oldest list keeps its `TEXTURE` and
  `IMAGE_BLIT` commands (was: textures only).
- **Reports:** `RC_VK_NATIVE_REPORT=<n>` (default 600) also prints a presenter line every n frames with lists: GPU time a
  frame, **K2's GPU time a VIF1 kick and a frame** (timestamps around each VIF1 kick's draws inside the frame's command
  list: `Gs2dVk::record`'s ranges), barriers and draws a frame. The closing `[vk-native] presenter:` line has the totals.
- **Screenshots:** `RC_VK_SHOT_DIR=<dir> RC_VK_SHOT_AT=<cycle>[,...]` writes, beside `native_<cycle>.png/.rgba`, the emulated
  GS picture handed to the same present as `gs_<cycle>.png/.rgba` (its own size: 640 x lines with the software GS or
  `PS2X_GS_HW_SCALE=1`, 1280 x 480 at play.sh's default scale 2). `tools/shot_compare.py <dir>...` compares each pair (R, G,
  B; a doubled gs picture is sampled at every second pixel): share of pixels differing, mean and largest difference, PSNR.
- **The DLST writer:** with `RC_FRAME_RECORD` and `RC_FRAME_RECORD_DRAWLISTS=1` the live reader's list of every recorded
  cycle goes into the dump as a `DLST` chunk right after the cycle (`render/frame/dlst.h`: a 32-byte header, the commands,
  the payload arena as the list holds it; zlib; not indexed; about 0.6-1.1 MB raw, 0.15-0.3 MB stored a race cycle). The
  capture's `rc::rec::drawListWanted` / `recordDrawList` take it from the live consumer's cycle close
  (`render/live/live_host.cpp` sets the reader's list sink); `rc::rec::Reader` hands such chunks to `Consumer::chunk`.
- **The live check:** `rc_replay <dump> --consumer dlst [--quiet]` runs the live reader itself (`rc::live::Reader`, started
  from reset, no keyframe but one after a save-state load) on the recorded kicks and compares each cycle's list with the
  recorded one byte for byte (the first difference named: header, command fields or payload byte). The live reader
  numbers its textures from boot, so **the dump must be recorded from boot** (`RC_FRAME_RECORD_AT=boot+<n>`); a dump that
  starts later is refused (exit 2). `tools/live_check.sh <name> <cycles> [play.sh arguments]` does it all: a native
  session in exact mode recorded from boot with `DLST` (`LIVE_REF`, default every 10th reference picture;
  `LIVE_SHOTS=<cycles>` screenshots), the game stopped once the dump and the shots are written, then `dlst` and
  `vk --verify` on the dump; results in `<build>/frame-dumps/live/`. Examples:
  `RC_BOOT_LEVEL=17 LIVE_SHOTS=600,700 tools/live_check.sh l17 800`, `LIVE_SHOTS=500,1000,1450 tools/live_check.sh front
  1500 replay playtest2`, `RC_SKIP_INTRO=1 tools/live_check.sh tedit 2800 replay <tedit_walk.py pad>`.
- **`rc_replay --consumer live2d`** now judges every pixel (K2 is drawn): `s6/boot` 900 / 900 cycles, all 138,240,000
  pixels equal, 258 upload-only pictures among them.
- **Result (2026-11-22):** the live check on 10 sessions (both versions: `front` = `replay playtest2` through the logos,
  movie and menus into its race, 1,500 / 1,700 cycles; levels 5, 17, 18 booted into, 800 each; the Track Editor, 2,800):
  **13,600 / 13,600 live lists equal byte for byte** to the off-line reader's, and `vk --verify` `PASS` on every dump
  (13,600 flips hash-equal, 1,360 stored pictures and 49 keyframes equal). The new scenes (the Track Editor's race and
  the memory card screens, both versions, 5,800 cycles each) pass the same and every earlier check (`emu`, `tex`,
  `blit`, `gif2d`, `vif`, `gif2d --vk`, `vk`). Native screenshots equal the software GS's picture of the same present on
  every pixel in all those exact sessions. Live K2 GPU time (U3): 0.3-0.9 ms a kick in menus and races, level 21 1.7 ms
  (largest 4.7), the GPU at 1.6-1.9 GHz; under 10.4's 8 ms. But that clock comes from the emulated GS's hardware
  renderer sharing the GPU: with the emulated GS in software the driver stays at 300-375 MHz and level 21's K2 takes 11.9
  ms a kick (largest 35.9), over the limit; to be timed again at P2's frame rate. Frame rates natively: USA 16-41 fps where 3D is drawn (front
  end 41, races 16-30), 60 in the Track Editor; Europe 16-36, 50 in the Track Editor (the reader: 21-55 ms of the EE
  thread a cycle, U2), so **`gs` stays the default**. Oracle seeds 6161 / 6162: 1,632 / 1,563 ok, 0 FAIL. `playtest2`
  unchanged (658 at 60 fps, 1167 at 50). Validation layer on a native session: 0 errors. Not reached: the podium and
  results screens, more two-player (`RENDERER_3D_DESIGN.md` 20.7).

### Level testing (2026-11-09)
`RC_BOOT_LEVEL=<n> tools/play.sh` skips the intro and menus and loops the attract-mode demo on level n. `RC_SKIP_INTRO=1` skips only the legal screen, movie and Dolby screen and starts in the front end (for menu tests: `PS2X_PAD_REPLAY=<file>` plays a pad script of `epoch frame buttons axes` lines). `tools/level_sweep.sh <first> <last> <seconds> [VAR=value ...]` prints each level's frame rate. The demo ends after 30 s; `RC_DEMO_SECS=<n>` lengthens it, and `tools/track_sweep.sh` runs whole-lap demos of every level (see PERF_INVESTIGATION.md).
Sweep of levels 1-24 on the God of War renderer at 3x: 1, 3, 4, 10, 15, 16 and 22 hold about 55-60 fps; 6, 8, 9, 12, 17, 18 and 24 ran about 25-35 fps before the blend and palette fixes. On level 18 the default renderer reaches 35-43 fps with VU1 87% busy at 14.5 ms per field, so those levels are limited by VU1 on both renderers. About half the VU time is one block of program C3952C0FAEB52EAD; its cost is spread evenly over its instructions.

## Other projects consulted
- github.com/LightVelox/sotc-vibe-pc: settings and performance notes. Most switches are already on by default in the fork.
- github.com/KIexster/god-of-war-recomp: `patches/` holds the renderer, PGO method and VU1 patches.
- github.com/danielgomesvieira2000/ps2-port-engine (MIT): `docs/PORTING.md` flag liveness ("fast mode"), `docs/GPU.md`
  scaling, HUD anchors for widescreen. Its Vulkan renderer is the fallback if the God of War renderer does not fit.
- github.com/exoteric33/ps2-native-recomp (MIT): `scripts/pnach.py` applies PCSX2 widescreen patches; generic 2x rendering.
- github.com/Ninjacornix/reo, github.com/TheBozos/TMB_Recomp: not used so far.

## Credits
- PS2Recomp: github.com/ran-j/PS2Recomp (GPL-3.0)
- Shadow of the Colossus port and PS2Recomp fork, by LightVelox: VU1 recompiler, GPU GS backend, VU1/GIF threads,
  the policy of keeping GS/DMA libraries as original code (GPL-3.0)
- God of War recomp, by KIexster: Linux EGL context code and the render-target renderer (GPL-3.0)
- ico-pc (github.com/nathanialf/ico-pc, MIT): the fiber layer (`third_party/ico_platform`) and the RHI
  (`third_party/ico_rhi`)

### GPU

Always run on the discrete RTX 2060 (`prime-run`-style environment, set by `tools/play.sh` and `tools/shadow.sh`). Every frame-rate figure in these notes up to 2026-11-10 was measured on the integrated Vega 10, because nothing selected the 2060 until then.

On the 2060 the X11 window's GLX context stops EGL contexts being made current (any EGL display type, any thread), so `gs_gl.cpp` falls back to a GLX pbuffer context when EGL refuses. The first run on the 2060 gave 30-37 fps on level 18 at 2x and 4x, against about 48 on the Vega, with `GSThread` at 99% of one core. The renderer sends all its state for each of about 85,000 draws a second. Fixes, in `gs_gl.cpp` and `gs_hw_backend.cpp`: a state cache that skips unchanged GL calls (`statecache`), persistently mapped streaming buffers (`PersistentRing`, no map and unmap per draw), and track batches written straight into the mapped buffer.

Level 18 is now 40-51 fps at both 2x and 4x; levels 3 and 16 hold 60 at 3x-4x; levels 5 and 8 are 33-59. On the heavy levels `nvidia-smi` shows the GPU at 95-100%, and the speed doesn't change with resolution, so the limit is not pixels. Untested guess: the vertex shader pulling every triangle from a buffer in system memory over PCIe. The Vulkan renderer is the natural place to fix that.

**Device-local geometry test (2026-11-12): negative.** The track rings (`trackTriangleBuffer` 64 MB SSBO, `trackConstantBuffer` 4 MB UBO, plus `vertexRing` for ordinary sprites) are `glBufferStorage` with WRITE|PERSISTENT|COHERENT only, no client-storage bit, mapped once; the track vertex shader pulls triangles from the SSBO. `PS2X_GS_DEVICE_VERTS=1` copies each written range into a device-local twin (`glBufferStorage` flags 0, `glCopyBufferSubData` per flush) and binds that. Measured with the decomp build, `PS2X_GS_HW=1 SCALE=2 RC_TRACK_SHADER=1` (these are required: the old `run.sh`'s environment alone does not use the HW renderer or the track shader), 60 s, two runs each, steady-state fps per 5 s: level 18 about 45 off vs 37 on; level 5 and 8 also lower with it on (noisy, 5-10 fps swings from load/pauses); GPU busy 86-91% either way. So the geometry is not limited by PCIe reads; the extra per-draw copy costs more than it saves, and it stays off by default. Not tried: dropping the coherent bit or changing flags to coax the driver into VRAM.

`perf` is not allowed without lowering `kernel.perf_event_paranoid`. `tools/profile/sampler.cpp` is an LD_PRELOAD sampling profiler that needs no permissions: build as a shared library, run with `SAMPLE_THREAD=GSThread SAMPLE_OUT=<file>`, and read the result with `tools/profile/analyse.py <file> <binary>`.

### VU1 programs converted (2026-11-10)

All shape programs share their clipping text at different addresses. `decomp/vu1/vu_shape.{h,cpp}` holds it, and `ShapeLayout` records how each program differs (addresses, buffers, which registers leak `w` lanes into GS packets, wrap behaviour).

| Program | C++ | Check against VU1 | In the game (`RC_TRACK_SHADER=1`) |
|---|---|---|---|
| TRdr (track) | `trdr_shape.cpp` | 0 differences | vertex shader |
| EnvRdr (shiny pass) | `env_shape.cpp` | 0 differences, 33M packets, env map on in 19,710 runs | vertex shader, `shapeMode` 1 and 2 |
| Water | `water_shape.cpp` | 0 differences, 18.8M packets, 13,380 water runs | C++ in place of VU1 |
| Skin | `skin_shape.cpp` | 0 differences, 18.6M packets, 31,607 skin runs | vertex shader, `shapeMode` 3 (the buffer is all of VU memory, for the bone matrices) |
| TERdr (Track Editor pieces) | `terdr_shape.cpp` | 0 differences on synthetic runs only | still VU1 |
| Rdr_VUShape (bombs, effects, some world shapes) | `rdr_shape.cpp` | 0 differences on synthetic runs only | still VU1 |

- Water stays C++ because each triangle is three passes with GS state changes between them. Batching those for a shader would change how overlapping water blends.
- EnvRdr's reflection is per-component (`n*n*eye*2-eye`, then each lane times the sum of that column), not a textbook reflection. Kept as is.
- The runtime gives a VU1 run 65,536 cycles and never resumes one that hits the limit (`ps2_runtime.cpp`, MSCAL callback). The largest water batches are cut short by this in the recomp: 76 of 13,380 runs on level 18. The C++ version finishes them, as hardware would. The checker counts these as "cut short".
- `RC_VU1_REF=1` prints runs per program. `RC_VU1_CAPTURE_HASH=<hex>` picks which program `RC_VU1_CAPTURE` records; `tools/shader_check --env` checks EnvRdr captures.
- `RC_VU1_SYNTH=decomp/generated/vusrc` (with `RC_VU1_REF=1`) rearranges real track data into TERdr's and Rdr_VUShape's input formats and compares the original programs with the C++ versions. Lighting values, normals and the second matrix are generated, so this checks the instructions, not the game's real inputs. `tools/vu1dis.py` writes the program images it needs. With `RC_VU1_REF=1`, a real run of either program is compared as soon as one happens.
- TERdr was compared on real runs by playing the Track Editor: 284,151 runs, 9M packets, 0 differences. It is still on VU1 in the game.
- Rdr_VUShape effectively never runs: every caller uses it only for shapes of version 2.0, and all 2,079 shapes found across the 53 level files are version 3.0. Only the synthetic check covers it.
- `tools/play.sh record|replay <name>` plays from a clean memory card and records or replays the controller (`decomp/recordings/`). Circle and Square are on E and R there, because the mouse bindings need a captured pointer. `RC_VU1_REF=2` compares only the two programs above, cheap enough for play. Recording format: epoch, frame, buttons, axes; the epoch advances when a level finishes loading so load times can't shift input. Known problem: the epoch never advanced in a real session (`test.pad` is all epoch 0), so the hook on `MainGameLevelInit` isn't taking effect and replay would still drift at loading screens. Replay is unfinished and was set aside; session1 and session2 predate the format.
- Memory-card saving works: a Track Editor track saved to the virtual card. Loading it back hasn't been tried.

**Bulk C decompilation** (started 2026-11-10). `tools/decomp_progress.py --files` shows progress by source unit: 1,713 game functions, about 119,000 lines of Ghidra output. The other 773 are SDK, libc and zlib, to be replaced by host libraries. `tools/shadow.sh <level> <seconds> [fuzz]` compares every native function with its recompiled original during a demo race and on random inputs (`RC_SHADOW_ONLY=<name>,<name>` limits the random inputs to those functions). The random inputs for every function at the default 2000 take well over ten minutes, so pass a list, or 1 as the count when only the race matters.

`tools/asm_facts.py NAME...` (or `--unit RDR_SHAPE`) prints what the instructions say and Ghidra's pseudo-C can lose: frame size, locals passed by address, absolute and $gp-relative addresses resolved to globals/functions (or `?`), calls with their constant or stack-address arguments, madd/sqrt use. Read it next to `decomp_extract.py` output before writing a function. Its warnings flag a Ghidra label (`_dma_N`) that stands for different addresses in different functions, an empty Ghidra body that stores, and a store in the delay slot of the final `jr $ra`; `--unit ALL --warnings-only` scans the whole program (last output in `decomp/generated/asm_warnings.txt`). Straight-line register tracking only, so a constant set in one branch arm can leak into another.

Things Ghidra's output hides, all found by the comparison:
- `4096.0 / SQRT(x)` is a single `rsqrt.s`, which rounds differently: use `ee_rsqrt`.
- `add` traps on overflow, so random inputs that overflow have no meaningful answer: those functions use `RC_DECOMP_FN_NOFUZZ`.
- Native code must not call recompiled code directly. A checkpoint inside it returns early. `sinf` and `cosf` are native for that reason (`src/libm_float.cpp`). Their huge-argument path (`__kernel_rem_pio2f`) is not ported: arguments past 2^7*pi/2 go to the recompiled originals through `callOriginalFloat`, which runs an original to its end on a copy of the context with interrupts held. Firing a weapon passes 32768; before this the game aborted there (play test, 2026-11-12). Both now pass the random test (2,000 inputs each, huge ones included).
- Ghidra can flatten float additions: it printed `a + b + c` for code that computes `a + (b + c)`, and rounding differs. When a float function mismatches in its low bits, read the instruction order in `output/<name>.cpp`.
- Open: `FMatNormalise` differs on a few random garbage inputs (about 1 in 500), never on a real call. Not explained.
- A function can copy stack words it never set. `AColCellCastCell` copies a 16-byte point whose padding is unset, and `TColBuildGrid` copies `min.y` and `max.y` from an unset local. Work out what the stack holds on the game's real path (for `TColBuildGrid` it is zero: the upper halves of registers `TColMakePolyList` saved) and write that, or leave the destination alone, and make the random test's setup put the same value on the guest stack below `$sp`.
- `sceVu0InnerProduct` and the other VU0 macro routines clamp after each step: use the runtime's `PS2_VMUL` and `PS2_VADD` (`vu0Dot` in `collision.cpp`), not `ee_float`.
- `max.s` and `min.s` are plain `std::max` and `std::min` of the two operands in the instruction's order. Ghidra prints them as a bit-select expression.
- Ghidra shows `ptr + index * 0x60` done with `madd` as arithmetic on `in_hi`. Only the low word is used, so it is ordinary pointer arithmetic.
- Recompiled code returns early from its next call or loop once an interrupt or thread switch is due, and the random test never lets the scheduler run. It used to skip such inputs silently, which once the clock had run far enough meant every input of every function that makes a call. The test now runs in steps between the game's own calls and resumes from the input that was cut short. Each `fuzz` line in the log says how many inputs returned non-zero, wrote memory or were cut short: check that the inputs reach the code before trusting "0 mismatches".
- Functions that follow pointers get valid random data from a setup function: `RC_DECOMP_FN_SETUP(name, address, setup)`, with the collision ones in `src/collision_fuzz.cpp` (a random 4 by 4 cell level, cars, Track Editor modules). `RC_DECOMP_FN_SETUP_HEAP` is for functions that allocate from the game's heap: it compares all of RAM on 40 inputs. One that runs longer than the gap between interrupts (the 800,000-byte clear in `TColComputeCellResidency`) needs many tries per input.
- After a reboot the first run on the 2060 spends a minute or two compiling shaders before the game starts, with `GSThread` at 100%. `tools/shadow.sh` kills the game after its time limit, so the first run can end with no results; run it again.

Fuzz re-check with the fixed harness (2026-11-11, level 18, 500 inputs, one run, `fuzz finished` reached, race phase 1,127 calls and 0 mismatches). 73 functions in maths, math_core, psxdefs, physics, libm_float and gfx_p2 have random inputs; 22 are `RC_DECOMP_FN_NOFUZZ` (all the car physics from `FMatRotateY` to `FCalcCarBodyForces`, `Vec32MulMatPsx(T)`, `sinf`, `cosf`) and `GfxP2_SwapBuffers` is BLOCKING, so none of those has any fuzz, only the race comparison. Nothing was cut short except `Math_InitInvTable` (231 of 500 cut short, 135 wrote memory: weak check). Three functions differ: `FMatNormalise` 2 of 500 (known). New: `ArcTan` 45 of 500 and `PS2C_Vec16Normalise` 110 of 500, both hidden before because they call GetMSB / Sqr32 and were skipped. `ArcTan`: the original divides with `divu` (0x19feac) and the native uses signed `ee_div`, so it differs when `small << 12` or the shifted `large` is 2^31 or more (small of 0x80000 or more, or |y| = 0x80000000). `PS2C_Vec16Normalise`: the original returns the zero-extended `Sqr32` result in v0, the native sign-extends it through `int16_t` (only the upper 32 bits of v0 differ, when bit 15 is set; memory identical). Neither has shown in the race. Both fixed the same day (unsigned `ee_divu`; return the `uint16_t`): 2000 random inputs each, 0 mismatches. Several void or init functions show 0 non-zero and 0 wrote (`Math_Init`, `Math_Term`, `Trig_Init`, `Trig_Term`, `FPhysLibInit`, `FPhysLibTerm`, `PS2C_GteMatrixMulVec16`, `PS2C_NullTransMatrix`; `PS2C_GteVecMatrixMul` and `PS2C_NulGteMatrix` 1 of 500): the random inputs cannot show a difference there.

Done so far: RANDOM, VECTOR, MATHS, MATRIX, TRIG, MATHTRIG, F3DMATH, PSXDEFS, 3DMATH, `GfxP2_SwapBuffers`, the car physics (FPHYSLIB, FUPDATE, FRESPONSE, FFORCES, FINITCAR, FBOAT), and the collision (ACOL, TCOL, and CARCOL except three functions), AINODE except two functions, the smaller AI and PLAYER functions, the AI driving loop, the renderer's state and DMA-chain layer, and the polygon builder with the SDK's VIF packet library, and the shape, skin and water renderers. `FPhysLibInitTESTCarData` and `FPhysLibInitTESTCarSpheres` are left: nothing calls them.

Collision (2026-11-11, `src/collision.cpp`): all of ACOL and TCOL, and CARCOL's `CarColDetect`, the sci-fi door triggers and the small functions. Left recompiled in CARCOL: `CarColPostDetectProcess` (calls `VfxAddNew`, `RevSfxPlay3D`, `AnimFindByTSOTag`, `RevSfxSpecialTrigger`, `PlayerSetVibrate`, none native yet), `CarColColDetCars` (calls it) and `ColDrawColPoly` (debug drawing through `RdrPoly`; nothing calls it). Ported for them: `MemBlockAllocLo`, `MemBlockFree`, `MemBlockSet32`, `MemOutOfMemory` (`src/mem.cpp`), `ResFindType`, `ResTypeSetConstructDaemon`, `ResTypeUnSetConstructDaemon` and `TSOFindByTag` (`src/res.cpp`). TCOL only runs when a Track Editor track is loaded (`LevelLoadTrackLevel`), which no demo does, so it is checked on random tracks only; `AColGeneralRayCast`, `AColCellCastCell`, `AColIsPositionUnderWorld`, `AColPointInPoly_RayPoly` and the `TColGetPolyId` family have no callers at all. The first real Track Editor race under `RC_SHADOW=1` is still worth doing.

Route nodes (2026-11-11, `src/ai.cpp`, Opus): AINODE except `AINodeRender` (debug lines and text through `LineRender3D`, `FontPrint`) and `AINodeUpdateFinishDistance` (lap counting: calls sound, music, effects, vibration and the Track Editor's lap records). Also native for them: `rand` and `srand` (the SDK's newlib LCG, state at `*0x3213f4 + 0x58`), `VecNormalise`, `VfxAreWeInCar` and the other small VISFX and INPUT accessors. Real calls compared with 0 differences on levels 5, 17 and 18, including every call of `AINodeUpdateCurrent` (2,280 to 4,816 per level); the random test uses real cars and nodes from the loaded level (`src/ai_fuzz.cpp`, needs `RC_SHADOW_FUZZ_DELAY=25`). `AINodeConstructDaemon` never runs in a demo race (levels take their nodes from the level file, `AINodeSetupClass`); it is unchecked.
- `VfxAreWeInCar` compares the object type unsigned (`sltiu`).
- Some originals read stack words they never wrote: `AINodeUpdateRacingLineAhead` copies its local vector's unwritten fourth short into `svGlob.pad`. `stale_stack<T>(frameSize, offset)` reads the same word. `frame_local<T>(frameSize, offset)` places a local the original passes by address (to a native function taking `ptr32`) at its address in the original's frame.
- Harness fixes (2026-11-11): (1) a recompiled function that calls itself does so with a jump inside the same host function, so the inner return leaves the host function early, with pc at the outer call's return address; the comparison took that for a run cut short by an interrupt and skipped it, so recursive functions and their callers were never compared. `runOriginal` now re-dispatches until pc reaches the caller. (2) While the comparison runs an original, the scheduler holds its checkpoints (`EeScheduler::holdCheckpoints`, runtime patch), so long originals finish instead of being cut short. Functions earlier reported with inputs "cut short" (`TColComputeCellResidency`, `Math_InitInvTable`) should be rechecked. (3) `RC_DECOMP_SKIP=name,name` leaves functions recompiled, so a native function's callees can be compared through a recompiled caller. (4) `RC_SHADOW_FUZZ_DELAY=<seconds>` delays the random test, for setups that need a level loaded.

AI and PLAYER (2026-11-11, `src/ai.cpp`, Opus): `AIInit`, `AIAdjustForTooCloseToCarAhead`, `AIPlayCatchup`, `AIUpdateObjectNode` (calls the recompiled `AINodeUpdateFinishDistance` through `guest_call`), `AISetupCars`, `AIAdjustForTrackEdges`, `PlayerInit`, `PlayerTerm`, `PlayerDetectBraking`, `PlayerPhysicsVibrations`, `PlayerSetVibrate`, `ProcessControlInput`, `PlayerCatchup`. 0 differences on levels 5 and 17 (real calls and 1,000 random inputs each). The player functions don't run in demo races, so they are checked on random inputs built from the race's cars only. Left recompiled: `PlayerControl`, `PlayerGetInput`, `PlayerSpawnWeapon`, `PlayerTestWeapon`: they call weapons, objects, the camera, effects and sound, which are not native yet.
- An index the original never checks (a player number into a two-entry array) must be turned into an address, not used on the C++ array: past the end, the compiler assumes the access cannot overlap the next field and keeps values in registers that the original reloads (`PlayerSetVibrate`'s motor clamp).
- Harness fixes: a compared native that calls guest code no longer starts nested comparisons (they reused the outer one's RAM snapshots), and the random test puts the game's registers back after a native that used `guest_call`, which works on the running context, not the test's copy. Before this, live mismatches with `ra=fffffff0` and odd arguments appeared in unrelated functions.

AI driving loop (2026-11-11/12, `src/ai.cpp`, Opus): `AIControl`, `AIDoRaceOrder`, `AIRespawnFurther`, `AIWeaponDecideToFire`, `AITestWeapon` are native, calling the physics, effects, weapons, sound, music, camera and task code through `guest_call`. Every call compared on levels 17 and 5: `AIControl` 8,000 to 16,000 calls, `AIDoRaceOrder` 750 to 2,800, with 0 differences of their own. About 1 `AIControl` call in 4,000 shows two floats (-1.0 against 0.0) in the heap near 0x10cd000, or a halfword at 0x4c2a54 near the music driver's SIF data. `RC_SHADOW_SELFTEST=1`, which compares the original with itself, shows the same at the same rate, so something outside the function (another emulation thread) writes there between the two runs. `AIWeaponDecideToFire` has random inputs; `AIControl`, `AITestWeapon` and `AIRespawnFurther` do not (they would put copied cars into the real task list, spawn real weapons, move the camera), and `AIRespawnFurther` and the weapon paths of `AITestWeapon` never ran in the races compared.
- `GuestFrame frame(size)` lowers $sp by the original's frame size for the whole native function, so guest callees build their frames where they would under the original, and `frame.local<T>(offset)` places locals passed by address (to `WeaponSpawn`, `AColDownCast`). Use it in every native function that calls guest code.
- Harness: the compared native now also runs with checkpoints held; `RC_SHADOW_DIFFS=1` lists every differing byte range of a live mismatch; `RC_SHADOW_SELFTEST=1` compares the original against itself, to tell noise from bugs. Functions that reach into the task list, weapon spawning or the camera cannot use the random test.

Renderer, first layer (2026-11-12, `src/rdr.cpp`, Opus): all of RDRSTATE except `RdrState_PkForceApplyStateBlock` (SDK packet calls), RDR's DMA chain (`Rdr_AddDmaCall`, `Rdr_UploadProg`, `Rdr_StartFrame`, camera selection, the empty debug draws, `Rdr_Term`), `Rdr_WhichProg`, `GfxP2_BeginScene`/`EndScene`, and the small RENDER and TEXTURE functions. Every call compared on level 18 plus 500 random inputs each: 0 differences.
- Ghidra printed `GfxP2_BeginScene` and `GfxP2_EndScene` as empty: their only work was a store in a delay slot and a gp-relative global write (clearing `zWriteEnabled`; setting the EOP bit on the last GIF tag and clearing `gLastTex`). Check the instructions of any function Ghidra shows as empty before writing it as such.

Polygons (2026-11-12, `src/rdr.cpp`, `src/vifpk.cpp`, Opus): all of RDRPOLY (HUD, menu and effect polygons batched into VIF packets) and `RdrState_PkForceApplyStateBlock`, on top of native versions of the SDK's VIF packet builder (`sceVif1PkInit`, `Reset`, `Terminate`, `Ret`, `AddCode`, `AddUpkData32/32N/64/128`, `OpenUpkCode`, `CloseUpkCode`) and three libvu0 helpers (`sceVu0CopyVector`, `ScaleVector`, `ApplyMatrix`). Level 18: `RdrPoly` 2,545 calls, `RdrPolyTexture` 2,284, `sceVu0ApplyMatrix` 177, all 0 differences. `RdrTri` never ran.
- The game builds polygons in the scratchpad (0x70000000), which is separate memory. `guest_host` and `guest_addr` now map it; before, native code read main RAM there instead. The comparison still checks only main RAM, so writes to the scratchpad are not compared.
- Random inputs that follow fully random pointers still differ now and then (about 1 in 100 for the packet builders): addresses such as 0xd2233e44 are hardware ranges the runtime routes to `Load`/`Store`, while `guest_host` masks them into RAM. Real data never points there.
- Unchecked indices again: the polygon channel number is used as given, so a random one walked off the C++ array into host memory and crashed the test. Channels are now addressed as the original does.

Shapes (2026-11-12, `src/shape.cpp`, Opus): all of RDR_SHAPE. `TRdr_VUShape` (cars and scenery) compared on levels 18 and 5, about 620 sampled calls, 0 differences; `Rdr_ShapeInit` on every call. The shiny-pass branches (`gEnvMap` set), `TRdr_VUShapeCell`, `TERdr_VUShape` (Track Editor), `Rdr_VUShape`/`Rdr_VUShapeSetup` (version 2 shapes) and the load-time fix-ups (`Rdr_FixVUShape`, `Rdr_FixupShapeTex`, `Rdr_FixVU*Dma`, `Rdr_ShapeConstruct`) never ran in the races compared.
- The Track Editor renderer uses its own VU1 program at 0x1dfc50, which Ghidra also calls `_dma_48`; drawing with the shape program showed no pieces in the editor (play test 2026-11-12, every `TERdr_VUShape` call differed). Fixed; 500 random inputs now match. `Rdr_VUShape`, `Rdr_VUShapeSetup` and `TERdr_VUShape` have random inputs.
- Ghidra names two different DMA templates `_dma_1`: the shape ring copies 0x1d8880, the Track Editor ring 0x1dec80. Check addresses of symbols with a numeric suffix in the instructions.
- `FlushCache(0)` (a syscall) is left out of native code: the runtime models no cache.
- RDRALPHA (transparent triangles, sorted back to front once a frame) is native in the same file: `RdrAlphaAddToDmaChain` matched all 1,880 calls on level 18 and `RdrAlphaAddTriangles` 65 sampled ones. The sort still calls the game's own `qsort` through `guest_call`, so equal distances keep the original's order.
- Play testing with the comparison on: use `RC_SHADOW_FIRST=0` (no forced comparison of each function's first 64 calls), a low `RC_SHADOW_RATE` and `RC_SHADOW_ALWAYS` only for rare functions. With the defaults and a hot function in the list, the game ran at 1-2 fps (2026-11-12). `PLAY_BINARY=<copy>` lets `tools/play.sh` run a copy of the build, so rebuilding does not disturb the session.
- RDR_PARTICLE (`src/particle.cpp`): rain only, and never drawn (the renderer half was left empty in the game). Two original bugs kept: all three axes move by velocity.x, and removing the first system reads the next pointer through $a1, which the caller never sets. GFX_P2's register helpers (`GfxP2_DefRenderState`, `GfxP2_Scissor`, `GfxP2_ZWriteEnable/Disable`, `GfxP2_RenderDmaSend`) are in `src/rdr.cpp`. All pass 500 random inputs; the rain systems never ran in the races compared.
- RDR_SKIN and RDR_WATER are native too (same file). `Rdr_Water` matched every call on levels 5 and 18 (5,180 calls). `Rdr_VUSkin` (animated drivers) is never called in demo races; its only caller is the animation code (podium, menus), so it is unchecked, as are the skin fix-ups. Skin and water use different programs and templates although Ghidra calls both `_dma_51` and `_dma_1`.

`RC_SHADOW_ALWAYS=name,name` compares every call of those functions, for reaching rare paths; `RC_SHADOW_RATE=n` changes the sampling rate. In demo races boats and water run on levels 5, 8, 9, 11, 12, 17, 20, 21, 23 and 24; "other object" collisions on 5, 17 and 25; car-on-car collisions on nearly all.
- Measured load before conversion, 30 s demo, level 18: TRdr 14.81 s, Water 2.36 s, Env 2.24 s, Skin 0.96 s. Rdr_VUShape and TERdr did not run in the demos tried, so they need another way to exercise them.

Sprites (2026-11-12, `src/sprite.cpp`, Opus): all of SPRITE (HUD, menu and font sprites drawn straight to the GS through GFX_P2's packet buffer) and GFX_P2's texture setters (`GfxP2_Tex`, `GfxP2_TexExt`, `GfxP2_TexFX`, in `src/rdr.cpp`). Every sprite variant passes 2,000 random inputs; `SpriteRenderFont` matched all 924 live calls on level 18. One shared vertex emitter (`SpriteStrip`) and one quad builder cover the variants; they differ in screen size (half height, 8.8 scale, double width), texture flags and depth constants (each has its own, at 0x327974-0x327998). Left in GFX_P2: `GfxP2_Init`, `GfxP2_Term`, `GfxP2_LoadTex`, `GfxP2_LoadTexMip` and `GfxP2_RenderDmaSendActual`, which mostly call the SDK's GS library (native since 2026-11-19: LEFTOVERS at the end of "Where to resume").

VISFX small functions (2026-11-12, `src/visfx.cpp`, `src/visfx_fuzz.cpp`, Sonnet): 36 functions: the nine empty ones (`VfxSpriteRotated3D`, `VfxSpriteGroundRotated3D`, `VfxSkyBackdrop`, `VfxSkyActualSlowChange`, `VfxRenderer_CarAerialRibbon`, `VfxHandler_Shadow`, `VfxRenderer_Shadow`, `VfxRenderer_Milk`, `VfxSpriteRotatedHud`, all just `jr $ra`), `VfxTerm`, `VfxSetup`, the car accessors, wheel queries, `VfxSortPos`/`VfxCarSortPos`/`VfxSVtoV3`/`VfxSortFunc`, the `VfxPutGT4rgba*` and `VfxPutUV*` setters, and the handlers `VfxHandler_CarHeatRayBlast`, `VfxHandler_BlastLightning`, `VfxHandler_SargeLights`. Levels 5, 17 and 18: 0 differences in 13,318, 13,377 and 7,682 comparisons, and 1,000 random inputs per function (setups in `visfx_fuzz.cpp` build a real car, wheel indices, boat or car type, effect objects and a quad). Live calls on levels 5/17: `VfxHasCarBeenRendered` 386/391, `VfxShortestLastDistRendered` 184/184, `VfxIsWheelTouching` 119/108, `VfxCarSortPos` 101/96, `VfxSortFunc` 2125/2236, `VfxPutGT4rgba0-3` about 1,200 each, `VfxPutUV0-3` 41/30, `VfxSkyActualSlowChange` 19/18, `VfxSetup` 2, `VfxTerm` 1. No live call in any demo race: the speed, matrix, velocity and VU position accessors, `VfxIsWheelSkidding`, `VfxMaterialUnderWheel`, `VfxSVtoV3`, `VfxSortPos`, `VfxPutGT4rgba`, the other empties and the three handlers (random inputs only). `sceVu0ITOF0Vector` is not native: the sort-position code converts three integers itself; the fourth lane is a word of the caller's unwritten stack (`stale_stack(frameSize, 0xc)`, frame 0x20, or 0x30 in `VfxHandler_BlastLightning`). Ghidra traps: the empty bodies are real; it hid that `VfxCarVelocityVal` ignores its stale `v0`, that `VfxIsWheelTouching` compares the type unsigned (`sltiu 0x14`) and for boats reads `liquidDepth` of a 0x190-byte sphere record, and it printed `VfxCarMatrixVal` as a struct return when it copies 32 bytes (the body matrix and 12 bytes of the front wheel matrix) with ldl/ldr; `VfxSetup` and the setters store in the final delay slot. `VfxHandler_Milk` was not in the batch and is left.

Fonts (2026-11-13, `src/font.cpp`, Opus): all of FONT. `FontPrint` matched all 691 live calls and `FontLength` 344 on level 18; every function also passes random text for the loaded font (`fuzz::fontText`: printable characters, spaces, "}" icon and colour sequences, line breaks), 1,000 inputs for `FontLength` and 40 whole-RAM inputs for the rest. GFX_TEX and TEXTURE (`src/gfxtex.cpp`): GS memory placement of textures, mipmaps and palettes; uploads still go through the SDK's GS library by `guest_call`. Every call compared on level 5: `GfxTex_ManageTexture` 267, `GfxTex_Update` 846, 0 differences. `TextureConstructDaemon` is left (it calls the resource loader's realloc). LINE (`src/line.cpp`): both debug line functions pass 2,000 random inputs (517 of the 3D ones survive clipping). In the fixed-width font `FontPrintFX` advances a full character width for a space and again after a "}" sequence, unlike `FontPrint`; kept.

VISFX, VISFX2, VISFX3 second batch (2026-11-12, `src/visfx.cpp`, `src/visfx2.cpp`, `src/visfx.h`, `src/visfx_fuzz.cpp`, Sonnet): 40 functions: the effect list (`VfxDelete`, `VfxHandOverFXDelete`, `VfxCallHandlers` via `guest_call`), `VfxInit`, `VfxPSXToVUMatrix`, wheel and car position, the two particle movers, `VfxCreate_Sparks`, the ribbon builders (`VfxPutGT4vecs`, `FacingContinue(VU)`, `FacingPoly(VU)`), `VfxPS2SpriteRotated3D` / `GroundRotated3D`, the lightning, milk, moon-rover and oil handlers, the scenery handlers (lights, route finder, UFO burner, tumbleweed, gargoyle, fountain, Moby Dick, sci-fi steam), `Vfx2FinishText`, the rain/glint tables and the two empty ones. Levels 18, 5, 17, 20 (500 random inputs each, all names in `RC_SHADOW_ALWAYS`): 0 mismatches. Live calls (18/5/17/20) include `VfxPS2SpriteRotated3D` 1727/0/0/311, `VfxPS2SpriteGroundRotated3D` 25/19/0/13, `VfxPutGT4FacingContinueVU` 809/644/616/480, `FacingPoly` 0/406/382/434, `FacingPolyVU` 223/161/154/120, `VfxPutGT4vecs` 126/1072/1000/1216, `VfxCallHandlers` 36/27/26/33, `VfxCarPositionVal` 0/112/100/92, `VfxWheelPositionVal` 128 on 18, `VfxSimpleParticleMover` 72/27/26/0, `VfxParticleMover` 33 on 20, `Vfx2Handler_Lights` 1404/54/572/0, `Vfx2Handler_MobyDick` 36 on 18, `Vfx2Handler_SciFiSteam` 165 on 20, `VfxInit` 2. No live call on any of these levels (random inputs only): the other handlers, `VfxDelete`, `VfxHandOverFXDelete` (both NOFUZZ: they free heap blocks on the effect list, so they are unchecked), `VfxCreate_Sparks`, `VfxPSXToVUMatrix`, `VfxWheelPositionPoi`, `Vfx3*`, `Vfx2FinishText`.
- Ghidra traps: `sceVu0ScaleVector(width, ...)` is really (dst, src, f12 = width); `Vfx3RainInit` zeroes halfwords (`iLife` is an int16 at +0x10 of each 0x30-byte particle, Ghidra showed int stores); `Vfx3AddRain/AddGlint` are an unrolled "first free of 16, else write slot 16" (one past the table: for glint that is the first camera vector float); `VfxHandler_UFOBurner` data is at +0x650/+0x654 not `mem[1]`; the `Vfx2Handler_*` ring headers are bytes read with `lb` (signed) for head and tail indexes but compared against unsigned `lbu`; several handlers store 16-bit sums of `lhu` loads; the Ghidra output of the movers and `VfxCallHandlers` is unrolled twice or six times (plain loops); `VfxWheelPositionVal` / `VfxCarPositionVal` return four shorts packed in v0 with the padding short read from the shared global.
- Sort-position handlers read a stale stack word (fourth lane of `vuSortPos`): `stale_stack(frames)` with the handler's frame plus `VfxSortPos`'s (0x20 each) when it calls it. Do not combine `GuestFrame` with `stale_stack` (the frame already lowers $sp): the sprite functions, which use `GuestFrame`, take the stale lane from the real memory of their frame.
- Setups that point globals at scratch data (`pGT4`, the current sprite, rain/glint tables, `trackDirHints`) record the original and put it back at the start of the next VISFX setup, only if it still holds what the setup wrote. The last setup of a step leaves its value until the step's end-of-step revert. `vfxRendered` no longer touches `mainVarG.status`, so the path with the demo and race-over bits both clear is not covered by random inputs.
- Not verified: `Vfx2Handler_RouteFinder` and `VfxPutGT4*` write to the real polygon channel buffers during random inputs (outside the compared region; the channel's own globals are compared). `Vfx2Handler_Gargoyle`, `Fountain`, `UFOBurner`, `Lights` in a real map with those scenery objects, only via random rings.

OCOL (2026-11-14, `src/ocol.cpp`, `src/ocol_fuzz.cpp`, Sonnet): all 53 functions native: the update/cell lists, `OColProcess`, `OColReorderCarCollisionLists`, the pairwise collide stubs, `CarHit*`/`WeaponHit*`, `OColCar_Car_Collide`. Checked with the oracle only (0 mismatches, `--all` clean; seeds 1-3 with 1000 inputs for the float and list functions) plus a live sampled run on level 17 (3,426 comparisons, 0 mismatches). Traps: (1) the reach test is a soft-float double compare in the original: ints squared after `>>8` (wrapping), summed, compared with `r*(r*2^-16)` in float order (r*(r*c), not (r*r)*c as Ghidra shows); (2) `OColCar_Anim_Collide` returns the callee's raw value for cases 0,1,2,4 but a normalised bool for case 3; (3) the grid clamp in `OColProcess` checks only one end of each range (`else if`); (4) `OColReorderCarCollisionLists` copies one entry past the end and overwrites the moved entry (Ghidra's unrolled count loops are dead code); (5) `OColProcess` visits one cell even for an empty range (do-while). Test notes: the weapon/hit paths call `WeaponRemove`/`WeaponHitCar`, which free heap blocks, so they are `_SETUP_HEAP` with a seeded rand; an object whose cell fields are garbage makes the cell functions touch RAM outside the restored areas, so the setups give every object a real cell. The abandoned-object exit in `OColProcess` (a callback leaving `pPrev` null) is not reached by the oracle's setups.
Small units sweep (2026-11-14, `src/misc.cpp`, `src/rect.cpp`, `src/astring.cpp`, `src/jis.cpp`, plus `gfxtex.cpp`, `rdr.cpp`, `maths.cpp`; Sonnet): all 65 functions from 28 small units: DISPLAY2 `VSyncCallbackFunction`; G0, GRAB, MESH, TOB, VIS, CARDEF, LOADERR (the empty ones and their set-up); MTL `MtlInit`; SPLINE `returnPoint`; TEXTURE `TextureConstructDaemon`; TRIG `ArcTanDistance`; VERSION; MIRROR; ASTRING (`AStringPrepareWrap`, `AStringWrap`, `AStringCentre`); CARLIST (init, term, `CarListConstructDaemon`); DEPTHCUE; GFX; NODE; RCMENU; RECT (`RectRender`, `RectRenderGouraud`, `RectClip`); RENDOBJ (init, daemon, `RendObjRender`); LSGEN (`LsCameraToRdr`, `LsRenderWorld`, `LsInit`, `LsFrameInit`); WHEEL; JIS; RENDER `RenderInit`. Oracle: `--all` 0 FAIL (585 ok, 2 known, 1 skipped as before); the 60 with random setups also pass `--seed 7 --cases 1000`; a batch of 18 planted errors (constants, offsets, shifts, a const address) failed the oracle except where the change cannot show (see below). Live sampled (levels 17, 5, 20, 120 s or 45 s each): 0 mismatches except the known `0x31ff40` timer hit in `VfxCallRenderers`.
- Not registered or not oracle-checked: `Gfx_Init`, `Gfx_Term` (each is `j GfxP2_Init/Term`; Ghidra gave them GfxP2_Init's body) and `RenderInit` are BLOCKING natives that call the originals through `guest_call`; they run once at start-up (whole-game check only, the game boots and plays with them). `TextureConstructDaemon`, `RendObjConstructDaemon` are live only (NOFUZZ): 116 and 11 comparisons per level, 0 mismatches. `ROBLConstructDaemon` is never called in the levels tried (it is oracle-checked with ids of already loaded resources, which `ResLoad` returns as they are, as are `WheelConstructDaemon` and `CarListConstructDaemon`). `VSyncCallbackFunction`, `VersionDisplay`, `RectRender*`, `AString*`, JIS and the debug menu are not called by a demo race: oracle only.
- Traps: (1) Ghidra flattens float sums: `returnPoint` adds `-3p0 + 3t0` and `3p0 - 6t0 + 3t1` as units before using them (a differently grouped sum differs in the last bit). (2) `NodeFindNextByTag` divides unsigned (`divu`), so a current node before the first gives a huge index. (3) `Mirror` returns the whole new word, not the low byte. (4) The depth constants of `RectRender*` (0x327930 to 0x32795c) are all 16777215.0, so a wrong constant address cannot show; they were read from the instructions. (5) `CarListConstructDaemon` leaves `alternativeRendObj` at 0 whatever the duplicates (the last car resets it), so 1 and 2 cannot be told apart by the final state. (6) `ProcessDebugMenus`: 0x7fff1000 and 0x7fff1001 both add one to the level. (7) Whole-RAM setups were needed for everything that writes GFX_P2's packet buffer on the heap (`RectRender*`, `VersionDisplay`, `AStringWrap`, `LsFrameInit`, `RendObjRender`) and for the init functions that edit the resource loader's construct daemon list. (8) `RC_SHADOW_ONLY` limits only the random test: live comparisons cover every function, and a native callee inside a comparison runs as its original, so a daemon reached through `ResLoad` from a compared function is not tested; make the caller BLOCKING or leave it uncompared to test the daemon.

### Speedometer bar flashed to full: open 2026-11-12, fixed 2026-12-06

**Cause.** `HudRotSpriteHI` (the needle mask: a black additive sprite that writes depth, turned by the speed, which hides
the rest of the bar drawn behind it) sets only x and y of its four corner vectors on the stack and passes them through
`sceVu0ApplyMatrix` with a rotation about z. Their z and w lanes are whatever the stack held, multiplied by the matrix's
zeros. To the VU a word with exponent 255 is an ordinary large number, so the product is zero whatever the lane holds.
The runtime's `PS2_VMUL` multiplied the IEEE way and clamped only the product: zero times such a word (an infinity or
NaN to the host) is NaN, the clamp made that the largest number, and the corner's x and y became -3.4e38. The mask then
covered nothing of the dial and the bar showed at full length for that picture. The stale words seen were small
negative integers (`0xffffffe9`, `0xffffffd2`, ... a counter some earlier call leaves at sp+0x18 of the frame, there
on every third call for a second or so at a time), which is why it came in bursts and depended on what else ran
(weapons, pickups). Both the native `sceVu0ApplyMatrix` (`src/vifpk.cpp`) and the recompiled one use `PS2_VMUL`, so skipping the
VU0 helpers changed nothing; with `RC_DECOMP=0` the original code presumably leaves other words in those stack slots
(not checked). The GfxP2
double buffer, the GS thread, the frame-rate enhancements and the renderers were not involved: the packet's data was
wrong.

**Fix.** `PS2_VMUL` and `PS2_VMULQ` (`third_party/ps2recomp/ps2xRuntime/include/ps2_runtime_macros.h`) clamp their
operands as well as the product, so zero times an exponent-255 word is zero and every other product is as before
(a product with such an operand now also has the sign of the product rather than the NaN's). This covers the native
code and the recompiled SDK matrix routines alike (20 recompiled functions and five native files use the macros).

**How it was found and checked** (USA, level 5 with `RC_BOOT_RACE=1 RC_BOOT_CARS=8 RC_TEST_AUTOPILOT=1`, 21:9, HUD scale
100, 120 pictures a second, smooth motion on, the hardware renderer at 2x):
- Detector: `PS2X_WATCH_RECT=0.9726,0.729,0.9798,0.771 PS2X_WATCH_LOG=<file>` (a test aid in `ps2_runtime.cpp`, see
  "Local changes to the runtime") writes the mean colour of a small rectangle in the bar's empty top end for every
  present; `tools/watch_flashes.py <file>` counts the presents where it jumps to the bar's red for at most five presents.
  With `PS2X_WATCH_JUMP=30 PS2X_WATCH_SHOTS=<n>` the jumps are saved as pictures (they showed the full bar at speed 58).
- Before: 164 flashes in a 240 s run, 10 in 100 s (that run saved pictures, which stalls the window), 206 in the 187 s
  the speedometer was up in a third run (a race lasts about three minutes; the dial goes when it ends). In that third
  run a temporary log in `HudRotSpriteHI` counted 920 calls with an exponent-255 stale lane, all of them with a corner
  at -3.4e38, and 208 of a looser detector's 242 jumps had such a call within 8 fields (the rest were the scene's own
  yellow, blue and white flashes behind the dial, which the final detector does not count).
- After: 0 flashes in a whole race with the same log (the speedometer up for 176 s; 642 calls with an exponent-255
  stale lane, none with a corner off its place), then with the final build 0 in another whole race (214 s run) and 0
  in a 183 s run with `RC_BOOT_LEVEL=17`. About 9 minutes of speedometer in all, against a flash a second before.
- `rc_vumul_test` (`tools/vu_mul_test.cpp`; `ninja -C build-decomp rc_vumul_test && build-decomp/rc_vumul_test`) checks
  the multiply: zero times infinities, NaNs and `0xffffffe9` is zero, ordinary and overflowing products are as before,
  and a corner with such z and w lanes turns to the right place. Against the old macros it fails 13 checks, among them
  the corner at (-3.4e38, -3.4e38).
- Not checked live: the Europe build (it builds with the same macros; the detector's rectangle is for the USA layout),
  split screen (no dial there, the mask is not drawn), and the other users of `PS2_VMUL` beyond a normal race looking
  and playing as before.

What was known before (2026-11-12), kept for the record; its "not seen" results came from short runs with other stack
contents, and its suspect (the double-buffered packet) was not the cause:

A region-only live comparison of every polygon call over a 5-minute demo race on level 17 matched all of them (100,311 `RdrPoly`, 38,165 `RdrPolyTexture`, 1,648 `RdrPolyCamera`), so the data they write is right; the cause lies outside it. Seen in play tests with the native renderer: the speedometer bar briefly shows full length, a few times a minute, more often when firing weapons but also without. Not seen with `RC_DECOMP=0`, nor with the functions in `src/rdr.cpp` and `src/vifpk.cpp` skipped (`RC_DECOMP_SKIP`), nor with only the RDRPOLY/VIF-packet half skipped; still seen with only the three VU0 helpers skipped, with `RC_DECOMP_CHARGE=2000` (extra emulated cycles per native call) and with `PS2X_MTVU=0`. Every comparison of these functions has matched, including all calls of `RdrZedsWriteOff/On` and `RdrPolyFlush` in a play session, and the code was checked against the instructions by hand. Caveat: several no-flicker runs were short and had little or no firing (the recordings `decomp/recordings/flicker_*.pad` show the buttons; 0x2000 is fire). The speedometer is drawn by `HudBottomRight` -> `HudRotSpriteHI` (a rotated mask sprite using the depth buffer, through GfxP2, plus `sceVu0ApplyMatrix`). Next experiment: `PS2X_GS_THREAD=0`. The HUD sprites go through GfxP2's double-buffered packet (`GfxP2_RenderDmaSendActual` swaps `gpGfx_DmaBuff0/1` and sends the full one with `sceDmaSendN`); if the GS thread still reads a buffer while the game refills it, faster native code would expose that race with no data difference. Tools for the next attempt: `registerRegions` gives a function a cheap region-only live comparison (the polygon functions have one), `RC_SHADOW_FIRST=0`/`RC_SHADOW_RATE` keep a play test playable, `PLAY_BINARY` runs a copy.

### Offline oracle (2026-11-13)
`rc_oracle` runs the random test (the same `rc::fuzzCase` as `RC_SHADOW_FUZZ`, shared from `rc_decomp.cpp`) on RAM dumps of the game, with no window, game thread, interrupts or timers, so it is deterministic and takes seconds. The binary links the same recompiled, override and native code as the game; each (dump, function) pair runs in a child process forked from the loaded dump, so an original that needs hardware or a wait only ends its own child.
- Build (own folder; `build-decomp` is not touched): `cmake -S . -B build-oracle -G Ninja && ninja -C build-oracle rc_oracle rc_revenge_pro`.
- Dumps: `tools/capture_dumps.sh [5 17 18 20 menu]` runs `build-oracle/rc_revenge_pro` with `RC_BOOT_LEVEL=<n> RC_RAMDUMP=<file> RC_RAMDUMP_FRAME=600` (frames after the level started; 1500 after boot for `menu`, the front end) on the RTX 2060 and writes `build-oracle/dumps/level<n>.bin` (about 15-30 s each). A dump (`decomp/oracle/ram_dump.h`) holds the main thread's R5900Context at the start of `GfxP2_SwapBuffers`, main RAM, the scratchpad and VU0 memory. Not committed (game data). Capture again after a change to `R5900Context` (the oracle refuses a mismatched dump).
- Run: `tools/oracle.sh --only a,b,c [--level N] [--cases N] [--seed S]` (default 300 inputs on every level dump; `--seed 0` gives the live test's inputs), or `tools/oracle.sh --all` (the reference suite: every function with a setup or random arguments, 20 inputs on each of the four level dumps, about 65 s on 7 jobs). Exit 0 pass, 1 fail. One line per function: `ok`, `FAIL` with its first `FUZZ` lines, `known` (listed in `tools/oracle_known.txt`), or `skip` with the reason it cannot run offline. Functions registered without a setup (NOFUZZ, BLOCKING) are listed at the end.
- A crash or 60 s timeout (20 s until 2026-11-19, when BBLoad on a level dump under load passed it) in the setup or the original is a skip; in the native function it is a FAIL. `@@PHASE` in a child's log says which.
- Results on 2026-11-13 (553 registered): 463 ok, 2 known, 1 skipped, 87 without a setup. Known: the plain random-argument VIF packet functions and `RdrState_PkForceApplyStateBlock`/`RdrZedsWriteOff` get wild pointers that reach addresses beyond RAM, which recompiled code sends to the hardware registers and native code wraps into RAM; the live test differs on exactly the same inputs (checked with `shadow.sh`). Skipped: `sceVif1PkAddUpkData32N`, whose random counts copy millions of words (live cuts those inputs short). The menu dump also passes. Timer artefacts (`sysTimerVarG.tickTime`, `mainVarG.gameTimer`) do not occur offline: `VfxRenderer_BlastLightning` and `Vfx2Renderer_FinishPosition` are clean.
- Mutation check (2026-11-13): a wrong constant in `VfxHandler_Bomb` (flash step 0x11), a wrong cell offset in collision's `cellAt` (+1) and a wrong depth in `AINodeUpdateCurrent` (forward search 9) each failed `--all` (19 functions, including every caller of the cell lookup).
- Runtime change for it: `callGuestFromNative` called off a fiber (only the oracle does that) resumes a recompiled function that returned early (a self call made a jump) in place, as the dispatcher would, and throws instead of yielding if guest code would wait.

### How to check a batch (2026-11-13, oracle first)
Comparing every call (`RC_SHADOW_ALWAYS`) copies and compares the 32 MB of RAM several times per call; with all VISFX names in it a demo race on level 20 ran at 0-1.8 fps. Sampling (`RC_SHADOW_RATE=20 RC_SHADOW_FIRST=1`, no ALWAYS) ran at 28-47 fps and still made 2,546 comparisons in 2 minutes. So:
1. Random inputs offline first, for the new functions: `tools/oracle.sh --only <new>` (300 inputs on each level dump; add `--cases 1000` or `--seed 1` for float-heavy or risky ones). Fix until it passes. Then `tools/oracle.sh --all` before every commit.
2. Live, only where the oracle cannot reach: functions it skips or that have no setup (NOFUZZ, BLOCKING, list printed at the end), and as an occasional whole-game check after a unit is finished: `RC_SHADOW_ONLY=<names> RC_SHADOW_RATE=20 RC_SHADOW_FIRST=5 tools/shadow.sh LEVEL 120 0`. Put a name in `RC_SHADOW_ALWAYS` only if it is called rarely (level init/term, once-a-race effects), never VfxRender, VfxSortFunc or per-frame handlers. The live random test (`RC_SHADOW_ONLY=<new>,VfxSortFunc RC_SHADOW_ALWAYS=VfxSortFunc RC_SHADOW_FUZZ_DELAY=25 tools/shadow.sh LEVEL 120 300`) is now only for a function that fails offline but whose original may depend on live state.
3. While fixing one function, run just that function.
4. Game runs of 120 s or less; check `pgrep -fa rc_revenge_pro` is empty first (shadow.sh keeps the game until its timeout and overlapping runs share a sandbox).
5. Check by risk (from the error rate, 2026-11-13: of 516 native functions about 89% matched on their first test, about 10% were fixed after one, about 1% slipped past the tests). Short leaf functions with no `asm_facts.py` warnings, no stale stack reads, no float maths and no guest calls: build plus the oracle. Everything else (stale stack, float-heavy, guest_call, recursive, flagged by asm_facts): the oracle with more inputs plus a sampled live run.
6. Test a whole batch at once and re-run only what failed.
7. Give agents whole families at once (functions that are near-copies, such as SpeedUp/BoostSpeedUp or a scenery effect's handler and renderer) so they share one helper.

## Europe version (2026-11-18)
(History: since 2027-01-02 there is no second build; one program runs both discs, "One way for both discs".)

The Europe disc (SLES-50077, `../disc_eu/`, `SYSTEM.CNF` VMODE = PAL, four languages) runs both recompiled-only and with the natives, from the same native source as USA. Its executable is unstripped too, with the same 5,525 symbols in the same order, the same 2,486 functions and byte-identical VU microcode (`vu1/` is shared). Section sizes match except `.text` (+0x240) and `.lit4` (one float less, 0x327bf8's 2104.0, read only by `RdrPolyInitCamera`); everything from `.data` on starts 0x280 later, and `.sdata` has a few statics in a different order. Data that differs: `origSpeedClutG`, the `revolt2*Id` strings, `moduleToColListG`, `arcTanTableG` (12 words), a few unnamed `.rodata` words and `.sdata` 0x3280c0 (the version string).

**Which functions differ** (`tools/version_diff.py`, output `decomp/generated/eu/version_diff.txt` and `changed_functions.txt`). Method: per function by symbol key (rcelf.py: the name, or name#n for the n-th of a repeated name); equal bytes: identical; otherwise compare with the j/jal targets and the 16-bit immediates of lui, addiu, daddiu, ori and every load/store masked; if equal, every masked field is then explained: the addresses the code computes (jal/j targets, lui+lo pairs, $gp-relative accesses) must map USA -> Europe through the symbols (symbol + offset, else the same section offset; `.lit4` by the value read), and any other differing immediate is a constant change. Result: 650 identical, 1,735 relocated only, and 101 that behave differently: 39 with constant changes only (masked-equal: the masking alone would have hidden them), 12 different at the same size, 50 resized. In the Europe build their 77 natives are not registered (`rc::fns::X.sameAsReference` is false, generated from the list), and each starts with `RC_DIVERT_IF_CHANGED`, so other natives' direct calls go to the Europe recompiled function.
- Constants, PAL screen (240 -> 256 lines and a taller safe area): `AMenuProcessScreenAdjust`, `AMenuDisplayOptions`, `AMenuDrawRect`, `AMenuDrawScreenBox` (0xf0 -> 0x100 and the box limits), `AMenuSnapsize`, `AMenuRectClipEnd`, `BuildProgTTSub`, `ScreenAdjust`, `HudTopRight`, `HudBottomLeft`, `HudMiddle`, `HudPanel`, `HudCreate`, `HudMenuBorder`, `HudWrongWayX`, `HudLost` (0x788 -> 0x780), `HudSprite`, `HudSpriteHI`, `HudRotSpriteHI`, `HudSpriteMirror` (a float 1928 -> 1920), `LoadSaveMergeGameDataWithLoadedData`, `MainInit` (screen offsets), `SetFrameWindow` (split-screen windows 0x70 -> 0x80 lines), `TEditDEBUGDisplayCursor`, `TEditInitialiseEditMenu`, `TEditDisplay2DGridLines`, `TEditRender2DModule`, `VfxRenderer_SpinPickup`, `VfxRenderer_ReadySteadyGo`, `RdrState_Init`, `RdrState_SetStateBlockToDefaults` (GS scissor 0xed -> 0xfd lines), `LsFrameInit`, `RdrAlphaCameraToRdrCamera` (screen half-height 56 -> 64), `GfxP2_Init` (display mode 2 -> 3, PAL), `ParseSelectionTags` (listed for its two statics stored in the other order: the same behaviour, see the FRONT write-up).
- Constants, timing: `SysTimerInit`, `SysTimerAdd`, `SysTimerGet`, `SysTimerHandler`: timer 0 compare 0x3d86 -> 0x3d09 (the 15,734 Hz NTSC line rate against 15,625 Hz PAL).
- Different or resized, by area: front end and menus (languages, PAL layout): `AMenuDisplayNewScroll`, `AMenuDisplayAreaMenu`, `AMenuProcessAreaMenu`, `AMenuProcessAll`, `AMenuDrawBorder`, `PTTScroll`, `NewPTTScroll`, `BuildProgress`, `CreateProgTTMenuBox`, `GetNewMenuFiddleFactor`, `FrontSetupClass`, `FrontEndInit`, `FrontEndProcess`, `BuildKeyDefinitions`, `ProcessRewardMessage`, `DisplayRCRevengeBanner`, `FEStartPos`, `CameraDestination`, `FontSpecialCharacterOrColourChange`, `TEditRenderResourceMeter`, `HudBottomRight`; memory card (language save data): `LoadSaveKeepCheckingFreeSpaceOnCards`, `LoadSaveProcess`, `LoadSaveCheckModeAvailable`; display and frame (PAL mode, 50 Hz): `DisplaySetMode`, `MainGameProcess`, `MainScreenGameInit`, `CheckPads`, `GfxP2_RenderDmaSendActual`, `GfxP2_Tex`, `GfxP2_TexExt`, `GfxP2_TexFX`, `GfxTex_ManageTexture`, `GfxTex_Update`, `RdrPolyInitCamera`, `RendObjRender`, `BackdropDisplayBMP24` (the splash pictures, 256 lines); movies: `mpegOnInterruptPLAY`, `mpegOnInterruptLOAD`, `playMpeg`, `MpegLoadFile`, `MpegInitSplash`, `MpegSplashFrame`; loading and game: `BBLoad`, `LevelLoadGameLevel`, `CarListConstructDaemon`, `SvfConstructDaemon`, `ObjectInitRendObj`, `TColMakePolyList`, `TColComputeCellResidency`, `CarColColDetCars`, `GameTaskSpecialPhysicsCases`, `AINodeGetReSpawnNode`, `CameraFree`, `PathPilotEndCallbackHOP`, `VfxUpdate`, `VfxRenderer_DamageLightning`, `Vfx2PodiumPlay`; sound: `RCMusicFadeControl`, `RevSfxUpdateAmbient`, `SfxDoSfx`; `printf` (resized). Most of these look like compiler differences around a few changed constants (register allocation shifted), not new logic; they are left recompiled in Europe until checked one by one.

**Design: compile-time, one binary per version.** The recompiled code already exists once per executable (its function names carry their addresses), so a build is per version anyway; selecting the native code's addresses at compile time costs nothing at run time, keeps every address a constant the compiler folds (the USA objects of all 108 native and override files came out byte-identical in code, relocations and data before and after the conversion, `objdump -dr` and `-s` compared), and leaves no lookup table to get wrong at run time. CMake `-DRC_VERSION=usa|eu` picks `output/` or `output_eu/`, `decomp/generated/<version>/` (first on the include path) and defines `RC_VERSION_EU` and `RC_ELF_NAME` for the hand-written files only. `tools/gen_addrs.py` writes `rc_addrs.h` (`rc::sym::<key>` for every symbol, section starts and ends, `image_end`, `lit4_<usa address>`) and `rc_fns.h` (`rc::fns::<name>`: address, recompiled function, sameAsReference). The registration macros take the function by name. `rc_globals.h` comes from `tools/stabs2c.py` per version (the types are identical).

**The conversion** (`tools/addr_convert.py`, decisions in `tools/addr_review.txt`): 3,589 hex literals in the image's address range in `decomp/` and `overrides/`: 1,431 registration addresses removed, 1,420 exact symbol starts, 220 used where only an address makes sense (`guest_call`, `at<>`, `guest_host`, `constant`...), 517 reviewed by reading the code: 408 addresses (including 2 inside functions that changed, used only by those functions' own natives), 109 not converted by the tool (108 left as written, plus the overrides' end of `.text`, written as `sym::sec_text_end` by hand): colours such as the surface table in `misc.cpp` and sprite colours, sizes, masks, GS and SPU addresses, random ranges, the random generator's constants, `0x100000` as a size or a RAM bound. 3,480 rewritten in 100 files, plus the overrides' recompiled-function references and the ELF/ISO names by hand. `tools/check_addr_mapping.py` checks the mapping itself against both executables' code: all 3,511 addresses that unchanged Europe functions compute equal the headers' values; the 39 values the same in both versions are constants (each is among the reviewed `keep` literals, none was converted).

**PAL.** The game sets PAL through `GsSetCrt` (mode 3); the runtime already ran 50 Hz vblanks for it. Runtime change (`EeScheduler::fieldRate()`): the CD stream's sector production and the MPEG picture interval assumed 59.94 fields per second, which made the 25 fps movies play 20% slow at 50 Hz; they now use 50 Hz in PAL (NTSC arithmetic unchanged). Measured on the Europe build: the publisher movie (250 pictures) spans 485 fields (9.7 s), each logo screen holds 300 fields (6 s, the game's 300-vblank wait), the front end runs at a steady 50 fps, races at 33-50 fps (the race timer counts 50 frames per second, as on a PAL console); audio 48 kHz with no underruns. Output is presented at 640x480 as for USA (the 256-line frame scaled). Screenshot sets: boot, movie, language menu, attract race; a scripted walk (cross through Language, Race Menu, Championship, Bronze Cup) into a real race with the HUD and lap timer.

**Checks.** EU oracle (`RC_VERSION=eu tools/oracle.sh --all`, dumps 5, 17, 18, 20 and menu captured with `RC_VERSION=eu CAPTURE_BINARY=$PWD/build-eu/rc_revenge_pro tools/capture_dumps.sh`; level numbers are the same): first run 1260 ok, 1 FAIL, 2 known, 1 skipped, 90 without a setup (1,354 registered). The failure, `BuildRanking` on level 18, was a native bug that only the Europe demo state reached: `SortRanking` calls `TagToCar` with player 1's tag, which is 0 in a demo race, and `TagToCar` then returns its `$a1`, which the original holds the computer-car count in; the native now passes it. After the fix: 1261 ok, 0 FAIL, 2 known (`sceVif1PkTerminate`, `sceVif1PkAddCode`: the listed wild-pointer VIF packet cases), 1 skipped, 90 without a setup (435 s). Live, level 17, 115 s sampled (`RC_VERSION=eu RC_SHADOW_RATE=20 RC_SHADOW_FIRST=1 tools/shadow.sh 17 115 0`): 2,603 compares, only the known `TaskProcess` and `InputSnapshot` artefacts. Mutation check: four wrong mappings planted in `decomp/generated/eu/rc_addrs.h` at once (`frontEndVarG` + 0x10, `lit4_327bd0` moved to the next float, `TagToCar` pointing at `CarToTag`, `racePointsG` + 1): `--all` failed 32 functions (27 menu, HUD, path, loading and pause functions for `frontEndVarG`; `Rdr_Init` and `Rdr_SetupCamera` for the float; `BuildRanking`). Planted alone, `TagToCar` failed only `BuildRanking` (1 of 40 inputs, level 18) and `racePointsG` only `BuildResults` (3 of 40, level 17; it passed `--all`'s 20 inputs): the results-screen setups are thin there. USA after all of it: `--all` 1330 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (480 s), the same counts as before; live level 17 (115 s, sampled): 2,594 compares, only the known `TaskProcess` and `InputSnapshot` artefacts. `BuildRanking` and `SortRanking` with the fix pass 300 inputs on seeds 3-5 on both versions.

**Open:** the 77 natives of changed functions (and the 24 changed functions without natives) are recompiled in Europe; decompiling the Europe variants is future work, as is a per-version `oracle_known.txt` (currently shared). Capturing dumps while a build runs failed (the demo did not reach frame 600 within 150 s); capture on an idle machine.

### All changed functions native in Europe (2026-11-24)
Every one of the 101 functions in `changed_functions.txt` now has a native registered in the Europe build (`RC_VERSION_VARIANT`; `tools/variant_status.py` writes `decomp/generated/eu/variant_status.txt` and `--check` fails if one is not). Before, only 25 were variants and the rest ran Europe's recompiled function, which is why USA-only fixes and enhancements missed Europe. How each was read: `tools/asm_listing.py NAME --diff` (it now keeps a `lui` whose value is not an image address, so float constants such as HUD y 1928 -> 1920 show; before it hid them). What differs, by file (each file's header comment lists its variants):
- PAL screen, 256 lines (`kScreenLines` 0xf0/0x100 and `kScreenScissor` in `rc_decomp.h`): `AMenuSnapsize`, `AMenuRectClipEnd`, `AMenuDrawScreenBox`, `DisplaySetMode` (also display driver 0), `RdrState_Init`, `RdrState_SetStateBlockToDefaults`, `VfxRenderer_ReadySteadyGo`; the 2D origin's y 0x780 instead of 0x788 (`HudSprite`, `HudSpriteMirror`, `HudSpriteHI`, `HudRotSpriteHI`, `HudWrongWayX`, `HudLost`, `HudMenuBorder`); the split screen (`MainInit`, `MainScreenGameInit`, `SetFrameWindow`, `LsFrameInit`, `RdrAlphaCameraToRdrCamera`, `RdrPolyInitCamera`); pictures 8 lines down (`BackdropDisplayBMP24`, `mpegOnInterruptPLAY`, `MpegLoadFile`, `MpegSplashFrame`; `playMpeg` keeps rows 0 and 0x100).
- Layout: `AMenuDrawRect` (one line lower), `AMenuDrawBorder` (top row 5 above the menu, one more side row), `AMenuDisplayOptions` (key hints 16 lower, text offset +4), `AMenuDisplayNewScroll` (spare offset cleared, no x 0xf5 case), `AMenuProcessScreenAdjust` (y +0x38), `GetNewMenuFiddleFactor` (the tofsp offsets + 3), `BuildProgress` (its own clip and start, see the code), `makeBox` (page boxes 0xb4 high: `BuildProgTTSub`, `CreateProgTTMenuBox`), the HUD panel (`HudCreate`, `HudTopRight`, `HudBottomRight`, `HudBottomLeft`, `HudMiddle`, `HudPanel`), `VfxRenderer_SpinPickup` (0x80).
- Timer 0's period 0x3d09 instead of 0x3d86 (`SysTimerInit`, `SysTimerAdd`, `SysTimerGet`, `SysTimerHandler`).
- The same body (register use, store order, unrolling; read side by side): `AMenuDisplayAreaMenu`, `AMenuProcessAreaMenu`, `AMenuProcessAll`, `PTTScroll`, `NewPTTScroll`, `FontSpecialCharacterOrColourChange`, `VfxUpdate`, `Vfx2PodiumPlay`, `VfxRenderer_DamageLightning`, `GfxP2_Tex`, `GfxP2_TexExt`, `GfxP2_TexFX`, `GfxTex_ManageTexture`, `GfxTex_Update`, `CheckPads`, `playMpeg`, `MpegInitSplash`, `mpegOnInterruptLOAD`, `AINodeGetReSpawnNode` (the USA one unrolls its search twice), `CameraFree`, `CarColColDetCars`, `TColMakePolyList`, `TColComputeCellResidency`, `CarListConstructDaemon`, `RendObjRender`, `ObjectInitRendObj`, `SvfConstructDaemon`, `GameTaskSpecialPhysicsCases`, `LevelLoadGameLevel`, `RCMusicFadeControl`, `RevSfxUpdateAmbient`, `SfxDoSfx`.
- A latent Europe bug fixed on the way: natives of unchanged functions that inline a changed function's body ran the USA constants in Europe. `RdrAlphaAddToDmaChain` and `RdrAlphaAddTriangles` call `RdrAlphaCameraToRdrCamera` in the original but inline it (`alphaCamera`), so Europe's split-screen transparent triangles used 56 instead of 64; `alphaCamera` now follows the version.
- Checks: Europe oracle (`XDG_CONFIG_HOME` with aspect 4:3: at 16:9 the natives' widescreen anchoring makes every 2D function differ from its original, in both versions) on all 101 at 300 inputs, 8 level dumps and the menu dump: 91 ok; the 8 without a random setup (GfxTex_ManageTexture, GfxTex_Update, LevelLoadGameLevel, MainInit, RdrState_Init, RdrPolyInitCamera, RdrAlphaCameraToRdrCamera, and MainGameProcess from before) were checked in play; FrontEndInit and FrontEndProcess fail the same way in USA (the front end's enhancements). The oracle caught one ordering difference: Europe's mpegOnInterruptPLAY reads the buffer slot before storing mpegLooping/mpegSwitch (swatch -1 reads mpegLooping). In play, in-process shots of the previous Europe build against the new one, same walks: menus, progress, time trials, options pages, Display, four languages, memory card save and the card select screen, Track Editor, single-player race at 4:3 and 16:9 with the pause menu, two-player vehicle select, race and pause menu, splash screens and the attract demo: identical apart from animation and driving; USA smoke (menus, two-player, race at 4:3) identical too.
- The e7202e8 wrappers (`widescreen::installScopeWrappers`, the recompiled Europe HUD/2D functions wrapped in anchor scopes) are gone: the natives' own scopes now do it in both versions.


### HUD and menu scale (2026-11-24)
Settings `hud_scale` and `menu_scale` (1.0x to 0.5x in steps of 0.1, Display page; `RC_HUD_SCALE`, `RC_MENU_SCALE` in
percent). Built on the widescreen anchor scopes (`rc_widescreen.cpp`), which now apply an affine map to x and y of
every vertex a scope wrote to the 2D packet: the widescreen x scale about the element's anchor, then the HUD or menu
scale about a point in the region it belongs to.
- HUD (the `Hud` scopes of `HudTopRight`, `HudBottomRight`, `HudBottomLeft`): toward the anchor's corner. `HudMiddle`
  now has two scopes with the new `AnchorScope::kAuto` (the wrong-way/lost signs; the weapon count and icon), which pick
  the nearest edge in thirds of the screen (the weapon sits top centre in one-player, at the left of each half in split
  screen; the PS2 drew player 2's lower down, so it shrinks toward that half's bottom left).
- Split screen: the region is the half the element's box is in; one across the line between them (the map) scales
  toward the line. The halves meet at line 0x70 from the frame's top in USA (0x80 in Europe; the 3D scissors in
  `MainScreenGameInit`), and the frame's top is the menus' 2D origin y 0x780 in both versions (the HUD's origin is 0x788
  in USA, 8 lines lower), so the centre is GS y 0x7f8 in USA and 0x800 in Europe. Widescreen correction stayed off for a
  split-screen HUD until 0.5 stage 4 ("Aspect Auto and the split-screen HUD"); the scale applies there too.
- Menus (the `Ui` scopes: sprites, rectangles, lines, glyphs) toward the screen's centre; the key-hint line
  (`AMenuDisplayOptions`, `MenuRowScope`) toward the bottom; the race's other 2D outside the pause menu (`RaceMenuScope`)
  takes the HUD scale. A menu's clip rectangle (`AMenuRectClipStart`) is moved the same way (`menuScissor`), so scrolled
  lists still clip to their box. Wide bars (620+ pixels across) keep their width; full-screen backgrounds and fades are
  left alone, as for widescreen.
- Nothing outside the screen as drawn is moved (box wholly left, right, above or below the frame): the front end draws
  its build string "0.13R-NTSC" (USA; `VersionDisplay`, every front-end frame) above the top edge, and `HudPanel` prints a
  "." at (-100, -100) to set up the font; scaled toward the centre they came into view.
- A packet sent while a scope is open (`GfxP2_RenderDmaSendActual`) has the scope's vertices so far placed first
  (`packetSending`), and the scope continues in the next buffer (`packetSent`).
- Checked by in-process shots (`PS2X_PAD_LIVE` walks, own sandboxes and settings files): USA and Europe single-player race
  and pause menu and Game Options at 1.0x and 0.5x (16:9, and USA 4:3), two-player race and pause menu at 1.0x and 0.5x
  in both versions (each half's position, laps and speed in its own half's corners, the map at the line), the front end's
  main menu, Options, Display, Audio, cup select and vehicle select at 0.5x; text is readable at 0.5x at the default 2x
  internal resolution in a 1280x720 window.

### Font: "D" one pixel wider (2026-11-24)
The menus' proportional font (widths dumped from its table: `D` 14, `i` 6, `O` 16, flags 3) draws every glyph one texel
over the previous one's last column (flag 1), and its `D` fills its cell to the right edge, so it touched the next
letter: "Display" (our page) but also the game's own "Directions" (pause menu) and "Debug Menus". `FontPrint`,
`FontPrintFX` and `FontLength` now advance one pixel more after a `D` in the proportional fonts (`kern` in `font.cpp`);
the glyph is drawn as before, and every width (centring, wrapping, the key-hint boxes) comes from `FontLength`, so they
agree. All languages and both versions (the same font code). Checked: Game Options page and pause menu at 1.0x and 0.5x
menu scale, USA, before and after.

### Button prompts (2026-11-24)
Setting `button_prompts` = ps2 | match | off (Display page "Button prompts", `RC_BUTTON_PROMPTS`). The menus' texts put
button pictures in with "}0" to "}7", which the font (`fontSpecial`, the native FontSpecialCharacterOrColourChange)
hands to the picture function `AMenuDisplayPsxKey` (the PS2 key sheet, 32 pixels each): 0 left/right arrows
("}0Change"), 1 up/down arrows ("}1Move"), 2 and 3 single arrows (not seen in the texts), 4 square, 5 circle, 6 cross,
7 triangle (the key hints "}7Back }6Select", the controller layout pages "Accelerate }6 button"). `rc_prompts.h` /
`src/amenu_prompts.cpp` draw them instead when the setting is not ps2, and `FontLength` uses the same widths, so the
key-hint boxes, centring and wrapping fit.
- Match controls: the device is the one the player pressed last (`ps2_input_bindings::promptDevice`; the window loop
  counts key and gamepad presses; in the menus player 1's is any device, as the menus take them all); before any press
  a gamepad if there is one. The player: 2 on the game's "Define Player 2 Controls" page (its UI group tag 0x10000215),
  else 1. A face button bound to a gamepad button shows the gamepad's own label (`SDL_GetGamepadButtonLabelForType`
  with the type cached when it is opened): Cross/Circle/Square/Triangle the PS2 picture of that shape, A/B/X/Y a dark
  round button with the letter in green, red, blue, yellow; any other input (shoulders, Start, triggers, keys) a dark
  key cap with its name (`sourceName` without "Pad "). The arrows stay pictures while both are on the d-pad or the
  arrow keys, else a cap "J/L". An unbound control shows the default the menus fall back to.
- Off: the key-hint line under a menu is not drawn (`AMenuDisplayOptions`); in other texts (the layout pages, the Track
  Editor help) buttons are named by place in the language's pattern, so the sentence still reads: face buttons "left,
  right, bottom, top" / "de gauche, de droite, du bas, du haut" / "Linke, Rechte, Untere, Obere" / "izquierdo, derecho,
  inferior, superior" ("bottom button", "Touche du bas", "Untere-Taste", "botón inferior"), shoulders and triggers
  "left shoulder", "right trigger" (French "gauche haute", "droite basse"; German "Linke-Schulter", "Rechte-Trigger";
  Spanish "lateral izquierdo", "gatillo derecho"), START "pause" ("the pause menu"); the d-pad and stick wording is
  neutral already and stays. An arrow picture is left out with the space after it.
- Button names written as words (2026-11-24, follow-up): the layout pages print each row's right column as its own
  string ("R2 button", "Touche LÅ", "L2-Taste", "botón L2"; the game writes the 1 of L1/R1 as byte 0xc5, its font's
  narrow one), and the Track Editor help's prose has "the L2 button", "the LÅ button", "the START button/menu",
  "the }6 button". `rc_prompts::rewrite`, called at the top of `FontLength`, `FontPrint` and `FontPrintFX` (not in PS2
  mode), turns these words (L1, LÅ, R1, RÅ, L2, R2, START, as whole words) into "}" and a token byte (0xe0 + its
  index in a table of the original words) in place, and a whole string (or "/" and the rest) that is one of the
  layout pages' d-pad and stick phrases (13 in the four languages, in the game's encoding: o-acute is 0xb3) likewise;
  the string only gets shorter. The font draws a token as the setting says, and in PS2 mode as the original words,
  so switching back needs no undo. Match: the binding (a PlayStation pad's names L1, R2, Select; other pads RB, LT,
  Back; keys); a phrase stays words on a gamepad whose d-pad/sticks are on their default inputs, and when nothing is
  bound (player 2's keyboard has no stick keys), else key caps ("A/D"; English "right analog stick back" is the down
  key, the other languages name the stick on both rows, so up/down). Pieces of a prompt (a picture, a round A/B/X/Y,
  a key cap, words in the line's colour) are measured with `FontLength` and printed with `FontPrint` inside the
  font's own call; a counter stops those nested calls from rewriting. Other places checked for written button
  names: the pause menu and its pages, the track directions option, the options pages and the Track Editor's menus
  have none (all their buttons are pictures). The Spanish layout page's handbrake row is garbled in the game's own
  data ("Botón" left, "RÅ Freno de mano" right); its R1 follows like any other.
- Drawing: polygons as fans of `RectRender` quads (each draws (v0, v3, v2) and (v0, v1, v2)); the 2D is depth-tested
  (greater), so the rim is drawn at the PS2 pictures' depth and the face at half of it (in front), the letter at 0. The
  label is printed with `FontPrint` from inside the font's own line: the sprite parameters (scratchpad) and the font
  colour are saved around it. Lines are twice as tall as pixels are wide, so a round button is 26 by 14.
- Test aid: `PS2X_SDL_VIRTUAL_PAD_TYPE=ps4|xbox` gives the virtual SDL gamepads a DualShock 4's or Xbox 360 pad's
  vendor and product, so SDL types and labels them that way; `RC_PROMPTS_LOG=1` logs each key hint string and what each
  picture became.

### Vertical split screen (2026-11-24)
Setting `split` = horizontal | vertical (Display page "Split screen", `RC_SPLIT`; `rc_split.h/.cpp`). Vertical: player 1
on the left half, player 2 on the right, in both versions, live (also from the pause menu's Display page).
- How the PS2 splits: both halves use the full screen's projection; `LsFrameInit` and the alpha camera move the centre
  by `vertDrawOffset` (-/+56, Europe 64), `RdrPolyInitCamera` writes the y centre by `gRdrPolyPlayer` (USA 1992 / 2104, Europe 1984 / 2112),
  `SetFrameWindow` sets the scissor (lines 3-0x6f / 0x70-0xed, Europe 0x7f / 0x80) and an unused `gRdrPolyOffset`. Every
  shape packet carries the GS x centre one word before the y centre (track/alpha/water `writeShapeCamera` base+0x20,
  `Rdr_VUShape` 0x150, skin 0x100, `RdrPolyInitCamera` 0x110); the templates hold 2048, the ring entries keep what was
  written last, so the x centre is now always written (`split::centreX()`: 2048, or 2048 -/+ 160 for a half).
- Side by side: scissors x 3-0x13d and 0x142-0x27d (a 4-pixel black gap; the PS2 has no divider graphic, only its
  3-pixel border), no vertical offset, x centres 160 pixels left and right of the screen's.
- Projection (`Rdr_SetupCamera`, the alpha camera, `VfxSetupCameraMatrix`): each half's dValX and dValY times
  zoom = sqrt((aspect / 2) / (4/3)) (at most 1; 0.71 at 4:3, 0.82 at 16:9, 0.94 at 21:9), dValX also times the
  widescreen hscale. The half's horizontal view narrows by that factor and its vertical one widens by its inverse (as
  tangents), so the loss is shared, pixels stay square, and the car sits a little above the half's lower third. Keeping
  the PS2's scale would have cut the horizontal view in half (a slot); matching the 4:3 horizontal view would make the
  vertical view 1.4-2x taller (fish-eye). The camera's side planes are set to the half's edges and its top/bottom
  planes widened (`split::halfAngles`); the cell view cone (`View3dInitViewconeReject`, built from window 0 for both
  halves, cached by window and D) is widened the same way (`split::viewCone`), and rebuilt when the setting changes
  (`split::frameWindow` clears `init3dVarG.winStore`). The camera itself (the PS2's split-screen look-at scale) is
  unchanged.
- The ready-steady-go sprite: the PS2 draws it once, through player 2's camera, with a full-screen scissor; side by
  side it is drawn in each half with that half's scissor (`VfxRenderer_ReadySteadyGo`). The pickup flying to the weapon
  box aims at the box's new place (`VfxRenderer_SpinPickup`).
- HUD (`rc_widescreen.cpp` `sideBySideMap`, in the anchor scopes): each element is measured, assigned to the player
  it is drawn for (`mainVarG.iWhichSplitScreen`: player 2's panel crosses into the top half while it slides in at the
  start; other race 2D by where it is), and moved keeping its distance from the edge it is anchored to: player 2's top-right panel and speed to the
  right half's corners, player 1's mirrored (the panel and the speed at the screen's left edge), both weapons (the
  `kAuto` element at an edge) at the top by the line between the halves (player 2's raised to player 1's height,
  `hudVarG` +0x8c/+0x90), the wrong-way and lost signs to their half's centre column, the map (the element across the
  PS2's line) centred on the new line, its bottom 8 lines above the screen's. In USA player 2's HUD sits 8 lines higher in
  its half than player 1's (HUD origin 0x788, panel 0x70 down, halves meeting at 0x78), corrected. Then the widescreen
  correction (on again side by side: the halves are narrow) and the HUD scale toward the new corner. The pause menu,
  results and cup ranking (`RaceMenuScope`) and the two-player vehicle select (front end, status 0) are not affected.
- Test aid: `RC_HUD_TEST=1` gives every player three of a weapon and shows player 2 going the wrong way (`HudMiddle`),
  so screenshots show the whole HUD. `RC_SPLIT_LOG=1` logs the mode and zoom when a split race starts or the setting
  changes.
- Not changed: sound panning (the PS2 mixes both players' sounds the same way), the follow camera.

### Pause menu: A on the gamepad resumed the race (2026-11-24)

User report (Europe, two players, player 1 `p1_device=pad1` on a Steam Controller, player 2 `p2_device=keyboard`): in
the race's pause menu, A on the pad closed the menu whatever item was highlighted (the highlight did move); player 2's
N selected. The same walk with an SDL virtual pad as player 1 (Europe, the user's settings: 16:9, vertical split, 144,
Match prompts) selected correctly (Quit Race opened its confirmation, Game Options its page), so the gamepad path,
the menu code and the 144 Hz ticks were not it. The only way A becomes "close" there is Start: `pauseMenuStep` resumes
the race when the player who paused hits Start (`InputHit(3)`) in the same frame. Menu mode (`readPort`) added the
keyboard to player 1's port under player 1's key bindings (Enter = Start, arrows, F = Cross) whenever player 1 was
not on the keyboard, even when player 2 reads it. A Valve controller in its keyboard-and-mouse lizard mode types Enter
with A (Escape with B, arrows with the d-pad), and the user's Steam Controller (28de:1303, Bluetooth) has a
keyboard-and-mouse interface ("Steam Ctrl (BT)", event18); so A arrived as Cross + Start on port 0 and resumed the race,
while the d-pad's arrows only doubled the same move. Reproduced in-process with the new `key` live lines (pad1 A and
key Enter together: menu closed, both versions' code path) and fixed: menu mode leaves out a keyboard player 2 reads
(as it already left out player 2's gamepads); `promptDevice` likewise. Not proven on the hardware: that the
controller types Enter while SDL's HIDAPI driver has it open. `PS2X_GAMEPAD_LOG=1` now logs key presses, so a session
log shows it. With player 1 on Auto (keyboard + gamepads) such a controller's Enter is still player 1's Start.
Checked (own sandboxes, `XDG_CONFIG_HOME` settings with the user's values, `PS2X_SDL_VIRTUAL_PADS=1`): Europe and USA,
pause by pad, two downs to Quit Race, pad A + key Enter: before, the race resumed; after, the confirmation opened;
Europe, player 2 pausing and choosing with keys 0, K, N: confirmation opened.

### Steam Controller (2026) lizard mode off while the game has it (2026-11-24)
The user's 2026 Steam Controller (28de:1303, Bluetooth, SDL's HIDAPI driver on /dev/hidraw1) kept typing Enter, arrows
and Escape (and moving the mouse with the right trackpad) all through a session with the game holding it (Europe
`session.log` with `PS2X_GAMEPAD_LOG=1`). SDL 3.4.20's driver for it (`SDL_hidapi_steam_triton.c`, unchanged on SDL's
main) only sends `ID_SET_SETTINGS_VALUES` { `SETTING_LIZARD_MODE` = off } every 3 s and nothing when it closes ("the
watchdog" turns it back on); there is no hint for it (`SDL_HINT_JOYSTICK_HIDAPI_STEAM` only enables the drivers). Its
driver for the 2015 controller does the whole job (on open `ID_CLEAR_DIGITAL_MAPPINGS`, `ID_LOAD_DEFAULT_SETTINGS`,
trackpads to none; on close the default mappings and settings). Linux's hid-steam (it binds 1302-1305, `STEAM_QUIRK_IBEX`)
turns the 2026 model's lizard mode off with `ID_CLEAR_DIGITAL_MAPPINGS` (0x81) plus `SETTING_LIZARD_MODE` 0 (and its
Steam watchdog off), on with `ID_SET_DEFAULT_DIGITAL_MAPPINGS` (0x85) plus `ID_LOAD_DEFAULT_SETTINGS` (0x8e), feature
report id 1; and it turns it on itself when the last program holding the hidraw node closes it (`steam_client_ll_close` ->
`steam_register` -> `steam_set_lizard_mode(lizard_mode)`), so a crash or a kill leaves no controller without its
keyboard. So the keys come from the digital mappings, which SDL's 2026 driver never clears.
- `ps2_host_gamepad`: for 28de:1302-1305 the game sends hid-steam's two lizard-off reports through
  `SDL_SendGamepadEffect` (the driver passes any 64-byte buffer on as a feature report) when the gamepad is opened and
  every 3 s (the watchdog stays on, as SDL leaves it, so nothing depends on the game ending cleanly), and the two
  lizard-on reports before it closes the gamepad (still connected) and at the game's end (`ps2_host_gamepad::shutdown`,
  called where the window loop ends; `main` leaves by `_Exit`, so no atexit). Logged once each way
  (`[gamepad] slot 1: Steam Controller lizard mode off (...)` / `on again`), refusals once. `PS2X_STEAM_LIZARD=1` leaves
  the controller alone. Changed 2026-12-08: sent once when the gamepad is opened, not every 3 s. On the user's
  wireless puck (28de:1304) the two reports held the game's thread 4-6 ms every 3 s (`PS2X_PAD_TIMING=1`), a visible
  dip with variable refresh; with them sent once, lizard mode stayed off through a 2-minute session (SDL's own 3 s
  `SETTING_LIZARD_MODE` refresh keeps the watchdog from firing). `PS2X_STEAM_LIZARD_REFRESH=<s>` resends at an interval.
  The 2015 controller and the Deck: SDL's drivers already do it (the game now closes its gamepads
  at the end, so SDL's 2015 driver restores lizard mode then too).
- Not done: ignoring the controller's own keyboard device in the game's key input. raylib (GLFW) gives no source
  device for a key, and on Wayland (the user's session) all keyboards of a seat arrive as one, under SDL too; only
  reading the evdev node beside the window system would tell, which is not clean. With the reports above the keys
  should not come at all.
- Test aids: `PS2X_SDL_VIRTUAL_PAD_TYPE=steam` gives the virtual pads 28de:1303 and logs each effect they receive;
  a `PS2X_PAD_LIVE` line `quit` ends the game as the window's close button does. Checked (Europe, own sandbox): the
  virtual Steam pad got `01 81 00` and `01 87 03 09 00 00` at open and every 3 s, nothing while unplugged, the pair again
  when plugged back, and `01 85 00`, `01 8e 00` at `quit` (exit 0). Not checked on the hardware (not connected while
  this was done): the hand test is in AGENT_USAGE.

### Pause menu: the prompts follow the player who paused (2026-11-24)
When player 2 pauses a two-player race (`mainVarG.pauser` 2, +0x364, while `pauseMenu` +0x366 is 1), only player 2's
input picks there, so `rc_prompts::promptPlayer` now answers player 2 and the key hints show player 2's device and
bindings (keyboard: U Back, N Select, I/K Move; before: player 1's Space / F / arrows or A). The quit confirmation's
place: its menu header has flags 0x1825 (centred across and down, `AMenuSnapsize`), moreFlags 0, drawn inside
`PauseMenuProcess`'s `RaceMenuScope`, so the side-by-side HUD mapping never moves it; in-process shots of both versions,
vertical and horizontal, player 1 or 2 pausing (keys and a virtual pad, window scale 1 and 3), show it centred on the
screen every frame from opening to the front end. A box in the left half was not reproduced; a screenshot of it (and
which item and device led there) would be needed.

### Car limits (2026-11-24; the 9-12 car code removed 2026-12-17)

A race has 2 to 8 cars in both modes (`cars::kMaxCars = 8`, rc_cars.h): single race 2-8 as on the PS2, two players 2-8
(the PS2's 6, raised). The championship always has 8. In November up to 12 were built (added grid rows, results lines and
places 9-12, texture banks for cars that do not fit in GS memory), then the limit went back to 8 and that code was not
reached any more. The user dropped the feature (2026-12-17: 8 is enough), so it is gone; **commit 877a5d9 is the last that
holds it** (rc_car_textures.cpp, rc_place_glyphs.cpp, gs_texture_bank.h, and this section's longer text: the survey of every
table sized for 8, the trigger boxes' place bits, GS memory per car type, frame rates with 12).

- **The counts.** Game Setup's "Single race Number of Cars" (MVAR tag 0x10000035, 2-8) and "Multi-player Number of Cars"
  (0x10000036, 2-6) are menu variables of the front end's level file; a new card has 8 and 4. `AMenuEntrySettingsMVAR`
  fills them from `gameConfig.singleCarCount/multiCarCount` (frontEndVarG +0x190/+0x194; `cars::entrySettings` raises the
  second's range to 8), OK stores them back (`Code::GameConfig`), and the race set-up takes `noAI = count - 1` or
  `count - 2` (`noHuman` 2), as do the Track Editor's races (`tedit_mainmenu.cpp`). The counts stay the memory card's while
  within the PS2's ranges; once one above them is chosen both go to settings.ini (`cars_single`, `cars_multi`, 0 = the
  card's; `RC_CARS_SINGLE`/`RC_CARS_MULTI`) and the card keeps at most 8 and 6, so a save still loads on a PS2. A count
  above 8 in an old settings.ini counts as 8.
- **Three tables stay moved** to the block of guest RAM at 0x4F8000-0x500000 (the top of the gap between the executable's
  .bss end, 0x4c7190 USA / 0x4c7410 Europe, and the game's heap at 0x500000; the runtime's own allocations stop at 0x4F8000,
  `kGuestHeapLimit` in the overrides): `aiVarG.raceOrder` (`cars::kRaceOrder`: ai.cpp, main2.cpp/main.h, pickup.cpp, tbox.cpp,
  weapon.h, visfx5.cpp), `mainVarG.cupCarList` (`kCupCarList`, 4 entries more than cars, because
  `MainSetCarsRemoveDuplicates` skips the players' cars) and `champPoints` (`kChampCars`, `kChampPoints`). Moving them back
  would gain nothing and risk what the first move broke (the podium, below).
- **GS texture memory with 8 cars.** `GfxTex_ManageTexture` places textures from 0x1E0000 up to 0x400000; past the end they
  are not uploaded. Level 18 in split screen with 8 cars, the fullest measured, ends at 0x3db900, so all fit.
- **Verification.** Functions whose oracle/shadow set-ups write `aiVarG.raceOrder` (pickup, physics fuzz) or the cup tables
  read other addresses than their recompiled originals; those comparisons are not meaningful.
- Test aids: `RC_TEST_AUTOPILOT=1` (the players' cars drive themselves with the computer's control), `RC_BOOT_CARS=<n>`
  and `RC_BOOT_SPLIT=1` (the `RC_BOOT_LEVEL` demo with n computer cars, split screen), `RC_CARS_LOG=1` (GS texture memory
  by car).

### Release: the launcher (2026-11-25)
The user will submit to Quiver Launcher (installs a project's GitHub release files; projects must not ship the game's
files and must ask players for their own copy). Chosen for now: option B, prebuilt game binaries plus the player's disc,
until Quiver's reviewers answer; option A (the game built on the player's machine) stays the fallback, and the launcher
serves both. Step 1, `launcher/` (README "The launcher"): standalone, SDL3 only, no game code. The game needs from the
disc only its executable (from which it reads the game's code and data) and the image; a run with nothing else extracted
loaded levels normally. Checked: set-up from the USA and Europe `.iso`s and `.cue`/`.bin`s (the converted ISOs equal the
reference images byte for byte), refusals for a BIOS dump and a PNG, both releases started through it to a race (level
5 demo) on the RTX 2060, and stopping the launcher (SIGTERM) stops the game. Not yet tried by hand: the first-run dialogs
and file picker (SDL3: portal or zenity). Seen in passing: the GS shader cache writes no files any more (`play.sh`'s
`build-decomp/shader-cache` is unchanged since 2026-11-19), so each run compiles its shaders.
Next: step 2, portable game binaries (an older-glibc build in podman, a minimal static FFmpeg with only the MPEG-2
decoder and swscale, SDL3 and the rest bundled); step 3, an AppImage with the launcher and both binaries, built locally
(it needs the disc) and attached to a GitHub release. The binaries need AVX2 (about 2013 on): say so in the release.

### Release: portable game binaries (2026-11-26)
Step 2: `tools/release/build.sh` builds the launcher and the USA and Europe games in a podman container
(`tools/release/Containerfile`: AlmaLinux 9, glibc 2.34, gcc-toolset-14, SDL3 3.4.20 built shared, FFmpeg 7.1.1 static
with only the MPEG-2 decoder, its parser, swscale and swresample, xxhash-devel) into `build-release-<usa|eu|launcher>`
and collects `dist/rc-revenge-pro/` (rc-launcher, rc_revenge_pro_usa, rc_revenge_pro_eu, lib/libSDL3.so.0; rpath
`$ORIGIN/lib`, stripped; `dist/` is ignored by git: it holds compiled game code). The same options as the dev builds
(no build type, `RC_GAME_OPT=-O1`). From the system the binaries need only libc, libm, libstdc++, libgcc_s, libz,
libGLX and libOpenGL, glibc symbols up to 2.34. Found on the way: `port_engine/host/src/gpu_bridge.cpp` includes the
system's `xxhash.h` (now in README's requirements). Checked on this machine: both releases through the dist launcher
to a race (level 5) on the RTX 2060, and the intro (movies through the static FFmpeg) the same as the dev build's log.
Not yet run on another distribution. Next: step 3, the AppImage.
Step 3 (2026-11-26), `tools/release/appimage.sh`: lays out `dist/AppDir` (AppRun starts usr/bin/rc-launcher; the
games and lib/ beside it; desktop entry; icon from `tools/release/icon.svg`, original artwork: the game's cover art in
`../Icon.png` is copyrighted and must not ship) and packs it with appimagetool. Checked: the game runs from the AppDir
(USA, level 5), `desktop-file-validate` passes. Packed with appimagetool (continuous, downloaded by the user to
~/tools/appimagetool): 23 MB. The AppImage itself (through FUSE) ran USA and Europe to a race, and a first run from
empty folders (`--disc` with the USA .cue) set up and played. Name: `git describe`, so tag the release (v0.1.0) first.

### Controller enhancements, batch 1 (2026-12-03)
CONTROLLER_FX_DESIGN.md section 8 item 1: the API, the light bar and the five settings rows (README "Controller
effects"). Runtime: `runtime/ps2_padfx.h` (game thread: `setLightEnabled`, `setLight` with dim / pulse modes,
`clearLight`, `flash`, `strobe`; the later batches' calls only as comments), `ps2_host_padfx.cpp` (per-port state
under one mutex and the composition: base, dimmed to a third, white pulse, flash held a third of its time then faded, strobe 70 ms),
`ps2_host_gamepad.cpp` `applyLight()` after `applyRumble()` (window thread: the lowest port a slot drives, from
`runRumble()`'s mapping through `setSlotPorts`; `SDL_SetGamepadLED` only when the pad reports
`SDL_PROP_GAMEPAD_CAP_RGB_LED_BOOLEAN`; on a change at most every 16 ms, else every 2 s; the controller's own colour,
SDL's player colour for the slot, given back once when no port is set, the setting is off, on close and on shutdown).
Game: `decomp/rc_padfx.cpp`, all polled from the car and HUD fields (pickup: `pickupSpinning` back to 0; hit:
`weaponAffect` 0 to a weapon, or `skidOil`; lap: `carAI.iLapsCompleted`; start lights: `hudVarG.iReadySteadyGo`;
finish: laps reaching `iNumberOfLaps`, `iRacePos`; boost: `powerUpCounter`; paused: `mainVarG.pauseMenu`; car select:
the active menu's `moreFlags & 0x20`, its `pSelection` telling player 1's page from player 2's, `p1Car` / `p2Car`).
Call sites, one line each: `main.cpp` race loop after `RCMusicFadeControl` (paused or not), `front.cpp`
`FrontEndProcess` after `enhance::poll()`, `amenu.h` `sfxSelect()` (confirm flash; the port from the active menu's
pad mask `evenMoreFlags & 0x88`, as `lastHitPadG` is set only by style-2 input: player 2's confirm on player 2's car
page otherwise lit player 1's pad). The attract demo (no humans) lights player 1's pad with the first car.
Settings: `rumble`, `speaker` (0-100 in 25s, rows Off/Low/Medium/High/Full: the font may have no "%"),
`menu_haptics`, `light_bar`, `trigger_effects`; `RC_*` overrides; rows on the pause Controls page (after the player
links) and on the front end's Controller configuration page (chained after "Player 2 PC Controls..."). Only
`light_bar` acts yet.
Test aids: `RC_PADFX_LOG=1` (`[padfx] port 1 slot 1 LED 28ff14 (car)`; on change only, same-reason lines at most
every 100 ms with a count of those left out; keep-alives not logged), `PS2X_SDL_VIRTUAL_PAD_TYPE=ps5` (054c:0ce6, its
SetLED logs `[gamepad] virtual pad 0 LED ...`), `RC_UNLOCK_ALL=1` (`decomp/rc_unlock.cpp`, called once at each
`FrontEndProcess` entry: the game's own cheats 1 and 2, activated set and `SetCheatResults`, then
`CarouselSetAvailability`; `ClearAllSecrets` re-applies activated cheats after a card load; a save writes
`gameStateData`, not `rewards`, so nothing of it reaches the card).
Car colours: measured on in-process screenshots (USA, 2x): the carousel with every car unlocked (19 shots) and, for the
alternative paint, 19 two-player races with both players in the same car (player 2's half at the countdown). Each
car's dominant body colour, sampled on a grid and brightened for an LED (a dark colour shows as off); black cars take
their accent. Swatch sheet (game art crops, not in the repo): `..\car-colours.png`.
Checked (USA, virtual DualSense, `RC_PADFX_LOG=1`; Europe built and run too): demo races (level 5) log the car colour,
pickup flashes (cyan, faded), hit flashes (red), heavy-hit strobes (rocket, shockwave) and the controller's own colour
between demo levels, and the virtual pad receives each logged colour (player 1 pinned to it with
`PS2X_PAD1_DEVICE=pad2`, since a real DualSense was connected as gamepad 1); a two-player race: the start lights on both
pads (red, amber, green), player 2 in the alternative paint, the pause dim; a menu walk with two virtual pads: the menu
lime, the confirm flash on the pad that pressed (player 1's and player 2's car choices included), the carousel car's
colour on each player's pad as it turns; `light_bar=0` (ini, Europe) and the Controls row: no LED sent, the default
colours given back; settings: `RC_RUMBLE=30` loads as 25%, `rumble=60;speaker=0;menu_haptics=0;trigger_effects=0` in
the ini load as 50/0/0/0, changes in the rows are written back. `RC_UNLOCK_ALL`: every car after a save and a load in
the same session; the saved card loaded later without the variable has Sarge locked again (nothing reaches the card).
Fixed on the way: the confirm flash took the port from the menu active when the sound played, which after player 1's
car choice is already player 2's page; it now uses the menu active as the frame began (`frame()` runs before the
menus' input). Not seen in a log: the lap and last-lap flashes, the finish colours and the boost pulse (no human lap
was driven to the end); the confirm flash's full white is often caught part way into its fade (the window thread
samples it). Not checked: a real controller by eye (the hand test), Xbox and Steam pads (no LED: nothing is sent).

### Controller enhancements, batch 2 (2026-12-06)
CONTROLLER_FX_DESIGN.md section 8 item 2, changed by **the user's decision: races rumble exactly as the game makes
them, with no extra race rumble** (no surfaces, landings, boost, laps, pickups or hits). Built:
- Runtime: `ps2_padfx.h` `rumble(port, lo, hi, ms, reason, delayMs, raw)`, `stopRumble`, `setRumbleStrength`; the
  window thread's `composeRumble`. `ps2_host_padfx.cpp`: one running pulse a port plus four delayed ones, Motor
  Mash's rules (a request weaker, by raw lo + hi, than the running pulse is dropped; shaping `hi *= 1.6`, `hi` at
  least `.75 * lo` when `lo >= .1`, both `* 1.15`, clamped; `raw` skips it). `ps2_host_gamepad.cpp` `applyRumble()`:
  while a pulse runs, per motor the larger of the game's level (large `* 257`, small on/off) and the pulse times the
  strength, sent for the pulse's time left (1000 ms if the game's motors are on, renewed every 500 ms); the first
  send after it ends is the game's alone, then the old path runs as before. With no pulse the game's rumble goes out
  through the same calls with the same values and timings.
- Menu haptics (`rc_padfx.cpp`): move and value change .12 / .30 70 ms (`amenu.h` `sfxMove`; sliders from
  `AMenuChangeMVAR`, which plays no sound for them, at most one every 90 ms), confirm .35 / .35 70 ms (`sfxSelect`,
  with batch 1's flash), back .22 / .22 60 ms (`sfxBack`), a page that opens with no press in the last 200 ms
  .25 / .25 60 ms (polled: the active menu changing), the carousel's turn 0 / .45 110 ms (`p1Car` / `p2Car` changing
  on the same car page). The pad: the active menu's pad mask, else the pad `AMenuNewProcessInput` last took input
  from (`amenu_process.cpp`, one line: `padfx::menuInput(padUsed)`), else `lastHitPadG`. Nothing for a player whose
  game Vibration item is Off (`playerConfig[n].vibrationOnOff != 0`).
- Settings: `rumble` and the on/off `menu_haptics` became one `menu_haptics` 0-100 in 25s (default 100, row "Menu
  haptics: Off/Low/Medium/High/Full", on both Controls pages); the `rumble` key, `RC_RUMBLE` and the Rumble effects
  row are gone. An older file's `menu_haptics=1` reads as 100, `0` as 0; `rumble=` is ignored and not written back.
  Changing the row ticks the pad that changed it at the new strength.
- Surface grouping for the trigger effects (batch 3): `padfx::surface(port)` and `surfaceName()` (`rc_padfx.h`),
  from the race frame (not paused, after the countdown, before the finish; Road in the demo and the menus). No rumble.
  `RC_PADFX_LOG=1` logs each change of group (or of the front left wheel's material), at most every 250 ms, and a
  survey every 600 frames, for port 1's car (the demo car included):
  `[padfx] port 1 surface slippery (wheels 23 23 00 00, touching f, mode 1) level 4 speed 15107`,
  `[padfx] surface survey level 21, 600 frames, top speed 17188: materials 10 100.0%; groups ...`.

Surface groups (material = `wheel.drivingOnMtl`; touching = `wheel` flags bit 0; boat = mode 2). A car's group is
the majority of its touching wheels, a tie to the first of Deep, ShallowWater, Slippery, Loose, Bumpy, RumbleStrip;
Air when wheels 0 and 3 are both off the ground; a boat is BoatWater, or Air when `sphere[3].liquidDepth < 0`.

| Group | Materials | Evidence |
|---|---|---|
| Road | the rest: 00, 01, 07, 0f, 18, 1d, 37 ... | seen: 00 concrete (L11), 01 carpet (L7), 07 space station deck (L14), 37 cave rock (L2) |
| Bumpy | 02, 10, 11 | seen: 02 castle flagstones (L1), pirate town cobbles (L6); 10 wooden boardwalk (L10, L21); 2 / 16 / 17 share rolling sample 0x22 |
| Loose | 03, 04, 08 | seen: 08 farm dirt track (L4); 04 the graveyard path (L1, 61% of its frames, by context); 03 green dust (grass); 3 rolls on 0x24, 4 on 0x23 |
| Deep | 06, 0b, 0d, 14 | seen: 0d desert sand (L3, L15), 0b western street sand (L10, L22); all four leave wheel mark 8 |
| Slippery | 05, 0e, 23 | data: grip 750, 2000 (white skid), 500 in `MtlInit`; 23 seen 1% on L4 and L16 |
| ShallowWater | 0a, 12, 13, 45 | data: 0a rolls as water, wheel mark 2; 12 seen under the boats (L21, L9); 45 under the boats of L5 |
| RumbleStrip | 1e | `collision.cpp` vibrates the pad on it ("Rumble strip"); seen 1-2% on L4, L11, L13, L22 |

Demo survey (USA, car 0, 22 levels, the main materials' share of wheel frames): L1 04 61% 01 13% 02 16%; L2 07 72%
37 28%; L3 0d 68% 0f 17% 08 14%; L4 08 63% 00 32%; L6 0b 44% 10 37% 02 19%; L7 01 57% 08 24% 02 20%; L10 and L22 0b
87%; L11 00 87% 1d 12%; L13 04 30% 10 25% 0f 22%; L14 07 88%; L15 0d 77%; L16 00 47% 08 46%; L18 02 63% 10 25%; L19
08 51% 01 37%; L23 00 64% 1d 14% 07 12% 18 10%; the boat levels (5, 9, 21 ...) BoatWater. Top speed about 18-20k
(26500 at the physics clamp). Seen materials named from in-process screenshots of the demo (not in the repo); 03, 05,
06, 0a, 0e, 11, 13, 14 and 45 are placed by the game's data only (dust colour, rolling sound, wheel mark, grip).

Checked (USA, two virtual DualSense pads, players pinned to them with `PS2X_PAD1_DEVICE=pad2`,
`PS2X_PAD2_DEVICE=pad3`, a real DualSense on slot 1; `PS2X_RUMBLE_LOG=1`, `RC_PADFX_LOG=1`; Europe built and run too):
- Slot 1 never got a rumble send; port 1 went to slot 2 ("virtual pad 1"), port 2 to slot 3.
- Menu walk: `[padfx] port 1 rumble lo 0.120 hi 0.300 70 ms (menu: move)` then `[gamepad] slot 2 rumble low 9044
  high 36175 70 ms: game small 0 large 0, extra port 1 low 9044 high 36175 (menu: move)`; confirm 26378 / 42205;
  back 16580 / 26529; then `... extra ended` with zeros. Player 2's presses tick slot 3 only. A slider (music volume)
  ticks about every 100 ms while held. Carousel turns 0 / 54263 108 ms on each player's car page, on that player's pad.
- Menu haptics row Full, High, Medium, Low: the move tick's low motor 9044, 6783, 4522, 2261; Off: nothing.
- Player 1's Vibration Off: no port 1 ticks, port 2 still ticks. (Turning it back On gives no tick for that press:
  the sound plays before the value flips.)
- `menu_haptics=0` in the ini loads as 0% with no ticks; the row raised to Low ticks and writes `menu_haptics=25`
  with no `rumble` line; an old `menu_haptics=1` with `rumble=50` loads as 100%.
- A two-player autopilot race on L4 (`RC_BOOT_RACE`, `RC_TEST_AUTOPILOT`, `RC_BOOT_SPLIT`, `RC_BOOT_CARS=4`): 626 game
  motor changes for port 1 sent unchanged (`[gamepad] virtual pad 1 rumble low 36751 high 0 at 11912 ms`), no extra
  pulse in the race; the pause menu's moves ticked.
- Europe: moves and confirm tick slots 2 and 3 as in USA.

Not checked: a tick landing while the game's own motors run (the merged path with both nonzero; no natural case was
caught); the page-open tap (the pause menu opening sent none, the polled change does not fire on every page; results
not reached); the hand feel on a real DualSense; port 2's car got no game motor values in the boot race (the game's
or the autopilot's doing, not looked into); the materials placed by data only.

### Controller enhancements, batch 3 (2026-12-06)
CONTROLLER_FX_DESIGN.md section 8 item 3: the trigger effects (README "Controller effects"). Races still rumble exactly
as the game makes them; this is in the triggers only. No new setting: `trigger_effects` (and its row) now acts.
- Runtime: `ps2_padfx.h` `TriggerEffect {mode, a, b, c}` (`kTriggerOff` 05, `kTriggerResist` 01: start, force,
  `kTriggerVibrate` 06: frequency, strength, start), `setTriggersEnabled`, `setTriggers(port, right, left, reason)`,
  `clearTriggers(port, reason)`; the window thread's `composeTriggers`, `triggerBytes`, `triggerImpulse`
  (`ps2_host_padfx.cpp`, under the light's mutex; off until the game's first frame has read the setting).
  `ps2_host_gamepad.cpp` `applyTriggers()` after `applyLight()`: each gamepad follows the lowest port it drives that has
  an effect. A DualSense (`SDL_GetGamepadType` = PS5): `SDL_SendGamepadEffect` with SDL's `DS5EffectsState_t`, 47
  bytes of 0 but byte 0 = 0x0c (only "the trigger effects are in this report": rumble and light bar untouched), bytes
  10..20 the right trigger's effect, 21..31 the left's; sent when the bytes change (at most every 30 ms while an
  effect runs, "off" at once), once after the gamepad is opened if a player drives it (a reconnected pad gets the
  current effect; one left with an effect by a game that died is cleared), "off" before it is closed and at shutdown
  (`restoreTriggers`, when the last report was not already off). A gamepad no player drives is never sent a report;
  nor is any gamepad with the setting off from the start.
- Game (`rc_padfx.cpp` `triggers()`, from the race frame, reads only): per human player, off with a reason (no
  player, the demo, paused, countdown, finished: the lap count or `carAI.iTimeFinishedRace`, the setting; `front()`
  gives "off: menus"); else by the surface group and `powerUpCounter`. The group must be the same for three frames
  before the triggers follow it, so a one-frame hop does not click the trigger off and on.
- Which trigger: `playerVarG.player[n].keys` (PlayerInit: 2 Accelerate, 3 Reverse, 4 Handbrake; the pad bit of the
  layout's button, + 16 for player 2, 0xff on a stick) gives the DualShock 2 button, `ps2_input_bindings::player(n)
  .pad[]` its gamepad source; a source that is SDL axis 5 / 4 is the right / left trigger. Accelerate's effect goes to
  its trigger; the Brake effect to Reverse's trigger, or the Handbrake's when Reverse is on none. **With the default
  layout (Accelerate = Cross, Reverse = Square) and default bindings (Cross = A, Square = X) no trigger gets an
  effect**: Cross and Square have to be bound to the triggers. Layouts 1 and 3 (right stick drives): none.

Values (the first that applies; bytes mode, a, b):

| Condition | Accelerate trigger | Why |
|---|---|---|
| Air | off `05` | nothing to drive: a jump is the resistance dropping away |
| Boosting | vibration 30 Hz / 90 `06 1e 5a` | Motor Mash's boost; over any ground |
| BoatWater | vibration 12 Hz / 40 `06 0c 28` | a slow light throb, an outboard; unlike any road |
| Deep | resistance 160 `01 00 a0` | Motor Mash's mud is 170; RC's sand is most of whole levels (3, 10, 15, 22), a little less to hold |
| Loose | resistance 80 `01 00 50` | Motor Mash's grass and dirt |
| ShallowWater | resistance 40 `01 00 28` | pushes a little, less than dirt |
| Bumpy | vibration 20 Hz / 60 `06 14 3c` | Motor Mash's cobbles |
| RumbleStrip | vibration 35 Hz / 80 `06 23 50` | sharper and faster than cobbles, to tell the kerb apart |
| Slippery | off `05` | no grip (Motor Mash's ice) |
| Road | resistance 10 `01 00 0a` | Motor Mash's: just enough to tell road from air |

Brake trigger: resistance 30 (`01 00 1e`) on the road, off everywhere else (the boost included).

**Xbox impulse triggers: the output is built, SDL's hints are NOT changed.** `applyTriggers()` drives
`SDL_RumbleGamepadTriggers` for a gamepad that is not a DualSense and reports
`SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN`: every 60 ms while an effect runs, 100 ms each, Motor Mash's levels (a
resistance under 40 nothing, else force / 255 * 0.45; a vibration strength / 255 * 0.7 on every other send), one stop
when the effect ends and before the pad is closed. Why the hints stay (SDL 3.4's source, release-3.4.x):
- Today Xbox pads are read through XInput: `SDL_JOYSTICK_RAWINPUT` and `SDL_JOYSTICK_WGI` both default to off
  (`RAWINPUT_JoystickInit`, `WGI_JoystickInit`: `SDL_GetHintBoolean(..., false)`), and SDL's HIDAPI Xbox drivers are off
  on Windows. XInput has no trigger motors, so the capability is never set and an Xbox pad gets nothing.
- Motor Mash's three hints (WGI on, RawInput and XInput off) change, for every Xbox pad: the GUID (driver signature
  'w', version 0) and name, so the mapping comes from another path; the buttons arrive as WGI's raw indexes with no
  Guide button; "the axes are all zero when the application loses focus" (SDL's comment: WGI gives no input to a
  window that is not focused; XInput does, and the game asks for background events); and with XInput off DirectInput
  no longer skips XInput devices (`SDL_IsXInputDevice` is false unless XInput or RawInput is on) while the Windows
  driver is asked before WGI, so which of the two gets the pad is a matter of order. None of that can be checked with a
  virtual pad (it goes through SDL's virtual driver whatever the hints say), and no Xbox pad was at hand.
- The alternative, `SDL_JOYSTICK_RAWINPUT=1`, keeps XInput for the rumble and pairs the pad with its WGI twin for the
  triggers (`RAWINPUT_JoystickRumbleTriggers`, capability set for Xbox One pads), but also gives another GUID, and
  nothing is sent until a button press has paired it ("Controller isn't correlated yet").
So: not safe to switch unseen. `PS2X_XBOX_TRIGGERS=wgi` (Motor Mash's hints) or `=rawinput` sets them for one run
(`[gamepad] PS2X_XBOX_TRIGGERS=...`). **For the user to try with an Xbox One / Series pad** (USB first: Motor Mash
needed the cable), with `PS2X_GAMEPAD_LOG=1 RC_PADFX_LOG=1`, without and with each value: the pad's name and mapping
line, every button and both sticks and triggers (separate axes), Guide, the game's rumble, unplug and plug, input
while the window is not focused, a DualSense and a Steam Controller connected at the same time (their HIDAPI paths and
the lizard-mode reports), and `[padfx] slot n: ... impulse triggers`, then the triggers in a race. If one of the two
passes all of it, it can become the default.

Test aids: the virtual `ps5` pad's SendEffect logs a 47-byte report's enable bytes and both trigger effects
(`[gamepad] virtual pad 1 effect (47 bytes): enable 0c 00, right trigger 01 00 50 00, left trigger 05 00 00 00`);
`PS2X_SDL_VIRTUAL_PAD_TYPE=xboxone` (045e:0b12, with a RumbleTriggers callback, so SDL reports trigger motors) logs
each change of the trigger motors (`[gamepad] virtual pad 1 trigger rumble left 0 right 10794 at 9690 ms`).
`RC_PADFX_LOG=1`: `[padfx] slot 2: has a light bar (RGB LED); adaptive triggers (DualSense)`, `[padfx] port 1 triggers:
loose; Accelerate on the right trigger, Brake on the left trigger` (the game's side, on a change), `[padfx] port 1
slot 2 triggers right 01 00 50 00 left 05 00 00 00 (loose)` (each report sent), `[padfx] port 1 slot 2 impulse
triggers right 0.16 pulsed left 0.00 (bumpy)`.

Checked (USA, two virtual pads, players pinned with `PS2X_PAD1_DEVICE=pad2`, `PS2X_PAD2_DEVICE=pad3`, a real DualSense
on slot 1 in use by another game: no log has a trigger line for slot 1; `RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1`, Cross on
`+righttrigger` and Square on `+lefttrigger` in a scratch settings.ini; Europe built, not run):
- L4: road `01 00 0a` / brake `01 00 1e`, slippery `05` (the start grid's 23), loose `01 00 50`, air `05` on each
  jump; pause `(off: paused)`, resume the effect again; quit `(off: the gamepad is closed)`.
- L3: deep `01 00 a0`, shallow water `01 00 28`, loose, road, air. L6: bumpy `06 14 3c`, deep, air. L1: loose, road,
  bumpy, air. L21: bumpy on the jetty, then `06 0c 28` (boat on water). Every report the log names reached the virtual
  pad with the same bytes.
- Boost (L11, no autopilot, Cross tapped through the start lights for the start boost): `06 1e 5a` / brake `05`, then
  road again.
- Finish (L3, three laps, 3rd): `(off: finished)` once and nothing after it, while the car drove on.
- Front end: one `(off: menus)` report per driven pad after it is opened, nothing more.
- `RC_TRIGGER_EFFECTS=0`: no report at all. Switched off in the pause menu's row during a race: no report after the
  resume (the triggers were already off from the pause) or at the quit.
- Default bindings: `Accelerate on no trigger, Brake on no trigger`; only the `05 / 05` report after the open.
- Two players (split), player 2 with Cross on `+lefttrigger`: port 2's effects on slot 3's left trigger, port 1's on
  slot 2's right.
- Virtual `xboxone` pad (L6): `right 0.16 pulsed` = 10794 and 0 in turns about every 63 ms on bumpy, a steady 0.28
  on deep, 0 on pause and at the close.

Not checked: a real DualSense by hand (the feel, and that SDL's driver accepts the report over Bluetooth: a failure is
logged as `SDL_SendGamepadEffect failed`); a real Xbox pad at all; the rumble strip's effect in a log (the autopilot
never held three frames on a kerb); the re-send after a real reconnect (the same path as the first report after an
open; a virtual pad's unplug makes its player fall back to Auto, which is the real controller here, so it was not
repeated); the Handbrake fallback for the brake side; Europe in a run.

Found on the way, not changed (from batch 1): on the pause menu's Controller configuration page, Left / Right changed
the row above the highlighted one in these runs (highlight on Controller speaker: Trigger effects changed; on Trigger
effects: Light bar changed), driven by `PS2X_PAD_LIVE` hex lines. To be looked at by hand. (Fixed in batch 3b, below.)
During the hot-plug try the virtual pad's unplug moved player 1 to Auto for 4 s and the real DualSense (slot 1) was
sent the car's light bar colour, then its own colour back; no trigger report (that run had the setting off).

### Controller enhancements, batch 3b (2026-12-06)
Three things the user asked for after batch 3 (README "Controls": race and menu controls, "Analog triggers").

**A. Race controls and menu controls are separate.** Until now a player's bindings were read everywhere, so a button
bound for driving (the right trigger as Cross) also confirmed in the menus.
- Runtime (`runtime/ps2_input_bindings.h`, `ps2_host_input.cpp`): `setDriving(player, bool)` / `driving(player)` replace
  `menuFrame()` (the sense is turned round: the game says when a player drives; it lapses 500 ms after the calls stop,
  so every screen that is not a race is a menu without having to say so). `readPort()`: while a port drives, its
  player's bindings; else `standard(player)`: the old gamepad defaults (A / B / X / Y = Cross / Circle / Square /
  Triangle, bumpers L1 / R1, triggers L2 / R2, Start, Back = Select, stick clicks L3 / R3, d-pad, sticks) and the
  default keys (player 1's block; player 2's block for a keyboard player 2 reads, so two players on one keyboard do
  not both get the arrows). The extra devices of player 1's port in the menus (the keyboard and the gamepads no player reads) use
  the same mapping; `menuBindings()` (player 1's bindings with defaults for the unbound) is gone.
- From driving to a menu the mapping changes under held inputs: a DualShock 2 button that is down on that sample only
  because of the change is held up until it has been released once (gamepad A bound to a driving control and held
  while Start is pressed would otherwise pick the pause menu's Resume). Not the other way: an accelerator held through
  Resume drives at once (and for one sample the confirming button still has its menu meaning, as Cross has on a PS2).
- Game (`rc_padfx.cpp`, the race frame it already had): a port drives when its human car exists, `mainVarG.status` is
  `MAIN_CONTINUE` (1: not the demo 0x10, not `MAIN_RACE_OVER` 0x20), `pauseMenu` is 0 and the car's
  `carAI.iTimeFinishedRace` is 0; the countdown counts as driving (the start boost). `front()` says not driving. The
  Track Editor's race runs the same loop (level 0x61); its building screens run neither and lapse. `RC_PADFX_LOG=1`:
  `[padfx] port 1 controls: the player's race controls` / `the standard menu controls`.
- Button prompts (`amenu_prompts.cpp`, "Match controls"): `binding()` takes the standard mapping, except where the text
  is about driving: the rows of the "Define Player n Controls" pages (UI group tags 0x10000214 / 215) and anything drawn
  while the player drives. The key-hint line is drawn inside `prompts::HintScope` (`AMenuDisplayOptions`), so on those
  pages too it shows the menu's buttons. On the PC Controls pages the rows' control names ("L2 - Look backwards") are no
  longer rewritten into prompts (`enhance::namesControls()`): they name the DualShock 2 control being bound.

**B. Analog triggers.** Two entries were added to the bindings after the DualShock 2's controls: `AnalogAccelerate`,
`AnalogBrake` ("Accelerate (analog)", "Brake (analog)"; settings keys `p<n>_pad_analog_accelerate`, `..._brake`, and
`p<n>_key_...`, none by default). The runtime reads them with the rest (a trigger's travel 0..1; a button or key is 1),
takes off a 6% dead zone and keeps them beside the pad state; the game reads them with
`ps2_input_bindings::throttle(player, &accelerate, &brake)` (zero when not driving, during a rebind, and while a pad
recording replays).
- Game (`ai.cpp` `PlayerGetInput`, marked enhancement, after the layouts' right-stick zeroing): when either is in use,
  `input.y1 = -(accelerate - brake) * 127` and `input.dataY[0] = 1`. `PlayerControl` then does what it does for a right
  stick: `ProcessControlInput`'s analogue path with `curvedata`, the start boost (armed with `|y1| < 0x28`, fired by
  `y1 < -0x27`), the brake lights (`PlayerDetectBraking` reads the physics throttle). `dataY` is set because a stick
  only switches the control to analogue past 60 of 127, which would leave the first half of a trigger dead.
  `PLAYER_INPUT_ACCELERATE_HARD` is set past 70% (the PS2 took it from the button's pressure, 0x5b of 0xff; it picks
  `powerUpFactorSecret` during a boost).
- **Not as first planned:** `PLAYER_INPUT_ACCELERATE` / `_REVERSE` are not set from the triggers. `PlayerControl`
  computes `digital` from them, and a non-zero `digital` drops `ProcessControlInput` to the buttons' ramp (15 a frame
  to full throttle): the trigger would have been an on/off button. Nothing else reads those two responses (the boost
  and the brake lights have the stick path), so nothing is lost. A held Accelerate or Reverse button still wins over
  the triggers, as it does over the stick. With the triggers at rest the new block does nothing: buttons and the
  layouts' right stick are exactly the PS2's.
- Brake and reverse: the physics has one signed throttle (`inputEngineThrottle`, wheel torque `throttle * drive`); a
  negative one slows a car going forwards and then drives it backwards. The Reverse button ramps it to -127; the left
  trigger sets it by its pull. The same path, so the same behaviour.
- The curve is the game's (made for a stick), and it is steep. Measured (virtual pad, `RC_THROTTLE_LOG=1`; trigger
  travel, stick value, throttle): 40% 46 4, 50% 59 10, 60% 73 20, 70% 86 34, 80% 100 55, 90% 113 86, 100% 127 125;
  20% and 30% give 0. Half the trigger is under a tenth of the throttle. Kept as asked (the game's own response); a
  gentler map for triggers would be one line in `PlayerGetInput` (send the stick value whose curve output is linear in
  the pull). To be judged by hand.
- Gamepad defaults (`defaults()`): Accelerate (analog) right trigger, Brake (analog) left trigger; **L2 on the left
  stick's click, R2 on the right stick's**; L3 and R3 on nothing. Why: the controller layouts' key tables
  (`PlayerInit`) use L2 for Look backwards (layouts One and Three) or Reposition (Two) and R2 for Fire weapon (Two,
  Three); no layout, and nothing else in a race, reads L3 or R3 (pad bits 1, 2), so their buttons are free and every
  game function stays reachable with the defaults. All four face buttons and both bumpers are taken in the default
  layout. The keyboard defaults are unchanged. The Buttons page lists the two analog entries first and no longer L3 /
  R3 (twelve rows fit a page; a rebind that takes an input L3 or R3 still holds just clears it there).
- Migration (`rc_settings.cpp` `migrateThrottle`, `controls_version` 2 to 3, per player with gamepad lines in the
  file): L2 / R2 still on the triggers and L3 / R3 still on the stick clicks move to the new defaults (a stick click
  the player gave to something else stays there, and L2 or R2 is then unbound); the analog entries get a trigger only
  if no other control has it. **The user's own case is converted:** Cross on the right trigger with Square on the left
  (both) become the analog throttle, Cross and Square return to A and X, and a control that had been handed A or X by
  the rebind's swap (R2, L2) goes to its new default. Logged: `[settings] player 1 gamepad bindings from before the
  analog throttle: Accelerate (analog) +righttrigger, Brake (analog) +lefttrigger, L2 leftstick, R2 rightstick; Cross
  and Square were on the triggers: ...`. Only one of the two on a trigger (or any other control on one) is left as it
  is. A version 3 file with Cross on a trigger is that: a digital, pressure-sensitive Cross, as before.
- Trigger effects (`rc_padfx.cpp` `triggers()`): the Accelerate effect goes to the trigger Accelerate (analog) is on,
  the brake's to Brake (analog)'s; a side whose analog entry is on no trigger falls back to batch 3's rule (the
  layout's button's trigger).
- A pad recording holds the DualShock 2 state only: the analog throttle is not recorded and is off during a replay
  (the recordings and the oracle are untouched: with no trigger input the native code path is the old one).

**C. The pause Controls page's rows.** Reproduced with `PS2X_PAD_LIVE` in a single race: highlight on Trigger effects,
Left / Right changed Light bar. Cause: the page is built from the pause menu's own items, and outside a two-player race
`MenuInitScan` hides Player 2's vibration item (flags 0x20); it was still linked into the page. The menu code allows
for hidden items only at a menu's start (`GetNthVisibleItem`), so the highlight counted the rows shown and Left / Right
the items: every row after the hidden one acted on the row above. Fix (`rc_enhance_menu.cpp` `fill()`): a hidden moved
item is left out of the page, as a missing one is. The front end's Controller configuration page has no hidden item
and was right (checked: each of its four effect rows changes itself).

Test aids added: a virtual pad's axis by amount (`pad1 +righttrigger:40 500 100`), `RC_THROTTLE_LOG=1`
(`[throttle] player 1 stick y -86 analogue 1 response 00000 -> throttle 34 hard 0 boost 0 forward speed 1247 lights
0`, on each change of a human car's throttle).

Checked (USA, virtual pads, players pinned with `PS2X_PAD1_DEVICE=pad2` `PS2X_PAD2_DEVICE=pad3`, scratch APPDATA):
- Menus with Cross on the right trigger (a version 3 file, the analog entries on none; virtual `xboxone` and `ps5`
  pads): two right-trigger presses give no `menu: confirm` in the front end's Race Menu, on the Track Editor's "Are
  you sure" dialog, in the Track Editor's first building screen (the start grid is not placed) and in the pause menu
  (the race stays paused); A confirms in each. The key hints show A / Y (Cross / Triangle pictures on the `ps5` pad),
  not the binding. Keyboard through `key` lines: Down and Up move (`menu: move`), and after a key the hints show the
  default keys (`}6 -> cap F`, `}7 -> cap Space`).
- Race, default bindings (L11, single race): right trigger at 40 / 50 / 60 / 70 / 80 / 90 / 100% gives throttle 4 / 10
  / 20 / 34 / 55 / 86 / 125 with `response 00000` (no digital Accelerate), `hard 255` from 80% travel; left trigger
  50% at speed: throttle -10, brake lights on, the car slows, then -125 and the forward speed goes negative; A (Cross):
  `response 00004`, the ramp 15, 25 ... 127; X (Square): `response 00008`, -15 ... -127.
- Start boost from the right trigger (tapped 50 ms on, 50 off through the lights): `throttle 125 hard 255 boost 60`,
  and the triggers' boost effect `06 1e 5a` on the right trigger.
- Defaults with no settings file: `Accelerate on the right trigger, Brake on the left trigger`, the throttle as above.
- Migration: the user's real file's contents (version 2, all defaults) load as `Accelerate (analog) +righttrigger,
  Brake (analog) +lefttrigger, L2 leftstick, R2 rightstick` and are written back as version 3 with `p1_pad_l3=none`;
  a version 2 file with Cross on `+righttrigger`, R2 on `a`, Square on `+lefttrigger`, L2 on `x` (what the rebind's swap
  leaves) loads as the analog throttle with Cross and Square on their buttons (the log line above) and drives
  proportionally. A version 3 file with Cross / Square on the triggers and no analog entries: `response 00004` /
  `00008` ramps from the triggers, as before, with the trigger effects on those triggers (batch 3's rule).
- Trigger effects (virtual `ps5` pad): `right 01 00 0a 00 left 01 00 1e 00 (road)` with the analog entries on the
  triggers, received by the virtual pad with the same bytes; air, boost, paused and finished as in batch 3.
- PC Controls: the Buttons page lists Accelerate (analog), Brake (analog), Cross ... Select; rebinding Accelerate
  (analog) to the right trigger took it from Cross (`Cross: was on Pad RT, now None`); Reset to defaults wrote the new
  defaults (`p1_pad_l2=leftstick`, `p1_pad_r2=rightstick`, `p1_pad_l3=none`, the analog entries on the triggers).
- Prompts, Match controls, Cross on the right trigger: on "Define Player 1 Controls" the rows show the bindings
  (Accelerate `cap R2`, Reverse `cap L2`, Look backwards `cap L3` on the `ps5` pad) and the hint line the standard
  buttons (Triangle Back, Cross Select); every other menu's hints the standard buttons.
- Driving and not: `port 1 controls: the player's race controls` from the countdown, `the standard menu controls` on
  pause, back on resume; a two-player autopilot race to the end: port 2 standard at its finish while port 1 still
  drove, port 1 at its own.
- The pause Controls page (single race): highlight on Controller speaker, Trigger effects, Light bar and Menu haptics
  in turn, Left changed that row each time (`speaker 75%`, `trigger effects 0`, `light bar 0`, `menu haptics 75%`). The
  front end's page: Controller speaker and Trigger effects each changed themselves.
- The race logs looked at have no line for slot 1 (the real DualSense). Europe builds; not run.

Not checked: by hand on a real controller (the feel of the curve above all); a keyboard-only player's race bindings
against the menus (the same code path as the gamepad's); two players on one keyboard; the results screen and podium
by pressing (the log shows the port back on the standard mapping at the finish); a Track Editor race; the held-button
rule at the pause (no test held a remapped button through Start); layouts Two and Four with the triggers; Europe in a
run. Known limits: the controller layout pages still show only the layout's button for Accelerate and Reverse (A, X),
not the triggers; a pad recording does not hold the analog throttle. During the Reset to defaults check player 1's
device went back to Auto (Reset resets the device too) for about a second before the game was quit: the real
DualSense was then among player 1's gamepads (whether it was sent a colour in that second was not looked at).

### Trigger feel by speed, springs and knocks (2026-12-06)

The user's design after trying batch 3b: much lighter triggers; boats as cars (the boat's 12 Hz throb on the trigger
was disliked); resistance light at low speed and heavier towards top speed; the suspension's springiness in the
trigger; a knock on wall hits and weapon hits. `rc_padfx.cpp` `triggersFor` / `springAndCrash` / `kick`:

- Second pass, same day (user: the throttle's stiffening was not noticeable; both triggers alike; nothing at a
  standstill): both triggers get resistance = (110 x speed / top speed + 35 x springs x min(1, 3 x speed share)) x
  ground (deep 1.25, loose 1.12, shallow water 1.08, slippery 0.35); free below the first step of 4; off in the air;
  at most 20 changes a second (a change of 24 or more at once). Boost: a light 30 Hz buzz at 35 on both. Checked
  (level 1): free at the start, 4, 8, 20 ... as the car speeds up, mostly 108-132 at full pace on the dirt, both
  triggers the same, crash and weapon knocks; about 8 reports a second.
- Top speed: per car type, the highest non-boosting speed seen this session, at least 16,000 (the starter car tops
  out near 17,600 on level 1; 25,000 boosting).
- Springs: the touching wheels' mean `vertPos` (rests near 3,360 on level 1) away from a slow follower (8% a frame),
  full at 2,500 (median swing 220, one frame in ten 1,400, one in a hundred 2,600).
- Knocks (25 Hz vibration on both triggers): weapon 140 for 0.2 s, heavy weapon (1, 4, 9, 15) 200 for 0.35 s, crash
  100-200 for 0.15 s when the speed drops by more than 1,800 in one frame (full at 5,000), not to a standstill (the
  car put back on the track). The velocity vector (huge units) and the collision spheres' counts (the wheels touch the
  ground every frame) could not tell a wall from the road.
- `RC_TRIGGER_LOG=1` logs speed, spring travel and the speed drop each frame.
- Checked (USA, virtual DualSense, autopilot, `RC_BOOT_RACE=1`): level 1, about 12 trigger reports a second, five
  crash knocks, a weapon and a heavy weapon knock in a minute; level 5 (boats) resistance 20-48 on the water, no
  vibration, 100 reports a minute. Europe builds. Not felt on a real DualSense yet.

### Controller enhancements, batch 4 (2026-12-06)
CONTROLLER_FX_DESIGN.md section 8 item 4: the game's own sound effects on the 2026 Steam Controller's haptic pads
(README "Controller effects"). Built:
- Runtime, `runtime/ps2_steamhap.h` / `ps2_host_steamhap.cpp` (linked with `setupapi` and `hid`, ps2xRuntime's
  CMakeLists): Motor Mash's `steamhap.h` with a device per gamepad slot. `ps2_host_gamepad::update()` tells it each
  slot's controller (28de:1302-1305, SDL's device path) and the ports it plays (`g_slotPorts`, the rumble's mapping);
  a thread per controller, started at its first sound, opens the HID interface (`CreateFile`, shared, overlapped:
  SDL's path if it is the vendor interface with output reports, else the vendor interface (usage page 0xFF00 up, output
  reports) of the same product and, on a puck, the same USB interface `&mi_0x`), switches the pads to audio (0x86 off
  for sides 2 and 5, 10 ms, on, 200 ms; format 0 for 1302, 8 for the rest), mixes four voices (free voice, else the
  one nearest its end; clipped; the volume applied here, so it is live) and writes 0x88 reports paced by the clock (a
  high-resolution waitable timer; more than 100 ms behind: counted afresh, no burst). A write waits at most 250 ms.
  Mode off after 4 s without a sounding voice, when the volume becomes 0 (device closed too), when the controller
  leaves the slot, and in `ps2_host_gamepad::shutdown()` before the gamepads are closed. A voice steps through its clip
  at the play's rate; faster than 8 kHz, the samples a step covers are averaged (no folding of the high notes). A
  looping voice lives while `keep()` is called (300 ms), stops with a fade, and at volume 0 waits without keeping the
  pads in audio mode.
- Samples, `decomp/rc_speaker.cpp`: `BBTransferSRAM` (both of its transfers) and `SfxTransEffect` (single VAGs) hand
  the bytes on their way to the sound chip to `speaker::spuUpload`, which keeps them in a 2 MB host image by SPU
  address. An effect (`sfxVarG.effectList[n]`: `dwAddr`, `dwSize`, `dwLoop`, `dwLoopAddr`, `dwMulti`) is decoded on
  its first play (PS-ADPCM as ps2xIOP's `IopSpu2::decodeBlock`: 16-byte blocks, to the block flagged as the end) and
  kept until the next upload. Rate: `(wPitch * dwMulti >> 8) * 48000 / 4096` (the chip's; the game's multiplier
  assumes 44,100, so a 22,050 Hz effect plays at 24,000, as on the console).
- Plays: `SfxPlay` calls `speaker::played(id, sample)` once it has a voice; `RevSfxPlay3D` / `RevSfxPlay3DCombine`
  say where the sound is and whose camera hears it (`speaker::placed`), as do `CarHitPickup` (0x1a) and the last
  lap's sound (0x37, ai.cpp), which the game plays without a position. Routing: menu sounds 0x43-0x46 with no
  position to `padfx::menuPort()`; a sound at a human player's car (the position inside that car's object or render
  object) to that player, in split screen only the play for that player's own camera (the game plays each car's
  engine once for each camera); a one-shot with no position during a race (the start count 0x3d, 0x3c, 0x3b, 0x3e,
  the mega weapon 0x1e) to every human player; everything else (other cars, ambient sounds, weapons in flight, the
  front end's carousel engines, the attract demo) to none. Gain 1.6 x the play's volume / 255 (Motor Mash's); loops
  0.5; the engine (the car's `pDef + 0x34` sample) 0.22.
- Loops (`dwLoop`): followed each frame from `padfx::frame` while the game's play lives (`wControlFlags & 1`, a
  voice), at the play's pitch and volume now; ended with an 80 ms fade (SfxStop's five frames) when the play ends or
  its id is used again; silent while paused. **The engine is on**, decided on the mixed stream: with the engine at
  0.22 the stream's level is 700-1,000 rms (peaks about 4,000 of 32,767) between events against full-scale one-shots,
  and it follows the pitch; `RC_SPEAKER_ENGINE=0` leaves it out for a comparison by hand. With it on, the pads stay in
  audio mode for the whole race.
- Settings: `speaker` (and `RC_SPEAKER`, which was there) read every frame; 0 never opens a device and closes an open
  one. Changing the Controller speaker row plays the confirm sound (0x45) at the new volume on the pad that changed it.
- SDL 3.4.22's driver (`SDL_hidapi_steam_triton.c`, read at tag release-3.4.22): every 3 s a feature report (id 1,
  `ID_SET_SETTINGS_VALUES`: lizard mode off, the IMU mode when sensors are on); the rumble as output report 0x80,
  sent on each call and again every 40 ms while a motor is on (in the driver's update, on the thread that pumps SDL);
  nothing else. It never writes 0x86 or 0x88, so nothing of SDL's switches the audio mode. What the controller does
  with a 0x80 rumble report while its pads are in audio mode is not known (Motor Mash sends both); the design's idea
  of sending rumble as 0x81 pulses meanwhile is not built. On the puck SDL takes USB interfaces 2 to 5, one per
  controller; each has a vendor collection (`col03`, usage ff00:0001, input 54, output 64, feature 64 bytes), seen
  with the user's puck (28de:1304) by listing the HID interfaces, nothing written.
- Test aids: `PS2X_STEAMHAP_DRYRUN=<prefix>` (no device opened; any 2026 Steam Controller slot, the virtual pads of
  type `steam` included, writes `<prefix>-slot<n>.rep`, records of an 8-byte time in microseconds and the 64-byte
  report, and `<prefix>-slot<n>.wav`, the mixed 8 kHz stream), `PS2X_STEAMHAP_LOG=1`, `PS2X_STEAMHAP_FORMAT=ulaw|pcm16`,
  `PS2X_STEAMHAP_TEST_PORTS=<bits>` (every Steam Controller also plays these ports, whichever gamepad drives them),
  `RC_SPEAKER_LOG=1` (every play and where it went), `RC_SPEAKER_DUMP=<folder>` (every effect as `sfx_<n>.wav`).

Checked (USA, virtual Steam pads, the dry run, autopilot; Europe built, not run):
- Decoder: 117 effects of level 1's banks written as WAV (22,050 Hz effects at 24,000 Hz, four at 48,000) and
  measured (length, peak, rms, spectrum, envelope in eight parts), not listened to. All peak at 13,500-32,700 without
  flat tops, 59 one-shots end on flag 1 and 58 loops on flag 3, matching `dwLoop`. Menu move 0x44 0.14 s, a steady
  375 Hz tone; select 0x45 0.39 s, 550 Hz, and back 0x43 its mirror image in time; the count 0x3d / 0x3c / 0x3b
  0.28 / 0.34 / 0.40 s and go 0x3e 0.53 s; pickup 0x1a 0.53 s; a weapon's firing (0x19, the oil squirt) 0.31 s; the
  crashes: a car hit 0x54 / 0x55 0.21 / 0.17 s and a wall hit 0x4a 0.17 s, each a knock that dies away, the splash
  0x42 0.71 s of decaying noise, the explosion 0x38 0.94 s, low (150 Hz), decaying; the engine 0x0a a 1.53 s loop
  around 530 Hz; the skid 0x27 a steady 1 kHz loop.
- The stream against the samples: in a race's mixed WAV the count 0x3d is found 3.70 s in (its play was logged 3.705 s
  after the mode went on) with correlation 1.000 and level ratio 1.00 against the decoded effect stepped down to
  8 kHz at gain 1.23; 0x3e 0.994. The reports decode to the WAV exactly in 16-bit and within mu-law's step (644 at
  most) in mu-law, both pads the same.
- A single-player race (level 1, 4 cars, 100 s): `[speaker] play 10: effect 3d vol 196 pitch 100 flags 0 pos 0,
  24000 Hz -> ports 1 (race, no position: every player)`, the engine, rolling (0x23, 0x22), skid (0x27), the car's
  second sound (0x2a, its `kEngines` `handle2`), the collision knocks (`scrape`: walls and ground by material 0x49,
  0x4a, 0x4d, another car 0x54 / 0x55), an explosion at the car (0x38), pickups and the last lap to player 1's pad;
  other cars, ambient sounds and the level's atmosphere loops `not played`. `[steamhap] slot 2: audio mode on (a sound) at 235
  ms`, 25,346 audio reports in 98.2 s, intervals median 3.875 ms (1st to 99th percentile 3.862-3.888, longest 6.0),
  `audio mode off (the game's end) ... (258.1 a second)`, `closed (the game's end)`. 0.02% of the samples clipped.
- Two players, split screen (level 4): each player's sounds to their own pad (`2c flags 5 => ports 2 player 2's car`),
  the count to both (`ports 3`), the other camera's copy of an engine `not played`; with `PS2X_STEAMHAP_FORMAT=pcm16`
  533.3 reports a second, median 1.875 ms.
- Front end, two pads: player 1's move, select and back on slot 2, player 2's move on slot 3 (`-> ports 2 (menu: the
  pad that pressed)`); `audio mode off (4 s of silence)` 4.0 s after each pad's last sample, on again at the next
  sound (the first sound after a switch starts about 210 ms late, the mode change's wait), off and closed at `quit`.
- Volume: the move blip peaks at 17,864 / 8,932 / 4,466 at 100 / 50 / 25; `RC_SPEAKER=0`: no thread, no device, no
  file. The pause menu's row: each step plays `Controller speaker: the new volume`, Off gives `audio mode off (speaker
  off)` and `closed`, Low opens again; `speaker=50` written.
Not checked: **any real controller** (the user's, on its puck, was awake for the first runs only, and those were dry
runs; it had gone to sleep before a test tone could be sent): whether SDL's path opens directly or the interface
search is used, the sound itself, its level, rumble during audio mode, wired (16-bit) and Bluetooth. Europe in play.
The offline oracle (no Windows build of it here): the hooks only add calls that read. With `RC_SHADOW` a compared
`SfxPlay` would report its play twice.
One slip in testing: the first dry-run race pinned player 1 to `pad2`, which with the real DualSense and the real
Steam Controller both connected was the real Steam Controller, so that race's ordinary rumble (the game's own, through
SDL) went to it for about two minutes; no audio report did (dry run). The later runs find the virtual pads' slots
first.

### Cheats page (2026-12-06)

First a single "Unlock everything" row (the `RC_UNLOCK_ALL` test aid as a setting); then, at the user's request, a
Cheats page with the game's own cheats as separate switches, so a player can unlock some, all, or none.

The game's cheats (front_rewards.cpp; key sequences entered on the title screen, sCheatKeyData cheatData1G..5G):
1 every car; 2 every track in every direction and mirror mode; 3 one more cup won (adds to the saved cups won);
4 the next language; 5 every time trial's target set to 9:59.9 and the best times rewritten. FrontEndProcess listens
only for 1 to 3; 4 and 5 are in the data but never checked.

Game Options > Cheats... (front end only; `rc_enhance_menu.cpp` PageCheats, a link after Debug Menus): Every vehicle
(cheat 1), Every track (bit 1 of every level), Reversed tracks (bit 2), Mirror mode (bits 4 and 8 and
rewards.mirrorMode), Every championship (all eight cups shown, cheat 3's effect without changing the cups won).
settings.ini `cheat_cars`, `cheat_tracks`, `cheat_reversed`, `cheat_mirror`, `cheat_cups` (an older `unlock_all=1`
turns on the first four; `RC_UNLOCK_ALL=1` too, for a run). Not offered: 4 (not a cheat) and 5 (rewrites saved times).
How (`rc_unlock.cpp`): ClearAllSecrets, where every rebuild of the rewards starts, ends with `unlock::applyRewards`;
SetCupAvailability ends with `unlock::applyCups`; a change in the page runs SetCupAvailability(0), the game's own
rebuild from the cups won, so a switch turned off locks again at once. Nothing here changes gameStateData, the part
the memory card saves. The title-screen cheats still work on top.

Checked (USA, fresh card, virtual pad walk): the page with five rows Off; Every vehicle and Every championship on
(`[cheats] every vehicle 1 ... every championship 1`, `cheat_cars=1`, `cheat_cups=1` saved); Championship select
then lists all eight cups (Bronze to Platinum Reverse) on a fresh card; Mirror mode on and Every championship off
logged. Not seen: the cup list after switching off, the mirror and reversed tracks in track select, Europe in play.

### Low-latency audio (2026-12-07)

The Steam Controller speaker plays sounds straight from SfxPlay, so they came out ahead of the game's own audio. The
game's sound waits in the emulation path: the IOP SPU2 emulation hands 512-frame chunks (10.7 ms) to
`PS2AudioBackend::submitPcm`, which queues them in a ring played by a raylib stream (512-frame buffer, 48 kHz stereo).
Normal primes 4096 samples (42.7 ms) and lets the queue grow to 16384 before dropping back; Windows' mixer adds its
own 10 to 30 ms on top.

Setting: Audio latency Normal / Low, a row at the end of the front end's Audio options and of the pause menu's Audio
Setup; settings.ini `audio_latency=low|normal`, `RC_AUDIO_LATENCY=low|normal` for a run. Low primes 2048 samples
(21.3 ms) and, past 4096 queued, drops back to 2048 (faded in). Test overrides: `PS2X_AUDIO_LOW_PRIME`,
`PS2X_AUDIO_LOW_MAX` (samples, 256 to 12288). `PS2AudioBackend::setLowLatency` switches it live.

Measured (USA, `PS2X_AUDIO_STATS=1`, 98 s, 8-car autopilot race on level 1, after boot): 2048 clean (0 underruns);
1536 gave 4 underruns, 1024 gave 11; the boot itself shows 2 to 7 underruns at every size, Normal included. Side
effect: less slack for a slow frame, so a long hitch may click where Normal would not. The emulated path stays for
0.3; replacing it (OpenAL) is planned for 0.4 or 0.5.

Checked: the front-end row (Normal, then Low with right; `audio_latency=low` saved); the pause menu's Audio options row
(Low, from `RC_AUDIO_LATENCY=low`). Not seen: Europe in play, a listening test.

### Native Vulkan renderer on Windows: first run (2026-12-07)

The check before 0.4 work. `RC_RENDERER=vk RC_VK_PICTURE=native RC_VK_READER=fast` (the reader on its own thread) on
Windows 11, RTX 2070 SUPER, driver 610.88 (Vulkan 1.4), USA, the ordinary `build-decomp` game: no code change needed.
SDL3 window, RHI swapchain (FIFO), `Gs2dVk` blend by local read (exact), the virtual pads and `PS2X_PAD_LIVE` work;
`[vk-host] closed: ... 0 validation error(s)` (the Khronos layer itself is not installed here, so that count proves
little). Front end and races draw; a race screenshot pair (`RC_VK_SHOT_DIR`, `RC_VK_SHOT_AT=1500,3000`, level 18)
shows the same frame natively (640x240) as the emulated GS (scale 2).

Level 18 (the heaviest), 8 cars on autopilot, 90 s, game frames a second per 5 s (`RC_DEBUG_DUMP`, tools/fps.py), GPU
busy (nvidia-smi), CPU seconds of the process:

| run | race fps | game fps | GPU busy | CPU s |
|---|---|---|---|---|
| emulated GS (default) | 120 | 120 throughout (after the load) | 58% | 185 |
| native | 120 | 65-119 | 53% | 286 |
| native, emulated GS draws discarded (`PS2X_GS_DISCARD_DRAWS=1`) | 120 | 68-119 | 21% | 220 |
| emulated GS (default) | 60 | 60 throughout | 35% | 100 |
| native | 60 | 60 throughout, 0 reader waits | 38% | 206 |

What holds the native renderer: the reader thread, 11-13 ms a cycle on level 18 (VU1 arithmetic on the CPU), over the
8.3 ms a 120 fps race has (500-600 waits per 600 cycles), under the 16.7 ms of 60. The native list on the GPU is
1.3-1.9 ms a frame. Linux (RTX 2060) held 40-49 at 60 because the emulated GS's hardware renderer filled the GPU;
here at 60 it does not. The native presenter's host loop runs at 60 a second, and the native picture has none of the
PC display features yet (resolution scale, smooth motion between ticks, HUD/menu scale); widescreen, done in game
code, already shows. Not tried: Europe, the other heavy levels, the CPU backend (`PS2X_GS_HW=0`, which grew to ~12 GB
on Linux), the validation layer.

Meaning for 0.4/0.5: the native renderer works on Windows as it is. Before it can be the default it needs the reader
under 8 ms on the heavy levels (or 120 fps races drawn from the 60 Hz ticks with smooth motion, as the emulated path
does), the emulated GS off for real, and P3's PC features.

### Native sound batch 1: reference traces (2026-12-07)

The first batch of `AUDIO_DESIGN.md`: a record of what the emulated sound path does, for the mixer's bit-exact replay
(batch 2), the host sdrdrv's register tables and shadow check (batch 3) and the music host (batch 4).

`RC_AUDIO_TRACE=<file>` writes a binary trace (format in `ps2xIOP/include/ps2x/iop/audio_trace.h`: a 64-byte header,
then records of type, length, payload). It holds every sound RPC the EE makes (sdrdrv 0x80000701 and MUSICIRX
0x12345): a call record with game frame, EE cycle, SID, function, mode and the send buffer, and a reply record with
the receive buffer and the call's host time; every SPU2 register write; the data port's halfwords (runs gathered into
one record); every SPU2 DMA with its bytes; DMA starts, SPU2 resets and IRQs; a frame record per game frame (from
`countGameFrame`) with the host time since the last, the time spent in the IOP (`runEeCycles` and `handleRpc`) and in
IopSpu2's render loop; a text record at each scene change (the `RC_SCENE_LOG` id). Times are in SPU2 output samples
(48 kHz) from the trace's start, continuing across SPU2 resets: a record at sample n comes after n samples were
rendered, so a replay renders to n and applies it (IRQs are stamped at the end of the render batch they fell in).
`RC_AUDIO_TRACE_PCM=1` also writes `<file>.pcm`, IopSpu2's output as rendered (S16LE stereo), whose frame n is trace
sample n. `PS2X_AUDIO_DUMP` holds the same samples from the audio device's opening on: in the level 1 trace its frame
0 is trace sample 40 and the next 4,776,671 frames are identical (`tools/audio_trace.py align`). A dump of a run
ended with `quit` keeps a zero WAV header (the device is not closed); the PCM is still right after byte 44. Every
600 frames the log gets a line `[audiotrace] frame N: ... ms a frame, IOP ... ms (SPU2 render ...)`. About 180 KB
of trace and 192 KB of PCM a second.

`tools/audio_trace.py`: `summary` (RPC counts per command and per second, sdrdrv entries, ProcBatch sizes, MUSICIRX
data words, voices keyed, key-ons/offs per second, pitch and ADSR values, every core register written with its
values, reverb/noise/pitch-modulation registers, DMA and data-port volumes by 2 KB half, IRQs, IOP and SPU2 time),
`dump` (records as text, `--from/--to` seconds, `--types`), `tables` (the writes inside sceSdInit, SetCoreAttr,
SetEffectAttr, ClearEffectWorkArea), `check` (replays the transfers into a 2 MB SPU2 RAM image against the transfer
address, checks sizes and time order, the PCM's length), `align` (a `PS2X_AUDIO_DUMP` against the PCM).

The tables are in `tools/audio_ref/libsd_tables.txt` (673 lines): identical in the boot, level 1, 4, 18 and split-screen
traces. sceSdInit's writes include a 16-halfword block put at SPU2 0x5000 by the data port; ClearEffectWorkArea
zeroes 0x26C0 bytes per core by DMA at 0x1DD940 and 0x1FD940; sceSdInit writes core 1's PMON/NON twice and never core
0's.

Traces (USA unless said; 8-car autopilot races; in the `audio-traces` folder, outside
the repository, each with `.pcm` and a `.summary.txt`):

| trace | scenario | trace s | trace MB | PCM MB |
|---|---|---|---|---|
| usa-boot.rcat | boot with the intro (`RC_SKIP_INTRO` unset) to the front end and its attract demo | 111.8 | 16.3 | 21.5 |
| usa-frontend.rcat | front end, main menu, Game Options, Audio options (music and effect volume changed), back | 74.6 | 12.6 | 14.3 |
| usa-l1.rcat (+ usa-l1.dump.wav) | level 1 race | 99.7 | 18.2 | 19.1 |
| usa-l4.rcat | level 4 race | 86.5 | 15.4 | 16.6 |
| usa-l18.rcat | level 18 race | 99.7 | 18.2 | 19.1 |
| usa-pause.rcat | level 1 race (player not on autopilot), pause at about 45 s for 10 s, resume | 79.6 | 13.1 | 15.3 |
| usa-split.rcat | level 1 split screen (`RC_BOOT_SPLIT=1`), both players on autopilot | 99.6 | 17.8 | 19.1 |
| eu-l1.rcat | Europe, level 1 race | 99.5 | 17.5 | 19.1 |

What they show (summary numbers; the table by level is in `AUDIO_DESIGN.md` section 1, marked "Batch 1"):
- sdrdrv: 190-216 RPCs a second in races, of them GetSwitch ENDX 2 per game logic frame (120/s USA, 100/s Europe),
  ProcBatch about 56 a second with 8-12 writes each, SetParam 18-37, SetSwitch (KON/KOFF) 4-7, SetAddr 3-5.
  Each sdrdrv call costs 0.003-0.015 ms of host time.
- Voices: core 0 voices 0-18 at most in single races; split screen 0-22 and core 1's 0-2. Key-ons 3.0-3.3 a second
  (4.6 split). Effect pitches 0x418-0x3FFF, 400-760 distinct values; ADSR1 = ADSR2 = 0 for all 48 voices from
  sceSdInit and never written again; PMON and NON 0.
- Reverb: room preset written at start-up; EVOL written 4-8 times a second on levels 1, 4 and 18 (up to 0x7800 on
  4), never in split screen. Emulated without reverb, as before.
- Music: voice 23 of both cores at PITCH 0xE63; both 4 KB rings (0x1E1000-0x1E2FFF) filled through core 0's data
  port, 49,200 bytes a second, in 32-halfword runs with an ATTR write between (about 800 ATTR writes a second); 24 IRQs
  a second in races, 96 in the front end. Commands seen: init, select file, stream mode, play channel, volume (fades
  as 0xb0 every game logic frame: the pause fades out over 16 frames, pause 0, then resume 1 and 16 frames back to
  0x3100), stop. The front end changed track for its attract demo and back (stop, select file, play). Not seen: 0x90,
  0x7ff0, 0x8060 (channel switch), 0xc0/0xd0; the walk reached no menu that switches channel.
- Transfers: the generic and the level bank by DMA on core 1 (2.4-2.9 MB per race), the intro's two VAGs (211,520
  bytes each) in the boot; sizes add up in every trace (`check`: 0 problems, every DMA and data-port run starts at the
  transfer address the trace last set, the PCM covers the last record).
- Time on the EE thread (frames counted at about 120 a second, the game's 120 Hz render rate): the IOP takes 0.26-0.32
  ms a frame, 30-35 ms a second (3.1-3.5% of the thread); of that the SPU2 render 21-27 ms a second, the interpreter
  7-11 ms; the sound RPCs 0.01-0.02 ms a frame. 99th percentile of the IOP a frame 0.5-0.9 ms; the longest frames
  (25-40 ms, 224 ms in the boot) are loads.

Checked: tracing off costs nothing measurable and the sound is unchanged: the hooks only read a null pointer when off
(git diff), and 110 s level 1 races with `PS2X_AUDIO_STATS=1` give the same figures before and after the change
(48,000-48,003 produced/s, 47,991-47,994 requested/s, 0 missing, 0 underruns, 0 dropped) and the same process CPU
time (157.9 s before; 158.1 and 155.6 s after, of 110.8 s). Europe builds and traces the same way. Tracing on (with
the PCM) cost about 4% more process CPU time on level 1 (148.1 s over 100.9 s), with the same audio figures and no underruns.

Not seen: Dolby sound mode (GetAddr NAX, LSAX, the rear voices), a second level load in one run (whether the room
preset is written again), a music channel switch, the last-lap and alternate-track switches. While the user typed in
another window during the captures, the game window stopped answering Windows several times; Windows closed it twice
("Application Hang", the boot and level 4 runs, which end early but are complete up to there) and pad presses sent in
those moments were lost (the first pause and walk attempts were redone). Not looked into.

### Movies and splash screens at 4:3; loading screens at least 2 seconds; menu music after the loading screen (2026-12-07)

User requests for 0.4. **4:3 pictures:** the startup screens (legal, Acclaim, Dolby, logo: BackdropDoInitialScreens)
and every movie (mpegOnInterruptPLAY to mpegOnInterruptTERM: the Acclaim intro and the loading movies) are fixed 4:3
pictures, which the window stretched to the aspect setting. `rc::widescreen::fourThree` turns on
`ps2_host_display::setKeepFourThree`, which makes `aspect()` 4:3 and overrides fit-to-window while either is on:
black bars at 16:9, 16:10, 21:9; the Vulkan host takes the same `aspect()`. Checked (USA, 16:9 window 1280x720,
PrintWindow captures): Acclaim screens and the loading movie pillarboxed, the front end wide again after it.
**Loading screens** (Display > Loading screens: Original / 2 seconds, default 2 seconds; settings.ini
`loading_screens=2s|original`; `RC_LOADING_SCREENS`): mpegOnInterruptTERM on the loading movie's buffer (1) waits
for vertical blanks, the movie playing on, until it has shown 2 seconds; never in the offline oracle; logged as
`[loading] the loading movie had played N ms: held to M ms`. Measured: the loading movies had played 73-155 ms (a few
frames) before the load ended; now 2,003-2,012 ms. The 2 seconds are meant to be filled later by real native load
work (pipelines, texture decode, sound preparation), keeping the 2-second minimum. **Menu music:** MainFrontInit
started the results or first-entry tune before stopping the loading movie, so the menu music began under the loading
screen (user report, after the attract demo); now the movie is stopped first and the tune starts after (the same
calls, reordered). Not seen: the music change by ear, Europe in play (it builds), the pause menu's Display page.

### Native sound batch 2: Dolby trace and Spu2Mixer (2026-12-07)

The second batch of `AUDIO_DESIGN.md`: Dolby Surround reference traces (batch 1 had none), then `Spu2Mixer`, the
emulated SPU2's model as a host library, checked sample for sample against every trace.

**Setting Dolby.** The sound mode is `sfxVarG.mode` (0 mono, 1 stereo, 2 Dolby Surround). `MainInit` calls
`SfxInit(1)`; the front end's Audio options row writes it when the menu is left with Select (Cross): Back (Triangle)
leaves the mode as it was, whatever the row shows (a first walk found this: no Dolby writes at all). The save keeps it
(`pGameSaveData + 0x4c`, LoadSaveCopySavedDataToGameData / LoadSaveMergeSavedDataWithGameData); `RC_FRESH_CARD`
starts at stereo. `RevSfxDolby` and `RevSfxSetMode` are never called. So for races a test aid, `RC_SOUND_MODE=0|1|2`
(`decomp/src/main.cpp`, after SfxInit; "Run-time switches"), presets it at start-up; the front end was walked with the
virtual pad (Game Options, Audio Setup, right on Sound Mode, Select).

| trace | scenario | trace s | trace MB | PCM MB |
|---|---|---|---|---|
| usa-dolby-l1.rcat | level 1 race, `RC_BOOT_LEVEL=1 RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1 RC_SOUND_MODE=2` (8 cars) | 110.0 | 20.1 | 21.1 |
| usa-dolby-frontend.rcat | front end: Sound Mode set to Dolby Surround at about 30 s, then the main menu idle: the attract demo on level 10 (100-132 s) and on level 2 (162-194 s), both in Dolby | 222.5 | 37.1 | 43.0 |

**What Dolby mode changes** (the race against the stereo level 1 race of batch 1; `tools/audio_trace.py summary`,
the `.summary.txt` beside each trace):
- Rear voices: 26 voices got a negative right volume, 13,268 of 30,774 VOLR writes (the front end: 11,415). SfxDoSfx
  writes a negative right volume as `0x7FFF + value` (bit 15 clear, bit 14 set: a negative 15-bit fixed volume, values
  0x78xx-0x7Exx here), which IopSpu2 reads as `int16(v << 1)`, so the rear voice plays at +a left and -(a+1) right:
  out of phase, mono. VOLL is never negative. Nothing else marks a rear voice in the register stream; the left/right
  split of the rear sound (the game's `pbRearLookup`) is folded away before the registers.
- More voices and writes: key-ons 4.95 a second (stereo 3.15), key-offs 4.31 (2.10), voices core 0 0-22 and core 1
  0-9 (stereo: core 0 0-18 only), SetAddr SSA 6.3 a second (3.7), PITCH writes 265 (189), VOLL/VOLR 280 each (183),
  ProcBatch 14.9 writes on average, at most 56 (9.8, 36).
- New RPCs, only in Dolby: GetAddr NAX 0.9 a second (race; 0.44 in the front end with its demos), each followed by
  SetAddr SSA, SetParam VOLL/VOLR 0, SetSwitch KON, SetAddr LSAX, SetParam PITCH (sfx.cpp `startPartner`: the second
  voice of a pair started where the first has got to, 0x36 bytes ahead for a front voice, 0x36 behind for a rear one).
  NAX replies are byte addresses (the register pair << 1).
- **NAX misreads (the game's own):** startPartner asks with the new voice's core and the partner's unreduced index
  (0-46). Of 101 reads in the race, 93 were the partner itself; 3 read the same index on core 1 (another voice) and 5 an
  "index" past 23, which libsd turns into a register beyond the voice table (replies 0x2d8, 0x9b0, 0x19a8; 0x1f80 in
  the front end). The front end: 81 right, 9 and 7 wrong. A rear voice started from a wrong read falls back to the
  sample's start (out of step with its front voice); a front voice starts at the bogus address + 0x36, inside libsd's
  low area. The mixer answers these reads bit for bit (all 198 NAX replies match), so the host sdrdrv (batch 3) must
  read through the whole register file, not a voice table.
- Unchanged: ENDX reads (2 a game frame), reverb set-up and EVOL, ADSR (0 for all voices), the music, the core
  attributes. RevSfxPlay3D computes the front/back pan only when not in split screen; RevSfxPlay3DCombine (split
  screen) does in Dolby mode; no split-screen race was traced in Dolby (the front-end trace ends as a split-screen demo
  starts).
- The attack fault below shows in the Dolby traces only: partner voices are keyed on in the middle of a sample, the
  only key-ons whose first samples are not a VAG's leading zero block.

**Spu2Mixer** (`audio/spu2_mixer.h`, `.cpp`; library `rc_audio`, not linked into the game; the live game is unchanged
but for `RC_SOUND_MODE`):
- IopSpu2's voice, ADPCM decode, Gaussian table (built the same way), ADSR stepper, register writes, data port, DMA,
  IRQ test and core mix, copied line for line (the comment at the top says to keep it so).
- A queue: `queueWrite`, `queueDmaWrite`, `queueDmaRead`, `queueDmaStart`, `queueReset`, each stamped with the output
  sample it comes after (as the trace stamps them) or `kNow` (the next render). `render(out, frames)` applies due
  events and renders spans between them; per span each core's volumes and masks are read once. Reads (`read16`, as
  IopSpu2::read16 answers; `endFlags`, `nextAddress`, `envelope`) first apply the events due at the position: a write
  stamped at sample n came before a read at n (without this, 53 ENDX replies of the Dolby race differed: a partner's KON
  and the ENDX read in the same sample).
- Idle voices (phase off) are not run per sample. An off voice with a pitch still walks sound RAM in IopSpu2 (sceSdInit
  sets PITCH 0x3FFF on all 48): it sets ENDX bits, also of voices the game never played (half the ENDX replies are
  0xffffff), and picks up loop addresses. The mixer walks it in whole blocks (the counter arithmetic gives the step count exactly, then a block's
  flags and seven address steps at a time) before every event, every read and at the end of each render call. Skipping
  without that walk (a planted fault) leaves the PCM identical but changes 4,300-14,400 ENDX replies per trace.
- Taps: `setTaps(true)`; after a render, `tap(core, voice)` holds each voice's left/right contribution (volume and VMIX
  mask applied, before the core's saturation and master volume), for the surround buses.
- `rc_audio_replay <trace> [--ref] [--no-skip] [--taps] [--block n] [--out f]` reads a batch 1 trace, queues its
  writes, data-port runs, DMAs, DMA starts and resets at their samples, renders in blocks of 800 (1/60 s), and compares
  with `<trace>.pcm`; it checks every GetSwitch ENDX and GetAddr NAX reply against the mixer's registers anywhere between
  the call's sample and the reply's (1 in 12 replies is stamped later than its call: the SPU2's clock moves inside the
  RPC), counts IRQs against the trace's, `--ref` replays into IopSpu2 itself (linked from ps2xIOP) and compares and times
  it, `--taps` renders up to each event and rebuilds every output sample from the taps and the core registers.
  `rc_audio_replay_faults` is the same tool on a build with `RC_AUDIO_FAULTS`, `--fault <name>`.

**Check (all ten traces, batch 1's eight and the two Dolby):** mixer vs trace PCM identical from frame 0 over the
whole PCM (no offset: PCM frame n is trace sample n; the trace's PCM lacks the last chunk, up to 511 frames, at a quit),
also with `--no-skip`, with `--taps` (blocks of 256: every frame rebuilt from the taps exactly) and with IopSpu2's own
replay (identical to the trace PCM too, so the trace is complete); every ENDX and NAX reply matches (8,938 to 25,563 per
trace); IRQ counts equal (1,912 to 16,020). Render time per 1/60 s of audio (this machine, one thread, `-O3`):

| trace | mixer | mixer, no idle skip | IopSpu2 (replayed) | mixer: 99th percentile / longest block |
|---|---|---|---|---|
| usa-boot | 0.154 ms | 0.369 | 0.318 | 0.27 / 0.44 |
| usa-frontend | 0.151 | 0.385 | 0.326 | 0.17 / 0.44 |
| usa-l1 | 0.235 | 0.422 | 0.372 | 0.32 / 0.44 |
| usa-l4 | 0.207 | 0.403 | 0.356 | 0.30 / 0.73 |
| usa-l18 | 0.240 | 0.438 | 0.381 | 0.30 / 0.44 |
| usa-pause | 0.205 | 0.418 | 0.365 | 0.30 / 0.74 |
| usa-split | 0.250 | 0.418 | 0.374 | 0.36 / 0.73 |
| eu-l1 | 0.233 | 0.416 | 0.370 | 0.31 / 0.44 |
| usa-dolby-frontend | 0.183 | 0.401 | 0.348 | 0.41 / 0.59 |
| usa-dolby-l1 | 0.268 | 0.431 | 0.384 | 0.43 / 0.73 |

The skip halves the time (races keep 10-20 voices on: engines loop); without it the mixer is about 13% slower than
IopSpu2 (the per-span set-up and tap tests). The idle walk was first done only before events: the boot's 23 s without
an SPU2 write (the intro screens) then cost one 143 ms block; walked at the end of each render call too, the longest
block is 0.44 ms.

**Planted faults** (`rc_audio_replay_faults`, each on all ten traces):

| fault | result |
|---|---|
| interpolation phase one step late | fails everywhere: 68-88% of samples differ |
| attack rate index one off | fails on the two Dolby traces only (7 and 10 samples); passes on the eight stereo ones |
| release rate index 4 off | fails on 9 of 10 (12-752 samples); passes on the batch 1 front-end walk |
| key-offs dropped | fails everywhere (15 to 7.4 million samples) |
| idle voices skipped without their walk | PCM identical; fails on the ENDX replies (4,300-14,400 per trace) |

Why the attack is nearly invisible: with ADSR 0 the attack takes 3 samples and the decay/sustain dip about 15, and in
the stereo traces every key-on starts either on a VAG's leading zero block (312 of 362 in the level 1 race) or at volume
0 (sceSdInit's, the music's), so the envelope's first samples multiply zeros. Only the Dolby partners start mid-sample.

Hangs: none (no Application Hang event, Id 1002, after batch 1's two). Not done: a Dolby split-screen race, Europe in
Dolby, the destination buses (batch 10 adds them on top of the taps), the threading of 3.5 (batch 5).

### Native sound batch 3: SdrdrvHost (2026-12-07)

The third batch of `AUDIO_DESIGN.md`: the game's effects driver on the host, and the checks that it does what
SDRDRV.IRX + LIBSD.IRX do. **The live game is unchanged**: the emulated path still makes the sound; `SdrdrvHost` only
runs beside it under `RC_AUDIO_SHADOW`, or offline against traces. Batch 5 puts it in front of `Spu2Mixer`.

**SdrdrvHost** (`audio/sdrdrv_host.h`, `.cpp`; library `rc_audio`). One call, `call(function, send, sendBytes)`,
answers an RPC to SID 0x80000701 with sdrdrv's 16-byte reply. It is written from the two modules' R3000 code
(SDRDRV.IRX's handler at 0x16c; LIBSD.IRX by export; the comments in the .cpp name the routines by module address),
read with a small MIPS disassembler written for the purpose (not in the repository), not from the batch 1 tables:
those are what it is checked against. It reaches the SPU2 through `Spu2Port` (write16, read16, dmaWrite) and the
data the EE left in IOP RAM through `IopRam`. What it carries:

- sdrdrv's dispatch (`fn & 0xfff0`; SetEffectAttr's core in the low bits, its attribute block being the send buffer
  itself) and its **one static result word**. Init, GetParam, GetSwitch, GetAddr, ProcBatch, VoiceTrans,
  VoiceTransStatus, SetEffectAttr and ClearEffectWorkArea store their result there; SetParam, SetSwitch, SetAddr and
  SetCoreAttr store nothing and reply with what is in it, so the reply of a SetParam after an ENDX read is the ENDX
  mask. Reply words 1-3 are zero.
- libsd's register table and the entry arithmetic (core in bit 0, voice in bits 1-5, the register in the high byte):
  SetParam/GetParam, SetSwitch/GetSwitch (two halves, low first; ENDX is a GetSwitch), SetAddr/GetAddr (the byte address
  over two registers in halfwords, high half first, the low half with its low three bits cleared; NAX is a GetAddr
  and comes back as a byte address), SetCoreAttr (reads ATTR, changes one field by a shift
  table, writes it back; one entry sets the S/PDIF mode instead).
- ProcBatch: the records are read from IOP RAM (8 bytes each: function, entry, value); functions 1-7 and
  0x11-0x14; the result is the count, or -(index + 1) of a record it does not know. The game sends SetParam records
  only, 1 to 56 a call.
- VoiceTrans: the transfer address written twice (masked, then as given), ATTR read and its transfer bits set, then
  the DMA in 64-byte blocks (size rounded up); or the data port for the PIO mode. The end of the DMA is libsd's
  interrupt handler: it polls STATX, clears ATTR's transfer bits, polls ATTR and sets the flag VoiceTransStatus
  waits for. Here that is `transferInterrupt(core)`; a status call runs it first if nobody has.
- sceSdInit: the S/PDIF registers, the cold reset (core 1's PMON/NON twice, core 0's never; the writes at 0xB60 are
  outside the register file and go nowhere, as in IopSpu2), the 16-halfword idle block at SPU2 0x5000 through the
  data port, the voice registers written to core 1, read back and written to core 0, the mix set-up. The idle block
  holds a pointer relocated with libsd's load address (0x41100 + 0x3d90, the same in both versions); the host writes
  that value.
- SetEffectAttr (the room preset and the effect area's start; depth and the other modes' delay/feedback are not
  carried: the game uses mode off and room only) and ClearEffectWorkArea (0x26C0 bytes of zeros per core in 1 KB DMAs,
  each waited for).
- Not there, because the game calls none of it: block transfers and AutoDMA, callbacks, GetCoreAttr, GetEffectAttr,
  pitch/note conversions, ProcBatchEx, DMA reads, the other reverb modes. Such a call is counted (`unsupported()`,
  0 in every run) and answered with the stale result.

**ENDX and NAX** are register reads through the port, like SetCoreAttr's read of ATTR: the host has no state of its
own for them. What stands behind the port decides the answer: the emulated SPU2's own values in the shadow, a
`Spu2Mixer` fed the trace in the offline check, the live mixer in batch 5.

**Shadow mode**, `RC_AUDIO_SHADOW=1` (result in the log) or `=<file>` (the per-command table rewritten there every
600 game frames; give the path with forward slashes). `audio/sdrdrv_shadow.*`, joined to the runtime by
`overrides/rc_audio_shadow.cpp` through a tap on the `RC_AUDIO_TRACE` hooks (`ps2x::iop::AudioTap`; one hook is new,
IopSpu2's register reads). The emulated path plays; every sdrdrv RPC is also given to an `SdrdrvHost` whose SPU2 is
the shadow, at the reply, with the send bytes copied at the call. Compared per RPC:

- the host's register writes and transfers in order (a DMA by core, length and a hash of its bytes, which the host
  reads from IOP RAM itself) with what the IRX did on the emulated SPU2 between the call and its reply,
- the 16 reply bytes with the IRX's (as many as the EE asked for),
- the registers read, in order.

The host's reads are answered with the values the IRX read in that RPC, in the same order (the "snapshot": a read of
another register than the IRX's next is a difference and gets that register's last seen value). So the question put
is: given the same register values at the same points, the same writes and the same reply? That takes the SPU2's
clock out of the comparison; ENDX and NAX need nothing else. The host never writes IOP RAM in this mode (what it
would store is compared). `[audioshadow]` lines: each of the first 40 differing RPCs in full, a count line every 600
frames (RPCs after the last such line are still compared and reported, but not counted in a final line: the game is
ended with `quit`).

**Timing differences, how they are treated.**
- *Where the DMA interrupt lands.* For the 1 KB pieces of ClearEffectWorkArea it is served inside the RPC that
  started the DMA, for sample banks inside the following VoiceTransStatus(wait). The check gives the host its
  interrupt where the IRX's events show the handler's ATTR write; otherwise the status call runs it. An interrupt
  between two RPCs would be reported as a difference; none came.
- *The music's interrupts* (the accepted difference). MUSICIRX feeds its rings through the same LIBSD.IRX (4 KB
  DMAs on core 1), and the interrupt that ends one is sometimes served while an sdrdrv RPC runs: the handler's STATX
  and ATTR reads and its ATTR write (the transfer bits cleared, 0xC0A1 to 0xC081) then sit inside an RPC that did
  not cause them. Both checks recognise it (a DMA started outside the sdrdrv RPCs; ATTR rewritten with only the
  transfer bits cleared), leave it out and count it: 0-2 a run, see the tables.
- *Offline only:* a trace holds the sample of an RPC's call and reply, not of each read, so an ENDX or NAX reply
  that does not match at the call's sample is tried at each later sample up to the reply's ("later" below).

**Offline check**, `rc_sdrdrv_replay <trace> [--quiet] [--report n]` (`tools/rc_audio_replay/rc_sdrdrv_replay.cpp`;
`cmake --build build-decomp --target rc_sdrdrv_replay rc_sdrdrv_replay_faults`): `SdrdrvHost` over a `Spu2Mixer` that
is fed the trace itself, record by record; each host write is matched with the trace's next record, which moves the
mixer to that record's sample, so the reads see what the IRX saw. Exit status 0 only when every RPC's writes,
transfers and reply are identical, so the traces are a regression test for the host driver without a game. Traces
now also hold each ProcBatch's records (record type 11, `kRecIopMem`, before the call record; `audio_trace.py dump`
shows them as `mem`); for the batch 1 and 2 traces, which do not, the batch is rebuilt from the trace's own writes
("inferred": only its count and reply are then checked).

**Results.** Batch 1 and 2 traces, offline (every sdrdrv RPC identical in writes, transfers and reply; host: 0
unsupported calls, 0 status timeouts):

| trace | sdrdrv RPCs | identical | later | music interrupts |
|---|---|---|---|---|
| usa-boot | 12,718 | all | 0 | 1 |
| usa-frontend | 9,108 | all | 0 | 0 |
| usa-l1 | 21,518 | all | 0 | 0 |
| usa-l4 | 17,310 | all | 0 | 0 |
| usa-l18 | 20,777 | all | 0 | 0 |
| usa-pause | 11,200 | all | 0 | 0 |
| usa-split | 18,976 | all | 0 | 0 |
| eu-l1 | 19,093 | all | 0 | 0 |
| usa-dolby-l1 | 24,363 | all | 2 (NAX) | 0 |
| usa-dolby-frontend | 33,328 | all | 0 | 1 |

The same scenarios run again live with the shadow on, each also traced (`audio-traces\b3\`, outside the repository,
with the batch records) and that trace replayed offline. Shadow: the last count line of the run; "differ" covers
writes, replies and reads:

| scenario | shadow RPCs | differ | music interrupts | new trace, offline RPCs | differ |
|---|---|---|---|---|---|
| boot with the intro, front end, attract demo | 12,861 | 0 | 0 | 13,017 | 0 |
| front-end walk (menus, Audio options, volumes) | 8,839 | 0 | 0 | 8,973 | 0 |
| level 1 race | 19,630 | 0 | 0 | 20,573 | 0 |
| level 4 race | 16,997 | 0 | 0 | 17,218 | 0 |
| level 18 race | 19,574 | 0 | 0 | 19,714 | 0 |
| level 1, pause at 45 s for 10 s, resume | 8,709 | 0 | 0 | 9,603 | 0 |
| level 1 split screen | 18,214 | 0 | 0 | 18,411 | 0 |
| Europe, level 1 race | 17,152 | 0 | 0 | 17,804 | 0 |
| Dolby, level 1 race | 21,999 | 0 | 0 | 22,935 | 0 (2 NAX later) |
| Dolby front end (Sound Mode set to Dolby Surround, then the main menu idle and its attract demos) | 31,643 | 0 | 1 | 32,806 | 0 (1 NAX later, 1 music interrupt) |

Per command in the level 1 race's shadow table: Init 1, SetParam, SetSwitch, GetSwitch (ENDX), SetAddr, SetCoreAttr 3,
ProcBatch, VoiceTrans 3, VoiceTransStatus 3, SetEffectAttr 2, ClearEffectWorkArea 2, each with 0 differences;
GetAddr (NAX) only in the Dolby runs. The new traces replay with 0 of 298-5,635 batches inferred, so ProcBatch is
checked there on the real records.

**Planted faults** (`rc_sdrdrv_replay_faults --fault <name>`, the host built with `RC_AUDIO_FAULTS`):

| fault | the ten batch 1/2 traces | new traces (level 1, split screen, Dolby level 1) |
|---|---|---|
| `switch-order`: SetSwitch writes the high half first | fails all ten (25-976 RPCs) | fails (429, 689, 892) |
| `drop-batch`: ProcBatch leaves out its last record | fails all ten (79-5,963) | fails (5,110, 5,361, 5,587) |
| `endx-reply`: GetSwitch answers with the low half | fails all ten (8,982-25,550 replies) | fails (11,597, 11,560, 12,163) |
| `stale-reply`: a call without a result answers 0 | fails all ten (65-5,507 replies) | fails (3,883, 1,643, 5,187) |
| `addr-mask`: SetAddr keeps the low three address bits | fails on the two Dolby traces only (76, 89 RPCs) | fails on Dolby (77); passes on the two stereo ones |

`addr-mask` is invisible in stereo because every address the game sets there is on a 16-byte block (sample starts);
only a Dolby partner's start, taken from a NAX read, is not. `drop-batch` on the old traces is caught although their
batches are inferred, because the inference comes from the trace's writes, not from the host's.

The same faults in the running game's shadow (a test build, `cmake -DRC_AUDIO_SHADOW_FAULTS=ON build-decomp`, then
`RC_AUDIO_SHADOW_FAULT=<name>`; a 37 s level 1 race each; the build was set back to OFF and rebuilt after):
`switch-order` 128 of 5,203 RPCs differ in their writes (`host [18e=007f] 18c=ffff | IRX [18c=ffff] 18e=007f`),
`drop-batch` 1,206 of 5,116, `endx-reply` 3,098 of 5,237 replies (`host 0000ffff, IRX 00ffffff`), `stale-reply` 840
of 5,156 replies; with no fault chosen the same build reports 5,222 of 5,222 identical.

**Cost with the switch off.** Nothing is created; `rcInstallAudioShadow` is one `getenv` at start-up. The hooks are
the `RC_AUDIO_TRACE` ones (a test of one null pointer each); the new one is in `IopSpu2::read16`. The ProcBatch
memory record is written inside the existing "a trace is open" branch of the RPC path. A level 1 race with the switch
unset logs no `[audioshadow]` line and `PS2X_AUDIO_STATS` shows the usual 48,000 frames a second, 0 underruns; so
does the same race with it set. No frame-time comparison was made.

Hangs: none (no Application Hang event, Id 1002, in any run). Slips in testing: the Dolby front-end walk took four
tries; with the batch 2 plan's 600 ms between presses the main menu took three of four Downs twice, so the walk
went into another page and the run stayed in stereo (it passed all the same: 34,237 and 32,300 RPCs, 0 differences,
the music's interrupt met in both; the report counted each one twice when the handler's ATTR polls followed its
write, fixed before the last runs). One try did
not start (launched from MSYS2's bash, which passes no LOCALAPPDATA to `tools/play.ps1`). With 1.2 s between presses
it reached Sound Mode.

Not done: the host is not in the sound path (batch 5: SIF hook, `Spu2Mixer` behind the port, `RC_AUDIO`); a Dolby
split-screen race and Europe in Dolby; the reverb modes other than off and room; a transfer-done interrupt arriving
between two RPCs (never seen; the shadow would report it); whether a music transfer and a sample-bank transfer can
overlap on one core in libsd's shared state (`AUDIO_DESIGN.md` 3.2).

### Native sound batch 4: MusicHost (2026-12-07)

The fourth batch of `AUDIO_DESIGN.md`: the game's music driver (MUSICIRX.IRX, SIF RPC server SID 0x12345) on the
host, and the checks that it does what the IRX does. **The live game is unchanged**: the emulated path still plays
the music; `MusicHost` only runs beside it under `RC_MUSIC_SHADOW`, or offline against traces. Batch 5 puts it in
front of `Spu2Mixer`.

**MusicHost** (`audio/music_host.h`, `.cpp`; library `rc_audio`). `call(function, send, sendBytes)` answers an RPC
with the IRX's 64-byte reply (its result word, two zeros, the state struct's first 13 words). `poll(nax0, nax1)`
takes voice 23's position on each core and `runPending()` runs the stream thread's iteration. It is written from
the module's R3000 code (MUSICIRX.IRX's .mdebug names its routines and globals), read with the batch 3
disassembler, not from the traces: those are what it is checked against. What it carries:

- **Every command** the module's dispatcher (0x193c, `function & 0xfff0`) knows:
  - Init 0x8000, OpenCD 0x8100 (select file: the header sector; the number of sources and their sizes), StreamMode
    0x80e0 (a no-op in this module), Start 0x50;
  - FileSize 0xc0 and LastSector 0xd0 (the next file);
  - Switch 0x90 (with a ratio, `data >> 20`, at the matching place in the other track; without, from its start),
    SwitchFront 0x7ff0, SwitchChannel 0x8060;
  - Pause 0xa0 (0 pause, 1 resume, 2 resume from the start), SetVol 0xb0 (held while a seek's first chunk is
    pending), Stop 0x8070 (nothing when already stopped), Close 0x30, Term 0x8040, Open 0x8020.
- **The XA2 layout**: one header sector, then chunks of `bufferSize` bytes per source (4096 for the two-source race
  tracks; 1024 for FRONTEND.XA2's 16 sources, 8 stereo pairs).
- **The loop point**: at `fileSize - 2 * bufferSize` the stream seeks back to the file's start ("Loop, seeking to
  sector").
- **The CD stream** (module offsets 0x20-0x810): a 120-sector ring between the disc and the 72 KB chunk buffer,
  read up to 8 sectors at a time, with the module's seek (the old ring plays out first).
- **The rings**: voice 23 of core 1 (left) and of core 0 (right), pitch 0xE63, rings at 0x1E1000. Both are loaded
  at Start by DMA on core 1, then refilled half by half through **core 0's transfer address and data port**, with
  the IRQ address moved to the other half each time. This uses the host's own copy of the few libsd calls the
  module makes (VoiceTrans, VoiceTransStatus, the DMA end, IRQ address and enable), with its own transfer state:
  nothing of `SdrdrvHost` is used (`AUDIO_DESIGN.md` 3.2).
- **The module's .data and .bss** kept as the bytes the IRX has in IOP RAM at its load address 0x46a00. Its pointer
  arithmetic, its byte patches of the ADPCM loop flags and two slips in its code give the same bytes:
  - CDStreamRead's second memcpy overwrites the start of its destination;
  - DoubleBuffer patches byte -15 of a buffer, which is the previous source's last block.
- **The refill trigger is the voice position, not an IRQ.** A crossing is the voice's current block, (NAX - 1) & ~7,
  passing the block of an enabled IRQ address since the last poll (with the ring's wrap). One poll with any crossing
  runs the IRQ callback (0x978) once, as libsd's handler does for all the cores whose IRQ came. The stream thread's
  semaphore is the IOP kernel's (max 1): a signal while the thread runs leaves a count, so a second iteration follows
  (a Start and a callback before the thread runs make two iterations, as on the IOP).
- **RPCs return at once.** A command that signals the thread (Start) leaves the iteration to the next poll.
- **The disc**: `audio/music_disc.h`. `MusicStreamCache` is filled by a loader thread from the runtime's ISO reader
  by LBA (`PS2CdImage::readSectors`). A stream up to 16 MB (a race track) is loaded whole; a longer one (FRONTEND.XA2,
  48 MB) 4 MB ahead of the reads, plus its first sectors, where it loops back to. A read that misses the cache reads
  the disc there and then; it is counted, and the data are the same.
- **The IRX's log**: the module's `IRXTrace(fmt, ...)` lines (a no-op on the IOP, the module imports no printf) are
  made by the host with the same formats and arguments. They are compared with the IRX's own (below).

Routine table (MUSICIRX.IRX module offsets; libsd's are LIBSD.IRX's, as in batch 3):

| offset | routine | offset | routine |
|---|---|---|---|
| 0x20 | CDStreamStart | 0xf60 | MusicirxOpenCD |
| 0x128 | CDStreamUpdate | 0x10f8 | MusicirxClose |
| 0x554 | CDStreamRead | 0x116c | MusicirxDo (the stream thread) |
| 0x664 | CDStreamSeek | 0x14d8 | MusicirxDoubleBuffer |
| 0x820 | IRXTrace | 0x1860 | MusicirxSetVol |
| 0x838 | MusicirxInit | 0x193c | the RPC dispatcher |
| 0x978 | MusicirxCallbackHandler (SPU2 IRQ) | 0x1c2c | MusicirxStop |
| 0xa28 | MusicirxSetupVoices | 0x1d18 | MusicirxPause |
| 0xa94 | MusicirxStart | 0x1de0 | MusicirxSwitch |
| 0xc94 | MusicirxStreamFromFile | 0x1fcc | MusicirxSwitchFront |
| 0xf1c | MusicirxResetStreams | 0x20c4 | MusicirxFileSize |
| | | 0x216c | MusicirxClearSramBuffers |

**The IRX's log lines as a witness.** With `RC_MUSIC_SHADOW` set (or `RC_AUDIO_TRACE`), the IOP interpreter stops
at IRXTrace's address, 0x47220 (module offset 0x820 at the boot's load address, the same in both versions). It
checks that the code there is IRXTrace's (five stores and `jr ra`), and formats the format string from a0 with the
arguments from a1-a3 and the stack. The line goes to the shadow and into the trace as a text record ("irx ...").
With neither set the address is ~0 and the check costs one compare per interpreted instruction.

**Shadow mode**, `RC_MUSIC_SHADOW=1` (result in the log) or `=<file>` (the per-command table rewritten every 600 frames).
It is `audio/music_shadow.*`, joined by `overrides/rc_audio_shadow.cpp`, and runs together with `RC_AUDIO_SHADOW`.
The emulated path plays. A `MusicHost` runs beside it on the same disc; its SPU2 is the shadow, which only records.
The host never touches the emulated SPU2 or IOP RAM.

How the host is driven:
- **Positions.** At each SPU2 render batch (a new `AudioTap::clock` hook) the host is given the emulated voice 23's
  NAX, read without side effects (a new `SpuReader` hook into `IopSpu2`). It is not polled inside a MUSICIRX RPC, or
  before the emulated path has made the key-on the host made.
- **RPCs** run on the host at the emulated reply, on the send bytes copied at the call.
- **Register reads.** ATTR reads are answered with the emulated value, but with the transfer and IRQ bits from the
  host's last write. STATX reads are answered as idle and DMA-ready.

What is compared:
- **per MUSICIRX RPC**: the writes and transfers (strict), and the reply (status words 3-5 counted apart);
- **the stream thread**: each host iteration's writes and transfers against the IRX's SPU2 events outside the RPCs,
  in order;
- **the log**: in two streams. The RPCs' lines (between a call and its reply) are one; the stream thread's and the
  callback's lines are the other. How the two interleave is timing.

`[musicshadow]` lines: the first 40 differences in full, then a count line every 600 frames.

**Offline check**, `rc_music_replay <trace> --iso <image> [--report n] [--no-align] [--no-pcm]`
(`tools/rc_audio_replay/rc_music_replay.cpp`). `MusicHost` runs on the disc image, over a `Spu2Mixer` of its own,
and the trace's own events go to a second mixer.

- **Alignment** (the default). The host's events are stamped at the IRX's counterparts' samples, so the two mixers'
  voice 23 can be compared **sample for sample (within 1)**.
- **Holding an iteration.** The host's pending iteration waits behind the next RPC when the trace shows the IRX's
  next stream event at or after that RPC's call.
- **Exit status** 0 only when all of these hold:
  - every RPC's writes, transfers and reply are identical (status words 3-5 accepted);
  - every iteration is identical, or accepted;
  - the PCM is within 1, or accepted;
  - both log streams match, or are accepted.

Build with `cmake --build build-decomp -j 6 --target rc_music_replay rc_music_replay_faults`.

**Re-running the checks.**
- **Offline, every trace:**
  `for t in audio-traces/*.rcat audio-traces/b3/*.rcat audio-traces/b4/*.rcat; do ./fork/build-decomp/rc_music_replay.exe $t --iso "RC Revenge Pro (USA).iso" --report 0 | tail -1; done`
  Run it from the folder that holds `fork`, and use the Europe image for the `eu-*` traces.
- **Live**, with the virtual pad, a scratch APPDATA and LOCALAPPDATA, and `PS2X_VRR=0 PS2X_VSYNC=off RC_FRESH_CARD=1`:
  `RC_AUDIO_SHADOW=1 RC_MUSIC_SHADOW=<file> RC_AUDIO_TRACE=<trace>`. Add the scenario's own settings:
  - races: `RC_SKIP_INTRO=1 RC_BOOT_LEVEL=n RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1`;
  - Dolby: `RC_SOUND_MODE=2`.

  Then read the last `[musicshadow] frame` line and the `<file>` table.

**Accepted differences** (each counted in the report lines; none of them changes a byte the game reads):
- *Status words 3-5 of a reply* (the state struct's status and ring states): they depend on whether the IRX's thread
  had run its iteration when the RPC came. The game reads word 0 only.
- *An iteration overtaken by an RPC.* An RPC that stops, holds or switches the stream (Stop, Pause, Close, Term,
  Switch, SwitchFront, SwitchChannel) can come between the IRQ and the IRX's iteration, so the IRX runs that
  iteration after the RPC (or not at all) where the host ran it before. This is accepted when the RPC came within
  512 samples after the host's iteration, and the resync that follows is accepted too. Offline, aligned, the hold
  above meets most of these.
- *An RPC inside the IRX's iteration* (new in this batch). The RPC thread has the higher priority, so a
  SwitchChannel can come between the IRX's right-ring refill and its left-ring refill. For one half, the IRX's left
  ring then has the new channel and its right ring the old one. The host's iteration is one piece: both rings get
  the old channel. Offline, voice 23's samples then differ for that half (1,255-2,321 frames in a walk). They are
  accepted within 20,000 samples after such an iteration and counted ("frames after overtaken iterations").
- *Split interrupts.* The emulated SPU2 raises the two cores' IRQs per render batch, so the pair of one ring step
  sometimes comes as two interrupts. The IRX then logs "CALLBACK!!!" twice and runs an extra iteration that finds
  nothing to read ("Output from n, input to n", "0 sectors behind, reading in 0"). The host takes the pair as one
  callback (or the mirror case). These lines are accepted and counted ("split interrupts"). They write nothing, so the
  stream data are unaffected.
- *Play position only* (level 18). A split interrupt while the stream is catching up after a load (48 sectors
  behind) makes the IRX's extra iteration read for real, one ring step before the host. The two then log a different
  play position for up to six iterations, until an empty iteration of the IRX's lets the host catch up. The reads
  (input position, sector, count), the stream data and the PCM are identical. Log groups that are equal with the
  play position masked ("Output from #", "# sectors behind") are accepted and counted.

**Results, live** (`audio-traces\b4\`, outside the repository; each run also traced and the trace replayed offline).
In the "shadow" columns, "acc." counts accepted items. "Offline" is the new trace through `rc_music_replay`, aligned,
with PCM.

| scenario | MUSICIRX RPCs: identical / status only | iterations same / all (acc.) | log: RPC groups same; stream groups (acc. split / overtaken / position) | sdrdrv RPCs identical | shadow | offline |
|---|---|---|---|---|---|---|
| boot with the intro, front end, two attract demos and back (`m-boot`, 219 s) | 27 / 12 | 5,245 / 5,247 (2 overtaken by a Stop) | 32/32; 5,247 (0 / 2 / 0) | 30,280 / 30,280 | PASS | PASS (39 RPCs identical, 5,311/5,311, PCM within 1) |
| front-end walk: Race, Single Race, car, worlds and tracks, back, attract demo (`m-walk`, 12 SwitchChannel) | 18 / 11 | 8,350 / 8,355 (3 overtaken, 2 resyncs) | 14/14; 8,355 (0 / 1 / 0) | 27,746 / 27,746 | PASS | PASS (8,570/8,574, 2,321 PCM frames after an RPC inside an iteration) |
| Dolby front-end walk (`m-dolby-walk`, `RC_SOUND_MODE=2`, 12 SwitchChannel) | 22 / 7 | 8,559 / 8,562 (2 overtaken, 1 resync) | 14/14; 8,562 (77 / 1 / 0) | 30,537 / 30,537 | PASS | PASS (8,570/8,572, 1,255 PCM frames as above) |
| level 1 full race, autopilot: last-lap Switch 0x90 with ratio 0x213, results Switch without, one track loop (`m-l1`, 308 s) | 17 / 0 | 3,563 / 3,563 | 3,575 groups the same (one stream then) | 58,725 / 58,725 | PASS | PASS (3,473 groups, PCM within 1) |
| level 18 full race (`m-l18`, 337 s; first run) | 13 / 0 | 3,925 / 3,925 | 10/10; 3,925 (113 / 0 / -), 6 differ in the play position | 64,236 / 64,236 | FAIL (log) | PASS (113 split, 3 position) |
| level 18 again, with "play position only" (`m-l18b`) | 12 / 1 | 3,970 / 3,970 | 10/10; 3,970 (0 / 0 / 0) | 65,319 / 65,319 | PASS | PASS (13 RPCs, 12 identical; 3,975/3,975; PCM within 1) |
| level 1, pause at 40 s for 10 s, resume (`m-pause`; 3 Pause calls) | 41 / 2 | 1,032 / 1,032 | 41/41; 1,032 (18 / 0 / 0) | 17,244 / 17,244 | PASS | PASS |
| Dolby level 1 full race (`m-dolby-l1`, 231 NAX reads in the trace confirm Dolby) | 17 / 0 | 3,563 / 3,563 | 12/12; 3,563 (0 / 0 / 0) | 62,743 / 62,743 | PASS | PASS (3,613/3,613, PCM within 1) |
| Europe, level 1 full race (`eu-m-l1`) | 17 / 0 | 3,574 / 3,574 | 11/11; 3,574 (0 / 0 / 0) | 50,767 / 50,767 | PASS | PASS (3,611/3,611, PCM within 1) |
| front end, interactive (`m-front`, 420 s: menus, 9 channel switches, a time trial, pauses) | shadow logic of the time | | | | (FAIL before the fixes) | PASS (137 RPCs, 131 identical, 6 status; 14,775/14,775; PCM within 1; 150 split) |
| short level 1 race (`m-try`) | | | | | | PASS (10/10, 722/722, PCM within 1) |

Offline, the twenty batch 1-3 traces (no IRX log lines in them) all PASS (31 traces in all, the eleven new ones
included). Every RPC is identical but for status words: 17 of 99 in usa-frontend, 12 of 99 in s-frontend, 3 of 43
in usa-pause, 1 of 35 in s-dolby-frontend. Every iteration is identical but one overtaken by an RPC in
s-dolby-frontend. Voice 23 is within 1 (aligned) everywhere.

Command coverage across the runs:
- **Met:** Init, OpenCD, StreamMode, Start, SetVol, Stop, FileSize, LastSector, Switch with a ratio (the last lap of every full race) and without (the results), Pause 2 at
  every race start, SwitchChannel (front-end world and track menus), Pause 0 and 1 (m-pause), and a track loop
  (m-l1, m-front).
- **Never met:** SwitchFront 0x7ff0, and Close/Term/Open, which the game never sends. The boat alternate-track
  Switch 0x90 also stayed unmet: a front-end race with a boat sent none.

These are carried from the code but unchecked.

**Planted faults** (`rc_music_replay_faults --fault <name>`, the host built with `RC_AUDIO_FAULTS`):

| fault | fails on | passes on (why) |
|---|---|---|
| `wrong-ratio`: a switch with a ratio divides by ratio + 1 | m-l1, m-l18, m-dolby-l1 (the last-lap 0x90: stream data, and the log's "Cur File Pos Resume from") | traces with no ratio switch (m-pause, m-walk, m-boot, m-front) |
| `sector-off-by-one`: a seek reads from the next sector | m-l1, m-l18, m-pause, m-dolby-l1, m-front, s-l1, s-pause, m-try ("Seek request to 167773" against 167772, stream data) | front-end-only traces (m-walk, m-boot, s-frontend: no seek) |
| `half-swap`: the right ring's refills go to the other half | every trace (from iteration 2) | none |
| `ignore-pause`: pause mutes but keeps reading the disc | m-pause, m-front, s-pause | traces with no Pause(0) (a race's only Pause is Pause(2) at the start, resume from the file's start) |

Live faults: a test build (`cmake -DRC_AUDIO_SHADOW_FAULTS=ON build-decomp`, then
`RC_AUDIO_SHADOW_FAULT=<name>`; level 1 autopilot races; set back to OFF and rebuilt after), each FAIL:
- `half-swap`, 50 s: 550 of 551 iterations differ, from iteration 2 (`host [1aa=1400] | IRX [1aa=1000]`).
- `sector-off-by-one`, 50 s: 373 of 494 differ, from the race's seek at iteration 122, and 370 log groups differ.
- `ignore-pause`, the pause plan: 303 of 794 differ, from the pause on, and 288 log groups differ.
- `wrong-ratio`, 125 s, past the last lap: the stream data differ in two iterations at the switch only, and 217
  log groups differ after it. The log is what keeps catching this one; why the stream data meet again was not looked
  into.

**Cost with the switches off.** Nothing is created: `rcInstallAudioShadow` is two `getenv`s at start-up. The new
hooks are:
- `AudioTap::clock`: one null-pointer test per render batch;
- the reader in `IopSpu2`: registered only;
- the IRXTrace stop: one compare per interpreted IOP instruction, against ~0.

A level 1 race with the switches unset logs no `[musicshadow]` line.

**Hangs.** None: no Application Hang event (Id 1002) in any run. Every run ended with the plan's `quit` and exited within the wait.

**Open questions for the user** (also in `AUDIO_DESIGN.md` 3.4 and section 7):
1. *Seek and start timing (decision 10).* The emulated CD the IRX runs on is instant (sceCdRead completes in the
   call, sceCdStatus never reports a seek), so the host's instant reads match today exactly. A real PS2's seek delay
   (the module's "still seeking!!" path, the SetVol hold) is not modelled, and no trace exercises it.
   **Suggestion:** keep it instant (today's behaviour) unless the batch 6 A/B hears a difference.
2. *RPC inside an iteration.* On the IOP a channel switch can reach the left ring a half before the right one (above).
   The host is consistent: both rings switch at the next half. **Suggestion:** keep the host's order (it cannot
   split, and the IRX's split is an accident of thread priority). The difference is one half-ring (about 50 ms) of
   one channel, at a menu change.
3. *Split interrupts and the extra read* are artefacts of the emulated SPU2's batch IRQs. Live, batch 5's mixer
   decides where refills happen, so neither will occur there. Nothing to decide, but batch 6's comparison against the
   emulated path will meet them again; this list explains them.
4. *Unmet commands*: SwitchFront 0x7ff0 and the boat alternate-track 0x90 were never sent in any run. A test aid that
   triggers them (or a scripted boat race on a level with an alternate track) would close that gap before batch 5
   goes live. Close/Term/Open are never sent by the game.
5. *State-machine edges not exercised*: a Switch while paused, a Pause during a seek's header skip, and a loop point
   reached inside a Switch's pending chunk. The code follows the IRX, but no trace covers these.

Not done: the host is not in the sound path (batch 5). There is no live check of SwitchFront or the boat alternate.
No frame-time comparison was made with the shadow on.

### Native sound batch 5: live native path (2026-12-07)

The fifth batch of `AUDIO_DESIGN.md`: the native sound path plays the game. `SdrdrvHost` (batch 3) and `MusicHost`
(batch 4) answer the game's sound RPCs in place of the disc's IRX, in front of one `Spu2Mixer` (batch 2), which an
SDL3 audio stream pulls on the device's clock. **The default stays the emulated path** (`emu`; native becomes the
default in batch 8); with `RC_AUDIO=emu` nothing of this runs (the runtime's hooks are null pointer tests).

**How to run it.** `RC_AUDIO=native` for a run, or `audio_engine=native` in settings.ini (`emu` the default; the
environment wins; not in the menus, decision 6; read once at start-up). Everything else as usual, e.g. on Windows
`$env:RC_AUDIO='native'; tools\play.ps1`. The log then shows `[settings] sound engine: native`, three
`[SIF module] load-host` lines (LIBSD, SDRDRV, MUSICIRX) and `[audio] native output: SDL ... wasapi, device "..."`.
Test aids, both paths: `PS2X_AUDIO_DUMP=<file.wav>` (native: the mixer's output as rendered, before the fades at
gaps, 48 kHz stereo; like the emulated dump, a run ended with `quit` keeps a zero WAV header, the PCM starts at byte
44), `PS2X_AUDIO_STATS=1` (native: a line every 2 s, below), `PS2X_AUDIO_MUTE=1`, `RC_AUDIO_TRACE` (on native it
holds the RPCs and the per-frame times, no SPU2 writes). Native only: `RC_AUDIO_DEVICE_TEST=<seconds>` closes the
output device at that time as if it had been removed (the device-change test). `RC_AUDIO_SHADOW`/`RC_MUSIC_SHADOW`
are refused on native (nothing to compare with).

**What was built.**
- Runtime hooks (`ps2xIOP/include/ps2x/iop/host_sound.h`; NOTES "Local changes to the runtime"): `g_hostSound`, a
  `HostSound` with `replacesModule`, `servesSid`, `rpc`. `Kernel/Syscalls/RPC.cpp`: `sceSifLoadModule` of a replaced
  module returns a module id (0x7000 up) without loading it (`[SIF module] load-host`); `sceSifBindRpc` binds a served
  SID; `sceSifCallRpc` to it calls `rpc()` with the EE's send and receive buffers and completes as the IOP bridge does.
  `g_spu2Silent`: `IopSpu2::advanceTo` moves its clock without rendering. `PS2AudioBackend::setHostOutput`: no
  raylib audio device or stream is opened (`InitAudioDevice` is skipped), submitted PCM is dropped.
- `audio/native_sound.h`, `.cpp` (library `rc_audio_native`, with SDL3; the game and the oracle link it):
  `NativeSound`. Two `MixerPort`s (one per driver: each driver's transfers go into the mixer through its own port, and
  each keeps its own libsd transfer state, flags and pending interrupt; batch 3's "libsd shared" risk); the IOP RAM the
  EE filled with `sceSdTransToIOP` read through the runtime; the music's disc through `MusicStreamCache` over the
  runtime's ISO reader; the SDL3 output, the bound, the worker, the dump and the stats.
- `overrides/rc_audio_native.cpp`: the switch, `SDL_InitSubSystem(SDL_INIT_AUDIO)` on the thread that loads the game
  (before the window loop's gamepad set-up; two threads must not init SDL subsystems at once), the hooks.
- `decomp/rc_settings.*`: `audio_engine=emu|native`, `RC_AUDIO`; `PS2AudioBackend::setHostOutput` set with the
  settings, before the runtime opens its audio.

The four other IRX (SIO2MAN, PADMAN, MCMAN, MCSERV) still load and run on the IOP interpreter (they sit idle: the
pads and cards are host code, PADS_CARD_DESIGN.md). Movies have no sound of their own; the intro's sound is LEFT.VAG
and RIGHT.VAG through sdrdrv, so it plays on native with nothing extra. The Dolby splash stays (until batch 8,
which removed it).

**The output** (AUDIO_DESIGN.md 3.5). One SDL3 audio stream, 48 kHz S16 stereo, on the default playback device
(`SDL_OpenAudioDeviceStream` with a pull callback), the device period asked through `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES`
as 480 frames (Normal) or 240 (Audio latency Low, `audio_latency=low`/`RC_AUDIO_LATENCY=low`; a change in the menu
reopens the device). The callback renders what the device asks for plus a lead, so a lead's worth stays queued: the
lead is the period asked (10 or 5 ms), at most the device's period. Here (WASAPI shared mode, a USB S/PDIF adapter)
the device period is 480 frames either way: Windows rounds 5 ms up; Low then only shortens the lead (5 ms queued
against 10). The render goes in chunks of up to 240 frames; after each chunk `MusicHost` gets voice 23's positions
and runs the stream iterations that are due (its ring refills, the disc cache copies).
- *Lock misses.* The callback tries the audio lock for a quarter period. Without it, it hands the device only what it
  needs beyond what is queued, as a ramp to silence, and the next render fades back in (128 frames); nothing the game
  sent is lost, it plays later. Counted ("lock misses", "missing frames").
- *The bound.* The mixer may run at most 120 ms past its position at the game's last vertical blank (the EE
  scheduler's `vsyncTick`, which only moves when the game runs), so a stalled game does not let its sounds run on; the
  device then gets silence ("frames held by the bound"). In play the mixer is one period plus the lead ahead of what
  is heard, far inside it. Every run holds 9,120-9,600 frames (190-200 ms) at start-up, before the first vertical
  blank (silence anyway), and none after.
- *No device.* The worker thread opens the device (never the window's or the game's thread). Until it is open, when
  it is lost (an `SDL_EVENT_AUDIO_DEVICE_REMOVED` for our logical device, seen by an event watch), or when the
  callback has not run for 250 ms, the worker is the clock: it renders at wall-clock speed and drops the sound
  ("clock frames"), so the game's RPCs never pile up and ENDX/NAX keep moving. A lost device is reopened on the
  default a second later (retried every 2 s if that fails). SDL itself moves a stream opened on the default device to
  a new default; format changes are converted by SDL.

**Stats line** (`PS2X_AUDIO_STATS=1`, every 2 s): frames rendered and handed to the device a second, the queued time,
period and lead, missing frames, lock misses, frames held by the bound, late pulls (a callback more than 2.5 periods
after the one before), clock frames, RPCs a second and their host time, music iterations, the disc cache's hits and
misses, the longest render; then the same counts since start-up ("in all"), device opens and losses.

**Threading points** (for the threading review the design asks for; the top of `audio/native_sound.h` sums them up):
1. Threads. The EE (game) thread: the RPCs. SDL's audio thread (WASAPI): `pull()`, which renders and services the
   music. `NativeSound`'s worker: opening, closing and reopening the device, the latency setting, the clock when no
   device pulls, the stats, the dump's flush. The stream cache's loader (`MusicStreamCache`): disc reads ahead of the
   music. SDL's own threads call the event watch.
2. One lock, the audio lock (`NativeSound::m_lock`, a `std::mutex`), around everything that touches the mixer,
   `SdrdrvHost`, `MusicHost` and the dump file. Held by: the EE thread for a whole RPC (blocking; the longest is a
   VoiceTrans of a sample bank: up to about 1 MB read from IOP RAM and copied into the mixer's queue); the audio
   thread for one pull's render (0.1-0.26 ms longest per stats period seen) with the music's iterations (0.05 ms
   longest); the worker while it is the clock (at most 100 ms of sound at once) and for the dump's flush.
3. The audio thread never waits on the lock longer than a quarter period (try-lock and yield), and never holds it
   while calling SDL (the data is put after unlocking). The worker never holds it while opening or closing the
   device (`SDL_DestroyAudioStream` waits for a running callback, which itself only try-locks: no deadlock).
4. The EE thread holds the lock only inside `rpc()`: no guest code runs and no fiber switch happens there (the
   design's "never across a fiber switch").
5. Ordering. Driver writes are queued as "now"; a read (ENDX, NAX, ATTR, STATX) applies every queued event first
   (`Spu2Mixer::settle`), so a read after a write in the same or a later RPC sees it, as on the IOP. A render applies
   the queued events at its start. The music is polled after each chunk, so a key-on it queued has taken effect before
   its position is read (`MusicHost::poll`'s rule). Each RPC and each music iteration runs whole under the lock, so the
   two drivers' register sequences (transfer address, data port, ATTR) never interleave.
6. What the EE reads is the mixer's state at its rendered position, which is up to a period plus the lead ahead of
   what is heard (and, in time, ahead of the EE's own position: the emulated SPU2 ran on EE cycles). ENDX can report a
   one-shot ended a few ms earlier than on the emulated path; batch 6 measures what that changes.
7. Shared registers. The two drivers share the mixer's registers as they shared the SPU2: core 1's ATTR transfer bits
   are set by a sample-bank DMA (sdrdrv) and by the music's ring load at Start, each clearing them in its own
   "interrupt"; both leave them clear. A music Start between an sdrdrv VoiceTrans and its VoiceTransStatus would rewrite
   ATTR in between; the values written are the same either way. Not seen to matter; the review may want a look.
8. Disc reads on the audio thread. A music read the cache does not hold yet (the first sectors after a track change,
   2-4 per run) reads the ISO there and then, with the audio lock held, and the ISO reader has its own mutex, which the
   game's own loads also take. A read that waits behind a large level load would delay that pull (a device underrun
   SDL does not report). Not seen (0 late pulls, 0 misses in every run); moving the misses off the audio thread (the
   iteration waiting for the loader) is an option.
9. Atomics: the counters (relaxed), the last pull's time, the device id and "lost" flag, the period and lead, the last
   frame handed over (for a miss's ramp). The event watch only sets the "lost" flag and logs.
10. The game's quit ends the process without destructors (as on the emulated path); the device is not closed then.

**Results** (USA, Windows 11, `PS2X_VRR=0 PS2X_VSYNC=off RC_FRESH_CARD=1`, virtual pads, scratch APPDATA and
LOCALAPPDATA, 8-car autopilot races `RC_BOOT_LEVEL=n RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1`, `PS2X_AUDIO_STATS=1`,
`PS2X_AUDIO_DUMP`, `RC_SPEAKER_LOG=1`; each run ended with `quit`):

| run | what | result |
|---|---|---|
| n-boot | boot with the intro, front end, attract demo (122 s) | intro VAGs (LEFT/RIGHT.VAG) and the front-end music play; 0 missing, 0 misses, 0 late |
| n-l1 | level 1 race (100 s) | 0 missing, 0 misses, 0 late |
| n-l18 | level 18 race | 0 / 0 / 0; RPCs 174/s taking 0.37 ms/s |
| n-l5 | level 5 (boats) race | 0 / 0 / 0; RPCs 316/s |
| n-pause | level 1, pause at 50 s, resume at 59 s | music and effects fade out and stay silent in the pause, then come back; 0 / 0 / 0 |
| n-split | two-player split screen, level 1 | 0 / 0 / 0; 462 speaker plays routed to both pads |
| n-dolby | `RC_SOUND_MODE=2`, level 1 | 0 / 0 / 0; side/mid ratio 0.631 against 0.413 in stereo (the rear voices' out-of-phase sound is there) |
| n-low2 | `RC_AUDIO_LATENCY=low`, level 1 (60 s) | period 480 (240 asked), lead 240, 5.00 ms queued; 0 / 0 / 0 |
| n-devtest | `RC_AUDIO_DEVICE_TEST=30`, level 1 | below |
| n-5min | level 1, 330 s of autopilot play, with `RC_AUDIO_TRACE` | 0 missing frames, 0 lock misses, 0 held after start-up, 0 clock frames, 1 late pull (at about 80 s, with a "device 35 changed format" event from Windows for another device in the same 2 s; that period handed 46,677 frames instead of 48,000, nothing the game sent was lost) |
| e-l1, e-l18, e-boot | the same on emu | 0 underruns in the races; e-boot: 960 missing frames (the emulated path's own, at start-up) |
| eu-n-boot, eu-n-l1 | Europe build (`build-eu`), native: boot (60 s) and a level 1 race (90 s) | builds, boots, the three modules on the host; 0 missing, 0 misses, 0 late in both; 102 and 299 speaker plays. The boot's first 31 s are silent: the language screen, silent on emu too (eu-e-boot, same 31 s); then the attract demo, envelope correlation 0.9986 with the emu boot, 2.7 dB median per second (a different demo race) |

Speaker hooks: `RC_SPEAKER_LOG` play lines in every native run (123-462 plays). Every native stats line holds 10.00 ms
queued (5.00 with Low); the longest render 0.11-0.26 ms; music 24-25 iterations a second in races, longest 0.05 ms;
disc cache 2-4 misses per run (each track's first reads).

**EE time per frame** (`RC_AUDIO_TRACE` frame records, 100 s races at 120 game frames a second, the last 90 s):

| race | emu: IOP (SPU2 render) | emu: sound RPCs | native: IOP | native: sound RPCs |
|---|---|---|---|---|
| level 1 | 0.287 ms (0.224) | 0.017 ms | 0.004 ms | 0.004 ms |
| level 18 | 0.307 ms (0.237) | 0.019 ms | 0.006 ms | 0.004 ms |
| level 1, 330 s (n-5min, frame 39,600) | | | 0.005 ms | 0.003 ms |

The RPC time on the emulated path includes the IRX's run in the IOP time. So the EE thread spends about 0.3 ms a frame
(3.6% of the 8.3 ms frame) on sound on the emulated path, and under 0.01 ms on native (the RPCs into the host drivers,
and the IOP interpreter idling with the four other modules). The mixer's render (0.15-0.25 ms per 1/60 s, batch 2)
now runs on SDL's audio thread.

**Native against emulated dumps** (`b5/dumpcmp.py`, a scratch tool for now: 10 ms RMS envelopes aligned by cross-
correlation, then per-second RMS over the overlap, and sample steps over 12,000 as "clicks"; batch 6 builds
`tools/audio_compare.py` and the real study):

| scenario | envelope correlation, lag | per-second RMS difference: median / 90th pct / max | clicks emu / native |
|---|---|---|---|
| level 1 race, 100 s | 0.9994, native 230 ms later | 0.72 / 2.56 / 5.55 dB | 0 / 0 |
| level 18 race, 100 s | 0.9995, 250 ms | 0.64 / 2.17 / 4.02 dB | 56 / 53 |
| boot with the intro, front end, attract demo | 0.9966, 350 ms | 0.33 / 2.86 / 17.1 dB (the last second: the quit) | |

What the numbers say: where the two runs make the same sounds they match closely. The race's countdown (seconds 4-8,
the music and the start) is within 0.05 dB; the boot's intro VAGs (seconds 0-8) within 0.9-3.3 dB (their start
relative to the music differs with the load times) and the front-end music (seconds 25-53) within 0.45 dB. The races
and the attract demo differ by 1-5 dB a second because the races are not the same race (autopilot timing differs from
run to run, as two emulated runs differ). The lag is the dump's start (the device opening at a different moment of
the boot). Not compared sample for sample: the native dump's timeline is the device's, not the EE's.

**Device-change test** (`RC_AUDIO_DEVICE_TEST=30`, level 1 race): at 30 s the device was closed as if removed; the
worker's clock took over (43,454 + 4,638 clock frames, about 1 s; rendered 48,085 and 47,388 frames a second in those
two stats periods, so the game's sound went on unheard), the device was reopened on the default 1.0 s later ("2 device
opens, 1 losses") and played on with 0 missing frames, 0 lock misses, 0 late pulls. The real-device paths (a removal
event for our device, SDL moving a default stream to a new default) were not exercised: that needs the Windows sound
settings or a device unplugged, which this run must not touch. What the code does then: SDL3 moves a stream opened
on the default device to the new default by itself (its format converted); if the device goes away with no default to
move to, the removal event for our logical device marks it lost, the worker's clock runs and a reopen on the default is
tried every 2 s; a device that stops calling back for 250 ms gets the clock too.

**Listening** (the user, by ear): nothing here was listened to. Worth listening for on native: the intro's VAG pair
and the front-end music (should be the same as emu); engine pitch changes and key-ons in races (ENDX timing, item 6);
the pause's fade and the resume; Dolby (mode 2) on a matrix decoder; clicks at loads (the bound's ramp and fade-in);
the latency difference (native about 10 ms queued against the emulated 45-65 ms) against the Steam Controller
speaker, which should now land closer to the speakers.

**Hangs.** None: no Application Hang event (Id 1002) in any run; every run ended at its `quit` within the wait.

**Open questions for the user** (also in AUDIO_DESIGN.md):
1. *Low latency on Windows shared mode.* WASAPI gave a 480-frame period for the 240 asked, so Low cuts only the lead
   (5 ms less queued). A smaller device period needs WASAPI's low-latency shared mode (IAudioClient3) or exclusive
   mode, which SDL3 does not offer through its hint here. Batch 7 measures; the choice may be "Low = 5 ms lead only".
2. *Disc misses on the audio thread* (threading point 8): keep, or make the music iteration wait for the loader.
3. *ENDX/NAX timing* (threading point 6): the reads see the rendered position, ahead of the EE's; batch 6 checks
   whether a voice is freed a frame earlier than on emu, and whether that is audible.
   Batch 6: within one ENDX read of emu, nothing audible found ("Native sound batch 6").
4. *`RC_AUDIO_TRACE` on native* holds RPCs and frame times but not the mixer's writes; batch 6 may want them (the
   mixer could feed the trace's SPU2 hooks with its own sample clock).

### Native sound batch 6 (sameness) (2026-12-08)

AUDIO_DESIGN.md row 6 and 4.1's "whole game, live" row: the native path (`RC_AUDIO=native`) against the emulated
path, from `PS2X_AUDIO_DUMP` files of both. One real difference was found and fixed (a render between the RPCs of
one sound frame, below); the emulated path is unchanged. Nothing here was listened to: the last row of 4.1 (ears) is
the user's.

The PC shut down during the batch (2026-12-08, about 01:10). Nothing was lost but running comparisons: both builds
were checked again afterwards (no work to do), the comparisons re-run, and the Europe race run a second time.

**The tool.** `tools/audio_compare.py EMU.wav NATIVE.wav [--floor X.wav Y.wav]... [-v] [--from S] [--len S]`
(pure Python 3.12+, no numpy on this machine; 40-80 s per 100 s pair). What it does:

- reads both dumps (a zeroed header after a `quit` is fine: 48 kHz stereo S16 from byte 44);
- finds the overall lag from 10 ms log envelopes, then per 1 s window the lag again, within `--drift` (300 ms) of the
  overall one and leaning to the previous window's, so the two runs may drift apart; the lag is refined on the
  waveform (within 15 ms), and a window whose waveform correlation is at least `--same` (0.9) counts as "the same
  samples";
- per window: the RMS difference in dB; the difference per octave band (16k, 8k, 4k, 2k, 1k, 500, 250, 125, 63, under
  47 Hz, from a half-band filter pyramid; the bands from 1 kHz down measured at twice their rate so a band's edge does
  not depend on the alignment) and of the side signal `L-R` (the stereo picture, and what a Dolby decoder sends to
  the rear); windows silent in both (`--silence`, -70 dBFS) are counted and left out; a window silent in one file
  only is an "edge" unless the sound starts within 20 ms of the same place;
- clicks on both files: sample steps over `--step` (12,000, as batch 5 counted them) and "isolated clicks" (a step
  over `--click` 4,000 that is 8 times the RMS of the steps in the 5 ms around it), merged per 10 ms; "extra" is the
  native count less the emulated one;
- a PASS/FAIL table against 4.1's limits (`--rms-limit` 0.5 dB a second, `--band-limit` 1 dB a band), for all windows
  and for the same-sample windows alone; with `--floor` pairs (two runs of one path) a second verdict "inside the
  floor": median, 90th percentile and bias of the differences no larger than the floor pairs' plus a margin (0.25,
  0.5 and 0.25 dB), band biases within the floor's largest plus 0.5 dB, no more edges or clicks than the floor's
  spread.

Checked on itself: a dump against the same dump delayed by 15,629 frames gives RMS 0.00 dB and bands within 0.08 dB,
PASS on the written limits. Tool faults met on the way and fixed: a critically sampled lowest band (2 dB on identical
samples), 10 ms block edges in the band energies (running sums now), a waveform search too narrow to find a lag the
envelope had put 11 ms off.

**Why a live pair is never "the same" as written.** The runs are `RC_BOOT_LEVEL=n RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1`
races (and virtual-pad scripts for the rest), `PS2X_VRR=0 PS2X_VSYNC=off`, scratch settings. Two runs of *one* path
are not the same race: the AI is seeded from the timer (`decomp/src/ai.cpp`, `srand(tickTime)`) and the autopilot
meets other cars, so collisions, skids, weapons and the engine's load differ from second 8 on. Two emulated level 1
runs differ by 0.64-0.86 dB a second at the median and 2.4 dB at the 90th percentile, so 4.1's 0.5 dB cannot be met
by any second run, emulated or native. The row is therefore judged in two parts:

1. the written limits on the windows where both runs make the same samples (the intro, music alone, the countdown);
2. everywhere else, emu-against-native beside emu-against-emu and native-against-native (the floor): three runs a
   path for the races, two for the rest, every pair compared.

**Results** (USA, `build-decomp`; RMS and bands as median / 90th percentile of the per-second differences in dB,
ranges over the pairs; "bias" is the mean signed difference, native less emu; runs made before the fix below, whose
re-runs follow):

| scenario | runs emu + native | emu vs emu (floor) | native vs native | emu vs native | same-sample windows, emu vs native (same path) | steps over 12,000 / isolated clicks | verdict |
|---|---|---|---|---|---|---|---|
| boot with the intro, front end, attract demo (113 s) | 2 + 2 | RMS 0.01 / 4.55; bands 0.02 / 5.79 | RMS 0.00 / 3.24; bands 0.01 / 4.65 | RMS 0.01 / 2.13-3.77, bias -0.04; bands 0.02-0.03 / 2.10-5.13 | 232 windows: RMS max 0.17, worst band 90% 0.35, max 0.76 (115: 0.07, 0.32, 0.76) | emu 0, native 0 / emu 2-3, native 2 | written limits PASS on the same-sample windows; the rest (the attract demo, a different race each run) inside the floor |
| front-end walk, 12 music channel switches (116 s) | 2 + 2 | RMS 0.05 / 0.24; bands 0.03 / 0.40 | RMS 0.02 / 0.51; bands 0.01 / 0.26 | RMS 0.05-0.06 / 0.40-0.51, bias +0.03; bands 0.03-0.04 / 0.36-0.52 | 145 windows: RMS max 0.45, worst band 90% 1.10, max 2.15 (116: 0.68, 0.97, 4.50) | 0, 0 / emu 4-5, native 4 | RMS within 0.5 dB in 400 of 440 windows (floor 106 of 110), bands within 1 dB in 4,656 of 4,826 (1,177 of 1,206): inside the floor |
| level 1 race (100 s) | 3 + 3 | RMS 0.64-0.86 / 2.40-2.48; bands 0.73-0.76 / 3.24-3.39; bias to 0.42 | RMS 0.87-1.00 / 2.46-2.92; bias to 0.74 | RMS 0.60-1.15 / 2.36-3.02, bias +0.06; bands 0.60-0.96 / 3.27-4.06 | 9 windows (the countdown): RMS max 0.08, worst band 1.13 (13: 0.08, 1.39) | 0, 0 / emu 5, 7, 23; native 4, 6, 43 | inside the floor |
| level 4 race | 3 + 3 | RMS 0.68-1.05 / 2.34-2.61; bands 0.60-0.80 / 3.20-3.60; bias to 0.29 | RMS 0.60-0.67 / 1.90-2.43; bias to 0.15 | RMS 0.57-0.95 / 2.09-3.01, bias -0.05; bands 0.54-0.74 / 2.83-3.91 | 10 windows: RMS max 0.28, worst band 1.87 (13: 0.20, 2.50) | 0, 0 / emu 0-1, native 0-3 | inside the floor |
| level 18 race | 3 + 3 | RMS 0.49-0.88 / 1.63-3.16; bands 0.40-0.56 / 2.07-3.41; bias to 0.66 | RMS 0.48-0.63 / 2.10-2.51; bias to 0.32 | RMS 0.31-0.87 / 1.53-3.00, bias +0.14; bands 0.34-0.52 / 1.67-3.40 | 11 windows: RMS max 0.47, worst band 2.25 (6: 0.60, 1.04) | emu 34, 37, 39; native 36, 42, 42 / emu 2-4, native 1-7 | inside the floor (the steps are the level's own sounds, on both paths) |
| split screen, level 1 | 3 + 3 | RMS 0.57-0.80 / 2.04-2.68; bands 0.68-0.78 / 2.50-3.06; bias to 0.53 | RMS 0.96-1.60 / 2.34-3.30; bias to 1.42 | RMS 0.48-1.37 / 1.24-3.34, bias +0.20; bands 0.64-1.21 / 2.07-3.64 | none (no window alike enough, on either path) | emu 0-1, native 0 / emu 5-6, native 4-8 | inside the floor |
| pause and resume, level 1 (78 s) | 2 + 2 | RMS 0.69 / 2.59; bands 0.64 / 3.26; bias 0.43 | RMS 0.72 / 1.70; bias 0.29 | RMS 0.38-0.68 / 1.49-2.38, bias -0.12; bands 0.55-0.67 / 2.60-3.77 | 4 windows: RMS max 0.06, worst band 0.98 (6: 0.05, 1.05) | 0, 0 / emu 5, 19; native 3, 5 | inside the floor; 12 silent windows in every pair, the fade and the resume within one 20 ms step of each other |
| Dolby Surround race, level 1 (`RC_SOUND_MODE=2`) | 3 + 3 | RMS 0.83-1.14 / 2.58-3.45; bands 0.89-1.13 / 3.64-4.40; bias to 0.70; `L-R` bias to 1.39 | RMS 0.92-1.03 / 2.25-3.46; bias to 0.88; `L-R` to 1.75 | RMS 0.72-1.50 / 2.44-3.53, bias -0.31; bands 0.75-1.21 / 3.73-5.00; `L-R` bias -0.72 (pairs -2.55 to +0.60) | 7 windows: RMS max 0.19, worst band 0.88 (16: 0.13, 0.68) | 0, 0 / emu 1, 2, 19; native 2, 3 | inside the floor |

How to read it:

- **Where the samples are the same, the written limits hold.** The intro's two VAGs and the front-end music of the
  boot: waveform correlation 1.000, RMS within 0.17 dB, bands within 0.76 dB (and the batch 5 boot dumps over their
  first 54 s: RMS 0.00 dB, bands 0.01 dB, a strict PASS of the whole stretch). The countdown of every race: RMS within
  0.08-0.47 dB. The few band values over 1 dB there are in the lowest bands of windows where a sound effect starts
  inside the music, and two runs of one path show the same or more.
- **Everywhere else native differs from emu as much as emu differs from emu.** In no scenario is the emu-native
  median, 90th percentile or bias outside what the same-path pairs show; the signed band differences average under
  0.5 dB in the races (level 1: +0.20 at most, level 4: -0.35, level 18: +0.39) against same-path band biases of
  1.3-1.5 dB between single runs. A single race's level depends on its content: one emulated Dolby run is 0.7 dB
  louder than the two others over 100 s.
- **Per-pair verdicts** (the tool's `--floor` rule on one pair) pass in 3-6 of 9 pairs per race; the failing pairs
  are those with a run at the edge of its own path's spread (the same rule fails native-against-native and
  emu-against-emu pairs alike), which is why the table pools the pairs.
- **Clicks.** No scenario has extra steps. The isolated clicks come in trains during single races, on both paths
  (level 1: emu 23 in one run at 44-50 s, native 43 in one run at 84-87 s; the others 4-7): one looped effect with
  sharp peaks that is in some races and not in others (traced below). Level 18's 34-42 steps a run are in every run
  of both paths.
- **Front-end music, left and right.** In the walk the right channel matches with correlation 1.0000 in every pair
  and the left with 0.982-0.998 in every pair, emu against emu included: something run-dependent sits in the left
  channel on both paths. The music's alignment can differ by one sample between the channels from run to run, on emu
  as well. `sw.py` (scratch; fixed lag, 20 ms windows): emu-native 2,552 of 5,455 windows the same samples and 58.0 s
  "other" in 139 stretches, emu-emu 2,735 and 54.3 s in 166.
- **Native statistics.** Every native run of the batch (38 on USA, 2 on Europe): 0 missing frames, 0 lock misses,
  0 late pulls, one device open, 7,680-11,040 frames held by the bound during start-up only; no hang, every run
  ended at its `quit`.

**The open items.**

| item | measurable in the traces or dumps? | audible? |
|---|---|---|
| ENDX/NAX voice-free timing (the answers come from the mixer's rendered position) | Yes, small. From `RC_AUDIO_TRACE` (frames from a key-on to the first ENDX read that shows the voice, per sample address and pitch; `endx.py`, scratch): races pooled (16 traces, 70 classes) native frees a voice 0.32 frames later on average (a frame is 1/120 s; per-class median +0.41); the walk, the same sounds on both paths (20 classes of fixed length, 166 plays each): 0.13 frames earlier, single classes -1.0 to +2.0; the boot 0.15 earlier. Always within one ENDX read (2 frames, 16.7 ms). | No consequence found: the same key-on counts, no extra voice steals, nothing in the dumps |
| music: split IRQ pairs (the emulated SPU2 makes the IRX run extra iterations) | No: the extra iterations write nothing; windows of music alone are the same samples (correlation 1.000) | No |
| music: an RPC inside an IRX iteration (a channel switch landing mid-iteration) | Not as a path difference: at a switch the two runs differ for up to 50 ms (old against new channel), and two emulated runs differ by as much (the "other" stretches above) | Not as a difference between the paths |
| music: play position | No (log-only on both paths) | No |

**The fix: a render no longer falls between the RPCs of one sound frame.** The game sends a sound frame's RPCs back to
back (the batch, key-ons, and for a Dolby pair `startPartner`'s GetAddr NAX, SSA, two volumes, KON, LSAX and pitch).
On the emulated path they all land within one output sample. On native the SDL thread's pull could take the lock
between two of them and render 10 ms, so the two parts took effect 10 ms apart; for a Dolby pair the new voice then
started 10 ms behind the place read for it, which shifts the front/rear phase the decoder works from. Counted with
new counters and `RC_AUDIO_BURST_WAIT=0` (the old behaviour): a 100 s Dolby race had 16 bursts cut, one of them a
pair start; a stereo level 1 race 4 (harmless there: the key-on follows the batch's volumes). Now `NativeSound::pull`
(audio/native_sound.cpp) takes the lock only when no RPC ended in the last 0.2 ms (`kBurstGapNs`), still inside the
quarter-period deadline it already had for the lock, after which a free lock is taken whatever the game sends;
`NativeSound::rpc` stamps each RPC's end and counts a burst that a render did cut. The stats line gained "bursts
cut" and "pulls waited for a burst", the totals "bursts cut (Dolby pair starts)" and "burst waits". After the fix,
17 runs (15 USA, 2 Europe): 0 bursts cut, 0 pair starts cut, 74-162 pulls waited a run (about 1.5% of the pulls,
each inside the 2.5 ms deadline), and still 0 missing frames, 0 lock misses, 0 late pulls. The emulated path does not
run this code.

**Re-runs after the fix** (native runs `n4` and later against the same emulated runs; the same columns):

| scenario | runs emu + native | emu vs native after the fix | same-sample windows | isolated clicks, native | verdict |
|---|---|---|---|---|---|
| boot | 2 + 1 | RMS 0.01 / 1.03-4.74; bands 0.02-0.03 / 2.77-4.37 | 116 windows: RMS max 0.14, worst band 90% 0.35, max 0.76 | 3 | as before |
| front-end walk | 2 + 1 | RMS 0.03-0.07 / 0.40-0.42, bias +0.03; bands 0.03-0.04 / 0.33-0.45 | 78 windows: RMS max 0.42, worst band 90% 1.04 | 3 | inside the floor |
| level 1 | 3 + 1 | RMS 0.70-1.00 / 2.05-2.89, bias +0.12; bands 0.72-0.90 / 2.86-3.73 | 3: RMS max 0.15, worst band 0.65 | 8 | inside the floor |
| level 4 | 3 + 2 | RMS 0.45-0.76 / 1.65-2.26, bias -0.16; bands 0.57-0.75 / 2.73-3.18 | 7: RMS max 0.28, worst band 1.81 | 0 | inside the floor |
| level 18 | 3 + 1 | RMS 0.34-0.72 / 1.50-3.04, bias +0.09; bands 0.34-0.49 / 1.81-3.20 | 4: RMS max 0.63, worst band 2.04 | 2 (steps 38) | inside the floor |
| split screen | 3 + 2 | RMS 0.61-1.24 / 1.53-3.16, bias +0.77; bands 0.64-1.01 / 2.14-3.38 | none | 3, 48 | level bias outside these three emulated runs' spread; settled by more runs, below |
| pause and resume | 2 + 3 | RMS 0.51-0.67 / 1.62-2.39, bias -0.20; bands 0.54-0.72 / 2.35-3.41 | 6: RMS max 0.05, worst band 1.06 | 5, 5, 148 (one step) | inside the floor; the clicks below |
| Dolby Surround | 3 + 2 | RMS 0.61-1.17 / 2.42-3.43, bias -0.11; bands 0.74-1.23 / 3.18-4.43; `L-R` bias +0.20 | 5: RMS max 0.09, worst band 1.16 | 1, 3 | inside the floor |

**Each run's own level** (RMS from second 10 to second 98 of the dump, dBFS; every run of the batch but the two with
the wait off), the plainest test for a constant level difference:

| scenario | emu runs: mean (spread) | native runs: mean (spread) | native less emu |
|---|---|---|---|
| level 1 | 3: -17.82 (0.54) | 4: -17.75 (0.84) | +0.07 dB |
| level 4 | 3: -17.85 (0.29) | 5: -17.97 (0.46) | -0.11 dB |
| level 18 | 3: -18.03 (0.65) | 4: -17.91 (0.43) | +0.13 dB |
| split screen | 6: -14.98 (1.67) | 7: -15.19 (1.55) | -0.21 dB |
| pause and resume | 2: -18.49 (0.47) | 5: -18.67 (0.26) | -0.19 dB |
| Dolby Surround | 3: -16.83 (0.73) | 5: -17.13 (1.02) | -0.30 dB |
| front-end walk | 2: -18.55 (0.00) | 3: -18.50 (0.12) | +0.05 dB |
| boot (mostly the attract demo) | 2: -19.22 (1.01) | 3: -19.70 (0.83) | -0.48 dB |

No scenario's difference of means is outside either path's own spread, and the signs are mixed. Split screen is the
row that needed it: its two first re-runs were both among the louder runs (+0.77 dB against the three emulated runs),
so three more emulated and two more native runs were made; the emulated runs then span -15.75 to -14.07 and the
native ones -16.13 to -14.58.

**The click trains are one looped effect, on both paths.** `who2.py` (scratch) maps the isolated clicks to the
traces' key-ons: they fall inside the plays of one looped sample (sound RAM address 0x5a590), which sounds for a few
seconds up to half a minute in some races and not at all in others. Its peaks sit near the detector's 4,000
threshold, so a play counts 0 to 11 clicks a second depending on how loud it is. Emulated: 16 clicks in an 11.1 s
play (`l1-e1`), 14 in 8.9 s (`pause-e1`), 16 in 7.6 s (`dolby-e1`), 57 in 12.4 s (`split-e6`), none in a 5.8 s play
(`split-e4`). Native: 143 in 12.7 s (`pause-n4`), 39 in 14.3 s (`l1-n2`), 44 in 26.2 s (`split-n5`), 5 in 14.6 s
(`split-n2`), none in 12.6 s (`l1-n1`); Europe 132 in 51 s (`eul1-n2`). Plays of two seconds or more: 7 in 20
emulated race runs, 12 in 32 native ones. The peaks are 5-sample bumps of the waveform, not breaks, and every one of
these runs has 0 missing frames. So no extra clicks from the path; `pause-n4`'s single step over 12,000 (at 48.0 s)
is inside that play too.

**Europe** (`build-eu`, built last, with the fix): a native level 1 race, 103 s, run twice (once before the shutdown,
once after): "sound engine: native", LIBSD, SDRDRV and MUSICIRX loaded as host modules and not run, 0 missing frames,
0 lock misses, 0 late pulls, 0 bursts cut, 154 and 135 pulls waited, 329 and 375 speaker lines. The first run's dump
against batch 5's Europe native race is a different race as usual (RMS median 0.90 dB), the countdown the same
samples (RMS within 0.26 dB). No emulated Europe run was made, so Europe has no emu-against-native figure here.

**Left for the user's ears** (4.1's last row; nothing was listened to):

- A/B `RC_AUDIO=emu` and `native` on the intro and the front-end music: the dumps say the same samples.
- Races: engine pitch changes, key-ons and skids. The numbers say native is inside the run-to-run spread; a constant
  small colour or level difference under about 0.3 dB would not show against that spread.
- Dolby Surround on a matrix decoder: the pair fix is by counters and reading, not by a decoder. The `L-R` level
  varies by 1.4-1.8 dB between runs of one path, so the dumps cannot settle a small rear-level difference.
- The pause's fade and the resume; clicks at loads; the lower latency.
- The looped effect behind the click trains: `pause-n4` (native, 34-48 s) beside `split-e6` and `l1-e1` (emulated,
  44-50 s). The counts say the same sound on both paths; whether it sounds equally harsh is for ears.

Dumps (scratch, `b6\<scenario>-<e|n><k>\dump.wav`, each with `t.rcat` and `session.log`): emu `e1`-`e3`, native
before the fix `n1`-`n3`, after it `n4`-`n7`, wait off `n9`, Europe `eul1-n1` and `eul1-n2`. The matrices are `cmp-<scenario>.txt`
(one line a pair) and `cmp-<scenario>-<a>-<b>.txt` (per window).

### Native sound batch 7 (latency) (2026-12-08)

AUDIO_DESIGN.md row 7 and section 4.2: how long a sound takes from the game's call to the output device, on the
emulated path (Normal and Low) and on the native path (10 ms and 5 ms), measured the same way on both. The default
engine is still `emu` (batch 8 changes it). Nothing here was listened to.

**In short.** To the point where Windows hands the mix to the device: emulated Normal 106-127 ms and growing during a
run, emulated Low 80-94 ms, native Normal 35 or 45 ms (median; which of the two is settled when the device opens),
native Low 30 or 40 ms. Native has no misses and no late pulls in 5-minute races at either setting. Decision 9
stands, with one correction: on this machine "5 ms" is a 5 ms lead, not a 5 ms device period, so Low gains 5 ms.
Also found: native plays 3.25 dB louder than the emulated path (raylib's pan law, below).

**The mark** (`RC_AUDIO_MARK=<every>[,<first>[,<count>]]`, `decomp/rc_audio_mark.*`, hooked at the start and end of
`SfxDoSfx` and in `MusicRPC`; nothing runs unless the variable is set). A sound of our own, so its first sample is
known: PS-ADPCM, 8 blocks (128 bytes), a 1 kHz square at 48 kHz, 4.7 ms, non-zero from sample 0, sent once to sound
RAM 0x4800 (below the game's first sample at 0x5000) with the game's own calls (`sceSdTransToIOP`, VoiceTrans). Every
`<every>` sound frames from frame `<first>` (default 600) it is keyed on on voice 46 (core 1 voice 22: the last voice
the game's allocator would hand out; a mark is skipped if the game holds it): start address, pitch 0x1000, both
volumes, then the key-on RPC. Logged: `[mark] n=<k> frame=<f> qpc=<before the key-on RPC> done=<after it>
freq=<ticks a second>` (QueryPerformanceCounter). By default the marks are alone: the effects' master volume is held
at 0 and the music's volume command is sent as 0, so every sound RPC of the race is still made and the mixer still
runs every voice (`RC_AUDIO_MARK_SOLO=0` leaves the game's sound on; `RC_AUDIO_MARK_VOL`, default 1024: a peak of
-25.3 dBFS in the mixer's output).

Each path then logs where the mark's first sample got to:

- native (`NativeSound::armMark`, `audio/native_sound.cpp`): the mixer's taps are on in mark runs; the render that
  finds the mark voice's first non-zero sample notes its frame, and the pull logs, after `SDL_PutAudioStreamData`,
  `[mark] n=<k> native-handover qpc=... offset=<frame in what was put> frames=<put> queued=<SDL's queue before>
  asked=<what the device wants now> period= lead= pull_us=`;
- emulated (`PS2AudioBackend::armMark`, the runtime's `ps2_audio.cpp`; "Local changes to the runtime"): `[mark] n=<k>
  emu-ring ...` when `submitPcm` gets the first non-zero sample from the SPU2 (with what the ring holds ahead of it),
  and `[mark] n=<k> emu-out ...` when the stream's callback takes it out of the ring. These two need the marks alone.

**The recorder** (`tools/audio_latency/audio_latency.cpp`, target `audio_latency`, built as
`build-decomp/audio_latency.exe`, static, Windows only; usage in `docs/TESTING.md`). `record` opens the default
playback device's mix as a WASAPI loopback capture in shared mode (it only listens: no device, volume or mode is
touched, nothing is played) and writes the first two channels as float WAV plus an index of every capture packet with
the QPC time WASAPI gives its first frame. `analyze` reads the `[mark]` lines of the session log, and for each mark
looks from 5 ms before the call for the first sample over a quarter of the peak in the 400 ms after it (the mark's
first sample is at full level, so this is its first or second sample); a mark whose 20 ms before the call are not
quiet is left out. It prints median, 90th percentile, largest and smallest for the whole delay and for each stage,
and a CSV per mark. What is after the endpoint buffer (driver, DAC, here a USB S/PDIF adapter) is the same for both
paths and is not measured. Accuracy: packet times are within 0.02 ms of the device's clock at the median and 0.8 ms
at the 99th percentile; a stage that is constant by construction (native handover to onset) measures as constant
within +-0.9 ms in every run. All 2,334 marks of the batch were found; none was left out.

**The runs.** USA, `build-decomp`, `PS2X_VRR=0 PS2X_VSYNC=off`, scratch settings, virtual pads, a level 1 autopilot
race with 8 cars (`RC_BOOT_LEVEL=1 RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1`), `RC_AUDIO_MARK=31,900` (a mark every 0.517 s,
155 marks in a 100 s run) and `31,600` for the short runs (45 marks in 40 s), `RC_AUDIO=emu|native`,
`RC_AUDIO_LATENCY=normal|low`. Windows 11, WASAPI shared mode, device period 10 ms (the device's minimum is 3 ms),
48 kHz.

**The table: mark call to loopback onset, ms.**

| path | setting | run | marks | median | 90th pct | max | min |
|---|---|---|---|---|---|---|---|
| emulated | Normal | m-en1 | 155 | 121.4 | 125.6 | 127.2 | 115.3 |
| emulated | Normal | m-en2 | 155 | 112.8 | 117.4 | 119.3 | 105.5 |
| emulated | Normal | 4 runs pooled (2 of 100 s, 2 of 40 s) | 400 | 115.7 | 124.3 | 127.2 | 105.5 |
| emulated | Low | m-el1 | 155 | 85.8 | 90.8 | 92.9 | 79.7 |
| emulated | Low | m-el2 | 155 | 86.1 | 90.4 | 92.5 | 80.2 |
| emulated | Low | 4 runs pooled | 400 | 86.1 | 90.8 | 94.3 | 79.7 |
| native | Normal (10 ms) | m-nn2 (short state) | 155 | 35.2 | 38.9 | 40.5 | 29.9 |
| native | Normal (10 ms) | m-nn1 (long state) | 155 | 44.9 | 49.1 | 50.3 | 39.3 |
| native | Normal (10 ms) | 3 runs in the short state | 258 | 35.0 | 38.8 | 40.5 | 29.9 |
| native | Normal (10 ms) | 6 runs in the long state | 380 | 45.0 | 49.0 | 50.4 | 39.3 |
| native | Low (5 ms) | m-nl1 (short state) | 155 | 30.1 | 34.0 | 35.6 | 25.1 |
| native | Low (5 ms) | m-nl2 (long state) | 155 | 40.6 | 44.4 | 45.4 | 34.6 |
| native | Low (5 ms) | 4 runs in the short state | 290 | 30.0 | 34.0 | 35.6 | 24.8 |
| native | Low (5 ms) | 4 runs in the long state | 290 | 40.7 | 44.2 | 45.5 | 34.3 |

Native against emulated: 70-80 ms less than Normal, 45-55 ms less than Low. The spread inside a run is 10 ms on
native (the wait for the next pull) against 12-14 ms on the emulated path, whose queue also moves from run to run.

**Where the time goes** (medians, with the range in brackets):

| stage | emulated Normal | emulated Low | native Normal | native Low |
|---|---|---|---|---|
| the key-on RPC | 0.004 | 0.004 | 0.001 | 0.001 |
| call to the first sample existing | 7.2 (0.6-17.9): the SPU2's 512-frame chunk, on the EE's clock | the same | 5.3 (0.3-10.7): the next pull, a device period apart | the same |
| queued by the game's side | 52.6 (35.8-71.7): the ring, measured from in to out | 23.0 (8.0-40.1) | 10.0, always: the lead in SDL's queue | 5.0, always |
| after that, to the loopback | 55.1 (49.5-60.6): raylib/miniaudio's stream and Windows | the same | 19.8 or 29.8 (+-0.9): SDL's WASAPI buffer and Windows | the same |

- **The two native states.** From the handover to SDL to the loopback is the same for every mark of a run (within the
  recorder's 0.9 ms) but one of two values, 10 ms apart, from run to run: 29.8 or 39.8 ms at Normal, 24.8 or 34.8 at
  Low. In 20 native runs the short state came 7 times and the long one 13 (USA Normal 3 and 7, Low 4 and 4; the two
  Europe runs both long); it never changed inside a run, the 100 s ones included. The emulated path's last stage is 55.1 ms in all eight of its runs,
  so the step is not the recorder's. It is one device period, decided when the device is opened. A reading, not
  checked against SDL's source (not on this machine): SDL's WASAPI thread writes a period whenever the buffer holds
  a period or less, so the stream can settle with one or two periods in the device's buffer depending on how its
  first writes fall against the Windows mixer's clock. Nothing in `NativeSound` chooses it and SDL does not show the
  buffer's fill, so the game cannot see which state it is in.
- **Low is 5 ms, not a period.** WASAPI shared mode gives a 480-frame period for the 240 asked (as batch 5 saw), so
  Low only halves the lead: exactly 5 ms less, in either state. The start-up state (10 ms) outweighs the setting: a
  Low run in the long state (40.7 ms) is slower than a Normal run in the short one (35.0).
- **The emulated path grows.** Its ring fills during a run at Normal (the SPU2 runs on the EE's cycle count, the
  device on its own clock): `PS2X_AUDIO_STATS` shows 45-61 ms queued in the first 20 s of a 5-minute race and 95-106 ms
  at its end (median 79), so its Normal delay after five minutes is about 40 ms more than the table's. Low trims at
  4096 samples (2,176 frames dropped in 5 minutes, 4 underruns against Normal's 2) and
  stays at 15-40 ms queued.
- **Against the design's estimates** (section 2): emulated Normal 70-110 ms estimated, 106-127 measured; Low 45-80
  estimated, 80-94 measured; the stream and Windows part was put at 20-51 ms and is 55. Native was hoped to be 25-30
  ms at 10 ms periods and 15-20 at 5 ms; it is 35 or 45, and 30 or 40. The estimates were to the speaker and these
  are to the loopback, so the gap is a little larger than it looks.

**Found on the way: the emulated path plays 3.25 dB quieter than native.** The same mark is the same samples in
both paths' `PS2X_AUDIO_DUMP` (peak 1,786 of 32,768 in `d-emu.wav` and `d-native.wav`, the same values sample for
sample), but in the loopback it peaks at 0.0375 on the emulated path and 0.0545 on native: a factor of 0.6875, the
same waveform otherwise. It is raylib's stream mixer: a stereo stream's default pan of 0.5 goes through its pan law
`0.5 * x * (3 - x * x)`, which is 0.6875 at the centre (`raudio.c`, `MixAudioFrames`). So 0.3 and `RC_AUDIO=emu`
play everything at 0.6875 of the SPU2's level, and native plays it at 1.0: native is 3.25 dB louder at the same
Windows volume. Batch 6 could not see this (it compared the dumps, which are taken before the output). Not changed
here. For batch 8 and the user: either native takes the same factor (`SDL_SetAudioStreamGain(stream, 0.6875f)`, one
line in `NativeSound::openDevice`, "sounds as today"), or the louder level is kept on purpose; an A/B by ear before
that is decided compares a louder path with a quieter one, and louder tends to be heard as better.

**5-minute races** (level 1, 332 s, the game's sound on, no marks, `PS2X_AUDIO_STATS=1`, `RC_AUDIO_TRACE`):

| run | missing frames | lock misses | late pulls | held by the bound | clock frames | bursts cut | pulls waited | longest render | device opens |
|---|---|---|---|---|---|---|---|---|---|
| native Normal (period 480, lead 480, 10.00 ms queued) | 0 | 0 | 0 | 9,600 at start-up only | 0 | 0 | 316 | 0.28 ms | 1 |
| native Low (period 480, lead 240, 5.00 ms queued) | 0 | 0 | 0 | 9,360 at start-up only | 0 | 0 | 405 | 0.33 ms | 1 |
| emulated Normal | 6,048 (start-up) | 2 underruns (start-up) | | | | | | | |
| emulated Low | 6,048 (start-up) | 4 underruns, 2,176 frames dropped by the trim | | | | | | | |

The same in the 20 native mark runs of the batch (18 USA, 2 Europe): 0 missing frames, 0 lock misses, 0 late pulls,
0 bursts cut, one device open each. So 5 ms shows no misses and no crackle risk in these runs. What Low gives up is
the margin: at Normal the lead is a whole period, so one missed lock is covered by what is queued; at Low a miss
leaves 5 ms of ramped silence. None has happened yet in any native run of batches 5 to 7 at either setting.

**EE thread, sound work per game frame** (the traces' frame records, whole run; batch 5's figures in brackets):

| race | emulated: IOP, of it SPU2 render | emulated: sound RPCs | native: IOP | native: sound RPCs |
|---|---|---|---|---|
| level 1, 332 s (this batch) | 0.244 ms, 0.185 | 0.015 ms | 0.003 ms | 0.003 ms |
| level 1, 100 s (batch 6's traces `l1-e1`, `l1-e2`, `l1-n4`) | 0.291 and 0.296 ms, 0.225 and 0.229 (0.287, 0.224) | 0.020 ms (0.017) | 0.006 ms (0.004) | 0.005 ms (0.004) |
| level 18, 100 s (batch 6's `l18-e1`, `l18-n4`) | 0.315 ms, 0.241 (0.307, 0.237) | 0.020 ms (0.019) | 0.008 ms (0.006) | 0.006 ms (0.004) |

Batch 5's figures hold: about 0.25-0.3 ms of every 8.3-8.5 ms frame on the emulated path (2.9-3.4%), under 0.01 ms
on native, at Normal and Low alike. The emulated path's longest frame holds 104-113 ms of IOP time (a load);
native's longest is 0.6-1.0 ms.

**The period choice (decision 9).** Confirmed as it was built in batch 5, with its meaning made exact:

- Normal (the default) is the 10 ms period with a 10 ms lead; Low is the same 10 ms period with a 5 ms lead.
  `audio_latency=low`, `RC_AUDIO_LATENCY` and the Audio latency row keep their meaning ("less delay, less margin");
  no code changed for it.
- A true 5 ms period is not to be had through SDL in shared mode on this machine. The device reports a 3 ms
  minimum, which Windows gives only to an `IAudioClient3` low-latency stream (or exclusive mode, which must not be
  used: it takes the device from other programs). That would mean an output of our own beside SDL's.
- Not recommended: making the 5 ms lead the default. It is clean here, but it buys 5 ms and gives up the one-miss
  cover, and this is one machine.
- The larger gain is the start-up state: 10 ms on six runs in ten, more than the setting. Two ways, neither done
  here (both are design changes, for the user to choose): an own WASAPI output that keeps one period in the device
  buffer (and can ask `IAudioClient3` for a shorter period: about 15-20 ms in all would be in reach); or reopening
  the SDL device until it lands in the short state, which needs a way to see the state from inside the game
  (the stream's position against the clock) and is a workaround, not a fix.
- The menu text for Low (`docs/DISPLAY.md`: "about 21 ms of sound buffered instead of 43") describes the emulated
  path; batch 8 should reword it when native becomes the default (native: 5 ms queued instead of 10).

**Europe** (`build-eu`, built last): one native level 1 race at each setting with the marks (100 s, a mark every 31 sound
frames at 50 a second: 125 marks each). "sound engine: native", period 480 at both, 0 missing frames, 0 lock misses,
0 late pulls, 0 bursts cut, one device open in each.

| setting | marks | median | 90th pct | max | min | call to handover | queued in SDL | handover to loopback |
|---|---|---|---|---|---|---|---|---|
| Normal (10 ms) | 125 | 45.0 | 49.3 | 49.8 | 40.0 | 5.3 | 10.0 | 39.8 (long state) |
| Low (5 ms) | 125 | 40.2 | 43.7 | 44.8 | 34.3 | 5.3 | 5.0 | 34.8 (long state) |

The same as USA in the long state. No emulated Europe run was made.

**For the user's ears and hands** (nothing was listened to):

- Latency, native against emulated: menu move and select sounds against the button press, the start lights'
  beeps against the picture, a wall knock against the rumble. Native should feel tighter by 70-80 ms (Normal) or
  45-55 ms (emulated Low against native Low). The Steam Controller's speaker plays the same sounds with no queue, so
  on native the speakers should now trail it by about a third of what they did.
- Native Normal against native Low: 5 ms, probably not audible. If Low ever crackles (a click at a load, or under
  heavy CPU use by other programs), that is the missing margin: say so, and Normal stays the only native setting.
- From one start of the game to the next the native delay can differ by 10 ms (the two states). Whether that is
  noticeable, for example against the controller's speaker, decides whether the own-output work is worth doing.
- Loudness: native is 3.25 dB louder than the emulated path and 0.3 (above). Turn the volume to match before
  judging one against the other, and say which level native should have.
- A 5-minute race on native at each setting for clicks or drop-outs: the counters say none.

Files (scratch, `b7\`): `mark.sh` (one marked race with the recorder), `series1.sh`, `series3.sh` (the marked runs),
`series2.sh` (the 5-minute races), `rec\<run>.wav|idx|csv|txt` (recordings and per-mark tables), `<run>\session.log`.
Runs: `m-en1/2`, `m-el1/2`, `m-nn1/2`, `m-nl1/2` (100 s), `s-nn1..6`, `s-nl1..6`, `s-en1/2`, `s-el1/2` (40 s),
`t-n10` (a first native trial at the mark's old volume), `r5-normal`, `r5-low`, `e5-normal`, `e5-low` (5 minutes),
`d-emu`, `d-native` (22 s with dumps, for the level check), `eu-nn`, `eu-nl`.

### Native sound batch 8 (release) (2026-12-08)

AUDIO_DESIGN.md row 8, decision 6 and decision 9 (b): the native sound path is the default, at the emulated path's
loudness; the emulated path stays as the reference and the fallback. Also the user's request for this batch: the
Dolby Surround screen is gone from the intro. For players: `docs/AUDIO.md`. Nothing here was listened to.

**Native by default** (`decomp/rc_settings.h`, `.cpp`). `Settings::nativeAudio` starts true; `audio_engine=emu` in
settings.ini and `RC_AUDIO=emu` are the only values that select the emulated path (any other value, and no line at
all, is native; the environment wins, as before). A saved file gets `audio_engine=native`. Nothing else in the switch
changed: with `emu`, `rcInstallNativeAudio` returns at once, the hooks stay null, all seven IRX run, and the output is
the runtime's ring and raylib stream as in 0.3, with its Low setting (`PS2AudioBackend::setLowLatency`). The Audio
latency row and `audio_latency=low` keep one meaning on both paths (less queued): 5 ms instead of 10 on native, about
21 ms instead of 43 in the ring on emu. `RC_AUDIO_SHADOW` and `RC_MUSIC_SHADOW` compare with the IRX, so they now need
`RC_AUDIO=emu` (they log that they are not installed otherwise, as before).

- **A settings file from a development build of batches 5 to 7 holds `audio_engine=emu`**, written as that build's
  default, whenever a setting was saved by it. Such a file keeps selecting the emulated path: the game cannot tell it
  from a choice. Delete the line (or make it `native`) once. No released version wrote the line (0.3 has no
  `audio_engine`), so players' files are not affected.
- The offline oracle links the same overrides; it does not run `applyRcRevengePro` or the settings, so nothing of the
  sound path runs there. Not rebuilt or run in this batch (no `build-oracle` on this machine).

**Loudness: the emulated path's level** (the user's decision: switching the default changes nothing that can be
heard). Batch 7 found native 3.25 dB louder at the device, because the emulated path's raylib stream goes through a
centre pan law of 0.6875. The native output now has that gain:

- *Where.* `SDL_SetAudioStreamGain(stream, 0.6875)` in `NativeSound::openDevice` (`audio/native_sound.cpp`), set on
  each open before the device is resumed; `NativeSoundConfig::outputGain`, `kEmulatedPathGain` (`native_sound.h`).
  The stream, not the mixer's output stage, because: (1) the mixer stays the SPU2's model bit for bit, and
  `PS2X_AUDIO_DUMP` stays the mixer's output at the SPU2's level, as the emulated dump is the SPU2's before raylib's
  pan law, so batch 6's comparisons (`tools/audio_compare.py`, dump against dump) and the mixer replays keep their
  meaning; (2) it is where the emulated path loses the level too (in the output stream, after the ring); (3) SDL
  scales while it converts to the device's format (float in shared mode), where a gain in the mixer's S16 output
  stage would round to 16 bits a second time (a reading of SDL's documentation: its source is not on this machine);
  (4) the fades at gaps and the miss ramps scale with everything else.
- *The Steam Controller speaker* does not pass through any of this: `rc_speaker.cpp` decodes the effects from its own
  copy of the sample data and is told of each play by `SfxPlay`, on the game's side, before the sound RPC is even
  made. It takes nothing from the mixer or the stream, on either path, so its level is as it was.
- *The switch.* `RC_AUDIO_NATIVE_GAIN=<0..4>` for a run (`overrides/rc_audio_native.cpp`): `1.0` is the mixer's own
  level (batch 7's). The `[audio] native output:` line now ends with `gain 0.6875`.
- *The check* (batch 7's `audio_latency` loopback and marks, `b8\mark.sh`, a 40 s level 1 race each, 68 marks, every
  mark found, the peak of each mark in the device's mix):

  | run | engine | mark peak (all 68 the same) | against emulated | call to loopback, median |
  |---|---|---|---|---|
  | g-def | none chosen (no `audio_engine` line, no `RC_AUDIO`): native, gain 0.6875 | 0.03747 (-28.5 dBFS) | 0.000 dB | 35.2 ms (short state) |
  | g-emu | `RC_AUDIO=emu` | 0.03747 | | 111.6 ms |
  | g-one | native, `RC_AUDIO_NATIVE_GAIN=1.0` | 0.05450 (-25.3 dBFS) | +3.254 dB | 44.9 ms (long state) |

  So native and emulated are the same level to the recorder's five digits, and the delay is batch 7's (the gain adds
  none: handover to loopback 29.8 or 39.8 ms as before).

**The Dolby Surround screen** (`decomp/src/backdrop.cpp`, `BackdropDoInitialScreens`). The original shows, after the
Acclaim movie: the Acclaim Studios screen, the Dolby Surround screen and the logo screen, each for up to 300 frames
(Cross or Circle goes to the next, Start or Select skips the rest). The Dolby screen's `showScreen` and its wait are
removed, with nothing in their place; the logo screen follows the Acclaim Studios screen with the same keys. The legal
screen, both movies, LEFT.VAG and RIGHT.VAG are untouched. One function shared by both versions; the picture's file
stays on the disc, unread. The game's Sound Mode option (Mono, Stereo, Dolby Surround) is unchanged. This is an
enhancement: the oracle would now show `BackdropDoInitialScreens` differing from the original by that one screen.
Checked by a screenshot every 1.5 s through the intro (USA native and emu, Europe native): Acclaim movie, Acclaim
Studios screen (about 5 s), logo screen (about 5 s), loading picture, main menu; no Dolby screen.

**Skipping the Acclaim movie** (2026-12-18, a user request; `decomp/src/backdrop.cpp`, `movieKeys`, `stopVAG`). The
original does not read the pad while the opening movie plays; only the still screens after it can be skipped. Now the
still screens' buttons skip it: Cross goes on to the Acclaim Studios screen, Start past all of them to the loading movie. The
pad is read once a vertical blank while the movie plays, the movie is ended as a loading movie is (mpegOnInterruptTERM),
and its sound, two SPU2 voices of BackdropPlayVAG and no part of the movie, is keyed off. Hits from before the movie are
dropped, so a button held since the legal screen does not skip it. Never in the offline oracle. The keys the still screens
look at are 0x03, 0x13, 0x0e and 0x1e: player 1's and player 2's Start and Cross (keys 16 to 31 are pad 2's), not Select and
Circle as the file said; Select and Circle do nothing in the intro, in the original either. Checked in real time with a
window picture every 0.4 s and the sound dump, USA and Europe, Vulkan and OpenGL: Cross and Start in the middle and in the
first half second, held for 3 s (one screen only), held from the legal screen (no skip), player 2's; the sound is silent from
the skip on, the menu music is at its usual level (the sound chip is set up again after the intro); without a press the
same pictures and sound as before to the end.

**Runs** (`PS2X_VRR=0 PS2X_VSYNC=off`, scratch APPDATA and LOCALAPPDATA with a settings file that has no
`audio_engine` line, virtual pads, `RC_FRESH_CARD=1`, `PS2X_AUDIO_STATS=1`, `PS2X_AUDIO_DUMP`, `RC_SPEAKER_LOG=1`;
races are level 1, 8 cars on autopilot, 80 s; "default" means neither `RC_AUDIO` nor `audio_engine` was set; every
run ended at its `quit`, no Application Hang event):

| run | version | engine | what | result |
|---|---|---|---|---|
| intro-d | USA | default: native | boot with the intro to the main menu and the attract demo (76 s) | "sound engine: native", 3 modules on the host, gain 0.6875; 0 missing frames, 0 lock misses, 0 late pulls; the intro as above |
| l1-d | USA | default: native | race | 0 / 0 / 0; 300 speaker plays |
| walk-d | USA | default: native | front end with music: the menus walked for 104 s, the music's channel switches | 0 / 0 / 0; music at every second from 2 s on (per-second RMS 66-77 dB, no silent second) |
| pause-d | USA | default: native | race, pause at 50 s, resume at 60 s | 0 / 0 / 0; the dump is silent from 50 to 59 s and back at 60 |
| split-d-steam | USA | default: native | two-player split screen race, virtual pad type `steam` | 0 / 0 / 0; the speaker check below |
| dolby-d | USA | default: native | race with `RC_SOUND_MODE=2` (Dolby Surround) | 0 / 0 / 0; side/mid ratio 0.654 against 0.427 in stereo (l1-d): the rear voices' out-of-phase sound is there |
| l1-e | USA | `RC_AUDIO=emu` | race | "sound engine: emu", all seven IRX `load-emulated`, 0 `load-host`; 0 missing frames, 0 underruns; 64.7 ms queued |
| l1-e-low | USA | `RC_AUDIO=emu`, `RC_AUDIO_LATENCY=low` | race | 0 missing, 0 underruns, 0 dropped; 31.3 ms queued: the ring's Low setting still acts |
| intro-e | USA | `RC_AUDIO=emu` | boot with the intro (76 s) | 0 missing, 0 underruns; the same intro, no Dolby screen |
| ini-emu | USA | `audio_engine=emu` in settings.ini, no `RC_AUDIO` | race (35 s) | "sound engine: emu", 0 `load-host`, 0 underruns |
| euintro-d | Europe | default: native | boot with the intro, the language screen and the attract demo (101 s) | "sound engine: native", 3 modules on the host, gain 0.6875; 0 / 0 / 0; the intro's sound in the dump's first 9 s; Acclaim movie, Acclaim Studios screen, logo screen, loading picture, language screen: no Dolby screen |
| eul1-d | Europe | default: native | race | 0 / 0 / 0; 292 speaker plays, 88 to port 1 |
| eul1-e | Europe | `RC_AUDIO=emu` | race | "sound engine: emu", all seven IRX `load-emulated`; 0 missing frames, 0 underruns; 66.7 ms queued |

Every native run: 10.00 ms queued, one device open, 9,600-11,040 frames held by the bound at start-up only, 0 clock
frames, 0 bursts cut.

**Speaker hooks** (split-d-steam: `PS2X_SDL_VIRTUAL_PAD_TYPE=steam`, two virtual Steam Controllers, native by
default). Both pads were taken as Steam Controllers (`slot 1: Steam Controller lizard mode off ... 2 feature reports
accepted`). 436 `[speaker] play` lines, 172 of them routed to a pad: 79 to port 1 (78 at player 1's car, its engine),
89 to port 2 (88 at player 2's car, its engine), 4 to both (the race's sounds with no position). The single-player
runs log 256-300 plays, 69-90 to port 1; the emulated ones 311 and 354, 91 to port 1. So the hooks fire on native as
on emu.

**The release build** (`tools\release\build.ps1 -Jobs 6`; `-Jobs` is new, the script ran ninja with its own job
count before). The launcher and both games built in `build-release-win-<launcher|usa|eu>`
(both games compiled in full, 327 steps each), the static-FFmpeg checks passed, and `dist\rc-revenge-pro-windows\`
was made again: `rc-launcher.exe`, `rc_revenge_pro_usa.exe`, `rc_revenge_pro_eu.exe` (41.3 MB each), `SDL3.dll`,
`libz-1.dll`, `libiconv-2.dll`, `libwinpthread-1.dll`, `README.txt` (now naming SDL3.dll), `LICENSE.txt`; and the zip
`dist\RC_Revenge_Pro_Re-Amped-v0.3.0-34-g41946a3-dirty-windows-x86_64.zip` (27.1 MB) with its `.sha256` ("dirty": the
documents were not committed yet). Nothing was published, tagged or uploaded. The release programs themselves were
not run: the launcher adds a Start menu shortcut, which a test must not do. `dist\` is ignored by git.

**For the user's ears** (nothing was listened to):

- Loudness: native against `RC_AUDIO=emu` (or against 0.3) at the same Windows volume should now be the same; the
  menu music is the easiest to compare. `RC_AUDIO_NATIVE_GAIN=1.0` is the louder level batch 7 heard, if wanted back.
- The intro: Acclaim movie with its sound, Acclaim Studios screen, logo screen, then the car movie and the menu; no
  Dolby screen, no gap or black frame where it was.
- Everything batch 7 listed for latency, now without setting anything: menu sounds against the button, the start
  lights, knocks against the rumble and against the Steam Controller's speaker.
- A long play session on native (it is what everyone gets now): clicks at loads, drop-outs, anything that differs
  from 0.3; and Dolby Surround mode on a matrix decoder if one is at hand.
- ~~The user's own settings file holds `audio_engine=emu`~~ Corrected 2026-12-10: it holds `audio_engine=native`
  (checked), so the user hears the native path and gets PC2's host modules.

Files (scratch, `b8\`): `run.sh`, `one.sh`, `mark.sh`, `series1.sh`, `series2.sh`, `<run>\session.log`, `dump.wav`,
`shots\`, `rec\g-*.csv|txt` (the mark runs), `release.log`.

## Fix: trackside and post-race cameras stuck with Smooth motion (2026-12-07)

User report: after a race the camera turned to follow the car but never moved to the next trackside point, ending up
looking at a wall. Cause (ours, not the game's): with Smooth motion on, `RcInterpBeginCamera` (gametask.cpp) puts a
blended camera in place, then the race loop runs `TBoxProcess`, whose `TBoxCamCallback` moves the camera to its box's
point, and `RcInterpEndDraw` wrote the step's own position and matrix back over that cut. At 120 fps nearly every pass
is blended, so nearly every cut was lost (also the in-race trackside cameras and the boxes that return to the follow
camera). Fix: `RcInterpEndDraw` keeps the position or matrix when they differ from what the blend wrote (a cut made
during the draw) and stops blending that camera until the next physics step. `RC_INTERP_LOG=1` logs each kept cut
(`[interp] camera k cut during a blended frame`). Checked: USA level 1 autopilot race to the results at 120 fps, 653
kept cuts (mostly in the tracking modes 3 and 8), the post-race cameras move point to point; the user confirmed by eye.

## Window-based render resolution and anti-aliasing (2026-12-07)

User request: no more 1x-6x; the game drawn at the size of the window or the monitor, with anti-aliasing options that
work from that size, not from the PS2's 640 x 448.

**What it is now.** Display page: "Anti-aliasing: Off / FXAA / 2x / 4x" (the Resolution row is gone; since the
texture filter options it is on the Display page's Graphics... page). settings.ini:
`antialias=off|fxaa|2x|4x` (default off); an older file's `scale=` line is ignored (logged once: `[settings] scale=2
ignored`). `RC_ANTIALIAS` overrides it for one run. Test aids: `PS2X_GS_HW_SCALE=<n>` (a fixed scale as before, no
window following, no resolve), `PS2X_GS_HW_TARGET=<w>x<h>` (render for a picture of that size whatever the window's;
the window shows it scaled: measures 1440p and 4K on a 1080p monitor), `PS2X_WINDOW_SIZE=<w>x<h>` (the window's first
size, for repeatable tests).

**The scale.** The window loop (`ps2_runtime.cpp`, `layoutPicture` / `publishWindowLayout`) lays the picture out in
the window's real pixels (`GetRenderWidth`, so a DPI-scaled window counts its pixels, not its points): the largest
rectangle of the aspect ratio that fits, centred, in whole pixels, plus the overscan crop rounded up to whole pixels on
each side (`ceil(shown * crop / (1 - 2 crop))`, crop 0.0125 with `RC_OVERSCAN` on). That full size (picture plus crop)
is published as the render request (`ps2_host_display::renderRequest`). The renderer (`gs_hw_backend.cpp`) turns it
into a scale per axis:

    scaleX = requestW * k / displayW      scaleY = requestH * k / displayH

where displayW x displayH is the PS2 picture being presented (DISPLAY's size: 640 x 240 in the USA version, 640 x 256 in
Europe's; read at every present, so a mode change follows) and k the supersampling factor (1, 1.41421 for 2x, 2 for
4x). Neither needs to be a whole number, and the two differ: the game draws half-height field frames (640 x 224 /
256 lines drawn, shown stretched to the whole height), so a 1080p 16:9 picture (1920 x 1080 inside the window) is
scale 3.08 x 4.62. Each render target becomes `ceil(pxW * scaleX - 0.001)` x `ceil(pxH * scaleY - 0.001)` host pixels.
Clamps: at least 1 per axis (a window smaller than the PS2 picture is drawn at the PS2's size and scaled down when
shown), and every target within the GPU's largest texture and viewport (GL_MAX_TEXTURE_SIZE, GL_MAX_VIEWPORT_DIMS),
capped at 16384: the 640 x 512 targets allow 25.6 x 32. 4K with 4x (7880 x 9455 targets, 300 MB each for colour and
depth, about 1.3 GB for the two targets the game uses) is inside the limits on the RTX 2070 SUPER (32768); a GPU with
a 16384 limit gets the same; one with 8192 would get scale 12.8 x 16 at most (4K 4x then falls back to about 2x).

**When it is recomputed.** At every present the renderer compares the wanted scale with its own: a change of window
size, fullscreen, monitor (a different size or DPI), aspect ratio, overscan or anti-aliasing changes the request. A
new scale is applied once the same one has been asked for at 3 presents running (dragging a window edge does not
resample every frame), at a present, so between frames. `rescaleTargets` makes each target's new textures and copies
the old picture and depth into them (glBlitFramebuffer, colour bilinear, depth nearest), so what the game keeps in its
buffers from frame to frame (the front end's background, the pause menu's frozen picture) survives the change. Logged:
`[gs-hw] render scale 3.0781 x 4.6167 (start): picture 1970x1108 for 640x240 PS2 pixels, anti-aliasing 0, targets
1970x2364` and `... (window changed, targets resampled)`.

**Everything that knew the scale was one integer** now takes the two factors (all marked `RC:` in the backend):
vertex placement (the half-pixel offset is 0.5 / scale per axis, so a PS2 pixel edge at x lands on host pixel
`ceil(x * scale)`), lines, the track batch's offsets, scissors (`hostEdge`: whole host pixels covering the PS2 pixels),
render targets read as textures (their texture size is their host size over the scale; point sampling picks a host
pixel inside the PS2 texel's host pixels: `hostPixelOf` in the shaders, so a non-integer scale never reads the next
texel's pixels), the reinterpretation shader (format views of a target), the 16-bit shuffle, the debug overlay and the
present (composition at `w * scaleX` by `h * scaleY`; `locPresentEdge`, the fix for the composed picture's last line,
is the rounded `2 * scale` per axis).

**Anti-aliasing.**
- *FXAA*: a post filter on the composed picture at the window's size (FXAA 3.11 quality-style, luma from the
  colour, sub-pixel 0.5). Cheap (well under 1 ms at 1080p); softens edges and a little of the text.
- *2x / 4x*: supersampling (SSAA): drawn at 1.41 or 2 times the picture's size per axis (2 or 4 times the pixels),
  then resolved to the window's size with an area filter (each output pixel the mean of the input pixels it covers,
  weighted by coverage, at most 6 taps per axis) in linear light (gamma 2.2 decode and encode), so thin bright edges
  are not darkened. It smooths every edge, the alpha-tested foliage and fences and the textures' shimmer, which FXAA
  cannot. The composed picture is published to the window at the window's size, so the window draws it 1 to 1.
- *Why no MSAA*: the GS emulation reads the frame buffer while drawing (destination alpha tests, the shader's blending
  for the GS's blend equations, depth read as colour, the game's copies of screen regions for its post effects, the
  16-bit shuffles), and draws into render targets that are later sampled as textures. A multisampled target would need
  every such read to resolve first (a full resolve per feedback draw, hundreds a frame) or a per-sample shader that
  reproduces the GS's per-pixel order, which would cost as much as supersampling and break the exact blend paths.
  Supersampling keeps every pixel a plain pixel of a bigger PS2 frame buffer, which the backend already handles.

**Performance** (level 18 race on autopilot, 18 s of steady racing, window 1280 x 720 with `PS2X_GS_HW_TARGET` for the
picture size; RTX 2070 SUPER 8 GB, `nvidia-smi` every 0.5 s; GPU time per frame = utilisation x frame time; the
game runs at 60 frames per second in every case, the pictures are presented in step with it):

| Picture (render request) | Off | FXAA | 2x | 4x |
|---|---|---|---|---|
| 1080p (1970 x 1108) | 5.1 ms (31%), 1365 MB | 5.3 ms, 1379 MB | 5.3 ms, 1457 MB | 5.7 ms, 1632 MB |
| 1440p (2626 x 1478) | 5.4 ms, 1479 MB | | 5.7 ms, 1654 MB | 7.1 ms, 1974 MB |
| 4K (3940 x 2216) | 5.6 ms, 1836 MB | | 8.0 ms, 2158 MB | 11.0 ms (65%), 2789 MB |

(GPU memory is the whole GPU's, desktop included.) The old default, fixed scale 2 at 1280 x 720: 4.6 ms (27%), 1253
MB. Every case held 59.8 frames per second with the 99th-percentile frame interval at 16.7-16.9 ms, except 4K with
4x: 59.0 per second, 99th percentile 22.5 ms (an occasional late frame). Up to 1440p 4x the cost is mostly the fixed
part (draw submission, the game's own GPU work at any size); pixels only start to count at 4K. A slower GPU will feel
4x at 1440p and above first.

**Correctness checks** (USA build, 2026-12-07):
- Level 1 race, window 1280 x 720 at 16:9 (scale 2.05 x 3.08): picture, HUD, cars, effects.
- Front end at 1280 x 960, 4:3: Anti-aliasing changed live Off, FXAA, 2x (2.90 x 5.80, targets 1856 x 2969), 4x (4.1
  x 8.2, targets 2624 x 4199): each change resampled the targets at a present (logged), `antialias=4x` saved.
- At an exact multiple: `PS2X_GS_HW_TARGET=1280x480 RC_OVERSCAN=0` (scale exactly 2 x 2) against the previous build at
  `PS2X_GS_HW_SCALE=2`: the menu panel matches (PSNR 36.7 dB; the differences are the animated objects), the HUD's
  layout is identical.
- Level 18 at 1600 x 900 (2.57 x 3.85): HUD, fonts and sprites without seams or bleeding (sprite edges land on
  `hostEdge`), the speedometer's dial, bar and needle mask, the position digit, the map; the long horizontal lines in
  the zoomed HUD are the game's geometry (the same at fixed scale 2).
- Two-player split screen on level 4 at 16:10 in a 1500 x 900 window: both halves, the pillarbox, the shared map
  across the halves.
- The picture's edges: after the overscan crop was rounded up to whole pixels, the first and last rows and columns
  match their neighbours at 1280 x 720 and 1600 x 900. (Rounded to nearest, the crop let the PS2's unpainted top row
  show as a dark line at 1280 x 720.)
- FXAA, 2x and 4x in level 18 races (no artefacts; 4x smooths the balusters and the deck's planks).
- The intro at 1600 x 900, 16:9: the Acclaim movie, the loading picture and the Dolby screen (4:3, pillarboxed, scaled
  to the picture's height), the attract demo and the front end. Movies are uploaded frames and keep their own path.
- Level 1 race on autopilot with 2x to its end: the post-race cameras and the "Press A to continue" panel (the results
  table itself needs a press and was not reached).
- Screenshots (`shot`, `PS2X_SCREENSHOT_DIR`) save the window as shown, at its size.
- Europe (built and run after the texture filter work, both parts in): the 256-line display is followed, scale
  2.5625 x 3.6016 for a 1640 x 922 picture (922 / 256), 3.3941 x 4.7840 with 2x in a split-screen race. The renderer
  starts at the 240-line default (`render scale ... (start)`) and resamples once at the first presents, when DISPLAY
  gives 256 lines (logged as `window changed`). Level 18 at 1600 x 900: the HUD in its Europe places, edges clean;
  level 4 split screen with 2x, Sharp and Anisotropic 8x.

**Notes for later.** The old `scale=N` had the same factor on both axes, so the field frames (224 lines drawn, shown
over the whole height) got half the vertical detail of the horizontal: scale 3 was 1920 x 672 lines shown on 1080
lines. That is why 720p already looked crisper than its pixel count suggested, and why 1080p now (scale 3.08 x 4.62)
is crisper vertically than the old scale 4.

## Texture filtering options (2026-12-07)

User request: texture filter choices in the graphics menu, for text and HUD and for the 3D world.

**Menu and settings.** Fifteen rows do not fit the Display page (the panel ran into the key hints), so its fourth row
is now **Graphics...**, a page with Anti-aliasing (as before), **Text and HUD filter: Original / Sharp / Nearest** and
**Texture filter: Original / Nearest / Anisotropic 2x / 4x / 8x / 16x** (front end and pause menu; changes apply at
the next frame). settings.ini: `hud_filter=original|sharp|nearest`, `texture_filter=original|nearest|aniso2|aniso4|
aniso8|aniso16` (defaults original); for one run `RC_HUD_FILTER`, `RC_TEXTURE_FILTER`. Runtime side:
`ps2_host_display::setTextureFilters` (`ps2_display_options.h`).

**Telling the 2D overlay from the 3D world.** All of the game's 2D (HUD, menus, fonts, button prompts, front-end
panels, the map, the speedometer, the position digit, results and loading texts) is drawn by SPRITE's functions
(`decomp/src/sprite.cpp`, `SpriteStrip`) and the HUD's (`decomp/src/hud.cpp`, `Strip`): native code that writes GIF
packed ST / RGBAQ / XYZ2 triangles into GFX_P2's packet buffer with Q = 1.0. With either filter option on, both write
Q = 0x3f800001 (1.0's next float) instead; the GS front end (`buildDrawBatch`) sets `GSDrawState::overlay` when every
vertex of a primitive carries it, and the flag is part of the state the renderer batches on. S/Q and T/Q change by
1.2e-7 of their value (under 1/8000 of a texel on a 1024-texel texture). With both options on Original nothing is
marked, and the packets are the original's (the oracle and the frame record compare the same bytes). Ruled out: the GIF
path (PATH3 2D, PATH1 3D) is not carried to the renderer (the arbiter, the async VIF thread and the native GIF fast
paths drop it, and the native track renderer submits its own packets); unused TEX1 bits or a spare GS register would
be state that leaks between interleaved PATH1 and PATH3 packets. Q is per vertex, so a marked draw cannot leak into
the next one. `PS2X_GS_HW_OVERLAY_TINT=1` paints marked draws green: checked on the main menu, Options, Display and
Graphics pages, a level 18 race (position digit, lap and time texts, map, speedometer dial, bar, needle mask and
digits) and a split-screen race on level 4 (both players' HUDs, the shared map). Not marked, as intended: the 3D
world, including the front end's signs, the globe and the butterflies, and the trackside dials.

**What each choice does.**
- Text and HUD, *Original*: the game's filter (bilinear for nearly all of the 2D, TEX1 0x60). *Sharp*: sharp
  bilinear. Inside a texel the sample stays at the texel's centre, and only the last screen pixel before a texel edge
  blends the two texels (the blend width comes from the on-screen texel size, `fwidth` of the texel coordinate), so at
  the window's non-integer scales every texel keeps an even width and edges stay one pixel soft: crisp text without
  nearest's uneven strokes. Minified, plain bilinear. *Nearest*: point sampling as the GS does it (blocky, strokes of
  uneven width at a non-integer scale).
- Texture filter (the world), *Original*: the game's (bilinear; the track list asks for trilinear, MMIN 5, with no mip
  levels). *Nearest*: point sampling on every world texture. *Anisotropic Nx*: footprint sampling, only where the game
  asks for bilinear: the pixel's footprint in the texture (its two derivative vectors) is covered by a grid of up to N
  bilinear taps, more along the longer axis (n = min(ceil(major), N) along it, m = min(ceil(minor), N / n) across), and
  averaged. That is what anisotropic filtering does on the right mip level; here it is done on the only level the
  game's textures have. It removes the shimmer and moire of the ground, walls and checkerboards at a distance and at
  grazing angles. Its limit: a footprint longer than N texels is still undersampled (less than with Original).
- Render targets read as textures (the game's copies of the screen for its effects, depth read as colour) keep the
  game's filter under every option: they are pictures, not art, and their point sampling is often exact on purpose.
  So do the 16-bit shuffles and the reinterpretation paths.

**Why no mipmaps and no "Trilinear" choice.** The game ships no mip levels for its world textures (the track list's
TEX1 asks for LINEAR_MIPMAP_LINEAR with MXL 0; only two 32-bit textures have levels, MXL 3 and 4, and the renderer
samples level 0 of every texture). Generated mips would need each texture in colour: most are paletted (4 and 8 bit,
the palette looked up and filtered in the shader, `indexedTexel`), so a chain would be per texture and per palette
(CLUT), rebuilt on each upload or palette change, and the multi-texture track batch reads its slots through bindless
handles to index textures. Footprint sampling needs none of it and works the same on every path (direct, paletted, the
track batch's slots). Trilinear blends two mip levels; with one level it is bilinear, and footprint sampling with 2x
already covers what trilinear would smooth.

**Cost.** The text and HUD filters cost nothing measurable (a few shader instructions on the 2D). Anisotropic 16x, measured
as in "Window-based render resolution and anti-aliasing" (level 18 race, GPU time per frame): 1080p 5.4 ms (Original
5.1), 4K 7.2 ms (5.6), 4K with 4x supersampling 16.1 ms (11.0): 48 frames per second with a 99th-percentile interval
of 68 ms, too much for an RTX 2070 SUPER at that size (use 4x or 8x there, or 2x supersampling). The cost grows with
the minified share of the picture: n x m taps where the footprint is long, each up to four palette lookups on a
paletted texture.

**Screenshots** (outside the repository, scratchpad `aa/`): `cmp2/world_filters.png` (level 18 at the start line, 1600 x 900: Original, Nearest, Anisotropic 2x to 16x),
`cmp2/aa4x_vs_off.png` (Off, supersampling 4x, 4x with Anisotropic 16x), `cmp2/menu_hud_filters.png` (main menu,
Original / Sharp / Nearest, 2x zoom), `cmp2/hud_lap_orig_sharp_nearest.png`, `cmp2/hud_speedo_orig_sharp_nearest.png`,
`cmp2/hud_map_orig_sharp_nearest.png` (race HUD, 3x and 2x zoom), `ftint18/shots/r1.png` and `ftintsp/shots/r2.png`
(the overlay marking, green), `gmenu/shots/gm.png` (Display and Graphics pages). Europe: `eu18/shots/r1.png` (marking, green),
`eusplit/shots/r2.png` (2x, Sharp, Anisotropic 8x).

## Pads and card PC1: evidence and traces (2026-12-10)

PADS_CARD_DESIGN.md batch PC1: the traces and tools the pad and card batches are checked with, and the IOP's cost today.

**Traces** (`runtime/ps2_io_trace.h`, `src/lib/ps2_io_trace.cpp`; both off unless set, a null test per call):
- `RC_PAD_TRACE=<file>`: per logic frame (one `InputSnapshot`, `decomp/src/input.cpp`) an `F <frame> <field>` line, every
  libpad stub call (`Kernel/Stubs/Pad.cpp`, `PadTraceCall`: name, its real arguments only, return value, the 32 bytes
  of a `scePadRead`), the snapshot's state line `S <state0> <state1> k=<inputVarG's 32 key bytes> a=<8 analog bytes>
  p=<32 pressure bytes>`, and the throttle reads `T <player> <accelerate> <brake>` (`ps2_input_bindings::throttle`).
- `RC_CARD_TRACE=<file>`: every libmc stub call (`Kernel/Stubs/MemoryCard.cpp`, `McTraceCall`) as `M <frame> <field>
  <name> <args> ['paths'] = <ret> [cmd= res=]` plus details: Sync's command and result, GetInfo's type/free/format,
  Init's two card roots, an FNV-1a hash of the data written or read, GetDir's entries `[name size attr]`.
- `tools/pad_trace_diff.py A B` compares pad traces: the snapshots frame by frame (`--align frame|field|first-input`),
  the reads after them (PlayerGetInput's `scePadInfoPressMode` and throttle reads run per race tick, so how many land
  in a given snapshot frame varies between runs while the values do not) as one collapsed sequence (`--strict`: frame
  by frame). `--card A B` compares card traces without the frame stamps and with repeats collapsed; `--ops` also drops
  the status polls (GetInfo, Sync), whose place between the commands follows the wall clock of a `PS2X_PAD_LIVE` run.
  `--summary` describes a trace. `tools/card_tree.py <folder> [-o file]` lists a card folder (path, size, SHA-256;
  junctions followed, mtimes ignored); `--diff A B` compares two folders or listings.

**IOP report at exit** (`[iop-stats]` lines in session.log, always; `IopEmulator::statsReport`): instructions, cycles,
fields and instructions per field; SIO2 transfers, pad and card commands, unanswered; the modules; threads and RPC
servers. With `RC_IOP_PROFILE=1`, each module's instructions (by the 256-byte page it was loaded at), share and per
field, and the host time of `runEeCycles` batches, RPCs and module loads.

**Results** (USA and Europe, Vulkan, `PS2X_VRR=0`, `PS2X_VSYNC=off`):
- Pad determinism: a field-timed `PS2X_PAD_SCRIPT` from boot through the front end into a championship race and
  driving (USA 4156 logic frames, Europe 3468, which needs one more cross for the language screen), run twice:
  0 snapshots differ, the reads after them identical. The scripts: scratch `b8\pc-script1.txt`, `pc-script1-eu.txt`.
- SIO2: transfers 0, pad commands 0, card commands 0, unanswered 0 in every run (as section 0 of the design said:
  libpad and libmc never reach the IOP).
- IOP cost with native sound (the default): 1541 instructions per run, all at module start (SIO2MAN 123, PADMAN 145,
  MCMAN 1205, MCSERV 68), 0.2 per field after that; 4 threads (SIO2MAN 1, PADMAN 2, MCSERV 1), 3 RPC servers; host
  time 5 to 9 us per field (the idle interpreter's `runEeCycles` loop), module loads 0.8 ms once. With
  `RC_AUDIO=emu`: 2268 instructions per field, LIBSD 94.35 %, SDRDRV 4.28 %, MUSICIRX 1.35 %, the four pad and card
  IRX together 0.015 % (all at boot); 288 us per field; 7 threads, 5 RPC servers.
- Save matrix, scripted with `PS2X_PAD_LIVE` plans on fresh scratch cards (`RC_FRESH_CARD=0`, `RC_CARDS` in the
  scratchpad): autoload at each boot, Save Game, overwrite (the game erases and writes the data file again), Load Game,
  Track Editor (Complete Track, Save Track "AAA", Load Track), Save Game to card 2. Card trees after each step:
  `BASLUS-20153G` / `BESLES-50077G` (8192-byte data file, icon.sys 964, three icons) and `...TAAA` for the track; the
  same bytes in USA and Europe apart from the folder names. The game offers no rename or erase of its own; its erase
  runs inside the overwrite, its rename path was not reached.
- The 0.3.0 release (`dist\RC_Revenge_Pro_Re-Amped-v0.3.0-windows-x86_64.zip`, extracted to scratch, the version
  executables run directly beside a copy of the ELF with scratch cards, not through the launcher): every tree of the
  matrix byte-identical to this build's, both versions. These trees are the baseline (scratch `pc-cards\trees`).
  The card 2 step was added after this build had been replaced by PC2's, so its baseline is 0.3's alone.

**Found on the way.** The first `sceMcInit` calls (logic frame 0, before `PS2Runtime::IoPaths` is set) see the card
roots under the working directory (`fork\mc0`, `fork\mc1` when started by `tools\play.ps1`); the later ones see the
real ones. Nothing is written there (the folders in the repository are empty, from November, and ignored), but a
release run from another working directory would create empty `mc0`, `mc1` folders there. For batch C2.

Files (scratch, `b8\`): `pcrun.sh` (run.sh with the traces and the profile), `pc-matrix.sh`, `pcrun-rel.sh`,
`run-rel03.ps1`, the plans `pc-m1.plan` (save), `pc-m2.plan` (overwrite), `pc-m4.plan` (load), `pc-m3.plan` (Track
Editor), `pc-m5.plan` (card 2), `pc-eu-pre.plan` (Europe's language screen); runs `pc-pad1a|b`, `pc-pad1eua|b`,
`pc-iop-native`, `pc-iop-emu`, `pc-m<step>-<usa|eu>-<head|rel03>`.

## Pads and card PC2: host modules (2026-12-10)

PADS_CARD_DESIGN.md batch PC2. SIO2MAN, PADMAN, MCMAN and MCSERV are answered as loaded and not run on the IOP: their
`sceSifLoadModule` gets an HLE id from `IopModuleManager` (0x40000000 on; the four are among its built-in modules, and
MCSERV's HLE service is marked loaded as before), logged `[SIF module] load-hle`. Nothing used them (PC1).

- Runtime (RC): `IopSubsystem::setHostModules(keys)` (kept across reset; a listed module skips the interpreter's
  loader and takes the HLE id), `PS2Runtime::setIopHostModules`, and `load-hle` in `RPC.cpp`'s log.
- Game side: `rcInstallHostIopModules` (`overrides/rc_revenge_pro_overrides.cpp`, after `rcInstallNativeAudio`).
  `RC_IOP=host|emu` for a run (default host; another value is reported and ignored). `emu`, or the emulated sound
  (`RC_AUDIO=emu` / `audio_engine=emu`, which implies it as the design says), loads all seven IRX on the IOP as
  before. One `[iop]` line in session.log says which. settings.ini `iop=` is not read yet (batch I1, with the full
  host IOP mode).
- Save states: the module records are in the IOP block as before; a state from before this batch carries the four
  idle modules in IOP RAM and loads as it did.

**Checks** (both versions):
- Pad traces: the PC1 scripts on host mode against PC1's runs: 0 snapshots differ, the reads after them identical
  (USA `pc2-pad-usa-b`, Europe `pc2-pad-eu`); `RC_IOP=emu` on this build (`pc2-pad-usa-emu`) the same. The first
  USA run (`pc2-pad-usa`, made while Europe was compiling) booted one field later (logic frame 1 at field 119, not
  118), so its script presses fell one frame later in 8 frames; not the modules: the rerun without the compile matched.
- Card: the whole matrix again (`pc-m<step>-<usa|eu>-pc2`): every tree byte-identical to PC1's and 0.3's (card 2: to 0.3's); the card
  traces' commands, paths, results and data hashes identical step by step (`--card --ops`); with the polls kept the
  traces differ only in where a GetInfo/Sync poll falls between commands (wall-clock plans).
- IOP: threads 4 -> 0, RPC servers 3 -> 0, instructions 1541 per run -> 0, module load time 0.8 ms -> 0. Host time
  per field, same script and build type: USA 9.3 -> 7.9 us, Europe 8.1 -> 7.0 us; what is left is `runEeCycles`
  stepping an interpreter with nothing to run (2.7e9 cycles, 0 instructions), which batch I1 turns off.
- `RC_IOP=emu`: the four load emulated again (`load-emulated` ids 1-4), 4 threads, as before.
- Correction (2026-12-10): the user's settings.ini holds `audio_engine=native`, not `emu` (checked), so the user's
  game runs with these host modules already; the remark that the user would not get PC2 yet was wrong.

## Pads and card C2: host libmc hardening (2026-12-10)

All in `third_party/ps2recomp/ps2xRuntime/src/lib/Kernel/Stubs/MemoryCard.cpp` (marked RC:).

- **Atomic writes.** A file opened for writing goes to a hidden `.<name>.rctmp`; at close it is renamed over the real
  file (5 retries, then a logged copy). A failed write drops the temp file at once (the game never closes a file whose
  write failed); later writes on it return -3. A real host write error is handled the same way and logged.
- **Save backups (decision 9, user 2026-12-10: keep a backup).** The game overwrites a save by deleting the data file
  and writing it again, as on a real card. The host moves the deleted file to a hidden `.<name>.rcbak`; a successful
  close of the rewrite removes it, and a failed close, a failed write or an unclosed file (pull, Init, End) puts it
  back, logged with `[MC]`. At `sceMcInit` a leftover backup is restored if its file is missing or 0 bytes, else
  removed. The game has no erase of its own (its only delete is inside the overwrite), so a backup never brings back
  a file the player meant to delete.
- **Hidden names.** `.rctmp`, `.rcbak`, `_pcsx2_superblock` and `_pcsx2_index` are left out of directory listings and
  the "folder is empty" test.
- **Format and Unformat never delete anything.**
- **`RC_CARD_FAULT=<port>:<state>`**: none, unformatted, new, full / `full=<kb>`, writefail, readfail, `pull@<n>`, off;
  `RC_CARD_FAULT=@file` re-reads a file while the game runs (a card pulled live).
- **No card root in the working directory.** The early `sceMcInit` calls before the ELF path is known used `./mc0` and
  `./mc1`; the root is now empty until the paths are set, so a release run creates no folders where it is started.
  The repo's old empty `mc0`/`mc1` (2026-11-09, gitignored) were left.

**Checks (both versions; runs `c2-*` under the session scratchpad `b8`).**
- Save matrix (save, overwrite, load, Track Editor save and load, save to card 2): every card tree byte-identical to
  the 0.3 release's, before and after the backup code.
- 0.3 loads the new build's save and the new build loads 0.3's (same data hash, "Load successful").
- Fault pages: no card ("No memory cards ... start?"), unformatted, full (one card; both cards at boot), writefail and
  `pull@21` ("Save failed"), readfail through Load Game ("Error loading RC Revenge Pro Saved Game"); format without
  wipe (a stray file, `_pcsx2_*` and the save all kept). A card pulled live: the game moves to slot 2.
- Failed overwrites (writefail, `pull@21`, `pull@19`): card trees identical before and after, no `.rcbak`/`.rctmp`
  left, and the next run reads the full 8192-byte save with the original data hash at boot and through Load Game.
- Leftover backup at boot: restored over a 0-byte file, removed beside a whole one.
- The user's real Europe card, copied read-only: listed (one Track Editor track) and boots normally.

## Pads and card P3: host libpad tidy (2026-12-10)

- `Kernel/Stubs/Pad.cpp`: the dead raylib fallbacks are gone.
- `ps2_host_input.cpp/.h`, `ps2_input_bindings.h`, `ps2_pad.cpp`, `decomp/src/input.cpp`: one snapshot per logic
  frame (both pads and the throttle together, `beginLogicFrame`, `framePadState`, `frameThrottle`; decision 3).
- `.pad` version 2 lines: `<epoch> <frame> <btn> <lx> <ly> <rx> <ry> <port> <throttle> <brake>`; version 1 (7 fields)
  still read. `PS2X_PAD_REPLAY_EXACT=1` replays frame-exact. Pressure mode unchanged (decision 4).

**Checks.**
- The PC1 pad scripts: 0 of 4156 (USA) and 3468 (Europe) snapshots differ, reads identical.
- Two-player race recorded (v2, both ports, throttle) and replayed exactly: 0 snapshots differ. Trigger race (player 1
  analog throttle) the same: 0 of 3103 differ, reads identical.
- All 14 seven-field recordings in `decomp/recordings` read; `flicker_A` and `playtest2` replay identically on the
  pre-P3 and P3 builds. `session1.pad`/`session2.pad` (six fields) were not read by the old parser either.

## Pads and card I1: host IOP mode (2026-12-10)

PADS_CARD_DESIGN.md batch I1 (run on Opus, the user's choice). With the native sound and `RC_IOP=host` (the default)
the game runs without the IOP emulator. Runtime changes marked "RC:".

- `IopSubsystem::setHostMode` (`ps2xIOP/src/iop_subsystem.cpp`, kept across reset; `PS2Runtime::setIopHostMode`):
  the `IopEmulator` (R3000 interpreter, SIO2, SPU2, CDVD, module loader) is not reset, booted or run. IOP RAM is its
  own `IopMemory` block (2 MB, the same allocator from 0xA0000, so `sceSifAllocIopHeap` gives the same addresses;
  `isMemoryRange` the same KUSEG/KSEG0/KSEG1 test the CD stub's `isIopMemoryRange` uses); SIF DMA, `sceSdTransToIOP`
  and `sceCdReadIOPm` write it as before. Reset clears it (and the emulated SPU2's PCM queue, as the emulator's reset
  did). Every module load takes an HLE id (`load-hle`; the native sound's three stay `load-host`); a
  `sceSifLoadModuleBuffer` is refused with a log line. RPCs go to the HLE services (the native sound host answers its
  SIDs before the transport, as before).
- EE cycles: `PS2Runtime::advanceIopEeCycles` returns at once (and `runEeCycles` / `flushEeCycles` do nothing).
- Unknown SID: `sceSifBindRpc` to a SID nothing serves returns -1 with one `[ps2xIOP:error] [iop] host mode:
  sceSifBindRpc to SID 0x........ failed: no host server ...` line per SID (in emu mode the SDK would retry for good
  while waiting for an IRX); a `sceSifCallRpc` that reaches one anyway returns -1, its reply zeroed
  (`RpcResult::failed`).
- Save states (decision 13): a host-mode state is version 2 with an `IOPH` block (module records and the RAM block);
  emu-mode states stay version 1 with `IOPS` (unchanged). The other mode's state is refused before anything is
  replaced: "Load refused: this state was made with the emulated IOP; load it with RC_IOP=emu" (or "... in the host
  IOP mode; load it without RC_IOP=emu"); the game goes on.
- Debug panel's IOP/SIF tab: "IOP: host mode (RC_IOP=host) - no IOP emulator ..." (else "IOP: emulated"); the
  snapshot's `hostMode` and a diagnostics line; the panel dump writes `iop mode=host|emu`. `[iop-stats]` at exit in
  host mode: `mode=host (no IOP emulator) instructions=0 ee_cycle_forwards=0 ...` and the host's module loads, HLE
  RPCs, SIF transfers and unknown SIDs.
- Selection (`decomp/rc_settings.cpp`): `RC_IOP=host|emu`, else settings.ini `iop=host|emu` (written with a comment,
  no menu row), else host; another value is reported and ignored. `RC_AUDIO=emu` / `audio_engine=emu` implies emu.
  `rcInstallHostIopModules` (overrides) logs one `[iop] host: ...` or `[iop] emu (...)` line.

**Checks** (runs `i1-*` under the session scratchpad `b8`; scripts `i1-all.sh`, `i1-extra.sh`, `i1-matrix.sh`,
`i1-pcrun-emu.sh`; `run.sh` now also waits while a compiler or linker runs).

- Both builds compile. A first USA level 1 race in host mode: the seven modules `load-hle` / `load-host` as in PC2,
  `[iop-stats] mode=host ... instructions=0 ee_cycle_forwards=0`, 6658 SIF transfers to the host block, no unknown SID.
- Pads, USA (`i1-pad-usa`, the PC1 script): against P3's run (`p3-pad-usa`) 0 of 4279 snapshots differ, reads
  identical; IOP: `instructions=0 ee_cycle_forwards=0`, 0 unknown SIDs. `RC_IOP=emu` on this build (`i1-pad-usa-emu`):
  1541 instructions, 4 modules, 4 threads, 3 RPC servers, 10.7 us a field of host time (as PC1/PC2); its trace has 8
  snapshots one frame late because that run booted one field later (logic frame 1 at field 119, not 118: PC2's same
  boot jitter); reads identical.
- Save states, USA: host save (field 1500) writes version 2; an emu-mode state in host mode: "Load refused: this state
  was made with the emulated IOP; load it with RC_IOP=emu" and the race goes on (6430 fields); a host state with
  `RC_IOP=emu`: refused the same way, the race goes on. A state of the same mode loads ("State loaded (field 1500)")
  in both modes, but then the game does not advance (fields stay 1500 at exit, the picture stops) - in emu mode too
  (`i1-st-usa-emuload`) and with the whole 0.3 path (`RC_AUDIO=emu`, `i1-st2-usa-audemu`), so it predates this batch
  (left open: the field counter stays at the state's field and no frame is drawn after the load).
- Card, USA: the save matrix (`i1-m<step>-usa-i1`, and `-i1emu` with `RC_IOP=emu`): every tree byte-identical to C2's
  (`usa-c2b-*`, and m3 to 0.3's), both modes; card traces' commands, paths, results and hashes identical to C2's
  (`--card --ops`), both modes.
- USA runs in host mode, no hang, no unknown SID, no IOP error: intro boot (`i1-intro-usa`), races on levels 1, 4, 18
  (`i1-snd-usa-*`, `i1-l4-usa`, `i1-l18-usa`), split screen (`i1-split-usa`), Track Editor (matrix m3), Load/Save
  (matrix), the front end into a championship race (pad script).
- Sound, USA level 1 race (`PS2X_AUDIO_DUMP`, `tools/audio_compare.py`), `RC_IOP=emu` against host with two host runs
  as the floor: the 4 same-sample windows (the countdown) RMS max 0.17 dB, PASS; elsewhere RMS median 1.18 / 90th
  3.19 dB against the floor's 0.91 / 2.45 (batch 6's level 1 native-vs-native floor: 0.87-1.00 / 2.46-2.92), no extra
  clicks. A single live race pair is inside batch 6's run-to-run spread but not a verdict; more runs follow.
- Sound, USA boot with the intro, front end and attract demo (113 s; `i1-sndi-usa-<host|emu>-<a|b>`), emu-IOP
  against host with both paths' pairs as floors: 66 same-sample windows, RMS median 0.00 / 90th 0.01 / max 0.32 dB,
  bands 90th 0.26 dB, PASS on the written limits; the tool's verdict: PASS within the run-to-run floor. (These and the
  races in `i1-x-*` ran on the executables built at 20:14 with the other agent's Quit Game change; it touches no sound
  or IOP code.) Race shots in host mode (`i1-x-l1|l4|l18|split-usa\shots`): racing, HUD, opponents.
- Europe, host mode, no hang, no unknown SID: intro boot, levels 1, 4, 18, split screen, Load/Save and Track Editor
  (matrix m1, m3). Pads (`i1-pad-eu`, `i1-pad-eu-emu`): host against `RC_IOP=emu` 0 of 6954 snapshots differ, reads
  identical; against P3's run both are one frame early in 12 snapshots (both booted at field 99, P3 at 100; rerun
  `i1-pad-eu2`: host mode, booted at field 100 like P3's, 0 of 3560 snapshots differ, reads identical). Save states as in USA (saved, refused both ways with the race going on, same-mode loads freeze
  in both modes). Sound, level 1 race, emu-IOP against host with two host runs as the floor: same-sample windows 8/8
  PASS (RMS max 0.05 dB); RMS median 1.03 / 90th 2.51 dB inside the floor's 1.38 / 3.17; no extra clicks; the
  tool's verdict fails only on the band under 47 Hz (bias -2.16 dB, floor +-1.53 + 0.5).
- Europe card matrix: all five steps in both modes (`i1-m*-eu-i1q`, `-i1qemu`, run by the orchestrator on a quiet
  machine): every tree byte-identical to C2's (`eu-c2b-*`). Earlier attempts failed for two test reasons, not I1:
  runs collided with another agent's and with the user's game in the shared `build-eu\play` sandbox that
  `tools\play.ps1` deletes at each start; and the save plans reached Game Options by pressing Up once from Race!,
  which now wraps to the new Quit Game item (the plans quit the game; `pc-m1/m2/m4/m5.plan` now press Up twice, the
  old ones kept as `.preqg`). A run is valid only if its session.log's `[settings]` path names its own folder.
- Sound over a whole race (not the same-sample windows, which pass): one live pair per version; USA median 1.18 dB
  against a two-run floor of 0.91 (inside batch 6's native-vs-native spread), Europe inside its floor except the band
  under 47 Hz. The IOP mode does not touch the native sound path, so this is read as run-to-run spread; more pairs in
  I2's final A/B.

**Left open.**
- A second `RC_IOP=emu` USA pad run on a quiet machine (the first was one field late at boot, as in PC2).
- Loading a save state (same mode) leaves the game stopped at the state's field, in both modes and with `RC_AUDIO=emu`:
  older than this batch (cause and decision: "Save states: development builds only", 2026-12-16).
- The debug panel's host-mode line was not looked at on screen (no keyboard input in tests); `RC_DEBUG_DUMP`'s
  `iop mode=` line was not run either.
- I2: the `RC_IOP_EMULATOR=OFF` build (host mode no longer calls the emulator for memory, RPCs, modules or cycles; the
  `IopEmulator` object is still constructed), AUDIO_DESIGN's IRX table.
## Pads and card I2: release (2026-12-10)

PADS_CARD_DESIGN.md batch I2: the `RC_IOP_EMULATOR=OFF` build, the defaults, the docs and the final A/B.

- **`RC_IOP_EMULATOR=OFF`** (CMake, default ON; it sets the runtime's own `PS2X_IOP_EMULATOR`, game-neutral): the
  `ps2_iop` library is built without `src/emulator` (R3000 interpreter, kernel imports, SIO2, DualShock 2 and card
  devices, emulated SPU2, CDVD, module loader, RPC) apart from `core/iop_memory.cpp` (the host mode's RAM block; its
  SIO2/SPU2 hooks are compiled out, `PS2X_IOP_EMULATOR=0`). `IopSubsystem::emulatorAvailable()` reports it; the
  subsystem is in host mode from construction and `setHostMode(false)` is refused with a log line; `PS2Runtime`
  mirrors the subsystem's mode. Game side (`rc_settings.cpp`): `RC_IOP=emu` / `iop=emu` and `RC_AUDIO=emu` /
  `audio_engine=emu` fall back to host and native sound, one `[settings] ... unavailable (built without the IOP
  emulator, RC_IOP_EMULATOR=OFF): using ...` line each. There is no Sound engine menu row (audio_engine is
  settings.ini only), so nothing to hide in the menus.
- `tools/version.ps1`: `RC_GAME_BUILD=<folder>` makes `tools\play.ps1` run another build folder (its own `play`
  sandbox), used to test `build-iopoff`.

**The OFF build** (`build-iopoff`, USA; configured with `-DRC_IOP_EMULATOR=OFF`, the `_deps` of build-decomp as
`RC_FETCH_CACHE`): `libps2_iop.a` holds 8 objects instead of 28 (268 KB against 868 KB; no `iop_emulator`, `iop_cpu`,
`iop_sio2`, `iop_spu2`, `iop_cdvd`, loader or imports), the executable 43.70 MB against 44.08. Runs (scratch `b8`):
- `i2-off-defaults` (no settings.ini), `i2-off-l1`: level 1 races; `[settings] sound engine: native`, `[iop] host`,
  the four pad/card IRX `load-hle`, the three sound IRX `load-host`, `[iop-stats] mode=host (no IOP emulator)
  instructions=0 ee_cycle_forwards=0`; racing with HUD and opponents in the shots, `0 validation error(s)`.
- `i2-off-emu` (`RC_IOP=emu;RC_AUDIO=emu`) and `i2-off-ini` (`iop=emu`, `audio_engine=emu` in settings.ini): both
  `[settings] sound engine emu unavailable (built without the IOP emulator, RC_IOP_EMULATOR=OFF): using native` and
  `[settings] iop=emu unavailable (...): using host`, then the same host run; the race goes on.
- Pads (`i2-off-pad`, the PC1 script through the front end into a championship race): against P3's `p3-pad-usa` 0 of
  4279 snapshots differ, against I1's `i1-pad-usa` 0 of 8340; the reads after them identical.
- Saves (`i2-m1-usa-i2off`, `i2-m3-usa-i2off`: Save Game; Track Editor save and load): card trees byte-identical to
  C2's, I1's and 0.3's (`usa-c2b`, `usa-i1`, `usa-rel03`); card traces' commands, results and hashes identical to
  I1's apart from the card root's build folder.

**Final A/B on the normal builds** (emulator linked; build-decomp and build-eu rebuilt with this batch):
- Defaults: with no settings.ini (`i2-defaults-usa`, `-eu`) the run is `[settings] sound engine: native` and `[iop]
  host`. The game writes settings.ini only when a setting is changed (as before).
- Pads, USA (`i2-pad-usa`, host): against `p3-pad-usa` 0 of 4279 snapshots differ, against `i1-pad-usa` 0 of 8340;
  reads identical; `[iop-stats] mode=host ... instructions=0`.
- Card, USA, the whole matrix in both modes (`i2-m<step>-usa-i2`, `-i2emu`; m1 save, m2 overwrite, m4 load, m3 Track
  Editor, m5 card 2): all ten trees byte-identical to C2's (`usa-c2b-*`); card traces (`--card --ops`) identical to
  I1's step by step; the emu runs logged `[iop] emu` and 1541 IOP instructions as in PC1.
- Pads, Europe (`i2-pad-eu`, host): against `p3-pad-eu` 0 of 3560 snapshots differ, against `i1-pad-eu2` 0 of 6963;
  reads identical (against `i1-pad-eu`, which booted a field early, the known 12 one-frame shifts).
- Card, Europe, the whole matrix in both modes (`i2-m<step>-eu-i2`, `-i2emu`): all ten trees byte-identical to C2's
  (`eu-c2b-*`); card traces identical to I1's quiet-machine runs (`i1-m*-eu-i1q`). Every run's `[settings]` line
  named its own folder; no run hung or was left running.
- A fresh settings.ini (`i2-iniw-usa` on build-decomp, `i2-iniw-off` on build-iopoff: none at start, then Game
  Options > Display, one row changed and back): the written file holds `audio_engine=native` and `iop=host`, each
  under its comment.
- Sound, level 1 race with the autopilot, three host and three `RC_IOP=emu` runs per version (native sound in both;
  `i2-snd-<usa|eu>-<host|emu>-<a|b|c>`, compared in `i2-snd-<v>-<a|b|c>.cmp`): emu against host, RMS per second
  median / 90th percentile, against the six same-mode pairs as the floor:
  - USA: pairs a, b, c 0.67 / 2.61, 0.98 / 2.69, 0.73 / 2.14 dB; floor host/host 0.61-0.72 / 1.98-2.18, emu/emu
    0.56-0.72 / 2.27-2.76. Pair a: "PASS within the run-to-run floor"; pair b's median 0.01 dB over the floor's
    allowance (0.72 + 0.25), pair c inside. The windows with the same samples (the countdown) 0.04-0.07 dB.
  - Europe: pairs a, b, c 0.63 / 2.40, 0.88 / 2.86, 0.56 / 2.48 dB, all inside the floor's allowance (host/host
    0.67-0.88 / 2.24-2.55, emu/emu 0.55-0.81 / 2.11-2.14; + 0.25 / + 0.5). The tool fails pair a only on isolated
    clicks (11 against 6, the floor's spread 3). The band under 47 Hz (engine rumble), I1's open point: bias +0.05,
    -1.57, -0.76 dB in the three pairs (USA -0.54, +1.30): it swings with the race, leaning low on host in Europe in
    two of three pairs and in I1's; left as run-to-run spread, since no sound code differs between the modes.
  - The isolated clicks are race content, not the IOP mode: they come in trains at one place of a race (USA host-a
    23 between 52 and 64 s, about every 0.64 s; host-b 27 between 34 and 38 s), and their counts swing between runs
    of either mode (I1's Europe emu run had 145, its host runs 20-23; here USA host 23/27/5, emu 3-5; Europe host
    10-13, emu 5-7). Both modes run the same native sound path; the IOP mode changes no sound code.
  - Verdict: the host IOP mode's sound over a whole race matches `RC_IOP=emu` within the run-to-run floor on both
    versions (RMS and bands); I1's open point is closed.

Scripts (scratch `b8`): `i2-run.sh` (run.sh with `BUILD=`, `NOINI=1` and a check that session.log's `[settings]`
line names the run's own folder), `i2-pcrun.sh`, `i2-pcrun-emu.sh`, `i2-pcrun-off.sh`, `i2-matrix.sh`, `i2-off.sh`,
`i2-on.sh <usa|eu>`, `i2-iniw.sh`, `i2-cmp.sh <usa|eu>`; output `i2-all.out`, `i2-post.out`.

**Left open / for the user.**
- In the OFF build a later menu change writes settings.ini with `iop=host` and `audio_engine=native` (the fallback is
  applied to the live settings, as the env overrides are). Harmless in a build that has no emulator.
- Release default kept ON (decision 11). Switching the release to OFF would remove `RC_AUDIO=emu`, the documented
  fallback sound engine (docs/AUDIO.md), for players; that belongs with retiring `RC_AUDIO=emu` (0.5 or later).

## Quit Game on the main menu (2026-12-10)

The game has no way to quit (a console game): only the window's close button, not available in fullscreen. The front
end's main menu now ends with **Quit Game** (Quitter le jeu, Spiel beenden, Salir del juego), after Game Options. It
opens a page in the main menu's own look asking "Are you sure?" with **No** (selected each time the page opens) and
**Yes**. No, or Triangle, goes back to the main menu (whose highlight goes back to its first item, as the game does on
leaving any of its pages); Yes ends the game.

- **Texts.** The question follows the game's own Track Editor prompt in each language ("Etes-vous sûr de vouloir
  ...", the Du-form of "Möchtest Du wirklich ...", "¿Seguro que quieres ...?"): Are you sure? / Etes-vous sûr? /
  Bist Du sicher? / ¿Seguro?. No and Yes are copied at each install from the front end's own (the memory card messages' items, tags
  0x10000626 and 0x10000625). The front end's font: Latin-1's accented small letters 0x40 lower (0xF9-0xFC 0x3F
  lower), 0xC1 the inverted question mark; the game writes "¡" as "i".
- **How (`rc_enhance_menu.cpp`, PageQuit).** At each front-end install the main menu (the menu one of whose items opens
  Game Options) gets a link item (a copy of its Game Options item) to a page modelled on the main menu. No is an item
  flagged 0x10, which the menu code takes as Back; Yes is an item with only a tag (0x10000ff0, in none of the game's
  tables: ParseSelectionTags and SelectionTest ignore it), left as the execute code until the menu's next pass;
  `enhance::poll()` sees it at the start of the next front-end frame and calls `ps2_host_display::requestQuit()`.
- **Same way out as the window's close button** (`ps2_runtime.cpp`, `ps2_display_options.h`): both window loops (the
  host platform's, Vulkan, and raylib's, OpenGL) check `quitRequested()` beside `WindowShouldClose()` / the platform's
  close event / the `PS2X_PAD_LIVE` "quit" line (and in their minimized branches), so the same teardown runs: runtime
  stop, game thread joined, IOP report, hosts shut down, exit code 0, `[run] window close requested` and
  `[run] exiting loop`. Settings are saved when changed, not at exit; the main menu runs no card operation (the
  load/save screens stop the menus); the card host's writes are atomic with backups ("Pads and card C2").
- Not added to the pause menu, the Track Editor's menus or the two-player menus.
- `RC_MENU_DUMP` also prints each page's dialog text, whole, in its four languages (`front_menu.cpp`).

Checked (runs `qg-*` under the session scratchpad `b8`; virtual pads, scratch APPDATA, `PS2X_VRR=0;PS2X_VSYNC=off`):
- Quit (`qg-usa-vk`, `qg-usa-gl`, `qg-eu-de-vk`, `qg-eu-fr-gl`, `qg-eu-es-vk`): Quit Game is the main menu's last
  row; its page opens on No; No goes back to the main menu; the page opens on No again after Yes was highlighted and
  Triangle went back; Yes ends the game within a second: `[enhance] Quit Game: Yes`, `[vk-host] closed ... 0
  validation error(s)` (Vulkan), `[run] window close requested`, `[run] exiting loop`, process exit code 0 (taken
  from the process itself), settings.ini byte-identical to the one the run started with. Vulkan and OpenGL
  (`RC_RENDERER=gs`) in both versions; Europe in German, French and Spanish shows the translated item and page.
- Not changed (`qg-reg-usa`, `qg-reg-eu` in German): Game Options (Display page and the others), Race! > Multiplayer
  Race into the two-player car select, the Track Editor's own "Are you sure you want to go to the ... Track Editor?"
  (OK/Cancel) and the editor itself.
- The confirmation page shows the main menu's prompts (Select, Move): the main menu has no Back prompt; Triangle works.
  (Since 2026-12-16 it has Back, and the highlight returns to Quit Game: "Quit Game page: highlight, Back prompt, the
  Spanish question".)

## Cup end off the podium (2026-12-11)
The Vulkan screens check (main's NOTES, "Not the renderer, both paths: no menu after the cup") saw the front end stay
at the trophy stand with no menu after the Bronze Cup's last race. Reproduced on the 0.4 release build and found to be a
port bug of the "Cars in a race" enhancement (up to 12 cars, `rc_cars.h`), not the original's behaviour and not the
test's pressing.

- **Cause.** `Vfx2PodiumInitialise` (`decomp/src/visfx5.cpp`) reads each podium car's model and player type from
  `aiVarG.raceOrder` (`aiVarG + 4 + 12 i`, +4 `modelType`, +5 `playerType`). Since the race order moved to the
  extension block (`cars::kRaceOrder`, 0x4F8000), nothing writes the old table: it reads 0, so every car's model is
  `0 - 1 = -1`, and its definition `pFELevelData->carDef[-1]` is the word before the table, `pFELevelData->pPaths`. The
  podium then writes each car's start position (x, y, z at def +8 / +0xc / +0x10) over `pPaths[2..4]`: the camera path
  from the podium to the menus and the list's terminating 0. The cars come from that bogus definition (the empty
  pedestals). When the podium hands over (`HandoverToFE`, X or the count reaching 0x100), `PathCopy(pPaths[2])` copies
  from 0xfffffdf3 (a coordinate), an empty path, so the camera never leaves the trophy stand (path `b7`), the end
  callback `PathPilotEndCallbackHOP` that brings the menus back never runs, and the front end stays at `active` 4 for
  good. Not specific to finishing off the podium: a top-3 finish takes the same path.
- **Evidence.** `cup-r04-b` (USA 0.4 release build, Vulkan, autopilot 6th): an `RC_RAMDUMP` 60000 frames into the
  front end after the cup: `frontEndVarG` active 4, status 2, `iResultTrigger` 0 (the handover ran), path current
  `0x100000b7` final `0x100000da`, constructed path length 0; `pPaths` = { 0x1a21860 (ef ed e6), 0x1a21830 (bb .. b7),
  0xfffffdf3, 0x4196, 0xffffe78a } (x -525, y 0x4fe + 0x3c98, z -6262: a start position); `aiVarG.raceOrder` all 0,
  `cars::kRaceOrder` holding the cup's ranking (player 1 6th, `modelType` 4).
- **Original behaviour.** The PS2 game reads `raceOrder` from `aiVarG`, which its race end leaves filled, so its
  models are 1-0x26 and `pPaths` is never written; the handover flies the camera to the menus (or X does once the count
  is under 0xdab). The test's X every 5 s was right.
- **0.3.0 has it too.** `cup-v030` (the official v0.3.0 package's USA exe, scratch APPDATA/LOCALAPPDATA, OpenGL, the
  same drive, autopilot 6th): the dump 60000 frames into the front end shows the same state byte for byte in the
  fields above (active 4, path b7 -> da with an empty constructed path, `pPaths[2]` = 0xfffffdf3). The enhancement
  (commit e1674ab, "Cars in a race") is in v0.3.0.
- **Fix.** `Vfx2PodiumInitialise` reads `modelType` / `playerType` from `cars::kRaceOrderEntry(i) + 4 / + 5`. Its
  random comparison set-up (`decomp/src/object_fuzz.cpp`, `vfxPodium`) writes the same bytes there as in `aiVarG`, so
  the decomp and the recompiled original (which reads `aiVarG`) still see the same race order.
- **Check.** `cup-r04-fix` (USA 0.4 release build with the fix): after the 6th race the front end came back to the
  menus (shot: the front end with its menu prompts) and the X presses started the next Bronze Cup (levels 2, 3, 5, 1,
  4 loaded again).
  `cup-r04-fix2` (USA, shots every 5 s from the last race): podium with fireworks, then Race Menu > Championship >
  Bronze Cup > confirm and the next cup's first race. `cup-r04eu-fix` (Europe 0.4 build with the fix, cup finished
  4th, off the podium): the three computer cars on the pedestals and the player's car in front with the "4", then the
  menus and the next cup. `cup-fuzz` (USA, `RC_SHADOW_FUZZ=400 RC_SHADOW_ONLY=Vfx2PodiumInitialise`): "40 inputs, 0
  mismatches".
- Test method: `scratchpad/cup/cup-run.sh` (fork-rel04's `tools\play.ps1` with `RC_GAME_BUILD`, or the extracted 0.3.0
  package), `RC_TEST_AUTOPILOT=1`, X every 5 s from boot (the default items lead into the Bronze Cup), `PS2X_VRR=0
  PS2X_VSYNC=off`, `RC_RAMDUMP` / `RC_RAMDUMP_FRAME=60000` for the state (it writes once and ends the game), read with
  `cup/rd.py` and `cup/rd2.py`.

## Where to resume (2026-11-12)

**Renderer (2026-11-22): P1 step 8 batch 4 (live 3D) is built** ("Live 3D" above; `RENDERER_3D_DESIGN.md` 20;
`RENDERER_PLAN.md` item 8). `RC_RENDERER=vk RC_VK_PICTURE=native` draws the whole picture natively and it is proven equal
to the reference (the live lists byte for byte, the chained replay of the sessions, screenshots); K2's GPU time live is
0.3-1.7 ms a kick at the clock the game runs at (the GPU in P0 because the emulated GS's hardware renderer shares it;
alone, the driver stays in P8 and level 21 takes 11.9 ms a kick: U3 to be timed again at P2's frame rate). Open: the frame rate (16-41 fps wherever 3D is drawn: the C++ VU1 references on the EE
thread, U2), so `gs` stays the default; that is P2's (step 9 replaces the references by shader batches, step 10 is the
performance pass). Also open from this batch: the podium, results and more two-player scenes (no recording reaches them; a hand-made
recording of a won race, and a second pad in the replay or a split-screen `RC_BOOT_LEVEL`, would). The re-referencing originals under `frame-dumps/pre-r/`
(6.5 GB) can go now that step 8's checks are done.

**Renderer, next (2026-11-22): P2 step 9 (`RENDERER_P2_DESIGN.md`; the user chose U4 = A, U5 yes, U6 not in exact
mode) is being built; batch 1 (the lean references) is done** (its section 15). `decomp/vu1` builds twice:
`rc_vu1_ref` / the game (strict, `rc::vu1`, objects byte-identical to before) and `rc_vu1_lean` (`rc::vu1l`,
`vu_lean.h`: the host's operations under MXCSR RZ + FTZ + DAZ, `vu1l::run` sets the mode); `rc_vu1_test` is check
(s) (0 differ); `rc_replay <dump> --consumer vif --verify --vu1 lean` passes the 67 and the fourteen beside the
machine; the references take half the time (16.8 against 33.6 ms a cycle on level 18). A third MADD fall-back was
found and added (an exact cancellation after an inexact product); batch 3 must add it to `fastTrdr`. **Batch 2
(triangles straight into the list) is done too** (design section 16): `FrameReader::Options::fast` = the lean
references + direct entries + `Gif2dReader::path1Triangle` (triangle packets recognised by their tag go into the
list without the walker, NLOOP 0 flushes dropped) + the CLUT memo (the same TEX0 again; each palette's load values
kept until GS memory changes; the cache's palette check skipped while the CLUT buffer's version is unchanged) + the
state-packet memo; no PATH1 hash. **Check (e): `rc_replay <dump> --consumer lists [--from-reset] [--quiet]`** (the
fast reader against the strict one: lists byte for byte, register file every kick, six lanes every run): 67 / 67
exact dumps and 17 / 17 live dumps (`--from-reset`) PASS; faults `--fault adc|clut-memo|state-memo:<cycle>` fail
(clut-memo only where palettes are re-uploaded: `s5/front`, `s5/boot`). The GIF walk and list fell to 0.39-0.54 of
before (level 18: 14.2 to 5.6 ms a cycle). Live: `RC_VK_READER=fast` opts in (default strict); a fast session on
level 17 matched the strict reader off-line on 800 / 800 lists, 16.6 ms a cycle on the EE thread (P1: 35.1). `rc_replay
--consumer vif --reader fast` times it. **Batch 3 (the track's fast path) is done too** (design section 17): `render/shape/`
(`rc_shape`, `rc::shape::runTrdr`: TRdr entry 0 in SSE with the three MADD fall-backs, hard and odd triangles through
the lean build's exported `trdrStep`, quick triangles into the list by `Gif2dReader::feedPath1Triangle`, `vi11` and the
flushes kept, extra lanes poisoned, runs over 0x180 quadwords declined); `FrameReader::Options::fastPaths` (on under
`fast`, so `RC_VK_READER=fast` has it). Check (e) 67 / 67 and 18 / 18 live PASS, faults `--fault bias|fused|round-x|
edge-two|hard-quick` fail; the reader 0.63-0.81 of batch 2's off-line (level 18: 26.0 to 17.0 ms a cycle); live fast
on level 18 matched the strict reader on 800 / 800 lists at 18.2 ms a cycle on the EE thread. `rc_replay --consumer vif
--reader fast-nopaths` times batch 2's reader. **Batch 4 (env, skin, TERdr) is done too** (design section 18):
`render/shape/fast_track.h` runs TRdr 0, Env 0 / 0x78 and TERdr 0 as one template (Env: the colours' integers, or under
the environment map the corner pass in SSE and the run's last triangle to the lean step; TERdr: the lighting in SSE, its
VF24-VF30 reloaded), `fast_skin.cpp` the skin program (bone transforms in SSE, every run's last triangle to the step);
only water (by design) and the direct entries run otherwise. Check (e) 67 / 67 and 18 / 18 live PASS, the new faults
(`--fault <name>@env|skin|terdr`, `last-step`, `lit-regs`) fail where the data can show them (bias on Env and TERdr and
edge-two on Env and skin cannot: no such triangles); `rc_replay --consumer vk --verify --reader fast` 67 / 67 PASS; live
fast on level 18: 800 / 800 lists equal the strict reader's, 16.8 ms a cycle on the EE thread. Off-line the reader is
0.80-0.92 of batch 3's (level 18 15.0 ms a cycle); water is 8-19% of it and not what keeps level 18 over 12 ms (the GIF
side is). **Batch 5 (TOPS views, then the GIF side) is done too** (design section 19): the fast reader reads a run's
input in place from the RAM view (`Vif1Reader::Options::views`: TOPS-relative UNPACKs as views, a run's input as
segments, a hard triangle's ten quadwords copied in, everything copied in before register blocks, references, direct
entries, skin runs and at the kick's end), leaves the chain walk's stream hash out and recognises uploaded programs by
comparing bytes; then `primitive()`'s statistics loops, a lean cull (`gsTriBounds`), packets kicked in place
(`kickPacket`) and sampled sink timing. Check (e) 67 / 67 and 20 / 20 live PASS, faults `view-hard`, `view-ref`, `cull`,
`kick-cut` fail; the strict reader's (a), (b) 67 / 67; live fast on level 18: 800 / 800 lists equal, 13.3 ms a cycle on
the EE thread (batch 4: 16.8). Off-line the reader is 0.80-0.91 of batch 4's (level 18 12.3 ms, VIF walk 2.9 to 0.8),
but the views themselves are neutral here (what paid was the hash): `rc_replay vif --reader fast-noviews` times without
them. Level 18 is still about 1.3 ms over section 10's 12 ms live; every other timed scene fits. **Batch 6 (the reader's
thread) is done too** (design section 20): `rc::live::KickQueue` (`render/live/kick_queue.*`) queues each event on the
EE thread (a kick with the pages its stream touches that are new or changed, from its own `PageTracker`) for a reader
thread (`rc-reader`) that keeps an `rc::rec::RamImage` (`render/record/ram_image.*`, also the dump reader's) and drives
the live reader; the EE thread waits at a cycle close when more than two closed cycles are waiting (8.3).
`RC_VK_READER_THREAD=0` keeps the reader on the EE thread, `RC_VK_READER_VIEWS=0` turns the TOPS views off,
`RC_VK_READER_TEST_DELAY_MS` slows the reader (a test). `DLST` from any thread (the capture drains its live consumers
before closing a dump; chunks are matched by cycle). Live check 20 / 20 both ways (27,200 lists equal to the strict
reader's), the delay test (299 waits, 299 late chunks, all equal), TSan on `rc_replay live2d --reader-thread --no-gpu`
(`build-tsan/`; NVIDIA's driver cannot run under it) 0 reports, its planted fault 79. Live: the front end and the
Track Editor 60 / 50 fps; the race levels 37-46 fps with 0-16 waits and the same within noise with the reader on the
EE thread, so the reader is no longer what limits them; the EE thread's share 1.0-1.35 ms (level 18 2.0-2.1), the
reader thread 8.3-16.9 ms a cycle (1.1-1.3 times its EE-thread time). **Next: batch 7** (frame rates and U3): what
holds the race levels (the emulated GS still rasterises under `vk`; per-thread CPU), then whether level 18 needs a
reader lever (the track's near-plane hard triangles, water's first pass). **Batch 7 (2026-11-22, cut short by the goal change to an enhanced recomp; tag `decomp-exact-2026-11-22`)**: design section 21. `tools/perf_scene.sh` / `perf_sample.py` / `perf_table.py` time a scene with per-thread CPU and the GPU clock; `tools/tedit_walk.py 1 0 loop,race` builds a closed ring by hand and reaches the Track Editor's race (USA and Europe, 60 / 50 fps). Races run 39-49 fps under `vk` and under `gs` alike: the emulated GS's thread (hardware renderer) holds a core and the GPU is 86-99% busy, the native list 1-2.5 ms. `RC_GS_NO_RASTER=1` (CPU backend skips rasterising) exists but every CPU-backend run grows to ~12 GB RSS and swaps (cause not found), so the GS-off frame rate is unmeasured; with the GPU otherwise idle K2 is 10-16 ms a kick at 300 MHz (U7). Next: emulated GS off under `vk` (find the growth first). The measurements are `rc_replay <dump> --consumer shapestat` ("Shape survey"
above). The rest of this section is the decompilation's.

305 of 2,486 functions native on 2026-11-12 (1510 on 2026-11-18, after the FRONT batch at the end of this section, 1710 after TEDIT part 2, 1730 on 2026-11-19 after LEFTOVERS: every function of the game's own source files is native, only the SDK and C libraries remain; 1,653 of them registered in the Europe build, see "Europe version"). Done since 2026-11-10: collision, route nodes, AI (all) and the smaller PLAYER functions, and the renderer from the DMA chain up: RDRSTATE, RDR, RDRPOLY, RDR_SHAPE, RDR_SKIN, RDR_WATER, RDRALPHA, RDR_PARTICLE, SPRITE and most of GFX_P2, with the SDK's VIF packet library and three libvu0 helpers.

Next: the rest of GFX_P2 and GFX_TEX (these call the SDK's GS library: replace it or use guest_call), then VISFX (the effects: the largest unit of game code, and what the remaining PLAYER and CARCOL functions wait on). Before writing each function, run `tools/asm_facts.py NAME` for its addresses, globals, calls and frame.

The speedometer flash is fixed (2026-12-06, see "Speedometer bar flashed to full" above: the VU multiply's operands, not a race). Unchecked for lack of real calls: the skin renderer, the shiny-pass and Track Editor shape paths (the Track Editor one has random inputs), `RdrTri`, rain particles, the player functions in a real race. A light play test (`RC_SHADOW_FIRST=0`, `RC_SHADOW_RATE=2`, rare functions in `RC_SHADOW_ALWAYS`, `PLAY_BINARY` copy) covers them without slowing the game much.

Delegation (see AGENT_USAGE.md): Sonnet for runs, measurements and tooling; ask the user before using Fable.

VISFX third batch (2026-11-13, `src/visfx.cpp`, `src/visfx2.cpp`, `src/visfx3.cpp`, `src/visfx_fuzz.cpp`, Sonnet): 39 more functions native: level set-up and tear-down (`VfxLvlInit`, `VfxLvlTerm`, `Vfx2TSFXLvlInit/Term`), `VfxRender`, `VfxAddNewPlace`, `VfxCarAerialPoi/Val`, `Vfx2AddTSFX`, `Vfx2UpdateTSFX`, the spark, rocket, explosion, car-smoke, take-terror, blast and oil handlers and renderers, and the scenery handlers and renderers (steam, monkey, volcano, jungle fire, sci-fi rocket, smoking, feathers, bees, flies, gulls, tumbleweed, skull fart, car right, target), plus fuzz setups for `VfxDelete` and `VfxHandOverFXDelete` (40 whole-RAM inputs each, 0 differences). Levels 18, 5, 17, 20 with every VISFX name in `RC_SHADOW_ALWAYS` (about 28,000 to 30,000 comparisons each): 0 mismatches except two timer hits (below); random inputs (500 each, 40 for the heap ones, level 5): 0 mismatches except the same timer. Live calls (18/5/17/20): `VfxRender` 236/532/480/367, `Vfx2UpdateTSFX` 322/737/777/954, `VfxDelete` 1/3/4/2, `VfxLvlInit`, `VfxLvlTerm`, `Vfx2TSFXLvlInit/Term` 1 to 2 each. All the handlers and renderers are random-input only (no demo race draws them), `VfxCallHandlers`, `VfxRender` and `VfxTerm` are live only (`VfxTerm`, `VfxCallHandlers` NOFUZZ), `VfxHandOverFXDelete`, `VfxAddNewPlace`, `Vfx2AddTSFX` are fuzz only.
- Not registered, left recompiled: `Vfx2CloudCarouselCar` (the carousel car's cloud; registered 2026-11-19, see LEFTOVERS). Its second sprite reads a stale stack word (the quad's fourth lane) that `sinf`'s callees saved, and the native one cannot reproduce it unless the stack below was already as the original leaves it: it passes 500 random inputs alone and fails every input after another function, with the quad's w lanes differing.
- Timer noise: `sysTimerVarG.tickTime` (0x31ff40) changes with wall-clock time, so a long function (`VfxRender`, `VfxRenderer_BlastLightning`, which calls the lightning drawer) now and then differs there only (1 of 236 on level 18, 1 of 500 in the random test, a different input each run). Not a decompilation difference.
- Harness fixes: (1) the random test restores the dead stack below $sp before the native run, so the native finds the stale words the original found, not what the original's run left (it caused false mismatches in functions with stale stack reads). (2) `RC_SHADOW_DIFFS=1` also lists the first differing bytes of a random input's scratch and globals (`FUZZ SCRATCH`, `FUZZ GLOBAL`). (3) The fuzz only advances while a compared function is called, so a run limited by `RC_SHADOW_ONLY` to rarely called functions never starts it: include a hot one (`VfxSortFunc`, in `RC_SHADOW_ALWAYS`).
- Fuzz setup bug found: the sprite quad was placed on the effect object, so the sprite's UV writes overwrote the particle ring header and the renderers' loops ran forever (a hang, then a jump to a wild address). The quad now has its own area (`kQuad`). Setups for functions reading a car's render object now use a copy in scratch: the game's own is rewritten once the race is over.
VISFX fourth batch (2026-11-13, `src/visfx4.cpp` (VISFX), `src/visfx5.cpp` (VISFX2), `src/visfx_fuzz.cpp`, Sonnet): 30 more functions native: the heat ray aerial, kaboom, firework, invincible, arm cannon, car fire handlers; the car fire, arm cannon, barge oil, kaboom, wheel dust, heat ray damage, firework and car rocket renderers; the scenery renderers (monkey smoke, big volcano, fountain, Moby Dick, pipe steam, sci-fi bubbles, sci-fi steam, smoking, gargoyle, car right, sci-fi rocket and its old version, cartoon train smoke, skull wave) and the cartoon train smoke and finish position handlers. Every one passes 400 to 500 random inputs (setups share `sceneryRenderer`/`scatterParticles` in `visfx_fuzz.cpp`); the arm cannon and car rocket renderers draw the level's real cannon-ball and rocket shapes (`pWEPcanball` +0x84, `pWEProcket` +0x88 of the effects resource) in the random test. Traps found: a function that ends in `j VfxSortPos` / `j VfxCarSortPos` / `j VfxPS2SpriteRotated3D` (Firework, CarFire, BargeOil, Kaboom, Firework renderer) has already popped its frame, so the stale lane is in a 0x20 frame, not the two frames together, and the last sprite must be drawn outside the `GuestFrame` scope; the MobyDick and Gargoyle spout offsets are added in 16 bits; Fountain/MobyDick lives are 32-bit (`lw`), the others 16-bit; `Vfx2Renderer_SkullWave` divides by the ring's mask (`(i+1) % mask`, not `& mask`, and a zero mask traps) and its quad's w lanes come from `vuCentre`'s stack word (using a `GuestFrame` and the frame's own local gets that for free); `sceVu0ScaleVectorXYZ` keeps the source's w lane. Dead locals the original stores on the stack (the `svPosition` copies) are not reproduced and the compare does not need them.
- Verification of the fourth batch (all 145 VISFX names in `RC_SHADOW_ALWAYS`): live calls on levels 18, 17, 20 (300 s, no random test): 27,690, 25,352 and 27,989 comparisons, 0 mismatches except one timer hit on level 20 (`VfxRender`, 0x31ff40). Random test on level 5, 500 inputs each: 0 mismatches, except `VfxRenderer_BlastLightning` at 0x31ff40 now and then (timer). None of the 30 new functions is called by a demo race: they are random-input only. The random test only advances while compared functions are called, so a run over all 145 names stalls after about 120 functions once the demo race ends; run the rest as a second `RC_SHADOW_ONLY` list.
- Harness and setup fixes (fourth batch): (1) `ai_fuzz.cpp` `Rng::below` divided by zero (SIGFPE, a core dump of the whole game) for a node whose bounds are one short of empty or when the race was gone; it now gives 0. (2) The race's object list holds things that are not cars, and `aiCar` copies them as if they were (pDef null or garbage); with garbage pointers beyond the 32 MB of RAM the original wraps the address and a native function reads other host memory, so `VfxRenderer_WheelDust` showed 54 mismatches that were not logic differences. `buildCar` in `visfx_fuzz.cpp` now falls back to a car of zeroes with sane pointers when `aiCar` did not make a real car (`RC_FUZZ_FAKECAR=1` forces it). (3) The mismatch line prints `sp=`. (4) `shadow.sh` leaves the game running until its timeout: never start a second run while the first one's seconds have not passed (a second instance wipes the shared sandbox).
VISFX fifth batch (2026-11-13, `src/visfx4.cpp` (VISFX), `src/visfx5.cpp` (VISFX2, VISFX3), `src/visfx_fuzz.cpp`, Sonnet): 24 more functions native: handlers `VfxHandler_Bomb`, `VfxHandler_WheelDust`, `VfxHandler_SpeedUp`, `VfxHandler_BoostSpeedUp`, `VfxHandler_HeatRayDamage`, `Vfx2Handler_Feathers`, `Vfx2Handler_Bees`, `Vfx2Handler_Flies`, `Vfx2Handler_TTclock`; renderers `VfxRenderer_OilDump`, `_SpeedUp`, `_CarRespawn`, `_CarChangeOver`, `_SargeLights`, `_CarSkidMark`, `_Quake`, `Vfx2Renderer_UFOBurner`, `_LavaSpit`, `_RouteFinder`, `_TTclock`, `_Cannon`, `_JungleFire`, `Vfx3Renderer_RocketCar`; and `VfxDrawLightningBetween` (recursive; the native one nests a `GuestFrame` per level). Not ported: `Vfx2PodiumInitialise` (creates the podium's cars through `ObjectCreate` from the front end's car definitions and the level's start data; no demo race reaches it, a random test would need a whole front end, and its not-first-to-third path uses `$s1` from the previous pass or the caller, which Ghidra shows as `unaff_s1_lo`). It stays recompiled; the reason is in a comment in `visfx5.cpp`.
- Traps found: (1) In Ghidra's `sVfx_Object`/`sVfx_TSFX` arrays `mem[N].field` is `N * 0x40 + field`, and the first field (`Next`) is at 0, `Prev` at 4, `Handler` at 8, `Renderer` at 0xc, `pTOBInst` at 0x10, so the ring header is `(int)&mem[1].Next + 0..3` and the particles start at `&mem[1].Prev` (+0x44); the car of the route-finder renderer is `lw 0x40`, not 0x44 (the pseudo-C `mem[1].Next` hid that). `mem[0xb].Prev` = +0x2c4, `mem[0x19].Prev` = +0x644. (2) Calls to `VfxPS2SpriteRotated3D` need the original's frame (`GuestFrame`) even when the function has no locals of its own: the sprite's quad copies a stale stack word, and `Vfx2Renderer_LavaSpit` showed it (the quad's lanes differed). Handlers that only use `sceVu0ITOF0Vector` on a local stay frameless and use `stale_stack` (`sortPosFromInts` etc.). (3) The speed-up, boost speed-up and heat ray damage handlers copy a local `svOffset` (3 shorts written) to the particle with ldl/ldr/sdl/sdr, so the particle's halfword at +6 is a word of the stack (`stale_stack<uint16_t>(frame, 6)`). (4) `Vfx2Handler_Bees`/`Flies` fill only 31 of the ring's particles (15 passes of two from +0x58) but claim 0x3f (bees) or 0x1f (flies) in use; the rest are whatever was in the buffer, and the movers walk them: a game bug, copied faithfully. (5) `VfxHandler_BoostSpeedUp` differs from `VfxHandler_SpeedUp` in the puff life (+10, not +8) and in not setting the life to 1 when it reaches 0. (6) `VfxRenderer_Quake` divides by the ring's mask like the skull wave (`%`, a zero mask traps); the fuzz setup never gives it a zero. (7) The recompiled `Vfx2Renderer_TTclock` calls `TimerGet(&mainVarG.gameTimer)`: `mainVarG.gameTimer` (0x1ed914) and the sprite angle derived from it differ by one tick in about 2% of random inputs (the two runs happen a moment apart): a timer artefact like `sysTimerVarG.tickTime`, not a logic difference. (8) `VfxCarSkidMark` is the one of these that demo races call (838 comparisons on level 5, 0 differences).
- Harness change: random-test inputs did not vary the stale stack words (a stack that is all the same gives the right answer to a wrong frame size or offset: a mutation test of the wheel dust handler's sort-position lane and the speed-up's pad lane passed with 200 inputs). `setArg(ctx, 0, ...)` in `visfx_fuzz.cpp` now fills the 0x400 bytes below `$sp` with random words (`scrambleStack`) for every VISFX setup; the same mutations now give 100, 42 and 31 mismatches in 100 inputs. The earlier 145 functions pass with the random stack too (level 5, 200 to 300 inputs).
VISFX sixth batch (2026-11-13, `src/visfx6.cpp` (VISFX), `src/visfx7.cpp` (VISFX2, VISFX3), `src/visfx_fuzz.cpp`, Sonnet draft finished by Fable): 22 more functions native: `VfxSetupCameraMatrix`, `Vfx3Glint`, handlers `VfxHandler_CarAerialRibbon`, `_WaterBallFlying`, `_CarRocket`, `Vfx2Handler_Bats`, `_SciFiBubbles`, `_Cannon`, renderers `VfxRenderer_CarHeatRayAerial`, `_Quake2`, `_WaterSploosh`, `_OilSlick`, `_Aerial`, `_SpinPickup`, `_ReadySteadyGo`, `_RocketSmoke`, `_WaterBallFlying`, `_CarSplash`, `Vfx2Renderer_LightFlare`, `_LightCandle`, `_Butterflies`, `_PirateLava`. Random inputs (300 each, levels 17 and 20): 0 mismatches, except one `Vfx3Glint` input on level 17 in a run whose step was cut short and resumed (not reproduced: 600 inputs alone on level 17 pass, and so do its live calls). Sampled live calls on levels 17, 20, 5: 0 mismatches. Called by demo races: the camera set-up, glint, aerial, spin pickup, light flare, sci-fi bubbles (level 20), water sploosh, car splash, water ball handler and renderer, rocket smoke, car rocket handler, heat ray aerial renderer (level 17), oil slick (level 5); the other eight are random-input only.
- Harness bug fixed: the scratchpad (0x70000000, 16 KB) is not in the 32 MB RAM image, so a comparison neither put it back before the native run nor compared it, and the game's effects keep their sprite record (0x70000000) and quad (`pGT4`, 0x70000030) there. The native run therefore started with the quad as the original's run left it: wrong texture coordinates for ribbons drawn before the first sprite (`VfxRenderer_WaterSploosh` 2 of 258 live calls on level 17, `VfxRenderer_CarSplash`, and the earlier `VfxRenderer_BlastMoonrover` 5 of 5), not a decompilation difference. `rc_decomp.cpp` now saves, restores and compares the scratchpad in live and random comparisons (`Scratchpad`). Not compared: the quad's four w lanes. The sprite drawing adds a stale stack word to them, often a register that a recompiled function saved in an earlier call and a native one never saves, so they cannot match across calls (`VfxRender` showed it at 0x7000003c); nothing reads them (`RdrPoly`/`RdrTri` send x, y, z and a constant 1). The same stale-word source may be all that keeps `Vfx2CloudCarouselCar` unregistered: its random setup puts the quad in scratch RAM, where the w lanes are compared; worth a retry with the quad in the scratchpad.
- A random-test step that is cut short can flood the log: one run on level 20 wrote 125 MB of `No exact recompiled function for guest PC 0xc4d0ceb9` during `Vfx3Glint` (the abandoned original's resume loop), then passed on the retry. Check the log's size before grepping it.
VISFX seventh batch (2026-11-13, `src/visfx8.cpp` (handlers, lights), `src/visfx9.cpp` (car effect renderers, shadows), `src/visfx_fuzz.cpp`, Opus): 20 more functions native: `Vfx2Handler_PirateLava`, `_LavaSpit`, `_Gulls`, `_Butterflies`, `Vfx2Renderer_LightGlow`, `_LightFlicker`, `VfxHandler_OilSlick`, `_CarChangeOver`, `_CarWaterBall`, `_CarWaterCovered`, `_ReadySteadyGo`, `Vfx3Handler_RocketCar`, `VfxRenderer_CarWaterBall`, `_TakeTerror`, `_Bomb`, `_AerialLightning`, `_DamageLightning`, `_BoatWake`, `_ShadowFoam`, `VfxRenderShadows` (NOFUZZ: no arguments, it walks the real object list). Random inputs (300 each, levels 17 and 20): 0 mismatches; a mutation check (two stale-lane frame offsets, one colour) gave 100, 100 and 28 mismatches in 100 inputs. Sampled live calls on levels 17, 20, 5, 18: 0 mismatches.
- These handlers' ring loops read head and tail with `lbu` (unsigned indexes), unlike the `lb` ones in visfx2: `visfx8.cpp` has `ringHeadU`/`ringTail`/`pushTail`/`dropParticle` for them.
- `VfxHandler_CarChangeOver` calls `ObjectCarChangeOver` (swaps the car and boat models, sound, music). Its random setup uses a target kind of 3 to 7, for which that function returns at once, so the calling paths are compared without touching the boat store.
- Functions that run a few hundred times in a demo race can go in `RC_SHADOW_ALWAYS` without slowing it much (oil slick, water ball, bomb, take terror: 160 to 550 calls, every one compared); the sampling rate is shared by all registered functions, so a rarely called one otherwise gets only its first 5 compared.
VISFX eighth batch (2026-11-13, `src/visfx10.cpp` (handlers), `src/visfx11.cpp` (renderers), `src/visfx_fuzz.cpp`, Opus): 17 more functions native. Handlers: `VfxHandler_Quake`, `_Quake2`, `_OilDump`, `_CarSkidMark`, `_WaterSploosh`, `_CarSplash`, `_BoatWake`, `_Aerial`, `_SpinPickup`, `_CarRespawn`, `_Spray`, `_GiveTerror`. Renderers: `VfxRenderer_GiveTerror`, `_CarHeatRayBlast`, `_CarWaterCovered`, `_Invincible`, `Vfx2Renderer_FinishPosition`. `lightningBolt` (visfx9) is now `vfx::lightningBolt` in `visfx.h`, shared with the give-terror renderer. Random inputs on levels 17 and 20: 300 each, or 40 whole-RAM inputs for the four that call `VfxAddNew`, sound or `ObjectWeaponAffectRemove` (`SETUP_HEAP`). 0 mismatches apart from timer artefacts (`Vfx2Renderer_FinishPosition` calls `TimerGet`: `mainVarG.gameTimer` one tick apart in 5 to 7 of 300 inputs). Sampled live compares on levels 5, 17, 20, 18: 0 mismatches.
- Under a comparison, a native callee that the original calls runs as its recompiled original, so a register the callee leaves behind (such as cosf's `$v1`) is the original's. Work out branch targets as branch address + 4 + offset*4. Misreading one is what made the first `VfxHandler_Quake2` wrong.
- `VfxHandler_WaterSploosh`'s first frame sets the tail to 63 whatever the mask is, so a random input with a smaller ring loops forever and hangs the game. Its setup forces mask 63.
VISFX complete (2026-11-13, `src/visfx12.cpp`, `src/visfx_fuzz.cpp`, Opus): the last 9 functions, the effect system's core: `VfxAddNew` (the constructor: a 0x38-way jump table at 0x3243f0; read it from the binary, since Ghidra's case bodies are right but several shared tails and stores differ from its C), `VfxUpdate`, `VfxCallRenderers`, `Vfx2RenderTSFX`, `Vfx2CallBack` (its tag binary search was turned into a table by running the original's branches on every compared constant and its neighbours), `Vfx2PodiumPlay`, `Vfx3Rain`, `VfxSkyBackdropMerge`, `VfxSkyChangeStuff`. All 237 VISFX functions are native; left recompiled: `Vfx2CloudCarouselCar` and `Vfx2PodiumInitialise` (reasons above; both native since 2026-11-19, see LEFTOVERS). All 9 have whole-RAM random setups (`SETUP_HEAP`; the draw lists, `VfxUpdate` and the sky run on the dump's real effect lists, cars and level) and pass the oracle with 10 seeds (1,600 inputs each); mutation checks failed every function (one or two planted errors each). Sampled live check of all 237 VISFX names (`RC_SHADOW_RATE=20 RC_SHADOW_FIRST=5`, 120 s): level 20, 3,275 comparisons, 0 mismatches; level 17, 3,273 comparisons, 4 in `VfxUpdate` (below). Not reached by any test: the draw lists' fallback when the sort list cannot be allocated, `VfxUpdate`'s debug key pair (pad idle), and `VfxSkyBackdropMerge` live (no sky terror in a demo race; oracle only).
- Harness gap fixed: a whole-RAM input starts from RAM as the step began, rand's state (newlib's, in the reentrancy struct) included, so every input of a `SETUP_HEAP` function drew the same random numbers (a planted error in `Vfx2PodiumPlay`'s crackle chance passed until this was fixed). `setArg(ctx, 0, ...)` now also seeds rand (`seedRand`), as do the new setups that do not call it. Every earlier VISFX setup gets it; `--all` still passes. Setups of other units with `SETUP_HEAP` and rand calls do not have it yet.
- `VfxUpdate` live artefact: inside a comparison the native run calls the native handlers, which do not spill registers to the stack as the recompiled ones do, so a stale stack word that a handler copies differs. Seen on level 17 as the `pad` lane (+6) of wheel-dust puffs (`spawnWheelPuff`, 4 a call, one per wheel; 0 in the original, 0xc6xx native); nothing reads that lane. Same kind as the quad w lanes. With `VfxUpdate` in `RC_SHADOW_ALWAYS` on level 17 one run gave 22 such mismatches (all the pad lane, `RC_SHADOW_DIFFS=1`), another 0 of 1,270 (it depends on whether a car raises wheel dust).
- Whole-RAM functions get only 40 inputs per dump; for a function with many cases (`VfxAddNew`, `Vfx2CallBack`) one planted error in a single case needed two or three seeds to show. Run new ones with several `--seed`s.
- `u8PlayerStates` words are varied through the `g_playerState` claim. Boat records and a camera record for setups now live in scratch at 0x2400 and 0x2a00.
Leftovers (2026-11-14, `src/ai.cpp`, `src/collision.cpp`, `src/physics.cpp`, setups at the end of `src/visfx_fuzz.cpp`, Opus): the 11 functions that waited on VISFX are native. PLAYER: `PlayerGetInput`, `PlayerSpawnWeapon`, `PlayerTestWeapon`, `PlayerControl`. CARCOL: `CarColColDetCars`, `CarColPostDetectProcess` (the 0x34-way material table at 0x322980, read from the binary), `ColDrawColPoly`; the old reason for leaving them (callees not native) no longer held, and the rest (sound, `AnimFindByTSOTag`) go through `guest_call`. AINODE: `AINodeUpdateFinishDistance` (now called directly by `AIUpdateObjectNode`), `AINodeRender`. FINITCAR: `FPhysLibInitTESTCarData`, `FPhysLibInitTESTCarSpheres`. All have oracle setups and pass 10 seeds; 21 planted errors (one or two per function) all fail once the setups were widened (pressure pads, stuck nodes, the wrong-way window, the lap crossings). Live (sampled, levels 18, 17, 5): `CarColColDetCars` (with `CarColPostDetectProcess` inside it) 76-2,030 compares, 0 mismatches; `AINodeUpdateFinishDistance` inside `AIControl`'s compares. Never called in a demo race (oracle only): the PLAYER functions (no human cars), `AINodeRender`, `ColDrawColPoly`, the TEST car set-up.
- Fixed after the first test: `PlayerTestWeapon` needs the original's 0x60 frame, so that `PlayerSpawnWeapon`'s weapon definition (whose last fields are stale stack, overwritten by `WeaponSpawn`) sits where it did.
- Physics bug found (`FUpdateCarWheels`): the suspension step multiplied `invMass * -(spring) * kS * kS`; the original scales by 1/4096 first (`invMass * (-(spring) * kS) * kS`). Equal except in the denormals, which a wheel long at rest reaches (the recompiled FPU keeps denormals): this was the level 18 `FPhysLibSimulation` mismatch (wheel 0 and 1 `vertVel` of the eighth car, low bytes). `FPhysLibSimulation` now has a setup (`physicsCars`: copies of the race's cars, wheels now and then decayed into the denormals) that showed it in 5 of 8 seeds (1 input in 1,000) before the fix and 0 in 32,000 after. Other `* kS * kS` chains in physics.cpp were not re-checked against the instructions.
- Harness: every whole-RAM (`SETUP_HEAP`) input now seeds rand in `fuzzCase` (not only the VISFX setups). `--all` passes (597 ok).
- Offline sound: an original that plays a sound waits for the IOP for ever, so the setups that reach sound turn it off first (`soundOff`: `sfxVarG.bInitOk` 0; the sound code is all recompiled). Offline no pad port is open either, so the pad setups open ports 0 and 1 in the runtime's pad stub once (`g_offline`, set by `installForOracle`), or the pressure paths never run. Random times must stay near the game's: a weapon's task goes into the time-sorted task list, and a time past its end marker walks off the list (the original hangs).
- `RC_ORACLE_KEEP_LOGS=1` keeps the oracle's child logs and prints where.
- Open, not from this batch: `AIControl` in `RC_SHADOW_ALWAYS` on level 5 differs in 1-4 of ~3,500 compares, a byte at +2/+6 of a heap effect (0x80 against 0, once 0xff against 0x11); it happens with `AINodeUpdateFinishDistance` recompiled too, so it predates this batch. Probably the stale-stack pad-lane kind seen in `VfxUpdate`, not confirmed.
CAMERA (2026-11-15, `src/camera.cpp`, `src/camera_fuzz.cpp`, Opus): 41 of the unit's 42 functions native, every one with an oracle setup (whole-RAM for `CameraLvlInit` and `CameraProcess`), 0 differences over seeds 0-3 (1,200 inputs each, 160 for the two whole-RAM ones); 15 planted errors (spline rounding, the Catmull-Rom basis, the tunnel step, the fov, the held-key clamp, the look-at offsets, the tag look-at scale, the scifi door test and others) all failed. Left recompiled: `CameraFollowPlayer` (7,216 bytes, the follow camera); camera.cpp has an unregistered `CameraFollowPlayer` that calls the original, so native callers use it until it is ported. Sampled live run (level 17, 120 s): `CameraProcess` 5 of 3,448 calls compared, `CameraGeneralRayCast` 5 of 6,886, `CameraSetMatrixFromLookAt` 5 of 3,443, `CameraLvlInit` 6, `CameraSetNewPath` 3, `CameraSetMode` 3: 0 mismatches. A demo race has no start-grid fly-by (and calls the cell cast only through the ray cast), so the path, debug and editor modes are oracle only.
- Fixed after the first test (3 of 41): `CameraProcess` FOLLOW mode copies the car's sMat (row-major) into the camera's mat3n (column-major) transposed; `CameraStartGridHitFirstNodeCallBack`'s fourth call is a tail call (outside its 0x40 frame); `CameraTagToPathNode` leaves its saved `$ra` in its frame (`sd $ra, 0x670`), which `CameraLvlInit`'s second camera reads as its position (`CameraLvlInitCamera`'s `pos` local is never set), so the native one writes the original's return address there (the call sites' addresses for native callers, `$ra` otherwise).
- Harness bug fixed (`runComparedNative`): the native ran with the scheduler's running context, not the input's, so registers a setup changed other than the arguments ($s2 for `CameraProcess`'s split < 0 path, which reads the caller's camera) were the live ones for the native and the setup's for the original. The running context now starts as the input; `--all` still passes.
- Setup notes: the camera is a copy of one of the dump's two in scratch with its target car copied (object, physics, integer state, render object); start-grid paths use the level's real camera tags (and follow-camera tags < 0x10000000). No dumped level has material 0x1a (the scifi door) polys, so `cameraCell` sometimes points `acolG.pGrid` at a copy of the grid whose cell's polys are scratch copies, some of material 0x1a.
CAMERA complete (2026-11-15, `src/camera.cpp`, `src/camera_fuzz.cpp`, Opus): `CameraFollowPlayer` (0x113818, 7,216 bytes, the follow camera) is native and registered, so all 42 CAMERA functions are; its callers (`CameraProcess`, `CameraStartGrid`, `CameraTagToPathNode`, `CameraLvlInit`, `CameraStartGrid`'s skip) now call it directly. Written from the instructions (Ghidra's C for it is unreliable), split into its phases: `followStart` (spin and reverse counters, tunnel blend, offset, desired position), `wallHit` (old position inside a cell's polys), `approach` (ease, then held at the offset's length), `sideRays`/`pushOff` (two side ray casts, five-eighths push limited by `collided`, ceiling raises the tunnel blend), `aboveGround` (down cast: 150/80 units), `lookAtCar` (look-at point, split-screen scale, rand shake for weapon affect 9), `lookBehind`. The library double calls (dpadd/dpmul/dptoli) are host doubles with a saturating `dpToInt`; the products are exact. Setup `cameraFollow`: the scratch camera and copied car; half the inputs put last frame's position just off a real level poly and the car a camera's distance away or against the poly, so the wall test, both side rays, the ceiling case and the look-back rays hit. Oracle: seeds 0-5, 4,000 inputs each, 0 differences; the callers' setups pass seeds 0-2; `--all` 639 ok. 15 planted errors in every phase; 13 failed. Not caught: the wall test's `< 0x81` as `< 0x80` (the exact boundary), and `>= -0x80` as `>= -0x40`, which changes nothing: the camera was just put back at its old position, so the "camera" and "old" points are the same and the old-point and midpoint tests (the midpoint passes three shorts as floats, a stale z word) never decide anything. Live (level 17, sampled, `RC_SHADOW_RATE=4 RC_SHADOW_FIRST=50`): `CameraProcess` 50 of 2,574 calls compared (each runs the follow camera), `CameraLvlInit` 4: 0 mismatches. `CameraFollowPlayer` itself shows 0 calls live because every caller is native and calls it directly.
WEAPON (2026-11-15, `src/weapon.cpp` (life cycle, targeting, blasts, drawing), `src/weapon2.cpp` (Setups, short Updates, `WeaponHitCar`, `WeaponOilCollide`), `src/weapon3.cpp` (`WeaponTestAcol`, rocket, bouncy bomb, heat ray, fake, dump tug, armoured Updates), `src/weapon_fuzz.cpp`, Opus): all 55 functions native and registered, every one with an oracle setup. Most are whole-RAM (`SETUP_HEAP`) on the dump's real race: a live weapon is made by calling the original `WeaponSpawn` inside the setup (guest calls in a setup reach the originals), then its state is varied (`weaponLive<No>`, `weaponSetup<No>` per kind; rockets put on their route near a fork, weapons next to a level poly or just above the ground, the shock wave / skull / shell ring placed over marked cars). Oracle: seeds 0-3, 0 differences; `--all` 694 ok. 20+ planted errors across every family failed once the setups were widened (route forks, walls, rings); unobservable offline: anything that only reaches a sound call's arguments (sound is off, `RevSfxPlay3D` returns at once). Live (sampled, levels 17 and 5): `WeaponProcess` 16/34 compares, `WeaponRenderAll`, `WeaponRelativeAngle`, `WeaponRocketTestLockon`, `WeaponSpawn`, `WeaponCreate`, `WeaponHitCar`, `WeaponOilCollide`, `WeaponInit`/`Term`: 0 mismatches (Updates and Setups run inside `WeaponProcess`/`WeaponCreate` natively, so they show 0 calls of their own).
- Traps: `WeaponRocketUpdate` reads its material local (sp+0x70) even when it was not set (a rocket that left the world): a stale stack word, read through the `GuestFrame`. The rocket's fork choice uses pos.x for both components (`x - centre.vz`), a game bug kept. `WeaponCreate` returns `weaponsHeld - 1` (or 6 for oil), not the weapon. Destroy/Remove/Term and the Updates mostly end in tail calls (`j WeaponDestroy`, `j TaskCachedInsert`, `j WeaponRocketParanoiaCheck`): those calls are made outside the function's `GuestFrame`. `WeaponTestAcol` walks list 1 then list 0 of the cell with one id pointer and stops a list at the first poly below the sphere.
- Setup trap: `AColCellIdFromPosUnbounded` does not clamp, so a test position off the grid made the original `WeaponTestAcol` walk a garbage cell for 20 s (an oracle skip); its setup now only places the weapon next to real polys.
OBJECT (2026-11-15, `src/object.cpp` (create/delete, set-up, tint, weapons held and suffered, car/boat change-over, `ObjectCreateCars`), `src/object2.cpp` (engine/skid/scrape/overtaking/front-end sounds, `ObjectEngineSFXParms`, `ObjectInitLights`), `src/object.h`, `src/object_fuzz.cpp`, Opus): 37 of the unit's 40 functions native and registered, every one with an oracle setup (most whole-RAM on the dump's race; objects in scratch are copies of a real car with their parts repointed into scratch). Oracle: seeds 0-3, 0 differences; `--all` 731 ok. Left recompiled (unregistered stubs in object2.cpp that call the originals, used by the native callers): `ObjectRender`, `ObjectRenderLights`, `ObjectDumptugSled` (the drawing: GTE wheel matrices, light quads and flares, the sled).
- Trap: `ObjectEngineSFXParms` stores a boat's `material.oldMaterial` from `$s2` without setting it: the caller's `$s2` (`ObjectUpdateEngine` passes its caller's through; `ObjectSfxDoAll` holds `time` there, `ObjectSfxFrontEnd` `&carouselVarG`). The native reads the incoming `$s2` (`callerS2`), and the native callers set it for the length of their loops (`HeldS2`). `ObjectUpdateOvertaking` with no cars measures against whatever `$a3` held (read the same way). `ObjectUpdateScrape`'s second sample keeps its value from sphere to sphere.
- Observability with sound off: `RevSfxPlay3D` still runs its distance test, returns -1 for a new sound or far away and the handle for a modify (flags 8), so the stored handles show which call was made only for cars near the camera with a live handle; the setups put cars within earshot half the time. Volume and pitch arguments are never seen, only the stored values in `pSounds`. 13 planted errors: 12 failed (some needed 2-4 seeds: material pitch, Griffin's taunt delay, an engine table entry); not caught: the skid squeal's steer threshold off by one (0xc9 vs 0xc8: an exact boundary on a path that only shows near the camera).
- Live (level 17, sampled, 120 s): 3,509 compares, 1 mismatch: `ObjectSfxDoAll` at 0x4c2a50, inside `sbuff` (0x4c2a40, the sound library's IOP RPC buffer). Sound is live there and the IOP is not rolled back between the two runs of a comparison, so this is taken as a sound-timing artefact, not confirmed.
OBJECT complete and MAIN (2026-11-15, `src/object3.cpp` (`ObjectRender`, `ObjectRenderLights`, `ObjectDumptugSled`), `src/main.cpp` (start-up, mode set-up/tear-down, the race frame loop, windows), `src/main2.cpp` (results, cup ranking and points, pause menu, pads, the computer's cars), `src/main.h`, `src/main_fuzz.cpp`, Opus): all 40 OBJECT functions native and registered; 26 of MAIN's 33 registered (17 with oracle setups, 9 blocking). Left recompiled: `main`, `MainLoop`, `printf`; written but unregistered (no run reaches them): `MainTrackEdInit/Process/Term` (track editor) and `MainTerm` (shut-down). All native and registered since 2026-11-19 (LEFTOVERS).
- The three OBJECT draw functions were written from the instructions. Setup `objectRender`: the camera straight ahead of or behind the car (so the lights face it), spins on the blur thresholds with wheel lists of 1-5 levels in scratch (the dumped cars have one level, so the blur choice was invisible until then), the moon rover's middle pair (a six-entry wheel table), a sled render object in scratch, the rock.
- MAIN blocking (live only): `MainInit`, `MainFrontInit/Process/Term`, `MainGameInit`, `MainGameLevelInit`, `MainGameProcess`, `MainGameLevelTerm`, `MainGameTerm`. The overrides' `bootFrontEnd` and `mainGameLevelInit` called the recompiled `MainFrontProcess`/`MainGameLevelInit` by symbol, so the native ones never ran: they now go through `rc::decompOr` (as `countGameFrame` does).
- Traps: `$gp` is 0x32f570 (`pLvlG` at -0x76f0); `SetFrameWindow`'s two globals at -0x71e0/-0x71dc are 0x328390/0x328394 (first written as 0x327f90, which the oracle showed at once). `View3dDefine3dDeviceWindow` takes 13 arguments: the last five go in the caller's stack slots (words at sp+0, 8, 0x10, 0x18, 0x20), written into the `GuestFrame`. `BuildResults`/`BuildRanking` share one index between the car name and the points string; `BuildRanking` keeps up to 8 menu items in its frame (more would run into its points string, a game bug kept). `PauseMenuProcess` jumps through an 8-entry table at 0x323650 (results steps) and ends in a tail call to `AMenuDisplayOptions` outside its frame. `MainRaceOver`'s first race-order loop has no effect (kept). MMI `madd` with `mtlo base` computes `base + i*12` in several loops.
- Oracle: seeds 0-3 on the 4 level dumps, 0 differences; `--all` 0 FAIL. 16 planted errors (6 OBJECT, 10 MAIN), all failed in the end; four passed at first and needed setup work: the wheel blur threshold (one-level wheel lists), the rear flare's level above 4000 (the camera behind the car), the cup list's skip of player 1 after player 2 (the players' cars adjacent in the list) and `PauseMenuScan`'s break (a repeated key in the static links table: `mainScan`). `CheckPads`' 0x62 level test needed a second seed.
- Live: level 17 and level 20, 120 s each: 3,474 and 3,390 compares, 1 mismatch each (`ObjectSfxDoAll` at 0x4c2a50, the known `sbuff` sound artefact). Callees of native callers are only compared with the callers skipped (`RC_DECOMP_SKIP`): level 17 with `MainGameProcess`, `MainGameLevelInit/Term`, `MainGameInit`, `ObjectRenderAll` skipped: `SetFrameWindow` 18, `ObjectRender` 22, `BuildResults`, `PauseMenuScan`, `ClearRankingDisplay`, `SetChampionshipPoints` 3 each, 0 mismatches (plus 2 `VfxUpdate` bytes in a heap effect, original 0, taken as the known stale-stack lane artefact, not confirmed); level 18 with `ObjectRender`/`ObjectRenderAll` skipped: `ObjectRenderLights` 25, `ObjectDumptugSled` 1,375, 0 mismatches. A normal boot (no `RC_BOOT_LEVEL`, 110 s, front end and attract demo) ran clean. The demo never reaches results, ranking or the pause menu: those are oracle-only.
HUDSYS, PICKUP, PATH (2026-11-15, `src/hud.cpp`, `src/pickup.cpp`, `src/path.cpp`, setups in `src/hud_fuzz.cpp`, `src/pickup_fuzz.cpp`, `src/path_fuzz.cpp`, Opus): all 52 functions native and registered, every one with an oracle setup (HUD and PICKUP mostly whole-RAM on the dump's race; PATH builds a front-end level, camera list and paths in scratch and uses the game's own `pathLinks` table). Written from the instructions; all 52 passed their first oracle run. Oracle: the default seed and seeds 2, 3 and 4 on the 4 level dumps (300 inputs each, 40 for whole-RAM ones), 0 differences (seed 3 first showed two original timeouts, both setup faults, fixed below); `--all` 803 ok, 0 FAIL. Live (level 17, 120 s, sampled, then again with `HudPanel` and the panel parts in `RC_DECOMP_SKIP`): 0 mismatches in the new functions (`HudTask`, `HudPanel`, `PickupRenderAll`, `PickupProcess`, `CarHitPickup`, 13 of 13 `PickupGiveWeapon`, the sprite functions); only the known `ObjectSfxDoAll` `sbuff` bytes. A demo race shows "DEMO" instead of the panel, so the panel parts (`HudTopRight`, `HudBottomRight`, `HudBottomLeft`, `HudMiddle`, signs) and PATH (front end only) are oracle-checked only.
- 34 planted errors (6 PATH, 10 PICKUP, 18 HUD) all failed in the end; five passed at first and needed setup work: Concept's special weapon and the computer's signed table bytes (`PickupGiveWeapon` setups now favour the special types and bytes >= 0x80), `HudTask`'s last light (TimerGet returns `mainVarG`'s timer as it is only when paused: bit 0 of its first word), `HudDrawLockedTracks` (the effects' sprite record is in the scratchpad, 0x70000000, which the setup had treated as invalid) and `HudConstructDaemon` (see below). `PickupGiveWeaponSpecial`'s planted error passed seed 1 (1,200 inputs) and failed seeds 0, 2, 3 and 4.
- Traps: `PickupGiveWeapon` divides unsigned (Ghidra shows signed) and reads the computer's table as signed bytes, the players' as unsigned; `GetViaPath` never clears its match flag, so after one link matched every later entry searches again with that via tag; `HudPanel` saves the font in the delay slot of `FontSet` (the value before the call); `HudTask` writes the new countdown even when it is not positive; `HudRotSpriteHI`'s corner vectors have stale z and w lanes (the frame is kept with `GuestFrame(0x160)`); `CameraPitchFixup` is a counting loop with no effect (a huge count only costs the original time).
- Setup traps: a path cut short by an early 0 ends the constructed path at another tag, and `PathBuilder` can then cycle for ever (the builder and end-callback setups make none); `CameraPitchFixup` needs the camera list in a0. In the level dumps `resVarG.handlesHandle` is 0 and `lookupHeader.maxId` is 20,796, so `object_fuzz.cpp`'s `loadedResource` (which wants a handle table in RAM and at most 20,000 ids) always gives 0 and `ObjectConstructDaemon`'s setup never loads an id; `hudDaemon` picks ids whose handle word (low RAM, from handle address 0) has its low bits clear, which `ResLoad` returns as they are.
- Speedometer flash: the HUD's packets are plain data from deterministic inputs (speed times 0.00015, clamped to 3.1, then at least -3.2 in `HudRotSpriteHI`); the only stale inputs are the needle mask's z/w lanes, which the rotation's zero entries multiply. Corrected 2026-12-06: that multiply was not in VU semantics (`PS2_VMUL` clamped the product only, so zero times a stale word with exponent 255 gave the largest number), and it was the cause; see "Speedometer bar flashed to full".
PHYSICS, GAMETASK, TBOX, LEVEL (2026-11-15, `src/physics2.cpp`, `src/gametask.cpp`, `src/tbox.cpp`, `src/level.cpp`, setups in `src/physics_fuzz.cpp`, Opus): all 55 functions native and registered; 50 with oracle setups (most whole-RAM on the dump's race: real cars, their contacts, the level's trigger boxes, varied; the float-only `PhysicsApplyForce`/`ApplyIntForce`/`SetOldIntegerState`/`CollisionHelpOut` on car copies in scratch), 5 BLOCKING (`LevelLoad` and its four loaders: disc loads, live only). Written from the instructions. Oracle: seeds 0-3 on the 4 level dumps, 0 differences; `--all` 857 ok, 0 FAIL. Live (sampled): level 17, 3,526 compares, 0 mismatches in the new functions (`GameTaskProcess` 83, `TBoxProcess` 90, `TBoxTintCallback`, `TBoxReverbCallback`, `GameTaskShadowCalc`, `PhysicsAddCar`/`DeleteCar`, the inits/terms); a normal boot (front end, then the attract demo: `LevelLoadFrontEnd` and `LevelLoadGameLevel` ran natively) with `GameTaskProcess`, `TBoxProcess`, `PhysicsCollisionResponseUpdate` and `GameTaskGetShadowMaterialInfo` in `RC_DECOMP_SKIP`, 2,278 compares, 0 mismatches (their callees: `PhysicsSetOldIntegerState` 233, `TBoxUpdate`, `TBoxPreProcess`, `GameTaskUpdateCarOcols`, `GameTaskSpecialPhysicsCases`, `PhysicsMotion`, `FPhysLibCollisionReponse`). Never reached live: the track editor and built-track loaders, the camera/anim/sound/tunnel/collision boxes (oracle only).
- 20 planted errors (7 PHYSICS, 5 GAMETASK, 6 TBOX, 2 LEVEL) all failed in the end; 7 passed at first and needed setup work: the 400 ms metamorphosis boundary (spheres started 398-401 ms ago), the shadow fast method (a demo race reports every car as drawn at distance 100: the setups clear `MAIN_RACE_DEMO`/`OVER` and vary `zShortestDrawnDist`), the shadow's 128 limit (larger sphere radii), a box's exact edge (points on the edges), the second camera's tunnel flag, the sound boxes of `TBoxSetupClass` (no dumped level has any: some boxes are made type 2). Not observable offline: the reverb depth passed to `SfxSetReverbDepth` (sound is off); the planted error moved to the stored level.
- Traps: `LevelInit`/`LevelTerm` set `pLvlG` to -1 (Ghidra shows `&_heap_size`). `TBoxAnimCallback` with neither animation flag updates its own uninitialised stack word (kept, through a `GuestFrame`). `TBoxUpdate`'s work area (`scratchPadG`) is the global at 0x1ed4c0, not the scratchpad. `GameTaskProcess` and `MetaMorphiseCarSpheres` grow the sphere with two different constants (0x32762c, 0x327634). A level number above 48 is wrapped unsigned (`% 49 + 1`).
- Setup trap: a callback setup must give the box data of its own type: a real box of another type gives `TBoxColCallback` a wild trigger number (a write beyond RAM) and `TBoxAnimCallback` an unaligned pointer. The contact setups keep a car's car/other contacts and flags (bits 0x40/0x80) as they are; only track contacts are made up.
- Bug fixed elsewhere (`FCollisionResponseOther`, physics.cpp): with no "other" contact at depth 0 or more, the original pushes along its uninitialised stack `normal` (sp+0 of its 0x40 frame); the native used 0. It now reads the stale words (`stale_stack`), which matches when it is called from recompiled code; from the native `FPhysLibCollisionReponse` the stale words still differ (the native callers do not leave their locals on the guest stack). The game sets bit 0x80 only with such a contact, so it is not reached in play. Found by giving `FPhysLibCollisionReponse`, `FCollisionResponse`, `FCollisionResponseOther` and `FCollisionResponseCarCar` (NOFUZZ until now) whole-RAM setups (`physicsRace`, `physicsResponse`); all four pass seeds 0-3.
INPUT, TILE, ANIM, TSO (2026-11-15, `src/input.cpp`, `src/tile.cpp`, `src/anim.cpp`, `src/tso.cpp`, setups in `src/input_fuzz.cpp`, `src/tile_fuzz.cpp`, `src/anim_fuzz.cpp`, Opus): 47 of the 51 functions native and registered, every one with an oracle setup: INPUT 20/20 (InputHandler runs on the main thread from InputSnapshot, not an interrupt, so it is compared like any other), TILE 10/10, ANIM 10/11, TSO 7/10. Not written, left recompiled: `AnimUpdateAnims` (2.5 KB), `TSORender` (4 KB), `TSOPlaySfxBoned`, `TSOPlaySfxVert` (these two need a callback setup: TSOCallBack). All four native since 2026-11-19 (LEFTOVERS). Oracle: seeds 0-2 on the 4 level dumps, 0 differences; `--all` 904 ok, 0 FAIL. Written from the instructions.
- Offline scripted pad (`input_fuzz.cpp`): the runtime's libpad stub keeps host state the comparison cannot put back (scePadGetState hands out a queued state once, scePadSetMainMode changes the mode InfoMode reports), so the second run would get other answers. Offline the INPUT setups replace the 13 libpad entry points (`replaceFunction`) with a pad whose answers come from the input (states, read bytes including 0x79 pressure pads, modes, refusals) and which logs every call with the registers it reads into scratch+0x7000, so calls, order and arguments are compared. Live the real stub stays: `InputSnapshot` live shows padState 5 against 6 now and then (the queued state went to whichever run asked first), not a code difference.
- Traps: `AnimSetOcolPosition` picks a type 4 entry's bone by tag and for an unknown tag uses its caller's `$s1` (AnimReinit: the spin group start during linear entries, the spin entry during spins, the spin cursor's end for swings and beziers): `HeldS1` in anim.cpp; a wild bone number reads past RAM, which recompiled code sends to the runtime's hardware path (0), so those reads go through `loadWord` (`PS2Runtime::isSpecialAddress`/`Load32`), not a masked RAM read. AnimReinit's bezier loop reads the angle through the swing cursor, not the entry. `TSOReInit` returns from the whole pass at a vertex-animated object whose shape is not version 3. The vertex copy's index register is clobbered in the loop (always frame 0). `TSOPlaySfxVert`'s forward branch uses the first sound's fields for the second. INPUT's pad-table functions copy their port tables onto the stack: the natives do too.
- Setup traps: toggling a TSO's 0x40/0x80 bits makes TSOReInit chase a wrong pointer (wild writes; recompiled and native disagree beyond RAM): the setups leave the animation kind alone. A mutation script that restores the source must also rebuild, or the next oracle run tests the mutant.
- 20 planted errors (6 INPUT, 6 TILE, 8 ANIM/TSO) all failed in the end; one passed at first: AnimReinit's caller-`$s1` (needed linear type 4 entries without a collision object and with unknown tags, as after AnimTerm: `animLevel` makes them in 30% of inputs).
- Live (level 17, 120 s, sampled): 3,505 compares; new functions 0 mismatches except the `InputSnapshot` stub artefact above (5 of 87). Open, not fixed: with the INPUT natives installed `AIControl` differs in `svGlob`'s pad byte (0x327c17, original 0, native 0x46; 16 of 163), and not with them skipped (`RC_DECOMP_SKIP`): a stale stack word read by one of AIControl's callees that the recompiled InputHandler chain used to leave (native frames do not leave saved registers). The tile renderers only run in the track editor and built tracks: oracle only.
MEM, MEMFRAG, HEAP, TASK, MATRIX, MATHS, PSXDEFS (2026-11-16, `src/mem.cpp`, `src/memfrag.cpp`, `src/heap.cpp`, `src/task.cpp`, `src/matrix.cpp` (MATRIX and MATHS), `src/psxdefs.cpp`, setups in `src/mem_fuzz.cpp`, `src/matrix_fuzz.cpp`, Opus): all 56 functions native and registered, every one with an oracle setup (MEM 13, MEMFRAG 7, HEAP 6, TASK 8, MATRIX 9, MATHS 6, PSXDEFS 7); the four MEM functions native before (`MemBlockAllocLo`, `MemBlockFree`, `MemBlockSet32` were NOFUZZ) now have setups too. The PSXDEFS names that start with an underscore are registered under their recompiled names (`ps2__Vec16Normalise`, `ps2__Vec32Length`, `ps2__Vec32Normalise`: use these with `--only`). Written from the instructions, in their order of loads and stores (a block header made at a new place can overlap the one it replaces). Never called by the game (no `jal` and no address taken): `Math_Test`, the four sqrt-table/no-table MATHS functions, `OldRotMatrixZYX`, `NormalMulMatPsxT`, `GteMatrixMulMatrix`, `Vec16Length`, `HeapAlloc`, `HeapFree`, `HeapGetFree`, `TaskInsert`, `MemFragDEBUGValidate`, `MemBlockResize`, `MemBlockFreeAll`, `MemGetUsed`, `MemGetLargestFree`; `dbg_msg` only from `Math_Test`. Oracle: seeds 0-4 on the 4 level dumps, 0 differences (the matrix/vector ones also 1000 inputs per dump); `--all` see below.
- Setups: the allocators run whole-RAM on the dump's real heap (27 MB pool, 125-215 blocks), fragmented first (real blocks freed, small ones allocated low or high, sometimes filled until little or nothing is left: out-of-memory paths), the block under test chosen next to a free block, sizes chosen at the exact-fit, split, too-big and rounding edges. Block sizes are multiples of 64, so the 0x1C "anything left?" tests only tell 0 from 64 or more on a real heap; the setups sometimes make a free block's or the block's own size not a multiple of 64 so that the thresholds are reached. `MemBlockFreeAll` walks from the sentinel itself (type 0: in the game it returns at once), so its freeing loop is tested on a small heap in scratch whose header is free-typed and whose chain ends in a type 0 block. Fragment pools are made on the heap with the native MEMFRAG functions (varied shape, limit 0, flag 1), used and partly freed, or the weapons' pool. Task setups add scratch tasks to the dump's list (times equal to listed ones, so the strict compares matter) and move the search point; `TaskProcess` runs either the dump's own tasks (the race's handlers, sound off) or a list of scratch tasks whose callbacks are `HeapFree`, `VSyncCallback`, `MemOutOfMemory`, `TaskDelete` (another task) or `TaskInsert`/`TaskCachedInsert` (a further task that may fall due in the same call). The native `TaskProcess` keeps a 0x40 `GuestFrame` and the original's $s0-$s2 (task, globals, time) while a callback runs.
- Runtime bug found and fixed in the overrides: the runtime's stub for newlib's `sqrt` (0x1c86c0) takes a float in $f12, but this game's `sqrt` is the soft-double one (argument and result in one 64-bit register, $a0/$v0), so the recompiled table builders got their argument back unchanged (every `Math_SqrtNoTable` input differed at first). `sqrtSoftDouble` in `overrides/rc_revenge_pro_overrides.cpp` now calls the game's own recompiled `__ieee754_sqrt` (the wrapper adds nothing for positive arguments); only the unused MATHS functions call it. The native versions use host doubles for libgcc's `dpadd`/`dpmul`/`sqrt`/`dptoli`/`dptofp` (correctly rounded, so the same bits): both tables match all 65,536 entries and the exponent tables. The table builders are SETUP_HEAP (40 inputs per dump): one recompiled run takes about 0.1 s.
- Also in the overrides: `memBlockInitWithSeparateRuntimeHeap` (installed over 0x194238 after the decompiled functions) called the recompiled `MemBlockInit` directly; it now goes through `decompOr`, so the native one runs in the game.
- Traps: `MemBlockGrow` with a free block after it that is too small returns 1 and changes nothing; `MemBlockShrink` changes the used/free totals even when the shrinkage is below the threshold and nothing is given back; `MemBlockMove32` copying downwards copies one word more than size/4 (the word at the end, then down to the start); `MemBlockTerm` leaves memUsed/memFree; `MemGetLargestFree` reads the sentinel's size when the ring is empty; `MemFragPool.fragsUsed` is never counted up, so maxFrags only stops a pool whose limit is 0; `MemFragDelete`'s "only block" test for flag-1 pools looks at the first block's next, not the block's; `NormalMulMatPsxT` never reads its matrix: every entry comes from an uninitialised local (stale stack words, halves of the caller's $s0 saved at sp+0x40, and of the matrix pointer stored at sp+0x30 after one half was read); `Mat3nBuild` negates pitch and heading in 32 bits before the shift; `_Vec16Normalise` returns 1 for a zero vector and leaves the output alone; `IssueWarning` is a tail call to printf (the existing native PS2C functions skip their warnings: the anonymous helper is now `warnOverflow`). Setup trap: a task time below the header's -1 makes `TaskCachedInsert` search round the list for ever (an empty list gave a negative time through an overflow: the setup hung); clamped to 0..0x7fffffff.
- 20 planted errors (7 MEM, 3 MEMFRAG, 1 HEAP, 3 TASK, 6 MATRIX/MATHS/PSXDEFS) all but one failed in the end; 6 passed at first on one or both seeds: Grow's split threshold (needed a ragged size on the next free block), AllocHi's split threshold and MemFragDelete's only-block test (each caught on one of two seeds), `Math_InvSqrtNoTable`'s `<` against `<=` (needed exact powers of two: `floatBits` now clears the mantissa in 10%), `NormalMulMatPsxT`'s stale offset (the dead stack was uniform: `normalMatrix` now fills 0x100 bytes below $sp with random words). Still passing: `MemBlockShrink` using the next block's ring link read before the stores instead of after; the two differ only when the new free header overlaps the old one, which needs a shrinkage of 4 to 0x14 bytes (a used block size that is not a multiple of 64): equivalent on any real heap. Not observable at all: `dbg_msg`'s output (dead stack and host stdout).
- `--all` (2026-11-16): 963 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup. Live (level 17, 120 s, sampled; the game started with the native `MemBlockInit` through the override): 3,624 compares; the new functions 0 mismatches except `TaskProcess`, 25-35 of about 85, also with the INPUT natives and the wheel-dust handler skipped. Inside a live comparison the native run reaches the native callbacks (AIControl, VfxUpdate, the HUD, pickups...), the original the recompiled ones, so a `TaskProcess` comparison compares a whole frame of game logic; the differing bytes are `svGlob`'s pad byte (0x327c17, the known AIControl stale-stack artefact of the previous batch) and bytes +0x2c..0x2e of small heap objects (0x140-byte blocks) that the AI car record points to (+0x180). Each callback compared on its own shows 0 differences, and offline the dump's own tasks pass 5 seeds. Open: probably the same stale-stack chain (native frames do not leave saved registers), not a `TaskProcess` difference; not proven.
DISPLAY, CELL, VIEW3D, INIT3D, VERTANIM, SKINANIM, SVF, RDR, LDIMAGE (2026-11-16, `src/display.cpp` (DISPLAY, CELL, VIEW3D, INIT3D), `src/skinanim.cpp` (VERTANIM, SKINANIM, SVF), `src/rdr.cpp` (the five RDR.c functions), `src/ldimage.cpp`, setups in `src/display_fuzz.cpp`, Opus): all 70 functions native and registered, every one with an oracle setup (25 of them 8-byte functions: 22 `jr $ra` stubs and 3 jumps, ported as such). Missing from `order.txt` and why: `View3dInit` (Mat3nBuild), `SvfInit`, `VertAnimInit/Term`, `SkinAnimInit/Term` (ResTypeSet/UnSetConstructDaemon) and `SkinAnimRdr` (Rdr_VUSkin) are order-generation gaps only (their callees are native and do not block): ordinary setups. `DisplayInit` (`j DisplaySetMode`) and `DisplaySetMode` call `Gfx_Init` (GS reset, BLOCKING); `Init3d` calls `RenderInit` (BLOCKING); `Rdr_EndFrame` waits (GfxP2_SwapBuffers, sceGsSyncPath) and kicks VIF1's DMA; `Rdr_Vif1Send` and `loadImage` kick DMA (VIF1, GIF) and call FlushCache: these six use the new `RC_DECOMP_FN_BLOCKING_SETUP`, with natives that call the waits through `guest_call` and the registers through `hw_write32`. Offline, `quietHardware` replaces GfxP2_SwapBuffers, sceGsSyncPath, FlushCache, LoadTexMip and GfxP2_Init with calls logged into scratch+0x7c00 (with the argument registers each reads), and a new runtime hook (`g_ps2HardwareStoreHook` in `Store32`, see "Local changes to the runtime") logs every hardware store there and drops it, so both runs' DMA kicks are compared. `RenderInit` now calls the native `Rdr_Init` directly (it ran it through `guest_call` inside a 0x10 frame the original does not have: Rdr_Init is a tail jump). Never called by the game (no jal, no address taken, no data pointer): DisplaySwapScreens, DisplayClearBackground, DisplayRenderFrame, DisplayRenderFrameProfileNoDraw, DisplayRegisterDeviceWindow, DisplaySetHardwareXY, DisplayTermHiRes, the six CellRender* stubs, SVFConvertNormal, SvfRender, SvfRenderPoints, Rdr_DrawLine, Rdr_Vif1Send; the five construct daemons are reached only through the loader's table.
- Fixes after the first test (both harness, no code errors found): the logged FlushCache/SwapBuffers calls recorded all four argument registers, and the native's `guest_call` leaves other values in the unused ones (now only the registers each function reads); the RSR setup's wild node counts made a loop of 2^31 allocations (wild counts are now negative, which the original's `blez` skips).
- Traps: `DisplayDefineDeviceWindow` and `View3dDefine3dDeviceWindow` take 13 arguments, the last five on the stack (the device window origins are ignored); the resolution is read again for each clipped edge. `View3dFrameInit`'s transpose goes through the two matrix pointers and reads trans.z before the stores (the setups make them overlap). `MxAnim_OutputFlatFrame` caches the object matrix for the position and the first entry and reloads it for the other eight. `MxAnim_SetRate` converts numFrames-1 to float unsigned. `SVFConvertNormal` with no slices uses its caller's $s0 and divides by the slice's count (`break` if 0: the setup never gives 0). `Rdr_SetupCamera` builds the side normals by multiplying unit vectors through stack matrices (the right normal's y has two terms; the left normal's y is -0.0); its quaternion's non-trace branch is unreachable (the matrix is the identity). `Rdr_DrawLine`'s on-screen test passes NaN (`!(limit < x) && !(x < 0)`); it clears EOP in the tag count; the second vertex reads buffIdx, pDmaBuff and gifTagIdx at three different points between the first vertex's stores.
- 33 planted errors (13 DISPLAY/CELL/VIEW3D/INIT3D, 9 VERTANIM/SKINANIM/SVF, 7 RDR, 4 LDIMAGE) all failed in the end but one equivalent; 3 passed at first: `MxAnim_OutputFlatFrame` using the cached Xy for out[1] (needed an output matrix overlapping the object matrix at a word offset: the setup now places it anywhere within 8 words; 3 of 300 inputs fail), `Rdr_Init` clearing 16 bytes too few (the new block was already zero: the setup now allocates, fills and frees the block Rdr_Init will get), and `SVFConvertNormal` with `distance < 0` for `<= 0`, which is equivalent (a zero distance negated is zero), replaced by `<=` for `<` in the nearest test (caught).
- Oracle: 0 differences, seeds 0-2 for all 70, seeds 1-3 with 1000 inputs for the float ones (Rdr_SetupCamera, View3dFrameInit, MxAnim_*, Rdr_DrawLine, SVFConvertNormal, Init3dFrame/2, CellRenderInit). `--all` see below. Live (120 s each, sampled, the RTX 2060): a normal boot (Acclaim movie through `loadImage`/`setLoadImageTags`, front end, loading screen; 3,228 compares) and level 17 (3,629, rare init/daemon functions in RC_SHADOW_ALWAYS): the new functions 0 mismatches; the construct daemons were not called in either run (oracle only). Other differences seen: the known `InputSnapshot` and `TaskProcess` artefacts, and `ObjectSfxDoAll` 1 of 7 in both runs (a sound global at 0x4c2a50, ra 0xfffffff0; not looked into). Speedometer flash: nothing new; `Rdr_EndFrame` swaps (GfxP2_SwapBuffers) before ending and starting the VIF1 chain, as before.
- `--all` (2026-11-16): 1033 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (326 s). In a run made while `build-decomp` was compiling, `Math_InitSqrtTable` hit the 20 s timeout once (skip): load, not code.
RES, LOADING, TIMER, SYSTIMER, BACKDROP (2026-11-16, `src/res.cpp` (all of RES.c), `src/loading.cpp`, `src/timer.cpp` (SYSTIMER and TIMER), `src/backdrop.cpp`, setups in `src/res_fuzz.cpp`, Opus): all 59 functions native and registered, every one with an oracle setup. Missing from `order.txt` and why: the file readers (ResInit, ResOpenDB, ResReadTypeList, ResInitLoading, ResLoad, ResLoadBlock, ResLoadImage, ResLoadTemporaryHandles, ResAutoLoadR, ResSTBConstructDaemon through ResLoad, BackdropLoadBMP24, BackdropLoadVAG) reach FMFileOpen/FMFileRead (sceCd) and call the read error function through `jalr`; LoadingInit the MPEG player and RCMusicStop; SysTimerInit/Term/Add/Remove the INTC syscalls, SysTimerAdd and SysTimerHandler call timer callbacks through `jalr`; BackdropDisplayBMP24, PlayVAG and DoInitialScreens the GS upload and waits, the IOP and the pad; TimerGet and the other five TIMER functions only through SysTimerGet, whose `__divdi3` (0x1b4328) the function map names `gcc2_compiled.`, an order-generation gap. Blocking or hardware-touching ones use `RC_DECOMP_FN_BLOCKING_SETUP(_HEAP)`; so do SysTimerGet, SysTimerGetTicks and all six TIMER functions although they never block: they read T0_COUNT, so a live comparison (original, then native) sees two counts (the known `tickTime`/`gameTimer` artefact). Never called by the game (no jal, no address taken, no data pointer): ResFreeBlock, ResGetHandle, ResLoadBlock, ResLoadTemporaryHandles, SysTimerAdd, SysTimerRemove, SysTimerGetTicks, TimerSet, TimerReset, LoadingCallBackJumping, LoadingDrawBorder, LoadingFlagBackround, BackdropThrowUpBuffer, BackdropFadeUpBuffer, BackdropFadeDown; SysTimerAdd is the only adder, so the handler's timer list is always empty in the game. ResCompType is reached through qsort/bsearch, ResSTBConstructDaemon through the daemon table, SysTimerHandler as INTC 9's handler.
- Offline disc and hardware (`quietLoader` in `res_fuzz.cpp`): FMFileOpen and FMFileRead are replaced by fakes that serve the real bytes of the disc image (`game/usa/RC Revenge Pro (USA).iso` or `RC_ISO`, read with its own ISO 9660 walk) through the game's file table (`fmVarG.files`, globals, so compared and restored); FMFileSeek/Length/Close/Prepare stay real. Scratch control words make chosen reads fail (short, empty, a count one too big; corrupt with the full count only where the data is checksummed), always leaving the file position, so the six-retry and error-function paths run (the error function is LoadErrorCallback, logged). The IOP RPC under sceSdRemote (words the command uses only: the others are stale $t registers), sceSifAllocIopHeap (answer chosen), the MPEG calls (FINISHED answers 1 after n calls), the GS upload/sync/swap, sceGsSyncV, AddIntcHandler2/RemoveIntcHandler and a scripted InputSnapshot (one key pressed at call n) are logged with a hash of every call; hardware stores are logged and dropped; timer 0 is stopped at a chosen count (`memory().write32`). A tail jump in recompiled code calls its target directly, past `replaceFunction`, so tail-jumped functions (EnableIntc, DisableIntc, sceSdRemote, VSyncCallback) are left real. Resource loads use the disc's own data: a handle table built as ResLoadTemporaryHandles builds it (1,580 CAT resources, 3% marked loaded), a daemon table with each type's options and a logged daemon, ids whose dependency closure (through swizzles, depth up to 7) is at most 128 KB, and a 2 MB load area of their own (the area ResInit gets is freed back to the heap in MainInit and reused, and loads never check pTop). ResAutoRelocateR gets real fix-up tables read from the CAT (the dumps hold none unrelocated: each load overwrites the last one's tables) or made-up ones pointing into the tables. Where a dump's heap lacks room (level 18 has 1.3 MB free), setups free the largest blocks first: a failed 0xa0000 allocation sends DoInitialScreens through null handles, which recompiled code stores to as hardware registers past RAM.
- Traps: ResLoadImage reads a handle without both low bits set from descriptor 0 (the lookup file), so such a load retries for ever; the loader's read loops count attempts differently (ResReadTypeList's first loop only failures, the others every attempt, and the count carries from the first loop into the second); ResCloseDB closes the CAT unless its handle is 0 (not -1); ResInit keeps only the error function while clearing resVarG; ResGetNames builds names in a 16-byte local below its saved registers; SysTimerRemove only ever unlinks the list head, and with an empty list it loops on the word at address 0 (for ever if that is 0; the setup makes it non-zero); BackdropDisplayBMP24 re-reads its block handle for every byte stored; BackdropLoadVAG passes $t0-$t2 to sceSdRemote for 0x80d0 only.
- Harness fixes: (1) `runOriginal` now runs the original on the running context (as `runComparedNative` does for the native): a BLOCKING native reached from an original (blocking entries have no shadow) built its `GuestFrame` and guest calls on the live context, so ResInit's original saw ResOpenDB's buffer at the caller's $sp. (2) Setups' changes to globals outlive the input (the test reverts only the function's own writes), so a setup must set every global it relies on each time (resExtG left pointing at scratch broke ResGetNames). (3) `tools/decomp_progress.py` did not count `RC_DECOMP_FN_BLOCKING_SETUP(_HEAP)` registrations (the previous batch's six): 1193 of 2,486 native after this batch. Runtime: `checkpointFromNative` (see "Local changes to the runtime"); the overrides' `bootSkipIntro` now reaches BackdropDoInitialScreens through `decompOr`.
- 23 planted errors (14 RES, 1 LOADING, 4 TIMER/SYSTIMER, 4 BACKDROP), each rebuilt and run alone: all failed. Before them the setups were widened where a trace (`RC_RESFUZZ_TRACE=1`) showed paths not taken: ResLoadImage never reached its error function (now 30% of inputs fail six reads or more in a row).
- Oracle: seeds 0-2 on the four level dumps, 0 differences; 3000 inputs (seed 3) for ResBinaryCrc, ResBinaryChecksum, ResCompType, ResAutoRelocateR, TimerGet/Pause, SysTimerGet/Handler/Add. `--all` (2026-11-16): 1092 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (343 s). Live (120 s each, sampled, RTX 2060): a normal boot (legal screen, Acclaim movie, Dolby screen, loading screen, front end, attract demo; ResCompType 544 compares) and level 17 (6 level loads: ResLoadInit/Term, ResBinaryCrc 6 each): the new functions 0 mismatches; the only differences were the known InputSnapshot, TaskProcess and ObjectSfxDoAll artefacts.
SFX, REVSFX (2026-11-16, `src/sfx.cpp`, `src/revsfx.cpp`, setups in `src/sfx_fuzz.cpp`, Opus): all 69 functions native and registered, every one with an oracle setup (none NOFUZZ). Those that send sdrdrv commands (through `sceSdRemote`) or allocate IOP memory use `RC_DECOMP_FN_BLOCKING_SETUP(_HEAP)`: a live comparison would send each command twice; the rest are ordinary setups. Never called by the game (no jal, no address taken, no data pointer): SfxReInitReverb, SfxOff, SfxSetCallBack, SfxEffectGetVol, RevSfxSetMode, RevSfxDolby and the empty SfxUnInitReverb, SfxReverbOn/Off, SfxUnInit, SfxContinue, SfxFreeEffect, SfxDumpSram, SfxCdInit, SfxSetCdVol, SfxCdSetReverb, SFX_TVAG, RevsfxDebugInfo; RevSfxCalcReverb's split-screen branch is unreachable (its one caller passes 0). VAGConstructDaemon and SFXConstructDaemon are reached through the daemon table, RevSfxTSO as the TSO sound callback (MainInit). Not run in the level 17 demo race (nor in a boot to the attract demo): the VAG loaders (SfxTransEffect, VAGConstructDaemon, SfxDetermineLoop, SfxGetLoopAddress, SFXConstructDaemon: a level's VAGs come in its BBK), RevSfxPlay3DCombine (split screen), RevSfxTrigger, RevSfxSpecialTrigger, RevSfxModifyVolume, RevSfxStopPauseSfx, RevSfxReadyGoFade (the demo has no countdown or pause): oracle only.
- Offline IOP (`quietSound` in `sfx_fuzz.cpp`): `sceSifCallRpc` is a fake that logs the command and a hash of the argument words it uses (per-command table; 0x8130/0x8140 send the effect attributes directly: their 0x14 bytes are hashed), answers from a seeded script (ENDX masks for 0x8040, addresses for 0x8060, now and then near a voice start plus 0x36, -1 for 0x8000/0x80d0 at a chosen rate) and writes the reply as the IOP does (the answer and three zero words over sbuff's first four words). `sceSdTransToIOP` is logged with a hash of the bytes sent (the volume and pitch batches on the stack, so the natives build them in a `GuestFrame` of the original's size), and the IOP heap, `sceSdRemoteInit`, `sceSifInitIopHeap`, FlushCache and printf are logged fakes with chosen answers; timer 0 is stopped. `res_fuzz` exports `resLoadEnvironment`/`resPickId` for SFXConstructDaemon's loads. No setup needs `soundOff`.
- The sbuff artefact (ObjectSfxDoAll at 0x4c2a50) is not sound timing: `sceSdRemote` copies six argument registers ($a2-$t3) into sbuff whatever the command, and the IOP's 16-byte reply overwrites only the first four words, so sbuff+0x10..0x18 keep $t1-$t3 as the caller left them. For two-argument commands those are stale temporaries of whoever called (ObjectSfxDoAll's own registers, passed down through RevSfxPlay3D/SfxStopNow, which do not set them), so native and recompiled callers leave different values (live: 0x10 against 0x88, 0xc0 against 0x88). sdrdrv never reads them: a real but unobservable difference. Offline the fake sets the unused words to 0 for both runs; live it will stay until the callers are behaviour-matched register by register, which is not planned.
- Traps: GetFreeVoice never hands out voices 23 and 47; SfxKillAllChannels keeps a core-1 voice playing with an unreduced bit (the voice's whole core is keyed off); SetDolbyVolume asks for the partner voice's address with the new voice's core and the partner's unreduced index; SfxStopNow leaves samples at SPU 0xc2310/0xc37d0 playing and records the voice in dontStopSfxVoiceId; SfxPlay's second Dolby voice gets wDelay = mode (2); SFXConstructDaemon gives a repeated VAG the sample of the last VAG loaded, not its own; RevSfxUpdateAmbient's random times use unsigned remainders (divu) and its handle loop for split > 1 writes over sample, range and type; type 5 sets its interval to 0x28a whether due or not; RevSfxPauseFade's fade-in skips a voice whose right volume is left + 1; RevSfxPlay3D's front/back pan uses the unnormalised offset (<< 5), RevSfxPlay3DCombine's the unit vector (<< 4); the volume batch puts the right volume first, the pause fade's the left.
- Harness: blocking registrations now count their calls (`RC_DECOMP_COUNTED`, the "calls" column of `RC_SHADOW_LOG`); calls between natives are direct and not counted.
- 25 planted errors (13 SFX, 12 REVSFX), each rebuilt and run alone: 19 failed at once; 2 are equivalent (SetDolbyVolume's `<=` against `<` picks the same address on equality; RevSfxPlay3DCombine's round-toward-zero only matters for negative products, and its pans and weights are never negative); 4 passed at first and failed after widening: RevSfxPlay3D's Dolby pan shift (Dolby mode, flag 0x40 and a non-zero second camera now 40-60% of inputs; the dumps' second camera is all zero), the type-8 second tag (setups now build their own tagged animation list), RevSfxTrigger's 50-frame catch-up boundary (timers now placed 0x31-0x33 behind) and GetFreeVoice skipping voice 46 (the first free voice is now placed anywhere).
- Oracle: seeds 0-2 for all 69, seed 3 with 1000 inputs for the twelve largest, 0 differences. `--all` (2026-11-16): 1161 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (446 s). Live (RTX 2060): level 17 sampled, 115 s (3,333 compares) and a boot to the attract demo, 110 s (2,920): the new functions 0 mismatches; differences only the known InputSnapshot, TaskProcess and ObjectSfxDoAll artefacts (TaskProcess 46 of 73 on level 17, 9 in the boot). Sound: audio dumps (`PS2X_AUDIO_DUMP`) of a 90 s level 17 race with the natives and with all 69 skipped (`RC_DECOMP_SKIP`) have the same level (RMS 3,500-4,900 per 10 s in both) and no underruns; the boot's front end and demo play sound throughout. 1262 of 2,486 native.
RCMUSIC, MUSIC, MPEG, MPDISPLAY, PCFILE, FM (2026-11-17, `src/rcmusic.cpp` (RCMUSIC and MUSIC), `src/mpeg.cpp` (MPEG and MPDISPLAY), `src/fm.cpp` (FM and PCFILE), setups in `src/stream_fuzz.cpp`, Opus): all 68 functions native and registered, every one with an oracle setup (none NOFUZZ, none left recompiled). Anything that sends an RPC to the IOP music module, touches the disc, the movie decoder, the GS or the interrupt handlers uses `RC_DECOMP_FN_BLOCKING_SETUP(_HEAP)`; the pure ones (RCMusicInitLists, RCMusicSetLevel, FMPrepareEx, FMSetCacheMode, FMInit, FMFileClose/Seek/Length, FMInvalidateCache, mpegOnInterruptFINISHED, vblankHandler, endDisplay, syncDisplay) and the heap ones (FMPrepare, FMPrepareHi, FMUnPrepare) are compared live too. Never called by the game (no jal, no address taken, no data pointer; only `.mdebug` mentions them): RCMusicInitStream, RCMusicLvlTerm, RCMusicTest, MusicStart, MusicTerm, MusicSwitchSpecial, MusicInitStream, playMpegFile and what only it reaches (playMpeg, vblankHandler, syncDisplay), MpegLoadFile, MpegDoAFrame, MpegInitSplash, MpegSplashFrame, MpegSplashTERM, vblankSplashPlayer, all of PCFILE and FMUnPrepareEx: oracle only. vblankPlayer is INTC 2's handler (installed by mpegOnInterruptPLAY with AddIntcHandler; the runtime dispatches handlers through `lookupFunction`, so the native one runs, 434 calls on level 17, 714 in a boot), and makes guest calls from interrupt context (sceMpegGetPicture can block there, as in the original). The RES setups' fakes for FMFileOpen/FMFileRead and the MPEG/RCMusicStop calls still replace the native functions in those children (natives call FM through `guest_call`, which dispatches through the replaced table entry), so they needed no change.
- Offline layers (`quietStream` in `stream_fuzz.cpp`, scripted per input from a seed in scratch, every call logged with a hash): sceSifCallRpc (logs the command, the words sent, the receive buffer and the stack argument, writes the reply), sceSifBindRpc (fails or binds after n calls), sceSifInitRpc; sceCdSearchFile (fails n times, 1000 = never, then a position and size from the name), sceCdRead (refused at random, else writes a pattern from the sector numbers), sceCdSync (busy at random), sceCdSeek, sceCdDiskReady; sceOpen/Read/Write/Lseek/Close; sceMpegInit/Create/Delete/AddBs/Reset, sceMpegIsEnd (true after n calls), sceMpegGetPicture (fails at random; writes width, height and a frame number into the decoder); sceGsSyncV (random 0/1), sceGsSyncPath (busy at random), sceGsPutDispEnv (hashes the settings), AddIntcHandler, RemoveIntcHandler, printf, free; hardware stores (loadImage's DMA kicks) logged and dropped; FMFileRead wrapped to answer one byte short now and then, so readFile's failed-read path (it always answers the size) is reached. EnableIntc/DisableIntc stay real (EnableIntc is tail-jumped). The readFile chain runs whole-RAM through the real FMPrepare/FMFileOpen/FMFileRead/FetchSectors on the dump's heap (makeRoom as in `res_fuzz`); FMFileRead's own setup puts a 1- or 2-sector cache (mode 0 or 1) and the destination in scratch.
- Traps: mpegOnInterruptFINISHED tests mpegLooping == -1 (gp-0x72d4), not vblankHandle (an easy gp-offset slip: vblankPlayer sets mpegLooping to -1 at a non-looping stream's end); FMFileOpen's directory cache never hits in the game (it stores the plain name with start sector -1 and compares the "\\NAME;1" form), and on a hit the file's start sector is the stack word of the search's sceCdlFILE (stale), not the cached one; FMFileOpen re-reads dirCacheIdx after the strcpy (a long name runs into it); FMFileRead's victim is the first entry with the smallest time (unsigned, any flags), it always advances the position by and returns the size asked for, and finishes a copy's unaligned tail with memcpy; RCMusicPlayTrackEdit (which >= 7) and RCMusicPlayLevel (level 0x61) pass their caller's $a1/$a2 on as track and loop (read from the running context); PClseek passes the caller's $a3 for a mode outside 0-2; MusicRPC's ninth sceSifCallRpc argument is a stack word (0, in the original's frame: GuestFrame plus a store); command 0x802x sends 0x40 bytes from the data pointer instead of sbuf; MusicSwitch rounds a negative size toward zero; the volume divisions trap on 0 (setups never give it: RCMusicModifyVolume's fade, RCMusicChain's rate); syncDisplay reads the vertical blank counter once, so it never returns once it has to wait (playMpeg could only play streams whose frame numbers never pass half the counter; setups keep frames at or below it); playMpeg returns sceMpegIsEnd's answer through the tail call to endDisplay; clearBackground fills the tile through its uncached 0x20000000 alias; vblankPlayer/vblankSplashPlayer end with `ei` (cop0_status |= 0x10000 on the running context).
- Fixes after the first test: one setup only: FMUnPrepare's setup sometimes freed a null cache handle, which writes a block header below address 0 (recompiled code beyond RAM, native wrapped to 0x1ffffc0); the game never does that, so its setup always allocates the block. No code errors found.
- 30 planted errors (11 FM/PCFILE, 10 RCMUSIC/MUSIC, 9 MPEG/MPDISPLAY), each rebuilt and run alone on seeds 0 and 1: 28 failed at once; one passed at first and failed after widening (RCMusicFadeControl's 26-frame front-end wait: the setups now put the front-end track fading in from silence with the counter at 23-26 in 20% of inputs); one is equivalent (RCMusicPlayLevel's loop value: MusicPlay ignores it). A readFile error was caught by readFile's own test but not by mpegOnInterruptLOAD's (the original's call reaches the blocking native readFile in both runs, by design).
- Oracle: seeds 0-2 on the four level dumps and the menu dump, 0 differences; seed 3 with 1000 inputs for the twenty largest (FMFileOpen/Read/FetchSectors, PCread/write, vblankPlayer, vblankSplashPlayer, playMpeg, mpegOnInterruptPLAY, MpegSplashFrame, MpegDoAFrame, RCMusicChain, FadeControl, Resume, ModifyVolume, SwitchAlternate, PlayLevel, PlayTrackEdit, MusicSwitch, MusicRPC), 0 differences. `--all` (2026-11-17): 1228 ok, 0 FAIL, 2 known, 2 skipped, 98 without a setup (449 s); the extra skip was Math_InitSqrtTable's 20 s timeout while build-decomp was compiling (as before), ok alone. No runtime change.
- Live (RTX 2060, sampled): level 17, 115 s (3,419 compares) and a boot to the attract demo, 110 s (3,003): the batch's compared functions 0 mismatches (boot: FMFileSeek 9, FMFileClose 7, FMUnPrepare 8, FMPrepare 7, FMFileLength 5, mpegOnInterruptFINISHED 262 of 53 million calls (DoInitialScreens polls it), ...); differences only the known InputSnapshot, TaskProcess and ObjectSfxDoAll artefacts. Native calls in the boot: FMFileRead 654, vblankPlayer 714, RCMusicFadeControl 1,691, the movie functions 3 each. The Acclaim movie (6.4 MB stream) and the loading movies play (frame statistics change from frame to frame through the movie). Sound: audio dumps of the boot with the batch native and with all 68 skipped (`RC_DECOMP_SKIP`) have the same level per 10 s (3043, 0, 3315, 2946, 3326, 2718, 4481 against 3043, 0, 3185, 2944, 3381, 2659, 4993: music in the front end and demo, silence in the same window); level 17 3,452-4,952 per 10 s, as in the SFX batch. 1330 of 2,486 native.
AMENU (2026-11-18, `src/amenu.cpp` (the item lists, getters, boxes, borders, sliders, tick boxes and selection helpers), `src/amenu_display.cpp` (sizing and drawing a menu), `src/amenu_process.cpp` (the pad codes and the four process drivers), `src/amenu_prog.cpp` (the progress, time-trial and Track Editor help pages), shared declarations and helpers in `src/amenu.h`, setups in `src/amenu_fuzz.cpp`, Fable): all 101 functions native and registered, every one with an oracle setup (none NOFUZZ or BLOCKING, none left recompiled). 38 draw (whole RAM: the packets go into the dump's GFX_P2 buffer), 48 have ordinary setups and the 15 empty Init/Term stubs plain random arguments. Written from the instructions (an annotated listing of each function: jump tables decoded from the ELF, the R5900 three-operand `mult` and `sq`/`lq` taken from `output/`), with Ghidra's C only as a first reading of the unrolled loops. The original has AMenuGetMIT's walk inline (unrolled eight times) wherever it needs the selected item, and whole functions inline in the drivers (AMenuProcessGetMinSel five times, AMenuSelectMenuItem, GetNthVisibleItem, UpdateSingleVisibleMenu and AMenuAreaMenuCheckValidSelection in AMenuProcess, AMenuProcessNewScroll and AMenuProcessAreaMenu, CheckRaceTick twice in DisplayProgressEntry, AMenuTabPrint in AMenuDisplayMIT): the natives share one helper for each (`amenu::item`, `amenu::selectItem`, ...). Never called by the game (no jal or j, no address taken; only `.mdebug` mentions them): the earlier page builders (xxyBuildProgress, xxxBuildProgress, OldBuildProgress, xxxBuildTimeTrials, OldBuildTimeTrials) and what only they reach (BuildProgTTSub, NewPTTScroll), PTTScroll, and the functions that survive only as inline copies or unused helpers (AmenuSetflags, AmenuClearflags, AMenuAddMIT, AMenuProcessGetMinSel, AMenuGetTitleString, AMenuGetDialogString, AMenuDisplayDialogText, AMenuTabPrint, InputPadReset, GetNthVisibleItem, UpdateSingleVisibleMenu, AMenuAreaMenuCheckValidSelection, DisplayLine, DisplayTrackGraphicBorder, CheckRaceTick): oracle only. AMenuDisplayPsxKey is the font's graphic function (through `pGfxFnG`, and HudTopRight calls it). The front end's menus come ready-made in its BBK: AMenuInitHeader (ScreenAdjust) and AMenuLinkItems (the Track Editor) are the only builders with callers.
- Calls out of the unit that touch the rest of the game go through the guest table (`guest_call`): SfxPlay (`amenu::sfxMove/Select/Back`), RCMusicModifyVolume, RevSfxModifyVolume, HideEmptyMenu, SetRewards, GetTimeTrialTime, sprintf and the menu system's selection callback (SelectionTest). In the game the table holds the native SfxPlay and volume functions; offline the setups put stand-ins there that log every call's arguments into scratch (so the calls, their order and arguments are compared) and answer from the input's seed: SetRewards fills the rewards table, GetTimeTrialTime writes a time, the callback answers 0, 1 or 2, scePadInfoMode gives each port a mode. `RC_AMENUFUZZ_TRACE=1` prints the logged calls.
- Setups (`World` in `amenu_fuzz.cpp`): every input builds four menu headers in scratch (the menu under test, a link target, a global destination, a parent) with up to six items each (plain, choice, number, slider, tabbed; variables with feedback words; tags, flags, link types and status bits drawn from the values the code tests), text groups in the four languages (a different string for the working one half the time; key pictures and colour changes in the text), a colour set and a copy of the dump's border set, scrolling lists and name-entry grids, and sets menuSystemG, inputVarG (mostly one menu key hit on one pad, or a stick pushed), the front end's scroll variables and page box, the general text and car name tables (through pLvlG, or the Track Editor's for pLvlG -1), the extra level data (names and pictures), the camera's movement word, the jump list and the option settings. The dumps' own sprites are used (the pause menu's border set, the key and tick sheets, the slider knob): menuSystemG's "last" sets point at freed front-end memory in the level dumps. Limits kept so the original ends: a disabled item (status 1) only where the selection's search for an enabled one stops (never at the ends, and not with hidden unselectable items or a scrolling window), a name grid whose last row has at least two characters (the cursor's search never reaches column 0 going left), list positions inside the list for AMenuLinkItems, sliders with a non-zero maximum, and tables with entries either side of levels 1-24 (the earlier builders start from jump position -1; an entry before the table sent recompiled code beyond RAM, which native code wraps).
- Traps: AMenuProcess keeps `special` only as `special ^ 1` and reuses $s0 for the first item, so its first key switch (up/down counting to specialStore, select to the global destination) runs for a menu with no items, not for special 0 (the one code error of the first test). Up in a list with disabled items ends at item 0 and down past the end without wrap sets the selection to 1; the down branch's scroll-selector code is dead ($t3 is never set). Select reads the visible selection twice (before and after the callback) and counts the menu's hidden items again without clearing the counters. AMenuChangeMVAR with flag 8 takes its step from the variable's text group pointer. AMenuLinkItems walks without looking for the list's end. AMenuAddMIT's first item sets the count to 1 whatever it was. AMenuSetMITColour's dimmed colours halve green and blue only. AMenuDisplayNewScroll steps by the active menu's line height, not its own, and stores the lines' offset in a byte (from y's low byte). AMenuAreaMenuSetup keeps its new-row flag across strlen with `sq`/`lq`; the flag is cleared when the list ends at 0xaa. AMenuProcessAreaMenu reads the grid's size before the grid is laid out again, and its left search resets to the last column when it reaches column 0. AmenuCalcSizeMIT measures every choice but the last and, for a tab-setting line, returns the line's own width (it reuses the register); the display sets tab stops from 1, the sizing from 0. AMenuDisplayOptions with no options list turns the screen-adjust mode on. BuildProgress with a card other than -1, 1, 2 uses its caller's $s2 as the page's offset (read from the running context). DisplayProgressEntry trims its copy of "Reverse" from the byte before the buffer when the string is empty. PS2ScrollMenu's speed, once past 0 with up or down held, jumps straight to the full speed. Divisions that trap on 0 (AMenuCalcSize's line height in a scrolling menu, DisplayUIbar's maximum): setups never give 0.
- Stale stack: DisplayUIbar draws its black frame with a rectangle whose flags word (frame + 0x20) and fix byte (+ 0x37) it never sets. Its only caller, AMenuDisplayMIT, calls it right after FontPrint, whose callees leave saved registers there: SpriteRenderFont saves FontPrint's $s4 (the sprite parameters' address, 0x1ed4c0) at that word, and a key picture leaves AMenuDisplayPsxKey's saved $ra (0x18a320); both have bit 0 clear, so the frame is drawn opaque. The native FontPrint and FontSpecialCharacterOrColourChange (`font.cpp`) now store those words (and $s5) where the originals' callees do: 3 of 40 AMenuDisplayMIT inputs and 4 of 40 AMenuDisplay inputs differed before. A slider whose text draws nothing (empty, or only a colour change) still takes the flags from whatever the stack held; for a colour change the fix byte comes from FontSpecialCharacterOrColourChange's saved $s0, which the native now stores too (seed 9494, 2026-11-20). The other partly built parameters are not read: the sprite functions ignore `code`, RectRenderGouraud reads only the flags, and DisplayTrackGraphicBorder's flags are 0 (so `fix` is unused).
- Fixes after the first test (97 of 101 passed the first run): the AMenuProcess condition above; the font's stack words; two setup faults (a null item followed into low memory, and the table entries before level 1).
- Harness (`rc_decomp.cpp`): (1) the random test now treats the page at address 0 like the scratch area: restored between the two runs, compared, and put back after the input. A function that follows a null pointer writes there (AMenuProcess with no selected item sets flags and a selection at addresses 0x17 and 0x63), the original's writes were not undone before the native run, and one AMenuProcess input in 300 differed on every dump for that reason alone. Setups zero the first 0x100 bytes, as the game has them. `--all` is unchanged by it. (2) `RC_SHADOW_DIFFS=1` lists the first differing bytes of a whole-RAM input with their 16-byte rows from both runs. The "global" line of a whole-RAM mismatch is printed after RAM is put back and means nothing. (3) `RC_SHADOW_LIVE_ONLY=name,name` samples only those functions' calls live, so a unit under test gets the whole comparison rate. Overrides: `RC_SKIP_INTRO=1` leaves out the legal screen, movie and Dolby screen (about 95 of a 120 s run) and goes straight to the front end. No runtime change.
- 55 planted errors (17 in the lists and drawing, 12 in sizing and display, 12 in input and the drivers, 14 in the pages), each rebuilt and run alone on seeds 0 and 1: 50 failed at once; 4 passed at first and failed after widening: AMenuCalcSize's scroll-line count tested as a byte (a scrolling menu 257 lines high: AMenuCalcSize has its own setup now), AMenuDisplay's scroll window with a non-zero start (scrolling menus more often, the start non-zero in 60%), AMenuProcess's second tag that keeps its sound (0x10000224: 30% of inputs now select a tag-only item under each menu tag), xxxBuildTimeTrials' jump list end mark (the list was all end marks beyond entry 8: it is now 20-40 entries long in 30%); one is equivalent (AMenuProcessNewScroll's `most > 0` in the scroll limit: the position is already 0 whenever nothing overflows). Thin at 40 whole-RAM inputs: several AMenuDisplayMIT and AMenuProcess errors were caught by 1-3 inputs per dump, so those two get more inputs below.
- Oracle: seeds 0-2 on the four level dumps and the menu dump (300 inputs, 40 for the drawing ones), 0 differences; seed 3 with 3000 inputs for the 27 larger non-drawing ones (AMenuProcess, the other drivers, the input, sizing, selection and scroll functions), 0 differences; seeds 4-11 for the 38 drawing ones (1,600 more inputs each), 0 differences. `--all` (2026-11-18): 1330 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (467 s).
- Live (RTX 2060, 120 s each, `RC_SHADOW_LIVE_ONLY` set to the 101 names): 3,780 comparisons of AMENU calls, 0 mismatches. Four normal boots with a scripted pad (`PS2X_PAD_REPLAY`, a walk made by a script: into a menu, around it, sometimes deeper, back out; 724, 251, 75 and 129 compares): the front end is only reached after about 95 s, so about 500 menu frames each. Four with `RC_SKIP_INTRO=1` (6,200 game frames each): AMenuProcessAll native (471 compares: AMenuProcessAll 47, AMenuDisplayOptions 345, BuildTimeTrials 10 of 198 calls), then with the drivers in `RC_DECOMP_SKIP` so that what they call is compared by itself (720: AMenuDisplay 308 of 7,119, AMenuNewProcessInput 48, SetTextOffsetFiddleFactor 283, DisplayTTEntry 8, AMenuChangeMVAR 2; 739 on a second walk with AMenuDisplay and the page parts skipped too: AMenuDisplayMIT 78 of 18,580, AMenuCalcSize 108, AMenuSetMITColour 90, AMenuDisplayTitle 87, AMenuGetColourSet 133, AMenuDrawBorder 25, AMenuNewProcessInputSub 14; 671 on a third walk). A tail jump in recompiled code goes past the table, so AMenuProcess (from AMenuProcessAll) and AMenuDrawRect (from AMenuDrawBox) are compared only inside their callers. The walks went in and out of several menus (items selected, variables changed and backed out of: AMenuSelectMenuItem 11, AMenuChangeMVAR 9, SpecialCaseMusicVolFixupBackout 25 calls on one walk) and reached the time-trial page and the Track Editor's grid (seen in the screenshots), not the progress card, the name entry, a scrolling list or the Track Editor's help: those are oracle only. Level 17 (115 s, 3,416 compares): only the known InputSnapshot, TaskProcess and ObjectSfxDoAll artefacts. Screenshots at eight fixed fields of the skip-intro walk with the batch native and with all 101 in `RC_DECOMP_SKIP` show the same screens (the time-trial page with its pictures, times and key hints; the Track Editor); they differ only by where the scroll and the walk had got to. 1431 of 2,486 native.

FRONT, CAROUSEL, CREDITS (2026-11-18, `src/front.cpp` (setup, frame loop and teardown, the tag conversions, camera destinations, podium hand-over), `src/front_menu.cpp` (ParseSelectionTags and the menu helpers: confirmation text, vehicle stats, key page, reward and memory card messages, banner, item hiding), `src/front_rewards.cpp` (cheats, rewards, time trials, car and track availability), `src/carousel.cpp` (the turntable), `src/credits.cpp`, shared declarations and helpers in `src/front.h`, setups in `src/front_fuzz.cpp`, Opus): all 79 functions native and registered in both builds, every one with an oracle setup (none NOFUZZ; FrontEndInit, FrontEndProcess and CreditsDisplay are BLOCKING_SETUP_HEAP: their setups replace the level load, the frame waits and the memory card, and end the frame loops after 1-30 frames). 1510 of 2,486 native (`tools/decomp_progress.py`, which counted 0 since the registrations lost their addresses, now maps names through `generated/usa/rc_fns.h`).
- Europe variants (the convention is in "Decompilation"): the 11 FRONT functions in `changed_functions.txt` are all `RC_VERSION_VARIANT`, registered in Europe. Real differences (`#if RC_VERSION_EU`): FrontSetupClass, PathPilotEndCallbackHOP and FEStartPos leave the menus alone while no language is chosen (activeLanguage -1: the language menu comes first; USA sets English); ScreenAdjust's box is 224 lines high, not 208; DisplayRCRevengeBanner's logo comes down to y 36, not 30; BuildKeyDefinitions no longer sets the page's y (0x13), and outside a pad-configuration group its configuration falls back on $a3, not $a2; ProcessRewardMessage flies the camera to the menus (flyTheBleedinCameraG) when the "game loaded" message (14) is dismissed. Same behaviour, shared body: FrontEndInit (registers only), FrontEndProcess (the first-entry block reordered, same stores), CameraDestination (store order), ParseSelectionTags (two statics stored in the other order: version_diff's "new language variable" was the gp offset compared at the same instruction, not a new variable). `tools/asm_facts.py` reads Europe with `RC_VERSION=eu`; `tools/asm_listing.py Name --diff` (new) shows USA against Europe with addresses normalised.
- Leftover registers: TagToCar builds its result in $a1 and returns $a1 for an unknown tag, so in a caller's loop an unknown tag returns the type the previous call found (BuildConfirmTextCar matched the wrong item until `front::tagToCar(tag, a1&)` updated it); CarToTag falls back on $a3/$a2, WorldTrackToLevel builds the world index in $t0 (and BuildConfirmText's WorldTrackToLevel uses the $t0 its caller leaves: ParseSelectionTags passes frontEndVarG or pMenuSystemG's value, HideEmptyMenu its own world index), TagToCup on $a1, BuildKeyDefinitions' set table on $t2. Natives call the helpers with the value the original holds there.
- Calls: everything outside the units through `guest_call` (so setups can replace it), within the units direct. Natives keep the originals' frame sizes (GuestFrame) and leave them before a tail jump, as the original does (`std::optional<GuestFrame>` reset before the call): stand-ins log stack addresses (AColDownCast, NodeCalcWorldPos, MemBlockFree), and the frame depth is what showed it (HandoverToFE on the menu dump, FECarouselInit).
- Setups (`World` in `front_fuzz.cpp`): front-end level data, UI groups (with the 0x100001f1 and 0x1000020b groups the unbounded walks need and the -1 end mark carrying the slider sprite), eight menus with items, variables and texts, tracks, cups, stats, cameras, credits, TSOs; the turntable with the dump's car objects; the global state (front end, main, menu system, rewards, carousel, banner, memory card flags) from the values the code tests. About 130 callees are replaced by stand-ins that log their arguments into scratch and answer from the seed (TimerGet, rand, Init3dFrame, CheckPads, LoadSaveProcess, AMenuNewProcessInput, TSOFindByTag, ObjectCreate, AColDownCast, NodeCalcWorldPos, RendObjRender (also logs the drawn object's head, position and matrix), Rdr_EndFrame (ends the frame loops, advances the field counter)...). Two traps decide what may be replaced: (1) a tail jump in recompiled code goes straight to the recompiled callee, and in the test the original's callees are the recompiled ones, so a function reached by a tail jump anywhere below the units (AMenuDrawBox, CameraSetNewPath, FontSet, RCMusicChain, RCMusicSetVol, RdrPolyFlush, ResTypeSet/UnSetConstructDaemon, SetCameraToThisTag, SfxPlay, SkinAnimTerm, TaskCachedInsert, printf; ObjectDeleteAll where CarouselTerm reaches it) runs for real; (2) a function another native calls directly (not through the table) must run for real where that native runs: AMenuDisplayAll's callees (AMenuSnapsize, AMenuDisplayOptions, AMenuNewProcessInput, GfxP2_RenderDmaSend) for the functions that draw a menu, MemBlockFree under ObjectDeleteAll. Non-heap setups compare only scratch and globals, so a function that frees or links heap memory (CarouselTerm, FrontEndTaskProcess) is SETUP_HEAP. Menus drawn for real use the pause menu of a race dump or the front end's own border and colour sets, never a wild pointer (a stale pause-menu pointer in the Europe menu dump sent AMenuDisplayAll writing into car objects, whose garbage render pointers then reached unaligned addresses, stored differently by recompiled and native code). FrontEndProcess's setup has no key-definition page and only known worlds and tracks: those fall back on registers the native and original frame loops leave differently (tested on their own). ClearAllSecrets: cheat 3 only in the third slot (in the first two it recurses through SetRewards without end).
- Traps: SetCupAvailability walks to the cup menu's group without an end mark; ParseSelectionTags' executeCode tree classified from the listing (the Ghidra tree with joined labels is unreadable); the cup branch's cars set $a1 to %hi(mainVarG) after the first TagToCar; RemapDestTags resets world and track for an unknown pair; SelectionTest's car tags are TagToCar's but 0x79/0x7a; CheckCarAvailability/EnableSingleCar/CarouselSetAvailability read or write address 8 for a car not on the turntable; CarouselDraw's wheel copy leaves the stack copy's angles and flags (sp+0x10) as the stack held them, and the moon rover reads wheel lists 4 and 5 past the 4-entry array; CreditsDisplay's names are text pointers copied with strcpy; CarouselTerm is a tail jump to ObjectDeleteAll (Ghidra shows its body inline).
- Fixes after the first test: no code errors in the 79 natives beyond the leftover-register cases above (BuildConfirmTextCar, BuildConfirmText's $t0, BuildKeyDefinitions' Europe $a3); `#ifdef RC_VERSION_EU` (always defined) made the first Europe variants take the Europe branch in USA (FrontSetupClass, FEStartPos, PathPilotEndCallbackHOP, ScreenAdjust): now `#if`. The rest were setup faults (stand-ins reached past the table, frame depths, wild pointers, heap compare).
- 35 planted errors (26 in USA code, 7 in the Europe-only parts on the Europe oracle, 2 more in CarouselDraw), each rebuilt and run alone on seeds 0 and 1 over the four level dumps and the menu dump: 22 failed at once; 12 passed at first and failed after widening (CheckCheatKeys' 2 s limit: exact gaps; CheckLevelAvailability and CarouselSetAvailability: the whole reward table random; FrontEndProcess's demo wait (> 999): counters of exactly 1000, thin: 1-2 of 40; CameraDestination's world table and RemapDestTags' view: selections and tags 2-4 more often (5-7 and 1-2 of 300); TagToCar's ranges: tags next to the car tags; ParseSelectionTags (two): each code often; CarouselDraw's question mark and wheel mirroring: the turntable's TSO flags were always 0, so CarouselDraw drew nothing (its drawing path was untested until then), and RendObjRender's stand-in now logs what is drawn; killDeadFX: life spans of 1-3; the PAL banner limit: y near it); 1 equivalent so far: none found (all 35 caught).
- Oracle: seeds 0-2 on the four level dumps and the menu dump, both versions, 0 differences (300 inputs, 40 for the whole-RAM ones); seed 3 with 1000 inputs for the 22 larger non-drawing ones, both versions, 0 differences. The final setups were rerun on USA seeds 0-2 and Europe seed 0 (Europe seeds 1-2 were stopped for the reboot). `--all` (2026-11-18): USA 1407 ok, 0 FAIL, 2 known, 3 skipped (the third and fourth are Math_InitSqrtTable/InvSqrtTable's 20 s timeout under load, as before), 98 without a setup (586 s); Europe 1340 ok, 0 FAIL, 2 known, 1 skipped, 90 without a setup (459 s).
- Live (done after the reboot, 2026-11-18, `tools/front_live.sh SEED SECONDS NAMES [native|skip]`, new: the scripted walk from `tools/front_walk.py` (now with an optional depth share; `FRONT_WALK_DEEPER=0.3` stays in the menus for a whole 120 s run, 0.55 reaches a race within a minute), sampled comparisons of the named functions only, screenshots every 600 fields). The native FrontEndProcess and CreditsDisplay call the units' functions directly, so those are compared only with the two drivers in `RC_DECOMP_SKIP`. USA: five walks, 7,468 compares, 0 mismatches (CarouselRender/Draw, ParseSelectionTags, HideEmptyMenu, DisplayVehicleStats, BuildKeyDefinitions, DisplayRCRevengeBanner, MenuItemDisabler, CheckCheatKeys, BuildLockedTracksList, GetTimeTrialTime, FrontEndTaskProcess, SelectionTest, the init/term functions). Europe: three walks, 7,121 compares, 0 mismatches (also the credits: killDeadFX, VfxCallFireWorkRenderers, VfxDeleteFireWorks, SetRewards). Screenshots with the batch native show the right screens on both versions (language menu, race and main menus, cup select and confirmation, car selection with stats and the locked cars' question marks, the time-trial page, the progress card, game and audio options, track lock and Pirate World pages); the native and skipped runs drift apart in timing, so pairs show different screens, as for AMENU. Level 17 (115 s sampled): USA 2,609 and Europe 2,599 compares, only the known InputSnapshot and TaskProcess artefacts.
- Re-check (Opus, new seeds 241 and 242 on both versions): seed 241 failed FrontEndProcess on 1 input of 40 on three USA dumps (Europe passed because its AMenuDisplayNewScroll is the recompiled one). Three causes, all fixed: (1) CarouselRender's loop end read and wrote in another order than the original (the integer matrix pointer re-read after the copy, the position read before the transposed stores, the last of those after the position stores), visible when the render object and physics overlap; (2) FontPrint and FontPrintFX re-read the font's sprite count for each character's width, where the original finds the width table once and keeps each width's address across the sprite call; (3) the actual difference: a scrolling menu's text pointer outside RAM (0xd32db310, kseg2) read by the recompiled code through the runtime's hardware path (an empty string, nothing drawn) but wrapped into RAM by the native FontPrint, which drew junk; FontPrint, FontPrintFX and FontLength now read string bytes as `anim.cpp`'s loadWord does. Found by bisecting the callees through `guest_call` (in the oracle the function table holds the recompiled functions, so a `guest_call` from a native reaches the original) and a whole-RAM before/after comparison of single calls. After the fixes: the 79 plus the three font functions on seeds 241 and 242, both versions, 0 differences; `--all` USA 1409 ok, Europe 1340 ok, 0 FAIL.

ZLIB (2026-11-18, `src/inflate.cpp`, `src/infblock.cpp`, `src/infcodes.cpp`, `src/inffast.cpp`, `src/inftrees.cpp`, `src/infutil.cpp`, `src/zutil.cpp` (adler32, zlibVersion, zError, zcalloc, zcfree, uncompress), shared declarations in `src/zlib.h`, setups in `src/zlib_fuzz.cpp` with `src/zlib_corpus.inc` made by `tools/gen_zlib_corpus.py`, Opus): the game's zlib 1.1.3 inflate, all 29 functions native and registered in both builds (none differs in Europe), every one with an oracle setup. 1539 of 2,486 native (`tools/decomp_progress.py`). The only game caller is BBLoad (`uncompress`, once per level section); BBLoad itself is not part of this.
- Layout and calls: the 0x38-byte z_stream, the 0x18 inflate state, the 0x40 block state (20-byte sub union: left; table/index/blens/bb/tb; codes), the 0x1c codes state and the 8-byte table entries use the generated types (`rc_types.h`; uLong is 32 bits). State is allocated in guest memory through the stream's `zalloc`/`zfree` (guest function pointers: `guest_call`; `inflateInit2_` installs zcalloc and zcfree when the stream has none), the checksum function pointer and memcpy are guest calls, the other zlib functions are direct. Tables are the game's (`sym::inflate_mask`, `border`, `cplens`, `cplext`, `cpdist`, `cpdext`, `fixed_bl/bd/tl/td`, `mark_21`, `z_errmsg`), messages are `sym::crc_tableG + 0x460..`, `sym::border + 0x50..` and `sym::cpdext + 0x78..` (checked against both executables' bytes). Frame sizes are kept with GuestFrame in every function that has a frame and calls anything.
- Compiler findings (the game's code is the 1.1.3 source with these differences): `uncompress` is the 1.1.4 form (`Z_OK` becomes `Z_BUF_ERROR`; unreachable with Z_FINISH, inflate returns Z_BUF_ERROR there); `inflateInit2_` has inflateEnd and inflateReset compiled in; FLUSH writes only `s->write` and reloads only q and m (UPDATEOUT/LOADOUT of 1.1.3), so the input pointers and bit buffer stay in locals across it; the copy in `inflate_codes` is the one-test form (`(q - window) < dist`), not a loop; `inflate_trees_bits`/`inflate_trees_dynamic` take hn and v (huft_build's ninth and tenth arguments) and z (ninth) on the stack, which natives pass in their GuestFrame (`stack_arg`).
- Traps: (1) `huft_build` builds each entry in a local struct whose two padding bytes are never written and copies all 8 bytes (ldl/ldr), so table padding holds stack words: the native keeps c[] (0x0), the entry (0x40), u[] (0x50), x[] (0x90) and the saved arguments (0xd0) in the guest frame below $sp, as the original does, and copies the padding from there. It matters across calls: `inflate_trees_dynamic` runs 0x30 bytes below `inflate_trees_bits`, so its first call finds in the padding what the earlier call left in c[4] and u[8]. EU level 20 and 5 `uncompress` showed it (7 of 40 inputs differed on a table padding byte at heap +2) while USA passed on zeros; the stream setups now fill the dead stack below $sp with random words. (2) Code lengths above 15 index past c[] into the frame (c[33] is u[13], x[j] reads spill slots); the native masks the index (`& 15`), so inputs with such lengths are not modelled; no stream the game loads has them, and the setups avoid them (a state in DTREE/BTREE/CODES with a made-up mode is not made). (3) After Z_MEM_ERROR the block decoder keeps mode DTREE with its length array freed, and a retry reads the freed array while the work space takes its place; the original and native order of reads and writes differ there (zlib's own hazard, never reached by the game): setups turn such a state into a failed one. (4) `adler32` runs its sums in 64 bits and calls `__umoddi3`; the native uses 32-bit sums and `%` (same results, nothing overflows in a 5552-byte block); `inflateSync` marker table is `mark_21`.
- Fixes after the first test: the first run of all 29 passed on USA except `inflate_blocks` (a setup fault: made-up block modes with stale tables gave lengths above 15, trap 2); Europe `uncompress` (trap 1, above). The first mutation round then found setup gaps, not code errors (below). Later a made-up-stream input found a setup hazard (trap 3).
- Setups (`zlib_fuzz.cpp`): 46 real deflate streams (Python's zlib: text, noise, runs, 32-bit tables, mixed; stored, fixed, dynamic and many small blocks; sync/full flushes; zlib header or raw; windows 512-4096 bytes; four with preset dictionaries; empty and 1-byte streams) cut short, with bytes corrupted, replaced by noise or a wrong header; plus made-up deflate data written bit by bit (`craftInput`: stored blocks of every length, dynamic headers with 30/31 counts, repeat codes at the start, one-code distance trees, long codes). A mid-stream state is made by running the original inflate/inflate_blocks over the stream in small input and output pieces (30% of inputs 1-3 bytes at a time, to stop inside headers and symbols), so every mode of inflate, the block decoder and the codes decoder is met with real tables, windows and bit buffers; the function then takes the next step with its own input/output room (down to 1 byte; 258/10 exactly for inflate_fast). Most setups put zalloc/zfree (zcalloc/zcfree, replaced in the oracle's child) on stand-ins that take blocks from a 20 KB arena in scratch (freeing the newest returns its space), log every call (compared) and fail the k-th call in 12% of inputs (the memory-error paths of inflateInit2_, blocks_new, codes_new, the trees and the TABLE/DTREE allocations). zcalloc, zcfree, uncompress, inflateInit_, inflateEnd, inflate_blocks_new and inflate_blocks_free run on the game's real heap with all of RAM compared (40 inputs per dump). huft_build/trees: code length sets from random binary trees (complete, over- and undersubscribed, single, empty, 15-bit, over MANY), hn part-filled. Dead stack below $sp random.
- Mutation round: 58 planted errors across the batch (adler sums, zError index, zcalloc size, uncompress result and length, inflateInit2_ range/nowrap/failure free, the header check, dictionary and check bytes, inflateSync marker and restore, SetDictionary length, inflateEnd, 18 in inflate_blocks/reset/free/new/sync/dictionary, 7 in inflate_codes, 5 in inflate_fast, 8 in huft_build (including its stack padding and frame placement) and 6 in the tree functions, 3 in inflate_flush, zlibVersion), each rebuilt and run alone on seeds 0-2: 50 failed at once; 6 passed at first and failed after widening (the window-size check: wrong-window inputs 4% -> 12%; the table symbol limit 29, the stored length complement (lengths of 4096 and more) and the repeat code 16 at index 0: made-up streams; inflate_codes' `m > 258` (exact 258/257 room) and its bad distance message (one-code distance tree, small room): codes-state setups); 2 are equivalent: uncompress `err == Z_OK` (unreachable) and inflate_codes' length extra-bits mask `j & 7` (a length has at most 5).
- Oracle: seeds 0-3 on the four level dumps (300 inputs, 40 for the heap ones), both versions (Europe seeds 0-2), 0 differences; seed 5 with 1000 inputs for inflate_blocks, inflate_codes, inflate_fast, huft_build, inflate_trees_dynamic, inflate and inflate_flush, both versions (Europe without the last two), 0 differences. `--all` (2026-11-18): USA 1438 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (442 s); Europe 1369 ok, 0 FAIL, 2 known, 1 skipped, 90 without a setup (402 s).
- Live (`RC_SHADOW_ONLY=uncompress,inflate,inflateInit_,inflateEnd RC_SHADOW_ALWAYS=uncompress RC_SHADOW_FIRST=0 tools/shadow.sh LEVEL 120 0`): the native zlib functions call each other directly, so only `uncompress` (called by the recompiled BBLoad) is compared: USA levels 17 (2 calls), 5 (3), 18 (2), 20 (3), Europe levels 17 (2) and 5 (1): all level sections matched (every byte of RAM), 0 mismatches. A normal boot of level 17 on the native build ran 60 s without errors.

CARD, LOADSAVE (2026-11-18, `src/card.cpp` (all of CARD.c), `src/loadsave.cpp` (LOADSAVE.c's helpers, file steps, merges, autoload, free-space checks), `src/loadsave_process.cpp` (LoadSaveProcess, LoadSaveCheckModeAvailable, RenderMemoryCards), shared declarations in `src/card.h`, setups in `src/card_fuzz.cpp`, Opus): all 52 functions native and registered in both builds, every one with an oracle setup. 1591 of 2,486 native (`tools/decomp_progress.py`).
- Baseline first (recompiled only, `RC_DECOMP=0`, sandbox `mc0`/`mc1`, `RC_SKIP_INTRO=1` and a scripted pad): the runtime's sceMc* stubs (`ps2xRuntime/.../Stubs/MemoryCard.cpp`) are enough, no runtime change. Save Game (Options), autoload at the next boot ("Game and Configuration restored"), Load Game, overwriting a save, Track Editor save (a closed loop of eight pieces, name typed or blank) and Load Track all work. Files: `BASLUS-20153G/` (the 0x2000-byte save, icon.sys, slime1-3.ico) and `BASLUS-20153T<name>/` (track file, icon.sys, slime1.ico); Europe writes `BESLES-50077G/`, and its game file is byte-identical to USA's for the same state. The stubs model both cards as present, formatted PS2 cards whose commands finish at once (sceMcSync answers -1 when nothing is running), so unformatted, missing, full or failing cards are reached only in the oracle.
- Calls: libmc through the function table (`card::mc`, guest_call), as are the game's other outside calls (SfxPlay, InputHit, the heap, ResBinaryChecksum, AMenuProcessAll, BuildProgress, TEdit*, RectRender/SpriteRenderScaled); the two units' functions call each other directly. Locals passed by address (libmc results, file step results, LoadSaveProcess's 50 result words, paths) sit in GuestFrames at the originals' offsets; CardCreateIconHeader's ninth argument is read with `stack_arg` and natives store it at their frame's $sp + 0.
- Registration: every function that calls libmc (directly or below) is `RC_DECOMP_FN_BLOCKING_SETUP`: a live comparison would run its card commands twice against the runtime's state outside RAM (the pending command, open files, files on disk), so they are checked offline and counted live. The 16 others (CardCreateIconHeader, the trivial CARD ones, default/unique track names, extract/insert, both merges, LoadSaveInit, LoadSaveSetupClass, RenderMemoryCards) are ordinary `SETUP` registrations, compared live.
- Leftover registers: LoadSaveFileExists and LoadSaveFileRename return their caller's $t0, LoadSaveFileErase its $a3, LoadSaveWriteFile its $t1 when subState is not one of their steps. The registered functions read them from the running context; LoadSaveProcess passes its entry $t0/$t1 and frameCnt (its $a3), which is what the original holds at those calls.
- Europe variants (`RC_VERSION_VARIANT`, `#if RC_VERSION_EU`): LoadSaveMergeGameDataWithLoadedData's display top 0x30 -> 0x38 (PAL); LoadSaveKeepCheckingFreeSpaceOnCards returns 4 (space OK) instead of 2 when neither card is ready: `asm_listing.py --diff` showed this as a reordering (a `nop` where USA has `addiu $v0, 2` in a delay slot, so $v0 keeps the 4 set two instructions earlier) and the Europe oracle caught it, 54 of 300 inputs; LoadSaveProcess: a track picked to load no longer resets the confirmation's selection, and a loaded track returns 1 at once (no "Load successful" page); LoadSaveCheckModeAvailable: a game save that cannot be read or fails its checksum frees the buffer and shows an error (USA offers to overwrite it), and the load question's selection is not reset.
- Setups (`card_fuzz.cpp`): libmc is a script: every call logged into scratch (names and buffers hashed), answered from the seed; a started command's result waits for sceMcSync (mode 1 answers "running" 0-70% of the time); GetInfo gives PS2/PS1/PocketStation/no card, formatted or not, free clusters around 75 and 206; GetDir lists game saves, "Track<n>" saves, typed names and others; reads of 0x2000 bytes give a good save (correct checksum) 0-90% of the time; opens, reads and writes fail to start, fail, or come back short. The heap is a scratch arena (MemBlockAllocLo/Free/Set32 stand-ins; MemBlockCopy32 stays real: the originals tail-jump to it), so every setup compares scratch and the globals and runs 300+ inputs. World: both card directories, loadSaveVarG (every state 0-71 and junk; the busy states more often; subState matching each file step 88% of the time; counters near their end), 45 message headers, the menu system (executeCode from the codes each page tests, typed names with spaces, blank or already on the card), the front end's flags and game state, random dead stack.
- Traps: (1) a result libmc never writes: the game ignores whether a sceMcClose of a file it just opened started, and a close that did not start leaves the next sceMcSync answering -1, so CardReadData/CardFileExistsNow/CardWriteData then read a stale stack word, which in the original is a register the recompiled CardCreateIconHeader saved there (native callees save nothing). Real libmc refuses a close only for a bad descriptor; the fake does the same (not modelled: a close refused for another reason). (2) RenderMemoryCards never writes the sprite's `code` byte or the rectangle's `fix` byte (stale stack); SpriteRenderScaled never reads `code` and RectRender reads `fix` only with flag 0x10 (here flags 1), so the stand-ins hash the parameters without them. (3) GET_CARDDIRECTORY's and CONFIRMING_FORMAT's status tests are unsigned (`sltiu`), not as Ghidra shows them. (4) The trailing-space trim in the track name works on revolt2TrackSaveId (Ghidra writes it as revolt2TrackSaveName + 0x20). (5) LoadSaveCheckFreeSpaceOnCards and LoadSaveKeepCheckingFreeSpaceOnCards answer differently for "card 1 not ready, card 2 not ready" (1 against 2, Europe 4).
- Fixes after the first test: the native code had one error, the Europe KeepChecking result above. The rest were setup faults: the fake's RAM check excluded the stack (it is below 0x100000), so libmc results were never written; Delete/Format stand-ins logged $a3, which they do not take; the rectangle was hashed over 0x38 bytes (into the original's saved registers); the close and stale-byte cases above.
- Mutation round: 46 planted errors (13 CARD, 18 LOADSAVE helpers, 15 in LoadSaveProcess, LoadSaveCheckModeAvailable and RenderMemoryCards; 6 of them in Europe-only code, checked on the Europe oracle), each rebuilt and run alone on seeds 0 and 1 over the four level dumps and the menu dump: 38 failed at once; 8 passed at first and failed after widening (GetInfo's format word other than 0/1; a card with Track1-Track14 for the default name's limit; six deep LoadSaveProcess paths: the card change sound, the progress card's scroll start, CHECKING's card choice, a GAME_SAVING_PATH3 result word, SHOW_ERROR's count, TRACK_SAVING_PATH2_A's subState: the busy states are now drawn more often, answers matched to each page, and 1500 inputs); none equivalent. Several deep LoadSaveProcess errors are caught by only 1-5 inputs in 1500, hence the 3000-input runs below.
- Oracle: seeds 0-2 on the four level dumps and the menu dump, both versions, 0 differences (300 inputs each); LoadSaveProcess and LoadSaveCheckModeAvailable seeds 3-4 with 3000 inputs, both versions, 0 differences. `--all` (2026-11-18): USA 1490 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (447 s); Europe 1421 ok, 0 FAIL, 2 known, 1 skipped, 90 without a setup (406 s).
- Live (RTX 2060, scripted pads with `RC_SKIP_INTRO=1`, each under 120 s): USA save game then load game on a fresh card, native (LoadSaveProcess 1,042 calls) and with all 52 in `RC_DECOMP_SKIP`: the five files byte-identical, and identical to the recompiled-only baseline; second boot (autoload) with the drivers skipped so the inner functions are compared: 553 comparisons, 0 mismatches (RenderMemoryCards 544, extract, merge, init, setup); overwriting the save native vs skipped: same file. Track Editor (on a copy of the baseline card: a timed track build does not replay reliably, the editor's timing differs from run to run): Load Track then Save Track with a blank name (default "Track1") native vs skipped: identical files; with the drivers skipped, 463 comparisons, 0 mismatches (CardCreateIconHeader, the default and unique names, RenderMemoryCards 454...). Europe: save then load game, native vs skipped, identical files; Load Track (straight back to the editor, as Europe does) and Save Track, identical files. The libmc callers are counted, not compared, live (above).
- Open: the sampled demo-race check (`RC_SHADOW_RATE=20 RC_SHADOW_FIRST=1 tools/shadow.sh 17 115 0`) stays on the loading screen this session (82-90 compares, all boot-time), also with the whole batch in `RC_DECOMP_SKIP` and with the batch's files removed from the build (same HEAD as the ZLIB batch); without `RC_SHADOW` USA level 17 races normally, native and with the batch skipped. Not investigated (Europe not tried). Unformatted, missing, full or failing cards, formatting and the second card are exercised offline only (the runtime's stubs never produce them).

TEDIT, part 1 (2026-11-18, `src/tedit.cpp` (set-up and tear-down, the grid of track units, the track and cursor module lists, slopes, restrictions, the save buffers, the editor's frame dispatch), `src/tedit_cursor.cpp` (cursor restrictions, the edit menu's selection and what it offers, placing and deleting modules, the error check, the 2D map's units, the start grid's cameras, the small frame functions), `src/tedit_menu.cpp` (the edit menu's layout, the resource meter, the 2D map's grid lines: Europe variants), `src/tedit_frame.cpp` (the pad, the grid editor's control and display steps, the camera), shared declarations in `src/tedit.h`, setups in `src/tedit_fuzz.cpp`, Opus): 88 of TEDIT.c's 119 functions native and registered in both builds, every one with an oracle setup. 1679 of 2,486 native (`tools/decomp_progress.py`).
- Left recompiled then (31, about 45 KB of the unit's 65 KB; native since part 2, below), in three families: the cursor engine and the big UI (`TEditAdjustCursorModule` 6.7 KB, `TEditBuildTransitionCursorModules`, `TEditDisplayMainMenus` 7.3 KB, `TEditRenderEditMenu`, `TEditProcessEditMenuKeys`, `TEditProcessPlaceStartGrid`, `TEditProcessRotateStartGrid`, `TEditDisplay3DGridLines`, `TEditRenderTrack`, `TEditDEBUGDisplayCursor` (the fifth Europe variant: one constant, 0x26 -> 0x1c)); auto-complete and random tracks (`TEditGetAutoCompPieceScore`, `TEditGetAutoCompAllPiecesScore`, `TEditAutoCompRemoveLastPiece`, `TEditAutoCompPlacePiece`, `TEditMenuDoCompleteTrack`, `TEditRandomTrackAssignStartGrid`, `TEditRandomTrackPlaceSpecialPiece`, `TEditRandomTrackGenerate`, `TEditMenuDoRandomTrack`); turning a built track into a race level (`TEditGeneratePreTColData`, `TEditConstructAINode`, `TEditGenerateTrackAINodes`, `TEditGenerateTCol`, `TEditUpdateStartGridPositions`, `TEditUpdatePickupNumAndPositions`, `TEditConvertTrackToALF`, `TEditRenderGameTrack`, `TEditGenerateMemCardIconFromLevel`, `TEditGenerateHudMapForTrackLevel`, `TEditRenderTileToHudMap`, `TEditCopyHudMapForTrackLevelToVRAM`). Part 1's natives called them with `guest_call` (direct calls since part 2, but for `TEditDisplay`'s call of `TEditDisplayMainMenus`, which its setup stands in).
- Data (from a Track Editor RAM dump, `build-oracle/dumps/tedit.bin`, new: front end, Track Editor, a few pieces placed; `tools/oracle.sh --level tedit` runs on it, `--all` does not): 42 edit modules (1 x 1, 2 x 2, 3 x 3; direction change 0, 1 or 3; height change; in and out slopes; covered units as 3-byte entries in shared, overlapping arrays; a tile per unit), the 50 editModuleListG entries (module id, flag 1 mirrored: slopes swapped and negated), the grid 16 x 16 in three layers of 8-byte units (index x + 16 y + 256 layer), the edit menu 5 slopes x 7 modules (editModuleListG 13-35 in order) and 2 x 7 specials (36-49).
- Europe variants (`RC_VERSION_VARIANT`, `#if RC_VERSION_EU`), all PAL screen constants: `TEditRender2DModule` (the 2D map 12 lines lower: 0x21 -> 0x2d), `TEditInitialiseEditMenu` (the edit menu's y 0x14 -> 0xa), `TEditRenderResourceMeter` (the meter 10 lines higher: box 0x14-0x24 -> 0xa-0x1a, bar 0x15-0x23 -> 0xb-0x19; its frame 0xf0, not 0xe0), `TEditDisplay2DGridLines` (the map's top and bottom 0x20/0xc0 -> 0x2c/0xcc). `asm_listing.py --diff` on the other 84: relocations only.
- Registration: `TEditInit` (the level load), `TEditTerm` (a test race tail-jumps into `LoadingInit`: movie, music RPC) and `TEditDisplay` (`TEditDisplayMainMenus` reaches `LoadSaveProcess` and libmc) are `RC_DECOMP_FN_BLOCKING_SETUP(_HEAP)`: the first live run compared the last two and found 3 differences in `menuSystemG` and `loadSaveVarG` (a card command run twice) and 2 in `TEditTerm` (the loader); everything else is an ordinary setup and compared live.
- Leftover registers and stale stack: `GenerateTrackFromTrackModuleList` with an empty list sets the cursor's slope from its caller's `$a3` (read from the running context; its native callers never pass an empty list); `TEditGetEditMenuAvailSlopeAndModule` stores the module and slope only at its end (Ghidra shows stores inside the loops), and with every slope restricted leaves slope 5 and the module from the caller's `$a1` (never in the game: no restriction touches flat, bit 2); `TEditRender2DModule` and `TEditRender2DHudMapModule` copy a 4-byte flag table to the stack and index it with orientation & 0x7f, so an orientation over 3 reads the original's saved registers (callers pass 0-3, + 0x80 mirrored, and so do the setups); `TEditCameraFollowCursor` leaves the heading as the stack held it for a view direction outside 0-3; `TEditCheckForEditWarnings` would take `pTrackWarnings[-1]` (the just-cleared `placementErrorChecking`) for an error word without bits 0-2 (`TEditPlaceModule` sets only 1, 2, 4). Sprite, rectangle and line parameters keep the bytes the originals never write (`code`, the scales, `fix`) as the stack held them; the callees do not read them.
- Traps: `AddTrackModuleToTrackModuleList` marks the track unsaved only for flag == 1 (the one code error of the first test); `TEditCreateTrackDescFromPermSaveBuffer` takes the first id whatever it is (an empty saved list gives module -1, a module past the table, and `TEditAdjustCursorModule`'s byte-sized counters then loop for ever); `TEditGetTileSprPtr` reads the entry past `moduleToColListG` for an id not in it; `TEditGetEditMenuAvailModuleForSlope` searches left first for columns 0-3 and right first for 4-6, ending on 7 or -1; `TEditProcessEditMenuSpecialSelection` indexes `specialRestrict[rowNdx - 2]` (before the array for rows 0-1) and its "down" search (at or left of the column, then right) is read from the listing; `TEditGenerateTrackAINodesFinishDist` keeps the total in a register and stores it once at the end; `TEditClearTrack` and the restriction loops are unrolled in the original.
- Setups (`World` in `tedit_fuzz.cpp`): the edit modules shaped as the game's (on the Track Editor dump the level's own half the time), editModuleListG with a few entries changed, the grid with its layers filled at five densities, tile shapes with base heights, the track's module list (up to 47) and start, the cursor and its modules, the edit menu's cells, restrictions and specials, `tEditVarG`'s state from the values the code tests, the permanent and memory card save buffers (checksum right 70%), a menu system and sprite table in scratch, the sticks. Functions that walk the track over the grid (`TEditInit`, the track builders, the cursor and map drawing, the error check, deleting) get a short track (1-3 modules) from near the middle with eight rows' room around the grid and empty upper layers: a long random track wanders off the grid and `TEditAdjustCursorModule` then writes units over the setup's other data, and a fourth layer is written past the grid's three (as in the game). Stand-ins (logged into scratch, answered from the seed): the heap (a scratch arena), `InputHit`/`InputHeld`, the level load, the car set, sounds, the menu builders and drawing (`SpriteRenderNew`/`Scaled`, `RectRender`, `RectRenderGouraud`, `LineRender2D`, `TileRender`, `TEditRenderTileToHudMap`: their parameters hashed without the stale bytes), `GetCameraFromTag`. Run for real: the tail-jump targets (`TileInit`, `TileTerm`, `TEditCameraFollowCursor`, `LoadingInit` with `bLoadingG` set, `TRdr_VUShape` for the sky: the level's own on the Track Editor dump, else the effects' shape) and the recompiled TEDIT functions the natives call (`TEditAdjustCursorModule`, `TEditBuildTransitionCursorModules`, the start grid handlers). `*Heap` setups (the five that tail-jump into `MemBlockAllocLo`/`Free`) use the dump's real track blocks.
- Fixes after the first test: one code error (the flag above). Setup faults: `TileInit` stood in although `TERInit` tail-jumps into it (`TEditInit` differed in `tileVarG`'s matrices); random tracks off the grid (timeouts); module ids beyond RAM; orientations over 3; the drawing stand-ins logging a register that is not an argument. Seed 2 later showed one input in 300 (a fourth layer written over the module table, so the recompiled `TEditAdjustCursorModule` returned a garbage slope read differently by the two runs): the walked setups now keep the upper layers empty.
- Mutation round: 72 planted errors (71 across all 88 functions, 4 of them in the Europe-only parts and run on the Europe oracle, plus one replacement), each rebuilt and run alone on seeds 0 and 1 over the four level dumps and the Track Editor dump: 63 failed at once; 7 passed at first and failed after widening (the card buffer was a copy of the permanent one, so `TEditExtractTrackDescFromSaveBuffer`'s last 8 bytes copied nothing new: it now differs in 60%; `TEditCheckCursorMinMaxHeightConstraints` twice: no elevation reached the top or bottom heights, now 30% near them; `TEditCopyAINodePosToCameraNode`'s 0x401: the node behind now sits 0x3fc-0x404 away in 40%; `TEditProcessEditMenuSpecialSelection`'s right search: the second special row closed but one column in 40%; `TEditDisplayGridEdit`'s blink at 500 ms: times on the edge in 40%; `TEditRenderSkyDome`'s tint, replaced by one with a strength byte); 2 equivalent (`TEditGetInput`'s `x > 0` against `x >= 0` past a dead zone of 0x50; a sky tint of 1, whose strength byte is 0).
- Oracle: seeds 0-3 on the four level dumps, the menu dump and the Track Editor dump (USA) and the four level dumps and the menu dump (Europe), 300 inputs each (40 for `TEditDisplay`), 0 differences with the final setups. `--all` (2026-11-18): USA 1578 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (465 s); Europe 1509 ok, 0 FAIL, 2 known, 1 skipped, 90 without a setup (421 s). The camera setup timed out once on seed 3 (its far node overwritten by the new 0x400 node): fixed before these runs.
- Live (RTX 2060, `RC_SKIP_INTRO=1`, each under 120 s; new `tools/tedit_walk.py` (into the editor, the start grid turned and placed, then pieces chosen, added and deleted, the view turned, the 2D map held, the far view, the editor's menu) and `tools/tedit_live.sh SEED SECONDS NAMES [native|skip]`): USA walk with all 88 compared, 1,731 compares, 0 mismatches; again with the drivers (`TEditControl`, `TEditDisplay`, the grid edit steps, `TEditInit`, `TEditTerm`, the cursor rebuilders) in `RC_DECOMP_SKIP`, 1,772, 0. Load then save (a track saved earlier, from `decomp/recordings/session1_memcard`: Load Track, Save Track to an empty slot with a blank name, "Track1"): native and all 88 skipped write byte-identical files; compared 1,592 and (drivers skipped) 1,793, 0 mismatches. Load then Play Track (the built track as a race: `TEditTerm`'s race branch, `TEditSetupTCLvLClass`/`TALvLClass`, `TEditGenerateTrackAINodesFinishDist`, `TEditConstructStartGridCameraPaths` and the camera node copies, the hud map's units): 1,261 and 1,522, 0 mismatches. Europe (the same scripts after the language menu; the track copied to a `BESLES-50077T` card folder): walk 1,547, save 1,130 and 1,266, play 1,418 and 1,660 compares, 0 mismatches; save native and skipped byte-identical. Screenshots of the native and all-skipped walks show the same editor screens (start grid, pieces, warnings, the 2D map, the far view, the menu), drifting apart in time as for the menus. Level 17 sampled (`RC_SHADOW_RATE=20 RC_SHADOW_FIRST=1 tools/shadow.sh 17 115 0`): USA 2,558 and Europe 2,592 compares, only the known `TaskProcess` and `InputSnapshot` artefacts (the race now starts again: the CARD batch's loading-screen stall did not recur).
- Not driven by the scripts: the editor menu's Help Screen, Options and New Track (`TEditDisplayHelpScreen` is oracle only), the special rows of the edit menu; the second card and failing cards (as for CARD).
TEDIT, part 2 (2026-11-18, `src/tedit_adjust.cpp` (the cursor engine: `TEditAdjustCursorModule`, `TEditBuildTransitionCursorModules`), `src/tedit_autocomp.cpp` (Complete Track and Random Track: the scoring, the two searches and their helpers), `src/tedit_edit.cpp` (the start grid's and the edit menu's keys), `src/tedit_draw.cpp` (the height panel, the track's tiles, the 3D grid lines, the edit menu), `src/tedit_level.cpp` (the built track as a race level: collision arrays, AI nodes, start grid, pickups, landscape parent, hud map, memory card icon), `src/tedit_mainmenu.cpp` (the editor's menu), setups added to `src/tedit_fuzz.cpp`, Fable): the 31 functions part 1 left, so all 119 of TEDIT.c are native and registered in both builds, every one with an oracle setup. 1710 of 2,486 native (`tools/decomp_progress.py`).
- How they work (from the listings; Ghidra's C as a first reading of the unrolled loops and the state machine). `TEditAdjustCursorModule` copies the module's covered-unit bytes and tile words into two heap blocks (index width x i + j with j below the height, whatever the shape; a mirrored entry then takes the first height / 2 columns from the far rows, swaps and negates the slopes and starts from its top), walks them in one of eight orders (four directions, each with a second order for a direction change of 2 or more, which also sets bit 7 of the 2D pictures' orientation) and per covered unit does what its flag says (1 `TileRender` and the 2D picture, 2 `TEditPlaceModule`, 4 the 2D picture, 8 the hud map's; any other flag only moves the position), then moves height, direction and position to the module's end. Its counters are bytes (a module wider than 127 never ends, as part 1 found). `TEditBuildTransitionCursorModules` looks the slope pair up in `transitionArrayG` (six entries: in, out, the piece, the piece the other way up; the bytes compared unsigned with the whole slope word): one piece from or to flat or between slopes of one side, two through flat from an incline to a decline. The searches keep a stack of 100 entries of 0x9c bytes (the cursor, then the edit menu's 35 cells scored by `TEditGetAutoCompPieceScore` and sorted by insertion, best first), work on a copy in `scratchPadG`, place the best untried cell and step back when none is left; Complete Track draws a frame every sixth step (the track growing, the "working" box, whose button stops it) and gives up after 800 steps, Random Track starts from a random start grid, takes a random one of the cells that fit for the first 14-20 pieces (never counting the 35th), a special piece one time in three, gives up after 100 steps and is tried again until a track closes. The score: -1 if the pieces do not fit or the unit behind the start grid is taken, else points for the heights closing on the start's, for the side of the start the track is on and for the two distances. `TEditDisplayMainMenus` is a state machine on `menuCurrentState` (0 the menu: 21 codes from the menu's items and the message boxes' buttons; 1 New Track and 5 Random Track after "not saved"; 2 and 3 the load and save screens; 4 Quit; 6, 7, 8 the car menus of the test races) with three helpers inline four to five times each (the car menu's names, a car's place in it, the car at a place).
- Things the listings showed that the C did not: the distances of the score are taken from the unit behind the start grid, but for a start facing east from x + 1 as for west (the unit checked and compared is x - 1); `TEditRandomTrackPlaceSpecialPiece` tries only the last two specials of the second row for a fit, then every open special has 5 chances in 23 and the last one drawn wins (the first special if none); the two-player race's code (0x1000022f) is the one menu code left set; `CarToTag`'s second argument at all four calls is what `CheckSingleCarAvailability` left in `$a1` (the address of the reward table), so the car tags stored are always the second player's form; the hud map is built in three steps (the map sprite's 32 x 32 4-bit tile pictures spread to a byte a pixel, each unit drawn 4 x 4 from them into a 64 x 64 byte map with mirror and quarter turns, zero pixels left alone, then packed upside down); the memory card icon marks tile 0x43 (the start grid) with 2; a mirrored editModuleListG entry runs the AI node set backwards for modules below 0x1c (the slopes) and mirrors it for the others.
- Europe: one variant, `TEditDEBUGDisplayCursor` (`RC_VERSION_VARIANT`: the panel 10 lines higher, four constants: 0x26/0x36 -> 0x1c/0x2c and 0x28/0x34 -> 0x1e/0x2a). `asm_listing.py --diff` on the other 30: relocations only (the lines it prints for six of them are the low halves of relocated addresses: tEditVarG 0x900 -> 0xb80, transitionArrayG, mainVarG, scrollMenuTGRPsG; `TEditProcessPlaceStartGrid`'s 188 lines are that one offset, checked by normalising it).
- Registration: `TEditMenuDoCompleteTrack` (it ends and starts frames), `TEditDisplayMainMenus` (the memory card screens, Complete Track) and `TEditCopyHudMapForTrackLevelToVRAM` (a GS image load and `sceGsSyncPath`) are `RC_DECOMP_FN_BLOCKING_SETUP(_HEAP)`; the searches (`TEditRandomTrackGenerate`, `TEditMenuDoRandomTrack`) and `TEditRenderGameTrack` (the sky drawn for real) compare all of RAM; the other 25 are ordinary setups.
- Direct calls and the registers they carry: part 1's natives and the new ones call each other directly (`TEditDisplay` still reaches `TEditDisplayMainMenus` through the table, its setup stands it in). Where the original leaves a register for a callee that reads one it never set, the native caller passes the value: `tedit::completeTrack(s5)` (the camera's time if the search ends at its first step: `TEditDisplayMainMenus` holds tEditVarG's address there, found by the oracle), `tedit::controlEditing` / `processEditMenuKeys(s5)` (the cursor's slope when key 4 finds nothing on the cursor: `TEditControlGridEdit` holds 0x1f0000, found by the Europe oracle), the score's `$s6`, `$s7`, `$fp` from `TEditGetAutoCompAllPiecesScore`, and `generateTrackFromList(0xffffffff)` wherever the grid was cleared just before (`TEditClearTrack`, inline or called, leaves -1 in `$a3`: the slope of an emptied track). Still read from the running context because no caller in the game can reach them: `TEditBuildTransitionCursorModules`' id for a slope pair the table does not hold (`$t3`, `$s0`, `$t1`, `$t0` and `$s3`, or `$t2` and `$s4` by the case), `TEditAutoCompPlacePiece`'s `$fp` and `TEditConvertTrackToALF`'s `$t0` (the slope with nothing placed), `TEditConstructAINode`'s turn start for a direction outside 0-3 (the stack).
- Setups (`World` extended): `teditAdjust` (a module, a position near the middle, the five kinds of flag), `teditTransition` (slope pairs, 8% unknown ones with ids in the leftover registers), `teditAutoComp` (a stack entry, every menu cell filled, the start near the cursor, 8% a start orientation the score does not know), `teditSearch` and `teditRandomTrack` (the heap stand-ins on a 160 KB arena in the spare RAM above the runtime's guest heap, with freed blocks reused: the searches allocate thousands of list nodes; the grid moved there too with empty units all round, since a search can stack a fourth layer or step off the grid; the frame's calls stood in with answers from the seed; `teditRandomTrack` builds a world a track can close in: the level's own modules, table and menu on the Track Editor dump half the time, else one-unit straights and turns on the flat row), `teditKeys` and `teditStartGrid` (the pad's block; the grid's edges and corners), `teditLevel` (32 AI node sets in the spare RAM, a level's start positions, pickups, a ring of nodes), `teditAINodeSet`, `teditHudMap` and `teditHudMapBuild` (the hud buffers in the top of scratch with room either side), `teditGameTrack`, `teditMainMenus` (a menu state and one of the 21 codes or a neighbour of one, the searches' world, the secret cars unlocked or not). New stand-ins: `LineRender3D`, `TileRenderGameROB`, `TColBuildLvlCollision` (its bounds hashed: they are on the caller's stack), `CellRenderInit` (its vector), the GS image calls, `LoadSaveProcess`, `Init3dFrame`, `TimerGet`. Part 1's stand-ins of `TEditDisplay3DGridLines`, `TEditRenderTrack`, `TEditDEBUGDisplayCursor`, `TEditRenderEditMenu` and `TEditRenderTileToHudMap` are gone (the callers now run them).
- Fixes after the first test. Code: none of the 31 bodies needed a change; two callers did, both for a leftover register (the two `$s5` cases above). Setup faults: the search's stack (0x3cf0) larger than the scratch arena; `TimerGet`'s stand-in logging registers that are not arguments; the sky stood in although `TEditRenderSkyDome` tail-jumps into `TRdr_VUShape`; a stack entry's try count past the 35 cells (wild module pointers, a module that never ends); leftover "slopes" outside -2..2 (an unknown slope makes `TEditBuildTransitionCursorModules` read registers in turn); a pickup count of millions; a search stacking a fourth layer over the edit modules in scratch (timeouts: the grid moved); `TEditControlGridEdit`'s setup with nothing on the cursor of an incomplete track (not a state of the game); an edit menu row with no module open in the key setups (the selection then ends on column 7 or -1, `TEditSetNewCursorModule` takes the cell past the row for a module and the pieces to its "slope" come from registers: 1 input in 1,000 of `TEditProcessEditMenuKeys` on the Europe oracle's seed 5, found after the first commit; the key, start grid and search setups now keep one module open in every row).
- Mutation round: 60 planted errors over the 31 functions (one in the Europe constants, run on the Europe oracle), each rebuilt and run alone on seeds 0 and 1 over the four level dumps, the menu dump and the Track Editor dump: all 60 failed. The 23 whose functions use the setups changed last (one module open a row) were run again on the final setups: all failed. Two setups had been widened beforehand for errors expected to slip (`TColBuildLvlCollision`'s bounds, on the caller's stack: confirmed missed on the level dumps with the first stand-in; `TEditAutoCompRemoveLastPiece` emptying the track for the `$a3` slope). No equivalents kept in the list (three candidates were dropped as equivalent when writing it: the height passed to the 2D picture for flags 4 and 8, the score's second distance test, which cannot be true, and the 35th cell's bound).
- Oracle (final code): seeds 0-3 on the four level dumps, the menu dump and the Track Editor dump (USA), seeds 0-1 on the four level dumps and the menu dump (Europe), all 119 TEDIT functions, 300 inputs each (40 for the whole-RAM ones): 0 differences; `--cases 1000` on seeds 5-7 for the big state functions and their callers (the cursor engine, the scoring and the searches' helpers, the keys, `TEditDisplayMainMenus`, `TEditControl`, `TEditControlGridEdit`, `TEditSetNewCursorModule`), both versions, 23 functions: 0 differences. `--all` (2026-11-18, before and again after the last setup change): USA 1609 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (472 s); Europe 1540 ok, 0 FAIL, 2 known, 1 skipped, 90 without a setup (433 s).
- Live (RTX 2060, `RC_SKIP_INTRO=1`, each under 120 s). `tools/tedit_walk.py` now takes a script of keys in place of its random edit and `tools/tedit_live.sh` passes it (`TEDIT_SCRIPT`), with `TEDIT_SKIP` (functions left recompiled in a compared run) and `TEDIT_FIELDS` (screenshot fields). The editor's menu (start) is New Track, Load Track, Save Track, Play Track, Help Screen, Options, Quit; Complete Track and Random Track are the first two items of Options. Three walks, each after the start grid is turned and placed: (1) three pieces added, Complete Track ("Auto-Complete track successful") and its OK, Random Track ("Unsaved track exists. Save?": No), the Help Screen and back, the far view, the 2D map, two deletes, a piece: `x:50,x:50,x:50,st:90,d*5:30,x:90,x:480,x:120,st:90,d*5:30,x:90,d:40,x:150,d:40,x:300,x:60,st:90,d*4:30,x:200,t:120,st:60,r1:120,r1:60,l1:90,o:60,o:60,x:60`; (2) Random Track, Play Track, Single Race, the second car, then the race on the built track (collision, AI cars, start grid, pickups and the hud's map all from the natives) to the time limit: `st:90,d*5:30,x:90,d:40,x:150,d:40,x:300,st:90,d*3:30,x:150,x:150,x:150,x:150`; (3) Random Track, Save Track on an empty card (the name screen's OK with no name: "Track1"), Load Track, "Load track?": Yes: `st:80,d*5:26,x:80,d:36,x:120,d:36,x:240,st:80,d*2:26,x:200,x:150,d*4:36,x:400,x:150,st:80,u:36,x:200,x:150,x:200,d:40,x:300,x:60`.
- Live passes: natives call each other directly and a recompiled tail jump calls its target directly too, so a function is compared only when a recompiled caller reaches it with a `jal`. Each walk therefore ran with all 119 names in `RC_SHADOW_LIVE_ONLY` and, in turn: A nothing skipped (what the rest of the game calls: the level's build and `TEditRenderGameTrack`); B the first drivers in `TEDIT_SKIP` (`TEditControl`, `TEditDisplay`, `TEditControlGridEdit`, `TEditDisplayGridEdit`, `TEditDisplayMainMenus`, `TEditMenuDoCompleteTrack`, `TEditMenuDoRandomTrack`, `TEditGenerateTCol`, `TEditGenerateTrackAINodes`, `TEditGenerateHudMapForTrackLevel`); C the next layer too (`TEditControlEditing`, the two start grid wrappers, `TEditProcessEditMenuKeys`, the two start grid handlers, `TEditRandomTrackGenerate`, `TEditGetAutoCompAllPiecesScore`, `TEditAutoCompPlacePiece`, `TEditAutoCompRemoveLastPiece`, `TEditSetNewCursorModule`, `GenerateTrackFromTrackModuleList`, `TEditRenderCursor`, `DeleteTrackModuleFromTrackModuleList`, `TEditCheckForEditWarnings`, `TEditDisplay2DGridMap`, `TEditRender2DHudMapModule`, `TEditGeneratePreTColData`, `TEditGenerateTrackFromPermSaveBuffer`); D, on walk 2, `TEditDisplayMainMenus`, `TEditAdjustCursorModule`, `TEditRender2DHudMapModule` and `TEditGenerateHudMapForTrackLevel` (for `TEditMenuDoRandomTrack` whole and `TEditRenderTileToHudMap`). Compares, 0 mismatches in every run: USA walk 1 A/B/C 1,252 / 2,033 / 2,512, walk 2 A/B/C/D 1,404 / 2,038 / 2,424 / 1,666, walk 3 (saving, before the load was added) A/B/C 1,118 / 1,666 / 2,095, walk 3 with the load A/B 1,164 / 1,703; Europe walk 1 1,192 / 1,799 / 2,256, walk 2 1,251 / 1,871 / 2,247 / 1,515, walk 3 A 1,148 and 1,194. Of the 31, compared live (USA + Europe calls): `TEditAdjustCursorModule` 632 + 472, `TEditBuildTransitionCursorModules` 197 + 129, `TEditGetAutoCompPieceScore` 221 + 144, `TEditGetAutoCompAllPiecesScore` 11 + 11, `TEditAutoCompPlacePiece` 11 + 11, `TEditAutoCompRemoveLastPiece` 3 + 3, `TEditRandomTrackAssignStartGrid` 3 + 2, `TEditRandomTrackPlaceSpecialPiece` 21 + 14, `TEditRandomTrackGenerate` 3 + 4, `TEditMenuDoRandomTrack` 1 + 1 (the whole search, native against recompiled), `TEditDEBUGDisplayCursor` 499 + 347, `TEditRenderTrack` 1,351 + 926, `TEditDisplay3DGridLines` 2,013 + 1,418, `TEditRenderEditMenu` 495 + 345, `TEditGeneratePreTColData` 1 + 1, `TEditConstructAINode` 64 + 52, `TEditGenerateTrackAINodes` 2 + 2, `TEditGenerateTCol` 2 + 2, `TEditUpdateStartGridPositions` 4 + 4, `TEditUpdatePickupNumAndPositions` 4 + 4, `TEditConvertTrackToALF` 4 + 4, `TEditRenderGameTrack` 2,602 + 1,606, `TEditGenerateHudMapForTrackLevel` 1 + 1, `TEditRenderTileToHudMap` 58 + 58; through their one-jump wrappers (`TEditControlEditing`, `TEditControlPlaceStartGrid`, `TEditControlRotateStartGrid`, compared in pass B): `TEditProcessEditMenuKeys`, `TEditProcessPlaceStartGrid`, `TEditProcessRotateStartGrid`. Not compared live: the three blocking ones (`TEditDisplayMainMenus`, `TEditMenuDoCompleteTrack`, `TEditCopyHudMapForTrackLevelToVRAM`: native in every run, their results on screen and in the saved files) and `TEditGenerateMemCardIconFromLevel`, which nothing in the game calls (no jal or j in either executable: the saved tracks use the disc's `slime1.ico`); it is oracle only.
- Saved files and screenshots: the random track saved as Track1 (walk 3) is byte-identical in the native run, the run with all 119 skipped, and passes B and C (USA, the 8,192-byte track file, `icon.sys` and the icon; Europe native against all skipped, `BESLES-50077TTrack1`): the replay gives the same seed, so the native search builds the same random track as the recompiled one, and the saved file is loaded back ("Load successful") into the same grid. Screenshots of the native and all-skipped walk 3: USA 25 of 25 and 13 of 13 pairs with no pixel differing by more than 24 (summed over the channels); Europe 19 of 21, and with the load the same screens with up to 0.3% of the pixels differing (the pulse of the menu, a field apart). Level 17 sampled (`RC_SHADOW_RATE=20 RC_SHADOW_FIRST=1 tools/shadow.sh 17 115 0`): USA 2,565 and Europe 2,594 compares, only the known `TaskProcess` and `InputSnapshot` artefacts.
- Open or not driven: the editor menu's New Track (oracle only: every code and state of `TEditDisplayMainMenus` is in its setup), Time Trial and Multiplayer Race (the car menus' states 7 and 8 are oracle only), Complete Track failing or stopped by the player (oracle only; live it succeeded), the second card and failing cards (as for CARD). The leftover-register paths listed above are exact only for the callers named there; none was found reachable in the game. Not established: whether the game can leave a slope row of the edit menu with no module open (if it can, the original takes the cell past the row for a module, and the native follows it only as far as the registers named above). Europe has no Track Editor RAM dump (the Europe oracle runs on the level and menu dumps, where the setups build the editor; the level's own modules are used only on the USA dump).
LEFTOVERS (2026-11-19, `src/main.cpp` (`printf`, `main`, `MainLoop`; `MainTrackEdInit/Process/Term` and `MainTerm` registered), `src/anim.cpp` (`AnimUpdateAnims`), `src/tso.cpp` (`TSORender`, `TSOPlaySfxBoned`, `TSOPlaySfxVert`), `src/gfx_p2.cpp` (`GfxP2_Init`, `GfxP2_Term`, `GfxP2_LoadTex`, `GfxP2_LoadTexMip`, `GfxP2_RenderDmaSendActual`), `src/visfx5.cpp` (`Vfx2PodiumInitialise`), `src/visfx3.cpp` (`Vfx2CloudCarouselCar` registered), new `src/bb.cpp` (`BBLoad`, `BBTransferSRAM`); setups in `src/main_fuzz.cpp`, `src/anim_fuzz.cpp`, `src/display_fuzz.cpp`, `src/res_fuzz.cpp`, `src/object_fuzz.cpp`, `src/visfx_fuzz.cpp`, `src/sfx_fuzz.cpp`, Opus): the last 20 game functions native and registered in both versions; 1730 of 2,486 native, every function of the game's own source files (the SDK and C libraries are what is left). The three PSXDEFS functions named in the batch (`_Vec16Normalise`, `_Vec32Length`, `_Vec32Normalise`) were already native, registered as `ps2__Vec16Normalise` etc. (MEM ... PSXDEFS write-up).
- What they are. `printf` (MAIN.c) is the game's own, with its body compiled out: a variadic function that stores `$a1-$t3` (and in Europe `$f12, $f14, $f16, $f18`: the one changed function of the batch that is more than relocations) into its 0x80-byte frame and returns, `$v0` untouched. The recompiler replaces it by name with the runtime's `printf` (it does so even with the name removed from `stubs`), which formats the text (shown only in logging builds) and returns a length; the native does what the game's does. It is registered with a new macro, `RC_DECOMP_FN_SETUP_REFERENCE(name, setup, reference)` (`rc_decomp.h`): live and random comparisons run a transcription of the instructions in the recompiled code's form (`printfInstructions` in main.cpp) as the original, since there is no recompiled original. `main` (registered as `ps2_main`; `mainOnTopOfRamStack` in the overrides now goes through `decompOr`) reboots the IOP with the game's image (polls `sceSifRebootIop` and `sceSifSyncIop`), loads the seven IOP modules, stores its `$sp` in `stackStartG` and calls `MainLoop`. `MainLoop` is the mode loop (`toDo` 1 front end, 2 Track Editor, 3 race or cup, 4 attract demo with `MainDemoEndTask` after 30,000; `status` 2 restart, 4 and 0x40 back to the menus, 8 quit); every call goes through the dispatcher so the overrides' wrappers (`RC_BOOT_LEVEL`'s `MainFrontProcess`, `MainGameLevelInit`) still apply; with no valid mode the original spins on a backward branch, the native calls `guest_checkpoint()` there. `AnimUpdateAnims` moves the four groups (linear with velocity, spin, damped swing, bezier path through `returnPoint` twice and `sceVu0Normalize/OuterProduct/MulMatrix` with the level's per-path matrix: the 4x4 local's w lanes and fourth row are never written, so they are what the stack held, kept by using the original's frame (`GuestFrame(0x190)`) and VU0 calls on it). `TSORender` (matrix rebuild, then by kind: vertex-animated (frame advanced, bounce/wrap/stop, vertices blended between key frames through `fptoui`, drawn as a track shape), boned (animation advanced, posed with `MxAnim_OutputFlatFrame` when its frame changed, `SkinAnimRdr`), water, plain render object; a vertex-animated or water shape whose first float is not 3.0 ends the whole pass, flags and clearing pass skipped). `TSOPlaySfxBoned`/`Vert` call `TSOCallBack` (RevSfxTSO). GFX_P2: `GfxP2_Init` (device resets, `sceGsResetGraph` mode 2, Europe 3 (PAL), double buffer with two clears whose last three arguments go on the stack, the two 0x50000 packets and the texture buffer from `MemBlockAllocLo`), `GfxP2_Term` (they go back with `free`, a game bug kept; the last is a tail jump), `GfxP2_LoadTex`/`LoadTexMip` (one `sceGsSetDefLoadImage`/`ExecLoadImage`/`SyncPath` upload; the mip's bitmap is entry frame*7+level of the list at +0x48), `GfxP2_RenderDmaSendActual` (EOP on the last GIF tag, buffers swapped, `sceDmaSendN` of the full one when it holds 6 or more quadwords; Europe clears `gLastTex` after the swap instead of before the tag: same behaviour, shared body). `BBLoad`: `\BB\<n/10>\<n%10>.BBK`, the 0x14ec-byte header reread until whole (CRC'd, result unused; after six short reads the load error function is called with `$a0` = the file, `$a1` = 0), then the sections in file order: sound (raw without 0x30; all of it with 0x10; with 0x20 the generic effects once, then only the ambient ones: 140 or first..last effects copied into `sfxVarG`, sent with `BBTransferSRAM`), the GS image inflated to the resource area's top and uploaded as 64x64 32-bit tiles from 0x1e0000 (an odd count of 0x4000-byte tiles starts with one alone; tiles past 0x3fffff skipped; `nextTexAddr` after), the game data at its own absolute address (`resVarG.pCurr` set before the inflate; the animated textures' count and 0x100-byte list from its start), the handles (not with 8); Europe differs only in register use (shared body). `BBTransferSRAM` sends a bank through an IOP buffer with `sceSdTransToIOP` and `sceSdRemote` 0x80d0/0x80f0 (the second call's `$t0-$t2` are what the first left, the same in both); with flags set, the bank is split around the generic area's first 0x19000 bytes. `Vfx2PodiumInitialise`: one car per place (players and computer cars, at most three, plus each player placed fourth or lower), each from the front end's definition of its model (car numbers 1-19, bonus cars from 0x14), at the level's start positions or a row of its own; when a fourth or fifth car has no player the previous car's model is used again (the register still holds it; the counts as the game sets them never ask for it, the native keeps the value and starts from the caller's `$s1`).
- Registration. Live-compared (`RC_DECOMP_FN_SETUP(_HEAP)`): `printf`, `AnimUpdateAnims`, `TSORender`, `TSOPlaySfxBoned`, `TSOPlaySfxVert`, `Vfx2PodiumInitialise`, `Vfx2CloudCarouselCar` (as `GameTaskProcess` and `ObjectSfxDoAll` are, although the sound callbacks reach the IOP: a comparison sends a sound command twice, the known `sbuff` artefact). Offline only (`RC_DECOMP_FN_BLOCKING_SETUP(_HEAP)`): `ps2_main`, `MainLoop`, `MainTrackEdInit/Process/Term`, `MainTerm` (frame loops and mode changes), the five GFX_P2 functions (GS and DMA hardware), `BBLoad`, `BBTransferSRAM` (disc and IOP).
- Natives call natives directly (`TSORender` the two sound helpers, `IsInViewCone`, `AngleAxisToMatrix`; `AnimUpdateAnims` `RevSfxAnim`, `TSO_UpdateMatrix`, `returnPoint`, the collision helpers; `BBLoad` `BBTransferSRAM`, `MemBlockAllocLo/Free`; `Vfx2PodiumInitialise` `ObjectCreate`). `AnimSetOcolPosition` uses its caller's `$s1` for an unknown bone tag: in `AnimUpdateAnims` that is the entry's flags (as loaded with `lh`, then masked), so the collision calls are made under `HeldS1(flags)`. Tail jumps kept as calls after the frame is gone: `MainTrackEdInit` (`RdrAlphaInit`), `MainTrackEdTerm` (`MemBlockFree`), `MainTerm` (`printf`), `GfxP2_Term` (`free`), `BBTransferSRAM` (`sceSifFreeIopHeap`), `Vfx2CloudCarouselCar` (its second `VfxPS2SpriteRotated3D`, now outside the 0x40 frame; the draft called it inside).
- `Vfx2CloudCarouselCar` (the draft from the VISFX batch) is registered with a setup that keeps the sprite record and quad in the scratchpad (0x70000000/0x70000030) as the game does, where the quad's w lanes, filled from a stale stack word by the second sprite, are not compared (the VISFX write-up's suggestion). It passes. No code in the executable calls it (no `jal`, no address built or stored): it is dead, so it has no live check. `Vfx2PodiumInitialise` runs only when the front end starts back from a cup race (status 0x40): no script reached it; oracle only.
- Setups. MAIN (`main_fuzz.cpp`): scripted fakes for every callee a function reaches with `jal` (logging the argument registers each reads, with a running hash), whose answers and effects come from a script in scratch: `status`/`toDo` changes after each call (modes 1-4 only: an invalid mode with no quit spins with no call), polled answers (`sceSifRebootIop`, `sceSifSyncIop`, `Init3dFrame`) from a mask, `TimerGet` counting, `RCMusicFadeControl` ending the fade; after a chosen number of calls everything ends (status 8). A callee reached by a tail jump is not replaced, as recompiled code calls a tail jump's target directly, past any replacement (the whole-RAM forms for the two that free or initialise heap). `printf`: random 64-bit `$a1-$t3` and `$f12-$f19`, `$sp` moved into scratch so the stores are compared. ANIM/TSO (`anim_fuzz.cpp`, sound from a new `soundScripted` in `sfx_fuzz.cpp`: the IOP scripted as for REVSFX, the ambient list varied; `TSOCallBack` = `RevSfxTSO`, the game's): the level's entries and objects varied within what the game produces. Traps found: an object's word at +0x20 holds its animation kind (flags 0x40/0x80 of the halfword at +0x22) in bits 0xc00000, so toggling it (meant as "hidden") made plain objects vertex-animated and sent the native through wild pointers; a vertex animation's frame must stay below its key count (past it the blend reads a key list entry beyond the list, an address beyond RAM, which recompiled code reads as 0 and native code wraps); a path's counter must stay below its frame count and the count above 0 (backwards past the start the spline is read from before its start); in the Track Editor dump the scenery and animation pointers are a freed level's (`inTrackEditor`: none). GFX_P2 (`display_fuzz.cpp`, `quietHardware`): screen sizes, the two packets in scratch, textures with bitmap lists (a mip level below 32: the shifts use five bits, a larger one indexes past RAM). BB (`res_fuzz.cpp`, the disc fakes without `sceSifFreeIopHeap`, which `BBTransferSRAM` reaches by a tail jump): `BBLoad` takes only (file, flags) pairs the game could load: the four-section files (levels 1-48, 98, 99) with the sound kinds 0, 0x10, 0x20, 0x30 with or without 8, the three-section editor files (97, 100, 101) with 1 or 9 (flag 2 is used by no file: with any file it would read the next section's size as the GS image's), and only files whose loads fit the dump's heap (`bbFits`: each section's buffer in the first free block it fits, clear of the game data's place; the resource area's top and the handles moved into a used block's interior: in a running level's dump the real top (0xe5c000) lies over live block headers, which the GS image overwrote, after which allocations failed and 1.5 MB went to address 0); every other input the small editor file 101, so 20 inputs stay inside the oracle's 20 s per function and dump. `tools/oracle.sh` now exports `RC_ISO`, so the Europe oracle's loader setups read the Europe disc (they read the USA image before).
- Fixes after the first test. Code: one, a constant misread (`Vfx2PodiumInitialise`'s second row offset is 0xffe8f330, `lui 0xffe8`, written 0xffe7f330); plus defensive changes found while checking (32-bit unsigned arithmetic where the original's wraps: the mip index, `AnimUpdateAnims`' position and path index sums, `Vfx2CloudCarouselCar`'s product). All other differences were setups (the traps above) and the first `BBLoad` setup's heap.
- Oracle (final code): batch on seeds 0-2, 300 inputs (40 whole-RAM), the four level dumps, the menu dump and the Track Editor dump (USA), seeds 0-1 on the level and menu dumps (Europe): 0 differences. `--all`: USA 1629 ok, 0 FAIL, 2 known, 1 skipped, 98 without a setup (before: 1609 ok); Europe 1560 ok, 0 FAIL, 2 known, 1 skipped, 90 without a setup (before: 1540 ok).
- Mutation round: 38 planted errors over all 20 functions (six in Europe code run on the Europe oracle: `printf`'s float stores and `GfxP2_Init`'s PAL mode, both Europe-only, and four in shared code), each rebuilt and run alone with `--cases 300` on seeds 0-2 over the four level dumps (`tools/oracle.sh --only`): all 38 failed on seed 0. They covered constants, store offsets and orders, call order and arguments, masks, comparisons, shifts, the `$s1` the collision calls see (`HeldS1` left out), a missing call and a call order (`MainTrackEdTerm`). Two further patterns did not apply as written and were replaced. None passed; no setup needed widening for them (the setups had been widened before, by the first-test failures above).
- Live (RTX 2060, 115 s each, `RC_SHADOW_LIVE_ONLY` = the batch, `RC_SHADOW_RATE=20 RC_SHADOW_FIRST=1`): USA level 17 `AnimUpdateAnims` 1,473 compares, `TSORender` 742, `printf` 48; level 5 1,401 / 792 / 77; level 20 1,517 / 663 / 83; levels 18 and 20 with `TSORender` skipped (so its recompiled original reaches the helpers): `TSOPlaySfxBoned` 1,997 and 107, `TSOPlaySfxVert` 2,002 (level 20): 0 mismatches. Europe level 17 1,516 / 683 / 64, 2 mismatches, both the known `sbuff` byte (USA 0x4c2a50 + 0x280) reached through `RevSfxAnim`; level 20 1,563 / 647 / 53, 0. Every run also ran `main`, `MainLoop`, `GfxP2_Init` (once), `GfxP2_RenderDmaSendActual` (4,000-5,500 calls), `GfxP2_LoadTexMip` (78,000-98,000) and `BBLoad` (6-8 level sections) natively. Front end (`front_live.sh` seed 3): `AnimUpdateAnims` 1,172, `TSORender` 546, 0. Normal boots (intro, front end, attract demo: `MainLoop`'s mode 4), 110 s, both versions: 0 mismatches (USA 1,684 compares, Europe 1,584), screenshots native against the batch skipped show the same screens (the demo level is chosen at random). Track Editor (`tedit_live.sh`): USA and Europe into the editor (`MainTrackEdInit`, `MainTrackEdProcess` native), screenshots the same as with the batch skipped; and out again (`TEDIT_SCRIPT="w60,st:60,d*6:30,x:150,w300,d:90,x:200,w200,d:90,x:200,x:300,w600"`: Track Menu, Quit, "Unsaved track exists. Save?" No): `MainTrackEdTerm` native, back to the front end's menus. Not reached live: `Vfx2CloudCarouselCar` (dead code), `Vfx2PodiumInitialise` (a podium after a cup), `MainTerm` (no menu quits), `GfxP2_Term` (shut-down), `GfxP2_LoadTex` (no call in any run), `BBTransferSRAM`'s split form is reached only by the front end's first load (native in every boot above, called directly by `BBLoad`, so not counted).
- Open: `GfxP2_Term`'s oracle sees no memory change (its three `free`s act on the runtime's host-side heap; the third is a tail jump, which a fake could not replace); its arguments were checked by reading only. The speedometer flash (`GfxP2_RenderDmaSendActual` is now native) was not seen in these runs, which were demo and scripted races with little firing. (The flash was fixed on 2026-12-06: see "Speedometer bar flashed to full".)

## v0.4.0 published (2026-12-11)

Released from branch `release-0.4`: 139e8fe (I2, the last commit before pacing B0b, which is 0.5 work) plus 91e7ff8
(the cup-end fix, the release notes, the bundled readme naming Vulkan 1.1). Tag `v0.4.0` on 91e7ff8; release page
https://github.com/BTTFForever/rc-revenge-pro-re-amped/releases/tag/v0.4.0 with
`RC_Revenge_Pro_Re-Amped-v0.4.0-windows-x86_64.zip` (28,724,462 bytes, sha256 2a68e860...91fc4) and its `.sha256`.
Built with `tools\release\build.ps1 -Jobs 6` in a second checkout (`..\fork-rel04`, a git worktree with the ignored
setup files copied in and `game` linked). Smoke test of the zip as published (scratchpad `rel04smoke`): the packaged
USA and Europe exes with no settings.ini booted Vulkan, native sound and the host IOP, played into the Bronze Cup's
first race and quit cleanly, 0 validation errors. The cup fix is on main as 161ea62.

## GitHub issue 1: display sleep and adaptive triggers (2026-12-11)

Reported by a player (probably on 0.3.0): the monitor went to its screensaver / sleep in fullscreen, and the adaptive
triggers stayed stiff and buzzing while driving only with Cross / Square.

**Display sleep.** Gamepad input does not reset Windows' idle timer and nothing kept the display awake (0.3: raylib /
GLFW window, SDL only for the pads). Fix in the shared runtime (`ps2_runtime.cpp`, `keepDisplayAwake()`, "RC (GitHub
issue 1)", game-neutral): `SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED)` from
run()'s thread (both host loops, Vulkan's and raylib's, run on it and it outlives the game thread), checked once per
loop pass and changed only on a change; `ES_CONTINUOUS` alone (released) while the window is minimised and at the
loop's exit; never in a headless run. Logged as `[power] display and system kept awake / released`. Choice: released
while minimised, since nobody watches a minimised game and the user's own power settings should apply then.

**Triggers.** `rc_padfx.cpp` `triggersInUse()`: the analog throttle's triggers (Accelerate (analog) / Brake (analog),
RT / LT by default) get the effects only while the player drives with them. Pull past 0.10 (of the throttle after its
dead zone) = in use at once; 3 s in all (180 ticks of 59.94 Hz game time) of Accelerate / Reverse held (or the right
stick past 0x28 in layouts 1 and 3) with both triggers at rest = free; any pull restarts the count. In use at first
(session), so trigger players feel the first pull exactly as before. Free = no resistance, no knock on those triggers;
a button bound to a trigger keeps its effects; body rumble unchanged. The computer's driving (RC_TEST_AUTOPILOT) never
frees them (only the player's input counts). Logged with RC_PADFX_LOG as `[padfx] port N analog triggers ...`.

*Checks.* The system-wide state (CallNtPowerInformation SystemExecutionState, scratchpad gi1/es.ps1,
once a second) is noisy on this machine: another process holds display-required at times with no game running, so
the game's own `[power]` lines (SetThreadExecutionState's return: the thread's previous state) are the main evidence.
Test runs use EU (build-eu/play), since the other agent's USA games share build-decomp/play/session.log; with the
launchers' PS2X_PAD1_DEVICE=pad2, player 1 is virtual pad 2 (plans use `pad2 ...`).

Results (EU build, Vulkan default unless said; run folders scratchpad b8/gi1-*, all with valid `[settings]` lines;
PS2X_VRR=0, PS2X_VSYNC=off, PS2X_AUDIO_MUTE=1 from gi1-eu-cross on):
- Display, Vulkan (gi1-eu-switch3): `[power] kept awake (previous state 0x80000002)`, `released (previous
  0x80000000)`; system-wide state 4 s display-required off before, 123 s on with the game, 8 s off after. SDL3 had
  already set ES_CONTINUOUS | ES_DISPLAY_REQUIRED on that thread (0x80000002): 0.4's Vulkan path was likely awake.
- Display, OpenGL (gi1-eu-gl, renderer=opengl): previous state 0x80000000 at start (nothing kept the display awake:
  the 0.3 bug), 0x80000003 at release; system-wide 2 s off before, 142 s on, 17 s off after.
- Minimised: not tested (no focus or window changes allowed in tests).
- Cross only (gi1-eu-cross): 49 resistance reports while X held at the start (the triggers start in use), then
  `free (driven by other controls for 3 s)`, one off report, then none for the rest of the race (air, road, a crash
  kick all logged on "no trigger").
- Triggers only (gi1-eu-trig): never freed; 245 resistance reports (04..28 with speed), Accelerate right, Brake left.
- Switching (gi1-eu-switch3, 5 s trigger / 4.5 s X, twice): free -> 1 off report; pulled -> 57 resistance reports;
  free again -> 1 off; pulled again -> logged in use (car airborne, so off by the surface rule). The effect goes out in
  the same padfx frame as the pull that crosses 0.10 (gi1-eu-switch2: the knock report right after "in use").
- Autopilot regression (gi1-eu-auto, RC_TEST_AUTOPILOT=1): never freed; 859 effect reports, 3 crash kicks, surface
  changes, 1195 virtual rumble values (rumble code untouched).

## Vulkan validation on Windows (2026-12-11)

**Correction.** Until 2026-12-11 the Khronos validation layer was not installed on the Windows PC, so every
Windows `[vk-host] closed: ... 0 validation error(s)` in these notes (and in the scratchpad logs) checked nothing:
rhi_vk wrote `VK_LAYER_KHRONOS_validation not installed; continuing without`. The Linux-era counts (the
`vulkan-validation-layers` package, from 2026-11-19) were real. The layer is now in MSYS2
(`C:\msys64\mingw64\bin\VkLayer_khronos_validation.dll`/`.json`, 1.4.363, not registered with Windows); a run
turns it on with `ICO_VK_VALIDATION=1;VK_ADD_LAYER_PATH=C:\msys64\mingw64\bin` (docs/TESTING.md).

**The counter** (third_party/ico_rhi/vk/vk_device.c `vkr_debug_callback`). Before: errors counted and each written
in full to stderr on every repeat; warnings written but never counted; nothing from vkCreateInstance /
vkDestroyInstance. Now: errors and warnings counted apart (`rhi_vk_validation_warning_count`); each message ID
written once with its text (`rhi_vk validation error [VUID-... 0x...]: text`) for the first 20 distinct IDs, then
counted only; at shutdown `rhi_vk validation: N error(s), M warning(s), K message ID(s)` and one count line per ID;
the messenger is also chained to the instance create info. vk-host's last line now reads
`N validation error(s), M warning(s)` and adds ` (no validation layer)` when the layer was not loaded, so a
layer-less zero can no longer pass for a clean run. A spin lock guards the ID table (the layer calls from the
pipeline compile threads too).

The counter change shipped in v0.4.1 (327c263).

**v0.4.1 package smoke test (2026-12-13, scratchpad `rel04smoke`).** (1) The packaged exe said `(no validation
layer)`: the smoke script's variable had lost its backslashes (`VK_ADD_LAYER_PATH=C:msys64mingw64bin`), so the loader
never looked in that folder. The layer DLL itself needs libstdc++, libgcc_s and SPIRV-Tools from mingw64\bin, but the
loader finds them next to the DLL: `b8/vl-bp` loaded the layer from a shell without mingw64 on PATH. (2) The loader's
own messages (a broken Rockstar Social Club layer registration, `loader_get_json: Failed to open JSON file
...SocialClubVulkanLayer.json`; GOG Galaxy's layer names off the naming policy) were counted as validation errors and
warnings. Now any message named `Loader Message`, with no ID name, or arriving while the layer is not loaded is written
as `rhi_vk loader message, not validation (...)` (first 8) and counted apart (`rhi_vk: N loader message(s) ...`).

**Best practices** (`b8/vl-bp`, boot to the main menu): 0 errors, 23 warnings, 3 IDs besides the settings notice:
`BestPractices-vkBindBufferMemory-small-dedicated-allocation` x10 and `...vkBindImageMemory-small-dedicated-allocation`
x10 (advice: sub-allocate small buffers and images; 20 objects at start-up, not acted on);
`BestPractices-vkCreateSwapchainKHR-present-mode-no-surface` x2 (false positive: vk_swapchain.c queries the present
modes through vkGetPhysicalDeviceSurfacePresentModes2EXT when it is there, which best practices does not track).

**Sweep with the layer on** (2026-12-13, scratchpad `b8/vl-*`, `b8/vl-run.sh`: run.sh with
`PS2X_VRR=0;PS2X_VSYNC=off;PS2X_AUDIO_MUTE=1;ICO_VK_VALIDATION=1;VK_ADD_LAYER_PATH=...`; every run's `[settings]` line
names its folder; races `RC_BOOT_RACE=1 RC_TEST_AUTOPILOT=1`). Errors / warnings from the layer:

| Scene | USA | Europe |
|---|---|---|
| intro movies, title | 0 / 0 `vl-u-front` | 0 / 0 `vl-e-intro` |
| front end, Options, Display (aspect changed and back), Quit Game > Yes | 0 / 0 `vl-u-front` | 0 / 0 `vl-e-front` |
| Track Editor (entry prompt, editor), Quit Game page | 0 / 0 `vl-u-tedit` | 0 / 0 `vl-e-tedit` |
| level 18 race; pause; Display aspect changed while running; Graphics: AA Off > FXAA > 2x > 4x, HUD Sharp, texture filter to Aniso 16x and back; resume | 0 / 0 `vl-u-race18` (see the crash below), `vl-u-race18b` (race only) | 0 / 0 `vl-e-race18` |
| water level 5 race, `antialias=4x texture_filter=aniso16 hud_filter=sharp` from the start | 0 / 0 `vl-u-water5` | 0 / 0 `vl-e-water5` |
| 2-player split screen, level 18, 4 cars, FXAA | 0 / 0 `vl-u-split` | 0 / 0 `vl-e-split` |
| exact picture `RC_VK_RESOLUTION=native`, `PS2X_WINDOW_SIZE=1000x562`, 2x | 0 / 0 `vl-u-native` | 0 / 0 `vl-e-native` |
| front end Options > Display > Graphics... walk (AA to 4x, HUD Sharp, Aniso 16x and back), Quit Game | 0 / 0 `vl-u-front2` | (in-race walk only) |
| Single Race from the menus, Horror World track 2, Reverse Mode On (cheats on in settings.ini) | 0 / 0 `vl-u-reverse` | |
| the same with Mirror Mode On | 0 / 0 until the layer hung, `vl-u-mirror`, `vl-u-mirror2` | |
| synchronisation validation: level 18 pause/Graphics walk; split screen FXAA | 0 / 0 `vl-u-sync-race18`, `vl-u-sync-split` (1 warning: the layer's own settings notice) | |

With the layer on the game runs at about 40 fps (`vl-u-race18b`: 5537 presents in ~140 s), so a race takes ~3x as long.
The synchronisation result is with the extra by-region barriers the renderer adds only under the layer
(vk_device.c `storageBarriers`, vk_cmd.c `vkr_dst_order`): the layer does not model fragment shader interlock or
rasterization-order attachment access, so a release run's draws ordered by those are not checked by it (a known
limit of the layer, written there before).

**Crashes in long runs with the layer: the layer's, not ours.** Two runs of several minutes ended in a Windows error
box: `vl-u-mirror` (access violation, "referenced memory at 0xFFFFFFFFFFFFFFFF") and `vl-u-race18` (`[terminate]
unhandled exception`, no exception object: one unwound through PS2Runtime::run). Neither used synchronisation
validation; the 3-minute runs, sync ones included, all closed cleanly, and so does every run without the layer.
gdb on `vl-u-mirror`: the window thread in `rhi_vk_submit` -> VkLayer_khronos_validation.dll (3 frames) ->
libwinpthread-1.dll (a lock on a bad handle); the only other thread inside the layer is the layer's own worker,
waiting; the reader, plan, VIF and game threads were in our CPU code, the pipeline compile threads idle. Just before,
the layer wrote `INTERNAL-ERROR-VkSemaphore-state-timeout` ("The Validation Layers hit a timeout waiting for timeline
semaphore state to update. completed_.payload=27777 wait_payload=27778") from vkGetSemaphoreCounterValue: the layer's
own tracking of the timeline semaphore fell behind the driver. Our queue rules hold: in this game every queue call
(vkQueueSubmit vk_sync.c, vkQueuePresentKHR vk_swapchain.c, vkDeviceWaitIdle, and the timeline reads and waits
vk_sync.c `vkr_sync_reached` / `vkr_sync_wait`) runs on the window thread: no call guard or slot guard is installed
(`rhi_set_call_guard` / `rhi_set_slot_guard` have no caller), so rhi_backend.c never lets a second thread submit; the
frame reader threads hand finished lists to the window thread through a mailbox and make no Vulkan calls; the
pipeline compile threads only create pipelines (VkPipelineCache internally synchronised); present wait is off. So:
a bug of this layer build (MSYS2 1.4.363, MinGW), not a queue used from two threads; a later layer (the LunarG SDK's
MSVC build) would tell. For the tests, `ICO_VK_VALIDATION=1` now also sets SEM_NOGPFAULTERRORBOX and an unhandled
exception filter that writes `rhi_vk: crash under the validation test run: exception 0x... at ...` and ends the
process (vk_device.c `vkr_test_no_crash_box`), so a crash leaves no box waiting; without that variable nothing changes.
Checked with a temporary null write behind a test variable (`vl-crashtest`: the line, exit, no box; the write is
removed). The repeat `vl-u-mirror2` did not crash but froze the same way: the layer wrote
`INTERNAL-ERROR-VkQueue-state-timeout` from vkGetFenceStatus, then the window thread sat in the layer's timeline
read (vkr_sync_reached -> layer) while the layer's worker thread waited in libwinpthread at the same function the
first crash faulted in (libwinpthread-1.dll+0x4478); stopped by hand. Not covered because of it: the end of a race
and the results screen with the layer on (a race takes ~3x as long under the layer, past the point where it fails).

## GitHub issue 2: scenery turning on the wrong axis (2026-12-13)

Reported on v0.4.1: "Some of the trackside animations are running on the wrong axis" (the tornado). Cause: Pacing B3's
scenery blend (gametask.cpp `sceneryBlend`) rebuilt the matrix from the blended angle for every angle-axis (flag 4)
or Euler (flag 8) object, but TSORender only rebuilds objects with flag 2 set and the 0xc00000 test clear; the rest set
their matrix another way, and the axis rebuild turned them (the tornado sideways). Fix: rebuild from the angles only
where TSORender would, else blend the game's own matrix. `RC_VFX_TRACE=scenery` logs each object that keeps the game's
matrix. Sweep (USA, levels 1-24, `scratchpad b8/gh2-l*`): 1 to 26 such objects on every level (flags 0004, 0014,
0015, 0114, 0115, 0186, 0196), so more than the tornado was affected. The user watched the tornado in a test run:
correct.

## Track Editor: saving a full-size track (2026-12-13)

The report (0.4.x, the player's Europe copy, maybe either version): a track that "used up the entire allowed size just
as I finished" crashed the game at the save ("I went to hit OK and it crashed"); the track had special pieces. No log
survives (the game has no crash handler: a crash leaves nothing in session.log).

**Not reproduced.** The save path read end to end, and driven to the end in tests with the virtual pad, in both
versions, never crashed.

The limit is the resource meter, not a piece count: every track unit placed costs `TileGetSize` = 1000 (a constant in
the original, `TileGetSize_0x184a88`), and a cursor piece that would take `resourceErrorCheckMemoryUsed` past 0x19000
is refused (`TEditPlaceModule`, error 4). So a track holds at most 102 units (102,000 <= 102,400), and since every
module places at least one unit, at most 102 modules (start grid included). Complete Track checks the same meter before
each piece (`tryPieces`), so it cannot pass it either.

The save data: `writeTrackDesc` writes 0x18 bytes of description, 4 bytes a module and the -1 end mark, into the
0x200-byte permanent buffer (`TEditAllocPermTrackStructures`) and from 0x204 of the 0x2000-byte card buffer, whose
first 0x200 bytes are checksummed (`TEditInsertTrackDescToSaveBuffer`). 0x200 bytes hold 121 modules; a full track
uses 0x18 + 4 x 103 = 432 bytes. The card file is always 0x2000 bytes (`STATE_DO_TRACK_SAVING_FINAL`), icon.sys and the
icon fixed sizes: nothing in the save grows with the track. Special pieces (edit module ids 0x24-0x31) are module ids
like any other in the save; `TEditGetTileSprPtr`'s 42-entry table covers every module the 50 edit modules name
(checked in both ELFs), so the 2D map does not read past it. The decompiled `TEditSaveTrackDescToPermSaveBuffer`,
`TEditInsertTrackDescToSaveBuffer` and `TEditGetTileSprPtr` match the recompiled reference (an unbounded list walk,
the same 0x200 checksum, the same 42-entry search).

Runs (scratchpad `b8\`, all VALID, PS2X_VRR=0, PS2X_VSYNC=off, PS2X_AUDIO_MUTE=1, a fresh card unless named):
| run | track | card path | result |
|---|---|---|---|
| `te-u-full102b` | USA, 102 units, plain (the meter full) | new card, name AA | "Save successful", OK, no crash |
| `te-e-full102` | Europe, the same | new card | "Save successful", OK, no crash |
| `te-u-sp102` | USA, 102 units with 12 special pieces (ids 0x27, 0x2e) | new card | saved, no crash; the file: 102 modules, end mark at byte 432 |
| `te-u-ow102` | USA, 102 plain | a card holding the full specials track: a second, new save beside it | saved, no crash |
| `te-e-ow-sp102` | Europe, 102 with specials | overwriting the card's full track (Yes), new name | saved, no crash |
| `te-u-loadrace2` | USA: the full specials track saved by `te-u-sp102` | Load Track from that card | "Load successful", the whole track rebuilt; the test race not reached (the plan left the far view on) |

The plans build a 102-unit serpentine of 1 x 1 pieces from the start grid at (7, 7) (scratchpad `te\gen.py`,
`te\mkplan.py`, `te\mkplan2.py`; the start grid takes two Crosses: place, then accept its direction), then Start, Save
Track, the card, the name page (four Downs from A reach OK) and OK.

**Found on the way (host card, not the crash):** overwriting a track save under a new name (the game deletes the old
track file, renames the directory, writes the new file) leaves the deleted file's backup `.<old name>.rcbak` in the
renamed directory (`te-e-ow-sp102`: `BESLES-50077TA\.BESLES-50077TAA.rcbak`). Hidden from the game, but at the next
start `sceMcInit` takes it for an unfinished save and restores the old file inside the new directory: one stray file
per such overwrite. Harmless to the game (it opens its files by name); against PADS_CARD_DESIGN 3.2's "nothing else in
the card folders". (Fixed 2026-12-16: "Track overwritten under a new name: no stray backup".)

**Open:** the player's exact steps (which special pieces, card state, which OK) or a crash caught with gdb on their
own run of the test build.

## Track Editor: whole-track view (2026-12-13)

The user's request: no limit on how far the editor draws round the cursor (about 7 units), to see the whole track
while building, as a Track Editor menu option.

**The limit** is one function, `window()` in `decomp/src/tedit_draw.cpp` (TEDIT.c): the cursor's x and y +-3, clamped
to the grid, a 7 x 7 window, used by `TEditRenderTrack` (the track's tiles, all three layers) and
`TEditDisplay3DGridLines` (the grid lines) only. The editor's far view (R1, `trackState.currentMode == 3`) already
widens it to the whole 16 x 16 grid. Nothing else limits it: no fog or far plane cut the near camera's view of a
16-unit grid (checked in the pictures), and no other function uses the window.

**The change:** `window()` also returns the whole grid when `tedit::wholeView` (tedit.h) is set: the far view's
own window in every view. The flag is set each editor pass by the host (`enhance::editorPass`, called in main.cpp's
editor loop before `TEditDisplay`) from settings.ini's `tedit_view=whole|original` (default whole; `RC_TEDIT_VIEW`
overrides for a run). It is never set by the game's own code, so where the host does not run (the oracle) and with
`original` the editor is exactly the game's. The camera, the cursor, the building controls and the far view are
unchanged; only what is drawn in the near views.

**The menu:** Track Editor > (Start) Options gets a last item, "View range: Original / Whole track", made by
`rc_enhance_menu.cpp` (`editorPass`) the way the front end's pages are: a copy of the page's own first choice item
(Track Theme) in guest memory, its own text and a two-value list, appended to the page whenever the page's item list
does not hold it (the page comes from the editor's level file, reloaded at each visit). A change is saved to
settings.ini at once (`[enhance] Track Editor view distance: ...` in the session log). The label is "View range", not
"View distance": the game's `AmenuRemovePercentS` (the label of a two-line choice without its %s) drops every letter
followed by a small s, and that s, so "View distance:" showed as "View dtance:". English only, like the port's other
settings.

**Buffers:** none enlarged. The whole grid is what the far view has always drawn (102 units at most, 17 x 16 x 2 grid
lines), so the game's buffers already hold it; the runs show no failed list and no picture fault.

Runs (scratchpad `b8\`, all VALID; each builds the full 102-unit track with 12 special pieces, then 25 s in the near
view, the far view, then Options > View range changed):
| run | renderer | view | failed lists | reader, median ms a cycle (95th) | GPU ms a frame |
|---|---|---|---|---|---|
| `te-vt-u-whole` | Vulkan, USA | whole (default) | 0 of 17,239 | 1.2-1.5 (1.4-1.8) | 0.6-0.8 |
| `te-vt-u-orig` | Vulkan, USA | original (`RC_TEDIT_VIEW`) | 0 of 17,248 | 0.5-0.6 (0.7-0.8) | 1.3-1.4 |
| `te-vt-e-whole` | Vulkan, Europe | whole | 0 of 18,356 | 1.0-1.5 (1.2-1.8) | 1.3-1.4 |
| `te-vt-e-orig` | Vulkan, Europe | original | 0 of 18,387 | 0.4-0.6 (0.5-0.8) | 1.3-1.4 |
| `te-vt-u-gl` | OpenGL, USA | whole, then original from the menu | (no lists) 0 errors | - | - |

The whole view costs the Vulkan reader about 0.8 ms more a cycle (more tiles and lines to read), far inside a frame;
the GPU time follows the window's size more than the view (the runs' windows differ). The pictures: every piece of
the 102-unit track drawn to the grid's far edge, the same in Vulkan and OpenGL; Original is the game's 7 x 7 window, as
before. The menu: "View range:" with "Whole track" / "Original" under it, changed both ways, saved
(`tedit_view=original` in the run's settings.ini). Europe on OpenGL not checked: two runs (`te-vt-e-gl`,
`te-vt-e-gl2`) lost the plan at the language screen (OpenGL starts slower; the presses chose Spanish and a race) and
never reached the editor; the editor's drawing is the same code in both versions.

Not run: the offline oracle (no `build-oracle` here); `tedit::wholeView` is false there, so `TEditRenderTrack` and
`TEditDisplay3DGridLines` compare as before. The exact-picture (frame record) checks were not rerun; with the view
Whole the Track Editor's pictures differ from earlier dumps by design, so a Track Editor frame-record check should set
`RC_TEDIT_VIEW=original` or take new references.

## 0.5 stage 1, item 1: the user's three pacing decisions (2026-12-15)

The open decisions from the pacing batches, as the user settled them ("use the defaults", 2026-12-15).
REALTIME_PACING_DESIGN.md section 10 lists them too.

- **(a) The menus' k1 replay stays** (`RC_REALTIME` / `frontinterp::k1`, B4's "Not done, for the user"). Menus keep
  stepping and drawing in one call on the logic tick, and the front end's extra pictures replay that tick's 2D. The page
  scroll, banner and smooth scroll are already at the original's pace (B4); a draw/logic split would only make them
  smoother above 60 fps. No code change.
- **(b) The camera below ~30 fps keeps in step with the slowed race.** B1's feel point (2): the race cameras ran for
  the frame's real time (`frametime::dt()`), but below ~30 fps game time slows (the emulated vblank's catch-up limit,
  below), so the camera caught up about three times faster than the car moved. Now `RcCameraFrame` (gametask.cpp) runs
  the cameras for `frametime::dt() x presenttime::gameRate()`. `gameRate()` (rc_frame_tick.h/.cpp) is the game clock's
  rate against the frame clock over the last ~0.3 s, clamped to 0..1, measured whenever `RC_REALTIME` is on (with or
  without Smooth motion). Above ~30 fps it is 1, so nothing changes there.
- **(c) Split-screen effects at single player's pace.** B2 kept two items stepping per view, as the original did, so
  in split screen they ran twice as fast: the rain drops' fall (`Vfx3Rain`, visfx12.cpp) and the glints' ageing
  (`Vfx3Glint`, visfx7.cpp). Both arrays are shared by the two views. Now the fall and the ageing step on one
  `vfxpace` clock per frame (slots 3 and 0x40). The second view draws them where the first left them, part of the way
  to the next step, with the same `between()`. Each view still starts and drops its own drops and glints ahead of its
  own camera, on its own clock. Every other B2 renderer was already once a frame in split screen, and both views draw
  at the same handler phase (`vfx::phase()`, `tsfxPhase()`, `vfx::ahead*`): the effects' draw-time positions were
  already the same as single player's. `RC_REALTIME=0`: every view's call steps on a logic pass, as before.
  `RC_TICK_LOG=1`'s `[vfx-pace]` now counts `rain-steps` on the fall clock and has a new `glint-clock` (the ageing
  clock's ticks a second).
- **Not changed:** B3's per-view items (the tint steps, the brake-light blips, the pickup and fake-pickup flicker) still
  step once per view's draw, as the original did; they are not B2's effects. Ask the user whether they should follow (c).

**Checks** (scratchpad `b8/s1-*`, `s1-set1.sh`; autopilot boot races, windowed, `PS2X_VRR=0 PS2X_VSYNC=off
PS2X_AUDIO_MUTE=1`, every `[settings]` line names its own folder; `b1tools/kick2.py`):
- **Camera kicks** (`RC_CAM_KICK=1`, level 5; kicked height offset 150 -> 40 units, game ms, median): ~6.5 fps
  (`RC_TEST_PASS_SLEEP_MS=150`) **266** (`s1-klow150`; before: 35, `b1-klow150`); Europe ~6.5 fps 268
  (`s1-eklow150`); ~30 fps 260 (`s1-k30`, n 17); 60 234 (n 20); 240 244 (n 18); B1's 60 Hz reference 233-251. At 6.5
  fps a game ms is about 4.8 ms of wall-clock time (game time 0.21 of real time there; next point), so the 266 ms is
  about 1.3 s on the wall clock (before: 35 ms, about 0.17 s), the same share of the slowed race as at 60. The low-rate runs saw one qualifying
  kick each (the race moves 33 ms a frame).
- **Game time below ~30 fps** (from the `[cam]` trace): 6.5 fps 0.21 of real time (about 33 ms of game time a 154 ms
  frame), ~30 fps 0.98, 60 0.999, 240 0.994. The cause is the runtime's emulated vblank catch-up limit
  (`kMaxVBlankCatchUpFields = 2`, EeScheduler.cpp): after a slow pass the emulated clock catches up at most two vblank
  periods. **The user chose to keep it** (2026-12-15: players can lower the settings), so the game still slows below
  ~30 fps and the camera now follows that.
- **Rain and glints** (`[vfx-pace]` medians a second, level 3 rain; glints on level 5): single player 240 rain steps
  59.8 (`s1-rain240`); split screen 240 59.8 (`s1-rsplit240`), 60 60.0 (`s1-rsplit60`), Europe 240 59.8
  (`s1-esplit240`); `RC_REALTIME=0` split 240 119.6 (`s1-rsplit240-rt0`: the original's twice per tick, what B2 kept).
  Glint ageing clock in split screen 59.7 (`s1-gsplit240`). Drops started: 109-112 a second in both single and split
  screen (each view starts its own).
- **Looks right:** shots every 5 s (`s1-rain240`, `s1-rsplit240`, `s1-esplit240`): rain streaks and splashes in both
  views as in single player; nothing frozen or doubled.
- The seed-free hashes are checked with item 2's build, which includes this change (item 2's notes).

## 0.5 stage 1, item 2: the last weapons drawn evenly (2026-12-15)

Pacing B2/B3 left a few weapons stepping on their 25 ms task (`WeaponProcess`, `task.time = time + 0x19`), so above
~40 fps they moved in visible jumps. Their logic and timing are unchanged. Only the drawing changes, with `RC_REALTIME`
and Smooth motion on, one run behind, as B3's projectiles.
- **Water balloon (5):** added to B3's projectile set (`WeaponProcess`: `projectileRan` / `projectilesDraw` with the
  rocket and the bouncy bomb). Its run moves the effect's `svHookPos` as theirs do.
- **Fake pickup (3) and dump tug's rock (15):** `rendObj.pos` (w+0xc8) and, for the fake, its spin (`angles.head`, w+0xd6)
  are recorded before and after each run (`vfxpace::valueRan`, new in rc_vfx_pace.h/.cpp: a map by guest address, the
  run's game time). `WeaponRenderAll` draws them between the runs (`DrawnRendObj`: blended position, a spin wrapped to
  16 bits, the rotation matrix rebuilt by `Mat3nBuildXYZ` when the spin changes). Everything is put back byte for byte
  after the `RendObjRender`. A jump of more than 1000 units a run (a respawn) is drawn where it is.
- **Dump tug's sled tip** (`tipAngle`, car +0x1cc, moved by the weapon's run while it holds the rock):
  `ObjectDumptugSled` reads it through `vfxpace::valueDrawn`.
- **Shock wave:** `WeaponShockwaveShake` moves the camera's translation on its run. Since B1 the camera runs once a
  drawn frame and rebuilds the translation, so the shake was lost on frames without a run (only a one-frame jolt
  survived). Now the run also hands the shake to the camera (`CameraWeaponShake`, camera.cpp). `CameraProcessFrame`
  adds it to every frame until the next run: amplitude 25 down to 1, the sign alternating every 25 ms of game time, as
  on the PS2. The shock wave's ring is a B2 effect (`VfxRenderer_Quake`), already even.
- **Lightning and skull:** nothing drawn moves on their weapon runs. The lightning bolts are drawn anew from random
  numbers each picture (`vfx::lightningBolt`, as on the PS2). The skull's wave (`SkullWave`) and its hit effects are B2
  effects. No change.
- `RC_REALTIME=0` or Smooth motion off: nothing is recorded or written; drawing is as before.
- Test aid: `RC_TEST_WEAPON=<n>[,<n>...]` (pickup.cpp): every pickup taken gives the list's next weapon in turn, after
  `PickupGiveWeapon`'s own random draws. `RC_VFX_TRACE=wblend,shake` traces the blends and the shake.

**Checks** (scratchpad `b8/s2-*`, `s2-set1.sh`: level 5 autopilot, `RC_TEST_WEAPON=3,4,5,7,13,15`, 90 s each,
`s1tools/wblend.py` and `wb3.py`; every `[settings]` line names its own folder):
- **Fake pickups in flight** (moving phases, between run changes 30 ms or less apart): at 144 / 240 fps the drawn
  position moved on every frame (1974 / 5062 frames) with an even step (step's coefficient of variation 0.01),
  against the stored position's 1.73 / 2.24 (one jump a run, still between). Europe 240: 0.32 against 1.73; Europe's
  50 Hz ticks run the 25 ms task at 20 / 40 ms, so the steps are less even, still far smoother than before.
- **Water balloons and other projectiles:** per-frame speed jump (p90 over mean): 60 0.03, 144 0.06, 240 0.10,
  ~30 fps 0.07, Europe 240 0.10, split screen 240 0.05.
- **Shock wave shake:** traced on 38 / 90 / 78 frames (60 / 144 / split 240), amplitude at most 25, the sign changing
  every 25 ms run, ages 0-24 ms: on every frame of its runs, not only the run's own.
- **Simulation untouched** (`s2-a60`, `s2-a240`, no test weapon, `RC_TICK_LOG=2 RC_RAND_AUDIT=1 RC_HASH_PARTS=1`): the
  seed-free tick hashes agree for 535 ticks (the race start) between 60 and 240, as B1-B5. The simulation streams are
  drawn only by B0b's S callers (`AIWeaponDecideToFire`, `PickupGiveWeapon`, `PickupAllSpawn`, `WeaponHitCar`,
  `pickupRounds`). This build includes item 1's changes.
- **Not seen in the runs:** the dump tug's rock and sled. Level 5's field has no dump tug, so `RC_TEST_WEAPON=15` gave
  no rock. The code is shared with the fake pickup's path (`DrawnRendObj` without spin; the tip through the same
  `valueDrawn`).

## 0.5 stage 1: B3's per-view items at single player's pace in split screen (2026-12-15)

The user's answer to item 1's open point: like the rain and glints (decision (c)), B3's per-view items now step
once per frame in split screen, not once per view's draw. They are the tint (`ObjectRenderAll`), the brake / head
light blips (`ObjectRenderLights`), the pickup flicker (`PickupRenderAll`) and the fake pickup's flicker
(`WeaponRenderAll`). Each one's `vfxpace::ticks` slot no longer adds `vfxpace::view()`, so the second view's call in
the same frame gets 0. That view draws the state the first left; the state is shared by both views. Single player is
unchanged. `RC_REALTIME=0`: every view's call steps on a logic pass, as the original.

**Checks** (level 4, 4 cars, split screen, autopilot, `RC_VFX_TRACE=flicker,fake,tint,blip`, `b3tools/b3.py`,
`s1tools/blip.py`):

| Run | Tint (units/s while moving) | Pickup flicker (toggles/s) | Blip countdown (/s) |
|---|---|---|---|
| USA 240 (`s3-split240`) | 245 | 60.3 | 106 |
| USA 60 (`s3-split60`) | 240 | 60.0 | 106 |
| Europe 240 (`s3-esplit240`) | 243 | 60.6 | 105 |
| `RC_REALTIME=0` 240 (`s3-split240-rt0`) | 488 | 105 | 168 |
| Before (B3, `b3-split240`) | 482 | 108 | |

- Single player's tint is 240 units/s (4 a 59.94 Hz frame).
- The blip figure counts the counter's steps over its lit stretches (the same measure in every run; a stretch held
  by the brake counts as time without steps). Split screen 240 now equals split screen 60.

## 0.5 stage 1, items 7 and 8: vertical split screen, the bar between the halves and player 2's countdown (2026-12-15)

**7. The black bar between the halves is gone.** It was the game's own split-screen scissors (rc_split.cpp, from
NOTES "Vertical split screen"): x 3..0x13d and 0x142..0x27d, a 4-PS2-pixel gap, about 12 pixels at 1080p and 16 at
1440p. Neither the presenters nor the widescreen code add anything. The scissors are now 3..0x13f and 0x140..0x27d, so
the halves meet at the screen's centre. Each half's centre (2048 -/+ 160), projection and culling planes were already
those of a 320-pixel half, so nothing else in 3D moves. Two 2D places measured from the gap now measure from the
line: the HUD's side-by-side map (`sideBySideMap`, `gap = 0`) and the spinning pickup's target box
(`VfxRenderer_SpinPickup`, 320 -/+ x instead of 318 / 322).

**8. Player 2's 3-2-1-GO now flies in from its own view's centre.** (Replaced on 2026-12-19: NOTES "One countdown, in the
middle, for both players".) `VfxHandler_ReadySteadyGo` places the picture's
start by the split-screen camera copy (`visFxVarG` +0x110 position, +0xdc rotation), which is one player's camera.
Side by side, each half draws the picture through its own camera (NOTES "Vertical split screen"). In the other
player's half the start lay off to the side, so the number flew in from that half's right edge. Now, side by side
only, `VfxRenderer_ReadySteadyGo` moves the start by the difference between the drawing view's camera (position plus a
quarter of its view direction, as the handler computes it) and the copy's. It is 0 for the copy's own view. Single
screen and the horizontal split (drawn once, as the PS2) are unchanged.

**Checks** (scratchpad `b8/s5-*`, `s6-*`: level 4, 4 cars, autopilot, a shot every ~250 ms through the countdown,
`cd.plan`):
- **Renderers:** native Vulkan (the default; `s5-cd-gs-*`), Vulkan with the emulated GS picture (`RC_RENDERER=vk`,
  `s5-cd-vk-*`) and OpenGL (`RC_RENDERER=gs`, `s6-cd-gl-*`).
- **Sizes and versions:** 16:9 and 4:3 at 1920x1080 and 2560x1440 windows, USA; Europe 16:9 1080 in each renderer
  (`s5-cd-egs`, `s5-cd-evk`, `s6-cd-egl`).
- **The seam:** the two pictures meet at x 960 / 1280 with no gap, nothing bleeding across, the map and the effects at
  the seam whole. Before (`s3-cd-*`, same build less these changes): a 12-pixel black bar at 1080p.
- **The countdown:** both halves' numbers fly in and settle at the same place in their own half. Before: player 2's
  came from the half's right edge (`s3-cd-gs` shot c20).
- **Horizontal split** (`s5-cdh-gs`, `s5-cdh-vk`, `s6-cdh-gl`): as before (the PS2's single draw).
- **HUD:** the panels slide in from the outer edges during the countdown, as before, then sit at the corners.

## 0.5 stage 1, item 3: the exit fade and the Track Editor's sound service checked (2026-12-15)

Pacing B5 left two sound paths unmeasured: `fadeMusicOut` (main.cpp) and the Track Editor's `SfxDoSfx`
(`soundpace::Item::EditorService`). Both are now measured at 30, 60, 144 and 240 fps, in both versions, with
`RC_REALTIME=0` as the reference. **Nothing needed fixing.**
- **Test aids:**
  - `RC_SOUND_PACE_LOG=1` now also prints:
    - `rate <item> <ticks> <calls>` about once a second, per item (rc_sound_pace.cpp);
    - `exit-fade-begin <music fading>` and `exit-fade-end <passes> <ticks>` around `fadeMusicOut`'s wait.
  - `RC_AUDIO_KON_LOG=1` (audio/spu2_mixer.cpp) prints `[kon] <output sample> <core> <voice>` for every key-on the
    mixer applies (item 4).
- **Track Editor** (`s5-te*`: enter from the main menu; ~22 one-second `rate` lines each):

  | Run | Ticks/s | Calls/s |
  |---|---|---|
  | 60 | 60-61 | 60 |
  | ~30 fps (`RC_TEST_PASS_SLEEP_MS=30`) | 60-61 | 33 (two ticks a slow pass) |
  | 144 | 60 | 60 |
  | 240 | 60 | 60 |
  | `RC_REALTIME=0` 60 | 60 | 60 |
  | Europe 240 | 60 | 60 |

  The editor's own loop never runs faster than the tick rate, so above 60 it is one tick a pass.
- **Leaving a race** (`s5-q*`: Quit Race and its OK): the music's fade-out runs in the race loop's sound service
  before the exit. 15 steps over 229-235 ms (14 ticks of 16.7 ms) at ~30, 60, 144 and 240 fps, with
  `RC_REALTIME=0`, and in Europe at 60 and 240 (`s1tools/qfade.py`). `fadeMusicOut` itself then finds the fade
  finished (`exit-fade-begin 0`) and returns at once in every run; its loop is only reached when a fade is still
  running at the exit.
- **A race's end** (`s8-pod-vk`, `s8-pod-gl`: a 1-lap race through its results, 60 fps): here `fadeMusicOut`'s loop
  runs. The music is still fading at the exit (`exit-fade-begin 10`), and the wait takes 10 passes, 10 ticks and
  164-165 ms in both renderers: one tick a pass at 60, as before.
- **Not covered:** leaving the Track Editor (its exit `fadeMusicOut`); the plan only enters the editor. The race-end
  wait was not run at other rates.

## 0.5 stage 1, item 6: split screen near walls, material for the user (2026-12-15)

B1 noted one frame with player 2's camera beside a wall in a corner of level 4 ("worth the user's eye"). This is
material for the user to judge; nothing was changed.
- **Runs:** level 4, 4 cars, two-player autopilot, 60 fps, a shot every ~1.25 s for ~60 s, in scratchpad
  `b8/item6/`:
  - `wall-v`: vertical split, `RC_REALTIME` on;
  - `wall-v-rt0`: vertical split, `RC_REALTIME=0`, the old per-tick camera;
  - `wall-h`: horizontal split, the PS2's layout.
- **What it shows:** shot `w20` of `wall-v` and of `wall-h` is the same moment. Player 2's follow camera runs along a
  block's side and the block fills about a third of that player's picture. It does so in both layouts, so this is the
  follow camera's own wall handling (`CameraFollowPlayer`: its side rays push it off a wall by five-eighths, its old
  position kept when it would enter a wall), not the side-by-side projection. In the vertical layout the half is
  narrower, so the same block takes a larger share of the picture.
- **For the user:** whether the follow camera should keep further from walls in split screen (for example a stronger
  push-off, or pulling in closer to the car near walls) is a design choice. On the PS2 it behaves the same.
- **Decided (user, 2026-12-15):** the user looked at the shots and is happy with the split-screen camera as it is. The
  follow camera's wall handling stays unchanged, in both layouts.

## 0.5 stage 1, item 5: Vulkan screens not yet covered (2026-12-15)

The validation sweep (2026-12-13) left out the race's end (the layer was too slow) and the time trial. Runs with
`ICO_VK_VALIDATION=1` (each under 3 minutes) against OpenGL (`RC_RENDERER=gs`), USA, 16:9, autopilot:
- **New test aids** (overrides `bootFrontEnd`, with `RC_BOOT_RACE=1`):
  - `RC_BOOT_LAPS=<n>` (1-9): the race's laps.
  - `RC_BOOT_TIMETRIAL=1`: a time trial (raceType 0x100001fe, no other cars, no pickups, 9 laps unless
    `RC_BOOT_LAPS`), as the menus set it up.
- **Race end and results** (`s8-pod-vk`, `s8-pod-gl`: level 5, 1 lap, 4 cars, `RC_TEST_PODIUM=1`, Cross pressed from
  ~70 s): the finish, "Press X to continue" and the results table (position, vehicle, P1) draw the same in both
  renderers. Validation: 0 errors, 0 warnings (the only messages are the loader's, about other programs' layers).
- **Time trial** (`s7-tt-vk`, `s7-tt-gl`: level 5, 2 laps): the target time and the HUD draw right; validation 0
  errors, 0 warnings.
- **Not covered:**
  - **The ghost: nothing to check.** The game has no time-trial ghost (confirmed by the user, 2026-12-15; no ghost or
    recording function in the symbol table either): the time trial races target times only.
  - **The podium with cars.** In these runs a Cross press went from the results straight to the next race's start
    grid, before a shot caught a podium. Pressing later, or once, should show it.

## 0.5 stage 1, item 4: the Dolby rear voice below 60 fps, measured (2026-12-15; fixed, option A: next section)

In Dolby mode the front voice of a sound keys on with delay 1 and the rear partner with delay 2: one sound tick, 16.7
ms, later (sfx.cpp). The gap is measured with `RC_AUDIO_KON_LOG=1` (the mixer's own key-on sample) and
`RC_SOUND_PACE_LOG=1` (each key-on's voice and play id), using `s1tools/dolby.py`. Level 5, autopilot,
`RC_SOUND_MODE=2`, 40 s each.

| Run | Pairs | Samples between front and rear key-on (count) |
|---|---|---|
| `s4-d60` (60 fps) | 22 | 960 (13), 480 (7) |
| `s4-d240` (240 fps) | 20 | 960 (17), 480 (3) |
| `s4-d60-rt0` (`RC_REALTIME=0`) | 21 | 480 (15), 960 (6) |
| `s4-d30` (~30 fps) | 39 | **0 (35)** |

- At 60 and above, the gap is one tick, rounded to the mixer's 10 ms render period.
- Below 60, a frame runs its two or more sound ticks back to back, and native sound applies every write at the next
  render ("now"). The rear voice therefore starts in the same sample as the front, and surround loses its
  front/rear offset there.
- **The options are with the user:**
  - (A) Stamp each tick's writes k x 16.7 ms ahead in the mixer, with ENDX reads answering as if the queued key-ons
    had happened.
  - (B) The same, for the key-on writes only.
  - (C) Leave it, as a known limit below 60 fps.
- The test aid `RC_AUDIO_KON_LOG` is in audio/spu2_mixer.cpp.

## 0.5 stage 1: the emulated vblank's catch-up counted in PS2 fields (2026-12-15)

Item 1 kept the runtime's catch-up limit (`kMaxVBlankCatchUpFields = 2`, EeScheduler.cpp) so that game time slows
below ~30 fps. A measurement after item 1 found that the limit was counted in fields of the chosen race rate, not PS2
fields. At the 240 setting two fields are 8.3 ms, so any frame longer than ~12.5 ms lost game time. Game speed against
real time (`[cam]` trace, level 5 autopilot): setting 240 at 87 fps 0.741, at 60 fps 0.535; setting 144 at 80 fps 0.993.
The user chose to count the limit in PS2 fields (16.7 ms), so every setting slows only below ~20 fps.
- **The change** (third_party/ps2recomp/ps2xRuntime/src/lib/Kernel/EeScheduler.cpp), two places, the same intent:
  - The vblank's catch-up start (the approved line): at most `kMaxVBlankCatchUpFields x kVBlankPeriod` (33 ms) back,
    instead of `x vblankPeriod()`.
  - `hostCatchUp`'s give-up point: past 8 PS2 fields (133 ms) of lag (`kVBlankPeriodCycles`). It was 8 fields of the
    chosen rate, 33 ms at 240. With the first line alone, the catch-up start (up to 33 ms back) went past it on every
    slow frame, the EE clock stopped catching up, and the game gained one 4.2 ms field a frame: setting 240 at 60 fps
    measured 0.25 (scratchpad `b8/old-s9/s9-k240s14`).
- **Checks** (scratchpad `b8/s9-*`, `s9-set1.sh`; 60 s each, the last two thirds of the `[cam]` rows; pass sleeps by
  `RC_TEST_PASS_SLEEP_MS`):

| Setting | Frame rate | Game speed / real (before) |
|---|---|---|
| 240 | 77 fps (`s9-k240s10`) | 0.978 (0.741 at 87 fps) |
| 240 | 59 fps (`s9-k240s14`) | 0.982 (0.535) |
| 240, Europe | 76 fps (`s9-ek240s10`) | 0.984 |
| 240 | 219 fps (`s9-k240`) | 0.993 |
| 144 | 79 fps (`s9-k144s10`) | 0.993 (0.993) |
| 60 | 30 fps (`s9-k60s30`) | 0.981 (0.98) |
| 60 | 17 fps (`s9-k60s60`) | 0.604: below ~20 fps it slows, as chosen |

  (A 10 ms sleep now gives 76-79 fps, not 87, so those rows are not the same frame rate as before.)
- **Seed-free hashes:** 60 against 240 agree for 535 ticks in USA (`s9-ua60`, `s9-ua240`) and 554 in Europe
  (`s9-ea60`, `s9-ea240`), the usual standard. `rand_audit.py`: the simulation streams come only from their own
  callers in all four runs.

## 0.5 stage 1, item 4: the Dolby rear voice below 60 fps, fixed (option A, 2026-12-15)

The user chose (A): each sound tick's effect writes take effect at that tick's own time.
- **The game** (rc_sound_pace.h/.cpp `lead(k)` / `leadEnd()`): before the k-th of the 59.94 Hz ticks a slow frame
  runs back to back, the service loop sets a lead of k x 16.7 ms (801 samples at 48 kHz); it is cleared after the
  loop. The loops: the race's (main.cpp: pause fade, SfxDoSfx, music fade), the front end's (front.cpp), the Track
  Editor's (main.cpp) and the exit fade's (`fadeMusicOut`). The lead is nothing with `RC_REALTIME=0` or
  `RC_SOUND_PACE=0` (every call is one tick), on the emulated sound path (no sink), or with `RC_SOUND_LEAD=0` (a test
  aid: the ticks' writes at once, as before).
- **Native sound** (audio/native_sound.h/.cpp `setTickLead`): the effects' port (SDRDRV's) stamps its register writes
  and transfers at the mixer's position plus the lead. Whatever it queues after a delayed write waits for it, so the
  port's order is kept (a transfer after its address, the next frame's writes). The music's port and all reads are
  not delayed.
- **The mixer** (audio/spu2_mixer.cpp):
  - An event stamped later than now no longer holds up the due events queued behind it (the music's writes behind a
    later tick's effect writes). Events still apply in queue order, and the waiting ones keep their order. With
    stamps that never go back (the replay tools', the game's without a lead) this is the same as before.
  - Reads of the end flags (ENDX: `read16` 0x340/0x342, `endFlags`) answer as if queued key-ons had happened
    (`pendingKeyOns`). So SfxDoSfx's next tick in the same frame does not free a voice keyed on in an earlier tick
    whose key-on is not yet rendered.
- **Checks** (scratchpad `b8/s9-*`; level 5 autopilot, `RC_SOUND_MODE=2 RC_AUDIO_KON_LOG=1 RC_SOUND_PACE_LOG=1`, muted;
  `s1tools/dolby.py`, `s9tools/voices.py`, `vbuckets.py`):

| Run | Pairs | Samples from front to rear key-on (count) | Before (item 4) |
|---|---|---|---|
| `s9-d30` (~30 fps) | 28 | **801 (25)** | 0 (35 of 39) |
| `s9-ed30` (Europe, ~30 fps) | 18 | **801 (18)** | |
| `s9-d60` (60 fps) | 34 | 960 (19), 480 (8) | 960, 480 |
| `s9-ed60` (Europe, 60) | 17 | 960 (8), 480 (6) | |
| `s9-d240` (240) | 31 | 960 (15), 480 (12) | 960, 480 |
| `s9-d60-rt0` (`RC_REALTIME=0`) | 22 | 480 (13), 960 (8) | 480, 960 (unchanged) |
| `s9-long-lead` (~30 fps, 170 s) | 96 | 801 (82) | |
| `s9-long-old` (the same, `RC_SOUND_LEAD=0`) | 81 | 0 (72) | |

  Below 60 the gap is now exactly one tick (801 samples). At 60 and above nothing changes: one tick a frame, no
  lead, and the gap is the render period's rounding of a tick, as before. The few larger gaps (1,400-4,800 samples) in
  every run, old and new, are plays the script pairs that are not Dolby partners.
- **No lost or stuck voices** (the long race, ~30 fps, lead against old, 168 s of sound events): key-ons 468 / 422,
  frees 155 / 164, plays per 30 s alike (68-128 / 62-98), voices keyed and not freed at the end 23 / 23 (the engines'
  and ambient loops, stopped by key-off, not by a free). The shortest time from a key-on to its voice's free is 265 ms
  (old 194 ms; every run 230-280 ms): no voice is freed straight after its key-on. The new free log is
  `[snd-pace] <ms> free <voice> <play id>` (sfx.cpp, `RC_SOUND_PACE_LOG`).
- **Replay** (`rc_audio_replay` on the mixer change: usa-dolby-l1, usa-l1, usa-split, eu-l1, usa-dolby-frontend):
  PASS, PCM identical to the trace, every ENDX and NAX reply matches, IRQ counts equal.
- A listening run was not needed: the measurements settle it.

## 0.5 stage 1, item 3 and item 5 follow-up: the podium with cars and the Track Editor's exit (2026-12-15)

- **Podium with cars:** `RC_TEST_PODIUM=1` acts only in a cup. A boot race (`RC_BOOT_RACE`) has no cup, so after the
  results it goes on to the next race (`s9-pod-vk`, `s9-pod-gl`: 0 validation errors up to there, but no podium).
  A Bronze Cup from the front end (`b4-race.sh`, autopilot, the cup ended after its first race) reaches the podium
  after ~6 minutes. Runs: `s9-cup-vk` (native Vulkan), `s9-cup-gl` (`RC_RENDERER=gs`).
  - Both draw the podium the same way: the cars on the three pedestals, the castle, the fireworks, "WELL DONE!" and
    the place, and "Press X to continue".
  - The two races ended differently (player 1 came 6th in one, 3rd in the other), so the shots are not the same
    moment.
  - Validation was not run: the cup run is longer than the MSYS2 layer build survives (~3 minutes).
  - In `s9-cup-gl` a Cross press queued before the podium began went to the podium's menu and handed over after ~10
    s. This was the test script's timing, not the renderer.
- **Track Editor exit** (`te-exit.plan`: Start, Up to Quit, Cross, Up to Yes, Cross):
  - At 60 fps the exit was reached (`s9-tex60c`, and `s9-tex30c-old` with the old sound path). `fadeMusicOut` logs
    `exit-fade-begin 0` and ends at once: the editor's music volume is already 0 when it quits, so the exit fade has
    no steps to time.
  - **Not covered:**
    - The run at ~30 fps (`s9-tex30c`) did not reach the exit within its 60 s.
    - The Europe run (`s9-etex60c`) was stopped for a PC restart.
    - Neither can differ from the 60 fps result while the fade has no steps.

## Save states: development builds only (2026-12-16)

0.5 stage 2, item 1. Loading a save state mid-race freezes the game (every renderer, both IOP modes, the 0.3 set-up).
The cause is known and a fix is designed, but the user decided against building it for 0.5 ("turn save states off in the
release instead"): they are a debug feature, and the fix is 400-700 lines across the runtime, the decompilation's main
loops, the pacing clocks, the added menus and the native sound.

**The cause** (measured on USA, Vulkan, host IOP: `RC_BOOT_LEVEL=1`, saved at field 1500, loaded at 2000;
`PS2X_TRACE_SCHED` and gdb). Since the main loops are native C++ (`MainLoop`, `MainGameProcess`, `FrontEndProcess`,
`MainTrackEdProcess`), the game's one EE thread runs on a host fiber, and its C++ frames are on that fiber's host stack,
which a state does not hold. The frame waits for the vertical blank inside `EeScheduler::callGuestFromNative` until its
`R5900Context` has `pc == kNativeReturnPc`. The load replaces the `GuestThread` objects, so that frame goes on watching
the freed context; the new one's pc already is `kNativeReturnPc`, so `EeScheduler::run()` resumes the fiber, the frame
sees nothing finished and yields, for ever. After the load the trace shows one dispatch (`S 1 pc=fffffff0`) and the
field stays at 1500. Pointing the frame at the new context would not be enough: the frames belong to the moment of the
load, not of the save, and host state outside the save (below) would not match.

**The planned fix.**
- *State points:* saves and loads only at the top of the three frame loops (race, front end, Track Editor), where no
  scoped host state is open. The loop yields to the dispatcher there when a request is waiting; requests made during a
  load or a movie wait for the next one. In a race thread 1 is the only EE thread.
- *The way back in:* a load destroys the thread fibers and restarts thread 1 at `MainLoop` with the `$sp` it was entered
  with and `$ra` 0. `MainLoop` and the loop functions get a resuming branch that skips the set-up and enters the saved
  loop with its saved locals (the mode; the front end's `frameCnt` and `doCredits`; the editor's `frameCount`; the race's
  `raceTicks`), so each `GuestFrame` lands at the same address. The `RC_BOOT_LEVEL` wrapper must let a resume through.
- *Host clocks to reset:* `rc_frame_tick.cpp` (owner, periods, `beginPass`'s and `presentTicks`' last vblank, which wrap
  when the field goes back), `rc_sound_pace.cpp`, `rc_ui_pace.cpp`, `rc_vfx_pace.cpp`, `rc_front_interp.cpp`,
  gametask.cpp's interpolation, camera.cpp's `rtcam`, `rc_split.cpp`, `rc_padfx.cpp`, `rc_speaker.cpp`'s loops. The
  vertical blank goes back to the video mode's period, then the loop sets its own.
- *Host state to save:* `rc_enhance_menu.cpp`'s `g` and `g_editorView` and amenu_prompts.cpp's `g_text` (guest heap
  addresses; the rows refreshed from the settings afterwards), `rc_cars.cpp`'s places and car counts, the passes
  between ticks, `rc_speaker.cpp`'s copy of the sound data, and the native sound (mixer, sdrdrv and music hosts: plain
  data under the audio lock; then the stream cache told the stream again). `registerExtension` takes these.
  The pad ports' state is not in a state either; it matters for a load in a fresh process.
- *State files:* a new version with a tag (game version, sound path, layout), older states refused before anything is
  replaced.
- The scheduler and state file half is on the local branch `wip-savestate-2026-12-16` (not pushed, never compiled).

**What was done instead.** CMake option `RC_SAVE_STATES` (default ON; the runtime's `PS2X_SAVE_STATES`).
`tools/release/build.ps1` passes OFF. With it off:
- the requests, the quick slot, the state file code and the on-screen message are not compiled, and F5 / F9 are not read
  in either window loop (`ps2_runtime.cpp`: `runHostPlatformLoop`, Vulkan, and the raylib loop, OpenGL). There was no
  other way in: the debug panel has no save-state control, and nothing registers an extension or sets a quick slot;
- `PS2X_STATE_SAVE_AT` and `PS2X_STATE_LOAD_AT` (the only two variables) are ignored, with one `[savestate]` line;
- the graphics machine's half of `ps2_save_state.cpp` stays (`GSStateAccess`, `snapshotGs`, `saveGraphics`,
  `loadGraphics`): the frame record's keyframes and `rc_replay` use it.

The README, docs/CONTROLS.md and the release readme never mentioned save states; docs/TESTING.md now says they are in
development builds only and that a load freezes the game.

Checked:
- a build with the option off (USA, its own folder, deleted afterwards): the executable has no "State saved" text. A race
  with both variables set, saving at field 1500 and loading at 2000, on Vulkan (`ns-vk`) and OpenGL (`ns-gl`): one
  "ignored" line, no state file, the race goes on past field 2000 and the game ends normally. Save Game on an empty
  scratch card, then Load Game from it in a second run (`c2-m1-nostate`, `c2-m4-nostate`): the save reads back with the
  same bytes and the card is not changed by the load;
- in the same build the frame record wrote 1200 cycles with 5 keyframes (`ns-rec`), `rc_replay` read the file to its end,
  and `rc_record_test` passed (its ring dumps start from keyframes);
- the F5 / F9 keys by reading the code only (tests never press keys on the desktop);
- development builds (option on) still save: "State saved (field 1500)" and a state file, USA and Europe (`dev-usa`,
  `dev-eu`).

## Quit Game page: highlight, Back prompt, the Spanish question (2026-12-16)

0.5 stage 2, item 2; three points left by "Quit Game on the main menu".
- **No and Triangle leave the highlight on Quit Game.** The menu code puts a menu's selection back to its first row when
  one of its items opens a page (`amenu_process.cpp`), so every page of the main menu returns to "Race!".
  `enhance::poll()` keeps the row last seen on the main menu and sets it again while the Quit Game page is up. Only for
  this page: the game's own pages still return to "Race!".
- **Back prompt.** The page was a copy of the main menu with its key hints (Select, Move). It now has Game Options' own:
  Back, Select, Move, in the four languages.
- **The gap in "¿Seguro?".** The font has the character (0xC1), but its width in the font's table is 19 texels for a mark
  8 wide (read from the font in a save state's RAM; "S" is 12), so it looked like "¿ Seguro?". The same gap was in the
  game's own questions ("¿Seguro que quieres ir al Editor de Pista ...?"). Fixed for all of them in `font.cpp`'s `kern`
  (where "D" has its correction): the mark advances 8 less, in `FontPrint`, `FontPrintFX` and `FontLength`. The text is
  unchanged. Not changed: "?" has the same 19-texel cell, but nothing follows it.

Checked (`qg4-usa`, `qg4-es` on Vulkan, `qg4-es-gl` on OpenGL; virtual pads, scratch APPDATA): after No and after
Triangle the highlight is on Quit Game (also in a picture taken right after the press), the page opens on No each time,
its prompts read Back, Select, Move / Atrás, Elegir, Mover; Game Options still returns to "Race!"; "¿Seguro?" and the
game's Track Editor question start without the gap; Yes still ends the game with exit code 0 and settings.ini unchanged
(`qg5-usa`). Not looked at in French and German this time (the same code; the
prompts are the game's own text groups).

## Track overwritten under a new name: no stray backup (2026-12-16)

0.5 stage 2, item 3 (found in "Track Editor: saving a full-size track").

**Cause.** A track save is a directory with a track file of the same name. Overwriting it under a new name, the game
(`loadsave_process.cpp`) renames the directory, deletes the file that still has the old name in it, rewrites the icons
and writes the file under the new name. The card host keeps a deleted file as a hidden `.<old name>.rcbak` until that
name is written again, which never happens here. At the next start `sceMcInit` took it for an unfinished save and
restored the old track file inside the new directory, where the game never opens it. A save cut short between the delete
and the write was worse: the old track came back under a name the game does not open, so the track could not be loaded.

**Fix** (`Kernel/Stubs/MemoryCard.cpp`).
- `sceMcRename` notes a renamed directory and its old name (and re-keys the live backups under it); when `sceMcDelete`
  then deletes the file with that old name, the backup is tied to `<directory>/<directory's name>`. Writing that file
  takes the backup over: gone once the new file is in place, put back **under the new name** if the write fails or never
  closes, so the old track stays loadable.
- At `sceMcInit` (`settleOtherTracks`), for a file of another track in a track save's directory (the first 13 characters
  alike, `BASLUS-20153T` / `BESLES-50077T`), hidden backup or visible:
  - the directory's own track file missing or empty: the overwrite was cut short; the old file takes its name;
  - whole and of the same size: the overwrite was finished; the old file moves out of the card to
    `replaced-tracks/<mc0|mc1>/<directory>/` beside the card's folder (a release: `game\replaced-tracks`), numbered if
    the name is taken, never deleted or written over, with one `[MC]` line;
  - any other size: left as it is, with an `[MC]` line.
  The card folder's real path is used (`GetFinalPathNameByHandleW`): `tools/play.ps1`'s cards are junctions inside a
  folder it deletes at the next start. If that cannot be told, nothing moves.
- Ordinary backups (a file deleted and rewritten under its own name) are settled as before.

A track loads under another name: the game opens the file by its directory's name and checks only its contents (the
recovered tracks below load).

Checked on scratch cards, USA and Europe (runs `c2-f-*`, `st-*` in the session scratchpad `b8`):
- *Overwrite under a new name* (AA to A, `ow-usa`, `ow-eu`): "Save successful", the directory holds only the new track,
  icon.sys and the icon; it loads in the next run ("Load successful", `owld-*`).
- *Interrupted:* a write failing from the start (`owwf-*`): "Save failed", the old track a hidden backup; the next start
  restores it under the new name and it loads (`owwfld-*`; the full 102-unit track seen rebuilt in Europe). The card
  pulled at the new track's write (`owp25-usa`) and at its close (`owp26b-eu`, `owp26b-usa`): "Save failed", the old
  track is back under the new name in the same run, and loads in the next. Pulled at the delete, after the rename (`owp10-usa`): the next start renames the file, it loads.
- *Strays players may have* (`st-usa`, `st-eu`, a made-up card with eight tracks): hidden and visible strays beside a whole
  track moved to `replaced-tracks`, byte for byte, one numbered `.2` beside a file already there; tracks missing or empty
  got their file back; the backup of another size and an untouched track were left alone; an ordinary finished backup was
  removed as before. The card was a junction (`play.ps1`), the folder came out beside the real card. `rec-*`: a card left
  by an overwrite cut short after the delete loads its track.
- *Found by these runs:* a crash in `sceMcClose` (`owp26-eu`, access violation) when `RC_CARD_FAULT`'s `pull@<n>` took
  the card out at the close itself: the pull had already closed and freed the file the close then used. Fixed (the file
  is looked up again). Only the test aid reaches it, so it is not the players' Track Editor crash.
- *Game saves* (`i3`, USA): save, overwrite, load in separate runs, the card unchanged by the load and nothing left over.

Not covered: a real power cut (the kills above are the fault aid's); a card folder on a network share; a second overwrite
tried in the same run after a failed one (handled in the code, not run). The Track Editor save crash did not show up, and
nothing here points to its cause.

## The reference corpus (0.5 stage 3)
TRUE_NATIVE_PLAN section 3, step 3: recorded runs of the whole game and a script that checks a build against them
(`tools/corpus/corpus.py`; how to use it: docs/TESTING.md, "The reference corpus").

**Before: nothing after the start lights repeated.** Level 5, a race by the autopilot, the same build, `RC_PRAND_SEED=1`:
the tick hashes of two runs agreed for 558 ticks (both at 60 fps), 534 (both at 120) and 540 (60 against 120), about 9 s,
then never again. The game's time came from the host's clock: the EE clock is carried along with it (`hostCatchUp`), the
idle machine waits for whichever deadline the host reaches first, `SysTimerGet` reads a timer in mid-field, the loops'
pacing reads `steady_clock`, and the computer cars' links are seeded from the system timer at each level load
(`AINodeCreateLinkInfo`).

**`PS2X_TEST_CLOCK=1`** (`runtime/ps2_test_clock.h`, a test aid, off by default) takes the host out of it:
- The time is the EE time of the latest vertical blank. `EeScheduler` ignores the host's deadlines and steps an idle
  machine straight to its next event; the decomp's host clocks (`rc_frame_tick`, `rc_sound_pace`, `rc_ui_pace`, the movies,
  the credits) and `SysTimerGet` read that time.
- Charged cycles are divided by 16 (`PS2X_TEST_CLOCK_DIV`), so code never runs past a field and what it is charged does
  not matter: phases 2 and 3 replace charged guest code by uncharged host code and must not move the results.
- The seeds (`prand`, the computer cars' `srand`) are 1. The native sound is rendered on the EE thread up to the game's time,
  with no device and no worker.

**What then repeats exactly:** everything the check log holds (`RC_CHECK_LOG`): the race state at each tick, the draw list of
each display cycle, each second of sound, results, scenes, and the card's files. Checked by runs of the same build:
- a 14,000-tick race (level 18, 233 s) and split screen at 120 fps, twice each: the same;
- `PS2X_TEST_CLOCK_DIV` 1, 5, 16 and 200 over a 3,000-tick race: the same;
- the reader with no worker threads (that race), the emulated GS on beside the native renderer, the sound trace and the
  sound dump (a front-end run with a card save): the same;
- every entry was recorded twice, the second time with a frame record, a sound trace and a sound dump.

**What it does not check:** how the game runs in real time (pacing, smoothness, sound latency, dropouts), since the clock is
not the player's; the pixels (the lists are compared, not what the GPU makes of them); the real sound device; controllers
(input is replayed above SDL); anything in the emulated-GS path or with `RC_AUDIO=emu`. Races at 60 and 120 fps are
separate recordings. The picture lists stop applying when phase 4 changes how the game draws: `--only game,sound,card`.

**Movies are a check of their own** (`movie`, display cycles that only upload whole pictures): the FFmpeg that decodes them
is MSYS2's in the development builds and the project's static one in the releases, and their pictures are not bit-equal.
Compare a release-type build with `--only game,picture,sound,card`.

Two things found on the way: a frame record turned the menus' smoothing off and its object tags split draw batches, so a clip
was not the run it came from; under the test clock smoothing stays, and the corpus records with `RC_FRAME_RECORD_TAGS=0`.
The movies' player spins on the vertical blank, which is slow at a divisor of 16, so the `intro` entry uses 1 (same results).

**The set:** 40 entries, each in both versions: all 24 levels (level 5 and level 18 as whole 3-lap races, the others their
first 40 s), split screen both ways, races driven by recorded pad input (one and two players), a 120 fps race, a time
trial, the demo, Reverse and Mirror chosen in the menus, the Bronze Cup from the menus through its first race
(`RC_TEST_PODIUM=1` ends the cup there) to the results and the podium, the Track Editor (start grid, Complete Track, save,
load), card save / load / overwrite, the menus ending with Quit Game, and a normal start with the movies.
- `run quick --jobs 3`: 25 runs, 4 minutes (238 s measured). `run full --jobs 3`: 80 runs, about 20 minutes (1,177 s measured).
- `record full --jobs 3`: about 65 minutes. Local data: 2.8 GB. In the repository: under 1 MB.
- Recorded 2026-12-16 on the development builds (an RTX 2070 SUPER); all 80 repeated.

**Proof that it fails when it should** (USA):
- gravity 500 to 500.01 in `physics.cpp` (put back after): `level-03` FAIL at race tick 569 (9.50 s) and `drive` at tick 574
  (9.58 s), as the cars start moving, with the pictures and the sound; `card-save`, which has no race, passes;
- `RC_PRAND_SEED=2`: the pictures from display cycle 126 and the sound differ, the race state does not, as it should be;
- `RC_CARD_FAULT=0:writefail`: `card-save` FAIL on the card's files, the pictures and the sound.

**Normal play is as before** (clock off, level 5, the first comparison above): the new build agrees with the old one for 558
ticks, as two runs of the old build do. One run of eleven differed from tick 0: `srand(tickTime)` at the load takes a
count that steps about once a second, and that load fell in the next step (31500 for 15750; forcing that seed gives that
run's hash). The PS2 code does the same.

## The IOP emulator out of the releases (0.5 stage 3)
`tools/release/build.ps1` passes `RC_IOP_EMULATOR=OFF` (batch I2 made the option); development builds keep it ON, the
reference for `RC_IOP=emu` and `RC_AUDIO=emu`.

**The disc's modules at boot, OFF build.** Nothing reads, loads or starts them. The game still asks for all seven (and reboots
the IOP with its IOPRP image); each request only takes the name and answers an id: SIO2MAN, PADMAN, MCMAN and MCSERV in the
IOP library's host mode (`load-hle`), LIBSD, SDRDRV and MUSICIRX in the native sound (`load-host`); the reboot clears the host
IOP memory. `IopEmulator` is a stub in that build, so there is no loader to call. Those answers stay: the game waits for them,
and they go with the SDK calls in phases 2 and 3. Two log lines were corrected: "physical IRX unavailable; using registered
HLE provider" is no longer written in host mode (it read as a fault), and `[iop] host` no longer offers `RC_IOP=emu` there.

**Checked** (both versions, `build-stage3off`, the release's options: static FFmpeg, no save states; removed after):
- The corpus, all 80 runs: race state, pictures, sound and card the same as the recordings from the development builds with the
  emulator. The movies' pictures differ, by the FFmpeg (above): with the emulator ON
  and the same static FFmpeg, `intro`, `level-03` and `card-save` (USA) equal the OFF build in every check, the movies too.
- A copy of the disc image with the seven modules and the IOPRP image blanked: `drive`, `card-save`, `card-load`, `editor`, 8 of
  8 the same. The development build with `RC_IOP=emu` never reaches the front end on that image (stopped after about 8 minutes), so the blanking does bite.
- In real time, with the sound device (muted): a race with `iop=emu` and `audio_engine=emu` in settings.ini, and one with the
  variables: two `[settings] ... unavailable ...: using native / host` lines, then a normal start, 2,401 and 901 race ticks;
  the movies from a normal start; the menus to Quit Game. 0 missing sound frames in all eight runs.
- The executable (USA, the release's options): 41,681,920 bytes with the emulator, 41,387,008 without, stripped as
  shipped: 295 KB (0.7%) less. The gain is the code that can no longer run, not the size.
- **What players lose:** the `audio_engine=emu` fallback that docs/AUDIO.md offered; that page now says so.
- What ships otherwise is the same: no file, DLL or licence belonged to the emulator alone (it is part of PS2Recomp, whose other
  parts stay), so `third-party-notices.txt` is unchanged.

Not covered: a package made with `build.ps1` itself (its build line is the one used here); real controllers; the sound by ear.

## Moving things at whole PS2 pixels (2026-12-18)

The user saw the Track Editor's grid wobble as the view moves. The cause: the game cuts some positions to whole PS2 pixels
(3 by 4.5 pixels of a 1920x1080 window) or whole world units, and each thing steps by itself. Approved for the grid and for
everything else that moves and has the same fault; still text and panels stay where they are. `RC_WHOLE_PIXELS=1`
(`render/gfx/whole_pixels.h`) brings all of the PS2's steps back, to compare.

**The grid (`LineRender3D`, also the AI's debug lines).** Each cell's side is a line of its own, drawn by the GS from
whole pixel to whole pixel. The game computes the ends as floats, so on the native 2D path they are now written uncut as a
native record (`draw2d::lineVertex`), the reader gives every line vertex its rest past the list's 1/16 pixel
(`codeAlways`), and the Vulkan renderer draws a line with such codes from end to end; a line without them (the editor's 2D
map, OpenGL) is drawn as before. Measured over 45 successive pictures at 1080p while the view turns: the upright lines at
one height moved back and forth by up to 4 pixels, now not at all; a line seen from the side moved in steps of 4.5 pixels,
now smoothly. The far cells' lines, which had a visible kink at each crossing, are straight.

**The camera.** Its position is 24.8 fixed point, but the view matrix, and from it the renderer's, the transparent pass's
and the effects' cameras, had whole world units, while the cars are drawn at 1/256: the scenery and the cars stepped
against each other. `rc_exact_pos.h` keeps the fraction beside the game's data and adds it where the integers become
floats (`LsCameraToRdr`, `alphaCamera`, `VfxSetupCameraMatrix`). The game's own camera is unchanged, also the blended one.
What is decided from the camera's place still uses the whole units (which objects are in view, `RendObjRender` and
`IsInViewCone`; where glints and rain start): the effects and some sounds share one sequence of random numbers, and a
glint that started a frame earlier changed the pitch of later sounds in 57 of the corpus's 82 entries. One entry's sound
(Europe, `cup`, after the podium) still differs and was recorded again: the original never sets the chimney smoke's
counter (`Vfx2Handler_Smoking`, +0x184) when the effect is made, so its first puff depends on what was in that memory,
here older picture data. Measured at 120 Hz
for still points 420 units ahead, projected at 1080p with an assumed 65 degree view, as the distance from an even path
through the two pictures before and after: above 1500 units a second the median went from 1.3 to 0.25 pixels on level 5 and
from 1.7 to 0.33 on level 18, the 95th percentile from 2.9 to 0.6 and from 3.3 to 0.75; at 100 to 600 units a second the
median from 1.5 to 0.34 and from 1.1 to 0.31. What is left is mostly the view matrix's 4.12 steps. `RC_INTERP_LOG=3` logs the
renderer's camera every frame.

**The cars' shadows** (and a boat's foam): the four corners are placed by their exact positions.

**Effects that follow a car** (smoke, sparks, fire, dust, spray, oil, the weapons' effects on a car, the marks over it): the
position they are placed from was cut to whole units while the car was not, so they shook against it. `exactpos::Shift`
moves what such an effect draws by the part that was cut.

**Particles' own offsets** (115 places): stored finer than a world unit and cut by a shift when drawn; `vfx::exact` adds what the
shift cut.

**The rocket, the bouncy bomb and the water balloon in flight**: drawn at shorts; `vfxpace::projectileRest` is what those leave
out of the weapon's own position. The hit tests are as they were. Off an even path, at 120 Hz on level 18: median
0.60 world units before, 0.11 now.

**The countdown and the finishing position over the car**: placed close to the camera, where a world unit is many
pixels; the same place is worked out without the cuts.

**The HUD's slide-in**: the panels slide by fractions of a PS2 pixel (`draw2d::Nudge`, Vulkan's native 2D only) and stand on the
same whole pixels as before when still.

Looked at and left. Already even: the race map's dots, the speedometer's needle, the rain, the aerials, glints, the skinned and
boned things. World-still things at whole units stand still and stay (scenery lights, skid marks, explosions' centres). The view
matrix's 4.12 steps (about 0.3 pixels). Ribbons whose ends are shorts between two runs (sparks' and splashes' streaks: short and
fast). Menu scrolls and the banner (a whole pixel per 59.94 Hz tick, text that a fraction would blur). Still text and panels, split and
scissor edges, the editor's 2D map. OpenGL draws the camera, shadows and effects with the same positions; its 2D and
lines keep whole pixels.

## Track Editor: the panels at the screen's sides in widescreen (2026-12-18)

A user request: as the race HUD does. `AnchorScope::Panel` is a panel of a menu page at a side of the screen: the menus'
settings (HUD and menus, Menu scale), but placed toward its anchor. The resource meter with the piece count and its arrows
(`TEditRenderResourceMeter`, `TEditDEBUGDisplayCursor`) goes to the top left, the curve, slope and special piece buttons
(`TEditRenderEditMenu`) to the top right, each group as one with the original's margin. Left centred: the help bar, the 2D
map, the menu boxes, the name, save and load pages and messages. The far view has no panels and the race test has the race's own
HUD. Looked at: every editor page at 16:9 (USA), the race test and Europe at 21:9, the piece view at 32:9 and 4:3 (the same
picture as before there), OpenGL USA at 21:9 and Europe at 16:9. With
Menu scale below 1.0x the panels shrink as they did, now toward their corners.

## The black line across the opening logos (2026-12-18)

A user report, Vulkan only. The still screens (`BackdropDisplayBMP24`: legal, Acclaim Studios, logo) are two uploads of half
the picture's lines, one above the other, and `Gs2dVk::record`'s blit draws each to its own rectangle of the window. The
rectangle's edges were fractions of a pixel, and the pixels were chosen by a scissor of whole ones and a viewport of the
fractions: where the join fell just under a pixel's centre neither half drew that row, and the black under them showed. At
1280x720, Europe, the join is at row 383; whether there is a line depends on the window's height. The viewport is now the
same whole-pixel rectangle (`hostRect`), so two uploads that meet in the picture meet in the window. Looked for along the join
at 540, 720, 900, 1080, 1440 and 2160 lines in 16:9 and 720 lines in 4:3 and 21:9, USA and Europe: the old build has the line at
USA 540 (row 288), Europe 720 and Europe 2160 (row 1149), the new one nowhere. The legal screen, drawn the same way, has
no line either (looked at with 540 and 720 lines; its join is between two lines of text). Movies and loading pictures are one
upload each and have no join.

## Late and repeated pictures: the game thread's wait and the screen's clock (2026-12-18)

Every level was measured at 1920x1080 with 8 cars at 120 and 240 fps (GeForce RTX 2070 SUPER, a 120 Hz screen). No level is too heavy for
120 fps. What was left came from two waits, not from the levels.

**The wait for a field (`EeEventWait`).** The game thread waited for the next field with a condition variable, which on
Windows comes back 1.0 ms late at the median and up to 2.2 ms. It now waits on a high-resolution timer (at most 0.54 ms late) with an event
beside it, so anything posted still wakes it at once, and yields what the timer leaves. V-Sync off, 240 fps, three
alternated runs each: pictures over 1.5 periods apart went from 5.7 - 6.5% to 0.1% on level 5 and from 8.0 - 10.8% to
4.4 - 5.2% on level 10, with the same processor use. `RC_EXACT_WAIT=0` is the old wait.

**The fields in step with the screen (`PresentPacing::steer`).** With V-Sync on the presents follow the screen, and the
game's fields followed their own clock. The two drift, and while the moment a picture was taken lay where the next one
gets ready, one was shown twice and the next skipped. At 120 fps, runs of 3 minutes, three each: 918 - 1,152 of 20,400
pictures repeated on level 5 and 682 - 1,815 on level 10; now 0 - 5 and 0 - 6. Release 0.4.2 had it too (3.4% over 11.5
minutes). Each field's start in real time now moves by at most 1 in 200 of a field, toward pictures being taken half way into a
field (`PS2X_PRESENT_PHASE`). It acts only with V-Sync on or adaptive, no variable refresh, and the screen's rate within
1.5 in 100 of the fields'; so not at 60 or 240 fps on a 120 Hz screen. The moment that counts is when
the host takes the picture (`notePictureTaken`), after the wait for the card: steering by the start of the present left
repeats for 10 s after the window came back from another screen. The emulated time, the catching up and the slowdown
of a slow frame are untouched. Over 10 minutes the sound had no gap and its queue stayed at 10.0 ms. The picture's age when its
present returns is no greater than before. `PS2X_VSYNC_LOCK=0` turns it off.

`RC_HITCH_LOG=<ms>` (`ps2_hitch_log.h`) was written for what is left at 120 fps: it tells a stage that worked from one
that waited.

### Textures used again (2026-12-19)

The game changes about 17 of its animated textures 20 times a second, and the renderer made a new texture for each: a
driver allocation apiece, 1.3 - 2.4 ms on the window's thread in one picture. That was what was left of the late pictures at
240 fps. Replaced textures are now kept by size (`Gs2dVk::takeTexture`, `giveBackRetired`) and used again once the
frames that may read them are done; one nobody wanted for 600 frames is freed. The frames are counted by the RHI
(`rhi_frame_number`): the presenter starts one for every present, so at 60 fps on a 120 Hz screen the frame slot is always the same
one and cannot be counted by. The uploads go through one buffer a frame slot. V-Sync off, 240 fps, three alternated
runs of 40 s, pictures over 1.5 periods apart: level 10 565 - 603 -> 1 - 2, level 5 7 - 8 -> 4 - 5, level 18 2 - 12 -> 3 - 5 of about 6,800;
99th percentile 7.2 -> 4.5 ms on level 10.

With V-Sync on, loading and the movies take the same time (within 0.1 s) with the lock on and off, and the processor use at 120 fps is the same
with the old wait and the new (0.74 - 0.89 and 0.73 - 0.80 cores).

### The pixel shader in floats (2026-12-19)
`render/gs2d/gs2d.frag`, `GS2D_LEAN`: a filtered texture's four reads, its blend between them, the texture function and
the source's part of the blend are worked out in floats that hold the same integers, where the rules of the GS were
written in integers. A conversion between the two costs a graphics card several additions. Rounding is an addition and
a subtraction of 1.5 * 2^23 (`nearestOf`), marked `precise` so that the compiler keeps it. The filter options
(anisotropic filtering and the others of word 40), unfiltered textures and the shapes that read the picture take the
integer path as before.

Checked: the rounding for every float from 0 to 255 and the shift for every product, against the integer rules. Level
9's change from car to boat (about 60 screens of glow at its heaviest), 120 pictures at 1970 x 1098: byte-identical, 14.2 - 14.7 ->
12.0 - 12.2 ms a picture in three alternated runs (the heaviest 30 -> 27 ms), on an RTX 2070 SUPER. Only a picture with many
layers gains; an ordinary one is held up elsewhere. 25 more pictures, one in 60 of
a race on level 18: byte-identical.

The change itself is the original's (effect 0x1b): up to 31 streaks and three glows for each car changing, stepped every 25 ms and
alive for 80 steps, so the heavy pictures are several cars changing beside the camera. `VfxAddNew`, its handler, its renderer, the
two drawing helpers and `ObjectCarChangeOver` against the recompiled originals on random inputs (`RC_SHADOW_FUZZ`, level 9): 0
mismatches. The car's flag (+0x176) is set as the effect is made, so a second contact in the same pass starts nothing.

## Side by side: the map moved with the cars (2026-12-19)

In the vertical split screen the map moved a little up, down, left and right during a race. `sideBySideMap` placed it by
the box of all the element drew, and `HudBottomLeft` draws the cars' blips too: one that reached past the map's edge made
the box larger and the whole map moved. The PS2's layouts and the horizontal split scale about a fixed point, so there
it never moved. The map's own rectangle now places it (`AnchorScope::placeBy`), the mirrored map's and level 0x61's
included. The place it rests at is unchanged.

`RC_HUD_PLACE=1` prints a line each time a HUD element's place changes. Races at 60 fps, after the panels are in:

| | places the map took | range across, down (PS2 pixels) |
|---|---|---|
| side by side, level 5, before | 628 | 3.1, 4.2 |
| side by side, level 14, before | 628 | 8.1, 4.2 |
| side by side, after (both levels; OpenGL; Europe) | 1 | 0, 0 |
| one above the other, before and after | 1 | 0, 0 |

The other elements kept one place in all these runs, also player 1's mirrored panel and speed: the panel's width is its
position sign's, which is always drawn, and the speed's digits and the weapon's pictures are one size each.

## One countdown, in the middle, for both players (2026-12-19)

In both split screens 3-2-1-GO is now one picture on the middle line of the whole screen, from its first frame. It
replaces the two copies side by side of "0.5 stage 1, items 7 and 8". This is ours on purpose, not the original's. The
original's code draws it once, through player 2's camera, but starts it from the split screen's camera copy
(`visFxVarG` +0x110, +0xdc), which is player 1's. One above the other it therefore came in from the right and drifted to the
middle (read from the code, and seen in our builds before this change; not watched on the original).

- **The start** (`VfxRenderer_ReadySteadyGo`): the handler's own place, a quarter of the view direction ahead, 250 units up and
  6 more a run, but taken from the camera the picture is drawn through, as it is at that frame.
- **Side by side** (`split::WholeScreen`, `toWholeScreen` in visfx.cpp): drawn once, in player 2's pass, so after player 1's
  half is complete, with the whole screen's scissor. Its half's projection is scaled by `zoom()` and centred 160 pixels to the
  side. The quads' corners are moved in the camera's space, at their own depth, so that they land where player 2's
  projection one above the other puts them. Nothing else's projection changes. An extra flush with another camera was
  ruled out: a polygon channel has two packet buffers and one flush a frame.
- The polygon state is sent again before and after it (`RdrZedsWriteOff`), so that neither it nor the next effect keeps
  the other's scissor when their texture is the same.
- With the originals compared (`rc::realtime()` off) it starts as the PS2's. One player is unchanged.

`RC_VFX_TRACE=countdown` prints where each picture lands. Over the whole countdown (level 14, 372 pictures) its centre stays within 0.1
PS2 pixels of the middle in both layouts, at 4:3, 16:9 and 21:9, 60 and 120 fps, on Vulkan and OpenGL, in both versions, and
its height and width match between the layouts within 0.07. With `RC_WHOLE_PIXELS=1` it steps by whole units as before, up
to 3.6 pixels to the left.

Side by side, some of the race's sounds differ from before. Each sparkle takes a random number when drawn, some sounds
draw from the same numbers, and the sparkles used to be drawn twice. With the second copy's numbers taken all the same, the
corpus's sound is the old recording's; the race itself is the same either way. One above the other nothing but the
picture changes.

Open, for after 0.5: Europe's picture is about 6% flatter than the USA's, because the projection uses the same 0.47 aspect constant
for its 256 lines as for 240 (the user's decision: not in 0.5).

## The reader's helper threads sleep when they have nothing to do (2026-12-19)

The three `rc-shape` threads classify the track's triangles ahead of the reader ("Workers for the track's triangles"). With the
3D drawn on the graphics card (`RC_DRAW3D=gpu`, the default) the track programs' runs go there, so there was no task for
them. They were still woken for every kick and spun until its end. Now a kick's plan has tasks only if one of the three
track programs (TRdr, Env, TERdr) runs on the processor (`Vif1Reader::m_planTasks`). Without tasks the plan is the stream's
decoding alone, still beside the runs on `rc-plan`: no shadow of VU memory, no predicted constants, no workers.

Before / after, level races with 8 cars, three alternated runs each (middle one; cores of processor time for the whole game):

| | pictures a second | late | reader, ms | cores |
|---|---|---|---|---|
| level 18, one player, 120 fps, V-Sync | 120.0 / 120.0 | 0 / 0 | 1.77 / 1.71 | 0.90 / 0.84 |
| level 5, one player, 120 fps, V-Sync | 120.0 / 120.0 | 0 / 0 | 1.36 / 1.36 | 0.69 / 0.76 |
| level 18, top and bottom, 240 fps | 239.6 / 239.7 | 16 / 12 | 3.11 / 3.00 | 3.29 / 2.52 |
| level 18, side by side, 240 fps | 239.6 / 239.6 | 14 / 13 | 3.03 / 2.91 | 3.16 / 2.40 |
| level 5, top and bottom, 240 fps | 239.7 / 239.7 | 13 / 10 | 2.52 / 2.23 | 2.53 / 2.10 |
| level 5, side by side, 240 fps | 239.8 / 239.8 | 9 / 8 | 2.20 / 2.14 | 2.35 / 2.05 |

So the gain is processor time in split screen, about a quarter on level 18. One player at 120 is the same within the
runs' spread. With `RC_DRAW3D=records` (level 18, 120 fps, V-Sync) the threads work as before: about 0.55 cores, the
reader 4.5 ms a picture, no new late pictures.

After 0.5: with both views of level 14 drawn, about 1.5 of the reader's 3.7 ms a picture go into the program runs
themselves ("references" in the log's stages line), 1.1 to 1.4 of it into the track's (`TRdr_VUShapeProg`), although the
graphics card does their triangles. It is a cost per run, so fewer triangles do not help. No contained change was found;
taking over several runs at once would be one.

## Crash reports (2026-12-19)

When the game crashes on Windows it writes `crash-<date>-<time>.txt` beside its log: version and commit, USA or Europe,
Windows, the renderer, graphics card and driver, the main settings, the exception with its address, the crashed thread's
stack as program + offset, what the game was doing (menus, race, Track Editor; level, race type, players; the memory card's
last state), the registers and the log's last 60 lines. Nothing is sent. The user's name is taken out of paths
(`platform/crash_text.h`: the folder after `\Users\`, and any folder called like the profile's).

- **Who writes it** (`platform/crash_report.cpp`): a thread made at start that sleeps until then, so it has a whole stack.
  It uses static buffers and system calls only: no heap, no C runtime streams, no loader functions (a module's name comes
  from the system's list of mapped files). The crashed thread wakes it and waits, for 10 seconds at most. Memory that may be
  damaged is read with `ReadProcessMemory`. Of a long stack it writes the first 40 and the last 24 frames, so the end of a stack
  overflow shows where it began. Every line is written out at once, so a report that fails half way keeps its start.
- **How it hears of a crash.** Four ways, and all pass the crash on, so Windows reports it and the exit status stays:
  the last-resort filter (after the C runtime's own); `SIGABRT`, for `abort()` and `std::terminate`; a vectored handler for
  the damaged-heap status only, which never reaches the filter; and the game's fibers.
- **The fibers.** The recompiled and decompiled game runs on fibers of `third_party/ico_platform`. Their stacks end at
  `fiber_main`, so Windows finds no last-resort filter there and ends the process. `fiber_main` now has an exception
  handler of its own that only looks. A stack overflow there ran into a no-access page, where Windows cannot even start a
  handler; a guard page 32 KB above it makes it an ordinary stack overflow. Other threads get the same 32 KB
  (`SetThreadStackGuarantee`, from a thread-start callback).
- **What it cannot see** (a fast-fail, the process ended from outside) the launcher reports itself, from the exit
  status and the log's end. The launcher's message names the report. It now also appears after an `abort()`, which ends
  with status 3 and was silent before.
- **From offsets to functions**: `python tools/crash_lookup.py <report> <unstripped program>`. `tools/release/build.ps1` keeps
  the unstripped programs of each package in `dist/symbols-<version>/`, outside the package. The report's "stamp" is the
  program's link time, and the script warns when the two differ.
- `RC_CRASH_TEST` crashes on purpose (docs/TESTING.md). Tried: a bad write and a bad call, a stack overflow, `abort()`,
  `std::terminate` and a damaged heap on the game's thread; most of them on the reader's and the window's too; OpenGL; both
  versions. Each left its report, and the exit status was Windows' own (0xC0000005, 0xC00000FD, 0xC0000374, or 3).

## Track Editor: the two-player car pages (2026-12-19)

Track Editor > Play Track > Multiplayer Race opens "Player 1 / Player 2, select a vehicle". With Split screen: Vertical the
car list was empty, the box torn in two and the hint bar moved right; with Horizontal and a HUD scale below 100% the list
had a gap in its middle. Releases up to 0.4.2 have it too.

- **Cause.** The editor sets the split-screen byte (`mainVarG+0x368`) when Multiplayer Race is chosen, before its car pages,
  and its status is not 0, so the 2D code took the two pages for a race's two halves and laid them out as such.
- **Fix.** `split::inTrackEditor()` (the running mode, `mainVarG+8`, is 2): `raceSideBySide()` and `rc_widescreen.cpp`'s
  `splitScreen()` are false there. The race that follows runs in mode 3, so its own layout is as before.
- Checked by picture: the pages (Vertical at 16:10 and 4:3, Horizontal at 16:10, HUD scale 75%), then the race, its pause
  menu, its results and the way back into the editor, in both splits.

## Track Editor: the view after a side-by-side race (2026-12-19)

After a two-player race drawn side by side on a custom track, the editor drew its grid in a strip in the middle only and
everything smaller. Releases up to 0.4.2 have it too.

- **Cause.** The editor never sets up its camera (`rdrCameraG`): it draws with the one the last race or menu left. Side by
  side that is a half's, with a half's projection and side planes.
- **Fix.** `Rdr_SetupCamera` notes whether the camera was a half's (`split::noteCamera`). `MainTrackEdInit` sets it up again
  at its own angle when it was. It goes by the camera, not by the Split screen setting, which can change in the pause menu.
  In every other case nothing is called.
- Checked by picture, USA and Europe, 16:10 and 4:3: the view is the one after a Horizontal race. Opened from the front end
  and after a one-player race (USA) the view is as before the fix. A second two-player race works, and so does quitting a
  race after changing the setting.

## Resolution, screen modes and the mouse pointer (2026-12-25)

Issue 3 on GitHub: the mouse pointer stays on the screen, and there is no choice of resolution, the PS2's included.

- **Resolution** (Display; settings key `resolution`, `RC_RESOLUTION`): Auto (the window's, as before), 2160p to 480p, or
  Original PS2: the television picture, 640 x 480 (both fields' lines of the 240 drawn), 640 x 512 in Europe. The picture is
  drawn at it in every screen mode, on both renderers: `ps2_host_display::renderRequest` scales the window's size by it.
  Smaller than the window it is scaled up (bilinear, with FXAA when that is on: `present_native.frag` mode 4); larger, it
  goes through the supersampling resolve. Lines count over the whole window's height, so 1080p on a 1080 monitor is still
  one to one.
- **Screen mode** (settings key `fullscreen`, 0, 1, 2; 1 is what it always was): a window takes the resolution's size, at
  most the desktop's; borderless leaves the monitor alone; exclusive sets the monitor to the resolution (`pickMonitorMode`:
  in the desktop's shape, or 640 x 480 for the PS2's), or is borderless where the monitor has no such mode: a 16:9 monitor
  often has 720 x 480 only at 480 lines, which showed bars. SDL and
  GLFW give the monitor its own mode back when the game loses the focus and at its end. A change waits a second in
  exclusive, so stepping through the menu does not switch the monitor at every step. F11 goes between the window and the
  fullscreen mode set.
- **The pointer** is hidden after two seconds at rest while the game has the keyboard, and back with the first motion or
  click (`restCursor`; the raylib loop has the same).
- Checked by picture and log: every resolution on both renderers in a window, stepping through them in the menu, USA, and
  the PS2's in Europe. The black rain of the same issue was not reproduced: Vulkan and OpenGL, both blends, fake devices.

## Europe's picture shape (2026-12-26)

Everything in the Europe version was 6% shorter than in USA's: the PAL picture has 256 lines where the NTSC one has 240, shown
in the same height, and the game's 3D aspect constant (0.47) and its 2D drawings were not changed for it.

- **3D.** `pictureTall()` (`rc_decomp.h`, 256/240 in Europe, 1 in USA) multiplies the y projection scale in
  `Rdr_SetupCamera` and in the alpha camera (`shape.cpp`). As much of the world is seen as in USA; the culling keeps Europe's
  slightly taller cone.
- **2D.** The anchor scopes (`rc_widescreen.cpp`) make the HUD and the menus taller by the same factor, toward the edge or
  centre they are anchored to, as the HUD and menu scales do; the menus' scissors follow.
- **Startup screens and movies.** Their 240 lines lie 8 lines down in the 256: the window crops the empty lines
  (`setKeepFourThree`'s bars), so they fill the 4:3 picture as in USA.
  Both versions: the 4:3 picture now ends with the game's first own picture (`pictureSwapped`), not when the movie is stopped;
  its last picture was stretched to the window for a moment.
- `RC_EU_SHAPE=0` gives the game's own shape.
- The reference corpus for Europe was recorded again (all 41 entries): only the picture lists and native 2D positions changed.

## More than two players, stage 1 (2027-01-01)

`MULTIPLAYER_DESIGN.md`, stage 1: the game's pairs of everything widened, with nothing changed for one and two players.
`decomp/rc_players.h` is the one place that knows where a player's or a view's state is.

- **Players** (0 to 7) and **views** (0 to 3, the pictures on this PC) are separate things: online, a player need not have a
  view here. The first two of each stay in the game's own tables; the rest are in the extension block (`rc_cars.h`) or native.
- `_sObject.playerType`: 0, 1 and 2 (the computer) as before; players 3 to 8 are 0x12 to 0x17, so that no `== 2` test takes
  one for a computer car. Write `players::isHuman(type)`, never `type < 2`, and `players::soundFlags(type, base)`, never
  `type + base`: the type's low bit chose the listening camera.
- **Pads.** `kPadPorts` is 4. Ports 3 and 4 do not go through libpad; `InputHandler` takes the same frame's snapshot from
  `ps2_input_bindings::pad`. They take gamepads only while `setPlayers` says the race has such players, so a third gamepad
  still drives the menus otherwise. Players 3 and up use player 1's button layout and vibration setting until they have their own.
- `RC_BOOT_PLAYERS=3|4` (with `RC_BOOT_SPLIT`) starts such a race.
- **Still for two** (stage 2): the drawing of pictures 3 and 4, the HUD's state per picture, the engine and ambient sounds' two
  listeners, the missing-pad and pause menus, car choice.

Checked: the quick corpus unchanged in both versions (races, pictures, sound, cards); a level 11 race with three and with four
people and six cars, each person on their own recorded pad, where players 3 and 4 drive, pick up weapons and get their controller
effects, and the race repeats exactly. Not checked: real third and fourth gamepads.

## Three and four players, stage 2 (2027-01-01)

`MULTIPLAYER_DESIGN.md`, stage 2: split screen for 3 and 4 people, from the menu to the results. One and two players are unchanged.

- **The pictures** (`rc_split.h`). With more than two views each has a quarter of the screen, drawn as the single player's picture at
  half size (`zoom`, `quarterPlace`, `windowOf`), whatever the Horizontal / Vertical setting says. The cameras are the single
  player's too, not a half's.
- **Buffers.** Each view has two polygon channels; those of views 3 and 4 are in the extension block (`kExtraChannels`). OpenGL sends
  packets that are read after they are written, so its rings are twice as long with quarters. On Vulkan everything is copied as it
  is added: the rings stay as they were, the skin ring is a quarter and the Track Editor's nearly nothing (on other tracks), or the
  level's memory does not hold them. `draw3d::nativeRace()` answers that at a level's load, where `native()` is still false
  as there is no frame yet. `RC_HEAP_CHECK=1` prints "FULL" when an allocation fails.
- **The HUD.** A quarter has the single player's panels through `AnchorScope::toQuarter`. The left-hand pictures have theirs at the
  screen's left edge (`toLeft`, `leftBy`), moved by a fixed amount and not by what was drawn, so that changing digits do not move
  them. The one map is drawn after the last view: it marks the depth, which hides what is drawn there later. With 3 players it is in the
  free quarter. The countdown is drawn once, in the middle.
- **Menus** (`rc_enhance_menu.cpp`). Multiplayer Race opens Local (2, 3, 4 players) and Online ("Not ready yet": not for a release). 3
  and 4 players need a gamepad for each but one (who has the keyboard is under "Who plays with what" below). The game clears a
  menu's row as it closes, so the Local page's is kept in `g.localSelection`.
- **Cars** (`front_menu.cpp`, `carchoice`). Players 3 and 4 use player 2's car menu in turn, Back goes to the player before.
  `players::setMenuPad` puts a player's pad in place of pad 1 or 2 for the menus, which read only those; the presses are worked
  out on the replaced pad's buffer, as a copy of the player's own would repeat one press for ever.
- **Pause and results.** Start pauses for anyone, and the menu then answers to that player's pad. The results mark players 3 (orange) and 4
  (violet) and are player 1's to go through; anyone skips the fly-by. An unplugged gamepad pauses as before.
- **Sounds.** A sound takes the nearest of all the views; ambient ones play once.

### Who plays with what (2027-01-01)

User, after playing with four devices: hard to tell who is who, and everyone moved the menus.

- **Seats** (`ps2_host_input.cpp` `resolveSeats`). With two or more people each player on Auto has one device, kept from the
  menus through the race: player 1 the one pressed last when the number of players was chosen (`takeSeats`), the others the gamepads left
  in order, and the first without one the keyboard, with player 1's keys. What is over is player 1's. A device chosen in PC Controls goes first.
  A seat's gamepad that is unplugged is waited for. Two players now need one gamepad, not two.
- **Menus** (`setMenuOwner`). After the Local page only player 1 is read, but each car menu only its own player; a pause menu still
  belongs to who paused. Up to the Local page every device works.
- **Shown**: the list at the bottom right of those menus (`DisplaySeats`, the one whose turn it is brighter), "P1" to "P4" in the players' colours
  beside each picture's position number, with the device's name next to it during the countdown (`HudPlayerTag`). In quarters the tag is drawn at full size
  (`AnchorScope::fullSize`).
- **Light bars**: once a car is highlighted or chosen, its player's controller has its colour (the second paint's if an earlier player has that car).

- **Found on the way.** A pause menu of player 1 also answered player 2; players 3 and 4's Start could pause and go on again in one press (the
  pad that steps in now brings along what it holds, `input.cpp`). The HUD scale went toward edges that the window does not show (USA's
  was 8 lines too high), so a small HUD was cut off at the top, slightly in single player and badly in quarters: now toward the visible edges;
  at 100% nothing moves.

Checked: the quick corpus unchanged in both versions; the whole way from the menus into a 4-player race on four devices (keyboard and three virtual
gamepads) in both versions; Back between the players; pausing, going on, restarting, quitting; the results; a gamepad unplugged; 3 players; level 14
with 4 players on OpenGL. Not checked: real third and fourth gamepads, the sound of four listeners by ear, Europe and 3 players on OpenGL.

Speed with 4 players and 8 cars, 1920x1080, RTX 2070 SUPER, at the 240 setting, pictures a second over the first 40 s: level 5 176 - 248, level 6 158 - 206,
level 18 145 - 193, level 14 mostly 120 with about 10 s between 80 and 250. At the 120 setting level 14 holds 120 but for one second at 112.

## Split screen finished, stage 3 (2027-01-01)

`MULTIPLAYER_DESIGN.md`, stage 3. What happens in a race is unchanged; the map's dots are not, in single player too (the corpus's pictures were
recorded again after the races had passed against the old recordings).

### Four paints a car

The disc has two paints a car. The third and fourth car of a kind have their own now (`rc_paints.cpp`), a fifth has the second's again.

- **How.** Nearly all textures of the cars have a palette, so a paint is new palettes over the same pixels. `GfxTex_ManageTexture`
  hands each palette to `remember` (the game frees them after the load). A model is one piece of memory, so `copyOf` copies it, moves its addresses
  and puts the new textures' TEX0 in the places its fix-up list names. Both renderers see an ordinary model.
- **Which colours.** `kPaint`: per car, for each paint, the source (the disc's first or second) and up to four changes: a range of hue, saturation
  and value, and what it becomes. Lamps, tyres, glass, faces and wood are outside the ranges. Chosen on pictures of all 19 cars and 19 boats.
- **When.** Made as the race creates its cars (`paints::model`), freed in `ObjectDeleteAll`; the palettes stay in texture memory until another level's
  load. Out of memory, the car has the disc's paint.
- The same number gives the light bar and the map's dot their colour (`padfx::colourOf`). `RC_BOOT_CARTYPES=4,4,4,4` chooses a test race's cars.

### The map, names, the race's order

- **Map** (`HudBottomLeft`). The computer's cars are dots in their paint's bright colour; in split screen people are bigger badges in the player's colour with
  the player's number (`mapBadge`). What is drawn first is on top, so the number comes before its badge and people before the computer.
- **Names** (`HudCarNames`): "P2" above every other person's car, never one's own, nor a car behind or between the camera and one's own. Drawn with the
  car's depth (`draw2d::TextStyle`), so what hides the car hides the name. `AnchorScope::Point` puts a text at a place of the scene. Display > Names above cars
  (`player_names`, on).
- **3 players** (`HudRaceOrder`): the race's order at the left of the free quarter, the map at its right.

### Track Editor, controls

- **Play Track** has 2, 3 and 4 Player Race (`editorRaces`; the 3 and 4 rows are copies of the game's two-player one with tags of their own). The cars are chosen as in
  the front end: player 2's page serves 3 and 4, each with their own controller, Back goes to the player before (`tedit_mainmenu.cpp`). A built track has
  no drawn map, as before: only the markers show.
- **PC Controls** pages for players 3 and 4, `p3_` and `p4_` in settings.ini, `PS2X_PAD3_DEVICE` and `PS2X_PAD4_DEVICE`. On the keyboard both start with
  player 2's keys.

Checked: every race of the corpus unchanged in both versions before its pictures were recorded again; the whole way through the Track Editor into a
4-player race in both versions, Back between the players; the control pages; 2, 3 and 4 players with names, markers and the order; 4 players on
OpenGL; a race restarted on a level where cars turn into boats.

**Open: one crash not explained.** One test race of four Yella boats on level 17 (USA, Vulkan) crashed as the race began, and its report was lost before it
was read. 111 more starts of the same and its neighbours did not repeat it. One weak spot found by reading was closed (`HudCarNames` with a camera that
is not set yet), without proof that it was the cause. Look here first if a report shows a crash at a race's start.

## One game file in the package (2027-01-02)

Stage 3 of ONE_VERSION_DESIGN.md: the package holds `rc-launcher.exe` and one `rc_revenge_pro.exe` (16 MB zipped, 29 MB for v0.5.1).

- The launcher starts that program with the executable of the disc set up last. `launcher.ini`, `--version usa|eu`, `--choose-disc` and each
  disc's folder for saves and logs are as before. `rc_revenge_pro.exe` started with no arguments hands over to the launcher without naming a
  version, so it also plays the last disc.
- Unzipped over an older release, the old `rc_revenge_pro_usa.exe` and `_eu.exe` stay beside it, unused; started by hand they still hand over to the launcher.
- `tools\release\build.ps1` has no `-Versions` any more; its game build folder is `build-release-win-game`.
- **Checks**, with a package built from nothing and a player's empty profile plus one card of each disc: set up from the USA image and
  from Europe's, and the program started on its own, each to the main menu and closed normally. `setup.ps1` with the Europe disc in a fresh clone.
  Not run: `setup.ps1` with the USA disc since stage 2, the Linux scripts, the offline oracle.

## One way for both discs (2027-01-02)

Stage 2 of ONE_VERSION_DESIGN.md: the Europe build is gone. `RC_VERSION_EU`, `RC_VERSION_VARIANT`, CMake's `RC_VERSION`, `config_eu.toml`,
`functions_eu.csv` and the tools that made them are taken out; every place they chose between now has USA's side. The release scripts build the
game once and, until stage 3, put it in the package under both names the launcher looks for.

- **Building needs the USA disc.** `tools/setup` with a Europe disc only extracts it. Playing needs either disc.
- **Language:** `Game Options > Language`, in the front end below Graphics and in the pause menu (settings.ini `language`, `RC_LANGUAGE`). `auto`,
  the value until one is chosen, is Windows' language if it is one of the four, else English. `RcApplyLanguage` (front.cpp) puts it into `mainClassG` at
  start and wherever the USA game set English. Europe's language page is not shown. The game's own language cheat changes the setting too. Texts this port added, and a few of the
  game's own ("Lap", "Best lap"), are English only.
- **A damaged save:** saving over one asked "Save Game?" in the USA game, as if there were none, and was refused in Europe's. Now it asks "Overwrite
  existing data?" with No chosen (`askOverwrite`, loadsave_process.cpp). Checked on both discs with a save with one byte changed: No leaves the
  file as it was, Yes writes a good one.
- **The corpus:** both discs have the same input. The card and menu inputs have one press more for the new row, and `menus` goes through the four languages.
- **Checks:** USA disc, all 41 entries against the recordings from before, pictures included: 37 the same; the other four are the card and menu entries,
  which show the new row (recorded again). Europe disc with USA's results: the same differences as in stage 1 (below), and the save folder's name. Its 41
  entries were recorded anew with this build, each twice the same.

## The Europe disc in the USA program (2027-01-02)

Stage 1 of ONE_VERSION_DESIGN.md. The USA build also plays SLES_500.77: `tools\play.ps1 -Version eu`.

- **How:** `loadELF` gives the file's bytes to a transform (`ps2_game_overrides::setElfTransform`, game_overrides.h) before it reads them.
  `decomp/rc_disc.cpp` makes a file in the USA layout from Europe's: 4 runs of data copied to their USA places, then 1,936 words that still differ (1,931
  addresses, 5 values). The code is left out: nothing runs it. The table, `decomp/rc_disc_table.inc`, is made by `tools/disc_table.py`, which also checks that the
  result is the USA executable's data byte for byte. The exception is the card names (`revolt2*Id`), which stay Europe's `BESLES-50077`, so a
  Europe player's saves and tracks are found.
- `rc::disc::europe()` says which disc it is: the image's name, the crash report. A crash before the executable is loaded goes by the command line.
- **Check:** `corpus.py run ... --version eu --like usa --build build-decomp` plays the Europe disc with USA's input against USA's results. Of 41 entries
  34 were the same in race, films and sound samples. The other 7 come from the level files:
  - editor-race: the same finishing times; the hash holds the cars' addresses, which that level file places elsewhere (it is the value the Europe build recorded).
  - levels 5, 11, 17, 20, 23 and drive-split (level 11): the same race, small differences in the sound. These tracks' models are packed differently on the Europe
    disc (see the design's table); that the sound follows from that is likely, not proven.
- Pictures: levels 4, the editor and the card entries the same draw for draw; level 9 and the six repacked levels are not, and the six draw 0.2 to 2% less. Levels 5, 8 and 11
  looked at side by side for the first 16 s of a race: nothing missing. In the menus the one lasting difference is a text: Europe's disc says "Surround", USA's "Dolby Surround".
- Saves made by the Europe build load and are written over under their own name.

## One game, whichever disc (2027-01-03)

- **The region is no longer shown**: the window is called "RC Revenge Pro: Re-Amped", and the launcher speaks of "the disc image". The disc's code is only where it helps:
  the launcher's check of an image, its log and the crash report. `tools\play.ps1` takes the disc that is set up. Each disc keeps its own folder of saves.
- **A USA and a Europe disc race each other online**: the check for the same region is gone. Both copies compared every tick, two people driving, 7,500 to 11,100 ticks a track: tracks 1 to
  24, and the six repacked ones (5, 8, 11, 17, 20, 23) in reverse too. Every car's place the same on both. Mirror, and the other tracks in reverse, were not run.
- **Sounds of people on another PC** (found by the user): the pickup sound, the lock-on tone, the last lap's sound and music have no position, so every PC played them
  for everybody. `players::isHere` asks whether the person plays on this PC. The music after the race also goes by who won here.
