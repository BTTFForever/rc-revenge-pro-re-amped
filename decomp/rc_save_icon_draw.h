#pragma once
// Decoding and drawing a PS2 memory card icon (.ico: a textured, animated model) on the CPU, and writing PNG and
// Windows .ico files. No dependencies, so a test tool can use it as the game does (rc_save_icon.cpp).
//
// The format (as documented by the PS2 homebrew tools): a header (0x00010000, shape count, texture type, 1.0f,
// vertex count); per vertex one int16 x,y,z,w per shape, a normal (4 x int16), u,v (2 x int16, 4096 = 1.0) and a
// colour (4 bytes); every three vertices make a triangle. Then the animation (skipped: shape 0 is drawn) and a 128x128
// texture of 16-bit colours (r, g, b in 5 bits from the low end), run-length compressed when bit 3 of the type is set.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace rc::saveIcon::draw {

struct Vertex
{
    float x, y, z, u, v;
    uint8_t rgba[4];
};

struct Model
{
    std::vector<Vertex> vertices; // shape 0, three to a triangle
    std::vector<uint8_t> texture; // 128 x 128 RGBA
};

inline uint32_t u32(const std::vector<uint8_t> &b, std::size_t at)
{
    uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}
inline uint16_t u16(const std::vector<uint8_t> &b, std::size_t at) { return static_cast<uint16_t>(b[at] | b[at + 1] << 8); }
inline int16_t s16(const std::vector<uint8_t> &b, std::size_t at) { return static_cast<int16_t>(u16(b, at)); }

// False for anything that is not a well-formed icon.
inline bool decode(const std::vector<uint8_t> &b, Model &m, uint32_t shape = 0)
{
    if (b.size() < 20 || u32(b, 0) != 0x00010000u)
        return false;
    const uint32_t shapes = u32(b, 4), type = u32(b, 8), count = u32(b, 16);
    if (shapes == 0 || shapes > 16 || shape >= shapes || count == 0 || count % 3 != 0 || count > 20000)
        return false;
    const std::size_t stride = shapes * 8 + 8 + 4 + 4;
    std::size_t at = 20;
    if (at + count * stride > b.size())
        return false;
    m.vertices.resize(count);
    for (uint32_t i = 0; i < count; ++i, at += stride)
    {
        Vertex &v = m.vertices[i];
        v.x = s16(b, at + shape * 8) / 4096.0f;
        v.y = s16(b, at + shape * 8 + 2) / 4096.0f;
        v.z = s16(b, at + shape * 8 + 4) / 4096.0f;
        const std::size_t uv = at + shapes * 8 + 8;
        v.u = s16(b, uv) / 4096.0f;
        v.v = s16(b, uv + 2) / 4096.0f;
        std::memcpy(v.rgba, b.data() + uv + 4, 4);
    }
    // The animation: a header (id, frame length, speed, offset, frame count), then per frame a shape and a key count,
    // then the keys (time and weight, two floats each).
    if (at + 20 > b.size())
        return false;
    const uint32_t frames = u32(b, at + 16);
    at += 20;
    for (uint32_t f = 0; f < frames; ++f)
    {
        if (at + 8 > b.size())
            return false;
        at += 8 + static_cast<std::size_t>(u32(b, at + 4)) * 8;
    }
    std::vector<uint16_t> pixels;
    pixels.reserve(128 * 128);
    if (type & 8)
    {
        if (at + 4 > b.size())
            return false;
        const std::size_t end = std::min(b.size(), at + 4 + u32(b, at));
        at += 4;
        while (at + 2 <= end && pixels.size() < 128 * 128)
        {
            const uint16_t code = u16(b, at);
            at += 2;
            if (code & 0x8000)
            {
                const uint32_t n = 0x8000u - (code ^ 0x8000u);
                for (uint32_t i = 0; i < n && at + 2 <= end; ++i, at += 2)
                    pixels.push_back(u16(b, at));
            }
            else
            {
                if (at + 2 > end)
                    break;
                const uint16_t c = u16(b, at);
                at += 2;
                pixels.insert(pixels.end(), code, c);
            }
        }
    }
    else
        for (; at + 2 <= b.size() && pixels.size() < 128 * 128; at += 2)
            pixels.push_back(u16(b, at));
    pixels.resize(128 * 128, 0);
    m.texture.resize(128 * 128 * 4);
    for (std::size_t i = 0; i < pixels.size(); ++i)
    {
        const uint16_t c = pixels[i];
        m.texture[i * 4 + 0] = static_cast<uint8_t>((c & 31) * 255 / 31);
        m.texture[i * 4 + 1] = static_cast<uint8_t>((c >> 5 & 31) * 255 / 31);
        m.texture[i * 4 + 2] = static_cast<uint8_t>((c >> 10 & 31) * 255 / 31);
        m.texture[i * 4 + 3] = 255;
    }
    return true;
}

struct View
{
    float yaw = 0.0f, pitch = 0.0f; // degrees
    bool flipY = true;              // the PS2's y points down
    float margin = 0.06f;           // of the picture, each side
};

// Draws the model into a size x size RGBA picture (transparent around it), 4x4 supersampled.
inline std::vector<uint8_t> render(const Model &m, int size, const View &view)
{
    const int ss = 4, n = size * ss;
    const float cy = std::cos(view.yaw * 3.14159265f / 180.0f), sy = std::sin(view.yaw * 3.14159265f / 180.0f);
    const float cp = std::cos(view.pitch * 3.14159265f / 180.0f), sp = std::sin(view.pitch * 3.14159265f / 180.0f);
    std::vector<std::array<float, 3>> p(m.vertices.size());
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (std::size_t i = 0; i < p.size(); ++i)
    {
        const Vertex &v = m.vertices[i];
        const float y0 = view.flipY ? -v.y : v.y;
        const float x1 = v.x * cy + v.z * sy, z1 = -v.x * sy + v.z * cy;
        const float y2 = y0 * cp - z1 * sp, z2 = y0 * sp + z1 * cp;
        p[i] = {x1, y2, z2};
        minX = std::min(minX, x1), maxX = std::max(maxX, x1), minY = std::min(minY, y2), maxY = std::max(maxY, y2);
    }
    const float span = std::max(maxX - minX, maxY - minY);
    if (span <= 0.0f)
        return std::vector<uint8_t>(static_cast<std::size_t>(size) * size * 4, 0);
    const float scale = n * (1.0f - 2.0f * view.margin) / span;
    const float ox = n * 0.5f - (minX + maxX) * 0.5f * scale, oy = n * 0.5f + (minY + maxY) * 0.5f * scale;
    for (auto &q : p)
        q = {ox + q[0] * scale, oy - q[1] * scale, q[2]};
    std::vector<float> color(static_cast<std::size_t>(n) * n * 4, 0.0f), depth(static_cast<std::size_t>(n) * n, -1e30f);
    for (std::size_t t = 0; t + 2 < p.size(); t += 3)
    {
        const auto &a = p[t], &b = p[t + 1], &c = p[t + 2];
        const float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        if (std::fabs(area) < 1e-6f)
            continue;
        const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a[0], b[0], c[0]}))));
        const int x1 = std::min(n - 1, static_cast<int>(std::ceil(std::max({a[0], b[0], c[0]}))));
        const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a[1], b[1], c[1]}))));
        const int y1 = std::min(n - 1, static_cast<int>(std::ceil(std::max({a[1], b[1], c[1]}))));
        const Vertex &va = m.vertices[t], &vb = m.vertices[t + 1], &vc = m.vertices[t + 2];
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                const float px = x + 0.5f, py = y + 0.5f;
                const float w0 = ((b[0] - px) * (c[1] - py) - (b[1] - py) * (c[0] - px)) / area;
                const float w1 = ((c[0] - px) * (a[1] - py) - (c[1] - py) * (a[0] - px)) / area;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f)
                    continue;
                const float z = w0 * a[2] + w1 * b[2] + w2 * c[2];
                const std::size_t i = static_cast<std::size_t>(y) * n + x;
                if (z <= depth[i])
                    continue;
                depth[i] = z;
                const float u = w0 * va.u + w1 * vb.u + w2 * vc.u, v = w0 * va.v + w1 * vb.v + w2 * vc.v;
                const int tx = std::clamp(static_cast<int>(u * 128.0f), 0, 127), ty = std::clamp(static_cast<int>(v * 128.0f), 0, 127);
                const uint8_t *texel = &m.texture[(static_cast<std::size_t>(ty) * 128 + tx) * 4];
                for (int k = 0; k < 3; ++k)
                {
                    const float shade = (w0 * va.rgba[k] + w1 * vb.rgba[k] + w2 * vc.rgba[k]) / 128.0f;
                    color[i * 4 + k] = std::min(255.0f, texel[k] * std::max(shade, 0.0f));
                }
                color[i * 4 + 3] = 255.0f;
            }
    }
    std::vector<uint8_t> out(static_cast<std::size_t>(size) * size * 4);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x)
        {
            float sum[4] = {};
            for (int j = 0; j < ss; ++j)
                for (int k = 0; k < ss; ++k)
                {
                    const float *c = &color[((static_cast<std::size_t>(y) * ss + j) * n + x * ss + k) * 4];
                    for (int q = 0; q < 3; ++q)
                        sum[q] += c[q] * c[3] / 255.0f;
                    sum[3] += c[3];
                }
            uint8_t *o = &out[(static_cast<std::size_t>(y) * size + x) * 4];
            o[3] = static_cast<uint8_t>(sum[3] / (ss * ss) + 0.5f);
            for (int q = 0; q < 3; ++q)
                o[q] = sum[3] > 0.0f ? static_cast<uint8_t>(std::min(255.0f, sum[q] * 255.0f / sum[3] + 0.5f)) : 0;
        }
    return out;
}

// A minimal PNG (stored deflate blocks, no compression): enough for icons.
inline std::vector<uint8_t> png(const std::vector<uint8_t> &rgba, int w, int h)
{
    static const auto crcTable = []
    {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
    const auto be = [](std::vector<uint8_t> &v, uint32_t x) { v.insert(v.end(), {uint8_t(x >> 24), uint8_t(x >> 16), uint8_t(x >> 8), uint8_t(x)}); };
    const auto chunk = [&](const char *type, const std::vector<uint8_t> &data)
    {
        be(out, static_cast<uint32_t>(data.size()));
        const std::size_t start = out.size();
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), data.begin(), data.end());
        uint32_t c = 0xffffffffu;
        for (std::size_t i = start; i < out.size(); ++i)
            c = crcTable[(c ^ out[i]) & 0xff] ^ (c >> 8);
        be(out, c ^ 0xffffffffu);
    };
    std::vector<uint8_t> ihdr;
    be(ihdr, static_cast<uint32_t>(w));
    be(ihdr, static_cast<uint32_t>(h));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk("IHDR", ihdr);
    std::vector<uint8_t> raw;
    for (int y = 0; y < h; ++y)
    {
        raw.push_back(0);
        raw.insert(raw.end(), rgba.begin() + static_cast<std::size_t>(y) * w * 4, rgba.begin() + static_cast<std::size_t>(y + 1) * w * 4);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t x : raw)
        a = (a + x) % 65521u, b = (b + a) % 65521u;
    for (std::size_t at = 0; at < raw.size() || at == 0;)
    {
        const std::size_t len = std::min<std::size_t>(65535, raw.size() - at);
        z.push_back(at + len >= raw.size() ? 1 : 0);
        z.insert(z.end(), {uint8_t(len), uint8_t(len >> 8), uint8_t(~len), uint8_t(~len >> 8)});
        z.insert(z.end(), raw.begin() + at, raw.begin() + at + len);
        at += len;
        if (len == 0)
            break;
    }
    be(z, (b << 16) | a);
    chunk("IDAT", z);
    chunk("IEND", {});
    return out;
}

// A Windows .ico holding PNG pictures (Vista and later read these).
inline std::vector<uint8_t> ico(const std::vector<std::pair<int, std::vector<uint8_t>>> &pngs)
{
    std::vector<uint8_t> out = {0, 0, 1, 0, uint8_t(pngs.size()), 0};
    const auto le32 = [&](uint32_t x) { out.insert(out.end(), {uint8_t(x), uint8_t(x >> 8), uint8_t(x >> 16), uint8_t(x >> 24)}); };
    uint32_t offset = static_cast<uint32_t>(6 + 16 * pngs.size());
    for (const auto &[size, data] : pngs)
    {
        out.insert(out.end(), {uint8_t(size >= 256 ? 0 : size), uint8_t(size >= 256 ? 0 : size), 0, 0, 1, 0, 32, 0});
        le32(static_cast<uint32_t>(data.size()));
        le32(offset);
        offset += static_cast<uint32_t>(data.size());
    }
    for (const auto &[size, data] : pngs)
        out.insert(out.end(), data.begin(), data.end());
    return out;
}

} // namespace rc::saveIcon::draw
