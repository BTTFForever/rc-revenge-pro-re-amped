// Enhancement: the effects' pace in real time (REALTIME_PACING_DESIGN.md batch B2, decision D7).
//
// The original steps its effects in two ways: the handlers every 25 ms of game time (VfxUpdate and Vfx2UpdateTSFX, on
// the task list), and some renderers once per drawn frame, which was once per video field (59.94 Hz) on the PS2. Before
// B2 those renderers stepped once per logic tick (pacing commit eb23813), so above 60 fps they moved in 60 Hz jumps and
// below 60 fps they ran slow (one tick per pass). With RC_REALTIME on they run on the drawn frame's real time instead:
//
// - ticks(): a 59.94 Hz sub-clock per item (an effect's address and a slot), stepped by rc::frametime once per drawn
//   frame. It gives the whole ticks of the original that this frame stands for (0 to 6 at the 100 ms clamp), so a
//   count, an age or a spawn per tick keeps the original's rate per second at any frame rate, with no extra steps at
//   high rates and at most the clamp's worth at low ones. A second call for the same item in the same frame (split
//   screen's second view) gives 0. between() is how far the frame is into the next tick (0..1), to draw a step that is
//   only part done.
// - handlerPhase(): how far the frame's game time is into the effects' 25 ms period since VfxUpdate last ran (0..1), so
//   a renderer can draw what a handler moves per run (a position, a spin, a size, a fade) where it is at the frame's
//   time, not where the last run left it.
//
// With RC_REALTIME=0 ticks() is 1 on a logic pass and 0 between (the gating before B2), between() 0, and handlerPhase()
// 0, so every converted site draws as before.
#pragma once

#include "rc_exact_pos.h"

#include <cstdint>

namespace rc::vfxpace {

constexpr float kTickHz = 59.94f;     // the original's frame rate (USA video fields)
constexpr float kHandlerMs = 25.0f;   // the effect handlers' period (VfxUpdate, Vfx2UpdateTSFX)

bool on(); // rc::realtime()

uint32_t ticks(uint32_t key, uint32_t slot = 0);
float between(uint32_t key, uint32_t slot = 0);

// Pacing B3: the slots of the items keyed by an object, a pickup or a weapon (plus the view, 0 or 1, where the original
// stepped them once per view's draw).
constexpr uint32_t kSlotTint = 0xb300, kSlotLights = 0xb310, kSlotPickupFlicker = 0xb320, kSlotFakeFlicker = 0xb330;
uint32_t view(); // the view being drawn (mainVarG's whichSplit: 0, or 1 to 3 for split screen's others)

// dt (seconds) of this frame for the item's first call in the frame, else 0 (RC_REALTIME=0: 1/60 on a logic pass).
float frameDt(uint32_t key, uint32_t slot = 0);

// VfxUpdate / Vfx2UpdateTSFX ran for the given scheduled time (game ms).
void handlerRan(int32_t scheduledTime);
void tsfxRan(int32_t scheduledTime);
// The frame's position in the 25 ms period after the last run, 0..1 (0 with RC_REALTIME=0 or before the first run).
float handlerPhase();
float tsfxPhase();

// Pacing B3: the rocket's and the bouncy bomb's drawn position between their runs. WeaponProcess moves them every
// 25 ms of game time (each weapon on its own task) and their hit tests stay there; the effect that draws each one
// (VfxRenderer_RocketSmoke, VfxRenderer_Bomb) reads its svHookPos (+0x14), which the run sets. projectileRan() after a
// run records the position before and after it; around each VfxRender the race loop calls projectilesDraw(), which
// puts each one at its blended position for the frame's game time (one run behind, as the cars between physics
// steps; Smooth motion and RC_REALTIME on), and projectilesRestore(), which puts the run's position back.
// RC_VFX_TRACE=projectile (a test aid) traces the drawn position in every mode.
// exact (rc_exact_pos.h): the weapon's own position after the run (floats), of which svHookPos has the whole units;
// projectileRest is what the position projectilesDraw put there leaves out (0 outside it and with RC_WHOLE_PIXELS=1).
void projectileRan(uint32_t vfx, const int16_t before[3], int32_t runTime, const float exact[3]);
exactpos::Vec3 projectileRest(uint32_t vfx);
void projectileGone(uint32_t vfx);
void projectilesDraw();
void projectilesRestore();

// Pacing loose ends (2026-12-15): other drawn values a weapon's 25 ms run moves, drawn between the runs as the
// projectiles above (one run behind, Smooth motion and RC_REALTIME on): the fake pickup's fall and spin and the dump
// tug's rock and its sled's tip. WeaponProcess calls valueRan() after a run for each value (keyed by its guest
// address); a draw reads valueDrawn(key, stored) instead of the stored value. The stored value itself is never written
// here, so the runs and the race state are as before. A value with no record, a record older than 100 ms of game time,
// or a stored value that is no longer the run's (something else moved it) is drawn as stored. `wrap16`: a 16-bit angle
// (the shorter way round). RC_VFX_TRACE=wblend (a test aid) traces each blended value per draw.
void valueRan(uint32_t key, int32_t before, int32_t after, int32_t runTime);
int32_t valueDrawn(uint32_t key, int32_t stored, bool wrap16 = false, int32_t maxJump = 0x7fffffff);

// The aerials (2026-12-18): VfxHandler_Aerial sets the six section offsets of a car's aerial (vectors at +0x40 to +0x9f
// of the effect, from the tip's place in the world) every 25 ms, and the renderers that draw from them (the aerial, the
// lightning on it, the heat ray's and the terror's tips, the rocket's and the blast's) held its shape between runs. The
// handler calls aerialRan() after a run with the offsets before it; a renderer reads aerialDrawn(), the offsets blended
// one run behind (Smooth motion and RC_REALTIME on), or null: the stored ones (no record, a record older than 100 ms, a
// first run, a jump, or offsets that are no longer the run's). The stored offsets are never written here.
// RC_VFX_TRACE=aerial (a test aid): the tip as drawn and as stored (x, z), once a picture an aerial is blended.
void aerialRan(uint32_t aerial, const float before[24], int32_t runTime);
const float *aerialDrawn(uint32_t aerial);
// A section's offset as drawn: aerialDrawn's, else the stored one (x, y, z).
void aerialSection(uint32_t aerial, int32_t n, float out[3]);
int32_t handlerTime(); // the last VfxUpdate's scheduled game time

// RC_TICK_LOG (a test aid): pace counters. note() adds one event of the given kind; logSecond() writes the counts and
// clears them.
enum class Kind : uint8_t
{
    RocketSmokeSpin, BombSpin, GlowStep, RouteStep, FlashStep, RocketCarPuff, GlintAge, GlintStart, RainStep, RainStart,
    HopRoll, GlintClock, Count
};
void note(Kind kind, uint32_t amount = 1);
void logSecond(double seconds);

// RC_VFX_TRACE=<name> (a test aid): trace() writes "[vfx-trace] <name> <game ms> <frame s> <id> <a> <b> <c> <d>" for
// the items whose name contains the value (RC_VFX_TRACE=all: every item), once per call: what a renderer drew, to time
// its travel, spin and fade per second.
bool tracing(const char *name);
void trace(const char *name, uint32_t id, float a, float b, float c, float d);

} // namespace rc::vfxpace
