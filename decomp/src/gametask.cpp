// Decompiled from GAMETASK.c: the race's physics task. Each step (GameTaskProcess, every gameTaskTimeStep) holds the
// cars at the start and finish, runs the physics, moves the cars' collision positions, grows the metamorphosing
// cars' middle spheres, resolves collisions and runs the animations and the camera. After the collision response
// GameTaskGetShadowMaterialInfo finds each wheel's shadow height (once a car has gone unrendered for three frames,
// the fast method skips it).
//
// Written from the instructions.

#include "physics_fuzz.h"
#include "weapon.h"
#include "rc_settings.h"
#include "../rc_online.h"
#include "../rc_scenery_anim.h"
#include "../rc_frame_tick.h"
#include "../rc_realtime.h"
#include "../rc_exact_pos.h" // enhanced recomp: what the whole-unit positions cut off
#include "../rc_vfx_pace.h"
#include "../rc_players.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "rc_decomp.h"

namespace rc {

bool_ AColDownCast(ptr32<_sColCellVecPSX> pPos, ptr32<_sColCellVecPSX> pPoi, ptr32<_sColNormalPSX> pNormal,
                   ptr32<uint8> pMatId);                                   // collision.cpp
bool_ AColIsPositionOutsideWorld(ptr32<_sColCellVecPSX> pPos, ee_float tol); // collision.cpp
ptr32<_sVfx_Object> VfxAddNew(ptr32<_sObject> pPlayerObj, int32 iY, int32 iZ, int32 iType); // visfx12.cpp
uint16 VfxShortestLastDistRendered(ptr32<_sObject> pObj);                  // visfx.cpp
void AIRespawnFurther(ptr32<_sObject> pObj, int32 times);                  // ai.cpp
void OColProcess(tTime);                                                   // ocol.cpp
void FPhysLibUpdateCarSpheres(ptr32<_sFPhysLibCar> pCar, int32_t bFullUpdate); // physics.cpp
void CarColColDetCars();                                                   // collision.cpp
void CameraProcess(int32 time, int32 split);                               // camera.cpp
void CameraProcessStep(int32 time, int32 split);                           // camera.cpp (pacing B1)
void CameraProcessFrame(int32 time, int32 split, float dt);               // camera.cpp (pacing B1)
bool CameraRunsPerFrame(int32 mode);                                       // camera.cpp (pacing B1)
int32_t PhysicsMotion();                                                   // physics2.cpp
int32_t PhysicsCollisionResponseUpdate();

void GameTaskProcess(ptr32<void> pData, tTime time);
void AngleAxisToMatrix(ptr32<_matPsx> pMat, ptr32<vec16_> pAxis, angle ang); // maths.cpp
void TSO_UpdateMatrix(ptr32<_sTSO> pTSO);                                     // tso.cpp
void GameTaskSpecialPhysicsCases();
void GameTaskUpdateCarOcols();
void GameTaskShadowCalc(ptr32<_sObject> pObject);

namespace {

using weapon::at;

constexpr uint32_t kTask = sym::GameTaskGlobals, kTimeStep = sym::gameTaskTimeStep, kGameTaskProcess = sym::GameTaskProcess, kAnimUpdateAnims = sym::AnimUpdateAnims;
constexpr uint32_t kObjectList = sym::objectVarG, kNoObjects = kObjectList + 0x170u, kMainVars = sym::mainVarG;
constexpr uint32_t kReadySteadyGo = (sym::hudVarG + 0x70u), kResultTrigger = (sym::visFxVarG + 0x2730u), kDoApplyAIBoost = sym::doApplyAIBoost_534;
constexpr uint32_t kCameraMode = sym::cameraVarG;
constexpr uint32_t kMorphScaleProcess = sym::lit4_32762c, kShadowDefault = sym::lit4_327630, kMorphScale = sym::lit4_327634;
const ee_float kToCell = ee_float(0.00390625f); // 1 / 256

ee_float fat(uint32_t address) { return at<ee_float>(address); }
uint32_t objectAt(int32_t i) { return at<uint32_t>(kObjectList + 4u * static_cast<uint32_t>(i)); }

// A metamorphosing car's middle sphere grows from its radius when it started to the collision object's over 400 ms.
void metamorphose(uint32_t obj, int32_t time, uint32_t scaleAddress)
{
    if (at<uint8_t>(obj + 0x176u) == 0)
    {
        at<int32_t>(obj + 0x1d0u) = 0;
        return;
    }
    int32_t started = at<int32_t>(obj + 0x1d0u);
    if (started < 0)
        return;
    const uint32_t phys = at<uint32_t>(obj + 0x20u);
    if (started == 0)
    {
        at<int32_t>(obj + 0x1d0u) = time;
        at<int32_t>(obj + 0x1d4u) = ee_ftoi(fat(at<uint32_t>(phys + 0x1e0u) + 0x698u));
        started = time;
    }
    const int32_t t = time - started;
    if (t >= 400)
    {
        at<int32_t>(obj + 0x1d0u) = -1;
        return;
    }
    const ee_float grown = ee_itof(t) * ee_float(256.0f);
    const ee_float target = fat(at<uint32_t>(at<uint32_t>(at<uint32_t>(obj + 0x24u) + 4u) + 0x28u)); // *pCarCol->pOcol->pRad
    const ee_float start = ee_itof(static_cast<int32_t>(static_cast<uint32_t>(at<int32_t>(obj + 0x1d4u)) * static_cast<uint32_t>(400 - t)));
    at<ee_float>(at<uint32_t>(phys + 0x1e0u) + 0x698u) = (start + target * grown) * fat(scaleAddress);
}

} // namespace

void GameTaskLvlInit()
{
    guest_call(weapon::kTaskSet, kTask, kGameTaskProcess, 0, 0);
    guest_call(weapon::kTaskCachedInsert, kTask); // a tail call
}

void GameTaskLvlTerm()
{
    guest_call(weapon::kTaskDelete, kTask); // a tail call
}

void GameTaskInit() {}

void GameTaskTerm() {}

// Each car's collision position from its render position, and a car off the world or being respawned put back.
void GameTaskUpdateCarOcols()
{
    for (int32_t i = at<int32_t>(kNoObjects) - 1; i >= 0; --i)
    {
        const uint32_t obj = objectAt(i);
        const uint32_t phys = at<uint32_t>(obj + 0x20u);
        at<ee_float>(obj + 0xbcu) = fat(phys + 8u) * kToCell;
        at<ee_float>(obj + 0xc0u) = fat(phys + 0xcu) * kToCell;
        at<ee_float>(obj + 0xc4u) = fat(phys + 0x10u) * kToCell;
        if (AColIsPositionOutsideWorld(ptr32<_sColCellVecPSX>(obj + 0xbcu), ee_float(100.0f)) && at<int8_t>(obj + 0x18au) == 0)
            VfxAddNew(ptr32<_sObject>(obj), 0, 0, 0x24);
        else if (at<int8_t>(obj + 0x18au) == 2)
        {
            const uint32_t p = at<uint32_t>(obj + 0x20u);
            at<uint8_t>(p + 0x1cdu) = at<uint8_t>(p + 0x1cdu) & 0xfdu;
            at<int32_t>(obj + 0x6cu) = 1; // oCol.enabled
            at<int8_t>(obj + 0x18au) = 1;
            AIRespawnFurther(ptr32<_sObject>(obj), 2);
        }
        at<uint32_t>(obj + 0x64u) = ((at<uint8_t>(phys + 0x1cdu) >> 1) ^ 1u) & 1u; // oCol.updated
    }
}

// Holds the cars still before the start (the players only until "go") and after the result; at "go" the computer's
// cars get a boost, shorter the further back they start. Then the hold flags are cleared again.
void GameTaskSpecialPhysicsCases()
{
    const int32_t rsg = at<int32_t>(kReadySteadyGo);
    if (rsg != 0 || at<int32_t>(kResultTrigger) != 0)
    {
        for (int32_t i = at<int32_t>(kNoObjects) - 1; i >= 0; --i)
        {
            const uint32_t phys = at<uint32_t>(objectAt(i) + 0x20u);
            if (!(i < static_cast<int32_t>(at<uint8_t>(kMainVars + 0x369u)) && at<int32_t>(kReadySteadyGo) < 3))
            {
                at<int16_t>(phys + 0u) = 0;
                at<int16_t>(phys + 2u) = 0;
                at<int16_t>(phys + 4u) = 0;
            }
            at<uint8_t>(phys + 0x1cdu) = at<uint8_t>(phys + 0x1cdu) | 0x1cu;
        }
        if (at<int32_t>(kReadySteadyGo) == 1)
            at<int32_t>(kDoApplyAIBoost) = 1;
        return;
    }
    const uint32_t count = at<uint32_t>(kNoObjects);
    if (at<int32_t>(kDoApplyAIBoost) != 0)
    {
        at<int32_t>(kDoApplyAIBoost) = 0;
        for (uint32_t i = at<uint8_t>(kMainVars + 0x369u); i < count; ++i)
        {
            const int32_t back = static_cast<int32_t>(i - at<uint8_t>(kMainVars + 0x369u));
            const int32_t boost = ee_div(back * 600 + 600, at<uint8_t>(kMainVars + 0x36au)); // noAI
            at<int16_t>(at<uint32_t>(objectAt(static_cast<int32_t>(i)) + 0x20u) + 0x1d2u) = static_cast<int16_t>(boost);
        }
    }
    for (int32_t i = static_cast<int32_t>(at<uint32_t>(kNoObjects)) - 1; i >= 0; --i)
    {
        const uint32_t phys = at<uint32_t>(objectAt(i) + 0x20u);
        at<uint8_t>(phys + 0x1cdu) = at<uint8_t>(phys + 0x1cdu) & 0xe3u;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Enhancement: drawing between physics steps (RC_INTERP, on by default; RC_INTERP=0 draws the latest step as the
// original does). The physics runs in fixed 20 ms steps (50 Hz) and the race loop draws once a loop with the latest
// step, so at 60 fps one picture in five repeats the cars and camera, and at higher refresh rates (PS2X_REFRESH_HZ)
// most do. Each step keeps the cars' and cameras' drawn state from before it; each frame then draws them blended
// between that and the current state by how far the frame's time is into the step (one step behind, so always between
// two real states) and puts the current state back before anything else runs. The simulation never sees a blend.

namespace interp {

constexpr uint32_t kPhysBytes = 0x23cu, kSphereBytes = 0x190u, kMaxObjects = 32u, kCameraBytes = 0x5b8u;
constexpr uint32_t kCameras = sym::cameraVarG;

struct Car
{
    uint32_t obj = 0, phys = 0;
    bool havePrev = false;
    uint8_t prev[kPhysBytes]{};
    uint8_t cur[kPhysBytes]{};
    std::vector<uint8_t> spheres;
    uint32_t sphereAt = 0;
};
struct Cam
{
    bool havePrev = false;
    uint8_t prev[0x38]{}; // pos (0xc) .. matrix (0x24 + 0x20)
    uint8_t cur[0x38]{};
    uint8_t drawn[0x38]{}; // what the blend wrote, to tell a camera cut made before the draw (trigger boxes) from it
};
// The drawn fields (offset, bytes) that are blended and, after drawing, put back: nothing else in the block is
// touched, because the draw itself writes some of it (each wheel's ground material and shadow height).
constexpr std::pair<uint32_t, uint32_t> kCarFields[] = {
    {0x8u, 12u}, {0x14u, 12u}, {0x4cu, 36u}, {0x70u, 36u},                         // render position, position, matrices
    {0xacu, 12u}, {0xacu + 0x48u, 12u}, {0xacu + 0x90u, 12u}, {0xacu + 0xd8u, 12u}, // wheel positions
    {0x1ecu + 4u, 12u}, {0x1ecu + 0x10u, 12u}, {0x1ecu + 0x28u, 18u}, {0x1ecu + 0x3cu, 18u}, // the integer copy
};
Car interpCars[kMaxObjects];
Cam cams[players::kMaxViews];
bool blended[kMaxObjects]{}, camBlended[players::kMaxViews]{};
// cars whose ground and shadow pass (GameTaskShadowCalc) ran during a blended draw: it is run again on the real state
// afterwards, since the physics reads the wheels' ground material from it (grip)
std::vector<uint32_t> shadowRedo;
// cars whose wheels were placed from the drawn state (FPhysLibUpdateCarSpheres(car, 0) in ObjectRender): placed again
// from the real state afterwards (the physics uses each wheel's local position)
std::vector<uint32_t> wheelRedo;
uint8_t blendedSnap[kMaxObjects][kPhysBytes]; // RC_INTERP_LOG=3: what the draw itself writes to the block
uint32_t carCount = 0;
int32_t stepTime = 0;
bool stepped = false, applied = false, camApplied = false;
float maxCamStep = 0.0f;

void forget();
void sceneryStep(); // pacing B3: the animated scenery's state before a step

bool enabled()
{
    // Game Options > Graphics, the settings file or RC_INTERP. Switched back on (in the pause menu): the states
    // kept from before are stale, so blending starts again after the next physics step.
    static bool was = settings::smoothMotion();
    const bool on = settings::smoothMotion();
    if (on && !was)
        forget();
    was = on;
    return on;
}

void forget()
{
    stepped = false;
    for (Car &c : interpCars)
        c.havePrev = false;
    for (Cam &c : cams)
        c.havePrev = false;
}

// Before a physics step: what is drawn now becomes the previous state.
void stepBegin()
{
    sceneryStep();
    if (!enabled())
        return;
    const uint32_t count = std::min<uint32_t>(at<uint32_t>(kNoObjects), kMaxObjects);
    for (uint32_t i = 0; i < count; ++i)
    {
        Car &c = interpCars[i];
        const uint32_t obj = objectAt(static_cast<int32_t>(i));
        const uint32_t phys = obj ? at<uint32_t>(obj + 0x20u) : 0u;
        const bool same = c.obj == obj && c.phys == phys;
        c.obj = obj;
        c.phys = phys;
        c.havePrev = same && phys != 0u && at<uint32_t>(phys + 0x1e8u) != 0u;
        if (phys != 0u)
            std::memcpy(c.prev, guest_host(phys), kPhysBytes);
    }
    for (uint32_t i = count; i < carCount; ++i)
        interpCars[i] = Car{};
    carCount = count;
    for (uint32_t k = 0, n = static_cast<uint32_t>(players::cameraSlots()); k < n; ++k)
    {
        std::memcpy(cams[k].prev, guest_host(players::cameraAddr(static_cast<int32_t>(k)) + 0xcu), sizeof(cams[k].prev));
        cams[k].havePrev = true;
    }
}

void stepEnd(int32_t time)
{
    stepTime = time;
    stepped = true;
}

template <typename T>
T get(const uint8_t *block, uint32_t offset)
{
    T v;
    std::memcpy(&v, block + offset, sizeof(T));
    return v;
}

float lerp(float a, float b, float t) { return a + (b - a) * t; }

void blendFloats(uint32_t address, const uint8_t *prev, const uint8_t *cur, uint32_t offset, uint32_t count, float t)
{
    for (uint32_t k = 0; k < count; ++k)
        at<ee_float>(address + offset + 4u * k) = ee_float(lerp(get<float>(prev, offset + 4u * k), get<float>(cur, offset + 4u * k), t));
}
void blendInts(uint32_t address, const uint8_t *prev, const uint8_t *cur, uint32_t offset, uint32_t count, float t)
{
    for (uint32_t k = 0; k < count; ++k)
    {
        const int32_t a = get<int32_t>(prev, offset + 4u * k), b = get<int32_t>(cur, offset + 4u * k);
        at<int32_t>(address + offset + 4u * k) = a + static_cast<int32_t>(std::lround(static_cast<double>(b - a) * t));
    }
}
// A 3x3 rotation: blended per element, each row then scaled back to the current row's length.
void blendFloatMatrix(uint32_t address, const uint8_t *prev, const uint8_t *cur, uint32_t offset, float t)
{
    for (uint32_t r = 0; r < 3; ++r)
    {
        float v[3], len = 0.0f, want = 0.0f;
        for (uint32_t c = 0; c < 3; ++c)
        {
            const float b = get<float>(cur, offset + 12u * r + 4u * c);
            v[c] = lerp(get<float>(prev, offset + 12u * r + 4u * c), b, t);
            len += v[c] * v[c];
            want += b * b;
        }
        const float scale = len > 1e-12f ? std::sqrt(want / len) : 1.0f;
        for (uint32_t c = 0; c < 3; ++c)
            at<ee_float>(address + offset + 12u * r + 4u * c) = ee_float(v[c] * scale);
    }
}
void blendShortMatrix(uint32_t address, const uint8_t *prev, const uint8_t *cur, uint32_t offset, float t)
{
    for (uint32_t r = 0; r < 3; ++r)
    {
        float v[3], len = 0.0f, want = 0.0f;
        for (uint32_t c = 0; c < 3; ++c)
        {
            const float b = get<int16_t>(cur, offset + 6u * r + 2u * c);
            v[c] = lerp(get<int16_t>(prev, offset + 6u * r + 2u * c), b, t);
            len += v[c] * v[c];
            want += b * b;
        }
        const float scale = len > 1e-6f ? std::sqrt(want / len) : 1.0f;
        for (uint32_t c = 0; c < 3; ++c)
            at<int16_t>(address + offset + 6u * r + 2u * c) =
                static_cast<int16_t>(std::clamp<long>(std::lround(v[c] * scale), -32768, 32767));
    }
}
float distance(const uint8_t *a, const uint8_t *b, uint32_t offset)
{
    float d = 0.0f;
    for (uint32_t k = 0; k < 3; ++k)
    {
        const float x = get<float>(a, offset + 4u * k) - get<float>(b, offset + 4u * k);
        d += x * x;
    }
    return std::sqrt(d);
}
float distanceInts(const uint8_t *a, const uint8_t *b, uint32_t offset)
{
    double d = 0.0;
    for (uint32_t k = 0; k < 3; ++k)
    {
        const double x = static_cast<double>(get<int32_t>(a, offset + 4u * k)) - get<int32_t>(b, offset + 4u * k);
        d += x * x;
    }
    return static_cast<float>(std::sqrt(d));
}

// A car's drawn fields between its state before the last step and `cur` (its state now), by t.
void blendFields(const Car &c, const uint8_t *cur, float t)
{
    const uint32_t p = c.phys;
    blendFloats(p, c.prev, cur, 0x8u, 3, t);  // renderPos
    blendFloats(p, c.prev, cur, 0x14u, 3, t); // pos
    blendFloatMatrix(p, c.prev, cur, 0x4cu, t);
    blendFloatMatrix(p, c.prev, cur, 0x70u, t);
    for (uint32_t w = 0; w < 4; ++w)
        blendFloats(p, c.prev, cur, 0xacu + w * 0x48u, 3, t); // the wheel's position
    // Pacing B3 (REALTIME_PACING_DESIGN.md section 7): the wheels' spin (angPos, wheel +0x38, 0..65535 a turn; drawn
    // only, at ObjectRender) between the steps too. The step's turn is angVel x spinToAngle (physics.cpp
    // PhysicsCalcWheelPositions); the wrapped difference is taken to the turn nearest that, so a wheel turning more
    // than half a turn a step still goes forwards.
    if (realtime())
        for (uint32_t w = 0; w < 4; ++w)
        {
            const uint32_t wheel = 0xacu + w * 0x48u;
            const float a = get<float>(c.prev, wheel + 0x38u), b = get<float>(cur, wheel + 0x38u);
            const float expect = get<float>(cur, wheel + 0x34u) * 2.546479f; // angVel x spinToAngle (0x4022F987)
            float d = b - a;
            d -= 65536.0f * std::round((d - expect) / 65536.0f);
            float v = a + d * t;
            v -= 65536.0f * std::floor(v / 65536.0f);
            at<ee_float>(p + wheel + 0x38u) = ee_float(v);
        }
    if (get<uint32_t>(cur, 0x1e8u) == p + 0x1ecu && get<uint32_t>(c.prev, 0x1e8u) == p + 0x1ecu)
    {
        blendInts(p, c.prev, cur, 0x1ecu + 4u, 3, t);    // integer renderPos
        blendInts(p, c.prev, cur, 0x1ecu + 0x10u, 3, t); // integer pos
        blendShortMatrix(p, c.prev, cur, 0x1ecu + 0x28u, t);
        blendShortMatrix(p, c.prev, cur, 0x1ecu + 0x3cu, t);
    }
}

// A step that moves a car or camera further than this (a respawn, a camera cut) is drawn without blending. In the
// physics' units (world units x 256); RC_INTERP_JUMP overrides it.
float jumpLimit()
{
    static const float limit = [] { const char *v = std::getenv("RC_INTERP_JUMP"); return v ? static_cast<float>(std::atof(v)) : 65536.0f; }();
    return limit;
}

// The camera's car (RcCameraFrame) at its drawn pose: false when it is not blended (a jump, as RcInterpBeginDraw).
bool blendCarFields(const Car &c, const uint8_t *cur, float t)
{
    if (distance(c.prev, cur, 0x14u) > jumpLimit())
        return false;
    blendFields(c, cur, t);
    return true;
}

} // namespace interp

// The frame rate (settings: Game Options > Graphics, race_fps, PS2X_REFRESH_HZ): vblanks at n Hz while a race (or the
// demo) runs, so its loop draws up to n frames a second; the race keeps time on its own clock, and the loop's per-frame
// logic runs on video-rate ticks (rc_frame_tick.h). The front end goes fast by itself (FrontEndProcess, with Smooth
// motion); the other screens keep the video mode's rate.
void RcRefreshRace(bool racing)
{
    if (racing)
        frametick::setFast(frametick::Owner::Race, true);
    else
        frametick::leave();
    static bool logged = false;
    if (racing && frametick::fast() && !logged && std::getenv("RC_INTERP_LOG"))
    {
        logged = true;
        std::fprintf(stderr, "[race-fps] vblank %u Hz, video %u us, physics step %d ms\n", frametick::raceHz(), frametick::videoPeriodUs(),
                     at<int32_t>(kTimeStep));
    }
}

// The settings changed (Game Options > Graphics, in the front end or a race's pause menu): the new frame rate at once.
void RcRefreshRaceUpdate()
{
    frametick::reapply();
}

namespace interp {
// RC_INTERP_LOG=2: the drawn camera 0 and its car each frame (frames 3000-3600; =3: every frame), to check the motion is
// even: the renderer's camera (position, and the rows of its turn), then the game's
void logDrawn(int32_t time, float t)
{
    static const char level = [] { const char *v = std::getenv("RC_INTERP_LOG"); return v ? *v : '\0'; }();
    static uint64_t drawn = 0;
    if (level < '2' || (level == '2' && (++drawn < 3000u || drawn >= 3600u)))
        return;
    const uint32_t target = at<uint32_t>(kCameras + 0xacu);
    const uint32_t phys = target ? at<uint32_t>(target + 0x20u) : 0u;
    const uint32_t state = phys ? at<uint32_t>(phys + 0x1e8u) : 0u;
    const sRdrCamera &rdr = G(rdrCameraG);
    const sMat33 &m = rdr.mat;
    const auto f = [](ee_float v) { return static_cast<double>(static_cast<float>(v)); };
    std::fprintf(stderr, "[interp-rdr] %.4f %.4f %.4f mat %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f\n", f(rdr.pos.x), f(rdr.pos.y), f(rdr.pos.z),
                 f(m.Xx), f(m.Xy), f(m.Xz), f(m.Yx), f(m.Yy), f(m.Yz), f(m.Zx), f(m.Zy), f(m.Zz));
    std::fprintf(stderr, "[interp-cam] time %d cam %d %d %d car %d %d %d mat %d %d %d blend %.3f step %d\n", time,
                 at<int32_t>(kCameras + 0x38u), at<int32_t>(kCameras + 0x3cu), at<int32_t>(kCameras + 0x40u),
                 state ? at<int32_t>(state + 4u) : 0, state ? at<int32_t>(state + 8u) : 0, state ? at<int32_t>(state + 12u) : 0,
                 at<int16_t>(kCameras + 0x24u), at<int16_t>(kCameras + 0x24u + 2u), at<int16_t>(kCameras + 0x24u + 4u), t, stepTime);
}
} // namespace interp

// The corpus's P line: every car's physics block after the logic tick's draw has been undone (positions, rotation,
// speeds, wheels, the surface under them), and apart from it the positions and rotation. RcRaceStateHash holds the race order
// and distances only.
// RC_TEST_RECORD (rc_online.cpp): every car's physics block and object, each after its number and size in words.
void RcCarBlocks(std::vector<uint32_t> &out)
{
    for (int32_t i = 0; i < at<int32_t>(kNoObjects); ++i)
        if (const uint32_t obj = objectAt(i); obj && at<uint32_t>(obj + 0x20u))
        {
            const size_t from = out.size(), phys = interp::kPhysBytes / 4u, own = 0x220u / 4u;
            out.resize(from + 2 + phys + own);
            out[from] = static_cast<uint32_t>(i);
            out[from + 1] = static_cast<uint32_t>(phys + own);
            std::memcpy(&out[from + 2], guest_host(at<uint32_t>(obj + 0x20u)), phys * 4u);
            std::memcpy(&out[from + 2 + phys], guest_host(obj), own * 4u);
        }
}

void RcCarStateHash(uint32_t &place, uint32_t &all)
{
    const auto mix = [](uint32_t h, uint32_t from, uint32_t bytes)
    {
        const uint8_t *p = static_cast<const uint8_t *>(guest_host(from));
        for (uint32_t i = 0; i < bytes; ++i)
            h = (h ^ p[i]) * 16777619u;
        return h;
    };
    place = all = 2166136261u;
    // RC_CAR_DUMP=<from>-<to> (a test aid): the blocks themselves at those ticks, "D <tick> <car> <hex>", to see which field differs.
    static const std::pair<unsigned, unsigned> dump = []
    {
        std::pair<unsigned, unsigned> r{1, 0};
        if (const char *v = std::getenv("RC_CAR_DUMP"))
            std::sscanf(v, "%u-%u", &r.first, &r.second);
        return r;
    }();
    static unsigned calls = 0;
    if (const unsigned tick = calls++; dump.first <= tick && tick <= dump.second)
        for (int32_t i = 0; i < at<int32_t>(kNoObjects); ++i)
            if (const uint32_t obj = objectAt(i); obj && at<uint32_t>(obj + 0x20u))
            {
                std::string hex;
                char word[10];
                for (uint32_t o = 0; o < interp::kPhysBytes; o += 4u)
                    hex.append(word, static_cast<size_t>(std::snprintf(word, sizeof word, "%08x", at<uint32_t>(at<uint32_t>(obj + 0x20u) + o))));
                for (uint32_t o = 0; o < 0x220u; o += 4u) // the object itself
                    hex.append(word, static_cast<size_t>(std::snprintf(word, sizeof word, "%08x", at<uint32_t>(obj + o))));
                std::fprintf(stderr, "[car-dump] %u %d %s\n", tick, i, hex.c_str());
            }
    for (int32_t i = 0; i < at<int32_t>(kNoObjects); ++i)
        if (const uint32_t obj = objectAt(i))
            if (const uint32_t phys = at<uint32_t>(obj + 0x20u))
            {
                place = mix(place, phys + 0x8u, 0xacu - 0x8u);
                all = mix(all, phys, interp::kPhysBytes);
            }
}

// FPhysLibUpdateCarSpheres (physics.cpp) calls this: a wheel placement during a blended draw is redone afterwards.
void RcInterpNoteWheelPlacement(uint32_t phys)
{
    if (interp::applied)
        interp::wheelRedo.push_back(phys);
}

namespace interp {
float blendFactor(int32_t time)
{
    // Even presentation time (rc_frame_tick.h, presenttime): the frame-clock time held to game time, when active
    if (presenttime::active())
        return presenttime::factor(stepTime, at<int32_t>(kTimeStep));
    const int32_t step = std::max<int32_t>(at<int32_t>(kTimeStep), 1);
    return std::clamp(static_cast<float>(time - stepTime) / static_cast<float>(step), 0.0f, 1.0f);
}

// ---- Pacing B3 (REALTIME_PACING_DESIGN.md section 7): the animated scenery between the steps ----
// AnimUpdateAnims moves the scenery objects (tsoVarG: a count, then 0x3c-byte entries) on the physics step, and they
// collide there (OCol type 4), so they stay on the step; with Smooth motion and RC_REALTIME on the race draws them
// between their state before the last step and now, as the cars: the position (+0x10, 1/256 units) and the rotation,
// rebuilt from the blended angle for angle-axis objects (flag 4: axis +0x1c, angle +0x36) and Euler objects (flag 8:
// +0x1c), else the matrix (+0x24) blended. The draw then sees the blended state; RcInterpEndDraw puts the real
// position and matrix back first thing, and builds the matrix of an object whose matrix was due to be rebuilt (flag 2)
// as the original's draw would (TSO_UpdateMatrix), so what the step and the collision see is the original's.
constexpr uint32_t kTsoStride = 0x3cu, kTsoBytes = 0x2cu; // +0x10 .. +0x3c
struct Scenery
{
    uint8_t prev[kTsoBytes]{}, saved[kTsoBytes]{};
    bool havePrev = false, blended = false, rebuild = false, noted = false;
};
std::vector<Scenery> scenery;
uint32_t sceneryHeader = 0;
bool sceneryWanted() { return (realtime() && enabled()) || vfxpace::tracing("scenery"); }

void sceneryStep()
{
    const uint32_t header = sceneryWanted() ? at<uint32_t>(sym::tsoVarG) : 0u;
    const uint32_t count = header ? at<uint32_t>(header) : 0u;
    if (header != sceneryHeader || count != scenery.size())
    {
        sceneryHeader = header;
        scenery.assign(count, Scenery{});
    }
    for (uint32_t i = 0; i < count; ++i)
    {
        std::memcpy(scenery[i].prev, guest_host(header + 4u + i * kTsoStride + 0x10u), kTsoBytes);
        scenery[i].havePrev = true;
    }
}

void sceneryBlend(int32_t time, float t)
{
    if (sceneryHeader == 0u || at<uint32_t>(sym::tsoVarG) != sceneryHeader)
        return;
    const bool blend = realtime() && enabled() && stepped, trace = vfxpace::tracing("scenery");
    GuestFrame frame(0x20);
    for (uint32_t i = 0; i < scenery.size(); ++i)
    {
        Scenery &s = scenery[i];
        const uint32_t tso = sceneryHeader + 4u + i * kTsoStride, base = tso + 0x10u;
        const uint8_t *cur = static_cast<const uint8_t *>(guest_host(base));
        const uint16_t flags = get<uint16_t>(cur, 0x12u);
        // pos, axis or Euler angles, matrix, angle unchanged: nothing moved it
        if (!s.havePrev || (flags & 0x20u) != 0 ||
            (std::memcmp(s.prev, cur, 0x12u) == 0 && std::memcmp(s.prev + 0x14u, cur + 0x14u, 0x14u) == 0 && std::memcmp(s.prev + 0x26u, cur + 0x26u, 2u) == 0))
            continue;
        uint16_t drawnAngle = (flags & 4u) != 0 ? get<uint16_t>(cur, 0x26u) : (flags & 8u) != 0 ? get<uint16_t>(cur, 0xeu) : 0u;
        if (blend && distanceInts(s.prev, cur, 0u) <= 256.0f * 400.0f)
        {
            std::memcpy(s.saved, cur, kTsoBytes);
            uint8_t now[kTsoBytes];
            std::memcpy(now, cur, kTsoBytes);
            blendInts(base, s.prev, now, 0u, 3, t);
            const auto angleStep = [&](uint32_t o) { return static_cast<int16_t>(get<uint16_t>(now, o) - get<uint16_t>(s.prev, o)); };
            const auto blendAngle = [&](uint32_t o) { return static_cast<uint16_t>(get<uint16_t>(s.prev, o) + static_cast<int32_t>(std::lround(angleStep(o) * t))); };
            // GitHub issue 2: rebuild from the angles only where TSORender itself would (flag 2, the 0xc00000 test);
            // other objects (the tornado) set their matrix another way, and an axis rebuild turns them sideways
            const bool fromAngles = (flags & 2u) != 0 && (get<uint32_t>(now, 0x10u) & 0xc00000u) == 0;
            if (!fromAngles && (flags & 0xcu) != 0 && trace && !s.noted)
            {
                s.noted = true;
                std::printf("[scenery] object %u (flags %04x): matrix from the game, not rebuilt from its angles\n", i, flags);
            }
            if (!fromAngles)
                blendShortMatrix(base, s.prev, now, 0x14u, t);
            else if ((flags & 4u) != 0 && std::memcmp(s.prev + 0xcu, now + 0xcu, 6u) == 0)
            {
                drawnAngle = blendAngle(0x26u);
                AngleAxisToMatrix(ptr32<_matPsx>(tso + 0x24u), ptr32<vec16_>(tso + 0x1cu), static_cast<int16_t>(drawnAngle));
            }
            else if ((flags & 8u) != 0)
            {
                const uint32_t euler = frame.local<uint8_t>(0).address;
                for (uint32_t k = 0; k < 3; ++k)
                    at<uint16_t>(euler + 2u * k) = blendAngle(0xcu + 2u * k);
                drawnAngle = at<uint16_t>(euler + 2u);
                at<uint16_t>(euler + 6u) = flags;
                guest_call(sym::Mat3nBuild, tso + 0x24u, euler);
            }
            else
                blendShortMatrix(base, s.prev, now, 0x14u, t);
            // a matrix due to be built from the angles (TSORender's test): the draw must keep the blended one
            s.rebuild = fromAngles;
            if (s.rebuild)
                at<uint16_t>(tso + 0x22u) = static_cast<uint16_t>(flags & 0xfffdu);
            s.blended = true;
        }
        if (trace)
            vfxpace::trace("scenery", i, static_cast<float>(at<int32_t>(base)) / 256.0f, static_cast<float>(at<int32_t>(base + 8u)) / 256.0f,
                           static_cast<float>(drawnAngle), static_cast<float>(at<int32_t>(base + 4u)) / 256.0f);
    }
    (void)time;
}

void sceneryRestore()
{
    if (sceneryHeader == 0u || at<uint32_t>(sym::tsoVarG) != sceneryHeader)
        return;
    for (uint32_t i = 0; i < scenery.size(); ++i)
    {
        Scenery &s = scenery[i];
        if (!s.blended)
            continue;
        s.blended = false;
        const uint32_t tso = sceneryHeader + 4u + i * kTsoStride;
        std::memcpy(guest_host(tso + 0x10u), s.saved, 12u);          // pos
        std::memcpy(guest_host(tso + 0x24u), s.saved + 0x14u, 18u); // matrix
        if (s.rebuild)
        {
            // what the original's draw did with it: the matrix from the real angles, flag 2 cleared
            at<uint16_t>(tso + 0x22u) = static_cast<uint16_t>(at<uint16_t>(tso + 0x22u) | 2u);
            TSO_UpdateMatrix(ptr32<_sTSO>(tso));
        }
    }
}
} // namespace interp

// RC_CAM_KICK=1 (pacing B1, a test aid): from 20 s of race time on, at most every 4 s and only once its car has kept
// its heading (within 3 degrees) for 300 ms, follow camera 0 is knocked out of place once, turned 60 degrees round its
// car and raised 200 units ("[cam-kick] <game ms>"), to time how fast it comes back (the same pace at any frame rate,
// and with RC_REALTIME=0 on the step).
static void camKick(int32_t time)
{
    static const bool on = [] { const char *v = std::getenv("RC_CAM_KICK"); return v && *v && *v != '0'; }();
    static int32_t next = 20000;
    static std::vector<std::pair<int32_t, double>> headings; // (game ms, the car's heading in degrees)
    if (!on)
        return;
    const uint32_t cam = interp::kCameras;
    const uint32_t target = at<uint32_t>(cam + 0xacu);
    const uint32_t phys = target ? at<uint32_t>(target + 0x20u) : 0u;
    if (phys == 0u)
        return;
    const double heading = std::atan2(-static_cast<float>(at<ee_float>(phys + 0x4cu + 0x18u)),
                                      static_cast<float>(at<ee_float>(phys + 0x4cu + 0x20u))) * 57.29577951308232;
    if (!headings.empty() && time < headings.back().first)
        headings.clear(); // a new race
    headings.emplace_back(time, heading);
    while (headings.size() > 2 && headings[1].first <= time - 300)
        headings.erase(headings.begin());
    if (time < next || headings.front().first > time - 300)
        return;
    bool straight = true;
    for (const auto &h : headings)
        straight = straight && std::abs(std::remainder(h.second - heading, 360.0)) < 3.0;
    if (!straight || at<int32_t>(cam) != 0)
        return;
    next = time + 4000;
    const double carX = static_cast<float>(at<ee_float>(phys + 0x14u)), carZ = static_cast<float>(at<ee_float>(phys + 0x1cu));
    const double dx = at<int32_t>(cam + 0x18u) - carX, dz = at<int32_t>(cam + 0x20u) - carZ; // oldPos
    const double c = std::cos(1.0471975511965976), s = std::sin(1.0471975511965976);
    at<int32_t>(cam + 0x18u) = static_cast<int32_t>(std::lround(carX + dx * c - dz * s));
    at<int32_t>(cam + 0x20u) = static_cast<int32_t>(std::lround(carZ + dx * s + dz * c));
    at<int32_t>(cam + 0x1cu) += 200 * 256;
    std::fprintf(stderr, "[cam-kick] %d\n", time);
}

// Enhancement (pacing B1, REALTIME_PACING_DESIGN.md): the race cameras once a drawn frame, in real time. Called by the
// race loop straight after TaskProcess, before RcInterpBeginCamera. The follow and trackside cameras (camera.cpp
// rtcam::frameMode) run for the frame's elapsed time (rc::frametime) from their cars as drawn: each target car is put at
// its blended pose (as RcInterpBeginDraw will draw it) while the cameras run, and then back exactly as the physics left
// it. The cameras do not write the cars. With RC_REALTIME=0 the cameras stay on the physics step (GameTaskProcess).
void RcCameraFrame(int32_t time)
{
    using namespace interp;
    if (!realtime() || at<int32_t>(kCameraMode) == 1)
        return;
    const uint32_t split = at<uint8_t>(kMainVars + 0x368u);
    struct Held
    {
        uint32_t phys;
        uint8_t block[kPhysBytes];
    };
    static Held held[players::kMaxViews];
    uint32_t heldCount = 0;
    if (enabled() && stepped)
    {
        const float t = blendFactor(time);
        for (uint32_t k = 0, n = static_cast<uint32_t>(players::viewCount(static_cast<int32_t>(split))); k < n; ++k)
        {
            const uint32_t target = at<uint32_t>(players::cameraAddr(static_cast<int32_t>(k)) + 0xacu);
            for (uint32_t i = 0; i < carCount; ++i)
            {
                Car &c = interpCars[i];
                if (c.obj != target || !c.havePrev || c.phys == 0u || at<uint32_t>(c.obj + 0x20u) != c.phys ||
                    at<uint32_t>(c.phys + 0x1e8u) == 0u)
                    continue;
                bool already = false;
                for (uint32_t h = 0; h < heldCount; ++h)
                    already = already || held[h].phys == c.phys;
                if (already)
                    break;
                std::memcpy(held[heldCount].block, guest_host(c.phys), kPhysBytes);
                if (blendCarFields(c, held[heldCount].block, t))
                    held[heldCount++].phys = c.phys;
                break;
            }
        }
    }
    if (frametime::dt() > 0.0f)
        camKick(time);
    // The frame's real time at the game clock's rate (the user's decision, 2026-12-15): 1 above ~30 fps, so the frame's
    // own time; below, where game time slows (B0b), the camera keeps in step with the slowed race as everything else
    // drawn does, instead of catching up faster than the car moves.
    CameraProcessFrame(time, static_cast<int32>(split), static_cast<float>(frametime::dt() * presenttime::gameRate()));
    for (uint32_t h = 0; h < heldCount; ++h)
        std::memcpy(guest_host(held[h].phys), held[h].block, kPhysBytes);
}

// Called by the race loop straight after TaskProcess, before the frame's first 3D window is set up: the cameras are
// blended first, so the world (drawn with the render camera built from that set-up) and the cars use the same view.
void RcInterpBeginCamera(int32_t time)
{
    using namespace interp;
    camApplied = false;
    for (uint32_t k = 0, n = static_cast<uint32_t>(players::cameraSlots()); k < n; ++k)
        exactpos::noteBlended(players::cameraAddr(static_cast<int32_t>(k)), {}, false);
    if (!enabled() || !stepped)
        return;
    const float t = blendFactor(time);
    static const bool log = std::getenv("RC_INTERP_LOG") != nullptr;
    for (uint32_t k = 0, n = static_cast<uint32_t>(players::cameraSlots()); k < n; ++k)
    {
        Cam &cam = cams[k];
        const uint32_t base = players::cameraAddr(static_cast<int32_t>(k)) + 0xcu;
        camBlended[k] = false;
        if (realtime() && CameraRunsPerFrame(at<int32_t>(players::cameraAddr(static_cast<int32_t>(k)))))
            continue; // pacing B1: this camera ran for this frame (RcCameraFrame) and is drawn as it is
        std::memcpy(cam.cur, guest_host(base), sizeof(cam.cur));
        const float camMoved = distanceInts(cam.prev, cam.cur, 0x24u - 0xcu + 0x14u);
        if (log && k == 0u)
            maxCamStep = std::max(maxCamStep, camMoved);
        if (!cam.havePrev || camMoved > jumpLimit() / 256.0f) // the camera's units are whole world units
            continue;
        blendInts(base, cam.prev, cam.cur, 0u, 3, t);                  // pos
        blendShortMatrix(base, cam.prev, cam.cur, 0x24u - 0xcu, t);    // matrix
        blendInts(base, cam.prev, cam.cur, 0x24u - 0xcu + 0x14u, 3, t); // matrix translation
        if (exactpos::on())
        {
            float rest[3]; // what that rounded blend leaves out: the exact place is the positions' blend plus any shake's
            for (uint32_t a = 0; a < 3; ++a)
            {
                const uint32_t trans = 0x24u - 0xcu + 0x14u + 4u * a;
                const auto shake = [&](const uint8_t *from) { return get<int32_t>(from, trans) - (get<int32_t>(from, 4u * a) >> 8); };
                const double before = get<int32_t>(cam.prev, 4u * a) / 256.0 + shake(cam.prev), now = get<int32_t>(cam.cur, 4u * a) / 256.0 + shake(cam.cur);
                rest[a] = static_cast<float>(before + (now - before) * t - at<int32_t>(base + trans));
            }
            exactpos::noteBlended(players::cameraAddr(static_cast<int32_t>(k)), {rest[0], rest[1], rest[2]});
        }
        std::memcpy(cam.drawn, guest_host(base), sizeof(cam.drawn));
        camBlended[k] = true;
        camApplied = true;
    }
}

// Called by the race loop after TaskProcess, before drawing: puts the blended state in place.
void RcInterpBeginDraw(int32_t time)
{
    using namespace interp;
    // RC_VFX_TRACE=present (a test aid): per frame the presentation time against the game time and the latest step:
    // "[vfx-trace] present <game ms> <frame s> 0 <presented ms> <step ms> <step period> <blend factor>"
    if (vfxpace::tracing("present"))
        vfxpace::trace("present", 0u, static_cast<float>(presenttime::ms()), static_cast<float>(stepTime),
                       static_cast<float>(at<int32_t>(kTimeStep)), stepped ? blendFactor(time) : -9.0f);
    sceneryBlend(time, enabled() && stepped ? blendFactor(time) : 1.0f); // pacing B3
    applied = false;
    if (!enabled() || !stepped)
    {
        logDrawn(time, 0.0f);
        return;
    }
    const float t = blendFactor(time);
    static const bool log = std::getenv("RC_INTERP_LOG") != nullptr;
    static float maxStep = 0.0f;
    static uint32_t frames = 0;
    for (uint32_t i = 0; i < carCount; ++i)
    {
        Car &c = interpCars[i];
        if (!c.havePrev || c.phys == 0u || at<uint32_t>(c.obj + 0x20u) != c.phys || at<uint32_t>(c.phys + 0x1e8u) == 0u)
            continue;
        std::memcpy(c.cur, guest_host(c.phys), kPhysBytes);
        const float moved = distance(c.prev, c.cur, 0x14u);
        if (log)
            maxStep = std::max(maxStep, moved);
        if (moved > jumpLimit())
            continue;
        // the collision spheres: a draw may recompute them from the blended state, so they are put back as well
        const int32_t spheres = get<int8_t>(c.cur, 0x1ccu);
        c.sphereAt = get<uint32_t>(c.cur, 0x1e0u);
        c.spheres.clear();
        if (c.sphereAt != 0u && spheres > 0 && spheres <= 16)
        {
            c.spheres.resize(static_cast<size_t>(spheres) * kSphereBytes);
            std::memcpy(c.spheres.data(), guest_host(c.sphereAt), c.spheres.size());
        }
        blendFields(c, c.cur, t);
        const uint32_t p = c.phys;
        applied = true;
        blended[i] = true;
        std::memcpy(blendedSnap[i], guest_host(p), kPhysBytes);
    }
    logDrawn(time, t);
    if (log && ++frames % 600u == 0u)
    {
        std::fprintf(stderr, "[interp] largest step in the last 600 frames: car %.1f, camera %.1f (jump limit %.1f)\n", maxStep, maxCamStep, jumpLimit());
        maxStep = maxCamStep = 0.0f;
    }
}

// RC_CAM_TRACE=1 (pacing B1, a test aid): each drawn frame of a race, camera 0 as it is drawn and its car as drawn:
// "[cam] <frame> <game ms> <dt ms> <mode> <camera x y z> <car x y z> <car in view: x/z y/z> <camera-car distance>
// <car heading> <camera bearing from the car>"
// (world units; the view coordinates are the car's direction from the camera in the camera's axes, so a car that sits
// still on screen keeps them constant). The race loop calls it after RcInterpBeginDraw.
void RcCameraTrace(int32_t time)
{
    static const bool on = [] { const char *v = std::getenv("RC_CAM_TRACE"); return v && *v && *v != '0'; }();
    if (!on)
        return;
    static uint64_t frame = 0;
    ++frame;
    const uint32_t cam = interp::kCameras;
    const uint32_t target = at<uint32_t>(cam + 0xacu);
    const uint32_t phys = target ? at<uint32_t>(target + 0x20u) : 0u;
    if (phys == 0u)
        return;
    double c[3], car[3], v[3], axes[3][3];
    for (uint32_t k = 0; k < 3; ++k)
    {
        c[k] = at<int32_t>(cam + 0xcu + 4u * k) / 256.0;
        car[k] = static_cast<float>(at<ee_float>(phys + 0x14u + 4u * k)) / 256.0;
        v[k] = car[k] - c[k];
    }
    for (uint32_t a = 0; a < 3; ++a)
        for (uint32_t k = 0; k < 3; ++k)
            axes[a][k] = at<int16_t>(cam + 0x24u + 6u * a + 2u * k) / 4096.0;
    double local[3];
    for (uint32_t a = 0; a < 3; ++a)
        local[a] = v[0] * axes[a][0] + v[1] * axes[a][1] + v[2] * axes[a][2];
    const double z = std::abs(local[2]) > 1e-6 ? local[2] : 1e-6;
    // the car's heading (its z axis across the ground) and the camera's bearing from the car, in degrees
    const double kDeg = 57.29577951308232;
    const double heading = std::atan2(-static_cast<float>(at<ee_float>(phys + 0x4cu + 0x18u)),
                                      static_cast<float>(at<ee_float>(phys + 0x4cu + 0x20u))) * kDeg;
    const double bearing = std::atan2(-v[0], -v[2]) * kDeg;
    std::fprintf(stderr, "[cam] %llu %d %.2f %d %.2f %.2f %.2f %.2f %.2f %.2f %.5f %.5f %.2f %.3f %.3f\n",
                 static_cast<unsigned long long>(frame), time, frametime::dt() * 1000.0f, at<int32_t>(cam), c[0], c[1], c[2],
                 car[0], car[1], car[2], local[0] / z, local[1] / z, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]),
                 heading, bearing);
}

// Enhancement (raceIgnoresView): the wheels of every car placed from its state, as ObjectRender does for a car it
// draws near the camera: the next step starts from those places, so a car not drawn drove a little differently.
static void placeEveryCarsWheels()
{
    if (!raceIgnoresView() || at<int32_t>(kMainVars + 8u) == 1) // DO_FRONT_END
        return;
    for (int32_t i = at<int32_t>(kNoObjects) - 1; i >= 0; --i)
    {
        const uint32_t obj = objectAt(i);
        if (!obj)
            continue;
        const _sObject &object = *ptr32<_sObject>(obj);
        if (!object.pDef || !object.pPhysics)
            continue;
        const uint32_t type = static_cast<uint32_t>(object.pDef->type);
        if (type != 0xfu && type < 0x14u && object.pWheels && (object.pPhysics->flags & 0xe0u) != 0)
            FPhysLibUpdateCarSpheres(object.pPhysics, 0);
    }
}

// Enhancement (the tick clock, rc_online.h): the game reads where a car points from its drawn model (the computer's steering, the
// weapons), which the draw leaves blended by however far the picture was between two steps. Each car's real place and turn go back.
static void poseEveryCar()
{
    if (!online::racing())
        return;
    for (int32_t i = at<int32_t>(kNoObjects) - 1; i >= 0; --i)
        if (const uint32_t obj = objectAt(i))
        {
            const _sObject &object = *ptr32<_sObject>(obj);
            const uint32_t state = object.pPhysics ? object.pPhysics->pInteger.address : 0u;
            if (!object.pRendObj || state == 0u)
                continue;
            std::memcpy(guest_host(object.pRendObj.address + 4u), guest_host(state + 4u), 12);
            std::memcpy(guest_host(object.pRendObj.address + 0x18u), guest_host(state + 0x28u), 32);
        }
}

static void endDraw();

// Called after drawing: the current state goes back exactly as the physics left it.
void RcInterpEndDraw()
{
    endDraw();
    sceneryanim::poseForGame();
    placeEveryCarsWheels();
    poseEveryCar();
}

static void endDraw()
{
    using namespace interp;
    sceneryRestore(); // pacing B3: first, so the re-runs below and the step see the real scenery
    if (!applied && !camApplied)
        return;
    for (uint32_t i = 0; i < carCount; ++i)
    {
        if (!blended[i])
            continue;
        blended[i] = false;
        Car &c = interpCars[i];
        uint8_t *block = static_cast<uint8_t *>(guest_host(c.phys));
        static const bool check = [] { const char *v = std::getenv("RC_INTERP_LOG"); return v && *v == '3'; }();
        if (check)
        {
            // which bytes the draw wrote (to see that the re-runs below cover them all)
            static uint64_t reported = 0;
            for (uint32_t o = 0; o < kPhysBytes; ++o)
                if (block[o] != blendedSnap[i][o] && (reported & (1ull << (o / 4u % 64u))) == 0u)
                {
                    reported |= 1ull << (o / 4u % 64u);
                    std::fprintf(stderr, "[interp-check] the draw wrote car block offset 0x%x\n", o);
                }
        }
        // the exact state the physics left, then what the original's draw does to it, from that state
        std::memcpy(block, c.cur, kPhysBytes);
    }
    applied = false;
    for (const uint32_t obj : shadowRedo)
        GameTaskShadowCalc(ptr32<_sObject>(obj));
    shadowRedo.clear();
    for (const uint32_t phys : wheelRedo)
        FPhysLibUpdateCarSpheres(ptr32<_sFPhysLibCar>(phys), 0);
    wheelRedo.clear();
    for (uint32_t k = 0, n = static_cast<uint32_t>(players::cameraSlots()); k < n; ++k)
        if (camBlended[k])
        {
            uint8_t *base = static_cast<uint8_t *>(guest_host(players::cameraAddr(static_cast<int32_t>(k)) + 0xcu));
            // A trigger box's camera (TBoxCamCallback, run by TBoxProcess between the blend and here) moves the camera
            // to its own point: that cut is real state and stays. Putting the step's position back over it left the
            // post-race and trackside cameras where they were, turning to follow the car into walls.
            const bool posCut = std::memcmp(base, cams[k].drawn, 12u) != 0;
            const bool matCut = std::memcmp(base + 0x18u, cams[k].drawn + 0x18u, 0x20u) != 0;
            if (!posCut)
                std::memcpy(base, cams[k].cur, 12u);                    // pos
            if (!matCut)
                std::memcpy(base + 0x18u, cams[k].cur + 0x18u, 0x20u); // matrix (camera +0x24)
            if (posCut || matCut)
            {
                cams[k].havePrev = false; // no blend from before the cut until the next step
                static const bool log = std::getenv("RC_INTERP_LOG") != nullptr;
                if (log)
                    std::fprintf(stderr, "[interp] camera %u cut during a blended frame (pos %d, matrix %d), mode %d\n", k,
                                 posCut ? 1 : 0, matCut ? 1 : 0, at<int32_t>(players::cameraAddr(static_cast<int32_t>(k))));
            }
            camBlended[k] = false;
        }
    applied = false;
    camApplied = false;
}

void GameTaskProcess(ptr32<void>, tTime time)
{
    interp::stepBegin();
    GameTaskSpecialPhysicsCases();
    PhysicsMotion();
    GameTaskUpdateCarOcols();
    for (int32_t i = at<int32_t>(kNoObjects) - 1; i >= 0; --i)
        metamorphose(objectAt(i), time, kMorphScaleProcess);
    OColProcess(time);
    CarColColDetCars();
    PhysicsCollisionResponseUpdate();
    guest_call(kAnimUpdateAnims);
    if (at<int32_t>(kCameraMode) != 1) // CAMERA_MODE_FRONT_END
    {
        // Enhancement (pacing B1): in real time only the modes that stay on the step run here; the race loop runs the
        // others once a drawn frame (RcCameraFrame).
        if (realtime())
            CameraProcessStep(time, at<uint8_t>(kMainVars + 0x368u));
        else
        {
            camKick(time);
            CameraProcess(time, at<uint8_t>(kMainVars + 0x368u));
        }
    }
    at<int32_t>(kTask + 4u) = time + at<int32_t>(kTimeStep);
    interp::stepEnd(time);
    guest_call(weapon::kTaskCachedInsert, kTask); // a tail call
}

void MetaMorphiseCarSpheres(int32_t time)
{
    for (int32_t i = at<int32_t>(kNoObjects) - 1; i >= 0; --i)
        metamorphose(objectAt(i), time, kMorphScale);
}

// The ground under the car (its normal kept, scaled to 4096) and each wheel's shadow height: the highest ground contact
// of its sphere, else (driving on material 0x46, none) a cast down from the sphere, else the constant at 0x327630;
// within 128 of the ground under the middle, or that.
void GameTaskShadowCalc(ptr32<_sObject> pObject)
{
    if (interp::applied)
        interp::shadowRedo.push_back(pObject.address);
    GuestFrame frame(0x110);
    const uint32_t sp = frame.local<uint8_t>(0).address;
    const uint32_t obj = pObject.address;
    const uint32_t phys = at<uint32_t>(obj + 0x20u);
    uint32_t wheel = phys + 0xacu;
    uint32_t sphere = at<uint32_t>(phys + 0x1e0u);
    at<ee_float>(sp + 0u) = fat(phys + 0x14u) * kToCell;
    at<ee_float>(sp + 4u) = fat(phys + 0x18u) * kToCell + ee_float(80.0f);
    at<ee_float>(sp + 8u) = fat(phys + 0x1cu) * kToCell;
    const bool_ hit = AColDownCast(ptr32<_sColCellVecPSX>(sp), ptr32<_sColCellVecPSX>(obj + 0x1ecu),
                                   ptr32<_sColNormalPSX>(obj + 0x1dcu), ptr32<uint8>(sp + 0x10u));
    at<uint32_t>(sp + 0x58u) = sp + 0x20u;
    at<uint32_t>(sp + 0x54u) = sp + 0x30u;
    at<int32_t>(obj + 0x1d8u) = hit;
    for (uint32_t k = 0; k < 3; ++k)
        at<ee_float>(obj + 0x1dcu + 4u * k) = fat(obj + 0x1dcu + 4u * k) * ee_float(4096.0f);
    for (int32_t w = 4; w > 0; --w, wheel += 0x48u, sphere += 0x190u)
    {
        at<uint8_t>(sp + 0x50u) = 0x46;
        ee_float height = fat(kShadowDefault);
        const int32_t first = static_cast<int32_t>(at<int8_t>(sphere + 0x64u)) + at<int8_t>(sphere + 0x65u);
        for (int32_t k = at<int8_t>(sphere + 0x67u) - 1; k >= first; --k)
        {
            if (at<int8_t>(sphere + 0x94u + static_cast<uint32_t>(k)) == 2)
                break;
            const uint32_t normal = sphere + 0xa0u + 16u * static_cast<uint32_t>(k);
            if (ee_float(10.0f) < fat(normal + 4u))
            {
                const ee_float y = fat(sphere + 4u);
                at<int16_t>(wheel + 0x3eu) = static_cast<int16_t>(at<uint8_t>(at<uint32_t>(sphere + 0x160u + 4u * static_cast<uint32_t>(k)) + 0x53u));
                height = ((y - fat(sphere + 0x58u)) + fat(normal + 0xcu)) * kToCell;
                break;
            }
        }
        if (at<int16_t>(wheel + 0x3eu) == 0x46)
        {
            at<ee_float>(sp + 0x20u) = fat(sphere + 0u) * kToCell;
            at<ee_float>(sp + 0x24u) = fat(sphere + 4u) * kToCell + ee_float(80.0f);
            at<ee_float>(sp + 0x28u) = fat(sphere + 8u) * kToCell;
            if (AColDownCast(ptr32<_sColCellVecPSX>(sp + 0x20u), ptr32<_sColCellVecPSX>(sp + 0x30u),
                             ptr32<_sColNormalPSX>(sp + 0x40u), ptr32<uint8>(sp + 0x50u)))
                height = fat(sp + 0x34u);
        }
        at<ee_float>(wheel + 0x40u) = height;
        if (at<int32_t>(obj + 0x1d8u) != 0)
        {
            const ee_float ground = fat(obj + 0x1f0u);
            if (ee_float(128.0f) < ee_abs(ground - height))
                at<ee_float>(wheel + 0x40u) = ground;
        }
    }
}

// Enhancement (raceIgnoresView, rc_realtime.h): every car's ground height and the surface under its wheels are updated each
// time, as they are for a car near the camera. The original stopped for a car out of sight or far away (below), so how a
// computer car drove depended on what the camera saw.
void GameTaskGetShadowMaterialInfo(bool_ fastMethod)
{
    if (raceIgnoresView())
        fastMethod = 0;
    for (int32_t i = at<int32_t>(kNoObjects) - 1; i >= 0; --i)
    {
        const uint32_t obj = objectAt(i);
        if (VfxShortestLastDistRendered(ptr32<_sObject>(obj)) < 0x2000)
            at<int8_t>(obj + 0x21cu) = 0;
        else
        {
            const int8_t frames = static_cast<int8_t>(at<int8_t>(obj + 0x21cu) + 1);
            at<int8_t>(obj + 0x21cu) = frames < 4 ? frames : int8_t{3};
        }
        if (fastMethod != 0 && at<int8_t>(obj + 0x21cu) >= 3)
            at<int32_t>(obj + 0x1d8u) = 0;
        else
            GameTaskShadowCalc(ptr32<_sObject>(obj));
    }
}

RC_DECOMP_FN_SETUP_HEAP(GameTaskLvlInit, rc::fuzz::physicsRace)
RC_DECOMP_FN_SETUP_HEAP(GameTaskLvlTerm, rc::fuzz::physicsRace)
RC_DECOMP_FN_SETUP_HEAP(GameTaskUpdateCarOcols, rc::fuzz::physicsRace)
RC_DECOMP_FN_SETUP_HEAP(GameTaskSpecialPhysicsCases, rc::fuzz::physicsRace)
RC_DECOMP_FN_SETUP_HEAP(GameTaskProcess, rc::fuzz::physicsTask)
RC_DECOMP_FN_SETUP_HEAP(GameTaskShadowCalc, rc::fuzz::physicsObject)
RC_DECOMP_FN(GameTaskInit)
RC_DECOMP_FN(GameTaskTerm)
RC_DECOMP_FN_SETUP_HEAP(GameTaskGetShadowMaterialInfo, rc::fuzz::physicsRace)
RC_DECOMP_FN_SETUP_HEAP(MetaMorphiseCarSpheres, rc::fuzz::physicsTask)

} // namespace rc
