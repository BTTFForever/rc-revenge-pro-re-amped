// Controller effects, the game's side (CONTROLLER_FX_DESIGN.md): what each human player's controller shows, from the
// game's state, handed to the runtime (runtime/ps2_padfx.h), which sends it on the window thread. Read-only of the
// game: nothing here changes what the game does.
#pragma once

namespace rc::padfx {

enum class Where { Front, Race };

// Once a logic frame: the front end's (after its tasks and the settings pages) and the race's (after the cars' sounds,
// paused or not, results screens included).
void frame(Where where);

// A menu choice confirmed (amenu::sfxSelect): a short white flash on the pad that pressed (lastHitPadG).
void menuSelect();

} // namespace rc::padfx
