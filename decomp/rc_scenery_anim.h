// Enhancement: the levels' animated scenery at the picture rate (rc_scenery_anim.cpp; NOTES.md "The levels' animated
// objects move every picture"). TSORender (tso.cpp) calls this for the boned and the vertex-animated objects.
#pragma once

#include <cstdint>

namespace rc::sceneryanim {

// Off (the original's code runs, exactly): RC_SHADOW / RC_SHADOW_FUZZ, or RC_SCENERY_ANIM=original (a test aid).
bool enhanced();
// Poses drawn between the animations' 30 frames a second: Smooth motion and RC_REALTIME on. RC_SCENERY_ANIM=steps (a test
// aid) draws the whole key frames.
bool smooth();

// A boned object whose time TSORender has moved on to ref+0x30, posed for the picture and drawn. `inView`: the view cone
// test's result.
void boned(uint32_t tso, uint32_t ref, uint32_t now, bool inView);

// The same on a tick without a picture (online races, tickUndrawn in main.cpp): the time is taken, nothing is drawn.
void moved(uint32_t tso, uint32_t ref, uint32_t now);

// After the race's drawing, the scenery back at its real places: the pose the collision reads, for every boned object.
void poseForGame();

// The frame a vertex animation is drawn at for its frame `frame` (moved by the presentation time, kept in range).
float vertexFrame(uint32_t shape, uint32_t frameLength, uint32_t now, float frame);

// The level's objects start or end (TSOInit, TSOTerm) or skinned instances were made: nothing posed yet. Every end must
// come here: poseForGame writes to the objects it knows, and the next level may have none of its own.
void forget();

void list(uint32_t header); // RC_SCENERY_LIST=1 (a test aid): what the level animates, once per level load

} // namespace rc::sceneryanim
