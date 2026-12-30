# Experimental VR (seated)

A race seen from the game's own camera, drawn once an eye, with the head free to turn and lean. The controllers of the
headset are to act as an ordinary gamepad. It needs Vulkan (Native) with the 3D on the graphics card, and is off unless
asked for.

## Stages

1. Both eyes from one picture, in a window, with a pretend headset (done).
2. The picture in a real headset through OpenXR: races and the menus in 3D; movies, the Track Editor and split screen
   on a flat screen; the menu options (done).
3. The headset's controllers as a gamepad with rumble; the sounds around the player; the panel's options (done).
4. Comfort, speed, the race displays as a layer of their own.

## The headset (`platform/xr.cpp`)

- Asked for by `vr=on` (Display > Virtual reality, at the next start) or `RC_VR=on`. The OpenXR loader is linked into the
  game and finds the player's VR software (Virtual Desktop, SteamVR, Meta's). Without a headset the log says why and the
  game starts in its window as always.
- The VR software makes the Vulkan instance and device and says which card (`XR_KHR_vulkan_enable2`,
  `rhi_vk_set_makers`).
- Each present waits for the headset's next picture (`xrWaitFrame`), finds the head, draws the newest list for it and
  copies the two eyes into the headset's images. The pictures are copied bit for bit into an sRGB format, since the
  game's colours are ready for a screen. When the game has no new picture the last one is shown again from where it was
  drawn, and the VR software turns it with the head.
- The headset's clock paces the window loop (the host hook `ownClock`): the game runs at the headset's rate in place of
  the frame-rate setting, and its fields are steered to it as to a V-Sync. The window, showing the left eye, waits for
  nothing.
- Straight ahead is where the player looked when the game first had the headset, or at the last recentring by the headset
  itself, both sticks pressed in for a second, or F8.
- What is not a 3D scene is drawn 1920x1080 on a flat screen 3 m wide and 2.5 m away.
- The headset counts as the window's focus. Taken off, the game pauses as for a lost focus. If the VR software ends the
  session the game goes on in its window.
- The slow-GPU guard and Anti-aliasing do not act on the eyes: their size is the VR software's.

## How an eye's picture is made

The game runs once a picture and knows nothing of the eyes. The renderer has one list of draws a picture; in a race or the
menus it draws it twice, into two sets of targets (`Gs2dVk::setStereo`, `render/gs2d/stereo.h`).

- 3D: the shader that places the corners takes the camera from each block's constants, and has a corner in the camera's
  space before it projects it. `stereoConstants` turns and moves that space to the eye's, moves the viewer used by the
  facing test, and puts in the eye's own projection (its field is wider to the outside). The shader is unchanged; it runs
  over twice the batches.
- 2D: on a panel before the game's camera, at the picture's own shape (`stereoPanel`); how far (1 m), how big (an angle, so
  it looks as big from any distance) and how high are options (`vr_panel_distance`, `_size`, `_height`; `RC_VR_PANEL`). What covers the whole picture
  (clears, fades) covers the whole eye. The 2D's scissor rectangles are not kept, since the panel moves.
- The last triangle of a reflecting, skinned or water run is normally placed by the processor. With VR on it goes to the
  graphics card with the others (`g_everyTriangleOnGpu`).
- `vr::setScene`: a race of one player and the front end (its menus stand in a 3D scene) are drawn in stereo.

Scenery: the level is always drawn whole. Objects and animated scenery outside the game camera's view are skipped, so
with VR on those two tests keep only the distance (`vr::seeAround`), taken in every direction. The picture's list holds
1,000 calls; from 700 on the ordinary tests apply again. The race itself plays out the same tick for tick; the sound can
differ a little, since the effects of cars outside the game camera's view now run too.

## World scale and depth

Two separate settings (Display > Virtual reality; `vr_car` and `vr_depth`), taken at once. Variables win over them:

- World scale, as the length a car seems to have (`RC_VR_CAR`, centimetres; 60, a radio-controlled car, by default). It
  scales the eyes' distance and every head movement together: small, and the race is a model on the floor before the
  player; 450, and they sit in a world of real cars. A car is about 125 game units long.
- Depth (`RC_VR_DEPTH`, percent of the eyes' true distance; 100 by default). It changes only how strong the depth is.

## The controllers (`platform/xr_pad.cpp`)

OpenXR actions, with suggested places on the Touch, Index, Windows Mixed Reality, Vive and simple controllers, become a virtual
SDL gamepad, "VR controllers", which is there while the player holds one (3 s after both are laid down it is unplugged, and a
race driven with it pauses). Everything after that is the usual gamepad's: menus, bindings, prompts, rumble (both hands feel the
stronger motor). On Touch: A, B, X, Y as named, triggers and sticks as on a gamepad, the grips LB and RB, Menu is Start; there is
no Back, and outside driving either stick is the d-pad (and the left one not a stick
as well: with both held the game's menus race through their items). It is always player 1's.

## Sound around the player (`decomp/rc_spatial.cpp`, `audio/binaural.cpp`)

OpenXR has no sound. With a headset and `vr_sound=on` (the default), what `RevSfxPlay3D` places in the world is heard from there:

- The game's side keeps the guest position each voice was started with, follows it while it lives there (a car's), and gives the
  places in the camera's axes to the sound path once a sound frame, before that frame's key-ons.
- The mixer leaves those voices out of its mix and hands them over one by one (`Spu2Mixer::setApart`), at the level they would
  have had in the middle. The loudness by distance stays the game's.
- Every 5 ms each is aimed from where the head is and looks: per ear the delay of its way round the head, and a 64-sample
  filter measured on a dummy head (MIT's KEMAR, made into `audio/hrtf_kemar.inc` by `tools/hrtf`), gliding to the next.
- The music, menu sounds and rain stay plain stereo. The game plays as in its Stereo mode; its own setting is kept.
- Split screen, no headset or the emulated sound path: nothing changes.

It is meant for headphones or the headset's own speakers. `RC_SPATIAL_LOG=1` logs the places.

## Known gaps

- Rain, and other effects made only for the space in front of the camera, stop at the sides.
- An effect made for the ground near the camera can show its edge.
- Lines the processor projects (`LineRender3D`, `Rdr_DrawLine`) land on the panel, not in the world.

## Trying it without a headset

`RC_VR=fake` shows both eyes side by side in the window. `RC_VR_POSE=yaw,pitch,roll,right,up,forward` (degrees and
centimetres) holds the head still, or `sway` (the default) moves it; `RC_VR_EYE=1600x1728` the size of an eye's
picture. `RC_VK_SHOT_AT` writes the right eye as `<name>_right.png`.
