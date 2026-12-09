// The Track Editor program's fast path (RENDERER_P2_DESIGN.md 4.2; renderer plan P2 step 9 batch 4): TERdr_VUShapeProg
// entry 0. The track program's path with its constants four quadwords earlier and its packet buffer one later, the
// lighting (four directional lights and a colour matrix, lightCorners) in place of the tint, and the depth bias added
// on the quick path after the clip flags instead of in setupTriangle. Every lit triangle (every one that faces the
// viewer) loads VF24-VF30 from VU memory 18-24, and VF25.w, VF26 and VF29 reach later packets: the path reloads them
// after a run whose last lit triangle was its own, and before a hard triangle's step. fast_track.h has the run.
#define RC_VU1_LEAN 1
#include "fast_track.h"

namespace rc::shape
{
    bool runTerdr(uint8_t *mem, float (*vf)[4], uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &options, const FastInput &input,
                  const FastPre *pre)
    {
        return detail::runFamily<detail::Family::Terdr>(mem, vf, 0u, top, sink, stats, options, input, pre);
    }
    bool planTerdr(uint32_t top, const FastInput &input, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount, uint32_t &triangles, bool &registerBlocks)
    {
        return detail::planFamily<detail::Family::Terdr>(top, input, blocks, maxBlocks, blockCount, triangles, registerBlocks);
    }
    void constsTerdr(uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out) { detail::constsFamily<detail::Family::Terdr>(pc, mem, vf, out); }
    void classifyTerdr(const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks, uint32_t blockCount,
                      const FastOptions &options, uint8_t *outcome, uint32_t *nine)
    {
        detail::classifyFamily<detail::Family::Terdr>(consts, segments, segmentCount, blocks, blockCount, options, outcome, nine);
    }
}
