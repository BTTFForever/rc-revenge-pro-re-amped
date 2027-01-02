// The enhanced recomp's settings (rc_settings.h) and each player's bindings (runtime/ps2_input_bindings.h) as pages of
// the game's own menus.
//
// Front end: Game Options > Screen Adjust (the PS2's picture position, not needed on a PC) becomes Display (the
// screen's contents and layout), with Graphics (how the picture is drawn) below it: the rows are kDisplayRows and
// kGraphicsRows, the rule for what goes where is above kChoices; the game's own Controller configuration page (Game
// Options > Controls) gets "Player 1 PC Controls..." and "Player 2 PC Controls...", then the controller effects' rows
// (Menu haptics, Light bar, Trigger effects, Controller speaker: CONTROLLER_FX_DESIGN.md). The
// developers' hidden "Debug Menus" item is shown.
//
// Quit Game (2026-12-10): the last item of the front end's main menu (the menu whose item opens Game Options; after
// Game Options). It opens a page modelled on the main menu itself: "Are you sure?" with No (selected each time the page
// opens) and Yes. No is an item flagged 0x10, which the menu code takes as Back (Triangle does the same); Yes is an item
// with only a tag (kQuitTag, in none of the game's tables), which the menu code leaves as its execute code until its
// next pass, where poll() sees it and asks the window loop to stop (ps2_host_display::requestQuit): the same way out
// as the window's close button and the PS2X_PAD_LIVE "quit" line. The settings are saved when changed, not at exit;
// the main menu runs no card operation (the load/save screens stop the menus), and the card host's writes are atomic
// with backups (NOTES "Pads and card C2"). Not in the pause menu, the Track Editor's menus or the two-player menus.
//
// Pause menu (a race's, and a cup's, which shares its items): the race's own items (Resume, Restart, Quit / Quit
// Championship, Show Track Directions), then "Game Options", which mirrors the front end's: Audio Setup (the pause
// menu's own volume bars), Display, Graphics, Controls (the vibration settings, the PC controls pages and the controller
// effects' rows) and Debug Menus. Not
// there: Game Setup (laps, weapons, number of cars: set before a race), Sound Mode (applied by the front end only),
// the controller layouts ("Define Player n Controls": front-end pages), Load/Save Game, Load Track, Credits.
//
// The front end's menus come from its level file and are rebuilt each time the front end loads (MenuInitScan); the
// pause menu comes from each race's level file. After MenuInitScan, install() finds the menu holding "Debug Menus"
// (the front end's Game Options, or the pause menu) and links in pages built here in guest memory: copies of a page of
// that menu system (the front end's "Game options" page, or the pause menu itself, for their look, placement, colours
// and borders) with choice items and link items copied from its own; the pause menu's moved items are its own. The
// game's menu code draws and runs them: left and right change a choice, which it writes to the item's feedback word;
// poll() (each front-end frame, each paused race frame) acts on a changed one. Each page's memory is allocated once;
// its contents are copied again from the current menus at every install, since the level data they point into
// (colour and border sets, the moved items) is reloaded with each level. Names the front end has in its four
// languages (Game Options, Audio Setup, Controls and their pages' titles) are copied from it for the pause menu;
// "Display" is Display / Affichage / Anzeige / Pantalla, "Graphics" Graphics / Graphismes / Grafik / Graficos; the settings themselves are in English.
//
// A player's page (the race controls: outside a race every device has the runtime's fixed standard mapping, so a
// binding never changes how the menus are worked): the device (Auto, keyboard, a gamepad or both), Buttons... and
// D-pad and sticks... (twelve controls each:
// a page shows about twelve rows, and the menu code's scrolling is not usable for these pages), Reset to defaults.
// Each control shows what it does in the player's controller layout (the game's own setting) and its key and gamepad
// input; left or right on it waits for the new key or button (Escape cancels, Delete clears, 6 s gives up; an input
// already used by another control of that player moves to the old one's). Texts that change (bindings, gamepad names,
// actions) are buffers rewritten in place.
#include "rc_decomp.h"
#include "runtime/ps2_check_log.h"
#include "rc_padfx.h"
#include "rc_disc.h"
#include "rc_online.h"
#include "rc_online_menu.h"
#include "rc_players.h"
#include "rc_speaker.h"
#include "rc_settings.h"
#include "rc_unlock.h"
#include "src/tedit.h"
#include "runtime/ps2_display_options.h"
#include "runtime/ps2_input_bindings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <functional>
#include <iterator>
#include <map>
#include <vector>

namespace rc {
void RcRefreshRaceUpdate(); // gametask.cpp
void RcApplyLanguage();     // front.cpp
}

namespace rc::enhance {

namespace {

namespace B = ps2_input_bindings;

constexpr uint32_t kHeaderBytes = 0x80, kItemBytes = 0x18, kVarBytes = 0x1c;
constexpr uint32_t kDebugMenusTag = 0x10000208u;
// The Quit Game page's Yes: an item tag in none of the game's tables (ParseSelectionTags and SelectionTest ignore it),
// left by the menu code as the execute code until its next pass; poll() acts on it.
constexpr uint32_t kQuitTag = 0x10000ff0u;
constexpr uint32_t kMultiplayerTag = 0x10000200u; // the game's multiplayer race
constexpr uint32_t kTextBytes = 96, kDeviceChoicesBytes = 768;
constexpr int kPadFirst = 6; // the Controls page's first controller effect row (after two vibration items, four links)

// ---- Display and Graphics ----
// Where an option goes: Display is what is on the screen and how it is laid out; Graphics is how the picture is drawn, its
// quality and its smoothness. Sound goes under Audio, devices under Controls. A new setting goes beside the rows it belongs
// with, in both the front end and the pause menu (the pages are shared), and is checked against this rule first.
struct Choice
{
    const char *text;    // with %s for the value
    const char *choices; // '*' between them
    int count;
};
// A setting's number: its entry in kChoices. The pages' rows and their order are kDisplayRows and kGraphicsRows alone.
enum Setting
{
    SetAspect, SetHud, SetScreenMode, SetAntiAlias, SetHudFilter, SetTextureFilter, SetFrameRate, SetSmoothMotion, SetVsync,
    SetVrr, SetHudScale, SetMenuScale, SetPrompts, SetSplit, SetLoading, SetRenderer, SetResolution, SetNames, kEnhanceCount
};
constexpr Choice kChoices[] = {
    {"Aspect ratio: %s", "4:3*16:9*16:10*21:9*Auto", 5},
    {"HUD and menus: %s", "Corrected*Stretched", 2},
    {"Screen mode: %s", "Window*Borderless*Exclusive", 3},
    {"Anti-aliasing: %s", "Off*FXAA*2x*4x", 4}, // settings key antialias
    {"Text and HUD filter: %s", "Original*Sharp*Nearest", 3}, // settings key hud_filter
    {"Texture filter: %s", "Original*Nearest*Anisotropic 2x*Anisotropic 4x*Anisotropic 8x*Anisotropic 16x", 6}, // texture_filter
    {"Frame rate: %s", "60*90*120*144*165*240", 6}, // races, and the menus with Smooth motion (settings key race_fps)
    {"Smooth motion: %s", "Off*On", 2},
    {"V-Sync: %s", "Off*On*Adaptive", 3},
    {"Variable refresh: %s", "Off*On", 2},
    {"HUD scale: %s", "1.0x*0.9x*0.8x*0.7x*0.6x*0.5x", 6},
    {"Menu scale: %s", "1.0x*0.9x*0.8x*0.7x*0.6x*0.5x", 6},
    {"Button prompts: %s", "PS2*Match controls*Off", 3},
    {"Split screen: %s", "Horizontal*Vertical", 2}, // two-player races (rc_split.h)
    {"Loading screens: %s", "Original*2 seconds", 2}, // the shortest a loading movie is shown (mpeg.cpp)
    // (Vulkan as the default, 2026-12-10) settings key renderer; read once before main, so it applies at the next start
    {"Renderer (next start): %s", "Vulkan (Native)*OpenGL (Emulated)", 2},
    {"Resolution: %s", "Auto*2160p*1440p*1080p*720p*480p*Original PS2", 7}, // Auto: the window's; with Screen mode, whose window or monitor takes it
    {"Names above cars: %s", "Off*On", 2}, // races of several people (hud.cpp)
};
static_assert(sizeof(kChoices) / sizeof(kChoices[0]) == kEnhanceCount);
constexpr Setting kDisplayRows[] = {SetScreenMode, SetResolution, SetAspect, SetHud, SetHudScale, SetMenuScale, SetSplit, SetNames, SetPrompts, SetLoading};
constexpr Setting kGraphicsRows[] = {SetRenderer, SetFrameRate, SetSmoothMotion, SetVsync, SetVrr, SetAntiAlias, SetTextureFilter, SetHudFilter};
static_assert(std::size(kDisplayRows) + std::size(kGraphicsRows) == kEnhanceCount); // each setting on one page (makeDefs checks which)

int value(const settings::Settings &s, int i)
{
    switch (i)
    {
    case SetAspect: return s.aspect;
    case SetHud: return s.hudCorrected ? 0 : 1;
    case SetScreenMode: return s.screen;
    case SetResolution: return s.resolution;
    case SetAntiAlias: return s.antiAlias;
    case SetHudFilter: return s.hudFilter;
    case SetTextureFilter: return s.textureFilter;
    case SetFrameRate: return s.raceFps;
    case SetSmoothMotion: return s.smoothMotion ? 1 : 0;
    case SetVsync: return s.vsync;
    case SetVrr: return s.vrr ? 1 : 0;
    case SetHudScale: return s.hudScale;
    case SetMenuScale: return s.menuScale;
    case SetPrompts: return s.prompts;
    case SetSplit: return s.split;
    case SetNames: return s.playerNames ? 1 : 0;
    case SetLoading: return s.loadingHold ? 1 : 0;
    default: return s.renderer; // SetRenderer
    }
}

void apply(settings::Settings &s, int i, int v)
{
    switch (i)
    {
    case SetAspect: s.aspect = v; break;
    case SetHud: s.hudCorrected = v == 0; break;
    case SetScreenMode: s.screen = v; break;
    case SetResolution: s.resolution = v; break;
    case SetAntiAlias: s.antiAlias = v; break;
    case SetHudFilter: s.hudFilter = v; break;
    case SetTextureFilter: s.textureFilter = v; break;
    case SetFrameRate: s.raceFps = v; break;
    case SetSmoothMotion: s.smoothMotion = v != 0; break;
    case SetVsync: s.vsync = v; break;
    case SetVrr: s.vrr = v != 0; break;
    case SetHudScale: s.hudScale = v; break;
    case SetMenuScale: s.menuScale = v; break;
    case SetPrompts: s.prompts = v; break;
    case SetSplit: s.split = v; break;
    case SetNames: s.playerNames = v != 0; break;
    case SetLoading: s.loadingHold = v != 0; break;
    default: s.renderer = v; break; // SetRenderer
    }
}

// ---- Controller effects (Controls pages) ----
// Strengths in steps of 25 shown as words: the menu font is not known to have a percent sign.
constexpr Choice kPadChoices[] = {
    {"Menu haptics: %s", "Off*Low*Medium*High*Full", 5},
    {"Light bar: %s", "Off*On", 2},
    {"Trigger effects: %s", "Off*On", 2},
    {"Controller speaker: %s", "Off*Low*Medium*High*Full", 5},
};
constexpr int kPadCount = static_cast<int>(sizeof(kPadChoices) / sizeof(kPadChoices[0]));

int padValue(const settings::Settings &s, int i)
{
    switch (i)
    {
    case 0: return s.menuHaptics / 25;
    case 1: return s.lightBar ? 1 : 0;
    case 2: return s.triggerEffects ? 1 : 0;
    case 3: return s.speaker / 25;
    default: return 0;
    }
}

void padApply(settings::Settings &s, int i, int v)
{
    switch (i)
    {
    case 0: s.menuHaptics = v * 25; break;
    case 1: s.lightBar = v != 0; break;
    case 2: s.triggerEffects = v != 0; break;
    case 3: s.speaker = v * 25; break;
    default: break;
    }
}

// ---- Cheats (front end's Game Options > Cheats...; rc_unlock.cpp) ----
constexpr Choice kCheatChoices[] = {
    {"Every vehicle: %s", "Off*On", 2},
    {"Every track: %s", "Off*On", 2},
    {"Reversed tracks: %s", "Off*On", 2},
    {"Mirror mode: %s", "Off*On", 2},
    {"Every championship: %s", "Off*On", 2},
};
constexpr int kCheatCount = static_cast<int>(sizeof(kCheatChoices) / sizeof(kCheatChoices[0]));

bool &cheatOf(settings::Settings &s, int i)
{
    switch (i)
    {
    case 0: return s.cheatCars;
    case 1: return s.cheatTracks;
    case 2: return s.cheatReversed;
    case 3: return s.cheatMirror;
    default: return s.cheatCups;
    }
}

// ---- Pages ----
// Display, Graphics: the screen settings. Options, Sound: the pause menu's Game Options and its Audio Setup. Controls: the pause
// menu's (in the front end the game's own Controller configuration page has the player links). A player's page: the
// device, links to the buttons and the d-pad and sticks (a page each: twelve rows fit a page), reset.
// Quit: the front end's main menu's Quit Game confirmation (No, Yes). The player pages stay last (PagePlayer1 on).
enum PageId { PageDisplay, PageOptions, PageSound, PageControls, PageCheats, PageAudio, PageGraphics, PageQuit, PageMultiplayer, PageLocal, PageOnline, PageJoin, PageLobby, PageGuest, PageLanguage, PagePlayer1, PageButtons1 = PagePlayer1 + 4, PageSticks1 = PageButtons1 + 4, PageCount = PageSticks1 + 4 };
constexpr int kControlPlayers = PageButtons1 - PagePlayer1;
// RoleAnswer: the Quit Game page's No (control 0: back to the main menu, as Triangle) and Yes (control 1: kQuitTag).
// RolePlayers: the Local page's rows, each the game's own Multiplayer Race item for that many players (control).
enum Role { RoleSetting, RoleLink, RoleDevice, RoleControl, RoleReset, RoleMoved, RolePadFx, RoleAnswer, RolePlayers, RoleOnline, RoleStep };
// RoleOnline: a row that does something (kOnlineTag + its control). RoleStep: a row changed with left and right whose text is written
// here; its value is always the middle one of three (control: an OnlineStep).
constexpr uint32_t kOnlineTag = 0x10000fd0u; // in none of the game's tables, as kQuitTag
enum OnlineRow { OnHost, OnName, OnFound, OnAddress = OnFound + 3, OnJoin, OnStart, OnCar, OnLeave, OnRows };
enum OnlineStep { StepPeople, StepTrack, StepDirection, StepLaps, StepCars, StepPickups, StepCount };
// The pause menu's items that move into its Game Options pages.
enum Moved { MovedMusic, MovedSfx, MovedVibration1, MovedVibration2, MovedDebug, MovedCount };
// The controls of the two control pages, in the order shown.
// The buttons page: the analog throttle (an enhancement, the triggers by default), then the DualShock 2's buttons. L3
// and R3 are not offered: no controller layout uses them, and these are the race controls only (twelve rows fit).
constexpr int kButtonsPage[] = {B::AnalogAccelerate, B::AnalogBrake, B::Cross, B::Circle, B::Square, B::Triangle,
                                B::L1, B::R1, B::L2, B::R2, B::Start, B::Select};
constexpr int kSticksPage[] = {B::Up, B::Down, B::Left, B::Right, B::LeftStickLeft, B::LeftStickRight, B::LeftStickUp, B::LeftStickDown,
                               B::RightStickLeft, B::RightStickRight, B::RightStickUp, B::RightStickDown};

struct Item
{
    uint32_t text = 0;    // text group (shared by the front-end and pause copies)
    uint32_t choices = 0; // choice item: its choices' text group; 0 for a link
    int count = 2;
    int link = -1; // link item: the page it opens
    Role role = RoleSetting;
    int player = 0, control = 0; // a moved item: control is its Moved; a controller effect's: its kPadChoices index
};
struct PageDef
{
    uint32_t title = 0;
    std::vector<Item> items;
    uint32_t feedback = 0; // a word per item
    std::vector<int> last;
};
struct Instance // one page in one menu system
{
    bool made = false;
    uint32_t header = 0;
    std::vector<uint32_t> items, vars;
};
// Texts the front end has in four languages, copied for the pause menu.
enum Copied { CopiedGameOptions, CopiedAudioSetup, CopiedAudioTitle, CopiedControls, CopiedControlsTitle, CopiedCount };
constexpr uint32_t kCopiedBytes = 64; // per language
struct Built
{
    bool made = false;
    PageDef defs[PageCount];
    Instance front[PageCount], pause[PageCount];
    uint32_t displayText = 0;                   // "Display" in the four languages
    uint32_t graphicsText = 0;                  // "Graphics" in the four languages
    uint32_t frontGraphicsLink = 0;             // Graphics, below Display in the front end's Game Options
    uint32_t copied[CopiedCount]{};
    uint32_t pauseLink = 0;                     // the pause menu's Game Options item
    std::map<std::string, uint32_t> backHints;  // the pause menu's key hints with Back, by their text
    uint32_t frontFallbackLink = 0;
    uint32_t frontCheatsLink = 0;               // Cheats... at the end of the front end's Game Options
    int choicePage[kEnhanceCount]{}, choiceRow[kEnhanceCount]{}; // where each Display setting is (Display or Graphics)
    uint32_t cheatsText = 0;                    // "Cheats..."              // Display after the front end's last item, should Screen Adjust not be found
    uint32_t frontPlayerLinks[kControlPlayers]{};             // the player pages' links in the game's Controller configuration page
    uint32_t quitText = 0;                      // "Quit Game" in the four languages
    uint32_t frontQuitLink = 0;                 // Quit Game at the end of the front end's main menu
    uint32_t mainMenu = 0;                      // that menu (this front end's)
    uint32_t raceMenu = 0, raceLink = 0;        // the Race Menu, and the car menu its Multiplayer Race opened
    int8_t raceSelection = 0;                   // its highlighted row, as last seen
    int8_t localSelection = 0;                  // and the Local page's: 2, 3 or 4 players
    int8_t mainSelection = 0;                   // its highlighted row, as last seen
    uint32_t optionsMenu = 0;                   // the current Game Options: the front end's menu, or the pause menu's page
    int8_t optionsSelection = 0;                // its highlighted row, as last seen
    bool quitting = false;                      // Yes chosen: the window loop stops the game
    uint32_t moved[MovedCount]{};               // the pause menu's moved items (this level's)
    // a rebind waiting for its input
    int capturePlayer = -1, captureControl = -1;
} g;

uint32_t alloc(uint32_t bytes)
{
    const uint32_t at = g_runtime->guestMalloc(bytes, 16u);
    if (at != 0u)
        std::memset(guest_host(at), 0, bytes);
    return at;
}

// A text group with the same string for all four languages, with room for capacity bytes (a text rewritten later).
uint32_t textGroup(const char *text, uint32_t capacity = 0)
{
    const uint32_t length = static_cast<uint32_t>(std::strlen(text)) + 1u;
    const uint32_t group = alloc(16u + std::max(length, capacity));
    if (group == 0u)
        return 0u;
    std::memcpy(guest_host(group + 16u), text, length);
    for (uint32_t i = 0; i < 4; ++i)
        *static_cast<uint32_t *>(guest_host(group + i * 4u)) = group + 16u;
    return group;
}

// A text group with a string per language (English, French, German, Spanish), each with room for capacity bytes.
uint32_t textGroup4(const char *const (&text)[4], uint32_t capacity)
{
    const uint32_t group = alloc(16u + 4u * capacity);
    if (group == 0u)
        return 0u;
    for (uint32_t i = 0; i < 4; ++i)
    {
        const uint32_t at = group + 16u + i * capacity;
        std::strncpy(static_cast<char *>(guest_host(at)), text[i], capacity - 1u);
        *static_cast<uint32_t *>(guest_host(group + i * 4u)) = at;
    }
    return group;
}

// Copies a text group of the game's (each language's string) into one made by textGroup4.
void copyText4(uint32_t group, ptr32<sTextGroup> from, uint32_t capacity)
{
    if (group == 0u || !from)
        return;
    for (uint32_t i = 0; i < 4; ++i)
    {
        const ptr32<char> src = from->pText[i] ? from->pText[i] : from->pText[0];
        if (!src)
            continue;
        char *dst = static_cast<char *>(guest_host(group + 16u + i * capacity));
        std::strncpy(dst, static_cast<const char *>(guest_host(src.address)), capacity - 1u);
        dst[capacity - 1u] = 0;
    }
}

// Rewrites a text group made with a capacity (only when it changed).
void setText(uint32_t group, const std::string &text, uint32_t capacity)
{
    if (group == 0u)
        return;
    char *at = static_cast<char *>(guest_host(group + 16u));
    std::string t = text.substr(0, capacity - 1u);
    if (t != at)
        std::memcpy(at, t.c_str(), t.size() + 1u);
}

int32_t &feedback(const PageDef &d, int i) { return *static_cast<int32_t *>(guest_host(d.feedback + static_cast<uint32_t>(i) * 4u)); }

// The Display settings' values into their rows (the Display page's and the Graphics page's).
void showDisplayValues(const settings::Settings &now)
{
    for (int i = 0; i < kEnhanceCount; ++i)
    {
        PageDef &d = g.defs[g.choicePage[i]];
        feedback(d, g.choiceRow[i]) = d.last[static_cast<size_t>(g.choiceRow[i])] = value(now, i);
    }
}

// ---- Controls texts ----
// What each DualShock 2 button does in the game's controller layouts (PlayerGetInput: the keys tables in
// PlayerSetKeyDefinitions; bit numbers as the pad sends them). Layouts 1 and 3 steer with the left stick and drive
// with the right one.
constexpr const char *kActions[12] = {"Steer left", "Steer right", "Accelerate", "Reverse", "Handbrake", "Fire weapon",
                                      "Flip vehicle", "Reposition", "Camera", "Aim up", "Aim down", "Look backwards"};
constexpr uint8_t kLayouts[4][12] = {
    {7, 5, 14, 15, 11, 13, 12, 10, 0, 4, 6, 8},
    {0xff, 0xff, 0xff, 0xff, 11, 9, 10, 8, 0, 4, 6, 12},
    {7, 5, 14, 15, 11, 9, 12, 10, 0, 4, 6, 8},
    {0xff, 0xff, 0xff, 0xff, 12, 14, 15, 10, 0, 4, 6, 11},
};
// The pad bit of each button control (Control order): select 0, L3 1, R3 2, start 3, up 4, right 5, down 6, left 7,
// L2 8, R2 9, L1 10, R1 11, triangle 12, circle 13, cross 14, square 15.
constexpr int kControlBit[16] = {4, 6, 7, 5, 14, 13, 15, 12, 10, 11, 8, 9, 3, 0, 1, 2};

int playerLayout(int player)
{
    const int32_t layout = G(frontEndVarG).gameStateData.playerConfig[player].controllerConfig;
    return layout >= 0 && layout < 5 ? (layout == 4 ? 0 : layout) : 0;
}

std::string action(int player, int control)
{
    const int layout = playerLayout(player);
    std::string out;
    if (control < 16)
    {
        for (int a = 0; a < 12; ++a)
            if (kLayouts[layout][a] == kControlBit[control])
                out += (out.empty() ? "" : ", ") + std::string(kActions[a]);
        if (control == B::Start)
            out = "Pause";
        return out;
    }
    switch (control)
    {
    case B::LeftStickLeft: return "Steer left";
    case B::LeftStickRight: return "Steer right";
    case B::LeftStickUp: return "Aim up";
    case B::LeftStickDown: return "Aim down";
    case B::RightStickUp: return layout == 1 || layout == 3 ? "Accelerate" : "";
    case B::RightStickDown: return layout == 1 || layout == 3 ? "Reverse" : "";
    default: return "";
    }
}

// What a player's controls are read from: the keyboard (player 1 on Auto, or a device with it) and a gamepad (Auto or a
// device with one).
bool usesKeyboard(int player, const B::Player &p) { return B::deviceHasKeyboard(p.device) || (p.device == B::DeviceAuto && player == 0) || B::active(player).keyboard; }
bool usesPad(const B::Player &p) { return p.device == B::DeviceAuto || B::deviceGamepad(p.device) >= 0; }

std::string bindingText(int player, const B::Player &p, int control)
{
    std::string out;
    if (usesKeyboard(player, p))
        out = B::sourceName(p.key[control]);
    if (usesPad(p))
        out += (out.empty() ? "" : " / ") + B::sourceName(p.pad[control]);
    return out.empty() ? "-" : out;
}

std::string shortName(std::string name, size_t max = 24)
{
    if (name.size() > max)
        name.resize(max);
    return name;
}

// The device choices: Auto with what it reads now, each gamepad with its name or "not connected" (those are skipped
// when changing the device; one chosen earlier shows that Auto stands in for it).
std::string deviceChoices(int player, const B::Player &p)
{
    const B::Active a = B::active(player);
    std::string out;
    for (int d = 0; d < B::DeviceCount; ++d)
    {
        if (d)
            out += '*';
        out += B::deviceName(d);
        if (d == B::DeviceAuto)
            out += " (" + shortName(B::activeName(player), 40) + ")";
        const int slot = B::deviceGamepad(d);
        if (slot >= 0)
        {
            if (B::gamepadPresent(slot))
                out += " (" + shortName(B::gamepadName(slot)) + ")";
            else if (d == p.device && a.fallback)
                out += " (not connected: Auto)";
            else
                out += " (not connected)";
        }
    }
    return out;
}

bool deviceAvailable(int d) { const int slot = B::deviceGamepad(d); return d >= 0 && d < B::DeviceCount && (slot < 0 || B::gamepadPresent(slot)); }

// The player pages' texts from the bindings (and the capture in progress).
void refreshControlTexts()
{
    const B::Player players[kControlPlayers] = {B::player(0), B::player(1), B::player(2), B::player(3)};
    for (int id = PagePlayer1; id < PageCount; ++id)
    {
        PageDef &d = g.defs[id];
        for (size_t i = 0; i < d.items.size(); ++i)
        {
            const Item &item = d.items[i];
            const B::Player &p = players[item.player];
            if (item.role == RoleDevice)
            {
                setText(item.choices, deviceChoices(item.player, p), kDeviceChoicesBytes);
                if (feedback(d, static_cast<int>(i)) != p.device)
                    feedback(d, static_cast<int>(i)) = d.last[i] = p.device;
            }
            else if (item.role == RoleControl)
            {
                const int c = item.control;
                const std::string act = action(item.player, c);
                setText(item.text, std::string(B::controlName(c)) + (act.empty() ? "" : " - " + act) + ": %s", kTextBytes);
                const std::string value =
                    g.capturePlayer == item.player && g.captureControl == c ? "press a key or button (Esc cancels, Del clears)" : bindingText(item.player, p, c);
                setText(item.choices, value + "*" + value, kTextBytes * 2u);
            }
        }
    }
}

// The Language row (the front end's Game Options, the pause menu's) shows the language in use.
constexpr int kLanguageRow = 3; // in PageOptions
constexpr std::pair<PageId, int> kLanguageRows[] = {{PageLanguage, 0}, {PageOptions, kLanguageRow}};
void showLanguage(int language)
{
    for (const auto &[page, item] : kLanguageRows)
        feedback(g.defs[page], item) = g.defs[page].last[static_cast<size_t>(item)] = language;
}

// The controller effects' rows show the settings.
void showPadValues(const settings::Settings &now)
{
    PageDef &c = g.defs[PageControls];
    for (int k = 0; k < kPadCount; ++k)
        feedback(c, kPadFirst + k) = c.last[static_cast<size_t>(kPadFirst + k)] = padValue(now, k);
}

bool makeDefs()
{
    g.displayText = textGroup4({"Display", "Affichage", "Anzeige", "Pantalla"}, 16);
    const char *const english[CopiedCount] = {"Game Options", "Audio Setup", "Audio options", "Controls", "Controller configuration"};
    for (int i = 0; i < CopiedCount; ++i)
        if (!(g.copied[i] = textGroup4({english[i], english[i], english[i], english[i]}, kCopiedBytes)))
            return false;
    // Latin-1's accented small letters 0x40 lower, as below: "Gr\xa1" "ficos" has the accented a.
    g.graphicsText = textGroup4({"Graphics", "Graphismes", "Grafik", "Gr\xa1" "ficos"}, 16);
    g.defs[PageDisplay].title = g.displayText;
    g.defs[PageGraphics].title = g.graphicsText;
    bool placed[kEnhanceCount]{};
    const auto addRow = [&](PageId page, Setting i)
    {
        PageDef &d = g.defs[page];
        g.choicePage[i] = page;
        g.choiceRow[i] = static_cast<int>(d.items.size());
        placed[i] = true;
        d.items.push_back({textGroup(kChoices[i].text), textGroup(kChoices[i].choices), kChoices[i].count, -1});
    };
    for (const Setting i : kDisplayRows)
        addRow(PageDisplay, i);
    for (const Setting i : kGraphicsRows)
        addRow(PageGraphics, i);
    if (std::find(std::begin(placed), std::end(placed), false) != std::end(placed))
        return false; // a setting on no page
    PageDef &o = g.defs[PageOptions];
    o.title = g.copied[CopiedGameOptions];
    o.items.push_back({g.copied[CopiedAudioSetup], 0, 0, PageSound});
    o.items.push_back({g.displayText, 0, 0, PageDisplay});
    o.items.push_back({g.graphicsText, 0, 0, PageGraphics});
    // Language: here (item kLanguageRow) and, in the front end, chained into the game's own Game Options (PageLanguage's one
    // item; its page itself is never shown), as Audio latency below.
    const Item language{textGroup4({"Language: %s", "Langue: %s", "Sprache: %s", "Idioma: %s"}, 24),
                        textGroup("English*Fran\xa7" "ais*Deutsch*Espa\xb1" "ol"), settings::LanguageCount, -1};
    o.items.push_back(language);
    g.defs[PageLanguage].title = g.copied[CopiedGameOptions];
    g.defs[PageLanguage].items.push_back(language);
    o.items.push_back({g.copied[CopiedControls], 0, 0, PageControls});
    o.items.push_back({1, 0, 0, -1, RoleMoved, 0, MovedDebug});
    PageDef &snd = g.defs[PageSound];
    snd.title = g.copied[CopiedAudioTitle];
    snd.items.push_back({1, 0, 0, -1, RoleMoved, 0, MovedMusic});
    snd.items.push_back({1, 0, 0, -1, RoleMoved, 0, MovedSfx});
    // Audio latency: here (the pause menu's Audio Setup, item 2) and, in the front end, chained onto the end of the
    // game's own Audio options page (PageAudio's one item; its page itself is never shown).
    const uint32_t latencyText = textGroup("Audio latency: %s"), latencyChoices = textGroup("Normal*Low");
    snd.items.push_back({latencyText, latencyChoices, 2, -1});
    PageDef &au = g.defs[PageAudio];
    au.title = textGroup("Audio latency");
    au.items.push_back({latencyText, latencyChoices, 2, -1});
    PageDef &c = g.defs[PageControls];
    c.title = g.copied[CopiedControlsTitle];
    c.items.push_back({1, 0, 0, -1, RoleMoved, 0, MovedVibration1});
    c.items.push_back({1, 0, 0, -1, RoleMoved, 0, MovedVibration2});
    const auto named = [](int player, const char *what) { return textGroup(("Player " + std::to_string(player + 1) + what).c_str()); };
    for (int player = 0; player < kControlPlayers; ++player)
        c.items.push_back({named(player, " PC Controls..."), 0, 0, PagePlayer1 + player});
    // The controller effects, after the links (items kPadFirst on; the front end chains them into its own page too).
    for (int k = 0; k < kPadCount; ++k)
        c.items.push_back({textGroup(kPadChoices[k].text), textGroup(kPadChoices[k].choices), kPadChoices[k].count, -1,
                           RolePadFx, 0, k});
    // Cheats: a page linked from the end of the front end's Game Options.
    PageDef &u = g.defs[PageCheats];
    u.title = textGroup("Cheats");
    g.cheatsText = textGroup("Cheats...");
    for (const Choice &ch : kCheatChoices)
        u.items.push_back({textGroup(ch.text), textGroup(ch.choices), ch.count, -1});
    // Quit Game: its page asks "Are you sure?" with No (the default) and Yes. The question in the words of the game's own
    // Track Editor prompt ("Are you sure you want to go to the RC Revenge Pro Track Editor?", "Etes-vous s\xbcr de
    // vouloir ...", "M\xb6chtest Du wirklich ...", "\xc1Seguro que quieres ...?"), in the front end's font: Latin-1's
    // accented small letters 0x40 lower (0xF9-0xFC 0x3F lower), \xc1 the inverted question mark. No and Yes are copied from
    // the front end's own (its memory card messages' items) at each install; these are the same words should they not be
    // found.
    PageDef &q = g.defs[PageQuit];
    g.quitText = textGroup4({"Quit Game", "Quitter le jeu", "Spiel beenden", "Salir del juego"}, 32);
    q.title = textGroup4({"Are you sure?", "Etes-vous s\xbcr?", "Bist Du sicher?", "\xc1Seguro?"}, 32);
    q.items.push_back({textGroup4({"No", "Non", "Nein", "No"}, 16), 0, 0, -1, RoleAnswer, 0, 0});
    q.items.push_back({textGroup4({"Yes", "Oui", "Ja", "S\xad"}, 16), 0, 0, -1, RoleAnswer, 0, 1});
    // Multiplayer Race (the Race Menu): on this PC, for 2 to 4 players, or online.
    const uint32_t localText = textGroup4({"Local", "Local", "Lokal", "Local"}, 16), onlineText = textGroup4({"Online", "En ligne", "Online", "En l\xadnea"}, 16);
    PageDef &mp = g.defs[PageMultiplayer];
    mp.title = textGroup4({"Multiplayer Race", "Multiplayer Race", "Multiplayer Race", "Multiplayer Race"}, kCopiedBytes); // the game's own, copied at install
    mp.items.push_back({localText, 0, 0, PageLocal});
    mp.items.push_back({onlineText, 0, 0, PageOnline});
    PageDef &local = g.defs[PageLocal];
    local.title = localText;
    local.items.push_back({textGroup4({"2 Players", "2 joueurs", "2 Spieler", "2 jugadores"}, 16), 0, 0, -1, RolePlayers, 0, 2});
    local.items.push_back({textGroup4({"3 Players", "3 joueurs", "3 Spieler", "3 jugadores"}, 16), 0, 0, -1, RolePlayers, 0, 3});
    local.items.push_back({textGroup4({"4 Players", "4 joueurs", "4 Spieler", "4 jugadores"}, 16), 0, 0, -1, RolePlayers, 0, 4});
    PageDef &online = g.defs[PageOnline];
    online.title = onlineText;
    const auto row = [](PageDef &d, int control, const char *text) { d.items.push_back({textGroup(text, kTextBytes), 0, 0, -1, RoleOnline, 0, control}); };
    const auto step = [](PageDef &d, int control, const char *text) { d.items.push_back({textGroup(text), textGroup("", kTextBytes * 3u), 3, -1, RoleStep, 0, control}); };
    row(online, OnHost, "Host a Race");
    online.items.push_back({textGroup("Join a Race"), 0, 0, PageJoin});
    step(online, StepPeople, "Players on this PC: %s");
    row(online, OnName, "");
    PageDef &join = g.defs[PageJoin];
    join.title = textGroup("Join a Race");
    for (int i = 0; i < OnAddress - OnFound; ++i)
        row(join, OnFound + i, "");
    row(join, OnAddress, "");
    row(join, OnJoin, "Join this address");
    PageDef &lobby = g.defs[PageLobby];
    lobby.title = textGroup("Online Race");
    row(lobby, OnStart, "Start the Race");
    step(lobby, StepTrack, "Track: %s");
    step(lobby, StepDirection, "Direction: %s");
    step(lobby, StepLaps, "Laps: %s");
    step(lobby, StepCars, "Cars: %s");
    step(lobby, StepPickups, "Weapon pick-ups: %s");
    row(lobby, OnCar, "Change car");
    row(lobby, OnLeave, "Leave");
    PageDef &guest = g.defs[PageGuest];
    guest.title = lobby.title;
    row(guest, OnCar, "Change car");
    row(guest, OnLeave, "Leave");
    for (int player = 0; player < kControlPlayers; ++player)
    {
        PageDef &d = g.defs[PagePlayer1 + player];
        d.title = named(player, " PC Controls");
        Item device{textGroup("Device: %s"), textGroup("", kDeviceChoicesBytes), B::DeviceCount, -1, RoleDevice, player};
        d.items.push_back(device);
        d.items.push_back({textGroup("Buttons..."), 0, 0, PageButtons1 + player, RoleLink, player});
        d.items.push_back({textGroup("D-pad and sticks..."), 0, 0, PageSticks1 + player, RoleLink, player});
        d.items.push_back({textGroup("Reset to defaults: %s"), textGroup("Left or right*Left or right"), 2, -1, RoleReset, player});
        for (int page = 0; page < 2; ++page)
        {
            PageDef &sub = g.defs[(page == 0 ? PageButtons1 : PageSticks1) + player];
            sub.title = named(player, page == 0 ? " Buttons" : " D-pad and Sticks");
            for (const int c : page == 0 ? std::vector<int>(std::begin(kButtonsPage), std::end(kButtonsPage)) : std::vector<int>(std::begin(kSticksPage), std::end(kSticksPage)))
                sub.items.push_back({textGroup("", kTextBytes), textGroup("", kTextBytes * 2u), 2, -1, RoleControl, player, c});
        }
    }
    for (PageDef &d : g.defs)
    {
        if (!d.title)
            return false;
        for (const Item &item : d.items)
            if (!item.text || (item.link < 0 && item.role != RoleMoved && item.role != RoleAnswer && item.role != RolePlayers && item.role != RoleOnline && !item.choices))
                return false;
        d.feedback = alloc(static_cast<uint32_t>(d.items.size()) * 4u);
        d.last.assign(d.items.size(), 0);
        if (!d.feedback)
            return false;
    }
    // The values shown.
    const settings::Settings now = settings::get();
    showDisplayValues(now);
    {
        settings::Settings copy = now;
        for (int i = 0; i < kCheatCount; ++i)
            feedback(u, i) = u.last[static_cast<size_t>(i)] = cheatOf(copy, i) ? 1 : 0;
    }
    feedback(g.defs[PageAudio], 0) = g.defs[PageAudio].last[0] = now.lowLatencyAudio ? 1 : 0;
    feedback(g.defs[PageSound], 2) = g.defs[PageSound].last[2] = now.lowLatencyAudio ? 1 : 0;
    showLanguage(settings::language());
    showPadValues(now);
    g.made = true;
    refreshControlTexts();
    return true;
}

bool allocate(Instance &inst, const PageDef &d)
{
    inst.header = alloc(kHeaderBytes);
    if (!inst.header)
        return false;
    for (size_t i = 0; i < d.items.size(); ++i)
    {
        const bool choice = d.items[i].link < 0 && d.items[i].role != RoleMoved && d.items[i].role != RoleAnswer && d.items[i].role != RolePlayers && d.items[i].role != RoleOnline;
        const bool plain = d.items[i].link >= 0 || d.items[i].role == RoleAnswer || d.items[i].role == RolePlayers || d.items[i].role == RoleOnline; // an item without a variable
        inst.items.push_back(choice || plain ? alloc(kItemBytes) : 0u);
        inst.vars.push_back(choice ? alloc(kVarBytes) : 0u);
        if ((choice || plain) && !inst.items.back())
            return false;
        if (choice && !inst.vars.back())
            return false;
    }
    inst.made = true;
    return true;
}

ptr32<sMenuItemStd> lastItem(ptr32<sAMenuHeader> h)
{
    ptr32<sMenuItemStd> p = h->pMenuStart;
    while (p && p->pNext)
        p = p->pNext;
    return p;
}

void makeLink(uint32_t at, ptr32<sMenuItemStd> linkItem, uint32_t title, uint32_t target)
{
    std::memcpy(guest_host(at), guest_host(linkItem.address), kItemBytes);
    ptr32<sMenuItemStd> link(at);
    link->pTextGroup = ptr32<sTextGroup>(title);
    link->pMenuVar = nullptr;
    link->pNext = nullptr;
    link->pLinkMenu = ptr32<sAMenuHeader>(target);
    link->selectionTag = 0;
    link->flags = 0;
    link->statusFlags = 0;
    link->linkType = 0;
}

// A page, modelled on a page of the current menus (its header), one of its two-choice items and one of its link
// items; filled again at each install.
void fill(Instance (&set)[PageCount], int id, ptr32<sAMenuHeader> modelPage, ptr32<sMenuItemStd> choiceItem,
          ptr32<sMenuItemStd> linkItem, ptr32<sAMenuHeader> returnTo)
{
    const PageDef &d = g.defs[id];
    Instance &inst = set[id];
    std::memcpy(guest_host(inst.header), guest_host(modelPage.address), kHeaderBytes);
    ptr32<sAMenuHeader> h(inst.header);
    h->pTitleText = ptr32<sTextGroup>(d.title);
    h->pDialogTxt = nullptr;
    h->pAdditionalText = nullptr;
    h->pSpareText = nullptr;
    h->pSelection = nullptr;
    h->pValueStore = nullptr;
    h->pSpecialMenu = nullptr;
    h->pGlobalDestMenu = nullptr;
    h->pLinkMenuReturn = returnTo;
    h->selectionTag = 0;
    h->selection = 0;
    // A plain list, sized for its own items when it is first shown (not the copied page's scroll state or size).
    h->scrollStart = 0;
    h->scrollItems = 0;
    h->colSelect = 0;
    h->rowSelect = 0;
    h->width = 0;
    h->height = 0;
    // The items in order (a moved item this level does not have is left out), then chained.
    std::vector<uint32_t> list;
    for (size_t i = 0; i < d.items.size(); ++i)
    {
        const Item &it = d.items[i];
        if (it.role == RoleMoved)
        {
            // A hidden one too (flags 0x20: MenuInitScan hides player 2's vibration item outside a two-player race).
            // Left in the list it is not drawn, but the menu code only allows for hidden items at a menu's start:
            // the highlight counted the rows shown and left / right the items, so every row after it changed the row
            // above the highlighted one (the Controls page's controller effects).
            if (const uint32_t at = g.moved[it.control]; at && (ptr32<sMenuItemStd>(at)->flags & 0x20u) == 0)
                list.push_back(at);
            continue;
        }
        list.push_back(inst.items[i]);
        if (it.link >= 0)
        {
            makeLink(inst.items[i], linkItem, it.text, set[it.link].header);
            continue;
        }
        if (it.role == RolePlayers)
        {
            makeLink(inst.items[i], linkItem, it.text, g.raceLink); // player 1's car menu
            ptr32<sMenuItemStd>(inst.items[i])->selectionTag = kMultiplayerTag;
            continue;
        }
        if (it.role == RoleOnline)
        {
            makeLink(inst.items[i], linkItem, it.text, 0u);
            ptr32<sMenuItemStd>(inst.items[i])->selectionTag = kOnlineTag + static_cast<uint32_t>(it.control);
            continue;
        }
        if (it.role == RoleAnswer)
        {
            // No: an item flagged 0x10, which the menu code takes as Back (to the page it was entered from). Yes: an
            // item with only a tag, which stays on the page with the tag as the execute code.
            makeLink(inst.items[i], linkItem, it.text, 0u);
            ptr32<sMenuItemStd> answer(inst.items[i]);
            answer->flags = it.control == 0 ? 0x10u : 0u;
            answer->selectionTag = it.control == 0 ? 0u : kQuitTag;
            continue;
        }
        std::memcpy(guest_host(inst.items[i]), guest_host(choiceItem.address), kItemBytes);
        std::memcpy(guest_host(inst.vars[i]), guest_host(choiceItem->pMenuVar.address), kVarBytes);
        ptr32<sMenuItemStd> item(inst.items[i]);
        ptr32<sMenuItemVar> var(inst.vars[i]);
        item->pTextGroup = ptr32<sTextGroup>(it.text);
        item->pMenuVar = var;
        item->pLinkMenu = nullptr;
        item->selectionTag = 0;
        item->flags = 0;
        item->statusFlags = static_cast<uint8>(item->statusFlags & ~1u); // not disabled
        var->pTextGroup = ptr32<sTextGroup>(it.choices);
        var->tagMVar = static_cast<int32>(0x10000f00u + static_cast<uint32_t>(id) * 0x40u + static_cast<uint32_t>(i)); // in no link table
        var->minValue = 0;
        var->maxValue = it.count - 1;
        var->flags = 0; // a list of choices
        var->pFeedbackVar = ptr32<int32>(d.feedback + static_cast<uint32_t>(i) * 4u);
        var->value = feedback(d, static_cast<int>(i));
    }
    for (size_t i = 0; i < list.size(); ++i)
        ptr32<sMenuItemStd>(list[i])->pNext = i + 1 < list.size() ? ptr32<sMenuItemStd>(list[i + 1]) : nullptr;
    h->menuItems = static_cast<uint8>(list.size());
    h->pMenuStart = list.empty() ? nullptr : ptr32<sMenuItemStd>(list[0]);
}

// The first two-choice item of a page (the front end's "Weapon pick-ups", the pause menu's "Show Track Directions").
ptr32<sMenuItemStd> twoChoiceItem(ptr32<sAMenuHeader> page)
{
    for (ptr32<sMenuItemStd> p = page->pMenuStart; p; p = p->pNext)
        if (p->pMenuVar && p->pMenuVar->maxValue - p->pMenuVar->minValue == 1 && p->pMenuVar->pTextGroup)
            return p;
    return nullptr;
}

// The front end's own "Controller configuration" page (Game Options > Controls): the page one of whose items opens a
// player's "Define Player n Controls" page (its group tagged 0x10000214 / 0x10000215, as BuildKeyDefinitions knows it).
ptr32<sAMenuHeader> controllerConfigPage(ptr32<sAMenuHeader> options)
{
    for (ptr32<sMenuItemStd> p = options->pMenuStart; p; p = p->pNext)
    {
        const ptr32<sAMenuHeader> page = p->pLinkMenu;
        if (!page || page.address >= 0x2000000u)
            continue;
        for (ptr32<sMenuItemStd> q = page->pMenuStart; q; q = q->pNext)
        {
            const ptr32<sAMenuHeader> define = q->pLinkMenu;
            if (define && define.address < 0x2000000u && define->pUIgroup && define->pUIgroup.address < 0x2000000u &&
                (define->pUIgroup->selectionTag == 0x10000214u || define->pUIgroup->selectionTag == 0x10000215u))
                return page;
        }
    }
    return nullptr;
}

// ---- Rebinding ----
void startCapture(int player, int control)
{
    const B::Player p = B::player(player);
    const B::Active a = B::active(player);
    const bool keyboard = usesKeyboard(player, p);
    const int pad = a.activePad; // the gamepad it reads (on Auto, the one used last)
    if (!keyboard && pad < 0)
        return;
    g.capturePlayer = player;
    g.captureControl = control;
    B::beginCapture(keyboard, pad, 6000);
    std::fprintf(stderr, "[controls] player %d %s: waiting for a key or button\n", player + 1, B::controlName(control));
}

void finishCapture()
{
    int source = 0;
    const int result = B::captureResult(&source);
    if (result == B::CaptureWaiting)
        return;
    const int player = g.capturePlayer, control = g.captureControl;
    g.capturePlayer = g.captureControl = -1;
    B::Player p = B::player(player);
    if (result == B::CaptureKey || result == B::CapturePad)
    {
        int *slot = result == B::CaptureKey ? p.key : p.pad;
        const int old = slot[control];
        for (int c = 0; c < B::ControlCount; ++c)
            if (c != control && slot[c] == source)
            {
                // The other control takes this one's old input (L3 and R3, on no page, just lose it).
                slot[c] = c == B::L3 || c == B::R3 ? 0 : old;
                std::fprintf(stderr, "[controls] player %d %s: was on %s, now %s\n", player + 1, B::controlName(c), B::sourceName(source).c_str(),
                             B::sourceName(old).c_str());
            }
        slot[control] = source;
    }
    else if (result == B::CaptureClear)
    {
        // Delete is pressed on the keyboard: it clears the key, or for a gamepad-only player the gamepad input.
        (usesKeyboard(player, p) ? p.key : p.pad)[control] = 0;
    }
    std::fprintf(stderr, "[controls] player %d %s: %s\n", player + 1, B::controlName(control),
                 result == B::CaptureCancelled ? "cancelled" : result == B::CaptureTimedOut ? "timed out" : bindingText(player, p, control).c_str());
    if (result == B::CaptureKey || result == B::CapturePad || result == B::CaptureClear)
    {
        B::setPlayer(player, p);
        settings::saveControls();
    }
}

void pollControls()
{
    if (g.capturePlayer >= 0)
        finishCapture();
    for (int id = PagePlayer1; id < PageCount; ++id)
    {
        PageDef &d = g.defs[id];
        for (int i = 0; i < static_cast<int>(d.items.size()); ++i)
        {
            const Item &item = d.items[static_cast<size_t>(i)];
            const int v = feedback(d, i);
            if (item.role == RoleLink || v == d.last[static_cast<size_t>(i)])
                continue;
            d.last[static_cast<size_t>(i)] = v;
            const int player = item.player;
            if (item.role == RoleDevice)
            {
                B::Player p = B::player(player);
                // A gamepad that is not connected is skipped (on in the same direction; back to the old choice at the end).
                int dev = v;
                const int step = v > p.device ? 1 : -1;
                while (dev >= 0 && dev < B::DeviceCount && !deviceAvailable(dev))
                    dev += step;
                if (dev < 0 || dev >= B::DeviceCount)
                    dev = p.device;
                feedback(d, i) = d.last[static_cast<size_t>(i)] = dev;
                if (dev != p.device)
                {
                    p.device = dev;
                    B::setPlayer(player, p);
                    settings::saveControls();
                    std::fprintf(stderr, "[controls] player %d device: %s\n", player + 1, B::deviceName(dev));
                }
            }
            else if (item.role == RoleReset)
            {
                B::setPlayer(player, B::defaults(player));
                settings::saveControls();
                std::fprintf(stderr, "[controls] player %d: defaults\n", player + 1);
            }
            else if (item.role == RoleControl && g.capturePlayer < 0)
                startCapture(player, item.control);
        }
    }
    refreshControlTexts();
}


// The front end's texts the pause menu reuses (in four languages): Game Options (the main menu's item that opens the
// menu), Audio Setup and its page's title, Controls and the Controller configuration page's title.
void copyFrontTexts(ptr32<sUIgroup> pUIGroup, ptr32<sAMenuHeader> options, ptr32<sAMenuHeader> config)
{
    for (ptr32<sUIgroup> grp = pUIGroup; grp->pSourceHeader.address != 0xffffffffu; grp = grp + 1)
        if (const ptr32<sAMenuHeader> h = grp->pSourceHeader)
            for (ptr32<sMenuItemStd> p = h->pMenuStart; p; p = p->pNext)
                if (p->pLinkMenu == options)
                    copyText4(g.copied[CopiedGameOptions], p->pTextGroup, kCopiedBytes);
    for (ptr32<sMenuItemStd> p = options->pMenuStart; p; p = p->pNext)
    {
        const ptr32<sAMenuHeader> page = p->pLinkMenu;
        if (!page || page.address >= 0x2000000u)
            continue;
        if (config && page == config)
        {
            copyText4(g.copied[CopiedControls], p->pTextGroup, kCopiedBytes);
            copyText4(g.copied[CopiedControlsTitle], page->pTitleText, kCopiedBytes);
        }
        for (ptr32<sMenuItemStd> q = page->pMenuStart; q; q = q->pNext)
            if (q->pMenuVar && q->pMenuVar->tagMVar == 0x1000001f) // the music volume: Audio options
            {
                copyText4(g.copied[CopiedAudioSetup], p->pTextGroup, kCopiedBytes);
                copyText4(g.copied[CopiedAudioTitle], page->pTitleText, kCopiedBytes);
                break;
            }
    }
}

// The front end's main menu: the menu one of whose items opens Game Options (that item, through item).
ptr32<sAMenuHeader> mainMenuOf(ptr32<sUIgroup> pUIGroup, ptr32<sAMenuHeader> options, ptr32<sMenuItemStd> *item)
{
    for (ptr32<sUIgroup> grp = pUIGroup; grp->pSourceHeader.address != 0xffffffffu; grp = grp + 1)
        if (const ptr32<sAMenuHeader> h = grp->pSourceHeader; h && h != options)
            for (ptr32<sMenuItemStd> p = h->pMenuStart; p; p = p->pNext)
                if (p->pLinkMenu == options)
                {
                    *item = p;
                    return h;
                }
    return nullptr;
}

// Which of the pause menu's items moves into its Game Options pages (-1: stays).
int movedKind(ptr32<sMenuItemStd> p)
{
    if (p->pMenuVar && p->pMenuVar->tagMVar == 0x1000001f)
        return MovedMusic;
    if (p->pMenuVar && p->pMenuVar->tagMVar == 0x10000026)
        return MovedSfx;
    switch (p->selectionTag)
    {
    case 0x1000028bu: return MovedVibration1;
    case 0x10000078u: return MovedVibration2;
    case kDebugMenusTag: return MovedDebug;
    default: return -1;
    }
}

// A pause menu: its moved items taken out (the first menu's kept for the pages: the cup menu has its own copies of the
// same settings), Game Options appended.
void shortenPauseMenu(ptr32<sAMenuHeader> h, bool keep)
{
    std::vector<uint32_t> list;
    for (ptr32<sMenuItemStd> p = h->pMenuStart; p; p = p->pNext)
    {
        if (p.address == g.pauseLink)
            continue;
        const int kind = movedKind(p);
        if (online::on() && p->selectionTag == 0x10000218u) // Restart: the race is everybody's
            continue;
        if (kind < 0)
            list.push_back(p.address);
        else if (keep && !g.moved[kind])
            g.moved[kind] = p.address;
    }
    list.push_back(g.pauseLink);
    for (size_t i = 0; i < list.size(); ++i)
        ptr32<sMenuItemStd>(list[i])->pNext = i + 1 < list.size() ? ptr32<sMenuItemStd>(list[i + 1]) : nullptr;
    h->pMenuStart = ptr32<sMenuItemStd>(list[0]);
    h->menuItems = static_cast<uint8>(list.size());
    if (h->selection >= static_cast<int8>(list.size()))
        h->selection = 0;
}

// A line of key hints with the front end's Back before it, in each language; kept, as each level load asks again.
uint32_t withBack(ptr32<sTextGroup> hints)
{
    static const char *const back[4] = {"}7Back ", "}7Retour ", "}7Zur\xbd" "ck ", "}7Atr\xa1s "};
    std::string lines[4], key;
    for (uint32_t i = 0; i < 4; ++i)
    {
        const ptr32<char> text = hints->pText[i] ? hints->pText[i] : hints->pText[0];
        lines[i] = std::string(back[i]) + static_cast<const char *>(guest_host(text.address));
        key += lines[i] + '\n';
    }
    uint32_t &group = g.backHints[key];
    if (group == 0u)
    {
        const char *const text[4] = {lines[0].c_str(), lines[1].c_str(), lines[2].c_str(), lines[3].c_str()};
        group = textGroup4(text, static_cast<uint32_t>(std::max({lines[0].size(), lines[1].size(), lines[2].size(), lines[3].size()})) + 1u);
    }
    return group;
}

// The key hints under the pause menu and its pages name Back too, as the front end's do (Back works on every page, and on
// the first one resumes the race, main2.cpp). The results and the cup ranking are not reached from the pause menu's items
// and keep theirs.
void showBackHints(ptr32<sAMenuHeader> h, std::vector<uint32_t> &seen)
{
    if (!h || std::find(seen.begin(), seen.end(), h.address) != seen.end())
        return;
    seen.push_back(h.address);
    for (ptr32<sTextGroup> *list : {&h->pOptionsList, &h->pOptionsList2, &h->pOptionsList3})
    {
        if (!*list || !(*list)->pText[0])
            continue;
        const char *text = static_cast<const char *>(guest_host((*list)->pText[0].address));
        if (text[0] == '}' && !std::strstr(text, "}7"))
            if (const uint32_t group = withBack(*list))
                *list = ptr32<sTextGroup>(group);
    }
    for (ptr32<sMenuItemStd> p = h->pMenuStart; p; p = p->pNext)
        if (p->linkType == 0 && p->pLinkMenu && p->pLinkMenu.address < 0x2000000u)
            showBackHints(p->pLinkMenu, seen);
}

// A language whose text is a single letter where the English is a word: the English text.
void fillMissingText(ptr32<sTextGroup> group)
{
    const auto length = [](ptr32<char> text) { return text ? std::strlen(static_cast<const char *>(guest_host(text.address))) : 0u; };
    if (!group || length(group->pText[0]) < 2u)
        return;
    for (uint32_t i = 1; i < 4; ++i)
        if (length(group->pText[i]) < 2u)
            group->pText[i] = group->pText[0];
}

// A menu's texts, and those of the pages below it.
void fillMissingTexts(ptr32<sAMenuHeader> h, std::vector<uint32_t> &seen)
{
    if (!h || h.address >= 0x2000000u || std::find(seen.begin(), seen.end(), h.address) != seen.end())
        return;
    seen.push_back(h.address);
    fillMissingText(h->pTitleText);
    fillMissingText(h->pDialogTxt);
    for (ptr32<sMenuItemStd> p = h->pMenuStart; p; p = p->pNext)
    {
        fillMissingText(p->pTextGroup);
        if (p->pMenuVar)
            fillMissingText(p->pMenuVar->pTextGroup);
        if (p->linkType == 0)
            fillMissingTexts(p->pLinkMenu, seen);
    }
}

} // namespace

// After MenuInitScan has hidden the debug item (and, in the pause menu, the two-player items outside a two-player
// race): show it, and link in the pages.
void install(ptr32<sUIgroup> pUIGroup)
{
    ptr32<sAMenuHeader> menu = nullptr;
    ptr32<sMenuItemStd> debugItem = nullptr;
    for (ptr32<sUIgroup> grp = pUIGroup; grp->pSourceHeader.address != 0xffffffffu && !menu; grp = grp + 1)
        if (const ptr32<sAMenuHeader> h = grp->pSourceHeader)
            for (ptr32<sMenuItemStd> p = h->pMenuStart; p; p = p->pNext)
                if (p->selectionTag == kDebugMenusTag)
                {
                    menu = h;
                    debugItem = p;
                    break;
                }
    if (!menu)
        return; // neither the main front end nor a race (the Track Editor's menus, say)
    debugItem->flags = static_cast<uint16>(debugItem->flags & ~0x60u); // the developers' Debug Menus, shown
    // Most of their French texts on the disc are just "D" (the pages were never meant to be seen). Where a language has no
    // text, the English one, as the German and the Spanish are.
    fillMissingText(debugItem->pTextGroup);
    if (debugItem->linkType == 0)
    {
        std::vector<uint32_t> seen;
        fillMissingTexts(debugItem->pLinkMenu, seen);
    }
    if (g.capturePlayer >= 0)
    {
        B::cancelCapture();
        g.capturePlayer = g.captureControl = -1;
    }
    if (!g.made && !makeDefs())
    {
        std::fprintf(stderr, "[enhance] could not build the settings pages (guest memory)\n");
        return;
    }
    // What the pages show comes from the settings (the file may have been changed elsewhere).
    {
        const settings::Settings now = settings::get();
        showDisplayValues(now);
        PageDef &u = g.defs[PageCheats];
        settings::Settings copy = now;
        for (int i = 0; i < kCheatCount; ++i)
            feedback(u, i) = u.last[static_cast<size_t>(i)] = cheatOf(copy, i) ? 1 : 0;
        feedback(g.defs[PageAudio], 0) = g.defs[PageAudio].last[0] = now.lowLatencyAudio ? 1 : 0;
        feedback(g.defs[PageSound], 2) = g.defs[PageSound].last[2] = now.lowLatencyAudio ? 1 : 0;
        showLanguage(settings::language());
        showPadValues(now);
        refreshControlTexts();
    }
    // The front end's Game Options: its first item (Game Setup) links to the "Game options" page, the model. The pause
    // menu (its first item is Resume Race, no link): the pause menu itself is the model.
    const ptr32<sMenuItemStd> first = menu->pMenuStart;
    const bool front = first && first->pLinkMenu;
    Instance(&set)[PageCount] = front ? g.front : g.pause;
    g.optionsMenu = 0; // set once its pages are in place
    const ptr32<sAMenuHeader> model = front ? ptr32<sAMenuHeader>(first->pLinkMenu) : menu;
    const ptr32<sMenuItemStd> choiceItem = twoChoiceItem(model);
    if (!choiceItem)
        return;
    // A link item of this menu system to copy (the pause menu's Debug Menus moves, so a copy is taken first).
    static uint32_t linkModel = 0;
    if (!linkModel && !(linkModel = alloc(kItemBytes)))
        return;
    std::memcpy(guest_host(linkModel), guest_host((front ? first : debugItem).address), kItemBytes);
    const ptr32<sMenuItemStd> linkItem(linkModel);
    for (int id = 0; id < PageCount; ++id)
        if (!set[id].made && !allocate(set[id], g.defs[id]))
        {
            std::fprintf(stderr, "[enhance] could not build the settings pages (guest memory)\n");
            return;
        }
    if (front)
    {
        const ptr32<sAMenuHeader> config = controllerConfigPage(menu);
        copyFrontTexts(pUIGroup, menu, config);
        // The players' pages from the game's own Controller configuration page (two items after its vibration
        // settings); should that page not be found, from a Controls page of ours.
        const ptr32<sAMenuHeader> playersFrom = config ? config : ptr32<sAMenuHeader>(set[PageControls].header);
        std::fill(std::begin(g.moved), std::end(g.moved), 0u);
        fill(set, PageDisplay, model, choiceItem, linkItem, menu);
        fill(set, PageGraphics, model, choiceItem, linkItem, menu);
        fill(set, PageControls, model, choiceItem, linkItem, menu);
        for (int player = 0; player < kControlPlayers; ++player)
        {
            fill(set, PagePlayer1 + player, model, choiceItem, linkItem, playersFrom);
            const ptr32<sAMenuHeader> back(set[PagePlayer1 + player].header);
            fill(set, PageButtons1 + player, model, choiceItem, linkItem, back);
            fill(set, PageSticks1 + player, model, choiceItem, linkItem, back);
        }
        if (config)
        {
            for (int i = 0; i < kControlPlayers; ++i)
                if (!g.frontPlayerLinks[i] && !(g.frontPlayerLinks[i] = alloc(kItemBytes)))
                    return;
            for (int i = 0; i < kControlPlayers; ++i)
                makeLink(g.frontPlayerLinks[i], linkItem, g.defs[PageControls].items[static_cast<size_t>(2 + i)].text, set[PagePlayer1 + i].header);
            for (int i = 1; i < kControlPlayers; ++i)
                ptr32<sMenuItemStd>(g.frontPlayerLinks[i - 1])->pNext = ptr32<sMenuItemStd>(g.frontPlayerLinks[i]);
            // Then the controller effects' rows: our Controls page's items (filled above in this menu system's look,
            // and already chained one to the next to the end).
            const Instance &rows = set[PageControls];
            ptr32<sMenuItemStd>(g.frontPlayerLinks[kControlPlayers - 1])->pNext = ptr32<sMenuItemStd>(rows.items[kPadFirst]);
            const uint32_t tail = rows.items[static_cast<size_t>(kPadFirst + kPadCount - 1)];
            const ptr32<sMenuItemStd> last = lastItem(config);
            if (last && last.address != tail)
            {
                last->pNext = ptr32<sMenuItemStd>(g.frontPlayerLinks[0]);
                config->menuItems = static_cast<uint8>(config->menuItems + kControlPlayers + kPadCount);
            }
        }
        // Screen Adjust (moving the PS2's picture) becomes Display.
        ptr32<sMenuItemStd> screenAdjust = nullptr;
        for (ptr32<sMenuItemStd> p = menu->pMenuStart; p; p = p->pNext)
            if (p->selectionTag == 0x10000203u)
                screenAdjust = p;
        if (screenAdjust)
        {
            screenAdjust->pTextGroup = ptr32<sTextGroup>(g.displayText);
            screenAdjust->pLinkMenu = ptr32<sAMenuHeader>(set[PageDisplay].header);
            screenAdjust->selectionTag = 0;
        }
        else if (g.frontFallbackLink || (g.frontFallbackLink = alloc(kItemBytes)))
        {
            makeLink(g.frontFallbackLink, linkItem, g.displayText, set[PageDisplay].header);
            const ptr32<sMenuItemStd> last = lastItem(menu);
            if (last && last.address != g.frontFallbackLink)
            {
                last->pNext = ptr32<sMenuItemStd>(g.frontFallbackLink);
                menu->menuItems = static_cast<uint8>(menu->menuItems + 1);
            }
        }
        // Graphics and Language, the rows below Display.
        const ptr32<sMenuItemStd> display = screenAdjust ? screenAdjust : ptr32<sMenuItemStd>(g.frontFallbackLink);
        if (display && (g.frontGraphicsLink || (g.frontGraphicsLink = alloc(kItemBytes))) && display->pNext.address != g.frontGraphicsLink)
        {
            makeLink(g.frontGraphicsLink, linkItem, g.graphicsText, set[PageGraphics].header);
            fill(set, PageLanguage, model, choiceItem, linkItem, menu);
            const ptr32<sMenuItemStd> language(set[PageLanguage].items[0]);
            language->pNext = display->pNext;
            ptr32<sMenuItemStd>(g.frontGraphicsLink)->pNext = language;
            display->pNext = ptr32<sMenuItemStd>(g.frontGraphicsLink);
            menu->menuItems = static_cast<uint8>(menu->menuItems + 2);
        }
        // Audio latency, the last row of the game's own Audio options page (the page holding the music volume).
        for (ptr32<sMenuItemStd> p = menu->pMenuStart; p; p = p->pNext)
        {
            const ptr32<sAMenuHeader> page = p->pLinkMenu;
            if (!page || page.address >= 0x2000000u)
                continue;
            bool audio = false;
            for (ptr32<sMenuItemStd> q = page->pMenuStart; q && !audio; q = q->pNext)
                audio = q->pMenuVar && q->pMenuVar->tagMVar == 0x1000001f;
            if (!audio)
                continue;
            fill(set, PageAudio, model, choiceItem, linkItem, page);
            const uint32_t row = set[PageAudio].items[0];
            if (const ptr32<sMenuItemStd> last = lastItem(page); last && last.address != row)
            {
                last->pNext = ptr32<sMenuItemStd>(row);
                ptr32<sMenuItemStd>(row)->pNext = nullptr;
                page->menuItems = static_cast<uint8>(page->menuItems + 1);
            }
            break;
        }
        // Cheats..., the last item of Game Options (front end only: the cars, tracks and cups are chosen there).
        fill(set, PageCheats, model, choiceItem, linkItem, menu);
        if (g.frontCheatsLink || (g.frontCheatsLink = alloc(kItemBytes)))
        {
            makeLink(g.frontCheatsLink, linkItem, g.cheatsText, set[PageCheats].header);
            if (const ptr32<sMenuItemStd> last = lastItem(menu); last && last.address != g.frontCheatsLink)
            {
                last->pNext = ptr32<sMenuItemStd>(g.frontCheatsLink);
                menu->menuItems = static_cast<uint8>(menu->menuItems + 1);
            }
        }
        // Multiplayer Race (the Race Menu) opens Local and Online; Local's rows do what it did, for 2, 3 or 4 players.
        g.raceMenu = g.raceLink = 0;
        for (ptr32<sUIgroup> grp = pUIGroup; grp->pSourceHeader.address != 0xffffffffu && !g.raceMenu; grp = grp + 1)
            if (const ptr32<sAMenuHeader> h = grp->pSourceHeader)
                for (ptr32<sMenuItemStd> p = h->pMenuStart; p && !g.raceMenu; p = p->pNext)
                    if (p->selectionTag == kMultiplayerTag && p->pLinkMenu)
                    {
                        g.raceMenu = h.address;
                        g.raceLink = p->pLinkMenu.address;
                        copyText4(g.defs[PageMultiplayer].title, p->pTextGroup, kCopiedBytes);
                        for (const int id : {PageLocal, PageOnline, PageMultiplayer, PageJoin, PageLobby, PageGuest})
                            fill(set, id, h, choiceItem, linkItem, id == PageMultiplayer ? h : ptr32<sAMenuHeader>(set[id == PageLocal || id == PageOnline ? PageMultiplayer : PageOnline].header));
                        p->pLinkMenu = ptr32<sAMenuHeader>(set[PageMultiplayer].header);
                        p->selectionTag = 0;
                    }
        // Quit Game, the last item of the main menu (after Game Options): its page, in the main menu's look, asks
        // "Are you sure?"; No goes back, Yes ends the game as the window's close button does (poll()).
        g.mainMenu = 0;
        g.quitting = false;
        ptr32<sMenuItemStd> optionsItem = nullptr;
        if (const ptr32<sAMenuHeader> mainMenu = mainMenuOf(pUIGroup, menu, &optionsItem))
        {
            // The game's own No and Yes (the memory card messages' items 0x10000626 and 0x10000625).
            for (ptr32<sUIgroup> grp = pUIGroup; grp->pSourceHeader.address != 0xffffffffu; grp = grp + 1)
                if (const ptr32<sAMenuHeader> h = grp->pSourceHeader)
                    for (ptr32<sMenuItemStd> p = h->pMenuStart; p; p = p->pNext)
                        if (p->selectionTag == 0x10000625u || p->selectionTag == 0x10000626u)
                            copyText4(g.defs[PageQuit].items[p->selectionTag == 0x10000626u ? 0 : 1].text, p->pTextGroup, 16);
            fill(set, PageQuit, mainMenu, choiceItem, optionsItem, mainMenu);
            // Game Options' own key hints: Back, Select, Move (the main menu's have no Back).
            const ptr32<sAMenuHeader> quitPage(set[PageQuit].header);
            quitPage->pOptionsList = menu->pOptionsList;
            quitPage->pOptionsList2 = menu->pOptionsList2;
            quitPage->pOptionsList3 = menu->pOptionsList3;
            if (g.frontQuitLink || (g.frontQuitLink = alloc(kItemBytes)))
            {
                makeLink(g.frontQuitLink, optionsItem, g.quitText, set[PageQuit].header);
                if (const ptr32<sMenuItemStd> last = lastItem(mainMenu); last && last.address != g.frontQuitLink)
                {
                    last->pNext = ptr32<sMenuItemStd>(g.frontQuitLink);
                    mainMenu->menuItems = static_cast<uint8>(mainMenu->menuItems + 1);
                }
                g.mainMenu = mainMenu.address;
            }
        }
        g.optionsMenu = menu.address;
        return;
    }
    // The pause menu: the race's own items, then Game Options. In a cup the pause menu is another one, the first
    // group's view (MenuInitScan), with its own items for the same settings: shortened too (the menu code sets each
    // page's way back to the menu it was entered from).
    if (!g.pauseLink && !(g.pauseLink = alloc(kItemBytes)))
        return;
    std::fill(std::begin(g.moved), std::end(g.moved), 0u);
    makeLink(g.pauseLink, linkItem, g.copied[CopiedGameOptions], set[PageOptions].header);
    shortenPauseMenu(menu, true);
    if (const uint32_t cupMenu = pUIGroup->viewPosTag; cupMenu != 0u && cupMenu != menu.address && cupMenu < 0x2000000u)
        shortenPauseMenu(ptr32<sAMenuHeader>(cupMenu), false);
    fill(set, PageOptions, model, choiceItem, linkItem, menu);
    fill(set, PageSound, model, choiceItem, linkItem, ptr32<sAMenuHeader>(set[PageOptions].header));
    fill(set, PageDisplay, model, choiceItem, linkItem, ptr32<sAMenuHeader>(set[PageOptions].header));
    fill(set, PageGraphics, model, choiceItem, linkItem, ptr32<sAMenuHeader>(set[PageOptions].header));
    fill(set, PageControls, model, choiceItem, linkItem, ptr32<sAMenuHeader>(set[PageOptions].header));
    for (int player = 0; player < kControlPlayers; ++player)
    {
        fill(set, PagePlayer1 + player, model, choiceItem, linkItem, ptr32<sAMenuHeader>(set[PageControls].header));
        const ptr32<sAMenuHeader> back(set[PagePlayer1 + player].header);
        fill(set, PageButtons1 + player, model, choiceItem, linkItem, back);
        fill(set, PageSticks1 + player, model, choiceItem, linkItem, back);
    }
    g.optionsMenu = set[PageOptions].header;
    std::vector<uint32_t> seen;
    showBackHints(menu, seen);
    if (const uint32_t cupMenu = pUIGroup->viewPosTag; cupMenu != 0u && cupMenu < 0x2000000u)
        showBackHints(ptr32<sAMenuHeader>(cupMenu), seen);
}

// The Local page's row for an item: how many players it is for, 0 for any other item.
int localPlayers(uint32_t item)
{
    const PageDef &d = g.defs[PageLocal];
    for (size_t i = 0; g.front[PageLocal].made && i < d.items.size(); ++i)
        if (g.front[PageLocal].items[i] == item)
            return d.items[i].control;
    return 0;
}

// The menus before the number of players is chosen: the main menu, the Race Menu, Multiplayer Race and its pages.
bool beforePlayers(uint32_t menu)
{
    if (menu == g.mainMenu || menu == g.raceMenu)
        return true;
    for (const int id : {PageMultiplayer, PageLocal, PageOnline, PageJoin})
        if (g.front[id].made && menu == g.front[id].header)
            return true;
    return false;
}

// How many players the Local page's row chosen last is for.
int localPlayersChosen()
{
    return g.front[PageLocal].made ? std::clamp(g.localSelection + 2, 2, players::kMaxViews) : 2; // (the game clears a row as its menu closes)
}

// The active menu is one of the players' PC Controls pages. Their rows name the DualShock 2's controls ("L2 - Look
// backwards: Pad LS"): names, which the button prompts leave as they are (amenu_prompts.cpp).
bool namesControls()
{
    const ptr32<sMenuSystem> ms = G(pMenuSystemG);
    if (!g.made || !ms || !ms->pActiveMenu)
        return false;
    const uint32_t active = ms->pActiveMenu.address;
    for (int id = PagePlayer1; id < PageCount; ++id)
        if ((g.front[id].made && g.front[id].header == active) || (g.pause[id].made && g.pause[id].header == active))
            return true;
    return false;
}

// ---- Online (rc_online.h, rc_net.h) ----
namespace lobby {
enum Edit { EditNone, EditName, EditAddress };
struct
{
    bool parked = false; // the join page waits on Address for a race to turn up
    bool flow = false, hosts = false; // the car menus lead to the lobby; of a race hosted here, or to join at:
    std::string address;
    int cars[net::kPerPc] = {1, 2, 3, 4};
    net::Config config;
    bool configured = false, racing = false; // a race has started: its end comes back to the lobby
    int edit = EditNone;
    std::string typed, message;
    std::vector<net::Found> found;
    std::vector<std::string> own; // this PC's addresses
} o;

int activePage()
{
    const ptr32<sMenuSystem> ms = G(pMenuSystemG);
    if (ms && ms->pActiveMenu)
        for (const int id : {PageOnline, PageJoin, PageLobby, PageGuest})
            if (g.front[id].made && ms->pActiveMenu.address == g.front[id].header)
                return id;
    return -1;
}

void show(uint32_t menu)
{
    sMenuSystem &ms = *G(pMenuSystemG);
    ms.pLastActiveMenu = ms.pActiveMenu;
    ms.pActiveMenu = ptr32<sAMenuHeader>(menu);
    ms.newMenuFlag = 1;
    ms.executeCode = 0;
}

const char *why(net::Why w)
{
    switch (w)
    {
    case net::Why::NoAnswer: return "Nobody hosts a race at that address";
    case net::Why::Full: return "That race has no room for more players";
    case net::Why::OtherBuild: return "The host has another version of the game";
    case net::Why::OtherDisc: return "The host plays from the other region's disc";
    case net::Why::InRace: return "That race is on; try again when it is over";
    case net::Why::HostLeft: return "The host has left";
    case net::Why::Lost: return "The connection was lost";
    case net::Why::HostStuck: return "The host's game has stopped";
    case net::Why::NoSocket: return "The network can't be used (is another copy hosting?)";
    case net::Why::BadAddress: return "That address was not found";
    default: return "";
    }
}

void seats(bool ready)
{
    const settings::Settings &s = settings::get();
    net::Seat seat[net::kPerPc];
    for (int i = 0; i < s.onlinePeople; ++i)
    {
        std::string name = s.onlineName;
        if (i > 0)
            name = name.substr(0, static_cast<size_t>(net::kNameBytes - 2)) + " " + std::to_string(i + 1);
        seat[i] = {name, static_cast<uint8_t>(o.cars[i]), ready};
    }
    if (net::view().phase == net::Phase::Off || net::view().phase == net::Phase::Failed)
    {
        if (o.hosts)
            net::host(net::port(), online::build(), disc::europe() ? 1 : 0, seat, s.onlinePeople);
        else
            net::join(o.address, online::build(), disc::europe() ? 1 : 0, seat, s.onlinePeople);
    }
    else
        net::setSeats(seat, s.onlinePeople);
}

// To player 1's car menu, and from the last player's here to the lobby.
void chooseCars(int page)
{
    o.flow = true;
    o.message.clear();
    ptr32<sAMenuHeader>(g.raceLink)->pLinkMenuReturn = ptr32<sAMenuHeader>(g.front[page].header);
    takePlayers(settings::get().onlinePeople);
    show(g.raceLink);
}

bool unlocked(int level, int direction) { return (G(mainVarG).rewards.lvlAvailability[(level - 1) % 24] & (1u << direction)) != 0; }

void stepped(int step, int by)
{
    settings::Settings s = settings::get();
    net::Config &c = o.config;
    const auto turn = [by](int v, int low, int high) { return v + by > high ? low : v + by < low ? high : v + by; };
    int direction = c.reverse + 2 * c.mirror;
    switch (step)
    {
    case StepPeople: s.onlinePeople = turn(s.onlinePeople, 1, net::kPerPc); break;
    case StepTrack:
        for (int k = 0, level = c.level; k < 24; ++k)
            if (level = turn(level, 1, 24), c.level = static_cast<uint8_t>(level); unlocked(level, 0))
                break;
        if (!unlocked(c.level, direction))
            c.reverse = c.mirror = 0;
        break;
    case StepDirection:
        for (int k = 0; k < 4; ++k)
            if (direction = turn(direction, 0, 3); unlocked(c.level, direction))
                break;
        if (unlocked(c.level, direction))
            c.reverse = direction & 1, c.mirror = static_cast<uint8_t>(direction >> 1);
        break;
    case StepLaps: s.onlineLaps = c.laps = static_cast<uint8_t>(turn(c.laps, 1, 9)); break;
    case StepCars: s.onlineCars = c.cars = static_cast<uint8_t>(turn(c.cars, std::max(net::view().people, 2), net::kPeople)); break;
    case StepPickups: c.pickups = c.pickups ? 0 : 1; break;
    default: break;
    }
    settings::set(s);
    net::setConfig(c);
}

void texts()
{
    const settings::Settings &s = settings::get();
    const net::Config &c = o.config;
    static constexpr const char *kDirections[4] = {"Normal", "Reversed", "Mirrored", "Mirrored, reversed"};
    for (const int id : {PageOnline, PageJoin, PageLobby})
        for (size_t i = 0; i < g.defs[id].items.size(); ++i)
        {
            const Item &it = g.defs[id].items[i];
            if (it.role == RoleStep)
            {
                const std::string v = it.control == StepPeople      ? std::to_string(s.onlinePeople)
                                      : it.control == StepTrack     ? trackName(c.level)
                                      : it.control == StepDirection ? kDirections[c.reverse + 2 * c.mirror]
                                      : it.control == StepLaps      ? std::to_string(c.laps)
                                      : it.control == StepCars      ? std::to_string(std::max<int>(c.cars, net::view().people))
                                                                    : c.pickups ? "On" : "Off";
                setText(it.choices, v + "*" + v + "*" + v, kTextBytes * 3u);
            }
            else if (it.role == RoleOnline && it.control == OnName)
                setText(it.text, "Your name: " + (o.edit == EditName ? o.typed + "_" : s.onlineName), kTextBytes);
            else if (it.role == RoleOnline && it.control == OnAddress)
                setText(it.text, "Address: " + (o.edit == EditAddress ? o.typed + "_" : s.onlineAddress.empty() ? "type one" : s.onlineAddress), kTextBytes);
            else if (it.role == RoleOnline && it.control >= OnFound && it.control < OnAddress)
            {
                const size_t k = static_cast<size_t>(it.control - OnFound);
                setText(it.text, k < o.found.size() ? o.found[k].name + (o.found[k].racing ? " (racing)" : " (" + std::to_string(o.found[k].people) + (o.found[k].people == 1 ? " player)" : " players)"))
                                 : k == 0           ? "Looking on this network..."
                                                    : "-",
                        kTextBytes);
            }
        }
}

void chosen(int row)
{
    const settings::Settings &s = settings::get();
    const net::View v = net::view();
    switch (row)
    {
    case OnHost:
        o.hosts = true;
        chooseCars(PageOnline);
        break;
    case OnName:
    case OnAddress:
        o.edit = row == OnName ? EditName : EditAddress;
        o.typed = row == OnAddress ? s.onlineAddress : s.onlineName == settings::Settings{}.onlineName ? "" : s.onlineName; // (the first name is typed anew)
        B::beginText(o.typed, row == OnName ? net::kNameBytes : 40);
        break;
    case OnJoin:
        if (s.onlineAddress.empty())
            return chosen(OnAddress);
        o.hosts = false;
        o.address = s.onlineAddress;
        chooseCars(PageJoin);
        break;
    case OnStart:
    {
        bool all = v.people >= 2;
        for (int i = 0; i < v.people; ++i)
            all = all && v.person[i].ready != 0;
        if (all)
            net::start();
        break;
    }
    case OnCar:
        seats(false);
        chooseCars(v.host ? PageLobby : PageGuest);
        break;
    case OnLeave:
        net::leave();
        show(g.front[PageOnline].header);
        break;
    default:
        if (const size_t k = static_cast<size_t>(row - OnFound); k < o.found.size())
        {
            o.hosts = false;
            o.address = o.found[k].address;
            chooseCars(PageJoin);
        }
    }
}

void openLobby()
{
    o.flow = false;
    if (!o.configured)
    {
        o.configured = true;
        o.config.laps = static_cast<uint8_t>(settings::get().onlineLaps);
        o.config.cars = static_cast<uint8_t>(settings::get().onlineCars);
        if (!unlocked(o.config.level, 0))
            stepped(StepTrack, 1);
    }
    seats(true);
    if (o.hosts)
    {
        net::setConfig(o.config);
        o.own = net::addresses();
        o.own.resize(std::min<size_t>(o.own.size(), 4));
    }
    show(g.front[o.hosts ? PageLobby : PageGuest].header);
}

void poll()
{
    if (!g.raceMenu || !g.front[PageLobby].made)
        return;
    sMenuSystem &ms = *G(pMenuSystemG);
    const net::View v = net::view();
    if (o.racing && static_cast<uint32_t>(G(mainVarG).toDo) == 1u && ms.pActiveMenu && G(frontEndVarG).active == 2 && G(mainVarG).status == static_cast<eMain>(0)) // back from a race
    {
        o.racing = false;
        takePlayers(settings::get().onlinePeople);
        if (v.phase == net::Phase::Failed || v.phase == net::Phase::Off)
        {
            o.message = why(v.why);
            net::leave();
            show(g.front[PageOnline].header);
        }
        else
            openLobby();
        return;
    }
    const int page = activePage();
    if (page >= 0 || v.phase != net::Phase::Off)
        G(frontEndVarG).uiDemoLoopWait = 0; // no demo race while somebody waits for the others
    net::find(page == PageJoin);
    if (page == PageJoin)
    {
        o.found = net::found();
        // The places without a race are passed over (the status bit the menu code itself uses for that).
        const ptr32<sAMenuHeader> h(g.front[PageJoin].header);
        int i = 0;
        for (ptr32<sMenuItemStd> p = h->pMenuStart; p && i < OnAddress - OnFound; p = p->pNext, ++i)
            p->statusFlags = static_cast<uint8>((p->statusFlags & 0xfeu) | (static_cast<size_t>(i) < o.found.size() ? 0u : 1u));
        if (h->selection < OnAddress - OnFound && static_cast<size_t>(h->selection) >= o.found.size())
            h->selection = static_cast<int8>(o.found.empty() ? OnAddress - OnFound : 0), o.parked = true;
        else if (h->selection != OnAddress - OnFound || o.edit != EditNone)
            o.parked = false; // (the player moved)
        else if (o.parked && !o.found.empty())
            h->selection = 0, o.parked = false; // the first race that turns up
    }
    if (o.edit != EditNone)
    {
        const int result = B::textResult(o.typed);
        if (result != B::CaptureWaiting)
        {
            settings::Settings s = settings::get();
            const size_t first = o.typed.find_first_not_of(' '), last = o.typed.find_last_not_of(' ');
            const std::string text = first == std::string::npos ? "" : o.typed.substr(first, last - first + 1);
            if (o.edit == EditName && !text.empty())
                s.onlineName = text;
            else if (o.edit == EditAddress)
                s.onlineAddress = text;
            settings::set(s);
            o.edit = EditNone;
        }
    }
    // Left and right on a row.
    for (const int id : {PageOnline, PageLobby})
        for (size_t i = 0; i < g.defs[id].items.size(); ++i)
            if (g.defs[id].items[i].role == RoleStep)
            {
                int32_t &value = feedback(g.defs[id], static_cast<int>(i));
                if (page == id && value != 1)
                    stepped(g.defs[id].items[i].control, value == 0 ? -1 : 1);
                value = 1;
                ptr32<sMenuItemVar>(g.front[id].vars[i])->value = 1;
            }
    if (page >= 0)
        texts();
    if (page == PageLobby || page == PageGuest)
    {
        if (v.phase == net::Phase::Failed)
        {
            o.message = why(v.why);
            net::leave();
            return show(g.front[PageOnline].header);
        }
        if (v.phase == net::Phase::Race)
        {
            o.racing = true;
            online::setUpRace();
            std::snprintf(static_cast<char *>(guest_host(guest_addr(G(mainVarG).trackNames[0]))), sizeof G(mainVarG).trackNames[0], "%s", trackName(v.config.level).c_str());
            guest_call<void>(sym::RCMusicPause, 0xf);
            return;
        }
    }
    else if (ms.pActiveMenu && v.phase != net::Phase::Off && !(o.flow && (ms.pActiveMenu->moreFlags & 0x20u) != 0))
        net::leave(); // Back from the lobby
    if (o.flow && page >= 0)
        o.flow = false; // Back from the cars
    if (page >= 0 && ms.executeCode >= kOnlineTag && ms.executeCode < kOnlineTag + OnRows)
    {
        const int row = static_cast<int>(ms.executeCode - kOnlineTag);
        ms.executeCode = 0;
        o.message.clear();
        chosen(row);
    }
}
} // namespace lobby

uint32_t pageView(uint32_t menu)
{
    for (const int id : {PageOnline, PageJoin})
        if (g.front[id].made && menu == g.front[id].header && g.raceMenu)
            return g.raceMenu;
    return menu;
}

bool onlineCar(int player, int type)
{
    if (!lobby::o.flow || player < 0 || player >= net::kPerPc)
        return false;
    lobby::o.cars[player] = type;
    if (player + 1 < settings::get().onlinePeople)
        return false;
    lobby::openLobby();
    return true;
}

void onlinePanel(std::vector<PanelLine> &info, std::vector<PanelLine> &people)
{
    info.clear();
    people.clear();
    const int page = lobby::activePage();
    constexpr players::Colour plain{0x7f, 0x7f, 0x7f}, quiet{0x60, 0x60, 0x60};
    if ((page == PageOnline || page == PageJoin) && !lobby::o.message.empty())
        info.push_back({plain, lobby::o.message, ""});
    if (page != PageLobby && page != PageGuest)
        return;
    const net::View v = net::view();
    if (v.phase == net::Phase::Joining)
        info.push_back({plain, "Joining...", ""});
    if (v.phase == net::Phase::Race)
        info.push_back({plain, "The race starts...", ""});
    if (v.phase != net::Phase::Lobby)
        return;
    if (v.host)
    {
        info.push_back({quiet, "Others join at", ""});
        for (const std::string &a : lobby::o.own)
            info.push_back({plain, a, ""});
        if (v.people < 2)
            info.push_back({quiet, "Waiting for players", ""});
    }
    else
    {
        const net::Config &c = v.config;
        info.push_back({plain, trackName(c.level), ""});
        if (c.reverse || c.mirror)
            info.push_back({plain, c.reverse && c.mirror ? "Mirrored, reversed" : c.reverse ? "Reversed" : "Mirrored", ""});
        info.push_back({quiet, std::to_string(c.laps) + (c.laps == 1 ? " lap, " : " laps, ") + std::to_string(std::max<int>(c.cars, v.people)) + " cars", ""});
        if (!c.pickups)
            info.push_back({quiet, "No weapon pick-ups", ""});
        info.push_back({quiet, "Waiting for " + std::string(v.person[0].name), ""});
    }
    for (int i = 0; i < v.people; ++i)
        people.push_back({players::colourOf(i), v.person[i].name, v.person[i].ready ? carName(v.person[i].car) : "choosing..."});
}

// Each front-end frame and each paused race frame: a choice the player changed becomes the setting (applied live where
// it can be, and saved), or starts a rebind.
void poll()
{
    if (!g.made)
        return;
    if (std::getenv("RC_ENHANCE_DEBUG"))
    {
        static uint32_t lastActive = 0;
        const ptr32<sAMenuHeader> a = G(pMenuSystemG)->pActiveMenu;
        if (a && a.address != lastActive)
        {
            lastActive = a.address;
            std::fprintf(stderr, "[enhance-debug] active %08x flags %04x more %04x even %04x items %u sel %d scrollItems %d scrollStart %d dlg %d w %u h %u changeY %u sel* %08x\n",
                         a.address, a->flags, a->moreFlags, a->evenMoreFlags, a->menuItems, a->selection, a->scrollItems,
                         a->scrollStart, a->dlgLines, a->width, a->height, a->changeY, a->pSelection.address);
            for (ptr32<sMenuItemStd> p = a->pMenuStart; p; p = p->pNext)
                std::fprintf(stderr, "[enhance-debug]   item %08x flags %04x status %02x var %08x\n", p.address, p->flags, p->statusFlags, p->pMenuVar.address);
        }
    }
    // Quit Game (the front end's main menu): Yes leaves kQuitTag as the execute code until the menu's next pass.
    if (g.mainMenu && g.front[PageQuit].made)
    {
        const ptr32<sMenuSystem> ms = G(pMenuSystemG);
        const ptr32<sAMenuHeader> page(g.front[PageQuit].header);
        const ptr32<sAMenuHeader> mainMenu(g.mainMenu);
        if (ms && ms->pActiveMenu == mainMenu)
            g.mainSelection = mainMenu->selection;
        if (ms && ms->pActiveMenu == page)
        {
            // The game puts a menu's highlight back to its first row when one of its pages opens: back on Quit Game,
            // for No and Triangle.
            mainMenu->selection = g.mainSelection;
            if (ms->executeCode == kQuitTag && !g.quitting)
            {
                g.quitting = true;
                std::fprintf(stderr, "[enhance] Quit Game: Yes; the game ends as for the window's close button\n");
                ps2x::checklog::line("E quit from the menu"); // the corpus: what the game does until the window closes is not checked
                ps2_host_display::requestQuit();
            }
        }
        else
            page->selection = 0; // No again the next time the page opens
    }
    // The Race Menu: back from Local and Online to Multiplayer Race (as above).
    if (const ptr32<sMenuSystem> ms = G(pMenuSystemG); ms && g.raceMenu)
    {
        const ptr32<sAMenuHeader> race(g.raceMenu);
        if (ms->pActiveMenu == race)
            g.raceSelection = race->selection;
        else if (g.front[PageLocal].made)
        {
            // The Local page keeps its row, from one race to the next too.
            const ptr32<sAMenuHeader> local(g.front[PageLocal].header);
            if (ms->pActiveMenu == local)
                g.localSelection = local->selection;
            else
                local->selection = g.localSelection;
            for (const int id : {PageMultiplayer, PageLocal, PageOnline, PageJoin})
                if (g.front[id].made && ms->pActiveMenu.address == g.front[id].header)
                    race->selection = g.raceSelection;
        }
    }
    // Game Options: back from one of these pages to its row, not the first (as above).
    if (const ptr32<sMenuSystem> ms = G(pMenuSystemG); ms && g.optionsMenu)
    {
        const ptr32<sAMenuHeader> options(g.optionsMenu);
        if (ms->pActiveMenu == options)
            g.optionsSelection = options->selection;
        else
            for (const int id : {PageDisplay, PageGraphics, PageSound, PageControls, PageCheats})
                for (const Instance *inst : {&g.front[id], &g.pause[id]})
                    if (inst->made && ms->pActiveMenu.address == inst->header && options->selection != g.optionsSelection)
                        options->selection = g.optionsSelection;
    }
    settings::Settings s = settings::get();
    bool changed = false;
    for (int i = 0; i < kEnhanceCount; ++i)
    {
        PageDef &d = g.defs[g.choicePage[i]];
        const int row = g.choiceRow[i], v = feedback(d, row);
        if (v == d.last[static_cast<size_t>(row)] || v < 0 || v >= kChoices[i].count)
            continue;
        d.last[static_cast<size_t>(row)] = v;
        apply(s, i, v);
        changed = true;
    }
    // The controller effects (Controls pages): read live by rc_padfx.cpp.
    PageDef &c = g.defs[PageControls];
    bool hapticsChanged = false, speakerChanged = false;
    for (int k = 0; k < kPadCount; ++k)
    {
        const int i = kPadFirst + k, v = feedback(c, i);
        if (v == c.last[static_cast<size_t>(i)] || v < 0 || v >= kPadChoices[k].count)
            continue;
        c.last[static_cast<size_t>(i)] = v;
        padApply(s, k, v);
        changed = true;
        hapticsChanged = hapticsChanged || k == 0;
        speakerChanged = speakerChanged || k == 3;
    }
    // Audio latency (the front end's Audio options, the pause menu's Audio Setup).
    for (const auto &[page, item] : {std::pair{PageAudio, 0}, std::pair{PageSound, 2}})
    {
        PageDef &d = g.defs[page];
        const int v = feedback(d, item);
        if (v == d.last[static_cast<size_t>(item)] || (v != 0 && v != 1))
            continue;
        s.lowLatencyAudio = v != 0;
        changed = true;
        for (const auto &[otherPage, otherItem] : {std::pair{PageAudio, 0}, std::pair{PageSound, 2}})
            feedback(g.defs[otherPage], otherItem) = g.defs[otherPage].last[static_cast<size_t>(otherItem)] = v;
        std::fprintf(stderr, "[enhance] audio latency %s\n", v ? "low" : "normal");
        break;
    }
    // Language (Game Options, in the front end and the pause menu): the texts change at once.
    bool languageChanged = false;
    for (const auto &[page, item] : kLanguageRows)
    {
        const int v = feedback(g.defs[page], item);
        if (v == g.defs[page].last[static_cast<size_t>(item)] || v < 0 || v >= settings::LanguageCount)
            continue;
        s.language = v;
        changed = languageChanged = true;
        showLanguage(v);
        break;
    }
    // Cheats (front end's Game Options > Cheats...).
    PageDef &u = g.defs[PageCheats];
    bool cheatsChanged = false;
    for (int i = 0; i < kCheatCount; ++i)
    {
        const int v = feedback(u, i);
        if (v == u.last[static_cast<size_t>(i)] || (v != 0 && v != 1))
            continue;
        u.last[static_cast<size_t>(i)] = v;
        cheatOf(s, i) = v != 0;
        changed = cheatsChanged = true;
    }
    if (changed)
    {
        settings::set(s);
        if (languageChanged)
            RcApplyLanguage();
        if (cheatsChanged)
            unlock::changed(); // the game's own rebuild of what is unlocked, with the switches
        if (hapticsChanged)
            padfx::menuHapticsChanged(); // a tick at the new strength on the pad that changed it
        if (speakerChanged)
            speaker::volumeChanged(); // the confirm sound at the new volume on that pad's Steam Controller
        RcRefreshRaceUpdate(); // the race frame rate and smooth motion, if a race is on
        std::fprintf(stderr, "[enhance] settings changed and saved to %s\n", settings::filePath());
    }
    pollControls();
    if (!online::racing())
        lobby::poll();
}

// Track Editor > Options (2026-12-13): "View range" (the view distance), Original (the grid and the track drawn 3
// units round the cursor, as the game does) or Whole track (all 16 x 16 units, as the editor's far view draws them),
// settings.ini's tedit_view. The page comes from the editor's level file, loaded again at each visit: the item (made
// once, from a copy of the page's own first choice item, Track Theme) is appended whenever the page's list does not
// hold it. Each editor pass (main.cpp) also hands the setting to the drawing code (tedit::wholeView). Nothing happens
// before the front end has installed its pages (g.made), so outside the game (the oracle) the editor stays the
// original.
namespace {
struct EditorView
{
    uint32_t item = 0, var = 0, text = 0, choices = 0, value = 0; // guest memory, made once
    int last = -1;                                                // the value last seen on the page
} g_editorView;
} // namespace

// Play Track: the game's two-player race (tag 0x1000022f), and after it the same for 3 and 4 people (kEditorRace3, kEditorRace4:
// tedit_mainmenu.cpp).
void editorRaces()
{
    static uint32_t items[2]{}, texts[2]{}, two = 0;
    const ptr32<sAMenuHeader> main = G(tEditVarG).pTrackMainMenu;
    if (!main)
        return;
    for (ptr32<sMenuItemStd> top = main->pMenuStart; top; top = top->pNext)
        for (ptr32<sMenuItemStd> p = top->pLinkMenu ? top->pLinkMenu->pMenuStart : nullptr; p; p = p->pNext)
        {
            if (static_cast<uint32_t>(p->selectionTag) != 0x1000022fu)
                continue;
            if (p->pNext && p->pNext.address == items[0])
                return;
            for (int i = 0; i < 2; ++i)
            {
                if (!items[i])
                {
                    items[i] = alloc(kItemBytes);
                    texts[i] = i == 0 ? textGroup4({"3 Player Race", "Course 3 joueurs", "3-Spieler-Rennen", "Carrera 3 jugadores"}, 32)
                                      : textGroup4({"4 Player Race", "Course 4 joueurs", "4-Spieler-Rennen", "Carrera 4 jugadores"}, 32);
                }
                if (!items[i] || !texts[i])
                    return;
                std::memcpy(guest_host(items[i]), guest_host(p.address), kItemBytes);
                const ptr32<sMenuItemStd> item(items[i]);
                item->pTextGroup = ptr32<sTextGroup>(texts[i]);
                item->selectionTag = static_cast<uint32>(i == 0 ? tedit::kEditorRace3 : tedit::kEditorRace4);
            }
            if (!two) // (the game's own says Multiplayer Race)
                two = textGroup4({"2 Player Race", "Course 2 joueurs", "2-Spieler-Rennen", "Carrera 2 jugadores"}, 32);
            if (two)
                p->pTextGroup = ptr32<sTextGroup>(two);
            ptr32<sMenuItemStd>(items[1])->pNext = p->pNext;
            ptr32<sMenuItemStd>(items[0])->pNext = ptr32<sMenuItemStd>(items[1]);
            p->pNext = ptr32<sMenuItemStd>(items[0]);
            top->pLinkMenu->menuItems = static_cast<uint8>(top->pLinkMenu->menuItems + 2u);
            return;
        }
}

void editorPass()
{
    if (!g.made)
        return;
    editorRaces();
    EditorView &e = g_editorView;
    const ptr32<sAMenuHeader> options = G(tEditVarG).pTrackOptionsMenu;
    if (options && e.item == 0u)
    {
        e.item = alloc(kItemBytes);
        e.var = alloc(kVarBytes);
        // The value in the %s, on a second line as Track Theme's. No small s in the label: the game's
        // AmenuRemovePercentS drops any letter followed by an s, and the s ("View distance" showed as "View dtance").
        e.text = textGroup("View range:%s");
        e.choices = textGroup("Original*Whole track");
        e.value = alloc(16u);
        if (!e.item || !e.var || !e.text || !e.choices || !e.value)
            e.item = 0u;
    }
    bool present = false;
    ptr32<sMenuItemStd> model = nullptr;
    if (options && e.item != 0u)
        for (ptr32<sMenuItemStd> p = options->pMenuStart; p; p = p->pNext)
        {
            present = present || p.address == e.item;
            if (!model && p.address != e.item && p->pMenuVar && p->pMenuVar->pTextGroup)
                model = p;
        }
    if (options && e.item != 0u && !present && model)
    {
        std::memcpy(guest_host(e.item), guest_host(model.address), kItemBytes);
        std::memcpy(guest_host(e.var), guest_host(model->pMenuVar.address), kVarBytes);
        ptr32<sMenuItemStd> item(e.item);
        ptr32<sMenuItemVar> var(e.var);
        item->pTextGroup = ptr32<sTextGroup>(e.text);
        item->pMenuVar = var;
        item->pLinkMenu = nullptr;
        item->pNext = nullptr;
        item->selectionTag = 0;
        item->flags = 0;
        item->statusFlags = static_cast<uint8>(item->statusFlags & ~1u); // not disabled
        var->pTextGroup = ptr32<sTextGroup>(e.choices);
        var->tagMVar = static_cast<int32>(0x10000f00u + PageCount * 0x40u); // in no link table
        var->minValue = 0;
        var->maxValue = 1;
        var->pFeedbackVar = ptr32<int32>(e.value); // flags as Track Theme's: a list of choices, shown on two lines
        e.last = settings::get().teditWholeView ? 1 : 0;
        var->value = e.last;
        *static_cast<int32_t *>(guest_host(e.value)) = e.last;
        lastItem(options)->pNext = item;
        options->menuItems = static_cast<uint8>(options->menuItems + 1u);
        present = true;
    }
    if (present)
    {
        const int v = *static_cast<int32_t *>(guest_host(e.value));
        if (v != e.last && (v == 0 || v == 1))
        {
            e.last = v;
            settings::Settings s = settings::get();
            s.teditWholeView = v != 0;
            settings::set(s);
            std::fprintf(stderr, "[enhance] Track Editor view distance: %s (saved to %s)\n", v ? "whole track" : "original",
                         settings::filePath());
        }
    }
    tedit::wholeView = settings::get().teditWholeView;
}

} // namespace rc::enhance
