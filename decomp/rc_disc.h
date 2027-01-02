// One program for both discs (ONE_VERSION_DESIGN.md): it is compiled for the USA executable (SLUS_201.53), and the Europe one
// (SLES_500.77), whose data is the same in other places, is put into the USA one's layout as it is loaded.
#pragma once

namespace rc::disc {

inline constexpr const char *kEuropeElf = "SLES_500.77";

// The disc being played is Europe's. What still depends on it: the memory card names (the executable's own) and its level files.
bool europe();

} // namespace rc::disc
