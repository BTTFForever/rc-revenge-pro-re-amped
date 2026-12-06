// Unlock everything (settings.ini unlock_all, Game Options; RC_UNLOCK_ALL=1): every car and track unlocked through the
// game's own cheats (rc_unlock.cpp).
#pragma once

namespace rc::unlock {

// Once each time the front end starts (FrontEndProcess, after FrontEndInit has built the carousel).
void frontEntry();

// The setting changed in the menu: on unlocks at once; off clears the cheats (locked again at the game's next rebuild
// of what is unlocked).
void changed(bool on);

} // namespace rc::unlock
