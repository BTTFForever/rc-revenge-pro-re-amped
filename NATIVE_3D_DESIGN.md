# 3D without PS2 packets (0.5 stage 4b: design)

TRUE_NATIVE_PLAN phase 4, after the 2D (HUD_NATIVE_DESIGN.md). Today every 3D draw is written as a PS2 DMA chain of VIF
packets that start VU1 programs; on Vulkan a reader thread decodes the chain and runs C++ versions of the programs. This
design has the game hand its draws to the renderer directly. OpenGL stays the emulated renderer and keeps the packets.

## 1. Audit: who writes 3D draw data

Everything reaches the chain through two functions in `decomp/src/rdr.cpp`, `Rdr_AddDmaCall` (call a packet) and
`Rdr_UploadProg` (load a VU1 program unless it is loaded):

| Writer | Draws | A draw is |
|---|---|---|
| `TRdr_VUShape`, `TRdr_VUShapeCell` (shape.cpp) | track cells, objects, car bodies | program + constants (camera, tint, lights) + mesh |
| the environment pass (`EnvRdr`) | reflections on cars and scenery | the same constants, its own program, the same mesh |
| `TERdr_VUShape` | Track Editor pieces | as the track |
| `Rdr_VUSkin` | boned characters and animals | program + constants + a matrix per bone + mesh |
| `Rdr_Water` | water | program + constants + mesh, no depth writes |
| `RdrPoly*` (rdr.cpp) | effects (the visfx files), object3.cpp, the collision debug view: triangles made each picture | vertices |
| `RdrAlphaAddToDmaChain` | the sorted transparent triangles | vertices, back to front |
| `RdrState_*` | six GS registers: blend, clamp, test, depth, PABE, scissor | state |
| `GfxP2_Tex*`, `GfxP2_LoadTexMip`, `GfxTex_Update` | textures to GS memory; animated ones again when they change | pixels |

A mesh (`pTri`) is a VIF packet built by the original tools and stored in the level file. The game changes it only when
the level loads (the texture addresses are filled in), with one exception: an object animated by its vertices (levels 2, 7,
8, 14, 19 and 20) has its mesh rewritten in place by `TSORender` every picture. The same mesh is sent again every picture it
is in view.

### How much of a picture

Recorded clips of 45 pictures, USA, 8 cars (`rc_replay --consumer lists|vifstat`). Triangles read, for the whole clip:

| Clip | Track, objects, cars | Reflections | Boned | Water runs |
|---|---|---|---|---|
| level 18 | 2.30 M | 383 k | 207 k | 1,395 |
| level 24 | 2.24 M | 273 k | 195 k | 1,395 |
| level 6 | 2.04 M | 338 k | 166 k | 1,395 |
| level 14 | 1.36 M | 390 k | 18 k | - |
| level 3 | 1.26 M | 410 k | - | - |
| level 5 | 765 k | 345 k | 78 k | 2,205 |

Level 18, a picture: 1,874 program runs, 19,806 VIF codes, 2,449 DMA tags, 110 program loads, 11.4 MB of stream. Of its
track triangles 42% are culled, 6% are behind the camera, 48% take the quick path and 1% need the slow one (near-plane
clipping). The other 3% were not broken down. Effects and sorted transparent triangles are not in this count.

### What it costs (level 18, 120 fps, one run; to be measured again on an idle PC before the first batch)

- Game thread: writing the constants and the chain, then comparing 3-4 MB of memory pages to find what changed, so that
  the reader thread can have a copy.
- Reader thread and its workers: 4.8-5.3 ms a picture (9.3 ms in split screen), shared by five threads. Decoding the
  packets is 1-2 ms of it; transforming, lighting and clipping the vertices is most of the rest.

- Game thread, found while preparing batch 1: the runtime's DMA also copies the whole stream (the 11.4 MB above) into a buffer
  for the emulated VIF1, which Vulkan does not use. To be timed with the rest; the records end it. (Read in the code.)

## 2. The two ways

**A. The same draw lists, without packets.** The game records typed draws; the C++ versions of the VU1 programs run on them
as now. The lists are identical bit for bit, so the corpus proves every step. It removes the decoding and the page
comparison. The vertices are still transformed on the CPU.

**B. Meshes on the graphics card.** Meshes and textures are uploaded when the level loads; transform, light, fog and
reflections run in shaders. It would remove most of the reader's time and the vertex upload, and positions stop being
rounded to the PS2's grid. The pictures would match the old ones only within a tolerance, and what the PS2 got from its
fixed order has to be rebuilt on purpose: draw order, the clipping rules, blending with the colour already there, and
depth rounding between coplanar surfaces (decals, shadows, road markings).

| Path | What B gains | What B risks |
|---|---|---|
| Track, objects, car bodies | the most: 80-83% of the triangles on levels 18, 24 and 6, 64% on level 5 | coplanar surfaces flickering; clipping at the camera |
| Reflections | 10-29% | must land on exactly the depths of the base pass |
| Boned | up to 7% | low, matrices as constants |
| Water | a few runs | low, own look |
| Effects, transparent triangles | nothing: they are made and sorted on the CPU each picture | - |

**Decision so far:** A first, path by path. B waits for the user's answer, with measurements from A. Nothing in A is
thrown away by B: B replaces what reads a mesh draw, not how the game records it.

## 3. How A works

- **The draws.** `render/gfx/draw3d_record.h` defines the records (as built in batches 1-4): State (the six registers),
  Mesh (a packet that stays from picture to picture: a mesh or a VU1 program, taken apart once) and Draw (constants written
  into a copy of a template packet: camera, tint, lights, a skin's bone matrices, the water's light; the template's codes
  with the copy's bytes). Effects' triangles and textures get theirs in later batches. They go in order into a buffer of
  our own, kept with the frame (`decomp/rc_draw3d.h` writes them).
- **Their place.** The frame's list of calls (`gRdr.pDmaTag`, one entry per `Rdr_AddDmaCall`) stays as the order of the
  draws; a moved path leaves a record for its entry instead of a packet. The walk takes the record where there is one and
  follows the call where there is none, so moved and unmoved paths mix, and the side tags, which name entries of that list,
  keep working. A record counts as many stream bytes as its packet had, so the draw lists' offsets do not shift either.
- **Meshes are decoded once.** The first use of a mesh turns its packet into a list of blocks and runs; later pictures
  reuse it. The texture fix-up and the level's end drop it. A vertex-animated object's vertices are copied with the draw.
  A check run decodes again and compares, so a mesh changed behind our back is found.
- **The same executor.** `Vif1Reader`'s executor takes operations (`Data`, `Bytes`, `ViewAdd`, `Run`), today made by the
  packet decoder. The records make the same operations. The double-buffer position and the registers a run leaves for the
  next one are kept: the slow path depends on them.
- **The choice** is made once a run, as for the 2D: records on Vulkan with the emulated GS off, packets otherwise.
  `RC_DRAW3D=packets|records` forces it. One set of game functions; only the last step (`Rdr_AddDmaCall` and the
  constants' writer) differs.
- **How they travel.** The records go with the frame's kick through the same queue to the reader thread (`KickQueue`), as a
  list beside it. The bytes that change every picture (constants, bones, effect vertices) are copied into it when the draw is
  made; a mesh is named by its address and copied once. The page comparison then no longer covers the 3D.
- **Recording.** Frame records (`RC_FRAME_RECORD`, the corpus's clips) are taken with packets, as they are today with the
  emulated GS on, so their format does not change. The corpus compares the live run's draw lists, which is where the records
  are checked.

## 4. Batches

1. The records beside the list of calls, and the state blocks. 2. Track, objects and cars. 3. Boned models.
4. Reflections and water (1-4 done, NOTES). 5. Effects and the transparent list. 6. Textures. 7. What is left of the page
comparison.

Textures come late because the 2D and every 3D path find theirs by GS address until then.

Each batch: draw lists identical with both settings, quick corpus, OpenGL checked, both versions, CPU and GPU times on
levels 18, 5 and 6 with 8 cars.

## 5. What "no PS2 draw data" will not cover at the end

- The OpenGL renderer: packets, the emulated GS and VU1, permanently (the user's decision).
- The level files: meshes and textures stay in the PS2 format on the disc and are converted when used.
- With A: the draw list's format. Positions are still on the PS2's 1/16-pixel grid and states are still GS register values.
- The debug lines.
