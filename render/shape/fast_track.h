#pragma once

// The track program's family (RENDERER_P2_DESIGN.md 4.2): TRdr_VUShapeProg entry 0 (batch 3), EnvRdr_VUShapeProg entries
// 0 and 0x78 and TERdr_VUShapeProg entry 0 (batch 4). The three share the triangle format (ten quadwords: normal and
// winding, three positions, three S T Q with the depth bias in the first w, three colours), setupTriangle, the quick
// path and the clippers; they differ in what happens to the colours and textures between setupTriangle and
// drawTriangle, in the loop over texture blocks, and in a few settings of their ShapeLayout:
//
// | | TRdr | Env | TERdr |
// |---|---|---|---|
// | header packet, constants | 247, always | none, at entry 0 only (0x78: the registers as they are) | 248, always (four quadwords earlier) |
// | texture blocks | runTextureBlocks | its own loop: the first quadword is always a block; quadword 3 takes VF31, with 10.xy in place of xy under the map | runTextureBlocks |
// | depth bias | setupTriangle | setupTriangle | the quick path, after the clip flags |
// | colours | applyTint of the integers | the map off: applyTint of the integers of the floats; on: one tinted colour a block from 10.w * VF31.w | lightCorners: four lights and a colour matrix |
// | textures | as read | the map off: as read; on: from the normal in the colours' fractions and the view direction (environmentCorners) | as read |
// | registers every triangle writes | VF11-VF20, VF25.xyz | the same; under the map VF14-VF19, VF26-VF28 (VF26.w reaches water's packets): the run's last triangle is the step's | the same; every lit triangle VF24-VF30 from VU memory 18-24 (VF25.w, VF26, VF29 reach packets): reloaded after a run whose last lit triangle was fast |
// | wrap of the packet buffer in the quick path | flush after | none | flush after |
//
// Each source instantiates runFamily for its program (fast_trdr.cpp, fast_env.cpp, fast_terdr.cpp).
//
// (R3, NOTES "Vulkan R3: the reader at 120") What a triangle's outcome is computed from is gathered in one place
// (Classifier, from a FastConsts: twenty quadwords constant for the run), so the same transcription classifies a
// triangle inside the run (as before) or ahead of it on a worker thread (classifyFamily, from a prediction of the
// twenty); the run takes a worker's outcomes only when its own twenty are the predicted ones bit for bit.

#include "fast_simd.h"

#include <vector>

namespace rc::shape::detail
{
    enum class Family
    {
        Trdr,
        Env,
        Terdr
    };

    enum Walked
    {
        kWalked,
        kDecline,
        kOutside
    };

    // 4.3: the count walk must stay within the input buffer, or the run is the reference's. It also finds the run's
    // last triangle (Env: an env-mapped run hands it to the step). (Batch 5) Through a view it must also stay inside
    // the view. (R3) `blocks` (or null) receives the texture blocks; `overflow` is set when there are more than
    // `maxBlocks`; `registerBlocks` when a block of GS registers was met.
    template <Family K>
    Walked walkInput(const Src &s, int start, int &lastTri, uint32_t &extent, FastBlock *blocks = nullptr, uint32_t maxBlocks = 0, uint32_t *blockCount = nullptr,
                     uint32_t *triangles = nullptr, bool *registerBlocks = nullptr, bool *overflow = nullptr)
    {
        const int maxIn = static_cast<int>(kMaxRunInput);
        const auto block = [&](int at, int c)
        {
            if (!blocks)
                return;
            if (*blockCount == maxBlocks)
            {
                *overflow = true;
                return;
            }
            blocks[(*blockCount)++] = {static_cast<uint32_t>(at), static_cast<uint32_t>(at + 4), static_cast<uint32_t>(c)};
            *triangles += static_cast<uint32_t>(c);
        };
        int r = start;
        if (!s.holds(r))
            return kOutside;
        int c = count(s, r);
        if constexpr (K == Family::Env)
        {
            // The program's loop: a texture block (whatever its count), its triangles, then register blocks.
            if (c <= 0)
                return kDecline;
            for (;;)
            {
                block(r, c);
                r += 4;
                lastTri = r + 10 * (c - 1);
                r += 10 * c;
                if (r - start >= maxIn)
                    return kDecline;
                if (!s.holds(r))
                    return kOutside;
                c = count(s, r);
                while (c < 0)
                {
                    if (registerBlocks)
                        *registerBlocks = true;
                    r += 1 - c;
                    if (r - start >= maxIn)
                        return kDecline;
                    if (!s.holds(r))
                        return kOutside;
                    c = count(s, r);
                }
                if (c == 0)
                    break;
            }
        }
        else
        {
            // runTextureBlocks
            for (;;)
            {
                while (c < 0)
                {
                    if (registerBlocks)
                        *registerBlocks = true;
                    r += 1 - c;
                    if (r - start >= maxIn)
                        return kDecline;
                    if (!s.holds(r))
                        return kOutside;
                    c = count(s, r);
                    if (c == 0)
                        break;
                }
                if (c <= 0)
                    break;
                block(r, c);
                r += 4 + 10 * c;
                if (r - start >= maxIn)
                    return kDecline;
                if (!s.holds(r))
                    return kOutside;
                c = count(s, r);
            }
        }
        extent = static_cast<uint32_t>(r - start + 1);
        return kWalked;
    }

    // (R3) The twenty quadwords of FastConsts from a run's registers (after its loadConstants) and VU memory. The ones a
    // program's classification does not read are zero, so that a work area of another program there cannot differ.
    template <Family K>
    inline void gatherConsts(const v::V *r, const uint8_t *mem, FastConsts &o)
    {
        static const int regs[8] = {1, 2, 3, 4, 21, 23, 9, 10};
        for (int i = 0; i < 8; ++i)
            std::memcpy(o.q[i], r[regs[i]].f, 16);
        std::memcpy(o.q[8], mem + 11 * 16, 16);
        if constexpr (K == Family::Env)
            std::memcpy(o.q[9], mem + 7 * 16, 4 * 16);
        else
            std::memset(o.q[9], 0, 4 * 16);
        if constexpr (K == Family::Terdr)
            std::memcpy(o.q[13], mem + 18 * 16, 7 * 16);
        else
            std::memset(o.q[13], 0, 7 * 16);
    }

    // What decides a triangle's outcome, from a FastConsts; made and used under the lean mode (v::ScopedMode).
    template <Family K>
    struct Classifier
    {
        __m128 M[4], r21, tint, tintW, one, row0, row1, row2, L[7];
        __m128i kXYZ, kXY, kAll, kZ;
        float nearNeg = 0.0f;
        QuickCtx qc;
        v::V settings{};
        bool envMap = false;
        // Env under the map: per block the colour every corner takes and the intensity (beginBlock).
        __m128i blockColour = _mm_setzero_si128();
        float intensity = 0.0f;
        bool fBias = false, fFused = false, fHardQuick = false;

        void init(const FastConsts &c, const FastOptions &opt)
        {
            constexpr uint32_t prog = K == Family::Trdr ? v::kTrdr : K == Family::Env ? v::kEnv : v::kTerdr;
            const auto q = [&](int i) { return _mm_loadu_ps(reinterpret_cast<const float *>(c.q[i])); };
            for (int i = 0; i < 4; ++i)
                M[i] = q(i);
            r21 = q(4);
            tint = q(8); // applyTint's quadword: nothing in a run writes it
            kXYZ = lanes(7), kXY = lanes(3), kAll = lanes(15), kZ = lanes(4);
            one = _mm_set1_ps(1.0f);
            tintW = _mm_shuffle_ps(tint, tint, 0xFF);
            v::V r23, r9;
            std::memcpy(r23.f, c.q[5], 16);
            std::memcpy(r9.f, c.q[6], 16);
            nearNeg = v::fsub(0.0f, r23.f[2]).value; // setupTriangle's nearTest
            qc.r9 = q(6);
            qc.r10 = q(7);
            {
                const uint32_t wBits = v::bits(r9.f[3]);
                qc.limit = _mm_set1_epi32((wBits & 0x7F800000u) != 0u ? static_cast<int32_t>(wBits & 0x7FFFFFFFu) : 0x007FFFFF); // clip()
            }
            qc.roundX = faultOn(opt, FastFault::RoundX, prog);
            qc.edgeTwo = faultOn(opt, FastFault::EdgeTwo, prog);
            fBias = faultOn(opt, FastFault::Bias, prog), fFused = faultOn(opt, FastFault::Fused, prog), fHardQuick = faultOn(opt, FastFault::HardQuick, prog);
            // Env under the map: the rows and settings of VU memory 7-10 (constant for the run).
            row0 = q(9), row1 = q(10), row2 = q(11);
            std::memcpy(settings.f, c.q[12], 16);
            int16_t mapOn;
            std::memcpy(&mapOn, c.q[12] + 8, 2); // ShapeProgram::loadInt(10, 2)
            envMap = K == Family::Env && mapOn > 0;
            // TERdr: the light registers (lightCorners loads VF24-VF30 from VU memory 18-24 for every lit triangle).
            for (int i = 0; i < 7; ++i)
                L[i] = q(13 + i);
        }

        // Env under the map, at a texture block whose first quadword's w is `w31`: environmentCorners' intensity and the
        // colour every corner of the block takes, tinted (applyTint).
        void beginBlock(float w31)
        {
            intensity = v::fmul(settings.f[3], w31).value;
            const float scaled = v::fmul(v::fadd(0.0f, 127.0f).value, intensity).value;
            const float c = v::ftoi0(scaled < 127.0f ? scaled : 127.0f);
            alignas(16) float col[4];
            for (int l = 0; l < 3; ++l)
            {
                const float acc = v::fmul(v::itof0(c), lane(tint, 3)).value;
                col[l] = v::ftoi0(v::fmadd(acc, lane(tint, l), 1.0f).value);
            }
            col[3] = v::ftoi0(v::fadd(1.0f, 127.0f).value);
            blockColour = _mm_castps_si128(_mm_load_ps(col));
        }

        // The env-mapped corners (environmentCorners): the textures from the normal packed in the colours' fractions and
        // the direction from VF21 to the corner; reciprocalLength as the reference's (scalar).
        void envCorners(Chk &k, const __m128 V[3], const uint8_t *tri, __m128 T[3]) const
        {
            const __m128 half = _mm_set1_ps(0.5f), two = _mm_set1_ps(2.0f), zOne = _mm_set_ps(0.0f, 1.0f, 0.0f, 0.0f);
            float scale[3];
            __m128 n[3];
            for (int c = 0; c < 3; ++c)
            {
                // Only x, y, z reach a texture: the w lanes reach VF26-VF28.w, which the run's last step leaves right.
                const __m128 packed = ldq(tri, 7 + c);
                const __m128 whole = _mm_cvtepi32_ps(ftoi(packed));
                __m128 nn = chk(k, _mm_sub_ps(packed, whole), kXYZ);
                nn = chk(k, _mm_sub_ps(nn, half), kXYZ);
                nn = chk(k, _mm_add_ps(nn, nn), kXYZ);
                __m128 eye = chk(k, _mm_sub_ps(V[c], r21), kXYZ);
                v::V e;
                _mm_storeu_ps(e.f, eye);
                const float rl = v::reciprocalLength(e);
                eye = chk(k, _mm_mul_ps(eye, _mm_set1_ps(rl)), kXYZ);
                nn = chk(k, _mm_mul_ps(nn, nn), kXYZ);
                nn = chk(k, _mm_mul_ps(nn, eye), kXYZ);
                nn = chk(k, _mm_mul_ps(nn, two), kXYZ);
                nn = chk(k, _mm_sub_ps(nn, eye), kXYZ);
                __m128 acc = chk(k, _mm_mul_ps(nn, row0), kXYZ);
                acc = madd(k, acc, nn, row1, kXYZ);
                nn = madd(k, acc, nn, row2, kXYZ);
                nn = sel(chk(k, _mm_add_ps(nn, zOne), kZ), nn, kZ);
                v::V nv;
                _mm_storeu_ps(nv.f, nn);
                scale[c] = v::reciprocalLength(nv);
                n[c] = nn;
            }
            for (int c = 0; c < 3; ++c)
            {
                __m128 nn = chk(k, _mm_mul_ps(n[c], _mm_set1_ps(scale[c])), kXY);
                nn = chk(k, _mm_mul_ps(nn, half), kXY);
                const __m128 st2 = chk(k, _mm_add_ps(nn, half), kXY);
                alignas(16) float t[4];
                _mm_store_ps(t, st2);
                t[2] = 1.0f;
                t[3] = c == 0 ? intensity : 0.0f;
                T[c] = _mm_load_ps(t);
            }
        }

        // One triangle (its ten quadwords at `tri`): its outcome, and for kOutDrawn the packet's nine quadwords in `nine`
        // (16-byte aligned) with `tw` as the three positions' w.
        FastOutcome classify(const uint8_t *tri, uint32_t *nine, const uint32_t tw[3]) const
        {
            Chk k;
            const __m128 N = ldq(tri, 0), T0 = ldq(tri, 4);
            // setupTriangle: the facing test's products, the corners through the matrix, the depth bias
            const __m128 rel = chk(k, _mm_sub_ps(ldq(tri, 1), r21), kXYZ);
            const __m128 d = chk(k, _mm_mul_ps(rel, N), kXYZ);
            const bool setupBias = K != Family::Terdr && !fBias;
            const __m128 bias = _mm_and_ps(_mm_castsi128_ps(kZ), _mm_shuffle_ps(T0, T0, 0xFF));
            __m128 V[3];
            for (int c = 0; c < 3; ++c)
            {
                const __m128 acc = transform4(k, M, ldq(tri, 1 + c), kAll, fFused);
                V[c] = setupBias ? sel(chk(k, _mm_add_ps(acc, bias), kZ), acc, kZ) : acc; // the bias on z only
            }
            alignas(16) float df[4];
            _mm_store_ps(df, d);
            const float facing = sc(k, sc(k, df[0] + df[1]) + df[2]);
            const bool negative = std::signbit(facing);
            const int16_t winding = static_cast<int16_t>(v::bits(lane(N, 3)));
            int behind = 0;
            if (std::signbit(sc(k, nearNeg + lane(V[0], 2))))
                behind |= 128;
            if (std::signbit(sc(k, nearNeg + lane(V[1], 2))))
                behind |= 64;
            if (std::signbit(sc(k, nearNeg + lane(V[2], 2))))
                behind |= 32;
            if (k.any())
                return kOutOdd;
            if (winding == (negative ? 128 : 0))
                return kOutCulled;
            if (behind == 224)
                return kOutAllBehind;
            if (behind != 0 && !fHardQuick)
                return kOutHard;

            // The colours and textures as drawTriangle finds them.
            __m128i colour[3];
            __m128 T[3] = {T0, ldq(tri, 5), ldq(tri, 6)};
            if constexpr (K == Family::Terdr)
            {
                // lightCorners
                for (int c = 0; c < 3; ++c)
                {
                    const __m128 n = ldq(tri, 7 + c);
                    __m128 acc = chk(k, _mm_mul_ps(L[0], splat(n, 0)), kAll);
                    acc = madd(k, acc, L[1], splat(n, 1), kAll);
                    const __m128 value = madd(k, acc, L[2], splat(n, 2), kAll);
                    const __m128 light = _mm_and_ps(_mm_cmpgt_ps(value, _mm_setzero_ps()), value); // value > 0 ? value : +0
                    acc = chk(k, _mm_mul_ps(L[3], splat(light, 0)), kXYZ);
                    acc = madd(k, acc, L[4], splat(light, 1), kXYZ);
                    acc = madd(k, acc, L[5], splat(light, 2), kXYZ);
                    acc = madd(k, acc, L[6], splat(light, 3), kXYZ);
                    colour[c] = ftoi(sel(acc, _mm_set1_ps(127.0f), kXYZ));
                }
            }
            else if (envMap)
            {
                colour[0] = colour[1] = colour[2] = blockColour;
                envCorners(k, V, tri, T);
            }
            else
            {
                // applyTint (Env: of the integers of the colour registers' floats)
                for (int c = 0; c < 3; ++c)
                {
                    const __m128 raw = ldq(tri, 7 + c);
                    __m128i ints = _mm_castps_si128(raw);
                    if constexpr (K == Family::Env)
                    {
                        // ftoi0 on every lane: an infinity or NaN would be the largest value first
                        chk(k, raw, kAll);
                        ints = ftoi(raw);
                    }
                    const __m128 f = _mm_cvtepi32_ps(ints);
                    const __m128 acc = chk(k, _mm_mul_ps(f, tintW), kXYZ);
                    const __m128 r = madd(k, acc, tint, one, kXYZ);
                    colour[c] = _mm_castps_si128(sel(_mm_castsi128_ps(ftoi(r)), _mm_castsi128_ps(ints), kXYZ));
                }
            }

            const float zb = fBias ? 0.0f : lane(T0, 3);
            switch (quickTriangle(k, V, T, colour, tw, qc, K == Family::Terdr ? &zb : nullptr, nine))
            {
            case Quick::Odd: return kOutQuickOdd;
            case Quick::Hard: return kOutQuickHard;
            case Quick::Edge: return kOutEdge;
            case Quick::Drawn: break;
            }
            return kOutDrawn;
        }
    };

    // (R3) The count walk for a worker's task: see planFast.
    template <Family K>
    bool planFamily(uint32_t top, const FastInput &in, FastBlock *blocks, uint32_t maxBlocks, uint32_t &blockCount, uint32_t &triangles, bool &registerBlocks)
    {
        blockCount = 0;
        triangles = 0;
        registerBlocks = false;
        if (!in.count)
            return false;
        int lastTri = -1;
        uint32_t extent = 0;
        bool overflow = false;
        const Walked w = walkInput<K>(Src::of(in), static_cast<int>(top & 0x3FFu), lastTri, extent, blocks, maxBlocks, &blockCount, &triangles, &registerBlocks, &overflow);
        return w == kWalked && !overflow;
    }

    // (R3) The constants a run at `pc` would find: see predictConsts.
    template <Family K>
    void constsFamily(uint32_t pc, const uint8_t *mem, float (*vf)[4], FastConsts &out)
    {
        const v::ShapeLayout &layout = K == Family::Trdr ? v::trdrLayout() : K == Family::Env ? v::envLayout() : v::terdrLayout();
        if (K != Family::Env || pc == 0u)
        {
            // ShapeProgram::loadConstants (vu_shape.cpp), on the caller's registers.
            static const int reg[9] = {1, 2, 3, 4, 9, 10, 21, 22, 23}, quad[9] = {18, 19, 20, 21, 16, 17, 15, 14, 12};
            for (int i = 0; i < 9; ++i)
                std::memcpy(vf[reg[i]], mem + ((quad[i] + layout.constantsOffset) & 0x3FF) * 16, 16);
        }
        static_assert(sizeof(v::V) == 16);
        gatherConsts<K>(reinterpret_cast<const v::V *>(vf), mem, out);
    }

    // (R3) A planned run's triangles classified from `consts`, under the caller's MXCSR with the lean mode on top.
    template <Family K>
    void classifyFamily(const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks, uint32_t blockCount,
                        const FastOptions &opt, uint8_t *outcome, uint32_t *nine)
    {
        const v::ScopedMode mode;
        Classifier<K> cls;
        cls.init(consts, opt);
        FastInput in;
        in.segments = segments;
        in.count = segmentCount;
        const Src src = Src::of(in);
        static const uint32_t noW[3] = {0u, 0u, 0u};
        for (uint32_t b = 0; b < blockCount; ++b)
        {
            const FastBlock &blk = blocks[b];
            if (cls.envMap)
                cls.beginBlock(ldv(src, static_cast<int>(blk.state)).f[3]);
            int reader = static_cast<int>(blk.first);
            for (uint32_t i = 0; i < blk.count; ++i, reader += 10)
            {
                alignas(16) uint8_t gathered[160];
                const FastOutcome o = cls.classify(src.span(reader, 10, gathered), nine, noW);
                *outcome++ = o;
                if (o == kOutDrawn)
                    nine += kNineStride;
            }
        }
    }

    template <Family K>
    bool runFamily(uint8_t *mem, float (*vf)[4], uint32_t pc, uint32_t top, FastSink &sink, FastStats &stats, const FastOptions &opt, const FastInput &in,
                   const FastPre *pre = nullptr)
    {
        constexpr uint32_t prog = K == Family::Trdr ? v::kTrdr : K == Family::Env ? v::kEnv : v::kTerdr;
        FastCounts &st = stats.by[prog];
        // The count walk (walkInput). (Batch 5) Through a view it must also stay inside the view: if it leaves it, the
        // views are materialised and the walk is made again on VU memory.
        const int start = static_cast<int>(top & 0x3FFu);
        int lastTri = -1;
        uint32_t extent = 0;
        Src src = in.count ? Src::of(in) : Src::memory(mem);
        Walked walked = walkInput<K>(src, start, lastTri, extent);
        if (walked == kOutside)
        {
            in.materialise(in.ctx, Materialise::Walk);
            src = Src::memory(mem);
            walked = walkInput<K>(src, start, lastTri, extent);
            pre = nullptr; // (never: a worker's task is made for a walk that stays inside these views)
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
        const v::ShapeLayout &layout = K == Family::Trdr ? v::trdrLayout() : K == Family::Env ? v::envLayout() : v::terdrLayout();
        v::ShapeProgram p(mem, vf, layout, &onKick, &sink);
        p.subpix = opt.subpix;
        p.packetSubFn = &onKickSub;

        // Header packet, then the constants.
        if constexpr (K == Family::Trdr)
        {
            kickPacket(p, sink, 247);
            p.loadConstants();
        }
        else if constexpr (K == Family::Terdr)
        {
            kickPacket(p, sink, 248);
            p.loadConstants();
        }
        else if (pc == 0u)
            p.loadConstants(); // at 0x78 the constants are still in the registers
        const bool envMap = K == Family::Env && p.loadInt(10, 2) > 0;
        if (envMap)
            ++st.envRuns;

        // (R3) What the triangles' outcomes are computed from, and whether a worker computed them from the same.
        FastConsts consts;
        gatherConsts<K>(p.r, mem, consts);
        bool usePre = false;
        if (pre)
        {
            usePre = std::memcmp(&consts, &pre->consts, sizeof(consts)) == 0;
            ++(usePre ? st.preRuns : st.preRejected);
        }
        Classifier<K> cls;
        if (!usePre)
            cls.init(consts, opt);
        uint32_t ordinal = 0;                         // the triangle's number in the run (the worker's order)
        uint32_t *preNine = usePre ? pre->nine : nullptr; // the next drawn triangle's quadwords

        const uint32_t tw[3] = {v::bits(p.r[layout.quickTemp[0]].f[3]), v::bits(p.r[layout.quickTemp[1]].f[3]), v::bits(p.r[layout.quickTemp[2]].f[3])};
        const bool fLast = faultOn(opt, FastFault::LastStep, prog), fLit = faultOn(opt, FastFault::LitRegs, prog);
        const bool fViewHard = faultOn(opt, FastFault::ViewHard, prog), fKickCut = faultOn(opt, FastFault::KickCut, prog);
        // (Batch 5) Before anything reads the input from VU memory: the views copied in, and the input read there from then on.
        const auto materialise = [&](Materialise why)
        {
            if (!src.view())
                return;
            in.materialise(in.ctx, why);
            src = Src::memory(mem);
        };

        const v::V settings = p.load(10); // Env under the map: constant for the run
        bool lit = false; // TERdr: a fast triangle was lit since the registers were last the program's
        const auto relight = [&]
        {
            if (lit && !fLit)
                for (int i = 0; i < 7; ++i)
                    p.r[24 + i] = p.load(18 + i);
            lit = false;
        };

        // One triangle at `reader`: true when the path drew it or found that it draws nothing; false: the step's.
        const auto fast = [&](int reader) -> bool
        {
            ++st.in;
            alignas(16) uint32_t local[kNineStride];
            uint32_t *nine = local;
            FastOutcome o;
            if (usePre)
            {
                o = static_cast<FastOutcome>(pre->outcome[ordinal]);
                nine = preNine;
                if (o == kOutDrawn)
                    preNine += kNineStride;
            }
            else
            {
                alignas(16) uint8_t gathered[160];
                o = cls.classify(src.span(reader, 10, gathered), local, tw); // the triangle's ten quadwords
            }
            if (o == kOutOdd)
            {
                ++st.odd;
                return false;
            }
            if (o == kOutCulled)
            {
                ++st.culled;
                return true;
            }
            if constexpr (K == Family::Terdr)
                lit = true; // lightCorners runs for every triangle that faces the viewer
            switch (o)
            {
            case kOutAllBehind: ++st.allBehind; return true;
            case kOutHard: return false;
            case kOutQuickOdd: ++st.odd; return false;
            case kOutQuickHard: return false;
            case kOutEdge: ++st.edge; return true;
            default: break;
            }
            emitQuick(p, sink, st, nine, usePre ? tw : nullptr);
            return true;
        };

        const auto step = [&](int reader)
        {
            // (Batch 5) The step reads the triangle's ten quadwords from VU memory (setupTriangle: reader to reader + 9,
            // into registers) and nothing else of the input: those are copied in from the view, which stays pending (its
            // bytes there are the same).
            if (src.view() && !fViewHard)
            {
                for (int i = 0; i < 10; ++i)
                    std::memcpy(mem + ((reader + i) & 0x3FF) * 16, src.at(reader + i), 16);
                ++st.staged;
            }
            if constexpr (K == Family::Trdr)
                v::trdrStep(p, reader);
            else if constexpr (K == Family::Env)
                v::envStep(p, reader, envMap);
            else
            {
                relight();
                v::terdrStep(p, reader);
            }
        };

        int reader = start;
        if constexpr (K == Family::Env)
        {
            // The program's loop (env_shape.cpp body).
            int n = count(src, reader);
            for (;;)
            {
                // Four quadwords of texture state go out through a packet at the start of VU memory.
                p.r[31] = ldv(src, reader);
                if (envMap)
                {
                    p.r[31].f[0] = settings.f[0];
                    p.r[31].f[1] = settings.f[1];
                    if (!usePre)
                        cls.beginBlock(p.r[31].f[3]);
                }
                p.store(3, p.r[31]);
                for (int i = 1; i < 4; ++i)
                    p.store(3 + i, ldv(src, reader + i));
                reader += 4;
                kickPacket(p, sink, 0, fKickCut);
                p.vi11 = 26;
                ++st.blocks;
                if (((opt.gpuPrograms >> v::kEnv) & 1u) && n > 0)
                {
                    // (Way B6) The block's triangles to the GPU as TRdr's, but for an env-mapped run's last one (its step
                    // leaves VF26-VF28 as the program does). Under the map the constants carry the block's VF31.w (the
                    // intensity's factor) in quadword 13, which the Env program does not otherwise use.
                    int m = n;
                    const bool hasLast = envMap && !fLast && lastTri >= reader && lastTri < reader + 10 * n;
                    const bool mute = hasLast && g_everyTriangleOnGpu.load(std::memory_order_relaxed);
                    if (hasLast && !mute)
                        m = (lastTri - reader) / 10;
                    if (m > 0)
                    {
                        thread_local std::vector<uint8_t> gathered;
                        gathered.resize(static_cast<size_t>(m) * 160u);
                        const uint8_t *tris = src.span(reader, 10 * m, gathered.data());
                        const void *owner = tris != gathered.data() ? src.owner() : nullptr;
                        FastConsts blockConsts = consts;
                        std::memset(blockConsts.q[13], 0, 16);
                        if (envMap)
                            std::memcpy(blockConsts.q[13], &p.r[31].f[3], 4);
                        if (sink.batch(v::kEnv, blockConsts.q[0], 320u, tris, static_cast<uint32_t>(m), owner))
                        {
                            if (usePre)
                                for (int t = 0; t < m; ++t)
                                    if (pre->outcome[ordinal + static_cast<uint32_t>(t)] == kOutDrawn)
                                        preNine += kNineStride;
                            st.in += static_cast<uint32_t>(m);
                            st.gpu += static_cast<uint32_t>(m);
                            reader += 10 * m;
                            ordinal += static_cast<uint32_t>(m);
                            n -= m;
                            if (mute)
                            {
                                const MuteKicks quiet(p);
                                step(lastTri);
                            }
                        }
                    }
                }
                for (; n != 0; --n, reader += 10, ++ordinal)
                {
                    if (envMap && reader == lastTri && !fLast)
                    {
                        // The run's last triangle: its step leaves VF26-VF28 (and the rest) as the program does.
                        ++st.in;
                        ++st.lastSteps;
                        if (usePre && pre->outcome[ordinal] == kOutDrawn)
                            preNine += kNineStride; // the worker classified it like the others
                        step(reader);
                    }
                    else if (!fast(reader))
                    {
                        ++st.hard;
                        step(reader);
                    }
                }
                // A negative count is a block of GS registers: kick it and step over it.
                n = count(src, reader);
                while (n < 0)
                {
                    materialise(Materialise::Block);
                    kickPacket(p, sink, reader + 1);
                    reader += 1 - n;
                    n = count(src, reader);
                }
                if (n == 0)
                    break;
            }
        }
        else
        {
            // runTextureBlocks
            int n = count(src, reader);
            for (;;)
            {
                bool end = false;
                while (n < 0)
                {
                    materialise(Materialise::Block);
                    kickPacket(p, sink, reader + 1);
                    reader += 1 - n;
                    n = count(src, reader);
                    if (n == 0)
                    {
                        end = true;
                        break;
                    }
                }
                if (end || n == 0)
                    break;
                for (int i = 0; i < 4; ++i)
                    p.store(3 + i, ldv(src, reader + i));
                reader += 4;
                kickPacket(p, sink, 0, fKickCut);
                p.vi11 = layout.firstVertex;
                ++st.blocks;
                if ((K == Family::Trdr || K == Family::Terdr) && ((opt.gpuPrograms >> prog) & 1u) && n > 0)
                {
                    // (Way B) The block's triangles to the GPU in one piece: in place when they lie in one piece
                    // (nearly always), else gathered (the input wraps at the end of VU memory or lies in two views).
                    thread_local std::vector<uint8_t> gathered;
                    gathered.resize(static_cast<size_t>(n) * 160u);
                    const uint8_t *tris = src.span(reader, 10 * n, gathered.data());
                    // (Way B2) In place in a kept mesh: named, not copied.
                    const void *owner = tris != gathered.data() ? src.owner() : nullptr;
                    if (sink.batch(prog, consts.q[0], 320u, tris, static_cast<uint32_t>(n), owner))
                    {
                        if constexpr (K == Family::Terdr)
                        {
                            // (Way B4) lightCorners loads VF24-VF30 for every triangle that faces the viewer: lit when
                            // one of the block's does (from the last, which nearly always does).
                            for (int t = n - 1; t >= 0 && !lit; --t)
                            {
                                alignas(16) uint32_t scratch[kNineStride];
                                const FastOutcome o = cls.classify(tris + static_cast<size_t>(t) * 160u, scratch, tw);
                                lit = o != kOutCulled;
                            }
                        }
                        st.in += static_cast<uint32_t>(n);
                        st.gpu += static_cast<uint32_t>(n);
                        reader += 10 * n;
                        ordinal += static_cast<uint32_t>(n);
                        n = 0;
                    }
                }
                for (; n != 0; --n, reader += 10, ++ordinal)
                    if (!fast(reader))
                    {
                        ++st.hard;
                        step(reader);
                    }
                n = count(src, reader);
            }
        }
        if constexpr (K == Family::Terdr)
            relight();
        std::memcpy(vf, p.r, sizeof(p.r));
        return true;
    }
}
