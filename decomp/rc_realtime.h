// Enhancement: real-time pacing's switch and the presentation random source (REALTIME_PACING_DESIGN.md, batch B0b).
//
// RC_REALTIME=0 gives the tick-stepped behaviour as it was before pacing B0b, for comparisons: the logic tick at the
// video rate (50 Hz in Europe), and the presentation drawing from the simulation's random streams. Each later batch
// (B1-B5) keeps its old path behind the same switch.
//
// The presentation random source (decision D1). The game has three generators: newlib's rand() (ai.cpp), the
// deterministic RandomGet* stream and the "non-deterministic" RandomGetND* stream (math_core.cpp). The AI, pickups and
// weapons draw from all three, and so did the effects, the camera shake, the sounds and the front end's decorations, so
// what was on screen and the frame rate changed the AI's sequence. These now draw from rc::prand*, a generator of their
// own; rand() and RandomGet* / RandomGetND* advance only from the simulation. The callers left on the simulation's
// streams are listed in NOTES "Pacing B0b".
#pragma once

#include <cstdint>

namespace rc {

// Real-time pacing on (the default); RC_REALTIME=0 turns it off, and so do RC_SHADOW and RC_SHADOW_FUZZ unless
// RC_REALTIME=1 (their comparisons against the recompiled originals expect the original random draws).
bool realtime();

// RC_SHADOW or RC_SHADOW_FUZZ: the native functions are compared with the originals, so behaviour changed on purpose is off.
bool comparedWithOriginal();

// What the cameras see does not change the race (user, 2026-12-17; NOTES.md "A race no longer depends on the view"): the
// original left out part of a car's updates while it was out of sight or far away, so the same race went differently at
// another aspect ratio. RC_GROUND_UPDATES=original (a test aid) puts that back; so do the comparisons with the originals.
bool raceIgnoresView();

// The presentation random source, with the interfaces of the generators it stands in for. A 31-bit LCG like newlib's
// rand(), seeded from the host clock, or from RC_PRAND_SEED=<n> for test runs. With RC_REALTIME=0 each one calls the
// original instead (rand(), RandomGetND(), RandomGetNDRange(), RandomGetRange()), as before B0b.
int32_t prand();                                       // like rand(): 0..0x7fffffff
int32_t prand15();                                     // prand() >> 15, the bits the effects use (visfx.h random15)
uint32_t prandND();                                    // like RandomGetND()
uint16_t prandNDRange(uint16_t lower, uint16_t upper); // like RandomGetNDRange(): lower..upper
uint16_t prandRange(uint16_t lower, uint16_t upper);   // like RandomGetRange() (the carousel's hop)

// RC_RAND_AUDIT=1 (a test aid): every draw from rand(), RandomGet*, RandomGetND* and rc::prand* is counted by stream and
// caller, and once a second a "[rand-audit]" line per caller is written (the host return address as an offset in the
// executable, the guest $ra for calls from guest code, and the count), with the game time that second covered.
// tools/rand_audit.py turns them into a table by function.
namespace randaudit {
enum class Stream : uint8_t { Rand, Random, RandomND, Prand };
bool enabled();
void note(Stream stream, const void *hostCaller);
// The caller to count for the next note() on this thread (prand* calling the originals with RC_REALTIME=0).
void setCaller(const void *hostCaller);
void second(); // once per pass: writes the lines when a second has passed
} // namespace randaudit

} // namespace rc
