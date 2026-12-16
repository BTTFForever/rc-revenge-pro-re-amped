# Audio design for 0.4: a native sound driver, mixer and output

Status: study and design (2026-12-07, Opus). Batch 1 (reference traces), batch 2 (Dolby traces, `Spu2Mixer`),
batch 3 (`SdrdrvHost`, the shadow mode), batch 4 (`MusicHost`, its shadow), batch 5 (the live native path,
`RC_AUDIO=native`), batch 6 (sameness: `tools/audio_compare.py` and the live run matrix), batch 7 (latency) and
batch 8 (release: **native is the default**, `RC_AUDIO=emu` the reference) are built; NOTES.md "Native sound batch 1"
to "batch 8". Findings from them are marked "Batch 1" to "Batch 8" below. For players: `docs/AUDIO.md`.

Goal (user, for 0.4): replace the emulated IOP + SPU2 sound path with native code. A host sound driver answers the
game's own sound and music calls, our own mixer renders the voices, and a host audio output plays them. Wanted:
less delay than the emulation's buffer, the IOP's sound work out of the frame, and later 5.1/7.1. In stereo the game
must sound the same as today, and this must be checkable against the emulated path.

References: `RENDERER_PLAN.md` "Beyond graphics" items 5 and 8 and the "End state" table; ico-pc's
`docs/port/AUDIO.md`, which did the same job for ICO (a host SNDN2DRV server, a software SPU2, an SDL3 output on the
device's clock). Much of the design below follows ico-pc; the credit is theirs.

## 1. How sound works today

### The path, end to end

```
game code (native C++)            SfxPlay, SfxDoSfx, RevSfx*, BBTransferSRAM, BackdropPlayVAG, MusicRPC
  -> EE SDK (recompiled)          sceSdRemote / sceSdTransToIOP (libsdr), sceSifCallRpc
  -> SIF RPC (runtime)            blocking call into the IOP emulator
  -> IOP modules (R3000 interp.)  SDRDRV.IRX + LIBSD.IRX (effects), MUSICIRX.IRX (music, reads the disc)
  -> SPU2 emulation               ps2xIOP IopSpu2: 2 cores x 24 voices, 2 MB sound RAM, 48 kHz
  -> ps2_audio ring               PS2AudioBackend::submitPcm, 512-frame chunks, ring of 16384 samples
  -> raylib stream (miniaudio)    48 kHz stereo S16, 512-frame buffer, WASAPI shared mode
  -> Windows mixer -> speakers
```

The IOP runs the disc's own modules. `ps2_main` (`decomp/src/main.cpp`) reboots the IOP and loads seven IRX from
`\IRX\`. In 0.3 the session log showed all seven as `load-emulated` (run on the interpreter, not HLE). Where each runs
since 0.4 (corrected in PADS_CARD_DESIGN batch I2; the `[SIF module]` lines in session.log say which):

| module | size | role | sound? | 0.4 default (`RC_IOP=host`, native sound) | `RC_IOP=emu`, native sound | `RC_AUDIO=emu` (0.3's path) |
|---|---|---|---|---|---|---|
| SIO2MAN.IRX | 8 KB | serial bus for pads and cards | no | not run: answered as loaded (`load-hle`) | emulator, idle | emulator, idle |
| PADMAN.IRX | 42 KB | pads: never called (libpad is the runtime's host code; PADS_CARD_DESIGN.md) | no | not run (`load-hle`) | emulator, idle | emulator, idle |
| MCMAN.IRX, MCSERV.IRX | 82 KB, 6 KB | memory card: never called (libmc is host code) | no | not run (`load-hle`) | emulator, idle | emulator, idle |
| LIBSD.IRX | 25 KB | Sony's SPU2 library (register writes, transfers, effects) | yes | native sound host (`load-host`) | native sound host | emulator |
| SDRDRV.IRX | 7 KB | "sdr driver 1.4.0": the RPC server behind `sceSdRemote` (SID 0x80000701) | yes | native sound host (`load-host`) | native sound host | emulator |
| MUSICIRX.IRX | 395 KB (mostly stabs) | the game's music streamer (SID 0x12345): CD stream into SPU2 voices | yes | native sound host (`load-host`) | native sound host | emulator |

In the default no IOP emulator runs at all (the host IOP mode, PADS_CARD_DESIGN batch I1: IOP RAM a plain block, no
EE cycles forwarded); `RC_AUDIO=emu` implies `RC_IOP=emu`. A build with `RC_IOP_EMULATOR=OFF` (the releases from 0.5) has the default column
only. The rest of this section describes the emulated path, 0.3's and today's reference.

The SPU2 is advanced from the EE's cycle count (`PS2Runtime::advanceIopEeCycles` -> `IopSpu2::advanceTo`), so the
whole SPU2 render (48 voices, Gaussian interpolation, per output sample) runs on the game's thread, inside the frame.

### Effects: the sdrdrv commands

`decomp/src/sfx.cpp` (SFX.c), `revsfx.cpp`, `bb.cpp` (BBTransferSRAM) and `backdrop.cpp` (the intro's VAGs) call
`sceSdRemote(1, command, args...)`: one blocking RPC per call, up to six argument words, one reply word. Every
command the game uses:

| cmd | libsd call | used by | arguments | when |
|---|---|---|---|---|
| 0x8000 | sceSdInit | SfxInitFirst | 0 | boot |
| 0x8070 | sceSdSetCoreAttr | SfxInitFirst, reverb set-up | (0x800), (2/3, 1): effect enable per core | boot, level |
| 0x8010 | sceSdSetParam | many | entry, value: VOLL/VOLR (0x000/0x100), PITCH (0x200), MVOL (0x980/0xa80), EVOL (0xb80/0xc80) | per play, reverb depth |
| 0x8030 | sceSdSetSwitch | SfxDoSfx, stops, reverb | KON 0x1500, KOFF 0x1600, VMIXEL 0x1900, VMIXER 0x1b00 (+core bit) | KON once a frame when due; KOFF per stop |
| 0x8040 | sceSdGetSwitch | SfxDoSfx | ENDX 0x1700, 0x1701 | 2 a frame |
| 0x8050 | sceSdSetAddr | SfxPlay, partner voices, reverb | SSA (0x2040), LSAX (0x2140), EEA (0x1d00) | per play |
| 0x8060 | sceSdGetAddr | startPartner (Dolby) | NAX (0x2240) of the playing partner | when a Dolby rear/front voice starts |
| 0x80b0 | sceSdProcBatch | SfxDoSfx, RevSfxPauseFade | IOP address of a batch, count | once a frame when volumes or pitches changed |
| 0x80d0 | sceSdVoiceTrans | SfxTransEffect, BBTransferSRAM, BackdropLoadVAG | channel, mode, IOP address, SPU address, size | level load, intro |
| 0x80f0 | sceSdVoiceTransStatus | after each 0x80d0 | channel, wait | level load |
| 0x8130 | sceSdSetEffectAttr | SfxInitReverb | core, attr (mode 1 = room) | level |
| 0x8150 | sceSdClearEffectWorkArea | SfxInitReverb | core, channel, mode | level |

Data reaches the IOP first: `sceSdTransToIOP` copies EE memory (a VAG bank, or the volume/pitch batch built on the
stack) into IOP heap memory from `sceSifAllocIopHeap`; then 0x80d0 or 0x80b0 names that IOP address. The batch is
`sceSdBatch` records of 8 bytes (func 1 = SetParam, entry, value); SfxDoSfx sends volumes and pitches as one batch.

Rates, from the code and a traced 43 s race on level 4 (8 cars, autopilot; temporary SPU2 write log, now removed):

| what | rate |
|---|---|
| sdrdrv RPCs | about 3 to 6 per frame (2 ENDX reads, the batch, KON, plus 2 to 4 per new play) |
| pitch writes / volume writes (each side) | 168 / 167 per second (through the batch) |
| key-ons (KON register writes) | 2.8 per second; voices 0-15 of core 0 busy, 16-22 rarely, core 1 never in this race |
| new start addresses (plays) | 4 per second |
| reverb depth (EVOL) writes | 3.8 per second (RevSfxCalcReverb follows the camera) |

**Batch 1 traces (2026-12-07, `RC_AUDIO_TRACE`, NOTES "Native sound batch 1"), 100 s autopilot races, per second:**

| what | level 1 | level 4 | level 18 | split screen (level 1) | Europe level 1 |
|---|---|---|---|---|---|
| sdrdrv RPCs | 216 | 200 | 208 | 190 | 192 (ENDX at 50 Hz) |
| pitch / volume writes (each side) | 189 / 183 | 152 / 154 | 187 / 186 | 208 / 238 | 162 / 164 |
| key-ons | 3.2 | 3.0 | 3.3 | 4.6 | 3.1 |
| new start addresses (SetAddr SSA) | 3.2 | 2.9 | 3.3 | 4.6 | 3.0 |
| reverb depth (EVOL) writes | 7.2 | 3.7 | 5.2 | none (0 at the start) | 8.4 |
| effect voices keyed | core 0 0-18 | core 0 0-18 | core 0 0-17 | core 0 0-22, **core 1 0-2** | core 0 0-18 |

So the 43 s survey's figures hold. **Changed:** split screen does use core 1's voices; ProcBatch carries 8-12 writes
on average (at most 44).

**Batch 2: Dolby Surround** (sound mode 2; `usa-dolby-l1` against the stereo level 1 race): key-ons 4.95 a second
(3.15), key-offs 4.31 (2.10), voices core 0 0-22 and **core 1 0-9** in a single race, SSA 6.3 a second (3.7), PITCH 265
(189), VOLL/VOLR 280 each (183), ProcBatch 14.9 writes on average, at most 56; GetAddr NAX and SetAddr LSAX 0.9 a second
(stereo: no NAX reads, LSAX twice). ENDX reads, reverb, ADSR and music are as in stereo. The mode is `sfxVarG.mode`, saved with the game
(`pGameSaveData + 0x4c`), set by the Audio options row only when it is left with Select.

Voices: the game's own allocator (`GetFreeVoice`) hands out voices 0-46 lowest first and never 23 and 47 (voice 23
of each core): those two are the music's. Effect sizes: `effectList` 140 entries, `playList` 48, `voiceList` 48.

### Sample data and SPU2 RAM

| SPU2 RAM (bytes) | content |
|---|---|
| 0x0000-0x4FFF | reserved by the game (libsd's area; `SPUCurrentAddr` starts at 0x5000) |
| 0x5000 up | VAG effects: the generic bank (once), then the level's ambient bank. Sent by BBTransferSRAM with DMA in big transfers (seen: 973,696, 1,045,376 and 413,568 bytes); single VAGs by SfxTransEffect |
| below 0x1DFFFF / 0x1FFFFF | reverb work areas: core 0 0x1DD940-0x1DFFFF, core 1 0x1FD940-0x1FFFFF (room preset, 0x26C0 bytes each) |
| high RAM | the two music rings (core 0 and core 1 voice 23), refilled by PIO writes |

Effects are plain PS-ADPCM (VAG, 0x30-byte big-endian header skipped, 16-byte blocks, loop flags in the blocks).
The game's rate multiplier (`dwMulti = rate << 12 / 44100`) times the play's pitch gives the PITCH register; a
22,050 Hz VAG plays at 24 kHz, as on the console. Loop start comes from the block flags (`SfxGetLoopAddress`),
loop/one-shot from the last block (`SfxDetermineLoop`).

### Music: MUSICIRX and XA2 streams

`decomp/src/rcmusic.cpp` (RCMUSIC.c, MUSIC.c) binds SID 0x12345 and sends one `sceSifCallRpc` per command, a data
word in `sbuf`, and reads the first reply word (the callers ignore it):

| cmd | meaning | sent by |
|---|---|---|
| 0x8000 | init (data 0x4000) | MusicInit, once |
| 0x8100 | select file (its first sector, from sceCdSearchFile) | MusicPlay |
| 0x80e0 | stream mode (1) | MusicPlay |
| 0x50 | play channel | MusicPlay |
| 0xc0, 0xd0 | next file's size; its last sector | MusicSwitch, MusicSwitchFront |
| 0x90 | switch at the same musical place (ratio << 20 + sector; ratio 0x200 or 0x213) | alternate track, last lap, chains |
| 0x7ff0 | switch at once (front-end track) | MusicSwitchFront |
| 0x8060 | switch channel (front end's track has 8 stereo pairs) | RCMusicSwitchAlternate in the menus |
| 0xa0 | pause 0, resume 1/2 | pause, fades |
| 0xb0 | volume (0x3100 = the user's level) | every frame of a fade, volume changes |
| 0x8070, 0x8040 | stop, terminate | level end; terminate never |

Rate: a handful of commands per track change; 0xb0 once a frame while a fade runs (fades last 10-100 frames).

The tracks are `\MUS1\*.XA2` and `\MUS2\*.XA2` (36 files, 6-48 MB). An XA2 file is a 2048-byte header (word 0 the
channel count: 2, or 16 for FRONTEND.XA2; then each channel's size) and sector-interleaved PS-ADPCM channels.
MUSICIRX (its stabs name CDStreamRead/Seek/Update, MusicirxSwitch, SwitchFront, SwitchChannel, DoubleBuffer, Pause,
SetVol) reads sectors through the IOP's cdvdman into a CD buffer and copies them into two SPU2 rings, one per voice
23, by the DATA port (PIO, 1 KB pieces). Each ring has two halves with an SPU2 IRQ address at each half; the IRQ
tells the module which half to refill. Measured: 24,570 bytes/s per channel, both voices at PITCH 0xE63
(43,160 Hz), refills about 12 times a second per channel. **Batch 1:** both rings (byte addresses 0x1E1000-0x1E2FFF, a 4 KB ring per
channel with an IRQ address at each 2 KB half) are written through **core 0's** transfer address and data port, in
32-halfword runs with an ATTR write (DMA mode bits) between runs, about 800 ATTR writes a second; 49,200 bytes/s in
all, 24 IRQs a second in races, 96 a second in the front end (FRONTEND.XA2). The module also runs a loop point per track and the
"switch at the same place" arithmetic.

### What of the SPU2 the game uses

From the code and the trace:

| feature | used? |
|---|---|
| ADPCM voices, 47 for effects + 2 for music | yes; usually under 16 at once |
| ADSR | registers set once by sceSdInit to ADSR1 = ADSR2 = 0 for all 48 voices and never changed; stops are the game's own 5-frame volume fade, then KOFF |
| pitch | yes, every frame for engines (batch) |
| volume | fixed levels (bit 15 clear), never sweeps; negative right volume for the Dolby rear voice (out of phase). **Batch 2:** written as `0x7FFF + value` (bit 14 set: a negative 15-bit volume, 0x78xx-0x7Exx), so the rear voice is +a left, -(a+1) right; VOLL is never negative |
| loop addresses | SSA from the game; LSAX set by the game for Dolby partner voices; loop start otherwise from the block flags |
| NAX read | yes (0x8060), to start a Dolby partner where its other voice has got to; the reply is a byte address. **Batch 2:** 0.9 a second in a Dolby race; 8 of 101 (16 of 97 in the front end) read the wrong place, because startPartner passes the new voice's core with the partner's unreduced index: the same index on core 1, or past voice 23 into other registers (0x2d8, 0x9b0, 0x19a8, 0x1f80). The game then starts a rear voice at the sample's start, a front voice at a low address |
| ENDX read | yes, twice a frame, to free voices of ended one-shots. **Batch 2:** voices that are off still walk sound RAM in the emulation (PITCH 0x3FFF from sceSdInit) and set ENDX bits; half the replies are 0xffffff, and skipping that walk changes thousands of replies a race |
| PMON (pitch modulation), NON (noise) | no (written 0 at init; **batch 1:** sceSdInit writes core 1's PMON/NON twice and never core 0's, which stay 0 from reset) |
| reverb | the game sets it up: room mode on both cores, all voices sent (VMIXEL/VMIXER), depth per level (levels 2, 4, 5 of each group of 12: EVOL 0x28/0x50/0x46 << 8, varied by RevSfxCalcReverb). **Batch 1 differs:** EVOL is written non-zero on levels 1, 4 and 18 (`RC_BOOT_LEVEL` numbering; up to 0x5000, 0x7800, 0x5000) several times a second, and stays 0 in split screen; the room preset (SetEffectAttr, ClearEffectWorkArea) is written once at start-up, in every trace (`tools/audio_ref/libsd_tables.txt`). **The emulated SPU2 has no reverb unit at all**, so today's sound is dry |
| core 0 into core 1, MVOL | yes (AVOL 0x7FFF, MVOL 0x3FFF) |
| IRQ | only MUSICIRX's ring halves |
| AutoDMA input | no |

The emulated SPU2 (`third_party/ps2recomp/ps2xIOP/src/emulator/devices/iop_spu2.cpp`) is the reference for "sounds
the same": ADPCM decode, a 4-point Gaussian interpolation from its own kernel, the ADSR stepper with its own rate
formulas, fixed volumes (`value << 1`, bit 15 ignored), VMIXL/R masks, core 0 into core 1, master volume, clamp. No
reverb, no sweeps, no noise, no PMON. Note: it steps every voice whose PITCH is not 0 even when off (for IRQ
addresses), and sceSdInit writes PITCH 0x3FFF to all 48 voices, so idle voices cost CPU today.

### Movies

The movies (`\SPLASH\*.M2V`) are video only. The intro's sound is `LEFT.VAG` and `RIGHT.VAG`, loaded and played by
`BackdropLoadVAG` / `BackdropPlayVAG` on voices 0 and 1 through sdrdrv (pitch 0xE63). The new driver carries them
with nothing extra. Item 6's host movie player needs no audio path in 0.4.

### The Steam Controller speaker

`decomp/rc_speaker.cpp` taps the game side, not the output: `speaker::spuUpload` in SfxTransEffect and
BBTransferSRAM (bytes on their way to SPU2 RAM) and `speaker::played` in SfxPlay, `placed` in RevSfxPlay3D. These
calls stay where they are and keep working on both paths. With a faster main output the speaker and the speakers
play closer together, which was the reason for the Low latency setting.

## 2. Latency today

From NOTES "Low-latency audio" (2026-12-07) and the survey run (Normal):

| stage | delay |
|---|---|
| the game's own key-on delay (`wDelay` 1: KON at the next SfxDoSfx) | 0-17 ms (the game's behaviour, kept) |
| the RPC and the IOP serving it | small: batch 1 measured 0.003-0.015 ms of host time per sdrdrv call |
| SPU2 output handed over in 512-frame chunks | 0-10.7 ms |
| ps2_audio ring | Normal: primed 4096 samples (42.7 ms), measured 45-58 ms queued; Low: primed 2048 (21.3 ms), trimmed past 4096 |
| raylib/miniaudio stream, 512-frame buffer | about 10-21 ms |
| Windows shared-mode mixer and device | 10-30 ms |

So from the game's write to the speaker: roughly 70-110 ms in Normal and 45-80 ms in Low (sum of the stages; not
measured end to end). Low at 1536 or 1024 samples underran; the emulation's chunked, EE-clocked production is what
needs the cushion.

Target with the native path, as ico-pc measured with SDL3 at 10 ms periods: about 25-30 ms from the game's write to
the speaker, the same in every scene; with 5 ms periods (if the device allows) about 15-20 ms.

**Measured (batch 7, NOTES "Native sound batch 7 (latency)"; from the key-on call to the mix Windows hands the device,
medians):** emulated Normal 113-121 ms (range 106-127, and about 40 ms more after five minutes as its ring fills),
emulated Low 86 ms (80-94); native Normal 35 or 45 ms, native Low 30 or 40 ms. The stream and Windows part of the
emulated path is 55 ms, not the 20-51 estimated. Native's two values are one device period apart and settled when the
device opens (SDL's WASAPI buffer holds one or two periods); the device period is 10 ms at both settings (shared
mode), so Low is 5 ms less lead and nothing else.

## 3. The design

### 3.1 Where the calls are taken: host RPC servers at the SIF layer

Two places could take the calls:

- **A. At the SIF layer (recommended).** Host services in the runtime answer SID 0x80000701 (sdrdrv) and SID 0x12345
  (MUSICIRX) in place of the IRX. In native mode `sceSifLoadModule` of LIBSD, SDRDRV and MUSICIRX is answered as
  loaded without running them. ps2xIOP already has the hook (`IopService`, "generic HLE services"; a dormant LibSd
  service sits on 0x80000701 today).
  For: one place catches every caller (sfx, revsfx, bb, backdrop; native and recompiled code alike); the game code
  and the oracle/fuzz setups (which fake `sceSifCallRpc`/`sceSdRemote`) do not change; the boundary is the small,
  stable sdrdrv command set above; the emulated path stays the same code minus three module loads.
  Against: data still travels through IOP RAM (`sceSdTransToIOP`, `sceSifAllocIopHeap`), so the IOP emulator's
  memory stays in use. That is fine while the IOP still runs (correction: not for pads and cards, which never used it; the host IOP
  mode in PADS_CARD_DESIGN.md takes this up).
- **B. At the game's wrappers in native code** (`sdRemote()` in sfx.cpp, `MusicRPC`, the direct `kSdRemote` calls in
  revsfx/bb/backdrop). Shorter path, no IOP RAM. But four files change, the recompiled libsdr would still be called
  by the oracle's originals, and every caller needs the switch. Better later, when the IOP goes (End state).

### 3.2 The host sdrdrv (effects)

`SdrdrvHost` implements the twelve commands as libsd does, as SPU2 register writes and transfers into the mixer:

- Register writes go into the mixer's command queue (3.5), stamped "before the next rendered frame".
- 0x80b0 reads the batch records from IOP RAM (through `IopHost` memory) and applies them as SetParam writes.
- 0x80d0 copies the bytes from IOP RAM into the mixer's sound RAM (a transfer event); 0x80f0 returns done.
- 0x8040 (ENDX) and 0x8060 (NAX) answer from the mixer's last published state (a snapshot after each render block).
  The answers may be up to one render block older or newer than the emulation's; the effect is at most a frame's
  difference in when an ended voice is freed. **Batch 6:** measured from the traces (key-on to the first ENDX read
  that shows the voice, per sample and pitch): native frees a voice 0.3 game frames (2.7 ms) later than emu on
  average in races and 0.1 earlier in the front end, single sounds within -1 to +2 frames, so always within one ENDX
  read (2 frames); the same key-on counts, no extra steals, nothing in the dumps.
- 0x8000 (sceSdInit), 0x8130 (SetEffectAttr), 0x8150 (ClearEffectWorkArea) write what LIBSD.IRX writes. That
  sequence is captured from the emulated path (batch 1) and kept as a table, so the init matches exactly (ADSR 0,
  PITCH 0x3FFF, VMIX masks, MMIX 0xFF0/0xFFC, the room preset's registers).

The check for this layer is exact: in "shadow" mode the emulated path runs and each RPC is also fed to `SdrdrvHost`;
its register writes must equal, in order and value, the writes SDRDRV.IRX + LIBSD.IRX made for the same RPC.

**Batch 3 (built, `audio/sdrdrv_host.*`, `audio/sdrdrv_shadow.*`, NOTES "Native sound batch 3"; not driving the game
yet).** `SdrdrvHost` is written from the two modules' R3000 code, not from the batch 1 tables: every write is derived
(libsd's register table, the per-export formulas, the reset and the room preset), and the tables are what it is
checked against. It talks to an `Spu2Port` (write16, read16, dmaWrite) and an `IopRam`, so the mixer, a recorder or a
replay can stand behind it. What differs from the list above, or was not known when it was written:

- **Replies.** sdrdrv keeps one static result word. Commands with a result (Init, GetParam, GetSwitch, GetAddr,
  ProcBatch, VoiceTrans, VoiceTransStatus, SetEffectAttr, ClearEffectWorkArea) store it; SetParam, SetSwitch, SetAddr
  and SetCoreAttr do not, and their reply is whatever the last such command left (so after an ENDX read they "return"
  the ENDX mask). The reply is 16 bytes, words 1-3 zero. The host keeps that word; the EE code does not use those
  replies, but they are compared.
- **Reads are part of the commands.** SetCoreAttr reads ATTR and rewrites it with one field changed; VoiceTrans reads
  ATTR, sceSdInit reads back the voice registers it wrote to core 1 and copies them to core 0, the reset polls STATX.
  So the port has read16, and 0x8040/0x8060 are register reads like the others: no separate "snapshot" interface.
  ENDX and NAX come from whatever stands behind the port at the moment of the call (the mixer's state after its last
  rendered block, in batch 5).
- **0x80d0 is more than a copy.** VoiceTrans writes the transfer address twice (masked, then as given), sets ATTR's
  transfer bits, and the DMA goes in 64-byte blocks (the size rounded up). The transfer ends in libsd's DMA interrupt
  handler, which clears ATTR's transfer bits and sets the flag 0x80f0 waits for: on the IOP that lands inside the
  same RPC (ClearEffectWorkArea's 1 KB pieces) or inside the following VoiceTransStatus (sample banks). The host has
  `transferInterrupt(core)` for it and runs it in the status call if its owner has not.
- **sceSdInit is not a fixed table.** It holds two things outside the SPU2 file: writes at 0xB60 (dropped by IopSpu2
  and by the host's port), and the 16-halfword idle block at SPU2 0x5000, written through the data port, which
  contains a pointer relocated with LIBSD.IRX's load address (0x41100 + 0x3d90 here). The host writes the value of
  today's load; if the IRX set ever changes its order of loading, the emulated path's block changes and the shadow
  shows it.
- **libsd is shared.** MUSICIRX calls the same LIBSD.IRX for its ring transfers (core 1 for the DMA, 4 KB at a
  time). libsd's per-core transfer state and its interrupt handler serve both drivers; an interrupt for the music's
  DMA can be served inside an sdrdrv RPC (seen once in the boot and once in the Dolby front-end trace). In the native
  path the music host (batch 4) has its own transfers, so the two no longer share that state. Whether anything leans
  on the sharing (a music transfer and a sample-bank transfer overlapping on one core) was not looked for.

### 3.3 The mixer

`Spu2Mixer` (a new host library, `rc_audio`, not in ps2xIOP): the voice, envelope, interpolation and mix model of
today's `IopSpu2`, copied (both are GPL-3, like the project) so that it renders the same samples, with:

- a register-write and transfer API (queued, applied at block starts) instead of IOP cycles;
- block rendering (up to 256 frames at once) and idle voices skipped (no IRQ needs them on the host; the music
  engine reads the ring position directly);
- per-voice output taps and destination buses, unused in 0.4 stereo but there for surround (3.7);
- optional later: the SPU2 reverb (psx-spx's formula and the room preset, as ico-pc's `spu2.c`), off by default in
  0.4 so the sound stays as today (decision 4).

**Batch 2 (built, `audio/spu2_mixer.*`, library `rc_audio`, not in the game yet):** as above, with: events stamped
in output samples (the trace's clock) or "now"; reads (`read16`, ENDX, NAX) apply the events due at the position first;
idle voices walked in whole blocks before every event and read and after each render call (exact: ENDX and NAX
replies match); per-voice taps (each voice's left/right before the core's saturation); destination buses not yet (batch
10). `rc_audio_replay` renders all ten traces (batch 1's and the two Dolby ones) bit-identical to IopSpu2's PCM from
the first sample, every ENDX/NAX reply and IRQ count equal; 0.15-0.27 ms per 1/60 s of audio (IopSpu2 0.32-0.38,
the mixer without the idle skip 0.37-0.44); planted faults fail it (NOTES "Native sound batch 2").

Why copy rather than write clean-room as ico-pc did: "the same as today" is then provable sample for sample, and the
model's quirks (ADSR 0 gives a 15-sample dip to 1/16 and back at every key-on; the kernel's own Gaussian table) are
kept without having to rediscover them. The reference `IopSpu2` stays untouched in ps2xIOP for the emulated path.

### 3.4 Music: a host MUSICIRX

`MusicHost` answers SID 0x12345 and keeps the module's behaviour:

- 0x8100 selects a track by sector; the track's bytes are read from the disc image (the runtime's ISO reader, by
  LBA) on a loader thread: the whole file (10 MB) or, for FRONTEND.XA2 (48 MB), in chunks ahead of play.
- Playback stays on the SPU2 voices 23 of both cores at PITCH 0xE63, fed into their rings in the mixer's sound
  RAM as MUSICIRX does, but refilled by the mixer thread when the voice's position crosses a half, not by IRQ.
  The music then goes through the same interpolation and volume as today and compares sample for sample.
- Switch, switch-at-same-place (ratio), channel switch, pause/resume, loop points and volume follow MUSICIRX's
  code. This needs a reading of its R3000 code (stabs help: function names, globals `cdstreamVarG`,
  `musicirxVarG`) and is the part with the most unknowns (batch 4).
- Commands return at once; the module's own seek time on a disc is not imitated unless the comparison shows a
  difference that matters (decision 10).

**Batch 4 (built, NOTES "Native sound batch 4").** `MusicHost` is written from the module's code and keeps its
.data/.bss as the IRX's bytes. A poll of voice 23's NAX replaces the IRQ: a pass over an enabled IRQ address runs the
callback once, and the stream thread's semaphore counts as the IOP kernel's. It is identical to the emulated path in
every scenario run, live (`RC_MUSIC_SHADOW`) and offline sample for sample, with the IRX's own IRXTrace lines as the
second witness. Accepted, counted differences:
- status words 3-5 of replies;
- iterations an RPC overtook;
- split interrupts of the emulated SPU2;
- log lines differing only in the play position.

Open for the user:
- **Seek timing.** The emulated CD is instant, so the host's instant reads match today; a real drive's seek delay
  is not modelled (decision 10 stands: keep it instant).
- **An RPC inside the IRX's iteration.** A channel switch can reach the IRX's left ring one half before its right
  ring, because the RPC thread preempts the stream thread. The host's iteration is one piece, so it switches both
  rings at the next half: about 50 ms of one channel differs at a menu change. Recommendation: keep the host's order.
- **Unchecked.** SwitchFront 0x7ff0 and the boat alternate-track Switch were never sent in a run, so they are carried
  from the code but unchecked. Also unchecked: a Switch while paused, a Pause during a seek's header skip, and a loop
  reached inside a Switch's pending chunk.

### 3.5 Threading and the output

- **Clock.** The mixer renders on the audio device's clock: SDL3's audio thread calls back for frames, the
  callback renders them (plus one period of lead) under one audio lock, as ico-pc's pull path. The EE thread no
  longer renders sound at all; it only queues commands.
- **Commands.** The driver and music host run on the EE thread inside the RPC (synchronous, as today). They take
  the audio lock only to push writes and read the snapshot; the lock is never held across a fiber switch. The
  callback tries the lock for at most a quarter period; if it misses, the queued lead plays and silence ramps in,
  nothing is lost (ico-pc's scheme).
- **Bound.** The mixer may not run more than about 120 ms ahead of the game's own time (vsyncs stepped), so a
  stalled game does not let effects play out of sync (ico-pc's `LEAD_MAX_FRAMES`).
- **Output.** One SDL3 audio stream, 48 kHz stereo S16 (later 6 or 8 channels), the device period asked as 480
  frames (10 ms) by default and 240 frames (5 ms) for the Low latency setting (`SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES`;
  Windows may round it). SDL3 is already linked in every build (gamepads), so no new dependency.
- **Device events.** Default device changes and removal follow SDL3 (the stream moves to the new default). A slow
  device open happens off the main thread (ico-pc issue 203).
- **The old output.** In native mode the raylib stream is not opened and the emulated SPU2 has nothing to play
  (no sceSdInit, all PITCH 0), so its per-sample loop is near idle; it is also told not to submit PCM.
- **Batch 5 (built, NOTES "Native sound batch 5").** As above, with these details:
  - The lead is the period asked (480 or 240 frames), at most the device's period. WASAPI shared mode gave a
    480-frame period for 240 asked, so Low only shortens the lead (5 ms queued against 10).
  - The render goes in chunks of up to 240 frames, and the music is polled after each.
  - The bound is anchored at the EE scheduler's `vsyncTick`. It holds only at start-up, before the first vblank.
  - The worker thread does several jobs:
    - opens the device;
    - reopens it 1 s after a loss;
    - reopens it on a latency change;
    - is the clock when no callback has run for 250 ms, rendering and dropping the sound so ENDX/NAX keep moving;
    - prints the stats.
  - IopSpu2 is made silent (`g_spu2Silent`) rather than left idle.
  - Ten threading points for the review are in NOTES (summed up at the top of `audio/native_sound.h`). The open ones:
    - a disc read on the audio thread under the lock, on a cache miss;
    - ENDX/NAX reads see the rendered position, up to 20 ms ahead;
    - a music Start between an sdrdrv VoiceTrans and its status rewrites core 1's ATTR.

### 3.6 The switch and the reference path

- `RC_AUDIO=emu|native` for a run; settings.ini `audio_engine=emu|native` (not in the menus in 0.4, decision 6).
- emu: exactly today's path (all seven IRX, IopSpu2, ps2_audio ring, raylib). native: the three sound IRX not run,
  host services on the two SIDs, `Spu2Mixer`, SDL3 output.
- Both paths keep `PS2X_AUDIO_DUMP` (the PCM as rendered) and `PS2X_AUDIO_STATS`; a new `RC_AUDIO_TRACE` logs every
  sound RPC with its frame and reply, and the SPU2 writes with their time (batch 1), on both paths.
- shadow (test only): emu plays, and the host driver also receives every RPC and compares its register writes.
  **Batch 3:** `RC_AUDIO_SHADOW=1` (or `=<report file>`): per RPC the writes and transfers in order, the reply bytes
  and the registers read. The host's reads are answered with the values the IRX read in that RPC, in order, so the
  comparison does not depend on the SPU2's clock. Off, the game is unchanged (the hooks are the `RC_AUDIO_TRACE` ones:
  a null pointer test each).
- **Batch 5:** done as above.
  - The modules are replaced at `sceSifLoadModule` by leaf name (`[SIF module] load-host`), so the other four IRX
    still load.
  - The dump and stats lines exist on both paths. The native stats line has its own fields: misses, the bound,
    late pulls, clock frames, RPC and music time.
  - On native, `RC_AUDIO_TRACE` holds the RPCs and frame times but no SPU2 writes.
  - `RC_AUDIO_SHADOW` and `RC_MUSIC_SHADOW` are not installed on native.
- **Batch 8:** native is the default: with no `audio_engine` line and no `RC_AUDIO`, and for any value but `emu`.
  `RC_AUDIO=emu` / `audio_engine=emu` is today's path, unchanged, with 0.3's ring and its Low setting. The shadows
  therefore need `RC_AUDIO=emu` now. The native output has a gain of 0.6875 on its SDL stream (the emulated path's
  level, decision 9; `RC_AUDIO_NATIVE_GAIN` for a run), after the mixer and the dump.

### 3.7 Dolby, 5.1 and 7.1 later (on top, no game logic changes)

As planned in RENDERER_PLAN item 8. The game in Dolby mode (sound mode 2) already gives each 0x40-flagged sound a
rear voice and splits its volume by the front/back pan; `SetDolbyVolume` then folds the rear voice to mono out of
phase. For 5.1/7.1 the host driver learns which voices are rear voices (a read-only hook in `SetDolbyVolume` and
`SfxPlay`, like the speaker's, giving play id, voice ids and the rear left/right before the fold), and the mixer
routes front voices to FL/FR and rear voices to SL/SR (7.1: BL/BR too) with the game's own rear lookup; music to
FL/FR; optional centre and LFE. A settings row: stereo / Dolby Surround (the game's matrix) / 5.1 / 7.1.
Headphone surround (HRTF) could later feed the 5.1 bed to OpenAL Soft's virtual-speaker HRTF (decision 1).

**Batch 2 (the Dolby traces):**
- A rear voice can be told from the register stream alone: right volume negative (bit 14 set, bit 15 clear), left
  positive and equal in size (+a / -(a+1)). Its level survives, its left/right split does not: SetDolbyVolume averages
  the rear left and right before the registers. So a register-only router could send such voices to the rear pair as
  mono; the read-only hook in SetDolbyVolume is still what gives a stereo rear (SL/SR, and BL/BR for 7.1).
- Front voices of Dolby sounds are ordinary stereo volumes scaled by the front/back pan; a sound's two voices start
  apart (front 0x36 bytes ahead, rear 0x36 behind, or at the sample's start after a wrong NAX read), so they are not
  sample-aligned copies: route by voice, do not try to recombine pairs.
- In Dolby mode a single race uses core 1's voices (0-9), so the buses need both cores' taps (the mixer has them).
- The game itself must be in mode 2 for any rear information to exist; a 5.1 setting means "Dolby inside, routed by
  voice outside", and the stereo fold must not reach the front speakers then (the rear voice's -(a+1) right side would
  cancel in a downmix).
- Not traced: Dolby in split screen (RevSfxPlay3DCombine computes the front/back pan there, RevSfxPlay3D does not).

## 4. The checks

### 4.1 "Sounds the same"

| level | how | pass |
|---|---|---|
| driver | shadow mode: per RPC, host register writes vs SDRDRV.IRX's, on a boot, a front-end walk and three races. **Batch 3:** done live (`RC_AUDIO_SHADOW`) and offline (`rc_sdrdrv_replay <trace>`: `SdrdrvHost` over a `Spu2Mixer` fed the trace, against the trace's own writes and replies; the traces are its regression test) | identical sequences, transfers and reply bytes |
| mixer | offline replay: one register/transfer trace (from `RC_AUDIO_TRACE`) rendered by `IopSpu2` (reference, linked from ps2xIOP) and by `Spu2Mixer`, same write times | bit-identical PCM; per-voice outputs identical |
| music | per scenario (front-end start and channel switches, race start, alternate switch, last lap, pause/resume, fades): native vs emu music-only dumps, aligned by cross-correlation | identical after alignment over 30 s, or at most 1 LSB |
| whole game, live | `PS2X_AUDIO_DUMP` of both paths for the same `.pad` recording or `RC_BOOT_LEVEL` autopilot race (levels 1, 4, 18; split screen; pause), aligned per 1 s window | per-second RMS within 0.5 dB, spectra within 1 dB per band; no extra clicks (a click detector on sample steps); live timing differs, so not exact |
| ears | the user A/Bs `RC_AUDIO=emu` and `native` | "same" |

A tool `tools/audio_compare.py` does the alignment, RMS, spectrum and click counts; the offline replay is a small
test program next to `Spu2Mixer` (`rc_audio_replay`).

**Batch 6:** the "whole game, live" row was run (NOTES "Native sound batch 6"). Its limits as written hold only where
the two runs make the same samples (the intro, music alone): two emulated runs of the same autopilot race already
differ by 0.6-0.9 dB a second at the median, because the race is not the same race (the AI is seeded from the timer).
So the row is judged in two parts: the written limits on windows whose waveforms match, and for the rest the
native-against-emu differences against the differences between runs of one path (the "floor", `--floor`).

### 4.2 Latency

- Software part: a test switch `RC_AUDIO_MARK` plays a known short sound at chosen frames and logs the time of the
  call (QPC). The mixer logs the time its first non-zero sample of that voice is handed to SDL, plus SDL's queued
  amount. That gives write-to-handover and the queued time.
- End to end before the hardware: `tools/audio_latency.exe`, a small WASAPI loopback recorder (records what the
  Windows mixer sends to the endpoint, with QPC times) finds the marks' onsets. Same method for emu Normal, emu Low,
  native 10 ms and native 5 ms. The DAC/driver part after the endpoint is the same for both paths and is left out.
- Also logged: underruns and misses over a 5-minute race, and the EE thread's time per frame spent in the IOP and
  the sound RPCs (before/after), to show the sound work left the frame.

**Batch 7:** done as above (NOTES "Native sound batch 7 (latency)"). `RC_AUDIO_MARK` plays a sound of its own (a
4.7 ms square burst sent to sound RAM 0x4800, voice 46) on both paths and by default silences the game's own sound, so
the marks are alone; the emulated path logs the mark into and out of its ring as well. The recorder is
`tools/audio_latency/` (target `audio_latency`), `record` and `analyze`. 5-minute native races: 0 missing frames, 0
lock misses, 0 late pulls at 10 and at 5 ms. EE sound time per frame: 0.24-0.32 ms emulated, under 0.01 ms native.

## 0. Decided (user, 2026-12-07)

- Output through **SDL3 audio**. OpenAL is not used in 0.4; it is reconsidered in 0.5 (likely only as an optional
  headphone mode) or dropped.
- 0.4 also makes **pads and the memory card native**, after the audio batches (pads first, then the card, which must
  keep the `mc0`/`mc1` file format so existing saves load). With sound, pads and card native, the IOP emulator and all
  seven IRX can leave the 0.4 build. Their design: `PADS_CARD_DESIGN.md`.
- The other recommendations in section 5 stand unless the user says otherwise.

## 5. Decisions for the user

1. **Output API.** Recommendation: **SDL3 audio.**
   | | SDL3 audio (output) | OpenAL Soft as output only | OpenAL Soft as the mixer/engine |
   |---|---|---|---|
   | sounds as today | yes (our mixer) | yes (our mixer, OpenAL only plays the stream) | no: its resampler, panning, no PS2 ADSR, EFX reverb differ; cannot be checked sample for sample |
   | latency | 10 ms periods (5 ms asked), pull on the device's clock: about 25-30 ms | buffer queue plus its own period (about 20 ms default, tunable): about 35-50 ms | same as previous, plus per-voice buffer handling |
   | surround | 2/6/8 channels | 5.1/7.1 formats via extension | native 3D, but the game's own pans and Dolby pairs would be redone |
   | headphones | none built in | HRTF over a 5.1 bed (virtual speakers) | HRTF from world positions (needs new hooks) |
   | licence | zlib, already linked | LGPL-2.1+ (ship as a replaceable DLL; fine with the GPL-3 project) | same |
   | work | least | small more (a DLL, its config) | most, and ENDX/NAX/loops must still be emulated beside it |
   OpenAL Soft is worth adding later only as an optional HRTF headphone mode (item 8), fed the 5.1 bed.
2. **Interception point.** Recommendation: **host RPC servers at the SIF layer** (3.1 A) for 0.4; the game-side
   wrappers (B) when the IOP itself goes.
3. **Correction (2026-12-07, PADS_CARD_DESIGN.md section 0):** pads and cards never go through the IOP: config.toml
   replaces all of libpad and libmc with the runtime's host code, and PADMAN/SIO2MAN/MCMAN/MCSERV sit idle after loading.
   The original question below is moot.
   3. **Keep the IOP emulator for pads and cards in 0.4?** Recommendation: **yes.** PADMAN/SIO2MAN and MCMAN/MCSERV run
   on it and are cheap (no per-sample work). Only LIBSD, SDRDRV and MUSICIRX stop being run. Their replacement is
   its own project (End state rows "Memory card, pad").
4. **Reverb.** The game asks for room reverb on some levels; today's emulation drops it, so today is dry.
   Recommendation: **0.4 matches today (no reverb)**; 0.5 adds the SPU2 reverb as a setting ("PS2 reverb"), its
   default chosen by the user after listening. It makes those levels sound like a real PS2, not like 0.3.
5. **Surround in 0.4?** Recommendation: **later (0.5)**, but 0.4's mixer has the per-voice buses so it needs no
   rework.
6. **Default engine in 0.4 and the switch.** Recommendation: native by default once batch 6 passes; `RC_AUDIO=emu`
   (and `audio_engine=emu` in settings.ini) kept at least through 0.5 as the reference; no menu row.
   **Batch 8: done.** Native is the default; only `emu` selects the emulated path.
7. **Mixer origin.** Recommendation: **copy `IopSpu2`'s model** (bit-exact with today) rather than a clean-room
   model like ico-pc's (which would match a real PS2 more closely but not today's sound).
8. **Music.** Recommendation: **keep streaming through SPU2 voices 23** (faithful, comparable) rather than decoding
   XA2 to PCM and resampling (simpler, but a different interpolation).
9. **Periods.** Recommendation: 10 ms by default, 5 ms for the Low latency setting (the existing row and
   `audio_latency=low` keep their meaning), decided by the batch 7 measurements.
   **Batch 7: confirmed, with its meaning made exact.** Normal is a 10 ms device period with a 10 ms lead; Low is the
   same 10 ms period (WASAPI shared mode does not give SDL a shorter one) with a 5 ms lead: 5 ms less delay, no misses
   in 5-minute races, but one missed lock is no longer covered by what is queued. Open for the user: (a) the 10 ms
   start-up state (one or two periods in SDL's WASAPI buffer, the long one in 13 runs of 20) is larger than the
   setting; removing it, or a true 3-5 ms period (`IAudioClient3`; the device's minimum is 3 ms), needs a WASAPI
   output of our own; (b) native plays 3.25 dB louder than the emulated path, whose raylib stream applies a centre pan
   law of 0.6875: match it with a stream gain, or keep the louder level.
   **Batch 8 (user): (b) match today's level.** The native stream has a gain of 0.6875; the same mark now peaks at
   0.03747 in the loopback on both paths (0.000 dB apart). (a) stays open.
10. **Music start timing.** Recommendation: start at once; imitate MUSICIRX's seek delay only if the comparison
   shows an audible difference (for example in the front end's fade-in after 26 frames).

## 6. Batches

Each is one agent session, ends with its check and a NOTES.md entry, and is re-checked independently. Sizes: S about
1-2 hours of agent time, M 2-4, L 4+. "Fable" marks design care the user approves separately.

| # | batch | model | size | check |
|---|---|---|---|---|
| 1 | Reference capture: `RC_AUDIO_TRACE` (sound RPCs with frame, args, reply; SPU2 writes and transfers with time) on the emulated path, `tools/audio_trace.py` summary; the sceSdInit/SetEffectAttr/ClearEffectWorkArea write tables; baseline EE time in IOP/SPU2 per frame | Opus | S | traces of a boot, a front-end walk, races on levels 1, 4, 18; summary matches this study |
| 2 (done, NOTES "Native sound batch 2") | `Spu2Mixer` in `rc_audio`: IopSpu2's model copied, register/transfer queue, block render, idle-voice skip, voice taps; `rc_audio_replay`. First a **Dolby Surround trace** (user, 2026-12-07; batch 1 ran none): Sound Mode set to Dolby, a race and the front end, so the rear voices (SetDolbyVolume's out-of-phase pair, flag 0x40), NAX reads and anything else Dolby mode touches are in the reference before the mixer and the later 5.1/7.1 buses are built | Opus | M | the batch 1 traces and the Dolby trace render bit-identical to IopSpu2; render time per frame |
| 3 (done, NOTES "Native sound batch 3") | `SdrdrvHost` on SID 0x80000701, the shadow mode, ENDX/NAX snapshots | Fable (user) | M | shadow and offline: identical register writes, transfers and replies for every RPC of the batch 1 and 2 scenarios |
| 4 (done, NOTES "Native sound batch 4") | `MusicHost` on SID 0x12345: read MUSICIRX's R3000 code (stabs), the XA2 layout, ring feeding, switch/ratio/channel/pause/loop/volume, the disc reader thread | **Fable** | L | music-only dumps vs emu per scenario: identical after alignment (or 1 LSB); the IRX's own log lines as the second witness |
| 5 (done, NOTES "Native sound batch 5") | Native path live: SDL3 output (pull, lock, lead, bound, device events), `RC_AUDIO` / `audio_engine`, the three IRX not run in native, raylib stream off, dumps and stats on both paths | Opus (Fable for the threading review) | M | boot, intro VAGs, front end, races, pause fade, split screen, speaker hooks fire; 5-minute race with no misses; EE time per frame down |
| 6 (done, NOTES "Native sound batch 6") | Sameness: `tools/audio_compare.py`, the run matrix of 4.1, any fixes | Fable (user) | M | the table in 4.1 passes; the user's A/B. **Batch 6:** 4.1's limits pass where the samples are the same (intro, music alone, countdowns); races, split screen, pause and Dolby are inside the emu-against-emu spread; no extra clicks; one fix (a render between the RPCs of one sound frame). The user's A/B is open |
| 7 (done, NOTES "Native sound batch 7 (latency)") | Latency: `RC_AUDIO_MARK`, `tools/audio_latency.exe` (WASAPI loopback), the measurement table, period choice; the Low latency row mapped to the native period | Fable (user) | S | table emu Normal/Low vs native 10/5 ms in NOTES. **Batch 7:** to the device's mix, medians: emulated Normal 113-121 ms, Low 86; native Normal 35 or 45, Low 30 or 40 (two start-up states of SDL's WASAPI buffer, 10 ms apart); no misses in 5-minute races; decision 9 confirmed (Low is a 5 ms lead on a 10 ms period); found: native is 3.25 dB louder than emu (raylib's pan law) |
| 8 (done, NOTES "Native sound batch 8 (release)") | Release: native default, Europe run, NOTES/README, the 0.3 ring kept for emu only | Fable (user) | S | both versions boot and race on native; emu still works. **Batch 8:** native by default on both versions (boot with the intro, races, front end with music, pause, split screen, Dolby mode); `audio_engine=emu` / `RC_AUDIO=emu` boot and race on both; the output level matched to the emulated path's (gain 0.6875, checked in the loopback); the Dolby Surround screen dropped from the intro; `docs/AUDIO.md` |
| 9 (0.5) | SPU2 reverb in `Spu2Mixer` (psx-spx formula, the room preset from the batch 1 table), a setting | Opus, Fable review | M | impulse test; levels 2/4/5 compared by ear and against ico-pc's reverb tests |
| 10 (0.6, moved from 0.5 on 2026-12-17; built on a branch, unmerged) | Surround: the rear-voice hook, buses, 5.1/7.1 SDL layouts, settings row | **Fable** | M | per-channel dumps; front/rear sounds land in the right channels; stereo unchanged bit for bit |
| 11 (later) | Optional HRTF headphone mode via OpenAL Soft fed the 5.1 bed | Opus | S-M | A/B by the user |

Order: 1, then 2 and 3 (independent), 4, 5, 6, 7, 8. The 0.4 total is about 1 L + 4 M + 3 S.

## 7. Risks and surprises

- **No reverb today.** The emulated SPU2 ignores the game's room reverb. "Same as today" and "same as a PS2" differ
  on those levels; decision 4.
- **MUSICIRX is the unknown.** Its state machine (switch at the same place with a ratio, loops, the front end's 8
  pairs, pause positions) is only known from stabs and printf strings so far. Batch 4 is the largest and gets Fable.
  **Batch 4:** read from the code and matched in every scenario run. Left open:
  - SwitchFront and the boat alternate Switch are never met, so they are unchecked;
  - seek timing (decision 10);
  - a channel switch landing inside the IRX's iteration (3.4).

  The emulated SPU2's split IRQ pairs make the IRX run extra iterations, sometimes with a real read one ring step
  early. Batch 6's comparison against the emulated path will meet these again (NOTES lists them).
  **Batch 6:** met and not measurable as a difference between the paths: where the music plays alone the two dumps
  hold the same samples (waveform correlation 1.000, RMS within 0.1 dB); at a channel switch the old and new channel
  differ for up to 50 ms, and two emulated runs differ from each other by the same amount.
- **NAX misreads (Batch 2).** The game asks for a partner's NAX with the wrong core or an index past 23 about 1 time in
  10 in Dolby mode; the host sdrdrv must answer from the whole register file as libsd + IopSpu2 do, or Dolby pairs
  start elsewhere than today.
- **libsd state shared with the music (Batch 3).** MUSICIRX's transfers go through the same libsd as sdrdrv's; see
  3.2. Batch 4's music host must not lean on `SdrdrvHost`'s transfer state, and batch 5 must give each its own
  transfer path into the mixer.
  **Batch 5:** done; one `MixerPort` and one libsd transfer state per host.
- **Stale replies (Batch 3).** Four sdrdrv commands answer with the last result of another command (3.2). Kept, since
  it is free; if some caller did read them, a zero there would be a silent difference.
- **ENDX/NAX timing.** The game reads voice state every frame. On the host the answers come from a mixer that runs on
  its own clock; a voice may be freed a frame earlier or later. Expected inaudible; batch 6 checks.
  **Batch 6:** measurable and small (within one ENDX read; 3.2), not found in the dumps. A second effect of the
  mixer's own clock was found and fixed there: a render falling between the RPCs of one sound frame put 10 ms
  between their effects (a Dolby pair started 10 ms out of step about once in 100 s); the pull now waits for a burst
  of RPCs to end (NOTES "Native sound batch 6").
- **IOP RAM stays in the data path** (sceSdTransToIOP) in 0.4. Harmless while the IOP still runs (it never ran pads or cards: PADS_CARD_DESIGN.md).
- **ADSR 0 quirk.** Today's envelope model gives a short dip at every key-on with ADSR 0; a clean-room model would
  differ there. Copying the model (decision 7) keeps it.
- **Save states.** If the runtime's state save is used, the host driver, music host and mixer need their own state
  blocks (IopSpu2 has `serialize`); otherwise refuse states in native mode.
- **Device trouble on Windows.** WASAPI opens can be slow or fail (ico-pc issue 203): open off the main thread and
  fall back to the game's clock with silence or a WAV sink, never block the boot.
- **The survey was one 43 s race on level 4** (plus code reading). Batch 1 widened it (boot, front end, levels 1, 4,
  18, pause, split screen, Europe; marked "Batch 1" above): the rates hold; reverb depth is set on more levels than
  thought, split screen uses core 1, the music goes through core 0's port. Batch 2 traced Dolby mode (a race and the
front end with two attract demos); not yet Dolby in split screen.
