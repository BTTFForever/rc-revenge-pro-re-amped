// The enhanced recomp's settings (rc_settings.h).
#include "rc_settings.h"
#include "rc_decomp.h"

#include "runtime/ps2_display_options.h"
#include "runtime/ps2_input_bindings.h"
#include "runtime/ps2_audio.h"
#include "ps2_host_platform.h"
#include "ps2x/iop/iop_subsystem.h"
#include "runtime/ps2_crash_info.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

#ifdef _WIN32
extern "C" __declspec(dllimport) unsigned short __stdcall GetUserDefaultUILanguage(void);
#endif

namespace rc::settings {

namespace {

constexpr float kAspects[AspectCount] = {4.0f / 3.0f, 16.0f / 9.0f, 16.0f / 10.0f, 21.0f / 9.0f, 0.0f}; // auto: 0, the window's
constexpr const char *kAspectNames[AspectCount] = {"4:3", "16:9", "16:10", "21:9", "auto"};
constexpr const char *kResolutionNames[ResolutionCount] = {"auto", "2160", "1440", "1080", "720", "480", "ps2"};
constexpr int kResolutionLines[ResolutionCount] = {0, 2160, 1440, 1080, 720, 480, -2 * kScreenLines}; // ps2: both fields' lines, 480
constexpr const char *kAntiAliasNames[AntiAliasCount] = {"off", "fxaa", "2x", "4x"};
constexpr const char *kHudFilterNames[HudFilterCount] = {"original", "sharp", "nearest"};
constexpr const char *kTextureFilterNames[TextureFilterCount] = {"original", "nearest", "aniso2", "aniso4", "aniso8", "aniso16"};
constexpr const char *kRendererNames[RendererCount] = {"vulkan", "opengl"};
bool g_sawRenderer = false; // the file has a renderer= line

int rendererFromText(const std::string &text)
{
    return text == "opengl" || text == "gl" ? RendererOpenGL : RendererVulkan;
}

std::mutex g_mutex;
Settings g_settings;
std::string g_path;
std::atomic<float> g_autoAspect{16.0f / 9.0f}; // aspect auto: the frame's (latchAspect)

bool envSet(const char *name, const char *&value)
{
    value = std::getenv(name);
    return value && *value;
}

int aspectFromText(const std::string &text)
{
    for (int i = 0; i < AspectCount; ++i)
        if (text == kAspectNames[i])
            return i;
    float w = 0, h = 0;
    if (std::sscanf(text.c_str(), "%f:%f", &w, &h) == 2 && h > 0)
    {
        const float r = w / h;
        int best = 0;
        for (int i = 1; i < AspectAuto; ++i)
            if (std::abs(kAspects[i] - r) < std::abs(kAspects[best] - r))
                best = i;
        return best;
    }
    return Aspect4x3;
}

template <int N>
int nameIndex(const char *const (&names)[N], const std::string &text)
{
    for (int i = 0; i < N; ++i)
        if (text == names[i])
            return i;
    return 0;
}

int antiAliasFromText(const std::string &text)
{
    for (int i = 0; i < AntiAliasCount; ++i)
        if (text == kAntiAliasNames[i])
            return i;
    return AntiAliasOff;
}

int fpsIndex(int hz)
{
    int best = 0;
    for (int i = 1; i < kRaceFpsCount; ++i)
        if (std::abs(kRaceFps[i] - hz) < std::abs(kRaceFps[best] - hz))
            best = i;
    return best;
}

constexpr const char *kVsyncNames[] = {"off", "on", "adaptive"};

int vsyncFromText(const std::string &text)
{
    if (text == "adaptive" || text == "-1")
        return VsyncAdaptive;
    if (text == "on" || text == "1")
        return VsyncOn;
    return VsyncOff;
}

constexpr const char *kLanguageNames[LanguageCount] = {"english", "french", "german", "spanish"};
const char *languageName(int language) { return language == LanguageAuto ? "auto" : kLanguageNames[language]; }

int languageFromText(const std::string &text)
{
    for (int i = 0; i < LanguageCount; ++i)
        if (text == kLanguageNames[i])
            return i;
    return LanguageAuto;
}

constexpr const char *kPromptNames[PromptsCount] = {"ps2", "match", "off"};

constexpr const char *kSplitNames[SplitCount] = {"horizontal", "vertical"};

int splitFromText(const std::string &text)
{
    return text == "vertical" || text == "v" || text == "1" ? SplitVertical : SplitHorizontal;
}

int carsFromNumber(int n) { return n <= 0 ? 0 : std::clamp(n, 2, 8); }

// A percentage to the nearest step of 25 (menu haptics, speaker).
int percent25(int n) { return std::clamp((n + 12) / 25 * 25, 0, 100); }

// Menu haptics' strength: 0-100 in 25s; a file from batch 1 has on/off (1 is full, 0 off). Its rumble= line, the
// strength of a race rumble that was not kept (the races rumble as the game alone does), is ignored.
int hapticsFromNumber(int n) { return n == 1 ? 100 : percent25(n); }

int promptsFromText(const std::string &text)
{
    for (int i = 0; i < PromptsCount; ++i)
        if (text == kPromptNames[i])
            return i;
    return PromptsPs2;
}

// A percentage to the nearest scale step.
int uiScaleIndex(int percent)
{
    int best = 0;
    for (int i = 1; i < kUiScaleCount; ++i)
        if (std::abs(kUiScales[i] - percent) < std::abs(kUiScales[best] - percent))
            best = i;
    return best;
}

int swapInterval(int vsync) { return vsync == VsyncAdaptive ? -1 : vsync == VsyncOn ? 1 : 0; }

std::string defaultPath()
{
    std::string base;
#ifdef _WIN32
    // Windows: %APPDATA%\rc-revenge-pro\settings.ini (HOME is set only inside MSYS2 shells, so never use it here).
    if (const char *appdata = std::getenv("APPDATA"); appdata && *appdata)
        return std::string(appdata) + "\\rc-revenge-pro\\settings.ini";
#endif
    if (const char *x = std::getenv("XDG_CONFIG_HOME"); x && *x)
        base = x;
    else if (const char *home = std::getenv("HOME"); home && *home)
        base = std::string(home) + "/.config";
    else
        base = ".";
    return base + "/rc-revenge-pro/settings.ini";
}

namespace B = ps2_input_bindings;

#ifdef _WIN32
// POSIX setenv on Windows (overwrite 0 keeps a value already set).
int setenv(const char *name, const char *value, int overwrite)
{
    if (!overwrite && std::getenv(name))
        return 0;
    return _putenv_s(name, value);
}
#endif

// The file's controls_version (0: none, a file from before the Auto device). Version 2 files keep the devices as saved;
// in older ones the old defaults (player 1 keyboard+pad1, player 2 pad2), which were always written whether chosen or
// not, become Auto.
// Version 3 (race and menu controls separate, the analog throttle): an older file's gamepad bindings are brought to
// the new defaults where they were the old ones (migrateThrottle).
constexpr int kControlsVersion = 3;
int g_controlsVersion = 0;
constexpr int kControlPlayers = 4; // p1_ to p4_
bool g_sawDevice[kControlPlayers] = {};
bool g_sawPad[kControlPlayers] = {};

// A file from before the analog throttle (controls_version < 3), one player's gamepad bindings. Then the triggers
// were L2 and R2 and the stick clicks L3 and R3; now the triggers are the analog throttle, L2 and R2 are on the stick
// clicks and L3 and R3 (which the game never reads in a race) on nothing. Only what still has the old default moves;
// a binding the player changed is kept, and a trigger the player gave to another control stays that control's alone
// (no analog throttle on it). One case is brought over: Cross on the right trigger with Square on the left, the only
// way to drive with the triggers until now (digital, in the default layout); those become the analog throttle, Cross
// and Square go back to their own buttons, and a control that had been handed one of those buttons by the swap goes to
// its default.
void migrateThrottle(B::Player &p, int player)
{
    const B::Player now = B::defaults(player), old = B::standard(player); // standard(): the old gamepad defaults
    const int rt = now.pad[B::AnalogAccelerate], lt = now.pad[B::AnalogBrake];
    const auto holder = [&](int source, int except)
    {
        for (int c = 0; c < B::ControlCount; ++c)
            if (c != except && source != 0 && p.pad[c] == source)
                return c;
        return -1;
    };
    p.pad[B::AnalogAccelerate] = p.pad[B::AnalogBrake] = 0;
    bool moved[B::ControlCount]{};
    const bool pair = p.pad[B::Cross] == rt && p.pad[B::Square] == lt;
    if (pair)
        for (const int c : {B::Cross, B::Square})
        {
            p.pad[c] = 0;
            if (const int other = holder(now.pad[c], c); other >= 0)
            {
                p.pad[other] = 0;
                moved[other] = true;
            }
            p.pad[c] = now.pad[c];
        }
    for (const int c : {B::L2, B::R2, B::L3, B::R3})
        if (p.pad[c] == old.pad[c])
        {
            p.pad[c] = 0;
            moved[c] = true;
        }
    for (int c = 0; c < B::ControlCount; ++c)
        if (moved[c] && now.pad[c] != 0 && holder(now.pad[c], c) < 0)
            p.pad[c] = now.pad[c];
    if (holder(rt, -1) < 0)
        p.pad[B::AnalogAccelerate] = rt;
    if (holder(lt, -1) < 0)
        p.pad[B::AnalogBrake] = lt;
    const auto key = [&](int c) { return B::sourceKey(p.pad[c]); };
    std::fprintf(stderr, "[settings] player %d gamepad bindings from before the analog throttle: "
                         "Accelerate (analog) %s, Brake (analog) %s, L2 %s, R2 %s%s\n",
                 player + 1, key(B::AnalogAccelerate).c_str(), key(B::AnalogBrake).c_str(), key(B::L2).c_str(),
                 key(B::R2).c_str(),
                 pair ? "; Cross and Square were on the triggers: now the analog throttle, Cross and Square on their "
                        "buttons"
                      : "");
}

// A controls line: p1_device=..., p1_key_<control>=..., p1_pad_<control>=... (players 1 to 4).
bool readControl(const std::string &key, const std::string &value, B::Player players[kControlPlayers])
{
    if (key.size() < 4 || key[0] != 'p' || key[1] < '1' || key[1] >= '1' + kControlPlayers || key[2] != '_')
        return false;
    B::Player &p = players[key[1] - '1'];
    const std::string rest = key.substr(3);
    if (rest == "device")
    {
        if (const int d = B::parseDevice(value.c_str()); d >= 0)
        {
            p.device = d;
            g_sawDevice[key[1] - '1'] = true;
        }
        else
            std::fprintf(stderr, "[settings] %s=%s: unknown device, Auto\n", key.c_str(), value.c_str());
        return true;
    }
    const bool isKey = rest.rfind("key_", 0) == 0, isPad = rest.rfind("pad_", 0) == 0;
    if (!isKey && !isPad)
        return false;
    const std::string control = rest.substr(4);
    for (int c = 0; c < B::ControlCount; ++c)
        if (control == B::controlKey(c))
        {
            const int source = isKey ? B::parseKeySource(value.c_str()) : B::parsePadSource(value.c_str());
            if (isPad)
                g_sawPad[key[1] - '1'] = true;
            if (source >= 0)
                (isKey ? p.key : p.pad)[c] = source;
            else
                std::fprintf(stderr, "[settings] %s=%s: unknown, kept the default\n", key.c_str(), value.c_str());
            return true;
        }
    return false;
}

B::Player *g_loadPlayers = nullptr; // during load() only (it runs before this file's dynamic initialisers)

void readFile(Settings &s)
{
    std::ifstream in(g_path);
    std::string line;
    while (std::getline(in, line))
    {
        const auto eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos)
            continue;
        const auto trimmed = [](const std::string &text) // (edited by hand: "vsync = on ")
        {
            const auto first = text.find_first_not_of(" \t\r"), last = text.find_last_not_of(" \t\r");
            return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
        };
        const std::string key = trimmed(line.substr(0, eq)), value = trimmed(line.substr(eq + 1));
        const int number = std::atoi(value.c_str());
        if (key == "language")
            s.language = languageFromText(value);
        else if (key == "aspect")
            s.aspect = aspectFromText(value);
        else if (key == "hud")
            s.hudCorrected = value != "stretched";
        else if (key == "fullscreen")
            s.screen = std::clamp(number, 0, 2);
        else if (key == "resolution")
            s.resolution = nameIndex(kResolutionNames, value);
        else if (key == "antialias")
            s.antiAlias = antiAliasFromText(value);
        else if (key == "hud_filter")
            s.hudFilter = nameIndex(kHudFilterNames, value);
        else if (key == "texture_filter")
            s.textureFilter = nameIndex(kTextureFilterNames, value);
        else if (key == "scale") // before the window-based render resolution (2026-12-07): the size follows the window
            std::fprintf(stderr, "[settings] scale=%s ignored: the picture is drawn at the size of the window (resolution= for less, antialias= for more)\n", value.c_str());
        else if (key == "race_fps")
            s.raceFps = fpsIndex(number);
        else if (key == "smooth_motion")
            s.smoothMotion = number != 0;
        else if (key == "vsync")
            s.vsync = vsyncFromText(value);
        else if (key == "vrr")
            s.vrr = number != 0;
        else if (key == "hud_scale")
            s.hudScale = uiScaleIndex(number);
        else if (key == "menu_scale")
            s.menuScale = uiScaleIndex(number);
        else if (key == "button_prompts")
            s.prompts = promptsFromText(value);
        else if (key == "audio_latency")
            s.lowLatencyAudio = value == "low";
        else if (key == "audio_engine")
            s.nativeAudio = value != "emu";
        else if (key == "iop")
        {
            if (value == "host" || value == "emu")
                s.hostIop = value == "host";
            else
                std::fprintf(stderr, "[settings] iop=%s ignored (host or emu)\n", value.c_str());
        }
        else if (key == "loading_screens")
            s.loadingHold = value != "original";
        else if (key == "tedit_view")
            s.teditWholeView = value != "original";
        else if (key == "split")
            s.split = splitFromText(value);
        else if (key == "online_name")
            s.onlineName = value.empty() ? "Player" : value.substr(0, 12);
        else if (key == "online_address")
            s.onlineAddress = value.substr(0, 40);
        else if (key == "online_people")
            s.onlinePeople = std::clamp(number, 1, 4);
        else if (key == "online_cars")
            s.onlineCars = std::clamp(number, 2, 8);
        else if (key == "online_laps")
            s.onlineLaps = std::clamp(number, 1, 9);
        else if (key == "player_names")
            s.playerNames = number != 0;
        else if (key == "renderer")
        {
            s.renderer = rendererFromText(value);
            g_sawRenderer = true;
        }
        else if (key == "cars_single")
            s.carsSingle = carsFromNumber(number);
        else if (key == "cars_multi")
            s.carsMulti = carsFromNumber(number);
        else if (key == "menu_haptics")
            s.menuHaptics = hapticsFromNumber(number);
        else if (key == "light_bar")
            s.lightBar = number != 0;
        else if (key == "trigger_effects")
            s.triggerEffects = number != 0;
        else if (key == "speaker")
            s.speaker = percent25(number);
        else if (key == "unlock_all") // before the Cheats page (2026-12-06)
            s.cheatCars = s.cheatTracks = s.cheatReversed = s.cheatMirror = number != 0;
        else if (key == "cheat_cars")
            s.cheatCars = number != 0;
        else if (key == "cheat_tracks")
            s.cheatTracks = number != 0;
        else if (key == "cheat_reversed")
            s.cheatReversed = number != 0;
        else if (key == "cheat_mirror")
            s.cheatMirror = number != 0;
        else if (key == "cheat_cups")
            s.cheatCups = number != 0;
        else if (key == "controls_version")
            g_controlsVersion = number;
        else if (g_loadPlayers)
            readControl(key, value, g_loadPlayers);
    }
}

void writeControls(std::ofstream &out)
{
    out << "# Controls (also in Game Options > Controls): per player the device (auto, keyboard, pad1-pad4, keyboard+pad1,\n"
        << "# keyboard+pad2, none; auto: player 1 the keyboard and every gamepad player 2 does not use, player 2 the next\n"
        << "# gamepad; a chosen gamepad that is not connected counts as auto until it is), then each DualShock 2 control's key\n"
        << "# (raylib names: A, F1, space, left_shift, ...) and gamepad input (SDL names: a, b, x, y, dpup, leftshoulder,\n"
        << "# start, back, +righttrigger, -leftx, ...); none unbinds. These are the race controls: outside a race\n"
        << "# every device has a fixed standard mapping. analog_accelerate and analog_brake: the analog throttle\n"
        << "controls_version=" << kControlsVersion << "\n";
    for (int i = 0; i < kControlPlayers; ++i)
    {
        const B::Player p = B::player(i);
        out << "p" << i + 1 << "_device=" << B::deviceKey(p.device) << "\n";
        for (int c = 0; c < B::ControlCount; ++c)
            out << "p" << i + 1 << "_key_" << B::controlKey(c) << "=" << B::sourceKey(p.key[c]) << "\n";
        for (int c = 0; c < B::ControlCount; ++c)
            out << "p" << i + 1 << "_pad_" << B::controlKey(c) << "=" << B::sourceKey(p.pad[c]) << "\n";
    }
}

void writeFile(const Settings &s)
{
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(g_path).parent_path(), ec);
    // Written beside the file and put in its place once whole: a crash or a full disk never leaves half of it.
    const std::string fresh = g_path + ".tmp";
    std::ofstream out(fresh);
    if (!out)
    {
        std::fprintf(stderr, "[settings] cannot write %s\n", g_path.c_str());
        return;
    }
    out << "# RC Revenge Pro enhanced recomp settings (also in Game Options > Display, Graphics and Controls)\n"
        << "# Language of the texts: auto (Windows' language), english, french, german or spanish\n"
        << "language=" << languageName(s.language) << "\n"
        << "aspect=" << kAspectNames[s.aspect] << "\n"
        << "hud=" << (s.hudCorrected ? "corrected" : "stretched") << "\n"
        << "# Screen mode: 0 a window of the resolution's size, 1 borderless (the monitor as it is, the picture scaled),\n"
        << "# 2 exclusive (the monitor set to the resolution)\n"
        << "fullscreen=" << s.screen << "\n"
        << "# Resolution: auto (the picture is drawn at its size in the window), 2160, 1440, 1080, 720 or 480 lines, or ps2\n"
        << "# (the PS2's television picture: 640 x 480)\n"
        << "resolution=" << kResolutionNames[s.resolution] << "\n"
        << "# Anti-aliasing: off, fxaa, 2x or 4x (supersampling)\n"
        << "antialias=" << kAntiAliasNames[s.antiAlias] << "\n"
        << "# Texture filters: hud_filter (text, HUD, menus) original, sharp or nearest; texture_filter (the 3D world)\n"
        << "# original, nearest, aniso2, aniso4, aniso8 or aniso16\n"
        << "hud_filter=" << kHudFilterNames[s.hudFilter] << "\n"
        << "texture_filter=" << kTextureFilterNames[s.textureFilter] << "\n"
        << "race_fps=" << kRaceFps[s.raceFps] << "\n"
        << "smooth_motion=" << (s.smoothMotion ? 1 : 0) << "\n"
        << "vsync=" << kVsyncNames[s.vsync] << "\n"
        << "vrr=" << (s.vrr ? 1 : 0) << "\n"
        << "hud_scale=" << kUiScales[s.hudScale] << "\n"
        << "menu_scale=" << kUiScales[s.menuScale] << "\n"
        << "button_prompts=" << kPromptNames[s.prompts] << "\n"
        << "split=" << kSplitNames[s.split] << "\n"
        << "online_name=" << s.onlineName << "\n"
        << "online_address=" << s.onlineAddress << "\n"
        << "online_people=" << s.onlinePeople << "\n"
        << "online_cars=" << s.onlineCars << "\n"
        << "online_laps=" << s.onlineLaps << "\n"
        << "player_names=" << (s.playerNames ? 1 : 0) << "\n"
        << "# Sound delay: normal or low (5 ms less queued; with audio_engine=emu about 21 ms buffered instead of 43,\n"
        << "# where a stall may cut the sound briefly)\n"
        << "audio_latency=" << (s.lowLatencyAudio ? "low" : "normal") << "\n"
        << "# Sound engine: native (host sound drivers, mixer and SDL3 output; docs/AUDIO.md) or emu (the disc's sound\n"
        << "# modules on the emulated PS2 sound chip, as in 0.3: the fallback). Applies at the next start\n"
        << "audio_engine=" << (s.nativeAudio ? "native" : "emu") << "\n"
        << "# IOP: host (the PS2's I/O processor answered on the PC, no emulator; the default) or emu (its emulator runs\n"
        << "# the disc's modules, as in 0.3: the reference; audio_engine=emu implies it). Applies at the next start\n"
        << "iop=" << (s.hostIop ? "host" : "emu") << "\n"
        << "# Loading screens: 2s (each loading movie shown at least 2 seconds) or original (gone as soon as the load is)\n"
        << "loading_screens=" << (s.loadingHold ? "2s" : "original") << "\n"
        << "tedit_view=" << (s.teditWholeView ? "whole" : "original") << "\n"
        << "# Renderer: vulkan (the native renderer, the default) or opengl (the emulated PS2 graphics chip on OpenGL, the\n"
        << "# fallback). Applies at the next start; when Vulkan cannot start, that run uses OpenGL and this line is kept\n"
        << "renderer=" << kRendererNames[s.renderer] << "\n"
        << "# Cars in a race (Game Setup > Number of Cars, 2 to 8): single player, two players; 0 = the memory card's\n"
        << "cars_single=" << s.carsSingle << "\n"
        << "cars_multi=" << s.carsMulti << "\n"
        << "# Controller effects (also in Controls): menu haptics and the Steam Controller speaker 0-100 in steps\n"
        << "# of 25, light bar (DualSense / DualShock 4) and trigger effects 0 or 1\n"
        << "menu_haptics=" << s.menuHaptics << "\n"
        << "light_bar=" << (s.lightBar ? 1 : 0) << "\n"
        << "trigger_effects=" << (s.triggerEffects ? 1 : 0) << "\n"
        << "speaker=" << s.speaker << "\n"
        << "# Cheats (also in Game Options > Cheats; the game's own, never saved to the memory card) 0 or 1\n"
        << "cheat_cars=" << (s.cheatCars ? 1 : 0) << "\n"
        << "cheat_tracks=" << (s.cheatTracks ? 1 : 0) << "\n"
        << "cheat_reversed=" << (s.cheatReversed ? 1 : 0) << "\n"
        << "cheat_mirror=" << (s.cheatMirror ? 1 : 0) << "\n"
        << "cheat_cups=" << (s.cheatCups ? 1 : 0) << "\n";
    writeControls(out);
    out.close();
    if (out)
        std::filesystem::rename(fresh, g_path, ec);
    if (!out || ec)
    {
        std::fprintf(stderr, "[settings] could not write %s; the file is as it was\n", g_path.c_str());
        std::filesystem::remove(fresh, ec);
    }
}

// The main settings in one line: the log's at start, a crash report's (kept up to date).
void describe(const Settings &s)
{
    char text[sizeof ps2x::crashinfo::g_settings];
    std::snprintf(text, sizeof text, "language %s, aspect %s, hud %s, fullscreen %d, resolution %s, anti-aliasing %s, hud filter %s, texture filter %s, race fps %d, smooth motion %d, vsync %s, vrr %d, hud scale %d%%, menu scale %d%%, prompts %s, split %s, cars %d/%d, menu haptics %d%%, light bar %d, trigger effects %d, speaker %d%%, sound %s, renderer %s",
                 languageName(s.language), kAspectNames[s.aspect], s.hudCorrected ? "corrected" : "stretched", s.screen, kResolutionNames[s.resolution], kAntiAliasNames[s.antiAlias], kHudFilterNames[s.hudFilter], kTextureFilterNames[s.textureFilter], kRaceFps[s.raceFps], s.smoothMotion,
                 kVsyncNames[s.vsync], s.vrr, kUiScales[s.hudScale], kUiScales[s.menuScale], kPromptNames[s.prompts], kSplitNames[s.split], s.carsSingle, s.carsMulti,
                 s.menuHaptics, s.lightBar, s.triggerEffects, s.speaker, s.nativeAudio ? "native" : "emu", kRendererNames[s.renderer]);
    ps2x::crashinfo::set(ps2x::crashinfo::g_settings, text);
}

// The presentation follows the aspect; the window loop takes requests from the game thread.
void applyLive(const Settings &before, const Settings &s, bool first)
{
    if (first || before.aspect != s.aspect)
        ps2_host_display::setAspect(kAspects[s.aspect]);
    if (first || before.resolution != s.resolution)
        ps2_host_display::setRenderLines(kResolutionLines[s.resolution]);
    if (first || before.antiAlias != s.antiAlias)
        ps2_host_display::setAntiAliasing(s.antiAlias);
    if (first || before.hudFilter != s.hudFilter || before.textureFilter != s.textureFilter)
        ps2_host_display::setTextureFilters(s.hudFilter, s.textureFilter);
    if (!first && (before.screen != s.screen || before.resolution != s.resolution))
        ps2_host_display::requestScreenMode(s.screen);
    if (first || before.vsync != s.vsync)
        ps2_host_display::requestSwapInterval(swapInterval(s.vsync));
    if (first || before.vrr != s.vrr)
        ps2_host_display::setVariableRefresh(s.vrr);
    if (first || before.lowLatencyAudio != s.lowLatencyAudio)
        PS2AudioBackend::setLowLatency(s.lowLatencyAudio);
}

// Before the runtime starts: the file, then the environment, then what the runtime reads from the environment.
__attribute__((constructor(101))) void load()
{
    g_path = defaultPath();
    Settings s;
    B::Player players[kControlPlayers] = {B::defaults(0), B::defaults(1), B::defaults(2), B::defaults(3)};
    g_loadPlayers = players;
    readFile(s);
    if (g_controlsVersion < 2)
    {
        // An older file: its devices were the old defaults unless changed; those become Auto (a superset of them).
        const int oldDefault[2] = {B::DeviceKeyboardPad1, B::DevicePad2};
        for (int i = 0; i < 2; ++i)
            if (g_sawDevice[i] && players[i].device == oldDefault[i])
            {
                players[i].device = B::DeviceAuto;
                std::fprintf(stderr, "[settings] player %d device: %s (the old default) is now Auto\n", i + 1, B::deviceKey(oldDefault[i]));
            }
    }
    if (g_controlsVersion < kControlsVersion)
        for (int i = 0; i < kControlPlayers; ++i)
            if (g_sawPad[i])
                migrateThrottle(players[i], i);
    const char *v = nullptr;
    if (envSet("RC_LANGUAGE", v))
        s.language = languageFromText(v);
    if (envSet("RC_ASPECT", v))
        s.aspect = aspectFromText(v);
    else if (envSet("RC_WIDESCREEN", v))
        s.aspect = *v == '0' ? Aspect4x3 : Aspect16x9;
    if (envSet("RC_HUD_ANCHOR", v))
        s.hudCorrected = *v != '0';
    if (envSet("RC_HUD_SCALE", v))
        s.hudScale = uiScaleIndex(std::atoi(v));
    if (envSet("RC_MENU_SCALE", v))
        s.menuScale = uiScaleIndex(std::atoi(v));
    if (envSet("RC_BUTTON_PROMPTS", v))
        s.prompts = promptsFromText(v);
    if (envSet("RC_AUDIO_LATENCY", v))
        s.lowLatencyAudio = std::strcmp(v, "low") == 0;
    if (envSet("RC_AUDIO", v))
        s.nativeAudio = std::strcmp(v, "emu") != 0;
    if (envSet("RC_IOP", v))
    {
        if (std::strcmp(v, "host") == 0 || std::strcmp(v, "emu") == 0)
            s.hostIop = std::strcmp(v, "host") == 0;
        else
            std::fprintf(stderr, "[settings] RC_IOP=%s ignored (host or emu)\n", v);
    }
    if (envSet("RC_LOADING_SCREENS", v))
        s.loadingHold = std::strcmp(v, "original") != 0;
    if (envSet("RC_TEDIT_VIEW", v))
        s.teditWholeView = std::strcmp(v, "original") != 0;
    if (envSet("RC_SPLIT", v))
        s.split = splitFromText(v);
    if (envSet("RC_CARS_SINGLE", v))
        s.carsSingle = carsFromNumber(std::atoi(v));
    if (envSet("RC_CARS_MULTI", v))
        s.carsMulti = carsFromNumber(std::atoi(v));
    if (envSet("RC_MENU_HAPTICS", v))
        s.menuHaptics = hapticsFromNumber(std::atoi(v));
    if (envSet("RC_LIGHT_BAR", v))
        s.lightBar = *v != '0';
    if (envSet("RC_TRIGGER_EFFECTS", v))
        s.triggerEffects = *v != '0';
    if (envSet("RC_SPEAKER", v))
        s.speaker = percent25(std::atoi(v));
    if (envSet("RC_UNLOCK_ALL", v))
        s.cheatCars = s.cheatTracks = s.cheatReversed = s.cheatMirror = *v != '0';
    if (envSet("PS2X_FULLSCREEN", v))
        s.screen = std::clamp(std::atoi(v), 0, 2);
    if (envSet("RC_RESOLUTION", v))
        s.resolution = nameIndex(kResolutionNames, v);
    if (envSet("RC_ANTIALIAS", v))
        s.antiAlias = antiAliasFromText(v);
    if (envSet("RC_HUD_FILTER", v))
        s.hudFilter = nameIndex(kHudFilterNames, v);
    if (envSet("RC_TEXTURE_FILTER", v))
        s.textureFilter = nameIndex(kTextureFilterNames, v);
    if (envSet("PS2X_REFRESH_HZ", v))
        s.raceFps = fpsIndex(std::atoi(v));
    if (envSet("RC_INTERP", v))
        s.smoothMotion = *v != '0';
    if (envSet("PS2X_VSYNC", v))
        s.vsync = vsyncFromText(v);
    if (envSet("PS2X_VRR", v))
        s.vrr = *v != '0';
    // Controls: the file's, then PS2X_PAD1_DEVICE to PS2X_PAD4_DEVICE and PS2X_BIND_<button> (player 1's keyboard).
    for (int i = 0; i < kControlPlayers; ++i)
        if (envSet(("PS2X_PAD" + std::to_string(i + 1) + "_DEVICE").c_str(), v))
        {
            if (const int d = B::parseDevice(v); d >= 0)
                g_loadPlayers[i].device = d;
            else
                std::fprintf(stderr, "[settings] unknown device %s\n", v);
        }
    static const char *const kBind[16] = {"UP", "DOWN", "LEFT", "RIGHT", "CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "L1", "R1", "L2", "R2", "START", "SELECT", "L3", "R3"};
    for (int c = 0; c < 16; ++c)
        if (envSet(("PS2X_BIND_" + std::string(kBind[c])).c_str(), v))
            if (const int source = B::parseKeySource(v); source >= 0)
                g_loadPlayers[0].key[c] = source;
    for (int i = 0; i < kControlPlayers; ++i)
        B::setPlayer(i, g_loadPlayers[i]);
    g_loadPlayers = nullptr;
    // NVIDIA's driver allows G-SYNC/VRR for the window only when told so before the GL context is made (it matters
    // when the NVIDIA GPU drives the screen; with PRIME offload the compositor's GPU does). Set either way: harmless.
    setenv("__GL_GSYNC_ALLOWED", "1", 0);
    setenv("__GL_VRR_ALLOWED", "1", 0);
    g_settings = s;
    // The renderer, for the host's static initializer (platform/vk_host.cpp: RC_RENDERER, then this, then Vulkan).
    ps2_host_platform::g_rendererSetting = g_sawRenderer ? s.renderer : -1;
    // The PS2's unpainted border: cropped from the window's picture, the 3D shrunk to fit inside it (rc_decomp.h).
    ps2_host_display::setOverscanCrop((1.0f - rc::overscanZoom()) * 0.5f);
    // The runtime reads these itself. (PS2X_GS_HW_SCALE, if set, is a fixed render scale instead of the window's: a
    // test override, read by the renderer.)
    if (s.screen)
        setenv("PS2X_FULLSCREEN", std::to_string(s.screen).c_str(), 1);
    else if (s.resolution != ResolutionAuto && !envSet("PS2X_WINDOW_SIZE", v))
        ps2_host_display::requestScreenMode(s.screen); // the window's size
    if (kRaceFps[s.raceFps] > 60)
        setenv("PS2X_REFRESH_HZ", std::to_string(kRaceFps[s.raceFps]).c_str(), 1);
    if (s.aspect != Aspect4x3)
        ps2_host_display::setInitialWindowSize(static_cast<int>(720 * (s.aspect == AspectAuto ? 16.0f / 9.0f : kAspects[s.aspect]) + 0.5f), 720);
    // A test aid: PS2X_WINDOW_SIZE=<width>x<height>, the window's first size.
    if (int w = 0, h = 0; envSet("PS2X_WINDOW_SIZE", v) && std::sscanf(v, "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
        ps2_host_display::setInitialWindowSize(w, h);
    applyLive(s, s, true);
    // A build without the IOP emulator (CMake RC_IOP_EMULATOR=OFF) has neither the emulated IOP nor the emulated
    // sound (it needs the IOP's sound modules): RC_IOP=emu / iop=emu and RC_AUDIO=emu / audio_engine=emu fall back to
    // the host IOP and the native sound for this run, logged.
    if (!ps2x::iop::IopSubsystem::emulatorAvailable())
    {
        if (!s.nativeAudio)
            std::fprintf(stderr, "[settings] sound engine emu unavailable (built without the IOP emulator, "
                                 "RC_IOP_EMULATOR=OFF): using native\n");
        if (!s.hostIop)
            std::fprintf(stderr, "[settings] iop=emu unavailable (built without the IOP emulator, "
                                 "RC_IOP_EMULATOR=OFF): using host\n");
        s.nativeAudio = true;
        s.hostIop = true;
        g_settings.nativeAudio = true;
        g_settings.hostIop = true;
    }
    // The sound engine is chosen once, before the runtime opens its audio (the native path has its own output).
    PS2AudioBackend::setHostOutput(s.nativeAudio);
    std::fprintf(stderr, "[settings] sound engine: %s\n", s.nativeAudio ? "native" : "emu");
    std::fprintf(stderr, "[settings] renderer: %s%s\n", kRendererNames[s.renderer], g_sawRenderer ? "" : " (no renderer= line: the default)");
    describe(s);
    std::fprintf(stderr, "[settings] %s: %s\n", g_path.c_str(), ps2x::crashinfo::g_settings);
}

} // namespace

const Settings &get() { return g_settings; }

void set(const Settings &s)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    const Settings before = g_settings;
    g_settings = s;
    applyLive(before, s, false);
    describe(s);
    if (kRaceFps[s.raceFps] != kRaceFps[before.raceFps])
        ps2_host_display::requestTargetFps(std::max(60, kRaceFps[s.raceFps]));
    if (s.vrr != before.vrr)
        std::fprintf(stderr, "[settings] variable refresh %s\n", s.vrr ? "on" : "off");
    if (s.menuHaptics != before.menuHaptics || s.lightBar != before.lightBar ||
        s.triggerEffects != before.triggerEffects || s.speaker != before.speaker)
        std::fprintf(stderr, "[settings] controller effects: menu haptics %d%%, light bar %d, "
                             "trigger effects %d, speaker %d%%\n",
                     s.menuHaptics, s.lightBar, s.triggerEffects, s.speaker);
    writeFile(s);
}

float aspectRatio()
{
    const int aspect = get().aspect;
    return aspect == AspectAuto ? g_autoAspect.load(std::memory_order_relaxed) : kAspects[aspect];
}
void latchAspect()
{
    if (get().aspect != AspectAuto)
        return;
    const float now = ps2_host_display::autoAspect();
    if (const float before = g_autoAspect.exchange(now, std::memory_order_relaxed); before != now)
        std::fprintf(stderr, "[settings] aspect auto: %.3f:1\n", now);
}
float hscale() { return (4.0f / 3.0f) / aspectRatio(); }
int raceRefreshHz()
{
    int hz = kRaceFps[get().raceFps];
    // VRR: kept a few frames below the screen's top rate, so the screen follows each picture instead of waiting a
    // whole refresh (the usual cap: 141 on a 144 Hz screen).
    const int screen = ps2_host_display::monitorRefreshHz();
    if (get().vrr && screen > 60 && hz > screen - 3)
        hz = screen - 3;
    return hz;
}
const char *filePath() { return g_path.c_str(); }

void saveControls()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    writeFile(g_settings);
}

int language()
{
    if (get().language != LanguageAuto)
        return get().language;
#ifdef _WIN32
    static const int windows = []
    {
        switch (GetUserDefaultUILanguage() & 0x3ff) // the primary language
        {
        case 0x0c: return static_cast<int>(LanguageFrench);
        case 0x07: return static_cast<int>(LanguageGerman);
        case 0x0a: return static_cast<int>(LanguageSpanish);
        default: return static_cast<int>(LanguageEnglish);
        }
    }();
    return windows;
#else
    return LanguageEnglish;
#endif
}

} // namespace rc::settings
