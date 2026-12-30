// The enhanced recomp's settings (README "Enhanced recomp"): kept in a settings file, changed in the game's own
// Game Options > Display and Graphics pages (rc_enhance_menu.cpp) and read live by the code they affect.
//
// File: $XDG_CONFIG_HOME/rc-revenge-pro/settings.ini (else ~/.config/...), lines of key=value:
//   aspect=4:3|16:9|16:10|21:9|auto (auto: the window's or monitor's shape, from 4:3 to 32:9)   hud=corrected|stretched   fullscreen=0|1|2 (window, borderless, exclusive)
//   antialias=off|fxaa|2x|4x (the GS renderer draws at the picture's size in the window or fullscreen, inside the
//   aspect's black bars, recomputed when that changes; fxaa: a post filter at that size; 2x, 4x: supersampling, drawn
//   at 1.41x or 2x that size per axis and filtered down; runtime/ps2_display_options.h. An older file's scale=1..6, a
//   multiple of the PS2's resolution, is ignored)
//   hud_filter=original|sharp|nearest (the texture filter of text, HUD and menus: the game's, sharp bilinear or
//   nearest)   texture_filter=original|nearest|aniso2|aniso4|aniso8|aniso16 (the 3D world's: the game's, nearest,
//   or footprint sampling with up to 2..16 bilinear taps per pixel, an anisotropic filter without mip levels; NOTES
//   "Texture filtering options")
//   race_fps=60|90|120|144|165|240   smooth_motion=0|1   vsync=off|on|adaptive   vrr=0|1
//   hud_scale=50..100   menu_scale=50..100 (percent, steps of 10)   button_prompts=ps2|match|off
//   split=horizontal|vertical (two-player races: player 1 above player 2, or left and right; rc_split.h)
//   audio_latency=normal|low (how much sound is queued ahead: native 10 ms or 5; the emulated path's ring about
//   43 ms or 21, with a risk of brief dropouts at low)
//   audio_engine=native|emu (the sound: the host drivers, mixer and SDL3 output, AUDIO_DESIGN.md, the default; or
//   the disc's IRX on the emulated IOP and SPU2, kept as the reference; anything but emu is native; not in the
//   menus; applies at the next start)
//   iop=host|emu (PADS_CARD_DESIGN batch I1: host, the default, runs without the IOP emulator; emu runs the disc's
//   modules on it, as in 0.3, the reference; audio_engine=emu implies emu; RC_IOP overrides; not in the menus;
//   applies at the next start)
//   loading_screens=2s|original (a loading movie stays at least 2 seconds, or ends as soon as the load does)
//   tedit_view=whole|original (the Track Editor's grid and track drawn whole, or 3 units round the cursor as the game
//   does; Track Editor > Options > View range; tedit_draw.cpp window())
//   cars_single=0|2..8, cars_multi=0|2..8 (cars in a race, Game Setup's Number of Cars; 0: the memory card's; rc_cars.h)
//   p1_device=auto|keyboard|pad1..pad4|keyboard+pad1|keyboard+pad2|none, p1_key_cross=F, p1_pad_cross=a, ... (players 1
//   and 2: the race controls; p1_pad_analog_accelerate=+righttrigger, p1_pad_analog_brake=+lefttrigger the analog
//   throttle; runtime/ps2_input_bindings.h), controls_version=3 (older files: the old default devices become auto,
//   the old default trigger bindings the analog throttle)
//   menu_haptics=0..100 (steps of 25; an older file's 1 is 100), light_bar=0|1, trigger_effects=0|1,
//   speaker=0..100 (steps of 25): the controller effects (CONTROLLER_FX_DESIGN.md, rc_padfx.cpp; Controls pages).
//   Races rumble as the game alone does (an older file's rumble= line is ignored).
//   renderer=vulkan|opengl (the picture: the native Vulkan renderer, the default since 2026-12-10, or the emulated GS on
//   OpenGL, the fallback and reference; Graphics page; applies at the next start; RC_RENDERER=vk|gs wins over it, and
//   when Vulkan cannot start the run falls back to OpenGL without changing the file: platform/vk_host.cpp)
//   vr=on|off (experimental: a headset through OpenXR; Vulkan only; applies at the next start), vr_car=25..450 (the
//   length a car looks to have, cm), vr_depth=0..150 (percent): Display > Virtual reality; RC_VR, RC_VR_CAR, RC_VR_DEPTH
//   win (platform/vr.h). vr_panel_distance=50..300 (cm), vr_panel_size=60..140 (percent), vr_panel_height=-20..20 (degrees):
//   the panel of the menus and race displays; RC_VR_PANEL wins. vr_sound=on|off: sounds from where they are (headphones)
//   cheat_cars, cheat_tracks, cheat_reversed, cheat_mirror, cheat_cups =0|1: the game's own cheats as switches
//   (rc_unlock.cpp; Game Options > Cheats; never saved to the memory card). An older file's unlock_all=1 turns on
//   the first four.
// An environment variable, where one exists, wins over the file for that run (RC_ASPECT / RC_WIDESCREEN,
// RC_HUD_ANCHOR, RC_HUD_SCALE, RC_MENU_SCALE, RC_BUTTON_PROMPTS, RC_SPLIT, RC_CARS_SINGLE, RC_CARS_MULTI, PS2X_FULLSCREEN, RC_ANTIALIAS, RC_HUD_FILTER, RC_TEXTURE_FILTER, PS2X_REFRESH_HZ, RC_INTERP, PS2X_VSYNC, PS2X_VRR,
// PS2X_PAD1_DEVICE, PS2X_PAD2_DEVICE, PS2X_BIND_<button>, RC_MENU_HAPTICS, RC_LIGHT_BAR, RC_TRIGGER_EFFECTS,
// RC_SPEAKER, RC_AUDIO_LATENCY=low|normal, RC_AUDIO=emu|native, RC_LOADING_SCREENS=2s|original, RC_TEDIT_VIEW=whole|original, RC_UNLOCK_ALL: the first four cheats), so test scripts keep working.
// Test aids with no setting: PS2X_GS_HW_SCALE=<n> (a fixed render scale, a multiple of the PS2's resolution, instead of
// the window's), PS2X_GS_HW_TARGET=<width>x<height> (render for a picture of that size whatever the window's),
// PS2X_WINDOW_SIZE=<width>x<height> (the window's first size), PS2X_GS_HW_OVERLAY_TINT=1 (the draws marked as overlay
// tinted green, to check the marking).
#pragma once

#include <cstdint>

namespace rc::settings {

enum Vsync : int { VsyncOff = 0, VsyncOn, VsyncAdaptive };
enum Aspect : int { Aspect4x3 = 0, Aspect16x9, Aspect16x10, Aspect21x9, AspectAuto, AspectCount };
// Anti-aliasing (ps2_host_display::AntiAliasing): off, FXAA, supersampling 2x and 4x.
// The picture's resolution (ps2_host_display::setRenderLines): the window's, so many lines, or the PS2's own.
enum Resolution : int { ResolutionAuto = 0, Resolution2160, Resolution1440, Resolution1080, Resolution720, Resolution480, ResolutionPs2, ResolutionCount };
enum AntiAlias : int { AntiAliasOff = 0, AntiAliasFxaa, AntiAlias2x, AntiAlias4x, AntiAliasCount };
// Texture filters (ps2_host_display::OverlayFilter, WorldFilter): text, HUD and menus; the 3D world.
enum HudFilter : int { HudFilterOriginal = 0, HudFilterSharp, HudFilterNearest, HudFilterCount };
enum TextureFilter : int { TextureFilterOriginal = 0, TextureFilterNearest, TextureFilterAniso2, TextureFilterAniso4,
                           TextureFilterAniso8, TextureFilterAniso16, TextureFilterCount };
inline constexpr int kRaceFps[] = {60, 90, 120, 144, 165, 240};
inline constexpr int kRaceFpsCount = 6;
// HUD and menu scale steps (percent): the 2D shrunk toward its anchors, for big high-resolution screens.
inline constexpr int kUiScales[] = {100, 90, 80, 70, 60, 50};
inline constexpr int kUiScaleCount = 6;
// Button prompts in the menus' texts: the PS2's glyphs, what the controls are bound to, or none.
enum Prompts : int { PromptsPs2 = 0, PromptsMatch, PromptsOff, PromptsCount };
// Two-player split screen: the PS2's halves one above the other, or side by side.
enum Split : int { SplitHorizontal = 0, SplitVertical, SplitCount };
// The headset: the world's scale as the length a car seems to have, in centimetres (a small toy to a real car), and the
// strength of the depth, in percent of the player's own.
inline constexpr int kVrCars[] = {25, 40, 60, 100, 200, 450};
inline constexpr int kVrDepths[] = {0, 50, 75, 100, 125, 150};
// Its panel, which the menus and the race displays are on: centimetres away, its size in percent, degrees up.
inline constexpr int kVrPanelAways[] = {50, 75, 100, 150, 200, 300};
inline constexpr int kVrPanelSizes[] = {60, 80, 100, 120, 140};
inline constexpr int kVrPanelUps[] = {-20, -10, 0, 10, 20};
// The renderer (read once, before main: applies at the next start).
enum Renderer : int { RendererVulkan = 0, RendererOpenGL, RendererCount };

struct Settings
{
    int aspect = Aspect4x3;
    bool hudCorrected = true; // HUD corners pinned and menus pillarboxed in widescreen (else stretched)
    int screen = 0; // ps2_host_display::ScreenMode: a window, borderless or exclusive fullscreen (settings key fullscreen)
    int resolution = ResolutionAuto; // what the picture is drawn at, in every screen mode
    int antiAlias = AntiAliasOff; // anti-aliasing
    int hudFilter = HudFilterOriginal;         // texture filter of the 2D overlay: text, HUD, menus
    int textureFilter = TextureFilterOriginal; // texture filter of the 3D world
    int raceFps = 0;          // index into kRaceFps
    bool smoothMotion = true; // cars and cameras drawn between physics steps
    int vsync = VsyncOff;     // the window's swap interval
    bool vrr = false;         // variable refresh: each new picture presented when it is ready, races capped below the screen's rate
    int hudScale = 0;         // index into kUiScales: the race HUD
    int menuScale = 0;        // index into kUiScales: the menus (front end, pause menu, results)
    int prompts = PromptsPs2; // button prompts
    int split = SplitHorizontal; // two-player split screen
    bool lowLatencyAudio = false; // audio_latency=low: less sound queued (native: the lead; emu: PS2AudioBackend::setLowLatency)
    bool nativeAudio = true;  // audio_engine: the native sound path (overrides/rc_audio_native.cpp) unless emu; at start-up
    bool hostIop = true;      // iop=: the host IOP mode (overrides/rc_revenge_pro_overrides.cpp) unless emu; at start-up
    bool loadingHold = true;  // loading_screens=2s: a loading movie shown at least 2 seconds (mpegOnInterruptTERM)
    bool teditWholeView = true; // tedit_view=whole: the Track Editor draws the whole grid and track (rc::tedit::wholeView)
    int carsSingle = 0;       // cars in a single-player race, 2..8 (rc_cars.h); 0: the game's own (memory card) count
    int carsMulti = 0;        // cars in a two-player race, 2..8; 0: the game's own
    bool vr = false;          // vr=on: the headset (experimental, VR_DESIGN.md); at the next start
    int vrCar = 2;            // index into kVrCars: how long the cars look in it
    int vrDepth = 3;          // index into kVrDepths
    int vrPanelAway = 2, vrPanelSize = 2, vrPanelUp = 2; // indices into kVrPanelAways, kVrPanelSizes, kVrPanelUps
    bool vrSound = true;      // vr_sound=on: each sound of the world from where it is (rc_spatial.h)
    int renderer = RendererVulkan; // renderer=: the file's value (RC_RENDERER does not change it); at the next start
    // Controller effects (CONTROLLER_FX_DESIGN.md). The light bar and menu haptics act; the others are kept for the
    // next batches. The races' rumble is the game's own, unchanged (its Vibration item per player).
    int menuHaptics = 100;    // ticks and taps in the menus, percent in steps of 25 (0: off)
    bool lightBar = true;     // DualSense / DualShock 4 light bar colours (rc_padfx.cpp)
    bool triggerEffects = true; // DualSense adaptive triggers, Xbox impulse triggers
    int speaker = 100;        // the Steam Controller's haptic speaker volume, percent in steps of 25
    // Cheats (Game Options > Cheats; rc_unlock.cpp), never saved to the memory card.
    bool cheatCars = false;     // every vehicle (the game's cheat 1)
    bool cheatTracks = false;   // every track (cheat 2's normal direction)
    bool cheatReversed = false; // every track reversed (cheat 2)
    bool cheatMirror = false;   // mirror mode on every track (cheat 2)
    bool cheatCups = false;     // every championship to choose (cheat 3's, without changing the cups won)
};

const Settings &get();
void set(const Settings &s); // applies what can change live, then saves the file

// What the code reads.
float aspectRatio();                      // presented aspect: 4/3, 16/9, ...
inline bool widescreen() { return aspectRatio() > 4.0f / 3.0f + 0.001f; }
// Aspect auto: takes the window's shape for the frame the game starts now, so a frame's 3D and 2D agree. Game thread, once
// a frame (the GfxP2_SwapBuffers override).
void latchAspect();
float hscale();                           // (4/3) / aspect: the projection's x scale
inline bool hudAnchor() { return widescreen() && get().hudCorrected; }
inline bool uiPillarbox() { return widescreen() && get().hudCorrected; }
inline bool smoothMotion() { return get().smoothMotion; }
inline float hudScale() { return static_cast<float>(kUiScales[get().hudScale]) / 100.0f; }
inline float menuScale() { return static_cast<float>(kUiScales[get().menuScale]) / 100.0f; }
inline int prompts() { return get().prompts; }
// The 2D sprite code marks its vertices (Q = 1.0's next float, ps2_host_display::kOverlayQ) when a texture filter
// option is on, so the renderer can tell the overlay from the world; with both off, the packets are the original's.
inline bool markOverlay() { return get().hudFilter != HudFilterOriginal || get().textureFilter != TextureFilterOriginal; }
inline bool splitVertical() { return get().split == SplitVertical; }
int raceRefreshHz();                      // races' frame rate (60: the original); with VRR, below the screen's rate

const char *filePath();
// The controls (runtime/ps2_input_bindings.h: p1_/p2_ lines of the same file) changed: saves the file.
void saveControls();

} // namespace rc::settings
