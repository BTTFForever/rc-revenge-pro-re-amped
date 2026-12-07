// GOW-Port: render-target GS renderer, see include/runtime/gs/gs_hw_backend.h.
#include "runtime/gs/gs_tri_groups.h"
#include "runtime/gs/gs_colour_runs.h" // GOW-Port: ps2recomp-gs-sombras-tramos
#include <cstddef>
#include "runtime/gs/gs_hw_backend.h"
#include "gs_texture_store.h"
#include "runtime/gs/gs_swizzle.h"
#include "gs_gl.h"
#include "../gs_gpu_helpers.h"
#include "runtime/gs/gs_shared_present.h"
#include "runtime/ps2_display_options.h" // RC: window-based render resolution, anti-aliasing

#include <array>
#include <map>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "runtime/gs/gs_track_batch.h"
#include "runtime/gs/gs_texture_bank.h"

const char *g_gsTrackVertexShader = nullptr;

namespace
{
    using namespace GSGL;

    constexpr GLenum kArrayBuffer = 0x8892;
    constexpr GLenum kFloat = 0x1406;
    constexpr GLenum kColorAttachment0 = 0x8CE0;
    constexpr GLenum kDepthAttachment = 0x8D00;
    constexpr GLenum kFramebufferComplete = 0x8CD5;
    constexpr GLenum kDepthComponent32F = 0x8CAC;
    constexpr GLenum kDepthComponent = 0x1902;
    constexpr GLenum kBlend = 0x0BE2;
    constexpr GLenum kDepthTest = 0x0B71;
    constexpr GLenum kScissorTest = 0x0C11;
    constexpr GLenum kCullFace = 0x0B44;
    constexpr GLenum kOne = 1, kZero = 0;
    constexpr GLenum kSrc1Alpha = 0x8589, kOneMinusSrc1Alpha = 0x88FB;
    constexpr GLenum kConstantColor = 0x8001, kOneMinusConstantColor = 0x8002;
    constexpr GLenum kFuncAdd = 0x8006, kFuncReverseSubtract = 0x800B;
    constexpr GLbitfield kColorBufferBit = 0x4000, kDepthBufferBit = 0x100;
    constexpr GLenum kNever = 0x200, kLess = 0x201, kLEqual = 0x203, kGreater = 0x204, kGEqual = 0x206, kAlways = 0x207;
    constexpr GLenum kTexture0 = 0x84C0;
    constexpr GLint kNearest = 0x2600;
    constexpr GLint kRepeat = 0x2901;
    constexpr GLenum kUnpackAlignment = 0x0CF5, kPackAlignment = 0x0D05;
    constexpr GLenum kFalse = 0, kTrue = 1;

    const char *kVsSource = R"(#version 430 core
layout(location = 0) in vec2 aPos;     // PS2 pixels, centre-adjusted
layout(location = 1) in float aZ;      // 0..1
layout(location = 2) in vec4 aCol;     // 0..255
layout(location = 3) in vec3 aSTQ;
layout(location = 4) in vec2 aUV;      // texels
layout(location = 5) in vec4 aUVClamp; // texels: the range the GS samples (sprites), else unbounded
uniform vec2 uInvSize;
noperspective out vec4 vCol;
flat out vec4 vColFlat;
smooth out vec3 vSTQ;
smooth out vec2 vUV;
flat out vec4 vUVClamp;
flat out int vSlot; // a multi-texture track batch: the triangle's texture slot (uMulti)
// A multi-texture track batch (uMulti): per triangle, its texture slot (low 16 bits) and, for skin, its first quadword
// in VU memory (high 16 bits).
#define TRDR_TRIANGLE_SLOTS 1
uniform int uMulti;
layout(std430, binding = 2) readonly buffer TriangleSlots { uint triangleSlot[]; };
)";
    const char *kVsMain = R"(uniform int uTrack;
void main()
{
    vSlot = 0;
    if (uTrack != 0)
    {
        trackMain();
        if (uMulti != 0)
            vSlot = int(triangleSlot[gl_VertexID / 3] & 0xFFFFu);
        return;
    }
    gl_Position = vec4(aPos * uInvSize * 2.0 - 1.0, aZ * 2.0 - 1.0, 1.0);
    vCol = aCol;
    vColFlat = aCol;
    vSTQ = aSTQ;
    vUV = aUV;
    vUVClamp = aUVClamp;
}
)";

    // The fragment shader's first line: with bindless textures a track batch can read a paletted texture per triangle.
    const char *kFsVersion = "#version 430 core\n";
    const char *kFsVersionMulti = "#version 430 core\n#extension GL_ARB_bindless_texture : require\n#define RC_MULTITEX 1\n";
    const char *kFsSource = R"(
noperspective in vec4 vCol;
flat in vec4 vColFlat;
smooth in vec3 vSTQ;
smooth in vec2 vUV;
flat in vec4 vUVClamp;
layout(location = 0, index = 0) out vec4 oColor;
layout(location = 0, index = 1) out vec4 oBlend;
uniform sampler2D uTex;
uniform vec2 uTexSize;   // size the sampled image is normalised by (render targets: their own size)
uniform vec2 uTexDim;    // TEX0 TW/TH: size STQ coordinates are scaled by

// Reinterpreting fetch: the texture lives in the memory a render target was drawn into, but with another format / width /
// layout (16 bit view of a 32 bit target, T8H = alpha plane, other pitch...). The texel's GS memory address is computed
// from the texture format, mapped back to the render-target pixel that owns it and the bits are re-extracted: pure address
// math on the GPU, no memory image.
uniform int uReinterp;
uniform int uDate, uDatm;   // destination alpha test (reads the target itself)
// GS blend done in the shader (reads the target): destination-alpha factor (Ad, 0x80 = 1.0) and COLCLAMP=0 wrap-around,
// which fixed-function blending cannot express. uAbcd = ALPHA A, B, C, D selectors.
uniform int uSwBlend, uColClamp;
uniform ivec4 uAbcd;
uniform float uFix;
// Z buffer in the colour memory of the target itself (ZBP == FBP): the test reads the Z word from the target's colour,
// a passing write stores the Z word there. 0 = off, else 1 + ZTST.
uniform int uZAlias, uZAliasWrite;
uniform float uZAliasMax;
uniform sampler2D uDest;
uniform int uZTex;     // 16/24/32: sampling a depth buffer (Z16/Z24/Z32 texture)
uniform float uZMax;
)";

    // Shared by the draw shader and the CLUT fetch: a texel of a texture format read from a render target's memory.
    const char *kReinterpretSource = R"(
uniform usampler2D uTables;
uniform sampler2D uRtColor;
uniform sampler2D uPalette;
uniform ivec4 uTexFmt;   // pageShiftX, pageShiftY, pixelsPerPageShift, unpackedShift
uniform ivec4 uTexFmt2;  // bitOffset, texelBits, tableOffset, kind (0 CT32, 1 CT24, 2 CT16, 3 indexed)
uniform ivec4 uRtFmt;    // pageShiftX, pageShiftY, pixelsPerPageShift, bits per pixel
uniform ivec4 uRtFmt2;   // inverseTableOffset, fbp (pages), fbw (64 px), Z bits when the owner is a depth buffer (else 0)
uniform ivec4 uTex0;     // tbp, tbw, width, height
uniform vec2 uRtScale;   // RC: host pixels per PS2 pixel of the render target (window-based: any number from 1 up)

// RC: the host pixel of a render target drawn at sc host pixels per PS2 pixel that stands for PS2 pixel p: the middle
// one of the host pixels p covers ([ceil(p * sc), ceil((p + 1) * sc)), the half-pixel offset of addVertex), kept inside
// them, so a scale that is not a whole number never reads a neighbouring pixel's (at 2x: host pixel 2p + 1, as before).
vec2 hostPixelOf(vec2 p, vec2 sc, vec2 at)
{
    vec2 first = ceil(p * sc - 0.001);
    vec2 last = max(first, ceil((p + 1.0) * sc - 0.001) - 1.0);
    return clamp(floor(at + 0.001), first, last);
}

uint tab(uint i) { return texelFetch(uTables, ivec2(int(i & 2047u), int(i >> 11)), 0).r; }

vec4 reinterpretTexel(ivec2 p)
{
    uint x = uint(p.x), y = uint(p.y);
    uint psx = uint(uTexFmt.x), psy = uint(uTexFmt.y);
    uint pagesPerRow = (uint(uTex0.y) * 64u) >> psx;
    uint page = (uint(uTex0.x) >> 5) + (y >> psy) * pagesPerRow + (x >> psx);
    uint entry = ((uint(uTex0.x) & 31u) << (psx + psy)) + ((y & ((1u << psy) - 1u)) << psx) + (x & ((1u << psx) - 1u));
    uint pixelIndex = (page << uint(uTexFmt.z)) + tab(uint(uTexFmt2.z) + entry);
    uint bitpos = (pixelIndex << uint(uTexFmt.w)) + uint(uTexFmt2.x);
    uint B = uint(uRtFmt.w);
    uint rtIdx = bitpos / B;
    uint within = bitpos % B;
    uint rtBase = uint(uRtFmt2.y) << uint(uRtFmt.z);
    if (rtIdx < rtBase) return vec4(1.0, 0.0, 1.0, 1.0);
    uint rel = rtIdx - rtBase;
    uint rpage = rel >> uint(uRtFmt.z);
    uint inpage = rel & ((1u << uint(uRtFmt.z)) - 1u);
    uint e = tab(uint(uRtFmt2.x) + inpage);
    uint rpsx = uint(uRtFmt.x), rpsy = uint(uRtFmt.y);
    uint fbw = uint(uRtFmt2.z);
    uint px = (rpage % fbw) * (1u << rpsx) + (e & ((1u << rpsx) - 1u));
    uint py = (rpage / fbw) * (1u << rpsy) + (e >> rpsx);
    uint word;
    if (uRtFmt2.w != 0)
    {
        // GOW-Port: the owner is a depth buffer (uRtColor holds its depth texture): its word is the Z value
        vec2 pp = vec2(float(px), float(py));
        float zf = clamp(texelFetch(uRtColor, ivec2(hostPixelOf(pp, uRtScale, (pp + 0.5) * uRtScale)), 0).r, 0.0, 1.0);
        float zmax = uRtFmt2.w == 16 ? 65535.0 : uRtFmt2.w == 24 ? 16777215.0 : 4294967295.0;
        word = uint(zf * zmax + 0.5);
    }
    else
    {
        vec2 pp = vec2(float(px), float(py));
        vec4 c = texelFetch(uRtColor, ivec2(hostPixelOf(pp, uRtScale, (pp + 0.5) * uRtScale)), 0) * 255.0;
        c = floor(c + 0.5);
        if (B == 32u)
            word = uint(c.r) | (uint(c.g) << 8) | (uint(c.b) << 16) | (uint(c.a) << 24);
        else
            word = (c.a >= 128.0 ? 0x8000u : 0u) | ((uint(c.b) >> 3) << 10) | ((uint(c.g) >> 3) << 5) | (uint(c.r) >> 3);
    }
    uint bits = uint(uTexFmt2.y);
    uint value = (bits >= 32u) ? (word >> within) : ((word >> within) & ((1u << bits) - 1u));
    int kind = uTexFmt2.w;
    if (kind == 0) return vec4(float(value & 255u), float((value >> 8) & 255u), float((value >> 16) & 255u), float((value >> 24) & 255u)) / 255.0;
    if (kind == 1) return vec4(float(value & 255u), float((value >> 8) & 255u), float((value >> 16) & 255u), 128.0) / 255.0; // alpha via uRtTex24 path
    if (kind == 2)
    {
        vec3 rgb = vec3(float(value & 31u), float((value >> 5) & 31u), float((value >> 10) & 31u)) * 8.0;
        return vec4(rgb, ((value & 0x8000u) != 0u) ? 128.0 : 0.0) / 255.0;
    }
    return texelFetch(uPalette, ivec2(int(value & 255u), 0), 0);
}
)";

    const char *kFsTail = R"(
// Paletted textures (T8/T4 and their H variants): uTex holds the indices (R8, cached per VRAM upload), the colour comes
// from uIdxPalette (256x1, cached per CLUT); filtering is done on the looked-up colours like the GS.
uniform int uIndexed, uLinear;
uniform ivec4 uWrap; // per axis (x, y): 0 repeat, 1 clamp
uniform sampler2D uIdxPalette;
// A multi-texture track batch (uMulti): each triangle's slot names its index texture and palette (bindless handles),
// its TW/TH and its wrap per axis. Two uvec4 per slot: (index handle, palette handle), (width, height, wrap x, wrap y).
uniform int uMulti;
flat in int vSlot;
#ifdef RC_MULTITEX
layout(std430, binding = 3) readonly buffer TextureSlots { uvec4 textureSlot[]; };
#endif
vec2 texDim()
{
#ifdef RC_MULTITEX
    if (uMulti != 0)
        return vec2(textureSlot[vSlot * 2 + 1].xy);
#endif
    return uTexDim;
}
vec4 indexedTexel(ivec2 p)
{
#ifdef RC_MULTITEX
    if (uMulti != 0)
    {
        uvec4 handles = textureSlot[vSlot * 2], info = textureSlot[vSlot * 2 + 1];
        ivec2 msize = max(ivec2(info.xy), ivec2(1));
        p.x = (info.z == 0u) ? ((p.x % msize.x) + msize.x) % msize.x : clamp(p.x, 0, msize.x - 1);
        p.y = (info.w == 0u) ? ((p.y % msize.y) + msize.y) % msize.y : clamp(p.y, 0, msize.y - 1);
        if (handles.z == 0u && handles.w == 0u)
            return texelFetch(sampler2D(handles.xy), p, 0); // a direct-colour texture
        int midx = int(texelFetch(sampler2D(handles.xy), p, 0).r * 255.0 + 0.5);
        return texelFetch(sampler2D(handles.zw), ivec2(midx, 0), 0);
    }
#endif
    ivec2 size = max(ivec2(uTexDim), ivec2(1));
    p.x = (uWrap.x == 0) ? ((p.x % size.x) + size.x) % size.x : clamp(p.x, 0, size.x - 1);
    p.y = (uWrap.y == 0) ? ((p.y % size.y) + size.y) % size.y : clamp(p.y, 0, size.y - 1);
    int idx = int(texelFetch(uTex, p, 0).r * 255.0 + 0.5);
    return texelFetch(uIdxPalette, ivec2(idx, 0), 0);
}
uniform int uTme, uFst, uTfx, uTcc, uIip;
uniform int uRtTex24; // sampling a render target as PSMCT24 (1) or PSMCT16 (2): alpha comes from TEXA
uniform float uTa0;
uniform float uTa1;
uniform int uAem;
uniform int uAte, uAtst, uAref;
uniform int uFailTint; // debug: GOW_GS_HW_FAILTINT paints alpha-test failing fragments magenta
uniform int uPass; // 0 = no alpha test, 1 = keep passing fragments, 2 = keep failing fragments
uniform float uBlendScale; // 1/128 style: alpha factor = min(a * scale, 1)
uniform int uPabe; // PABE: pixels with alpha below 128 are written without blending
uniform float uPabeF; // the second output on such a pixel: whichever factor leaves Cs alone

float clamp255(float v) { return clamp(floor(v), 0.0, 255.0); }

bool alphaPasses(float a)
{
    int ai = int(a);
    switch (uAtst)
    {
    case 0: return false;
    case 1: return true;
    case 2: return ai < uAref;
    case 3: return ai <= uAref;
    case 4: return ai == uAref;
    case 5: return ai >= uAref;
    case 6: return ai > uAref;
    default: return ai != uAref;
    }
}

vec3 blendSel(int sel, vec3 cs, vec3 cd) { return sel == 0 ? cs : sel == 1 ? cd : vec3(0.0); }

// RC: texture filter options (ps2_display_options.h). uFilterMode 1: sharp bilinear, 2: footprint sampling with up to
// uFootprintTaps bilinear taps. Both only on the bilinear paths (uLinear set), for textures from GS memory.
uniform int uFilterMode, uFootprintTaps;
uniform int uOverlayTint; // a test aid (PS2X_GS_HW_OVERLAY_TINT=1): draws marked as overlay are tinted green
vec4 bilinearAt(vec2 uv) // uv in texels
{
    if (uIndexed != 0)
    {
        vec2 f = uv - 0.5;
        ivec2 i0 = ivec2(floor(f));
        vec2 w = f - floor(f);
        return mix(mix(indexedTexel(i0), indexedTexel(i0 + ivec2(1, 0)), w.x),
                   mix(indexedTexel(i0 + ivec2(0, 1)), indexedTexel(i0 + ivec2(1, 1)), w.x), w.y);
    }
    return textureLod(uTex, uv / uTexSize, 0.0);
}
// Sharp bilinear: inside a texel the coordinate is held at the texel's centre, and only the last screen pixel before a
// texel edge blends the two texels, so at any (non-integer) magnification every texel keeps an even width and its edges
// stay one pixel soft. Minified, plain bilinear.
vec2 sharpBilinear(vec2 uv, vec2 dx, vec2 dy)
{
    vec2 texelsPerPixel = max(abs(dx) + abs(dy), vec2(1e-6));
    vec2 pixelsPerTexel = max(1.0 / texelsPerPixel, vec2(1.0));
    vec2 f = uv - 0.5;
    vec2 i = floor(f);
    vec2 w = clamp((f - i - 0.5) * pixelsPerTexel + 0.5, 0.0, 1.0);
    return i + w + 0.5;
}
// Footprint sampling: the pixel's footprint in the texture (its two derivative vectors) is covered by a grid of
// bilinear taps, up to uFootprintTaps of them, more along the longer axis: what anisotropic filtering does on a mip
// level, here on the one level the game's textures have. A footprint longer than the taps still aliases, less.
vec4 footprintSample(vec2 uv, vec2 dx, vec2 dy)
{
    float lx = length(dx), ly = length(dy);
    vec2 major = lx >= ly ? dx : dy, minor = lx >= ly ? dy : dx;
    float taps = float(uFootprintTaps);
    float n = clamp(ceil(max(lx, ly) - 0.01), 1.0, taps);
    float m = clamp(ceil(min(lx, ly) - 0.01), 1.0, max(1.0, floor(taps / n)));
    if (n * m <= 1.0)
        return bilinearAt(uv);
    vec4 sum = vec4(0.0);
    for (float j = 0.0; j < m; j += 1.0)
        for (float i = 0.0; i < n; i += 1.0)
        {
            vec2 at = uv + major * ((i + 0.5) / n - 0.5) + minor * ((j + 0.5) / m - 0.5);
            sum += bilinearAt(clamp(at, vUVClamp.xy, vUVClamp.zw));
        }
    return sum / (n * m);
}

void main()
{
    uint zFrag = uint(clamp(gl_FragCoord.z, 0.0, 1.0) * uZAliasMax + 0.5);
    if (uZAlias != 0)
    {
        vec4 d = floor(texelFetch(uDest, ivec2(gl_FragCoord.xy), 0) * 255.0 + 0.5);
        uint zd = uint(d.r) | (uint(d.g) << 8) | (uint(d.b) << 16);
        int ztst = uZAlias - 1;
        bool pass = ztst == 1 || (ztst == 2 && zFrag >= zd) || (ztst == 3 && zFrag > zd);
        if (!pass) discard;
    }
    if (uDate != 0)
    {
        bool bit = texelFetch(uDest, ivec2(gl_FragCoord.xy), 0).a >= 0.5;
        if (bit != (uDatm != 0)) discard;
    }
    vec4 v = (uIip != 0) ? vCol : vColFlat;
    vec3 rgb = v.rgb;
    float a = v.a;
    if (uTme != 0)
    {
        // U = S/Q with the sign of Q: a negative Q flips both coordinates (the menu Kratos has one)
        float q = (abs(vSTQ.z) < 1e-30) ? 1e-30 : vSTQ.z;
        vec2 uv = (uFst != 0) ? vUV : (vSTQ.xy / q) * texDim();
        vec2 uvDx = dFdx(uv), uvDy = dFdy(uv); // RC: the pixel's footprint in texels (texture filter options)
        // at the internal scale a pixel samples between the GS's sample points: keep it inside the range the GS samples
        // (sprites), so filtering never reaches the texel beyond the primitive's last one
        uv = clamp(uv, vUVClamp.xy, vUVClamp.zw);
        vec2 uvRaw = uv; // RC: the position inside the texel, for a render target's host pixels
        if (uFilterMode == 1)
            uv = sharpBilinear(uv, uvDx, uvDy);
        // point sampling picks texel floor(u) of the GS's 1/16 texel coordinate: truncate like the GS (the 1/64 step
        // absorbs float interpolation error, a 1:1 copy lands exactly on texel edges)
        if (uLinear == 0)
            uv = floor(uv * 16.0 + 0.015625) / 16.0;
        vec4 t;
        if (uReinterp != 0)
        {
            ivec2 ip = ivec2(floor(uv));
            ip = ivec2(clamp(ip.x, 0, uTex0.z - 1), clamp(ip.y, 0, uTex0.w - 1));
            t = reinterpretTexel(ip) * 255.0;
        }
        else if (uFilterMode == 2)
            t = footprintSample(uv, uvDx, uvDy) * 255.0;
        else if (uIndexed != 0)
        {
            if (uLinear != 0)
            {
                vec2 f = uv - 0.5;
                ivec2 i0 = ivec2(floor(f));
                vec2 w = f - floor(f);
                t = mix(mix(indexedTexel(i0), indexedTexel(i0 + ivec2(1, 0)), w.x),
                        mix(indexedTexel(i0 + ivec2(0, 1)), indexedTexel(i0 + ivec2(1, 1)), w.x), w.y) * 255.0;
            }
            else
                t = indexedTexel(ivec2(floor(uv))) * 255.0;
        }
        else if (uZTex != 0)
        {
            vec2 zhost = vec2(textureSize(uTex, 0)); // depth is always point sampled: the host texel's centre
            float zf = texture(uTex, (hostPixelOf(floor(uv), zhost / uTexSize, uvRaw * zhost / uTexSize) + 0.5) / zhost).r;
            uint zi = uint(clamp(zf, 0.0, 1.0) * uZMax + 0.5);
            if (uZTex == 16)
            {
                vec3 rgb = vec3(float(zi & 31u), float((zi >> 5) & 31u), float((zi >> 10) & 31u)) * 8.0;
                t = vec4(rgb, ((zi & 0x8000u) != 0u) ? 128.0 : 0.0);
            }
            else
                t = vec4(float(zi & 255u), float((zi >> 8) & 255u), float((zi >> 16) & 255u), 128.0);
        }
        else if (uLinear == 0)
        {
            // the centre of the host texel (render targets are scaled) inside texel floor(u): never on a texel edge, and
            // (RC: any scale) never one of the next texel's host pixels
            vec2 host = vec2(textureSize(uTex, 0));
            t = texture(uTex, (hostPixelOf(floor(uv), host / uTexSize, uvRaw * host / uTexSize) + 0.5) / host) * 255.0;
        }
        else
            t = texture(uTex, uv / uTexSize) * 255.0;
        t = floor(t + 0.5);
        if (uRtTex24 == 1)
            t.a = (uAem != 0 && t.r + t.g + t.b == 0.0) ? 0.0 : uTa0;
        else if (uRtTex24 == 2)
            t.a = (uAem != 0 && t.r + t.g + t.b == 0.0) ? 0.0 : ((t.a >= 128.0) ? uTa1 : uTa0);
        float ta = (uTcc != 0) ? t.a : v.a;
        if (uTfx == 0)
        {
            rgb = vec3(clamp255(t.r * v.r / 128.0), clamp255(t.g * v.g / 128.0), clamp255(t.b * v.b / 128.0));
            a = (uTcc != 0) ? clamp255(t.a * v.a / 128.0) : v.a;
        }
        else if (uTfx == 1)
        {
            rgb = t.rgb;
            a = ta;
        }
        else if (uTfx == 2)
        {
            rgb = vec3(clamp255(t.r * v.r / 128.0 + v.a), clamp255(t.g * v.g / 128.0 + v.a), clamp255(t.b * v.b / 128.0 + v.a));
            a = (uTcc != 0) ? clamp255(t.a + v.a) : v.a;
        }
        else
        {
            rgb = vec3(clamp255(t.r * v.r / 128.0 + v.a), clamp255(t.g * v.g / 128.0 + v.a), clamp255(t.b * v.b / 128.0 + v.a));
            a = ta;
        }
    }
    if (uOverlayTint != 0)
        rgb = vec3(rgb.r * 0.4, 255.0, rgb.b * 0.4);
    if (uPass != 0)
    {
        bool pass = (uAte == 0) || alphaPasses(a);
        if (uPass == 1 && !pass) discard;
        if (uPass == 2 && pass) discard;
        if (uPass == 2 && uFailTint != 0) { rgb = vec3(255.0, 0.0, 255.0); a = 128.0; }
    }
    bool unblended = uPabe != 0 && a < 128.0;
    if (uSwBlend != 0 && !unblended)
    {
        vec4 d = floor(texelFetch(uDest, ivec2(gl_FragCoord.xy), 0) * 255.0 + 0.5);
        vec3 cs = floor(rgb);
        float c = uAbcd.z == 0 ? a : uAbcd.z == 1 ? d.a : uFix;
        vec3 r = floor((blendSel(uAbcd.x, cs, d.rgb) - blendSel(uAbcd.y, cs, d.rgb)) * c / 128.0) + blendSel(uAbcd.w, cs, d.rgb);
        rgb = (uColClamp != 0) ? clamp(r, 0.0, 255.0) : r - 256.0 * floor(r / 256.0);
    }
    if (uZAlias != 0 && uZAliasWrite != 0)
        rgb = vec3(float(zFrag & 255u), float((zFrag >> 8) & 255u), float((zFrag >> 16) & 255u));
    oColor = vec4(rgb / 255.0, a / 255.0);
    float f = unblended ? uPabeF : min(a * uBlendScale, 1.0);
    oBlend = vec4(f);
}
)";

    // Channel shuffle: the game moves bytes between the colour channels of a 32 bit target (or out of the Z buffer) by drawing
    // 8 px sprites through a 16 bit view of that memory. In a 16 bit view, the two 8 px halves of each 16 px column group are
    // the low and high halfwords of the same 8 owner pixels, so every such sprite is a halfword move between owner pixels:
    // one quad per 8x8 owner block, source = owner pixel of the texel (+ offset), halfword selected by uHs / uHd. The written
    // bytes are chosen by the colour mask (FBMSK). The alpha bit goes through TEXA (uTexa), the colour bits are copied.
    const char *kShuffleVs = R"(#version 430 core
layout(location = 0) in vec2 aPos;   // destination owner pixel (PS2 px)
layout(location = 1) in vec2 aOff;   // source owner pixel - destination owner pixel
uniform vec2 uInvSize;
flat out vec2 vOff;
void main()
{
    gl_Position = vec4(aPos * uInvSize * 2.0 - 1.0, 0.0, 1.0);
    vOff = aOff;
}
)";
    const char *kShuffleFs = R"(#version 430 core
flat in vec2 vOff;
out vec4 oColor;
uniform sampler2D uSrc;
uniform int uSrcZ;     // source is a depth buffer (Z words)
uniform float uZMax;
uniform int uHs, uHd;  // source / destination halfword (0 low = R,G; 1 high = B,A)
uniform vec2 uScale;   // RC: host pixels per PS2 pixel, per axis (window-based render resolution)
uniform ivec4 uTexa;   // TA0 >> 7, TA1 >> 7, AEM: what the 16 bit texel's alpha bit becomes after expansion and re-packing
void main()
{
    // RC: the host pixel at the same place in the source owner pixel, kept inside that pixel's host pixels (at a whole
    // number scale: this pixel moved by vOff * scale, as before)
    vec2 here = floor(gl_FragCoord.xy);
    vec2 src = floor((here + 0.001) / uScale) + vOff;
    vec2 first = ceil(src * uScale - 0.001);
    vec2 last = max(first, ceil((src + 1.0) * uScale - 0.001) - 1.0);
    ivec2 p = ivec2(clamp(floor(here + vOff * uScale + 0.5), first, last));
    vec4 c;
    if (uSrcZ != 0)
    {
        uint z = uint(clamp(texelFetch(uSrc, p, 0).r, 0.0, 1.0) * uZMax + 0.5);
        c = vec4(float(z & 255u), float((z >> 8) & 255u), float((z >> 16) & 255u), float(z >> 24)) / 255.0;
    }
    else
        c = texelFetch(uSrc, p, 0);
    vec2 h = (uHs == 0) ? c.rg : c.ba;
    uint v = uint(h.x * 255.0 + 0.5) | (uint(h.y * 255.0 + 0.5) << 8);
    uint rgb = v & 0x7FFFu;
    uint a = (uTexa.z != 0 && rgb == 0u) ? 0u : uint((v & 0x8000u) != 0u ? uTexa.y : uTexa.x);
    v = rgb | (a << 15);
    h = vec2(float(v & 255u), float(v >> 8)) / 255.0;
    oColor = (uHd == 0) ? vec4(h, 0.0, 0.0) : vec4(0.0, 0.0, h);
}
)";

    struct ShuffleVertex
    {
        float x, y, ox, oy;
    };

    // Display output: copies one read circuit (offset DBX/DBY) into the presentation framebuffer; circuit 1 is blended over
    // circuit 2 by fixed-function blending (ALP or its own alpha x2).
    const char *kPresentVs = R"(#version 430 core
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
    const char *kPresentFs = R"(#version 430 core
out vec4 oColor;
uniform sampler2D uSrc;
uniform ivec4 uSrcOffset; // x, y: source pixel of output pixel 0; z: 1 = CT24 (alpha 0x80); w: 1 = alpha x2 as blend factor
uniform vec2 uSrcEdge; // first source column, row shown; the ones before it repeat it (RC: per axis)
void main()
{
    ivec2 p = max(ivec2(gl_FragCoord.xy) + uSrcOffset.xy, ivec2(uSrcEdge));
    ivec2 size = textureSize(uSrc, 0);
    vec4 c = (p.x < size.x && p.y < size.y) ? texelFetch(uSrc, p, 0) : vec4(0.0);
    float a = (uSrcOffset.z != 0) ? 128.0 / 255.0 : c.a;
    oColor = vec4(c.rgb, (uSrcOffset.w != 0) ? min(1.0, a * 2.0) : a);
}
)";

    // RC: window-based render resolution and anti-aliasing (NOTES "Window-based render resolution and anti-aliasing").
    // Supersampling resolve: the composed picture (rendered at up to 2x the window's pixels per axis) to the window's
    // size, each output pixel the area-weighted mean of the source pixels under it (a box filter as wide as the ratio,
    // exact for any ratio: 2x2 pixels at 2x per axis), averaged in linear light so edges are not darkened.
    const char *kResolveFs = R"(#version 430 core
out vec4 oColor;
uniform sampler2D uSrc;
uniform vec2 uRatio; // source pixels per output pixel, per axis (1 or more)
vec3 toLinear(vec3 c) { return pow(c, vec3(2.2)); }
void main()
{
    vec2 a = floor(gl_FragCoord.xy) * uRatio, b = a + uRatio;
    ivec2 size = textureSize(uSrc, 0);
    ivec2 i0 = ivec2(floor(a)), i1 = min(ivec2(ceil(b)) - 1, size - 1);
    i1 = min(i1, i0 + 5); // at most 6 source pixels a side (a ratio up to 5)
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    for (int y = i0.y; y <= i1.y; ++y)
    {
        float wy = min(b.y, float(y + 1)) - max(a.y, float(y));
        for (int x = i0.x; x <= i1.x; ++x)
        {
            float w = wy * (min(b.x, float(x + 1)) - max(a.x, float(x)));
            sum += toLinear(texelFetch(uSrc, ivec2(x, y), 0).rgb) * w;
            weight += w;
        }
    }
    oColor = vec4(pow(sum / max(weight, 1e-6), vec3(1.0 / 2.2)), 1.0);
}
)";

    // RC: FXAA (after Timothy Lottes' FXAA 3.11, quality version: luma edge detection, a search along the edge up to
    // 12 steps, a blend across it, and a sub-pixel blend kept low so the 2D (fonts, HUD) stays sharp), on the picture
    // at the window's size.
    const char *kFxaaFs = R"(#version 430 core
out vec4 oColor;
uniform sampler2D uSrc;
float luma(vec2 uv) { return dot(texture(uSrc, uv).rgb, vec3(0.299, 0.587, 0.114)); }
void main()
{
    vec2 rcp = 1.0 / vec2(textureSize(uSrc, 0));
    vec2 uv = gl_FragCoord.xy * rcp;
    vec3 colour = texture(uSrc, uv).rgb;
    float lM = dot(colour, vec3(0.299, 0.587, 0.114));
    float lS = luma(uv + vec2(0.0, -rcp.y)), lN = luma(uv + vec2(0.0, rcp.y));
    float lW = luma(uv + vec2(-rcp.x, 0.0)), lE = luma(uv + vec2(rcp.x, 0.0));
    float lMin = min(lM, min(min(lS, lN), min(lW, lE))), lMax = max(lM, max(max(lS, lN), max(lW, lE)));
    float range = lMax - lMin;
    if (range < max(0.0312, lMax * 0.125))
    {
        oColor = vec4(colour, 1.0);
        return;
    }
    float lSW = luma(uv - rcp), lNE = luma(uv + rcp);
    float lNW = luma(uv + vec2(-rcp.x, rcp.y)), lSE = luma(uv + vec2(rcp.x, -rcp.y));
    float lNS = lN + lS, lWE = lW + lE;
    float edgeH = abs(lNW + lSW - 2.0 * lW) + 2.0 * abs(lNS - 2.0 * lM) + abs(lNE + lSE - 2.0 * lE);
    float edgeV = abs(lNW + lNE - 2.0 * lN) + 2.0 * abs(lWE - 2.0 * lM) + abs(lSW + lSE - 2.0 * lS);
    bool horizontal = edgeH >= edgeV;
    float l1 = horizontal ? lS : lW, l2 = horizontal ? lN : lE;
    float g1 = l1 - lM, g2 = l2 - lM;
    bool steepest1 = abs(g1) >= abs(g2);
    float gradient = 0.25 * max(abs(g1), abs(g2));
    float stepLength = horizontal ? rcp.y : rcp.x;
    float localAverage;
    if (steepest1)
    {
        stepLength = -stepLength;
        localAverage = 0.5 * (l1 + lM);
    }
    else
        localAverage = 0.5 * (l2 + lM);
    vec2 centre = uv;
    if (horizontal) centre.y += stepLength * 0.5; else centre.x += stepLength * 0.5;
    vec2 offset = horizontal ? vec2(rcp.x, 0.0) : vec2(0.0, rcp.y);
    vec2 uv1 = centre - offset, uv2 = centre + offset;
    float e1 = luma(uv1) - localAverage, e2 = luma(uv2) - localAverage;
    bool done1 = abs(e1) >= gradient, done2 = abs(e2) >= gradient;
    const float kSteps[11] = float[](1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0, 8.0, 8.0, 8.0, 8.0);
    for (int i = 0; i < 11 && !(done1 && done2); ++i)
    {
        if (!done1) { uv1 -= offset * kSteps[i]; e1 = luma(uv1) - localAverage; done1 = abs(e1) >= gradient; }
        if (!done2) { uv2 += offset * kSteps[i]; e2 = luma(uv2) - localAverage; done2 = abs(e2) >= gradient; }
    }
    float d1 = horizontal ? uv.x - uv1.x : uv.y - uv1.y, d2 = horizontal ? uv2.x - uv.x : uv2.y - uv.y;
    bool nearer1 = d1 < d2;
    float edgeLength = d1 + d2;
    float pixelOffset = -min(d1, d2) / edgeLength + 0.5;
    bool centreSmaller = lM < localAverage;
    bool rightVariation = ((nearer1 ? e1 : e2) < 0.0) != centreSmaller;
    float finalOffset = rightVariation ? pixelOffset : 0.0;
    float average = (2.0 * (lNS + lWE) + (lNW + lNE + lSW + lSE)) / 12.0;
    float sub1 = clamp(abs(average - lM) / range, 0.0, 1.0);
    float sub2 = (-2.0 * sub1 + 3.0) * sub1 * sub1;
    finalOffset = max(finalOffset, sub2 * sub2 * 0.5); // sub-pixel quality 0.5 (FXAA's default is 0.75)
    vec2 at = uv;
    if (horizontal) at.y += finalOffset * stepLength; else at.x += finalOffset * stepLength;
    oColor = vec4(texture(uSrc, at).rgb, 1.0);
}
)";

    // CLUT fetch: output pixel i is the raw word of CLUT source pixel i (its x, y in uCoords) as the game's GS memory holds
    // it, read from the render target that owns that memory through the reinterpreting fetch (kind 0: the word's bytes).
    const char *kClutFsHead = R"(#version 430 core
out vec4 oColor;
)";
    const char *kClutFsMain = R"(
uniform usampler2D uCoords;
void main()
{
    uvec2 c = texelFetch(uCoords, ivec2(int(gl_FragCoord.x), 0), 0).rg;
    oColor = reinterpretTexel(ivec2(c));
}
)";

    // GS vertex as sent to the GPU.
    struct HwVertex
    {
        float x, y, z;
        float r, g, b, a;
        float s, t, q;
        float u, v;
        float cu0 = -1e30f, cv0 = -1e30f, cu1 = 1e30f, cv1 = 1e30f; // texel range the GS samples (sprites)
    };

    struct Texture
    {
        GLuint id = 0;
        uint32_t width = 0, height = 0;
        uint32_t blockLo = 0, blockHi = 0;
        bool valid = false;
        uint64_t lastUse = 0;
    };

    struct RenderTarget
    {
        GLuint color = 0, depth = 0, fbo = 0;
        uint32_t fbp = 0, fbw = 1; // PS2 page base and width in 64 px units
        uint8_t psm = 0;
        uint32_t zbp = ~0u;
        uint8_t zpsm = 0x30; // GOW-Port: format of the depth buffer at zbp
        uint32_t pxW = 0, pxH = 0; // size in PS2 pixels
        uint32_t glW = 0, glH = 0;
        bool depthCleared = false;
        uint64_t version = 1, lastDrawSeq = 0;
        uint64_t lastDepthSeq = 0; // writeSeq of the last draw that wrote this target's depth (memory at zbp)
        uint32_t usedW = 0, usedH = 0; // PS2 pixels touched by draws (scissor extents)
    };

    uint32_t pageRowsFor(uint32_t psm)
    {
        switch (psm & 0x3F)
        {
        case 0x13: case 0x1B: case 0x24: case 0x2C: return 64u;  // T8 / T8H
        case 0x14: case 0x2C + 1: return 128u;                    // T4
        case 0x02: case 0x0A: case 0x32: case 0x3A: return 64u;  // 16 bit
        default: return 32u;
        }
    }

    // conservative block (256 B) span of `rows` rows of a buffer `bw` (64 px units) wide
    uint32_t spanBlocks(uint32_t psm, uint32_t bw, uint32_t rows)
    {
        const uint32_t pagesDown = (rows + pageRowsFor(psm) - 1u) / pageRowsFor(psm);
        return std::max<uint32_t>(1u, pagesDown) * std::max<uint32_t>(1u, bw) * 32u;
    }
}

struct GSHwBackend::Impl
{
    bool xferWatchHit = false; // GOW_GS_HW_XFERWATCH: log the next upload's first bytes
    GSTextureStore store; // uploaded texture bytes + CLUT (no rasteriser, no framebuffer)
    GSGL::Context context;
    bool initialized = false, failed = false;
    uint8_t *vram = nullptr;
    uint32_t vramSize = 0;

    // RC: host pixels per PS2 pixel, per axis (window-based render resolution, NOTES "Window-based render resolution and
    // anti-aliasing"): the window's picture size (times the supersampling factor) over the displayed PS2 picture's, so
    // neither needs to be a whole number. Applied at a present (rescaleTargets). PS2X_GS_HW_SCALE=<n>: a fixed scale.
    float scaleX = 2.0f, scaleY = 2.0f;
    bool fixedScale = false;
    uint32_t displayW = 640u, displayH = 240u; // the PS2 picture last composed from render targets (the game's: 640x240)
    float pendingX = 0.0f, pendingY = 0.0f;    // a new scale waiting to be the same for a few presents
    int pendingPresents = 0;
    GLint maxTextureSize = 16384;
    GLuint blitFbo = 0;
    GLuint resolveProgram = 0, fxaaProgram = 0;
    GLint locResolveSrc = -1, locResolveRatio = -1, locFxaaSrc = -1;
    GLuint resolveFbo = 0, resolveTex = 0, fxaaFbo = 0, fxaaTex = 0;
    uint32_t resolveW = 0, resolveH = 0, fxaaW = 0, fxaaH = 0;
    // a host pixel edge: PS2 coordinate v at scale sc lands on host pixel ceil(v * sc) (the half-pixel offset of
    // addVertex); the small margin keeps a product that should be whole from rounding up
    static GLint hostEdge(float v, float sc) { return static_cast<GLint>(std::ceil(v * sc - 0.001f)); }
    GLuint program = 0, vao = 0, vbo = 0;
    GLint locInvSize = -1, locTex = -1, locTexSize = -1, locTexDim = -1, locTme = -1, locFst = -1, locTfx = -1, locTcc = -1, locIip = -1,
          locAte = -1, locFailTint = -1, locAtst = -1, locAref = -1, locPass = -1, locBlendScale = -1, locRtTex24 = -1, locTa0 = -1, locTa1 = -1, locReinterp = -1, locDate = -1, locDatm = -1, locDest = -1, locZTex = -1, locZMax = -1, locTables = -1, locRtColor = -1, locPalette = -1, locTexFmt = -1, locTexFmt2 = -1,
          locRtFmt = -1, locRtFmt2 = -1, locTex0 = -1, locRtScale = -1, locAem = -1;
    GLint locIndexed = -1, locLinear = -1, locWrap = -1, locIdxPalette = -1;
    GLint locFilterMode = -1, locFootprintTaps = -1, locOverlayTint = -1; // RC: texture filter options
    GLint locPabe = -1, locPabeF = -1;
    GLint locSwBlend = -1, locColClamp = -1, locAbcd = -1, locFix = -1, locZAlias = -1, locZAliasWrite = -1, locZAliasMax = -1;

    GLuint tableTex = 0, paletteTex = 0;
    // Sampler objects for the draw texture (PERF_INVESTIGATION.md cause 1): one per filter x wrap S x wrap T, bound to
    // kDrawTexUnit only when the combination changes, so no draw changes a texture's own parameters (NVIDIA re-validates
    // the texture for in-flight draws, ~5 us of GPU time each). The reinterpret / CLUT source on unit 1 is always
    // point-sampled: a fixed sampler. PS2X_GS_HW_TEXPARAM=1 (or no sampler entry points) keeps glTexParameteri on unit 0.
    static constexpr GLuint kDrawTexUnit = 6u;
    GLuint drawSamplers[8] = {};      // bit 0 linear, bit 1 wrap S clamp, bit 2 wrap T clamp
    GLuint pointSampler = 0;
    int boundDrawSampler = -1;
    bool useSamplers = false;
    GLuint presentProgram = 0, presentVao = 0, presentFbo = 0, presentTex = 0;
    GLint locPresentSrc = -1, locPresentOffset = -1, locPresentEdge = -1;
    uint32_t presentW = 0, presentH = 0;
    GLuint shuffleProgram = 0, shuffleVao = 0, shuffleVbo = 0;
    GLint locShTexa = -1;
    GLint locShInvSize = -1, locShSrc = -1, locShSrcZ = -1, locShZMax = -1, locShHs = -1, locShHd = -1, locShScale = -1;
    // queued shuffle sprites of one state, as owner-space quads per (source half, destination half)
    std::vector<ShuffleVertex> shuffleQuads[4];
    GSDrawState shuffleState{};
    bool haveShuffle = false;
    int shuffleWhy = 0; // debug: which tryShuffle check rejected the last sprite
    std::vector<uint32_t> triGroups; // GOW-Port: shadow-volume triangle groups (gs_tri_groups.h)
    std::vector<HwVertex> colourRun; // GOW-Port: ps2recomp-gs-sombras-tramos, un tramo de un solo color de un lote de sombras
    std::vector<uint32_t> colourRunEnds;
    // GOW-Port: at most PS2X_GS_FRAMES_IN_FLIGHT (default 2, 0 = no limit) presented frames of this backend's GPU work
    // may be queued. Without a limit, a GPU slower than the game (PS2X_GS_HW_SCALE=4 at 60 frames per second) kept
    // receiving frames: the driver's queue grew, the host window's SwapBuffers waited behind it and the window showed
    // 0.5-2 pictures per second while the game ran at 50-60. Each present waits (at most 100 ms) for the GPU to finish
    // the frame presented that many frames earlier; the game then runs at the speed the GPU can draw.
    std::vector<GLsync> frameFences;
    size_t frameFenceNext = 0;

    void limitFramesInFlight()
    {
        static const size_t limit = []
        {
            const char *v = std::getenv("PS2X_GS_FRAMES_IN_FLIGHT");
            return v ? static_cast<size_t>(std::clamp(std::atoi(v), 0, 8)) : size_t{2};
        }();
        const Api &g = gl();
        if (limit == 0u || !g.FenceSync || !g.ClientWaitSync || !g.DeleteSync)
            return;
        if (frameFences.size() != limit)
            frameFences.assign(limit, nullptr);
        GLsync &oldest = frameFences[frameFenceNext];
        if (oldest)
        {
            g.ClientWaitSync(oldest, kSyncFlushCommandsBit, 100000000ull);
            g.DeleteSync(oldest);
        }
        oldest = g.FenceSync(kSyncGpuCommandsComplete, 0u);
        frameFenceNext = (frameFenceNext + 1u) % limit;
    }
    RenderTarget *shuffleDst = nullptr, *shuffleSrc = nullptr;
    bool shuffleSrcZ = false;
    std::unordered_map<uint32_t, std::vector<uint16_t>> ownerInverse; // psm -> in-page word index -> y * 64 + x
    std::unordered_map<const uint16_t *, uint32_t> tableOffset;
    std::unordered_map<uint32_t, uint32_t> inverseOffset; // psm -> offset of the inverse page table
    std::vector<HwVertex> pending;
    // the previous sprite of the pending batch (strip seams: see the sprite path in draw)
    struct SpriteEdges
    {
        float xs[2], ys[2], us[2], vs[2]; // corners: texel coordinates us/vs at screen edges xs/ys
    };
    struct LastSprite
    {
        SpriteEdges edges{};
        size_t end = 0;           // pending.size() right after it
        uint64_t batch = ~0ull;   // batchSerial when it was added
    } lastSprite;
    uint64_t batchSerial = 0; // counts flushes of the pending batch

    // Opens the clamp on the side two consecutive sprites share when the texture continues across it: same extent and
    // texel range along the seam, touching screen edges, equal texel coordinate at the seam.
    static void openSharedSide(const SpriteEdges &prev, const SpriteEdges &cur, HwVertex *prevVertices, float &cu0, float &cu1,
                               float &cv0, float &cv1)
    {
        const auto same = [](const float a[2], const float b[2], float tol)
        {
            return std::fabs(std::min(a[0], a[1]) - std::min(b[0], b[1])) <= tol &&
                   std::fabs(std::max(a[0], a[1]) - std::max(b[0], b[1])) <= tol;
        };
        constexpr float kXyTol = 1.0f / 64.0f, kUvTol = 1.0f / 32.0f;
        // along one axis: p/c = screen edges, pt/ct = texel coordinates at them; returns the edge index of each sprite
        const auto seam = [&](const float p[2], const float pt[2], const float c[2], const float ct[2], int &ip, int &ic)
        {
            for (ip = 0; ip < 2; ++ip)
                for (ic = 0; ic < 2; ++ic)
                    if (std::fabs(p[ip] - c[ic]) <= kXyTol && std::fabs(pt[ip] - ct[ic]) <= kUvTol &&
                        // the two sprites lie on opposite sides of the seam
                        (p[1 - ip] - p[ip]) * (c[1 - ic] - c[ic]) < 0.0f)
                        return true;
            return false;
        };
        int ip = 0, ic = 0;
        if (same(prev.ys, cur.ys, kXyTol) && same(prev.vs, cur.vs, kUvTol) && seam(prev.xs, prev.us, cur.xs, cur.us, ip, ic))
        {
            const bool prevHigh = prev.us[ip] > prev.us[1 - ip], curHigh = cur.us[ic] > cur.us[1 - ic];
            for (int i = 0; i < 6; ++i)
                (prevHigh ? prevVertices[i].cu1 : prevVertices[i].cu0) = prevHigh ? 1e30f : -1e30f;
            (curHigh ? cu1 : cu0) = curHigh ? 1e30f : -1e30f;
        }
        else if (same(prev.xs, cur.xs, kXyTol) && same(prev.us, cur.us, kUvTol) && seam(prev.ys, prev.vs, cur.ys, cur.vs, ip, ic))
        {
            const bool prevHigh = prev.vs[ip] > prev.vs[1 - ip], curHigh = cur.vs[ic] > cur.vs[1 - ic];
            for (int i = 0; i < 6; ++i)
                (prevHigh ? prevVertices[i].cv1 : prevVertices[i].cv0) = prevHigh ? 1e30f : -1e30f;
            (curHigh ? cv1 : cv0) = curHigh ? 1e30f : -1e30f;
        }
    }
    GSDrawState pendingState{};
    bool havePending = false;
    double firstRawZ = 0.0;

    std::unordered_map<uint64_t, Texture> textures;
    // Texture banks (gs_texture_bank.h): the shared region's blocks and the bank it holds (-1: none). Textures there are
    // cached per bank, so a bank put back finds its textures decoded.
    uint32_t bankLo = 0, bankHi = 0;
    int bank = -1;
    uint64_t bankKey(uint32_t tbp) const
    {
        return bank >= 0 && tbp >= bankLo && tbp < bankHi ? (static_cast<uint64_t>(bank) + 1u) * 0x9E3779B97F4A7C15ull : 0u;
    }
    std::vector<RenderTarget> targets;
    uint64_t useCounter = 0, writeSeq = 0;
    struct UploadRecord { uint32_t lo, hi; uint64_t seq; };
    std::vector<UploadRecord> uploadLog;
    uint64_t clutHash = 0;

    struct Stats
    {
        uint64_t shuffles = 0;
        uint64_t draws = 0, batches = 0, skippedPsm = 0, unsupportedBlend = 0, texDecodes = 0, texHits = 0, skippedPrim = 0;
        std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    } stats;
    bool statsEnabled = std::getenv("GOW_GS_HW_STATS") != nullptr;

    const Api &gl() const { return context.gl(); }

    GLuint compile(GLenum type, const char *src) { return compile(type, {src}); }
    GLuint compile(GLenum type, std::initializer_list<const char *> parts)
    {
        const Api &g = gl();
        const GLuint sh = g.CreateShader(type);
        g.ShaderSource(sh, static_cast<GLsizei>(parts.size()), parts.begin(), nullptr);
        g.CompileShader(sh);
        GLint ok = 0;
        g.GetShaderiv(sh, kCompileStatus, &ok);
        if (!ok)
        {
            char log[2048];
            GLsizei n = 0;
            g.GetShaderInfoLog(sh, sizeof(log), &n, log);
            std::fprintf(stderr, "[gs-hw] shader error: %s\n", log);
            return 0;
        }
        return sh;
    }

    bool ensure()
    {
        if (initialized)
            return true;
        if (failed)
            return false;
        std::string error;
        if (!context.Create(error) || !gl().graphics)
        {
            std::fprintf(stderr, "[gs-hw] GL unavailable: %s\n", error.c_str());
            failed = true;
            return false;
        }
        const Api &g = gl();
        const GLuint v = compile(GSGL::kVertexShader,
                                 {kVsSource, g_gsTrackVertexShader ? g_gsTrackVertexShader : "void trackMain() { gl_Position = vec4(2.0); }\n", kVsMain});
        // PS2X_GS_HW_TRACK_MULTITEX=0: every track texture block is its own draw again (as before the multi-texture batches).
        const char *multiSetting = std::getenv("PS2X_GS_HW_TRACK_MULTITEX");
        multiTex = g.GetTextureHandleARB && g.MakeTextureHandleResidentARB && g.MakeTextureHandleNonResidentARB &&
                   g_gsTrackVertexShader != nullptr && !(multiSetting && *multiSetting == '0');
        GLuint f = multiTex ? compile(GSGL::kFragmentShader, {kFsVersionMulti, kFsSource, kReinterpretSource, kFsTail}) : 0u;
        if (!f)
        {
            multiTex = false;
            f = compile(GSGL::kFragmentShader, {kFsVersion, kFsSource, kReinterpretSource, kFsTail});
        }
        if (!v || !f)
        {
            failed = true;
            return false;
        }
        program = g.CreateProgram();
        g.AttachShader(program, v);
        g.AttachShader(program, f);
        g.LinkProgram(program);
        GLint ok = 0;
        g.GetProgramiv(program, kLinkStatus, &ok);
        if (!ok)
        {
            char log[2048];
            GLsizei n = 0;
            g.GetProgramInfoLog(program, sizeof(log), &n, log);
            std::fprintf(stderr, "[gs-hw] link error: %s\n", log);
            failed = true;
            return false;
        }
        const auto loc = [&](const char *name) { return g.GetUniformLocation(program, name); };
        locInvSize = loc("uInvSize"); locTex = loc("uTex"); locTexSize = loc("uTexSize"); locTexDim = loc("uTexDim"); locTme = loc("uTme");
        locFst = loc("uFst"); locTfx = loc("uTfx"); locTcc = loc("uTcc"); locIip = loc("uIip"); locAte = loc("uAte");
        locAtst = loc("uAtst"); locFailTint = loc("uFailTint"); locAref = loc("uAref"); locPass = loc("uPass"); locBlendScale = loc("uBlendScale"); locPabe = loc("uPabe"); locPabeF = loc("uPabeF");
        locReinterp = loc("uReinterp"); locDate = loc("uDate"); locDatm = loc("uDatm"); locDest = loc("uDest"); locZTex = loc("uZTex"); locZMax = loc("uZMax"); locTables = loc("uTables"); locRtColor = loc("uRtColor"); locPalette = loc("uPalette");
        locTexFmt = loc("uTexFmt"); locTexFmt2 = loc("uTexFmt2"); locRtFmt = loc("uRtFmt"); locRtFmt2 = loc("uRtFmt2");
        locTex0 = loc("uTex0"); locRtScale = loc("uRtScale");
        locIndexed = loc("uIndexed"); locLinear = loc("uLinear"); locWrap = loc("uWrap"); locIdxPalette = loc("uIdxPalette");
        locFilterMode = loc("uFilterMode"); locFootprintTaps = loc("uFootprintTaps"); locOverlayTint = loc("uOverlayTint");
        locSwBlend = loc("uSwBlend"); locColClamp = loc("uColClamp"); locAbcd = loc("uAbcd"); locFix = loc("uFix");
        locZAlias = loc("uZAlias"); locZAliasWrite = loc("uZAliasWrite"); locZAliasMax = loc("uZAliasMax");
        locRtTex24 = loc("uRtTex24"); locTa0 = loc("uTa0"); locTa1 = loc("uTa1"); locAem = loc("uAem");
        locMulti = loc("uMulti");

        g.GenVertexArrays(1, &vao);
        g.BindVertexArray(vao);
        g.GenBuffers(1, &vbo);
        g.BindBuffer(kArrayBuffer, vbo);
        const GLsizei stride = sizeof(HwVertex);
        g.VertexAttribPointer(0, 2, kFloat, kFalse, stride, reinterpret_cast<const void *>(offsetof(HwVertex, x)));
        g.VertexAttribPointer(1, 1, kFloat, kFalse, stride, reinterpret_cast<const void *>(offsetof(HwVertex, z)));
        g.VertexAttribPointer(2, 4, kFloat, kFalse, stride, reinterpret_cast<const void *>(offsetof(HwVertex, r)));
        g.VertexAttribPointer(3, 3, kFloat, kFalse, stride, reinterpret_cast<const void *>(offsetof(HwVertex, s)));
        g.VertexAttribPointer(4, 2, kFloat, kFalse, stride, reinterpret_cast<const void *>(offsetof(HwVertex, u)));
        g.VertexAttribPointer(5, 4, kFloat, kFalse, stride, reinterpret_cast<const void *>(offsetof(HwVertex, cu0)));
        for (GLuint i = 0; i < 6; ++i)
            g.EnableVertexAttribArray(i);
        buildTables();
        {
            const GLuint sv = compile(GSGL::kVertexShader, kShuffleVs), sfs = compile(GSGL::kFragmentShader, kShuffleFs);
            if (sv && sfs)
            {
                shuffleProgram = g.CreateProgram();
                g.AttachShader(shuffleProgram, sv);
                g.AttachShader(shuffleProgram, sfs);
                g.LinkProgram(shuffleProgram);
                const auto sloc = [&](const char *name) { return g.GetUniformLocation(shuffleProgram, name); };
                locShInvSize = sloc("uInvSize"); locShSrc = sloc("uSrc"); locShSrcZ = sloc("uSrcZ"); locShZMax = sloc("uZMax");
                locShHs = sloc("uHs"); locShHd = sloc("uHd"); locShScale = sloc("uScale"); locShTexa = sloc("uTexa");
                g.GenVertexArrays(1, &shuffleVao);
                g.BindVertexArray(shuffleVao);
                g.GenBuffers(1, &shuffleVbo);
                g.BindBuffer(kArrayBuffer, shuffleVbo);
                g.VertexAttribPointer(0, 2, kFloat, kFalse, sizeof(ShuffleVertex), reinterpret_cast<const void *>(offsetof(ShuffleVertex, x)));
                g.VertexAttribPointer(1, 2, kFloat, kFalse, sizeof(ShuffleVertex), reinterpret_cast<const void *>(offsetof(ShuffleVertex, ox)));
                g.EnableVertexAttribArray(0);
                g.EnableVertexAttribArray(1);
                g.BindVertexArray(vao);
                g.BindBuffer(kArrayBuffer, vbo);
            }
        }
        {
            const GLuint pv = compile(GSGL::kVertexShader, kPresentVs), pf = compile(GSGL::kFragmentShader, kPresentFs);
            if (pv && pf)
            {
                presentProgram = g.CreateProgram();
                g.AttachShader(presentProgram, pv);
                g.AttachShader(presentProgram, pf);
                g.LinkProgram(presentProgram);
                locPresentSrc = g.GetUniformLocation(presentProgram, "uSrc");
                locPresentOffset = g.GetUniformLocation(presentProgram, "uSrcOffset");
                locPresentEdge = g.GetUniformLocation(presentProgram, "uSrcEdge");
                g.GenVertexArrays(1, &presentVao);
                g.BindVertexArray(vao);
            }
        }
        if (const char *s = std::getenv("PS2X_GS_HW_SCALE"); s && *s)
        {
            scaleX = scaleY = std::max(1.0f, static_cast<float>(std::atof(s)));
            fixedScale = true;
        }
        if (g.GetIntegerv)
        {
            GLint maxSize = 0, viewport[2] = {0, 0};
            g.GetIntegerv(0x0D33 /*MAX_TEXTURE_SIZE*/, &maxSize);
            g.GetIntegerv(0x0D3A /*MAX_VIEWPORT_DIMS*/, viewport);
            if (maxSize > 0)
                maxTextureSize = std::min<GLint>(maxSize, viewport[0] > 0 ? std::min(viewport[0], viewport[1]) : maxSize);
        }
        {
            const auto link = [&](const char *fs, GLuint &prog)
            {
                const GLuint pv = compile(GSGL::kVertexShader, kPresentVs), pf = compile(GSGL::kFragmentShader, fs);
                if (!pv || !pf)
                    return;
                prog = g.CreateProgram();
                g.AttachShader(prog, pv);
                g.AttachShader(prog, pf);
                g.LinkProgram(prog);
                GLint linked = 0;
                g.GetProgramiv(prog, kLinkStatus, &linked);
                if (!linked)
                {
                    g.DeleteProgram(prog);
                    prog = 0;
                }
            };
            link(kResolveFs, resolveProgram);
            link(kFxaaFs, fxaaProgram);
            if (resolveProgram)
            {
                locResolveSrc = g.GetUniformLocation(resolveProgram, "uSrc");
                locResolveRatio = g.GetUniformLocation(resolveProgram, "uRatio");
            }
            if (fxaaProgram)
                locFxaaSrc = g.GetUniformLocation(fxaaProgram, "uSrc");
        }
        std::fprintf(stderr, "[gs-hw] render-target renderer ready, scale %s %.2f x %.2f, largest texture %d (%s)\n",
                     fixedScale ? "fixed" : "from the window", scaleX, scaleY, maxTextureSize,
                     reinterpret_cast<const char *>(g.GetString(kRenderer)));
        initialized = true;
        return true;
    }

    // forward page tables of every texture format + inverse tables (in-page pixel index -> in-page x/y) of the render-target
    // formats, in one R16UI texture (2048 entries per row)
    void buildTables()
    {
        const Api &g = gl();
        std::vector<uint16_t> data;
        const uint32_t psms[] = {0x00, 0x01, 0x02, 0x0A, 0x13, 0x14, 0x1B, 0x24, 0x2C};
        for (const uint32_t psm : psms)
        {
            const GSSwizzle::Format &f = GSSwizzle::GetFormat(psm);
            if (!f.table || tableOffset.count(f.table))
                continue;
            const uint32_t size = 32u << (f.pageShiftX + f.pageShiftY);
            tableOffset[f.table] = static_cast<uint32_t>(data.size());
            data.insert(data.end(), f.table, f.table + size);
        }
        for (const uint32_t psm : {0x00u, 0x01u, 0x02u, 0x0Au, 0x30u, 0x31u, 0x32u, 0x3Au})
        {
            const GSSwizzle::Format &f = GSSwizzle::GetFormat(psm);
            const uint32_t pageSize = 1u << (f.pageShiftX + f.pageShiftY);
            inverseOffset[psm] = static_cast<uint32_t>(data.size());
            data.resize(data.size() + pageSize, 0);
            uint16_t *inv = &data[inverseOffset[psm]];
            for (uint32_t e = 0; e < pageSize; ++e)
                inv[f.table[e]] = static_cast<uint16_t>(e);
        }
        const uint32_t rows = static_cast<uint32_t>((data.size() + 2047u) / 2048u);
        data.resize(static_cast<size_t>(rows) * 2048u, 0);
        g.GenTextures(1, &tableTex);
        g.BindTexture(kTexture2D, tableTex);
        g.PixelStorei(kUnpackAlignment, 1);
        g.TexImage2D(kTexture2D, 0, 0x8234 /*R16UI*/, 2048, rows, 0, 0x8D94 /*RED_INTEGER*/, 0x1403 /*UNSIGNED_SHORT*/, data.data());
        g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        g.GenTextures(1, &paletteTex);
        g.BindTexture(kTexture2D, paletteTex);
        g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), 256, 1, 0, kRgba, kUnsignedByte, nullptr);
        g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        const char *texParamSetting = std::getenv("PS2X_GS_HW_TEXPARAM");
        useSamplers = g.GenSamplers && g.BindSampler && g.SamplerParameteri && !(texParamSetting && *texParamSetting == '1');
        if (useSamplers)
        {
            g.GenSamplers(8, drawSamplers);
            for (int i = 0; i < 8; ++i)
            {
                const GLint filter = (i & 1) ? kLinear : kNearest;
                g.SamplerParameteri(drawSamplers[i], kTextureMinFilter, filter);
                g.SamplerParameteri(drawSamplers[i], kTextureMagFilter, filter);
                g.SamplerParameteri(drawSamplers[i], kTextureWrapS, (i & 2) ? kClampToEdge : kRepeat);
                g.SamplerParameteri(drawSamplers[i], kTextureWrapT, (i & 4) ? kClampToEdge : kRepeat);
            }
            g.GenSamplers(1, &pointSampler);
            g.SamplerParameteri(pointSampler, kTextureMinFilter, kNearest);
            g.SamplerParameteri(pointSampler, kTextureMagFilter, kNearest);
            g.SamplerParameteri(pointSampler, kTextureWrapS, kClampToEdge);
            g.SamplerParameteri(pointSampler, kTextureWrapT, kClampToEdge);
            g.BindSampler(1u, pointSampler);
        }
        std::fprintf(stderr, "[gs-hw] draw textures: %s\n", useSamplers ? "sampler objects" : "glTexParameteri per draw");
        std::fprintf(stderr, "[gs-hw] track batches: %s\n", multiTex && useSamplers ? "multi-texture (bindless paletted textures)" : "one texture each");
    }

    // ---- render targets -------------------------------------------------------------------------------------------
    RenderTarget &target(uint32_t fbp, uint32_t fbw)
    {
        for (RenderTarget &t : targets)
            if (t.fbp == fbp && t.fbw >= fbw)
                return t;
        static const bool rtLog = std::getenv("GOW_GS_HW_RTLOG") != nullptr;
        if (rtLog)
            std::fprintf(stderr, "[gs-hw-rt] new/grow fbp=%u fbw=%u\n", fbp, fbw);
        for (RenderTarget &t : targets) // grow an existing one
            if (t.fbp == fbp)
            {
                destroy(t);
                createTarget(t, fbp, fbw);
                return t;
            }
        targets.emplace_back();
        createTarget(targets.back(), fbp, fbw);
        return targets.back();
    }

    void destroy(RenderTarget &t)
    {
        const Api &g = gl();
        if (t.fbo) g.DeleteFramebuffers(1, &t.fbo);
        if (t.color) g.DeleteTextures(1, &t.color);
        if (t.depth) g.DeleteTextures(1, &t.depth);
        t = {};
    }

    void createTarget(RenderTarget &t, uint32_t fbp, uint32_t fbw)
    {
        const Api &g = gl();
        t.fbp = fbp;
        t.psm = 0;
        t.fbw = std::max<uint32_t>(fbw, 1u);
        t.pxW = t.fbw * 64u;
        t.pxH = 512u;
        t.glW = static_cast<uint32_t>(hostEdge(static_cast<float>(t.pxW), scaleX));
        t.glH = static_cast<uint32_t>(hostEdge(static_cast<float>(t.pxH), scaleY));
        g.GenTextures(1, &t.color);
        g.BindTexture(kTexture2D, t.color);
        g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), t.glW, t.glH, 0, kRgba, kUnsignedByte, nullptr);
        g.TexParameteri(kTexture2D, kTextureMinFilter, kLinear);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kLinear);
        g.GenFramebuffers(1, &t.fbo);
        g.BindFramebuffer(kFramebuffer, t.fbo);
        g.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, t.color, 0);
        g.ClearColor(0.f, 0.f, 0.f, 0.f);
        g.Clear(kColorBufferBit);
        std::fprintf(stderr, "[gs-hw] render target fbp=%u fbw=%u -> %ux%u\n", fbp, t.fbw, t.glW, t.glH);
    }

    void attachDepth(RenderTarget &t, uint32_t zbp)
    {
        const Api &g = gl();
        if (!t.depth)
        {
            g.GenTextures(1, &t.depth);
            g.BindTexture(kTexture2D, t.depth);
            g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kDepthComponent32F), t.glW, t.glH, 0, kDepthComponent, kFloat, nullptr);
            g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
            g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
            g.BindFramebuffer(kFramebuffer, t.fbo);
            g.FramebufferTexture2D(kFramebuffer, kDepthAttachment, kTexture2D, t.depth, 0);
            g.ClearDepth(0.0);
            g.Clear(kDepthBufferBit);
        }
        t.zbp = zbp;
    }

    // ---- textures -------------------------------------------------------------------------------------------------
    static bool isIndexed(uint8_t psm)
    {
        return psm == GS_PSM_T8 || psm == GS_PSM_T8H || psm == GS_PSM_T4 || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    Texture &textureFor(const GSDrawState &s)
    {
        const GSTex0Reg &t = s.context.tex0;
        uint64_t key = t.tbp0 | (static_cast<uint64_t>(t.tbw) << 14) | (static_cast<uint64_t>(t.psm & 63) << 20) |
                       (static_cast<uint64_t>(s.textureWidth) << 26) | (static_cast<uint64_t>(s.textureHeight) << 38);
        key = key * 1099511628211ull ^ (static_cast<uint64_t>(s.texa.ta0) | (static_cast<uint64_t>(s.texa.ta1) << 8) | (static_cast<uint64_t>(s.texa.aem) << 16));
        if (isIndexed(t.psm))
        {
            key = key * 1099511628211ull ^ clutHash;
            key = key * 1099511628211ull ^ (t.cpsm | (t.csm << 8) | (t.csa << 16));
        }
        key ^= bankKey(t.tbp0);
        Texture &tex = textures[key];
        tex.lastUse = ++useCounter;
        if (tex.valid)
        {
            ++stats.texHits;
            return tex;
        }
        ++stats.texDecodes;
        classifyTexture(s);
        const Api &g = gl();
        std::vector<uint32_t> pixels;
        decodeDirect(s, pixels);
        static const int texDumpLimit = std::getenv("GOW_GS_HW_TEXDUMP") ? std::atoi(std::getenv("GOW_GS_HW_TEXDUMP")) : 0;
        static int texDumped = 0;
        if (texDumped < texDumpLimit && s.textureWidth > 16)
        {
            char name[96];
            std::snprintf(name, sizeof(name), "gs_hw_tex_%02d_tbp%x_psm%u_%ux%u.ppm", texDumped++, t.tbp0, t.psm, s.textureWidth, s.textureHeight);
            if (FILE *f = std::fopen(name, "wb"))
            {
                std::fprintf(f, "P6 %u %u 255 ", s.textureWidth, s.textureHeight);
                for (uint32_t px : pixels)
                {
                    const uint8_t rgb[3] = {static_cast<uint8_t>(px), static_cast<uint8_t>(px >> 8), static_cast<uint8_t>(px >> 16)};
                    std::fwrite(rgb, 1, 3, f);
                }
                std::fclose(f);
            }
        }
        tex.width = std::max<uint32_t>(1u, s.textureWidth);
        tex.height = std::max<uint32_t>(1u, s.textureHeight);
        tex.blockLo = t.tbp0;
        tex.blockHi = t.tbp0 + spanBlocks(t.psm, t.tbw, tex.height);
        if (tex.id && retireIfHandled(tex.id)) // a texture with a bindless handle can't be re-specified
            tex.id = 0;
        if (!tex.id)
            g.GenTextures(1, &tex.id);
        g.BindTexture(kTexture2D, tex.id);
        g.PixelStorei(kUnpackAlignment, 4);
        g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), tex.width, tex.height, 0, kRgba, kUnsignedByte, pixels.data());
        // complete without mipmaps, so a multi-texture batch can take a bindless handle to it (draws use sampler objects)
        g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        tex.valid = true;
        if (textures.size() > 6000u)
            evictOld();
        return tex;
    }

    // Texels of a direct-colour texture read from GS memory with the swizzle tables, alpha expanded by TEXA like the GS
    // texture unit (CT24: TA0 / AEM, CT16: TA0/TA1 by the alpha bit).
    void decodeDirect(const GSDrawState &s, std::vector<uint32_t> &out)
    {
        const GSTex0Reg &t = s.context.tex0;
        const GSSwizzle::Format &f = GSSwizzle::GetFormat(t.psm);
        const uint32_t w = std::max<uint32_t>(1u, s.textureWidth), h = std::max<uint32_t>(1u, s.textureHeight);
        const bool sixteen = f.kind == GSSwizzle::Kind::Bits16;
        if (!vram || !f.table || !(sixteen || f.kind == GSSwizzle::Kind::Bits32 || f.kind == GSSwizzle::Kind::Bits24))
        {
            store.DecodeTextureRgba(s, out); // formats without a direct layout (none seen in this game)
            return;
        }
        out.resize(static_cast<size_t>(w) * h);
        for (uint32_t y = 0; y < h; ++y)
        {
            uint32_t *line = out.data() + static_cast<size_t>(y) * w;
            // One row at a time with the format resolved once (GSMem::ReadColorRun, same page tables as GSSwizzle):
            // big direct-colour textures (CT24 views of CT32 uploads in the Aegean Sea) were decoded per texel.
            if (!GSMem::ReadColorRun(vram, t.psm, t.tbp0, t.tbw, 0u, y, w, line))
            {
                const GSSwizzle::AxisPart row = GSSwizzle::RowPart(f, t.tbp0, t.tbw, y);
                for (uint32_t x = 0; x < w; ++x)
                {
                    const GSSwizzle::Location at = GSSwizzle::Combine(f, row, GSSwizzle::ColumnPart(f, x));
                    line[x] = GSSwizzle::LoadAt(f, vram + at.byte, at.shift);
                }
            }
            for (uint32_t x = 0; x < w; ++x)
                line[x] = GSCpuInternal::applyTexa(s.texa, t.psm, sixteen ? GSCpuInternal::Rgba5551ToRgba8888(static_cast<uint16_t>(line[x])) : line[x]);
        }
        static const bool check = std::getenv("GOW_GS_TEXCHECK") != nullptr;
        if (check)
        {
            static int mismatches = 0, checked = 0;
            for (uint32_t y = 0; y < h; ++y)
            {
                const GSSwizzle::AxisPart row = GSSwizzle::RowPart(f, t.tbp0, t.tbw, y);
                for (uint32_t x = 0; x < w; ++x)
                {
                    const GSSwizzle::Location at = GSSwizzle::Combine(f, row, GSSwizzle::ColumnPart(f, x));
                    const uint32_t raw = GSSwizzle::LoadAt(f, vram + at.byte, at.shift);
                    const uint32_t ref = GSCpuInternal::applyTexa(s.texa, t.psm, sixteen ? GSCpuInternal::Rgba5551ToRgba8888(static_cast<uint16_t>(raw)) : raw);
                    if (ref != out[static_cast<size_t>(y) * w + x] && mismatches++ < 20)
                        std::fprintf(stderr, "[gs-texcheck] psm=%u tbp=%x tbw=%u %ux%u at %u,%u ref=%08x run=%08x\n", t.psm, t.tbp0, t.tbw, w, h, x, y, ref, out[static_cast<size_t>(y) * w + x]);
                }
            }
            if (++checked % 200 == 0)
                std::fprintf(stderr, "[gs-texcheck] %d textures checked, %d mismatching texels\n", checked, mismatches);
        }
    }

    // Index texture of a paletted format: the raw indices, read from GS memory with the swizzle tables. Independent of
    // the CLUT, so palette changes (animated CLUTs, the same image with several palettes) cost nothing.
    Texture &indexTextureFor(const GSDrawState &s)
    {
        const GSTex0Reg &t = s.context.tex0;
        const uint64_t key = ((1ull << 63) | t.tbp0 | (static_cast<uint64_t>(t.tbw) << 14) | (static_cast<uint64_t>(t.psm & 63) << 20) |
                              (static_cast<uint64_t>(s.textureWidth) << 26) | (static_cast<uint64_t>(s.textureHeight) << 38)) ^ bankKey(t.tbp0);
        Texture &tex = textures[key];
        tex.lastUse = ++useCounter;
        if (tex.valid)
        {
            ++stats.texHits;
            return tex;
        }
        ++stats.texDecodes;
        classifyTexture(s);
        tex.width = std::max<uint32_t>(1u, s.textureWidth);
        tex.height = std::max<uint32_t>(1u, s.textureHeight);
        std::vector<uint8_t> indices(static_cast<size_t>(tex.width) * tex.height);
        for (uint32_t y = 0; y < tex.height; ++y)
            GSMem::ReadIndexRun(vram, t.psm, t.tbp0, t.tbw, 0u, y, tex.width,
                                indices.data() + static_cast<size_t>(y) * tex.width);
        static const long idxDumpTbp = std::getenv("GOW_GS_HW_PALDUMP") ? std::strtol(std::getenv("GOW_GS_HW_PALDUMP"), nullptr, 16) : -1;
        static int idxDumped = 0;
        // GOW_GS_HW_PALDUMPMAX=<n>: dump the first n decodes of that block's index texture (default 4)
        static const int idxDumpMax = std::getenv("GOW_GS_HW_PALDUMPMAX") ? std::atoi(std::getenv("GOW_GS_HW_PALDUMPMAX")) : 4;
        if (idxDumpTbp >= 0 && static_cast<long>(t.tbp0) == idxDumpTbp && idxDumped < idxDumpMax)
        {
            ++idxDumped;
            uint32_t hist[256] = {};
            for (uint8_t i : indices)
                ++hist[i];
            uint32_t pageHash = 2166136261u;
            for (uint32_t i = 0; i < 8192u; ++i)
                pageHash = (pageHash ^ vram[static_cast<size_t>(t.tbp0) * 256u + i]) * 16777619u;
            std::fprintf(stderr, "[gs-hw-idx] tbp=%x page hash %08x %ux%u psm=%u tbw=%u (index:count)", t.tbp0, pageHash, tex.width, tex.height, t.psm, t.tbw);
            for (int i = 0; i < 256; ++i)
                if (hist[i])
                    std::fprintf(stderr, " %d:%u", i, hist[i]);
            std::fprintf(stderr, "\n");
            char name[64];
            std::snprintf(name, sizeof(name), "gs_hw_idx_%d_tbp%x_%ux%u.pgm", idxDumped, t.tbp0, tex.width, tex.height);
            if (FILE *f = std::fopen(name, "wb"))
            {
                std::fprintf(f, "P5 %u %u 255 ", tex.width, tex.height);
                std::fwrite(indices.data(), 1, indices.size(), f);
                std::fclose(f);
            }
        }
        tex.blockLo = t.tbp0;
        tex.blockHi = t.tbp0 + spanBlocks(t.psm, t.tbw, tex.height);
        const Api &g = gl();
        if (tex.id && retireIfHandled(tex.id)) // a texture with a bindless handle can't be re-specified
            tex.id = 0;
        if (!tex.id)
            g.GenTextures(1, &tex.id);
        g.BindTexture(kTexture2D, tex.id);
        g.PixelStorei(kUnpackAlignment, 1);
        g.TexImage2D(kTexture2D, 0, 0x8229 /*R8*/, tex.width, tex.height, 0, 0x1903 /*RED*/, kUnsignedByte, indices.data());
        g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        tex.valid = true;
        if (textures.size() > 6000u)
            evictOld();
        return tex;
    }

    // 256x1 RGBA palette of the current CLUT as the draw reads it (format, offset, TEXA alpha)
    std::unordered_map<uint64_t, GLuint> palettes;
    GLuint paletteFor(const GSDrawState &s)
    {
        const GSTex0Reg &t = s.context.tex0;
        uint64_t key = clutHash;
        key = key * 1099511628211ull ^ (t.cpsm | (t.csm << 8) | (t.csa << 16) | (static_cast<uint64_t>(t.psm & 63) << 24));
        key = key * 1099511628211ull ^ (static_cast<uint64_t>(s.texa.ta0) | (static_cast<uint64_t>(s.texa.ta1) << 8) | (static_cast<uint64_t>(s.texa.aem) << 16));
        // GOW_GS_HW_PALDUMP=<tbp hex>: debug, print the palette of each CLUT (cbp) the draws textured from that block use (rgba per entry)
        static const long palDumpTbp = std::getenv("GOW_GS_HW_PALDUMP") ? std::strtol(std::getenv("GOW_GS_HW_PALDUMP"), nullptr, 16) : -1;
        static std::vector<uint32_t> palDumpedCbp; // one dump per CLUT address
        if (palDumpTbp >= 0 && static_cast<long>(t.tbp0) == palDumpTbp && palDumpedCbp.size() < 8 &&
            std::find(palDumpedCbp.begin(), palDumpedCbp.end(), t.cbp) == palDumpedCbp.end())
        {
            palDumpedCbp.push_back(t.cbp);
            uint32_t colors[256];
            store.BuildPalette(s, colors);
            std::fprintf(stderr, "[gs-hw-pal] tbp=%x cbp=%x cpsm=%u csm=%u csa=%u:", t.tbp0, t.cbp, t.cpsm, t.csm, t.csa);
            for (int i = 0; i < 256; ++i)
                std::fprintf(stderr, "%s%08x", (i % 16) ? " " : "\n  ", colors[i]);
            std::fprintf(stderr, "\n");
        }
        const auto it = palettes.find(key);
        if (it != palettes.end())
            return it->second;
        const Api &g = gl();
        if (palettes.size() > 4096u)
        {
            for (auto &kv : palettes)
                if (!retireIfHandled(kv.second))
                    g.DeleteTextures(1, &kv.second);
            palettes.clear();
        }
        uint32_t colors[256];
        store.BuildPalette(s, colors);
        GLuint id = 0;
        g.GenTextures(1, &id);
        g.BindTexture(kTexture2D, id);
        g.PixelStorei(kUnpackAlignment, 4);
        g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), 256, 1, 0, kRgba, kUnsignedByte, colors);
        g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        palettes[key] = id;
        return id;
    }

    void evictOld()
    {
        const Api &g = gl();
        for (auto it = textures.begin(); it != textures.end();)
        {
            if (it->second.lastUse + 3000u < useCounter)
            {
                if (it->second.id && !retireIfHandled(it->second.id))
                    g.DeleteTextures(1, &it->second.id);
                it = textures.erase(it);
            }
            else
                ++it;
        }
    }

    void invalidateBlocks(uint32_t lo, uint32_t hi)
    {
        for (auto &kv : textures)
        {
            Texture &t = kv.second;
            if (t.valid && t.blockLo < hi && lo < t.blockHi)
                t.valid = false;
        }
    }

    // The render target whose memory range holds the texture's first block (and was not overwritten by an upload since).
    // Formats that live only in bits 24-31 (T8H, T4HL, T4HH) are never written by a 24 bit target (CT24 colour, Z24): the
    // game keeps uploaded textures there, so such a target is not their source.
    RenderTarget *findReinterpretSource(uint32_t tbp, uint8_t tpsm)
    {
        const bool highByte = tpsm == GS_PSM_T8H || tpsm == GS_PSM_T4HL || tpsm == GS_PSM_T4HH;
        for (RenderTarget &t : targets)
        {
            if (t.usedW == 0u || (highByte && t.psm == GS_PSM_CT24) || overwrittenByDepth(t))
                continue;
            const uint32_t tlo = t.fbp * 32u, thi = tlo + spanBlocks(t.psm, t.fbw, t.usedH);
            if (tbp < tlo || tbp >= thi)
                continue;
            if (!uploadedSinceDraw(t, tbp))
                return &t;
        }
        return nullptr;
    }

    // True when the game uploaded new pixels at `tbp` after the target's last draw: the memory then holds the upload,
    // not the target's picture (e.g. FMV frames uploaded where a temporary target lived), so the texture comes from
    // the store.
    // True when another target's depth buffer lives in this target's memory (ZBP == its FBP) and was written after this
    // target's last colour draw: the memory then holds Z, not the colour picture. Example: the movie player draws its
    // pictures into fbp 104, which is the gameplay Z buffer; after the movie the depth writes replace them, and the
    // game's passes that read the Z memory as PSMCT24 (fog/DOF strips into fbp 320) must not see the old movie frame.
    // GOW-Port: the target whose depth buffer holds the texture's first block, when that depth was written after any
    // colour draw there (overwrittenByDepth): the texture reads the Z words through the Z format's layout. The game's
    // fog/DOF strips read the gameplay Z buffer (fbp 104) as PSMCT24; they were decoded on the CPU from GS memory that
    // never held the GPU's depth (a 1024x1024 decode and upload every frame, with stale contents).
    RenderTarget *findDepthReinterpretSource(uint32_t tbp, const RenderTarget &drawing)
    {
        if ((tbp % 32u) != 0u)
            return nullptr;
        RenderTarget *best = nullptr;
        for (RenderTarget &t : targets)
        {
            if (!t.depth || t.lastDepthSeq == 0u || t.zbp != tbp / 32u || &t == &drawing)
                continue;
            if (RenderTarget *colour = findTarget(t.zbp))
                if (colour->lastDrawSeq > t.lastDepthSeq)
                    continue; // a colour picture was drawn there after the depth
            if (uploadAfter(tbp, t.lastDepthSeq))
                continue;
            if (!best || t.lastDepthSeq > best->lastDepthSeq)
                best = &t;
        }
        return best;
    }

    bool uploadAfter(uint32_t tbp, uint64_t seq) const
    {
        for (const UploadRecord &u : uploadLog)
            if (u.seq > seq && u.lo <= tbp && tbp < u.hi)
                return true;
        return false;
    }

    // GOW-Port: GOW_GS_HW_ZCOLOR=0 decodes Z-as-colour reads on the CPU again (for comparisons)
    static bool depthAsColorOff()
    {
        static const bool off = [] { const char *v = std::getenv("GOW_GS_HW_ZCOLOR"); return v && v[0] == '0'; }();
        return off;
    }

    bool overwrittenByDepth(const RenderTarget &t) const
    {
        for (const RenderTarget &o : targets)
            if (&o != &t && o.depth && o.zbp == t.fbp && o.lastDepthSeq > t.lastDrawSeq)
                return true;
        return false;
    }

    bool uploadedSinceDraw(const RenderTarget &t, uint32_t tbp) const
    {
        for (const UploadRecord &u : uploadLog)
            if (u.seq > t.lastDrawSeq && u.lo <= tbp && tbp < u.hi)
                return true;
        return false;
    }

    void setupReinterpret(const GSDrawState &s, RenderTarget &rt, bool depthOwner = false)
    {
        const Api &g = gl();
        const GSContext &c = s.context;
        const GSSwizzle::Format &tf = GSSwizzle::GetFormat(c.tex0.psm);
        const uint8_t ownerPsm = depthOwner ? rt.zpsm : rt.psm;
        const GSSwizzle::Format &rf = GSSwizzle::GetFormat(ownerPsm);
        const auto offsetOf = [&](const uint16_t *table) { const auto it = tableOffset.find(table); return it == tableOffset.end() ? 0u : it->second; };
        int kind = 3, texelBits = 8;
        switch (tf.kind)
        {
        case GSSwizzle::Kind::Bits32: kind = 0; texelBits = 32; break;
        case GSSwizzle::Kind::Bits24: kind = 1; texelBits = 24; break;
        case GSSwizzle::Kind::Bits16: kind = 2; texelBits = 16; break;
        case GSSwizzle::Kind::Bits8: kind = 3; texelBits = 8; break;
        default: kind = 3; texelBits = 4; break;
        }
        if (kind == 3)
        {
            uint32_t palette[256];
            store.BuildPalette(s, palette);
            g.ActiveTexture(kTexture0 + 3);
            g.BindTexture(kTexture2D, paletteTex);
            g.PixelStorei(kUnpackAlignment, 4);
            g.TexSubImage2D(kTexture2D, 0, 0, 0, 256, 1, kRgba, kUnsignedByte, palette);
        }
        g.ActiveTexture(kTexture0 + 1);
        g.BindTexture(kTexture2D, depthOwner ? rt.depth : rt.color);
        if (!useSamplers)
        {
            g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
            g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        }
        g.ActiveTexture(kTexture0 + 2);
        g.BindTexture(kTexture2D, tableTex);
        g.ActiveTexture(kTexture0);
        setUniform1i(g, locRtColor, 1);
        setUniform1i(g, locTables, 2);
        setUniform1i(g, locPalette, 3);
        setUniform4i(g, locTexFmt, tf.pageShiftX, tf.pageShiftY, tf.pixelsPerPageShift, tf.unpackedShift);
        setUniform4i(g, locTexFmt2, tf.bitOffset, texelBits, static_cast<GLint>(offsetOf(tf.table)), kind);
        const auto inv = inverseOffset.find(ownerPsm);
        const GLint zbits = !depthOwner ? 0 : (ownerPsm == 0x32u || ownerPsm == 0x3Au) ? 16 : ownerPsm == 0x31u ? 24 : 32;
        setUniform4i(g, locRtFmt, rf.pageShiftX, rf.pageShiftY, rf.pixelsPerPageShift, 1 << rf.unpackedShift);
        setUniform4i(g, locRtFmt2, inv == inverseOffset.end() ? 0 : static_cast<GLint>(inv->second),
                    static_cast<GLint>(depthOwner ? rt.zbp : rt.fbp), static_cast<GLint>(rt.fbw), zbits);
        setUniform4i(g, locTex0, static_cast<GLint>(c.tex0.tbp0), c.tex0.tbw, s.textureWidth, s.textureHeight);
        setUniform2f(g, locRtScale, scaleX, scaleY);
    }

    // ---- CLUT from a render target --------------------------------------------------------------------------------
    // A CLUT whose source memory a render target was drawn into is read from that target on the GPU: one pass writes the
    // raw source words (reinterpreting fetch, CPSM view of the target) into a 256x1 target, the 1 KB result goes to the
    // CLUT store. Results are cached per target version, so a target read many times per frame costs one pass.
    GLuint clutProgram = 0, clutFbo = 0, clutTex = 0, clutCoordTex = 0;
    GLint locClTables = -1, locClRtColor = -1, locClCoords = -1, locClTexFmt = -1, locClTexFmt2 = -1, locClRtFmt = -1, locClRtFmt2 = -1,
          locClTex0 = -1, locClRtPx = -1;
    std::unordered_map<uint64_t, std::vector<uint32_t>> clutCache;

    bool ensureClutProgram()
    {
        if (clutProgram)
            return true;
        const Api &g = gl();
        const GLuint v = compile(GSGL::kVertexShader, kPresentVs), f = compile(GSGL::kFragmentShader, {kClutFsHead, kReinterpretSource, kClutFsMain});
        if (!v || !f)
            return false;
        clutProgram = g.CreateProgram();
        g.AttachShader(clutProgram, v);
        g.AttachShader(clutProgram, f);
        g.LinkProgram(clutProgram);
        const auto loc = [&](const char *name) { return g.GetUniformLocation(clutProgram, name); };
        locClTables = loc("uTables"); locClRtColor = loc("uRtColor"); locClCoords = loc("uCoords"); locClTexFmt = loc("uTexFmt");
        locClTexFmt2 = loc("uTexFmt2"); locClRtFmt = loc("uRtFmt"); locClRtFmt2 = loc("uRtFmt2"); locClTex0 = loc("uTex0"); locClRtPx = loc("uRtPx");
        g.GenTextures(1, &clutTex);
        g.BindTexture(kTexture2D, clutTex);
        g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), 256, 1, 0, kRgba, kUnsignedByte, nullptr);
        g.GenTextures(1, &clutCoordTex);
        g.BindTexture(kTexture2D, clutCoordTex);
        g.TexImage2D(kTexture2D, 0, 0x823A /*RG16UI*/, 256, 1, 0, 0x8228 /*RG_INTEGER*/, 0x1403 /*UNSIGNED_SHORT*/, nullptr);
        g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        g.GenFramebuffers(1, &clutFbo);
        g.BindFramebuffer(kFramebuffer, clutFbo);
        g.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, clutTex, 0);
        return true;
    }

    bool clutFromTarget(const GSTex0Reg &tex0, uint32_t width, const uint16_t *xy, uint32_t count, uint32_t *words)
    {
        RenderTarget *rt = findReinterpretSource(tex0.cbp, tex0.cpsm);
        if (!rt || count == 0u || count > 256u || !ensureClutProgram())
            return false;
        uint64_t key = 1469598103934665603ull;
        const auto mix = [&key](uint64_t v) { key = (key ^ v) * 1099511628211ull; };
        mix(rt->fbp); mix(rt->version); mix(tex0.cbp); mix(tex0.cpsm); mix(width); mix(count);
        for (uint32_t i = 0; i < count * 2u; ++i)
            mix(xy[i]);
        if (texSrcDiag)
            ++texSources["clut-from-rt psm=" + std::to_string(rt->psm)];
        if (const auto it = clutCache.find(key); it != clutCache.end())
        {
            std::memcpy(words, it->second.data(), count * sizeof(uint32_t));
            return true;
        }
        const Api &g = gl();
        const GSSwizzle::Format &tf = GSSwizzle::GetFormat(tex0.cpsm);
        const GSSwizzle::Format &rf = GSSwizzle::GetFormat(rt->psm);
        const auto table = tableOffset.find(tf.table);
        const auto inv = inverseOffset.find(rt->psm);
        if (table == tableOffset.end() || inv == inverseOffset.end())
            return false;
        const int texelBits = tf.kind == GSSwizzle::Kind::Bits32 ? 32 : tf.kind == GSSwizzle::Kind::Bits24 ? 24 : 16;
        g.UseProgram(clutProgram);
        g.ActiveTexture(kTexture0 + 1);
        g.BindTexture(kTexture2D, rt->color);
        if (!useSamplers)
        {
            g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
            g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        }
        g.ActiveTexture(kTexture0 + 2);
        g.BindTexture(kTexture2D, tableTex);
        g.ActiveTexture(kTexture0 + 3);
        g.BindTexture(kTexture2D, clutCoordTex);
        g.PixelStorei(kUnpackAlignment, 2);
        g.TexSubImage2D(kTexture2D, 0, 0, 0, static_cast<GLsizei>(count), 1, 0x8228 /*RG_INTEGER*/, 0x1403 /*UNSIGNED_SHORT*/, xy);
        g.ActiveTexture(kTexture0);
        g.Uniform1i(locClRtColor, 1);
        g.Uniform1i(locClTables, 2);
        g.Uniform1i(locClCoords, 3);
        g.Uniform4i(locClTexFmt, tf.pageShiftX, tf.pageShiftY, tf.pixelsPerPageShift, tf.unpackedShift);
        g.Uniform4i(locClTexFmt2, tf.bitOffset, texelBits, static_cast<GLint>(table->second), 0);
        g.Uniform4i(locClRtFmt, rf.pageShiftX, rf.pageShiftY, rf.pixelsPerPageShift, 1 << rf.unpackedShift);
        g.Uniform4i(locClRtFmt2, static_cast<GLint>(inv->second), static_cast<GLint>(rt->fbp), static_cast<GLint>(rt->fbw), 0);
        g.Uniform4i(locClTex0, static_cast<GLint>(tex0.cbp), static_cast<GLint>(width), 256, 256);
        g.Uniform2f(locClRtPx, static_cast<float>(rt->pxW), static_cast<float>(rt->pxH));
        g.BindFramebuffer(kFramebuffer, clutFbo);
        g.Disable(kBlend);
        g.Disable(kDepthTest);
        g.Disable(kScissorTest);
        g.ColorMask(kTrue, kTrue, kTrue, kTrue);
        g.Viewport(0, 0, static_cast<GLsizei>(count), 1);
        g.BindVertexArray(presentVao);
        g.DrawArrays(kTriangles, 0, 3);
        g.PixelStorei(kPackAlignment, 4);
        g.ReadPixels(0, 0, static_cast<GLsizei>(count), 1, kRgba, kUnsignedByte, words);
        g.BindVertexArray(vao);
        g.UseProgram(program);
        g.BindBuffer(kArrayBuffer, vbo);
        if (clutCache.size() > 4096u)
            clutCache.clear();
        clutCache.emplace(key, std::vector<uint32_t>(words, words + count));
        return true;
    }

    // ---- drawing --------------------------------------------------------------------------------------------------
    static bool sameState(const GSDrawState &a, const GSDrawState &b)
    {
        return std::memcmp(&a, &b, sizeof(GSDrawState)) == 0;
    }

    // PS2X_GS_HW_BREAKS=1 (diagnostic): why each GL draw's batch ended, counted per reason (for a state change, the
    // first GSDrawState field that differs), printed every 300 presents as a share of the draws.
    // RC: PS2X_GS_HW_OVERLAY_TINT=1 (test aid): draws the game marked as its 2D overlay are tinted green.
    static bool overlayTint()
    {
        static const bool on = [] { const char *v = std::getenv("PS2X_GS_HW_OVERLAY_TINT"); return v && *v == '1'; }();
        return on;
    }
    static bool breakDiagEnabled()
    {
        static const bool on = [] { const char *v = std::getenv("PS2X_GS_HW_BREAKS"); return v && (*v == '1' || *v == '2'); }();
        return on;
    }
    const char *breakWhy = nullptr;
    std::map<std::string, uint64_t> breakCounts;
    uint64_t breakDraws = 0;
    void noteBreak(const char *why) { if (breakDiagEnabled()) breakWhy = why; }
    // kind: what the ended draw was (PS2X_GS_HW_BREAKS=2 splits the reasons by it), size: its triangles
    void countBreak(const char *kind = nullptr, uint64_t size = 0)
    {
        if (!breakDiagEnabled())
            return;
        std::string key = breakWhy ? breakWhy : "other";
        if (kind != nullptr && breakDetail())
        {
            key += std::string(" <- ") + kind;
            breakSizes[key] += size;
        }
        ++breakCounts[key];
        ++breakDraws;
    }
    static bool breakDetail()
    {
        static const bool on = [] { const char *v = std::getenv("PS2X_GS_HW_BREAKS"); return v && *v == '2'; }();
        return on;
    }
    std::map<std::string, uint64_t> breakSizes;
    std::string breakKind;
    const char *drawKind(const GSDrawState &s, const char *path, int32_t mode = -1)
    {
        breakKind = path;
        if (mode >= 0)
            breakKind += " m" + std::to_string(mode);
        const GSPrimType t = s.prim.type;
        if (mode < 0)
            breakKind += t == GS_PRIM_SPRITE ? " sprite" : (t == GS_PRIM_LINE || t == GS_PRIM_LINESTRIP) ? " line" : " tri";
        breakKind += !s.prim.tme ? " untextured" : isIndexed(s.context.tex0.psm) ? " indexed" : " direct";
        if (s.prim.abe)
            breakKind += " blended";
        return breakKind.c_str();
    }
    static const char *stateDiff(const GSDrawState &a, const GSDrawState &b)
    {
#define RC_FIELD(member, name) \
    if (std::memcmp(&a.member, &b.member, sizeof(a.member)) != 0) return name;
        RC_FIELD(context.frame, "state: FRAME")
        RC_FIELD(context.scissor, "state: SCISSOR")
        if (std::memcmp(&a.context.tex0, &b.context.tex0, sizeof(a.context.tex0)) != 0)
        {
            if (!a.prim.tme && !b.prim.tme)
                return "state: TEX0 (texturing off)";
            if (a.context.tex0.tbp0 == b.context.tex0.tbp0 && a.context.tex0.psm == b.context.tex0.psm)
                return "state: TEX0 (same texture: CLUT/TFX/TCC fields)";
            return "state: TEX0 (another texture)";
        }
        RC_FIELD(context.xyoffset, "state: XYOFFSET")
        RC_FIELD(context.zbuf, "state: ZBUF")
        RC_FIELD(context.tex1, "state: TEX1")
        RC_FIELD(context.miptbp1, "state: MIPTBP")
        RC_FIELD(context.miptbp2, "state: MIPTBP")
        RC_FIELD(context.clamp, "state: CLAMP")
        if (a.context.alpha != b.context.alpha)
        {
            if (!a.prim.abe && !b.prim.abe)
                return "state: ALPHA (blending off)";
            const uint64_t x = a.context.alpha ^ b.context.alpha;
            if ((x & 0xFFull) == 0u && ((a.context.alpha >> 4) & 3u) != 2u)
                return "state: ALPHA (FIX unused)";
            return "state: ALPHA (blend)";
        }
        RC_FIELD(context.test, "state: TEST")
        RC_FIELD(context.fba, "state: FBA")
        RC_FIELD(prim, "state: PRIM")
        RC_FIELD(texa, "state: TEXA")
        RC_FIELD(texclut, "state: TEXCLUT")
        RC_FIELD(pabe, "state: PABE")
        RC_FIELD(colclamp, "state: COLCLAMP")
        RC_FIELD(dthe, "state: DTHE/DIMX/SCANMSK")
        RC_FIELD(dimx, "state: DTHE/DIMX/SCANMSK")
        RC_FIELD(scanmsk, "state: DTHE/DIMX/SCANMSK")
        RC_FIELD(fogR, "state: FOGCOL")
        RC_FIELD(fogG, "state: FOGCOL")
        RC_FIELD(fogB, "state: FOGCOL")
        RC_FIELD(textureWidth, "state: texture size")
        RC_FIELD(textureHeight, "state: texture size")
        RC_FIELD(linearFilter, "state: filter")
        RC_FIELD(overlay, "state: overlay")
#undef RC_FIELD
        return "state: padding bytes";
    }
    void reportBreaks()
    {
        if (!breakDiagEnabled() || presentCount % 300 != 0 || breakDraws == 0)
            return;
        std::vector<std::pair<uint64_t, std::string>> rows;
        for (const auto &kv : breakCounts)
            rows.emplace_back(kv.second, kv.first);
        std::sort(rows.rbegin(), rows.rend());
        std::string line;
        for (const auto &r : rows)
        {
            line += (breakDetail() ? "\n    " : " | ") + r.second + " " + std::to_string(r.first * 1000 / breakDraws / 10.0).substr(0, 4) + "%";
            if (breakDetail())
                line += " (" + std::to_string(breakSizes[r.second] / std::max<uint64_t>(r.first, 1)) + " triangles a draw)";
        }
        breakSizes.clear();
        std::fprintf(stderr, "[gs-hw-breaks] %llu draws in 300 presents (%.0f a present)%s\n", (unsigned long long)breakDraws,
                     breakDraws / 300.0, line.c_str());
        breakCounts.clear();
        breakDraws = 0;
    }

    void addVertex(const GSDrawState &s, const GSVertex &v, float u, float tv, float zmax)
    {
        const GSContext &c = s.context;
        if (pending.empty())
            firstRawZ = v.z;
        // The GS samples pixel (x, y) at the integer point (x, y); GL samples host pixel h at its centre h + 0.5. Shifting
        // by half a HOST pixel maps the PS2 sample of pixel x onto the centre of host pixel scale * x, so a primitive
        // covering PS2 pixels [x0, x1) covers host pixels [scale * x0, scale * x1) and its texture coordinates at host
        // pixel scale * x equal the PS2's at x. (Half a PS2 pixel moved every primitive one host pixel down and right at
        // 2x: host row/column 0 of every target stayed unpainted and each copy pass shifted the picture by a host pixel;
        // the filtered passes smeared that stale edge into the picture, the bright bar along the top and left.)
        // RC: per axis, the window-based scales differing
        HwVertex h;
        h.x = v.x - static_cast<float>(c.xyoffset.ofx) / 16.0f + 0.5f / scaleX;
        h.y = v.y - static_cast<float>(c.xyoffset.ofy) / 16.0f + 0.5f / scaleY;
        // the Z buffer keeps only its low bits (Z24: 24, Z16: 16): a vertex Z of 1<<24 is stored as 0
        double zq = std::max(v.z, 0.0);
        if (zmax < 4294967295.0f)
            zq = static_cast<double>(static_cast<uint64_t>(zq) & (zmax < 70000.0f ? 0xFFFFull : 0xFFFFFFull));
        h.z = static_cast<float>(std::min(zq / zmax, 1.0));
        h.r = v.r; h.g = v.g; h.b = v.b; h.a = v.a;
        h.s = v.s; h.t = v.t; h.q = v.q;
        h.u = u; h.v = tv;
        pending.push_back(h);
    }

    static bool family16(uint8_t psm) { return psm == GS_PSM_CT16 || psm == GS_PSM_CT16S; }

    static float zMaxFor(uint8_t zpsm)
    {
        switch (zpsm)
        {
        case 0x30: return 4294967295.0f;
        case 0x32: case 0x3A: return 65535.0f;
        default: return 16777215.0f;
        }
    }

    // ---- channel shuffles (see kShuffleFs) -------------------------------------------------------------------------
    const std::vector<uint16_t> &inverseFor(uint32_t ownerPsm)
    {
        std::vector<uint16_t> &inv = ownerInverse[ownerPsm];
        if (inv.empty())
        {
            const GSSwizzle::Format &f = GSSwizzle::GetFormat(ownerPsm);
            inv.assign(2048u, 0);
            for (uint32_t e = 0; e < 2048u; ++e)
                inv[f.table[e]] = static_cast<uint16_t>(e);
        }
        return inv;
    }

    // pixel (x, y) of a 16 bit view (psm/base/bw) -> pixel and halfword of the 32 bit owner laid out as ownerPsm at fbp/fbw
    bool viewToOwner(uint32_t viewPsm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t ownerPsm, uint32_t fbp, uint32_t fbw,
                     uint32_t &ox, uint32_t &oy, uint32_t &half)
    {
        const uint32_t byte = GSSwizzle::Locate(GSSwizzle::GetFormat(viewPsm), base, bw, x, y).byte;
        const uint32_t word = byte >> 2, first = fbp * 2048u;
        if (word < first)
            return false;
        const uint32_t rel = word - first, page = rel >> 11u, e = inverseFor(ownerPsm)[rel & 2047u];
        half = (byte >> 1) & 1u;
        ox = (page % fbw) * 64u + (e & 63u);
        oy = (page / fbw) * 32u + (e >> 6u);
        return true;
    }

    // an 8x8 unit of the view at (x, y) -> an 8x8 owner block at (ox, oy), one halfword (checked at the far corner)
    bool unitToOwner(uint32_t viewPsm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t ownerPsm, uint32_t fbp, uint32_t fbw,
                     uint32_t &ox, uint32_t &oy, uint32_t &half)
    {
        uint32_t ex, ey, eh;
        return viewToOwner(viewPsm, base, bw, x, y, ownerPsm, fbp, fbw, ox, oy, half) &&
               viewToOwner(viewPsm, base, bw, x + 7u, y + 7u, ownerPsm, fbp, fbw, ex, ey, eh) && eh == half && ex == ox + 7u && ey == oy + 7u;
    }

    static uint32_t fbmsk16(uint32_t m)
    {
        return ((m >> 3) & 0x1Fu) | ((m >> 6) & 0x3E0u) | ((m >> 9) & 0x7C00u) | ((m >> 16) & 0x8000u);
    }

    // a sprite drawn through a 16 bit view of a 32 bit target, textured from a 16 bit view of a 32 bit target or a Z buffer,
    // 8 px aligned, copying texels 1:1: queued as a channel shuffle. False = not that shape (the caller decides).
    bool tryShuffle(const GSDrawState &s, const GSPrimitiveBatch &b)
    {
        const GSContext &c = s.context;
        const uint8_t tpsm = c.tex0.psm;
        const bool zTex = tpsm == 0x32 || tpsm == 0x3A;
        if (s.prim.type != GS_PRIM_SPRITE || !s.prim.tme || !s.prim.fst || s.prim.abe || !(family16(tpsm) || zTex))
            { shuffleWhy = 1; return false; }
        if ((c.test & 1u) != 0u && ((c.test >> 1) & 7u) != 1u) // alpha test other than ALWAYS
            { shuffleWhy = 2; return false; }
        if (((c.test >> 14) & 1u) != 0u) // DATE
            { shuffleWhy = 3; return false; }
        {
            // the texture function must pass the texel through: decal, or modulate by 128
            const GSVertex &v = b.vertices[1];
            const bool identity = c.tex0.tfx == 1 || (c.tex0.tfx == 0 && v.r == 128 && v.g == 128 && v.b == 128 && (!c.tex0.tcc || v.a == 128));
            if (!identity)
                { shuffleWhy = 4; return false; }
        }
        // each byte of the halfword must be fully written or fully kept
        const uint32_t m16 = fbmsk16(c.frame.fbmsk);
        const uint32_t lowByte = m16 & 0xFFu, highByte = m16 & 0xFF00u;
        if ((lowByte != 0u && lowByte != 0xFFu) || (highByte != 0u && highByte != 0xFF00u) || m16 == 0xFFFFu)
            { shuffleWhy = 5; return false; }
        // destination owner: an existing 32 bit target at FBP, or a new one
        RenderTarget *dst = findTarget(c.frame.fbp);
        if (dst && family16(dst->psm) && dst->usedW != 0u)
            { shuffleWhy = 6; return false; }
        // source owner
        if ((c.tex0.tbp0 % 32u) != 0u)
            { shuffleWhy = 7; return false; }
        // a Z16 view reads a Z buffer, or a colour target laid out as Z (the address mapping covers both)
        RenderTarget *src = nullptr;
        bool srcDepth = false;
        if (zTex)
            for (RenderTarget &t : targets)
                if (t.depth && t.zbp == c.tex0.tbp0 / 32u && t.fbp != t.zbp)
                {
                    src = &t;
                    srcDepth = true;
                }
        if (!src)
            if (RenderTarget *t = findTarget(c.tex0.tbp0 / 32u))
                if (!family16(t->psm) && t->usedW != 0u)
                    src = t;
        if (!src)
            { shuffleWhy = 8; return false; }
        // geometry: integer, 8 px aligned rectangle, texels 1:1 at an 8 px aligned offset
        const GSVertex &a = b.vertices[0], &e = b.vertices[1];
        const float ofx = c.xyoffset.ofx / 16.0f, ofy = c.xyoffset.ofy / 16.0f;
        const float fx0 = std::min(a.x, e.x) - ofx, fx1 = std::max(a.x, e.x) - ofx, fy0 = std::min(a.y, e.y) - ofy, fy1 = std::max(a.y, e.y) - ofy;
        const auto whole = [](float v) { return std::fabs(v - std::round(v)) < 1e-3f && v >= 0.0f; };
        if (!whole(fx0) || !whole(fx1) || !whole(fy0) || !whole(fy1))
            { shuffleWhy = 9; return false; }
        const int x0 = static_cast<int>(std::lround(fx0)), x1 = static_cast<int>(std::lround(fx1));
        const int y0 = static_cast<int>(std::lround(fy0)), y1 = static_cast<int>(std::lround(fy1));
        const GSVertex &left = (a.x <= e.x) ? a : e;
        const GSVertex &top = (a.y <= e.y) ? a : e;
        const int du = static_cast<int>(std::floor(left.u / 16.0f)) - x0, dv = static_cast<int>(std::floor(top.v / 16.0f)) - y0;
        const int uSpan = static_cast<int>(std::lround(std::fabs(static_cast<float>(a.u) - static_cast<float>(e.u)) / 16.0f));
        const int vSpan = static_cast<int>(std::lround(std::fabs(static_cast<float>(a.v) - static_cast<float>(e.v)) / 16.0f));
        if (((x0 | x1 | y0 | y1 | du | dv) & 7) != 0 || x1 <= x0 || y1 <= y0 || uSpan != x1 - x0 || vSpan != y1 - y0)
            { shuffleWhy = 10; return false; }
        if (x0 + du < 0 || y0 + dv < 0 || x0 < static_cast<int>(c.scissor.x0) || y0 < static_cast<int>(c.scissor.y0) ||
            x1 - 1 > static_cast<int>(c.scissor.x1) || y1 - 1 > static_cast<int>(c.scissor.y1))
            { shuffleWhy = 11; return false; }
        if (!dst)
        {
            // creating a target may move the others: nothing queued may point at them, src is found again
            flushShuffle();
            const size_t srcIndex = static_cast<size_t>(src - targets.data());
            dst = &target(c.frame.fbp, c.frame.fbw);
            src = &targets[srcIndex];
        }
        // map every 8x8 unit; the whole sprite is rejected if any unit does not land on one owner block
        const uint32_t srcOwnerPsm = srcDepth ? 0x30u : 0x00u, srcFbp = srcDepth ? src->zbp : src->fbp;
        std::vector<ShuffleVertex> quads[4];
        uint32_t maxX = 0, maxY = 0;
        for (int y = y0; y < y1; y += 8)
            for (int x = x0; x < x1; x += 8)
            {
                uint32_t dx, dy, hd, sx, sy, hs;
                if (!unitToOwner(c.frame.psm, c.frame.fbp * 32u, c.frame.fbw, x, y, 0x00u, dst->fbp, dst->fbw, dx, dy, hd) ||
                    !unitToOwner(tpsm, c.tex0.tbp0, c.tex0.tbw, x + du, y + dv, srcOwnerPsm, srcFbp, src->fbw, sx, sy, hs))
                    { shuffleWhy = 12; return false; }
                if (dx + 8u > dst->pxW || dy + 8u > dst->pxH || sx + 8u > src->pxW || sy + 8u > src->pxH)
                    { shuffleWhy = 13; return false; }
                if (src == dst && !srcDepth && (sx != dx || sy != dy))
                    { shuffleWhy = 14; return false; } // would read texels that other quads of the pass write
                const float ox = static_cast<float>(sx) - static_cast<float>(dx), oy = static_cast<float>(sy) - static_cast<float>(dy);
                const float X0 = static_cast<float>(dx), Y0 = static_cast<float>(dy), X1 = X0 + 8.0f, Y1 = Y0 + 8.0f;
                std::vector<ShuffleVertex> &q = quads[hs * 2u + hd];
                q.insert(q.end(), {{X0, Y0, ox, oy}, {X1, Y0, ox, oy}, {X0, Y1, ox, oy}, {X1, Y0, ox, oy}, {X1, Y1, ox, oy}, {X0, Y1, ox, oy}});
                maxX = std::max(maxX, dx + 8u);
                maxY = std::max(maxY, dy + 8u);
            }
        // queue: one GL pass per state run
        if (havePending)
        {
            noteBreak("shuffle");
            flushPending();
        }
        if (haveShuffle && (!sameState(shuffleState, s) || shuffleDst != dst || shuffleSrc != src || shuffleSrcZ != srcDepth))
            flushShuffle();
        if (!haveShuffle)
        {
            haveShuffle = true;
            shuffleState = s;
            shuffleDst = dst;
            shuffleSrc = src;
            shuffleSrcZ = srcDepth;
        }
        for (int i = 0; i < 4; ++i)
            shuffleQuads[i].insert(shuffleQuads[i].end(), quads[i].begin(), quads[i].end());
        dst->usedW = std::max(dst->usedW, std::min(maxX, dst->pxW));
        dst->usedH = std::max(dst->usedH, std::min(maxY, dst->pxH));
        ++stats.shuffles;
        return true;
    }

    void flushShuffle()
    {
        if (!haveShuffle)
            return;
        haveShuffle = false;
        if (!shuffleProgram)
        {
            for (auto &q : shuffleQuads)
                q.clear();
            return;
        }
        RenderTarget &dst = *shuffleDst, &src = *shuffleSrc;
        const GSContext &c = shuffleState.context;
        const Api &g = gl();
        ++dst.version;
        dst.lastDrawSeq = ++writeSeq;
        const uint32_t m16 = fbmsk16(c.frame.fbmsk);
        const GLboolean lo = (m16 & 0xFFu) == 0u ? kTrue : kFalse, hi = (m16 & 0xFF00u) == 0u ? kTrue : kFalse;
        g.BindFramebuffer(kFramebuffer, dst.fbo);
        g.Viewport(0, 0, dst.glW, dst.glH);
        g.Disable(kScissorTest);
        g.Disable(kBlend);
        g.Disable(kDepthTest);
        g.DepthMask(kFalse);
        g.UseProgram(shuffleProgram);
        g.ActiveTexture(kTexture0);
        g.BindTexture(kTexture2D, shuffleSrcZ ? src.depth : src.color);
        g.Uniform1i(locShSrc, 0);
        g.Uniform1i(locShSrcZ, shuffleSrcZ ? 1 : 0);
        g.Uniform1f(locShZMax, zMaxFor(c.zbuf.psm));
        g.Uniform2f(locShScale, scaleX, scaleY);
        g.Uniform4i(locShTexa, shuffleState.texa.ta0 >> 7, shuffleState.texa.ta1 >> 7, shuffleState.texa.aem ? 1 : 0, 0);
        g.Uniform2f(locShInvSize, scaleX / static_cast<float>(dst.glW), scaleY / static_cast<float>(dst.glH)); // RC: PS2 px -> the target's host px
        if (&src == &dst)
            g.TextureBarrier();
        g.BindVertexArray(shuffleVao);
        g.BindBuffer(kArrayBuffer, shuffleVbo);
        for (uint32_t i = 0; i < 4; ++i)
        {
            std::vector<ShuffleVertex> &q = shuffleQuads[i];
            if (q.empty())
                continue;
            const uint32_t hs = i >> 1, hd = i & 1u;
            g.Uniform1i(locShHs, static_cast<GLint>(hs));
            g.Uniform1i(locShHd, static_cast<GLint>(hd));
            g.ColorMask(hd == 0u ? lo : kFalse, hd == 0u ? hi : kFalse, hd == 1u ? lo : kFalse, hd == 1u ? hi : kFalse);
            g.BufferData(kArrayBuffer, static_cast<GLsizeiptr>(q.size() * sizeof(ShuffleVertex)), q.data(), kStreamDraw);
            g.DrawArrays(kTriangles, 0, static_cast<GLsizei>(q.size()));
            q.clear();
        }
        g.ColorMask(kTrue, kTrue, kTrue, kTrue);
        g.BindVertexArray(vao);
        g.BindBuffer(kArrayBuffer, vbo);
        ++stats.batches;
    }

    // GOW_GS_HW_DUMP window: skipped batches are listed in order with the drawn ones
    void dumpSkipped(const GSDrawState &s, const GSPrimitiveBatch &b, const char *why)
    {
        if (dumpPresents < 0 || presentCount < dumpPresents || presentCount >= dumpPresents + 3 || dumped >= dumpMax)
            return;
        flushPending();
        ++dumped;
        dumpAfterSkip = true;
        const GSContext &c = s.context;
        const GSVertex &v0 = b.vertices[0], &v1 = b.vertices[1];
        std::fprintf(stderr,
                     "[gs-hw-skip] #%d %s why=%d prim=%d fbp=%u fbw=%u fpsm=%u fbmsk=%x zbp=%x zmsk=%d tme=%d tbp=%x tbw=%u tpsm=%u %ux%u cbp=%x test=%llx alpha=%llx abe=%d v0=(%.1f,%.1f uv=%u,%u col=%u,%u,%u,%u) v1=(%.1f,%.1f uv=%u,%u) scis=%u-%u,%u-%u\n",
                     dumped, why, shuffleWhy, static_cast<int>(s.prim.type), c.frame.fbp, c.frame.fbw, c.frame.psm, c.frame.fbmsk, c.zbuf.zbp, c.zbuf.zmask ? 1 : 0,
                     s.prim.tme ? 1 : 0, c.tex0.tbp0, c.tex0.tbw, c.tex0.psm, s.textureWidth, s.textureHeight, c.tex0.cbp,
                     (unsigned long long)c.test, (unsigned long long)c.alpha, s.prim.abe ? 1 : 0,
                     v0.x, v0.y, v0.u, v0.v, (unsigned)v0.r, (unsigned)v0.g, (unsigned)v0.b, (unsigned)v0.a, v1.x, v1.y, v1.u, v1.v,
                     c.scissor.x0, c.scissor.x1, c.scissor.y0, c.scissor.y1);
    }

    void submit(const GSPrimitiveBatch &b)
    {
        noteBreak("primitive after a track batch");
        flushTrack();
        breakWhy = nullptr;
        const GSDrawState &s = b.state;
        const GSPrimType type = s.prim.type;
        const bool tri = type == GS_PRIM_TRIANGLE || type == GS_PRIM_TRISTRIP || type == GS_PRIM_TRIFAN;
        const bool sprite = type == GS_PRIM_SPRITE;
        const bool line = type == GS_PRIM_LINE || type == GS_PRIM_LINESTRIP;
        if (!tri && !sprite && !line)
        {
            ++stats.skippedPrim;
            dumpSkipped(s, b, "prim");
            return;
        }
        const uint8_t fpsm = s.context.frame.psm;
        if (family16(fpsm) && tryShuffle(s, b))
            return;
        flushShuffle();
        if (fpsm != GS_PSM_CT32 && fpsm != GS_PSM_CT24 && fpsm != GS_PSM_CT16 && fpsm != GS_PSM_CT16S)
        {
            ++stats.skippedPsm;
            return;
        }
        // a draw through a different-format view (CT16) of memory that a CT32/CT24 target already owns writes bit fields of its
        // pixels; it cannot be rasterised into the RGBA target at the same coordinates
        for (const RenderTarget &t : targets)
            if (t.fbp == s.context.frame.fbp && t.usedW != 0u && family16(t.psm) != family16(fpsm))
            {
                ++stats.skippedPsm;
                dumpSkipped(s, b, "view");
                return;
            }
        if (tri && multipassTry(s, b))
        {
            ++stats.draws;
            return;
        }
        if (havePending && !sameState(pendingState, s))
        {
            noteBreak(breakDiagEnabled() ? stateDiff(pendingState, s) : nullptr);
            flushPending();
        }
        if (!havePending)
        {
            pendingState = s;
            havePending = true;
        }
        const float zmax = zMaxFor(s.context.zbuf.psm);
        const float texW = static_cast<float>(std::max<uint16_t>(s.textureWidth, 1)), texH = static_cast<float>(std::max<uint16_t>(s.textureHeight, 1));
        const auto texelUV = [&](const GSVertex &v, float &u, float &t)
        {
            if (s.prim.fst)
            {
                u = static_cast<float>(v.u) / 16.0f;
                t = static_cast<float>(v.v) / 16.0f;
            }
            else
            {
                u = 0.0f;
                t = 0.0f;
            }
        };
        if (line)
        {
            // a GS line covers about one pixel across its length: drawn as a quad one PS2 pixel wide around the segment
            // (at least one pixel long), colour/Z/texture coordinates taken from the nearer end point. The game uses
            // them for the sand streaks and for the per-frame black line that clears row 0 of the frame buffer.
            const GSVertex &a = b.vertices[0], &c = b.vertices[1];
            float dx = c.x - a.x, dy = c.y - a.y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-4f)
                dx = 1.0f, dy = 0.0f;
            else
                dx /= len, dy /= len;
            const float ext = len < 1.0f ? (1.0f - len) * 0.5f : 0.0f; // short lines still cover one pixel
            const float nx = -dy * 0.5f, ny = dx * 0.5f;
            GSVertex e[2] = {a, c};
            e[0].x -= dx * ext; e[0].y -= dy * ext;
            e[1].x += dx * ext; e[1].y += dy * ext;
            const int order[6][2] = {{0, 1}, {1, 1}, {0, -1}, {1, 1}, {1, -1}, {0, -1}};
            // across the line the quad is centred on the PS2 pixel centre (sample + 0.5), so it covers every host pixel of
            // the pixels it crosses; along the line it covers [start, end) like a sprite edge
            const float centreX = 0.5f - 0.5f / scaleX, centreY = 0.5f - 0.5f / scaleY; // RC: per axis
            for (const auto &o : order)
            {
                GSVertex v = e[o[0]];
                v.x += nx * static_cast<float>(o[1]) + centreX * std::fabs(dy);
                v.y += ny * static_cast<float>(o[1]) + centreY * std::fabs(dx);
                float u, t;
                texelUV(v, u, t);
                addVertex(s, v, u, t, zmax);
            }
        }
        else if (tri)
        {
            for (int i = 0; i < 3; ++i)
            {
                float u, t;
                texelUV(b.vertices[i], u, t);
                addVertex(s, b.vertices[i], u, t, zmax);
            }
        }
        else
        {
            const GSVertex &a = b.vertices[0];
            const GSVertex &c = b.vertices[1];
            float u0, v0, u1, v1;
            if (s.prim.fst)
            {
                u0 = a.u / 16.0f; v0 = a.v / 16.0f; u1 = c.u / 16.0f; v1 = c.v / 16.0f;
            }
            else
            {
                const float q0 = std::fabs(a.q) < 1e-20f ? 1e-20f : a.q, q1 = std::fabs(c.q) < 1e-20f ? 1e-20f : c.q;
                u0 = a.s / q0 * texW; v0 = a.t / q0 * texH; u1 = c.s / q1 * texW; v1 = c.t / q1 * texH;
            }
            GSDrawState sp = s; // sprites carry texel UVs, never STQ
            (void)sp;
            GSVertex corner[4] = {a, a, a, a};
            const float xs[2] = {a.x, c.x}, ys[2] = {a.y, c.y};
            const float us[2] = {u0, u1}, vs[2] = {v0, v1};
            // the texel coordinates of the first and last pixel the GS covers (pixel n is covered when lo <= n < hi);
            // a sprite covering no pixel on the GS keeps its whole range
            const auto sampled = [](float p0, float p1, float t0, float t1, float &lo, float &hi)
            {
                lo = std::min(t0, t1);
                hi = std::max(t0, t1);
                const float first = std::ceil(std::min(p0, p1)), last = std::ceil(std::max(p0, p1)) - 1.0f;
                if (last < first || p1 == p0)
                    return;
                const float ta = t0 + (first - p0) * (t1 - t0) / (p1 - p0), tb = t0 + (last - p0) * (t1 - t0) / (p1 - p0);
                lo = std::min(ta, tb);
                hi = std::max(ta, tb);
            };
            float cu0, cu1, cv0, cv1;
            sampled(a.x - s.context.xyoffset.ofx / 16.0f, c.x - s.context.xyoffset.ofx / 16.0f, u0, u1, cu0, cu1);
            sampled(a.y - s.context.xyoffset.ofy / 16.0f, c.y - s.context.xyoffset.ofy / 16.0f, v0, v1, cv0, cv1);
            // A picture drawn as strips (full-screen passes, logos, fonts) continues across each strip seam: there the clamp
            // would repeat the last sampled texel for the host pixels between the two strips' GS sample points (a step at
            // every seam). The side a sprite shares with the previous sprite of the batch, with the texture continuing
            // across it, is left open on both sprites; outer edges stay clamped.
            SpriteEdges cur{{xs[0], xs[1]}, {ys[0], ys[1]}, {us[0], us[1]}, {vs[0], vs[1]}};
            if (lastSprite.batch == batchSerial && lastSprite.end == pending.size() && lastSprite.end >= 6)
                openSharedSide(lastSprite.edges, cur, &pending[lastSprite.end - 6], cu0, cu1, cv0, cv1);
            const int order[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
            for (const auto &o : order)
            {
                GSVertex v = c; // colour, z, fog come from the second vertex
                v.x = xs[o[0]];
                v.y = ys[o[1]];
                addVertex(s, v, us[o[0]], vs[o[1]], zmax);
                pending.back().s = us[o[0]] / texW;
                pending.back().t = vs[o[1]] / texH;
                pending.back().q = 1.0f;
                pending.back().cu0 = cu0;
                pending.back().cv0 = cv0;
                pending.back().cu1 = cu1;
                pending.back().cv1 = cv1;
            }
            lastSprite = {cur, pending.size(), batchSerial};
            (void)corner;
        }
        ++stats.draws;
    }

    // ---- multipass triangles ---------------------------------------------------------------------------------------
    // Some VU1 programs draw each triangle in 2-4 passes before the next (the water: base, darkening bump, brightening
    // bump), so every pass changes the state and each triangle costs 3 draws (level 9: ~5,000 draws a frame, 40 fps).
    // When consecutive triangles repeat the same positions under a fixed cycle of states, none writing depth, each pass
    // goes to its own lane and the lanes are drawn in order: one draw per pass. That reorders blending only where two
    // triangles of the group overlap on screen. PS2X_GS_HW_MULTIPASS=0: off.
    struct Lane { GSDrawState state; std::vector<HwVertex> verts; };
    static constexpr uint32_t kMaxLanes = 4u;
    Lane lanes[kMaxLanes];
    uint32_t laneCount = 0u, laneCycle = 0u, laneNext = 0u;
    HwVertex laneTri[3];
    static bool multipassEnabled()
    {
        static const bool on = [] { const char *v = std::getenv("PS2X_GS_HW_MULTIPASS"); return !(v && *v == '0'); }();
        return on;
    }
    bool multipassEligible(const GSDrawState &s, const GSDrawState &first)
    {
        const GSContext &c = s.context;
        if (!c.zbuf.zmask || s.prim.type != GS_PRIM_TRIANGLE)
            return false;
        if (std::memcmp(&c.frame, &first.context.frame, sizeof(c.frame)) != 0 || std::memcmp(&c.zbuf, &first.context.zbuf, sizeof(c.zbuf)) != 0)
            return false;
        if (s.prim.tme)
        {
            if (findReinterpretSource(c.tex0.tbp0, c.tex0.psm) != nullptr)
                return false;
            if (!depthAsColorOff() && findDepthReinterpretSource(c.tex0.tbp0, target(c.frame.fbp, c.frame.fbw)) != nullptr)
                return false;
        }
        return true;
    }
    static bool samePlace(const HwVertex *a, const HwVertex *b)
    {
        for (int i = 0; i < 3; ++i)
            if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].z != b[i].z)
                return false;
        return true;
    }
    // The triangle's host vertices, built as addVertex would put them in the pending batch.
    void hostTriangle(const GSDrawState &s, const GSPrimitiveBatch &b, HwVertex *out)
    {
        const size_t at = pending.size();
        const float zmax = zMaxFor(s.context.zbuf.psm);
        for (int i = 0; i < 3; ++i)
        {
            const GSVertex &v = b.vertices[i];
            addVertex(s, v, s.prim.fst ? static_cast<float>(v.u) / 16.0f : 0.0f, s.prim.fst ? static_cast<float>(v.v) / 16.0f : 0.0f, zmax);
        }
        std::copy(pending.begin() + at, pending.end(), out);
        pending.resize(at);
    }
    void addToLane(uint32_t lane, const HwVertex *tri)
    {
        lanes[lane].verts.insert(lanes[lane].verts.end(), tri, tri + 3);
        std::copy(tri, tri + 3, laneTri);
    }
    // True when the triangle went into a lane. Otherwise any lanes are drawn and the caller goes on as usual.
    bool multipassTry(const GSDrawState &s, const GSPrimitiveBatch &b)
    {
        if (!multipassEnabled())
            return false;
        if (laneCount == 0u)
        {
            // start: the pending batch is one triangle, and this one has the same place under another state
            if (!havePending || pending.size() != 3u || sameState(pendingState, s) || pendingState.prim.type != GS_PRIM_TRIANGLE ||
                !multipassEligible(pendingState, pendingState) || !multipassEligible(s, pendingState))
                return false;
            HwVertex tri[3];
            hostTriangle(s, b, tri);
            if (!samePlace(pending.data(), tri))
                return false;
            lanes[0].state = pendingState;
            lanes[0].verts.assign(pending.begin(), pending.end());
            lanes[1].state = s;
            lanes[1].verts.clear();
            addToLane(1, tri);
            pending.clear(); // havePending stays set: flushPending then draws the lanes
            laneCount = 2u;
            laneCycle = 0u;
            return true;
        }
        HwVertex tri[3];
        hostTriangle(s, b, tri);
        if (laneCycle == 0u)
        {
            // still learning the cycle: back to the first state closes it, a new state at the same place adds a lane
            if (sameState(s, lanes[0].state))
            {
                laneCycle = laneCount;
                addToLane(0, tri);
                laneNext = 1u % laneCycle;
                return true;
            }
            bool known = false;
            for (uint32_t i = 0; i < laneCount; ++i)
                known = known || sameState(s, lanes[i].state);
            if (!known && laneCount < kMaxLanes && samePlace(laneTri, tri) && multipassEligible(s, lanes[0].state))
            {
                lanes[laneCount].state = s;
                lanes[laneCount].verts.clear();
                addToLane(laneCount, tri);
                ++laneCount;
                return true;
            }
        }
        else if (sameState(s, lanes[laneNext].state) && (laneNext == 0u || samePlace(laneTri, tri)) &&
                 lanes[0].verts.size() < 3u * 65536u)
        {
            addToLane(laneNext, tri);
            laneNext = (laneNext + 1u) % laneCycle;
            return true;
        }
        noteBreak("multipass group ended");
        flushPending();
        return false;
    }
    // PS2X_GS_HW_MULTIPASS=3 (test): counts the pixels covered by more than one triangle of a group (where the
    // reordering can change the result) against all the pixels the groups cover, printed every 300 presents.
    uint64_t overlapPixels = 0, coveredPixels = 0, overlapGroups = 0;
    std::vector<uint8_t> coverage;
    void measureOverlap(const std::vector<HwVertex> &v)
    {
        constexpr int W = 1024, H = 1024;
        coverage.assign(static_cast<size_t>(W) * H, 0u);
        for (size_t t = 0; t + 2 < v.size(); t += 3)
        {
            const HwVertex &a = v[t], &b = v[t + 1], &c = v[t + 2];
            const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
            if (area == 0.0f)
                continue;
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x})))), x1 = std::min(W - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y})))), y1 = std::min(H - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                {
                    const float px = x + 0.5f, py = y + 0.5f;
                    const float w0 = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
                    const float w1 = (c.x - b.x) * (py - b.y) - (c.y - b.y) * (px - b.x);
                    const float w2 = (a.x - c.x) * (py - c.y) - (a.y - c.y) * (px - c.x);
                    const bool in = area > 0 ? (w0 >= 0 && w1 >= 0 && w2 >= 0) : (w0 <= 0 && w1 <= 0 && w2 <= 0);
                    if (!in)
                        continue;
                    uint8_t &n = coverage[static_cast<size_t>(y) * W + x];
                    if (n == 1u)
                        ++overlapPixels;
                    if (n == 0u)
                        ++coveredPixels;
                    if (n < 2u)
                        ++n;
                }
        }
        if (++overlapGroups % 3000u == 0u)
            std::fprintf(stderr, "[gs-hw-multipass] %llu groups: %llu pixels covered, %llu covered twice or more (%.3f%%)\n",
                         (unsigned long long)overlapGroups, (unsigned long long)coveredPixels, (unsigned long long)overlapPixels,
                         coveredPixels ? 100.0 * overlapPixels / coveredPixels : 0.0);
    }
    void flushLanes()
    {
        static const bool measure = [] { const char *v = std::getenv("PS2X_GS_HW_MULTIPASS"); return v && *v == '3'; }();
        if (measure && laneCount != 0u)
            measureOverlap(lanes[0].verts);
        const uint32_t count = laneCount;
        laneCount = 0u;
        laneCycle = 0u;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (lanes[i].verts.empty())
                continue;
            if (breakDiagEnabled())
                countBreak(drawKind(lanes[i].state, "multipass lane"), lanes[i].verts.size() / 3u);
            if (ensure())
                draw(lanes[i].state, lanes[i].verts);
            lanes[i].verts.clear();
        }
        breakWhy = nullptr;
    }

    void flushPending()
    {
        flushTrack();
        ++batchSerial; // the next sprite starts a new batch: no seam with the previous one
        flushShuffle();
        if (laneCount != 0u)
            flushLanes();
        if (!havePending || pending.empty())
        {
            havePending = false;
            pending.clear();
            breakWhy = nullptr;
            return;
        }
        havePending = false;
        if (breakDiagEnabled())
            countBreak(drawKind(pendingState, "prim"), pending.size() / 3u);
        else
            countBreak();
        breakWhy = nullptr;
        if (!ensure())
        {
            pending.clear();
            return;
        }
        draw(pendingState, pending);
        pending.clear();
    }

    static bool subtractiveFixedFunction()
    {
        static const bool on = [] { const char *v = std::getenv("PS2X_GS_HW_SUBBLEND"); return !(v && *v == '0'); }();
        return on;
    }

    void blendState(const GSDrawState &s, bool &enabled, GLenum &sf, GLenum &df, float &fixScale, float &constant, GLenum &equation, bool &soft)
    {
        enabled = false;
        soft = false;
        equation = kFuncAdd;
        sf = kOne; df = kZero;
        fixScale = 1.0f / 128.0f;
        constant = 0.0f;
        if (!s.prim.abe)
            return;
        const uint64_t alpha = s.context.alpha;
        const uint32_t a = alpha & 3, b = (alpha >> 2) & 3, c = (alpha >> 4) & 3, d = (alpha >> 6) & 3;
        const uint32_t fix = static_cast<uint32_t>((alpha >> 32) & 0xFF);
        GLenum cs, cd; // factor C and 1-C
        if (c == 0) { cs = kSrc1Alpha; cd = kOneMinusSrc1Alpha; }
        else if (c == 2) { cs = kConstantColor; cd = kOneMinusConstantColor; constant = std::min(fix / 128.0f, 1.0f); }
        else { soft = true; cs = kSrc1Alpha; cd = kOneMinusSrc1Alpha; } // C = Ad
        // COLCLAMP=0: results wrap around instead of saturating, below 0 (B != 0) and above 255 (Cs*C + Cd). The character
        // shadow-volume pass counts in the G channel this way (Cs*FIX + Cd, G cleared to 127): it draws its triangles once
        // adding 255 (= -1) and once adding 1. Clamping saturated the first half at 255, the second could not undo it, and
        // everything the volume covered was darkened (black wedges on walls, rectangles under Kratos).
        if ((s.colclamp & 1u) == 0u && a != b)
            soft = true;
        if (a == b)
        {
            // (A-A)*C + D = D
            if (d == 0) return;            // Cs: plain write
            enabled = true; sf = kZero; df = kOne; return; // Cd: destination unchanged
        }
        enabled = true;
        if (a == 0 && b == 1 && d == 1) { sf = cs; df = cd; }            // Cs*C + Cd*(1-C)
        else if (a == 0 && b == 2 && d == 1) { sf = cs; df = kOne; }     // Cs*C + Cd
        else if (a == 2 && b == 1 && d == 1) { sf = kZero; df = cd; }    // Cd*(1-C)
        else if (a == 0 && b == 2 && d == 2) { sf = cs; df = kZero; }    // Cs*C
        else if (a == 2 && b == 0 && d == 2) { sf = kZero; df = kZero; } // 0
        else if (a == 2 && b == 0 && d == 1) { sf = cs; df = kOne; equation = kFuncReverseSubtract; } // Cd - Cs*C
        else if (a == 1 && b == 2 && d == 0 && c != 1) { sf = kOne; df = cs; }    // Cd*C + Cs
        else if (a == 1 && b == 0 && d == 0 && c != 1) { sf = cd; df = cs; }      // Cs*(1-C) + Cd*C
        // (Cd - Cs)*C, the jungle world's subtractive smoke (RdrPolyTexture style 4, ALPHA 0xa1; from exp/quick-dirty
        // 928bf9a). It went through the shader blend, which reads the destination with one barrier per batch: overlapping
        // particles of one batch read undefined (tiled) results, the black blocky smoke. Fixed function does it exactly,
        // clamped at 0 (COLCLAMP=1). PS2X_GS_HW_SUBBLEND=0: the shader blend as before.
        else if (a == 1 && b == 0 && d == 2 && c != 1 && subtractiveFixedFunction()) { sf = cs; df = cs; equation = kFuncReverseSubtract; }
        else { soft = true; sf = cs; df = cd; }
        if (soft)
            ++stats.unsupportedBlend;
    }

    bool lastClutValid = false, lastClutFromTarget = false;
    uint64_t lastClutKey = 0u, uploadEpoch = 0u, lastClutUploads = 0u;
    uint32_t lastClutPlace = 0u;

    // Last values sent to the main program's uniforms, so unchanged ones are not sent again.
    struct UniformSlot { bool set = false; int32_t v[4] = {}; };
    std::array<UniformSlot, 128> uniformCache;
    uint32_t vboRing = 0u;

    // A streaming buffer that stays mapped: writing into it costs no driver call, where mapping and unmapping for every
    // draw was a fifth of the renderer's time on NVIDIA. Fences keep the CPU from overwriting a part the GPU hasn't read.
    struct PersistentRing
    {
        static constexpr int kSectors = 4;
        uint8_t *base = nullptr;
        size_t capacity = 0u, sectorBytes = 0u, head = 0u;
        int firstSector = 0;
        std::array<GLsync, kSectors> fences{};
        bool tried = false;

        bool init(const Api &g, GLenum target, GLuint buffer, size_t bytes)
        {
            tried = true;
            if (!g.BufferStorage || !g.FenceSync || !g.ClientWaitSync || !g.DeleteSync)
                return false;
            constexpr GLbitfield kFlags = 0x2u | 0x40u | 0x80u; // WRITE | PERSISTENT | COHERENT
            g.BindBuffer(target, buffer);
            g.BufferStorage(target, static_cast<GLsizeiptr>(bytes), nullptr, kFlags);
            base = static_cast<uint8_t *>(g.MapBufferRange(target, 0, static_cast<GLsizeiptr>(bytes), kFlags));
            capacity = bytes;
            sectorBytes = bytes / kSectors;
            return base != nullptr;
        }

        void waitFor(const Api &g, int sector)
        {
            if (GLsync fence = fences[sector])
            {
                g.ClientWaitSync(fence, kSyncFlushCommandsBit, 2000000000ull);
                g.DeleteSync(fence);
                fences[sector] = nullptr;
            }
        }

        size_t allocate(const Api &g, size_t bytes, size_t align)
        {
            size_t offset = (head + align - 1u) / align * align;
            const bool crosses = offset / sectorBytes != (offset + bytes - 1u) / sectorBytes || offset + bytes > capacity;
            if (crosses)
            {
                // What has been written since the last crossing is now in flight.
                const int lastUsed = static_cast<int>((head == 0u ? 0u : head - 1u) / sectorBytes);
                for (int sector = firstSector; sector <= lastUsed; ++sector)
                {
                    if (fences[sector])
                        g.DeleteSync(fences[sector]);
                    fences[sector] = g.FenceSync(kSyncGpuCommandsComplete, 0u);
                }
                size_t next = (lastUsed + 1) % kSectors;
                if (next * sectorBytes + bytes > capacity)
                    next = 0u;
                offset = next * sectorBytes;
                firstSector = static_cast<int>(next);
                const int lastNeeded = static_cast<int>((offset + bytes - 1u) / sectorBytes);
                for (int sector = firstSector; sector <= lastNeeded; ++sector)
                    waitFor(g, sector);
            }
            head = offset + bytes;
            return offset;
        }
    };
    PersistentRing vertexRing, trackTriangleBuffer, trackConstantBuffer;
    bool uniformUnchanged(GLint loc, int32_t a, int32_t b = 0, int32_t c = 0, int32_t d = 0)
    {
        if (loc < 0)
            return true;
        if (loc >= static_cast<GLint>(uniformCache.size()))
            return false;
        UniformSlot &slot = uniformCache[static_cast<size_t>(loc)];
        if (slot.set && slot.v[0] == a && slot.v[1] == b && slot.v[2] == c && slot.v[3] == d)
            return true;
        slot.set = true;
        slot.v[0] = a; slot.v[1] = b; slot.v[2] = c; slot.v[3] = d;
        return false;
    }
    static int32_t bits(float f) { int32_t v; std::memcpy(&v, &f, 4); return v; }
    void setUniform1i(const Api &g, GLint loc, GLint a) { if (!uniformUnchanged(loc, a)) g.Uniform1i(loc, a); }
    void setUniform1f(const Api &g, GLint loc, float a) { if (!uniformUnchanged(loc, bits(a))) g.Uniform1f(loc, a); }
    void setUniform2f(const Api &g, GLint loc, float a, float b) { if (!uniformUnchanged(loc, bits(a), bits(b))) g.Uniform2f(loc, a, b); }
    void setUniform4i(const Api &g, GLint loc, GLint a, GLint b, GLint c, GLint d) { if (!uniformUnchanged(loc, a, b, c, d)) g.Uniform4i(loc, a, b, c, d); }

    // The composed frame reaches the CPU through pixel buffers, so presenting does not wait for the GPU. What is shown is a
    // frame or two old. A size change (a video ending, say) reads synchronously once so no stale picture is scaled.
    // The mapped pixel buffer is copied straight into the frame (one pass; the frame is not zero-filled first and no
    // second copy is kept). A slot whose read-back is older than kStaleReadback (presents skipped meanwhile: RC_VK_PICTURE
    // =native, the window minimised) is dropped, and that present reads synchronously instead of showing an old picture.
    // PS2X_GS_HW_READBACK_COPY=1: the old path (a kept copy, then copied again into the frame).
    struct ReadbackSlot { GLuint buffer = 0; GLsync fence = nullptr; uint32_t width = 0, height = 0; std::chrono::steady_clock::time_point issued{}; };
    std::array<ReadbackSlot, 4> readbackSlots;
    uint32_t readbackNext = 0u;
    std::vector<uint8_t> readbackLast;
    uint32_t readbackLastWidth = 0u, readbackLastHeight = 0u;
    static bool readbackKeepCopy()
    {
        static const bool on = [] { const char *v = std::getenv("PS2X_GS_HW_READBACK_COPY"); return v && *v == '1'; }();
        return on;
    }
    GLuint uploadTex = 0;           // shared presentation: a picture written straight into memory (movies)
    uint32_t uploadW = 0, uploadH = 0;
    uint64_t sharedSequence = 0;    // shared presentation: pictures published
    void readBackFrame(const Api &g, uint32_t width, uint32_t height, std::vector<uint8_t> &pixels)
    {
        constexpr GLenum kPixelPack = 0x88EB, kStreamRead = 0x88E1, kSyncGpuDone = 0x9117;
        constexpr GLenum kAlreadySignaled = 0x911A, kConditionSatisfied = 0x911C;
        constexpr auto kStaleReadback = std::chrono::milliseconds(100);
        const size_t bytes = static_cast<size_t>(width) * height * 4u;
        const bool keepCopy = readbackKeepCopy();
        const auto now = std::chrono::steady_clock::now();
        ReadbackSlot &slot = readbackSlots[readbackNext];
        bool free = slot.fence == nullptr;
        bool fresh = false; // pixels hold this present's (asynchronous) picture
        if (slot.fence && !keepCopy && now - slot.issued > kStaleReadback)
        {
            g.DeleteSync(slot.fence);
            slot.fence = nullptr;
            free = true;
        }
        if (slot.fence)
        {
            const GLenum status = g.ClientWaitSync(slot.fence, kSyncFlushCommandsBit, 0u);
            if (status == kAlreadySignaled || status == kConditionSatisfied)
            {
                g.BindBuffer(kPixelPack, slot.buffer);
                if (slot.width == width && slot.height == height)
                    if (void *mapped = g.MapBufferRange(kPixelPack, 0, static_cast<GLsizeiptr>(bytes), 0x1u))
                    {
                        const uint8_t *from = static_cast<const uint8_t *>(mapped);
                        if (keepCopy)
                        {
                            readbackLast.assign(from, from + bytes);
                            readbackLastWidth = width;
                            readbackLastHeight = height;
                        }
                        else
                        {
                            pixels.assign(from, from + bytes);
                            fresh = true;
                        }
                        g.UnmapBuffer(kPixelPack);
                    }
                g.BindBuffer(kPixelPack, 0);
                g.DeleteSync(slot.fence);
                slot.fence = nullptr;
                free = true;
            }
        }
        if (free)
        {
            if (!slot.buffer)
                g.GenBuffers(1, &slot.buffer);
            g.BindBuffer(kPixelPack, slot.buffer);
            if (slot.width != width || slot.height != height)
            {
                g.BufferData(kPixelPack, static_cast<GLsizeiptr>(bytes), nullptr, kStreamRead);
                slot.width = width;
                slot.height = height;
            }
            g.ReadPixels(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), kRgba, kUnsignedByte, nullptr);
            g.BindBuffer(kPixelPack, 0);
            slot.fence = g.FenceSync(kSyncGpuDone, 0u);
            slot.issued = now;
            readbackNext = (readbackNext + 1u) % readbackSlots.size();
        }
        if (fresh)
            return;
        if (keepCopy && readbackLastWidth == width && readbackLastHeight == height && readbackLast.size() == bytes)
        {
            pixels = readbackLast;
            return;
        }
        pixels.resize(bytes);
        g.ReadPixels(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height), kRgba, kUnsignedByte, pixels.data());
    }

    int dumpPresents = std::getenv("GOW_GS_HW_DUMP") ? std::atoi(std::getenv("GOW_GS_HW_DUMP")) : -1;
    int presentCount = 0, dumped = 0, dumpedAt = 0;
    const int dumpMax = std::getenv("GOW_GS_HW_DUMPMAX") ? std::atoi(std::getenv("GOW_GS_HW_DUMPMAX")) : 4000;
    bool dumpAfterSkip = false;
    const bool dumpAll = std::getenv("GOW_GS_HW_DUMPALL") != nullptr;

    int onlyLo = std::getenv("GOW_GS_HW_ONLY") ? std::atoi(std::getenv("GOW_GS_HW_ONLY")) : -1;
    int onlyHi = std::getenv("GOW_GS_HW_ONLY") && std::strchr(std::getenv("GOW_GS_HW_ONLY"), '-') ? std::atoi(std::strchr(std::getenv("GOW_GS_HW_ONLY"), '-') + 1) : 1 << 30;
    int frameBatch = 0;

    // Z buffers whose memory the game has inverted (Z' = 0xFFFFFF - Z) with a full-screen colour draw into the Z memory
    // (CT24 at FBP == ZBP, Cs - Cd with Cs = 255): the shadow passes invert the Z buffer, draw the shadow mask with ZTST GEQUAL
    // (= LEQUAL against the real depth) and invert it back. The GL depth buffer keeps the real depth; while the flag is set,
    // depth tests use 1 - z and the reversed comparison, which is the same test on the inverted memory.
    std::vector<uint32_t> invertedZ;
    bool zInverted(uint32_t zbp) const { return std::find(invertedZ.begin(), invertedZ.end(), zbp) != invertedZ.end(); }
    static bool isZInversion(const GSDrawState &s, const std::vector<HwVertex> &verts)
    {
        const GSContext &c = s.context;
        const uint64_t al = c.alpha;
        if (c.frame.fbp != c.zbuf.zbp || c.frame.psm != GS_PSM_CT24 || s.prim.tme || !s.prim.abe || c.frame.fbmsk != 0u ||
            (al & 0xFFu) != 0xA4u || ((al >> 32) & 0xFFu) != 0x80u || verts.empty())
            return false;
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const HwVertex &v : verts)
        {
            if (v.r < 254.5f || v.g < 254.5f || v.b < 254.5f)
                return false;
            x0 = std::min(x0, v.x), y0 = std::min(y0, v.y), x1 = std::max(x1, v.x), y1 = std::max(y1, v.y);
        }
        return x0 <= c.scissor.x0 + 1.0f && y0 <= c.scissor.y0 + 1.0f && x1 >= c.scissor.x1 && y1 >= c.scissor.y1;
    }

    // GOW-Port: ps2recomp-gs-sombras-tramos. Las dos pasadas de recuento de los volúmenes de sombra (G += 255 y luego
    // G += 1, COLCLAMP=0, ALPHA Cs*FIX + Cd = 0x68, sin textura) tienen el mismo estado del GS y solo cambian el color
    // plano de sus vértices, así que acaban en un mismo lote. El atajo de drawOne (mezcla fija, una llamada) necesita un
    // solo color, y un lote mezclado iba por el shader triángulo a triángulo con barreras: en el combate del barco, 4393
    // de 4495 lotes de sombras (GOW_GS_HW_VOLTRACE). Se dibujan como tramos consecutivos de un color, en el orden del
    // juego. Idea de danielalves96/gow-pc-port. GOW_GS_HW_SOMBRAS_TRAMOS=0 lo desactiva.
    void draw(const GSDrawState &s, const std::vector<HwVertex> &verts)
    {
        static const bool splitRuns = [] { const char *v = std::getenv("GOW_GS_HW_SOMBRAS_TRAMOS"); return !(v && v[0] == '0'); }();
        if (splitRuns && verts.size() > 3u && !s.prim.tme && s.prim.abe && (s.colclamp & 1u) == 0u &&
            (s.context.alpha & 0xFFu) == 0x68u)
        {
            gs_colour_runs::build(&verts[0].x, sizeof(HwVertex) / sizeof(float), offsetof(HwVertex, r) / sizeof(float),
                                  verts.size(), colourRunEnds);
            if (colourRunEnds.size() > 1u)
            {
                uint32_t first = 0;
                for (uint32_t end : colourRunEnds)
                {
                    colourRun.assign(verts.begin() + first, verts.begin() + end);
                    drawOne(s, colourRun);
                    first = end;
                }
                return;
            }
        }
        drawOne(s, verts);
    }

    GSTrackBatch *trackDraw = nullptr;
    size_t trackRingOffset = 0u, trackRingBytes = 0u;
    bool trackInRing = false;

    void prepareTrackBuffers()
    {
        if (trackTriangleBuffer.tried)
            return;
        const Api &g = gl();
        constexpr GLenum kStorage = 0x90D2, kUniform = 0x8A11;
        g.GenBuffers(1, &trackTriangles);
        g.GenBuffers(1, &trackConstants);
        trackTriangleBuffer.init(g, kStorage, trackTriangles, 64u * 1024u * 1024u);
        trackConstantBuffer.init(g, kUniform, trackConstants, 4u * 1024u * 1024u);
        // The persistently mapped rings are host-visible memory, so the vertex shader reads them over PCIe. With
        // PS2X_GS_DEVICE_VERTS=1 (off by default: no gain measured) each range written is copied into a device-local twin and the
        // draw reads that.
        const char *env = std::getenv("PS2X_GS_DEVICE_VERTS");
        if (g.CopyBufferSubData && g.BufferStorage && (env != nullptr && env[0] == '1') &&
            trackTriangleBuffer.base != nullptr && trackConstantBuffer.base != nullptr)
        {
            g.GenBuffers(1, &trackTrianglesDev);
            g.BindBuffer(kStorage, trackTrianglesDev);
            g.BufferStorage(kStorage, 64 * 1024 * 1024, nullptr, 0u);
            g.GenBuffers(1, &trackConstantsDev);
            g.BindBuffer(kUniform, trackConstantsDev);
            g.BufferStorage(kUniform, 4 * 1024 * 1024, nullptr, 0u);
            std::fprintf(stderr, "[gs] track geometry copied to device-local buffers\n");
        }
    }
    GLuint trackTrianglesDev = 0, trackConstantsDev = 0;
    // Copies a written range of a mapped ring into its device twin and returns the buffer to bind.
    GLuint toDevice(const Api &g, GLuint host, GLuint dev, size_t offset, size_t bytes)
    {
        if (dev == 0u)
            return host;
        g.BindBuffer(kCopyReadBuffer, host);
        g.BindBuffer(kCopyWriteBuffer, dev);
        g.CopyBufferSubData(kCopyReadBuffer, kCopyWriteBuffer, static_cast<GLintptr>(offset), static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(bytes));
        return dev;
    }
    GLuint trackTriangles = 0, trackConstants = 0;
    GLintptr trackTriangleRing = 0, trackConstantRing = 0;
    GSTrackBatch *trackPending = nullptr;
    GSDrawState trackPendingState{};
    GLint locTrack = -1;

    // ---- multi-texture track batches ------------------------------------------------------------------------------
    // Some track meshes come as one triangle per texture block, each block with its own paletted texture and CLUT load
    // (AKLM Studios' hillsides close up: ~9,000 one-triangle draws a frame, 15 fps). With bindless textures, consecutive
    // blocks of one shape whose GS state differs only in the paletted texture (TEX0, CLUT, size, wrap) join one draw: each
    // block's index texture and palette are resolved when it arrives (so a CLUT load in between need not flush) and kept
    // as a slot; each triangle carries its slot. Draw order is unchanged. PS2X_GS_HW_TRACK_MULTITEX=0: off.
    bool multiTex = false;
    GLint locMulti = -1;
    struct TrackSlot
    {
        GLuint64 index = 0, palette = 0;
        uint32_t width = 1, height = 1, wrapX = 0, wrapY = 0;
        bool operator==(const TrackSlot &o) const
        {
            return index == o.index && palette == o.palette && width == o.width && height == o.height && wrapX == o.wrapX && wrapY == o.wrapY;
        }
    };
    static constexpr size_t kMaxTrackSlots = 256u;
    std::vector<TrackSlot> trackSlots;        // the pending batch's slots
    std::vector<uint32_t> trackTriangleSlots; // the slot of each of its triangles
    bool trackMultiOk = false;                // the pending batch may take blocks with other paletted textures
    bool trackMultiDraw = false;              // the batch being drawn uses its slots
    std::unordered_map<GLuint, GLuint64> textureHandles;
    // A texture with a handle is deleted (or re-specified) only a few presents later: the GL does not track bindless reads.
    struct RetiredTexture { GLuint id; GLuint64 handle; uint64_t at; };
    std::vector<RetiredTexture> retiredTextures;
    uint64_t presentSerial = 0;

    GLuint64 handleFor(GLuint id)
    {
        const auto it = textureHandles.find(id);
        if (it != textureHandles.end())
            return it->second;
        const Api &g = gl();
        const GLuint64 handle = g.GetTextureHandleARB(id);
        if (handle != 0u)
            g.MakeTextureHandleResidentARB(handle);
        textureHandles.emplace(id, handle);
        return handle;
    }
    // True when the texture has a handle: it is then deleted later, and the caller must not delete or re-specify it.
    bool retireIfHandled(GLuint id)
    {
        const auto it = textureHandles.find(id);
        if (it == textureHandles.end())
            return false;
        retiredTextures.push_back({id, it->second, presentSerial});
        textureHandles.erase(it);
        return true;
    }
    void reapRetiredTextures()
    {
        if (retiredTextures.empty())
            return;
        const Api &g = gl();
        size_t kept = 0;
        for (const RetiredTexture &r : retiredTextures)
        {
            if (r.at + 4u <= presentSerial)
            {
                if (r.handle != 0u)
                    g.MakeTextureHandleNonResidentARB(r.handle);
                g.DeleteTextures(1, &r.id);
            }
            else
                retiredTextures[kept++] = r;
        }
        retiredTextures.resize(kept);
    }

    static int32_t trackMode(const GSTrackBatch *batch)
    {
        int32_t mode = 0;
        std::memcpy(&mode, batch->draw + 41, sizeof(mode));
        return mode;
    }
    static uint32_t skinRunOf(const GSTrackBatch *batch)
    {
        uint32_t run = 0u;
        std::memcpy(&run, batch->draw + kGSTrackSkinRun, sizeof(run));
        return run;
    }
    // The VU memory of the current skin run (carried by its first batch).
    std::vector<float> skinMemory;
    uint32_t skinRun = 0u;

    // A track block drawn through the plain paletted path (index texture + palette, not read from a render target).
    bool trackMultiEligible(const GSDrawState &s, const GSTrackBatch *batch)
    {
        const uint8_t psm = s.context.tex0.psm;
        const bool direct = psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S;
        if (!multiTex || !useSamplers || !s.prim.tme || vram == nullptr || !(isIndexed(psm) || (direct && multiTexDirect())))
            return false;
        const int32_t mode = trackMode(batch);
        if (!(mode == 0 && batch->quadBytes == 0u) && !(mode == 3 && batch->quadBytes == 0x4000u))
            return false;
        const GSContext &c = s.context;
        if (findReinterpretSource(c.tex0.tbp0, c.tex0.psm) != nullptr)
            return false;
        if (!depthAsColorOff() && findDepthReinterpretSource(c.tex0.tbp0, target(c.frame.fbp, c.frame.fbw)) != nullptr)
            return false;
        return true;
    }
    // Direct-colour textures (CT32/24/16, decoded with TEXA's alpha rules, which a batch's states share) as slots with
    // no palette. PS2X_GS_HW_TRACK_MULTITEX_DIRECT=0: paletted textures only, as before.
    static bool multiTexDirect()
    {
        static const bool on = [] { const char *v = std::getenv("PS2X_GS_HW_TRACK_MULTITEX_DIRECT"); return !(v && *v == '0'); }();
        return on;
    }
    // The two states draw alike apart from the paletted texture they read.
    static bool sameExceptTexture(const GSDrawState &a, const GSDrawState &b)
    {
        GSDrawState x = a;
        GSTex0Reg &t = x.context.tex0;
        const GSTex0Reg &u = b.context.tex0;
        t.tbp0 = u.tbp0; t.tbw = u.tbw; t.psm = u.psm; t.tw = u.tw; t.th = u.th;
        t.cbp = u.cbp; t.cpsm = u.cpsm; t.csm = u.csm; t.csa = u.csa; t.cld = u.cld;
        x.context.clamp = b.context.clamp;
        x.texclut = b.texclut;
        x.textureWidth = b.textureWidth;
        x.textureHeight = b.textureHeight;
        return sameState(x, b);
    }
    // Resolves the block's index texture and palette now and gives each of its triangles their slot.
    void addTrackSlot(const GSDrawState &s, const GSTrackBatch *batch)
    {
        const uint32_t triangles = batch->triangles;
        TrackSlot slot;
        if (isIndexed(s.context.tex0.psm))
        {
            slot.index = handleFor(indexTextureFor(s).id);
            slot.palette = handleFor(paletteFor(s));
        }
        else
        {
            slot.index = handleFor(textureFor(s).id); // a direct-colour texture: no palette
            slot.palette = 0u;
        }
        slot.width = std::max<uint32_t>(s.textureWidth, 1u);
        slot.height = std::max<uint32_t>(s.textureHeight, 1u);
        slot.wrapX = (s.context.clamp & 3u) == 0u ? 0u : 1u;
        slot.wrapY = ((s.context.clamp >> 2) & 3u) == 0u ? 0u : 1u;
        uint32_t at = static_cast<uint32_t>(trackSlots.size());
        for (uint32_t i = static_cast<uint32_t>(trackSlots.size()); i-- > 0u;)
            if (trackSlots[i] == slot)
            {
                at = i;
                break;
            }
        if (at == trackSlots.size())
            trackSlots.push_back(slot);
        if (trackMode(batch) == 3)
        {
            // skin: each triangle's 16 quadwords start at the block's first quadword (envBlock.x for a single block)
            const uint32_t first = static_cast<uint32_t>(batch->draw[60]);
            for (uint32_t i = 0; i < triangles; ++i)
                trackTriangleSlots.push_back(at | (((first + i * 16u) & 0x3FFu) << 16));
        }
        else
            trackTriangleSlots.insert(trackTriangleSlots.end(), triangles, at);
    }

    // Draws a batch through the current GS state. The placeholder triangle tells the common path which part of the
    // target this batch can touch; the triangles themselves come from the batch.
    void drawTrack(const GSPrimitiveBatch &b)
    {
        GSTrackBatch *batch = nullptr;
        std::memcpy(&batch, &b.vertices[0].z, sizeof(batch));
        if (!ensure())
        {
            std::free(batch);
            return;
        }
        prepareTrackBuffers();
        const size_t quadBytes = batch->quadBytes != 0u ? batch->quadBytes : batch->triangles * 160u;
        const float *quads = batch->quads;
        const int32_t mode = trackMode(batch);
        if (mode == 3)
        {
            const uint32_t run = skinRunOf(batch);
            if (batch->draw[kGSTrackSkinShared] == 0.0f)
            {
                skinMemory.assign(batch->quads, batch->quads + 0x4000u / sizeof(float));
                skinRun = run;
            }
            else if (run != skinRun || skinMemory.size() * sizeof(float) != 0x4000u)
            {
                std::free(batch); // the run's first batch never arrived
                return;
            }
            else
            {
                quads = skinMemory.data();
                if (trackTriangleBuffer.base == nullptr)
                {
                    // the path below keeps the batch itself until it is drawn: give it the memory
                    auto *full = static_cast<GSTrackBatch *>(std::malloc(offsetof(GSTrackBatch, quads) + 0x4000u));
                    std::memcpy(full, batch, offsetof(GSTrackBatch, quads));
                    std::memcpy(full->quads, quads, 0x4000u);
                    std::free(batch);
                    batch = full;
                    quads = batch->quads;
                }
            }
        }
        if (trackTriangleBuffer.base != nullptr)
        {
            // Skin blocks of one run share the run's VU memory: with a multi-texture batch pending, a block of the same
            // run and draw constants (its first quadword aside) joins it with no data of its own.
            if (mode == 3 && trackPending != nullptr && trackInRing && trackMultiOk && trackMode(trackPending) == 3 &&
                skinRunOf(trackPending) == skinRunOf(batch) && trackSlots.size() < kMaxTrackSlots &&
                std::memcmp(trackPending->draw, batch->draw, 36u * sizeof(float)) == 0 &&
                std::memcmp(trackPending->draw + 41, batch->draw + 41, 19u * sizeof(float)) == 0 &&
                (sameState(trackPendingState, b.state) || sameExceptTexture(trackPendingState, b.state)) && trackMultiEligible(b.state, batch))
            {
                addTrackSlot(b.state, batch);
                trackPending->triangles += batch->triangles;
                std::free(batch);
                return;
            }
            // Straight into the GPU's buffer: joined batches are simply written next to each other.
            PersistentRing &ring = trackTriangleBuffer;
            const bool sameDraw = trackPending != nullptr && trackInRing && trackPending->quadBytes == 0u && batch->quadBytes == 0u &&
                                  std::memcmp(trackPending->draw, batch->draw, 36u * sizeof(float)) == 0 &&
                                  std::memcmp(trackPending->draw + 41, batch->draw + 41, 23u * sizeof(float)) == 0 &&
                                  ring.head == trackRingOffset + trackRingBytes &&
                                  trackRingOffset / ring.sectorBytes == (ring.head + quadBytes - 1u) / ring.sectorBytes;
            bool joins = sameDraw && sameState(trackPendingState, b.state);
            if (sameDraw && trackMultiOk)
            {
                // A multi-texture batch takes every block it can and gives each its slot (a CLUT load in between did not
                // flush, so even a block with the same state may read another palette).
                joins = trackSlots.size() < kMaxTrackSlots && (joins || sameExceptTexture(trackPendingState, b.state)) &&
                        trackMultiEligible(b.state, batch);
                if (joins)
                    addTrackSlot(b.state, batch);
            }
            if (joins)
            {
                std::memcpy(ring.base + ring.head, quads, quadBytes);
                ring.head += quadBytes;
                trackRingBytes += quadBytes;
                trackPending->triangles += batch->triangles;
                std::free(batch);
                return;
            }
            noteBreak(trackPending == nullptr ? "track batch after primitives"
                      : !sameState(trackPendingState, b.state) ? (breakDiagEnabled() ? stateDiff(trackPendingState, b.state) : nullptr)
                                                               : "track batch not joinable");
            flushPending(); // Also draws the previous batch.
            trackRingOffset = ring.allocate(gl(), quadBytes, 256u);
            std::memcpy(ring.base + trackRingOffset, quads, quadBytes);
            trackRingBytes = quadBytes;
            trackInRing = true;
            trackPending = batch;
            trackPendingState = b.state;
            trackSlots.clear();
            trackTriangleSlots.clear();
            trackMultiOk = trackMultiEligible(b.state, batch);
            if (trackMultiOk)
                addTrackSlot(b.state, batch);
            return;
        }
        // Consecutive batches with the same state and constants are one draw.
        if (trackPending != nullptr && trackPending->quadBytes == 0u && batch->quadBytes == 0u && sameState(trackPendingState, b.state) &&
            std::memcmp(trackPending->draw, batch->draw, 36u * sizeof(float)) == 0 &&
            std::memcmp(trackPending->draw + 41, batch->draw + 41, 23u * sizeof(float)) == 0)
        {
            const size_t have = trackPending->triangles * 160u, add = batch->triangles * 160u;
            trackPending = static_cast<GSTrackBatch *>(std::realloc(trackPending, offsetof(GSTrackBatch, quads) + have + add));
            std::memcpy(reinterpret_cast<uint8_t *>(trackPending->quads) + have, batch->quads, add);
            trackPending->triangles += batch->triangles;
            std::free(batch);
            return;
        }
        noteBreak(trackPending == nullptr ? "track batch after primitives"
                  : !sameState(trackPendingState, b.state) ? (breakDiagEnabled() ? stateDiff(trackPendingState, b.state) : nullptr)
                                                           : "track batch not joinable");
        flushPending(); // Also draws the previous batch.
        trackPending = batch;
        trackPendingState = b.state;
        trackMultiOk = false;
    }

    void flushTrack()
    {
        if (trackPending == nullptr)
            return;
        GSTrackBatch *batch = trackPending;
        trackPending = nullptr;
        if (breakDiagEnabled())
            countBreak(drawKind(trackPendingState, trackMultiOk ? "track multi" : "track", trackMode(batch)), batch->triangles);
        else
            countBreak();
        if (ensure())
        {
            const GSContext &c = trackPendingState.context;
            std::vector<HwVertex> extent(3);
            extent[1].x = static_cast<float>(c.scissor.x1) + 1.0f;
            extent[2].y = static_cast<float>(c.scissor.y1) + 1.0f;
            // RC: the half-pixel sampling offset per axis, folded into the target offset (gsToClip.xy - gsToClip.z)
            batch->draw[36] = static_cast<float>(c.xyoffset.ofx) / 16.0f - 0.5f / scaleX;
            batch->draw[37] = static_cast<float>(c.xyoffset.ofy) / 16.0f - 0.5f / scaleY;
            batch->draw[38] = 0.0f;
            batch->draw[40] = zMaxFor(c.zbuf.psm);
            trackDraw = batch;
            trackMultiDraw = trackMultiOk; // even with one slot: a CLUT load since its first block changed the current palette
            draw(trackPendingState, extent);
            trackDraw = nullptr;
            trackMultiDraw = false;
        }
        trackInRing = false;
        trackMultiOk = false;
        std::free(batch);
        ++stats.draws;
    }

    void drawOne(const GSDrawState &s, const std::vector<HwVertex> &verts)
    {
        const Api &g = gl();
        ++frameBatch;
        if (onlyLo >= 0 && (frameBatch < onlyLo || frameBatch > onlyHi) && s.context.frame.fbp == 0 && s.context.frame.fbw == 8 && !(s.prim.tme && s.context.tex0.tbp0 == 0))
            return;
        const GSContext &c = s.context;
        // GOW_GS_HW_SKIPTBP=<hex>: debug, skip draws textured from that block (bisecting post passes)
        static const long skipTbp = std::getenv("GOW_GS_HW_SKIPTBP") ? std::strtol(std::getenv("GOW_GS_HW_SKIPTBP"), nullptr, 16) : -1;
        if (skipTbp >= 0 && s.prim.tme && static_cast<long>(c.tex0.tbp0) == skipTbp)
            return;
        static const double dumpAtSec = std::getenv("GOW_GS_HW_DUMPAT") ? std::atof(std::getenv("GOW_GS_HW_DUMPAT")) : -1.0;
        static const auto t0 = std::chrono::steady_clock::now();
        const double nowSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (dumpAtSec >= 0.0 && nowSec >= dumpAtSec && dumpedAt == 0 && frameBatch == 1)
            dumpedAt = 1;
        if (dumpedAt == 1 && dumped < dumpMax && dumpPresents < 0)
            dumpPresents = 0, presentCount = 0;
        if (dumpPresents >= 0 && presentCount >= dumpPresents && presentCount < dumpPresents + 3 && dumped < dumpMax && (dumpAll || c.frame.fbp == 208 || c.frame.fbp == 320 || dumped < 40 || dumpAfterSkip))
        {
            ++dumped;
            const HwVertex &v0 = verts[0];
            float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f, cmax = 0.0f, amax = 0.0f, zlo = 2.0f, zhi = -1.0f;
            for (const HwVertex &v : verts)
            {
                bx0 = std::min(bx0, v.x), by0 = std::min(by0, v.y), bx1 = std::max(bx1, v.x), by1 = std::max(by1, v.y);
                cmax = std::max({cmax, v.r, v.g, v.b}), amax = std::max(amax, v.a), zlo = std::min(zlo, v.z), zhi = std::max(zhi, v.z);
            }
            const float zscale = zMaxFor(c.zbuf.psm) < 4294967295.0f ? zMaxFor(c.zbuf.psm) : 16777215.0f;
            std::fprintf(stderr, "[gs-hw-dump-bb] #%d %.0f-%.0f,%.0f-%.0f ta0=%x ta1=%x aem=%d fge=%d tfx=%u tcc=%u iip=%d cmax=%.0f amax=%.0f prim=%u z=%x-%x\n",
                         dumped, bx0, bx1, by0, by1, s.texa.ta0, s.texa.ta1, s.texa.aem ? 1 : 0, s.prim.fge ? 1 : 0,
                         c.tex0.tfx, c.tex0.tcc, s.prim.iip ? 1 : 0, cmax, amax, static_cast<unsigned>(s.prim.type),
                         static_cast<unsigned>(zlo * zscale + 0.5f), static_cast<unsigned>(zhi * zscale + 0.5f));
            std::fprintf(stderr,
                         "[gs-hw-dump] #%d fb=%d verts=%zu fbp=%u fbw=%u fpsm=%u zbp=%x zpsm=%x zmsk=%d tme=%d tbp=%x tbw=%u tpsm=%u %ux%u cbp=%x test=%llx alpha=%llx abe=%d fbmsk=%x rawz=%.0f v0=(%.1f,%.1f z=%.3f col=%.0f,%.0f,%.0f,%.0f uv=%.1f,%.1f) scis=%u-%u,%u-%u\n",
                         dumped, frameBatch, verts.size(), c.frame.fbp, c.frame.fbw, c.frame.psm, c.zbuf.zbp, c.zbuf.psm, c.zbuf.zmask ? 1 : 0, s.prim.tme ? 1 : 0,
                         c.tex0.tbp0, c.tex0.tbw, c.tex0.psm, s.textureWidth, s.textureHeight, c.tex0.cbp, (unsigned long long)c.test,
                         (unsigned long long)c.alpha, s.prim.abe ? 1 : 0, c.frame.fbmsk, firstRawZ, v0.x, v0.y, v0.z, v0.r, v0.g, v0.b, v0.a, v0.u, v0.v,
                         c.scissor.x0, c.scissor.x1, c.scissor.y0, c.scissor.y1);
        }
        RenderTarget &rt = target(c.frame.fbp, c.frame.fbw);
        attachDepth(rt, c.zbuf.zbp);
        rt.psm = c.frame.psm;
        ++rt.version;
        rt.lastDrawSeq = ++writeSeq;
        {
            // real extent of what was drawn (vertices clipped to the scissor), not the scissor itself
            float maxX = 0.0f, maxY = 0.0f;
            for (const HwVertex &v : verts)
            {
                maxX = std::max(maxX, v.x);
                maxY = std::max(maxY, v.y);
            }
            const uint32_t bx = static_cast<uint32_t>(std::min<float>(std::max(maxX, 0.0f), static_cast<float>(c.scissor.x1 + 1u)));
            const uint32_t by = static_cast<uint32_t>(std::min<float>(std::max(maxY, 0.0f), static_cast<float>(c.scissor.y1 + 1u)));
            rt.usedW = std::max<uint32_t>(rt.usedW, std::min<uint32_t>(bx, rt.pxW));
            rt.usedH = std::max<uint32_t>(rt.usedH, std::min<uint32_t>(by, rt.pxH));
        }
        g.BindFramebuffer(kFramebuffer, rt.fbo);
        g.Viewport(0, 0, rt.glW, rt.glH);
        g.Enable(kScissorTest);
        const int sx0 = c.scissor.x0, sy0 = c.scissor.y0;
        const int sw = std::max(0, static_cast<int>(c.scissor.x1) - sx0 + 1), sh = std::max(0, static_cast<int>(c.scissor.y1) - sy0 + 1);
        {
            // RC: host pixels [ceil(x0 * scale), ceil((x1 + 1) * scale)): what the half-pixel offset rasterises, at any scale
            const GLint hx0 = hostEdge(static_cast<float>(sx0), scaleX), hy0 = hostEdge(static_cast<float>(sy0), scaleY);
            g.Scissor(hx0, hy0, hostEdge(static_cast<float>(sx0 + sw), scaleX) - hx0, hostEdge(static_cast<float>(sy0 + sh), scaleY) - hy0);
        }
        g.Disable(kCullFace);

        // depth
        // ZTE = 0 means no depth test on the GS (the movie player draws its picture sprite with TEST = 0): ALWAYS
        const uint32_t ztst = ((c.test >> 16) & 1u) ? static_cast<uint32_t>((c.test >> 17) & 3u) : 1u;
        static const bool noDepth = std::getenv("GOW_GS_HW_NODEPTH") != nullptr;
        // Z buffer in this target's own colour memory: tested and written in the shader against the colour words
        const bool zAlias = c.zbuf.zbp == c.frame.fbp && ((c.test >> 16) & 1u) != 0u &&
                            (c.frame.psm == GS_PSM_CT32 || c.frame.psm == GS_PSM_CT24);
        if (noDepth || zAlias) g.Disable(kDepthTest); else g.Enable(kDepthTest);
        const bool zInv = !zAlias && ((c.test >> 16) & 1u) != 0u && zInverted(c.zbuf.zbp);
        if (zInv)
            g.DepthFunc(ztst == 0 ? kNever : ztst == 1 ? kAlways : ztst == 2 ? kLEqual : kLess);
        else
            g.DepthFunc(ztst == 0 ? kNever : ztst == 1 ? kAlways : ztst == 2 ? kGEqual : kGreater);
        std::vector<HwVertex> flippedZ;
        if (zInv)
        {
            flippedZ = verts;
            for (HwVertex &v : flippedZ)
                v.z = 1.0f - v.z;
        }
        const std::vector<HwVertex> &dverts = zInv ? flippedZ : verts;
        if (isZInversion(s, verts))
        {
            if (zInverted(c.zbuf.zbp))
                invertedZ.erase(std::find(invertedZ.begin(), invertedZ.end(), c.zbuf.zbp));
            else
                invertedZ.push_back(c.zbuf.zbp);
        }
        const bool zwrite = !c.zbuf.zmask && !zAlias;
        if (zwrite && ((c.test >> 16) & 1u) != 0u)
        {
            rt.lastDepthSeq = rt.lastDrawSeq;
            rt.zpsm = static_cast<uint8_t>(c.zbuf.psm | 0x30u);
        }
        const bool zAliasWrite = zAlias && !c.zbuf.zmask;

        // colour mask
        const uint32_t fbmsk = c.frame.fbmsk;
        const GLboolean mr = (fbmsk & 0xFF) == 0xFF ? kFalse : kTrue, mg = (fbmsk & 0xFF00) == 0xFF00 ? kFalse : kTrue,
                        mb = (fbmsk & 0xFF0000) == 0xFF0000 ? kFalse : kTrue, ma = (fbmsk & 0xFF000000u) == 0xFF000000u ? kFalse : kTrue;

        bool blend = false, softBlend = false;
        GLenum sf, df, equation;
        float fixScale, constant;
        blendState(s, blend, sf, df, fixScale, constant, equation, softBlend);
        // COLCLAMP=0 with Cs*FIX + Cd and one flat untextured colour (the shadow-volume counting passes: G += 255, then
        // G += 1, modulo 256): every fragment adds the same constant modulo 256, and additions commute, so the fixed-function
        // blend does it in one draw: adding v < 128 is an add, adding v >= 128 is subtracting 256 - v. Exact while the
        // count stays inside 0..255 (it starts at 127). Drawing such passes per triangle through the shader blend stalled
        // the renderer for seconds in fights with many shadow casters.
        float wrapAmount[3] = {0.0f, 0.0f, 0.0f};
        bool wrapCount = false;
        if (softBlend && !zAliasWrite && (s.colclamp & 1u) == 0u && !s.prim.tme && !verts.empty())
        {
            const uint64_t al = c.alpha;
            const uint32_t a = al & 3u, b = (al >> 2) & 3u, cc = (al >> 4) & 3u, d = (al >> 6) & 3u, fix = static_cast<uint32_t>((al >> 32) & 0xFFu);
            if (a == 0u && b == 2u && cc == 2u && d == 1u)
            {
                const float col[3] = {verts[0].r, verts[0].g, verts[0].b};
                const GLboolean written[3] = {mr, mg, mb};
                bool flat = true;
                for (const HwVertex &v : verts)
                    flat = flat && v.r == col[0] && v.g == col[1] && v.b == col[2];
                int direction = 0; // +1 add, -1 subtract, 2 mixed
                for (int ch = 0; ch < 3 && flat; ++ch)
                {
                    if (!written[ch])
                        continue;
                    const uint32_t v = std::min<uint32_t>(255u, (static_cast<uint32_t>(col[ch]) * fix) >> 7);
                    const int dir = v >= 128u ? -1 : 1;
                    direction = direction == 0 || direction == dir ? dir : 2;
                    // the blend multiplies the constant by the source colour (Cs / 255): factor = amount / source
                    wrapAmount[ch] = col[ch] > 0.0f ? static_cast<float>(dir < 0 ? 256u - v : v) / col[ch] : 0.0f;
                }
                if (flat && (direction == 1 || direction == -1))
                {
                    wrapCount = true;
                    softBlend = false;
                    blend = true;
                    sf = kConstantColor;
                    df = kOne;
                    equation = direction < 0 ? kFuncReverseSubtract : kFuncAdd;
                }
            }
        }
        // PABE needs per-pixel control. Cs*As + Cd*(1-As) gets it from the second output; other equations go through the shader.
        const bool pabe = s.prim.abe && s.pabe;
        const bool pabeSource = sf == kSrc1Alpha && df == kOneMinusSrc1Alpha;           // Cs*f + Cd*(1-f): f = 1 keeps Cs
        const bool pabeDest = (sf == kOne || sf == kOneMinusSrc1Alpha) && df == kSrc1Alpha; // Cd*f + Cs*(...): f = 0 keeps Cs
        if (pabe && blend && !pabeSource && !pabeDest)
            softBlend = true;
        if (softBlend || zAliasWrite) // the shader produces the final colour (a Z write replaces the colour word)
            blend = false;
        if (blend)
        {
            g.Enable(kBlend);
            g.BlendEquationSeparate(equation, kFuncAdd);
            g.BlendFuncSeparate(sf, df, kOne, kZero);
            if (wrapCount)
                g.BlendColor(wrapAmount[0], wrapAmount[1], wrapAmount[2], 0.0f);
            else
                g.BlendColor(constant, constant, constant, constant);
        }
        else
            g.Disable(kBlend);

        g.UseProgram(program);
        {
            const bool date = ((c.test >> 14) & 1u) != 0u && c.frame.psm != GS_PSM_CT24;
            setUniform1i(g, locDate, date ? 1 : 0);
            setUniform1i(g, locDatm, ((c.test >> 15) & 1u) != 0u ? 1 : 0);
            const uint64_t al = c.alpha;
            setUniform1i(g, locSwBlend, softBlend && !zAliasWrite ? 1 : 0);
            setUniform1i(g, locPabe, pabe ? 1 : 0);
            setUniform1f(g, locPabeF, pabeDest ? 0.0f : 1.0f);
            setUniform1i(g, locColClamp, (s.colclamp & 1u) != 0u ? 1 : 0);
            setUniform4i(g, locAbcd, static_cast<GLint>(al & 3u), static_cast<GLint>((al >> 2) & 3u), static_cast<GLint>((al >> 4) & 3u), static_cast<GLint>((al >> 6) & 3u));
            setUniform1f(g, locFix, static_cast<float>((al >> 32) & 0xFFu));
            setUniform1i(g, locZAlias, zAlias ? 1 + static_cast<GLint>(ztst) : 0);
            setUniform1i(g, locZAliasWrite, zAliasWrite ? 1 : 0);
            setUniform1f(g, locZAliasMax, zMaxFor(c.zbuf.psm));
            if (date || softBlend || zAlias)
            {
                g.ActiveTexture(kTexture0 + 4);
                g.BindTexture(kTexture2D, rt.color);
                setUniform1i(g, locDest, 4);
                g.ActiveTexture(kTexture0);
                g.TextureBarrier();
            }
        }
        setUniform2f(g, locInvSize, scaleX / static_cast<float>(rt.glW), scaleY / static_cast<float>(rt.glH)); // RC: PS2 px -> the target's host px
        setUniform1i(g, locTme, s.prim.tme ? 1 : 0);
        setUniform1i(g, locFst, s.prim.fst ? 1 : 0);
        setUniform1i(g, locIip, s.prim.iip ? 1 : 0);
        setUniform1i(g, locTfx, c.tex0.tfx);
        setUniform1i(g, locTcc, c.tex0.tcc);
        setUniform1f(g, locBlendScale, 1.0f / 128.0f);
        setUniform1i(g, locOverlayTint, overlayTint() && s.overlay ? 1 : 0);
        if (s.prim.tme)
        {
            // a texture that lives in a render target of the same format is sampled straight from it
            RenderTarget *src = nullptr;
            const auto family = [](uint8_t psm) { return (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) ? 16 : (psm == GS_PSM_CT32 || psm == GS_PSM_CT24) ? 32 : 0; };
            if (family(c.tex0.psm) != 0 && (c.tex0.tbp0 % 32u) == 0u)
                if (RenderTarget *candidate = findTarget(c.tex0.tbp0 / 32u))
                    if (family(candidate->psm) == family(c.tex0.psm) && !uploadedSinceDraw(*candidate, c.tex0.tbp0) &&
                        !overwrittenByDepth(*candidate))
                        src = candidate;
            if (src == &rt)
                g.TextureBarrier();
            Texture dummy;
            RenderTarget *zsrc = nullptr;
            const bool zFormat = c.tex0.psm == 0x30 || c.tex0.psm == 0x31 || c.tex0.psm == 0x32 || c.tex0.psm == 0x3A;
            if (zFormat && (c.tex0.tbp0 % 32u) == 0u)
                for (RenderTarget &t : targets)
                    if (t.depth && t.zbp == c.tex0.tbp0 / 32u && t.fbp != t.zbp)
                        zsrc = &t;
            if (zsrc)
                src = nullptr;
            RenderTarget *rsrc = nullptr;
            if (!src && !zsrc)
                rsrc = findReinterpretSource(c.tex0.tbp0, c.tex0.psm);
            bool depthOwner = false;
            if (!src && !zsrc && !rsrc && !depthAsColorOff())
            {
                rsrc = findDepthReinterpretSource(c.tex0.tbp0, rt);
                depthOwner = rsrc != nullptr;
            }
            if (rsrc == &rt)
                g.TextureBarrier();
            const bool indexed = !(src || rsrc || zsrc) && isIndexed(c.tex0.psm) && vram != nullptr;
            // a multi-texture track batch reads its slots' textures (resolved as its blocks arrived)
            Texture &tex = (src || rsrc || zsrc || trackMultiDraw) ? dummy : indexed ? indexTextureFor(s) : textureFor(s);
            setUniform1i(g, locIndexed, indexed || trackMultiDraw ? 1 : 0); // a multi-texture batch reads its slots (both kinds)
            // RC: texture filter options (ps2_display_options.h), for textures from GS memory: the overlay's (text, HUD,
            // menus) and the world's. A render target sampled as a texture (the game's screen copies) keeps its filter.
            bool linearFilter = s.linearFilter;
            int filterMode = 0, footprintTaps = 1;
            if (!(src || rsrc || zsrc))
            {
                if (s.overlay)
                {
                    const int overlay = ps2_host_display::overlayFilter();
                    if (overlay == ps2_host_display::OverlayFilterSharp)
                        linearFilter = true, filterMode = 1;
                    else if (overlay == ps2_host_display::OverlayFilterNearest)
                        linearFilter = false;
                }
                else
                {
                    const int world = ps2_host_display::worldFilter();
                    if (world == ps2_host_display::WorldFilterNearest)
                        linearFilter = false;
                    else if (world >= ps2_host_display::WorldFilterAniso2 && linearFilter)
                        filterMode = 2, footprintTaps = 2 << (world - ps2_host_display::WorldFilterAniso2);
                }
            }
            setUniform1i(g, locLinear, linearFilter ? 1 : 0);
            setUniform1i(g, locFilterMode, filterMode);
            setUniform1i(g, locFootprintTaps, footprintTaps);
            if (indexed && !trackMultiDraw)
            {
                g.ActiveTexture(kTexture0 + 5);
                g.BindTexture(kTexture2D, paletteFor(s));
                setUniform1i(g, locIdxPalette, 5);
                setUniform4i(g, locWrap, (c.clamp & 3u) == 0u ? 0 : 1, ((c.clamp >> 2) & 3u) == 0u ? 0 : 1, 0, 0);
            }
            const GLuint drawTexture = zsrc ? zsrc->depth : src ? src->color : rsrc ? rsrc->color : tex.id;
            if (useSamplers)
            {
                // indexed textures are read with texelFetch (the sampler does not matter); depth is always point sampled
                const bool linear = linearFilter && !indexed && !zsrc;
                const int key = (linear ? 1 : 0) | ((c.clamp & 3u) != 0u ? 2 : 0) | (((c.clamp >> 2) & 3u) != 0u ? 4 : 0);
                if (key != boundDrawSampler)
                {
                    g.BindSampler(kDrawTexUnit, drawSamplers[key]);
                    boundDrawSampler = key;
                }
                g.ActiveTexture(kTexture0 + kDrawTexUnit);
                g.BindTexture(kTexture2D, drawTexture);
                g.ActiveTexture(kTexture0);
            }
            else
            {
                g.ActiveTexture(kTexture0);
                g.BindTexture(kTexture2D, drawTexture);
            }
            setUniform1i(g, locZTex, !zsrc ? 0 : c.tex0.psm == 0x32 || c.tex0.psm == 0x3A ? 16 : c.tex0.psm == 0x31 ? 24 : 32);
            setUniform1f(g, locZMax, zsrc ? zMaxFor(static_cast<uint8_t>(c.tex0.psm)) : 1.0f);
            setUniform1i(g, locRtTex24, !(src || rsrc) ? 0 : c.tex0.psm == GS_PSM_CT24 ? 1 : family16(c.tex0.psm) ? 2 : 0);
            setUniform1i(g, locReinterp, rsrc ? 1 : 0);
            if (rsrc)
                setupReinterpret(s, *rsrc, depthOwner);
            setUniform1f(g, locTa0, static_cast<float>(s.texa.ta0));
            setUniform1f(g, locTa1, static_cast<float>(s.texa.ta1));
            setUniform1i(g, locAem, s.texa.aem ? 1 : 0);
            if (!useSamplers)
            {
                const GLint filter = linearFilter ? kLinear : kNearest;
                g.TexParameteri(kTexture2D, kTextureMinFilter, filter);
                g.TexParameteri(kTexture2D, kTextureMagFilter, filter);
                const uint64_t clamp = c.clamp;
                const GLint wu = (clamp & 3u) == 0u ? kRepeat : kClampToEdge, wv = ((clamp >> 2) & 3u) == 0u ? kRepeat : kClampToEdge;
                g.TexParameteri(kTexture2D, kTextureWrapS, wu);
                g.TexParameteri(kTexture2D, kTextureWrapT, wv);
                if (indexed)
                {
                    g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
                    g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
                }
            }
            setUniform1i(g, locTex, useSamplers ? static_cast<GLint>(kDrawTexUnit) : 0);
            setUniform2f(g, locTexDim, static_cast<float>(std::max<uint16_t>(s.textureWidth, 1)), static_cast<float>(std::max<uint16_t>(s.textureHeight, 1)));
            if (zsrc)
            {
                setUniform2f(g, locTexSize, static_cast<float>(zsrc->glW) / scaleX, static_cast<float>(zsrc->glH) / scaleY); // RC: the PS2 size its host pixels hold
                if (!useSamplers)
                {
                    g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
                    g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
                }
            }
            else if (src)
                setUniform2f(g, locTexSize, static_cast<float>(src->glW) / scaleX, static_cast<float>(src->glH) / scaleY);
            else
                setUniform2f(g, locTexSize, static_cast<float>(tex.width), static_cast<float>(tex.height));
        }
        g.BindVertexArray(vao);
        g.BindBuffer(kArrayBuffer, vbo);
        // One streaming buffer: re-specifying the store for every draw is far more work in the driver than writing into it.
        constexpr uint32_t kRingVertices = 1u << 20;
        if (!vertexRing.tried)
            vertexRing.init(g, kArrayBuffer, vbo, kRingVertices * sizeof(HwVertex));
        GLint ringFirst;
        if (vertexRing.base != nullptr)
        {
            const size_t bytes = dverts.size() * sizeof(HwVertex);
            const size_t offset = vertexRing.allocate(g, bytes, sizeof(HwVertex));
            std::memcpy(vertexRing.base + offset, dverts.data(), bytes);
            ringFirst = static_cast<GLint>(offset / sizeof(HwVertex));
        }
        else
        {
            if (vboRing == 0u || vboRing + dverts.size() > kRingVertices)
            {
                g.BufferData(kArrayBuffer, static_cast<GLsizeiptr>(kRingVertices * sizeof(HwVertex)), nullptr, kStreamDraw);
                vboRing = 0u;
            }
            ringFirst = static_cast<GLint>(vboRing);
            constexpr GLbitfield kMapFlags = 0x2u | 0x4u | 0x20u; // WRITE | INVALIDATE_RANGE | UNSYNCHRONIZED
            void *dst = g.MapBufferRange(kArrayBuffer, static_cast<GLintptr>(vboRing * sizeof(HwVertex)),
                                         static_cast<GLsizeiptr>(dverts.size() * sizeof(HwVertex)), kMapFlags);
            if (dst)
            {
                std::memcpy(dst, dverts.data(), dverts.size() * sizeof(HwVertex));
                g.UnmapBuffer(kArrayBuffer);
            }
            vboRing += static_cast<uint32_t>(dverts.size());
        }

        bool trackBound = false;
        const auto issueDraw = [&](GLint first, GLsizei count)
        {
            if (trackDraw == nullptr)
            {
                g.DrawArrays(kTriangles, first, count);
                return;
            }
            if (!trackBound)
            {
                constexpr GLenum kStorage = 0x90D2u, kUniform = 0x8A11u, kStream = 0x88E0u, kClipDistance0 = 0x3000u;
                constexpr GLsizeiptr kRingBytes = 64 * 1024 * 1024, kConstantRingBytes = 4 * 1024 * 1024, kAlign = 256;
                constexpr GLbitfield kMapFlags = 0x2u | 0x4u | 0x20u; // WRITE | INVALIDATE_RANGE | UNSYNCHRONIZED
                if (locTrack < 0)
                    locTrack = g.GetUniformLocation(program, "uTrack");
                trackDraw->draw[39] = zInv ? 1.0f : 0.0f;
                // Two streaming rings: re-specifying a buffer for each of the ~1500 batches a frame is far more driver work.
                const auto put = [&](GLenum target, GLuint id, GLintptr &ring, GLsizeiptr capacity, GLuint binding, const void *data, GLsizeiptr bytes)
                {
                    PersistentRing &persistent = target == kStorage ? trackTriangleBuffer : trackConstantBuffer;
                    if (persistent.base != nullptr)
                    {
                        const size_t offset = persistent.allocate(g, static_cast<size_t>(bytes), static_cast<size_t>(kAlign));
                        std::memcpy(persistent.base + offset, data, static_cast<size_t>(bytes));
                        const GLuint use = toDevice(g, id, target == kStorage ? trackTrianglesDev : trackConstantsDev, offset, static_cast<size_t>(bytes));
                        g.BindBufferRange(target, binding, use, static_cast<GLintptr>(offset), bytes);
                        return;
                    }
                    g.BindBuffer(target, id);
                    if (ring == 0 || ring + bytes > capacity)
                    {
                        g.BufferData(target, capacity, nullptr, kStream);
                        ring = 0;
                    }
                    if (void *to = g.MapBufferRange(target, ring, bytes, kMapFlags))
                    {
                        std::memcpy(to, data, static_cast<size_t>(bytes));
                        g.UnmapBuffer(target);
                    }
                    g.BindBufferRange(target, binding, id, ring, bytes);
                    ring += (bytes + kAlign - 1) / kAlign * kAlign;
                };
                if (trackInRing)
                    g.BindBufferRange(kStorage, 0, toDevice(g, trackTriangles, trackTrianglesDev, trackRingOffset, trackRingBytes), static_cast<GLintptr>(trackRingOffset), static_cast<GLsizeiptr>(trackRingBytes));
                else
                    put(kStorage, trackTriangles, trackTriangleRing, kRingBytes, 0, trackDraw->quads, static_cast<GLsizeiptr>(trackDraw->quadBytes != 0u ? trackDraw->quadBytes : trackDraw->triangles * 160u));
                put(kUniform, trackConstants, trackConstantRing, kConstantRingBytes, 1, trackDraw->draw, static_cast<GLsizeiptr>(sizeof(trackDraw->draw)));
                if (trackMultiDraw)
                {
                    put(kStorage, trackTriangles, trackTriangleRing, kRingBytes, 2, trackTriangleSlots.data(),
                        static_cast<GLsizeiptr>(trackTriangleSlots.size() * sizeof(uint32_t)));
                    put(kStorage, trackTriangles, trackTriangleRing, kRingBytes, 3, trackSlots.data(),
                        static_cast<GLsizeiptr>(trackSlots.size() * sizeof(TrackSlot)));
                }
                setUniform1i(g, locMulti, trackMultiDraw ? 1 : 0);
                g.Uniform1i(locTrack, 1);
                g.Enable(kClipDistance0);
                // The near plane is gl_ClipDistance[0]'s; depth past the buffer's range is clamped per pixel (as the GS
                // saturates it) rather than clipped away near the camera.
                g.Enable(0x864Fu); // GL_DEPTH_CLAMP
                trackBound = true;
            }
            g.DrawArrays(kTriangles, 0, static_cast<GLsizei>(trackDraw->triangles * 3u));
        };

        const bool ate = (c.test & 1u) != 0u;
        const uint32_t atst = static_cast<uint32_t>((c.test >> 1) & 7u), aref = static_cast<uint32_t>((c.test >> 4) & 0xFFu);
        const uint32_t afail = static_cast<uint32_t>((c.test >> 12) & 3u);
        setUniform1i(g, locAte, ate ? 1 : 0);
        setUniform1i(g, locAtst, static_cast<GLint>(atst));
        setUniform1i(g, locAref, static_cast<GLint>(aref));
        static const bool forceNoTest = std::getenv("GOW_GS_HW_NOATEST") != nullptr;
        setUniform1i(g, locPass, (ate && !forceNoTest) ? 1 : 0);
        setUniform1i(g, locFailTint, 0);
        static const int traceAt = std::getenv("GOW_GS_HW_DEPTHTRACE") ? std::atoi(std::getenv("GOW_GS_HW_DEPTHTRACE")) : -1;
        const bool tracing = traceAt >= 0 && presentCount >= traceAt && presentCount < traceAt + 1 && rt.depth && rt.fbp == 0;
        const auto depthStats = [&](const char *when)
        {
            std::vector<float> dz(static_cast<size_t>(rt.glW) * rt.glH);
            g.BindFramebuffer(kFramebuffer, rt.fbo);
            g.ReadPixels(0, 0, rt.glW, rt.glH, kDepthComponent, kFloat, dz.data());
            double mx = 0.0;
            size_t nz = 0;
            for (float v : dz) { mx = std::max<double>(mx, v); nz += v > 0.0f; }
            std::fprintf(stderr, "[gs-hw-depth] batch %d %s: max=%.3f nonzero=%zu/%zu (this batch z=%.3f zmsk=%d ztst=%u verts=%zu tbp=%x)\n", frameBatch, when, mx, nz, dz.size(),
                         verts[0].z, c.zbuf.zmask ? 1 : 0, ztst, verts.size(), c.tex0.tbp0);
        };
        if (tracing) depthStats("before");
        // GOW_GS_HW_VOLTRACE=<n>: the first n COLCLAMP=0 draws (shadow volumes): vertex depth sent (after the Z-inversion
        // flip), the depth buffer under the volume's bounding box, the depth test and the blend path
        static const int volTrace = std::getenv("GOW_GS_HW_VOLTRACE") ? std::atoi(std::getenv("GOW_GS_HW_VOLTRACE")) : 0;
        static int volTraced = 0;
        int volBox[4] = {0, -1, 0, -1};
        if ((s.colclamp & 1u) == 0u && zInv && volTraced < volTrace && rt.depth)
        {
            ++volTraced;
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, z0 = 2.0f, z1 = -1.0f;
            for (const HwVertex &v : dverts)
                x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y), z0 = std::min(z0, v.z), z1 = std::max(z1, v.z);
            const int bx0 = std::max(0, static_cast<int>(x0 * scaleX)), bx1 = std::min(static_cast<int>(rt.glW) - 1, static_cast<int>(x1 * scaleX));
            const int by0 = std::max(0, static_cast<int>(y0 * scaleY)), by1 = std::min(static_cast<int>(rt.glH) - 1, static_cast<int>(y1 * scaleY));
            volBox[0] = bx0, volBox[1] = bx1, volBox[2] = by0, volBox[3] = by1;
            size_t trisDown = 0, trisUp = 0;
            for (size_t i = 2; i < dverts.size(); i += 3)
                (dverts[i].g >= 128.0f ? trisDown : trisUp) += 1;
            std::fprintf(stderr, "[gs-hw-vol]   triangles G>=128 %zu, G<128 %zu\n", trisDown, trisUp);
            float d0 = 2.0f, d1 = -1.0f;
            if (bx1 >= bx0 && by1 >= by0)
            {
                std::vector<float> dz(static_cast<size_t>(bx1 - bx0 + 1) * (by1 - by0 + 1));
                g.BindFramebuffer(kFramebuffer, rt.fbo);
                g.ReadPixels(bx0, by0, bx1 - bx0 + 1, by1 - by0 + 1, kDepthComponent, kFloat, dz.data());
                for (float v : dz)
                    d0 = std::min(d0, v), d1 = std::max(d1, v);
            }
            std::fprintf(stderr, "[gs-hw-vol] batch %d verts=%zu zInv=%d ztst=%u vertex z %.6f-%.6f (x %.0f-%.0f y %.0f-%.0f) depth under it %.6f-%.6f softBlend=%d wrapCount=%d zbp=%x attached=%x\n",
                         frameBatch, dverts.size(), zInv ? 1 : 0, ztst, z0, z1, x0, x1, y0, y1, d0, d1, softBlend ? 1 : 0, wrapCount ? 1 : 0,
                         c.zbuf.zbp, rt.zbp);
        }
        g.ColorMask(mr, mg, mb, ma);
        g.DepthMask(zwrite ? kTrue : kFalse);
        if (softBlend && !zAliasWrite && (s.colclamp & 1u) == 0u)
        {
            // wrapping blend (COLCLAMP=0, only the shadow-volume passes): the shader reads the destination, so draw one
            // triangle at a time with a barrier in between; overlapping triangles of one draw then see each other's results
            // like on the GS (the volumes count overlaps this way)
            // GOW-Port: consecutive triangles that cover disjoint pixels share a call (gs_tri_groups.h);
            // GOW_GS_HW_VOLGROUP=0 draws one triangle per call again
            static const bool group = [] { const char *v = std::getenv("GOW_GS_HW_VOLGROUP"); return !(v && v[0] == '0'); }();
            const size_t triCount = verts.size() / 3u;
            if (group)
                gs_tri_groups::build(&verts[0].x, sizeof(HwVertex) / sizeof(float), triCount, triGroups);
            else
            {
                triGroups.clear();
                for (size_t t = 1; t <= triCount; ++t)
                    triGroups.push_back(static_cast<uint32_t>(t));
            }
            uint32_t first = 0;
            for (size_t gi = 0; gi < triGroups.size(); ++gi)
            {
                if (gi != 0)
                    g.TextureBarrier();
                issueDraw(ringFirst + static_cast<GLint>(first * 3u), static_cast<GLsizei>((triGroups[gi] - first) * 3u));
                first = triGroups[gi];
            }
        }
        else
            issueDraw(ringFirst, static_cast<GLsizei>(verts.size()));
        if (volBox[1] >= volBox[0] && volBox[3] >= volBox[2])
        {
            const int w = volBox[1] - volBox[0] + 1, h = volBox[3] - volBox[2] + 1;
            std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u);
            g.PixelStorei(kPackAlignment, 1);
            g.ReadPixels(volBox[0], volBox[2], w, h, kRgba, kUnsignedByte, px.data());
            size_t below = 0, above = 0, equal = 0;
            for (size_t i = 1; i < px.size(); i += 4)
                (px[i] < 127 ? below : px[i] > 127 ? above : equal) += 1;
            std::fprintf(stderr, "[gs-hw-vol]   after: G<127 %zu, G>127 %zu, G=127 %zu\n", below, above, equal);
        }
        static const bool noFailPass = std::getenv("GOW_GS_HW_NOFAIL") != nullptr;
        if (ate && afail != 0u && !noFailPass)
        {
            // failing fragments: 1 FB_ONLY (colour+alpha, no Z), 2 ZB_ONLY (Z only), 3 RGB_ONLY (colour, no alpha, no Z)
            setUniform1i(g, locPass, 2);
            static const bool failTint = std::getenv("GOW_GS_HW_FAILTINT") != nullptr;
            setUniform1i(g, locFailTint, (failTint && afail == 3u && s.prim.tme && c.frame.fbp == 0u) ? 1 : 0);
            if (afail == 1u) { g.DepthMask(kFalse); }
            else if (afail == 2u) { g.ColorMask(kFalse, kFalse, kFalse, kFalse); }
            else { g.DepthMask(kFalse); g.ColorMask(mr, mg, mb, kFalse); }
            issueDraw(ringFirst, static_cast<GLsizei>(verts.size()));
        }
        if (trackBound)
        {
            g.Disable(0x3000u); // GL_CLIP_DISTANCE0
            g.Disable(0x864Fu); // GL_DEPTH_CLAMP
            g.Uniform1i(locTrack, 0);
            setUniform1i(g, locMulti, 0); // the fragment shader reads it for every draw
        }
        ++stats.batches;
        g.Disable(kScissorTest);
        static const int rtDumpAt = std::getenv("GOW_GS_HW_RTDUMP") ? std::atoi(std::getenv("GOW_GS_HW_RTDUMP")) : -1;
        static const double rtDumpSec = std::getenv("GOW_GS_HW_RTDUMPAT") ? std::atof(std::getenv("GOW_GS_HW_RTDUMPAT")) : -1.0;
        static const auto rtT0 = std::chrono::steady_clock::now();
        static int rtDumpPresent = -1;
        // GOW_GS_HW_RTDUMPRANGE=a-b: batches of that frame to dump (default 26-46)
        static const char *rtRange = std::getenv("GOW_GS_HW_RTDUMPRANGE");
        static const int rtDumpLo = rtRange ? std::atoi(rtRange) : 26;
        static const int rtDumpHi = rtRange && std::strchr(rtRange, '-') ? std::atoi(std::strchr(rtRange, '-') + 1) : 46;
        // GOW_GS_HW_RTDUMPFBP=<n>: dump that render target instead of fbp 0 / 208
        static const long rtDumpFbp = std::getenv("GOW_GS_HW_RTDUMPFBP") ? std::strtol(std::getenv("GOW_GS_HW_RTDUMPFBP"), nullptr, 0) : -1;
        static std::vector<bool> rtDumped(1024, false); // with the GOW_GS_HW_DUMP window: the first frame that reaches a batch wins
        if (rtDumpSec >= 0.0 && rtDumpPresent < 0 && frameBatch == 1 && std::chrono::duration<double>(std::chrono::steady_clock::now() - rtT0).count() >= rtDumpSec)
            rtDumpPresent = presentCount;
        if (((rtDumpAt >= 0 && presentCount == rtDumpAt) || (rtDumpPresent >= 0 && presentCount >= rtDumpPresent && presentCount <= rtDumpPresent + 1) || (rtRange && dumpPresents >= 0 && presentCount >= dumpPresents && presentCount < dumpPresents + 3 && !rtDumped[frameBatch & 1023])) && (rtDumpFbp >= 0 ? static_cast<long>(rt.fbp) == rtDumpFbp : (rt.fbp == 0 || rt.fbp == 208)) && frameBatch >= rtDumpLo && frameBatch <= rtDumpHi)
        {
            std::vector<uint8_t> px(static_cast<size_t>(rt.glW) * rt.glH * 4u);
            g.BindFramebuffer(kFramebuffer, rt.fbo);
            g.PixelStorei(kPackAlignment, 1);
            g.ReadPixels(0, 0, rt.glW, rt.glH, kRgba, kUnsignedByte, px.data());
            char name[64];
            std::snprintf(name, sizeof(name), "gs_hw_rt%u_p%d_b%03d.ppm", rt.fbp, presentCount, frameBatch);
            rtDumped[frameBatch & 1023] = true;
            if (FILE *f = std::fopen(name, "wb"))
            {
                std::fprintf(f, "P6 %u %u 255 ", rt.glW, rt.glH);
                for (size_t i = 0; i + 3 < px.size(); i += 4)
                    std::fwrite(&px[i], 1, 3, f);
                std::fclose(f);
            }
            std::snprintf(name, sizeof(name), "gs_hw_rt%u_p%d_b%03d_a.pgm", rt.fbp, presentCount, frameBatch);
            if (FILE *f = std::fopen(name, "wb")) // alpha (the shadow mask reaches the darken pass through it)
            {
                std::fprintf(f, "P5 %u %u 255 ", rt.glW, rt.glH);
                for (size_t i = 3; i < px.size(); i += 4)
                    std::fwrite(&px[i], 1, 1, f);
                std::fclose(f);
            }
        }

        static int errorsShown = 0;
        if (errorsShown < 8)
            if (const GLenum err = g.GetError())
                std::fprintf(stderr, "[gs-hw] GL error 0x%x after batch %llu\n", err, (unsigned long long)stats.batches), ++errorsShown;
    }

    // GOW-Port: GOW_GS_TEXSRC=1 classifies every texture decode (and target readback) by where its data came from, every
    // 5 s: one upload of the same format and buffer, parts / other formats of uploads, local copies, render targets.
    // Measures what a texture store without the GS memory image must handle (docs/native-port.md, step 5).
    struct UploadRect { uint32_t dbp, dbw, dpsm, x, y, w, h, dir; };
    std::vector<UploadRect> uploadRects;
    std::map<std::string, uint64_t> texSources;
    const bool texSrcDiag = std::getenv("GOW_GS_TEXSRC") != nullptr;
    void noteTransfer(const GSTransferCommand &c)
    {
        if (!texSrcDiag)
            return;
        if (uploadRects.size() > 8192u)
            uploadRects.erase(uploadRects.begin(), uploadRects.begin() + 4096);
        uploadRects.push_back({c.bitbltbuf.dbp, c.bitbltbuf.dbw, c.bitbltbuf.dpsm, c.trxpos.dsax, c.trxpos.dsay,
                               c.trxreg.rrw, c.trxreg.rrh, c.direction});
    }
    void classifyTexture(const GSDrawState &s)
    {
        if (!texSrcDiag)
            return;
        const GSTex0Reg &t = s.context.tex0;
        const uint32_t lo = t.tbp0, hi = lo + spanBlocks(t.psm, t.tbw, std::max<uint32_t>(1u, s.textureHeight));
        const char *what = "none";
        uint32_t otherPsm = 0;
        for (auto it = uploadRects.rbegin(); it != uploadRects.rend(); ++it)
        {
            const UploadRect &u = *it;
            const uint32_t ulo = u.dbp, uhi = ulo + spanBlocks(u.dpsm, u.dbw, u.y + u.h);
            if (!(ulo < hi && lo < uhi))
                continue;
            if (u.dir == 2u)
                what = "local-copy";
            else if (u.dpsm != t.psm)
                what = "upload-other-psm", otherPsm = u.dpsm;
            else if (u.dbp == t.tbp0 && u.dbw == t.tbw && u.x == 0u && u.y == 0u && u.w >= s.textureWidth && u.h >= s.textureHeight)
                what = "upload-exact";
            else
                what = "upload-same-psm-part";
            break;
        }
        char key[96];
        std::snprintf(key, sizeof(key), "%s psm=%02x%s", what, t.psm, otherPsm ? (std::string(" from ") + std::to_string(otherPsm)).c_str() : "");
        ++texSources[key];
    }

    void reportStats()
    {
        if (texSrcDiag)
        {
            static auto last = std::chrono::steady_clock::now();
            const auto now = std::chrono::steady_clock::now();
            if (now - last >= std::chrono::seconds(5))
            {
                last = now;
                for (const auto &kv : texSources)
                    std::fprintf(stderr, "[gs-texsrc] %s x%llu\n", kv.first.c_str(), static_cast<unsigned long long>(kv.second));
                texSources.clear();
            }
        }
        if (!statsEnabled)
            return;
        const auto now = std::chrono::steady_clock::now();
        if (now - stats.last < std::chrono::seconds(5))
            return;
        stats.last = now;
        std::fprintf(stderr, "[gs-hw] shuffles=%llu draws=%llu batches=%llu texDecodes=%llu texHits=%llu skippedPsm=%llu skippedPrim=%llu unsupportedBlend=%llu textures=%zu\n",
                     (unsigned long long)stats.shuffles, (unsigned long long)stats.draws, (unsigned long long)stats.batches, (unsigned long long)stats.texDecodes,
                     (unsigned long long)stats.texHits, (unsigned long long)stats.skippedPsm, (unsigned long long)stats.skippedPrim,
                     (unsigned long long)stats.unsupportedBlend, textures.size());
        stats.shuffles = stats.draws = stats.batches = stats.texDecodes = stats.texHits = stats.skippedPsm = stats.skippedPrim = stats.unsupportedBlend = 0;
    }

    // ---- RC: window-based render resolution and anti-aliasing ----------------------------------------------------
    bool scaleStarted = false;

    // The supersampling factor per axis: Anti-aliasing 2x renders twice the pixels (1.41 per axis), 4x four times (2).
    static float supersampling()
    {
        switch (ps2_host_display::antiAliasing())
        {
        case ps2_host_display::AntiAliasing2x: return 1.41421356f;
        case ps2_host_display::AntiAliasing4x: return 2.0f;
        default: return 1.0f;
        }
    }

    // The scale that makes a w x h PS2 picture the window's picture (times the supersampling factor): false with a fixed
    // scale or before the window has laid a picture out. At least 1 per axis (a smaller window is scaled down when
    // shown), and every render target within the GPU's largest texture (16384 at most).
    bool wantedScale(uint32_t w, uint32_t h, float &nx, float &ny) const
    {
        uint32_t rw = 0u, rh = 0u;
        if (fixedScale || w == 0u || h == 0u || !ps2_host_display::renderRequest(rw, rh))
            return false;
        const float k = supersampling();
        const float limit = static_cast<float>(std::min<GLint>(maxTextureSize, 16384) - 1);
        uint32_t widest = 640u;
        for (const RenderTarget &t : targets)
            widest = std::max(widest, t.pxW);
        nx = std::clamp(static_cast<float>(rw) * k / static_cast<float>(w), 1.0f, std::max(1.0f, limit / static_cast<float>(widest)));
        ny = std::clamp(static_cast<float>(rh) * k / static_cast<float>(h), 1.0f, std::max(1.0f, limit / 512.0f));
        return true;
    }

    void logScale(const char *why) const
    {
        uint32_t rw = 0u, rh = 0u;
        ps2_host_display::renderRequest(rw, rh);
        std::fprintf(stderr, "[gs-hw] render scale %.4f x %.4f (%s): picture %ux%u for %ux%u PS2 pixels, anti-aliasing %d, targets %ux%u\n",
                     scaleX, scaleY, why, rw, rh, displayW, displayH, ps2_host_display::antiAliasing(),
                     hostEdge(640.0f, scaleX), hostEdge(512.0f, scaleY));
    }

    // Before the first draw: the window's scale (the window loop lays its picture out before the game starts).
    void startScale()
    {
        scaleStarted = true;
        float nx = 0.0f, ny = 0.0f;
        if (wantedScale(displayW, displayH, nx, ny))
        {
            scaleX = nx;
            scaleY = ny;
            logScale("start");
        }
    }

    // At a present (pending draws flushed): a new window size, mode, aspect or anti-aliasing setting gives a new scale,
    // applied once it has been asked for three presents running (a window being dragged to a new size is not resampled
    // every frame).
    void followWindow(uint32_t w, uint32_t h)
    {
        float nx = 0.0f, ny = 0.0f;
        if (!wantedScale(w, h, nx, ny))
            return;
        displayW = w;
        displayH = h;
        if (std::fabs(nx - scaleX) < 1e-4f && std::fabs(ny - scaleY) < 1e-4f)
        {
            pendingPresents = 0;
            return;
        }
        if (nx == pendingX && ny == pendingY)
            ++pendingPresents;
        else
        {
            pendingX = nx;
            pendingY = ny;
            pendingPresents = 1;
        }
        if (pendingPresents >= 3 || targets.empty())
        {
            pendingPresents = 0;
            rescaleTargets(nx, ny);
        }
    }

    // Every render target to the new scale, its picture and depth resampled (glBlitFramebuffer: colour bilinear, depth
    // nearest), so what the game keeps in a buffer from frame to frame survives; without the blit they are cleared.
    void rescaleTargets(float nx, float ny)
    {
        const Api &g = gl();
        constexpr GLenum kReadFramebuffer = 0x8CA8, kDrawFramebuffer = 0x8CA9;
        scaleX = nx;
        scaleY = ny;
        if (g.BlitFramebuffer && !blitFbo)
            g.GenFramebuffers(1, &blitFbo);
        g.Disable(kScissorTest);
        g.ColorMask(kTrue, kTrue, kTrue, kTrue);
        g.DepthMask(kTrue);
        for (RenderTarget &t : targets)
        {
            const uint32_t w = static_cast<uint32_t>(std::min<GLint>(hostEdge(static_cast<float>(t.pxW), nx), maxTextureSize));
            const uint32_t h = static_cast<uint32_t>(std::min<GLint>(hostEdge(static_cast<float>(t.pxH), ny), maxTextureSize));
            GLuint color = 0, depth = 0;
            g.GenTextures(1, &color);
            g.BindTexture(kTexture2D, color);
            g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), w, h, 0, kRgba, kUnsignedByte, nullptr);
            g.TexParameteri(kTexture2D, kTextureMinFilter, kLinear);
            g.TexParameteri(kTexture2D, kTextureMagFilter, kLinear);
            if (t.depth)
            {
                g.GenTextures(1, &depth);
                g.BindTexture(kTexture2D, depth);
                g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kDepthComponent32F), w, h, 0, kDepthComponent, kFloat, nullptr);
                g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
                g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
            }
            if (g.BlitFramebuffer)
            {
                g.BindFramebuffer(kDrawFramebuffer, blitFbo);
                g.FramebufferTexture2D(kDrawFramebuffer, kColorAttachment0, kTexture2D, color, 0);
                g.FramebufferTexture2D(kDrawFramebuffer, kDepthAttachment, kTexture2D, depth, 0);
                g.BindFramebuffer(kReadFramebuffer, t.fbo);
                const GLint ow = static_cast<GLint>(t.glW), oh = static_cast<GLint>(t.glH);
                g.BlitFramebuffer(0, 0, ow, oh, 0, 0, static_cast<GLint>(w), static_cast<GLint>(h), kColorBufferBit, kLinear);
                if (depth)
                    g.BlitFramebuffer(0, 0, ow, oh, 0, 0, static_cast<GLint>(w), static_cast<GLint>(h), kDepthBufferBit, kNearest);
                g.FramebufferTexture2D(kDrawFramebuffer, kColorAttachment0, kTexture2D, 0u, 0);
                g.FramebufferTexture2D(kDrawFramebuffer, kDepthAttachment, kTexture2D, 0u, 0);
            }
            g.BindFramebuffer(kFramebuffer, t.fbo);
            g.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, color, 0);
            g.FramebufferTexture2D(kFramebuffer, kDepthAttachment, kTexture2D, depth, 0);
            if (!g.BlitFramebuffer)
            {
                g.ClearColor(0.f, 0.f, 0.f, 0.f);
                g.ClearDepth(0.0);
                g.Clear(kColorBufferBit | (depth ? kDepthBufferBit : 0u));
            }
            g.DeleteTextures(1, &t.color);
            if (t.depth)
                g.DeleteTextures(1, &t.depth);
            t.color = color;
            t.depth = depth;
            t.glW = w;
            t.glH = h;
            ++t.version;
        }
        g.BindFramebuffer(kFramebuffer, 0u);
        logScale(g.BlitFramebuffer ? "window changed, targets resampled" : "window changed, targets cleared");
    }

    // A full-screen pass from src (srcW x srcH) into a texture of its own (made or resized as needed): the resolve or FXAA.
    void postPass(GLuint prog, GLuint src, GLuint &fbo, GLuint &tex, uint32_t &texW, uint32_t &texH, uint32_t w, uint32_t h)
    {
        const Api &g = gl();
        if (!fbo || texW != w || texH != h)
        {
            if (tex)
                g.DeleteTextures(1, &tex);
            if (!fbo)
                g.GenFramebuffers(1, &fbo);
            g.GenTextures(1, &tex);
            g.BindTexture(kTexture2D, tex);
            g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), w, h, 0, kRgba, kUnsignedByte, nullptr);
            g.TexParameteri(kTexture2D, kTextureMinFilter, kLinear);
            g.TexParameteri(kTexture2D, kTextureMagFilter, kLinear);
            g.BindFramebuffer(kFramebuffer, fbo);
            g.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, tex, 0);
            texW = w;
            texH = h;
        }
        g.BindFramebuffer(kFramebuffer, fbo);
        g.Viewport(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h));
        g.Disable(kScissorTest);
        g.Disable(kBlend);
        g.Disable(kDepthTest);
        g.ColorMask(kTrue, kTrue, kTrue, kTrue);
        g.UseProgram(prog);
        g.BindVertexArray(presentVao);
        g.ActiveTexture(kTexture0);
        g.BindTexture(kTexture2D, src);
        g.DrawArrays(kTriangles, 0, 3);
    }

    RenderTarget *findTarget(uint32_t fbp)
    {
        for (RenderTarget &t : targets)
            if (t.fbp == fbp)
                return &t;
        return nullptr;
    }
};

GSHwBackend::GSHwBackend() : m_impl(std::make_unique<Impl>()) {}
GSHwBackend::~GSHwBackend() = default;

void GSHwBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    m_impl->vram = vram;
    m_impl->vramSize = vramSize;
    m_impl->store.Initialize(vram, vramSize);
    // GOW-Port: create the GL context now (on the GS worker, while the host context is released) so that it can share
    // objects with the host window and UsesSharedPresentation() is known right after Initialize.
    m_impl->ensure();
}

bool GSHwBackend::UsesSharedPresentation() const
{
    return m_impl->context.Shared() && GSSharedPresent::Active();
}

void GSHwBackend::Reset()
{
    Impl &d = *m_impl;
    d.flushPending();
    d.store.Reset();
    d.invertedZ.clear();
    for (auto &kv : d.textures)
        kv.second.valid = false;
}

void GSHwBackend::Submit(const GSPrimitiveBatch &batch)
{
    if (batch.vertexCount == 0u)
        return;
    Impl &d = *m_impl;
    if (!d.scaleStarted)
        d.startScale();
    if (batch.vertexCount == kGSTrackBatchMarker)
    {
        d.drawTrack(batch);
        return;
    }
    if (!d.ensure())
        return;
    d.submit(batch);
}

void GSHwBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    Impl &d = *m_impl;
    // Reloading the same palette with no upload since changes nothing, and flushing for it splits the draw batches.
    const uint64_t clutKey = (static_cast<uint64_t>(tex0.cbp) << 32) | (static_cast<uint64_t>(tex0.cpsm) << 24) | (static_cast<uint64_t>(tex0.csm) << 22) |
                             (static_cast<uint64_t>(tex0.csa) << 16) | (static_cast<uint64_t>(tex0.cld) << 13) | (static_cast<uint64_t>(tex0.psm) << 6) | texclut.cbw;
    const uint32_t clutPlace = (static_cast<uint32_t>(texclut.cou) << 8) | texclut.cov;
    if (d.lastClutValid && !d.lastClutFromTarget && d.lastClutKey == clutKey && d.lastClutPlace == clutPlace && d.lastClutUploads == d.uploadEpoch)
        return;
    d.lastClutValid = true;
    d.lastClutFromTarget = false;
    d.lastClutKey = clutKey;
    d.lastClutPlace = clutPlace;
    d.lastClutUploads = d.uploadEpoch;
    // A pending multi-texture track batch has resolved its blocks' palettes already: the next block may join it. A CLUT
    // read from a render target draws on the GPU, so the batch goes first (it may have drawn into that target).
    if (!(d.trackPending != nullptr && d.trackMultiOk && d.findReinterpretSource(tex0.cbp, tex0.cpsm) == nullptr))
    {
        d.noteBreak(d.trackPending == nullptr ? "CLUT load" : !d.trackMultiOk ? "CLUT load (track batch, single texture)" : "CLUT load (track batch, CLUT in a target)");
        d.flushPending();
    }
    if (d.initialized)
        d.store.LoadClut(tex0, texclut, [&d](const GSTex0Reg &t, uint32_t width, const uint16_t *xy, uint32_t count, uint32_t *words)
                         {
                             if (d.trackPending != nullptr && d.findReinterpretSource(t.cbp, t.cpsm) != nullptr)
                                 d.flushTrack(); // its slots are resolved: drawing it reads nothing from the CLUT store
                             const bool used = d.clutFromTarget(t, width, xy, count, words);
                             d.lastClutFromTarget = d.lastClutFromTarget || used;
                             return used; });
    else
        d.store.LoadClut(tex0, texclut);
    d.clutHash = d.store.ClutHash();
}

void GSHwBackend::BeginTransfer(const GSTransferCommand &command)
{
    Impl &d = *m_impl;
    d.noteBreak("transfer");
    d.flushPending();
    d.store.BeginTransfer(command);
    d.noteTransfer(command);
    if (command.direction == 0u || command.direction == 2u)
    {
        const uint32_t rows = static_cast<uint32_t>(command.trxpos.dsay) + command.trxreg.rrh;
        const uint32_t lo = command.bitbltbuf.dbp, hi = lo + spanBlocks(command.bitbltbuf.dpsm, command.bitbltbuf.dbw, rows);
        if (command.direction == 0u && command.trxpos.ssay == kGSTextureBankTransferTag && command.trxpos.ssax != 0u)
        {
            // A texture bank put back: the region's textures of that bank are as they were decoded (keyed by bank).
            d.bank = static_cast<int>(command.trxpos.ssax) - 1;
            if (lo != d.bankLo || hi > d.bankHi)
            {
                d.invalidateBlocks(lo, hi);
                d.bankLo = lo;
                d.bankHi = std::max(d.bankHi, hi);
            }
        }
        else
        {
            d.invalidateBlocks(lo, hi); // every bank's textures in the range
            if (lo < d.bankHi && d.bankLo < hi)
                d.bank = -1;
        }
        // GOW_GS_HW_XFERWATCH=<hex block>: debug, log the transfers whose block range holds that block
        static const long xferWatch = std::getenv("GOW_GS_HW_XFERWATCH") ? std::strtol(std::getenv("GOW_GS_HW_XFERWATCH"), nullptr, 16) : -1;
        // GOW_GS_HW_XFERRANGE=<lo hex>-<hi hex>: also log every transfer whose destination block lies in [lo, hi)
        static const char *xferRange = std::getenv("GOW_GS_HW_XFERRANGE");
        static const long rangeLo = xferRange ? std::strtol(xferRange, nullptr, 16) : -1;
        static const long rangeHi = xferRange && std::strchr(xferRange, '-') ? std::strtol(std::strchr(xferRange, '-') + 1, nullptr, 16) : -1;
        if (rangeLo >= 0 && static_cast<long>(lo) >= rangeLo && static_cast<long>(lo) < rangeHi && command.bitbltbuf.dbp != 0x2800u)
            std::fprintf(stderr, "[gs-hw-xfer-range] dir=%u dbp=%x dbw=%u dpsm=%u rr=%ux%u\n", command.direction, command.bitbltbuf.dbp,
                         command.bitbltbuf.dbw, command.bitbltbuf.dpsm, command.trxreg.rrw, command.trxreg.rrh);
        if (xferWatch >= 0 && lo <= static_cast<uint32_t>(xferWatch) && static_cast<uint32_t>(xferWatch) < hi)
            d.xferWatchHit = true, std::fprintf(stderr, "[gs-hw-xfer] dir=%u dbp=%x dbw=%u dpsm=%u dsa=%u,%u rr=%ux%u\n", command.direction,
                         command.bitbltbuf.dbp, command.bitbltbuf.dbw, command.bitbltbuf.dpsm, command.trxpos.dsax,
                         command.trxpos.dsay, command.trxreg.rrw, command.trxreg.rrh);
        if (d.uploadLog.size() > 4096u)
            d.uploadLog.erase(d.uploadLog.begin(), d.uploadLog.begin() + 2048);
        d.uploadLog.push_back({lo, hi, ++d.writeSeq});
    }
}

void GSHwBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    Impl &d = *m_impl;
    if (d.xferWatchHit && sizeBytes >= 32u)
    {
        std::fprintf(stderr, "[gs-hw-xfer] data %u bytes:", sizeBytes);
        for (uint32_t i = 0; i < 32u; ++i)
            std::fprintf(stderr, " %02x", data[i]);
        std::fprintf(stderr, "\n");
    }
    const bool watched = d.xferWatchHit;
    d.xferWatchHit = false;
    d.store.Upload(data, sizeBytes);
    ++d.uploadEpoch;
    if (watched && d.vram)
    {
        static const long block = std::strtol(std::getenv("GOW_GS_HW_XFERWATCH"), nullptr, 16);
        uint32_t h = 2166136261u;
        for (uint32_t i = 0; i < 8192u; ++i)
            h = (h ^ d.vram[static_cast<size_t>(block) * 256u + i]) * 16777619u;
        std::fprintf(stderr, "[gs-hw-xfer] page hash after upload %08x\n", h);
    }
}

void GSHwBackend::Flush()
{
    m_impl->noteBreak("flush");
    m_impl->flushPending();
}

void GSHwBackend::TextureFlush()
{
    m_impl->noteBreak("TEXFLUSH");
    m_impl->flushPending(); // textures are re-read from the store when an upload overlaps them, not on TEXFLUSH
}

void GSHwBackend::Sync(GSSyncReason)
{
    m_impl->noteBreak("sync");
    m_impl->flushPending();
}

bool GSHwBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    Impl &d = *m_impl;
    if (!d.ensure() || context.frame.fbw == 0u)
        return false;
    if (!d.scaleStarted)
        d.startScale();
    d.noteBreak("clear");
    d.flushPending();
    const Api &g = d.gl();
    RenderTarget &rt = d.target(context.frame.fbp, context.frame.fbw);
    g.BindFramebuffer(kFramebuffer, rt.fbo);
    g.Enable(kScissorTest);
    const int sx0 = context.scissor.x0, sy0 = context.scissor.y0;
    {
        const GLint hx0 = Impl::hostEdge(static_cast<float>(sx0), d.scaleX), hy0 = Impl::hostEdge(static_cast<float>(sy0), d.scaleY);
        g.Scissor(hx0, hy0, Impl::hostEdge(static_cast<float>(context.scissor.x1 + 1), d.scaleX) - hx0,
                  Impl::hostEdge(static_cast<float>(context.scissor.y1 + 1), d.scaleY) - hy0);
    }
    g.ColorMask(kTrue, kTrue, kTrue, kTrue);
    g.ClearColor((rgba & 0xFF) / 255.0f, ((rgba >> 8) & 0xFF) / 255.0f, ((rgba >> 16) & 0xFF) / 255.0f, ((rgba >> 24) & 0xFF) / 255.0f);
    g.Clear(kColorBufferBit);
    g.Disable(kScissorTest);
    return true;
}

// GOW-Port: the game never reads GS memory back (LOCAL->HOST), so there is nothing to hand out.
uint32_t GSHwBackend::ConsumeLocalToHostBytes(uint8_t *, uint32_t)
{
    return 0u;
}

uint32_t GSHwBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    return m_impl->store.Read(psm, base, bw, x, y);
}

void GSHwBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    m_impl->store.Write(psm, base, bw, x, y, value);
}

void GSHwBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    m_impl->store.Snapshot(out);
}

GSTransferSnapshot GSHwBackend::GetTransferSnapshot() const
{
    return m_impl->store.TransferState();
}

PresentationFrame GSHwBackend::Present(const GSPresentationRequest &request)
{
    Impl &d = *m_impl;
    PresentationFrame frame;
    if (!d.ensure())
        return frame;
    d.noteBreak("present");
    d.flushPending();
    d.limitFramesInFlight();
    ++d.presentCount;
    d.reportBreaks();
    ++d.presentSerial;
    d.reapRetiredTextures();
    d.dumpAfterSkip = false;
    d.frameBatch = 0;
    d.reportStats();
    const bool enable1 = (request.pmode & 1ull) != 0ull, enable2 = (request.pmode & 2ull) != 0ull;
    const auto decode = [&](bool enabled, uint64_t dispfb, uint64_t display, uint32_t &fbp, uint32_t &fbw, uint32_t &dbx, uint32_t &dby,
                            uint32_t &w, uint32_t &h)
    {
        fbp = static_cast<uint32_t>(dispfb & 0x1FFu);
        fbw = std::max<uint32_t>(1u, static_cast<uint32_t>((dispfb >> 9) & 0x3Fu));
        dbx = static_cast<uint32_t>((dispfb >> 32) & 0x7FFu);
        dby = static_cast<uint32_t>((dispfb >> 43) & 0x7FFu);
        const uint32_t hdiv = static_cast<uint32_t>((display >> 23) & 0xFu) + 1u;
        const uint32_t vdiv = static_cast<uint32_t>((display >> 27) & 0x3u) + 1u;
        w = (static_cast<uint32_t>((display >> 32) & 0xFFFu) + 1u) / hdiv;
        h = (static_cast<uint32_t>((display >> 44) & 0x7FFu) + 1u) / vdiv;
        if ((request.smode2 & 3u) == 3u) // Field mode: each buffer holds one field's lines, half the display height.
            h = (h + 1u) / 2u;
        return enabled && display != 0u && w != 0u && h != 0u;
    };
    // GOW_GS_HW_DISPLOG=1: the display registers each time they change (picture size and placement per mode)
    static const bool dispLog = std::getenv("GOW_GS_HW_DISPLOG") != nullptr;
    static uint64_t lastDisp[6] = {};
    if (dispLog && (request.pmode != lastDisp[0] || request.dispfb1 != lastDisp[1] || request.display1 != lastDisp[2] ||
                    request.dispfb2 != lastDisp[3] || request.display2 != lastDisp[4] || request.smode2 != lastDisp[5]))
    {
        lastDisp[0] = request.pmode; lastDisp[1] = request.dispfb1; lastDisp[2] = request.display1;
        lastDisp[3] = request.dispfb2; lastDisp[4] = request.display2; lastDisp[5] = request.smode2;
        std::fprintf(stderr, "[gs-hw-disp] present=%d pmode=%llx smode2=%llx dispfb1=%llx display1=%llx dispfb2=%llx display2=%llx\n",
                     d.presentCount, (unsigned long long)request.pmode, (unsigned long long)request.smode2, (unsigned long long)request.dispfb1,
                     (unsigned long long)request.display1, (unsigned long long)request.dispfb2, (unsigned long long)request.display2);
    }
    if (d.statsEnabled)
    {
        static int shown = 0;
        if (shown++ < 6)
            std::fprintf(stderr, "[gs-hw] present pmode=%llx smode2=%llx dispfb1=%llx display1=%llx dispfb2=%llx display2=%llx\n",
                         (unsigned long long)request.pmode, (unsigned long long)request.smode2, (unsigned long long)request.dispfb1,
                         (unsigned long long)request.display1, (unsigned long long)request.dispfb2, (unsigned long long)request.display2);
    }
    // the two read circuits; circuit 1 is shown over circuit 2 (or BGCOLOR), blended by ALP (MMOD) or its own alpha x2
    uint32_t fbp1, fbw1, dbx1, dby1, w1, h1, fbp2, fbw2, dbx2, dby2, w2, h2;
    const bool ok1 = enable1 && decode(true, request.dispfb1, request.display1, fbp1, fbw1, dbx1, dby1, w1, h1);
    const bool ok2 = enable2 && decode(true, request.dispfb2, request.display2, fbp2, fbw2, dbx2, dby2, w2, h2);
    // Shared presentation (a GS context sharing objects with the window's, gs_gl.cpp): the composed picture is copied on
    // the GPU into a shared slot texture and the window draws it; no read-back to RAM and no upload back to the GPU.
    const bool shared = d.context.Shared() && GSSharedPresent::Active() && d.gl().CopyImageSubData != nullptr;
    if (!ok1 && !ok2)
        return frame;
    if (shared && !GSGL::SharedAvailable(d.gl()))
        return frame; // the window still holds every slot: this picture is dropped
    // The host window shows the TV area of the game's own picture: 448 lines from DY 50 (gameplay, menus). The movies set
    // a 480-line display at the same DY; their streams are 640x480 with the picture in the top 448 lines and 32 black
    // lines below, which a TV shows in its bottom border. Taller displays are cut to 448 lines, so a movie fills the
    // window like the game does instead of leaving a black band under it.
    constexpr uint32_t kTvLines = 448u;
    const uint32_t fbp = ok1 ? fbp1 : fbp2, w = ok1 ? w1 : w2, h = std::min(ok1 ? h1 : h2, kTvLines);
    frame.displayFbp = fbp;
    frame.sourceFbp = fbp;
    // Videos and full-screen images are uploaded straight into the displayed buffer, so no render target holds them.
    {
        const uint32_t fbw = ok1 ? fbw1 : fbw2, dbx = ok1 ? dbx1 : dbx2, dby = ok1 ? dby1 : dby2;
        const uint64_t dispfb = ok1 ? request.dispfb1 : request.dispfb2;
        const uint32_t psm = static_cast<uint32_t>((dispfb >> 15) & 0x1Fu);
        RenderTarget *shown = d.findTarget(fbp);
        const bool uploaded = !shown || d.uploadedSinceDraw(*shown, fbp * 32u);
        const GSSwizzle::Format &format = GSSwizzle::GetFormat(psm);
        if (uploaded && d.vram && format.table)
        {
            const bool sixteen = format.kind == GSSwizzle::Kind::Bits16;
            frame.pixels.resize(static_cast<size_t>(w) * h * 4u);
            uint32_t *out = reinterpret_cast<uint32_t *>(frame.pixels.data());
            for (uint32_t y = 0; y < h; ++y)
            {
                const GSSwizzle::AxisPart row = GSSwizzle::RowPart(format, fbp * 32u, fbw, y + dby);
                for (uint32_t x = 0; x < w; ++x)
                {
                    const GSSwizzle::Location at = GSSwizzle::Combine(format, row, GSSwizzle::ColumnPart(format, x + dbx));
                    const uint32_t raw = GSSwizzle::LoadAt(format, d.vram + at.byte, at.shift);
                    out[static_cast<size_t>(y) * w + x] = (sixteen ? GSCpuInternal::Rgba5551ToRgba8888(static_cast<uint16_t>(raw)) : raw) | 0xFF000000u;
                }
            }
            frame.width = w;
            frame.height = h;
            if (shared)
            {
                // a movie frame or full-screen image written straight into memory: through a texture into a shared slot
                const Api &g = d.gl();
                if (!d.uploadTex || d.uploadW != w || d.uploadH != h)
                {
                    if (d.uploadTex)
                        g.DeleteTextures(1, &d.uploadTex);
                    g.GenTextures(1, &d.uploadTex);
                    g.BindTexture(kTexture2D, d.uploadTex);
                    g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), w, h, 0, kRgba, kUnsignedByte, nullptr);
                    g.TexParameteri(kTexture2D, kTextureMinFilter, kLinear);
                    g.TexParameteri(kTexture2D, kTextureMagFilter, kLinear);
                    d.uploadW = w;
                    d.uploadH = h;
                }
                g.BindTexture(kTexture2D, d.uploadTex);
                g.PixelStorei(kUnpackAlignment, 1);
                g.TexSubImage2D(kTexture2D, 0, 0, 0, w, h, kRgba, kUnsignedByte, frame.pixels.data());
                g.BindTexture(kTexture2D, 0u);
                GSGL::PublishSharedTexture(g, d.uploadTex, w, h, ++d.sharedSequence);
                return PresentationFrame{};
            }
            return frame;
        }
    }
    // GOW_GS_HW_DISPDUMP=<n>: the n-th present after the displayed buffer's size changed (e.g. a movie starts) writes that
    // whole render target to gs_hw_disp_<fbp>_<w>x<h>.ppm (what the read circuit can reach, beyond the displayed area)
    static const int dispDumpAt = std::getenv("GOW_GS_HW_DISPDUMP") ? std::atoi(std::getenv("GOW_GS_HW_DISPDUMP")) : -1;
    static uint32_t dispDumpSize = 0;
    static int dispDumpCount = 0;
    if (dispDumpAt >= 0)
    {
        if ((w << 16 | h) != dispDumpSize)
            dispDumpSize = w << 16 | h, dispDumpCount = 0;
        if (dispDumpCount++ == dispDumpAt)
            if (RenderTarget *rt = d.findTarget(fbp))
            {
                std::vector<uint8_t> px(static_cast<size_t>(rt->glW) * rt->glH * 4u);
                d.gl().BindFramebuffer(kFramebuffer, rt->fbo);
                d.gl().PixelStorei(kPackAlignment, 1);
                d.gl().ReadPixels(0, 0, rt->glW, rt->glH, kRgba, kUnsignedByte, px.data());
                char name[64];
                std::snprintf(name, sizeof(name), "gs_hw_disp_%u_%ux%u.ppm", fbp, w, h);
                if (FILE *f = std::fopen(name, "wb"))
                {
                    std::fprintf(f, "P6 %u %u 255 ", rt->glW, rt->glH);
                    for (size_t i = 0; i + 3 < px.size(); i += 4)
                        std::fwrite(&px[i], 1, 3, f);
                    std::fclose(f);
                }
            }
    }
    // RC: the scale follows the window (pending draws were flushed above, so nothing is drawn at a mix of scales)
    d.followWindow(w, h);
    const uint32_t outW = static_cast<uint32_t>(std::max(1l, std::lround(w * d.scaleX))),
                   outH = static_cast<uint32_t>(std::max(1l, std::lround(h * d.scaleY)));
    // RC: what is shown: the composed picture, or its supersampling resolve to the window's size, or its FXAA pass
    uint32_t finalW = outW, finalH = outH;
    bool resolve = false;
    if (uint32_t rw = 0u, rh = 0u; d.resolveProgram && !d.fixedScale && ps2_host_display::renderRequest(rw, rh) &&
                                   outW >= rw && outH >= rh && (outW != rw || outH != rh))
    {
        resolve = true;
        finalW = rw;
        finalH = rh;
    }
    const bool fxaa = d.fxaaProgram && ps2_host_display::antiAliasing() == ps2_host_display::AntiAliasingFxaa;
    frame.width = finalW;
    frame.height = finalH;
    if (!shared && Impl::readbackKeepCopy())
        frame.pixels.assign(static_cast<size_t>(finalW) * finalH * 4u, 0u); // readBackFrame sizes and fills it otherwise
    const Api &g = d.gl();
    g.PixelStorei(kPackAlignment, 1);
    static const int depthDumpAt = std::getenv("GOW_GS_HW_DEPTHDUMP") ? std::atoi(std::getenv("GOW_GS_HW_DEPTHDUMP")) : -1;
    if (depthDumpAt >= 0 && d.presentCount == depthDumpAt)
    {
        RenderTarget *main = d.findTarget(0);
        if (main && main->depth)
        {
            std::vector<float> depth(static_cast<size_t>(main->glW) * main->glH);
            g.BindFramebuffer(kFramebuffer, main->fbo);
            g.ReadPixels(0, 0, main->glW, main->glH, kDepthComponent, kFloat, depth.data());
            if (FILE *f = std::fopen("gs_hw_depth.pgm", "wb"))
            {
                std::fprintf(f, "P5 %u %u 255 ", main->glW, main->glH);
                for (float v : depth)
                {
                    const uint8_t b = static_cast<uint8_t>(std::min(255.0f, std::max(0.0f, v * 255.0f)));
                    std::fwrite(&b, 1, 1, f);
                }
                std::fclose(f);
            }
        }
    }

    // GOW_GS_HW_EDGELOG=1: every 300 presents, the displayed buffer's first host rows (at x = width/2) and columns
    // (at y = height/2) before composition (edge artefacts: what the frame buffer holds there)
    static const bool edgeLog = std::getenv("GOW_GS_HW_EDGELOG") != nullptr;
    if (edgeLog && d.presentCount % 300 == 0)
        if (RenderTarget *rt = d.findTarget(fbp))
        {
            uint8_t px[4 * 8];
            g.BindFramebuffer(kFramebuffer, rt->fbo);
            std::fprintf(stderr, "[gs-hw-edge] fbp=%x gl=%ux%u rows:", fbp, rt->glW, rt->glH);
            for (uint32_t y = 0; y < 8; ++y)
            {
                g.ReadPixels(static_cast<GLint>(rt->glW / 2u), static_cast<GLint>(y), 1, 1, kRgba, kUnsignedByte, px);
                std::fprintf(stderr, " %02x%02x%02x", px[0], px[1], px[2]);
            }
            std::fprintf(stderr, " cols:");
            for (uint32_t x = 0; x < 8; ++x)
            {
                g.ReadPixels(static_cast<GLint>(x), static_cast<GLint>(rt->glH / 4u), 1, 1, kRgba, kUnsignedByte, px);
                std::fprintf(stderr, " %02x%02x%02x", px[0], px[1], px[2]);
            }
            std::fprintf(stderr, " usedW=%u pxW=%u\n", rt->usedW, rt->pxW);
        }

    // compose the read circuits on the GPU, then read the result back once
    if (!d.presentProgram)
    {
        frame.pixels.assign(static_cast<size_t>(finalW) * finalH * 4u, 0u);
        return frame;
    }
    if (!d.presentFbo || d.presentW != outW || d.presentH != outH)
    {
        if (d.presentTex)
            g.DeleteTextures(1, &d.presentTex);
        if (!d.presentFbo)
            g.GenFramebuffers(1, &d.presentFbo);
        g.GenTextures(1, &d.presentTex);
        g.BindTexture(kTexture2D, d.presentTex);
        g.TexImage2D(kTexture2D, 0, static_cast<GLint>(kRgba8), outW, outH, 0, kRgba, kUnsignedByte, nullptr);
        // complete without mipmaps (glCopyImageSubData refuses incomplete textures)
        g.TexParameteri(kTexture2D, kTextureMinFilter, kLinear);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kLinear);
        g.BindFramebuffer(kFramebuffer, d.presentFbo);
        g.FramebufferTexture2D(kFramebuffer, kColorAttachment0, kTexture2D, d.presentTex, 0);
        d.presentW = outW;
        d.presentH = outH;
    }
    g.BindFramebuffer(kFramebuffer, d.presentFbo);
    g.Viewport(0, 0, outW, outH);
    g.Disable(kScissorTest);
    g.Disable(kDepthTest);
    g.ColorMask(kTrue, kTrue, kTrue, kTrue);
    g.ClearColor(0.f, 0.f, 0.f, 1.f);
    g.Clear(kColorBufferBit);
    g.UseProgram(d.presentProgram);
    g.BindVertexArray(d.presentVao);
    g.ActiveTexture(kTexture0);
    g.Uniform1i(d.locPresentSrc, 0);
    // Row 0 of the displayed buffer is the game's black line (the 416 -> 448 stretch starts at y 0.5 and a line
    // primitive clears row 0), which a TV's overscan hides on the console: the first two PS2 rows and columns repeat
    // the next one so no dark line shows along the top and left edge.
    g.Uniform2f(d.locPresentEdge, std::round(2.0f * d.scaleX), std::round(2.0f * d.scaleY)); // RC: per axis
    const bool mmod = ((request.pmode >> 5) & 1u) != 0u, slbg = ((request.pmode >> 7) & 1u) != 0u;
    const uint32_t alp = static_cast<uint32_t>((request.pmode >> 8) & 0xFFu);
    const auto drawCircuit = [&](uint32_t cfbp, uint64_t dispfb, uint32_t cdbx, uint32_t cdby, bool alphaFactor)
    {
        RenderTarget *rt = d.findTarget(cfbp);
        if (!rt)
            return;
        g.BindTexture(kTexture2D, rt->color);
        g.TexParameteri(kTexture2D, kTextureMinFilter, kNearest);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kNearest);
        g.Uniform4i(d.locPresentOffset, static_cast<GLint>(std::lround(cdbx * d.scaleX)), static_cast<GLint>(std::lround(cdby * d.scaleY)),
                    ((dispfb >> 15) & 0x1Fu) == GS_PSM_CT24 ? 1 : 0, alphaFactor ? 1 : 0);
        g.DrawArrays(kTriangles, 0, 3);
        g.TexParameteri(kTexture2D, kTextureMinFilter, kLinear);
        g.TexParameteri(kTexture2D, kTextureMagFilter, kLinear);
    };
    g.Disable(kBlend);
    if (ok1 && ok2)
    {
        if (slbg)
        {
            g.ClearColor(static_cast<float>(request.bgcolor & 0xFFu) / 255.f, static_cast<float>((request.bgcolor >> 8) & 0xFFu) / 255.f,
                         static_cast<float>((request.bgcolor >> 16) & 0xFFu) / 255.f, 1.f);
            g.Clear(kColorBufferBit);
        }
        else
            drawCircuit(fbp2, request.dispfb2, dbx2, dby2, false);
        g.Enable(kBlend);
        g.BlendEquationSeparate(kFuncAdd, kFuncAdd);
        if (mmod)
        {
            const float f = static_cast<float>(alp) / 255.f;
            g.BlendColor(f, f, f, f);
            g.BlendFuncSeparate(kConstantColor, kOneMinusConstantColor, kZero, kOne);
        }
        else
            g.BlendFuncSeparate(0x0302 /*SRC_ALPHA*/, 0x0303 /*ONE_MINUS_SRC_ALPHA*/, kZero, kOne);
        drawCircuit(fbp1, request.dispfb1, dbx1, dby1, true);
        g.Disable(kBlend);
    }
    else
        drawCircuit(fbp, ok1 ? request.dispfb1 : request.dispfb2, ok1 ? dbx1 : dbx2, ok1 ? dby1 : dby2, false);
    g.BindVertexArray(d.vao);
    // the displayed image is opaque: force alpha to 1 on the GPU (the host draws it with blending)
    g.ColorMask(kFalse, kFalse, kFalse, kTrue);
    g.ClearColor(0.f, 0.f, 0.f, 1.f);
    g.Clear(kColorBufferBit);
    g.ColorMask(kTrue, kTrue, kTrue, kTrue);
    // RC: supersampling resolve to the window's size, or FXAA, each a pass into a texture of its own
    GLuint shownTex = d.presentTex;
    if (resolve)
    {
        g.UseProgram(d.resolveProgram);
        g.Uniform1i(d.locResolveSrc, 0);
        g.Uniform2f(d.locResolveRatio, static_cast<float>(outW) / static_cast<float>(finalW), static_cast<float>(outH) / static_cast<float>(finalH));
        d.postPass(d.resolveProgram, shownTex, d.resolveFbo, d.resolveTex, d.resolveW, d.resolveH, finalW, finalH);
        shownTex = d.resolveTex;
    }
    if (fxaa)
    {
        g.UseProgram(d.fxaaProgram);
        g.Uniform1i(d.locFxaaSrc, 0);
        d.postPass(d.fxaaProgram, shownTex, d.fxaaFbo, d.fxaaTex, d.fxaaW, d.fxaaH, finalW, finalH);
        shownTex = d.fxaaTex;
    }
    if (shownTex != d.presentTex)
    {
        g.BindVertexArray(d.vao);
        g.BindFramebuffer(kFramebuffer, shownTex == d.fxaaTex ? d.fxaaFbo : d.resolveFbo);
    }
    if (shared)
    {
        GSGL::PublishSharedTexture(g, shownTex, finalW, finalH, ++d.sharedSequence);
        return PresentationFrame{};
    }
    d.readBackFrame(g, finalW, finalH, frame.pixels);
    // the frontend packs presentation rows with a fixed 640 pixel stride
    if (frame.width < 640u)
    {
        std::vector<uint8_t> rows(static_cast<size_t>(640u) * frame.height * 4u, 0u);
        for (uint32_t y = 0; y < frame.height; ++y)
            std::memcpy(rows.data() + static_cast<size_t>(y) * 640u * 4u, frame.pixels.data() + static_cast<size_t>(y) * frame.width * 4u,
                        static_cast<size_t>(frame.width) * 4u);
        frame.pixels = std::move(rows);
    }
    return frame;
}
