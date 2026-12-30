# Experimental VR (seated)

A race seen from the game's own camera, drawn once an eye, with the head free to turn and lean. The controllers of the
headset are to act as an ordinary gamepad. It needs Vulkan (Native) with the 3D on the graphics card, and is off unless
asked for.

## Stages

1. Both eyes from one picture, in a window, with a pretend headset (done).
2. The picture in a real headset through OpenXR; menus, movies, the Track Editor and split screen on a flat screen.
3. The headset's controllers as a gamepad with rumble; the race displays as a layer of their own.
4. World scale and depth in the menu, recentring, comfort, speed, a menu option.

## How an eye's picture is made

The game runs once a picture and knows nothing of the eyes. The renderer has one list of draws a picture; in a race it
draws it twice, into two sets of targets (`Gs2dVk::setStereo`, `render/gs2d/stereo.h`).

- 3D: the shader that places the corners takes the camera from each block's constants, and has a corner in the camera's
  space before it projects it. `stereoConstants` turns and moves that space to the eye's, moves the viewer used by the
  facing test, and puts in the eye's own projection (its field is wider to the outside). The shader is unchanged; it runs
  over twice the batches.
- 2D: on a panel 1 m before the game's camera, at the picture's own shape (`stereoPanel`). What covers the whole picture
  (clears, fades) covers the whole eye. The 2D's scissor rectangles are not kept, since the panel moves.
- The last triangle of a reflecting, skinned or water run is normally placed by the processor. With VR on it goes to the
  graphics card with the others (`g_everyTriangleOnGpu`).
- `vr::setRace`: only a race of one player is drawn in stereo.

Scenery: the level is always drawn whole. Objects and animated scenery outside the game camera's view are skipped, so
with VR on those two tests keep only the distance (`vr::seeAround`), taken in every direction. The picture's list holds
1,000 calls; from 700 on the ordinary tests apply again. The race itself plays out the same tick for tick; the sound can
differ a little, since the effects of cars outside the game camera's view now run too.

## World scale and depth

Two separate settings, to be options in the menu once a headset shows the picture:

- World scale, as the length a car seems to have (`RC_VR_CAR`, centimetres; 40, a radio-controlled car, by default). It
  scales the eyes' distance and every head movement together: small, and the race is a model on the floor before the
  player; 450, and they sit in a world of real cars. A car is about 125 game units long.
- Depth (`RC_VR_DEPTH`, percent of the eyes' true distance; 100 by default). It changes only how strong the depth is.

## Known gaps

- Rain, and other effects made only for the space in front of the camera, stop at the sides.
- An effect made for the ground near the camera can show its edge.
- Lines the processor projects (`LineRender3D`, `Rdr_DrawLine`) land on the panel, not in the world.

## Trying it without a headset

`RC_VR=fake` shows both eyes side by side in the window. `RC_VR_POSE=yaw,pitch,roll,right,up,forward` (degrees and
centimetres) holds the head still, or `sway` (the default) moves it; `RC_VR_EYE=1600x1728` the size of an eye's
picture. `RC_VK_SHOT_AT` writes the right eye as `<name>_right.png`.
