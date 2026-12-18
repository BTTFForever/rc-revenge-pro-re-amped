// What the game's shape-drawing VU1 programs have in common, written as ordinary C++: VU arithmetic, the near-plane
// and screen-edge clipping, and writing GIF packets. Each program is a thin main loop around this (trdr_shape.cpp,
// env_shape.cpp), and differs from the others in small ways recorded in ShapeProgram's settings.
//
// Arithmetic follows the VU: operands are normalised, results flush to zero or clamp, and the caller has the host FPU
// rounding toward zero. Each step follows the original order because float rounding depends on it.
//
// Two builds of these sources (RENDERER_P2_DESIGN.md 4.1). RC_VU1_LEAN chooses one, and with it the namespace and
// the four arithmetic operations (ADD, SUB, MUL, MADD):
// - strict (RC_VU1_LEAN undefined or 0; library rc_vu1_ref and the game, namespace rc::vu1): every result checked
//   in double precision, as above;
// - lean (RC_VU1_LEAN 1; library rc_vu1_lean, namespace rc::vu1l): the host's own operation under MXCSR = round toward
//   zero + flush to zero + denormals are zero, and the strict operation for the few operand classes that mode cannot
//   treat as the VU does (vu_lean.h). rc::vu1l::run sets that mode itself. Nothing else differs.
// RC_VU1_NAMESPACE may be defined before this header to put a build under another name (tools/rc_replay's
// shape_lean.cpp includes the sources as text).
#pragma once

#ifndef RC_VU1_LEAN
#define RC_VU1_LEAN 0
#endif
#ifndef RC_VU1_NAMESPACE
#if RC_VU1_LEAN
#define RC_VU1_NAMESPACE vu1l
#else
#define RC_VU1_NAMESPACE vu1
#endif
#endif
// The strict operations' names: their own in the strict build, fadd -> faddStrict in the lean one (vu_lean.h's
// fall-backs call them).
#if RC_VU1_LEAN
#define RC_VU1_STRICT_OP(name) name##Strict
#else
#define RC_VU1_STRICT_OP(name) name
#endif

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include <emmintrin.h>

namespace rc::RC_VU1_NAMESPACE {

using KickList = std::vector<std::vector<uint8_t>>;
// One XGKICK: the GIF packet as the program sends it (the references' Io entry, vu1_ref.h).
using PacketFn = void (*)(void *user, const uint8_t *data, uint32_t bytes);
// (Sub-pixel channel, NOTES "Vulkan: sub-pixel positions") The same with a code a quadword of the packet (subpixCode,
// 0 for none), for the positions the program wrote with FTOI4.
using PacketSubFn = void (*)(void *user, const uint8_t *data, uint32_t bytes, const uint32_t *codes);

enum Lanes : int { X = 1, Y = 2, Z = 4, W = 8, XY = X | Y, XYZ = X | Y | Z, XYW = X | Y | W, XYZW = 15 };

struct V
{
    float f[4];
};

inline uint32_t bits(float value)
{
    uint32_t out;
    std::memcpy(&out, &value, 4);
    return out;
}

inline float fromBits(uint32_t value)
{
    float out;
    std::memcpy(&out, &value, 4);
    return out;
}

// An operand as the VU sees it: denormals are zero, infinities and NaNs are the largest finite value.
inline float norm(float value)
{
    const uint32_t raw = bits(value);
    const uint32_t exponent = raw & 0x7F800000u;
    if (exponent == 0u)
        return fromBits(raw & 0x80000000u);
    if (exponent == 0x7F800000u)
        return fromBits((raw & 0x80000000u) | 0x7F7FFFFFu);
    return value;
}

struct Fmac
{
    float value;
    bool negative;
};

// `single` is the result in single precision, which is the value the VU produces. The exact result
// only decides whether it overflowed or underflowed.
inline Fmac RC_VU1_STRICT_OP(finish)(float single, double exact)
{
    const double magnitude = std::fabs(exact);
    const bool negative = std::signbit(exact);
    if (magnitude > static_cast<double>(std::numeric_limits<float>::max()))
        return {fromBits((negative ? 0x80000000u : 0u) | 0x7F7FFFFFu), negative};
    if (magnitude < static_cast<double>(std::numeric_limits<float>::min()))
        return {fromBits(negative ? 0x80000000u : 0u), negative};
    return {single, negative};
}

inline Fmac RC_VU1_STRICT_OP(fadd)(float a, float b)
{
    const float s = norm(a), t = norm(b);
    return RC_VU1_STRICT_OP(finish)(s + t, static_cast<double>(s) + static_cast<double>(t));
}

inline Fmac RC_VU1_STRICT_OP(fsub)(float a, float b)
{
    const float s = norm(a), t = norm(b);
    return RC_VU1_STRICT_OP(finish)(s - t, static_cast<double>(s) - static_cast<double>(t));
}

inline Fmac RC_VU1_STRICT_OP(fmul)(float a, float b)
{
    const float s = norm(a), t = norm(b);
    return RC_VU1_STRICT_OP(finish)(s * t, static_cast<double>(s) * static_cast<double>(t));
}

// The product is rounded to single precision before the sum, as the hardware does.
inline Fmac RC_VU1_STRICT_OP(fmadd)(float acc, float a, float b)
{
    const float accumulator = norm(acc), s = norm(a), t = norm(b);
    const float product = s * t;
    return RC_VU1_STRICT_OP(finish)(accumulator + product, static_cast<double>(accumulator) + static_cast<double>(s) * static_cast<double>(t));
}

#if RC_VU1_LEAN
} // namespace rc::RC_VU1_NAMESPACE
#include "vu_lean.h"
namespace rc::RC_VU1_NAMESPACE {
#endif

inline float vuDivide(float numeratorRaw, float denominatorRaw)
{
    const float numerator = norm(numeratorRaw);
    const float denominator = norm(denominatorRaw);
    if (denominator == 0.0f)
    {
        const bool opposite = std::signbit(numerator) != std::signbit(denominator);
        return opposite ? -std::numeric_limits<float>::max() : std::numeric_limits<float>::max();
    }
    return norm(numerator / denominator);
}

inline int32_t ftoiRaw(float normalised, float scale)
{
    const float scaled = scale == 1.0f ? normalised : normalised * scale;
    if (scaled >= 2147483648.0f)
        return 0x7FFFFFFF;
    return _mm_cvttss_si32(_mm_set_ss(scaled));
}

inline float ftoi0(float value) { return fromBits(static_cast<uint32_t>(ftoiRaw(norm(value), 1.0f))); }
inline float ftoi4(float value) { return fromBits(static_cast<uint32_t>(ftoiRaw(norm(value), 16.0f))); }
inline float itof0(float value) { return static_cast<float>(static_cast<int32_t>(bits(value))); }

// (Sub-pixel channel, NOTES "Vulkan: sub-pixel positions") What FTOI4 dropped from a screen position: the fractions of
// X * 16 and Y * 16 below the integer words the program wrote, 15 bits each (X in bits 16-30, Y in bits 0-14), bit 31
// set; 0 when either word is not that truncation of the float (a negative, clamped or odd value). The same in any
// rounding mode: the product by 16 and the difference are exact, the last conversion truncates.
inline uint32_t subpixCode(float x, float y, uint32_t xWord, uint32_t yWord)
{
    const float fx = x * 16.0f - static_cast<float>(static_cast<int32_t>(xWord));
    const float fy = y * 16.0f - static_cast<float>(static_cast<int32_t>(yWord));
    if (!(fx >= 0.0f && fx < 1.0f && fy >= 0.0f && fy < 1.0f))
        return 0u;
    return 0x80000000u | static_cast<uint32_t>(fx * 32768.0f) << 16 | static_cast<uint32_t>(fy * 32768.0f);
}

// The shadow of VU data memory the sub-pixel channel keeps: four words a quadword (the X and Y words of a position
// written there with FTOI4, its subpixCode, 0). The codes of a packet of `quads` quadwords read from VU memory at
// `quad` (as copyGifPacket reads it, `data` its bytes): a quadword's code where the shadow's words are the packet's.
// Null when no quadword has one.
inline const uint32_t *subpixPacketCodes(const uint32_t *shadow, int quad, const uint8_t *data, uint32_t quads, std::vector<uint32_t> &out)
{
    bool any = false;
    for (uint32_t i = 0; i < quads; ++i)
    {
        const uint32_t *e = shadow + ((quad + static_cast<int>(i)) & 0x3FF) * 4;
        if (!e[2])
            continue;
        uint32_t w[2];
        std::memcpy(w, data + i * 16u, 8);
        if (w[0] != e[0] || w[1] != e[1])
            continue;
        if (!any)
            out.assign(quads, 0u), any = true;
        out[i] = e[2];
    }
    return any ? out.data() : nullptr;
}

// The reciprocal of a vector's length, as the VU's ERLENG computes it: zero for a zero vector.
inline float reciprocalLength(const V &v)
{
    const float x = norm(v.f[0]), y = norm(v.f[1]), z = norm(v.f[2]);
    const float length = std::sqrt(x * x + y * y + z * z);
    return length != 0.0f ? 1.0f / length : length;
}

enum class QuickWrap { Flush, None, FlushFirst };

// Where the programs differ. The clipping routines are the same text in all of them, at different addresses.
struct ShapeLayout
{
    // Return addresses a program stores in VU memory when it calls its scissor routine. They are visible in the memory
    // the program leaves behind.
    int linkQuick, linkClipOne, linkClipTwoFirst, linkClipTwoSecond;
    int firstVertex, wrapAt;     // The GS packet being written cycles between these quadword addresses.
    int listA, listB;            // The clipper's two vertex lists.
    int linkSlot, secondTriangle;
    int quickTemp[3];            // The registers the quick path builds screen positions in. Their w lanes reach the GS.
    int flushQuad;               // The small packet sent when the packet buffer wraps.
    QuickWrap quickWrap;
    bool flushOnClippedWrap;
    int constantsOffset;         // Added to the fixed VU memory addresses of the constants.
    bool hasWindingFlag;         // Otherwise a triangle is drawn only when it faces the viewer.
    bool hasDepthBias;           // A depth bias in the first corner's texture w.
    bool biasInQuickPath = false; // Same bias, added only on the path that needs no clipping.
    bool biasInKick = false;      // Same bias, added again as each triangle is written.
};

struct ShapeProgram
{
    uint8_t *mem;
    V r[32];
    const ShapeLayout &layout;
    KickList *kicks = nullptr;        // the old entry points collect the packets here...
    PacketFn packetFn = nullptr;      // ... the Io entry hands each one to a callback
    void *packetUser = nullptr;
    std::vector<uint8_t> scratch;     // the packet being handed over (Io entry)
    // (Sub-pixel channel) With a shadow (subpixPacketCodes), the positions the program writes are noted in it, and a
    // packet with codes goes to packetSubFn instead of packetFn.
    uint32_t *subpix = nullptr;
    PacketSubFn packetSubFn = nullptr;
    std::vector<uint32_t> subCodes;
    float acc[4]{};
    float q = 0.0f;
    uint32_t clipFlags = 0u;
    int vi11;
    int behind = 0;

    ShapeProgram(uint8_t *memory, const float registers[32][4], const ShapeLayout &shapeLayout, KickList &kickList);
    ShapeProgram(uint8_t *memory, const float registers[32][4], const ShapeLayout &shapeLayout, PacketFn fn, void *user);

    V &operator[](int index) { return r[index]; }
    V load(int quad) const
    {
        V out;
        std::memcpy(out.f, mem + (quad & 0x3FF) * 16, 16);
        return out;
    }
    void store(int quad, const V &value) { std::memcpy(mem + (quad & 0x3FF) * 16, value.f, 16); }
    // A position after FTOI4 (`x`, `y`: the floats it converted), noted in the sub-pixel shadow.
    void storePosition(int quad, const V &value, float x, float y)
    {
        store(quad, value);
        if (subpix)
        {
            uint32_t *e = subpix + (quad & 0x3FF) * 4;
            e[0] = bits(value.f[0]);
            e[1] = bits(value.f[1]);
            e[2] = subpixCode(x, y, e[0], e[1]);
        }
    }
    int16_t loadInt(int quad, int lane) const
    {
        int16_t out;
        std::memcpy(&out, mem + (quad & 0x3FF) * 16 + lane * 4, 2);
        return out;
    }

    // The VU stores an integer register as a word, zero-extended.
    void storeInt(int quad, int lane, uint16_t value)
    {
        const uint32_t word = value;
        std::memcpy(mem + (quad & 0x3FF) * 16 + lane * 4, &word, 4);
    }

    void kick(int quad);
    void loadConstants(); // The transform, viewport, light position and clip range from fixed VU memory.
    bool setupTriangle(int &reader); // Loads and transforms a triangle; false if it faces away.
    void applyTint();                // Colour registers: integer to float, tint and offset from VU memory, and back.
    void drawTriangle();             // Near-plane cases, then the screen.

    void mulLane(V &dst, const V &a, const V &b, int lanes);
    void mulBy(V &dst, float by, int lanes);
    void addTo(V &dst, const V &a, const V &b, int lanes);
    void subTo(V &dst, const V &a, const V &b, int lanes);
    void transform(int reg);
    void clip(int reg);
    void perspective(int position, int texture, bool scaleTextureByQ);
    void rotateForward();
    void rotateBackward();
    void kickTriangle();
    void writeQuickTriangle();
    void clipOneInFront();
    void clipTwoInFront();
    void scissor(int link, bool testFirst);
    int clipStage(int axis, float limit, bool lowerBound, int source, int dest, int count);
};

// The main loop the track and Track Editor programs share: texture blocks, register blocks, and a per-triangle step.
template <typename PerTriangle>
void runTextureBlocks(ShapeProgram &p, int reader, PerTriangle perTriangle)
{
    int count = p.loadInt(reader, 2);
    bool startTextureBlock = true;
    for (;;)
    {
        // A negative count is a block of GS registers: kick it and step over it.
        while (count < 0)
        {
            p.kick(reader + 1);
            reader += 1 - count;
            count = p.loadInt(reader, 2);
            startTextureBlock = true;
            if (count == 0)
                return;
        }
        if (count == 0)
            return;

        if (startTextureBlock)
        {
            // Four quadwords of texture state go out through a packet at the start of VU memory.
            for (int i = 0; i < 4; ++i)
                p.store(3 + i, p.load(reader + i));
            reader += 4;
            p.kick(0);
            p.vi11 = p.layout.firstVertex;
            startTextureBlock = false;
        }

        for (; count != 0; --count)
            perTriangle(reader);

        count = p.loadInt(reader, 2);
        startTextureBlock = true;
    }
}

#if RC_VU1_LEAN
// (P2 step 9 batch 3) TRdr_VUShapeProg's layout and its per-triangle step (trdr_shape.cpp: setupTriangle, applyTint,
// drawTriangle on the triangle at `reader`), for the fast path's hard triangles. The lean build only.
const ShapeLayout &trdrLayout();
void trdrStep(ShapeProgram &p, int reader);
// (P2 step 9 batch 4) The same for the fast paths of the Env, TERdr and skin programs (render/shape): env_shape.cpp's
// step (setupTriangle; environmentCorners under the map, else the colours' integers; applyTint and drawTriangle for a
// triangle that faces the viewer), terdr_shape.cpp's (setupTriangle, lightCorners, drawTriangle), skin_shape.cpp's
// (loadAndTransform, drawTriangle on the sixteen quadwords at `reader`) and the skin program's register loads before
// its loop.
const ShapeLayout &envLayout();
void envStep(ShapeProgram &p, int reader, bool environment);
const ShapeLayout &terdrLayout();
void terdrStep(ShapeProgram &p, int reader);
const ShapeLayout &skinLayout();
void skinPrologue(ShapeProgram &p);
void skinStep(ShapeProgram &p, int reader);
// (Way B7) The water program's layout, its start (the register packet, the constants, the pass counter) and one
// triangle's three passes with the kicks around them (water_shape.cpp), for the water path's run's last triangle.
const ShapeLayout &waterLayout();
void waterPrologue(ShapeProgram &p);
void waterStep(ShapeProgram &p, int reader);
#endif

} // namespace rc::RC_VU1_NAMESPACE
