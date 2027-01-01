// A third and a fourth paint for every car and boat (rc_paints.h).
#include "rc_paints.h"

#include "rc_draw3d.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

namespace rc {
void MemBlockFree(ptr32<memHandle> pHandle);                  // mem.cpp
bool_ MemBlockAllocLo(ptr32<memHandle> pHandle, uint32 size); // mem.cpp
uint64_t gsTex0(const _sGfxTexture *tex);                     // rdr.cpp
} // namespace rc

namespace rc::paints {

namespace {

// One colour of a car turned into another: the palette's entries whose hue is within width of from (any hue with width 180),
// with a saturation and a value (0 to 100) in the ranges, get the hue to and these factors. What no change takes stays.
struct Change
{
    int16_t from, width, to;
    float sat = 1.0f, val = 1.0f, addSat = 0.0f;
    int16_t satMin = 35, satMax = 100, valMin = 0, valMax = 100;
};
struct Paint
{
    bool alt;       // made from the disc's second paint, not its first
    uint32_t light; // what it looks like, for the light bar and the map (rrggbb, bright)
    Change change[4];
};
// White and light grey parts given a colour.
constexpr Change white(int to, float sat, float val = 1.0f, int valMin = 55) { return {0, 180, static_cast<int16_t>(to), 0.0f, val, sat, 0, 8, static_cast<int16_t>(valMin), 100}; }

// By car (Badd RC first): the third and the fourth paint. Chosen on the textures of the cars and boats, away from the disc's two,
// from the source whose body is the easier to tell from its lamps, faces and wood.
constexpr Paint kPaint[19][2] = {
    // Badd RC: night blue; dark green (the flames stay)
    {{true, 0x1840ff, {{350, 20, 222, 1.1f, 1.9f, 0, 20, 100, 0, 42}}}, {true, 0x10b030, {{350, 20, 130, 1.0f, 1.4f, 0, 20, 100, 0, 42}}}},
    // Skull Duggery: poison green; red
    {{false, 0x50ff40, {{0, 180, 110, 1.0f, 0.95f, 0.38f, 4, 75}}}, {false, 0xff3020, {{0, 180, 4, 1.0f, 0.95f, 0.48f, 4, 75}}}},
    // Sarge: yellow; light blue
    {{false, 0xffc818, {white(46, 0.78f)}}, {false, 0x40a0ff, {white(208, 0.55f)}}},
    // RC Action: red, blue wing, yellow nose; violet, teal wing, white nose
    {{true, 0xff2010, {{213, 20, 2}, {285, 25, 225, 1.3f, 1.3f}, {34, 14, 52, 1.0f, 1.0f, 0, 70}}},
     {true, 0xa030ff, {{213, 20, 278}, {285, 25, 176, 1.4f, 1.3f}, {34, 14, 52, 0.1f, 1.0f, 0, 70}}}},
    // Phat Trucker: blue; green
    {{false, 0x1858ff, {{0, 14, 216, 0.9f}}}, {false, 0x20d030, {{0, 14, 128, 0.85f, 0.75f}}}},
    // Nitrox XLi: yellow; violet
    {{true, 0xffd010, {{190, 30, 48, 1.3f, 2.9f, 0, 20}, {352, 12, 352, 0.1f, 0.7f, 0, 30, 70}}},
     {true, 0x9030ff, {{190, 30, 274, 1.1f, 2.6f, 0, 20}, {352, 12, 352, 0.1f, 1.6f, 0, 30, 70}}}},
    // Jungle Ranger: navy blue; rust red
    {{false, 0x2868ff, {{118, 35, 214, 2.0f, 1.7f, 0, 15}}}, {false, 0xff3818, {{118, 35, 8, 2.2f, 1.9f, 0, 15}}}},
    // Griffin: royal blue; violet
    {{true, 0x2848e0, {{120, 25, 224, 0.85f, 2.4f, 0, 35}}}, {true, 0xa040e0, {{120, 25, 286, 0.7f, 2.8f, 0, 35}}}},
    // F1: green; yellow
    {{false, 0x18d038, {{233, 14, 132, 1.0f, 0.95f, 0, 45}}}, {false, 0xffd818, {{233, 14, 50, 1.0f, 1.6f, 0, 45}}}},
    // Dark Avenger: midnight blue; bottle green
    {{true, 0x1848d0, {{312, 20, 216, 0.95f, 1.7f, 0, 30}, {262, 20, 190, 1.0f, 1.2f}}}, {true, 0x10a860, {{312, 20, 152, 0.95f, 1.4f, 0, 30}, {262, 20, 90, 1.0f, 1.0f}}}},
    // Concept 3000: sky blue, navy stripes; pink, violet stripes
    {{false, 0x38a0ff, {{33, 20, 226, 1.0f, 0.8f, 0, 70}, {0, 10, 226, 1.0f, 0.7f, 0, 70}, white(203, 0.5f, 1.0f, 80)}},
     {false, 0xff50a0, {{33, 20, 280, 1.0f, 0.8f, 0, 70}, {0, 10, 280, 1.0f, 0.7f, 0, 70}, white(334, 0.45f, 1.0f, 80)}}},
    // Canary XL: green; pink
    {{true, 0x20d858, {{240, 16, 138, 1.25f, 0.9f}}}, {true, 0xff40a0, {{240, 16, 326, 1.1f, 1.1f}}}},
    // Big Momma: green; light blue
    {{false, 0x18c830, {{258, 16, 130, 1.0f, 0.85f}}}, {false, 0x18b0ff, {{258, 16, 197, 0.95f, 1.1f}}}},
    // Yella: blue; lime green
    {{false, 0x2870ff, {{49, 10, 214, 0.95f, 1.0f, 0, 45}}}, {false, 0x70e020, {{49, 10, 98, 0.95f, 0.95f, 0, 45}}}},
    // UFO: purple; gold
    {{false, 0xb040ff, {{180, 30, 282, 3.0f, 1.1f, 0, 8, 60}}}, {false, 0xffc030, {{180, 30, 44, 3.8f, 1.3f, 0, 8, 60}}}},
    // The Corporal: red camouflage; violet camouflage
    {{true, 0xff3828, {{205, 30, 2, 2.6f, 1.0f, 0.1f, 5, 60}}}, {true, 0x9048ff, {{205, 30, 270, 2.1f, 1.0f, 0.1f, 5, 60}}}},
    // Big Rock: red; blue
    {{false, 0xff2020, {{59, 10, 0, 1.05f, 0.95f, 0, 45}}}, {false, 0x2078ff, {{59, 10, 212, 1.05f, 1.0f, 0, 45}}}},
    // Lunar Loader: mint, green tanks; rose, red tanks
    {{false, 0x30e090, {{30, 14, 146, 1.0f, 0.85f, 0, 60}, {232, 25, 150, 1.5f, 1.0f, 0.1f, 6, 40, 75}, white(150, 0.45f, 1.0f, 80)}}, {false, 0xff3050, {{30, 14, 352, 1.0f, 0.95f, 0, 60}, {232, 25, 350, 1.5f, 1.0f, 0.1f, 6, 40, 75}, white(350, 0.42f, 1.0f, 80)}}},
    // Zany Zoomer: blue, yellow flash; purple, lime flash
    {{false, 0x3078ff, {{47, 12, 212, 1.0f, 1.0f, 0, 45, 100, 62}, {0, 12, 50}}}, {false, 0xa040ff, {{47, 12, 280, 1.0f, 0.95f, 0, 45, 100, 62}, {0, 12, 96}}}},
};

std::map<int32_t, std::vector<uint32_t>> g_palettes;                       // the disc's, by clutVramAddr
std::map<std::tuple<int32_t, int, int>, int32_t> g_made;                    // (palette, car, paint): ours in texture memory, until the load of another level
std::map<std::tuple<uint32_t, int>, memHandle> g_copies;                    // (model, paint): the copy, until the race ends

int carOf(const _sObjectDef &def)
{
    const int type = static_cast<int>(def.type);
    return type > OBJECT_TYPE_ROCKETCAR ? type - OBJECT_TYPE_ROCKETCAR : type;
}
const Paint *paintOf(int car, int paint) { return car >= 1 && car <= 19 && paint >= 2 && paint < kPaints ? &kPaint[car - 1][paint - 2] : nullptr; }

uint32_t repaint(uint32_t colour, const Paint &paint)
{
    const float r = static_cast<float>(colour & 255u) / 255.0f, g = static_cast<float>((colour >> 8) & 255u) / 255.0f, b = static_cast<float>((colour >> 16) & 255u) / 255.0f;
    const float top = std::max({r, g, b}), span = top - std::min({r, g, b});
    const float sat = top > 0.0f ? span / top : 0.0f;
    float hue = 0.0f;
    if (span > 0.0f)
        hue = top == r ? std::fmod((g - b) / span + 6.0f, 6.0f) : top == g ? (b - r) / span + 2.0f : (r - g) / span + 4.0f;
    hue *= 60.0f;
    for (const Change &c : paint.change)
    {
        if (c.width == 0)
            break;
        const float away = std::fabs(hue - static_cast<float>(c.from)), off = std::min(away, 360.0f - away);
        if (off > static_cast<float>(c.width) || sat * 100.0f < c.satMin || sat * 100.0f > c.satMax || top * 100.0f < c.valMin || top * 100.0f > c.valMax)
            continue;
        const float s = std::clamp(sat * c.sat + c.addSat, 0.0f, 1.0f), v = std::min(top * c.val, 1.0f), h = static_cast<float>(c.to) / 60.0f;
        const auto channel = [&](float n)
        {
            const float k = std::fmod(n + h, 6.0f);
            return static_cast<uint32_t>(std::lround(255.0f * (v - v * s * std::clamp(std::min(k, 4.0f - k), 0.0f, 1.0f))));
        };
        return (colour & 0xff000000u) | channel(5.0f) | channel(3.0f) << 8 | channel(1.0f) << 16;
    }
    return colour;
}

// A texture's palette in a paint, in texture memory; the texture's own one if it cannot be.
int32_t palette(const _sGfxTexture &tex, int car, int number, const Paint &paint)
{
    const bool large = tex.fmt == 0x13;
    const auto kept = g_palettes.find(tex.clutVramAddr);
    if (kept == g_palettes.end() || (!large && tex.fmt != 0x14))
        return tex.clutVramAddr;
    const auto key = std::make_tuple(tex.clutVramAddr, car, number);
    if (const auto made = g_made.find(key); made != g_made.end())
        return made->second;
    std::vector<uint32_t> ours = kept->second;
    for (uint32_t &colour : ours)
        colour = repaint(colour, paint);
    const uint32_t size = large ? 0x400u : 0x100u, place = G(nextTexAddr);
    if (ours == kept->second || place + size > 0x400000u)
        return tex.clutVramAddr;
    GuestFrame frame(0x480);
    const ptr32<void> image = frame.local<void>(0), data = frame.local<void>(0x60);
    std::memcpy(data.get(), ours.data(), size);
    guest_call(sym::sceGsSetDefLoadImage, image, static_cast<int32_t>(place << 8) >> 16, 1, 0, 0, 0, large ? 0x10 : 8, large ? 0x10 : 2);
    guest_call(sym::FlushCache, 0);
    guest_call(sym::sceGsExecLoadImage, image, data);
    guest_call(sym::sceGsSyncPath, 0, 0);
    G(nextTexAddr) = place + size;
    return g_made[key] = static_cast<int32_t>(place >> 8);
}

// A model lies in one piece: its head, the list of its textures, the triangles, the transparent ones and the list of places that
// name a texture. The copy is that piece with its addresses moved, and after it the textures' own heads.
ptr32<_sRendObjHead> copyOf(ptr32<_sRendObjHead> head, int car, int number)
{
    const Paint &paint = *paintOf(car, number);
    const auto key = std::make_tuple(head.address, number);
    if (const auto made = g_copies.find(key); made != g_copies.end())
        return ptr32<_sRendObjHead>(made->second.address);
    const sRdrVUShape &from = head->shape;
    const uint32_t start = head.address, end = from.pTexFixList.address + from.numFixups * 4u, textures = static_cast<uint32_t>(from.numTex);
    const auto inside = [&](uint32_t address) { return address > start && address <= end; };
    if (end <= start || end - start > 0x100000u || !inside(from.pTex.address) || !inside(from.pTri.address) || (from.pAlpha && !inside(from.pAlpha.address)))
        return head;
    const uint32_t heads = (end - start + 0x3fu) & ~0x3fu;
    GuestFrame frame(0x20);
    const ptr32<memHandle> handle = frame.local<memHandle>(0);
    if ((start & 15u) != 0 || !MemBlockAllocLo(handle, heads + textures * static_cast<uint32_t>(sizeof(_sGfxTexture))))
        return head;
    const uint32_t copy = handle->address, moved = copy - start; // (blocks lie on 64 bytes, as the triangle list needs 16)
    g_copies[key] = memHandle(copy);
    std::memcpy(guest_host(copy), head.get(), end - start);
    sRdrVUShape &shape = ptr32<_sRendObjHead>(copy)->shape;
    shape.pTex.address += moved;
    shape.pTri.address += moved;
    shape.pTexFixList.address += moved;
    if (shape.pAlpha)
        shape.pAlpha.address += moved;
    std::map<uint64_t, uint64_t> names;
    for (uint32_t i = 0; i < textures; ++i)
    {
        const ptr32<_sGfxTexture> old = from.pTex[i], ours(copy + heads + i * static_cast<uint32_t>(sizeof(_sGfxTexture)));
        if (!old)
            continue;
        std::memcpy(ours.get(), old.get(), sizeof(_sGfxTexture));
        ours->clutVramAddr = palette(*old, car, number, paint);
        shape.pTex[i] = ours;
        names[gsTex0(old.get())] = gsTex0(ours.get());
    }
    for (uint32_t i = 0; i < shape.numFixups; ++i)
    {
        uint32_t &place = reinterpret_cast<uint32_t &>(shape.pTexFixList[i]);
        place += moved;
        uint64_t name;
        std::memcpy(&name, guest_host(place), 8);
        if (const auto found = names.find(name); found != names.end())
            std::memcpy(guest_host(place), &found->second, 8);
    }
    draw3d::meshChanged(shape.pTri.address);
    return ptr32<_sRendObjHead>(copy);
}

} // namespace

void remember(const _sGfxTexture &tex)
{
    std::vector<uint32_t> &kept = g_palettes[tex.clutVramAddr];
    kept.resize(tex.fmt == 0x13 ? 256 : 16);
    std::memcpy(kept.data(), tex.pClut.get(), kept.size() * 4);
}

void forget()
{
    g_palettes.clear();
    g_made.clear();
}

ptr32<_sRendObjHead> part(const _sObjectDef &def, ptr32<_sRendObjHead> first, ptr32<_sRendObjHead> second, int number)
{
    const int car = carOf(def);
    const Paint *paint = paintOf(car, number);
    if (!paint)
        return number == 0 ? first : second;
    const ptr32<_sRendObjHead> source = paint->alt ? second : first;
    return source ? copyOf(source, car, number) : second;
}

ptr32<_sRendObjHead> model(const _sObjectDef &def, int number) { return part(def, def.pRendObjHead, def.pRendObjHeadAlt, number); }

uint32_t lightOf(int car, int number)
{
    const Paint *paint = paintOf(car, number);
    return paint ? paint->light : 0u;
}

void release()
{
    GuestFrame frame(0x20);
    const ptr32<memHandle> handle = frame.local<memHandle>(0);
    for (const auto &[key, copy] : g_copies)
    {
        *handle = copy;
        MemBlockFree(handle);
    }
    g_copies.clear();
}

} // namespace rc::paints
