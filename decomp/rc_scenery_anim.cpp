// Enhancement: the levels' animated scenery at the picture rate (rc_scenery_anim.h).
//
// The boned objects (trees, animals, machines) are posed from key frames 33 ms apart, and the original shows each as it
// stands: 30 poses a second at any frame rate, and the object's own place and turn only followed when the pose changed.
// With Smooth motion the drawn pose is the blend of the two key frames around the animation's time, every picture: each
// bone's turn along the shortest arc (so nothing shrinks), its place along the curve through the neighbouring frames.
//
// The posed bones are also read by the game: a moving object's collision can sit on one (AnimSetOcolPosition; the
// dolphins of levels 6, 12, 18 and 24, five objects each on levels 5 and 17). That pose stays the original's whole key
// frame, at the object's real place, and is now made whether or not the object is in view and on the logic ticks only
// (poseForGame), so a race does not depend on the width of the view or on the frame rate. The drawn pose is written over
// it for the draw and the other put back.
#include "rc_scenery_anim.h"

#include "rc_decomp.h"
#include "rc_frame_tick.h"
#include "rc_realtime.h"
#include "rc_settings.h"
#include "rc_vfx_pace.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace rc {
void MxAnim_OutputFlatFrame(ptr32<sAnimOutput> pOutput, ptr32<sMxAnimCtrl> pCtrl, s32, ptr32<_sVec3> pTsoPos, ptr32<_sMat33> pTsoMat); // skinanim.cpp
} // namespace rc

namespace rc::sceneryanim {

namespace {

template <typename T>
T &mem(uint32_t address) { return *static_cast<T *>(guest_host(address)); }
float f32(uint32_t address) { return mem<float>(address); }

constexpr uint32_t kTsoStride = 0x3cu, kNodeBytes = 0x30u;

float maxStep(uint32_t frames, uint32_t nodes, uint32_t a, uint32_t b, float &turn)
{
    float most = 0.0f;
    turn = 0.0f;
    for (uint32_t i = 0; i < nodes; ++i)
    {
        const uint32_t p = frames + (a * nodes + i) * kNodeBytes, q = frames + (b * nodes + i) * kNodeBytes;
        float d = 0.0f, trace = 0.0f, la = 0.0f, lb = 0.0f;
        for (uint32_t k = 0; k < 3; ++k)
            d += (f32(p + 0x24u + 4u * k) - f32(q + 0x24u + 4u * k)) * (f32(p + 0x24u + 4u * k) - f32(q + 0x24u + 4u * k));
        for (uint32_t k = 0; k < 9; ++k)
        {
            trace += f32(p + 4u * k) * f32(q + 4u * k);
            la += f32(p + 4u * k) * f32(p + 4u * k);
            lb += f32(q + 4u * k) * f32(q + 4u * k);
        }
        most = std::max(most, std::sqrt(d));
        const float norm = std::sqrt(la * lb) / 3.0f;
        if (norm > 1e-9f)
            turn = std::max(turn, std::acos(std::clamp((trace / norm - 1.0f) / 2.0f, -1.0f, 1.0f)) * 57.29578f);
    }
    return most;
}

struct Vec
{
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec load(uint32_t address) { return {f32(address), f32(address + 4u), f32(address + 8u)}; }
void store(uint32_t address, Vec v)
{
    mem<float>(address) = v.x;
    mem<float>(address + 4u) = v.y;
    mem<float>(address + 8u) = v.z;
}

struct Rows
{
    Vec r[3];
};

struct Quat
{
    float w, x, y, z;
};

// A rotation's quaternion and back, rows as axes (the sense cancels out: both ways use the same one).
Quat toQuat(const Rows &m)
{
    const float a = m.r[0].x, b = m.r[1].y, c = m.r[2].z;
    Quat q{1.0f + a + b + c, 1.0f + a - b - c, 1.0f - a + b - c, 1.0f - a - b + c};
    const float yz = m.r[1].z - m.r[2].y, zx = m.r[2].x - m.r[0].z, xy = m.r[0].y - m.r[1].x;
    const float sxy = m.r[0].y + m.r[1].x, syz = m.r[1].z + m.r[2].y, szx = m.r[2].x + m.r[0].z;
    if (q.w >= q.x && q.w >= q.y && q.w >= q.z)
        q = {q.w, yz, zx, xy};
    else if (q.x >= q.y && q.x >= q.z)
        q = {yz, q.x, sxy, szx};
    else if (q.y >= q.z)
        q = {zx, sxy, q.y, syz};
    else
        q = {xy, szx, syz, q.z};
    const float n = 1.0f / std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return {q.w * n, q.x * n, q.y * n, q.z * n};
}
Rows toRows(Quat q)
{
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, xy = q.x * q.y, yz = q.y * q.z, zx = q.z * q.x;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    return {{{1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (zx - wy)},
             {2.0f * (xy - wz), 1.0f - 2.0f * (zz + xx), 2.0f * (yz + wx)},
             {2.0f * (zx + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy)}}};
}
Quat slerp(Quat a, Quat b, float t)
{
    float d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    const float sign = d < 0.0f ? -1.0f : 1.0f;
    d *= sign;
    float p = 1.0f - t, q = t;
    if (d < 0.9995f)
    {
        const float angle = std::acos(d), s = 1.0f / std::sin(angle);
        p = std::sin(p * angle) * s;
        q = std::sin(q * angle) * s;
    }
    q *= sign;
    const Quat r{a.w * p + b.w * q, a.x * p + b.x * q, a.y * p + b.y * q, a.z * p + b.z * q};
    const float n = 1.0f / std::sqrt(r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z);
    return {r.w * n, r.x * n, r.y * n, r.z * n};
}

// The rows' lengths taken off, `size`; false unless what is left is a rotation (or a mirrored one: `mirror`, turned back).
bool rotation(Rows &m, Vec &size, bool &mirror)
{
    float length[3];
    for (int k = 0; k < 3; ++k)
    {
        length[k] = std::sqrt(dot(m.r[k], m.r[k]));
        if (!(length[k] > 1e-6f))
            return false;
        m.r[k] = m.r[k] * (1.0f / length[k]);
    }
    size = {length[0], length[1], length[2]};
    if (std::abs(dot(m.r[0], m.r[1])) > 0.02f || std::abs(dot(m.r[1], m.r[2])) > 0.02f || std::abs(dot(m.r[2], m.r[0])) > 0.02f)
        return false;
    const Vec a = m.r[0], b = m.r[1];
    mirror = dot({a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}, m.r[2]) < 0.0f;
    if (mirror)
        for (Vec &r : m.r)
            r = r * -1.0f;
    return true;
}

Rows between(const Rows &a, const Rows &b, float t)
{
    Rows ra = a, rb = b;
    Vec sa, sb;
    bool ma = false, mb = false;
    if (!rotation(ra, sa, ma) || !rotation(rb, sb, mb) || ma != mb)
        return {{a.r[0] + (b.r[0] - a.r[0]) * t, a.r[1] + (b.r[1] - a.r[1]) * t, a.r[2] + (b.r[2] - a.r[2]) * t}};
    Rows out = toRows(slerp(toQuat(ra), toQuat(rb), t));
    const Vec size = (sa + (sb - sa) * t) * (ma ? -1.0f : 1.0f);
    out.r[0] = out.r[0] * size.x;
    out.r[1] = out.r[1] * size.y;
    out.r[2] = out.r[2] * size.z;
    return out;
}

struct Object
{
    uint32_t tso = 0;
    bool posed = false, drawn = false; // drawn: TSORender had it since the last poseForGame
    uint32_t frame = 0;       // the key frame the game's pose stands at
    std::vector<uint8_t> cut; // per key frame: the step to the next (the last: to the first) is a jump, not a movement
};
std::unordered_map<uint32_t, Object> g_objects; // by skinned instance
std::vector<uint8_t> g_held;                    // the game's pose while the drawn one is in its place

// A step far longer than the animation's others is an object put somewhere else (a circuit's end): not drawn between.
void findCuts(Object &o, uint32_t data, uint32_t nodes, uint32_t frames)
{
    std::vector<float> steps(frames), sorted;
    float turn = 0.0f;
    for (uint32_t k = 0; k < frames; ++k)
        steps[k] = maxStep(data, nodes, k, (k + 1u) % frames, turn);
    sorted.assign(steps.begin(), steps.end() - 1);
    std::sort(sorted.begin(), sorted.end());
    const float usual = sorted.empty() ? 0.0f : sorted[sorted.size() * 95u / 100u];
    o.cut.resize(frames);
    for (uint32_t k = 0; k < frames; ++k)
        o.cut[k] = steps[k] > std::max(400.0f, 4.0f * usual);
}

template <typename F>
void eachPart(uint32_t output, uint32_t nodes, F &&part)
{
    const uint32_t places = mem<uint32_t>(output + 8u), matrices = mem<uint32_t>(output + 0xcu);
    for (uint32_t i = 0; i < nodes; ++i)
    {
        part(mem<uint32_t>(places + 4u * i), 12u);
        part(mem<uint32_t>(matrices + 4u * i), 36u);
    }
}

// The pose of an instance `at` key frames in (looping: `wraps`), standing at the instance's drawn place and matrix.
void poseBetween(Object &o, uint32_t ref, float at, bool wraps)
{
    const uint32_t anim = mem<uint32_t>(mem<uint32_t>(ref + 0x38u)), output = mem<uint32_t>(ref + 0x3cu);
    const uint32_t nodes = mem<uint32_t>(anim), frames = mem<uint32_t>(anim + 4u), data = mem<uint32_t>(anim + 0x10u);
    if (wraps)
        at -= std::floor(at / static_cast<float>(frames)) * static_cast<float>(frames);
    at = std::clamp(at, 0.0f, static_cast<float>(wraps ? frames : frames - 1u));
    const uint32_t a = std::min(static_cast<uint32_t>(at), frames - 1u);
    float t = std::min(at - static_cast<float>(a), 1.0f);
    const uint32_t next = a + 1u < frames ? a + 1u : wraps ? 0u : a;
    uint32_t from = a, b = next;
    if (o.cut[a] != 0)
    {
        // the original shows the first frame for the whole of the loop's closing step, and the earlier one elsewhere
        if (next == 0u)
            from = 0u;
        b = from;
        t = 0.0f;
    }
    const bool before = b != from && (a != 0u || wraps) && o.cut[a != 0u ? a - 1u : frames - 1u] == 0;
    const bool after = b != from && (next + 1u < frames || wraps) && o.cut[next] == 0;
    const uint32_t p = a != 0u ? a - 1u : frames - 1u, n = next + 1u < frames ? next + 1u : 0u;
    const Rows object{{load(ref), load(ref + 0xcu), load(ref + 0x18u)}};
    const Vec place = load(ref + 0x24u);
    const auto turned = [&](Vec v) { return object.r[0] * v.x + object.r[1] * v.y + object.r[2] * v.z; };
    const uint32_t places = mem<uint32_t>(output + 8u), matrices = mem<uint32_t>(output + 0xcu);
    mem<uint32_t>(output + 4u) = nodes;
    for (uint32_t i = 0; i < nodes; ++i)
    {
        const auto node = [&](uint32_t frame) { return data + (frame * nodes + i) * kNodeBytes; };
        const auto rows = [&](uint32_t frame) { return Rows{{load(node(frame)), load(node(frame) + 0xcu), load(node(frame) + 0x18u)}}; };
        Rows bone = rows(from);
        Vec at0 = load(node(from) + 0x24u);
        if (t > 0.0f)
        {
            if (std::memcmp(guest_host(node(from)), guest_host(node(b)), 36) != 0)
                bone = between(bone, rows(b), t);
            // the cubic through this frame and the next whose slopes are the neighbours' (Catmull-Rom)
            const Vec at1 = load(node(b) + 0x24u), step = at1 - at0;
            const Vec m0 = before ? (at1 - load(node(p) + 0x24u)) * 0.5f : step, m1 = after ? (load(node(n) + 0x24u) - at0) * 0.5f : step;
            const float t2 = t * t, t3 = t2 * t;
            at0 = at0 + step * (3.0f * t2 - 2.0f * t3) + m0 * (t3 - 2.0f * t2 + t) + m1 * (t3 - t2);
        }
        const uint32_t out = mem<uint32_t>(matrices + 4u * i);
        for (uint32_t k = 0; k < 3; ++k)
            store(out + 12u * k, turned(bone.r[k]));
        store(mem<uint32_t>(places + 4u * i), turned(at0) + place);
    }
}

// The object's matrix (fixed point 4.12) into its instance.
void matrixFrom(uint32_t tso, uint32_t ref)
{
    for (uint32_t k = 0; k < 9; ++k)
        mem<float>(ref + 4u * k) = static_cast<float>(mem<int16_t>(tso + 0x24u + 2u * k)) / 4096.0f;
}

// The original's pose: key frame `key` at the instance's place and matrix. The control's own frame is the sounds'.
void wholePose(uint32_t ref, uint32_t key)
{
    const uint32_t control = mem<uint32_t>(ref + 0x38u), sounds = mem<uint32_t>(control + 0x18u);
    mem<uint32_t>(control + 0x18u) = key;
    MxAnim_OutputFlatFrame(ptr32<sAnimOutput>(mem<uint32_t>(ref + 0x3cu)), ptr32<sMxAnimCtrl>(control), 0, ptr32<_sVec3>(ref + 0x24u), ptr32<_sMat33>(ref));
    mem<uint32_t>(control + 0x18u) = sounds;
}

uint32_t wholeFrame(uint32_t ref)
{
    const float at = f32(ref + 0x30u);
    return at > 0.0f ? static_cast<uint32_t>(at) : 0u;
}

void traceBone(uint32_t ref, float at); // below

} // namespace

bool enhanced()
{
    static const bool on = [] {
        if (const char *v = std::getenv("RC_SCENERY_ANIM"); v && *v)
            return std::strcmp(v, "original") != 0;
        return !comparedWithOriginal();
    }();
    return on;
}

bool smooth()
{
    static const bool between = [] {
        const char *v = std::getenv("RC_SCENERY_ANIM");
        return !v || std::strcmp(v, "steps") != 0;
    }();
    return between && enhanced() && realtime() && settings::smoothMotion();
}

void forget() { g_objects.clear(); }

// How far the picture's presentation time (presenttime, what the cars are drawn at) is from the pass's game time, in ms.
static float aheadMs(uint32_t now)
{
    if (!presenttime::active() || mem<int32_t>(sym::mainVarG + 8u) == 1) // DO_FRONT_END: its loop has no such time
        return 0.0f;
    const double ahead = presenttime::ms() - static_cast<double>(static_cast<int32_t>(now));
    return std::abs(ahead) <= presenttime::kSnapMs ? static_cast<float>(ahead) : 0.0f;
}

void boned(uint32_t tso, uint32_t ref, uint32_t now, bool inView)
{
    const uint32_t control = mem<uint32_t>(ref + 0x38u), output = mem<uint32_t>(ref + 0x3cu), anim = mem<uint32_t>(control);
    const uint32_t nodes = mem<uint32_t>(anim), frames = mem<uint32_t>(anim + 4u);
    const float at = f32(ref + 0x30u);
    const uint32_t frame = wholeFrame(ref);
    Object &o = g_objects[ref];
    if (o.cut.size() != frames)
        findCuts(o, mem<uint32_t>(anim + 0x10u), nodes, frames);
    o.tso = tso;
    o.drawn = true;
    if (inView)
    {
        mem<uint32_t>(control + 0x18u) = frame; // TSOPlaySfxBoned times the sounds by it: only in view, as the original
        const bool between = smooth(), other = between || !o.posed || o.frame != frame;
        if (other)
        {
            g_held.clear();
            eachPart(output, nodes, [](uint32_t address, uint32_t bytes) {
                const uint8_t *part = static_cast<const uint8_t *>(guest_host(address));
                g_held.insert(g_held.end(), part, part + bytes);
            });
            matrixFrom(tso, ref);
            if (between)
            {
                const uint32_t bits = mem<uint32_t>(ref + 0x40u);
                float drawnAt = at;
                if ((bits & 0x40u) != 0)
                    drawnAt += ((bits & 0x10u) != 0 ? -aheadMs(now) : aheadMs(now)) / f32(control + 0x10u);
                poseBetween(o, ref, drawnAt, (bits & 0xcu) == 4u);
            }
            else
                wholePose(ref, frame);
        }
        traceBone(ref, at);
        guest_call(sym::SkinAnimRdr, ref, now);
        if (other)
        {
            size_t from = 0;
            eachPart(output, nodes, [&](uint32_t address, uint32_t bytes) {
                std::memcpy(guest_host(address), g_held.data() + from, bytes);
                from += bytes;
            });
        }
    }
    mem<uint32_t>(control + 4u) = now;
}

void moved(uint32_t tso, uint32_t ref, uint32_t now)
{
    const uint32_t control = mem<uint32_t>(ref + 0x38u), anim = mem<uint32_t>(control), frames = mem<uint32_t>(anim + 4u);
    Object &o = g_objects[ref];
    if (o.cut.size() != frames)
        findCuts(o, mem<uint32_t>(anim + 0x10u), mem<uint32_t>(anim), frames);
    o.tso = tso;
    o.drawn = true;
    mem<uint32_t>(control + 4u) = now;
}

void poseForGame()
{
    if (!frametick::logicPass())
        return;
    for (auto &[ref, o] : g_objects)
    {
        if (!o.drawn)
            continue;
        o.drawn = false;
        const uint32_t frame = wholeFrame(ref);
        if (o.posed && o.frame == frame)
            continue;
        for (uint32_t k = 0; k < 3; ++k)
            mem<float>(ref + 0x24u + 4u * k) = static_cast<float>(mem<int32_t>(o.tso + 0x10u + 4u * k)) / 256.0f;
        matrixFrom(o.tso, ref);
        wholePose(ref, frame);
        o.posed = true;
        o.frame = frame;
    }
}

float vertexFrame(uint32_t shape, uint32_t frameLength, uint32_t now, float frame)
{
    const uint32_t bits = mem<uint32_t>(shape + 0x7cu);
    float at = frame;
    if (smooth() && (bits & 0x40u) != 0 && frame >= 0.0f)
    {
        const float ahead = aheadMs(now) / static_cast<float>(std::max(frameLength, 1u));
        const float last = static_cast<float>(mem<uint32_t>(shape + 0x74u)) - 2.0f;
        at = std::clamp(frame + ((bits & 0x10u) != 0 ? -ahead : ahead), 0.0f, std::max(last - 0.001f, 0.0f));
    }
    if (vfxpace::tracing("vertexanim")) // RC_VFX_TRACE=vertexanim (a test aid): each object's time, as drawn and the game's
        vfxpace::trace("vertexanim", shape, at, frame, static_cast<float>(frameLength), 0.0f);
    return at;
}

namespace {
// RC_VFX_TRACE=boned (a test aid): each drawn boned object's last bone and time.
void traceBone(uint32_t ref, float at)
{
    if (!vfxpace::tracing("boned"))
        return;
    const uint32_t output = mem<uint32_t>(ref + 0x3cu), bone = mem<uint32_t>(mem<uint32_t>(output + 8u) + 4u * (mem<uint32_t>(output + 4u) - 1u));
    const uint32_t matrix = mem<uint32_t>(mem<uint32_t>(output + 0xcu) + 4u * (mem<uint32_t>(output + 4u) - 1u));
    vfxpace::trace("boned", ref, f32(bone), f32(bone + 8u), at, f32(bone + 4u));
    vfxpace::trace("bonedturn", ref, f32(matrix), f32(matrix + 4u), f32(matrix + 8u), f32(matrix + 0xcu));
}
} // namespace

void list(uint32_t header)
{
    static const bool on = std::getenv("RC_SCENERY_LIST") != nullptr;
    static uint32_t last = 0, lastCount = 0;
    if (!on)
        return;
    const uint32_t count = mem<uint32_t>(header);
    if (header == last && count == lastCount)
        return;
    last = header;
    lastCount = count;
    std::printf("[scenery-list] level objects %u\n", count);
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t tso = header + 4u + i * kTsoStride, ref = mem<uint32_t>(tso + 0xcu);
        const uint32_t flags = mem<uint16_t>(tso + 0x22u);
        if (ref == 0)
            continue;
        if ((flags & 0x40u) != 0)
        {
            const uint32_t shape = mem<uint32_t>(ref), frames = mem<uint32_t>(shape + 0x74u), points = mem<uint8_t>(shape + 0x5du) * 3u;
            const auto point = [&](uint32_t key, float frac, uint32_t k, float (&out)[3]) {
                const uint32_t vertex = mem<uint32_t>(mem<uint32_t>(mem<uint32_t>(shape + 0x80u) + key * 4u) + k * 4u);
                const uint32_t delta = mem<uint32_t>(vertex + 4u), base = mem<uint32_t>(vertex);
                const float scale = static_cast<float>(key - mem<uint32_t>(vertex + 8u) + 1u);
                for (uint32_t c = 0; c < 3; ++c)
                    out[c] = f32(base + 4u * c) + f32(delta + 4u * c) * frac * scale;
            };
            const auto gap = [&](uint32_t ka, float fa, uint32_t kb, float fb) {
                float most = 0.0f;
                for (uint32_t k = 0; k < points; ++k)
                {
                    float a[3], b[3];
                    point(ka, fa, k, a);
                    point(kb, fb, k, b);
                    most = std::max(most, std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]));
                }
                return most;
            };
            float step = 0.0f;
            for (uint32_t k = 0; k + 2u < frames; ++k)
                step = std::max(step, gap(k, 0.0f, k, 1.0f));
            std::printf("[scenery-list] %u tag %08x flags %04x vertex frames %u length %u ms bits %03x points %u step %.2f wrap %.2f\n", i,
                        mem<uint32_t>(tso), flags, frames, mem<uint32_t>(ref + 0xcu), mem<uint32_t>(shape + 0x7cu), points, step,
                        frames > 2u ? gap(frames - 2u, 0.0f, 0u, -2.0f) : 0.0f);
        }
        else if ((flags & 0x80u) != 0)
        {
            const uint32_t ctrl = mem<uint32_t>(ref + 0x38u), anim = mem<uint32_t>(ctrl);
            const uint32_t nodes = mem<uint32_t>(anim), frames = mem<uint32_t>(anim + 4u), data = mem<uint32_t>(anim + 0x10u);
            std::vector<float> steps;
            float turn = 0.0f, most = 0.0f, mostTurn = 0.0f, loopTurn = 0.0f;
            for (uint32_t k = 0; k + 1u < frames; ++k)
            {
                steps.push_back(maxStep(data, nodes, k, k + 1u, turn));
                most = std::max(most, steps.back());
                mostTurn = std::max(mostTurn, turn);
            }
            std::sort(steps.begin(), steps.end());
            const float loop = frames > 1u ? maxStep(data, nodes, frames - 1u, 0u, loopTurn) : 0.0f;
            std::printf("[scenery-list] %u tag %08x flags %04x boned frames %u length %.2f ms bits %03x nodes %u step median %.2f 95%% %.2f max %.2f turn %.1f; "
                        "loop step %.2f turn %.1f\n",
                        i, mem<uint32_t>(tso), flags, frames, f32(ctrl + 0x10u), mem<uint32_t>(ref + 0x40u), nodes,
                        steps.empty() ? 0.0f : steps[steps.size() / 2u], steps.empty() ? 0.0f : steps[steps.size() * 95u / 100u], most, mostTurn, loop, loopTurn);
        }
        else if ((flags & 0x200u) != 0)
            std::printf("[scenery-list] %u tag %08x flags %04x water\n", i, mem<uint32_t>(tso), flags);
    }
    const uint32_t data = mem<uint32_t>(sym::animVarG);
    static const char *const names[4] = {"linear", "spin", "swing", "bezier"};
    static const uint32_t strides[4] = {0x64u, 0x50u, 0x5cu, 0x50u};
    uint32_t entry = data + 8u;
    for (uint32_t g = 0; data != 0 && g < 4; ++g)
        for (int32_t n = mem<int16_t>(data + 2u * g); n > 0; --n, entry += strides[g])
        {
            const uint32_t tso = mem<uint32_t>(entry);
            std::printf("[scenery-list] move %s object %u tag %08x flags %04x type %d frames %u entry flags %04x radius %.0f\n", names[g],
                        (tso - header - 4u) / kTsoStride, mem<uint32_t>(tso), mem<uint16_t>(tso + 0x22u), mem<int16_t>(entry + 0xau),
                        mem<uint16_t>(entry + 4u), mem<uint16_t>(entry + 8u), f32(entry + 0x3cu));
        }
    std::fflush(stdout);
}

} // namespace rc::sceneryanim
