# Pads and memory card for 0.4: native, and the IOP out of the build

Status: study and design (2026-12-07, Opus). Nothing here is built yet. Read-only study: code reading and the logs of
earlier runs; the game was not run for it. The user decides the open points in section 6; the batches follow.

Goal (user, 2026-12-07; `AUDIO_DESIGN.md` section 0): after the 8 audio batches, make the pads and the memory card
native, so that with sound, pads and card native the IOP emulator and all seven IRX can leave the 0.4 build. The card
must keep the existing card files, so v0.2/v0.3 saves load unchanged.

References: `RENDERER_PLAN.md` "End state" (rows "SIF RPC, IOP modules", "EE kernel", "Memory card, pad") and "Beyond
graphics" items 1 and 7; `AUDIO_DESIGN.md` sections 1, 3.1, 3.6 and 6; ico-pc's `docs/port/INPUT.md`, `SAVES.md` and
`ARCHITECTURE.md`. The card hardening (atomic writes, computed free space, fault states, the importer) follows ico-pc's
`port/save/mc_host.c` as `SAVES.md` describes it; the credit is theirs.

## 0. The main finding: pads and card are already native

**The game's pads and memory card do not go through the IOP today.** `config.toml` replaces every libpad entry point
(`scePadInit@0x001C64F0` ... `scePadGetModVersion@0x001C7490`, 28 functions) and every libmc entry point
(`sceMcInit@0x001CA980` ... `sceMcGetEntSpace@0x001CB9A8`, 18 functions plus three internal `mce*` helpers) with the runtime's host stubs:

- libpad: `third_party/ps2recomp/ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp`, fed by `ps2_host_input::padState()`
  (through `PSPadBackend::readState`, `ps2_pad.cpp`).
- libmc: `third_party/ps2recomp/ps2xRuntime/src/lib/Kernel/Stubs/MemoryCard.cpp`, files in host folders.

No libpad or libmc call becomes a SIF RPC. PADMAN, SIO2MAN, MCMAN and MCSERV are loaded and started on the IOP
interpreter at boot (`[SIF module] load-emulated id=1..4` in the session log), then sit idle: nobody binds their RPC
servers. The evidence:

- The session log (`%LOCALAPPDATA%\rc-revenge-pro\eu\logs\session.log`) shows the card answered by the stub
  (`[MC] GetInfo port=0 type=2 free=8192 format=1`, `[MC] GetDir port=0 'BESLES-50077*'`), never by the IOP.
- The emulated SIO2 attaches its card images (`Mcd001.ps2`, `Mcd002.ps2`, raw 8 MB with ECC,
  `ps2xIOP/src/emulator/devices/iop_memcard.h`) only on the first card command it receives, and logs `[SIO2] memory
  card slot 1: ...`. That line never appears, and no `Mcd00*.ps2` file exists anywhere. So MCMAN sent no command.
- `IopHost::readPad` (the only way `VirtualDualShock2` gets input) is called only from the emulated SIO2's pad command.
  The pad record (`recordPad`) is written from `padState()`, which the libpad stub calls; it would show doubled reads
  if PADMAN also polled. NOTES ("memory card, 2026-11-18") says the same: "saving and loading work through the
  runtime's sceMc* stubs ... both cards always present and formatted, commands finish at once".
- `RENDERER_PLAN.md`'s End state table already lists "Memory card, pad: runtime HLE stubs".

`AUDIO_DESIGN.md`'s IRX table ("PADMAN: pads (over the emulated SIO2 and `VirtualDualShock2`)") and its decision 3
("PADMAN/SIO2MAN and MCMAN/MCSERV run on it") describe what is loaded, not what serves the game. Worth a one-line fix
there by the agent that owns that file.

Consequences:

- "Native pads and card" is mostly done. What is left: stop loading the four idle IRX, take the libpad/libmc host code
  into the fork's care (trace, tests, the few faults below), and then remove the IOP itself.
- The four idle IRX cost almost nothing per frame: the IOP scheduler skips straight to the next wake when no thread
  is ready (`IopEmulator::runCycles`). The IOP's per-frame cost is the sound path (LIBSD, SDRDRV, MUSICIRX, the SPU2).
  Batch PC1 measures it to be sure.
- No host PADMAN or MCSERV RPC server is needed. There is no RPC to answer.

## 1. How it works today

### 1.1 Pads, end to end

```
devices (SDL3 gamepads, keyboard, mouse)       ps2_host_gamepad.cpp, ps2_host_platform hooks
  -> window loop, once per window frame        runHostPlatformLoop: pumpEvents, then ps2_host_input::sample()
     sample(): mouse, SDL gamepads, PS2X_PAD_LIVE lines, players resolved to devices, bindings captured,
     rumble sent, both ports' PadInputState built (readPort) and published in g_state (mutex)
  -> game thread, once per logic frame         InputSnapshot -> InputHandler (decomp/src/input.cpp, native)
     guest_call(scePadGetState / scePadRead / ...)
  -> libpad host stub (Pad.cpp)                scePadRead -> PSPadBackend::readState -> padState(port):
     g_state plus PS2X_PAD_SCRIPT, PS2X_PAD_REPLAY, PS2X_PAD_LIVE port presses, PS2X_PAD_RECORD written here
  -> 32 bytes into inputVarG.padBuffer1/2      the game turns them into its 32 key bytes, analog bytes, pressure
```

There is no IOP, SIO2 or vblank DMA stage. The analog throttle (Accelerate/Brake (analog), the triggers) does not go
through libpad: `PlayerGetInput` (`decomp/src/ai.cpp`) reads `ps2_input_bindings::throttle()` directly, later in the
same logic frame, from the same `g_state` publication or a newer one.

### 1.2 The libpad calls the game makes

All from `decomp/src/input.cpp` (INPUT.c, native; calls libpad through `guest_call`, so the oracle's scripted pad in
`input_fuzz.cpp` can replace the 13 entry points). Port 0 is player 1 (`eInputPad` 0-4), port 1 player 2 (5-7); slot
0 only. No multitap: the game never asks `scePadGetSlotMax`, and the `INPUT_MULTITAP_*` names only pick the port.

| call | where | arguments | rate | what the stub answers |
|---|---|---|---|---|
| scePadInit | InputInit | 0 | boot | 1, all ports reset |
| scePadPortOpen | InputInit | port 0/1, slot 0, `padDmaBuf1G`/`padDmaBuf2G` | boot | 1; zeroes 32 bytes of the DMA buffer; port digital (0x41) |
| scePadPortClose, scePadEnd | InputTerm | port, 0 | never in play | 1 |
| scePadGetState | InputHandler | port, 0 | 2 per logic frame | 6 STABLE for an open port; 5 EXECCMD once after a mode command; 0 for a closed port. Never "disconnected" for an open port, with or without a device |
| scePadRead | InputHandler | port, 0, `padBuffer1/2` | 2 per logic frame (when state 6 or 2) | 1 and the 32 bytes below |
| scePadInfoMode | InputSetPadMainMode, InputDualShockPresent | port, 0, 2 (CUREXID), 0 | 2 per frame, more in menus | 4 digital or 7 DualShock |
| scePadSetMainMode | InputSetPadMainMode | port, 0, 1 analog / 0 digital, 2 or 3 (lock) | once after boot (mode request 0x16) | 1; switches the id; queues EXECCMD |
| scePadInfoPressMode | InputSetPadMainMode, InputPressureModePadPresent | port, 0 | once; then per race frame in PlayerGetInput | 1 for an open port |
| scePadEnterPressMode, scePadExitPressMode | InputSetPadMainMode, InputPad*PressureMode | port, 0 | once | 1; sets a flag the read ignores (below) |
| scePadSetActAlign | InputSetVibrateMode (step 1) | port, 0, `inputVarG.align` | once per port | 1; the table is not used |
| scePadSetActDirect | InputSetVibrateMode (step 3) | port, 0, `inputVarG.motors[port]` (2 bytes: small, large) | every logic frame per port once set up, zeros when not rumbling | 1; bytes to `ps2_host_input::setPadVibration` |

`main.cpp` asks for mode 0x16 on both ports (analog, locked, pressure). The game's state machine walks each port:
SetMainMode(analog, lock), then Info/EnterPressMode.

### 1.3 The read buffer (what scePadRead writes)

| byte | content |
|---|---|
| 0 | 0 = ok (the stub never reports a failed read for an open port) |
| 1 | id: 0x41 digital, 0x73 DualShock. **Never 0x79**, even after `scePadEnterPressMode` |
| 2, 3 | buttons, active low. Byte 2: Select, L3, R3, Start, Up, Right, Down, Left (bits 0-7). Byte 3: L2, R2, L1, R1, Triangle, Circle, Cross, Square |
| 4-7 | right X, right Y, left X, left Y (the game reads them only for ids 5 and 7) |
| 8-19 | pressure, 0 or 0xFF per button when the pressure flag is set; the game reads them only for id 0x79, so never |
| 20-31 | 0 |

Consequence of "never 0x79": `inputVarG.pressureBuffer` stays 0. `PlayerGetInput` asks `InputPressureModePadPresent`
(1), reads pressure 0, so `PLAYER_INPUT_ACCELERATE_HARD` comes only from the analog throttle past 70% and
`PLAYER_INPUT_HANDBRAKE_HARD` never comes. On a PS2 with a DualShock 2 a full press gives both. This is today's
behaviour; decision 4.

### 1.4 Timing and latency today

| stage | today | on a PS2 |
|---|---|---|
| device to SDL state | SDL3 (HIDAPI/XInput/WGI), updated in `pumpEvents` | - |
| SDL state to `g_state` | `sample()` once per window frame (60 Hz, after present and the 1/60 s wait): 0-16.7 ms, mean about 8 ms | PADMAN polls at vblank, DMA to the EE buffer |
| `g_state` to the game | read at `InputSnapshot`, the start of the next logic frame: 0-1 frame | scePadRead copies the last DMA frame: at least 1 frame old |
| analog throttle | read in `PlayerGetInput`, a few ms after the buttons, possibly from a newer sample | (pressure bytes, same frame as the buttons) |

So today is already a frame ahead of a PS2. Removing the IOP changes nothing here: there is no IOP stage. The only
further gain is sampling the devices on the game thread at `InputSnapshot` (mean about 8 ms; decision 3).

### 1.5 Rumble and the fork's controller features

- The game's rumble: `InputHandler` computes `motors[port]` (small motor from the `vState` table, large fading from
  the user level) every frame; `scePadSetActDirect` hands them to `ps2_host_input::setPadVibration`; `runRumble()` in
  the window loop sends each port's motors to the gamepad that port used last (`ps2_host_gamepad::setRumble`), merged
  with the menu haptics.
- `decomp/rc_padfx.cpp` (light bar, menu haptics, DualSense trigger effects, Xbox impulse triggers) and
  `decomp/rc_speaker.cpp` (Steam Controller speaker) poll the game's state and talk to `ps2_padfx` /
  `ps2_host_gamepad` / HID directly. None of them uses libpad or the IOP. Unaffected by this work.
- Bindings (`runtime/ps2_input_bindings.h`, `rc_settings.cpp`): per-player gamepad and keyboard mappings, the menu
  mapping vs the race mapping (`setDriving` per port), the analog throttle. All host side, before `g_state`.

### 1.6 Test tools (must keep working)

| tool | where it acts | notes |
|---|---|---|
| `PS2X_PAD_SCRIPT` | `padState(0)`: steps by field count (`vsyncTick`) or seconds | the only fully frame-timed input; port 0 |
| `PS2X_PAD_LIVE=<file>` | `runLiveInput()` in `sample()`: port presses, virtual SDL pads (`PS2X_SDL_VIRTUAL_PADS`), keys, `shot`, `quit` | wall-clock holds |
| `PS2X_PAD_RECORD` / `PS2X_PAD_REPLAY` (`.pad`) | `padState(0)` | port 0 only; line "epoch frame buttons lx ly rx ry"; replay applies at most one change per 35 ms of wall time, so it is not frame-exact; the throttle is not recorded and is off during a replay |
| `tools/play.ps1 record/replay`, `decomp/recordings/*.pad` | the above | 16 recordings |

### 1.7 The memory card, end to end

```
LoadSaveProcess, autoload, Track Editor   decomp/src/loadsave*.cpp, tedit_*.cpp (native)
  -> CARD.c                               decomp/src/card.cpp: card::mc() = guest_call(sceMc*), so the oracle's
                                          card_fuzz.cpp can script libmc
  -> libmc host stub                      MemoryCard.cpp: the command runs at the call, result kept for sceMcSync
  -> host folders                         <game folder>\mc0 (port 0), mc1 (port 1)
```

### 1.8 The libmc calls the game makes

| call | where | notes |
|---|---|---|
| sceMcInit | CardInit, FrontEndInit | stub: closes files, both ports formatted, makes `mc0`/`mc1`; returns 0 ("Memory Cards Initialised Ok") |
| sceMcGetInfo | CardGetStatusNow, CardGetStatusASync | type 2, free 8192 (0x2000 1 KB clusters, fixed), formatted 1, result 0. Never -1 (new card), never no card |
| sceMcSync | every command; mode 0 (wait) and mode 1 (poll) | -1 with nothing pending; else 1 with the command number and result. The first poll after a command already finds it done |
| sceMcOpen | CardReadData, CardWriteData, existence tests, CardFileOpen | flags 1 read, 2 write, with 0x200 create; fd from 1 up, at most 32 open |
| sceMcRead, sceMcWrite, sceMcClose | the file steps | plain `fread`/`fwrite` on the host file; written in place (not atomic) |
| sceMcGetDir | CardReadDirectory | pattern (`BESLES-50077*`, `BASLUS-20153*`), up to 99 entries; lists `.` and `..` first, then the folder sorted by lower-case name; sizes and dates from the host file (mtime) |
| sceMcMkdir, sceMcChdir, sceMcDelete, sceMcRename | save, erase, track rename | as on a card; Delete refuses a non-empty folder (-6) |
| sceMcFormat | CardFormat | **deletes the whole card folder** (`remove_all`) and remakes it. Unreachable live (cards are always formatted) |
| sceMcUnformat | CardUnformat | marks the port unformatted until Format or Init |

Not called by the game: sceMcSeek, sceMcFlush, sceMcSetFileInfo, sceMcGetEntSpace (stubbed anyway).

### 1.9 The card on the host

- Folders, not images. Root of port 0 = `PS2Runtime::IoPaths::mcRoot` = `<elf folder>\mc0`; port 1 = the sibling
  `mc1` (`getMcRootPath`). For the release: `%LOCALAPPDATA%\rc-revenge-pro\<usa|eu>\game\mc0` and `mc1` (real folders
  made by the launcher); `tools/play.ps1` links the build's sandbox `mc0`/`mc1` to the same folders (`RC_CARDS`
  overrides; `RC_FRESH_CARD=1`, record and replay use empty cards).
- Inside: one directory per save, named by the game (USA `BASLUS-20153G...` game data and `BASLUS-20153T...` tracks;
  Europe `BESLES-50077G...` and `BESLES-50077T...`, e.g. `BESLES-50077TAAA` holding `BESLES-50077TAAA` (8192 bytes),
  `icon.sys` (964), `slime1.ico` (62,922)). Each file holds exactly the bytes the game wrote. No metadata file, no
  superblock, no ECC. The "formatted" flag is not stored (always formatted after sceMcInit).
- This is the same layout as a PCSX2 folder memory card, without PCSX2's `_pcsx2_superblock` and `_pcsx2_index` files.
- The emulated SIO2 card (raw `Mcd001.ps2` 8 MB + 16-byte spare per 512-byte page) exists in ps2xIOP but has never been
  used by this game.

### 1.10 Card states the game handles

`eCardStatus` (`card.cpp`): OKAY, UNFORMATTED (GetInfo type 2, formatted 0), NOT_PRESENT (any other type or error),
NEW_CARD (result -1 or -2 marks the directory for a refresh), BAD, LIBRARY_BUG (GetInfo refused to start). LOADSAVE
also handles full cards (free space checks), failed opens, short writes and write errors (`CardWaitASyncWriteResult`).
Live, only OKAY is ever reached: both cards present, formatted, 8 MB free, every command succeeds at once. The other
states are covered only by the oracle's scripted libmc (`card_fuzz.cpp`).

## 2. Design: native pads

### 2.1 Interception point

| | A. EE libpad entry points (recommended) | B. host PADMAN at the SIF layer | C. the game's own calls (input.cpp) |
|---|---|---|---|
| what | the 28 stubbed libpad functions, answered on the host (as today) | un-stub libpad, let the recompiled libpad RPC to a host PADMAN, emulate its DMA frames | input.cpp calls host functions without `guest_call` |
| work | small: it exists | large: libpad 2's RPC and DMA protocol | small, but the oracle's pad replacement (13 entry points) stops working |
| latency | as today | worse (a DMA frame behind, as a PS2) | as today |
| for the end state | stays valid until the recompiled output goes | a step backwards | the end state, once the oracle is retired |

Recommendation: **A for 0.4.** Keep the libpad boundary, keep the host stub as the native libpad, and give it a home
and a check: `RC_PAD_TRACE` (below), the dead raylib fallbacks removed (`applyGamepadState`, `applyKeyboardState`:
never reached since `PSPadBackend::readState` always answers), and the answers kept bit for bit. C later, with the
rest of the End state.

### 2.2 What feeds it

Unchanged: SDL3 devices -> bindings -> two `PadInputState` (ports 0 and 1) -> libpad. The order inside `padState()`
stays: host state, rebinding suppression, script (port 0), replay (port 0, replaces the whole state), live port
presses (on top), record (port 0). Virtual SDL pads and `PS2X_PAD_LIVE` act before the bindings, so they keep
exercising the whole path.

Two small improvements (batch P3):

- **One snapshot per logic frame.** `InputSnapshot` takes one copy of both ports and the throttle values together;
  `scePadRead` and `ps2_input_bindings::throttle()` read that copy. Buttons and throttle then come from the same
  sample. Under a script or replay this changes nothing (the throttle is off there).
- **`.pad` version 2**, old files still read: an optional 8th field (port, default 0) so two-player sessions record,
  and optional throttle fields (accelerate, brake as 0-255), so trigger sessions replay. A `PS2X_PAD_REPLAY_EXACT=1`
  mode applies each change at its recorded frame (no 35 ms wall gate) for frame-for-frame checks; the default keeps
  today's behaviour for the existing recordings.

### 2.3 Rumble and padfx

Unchanged path: `scePadSetActDirect` -> `setPadVibration` -> `runRumble` -> SDL. `scePadSetActAlign` stays accepted
and unused (the game's table is the standard one: small on byte 0, large on byte 1). The padfx features and the
speaker do not touch libpad.

### 2.4 Two players

Ports 0 and 1, slot 0. Today port 1 reports STABLE whenever the game has opened it, with or without a second device,
so the two-player menus (`InputPadPresent(5)`) are always open and player 2 can join from the keyboard or any device
the bindings give it. Kept (decision 5).

### 2.5 Hot-plug

Today a pulled pad is never "disconnected" for the game: the binding layer moves the port to another device or
leaves it neutral. Kept. If wanted later, the stub can answer 0 from `scePadGetState` when a port has no device and
no keyboard; the game then re-requests its mode (0x12) when the device returns, as on a PS2.

### 2.6 Latency, today vs native

Native as recommended = today: about 8 ms mean sampling wait + up to one logic frame + render and present. The IOP
removal does not shorten it, because the pads never went through the IOP. Late sampling on the game thread (decision
3) would save the 8 ms mean; it needs SDL gamepad reads off the window thread (`SDL_LockJoysticks`) and is measured with
`audio_latency`'s method first (AUDIO_DESIGN batch 7).

## 3. Design: native card

### 3.1 Interception point

The same choice and the same answer: **the EE libmc entry points** (today's stub), not a host MCSERV at the SIF layer
(there is no RPC: the recompiled libmc is replaced) and not the game's `card::mc()` (keeps the oracle's scripted
libmc working). Like ico-pc's `mc_host.c`, which answers libmc from a folder.

### 3.2 Host storage: bit-compatible by construction

Keep the folders and their contents exactly:

- the same roots (`mcRoot` = `<elf folder>\mc0`, port 1 = sibling `mc1`; `RC_CARDS`, `RC_FRESH_CARD` unchanged);
- one host file per card file, its bytes exactly what the game wrote, its name exactly the game's;
- nothing else in the card folders after a clean exit (no index, no superblock, no metadata).

Then a v0.2/v0.3 card is a 0.4 card and the reverse, with nothing to convert. Hardening that keeps this (batch C2):

- **Atomic writes**: a file opened for writing is written to `.<name>.rctmp` beside it; `sceMcClose` flushes it and
  renames it over the file (`MoveFileExW` with `MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH`, a few retries for
  antivirus or sync-client locks, then an in-place copy as the fallback). A new file is created empty at the open, as
  on a card. A crash mid-save leaves the old file whole. (ico-pc does the same.)
- **Hidden names**: `sceMcGetDir` skips `.*.rctmp` and PCSX2's `_pcsx2_superblock` / `_pcsx2_index`, so a leftover
  temporary file or a save directory copied from a PCSX2 folder card does not show as an entry. A stale `.rctmp` is
  removed at the next `sceMcInit`.
- **Format never wipes**: `sceMcFormat` clears the port's unformatted flag and deletes nothing (ico-pc's rule). The
  folder may hold other files; today's `remove_all` is a data-loss trap if ever reached.
- **Directory entries**: same `.`, `..`, same sort, same size and date fields (`fileTimeToTimeTMc` copied as is).

### 3.3 Async behaviour

The game starts a command, then polls `sceMcSync(1)` once a frame through `CardWaitASync*`; "Now" functions use
`sceMcSync(0)`. Today every command completes inside the call; the first poll returns 1. **Keep this** (decision 6):
the save screens are tested this way, and the PS2's real card times (a save took seconds) add nothing. ico-pc
completes at the next vsync instead; either works with this game's polling.

### 3.4 Error states

Produced only on request, for tests: `RC_CARD_FAULT=<port>:<state>[,...]` (not in settings.ini, not in menus):

| state | how the host answers | the game's page to check |
|---|---|---|
| `none` | GetInfo type 0, result -10; other calls -10 | no card |
| `unformatted` | GetInfo formatted 0, result -2; Open/GetDir -2; Format clears it | unformatted, format offer |
| `new` | the next GetInfo result -1 once | card changed, directory re-read |
| `full` | GetInfo free = 0 (or `full=<kb>`); Mkdir/Open-create -3 | not enough space |
| `writefail` | Write returns -3 after half the bytes; Close -3 | save failed |
| `readfail` | Read returns -5 | load failed |
| `pull@<n>` | the n-th command after arming fails with -10 and the port stays empty until `RC_CARD_FAULT` changes (live file) | card removed mid-save |

`RC_CARD_TRACE=<file>` logs every libmc call (frame, port, arguments, path, result, sceMcSync answers), on any path.

### 3.5 Free space

Today 8192 free 1 KB clusters always. Kept for 0.4 (decision 7). A computed value (8000 less the folder's use, each
file rounded to clusters, each directory one cluster; ico-pc) is the PS2-like choice, harmless with this game's small
saves; it changes the free-space figure the card screens show.

### 3.6 Compatibility statement

- v0.2 and v0.3 saves load in 0.4 unchanged: same stub lineage, same folders, same bytes.
- **0.4 saves load in 0.3: yes**, because 0.4 writes the same files and nothing else. The one exception is a crash in
  the middle of a 0.4 save, which can leave a `.<name>.rctmp` file; 0.3 would list it in a directory read but never
  opens it (the game opens its files by name), and 0.4 removes it at the next start.
- Track Editor tracks (`...T<name>` directories) the same.

### 3.7 PCSX2 import/export (later)

Not for 0.4, except the `_pcsx2_*` filter above (trivial; it makes a PCSX2 folder card's save directory usable by
copying it into `mc0`). For 0.5: `rc_mc_import` (raw `.ps2` image through the card's FAT, `.psu`), ported from ico-pc's
`port/save/mc_import.c` design; export as `.psu`. The card folder itself already is a PCSX2 folder card minus its
index files.

## 4. What keeps the IOP alive, and dropping it

### 4.1 Everything that touches the IOP today

| user | how | after the audio batches | after this plan |
|---|---|---|---|
| boot: `sceSifRebootIop` (IOPRP image), `sceSifSyncIop`, `sceSifInitRpc` | runtime stubs; reset the emulator | same | answered without an emulator |
| `sceSifLoadModule` x 7 | SIO2MAN, PADMAN, MCMAN, MCSERV, LIBSD, SDRDRV, MUSICIRX run on the interpreter | LIBSD, SDRDRV, MUSICIRX answered by host services | all seven answered (HLE ids; `IopModuleManager` already lists sio2man, padman, mcman, mcserv, libsd as built-ins) |
| sound RPCs (SID 0x80000701 sdrdrv) | recompiled libsdr -> `sceSifCallRpc` -> SDRDRV | host `SdrdrvHost` (AUDIO 3.1 A) | same |
| music RPCs (SID 0x12345) | `rcmusic.cpp` -> `sceSifCallRpc` -> MUSICIRX, which reads the disc on the IOP | host `MusicHost`, host disc reads | same |
| IOP RAM as a buffer | `sceSifAllocIopHeap` (runtime allocator in `IopSubsystem`), `sceSdTransToIOP` / `sceSifSetDma` (SIF DMA into IOP RAM), RPC send/receive buffers, `sceCdReadIOPm` | still used (AUDIO risk "IOP RAM stays in the data path") | a plain 2 MB host block with the same allocator, no CPU |
| EE cycles forwarded | `advanceIopEeCycles` -> `runEeCycles` every EE batch | still runs the idle IOP | off |
| pads, card | not at all (section 0) | - | - |
| CD/DVD for the game's files | EE stubs (`sceCd*`, `sceOpen`), host reads | - | - |
| movies | EE MPEG/IPU stubs | - | - |
| save states, debug panel, perf overlay | IOP blocks in the state, the panel's IOP tab | - | a host-mode state block; the tab shows "host" |

Nothing else was found: the game's only SIF RPC clients are libsdr and MUSIC.c (`decomp/src/rcmusic.cpp`); libpad,
libmc and libcdvd are host stubs.

### 4.2 The host IOP mode

- `RC_IOP=host|emu` for a run (settings.ini `iop=`, no menu row). `RC_AUDIO=emu` implies `RC_IOP=emu`: the full
  reference is today's path with all seven IRX on the interpreter.
- host: `IopSubsystem` keeps its memory, allocator, SIF DMA target and service routing; the `IopEmulator` (R3000
  interpreter, SIO2, SPU2, CDVD, module loader) is not reset, booted or run; module loads go to the host services or
  HLE ids; `runEeCycles` does nothing; an RPC to an unknown SID fails loudly with its SID (a hidden user found at once,
  not a hang).
- Build: CMake `RC_IOP_EMULATOR=ON|OFF` (the 0.5 releases: OFF). ON (the default, and the 0.4 releases) links the emulator for `RC_IOP=emu`. OFF builds without
  it and proves no host-mode path depends on it; `RC_IOP=emu` is then refused with a message.
- The pads and the card need no switch of their own: their path is the same in both modes. In host mode only the four
  idle IRX are not loaded.

## 5. Checks

### 5.1 Pads unchanged

- `RC_PAD_TRACE=<file>`: per logic frame, every libpad call with arguments, return value and the 32 bytes read, plus
  `inputVarG`'s 32 key bytes, analog bytes and pad states after `InputSnapshot`, and the throttle values read.
- Same input, both paths: `PS2X_PAD_SCRIPT` with field-timed steps (deterministic) through the front end, a race and
  a two-player race (port 1 through `PS2X_PAD_LIVE` port lines). Traces identical frame for frame between
  `RC_IOP=emu` and `RC_IOP=host`, and between the build before and after each pad batch. `.pad` recordings replayed
  with `PS2X_PAD_REPLAY_EXACT=1` give identical traces on both paths.
- The existing recordings in `decomp/recordings` still load and replay (default mode).
- Rumble: `PS2X_RUMBLE_LOG` lines identical for a scripted race with collisions; padfx's `RC_PADFX_LOG` unchanged.
- Virtual pads (`PS2X_SDL_VIRTUAL_PADS`, xboxone and DualSense types) through `PS2X_PAD_LIVE` `pad<n>` lines: menus,
  analog throttle, triggers, as in the controller batches' checks.

### 5.2 Card unchanged

- `tools/card_tree.py`: lists a card folder as path, size, SHA-256 (mtimes ignored).
- Save matrix on fresh cards, scripted: autoload at boot, save game, overwrite save, load, Track Editor save track,
  rename, load track, erase, both cards, both versions. Byte-identical trees between the 0.3 release build and 0.4
  (both `RC_IOP` modes); identical `RC_CARD_TRACE` results.
- Cross-version: a card written by 0.3 loads in 0.4 and the reverse (progress, options, tracks shown and playable).
- The user's real cards copied (not linked) into a test folder: autoload works in 0.4.
- Each `RC_CARD_FAULT` state reaches the game's own page (screenshots, both versions); `writefail` and `pull` leave
  the old save loadable (atomic write).
- The oracle's CARD/LOADSAVE setups still pass (they script libmc and do not touch the host stub).

### 5.3 IOP gone

- Boot, intro movies, front end, every mode, races on levels 1, 4, 18, split screen, Track Editor, card screens, both
  versions with `RC_IOP=host`; the `RC_IOP_EMULATOR=OFF` build does the same.
- EE time per frame spent in the IOP: today's value (PC1) vs 0 in host mode (perf overlay).
- Save states made and loaded in host mode; an emu-mode state refused cleanly in host mode (or loaded, decision 13).

## 6. Decisions for the user

**Decided (user, 2026-12-10): all thirteen recommendations accepted as written.** Batch I1 runs on Opus, not Fable
(user, 2026-12-10: back to Opus; ask before Fable).

1. **Scope after the finding.** Pads and card are already native (host libpad/libmc). Recommendation: **accept; no host
   PADMAN or MCSERV servers.** The 0.4 work is: stop the four idle IRX, trace and harden the host libpad/libmc, then
   the host IOP mode.
2. **Pad interception point.** Recommendation: **the EE libpad entry points (2.1 A)**, as today; the game-side calls
   (C) with the End state.
3. **When the pads are sampled.** Recommendation: **keep the window loop's 60 Hz sample for 0.4, but one snapshot per
   logic frame** (buttons, sticks and throttle together). Late sampling on the game thread is measured in 0.5.
4. **Pressure mode.** Today the pad never reports 0x79, so hard handbrake never happens and hard accelerate comes only
   from the analog throttle. Recommendation: **keep for 0.4** (identical play and traces); offer PS2-faithful pressure
   (id 0x79; a digital source gives 0xFF, an analog trigger its pull) in 0.5 after a hand test.
5. **Port 2 presence.** Recommendation: **keep "always present"** (two-player menus always open, player 2 on any bound
   device).
6. **Card completion timing.** Recommendation: **immediate, as today.**
7. **Free space.** Recommendation: **fixed 8192 for 0.4**; computed in 0.5 with the importer.
8. **sceMcFormat wiping the folder.** Recommendation: **never wipe** (ico-pc's rule; no effect on files or saves).
9. **Atomic card writes.** Recommendation: **yes** (temporary file and rename; files stay identical).
   *Added in batch C2 (user, 2026-12-10, "Keep a backup"):* atomic writes alone cannot keep the old save when a save
   fails, because the game deletes the save's data file itself before writing it again (as on a PS2). So when the game
   deletes a file the host keeps it as a hidden backup (`.<name>.rcbak`); it is removed once the rewrite closes
   successfully and put back if the rewrite fails, the card is pulled, or the run ends first (the next `sceMcInit`
   restores a backup whose file is missing or empty, else removes it). A failed save keeps the old one.
10. **Second card.** Recommendation: **keep `mc1` always present and formatted**, as today.
11. **The IOP emulator in the 0.4 release.** Recommendation: **linked but dormant** (`RC_IOP=host` default, `RC_IOP=emu`
    the reference, with `RC_AUDIO=emu`); the `RC_IOP_EMULATOR=OFF` build checked in batch I2; the emulator removed
    from the build when `RC_AUDIO=emu` is retired (0.5 or later). *Changed for 0.5 (2026-12-16):* the release builds pass
    `RC_IOP_EMULATOR=OFF`; development builds keep it ON as the reference (NOTES "The IOP emulator out of the releases").
12. **PCSX2 import/export.** Recommendation: **0.5**, except the `_pcsx2_*` filter in 0.4.
13. **Save states across modes.** Recommendation: a new state version for host mode; emu-mode states load only with
    `RC_IOP=emu` (refused with a message otherwise).

## 7. Batches

After the 8 audio batches (AUDIO_DESIGN section 6). PC1 and PC2 do not depend on audio and may run before or between
them if a slot is free. Each is one agent session, ends with its check and a NOTES.md entry, and is re-checked
independently. Sizes: S 1-2 h, M 2-4 h, L 4+ h.

| # | batch | model | size | check |
|---|---|---|---|---|
| PC1 (done, NOTES "Pads and card PC1: evidence and traces") | Evidence and traces: `RC_PAD_TRACE`, `RC_CARD_TRACE`, `tools/pad_trace_diff.py`, `tools/card_tree.py`; SIO2 stats and IOP instructions per frame logged at exit; the four IRX's share of IOP time measured | Opus | S | two runs of one field-timed script give identical pad traces; SIO2 transfers 0; card trees of the save matrix recorded as the baseline |
| PC2 (done, NOTES "Pads and card PC2: host modules") | Host mode for pads and card: SIO2MAN, PADMAN, MCMAN, MCSERV answered as loaded (HLE ids) unless `RC_AUDIO=emu`/`RC_IOP=emu` | Opus | S | pad traces and card trees identical to PC1's baseline, both versions; IOP thread count down |
| P3 (done, NOTES "Pads and card P3: host libpad tidy") | Host libpad tidy: dead raylib fallbacks out, one snapshot per logic frame (with the throttle), `.pad` v2 (port, throttle) and `PS2X_PAD_REPLAY_EXACT`, old files read | Opus | M | traces identical to PC1 for scripted runs; old recordings replay; a two-player and a trigger session recorded and replayed exactly |
| C2 (done, NOTES "Pads and card C2: host libmc hardening") | Host libmc hardening: atomic writes, hidden temp and `_pcsx2_*` names, Format without wipe, `RC_CARD_FAULT` states, stale temp clean-up | Opus | M | save matrix trees byte-identical to 0.3; 0.3 loads 0.4 cards and the reverse; every fault state reaches its page, both versions; old save survives `writefail` and `pull` |
| I1 (done on Opus; NOTES "Pads and card I1: host IOP mode") | Host IOP mode (`RC_IOP=host|emu`): `IopSubsystem` without the emulator (memory, allocator, SIF DMA, routing, boot calls answered), EE cycle forwarding off, unknown-SID failure, save-state block, debug panel. Needs audio batch 5 | **Fable** (the runtime's SIF/IOP boundary, ownership of IOP RAM, save states) | L | 5.3's run matrix, both versions; IOP time 0; `RC_IOP=emu` identical to today |
| I2 (done, NOTES "Pads and card I2: release") | Release: `RC_IOP_EMULATOR=OFF` build, defaults, NOTES/README, AUDIO_DESIGN's IRX table corrected, final A/B (pads, card, sound) | Opus | S | the OFF build boots, races and saves; ON build both modes; Europe |

Order: PC1, PC2, then P3 and C2 (independent), then I1 after audio batch 5 (ideally after 8), then I2. Total about
1 L + 2 M + 3 S.

## 8. Risks

- **The premise was different.** The plan assumed pads and card ran on the IOP; they do not. The cost saving the user
  expects comes from the audio batches; pads and card remove only idle modules. PC1 measures it before anything else.
- **Replays are not frame-exact today** (35 ms wall gate, port 0 only, no throttle). "Identical frame for frame"
  needs field-timed scripts or the new exact replay mode; old recordings can only be checked as today.
- **Hidden IOP users.** Reading found only libsdr, MUSIC.c and the boot. A missed RPC would hang in host mode; the
  unknown-SID failure and the I1 run matrix guard it.
- **IOP RAM stays a data path** for sound banks (`sceSdTransToIOP`, SIF DMA) unless the audio host takes the data
  directly (AUDIO 3.1 B). Host mode keeps a plain memory block; addresses must stay the same (`isIopMemoryRange`
  checks in the CD stub).
- **Windows file locks** (antivirus, OneDrive in `%LOCALAPPDATA%` is rare but possible) can make the rename fail:
  retries, then the in-place fallback, logged.
- **Directory dates** come from host mtimes, so `GetDir` tables differ between runs; traces and oracle comparisons
  must leave the date fields out (as they do today).
- **Format wipe**: today's stub deletes the whole card folder on `sceMcFormat`. Unreachable live now, but a fault test
  could reach it before C2; C2 comes before any fault test that formats.
- **Save states** hold IOP blocks; host mode changes the format (decision 13).
- **Europe** has its own LoadSave code (language saves); every card check runs on both versions.
- **Third-party code**: the host libpad/libmc live in the vendored runtime (`third_party/ps2recomp`); the fork already
  changes them (marked "RC:"). Keep changes marked so a runtime update does not silently undo them.
