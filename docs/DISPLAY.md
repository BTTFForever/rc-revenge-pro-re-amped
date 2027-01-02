# Display and game settings

[Back to the README](../README.md)

The screen settings are in **Game Options > Display** (the game's Screen Adjust page, which moved the picture on a TV, is replaced; "Affichage", "Anzeige", "Pantalla" in the other languages) and, below it, **Game Options > Graphics** ("Graphismes", "Grafik", "Gráficos"); the settings themselves are in English. The race's pause menu has the same pages under **Game Options**. Changes apply at once, mid-race too, and are saved to `%APPDATA%\rc-revenge-pro\settings.ini`.

## Settings

### Display: what is on the screen and how it is laid out

| Setting | Choices | What it does |
|---|---|---|
| Screen mode | Window, Borderless, Exclusive | Window: the size of the Resolution. Borderless: the whole monitor (F11 toggles too), whose own mode stays, the picture scaled to it. Exclusive: the monitor switched to the Resolution, if it has it in its own shape; else as Borderless |
| Resolution | Auto, 480p to 2160p, Original PS2 | The size the picture is drawn at, on both renderers. Auto: the window's or monitor's. Original PS2: 640 x 480 |
| Aspect ratio | 4:3, 16:9, 16:10, 21:9, Auto | Hor+ widescreen: the 3D view widens, nothing is stretched. Auto follows the window (in fullscreen the monitor), live while it is resized, from 4:3 up to 32:9; a narrower or wider one gets black bars. Saved as `aspect` (4:3, 16:9, 16:10, 21:9, auto) |
| HUD and menus | Corrected, Stretched | In widescreen: HUD pinned to the screen's corners (in split screen each half's, to the screen's sides), the Track Editor's panels at the screen's left and right edges and menus kept in shape (pillarboxed), or the original layout stretched |
| HUD scale | 1.0x to 0.5x | The race HUD smaller, each part shrunk toward its own corner or edge (position and laps top right, speedometer bottom right, map bottom left, the weapon and the wrong-way sign toward the edge nearest them; in split screen toward its own half's corners). For big high-resolution screens. Saved as `hud_scale` (100 to 50) |
| Menu scale | 1.0x to 0.5x | The menus smaller (front end, pause menu, results), toward the screen's centre, their key hints toward the bottom. Saved as `menu_scale` |
| Split screen | Horizontal, Vertical | Two-player races: player 1 above player 2 (the PS2's), or player 1 on the left half and player 2 on the right. Side by side, each half's view is zoomed out a little (its horizontal view narrower and its vertical view taller by the same factor, about 0.7 in 4:3 and 0.8 in 16:9; nothing stretched), each player's position, laps and speed at the screen's outer edge (player 1's HUD mirrored), the weapons at the inner edges and the map at the bottom of the line between the halves. Changes apply mid-race too. Saved as `split` (horizontal, vertical); `RC_SPLIT` overrides it |
| Names above cars | Off, On | Races of several people: P1 to P4 above the other players' cars, in the players' colours. Saved as `player_names` (0, 1) |
| Button prompts | PS2, Match controls, Off | The button pictures and button names in the menus (the key hints "Back", "Select", the controller layout pages' "R1 button" and "left analog stick", the Track Editor help's "L2 button" and "START menu"): the PS2's; what the control is bound to on the device you used last (a PlayStation-style gamepad keeps the PS2 shapes and L1/R2 names, other gamepads show A/B/X/Y in their colours or RB, LT, Start, the keyboard the key's name; the arrows and the stick wording stay while they are on the d-pad and sticks or the arrow keys; player 2's bindings on player 2's layout page and in the race's pause menu when player 2 paused); or Off: no key-hint line, and the buttons named by place in each language ("bottom button", "right trigger button", "the pause menu"). Saved as `button_prompts` (ps2, match, off) |
| Loading screens | Original, 2 seconds | How long a loading movie stays on screen: as short as the load (often a few frames), or at least 2 seconds (the default; a longer load is not slowed). Saved as `loading_screens` (original, 2s); `RC_LOADING_SCREENS` overrides it. The intro, splash screens and movies are always shown at 4:3 with black bars, whatever the aspect ratio. In the intro Cross goes on to the next screen and Start skips the rest, the Acclaim movie included |

### Graphics: how the picture is drawn, its quality and its smoothness

| Setting | Choices | What it does |
|---|---|---|
| Renderer (next start) | Vulkan (Native), OpenGL (Emulated) | Vulkan (Native) (the default): the native renderer, which draws the game's 3D and 2D on the graphics card from the game's own data. OpenGL (Emulated): the emulation of the PS2's graphics chip, which stays in the game: the fallback, and the reference the native renderer is checked against. Applies at the next start. If Vulkan cannot start (no Vulkan driver, no suitable device), the game uses OpenGL for that run by itself and keeps the setting, so the next start tries Vulkan again. Saved as `renderer` (vulkan, opengl); `RC_RENDERER=vk|gs` overrides it for a run |
| Frame rate | 60, 90, 120, 144, 165, 240 | Races run up to this rate (match your screen), and with Smooth motion on the menus too; game speed and timing unchanged (the game's logic keeps its 60 Hz ticks, 50 in Europe; the extra pictures are drawn between them). Saved as `race_fps` |
| Smooth motion | On, Off | Cars, wheels and camera drawn between the game's 50 Hz physics steps, and the levels' animated objects (creatures, trees, machines) between their key frames, mostly 30 a second: even motion at any frame rate (also at 60). In the menus (above 60/50 Hz): the fly-by camera, the turntable and podium cars and the animated scenery drawn between the menus' 60 Hz ticks (the 2D menus themselves step at 60, as on the PS2). Off: the menus keep the original rate |
| V-Sync | Off, On, Adaptive | The window's swap interval. With it on and the frame rate equal to the screen's, the game keeps in step with the screen, so pictures are hardly ever repeated or skipped. Adaptive: a late frame tears instead of waiting for the next refresh |
| Variable refresh | Off, On | For a VRR (FreeSync/G-SYNC/Adaptive Sync) screen: each new picture is shown when it is ready, races (and with Smooth motion the menus) capped 3 below the screen's rate (141 on 144 Hz); with Smooth motion off the menus show at the game's 50/60 Hz without judder. On Windows the picture is presented through a DXGI flip-model swap chain, so borderless fullscreen gets variable refresh without changing the graphics driver's OpenGL present-method setting |
| Anti-aliasing | Off, FXAA, 2x, 4x | The game is drawn at the size of its picture in the window or on the monitor (inside the black bars, recomputed when the window, fullscreen, monitor or aspect ratio changes). FXAA smooths edges after drawing (cheap); 2x and 4x draw at 1.41 and 2 times that size per axis and filter down (sharper edges and textures, more GPU time: 4x is four times the pixels). Saved as `antialias` (off, fxaa, 2x, 4x) |
| Texture filter | Original, Nearest, Anisotropic 2x to 16x | The 3D world's textures: the game's bilinear, nearest, or anisotropic filtering (2 to 16 samples per pixel spread over its footprint in the texture) for ground, walls and floors seen at a distance or at a grazing angle; 16x is costly at 4K with 4x anti-aliasing. Saved as `texture_filter` (original, nearest, aniso2, aniso4, aniso8, aniso16) |
| Text and HUD filter | Original, Sharp, Nearest | How text, the HUD and the menus are filtered: the game's (soft), sharp bilinear (crisp at any window size, edges one pixel soft) or nearest (blocky). Saved as `hud_filter` (original, sharp, nearest) |

## Window-based render resolution

The PS2 game draws half-height fields (640x224 in the USA version, 640x256 in Europe) and the old integer scale stretched them 2x vertically. The picture is now drawn at the full size it takes up in the window or on the monitor, so vertical detail is no longer halved. Details: NOTES.md "Window-based render resolution and anti-aliasing".

## Renderer: Vulkan and OpenGL

The native Vulkan renderer is the default. It draws from the game's own draw data, so the emulated graphics chip and
its thread are not running; the picture features (resolution from the window, anti-aliasing, the texture filters, no
black border, 4:3 movies) are the same on both renderers. **Game Options > Graphics > Renderer** switches to OpenGL (Emulated) at the next
start (the emulated chip, as in 0.3), for a graphics card or driver that has trouble with Vulkan. When Vulkan cannot
start at all, the game starts on OpenGL by itself and says so in `session.log` (`Vulkan could not start`); the setting
is left as it was.

**A graphics card too slow for the settings.** On Vulkan, when the card needs longer to draw a frame than the frame
rate allows (8.3 ms at 120), the game steps the anti-aliasing down (4x, 2x, FXAA, off) and then the render
resolution (to 75%, then 50% of the window's), one step at a time, until it keeps up; when the card has had plenty of
room for a while it steps back up, never above your settings. Your settings are not changed, and each step is written
to `session.log` (`[vk-guard]`). Without this a too-slow card fell behind, and the picture dropped to a few frames a
second instead of the frame rate easing off. 4x anti-aliasing draws four times the pixels: at 120 fps it is heavy
even for a fast card on the busiest tracks (NOTES.md "Vulkan as the default").

## No black border

the PS2 game leaves a 3-pixel edge round its picture unpainted (a TV's overscan hid it; a
monitor shows a black frame). The 3D view is shrunk by 2.5% about the screen's centre so the whole camera view lands
inside that edge, and the window shows the picture with the edge cropped: the screen is filled and nothing of the 3D
view is lost (the 2D overlay, HUD and menus, comes out 2.5% larger). `RC_OVERSCAN=0` shows the PS2's picture with its
border; `RC_FULL_FRAME=1` instead draws the 3D over the whole frame, which shows geometry the game squashes into the
first lines (the reason for the border).

## Cars in a race

the game's own **Game Options > Game Setup** page sets the number of cars, "Single race Number of
Cars" (2 to 8, as on the PS2) and "Multi-player Number of Cars" (the PS2's 2 to 6, now up to 8). Track Editor races
follow the same two counts. The counts stay on the memory card as before as long as they are within the PS2's ranges;
once a two-player count above 6 is chosen, both are kept in the settings file (`cars_single`, `cars_multi`; 0 means the
memory card's) and the memory card gets 6, so a save stays usable on a PS2. `RC_CARS_SINGLE=<2..8>` and
`RC_CARS_MULTI=<2..8>` override them for one run. Details: NOTES.md "Car limits".

## Pause menu

In a race, the pause menu keeps the race's own items (Resume,
Restart, Quit or Quit Championship, Show Track Directions) and has one **Game Options** item mirroring the front
end's: **Audio Setup** (the music and effects volume bars, applied at once, and Audio latency: Low keeps 5 ms of sound
queued ahead instead of 10, also in the front end's Audio options; [Sound](AUDIO.md) has what that means), **Display**, **Graphics**, **Controls** (vibration,
Player 1/2 PC Controls) and **Debug Menus**. Not in the pause version: Game Setup (laps, weapons, number of cars: set
before a race), Sound Mode (applied by the front end only), the controller layouts ("Define Player n Controls", pages
of the front end), Load/Save Game, Load Track and Credits. Changes apply at once, mid-race too. **Back** (Triangle in the menus' standard
layout) goes up a page, and from the first page resumes the race, for the player who paused.

## Debug menus and cheats

Game Options (and the pause menu's Game Options) also shows the developers' **Debug Menus**, left hidden on the disc. Apart from Mirror
Mode (the game's normal mirrored tracks), its items are not connected to anything in the released game.

Game Options > Cheats... has the game's own cheats as switches: Every vehicle, Every track, Reversed tracks, Mirror mode and Every championship (settings.ini `cheat_*`; `RC_UNLOCK_ALL=1` turns on the first four for one run). They apply at once, switched off lock again at once, and are never written to the memory card.

## USA and Europe

Both discs play the same: the USA version's layout of the screen, at 60 steps a second in the menus and races.

## Language

**Game Options > Language** (in the front end and the pause menu): English, Français, Deutsch or Español; both discs have all
four. Until one is chosen the game uses Windows' language, or English when that is none of the four (settings.ini
`language=auto|english|french|german|spanish`; `RC_LANGUAGE` for one run). The settings this port added are in English only.
