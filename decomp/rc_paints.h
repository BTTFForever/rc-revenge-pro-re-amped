// A third and a fourth paint for every car and boat (MULTIPLAYER_DESIGN.md section 3; NOTES.md "Four paints a car").
//
// The disc has two a car: the model and its altRendObj, which a second car of the kind takes. carListVarG's altRendObj, a yes or
// no there, is here the paint's number: 0 and 1 the disc's, 2 and 3 ours. Ours are copies of one of the disc's two models
// made as the cars are, whose textures share the original's pixels and have a palette of their own with other colours.
#pragma once

#include "rc_decomp.h"

namespace rc::paints {

inline constexpr int kPaints = 4;

void remember(const _sGfxTexture &texture); // a texture is placed: its palette is kept (the disc's copy goes after the load)
void forget();                              // the textures are gone

// The model of a car or boat (def's) in a paint.
ptr32<_sRendObjHead> model(const _sObjectDef &def, int paint);
// The tipper's second part, whose two models the game keeps apart.
ptr32<_sRendObjHead> part(const _sObjectDef &def, ptr32<_sRendObjHead> first, ptr32<_sRendObjHead> second, int paint);
uint32_t lightOf(int car, int paint); // paints 2 and 3 as one bright colour (rrggbb), by car (1 to 19)
void release(); // the race's cars are deleted: the copies go

} // namespace rc::paints
