// See rc_disc.h. The table is made by tools/disc_table.py, which also checks that what it gives is the USA executable's data.
#include "rc_disc.h"

#include "game_overrides.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if !RC_VERSION_EU

namespace rc::disc {

namespace {

#include "rc_disc_table.inc"

bool g_europe = false;

// The parts of the ELF file used here: its header (52 bytes; the program headers' place at 0x1c) and one program header
// (32 bytes: type, offset, address, physical address, size in the file, size in memory, flags, alignment).
constexpr uint32_t kHeaderSize = 0x34, kPhoff = 0x1c;
enum { kType, kOffset, kAddress, kPhysical, kFileSize, kMemorySize, kFlags, kAlign, kProgramWords };

std::string toUsaLayout(std::vector<uint8_t> &elf)
{
    const auto word = [&elf](size_t at) { uint32_t v = 0; if (at + 4 <= elf.size()) std::memcpy(&v, elf.data() + at, 4); return v; };
    const size_t program = word(kPhoff);
    if (elf.size() < kHeaderSize || word(program + 4 * kFileSize) != kEuropeFileSize)
        return {}; // the USA one (or not a file of ours: loadELF and the override's name say so)
    const uint32_t from = word(program + 4 * kOffset), base = word(program + 4 * kAddress);
    if (static_cast<uint64_t>(from) + kEuropeFileSize > elf.size())
        return "The Europe executable is cut short.";

    constexpr Segment usa = kUsaSegments[0];
    constexpr uint32_t start = 0x1000; // where the segment begins in the new file
    std::vector<uint8_t> out(start + usa.fileSize, 0);
    std::memcpy(out.data(), elf.data(), kHeaderSize);
    std::memcpy(out.data() + kHeaderSize, elf.data() + program, 4 * kProgramWords);
    const auto put = [&out](size_t at, uint32_t v) { std::memcpy(out.data() + at, &v, 4); };
    put(kPhoff, kHeaderSize);
    put(kHeaderSize + 4 * kOffset, start);
    put(kHeaderSize + 4 * kFileSize, usa.fileSize);
    put(kHeaderSize + 4 * kMemorySize, usa.memorySize);
    for (const Run &run : kRuns)
    {
        if (run.from < base || run.from - base + run.size > kEuropeFileSize || run.to < usa.address || run.to - usa.address + run.size > usa.fileSize)
            return "The Europe executable does not fit its table.";
        std::memcpy(out.data() + start + (run.to - usa.address), elf.data() + from + (run.from - base), run.size);
    }
    for (const Word &w : kWords)
        put(start + (w.at - usa.address), w.value);
    elf = std::move(out);
    g_europe = true;
    std::fprintf(stderr, "[disc] Europe's executable, in the USA one's layout\n");
    return {};
}

static_assert(kUsaEntry == kEuropeEntry && sizeof(kUsaSegments) == sizeof(Segment));
[[maybe_unused]] const bool g_registered = (ps2_game_overrides::setElfTransform(&toUsaLayout), true);

} // namespace

bool europe() { return g_europe; }

} // namespace rc::disc

#else

bool rc::disc::europe() { return true; }

#endif
