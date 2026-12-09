# True native: from the recompiled shell to a PC game

Status: plan (2026-12-10, user asked for it after the Vulkan renderer stages R1-R4). Nothing here is built yet.
Builds on `RENDERER_PLAN.md` "End state: no PS2 hardware emulation" (2026-11-18) and "Beyond graphics", and on
`PADS_CARD_DESIGN.md`; this file is the order of work across all of them, with today's status.

"True native" means: the shipped game is our C++ plus host libraries (SDL3, Vulkan, FFmpeg), with no PS2Recomp output
and no PS2 hardware emulation linked in. The recompiled game and the runtime stay as a separate test build, the
reference every native piece is checked against.

**The thesis (user, 2026-12-10):** not a 100% PS2-accurate copy, but the PC version the developers would make if
they revisited their source code today: the same game, content and feel, on a modern renderer (Vulkan), modern sound
and controls (SDL3). The PS2 had its own quirks like every console of its era; where a PC version would naturally do
something differently, the port may too. So bit-for-bit matching with the recompiled reference is a **tool** for
moving code safely, not a goal: it is kept while a piece moves, and dropped once that piece is checked. PS2-only
artefacts are candidates to leave behind: the GS's 1/16-pixel vertex snapping, `ee_float`'s PS2 rounding,
interlace/overscan, the 32 MB guest memory layout, the IOP and SIF. Behaviour that defines the game (physics feel,
AI, race results, timings players notice) is kept and checked by behaviour once bit-exactness ends.

## 1. Where things stand (2026-12-10)

| Layer | Today | Notes |
|---|---|---|
| Game code (everything the game's own source files compile to) | **native**: 1,730 of 2,486 functions (`tools/decomp_progress.py`); every game source file done since 2026-11-19 | bit-identical to the recompiled code through `ee_float` and the shadow checker |
| Sony SDK and C library | **recompiled**: 773 functions, 17 native | see section 2 |
| Sound and music (IOP sound driver, SPU2) | **native** (0.4, batches 1-8): SdrdrvHost, MusicHost, Spu2Mixer, SDL3 output | the emulated path stays as `RC_AUDIO=emulated` |
| Pads, memory card | **host stubs** (HLE) replacing every libpad/libmc entry point; the IOP's PADMAN/MCMAN load but sit idle | `PADS_CARD_DESIGN.md` section 0 |
| Movies | runtime MPEG/IPU stubs decoding with FFmpeg's MPEG-2 decoder | already a host decoder; the game's libmpeg calls are still recompiled |
| Disc reads | runtime CD stubs reading the disc image | |
| EE kernel (threads, semaphores, interrupts, vblank, timers) | runtime HLE (EeScheduler fibers) | not hardware emulation, but PS2-shaped |
| Picture, GL path (default) | emulated GS + VU1 | the reference |
| Picture, Vulkan path | **native**: GS and VU1 off (R2), VU1 work as CPU references on threads (R3), window resolution, AA, filters (R4) | the game still builds PS2 DMA/GS packets; VIF1/GIF are read on the host |
| IOP | still loaded at boot (seven IRX), idle once sound is native | `PADS_CARD_DESIGN.md` section 4: it can leave the build |
| Data model | 32 MB guest RAM, 32-bit guest pointers (`ptr32`), PS2 float rounding (`ee_float`) | `decomp/rc_guest.h`; what makes bit-for-bit checking possible |

## 2. The 773 recompiled library functions, by area

Grouped by name; counts approximate.

| Area | Functions | Examples | Likely end |
|---|---|---|---|
| Kernel and threads | ~60 | Create/Delete/Signal/WaitSema, Add/Enable/Disable handlers, `i*` interrupt-side calls | host kernel layer (phase 3) |
| SIF RPC (EE to IOP) | ~50 | `sceSif*`, `_sceRpcGet*` | dead once every RPC has a host server (phase 1) |
| Devices, debug, tty | ~55 | `sceDev*`, `sceDeci*`, `sceTty*`, `sceFs*` | stubs or dead |
| Disc | ~37 | `sceCd*` | host file reads (phase 3) |
| Pads | 29 | `scePad*` | already host stubs |
| Memory card | 21 | `sceMc*`, `mce*` | already host stubs |
| Movies | ~30 | `sceMpeg*`, `sceIpu*`, decode helpers | host movie player (phase 3) |
| Graphics setup, DMA, VIF | ~46 | `sceGs*`, `sceDma*`, `sceVif*` | dead as draw paths move to the native API (phase 4) |
| VU0 macro maths | 43 | `sceVu0*` | native, bit-exact first (phase 2) |
| C library, soft float, rest | ~140 | `malloc`, string/printf, `__fpcmp_parts`, `_fpadd_parts` | native or host libc (phase 2) |

## 3. Phase 0: before leaving the recompiled version (prerequisites)

1. **Vulkan as the default.** Fix the near-camera gaps and the split-screen flashing streaks (agent running
   2026-12-10). Run the Track Editor, championship, results and podium screens with the GS and VU1 off. Add a
   slow-GPU guard. Keep GL as the fallback and reference.
2. **0.4 as planned.** Native sound (done), native pads and card batches (`PADS_CARD_DESIGN.md` section 7), the IOP and
   its seven IRX out of the 0.4 build. Release notes.
3. **A reference corpus.** Before any phase removes recompiled code, record what the checks will need afterwards:
   `.pad` recordings of every mode (races on every level, both versions, split screen, championship, Track Editor,
   save and load), frame-record dumps (`.rcfr`) for the list checks, sound traces (`RC_AUDIO_TRACE`), and card images.
   The shadow checker and the recompiled test build keep working; the corpus makes the checks repeatable and
   independent of them.
4. **The data model stays.** Guest RAM, `ptr32` and `ee_float` stay through phases 1-4, so every step can still be
   proved bit for bit against the recompiled reference.

## 4. Phases

**Phase 1: the IOP gone** (0.4). Sound native, pads and card on host stubs, so nothing reaches the IOP except boot.
Remove the IOP emulator, the IRX loading and the SIF RPC paths from the shipped build; disc reads that go through the
IOP get a host path. Check: the corpus replays identically; the session log shows no IOP start.

**Phase 2: the SDK made native, bit-exact.** Decompile the library functions the game still calls, as the game code
was: VU0 macro maths, the C library and soft float first (leaf code, the shadow checker covers it), then the SDK
helpers that survive. Functions the host layers make dead are stubbed, not decompiled. Check: shadow checker per
function, the corpus.

**Phase 3: host platform layers.** Replace the runtime's HLE pieces with small host layers in our own code (as ico-pc's
`port/platform`):
- disc: host file reads behind `sceCd*`, keeping disc timing where the game depends on it (loading screens);
- movies: a host player behind the game's libmpeg entry points, drawn by the presenter at any resolution;
- kernel: threads, semaphores, vblank and timers on host primitives, keeping the game's frame tick and Smooth
  motion's passes;
- pads and card: the runtime's stubs moved into our tree (`PADS_CARD_DESIGN.md`).
Check: the corpus, frame timing logs, movie and loading-screen screenshots.

**Phase 4: the renderer's native API (RENDERER_PLAN P4).** Path by path the game stops building DMA/GS packets and calls
the renderer: HUD and fonts, cars and track, effects, the rest. Sub-pixel positions fit here (float positions straight
from the game's maths). As paths move, VIF1/GIF reading, `sceGs*`/`sceDma*`/`sceVif*` and the VU1 references go
dead. Check: the picture against the GL reference and against the native list path while both exist.

**Phase 5: the data model.** Native pointers and structs in place of guest RAM and `ptr32`; data files converted at load
time; card saves kept compatible through a converter. Plain floats instead of `ee_float` (in line with the thesis:
a PC version uses the PC's floats), which ends bit-for-bit comparison, so it comes last and behind a switch while
the corpus is compared by behaviour (positions within tolerance, race results, lap times). Then the recompiled
output and the runtime leave the shipped build; the test build keeps them.

## 5. Order and size

| Phase | Depends on | Size | Risk |
|---|---|---|---|
| 0 | - | medium (bugs, corpus, 0.4 batches) | low |
| 1 | 0.4 pads/card | small | low |
| 2 | 1 | medium (about 300 functions after dead ones are cut) | low: checkable |
| 3 | 1 | medium | medium: timing (loading, vblank, movies) |
| 4 | Vulkan default | large | medium: per path, picture checks |
| 5 | 2, 3, 4 | large | high: ends bit-exact checks |

Phases 2 and 3 can run alongside phase 4 (different files).

## 6. Decisions for the user (before each phase starts)

- Phase 0: which screens must pass before Vulkan becomes the default; whether GL stays shipped as a fallback.
- Phase 3: whether movies keep the disc's PSS files or allow replacement files (higher-quality movies).
- Phase 5: how old saves convert. (Plain floats are in line with the thesis; the behaviour checks decide whether
  any spot needs the PS2's rounding kept for feel.)

## 7. Agents

Opus by default (user, 2026-12-10: back to Opus after the streak-fix agent); ask before using Fable. Every batch gets an
independent re-check and a row in `AGENT_USAGE.md`; one agent on the builds and the game at a time.
