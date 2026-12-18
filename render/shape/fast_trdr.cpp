// The track program's fast path (RENDERER_P2_DESIGN.md 4.2; renderer plan P2 step 9 batch 3): TRdr_VUShapeProg entry 0
// with its common path in SSE, from tools/rc_replay/shape_lean.cpp's fastTrdr (measured there: 281.5 M quick
// triangles of the 67 dumps, nine quadwords each, equal to the reference's). See fast_run.h; the run itself is
// fast_track.h's, shared with the Env and TERdr programs since batch 4.
//
// The run is the reference's (trdr_shape.cpp body, vu_shape.h runTextureBlocks) step for step: the header packet, the
// constants, the register blocks and texture blocks kicked from VU memory as the program kicks them, the packet
// buffer's position (vi11) and its flush packets. Per triangle the path computes what the program computes up to the
// point where the outcomes part (culled, all behind, beyond one edge, quick, hard); a hard triangle, or one with a value
// the mode cannot treat as the VU does anywhere in it, goes to the reference's own step (rc::vu1l::trdrStep) on a
// ShapeProgram kept for the run, which holds every register lane a hard triangle reads from an earlier one (VF26,
// VF29, VF25.w: only hard triangles write them) and the packet buffer's position.
//
// Also here: runFast (the dispatch), the planted faults' names.
#define RC_VU1_LEAN 1
#include "fast_track.h"

namespace rc::shape
{
    namespace v = rc::vu1l;

    bool parseFastFault(const char *name, FastFault &out, uint8_t *programs)
    {
        const char *at = std::strchr(name, '@');
        const size_t len = at ? static_cast<size_t>(at - name) : std::strlen(name);
        uint8_t mask = 0xFF;
        if (at)
        {
            static const struct
            {
                const char *name;
                uint32_t program;
            } kPrograms[] = {{"trdr", v::kTrdr}, {"env", v::kEnv}, {"skin", v::kSkin}, {"terdr", v::kTerdr}, {"water", v::kWater}};
            mask = 0;
            for (const auto &p : kPrograms)
                if (std::strcmp(at + 1, p.name) == 0)
                    mask = static_cast<uint8_t>(1u << p.program);
            if (!mask)
                return false;
        }
        for (uint32_t i = 1; i < static_cast<uint32_t>(FastFault::Count); ++i)
        {
            const char *n = fastFaultName(static_cast<FastFault>(i));
            if (std::strlen(n) == len && std::strncmp(name, n, len) == 0)
            {
                out = static_cast<FastFault>(i);
                if (programs)
                    *programs = mask;
                return true;
            }
        }
        return false;
    }

    const char *fastFaultName(FastFault f)
    {
        static const char *const names[] = {"none", "bias", "fused", "round-x", "edge-two", "hard-quick", "last-step", "lit-regs", "view-hard", "view-ref", "kick-cut"};
        static_assert(sizeof(names) / sizeof(names[0]) == static_cast<size_t>(FastFault::Count));
        return static_cast<uint32_t>(f) < static_cast<uint32_t>(FastFault::Count) ? names[static_cast<uint32_t>(f)] : "?";
    }

    bool hasFastPath(uint32_t program, uint32_t pc)
    {
        switch (program)
        {
        case v::kTrdr: return pc == 0u;
        case v::kEnv: return pc == 0u || pc == 0x78u;
        case v::kSkin: return pc == 0u;
        case v::kTerdr: return pc == 0u;
        case v::kWater: return pc == 0u; // (way B7) with the GPU bit only: runWater declines without it
        default: return false;
        }
    }

    bool runFast(uint32_t program, uint32_t pc, uint8_t *mem, float (*vf)[4], uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &options,
                 const FastInput &input, const FastPre *pre)
    {
        if (!hasFastPath(program, pc))
            return false;
        switch (program)
        {
        case v::kTrdr: return runTrdr(mem, vf, top, sink, stats, options, input, pre);
        case v::kEnv: return runEnv(mem, vf, pc, top, sink, stats, options, input, pre);
        case v::kSkin: return runSkin(mem, vf, sink, stats, options, input);
        case v::kTerdr: return runTerdr(mem, vf, top, sink, stats, options, input, pre);
        case v::kWater: return runWater(mem, vf, top, sink, stats, options, input);
        default: return false;
        }
    }

    bool planFast(uint32_t program, uint32_t top, const FastInput &input, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount, uint32_t &triangles,
                  bool &registerBlocks)
    {
        switch (program)
        {
        case v::kTrdr: return planTrdr(top, input, blocks, maxBlocks, blockCount, triangles, registerBlocks);
        case v::kEnv: return planEnv(top, input, blocks, maxBlocks, blockCount, triangles, registerBlocks);
        case v::kTerdr: return planTerdr(top, input, blocks, maxBlocks, blockCount, triangles, registerBlocks);
        default: return false;
        }
    }

    void predictConsts(uint32_t program, uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out)
    {
        switch (program)
        {
        case v::kTrdr: constsTrdr(pc, mem, vf, out); break;
        case v::kEnv: constsEnv(pc, mem, vf, out); break;
        case v::kTerdr: constsTerdr(pc, mem, vf, out); break;
        default: break;
        }
    }

    void classifyFast(uint32_t program, const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks,
                      uint32_t blockCount, uint32_t mxcsr, const FastOptions &options, uint8_t *outcome, uint32_t *nine)
    {
        // As Vif1Reader::runProgram runs a path: the kick's MXCSR with round toward zero (the path adds the lean mode).
        const uint32_t saved = _mm_getcsr();
        _mm_setcsr(mxcsr | 0x6000u);
        switch (program)
        {
        case v::kTrdr: classifyTrdr(consts, segments, segmentCount, blocks, blockCount, options, outcome, nine); break;
        case v::kEnv: classifyEnv(consts, segments, segmentCount, blocks, blockCount, options, outcome, nine); break;
        case v::kTerdr: classifyTerdr(consts, segments, segmentCount, blocks, blockCount, options, outcome, nine); break;
        default: break;
        }
        _mm_setcsr(saved);
    }

    uint32_t fastInputStart(uint32_t program, uint32_t top) { return program == v::kSkin ? kSkinInput : (top & 0x3FFu); }

    const uint8_t *fastNotReproduced(uint32_t program)
    {
        return program == v::kSkin ? kSkinFastNotReproduced : program == v::kWater ? kWaterFastNotReproduced : kTrdrFastNotReproduced;
    }

    bool runTrdr(uint8_t *mem, float (*vf)[4], uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &options, const FastInput &input,
                 const FastPre *pre)
    {
        return detail::runFamily<detail::Family::Trdr>(mem, vf, 0u, top, sink, stats, options, input, pre);
    }
    bool planTrdr(uint32_t top, const FastInput &input, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount, uint32_t &triangles, bool &registerBlocks)
    {
        return detail::planFamily<detail::Family::Trdr>(top, input, blocks, maxBlocks, blockCount, triangles, registerBlocks);
    }
    void constsTrdr(uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out) { detail::constsFamily<detail::Family::Trdr>(pc, mem, vf, out); }
    void classifyTrdr(const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks, uint32_t blockCount,
                      const FastOptions &options, uint8_t *outcome, uint32_t *nine)
    {
        detail::classifyFamily<detail::Family::Trdr>(consts, segments, segmentCount, blocks, blockCount, options, outcome, nine);
    }
}
