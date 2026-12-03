// Test aid RC_UNLOCK_ALL=1: every car and track unlocked through the game's own cheats (rc_unlock.cpp).
#pragma once

namespace rc::unlock {

// Once each time the front end starts (FrontEndProcess, after FrontEndInit has built the carousel).
void frontEntry();

} // namespace rc::unlock
