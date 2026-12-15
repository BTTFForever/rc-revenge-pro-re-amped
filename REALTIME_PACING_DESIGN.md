# Real-time pacing: design study (TRUE_NATIVE_PLAN.md section 5.1)

Status: study, 2026-12-10. Read-only: no code was changed. Paths are under `decomp/src/` unless written otherwise. Line
numbers are from 2026-12-10's tree.

Terms used here:
- **pass**: one trip of a loop, one picture drawn.
- **tick**: a logic tick (`frametick::logicPass()`, `decomp/rc_frame_tick.h`), one per video period: 16.68 ms in USA
  (60 Hz), 20 ms in Europe (50 Hz). At or below the video rate every pass is a tick.
- **step**: a physics step (`GameTaskProcess`, `gametask.cpp:579`), every `gameTaskTimeStep` = 20 ms of game time.
- **task**: a callback on the game's own timed list (`task.cpp`, `TaskProcess` called each pass at `main.cpp:559`).
  A task reschedules itself at `time + period`, so it is already on game time, not on frames.
- Classes as in 5.1: **S** stays fixed, **P** moves to real time, **M** splits. "—" means nothing to move (stateless or empty).

## 0. Findings in short

1. **Most of the simulation is already on game time.** The original runs it from its timed task list, not from frames:

   | Task | Period | Where |
   |---|---|---|
   | physics | 20 ms | `gametask.cpp:593` |
   | player control | 20 ms | `ai.cpp:1972` |
   | AI driving | 100 ms | `ai.cpp:2104` |
   | weapons | 25 ms | `weapon.cpp:481` |
   | effects | 25 ms | `VfxUpdate`, `visfx12.cpp:996` |
   | scenery effects | 25 ms | `visfx3.cpp:89` |
   | HUD | 40 ms | `hud.cpp:273` |
   | pickups | by respawn time | `pickup.cpp:141` |
   | front-end idle | 30 ms | `front.cpp:684` |

   These run at the same speed in USA and Europe and at any frame rate. What steps per frame is mostly presentation,
   plus a short list of simulation items (section 2.1).

2. **Simulation and presentation are tangled through random numbers.** This is the main design issue. There are three
   generators:
   - **`rand()`** (newlib; `ai.cpp:64`). The AI's route choice uses it (`ai.cpp:769`, `ai.cpp:576`). About 40 effect
     renderers and handlers, the camera shake (`camera.cpp:1570`), the podium, the credits and `MainSetCars` also use it.
   - **`RandomGetND*`**, the "non-deterministic" stream (`math_core.cpp:43`). It is meant to be cosmetic, but the
     simulation reads it:
     - AI choices (`ai.cpp:1668-1672`, `ai.cpp:2044`);
     - pickup start delays (`pickup.cpp:135`);
     - the bouncy bomb's force point (`weapon2.cpp:981-983`);
     - the spin pickup's weapon rounds (`visfx10.cpp:773`).
   - **`RandomGet*`**, the deterministic stream. AI and pickups use it. Its one presentation user,
     `RdrParticleRainPopulate` (`particle.cpp:101`), is dead code: `RdrParticleNewSystem` has no caller.

   Today's guard puts `rand()` back after the drawing on passes between ticks (`main.cpp:565`, `:635`). It does not
   cover:
   - the draws on tick passes (as on the PS2);
   - the `RandomGetND*` stream, which is never saved;
   - `VfxRenderer_CarHeatRayBlast`, which draws `RandomGetNDRange` three times on **every pass** (`visfx11.cpp:168-176`).

   Moving presentation to real time needs its own random source. That changes the sequence the AI sees compared with
   the PS2 (decision D1).

3. **Bugs found on the way.** These are existing bugs, independent of the plan (the first three fixed in B0a, 2026-12-10, section 8):
   - **`AIDoRaceOrder` runs on every pass, not every tick** (`main.cpp:573`, `ai.cpp:2112`). It does one bubble-sort pass
     per call. A car that falls back drops one place per call, and finished cars stop swapping. So the race order's
     catch-up after a crash, `bOvertaking`, the nearest-car pointers the AI aims weapons with, and in a close finish the
     final places can all depend on the frame rate above 60. It is simulation and should go on the tick (batch B0).
   - **`TBoxTintCallback` adds to the target tint on every pass** (`tbox.cpp:254-258`). The reset
     (`ObjectResetAllTint`, `object.cpp:581`) runs only on ticks, and `holdTints` keeps only obj+4, not the target at
     obj+8 (`main.cpp:531-547`). Above the video rate a tint box's tint therefore builds up by up to N times.
   - **The shield shimmer counts drawn frames.** `RendObjRender` uses `gRdr.frameNumber % 13` (`misc.cpp:681`), so it
     runs 2.4 times faster at 144 Hz.
   - **Visibility feeds grip.** This is original behaviour, weakly dependent on frame rate. `ObjectRender` writes each
     car's drawn distance (`object3.cpp:167-169`). `GameTaskGetShadowMaterialInfo` (`gametask.cpp:664-681`) then skips the
     ground-material pass for a car not drawn for 3 steps. Kept as it is; noted for the checks.

4. **Europe: the developers compensated nothing.** No Europe variant changes a per-frame or per-tick constant: the 101
   changed functions are screen layout, store order or the timer's period (NOTES "All changed functions native in
   Europe"). So on Europe every frame-counted presentation item runs at 5/6 of USA's rate, and its durations last 1.2
   times as long. Everything on the clock or on tasks runs the same in both. Section 6.

5. **After the move, these still blend between fixed steps:**
   - cars, as today;
   - wheel spin, which is not blended today;
   - animated scenery from `AnimUpdateAnims`, which has collision and is not blended in a race today;
   - weapon projectiles and effect particles that move in 25 ms tasks, also not blended today, unless their visual
     halves move to real time;
   - the camera, unless it moves to real time.

   Section 7.

## 1. Clocks today

| Clock | Rate | Same in USA and Europe | What runs on it |
|---|---|---|---|
| Game time (`TimerGet`, `SysTimer`; Europe corrects timer 0, NOTES "Europe version") | ms | yes | the task list above; clock-based animations (pickup spin, carousel, TSO vertex/skin animation, HUD countdown, ambient intervals, padfx flashes) |
| Physics step | 20 ms of game time | yes | physics, `AnimUpdateAnims`, `CameraProcess` (`gametask.cpp:579-596`) |
| Logic tick | the video period: 60 Hz USA, 50 Hz Europe | **no** | the race loop's gated calls; every renderer stepped "once per tick"; sounds, music, menus, input |
| Drawn pass | any rate (race_fps, 60 to 240) | — | `TaskProcess`, `TBoxProcess`, `AIDoRaceOrder`, all drawing, Smooth motion's blends |
| Video field (vblank counter `uiVSyncInc`, `misc.cpp:62` through `videoFieldElapsed`) | 59.94 / 50 Hz | **no** | menu border shimmer, credits, splash waits |

The front end ticks the same way. `FrontEndProcess` (`front.cpp:332-605`) runs its logic on ticks. On the passes between
ticks, `renderOnlyPass` (`front.cpp:233`) and `decomp/rc_front_interp.cpp` draw blended cameras, scenery and carousel
cars, and replay the menus' 2D captured on the tick.

## 2. Inventory and classes

Column "Sim?" says whether the result can feed the simulation: AI, weapons, pickups, race rules, laps or results,
physics, or a random generator the simulation draws from.

### 2.1 Race loop body (`main.cpp:548-678`, `MainGameProcess`)

| # | Call | main.cpp | How often | Changes | Sim? | Class | Reason |
|---|---|---|---|---|---|---|---|
| 1 | `Rdr_StartFrame` (`rdr.cpp:411`) | 552 | pass | resets DMA tag, frustum, texture bank | no | — | stateless per picture |
| 2 | `InputSnapshot` (`input.cpp:395`) | 555 | tick | the input latch the player task reads; vibration counters -1 per tick | **yes** (input) | M | snapshot S; motor decay P (2.6) |
| 3 | `VertAnimFrameUpdate` (`skinanim.cpp:78`) | 557 | pass | nothing (empty) | no | — | empty |
| 4 | `TaskProcess` (`task.cpp:94`) | 559 | pass | runs due tasks, by game time | yes | S | already on game time (2.2) |
| 5 | `RcInterpBeginCamera` | 560 | pass | blends the 2 cameras | no | P | Smooth motion |
| 6 | `SetFrameWindow` | 561 | pass | window, scissor | no | — | stateless |
| 7 | `TBoxProcess` (`tbox.cpp:266-296`) | 562 | **pass** | trigger tests; callbacks in 2.3 | yes (doors, animations) | M | collision/animation callbacks S; camera, tunnel, reverb, tint P |
| 8 | `RdrParticleProcess` (`particle.cpp:130`) | 567 | tick | nothing: no particle system is ever created | no | — | dead code |
| 9 | `MeshInitFrame` (`misc.cpp:70`) | 568 | pass | nothing | no | — | empty |
| 10 | `Init3dChangeViewcone` (`display.cpp:362`) | 569 | pass | view cone from the camera's dValue | no | — | function of the camera |
| 11 | `LsFrameInit` (`misc.cpp:374`), `GfxP2_Tex` (`rdr.cpp:511`) | 570-571 | pass | camera set-up, texture state | no | — | stateless |
| 12 | **`AIDoRaceOrder`** (`ai.cpp:2112`) | 573 | **pass (ungated)** | race order (one bubble pass per call), `iRacePos`, nearest cars, `bOvertaking`, lap times, race end (`status`, music chain, `ObjectAllRemoveWeapons`) | **yes** | S | AI line choice (`ai.cpp:410`, `:665`), AI weapons (`ai.cpp:1183`, `:1607-1736`), pickup table (`pickup.cpp:351`), results. **Bug: must go on the tick** |
| 13 | `RcInterpBeginDraw` | 574 | pass | blends the cars | no | P | Smooth motion |
| 14 | draws: `LsRenderWorld`, `VfxRenderShadows`, `ObjectRenderAll`, `VertAnimRender`, `TSORender`, `PickupRenderAll`, `HudPanel`, `WeaponRenderAll`, `RdrAlphaAddToDmaChain`, `VfxRender` | 585-627 | pass (×2 in split screen) | see 2.4 and 2.5 | some | M | renderers step state; some feed the simulation |
| 15 | `ObjectResetAllTint` (`object.cpp:581`) / `releaseTints` | 629-632 | tick / between | target tint := 0 | no | P | tint (2.4) |
| 16 | `RcInterpEndDraw` | 633 | pass | puts the real state back; reruns shadow and wheel placement | no | P | Smooth motion |
| 17 | `randState() = randHeld` | 634-635 | between ticks | `rand()` state put back | — | — | the guard (section 4) |
| 18 | `ObjectSfxDoAll` (`object.cpp:600`) | 639 | tick | engine, skid, scrape, overtaking sounds; **oil expiry** | **yes** (oil) | M | 2.6 |
| 19 | `RevSfxUpdateAmbient`, `RevSfxPauseFade`, `SfxDoSfx`, `RCMusicFadeControl` | 640-643 | tick | sound and music fades | no | P | 2.6 |
| 20 | `padfx::frame` (`decomp/rc_padfx.cpp:814`) | 644 | tick | light bars, haptics, speaker | no (`setDriving` switches the bindings) | M | per-tick thresholds |
| 21 | `CheckPads` + `PauseMenuProcess` (`main2.cpp:713`, `:292`) | 655-656 | tick (2D replayed between, `frontinterp::k1*`) | pause, race-timer pause, quit/restart, results, points | **yes** | S | game flow |
| 22 | `MainDemoEndTask` | 663-664 | tick | ends the demo on a key | yes | S | flow |
| 23 | `countFrames` | 665 | pass | fps printf (`mainVarG+0x35c`) | no | — | no reader |
| 24 | timer resume, `status = 8` check | 667-675 | pass | flow | yes | S | one-shot |
| 25 | `Rdr_EndFrame` (`rdr.cpp:264`) | 676 | pass | `gRdr.frameNumber` +1 (buffer parity); `framecount` -1 between ticks (`rdr.cpp:279`) | no | P | animated textures (2.4) |

### 2.2 Tasks (already on game time)

All of these keep their periods. Only their visual halves are candidates to move.

| Task | file:line | Period | Class | Note |
|---|---|---|---|---|
| `GameTaskProcess` | `gametask.cpp:579` | 20 ms | S | contains `AnimUpdateAnims` (S, has collision) and `CameraProcess` (P, 2.3) |
| `PlayerControl` (task end) | `ai.cpp:1972` | 20 ms | S | sets `lookBackwards` (`ai.cpp:1969`), read by the camera |
| `AIControl` (task end) | `ai.cpp:2104` | 100 ms | S | `RandomGet*` and `RandomGetND*` draws (`ai.cpp:1618-1677`, `:2044`); timed AI states counted in runs (`sAIStateCount`, `ai.cpp:2090`) |
| `ObjectWeaponAffect` | `object.cpp:757` | with the player/AI tasks | S | water-balloon sound chance 1/25 per call (`object.cpp:820`, `RandomGetND`): a P part on the shared ND stream |
| `WeaponProcess` | `weapon.cpp:436` | 25 ms | M | visual parts: fake pickup spin -0x100 per run (`weapon3.cpp:236`); shockwave camera shake ±misc, misc 25 → 0 (`weapon.cpp:141-160`, `weapon2.cpp:681`); invincible sound pitch (`weapon2.cpp:524`); rocket/bounce effect positions (`weapon3.cpp:50`, `:496`). The rest is S |
| `PickupProcess` | `pickup.cpp:141` | at respawn time | S | collision object |
| `HudTask` | `hud.cpp:236` | 40 ms | M | `u8Flash` +1 per run (25 Hz blink); slide `big*7>>3` = ×0.875 per run; press-to-continue 0x78 runs (4.8 s). The ready-steady-go count (`hud.cpp:252-262`, from `TimerGet`) is **S**: `iReadySteadyGo` holds the cars (`gametask.cpp:135`) |
| `VfxUpdate` → `VfxCallHandlers` | `visfx12.cpp:893`, `visfx.cpp:397` | 25 ms | M | per-effect handlers (2.5 A) |
| `Vfx2UpdateTSFX` | `visfx3.cpp:81` | 25 ms | P | scenery effects (2.5 B), none feed the simulation |
| `FrontEndTaskProcess` | `front.cpp:684` | 30 ms | S | attract-demo idle (~30 s) |
| `MainDemoEndTask` | `main.cpp:938` | 30 s | S | demo length |

### 2.3 Physics-step presentation, camera, trigger boxes, scenery animation

| Item | file:line | How often | Per-call constants | Random | Sim? | Class |
|---|---|---|---|---|---|---|
| `CameraProcess` dispatcher, FOV | `camera.cpp:1016`, `:1169` | step (race), tick (front end), pass (Track Editor) | FOV = 65 - dValue × 0.02222, instant | — | no | P |
| Follow mode `followStart` | `camera.cpp:1259-1309` | step | `gotoSpeed` = 10 + `spinCounter`; `spinCounter` = 60 when \|angVel.y\| ≥ 3000, then -1 per step; `backwardsCount` 10, -1 per step | — | no | P |
| `CameraHandleTunnels` | `camera.cpp:295` | step | `inTunnelDelta` +125 per step up to 0x1000, -63 per step down to 0 | — | no | P |
| `wallHit` / `approach` | `camera.cpp:1334`, `:1405` | step | `timeCounter` = 60, -1 per step; `gotoSpeed` += timeCounter/3; x/z: pos += (desired - pos)/gotoSpeed; y: /10 | — | no | P |
| `sideRays` / `pushOff` / `ceilingHit` | `camera.cpp:1479`, `:1455`, `:1228` | step | 5/8 toward the hit, each axis limited to ±(collided/2 + 2) per step; ceiling `inTunnelDelta` +500 per hit (cap 1800); `collided` ±1 per step, 0..16 | — | no | P |
| `aboveGround` | `camera.cpp:1518` | step | y += (ground + 150 - y) × 0.15625 below 150 units; hard floor 80 | — | no | P |
| `lookAtCar` weapon-9 shake | `camera.cpp:1546-1570` | step | per axis + (rand() % 0xff) × strength | **`rand()`** | **yes**: advances the AI's generator | M |
| `lookBehind` | `camera.cpp:1599-1608` | step while `lookBackwards` | instant placement; **clears `lookBackwards`** | — | no | P (needs the flag latched) |
| Start-grid fly-by `CameraStartGrid` + `CameraEndOfStartGridPathCallBack` | `camera.cpp:732`, `:664`, `:1110-1124` | step | path interp += speed per call; at the end `readySteadyGo` = 1 | — | **yes**: starts the countdown (via `HudPanel` `hud.cpp:772`, `HudTask`) | M |
| Modes 3, 4, 7, 8, 10, 16 | `camera.cpp:1049-1104`, `:867` | step | instant, from the car | — | no | P |
| Front-end path camera `CameraFollowPath` | `camera.cpp:833`; callbacks `path.cpp:108`, `:350` | front-end tick | interp += node speed per tick (path speed ×2, `path.cpp:325`) | — | front-end flow (arrival, currentTag; `front.cpp:476`) | M |
| `AnimUpdateAnims` (linear, spin, swing, bezier) | `anim.cpp:362-589` | step (race), tick (front end) | pos += step per call; angle += speed; swing damping; frame counter | — | **yes**: OCol type 4 collision (`anim.cpp:152`) | S (blend the drawn state) |
| `RevSfxAnim` | `anim.cpp:366` etc. | with the above | sound per entry | — | no | P (rides on S) |
| Wheel spin `angPos` | `physics.cpp:881`; drawn at `object3.cpp:189` | step | angle from angVel | — | no (draw only) | P: blend |
| `PlayerPhysicsVibrations` | `ai.cpp:1424` | step | rumble -3 / -1 per step, stops after 150 steps | — | no | P (rides on S) |
| `TBoxColCallback` | `tbox.cpp:237` | pass | `inTrigger` = 1 | — | **yes**: sci-fi doors (`collision.cpp:802-840`) | S |
| `TBoxAnimCallback` | `tbox.cpp:132` | pass | starts and stops scenery animations | — | **yes** | S |
| `TBoxCamCallback`, `TBoxTunnelCallback`, `TBoxReverbCallback`, `TBoxEnvCallback`, `TBoxSfxCallback` | `tbox.cpp:79`, `:189`, `:45`, `:243`; `revsfx.cpp:824` | pass | idempotent sets; sfx re-arms after 1000 ms (clock) | — | no | P (no counting) |
| `TBoxTintCallback` | `tbox.cpp:254` | pass | **adds** to the target tint | — | no | P (bug: counts passes) |
| Skinned / vertex-animated TSOs | `tso.cpp:379-605`, `skinanim.cpp:83-162` | pass | already time-based: frame += (now - last)/period; reset after 100 ms gaps | — | no (not proven for vertex anim; see 9) | P (already real time) |

### 2.4 Draw path: objects, HUD, pickups, weapons, renderer

| Item | file:line | How often | Per-call constants | Random | Sim? | Class |
|---|---|---|---|---|---|---|
| `ObjectRender` distance and shadow | `object3.cpp:105-177` | pass × view | `zShortestDrawnDist`, `GameTaskShadowCalc`, `FPhysLibUpdateCarSpheres(car, 0)` | — | **yes**: grip via `GameTaskGetShadowMaterialInfo` (`gametask.cpp:669`) | M: keep as is (Smooth motion reruns it on the real state) |
| `ObjectRenderAll` | `object.cpp:587` | pass | `lightsOn \|= 2` | — | no | — |
| `ObjectInterpolateTint` | `object.cpp:568` | tick (undone between) | current tint ±4 per tick toward the target | — | no | P |
| `ObjectRenderLights` | `object3.cpp:349-353` | tick-gated | brake/head blips: 0x14 = 20 ticks (`object2.cpp:373`) | — | no | P |
| `ObjectDumptugSled` | `object3.cpp:39` | pass | rebuilt from physics | — | no | — |
| `RendObjRender` shield shimmer | `misc.cpp:681` | pass | `gEnvRamp` = (frameNumber % 13) × k | — | no | P (bug: drawn frames) |
| `RendObjRender` env distances | `misc.cpp:663-686` | pass | × lit4_3279a0 then × 6.25 per car body | — | no | — (float round trip; see 9) |
| `GfxTex_Update` animated textures | `gfxtex.cpp:202`; `rdr.cpp:279` | tick (net) | frame = (framecount / 3) % frames: 20 fps USA, 16.7 fps EU | — | no | P |
| `GfxP2_SwapBuffers` `uiVSyncInc` | `gfx_p2.cpp:55` | tick | +1 | — | no | P (see 9: counted twice) |
| `HudPanel` | `hud.cpp:751-773` | pass × player | `iRSGcommence` = 1 once the camera allows | — | **yes**: the countdown starts from it | M: flag S, drawing — |
| `HudTopRight` | `hud.cpp:465-485` | pass | `iRacePosAverage` := `iRacePos` while (u8Flash & 7) == 0 | — | no (taunt sounds only) | P |
| `HudBottomLeft` map blips | `hud.cpp:592-613` | pass | blink on u8Flash & 8 | — | no | P (follows HudTask) |
| `HudMiddle` weapon icon fade | `hud.cpp:657-710` | tick-gated | `iWeaponSplat` 0xff → 0x7f, -2 per tick (64 ticks); -1 per tick without a weapon | — | no | P |
| `HudMenuBorder` / `AMenuDrawBorder` shimmer | `hud.cpp:423`, `amenu.cpp:601` | per draw | phase = -uiVSyncInc × 2; period 256 fields | — | no | P |
| `PickupRenderAll` | `pickup.cpp:171-224` | pass × view | spin += Δms × 5 (clock, 819 ms per turn); flicker bit ^= 1 per tick for visible pickups (`pickup.cpp:219`) | — | no | P (spin already clock) |
| `WeaponRenderAll` fake-pickup flicker | `weapon.cpp:631-670` | tick-gated | `w.misc` ^= 1 per tick (×2 in split screen) | — | no | P |
| `TSORender` | `tso.cpp:379` | pass × view | see 2.3 | — | no | P (already clock) |
| `Rdr_Water` | `shape.cpp:633` | per water draw | packet ring 0..31 | — | no | — |
| `ObjectUpdateOvertaking` | `object2.cpp:486` | tick | taunt timers in ms; equality test `overtakingTimer == time` | — | no | P (keep the tick's time) |

### 2.5 Visual effects (`visfx*.cpp`)

**A. Effect handlers, every 25 ms in `VfxUpdate`.** Lifetimes count handler runs. The ones that feed the simulation:

| Handler | file:line | Simulation part | Class |
|---|---|---|---|
| `VfxAddNew` / `addNew` | `visfx12.cpp:883`, `:133` | type 3 drops the weapon (car+0x194 = 0); 0x1b starts metamorphosis; 0x24 starts a respawn (obj+0x6c = 0); `random15` for 4 types | M |
| `VfxHandler_HeatRayDamage` | `visfx4.cpp:819` | at the end `ObjectWeaponAffectRemove`, car+0x19a/+0x18c = 0 | M |
| `VfxHandler_CarChangeOver` | `visfx8.cpp:492` | at life 0x41 `ObjectCarChangeOver`; at 0 clears metamorphosis | M |
| `VfxHandler_ReadySteadyGo` | `visfx8.cpp:660` | on "go" `startBoostOn` = 1 (read by `PlayerControl`); sounds at life 0x16; `RevSfxReadyGoFade` | M |
| `VfxHandler_SpinPickup` | `visfx10.cpp:789` | last run grants the weapon (`RandomGetNDRange` for rounds, `visfx10.cpp:773`), weapon queue, +0x198 = 0x1388 | M |
| `VfxHandler_CarRespawn` | `visfx10.cpp:903` | physics flag, zeroed velocities, respawn states 2 and 0 | M |
| `VfxHandler_GiveTerror` | `visfx10.cpp:1048` | weaponAffect = 9, physics vel.y += 2000, TakeTerror on other cars | M |
| `VfxHandler_Quake`, `VfxHandler_OilDump` | `visfx10.cpp:162`, `:272` | write obj+0x1dc..0x1e4 / +0x1d0..0x1d4: readers not proven (9) | P (unsure) |

Every other handler is presentation only (P). Each runs per 25 ms, with lifetimes in runs, and most draw from `rand()`.
The list: `CarHeatRayBlast`, `BlastLightning`, `SargeLights`, `Milk`, `AerialLightning`, `DamageLightning`,
`BlastMoonrover`, `Sparks`, `RocketSmoke`, `Explosion`, `CarSmoke`, `TakeTerror`, `BargeOil`, `OilCovered`,
`CarHeatRayAerial`, `Kaboom`, `Firework`, `Invincible`, `ArmCannon`, `CarFire`, `SpeedUp`/`BoostSpeedUp`, `Bomb`,
`WheelDust`, `CarAerialRibbon`, `WaterBallFlying`, `CarRocket`, `OilSlick`, `CarWaterBall`, `CarWaterCovered`,
`Vfx3Handler_RocketCar`, `Quake2`, `CarSkidMark`, `WaterSploosh`, `CarSplash`, `BoatWake`, `Aerial` (spring), `Spray`.
That is 37 handlers. Their constants:
- lifetimes 7 to 200 runs;
- particle movers: pos += vel per run, `visfx.cpp:626`, `:667`;
- decays: v -= v>>5, v -= v>>3;
- gravities: -2 to -0x5a per run;
- spins: +0x37 or +0x10 per run;
- the Aerial spring (`visfx10.cpp:667`, `lit4_3277f0..fc`).

**B. Scenery-effect handlers**, every 25 ms in `Vfx2UpdateTSFX`. All 38 are P; none feeds the simulation:
- visfx2: RouteFinder, Lights, UFOBurner, TumbleWeed, Gargoyle, Fountain, MobyDick, SciFiSteam;
- visfx3: Steaming, PipeSteam, MonkeySmoke, BigVolcano, JungleFire, ScifiRocket, Smoking, SkullFart, CarRight;
- visfx5: CartoonTrainSmoke, FinishPosition, Feathers, TTclock, Bees, Flies;
- visfx7: Bats, SciFiBubbles, Cannon;
- visfx8: PirateLava, LavaSpit, Gulls, Butterflies.

Most draw from `rand()`. `Vfx2PodiumInitialise` (`visfx5.cpp:892`) is a one-off set-up (S).

**C. Renderers, every pass** (`VfxRender`, `visfx.cpp:998`; `VfxRenderShadows`, `visfx9.cpp:604`; twice in split
screen).
- **26 read-only renderers:** nothing to move.
- **Ungated `rand()` per draw:** about 30 renderers. All are P, but they perturb the AI's generator on tick passes:
  - `BlastMoonrover` (`visfx.cpp:1274`)
  - `BlastLightning`/`VfxDrawLightningBetween` (`visfx.cpp:1318`, `visfx4.cpp:1285`)
  - `Vfx2Renderer_Bees`/`Flies`: 5 per particle (`visfx3.cpp:644`, `:668`)
  - `CarFire`, `Kaboom`, `Firework`, `CarRocket`, `CarRespawn`, `CarChangeOver` (`visfx4.cpp:274-1011`)
  - `WheelDust`, `OilDump`, `SpeedUp` (`visfx4.cpp:447`, `:852`, `:899`)
  - `SciFiBubbles`, `CarRight`, `UFOBurner`, `LavaSpit`, `TTclock` (visfx5)
  - `RouteFinder` (`visfx5.cpp:726`)
  - `Vfx3Renderer_RocketCar` angle (`visfx5.cpp:1103`)
  - `CarHeatRayAerial`, `SpinPickup`, `ReadySteadyGo` (visfx6)
  - `WaterSploosh`, `OilSlick` (visfx6)
  - `LightCandle`, `PirateLava`, `CarSplash` (visfx7)
  - `LightFlicker` (visfx8)
  - `TakeTerror`, `Bomb`, `AerialLightning`, `DamageLightning` (visfx9)
  - `GiveTerror`, `FinishPosition` (visfx11)
- **`VfxRenderer_CarHeatRayBlast`** (`visfx11.cpp:147-176`): 3 × `RandomGetNDRange` per draw, never restored. This
  stream feeds the AI and weapons. P, but it is a simulation leak today.
- **Gated to the tick today** (2026-12-08 audit). All are P and need a rate:
  - `VfxRenderer_HeatRayDamage` flash -1 per tick (`visfx4.cpp:509`)
  - `Vfx2Renderer_LightGlow` phase +1 per tick (`visfx8.cpp:373`)
  - `VfxRenderer_RocketSmoke` spin +0x20 per tick (`visfx6.cpp:868-872`)
  - `VfxRenderer_Bomb` angle += speed per tick (`visfx9.cpp:266-281`)
  - `Vfx2Renderer_RouteFinder` counter (+1) & 0x3f per tick (`visfx5.cpp:736`)
  - `Vfx3Renderer_RocketCar` one puff per tick (`visfx5.cpp:1115`)
  - `Vfx3Glint`: 128 slots, spawn, age and die per tick (`visfx7.cpp:477-506`)
  - `Vfx3Rain`: drops stepped per tick, `rand()` on ticks, a local jitter generator between (`visfx12.cpp:1311-1476`)
  - `holdPodiumCar` hop roll per tick (`visfx12.cpp:855-860`)
- **`Vfx2PodiumPlay`** (`visfx12.cpp:1065`): front end, tick.
  - `iResultTrigger` = 0x1000, -1 per tick.
  - Options menu at 0xdab, i.e. after 597 ticks (9.95 s USA, 11.9 s EU).
  - Hand-over to the front end at 0x100, i.e. after 3840 ticks (64 s USA, 77 s EU).
  - Fireworks: about 10 `rand()` per tick.

  Class M: the timeline is flow (S or converted to seconds); the fireworks are P.
- **Other per-draw writes:** `VfxSetupCameraMatrix` (camera copy), `VfxSkyChangeStuff` (`kCueForward`),
  `VfxSkyBackdropMerge` (scrolls with `mainVarG.time`, already clock). These are stateless or clock (—).

### 2.6 Sound, music, input, controller effects (race loop ticks unless noted)

| Item | file:line | Per-call constants | Random | Sim? | Class |
|---|---|---|---|---|---|
| `SfxDoSfx` | `sfx.cpp:275` (stop fade `:353-367`) | key-on delay 1 tick (2 for the Dolby second voice); no-click stop fade over 5 ticks, vol -= vol/n | — | no | P (audio service) |
| `RevSfxUpdateAmbient` | `revsfx.cpp:297-318` | start fade ±1 per tick with misc ± rate; intervals in ms (clock); type 5 pitch +0x20 per play | `RandomGetND` (`:347`, `:369`, `:378`, `:490`) | no (but shared ND stream) | P |
| `RevSfxReadyGoFade` | `revsfx.cpp:1067`, called at `hud.cpp:255` and `visfx8.cpp:716` | 100% → 30% over 10 ticks; 30% → 100% over 10 ticks | — | no | P |
| `RevSfxPauseFade` | `revsfx.cpp:568` | fadeCt 10 → 0: vol -= vol/fadeCt (≈11 ticks); fade in vol = saved × fadeCt/10 | — | no | P |
| `RCMusicFadeControl` | `rcmusic.cpp:244-282` | vol ± volstore per tick (volstore = userVol / fade); front-end tune waits 26 ticks before fading in | — | no (exit loops wait for fade == 0, `main.cpp:161`, `front.cpp:639`) | P |
| Music fade lengths at the call sites | `main2.cpp:343`, `:356`, `:409`, `:680`; `front_menu.cpp:46`; `front.cpp:936` | pause 15, resume 15, Continue 25, race over 10, start race 15, podium exit 10 + 26 + 10 ticks | — | no | P |
| `ObjectEngineSFXParms` | `object2.cpp:36-90` | in the air: pitch +0xc per tick rising (+1 every 3rd tick near max), -5 per tick off throttle | — | no | P |
| `ObjectUpdateSkid` | `object2.cpp:247-333` | skid sounds; **ends oil**: `skidOil` = 0, wheels' `oilyCounter` = 0 when `skidOil` < time or all wheels are up | — | **yes**: `physics.cpp:1120-1133`, `ai.cpp:2048`, `weapon2.cpp:1038` | M |
| `ObjectUpdateScrape` | `object2.cpp:342-373` | sparks; rear blip 0x14 for AI cars | `RandomGetNDRange` (`:371`) | no (shared ND stream) | P |
| `ObjectSfxFrontEnd` | `object2.cpp:427` | carousel engine; selected car +100 volume | — | no | P |
| `InputHandler` vibration | `input.cpp:156`, `ai.cpp:1413` | large motor count ≤ 0x20 = 32 ticks, -1 per tick; small motor through the vState table (≤ 0xe) | — | no | P (part of row 2.1 #2) |
| `padfx::frame` | `decomp/rc_padfx.cpp:676-680`, `:754`, `:814` | surface debounce 3 ticks; crash = speed drop per tick > 1800; survey every 600 ticks; flashes and haptics in ms (clock) | — | `setDriving` changes the input mapping | M |
| `speaker::frame` | `decomp/rc_speaker.cpp:318` | follows looping clips' pitch and volume | — | no | P |

### 2.7 Pause, results, menus

| Item | file:line | Per-call constants | Random | Sim? | Class |
|---|---|---|---|---|---|
| `PauseMenuProcess` / `pauseMenuStep` | `main2.cpp:292-441` | re-pause lockout `rePauseCountG` 10 ticks; results steps advance on key hits only; step 3 writes the finish field per tick | — | **yes** | S |
| `CheckPads` | `main2.cpp:713-728` | missing pad: pause flag, TimerPause, `RevSfxPauseFade(1)` per tick | — | **yes** | S |
| `MainSetCars` | `main2.cpp:539-582` | which AI cars race | **`rand()`** (`:553`, `:582`) | **yes**; its state carries from the front end's draws | S |
| `AMenuProcess` input | `amenu_process.cpp:56-156` | hits only, no auto-repeat | — | yes (selections) | S |
| Slider hold `AMenuChangeMVAR` | `amenu_process.cpp:231-238`, `amenu.cpp:433` | held = ±4 units per tick | — | yes (settings values) | M (value S; repeat rate in time) |
| `smoothScroll` | `amenu_process.cpp:184-195` | ±changeY → 0 at 2 px per tick; input ignored while ≠ 0 | — | input lock | M |
| `specialStatsHoldoff` | `amenu_process.cpp:180`, `front_menu.cpp:631` | 20 ticks | — | no | P |
| `AMenuProcessNewScroll` | `amenu_process.cpp:582` | ±1 px per tick | — | no | P |
| `AMenuProcessAreaMenu` repeat | `amenu_process.cpp:753` | `areaMenuPauseG` 10 ticks | — | name entry | M |
| `PS2ScrollMenu` | `amenu_prog.cpp:784` | held: +1 px/tick per tick up to 25 (or 9) px per tick; released: decays by the speed per tick | — | no | P |

### 2.8 Front-end loop (`FrontEndProcess`, `front.cpp:332-605`)

| Item | file:line | Per-call constants | Random | Sim? | Class |
|---|---|---|---|---|---|
| Tick body (snapshot, camera, `AnimUpdateAnims`, tasks, menus, sounds) | `front.cpp:332-605` | per tick | — | yes (menus) | S shell |
| `renderOnlyPass` + `rc_front_interp.cpp` | `front.cpp:233`, `decomp/rc_front_interp.cpp:200-500` | blends camera, scenery, carousel cars between ticks; menus' 2D replayed (k1) | — | no | P (already) |
| Demo choice | `front.cpp:589-613` | level rand() % 24 + 1 and the variants | **`rand()`** | yes (which demo) | S |
| `DisplayRCRevengeBanner` | `front_menu.cpp:907-914` | logo y ±3 px per tick between -70 and 30 (EU 36); x ±5 | — | no | P |
| `ProcessRewardMessage` | `front_menu.cpp:814` | waits for a key | — | yes | S |
| `CheckCheatKeys` | `front_rewards.cpp:26` | 2000 ms timeout (clock) | — | yes (unlocks) | S |
| `LoadingPlayFlyingLogo` | `loading.cpp:105` | `frontEnd+0x2a4` +1 per tick; no reader | — | no | — |
| `CarouselRender` hop | `carousel.cpp:229-231` | turn and spin already dt-based; hop: 1/11 chance per tick → +800 velY | `RandomGetRange` (deterministic; reseeded at every race load, `main.cpp:471`) | no | P |
| `CarouselDraw` bob | `carousel.cpp:272` | clock | — | no | — |
| `CreditsDisplay` | `credits.cpp:57-127` | a line every 32 fields; a firework every 16; ends 352 fields after the list | **`rand()`** ×3 per firework | carries into the demo choice and `MainSetCars` | P |
| `BackdropDoInitialScreens` | `backdrop.cpp:211` | splash 300 vblanks | — | no | — (boot; keep) |

The Track Editor loop (`main.cpp:339-372`) runs every pass with no tick gating and never goes fast. Its pulse and blink
are clock-based (`tedit_draw.cpp:276`, `tedit_frame.cpp:118`). Its camera is mode 12 (`camera.cpp:1129`), damped per
pass: ∓0x400 then ×7/8. It is at 60/50 Hz only, so it is out of scope unless the editor gets a frame-rate setting
(decision D9).

### 2.9 Frame counters and their readers

| Counter | Written | Read by |
|---|---|---|
| `mainVarG.frameCount` +0x354 | `main.cpp:677` | `countFrames` only (fps printf, `+0x35c`); the Track Editor's copy goes to `LoadSaveProcess` (`tedit_mainmenu.cpp:362`) |
| `gRdr.frameNumber` | `rdr.cpp:284` | buffer parity; the shield shimmer (bug) |
| `framecount` | `gfxtex.cpp:202`, `rdr.cpp:279` | animated textures |
| `uiVSyncInc` (displayVarG+0x64) | `misc.cpp:62` per field; `gfx_p2.cpp:55` per tick | menu border shimmer, credits |
| `init3dVarG.frameCount` | `display.cpp:419` | no reader found |

## 3. Counts

Counted by rows and named items above. Handler families are counted per handler, and repeated renderer lists as one
item per renderer.

| Class | Count | Where |
|---|---|---|
| **S** | 24 | `TaskProcess`; `AIDoRaceOrder`; `PauseMenuProcess`, `CheckPads`; demo end; flow checks; the S tasks (physics, player, AI, `ObjectWeaponAffect`, pickups, front-end idle, demo end); `AnimUpdateAnims`; `TBoxColCallback`, `TBoxAnimCallback`; `MainSetCars`; menu input; demo choice; reward messages; cheat keys; front-end tick shell; `Vfx2PodiumInitialise` |
| **M** | 25 | input snapshot (latch S, rumble P); `TBoxProcess`; the draw block; `ObjectSfxDoAll` / `ObjectUpdateSkid` (oil); padfx; `WeaponProcess`; `HudTask`; `VfxUpdate`; camera rand shake; start-grid path; front-end path camera; `ObjectRender` (grip); `HudPanel` (`iRSGcommence`); 7 effect handlers (2.5 A); slider hold; smooth scroll; name-grid repeat; `Vfx2PodiumPlay` |
| **P** | about 150 | the camera filters (12); wheel spin; trigger-box presentation callbacks; tint, lights, shimmers, animated textures, flickers, HUD fades; 37 effect handlers; 38 scenery handlers; about 30 rand-drawing renderers plus 9 tick-gated ones; sound and music (12); menus and front end (10) |
| — | about 35 | stateless, empty or dead: `Rdr_StartFrame`, `VertAnim*`, `MeshInitFrame`, `LsFrameInit`, `RdrParticleProcess`, 26 read-only renderers, `countFrames`, the flying logo |

Of the P items, about 80 are already on game time, so they do not depend on the frame rate today: the 25 ms handlers,
the 20 ms camera, the clock animations. They only need smoothing, either by blending or by moving to real time. The
items that run at the frame rate, and so differ between USA and Europe, are the tick-stepped ones: about 45.

## 4. Random numbers: the presentation source

| Generator | Simulation users | Presentation users | Saved today? |
|---|---|---|---|
| `rand()` (`ai.cpp:64`) | AI route choice (`ai.cpp:769`), node dirs at load (`ai.cpp:576`), `MainSetCars`, the demo choice | camera shake, about 60 effect handlers, about 30 renderers, podium, credits | between ticks only (`main.cpp:565`, `:635`) |
| `RandomGetND*` | AI (`ai.cpp:1668-1672`, `:2044`), pickup delays, bomb force point (`weapon2.cpp:981`), pickup rounds (`visfx10.cpp:773`) | `CarHeatRayBlast` renderer (every pass), scrape sparks, ambient sound, water-balloon sound | no |
| `RandomGet*` | AI, pickups | none live (`particle.cpp` is dead) | no |

**Design.** Add `rc::prand`, a presentation-only generator with the same interface as `rand()` (31-bit LCG) and as
`RandomGetNDRange`. Seed it from the host clock, or from a fixed seed in test runs. Every P call site listed in 2.5 C,
2.5 A/B (handler P halves), 2.6 and 2.8 calls it instead. Because `rand()` keeps its exact semantics, `random15()`
(`visfx.h:92`) and the rest can switch with one wrapper per file (`visfx.h` already funnels most of them).

After the switch, `rand()` and the ND stream advance only from simulation code. The `randHeld` guard becomes
unnecessary, but it is kept while `RC_REALTIME=0` exists. **Consequence:** at 60 Hz, a race no longer makes the same
AI random choices as the PS2 or today's build, because the effects no longer take numbers out of the AI's sequence.
The race becomes independent of what is on screen, the frame rate and split screen. Recordings made before the switch
will drift: compare by behaviour, or re-record the corpus after B0. This is decision **D1 (major)**.

A narrower option keeps the PS2 sequence at 60 Hz. The presentation code would keep calling `rand()` once per tick in
the same order (a "tick-shadow" of the draws), and real-time extras would use `rc::prand`. That is complex, fragile and
contrary to the thesis; not recommended.

## 5. Conversion rules and constants per P item

General rules, with `dt` the clamped elapsed real time of the drawn frame (0 while paused):

| Kind | Original | Real time |
|---|---|---|
| per-tick step | x += s per tick (60 Hz) | x += s × 60 × dt |
| per-step or per-run step | x += s per 20 / 25 / 40 ms | x += s × dt / period |
| multiplier | x *= k per period | x *= pow(k, dt / period) |
| approach | x += (t - x) × f per period | x += (t - x) × (1 - pow(1 - f, dt / period)) |
| counter of N periods | n -= 1, act at 0 | timer of N × period; act when it expires |
| flicker or cycle | bit ^= 1 per tick; (counter / 3) % frames | phase = floor(t × rate) |
| spawn per tick | one puff per tick | accumulator: spawn floor(acc / interval), keep the remainder |
| random per draw | `rand()` | `rc::prand` |

**60 Hz as the reference.** Per-tick constants are converted at 60 Hz (USA timing) unless decision D2 says otherwise.

| Item | Original constant | Real-time form |
|---|---|---|
| Camera follow, x/z | /gotoSpeed per 20 ms (base 10: f = 0.1) | 1 - (1 - 1/g)^(dt/0.02) |
| Camera y, ground lift | /10; × 0.15625 per 20 ms | 1 - 0.9^(dt/0.02); 1 - 0.84375^(dt/0.02) |
| Camera tunnel blend | +125 / -63 per 20 ms, cap 0x1000; ceiling +500 per hit | +6250/s, -3150/s; +25000/s while hitting, cap 1800 |
| Camera side push | 5/8 per 20 ms, limit (collided/2 + 2) per step | 1 - 0.375^(dt/0.02); limit × 50/s |
| Camera counters | spinCounter 60, timeCounter 60, backwardsCount 10 steps | 1.2 s, 1.2 s, 0.2 s timers; gotoSpeed += remaining/3 |
| Camera shake (weapon 9) | rand() % 0xff per axis per step | `rc::prand`, per 20 ms of real time (or per frame scaled) |
| Tint | ±4 per tick | ±240/s |
| Brake/head blips | 20 ticks | 333 ms |
| Weapon icon fade | -2 per tick (0xff → 0x7f); -1 without a weapon | -120/s; -60/s |
| Pickup and fake-pickup flicker | toggle per tick (30 Hz) | floor(t × 60) & 1 |
| Animated textures | frame = (ticks / 3) % n (20 fps) | floor(t × 20) % n |
| Shield shimmer | frameNumber % 13 | floor(t × 60) % 13 |
| Menu border shimmer | -uiVSyncInc × 2, 256 fields | phase from t × 60 fields |
| Rocket smoke spin | +0x20 per tick | +1920/s |
| Bomb spin | += speed per tick | speed × 60/s |
| Light glow, route-finder lights | +1 per tick; (+1) & 0x3f | floor(t × 60) (64 ticks = 1.07 s cycle) |
| Heat-ray damage flash | -1 per tick | timer at 60/s |
| Rocket-car exhaust | 1 puff per tick | 1 per 16.7 ms (accumulator) |
| Rain, glint | step per tick; drops age per tick | per-second velocities, life timers (`visfx12.cpp:1311`, `visfx7.cpp:477`) |
| Effect handler movers (25 ms) | pos += vel; v -= v>>5; gravity g per run; life L runs | vel × 40/s; × (31/32)^(dt/0.025); g × 40/s; L × 25 ms |
| Scenery handler spins | +0x37, +0x10, +8 per run | × 40/s |
| HUD slide (40 ms task) | × 0.875 per run | × 0.875^(dt/0.04) |
| HUD blink `u8Flash` | +1 per 40 ms | floor(t × 25) |
| Shockwave shake (25 ms) | ±misc alternating, misc 25 → 0 | amplitude 25 → 0 over 625 ms, sign alternating at 40 Hz |
| Fake pickup spin (25 ms) | -0x100 per run | -10240/s |
| Sound stop fade | 5 ticks | 83 ms |
| Ambient start fade, ready/go fade | 10 ticks | 167 ms |
| Pause fade | fadeCt 10 (≈11 ticks) | 183 ms |
| Music fades | volstore per tick over 15 / 25 / 10 ticks; front-end wait 26 ticks | 250 / 417 / 167 ms; 433 ms |
| Engine pitch in the air | +0xc / -5 per tick | +720/s / -300/s |
| Rumble | ≤ 32 ticks; -1 per tick | ≤ 533 ms |
| padfx crash | speed drop > 1800 per tick | drop rate > 108000/s (over a 16.7 ms window) |
| padfx surface debounce | 3 ticks | 50 ms |
| Banner | ±3 px per tick | ±180 px/s |
| Smooth scroll, list scroll | 2 px, 1 px per tick | 120, 60 px/s |
| Page scroll | +1 px/tick per tick up to 25 px/tick | 3600 px/s², up to 1500 px/s |
| Slider hold | 4 units per tick | 240 units/s (the value stays S: apply in whole units) |
| Name-grid repeat, re-pause lockout, stats holdoff | 10, 10, 20 ticks | 167, 167, 333 ms |
| Podium timeline | 597 ticks to the menu; 3840 to the hand-over | 9.95 s; 64 s |
| Credits | a line per 32 fields; a firework per 16 | 533 ms; 267 ms |
| Carousel hop | 1/11 chance per tick | a Poisson rate of 5.45/s, or a tick sub-clock |
| Wheel spin | per step | blend between steps (wrap-aware, 16-bit) |

Items that keep a tick even after the move (S, or equality tests on the tick's time):
- `InputSnapshot`;
- `AIDoRaceOrder`;
- `ObjectUpdateSkid`'s oil expiry;
- `ObjectUpdateOvertaking` (`overtakingTimer == time`);
- `PauseMenuProcess`, `CheckPads`;
- menu input and its locks;
- the front-end path callbacks;
- padfx `setDriving`.

These need a fixed logic tick in both regions (decision D3).

## 6. Europe (50 Hz) against USA (60 Hz)

The Europe variants were checked file by file (`RC_VERSION_EU`, `RC_VERSION_VARIANT`, NOTES "All changed functions
native in Europe"). **No per-frame or per-tick rate or count was changed for 50 Hz anywhere.** The only Europe change
to a frame-stepped item is the banner's end y (0x24 against 0x1e, `front_menu.cpp:909-914`), which is layout.

On Europe today, everything that steps per tick or per video field runs at 5/6 of the USA rate:
- **Race:** tint fades, light blips, the weapon icon fade, pickup flicker (25 Hz against 30 Hz), animated textures
  (16.7 against 20 fps), rocket smoke and bomb spin, light glow, route-finder lights, heat-ray flash, rocket-car puffs,
  rain and glint motion, engine pitch slides in the air, the ready/go and pause sound fades, the sound stop fade,
  music fades (pause 300 against 250 ms), rumble length, padfx thresholds (tuned per tick: a 50 Hz tick sees 1.2 times
  the drop).
- **Front end:** banner, scrolls, slider hold speed, repeat lockouts, front-end music's wait and fade, podium timeline
  (menu at 11.9 against 9.95 s, hand-over at 77 against 64 s), **the front-end path camera's fly-throughs and the
  scenery animations** (`AnimUpdateAnims` per front-end tick: 5/6 speed in Europe unless the PAL level data differs,
  not checked), the carousel hop rate, and on video fields the credits, border shimmer and splash waits.
- **Input cadence:** the race samples input every 20 ms in Europe against 16.7 ms. The player task reads it every
  20 ms in both regions.

**The same in both regions:** physics, AI, weapons, pickups, the race camera, effect handlers (25 ms), the HUD task,
the countdown, pickup spin, carousel turn, TSO vertex and skin animation, ambient intervals, taunts, cheat timeouts,
the demo idle, padfx flashes.

Real time makes both regions identical. **Flag for the user (D2):** adopt USA's 60 Hz timings for both versions
(recommended: the game was tuned on NTSC; PAL's slowness is a side effect of the conversion, not a choice), or keep
Europe's PAL feel per region with a 50 Hz reference. The PAL feel is about 20% slower fades and fly-throughs, 16.7 fps
texture animation and a 77 s podium. Items where the difference is most visible, in case the user wants to choose per
item:
1. the front-end fly-through camera and scenery animations;
2. music fade lengths;
3. the podium timeline;
4. the credits' speed;
5. the animated textures' rate.

## 7. Blending after the move, and Smooth motion's cost

**Still blended, between fixed states, after the P items move:**

| Object | Code | Today |
|---|---|---|
| Cars: body pos, renderPos, matrices, integer copy, wheel positions | `gametask.cpp:202-206`, `RcInterpBeginDraw` | blended |
| Wheel spin `angPos` (wheel +0x38) | `physics.cpp:881` → `object3.cpp:189` | **not blended** (steps at 50 Hz); add it with a wrap-aware blend |
| Animated scenery (TSO pos +0x10, matrix) from `AnimUpdateAnims` | `anim.cpp:362-589`; front end already blends (`frontinterp::applyScenery`) | **not blended in a race**; it has collision, so it stays on the step and is blended |
| Sci-fi door vertex animation | started from `collision.cpp:790-797` | not checked where it advances |
| Weapon projectiles (rockets, bombs, balloons) moved in `WeaponProcess` | `weapon3.cpp:496`, `:50` | **not blended** (25 ms); their hit tests stay S, so the drawn position must be blended or extrapolated |
| Effect particles moved in 25 ms handlers | `visfx.cpp:626`, `:667` and handlers | not blended; either blend (keep previous position) or move the movers' visual halves to real time (B2) |
| The camera | `RcInterpBeginCamera` | blended; no blend once it is real time (B1), computed from the **blended** car pose. Today the camera is blended before the cars (`main.cpp:560` before `:574`) |

What no longer needs blending: everything tick-stepped (the passes between ticks stop holding or replaying state),
the HUD slide and blink, the menus' 2D (the k1 replay at `main.cpp:654-661` and in the front end can go once menus
draw every pass from real-time state), and the front end's blends of its camera, carousel and scenery once those parts
move (the front-end path camera stays M).

**Smooth motion's cost today**, from the code, per drawn frame with n cars (8 to 12):
- stepBegin per step: n × 0x23c bytes copied.
- Per frame:
  - 2 camera blends of 0x38 bytes;
  - n × (0x23c copy, up to 6.4 KB of spheres copied, about 60 floats lerped and 4 matrices renormalised, 0x23c copied
    for the check);
  - after the draw, n × 0x23c restore;
  - a rerun of `GameTaskShadowCalc` per drawn car (1 down-cast plus up to 4 more);
  - a rerun of `FPhysLibUpdateCarSpheres(car, 0)`.

The down-casts dominate. A rough estimate is tens of microseconds per frame on this machine, under 1% of a 4.2 ms
(240 fps) frame. Measurement in 7.1.

### 7.1 Measurement

Setup: USA, level 5 attract demo (`RC_BOOT_LEVEL=5`, `RC_DEMO_SECS=60`), race_fps 240, V-Sync and VRR off, `RC_TICK_LOG=1`,
the scratch runner (2x GS hardware scale, 21:9, windowed). Four runs were made, alternating Smooth motion on and off.
Two of the four logs were lost: the runner copies the shared `build-decomp/play/session.log`, and another agent's
game ran in between.

The valid pair, averaged over seconds 18-49 (the steady part; the first ~17 s are the known slow start, NOTES
"Draw-time animations", frame drops):

| Run | Smooth motion | Passes/s | Ticks/s |
|---|---|---|---|
| `rt-sm0-13291` | off | 197.7 | 59.9 |
| `rt-sm1-1262` | on | 181.6 | 59.9 |

Both runs reach the 240 cap at times, and swing between 75 and 240 a second within a run. Taken at face value, the
difference is 0.45 ms per pass, but one pair at this noise level does not establish that.

**Conclusion:** Smooth motion's cost is below what whole-game frame rates can resolve here. The code's own work is
small (the estimate above). If the 0.45 ms is real, it is the reruns of `GameTaskShadowCalc` and the wheel placement,
not the copies.

To measure it properly: a timer around `RcInterpBeginCamera`, `RcInterpBeginDraw` and `RcInterpEndDraw` (microseconds per
frame, logged with `RC_TICK_LOG`), added in B0b. After the move the camera's blend goes and the cars' remains, so most
of this cost stays whatever it is.

## 8. Batches (5.2)

Each batch keeps `RC_REALTIME=0` (the tick-stepped behaviour) for comparison and gets an independent re-check.

| Batch | Contents | Size | Risk |
|---|---|---|---|
| **B0a: simulation hygiene** (can ship before 0.5, behind no switch). **Done 2026-12-10** (below the table) | `AIDoRaceOrder` on the tick; `TBoxTintCallback` fix (hold obj+8..b between ticks, or reset per pass); shield shimmer on ticks | small (3 sites) | low; changes results only above 60 fps, back to the original's |
| **B0b: the shared clock and presentation random source**. **Done 2026-12-10** (below the table) | `rc::frametime` (elapsed per drawn frame, clamped to 100 ms, 0 while paused, per loop); `rc::prand` and `prandND`; route the P `rand()` / `RandomGetND` call sites of 2.5, 2.6 and 2.8, `CarHeatRayBlast`'s ND draws, the camera shake; a fixed 60 Hz logic tick if D3 says so | medium (about 90 call sites, mechanical; `visfx.h`'s `random15` helps) | **medium/high: changes the AI's random sequence (D1)**; re-record the corpus |
| **B1: camera**. **Done 2026-12-11** (below the table) | camera filters per frame with the constants of section 5, from the blended car; `lookBackwards` latched; start-grid path progress and its end callback stay on the step; drop the camera blend | medium (`camera.cpp` modes 0, 8, 10, 11; about 15 constants) | medium: feel; check against 60 Hz captures |
| **B2: particles and effects**. **Done 2026-12-13** (below the table) | handler visual halves: movers, spins and lifetimes to real time (or keep the 25 ms handlers and blend particle positions); tick-gated renderers (bomb, rocket smoke, glow, route-finder, heat-ray flash, rocket-car puffs, glint, rain) to rates; the M handlers keep their simulation part in `VfxUpdate` | large (about 75 handlers and 40 renderers in 12 files) | medium: many small edits; lifetimes must match |
| **B3: animated textures and lights**. **Done 2026-12-11** (below the table) | animated textures, tint, light blips, shimmers, pickup and fake-pickup flicker, wheel-spin blend, animated-scenery blend in the race, projectile blend | medium | low/medium |
| **B4: HUD, menus and fades**. **Done 2026-12-11** (below the table; k1 replay kept, a decision) | HUD task slide and blink, weapon icon fade, banner, scrolls, slider and repeat timers (values stay in whole units), podium timeline (D6), credits, front-end path camera speed (callbacks on the tick); retire the k1 replay where menus draw from real-time state | medium/large (amenu, front, hud, main2, visfx12) | medium: menu flow and input locks are S; front-end interp interplay |
| **B5: sound fades and pitch, controller**. **Done 2026-12-11** (below the table) | `SfxDoSfx` stop fade and key-on delays in ms, ambient and pause fades, `RCMusicFadeControl` (fade in ms; keep the "fade ends, then chain" order), engine pitch slides, rumble timers, padfx thresholds per second | medium | medium: audio is on its own thread (Spu2Mixer); RPC batching per call |

**B0a, done 2026-12-10** (NOTES "Pacing B0a"). Plain fixes with no switch: they change only the passes between ticks,
so `RC_FRAME_TICK=0` (every pass a tick) gives the old behaviour.
- `AIDoRaceOrder` runs only on logic passes (`main.cpp`, `MainGameProcess`).
- Tint: on passes between ticks the race loop now holds each object's target tint (obj+8..b) as well as its current
  tint (obj+4..7). It takes the hold before `TBoxProcess` and puts both back after the draw (`holdTints` /
  `releaseTints`), so the tint boxes add once per tick. `TBoxTintCallback` itself is unchanged.
- Shield shimmer: `RendObjRender` (`misc.cpp`) reads `frametick::tickFrameNumber(gRdr.frameNumber)`, which is
  frameNumber less the passes between ticks drawn since `Rdr_Init` (`Rdr_EndFrame` counts them). It steps once per
  tick and equals frameNumber when every pass is a tick.
- The tick is still the video period, so 50 Hz in Europe. The fixed 60 Hz tick of D3 is B0b's job. At 50 Hz Europe
  matches the original Europe game.
- `RC_TICK_LOG=1` gained columns: race order calls/s, tint-box adds/s, the largest target tint per second, the
  shimmer's clock/s, and shimmer draws and steps/s. `RC_TICK_LOG=2` also prints a race-state hash per tick
  (`[tick-hash]`).
- Found on the way: the lowest frame-rate setting, 60, is not the video rate in either version. In USA, 16666 µs is
  just under 16683 µs, so the race loop is "fast": the second pass of each race and then about one pass in 1000 are
  passes between ticks. Europe has no 50 setting, so it always runs gated.

**B0b, done 2026-12-10** (NOTES "Pacing B0b"). Behind `RC_REALTIME` (default on; `=0` the behaviour before B0b).
- `rc::frametime` (`decomp/rc_frame_tick.h`): `dt()`, `seconds()`, `frames()`, per loop, clamped to 100 ms, 0 while the
  race timer is stopped. Nothing reads it yet.
- `rc::prand*` (`decomp/rc_realtime.h`): every random draw in `visfx*.cpp`, `CarHeatRayBlast`'s ND draws, the camera
  shake, the ambient sounds, the scrape and water-balloon sounds, the music variant, the carousel hop and the credits'
  fireworks. Left on the simulation's streams: the AI, pickups, the bomb's force point, the spin pickup's rounds,
  `MainSetCars`, the demo choice, `Math_Test`, the Track Editor's random track (`RandomGetRange`, S).
- The logic tick is 16683 us (USA's) in both versions; Europe's front end (also without Smooth motion) and Track Editor
  run their vblank at that rate. `RC_RAND_AUDIT=1` and `tools/rand_audit.py`.

**B1, done 2026-12-11** (NOTES "Pacing B1"). Behind `RC_REALTIME` (`=0`: the step camera and its blend).
- The physics step runs only the modes that stay on it (`CameraProcessStep`): the start-grid fly-by (11; its path,
  skip button and end callback, so the countdown starts on the step), the debug cameras, the Track Editor's, the spin
  and the empty modes; those are still blended. The race loop runs modes 0, 3, 4, 7, 8 and 10 once a drawn frame
  (`RcCameraFrame` -> `CameraProcessFrame`) from the target cars put at their blended pose for the call and restored
  byte for byte after; those are not blended. dt 0 (paused) runs nothing.
- Section 5's camera rows as written, in the exact form (`1 - (1 - f)^(dt / 20 ms)`): the follow approach by
  1/gotoSpeed, the height by 1/10, the ring easing by 1/(gotoSpeed - 10), the ground lift by 0.15625, the wall push by
  5/8 with its limit x dt / 20 ms, the tunnel blend +6250 / -3150 a second, the ceiling +25000 a second (cap 1800),
  collided +-50 a second, spin / wall / backwards counters as 1.2 / 1.2 / 0.2 s timers, the weapon-9 shake redrawn every
  20 ms. The ring around the car and the wall push work in full precision (whole units round a 240 fps step to nothing).
  `lookBackwards` is latched for 21 ms of game time after each sighting (the control task sets it every 20 ms).
- Checked at 30, 60, 120, 240 and the low clamp, USA and Europe, split screen, levels 1, 4, 5, 13, 20: a kicked
  camera's height returns in the same time as the 60 Hz original to the frame (233-251 ms, 150 to 40 units); the
  steady following distance and framing are equal; no overshoot at 6 fps; the simulation's random draws and tick
  hashes to the race start are as B0b's. The front-end path camera is left to B4. Open: the feel items in NOTES.

**B2, done 2026-12-13** (NOTES "Pacing B2"). Behind `RC_REALTIME` (`=0`: the tick gating and the 25 ms steps as before).
- `rc::vfxpace` (`decomp/rc_vfx_pace.h`): a 59.94 Hz sub-clock per item stepped by `frametime` once per drawn frame
  (`ticks()`, `between()`), and the frame's phase in the effects' 25 ms period (`handlerPhase()`, `tsfxPhase()`, on the
  presentation time when it is active).
- Every tick-gated renderer of 2.5 C (rocket smoke spin, bomb spin, light glow, route finder, heat-ray flash, rocket-car
  puffs, glint, rain) runs at the original's 59.94 Hz rate in real time (rain and glint per view, as the original).
- D7 as the user chose it (2026-12-11): the 25 ms handlers are unchanged (lives, spawns, random draws and the M
  handlers' simulation parts stay on the task), and every renderer draws what a run moves at the frame's time:
  positions, spins, sizes, life-driven fades (`vfx::ahead*`). About 60 renderers in 10 files; the ones with nothing
  per-run to draw (lightning, empty, rebuilt from the car) are listed in NOTES. Open point 1 is not needed by this
  design.
- Checked at 30-240 fps, 6 fps, Europe and split screen: the same pace (spins and rates per second, lives falling 40 a
  second), smooth draws, the simulation's random streams and seed-free hashes untouched (NOTES).

**B5, done 2026-12-11** (NOTES "Pacing B5"). Behind `RC_REALTIME` (`RC_SOUND_PACE=0`, a test aid: B5 alone off).
- `rc::soundpace` (`decomp/rc_sound_pace.h`): `take()` gives the original's 59.94 Hz service ticks a call stands for
  (host clock, at least 1, remainder carried); the call site runs that many services. At 60 fps and above that is one
  per logic tick, as before (one batch, one music RPC, one motor update per tick; never more at 240); below 60 a frame
  runs the ticks it stands for, so every count in 2.6 keeps its length in ms. The engine slide and padfx's car tests
  count the race's game time (`takeGame`) instead.
- Converted: the race loop's pause fade, `SfxDoSfx` (key-on delays, stop fade), `RCMusicFadeControl` (the chain still
  after the fade's last step), the ambient / ready-go start fade, the engine pitch slide in the air, `fadeMusicOut`
  (now 59.94 Hz in Europe too), the Track Editor's service, the pads' motor counts, padfx's crash drop, surface
  debounce, settle filter and survey. Left to B4: the front end's sound block and exit fade loop in `front.cpp`.
- Checked at 30, 60, 144, 240, 6.5 and 3.3 fps and Europe 60/240: fades, rumble and engine rates within a frame of the
  60 Hz original; sound at 60 (B5 on against off) and 240 against 60 inside the run-to-run floor; the simulation's
  random draws and seed-free tick hashes to the race start as before.

**B3, done 2026-12-11** (NOTES "Pacing B3"). Behind `RC_REALTIME` (`=0`: as before).
- A presentation frame clock (`frametick::presentTicks()`, once per picture in `Rdr_EndFrame`; 59.94 a second of real
  time, at most 6 a picture, not stopped by the pause) steps the animated textures, the shield shimmer and the vblank
  counter's per-picture half (menu border shimmer). `vfxpace::ticks` per object and view steps the tint (4 a frame),
  the light blips (20 frames), the pickup and fake-pickup flickers (at most once a picture, so they never freeze on one
  half below 60). The tint boxes still add once per tick (B0a's target hold kept; the current tint is no longer put back).
- Blended between fixed steps with Smooth motion, as the cars: the wheels' spin (wrap-aware, by angVel's direction),
  the animated scenery in the race (position, and the rotation rebuilt from the blended angle; put back and rebuilt as
  the original's draw would before anything else reads it), the rocket and the bouncy bomb (their effect's position
  around `VfxRender`; the runs and hit tests unchanged).
- Checked at 30, 60, 144, 240, ~6.5 and ~3.3 fps, Europe 60/240, split screen: textures 19.97-20.04 frames/s, tint
  15.9-17.7 ms a step (16.68), blips 317-340 ms, flickers 59.5-60.0/s, Europe equal to USA; wheels within 0.2% of
  angVel per frame against game time and never backwards; projectiles and scenery even against game time (0.02-0.18
  against the original's 1.3-1.6); tick hashes to the race start and the random audit as before. Open points 3 and 5
  settled (section 9). **For the user:** the game clock (`TimerGet`, read per pass) jitters 1.2 ms against 4.2 ms
  frames at 240, so blends that follow it (cars, and now scenery and projectiles) are uneven by that much on screen.

**B4, done 2026-12-11** (NOTES "Pacing B4"). Behind `RC_REALTIME` (`=0`: as before, k1 replay included).
- `rc::uipace` (`decomp/rc_ui_pace.h`): the original's 59.94 Hz ticks a logic pass stands for (host clock, at least 1,
  remainder carried, at most 6), for the front end, the pause menu and results, the Track Editor and the credits. Menu
  flow and input stay on the tick; the counters step n: smooth scroll, list scroll, page scroll, slider hold (whole
  units, by the item's slider flag), name-grid lockout, stats holdoff, re-pause lockout, banner, the podium timeline
  (`Vfx2PodiumPlay` runs n of its calls; its hop on a `vfxpace` clock), the front-end path camera and scenery
  (`CameraProcess`, `AnimUpdateAnims` n times; the path callbacks inside, on the tick), the editor camera. Credits: the
  field count from real time at 59.94 a second (the counter steps once a pass, so 534 ms a line, not the 2-a-pass
  guess). At 60 fps and above n = 1 every tick, so nothing changes there; below 60 the pace holds.
- HUD: the slide drawn at the frame's game time between the 40 ms task's runs (largest step 14 px at 240 against 56);
  the weapon icon fade on a `vfxpace` clock; the blink was already game time. B5's leftovers in `front.cpp` (the
  sound block, the exit fade) on `soundpace::take`.
- Checked at 30, 60, 144, 240, ~9 and Europe 60/240 against the 60 Hz original: banner, path camera, slider, page
  scroll, credits, podium (9.92-9.93 / 63.97-64.04 s), HUD slide and weapon fade within a frame; the same menu states
  from the same pad plan at every rate; simulation streams and seed-free tick hashes to the race start as B2's.
- **Not done, for the user:** the k1 replay stays: the menu code draws and steps in one call, so drawing menus each
  frame needs a draw/logic split (NOTES). What it would add is smoothness above 60 for the page scroll, banner and
  smooth scroll; their pace is already right.

Order: B0a, B0b, then B1 to B5 in any order (B3 and B4 touch `hud.cpp` both: not in parallel). Once all are done the
tick gating in `rc_frame_tick.h` stays only for the S per-frame list in section 5.

## 9. Checks (5.3) and open points

Checks:
- **Simulation unchanged within a batch:** `.pad` recordings at 30, 60, 144 and 240 fps give the same results, lap times
  and positions.
- **Random hygiene (new):** a debug counter (`RC_RAND_AUDIT=1`) of `rand()`, `RandomGet*` and `RandomGetND*` calls by
  caller per second. After B0b, no presentation caller appears, and the counts per race second are the same at 60 and
  240 fps.
- **Same pace:** each converted item timed at 30 / 60 / 120 / 240 / uncapped against the 60 Hz original (`RC_TICK_LOG`
  already logs texture frames, glint and rain steps, music fades), within one frame. In Europe the same numbers as USA
  (if D2 says so).
- **Looks right:** shots and short captures at low and high rates; the user's eye.
- **Low rates:** 3-10 fps with the 100 ms clamp: no bursts of spawns, fades finish, the camera does not overshoot.

Open points (not proven by reading):
1. Readers of obj+0x1dc..0x1e4 written by `VfxHandler_Quake`, and of obj+0x1d0/+0x1d4 written by
   `VfxHandler_OilDump`: possibly physics (unsure).
2. `uiVSyncInc` is bumped by the vblank callback per field and by `GfxP2_SwapBuffers` per tick (2 per period in the
   race). Whether the original does both was not confirmed; only menus and credits read it.
3. Whether TSO vertex animation feeds collision (assumed not). **Settled (B3): no**; only tso, skinanim, level and main
   reference it (NOTES "Pacing B3").
4. Whether any level's camera-mask trigger box calls the animation or collision callback (level data not read).
5. The writer of the target tints (obj+8..b) besides `TBoxTintCallback`, and of `bodgeHeadLightOn`. **Settled (B3):**
   `ObjectResetAllTint` and `ObjectInitObject`; tints are drawn state only; `bodgeHeadLightOn` is never set (NOTES "Pacing B3").
6. The value of `lit4_3279a0` (env-map distance round trip drift).
7. PAL level data for front-end path speeds (whether the data compensated where the code did not).
8. The recompiled (non-decomp) library code was not searched for readers of the fields above.

## 10. Decisions for the user

**Decided (user, 2026-12-10):** D1 a separate presentation random source (re-record the corpus after B0b); D2 and D3
USA's 60 Hz timings in both versions, the per-frame simulation items on a fixed 60 Hz tick in both regions; D4 fix the
B0a bugs now, ahead of 0.5; D5-D7 full real time (camera B1, particles B2, podium and credits in seconds). D9 the Track Editor is in scope. Still open: D8 (later, as planned).

**Decided (user, 2026-12-15, 0.5 stage 1; NOTES "0.5 stage 1, item 1"):** the menus' k1 replay stays (B4's open
point); below ~30 fps the race cameras run at the game clock's rate (`presenttime::gameRate()`), in step with the
slowed race, rather than in real time (B1's feel point 2); in split screen the rain's fall and the glints' ageing step
once a frame, at single player's pace, instead of once per view (B2). The emulated vblank's catch-up limit
(`kMaxVBlankCatchUpFields = 2`, the runtime's EeScheduler.cpp), which slows game time below ~30 fps, is kept as it is:
the user chose not to raise it (players can lower the settings). B3's per-view items (the tint, the light blips, the pickup and fake-pickup
flicker) follow (c) too: once a frame in split screen (user, 2026-12-15).
The catch-up limit is now counted in PS2 fields (16.7 ms), not fields of the chosen race rate (user, 2026-12-15), as is
`hostCatchUp`'s give-up point (8 PS2 fields). Every setting now slows only below ~20 fps; before, the 240 setting
slowed below ~80 fps (NOTES "0.5 stage 1: the emulated vblank's catch-up counted in PS2 fields").
The split-screen follow camera near walls (B1's note on level 4; NOTES "0.5 stage 1, item 6") stays as it is: the
user looked at both layouts and kept the original's wall handling (2026-12-15).

1. **D1, MAJOR: a separate presentation random source.** With it, the AI's and pickups' random sequences come only
   from the simulation: races become independent of what is on screen, of split screen and of the frame rate. But at
   60 Hz they no longer match the PS2's, and recordings made before it drift (the corpus is re-recorded after B0b).
   The alternative, keeping the PS2 sequence, is not recommended (section 4).
2. **D2, MAJOR: Europe timings.** Take USA's 60 Hz timings for both versions (recommended), or keep the PAL feel in
   Europe: fades, fly-throughs, podium and texture animation 20% slower. Or choose per item from the list in section 6.
3. **D3: the logic tick for the per-frame simulation items** (input snapshot, race order, pause, menus, oil expiry):
   a fixed 60 Hz in both regions (recommended with D2), or the video rate per region as today.
4. **D4: fix the existing bugs now** (B0a: race order per pass, tint build-up, shield shimmer at high rates) ahead of
   0.5, as plain fixes.
5. **D5: the camera.** Move it to real time (B1: smoother, no camera blend, small feel risk), or leave it on the 20 ms
   step and keep blending it (no feel risk).
6. **D6: the podium timeline and the credits.** Convert them to seconds at USA timing, or keep them counted.
7. **D7: effect particles.** Move the 25 ms handlers' visual halves to real time (B2, large), or keep the handlers and
   blend particle positions (smaller, the same look at 60 fps).
8. **D8: the higher physics rate (5.4):** still a separate, later decision.
9. **D9: the Track Editor:** in or out of scope (it runs at the video rate only today).
