// Widescreen (rc_widescreen.h), ported from the exp/quick-dirty experiment (EXPERIMENT.md sections 1, rounds 2-4).
#include "rc_decomp.h"
#include "rc_settings.h"
#include "rc_widescreen.h"
#include "rc_split.h"
#include "rc_players.h"
#include "rc_draw2d.h"
#include "../render/gfx/draw2d_record.h"
#include "runtime/ps2_display_options.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rc::widescreen {

namespace {
template <typename T>
T &at(uint32_t address) { return *static_cast<T *>(guest_host(address)); }
} // namespace

namespace {
bool g_showing[2] = {};
bool g_fourThree = false;
void showFourThree(bool on)
{
    g_fourThree = on;
    // Europe's 240 lines lie 8 down in its 256 (kMovieTop, backdrop.cpp's kTop): the bars go, as its shape does (pictureTall).
    ps2_host_display::setKeepFourThree(on, pictureTall() == 1.0f ? 0.0f : 8.0f / static_cast<float>(kScreenLines));
}
} // namespace

void fourThree(Picture which, bool on)
{
    g_showing[static_cast<int>(which)] = on;
    if (on)
        showFourThree(true); // off again in pictureSwapped: the last of them stays on screen until the game's own picture
}

void pictureSwapped()
{
    if (g_fourThree && !g_showing[0] && !g_showing[1])
        showFourThree(false);
}

float widenHalfAngle(float half)
{
    return std::atan(std::tan(half) / settings::hscale());
}

namespace {
// GS coordinates in 12.4 fixed point: the screen's left edge, centre and right edge (the 2D offset is 2048 - 320), and
// its top (the menus' 2D origin and the frame's first line: the HUD's origin is 8 lines lower in USA), vertical centre
// (the line between a split screen's halves: the 3D scissors end the top half at line 0x70, Europe 0x80) and half height.
constexpr int32_t kLeftX = 0x6c0 << 4, kCentreX = 0x800 << 4, kRightX = (0x6c0 + 640) << 4;
constexpr int32_t kScreenTopY = 0x780 << 4, kHalfLines = (kScreenLines / 2) << 4, kCentreY = kScreenTopY + kHalfLines;
constexpr uint32_t kAuto = 11; // AnchorScope::kAuto

int32_t anchorX(uint32_t anchor)
{
    switch (anchor)
    {
    case 1: case 7: case 9: return kLeftX;    // left, top left, bottom left
    case 2: case 8: case 10: return kRightX;  // right, top right, bottom right
    case 3: case 4: case 5: case kAuto: return kCentreX; // top, bottom, centre (auto: widescreen about the centre)
    default: return 0;                        // stretch, none
    }
}

// -1 top, 0 middle, 1 bottom of the region.
int anchorRow(uint32_t anchor)
{
    switch (anchor)
    {
    case 3: case 7: case 8: return -1;
    case 4: case 9: case 10: return 1;
    default: return 0;
    }
}

struct Walker
{
    uint32_t buffer;
    int32_t end;
    float kx = 1.0f, bx = 0.0f, ky = 1.0f, by = 0.0f; // x' = kx x + bx, y' = ky y + by

    uint64_t *qw(int32_t i) const { return static_cast<uint64_t *>(guest_host(buffer + static_cast<uint32_t>(i) * 16u)); }

    bool measure = false;
    mutable int32_t minX = 0x10000, maxX = -1, minY = 0x10000, maxY = -1;

    void fix(uint64_t &low) const
    {
        const int32_t x = static_cast<int32_t>(low & 0xffffu);
        const int32_t y = static_cast<int32_t>((low >> 32) & 0xffffu);
        if (measure)
        {
            minX = std::min(minX, x);
            maxX = std::max(maxX, x);
            minY = std::min(minY, y);
            maxY = std::max(maxY, y);
            return;
        }
        const int32_t nx = rd::draw2d::place(kx, static_cast<float>(x), bx).fixed, ny = rd::draw2d::place(ky, static_cast<float>(y), by).fixed;
        low = (low & ~0x0000ffff0000ffffull) | static_cast<uint64_t>(nx) | (static_cast<uint64_t>(ny) << 32);
    }

    // Returns the quadword after the tag's data.
    int32_t tag(int32_t index, int32_t first) const
    {
        const uint64_t t0 = qw(index)[0], t1 = qw(index)[1];
        const int32_t nloop = static_cast<int32_t>(t0 & 0x7fffu);
        const uint32_t flg = static_cast<uint32_t>(t0 >> 58) & 3u;
        int32_t nreg = static_cast<int32_t>(t0 >> 60) & 0xf;
        if (nreg == 0)
            nreg = 16;
        const int32_t data = index + 1;
        if (flg == 1)
            return data + (nloop * nreg + 1) / 2;
        if (flg >= 2)
            return data + nloop;
        const int32_t total = nloop * nreg;
        for (int32_t q = std::max(first, data); q < data + total && q < end; ++q)
        {
            const uint32_t r = static_cast<uint32_t>(t1 >> (4 * ((q - data) % nreg))) & 0xfu;
            uint64_t *p = qw(q);
            if (r == 4 || r == 5 || r == 0xc || r == 0xd)
                fix(p[0]);
            else if (r == 0xe)
            {
                const uint32_t a = static_cast<uint32_t>(p[1] & 0xffu);
                if (a == 4 || a == 5 || a == 0xc || a == 0xd)
                    fix(p[0]);
            }
        }
        return data + total;
    }
};

int g_scopeDepth = 0;              // active or blocking anchor scopes open
int g_raceMenu = 0;                // RaceMenuScopes open
int g_menuRow = 0;                 // MenuRowScope: where the menus scale toward (-1 top, 0 centre, 1 bottom)
AnchorScope *g_outermost = nullptr; // the scope that applies (for a packet sent inside it)

bool splitScreen() { return at<uint8_t>(sym::mainVarG + 0x368u) != 0 && !split::inTrackEditor(); }
// A race's own 2D (not the front end, whose loop runs with status 0, nor a race's full-screen menus).
bool raceNonMenu() { return static_cast<uint32_t>(G(mainVarG).status) != 0u && g_raceMenu == 0; }

// A scale s about a point a after the widescreen scale h about w: x' = s (w + (x - w) h) + a (1 - s).
void compose(float &k, float &b, float h, float w, float s, float a)
{
    k = s * h;
    b = s * w * (1.0f - h) + a * (1.0f - s);
}

// Vertical split screen (rc_split.h): an element of a half's HUD, measured in w, moved from the PS2's top or bottom
// half to the left or right half and then scaled (hs widescreen, s HUD) toward its new anchor. Player 1's half (the top
// one) is mirrored into the left half: what sat at its right edge goes to the screen's left edge, what sat at its left
// edge to the line between the halves, so both players' panels and speeds are at the screen's outer edges. The map
// (one element across the line between the PS2's halves) goes to the bottom of the line between the new halves. Each
// element keeps its distance from the edge it was anchored to; the race's other 2D (Ui) keeps its place relative to
// its half's centre.
void sideBySideMap(Walker &w, bool hud, int half, uint32_t anchor, float hs, float s)
{
    const int32_t top = kCentreY - kHalfLines, bottom = kCentreY + kHalfLines, gap = 0; // the halves meet (rc_split.cpp)
    const int32_t midX = (w.minX + w.maxX) / 2, midY = (w.minY + w.maxY) / 2;
    // The map (HudBottomLeft, drawn once, across the PS2's line; also while it slides in).
    const bool across = hud && anchor == 9;
    // Player 1's half on the PS2: the HUD's by the player it is drawn for (a panel sliding in at the start crosses the
    // line), other 2D by where it is.
    const bool first = half >= 0 ? half == 0 : midY < kCentreY;
    // Player 2's HUD: in USA 8 lines higher in its half than player 1's in its own (the HUD's origin is 8 lines below
    // the frame's top, player 2's panel 0x70 lines below that, the halves meet 0x78 down); Europe's 0x80 is the half.
    constexpr int32_t kSecondLift = RC_VERSION_EU ? 0 : 8 << 4;
    const int32_t srcTop = first ? top : kCentreY - kSecondLift, srcBottom = first ? kCentreY : bottom - kSecondLift;
    const int32_t left = first ? kLeftX : kCentreX + gap, right = first ? kCentreX - gap : kRightX;
    float dx, dy, ax, ay;
    if (across)
    {
        // The map: centred on the line, its bottom 8 lines above the screen's.
        dx = static_cast<float>(kCentreX - midX);
        dy = static_cast<float>(bottom - (8 << 4) - w.maxY);
        ax = static_cast<float>(kCentreX);
        ay = static_cast<float>(bottom);
    }
    else
    {
        int col = 0, row = 0;
        if (hud)
        {
            const int32_t x = anchorX(anchor);
            col = x == kLeftX ? -1 : x == kRightX ? 1 : 0;
            row = anchorRow(anchor);
            if (anchor == kAuto)
            {
                const int32_t third = (kRightX - kLeftX) / 3, rowThird = (srcBottom - srcTop) / 3;
                col = midX < kLeftX + third ? -1 : midX > kRightX - third ? 1 : 0;
                row = midY < srcTop + rowThird ? -1 : midY > srcBottom - rowThird ? 1 : 0;
                // The weapon (at an edge; the PS2 put player 2's in the lower part of its half): at the top, by the
                // line between the halves, for both players.
                if (col != 0)
                    row = -1;
            }
        }
        const int32_t g = col < 0 ? w.minX - kLeftX : kRightX - w.maxX; // the distance from its edge
        const int target = first ? -col : col;
        if (col == 0)
        {
            ax = static_cast<float>(left + right) * 0.5f;
            dx = ax - static_cast<float>(kCentreX);
        }
        else if (target < 0)
        {
            ax = static_cast<float>(left);
            dx = static_cast<float>(left + g - w.minX);
        }
        else
        {
            ax = static_cast<float>(right);
            dx = static_cast<float>(right - g - w.maxX);
        }
        const float srcRow = row < 0 ? static_cast<float>(srcTop) : row > 0 ? static_cast<float>(srcBottom) : static_cast<float>(srcTop + srcBottom) * 0.5f;
        ay = row < 0 ? static_cast<float>(top) : row > 0 ? static_cast<float>(bottom) : static_cast<float>(top + bottom) * 0.5f;
        dy = ay - srcRow;
        if (hud && anchor == kAuto && col != 0)
        {
            // The weapon box's place for each player (hudVarG.iPickupY: player 1's 0x1c, player 2's 200, Europe 0xe8):
            // player 2's goes up to player 1's height.
            const int32_t y1 = at<int32_t>(sym::hudVarG + 0x8cu), y2 = at<int32_t>(sym::hudVarG + 0x90u);
            dy = first ? 0.0f : static_cast<float>((y1 - y2) << 4);
        }
    }
    // x' = ax + (x + dx - ax) hs s, y' = ay + (y + dy - ay) s
    w.kx = hs * s;
    w.bx = ax * (1.0f - w.kx) + dx * w.kx;
    w.ky = s * pictureTall();
    w.by = ay * (1.0f - w.ky) + dy * w.ky;
}

// The one map of three or four pictures, drawn with the last: with four in the middle of the screen, where the quarters meet;
// with three in the middle of the free quarter, half as large again.
void sharedMap(Walker &w, float hs, float s)
{
    const bool free = players::views() == 3;
    float x = 2048.0f * 16.0f, y = 2048.0f * 16.0f;
    if (free)
    {
        split::quarterPlace(3, x, y);
        x += 74.0f * 16.0f; // the race's order is at its left (hud.cpp)
    }
    const float size = s * (free ? 1.4f : 1.0f);
    w.kx = hs * size;
    w.bx = x - static_cast<float>(w.minX + w.maxX) * 0.5f * w.kx;
    w.ky = size * pictureTall();
    w.by = y - static_cast<float>(w.minY + w.maxY) * 0.5f * w.ky;
}

// Test aid (RC_HUD_PLACE=1): a line when a HUD element's place (scale and offset, 1/16 pixels) is not the one it had.
void logPlace(const Walker &w, uint32_t anchor, int half)
{
    static const bool on = [] { const char *v = std::getenv("RC_HUD_PLACE"); return v && *v == '1'; }();
    if (!on)
        return;
    static float last[12][players::kMaxViews][4] = {};
    const float now[4] = {w.kx, w.bx, w.ky, w.by};
    float(&was)[4] = last[std::min(anchor, 11u)][std::clamp(half, 0, players::kMaxViews - 1)];
    if (std::equal(now, now + 4, was))
        return;
    std::copy(now, now + 4, was);
    std::printf("[hud-place] time %d anchor %u half %d slide %d box %d %d %d %d place %.4f %.2f %.4f %.2f\n", at<int32_t>(sym::mainVarG + 0x1cu), anchor,
                half, at<int16_t>(sym::hudVarG + 0x1cu), w.minX, w.maxX, w.minY, w.maxY, w.kx, w.bx, w.ky, w.by);
}

} // namespace

RaceMenuScope::RaceMenuScope() { ++g_raceMenu; }
RaceMenuScope::~RaceMenuScope() { --g_raceMenu; }
MenuRowScope::MenuRowScope(int row) : m_saved(g_menuRow) { g_menuRow = row; }
MenuRowScope::~MenuRowScope() { g_menuRow = m_saved; }

AnchorScope::AnchorScope(uint32_t anchor, Kind kind) : m_kind(kind), m_anchor(anchor)
{
    if (g_scopeDepth > 0)
        return;
    // Split screen (mainVarG.splitScreen, +0x368): each half's HUD is corrected toward the screen's sides as the single
    // player's is (0.5 stage 4; before, a horizontal split's was left stretched). The byte is already set in the front
    // end once two players are chosen, where the menus (the two-player vehicle select) are not a half's; so it counts
    // for the HUD, and for the 2D drawn while a race runs except the race's full-screen menus (RaceMenuScope). The HUD
    // and menu scales apply in split screen too, each half's HUD toward its own half's edges.
    const bool split = splitScreen();
    // Side by side (rc_split.h), the halves' HUD is moved, and the widescreen correction applies again.
    const bool quarters = split && split::quarters();
    const bool sideBySide = split && !quarters && split::raceSideBySide();
    if (kind == Hud)
    {
        m_widescreen = settings::hudAnchor();
        m_scale = settings::hudScale();
        m_split = split && !quarters;
        m_sideBySide = sideBySide;
        if (quarters)
            m_quarter = at<int32_t>(sym::mainVarG + 0x378u);
        m_half = at<int32_t>(sym::mainVarG + 0x378u) != 0 ? 1 : 0; // iWhichSplitScreen
    }
    else
    {
        const bool race = raceNonMenu();
        m_widescreen = settings::uiPillarbox();
        m_scale = race ? settings::hudScale() : settings::menuScale();
        m_split = split && race && kind == Ui && !quarters;
        if (quarters && race && split::view() != 0)
            m_quarter = split::view() - 1;
        m_sideBySide = sideBySide && race && kind == Ui;
        m_menuRow = race ? 0 : g_menuRow;
    }
    if (kind != Point && !m_widescreen && m_scale >= 1.0f && !m_sideBySide && m_quarter < 0 && pictureTall() == 1.0f)
        return;
    if (anchorX(anchor) == 0)
        return;
    const sGfxP2 &gfx = G(gGfxP2);
    m_on = m_counted = true;
    ++g_scopeDepth;
    g_outermost = this;
    m_buffer = gfx.pDmaBuff.address;
    m_tag = gfx.gifTagIdx;
    m_start = gfx.buffIdx;
    draw2d::begin();
}

// Three or four pictures (rc_split.h): the single player's 2D, placed as on the whole screen, then at half size about the
// centre of its quarter.
void AnchorScope::toQuarter(float &kx, float &bx, float &ky, float &by) const
{
    float x, y;
    split::quarterPlace(m_quarter, x, y);
    if (m_fullSize)
    {
        const float edge = static_cast<float>(anchorX(m_anchor) - kCentreX); // kept to its own side's edge
        bx += x - 2048.0f * 16.0f - edge * 0.5f;
        by += y - 2048.0f * 16.0f + static_cast<float>(kHalfLines) * 0.5f;
        return;
    }
    kx *= 0.5f;
    bx = x + (bx - 2048.0f * 16.0f) * 0.5f;
    ky *= 0.5f;
    by = y + (by - 2048.0f * 16.0f) * 0.5f;
}

void AnchorScope::apply()
{
    const sGfxP2 &gfx = G(gGfxP2);
    if (gfx.pDmaBuff.address != m_buffer || gfx.buffIdx < m_start)
        return; // the packet was sent inside the scope (and not through packetSending)
    Walker w{m_buffer, gfx.buffIdx};
    const auto walk = [&]
    {
        int32_t pos = m_start;
        if (m_tag != -1 && m_tag < m_start)
            pos = w.tag(m_tag, m_start);
        for (int guard = 0; pos < w.end && guard < 100000; ++guard)
            pos = w.tag(pos, pos + 1);
    };
    w.measure = true;
    walk();
    w.measure = false;
    // The native draws (rc_draw2d.h) have their box already, and take the place as it is; packets are rewritten.
    const draw2d::Box &drawn = draw2d::box();
    w.minX = std::min(w.minX, drawn.minX);
    w.maxX = std::max(w.maxX, drawn.maxX);
    w.minY = std::min(w.minY, drawn.minY);
    w.maxY = std::max(w.maxY, drawn.maxY);
    const auto putInPlace = [&]
    {
        if (m_kind == Hud)
            logPlace(w, m_anchor, m_quarter >= 0 ? m_quarter : m_half);
        walk();
        draw2d::place(w.kx, w.bx, w.ky, w.by);
    };
    if (w.maxX < 0)
        return;
    // Outside the screen as drawn (the front end's version number "0.13R-NTSC" above the top, the HUD's "." that sets
    // up the font, panels before they slide in): left where it is, so no scale brings it into view.
    if (w.maxX <= kLeftX || w.minX >= kRightX || w.maxY <= kScreenTopY || w.minY >= kCentreY + kHalfLines)
        return;
    if (m_hasOwn)
    {
        w.minX = m_own[0];
        w.minY = m_own[1];
        w.maxX = m_own[2];
        w.maxY = m_own[3];
    }
    const bool wide = w.maxX - w.minX >= (620 << 4);
    // A full-screen background or fade (edge to edge, most of the height): kept filling. A wide menu border or panel
    // is pillarboxed with its text.
    if (m_kind == Ui && wide && w.maxY - w.minY >= (200 << 4))
        return;
    const float hs = m_widescreen ? settings::hscale() : 1.0f;
    // A bar across the whole screen (the split screen's divider, say) keeps its width; only the widescreen scale.
    const float s = m_kind == Ui && wide ? 1.0f : m_scale;
    if (m_kind == Point)
    {
        w.kx = m_point[2] * hs;
        w.ky = m_point[2] * pictureTall();
        w.bx = m_point[0] * 16.0f - w.kx * (static_cast<float>(w.minX) + static_cast<float>(w.maxX - w.minX) * m_point[3]);
        w.by = m_point[1] * 16.0f - w.ky * (static_cast<float>(w.minY) + static_cast<float>(w.maxY - w.minY) * m_point[4]);
        putInPlace();
        return;
    }
    if (m_sideBySide)
    {
        sideBySideMap(w, m_kind == Hud, m_half, m_anchor, hs, s);
        putInPlace();
        return;
    }
    if (hs >= 1.0f && s >= 1.0f && pictureTall() == 1.0f && m_quarter < 0)
        return;
    int32_t wsAnchor = anchorX(m_anchor);
    if (m_split && m_anchor == kAuto)
    {
        // Split screen: the weapon is at each half's side (one-player's is in the middle), so it keeps to that side.
        const int32_t third = (kRightX - kLeftX) / 3, midX = (w.minX + w.maxX) / 2;
        wsAnchor = midX < kLeftX + third ? kLeftX : midX > kRightX - third ? kRightX : kCentreX;
    }
    // The region the element scales within: the screen, or in split screen the half it is in (for one across the
    // line between them, as the map is, toward that line).
    int32_t top = kCentreY - kHalfLines, bottom = kCentreY + kHalfLines;
    const int32_t midY = (w.minY + w.maxY) / 2;
    const bool across = m_split && w.minY < kCentreY - (8 << 4) && w.maxY > kCentreY + (8 << 4);
    if (m_split && !across)
        (midY < kCentreY ? bottom : top) = kCentreY;
    float ax, ay, seenX = 0.0f, seenY = 0.0f;
    if (m_kind == Ui)
    {
        ax = static_cast<float>(kCentreX);
        const int row = m_split ? 0 : m_menuRow;
        ay = row < 0 ? static_cast<float>(top) : row > 0 ? static_cast<float>(bottom) : static_cast<float>(top + bottom) * 0.5f;
    }
    else
    {
        int row = anchorRow(m_anchor);
        int32_t x = wsAnchor;
        if (m_anchor == kAuto)
        {
            // From where it is: the nearest edge in thirds of the screen and of the region.
            const float midX = static_cast<float>(wsAnchor) + (static_cast<float>(w.minX + w.maxX) * 0.5f - static_cast<float>(wsAnchor)) * hs;
            const float third = static_cast<float>(kRightX - kLeftX) / 3.0f;
            x = midX < static_cast<float>(kLeftX) + third ? kLeftX : midX > static_cast<float>(kRightX) - third ? kRightX : kCentreX;
            const float rowThird = static_cast<float>(bottom - top) / 3.0f;
            row = static_cast<float>(midY) < static_cast<float>(top) + rowThird ? -1 : static_cast<float>(midY) > static_cast<float>(bottom) - rowThird ? 1 : 0;
        }
        if (across)
            row = 0; // toward the line between the halves
        if (m_toLeft)
            x = wsAnchor = kLeftX;
        ax = static_cast<float>(x);
        ay = row < 0 ? static_cast<float>(top) : row > 0 ? static_cast<float>(bottom) : static_cast<float>(top + bottom) * 0.5f;
        // The HUD scale goes toward the edges that are seen: the frame is 2048 -/+ half its lines and the window leaves out about
        // 3 lines and 9 pixels of it at each side, twice that in a quarter's own measure (from its middle). Nothing at 100%.
        const int32_t unseen = m_fullSize ? 4 << 4 : m_quarter >= 0 ? 7 << 4 : 3 << 4, side = m_fullSize ? 9 << 4 : m_quarter >= 0 ? 18 << 4 : 0;
        if (row < 0 && top == kCentreY - kHalfLines)
            seenY = static_cast<float>((2048 << 4) - kHalfLines + unseen) - ay;
        else if (row > 0 && bottom == kCentreY + kHalfLines)
            seenY = static_cast<float>((2048 << 4) + kHalfLines - unseen) - ay;
        seenX = static_cast<float>(x == kLeftX ? side : x == kRightX ? -side : 0);
    }
    compose(w.kx, w.bx, hs, static_cast<float>(wsAnchor), s, ax);
    compose(w.ky, w.by, 1.0f, 0.0f, s * pictureTall(), ay); // Europe's shape (rc_decomp.h)
    w.bx += seenX * (1.0f - s);
    w.by += seenY * (1.0f - s);
    if (m_toLeft)
        w.bx += m_leftDx * w.kx;
    if (m_quarter >= 0 && m_kind == Hud && m_anchor == 9)
        sharedMap(w, hs, s);
    else if (m_quarter >= 0)
        toQuarter(w.kx, w.bx, w.ky, w.by);
    putInPlace();
}

AnchorScope::~AnchorScope()
{
    if (m_counted)
        --g_scopeDepth;
    if (!m_on)
        return;
    if (g_outermost == this)
        g_outermost = nullptr;
    apply();
    draw2d::end();
}

void packetSending()
{
    if (g_outermost)
        g_outermost->apply();
}

void packetSent()
{
    draw2d::packetSent();
    if (AnchorScope *s = g_outermost)
    {
        const sGfxP2 &gfx = G(gGfxP2);
        s->m_buffer = gfx.pDmaBuff.address;
        s->m_start = gfx.buffIdx;
        s->m_tag = -1;
    }
}

bool menuScissor(int32_t &x1, int32_t &y1, int32_t &x2, int32_t &y2)
{
    if (g_scopeDepth > 0 || (splitScreen() && raceNonMenu()))
        return false;
    const float hs = settings::uiPillarbox() ? settings::hscale() : 1.0f;
    const float s = raceNonMenu() ? settings::hudScale() : settings::menuScale();
    if (hs >= 1.0f && s >= 1.0f && pictureTall() == 1.0f)
        return false;
    // The scissor is in pixels from the menus' 2D origin (0x6c0, 0x780).
    float kx, bx, ky, by;
    compose(kx, bx, hs, static_cast<float>(kCentreX), s, static_cast<float>(kCentreX));
    const float ay = g_menuRow < 0 ? static_cast<float>(kCentreY - kHalfLines) : g_menuRow > 0 ? static_cast<float>(kCentreY + kHalfLines) : static_cast<float>(kCentreY);
    compose(ky, by, 1.0f, 0.0f, s * pictureTall(), raceNonMenu() ? static_cast<float>(kCentreY) : ay);
    const auto mapX = [&](int32_t v) { return (kx * static_cast<float>((v + 0x6c0) << 4) + bx) / 16.0f - 0x6c0; };
    const auto mapY = [&](int32_t v) { return (ky * static_cast<float>((v + 0x780) << 4) + by) / 16.0f - 0x780; };
    x1 = static_cast<int32_t>(std::floor(mapX(x1)));
    y1 = std::max(0, static_cast<int32_t>(std::floor(mapY(y1))));
    x2 = static_cast<int32_t>(std::ceil(mapX(x2)));
    y2 = std::min(kScreenLines, static_cast<int32_t>(std::ceil(mapY(y2))));
    return true;
}

} // namespace rc::widescreen
