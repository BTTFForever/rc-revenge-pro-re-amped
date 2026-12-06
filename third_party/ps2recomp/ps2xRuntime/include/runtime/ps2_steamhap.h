#pragma once
// RC: the 2026 Steam Controller as a speaker (CONTROLLER_FX_DESIGN.md section 6). Its two haptic pads take PCM audio
// at 8 kHz through HID output reports (0x86 switches the mode, 0x88 carries the samples), which SDL does not send; so
// the controller's HID interface is opened a second time, shared with SDL (which keeps reading it and driving its
// rumble), and a thread per controller mixes up to four voices and writes the reports, paced by the clock.
// As Motor Mash's tools/mmcda/steamhap.h, with a controller per gamepad slot and the game's ports routed to the slots
// that play them (the same mapping as the rumble and the light bar).
//
// Environment: PS2X_STEAMHAP_LOG=1 logs opens, mode changes, plays and the report rate. PS2X_STEAMHAP_DRYRUN=<prefix>
// opens no device at all: every slot whose gamepad is a 2026 Steam Controller (the virtual test pads of type "steam"
// included) writes its reports to <prefix>-slot<n>.rep (records of an 8-byte little-endian time in microseconds and
// the 64-byte report) and the mixed stream to <prefix>-slot<n>.wav (8 kHz, 16-bit, mono), and logs as above.
// PS2X_STEAMHAP_FORMAT=ulaw|pcm16 overrides the sample format chosen from the product id.
// PS2X_STEAMHAP_TEST_PORTS=<bits> (test aid): every Steam Controller also plays these ports' sounds (1: player 1's,
// 2: player 2's, 3: both), whichever gamepad drives them, so a test can drive the game from a virtual gamepad and
// hear it on a real controller.

#include <cstdint>
#include <memory>
#include <vector>

namespace ps2_steamhap
{
    // A decoded sound: 16-bit mono at its own rate (the rate is given with each play). loopStart: the sample a looping
    // play goes back to at the end (-1: the start).
    struct Clip
    {
        std::vector<int16_t> pcm;
        int loopStart = -1;
    };
    using ClipRef = std::shared_ptr<const Clip>;

    // ---- Game thread ----
    // The volume, percent (settings.ini speaker). 0: nothing plays and no device is opened (an open one is closed).
    void setVolume(int percent);
    // A Steam Controller plays one of these ports (a bit per port) and the volume is not 0: is a play worth preparing?
    bool listening(unsigned portMask);
    // Plays a clip on the controllers of these ports, stepping through it at hz samples a second. A controller that
    // plays several of the ports gets it once. tag names the play for keep() and stop(). A looping play repeats while
    // keep() is called for it (it ends about 300 ms after the last call). reason: a string literal, for the log.
    void play(unsigned portMask, ClipRef clip, double hz, float gain, uint32_t tag, bool loop, const char *reason);
    // A looping play is still wanted, at this rate and gain now.
    void keep(uint32_t tag, double hz, float gain);
    // Ends a play, faded out over fadeMs.
    void stop(uint32_t tag, uint32_t fadeMs = 6);

    // ---- Window thread (ps2_host_gamepad) ----
    // What gamepad slot holds: a 2026 Steam Controller (its product id and SDL's device path, which may be null) or
    // not, and the game ports it plays. Called every update; cheap when nothing changed.
    void setSlot(int slot, bool steamController, uint16_t productId, const char *path, uint8_t ports);
    // The game's end: every controller back out of audio mode, the devices closed, the threads ended.
    void shutdown();

    // 16-bit linear to 8-bit G.711 mu-law (the puck's sample format), and back (for the checks).
    uint8_t muLaw(int sample);
    int muLawDecode(uint8_t code);
}
