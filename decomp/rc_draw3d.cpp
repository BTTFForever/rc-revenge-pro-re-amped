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
#include <unordered_set>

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
std::unordered_set<uint32_t> g_animated; // (way B2) meshes rewritten while drawn (meshChanged)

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

// Takes a callable packet apart: its DMA tags (cnt, ref and ret; a ref's data is elsewhere, the others' follow the tag), and
// in its stream (each tag's upper half, then its data) the VIF codes the meshes, constants and programs are made of.
// `whole`: a step's data in one place in guest memory (what a template needs, to find its copy's bytes).
// `into`: a Mesh to fill (emptied first; its buffers keep their room), else a new one.
std::shared_ptr<const rec::Mesh> takeApart(uint32_t packet, bool whole, std::shared_ptr<rec::Mesh> into = nullptr, bool kept = false)
{
    std::shared_ptr<rec::Mesh> mesh = into ? std::move(into) : std::make_shared<rec::Mesh>();
    mesh->steps.clear();
    mesh->bytes.clear();
    mesh->streamBytes = 0;
    mesh->serial = kept ? rec::nextMeshSerial() : 0u; // (way B2) a kept mesh: its own number
    uint32_t tag = packet, left = 0; // left: bytes of the last step's data still to come
    // One piece of the stream, from guest address `at` to `end`.
    const auto piece = [&](uint32_t at, uint32_t end) -> bool
    {
        while (at < end)
        {
            if (left != 0)
            {
                rec::Mesh::Step &s = mesh->steps.back();
                const uint32_t n = end - at < left ? end - at : left;
                if (left == s.bytes)
                    s.source = at;
                else if (at != s.source + (s.bytes - left))
                {
                    if (whole)
                        return false; // (its data in two places)
                    s.source = 0;
                }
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
                {
                    if (checking())
                        std::fprintf(stderr, "[draw3d] VIF code %08x in the packet at %08x: not taken\n", code, packet);
                    return false;
                }
                mesh->bytes.resize((mesh->bytes.size() + 15u) & ~size_t(15));
                mesh->steps.push_back({code, mesh->streamBytes, static_cast<uint32_t>(mesh->bytes.size()), bytes, 0u});
                left = bytes;
            }
            at += 4u;
            mesh->streamBytes += 4u;
        }
        return true;
    };
    for (uint32_t tags = 0; tags < 0x10000u; ++tags)
    {
        uint32_t words[4];
        std::memcpy(words, guest_host(tag), sizeof words);
        const uint32_t id = (words[0] >> 28) & 7u, data = (words[0] & 0xFFFFu) * 16u, address = words[1] & 0x7FFFFFFFu;
        if (id != 1u && id != 3u && id != 6u)
        {
            if (checking())
                std::fprintf(stderr, "[draw3d] DMA tag id %u in the packet at %08x: not taken\n", id, packet);
            return nullptr;
        }
        if (id == 3u && (words[1] & 0x80000000u) != 0)
            return nullptr; // (scratchpad memory)
        if (!piece(tag + 8u, tag + 16u) || !piece(id == 3u ? address : tag + 16u, (id == 3u ? address : tag + 16u) + data))
            return nullptr;
        tag += id == 3u ? 16u : 16u + data;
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
        found = g_meshes.emplace(packet, Known{takeApart(packet, template_, nullptr, !template_ && !g_animated.contains(packet)), 0u}).first;
        if (checking() && !found->second.mesh)
            std::fprintf(stderr, "[draw3d] the packet at %08x stays a packet\n", packet);
    }
    else if (checking() && found->second.mesh)
    {
        std::shared_ptr<const rec::Mesh> now = takeApart(packet, template_, nullptr, !template_ && !g_animated.contains(packet));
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

bool nativeRace()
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
    return allowed && rc::gsoff::active();
}

bool native() { return g_frame && nativeRace(); }

void startFrame(uint32_t half, uint32_t firstEntry)
{
    static uint32_t epoch = 0;
    if (epoch != rec::memoryEpoch())
    {
        epoch = rec::memoryEpoch();
        g_meshes.clear();
        g_animated.clear();
    }
    // What nothing has drawn for a while goes (a level's meshes after its end).
    if ((++g_frameCount & 0xFFu) == 0)
    {
        std::erase_if(g_meshes, [](const auto &m) { return g_frameCount - m.second.used > 1200u; });
        std::erase_if(g_animated, [](uint32_t packet) { return !g_meshes.contains(packet); });
    }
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

namespace {
// The packets built anew every picture are taken apart into these, reused once nothing else holds them (the frames in
// flight to the reader keep theirs).
std::vector<std::shared_ptr<rec::Mesh>> g_spare;

std::shared_ptr<rec::Mesh> spareMesh()
{
    for (std::shared_ptr<rec::Mesh> &m : g_spare)
        if (m.use_count() == 1)
            return m;
    g_spare.push_back(std::make_shared<rec::Mesh>());
    return g_spare.back();
}
} // namespace

bool frameMesh(uint32_t tag, uint32_t packet)
{
    std::shared_ptr<const rec::Mesh> m = takeApart(packet, false, spareMesh());
    if (!m)
        return false;
    rec::Record &r = recordFor(tag);
    r.kind = rec::Kind::Mesh;
    r.streamBytes = m->streamBytes;
    r.mesh = std::move(m);
    return true;
}

void meshChanged(uint32_t packet)
{
    // (Way B2) A mesh rewritten while it is being drawn (the vertex-animated objects, TSORender, every picture) is not
    // kept on the graphics card: its next copies get no serial and are streamed with their draws.
    const auto found = g_meshes.find(packet);
    if (found != g_meshes.end() && found->second.mesh && g_frameCount - found->second.used <= 2u)
        g_animated.insert(packet);
    if (found != g_meshes.end())
        g_meshes.erase(found);
}

} // namespace rc::draw3d
#else
namespace rc::draw3d {
void startFrame(uint32_t, uint32_t) {}
void state(uint32_t, uint32_t, const uint64_t *) {}
bool mesh(uint32_t, uint32_t) { return false; }
bool constants(uint32_t, uint32_t, uint32_t) { return false; }
bool frameMesh(uint32_t, uint32_t) { return false; }
void meshChanged(uint32_t) {}
} // namespace rc::draw3d
#endif
