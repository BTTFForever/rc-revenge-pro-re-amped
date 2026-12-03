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

    // Later batches (CONTROLLER_FX_DESIGN.md section 8), declared here so the shape is fixed; not defined yet:
    //   void setTriggers(int port, int effect);                      // batch 3: DualSense / Xbox trigger effects
    //   void rumble(int port, float lo, float hi, uint32_t ms);       // batch 2: extra rumble pulses
    //   void menuHaptic(int kind);                                    // batch 2: menu ticks and taps
    //   void speaker(int port, int sound);                            // batch 4: Steam Controller speaker

    // ---- Window thread (ps2_host_gamepad) ----
    // What port shows now (milliseconds of a steady clock: nowMs()). False when the port is not set or the feature is
    // off: then the gamepad gets its default. reason (at least 64 bytes) says why, for the log.
    bool composeLight(int port, uint64_t nowMs, uint32_t &rgb, char *reason, int reasonBytes);
    bool lightEnabled();
    uint64_t nowMs();
}
