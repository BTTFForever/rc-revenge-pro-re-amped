// Online races (MULTIPLAYER_DESIGN.md, section 4): every PC runs the whole race and only the players' inputs travel (rc_net.h).
//
// The tick clock: in an online race the game's time is the count of logic ticks (59.94 Hz), not the PC's clock. Every PC then
// runs the same physics steps and tasks between the same two inputs, whatever it draws in between. A tick runs when the
// inputs of everyone for it are here. A PC that draws slowly runs several ticks between two pictures; one that is ahead of
// the host slows down a little.
//
// Car n is player n's on every PC; which of them play here, and in which picture, only decides what is drawn and heard.
#pragma once

#include "rc_net.h"

#include <cstdint>
#include <string>

namespace rc::online {

// An online game is on: from the race's set-up until the lobby again.
bool on();
int locals();             // people who play on this PC
int playerAt(int view);   // the player of a picture (and pad) here
int viewOf(int player);   // and back, -1 for someone elsewhere
std::string nameOf(int player);

// The race the lobby agreed on: set up in the game's own variables, for the mode loop to start it (toDo 3), then the cars.
void setUpRace();
void setUpCars();
uint32_t seed();
void seedRace(); // the race loop sets its random numbers: the second sequence too, which the original never sets
uint64_t build(); // this program: only the same one runs the same race
// Test aid, without the menus: RC_NET=host or join:<address>, RC_NET_PEOPLE=<n> (the host starts with that many),
// RC_NET_SEATS=<n> (people here), RC_NET_CARS=<n> (cars in all), with RC_BOOT_LEVEL and RC_BOOT_LAPS. Waits for the race.
bool testWanted();
void testLobby();

// The race's time is the tick count: in an online race, or with RC_TICK_CLOCK=1 (a test aid).
bool tickClock();
// The race loop: raceBegin() before its first pass. Each pass of an online race: due() says whether it is a logic pass (with the
// pads read by then); then, when simulates(), extraTicks() more ticks come before this pass's own, each with tick().
void raceBegin();
void raceEnd();
bool due();
bool simulates();
int extraTicks();
float blend();      // how far this pass is from the last tick to the next
void tick();        // takes the tick's inputs and steps the time
bool racing();      // between raceBegin() and raceEnd(), with the tick clock on
uint32_t ticks();   // ticks run so far in this race
int32_t raceTime(); // game ms at this tick (TimerGet of the race's timer)
bool recording();   // RC_TEST_RECORD (a test aid, rc_online.cpp): shots and car hits go to the log too
void check();       // after a tick: the checksum the PCs compare

const net::Drive &drive(int player); // this tick's
bool gone(int player);               // left the race: the computer drives
void skipFlyBy();                    // someone here pressed the button
void quit();                         // leaves the online game
bool over();                         // the game is no more (the host left, the connection is lost): the race ends
// A line for the screen: whom the race waits for, or that two PCs disagree. Empty when there is nothing to say.
std::string message();

// The results' lines: which player each belongs to (the menu item's own marks tell four apart).
void markLine(uint32_t item, int player);
int lineOf(uint32_t item); // -1: nobody's

} // namespace rc::online
