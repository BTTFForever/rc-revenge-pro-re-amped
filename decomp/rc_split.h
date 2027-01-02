// Vertical split screen (rc_settings.h split=vertical): a two-player race with player 1 on the left half of the screen
// and player 2 on the right, instead of the PS2's player 1 above player 2.
//
// The PS2 draws each half with the full screen's projection, its centre moved up or down by about a quarter of the
// screen (the cameras' vertDrawOffset, the shape packets' y centre) and a scissor for its half. Side by side, each half
// keeps the full screen's centre line, its x centre moves 160 pixels left or right (the shape packets' x centre, the
// word before the y centre), and the scissors are the two halves, meeting with no gap.
//
// A half is 320 pixels by the whole height: in 4:3 a 2:3 picture, in 16:9 8:9. Keeping the full screen's scale would
// keep the vertical view and cut the horizontal one to half; scaling the projection by the half's presented aspect
// alone would keep the horizontal view and make the vertical one twice as tall. Each half's projection is instead scaled
// by zoom() = sqrt((aspect / 2) / (4 / 3)) (0.71 in 4:3, 0.82 in 16:9, 0.94 in 21:9; at most 1), so the horizontal
// view narrows by that factor and the vertical one widens by its inverse: the loss is shared equally between them (as
// tangents of the half angles). With the widescreen Hor+ scale on top, square pixels are kept at every aspect.
//
// The 2D HUD (rc_widescreen.cpp) is moved from each horizontal half to its vertical one: player 2's elements to the same
// corners of the right half, player 1's mirrored to the left half (its position and lap panel and its speed at the
// screen's left edge, its weapon at the inner edge), so both players' panels sit at the screen's outer edges and the
// map, which the PS2 put across the line between the halves at the left, sits at the bottom of the line between them.
//
// Quarters (MULTIPLAYER_DESIGN.md): with three or four players each picture is a quarter of the screen, whatever the setting.
// A quarter has the whole screen's shape, so it is the single player's picture at half size: zoom() is 0.5 and its centre
// moves both ways. Everything here that says "side by side" holds for quarters too, except where they are named.
// View 0 is at the top left, 1 at the top right, 2 and 3 below them.
#pragma once

#include <cstdint>

namespace rc::split {

// The picture being drawn: 0 none (full screen, the overlay), else the view's number and 1 (gRdrPolyPlayer, set by
// SetFrameWindow).
int view();
// This race is drawn in quarters.
bool quarters();
// Side by side for the picture being drawn: it is a half and the setting is on, or it is a quarter.
bool sideBySide();
// SetFrameWindow's number of a view and back: 0 and 1, then 3 and 4 (2 is the whole screen).
constexpr int windowOf(int view) { return view < 2 ? view : view + 1; }
constexpr int viewOfWindow(int window) { return window < 2 ? window : window - 1; }
// The game is in the Track Editor (mainVarG's running mode). Its Multiplayer Race sets the split-screen byte while its own
// car menus, which are whole-screen, are still to come.
bool inTrackEditor();
// Whether the camera last set up (Rdr_SetupCamera) was a half's, whatever the setting says by now.
void noteCamera(bool half);
bool halfCamera();
// The 2D: this is a two-player race drawn side by side (the setting, the split-screen byte, a race running).
bool raceSideBySide();
// The projection's scale (both axes) for a half drawn side by side.
float zoom();
// The GS x of the current view's centre: 2048, or 2048 -/+ 160 for a half drawn side by side.
float centreX();
// The GS y of its centre: 2048, or a quarter of the screen's lines above or below for a quarter. (The halves one above the
// other have the PS2's own numbers.)
float centreY();
// A point of the whole screen, in the GS's 1/16 pixels, where a quarter's picture of it has it: half the size about its centre.
void quarterPlace(int view, float &centreX16, float &centreY16);
// The limit of a VU1 shape program's screen test for the current view (the w beside the centre in its packet: a corner
// further than this from the centre sends its triangle to the program's clipper), from the PS2's (1980, Rdr_VUShape's
// 2046). The PS2's limits keep the GS's 12.4 coordinates inside 0-4096 for a centre at 2048 (and 1980 for its split
// screen's y centres, 2048 -/+ 64): side by side the centre is 160 further out, so the limit is 160 less. Without
// that a corner between the two went out unclipped at a GS x below 0 or above 4096, which the GS wraps: a triangle
// across the half from the far side of the coordinate space (NOTES "Vulkan: near-camera streaks").
float clipLimit(float psLimit);
// For the 3D renderers: the x and y projection scales (the camera's dValX, dValY) of a half drawn side by side, from
// the PS2's (4:3, full-screen) ones; the widescreen Hor+ scale included.
void scaleProjection(float &dValX, float &dValY);
// The camera's side and top/bottom half angles (radians) that cover a half drawn side by side, given its final
// dValX/dValY and the PS2's half angle (which the PS2 uses for both pairs of planes); never narrower than needed.
void halfAngles(float dValX, float dValY, float psHalf, float &sideHalf, float &topHalf);

// While one that is on is alive, the effects' sprites drawn in player 2's half side by side land where the same sprites land
// one above the other: on the whole screen, at its size (VfxRenderer_ReadySteadyGo, drawn once for both players).
class WholeScreen
{
public:
    explicit WholeScreen(bool on);
    ~WholeScreen();
    WholeScreen(const WholeScreen &) = delete;
    WholeScreen &operator=(const WholeScreen &) = delete;
    static bool on();

private:
    bool m_before;
};
// One above the other, the halves meet in the screen's middle, and their y centres are a quarter of its lines from it: Europe's own
// numbers (128; 64). The USA game cut at line 112 of 240, with centres at 56, which left player 1 the smaller picture (109 lines
// against 126; user report, 2027-01-02), while its map, signs and frame offset were already placed for a cut at 120.
constexpr int kSecondHalfTop = kScreenLines / 2;
constexpr float kSecondViewDown = static_cast<float>(kScreenLines) / 4.0f;

// View3dInitViewconeReject: the view cone's half width and height (negative, in the window's units: 160 pixels across
// half a 4:3 screen at the projection distance) for a half side by side, from the window's width.
void viewCone(int16_t windowWidth, int16_t &halfX, int16_t &halfY);
// SetFrameWindow: the scissor of a window (0, 1, 2; 3 and 4) side by side; returns false if the setting is off or not split.
bool scissor(int window, int &x1, int &y1, int &x2, int &y2);
// Called by SetFrameWindow each time a window is made current: notices the setting changing mid-race (the view cone
// is cached per window and must be rebuilt).
void frameWindow(int window);

} // namespace rc::split
