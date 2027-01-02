// Players and views (MULTIPLAYER_DESIGN.md): the game's pairs of everything, widened.
//
// A player (0 to 7) is a person's car: pad, keys, sticks, rumble, start boost, place. A view (0 to 3) is a picture on
// this PC: a camera and what the effects keep per picture. Players 1 and 2, and views 1 and 2, stay in the game's own
// tables, byte for byte as before; the rest are here: what the game's code needs an address for in the extension block
// (rc_cars.h), the other state in our own memory.
//
// _sObject.playerType says whose car it is: 0 and 1 for players 1 and 2, 2 for the computer, as in the original; players
// 3 to 8 are 0x12 to 0x17. Ask isHuman(), not "< 2", and get sound flags from soundFlags(), not by adding the type.
#pragma once

#include "rc_cars.h"
#include "rc_decomp.h"

namespace rc::players {

inline constexpr int kMaxPlayers = 8, kMaxViews = 4;
inline constexpr uint8_t kComputer = 2;

constexpr bool isExtra(uint32_t playerType) { return playerType - 0x12u < 6u; } // players 3 to 8
constexpr bool isHuman(uint32_t playerType) { return playerType < 2u || isExtra(playerType); }
constexpr int indexOf(uint32_t playerType) { return static_cast<int>(isExtra(playerType) ? playerType - 0x10u : playerType); } // a person's
constexpr uint8_t typeOf(int player) { return static_cast<uint8_t>(player < 2 ? player : 0x10 + player); }

int humans();                  // mainVarG.noHuman
bool isExtraNo(int32_t number); // a player number (playerNo, a weapon's owner) of players 3 to 8 in this race

// A player's inputs and keys: playerVarG.player[], then the block.
uint32_t playerAddr(int player);
sPlayer &player(int player);
sPlayer &playerOf(const _sObject &car); // by the car; a computer car's is where the original looks, by its number

// Cameras: cameraVarG.camera[], then the block. cameraIndex: which one an address is, -1 if none.
inline constexpr uint32_t kCameraBytes = 0x5b8u;
uint32_t cameraAddr(int32_t view);
uint32_t copyCamAddr(int32_t view); // copyCamG[], the follow camera kept during the start's fly-by
int cameraIndex(uint32_t address);

int views();                                                              // the pictures of this race: 1, or 2 to 4 in split screen
inline int viewCount(int32_t split) { return split == 0 ? 1 : views(); } // for the loops the original runs to splitScreen
inline int cameraSlots() { const int n = views(); return n < 2 ? 2 : n; } // for the state kept for both cameras, split or not
bool quarters(); // three or four pictures, each a quarter of the screen (rc_split.h)
int viewOf(int player);                                                   // the view that follows a player, -1 if none here
// A person who plays on this PC: for a sound without a position and the music, which everybody in front of this PC hears.
inline bool isHere(uint32_t playerType) { return isHuman(playerType) && viewOf(indexOf(playerType)) >= 0; }
// The player a view follows, whose pad is the one of the view's number. Not the same number in an online race (rc_online.h), where
// the players are everybody's and the views and pads this PC's.
int playerOf(int view);
int pads(); // how many people play on this PC

// What the rain and the glints keep per view (visFxVarG's two, then the block): the camera, its matrix, the last spot.
uint32_t rainCamera(uint32_t view);
uint32_t rainMatrix(uint32_t view);
uint32_t glintSpot(uint32_t view);

// RevSfxPlay3D's flags for a car's sound: the original adds the playerType to them, which makes bit 0 the listening
// camera. Players 3 and up name their view with bit 0 and kSecondPair; without a view they sound as the computer's cars.
inline constexpr int32_t kSecondPair = 0x400;
int32_t soundFlags(uint32_t playerType, int32_t base);
constexpr int soundCamera(int32_t flags) { return (flags & 1) + ((flags & kSecondPair) != 0 ? 2 : 0); }

// Players 3 to 8: what the game keeps in pairs for the first two.
struct Extra
{
    uint8_t active[16]{}, held[16]{}; // inputVarG.activeBuffer, inactiveBuffer
    int8_t sticks[4]{};               // analog1A to 1D
    uint8_t vibrationFlag = 0;
    sMotors shock{}, motors{};        // userShockVals, motors
    int32_t vibLeft = 0, vibRight = 0, vibCount = 0, noVibCount = 0;
    uint8_t startBoost = 0;
    uint16_t cameIn = 0;
};
Extra &extra(int player); // 2 to 7

// The menus read pads 1 and 2 only. While player 3 or 4 has a menu (the pause they called, their car choice), their pad stands
// in for one of those (slot 0 or 1); -1 gives it back.
void setMenuPad(int slot, int player);
int menuPad(int slot);

// Who is who when several people play on this PC: on in the menus after the number of players is chosen, until the race.
struct Seats
{
    bool on = false;
    int choosing = -1;         // the player whose car menu is open
    uint8_t car[kMaxViews]{};  // the cars chosen so far (the open menu's included), 0 none
};
Seats &seats();
// "P1" and the player's colour (0 to 0x7f a channel), and what they play with.
struct Colour { uint8_t r, g, b; };
Colour colourOf(int player);

// The polygon channels of views 3 and 4 (rdr.cpp: two each, as the first two views have), in the extension block.
inline constexpr uint32_t kExtraChannels = cars::kGuestBase + 0x2000u, kExtraChannelsEnd = kExtraChannels + 0x1000u;

// Keys 0 to 31 are pads 1 and 2's; a player p from the third on has 16 * p on.
constexpr bool isExtraKey(uint32_t key) { return key - 32u < 96u; }
uint8_t &startBoost(uint32_t playerType);
void setStartBoosts(uint8_t value); // the extra players' (the game sets its own two)
void clearPlaces();                 // the extra players' places
bool anExtraWon();

} // namespace rc::players
