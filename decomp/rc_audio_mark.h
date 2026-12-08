// The latency marks (AUDIO_DESIGN.md 4.2, NOTES.md "Native sound batch 7"): a test aid, off unless RC_AUDIO_MARK is
// set. A known short sound (a 4.7 ms, 1 kHz square burst of our own, sent to the sound chip's RAM below the game's
// samples) is keyed on at chosen sound frames on a voice the game does not use, and the time of the call is logged
// (QueryPerformanceCounter ticks), on the emulated and on the native sound path alike:
//   [mark] n=<number> frame=<sound frame> qpc=<ticks before the key-on RPC> done=<ticks after it> freq=<ticks a second>
// Each path then logs where the mark's first sample got to (the native path: handed to SDL, native_sound.cpp; the
// emulated path: into the ring and out of it, the runtime's ps2_audio.cpp), and tools/audio_latency finds the mark in
// what Windows sends to the output device (a WASAPI loopback recording).
//
//   RC_AUDIO_MARK=<every>[,<first>[,<count>]]   a mark every <every> sound frames (SfxDoSfx calls: 60 a second, 50 on
//                                               Europe), the first at frame <first> (default 600), <count> in all
//                                               (default: no end)
//   RC_AUDIO_MARK_SOLO=0                        leave the game's own sound on (default: the game's effects and music
//                                               play at volume 0 so the marks are alone; every sound RPC is still
//                                               made, so the load is a race's)
//   RC_AUDIO_MARK_VOL=<1..16383>                the mark voice's volume (default 1024: about -25 dBFS)
#pragma once

#include <cstdint>

namespace rc::audiomark {

bool on();
// SfxDoSfx, on entry (sound initialised): with the marks alone, the effects' master volume is held at 0.
void frameStart();
// SfxDoSfx, at its end: the sample's upload (once) and the marks.
void frameEnd();
// MusicRPC: the data word to send for a command (the music's volume command gets 0 when the marks are alone).
int32_t musicData(int32_t command, int32_t data);
// The native sound path's "a mark is about to be keyed on" (NativeSound::armMark). The emulated path's is the
// runtime's PS2AudioBackend::armMark.
void setNativeSink(void (*sink)(int number));

} // namespace rc::audiomark
