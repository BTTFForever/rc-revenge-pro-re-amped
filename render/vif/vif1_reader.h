#pragma once

// The VIF1 chain reader (renderer plan P1 step 8; RENDERER_3D_DESIGN.md sections 4-6). A channel 1 kick is walked with
// the host's chain walker (render/record/chain_walk) and its VIF codes decoded into the reader's own VIF1 registers,
// VU data memory and micro memory; at each MSCAL the C++ reference of the loaded program (decomp/vu1, the Io entry) is
// run on that memory and the 32 vector registers, under the kick's MXCSR with rounding toward zero as the runtime runs
// the VU1 (the lean build, Options::library, adds flush to zero and denormals are zero itself), and its XGKICK packets
// go to a Path1Sink. The state persists across kicks and cycles; a replay seeds it
// from a keyframe's VIF1, VU1M and VU1R, the live reader starts from reset with the game.
//
// Eight VIF codes are implemented (NOP, STCYCL, OFFSET, BASE, MPG, MSCAL, FLUSHA and UNPACK V4-32 with CL = WL, mode
// 0, no mask; ITOP, STMOD, STMASK, STROW, STCOL, FLUSH, FLUSHE and MARK set their register or do nothing, as the
// runtime). Anything else stops the kick with a named guard: the packets made so far stand, the caller is told.
// No runtime header is included: guest RAM is read through RamView only.

#include "../record/consumer.h"
#include "../shape/fast_run.h"
#include "vu1_programs.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rc::rd
{
    class FastPool;

    // The VIF1 registers the reader keeps (the fields of rc::rec::Vif1Regs it reads and writes).
    struct VifRegs
    {
        uint32_t cycle = 0, mode = 0, mask = 0, base = 0, ofst = 0, tops = 0, itops = 0, top = 0, itop = 0;
        bool dbf = false;
        uint32_t row[4] = {}, col[4] = {};
    };

    // One run of a VU1 program (one MSCAL).
    struct Vu1Run
    {
        int program = -1;           // index into the program table (vu1_programs.h)
        uint32_t pc = 0, top = 0, itop = 0;
        uint32_t index = 0;         // MSCAL number in the kick
        uint32_t streamOffset = 0;  // of the MSCAL code
    };

    struct Path1Sink
    {
        virtual void runBegin(const Vu1Run &) {}
        virtual void packet(const uint8_t *data, uint32_t bytes) = 0; // one XGKICK
        // (P2 step 9 batch 3) A fast path's triangle packet (160 bytes, its tag the triangle tag with EOP) as its nine
        // data quadwords. False: not taken; the packet comes through packet() instead.
        virtual bool triangle(const uint32_t * /*nine*/) { return false; }
        // (R3) The same for a triangle a worker classified (rc::shape::FastSink::triangleW): `nine` lacks the three
        // positions' w lanes, which are `tw`; it is writable and stays valid until the kick ends.
        virtual bool triangleW(uint32_t *nine, const uint32_t tw[3])
        {
            nine[11] = tw[0], nine[23] = tw[1], nine[35] = tw[2];
            return triangle(nine);
        }
        // (Sub-pixel channel, NOTES "Vulkan: sub-pixel positions") The three entries above with sub-pixel codes beside
        // them (decomp/vu1/vu_shape.h subpixCode): one a quadword of the packet, or the triangle's three corners'. Only
        // with Options::subpix; a sink that does not carry them takes the plain entries.
        virtual void packetSub(const uint8_t *data, uint32_t bytes, const uint32_t * /*codes*/) { packet(data, bytes); }
        virtual bool triangleSub(const uint32_t *nine, const uint32_t * /*codes*/) { return triangle(nine); }
        virtual bool triangleWSub(uint32_t *nine, const uint32_t tw[3], const uint32_t * /*codes*/) { return triangleW(nine, tw); }
        // (Way B) A block's triangles for the GPU (rc::shape::FastSink::batch): the run's twenty constant quadwords and
        // `count` triangles of ten quadwords. False: not taken (the path computes them).
        // (Way B2) `owner`: the kept mesh (rc::rd::draw3d::Mesh) `tris` lies in, or null (FastSink::batch).
        // (Way B5) `constBytes`: the constants' size; the skin program's triangles are sixteen quadwords.
        virtual bool shapeBatch(uint32_t /*program*/, const uint8_t * /*consts*/, uint32_t /*constBytes*/, const uint8_t * /*tris*/, uint32_t /*count*/,
                                const void * /*owner*/)
        {
            return false;
        }
        // The state after the run. A checker beside the emulated machine may replace it (a run the machine cut short).
        virtual void runEnd(const Vu1Run &, uint8_t * /*vuData*/, float (*/*vf*/)[4]) {}
        // (P2 step 9 batch 5) True (the default): runBegin and runEnd read VU data memory, so the reader keeps it whole
        // (no TOPS views in the kick). False: they read the registers only.
        virtual bool readsVuMemory() const { return true; }
        virtual ~Path1Sink() = default;
    };

    enum VifGuard : uint8_t
    {
        kVifGuardNone = 0,
        kVifGuardCode,      // VIF_CODE: a code the reader does not implement
        kVifGuardUnpack,    // VIF_UNPACK: an UNPACK other than V4-32, CL = WL, mode 0, unmasked
        kVifGuardTruncated, // VIF_TRUNCATED: a code or its data cut by the end of the stream, or bytes left over
        kVifGuardPage,      // VIF_PAGE: a range on a page the RAM view does not hold (off-line only)
        kVifGuardProgram,   // VU_PROGRAM: micro memory holds no program the table knows
        kVifGuardEntry,     // VU_ENTRY: an MSCAL to an address that is not an entry of the program
        kVifGuardRunaway,   // VU_RUNAWAY: a run sent more packets than any program can (kMaxRunPackets), or a packet
                            // of 64 K quadwords (copyGifPacket's cut): garbage input
        kVifGuardCount
    };
    const char *vifGuardName(uint32_t guard);

    // Planted faults (RENDERER_3D_DESIGN.md 11.6), each from `cycle` on (n: which one in that cycle, where it applies).
    enum class VifFault : uint8_t
    {
        None,
        UnpackDest,  // every UNPACK of the cycle written one quadword further on
        TopsSwap,    // MSCAL leaves TOPS as it was (no double buffer) in the cycle
        OffsetDbf,   // OFFSET does not clear DBF in the cycle
        DropMpg,     // the n-th MPG of the cycle is not copied into micro memory
        SkipMscal,   // the n-th MSCAL of the cycle does not run its program
        NoMxcsr,     // the references run under the caller's rounding mode in the cycle
        Lane,        // VF25.w (n = register * 4 + lane, default VF25.w) is not carried between runs in the cycle: zeroed before each
        Packet,      // (applied by FrameReader) the n-th PATH1 packet of the cycle that writes A+D state is lost
        VuMemory,    // VU data memory is not carried across kicks in the cycle: zeroed at each kick's start
    };
    bool parseVifFault(const std::string &name, VifFault &out);
    const char *vifFaultName(VifFault f);

    // Which build of the references runs at an MSCAL (RENDERER_P2_DESIGN.md 4.1): strict (rc::vu1, every result
    // checked in double precision: the judge) or lean (rc::vu1l, the host's operations under RZ + FTZ + DAZ: the same
    // packets, VU memory and registers in about half the time).
    enum class Vu1Library : uint8_t
    {
        Strict,
        Lean,
    };
    bool parseVu1Library(const std::string &name, Vu1Library &out);
    const char *vu1LibraryName(Vu1Library l);

    class Vif1Reader
    {
    public:
        struct Options
        {
            Vu1Library library = Vu1Library::Strict;
            // (P2 step 9 batch 2, the fast reader) An MSCAL to a direct entry (TRdr 0x2050, Env 0x2370, TERdr 0x2198:
            // the program sends the packet at TOP unchanged and leaves every register as it was) copies that packet to
            // the sink without running a reference (RENDERER_P2_DESIGN.md 4.2's table).
            bool directEntries = false;
            // (Sub-pixel channel, NOTES "Vulkan: sub-pixel positions") The references and the fast paths note the screen
            // positions they write with FTOI4 in a shadow of VU data memory, and packets and triangles go to the sink's
            // *Sub entries with the codes of what the conversion dropped. Nothing else changes (the packets are the same).
            bool subpix = false;
            // (Way B, NATIVE_3D_DESIGN.md 6) Bit per program (rc::vu1::Program): the fast path hands its blocks' triangles to
            // Path1Sink::shapeBatch (no worker classifies them ahead).
            uint8_t gpuPrograms = 0;
            // (P2 step 9 batches 3 and 4, RENDERER_P2_DESIGN.md 4.2) With the lean library: an MSCAL to a program with a
            // fast path (render/shape: TRdr entry 0, Env entries 0 and 0x78, the skin program, TERdr entry 0) runs the path
            // instead of the reference, unless the path declines the run (4.3); every other run is the lean reference's,
            // counted as declined.
            bool fastPaths = false;
            rc::shape::FastFault fastFault = rc::shape::FastFault::None; // planted, from fastFaultCycle on
            uint8_t fastFaultPrograms = 0xFF;                           // ... in these programs' paths (bit per rc::vu1::Program)
            int64_t fastFaultCycle = 0;
            // (P2 step 9 batch 5, RENDERER_P2_DESIGN.md 4.5) With fastPaths: a TOPS-relative UNPACK into the input buffers
            // (quadwords 0x100-0x3ff, not wrapping) whose data lie in one range of the stream is noted as a view (where its
            // data are in the RAM view) instead of copied into VU memory; a fast run reads its input there. The views are
            // copied in (materialised) before anything else reads that VU memory: a hard triangle's step, a register
            // block's kick, a run of a reference or a direct entry, a skin run, a write that overlaps them, the end of the
            // kick, and in a kick whose sink reads VU memory (Path1Sink::readsVuMemory) there are none.
            bool views = false;
            // The chain walk's hash of the stream (WalkResult::streamHash), which the reader never reads; the fast reader
            // leaves it out (batch 5: it was the largest part of the VIF walk).
            bool streamHash = true;
            // (Batch 5) Micro memory images already identified are kept (eight, most recent first) and an upload that makes
            // one of them again is identified by comparing the bytes instead of hashing the 16 KB (matchVu1Program: a
            // quarter of the VIF walk on level 18, a program is uploaded fifteen times a kick).
            bool programMemo = false;
            // (Batch 5) Stats::sinkNs (and so refNs, the rest of a run's time) from one sink call in eight, counted eight
            // times, instead of two clock reads around every packet and triangle (about 1 ms a kick on level 18 in the
            // reader's own time). The whole kick's time is still measured.
            bool sampledTiming = false;
            // (R3, NOTES "Vulkan R3") With fastPaths and views: this many worker threads (FastPool) classify the track
            // family's triangles ahead of the runs. A kick is then decoded whole first (the plan: the UNPACKs and MSCALs
            // as a list, a task per run whose input lies in views, its constants predicted from a shadow of VU memory),
            // and executed from the list in order; a run takes a worker's result only when its own constants and input
            // are the planned ones. 0: every run computes its own triangles, as before. The packets are the same.
            unsigned workers = 0;
        };
        // Why pending views were copied into VU memory (the first three are rc::shape::Materialise's).
        enum ViewReason : uint8_t
        {
            kViewWalk,    // a fast run's count walk left its view, or its input does not start in one
            kViewHard,    // a skin run (its last triangle is the reference's step)
            kViewBlock,   // a register block's kick in a fast run
            kViewRef,     // a run of a reference (water, a declined run) or a direct entry
            kViewWrite,   // an UNPACK that overlaps a pending view in part (a whole overlap drops the view)
            kViewEnd,     // the end of the kick (the RAM view is only the kick's)
            kViewReasons
        };
        // More XGKICKs than any run can send (the largest kick of the 67 dumps sends 63,013): the run is abandoned.
        static constexpr uint32_t kMaxRunPackets = 1u << 20;
        struct Stats
        {
            uint64_t kicks = 0, codes = 0, codesByOp[128] = {}, unpackBytes = 0, unpacks = 0, mpgs = 0, mpgBytes = 0;
            uint64_t mscals = 0, runs[kVu1ProgramCount] = {}, packets = 0, packetBytes = 0, interruptBits = 0;
            uint64_t guards[kVifGuardCount] = {}, programChanges = 0, programMemoHits = 0, fbrstResets = 0, seeds = 0;
            uint64_t directRuns = 0; // runs of a direct entry answered by Options::directEntries
            rc::shape::FastStats fast; // Options::fastPaths
            uint64_t refNs = 0, walkNs = 0, sinkNs = 0; // in TSC ticks (nsPerTick): the references; the walk and decode; the sink's time
            uint64_t refNsByProgram[kVu1ProgramCount] = {}; // refNs by the program run (the table's index), fast paths included
            // Options::views: UNPACKs taken as views and their quadwords; TOPS-relative UNPACKs copied (outside the input
            // buffers, or data in two ranges); views dropped unread because a later write covered them wholly, trimmed
            // because it covered them in part; views copied in, by reason, and their quadwords; fast runs that read their
            // input through a view, and of them the runs that did so to the end.
            uint64_t views = 0, viewQuads = 0, viewsCopiedInstead = 0, viewsDropped = 0, viewsTrimmed = 0;
            uint64_t viewsMaterialised[kViewReasons] = {}, viewQuadsMaterialised = 0, viewRuns = 0, viewRunsTable = 0, viewRunsWhole = 0;
            // (R3) Options::workers: kicks decoded as a plan and the plan's time (TSC ticks, part of walkNs); tasks made;
            // runs whose input at the run was not the planned views (computed by the run).
            uint64_t planKicks = 0, planNs = 0, planTasks = 0, planInputMismatch = 0;
        };

        Vif1Reader();
        explicit Vif1Reader(const Options &options);
        ~Vif1Reader();

        void setOptions(const Options &options)
        {
            m_options = options;
            if (!m_options.subpix)
                m_subpix.clear();
            else if (m_subpix.empty())
                m_subpix.assign(0x400u * 4u, 0u);
        }
        const Options &options() const { return m_options; }

        void reset();                                  // the machine's reset state
        bool seed(const rc::rec::Keyframe &kf);        // VIF1, VU1M, VU1R; false if one is missing
        void hw(uint32_t address, uint64_t value);     // VIF1 register stores (FBRST bit 0 resets the registers)
        // Walks and decodes one channel 1 kick. `mxcsr` is the EE thread's MXCSR at the kick (KickView::mxcsr off-line,
        // _mm_getcsr() live); the references run under it with 0x6000 set. False: a guard stopped the kick.
        bool kick(const rc::rec::KickView &k, const rc::rec::RamView &ram, uint32_t mxcsr, Path1Sink &sink);
        // (R3b) The same in pieces, for a caller with two threads: kickBegin (true: the kick is planned, Options::workers);
        // kickDecode (false: a guard stopped the decoder), which for a planned kick only decodes the stream into the
        // plan and may run on another thread than kickExecute, at the same time; kickExecute (planned kicks only: the
        // plan's operations as they come; false: a guard stopped a run); kickEnd when both have returned. Nothing else
        // of the reader may be called between kickBegin and kickEnd. kick() is the four in a row on one thread.
        bool kickBegin(const rc::rec::KickView &k, uint32_t mxcsr, Path1Sink &sink);
        bool kickDecode(const rc::rec::KickView &k, const rc::rec::RamView &ram, uint32_t mxcsr, Path1Sink &sink);
        bool kickExecute(const rc::rec::KickView &k, uint32_t mxcsr, Path1Sink &sink);
        void kickEnd();

        const VifRegs &regs() const { return m_vif; }
        const uint8_t *vuData() const { return m_data.data(); }
        const uint8_t *vuMicro() const { return m_micro.data(); }
        const float (*vf() const)[4] { return m_vf; }
        uint8_t *vuDataMutable() { return m_data.data(); }
        float (*vfMutable())[4] { return m_vf; }
        const Stats &stats() const { return m_stats; }
        double nsPerTick() const; // for the times in Stats

        // The last guard: which, where, and a line for the log.
        uint32_t lastGuard() const { return m_guard; }
        const std::string &lastGuardText() const { return m_guardText; }

        void setFault(VifFault f, int64_t cycle, uint32_t n) { m_fault = f; m_faultCycle = cycle; m_faultN = n; }
        // (Batch 5) One line on the TOPS views of Stats (rc_replay's vif and lists reports).
        static std::string viewsLine(const Stats &s);
        // (R3) The workers' pool (null without Options::workers, or before the first planned kick), for its counters.
        const FastPool *pool() const { return m_pool.get(); }
        // Off: the lanes a reference does not reproduce keep the reference's values (to measure them; vu1_programs.h).
        void setPoison(bool on) { m_poison = on; }

    private:
        struct Decoder;
        struct View
        {
            uint32_t first, count; // quadwords of VU memory
            const uint8_t *data;   // their bytes in the RAM view
            const void *owner = nullptr; // (way B2) the kept mesh they lie in (FastSegment::owner), or null
        };
        void materialise(uint32_t why);                                         // every pending view
        void materialiseOverlap(uint32_t first, uint32_t count);                // before a copy into [first, first + count)
        void addView(uint32_t first, uint32_t count, const uint8_t *data, const void *owner = nullptr);
        static void onMaterialise(void *self, rc::shape::Materialise why);
        bool guard(uint32_t g, const rc::rec::KickView &k, uint32_t offset, uint32_t code, const char *what);
        bool runProgram(const rc::rec::KickView &k, uint32_t pc, uint32_t offset, uint32_t mxcsr, Path1Sink &sink);
        // runProgram's two halves: which program micro memory holds (guards VU_PROGRAM, VU_ENTRY), and the run itself.
        bool identifyProgram(const rc::rec::KickView &k, uint32_t pc, uint32_t offset);
        bool executeRun(const rc::rec::KickView &k, int program, uint32_t pc, uint32_t offset, uint32_t top, uint32_t itop, uint32_t index, uint32_t mxcsr,
                        Path1Sink &sink, int task);
        uint32_t gatherSegments(const std::vector<View> &views, uint32_t at, rc::shape::FastSegment *out);
        // (R3) The plan (Options::workers).
        struct Op
        {
            enum Kind : uint8_t { Data, Bytes, ViewAdd, Run, End } kind;
            int8_t program;
            uint8_t flags;
            uint32_t a, b, c, d, e;
            int32_t task;
            const uint8_t *p;
            const void *owner = nullptr; // (way B2) ViewAdd: View::owner
        };
        void planData(uint32_t addr, uint32_t count, uint8_t flags);
        void planBytes(const uint8_t *p, uint32_t n, uint32_t destAt);
        void planView(uint32_t first, uint32_t count, const uint8_t *data, const void *owner = nullptr);
        void planOverlap(uint32_t first, uint32_t count);
        bool planRun(const rc::rec::KickView &k, uint32_t pc, uint32_t offset);
        bool executePlan(const rc::rec::KickView &k, uint32_t mxcsr, Path1Sink &sink);
        // The plan's operations: written by the thread that decodes, read by the one that executes as they are published
        // (R3b). A chain of blocks that is kept from kick to kick.
        struct OpChunk
        {
            static constexpr uint32_t kOps = 2048u;
            Op ops[kOps];
            std::atomic<OpChunk *> next{nullptr};
        };
        void pushOp(const Op &op);
        struct KnownImage
        {
            std::vector<uint8_t> micro;
            int program;
            uint64_t hash;
        };
        static constexpr uint32_t kMaxPlanBlocks = 64u;
        static constexpr uint32_t kMaxSegments = 0x180u;

        // The members in three groups, each on its own cache lines: in a planned kick the decoder and the executor may be
        // two threads (kickDecode, kickExecute), and a line both write would go back and forth between their processors.
        // 1. What a kick only reads (set between kicks, or by kickBegin).
        Options m_options;
        std::unique_ptr<FastPool> m_pool;
        bool m_planning = false;          // in the kick in progress
        bool m_planTasks = false;         // the plan may have tasks for the workers (some track program runs here)
        bool m_viewsOn = false;           // in the kick in progress
        bool m_poison = true;
        OpChunk *m_opHead = nullptr;
        VifFault m_fault = VifFault::None;
        int64_t m_faultCycle = -1;
        uint32_t m_faultN = 0;
        rc::shape::FastOptions m_planFast; // the kick's fast-path options (planted faults)
        uint64_t m_kickStart = 0, m_kickRefBefore = 0, m_kickSinkBefore = 0;
        uint64_t m_calNs0 = 0, m_calTicks0 = 0, m_calNs1 = 0, m_calTicks1 = 0;

        // 2. The decoder's: the VIF1 registers, micro memory and the program in it, the plan.
        alignas(64) VifRegs m_vif;
        std::vector<uint8_t> m_micro;     // 16 KB
        std::vector<KnownImage> m_known;  // Options::programMemo, most recent first
        int m_program = -1;
        bool m_programDirty = true;
        uint64_t m_wholeHash = 0;
        uint32_t m_mscalInKick = 0;
        uint32_t m_guard = kVifGuardNone;
        std::string m_guardText;
        uint32_t m_faultMpg = 0, m_faultMscal = 0;
        uint64_t m_faultCounterCycle = ~0ull;
        OpChunk *m_opWrite = nullptr;
        uint32_t m_opWriteAt = 0;
        uint64_t m_opCount = 0;
        uint64_t m_kickDecodeTicks = 0;
        std::vector<uint8_t> m_shadow;    // VU data memory as the stream's UNPACKs alone leave it during the plan
        alignas(16) float m_planVf[32][4] = {}; // the registers loadConstants loads, as the plan predicts them
        std::vector<View> m_planViews;    // the views pending at each point of the plan, as the execution will have them
        rc::shape::FastBlock m_planBlocks[kMaxPlanBlocks] = {};
        rc::shape::FastSegment m_planSegs[kMaxSegments] = {}; // planRun's (m_segs is the executor's)
        // The decoder's counters of a planned kick, added to m_stats by kickEnd (m_stats is the executor's meanwhile).
        struct DecodeCounts
        {
            uint64_t codes = 0, codesByOp[128] = {}, interruptBits = 0, unpacks = 0, unpackBytes = 0, mpgs = 0, mpgBytes = 0, mscals = 0;
            uint64_t programChanges = 0, programMemoHits = 0, planTasks = 0, guards[kVifGuardCount] = {};
        } m_decoded;

        // (what the decoder publishes, the executor reads)
        alignas(64) std::atomic<uint64_t> m_opsPublished{0};

        // 3. The executor's: VU data memory, the registers, the pending views, the counters.
        alignas(64) std::vector<uint8_t> m_data; // 16 KB
        std::vector<uint32_t> m_subpix;          // Options::subpix: 4 words a quadword of m_data, or empty
        alignas(16) float m_vf[32][4] = {};
        std::vector<uint8_t> m_direct; // Options::directEntries: the packet copied from VU memory
        std::vector<View> m_views;     // pending, disjoint (Options::views)
        uint64_t m_viewSerial = 0;     // materialise() calls
        uint32_t m_sampleTick = 0;     // Options::sampledTiming: sink calls so far
        uint64_t m_kickExecTicks = 0;
        // A guard met by the executor of a planned kick (VU_RUNAWAY), noted apart from the decoder's and put in its
        // place by kickEnd (it comes first in the stream).
        uint32_t m_execGuard = kVifGuardNone;
        std::string m_execGuardText;
        rc::shape::FastSegment m_segs[kMaxSegments] = {}; // a run's input (rc::shape::FastInput::segments)
        Stats m_stats;
    };
}
