// Cheats (Game Options > Cheats; settings.ini cheat_*; RC_UNLOCK_ALL=1 turns on the first four for a run): the game's own
// cheats as switches, so a player can unlock what they want and keep the rest to earn, or start from scratch.
//
// The game has five cheats, each a key sequence entered on the title screen (sCheatKeyData cheatData1G..5G,
// CheckCheatKeys / SetCheatResults in front_rewards.cpp): 1 every car; 2 every track in every direction and mirror mode;
// 3 one more cup won (adds to the cups won, which the memory card saves); 4 the next language; 5 every time trial's
// target set to 9:59.9 (and the best times rewritten). Only 1 to 3 are listened for (FrontEndProcess); 4 and 5 are in the
// data but never checked. Offered here: cheat 1 (Every vehicle), cheat 2 split into Every track, Reversed tracks and
// Mirror mode, and cheat 3 as Every championship (all eight cups to choose) without touching the cups won. Not offered:
// 4 (the language is the system's; cycling it is not a cheat) and 5 (it rewrites the saved best times).
//
// How: the game rebuilds what is unlocked from the memory card's progress in SetRewards, which first locks everything
// in ClearAllSecrets; ClearAllSecrets ends with applyRewards(), which adds what the switches give. The cup menu's items
// are shown by SetCupAvailability up to the cups won; applyCups() shows the rest. A change in the menu runs
// SetCupAvailability(0) (the game's own rebuild, as its cheat 3 does), so a switch turned off locks again at once.
// Nothing reaches the memory card: a save writes frontEndVarG.gameStateData (cups won, time trial records), and none
// of it is changed here. The title-screen cheats still work as before, on top.
#include "rc_decomp.h"
#include "rc_settings.h"
#include "rc_unlock.h"
#include "src/front.h"

#include <cstdio>

namespace rc::unlock {

namespace {

bool anyOn(const settings::Settings &s)
{
    return s.cheatCars || s.cheatTracks || s.cheatReversed || s.cheatMirror || s.cheatCups;
}

void log(const settings::Settings &s)
{
    std::fprintf(stderr, "[cheats] every vehicle %d, every track %d, reversed tracks %d, mirror mode %d, every "
                         "championship %d\n",
                 s.cheatCars, s.cheatTracks, s.cheatReversed, s.cheatMirror, s.cheatCups);
}

} // namespace

void applyRewards(rewardTable &r)
{
    const settings::Settings &s = settings::get();
    if (s.cheatCars)
    {
        // As the game's SetAllCarsAvailable (cheat 1); the carousel is told by the caller.
        r.carRocket = r.carUFO = r.carConcept2000 = r.carJungleRanger = r.carYella = 1;
        r.carSarge = r.carSkullduggery = r.carArmoured = r.carDumper = r.carMoonrover = 1;
    }
    // A track's bits: 1 normal, 2 reversed, 4 mirrored, 8 mirrored and reversed (SetRewards).
    uint8 bits = 0;
    if (s.cheatTracks)
        bits |= 1u;
    if (s.cheatReversed)
        bits |= 2u;
    if (s.cheatMirror)
        bits |= 4u | 8u;
    for (uint8 &level : r.lvlAvailability)
        level = static_cast<uint8>(level | bits);
    if (s.cheatMirror)
        r.mirrorMode = 1;
}

void applyCups()
{
    if (!settings::get().cheatCups)
        return;
    // The cup menu (as SetCupAvailability finds it): its first item always shown, the next seven hidden (flags 0x60)
    // until won.
    ptr32<sMenuItemStd> p = front::groupWithTag(8u, 0x1000020bu)->pSourceHeader->pMenuStart;
    for (int i = 0; i < 7 && p && (p = p->pNext); ++i)
        p->flags = static_cast<uint16>(p->flags & 0xff9fu);
}

void frontEntry()
{
    const settings::Settings &s = settings::get();
    if (!anyOn(s))
        return;
    // The rewards were rebuilt (ClearAllSecrets, with the switches) at the start and at every card load; the carousel
    // and the cup menu are the front end's, built again with it.
    guest_call<void>(sym::CarouselSetAvailability);
    applyCups();
    static bool logged = false;
    if (!logged)
        log(s);
    logged = true;
}

void changed()
{
    // The game's own rebuild from the progress (the cups won), which ends in applyRewards; then the cups and cars shown.
    SetCupAvailability(0);
    applyCups();
    guest_call<void>(sym::CarouselSetAvailability);
    log(settings::get());
}

} // namespace rc::unlock
