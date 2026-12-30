# Controls and controller features

[Back to the README](../README.md)

## Devices and bindings

each player is a virtual DualShock 2 read from the keyboard and/or a gamepad. In **Game Options >
Controls** (the game's own Controller configuration page, which keeps its button layouts and vibration settings) the
items **Player 1 PC Controls...** and **Player 2 PC Controls...** were added; in a race, **Pause Menu > Game Options >
Controls** leads to the same pages. Each has the player's device (Auto, Keyboard, Gamepad 1-4, Keyboard + Gamepad 1/2, None, with the
connected gamepads' names; gamepads that are not connected are marked and skipped), **Buttons...** and **D-pad and
sticks...** pages, and Reset to defaults. **Auto** (the default for both players): player 1 reads the keyboard and every
connected gamepad player 2 does not use (all of them drive; rumble goes to the one used last), player 2 the next
gamepad connected after player 1's (kept while it stays connected; with one gamepad, player 2 has none); in a race with one
player, player 1 reads that one too. A race pauses by itself when the gamepad a driving player was using drops out, and when the
window loses the focus. A chosen
gamepad that is not connected (at start, or unplugged) counts as Auto until it is back (logged as `[controls]`). **Race
controls and menu controls are separate** (2026-12-06): the bindings on these pages apply only while a player drives (a
race, a Track Editor race or test drive: from the countdown until that player's car has finished, and not while
paused). Everywhere else (the front end, the pause menu, results and podium, the Track Editor's building screens,
load and save, these pages themselves) every device has a fixed standard mapping, so a button bound for driving never
confirms or cancels in a menu: a gamepad's A, B, X, Y are Cross, Circle, Square, Triangle (confirm on A, back on Y, as
the key hints show), LB / RB are L1 / R1, LT / RT are L2 / R2, Start is Start, Back is Select, the stick clicks L3 / R3,
with the d-pad and both sticks; the keyboard has the default keys below (player 1's; a keyboard that player 2 reads has
player 2's default keys). Start pauses either way, and in the pause menu Triangle goes back (from its first page: resumes the race). With Button prompts on "Match controls" the menus' key hints and the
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

## Analog triggers

the Buttons page starts with **Accelerate (analog)** and **Brake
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
changes.

## Steam Controller and Steam Deck

Valve controllers (Steam Controller 2015 and 2026, Steam Deck) are opened through SDL's HIDAPI drivers,
which switch off their keyboard-and-mouse "lizard mode".
For the 2026 Steam Controller (wired, Bluetooth or its puck) SDL's own reports leave its keys on, so the game sends the
same reports Linux's hid-steam driver uses while it has the controller (`[gamepad] slot 1: Steam Controller lizard mode off`) and turns
lizard mode back on when it closes or the game ends (`... lizard mode on again`); `PS2X_STEAM_LIZARD=1` leaves it alone.

**If the controller still moves the mouse or types while you play, close Steam.** While Steam is running, its Desktop
Layout can turn the controller into a mouse and keyboard in any program that Steam didn't start. Steam does this
itself, so the game can't turn it off. Exit Steam from its tray icon, then start the game again.

## VR controllers (experimental)

With the headset on (Display > Virtual reality), its controllers are a gamepad of their own, player 1's: A, B, X and Y as named,
triggers, sticks and stick clicks as on any gamepad, the grips are LB and RB, the Menu button is Start; in the menus either stick moves. Both sticks pressed in for
a second makes where you look straight ahead. Any other gamepad works beside them.

## Keyboard defaults

Keyboard defaults for player 1: arrows, F cross, E circle, R square, Space triangle, Q L1, Left Shift R1, Left Ctrl L2,
Right Shift R2, Enter start, Tab select, WASD left stick; player 2 (when set to the keyboard) IJKL, N, M, B, U, O, P, Y, 7,
0, 9. Saved in the same settings file (`p1_device=auto`, `p1_key_cross=F`, `p1_pad_cross=a`, ...,
`controls_version=3`).
`PS2X_GAMEPAD_LOG=1` logs every SDL joystick and gamepad (name, GUID, path, driver, mapping), each gamepad's buttons as
they change and each key pressed (`[keyboard] key Enter pressed`: a controller left in its keyboard-and-mouse "lizard
mode" types Enter with A, Escape with B and arrows with the d-pad, which shows here).

## Controller effects

four rows at the end of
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

### Trigger effects

while a player's car races, the trigger that accelerates feels the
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

### Controller speaker

the game's own sound effects play through the
controller's two haptic pads, at the row's volume (Off: the controller is left alone). Each player's controller gets
that player's sounds: the engine (quietly, following the revs), tyres, skids, knocks against walls and cars, weapons
and explosions at the car, pickups, the last lap's sound; the start count goes to every player, and the menus' move,
select and back sounds to the pad that pressed. Other cars and the scenery are not played. Changing the row plays the
select sound at the new volume. The pads go back to normal 4 s after the last sound and when the game ends. Not yet
tried on a controller (NOTES "Controller enhancements, batch 4" has what was checked); `PS2X_STEAMHAP_LOG=1` logs
what is opened and sent (`[steamhap] slot 1: haptics interface opened ...`, `audio mode on`), `RC_SPEAKER_LOG=1` each
sound and where it went, `RC_SPEAKER_ENGINE=0` leaves the engine out.

### Overrides and logs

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
