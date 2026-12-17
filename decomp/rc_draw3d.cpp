// The native 3D draws' writer (rc_draw3d.h).
#include "rc_draw3d.h"
#include "rc_decomp.h"

#if RC_GFX_TAGS
#include "../platform/gs_off.h"
#include "../render/gfx/draw3d_record.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace rc::draw3d {
namespace {
namespace rec = rc::rd::draw3d;

rec::Frame *g_frame = nullptr; // the frame in the making

struct Known
{
    std::shared_ptr<const rec::Mesh> mesh; // null: not a packet takeApart can take
    uint32_t used = 0;                     // the last frame that drew it
};
std::unordered_map<uint32_t, Known> g_meshes; // by guest address
uint32_t g_frameCount = 0;

// RC_DRAW3D=check: every use compares the copy with the packet.
bool checking()
{
    static const bool on = []
    {
        const char *mode = std::getenv("RC_DRAW3D");
        return mode && std::strcmp(mode, "check") == 0;
    }();
    return on;
}

// Takes a callable packet apart: its DMA tags (cnt and ret, one after the other in memory), and in its stream (each tag's
// upper half, then its data) the VIF codes the meshes, constants and programs are made of.
std::shared_ptr<const rec::Mesh> takeApart(uint32_t packet)
{
    auto mesh = std::make_shared<rec::Mesh>();
    uint32_t tag = packet, left = 0; // left: bytes of the last step's data still to come
    for (uint32_t tags = 0; tags < 0x10000u; ++tags)
    {
        uint32_t words[4];
        std::memcpy(words, guest_host(tag), sizeof words);
        const uint32_t id = (words[0] >> 28) & 7u, data = (words[0] & 0xFFFFu) * 16u;
        if (id != 1u && id != 6u)
            return nullptr;
        for (uint32_t at = tag + 8u, end = tag + 16u + data; at < end;)
        {
            if (left != 0)
            {
                rec::Mesh::Step &s = mesh->steps.back();
                const uint32_t n = end - at < left ? end - at : left;
                if (left == s.bytes)
                    s.source = at;
                else if (at != s.source + (s.bytes - left))
                    return nullptr; // (its data in two places)
                const uint8_t *p = static_cast<const uint8_t *>(guest_host(at));
                mesh->bytes.insert(mesh->bytes.end(), p, p + n);
                at += n;
                left -= n;
                mesh->streamBytes += n;
                continue;
            }
            uint32_t code;
            std::memcpy(&code, guest_host(at), 4);
            const uint32_t op = code >> 24, num = (code >> 16) & 0xFFu;
            const uint32_t bytes = op == 0x6Cu ? (num ? num : 256u) * 16u : op == 0x4Au ? (num ? num : 256u) * 8u : 0u;
            if (op != 0x00u && op != 0x13u)
            {
                if (op != 0x01u && op != 0x02u && op != 0x03u && op != 0x14u && op != 0x6Cu && op != 0x4Au)
                    return nullptr;
                mesh->bytes.resize((mesh->bytes.size() + 15u) & ~size_t(15));
                mesh->steps.push_back({code, mesh->streamBytes, static_cast<uint32_t>(mesh->bytes.size()), bytes, 0u});
                left = bytes;
            }
            at += 4u;
            mesh->streamBytes += 4u;
        }
        tag += 16u + data;
        if (id == 6u)
            return left == 0 ? mesh : nullptr;
    }
    return nullptr;
}

// The same codes in the same places: all a template's use needs (its data comes from the copy).
bool sameSteps(const rec::Mesh &a, const rec::Mesh &b)
{
    if (a.steps.size() != b.steps.size() || a.streamBytes != b.streamBytes)
        return false;
    for (size_t i = 0; i < a.steps.size(); ++i)
        if (a.steps[i].code != b.steps[i].code || a.steps[i].at != b.steps[i].at || a.steps[i].bytes != b.steps[i].bytes ||
            a.steps[i].source != b.steps[i].source)
            return false;
    return true;
}

// template_: only the packet's codes are used, not its data (Draw records).
std::shared_ptr<const rec::Mesh> meshAt(uint32_t packet, bool template_)
{
    auto found = g_meshes.find(packet);
    if (found == g_meshes.end())
    {
        found = g_meshes.emplace(packet, Known{takeApart(packet), 0u}).first;
        if (checking() && !found->second.mesh)
            std::fprintf(stderr, "[draw3d] the packet at %08x stays a packet\n", packet);
    }
    else if (checking() && found->second.mesh)
    {
        std::shared_ptr<const rec::Mesh> now = takeApart(packet);
        if (!now || !sameSteps(*now, *found->second.mesh) || (!template_ && now->bytes != found->second.mesh->bytes))
        {
            std::fprintf(stderr, "[draw3d] the %s at %08x changed without meshChanged\n", template_ ? "template" : "mesh", packet);
            found->second.mesh = std::move(now);
        }
    }
    found->second.used = g_frameCount;
    return found->second.mesh;
}

rec::Record &recordFor(uint32_t tag)
{
    const uint32_t i = (tag - g_frame->first) / 16u;
    if (g_frame->records.size() <= i)
        g_frame->records.resize(i + 1u);
    return g_frame->records[i];
}

uint32_t put(const void *data, uint32_t bytes)
{
    const size_t at = (g_frame->bytes.size() + 15u) & ~size_t(15); // (aligned as the packets are: a run may read them in place)
    g_frame->bytes.resize(at + bytes);
    std::memcpy(g_frame->bytes.data() + at, data, bytes);
    return static_cast<uint32_t>(at);
}
} // namespace

bool native()
{
    static const bool allowed = []
    {
        const auto set = [](const char *name) { const char *v = std::getenv(name); return v && *v; };
        const char *mode = std::getenv("RC_DRAW3D"), *decomp = std::getenv("RC_DECOMP"), *shadow = std::getenv("RC_SHADOW");
        // The emulated VU1 (RC_VK_VU1=on) and frame records (RC_FRAME_RECORD) read the packets.
        const char *vu1 = std::getenv("RC_VK_VU1");
        return !(mode && std::strcmp(mode, "packets") == 0) && !(decomp && decomp[0] == '0') && !(shadow && shadow[0] == '1') &&
               !(vu1 && std::strcmp(vu1, "on") == 0) && !set("RC_DECOMP_SKIP") && !set("RC_FRAME_RECORD");
    }();
    return allowed && g_frame && rc::gsoff::active();
}

void startFrame(uint32_t half, uint32_t firstEntry)
{
    static uint32_t epoch = 0;
    if (epoch != rec::memoryEpoch())
    {
        epoch = rec::memoryEpoch();
        g_meshes.clear();
    }
    // What nothing has drawn for a while goes (a level's meshes after its end).
    if ((++g_frameCount & 0xFFu) == 0)
        std::erase_if(g_meshes, [](const auto &m) { return g_frameCount - m.second.used > 1200u; });
    g_frame = &rec::frame(half);
    g_frame->clear(firstEntry);
}

void state(uint32_t tag, uint32_t entry, const uint64_t gif[14])
{
    rec::Record &r = recordFor(tag);
    r.kind = rec::Kind::State;
    r.entry = static_cast<uint16_t>(entry);
    // The packet: STCYCL and UNPACK in its DMA tag's upper half, 7 quadwords, then MSCAL, FLUSHA and two NOPs.
    r.streamBytes = 8u + 7u * 16u + 16u;
    r.runAt = 8u + 7u * 16u;
    r.bytes = 7u * 16u;
    r.data = put(gif, r.bytes);
}

bool mesh(uint32_t tag, uint32_t packet)
{
    std::shared_ptr<const rec::Mesh> m = meshAt(packet, false);
    if (!m)
        return false;
    rec::Record &r = recordFor(tag);
    r.kind = rec::Kind::Mesh;
    r.streamBytes = m->streamBytes;
    r.mesh = std::move(m);
    return true;
}

bool constants(uint32_t tag, uint32_t packet, uint32_t packetTemplate)
{
    std::shared_ptr<const rec::Mesh> m = meshAt(packetTemplate, true);
    if (!m)
        return false;
    rec::Record &r = recordFor(tag);
    r.kind = rec::Kind::Draw;
    r.streamBytes = m->streamBytes;
    r.bytes = static_cast<uint32_t>(m->bytes.size());
    const size_t at = (g_frame->bytes.size() + 15u) & ~size_t(15);
    g_frame->bytes.resize(at + r.bytes);
    r.data = static_cast<uint32_t>(at);
    for (const rec::Mesh::Step &s : m->steps)
        if (s.bytes)
            std::memcpy(g_frame->bytes.data() + at + s.data, guest_host(packet + (s.source - packetTemplate)), s.bytes);
    r.mesh = std::move(m);
    return true;
}

void meshChanged(uint32_t packet) { g_meshes.erase(packet); }

} // namespace rc::draw3d
#else
namespace rc::draw3d {
void startFrame(uint32_t, uint32_t) {}
void state(uint32_t, uint32_t, const uint64_t *) {}
bool mesh(uint32_t, uint32_t) { return false; }
bool constants(uint32_t, uint32_t, uint32_t) { return false; }
void meshChanged(uint32_t) {}
} // namespace rc::draw3d
#endif
