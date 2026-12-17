// The cars in a race (rc_cars.h, NOTES.md "Car limits").
#include "rc_cars.h"
#include "rc_decomp.h"
#include "rc_settings.h"

#include <algorithm>

namespace rc::cars {

namespace {

static_assert(kChampPoints + kMaxCars <= kGuestEnd, "the extension block is full");

int clampCount(int n, int low) { return std::clamp(n, low, kMaxCars); }

// Game Setup's two items, by their selection tags.
constexpr uint32_t kSingleTag = 0x1000028du, kMultiTag = 0x1000028eu;

} // namespace

int singleCount(int cardValue)
{
    const int s = settings::get().carsSingle;
    return s > 0 ? clampCount(s, 2) : std::min(cardValue, kMaxCars);
}

int multiCount(int cardValue)
{
    const int s = settings::get().carsMulti;
    return s > 0 ? clampCount(s, 2) : std::min(cardValue, kMaxCars);
}

void entrySettings(uint32_t item)
{
    const ptr32<sMenuItemStd> p(item);
    if (!p->pMenuVar)
        return;
    sMenuItemVar &var = *p->pMenuVar;
    const sFrontGameConfig &c = G(frontEndVarG).gameStateData.gameConfig;
    if (p->selectionTag == kSingleTag)
    {
        var.maxValue = kMaxCars;
        var.value = singleCount(c.singleCarCount);
    }
    else if (p->selectionTag == kMultiTag)
    {
        var.maxValue = kMaxCars;
        var.value = multiCount(c.multiCarCount);
    }
}

void chosen(int single, int multi, int32_t &cardSingle, int32_t &cardMulti)
{
    settings::Settings s = settings::get();
    // Kept in settings.ini once a count the memory card cannot hold is chosen (or once one was), so a save keeps the
    // PS2's ranges; until then the memory card's counts stay in charge, as on the PS2.
    const bool keep = s.carsSingle != 0 || s.carsMulti != 0 || single > kPs2Single || multi > kPs2Multi;
    if (keep && (s.carsSingle != single || s.carsMulti != multi))
    {
        s.carsSingle = clampCount(single, 2);
        s.carsMulti = clampCount(multi, 2);
        settings::set(s);
    }
    cardSingle = std::min(single, kPs2Single);
    cardMulti = std::min(multi, kPs2Multi);
}

} // namespace rc::cars
