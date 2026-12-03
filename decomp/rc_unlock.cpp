// Test aid: RC_UNLOCK_ALL=1 unlocks every car and every track (all modes, mirror mode) through the game's own cheats,
// so tests on fresh memory cards can reach them (the car colour survey for the light bar, CONTROLLER_FX_DESIGN.md).
//
// The game's way: each cheat has a key-data block (sCheatKeyData: cheatData1G every car, cheatData2G every track and
// mirror mode). When its key sequence is entered CheckCheatKeys sets activated and SetCheatResults applies it; for
// these two activated stays set, and ClearAllSecrets (from SetRewards, which a memory card load and every cup or time
// trial result run) applies them again after locking everything, so the unlock survives a card load. Here activated is
// set as if the keys had been entered, SetCheatResults applies each, and CarouselSetAvailability shows the cars.
//
// Nothing of it reaches the memory card: a save writes frontEndVarG.gameStateData (cups won, time trial records), not
// mainVarG.rewards, which is rebuilt from those at every load. Without the variable this does nothing.
#include "rc_decomp.h"
#include "rc_unlock.h"

#include <cstdio>
#include <cstdlib>

namespace rc::unlock {

void frontEntry()
{
    static const bool on = [] { const char *v = std::getenv("RC_UNLOCK_ALL"); return v && *v && *v != '0'; }();
    if (!on)
        return;
    for (const uint32_t block : {sym::cheatData1G, sym::cheatData2G})
    {
        ptr32<sCheatKeyData> cheat(block);
        cheat->activated = 1;
        guest_call<void>(sym::SetCheatResults, cheat);
    }
    guest_call<void>(sym::CarouselSetAvailability);
    static bool logged = false;
    if (!logged)
        std::fprintf(stderr, "[unlock] RC_UNLOCK_ALL: every car and track unlocked (the game's cheats 1 and 2)\n");
    logged = true;
}

} // namespace rc::unlock
