// The 3D's draws handed to the Vulkan renderer as records (render/gfx/draw3d_record.h, NATIVE_3D_DESIGN.md). OpenGL, the
// emulated GS beside Vulkan and any comparison with the recompiled originals keep the PS2 packets: the callers ask
// native().
#pragma once

#include <cstdint>

namespace rc::draw3d {

// The draws written now go to the renderer as records. RC_DRAW3D=packets: never (to compare the two).
#if RC_GFX_TAGS
bool native();
bool nativeRace(); // the same before the first frame is begun: what a level's buffers are sized by
#else
constexpr bool native() { return false; }
constexpr bool nativeRace() { return false; }
#endif

// The frame's list starts at this entry (even frames' half 0, odd ones' 1).
void startFrame(uint32_t half, uint32_t firstEntry);
// The six registers of a state block for the list's entry at `tag`, sent by the program's direct entry.
void state(uint32_t tag, uint32_t entry, const uint64_t gif[14]);
// The mesh or VU1 program at a guest address, which stays as it is from picture to picture: taken apart at its first use.
// False: not a packet this can take (the caller adds the call to it).
bool mesh(uint32_t tag, uint32_t packet);
// A packet built anew every picture (the effects' triangles, the sorted transparent ones): taken apart now, not kept.
bool frameMesh(uint32_t tag, uint32_t packet);
// Constants written into a copy of a template packet: the template's steps with the copy's bytes.
bool constants(uint32_t tag, uint32_t packet, uint32_t packetTemplate);
// The mesh at this address was loaded or written to: its next use takes it apart again.
void meshChanged(uint32_t packet);

} // namespace rc::draw3d
