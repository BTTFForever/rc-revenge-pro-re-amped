# Multiplayer: up to 4 players on one screen, then online

Status: study and plan (2027-01-01); stage 1 built the same day (NOTES.md "More than two players, stage 1"). The study read the code and the notes of earlier checks; no
game was run for it. Points marked **(check)** are expectations to be tested, not findings.

Asked for by the user: split screen for up to 4 players, then online play "done properly so each player only sees their
screen the same way they do in single player", with the players' names floating above the cars in races.

## 1. What the game has today

**Two players, in fixed pairs.** Nearly everything about a second player is an array of two or an "if player 1 else player 2":

| What | Where | Today |
|---|---|---|
| Pads | `inputVarG`, `decomp/src/input.cpp`, `ps2_host_input.cpp` (`kPadPorts`), `rc_padfx` (`kPorts`) | 2 ports; no multitap in the game, the `INPUT_MULTITAP_*` names only pick the port |
| A player's input, keys | `playerVarG.player[2]`, `PlayerInit`, `PlayerGetInput` (ai.cpp) | 2, key numbers +0x10 for player 2 |
| Cameras | `cameraVarG.camera[2]`, 0x5b8 bytes each, `pCamera` straight after them | 2 |
| Whose car | `_sObject.playerType`: 0, 1, and 2 for the computer | tests like `< 2`, `== 2`; also added into sound numbers (`playerType + 4`, `+ 0x18`, `+ 0x44`, `+ 0x58`) |
| Pictures | `MainGameProcess` draws window 0, then again for window 1; `SetFrameWindow`; `splitScreen` is a yes/no byte, `iWhichSplitScreen` 0 or 1 | 2 halves, over-under or side by side (`rc_split`) |
| Kept per view | the HUD, several effects (visfx6, visfx7, visfx12, `rc_vfx_pace`), `shape.cpp`'s double buffers, smooth motion's cameras | 2 |
| Race end, start boost | `player1CameIn`, `player2CameIn`, `startBoostOn[2]`, `AIDoRaceOrder` | 2 |
| Car choice | `p1Car`, `p2Car`, the two-player Vehicle Select menus, `MainSetCarsRemoveDuplicates` | 2 |
| Player settings | `playerConfig[2]` in the memory card's save | 2 |

Cars in a race: at most 8 in all, players included.

**What helps.** All of this is our own C++ now, and tables have been moved out of their PS2 places before (`rc_cars.h`'s
extension block). The sound listeners and the cameras go through a base and a stride.

**What matters most for online play is already true:**
- The same start and the same inputs give the same race, exactly, under the test clock (NOTES "The reference corpus").
- What the cameras see does not change a race (NOTES "A race no longer depends on the view"): checked on all 24 levels at
  three aspect ratios, every car's whole physics state at every tick. Two PCs can look at the same race from different cars.
- The random numbers of the pictures and sounds are apart from the race's (`rc::prand`).
- The race's logic ticks at a fixed 59.94 Hz and the physics every 20 ms in both versions.

## 2. The shape of it

**Players and views become two different things.** Today "player 2" and "the second picture" are one number.
- A **player** (0 to 7) is a person's car: inputs, name, car choice, place, start boost.
- A **view** (0 to 3) is a picture on this PC: a camera, a part of the screen, a HUD, a listener. A view follows one player.

Split screen is 1 to 4 players and as many views. Online is up to 8 players and one view, drawn as in single player. The
player tables are widened to 8 once, so online does not widen them again.

**Names.** A name above each other player's car: hidden behind hills and buildings (or faded), fading with distance, kept a
readable size, never above your own car in your own view. Online always; in split screen an option. The option belongs on
Display (it is layout on the screen). Names use the game's own font, so they are limited to the letters it has.

**The map's markers.** Today one dot picture per car (`HudBottomLeft`, `hud.cpp`): every computer car green, every player
flashing yellow and grey. The user wants the cars told apart. Each marker's colour is a number in the code, so colours are
cheap; anything with a shape or letters needs a new picture or the font. Proposed: people get a larger round badge in their
player colour with their first letter, the same colour as the name above their car; computer cars stay small dots, each in its
own car's colour (the paint colours `rc_padfx.cpp` has for the light bar, all 19 cars and their second paints; the game's own
`uiRibbonColour` is the aerial tip's, and its last four cars only repeat the first one's). Small car pictures were considered: a marker is only a few pixels wide, and two players may choose the same car.

**Files.** Saves, tracks and settings.ini keep loading: the save's two player settings stay as they are, and players 3 and up
keep theirs in settings.ini.

## 3. Split screen for 3 and 4

- 4 players: quarters. 3 players: three quarters, and the fourth shows the course map and the order of the race.
- 2 players: unchanged, both layouts.
- A quarter has the full screen's shape, so the view is as wide as in single player, unlike the two halves.
- HUD: each quarter's panel at the quarter's own corners; one map and one countdown for everyone (the rule the user chose for
  two players).
- The computer's cars fill up to 8, as set in Game Setup.
- Choosing cars: one after the other at first, with the menus the game has. All at once is a later nicety.
- Sound: every view listens, each sound takes the nearest listener **(check: how the two are mixed today)**.
- Gamepads: one per player, the keyboard for one of them. The pause menu answers whoever paused. An unplugged gamepad pauses.

**Speed (check).** Four pictures cost up to four times the track drawing on the game's own thread. Two players run well today;
four on the heavy levels (6, 14, 18) is measured at the end of stage 2, before the looks are polished.

## 4. Online

**Every PC runs the whole race; only the buttons travel.** All PCs start from the same seed and settings and apply the same
inputs at the same tick, so cars, weapons and the computer's drivers agree without being sent. Little is sent, and nobody's
car jumps about from corrections. The other way, one PC in charge that sends out positions, needs no exact repetition, but
bumps and weapon hits disagree between screens, which hurts in this game.

Two steps:
1. **Wait for everyone** (lockstep). Each input is used a few ticks after it was pressed, so the others have it in time. Good on
   a home network and with players near each other; over long distances the delay is felt in the steering.
2. **Do not wait** (rollback). Your own car answers at once, the others are guessed from their last input, and when a guess was
   wrong the race is taken back a few ticks and run again before the next picture. It needs a fast way to keep and put back the
   race's state, and to run ticks without drawing or sound. Whether the state is small enough and ticks are cheap enough is
   measured first **(check)**. The old save states do not serve: loading one in a race freezes the game.

**What must be made firm first:**
- Game time in an online race comes from the tick count, not the PC's clock: the physics and the logic run in the same order
  on every PC at any frame rate; between ticks the game only draws.
- Seeds come from the host (`srand` at the level load takes a timer today).
- The system's `sin`, `cos` and the like may differ in the last digit between Windows versions and processors. The physics uses the
  game's own; `VU.cpp` and `LibC.cpp` still call the system's. Either they are shown not to reach the race or they get our own
  version. (The Android work met the same problem in the pictures.)
- A checksum of the cars goes along every second or so. If two PCs disagree, the game says so and keeps a log, rather than
  letting two different races run on.
- Nothing may stop the race's clock on one PC only. Pausing online opens the pause menu over the running race, to change options
  or quit, and the race goes on behind it (user, 2027-01-01); a lost focus does not pause, a slow PC falls behind and catches up, or the others wait briefly.

**Who can play together.** The same build and the same disc version: USA with USA, Europe with Europe (their data differ). This is
checked on joining, with a plain message. The game sends no disc data.

**Joining.** The host picks the track, laps, pickups, Reverse / Mirror and computer cars; everyone picks a car and a name; all
ready starts the race. A player who leaves is driven by the computer to the end. After the race, back to the lobby.

**Reaching each other.** Most home routers do not let strangers in. In order:
1. Same home network, and by address (or through a virtual LAN such as players already use). Needs no server. **Enough for now**
   (user, 2027-01-01).
2. Later, if wanted: an invite code. Needs a small always-on server that introduces the PCs to each other; for some connections (many mobile ones
   and some home ones) the race must also pass through a server. That costs a little money and upkeep and is the user's
   decision then. Library candidates are looked at then, with their licences.

**Safety.** Everything from the network is treated as hostile: fixed sizes, checked ranges, no files accepted, names cut to length
and to the font's letters. Track Editor tracks are left out at first, because they would mean loading a stranger's file. The host sees
players' addresses, as in any direct game; the menus say so.

## 5. Stages

Each ends with the corpus passing in both versions (one and two players unchanged), and something to try.

1. **Players and views taken apart.** No visible change. Pads, players, cameras and the per-view state widened; `playerType`
   tests replaced by "is it a person", the sound numbers mapped. Done when the corpus is unchanged.
2. **3 and 4 player split screen, playable.** Quarters, race end and results for everyone, car choice, gamepads. Then the speed is
   measured.
3. **Split screen finished.** HUD in quarters, the fourth quarter for 3 players, names above cars, the map's markers, rumble and
   lights, Track Editor races, documents.
4. **Online on a home network.** Ticks from the count, seeds, the lockstep, a lobby, names, checksums. Tested first as two to four
   games on one PC with planned delay and loss.
5. **Online over longer distances.** By address or a virtual LAN; not waiting (rollback) if the measurements allow.
6. **Polish.** Leaving and rejoining the lobby, cups online, Track Editor tracks if wanted.

Online needs two real PCs, in two homes, before it is called done; one PC cannot show that.

## 6. Decisions for the user

- Before stage 3: what fills the fourth quarter with 3 players (planned: the map and the race order).
- Before stage 3: the map's markers (section 2).
- Before stage 4: whether online is up to 4 or up to 8 people (planned: 8, as many as there are cars).
- Which release each part goes into.

Decided 2027-01-01: pausing online does not stop the race; home network and addresses only, no server for invite codes for now.
