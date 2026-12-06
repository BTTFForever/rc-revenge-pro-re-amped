#pragma once
// RC: controller effects beyond the game's own vibration (CONTROLLER_FX_DESIGN.md). The game thread says what each pad
// port should show (decomp/rc_padfx.cpp); the window thread composes it and sends it to the gamepad that drives that
// port (ps2_host_gamepad.cpp, the same port-to-gamepad mapping as the game's rumble), so every SDL call stays on the
// window thread. Ports are the game's: 0 player 1, 1 player 2.
//
// Batch 1: the light bar (DualSense / DualShock 4: SDL_SetGamepadLED, only on gamepads that report an RGB LED).
// What a port shows, in order: its base colour (dimmed to a third when asked), a white pulse over it (boost), the last
// flash (held for a third of its time, then faded into what is under it) and a strobe (the colour and black, in turns,
// over everything). A port nobody sets, or the whole feature switched off, gives the controller its own default back.
// Batch 2: extra rumble pulses, merged with the game's own vibration when they are sent (rumble() below).

#include <cstdint>

namespace ps2_padfx
{
    constexpr int kPorts = 2;

    // setLight's modes (bits).
    constexpr unsigned kDim = 1u;   // the base at a third of its brightness (paused)
    constexpr unsigned kPulse = 2u; // a white pulse over the base, about four a second (boost)

    // ---- Game thread ----
    // The light bar on or off (settings.ini light_bar). Off: every gamepad the game coloured gets its default back.
    void setLightEnabled(bool on);
    // A port's base colour (0xRRGGBB). reason: a string literal, for RC_PADFX_LOG.
    void setLight(int port, uint32_t rgb, unsigned mode, const char *reason);
    // The port is not the game's to colour (no human player there): its gamepad gets its default back.
    void clearLight(int port);
    // A flash over the base: held for a third of ms, then faded; repeats > 1 plays it that many times in a row.
    void flash(int port, uint32_t rgb, uint32_t ms, const char *reason, int repeats = 1);
    // The colour and black in turns (70 ms each) for ms, over everything else.
    void strobe(int port, uint32_t rgb, uint32_t ms, const char *reason);

    // Batch 2: extra rumble pulses (surfaces, landings, boost, laps, pickups, hits, menu haptics), added on top of the
    // game's own vibration: per motor the larger of the game's level and the running pulse (the pulse times the
    // strength). Motor Mash's rules (tools/mmcda/pad.h): one pulse runs at a time; a request weaker (lo + hi) than the
    // one still running is dropped, none accumulate; a request is shaped for today's pads (hi * 1.6, hi at least 75% of
    // lo when lo >= 0.1, both * 1.15, at most 1) unless raw. lo is the heavy (left, low-frequency) motor, hi the light.
    // The extra rumble's strength, percent (settings.ini rumble; 0: none at all, the game's own vibration apart).
    void setRumbleStrength(int percent);
    // A pulse on a port: lo and hi 0..1 for ms. delayMs > 0 plays it that much later (the second part of a two-part
    // effect; at most four wait per port), when the same rule decides. reason: a string literal, for the logs.
    void rumble(int port, float lo, float hi, uint32_t ms, const char *reason, uint32_t delayMs = 0, bool raw = false);
    // Ends the port's running pulse and drops its waiting ones (pause, the race's end).
    void stopRumble(int port);

    // Batch 3: trigger effects. A DualSense's adaptive triggers take an 11-byte effect each (SDL's DS5EffectsState_t,
    // sent with SDL_SendGamepadEffect); an Xbox pad's impulse triggers (the small motors in the triggers) take a level
    // derived from the same effect. The game says what each physical trigger of a port's gamepad should do; the window
    // thread sends it when it changes. A port nobody sets has both triggers off.
    constexpr uint8_t kTriggerOff = 0x05;     // no effect: the trigger moves freely
    constexpr uint8_t kTriggerResist = 0x01;  // a steady resistance: a the position it starts at, b its force (0-255)
    constexpr uint8_t kTriggerVibrate = 0x06; // a vibration: a its frequency (Hz), b its strength, c where it starts
    struct TriggerEffect
    {
        uint8_t mode = kTriggerOff, a = 0, b = 0, c = 0;
        bool operator==(const TriggerEffect &o) const { return mode == o.mode && a == o.a && b == o.b && c == o.c; }
    };
    // Trigger effects on or off (settings.ini trigger_effects). Off: every gamepad that got an effect gets "off" once.
    void setTriggersEnabled(bool on);
    // A port's two triggers (the right and the left one of its gamepad). reason: a string literal, for RC_PADFX_LOG.
    void setTriggers(int port, TriggerEffect right, TriggerEffect left, const char *reason);
    // Both of the port's triggers off (menus, pause, the race's end, no human player there). reason: as above.
    void clearTriggers(int port, const char *reason);

    // Later batches (CONTROLLER_FX_DESIGN.md section 8), declared here so the shape is fixed; not defined yet:
    //   void speaker(int port, int sound);                            // batch 4: Steam Controller speaker

    // ---- Window thread (ps2_host_gamepad) ----
    // What port shows now (milliseconds of a steady clock: nowMs()). False when the port is not set or the feature is
    // off: then the gamepad gets its default. reason (at least 64 bytes) says why, for the log.
    bool composeLight(int port, uint64_t nowMs, uint32_t &rgb, char *reason, int reasonBytes);
    bool lightEnabled();
    uint64_t nowMs();
    // The port's extra rumble now: the running pulse, shaped and times the strength (0..1 each), the ms it has left and
    // its reason. False when none runs (or the strength is 0). Plays the waiting pulses that are due first.
    bool composeRumble(int port, uint64_t nowMs, float &lo, float &hi, uint32_t &leftMs, const char *&reason);

    // The port's triggers now. False when it has none (not set, both off, or the feature off): then they are off,
    // and out.reason says why (the reason clearTriggers or the last setTriggers gave).
    struct Triggers
    {
        TriggerEffect right, left;
        const char *reason = "";
    };
    bool composeTriggers(int port, Triggers &out);
    bool triggersEnabled();
    // An effect as the DualSense takes it: 11 bytes, the mode and its parameters first, the rest 0.
    void triggerBytes(const TriggerEffect &e, uint8_t out[11]);
    // An effect as an impulse trigger's level, 0..1 (Motor Mash's): a resistance under 40 nothing, else its force
    // times 0.45; a vibration its strength times 0.7 on every other update (pulse: which half this update is).
    float triggerImpulse(const TriggerEffect &e, bool pulse);
}
