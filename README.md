# RC Revenge Pro: Re-Amped

A native decompilation PC port of the PlayStation 2 game *RC Revenge Pro* (2000). It runs on Windows and Linux (x86-64) as an
ordinary program built from C++ source. The USA (SLUS-20153, NTSC) and Europe (SLES-50077, PAL) releases are both
supported.

> **Project direction (November 2026).** This repository now has two lines of work:
> - **`main`: the enhanced recomp.** The goal is to play the game well on a modern PC: high frame rates and
>   resolutions, widescreen, efficient performance, new features and removed limits. Exact PS2 accuracy is no longer
>   a requirement here. Bugs are fixed as they appear, and the verification tools below are kept but no longer gate
>   changes. The decompiled native code and the native Vulkan renderer are kept and built on.
> - **`decomp-exact`: the accuracy-first decompilation**, frozen at tag `decomp-exact-2026-11-22`. Every native
>   function is behaviour-matching and oracle-checked, with an exact native Vulkan renderer (P1, P2 through batch 6).
>   It is the base for anyone who wants to continue towards a fully native, PS2-free PC port.
>
> The description below was written for the decompilation and still applies to the code both lines share.

## Enhanced recomp: playing with the enhancements (`main`)

Run `tools/play.sh` (on a hybrid-graphics laptop it uses the discrete NVIDIA GPU) and set things up in the game's own
menus. The screen settings are in **Game Options > Display** (the game's Screen Adjust, which moved the picture on a
TV, replaced; "Affichage", "Anzeige", "Pantalla" in the other languages; the settings themselves are in English), the
controls in **Game Options > Controls** (below). In a race, the pause menu keeps the race's own items (Resume,
Restart, Quit or Quit Championship, Show Track Directions) and has one **Game Options** item mirroring the front
end's: **Audio Setup** (the music and effects volume bars, applied at once, and Audio latency: Low keeps about 21 ms of sound
buffered instead of 43, also in the front end's Audio options), **Display**, **Controls** (vibration,
Player 1/2 PC Controls) and **Debug Menus**. Not in the pause version: Game Setup (laps, weapons, number of cars: set
before a race), Sound Mode (applied by the front end only), the controller layouts ("Define Player n Controls", pages
of the front end), Load/Save Game, Load Track and Credits. Changes apply at once, mid-race too, and are saved to `~/.config/rc-revenge-pro/settings.ini`:

| Setting | Choices | What it does |
|---|---|---|
| Aspect ratio | 4:3, 16:9, 16:10, 21:9 | Hor+ widescreen: the 3D view widens, nothing is stretched |
| HUD and menus | Corrected, Stretched | In widescreen: HUD pinned to the screen's corners and menus kept in shape (pillarboxed), or the original layout stretched |
| Screen mode | Window, Fullscreen | Fullscreen on the current monitor (F11 toggles too); on Windows borderless (no display mode switch, so the monitor does not re-sync) |
| Graphics... > Anti-aliasing | Off, FXAA, 2x, 4x | The game is drawn at the size of its picture in the window or on the monitor (inside the black bars, recomputed when the window, fullscreen, monitor or aspect ratio changes). FXAA smooths edges after drawing (cheap); 2x and 4x draw at 1.41 and 2 times that size per axis and filter down (sharper edges and textures, more GPU time: 4x is four times the pixels). Saved as `antialias` (off, fxaa, 2x, 4x) |
| Graphics... > Text and HUD filter | Original, Sharp, Nearest | How text, the HUD and the menus are filtered: the game's (soft), sharp bilinear (crisp at any window size, edges one pixel soft) or nearest (blocky). Saved as `hud_filter` (original, sharp, nearest) |
| Graphics... > Texture filter | Original, Nearest, Anisotropic 2x to 16x | The 3D world's textures: the game's bilinear, nearest, or anisotropic filtering (2 to 16 samples per pixel spread over its footprint in the texture) for ground, walls and floors seen at a distance or at a grazing angle; 16x is costly at 4K with 4x anti-aliasing. Saved as `texture_filter` (original, nearest, aniso2, aniso4, aniso8, aniso16) |
| Frame rate | 60, 90, 120, 144, 165, 240 | Races run up to this rate (match your screen), and with Smooth motion on the menus too; game speed and timing unchanged (the game's logic keeps its 60 Hz ticks, 50 in Europe; the extra pictures are drawn between them). Saved as `race_fps` |
| Smooth motion | On, Off | Cars, wheels and camera drawn between the game's 50 Hz physics steps: even motion at any frame rate (also at 60). In the menus (above 60/50 Hz): the fly-by camera, the turntable and podium cars and the animated scenery drawn between the menus' 60 Hz ticks (the 2D menus themselves step at 60, as on the PS2). Off: the menus keep the original rate |
| V-Sync | Off, On, Adaptive | The window's swap interval. Adaptive (late frames tear instead of waiting) needs `GLX_EXT_swap_control_tear` from the X server; under XWayland with PRIME offload it is not offered, so it acts as On |
| Variable refresh | Off, On | For a VRR (FreeSync/G-SYNC/Adaptive Sync) screen: each new picture is shown when it is ready, races (and with Smooth motion the menus) capped 3 below the screen's rate (141 on 144 Hz); with Smooth motion off the menus show at the game's 50/60 Hz without judder. The desktop must allow VRR for the window (KDE: Display Configuration, Adaptive sync "Always", or fullscreen with "Automatic") |
| HUD scale | 1.0x to 0.5x | The race HUD smaller, each part shrunk toward its own corner or edge (position and laps top right, speedometer bottom right, map bottom left, the weapon and the wrong-way sign toward the edge nearest them; in split screen toward its own half's corners). For big high-resolution screens. Saved as `hud_scale` (100 to 50) |
| Menu scale | 1.0x to 0.5x | The menus smaller (front end, pause menu, results), toward the screen's centre, their key hints toward the bottom. Saved as `menu_scale` |
| Button prompts | PS2, Match controls, Off | The button pictures and button names in the menus (the key hints "Back", "Select", the controller layout pages' "R1 button" and "left analog stick", the Track Editor help's "L2 button" and "START menu"): the PS2's; what the control is bound to on the device you used last (a PlayStation-style gamepad keeps the PS2 shapes and L1/R2 names, other gamepads show A/B/X/Y in their colours or RB, LT, Start, the keyboard the key's name; the arrows and the stick wording stay while they are on the d-pad and sticks or the arrow keys; player 2's bindings on player 2's layout page and in the race's pause menu when player 2 paused); or Off: no key-hint line, and the buttons named by place in each language ("bottom button", "right trigger button", "the pause menu"). Saved as `button_prompts` (ps2, match, off) |
| Split screen | Horizontal, Vertical | Two-player races: player 1 above player 2 (the PS2's), or player 1 on the left half and player 2 on the right. Side by side, each half's view is zoomed out a little (its horizontal view narrower and its vertical view taller by the same factor, about 0.7 in 4:3 and 0.8 in 16:9; nothing stretched), each player's position, laps and speed at the screen's outer edge (player 1's HUD mirrored), the weapons at the inner edges and the map at the bottom of the line between the halves. Changes apply mid-race too. Saved as `split` (horizontal, vertical); `RC_SPLIT` overrides it |
| Loading screens | Original, 2 seconds | How long a loading movie stays on screen: as short as the load (often a few frames), or at least 2 seconds (the default; a longer load is not slowed). Saved as `loading_screens` (original, 2s); `RC_LOADING_SCREENS` overrides it. The intro, splash screens and movies are always shown at 4:3 with black bars, whatever the aspect ratio |

**No black border**: the PS2 game leaves a 3-pixel edge round its picture unpainted (a TV's overscan hid it; a
monitor shows a black frame). The 3D view is shrunk by 2.5% about the screen's centre so the whole camera view lands
inside that edge, and the window shows the picture with the edge cropped: the screen is filled and nothing of the 3D
view is lost (the 2D overlay, HUD and menus, comes out 2.5% larger). `RC_OVERSCAN=0` shows the PS2's picture with its
border; `RC_FULL_FRAME=1` instead draws the 3D over the whole frame, which shows geometry the game squashes into the
first lines (the reason for the border).

**Cars in a race**: the game's own **Game Options > Game Setup** page sets the number of cars, "Single race Number of
Cars" (2 to 8, as on the PS2) and "Multi-player Number of Cars" (the PS2's 2 to 6, now up to 8). Track Editor races
follow the same two counts. The counts stay on the memory card as before as long as they are within the PS2's ranges;
once a two-player count above 6 is chosen, both are kept in the settings file (`cars_single`, `cars_multi`; 0 means the
memory card's) and the memory card gets 6, so a save stays usable on a PS2. `RC_CARS_SINGLE=<2..8>` and
`RC_CARS_MULTI=<2..8>` override them for one run. Details: NOTES.md "Car limits".

Game Options (and the pause menu's Game Options) also shows the developers' **Debug Menus**, left hidden on the disc. Apart from Mirror
Mode (the game's normal mirrored tracks), its items are not connected to anything in the released game.

All settings work in both versions. In Europe (PAL, 50 Hz video) the menus' logic keeps its 50 Hz ticks (shown at
the chosen rate with Smooth motion, else at 50) and races run at the chosen rate; the physics step is the same 20 ms in
both, so game speed is unchanged.

**Controls**: each player is a virtual DualShock 2 read from the keyboard and/or a gamepad. In **Game Options >
Controls** (the game's own Controller configuration page, which keeps its button layouts and vibration settings) the
items **Player 1 PC Controls...** and **Player 2 PC Controls...** were added; in a race, **Pause Menu > Game Options >
Controls** leads to the same pages. Each has the player's device (Auto, Keyboard, Gamepad 1-4, Keyboard + Gamepad 1/2, None, with the
connected gamepads' names; gamepads that are not connected are marked and skipped), **Buttons...** and **D-pad and
sticks...** pages, and Reset to defaults. **Auto** (the default for both players): player 1 reads the keyboard and every
connected gamepad player 2 does not use (all of them drive; rumble goes to the one used last), player 2 the next
gamepad connected after player 1's (kept while it stays connected; with one gamepad, player 2 has none). A chosen
gamepad that is not connected (at start, or unplugged) counts as Auto until it is back (logged as `[controls]`). **Race
controls and menu controls are separate** (2026-12-06): the bindings on these pages apply only while a player drives (a
race, a Track Editor race or test drive: from the countdown until that player's car has finished, and not while
paused). Everywhere else (the front end, the pause menu, results and podium, the Track Editor's building screens,
load and save, these pages themselves) every device has a fixed standard mapping, so a button bound for driving never
confirms or cancels in a menu: a gamepad's A, B, X, Y are Cross, Circle, Square, Triangle (confirm on A, back on Y, as
the key hints show), LB / RB are L1 / R1, LT / RT are L2 / R2, Start is Start, Back is Select, the stick clicks L3 / R3,
with the d-pad and both sticks; the keyboard has the default keys below (player 1's; a keyboard that player 2 reads has
player 2's default keys). Start pauses either way. With Button prompts on "Match controls" the menus' key hints and the
Track Editor's help show that standard mapping, and the rows of the controller layout pages ("Define Player n
Controls", which are about driving) show the player's bindings. In the
menus the keyboard and every connected gamepad can always navigate, whatever the devices
are set to (not a device player 2 reads, such
as player 2's keyboard), so neither a binding nor a device setting can lock you out. A button held while the game goes
from driving to a menu (pausing, the finish) counts in the menu only once it has been released. Settings files from before Auto (no `controls_version=2` line) keep their devices, except the old defaults
(player 1 `keyboard+pad1`, player 2 `pad2`, always written whether chosen or not), which become `auto`. To rebind, press left or right on a control, then the new key or
gamepad button, stick direction or trigger (Escape cancels, Delete clears, after 6 s it gives up; an input another
control of that player already had moves to that control). Each control shows what it does in the player's chosen
layout ("Cross - Accelerate"). Gamepads go through SDL3 (its controller database, hot-plugging, rumble for the game's
vibration, sticks analog; a button bound to a trigger is pressure-sensitive, as the game reads pressure for accelerate
and handbrake).
**Analog triggers** (2026-12-06, an enhancement): the Buttons page starts with **Accelerate (analog)** and **Brake
(analog)**, by default a gamepad's right and left trigger (`p1_pad_analog_accelerate=+righttrigger`,
`p1_pad_analog_brake=+lefttrigger`; no keys by default). They drive the game's own analog throttle, the one its
controller layouts Two and Four have on the right stick, in every layout: how far the trigger is pulled sets the
throttle through the game's response curve (measured: 40% of the trigger gives 4 of 127, 50% 10, 60% 20, 70% 34, 80%
55, 90% 86, all of it 125; under about a third nothing), the left trigger brakes a car going forwards and then reverses
it, as the Reverse button does, both together give the difference, the start boost works as with the stick (trigger
released as the last light shows, then pulled), and past 70% the pull counts as the PS2's hard press of Accelerate.
The Accelerate and Reverse buttons of the layout (Cross and Square in the default one) work as before and win over
the triggers while held. Since the triggers are no longer L2 and R2, the gamepad defaults put **L2 on the left stick's
click and R2 on the right stick's** (Look backwards is L2 in the default layout; Fire or Reposition in others); L3 and
R3, which no layout uses, are not bound and not on the page. The keyboard defaults are unchanged. A settings file from
before this (`controls_version` below 3) is brought over when it is read: a gamepad's L2 / R2 still on the triggers
and L3 / R3 still on the stick clicks move to the new defaults; a binding you changed stays, and a trigger you gave to
another control stays that control's alone (no analog throttle on it). One case is converted: Cross on the right
trigger with Square on the left (the way to drive with the triggers until now) becomes the analog throttle, Cross and
Square go back to A and X. To have a trigger as a plain button again, bind the button to it on the Buttons page (the
analog entry then loses it). A pad recording (`tools/play.ps1 record`) holds the DualShock 2's state only: the
analog throttle is not recorded, and is off during a replay. `RC_THROTTLE_LOG=1` logs a human car's throttle as it
changes. Valve controllers (Steam Controller 2015 and 2026, Steam Deck) are opened through SDL's HIDAPI drivers,
which switch off their keyboard-and-mouse "lizard mode"; that needs Steam's udev rules (the `steam-devices` package,
`60-steam-input.rules`), and the game logs it if such a controller is present but its hidraw node is not readable.
For the 2026 Steam Controller (wired, Bluetooth or its puck) SDL's own reports leave its keys on, so the game sends the
ones Linux's hid-steam uses while it has the controller (`[gamepad] slot 1: Steam Controller lizard mode off`) and turns
lizard mode back on when it closes or the game ends (`... lizard mode on again`); `PS2X_STEAM_LIZARD=1` leaves it alone.
Keyboard defaults for player 1: arrows, F cross, E circle, R square, Space triangle, Q L1, Left Shift R1, Left Ctrl L2,
Right Shift R2, Enter start, Tab select, WASD left stick; player 2 (when set to the keyboard) IJKL, N, M, B, U, O, P, Y, 7,
0, 9. Saved in the same settings file (`p1_device=auto`, `p1_key_cross=F`, `p1_pad_cross=a`, ...,
`controls_version=3`).
`PS2X_GAMEPAD_LOG=1` logs every SDL joystick and gamepad (name, GUID, path, driver, mapping), each gamepad's buttons as
they change and each key pressed (`[keyboard] key Enter pressed`: a controller left in its keyboard-and-mouse "lizard
mode" types Enter with A, Escape with B and arrows with the d-pad, which shows here).

**Controller effects** (2026-12-03, menu haptics, trigger effects and the speaker 2026-12-06; CONTROLLER_FX_DESIGN.md): four rows at the end of
**Game Options > Controls** (and the pause menu's Controls page), saved in settings.ini: **Menu haptics** (Off, Low,
Medium, High, Full; `menu_haptics=0..100` in steps of 25, Full by default), **Light bar** (`light_bar`), **Trigger
effects** (`trigger_effects`), both On by default, and **Controller speaker** (`speaker`, as Menu haptics). In races the controller rumbles exactly as
the game itself makes it (its own Vibration item per player), nothing added: the user's choice. Menu haptics: a light
tick on each move and changed value (a volume slider's too) and on each turn of the car select carousel, a tap on
confirm, a lighter one on back, a soft one when a page opens by itself, in the front end and the pause menu, on the pad
that pressed only; merged with the game's own vibration (per motor the stronger), off for a player whose Vibration is
Off. Changing the Menu haptics row plays a tick at the new strength. The light bar (DualSense and DualShock 4, through
SDL's LED call, only on gamepads that report one) shows each player's car colour in a race (player 2 in the same car as
player 1: the alternative paint's), a white pulse while boosting, a cyan flash for a pickup, a red flash when hit (a
red strobe for a rocket, shockwave, mega blast or dump), a white flash each lap (two on the last), the start lights
(red, red, amber, green), gold, silver or bronze for 3 s at the finish, the colour dimmed while paused; in the menus
the menus' lime, a short white flash on the pad that confirmed, and on a car select page the colour of the car on the
carousel. It goes to the gamepad that drives the player (the one the game's vibration goes to); a gamepad no player
uses, the setting off, a closed gamepad and quitting give the controller its own colour back.
Trigger effects (a DualSense's adaptive triggers): while a player's car races, the trigger that accelerates feels the
ground: a light resistance on the road (10 of 255), more on dirt and paths (80), heavy on deep sand (160), a little in
shallow water (40), a low buzz on cobbles, flagstones and boards (20 Hz), a sharper one on the kerbs' rumble strips
(35 Hz), a slow throb in a boat (12 Hz), a fast buzz while boosting (30 Hz), and nothing (a slack trigger) in the air
and on slippery ground; the trigger that brakes has a light resistance (30) on the road only. Off in the menus, while
paused, during the countdown, after the finish, with the setting off, when the gamepad is closed and on quitting. The
effects follow the bindings: the Accelerate effect goes to the trigger bound to Accelerate (analog), the brake's to
the trigger bound to Brake (analog), which with the default bindings are the right and the left trigger, in every
controller layout. With an analog entry on no trigger, the old rule applies for that side: the trigger the layout's
Accelerate button is bound to, and Reverse's (the Handbrake's when Reverse is on none). Rumble is not touched: this is in
the triggers only. Xbox One / Series impulse triggers (the motors in the triggers) get the same effects as motor
levels when SDL reports trigger motors for the pad, which it does not with its default Windows backend (XInput); the
other backends change how every Xbox pad is read, so they are not the default: `PS2X_XBOX_TRIGGERS=wgi` (Windows.Gaming.Input
alone, as Motor Mash) or `PS2X_XBOX_TRIGGERS=rawinput` (RawInput paired with XInput and Windows.Gaming.Input) tries one
for a run (NOTES "Controller enhancements, batch 3" lists what to check; a USB cable was needed in Motor Mash).
Controller speaker (the 2026 Steam Controller, wired or on its puck): the game's own sound effects play through the
controller's two haptic pads, at the row's volume (Off: the controller is left alone). Each player's controller gets
that player's sounds: the engine (quietly, following the revs), tyres, skids, knocks against walls and cars, weapons
and explosions at the car, pickups, the last lap's sound; the start count goes to every player, and the menus' move,
select and back sounds to the pad that pressed. Other cars and the scenery are not played. Changing the row plays the
select sound at the new volume. The pads go back to normal 4 s after the last sound and when the game ends. Not yet
tried on a controller (NOTES "Controller enhancements, batch 4" has what was checked); `PS2X_STEAMHAP_LOG=1` logs
what is opened and sent (`[steamhap] slot 1: haptics interface opened ...`, `audio mode on`), `RC_SPEAKER_LOG=1` each
sound and where it went, `RC_SPEAKER_ENGINE=0` leaves the engine out.
`RC_MENU_HAPTICS`, `RC_LIGHT_BAR`, `RC_TRIGGER_EFFECTS` and `RC_SPEAKER` override the file for one run (an older
file's `rumble=` is ignored and its `menu_haptics=1` reads as Full).
`RC_PADFX_LOG=1` logs which controls each port has (`[padfx] port 1 controls: the player's race controls` / `the
standard menu controls`), each colour sent (`[padfx] port 1 slot 1 LED 28ff14 (car)`; at most ten lines a second per
reason), which gamepads have a light bar, each menu tick asked for (`[padfx] port 1 rumble lo 0.120 hi 0.300 70 ms
(menu: move)`), each trigger effect sent (`[padfx] port 1 slot 1 triggers right 01 00 50 00 left 05 00 00 00
(loose)`, and which trigger each action is on: `[padfx] port 1 triggers: loose; Accelerate on the right trigger, Brake
on the left trigger`) and the ground under player 1's car (`[padfx] port 1 surface loose (wheels 03 03 03 03, ...)`, and every
10 s a survey of the materials and groups, NOTES "Controller enhancements, batch 2"). With `PS2X_RUMBLE_LOG=1` the
sends that carry a menu tick are logged with the game's part and the tick's (`[gamepad] slot 2 rumble low ... game
small 0 large 0, extra port 1 ...`).

For one run, an environment variable overrides the file: `RC_ASPECT=16:9`, `RC_HUD_SCALE=<50..100>`, `RC_MENU_SCALE=<50..100>`, `RC_BUTTON_PROMPTS=ps2|match|off`, `RC_ANTIALIAS=off|fxaa|2x|4x`, `RC_HUD_FILTER=original|sharp|nearest`, `RC_TEXTURE_FILTER=original|nearest|aniso2|aniso4|aniso8|aniso16`,
`PS2X_FULLSCREEN=1`, `PS2X_REFRESH_HZ=<n>`, `RC_INTERP=0`, `RC_OVERSCAN=0` (the PS2 picture with its black border, see below), `RC_FULL_FRAME=1`, `PS2X_VSYNC=off|on|adaptive`, `PS2X_VRR=0|1`,
`PS2X_PAD1_DEVICE`/`PS2X_PAD2_DEVICE=auto|keyboard|pad1|...|keyboard+pad1|none`, `PS2X_BIND_<BUTTON>=<key>` (player 1's keyboard),
`PS2X_GAMECONTROLLERDB=<gamecontrollerdb.txt>` (extra SDL mappings).
`PS2X_PRESENT_LOG=<file>` writes the window's presentation once a second (presents and game fields per second, mean
and longest gap, swap interval, VRR, monitor rate). With V-Sync off (and no variable refresh) the window presents once per game field,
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
reports sent to it; `ps5` a DualSense's, with a light bar whose colours are logged, `[gamepad] virtual pad 0 LED ...`; `RC_PROMPTS_LOG=1` logs what each button prompt shows); a line `quit` ends the game as the window's close
button does; a line `shot <name>` saves the window's picture as
`<name>.png` in `PS2X_SCREENSHOT_DIR` (in order with port 0's lines). `PS2X_WATCH_RECT=<x0>,<y0>,<x1>,<y1>` (fractions of the
window) with `PS2X_WATCH_LOG=<file>` logs that rectangle's mean colour at every present, to count a brief flash without
watching (NOTES "Speedometer bar flashed to full"; `tools/watch_flashes.py`). `RC_MENU_DUMP=2` dumps the menus' texts in all
four languages.
`PS2X_RUMBLE_LOG=1` logs the game's motor values and what the virtual gamepads receive (with the time). Switches for comparing or bypassing the other enhancements
(all on by default): `RC_FE_INTERP=0` (menus at the video rate), `RC_FRAME_TICK=0` (races above the video rate step
their per-frame logic every picture, as before; `RC_TICK_LOG=1` logs passes, logic ticks and the rates of what they
step; `RC_FE_INTERP_LOG=1|2` and `RC_FE_TRACE=<file>` the menus' blending and their state per tick), `RC_WATER_SHADER=0` (water on the CPU), `PS2X_GS_DIRECT_PRESENT=0` (frames copied through RAM; much slower at high internal resolutions),
`PS2X_GS_HW_TRACK_MULTITEX=0` and `..._DIRECT=0` (fewer draws), `PS2X_GS_HW_MULTIPASS=0`. `RC_BOOT_LEVEL=<n>` starts
the attract demo on level n, `RC_DEMO_SECS=<n>` lengthens it, `tools/track_sweep.sh` measures every track's frame rate
over a lap. Game Options > Cheats... has the game's own cheats as switches: Every vehicle, Every track, Reversed tracks,
Mirror mode and Every championship (settings.ini `cheat_*`; `RC_UNLOCK_ALL=1` turns on the first four for one run).
They apply at once, switched off lock again at once, and are never written to the memory card. `PERF_INVESTIGATION.md` records
each change, how it was checked and what it gained.

## How it works

1. **Static recompilation as the scaffold.** [PS2Recomp](https://github.com/ran-j/PS2Recomp) translates the game's
   MIPS R5900 executable into C++ ahead of time. The result, linked against PS2Recomp's runtime, plays the game
   from start to finish. This gave a working build on day one and a reference for everything that followed.
2. **Function-by-function decompilation.** Each of the game's own functions was then rewritten as readable native
   C++ (`decomp/src/`) and swapped in for its recompiled version (registered with `RC_DECOMP_FN*`). The rewritten
   functions match the original's behaviour, not just its general effect: the same results, the same writes to
   memory, the same float rounding.
3. **Verification.** Every native function is checked against its recompiled original in two ways:
   - an **offline oracle** (`tools/oracle.sh`): both versions run on the same RAM snapshots of real game states with
     random inputs, and their results, all of guest memory and any hardware register writes are compared;
   - **live shadow comparisons** (`RC_SHADOW=1`): while the game runs, sampled calls are run both ways and compared.
4. **USA and Europe from one source.** The native code never writes a raw address. It names symbols, and per-version
   headers generated from each executable give their addresses. Functions that differ between the two releases have
   both variants in one body under `#if RC_VERSION_EU`. Every function that differs (101) runs native in both builds, so fixes and enhancements reach
   both releases (`tools/variant_status.py`).

## Status

- **All of the game's code is native**: every function from the game's own source files (1,730 of the executable's
  2,486 functions) is decompiled C++ and checked by the oracle on both versions.
- **What remains is the console SDK and C library** (about 756 functions). About 350 of them are already replaced by
  the runtime's host implementations, and the remaining ~400 are still recompiled.
- **Rendering still goes through the runtime's emulation of the PS2's Graphics Synthesizer** (an OpenGL backend), with
  the VU1 vector unit programs recompiled. The track's VU1 program already has a checked C++ version and a GPU shader.
- **Next: a native Vulkan renderer.** The plan (see [`RENDERER_PLAN.md`](RENDERER_PLAN.md)) is to first read the
  game's own draw packets on the host and draw them with Vulkan, keeping every native function's output unchanged
  so the checks stay valid. Draw paths will then move to a native rendering API one at a time, where PC features
  such as widescreen, HUD anchoring and frame interpolation need it.
- **The long-term goal is no PS2 hardware emulation at all**: native code throughout, host libraries in place of the
  SDK, and the game's data formats read directly.

Known limits: the memory card is emulated as files (saving and loading work); some performance and graphics issues
are listed in [`NOTES.md`](NOTES.md). This is a work in progress, not a finished port.

## Requirements

Windows 10/11 (x86-64, AVX2) or Linux. Windows (native build, MinGW-w64 GCC from MSYS2):
- [MSYS2](https://www.msys2.org) in `C:\msys64` (`$env:RC_MSYS2` names another folder) with, from its MSYS2 shell:
  `pacman -S --needed mingw-w64-x86_64-{gcc,cmake,ninja,pkgconf,sdl3,ffmpeg,glslang,xxhash,zlib}`.
- Python 3 for Windows (python.org or the Microsoft Store), as `python`.
- Some antivirus programs quarantine MSYS2's assembler or the freshly built game as "AI"/heuristic detections; add
  `C:\msys64` and this folder to its allow list.
- The rest as below: network access on the first configure, disk space, your own disc image.

Linux:
- Linux on x86-64 with AVX2 (the build uses `-mavx2`). Other platforms are untested.
- CMake 3.21+, Ninja, a C++20 compiler (GCC 13 or later is what this is developed with), Python 3, pkg-config.
- xxHash (header only, `xxhash.h`), and development packages for FFmpeg (libavcodec, libavformat, libavutil, libswresample, libswscale), OpenGL and X11
  (raylib's dependencies: libX11, libXrandr, libXinerama, libXcursor, libXi, or the Wayland equivalents).
- Network access the first time you configure: CMake downloads raylib, imgui, rlImGui, ELFIO, toml11, fmt, libdwarf,
  rabbitizer, Vulkan-Headers and volk.
- About 2-3 GB of disk space per version (extracted disc, recompiled code and build), and a few GB of RAM to compile.
- **Your own RC Revenge Pro disc image**: USA (SLUS-20153) or Europe (SLES-50077), as a `.iso` or a raw `.bin`/`.cue`
  dumped from your disc. The setup checks that the executable on it is the expected one.

## Building

```sh
tools/setup.sh /path/to/your/RC-Revenge-Pro.iso     # or the .cue / .bin
```

`tools/setup.sh` reads the version from the disc, then:

1. puts the image and its extracted files in `game/usa/` or `game/eu/`;
2. builds the recompiler (`third_party/ps2recomp/ps2xRecomp`) and recompiles the executable into `output/` or `output_eu/`;
3. generates the headers the native code compiles against from the executable's debug data;
4. converts the VU1 microprograms;
5. builds the game in `build-decomp/` (USA) or `build-eu/` (Europe).

On Windows, in PowerShell from this folder (the counterparts of the shell scripts, same steps and options):

```powershell
tools\setup.ps1 "C:\path\to\RC Revenge Pro (USA).iso"     # -Oracle, -NoBuild, -Jobs N
tools\play.ps1                                              # -Version eu; record <name>, replay <name>
```

An `.iso` is read where it is (no links on Windows: its path is kept in `game\<version>\disc-image.txt` and passed to
the game as `RC_DISC_IMAGE`); a `.bin` is converted once into `game\<version>\`. `play.ps1` keeps the memory cards
in `%LOCALAPPDATA%\rc-revenge-pro\<version>\game\mc0, mc1` (the launcher's), the settings file is
`%APPDATA%\rc-revenge-pro\settings.ini`, and the log goes to `<build folder>\play\session.log`.

The first build takes a while (the recompiled code is large; roughly 15 minutes on 8 cores). Options: `--oracle` also
builds the offline oracle, `--no-build` stops after configuring, `-j N` sets the build jobs. Run it once for each
version you own. Everything it creates is ignored by git. Details and the manual steps are in `NOTES.md`, "Rebuilding".

## The launcher (`launcher/`)

`rc-launcher` is what a release starts. It contains no game code and builds on its own (it needs only SDL3):
`cmake -S launcher -B build-launcher -G Ninja && ninja -C build-launcher`. On the first run it asks for your disc image
(`.iso`, or `.bin`/`.cue`; a raw `.bin` is converted to an `.iso` once), checks it is the USA or Europe release with the
expected executable, copies only that executable, and starts the matching game binary: `rc_revenge_pro_usa` or
`rc_revenge_pro_eu` beside it, or in this source tree `build-decomp/` or `build-eu/`. Later runs go straight into the
game. Everything lives in `~/.local/share/rc-revenge-pro/<usa|eu>/`: `game/` (the executable), the disc image or a link
to it, the memory cards `mc0` and `mc1` (shared with `tools/play.sh`), and `logs/session.log` (the previous run's in
`session.prev.log`). The choice is kept in `~/.config/rc-revenge-pro/launcher.ini`, shader caches in
`~/.cache/rc-revenge-pro/`. It picks the NVIDIA GPU as `play.sh` does (`RC_GPU=default` leaves the choice to the
system), sets `play.sh`'s defaults for any variable not already set, and reports a crash with the log's location.
On Windows: `rc-launcher.exe` beside `rc_revenge_pro_usa.exe` / `rc_revenge_pro_eu.exe`; the settings in
`%APPDATA%\rc-revenge-pro\launcher.ini`, everything else in `%LOCALAPPDATA%\rc-revenge-pro\<usa|eu>\` (`game\` with the
executable and the memory cards as plain folders, `logs\`, `shaders\`); an `.iso` is read where it is (no link).
The window and taskbar icon is the game save's memory card icon (the van the PS2's memory card browser shows), drawn by
the game from the player's disc once the front end has loaded and kept as `icon.ico` in that folder (nothing from the
game ships); from the next start the window has it at once, and the launcher adds a Start menu shortcut
(`RC Revenge Pro Re-Amped`) with it. The `.exe` files keep a plain icon.
A disc image as the only argument (`rc-launcher.exe "<image>"`, as a launcher such as Quiver may pass the player's game copy) plays it, setting it up first if it is not the one set up already. On Windows a game executable started with no arguments (`rc_revenge_pro_usa.exe`) hands over to `rc-launcher.exe` beside it.
Options: `--choose-disc` (another image or release), `--version usa|eu`, `--disc <image> [--setup-only]` (no dialogs,
for scripts). `RC_GAME_BINARY=<path>` starts another game binary.

## Release builds

Windows: `tools\release\build.ps1 [-Versions usa,eu]` (MSYS2 as for `setup.ps1`, plus `make` and `diffutils`) builds the
launcher and both games with a minimal static FFmpeg (built once from ffmpeg.org into `C:\msys64\opt\rc-ffmpeg-7.1.1`) and
static libstdc++, collects them with the few DLLs they need in `dist\rc-revenge-pro-windows\`, and zips that folder
(`dist\RC_Revenge_Pro_Re-Amped-<version>-windows-x86_64.zip` and its `.sha256`).

Linux: `tools/release/build.sh [usa] [eu]` (needs podman and `tools/setup.sh` done for each version) builds the launcher and
the games in a container with an older glibc (2.34), so they run on most current Linux distributions, and puts them in
`dist/rc-revenge-pro/` with the SDL3 library they use. FFmpeg is built in (the movies' decoder only). These files contain
the compiled game code: they are for releases, never for the repository.

## Running

```sh
tools/play.sh                     # USA
RC_VERSION=eu tools/play.sh       # Europe
```

The memory cards are kept between runs in `~/.local/share/rc-revenge-pro/<usa|eu>/` (`mc0`, `mc1`; `RC_CARDS=<folder>`
uses another); `RC_FRESH_CARD=1` starts from empty cards for one run. The game's output goes to `<build>/play/session.log`.
`tools/play.sh record <name>` and `tools/play.sh replay <name>` record and replay the controller
(`decomp/recordings/`). On a hybrid-graphics laptop with an NVIDIA GPU, `play.sh` runs the game on it through PRIME
render offload.

Useful settings (environment variables): `PS2X_GS_HW_SCALE=<n>` fixes the internal resolution at a
multiple of the PS2's instead of the window's size (a test aid);
`RC_BOOT_LEVEL=<n>` starts the attract-mode demo on level n; `RC_SKIP_INTRO=1` skips the intro movies;
`RC_DECOMP=0` runs the recompiled original of every function instead of the native code. More in `NOTES.md`.

### Controls

Keyboard (a gamepad also works through raylib):

| PS2 | Keyboard |
|---|---|
| D-pad | Arrow keys |
| Left stick | W A S D |
| Cross | F |
| Circle | E (with `play.sh`) |
| Square | R (with `play.sh`) |
| Triangle | Space |
| L1 / R1 | Q / Left Shift |
| L2 / R2 | Left Ctrl / Right Shift |
| Start / Select | Enter / Tab |
| L3 / R3 | H / G |

Any button can be rebound with `PS2X_BIND_<BUTTON>=<key>` (for example `PS2X_BIND_CROSS=SPACE`).

## Checking the decompilation

```sh
tools/setup.sh --oracle <image>   # builds build-oracle (or build-oracle-eu) as well
tools/capture_dumps.sh            # runs the game on a few levels and saves RAM snapshots (game data: kept local)
tools/oracle.sh --all             # every native function against its recompiled original
tools/shadow.sh <level> <seconds> # live comparison during a demo race
```

Prefix with `RC_VERSION=eu` for the Europe version. See `NOTES.md`, "Offline oracle".

## Repository layout

| Path | Contents |
|---|---|
| `decomp/src/` | The decompiled game code, one file per original source unit, plus the oracle setups (`*_fuzz.cpp`) |
| `decomp/vu1/`, `decomp/shaders/` | C++ references of the VU1 programs and the track shader |
| `decomp/oracle/` | The offline oracle |
| `decomp/rc_decomp.*`, `decomp/rc_guest.h` | Registration, guest memory access and the shadow checker |
| `decomp/recordings/` | Controller recordings used in testing |
| `overrides/` | Game-specific runtime overrides (disc access, memory layout, movie streaming) |
| `tools/` | Setup, run, check and analysis scripts |
| `third_party/ps2recomp/` | PS2Recomp's recompiler and runtime, vendored with local changes (`VENDORED.md`) |
| `third_party/ico_platform/` | The fiber layer from ico-pc |
| `third_party/ico_rhi/` | ico-pc's render hardware interface, Vulkan backend (`VENDORED.md`); checked by `tools/rhi_triangle` |
| `third_party/port_engine/` | ps2-port-engine's experimental Vulkan GS renderer (`PS2X_GS_VK=1`) |
| `config.toml`, `config_eu.toml`, `functions_*.csv` | Recompiler configuration and function maps (names and addresses) |
| `NOTES.md` | The working notes: how everything works, findings, history |
| `RENDERER_PLAN.md`, `ICO_RENDER_STUDY.md` | The native renderer plan and the study behind it |
| `AGENT_USAGE.md` | Log of AI-assisted work on the project |

## Licence

GPL-3.0 (see [`LICENSE`](LICENSE)), because the PS2Recomp runtime this links against is GPL-3.0.

Third-party code in this repository keeps its own licence:

- `third_party/ps2recomp/`: PS2Recomp, GPL-3.0.
- `third_party/ico_platform/`: from ico-pc, MIT; `minicoro/` inside it, MIT or public domain (Unlicense).
- `third_party/ico_rhi/`: from ico-pc, MIT.
- `third_party/port_engine/`: from ps2-port-engine, MIT; `gpu/third_party/smaa/`, SMAA, MIT.

Dependencies fetched at build time (raylib, imgui, rlImGui, ELFIO, toml11, fmt, libdwarf, rabbitizer, Vulkan-Headers,
volk; SDL3 and glslang when no system copy is found) are under their own licences.

## Credits

- [PS2Recomp](https://github.com/ran-j/PS2Recomp) by ran-j and contributors: the static recompiler and runtime.
- The Shadow of the Colossus PS2Recomp fork by LightVelox ([github.com/LightVelox/PS2Recomp](https://github.com/LightVelox/PS2Recomp)):
  the VU1 recompiler, GPU GS backend and threading this project builds on.
- The God of War recomp by KIexster: the render-target renderer and Linux EGL context code in the runtime.
- [ico-pc](https://github.com/nathanialf/ico-pc): the reference for the decompilation approach and the renderer
  plan, and the source of the fiber layer and the render hardware interface (RHI).
- [ps2-port-engine](https://github.com/danielgomesvieira2000/ps2-port-engine): the experimental Vulkan GS renderer.
- ghidra-emotionengine-reloaded: Ghidra support for the Emotion Engine, used during analysis (not needed to build).

## Disclaimer

This is an unofficial fan project. It is not affiliated with, endorsed by or connected to the original developers,
publishers or rights holders of *RC Revenge Pro*, or to Sony Interactive Entertainment. "RC Revenge Pro" and
"PlayStation" are trademarks of their respective owners. No copyrighted game data is included or distributed; you
must own the game to use this.
