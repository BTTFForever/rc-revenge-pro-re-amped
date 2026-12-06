// The Steam Controller speaker, the game's side (CONTROLLER_FX_DESIGN.md section 6): the game's own sound effects on
// the haptic pads of the 2026 Steam Controller that plays a player's port (runtime/ps2_steamhap.h). Read-only of the
// game: the hooks below only look at what the game does.
#pragma once

#include <cstdint>

namespace rc::speaker {

// Sound data on its way to the sound chip's RAM (BBTransferSRAM, SfxLoad): a host copy is kept by SPU address, so an
// effect can be decoded when it is first played.
void spuUpload(uint32_t spuAddress, uint32_t guestAddress, uint32_t size);

// RevSfxPlay3D / RevSfxPlay3DCombine (and the few direct SfxPlay calls that are one player's: a pickup taken, the
// last lap): the plays SfxPlay starts until the matching call with 0 are for a sound at this guest position (a car's,
// a weapon's, an ambient sound's). camera: the player whose camera hears it (RevSfxPlay3D's flag bit 0), -1 for both
// (split screen plays a car's engine once for each camera; only the car's own player's goes to its controller).
void placed(uint32_t position, int camera = -1);

// SfxPlay started play id (a voice was found): effect sample, as the game set the play up.
void played(int playId, int sample);

// Once a logic frame (padfx::frame): the volume setting, and the looping plays followed while the game keeps them.
void frame(bool race);

// The Controller speaker row changed: the menus' confirm sound at the new volume on the pad that changed it.
void volumeChanged();

} // namespace rc::speaker
