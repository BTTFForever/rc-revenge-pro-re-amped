// Enhancement (VR_DESIGN.md, "Sound around the player"): in the headset each sound of the world is heard from where it is.
// The game's side: which place belongs to which voice of the sound chip, and the camera they are heard from. Off (no headset, the
// setting vr_sound=off, split screen, the emulated sound path), nothing here does anything.
//
// While on, the game plays as in its stereo mode, whatever its own mode is (its own is left alone), and a placed sound plays in
// the middle: its direction is made in audio/binaural.h. Its loudness by distance stays the game's own.
#pragma once

#include "../audio/binaural.h"

#include <cstdint>

namespace rc::spatial {

bool on(); // since the last frame()

// RevSfxPlay3D: the sounds SfxPlay starts until this goes out of scope are at this guest position (a vec32_), and stay with it
// while it moves (a car's); one on the game's stack is only read now.
struct Placed
{
    explicit Placed(uint32_t position);
    ~Placed();
    Placed(const Placed &) = delete;
    Placed &operator=(const Placed &) = delete;
};
void started(int32_t voice);                  // SfxPlay gave a sound this voice (0-47)
void moved(int32_t voice, uint32_t position); // a playing sound's place
void frame();                                 // SfxDoSfx: once a sound frame, before its key-ons

void setSink(void (*sink)(const audio::SpatialScene &scene)); // overrides/rc_audio_native.cpp

} // namespace rc::spatial
