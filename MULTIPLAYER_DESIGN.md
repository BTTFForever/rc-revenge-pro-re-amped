# Multiplayer: up to 4 players on one screen, then online

Status: study and plan (2027-01-01); stages 1 and 2 built the same day (NOTES.md "More than two players, stage 1", "Three and four players, stage 2"). The study read the code and the notes of earlier checks; no
game was run for it. Points marked **(check)** are expectations to be tested, not findings.

Asked for by the user: split screen for up to 4 players, then online play "done properly so each player only sees their
screen the same way they do in single player", with the players' names floating above the cars in races.

**Paused by the user on 2027-01-02** after stage 3, for one game from both discs (`ONE_VERSION_DESIGN.md`). Decided: up to 8 people in an
online race. Stage 4 is next when it goes on.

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
cheap; anything with a shape or letters needs a new picture or the font. Chosen by the user (2027-01-01): people get a larger round badge in their
player colour with their first letter, the same colour as the name above their car; computer cars stay small dots, each in its
own car's colour (the paint colours `rc_padfx.cpp` has for the light bar, all 19 cars and their second paints; the game's own
`uiRibbonColour` is the aerial tip's, and its last four cars only repeat the first one's). Small car pictures were considered: a marker is only a few pixels wide, and two players may choose the same car.

**Files.** Saves, tracks and settings.ini keep loading: the save's two player settings stay as they are, and players 3 and up
keep theirs in settings.ini.

## 3. Split screen for 3 and 4

- 4 players: quarters. 3 players: three quarters, and the fourth shows the course map and the order of the race.
- 2 players: unchanged, both layouts. The Horizontal / Vertical setting is for them alone; with 3 and 4 it does not matter
  (user, 2027-01-01).
- The menu (user, 2027-01-01): Multiplayer Race opens Local and Online. Local has 2, 3 and 4 players. Online shows "Not ready
  yet" until stage 4, and must not be in a release like that.
- A quarter has the full screen's shape, so the view is as wide as in single player, unlike the two halves.
- HUD: each quarter's panels at the screen's outer corners: the left-hand players' at the far left, so the map in the middle covers
  none (user, 2027-01-01); one map and one countdown for everyone (the rule the user chose for
  two players).
- The computer's cars fill up to 8, as set in Game Setup.
- Choosing cars: one after the other at first, with the menus the game has. All at once is a later nicety.
- Sound: every view listens, each sound takes the nearest listener **(check: how the two are mixed today)**.
- Paints (user, 2027-01-01): every car needs a third and a fourth one. The disc has two a car (the model and its `altRendObj`,
  `CarListConstructDaemon`), and every later car of the same kind takes the second, so three people in one car cannot be told apart. Plan: recoloured
  copies of the two paints' textures made as the race loads, turning the hue of the painted parts and leaving tyres, glass and metal; chosen
  for each of the 19 cars (black and white ones need a colour put in, not turned) and for their boats. No new files from the disc's
  art are shipped. People get the free paints first, the computer's cars after them. The light bar, the map's dots and the names take
  the same colours. Built in stage 3 (NOTES.md "Four paints a car"): the pixels are shared and only the palettes are new, so a paint costs
  a copy of the model and a few hundred bytes of texture memory.
- Gamepads: one per player, the keyboard for one of them. The pause menu answers whoever paused. An unplugged gamepad pauses.

**Speed (measured at the end of stage 2).** Four pictures with 8 cars at 1920x1080 on an RTX 2070 SUPER: 145 pictures a second or more on levels 5, 6
and 18; level 14 holds 120 but for a moment. No work on speed is needed before stage 3.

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

**Several people on one PC (user, 2027-01-01).** An online race may have 1 to 4 players on each PC. A PC draws one picture for each of
its own players: one person sees the full screen as in single player, two the halves, three or four the quarters. So players and
views stay two different things everywhere: a player has a place in the whole race (0 to 7), a view belongs to one of this PC's
players. `players::views()` and `viewOf()` count every person as local today and must ask which are here; the lobby gives each
PC as many places as it brings players, and the count of 8 cars holds for everyone together.

**Who can play together.** The same build, checked on joining with a plain message. Either disc: a USA and a Europe copy
race each other, because what the race reads from the discs is the same (2027-01-03; NOTES.md "One game, whichever disc"). The game sends no disc data.

**Joining.** The host picks the track, laps, pickups, Reverse / Mirror and computer cars; everyone picks a car and a name; all
ready starts the race. A player who leaves is driven by the computer to the end. After the race, back to the lobby.

**Reaching each other.** Most home routers do not let strangers in. In order:
1. Same home network, and by address (or through a virtual LAN such as players already use). Needs no server. **Enough for now**
   (user, 2027-01-01).
2. Later, if wanted: an invite code. Needs a small always-on server that introduces the PCs to each other; for some connections (many mobile ones
   and some home ones) the race must also pass through a server. That costs a little money and upkeep and is the user's
   decision then. Library candidates are looked at then, with their licences.

**As built (2027-01-02, `decomp/rc_net.*`, `rc_online.*`, `rc_online_menu.h`).** Step 1, lockstep, as a star: everyone talks to the
host over UDP (port 5510, `RC_NET_PORT`), the host passes the presses on.
- What travels is one `net::Drive` a player a tick: the buttons as the game reads them, before Mirror and the weapon keys, and the sticks.
  Each packet repeats what has not been confirmed, so a lost one costs nothing when the next arrives in time.
- A press is used `delay` ticks later: 2, more by the round trips of the two slowest guests and their unevenness, measured in the lobby.
- The race's clock is 59.94 ticks a second on every PC (`online::due`); up to 8 ticks in one picture to catch up, the pace within 5% to stay
  together. A PC that draws slower than that gives its presses for several ticks at once, so the others do not wait for it.
- Car n is player n's on every PC. The fly-by ends for all at one tick. A player who is gone is driven by the computer from a tick the
  host names. When the host goes the race is over.
- Every 64 ticks the PCs compare the cars' places and the random numbers; "The PCs disagree about this race" when they differ.
- Joining needs the same program file (its checksum); either disc.

**What made two PCs differ**, found by comparing every tick of two games:
- New blocks of the game's memory held what was there before, and a car's object has fields nobody sets but the computer's driving reads.
  Online a block starts empty (`mem.cpp` `onlineClear`). Offline it is as it was.
- The cars' sound routine also ends the oil under a car, and did not run while paused: a PC with its pause menu open kept a car slipping.
- The trigger boxes, the camera and the vibration asked for "player 1" and "player 2" where they meant a picture or a pad.
- The animated scenery moved on in the draw (`TSORender`), and on tracks 5, 6, 12, 17, 18 and 24 cars can hit a part of it. A PC that left
  out a picture to catch up had it one tick behind. A tick without a picture now moves it too (`RcSceneryUndrawn`, `tso.cpp`).
- The game has a second random sequence (`RandomGetND`) that it never starts again for a race. It decides the rockets in a pickup (1 or 3), when
  the computer fires a bouncy bomb, the swapped steering and when the pickups appear. A copy left at the main menu for half a minute plays the
  demo race, which moves it on, so that PC raced another race against computer cars that fired other weapons (the user's first try, 2027-01-02;
  repeated through the menus 2027-01-03). Online the race's seed starts it too (`online::seedRace`), and the checksum every 64 ticks holds it.
- Stack words, registers and memory fragments the original reads without setting them (a touch without depth between two cars, a weapon's radius):
  online they start as 0 (`g_cleanStack`, rc_decomp.h). Junk put there on one PC changed no race tried, so this is a precaution.
- Players 1 and 2 kept the steering and throttle ramps of their last race. Online `PlayerInit` clears them.

One difference is left on purpose: a car near this PC's camera can have its wheels' shadow heights (wheel +0x40) from a moment later for a tick
or two. Only the drawing reads them; the second hash of the P lines shows it.

**What eight people found** (2027-01-03, eight copies on one PC that rammed each other and fired all the time, with delay and loss): the host froze
after 13 seconds. The packet the effects' triangles go into (`gRdrPolyClass`, 512 KB) has no check of its end in the original, and what did not
fit went over the heap behind it. It can happen in any race with enough effects in front of one camera. Now a packet three quarters full is replaced by
one of twice the size, and a triangle that does not fit is not drawn (`rdr.cpp` `bufferHasRoom`; `RC_TEST_POLY_KB` plays a smaller one). A game that stops
while its network goes on also kept everyone waiting for good: the host gives a guest's car to the computer after 20 seconds, and now a guest whose host
stopped leaves after 25 (`Why::HostStuck`).

**Safety.** Everything from the network is treated as hostile: fixed sizes, checked ranges, no files accepted, names cut to length
and to the font's letters. Track Editor tracks are left out at first, because they would mean loading a stranger's file. The host sees
players' addresses, as in any direct game; the menus say so.

## 5. Stages

Each ends with the corpus passing in both versions (one and two players unchanged), and something to try.

1. **Players and views taken apart.** No visible change. Pads, players, cameras and the per-view state widened; `playerType`
   tests replaced by "is it a person", the sound numbers mapped. Done when the corpus is unchanged.
2. **3 and 4 player split screen, playable.** Quarters, race end and results for everyone, car choice, gamepads. Then the speed is
   measured.
3. **Split screen finished.** Built 2027-01-01 (NOTES.md "Split screen finished, stage 3"). A third and fourth paint for every car (section 3), the fourth quarter for 3 players, names above cars, the map's markers, rumble and
   lights, Track Editor races, documents.
4. **Online on a home network.** Built 2027-01-02 (above, and NOTES.md "Online races"). Ticks from the count, seeds, the lockstep, a lobby, names, checksums. Tested first as two to four
   games on one PC with planned delay and loss.
5. **Online over longer distances.** By address or a virtual LAN; not waiting (rollback) if the measurements allow.
6. **Polish.** Leaving and rejoining the lobby, cups online, Track Editor tracks if wanted.

Online needs two real PCs, in two homes, before it is called done; one PC cannot show that.

## 6. Decisions for the user

- What fills the fourth quarter with 3 players: built as planned, the map and the race order; for the user to look at.
- Decided 2027-01-01: the map's markers (section 2): lettered badges for people, dots in the car's own colour for the
  computer's cars. Built in stage 3.
- Before stage 4: whether online is up to 4 or up to 8 people (planned: 8, as many as there are cars).
- Which release each part goes into.

Decided 2027-01-01: pausing online does not stop the race; home network and addresses only, no server for invite codes for now.
