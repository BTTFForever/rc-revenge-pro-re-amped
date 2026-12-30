// num_check: do the number helpers give the same bits on two processors? (ANDROID_DESIGN.md 2.2, stage 1)
//
// Runs every float, vector and integer helper the game leans on over the same pseudo-random and edge operands and
// prints one checksum per operation and rounding mode. Run it on both machines and compare the two outputs:
//   num_check                    all checksums
//   num_check --show <op> [n]    the first n (default 40) operand and result lines of one operation, to find a difference
//   num_check --blocks <op>      the checksums of an operation's 256 blocks
//   num_check --block <op> <b>   the lines of block b
// tools/arm_check/run.sh does both sides.
#include "ps2_runtime_macros.h"
#include "vu_shape.h"
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Q { uint32_t w[4]; };

uint64_t g_rng;
uint64_t next64()
{
    g_rng += 0x9E3779B97F4A7C15ull;
    uint64_t z = g_rng;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

const uint32_t kEdges[] = {
    0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x80800000u, 0x00800001u,
    0x3F800000u, 0xBF800000u, 0x3F7FFFFFu, 0x3F800001u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7F800001u,
    0xFF800001u, 0x7FC00000u, 0xFFC00000u, 0x7FFFFFFFu, 0xFFFFFFFFu, 0x4B000000u, 0xCB000000u, 0x4EFFFFFFu, 0x4F000000u,
    0xCF000000u, 0xCF000001u, 0x4F800000u, 0x5F000000u, 0xDF000000u, 0x3F000000u, 0xBF000000u, 0x40200000u, 0xC0200000u,
    0x0D000000u, 0x0CFFFFFFu, 0x33800000u, 0x7E800000u, 0x7F000000u, 0x1FFFFFFFu, 0x20000000u, 0x01000000u};

uint32_t word()
{
    const uint64_t r = next64();
    const uint32_t v = static_cast<uint32_t>(r);
    switch ((r >> 32) & 15u)
    {
    case 0: case 1: return kEdges[(r >> 40) % (sizeof(kEdges) / 4)];
    case 2: return (v & 0x807FFFFFu);                                   // a denormal
    case 3: return (v & 0x807FFFFFu) | 0x7F000000u;                     // near overflow
    case 4: return (v & 0x80FFFFFFu) | 0x00800000u;                     // near underflow
    case 5: return v;                                                   // anything
    case 6: return static_cast<uint32_t>(static_cast<int32_t>(v) >> 20); // a small integer
    default: return (v & 0x807FFFFFu) | ((100u + (v >> 24) % 56u) << 23); // an ordinary number
    }
}

float f(uint32_t v) { return std::bit_cast<float>(v); }
uint32_t u(float v) { return std::bit_cast<uint32_t>(v); }
__m128 ps(const Q &q) { return _mm_loadu_ps(reinterpret_cast<const float *>(q.w)); }
__m128i si(const Q &q) { return _mm_loadu_si128(reinterpret_cast<const __m128i *>(q.w)); }
Q out(__m128 v) { Q q; _mm_storeu_ps(reinterpret_cast<float *>(q.w), v); return q; }
Q out(__m128i v) { Q q; _mm_storeu_si128(reinterpret_cast<__m128i *>(q.w), v); return q; }
Q out(uint32_t a, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0) { return {{a, b, c, d}}; }
Q out64(int64_t v) { return {{static_cast<uint32_t>(v), static_cast<uint32_t>(static_cast<uint64_t>(v) >> 32), 0, 0}}; }

using Fn = Q (*)(const Q &a, const Q &b, const Q &c);
struct Op { const char *name; Fn fn; bool modes; };

#define F1(name, expr) {#name, [](const Q &qa, const Q &qb, const Q &qc) -> Q { \
    Q r; for (int i = 0; i < 4; ++i) { const float a = f(qa.w[i]), b = f(qb.w[i]), c = f(qc.w[i]); (void)a; (void)b; (void)c; r.w[i] = (expr); } return r; }, true}
// a + b and a * b with a NaN in both operands: Intel keeps the first one's sign, and which is first is the compiler's
// choice, so the result means nothing on the PC either. Such pairs are left out of the checksum.
bool nan2(float a, float b) { return a != a && b != b; }
#define C1(name, x, y, expr) F1(name, nan2(x, y) ? 0u : (expr))
#define V(name, expr) {#name, [](const Q &qa, const Q &qb, const Q &qc) -> Q { \
    const __m128 a = ps(qa), b = ps(qb), c = ps(qc); (void)a; (void)b; (void)c; return out(expr); }, true}
// The bare instructions: a NaN counts as a NaN whatever its sign and payload, which differ between the processors by
// design. Code that keeps a NaN's bits must go through the helpers above, which are compared bit for bit.
#define N(name, expr) {#name, [](const Q &qa, const Q &qb, const Q &qc) -> Q { \
    const __m128 a = ps(qa), b = ps(qb), c = ps(qc); (void)a; (void)b; (void)c; Q r = out(expr); \
    for (uint32_t &w : r.w) if ((w & 0x7FFFFFFFu) > 0x7F800000u) w = 0x7FC00000u; return r; }, true}
#define I(name, expr) {#name, [](const Q &qa, const Q &qb, const Q &qc) -> Q { \
    const __m128i a = si(qa), b = si(qb), c = si(qc); (void)a; (void)b; (void)c; return out(expr); }, false}
#define G(name, modes, ...) {#name, [](const Q &qa, const Q &qb, const Q &qc) -> Q { (void)qa; (void)qb; (void)qc; __VA_ARGS__ }, modes}

using rc::vu1::Fmac;
uint32_t fm(Fmac r) { return u(r.value) ^ (r.negative ? 0x55555555u : 0u); }

const Op kOps[] = {
    // The EE's scalar float unit, as the recompiled code and ee_float use it.
    C1(FPU_ADD_S, a, b, u(FPU_ADD_S(a, b))), F1(FPU_SUB_S, u(FPU_SUB_S(a, b))), C1(FPU_MUL_S, a, b, u(FPU_MUL_S(a, b))),
    F1(FPU_DIV_S, u(FPU_DIV_S(a, b))), F1(FPU_RSQRT_S, u(FPU_RSQRT_S(a, b))), F1(FPU_SQRT_S, u(FPU_SQRT_S(a))),
    F1(FPU_ABS_S, u(FPU_ABS_S(a))), F1(FPU_NEG_S, u(FPU_NEG_S(a))), F1(FPU_CVT_W_S, static_cast<uint32_t>(FPU_CVT_W_S(a))),
    F1(FPU_CVT_S_W, u(FPU_CVT_S_W(static_cast<int32_t>(u(a))))),
    F1(FPU_C, (FPU_C_EQ_S(a, b) ? 1u : 0u) | (FPU_C_OLT_S(a, b) ? 2u : 0u) | (FPU_C_OLE_S(a, b) ? 4u : 0u)),
    C1(FPU_MADD, a, b, u(FPU_ADD_S(c, FPU_MUL_S(a, b)))), C1(FPU_MSUB, a, b, u(FPU_SUB_S(c, FPU_MUL_S(a, b)))),
    F1(ps2_fadd, u(ps2_fadd(a, b))), F1(ps2_fsub, u(ps2_fsub(a, b))), F1(ps2_fmul, u(ps2_fmul(a, b))),
    F1(ps2_fdiv, u(ps2_fdiv(a, b))), F1(ps2_fsqrt, u(ps2_fsqrt(a))), F1(ps2_frsqrt, u(ps2_frsqrt(a, b))),
    // The FPU and VU helpers with flags.
    G(ps2FpuDivide, true, uint32_t s = 0; const float r = ps2FpuDivide(s, f(qa.w[0]), f(qb.w[0])); return out(u(r), s);),
    G(ps2FpuSqrt, true, uint32_t s = 0; const float r = ps2FpuSqrt(s, f(qa.w[0])); return out(u(r), s);),
    G(ps2FpuRsqrt, true, uint32_t s = 0; const float r = ps2FpuRsqrt(s, f(qa.w[0]), f(qb.w[0])); return out(u(r), s);),
    G(ps2VuDivide, true, uint16_t s = 0; const float r = ps2VuDivide(s, f(qa.w[0]), f(qb.w[0])); return out(u(r), s);),
    G(ps2VuSqrt, true, uint16_t s = 0; const float r = ps2VuSqrt(s, f(qa.w[0])); return out(u(r), s);),
    G(ps2VuRsqrt, true, uint16_t s = 0; const float r = ps2VuRsqrt(s, f(qa.w[0]), f(qb.w[0])); return out(u(r), s);),
    // The EE's vector unit in macro mode.
    V(PS2_VADD, PS2_VADD(a, b)), V(PS2_VSUB, PS2_VSUB(a, b)), V(PS2_VMUL, PS2_VMUL(a, b)), N(PS2_VDIV, PS2_VDIV(a, b)),
    V(PS2_VMULQ, PS2_VMULQ(a, f(qb.w[0]))), V(PS2_VMADD, PS2_VADD(c, PS2_VMUL(a, b))), N(PS2_VSQRT, _mm_set1_ps(PS2_VSQRT(f(qa.w[0])))),
    N(PS2_VRSQRT, _mm_set1_ps(PS2_VRSQRT(f(qa.w[0])))), V(ps2_vadd, ps2_vadd(a, b)), V(ps2_vsub, ps2_vsub(a, b)), V(ps2_vmul, ps2_vmul(a, b)),
    // The strict VU1 arithmetic of decomp/vu1 (the lean one has its own test, rc_vu1_test).
    F1(vu1_fadd, fm(rc::vu1::fadd(a, b))), F1(vu1_fsub, fm(rc::vu1::fsub(a, b))), F1(vu1_fmul, fm(rc::vu1::fmul(a, b))),
    F1(vu1_fmadd, fm(rc::vu1::fmadd(c, a, b))), F1(vu1_divide, u(rc::vu1::vuDivide(a, b))), F1(vu1_ftoi0, u(rc::vu1::ftoi0(a))),
    F1(vu1_ftoi4, u(rc::vu1::ftoi4(a))), F1(vu1_itof0, u(rc::vu1::itof0(a))),
    G(vu1_reciprocalLength, true, rc::vu1::V v; for (int i = 0; i < 4; ++i) v.f[i] = f(qa.w[i]); return out(u(rc::vu1::reciprocalLength(v)));),
    F1(vu1_subpix, rc::vu1::subpixCode(a, b, u(rc::vu1::ftoi4(a)), u(rc::vu1::ftoi4(b)))),
    // The instructions the hand-written code uses directly.
    N(mm_add_ps, _mm_add_ps(a, b)), N(mm_sub_ps, _mm_sub_ps(a, b)), N(mm_mul_ps, _mm_mul_ps(a, b)), N(mm_div_ps, _mm_div_ps(a, b)),
    // Under flush to zero Intel returns a denormal as zero here and ARM as it is; only code without that mode uses them.
    G(mm_min_ps, false, return out(_mm_min_ps(ps(qa), ps(qb)));), G(mm_max_ps, false, return out(_mm_max_ps(ps(qa), ps(qb)));), N(mm_sqrt_ss, _mm_sqrt_ss(a)), V(mm_cvttps, _mm_cvttps_epi32(a)),
    V(mm_cvtepi32, _mm_cvtepi32_ps(_mm_castps_si128(a))),
    G(mm_cvttss, true, return out(static_cast<uint32_t>(_mm_cvttss_si32(ps(qa))));),
    V(mm_cmpeq, _mm_cmpeq_ps(a, b)), V(mm_cmplt, _mm_cmplt_ps(a, b)), V(mm_cmple, _mm_cmple_ps(a, b)), V(mm_cmpgt, _mm_cmpgt_ps(a, b)),
    V(mm_cmpge, _mm_cmpge_ps(a, b)), V(mm_cmpnlt, _mm_cmpnlt_ps(a, b)), V(mm_floor, _mm_round_ps(a, _MM_FROUND_TO_NEG_INF | _MM_FROUND_NO_EXC)),
    G(mm_cvtps_pd, true, Q r; _mm_storeu_pd(reinterpret_cast<double *>(r.w), _mm_cvtps_pd(ps(qa))); return r;),
    G(mm_pd, true, const __m128d a = _mm_cvtps_pd(ps(qa)); const __m128d b = _mm_cvtps_pd(ps(qb)); const __m128d c = _mm_cvtps_pd(ps(qc));
        const __m128d s = _mm_sub_pd(_mm_add_pd(_mm_mul_pd(a, b), c), b);
        return out(_mm_movemask_pd(_mm_cmplt_pd(s, a)), _mm_movemask_pd(_mm_cmpgt_pd(s, b)), _mm_movemask_pd(_mm_cmpeq_pd(s, c)), 0);),
    G(mm_movemask, false, return out(_mm_movemask_ps(ps(qa)), _mm_movemask_epi8(si(qa)));),
    V(mm_shuffle, _mm_shuffle_ps(a, b, _MM_SHUFFLE(3, 0, 2, 1))), V(mm_blendv, _mm_blendv_ps(a, b, c)),
    V(mm_mixed, _mm_andnot_ps(a, _mm_or_ps(b, _mm_xor_ps(c, _mm_movelh_ps(a, _mm_movehl_ps(b, c)))))),
    I(PS2_PADDSW, PS2_PADDSW(a, b)), I(PS2_PSUBSW, PS2_PSUBSW(a, b)), I(paddu32, ps2_paddu32(a, b)), I(psubu32, ps2_psubu32(a, b)),
    I(PS2_PMAXW, PS2_PMAXW(a, b)), I(PS2_PMINW, PS2_PMINW(a, b)), I(PS2_PMAXH, PS2_PMAXH(a, b)), I(PS2_PMINH, PS2_PMINH(a, b)),
    I(PS2_PADDH, PS2_PADDH(a, b)), I(PS2_PSUBB, PS2_PSUBB(a, b)), I(PS2_PNOR, PS2_PNOR(a, b)), I(PS2_PCGTW, PS2_PCGTW(a, b)),
    I(PS2_PCGTH, PS2_PCGTH(a, b)), I(PS2_PCGTB, PS2_PCGTB(a, b)), I(PS2_PCEQB, PS2_PCEQB(a, b)), I(PS2_PABSW, PS2_PABSW(a)),
    I(PS2_PABSH, PS2_PABSH(a)), I(PS2_PABSB, PS2_PABSB(a)), I(PS2_PPACW, PS2_PPACW(a, b)), I(PS2_PPACH, PS2_PPACH(a, b)),
    I(PS2_PPACB, PS2_PPACB(a, b)), I(PS2_PEXTLW, PS2_PEXTLW(a, b)), I(PS2_PEXTUW, PS2_PEXTUW(a, b)), I(PS2_PEXTLH, PS2_PEXTLH(a, b)),
    I(PS2_PEXTUH, PS2_PEXTUH(a, b)), I(PS2_PEXTLB, PS2_PEXTLB(a, b)), I(PS2_PEXTUB, PS2_PEXTUB(a, b)), I(PS2_PINTH, PS2_PINTH(a, b)),
    I(PS2_PINTEH, PS2_PINTEH(a, b)), I(PS2_PMADDW, PS2_PMADDW(a, b)), I(PS2_PSLLVW, PS2_PSLLVW(a, b)), I(PS2_PSRLVW, PS2_PSRLVW(a, b)),
    I(PS2_PSRAVW, PS2_PSRAVW(a, b)), I(PS2_PCPYLD, PS2_PCPYLD(a, b)), I(PS2_PEXEH, PS2_PEXEH(a)), I(PS2_PEXEW, PS2_PEXEW(a)),
    I(PS2_PROT3W, PS2_PROT3W(a)), I(PS2_QFSRV, ps2_qfsrv(a, b, static_cast<uint32_t>(qc.w[0]) % 264u)),
    I(PS2_PMFHL_SLW, PS2_PMFHL_SLW(*reinterpret_cast<const uint64_t *>(qa.w), *reinterpret_cast<const uint64_t *>(qb.w))),
    I(PS2_PMFHL_SH, PS2_PMFHL_SH(*reinterpret_cast<const uint64_t *>(qa.w), *reinterpret_cast<const uint64_t *>(qb.w))),
    I(mm_shift16, _mm_add_epi16(_mm_srai_epi16(a, 3), _mm_add_epi16(_mm_slli_epi16(b, 5), _mm_srli_epi16(c, 7)))),
    I(mm_shift32, _mm_add_epi32(_mm_srai_epi32(a, 5), _mm_srli_epi64(_mm_slli_epi64(b, 9), 13))),
    I(mm_mullo, _mm_mullo_epi32(a, b)), I(mm_packs, _mm_packs_epi32(a, b)), I(mm_packus, _mm_packus_epi16(a, b)), I(mm_minu32, _mm_min_epu32(a, b)),
    I(mm_widen, _mm_add_epi32(_mm_cvtepu8_epi32(a), _mm_add_epi32(_mm_cvtepi8_epi32(b), _mm_add_epi32(_mm_cvtepu16_epi32(c), _mm_cvtepi16_epi32(a))))),
    I(mm_bsrli, _mm_bsrli_si128(a, 5)), I(mm_shuffle_epi8, _mm_shuffle_epi8(a, b)), I(mm_blendv8, _mm_blendv_epi8(a, b, c)),
    I(mm_shuf16, _mm_shufflehi_epi16(_mm_shufflelo_epi16(a, _MM_SHUFFLE(0, 3, 1, 2)), _MM_SHUFFLE(2, 1, 3, 0))),
    G(plzcw, false, return out(ps2_plzcw32(qa.w[0]), ps2_plzcw32(qa.w[1]), ps2_clz32(qa.w[2]), 0);),
    // How this compiler and processor turn an out-of-range float into an integer: differs by design between the two,
    // so the game must not depend on it. Not compared (run.sh leaves names starting with "raw_" out).
    F1(raw_f2i, static_cast<uint32_t>(static_cast<int32_t>(a))), F1(raw_f2u, static_cast<uint32_t>(a)),
    G(raw_f2l, false, return out64(static_cast<int64_t>(f(qa.w[0])));),
};

struct Mode { const char *name; uint32_t bits; };
const Mode kModes[] = {{"near", 0}, {"zero", 0x6000u}, {"zero+ftz", 0x6000u | 0x8040u}};
constexpr int kBlocks = 256, kCases = 1024;

uint64_t hashOp(const Op &op, const Mode &mode, int wantBlock, bool blocks, int show)
{
    uint64_t h = 0xCBF29CE484222325ull;
    const uint32_t csr = _mm_getcsr();
    for (int b = 0; b < kBlocks; ++b)
    {
        if (wantBlock >= 0 && b != wantBlock)
            continue;
        g_rng = 0x1234567ull * static_cast<uint64_t>(b + 1);
        uint64_t hb = 0xCBF29CE484222325ull;
        for (int i = 0; i < kCases; ++i)
        {
            Q q[3];
            for (Q &x : q)
                for (uint32_t &w : x.w)
                    w = word();
            _mm_setcsr((csr & ~0xE040u) | mode.bits);
            const Q r = op.fn(q[0], q[1], q[2]);
            _mm_setcsr(csr);
            for (uint32_t w : r.w)
                hb = (hb ^ w) * 0x100000001B3ull;
            if (show > 0 && i < show)
            {
                std::printf("%s %s %d.%d", op.name, mode.name, b, i);
                for (const Q &x : q)
                    std::printf("  %08x %08x %08x %08x", x.w[0], x.w[1], x.w[2], x.w[3]);
                std::printf(" ->  %08x %08x %08x %08x\n", r.w[0], r.w[1], r.w[2], r.w[3]);
            }
        }
        if (blocks)
            std::printf("%s %s block %d %016" PRIx64 "\n", op.name, mode.name, b, hb);
        h = (h ^ hb) * 0x100000001B3ull;
    }
    return h;
}

} // namespace

int main(int argc, char **argv)
{
    const std::string what = argc > 1 ? argv[1] : "";
    for (const Op &op : kOps)
    {
        if (argc > 2 && std::strcmp(argv[2], op.name) != 0)
            continue;
        for (const Mode &mode : kModes)
        {
            if (!op.modes && mode.bits)
                continue;
            if (what == "--show")
                hashOp(op, mode, 0, false, argc > 3 ? std::atoi(argv[3]) : 40);
            else if (what == "--blocks")
                hashOp(op, mode, -1, true, 0);
            else if (what == "--block" && argc > 3)
                hashOp(op, mode, std::atoi(argv[3]), false, kCases);
            else
                std::printf("%-22s %-8s %016" PRIx64 "\n", op.name, mode.name, hashOp(op, mode, -1, false, 0));
        }
    }
    return 0;
}
