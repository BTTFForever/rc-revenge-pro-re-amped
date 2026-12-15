// Enhancement: sound fades, engine pitch slides and controller timers in real time (REALTIME_PACING_DESIGN.md batch B5).
//
// The original steps its sound service once per video field (59.94 Hz in USA): SfxDoSfx's key-on delays (1 field, 2
// for the Dolby rear voice) and its no-click stop fade (5 fields), the ambient start fade and the ready/go fade (10),
// the pause fade (fadeCt 10), the music fades (volstore per field over 10 to 25 fields, the front-end tune's 26-field
// wait) and the engine pitch slide in the air (+0xc / -5 a field). The pads' motors count down once per field too
// (InputHandler: up to 32 fields). Since the frame-rate work these run once per logic tick: at 59.94 Hz whenever the
// game draws 60 frames a second or more, but once per drawn frame below that, so at 30 fps every fade took twice as
// long and a rumble lasted twice as long.
//
// take() makes them time: it gives the number of the original's 59.94 Hz service ticks a call stands for, from the
// host clock since the previous call of the same item, and the call site runs the tick's work that many times (or the
// step inside a function, through Steps). At 60 frames a second or more a call on each logic tick stands for one tick,
// so nothing changes there: one service, one batch to the sound thread, one music volume RPC, one motor update a tick,
// exactly as before (and never more at 240 fps). Below that a frame stands for several ticks and runs them all, so a
// fade, a delay or a rumble takes the same time in milliseconds as the original's (to the frame), and the sound
// thread gets at most one update per tick of real time. A gap of over half a second (a load, a stall) restarts the
// clock instead of catching up.
//
// The clock is the host's real time, as the sound plays, for the sound items and the rumble. takeGame() counts the
// race's game time instead, for what follows the car (padfx's crash test and surface debounce; the engine pitch slide
// in the air): below ~30 fps game time slows (pacing B0b), and those follow the slowed race.
//
// RC_REALTIME=0: every take() is 1, as before B5 (RC_SOUND_PACE=0, a test aid: the same with the rest of real time
// on). RC_SOUND_PACE_LOG=1 (a test aid): a "[snd-pace] <host ms> ..." line per event
// (fade steps, key-ons, rumble counts, engine pitch steps, service ticks per call) to time them.
#pragma once

#include <cstdint>

namespace rc::soundpace {

constexpr double kTickHz = 59.94; // the original's service rate (USA video fields)

enum class Item : uint8_t
{
    RaceService,  // the race loop's sound block (ambient, pause fade, SfxDoSfx, music)
    ExitFade,     // fadeMusicOut's loop (after a race and the Track Editor), the front end's exit fade (B4)
    EditorService,// the Track Editor's SfxDoSfx
    FrontService, // the front end's sound block (ambient, SfxDoSfx, music; pacing B4)
    Rumble,       // InputHandler's motors
    Count
};
enum class GameItem : uint8_t
{
    Engine,       // ObjectEngineSFXParms' pitch slide in the air (once per ObjectSfxDoAll)
    Padfx,        // padfx's crash and surface tests (once per padfx::frame in a race)
    Count
};

bool on(); // rc::realtime()

uint32_t take(Item item);         // service ticks this call stands for, >= 1 (RC_REALTIME=0: 1)
// 0.5 stage 1 (the Dolby rear voice below 60 fps, user's choice A, 2026-12-15): the k-th tick of a call's ticks (k from
// 0) is about to run its SfxDoSfx. The native sound path then plays that tick's effect writes k x 16.7 ms after the
// first's (NativeSound::setTickLead), so a delay of one tick (the Dolby rear voice's, sfx.cpp) is heard as one tick at
// any frame rate, not 0 when a slow frame runs its ticks back to back. leadEnd() after the ticks. Nothing with
// RC_REALTIME=0 or RC_SOUND_PACE=0 (every call is one tick) or on the emulated path (no sink); RC_SOUND_LEAD=0 (a test
// aid) turns it off alone.
void lead(uint32_t k);
void leadEnd();
void setLeadSink(void (*sink)(uint32_t samples)); // overrides/rc_audio_native.cpp
uint32_t takeGame(GameItem item); // the same counted in the race's game time (mainVarG.time)

// The per-tick steps inside a function called once for several ticks (the ambient start fade, the engine pitch slide):
// steps() is the count the enclosing Steps set, 1 outside one.
uint32_t steps();
struct Steps
{
    explicit Steps(uint32_t n);
    ~Steps();
    Steps(const Steps &) = delete;
    Steps &operator=(const Steps &) = delete;
    uint32_t saved;
};
// The engine slide's own count (game time), set around ObjectSfxDoAll.
uint32_t engineSteps();
struct EngineSteps
{
    explicit EngineSteps(uint32_t n);
    ~EngineSteps();
    EngineSteps(const EngineSteps &) = delete;
    EngineSteps &operator=(const EngineSteps &) = delete;
    uint32_t saved;
};

// RC_SOUND_PACE_LOG=1 (a test aid).
bool logOn();
void log(const char *what, int32_t a = 0, int32_t b = 0, int32_t c = 0);

} // namespace rc::soundpace
