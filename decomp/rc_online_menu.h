// The online menus' pages (rc_enhance_menu.cpp) and the front end they run in (src/front_menu.cpp).
#pragma once

#include "rc_players.h"

#include <string>
#include <vector>

namespace rc {

// front_menu.cpp: a race of several people is being set up, this many here; names for the lobby.
void takePlayers(int people);
std::string trackName(int level);
std::string carName(int type);

namespace enhance {
// A line above the online pages: at the left the race or what happened, at the right who is there.
struct PanelLine
{
    players::Colour colour;
    std::string left, right;
};
void onlinePanel(std::vector<PanelLine> &info, std::vector<PanelLine> &people);
uint32_t pageView(uint32_t menu); // the menu whose view a page of ours has: the page itself if it has none
bool onlineCar(int player, int type); // a car chosen on the way to an online race: true after this PC's last player (the lobby is open)
} // namespace enhance

} // namespace rc
