// The Env program's fast path (RENDERER_P2_DESIGN.md 4.2; renderer plan P2 step 9 batch 4): EnvRdr_VUShapeProg entries 0
// and 0x78 (the shiny pass of cars and other reflective models, and its second-pass entry with the constants still in
// the registers). The track program's path with the colours converted first (the colour registers hold a colour in the
// integer part and a normal in the fraction); under the environment map (constant 10.z) the corner pass of
// environmentCorners in SSE (its two reciprocalLengths a corner scalar, as the reference) and one tinted colour a
// block. An env-mapped run writes VF26-VF28 for every triangle it reads, drawn or not, and VF26.w reaches the water
// program's packets: its last triangle is handed to the reference's step, as if it were hard. fast_track.h has the run.
#define RC_VU1_LEAN 1
#include "fast_track.h"

namespace rc::shape
{
    bool runEnv(uint8_t *mem, float (*vf)[4], uint32_t pc, uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &options,
                const FastInput &input, const FastPre *pre)
    {
        return detail::runFamily<detail::Family::Env>(mem, vf, pc, top, sink, stats, options, input, pre);
    }
    bool planEnv(uint32_t top, const FastInput &input, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount, uint32_t &triangles, bool &registerBlocks)
    {
        return detail::planFamily<detail::Family::Env>(top, input, blocks, maxBlocks, blockCount, triangles, registerBlocks);
    }
    void constsEnv(uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out) { detail::constsFamily<detail::Family::Env>(pc, mem, vf, out); }
    void classifyEnv(const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks, uint32_t blockCount,
                      const FastOptions &options, uint8_t *outcome, uint32_t *nine)
    {
        detail::classifyFamily<detail::Family::Env>(consts, segments, segmentCount, blocks, blockCount, options, outcome, nine);
    }
}
