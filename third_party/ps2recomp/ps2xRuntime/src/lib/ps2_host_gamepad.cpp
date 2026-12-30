#include "ps2_host_gamepad.h"
#include "ps2_host_platform.h"
#include "runtime/ps2_padfx.h"
#include "runtime/ps2_steamhap.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include <dirent.h>
#include <fstream>
#include <initializer_list>
#include <unistd.h>

#if PS2X_HAS_SDL3
#include <SDL3/SDL.h>
#endif

namespace ps2_host_gamepad
{
#if PS2X_HAS_SDL3
    namespace
    {
        struct Slot
        {
            SDL_Gamepad *pad = nullptr;
            SDL_JoystickID id = 0;
            std::string name;
            SDL_GamepadType type = SDL_GAMEPAD_TYPE_STANDARD; // for the button prompts' labels
            uint8_t small = 0, large = 0; // the motors last sent
            uint64_t rumbleSent = 0;      // SDL_GetTicks of the last send
            bool extra = false;           // the last send had an extra pulse in it (runtime/ps2_padfx.h)
            Uint16 mergedLo = 0, mergedHi = 0; // what the last merged send asked of the two motors
            uint32_t loggedButtons = 0;   // PS2X_GAMEPAD_LOG: the buttons and axes last logged
            int loggedAxes[SDL_GAMEPAD_AXIS_COUNT]{};
            bool lizardOff = false;       // a 2026 Steam Controller whose lizard mode this game turned off
            bool lizardWarned = false;    // its refusal logged once
            uint64_t lizardSent = 0;      // SDL_GetTicks of the last lizard-off reports
            bool led = false;             // it has an RGB LED (DualSense, DualShock 4): the light bar (ps2_padfx.h)
            bool ledOwned = false;        // the game's colour is on it (else the controller's default)
            uint32_t ledSent = 0xffffffffu; // the colour last sent
            uint64_t ledAt = 0;           // ps2_padfx::nowMs of the last send
            uint64_t ledLogAt = 0;        // RC_PADFX_LOG: the last line, and the changes not logged since
            int ledLogSkipped = 0;
            std::string ledLogReason;
            // Trigger effects (ps2_padfx.h): a DualSense's adaptive triggers, or an Xbox pad's impulse triggers.
            bool ds5 = false;             // a DualSense: it takes the 47-byte effect report
            bool impulse = false;         // SDL reports trigger motors (and it is not a DualSense)
            bool trigKnown = false;       // an effect report went to it since it was opened
            ps2_padfx::TriggerEffect trigRight, trigLeft; // what was sent last (or is being pulsed)
            uint64_t trigAt = 0;          // ps2_padfx::nowMs of the last send
            bool impulseOn = false;       // the trigger motors were last told to run
            bool impulsePhase = false;    // a vibration is every other update: which half
        };
        std::array<Slot, kSlots> g_slots;
        std::atomic<uint16_t> g_rumble[kSlots]{}; // requested: small << 8 | large
        std::atomic<uint8_t> g_slotPorts[kSlots]{}; // the game ports each gamepad drives (a bit per port)
        bool g_initialised = false, g_failed = false;
        std::vector<SDL_Joystick *> g_virtual;

        // A virtual pad's rumble (PS2X_RUMBLE_LOG): each value SDL hands it (the game's own and the extra pulses, as
        // applyRumble merged them, and the stop SDL sends by itself when a rumble's duration runs out), with the time,
        // so a pulse's length can be read off the log.
        bool SDLCALL virtualRumble(void *userdata, Uint16 low, Uint16 high)
        {
            static const bool log = std::getenv("PS2X_RUMBLE_LOG") != nullptr;
            if (log)
                std::fprintf(stderr, "[gamepad] virtual pad %d rumble low %u high %u at %llu ms\n",
                             static_cast<int>(reinterpret_cast<intptr_t>(userdata)), low, high,
                             static_cast<unsigned long long>(SDL_GetTicks()));
            return true;
        }

        std::vector<SDL_JoystickID> g_virtualIds;

        // A virtual pad's effect (PS2X_SDL_VIRTUAL_PAD_TYPE=steam: the Steam Controller's feature reports; ps5: the
        // DualSense's 47-byte effect report, of which the trigger effects' first four bytes are shown): logged.
        bool SDLCALL virtualEffect(void *userdata, const void *data, int size)
        {
            const auto *b = static_cast<const uint8_t *>(data);
            if (size == 47)
            {
                std::fprintf(stderr, "[gamepad] virtual pad %d effect (47 bytes): enable %02x %02x, right trigger "
                             "%02x %02x %02x %02x, left trigger %02x %02x %02x %02x\n",
                             static_cast<int>(reinterpret_cast<intptr_t>(userdata)), b[0], b[1], b[10], b[11], b[12],
                             b[13], b[21], b[22], b[23], b[24]);
                return true;
            }
            std::fprintf(stderr, "[gamepad] virtual pad %d effect (%d bytes): %02x %02x %02x %02x %02x %02x\n",
                         static_cast<int>(reinterpret_cast<intptr_t>(userdata)), size, b[0], size > 1 ? b[1] : 0, size > 2 ? b[2] : 0,
                         size > 3 ? b[3] : 0, size > 4 ? b[4] : 0, size > 5 ? b[5] : 0);
            return true;
        }

        // A virtual DualSense's light bar (PS2X_SDL_VIRTUAL_PAD_TYPE=ps5): each colour it receives, logged when it
        // changes (at most ten lines a second, with a count of the changes left out), so the light bar's sequence can
        // be checked without the controller.
        bool SDLCALL virtualLED(void *userdata, Uint8 red, Uint8 green, Uint8 blue)
        {
            static uint32_t last[kSlots + 1];
            static uint64_t loggedAt[kSlots + 1];
            static int skipped[kSlots + 1];
            const int pad = static_cast<int>(reinterpret_cast<intptr_t>(userdata));
            const uint32_t rgb = static_cast<uint32_t>(red) << 16 | static_cast<uint32_t>(green) << 8 | blue;
            if (pad < 0 || pad > kSlots || rgb == last[pad])
                return true;
            last[pad] = rgb;
            const uint64_t now = SDL_GetTicks();
            if (now - loggedAt[pad] < 100)
            {
                ++skipped[pad];
                return true;
            }
            std::fprintf(stderr, "[gamepad] virtual pad %d LED %06x (%d changes not logged before it)\n", pad, rgb,
                         skipped[pad]);
            loggedAt[pad] = now;
            skipped[pad] = 0;
            return true;
        }

        // A virtual Xbox One pad's trigger motors (PS2X_SDL_VIRTUAL_PAD_TYPE=xboxone): each change, logged. SDL reports
        // trigger rumble for a virtual pad that has this callback, as it does for a real pad whose driver has them.
        bool SDLCALL virtualTriggerRumble(void *userdata, Uint16 left, Uint16 right)
        {
            static uint32_t last[kSlots + 1];
            const int pad = static_cast<int>(reinterpret_cast<intptr_t>(userdata));
            const uint32_t both = static_cast<uint32_t>(left) << 16 | right;
            if (pad < 0 || pad > kSlots || both == last[pad])
                return true;
            last[pad] = both;
            std::fprintf(stderr, "[gamepad] virtual pad %d trigger rumble left %u right %u at %llu ms\n", pad, left, right,
                         static_cast<unsigned long long>(SDL_GetTicks()));
            return true;
        }

        // Virtual gamepad i (0-based) attached and opened, in g_virtual[i].
        bool attachOne(int i)
        {
            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
            desc.button_mask = (1u << (SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1)) - 1u;
            desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
            desc.name = "RC virtual gamepad";
            // PS2X_SDL_VIRTUAL_PAD_TYPE=ps4|ps5|xbox|xboxone (test aid): a vendor and product SDL knows, so the pad's
            // type (and its face buttons' labels) are those of a DualShock 4, a DualSense, an Xbox 360 or an Xbox
            // Series controller. The DualSense also has a light bar (SDL reports an RGB LED for a virtual pad with a
            // SetLED), whose colours are logged; the Xbox Series pad has trigger motors, whose levels are logged.
            if (const char *t = std::getenv("PS2X_SDL_VIRTUAL_PAD_TYPE"))
            {
                if (std::strcmp(t, "ps4") == 0)
                {
                    desc.vendor_id = 0x054c;
                    desc.product_id = 0x09cc;
                }
                else if (std::strcmp(t, "ps5") == 0)
                {
                    desc.vendor_id = 0x054c;
                    desc.product_id = 0x0ce6;
                    desc.SetLED = virtualLED;
                }
                else if (std::strcmp(t, "xbox") == 0)
                {
                    desc.vendor_id = 0x045e;
                    desc.product_id = 0x028e;
                }
                else if (std::strcmp(t, "xboxone") == 0)
                {
                    desc.vendor_id = 0x045e;
                    desc.product_id = 0x0b12;
                    desc.RumbleTriggers = virtualTriggerRumble;
                }
                else if (std::strcmp(t, "steam") == 0) // the 2026 Steam Controller over Bluetooth (its lizard-mode reports)
                {
                    desc.vendor_id = 0x28de;
                    desc.product_id = 0x1303;
                }
            }
            desc.userdata = reinterpret_cast<void *>(static_cast<intptr_t>(i + 1));
            desc.Rumble = virtualRumble;
            desc.SendEffect = virtualEffect;
            const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
            SDL_Joystick *joy = id ? SDL_OpenJoystick(id) : nullptr;
            if (!joy)
            {
                std::fprintf(stderr, "[gamepad] virtual gamepad %d: %s\n", i + 1, SDL_GetError());
                return false;
            }
            // Triggers rest at the axis minimum.
            SDL_SetJoystickVirtualAxis(joy, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
            SDL_SetJoystickVirtualAxis(joy, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
            if (static_cast<int>(g_virtual.size()) <= i)
            {
                g_virtual.resize(static_cast<size_t>(i) + 1u, nullptr);
                g_virtualIds.resize(static_cast<size_t>(i) + 1u, 0);
            }
            g_virtual[static_cast<size_t>(i)] = joy;
            g_virtualIds[static_cast<size_t>(i)] = id;
            std::fprintf(stderr, "[gamepad] virtual gamepad %d attached (test aid)\n", i + 1);
            return true;
        }

        void attachVirtual()
        {
            const char *v = std::getenv("PS2X_SDL_VIRTUAL_PADS");
            const int n = v ? std::atoi(v) : 0;
            for (int i = 0; i < n && i < kSlots; ++i)
                attachOne(i);
        }

        bool logging()
        {
            static const bool on = [] { const char *v = std::getenv("PS2X_GAMEPAD_LOG"); return v && *v && *v != '0'; }();
            return on;
        }

        // A Valve controller (Steam Controller, Steam Deck) is read through its hidraw node (SDL's HIDAPI Steam drivers,
        // which also turn its keyboard-and-mouse "lizard mode" off). Without the steam-devices udev rules that node
        // is root's only, and SDL falls back to the kernel's evdev pad (lizard mode stays on): say so once.
        void checkValveHidraw()
        {
#if defined(__linux__)
            DIR *dir = opendir("/sys/class/hidraw");
            if (!dir)
                return;
            while (const dirent *e = readdir(dir))
            {
                if (std::strncmp(e->d_name, "hidraw", 6) != 0)
                    continue;
                std::ifstream uevent(std::string("/sys/class/hidraw/") + e->d_name + "/device/uevent");
                std::string line, id, name;
                while (std::getline(uevent, line))
                {
                    if (line.rfind("HID_ID=", 0) == 0)
                        id = line.substr(7);
                    else if (line.rfind("HID_NAME=", 0) == 0)
                        name = line.substr(9);
                }
                if (id.find(":000028DE:") == std::string::npos)
                    continue;
                const std::string node = std::string("/dev/") + e->d_name;
                const bool ok = access(node.c_str(), R_OK | W_OK) == 0;
                if (logging() || !ok)
                    std::fprintf(stderr, "[gamepad] Valve device %s (%s) at %s: %s\n", name.c_str(), id.c_str(), node.c_str(),
                                 ok ? "readable, SDL's HIDAPI driver can open it"
                                    : "NOT readable by this user: install Steam's udev rules (the steam-devices package, "
                                      "60-steam-input.rules: KERNEL==\"hidraw*\", ATTRS{idVendor}==\"28de\", MODE=\"0660\", TAG+=\"uaccess\") and "
                                      "reconnect it; until then it is read as the kernel's evdev pad and its lizard mode stays on");
            }
            closedir(dir);
#endif
        }

        // Lizard mode: a Valve controller with no game reading it types keys and moves the mouse (A Enter, B Escape,
        // d-pad arrows, right trackpad the mouse) through its own keyboard-and-mouse interface ("Steam Ctrl (BT)" and
        // the like). SDL's driver for the 2015 Steam Controller (wired, dongle, Bluetooth) turns it off when it opens one
        // (ID_CLEAR_DIGITAL_MAPPINGS, trackpads to none) and back on when it closes it. Its driver for the 2026 one
        // (SDL_hidapi_steam_triton.c, 3.4.20 and SDL's main) only sends SETTING_LIZARD_MODE = off every 3 s, and the
        // keys keep coming (seen: 28de:1303 over Bluetooth typed Enter, arrows and Escape all through a session). Linux's
        // hid-steam turns that model's lizard mode off with ID_CLEAR_DIGITAL_MAPPINGS plus SETTING_LIZARD_MODE 0, and on
        // with ID_SET_DEFAULT_DIGITAL_MAPPINGS plus ID_LOAD_DEFAULT_SETTINGS: the same reports go through SDL here
        // (SDL_SendGamepadEffect hands a 64-byte buffer, report id 1, to the controller as a feature report). Off when
        // it is opened and again every 3 s; on when it is closed or the game ends. If the game dies, hid-steam turns it
        // on again when the last program holding its hidraw node lets go. PS2X_STEAM_LIZARD=1 leaves it alone.
        bool isSteamController2026(Uint16 vendor, Uint16 product)
        {
            // 1302 wired, 1303 Bluetooth, 1304 / 1305 its wireless pucks (SDL's controller_list.h, Linux's hid-steam).
            return vendor == 0x28de && product >= 0x1302 && product <= 0x1305;
        }

        bool steamFeature(SDL_Gamepad *pad, std::initializer_list<uint8_t> cmd)
        {
            uint8_t buffer[64] = {1}; // report id 1 (REPORT_ID_FEATURES_CONTROLLER), then type, length, payload
            size_t i = 1;
            for (uint8_t b : cmd)
                buffer[i++] = b;
            return SDL_SendGamepadEffect(pad, buffer, sizeof(buffer));
        }

        // PS2X_PAD_TIMING=1: each lizard-mode send's time, and any gamepad update that takes 2 ms or more (frame drops).
        bool padTiming()
        {
            static const bool on = [] { const char *v = std::getenv("PS2X_PAD_TIMING"); return v && *v == '1'; }();
            return on;
        }

        void steamLizard(Slot &s, int slot, bool on)
        {
            const uint64_t start = SDL_GetTicksNS();
            bool ok;
            if (on)
                ok = steamFeature(s.pad, {0x85, 0}) &  // ID_SET_DEFAULT_DIGITAL_MAPPINGS: Enter, Escape, arrows back
                     steamFeature(s.pad, {0x8e, 0});   // ID_LOAD_DEFAULT_SETTINGS: lizard mode and the mouse back
            else
                ok = steamFeature(s.pad, {0x81, 0}) &          // ID_CLEAR_DIGITAL_MAPPINGS: no keys
                     steamFeature(s.pad, {0x87, 3, 9, 0, 0});  // ID_SET_SETTINGS_VALUES: SETTING_LIZARD_MODE (9) = off
            const double ms = static_cast<double>(SDL_GetTicksNS() - start) / 1e6;
            const bool first = !on && !s.lizardOff;
            if (!ok && (on || !s.lizardWarned))
            {
                std::fprintf(stderr, "[gamepad] slot %d: Steam Controller lizard mode %s: the controller refused the reports (%s)\n", slot + 1,
                             on ? "on" : "off", SDL_GetError());
                s.lizardWarned = true;
            }
            else if (ok && (on || first))
                std::fprintf(stderr, "[gamepad] slot %d: Steam Controller lizard mode %s (%s, 2 feature reports accepted in %.1f ms)\n", slot + 1,
                             on ? "on again" : "off", on ? "its keyboard and mouse back" : "no keys or mouse from it while the game has it",
                             ms);
            if (padTiming())
                std::fprintf(stderr, "[pad-timing] %.3f s: slot %d lizard %s reports %.2f ms\n", static_cast<double>(SDL_GetTicks()) / 1000.0, slot + 1,
                             on ? "on" : "off", ms);
            s.lizardOff = !on && (ok || s.lizardOff);
            s.lizardSent = SDL_GetTicks();
        }

        void steamLizardUpdate(Slot &s, int slot)
        {
            static const bool keep = [] { const char *v = std::getenv("PS2X_STEAM_LIZARD"); return v && *v == '1'; }();
            if (keep || !s.pad || !isSteamController2026(SDL_GetGamepadVendor(s.pad), SDL_GetGamepadProduct(s.pad)))
                return;
            // Sent when the gamepad is opened. Resending every 3 s held the game's thread 4-6 ms each time (two feature
            // reports through the wireless puck, measured 2026-12-08), a visible hitch with variable refresh; SDL's
            // own driver keeps SETTING_LIZARD_MODE off with its 3 s refresh, so the watchdog does not fire while the
            // game has the controller. PS2X_STEAM_LIZARD_REFRESH=<seconds> resends at that interval (as before: 3).
            static const uint64_t refreshMs = []
            {
                const char *v = std::getenv("PS2X_STEAM_LIZARD_REFRESH");
                return v ? static_cast<uint64_t>(std::atof(v) * 1000.0) : 0u;
            }();
            if (s.lizardSent == 0 || (refreshMs != 0 && SDL_GetTicks() - s.lizardSent >= refreshMs))
                steamLizard(s, slot, false);
        }

        // Before a gamepad is closed: lizard mode back on if this game turned it off (and the controller is still there).
        void steamLizardRestore(Slot &s, int slot)
        {
            if (s.lizardOff && SDL_GamepadConnected(s.pad))
                steamLizard(s, slot, true);
            s.lizardOff = false;
        }

        void logGamepad(SDL_Gamepad *pad, int slot)
        {
            if (!logging())
                return;
            SDL_Joystick *joy = SDL_GetGamepadJoystick(pad);
            char guid[64] = {};
            SDL_GUIDToString(SDL_GetJoystickGUID(joy), guid, sizeof(guid));
            const char *path = SDL_GetGamepadPath(pad);
            char *mapping = SDL_GetGamepadMapping(pad);
            Uint16 vendor = SDL_GetGamepadVendor(pad), product = SDL_GetGamepadProduct(pad);
            const char *serial = SDL_GetGamepadSerial(pad);
            // SDL names no driver; the path tells: a hidraw node (or "HID:...") is HIDAPI, /dev/input/event* the kernel's
            // evdev pad, "Virtual" a virtual one.
            const std::string p = path ? path : "";
            const char *driver = p.find("hidraw") != std::string::npos || p.rfind("HID", 0) == 0 ? "HIDAPI"
                                 : p.find("/dev/input/event") != std::string::npos               ? "evdev (kernel)"
                                 : p.empty()                                                     ? "virtual or unknown"
                                                                                                 : "other";
            std::fprintf(stderr, "[gamepad] slot %d: \"%s\" vid %04x pid %04x type %d guid %s path %s driver %s serial %s rumble %d\n  mapping %s\n",
                         slot + 1, SDL_GetGamepadName(pad), vendor, product, static_cast<int>(SDL_GetGamepadType(pad)), guid,
                         path ? path : "-", driver, serial ? serial : "-",
                         SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false) ? 1 : 0,
                         mapping ? mapping : "-");
            SDL_free(mapping);
        }

        void init()
        {
            g_initialised = true;
            // Gamepads only: raylib (GLFW) owns the window, keyboard and mouse. Read whether or not SDL thinks a
            // window of its own is focused (it has none).
            SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
            SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
            // Valve's controllers through SDL's HIDAPI drivers (the 2015 and 2026 Steam Controllers, wired, dongle or
            // Bluetooth, and the Steam Deck): full input and lizard mode off. When Steam runs it creates its own
            // virtual pad for them; SDL leaves that out unless the game was started by Steam.
            SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
            SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1");
            SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, "1");
            checkValveHidraw();
            // Xbox impulse triggers (the motors in an Xbox One / Series pad's triggers) cannot be reached through
            // XInput, which is how SDL reads Xbox pads on Windows by default. Two of SDL's other Windows backends can:
            // Windows.Gaming.Input by itself (Motor Mash's three hints), or RawInput, which keeps XInput for the
            // rumble and pairs the pad with its Windows.Gaming.Input twin for the triggers. Either changes how every
            // Xbox pad is opened (another name and GUID, so another mapping path; Windows.Gaming.Input reads nothing
            // while the window is not focused and has no Guide button), so neither is the default: this is an opt-in
            // for one run, to try with a real pad (NOTES "Controller enhancements, batch 3"). Without it an Xbox pad
            // reports no trigger motors and gets no trigger effect.
            if (const char *x = std::getenv("PS2X_XBOX_TRIGGERS"); x && *x)
            {
                if (std::strcmp(x, "wgi") == 0)
                {
                    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "1");
                    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
                    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
                }
                else if (std::strcmp(x, "rawinput") == 0)
                    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "1");
                std::fprintf(stderr, "[gamepad] PS2X_XBOX_TRIGGERS=%s: Xbox pads through %s (a trial, not the default)\n", x,
                             std::strcmp(x, "wgi") == 0        ? "Windows.Gaming.Input, XInput and RawInput off"
                             : std::strcmp(x, "rawinput") == 0 ? "RawInput, paired with XInput and Windows.Gaming.Input"
                                                               : "the default backend (unknown value: wgi or rawinput)");
            }
            if (const char *db = std::getenv("PS2X_GAMECONTROLLERDB"); db && *db)
                SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG_FILE, db);
            if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
            {
                std::fprintf(stderr, "[gamepad] SDL gamepad support unavailable: %s (keyboard only)\n", SDL_GetError());
                g_failed = true;
                return;
            }
            if (const char *db = std::getenv("PS2X_GAMECONTROLLERDB"); db && *db)
            {
                const int added = SDL_AddGamepadMappingsFromFile(db);
                std::fprintf(stderr, "[gamepad] %d mapping(s) from %s\n", added, db);
            }
            attachVirtual();
            std::fprintf(stderr, "[gamepad] SDL %d.%d.%d gamepads (no window)\n", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION);
        }

        void restoreLight(Slot &s, int slot); // below, with the light bar
        void restoreTriggers(Slot &s, int slot); // below, with the trigger effects
        bool padfxLogging();

        void open(SDL_JoystickID id)
        {
            for (const Slot &s : g_slots)
                if (s.pad && s.id == id)
                    return;
            for (int i = 0; i < kSlots; ++i)
                if (!g_slots[i].pad)
                {
                    SDL_Gamepad *pad = SDL_OpenGamepad(id);
                    if (!pad)
                        return;
                    g_slots[i].pad = pad;
                    g_slots[i].id = id;
                    const char *n = SDL_GetGamepadName(pad);
                    g_slots[i].name = n ? n : "Gamepad";
                    g_slots[i].type = SDL_GetGamepadType(pad);
                    g_slots[i].small = g_slots[i].large = 0;
                    g_slots[i].led =
                        SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_RGB_LED_BOOLEAN, false);
                    // Trigger effects: a DualSense takes the effect report; any other pad whose driver reports
                    // trigger motors (Xbox One / Series, through Windows.Gaming.Input) gets them as motor levels.
                    g_slots[i].ds5 = g_slots[i].type == SDL_GAMEPAD_TYPE_PS5;
                    g_slots[i].impulse = !g_slots[i].ds5 &&
                        SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN, false);
                    SDL_SetGamepadPlayerIndex(pad, i);
                    std::fprintf(stderr, "[gamepad] gamepad %d connected: %s\n", i + 1, g_slots[i].name.c_str());
                    logGamepad(pad, i);
                    if (padfxLogging())
                        std::fprintf(stderr, "[padfx] slot %d: %s; %s\n", i + 1,
                                     g_slots[i].led ? "has a light bar (RGB LED)"
                                                    : "no light bar (SDL reports no RGB LED)",
                                     g_slots[i].ds5       ? "adaptive triggers (DualSense)"
                                     : g_slots[i].impulse ? "impulse triggers (SDL reports trigger motors)"
                                                          : "no trigger effects (not a DualSense, no trigger motors)");
                    return;
                }
        }

        void close(SDL_JoystickID id)
        {
            for (int i = 0; i < kSlots; ++i)
                if (g_slots[i].pad && g_slots[i].id == id)
                {
                    std::fprintf(stderr, "[gamepad] gamepad %d disconnected: %s\n", i + 1, g_slots[i].name.c_str());
                    restoreLight(g_slots[i], i);
                    restoreTriggers(g_slots[i], i);
                    steamLizardRestore(g_slots[i], i);
                    SDL_CloseGamepad(g_slots[i].pad);
                    g_slots[i] = Slot{};
                }
        }

        void applyRumble()
        {
            const uint64_t now = SDL_GetTicks();
            const uint64_t fxNow = ps2_padfx::nowMs();
            static const bool log = std::getenv("PS2X_RUMBLE_LOG") != nullptr;
            for (int i = 0; i < kSlots; ++i)
            {
                Slot &s = g_slots[i];
                if (!s.pad)
                    continue;
                const uint16_t want = g_rumble[i].load(std::memory_order_relaxed);
                const uint8_t small = static_cast<uint8_t>(want >> 8), large = static_cast<uint8_t>(want);
                // The extra pulses (runtime/ps2_padfx.h) of the ports this gamepad plays, the strongest of each motor.
                const uint8_t ports = g_slotPorts[i].load(std::memory_order_relaxed);
                float xLo = 0.0f, xHi = 0.0f;
                uint32_t xLeft = 0;
                const char *xReason = nullptr;
                int xPort = -1;
                for (int p = 0; p < ps2_padfx::kPorts; ++p)
                {
                    float lo = 0.0f, hi = 0.0f;
                    uint32_t left = 0;
                    const char *reason = nullptr;
                    if (!(ports & (1u << p)) || !ps2_padfx::composeRumble(p, fxNow, lo, hi, left, reason))
                        continue;
                    if (xPort < 0 || lo + hi > xLo + xHi)
                    {
                        xReason = reason;
                        xPort = p;
                    }
                    xLo = std::max(xLo, lo);
                    xHi = std::max(xHi, hi);
                    xLeft = std::max(xLeft, left);
                }
                if (xPort >= 0 || s.extra)
                {
                    // Merged: per motor the larger of the game's level and the pulse. While a pulse runs it is sent
                    // when the sum changes and renewed every 500 ms as the game's own is; with the game's motors
                    // still it lasts only what is left of the pulse. The first send after it ends is the game's own
                    // level again (or nothing), and from then on the game's rumble goes out exactly as before.
                    const Uint16 gameLo = static_cast<Uint16>(large * 257u), gameHi = small ? 0xFFFFu : 0u;
                    const Uint16 lo = std::max(gameLo, static_cast<Uint16>(xLo * 65535.0f + 0.5f));
                    const Uint16 hi = std::max(gameHi, static_cast<Uint16>(xHi * 65535.0f + 0.5f));
                    const bool gameOn = small || large;
                    const Uint32 ms = gameOn ? 1000u : xPort >= 0 ? std::max<Uint32>(xLeft, 1u) : 0u;
                    const bool changedSum = lo != s.mergedLo || hi != s.mergedHi || (xPort < 0) != !s.extra;
                    if (!changedSum && ((lo == 0 && hi == 0) || now - s.rumbleSent < 500))
                        continue;
                    s.small = small;
                    s.large = large;
                    s.mergedLo = lo;
                    s.mergedHi = hi;
                    s.rumbleSent = now;
                    s.extra = xPort >= 0;
                    SDL_RumbleGamepad(s.pad, lo, hi, ms);
                    if (log)
                    {
                        if (xPort >= 0)
                            std::fprintf(stderr, "[gamepad] slot %d rumble low %u high %u %u ms: game small %u large %u, "
                                         "extra port %d low %u high %u (%s)\n", i + 1, lo, hi, ms, small, large, xPort + 1,
                                         static_cast<unsigned>(xLo * 65535.0f + 0.5f),
                                         static_cast<unsigned>(xHi * 65535.0f + 0.5f), xReason ? xReason : "");
                        else
                            std::fprintf(stderr, "[gamepad] slot %d rumble low %u high %u %u ms: game small %u large %u, "
                                         "extra ended\n", i + 1, lo, hi, ms, small, large);
                    }
                    continue;
                }
                const bool changed = small != s.small || large != s.large;
                // A rumble lasts the duration given: renewed while on.
                if (!changed && (small == 0 && large == 0 || now - s.rumbleSent < 500))
                    continue;
                s.small = small;
                s.large = large;
                s.rumbleSent = now;
                // DualShock 2: the large motor is the low-frequency one (0-255), the small one high-frequency (on/off).
                SDL_RumbleGamepad(s.pad, static_cast<Uint16>(large * 257u), small ? 0xFFFFu : 0u, small || large ? 1000u : 0u);
            }
        }

        // The controller's own colour, given back when the game stops colouring it: SDL's colour for its player index
        // (the slot, SDL_SetGamepadPlayerIndex in open()), which its PlayStation drivers show until a colour is set and
        // do not restore by themselves once one has been (SDL_hidapi_ps5.c / ps4.c, their player colour table).
        uint32_t defaultLed(int slot)
        {
            static const uint32_t kPlayerColours[] = {0x000040u, 0x400000u, 0x004000u, 0x200020u};
            return kPlayerColours[slot & 3];
        }

        bool padfxLogging()
        {
            static const bool on = [] { const char *v = std::getenv("RC_PADFX_LOG"); return v && *v && *v != '0'; }();
            return on;
        }

        void sendLed(Slot &s, int slot, int port, uint32_t rgb, const char *reason, uint64_t now)
        {
            const bool changed = rgb != s.ledSent;
            const bool ok = SDL_SetGamepadLED(s.pad, static_cast<Uint8>(rgb >> 16), static_cast<Uint8>(rgb >> 8),
                                              static_cast<Uint8>(rgb));
            s.ledSent = rgb;
            s.ledAt = now;
            // RC_PADFX_LOG: each new colour, at most ten lines a second unless the reason changes (a pulse or a fade
            // changes the colour every frame), with the count of the changes left out; keep-alives are not logged.
            if (!padfxLogging() || !changed)
                return;
            if (reason == s.ledLogReason && now - s.ledLogAt < 100)
            {
                ++s.ledLogSkipped;
                return;
            }
            const std::string who = port < 0 ? std::string("-") : std::to_string(port + 1);
            std::fprintf(stderr, "[padfx] port %s slot %d LED %06x (%s)%s%s%s\n", who.c_str(), slot + 1, rgb, reason,
                         s.ledLogSkipped ? " after " : "",
                         s.ledLogSkipped ? std::to_string(s.ledLogSkipped).c_str() : "",
                         s.ledLogSkipped ? " unlogged changes" : "");
            if (!ok)
                std::fprintf(stderr, "[padfx] slot %d: SDL_SetGamepadLED failed: %s\n", slot + 1, SDL_GetError());
            s.ledLogAt = now;
            s.ledLogSkipped = 0;
            s.ledLogReason = reason;
        }

        // The light bar (runtime/ps2_padfx.h): each gamepad with an LED shows the lowest game port it drives that the
        // game colours; sent when the colour changes (at most every 16 ms) and every 2 s to keep it; the controller's
        // own colour back once, when the game stops colouring it (no port, the setting off).
        void applyLight()
        {
            const uint64_t now = ps2_padfx::nowMs();
            for (int i = 0; i < kSlots; ++i)
            {
                Slot &s = g_slots[i];
                if (!s.pad || !s.led)
                    continue;
                const uint8_t ports = g_slotPorts[i].load(std::memory_order_relaxed);
                uint32_t rgb = 0;
                char reason[96] = {};
                int port = -1;
                for (int p = 0; p < ps2_padfx::kPorts && port < 0; ++p)
                    if ((ports & (1u << p)) && ps2_padfx::composeLight(p, now, rgb, reason, sizeof(reason)))
                        port = p;
                if (port < 0)
                {
                    if (s.ledOwned)
                    {
                        sendLed(s, i, -1, defaultLed(i), "the controller's own colour", now);
                        s.ledOwned = false;
                    }
                    continue;
                }
                const bool first = !s.ledOwned;
                if (first || (rgb != s.ledSent && now - s.ledAt >= 16) || now - s.ledAt >= 2000)
                    sendLed(s, i, port, rgb, reason, now);
                s.ledOwned = true;
            }
        }

        // Before a gamepad is closed (still connected): its own colour back.
        void restoreLight(Slot &s, int slot)
        {
            if (s.led && s.ledOwned && SDL_GamepadConnected(s.pad))
                sendLed(s, slot, -1, defaultLed(slot), "the controller's own colour", ps2_padfx::nowMs());
            s.ledOwned = false;
        }

        // ---- Trigger effects (runtime/ps2_padfx.h) ----
        // A DualSense's adaptive triggers: SDL_SendGamepadEffect with SDL's DS5EffectsState_t (47 bytes, all 0 but:
        // byte 0 = 0x04 | 0x08, "the right and the left trigger effect are in this report", so the rumble, the light
        // bar and the rest are left as they are; bytes 10..20 the right trigger's effect, 21..31 the left's).
        void sendDs5Triggers(Slot &s, int slot, int port, const ps2_padfx::Triggers &t, uint64_t now)
        {
            uint8_t fx[47] = {};
            fx[0] = 0x04 | 0x08;
            ps2_padfx::triggerBytes(t.right, fx + 10);
            ps2_padfx::triggerBytes(t.left, fx + 21);
            const bool ok = SDL_SendGamepadEffect(s.pad, fx, sizeof(fx));
            const bool first = !s.trigKnown;
            s.trigRight = t.right;
            s.trigLeft = t.left;
            s.trigKnown = true;
            s.trigAt = now;
            if (!padfxLogging())
                return;
            const std::string who = port < 0 ? std::string("-") : std::to_string(port + 1);
            std::fprintf(stderr, "[padfx] port %s slot %d triggers right %02x %02x %02x %02x left %02x %02x %02x %02x (%s)%s\n",
                         who.c_str(), slot + 1, fx[10], fx[11], fx[12], fx[13], fx[21], fx[22], fx[23], fx[24], t.reason,
                         first ? ", the first since this gamepad was opened" : "");
            if (!ok)
                std::fprintf(stderr, "[padfx] slot %d: SDL_SendGamepadEffect failed: %s\n", slot + 1, SDL_GetError());
        }

        // Each gamepad's triggers follow the lowest game port it drives that has an effect (as the light bar).
        // DualSense: sent when the bytes change (at most every 30 ms while an effect runs; "off" at once), and once
        // after the gamepad is opened, so a reconnected controller gets the current effect back and one left with an
        // effect by a game that died is cleared. With the setting off, or to a gamepad no player drives, nothing is
        // sent unless it got an effect before. Impulse triggers: the same effects as motor levels, every 60 ms while one runs (each send lasts
        // 100 ms; a vibration is every other send), then one stop.
        void applyTriggers()
        {
            const uint64_t now = ps2_padfx::nowMs();
            for (int i = 0; i < kSlots; ++i)
            {
                Slot &s = g_slots[i];
                if (!s.pad || (!s.ds5 && !s.impulse))
                    continue;
                const uint8_t ports = g_slotPorts[i].load(std::memory_order_relaxed);
                ps2_padfx::Triggers t, off;
                int port = -1, offPort = -1; // the port whose effect it is, or whose reason for none
                for (int p = 0; p < ps2_padfx::kPorts && port < 0; ++p)
                    if (ports & (1u << p))
                    {
                        if (ps2_padfx::composeTriggers(p, t))
                            port = p;
                        else if (offPort < 0)
                        {
                            off.reason = t.reason; // why that port's are off (paused, the menus, in the air ...)
                            offPort = p;
                        }
                    }
                const bool none = port < 0;
                if (none)
                {
                    t = off;
                    port = offPort;
                    if (!ps2_padfx::triggersEnabled())
                        t.reason = "off: the Trigger effects setting";
                    else if (offPort < 0)
                        t.reason = "off: no player on this gamepad";
                    else if (!*t.reason)
                        t.reason = "off";
                }
                const bool changed = !(t.right == s.trigRight) || !(t.left == s.trigLeft);
                if (s.ds5)
                {
                    // A DualSense no player drives (ports == 0) is not touched until one does.
                    if (!s.trigKnown ? ps2_padfx::triggersEnabled() && ports != 0
                                     : changed && (none || now - s.trigAt >= 30))
                        sendDs5Triggers(s, i, port, t, now);
                    continue;
                }
                if (none && !s.impulseOn)
                    continue;
                if (!none && !changed && now - s.trigAt < 60)
                    continue;
                s.impulsePhase = !s.impulsePhase;
                const float left = none ? 0.0f : ps2_padfx::triggerImpulse(t.left, s.impulsePhase);
                const float right = none ? 0.0f : ps2_padfx::triggerImpulse(t.right, s.impulsePhase);
                const bool ok = SDL_RumbleGamepadTriggers(s.pad, static_cast<Uint16>(left * 65535.0f + 0.5f),
                                                          static_cast<Uint16>(right * 65535.0f + 0.5f), none ? 0u : 100u);
                if (padfxLogging() && (changed || none))
                {
                    const std::string who = port < 0 ? std::string("-") : std::to_string(port + 1);
                    const auto level = [](const ps2_padfx::TriggerEffect &e) { return ps2_padfx::triggerImpulse(e, true); };
                    std::fprintf(stderr, "[padfx] port %s slot %d impulse triggers right %.2f%s left %.2f%s (%s)%s%s\n",
                                 who.c_str(), i + 1, level(t.right),
                                 t.right.mode == ps2_padfx::kTriggerVibrate ? " pulsed" : "", level(t.left),
                                 t.left.mode == ps2_padfx::kTriggerVibrate ? " pulsed" : "", t.reason,
                                 ok ? "" : ": SDL_RumbleGamepadTriggers failed: ", ok ? "" : SDL_GetError());
                }
                s.trigRight = t.right;
                s.trigLeft = t.left;
                s.trigAt = now;
                s.impulseOn = !none;
            }
        }

        // Before a gamepad is closed (still connected): its triggers free again. A DualSense keeps the last effect
        // until it is told otherwise, also after the game has gone.
        void restoreTriggers(Slot &s, int slot)
        {
            if (!SDL_GamepadConnected(s.pad))
                return;
            const ps2_padfx::TriggerEffect off;
            if (s.ds5 && s.trigKnown && (!(s.trigRight == off) || !(s.trigLeft == off)))
            {
                ps2_padfx::Triggers t;
                t.reason = "off: the gamepad is closed";
                sendDs5Triggers(s, slot, -1, t, ps2_padfx::nowMs());
            }
            if (s.impulse && s.impulseOn)
            {
                SDL_RumbleGamepadTriggers(s.pad, 0, 0, 0);
                if (padfxLogging())
                    std::fprintf(stderr, "[padfx] port - slot %d impulse triggers right 0.00 left 0.00 (off: the gamepad "
                                 "is closed)\n", slot + 1);
                s.impulseOn = false;
            }
        }
    } // namespace

    void update()
    {
        if (!g_initialised)
            init();
        if (g_failed)
            return;
        const uint64_t timingStart = SDL_GetTicksNS();
        struct TimingEnd
        {
            uint64_t start;
            ~TimingEnd()
            {
                const double ms = static_cast<double>(SDL_GetTicksNS() - start) / 1e6;
                if (ms >= 2.0 && padTiming())
                    std::fprintf(stderr, "[pad-timing] %.3f s: gamepad update %.2f ms\n", static_cast<double>(SDL_GetTicks()) / 1000.0, ms);
            }
        } timingEnd{timingStart};
        // With a host platform (RC_RENDERER=vk) its window loop pumps SDL's events; here (raylib's window) this does.
        if (!ps2_host_platform::hooks())
        {
            SDL_Event event;
            while (SDL_PollEvent(&event))
                ;
        }
        else
            SDL_UpdateGamepads();
        if (logging())
        {
            // Every joystick SDL sees (a pad seen twice, as HIDAPI and as the kernel's evdev twin, would show here).
            static int lastCount = -1;
            int jn = 0;
            SDL_JoystickID *js = SDL_GetJoysticks(&jn);
            if (jn != lastCount)
            {
                lastCount = jn;
                std::fprintf(stderr, "[gamepad] SDL joysticks: %d\n", jn);
                for (int k = 0; k < jn; ++k)
                    std::fprintf(stderr, "[gamepad]   id %u \"%s\" path %s vid %04x pid %04x gamepad %d\n", js[k], SDL_GetJoystickNameForID(js[k]),
                                 SDL_GetJoystickPathForID(js[k]) ? SDL_GetJoystickPathForID(js[k]) : "-", SDL_GetJoystickVendorForID(js[k]),
                                 SDL_GetJoystickProductForID(js[k]), SDL_IsGamepad(js[k]) ? 1 : 0);
            }
            SDL_free(js);
        }
        // Hotplug, from the list of gamepads (events may go to the other loop).
        int n = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&n);
        for (int i = 0; i < kSlots; ++i)
            if (g_slots[i].pad)
            {
                bool still = false;
                for (int k = 0; k < n; ++k)
                    still = still || ids[k] == g_slots[i].id;
                if (!still || !SDL_GamepadConnected(g_slots[i].pad))
                    close(g_slots[i].id);
            }
        for (int k = 0; k < n; ++k)
            open(ids[k]);
        SDL_free(ids);
        for (int i = 0; i < kSlots; ++i)
            steamLizardUpdate(g_slots[i], i);
        if (logging())
            for (int i = 0; i < kSlots; ++i)
                if (Slot &sl = g_slots[i]; sl.pad)
                {
                    // Input changes (buttons pressed or released, axes past a quarter of their travel), to check a pad.
                    uint32_t buttons = 0;
                    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; ++b)
                        buttons |= SDL_GetGamepadButton(sl.pad, static_cast<SDL_GamepadButton>(b)) ? 1u << b : 0u;
                    bool axesChanged = false;
                    int axes[SDL_GAMEPAD_AXIS_COUNT];
                    for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a)
                    {
                        axes[a] = SDL_GetGamepadAxis(sl.pad, static_cast<SDL_GamepadAxis>(a)) / 8192; // quarters
                        axesChanged = axesChanged || axes[a] != sl.loggedAxes[a];
                    }
                    if (buttons != sl.loggedButtons || axesChanged)
                    {
                        std::string pressed;
                        for (int b = 0; b < 32; ++b)
                            if (buttons & (1u << b))
                                pressed += std::string(" ") + (buttonKey(b) ? buttonKey(b) : "?");
                        std::fprintf(stderr, "[gamepad] slot %d input:%s axes lx %d ly %d rx %d ry %d lt %d rt %d (quarters)\n", i + 1,
                                     pressed.empty() ? " none" : pressed.c_str(), axes[0], axes[1], axes[2], axes[3], axes[4], axes[5]);
                        sl.loggedButtons = buttons;
                        std::memcpy(sl.loggedAxes, axes, sizeof(axes));
                    }
                }
        applyRumble();
        applyLight();
        applyTriggers();
        // The Steam Controller speaker (runtime/ps2_steamhap.h): which slots hold one, and the ports each plays.
        for (int i = 0; i < kSlots; ++i)
        {
            const Slot &s = g_slots[i];
            const bool steam = s.pad && isSteamController2026(SDL_GetGamepadVendor(s.pad), SDL_GetGamepadProduct(s.pad));
            ps2_steamhap::setSlot(i, steam, steam ? SDL_GetGamepadProduct(s.pad) : 0, steam ? SDL_GetGamepadPath(s.pad) : nullptr,
                                  g_slotPorts[i].load(std::memory_order_relaxed));
        }
    }

    void shutdown()
    {
        ps2_steamhap::shutdown(); // the pads out of audio mode while the controller is still open
        if (!g_initialised || g_failed)
            return;
        for (int i = 0; i < kSlots; ++i)
            if (g_slots[i].pad)
            {
                restoreLight(g_slots[i], i);
                restoreTriggers(g_slots[i], i);
                steamLizardRestore(g_slots[i], i);
                SDL_CloseGamepad(g_slots[i].pad); // SDL's 2015 Steam Controller driver restores its lizard mode here
                g_slots[i] = Slot{};
            }
    }

    bool present(int slot) { return slot >= 0 && slot < kSlots && g_slots[slot].pad; }
    bool button(int slot, int b) { return present(slot) && SDL_GetGamepadButton(g_slots[slot].pad, static_cast<SDL_GamepadButton>(b)); }
    float axis(int slot, int a)
    {
        if (!present(slot))
            return 0.0f;
        const Sint16 v = SDL_GetGamepadAxis(g_slots[slot].pad, static_cast<SDL_GamepadAxis>(a));
        return v < 0 ? v / 32768.0f : v / 32767.0f;
    }
    int count()
    {
        int n = 0;
        for (const Slot &s : g_slots)
            n += s.pad ? 1 : 0;
        return n;
    }
    uint32_t joystickId(int slot) { return present(slot) ? g_slots[slot].id : 0u; }
    std::string name(int slot) { return present(slot) ? g_slots[slot].name : std::string(); }

    std::string buttonLabel(int b)
    {
        SDL_GamepadType type = SDL_GAMEPAD_TYPE_STANDARD;
        for (const Slot &s : g_slots)
            if (s.pad)
            {
                type = SDL_GetGamepadType(s.pad);
                break;
            }
        switch (SDL_GetGamepadButtonLabelForType(type, static_cast<SDL_GamepadButton>(b)))
        {
        case SDL_GAMEPAD_BUTTON_LABEL_A: return "A";
        case SDL_GAMEPAD_BUTTON_LABEL_B: return "B";
        case SDL_GAMEPAD_BUTTON_LABEL_X: return "X";
        case SDL_GAMEPAD_BUTTON_LABEL_Y: return "Y";
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return "Cross";
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return "Circle";
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return "Square";
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return "Triangle";
        default: break;
        }
        switch (b)
        {
        case SDL_GAMEPAD_BUTTON_BACK: return "Back";
        case SDL_GAMEPAD_BUTTON_GUIDE: return "Guide";
        case SDL_GAMEPAD_BUTTON_START: return "Start";
        case SDL_GAMEPAD_BUTTON_LEFT_STICK: return "LS";
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return "RS";
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return "LB";
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return "RB";
        case SDL_GAMEPAD_BUTTON_DPAD_UP: return "Up";
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return "Down";
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return "Left";
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return "Right";
        default: break;
        }
        const char *k = buttonKey(b);
        return k ? k : "?";
    }
    int buttonLabelOf(int slot, int b)
    {
        if (!present(slot))
            return 0;
        return static_cast<int>(SDL_GetGamepadButtonLabelForType(g_slots[slot].type, static_cast<SDL_GamepadButton>(b)));
    }
    int type(int slot) { return present(slot) ? static_cast<int>(g_slots[slot].type) : 0; }
    const char *buttonKey(int b) { return SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(b)); }
    const char *axisKey(int a) { return SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(a)); }
    int buttonFromKey(const char *key) { return SDL_GetGamepadButtonFromString(key); }
    int axisFromKey(const char *key) { return SDL_GetGamepadAxisFromString(key); }

    void setRumble(int slot, uint8_t small, uint8_t large)
    {
        if (slot >= 0 && slot < kSlots)
            g_rumble[slot].store(static_cast<uint16_t>((small ? 1u : 0u) << 8 | large), std::memory_order_relaxed);
    }

    void setSlotPorts(int slot, uint8_t ports)
    {
        if (slot >= 0 && slot < kSlots)
            g_slotPorts[slot].store(ports, std::memory_order_relaxed);
    }

    bool virtualSet(int index, const char *control, bool down)
    {
        if (index < 0 || index >= static_cast<int>(g_virtual.size()) || !control)
            return false;
        // "unplug" and "plug" (on the press): the virtual gamepad disconnected and connected again.
        if (std::strcmp(control, "unplug") == 0 || std::strcmp(control, "plug") == 0)
        {
            if (!down)
                return true;
            SDL_Joystick *&joy = g_virtual[static_cast<size_t>(index)];
            if (control[0] == 'u' && joy)
            {
                SDL_CloseJoystick(joy);
                SDL_DetachVirtualJoystick(g_virtualIds[static_cast<size_t>(index)]);
                joy = nullptr;
                std::fprintf(stderr, "[gamepad] virtual gamepad %d detached (test aid)\n", index + 1);
                return true;
            }
            return control[0] == 'p' && !joy ? attachOne(index) : true;
        }
        SDL_Joystick *joy = g_virtual[static_cast<size_t>(index)];
        if (!joy)
            return false;
        if (control[0] == '+' || control[0] == '-')
        {
            // "+righttrigger:35": 35% of the way (an analog trigger part pulled, a stick part pushed); no number: all.
            std::string name(control + 1);
            int percent = 100;
            if (const size_t colon = name.find(':'); colon != std::string::npos)
            {
                percent = std::clamp(std::atoi(name.c_str() + colon + 1), 0, 100);
                name.resize(colon);
            }
            const int a = axisFromKey(name.c_str());
            if (a < 0)
                return false;
            const bool trigger = a == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || a == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
            int value = trigger ? -32768 : 0;
            if (down && trigger)
                value = -32768 + percent * 65535 / 100;
            else if (down)
                value = (control[0] == '+' ? 32767 : -32768) * percent / 100;
            return SDL_SetJoystickVirtualAxis(joy, a, static_cast<Sint16>(value));
        }
        const int b = buttonFromKey(control);
        return b >= 0 && SDL_SetJoystickVirtualButton(joy, b, down);
    }
#else
    void update() {}
    void shutdown() {}
    bool present(int) { return false; }
    bool button(int, int) { return false; }
    float axis(int, int) { return 0.0f; }
    int count() { return 0; }
    uint32_t joystickId(int) { return 0u; }
    std::string name(int) { return {}; }
    std::string buttonLabel(int) { return "?"; }
    int buttonLabelOf(int, int) { return 0; }
    int type(int) { return 0; }
    const char *buttonKey(int) { return nullptr; }
    const char *axisKey(int) { return nullptr; }
    int buttonFromKey(const char *) { return -1; }
    int axisFromKey(const char *) { return -1; }
    void setRumble(int, uint8_t, uint8_t) {}
    void setSlotPorts(int, uint8_t) {}
    bool virtualSet(int, const char *, bool) { return false; }
#endif
}
