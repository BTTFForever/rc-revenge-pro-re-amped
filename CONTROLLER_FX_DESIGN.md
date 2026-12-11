# Controller enhancements (v0.3): design

Light bar (DualShock 4 / DualSense), adaptive triggers (DualSense) and impulse triggers (Xbox), menu haptics and
surface rumble, and the game's sound effects through the 2026 Steam Controller's haptic pads. Modelled on Motor Mash's
(`C:\Users\Charlton\Desktop\Motor Mash`, commit add7177: `tools/mmcda/pad.h`, `rumble.h`, `steamhap.h`; same author),
with RC's own event sources. Every feature can be switched off or turned down in the Controls menus and is saved in
settings.ini. Decided by the user, 2026-12-03: all four features, menu rows plus settings.ini; the native renderer
waits for 0.4/0.5.

## 1. Shape

Two halves, joined by a small API in the runtime:

- **Game side** (`decomp/rc_padfx.cpp`, game thread): once a frame (from the main loop, after `ObjectSfxDoAll`) it
  reads the game's state for each human player and turns it into requests; event hooks in the native code (a few
  one-line calls) add one-off events. It knows nothing of SDL.
  *As built (batch 1):* called from the race loop's logic block after `RCMusicFadeControl` (`main.cpp`, paused or
  not, results screens included) and from `FrontEndProcess` after `enhance::poll()` (`front.cpp`). The race events
  (pickup, hit, lap, finish, countdown, boost) are found by comparing each car's fields with the last frame's, so the
  only event hook is `amenu::sfxSelect` (menu confirm).
- **Host side** (`ps2xRuntime/src/lib/ps2_host_padfx.cpp`, window thread, beside `applyRumble()` at the end of
  `ps2_host_gamepad::update()`): per game port, the light bar colour, the trigger effect, extra rumble pulses and menu
  haptics are composed and sent to the slot that drives that port (the mapping `runRumble()` already uses). All SDL
  calls stay on the window thread, as today.
  *As built:* the per-port state and the composition are in `ps2_host_padfx.cpp`; the sending (`applyLight()`, after
  `applyRumble()`) is in `ps2_host_gamepad.cpp`, beside the slots it writes to. `runRumble()` passes each slot the
  ports it drives (`setSlotPorts`); a slot driving both ports shows the lower one's.
- **API** (`runtime/ps2_padfx.h`): plain values written by the game thread, read by the window thread (atomics, and
  one small mutex for the event queue):
  `setLight(port, rgb, mode)`, `flash(port, rgb, ms)`, `strobe(port, rgb, ms)`, `setTriggers(port, effect)`,
  `rumble(port, lo, hi, ms)` (Motor Mash's skip and shaping rules), `menuHaptic(kind)`, `speaker(...)` (section 6),
  `setRacing(port, bool)`.
- Player n is port n-1 (as the game's own vibration). Menu events go to the port whose pad pressed (`lastHitPadG`),
  else port 0. *As built:* `lastHitPadG` is set only by the menus' style-2 input, so the active menu's pad mask
  (`evenMoreFlags` 0x80 player 1, 0x08 player 2) is tried first; `lastHitPadG` after that.

## 2. Light bar

`SDL_SetGamepadLED`, sent when the colour changes (at most every 16 ms) and every 2 s as a keep-alive; does
something only on DualSense / DualShock 4 (and is harmless elsewhere).

| State | Colour |
|---|---|
| Race, base | the player's car colour (table, section 7), the alternative paint's when both players chose the same car |
| Boost (`powerUpCounter` > 0: start boost, battery, sarge) | white pulse over the base, about 4 a second |
| Pickup collected (spin ends, weapon given) | cyan flash, 300 ms |
| Hit (`weaponAffect` 0 to non-zero, `skidOil` set) | red flash, 450 ms; heavy weapons (rocket, mega, shockwave, dump) red strobe, 1 s |
| Lap completed | white flash, 600 ms; last lap twice |
| Start lights | red, red, amber, green with the countdown (`hudVarG.iReadySteadyGo`) |
| Race finished | gold (1st), silver (2nd), bronze (3rd), else the car colour, for 3 s |
| Menus | the menus' highlight lime, `b0ff40` (the selected item measures `c7fd63` on screen; the menus' blue is the backdrop, too dark for a light bar), white flash 120 ms on confirm |
| Car select | the colour of the car on the carousel (`mainVarG.p1Car` / `p2Car` follow the cursor) |
| Paused | the base, dimmed to a third |
| Setting off | the controller's own colour given back (SDL's player colour for its slot), then left alone |
| Attract demo | player 1's controller follows the first car (the one the camera shows), as a race |

Flashes hold for a third of their time and fade (Motor Mash's `led_mix`). On quit and when a pad is closed the light
goes back to the controller's default.

## 3. Triggers

**DualSense:** `SDL_SendGamepadEffect` with SDL's 47-byte `DS5EffectsState_t` (byte 0 = 0x0C, right trigger effect
at 10..20, left at 21..31; modes 0x05 off, 0x01 start/force resistance, 0x06 freq/strength/start vibration). Only
triggers bound to Accelerate or Brake get an effect. **Xbox:** `SDL_RumbleGamepadTriggers` every 60 ms while racing,
levels derived from the same effect (as Motor Mash), when the pad reports `SDL.joystick.cap.trigger_rumble`. That needs
SDL's Windows.Gaming.Input joystick backend; RC enumerates Xbox pads through RawInput/XInput today, and Motor Mash
turned those off to let WGI have them. **Risk:** that changes how every Xbox pad is opened; it is tried in its own
batch and kept only if Xbox pads still work as before (otherwise impulse triggers are left out and said so).

**Changed 2026-12-06 (user):** the table below is batch 3's. The triggers now follow speed, springs and knocks
(NOTES "Trigger feel by speed, springs and knocks"); boats feel as cars.

| Condition (first that applies) | Accelerate trigger |
|---|---|
| Not racing, paused, setting off | off |
| Airborne (wheels 0 and 3 not touching; a boat: `sphere[3].liquidDepth < 0`) | off |
| Boosting | vibration (freq 30, strength 90) |
| Water (boat) | light vibration (freq 12, strength 40) |
| Loose surfaces (sand / dirt / grass family, section 7) | resistance 80; deep ones 150 |
| Slippery (grip 500 surfaces) | off |
| Rumble strip (0x1e) | vibration (freq 20, strength 60) |
| Road | resistance 10 |

Brake trigger: resistance 30 on the road, 0 elsewhere. All triggers go off on pause, in menus, at the race's end, on
quit and on close.

*As built (batch 3, 2026-12-06):* `ps2_padfx::setTriggers(port, right, left, reason)` / `clearTriggers(port, reason)`
from `rc_padfx.cpp`'s race frame, sent by `applyTriggers()` in `ps2_host_gamepad.cpp` (after `applyLight()`).
DualSense (`SDL_GetGamepadType` = PS5): the 47-byte report when the bytes change (at most every 30 ms while an effect
runs, "off" at once), once after the gamepad is opened if a player drives it, "off" before it is closed and on quit;
a gamepad no player drives, or the setting off from the start, is never sent anything. The effect follows the car's
ground once it has been the same for three frames. Values as built:

| Condition (first that applies) | Accelerate trigger | Bytes |
|---|---|---|
| No human player, demo, menus, paused, countdown, finished, setting off | off | `05` |
| Air | off | `05` |
| Boosting (`powerUpCounter` > 0) | vibration 30 Hz, strength 90 | `06 1e 5a` |
| BoatWater | vibration 12 Hz, strength 40 | `06 0c 28` |
| Deep | resistance 160 | `01 00 a0` |
| Loose | resistance 80 | `01 00 50` |
| ShallowWater | resistance 40 | `01 00 28` |
| Bumpy | vibration 20 Hz, strength 60 | `06 14 3c` |
| RumbleStrip | vibration 35 Hz, strength 80 | `06 23 50` |
| Slippery | off | `05` |
| Road | resistance 10 | `01 00 0a` |

Brake trigger: resistance 30 (`01 00 1e`) on the road, off elsewhere (also while boosting). **Which trigger:** the
game's layout gives each action a DualShock 2 button (`playerVarG.player[n].keys`: 2 Accelerate, 3 Reverse, 4
Handbrake), the bindings give that button a gamepad control; the Accelerate effect goes to the trigger its button is
bound to, the Brake effect to Reverse's trigger, or the Handbrake's when Reverse is on none. **With the default layout
and bindings Accelerate is Cross on A and no trigger gets an effect**: bind Cross (and Square) to the triggers in Game
Options > Controls to feel them. Layouts 1 and 3 accelerate with the right stick: no Accelerate effect.

*As built (batch 3b, 2026-12-06):* the triggers drive by default (the analog throttle: the bindings' Accelerate
(analog) on the right trigger, Brake (analog) on the left, fed to the game's own analog throttle; README "Analog
triggers", NOTES.md "Controller enhancements, batch 3b"), so **which trigger** is now: the trigger Accelerate (analog)
is bound to, and Brake (analog)'s; only when an analog entry is on no trigger, the rule above for that side. With the
default bindings every layout has the Accelerate effect on the right trigger and the brake's on the left.

*Only while the triggers drive (GitHub issue 1, 2026-12-11):* a player who drives with Cross and Square kept stiff,
buzzing triggers they never pulled. So the analog throttle's triggers get the effects only while the player drives
with them (`triggersInUse()`, per player, kept for the session): a pull past 0.10 of Accelerate (analog) or Brake
(analog) (after the throttle's own dead zone) marks them in use at once; 3 s in all (180 ticks of 59.94 Hz game time)
of driving by other controls (the layout's Accelerate or Reverse button held, the keyboard included, or in layouts 1
and 3 the right stick past 0x28) with both triggers at rest frees them, and any pull starts that count again. Counted
while the player's own controls apply (the countdown included), not paused, not in the demo; the computer's driving
(`RC_TEST_AUTOPILOT`) never frees them. While free, the rule above goes on without the analog entries: a layout
button bound to a trigger still gives that trigger its effect, otherwise no resistance and no knock on the triggers;
the body rumble is unchanged. They start in use, so a trigger player feels the first pull exactly as before; after
a spell of button driving the first pull is free up to 10% of its travel, then the resistance comes with the next
padfx frame (one logic frame, about 17 ms, plus the pad's report). `RC_PADFX_LOG` logs `analog triggers in use
(pulled)` and `free (driven by other controls for 3 s)`, and the triggers line then names no trigger.

**Xbox impulse triggers:** the output is built (`SDL_RumbleGamepadTriggers` every 60 ms, 100 ms each, Motor Mash's
levels: a resistance under 40 nothing, else force / 255 * 0.45; a vibration strength / 255 * 0.7 on every other send),
behind `SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN`. **The hints were not changed**: SDL 3.4 reads Xbox pads through
XInput by default on Windows (RawInput and Windows.Gaming.Input are both off by default), which reports no trigger
motors, so by default an Xbox pad gets no trigger effect. Reasons in NOTES.md "Controller enhancements, batch 3".
`PS2X_XBOX_TRIGGERS=wgi` (Motor Mash's three hints) or `=rawinput` (`SDL_JOYSTICK_RAWINPUT=1`) switches the backend for
one run, for the user's trial with a real pad.

## 4. Rumble: surfaces, landings, events

Added on top of the game's own vibration (which stays exactly as the game sends it; the game's Vibration On/Off item
switches both off). Combined in `applyRumble()`: per motor the larger of the game's level and the current extra pulse,
times the strength setting; the extra pulses follow Motor Mash's rules (a weaker request than the running one is
dropped, none accumulate; `hi *= 1.6` with a 75% floor for the DualSense's weak right motor).

- Surfaces (speed at least a tenth of top speed): loose ground soft alternating ticks, deep ground a heavier drag,
  rumble strip left to the game (it already vibrates there), slippery a faint hiss, water a slow swell. Tuned by feel.
- Landing after at least 10 frames airborne: scaled by air time (Motor Mash's formula).
- Boost: a kick at the start, then a light buzz.
- Lap: a double tick; pickup collected: a light tap; hit: as the light bar's flash, by weapon.
- The game already rumbles for weapons fired, crashes and the rumble strip: not doubled.

**Menu haptics** (hooked in `amenu::sfxMove/sfxSelect/sfxBack` and `AMenuChangeMVAR`, which carry all front end and
pause menu feedback): move / value changed a light tick (.12 / .30, 70 ms), confirm a tap (.35 / .35, 70 ms), back a
lighter tap, car carousel turn a tick. Only to the pad that pressed.

*As built (batch 2, 2026-12-06):* **the user decided that races rumble exactly as the game makes them: no extra race
rumble at all** (no surfaces, landings, boost, laps, pickups or hits). What stays of this section: the host's
`rumble(port, lo, hi, ms)` with Motor Mash's skip and shaping rules and the merge in `applyRumble()` (per motor the
larger of the game's level and the running pulse, the pulse times the Menu haptics strength), used by the menu
haptics; with no pulse running the game's rumble goes out as before (same calls, same timings). The surface grouping
(section 7) is built and logged for the trigger effects (batch 3), and sends no rumble. Menu haptics as built: move and
value change (sliders too, from `AMenuChangeMVAR`, which plays no sound for them) .12 / .30 70 ms; confirm .35 / .35
70 ms; back .22 / .22 60 ms; a page that opens with no press in the last 200 ms (results, the pause menu) .25 / .25 60
ms; the carousel's turn (`p1Car` / `p2Car` changing on the same car select page) 0 / .45 110 ms on that page's pad. The
pad: the active menu's pad mask, else the pad `AMenuNewProcessInput` last took input from (a one-line hook), else
`lastHitPadG`. Off for a player whose game Vibration item is Off (`playerConfig[n].vibrationOnOff`).

## 5. Settings and menus

| settings.ini key | Range | Default | Row |
|---|---|---|---|
| `rumble` | 0-100 in 25s (0 = no extra rumble; the game's own vibration has its own item) | 100 | Rumble effects |
| `menu_haptics` | 0 / 1 | 1 | Menu haptics |
| `light_bar` | 0 / 1 | 1 | Light bar |
| `trigger_effects` | 0 / 1 | 1 | Trigger effects |
| `speaker` | 0-100 in 25s | 100 | Controller speaker |

Rows on the pause menu's Controls page (`PageControls`) and appended to the front end's Controller configuration page
beside the "Player n PC Controls" links, through `rc_enhance_menu.cpp`'s `kChoices` mechanism (with `poll()` extended
to that page). Changing Rumble effects plays a short test rumble; Controller speaker a short sound.
*As built (batch 2):* with no race rumble, `rumble` and the on/off `menu_haptics` became one setting, `menu_haptics`
0-100 in 25s (default 100, row "Menu haptics: Off/Low/Medium/High/Full"), the strength of the menu ticks; the
`rumble` key, `RC_RUMBLE` and the Rumble effects row are gone (an older file's `rumble=` is ignored, its
`menu_haptics=1` reads as 100). Changing the row plays a menu tick at the new strength on the pad that changed it.
*As built (batch 1):* the two strength rows show words, Off / Low / Medium / High / Full (0 / 25 / 50 / 75 / 100),
since the menu font may have no "%". Each key has an environment override for one run: `RC_RUMBLE`,
`RC_MENU_HAPTICS`, `RC_LIGHT_BAR`, `RC_TRIGGER_EFFECTS`, `RC_SPEAKER`. Only Light bar does anything yet; the test
rumble and sound come with their batches. *(Batch 4:* changing Controller speaker plays the menus' confirm sound at
the new volume on the pad that changed it; 0 opens no device.*)*

## 6. Steam Controller speaker

**Device:** the 2026 Steam Controller (28de:1302 wired, 1304 the puck; Bluetooth 1303 and the second puck 1305 to be
tried). SDL 3.4.20 cannot send its haptic reports, so as Motor Mash: open its vendor HID interface (usage page 0xFF00+,
`CreateFile` shared with SDL), mode report 0x86 (off then on, 200 ms apart; 8-bit mu-law at 8 kHz on the puck, 16-bit
on USB), audio report 0x88 (31 mu-law or 15 16-bit samples a pad, both pads the same), paced by the performance
counter on its own thread; back to mode off after 4 s of silence and on quit. `steamhap.h` ports almost as is
(MinGW: `-lsetupapi -lhid`).

**Sounds:** the game's own samples. When `BBTransferSRAM` uploads a bank (native code), the ADPCM bytes are still in
EE memory: copy them to a host cache keyed by SPU address. `sfxVarG.effectList[id]` gives each effect's address, size,
loop and rate (`dwMulti * 44100 / 4096`). Decoded to PCM on first use (the SPU2 emulator's `decodeBlock`, copied), kept,
resampled to 8 kHz with the play's pitch (`pitch * dwMulti >> 8`).

**Which sounds:** hooked in native `SfxPlay`: a play whose flags mark player n's car (`(flags & ~1) == 4`: crashes,
weapon fire, pickups, collisions) goes to player n's controller; the menu sounds (0x43-0x46) to the pad that pressed;
the start countdown and finish sounds to both. The engine: player n's engine loop (`pSounds->engine[0]`), its pitch
followed every frame, at a low volume under the one-shots (a loop kept alive while the game keeps it, as Motor Mash's
`sc_keep`). Four voices, mixed and clipped.

The Steam Controller still gets the ordinary rumble (SDL drives its pads for that); while the speaker plays, rumble
pulses on that controller are sent as haptic pulses (0x81) instead, so the two do not fight. To be checked by hand.

*As built (batch 4, 2026-12-06; NOTES.md "Controller enhancements, batch 4"):*
- A module of its own, `runtime/ps2_steamhap.h` / `ps2_host_steamhap.cpp` (not `ps2_padfx::speaker`), with a device
  and a thread per gamepad slot, so two players' controllers each get their own sounds. The interface: SDL's device
  path when it is the vendor interface, else looked for (on a puck, which has a vendor interface for each of its four
  controllers, the one of SDL's USB interface). Product 1302 gets 16-bit, 1303-1305 mu-law.
- Whose sound: not `(flags & ~1) == 4` (flag bit 0 is the camera, and ambient sounds use 4 too) but the position
  `RevSfxPlay3D` is given: inside a human player's car object, and in split screen only the play for that player's
  camera. A pickup taken (0x1a) and the last lap (0x37) are `SfxPlay` calls without a position: their two call
  sites name the car. Position-less one-shots in a race (the start count, the mega weapon) go to every player.
- Loops in general (engine, rolling, skid, scrapes), not only the engine: followed while the game's play lives, the
  engine at 0.22 of a one-shot's gain (`RC_SPEAKER_ENGINE=0` leaves it out).
- Rate: the chip's 48,000 / 4096 a pitch unit, not 44,100. Averaging when stepping down to 8 kHz.
- Not built: rumble as 0x81 pulses while the speaker plays (SDL's 0x80 rumble reports go on as before; unknown how
  the controller mixes them with audio). A dry run for tests (`PS2X_STEAMHAP_DRYRUN`).
- Not tried on a controller yet.

## 7. Tables made for RC (data, no game art)

- **Car colours:** 19 car types plus the alternative paint, as RGB. Made once from in-process screenshots of the car
  select carousel (each car's dominant body colour), then reviewed by the user as a sheet of swatches beside the cars.
- **Surfaces:** the material ids grouped by sound and grip (object2.cpp's rolling-sound choice and `mtlG`'s grip):
  road; loose (sample 0x22 / 0x24 groups); deep (0x23 / 0x25); slippery (grip 500); water; rumble strip. Named by
  listening to the samples and logging the material under the wheels on each level (`RC_PADFX_LOG=1`).
  *As built (batch 2, 2026-12-06):* `padfx::surface(port)` (`rc_padfx.h`), logged, no rumble. Groups: Road (the
  rest: concrete, carpet, decks, rock), Bumpy (02, 10, 11: flagstones and cobbles, wooden boards; added, since the
  game gives them their own rolling sound), Loose (03, 04, 08: dirt, paths), Deep (06, 0b, 0d, 14: sand that keeps
  tyre marks), Slippery (05, 0e, 23: low grip), ShallowWater (0a, 12, 13, 45), RumbleStrip (1e), BoatWater (a boat in
  the water), Air (wheels 0 and 3 both off the ground; a boat with `liquidDepth < 0`). A car's group is the majority
  of its touching wheels, a tie to the first of Deep, ShallowWater, Slippery, Loose, Bumpy, RumbleStrip. Named from a demo survey of 22 levels and in-process screenshots;
  the table and evidence are in NOTES.md "Controller enhancements, batch 2". Tuned by feel in batch 3.

## 8. Batches (Opus), each with its check

1. **API, light bar, settings rows.** `ps2_padfx.h`, the host composer for the LED, `rc_padfx.cpp` (race / menu /
   pause / car select / countdown / finish / boost / pickup / hit / lap), the five settings and rows, the car colour
   table. *Check:* `RC_PADFX_LOG=1` logs every colour sent; SDL virtual DualSense (`PS2X_SDL_VIRTUAL_PAD_TYPE`) records
   the LED calls through a demo race and a scripted menu walk; settings round-trip; the user's hand test.
   *Built 2026-12-03* (NOTES.md "Controller enhancements, batch 1"); where it differs from the above, marked "As built".
   The car colour table was measured with `RC_UNLOCK_ALL=1` (`decomp/rc_unlock.cpp`, a test aid: the game's own
   all-cars and all-tracks cheats). Virtual pad type `ps5` added for the check.
2. **Rumble and menu haptics.** Event and surface pulses, landing, merging with the game's vibration, menu hooks.
   *Check:* `PS2X_RUMBLE_LOG` through a driven race (autopilot) and a menu walk; the surface log per level.
   *Built 2026-12-06* (NOTES.md "Controller enhancements, batch 2"), changed by the user's decision: no race rumble
   (the game's own, unchanged); the host rumble API and merge, the menu haptics with one 0-100 setting, the surface
   grouping logged for batch 3.
3. **Triggers.** DualSense effect reports, then the WGI trial for Xbox impulse triggers. *Check:* the virtual
   DualSense receives the effect bytes; Xbox: the user's pad, before and after the hint change.
   *Built 2026-12-06* (NOTES.md "Controller enhancements, batch 3"): the DualSense effects; the impulse-trigger
   output behind SDL's capability, with the hints left as they were (an opt-in `PS2X_XBOX_TRIGGERS` for the trial).
   **3b** *(built 2026-12-06, NOTES.md "Controller enhancements, batch 3b")*: race controls and menu controls
   separate (the bindings only while driving, a fixed standard mapping elsewhere), the analog trigger throttle and
   the new gamepad defaults with the settings migration, the trigger effects on the analog triggers, and the pause
   Controls page's row fix.
4. **Steam Controller speaker.** HID path, bank capture, decoder, mixer, hooks. *Check:* decoded effects written to
   WAV and listened to; the HID writes logged; the user's controller.
   *Built 2026-12-06* (NOTES.md "Controller enhancements, batch 4"; section 6 "As built"): checked on a dry-run sink
   (reports and the mixed stream to files) and by measuring the decoded WAVs; not listened to, and no real
   controller yet.
5. **Docs, release notes.** README's controls section, NOTES, release notes for v0.3.

Nothing here touches the renderer, the oracle's functions' results (the hooks only read game state; `SfxPlay`'s and
`BBTransferSRAM`'s behaviour is unchanged) or the recordings.
