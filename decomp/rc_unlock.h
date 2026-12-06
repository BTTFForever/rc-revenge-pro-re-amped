// Cheats (Game Options > Cheats; settings.ini cheat_*; RC_UNLOCK_ALL=1): the game's own cheats as switches
// (rc_unlock.cpp).
#pragma once

namespace rc {
struct rewardTable;
}

namespace rc::unlock {

// At the end of ClearAllSecrets (each time the game rebuilds what is unlocked): what the switches unlock.
void applyRewards(rewardTable &r);

// At the end of SetCupAvailability: every championship shown, when that switch is on.
void applyCups();

// Once each time the front end starts (FrontEndProcess, after FrontEndInit has built the carousel).
void frontEntry();

// A switch changed in the front end's Cheats page: the game's own rebuild, with the switches, at once.
void changed();

} // namespace rc::unlock
