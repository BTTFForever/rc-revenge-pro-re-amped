// The cars in a race (NOTES.md "Car limits"): 2 to 8, also for two players (the PS2's limit there is 6).
//
// The game's own Game Setup page has "Single race Number of Cars" (2-8) and "Multi-player Number of Cars" (2-6, here 2-8).
// The chosen counts are kept in settings.ini (cars_single, cars_multi; RC_CARS_SINGLE, RC_CARS_MULTI for one run). While a
// count has never been set there (0), the memory card's value is used, as on the PS2; the memory card itself only ever gets
// values the PS2 game accepts (at most 8 and 6), so a save stays loadable there. A larger count in an old settings.ini
// counts as 8.
//
// Three of the game's tables live in this extension block of guest RAM instead of where the game had them (the top of the
// gap between the executable and the game's heap, which the runtime's own allocations no longer reach): the race order
// (aiVarG.raceOrder), the cup's car list (mainVarG.cupCarList) and the championship points kept between races
// (mainVarG.champPoints).
#pragma once

#include <cstdint>

namespace rc::cars {

inline constexpr int kMaxCars = 8;
inline constexpr int kPs2Single = 8, kPs2Multi = 6; // the PS2's ranges' tops (what the memory card keeps at most)

// The extension block: [kGuestBase, kGuestEnd) of guest RAM, below the game's heap at 0x500000.
inline constexpr uint32_t kGuestBase = 0x004F8000u, kGuestEnd = 0x00500000u;
inline constexpr uint32_t kRaceOrder = kGuestBase;                       // _sRaceOrder[kMaxCars], 12 bytes each
inline constexpr uint32_t kRaceOrderStride = 12u;
inline constexpr int kCupListSize = kMaxCars + 4;    // the computer's cars are taken from it skipping the players' (two)
inline constexpr uint32_t kCupCarList = kRaceOrder + 12u * kMaxCars;     // eObjectType[kCupListSize]
inline constexpr uint32_t kChampCars = kCupCarList + 4u * kCupListSize;  // eObjectType[kMaxCars] (champPoints.carList)
inline constexpr uint32_t kChampPoints = kChampCars + 4u * kMaxCars;     // uint8[kMaxCars] (champPoints.carPoints)
inline constexpr uint32_t kRaceOrderEntry(int i) { return kRaceOrder + kRaceOrderStride * static_cast<uint32_t>(i); }

// The counts a race starts with (the settings', else the memory card's value).
int singleCount(int cardValue);
int multiCount(int cardValue);

// Game Setup: on entering the page, the two items show the counts and their range reaches kMaxCars; on OK, the values
// chosen are kept (settings.ini) and the memory card's copy gets them clamped to the PS2's ranges.
void entrySettings(uint32_t menuItem);   // an item of the page (AMenuEntrySettingsMVAR), by its selection tag
void chosen(int single, int multi, int32_t &cardSingle, int32_t &cardMulti);

} // namespace rc::cars
