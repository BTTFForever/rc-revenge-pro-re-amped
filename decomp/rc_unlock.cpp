// Unlock everything (settings.ini unlock_all, Game Options > Unlock everything; RC_UNLOCK_ALL=1 for tests): every car
// and every track (all modes, mirror mode) through the game's own cheats. It began as a test aid so tests on fresh
// memory cards could reach every car (the car colour survey for the light bar, CONTROLLER_FX_DESIGN.md).
//
// The game's way: each cheat has a key-data block (sCheatKeyData: cheatData1G every car, cheatData2G every track and
// mirror mode). When its key sequence is entered CheckCheatKeys sets activated and SetCheatResults applies it; for
// these two activated stays set, and ClearAllSecrets (from SetRewards, which a memory card load and every cup or time
// trial result run) applies them again after locking everything, so the unlock survives a card load. Here activated is
// set as if the keys had been entered, SetCheatResults applies each, and CarouselSetAvailability shows the cars.
//
// Switched off, activated is cleared: the cars and tracks stay open until the game next rebuilds what is unlocked from
// the card's progress (a memory card load, a cup or time trial result, or the next start), as the game itself would
// after its cheats. Nothing of it reaches the memory card: a save writes frontEndVarG.gameStateData (cups won, time
// trial records), not mainVarG.rewards, which is rebuilt from those at every load.
#include "rc_decomp.h"
#include "rc_settings.h"
#include "rc_unlock.h"

#include <cstdio>

namespace rc::unlock {

namespace {

void setCheats(bool on)
{
    for (const uint32_t block : {sym::cheatData1G, sym::cheatData2G})
    {
        ptr32<sCheatKeyData> cheat(block);
        cheat->activated = on ? 1 : 0;
        if (on)
            guest_call<void>(sym::SetCheatResults, cheat);
    }
    if (on)
        guest_call<void>(sym::CarouselSetAvailability);
}

} // namespace

void frontEntry()
{
    if (!settings::get().unlockAll)
        return;
    setCheats(true);
    static bool logged = false;
    if (!logged)
        std::fprintf(stderr, "[unlock] every car and track unlocked (the game's cheats 1 and 2)\n");
    logged = true;
}

void changed(bool on)
{
    setCheats(on);
    std::fprintf(stderr, on ? "[unlock] every car and track unlocked (the game's cheats 1 and 2)\n"
                            : "[unlock] unlock everything off: locked again from the memory card's progress at its next "
                              "load, a cup or time trial result, or the next start\n");
}

} // namespace rc::unlock
