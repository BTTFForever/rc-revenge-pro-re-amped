# HUD, fonts and menus as native draws (0.5 stage 4a: design)

TRUE_NATIVE_PLAN phase 4, first path: the 2D. The game's 2D functions are our C++ already, but they still write PS2 GIF
packets (12.4 fixed-point positions) that `widescreen::AnchorScope` rewrites afterwards and the renderer's reader
parses back. This design has them hand the renderer vertices with float positions and one transform an element.

## 1. Audit (4e981b2)

NOTES.md "Aspect Auto and the split-screen HUD". The only 2D out of shape was a horizontal split's HUD (fixed). What is
drawn in 2D, all of it through the packet `gGfxP2` (K1, sent once a frame after the 3D):

| Writer | Draws | Vertices |
|---|---|---|
| `sprite.cpp` SpriteStrip | menu sprites, every font glyph (`SpriteRenderFont`) | ST, RGBAQ, XYZ2; triangles |
| `hud.cpp` Strip | the HUD's panels, map, speedometer, weapon, signs | the same |
| `rect.cpp` corner | filled and shaded rectangles: menu boxes, fades, bars | RGBAQ, XYZ2; triangles |
| `line.cpp`, `rdr.cpp` line | debug lines | RGBAQ, XYZ2; lines |
| `rdr.cpp` GfxP2_Tex*, Scissor, ZWrite, DefRenderState; `misc.cpp` | no vertices: registers (TEX0, TEX1, ALPHA, TEST, PRIM, SCISSOR, ZBUF) | A+D |

## 2. What goes native

The vertices of the first three rows: everything the player sees in 2D. Lines stay packets (debug views only). The
register writes stay packets in this stage: textures are still found in GS memory by TEX0, which the 3D shares, so they
move with the cars and the track.

## 3. Where the native draws travel: inside the 2D packet

A native draw is a GIF tag in PACKED form whose only register is 0xF, **NOP**: the GS and every GIF walker skip its
quadwords, all 128 bits of each. The tag's NLOOP quadwords are ours:

    quadword 0                  magic, record kind, vertex count
    transform record            kx, bx, ky, by (floats): the element's, for the draws that follow, until the next one
    vertex, 3 quadwords each    x, y (float, GS pixels before the transform), z, rgba; s, t, q, flags

Why not a list of our own beside the packet (the first idea: records anchored to a packet position, as the side tags):

- **Order is free.** A native draw sits between the register writes before and after it. Nothing is merged by offset.
- **Everything that carries the packet carries them**: the kick queue to the reader's thread, the frame records and
  `rc_replay`, the corpus, and the front end's kept blocks (`rc_front_interp.cpp` k1End / k1Replay copies a tick's 2D
  bytes into the pictures drawn between ticks; a side list would have needed the same machinery again).
- No new record format, no second lifetime to manage, and the game's `buffIdx` still says how much was drawn.

The cost is that the bytes still pass through the 2D packet's buffer. That ends when the register writes go native too;
the records can then move to a buffer of their own without changing the writers or the reader's decoding.

## 4. Anchor and scale at draw time

`AnchorScope` measures an element (its box decides the side it keeps to) and then places it. With native draws it keeps
the box as the vertices are written, and puts one transform record in front of the element when it opens (identity);
closing it, it fills in the four floats. No vertex is touched again. The reader applies the transform in float.

The rules themselves (which edge, HUD and menu scale, split halves, full-screen fades left alone) are one function used
by both back ends.

## 5. The two back ends

`decomp/rc_draw2d.h`: `vertex(s, t, rgba, x, y, z)` and the open element. Chosen once a frame:

- **Native records**: Vulkan with the emulated GS off (the default).
- **GIF packets**, as today: OpenGL; Vulkan while the emulated GS runs too (F7, `RC_VK_GS=on`, screenshot pairs,
  reference frame records); and whenever a native function is compared with its original (the oracle, the shadow
  checker), so those keep comparing bytes. The packets and `AnchorScope`'s placement are unchanged there.

## 6. The reader and the draw list

The walker hands a NOP quadword run to the reader, which builds the same `GsVertex` the packet would have given: the
position after the transform rounded to 1/16 pixel by the same rule (`floor(v * 16 + 0.5)`), the same colour, ST and Q,
the registers as they stand. So **the draw list is bit for bit the one the packets gave**, and the recorded corpus
checks the conversion by itself, with nothing re-recorded.

The part of the position that rounding drops goes to the existing side channel (`SubpixSide`, one code a vertex), which
the enhanced picture already draws the VU1 vertices with. The 2D's is signed (rounded, not cut off), so its span says
so. At 4:3 with scales at 1.0x every transform is the identity and every position a whole pixel: no code, the same
picture. In widescreen, elements land up to 1/32 of a GS pixel from before: at 2160 lines at most 0.3 of a screen
pixel. The exact picture (`RC_VK_RESOLUTION=native`) ignores the channel.

The corpus hashes the list, not the channel, so the 2D's codes get a line of their own in the check log.

## 7. Batches

1. Defects and the Auto aspect. Done.
2. Writer and reader: `rc_draw2d`, the records, the reader's decoding, unit test against the packet form. Sprites and
   fonts. Check: quick corpus unchanged, pixels identical with the channel off.
3. HUD strips and rectangles; transforms in `AnchorScope`.
4. The channel for 2D vertices and its corpus line.

Each: both versions build, quick corpus, OpenGL by screenshot; at the end the full corpus, level 18 frame time, Vulkan
validation.

## 8. Risks

- A 2D packet consumer that does not know the records would draw nothing: there is one reader, and the emulated GS gets
  packets (section 5).
- A scope open across a packet send (`packetSending`): the transform is filled in before the send and repeated at the
  start of the next buffer.
- Guest memory differs from the original's in the packet buffer only; nothing reads it back (checked: every user of
  `pDmaBuff` / `buffIdx` is a writer, the kept blocks or the send).
