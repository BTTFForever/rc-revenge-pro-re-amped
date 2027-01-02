// Players and views (rc_players.h).
#include "rc_players.h"
#include "rc_online.h"

#include <algorithm>

namespace rc::players {

namespace {

// The extension block (rc_cars.h): its first 0x200 bytes are the car tables'.
constexpr uint32_t kPlayerBytes = 0x38u;
constexpr uint32_t kExtraPlayers = cars::kGuestBase + 0x200u;                                   // sPlayer[6]
constexpr uint32_t kExtraCameras = cars::kGuestBase + 0x400u;                                   // _sCamera[2]
constexpr uint32_t kExtraCopyCams = kExtraCameras + 2u * kCameraBytes;                          // _sCamera[2]
constexpr uint32_t kExtraRainCameras = kExtraCopyCams + 2u * kCameraBytes;                      // vector[2]
constexpr uint32_t kExtraRainMatrices = kExtraRainCameras + 2u * 0x10u;                         // matrix[2]
constexpr uint32_t kExtraGlintSpots = kExtraRainMatrices + 2u * 0x40u;                          // vector[2]
constexpr uint32_t kBlockEnd = kExtraGlintSpots + 2u * 0x10u;

static_assert(cars::kChampPoints + cars::kMaxCars <= kExtraPlayers, "the car tables reach the players'");
static_assert(kExtraPlayers + 6u * kPlayerBytes <= kExtraCameras);
static_assert(kBlockEnd <= kExtraChannels && kExtraChannelsEnd <= cars::kGuestEnd, "the extension block is full");
static_assert((kExtraRainCameras & 15u) == 0 && (kExtraCameras & 15u) == 0, "vectors are read 16 bytes at a time");
static_assert(sizeof(sPlayer) == kPlayerBytes && sizeof(_sCamera) == kCameraBytes);

Extra g_extra[kMaxPlayers - 2];

} // namespace

int humans() { return G(mainVarG).noHuman; }
bool isExtraNo(int32_t number) { return number >= 2 && number < kMaxPlayers && number < humans(); }

uint32_t playerAddr(int player)
{
    return player >= 2 && player < kMaxPlayers ? kExtraPlayers + static_cast<uint32_t>(player - 2) * kPlayerBytes
                                               : sym::playerVarG + 8u + static_cast<uint32_t>(player) * kPlayerBytes;
}
sPlayer &player(int player) { return *static_cast<sPlayer *>(guest_host(playerAddr(player))); }
sPlayer &playerOf(const _sObject &car)
{
    if (isExtra(car.playerType))
        return player(indexOf(car.playerType));
    return *static_cast<sPlayer *>(guest_host(sym::playerVarG + 8u + car.playerNo * kPlayerBytes));
}

uint32_t cameraAddr(int32_t view)
{
    return view == 2 || view == 3 ? kExtraCameras + static_cast<uint32_t>(view - 2) * kCameraBytes
                                  : sym::cameraVarG + static_cast<uint32_t>(view) * kCameraBytes;
}
uint32_t copyCamAddr(int32_t view)
{
    return view == 2 || view == 3 ? kExtraCopyCams + static_cast<uint32_t>(view - 2) * kCameraBytes
                                  : sym::copyCamG + static_cast<uint32_t>(view) * kCameraBytes;
}
int cameraIndex(uint32_t address)
{
    for (int view = 0; view < kMaxViews; ++view)
        if (address == cameraAddr(view))
            return view;
    return -1;
}

int views() { return online::on() ? online::locals() : G(mainVarG).splitScreen == 0 ? 1 : std::clamp(humans(), 2, kMaxViews); }
bool quarters() { return views() > 2; }
int viewOf(int player)
{
    if (online::on())
        return online::viewOf(player);
    // The first two as the game has them: player n's picture is picture n.
    return player < 2 || player < views() ? player : -1;
}

int playerOf(int view) { return online::on() ? online::playerAt(view) : view; }
int pads() { return online::on() ? online::locals() : humans(); }

uint32_t rainCamera(uint32_t view) { return view < 2u ? sym::visFxVarG + 0xdc0u + view * 0x10u : kExtraRainCameras + ((view - 2u) & 1u) * 0x10u; }
uint32_t rainMatrix(uint32_t view) { return view < 2u ? sym::visFxVarG + 0xde0u + view * 0x40u : kExtraRainMatrices + ((view - 2u) & 1u) * 0x40u; }
uint32_t glintSpot(uint32_t view) { return view < 2u ? sym::visFxVarG + 0x26f0u + view * 0x10u : kExtraGlintSpots + ((view - 2u) & 1u) * 0x10u; }

int32_t soundFlags(uint32_t playerType, int32_t base)
{
    if (!isExtra(playerType) && (!online::on() || playerType == kComputer))
        return static_cast<int32_t>(playerType) + base;
    const int view = viewOf(indexOf(playerType));
    return view < 0 ? base + kComputer : base + (view & 1) + (view >= 2 ? kSecondPair : 0);
}

namespace { int g_menuPad[2] = {-1, -1}; }
void setMenuPad(int slot, int player) { g_menuPad[slot & 1] = player >= 2 && player < kMaxPlayers ? player : -1; }
int menuPad(int slot) { return g_menuPad[slot & 1]; }

Seats &seats()
{
    static Seats s;
    return s;
}
Colour colourOf(int player)
{
    static constexpr Colour k[kMaxPlayers] = {{0x40, 0x7f, 0x28}, {0x30, 0x68, 0x7f}, {0x7f, 0x50, 0x10}, {0x68, 0x38, 0x7f},
                                              {0x7f, 0x7f, 0x20}, {0x7f, 0x28, 0x28}, {0x20, 0x7f, 0x70}, {0x7f, 0x7f, 0x7f}};
    return k[player & (kMaxPlayers - 1)];
}

Extra &extra(int player) { return g_extra[std::clamp(player - 2, 0, kMaxPlayers - 3)]; }

uint8_t &startBoost(uint32_t playerType)
{
    if (isExtra(playerType))
        return extra(indexOf(playerType)).startBoost;
    return *static_cast<uint8_t *>(guest_host(guest_addr(&G(mainVarG).startBoostOn[0]) + playerType));
}
void setStartBoosts(uint8_t value)
{
    for (Extra &e : g_extra)
        e.startBoost = value;
}
void clearPlaces()
{
    for (Extra &e : g_extra)
        e.cameIn = 0;
}
bool anExtraWon()
{
    for (int p = 2; p < kMaxPlayers && p < humans(); ++p)
        if (extra(p).cameIn == 1)
            return true;
    return false;
}

} // namespace rc::players
