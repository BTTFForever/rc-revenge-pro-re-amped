#pragma once

// The fast paths of the fast reader (renderer plan P2 step 9; RENDERER_P2_DESIGN.md 4.2, 4.3). A fast path is a VU1
// program's common path transcribed into SSE, one VU vector operation to one SSE operation in the program's order,
// under MXCSR round toward zero + flush to zero + denormals are zero (the lean build's mode, decomp/vu1/vu_lean.h), with
// the operand classes that mode cannot treat as the VU does detected and the triangle handed to the reference's own
// per-triangle step (lean build) instead. Its output is the reference's: the same packets, or for a triangle packet the
// same nine data quadwords handed straight to the GIF reader (FastSink::triangle). Proven by check (e): the fast
// reader's lists against the strict reader's (rc_replay --consumer lists).
//
// Batch 3: TRdr_VUShapeProg entry 0 (track cells, cars and scenery without the env map, RDRPOLY's and RDRALPHA's
// buffers). Batch 4: EnvRdr_VUShapeProg entries 0 and 0x78 (the shiny pass, with and without the environment map),
// Rdr_VUSkinProg, TERdr_VUShapeProg entry 0. Every other run declines (the caller runs the lean reference for the whole
// run, as before): water by design (but with way B's GPU bit, B7), Rdr_VUShapeProg (never met), the direct entries (the
// reader copies their packet).
//
// No runtime header, no GIF reader: what the path makes goes to a FastSink (the VIF1 reader's adapter of its Path1Sink).

#include <atomic>
#include <cstdint>

namespace rc::shape
{
    // Where a fast run sends what it makes, in the program's order.
    // (VR_DESIGN.md) Every triangle of a run with a GPU bit goes to the GPU, the run's last too: its step still runs for the
    // registers it leaves, but draws nothing. (A picture drawn once an eye has no place for a triangle placed by the CPU.)
    inline std::atomic<bool> g_everyTriangleOnGpu{false};

    struct FastSink
    {
        // One XGKICK exactly as the program would send it (the header, texture and register blocks, the flush packets,
        // everything a hard triangle's step sends, and a triangle the sink declined, rebuilt).
        virtual void packet(const uint8_t *data, uint32_t bytes) = 0;
        // A triangle packet whose GIF tag in VU memory is the triangle tag with EOP (one PACKED tag, NLOOP 3, NREG 3,
        // ST RGBAQ XYZ2: 160 bytes): its nine data quadwords (36 words). False: nothing was done, and the path sends
        // the 160-byte packet through packet() instead.
        virtual bool triangle(const uint32_t *nine) = 0;
        // (R3) The same for a triangle classified by a worker: `nine` (the worker's, writable, valid until the kick ends)
        // lacks the three positions' w, which are `tw`. The default puts them in and calls triangle(); a sink that hands
        // the triangle to another thread passes the pointer and the three words on instead.
        virtual bool triangleW(uint32_t *nine, const uint32_t tw[3])
        {
            nine[11] = tw[0], nine[23] = tw[1], nine[35] = tw[2];
            return triangle(nine);
        }
        // (Sub-pixel channel, NOTES "Vulkan: sub-pixel positions") The same three with sub-pixel codes beside them
        // (v::subpixCode): one a quadword of the packet, or the three corners' (`codes` = nine + 36). A sink that does not
        // carry them takes the plain entries.
        virtual void packetSub(const uint8_t *data, uint32_t bytes, const uint32_t * /*codes*/) { packet(data, bytes); }
        virtual bool triangleSub(const uint32_t *nine, const uint32_t * /*codes*/) { return triangle(nine); }
        virtual bool triangleWSub(uint32_t *nine, const uint32_t tw[3], const uint32_t * /*codes*/) { return triangleW(nine, tw); }
        // (Way B, NATIVE_3D_DESIGN.md 6) A texture block's `count` triangles (ten quadwords each, contiguous) for the GPU
        // to compute, with the run's twenty constant quadwords (FastConsts) and program; the block's packet went before
        // it. False: not taken; the path computes them as before.
        // (Way B2) `owner`: the kept mesh (rc::rd::draw3d::Mesh) whose bytes `tris` points into, or null (data of the
        // picture: streamed).
        // (Way B5) `constBytes`: the constants' size (320; the skin program's: its bones after the twenty quadwords), and
        // the skin program's triangles are its sixteen quadwords.
        virtual bool batch(uint32_t /*program*/, const uint8_t * /*consts*/, uint32_t /*constBytes*/, const uint8_t * /*tris*/, uint32_t /*count*/,
                           const void * /*owner*/)
        {
            return false;
        }

    protected:
        ~FastSink() = default;
    };

    // The programs, as rc::vu1::Program numbers them (vu1_ref.h): kTrdr 0, kEnv 1, kWater 2, kSkin 3, kTerdr 4, kRdr 5.
    constexpr uint32_t kFastProgramSlots = 8;

    // Planted faults in the fast paths (check (e) must fail with each: RENDERER_P2_DESIGN.md 9). Each applies to the
    // paths named by FastOptions::faultPrograms (all by default) where the path has the step it changes.
    enum class FastFault : uint8_t
    {
        None,
        Bias,      // the depth bias left out (TRdr, Env: the corners' z; TERdr: the quick path's z; skin has none)
        Fused,     // one MADD of the corner transform (the z row's) fused: the product not rounded before the sum
        RoundX,    // the conversion of X to 1/16 pixel rounds to nearest instead of truncating
        EdgeTwo,   // "beyond one edge" decided on the first two corners only
        HardQuick, // a triangle with one or two corners behind the near plane drawn by the quick path
        LastStep,  // (batch 4) an env-mapped run's (or a skin run's) last triangle not handed to the reference's step:
                   // VF26-VF28 (VF25.w, VF26, VF29 for skin) not left as the program leaves them
        LitRegs,   // (batch 4) TERdr: the light registers VF24-VF30 not reloaded after a run whose last lit triangle was fast
        ViewHard,  // (batch 5) a run reading its input through a TOPS view does not materialise the view before a hard
                   // triangle's step (the step reads VU memory as the earlier kicks and runs left it)
        ViewRef,   // (batch 5, applied by the VIF1 reader) the pending views are not materialised before a run of a reference
                   // (water, a declined run) or a direct entry
        KickCut,   // (batch 5) a packet kicked in place from VU memory (kickPacket: header, texture and register blocks)
                   // handed over one quadword short
        Count
    };
    // `name`, or `name@program` (program trdr, env, skin, terdr) to plant it in that path only.
    bool parseFastFault(const char *name, FastFault &out, uint8_t *programs = nullptr);
    const char *fastFaultName(FastFault f);

    // What a path did, per program.
    struct FastCounts
    {
        uint64_t runs = 0;          // runs taken by the fast path
        uint64_t declined = 0;      // runs left to the lean reference (no path for the program or entry, or declined)
        uint64_t declinedParse = 0; // ... of them: runs whose input did not parse within the buffer (4.3)
        uint64_t in = 0, culled = 0, allBehind = 0, edge = 0, quick = 0;
        uint64_t hard = 0;          // triangles handed to the reference's step (hard or odd)
        uint64_t odd = 0;           // ... of them for a value the mode cannot treat as the VU does (4.1's third column)
        uint64_t lastSteps = 0;     // a run's last triangle handed to the step for the registers it leaves (env-mapped, skin)
        uint64_t direct = 0;        // quick triangles taken by FastSink::triangle
        uint64_t rebuilt = 0;       // quick triangles sent as a packet (the sink declined, or the slot's tag is not the triangle tag)
        uint64_t blocks = 0;        // texture blocks
        uint64_t envRuns = 0;       // Env: runs with the environment map on (constant 10.z)
        uint64_t staged = 0;        // (batch 5) triangles handed to the step whose ten quadwords were copied in from a view
        uint64_t preRuns = 0;       // (R3) runs that took their triangles' outcomes from a worker (FastPre)
        uint64_t preRejected = 0;   // (R3) runs handed a FastPre computed with other constants than the run's: computed again
        uint64_t gpu = 0;           // (way B) triangles handed to FastSink::batch

        void add(const FastCounts &o)
        {
            runs += o.runs, declined += o.declined, declinedParse += o.declinedParse, in += o.in, culled += o.culled, allBehind += o.allBehind;
            edge += o.edge, quick += o.quick, hard += o.hard, odd += o.odd, lastSteps += o.lastSteps, direct += o.direct, rebuilt += o.rebuilt;
            blocks += o.blocks, envRuns += o.envRuns, staged += o.staged, preRuns += o.preRuns, preRejected += o.preRejected;
            gpu += o.gpu;
        }
    };

    struct FastStats
    {
        FastCounts by[kFastProgramSlots];  // by the reader's program index (vu1_ref.h's Program)
        uint32_t maxExtent = 0;            // the largest input a run walked, quadwords from where its input starts

        FastCounts total() const
        {
            FastCounts t;
            for (const FastCounts &c : by)
                t.add(c);
            return t;
        }
    };

    // (Batch 5, RENDERER_P2_DESIGN.md 4.5) Where a run reads its input. A TOPS view: quadwords [first, first + count) of
    // VU memory are, logically, the bytes at `data` (an UNPACK's data in the RAM view, not yet copied into VU memory).
    // The path reads its input there while it stays inside the view; before anything reads VU memory in the input's
    // place (a hard triangle's step, a register block's kick) or when the count walk leaves the view, it calls
    // `materialise` (the reader copies every pending view into VU memory) and reads VU memory from then on. No view
    // (data null): the input is VU memory, as before.
    enum class Materialise : uint8_t
    {
        Walk,     // the run's count walk left the view (its input is more than one UNPACK)
        Hard,     // before a skin run (its last triangle is always the step's; the track family copies a hard triangle's
                  // ten quadwords in instead and keeps the view)
        Block,    // before a register block's kick (the packet is copied out of VU memory)
        Count
    };
    // One view as a run sees it: VU memory quadwords [first, first + count) at data.
    struct FastSegment
    {
        uint32_t first, count;
        const uint8_t *data;
        // (Way B2) The kept mesh (rc::rd::draw3d::Mesh with a serial) whose bytes `data` points into, or null.
        const void *owner = nullptr;
    };
    struct FastInput
    {
        // The views that hold the run's input, one after another in VU memory from the input's first quadword (an input
        // longer than one UNPACK's 256 quadwords comes as two; the polygon and alpha buffers as an UNPACK a triangle):
        // none (VU memory is the input), or `count` segments.
        const FastSegment *segments = nullptr;
        uint32_t count = 0;
        void (*materialise)(void *ctx, Materialise why) = nullptr;
        void *ctx = nullptr;
    };

    struct FastOptions
    {
        FastFault fault = FastFault::None;
        uint8_t faultPrograms = 0xFF; // bit per program: where the fault is planted
        // (Sub-pixel channel) The VIF1 reader's shadow of VU data memory (vu_shape.h subpixPacketCodes), or null: the
        // run notes its positions there and hands codes to the sink's *Sub entries.
        uint32_t *subpix = nullptr;
        // (Way B) Bit per program: its blocks' triangles go to FastSink::batch.
        uint8_t gpuPrograms = 0;
    };
    // Words a drawn triangle takes in a nine-quadword buffer (FastPre::nine, the paths' own): the nine quadwords, then the
    // three corners' sub-pixel codes (words 36 - 38) and a zero.
    constexpr uint32_t kNineStride = 40;

    // (R3, NOTES "Vulkan R3") A run's triangles classified ahead of the run, on another thread. What the track family's
    // path computes per triangle up to the point where the outcomes part (culled, all behind, beyond one edge, quick with
    // its nine quadwords, or the step's) is a function of the triangle's ten quadwords, its block's first quadword (Env
    // under the map) and twenty quadwords that are constant for the run (FastConsts): nothing an earlier triangle or an
    // earlier run computed, but through those twenty. So a worker can compute it from a prediction of the twenty, and the
    // run uses the result only when the twenty it finds itself (after its own loadConstants, on the reader's registers
    // and VU memory) are the predicted ones bit for bit and its input is the same bytes; otherwise it computes as before.
    // The quick path's three scratch registers' w lanes (which reach the packet, and which only hard steps of earlier
    // runs write) are not part of the classification: the run puts them into the nine quadwords itself.
    struct FastConsts
    {
        // Registers VF01-VF04, VF21, VF23, VF09, VF10 (as loadConstants, or an earlier run, left them); VU memory 11 (the
        // tint), 7-10 (Env: the map's rows and settings), 18-24 (TERdr: the lights).
        alignas(16) uint8_t q[20][16];
    };
    enum FastOutcome : uint8_t
    {
        kOutCulled,
        kOutAllBehind,
        kOutEdge,
        kOutDrawn,     // the next nine quadwords of FastPre::nine
        kOutHard,      // one or two corners behind the near plane: the step's
        kOutOdd,       // a value the mode cannot treat as the VU does, found before the facing test: the step's
        kOutQuickHard, // a guard-band flag that is not "beyond one edge": the step's
        kOutQuickOdd,  // such a value found in the quick path: the step's
    };
    // One block of a run's input: `count` triangles of ten quadwords from quadword `first`; `state` is the block's first
    // quadword (its texture state: the Env program reads VF31 there).
    struct FastBlock
    {
        uint32_t state, first, count;
    };
    struct FastPre
    {
        FastConsts consts;       // what the outcomes were computed with
        const uint8_t *outcome;  // one FastOutcome a triangle, in the input's order
        uint32_t *nine;          // kNineStride words a kOutDrawn triangle, in order, 16-byte aligned; words 11, 23 and 35
                                 // (the positions' w) are not set; 36 - 38 the corners' sub-pixel codes
        uint32_t triangles;
    };
    // The count walk of a track-family run (TRdr 0, Env 0 / 0x78, TERdr 0) over `input` (views; count > 0) from TOP:
    // true when it stays inside them and within the buffer (the run will read its input there and not be declined);
    // then `blocks` holds its texture blocks, `triangles` their triangles and `registerBlocks` says whether it met a
    // block of GS registers (the run copies every pending view into VU memory at one).
    bool planFast(uint32_t program, uint32_t top, const FastInput &input, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount,
                  uint32_t &triangles, bool &registerBlocks);
    // The twenty quadwords a run of `program` at `pc` would compute with, from VU memory `mem` and the registers `vf`
    // as they are before the run. At entry 0 the registers loadConstants loads are written into `vf` first (the caller's
    // prediction of the registers: a shadow); Env's 0x78 takes them as they are.
    void predictConsts(uint32_t program, uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out);
    // The outcomes of a planned run: `mxcsr` is the kick's (round toward zero and the lean mode are set on top, and the
    // caller's restored). Writes blocks' triangles' outcomes to `outcome` and the drawn ones' quadwords to `nine`.
    void classifyFast(uint32_t program, const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks,
                      uint32_t blockCount, uint32_t mxcsr, const FastOptions &options, uint8_t *outcome, uint32_t *nine);

    // Whether `program` (rc::vu1::Program) has a fast path at entry `pc` (a byte address).
    bool hasFastPath(uint32_t program, uint32_t pc);

    // The program's run at `pc` on the reader's VU data memory and registers, as the reference would run it (the lean
    // build's step for hard triangles), its packets to `sink`. Sets the lean mode itself (on top of the caller's MXCSR,
    // which must round toward zero) and restores it. VU memory is left as the program leaves it but in its work areas
    // (the packet buffer, the clip lists, the link slot: D-P2-2); the registers as the program leaves them in every lane
    // the program's later runs can read, and in the lanes fastNotReproduced names something the caller poisons. False,
    // with nothing done: the run is declined (no path, or its input does not parse within the buffer, 4.3), and the
    // caller runs the reference.
    // (R3) `pre`: the run's triangles as a worker classified them (track family only), used when its constants are the
    // run's; null: computed here.
    bool runFast(uint32_t program, uint32_t pc, uint8_t *vuData, float (*vf)[4], uint32_t top, FastSink &sink, FastStats &stats,
                 const FastOptions &options, const FastInput &input = FastInput{}, const FastPre *pre = nullptr);
    // (Batch 5) The quadword a run of `program` reads its input from: TOP, or the skin program's fixed input (512).
    // What else a fast run reads of VU memory: the track family the constants and packets below 0x100 (the layouts'
    // work areas, constants and header packets all lie there); the skin program its bones by addresses from its input,
    // anywhere (so the reader materialises every other view before a skin run).
    uint32_t fastInputStart(uint32_t program, uint32_t top);

    // The register lanes (bit per lane x, y, z, w) a fast run of `program` does not leave as the program does, beyond
    // those every reference leaves unreproduced (rc::rd::Vu1ProgramInfo::notReproduced, poisoned after every run anyway).
    // The caller poisons them after the run.
    const uint8_t *fastNotReproduced(uint32_t program);

    // TRdr, Env, TERdr: the last triangle's normal and colours (VF17.w, VF18-VF20) and the quick path's screen positions
    // (VF05-VF07 xyz), which the program writes for every triangle it reads (Env: for every quick one; an env-mapped
    // run's last triangle is the reference's step, which leaves VF17-VF20 right, but not VF05-VF07 xyz).
    constexpr uint8_t kTrdrFastNotReproduced[32] = {0, 0, 0, 0, 0, 0x7, 0x7, 0x7, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x8, 0xF, 0xF, 0xF};
    // Skin: none. The program writes every register it writes for every triangle it reads (VF01-VF04, VF11-VF20,
    // VF24-VF30), and the run's last triangle is the reference's step.
    constexpr uint8_t kSkinFastNotReproduced[32] = {};
    // (Way B7) Water: the quick path's second scratch register's xyz (VF26), which the run's last triangle (the step's)
    // leaves only when its last pass is drawn by the quick path; every other register the program writes, that step
    // leaves as the program does (or, VF24, VF29.w, VF30, the run sets as the program's last kicks leave them).
    constexpr uint8_t kWaterFastNotReproduced[32] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x7};

    // The input a run may walk from TOP before it is declined (quadwords; 4.3): the input buffer of the programs' double
    // buffer. The largest input in the dumps is 383 quadwords (s5/l17). The skin program reads from quadword 512 (its
    // bones are 0-511), up to the end of VU memory.
    constexpr uint32_t kMaxRunInput = 0x180u;
    constexpr uint32_t kSkinInput = 512u, kMaxSkinInput = 512u;

    // The paths (fast_trdr.cpp, fast_env.cpp, fast_terdr.cpp, fast_skin.cpp); runFast dispatches.
    bool runTrdr(uint8_t *vuData, float (*vf)[4], uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &options, const FastInput &input,
                 const FastPre *pre = nullptr);
    bool runEnv(uint8_t *vuData, float (*vf)[4], uint32_t pc, uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &options,
                const FastInput &input, const FastPre *pre = nullptr);
    bool runTerdr(uint8_t *vuData, float (*vf)[4], uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &options, const FastInput &input,
                  const FastPre *pre = nullptr);
    // (R3) Per program: the count walk, the constants and the classification (fast_trdr.cpp, fast_env.cpp, fast_terdr.cpp).
    bool planTrdr(uint32_t top, const FastInput &input, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount, uint32_t &triangles, bool &registerBlocks);
    bool planEnv(uint32_t top, const FastInput &input, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount, uint32_t &triangles, bool &registerBlocks);
    bool planTerdr(uint32_t top, const FastInput &input, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount, uint32_t &triangles, bool &registerBlocks);
    void constsTrdr(uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out);
    void constsEnv(uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out);
    void constsTerdr(uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out);
    void classifyTrdr(const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks, uint32_t blockCount,
                      const FastOptions &options, uint8_t *outcome, uint32_t *nine);
    void classifyEnv(const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks, uint32_t blockCount,
                     const FastOptions &options, uint8_t *outcome, uint32_t *nine);
    void classifyTerdr(const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks, uint32_t blockCount,
                       const FastOptions &options, uint8_t *outcome, uint32_t *nine);
    bool runSkin(uint8_t *vuData, float (*vf)[4], FastSink &sink, FastStats &stats, const FastOptions &options, const FastInput &input);
    // (Way B7, fast_water.cpp) The water program, only with its GPU bit (FastOptions::gpuPrograms): no CPU fast path.
    bool runWater(uint8_t *vuData, float (*vf)[4], uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &options, const FastInput &input);
}
