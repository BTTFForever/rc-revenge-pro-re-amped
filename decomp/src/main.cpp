// Decompiled from MAIN.c: start-up and shut-down, each mode's set-up and tear-down (front end, track editor, race),
// the race's and track editor's frame loops and the split-screen windows. The end of a race (results, ranking, cup
// points), the pause menu and the computer's cars are in main2.cpp. main, MainLoop (the boot and the mode loop: they
// never return) and printf stay recompiled.
//
// Most of these run once per mode or level, or are frame loops that wait for the next frame, so they are registered
// as blocking (checked by the whole game only); SetFrameWindow and MainScreenGameInit have random inputs. The
// overrides' MainFrontProcess (RC_BOOT_LEVEL) and MainGameLevelInit wrappers reach these through decompOr.

#include "main.h"
#include "runtime/ps2_check_log.h"
#include "main_fuzz.h"
#include "../rc_online.h"
#include "../rc_frame_tick.h"
#include "../rc_front_interp.h"
#include "../rc_split.h"
#include "../rc_players.h"
#include "../rc_padfx.h"
#include "../rc_sound_pace.h"
#include "../rc_ui_pace.h"
#include "../rc_realtime.h"
#include "../rc_vfx_pace.h"
#include "runtime/ps2_crash_info.h"
#include "runtime/ps2_input_bindings.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace rc {

void RcApplyLanguage(); // front.cpp
namespace enhance {
void editorPass(); // rc_enhance_menu.cpp: Track Editor > Options > View range
}
uint32_t &randState(); // ai.cpp: the game's rand() state
uint32_t RcRaceStateHash(); // ai.cpp: RC_TICK_LOG=2
void RcRaceResultLog(bool all); // ai.cpp: RC_TICK_LOG

void RcInterpBeginDraw(int32_t time); // gametask.cpp
void RcInterpEndDraw();
void RcSceneryUndrawn(tTime time); // tso.cpp
void RcCarStateHash(uint32_t &place, uint32_t &all);   // gametask.cpp: the corpus
void RcInterpBeginCamera(int32_t time);
void RcCameraFrame(int32_t time);  // gametask.cpp (pacing B1)
void RcCameraTrace(int32_t time);  // gametask.cpp (pacing B1, RC_CAM_TRACE)
void RcRefreshRace(bool racing);


using namespace mainunit;

namespace {

// Other guest functions these call (native ones too: the frame loops reach them through the dispatcher).
constexpr uint32_t kMemBlockInit = sym::MemBlockInit, kMemBlockAllocHi = sym::MemBlockAllocHi, kMemBlockFree = sym::MemBlockFree, kMemBlockTerm = sym::MemBlockTerm;
constexpr uint32_t kDisplayInit = sym::DisplayInit, kDisplaySetBackground = sym::DisplaySetBackground, kDisplayDisable = sym::DisplayDisable, kDisplayEnable = sym::DisplayEnable;
constexpr uint32_t kDisplayTerm = sym::DisplayTerm, kDisplayRenderFrameProfile = sym::DisplayRenderFrameProfile, kSysTimerInit = sym::SysTimerInit, kSysTimerTerm = sym::SysTimerTerm;
constexpr uint32_t kInputInit = sym::InputInit, kInputTerm = sym::InputTerm, kCardConstruct = sym::CardConstruct, kCardInit = sym::CardInit, kCardUnInit = sym::CardUnInit;
constexpr uint32_t kFMInit = sym::FMInit, kFMPrepareHi = sym::FMPrepareHi, kFMUnPrepare = sym::FMUnPrepare, kBackdropInit = sym::BackdropInit;
constexpr uint32_t kBackdropDoInitialScreens = sym::BackdropDoInitialScreens, kBackdropTerm = sym::BackdropTerm, kSfxInitFirst = sym::SfxInitFirst, kExit = sym::exit;
constexpr uint32_t kLoadErrorInit = sym::LoadErrorInit, kLoadErrorTerm = sym::LoadErrorTerm, kResInit = sym::ResInit, kResTerm = sym::ResTerm;
constexpr uint32_t kTEditInitPermTrackStructures = sym::TEditInitPermTrackStructures, kTEditAllocPermTrackStructures = sym::TEditAllocPermTrackStructures;
constexpr uint32_t kTEditFreePermTrackStructures = sym::TEditFreePermTrackStructures, kPhysicsInit = sym::PhysicsInit, kPhysicsTerm = sym::PhysicsTerm, kSfxInit = sym::SfxInit;
constexpr uint32_t kRevSfxInit = sym::RevSfxInit, kSfxOn = sym::SfxOn, kRCMusicInit = sym::RCMusicInit, kSfxInitReverb = sym::SfxInitReverb;
constexpr uint32_t kTSOSetSFXCallBack = sym::TSOSetSFXCallBack, kRevSfxTSO = sym::RevSfxTSO, kInit3d = sym::Init3d, kInit3dClean = sym::Init3dClean;
constexpr uint32_t kView3dDefine3dDeviceWindow = sym::View3dDefine3dDeviceWindow, kInit3dWindows = sym::Init3dWindows, kUserInterfaceInit = sym::UserInterfaceInit;
constexpr uint32_t kUserInterfaceTerm = sym::UserInterfaceTerm, kCarListInit = sym::CarListInit, kCarListTerm = sym::CarListTerm, kClearAllSecrets = sym::ClearAllSecrets;
constexpr uint32_t kLoadingInit = sym::LoadingInit, kMtlInit = sym::MtlInit, kAColInit = sym::AColInit, kOColInit = sym::OColInit, kTColInit = sym::TColInit;
constexpr uint32_t kCarColInit = sym::CarColInit, kGameTaskInit = sym::GameTaskInit, kCameraInit = sym::CameraInit, kAnimInit = sym::AnimInit;
constexpr uint32_t kFrontEndInit = sym::FrontEndInit, kFrontEndProcess = sym::FrontEndProcess, kFrontEndTerm = sym::FrontEndTerm, kRdrPolyInit = sym::RdrPolyInit;
constexpr uint32_t kRdrAlphaInit = sym::RdrAlphaInit, kVfxLvlInit = sym::VfxLvlInit, kVfx2TSFXLvlInit = sym::Vfx2TSFXLvlInit, kMeshSetQuality = sym::MeshSetQuality;
constexpr uint32_t kMirrorSet = sym::MirrorSet, kMpegOnInterruptTERM = sym::mpegOnInterruptTERM, kAnimTerm = sym::AnimTerm, kCameraTerm = sym::CameraTerm;
constexpr uint32_t kAColTerm = sym::AColTerm, kOColTerm = sym::OColTerm, kTColTerm = sym::TColTerm, kCarColTerm = sym::CarColTerm, kGameTaskTerm = sym::GameTaskTerm;
constexpr uint32_t kVfxLvlTerm = sym::VfxLvlTerm, kVfx2TSFXLvlTerm = sym::Vfx2TSFXLvlTerm, kRdrPolyTerm = sym::RdrPolyTerm, kRdrAlphaTerm = sym::RdrAlphaTerm;
constexpr uint32_t kLevelInit = sym::LevelInit, kLevelLoad = sym::LevelLoad, kLevelTerm = sym::LevelTerm, kTEditInit = sym::TEditInit, kTEditTerm = sym::TEditTerm;
constexpr uint32_t kCameraLvlInit = sym::CameraLvlInit, kCameraSetMode = sym::CameraSetMode, kCameraProcess = sym::CameraProcess, kRdrStartFrame = sym::Rdr_StartFrame;
constexpr uint32_t kApplyDefaultState = sym::RdrState_ApplyDefaultStateBlock, kGfxP2ZWriteEnable = sym::GfxP2_ZWriteEnable, kTEditControl = sym::TEditControl, kInit3dFrame = sym::Init3dFrame;
constexpr uint32_t kInit3dFrame2 = sym::Init3dFrame2, kTileFrameInit = sym::TileFrameInit, kTEditDisplay = sym::TEditDisplay, kFontPrint = sym::FontPrint;
constexpr uint32_t kRdrAlphaAddToDmaChain = sym::RdrAlphaAddToDmaChain, kRdrEndFrame = sym::Rdr_EndFrame, kSkinAnimInit = sym::SkinAnimInit, kObjectInit = sym::ObjectInit;
constexpr uint32_t kPlayerInit = sym::PlayerInit, kAIInit = sym::AIInit, kAINodeInit = sym::AINodeInit, kWheelInit = sym::WheelInit, kVfxInit = sym::VfxInit;
constexpr uint32_t kHudInit = sym::HudInit, kPhysicsLevelInit = sym::PhysicsLevelInit, kTSOInit = sym::TSOInit, kTBoxInit = sym::TBoxInit, kPickupInit = sym::PickupInit;
constexpr uint32_t kPathInit = sym::PathInit, kRdrShapeInit = sym::Rdr_ShapeInit, kRdrSkinInit = sym::Rdr_SkinInit, kRdrWaterInit = sym::Rdr_WaterInit;
constexpr uint32_t kVSyncCallback = sym::VSyncCallback, kTaskInit = sym::TaskInit, kAColLvlInit = sym::AColLvlInit, kOColLvlInit = sym::OColLvlInit;
constexpr uint32_t kTColLvlInit = sym::TColLvlInit, kCarColLvlInit = sym::CarColLvlInit, kRdrParticleInit = sym::RdrParticleInit, kDepthCueInit = sym::DepthCueInit;
constexpr uint32_t kObjectCreateCars = sym::ObjectCreateCars, kAISetupCars = sym::AISetupCars, kGameTaskLvlInit = sym::GameTaskLvlInit, kWeaponInit = sym::WeaponInit;
constexpr uint32_t kDepthCueSet = sym::DepthCueSet, kAnimReinit = sym::AnimReinit, kRandomSetSeed = sym::RandomSetSeed, kPickupAllSpawn = sym::PickupAllSpawn;
constexpr uint32_t kHudCreate = sym::HudCreate, kMenuInitScan = sym::MenuInitScan, kFontSet = sym::FontSet, kTEditGetSoundTrackNdxForTrack = sym::TEditGetSoundTrackNdxForTrack;
constexpr uint32_t kVertAnimFrameUpdate = sym::VertAnimFrameUpdate, kTaskProcess = sym::TaskProcess, kTBoxProcess = sym::TBoxProcess, kRdrParticleProcess = sym::RdrParticleProcess;
constexpr uint32_t kMeshInitFrame = sym::MeshInitFrame, kInit3dChangeViewcone = sym::Init3dChangeViewcone, kLsFrameInit = sym::LsFrameInit, kGfxP2Tex = sym::GfxP2_Tex;
constexpr uint32_t kGfxP2RenderDmaSend = sym::GfxP2_RenderDmaSend, kAIDoRaceOrder = sym::AIDoRaceOrder, kMemset = sym::memset, kLsRenderWorld = sym::LsRenderWorld;
constexpr uint32_t kTEditRenderGameTrack = sym::TEditRenderGameTrack, kVfxRenderShadows = sym::VfxRenderShadows, kObjectRenderAll = sym::ObjectRenderAll;
constexpr uint32_t kVertAnimRender = sym::VertAnimRender, kTSORender = sym::TSORender, kPickupRenderAll = sym::PickupRenderAll, kHudPanel = sym::HudPanel;
constexpr uint32_t kWeaponRenderAll = sym::WeaponRenderAll, kVfxRender = sym::VfxRender, kObjectResetAllTint = sym::ObjectResetAllTint, kObjectSfxDoAll = sym::ObjectSfxDoAll;
constexpr uint32_t kPlayerSetVibrate = sym::PlayerSetVibrate, kRdrStateSetScissor = sym::RdrState_SetScissor, kAnimLvlTerm = sym::AnimLvlTerm, kHudDelete = sym::HudDelete;
constexpr uint32_t kWeaponTerm = sym::WeaponTerm, kObjectDeleteAll = sym::ObjectDeleteAll, kPickupDeleteAll = sym::PickupDeleteAll, kRdrParticleTerm = sym::RdrParticleTerm;
constexpr uint32_t kGameTaskLvlTerm = sym::GameTaskLvlTerm, kTaskTerm = sym::TaskTerm, kCameraLvlTerm = sym::CameraLvlTerm, kAColLvlTerm = sym::AColLvlTerm;
constexpr uint32_t kOColLvlTerm = sym::OColLvlTerm, kTColLvlTerm = sym::TColLvlTerm, kCarColLvlTerm = sym::CarColLvlTerm, kRdrShapeTerm = sym::Rdr_ShapeTerm;
constexpr uint32_t kRdrSkinTerm = sym::Rdr_SkinTerm, kRdrWaterTerm = sym::Rdr_WaterTerm, kAINodeTerm = sym::AINodeTerm, kWheelTerm = sym::WheelTerm;
constexpr uint32_t kPlayerTerm = sym::PlayerTerm, kObjectTerm = sym::ObjectTerm, kVfxTerm = sym::VfxTerm, kHudTerm = sym::HudTerm;
constexpr uint32_t kPhysicsLevelTerm = sym::PhysicsLevelTerm, kTBoxTerm = sym::TBoxTerm, kPickupTerm = sym::PickupTerm, kTSOTerm = sym::TSOTerm;
constexpr uint32_t kTEditFreeTrackAINodes = sym::TEditFreeTrackAINodes, kTEditFreeTrackALF = sym::TEditFreeTrackALF, kTEditLevelTerm = sym::TEditLevelTerm, kPathTerm = sym::PathTerm;
constexpr uint32_t kSkinAnimTerm = sym::SkinAnimTerm, kTexFreeIntermediateResData = sym::TexFreeIntermediateResData;

constexpr uint32_t kTimer = kMain + 0x10u, kWindow0 = kMain + 0x20u, kWindow1 = kMain + 0x8cu, kWindow2 = kMain + 0xf8u;
constexpr uint32_t kResHandle = kMain + 0x164u, kCurrentCamera = kCamera + 0xb70u, kFrameMode = sym::gRdrPolyOffset, kFrameSplit = sym::gRdrPolyPlayer;

void call(uint32_t address) { guest_call(address); }

uint8_t splitScreen() { return at<uint8_t>(kMain + 0x368u); }
uint8_t level() { return at<uint8_t>(kMain + 0x34au); }
uint32_t &frames() { return at<uint32_t>(kMain + 0x354u); }
uint32_t &frameTime() { return at<uint32_t>(kMain + 0x358u); }
uint32_t &gameTime() { return at<uint32_t>(kMain + 0x1cu); }

// Side tag: the view the frame loop renders next, right after SetFrameWindow made it current (its camera is
// gRdr.pCamera; the scissor is the one SetFrameWindow set, the vertical offset gRdrPolyOffset). Reads only.
void viewTag(uint32_t index)
{
    if (!rc::gfx::live())
        return;
    rc::gfx::ViewTag tag{};
    tag.index = index;
    const int32_t isSplit = splitScreen() != 0 ? 1 : 0;
    tag.scissor[0] = 3;
    tag.scissor[1] = isSplit && index == 1 ? split::kSecondHalfTop : 3;
    tag.scissor[2] = 0x27d;
    tag.scissor[3] = isSplit && index == 0 ? split::kSecondHalfTop - 1 : scissorBottom();
    int x1, y1, x2, y2;
    if (isSplit && split::scissor(split::windowOf(static_cast<int>(index)), x1, y1, x2, y2)) // vertical split screen
    {
        tag.scissor[0] = x1;
        tag.scissor[1] = y1;
        tag.scissor[2] = x2;
        tag.scissor[3] = y2;
    }
    std::memcpy(&tag.yOffset, guest_host(kFrameMode), 4);
    const uint32_t camera = G(gRdr).pCamera.address;
    tag.camera = camera;
    if (camera)
    {
        const _sRdrCamera &c = *G(gRdr).pCamera;
        std::memcpy(tag.position, &c.pos, sizeof(tag.position));
        std::memcpy(tag.rotation, &c.mat, sizeof(tag.rotation));
        std::memcpy(&tag.dVal, &c.dVal, 4);
        std::memcpy(&tag.dValX, &c.dValX, 4);
        std::memcpy(&tag.dValY, &c.dValY, 4);
        std::memcpy(&tag.minZ, &c.minZ, 4);
        std::memcpy(&tag.maxZ, &c.maxZ, 4);
        tag.viewAngle = c.viewAngle;
    }
    rc::gfx::view(tag);
}

// View3dDefine3dDeviceWindow(window, -160, -120, 160, 120, 160, 120, -160, then five on the stack): the
// window's place on the screen (its last five arguments, as words in the stack's 8-byte slots).
void defineWindow(const GuestFrame &frame, uint32_t window, int32_t s0, int32_t s8, int32_t s10, int32_t s18, int32_t s20)
{
    at<int32_t>(frame.local<uint8_t>(0).address) = s0;
    at<int32_t>(frame.local<uint8_t>(8).address) = s8;
    at<int32_t>(frame.local<uint8_t>(0x10).address) = s10;
    at<int32_t>(frame.local<uint8_t>(0x18).address) = s18;
    at<int32_t>(frame.local<uint8_t>(0x20).address) = s20;
    constexpr int32_t half = kScreenLines / 2; // 0x78
    guest_call(kView3dDefine3dDeviceWindow, window, -0xa0, -half, 0xa0, half, 0xa0, half, -0xa0);
}

// Waits for the music to fade out.
void fadeMusicOut()
{
    // Pacing B5: one video field a pass at the video mode's rate (50 Hz in Europe), each standing for the 59.94 Hz
    // ticks of real time it took (rc_sound_pace.h), so the fade is as long in both versions.
    uint32_t passes = 0, serviced = 0;
    if (soundpace::logOn()) // RC_SOUND_PACE_LOG (a test aid): the wait's length
        soundpace::log("exit-fade-begin", static_cast<int32_t>(at<uint32_t>(kMusic + 0x14u)));
    while (at<uint32_t>(kMusic + 0x14u) != 0)
    {
        const uint32_t ticks = soundpace::take(soundpace::Item::ExitFade); // the last pass's time (1 on the first)
        ++passes;
        serviced += ticks;
        for (uint32_t k = 0; k < ticks && at<uint32_t>(kMusic + 0x14u) != 0; ++k)
        {
            soundpace::lead(k); // each tick's effect writes at its own time (rc_sound_pace.h)
            guest_call(kRevSfxPauseFade, 0);
            call(kSfxDoSfx);
            if (k == 0)
                guest_call(kSceGsSyncV, 0);
            call(kRCMusicFadeControl);
        }
    }
    soundpace::leadEnd();
    if (soundpace::logOn())
        soundpace::log("exit-fade-end", static_cast<int32_t>(passes), static_cast<int32_t>(serviced));
}

// Once a second: the frame rate.
void countFrames(uint32_t time, bool print)
{
    if (time - frameTime() < 1000u)
        return;
    const uint32_t count = frames();
    frameTime() = time;
    at<uint32_t>(kMain + 0x35cu) = count;
    if (print)
        guest_call(kPrintf, (sym::sec_rodata + 0x1028u), count);
    frames() = 0;
}

} // namespace

void MainInit()
{
    GuestFrame frame(0x80);
    guest_call(kPrintf, (sym::sec_rodata + 0xda0u));
    guest_call(kMemBlockInit, 0x500000, 0x1af0000);
    call(kDisplayInit);
    guest_call(kDisplaySetBackground, 0, 0, 0);
    call(kSysTimerInit);
    call(kInputInit);
    call(kCardConstruct);
    call(kCardInit);
    guest_call(kInputSetPadMode, 0, 0x16);
    guest_call(kInputSetPadMode, 4, 0x16);
    guest_call(kInputSetVibrationFlags, 0, 0);
    guest_call(kInputSetVibrationFlags, 4, 0);
    call(kFMInit);
    call(kBackdropInit);
    call(kSfxInitFirst);
    call(kBackdropDoInitialScreens);
    call(kDisplayDisable);
    if (guest_call<uint32_t>(kMemBlockAllocHi, kResHandle, 0x1194000) == 0)
        guest_call(kExit, 1);
    guest_call(kFMPrepareHi, 0x9c40);
    call(kLoadErrorInit);
    guest_call(kResInit, (sym::sec_sdata + 0x2f0u), at<uint32_t>(kResHandle), 0x1194000);
    call(kFMUnPrepare);
    guest_call(kMemBlockFree, kResHandle);
    call(kTEditInitPermTrackStructures);
    call(kTEditAllocPermTrackStructures);
    call(kDisplayEnable);
    call(kPhysicsInit);
    guest_call(kSfxInit, 1);
    RcApplyLanguage(); // RC (front.cpp)
    // Test aid: RC_SOUND_MODE=0|1|2 (mono, stereo, Dolby Surround) presets the mode a fresh card leaves at stereo, so an
    // RC_BOOT_LEVEL race can be traced in Dolby mode (NOTES.md "Native sound batch 2"). A loaded save sets its own.
    if (const char *mode = std::getenv("RC_SOUND_MODE"); mode && *mode >= '0' && *mode <= '2')
        G(sfxVarG).mode = *mode - '0';
    call(kRevSfxInit);
    call(kSfxOn);
    guest_call(kRCMusicInit, 0x24);
    call(kSfxInitReverb);
    guest_call(kTSOSetSFXCallBack, kRevSfxTSO);
    if (guest_call<uint32_t>(kInit3d, 0x3436, 0x111, 5, 0x2000, 0x7d0, 0x2328, 0x25800) == 0)
    {
        call(kInit3dClean);
        guest_call(kExit, 1);
    }
    defineWindow(frame, kWindow0, -kScreenLines / 2, 0xa0, kScreenLines / 2, 0xa0, kScreenLines / 2);
    at<uint8_t>(kMain + 0x369u) = 1;     // noHuman
    at<uint32_t>(kMain + 0x3a8u) = 1;    // pickupsOnOff
    at<uint32_t>(kMain + 0x3b0u) = 0xc4; // sfxVolume
    at<uint32_t>(kMain + 0x3b4u) = 3;    // iNumberOfLaps
    at<uint8_t>(kFrontEnd + 0x2d9u) = 5; // active
    at<uint8_t>(kMain + 0x368u) = 0;     // splitScreen
    at<uint32_t>(kMain + 0x3acu) = 0xc4; // musicVolume
    at<uint32_t>(kMain + 0x350u) = 0;    // lastRaceType
    at<uint32_t>(kFrontEnd + 0x25cu) = 0;
    guest_call(kInit3dWindows, kWindow0, 0);
    call(kUserInterfaceInit);
    call(kCarListInit);
    for (uint32_t off = 0x19cu; off <= 0x258u; off += 4u) // the time trial records
        at<int32_t>(kFrontEnd + off) = -1;
    toDo() = 1;
    at<uint8_t>(kFrontEnd + 0x2d9u) = 5;
    at<uint32_t>(kMain + 0xcu) = 0; // trackEdRace and the bytes after it
    guest_call(kClearAllSecrets, kMain + 0x3bcu);
    at<uint32_t>(kFrontEnd + 0x188u) = 1;
    at<uint32_t>(kFrontEnd + 0x18cu) = 3;
    at<uint32_t>(kFrontEnd + 0x190u) = 8;
    at<uint8_t>(kMain + 0x3e0u) = 4;
    at<uint8_t>(kMain + 0x3e2u) = 10;
    at<uint8_t>(kMain + 0x3e4u) = 0;
    at<uint8_t>(kFrontEnd + 0x2dau) = 0;
    at<uint32_t>(kFrontEnd + 0x158u) = 0;
    at<uint32_t>(kFrontEnd + 0x178u) = 0;
    at<uint32_t>(kFrontEnd + 0x194u) = 4;
    at<uint16_t>(kFrontEnd + 0x264u) = 0;
    at<uint16_t>(kFrontEnd + 0x266u) = 0;
    at<uint8_t>(kMain + 0x3dfu) = 4;
    at<uint8_t>(kMain + 0x3e1u) = 10;
    at<uint8_t>(kMain + 0x3e3u) = 0;
}

void MainFrontInit()
{
    int32_t tune = -1; // the tune to start once the loading movie is stopped (none: -1)
    {
        GuestFrame frame(0x30);
        guest_call(kLoadingInit, 1);
        for (const uint32_t f : {kMtlInit, kAColInit, kOColInit, kTColInit, kCarColInit, kGameTaskInit, kCameraInit, kAnimInit,
                                 kFrontEndInit, kRdrPolyInit, kRdrAlphaInit, kVfxLvlInit, kVfx2TSFXLvlInit})
            call(f);
        guest_call(kMeshSetQuality, 2);
        guest_call(kMirrorSet, at<uint32_t>(kMain + 0x398u));
        at<uint32_t>(kMain + 0x174u) = 0; // gameEndPos
        MainSetCars(static_cast<eCarSet>(0));
        if (status() == 0x40)
        {
            // Back from a race's results: the winner's or loser's tune.
            if (noHuman() >= 2)
                tune = at<uint16_t>(kAi + 0x64u) == 1 || at<uint16_t>(kAi + 0x66u) == 1 || players::anExtraWon() ? 0x65 : 0x64;
            else
                tune = at<uint16_t>(kAi + 0x64u) == 1 ? 0x65 : 0x64;
        }
        else if (at<uint32_t>(sym::firstEntryG) != 0 && at<uint32_t>(sym::memoryCardDontCareG) == 1) // firstEntryG, memoryCardDontCareG
            tune = 0x69;
    }
    // Enhancement: the original starts the tune here, before stopping the loading movie, so the menu music began
    // under the loading screen (the more so with the loading screens' 2-second hold). The movie is stopped first now,
    // then the tune starts as the menus come up. The same calls, in another order.
    guest_call(kMpegOnInterruptTERM, 1);
    if (tune >= 0)
    {
        GuestFrame frame(0x10);
        guest_call(kRCMusicPlayLevel, tune);
        guest_call(kRCMusicSetVol, at<uint32_t>(kMain + 0x3acu));
    }
}

void MainFrontProcess() { call(kFrontEndProcess); }

void MainFrontTerm()
{
    {
        GuestFrame frame(0x10);
        for (const uint32_t f : {kAnimTerm, kCameraTerm, kAColTerm, kOColTerm, kTColTerm, kCarColTerm, kGameTaskTerm, kVfxLvlTerm,
                                 kVfx2TSFXLvlTerm, kRdrPolyTerm, kRdrAlphaTerm, kFrontEndTerm})
            call(f);
    }
    guest_call(kMemBlockFree, kResHandle);
}

void MainTrackEdInit()
{
    {
        GuestFrame frame(0x20);
        at<uint32_t>(kCarList + 0x1e8u) = 0;
        at<uint32_t>(kCarList + 0x1e4u) = 0;
        call(kRCMusicStop);
        call(kLevelInit);
        call(kTEditInit);
        at<uint8_t>(kMain + 0x34au) = 0x63;
        guest_call(kCameraLvlInit, 0);
        guest_call(kTimerSetup, kTimer, 0, 0);
        guest_call(kMpegOnInterruptTERM, 1);
        guest_call(kRCMusicPlayLevel, 0x68);
        guest_call(kRCMusicSetVol, at<uint32_t>(kMain + 0x3acu));
        guest_call(kDisplaySetBackground, 0, 0, 0x64);
    }
    call(kRdrAlphaInit);
    // Vertical split screen (rc_split.h): the editor never sets up its camera; it draws with the one the last race or menu
    // left. If that was a half's, with a half's projection and side planes, it is set up again at its own angle, whole-screen
    // now (TEditInit cleared the split-screen byte).
    if (split::halfCamera())
        guest_call(sym::Rdr_SetupCamera, sym::rdrCameraG, static_cast<int32_t>(G(rdrCameraG).viewAngle));
}

// The track editor's frame loop, until it is left.
void MainTrackEdProcess()
{
    GuestFrame frame(0xe0);
    status() = 1;
    frames() = 0;
    frameTime() = guest_call<uint32_t>(kTimerGet, kTimer);
    guest_call(kCameraSetMode, kCamera, 0xc);
    call(kInputReset);
    uint32_t frameCount = 0;
    struct RateGuard
    {
        ~RateGuard() { frametick::leave(); } // after the music's fade, as the front end's
    } rateGuard;
    do
    {
        // Enhancement (pacing B0b, rc_frame_tick.h): the editor's per-pass logic at the logic tick's rate, so 59.94 Hz
        // in Europe too (its vblank otherwise at 50 Hz); the editor never draws faster.
        frametick::setFast(frametick::Owner::Editor, false);
        frametick::beginPass();
        frametick::logSecond();
        const uipace::Pass uiPass(uipace::Loop::Editor); // pacing B4: the editor's menus step this pass's time
        call(kRdrStartFrame);
        call(kApplyDefaultState);
        call(kGfxP2ZWriteEnable);
        call(kInputSnapshot);
        const uint32_t time = guest_call<uint32_t>(kTimerGet, kTimer);
        gameTime() = time;
        guest_call(kTEditControl, time);
        for (uint32_t k = 0; k < uiPass.n; ++k) // pacing B4: the editor camera's damping, once per 59.94 Hz tick
            guest_call(kCameraProcess, time, 0);
        for (uint32_t k = 0, n = soundpace::take(soundpace::Item::EditorService); k < n; ++k) // pacing B5: a slow pass's ticks
        {
            soundpace::lead(k); // each tick's effect writes at its own time (rc_sound_pace.h)
            call(kSfxDoSfx);
        }
        soundpace::leadEnd();
        if (guest_call<uint32_t>(kInit3dFrame, kWindow0, at<uint32_t>(kCurrentCamera) + 0x24u, time, 0) == 0)
            return;
        call(kTileFrameInit);
        enhance::editorPass(); // enhancement: the editor's view distance (its Options page, tedit::wholeView)
        guest_call(kTEditDisplay, time, ++frameCount);
        countFrames(time, false);
        guest_call(kFontPrint, 0x294, 0x2e, (sym::sec_sdata + 0x2f8u));
        guest_call(kDisplayRenderFrameProfile, 0);
        call(kRdrAlphaAddToDmaChain);
        call(kRdrEndFrame);
        frames() = frames() + 1;
    } while (status() == 1);
    call(kSfxDoSfx);
    fadeMusicOut();
}

void MainTrackEdTerm()
{
    {
        GuestFrame frame(0x10);
        call(kTEditTerm);
        call(kRdrAlphaTerm);
        call(kLevelTerm);
    }
    guest_call(kMemBlockFree, kResHandle);
}

void MainGameInit()
{
    {
        GuestFrame frame(0x20);
        for (const uint32_t f : {kMtlInit, kAColInit, kOColInit, kTColInit, kCarColInit, kGameTaskInit, kCameraInit, kAnimInit, kRCMusicStop})
            call(f);
        guest_call(kPrintf, (sym::sec_rodata + 0xdb8u));
        call(kSkinAnimInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xdd8u));
        call(kObjectInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xdf0u));
        guest_call(kPlayerInit, noHuman());
        guest_call(kPrintf, (sym::sec_rodata + 0xe08u));
        guest_call(kAIInit, noAI());
        guest_call(kPrintf, (sym::sec_rodata + 0xe20u));
        call(kAINodeInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xe38u));
        call(kWheelInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xe50u));
        call(kVfxInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xe68u));
        call(kHudInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xe80u));
        call(kPhysicsLevelInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xe98u));
        call(kLevelInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xeb8u));
        call(kTSOInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xee0u));
        call(kTBoxInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xf00u));
        call(kPickupInit);
        guest_call(kMirrorSet, at<uint32_t>(kMain + 0x398u));
        guest_call(kPrintf, (sym::sec_rodata + 0xf18u));
        guest_call(kRevSfxInitAmbient, 1);
        call(kPathInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xf30u));
        guest_call(kLevelLoad, level());
        call(kRdrShapeInit);
        if (level() != 0x61) // not a track editor track
        {
            call(kRdrSkinInit);
            call(kRdrWaterInit);
        }
        MainScreenGameInit(splitScreen());
        // The level's first message (the list ends with -1): its value for the pause menu.
        uint32_t p = at<uint32_t>(at<uint32_t>(kLevel) + 0x44u);
        const uint32_t target = at<uint32_t>(kPauseMenu);
        while (at<int32_t>(p) != -1)
            p += 0x14u;
        at<uint32_t>(target + 0x2cu) = at<uint32_t>(p + 8u);
        at<uint8_t>(kMain + 0x36bu) = 0;
    }
    call(kInputReset);
}

void MainGameLevelInit()
{
    {
        GuestFrame frame(0x40);
        at<uint32_t>(kTimerResumed) = 0;
        guest_call(kMpegOnInterruptTERM, 1);
        guest_call(kVSyncCallback, sym::VSyncCallbackFunction);
        call(kTaskInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xf48u));
        guest_call(kTimerSetup, kTimer, 0, 1);
        gameTime() = 0;
        at<uint32_t>(kMain + 0x39cu) = 1;
        at<uint16_t>(kMain + 0x366u) = 0;
        for (const uint32_t f : {kAColLvlInit, kOColLvlInit, kTColLvlInit, kCarColLvlInit, kRdrParticleInit, kRdrPolyInit, kRdrAlphaInit,
                                 kVfxLvlInit, kDepthCueInit})
            call(f);
        guest_call(kObjectCreateCars, gameTime());
        guest_call(kPrintf, (sym::sec_rodata + 0xf60u));
        call(kAISetupCars);
        guest_call(kPrintf, (sym::sec_rodata + 0xf78u));
        guest_call(kCameraLvlInit, splitScreen());
        guest_call(kPrintf, (sym::sec_rodata + 0xf98u));
        call(kGameTaskLvlInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xfb8u));
        call(kWeaponInit);
        guest_call(kPrintf, (sym::sec_rodata + 0xfd0u));
        guest_call(kDepthCueSet, 0x61a8, splitScreen());
        guest_call(kMeshSetQuality, splitScreen() == 0 ? 2 : 0);
        call(kAnimReinit);
        guest_call(kRandomSetSeed, online::on() ? online::seed() : at<uint32_t>((sym::sysTimerVarG + 0x8u)));
        online::seedRace();
        if (at<uint32_t>(kMain + 0x3a8u) != 0)
        {
            guest_call(kPrintf, (sym::sec_rodata + 0xff0u));
            guest_call(kPickupAllSpawn, 0);
        }
        call(kHudCreate);
        call(kVfx2TSFXLvlInit);
        PauseMenuScan();
        guest_call(kMenuInitScan, at<uint32_t>(at<uint32_t>(kLevel) + 0x44u), 1);
        BuildResults(0);
        const uint32_t cupNo = cup();
        at<uint32_t>(kMain + 0x174u) = 0;
        if (cupNo != 0 && level() == at<uint8_t>(kMain + 0x340u))
        {
            // The cup's first race.
            ClearRanking();
            ClearChampionshipPoints();
        }
        SetChampionshipPoints();
        ClearRankingDisplay();
        guest_call(kPrintf, (sym::sec_rodata + 0x1008u));
        guest_call(kInputSetVibrationFlags, 0, 0);
    }
    guest_call(kInputSetVibrationFlags, 4, 0);
}

void MainGameProcess()
{
    GuestFrame frame(0xf0);
    const uint32_t temp = frame.local<uint8_t>(0x40).address;
    frames() = 0;
    online::raceBegin();
    frameTime() = guest_call<uint32_t>(kTimerGet, kTimer);
    guest_call(kFontSet, at<uint32_t>(at<uint32_t>(at<uint32_t>(kLevel) + 0x40u) + 0x4cu));
    call(kInputReset);
    const auto playTune = [&]
    {
        if (level() < 0x61)
            guest_call(kRCMusicPlayLevel, level());
        else
            guest_call(kRCMusicPlayTrackEdit, guest_call<uint32_t>(kTEditGetSoundTrackNdxForTrack));
    };
    RcRefreshRace(true); // enhancement: the frame rate setting (Game Options > Graphics, PS2X_REFRESH_HZ)
    frontinterp::k1Forget(1);
    if (status() == 0x10)
    {
        playTune();
        guest_call(kRCMusicSetVol, at<uint32_t>(kMain + 0x3acu));
    }
    else
    {
        at<uint32_t>(kMusic + 0x150u) = 1;
        playTune();
        guest_call(kRCMusicSetVol, 0);
    }
    // Enhancement: above the video rate, the loop's per-frame logic (input, sound and music steps, the pause and results
    // menus, rain and glint ageing, tint steps, animated textures, the frame counter) runs on video-rate ticks
    // (rc_frame_tick.h); the passes between them draw the race (blended by smooth motion) and send the tick's pause
    // menu again. The physics keeps its own 20 ms clock either way. RC_FRAME_TICK=0: every pass steps, as before.
    // The tints (pacing B0a, REALTIME_PACING_DESIGN.md): the trigger boxes add to each object's target tint (+8..+0xb)
    // on every pass, and only a tick resets it, so on the passes between ticks both the current tint (+4..+7) and the
    // target are held from before the boxes and put back after the draw; the target then builds up once per tick.
    std::vector<uint32_t> tintHold; // per object: its address, current tints, target tints
    uint32_t raceTicks = 0;         // RC_TICK_LOG=2
    // An online race on a PC that draws fewer pictures than there are ticks: a tick whose picture is left out. What a pass below does
    // to the race, in its order.
    const auto tickUndrawn = [&]
    {
        online::tick();
        const uint32_t time = guest_call<uint32_t>(kTimerGet, kTimer);
        guest_call(kVertAnimFrameUpdate, time);
        gameTime() = time;
        guest_call(kTaskProcess, time);
        call(kTBoxProcess);
        call(kRdrParticleProcess);
        call(kAIDoRaceOrder);
        if (ps2x::checklog::on())
            ps2x::checklog::line("R %u %d %08x", raceTicks, static_cast<int>(gameTime()), RcRaceStateHash());
        RcSceneryUndrawn(static_cast<tTime>(gameTime())); // (some of the scenery that cars can hit sits on its animation)
        call(kObjectResetAllTint);
        RcInterpEndDraw();
        if (ps2x::checklog::on())
        {
            uint32_t place = 0, all = 0;
            RcCarStateHash(place, all);
            ps2x::checklog::line("P %u %08x %08x", raceTicks, place, all);
        }
        ++raceTicks;
        online::check();
        guest_call(kObjectSfxDoAll, splitScreen(), gameTime()); // (the oil on the computer's cars ends here)
    };
    const auto holdTints = [&tintHold]()
    {
        tintHold.clear();
        for (uint32_t i = 0; i < at<uint32_t>(sym::objectVarG + 0x170u); ++i)
            if (const uint32_t obj = at<uint32_t>(sym::objectVarG + 4u * i))
            {
                tintHold.push_back(obj);
                tintHold.push_back(at<uint32_t>(obj + 4u));
                tintHold.push_back(at<uint32_t>(obj + 8u));
            }
    };
    // Pacing B3: with RC_REALTIME on the draws step the current tint in real time (ObjectRenderAll), so only the target
    // is put back; the boxes still add to it once per tick.
    const auto releaseTints = [&tintHold]()
    {
        const bool current = !realtime();
        for (size_t k = 0; k + 2 < tintHold.size(); k += 3)
        {
            if (current)
                at<uint32_t>(tintHold[k] + 4u) = tintHold[k + 1];
            at<uint32_t>(tintHold[k] + 8u) = tintHold[k + 2];
        }
        tintHold.clear();
    };
    do
    {
        const bool stopped = (at<uint32_t>(kTimer) & 1u) != 0u; // paused: the race timer stopped
        const bool logic = frametick::beginPass(stopped);
        // (an online race that waits for somebody's inputs still has logic passes, for the pause menu: the race stands still in them)
        const bool steps = logic && !stopped && online::simulates();
        if (steps)
        {
            for (int k = online::extraTicks(); k > 0; --k)
                tickUndrawn();
            online::tick();
        }
        frametick::logSecond();
        call(kRdrStartFrame);
        call(kApplyDefaultState);
        if (logic && !(online::on() && !stopped)) // (an online race has read the pads already)
            call(kInputSnapshot);
        const uint32_t time = guest_call<uint32_t>(kTimerGet, kTimer);
        // (with the tick clock the time stands still between ticks: what has passed since the last one is added for the picture)
        presenttime::update(static_cast<int32_t>(time) + (online::racing() && !stopped ? frametick::sinceTickMs() : 0)); // the draw-time blends' even presentation time (rc_frame_tick.h)
        guest_call(kVertAnimFrameUpdate, time);
        gameTime() = time;
        guest_call(kTaskProcess, time);
        ps2x::crashinfo::test(ps2x::crashinfo::Place::GameFrame); // RC_CRASH_TEST
        RcCameraFrame(static_cast<int32_t>(time));       // enhancement (pacing B1): the race cameras run once a drawn frame
        RcInterpBeginCamera(static_cast<int32_t>(time)); // enhancement: the frame's cameras between physics steps
        SetFrameWindow(0, static_cast<tTime>(gameTime()));
        if (!logic)
            holdTints(); // the trigger boxes add to the target tints and the draws step the tints: once per tick
        call(kTBoxProcess);
        // Enhancement: the drawing below rolled the game's rand() (effects' sparkle, podium hops); on the passes between
        // logic ticks its state is put back afterwards, so the AI's random route choices do not depend on the frame rate.
        // Since pacing B0b the drawing uses the presentation random source (rc_realtime.h) and this only matters with
        // RC_REALTIME=0.
        const uint32_t randHeld = randState();
        if (logic)
            call(kRdrParticleProcess);
        call(kMeshInitFrame);
        guest_call(kInit3dChangeViewcone, at<uint16_t>(kCamera + 0x574u));
        guest_call(kLsFrameInit, gameTime(), splitScreen(), 0);
        guest_call(kGfxP2Tex, at<uint32_t>(at<uint32_t>((sym::visFxVarG + 0x6cu)) + 0x60u));
        call(kGfxP2RenderDmaSend);
        // Enhancement (pacing B0a): the race order on logic ticks only, as at the video rate. It does one bubble-sort
        // pass per call and toggles bOvertaking, so every pass made the order, overtaking flags and race end depend
        // on the frame rate.
        if (logic && (steps || !online::on()))
        {
            frametick::countRaceOrder();
            call(kAIDoRaceOrder);
        }
        RcInterpBeginDraw(static_cast<int32_t>(time)); // enhancement: cars and cameras drawn between physics steps
        RcCameraTrace(static_cast<int32_t>(time));
        guest_call(kMemset, temp, 0, 0xc);
        {
            const uint32_t t = gameTime();
            at<uint32_t>(kMain + 0x378u) = 0;
            SetFrameWindow(0, static_cast<tTime>(t));
        }
        viewTag(0);
        if (level() != 0x61)
            call(kLsRenderWorld);
        else
            call(kTEditRenderGameTrack);
        call(kVfxRenderShadows);
        call(kObjectRenderAll);
        call(kVertAnimRender);
        guest_call(kTSORender, gameTime());
        guest_call(kPickupRenderAll, gameTime());
        guest_call(kHudPanel, at<uint32_t>(at<uint32_t>(kCurrentCamera) + 0xacu), 0);
        guest_call(kWeaponRenderAll, 0);
        call(kRdrAlphaAddToDmaChain);
        call(kApplyDefaultState);
        vfxpace::projectilesDraw(); // pacing B3: the rocket and the bomb between their runs
        call(kVfxRender);
        vfxpace::projectilesRestore();
        call(kApplyDefaultState);
        call(kGfxP2RenderDmaSend);
        for (int32_t view = 1; view < players::viewCount(splitScreen()); ++view) // the second picture, as the original; then the others'
        {
            SetFrameWindow(split::windowOf(view), static_cast<tTime>(gameTime()));
            guest_call(kInit3dChangeViewcone, at<uint16_t>(players::cameraAddr(view) + 0x574u));
            guest_call(kLsFrameInit, gameTime(), splitScreen(), view);
            guest_call(kMemset, temp, 0, 0xc);
            {
                const uint32_t t = gameTime();
                at<uint32_t>(kMain + 0x378u) = static_cast<uint32_t>(view);
                SetFrameWindow(split::windowOf(view), static_cast<tTime>(t));
            }
            viewTag(static_cast<uint32_t>(view));
            if (level() != 0x61)
                call(kLsRenderWorld);
            else
                call(kTEditRenderGameTrack);
            call(kVertAnimRender);
            call(kObjectRenderAll);
            call(kVfxRenderShadows);
            guest_call(kTSORender, gameTime());
            call(kApplyDefaultState);
            guest_call(kPickupRenderAll, gameTime());
            guest_call(kHudPanel, at<uint32_t>(at<uint32_t>(kCurrentCamera) + 0xacu), view);
            guest_call(kWeaponRenderAll, view);
            call(kRdrAlphaAddToDmaChain);
            call(kApplyDefaultState);
            vfxpace::projectilesDraw(); // pacing B3: the rocket and the bomb between their runs
            call(kVfxRender);
            vfxpace::projectilesRestore();
            call(kApplyDefaultState);
            if (view + 1 < players::viewCount(splitScreen()))
                call(kGfxP2RenderDmaSend); // as after the first picture
        }
        if (logic && (steps || !online::on()) && ps2x::checklog::on())
            ps2x::checklog::line("R %u %d %08x", raceTicks, static_cast<int>(gameTime()), RcRaceStateHash()); // the corpus
        if (logic && (steps || !online::on()) && (frametick::logLevel() > 0 || ps2x::checklog::on()))
        {
            // RC_TICK_LOG: the largest target tint byte this tick's draw stepped towards, and RC_TICK_LOG=2 the race state
            uint32_t most = 0;
            for (uint32_t i = 0; i < at<uint32_t>(sym::objectVarG + 0x170u); ++i)
                if (const uint32_t obj = at<uint32_t>(sym::objectVarG + 4u * i))
                    for (uint32_t k = 0; k < 4; ++k)
                        most = std::max<uint32_t>(most, at<uint8_t>(obj + 8u + k));
            frametick::noteTintTarget(most);
            RcRaceResultLog(false);
            if (frametick::logLevel() >= 2)
                std::fprintf(stderr, "[tick-hash] %u %u %08x\n", raceTicks, time, RcRaceStateHash());
            ++raceTicks;
        }
        if (logic)
            call(kObjectResetAllTint);
        else
            releaseTints();
        RcInterpEndDraw();
        if (logic && (steps || !online::on()) && ps2x::checklog::on())
        {
            uint32_t place = 0, all = 0;
            RcCarStateHash(place, all);
            ps2x::checklog::line("P %u %08x %08x", raceTicks - 1u, place, all); // the corpus: each car exactly
        }
        if (steps)
            online::check();
        if (!logic)
            randState() = randHeld;
        SetFrameWindow(2, static_cast<tTime>(gameTime()));
        if (logic)
        {
            // Pacing B5 (rc_sound_pace.h): the sound service's ticks in real time. On a logic tick at 60 frames a
            // second or more this is one tick, as before; below that a frame runs the ticks it stands for: the engine
            // slide and the ambient start fade step that many times inside their calls, and the pause fade, SfxDoSfx
            // (key-on delays, the stop fade, one batch each) and the music fade (one volume RPC each, its chain after
            // the fade's last step) run once per tick.
            const uint32_t serviceTicks = soundpace::take(soundpace::Item::RaceService);
            {
                const soundpace::Steps steps(serviceTicks);
                const soundpace::EngineSteps engine(soundpace::takeGame(soundpace::GameItem::Engine));
                guest_call(kObjectSfxDoAll, splitScreen(), gameTime());
                guest_call(kRevSfxUpdateAmbient, splitScreen());
            }
            for (uint32_t k = 0; k < serviceTicks; ++k)
            {
                soundpace::lead(k); // each tick's effect writes at its own time (rc_sound_pace.h)
                guest_call(kRevSfxPauseFade, 0);
                call(kSfxDoSfx);
                call(kRCMusicFadeControl);
            }
            soundpace::leadEnd();
            padfx::frame(padfx::Where::Race); // enhancement: the controllers' light bars (rc_padfx.h)
        }
        if (splitScreen() != 0)
            SetFrameWindow(2, static_cast<tTime>(gameTime()));
        if (status() != 0x10)
        {
            if (logic)
            {
                const bool keep2d = frametick::fast();
                if (keep2d)
                    frontinterp::k1Begin(1); // kept for the passes between ticks
                const uipace::Pass uiPass(uipace::Loop::Pause); // pacing B4: the menus' counters step this tick's time
                if (online::on() || CheckPads(noHuman()) == 0)
                    PauseMenuProcess(ptr32<mainClass>(kMain));
                if (keep2d)
                    frontinterp::k1End(1);
            }
            else
                frontinterp::k1Replay(1);
        }
        if (logic && status() == 0x10 && guest_call<uint32_t>(kInputTestAnyKeyHeld) != 0)
            MainDemoEndTask(ptr32<void>(at<uint32_t>(kMain + 0x388u)), static_cast<tTime>(at<uint32_t>(kMain + 0x380u)));
        if (online::on() && online::over() && (status() == 1 || status() == 0x20)) // the host left, or the connection is lost
        {
            toDo() = 1;
            at<uint16_t>(kMain + 0x366u) = 0;
            status() = 4;
            guest_call(kRevSfxStopAll, 1);
        }
        countFrames(time, true);
        guest_call(kDisplayRenderFrameProfile, splitScreen());
        if (at<uint32_t>(kTimerResumed) == 0)
        {
            at<uint32_t>(kTimerResumed) = 1;
            if ((at<uint32_t>(kTimer) & 1u) != 0 && status() != 4)
                guest_call(kTimerResume, kTimer);
        }
        call(kGfxP2RenderDmaSend);
        if (at<uint32_t>(sym::playerVarG + 0xcu) & 0x800u)
            status() = 8;
        call(kRdrEndFrame);
        frames() = frames() + 1;
    } while (status() == 1 || status() == 0x20 || status() == 0x10);
    if (frametick::logLevel() > 0 || ps2x::checklog::on())
        RcRaceResultLog(true);
    RcRefreshRace(false);
    online::raceEnd();
    call(kSfxDoSfx);
    if (status() != 2)
        MainScreenGameInit(0);
    call(kInputClearVibrationVals);
    guest_call(kPlayerSetVibrate, 0, 0, 0);
    guest_call(kPlayerSetVibrate, 0, 0, 1);
    ps2_input_bindings::setPlayers(1);
    ps2_input_bindings::setMenuOwner(-1);
    fadeMusicOut();
    guest_call(kRevSfxStopAll, status() == 2 ? 0 : 1);
    // Up to 30 frames for both pads to report in.
    for (int32_t count = 0; (at<uint32_t>(sym::inputVarG + 0x100u) == 0 || at<uint32_t>(sym::inputVarG + 0x104u) == 0) && count < 0x1e; ++count)
    {
        guest_call(kSceGsSyncV, 0);
        call(kInputSnapshot);
    }
}

void MainGameLevelTerm()
{
    {
        GuestFrame frame(0x10);
        call(kAnimLvlTerm);
        SaveChampionshipPoints();
        for (const uint32_t f : {kHudDelete, kWeaponTerm, kObjectDeleteAll, kPickupDeleteAll, kVfxLvlTerm, kVfx2TSFXLvlTerm, kRdrParticleTerm,
                                 kRdrPolyTerm, kRdrAlphaTerm, kGameTaskLvlTerm, kTaskTerm, kCameraLvlTerm, kAColLvlTerm, kOColLvlTerm,
                                 kTColLvlTerm})
            call(f);
    }
    call(kCarColLvlTerm);
}

void MainGameTerm()
{
    {
        GuestFrame frame(0x30);
        call(kRdrShapeTerm);
        if (level() != 0x61)
        {
            call(kRdrSkinTerm);
            call(kRdrWaterTerm);
        }
        for (const uint32_t f : {kAINodeTerm, kWheelTerm, kPlayerTerm, kObjectTerm, kVfxTerm, kHudTerm, kPhysicsLevelTerm, kTBoxTerm,
                                 kPickupTerm, kTSOTerm, kLevelTerm})
            call(f);
        if (level() == 0x61)
        {
            call(kTEditFreeTrackAINodes);
            call(kTEditFreeTrackALF);
            call(kTEditLevelTerm);
        }
        for (const uint32_t f : {kAnimTerm, kCameraTerm, kPathTerm, kAColTerm, kOColTerm, kTColTerm, kCarColTerm, kSkinAnimTerm, kGameTaskTerm})
            call(f);
    }
    guest_call(kMemBlockFree, kResHandle);
}

void MainTerm()
{
    {
        GuestFrame frame(0x20);
        for (const uint32_t f : {kCarListTerm, kUserInterfaceTerm, kTEditFreePermTrackStructures, kTexFreeIntermediateResData, kPhysicsTerm})
            call(f);
        guest_call(kMemBlockFree, kResHandle);
        for (const uint32_t f : {kResTerm, kLoadErrorTerm, kCardUnInit, kInputTerm, kSysTimerTerm, kInit3dClean, kDisplayTerm, kBackdropTerm,
                                 kMemBlockTerm})
            call(f);
    }
    guest_call(kPrintf, (sym::sec_rodata + 0x1038u));
}

// The three windows: player 1's (full screen, or the top half when split), player 2's (the bottom half) and the
// overlay's.
void MainScreenGameInit(int32_t i)
{
    {
        GuestFrame frame(0xa0);
        if (i == 0)
            defineWindow(frame, kWindow0, -kScreenLines / 2, 0xa0, kScreenLines / 2, 0xa0, kScreenLines / 2);
        else
        {
            defineWindow(frame, kWindow0, -0x3c, 0xa0, 0x3c, 0xa0, 0x3c);
            defineWindow(frame, kWindow1, -0x3c, 0xa0, 0x3c, 0xa0, 0xb4);
            defineWindow(frame, kWindow2, -0x78, 0xa0, 0x78, 0xa0, 0x78);
            guest_call(kInit3dWindows, kWindow0, 0);
            guest_call(kInit3dWindows, kWindow1, 1);
        }
    }
    guest_call(kInit3dWindows, i == 0 ? kWindow0 : kWindow2, i == 0 ? 0 : 2);
}

// Makes a window current: its camera, the 3D frame, the scissor for its half of the screen and the 2D offset.
void SetFrameWindow(int32_t windowId, tTime time)
{
    {
        GuestFrame frame(0x20);
        if (windowId != 2)
        {
            at<uint32_t>(kFrameMode) = 0;
            at<uint32_t>(kFrameSplit) = 0;
            at<uint32_t>(kCurrentCamera) = players::cameraAddr(split::viewOfWindow(windowId)); // windows 0 and 1, 3 and 4; 2 is the whole screen
        }
        const auto send = [&](uint32_t mode)
        {
            at<uint32_t>(kFrameMode) = mode;
            call(kGfxP2RenderDmaSend);
        };
        split::frameWindow(windowId); // enhancement: vertical split screen (rc_split.h)
        int sx1, sy1, sx2, sy2;
        const bool sideBySide = split::scissor(windowId, sx1, sy1, sx2, sy2);
        if (windowId == 0)
        {
            guest_call(kInit3dFrame, kWindow0, at<uint32_t>(kCurrentCamera) + 0x24u, time, splitScreen());
            if (splitScreen() != 0)
            {
                if (sideBySide) // the left half, no vertical offset
                    guest_call(kRdrStateSetScissor, 0, sx1, sy1, sx2, sy2);
                else
                    guest_call(kRdrStateSetScissor, 0, scissorLeft(), scissorTop(), scissorRight(), split::kSecondHalfTop - 1);
                at<uint32_t>(kFrameSplit) = 1;
                send(sideBySide ? 0u : 0xc2700000u); // -60.0f
            }
            else
            {
                guest_call(kRdrStateSetScissor, 0, scissorLeft(), scissorTop(), scissorRight(), scissorBottom());
                at<uint32_t>(kFrameMode) = 0;
                at<uint32_t>(kFrameSplit) = 0;
                call(kGfxP2RenderDmaSend);
            }
        }
        else if (windowId != 2) // player 2's, and views 3 and 4 (rc_split.h windowOf), which are always quarters
        {
            guest_call(kInit3dFrame2, kWindow1, at<uint32_t>(kCurrentCamera) + 0x24u, time, 0);
            if (sideBySide) // the right half
                guest_call(kRdrStateSetScissor, 0, sx1, sy1, sx2, sy2);
            else
                guest_call(kRdrStateSetScissor, 0, scissorLeft(), split::kSecondHalfTop, scissorRight(), scissorBottom());
            at<uint32_t>(kFrameSplit) = static_cast<uint32_t>(split::viewOfWindow(windowId) + 1);
            send(sideBySide ? 0u : 0x42700000u); // 60.0f
        }
        else
        {
            guest_call(kRdrStateSetScissor, 0, scissorLeft(), scissorTop(), scissorRight(), scissorBottom());
            at<uint32_t>(kFrameMode) = 0;
            at<uint32_t>(kFrameSplit) = 0;
            call(kGfxP2RenderDmaSend);
        }
    }
    call(kApplyDefaultState);
}

// The game's own printf (MAIN.c) prints nothing: its body was compiled out, leaving a variadic function that stores its
// variable arguments ($a1-$t3 as doublewords, and in the Europe version also $f12, $f14, $f16 and $f18) into its 0x80-byte
// frame and returns ($v0 untouched). The recompiled build replaces it with the runtime's printf, which formats the text
// (shown only in logging builds) and returns its length; the native one does what the game's does.
void printf()
{
    const R5900Context &ctx = g_runtime->eeScheduler().runningContext();
    const uint32_t frame = getRegU32(&ctx, 29) - 0x80u;
    for (int r = 5; r <= 11; ++r)
    {
        const uint64_t value = GPR_U64((&ctx), r);
        std::memcpy(guest_host(frame + 0x48u + 8u * static_cast<uint32_t>(r - 5)), &value, 8);
    }
}

// The boot: the IOP rebooted with the game's image and its modules loaded, then the mode loop. MainLoop returns only
// when a mode asks to quit (status 8), which no menu does.
int32_t ps2_main()
{
    GuestFrame frame(0x20);
    guest_call(sym::__main);
    guest_call(sym::sceSifInitRpc, 0);
    guest_call(sym::sceCdInit, 0);
    const uint32_t iopImage = sym::sec_rodata + 0xcb0u; // the IOP's image on the disc
    while (guest_call<int32_t>(sym::sceSifRebootIop, iopImage) == 0)
        ;
    while (guest_call<int32_t>(sym::sceSifSyncIop) == 0)
        ;
    guest_call(sym::sceSifInitRpc, 0);
    guest_call(sym::sceCdInit, 0);
    guest_call(sym::sceCdMmode, 1);
    guest_call(sym::sceFsReset);
    for (const uint32_t module : {0xcd0u, 0xcf0u, 0xd10u, 0xd28u, 0xd48u, 0xd60u, 0xd80u}) // the IOP modules' names
        guest_call(sym::sceSifLoadModule, sym::sec_rodata + module, 0, 0);
    guest_call(sym::sceCdDiskReady, 0);
    at<uint32_t>(sym::stackStartG) = frame.local<uint8_t>(0).address; // main's $sp
    guest_call(sym::MainLoop);
    return 0;
}

// The mode loop. mainVarG.toDo picks the next mode (1 front end, 2 track editor, 3 a race or a cup, 4 the attract demo)
// and mainVarG.status what a mode ended with (2 restart the level, 4 and 0x40 back to the menus, 8 quit). Every call goes
// through the dispatcher, so the overrides' wrappers (RC_BOOT_LEVEL's MainFrontProcess, MainGameLevelInit) still apply.
void MainLoop()
{
    GuestFrame frame(0xa0);
    at<uint8_t>(kMain + 0x34au) = 3;
    do
    {
        call(sym::MainInit);
        uint32_t mode = toDo();
        for (;;)
        {
            at<uint32_t>(kMain + 8u) = mode; // the mode before
            if (mode == 2)
            {
                call(sym::MainTrackEdInit);
                call(sym::MainTrackEdProcess);
                call(sym::MainTrackEdTerm);
            }
            else if (mode == 1)
            {
                call(sym::MainFrontInit);
                call(sym::MainFrontProcess);
                const uint32_t next = toDo();
                if (next != 2)
                {
                    guest_call(sym::MainSetCars, next == 4 ? 2 : 3);
                    online::setUpCars();
                }
                call(sym::MainFrontTerm);
                guest_call(kLoadingInit, toDo());
            }
            else if (mode == 3 || mode == 4)
            {
                // A race (each level of a cup, each restart) or the demo, until the menus or a quit.
                uint32_t ended;
                do
                {
                    call(sym::MainGameInit);
                    if (mode == 3)
                    {
                        do
                        {
                            status() = 1;
                            call(sym::MainGameLevelInit);
                            call(sym::MainGameProcess);
                            call(sym::MainGameLevelTerm);
                        } while (status() == 2);
                        call(sym::MainGameTerm);
                        guest_call(kLoadingInit, toDo());
                    }
                    else
                    {
                        call(sym::MainGameLevelInit);
                        // Ends the demo after 30 s. RC_DEMO_SECS=<n> lengthens it (whole-lap test runs with RC_BOOT_LEVEL).
                        static const uint32_t demoMs = [] {
                            const char *v = std::getenv("RC_DEMO_SECS");
                            const int secs = v ? std::atoi(v) : 0;
                            return secs > 0 ? static_cast<uint32_t>(secs) * 1000u : 30000u;
                        }();
                        guest_call(sym::TaskSet, kMain + 0x37cu, sym::MainDemoEndTask, 1, demoMs);
                        guest_call(sym::TaskCachedInsert, kMain + 0x37cu);
                        call(sym::MainGameProcess);
                        call(sym::MainGameLevelTerm);
                        call(sym::MainGameTerm);
                    }
                    ended = status();
                } while (ended != 8 && ended != 4 && ended != 0x40);
            }
            else
                guest_checkpoint(); // no mode: the original spins here (its backward branch is a scheduling point)
            if (status() == 8)
                break;
            mode = toDo();
        }
        call(sym::MainTerm);
    } while (status() != 8);
}

} // namespace rc

RC_DECOMP_FN_BLOCKING(MainInit)           // Once, at start-up.
RC_DECOMP_FN_BLOCKING(MainFrontInit)      // Front end set-up: loads and plays music.
RC_DECOMP_FN_BLOCKING(MainFrontProcess)   // The front end's frame (FrontEndProcess).
RC_DECOMP_FN_BLOCKING(MainFrontTerm)
RC_DECOMP_FN_BLOCKING(MainGameInit)       // Loads the level.
RC_DECOMP_FN_BLOCKING(MainGameLevelInit)
RC_DECOMP_FN_BLOCKING(MainGameProcess)    // The race's frame loop.
RC_DECOMP_FN_BLOCKING(MainGameLevelTerm)
RC_DECOMP_FN_BLOCKING(MainGameTerm)
// The boot and the mode loop, the track editor's set-up, frame loop and tear-down, and the shut-down: offline their
// callees are scripted fakes that log each call and change the mode and status (main_fuzz.cpp).
RC_DECOMP_FN_BLOCKING_SETUP(ps2_main, rc::fuzz::mainBoot)
RC_DECOMP_FN_BLOCKING_SETUP(MainLoop, rc::fuzz::mainLoop)
RC_DECOMP_FN_BLOCKING_SETUP_HEAP(MainTrackEdInit, rc::fuzz::mainTrackEdInit)
RC_DECOMP_FN_BLOCKING_SETUP(MainTrackEdProcess, rc::fuzz::mainTrackEdProcess)
RC_DECOMP_FN_BLOCKING_SETUP_HEAP(MainTrackEdTerm, rc::fuzz::mainTrackEdTerm)
RC_DECOMP_FN_BLOCKING_SETUP(MainTerm, rc::fuzz::mainTerm)

namespace {
// The game's printf as its instructions are (the recompiler made it the runtime's printf): the variable arguments
// stored into the frame below $sp, nothing else.
void printfInstructions(uint8_t *, R5900Context *ctx, PS2Runtime *)
{
    const uint32_t sp = getRegU32(ctx, 29) - 0x80u;
    for (int r = 5; r <= 11; ++r)
    {
        const uint64_t value = GPR_U64(ctx, r);
        std::memcpy(rc::guest_host(sp + 0x48u + 8u * static_cast<uint32_t>(r - 5)), &value, 8); // sd $a1-$t3, 0x48-0x78
    }
    ctx->pc = getRegU32(ctx, 31);
}
} // namespace
RC_DECOMP_FN_SETUP_REFERENCE(printf, rc::fuzz::mainPrintf, printfInstructions)
RC_DECOMP_FN_SETUP_HEAP(MainScreenGameInit, rc::fuzz::mainScreen)
RC_DECOMP_FN_SETUP_HEAP(SetFrameWindow, rc::fuzz::mainFrameWindow)
