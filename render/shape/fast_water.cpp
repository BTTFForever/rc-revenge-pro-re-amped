// (Way B7, NATIVE_3D_DESIGN.md 6) The water program (Rdr_VUWaterProg, decomp/vu1/water_shape.cpp) on the graphics card.
// It has no CPU fast path: without the GPU bit the run is the lean reference's, as before.
//
// The program draws each triangle three times, with GS state kicked from VU memory between the passes: as stored; in the
// single colour of VU memory 10 (after the header packet with VU memory 12 as its first quadword, and the packet at 17);
// in that colour with its texture coordinates pushed away from the point at VU memory 11 by VU memory 9's amounts (after
// the packet at 14); then the header packet with the block's own first quadword and the packet at 20 put the state back.
// The corners, the facing test (drawn when it faces the viewer: no winding flag), the near-plane cut and the quick path
// are the track program's, without the tint and the depth bias; the constants are eleven quadwords further along.
//
// Here a group of triangles goes to the sink as three batches, one a pass, with the same kicks between them as the
// program sends between one triangle's passes: every pass of every triangle is drawn in the GS state it has in the
// program (the kicks write the same registers with the same values each time), and the order changes only between
// triangles of one group, where they overlap on the screen. A block's first triangle is a group of its own unless the
// registers those kicks write are known (A+D packets) to hold already what the kicks leave in them (before it the state
// is the block's header after the packet at 20, before the others after a triangle's kicks), and the run's last
// triangle is the reference's step (it leaves the registers as the program does). The input is read through the views
// (a kept mesh's triangles are named, not copied); the step's triangle is copied into VU memory first.
#define RC_VU1_LEAN 1
#include "fast_simd.h"

#include <vector>

namespace rc::shape
{
    using namespace detail;

    namespace
    {
        constexpr int kMaxGroup = 256; // triangles a batch (40 KB: inside the reader pipe's part)
        constexpr int kPassCounter = 245;

        // The GS registers a run's kicks write, as far as they are known: a packet of PACKED tags whose registers are A+D,
        // PRIM, TEX0, CLAMP or NOP (and PRIM through PRE) writes known values; anything else (a vertex, another format)
        // makes the model give up for the run. (The water's header packet: PRIM, PABE, ALPHA, CLAMP, TEX0 and three A+D;
        // the packets at 14, 17 and 20: ALPHA and TEST.)
        struct GsWrites
        {
            uint64_t value[256];
            bool known[256];
            bool ok = true;

            void clear()
            {
                std::memset(known, 0, sizeof(known));
                ok = true;
            }
            // Applies the packet at `quad` (its tags walked to EOP, as copyGifPacket); false when it is not A+D only.
            bool apply(const uint8_t *mem, int quad)
            {
                int at = quad;
                for (int tags = 0; tags < 16; ++tags)
                {
                    uint64_t lo, hi;
                    std::memcpy(&lo, mem + (at & 0x3FF) * 16, 8);
                    std::memcpy(&hi, mem + (at & 0x3FF) * 16 + 8, 8);
                    const uint32_t nloop = lo & 0x7FFFu, format = (lo >> 58) & 3u;
                    uint32_t nreg = (lo >> 60) & 15u;
                    if (nreg == 0u)
                        nreg = 16u;
                    if (format != 0u)
                        return ok = false;
                    for (uint32_t i = 0; i < nreg; ++i)
                    {
                        const uint32_t d = (hi >> (4u * i)) & 15u;
                        if (d != 0x0u && (d < 0x6u || d > 0x9u) && d != 0xEu && d != 0xFu)
                            return ok = false;
                    }
                    if ((lo >> 46) & 1u)
                    {
                        value[0] = (lo >> 47) & 0x7FFu;
                        known[0] = true;
                    }
                    ++at;
                    for (uint32_t i = 0; i < nloop * nreg; ++i, ++at)
                    {
                        const uint8_t *q = mem + (at & 0x3FF) * 16;
                        const uint32_t d = (hi >> (4u * (i % nreg))) & 15u;
                        if (d == 0xFu)
                            continue;
                        const uint8_t reg = d == 0xEu ? q[8] : static_cast<uint8_t>(d); // PRIM 0x00, TEX0_1/2 0x06/7, CLAMP_1/2 0x08/9
                        uint64_t v;
                        std::memcpy(&v, q, 8);
                        value[reg] = d == 0x0u ? v & 0x7FFu : v;
                        known[reg] = true;
                    }
                    if ((lo >> 15) & 1u)
                        return true;
                }
                return ok = false;
            }
        };
    }

    bool runWater(uint8_t *mem, float (*vf)[4], uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &opt, const FastInput &in)
    {
        if (!((opt.gpuPrograms >> v::kWater) & 1u))
            return false;
        FastCounts &st = stats.by[v::kWater];
        const int start = static_cast<int>(top & 0x3FFu);
        // The walk (body's loops): blocks of four quadwords and `count` triangles of ten, until a count of zero. A first
        // count that is not positive, or a later negative one, makes the program's do-while run 65,536 times less it, and
        // an input past the buffer is not the program's double buffer: the reference's.
        enum
        {
            kWalked,
            kDecline,
            kOutside
        };
        int lastTri = -1;
        uint32_t extent = 0;
        const auto walk = [&](const Src &s)
        {
            int r = start;
            for (;;)
            {
                if (!s.holds(r))
                    return kOutside;
                const int c = count(s, r);
                if (c <= 0)
                    return kDecline;
                r += 4;
                lastTri = r + 10 * (c - 1);
                r += 10 * c;
                if (r - start >= static_cast<int>(kMaxRunInput))
                    return kDecline;
                if (!s.holds(r))
                    return kOutside;
                if (count(s, r) == 0)
                    break;
            }
            extent = static_cast<uint32_t>(r - start + 1);
            return kWalked;
        };
        Src src = in.count ? Src::of(in) : Src::memory(mem);
        int walked = walk(src);
        if (walked == kOutside)
        {
            in.materialise(in.ctx, Materialise::Walk);
            src = Src::memory(mem);
            walked = walk(src);
        }
        if (walked == kDecline)
        {
            ++st.declinedParse;
            return false;
        }
        if (extent > stats.maxExtent)
            stats.maxExtent = extent;
        ++st.runs;

        const v::ScopedMode mode; // the caller's MXCSR (round toward zero) with FTZ and DAZ, restored on return or a throw
        v::ShapeProgram p(mem, vf, v::waterLayout(), &onKick, &sink);
        p.subpix = opt.subpix;
        p.packetSubFn = &onKickSub;
        v::waterPrologue(p);
        thread_local GsWrites gs;
        gs.clear();
        gs.apply(mem, 20);

        // The constants for the GPU (shape.comp): VF01 - VF04, VF21, VF23, VF09, VF10 as loadConstants left them; in the
        // tint's place VU memory 10 (the colour of the second and third passes, as the colour slot's words); VU memory 9
        // (the push's amounts) and 11 (its centre) in quadwords 9 and 10.
        alignas(16) uint8_t consts[320] = {};
        {
            static const int regs[8] = {1, 2, 3, 4, 21, 23, 9, 10};
            for (int i = 0; i < 8; ++i)
                std::memcpy(consts + 16 * i, p.r[regs[i]].f, 16);
            std::memcpy(consts + 8 * 16, mem + 10 * 16, 16);
            std::memcpy(consts + 9 * 16, mem + 9 * 16, 16);
            std::memcpy(consts + 10 * 16, mem + 11 * 16, 16);
        }
        // The pass (1 - 3) goes in the program number's second byte, so that the three share their constants.
        const auto pass = [&](uint32_t n, const uint8_t *tris, uint32_t m, const void *owner)
        {
            return sink.batch(v::kWater | (n - 1u) << 8, consts, sizeof(consts), tris, m, owner);
        };

        // A group of `m` triangles from `reader` to the GPU: false (nothing sent) when the sink declines the first pass.
        const auto group = [&](int reader, int m) -> bool
        {
            thread_local std::vector<uint8_t> gathered;
            gathered.resize(static_cast<size_t>(m) * 160u);
            const uint8_t *tris = src.span(reader, 10 * m, gathered.data());
            const void *owner = tris != gathered.data() ? src.owner() : nullptr;
            if (!pass(1u, tris, static_cast<uint32_t>(m), owner))
                return false;
            p[30] = p.load(10);
            p[24] = p.load(12);
            p.store(5, p[24]);
            kickPacket(p, sink, 0);
            kickPacket(p, sink, 17);
            // (The sink takes what it took for the first pass: the same size, owner and kick.)
            pass(2u, tris, static_cast<uint32_t>(m), owner);
            kickPacket(p, sink, 14);
            p[29] = p.load(11);
            pass(3u, tris, static_cast<uint32_t>(m), owner);
            p.storeInt(kPassCounter, 1, 2);
            p[24] = p.load(13);
            p.store(5, p[24]);
            kickPacket(p, sink, 0);
            kickPacket(p, sink, 20);
            return true;
        };

        // One triangle by the reference's step, its ten quadwords copied in from the view first.
        const auto step = [&](int reader)
        {
            if (src.view())
            {
                for (int i = 0; i < 10; ++i)
                    std::memcpy(mem + ((reader + i) & 0x3FF) * 16, src.at(reader + i), 16);
                ++st.staged;
            }
            v::waterStep(p, reader);
        };

        int reader = start;
        int n = count(src, reader);
        for (;;)
        {
            // The block's four quadwords go out through the header packet; its first is kept at 13 for the passes' end.
            const v::V block = ldv(src, reader);
            p.store(5, block);
            p.store(13, block);
            for (int i = 1; i < 4; ++i)
                p.store(5 + i, ldv(src, reader + i));
            reader += 4;
            kickPacket(p, sink, 0);
            p.vi11 = p.layout.firstVertex;
            ++st.blocks;
            // The block's first triangle joins the others when the registers the passes' kicks write (the header with
            // VU memory 12, 17, 14, the header, 20) already hold what those kicks leave in them: then it is drawn in the
            // others' state. Else it is a group of its own.
            bool alone = true;
            if (gs.ok && gs.apply(mem, 0))
            {
                GsWrites after = gs;
                p.store(5, p.load(12));
                const bool parsed = after.apply(mem, 0) && after.apply(mem, 17) && after.apply(mem, 14);
                p.store(5, p.load(13));
                if (parsed && after.apply(mem, 0) && after.apply(mem, 20))
                {
                    alone = false;
                    for (int r = 0; r < 256 && !alone; ++r)
                        if (after.known[r] && (!gs.known[r] || gs.value[r] != after.value[r]))
                            alone = true;
                    gs = after;
                }
                else
                    gs.ok = false;
            }
            for (bool first = true; n > 0; first = false)
            {
                int m = 0;
                const bool every = g_everyTriangleOnGpu.load(std::memory_order_relaxed);
                if (reader != lastTri || every)
                {
                    m = first && alone ? 1 : n;
                    if (!every && lastTri >= reader && lastTri < reader + 10 * m)
                        m = (lastTri - reader) / 10;
                    m = m < kMaxGroup ? m : kMaxGroup;
                }
                if (m > 0 && group(reader, m))
                {
                    st.in += static_cast<uint32_t>(m);
                    st.gpu += static_cast<uint32_t>(m);
                    if (every && lastTri >= reader && lastTri < reader + 10 * m)
                    {
                        const MuteKicks quiet(p);
                        step(lastTri);
                    }
                    reader += 10 * m;
                    n -= m;
                    continue;
                }
                for (int t = m > 0 ? m : 1; t > 0; --t, --n, reader += 10)
                {
                    ++st.in;
                    ++(reader == lastTri ? st.lastSteps : st.hard);
                    step(reader);
                }
            }
            n = count(src, reader);
            if (n == 0)
                break;
        }
        std::memcpy(vf, p.r, sizeof(p.r));
        return true;
    }
}
