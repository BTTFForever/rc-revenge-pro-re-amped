// Enhancement: the menus' and the front end's per-tick counters in time (REALTIME_PACING_DESIGN.md batch B4).
//
// The original steps its menus once per video field (59.94 Hz in USA): the smooth scroll (2 px a field, input locked
// until it is done), the list scroll (1 px), the page scroll's speed (+1 px a field per field up to 25), the slider
// repeat while held (4 units a field), the name grid's repeat lockout (10 fields), the stats holdoff (20), the banner
// (3 px), the re-pause lockout (10), the podium's timeline and the front end's path camera. Since the frame-rate work
// these run once per logic tick: 59.94 Hz whenever the game draws 60 frames a second or more, but once per drawn frame
// below that (at 30 fps every scroll took twice as long), and on the PS2's Europe version 50 a second.
//
// Menu flow and input stay on the logic tick (they are simulation-like: a hit is consumed once, on the tick it was
// read). What moves is how far each counter steps on that tick: begin() gives the original's 59.94 Hz ticks the logic
// pass stands for, from the host clock since the loop's previous logic pass (rounded, at least 1, the remainder
// carried, as rc::soundpace::take), and ticks() returns it to the counters inside the menu code. At 60 frames a second
// and more that is 1 on every tick, so nothing changes there; below 60 a pass steps its counters by the ticks it stands
// for, so every scroll, repeat, lockout and timeline keeps its length in ms (to the frame). Counters stay whole units.
//
// RC_REALTIME=0: ticks() is always 1 (the behaviour before B4). RC_UI_PACE_LOG=1 (a test aid): a "[ui-pace] <host ms>
// <event> a b c" line per counter event (scroll steps, slider changes, banner moves, podium and credits marks).
#pragma once

#include <cstdint>

namespace rc::uipace {

constexpr double kTickHz = 59.94; // the original's rate (USA video fields)

enum class Loop : uint8_t
{
    Front,   // FrontEndProcess's logic pass
    Pause,   // the race's pause menu and results pages (PauseMenuProcess)
    Editor,  // the Track Editor's pass (its menus)
    Credits, // CreditsDisplay's pass (the fireworks' handlers)
    Count
};

bool on(); // rc::realtime()

// At the top of a loop's logic pass: the ticks it stands for (>= 1; 1 with RC_REALTIME=0), made current for ticks().
uint32_t begin(Loop loop);
// The current logic pass's ticks (1 before any begin()). The menu counters step this many times.
uint32_t ticks();
// A loop's logic pass: begin() for its life, and ticks() back to 1 after it (so menus drawn by any other code path
// step once a call, as before).
struct Pass
{
    explicit Pass(Loop loop) : n(begin(loop)) {}
    ~Pass();
    Pass(const Pass &) = delete;
    Pass &operator=(const Pass &) = delete;
    uint32_t n;
};
// The loop's clock restarts (a load or a stall in between: the next pass counts 1).
void restart(Loop loop);

// RC_UI_PACE_LOG=1 (a test aid).
bool logOn();
void log(const char *what, int32_t a = 0, int32_t b = 0, int32_t c = 0);

} // namespace rc::uipace
