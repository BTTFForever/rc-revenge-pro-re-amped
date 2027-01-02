#pragma once
// RC: a virtual DualShock 2 per player (pad ports 0 and 1), each control bound to a keyboard key and a gamepad
// button or axis. Gamepads come from SDL3's gamepad API (its controller mapping database, hotplug, rumble), next to
// the runtime's raylib window; the keyboard from the window. The game side (rc_settings, rc_enhance_menu) keeps the
// bindings in the settings file and offers them in the game's menus.
//
// Thread use: setPlayer/player/beginCapture/captureResult from any thread (the game's); the window loop samples.

#include <cstdint>
#include <string>

namespace ps2_input_bindings
{
    // The controls of a DualShock 2: its 16 buttons, then each stick direction.
    enum Control : int
    {
        Up, Down, Left, Right, Cross, Circle, Square, Triangle, L1, R1, L2, R2, Start, Select, L3, R3,
        LeftStickLeft, LeftStickRight, LeftStickUp, LeftStickDown, RightStickLeft, RightStickRight, RightStickUp, RightStickDown,
        // Not a DualShock 2 control: the analog throttle (an enhancement). How far each is pressed reaches the game
        // beside the pad (throttle()), which feeds it to its own analog throttle: by default a gamepad's triggers.
        AnalogAccelerate, AnalogBrake,
        ControlCount
    };
    const char *controlName(int control);   // "Cross", "Left stick left"
    const char *controlKey(int control);    // settings key: "cross", "lstick_left"

    // What a player reads. Auto (the default): player 1 the keyboard and every connected gamepad player 2 does not
    // use, player 2 the next connected gamepad (the first gamepad connected after player 1's, kept while it stays
    // connected). A chosen gamepad that is not connected counts as Auto until it is (logged).
    enum Device : int
    {
        DeviceAuto, DeviceKeyboard, DevicePad1, DevicePad2, DevicePad3, DevicePad4, DeviceKeyboardPad1, DeviceKeyboardPad2, DeviceNone,
        DeviceCount
    };
    const char *deviceName(int device);     // "Keyboard + Gamepad 1"
    const char *deviceKey(int device);      // settings value: "keyboard+pad1"
    int parseDevice(const char *text);      // -1 if unknown
    inline bool deviceHasKeyboard(int d) { return d == DeviceKeyboard || d == DeviceKeyboardPad1 || d == DeviceKeyboardPad2; }
    int deviceGamepad(int device);          // the gamepad slot it reads (0-3), or -1

    // An input source: 0 none; kKey | raylib key; kPadButton | SDL_GamepadButton; kPadAxis | axis << 1 | negative;
    // kMouse | mouse button; kAnyShift, kAnyControl.
    constexpr int kKey = 0x10000, kPadButton = 0x20000, kPadAxis = 0x30000, kMouse = 0x40000, kAnyShift = 0x50000, kAnyControl = 0x60000;
    inline bool isKeyboardSource(int s) { return s != 0 && (s & 0xF0000) != kPadButton && (s & 0xF0000) != kPadAxis; }
    std::string sourceName(int source);     // for menus: "F", "Left Shift", "Pad A", "Pad RT", "Pad Left X-"
    std::string sourceKey(int source);      // for the settings file: "F", "left_shift", "a", "+righttrigger", "-leftx"
    int parseKeySource(const char *text);   // -1 if unknown ("none": 0)
    int parsePadSource(const char *text);   // -1 if unknown ("none": 0)

    struct Player
    {
        int device = DeviceAuto;
        int key[ControlCount]{}; // keyboard (or mouse) source per control
        int pad[ControlCount]{}; // gamepad source per control
    };
    Player defaults(int player); // both Auto
    // The fixed mapping every device has outside a race (menus): a gamepad's A, B, X, Y as Cross, Circle, Square,
    // Triangle, the bumpers L1 / R1, the triggers L2 / R2, Start, Back as Select, the stick clicks L3 / R3, the d-pad
    // and both sticks; the keyboard the default keys (player 1's; player 2's for a keyboard player 2 reads). No
    // analog throttle.
    Player standard(int player);
    Player player(int player);
    void setPlayer(int player, const Player &p);

    // Gamepads: how many slots are filled and each one's name (empty if none).
    int gamepadCount();
    std::string gamepadName(int slot);
    bool gamepadPresent(int slot);

    // What a player reads now: its device resolved against the connected gamepads (Auto, or a chosen gamepad that is
    // not connected: fallback). activePad: the gamepad of the set last used (its rumble goes there), else the first.
    struct Active
    {
        bool keyboard = false;
        unsigned pads = 0; // a bit per gamepad slot
        int activePad = -1;
        bool fallback = false;
    };
    Active active(int player);
    std::string activeName(int player); // "Keyboard + Steam Controller", "nothing"

    // Button prompts: the device whose bindings a player's prompts show, the one of the devices it reads (in the menus,
    // for player 1, any device) pressed last; before any press a gamepad if it has one, else the keyboard.
    struct PromptDevice
    {
        bool gamepad = false;
        int slot = -1;
    };
    PromptDevice promptDevice(int player);
    // A gamepad's label for a button: an SDL_GamepadButtonLabel (1 A, 2 B, 3 X, 4 Y, 5 Cross, 6 Circle, 7 Square,
    // 8 Triangle), 0 unknown.
    int gamepadButtonLabel(int slot, int sdlButton);

    // Race controls and menu controls are separate. A player's bindings apply only while that player drives: the
    // game says so each frame of a race in which the player's car is under their control (not paused, not finished);
    // it lapses half a second after the calls stop (a race left by any way). Everywhere else every device has the
    // standard() mapping, and the keyboard and every connected gamepad no player reads also drive player 1's port,
    // so neither a binding nor a device setting can lock the menus or make a driving button confirm in them.
    void setDriving(int player, bool driving);
    bool driving(int player);
    // The race has one human player: while they drive, every gamepad no player chose is theirs (else player 2's Auto one
    // would do nothing).
    void setOnePlayer(bool one);
    // How many people play on this PC (1 to 4). From two on, in the menus after Local too, every player on Auto keeps one device
    // (takeSeats). A pad past that reads nothing.
    void setPlayers(int count);
    // The number of players was just chosen: the device pressed last is player 1's, the others' are given out anew.
    void takeSeats();
    // The menus are this player's alone (0 to 3): what the others press outside driving is not read. -1: everyone's.
    void setMenuOwner(int player);
    std::string seatName(int player); // short, for the menus: "DualSense", "Steam Controller", "Keyboard"
    // Players 3 and 4, whose pads the game does not read through libpad: the logic frame's snapshot, and the motors.
    struct Pad
    {
        bool connected = false;
        uint16_t buttons = 0;  // the PS2 pad's bits, 1 pressed
        int8_t sticks[4] = {}; // left x, y, right x, y; 0 centred
    };
    void pad(int player, Pad &out);
    void setMotors(int player, uint8_t small, uint8_t large);
    // The race should pause, once per event: the gamepad a driving player was using is gone, or the window lost the focus
    // (not while a test plays the pads: PS2X_PAD_*; PS2X_PAUSE_ON_FOCUS=0/1 says so itself).
    bool takePauseRequest();

    // The analog throttle while the player drives: how far AnalogAccelerate and AnalogBrake are pressed, 0..1, past
    // a small dead zone (0 below it). False (and zeros) when neither is, when the player is not driving, during a
    // rebind and while a version 1 pad recording is replayed on the port (it holds the DualShock 2's state only; a
    // version 2 recording replays the throttle it recorded). RC (batch P3): the value the logic frame's snapshot took.
    bool throttle(int player, float *accelerate, float *brake);

    // RC (batch P3): a logic frame begins (the game's InputSnapshot): both pads and their analog throttle are sampled
    // once, together, and every pad and throttle read of the frame answers from that (PADS_CARD_DESIGN.md 2.2).
    void beginLogicFrame();

    // Rebinding: the next newly pressed key (when keyboard is true) or button/axis of gamepad slot pad (-1: none).
    // Escape cancels, Delete or Backspace clears; after timeoutMs it gives up. While a capture runs the game sees
    // released pads. captureResult: 0 still waiting, else one of these with the source in *source.
    enum CaptureResult : int { CaptureWaiting = 0, CaptureKey, CapturePad, CaptureClear, CaptureCancelled, CaptureTimedOut };
    void beginCapture(bool keyboard, int pad, int timeoutMs);
    int captureResult(int *source);
    void cancelCapture();
    // Text from the keyboard, the same way (the game sees released pads): start is what is there already, at most max characters.
    // Enter or a gamepad's button ends it (CaptureKey), Escape puts the old text back (CaptureCancelled). textResult gives the text so far.
    void beginText(const std::string &start, int max);
    int textResult(std::string &text);
}
