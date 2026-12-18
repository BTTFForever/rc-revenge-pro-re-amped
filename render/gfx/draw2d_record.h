#pragma once

// Native 2D draws inside the 2D packet (HUD_NATIVE_DESIGN.md): what decomp/rc_draw2d.cpp writes and the draw list
// reader (render/gs2d/gif2d_reader.cpp) reads. A GIF tag in PACKED form whose only register is 0xF (NOP), which the GS
// and every GIF walker skip; a magic number in the tag's unused bits 16-45 says what the NLOOP quadwords are:
//   quadword 0               float kx, bx, ky, by: the element's place, x' = kx x + bx, y' = ky y + by
//   then, a vertex:          float x, y (1/16 GS pixels, before the place), uint32 z, rgba (R lowest)
//     and, when textured:    float s, t, q; uint32 0
// The vertices are triangles in threes (with PRIM a line: lines in twos, decomp/src/line.cpp), drawn with the GS
// registers as they stand at that point of the packet. An untextured vertex leaves ST as it was, as the packet's RGBAQ, XYZ2 form does.
// No dependencies, C++17.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace rc::rd::draw2d
{
    constexpr uint64_t kMagic = 0x0D2D4A5ull;            // 29 bits at 17-45; bit 16: textured
    constexpr uint64_t kTagMask = 0x3FFFFFFFull << 16;   // the unused bits
    constexpr uint64_t kPackedOneReg = 0x1000000000000000ull; // NREG 1, PACKED, no PRE, no EOP
    constexpr uint64_t kRegsNop = 0xFull;
    constexpr uint32_t kMaxLoops = 0x7FFFu;

    constexpr uint64_t tagOf(bool textured) { return kPackedOneReg | kMagic << 17 | (textured ? 1ull << 16 : 0u); }
    constexpr bool isTag(uint64_t lo, uint64_t regs)
    {
        // EOP and NLOOP may be anything; PRE, PRIM, FLG and NREG as above.
        return (lo & ~0xFFFFull & ~(1ull << 16)) == tagOf(false) && (regs & 0xFull) == kRegsNop;
    }
    constexpr bool textured(uint64_t lo) { return (lo >> 16) & 1u; }

    // A coordinate in its place: `exact` in 1/16 pixels, `fixed` the 12.4 value the list holds (the nearest). The packet
    // form's vertices are placed with the same function (widescreen::AnchorScope).
    struct Placed
    {
        float exact;
        int32_t fixed;
    };
    inline Placed place(float k, float v, float b)
    {
        const float exact = k * v + b;
        return {exact, std::clamp(static_cast<int32_t>(std::floor(exact + 0.5f)), 0, 0xFFFF)};
    }

    // What `fixed` leaves out, as a sub-pixel code's 15 bits about the middle (SubpixSide::Span::centred): 0x4000 is none.
    inline uint32_t rest15(const Placed &p)
    {
        const float d = std::clamp(p.exact - static_cast<float>(p.fixed), -0.5f, 0.5f);
        return static_cast<uint32_t>(std::clamp(static_cast<int32_t>(std::floor((d + 0.5f) * 32768.0f + 0.5f)), 0, 0x7FFF));
    }
    inline uint32_t codeAlways(const Placed &x, const Placed &y) { return 0x80000000u | rest15(x) << 16 | rest15(y); }
    // A vertex's code; 0 (none) when both coordinates are where the list has them.
    inline uint32_t codeOf(const Placed &x, const Placed &y)
    {
        const uint32_t cx = rest15(x), cy = rest15(y);
        return cx == 0x4000u && cy == 0x4000u ? 0u : 0x80000000u | cx << 16 | cy;
    }
}
