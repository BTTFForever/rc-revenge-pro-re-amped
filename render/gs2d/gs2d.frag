#version 450
// render/gs2d (renderer plan P1 step 7; RENDERER_2D_DESIGN.md sections 4-7): the software GS's per-pixel arithmetic
// (runtime gs_cpu_raster.cpp DrawTriangleFast, gs_triangle_rules.h, gs_cpu_raster_inline.h) for one primitive record,
// in the reference's operation order: coverage and weights from the edge functions in doubles, Z, colour, texture
// coordinates, bilinear filter, texture function, alpha test, the source term of the fixed-function blend, depth.
// Every float result is `precise` (no contraction), as the reference is built with -ffp-contract=off.
// Records: Gs2dPrim (gs2d_vk.h), 44 words. Bind group 1 slot 0: the records (binding 16); group 2: the texture
// (slot 1, binding 17) and a sampler (slot 1, binding 33; texelFetch only, no filtering by the GPU).
// GS2D_PROBE (test T7): no alpha test or blend; writes the bits of the weights and 1/Q, or of uf, vf, fu, fv.
// GS2D_DSTREAD (batch 4b, RENDERER_2D_DESIGN.md 18): the exact blend. The destination is read as an input attachment
// (colour attachment 0 under dynamic rendering local read; bind group 0 slot 0, binding 16) and the GS rule is computed
// in integers; one colour output, the pipeline's blend disabled. Gs2dVk issues a by-region barrier before each group of
// primitives that cannot overlap, so the read sees every earlier write.
layout(std430, set = 1, binding = 16) readonly buffer Prims { uint w[]; } prims;
layout(set = 2, binding = 17) uniform texture2D uTex;
layout(set = 2, binding = 33) uniform sampler uSampler;
layout(location = 0) flat in uint vPrim;
#ifdef GS2D_SCALED
// (Vulkan R4, the enhanced picture; gs2d.vert) The targets are the picture at the window's size: coverage is the
// GPU's, the weights are its barycentric interpolation, and everything after them is the same arithmetic. The texture
// filter options (ps2_display_options.h, as the GL path's): record word 40 bits 8-9: 1 sharp bilinear, 2 footprint
// sampling with up to (bits 10-14) bilinear taps; the record's linear bit already says nearest or bilinear.
layout(location = 1) noperspective in vec3 vBary;
#endif
#ifdef GS2D_PROBE
layout(location = 0) out uvec4 outProbe;
#elif defined(GS2D_DSTREAD)
layout(input_attachment_index = 0, set = 0, binding = 16) uniform subpassInput uDst;
layout(location = 0) out vec4 out0;
#else
layout(location = 0, index = 0) out vec4 out0;
layout(location = 0, index = 1) out vec4 out1;
#endif

uint W(uint i) { return prims.w[vPrim * 44u + i]; }
int Wi(uint i) { return int(W(i)); }
float Wf(uint i) { return uintBitsToFloat(W(i)); }
uint ch(uint c, uint k) { return (c >> (8u * k)) & 0xFFu; }

// The reference's round half up of the bilinear value (ExactLround on values in 0..255).
int roundHalfUp(precise float v)
{
    int t = int(v);
    precise float f = v - float(t);
    if (v >= 0.0)
    {
        if (f >= 0.5)
            t += 1;
    }
    else if (f <= -0.5)
        t -= 1;
    return t;
}

// (step 8 batch 2) float to int as the reference's x86 build converts it (cvttss2si): 0x80000000 for NaN and anything
// outside the int range (the GPU's int() saturates or is undefined there). PATH1's clipped triangles reach 1e10.
int cvtt(float v)
{
    return (v >= -2147483648.0 && v < 2147483648.0) ? int(v) : int(0x80000000u);
}

// The reference's ExactLround then int, for a bilinear value: beyond 2^23 (or NaN) std::lround's long, its low 32 bits
// kept (0 for NaN, infinities and beyond 2^63). The float is an integer there: its 24 bits shifted up, exactly, and without
// a double, which not every device has (Intel Arc).
int exactLroundInt(precise float v)
{
    if (!(abs(v) < 8388608.0))
    {
        if (!(abs(v) < 9223372036854775808.0))
            return 0;
        const uint bits = floatBitsToUint(v);
        const uint shift = ((bits >> 23) & 0xFFu) - 150u; // 0 to 39
        const uint low = shift < 32u ? ((bits & 0x7FFFFFu) | 0x800000u) << shift : 0u;
        return int((bits >> 31) != 0u ? 0u - low : low);
    }
    return roundHalfUp(v);
}

int wrapCoord(int c, int size, uint mode, int mn, int mx)
{
    if (mode == 0u)
        return int(uint(c) & uint(size - 1));
    if (mode == 1u)
        return clamp(c, 0, size - 1);
    if (mode == 2u)
        return min(max(c, mn), mx);
    return int((uint(c) & uint(mn)) | uint(mx));
}

uvec4 texel(int u, int v)
{
    if ((W(40u) & 4u) != 0u) // planted fault: the fetch one row down
        v += 1;
    const vec4 t = texelFetch(sampler2D(uTex, uSampler), ivec2(u, v), 0);
    return uvec4(t * 255.0 + 0.5);
}

uint lerpChannel(uint c00, uint c10, uint c01, uint c11, float fu, float fv)
{
    precise float top = float(c00) + (float(c10) - float(c00)) * fu;
    precise float bot = float(c01) + (float(c11) - float(c01)) * fu;
    precise float v = top + (bot - top) * fv;
    return uint(clamp(exactLroundInt(v), 0, 255));
}

bool alphaPass(uint atst, uint aref, uint as)
{
    switch (atst)
    {
    case 0u: return false;
    case 1u: return true;
    case 2u: return as < aref;
    case 3u: return as <= aref;
    case 4u: return as == aref;
    case 5u: return as >= aref;
    case 6u: return as > aref;
    default: return as != aref;
    }
}

// ALPHA's source-only part ((A - B) * C >> 7) + D with Cd = 0 (gs_plan.cpp gsSourcePart).
int sourcePart(uint abcd, uint fix, int cs, int as)
{
    const uint asel = abcd & 3u, bsel = (abcd >> 2) & 3u, csel = (abcd >> 4) & 3u, dsel = (abcd >> 6) & 3u;
    const int a = asel == 0u ? cs : 0;
    const int b = bsel == 0u ? cs : 0;
    const int d = dsel == 0u ? cs : 0;
    const int c = csel == 0u ? as : csel == 2u ? int(fix) : 0;
    return ((a - b) * c >> 7) + d;
}

// A coefficient (GsCoef) times 128 for F: 0, 128, F, 128 - F, F (-F), ...
uint coef128(uint coef, uint f)
{
    switch (coef)
    {
    case 0u: return 0u;
    case 1u: return 128u;
    case 2u: return f;
    case 3u: return 128u - f;
    case 4u: return f;
    case 7u: return 128u;
    default: return 0u;
    }
}

#ifdef GS2D_SCALED
// Four texels blended at the texel coordinate uv (the GS's bilinear without its rounding), 0..255 a channel.
vec4 bilinearAt(vec2 uv, int sw, int sh, uint wu, uint wv, int minU, int maxU, int minV, int maxV)
{
    const vec2 f = uv - 0.5;
    const vec2 fl = floor(f);
    const ivec2 i = ivec2(cvtt(fl.x), cvtt(fl.y));
    const vec2 w = f - fl;
    const int u0 = wrapCoord(i.x, sw, wu, minU, maxU), u1 = wrapCoord(i.x + 1, sw, wu, minU, maxU);
    const int v0 = wrapCoord(i.y, sh, wv, minV, maxV), v1 = wrapCoord(i.y + 1, sh, wv, minV, maxV);
    return mix(mix(vec4(texel(u0, v0)), vec4(texel(u1, v0)), w.x), mix(vec4(texel(u0, v1)), vec4(texel(u1, v1)), w.x), w.y);
}

// Sharp bilinear (the GL path's): inside a texel the coordinate is held at the texel's centre, and only the last screen
// pixel before a texel edge blends the two texels. Minified, plain bilinear.
vec2 sharpBilinear(vec2 uv, vec2 dx, vec2 dy)
{
    const vec2 texelsPerPixel = max(abs(dx) + abs(dy), vec2(1e-6));
    const vec2 pixelsPerTexel = max(1.0 / texelsPerPixel, vec2(1.0));
    const vec2 f = uv - 0.5;
    const vec2 i = floor(f);
    const vec2 w = clamp((f - i - 0.5) * pixelsPerTexel + 0.5, 0.0, 1.0);
    return i + w + 0.5;
}

// Footprint sampling (the GL path's): the pixel's footprint in the texture (its two derivative vectors) covered by a
// grid of bilinear taps, up to `taps` of them, more along the longer axis.
vec4 footprintSample(vec2 uv, vec2 dx, vec2 dy, float taps, int sw, int sh, uint wu, uint wv, int minU, int maxU, int minV, int maxV)
{
    const float lx = length(dx), ly = length(dy);
    const vec2 major = lx >= ly ? dx : dy, minor = lx >= ly ? dy : dx;
    const float n = clamp(ceil(max(lx, ly) - 0.01), 1.0, taps);
    const float m = clamp(ceil(min(lx, ly) - 0.01), 1.0, max(1.0, floor(taps / n)));
    if (!(n * m > 1.0))
        return bilinearAt(uv, sw, sh, wu, wv, minU, maxU, minV, maxV);
    vec4 sum = vec4(0.0);
    for (float j = 0.0; j < m; j += 1.0)
        for (float i = 0.0; i < n; i += 1.0)
            sum += bilinearAt(uv + major * ((i + 0.5) / n - 0.5) + minor * ((j + 0.5) / m - 0.5), sw, sh, wu, wv, minU, maxU, minV, maxV);
    return sum / (n * m);
}
#endif

#if defined(GS2D_SCALED) && !defined(GS2D_DSTREAD) && !defined(GS2D_PROBE)
#define GS2D_LEAN
// The same integers without leaving floats (NOTES.md "The pixel shader in floats"): a conversion costs a graphics card
// several additions, and a filtered pixel had over sixty. Adding and taking away 1.5 * 2^23 rounds a float to the nearest
// integer; every value below is an integer of at most 24 bits, so each step is exact. Checked against the integer
// rules for every float from 0 to 255 and every product.
vec4 nearestOf(precise vec4 v)
{
    precise vec4 up = v + 12582912.0;
    precise vec4 n = up - 12582912.0;
    return n;
}
// x >> 7 (the floor) for an integer x of at most 17 bits and a sign.
vec4 shift7(vec4 x)
{
    precise vec4 v = (x - 63.5) * 0.0078125;
    return nearestOf(v);
}
vec4 texelF(int u, int v) { return nearestOf(texelFetch(sampler2D(uTex, uSampler), ivec2(u, v), 0) * 255.0); }
// wrapCoord for a coordinate and the next one: the mode is looked at once.
ivec2 wrapPair(int c, int size, uint mode, int mn, int mx)
{
    const int mask = mode == 0u ? size - 1 : mode == 3u ? mn : -1;
    const int lo = mode < 2u ? 0 : mode == 2u ? mn : int(0x80000000u), hi = mode < 2u ? size - 1 : mode == 2u ? mx : 0x7FFFFFFF;
    const ivec2 v = min(max(ivec2(c, c + 1) & mask, lo), hi);
    return mode == 3u ? v | mx : v;
}
#endif

void main()
{
    const uint flags = W(35u);
    const ivec2 px = ivec2(gl_FragCoord.xy);
    uvec4 vc;   // vertex colour (interpolated or flat)
    uint zu;
    precise float w0 = 0.0, w1 = 0.0, w2 = 0.0, invQ = 0.0, uf = 0.0, vf = 0.0, fu = 0.0, fv = 0.0;
    int iu = 0, iv = 0;
    const uint test = W(37u);
    const bool tme = (flags & 4u) != 0u;
    const bool linear = ((test >> 15) & 1u) != 0u;
#ifdef GS2D_SCALED
    const uint filt = (W(40u) >> 8) & 3u;
    vec2 uvDx = vec2(0.0), uvDy = vec2(0.0);
#endif
    if ((flags & 1u) != 0u)
    {
        const uint c = W(8u);
        vc = uvec4(ch(c, 0u), ch(c, 1u), ch(c, 2u), ch(c, 3u));
        zu = W(20u);
    }
    else
    {
#ifdef GS2D_SCALED
        w0 = vBary.x;
        w1 = vBary.y;
        w2 = vBary.z;
#else
        // 6.2: e_i = a_i * 16x + b_i * 16y + c_i, exact in doubles; the reference's coverage test; w_i = float(e_i / area).
        const double invArea = packDouble2x32(uvec2(W(21u), W(22u)));
        double e[3];
        precise float wv[3];
        for (uint i = 0u; i < 3u; ++i)
        {
            const double c = packDouble2x32(uvec2(W(29u + 2u * i), W(30u + 2u * i)));
            precise double ei = double(Wi(23u + i)) * double(px.x * 16) + double(Wi(26u + i)) * double(px.y * 16) + c;
            e[i] = ei;
            const double bias = double((flags >> (8u + i)) & 1u);
            if (!(ei + bias > 0.0lf))
                discard;
            precise double we = ei * invArea;
            wv[i] = float(we);
        }
        w0 = wv[0];
        w1 = wv[1];
        w2 = wv[2];
#endif
#ifndef GS2D_SCALED
        // Z: z0 + (z1 - z0) * w1 + (z2 - z0) * w2 in doubles, the vertex Z a float of the integer.
        const double z0 = double(float(W(18u))), z1 = double(float(W(19u))), z2 = double(float(W(20u)));
        precise double zd = z0 + (z1 - z0) * double(w1) + (z2 - z0) * double(w2);
        zu = uint(clamp(zd + 0.5lf, 0.0lf, 4294967295.0lf));
#endif
        const uint c0 = W(6u), c1 = W(7u), c2 = W(8u);
        if ((flags & 2u) != 0u)
        {
            for (uint k = 0u; k < 4u; ++k)
            {
                precise float v = float(ch(c0, k)) * w0 + float(ch(c1, k)) * w1 + float(ch(c2, k)) * w2;
                vc[k] = uint(clamp(int(v), 0, 255));
            }
        }
        else
            vc = uvec4(ch(c2, 0u), ch(c2, 1u), ch(c2, 2u), ch(c2, 3u));
        if (tme)
        {
            const float texW = float(1u << ((test >> 20) & 15u)), texH = float(1u << ((test >> 24) & 15u));
            if ((flags & 8u) != 0u)
            {
                // FST (not used by RC's 2D packet): UV in 1/16 texel, interpolated and truncated to 16 bits.
                precise float iuf = float(W(9u) & 0xFFFFu) * w0 + float(W(10u) & 0xFFFFu) * w1 + float(W(11u) & 0xFFFFu) * w2;
                precise float ivf = float(W(9u) >> 16) * w0 + float(W(10u) >> 16) * w1 + float(W(11u) >> 16) * w2;
                uf = float(uint(iuf) & 0xFFFFu) / 16.0;
                vf = float(uint(ivf) & 0xFFFFu) / 16.0;
            }
            else
            {
                precise float is = Wf(9u) * w0 + Wf(10u) * w1 + Wf(11u) * w2;
                precise float it = Wf(12u) * w0 + Wf(13u) * w1 + Wf(14u) * w2;
                precise float iq = Wf(15u) * w0 + Wf(16u) * w1 + Wf(17u) * w2;
                const float q = abs(iq) > 1.0e-8 ? iq : 1.0;
                // The float division is not correctly rounded on the device (T7: 4% of pixels one ULP off on the RTX
                // 2060); a double division rounded to float is (6.3's fallback).
#ifdef GS2D_SCALED
                invQ = 1.0 / q;
#else
                invQ = float(1.0lf / double(q));
#endif
                precise float u0 = is * invQ;
                uf = u0 * texW;
                precise float v0 = it * invQ;
                vf = v0 * texH;
            }
#ifdef GS2D_SCALED
            uvDx = dFdx(vec2(uf, vf));
            uvDy = dFdy(vec2(uf, vf));
            if (filt == 1u)
            {
                const vec2 sharp = sharpBilinear(vec2(uf, vf), uvDx, uvDy);
                uf = sharp.x;
                vf = sharp.y;
            }
#endif
            if (linear)
            {
                precise float su = uf - 0.5;
                precise float sv = vf - 0.5;
                iu = cvtt(floor(su));
                iv = cvtt(floor(sv));
                fu = su - float(iu);
                fv = sv - float(iv);
            }
            else
            {
                iu = cvtt(uf);
                iv = cvtt(vf);
            }
        }
    }

#ifdef GS2D_PROBE
    if ((flags & (1u << 11)) != 0u)
        outProbe = uvec4(floatBitsToUint(uf), floatBitsToUint(vf), floatBitsToUint(fu), floatBitsToUint(fv));
    else
        outProbe = uvec4(floatBitsToUint(w0), floatBitsToUint(w1), floatBitsToUint(w2), floatBitsToUint(invQ));
#else
    // Texel and texture function (6.3).
    uvec4 src = vc;
#ifdef GS2D_LEAN
    vec4 srcF = vec4(0.0);
    // Not for the filter options and the planted faults (word 40), nor coordinates so far out that they have no fraction.
    const bool lean = tme && linear && (W(40u) & 0x7FFFu) == 0u && abs(uf) < 4194304.0 && abs(vf) < 4194304.0;
    if (lean)
    {
        const ivec2 u = wrapPair(iu, 1 << int((test >> 20) & 15u), (test >> 16) & 3u, int(W(38u) & 0xFFFFu), int(W(38u) >> 16));
        const ivec2 v = wrapPair(iv, 1 << int((test >> 24) & 15u), (test >> 18) & 3u, int(W(39u) & 0xFFFFu), int(W(39u) >> 16));
        const vec4 c00 = texelF(u.x, v.x), c10 = texelF(u.y, v.x), c01 = texelF(u.x, v.y), c11 = texelF(u.y, v.y);
        precise vec4 top = c00 + (c10 - c00) * fu;
        precise vec4 bot = c01 + (c11 - c01) * fu;
        precise vec4 m = top + (bot - top) * fv;
        // Round half up: the nearest integer, and the next one where a half went down.
        const vec4 n = nearestOf(m);
        precise vec4 rest = m - n;
        const vec4 t = n + vec4(greaterThanEqual(rest, vec4(0.5)));
        const uint tfx = (test >> 12) & 3u;
        const bool tcc = ((test >> 14) & 1u) != 0u;
        const vec4 vcF = vec4(vc);
        if (tfx == 1u)
            srcF = vec4(t.rgb, tcc ? t.a : vcF.a);
        else
        {
            const vec4 lit = min(shift7(t * vcF), vec4(255.0));
            srcF.rgb = tfx != 0u ? min(lit.rgb + vcF.a, vec3(255.0)) : lit.rgb;
            srcF.a = !tcc ? vcF.a : tfx == 0u ? lit.a : tfx == 2u ? min(t.a + vcF.a, 255.0) : t.a;
        }
        src = uvec4(srcF);
    }
    else
#endif
    if (tme)
    {
        const int sw = 1 << int((test >> 20) & 15u), sh = 1 << int((test >> 24) & 15u);
        const uint wu = (test >> 16) & 3u, wv = (test >> 18) & 3u;
        const int minU = int(W(38u) & 0xFFFFu), maxU = int(W(38u) >> 16), minV = int(W(39u) & 0xFFFFu), maxV = int(W(39u) >> 16);
        uvec4 t;
#ifdef GS2D_SCALED
        if (linear && filt == 2u)
        {
            const vec4 c = footprintSample(vec2(uf, vf), uvDx, uvDy, float((W(40u) >> 10) & 31u), sw, sh, wu, wv, minU, maxU, minV, maxV);
            t = uvec4(clamp(c + 0.5, 0.0, 255.0));
        }
        else
#endif
        if (linear)
        {
            const int u0 = wrapCoord(iu, sw, wu, minU, maxU), u1 = wrapCoord(iu + 1, sw, wu, minU, maxU);
            const int v0 = wrapCoord(iv, sh, wv, minV, maxV), v1 = wrapCoord(iv + 1, sh, wv, minV, maxV);
            const uvec4 c00 = texel(u0, v0), c10 = texel(u1, v0), c01 = texel(u0, v1), c11 = texel(u1, v1);
            for (uint k = 0u; k < 4u; ++k)
                t[k] = lerpChannel(c00[k], c10[k], c01[k], c11[k], fu, fv);
        }
        else
            t = texel(wrapCoord(iu, sw, wu, minU, maxU), wrapCoord(iv, sh, wv, minV, maxV));
        const uint tfx = (test >> 12) & 3u;
        const bool tcc = ((test >> 14) & 1u) != 0u;
        if (tfx == 1u)
            src = uvec4(t.rgb, tcc ? t.a : vc.a);
        else
        {
            src.rgb = min((t.rgb * vc.rgb) >> 7u, uvec3(255u));
            if (tfx != 0u)
                src.rgb = min(src.rgb + uvec3(vc.a), uvec3(255u));
            src.a = !tcc ? vc.a : tfx == 0u ? min((t.a * vc.a) >> 7u, 255u) : tfx == 2u ? min(t.a + vc.a, 255u) : t.a;
        }
    }
#ifdef GS2D_LEAN
    if (!lean)
        srcF = vec4(src);
#endif
    const uint as = src.a;

    // Alpha test (5.2): the part this draw writes.
    const bool pass = alphaPass(test & 7u, (test >> 4) & 0xFFu, as);
    const uint part = (flags >> 4) & 3u;
    if (part == 0u && !pass)
        discard;
    if (part == 2u && pass)
        discard;

#ifdef GS2D_DSTREAD
    // The GS rule (4.1) on the destination as stored: Cv = clamp(((A - B) * C >> 7) + D, 0, 255) per colour channel, A,
    // B, D each Cs, Cd or 0, C As, Ad or FIX, the shift arithmetic (floor) on a signed int. The ALPHA selectors and FIX
    // are the record's (word 36: abcd 24-31, fix 16-23). Alpha is As, but for an alpha-by-blend part (RGB_ONLY without
    // a depth write) a failing pixel keeps the stored alpha.
    const ivec4 cd = ivec4(subpassLoad(uDst) * 255.0 + 0.5);
    const uint blendW = W(36u);
    const uint fixR = (blendW >> 16) & 0xFFu, abcdR = blendW >> 24;
    const uint asel = abcdR & 3u, bsel = (abcdR >> 2) & 3u, csel = (abcdR >> 4) & 3u, dsel = (abcdR >> 6) & 3u;
    const int cf = csel == 0u ? int(as) : csel == 1u ? cd.a : int(fixR);
    ivec3 cv;
    for (uint k = 0u; k < 3u; ++k)
    {
        const int cs = int(src[k]);
        const int va = asel == 0u ? cs : asel == 1u ? cd[k] : 0;
        const int vb = bsel == 0u ? cs : bsel == 1u ? cd[k] : 0;
        const int vd = dsel == 0u ? cs : dsel == 1u ? cd[k] : 0;
        cv[k] = clamp((((va - vb) * cf) >> 7) + vd, 0, 255);
    }
    const int outA = (part == 3u && !pass) ? cd.a : int(as);
    out0 = vec4(vec3(cv) / 255.0, float(outA) / 255.0);
#else
    // Source term and destination factor (4.2, 4.3).
    const uint blend = W(36u);
    const uint term = blend & 3u, factor = (blend >> 2) & 3u, ks = (blend >> 4) & 15u, kd = (blend >> 8) & 15u;
    const uint config = (blend >> 12) & 3u, fix = (blend >> 16) & 0xFFu, abcd = blend >> 24;
    const uint f = factor == 1u ? as : fix;
    vec3 a;
    vec3 d;
#ifdef GS2D_LEAN
    if (term == 0u)
    {
        // sourcePart for the three channels.
        const float ab = ((abcd & 3u) == 0u ? 1.0 : 0.0) - (((abcd >> 2) & 3u) == 0u ? 1.0 : 0.0);
        const uint csel = (abcd >> 4) & 3u;
        const float c = csel == 0u ? srcF.a : csel == 2u ? float(fix) : 0.0;
        vec3 p3 = (abcd >> 6) == 0u ? srcF.rgb : vec3(0.0);
        if (ab != 0.0)
            p3 += shift7(vec4(srcF.rgb * (ab * c), 0.0)).rgb;
        a = config == 0u ? clamp(p3, vec3(0.0), vec3(255.0)) : config == 1u ? max(p3, vec3(0.0)) : max(-p3, vec3(0.0));
        d = vec3(kd == 1u ? 1.0 : 0.0);
    }
    else
#endif
    if (term == 0u)
    {
        for (uint k = 0u; k < 3u; ++k)
        {
            const int p = sourcePart(abcd, fix, int(src[k]), int(as));
            a[k] = float(config == 0u ? clamp(p, 0, 255) : config == 1u ? max(p, 0) : max(-p, 0));
        }
        d = vec3(kd == 1u ? 1.0 : 0.0);
    }
    else
    {
        const uint n = coef128(ks, f);
        const bool biasOn = (flags & (1u << 6)) != 0u;
        const bool biasAlways = (W(40u) & 2u) != 0u; // planted fault
        for (uint k = 0u; k < 3u; ++k)
        {
            precise float lv = float(src[k] * n) / 128.0;
            if (config == 2u)
            {
                if (biasOn)
                    lv = lv + 127.0 / 256.0;
            }
            else if (biasOn && (2u * src[k] * n >= 127u || biasAlways))
                lv = lv - 127.0 / 256.0;
            a[k] = lv;
        }
        d = vec3(float(coef128(kd, f)) / 128.0);
    }
    out0 = vec4(a / 255.0, float(as) / 255.0);
    out1 = vec4(d, part == 3u ? (pass ? 1.0 : 0.0) : 1.0);
#endif
#endif
#ifndef GS2D_SCALED
    gl_FragDepth = float(min(zu, 0xFFFFFFu)) * (1.0 / 16777216.0);
#endif
}
