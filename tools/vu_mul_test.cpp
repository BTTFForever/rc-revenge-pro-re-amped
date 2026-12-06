// rc_vumul_test: the VU multiply's operands (NOTES.md "Speedometer flash"). The VU has no infinities or NaNs, so a
// word whose exponent is 255 is a large number and zero times it is zero; PS2_VMUL / PS2_VMULQ must give that, and
// leave ordinary products as they were. Build and run: cmake --build build-decomp --target rc_vumul_test, then
// build-decomp/rc_vumul_test (exit code 0 and "ok").
#include "ps2_runtime_macros.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

int g_failures = 0;

__m128 words(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    return _mm_castsi128_ps(_mm_set_epi32(static_cast<int>(d), static_cast<int>(c), static_cast<int>(b), static_cast<int>(a)));
}

void expect(const char *what, __m128 got, __m128 want)
{
    uint32_t g[4], w[4];
    std::memcpy(g, &got, 16);
    std::memcpy(w, &want, 16);
    for (int i = 0; i < 4; ++i)
        if ((g[i] & 0x7fffffffu) != (w[i] & 0x7fffffffu) || ((g[i] ^ w[i]) & 0x80000000u && (w[i] & 0x7fffffffu) != 0u))
        {
            std::printf("FAIL %s lane %d: %08x, expected %08x\n", what, i, g[i], w[i]);
            ++g_failures;
        }
}

// dst = m * v as sceVu0ApplyMatrix does it (decomp/src/vifpk.cpp).
__m128 apply(const float *m, __m128 v)
{
    __m128 acc = PS2_VMUL(_mm_loadu_ps(m), _mm_shuffle_ps(v, v, _MM_SHUFFLE(0, 0, 0, 0)));
    acc = PS2_VADD(acc, PS2_VMUL(_mm_loadu_ps(m + 4), _mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 1, 1, 1))));
    acc = PS2_VADD(acc, PS2_VMUL(_mm_loadu_ps(m + 8), _mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 2, 2, 2))));
    return PS2_VADD(acc, PS2_VMUL(_mm_loadu_ps(m + 12), _mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 3, 3, 3))));
}

} // namespace

int main()
{
    const __m128 zero = _mm_setzero_ps();
    // zero times a word with exponent 255: a small negative integer (0xffffffe9, seen on the stack under the
    // speedometer's corners), the IEEE infinities and NaNs
    const __m128 special = words(0xffffffe9u, 0x7f800000u, 0xff800000u, 0x7fc00000u);
    expect("0 * special", PS2_VMUL(zero, special), zero);
    expect("special * 0", PS2_VMUL(special, zero), zero);
    expect("special * q=0", PS2_VMULQ(special, 0.0f), zero);
    // ordinary products are untouched
    expect("2 * 3", PS2_VMUL(_mm_set1_ps(2.0f), _mm_setr_ps(3.0f, -3.0f, 0.5f, 0.0f)), _mm_setr_ps(6.0f, -6.0f, 1.0f, 0.0f));
    expect("q", PS2_VMULQ(_mm_setr_ps(3.0f, -3.0f, 0.5f, 0.0f), 2.0f), _mm_setr_ps(6.0f, -6.0f, 1.0f, 0.0f));
    // an overflow and a special operand times a number saturate with the product's sign
    const __m128 most = words(0x7f7fffffu, 0xff7fffffu, 0x7f7fffffu, 0xff7fffffu);
    expect("overflow", PS2_VMUL(_mm_setr_ps(1e30f, -1e30f, -1e30f, 1e30f), _mm_setr_ps(1e30f, 1e30f, -1e30f, -1e30f)), most);
    expect("special * 2", PS2_VMUL(words(0x7f800000u, 0xffffffe9u, 0x7fc00000u, 0xff800000u), _mm_set1_ps(2.0f)), most);
    // the speedometer's needle mask: a corner (x, y) with never-set z and w lanes through a rotation about z
    const float c = 0.6f, s = 0.8f;
    const float rotation[16] = {c, s, 0.0f, 0.0f, -s, c, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    uint32_t corner[4];
    const float x = 64.0f, y = -64.0f;
    std::memcpy(&corner[0], &x, 4);
    std::memcpy(&corner[1], &y, 4);
    corner[2] = 0xffffffe9u;
    corner[3] = 0x7f800000u;
    const __m128 turned = apply(rotation, words(corner[0], corner[1], corner[2], corner[3]));
    float out[4];
    _mm_storeu_ps(out, turned);
    if (!(out[0] > 89.5f && out[0] < 89.7f && out[1] > 12.7f && out[1] < 12.9f))
    {
        std::printf("FAIL rotated corner: (%g, %g), expected (89.6, 12.8)\n", static_cast<double>(out[0]), static_cast<double>(out[1]));
        ++g_failures;
    }
    std::printf(g_failures == 0 ? "ok\n" : "%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
