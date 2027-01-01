// Widescreen (rc_settings.h: aspect, hud): Hor+ 3D and the 2D layer scaled back to the right shape.
//
// 3D: the game's x projection scales (Rdr_SetupCamera's dValX, shape.cpp's alpha camera, VfxSetupCameraMatrix's
// effects scale) are multiplied by hscale = (4/3) / aspect and the culling planes widened to match (rdr.cpp, display.cpp),
// so the vertical view stays as on the PS2 and the horizontal view widens. The picture is presented at the aspect.
//
// 2D: the game still draws its 640-wide 2D layer, which the wider presentation stretches. A scope around each HUD or
// 2D drawing function scales the x of every vertex it wrote to the 2D packet by hscale about an anchor: the HUD corners
// about the screen's corners (pinned to the edges), menus, text and sprites about the centre (pillarboxed). A UI scope
// leaves full-screen backgrounds and fades (edge to edge, 200+ lines high) filling the screen. Only the outermost scope
// applies. In split screen each half's HUD is corrected toward the screen's sides the same way.
//
// HUD and menu scale (rc_settings.h hudScale, menuScale): the same scopes also shrink x and y, the HUD's elements toward
// their anchor's edge or corner (in split screen, of their own half), the menus (and the race's other 2D: the HUD
// scale) toward the centre. Menus' clip rectangles follow (menuScissor).
//
// Vertical split screen (rc_split.h): the same scopes move each half's HUD from the PS2's top or bottom half to the
// left or right half (player 1's mirrored to the left edge, the map to the bottom of the line between the halves),
// then apply the widescreen correction (kept on there) and the HUD scale toward the new corner.
#pragma once

#include <cstdint>

class PS2Runtime;

namespace rc::widescreen {

// The horizontal half angle (radians) that keeps the vertical view of `half` at 4:3 and widens it to the aspect.
float widenHalfAngle(float half);

class AnchorScope
{
public:
    // Panel: a menu page's own panel at a side of the screen (the Track Editor's): Ui's settings (the menus' correction
    // and scale), placed toward its anchor as the HUD is.
    // Point: something of the scene (a name above a car), wherever toPoint says.
    enum Kind : uint8_t { Hud, Ui, Panel, Point };
    // An anchor (render/gfx/tags.h HudAnchor), or kAuto: the HUD scale toward the screen's (or the half's) edge or
    // corner nearest the element, the widescreen scale about the centre.
    static constexpr uint32_t kAuto = 11;
    explicit AnchorScope(uint32_t anchor, Kind kind = Hud);
    ~AnchorScope();
    AnchorScope(const AnchorScope &) = delete;
    AnchorScope &operator=(const AnchorScope &) = delete;
    // The element is placed by this rectangle (1/16 pixels) instead of the box of all it drew: the map, whose car blips
    // reach past its edges (NOTES "Side by side: the map moved with the cars").
    void placeBy(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
    {
        m_own[0] = x0, m_own[1] = y0, m_own[2] = x1, m_own[3] = y1;
        m_hasOwn = true;
    }
    // In a quarter: at the whole screen's size, from its anchor at the quarter's top edge.
    void fullSize() { m_fullSize = m_quarter >= 0; }
    // A Point: this much of the element's box (0 its left or top, 1 its right or bottom) goes to this place (GS pixels), at this scale.
    void toPoint(float x, float y, float scale, float partX, float partY) { m_point[0] = x, m_point[1] = y, m_point[2] = scale, m_point[3] = partX, m_point[4] = partY; }
    // In a quarter: an element of the right side moved by dx pixels to the left side, and anchored there.
    void toLeft(float dx) { m_toLeft = m_quarter >= 0, m_leftDx = dx * 16.0f; }

private:
    friend void packetSending();
    friend void packetSent();
    void toQuarter(float &kx, float &bx, float &ky, float &by) const;
    void apply(); // the vertices written since the scope opened (or since the packet was last sent)
    bool m_on = false, m_counted = false, m_widescreen = false, m_split = false, m_sideBySide = false;
    int m_menuRow = 0;
    int m_quarter = -1; // three or four pictures (rc_split.h): the view whose quarter this 2D belongs to, else -1
    int m_half = -1; // side by side: the half the HUD is drawn for (mainVarG.iWhichSplitScreen), -1 for the Ui
    Kind m_kind = Hud;
    float m_scale = 1.0f; // HUD or menu scale
    uint32_t m_anchor = 0, m_buffer = 0;
    int32_t m_tag = -1, m_start = 0;
    bool m_hasOwn = false, m_toLeft = false, m_fullSize = false;
    float m_leftDx = 0.0f, m_point[5] = {2048.0f, 2048.0f, 1.0f, 0.5f, 0.5f};
    int32_t m_own[4] = {};
};

// Menus drawn inside this scale toward the screen's top (-1), centre (0) or bottom (1): the key hints under a menu
// (AMenuDisplayOptions) stay at the bottom.
struct MenuRowScope
{
    explicit MenuRowScope(int row);
    ~MenuRowScope();
    int m_saved;
};

// GfxP2_RenderDmaSendActual: the open scope's vertices are placed before the packet goes, and it continues in the
// next buffer.
void packetSending();
void packetSent();

// AMenuRectClipStart: a menu's clip rectangle (pixels from the menus' 2D origin) moved with its contents; false if
// nothing changes.
bool menuScissor(int32_t &x1, int32_t &y1, int32_t &x2, int32_t &y2);

// The race's full-screen menus (PauseMenuProcess: the pause menu and its pages, the results, the cup ranking, the
// confirm boxes) are drawn inside this: in a split-screen race they are placed on the whole screen, the rest of the 2D
// (each half's HUD) in its half.
struct RaceMenuScope
{
    RaceMenuScope();
    ~RaceMenuScope();
};

// Full-screen 4:3 pictures: the startup screens (BackdropDoInitialScreens) and any movie (mpegOnInterruptPLAY to
// mpegOnInterruptTERM: the intro and the loading movies). While either is on, the window shows the picture at 4:3 with
// black bars whatever the aspect setting: they are fixed pictures, not a view the game widens.
enum class Picture { StartupScreens, Movie };
void fourThree(Picture which, bool on);
// The game's own picture is now the one on screen (GfxP2_SwapBuffers).
void pictureSwapped();

} // namespace rc::widescreen
