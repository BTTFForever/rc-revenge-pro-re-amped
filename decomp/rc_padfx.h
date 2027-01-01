// Controller effects, the game's side (CONTROLLER_FX_DESIGN.md): what each human player's controller shows, from the
// game's state, handed to the runtime (runtime/ps2_padfx.h), which sends it on the window thread. Read-only of the
// game: nothing here changes what the game does. The races' rumble is the game's own, unchanged (the user's choice);
// the extra rumble is only the menus' ticks.
#pragma once

#include "rc_decomp.h"

namespace rc::padfx {

enum class Where { Front, Race };

// Once a logic frame: the front end's (after its tasks and the settings pages) and the race's (after the cars' sounds,
// paused or not, results screens included).
void frame(Where where);

// The menus' feedback, each from where the menus play the matching sound (amenu.h, amenu.cpp): a light bar flash and a
// tap on confirm, a tick on a move or a changed value (a slider's too), a lighter tap on back. Each goes to the pad
// that pressed.
void menuSelect();
void menuMove();
void menuSlider(); // a slider's change (AMenuChangeMVAR): the move tick, at most one every 90 ms
void menuBack();
// The pad whose press or hold the menu code just took (AMenuNewProcessInput: 0 or 1).
void menuInput(int pad);
// The pad a menu event belongs to now (0 or 1): for the Steam Controller speaker's menu sounds (rc_speaker.cpp).
int menuPort();
// The Menu haptics row changed: a tick at the new strength on the pad that changed it.
void menuHapticsChanged();

// The ground under a human player's car, grouped for the controller (NOTES "Controller enhancements, batch 2"), as
// seen in the last race frame: for the trigger effects (batch 3). Road when the port has no car racing.
// Road: hard and smooth (concrete, carpet, decks, rock); Bumpy: cobbles, flagstones, wooden boards; Loose: dirt, a
// path, grass; Deep: soft sand that keeps tyre marks; Slippery: low grip; ShallowWater: a car's wheels in water;
// RumbleStrip: the kerbs the game itself vibrates on; BoatWater: a boat in the water; Air: off the ground.
enum class Surface { Road, Loose, Deep, Slippery, ShallowWater, RumbleStrip, BoatWater, Air, Bumpy };
Surface surface(int port);
const char *surfaceName(Surface s);

// A race's car in one bright colour (rrggbb), its paint's: the light bar's, and the map's dots.
uint32_t colourOf(const _sObject &car);

} // namespace rc::padfx
