// Enhancement: the game's logic on video-rate ticks while pictures are drawn faster (rc_frame_tick.cpp).
//
// The race and front-end loops step much of their logic once per pass (menus, slider repeat, music fades, the effects
// drawn with ageing particles, animated textures, ...), and a pass lasts one emulated vblank. When the vblank runs
// faster than the video mode (Game Options > Graphics: Frame rate, above 60 USA / 50 Europe), a host clock says which
// passes are logic ticks (one per video-mode period: 16.68 ms USA, 20 ms Europe) and which only draw a picture between
// two ticks. The loops call beginPass() at the top of each pass and skip their per-pass logic on the others.
//
// Pacing B0b (REALTIME_PACING_DESIGN.md, decisions D2 and D3): the tick is a fixed 59.94 Hz (USA's video period,
// 16683 us) in both versions, so Europe's per-frame logic (input snapshot, race order, pause and menus, oil expiry,
// sound and music steps, ...) runs at USA's rate. While a loop runs (race, front end, Track Editor) Europe's vblank is
// therefore at least that rate. RC_REALTIME=0 (rc_realtime.h): the tick is the video period again (50 Hz in Europe).
// frametime below is the drawn frame's elapsed time, for the presentation that moves to real time.
#pragma once

#include <cstdint>

namespace rc::frametick {

// Which loop has the vblank faster than the video mode.
enum class Owner { None, Race, Front, Editor };

// The loop `owner` runs: the emulated vblank at the frame-rate setting's rate (fast) when that is above the logic
// tick, else at the logic tick's rate. The race goes fast whenever it may; the front end also needs Smooth motion
// (its extra pictures are blended); the Track Editor never does. leave(): back to the video mode's rate.
void setFast(Owner owner, bool fast);
void leave();
// The Graphics page changed the settings: the owner re-applies its rate.
void reapply();
Owner owner();
bool fast();                   // the vblank is faster than the logic tick now
uint32_t videoPeriodUs();      // the video mode's vblank period (16683 or 20000)
uint32_t logicPeriodUs();      // the logic tick's period: 16683 us (RC_REALTIME=0: the video period)
uint32_t raceHz();             // the frame-rate setting (Hz) when it is above the logic tick's rate, else 0

// The tick clock. beginPass() at the top of a loop pass: true for a logic tick (every pass when not fast, the first
// fast pass, and then one pass per logic period; never two ticks in one pass, so below the tick's rate every pass is
// one). blend(): how far this pass is from the last tick to the next, 0..1. `paused`: the game is paused (the race's
// timer is stopped), so the frame's elapsed time (frametime) is 0.
bool beginPass(bool paused = false);
bool logicPass();              // the current pass is a tick (true outside the fast loops)
float blend();
int32_t sinceTickMs();         // game ms from the last tick to this pass (0 on a tick and when not fast)
void resync();                 // the next pass is a tick (after a rate change or a pause in the passes)
uint64_t ticks();              // ticks since start (diagnostics)
uint64_t passes();

// RC_FRAME_TICK=0 turns the race's tick gating off (each pass steps its logic, as before; for comparisons).
bool raceGating();

// The vblank interrupt's frame counter (VSyncCallbackFunction): true when a video-mode field has elapsed, so the
// counter keeps the video rate however fast the vblank runs.
bool videoFieldElapsed();

// RC_TICK_LOG=1: once a second, passes, ticks, animated-texture frames, vblank-counter fields; and music fade and
// volume changes as they happen. For the measurements in PERF_INVESTIGATION.md.
void logSecond();
void countRainStep();          // Vfx3Rain / Vfx3Glint stepped their drops / glints (for the log)
void countGlintStep();
// For the log's B0a columns (REALTIME_PACING_DESIGN.md): AIDoRaceOrder runs, tint-box adds, the largest target tint
// byte at a tick's reset, shield-shimmer draws (with the clock value each used).
void countRaceOrder();
void countTintAdd();
void noteTintTarget(uint32_t maxByte);
void countShimmerDraw(uint32_t clock);
// RC_TICK_LOG=2 also logs a hash of the race state at every logic tick (to compare runs at the original rate).
int logLevel();

// gRdr.frameNumber counted in logic ticks (the shield shimmer's clock): the passes between ticks drawn so far are taken
// off, so the count steps once per tick at any frame rate and equals frameNumber at the video rate. Rdr_EndFrame calls
// frameEnded(), Rdr_Init frameNumberReset().
void frameEnded();
void frameNumberReset();
uint32_t tickFrameNumber(uint32_t frameNumber);

// Pacing B3 (REALTIME_PACING_DESIGN.md): the presentation frame clock. Rdr_EndFrame calls presentTicks() once per
// picture: the original's 59.94 Hz frames (one Rdr_EndFrame each on the PS2) that the picture stands for in real time,
// from the emulated vblank's time (the host clock's when a pass outlasts the vblanks it counts), the part carried, at
// most 6 (the 100 ms clamp). It is not stopped by the pause: the original kept animating these while paused.
// presentFrameNumber() is their sum since start, the clock of the animated textures (framecount), the shield shimmer and
// the vblank counter's per-picture half. RC_REALTIME=0: 1 on a logic pass and 0 between, so they step as before B3.
uint32_t presentTicks();
uint32_t presentLastTicks(); // what the last presentTicks() gave (GfxP2_SwapBuffers, inside Rdr_EndFrame)
uint32_t presentFrameNumber();

} // namespace rc::frametick

// The elapsed time of each drawn frame (pacing B0b), for presentation that moves in real time (batches B1-B5): x += rate
// x dt instead of x += step per tick. frametick::beginPass() steps it, so there is one clock per loop (race, front end,
// Track Editor): the first frame of a loop has dt 0, and so does a frame drawn while the game is paused. It is the
// emulated vblank's time, as the tick clock's (vblanks counted times their period), so it agrees with the ticks and
// blend(); when a pass takes longer than the vblanks count (a slow machine: the vblank does not catch up), it is the
// host clock's time instead, so it stays real time. RC_TICK_LOG=1 adds its per-second sum and largest
// frame. RC_TEST_PASS_SLEEP_MS=<ms> (a test aid) sleeps that long at the top of each race, front-end or Track Editor
// pass, to see low frame rates (3-10 fps against the clamp).
namespace rc::frametime {

constexpr float kMaxDt = 0.1f; // a longer frame (a hitch, a breakpoint, a slow machine) counts as 100 ms

float dt();        // seconds this frame stands for: 0..kMaxDt
double seconds();  // the loop's presentation time so far, the sum of dt (for phases: floor(seconds() x rate))
uint64_t frames(); // frames drawn by the loop so far

} // namespace rc::frametime

// Even presentation time for the draw-time blends (NOTES.md "Even presentation time for the blends", 2026-12-11).
// The race's blends between fixed steps (the cars and their wheels, the animated scenery, the rocket and bomb, the
// effects' handler phase, and the cameras that follow the blended car) used the pass's game time (TimerGet, whole ms,
// read when the pass starts). Against the frames' own clock (frametime) that time jitters (at 240 fps 4.2 ms a frame
// with a spread of 1.2 ms), so motion that is even in game time is uneven on screen. ms() is a presentation time that
// advances by each frame's frametime (times the game clock's own rate against it, measured over ~0.3 s, so it follows
// game time where game time slows below ~30 fps) and is pulled gently towards the game time (a 120 ms time constant),
// held within kLeadMs ahead and kLagMs behind it; a gap over kSnapMs (a hitch, a loop's first frame) is taken at once.
// It never runs backwards. The race loop calls update() once a pass with the pass's game time, before anything reads
// it. A pause stops both clocks (frametime 0, the timer stopped), so nothing drifts across it.
// Used only with RC_REALTIME on and Smooth motion on (RC_PRESENT_TIME=0, a test aid, turns it off); otherwise ms() is
// the pass's game time exactly and the blends are as before. The simulation never reads it.
namespace rc::presenttime {

constexpr double kLeadMs = 5.0, kLagMs = 10.0, kSnapMs = 40.0;

void update(int32_t gameMs); // the race loop, once a pass, after reading the game time
bool active();               // the presentation time differs from the game time (RC_REALTIME, Smooth motion)
double ms();                 // the presentation time for this pass (game ms; the pass's game time when not active)
// The blend factor for a state blended from its start at `fromMs` over `periodMs`: (ms() - from) / period, at most 1
// (never past the latest state), at least 0, or -kBackShare when active: a presentation time a little before the
// latest step draws the state that far back along the step (linear, as the blend), rather than hold.
constexpr float kBackShare = 0.25f;
float factor(int32_t fromMs, int32_t periodMs);
// The game clock's rate against the frame clock over the last ~0.3 s, 0..1: 1 above ~30 fps, lower where game time
// slows (B0b: below ~30 fps the emulated vblank does not catch up). Measured by update() whenever RC_REALTIME is on,
// with or without Smooth motion; 1 before the first measurement. The race cameras run for frametime::dt() times this
// (pacing loose ends, 2026-12-15: below ~30 fps the camera keeps in step with the slowed race, as everything else).
double gameRate();

} // namespace rc::presenttime
