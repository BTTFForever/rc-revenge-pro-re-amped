// Decompiled from HUDSYS.c: the race HUD. HudTask runs every 40 ms (the flash counter, the ready-steady-go count and
// the slide-in); HudPanel draws a player's panel each frame: position and lap times (top right), the speedometer
// (bottom right), the map with a blip per car (bottom left), the wrong-way and lost signs and the weapon held
// (middle). The sprites go straight into GFX_P2's packet buffer as two triangles (six GIF "packed" vertices: texture
// coordinates, Q, colour, position, depth), every third vertex kicking a triangle, as SPRITE.c does.
//
// Written from the instructions (Ghidra's C was used for the sprite functions' vertex order, checked against them).

#include "rc_settings.h" // enhanced recomp: widescreen
#include "../rc_frame_tick.h"
#include "../rc_realtime.h"
#include "../rc_exact_pos.h" // enhanced recomp: what the whole-unit positions cut off
#include "../rc_vfx_pace.h"
#include "../rc_ui_pace.h"
#include "../rc_online.h"
#include "../rc_players.h"
#include "../rc_split.h"
#include "rc_draw2d.h"
#include "rc_padfx.h"
#include "rc_widescreen.h"
#include "hud_fuzz.h"
#include "runtime/ps2_input_bindings.h"
#include "weapon.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>

namespace rc {

void ResTypeSetConstructDaemon(ptr32<char> pType, uint32 constructDaemon, int16 options); // res.cpp
void ResTypeUnSetConstructDaemon(ptr32<char> pType);                                       // res.cpp
void FontSet(ptr32<font> pFont);                                                           // font.cpp
void FontSetColour(uint8 red, uint8 green, uint8 blue);                                    // font.cpp
ptr32<char> FontPrint(int16 x, int16 y, ptr32<char> pString);                              // font.cpp
uint32 FontLength(ptr32<char> pString);                                                       // font.cpp
int32_t FontPrintFX(int16 x, int16 y, ptr32<char> pString, uint16 fx, uint16 fxValue);         // font.cpp
void FontCentre(int16 y, ptr32<char> pString);                                             // font.cpp
void GfxP2_TexFX(ptr32<_sGfxTexture> pTex, u32 attrib);                                    // rdr.cpp
void GfxP2_ZWriteEnable();                                                                 // rdr.cpp
float sinf(ee_float x);                                                                    // libm_float.cpp
void VfxPS2SpriteRotated3D(ee_float zOffset);                                              // visfx.cpp
ptr32<_sSingleCamera> GetCameraFromTag(uint32 tag, ptr32<_sCamData> pCameras);             // path.cpp
void sceVu0ApplyMatrix(ptr32<ee_float> dst, ptr32<ee_float> m, ptr32<ee_float> v);         // vifpk.cpp

void HudSprite(ptr32<_sSprite> pSpr, ee_float fX, ee_float fY, uint32 rgb);
void HudSpriteMirror(ptr32<_sSprite> pSpr, ee_float fX, ee_float fY, uint32 rgb);
void HudSpriteHI(ptr32<_sSprite> pSpr, ee_float fX, ee_float fY, uint32 rgb, ee_float otz);
void HudRotSpriteHI(ptr32<_sSprite> pSpr, ee_float fX, ee_float fY, uint32 rgb, ee_float otz, ee_float ang);
void HudWrongWayX(int32 iX, int32 iY, int32 iD);
void HudLost(int32 iX, int32 iY, int32 iD);
void HudFormatNumFont(ptr32<char> pString, int32 lapTime);
void GfxP2_ScissorOnly(int32_t x1, int32_t y1, int32_t x2, int32_t y2); // rdr.cpp
ptr32<char> GetCarText(int32_t carType); // amenu.cpp
void HudTopLeft(ptr32<_sObject> pObj, int8 size, int8 player);
void HudTopRight(ptr32<_sObject> pObj, int8 size, int8 player);
void HudBottomRight(ptr32<_sObject> pObj, int8 size, int8 player);
void HudBottomLeft(ptr32<_sObject> pObj, int8 size, int8 player);
void HudMiddle(ptr32<_sObject> pObj, int8 size, int8 player);

namespace {

using weapon::at;

constexpr uint32_t kHud = sym::hudVarG; // hudVarG
constexpr uint32_t kHudFlash = kHud + 0x1eu, kHudPress = kHud + 0x1fu, kHudSlide = kHud + 0x1cu;
constexpr uint32_t kMainVars = sym::mainVarG, kMainTimer = kMainVars + 0x10u, kMainRaceType = kMainVars + 0x34cu;
constexpr uint32_t kMainLevel = kMainVars + 0x34au, kMainPauseMenu = kMainVars + 0x366u, kMainSplit = kMainVars + 0x368u;
constexpr uint32_t kMainTTBeaten = kMainVars + 0x36bu, kMainWhichSplit = kMainVars + 0x378u, kMainMirror = kMainVars + 0x398u;
constexpr uint32_t kLevelPtr = sym::pLvlG, kFontPtr = sym::fontVarG, kBuff = sym::buff, kFrontEnd = sym::frontEndVarG;
constexpr uint32_t kCameraPtr = (sym::cameraVarG + 0xb70u), kCameraRSG = (sym::cameraVarG + 0xb74u), kObjectList = sym::objectVarG, kNoObjects = (sym::objectVarG + 0x170u);
constexpr uint32_t kAINode = sym::aiNodeVarG, kVsyncInc = (sym::displayVarG + 0x64u), kVfxSprite = (sym::visFxVarG + 0x2720u), kVfxRes = (sym::visFxVarG + 0x6cu);
constexpr uint32_t kSprintf = sym::sprintf, kTimerGet = sym::TimerGet, kReadyGoFade = sym::RevSfxReadyGoFade, kInitialReverb = sym::RevSfxInitialReverb;
constexpr uint32_t kAMenuDisplayPsxKey = sym::AMenuDisplayPsxKey, kTEditBestLap = sym::TEditGetBestLapTimeFromPermSaveBuffer, kResLoad = sym::ResLoad, kHudTask = sym::HudTask;
constexpr uint32_t kTimeTrial = 0x100001feu;
// The 2D origin's y in the GS (2048 less half the screen): 0x788 (1928).
constexpr int32_t kScreenTop = 0x800 - kScreenLines / 2;
const ee_float kScreenTopF = ee_float(static_cast<float>(kScreenTop));

ee_float constant(uint32_t address) { return at<ee_float>(address); }
int16_t slide() { return at<int16_t>(kHudSlide); }
float g_slideRest = 0.0f; // what slide() leaves out of the slide at the frame's time (SlideAtFrame below): the panels move evenly
// Three or four pictures: the left-hand ones have their right-hand panels at the screen's left edge, so every player's are in the
// screen's outer corners and the map in the middle covers none (user, 2027-01-01).
bool leftQuarter() { return split::quarters() && (at<int32_t>(kMainWhichSplit) & 1) == 0; }
// How far to the left a panel whose left edge is at `left` goes to be `margin` from the edge; it slides in from there.
float leftBy(int32_t left, int32_t margin) { return static_cast<float>(margin - left) - 2.0f * (static_cast<float>(slide()) + g_slideRest); }
uint32_t hudRes() { return at<uint32_t>(at<uint32_t>(kLevelPtr) + 0x40u); }

// GIF packed data.
constexpr uint64_t kST01 = 0x3f80000000000000ull, kST11 = 0x3f8000003f800000ull, kST00 = 0, kST10 = 0x3f800000ull;
constexpr uint64_t kOne = 0x3f800000u, kAdc = 0x800000000000ull, kFarZ = 0xffffffu;
constexpr uint64_t kOverlayQ = 0x3f800001u; // enhanced recomp: marks the overlay (rc_settings.h markOverlay)

// Appends vertices to the open GIF tag of the GS packet buffer, opening one (ST, RGBAQ, XYZ2) if there is none.
class Strip
{
public:
    Strip() : m_gfx(G(gGfxP2)), m_buffer(m_gfx.pDmaBuff), m_tag(m_gfx.gifTagIdx) {}

    void vertex(uint64_t st, uint64_t rgbaLow, uint64_t rgbaHigh, uint64_t xy, uint64_t z)
    {
        if (draw2d::native())
        {
            draw2d::vertex(true, st, settings::markOverlay() ? kOverlayQ : kOne, rgbaLow, rgbaHigh, xy, z);
            return;
        }
        if (m_tag == -1)
        {
            uint64_t *tag = quadword(m_gfx.buffIdx);
            tag[0] = 0x3000000000000000ull;
            tag[1] = 0x512;
            m_tag = m_gfx.gifTagIdx = m_gfx.buffIdx;
            m_gfx.buffIdx = m_gfx.buffIdx + 1;
        }
        uint16_t &count = *reinterpret_cast<uint16_t *>(quadword(m_tag));
        const uint16_t n = static_cast<uint16_t>(count + 1);
        count = n;
        uint64_t *q = quadword(m_gfx.buffIdx);
        q[0] = st;
        q[1] = settings::markOverlay() ? kOverlayQ : kOne; // enhanced recomp: texture filter options
        q[2] = rgbaLow;
        q[3] = rgbaHigh;
        q[4] = xy;
        q[5] = n % 3u != 0 ? z | kAdc : z;
        m_gfx.buffIdx = m_gfx.buffIdx + 3;
    }

private:
    uint64_t *quadword(int32_t index) { return reinterpret_cast<uint64_t *>((m_buffer + index).get()); }

    sGfxP2 &m_gfx;
    ptr32<u128> m_buffer;
    int32_t m_tag;
};

struct Colour
{
    uint64_t low, high;
};

Colour colour(uint32_t r, uint32_t g, uint32_t b) { return {r | (static_cast<uint64_t>(g) << 32), b | 0x8000000000ull}; }
Colour colour(uint32_t rgb) { return colour(rgb & 0xffu, (rgb >> 8) & 0xffu, (rgb >> 16) & 0xffu); }

// A GS coordinate (12.4 fixed point) of a float or an integer.
uint64_t coord(ee_float value) { return static_cast<uint64_t>(ee_ftoi(value * ee_float(16.0f))) & 0xffffu; }
uint64_t coord(int32_t value) { return coord(ee_itof(value)); }
uint64_t xy(uint64_t x, uint64_t y) { return x | (y << 32); }

// The depth of an ordering value: (1 - otz) times the function's scale.
uint64_t depth(ee_float otz, uint32_t scaleAddress)
{
    return static_cast<uint64_t>(static_cast<int64_t>(ee_ftoi((ee_float(1.0f) - otz) * constant(scaleAddress))));
}

// The two triangles of a quad: A B C, B C D, with A at texture (0, 1) and D at (1, 0).
void quad(uint64_t a, uint64_t b, uint64_t c, uint64_t d, const Colour (&col)[4], uint64_t z)
{
    Strip strip;
    strip.vertex(kST01, col[0].low, col[0].high, a, z);
    strip.vertex(kST11, col[1].low, col[1].high, b, z);
    strip.vertex(kST00, col[2].low, col[2].high, c, z);
    strip.vertex(kST11, col[1].low, col[1].high, b, z);
    strip.vertex(kST00, col[2].low, col[2].high, c, z);
    strip.vertex(kST10, col[3].low, col[3].high, d, z);
}

void quad(uint64_t a, uint64_t b, uint64_t c, uint64_t d, Colour col, uint64_t z)
{
    const Colour all[4] = {col, col, col, col};
    quad(a, b, c, d, all, z);
}

void print(int32_t x, int32_t y, uint32_t text)
{
    FontPrint(static_cast<int16>(x), static_cast<int16>(y), ptr32<char>(text));
}

void formatTime(uint32_t buffer, int32_t lapTime)
{
    int32_t minutes = ee_div(lapTime, 60000), seconds = ee_div(lapTime, 1000) % 60, tenths = ee_div(lapTime, 100) % 10;
    if (minutes >= 100)
    {
        minutes = 99;
        seconds = 59;
        tenths = 99;
    }
    guest_call(kSprintf, buffer, (sym::sec_rodata + 0x810u), minutes, seconds, tenths); // "%02d:%02d.%1d"
}

} // namespace

void HudSetupClass() {}

void HudInit()
{
    {
        GuestFrame frame(0x10);
        ResTypeSetConstructDaemon(ptr32<char>((sym::sec_sdata + 0x1f0u)), 0, 4);
    }
    ResTypeSetConstructDaemon(ptr32<char>((sym::sec_sdata + 0x1f8u)), 0, 4);
}

void HudTerm()
{
    ResTypeUnSetConstructDaemon(ptr32<char>((sym::sec_sdata + 0x1f0u)));
}

void HudDelete()
{
    guest_call(weapon::kTaskDelete, kHud);
}

// The HUD's task: the flash counter, the slide-in, the ready-steady-go count (a light each second from the moment
// the camera allows it), the press-to-continue countdown once the race is over.
void HudTask(ptr32<void>, tTime time)
{
    {
        GuestFrame frame(0x40);
        at<uint8_t>(kHudFlash) = static_cast<uint8_t>(at<uint8_t>(kHudFlash) + 1);
        const int32_t rsg = at<int32_t>(kHud + 0x70u);
        if (rsg != 0)
        {
            if (rsg < 4)
            {
                const int32_t t = at<int32_t>(kHud + 0x18u) * 7;
                at<int16_t>(kHudSlide) = static_cast<int16_t>(t >> 8);
                at<int32_t>(kHud + 0x18u) = t >> 3;
                if (rc::uipace::logOn())
                    rc::uipace::log("hud-task-slide", at<int16_t>(kHudSlide), static_cast<int32_t>(time));
            }
            if (at<int32_t>(kHud + 0x74u) == 0)
            {
                if (at<int32_t>(kHud + 0x78u) != 0)
                {
                    at<uint32_t>(kHud + 0x74u) = guest_call<uint32_t>(kTimerGet, kMainTimer);
                    guest_call(kReadyGoFade, -10, 30);
                    guest_call(kInitialReverb, static_cast<uint32_t>(at<uint8_t>(kMainSplit)));
                }
            }
            else
            {
                const uint32_t now = guest_call<uint32_t>(kTimerGet, kMainTimer);
                const int32_t count = 5 - ee_div(static_cast<int32_t>(now - at<uint32_t>(kHud + 0x74u)), 1000);
                if (at<int32_t>(kHud + 0x70u) != count)
                {
                    at<int32_t>(kHud + 0x70u) = count;
                    if (count > 0 && at<uint32_t>(kCameraRSG) != 0)
                        VfxAddNew(ptr32<_sObject>(at<uint32_t>(at<uint32_t>(kCameraPtr) + 0xacu)), 4 - count, 0, 0x1f);
                }
            }
        }
        if (at<int32_t>(kMainVars) == 0x20 && at<uint8_t>(kHudPress) != 0)
            at<uint8_t>(kHudPress) = static_cast<uint8_t>(at<uint8_t>(kHudPress) - 1);
        at<int32_t>(kHud + 4u) = time + 40;
    }
    guest_call(weapon::kTaskCachedInsert, kHud); // a tail call
}

void HudCreate()
{
    GuestFrame frame(0x20);
    guest_call(weapon::kTaskSet, kHud, kHudTask, 1, 0);
    guest_call(weapon::kTaskCachedInsert, kHud);
    at<int32_t>(kHud + 0x18u) = 0x4000;
    at<int16_t>(kHudSlide) = 0x200;
    at<int32_t>(kHud + 0x70u) = at<int32_t>(kMainVars) == 0x10 ? 0 : 5;
    at<uint8_t>(kHudPress) = 0x78;
    at<int32_t>(kHud + 0x74u) = 0;
    at<int32_t>(kHud + 0x78u) = 0;
    if (at<uint8_t>(kMainSplit) != 0 && !players::quarters())
    {
        at<int32_t>(kHud + 0x8cu) = 0x1c;
        at<int32_t>(kHud + 0x90u) = 200;
        at<int32_t>(kHud + 0x88u) = 0x2c;
        at<int32_t>(kHud + 0x84u) = 0x2c;
    }
    else
    {
        at<int32_t>(kHud + 0x8cu) = 0x1c;
        at<int32_t>(kHud + 0x84u) = 0x140;
    }
}

void HudFormatLapTime(ptr32<char> pString, int32 lapTime) { formatTime(pString.address, lapTime); }
void HudFormatNumFont(ptr32<char> pString, int32 lapTime) { formatTime(pString.address, lapTime); }

void HudTopLeft(ptr32<_sObject>, int8, int8)
{
    FontSet(ptr32<font>(at<uint32_t>(hudRes() + 0x4cu)));
}

// A sprite at (fX, fY): width doubled, height to 127, at the far depth.
void HudSprite(ptr32<_sSprite> pSpr, ee_float fX, ee_float fY, uint32 rgb)
{
    const rc::widescreen::AnchorScope uiScope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Ui); // widescreen: menus and 2D pillarboxed
    const uint32_t width = (static_cast<uint32_t>(pSpr->width) << 1) & 0xffu, height = pSpr->height & 0x7fu;
    const ee_float x = fX + ee_float(1728.0f), y = fY + kScreenTopF;
    GfxP2_TexFX(pSpr->pTextureHandle, rgb >> 24);
    const uint64_t x0 = coord(x), y0 = coord(y);
    const uint64_t x1 = coord(x + ee_itof(static_cast<int32_t>(width))), y1 = coord(y + ee_itof(static_cast<int32_t>(height)));
    quad(xy(x0, y0), xy(x1, y0), xy(x0, y1), xy(x1, y1), colour(rgb), kFarZ);
}

// As HudSprite, extending to the left (the mirrored map).
void HudSpriteMirror(ptr32<_sSprite> pSpr, ee_float fX, ee_float fY, uint32 rgb)
{
    const rc::widescreen::AnchorScope uiScope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Ui); // widescreen: menus and 2D pillarboxed
    const uint32_t width = (static_cast<uint32_t>(pSpr->width) << 1) & 0xffu, height = pSpr->height & 0x7fu;
    const ee_float x = fX + ee_float(1728.0f), y = fY + kScreenTopF;
    GfxP2_TexFX(pSpr->pTextureHandle, rgb >> 24);
    const uint64_t x0 = coord(x), y0 = coord(y);
    const uint64_t x1 = coord(x - ee_itof(static_cast<int32_t>(width))), y1 = coord(y + ee_itof(static_cast<int32_t>(height)));
    quad(xy(x0, y0), xy(x1, y0), xy(x0, y1), xy(x1, y1), colour(rgb), kFarZ);
}

// A sprite at full width and half height, at a depth.
void HudSpriteHI(ptr32<_sSprite> pSpr, ee_float fX, ee_float fY, uint32 rgb, ee_float otz)
{
    const rc::widescreen::AnchorScope uiScope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Ui); // widescreen: menus and 2D pillarboxed
    const uint32_t height = pSpr->height, width = pSpr->width;
    const ee_float x = fX + ee_float(1728.0f);
    GfxP2_TexFX(pSpr->pTextureHandle, rgb >> 24);
    const uint64_t z = depth(otz, sym::lit4_32765c);
    const ee_float y = fY + kScreenTopF;
    const uint64_t x0 = coord(x), y0 = coord(y);
    const uint64_t x1 = coord(x + ee_itof(static_cast<int32_t>(width))), y1 = coord(y + ee_itof(static_cast<int32_t>(height >> 1)));
    quad(xy(x0, y0), xy(x1, y0), xy(x0, y1), xy(x1, y1), colour(rgb), z);
}

// HudSpriteHI turned by ang (radians, at least -3.2) about its centre, half height: the speedometer's needle mask.
// The corner vectors' z and w lanes are never set (stale stack): the rotation matrix's zeros multiply them. A stale
// word can have exponent 255 (a small negative integer, say), a large number to the VU: the product must be zero, as
// PS2_VMUL gives it (NOTES.md "Speedometer bar flashed to full"), or the corner lands far off screen.
void HudRotSpriteHI(ptr32<_sSprite> pSpr, ee_float fX, ee_float fY, uint32 rgb, ee_float otz, ee_float ang)
{
    const rc::widescreen::AnchorScope uiScope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Ui); // widescreen: menus and 2D pillarboxed
    GuestFrame frame(0x160);
    const uint32_t sp = frame.local<uint8_t>(0).address;
    const ee_float minimum = at<ee_float>(sym::lit4_327660);
    const ee_float half(0.5f);
    const ee_float h = ee_itof(pSpr->height) * half;
    const ee_float w = ee_itof(pSpr->width) * half;
    const ee_float quarter = h * half;
    if (ang < minimum)
        ang = minimum;
    const uint32_t mat = sp + 0x40u;
    guest_call(sym::sceVu0UnitMatrix, mat);                  // sceVu0UnitMatrix
    guest_call(sym::sceVu0RotMatrixZ, mat, mat, ang);        // sceVu0RotMatrixZ
    const ee_float x = fX + ee_float(1728.0f), y = fY + kScreenTopF;
    at<ee_float>(sp + 0x34u) = h;
    at<ee_float>(sp + 0x20u) = -w;
    at<ee_float>(sp + 0x14u) = -h;
    at<ee_float>(sp + 0x00u) = -w;
    at<ee_float>(sp + 0x04u) = -h;
    at<ee_float>(sp + 0x10u) = w;
    at<ee_float>(sp + 0x24u) = h;
    at<ee_float>(sp + 0x30u) = w;
    for (uint32_t i = 0; i < 4; ++i)
        sceVu0ApplyMatrix(ptr32<ee_float>(sp + i * 16u), ptr32<ee_float>(mat), ptr32<ee_float>(sp + i * 16u));
    const ee_float cx = x + w;
    for (uint32_t i = 0; i < 4; ++i)
    {
        const uint32_t v = sp + i * 16u;
        at<ee_float>(v + 4u) = at<ee_float>(v + 4u) * half + y + quarter;
        at<ee_float>(v) = at<ee_float>(v) + cx;
    }
    GfxP2_TexFX(pSpr->pTextureHandle, rgb >> 24);
    const uint64_t z = depth(otz, sym::lit4_327664);
    uint64_t corner[4];
    for (uint32_t i = 0; i < 4; ++i)
        corner[i] = xy(coord(at<ee_float>(sp + i * 16u)), coord(at<ee_float>(sp + i * 16u + 4u)));
    quad(corner[0], corner[1], corner[2], corner[3], colour(rgb), z);
}

// The wrong-way cross: a diamond of the level's cross texture about (iX, iY), half-height iD.
void HudWrongWayX(int32 iX, int32 iY, int32 iD)
{
    const rc::widescreen::AnchorScope uiScope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Ui); // widescreen: menus and 2D pillarboxed
    const int32_t x = iX + 0x6c0, y = iY + kScreenTop;
    GfxP2_TexFX(ptr32<_sGfxTexture>(at<uint32_t>(hudRes() + 0xd0u)), 0);
    const Colour grey{0x8000000080ull, 0x8000000080ull};
    quad(xy(coord(x), coord(y + iD)), xy(coord(x - 2 * iD), coord(y)), xy(coord(x + 2 * iD), coord(y)),
         xy(coord(x), coord(y - iD)), grey, kFarZ);
}

// The "lost" sign: the level's lost texture over (iX, iY) +- (2 iD, iD).
void HudLost(int32 iX, int32 iY, int32 iD)
{
    const rc::widescreen::AnchorScope uiScope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Ui); // widescreen: menus and 2D pillarboxed
    const int32_t x = iX + 0x6c0, y = iY + kScreenTop;
    GfxP2_TexFX(ptr32<_sGfxTexture>(at<uint32_t>(hudRes() + 0xd8u)), 0x20);
    const Colour grey{0x8000000080ull, 0x8000000080ull};
    quad(xy(coord(x - 2 * iD), coord(y - iD)), xy(coord(x + 2 * iD), coord(y - iD)), xy(coord(x - 2 * iD), coord(y + iD)),
         xy(coord(x + 2 * iD), coord(y + iD)), grey, kFarZ);
}

// A menu border sprite whose corners shimmer: each corner's red and green (equal) and blue follow a sine of its
// position and the frame count.
void HudMenuBorder(ptr32<_sSprite> pSpr, int32 iCX, int32 iCY, int32 arg3)
{
    const rc::widescreen::AnchorScope uiScope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Ui); // widescreen: menus and 2D pillarboxed
    GuestFrame frame(0xd0);
    const uint32_t sp = frame.local<uint8_t>(0).address;
    const int32_t phase = static_cast<int32_t>(0u - at<uint32_t>(kVsyncInc)) << 1;
    const int32_t x = iCX + 0x6c0, y = iCY + kScreenTop;
    const ee_float scale = at<ee_float>(sym::lit4_327668);
    const uint32_t height = pSpr->height, width = pSpr->width;
    const uint32_t halfHeight = height >> 1;
    const auto shade = [&](int32_t sum, int32_t blueAdd, int32_t redAdd, uint32_t k)
    {
        const int32_t arg = (static_cast<int32_t>(static_cast<uint32_t>(sum) << 3) & 0xfff) - 0x800;
        const int32_t s = ee_ftoi(ee_float(sinf(ee_itof(arg) * scale)) * ee_float(100.0f));
        int32_t red = s + redAdd, blue = s + blueAdd;
        if (red < 0x50)
            red = 0x50;
        if (red >= 0x100)
            red = 0xff;
        if (blue < 0x3c)
            blue = 0x3c;
        if (blue >= 0x100)
            blue = 0xff;
        at<int32_t>(sp + k * 4u) = red;
        at<int32_t>(sp + 0x10u + k * 4u) = blue;
    };
    shade(phase + x + y, 10, 0x28, 0);
    shade(phase + static_cast<int32_t>(width) + (y + x), 0x14, 0x32, 1);
    const int32_t bottom = phase + static_cast<int32_t>(halfHeight) + (y + x);
    shade(bottom, 10, 0x28, 2);
    shade(bottom + static_cast<int32_t>(width), 10, 0x28, 3);
    GfxP2_TexFX(pSpr->pTextureHandle, 0x20);
    Colour col[4];
    for (uint32_t k = 0; k < 4; ++k)
    {
        const uint32_t red = at<uint8_t>(sp + k * 4u), blue = at<uint8_t>(sp + 0x10u + k * 4u);
        col[k] = colour(red, red, blue);
    }
    const uint64_t z = static_cast<uint64_t>(static_cast<int64_t>(
        ee_ftoi((ee_float(1.0f) - at<ee_float>(sym::lit4_32766c)) * at<ee_float>(sym::lit4_327670))));
    const uint64_t x0 = coord(x), y0 = coord(y);
    const uint64_t x1 = coord(x + static_cast<int32_t>(width)), y1 = coord(y + static_cast<int32_t>(halfHeight));
    quad(xy(x0, y0), xy(x1, y0), xy(x0, y1), xy(x1, y1), col, z);
}

// Position (unless a time trial), lap and lap time, best lap, and in a time trial the target time and whether it
// has been beaten. The second player's panel is 0x70 lower.
void HudTopRight(ptr32<_sObject> pObj, int8 arg1, int8 player)
{
    // Side tag: this element's sprites and text in the 2D packet.
    const rc::gfx::HudTag hud{rc::gfx::HudTopRight, rc::gfx::AnchorTopRight, {}};
    rc::widescreen::AnchorScope anchorScope(hud.anchor); // widescreen: HUD corners anchored
    const bool left = leftQuarter();
    if (left)
        anchorScope.toLeft(leftBy(0x212, 25));
    const rc::gfx::Span2D span(rc::gfx::DrawKey{rc::gfx::DrawHud, pObj.address, rc::gfx::HudTopRight, static_cast<uint32_t>(player)}, &hud);
    const uint32_t car = pObj.address;
    const int32_t down = player == 0 ? 0 : split::kSecondHalfTop;
    const rc::draw2d::Nudge nudge(g_slideRest, -g_slideRest);
    const uint32_t res = hudRes();
    {
        GuestFrame frame(0x90);
        FontSet(ptr32<font>(at<uint32_t>(res + 0x4cu)));
        FontSetColour(0x7f, 0x7f, 0x7f);
        int32_t lift = 0x20;
        int32_t laps;
        if (at<uint32_t>(kMainRaceType) == kTimeTrial)
            laps = at<int16_t>(car + 0x104u);
        else
        {
            if ((at<uint8_t>(kHudFlash) & 7) == 0)
                at<uint16_t>(car + 0x13eu) = at<uint16_t>(car + 0x13cu);
            const int32_t position = at<int32_t>(car + 0xe8u) != 0 ? at<int16_t>(car + 0x13cu) : at<int16_t>(car + 0x13eu);
            lift = 0;
            HudSprite(ptr32<_sSprite>(at<uint32_t>(res + 0x24u + 4u * static_cast<uint32_t>(position))), ee_itof(slide() + (left ? 0x212 : 0x228)),
                      ee_itof(down - (slide() - 8)), 0x2808080);
            laps = at<int16_t>(car + 0x104u);
        }
        const auto row = [&](int32_t offset, uint32_t text)
        {
            const uint16_t s = at<uint16_t>(kHudSlide);
            print(s + 0x212, static_cast<int32_t>(static_cast<uint32_t>(down + offset) - s - static_cast<uint32_t>(lift)), text);
        };
        if (laps >= 0 && at<int32_t>(car + 0xe8u) == 0)
        {
            guest_call(kSprintf, kBuff, (sym::sec_sdata + 0x200u), laps + 1); // "Lap %d"
            row(0x30, kBuff);
            HudFormatNumFont(ptr32<char>(kBuff), at<int32_t>(car + 0x140u));
            row(0x3a, kBuff);
        }
        guest_call(kSprintf, kBuff, (sym::sec_rodata + 0x820u)); // "Best lap"
        row(0x46, kBuff);
        const int32_t best = at<int32_t>(car + 0x16cu);
        if (best == 0x10000000)
            row(0x50, (sym::sec_sdata + 0x208u)); // "--:--.-"
        else
        {
            HudFormatNumFont(ptr32<char>(kBuff), best);
            row(0x50, kBuff);
        }
        if (at<uint32_t>(kMainRaceType) == kTimeTrial)
        {
            guest_call(kSprintf, kBuff, (sym::sec_sdata + 0x210u)); // "Target"
            row(0x5c, kBuff);
            int32_t target;
            if (at<uint32_t>(kFrontEnd + 0x29cu) == 0x1000006bu)
                target = guest_call<int32_t>(kTEditBestLap);
            else
                target = at<int32_t>(kFrontEnd + 0x19cu + static_cast<uint32_t>((at<uint8_t>(kMainLevel) - 1) % 0x30) * 4u);
            HudFormatNumFont(ptr32<char>(kBuff), target);
            const uint16_t s = at<uint16_t>(kHudSlide);
            print(s + 0x212, static_cast<int32_t>(0x66u - static_cast<uint32_t>(lift) - s), kBuff);
            const int32_t key = at<uint8_t>(kMainTTBeaten) != 0 ? 0xd : 8;
            guest_call(kAMenuDisplayPsxKey, slide() + 0x1f4, down - (slide() - 0x5c) - lift, key);
        }
    }
    FontSet(ptr32<font>(at<uint32_t>(res + 0x4cu))); // a tail call
}

// The speedometer (its needle mask turned by the speed, the dial, the glass) and the speed in two digits; a split
// screen gets only the digits.
void HudBottomRight(ptr32<_sObject> pObj, int8 size, int8 player)
{
    // Side tag: this element's sprites and text in the 2D packet.
    const rc::gfx::HudTag hud{rc::gfx::HudBottomRight, rc::gfx::AnchorBottomRight, {}};
    rc::widescreen::AnchorScope anchorScope(hud.anchor); // widescreen: HUD corners anchored
    if (leftQuarter())
        anchorScope.toLeft(leftBy(0x1e4, 6));
    const rc::gfx::Span2D span(rc::gfx::DrawKey{rc::gfx::DrawHud, pObj.address, rc::gfx::HudBottomRight, static_cast<uint32_t>(player)}, &hud);
    const rc::draw2d::Nudge nudge(g_slideRest, size == 2 ? g_slideRest * 0.5f : g_slideRest);
    const uint32_t res = hudRes();
    constexpr int32_t kRight = 0;
    int32_t y = slide() + 0x98;
    uint32_t speedSpr0, speedSpr1;
    ee_float digitsY, x0, x1;
    uint32_t rgb;
    {
        GuestFrame frame(0x70);
        if (size == 2)
        {
            const int32_t half = y / 2;
            y = half - 0x10 + (player == 1 ? split::kSecondHalfTop : 0);
        }
        else
        {
            GfxP2_ZWriteEnable();
            ee_float needle = at<ee_float>(at<uint32_t>(pObj.address + 0x20u) + 0x38u) * constant(sym::lit4_327638);
            const ee_float most = constant(sym::lit4_32763c);
            if (most < needle)
                needle = most;
            const ee_float fy = ee_itof(y);
            HudRotSpriteHI(ptr32<_sSprite>(at<uint32_t>(res + 0x48u)), ee_itof(slide() + 0x1e4 + kRight), fy, 0x2000000, constant(sym::lit4_327640), -needle);
            HudSpriteHI(ptr32<_sSprite>(at<uint32_t>(res + 0x48u)), ee_itof(slide() + 0x1e4 + kRight), fy, 0x808080, constant(sym::lit4_327644));
            HudSpriteHI(ptr32<_sSprite>(at<uint32_t>(res + 0x44u)), ee_itof(slide() + 0x1e4 + kRight), fy, 0x20808080, constant(sym::lit4_327648));
        }
        const int32_t speed = ee_ftoi(at<ee_float>(at<uint32_t>(pObj.address + 0x20u) + 0x38u) * ee_float(float_from_bits(0x3b6a0000u)));
        const int32_t s = static_cast<int16_t>(at<uint16_t>(kHudSlide));
        const bool split = size == 2;
        digitsY = ee_itof(y + (split ? 0x20 : 0x18));
        rgb = split ? 0x2404040u : 0x4404040u;
        x0 = ee_itof(s + (split ? 0x234 : 0x214) + kRight);
        speedSpr0 = at<uint32_t>(res + 0xa0u + static_cast<uint32_t>(speed / 10) * 4u);
        HudSpriteHI(ptr32<_sSprite>(speedSpr0), x0, digitsY, rgb, ee_float(0.0f));
        speedSpr1 = at<uint32_t>(res + 0xa0u + static_cast<uint32_t>(speed % 10) * 4u);
        x1 = ee_itof(slide() + (split ? 0x244 : 0x224) + kRight);
    }
    HudSpriteHI(ptr32<_sSprite>(speedSpr1), x1, digitsY, rgb, ee_float(0.0f)); // a tail call
}

// A person on the map: the blip's picture larger, in the player's colour, with the player's number on it.
static void mapBadge(ptr32<_sSprite> pSpr, float fX, float fY, int who)
{
    constexpr float kSize = 1.7f;
    const float w = static_cast<float>((static_cast<uint32_t>(pSpr->width) << 1) & 0xffu), h = static_cast<float>(pSpr->height & 0x7fu);
    const float cx = fX + w * 0.5f, cy = fY + h * 0.5f;
    {
        const float textY = cy + kScreenTopF.v - 1920.0f; // (the font counts from there)
        GuestFrame frame(0x20);
        const ptr32<char> number = frame.local<char>(0);
        number[0] = online::on() ? online::nameOf(who)[0] : static_cast<char>('1' + who);
        number[1] = 0;
        const int x = static_cast<int>(cx - static_cast<float>(FontLength(number)) * 0.5f), y = static_cast<int>(textY) - G(fontVarG).pFont->chHeight / 4;
        const draw2d::TextStyle style(0xffffff, 0.6f, cx, textY);
        FontSetColour(0x10, 0x10, 0x10);
        print(x, y, number.address);
        FontSetColour(0x64, 0x64, 0x64);
    }
    const rc::widescreen::AnchorScope uiScope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Ui);
    const players::Colour c = players::colourOf(who);
    GfxP2_TexFX(pSpr->pTextureHandle, 0);
    const float left = cx - w * 0.5f * kSize + 1728.0f, top = cy - h * 0.5f * kSize + kScreenTopF.v;
    const uint64_t x0 = coord(ee_float(left)), y0 = coord(ee_float(top)), x1 = coord(ee_float(left + w * kSize)), y1 = coord(ee_float(top + h * kSize));
    quad(xy(x0, y0), xy(x1, y0), xy(x0, y1), xy(x1, y1), colour(c.r, c.g, c.b), kFarZ);
}

// Enhancement: in the picture of one of several people, the others' names above their cars (Display > Names above cars). A name
// is as deep in the scene as its car, so what hides the car hides it, and grows smaller with the distance down to a readable size.
static void HudCarNames(int view, int32_t own)
{
    const sRdrCamera &cam = G(rdrCameraG);
    int x1 = 0, y1 = 0, x2 = 0x27f, y2 = kScreenLines - 1;
    if (!split::scissor(split::windowOf(view), x1, y1, x2, y2) && at<uint8_t>(kMainSplit) != 0)
        (view == 0 ? y2 : y1) = view == 0 ? kScreenLines / 2 - 1 : kScreenLines / 2;
    GfxP2_ScissorOnly(x1, y1, x2, y2);
    const auto deepOf = [&cam](const _sObject &car)
    {
        const auto &p = car.pRendObj->pos;
        return (static_cast<float>(p.x) / 256.0f - cam.pos.x.v) * cam.mat.Zx.v + (static_cast<float>(p.y) / 256.0f - cam.pos.y.v) * cam.mat.Zy.v +
               (static_cast<float>(p.z) / 256.0f - cam.pos.z.v) * cam.mat.Zz.v;
    };
    const ptr32<_sObject> mine = at<ptr32<_sObject>>(kObjectList + static_cast<uint32_t>(own) * 4u);
    const float mineDeep = mine && mine->pRendObj ? deepOf(*mine) : 0.0f;
    for (int who = 0; who < players::humans(); ++who)
    {
        const ptr32<_sObject> car = at<ptr32<_sObject>>(kObjectList + static_cast<uint32_t>(who) * 4u);
        if (who == own || !car || !car->pRendObj || !car->pRendObj->pRendObjHead)
            continue;
        const auto axis = [](int32_t place, ee_float eye) { return static_cast<float>(place) / 256.0f - eye.v; };
        const float dx = axis(car->pRendObj->pos.x, cam.pos.x), dy = axis(car->pRendObj->pos.y, cam.pos.y), dz = axis(car->pRendObj->pos.z, cam.pos.z);
        const float deep = dx * cam.mat.Zx.v + dy * cam.mat.Zy.v + dz * cam.mat.Zz.v, radius = static_cast<float>(car->pRendObj->pRendObjHead->radius);
        static const bool log = std::getenv("RC_NAMES_LOG") != nullptr;
        if (log)
            std::fprintf(stderr, "[names] view %d car %d deep %.1f radius %.1f dval %.1f %.1f down %.1f\n", view, who, deep, radius, cam.dValX.v, cam.dValY.v, cam.vertDrawOffset.v);
        if (!(deep > std::max({radius, mineDeep * 0.7f, 1.0f}))) // (no camera yet, behind, or between the camera and this player's own car)
            continue;
        const float sx = (dx * cam.mat.Xx.v + dy * cam.mat.Xy.v + dz * cam.mat.Xz.v) / deep * cam.dValX.v;
        const float sy = (dx * cam.mat.Yx.v + dy * cam.mat.Yy.v + dz * cam.mat.Yz.v + radius * 0.8f) / deep * cam.dValY.v;
        if (!(std::fabs(sx) <= 400.0f) || !(std::fabs(sy) <= 300.0f) || radius * cam.dValX.v / deep < 2.5f) // (a speck)
            continue;
        const float size = std::clamp(radius * cam.dValX.v / deep / 40.0f, 0.55f, 1.0f);
        rc::widescreen::AnchorScope scope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Point);
        scope.toPoint(split::centreX() + sx, 2048.0f + cam.vertDrawOffset.v - sy, size, 0.5f, 1.0f);
        const float front = std::max(deep - radius, 1.0f);
        const draw2d::TextStyle style(static_cast<uint32_t>(std::min(at<ee_float>(sym::lit4_32796c).v / front, 16777215.0f)));
        GuestFrame frame(0x20);
        const ptr32<char> name = frame.local<char>(0);
        if (online::on())
            std::snprintf(name.get(), 0x10, "%s", online::nameOf(who).c_str());
        else
            std::snprintf(name.get(), 0x10, "P%d", who + 1);
        const players::Colour c = players::colourOf(who);
        FontSetColour(c.r, c.g, c.b);
        print(300, 100, name.address);
    }
    FontSetColour(0x64, 0x64, 0x64);
    GfxP2_ScissorOnly(0, 0, 0x27f, kScreenLines - 1);
}

// Enhancement: the fourth quarter with three players: the race's order beside the map.
static void HudRaceOrder()
{
    float x, y;
    split::quarterPlace(3, x, y);
    rc::widescreen::AnchorScope scope(rc::gfx::AnchorCentre, rc::widescreen::AnchorScope::Point);
    scope.toPoint(x / 16.0f - 140.0f, y / 16.0f, 0.62f, 0.0f, 0.5f);
    GuestFrame frame(0x20);
    const ptr32<char> line = frame.local<char>(0);
    const int cars = static_cast<int>(at<uint32_t>(kNoObjects));
    for (int i = 0; i < cars && i < cars::kMaxCars; ++i)
    {
        const ptr32<_sObject> car = at<ptr32<_sObject>>(cars::kRaceOrderEntry(i));
        if (!car)
            continue;
        const int row = 30 + i * 19;
        std::snprintf(line.get(), 0x10, "%d", i + 1);
        FontSetColour(0x64, 0x64, 0x64);
        print(100, row, line.address);
        if (players::isHuman(car->playerType))
        {
            const int who = players::indexOf(car->playerType);
            const players::Colour c = players::colourOf(who);
            std::snprintf(line.get(), 0x10, "%s", online::on() ? online::nameOf(who).c_str() : ("P" + std::to_string(who + 1)).c_str());
            FontSetColour(c.r, c.g, c.b);
            print(126, row, line.address);
        }
        else if (const ptr32<char> name = GetCarText(static_cast<int32_t>(car->pDef->type)))
        {
            FontSetColour(0x50, 0x50, 0x50);
            print(126, row, name.address);
        }
    }
    FontSetColour(0x64, 0x64, 0x64);
}

// The map (mirrored in mirror mode) with a blip per car: the computer's cars green, others white, the players
// flashing by their state at +0x48. The level's bounds scale the positions (level 'a' has fixed ones).
void HudBottomLeft(ptr32<_sObject> arg0, int8 size, int8 player)
{
    // Side tag: this element's sprites and text in the 2D packet.
    const rc::gfx::HudTag hud{rc::gfx::HudBottomLeft, rc::gfx::AnchorBottomLeft, {}};
    rc::widescreen::AnchorScope anchorScope(hud.anchor); // widescreen: HUD corners anchored
    const rc::gfx::Span2D span(rc::gfx::DrawKey{rc::gfx::DrawHud, arg0.address, rc::gfx::HudBottomLeft, static_cast<uint32_t>(player)}, &hud);
    const rc::draw2d::Nudge nudge(-g_slideRest, g_slideRest);
    const uint32_t res = hudRes();
    const int32_t dx = at<int32_t>(kAINode + 0x1cu) - at<int32_t>(kAINode + 0x14u);
    const int32_t dz = at<int32_t>(kAINode + 0x20u) - at<int32_t>(kAINode + 0x18u);
    int32_t scale = (dz < dx ? dx : dz) >> 9;
    if (player != 0 || at<uint32_t>(res + 8u) == 0)
        return;
    const uint32_t map = at<uint32_t>(res + 8u);
    constexpr int32_t kLeft = 0x1a, kDown = 0xd8, kDownSplit = 0x98;
    int32_t y0 = size == 2 ? kDownSplit : kDown;
    int32_t x0 = at<int32_t>(kMainMirror) != 0 ? static_cast<int32_t>(at<uint8_t>(map + 6u)) * 2 + kLeft : kLeft;
    if (at<uint8_t>(kMainLevel) == 0x61)
    {
        y0 = size == 2 ? kDownSplit : kDown;
        at<int32_t>(kAINode + 0x18u) = -0x3e00;
        at<int32_t>(kAINode + 0x14u) = -0x3e00;
        x0 = 1;
        scale = 0x3c;
    }
    {
        // Placed by the map's own rectangle (as HudSprite and HudSpriteMirror draw it below), not by the cars' blips.
        const _sSprite &sprite = *ptr32<_sSprite>(map).get();
        const int32_t width = static_cast<int32_t>((static_cast<uint32_t>(sprite.width) << 1) & 0xffu), height = static_cast<int32_t>(sprite.height & 0x7fu);
        const int32_t left = 1728 + x0 - slide() - (at<int32_t>(kMainMirror) != 0 ? width : 0);
        const int32_t top = static_cast<int32_t>(kScreenTop) + y0 + slide() - 0x40;
        anchorScope.placeBy(left * 16, top * 16, (left + width) * 16, (top + height) * 16);
    }
    {
        GuestFrame frame(0xb0);
        const ee_float fx0 = ee_itof(x0), fy0 = ee_itof(y0);
        // Enhancement (user, 2027-01-01): several people are numbered badges in their own colours, and the computer's cars dots in
        // their paint's. What is drawn first is on top, so the people come first.
        const uint32_t cars = at<uint32_t>(kNoObjects), people = at<uint8_t>(kMainSplit) != 0 || online::on() ? std::min<uint32_t>(static_cast<uint32_t>(players::humans()), cars) : 0u;
        for (uint32_t k = 0; k < cars; ++k)
        {
            // (online, this PC's own before the others)
            const uint32_t here = online::on() ? static_cast<uint32_t>(players::pads()) : 0u;
            uint32_t i = k;
            if (k < here)
                i = static_cast<uint32_t>(players::playerOf(static_cast<int>(k)));
            else if (here != 0u && k < people)
            {
                i = k - here; // the k-th of those who are not
                for (uint32_t v = 0; v < here; ++v) // (this PC's are next to each other, in order)
                    if (static_cast<uint32_t>(players::playerOf(static_cast<int>(v))) <= i)
                        ++i;
            }
            const uint32_t car = at<uint32_t>(kObjectList + i * 4u);
            uint32_t rgb;
            if (at<uint8_t>(car + 0x44u) == 2)
            {
                const uint32_t paint = padfx::colourOf(*ptr32<_sObject>(car));
                rgb = (paint >> 17 & 0x7fu) | (paint >> 1 & 0x7f00u) | (paint & 0xfeu) << 15; // (0x80 is the picture's own brightness)
            }
            else if ((at<uint8_t>(kHudFlash) & 8) == 0)
                rgb = 0xe0e0;
            else
            {
                const int32_t v = at<int32_t>(car + 0x48u) << 1;
                rgb = static_cast<uint32_t>(v < 0xe7 ? v : 0xe6) * 0x10101u;
            }
            const uint32_t state = at<uint32_t>(at<uint32_t>(car + 0x20u) + 0x1e8u);
            const int32_t mx = ee_div(((at<int32_t>(state + 0x10u) >> 8) - at<int32_t>(kAINode + 0x14u)) * 0x3c, scale);
            const ee_float offset = ee_itof(mx) * ee_float(float_from_bits(0x3b800000u));
            ee_float fx = at<int32_t>(kMainMirror) != 0 ? fx0 - offset : fx0 + offset;
            fx = fx - ee_itof(slide());
            fx = fx - ee_float(6.0f);
            fx = fx - ee_float(9.0f);
            const uint32_t state2 = at<uint32_t>(at<uint32_t>(car + 0x20u) + 0x1e8u);
            const int32_t mz = ee_div(((at<int32_t>(state2 + 0x18u) >> 8) - at<int32_t>(kAINode + 0x18u)) * 0x3c, scale);
            ee_float fy = fy0 - ee_itof(mz) * ee_float(float_from_bits(0x3b000000u));
            fy = fy + ee_itof(slide());
            fy = fy - ee_float(3.0f);
            fy = fy - ee_float(8.0f);
            const ptr32<_sSprite> dot(at<uint32_t>(res + 0xccu));
            if (i < people)
                mapBadge(dot, fx.v, fy.v, static_cast<int>(i));
            else
                HudSprite(dot, fx, fy, rgb);
        }
    }
    const ee_float mapX = ee_itof(x0 - slide()), mapY = ee_itof(y0 + slide() - 0x40);
    if (at<int32_t>(kMainMirror) == 0)
        HudSprite(ptr32<_sSprite>(at<uint32_t>(res + 8u)), mapX, mapY, 0x2282828); // tail calls
    else
        HudSpriteMirror(ptr32<_sSprite>(at<uint32_t>(res + 8u)), mapX, mapY, 0x2282828);
}

// Enhancement: whose picture it is and what they play with ("P1 DualSense"), beside the position when several people play on this
// PC (user, 2027-01-02): until the countdown is over, and again while the race is paused.
void HudPlayerTag(int8 size, int8 player)
{
    const int who = at<int32_t>(kMainWhichSplit);
    const bool quarter = split::quarters(), left = leftQuarter();
    // Side by side, AnchorScope puts player 1's at the left edge as far in as this is from the right one.
    const bool mirrored = !quarter && who == 0 && split::raceSideBySide();
    rc::widescreen::AnchorScope scope(left ? rc::gfx::AnchorTopLeft : rc::gfx::AnchorTopRight);
    scope.fullSize(); // (a quarter's panels are half as large)
    GuestFrame frame(0x90);
    const ptr32<char> tag = frame.local<char>(0x10), device = frame.local<char>(0x20);
    const int player0 = players::playerOf(who);
    if (online::on())
        std::snprintf(tag.get(), 0x10, "%s", online::nameOf(player0).c_str());
    else
        std::snprintf(tag.get(), 0x10, "P%d", who + 1);
    std::snprintf(device.get(), 0x40, "%s", ps2_input_bindings::seatName(who).c_str());
    const int32_t tagWidth = static_cast<int32_t>(FontLength(tag)), deviceWidth = device[0] != 0 ? static_cast<int32_t>(FontLength(device)) + 8 : 0;
    // From the edge, past the number (which is away while paused).
    const int32_t in = at<uint16_t>(kMainPauseMenu) != 0 ? 24 : quarter ? 50 : mirrored ? 122 : 96;
    const int32_t y = (quarter ? 14 : 26) + (size == 2 && player != 0 ? split::kSecondHalfTop : 0);
    const bool tagFirst = left || mirrored; // the tag is next to the number, the device further in
    const int32_t start = left ? in : 640 - in - tagWidth - deviceWidth;
    const players::Colour c = players::colourOf(player0);
    FontSetColour(c.r, c.g, c.b);
    print(tagFirst ? start : start + deviceWidth, y, tag.address);
    if (deviceWidth != 0)
    {
        FontSetColour(0x7f, 0x7f, 0x7f);
        print(tagFirst ? start + tagWidth + 8 : start, y, device.address);
    }
    FontSetColour(0x64, 0x64, 0x64);
}

// The wrong-way and lost signs (flashing), and the weapon held: its count and its icon, which fades in from white.
void HudMiddle(ptr32<_sObject> pObj, int8 size, int8 arg2)
{
    // Side tag: this element's sprites and text in the 2D packet.
    const rc::gfx::HudTag hud{rc::gfx::HudMiddle, rc::gfx::AnchorCentre, {}};
    // Widescreen about the centre; the HUD scale moves the signs and the weapon each toward the edge nearest it (the
    // weapon sits top centre in one-player, at the left of each half in split screen).
    std::optional<rc::widescreen::AnchorScope> weaponScope;
    const rc::gfx::Span2D span(rc::gfx::DrawKey{rc::gfx::DrawHud, pObj.address, rc::gfx::HudMiddle, static_cast<uint32_t>(arg2)}, &hud);
    const uint32_t car = pObj.address;
    const uint32_t res = hudRes();
    // Test aid (RC_HUD_TEST=1): every player holds three of a weapon (by its half) and player 2 is shown going the
    // wrong way, so screenshots show the whole HUD.
    static const bool hudTest = [] { const char *v = std::getenv("RC_HUD_TEST"); return v && *v == '1'; }();
    if (hudTest)
    {
        at<int8_t>(car + 0x194u) = 3;
        at<int8_t>(car + 0x195u) = static_cast<int8_t>(4 + at<int32_t>(kMainWhichSplit));
        at<int8_t>(car + 0x1afu) = 0;
        if (at<int32_t>(kMainWhichSplit) != 0)
            at<int32_t>(car + 0xf0u) = 0x400;
    }
    uint32_t sprite;
    ee_float fx, fy, otz;
    uint32_t rgb;
    {
        GuestFrame frame(0x90);
        FontSetColour(0x64, 0x64, 0x64);
        {
        const rc::widescreen::AnchorScope signScope(rc::widescreen::AnchorScope::kAuto);
        if (at<int32_t>(car + 0xf0u) >= 0x3b7 && (at<uint8_t>(kHudFlash) & 8) != 0)
        {
            if (size == 2)
                HudWrongWayX(0x140, at<int32_t>(kMainWhichSplit) != 0 ? 0xa8 : 0x30, 0x10);
            else
                HudWrongWayX(0x140, 0x40, 0x20);
        }
        if (at<int32_t>(car + 0xecu) >= 0x15 && (at<uint8_t>(kHudFlash) & 8) != 0)
        {
            if (size == 2)
                HudLost(0x140, at<int32_t>(kMainWhichSplit) != 0 ? 0xa8 : 0x30, 0x10);
            else
                HudLost(0x140, 0x48, 0x18);
        }
        }
        // The weapon's fade and place: the game has two of each; in quarters the fades are ours and the place is the single player's.
        static int32_t quarterFade[players::kMaxViews] = {-1, -1, -1, -1};
        const bool quarters = split::quarters();
        const uint32_t which = quarters ? 0u : static_cast<uint32_t>(at<int32_t>(kMainWhichSplit)) * 4u;
        const uint32_t splat = kHud + 0x7cu + static_cast<uint32_t>(at<int32_t>(kMainWhichSplit)) * 4u; // (its clock's name too)
        int32_t &held = quarters ? quarterFade[at<int32_t>(kMainWhichSplit) & 3] : at<int32_t>(splat);
        if (at<int8_t>(car + 0x194u) == 0)
        {
            held = -1;
            return;
        }
        const int32_t fade = held;
        if (fade == -1)
            held = 0xff;
        else if (fade >= 0x81)
        {
            // Pacing B4: -2 a 59.94 Hz tick of the frame's time (rc_vfx_pace.h; 64 ticks, 1.07 s, at any frame rate);
            // with RC_REALTIME=0 once per logic tick, as before.
            int32_t value = fade;
            for (uint32_t k = rc::vfxpace::ticks(splat, 0x4b); k != 0 && value >= 0x81; --k)
                value -= 2;
            held = value;
            if (rc::uipace::logOn() && value != fade)
                rc::uipace::log("weapon-fade", value, at<int32_t>(sym::mainVarG + 0x1cu));
        }
        const int32_t py = at<int32_t>(kHud + 0x8cu + which), px = at<int32_t>(kHud + 0x84u + which);
        rgb = static_cast<uint32_t>(held) * 0x10101u | 0x80000000u;
        guest_call(kSprintf, kBuff, (sym::sec_sdata + 0x218u), static_cast<int32_t>(at<int8_t>(car + 0x194u))); // "%d"
        weaponScope.emplace(rc::widescreen::AnchorScope::kAuto);
        print(px + 0xd, py + 0xc, kBuff);
        fx = ee_itof(px - 0x20);
        fy = ee_itof(py - 0x10);
        const int32_t next = at<int8_t>(car + 0x1afu);
        if (next == 0)
        {
            const int32_t type = at<int8_t>(car + 0x195u);
            if (type < 12)
            {
                sprite = at<uint32_t>(res + 0x54u + static_cast<uint32_t>(type - 1) * 4u);
                otz = constant(sym::lit4_327658);
            }
            else
            {
                sprite = at<uint32_t>(res + 0x84u);
                otz = constant(sym::lit4_327654);
            }
        }
        else if (next < 12)
        {
            sprite = at<uint32_t>(res + 0x54u + static_cast<uint32_t>(next - 1) * 4u);
            otz = constant(sym::lit4_327650);
        }
        else
        {
            sprite = at<uint32_t>(res + 0x84u);
            otz = constant(sym::lit4_32764c);
        }
    }
    HudSpriteHI(ptr32<_sSprite>(sprite), fx, fy, rgb, otz); // a tail call
}

// Pacing B4 (REALTIME_PACING_DESIGN.md): HudTask slides the panels in once per 40 ms run (slide = big x 7/256, big x=
// 7/8), so above 25 frames a second the panels moved in 25 Hz jumps of up to 56 pixels. With RC_REALTIME on the draw
// uses the slide at the frame's game time: from the last run's value to the next run's (which HudTask will set when
// the countdown light is 1 to 3, as now) along the same decay, 0.875^(phase), so it meets both runs' values exactly. The
// task and its value are unchanged (put back after the draw).
struct SlideAtFrame
{
    bool held = false;
    int16_t saved = 0;
    SlideAtFrame()
    {
        const int32_t rsg = at<int32_t>(kHud + 0x70u);
        if (!rc::realtime() || rsg < 1 || rsg > 3)
            return;
        const int32_t now = at<int32_t>(sym::mainVarG + 0x1cu); // mainVarG.time, the frame's game time
        const int32_t lastRun = at<int32_t>(kHud + 4u) - 40;  // the task's next run less its period
        const float phase = std::clamp(static_cast<float>(now - lastRun) / 40.0f, 0.0f, 1.0f);
        saved = at<int16_t>(kHudSlide);
        const int32_t next = (at<int32_t>(kHud + 0x18u) * 7) >> 8;
        const float w = (std::pow(0.875f, phase) - 0.875f) / 0.125f; // 1 at the last run, 0 at the next
        const float exact = next + (saved - next) * w;
        at<int16_t>(kHudSlide) = static_cast<int16_t>(std::lround(exact));
        if (rc::exactpos::on())
            g_slideRest = exact - at<int16_t>(kHudSlide);
        held = true;
        if (rc::uipace::logOn())
            rc::uipace::log("hud-slide", at<int16_t>(kHudSlide), saved, now);
    }
    ~SlideAtFrame()
    {
        if (held)
            at<int16_t>(kHudSlide) = saved;
        g_slideRest = 0.0f;
    }
};

// A player's panel. A dot is printed off screen first (it sets up the font's packet state); a demo shows a flashing
// "DEMO" instead.
void HudPanel(ptr32<_sObject> pObj, int8 player)
{
    // Side tag: this element's sprites and text in the 2D packet.
    const rc::gfx::HudTag hud{rc::gfx::HudPanel, rc::gfx::AnchorStretch, {}};
    const rc::widescreen::AnchorScope anchorScope(hud.anchor); // widescreen: HUD corners anchored
    const rc::gfx::Span2D span(rc::gfx::DrawKey{rc::gfx::DrawHud, pObj.address, rc::gfx::HudPanel, static_cast<uint32_t>(player)}, &hud);
    const uint32_t res = hudRes();
    {
        GuestFrame frame(0x90);
        uint32_t saved = at<uint32_t>(kFontPtr);
        FontSet(ptr32<font>(at<uint32_t>(res + 0x4cu)));
        FontSetColour(0x64, 0x64, 0x64);
        print(-100, -100, (sym::sec_sdata + 0x220u)); // "."
        FontSet(ptr32<font>(saved));
        if (at<int32_t>(kMainVars) == 0x10)
        {
            if (player != 0 || (at<uint8_t>(kHudFlash) & 8) == 0)
                return;
        }
        else
        {
            if (at<int32_t>(kHud + 0x78u) == 0 && at<uint32_t>(kCameraRSG) != 0 && !online::on())
                at<int32_t>(kHud + 0x78u) = 1;
            if (!pObj || res == 0)
                return;
            const bool paused = at<uint16_t>(kMainPauseMenu) != 0;
            const bool tags = at<uint8_t>(kMainSplit) != 0 && (paused || G(hudVarG).iReadySteadyGo != 0);
            if (paused && !tags && !online::on())
                return;
            // Three or four pictures (rc_split.h): each quarter has the single player's panels, which AnchorScope puts at half
            // size into it; the map is one for all, drawn with the last.
            const bool quarters = split::quarters();
            const int8 size = at<uint8_t>(kMainSplit) != 0 && !quarters ? 2 : 1;
            const int8 whose = quarters ? 0 : player;
            saved = at<uint32_t>(kFontPtr); // read in the call's delay slot
            FontSet(ptr32<font>(at<uint32_t>(res + 0x4cu)));
            FontSetColour(0x64, 0x64, 0x64);
            if (const std::string message = player == 0 ? online::message() : std::string(); !message.empty())
            {
                GuestFrame inner(0x40);
                const ptr32<char> line = inner.local<char>(0);
                std::snprintf(line.get(), 0x40, "%s", message.c_str());
                FontCentre(0x10, line);
            }
            if (paused && !tags)
            {
                FontSet(ptr32<font>(saved));
                return;
            }
            if (paused) // the panels are away; who is who stays
            {
                HudPlayerTag(size, whose);
                FontSet(ptr32<font>(saved));
                return;
            }
            const SlideAtFrame slideAtFrame; // pacing B4: the slide drawn where it is at the frame's game time
            if (quarters)
            {
                int x1, y1, x2, y2;
                split::scissor(split::windowOf(player), x1, y1, x2, y2);
                GfxP2_ScissorOnly(x1, y1, x2, y2); // the panels slide in from their own quarter's edge, not across the next
            }
            HudTopLeft(pObj, size, whose);
            HudTopRight(pObj, size, whose);
            if (at<int32_t>(kMainVars) != 0x20)
            {
                HudBottomRight(pObj, size, whose);
                if (!quarters)
                    HudBottomLeft(pObj, size, player);
            }
            HudMiddle(pObj, size, whose);
            if (at<uint8_t>(kMainSplit) != 0)
            {
                if (tags)
                    HudPlayerTag(size, whose);
            }
            if ((at<uint8_t>(kMainSplit) != 0 || online::on()) && settings::get().playerNames)
                HudCarNames(player, players::playerOf(player));
            if (quarters)
            {
                GfxP2_ScissorOnly(0, 0, 0x27f, kScreenLines - 1);
                if (player == players::views() - 1 && at<int32_t>(kMainVars) != 0x20)
                {
                    HudBottomLeft(pObj, size, 0); // over every picture (and it marks the depth, which would hide panels drawn after it)
                    if (players::views() == 3)
                        HudRaceOrder();
                }
            }
            FontSet(ptr32<font>(saved));
            return;
        }
    }
    FontCentre(0xcc, ptr32<char>((sym::sec_sdata + 0x228u))); // "DEMO", a tail call
}

// The front end's locked tracks: at each locked track's camera a car shadow and a padlock.
void HudDrawLockedTracks()
{
    const uint32_t car = at<uint32_t>(kObjectList);
    if (car == 0)
        return;
    GuestFrame frame(0xa0);
    for (uint32_t k = 0; k < 3; ++k)
    {
        const uint32_t tag = at<uint32_t>(kFrontEnd + 0x12cu + k * 4u);
        if (tag == 0)
            continue;
        const uint32_t camera = GetCameraFromTag(tag, ptr32<_sCamData>(at<uint32_t>(at<uint32_t>(kFrontEnd) + 0x30u))).address;
        const int32_t cy = at<int32_t>(camera + 0xcu), cz = at<int32_t>(camera + 0x10u), cx = at<int32_t>(camera + 8u);
        uint32_t spr = at<uint32_t>(kVfxSprite);
        at<uint8_t>(spr + 0x24u) = 4;
        at<uint32_t>(spr + 0x20u) = at<uint32_t>(car + 0x34u);
        at<ee_float>(spr + 0x14u) = ee_itof((cy >> 8) - 10);
        at<ee_float>(spr + 0x10u) = ee_itof(cx >> 8);
        at<ee_float>(spr + 0x18u) = ee_itof(cz >> 8);
        spr = at<uint32_t>(kVfxSprite);
        at<uint8_t>(spr + 0x25u) = 1;
        at<uint32_t>(spr + 0u) = 0x43d70000u; // 430.0
        spr = at<uint32_t>(kVfxSprite);
        at<int16_t>(spr + 0x26u) = 0;
        at<uint32_t>(spr + 0x28u) = 0x387038u;
        VfxPS2SpriteRotated3D(ee_float(0.0f));
        const uint32_t tex = at<uint32_t>(at<uint32_t>(kVfxRes) + 0x54u);
        spr = at<uint32_t>(kVfxSprite);
        at<uint8_t>(spr + 0x24u) = 2;
        at<uint32_t>(spr + 0x20u) = tex;
        spr = at<uint32_t>(kVfxSprite);
        at<uint32_t>(spr + 0u) = 0x43480000u; // 200.0
        at<uint32_t>(spr + 0x28u) = 0x505050u;
        at<int16_t>(spr + 0x26u) = 0;
        VfxPS2SpriteRotated3D(ee_float(-25.0f));
    }
}

// Loads every resource the HUD's resource names (each non-zero id becomes the loaded pointer).
void HudConstructDaemon(ptr32<memHandle> pHandle)
{
    GuestFrame frame(0x70);
    const uint32_t res = pHandle->address;
    static const uint8_t kSingle[] = {0x00, 0x04, 0x08, 0x0c, 0x10, 0x14};
    const auto load = [&](uint32_t offset)
    {
        const uint32_t id = at<uint32_t>(res + offset);
        if (id != 0)
            at<uint32_t>(res + offset) = guest_call<uint32_t>(kResLoad, id);
    };
    for (const uint8_t offset : kSingle)
        load(offset);
    for (uint32_t offset = 0x24; offset <= 0x50; offset += 4) // positions, speedo, fonts
        load(offset);
    for (uint32_t offset = 0x54; offset <= 0x94; offset += 4) // weapons, start lights
        load(offset);
    for (uint32_t offset = 0xa0; offset <= 0xd8; offset += 4) // speed digits, best lap, blip, textures
        load(offset);
}

} // namespace rc

RC_DECOMP_FN(HudSetupClass)
RC_DECOMP_FN_SETUP_HEAP(HudInit, rc::fuzz::hudNone)
RC_DECOMP_FN_SETUP_HEAP(HudTerm, rc::fuzz::hudNone)
RC_DECOMP_FN_SETUP_HEAP(HudDelete, rc::fuzz::hudNone)
RC_DECOMP_FN_SETUP_HEAP(HudTask, rc::fuzz::hudTask)
RC_DECOMP_FN_SETUP_HEAP(HudCreate, rc::fuzz::hudNone)
RC_DECOMP_FN_SETUP(HudFormatLapTime, rc::fuzz::hudTime)
RC_DECOMP_FN_SETUP(HudFormatNumFont, rc::fuzz::hudTime)
RC_DECOMP_FN_SETUP_HEAP(HudTopLeft, rc::fuzz::hudCar)
RC_DECOMP_FN_SETUP_HEAP(HudSprite, rc::fuzz::hudSprite)
RC_DECOMP_FN_SETUP_HEAP(HudSpriteMirror, rc::fuzz::hudSprite)
RC_DECOMP_FN_SETUP_HEAP(HudSpriteHI, rc::fuzz::hudSprite)
RC_DECOMP_FN_SETUP_HEAP(HudRotSpriteHI, rc::fuzz::hudSprite)
RC_DECOMP_FN_SETUP_HEAP(HudWrongWayX, rc::fuzz::hudSign)
RC_DECOMP_FN_SETUP_HEAP(HudLost, rc::fuzz::hudSign)
RC_DECOMP_FN_SETUP_HEAP(HudMenuBorder, rc::fuzz::hudBorder)
RC_DECOMP_FN_SETUP_HEAP(HudTopRight, rc::fuzz::hudCar)
RC_DECOMP_FN_SETUP_HEAP(HudBottomRight, rc::fuzz::hudCar)
RC_DECOMP_FN_SETUP_HEAP(HudBottomLeft, rc::fuzz::hudCar)
RC_DECOMP_FN_SETUP_HEAP(HudMiddle, rc::fuzz::hudCar)
RC_DECOMP_FN_SETUP_HEAP(HudPanel, rc::fuzz::hudPanel)
RC_DECOMP_FN_SETUP_HEAP(HudDrawLockedTracks, rc::fuzz::hudLocked)
RC_DECOMP_FN_SETUP_HEAP(HudConstructDaemon, rc::fuzz::hudDaemon)
