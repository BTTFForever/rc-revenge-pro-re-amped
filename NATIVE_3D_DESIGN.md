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
4. Reflections and water. 5. Effects and the transparent list (1-5 done, NOTES). 6. Textures. 7. What is left of the page
comparison.

Textures come late because the 2D and every 3D path find theirs by GS address until then.

Each batch: draw lists identical with both settings, quick corpus, OpenGL checked, both versions, CPU and GPU times on
levels 18, 5 and 6 with 8 cars.

## 5. What "no PS2 draw data" will not cover at the end

- The OpenGL renderer: packets, the emulated GS and VU1, permanently (the user's decision).
- The level files: meshes and textures stay in the PS2 format on the disc and are converted when used.
- With A: the draw list's format. Positions are still on the PS2's 1/16-pixel grid and states are still GS register values.
- The debug lines.

## 6. Way B: the triangles on the graphics card (the user's go-ahead, 2026-12-17)

Way A ended with batch 5; textures stay uploads until B8. B is the default since 2026-12-18 (the user's approval after
playing it); `RC_DRAW3D=records` (A) stays selectable beside it and OpenGL keeps the packets.

### What moves

The VU1 programs' work per triangle: the corners through the matrix, the depth bias, the facing and near tests, the
colours (tint, lights, the environment map), the projection, the guard-band and near-plane clipping. It moves to a
compute shader. What a program does per run and per texture block stays on the CPU, as in A: the records, the constants a run
loads, the texture and register blocks through the GIF reader (so the GS state, the textures and the list's order are
found as today), and the registers a run leaves for the next one. A block's triangles become one command,
`SHAPE_BATCH` (the run's constants, where its triangles are, how many), in place of three vertices each.

- **Where.** `runFamily`'s triangle loop (render/shape/fast_track.h) gives the block to a new `FastSink::batch`; the
  VIF1 reader passes it on (`Path1Sink::shapeBatch`, through the reader pipe as one event); the GIF reader writes the
  state and the batch into the list (`SHAPE_BATCH`: the run's twenty constant quadwords and the triangles' ten each).
  `Gs2dVk` gathers a list's batches into one input buffer and, before the list's passes, runs `shape.comp`
  (render/gs2d/shape_gpu.cpp: raw Vulkan between `rhi_cmd_external_begin` and `_end`, as the FidelityFX passes) with one
  invocation a triangle. It writes two `Gs2dPrim` records a triangle into a device buffer (the triangle, and the second
  half of a quadrilateral left by the near plane, or nothing), and the batch's draws read that buffer with the ordinary
  `gs2d.vert` and `gs2d.frag`: one pipeline set, no second fragment path. The batch's state words (blend, test, clamp,
  filter, scale) come from one template record made on the CPU.
- **Exactness.** A quick triangle (98% of those drawn) is computed by the fast path's operations in the same order, in
  32-bit floats rounding toward zero (SPIR-V float controls), no fused operations, the division in doubles; its corners
  go out at w = 1 as the sub-pixel float positions. So it has the positions, Z, colours and S T Q of A's picture, and the
  two pictures should be equal there. A triangle with a corner behind the near plane is cut by the program's own steps
  (clipOneInFront, clipTwoInFront: the cut corners keep the behind corner's colour, z, w and Q, and two in front give
  two triangles in the program's order); a corner beyond the guard band is drawn whole, its position not wrapped to the
  packet's 16 bits, and the GPU clips it to the target in place of the program's guard-band clipper: the same shape,
  not the same rounding. A triangle with a value the VU
  treats specially (the fast path's "odd", rare) gets the GPU's IEEE result.
- **Not everywhere.** B needs the scaled picture (the default; the exact 640 x 256 picture keeps A), the fixed-function
  blend (the exact blend keeps A) and a device with round-toward-zero 32-bit floats and doubles in shaders; otherwise A
  (the session log says which).
- **Blending.** A batch never takes the read path (the fixed-function blend, D-2D-1: within one level of the exact one);
  the alpha test that writes failing pixels is drawn as two passes over the batch (all passing parts, then all failing
  parts), which differs from the GS's order only where triangles of one batch overlap. For the cover map a batch covers
  the whole target.
- **Registers left behind.** Where a run's last triangle leaves registers that later packets read (the environment map,
  skin, the Track Editor's lights) that triangle is still stepped on the CPU, as in A, and its packet dropped.
- **Triangle data.** First streamed every picture into a ring (160 bytes a triangle); then kept on the GPU per mesh
  (uploaded when first drawn, dropped with the mesh), with only the data made each picture streamed (effects, the
  transparent list, vertex-animated objects). B2 (done): a kept mesh has a serial; a batch names it and an offset
  (`SHAPE_MESH`), its constants go once while they stay the same (`SHAPE_CONSTS`), the renderer uploads the mesh into
  its store at the first draw, and the shader writes only the drawn triangles' records, counted for an indirect draw.

### Order (one commit each, each measured and checked)

| Step | Path | Program |
|---|---|---|
| B1 | track, objects, car bodies (from the mesh records), streamed | TRdr |
| B2 | meshes kept on the GPU | - |
| B3 | effects, the transparent list, vertex-animated objects | TRdr (data of the picture) |
| B4 | the Track Editor's pieces | TERdr (four lights, colour matrix) |
| B5 | boned models | skin (a matrix per bone in the batch's constants) |
| B6 | reflections | Env (the same corner code as TRdr, so the depths are the base pass's) |
| B7 | water | water |
| B8 | textures uploaded at level load; the animated ones as they change; GS memory kept for the 2D and menus | skipped (below) |
| B9 | what is left: the 2D's and the menus' paths, cleanup, final measurements | measured (below); the default since 2026-12-18 |

**B8 (assessed, skipped).** The level's textures are in GS memory after its load ("GS textures to ..." in the log),
and the texture cache (`render/tex/tex_cache.h`) already decodes a TEX0 key again only when its blocks changed. What
a race still costs per cycle: the game's own uploads of its animated textures (17 - 19 transfers, 100 - 124 KB a cycle
on level 18; the flip-books change 20 times a second, so a new frame every third cycle at 60), their decoding, and a
new GPU texture for each changed one (about 17 a picture). With B7 the reader thread takes 1.4 - 1.9 ms a cycle, of
which the VIF walk, the references and the sink are 1.6; the texture work is inside the rest, 0.3 ms or less, and the
GPU's frame time is unchanged by it. Uploading at level load would save at most that, and it needs a model of what
the game's later transfers overwrite (the 2D, the menus, the animated textures, the split screen's second view): a
stale texture is a wrong picture, which the corpus's picture lists cannot catch under B. Left for later: a pool of GPU
textures reused by size, so a changed animated texture is an upload into an existing image, gets most of that 0.3 ms
with none of the risk.

**B9: final measurements (after B7; the user made B the default after it).** Alternated A, B, two rounds, the
GPU at the same clocks in every run (1200 / 7000 MHz, read-only nvidia-smi). Reader thread ms a cycle, GPU ms a frame,
the process's CPU seconds a second:

| fps | level | A reader | B reader | A GPU | B GPU | A CPU/s | B CPU/s |
|---|---|---|---|---|---|---|---|
| 120 | 18 | 5.09, 5.31 | 1.89, 1.84 | 1.47, 1.46 | 1.56, 1.59 | 2.38, 2.36 | 1.02, 1.05 |
| 120 | 6 | 4.90, 4.54 | 1.70, 1.59 | 1.45, 1.45 | 1.52, 1.61 | 2.22, 2.14 | 0.96, 0.94 |
| 120 | 5 | 4.07, 3.81 | 1.61, 1.51 | 1.86, 1.86 | 1.94, 1.70 | 1.64, 1.64 | 0.82, 0.83 |
| 120 | split, 8 cars | 3.64, 3.53 | 2.09, 2.06 | 1.58, 1.59 | 1.76, 1.74 | 2.25, 2.21 | 1.28, 1.31 |
| 240 | 18 | 5.71, 5.33 | 1.78, 1.89 | 1.47, 1.49 | 1.62, 1.67 | 3.58, 3.58 | 1.86, 1.89 |
| 240 | 6 | 5.30, 5.18 | 1.74, 1.77 | 1.51, 1.53 | 1.60, 1.67 | 3.63, 3.53 | 1.75, 1.85 |
| 240 | 5 | 4.27, 4.29 | 1.40, 1.33 | 1.38, 1.39 | 1.58, 1.67 | 2.90, 2.95 | 1.47, 1.47 |
| 240 | split, 8 cars | 3.80, 3.96 | 2.19, 2.21 | 1.53, 1.57 | 1.83, 1.93 | 3.26, 3.32 | 2.43, 2.46 |

B takes the reader thread from 3.5 - 5.7 ms to 1.3 - 2.2 ms a cycle and roughly halves the game's CPU use; the GPU
does 0.05 - 0.35 ms a frame more (the shader's work), far inside a frame of 8.3 (120) or 4.2 ms (240). No dead path
was marked for removal: A stays selectable (`RC_DRAW3D=records`) and is the exact reference B is checked against.

After B8, once way B is complete and the user has approved switching to it, exactness with way A is no longer needed: a
step of its own (with pictures for the user) can drop the PS2's 1/16-pixel grid and the double-precision maths
(`vuDivide`, `windowPos`), which make most of the compute shader's cost (about 0.12 ms a frame on level 18 at 120 fps,
where B's GPU time is 0.06 - 0.11 ms above A's), and give sharper geometry. A float-only exact divide was considered
for B3 and left out (risk for little gain while A is the reference); multiplying by the powers of two instead of
dividing changed nothing measurable.

B is on unless `RC_DRAW3D` names another way, or the run is a frame record or a comparison with the original
(`RC_FRAME_RECORD`, `RC_VK_VU1=on`, `RC_SHADOW=1`, `RC_DECOMP=0`), which keep the CPU's triangles unless `RC_DRAW3D=gpu` asks.
The corpus runs with `records` (its draw lists are A's). `RC_DRAW3D_GPU=trdr,terdr,skin,env,water` limits it to some programs, so that any path can be
switched back and compared.

**B7 (done): water.** The water program draws each triangle three times with GS state kicked between the passes (as
stored; in VU memory 10's colour after the header with VU memory 12 and the packet at 17; that colour with the texture
pushed from the point at VU memory 11 after the packet at 14; then the header and the packet at 20 put the state back).
It had no CPU fast path. `render/shape/fast_water.cpp` sends a block's triangles as three batches, one a pass (the pass in
the program number's second byte, so the three share their constants), with the same kicks between them: each pass is
drawn in its own GS state, and only triangles of one block that overlap on the screen change order. The block's first
triangle joins the others when a model of the kicks' register writes (PRIM, TEX0, CLAMP and A+D) shows that the state
before it is the state before the others (always, in the game); the run's last triangle is the reference's step. The
shader: TRdr's corners without the bias or the tint, drawn when facing, the push's reciprocal length as B6's.
Pictures: far water is identical to A's; near water differs by 1 - 3 levels (up to 21% of level 5's picture) on the
triangles that cross the guard band, cut by A's CPU clipper and drawn whole by B (above: the same shape, not the same
rounding). Making those equal means B's own copy of that clipper (a polygon cut into several triangles with A's
rounding of the new corners' S T Q) for every program, not only the water; not done.

### Checks for every step

- The game must not change: the corpus's race, cars, results, scenes, sound and card lines identical with B. The draw
  list lines change by design (batches instead of triangles) and are compared by picture instead.
- Pictures: the same tick drawn with A and with B (test clock, screenshots), compared per pixel: a threshold per channel
  and the share of pixels beyond it, and the worst pictures looked at by eye, particularly surfaces on top of each other
  (decals, shadows, road markings), reflections, clipping at the camera, fog and the sky. The worst cases are kept as
  before/after sets for the user.
- Coplanar surfaces that flicker are fixed in the renderer (depth bias, order or the PS2's depth precision), never in
  the game.
- Times: the reader thread, the game thread and the GPU per frame, at 120 and 240 fps, levels 18, 6 and 5 and an 8-car
  split. Validation clean. OpenGL untouched.
- Anything that looks worse or different in art (lighting, fog colour, effects) goes to the user with pictures first.
  Sharper geometry without the 1/16-pixel grid is expected.
