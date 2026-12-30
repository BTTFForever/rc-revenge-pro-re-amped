#include "xr_pad.h"

#include "runtime/ps2_input_bindings.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rc::xrpad
{
    namespace
    {
        enum Input
        {
            LeftStick, RightStick, LeftTrigger, RightTrigger, LeftGrip, RightGrip, // vectors, then amounts
            South, East, West, North, Start, Back, LeftClick, RightClick,          // buttons
            kInputs
        };
        struct Name
        {
            const char *name, *text;
            XrActionType type;
        };
        constexpr Name kNames[kInputs] = {
            {"left_stick", "Left stick", XR_ACTION_TYPE_VECTOR2F_INPUT},   {"right_stick", "Right stick", XR_ACTION_TYPE_VECTOR2F_INPUT},
            {"left_trigger", "Left trigger", XR_ACTION_TYPE_FLOAT_INPUT},  {"right_trigger", "Right trigger", XR_ACTION_TYPE_FLOAT_INPUT},
            {"left_grip", "Left grip", XR_ACTION_TYPE_FLOAT_INPUT},        {"right_grip", "Right grip", XR_ACTION_TYPE_FLOAT_INPUT},
            {"button_a", "A button", XR_ACTION_TYPE_BOOLEAN_INPUT},        {"button_b", "B button", XR_ACTION_TYPE_BOOLEAN_INPUT},
            {"button_x", "X button", XR_ACTION_TYPE_BOOLEAN_INPUT},        {"button_y", "Y button", XR_ACTION_TYPE_BOOLEAN_INPUT},
            {"start", "Start", XR_ACTION_TYPE_BOOLEAN_INPUT},              {"back", "Back", XR_ACTION_TYPE_BOOLEAN_INPUT},
            {"left_click", "Left stick click", XR_ACTION_TYPE_BOOLEAN_INPUT}, {"right_click", "Right stick click", XR_ACTION_TYPE_BOOLEAN_INPUT},
        };
        struct Binding
        {
            Input input;
            const char *path; // after /user/hand/
        };
        const std::vector<Binding> kTouch = {
            {LeftStick, "left/input/thumbstick"}, {RightStick, "right/input/thumbstick"}, {LeftTrigger, "left/input/trigger/value"},
            {RightTrigger, "right/input/trigger/value"}, {LeftGrip, "left/input/squeeze/value"}, {RightGrip, "right/input/squeeze/value"},
            {South, "right/input/a/click"}, {East, "right/input/b/click"}, {West, "left/input/x/click"}, {North, "left/input/y/click"},
            {Start, "left/input/menu/click"}, {LeftClick, "left/input/thumbstick/click"}, {RightClick, "right/input/thumbstick/click"}};
        const std::vector<Binding> kIndex = {
            {LeftStick, "left/input/thumbstick"}, {RightStick, "right/input/thumbstick"}, {LeftTrigger, "left/input/trigger/value"},
            {RightTrigger, "right/input/trigger/value"}, {LeftGrip, "left/input/squeeze/force"}, {RightGrip, "right/input/squeeze/force"},
            {South, "right/input/a/click"}, {East, "right/input/b/click"}, {West, "left/input/a/click"}, {North, "left/input/b/click"},
            {Start, "left/input/trackpad/force"}, {Back, "right/input/trackpad/force"}, {LeftClick, "left/input/thumbstick/click"},
            {RightClick, "right/input/thumbstick/click"}};
        const std::vector<Binding> kMotion = { // Windows Mixed Reality: no A, B, X, Y
            {LeftStick, "left/input/thumbstick"}, {RightStick, "right/input/thumbstick"}, {LeftTrigger, "left/input/trigger/value"},
            {RightTrigger, "right/input/trigger/value"}, {LeftGrip, "left/input/squeeze/click"}, {RightGrip, "right/input/squeeze/click"},
            {South, "right/input/trackpad/click"}, {North, "left/input/trackpad/click"}, {Start, "left/input/menu/click"}, {East, "right/input/menu/click"},
            {LeftClick, "left/input/thumbstick/click"}, {RightClick, "right/input/thumbstick/click"}};
        const std::vector<Binding> kVive = {
            {LeftStick, "left/input/trackpad"}, {RightStick, "right/input/trackpad"}, {LeftTrigger, "left/input/trigger/value"},
            {RightTrigger, "right/input/trigger/value"}, {LeftGrip, "left/input/squeeze/click"}, {RightGrip, "right/input/squeeze/click"},
            {South, "right/input/trackpad/click"}, {North, "left/input/trackpad/click"}, {Start, "left/input/menu/click"}, {East, "right/input/menu/click"}};
        const std::vector<Binding> kSimple = {
            {South, "right/input/select/click"}, {North, "left/input/select/click"}, {Start, "left/input/menu/click"}, {East, "right/input/menu/click"}};

        struct State
        {
            XrInstance instance = XR_NULL_HANDLE;
            XrSession session = XR_NULL_HANDLE;
            XrActionSet set = XR_NULL_HANDLE;
            XrAction input[kInputs]{};
            XrAction shake = XR_NULL_HANDLE;
            XrPath hand[2]{};
            XrPath profile = XR_NULL_PATH;

            SDL_Joystick *pad = nullptr;
            SDL_JoystickID id = 0;
            uint64_t held = 0;    // when the player last held one (SDL ticks)
            uint64_t pressed = 0; // since when both sticks are pressed in; 1: asked already
            float strength = 0.0f; // the shake sent last
            uint64_t shaken = 0;
        };
        State g;
        std::atomic<uint32_t> g_rumble{0u}; // low << 16 | high

        bool ok(XrResult r, const char *what)
        {
            if (XR_SUCCEEDED(r))
                return true;
            static int told = 0;
            if (told < 10)
            {
                ++told;
                std::fprintf(stderr, "[xr] controllers, %s: %d\n", what, static_cast<int>(r));
            }
            return false;
        }

        XrPath path(const char *text)
        {
            XrPath p = XR_NULL_PATH;
            ok(xrStringToPath(g.instance, text, &p), text);
            return p;
        }

        bool SDLCALL rumble(void *, Uint16 low, Uint16 high)
        {
            g_rumble.store(static_cast<uint32_t>(low) << 16 | high, std::memory_order_relaxed);
            return true;
        }

        void attach()
        {
            SDL_VirtualJoystickDesc d;
            SDL_INIT_INTERFACE(&d);
            d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            d.naxes = SDL_GAMEPAD_AXIS_COUNT;
            d.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
            d.button_mask = (1u << d.nbuttons) - 1u;
            d.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
            d.name = "VR controllers";
            d.Rumble = rumble;
            g.id = SDL_AttachVirtualJoystick(&d);
            g.pad = g.id ? SDL_OpenJoystick(g.id) : nullptr;
            if (!g.pad)
            {
                std::fprintf(stderr, "[xr] the controllers' gamepad: %s\n", SDL_GetError());
                return;
            }
            SDL_SetJoystickVirtualAxis(g.pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768); // at rest
            SDL_SetJoystickVirtualAxis(g.pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
            ps2_input_bindings::setHeadsetGamepad(g.id);
            std::fprintf(stderr, "[xr] the controllers are a gamepad now\n");
        }

        void detach()
        {
            if (!g.pad)
                return;
            SDL_CloseJoystick(g.pad);
            SDL_DetachVirtualJoystick(g.id);
            g.pad = nullptr;
            g.id = 0;
            ps2_input_bindings::setHeadsetGamepad(0);
            std::fprintf(stderr, "[xr] the controllers are put away\n");
        }

        void shake()
        {
            // The game's two motors: the large one is the low number, the small one the high, a lighter buzz. Both hands feel both.
            const uint32_t r = g_rumble.load(std::memory_order_relaxed);
            const float want = std::min(1.0f, std::max(static_cast<float>(r >> 16), 0.6f * static_cast<float>(r & 0xffffu)) / 65535.0f);
            const uint64_t now = SDL_GetTicks();
            if (want == g.strength && (want == 0.0f || now - g.shaken < 60u))
                return;
            for (const XrPath hand : g.hand)
            {
                XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
                info.action = g.shake;
                info.subactionPath = hand;
                if (want == 0.0f)
                {
                    xrStopHapticFeedback(g.session, &info);
                    continue;
                }
                XrHapticVibration v{XR_TYPE_HAPTIC_VIBRATION};
                v.amplitude = want;
                v.duration = 120000000; // ns; sent again before it ends
                v.frequency = XR_FREQUENCY_UNSPECIFIED;
                xrApplyHapticFeedback(g.session, &info, reinterpret_cast<const XrHapticBaseHeader *>(&v));
            }
            g.strength = want;
            g.shaken = now;
        }
    }

    bool create(XrInstance instance, XrSession session)
    {
        g = State{};
        g.instance = instance;
        g.session = session;
        const auto failed = []
        {
            std::fprintf(stderr, "[xr] the headset's controllers cannot be read: any other gamepad works\n");
            destroy();
            return false;
        };
        g.hand[0] = path("/user/hand/left");
        g.hand[1] = path("/user/hand/right");
        XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};
        std::strcpy(si.actionSetName, "gamepad");
        std::strcpy(si.localizedActionSetName, "Gamepad");
        if (!ok(xrCreateActionSet(instance, &si, &g.set), "xrCreateActionSet"))
            return failed();
        const auto make = [](const char *name, const char *text, XrActionType type, bool hands, XrAction &out)
        {
            XrActionCreateInfo ai{XR_TYPE_ACTION_CREATE_INFO};
            std::snprintf(ai.actionName, sizeof ai.actionName, "%s", name);
            std::snprintf(ai.localizedActionName, sizeof ai.localizedActionName, "%s", text);
            ai.actionType = type;
            ai.countSubactionPaths = hands ? 2u : 0u;
            ai.subactionPaths = hands ? g.hand : nullptr;
            return ok(xrCreateAction(g.set, &ai, &out), "xrCreateAction");
        };
        for (int i = 0; i < kInputs; ++i)
            if (!make(kNames[i].name, kNames[i].text, kNames[i].type, false, g.input[i]))
                return failed();
        if (!make("shake", "Vibration", XR_ACTION_TYPE_VIBRATION_OUTPUT, true, g.shake))
            return failed();
        const auto suggest = [](const char *profile, const std::vector<Binding> &list)
        {
            std::vector<XrActionSuggestedBinding> b;
            for (const Binding &one : list)
                b.push_back({g.input[one.input], path((std::string("/user/hand/") + one.path).c_str())});
            b.push_back({g.shake, path("/user/hand/left/output/haptic")});
            b.push_back({g.shake, path("/user/hand/right/output/haptic")});
            XrInteractionProfileSuggestedBinding s{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            s.interactionProfile = path((std::string("/interaction_profiles/") + profile).c_str());
            s.suggestedBindings = b.data();
            s.countSuggestedBindings = static_cast<uint32_t>(b.size());
            return ok(xrSuggestInteractionProfileBindings(g.instance, &s), profile);
        };
        const int known = suggest("oculus/touch_controller", kTouch) + suggest("valve/index_controller", kIndex) + suggest("microsoft/motion_controller", kMotion) +
                          suggest("htc/vive_controller", kVive) + suggest("khr/simple_controller", kSimple);
        XrSessionActionSetsAttachInfo at{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        at.countActionSets = 1u;
        at.actionSets = &g.set;
        if (!known || !ok(xrAttachSessionActionSets(session, &at), "xrAttachSessionActionSets"))
            return failed();
        return true;
    }

    bool update(bool focused)
    {
        if (!g.set)
            return false;
        if (!focused) // the headset's own menu is up: everything let go
        {
            if (g.pad)
            {
                for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a)
                    SDL_SetJoystickVirtualAxis(g.pad, a, a >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? -32768 : 0);
                for (int b = 0; b <= SDL_GAMEPAD_BUTTON_DPAD_RIGHT; ++b)
                    SDL_SetJoystickVirtualButton(g.pad, b, false);
            }
            g.held = SDL_GetTicks();
            g.pressed = 0;
            g.strength = 0.0f;
            return false;
        }
        const XrActiveActionSet active{g.set, XR_NULL_PATH};
        XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
        sync.countActiveActionSets = 1u;
        sync.activeActionSets = &active;
        if (!ok(xrSyncActions(g.session, &sync), "xrSyncActions"))
            return false;

        bool any = false, button[kInputs]{};
        float amount[kInputs]{};
        XrVector2f stick[2]{};
        for (int i = 0; i < kInputs; ++i)
        {
            XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
            get.action = g.input[i];
            if (kNames[i].type == XR_ACTION_TYPE_VECTOR2F_INPUT)
            {
                XrActionStateVector2f s{XR_TYPE_ACTION_STATE_VECTOR2F};
                if (XR_SUCCEEDED(xrGetActionStateVector2f(g.session, &get, &s)) && s.isActive)
                    any = true, stick[i] = s.currentState;
            }
            else if (kNames[i].type == XR_ACTION_TYPE_FLOAT_INPUT)
            {
                XrActionStateFloat s{XR_TYPE_ACTION_STATE_FLOAT};
                if (XR_SUCCEEDED(xrGetActionStateFloat(g.session, &get, &s)) && s.isActive)
                    any = true, amount[i] = s.currentState;
            }
            else
            {
                XrActionStateBoolean s{XR_TYPE_ACTION_STATE_BOOLEAN};
                if (XR_SUCCEEDED(xrGetActionStateBoolean(g.session, &get, &s)) && s.isActive)
                    any = true, button[i] = s.currentState == XR_TRUE;
            }
        }
        const uint64_t now = SDL_GetTicks();
        if (any)
        {
            g.held = now;
            XrInteractionProfileState ps{XR_TYPE_INTERACTION_PROFILE_STATE};
            if (XR_SUCCEEDED(xrGetCurrentInteractionProfile(g.session, g.hand[1], &ps)) && ps.interactionProfile && ps.interactionProfile != g.profile)
            {
                g.profile = ps.interactionProfile;
                char text[XR_MAX_PATH_LENGTH] = "?";
                uint32_t n = 0u;
                xrPathToString(g.instance, g.profile, sizeof text, &n, text);
                std::fprintf(stderr, "[xr] controllers: %s\n", text);
            }
            if (!g.pad)
                attach();
        }
        else if (g.pad && now - g.held > 3000u) // laid down: another gamepad is in use, or the race pauses
            detach();
        if (!g.pad)
            return false;

        const auto axis = [](float v) { return static_cast<Sint16>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f)); };
        const auto pull = [](float v) { return static_cast<Sint16>(std::lround(std::clamp(v, 0.0f, 1.0f) * 65535.0f - 32768.0f)); };
        // Outside driving the left stick is the d-pad below and not a stick as well: while a d-pad direction is held the game's
        // menus take a pushed stick for a new push every frame (AMenuNewProcessInputSub), and race through their items.
        const bool menus = !ps2_input_bindings::driving(0);
        SDL_SetJoystickVirtualAxis(g.pad, SDL_GAMEPAD_AXIS_LEFTX, menus ? Sint16{0} : axis(stick[0].x));
        SDL_SetJoystickVirtualAxis(g.pad, SDL_GAMEPAD_AXIS_LEFTY, menus ? Sint16{0} : axis(-stick[0].y)); // SDL: down is positive
        SDL_SetJoystickVirtualAxis(g.pad, SDL_GAMEPAD_AXIS_RIGHTX, axis(stick[1].x));
        SDL_SetJoystickVirtualAxis(g.pad, SDL_GAMEPAD_AXIS_RIGHTY, axis(-stick[1].y));
        SDL_SetJoystickVirtualAxis(g.pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, pull(amount[LeftTrigger]));
        SDL_SetJoystickVirtualAxis(g.pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, pull(amount[RightTrigger]));
        const auto press = [](SDL_GamepadButton b, bool down) { SDL_SetJoystickVirtualButton(g.pad, b, down); };
        // A grip is held all the time a little: a press is past the middle, let go below a third.
        const auto grip = [&](SDL_GamepadButton b, float v) { press(b, v > (SDL_GetJoystickButton(g.pad, b) ? 0.35f : 0.6f)); };
        press(SDL_GAMEPAD_BUTTON_SOUTH, button[South]);
        press(SDL_GAMEPAD_BUTTON_EAST, button[East]);
        press(SDL_GAMEPAD_BUTTON_WEST, button[West]);
        press(SDL_GAMEPAD_BUTTON_NORTH, button[North]);
        press(SDL_GAMEPAD_BUTTON_START, button[Start]);
        press(SDL_GAMEPAD_BUTTON_BACK, button[Back]);
        press(SDL_GAMEPAD_BUTTON_LEFT_STICK, button[LeftClick]);
        press(SDL_GAMEPAD_BUTTON_RIGHT_STICK, button[RightClick]);
        grip(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, amount[LeftGrip]);
        grip(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, amount[RightGrip]);
        // These controllers have no d-pad: outside driving either stick is one, one direction at a time, past the middle and
        // let go below a third.
        const XrVector2f &s = std::hypot(stick[0].x, stick[0].y) >= std::hypot(stick[1].x, stick[1].y) ? stick[0] : stick[1];
        const bool sideways = std::fabs(s.x) > std::fabs(s.y);
        const auto towards = [&](SDL_GamepadButton b, bool axisHeld, float v) { press(b, menus && axisHeld && v > (SDL_GetJoystickButton(g.pad, b) ? 0.35f : 0.6f)); };
        towards(SDL_GAMEPAD_BUTTON_DPAD_UP, !sideways, s.y);
        towards(SDL_GAMEPAD_BUTTON_DPAD_DOWN, !sideways, -s.y);
        towards(SDL_GAMEPAD_BUTTON_DPAD_LEFT, sideways, -s.x);
        towards(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, sideways, s.x);
        shake();

        if (!button[LeftClick] || !button[RightClick])
            g.pressed = 0;
        else if (g.pressed == 0)
            g.pressed = std::max<uint64_t>(now, 2u);
        else if (g.pressed != 1 && now - g.pressed >= 1000u)
        {
            g.pressed = 1;
            return true;
        }
        return false;
    }

    // Before the session is destroyed.
    void destroy()
    {
        detach();
        if (g.set)
            xrDestroyActionSet(g.set); // and its actions
        g = State{};
    }
}
