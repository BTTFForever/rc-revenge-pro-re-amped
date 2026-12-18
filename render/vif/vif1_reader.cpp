#include "vif1_reader.h"

#include "fast_pool.h"

#include "../record/chain_walk.h"

#include <x86intrin.h>
#include <xmmintrin.h>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace rc::rd
{
    using namespace rc::rec;

    namespace
    {
        // Time stamps by the TSC: the clock can be a system call (an HPET clocksource), far too slow per packet. The
        // nanoseconds a tick are calibrated against steady_clock over the reader's life (Vif1Reader::nsPerTick).
        uint64_t nowNs() { return __rdtsc(); }
        uint64_t clockNs()
        {
            return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        }
    }

    const char *vifGuardName(uint32_t guard)
    {
        static const char *const names[kVifGuardCount] = {"none", "VIF_CODE", "VIF_UNPACK", "VIF_TRUNCATED", "VIF_PAGE", "VU_PROGRAM", "VU_ENTRY", "VU_RUNAWAY"};
        return guard < kVifGuardCount ? names[guard] : "?";
    }

    bool parseVifFault(const std::string &name, VifFault &out)
    {
        static const char *const names[] = {"none", "unpack", "tops", "dbf", "mpg", "mscal", "mxcsr", "lane", "packet", "vumem"};
        for (uint32_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
            if (name == names[i])
            {
                out = static_cast<VifFault>(i);
                return true;
            }
        return false;
    }

    const char *vifFaultName(VifFault f)
    {
        static const char *const names[] = {"none", "unpack", "tops", "dbf", "mpg", "mscal", "mxcsr", "lane", "packet", "vumem"};
        return names[static_cast<uint32_t>(f)];
    }

    bool parseVu1Library(const std::string &name, Vu1Library &out)
    {
        if (name == "strict")
            out = Vu1Library::Strict;
        else if (name == "lean")
            out = Vu1Library::Lean;
        else
            return false;
        return true;
    }

    const char *vu1LibraryName(Vu1Library l) { return l == Vu1Library::Lean ? "lean" : "strict"; }

    Vif1Reader::Vif1Reader() : m_micro(0x4000u, 0), m_data(0x4000u, 0) { reset(); }
    Vif1Reader::Vif1Reader(const Options &options) : m_options(options), m_micro(0x4000u, 0), m_data(0x4000u, 0)
    {
        if (m_options.subpix)
            m_subpix.assign(0x400u * 4u, 0u);
        reset();
    }
    Vif1Reader::~Vif1Reader()
    {
        m_pool.reset(); // (its workers first)
        for (OpChunk *c = m_opHead; c;)
        {
            OpChunk *n = c->next.load();
            delete c;
            c = n;
        }
    }

    void Vif1Reader::reset()
    {
        m_vif = VifRegs{};
        std::fill(m_data.begin(), m_data.end(), 0);
        std::fill(m_subpix.begin(), m_subpix.end(), 0u);
        std::fill(m_micro.begin(), m_micro.end(), 0);
        std::memset(m_vf, 0, sizeof(m_vf));
        m_vf[0][3] = 1.0f;
        m_program = -1;
        m_programDirty = true;
        m_views.clear();
    }

    void Vif1Reader::materialise(uint32_t why)
    {
        ++m_viewSerial;
        for (const View &v : m_views)
        {
            std::memcpy(m_data.data() + v.first * 16u, v.data, v.count * 16u);
            ++m_stats.viewsMaterialised[why];
            m_stats.viewQuadsMaterialised += v.count;
        }
        m_views.clear();
    }

    void Vif1Reader::onMaterialise(void *self, rc::shape::Materialise why)
    {
        static_cast<Vif1Reader *>(self)->materialise(static_cast<uint32_t>(why));
    }

    void Vif1Reader::materialiseOverlap(uint32_t first, uint32_t count)
    {
        // A copy into [first, first + count) (wrapping at 1024 quadwords): a view it covers wholly is dropped, one it
        // covers in part is copied in first (the copy then overwrites the overlap, in stream order).
        const uint32_t end = first + count;
        for (size_t i = 0; i < m_views.size();)
        {
            const View v = m_views[i];
            const uint32_t vEnd = v.first + v.count;
            const bool wraps = end > 0x400u;
            const bool overlaps = wraps ? (vEnd > first || v.first < end - 0x400u) : (v.first < end && vEnd > first);
            if (!overlaps)
            {
                ++i;
                continue;
            }
            if (!wraps && first <= v.first && vEnd <= end)
                ++m_stats.viewsDropped;
            else
            {
                std::memcpy(m_data.data() + v.first * 16u, v.data, v.count * 16u);
                ++m_stats.viewsMaterialised[kViewWrite];
                m_stats.viewQuadsMaterialised += v.count;
            }
            m_views.erase(m_views.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }

    void Vif1Reader::addView(uint32_t first, uint32_t count, const uint8_t *data, const void *owner)
    {
        // A later UNPACK over a pending view: the part it covers is never read again. Wholly: drop it; a prefix or a
        // suffix: trim it; its middle (never seen): copy it in, then the new view stands over it.
        const uint32_t end = first + count;
        for (size_t i = 0; i < m_views.size();)
        {
            View &v = m_views[i];
            const uint32_t vEnd = v.first + v.count;
            if (v.first >= end || vEnd <= first)
            {
                ++i;
                continue;
            }
            if (first <= v.first && vEnd <= end)
            {
                ++m_stats.viewsDropped;
                m_views.erase(m_views.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (first <= v.first)
            {
                v.data += (end - v.first) * 16u;
                v.count = vEnd - end;
                v.first = end;
                ++m_stats.viewsTrimmed;
            }
            else if (vEnd <= end)
            {
                v.count = first - v.first;
                ++m_stats.viewsTrimmed;
            }
            else
            {
                std::memcpy(m_data.data() + v.first * 16u, v.data, v.count * 16u);
                ++m_stats.viewsMaterialised[kViewWrite];
                m_stats.viewQuadsMaterialised += v.count;
                m_views.erase(m_views.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            ++i;
        }
        m_views.push_back({first, count, data, owner});
        ++m_stats.views;
        m_stats.viewQuads += count;
    }

    bool Vif1Reader::seed(const Keyframe &kf)
    {
        const StateChunk *vif = kf.find(kStateVif1), *mem = kf.find(kStateVu1Memory), *regs = kf.find(kStateVu1Regs);
        if (!vif || vif->bytes < sizeof(Vif1Regs) || !mem || mem->bytes < 0x8000u || !regs || regs->bytes < sizeof(Vu1Regs))
            return false;
        Vif1Regs r;
        std::memcpy(&r, vif->data, sizeof(r));
        m_vif.cycle = r.cycle;
        m_vif.mode = r.mode;
        m_vif.mask = r.mask;
        m_vif.base = r.base;
        m_vif.ofst = r.ofst;
        m_vif.tops = r.tops;
        m_vif.itops = r.itops;
        m_vif.top = r.top;
        m_vif.itop = r.itop;
        m_vif.dbf = ((r.stat >> 7) & 1u) != 0u;
        std::memcpy(m_vif.row, r.row, sizeof(m_vif.row));
        std::memcpy(m_vif.col, r.col, sizeof(m_vif.col));
        std::memcpy(m_micro.data(), mem->data, 0x4000u);
        std::memcpy(m_data.data(), mem->data + 0x4000u, 0x4000u);
        Vu1Regs v;
        std::memcpy(&v, regs->data, sizeof(v));
        std::memcpy(m_vf, v.vf, sizeof(m_vf));
        m_programDirty = true;
        m_views.clear();
        ++m_stats.seeds;
        return true;
    }

    void Vif1Reader::hw(uint32_t address, uint64_t value)
    {
        // RT/src/lib/ps2_memory.cpp's VIF1 register stores.
        const uint32_t v = static_cast<uint32_t>(value);
        switch (address & 0x1FFFFFFFu)
        {
        case 0x10003C10u:
            if (v & 1u)
            {
                m_vif = VifRegs{};
                ++m_stats.fbrstResets;
            }
            break;
        case 0x10003C40u: m_vif.cycle = v & 0xFFFFu; break;
        case 0x10003C50u: m_vif.mode = v & 3u; break;
        case 0x10003C70u: m_vif.mask = v; break;
        case 0x10003C90u: m_vif.itops = v & 0x3FFu; break;
        case 0x10003CA0u: m_vif.base = v & 0x3FFu; break;
        case 0x10003CB0u: m_vif.ofst = v & 0x3FFu; break;
        case 0x10003CC0u: m_vif.tops = v & 0x3FFu; break;
        case 0x10003CD0u: m_vif.itop = v & 0x3FFu; break;
        case 0x10003CE0u: m_vif.top = v & 0x3FFu; break;
        default: break;
        }
    }

    bool Vif1Reader::guard(uint32_t g, const KickView &k, uint32_t offset, uint32_t code, const char *what)
    {
        m_guard = g;
        ++m_decoded.guards[g];
        char buf[256];
        std::snprintf(buf, sizeof(buf), "guard %s: cycle %" PRIu64 " kick %u, stream offset %u, code %08x: %s", vifGuardName(g), k.cycle, k.index, offset,
                      code, what);
        m_guardText = buf;
        return false;
    }

    namespace
    {
        struct IoUser
        {
            Path1Sink *sink;
            Vif1Reader::Stats *stats;
            uint64_t sinkNs;
            uint32_t packets;
            // (Batch 5) Options::sampledTiming: the sink's time taken on one call in kSampleEvery (the clock is read
            // twice a call, which on level 18 was about 1 ms a kick in itself) and counted that many times.
            uint32_t sampleMask = 0, tick = 0;
        };
        constexpr uint32_t kSampleEvery = 8u;
        // (R3) A run of fewer triangles is not worth a worker's task (the task's own cost is a few triangles').
        constexpr uint32_t kMinTaskTriangles = 4u;
        struct Runaway
        {
        };
        void onPacket(void *user, const uint8_t *data, uint32_t bytes)
        {
            IoUser *u = static_cast<IoUser *>(user);
            if (++u->packets > Vif1Reader::kMaxRunPackets || bytes >= 0x10000u * 16u)
                throw Runaway{}; // unwinds out of the reference (RAII only); the run is abandoned
            ++u->stats->packets;
            u->stats->packetBytes += bytes;
            if (u->tick++ & u->sampleMask)
            {
                u->sink->packet(data, bytes);
                return;
            }
            const uint64_t t0 = nowNs();
            u->sink->packet(data, bytes);
            u->sinkNs += (nowNs() - t0) * (u->sampleMask + 1u);
        }

        // (Sub-pixel channel) onPacket with the packet's codes: the sink's packetSub.
        void onPacketSub(void *user, const uint8_t *data, uint32_t bytes, const uint32_t *codes)
        {
            IoUser *u = static_cast<IoUser *>(user);
            if (++u->packets > Vif1Reader::kMaxRunPackets || bytes >= 0x10000u * 16u)
                throw Runaway{};
            ++u->stats->packets;
            u->stats->packetBytes += bytes;
            if (u->tick++ & u->sampleMask)
            {
                u->sink->packetSub(data, bytes, codes);
                return;
            }
            const uint64_t t0 = nowNs();
            u->sink->packetSub(data, bytes, codes);
            u->sinkNs += (nowNs() - t0) * (u->sampleMask + 1u);
        }
    }

    namespace
    {
        // A fast path's sink: the reference's packet callback for what the path sends as packets, the sink's triangle
        // entry (timed as the sink, counted as a packet) for what it hands over as nine quadwords.
        struct FastAdapter final : rc::shape::FastSink
        {
            IoUser *u;
            explicit FastAdapter(IoUser *user) : u(user) {}
            void packet(const uint8_t *data, uint32_t bytes) override { onPacket(u, data, bytes); }
            void packetSub(const uint8_t *data, uint32_t bytes, const uint32_t *codes) override { onPacketSub(u, data, bytes, codes); }
            bool triangle(const uint32_t *nine) override { return triangleSub(nine, nullptr); }
            bool triangleW(uint32_t *nine, const uint32_t tw[3]) override { return triangleWSub(nine, tw, nullptr); }
            bool triangleSub(const uint32_t *nine, const uint32_t *codes) override
            {
                if (u->packets >= Vif1Reader::kMaxRunPackets)
                    throw Runaway{};
                bool taken;
                if (u->tick++ & u->sampleMask)
                    taken = codes ? u->sink->triangleSub(nine, codes) : u->sink->triangle(nine);
                else
                {
                    const uint64_t t0 = nowNs();
                    taken = codes ? u->sink->triangleSub(nine, codes) : u->sink->triangle(nine);
                    u->sinkNs += (nowNs() - t0) * (u->sampleMask + 1u);
                }
                if (taken)
                {
                    ++u->packets;
                    ++u->stats->packets;
                    u->stats->packetBytes += 160u;
                }
                return taken;
            }
            bool triangleWSub(uint32_t *nine, const uint32_t tw[3], const uint32_t *codes) override
            {
                if (u->packets >= Vif1Reader::kMaxRunPackets)
                    throw Runaway{};
                bool taken;
                if (u->tick++ & u->sampleMask)
                    taken = codes ? u->sink->triangleWSub(nine, tw, codes) : u->sink->triangleW(nine, tw);
                else
                {
                    const uint64_t t0 = nowNs();
                    taken = codes ? u->sink->triangleWSub(nine, tw, codes) : u->sink->triangleW(nine, tw);
                    u->sinkNs += (nowNs() - t0) * (u->sampleMask + 1u);
                }
                if (taken)
                {
                    ++u->packets;
                    ++u->stats->packets;
                    u->stats->packetBytes += 160u;
                }
                return taken;
            }
            bool batch(uint32_t program, const uint8_t *consts, uint32_t constBytes, const uint8_t *tris, uint32_t count, const void *owner) override
            {
                if (!u->sink->shapeBatch(program, consts, constBytes, tris, count, owner))
                    return false;
                ++u->packets;
                ++u->stats->packets;
                u->stats->packetBytes += 160u * count;
                return true;
            }
        };

        // The entries that send the packet at TOP unchanged (RENDERER_3D_DESIGN.md 5.3; trdr_shape.cpp, env_shape.cpp,
        // terdr_shape.cpp: `p.kick(top)` and return).
        bool isDirectEntry(rc::vu1::Program program, uint32_t pc)
        {
            switch (program)
            {
            case rc::vu1::kTrdr: return pc == 0x2050u;
            case rc::vu1::kEnv: return pc == 0x2370u;
            case rc::vu1::kTerdr: return pc == 0x2198u;
            default: return false;
            }
        }
    }

    bool Vif1Reader::identifyProgram(const KickView &k, uint32_t pc, uint32_t offset)
    {
        if (m_programDirty)
        {
            bool known = false;
            if (m_options.programMemo)
                for (size_t i = 0; i < m_known.size(); ++i)
                    if (std::memcmp(m_known[i].micro.data(), m_micro.data(), 0x4000u) == 0)
                    {
                        m_program = m_known[i].program;
                        m_wholeHash = m_known[i].hash;
                        std::rotate(m_known.begin(), m_known.begin() + static_cast<std::ptrdiff_t>(i), m_known.begin() + static_cast<std::ptrdiff_t>(i) + 1);
                        ++m_decoded.programMemoHits;
                        known = true;
                        break;
                    }
            if (!known)
            {
                m_program = matchVu1Program(m_micro.data(), &m_wholeHash);
                if (m_options.programMemo)
                {
                    if (m_known.size() < 8u)
                        m_known.push_back({});
                    std::rotate(m_known.begin(), m_known.end() - 1, m_known.end());
                    m_known.front() = {m_micro, m_program, m_wholeHash};
                }
            }
            m_programDirty = false;
            ++m_decoded.programChanges;
        }
        if (m_program < 0)
        {
            char what[96];
            std::snprintf(what, sizeof(what), "micro memory image %016" PRIx64 " is no known program", m_wholeHash);
            return guard(kVifGuardProgram, k, offset, 0x14000000u | (pc / 8u), what);
        }
        const Vu1ProgramInfo &info = vu1Program(static_cast<uint32_t>(m_program));
        if (!rc::vu1::isEntry(info.program, pc))
        {
            char what[96];
            std::snprintf(what, sizeof(what), "%s has no entry at 0x%04x", info.name, pc);
            return guard(kVifGuardEntry, k, offset, 0x14000000u | (pc / 8u), what);
        }
        return true;
    }

    // The views that hold a run's input from quadword `at`: the one that holds it and those that follow it in VU memory
    // without a gap (the next one is nearly always the next one made), into `out`. Returns how many (0: none holds it).
    uint32_t Vif1Reader::gatherSegments(const std::vector<View> &views, uint32_t at, rc::shape::FastSegment *out)
    {
        uint32_t segs = 0, total = 0;
        for (size_t i = 0; i < views.size(); ++i)
            if (at - views[i].first < views[i].count)
            {
                const View &v = views[i];
                out[segs++] = {at, v.first + v.count - at, v.data + (at - v.first) * 16u, v.owner};
                total = v.first + v.count - at;
                size_t hint = i + 1;
                while (total < rc::shape::kMaxRunInput && segs < kMaxSegments)
                {
                    const uint32_t next = at + total;
                    const View *found = nullptr;
                    if (hint < views.size() && views[hint].first == next)
                        found = &views[hint++];
                    else
                        for (size_t j = 0; j < views.size(); ++j)
                            if (views[j].first == next)
                            {
                                found = &views[j];
                                hint = j + 1;
                                break;
                            }
                    if (!found)
                        break;
                    out[segs++] = {found->first, found->count, found->data, found->owner};
                    total += found->count;
                }
                break;
            }
        return segs;
    }

    bool Vif1Reader::runProgram(const KickView &k, uint32_t pc, uint32_t offset, uint32_t mxcsr, Path1Sink &sink)
    {
        if (!identifyProgram(k, pc, offset))
            return false;
        return executeRun(k, m_program, pc, offset, m_vif.top, m_vif.itop, m_mscalInKick, mxcsr, sink, -1);
    }

    bool Vif1Reader::executeRun(const KickView &k, int program, uint32_t pc, uint32_t offset, uint32_t top, uint32_t itop, uint32_t index, uint32_t mxcsr,
                                Path1Sink &sink, int task)
    {
        const Vu1ProgramInfo &info = vu1Program(static_cast<uint32_t>(program));
        Vu1Run run;
        run.program = program;
        run.pc = pc;
        run.top = top;
        run.itop = itop;
        run.index = index;
        run.streamOffset = offset;
        uint64_t t0 = nowNs();
        sink.runBegin(run);
        const uint64_t t1 = nowNs();
        IoUser user{&sink, &m_stats, t1 - t0, 0u, m_options.sampledTiming ? kSampleEvery - 1u : 0u, m_sampleTick};
        if (m_fault == VifFault::Lane && static_cast<int64_t>(k.cycle) == m_faultCycle)
        {
            const uint32_t lane = m_faultN ? m_faultN : 25u * 4u + 3u;
            m_vf[(lane / 4u) & 31u][lane & 3u] = 0.0f;
        }
        rc::vu1::Io io{m_data.data(), m_vf, pc, top, &onPacket, &user};
        if (!m_subpix.empty())
        {
            io.subpix = m_subpix.data();
            io.packetSub = &onPacketSub;
        }
        const uint64_t serial = m_viewSerial;
        const bool direct = m_options.directEntries && isDirectEntry(info.program, pc);
        // (Way B7) The water program has a path only for the GPU.
        const bool tryFast = !direct && m_options.fastPaths && m_options.library == Vu1Library::Lean && rc::shape::hasFastPath(info.program, pc) &&
                             (info.program != rc::vu1::kWater || ((m_options.gpuPrograms >> rc::vu1::kWater) & 1u));
        // (Batch 5) The views: a fast run of the track family reads its input through the one that holds its first
        // quadword; anything else finds VU memory whole.
        rc::shape::FastInput input;
        if (!m_views.empty())
        {
            // (Way B5) A skin run whose triangles go to the GPU reads its input through the views too: its blocks lying in
            // a kept mesh are named; it materialises the views itself before reading its bones.
            if (tryFast && (info.program != rc::vu1::kSkin || ((m_options.gpuPrograms >> rc::vu1::kSkin) & 1u)))
            {
                const uint32_t at = rc::shape::fastInputStart(info.program, top);
                const uint32_t segs = gatherSegments(m_views, at, m_segs);
                if (segs)
                {
                    input.segments = m_segs;
                    input.count = segs;
                    input.materialise = &onMaterialise;
                    input.ctx = this;
                    ++m_stats.viewRuns;
                    if (segs > 2)
                        ++m_stats.viewRunsTable;
                }
                else
                    materialise(kViewWalk);
            }
            else if (!(m_options.fastFault == rc::shape::FastFault::ViewRef && static_cast<int64_t>(k.cycle) >= m_options.fastFaultCycle))
                materialise(tryFast ? kViewHard : kViewRef);
        }
        // (R3) The run's triangles as a worker classified them, when the run reads the planned input.
        const rc::shape::FastPre *pre = nullptr;
        if (task >= 0)
        {
            if (input.count && m_pool->sameInput(task, input.segments, input.count))
                pre = m_pool->take(task);
            else
            {
                m_pool->cancel(task);
                ++m_stats.planInputMismatch;
            }
        }
        const uint32_t saved = _mm_getcsr();
        if (!(m_fault == VifFault::NoMxcsr && static_cast<int64_t>(k.cycle) == m_faultCycle))
            _mm_setcsr(mxcsr | 0x6000u);
        bool runaway = false, fast = false;
        try
        {
            // The lean build sets RZ + FTZ + DAZ on top of the MXCSR set here and restores it (so the NoMxcsr fault
            // has no effect on it: no caller can forget the mode).
            if (direct)
            {
                // What the reference's direct entry does (ShapeProgram::kick at TOP): one packet copied out of VU memory,
                // no register touched. onPacket applies the same runaway cut.
                m_direct.clear();
                rc::vu1::copyGifPacket(m_data.data(), static_cast<int>(top & 0x3FFu), m_direct);
                onPacket(&user, m_direct.data(), static_cast<uint32_t>(m_direct.size()));
                ++m_stats.directRuns;
            }
            else if (tryFast &&
                     [&]
                     {
                         FastAdapter adapter(&user);
                         rc::shape::FastOptions fo;
                         fo.subpix = m_subpix.empty() ? nullptr : m_subpix.data();
                         fo.gpuPrograms = m_options.gpuPrograms;
                         if (static_cast<int64_t>(k.cycle) >= m_options.fastFaultCycle)
                         {
                             fo.fault = m_options.fastFault;
                             fo.faultPrograms = m_options.fastFaultPrograms;
                         }
                         return rc::shape::runFast(info.program, pc, m_data.data(), m_vf, top, adapter, m_stats.fast, fo, input, pre);
                     }())
                fast = true;
            else if (m_options.library == Vu1Library::Lean)
            {
                // A declined fast run (its input does not parse within the buffer) is the reference's: VU memory whole.
                if (!m_views.empty())
                    materialise(kViewRef);
                if (m_options.fastPaths && info.program < rc::shape::kFastProgramSlots)
                    ++m_stats.fast.by[info.program].declined;
                rc::vu1l::run(info.program, io);
            }
            else
                rc::vu1::run(info.program, io);
        }
        catch (const Runaway &)
        {
            runaway = true;
        }
        _mm_setcsr(saved);
        m_sampleTick = user.tick;
        if (fast && input.count && m_viewSerial == serial)
            ++m_stats.viewRunsWhole;
        if (runaway)
        {
            char what[96];
            std::snprintf(what, sizeof(what), "%s at 0x%04x sent more than %u packets", info.name, pc, kMaxRunPackets);
            if (m_planning)
            {
                // (The decoder may be at work on another thread: its guard is its own.)
                char buf[256];
                std::snprintf(buf, sizeof(buf), "guard %s: cycle %" PRIu64 " kick %u, stream offset %u, code %08x: %s", vifGuardName(kVifGuardRunaway),
                              k.cycle, k.index, offset, 0x14000000u | (pc / 8u), what);
                m_execGuard = kVifGuardRunaway;
                m_execGuardText = buf;
                return false;
            }
            return guard(kVifGuardRunaway, k, offset, 0x14000000u | (pc / 8u), what);
        }
        if (m_poison)
            for (uint32_t reg = 0; reg < 32; ++reg)
                if (const uint8_t lanes = info.notReproduced[reg] | (fast ? rc::shape::fastNotReproduced(info.program)[reg] : 0u))
                    for (uint32_t lane = 0; lane < 4; ++lane)
                        if (lanes & (1u << lane))
                        {
                            const uint32_t b = vu1PoisonBits(reg, lane);
                            std::memcpy(&m_vf[reg][lane], &b, 4);
                        }
        const uint64_t t2 = nowNs();
        sink.runEnd(run, m_data.data(), m_vf);
        const uint64_t t3 = nowNs();
        user.sinkNs += t3 - t2;
        // Options::sampledTiming: the sink's share is an estimate, which in a short run can exceed the run's time.
        user.sinkNs = std::min(user.sinkNs, t3 - t0);
        m_stats.sinkNs += user.sinkNs;
        m_stats.refNs += (t3 - t0) - user.sinkNs;
        m_stats.refNsByProgram[program] += (t3 - t0) - user.sinkNs;
        ++m_stats.runs[program];
        return true;
    }

    // --- (R3) The plan: a kick decoded whole before any of it runs (Options::workers) -------------------------------
    // The decoder is the same (Walk, below); with m_planning its effects on VU data memory and its runs become a list of
    // operations (pushOp) instead of happening, and executePlan carries them out in order: exactly what the decoder
    // would have done at each code. What the decoder alone reads and writes (the VIF1 registers, micro memory, the
    // program in it) is still kept as the stream is decoded. Beside the list the plan keeps a shadow of VU data memory
    // (the stream's own UNPACKs applied, none of the programs' writes) and of the views pending, from which it predicts
    // each track-family run's constants and input for a worker's task. A wrong prediction is found at the run (the
    // input: here; the constants: rc::shape::runFast) and the run then computes its triangles itself.
    // (R3b) The operations are a queue from the decoding thread to the executing one: an operation is read after it is
    // published, so the two may run at the same time (FrameReader's piped kick: the plan on the reader's thread while
    // the VIF thread executes) or one after the other (kick()). What each touches of the reader: the decoder the VIF1
    // registers, micro memory and the program in it, the shadow and the plan's views, the pool's add; the executor VU
    // data memory, the registers, the pending views and the sink.
    void Vif1Reader::pushOp(const Op &op)
    {
        if (m_opWriteAt == OpChunk::kOps)
        {
            OpChunk *n = m_opWrite->next.load(std::memory_order_relaxed);
            if (!n)
            {
                n = new OpChunk;
                m_opWrite->next.store(n, std::memory_order_release);
            }
            m_opWrite = n;
            m_opWriteAt = 0;
        }
        m_opWrite->ops[m_opWriteAt++] = op;
        m_opsPublished.store(++m_opCount, std::memory_order_release);
    }

    void Vif1Reader::planOverlap(uint32_t first, uint32_t count)
    {
        // materialiseOverlap's effect on the pending views: one the copy overlaps is no longer pending.
        const uint32_t end = first + count;
        const bool wraps = end > 0x400u;
        for (size_t i = 0; i < m_planViews.size();)
        {
            const View &v = m_planViews[i];
            const uint32_t vEnd = v.first + v.count;
            if (wraps ? (vEnd > first || v.first < end - 0x400u) : (v.first < end && vEnd > first))
                m_planViews.erase(m_planViews.begin() + static_cast<std::ptrdiff_t>(i));
            else
                ++i;
        }
    }

    void Vif1Reader::planData(uint32_t addr, uint32_t count, uint8_t flags)
    {
        pushOp({Op::Data, 0, flags, addr, count, 0, 0, 0, -1, nullptr});
        if (m_planTasks)
            planOverlap(addr, count);
    }

    void Vif1Reader::planBytes(const uint8_t *p, uint32_t n, uint32_t destAt)
    {
        pushOp({Op::Bytes, 0, 0, n, 0, 0, 0, 0, -1, p});
        if (!m_planTasks)
            return;
        uint32_t done = 0;
        while (done < n)
        {
            const uint32_t room = std::min(n - done, 0x4000u - destAt);
            std::memcpy(m_shadow.data() + destAt, p + done, room);
            done += room;
            destAt = (destAt + room) & 0x3FFFu;
        }
    }

    void Vif1Reader::planView(uint32_t first, uint32_t count, const uint8_t *data, const void *owner)
    {
        pushOp({Op::ViewAdd, 0, 0, first, count, 0, 0, 0, -1, data, owner});
        if (!m_planTasks)
            return;
        // addView's effect on the pending views.
        const uint32_t end = first + count;
        for (size_t i = 0; i < m_planViews.size();)
        {
            View &v = m_planViews[i];
            const uint32_t vEnd = v.first + v.count;
            if (v.first >= end || vEnd <= first)
            {
                ++i;
                continue;
            }
            if (first <= v.first && vEnd <= end)
            {
                m_planViews.erase(m_planViews.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            if (first <= v.first)
            {
                v.data += (end - v.first) * 16u;
                v.count = vEnd - end;
                v.first = end;
            }
            else if (vEnd <= end)
                v.count = first - v.first;
            else
            {
                m_planViews.erase(m_planViews.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            ++i;
        }
        m_planViews.push_back({first, count, data, owner});
    }

    bool Vif1Reader::planRun(const KickView &k, uint32_t pc, uint32_t offset)
    {
        if (!identifyProgram(k, pc, offset))
            return false;
        Op op{Op::Run, static_cast<int8_t>(m_program), 0, pc, offset, m_vif.top, m_vif.itop, m_mscalInKick, -1, nullptr};
        if (!m_planTasks)
        {
            pushOp(op);
            return true;
        }
        const Vu1ProgramInfo &info = vu1Program(static_cast<uint32_t>(m_program));
        const bool direct = m_options.directEntries && isDirectEntry(info.program, pc);
        const bool family = !direct && rc::shape::hasFastPath(info.program, pc) && info.program != rc::vu1::kSkin && info.program != rc::vu1::kWater;
        if (!direct && info.program == rc::vu1::kWater && m_options.fastPaths && ((m_options.gpuPrograms >> rc::vu1::kWater) & 1u))
        {
            // (Way B7) The water run on the GPU reads its input through the views and leaves them pending; no task.
        }
        else if (!family)
            m_planViews.clear(); // the run copies every pending view in first (a reference, a direct entry, a skin run)
        else
        {
            // The constants the run will find, if nothing but the stream has written them; the registers its
            // loadConstants loads are kept for a later run that does not load them (Env's 0x78).
            rc::shape::FastConsts consts;
            rc::shape::predictConsts(info.program, pc, m_shadow.data(), m_planVf, consts);
            const uint32_t segs = m_planViews.empty() ? 0u : gatherSegments(m_planViews, rc::shape::fastInputStart(info.program, m_vif.top), m_planSegs);
            if (!segs)
                m_planViews.clear(); // (none pending, or the input does not start in one: the run copies them in)
            else
            {
                rc::shape::FastInput in;
                in.segments = m_planSegs;
                in.count = segs;
                uint32_t blocks = 0, triangles = 0;
                bool registerBlocks = false;
                const bool whole = rc::shape::planFast(info.program, m_vif.top, in, m_planBlocks, kMaxPlanBlocks, blocks, triangles, registerBlocks);
                if (whole && triangles >= kMinTaskTriangles && !((m_options.gpuPrograms >> info.program) & 1u))
                {
                    op.task = m_pool->add(info.program, consts, m_planSegs, segs, m_planBlocks, blocks, triangles);
                    if (op.task >= 0)
                        ++m_decoded.planTasks;
                }
                if (!whole || registerBlocks)
                    m_planViews.clear(); // the run copies the views in (its walk leaves them, it is declined, or at a register block)
            }
        }
        pushOp(op);
        return true;
    }

    bool Vif1Reader::executePlan(const KickView &k, uint32_t mxcsr, Path1Sink &sink)
    {
        uint32_t destAt = 0;
        const OpChunk *chunk = m_opHead;
        uint32_t at = 0;
        for (uint64_t read = 0, avail = 0;; ++read)
        {
            if (read == avail)
                for (uint32_t spins = 0; (avail = m_opsPublished.load(std::memory_order_acquire)) == read; ++spins)
                {
                    // The decoder is behind (it is several times faster than the runs: the kick's first moments only).
                    if (spins < 256u)
                        _mm_pause();
                    else
                        std::this_thread::yield();
                }
            if (at == OpChunk::kOps)
            {
                chunk = chunk->next.load(std::memory_order_acquire);
                at = 0;
            }
            const Op &op = chunk->ops[at++];
            switch (op.kind)
            {
            case Op::Data:
                if (op.flags & 1u)
                    ++m_stats.viewsCopiedInstead;
                if (!m_views.empty())
                    materialiseOverlap(op.a, op.b);
                destAt = op.a * 16u;
                break;
            case Op::Bytes:
            {
                uint32_t done = 0;
                while (done < op.a)
                {
                    const uint32_t room = std::min(op.a - done, 0x4000u - destAt);
                    std::memcpy(m_data.data() + destAt, op.p + done, room);
                    done += room;
                    destAt = (destAt + room) & 0x3FFFu;
                }
                break;
            }
            case Op::ViewAdd:
                addView(op.a, op.b, op.p, op.owner);
                break;
            case Op::Run:
                if (!executeRun(k, op.program, op.a, op.b, op.c, op.d, op.e, mxcsr, sink, op.task))
                    return false;
                break;
            case Op::End:
                return true; // (where the decoder ended: the stream's end, or a guard already noted)
            }
        }
    }

    std::string Vif1Reader::viewsLine(const Stats &s)
    {
        static const char *const why[kViewReasons] = {"walk", "hard", "block", "ref", "write", "end"};
        uint64_t copied = 0;
        std::string by;
        for (uint32_t i = 0; i < kViewReasons; ++i)
        {
            copied += s.viewsMaterialised[i];
            char t[48];
            std::snprintf(t, sizeof t, "%s%s %" PRIu64, i ? ", " : "", why[i], s.viewsMaterialised[i]);
            by += t;
        }
        char line[512];
        std::snprintf(line, sizeof line,
                      "TOPS views: %" PRIu64 " UNPACKs as views (%" PRIu64 " quadwords), %" PRIu64 " TOPS-relative copied; %" PRIu64 " dropped unread, %" PRIu64
                      " trimmed; %" PRIu64 " copied in (%s; %" PRIu64 " quadwords, %.1f%% of the views'); fast runs reading views %" PRIu64 " (more than two %" PRIu64 "), to the end %" PRIu64 "; triangles to the step copied from a view %" PRIu64,
                      s.views, s.viewQuads, s.viewsCopiedInstead, s.viewsDropped, s.viewsTrimmed, copied, by.c_str(), s.viewQuadsMaterialised,
                      s.viewQuads ? 100.0 * static_cast<double>(s.viewQuadsMaterialised) / static_cast<double>(s.viewQuads) : 0.0, s.viewRuns, s.viewRunsTable, s.viewRunsWhole, s.fast.total().staged);
        return line;
    }

    double Vif1Reader::nsPerTick() const
    {
        return m_calTicks1 > m_calTicks0 ? static_cast<double>(m_calNs1 - m_calNs0) / static_cast<double>(m_calTicks1 - m_calTicks0) : 0.0;
    }

    bool Vif1Reader::kick(const KickView &k, const RamView &ram, uint32_t mxcsr, Path1Sink &sink)
    {
        const bool planned = kickBegin(k, mxcsr, sink);
        bool ok = kickDecode(k, ram, mxcsr, sink);
        if (planned)
            ok = kickExecute(k, mxcsr, sink) && ok;
        kickEnd();
        return ok;
    }

    bool Vif1Reader::kickBegin(const KickView &k, uint32_t mxcsr, Path1Sink &sink)
    {
        if (!m_calNs0)
        {
            m_calNs0 = clockNs();
            m_calTicks0 = __rdtsc();
        }
        m_kickStart = nowNs();
        m_kickRefBefore = m_stats.refNs;
        m_kickSinkBefore = m_stats.sinkNs;
        m_kickDecodeTicks = m_kickExecTicks = 0;
        ++m_stats.kicks;
        m_guard = kVifGuardNone;
        m_execGuard = kVifGuardNone;
        m_mscalInKick = 0;
        if (m_faultCounterCycle != k.cycle)
        {
            m_faultCounterCycle = k.cycle;
            m_faultMpg = m_faultMscal = 0;
        }
        const bool faultCycle = static_cast<int64_t>(k.cycle) == m_faultCycle;
        m_viewsOn = m_options.views && m_options.fastPaths && m_options.library == Vu1Library::Lean && !sink.readsVuMemory();
        if (m_fault == VifFault::VuMemory && faultCycle)
            std::fill(m_data.begin(), m_data.end(), 0);
        // (R3) With workers: the kick is decoded into a plan, the workers take its tasks as they are made, and it is
        // executed from the plan (see planRun). Only where a fast run can read views at all.
        m_planning = m_options.workers > 0u && m_viewsOn && !(m_fault != VifFault::None && faultCycle);
        if (m_planning)
        {
            if (!m_pool || m_pool->workers() != m_options.workers)
                m_pool = std::make_unique<FastPool>(m_options.workers);
            // Tasks are the track family's runs; with all of it on the graphics card there are none, and the plan is the
            // stream's decoding alone: no shadow, no prediction, and the workers stay asleep.
            constexpr uint32_t kTrackFamily = 1u << rc::vu1::kTrdr | 1u << rc::vu1::kEnv | 1u << rc::vu1::kTerdr;
            m_planTasks = (m_options.gpuPrograms & kTrackFamily) != kTrackFamily;
            if (!m_opHead)
                m_opHead = new OpChunk;
            m_opWrite = m_opHead;
            m_opWriteAt = 0;
            m_opCount = 0;
            m_opsPublished.store(0, std::memory_order_release);
            ++m_stats.planKicks;
        }
        if (m_planning && m_planTasks)
        {
            m_planViews = m_views; // (none: a kick ends with every view copied in)
            m_shadow = m_data;
            std::memcpy(m_planVf, m_vf, sizeof(m_planVf));
            m_planFast = rc::shape::FastOptions{};
            if (static_cast<int64_t>(k.cycle) >= m_options.fastFaultCycle)
            {
                m_planFast.fault = m_options.fastFault;
                m_planFast.faultPrograms = m_options.fastFaultPrograms;
            }
            m_pool->begin(mxcsr, m_planFast);
        }
        return m_planning;
    }

    bool Vif1Reader::kickExecute(const KickView &k, uint32_t mxcsr, Path1Sink &sink)
    {
        const uint64_t t0 = nowNs();
        const bool ok = executePlan(k, mxcsr, sink);
        if (!m_views.empty())
            materialise(kViewEnd); // the RAM view is only the kick's
        if (m_planTasks)
            m_pool->finish(); // no worker reads the RAM view after this
        m_kickExecTicks = nowNs() - t0;
        return ok;
    }

    void Vif1Reader::kickEnd()
    {
        // The decoder's counters (kept apart during the kick: see the members' groups).
        {
            const DecodeCounts &d = m_decoded;
            m_stats.codes += d.codes;
            for (uint32_t i = 0; i < 128u; ++i)
                m_stats.codesByOp[i] += d.codesByOp[i];
            m_stats.interruptBits += d.interruptBits;
            m_stats.unpacks += d.unpacks;
            m_stats.unpackBytes += d.unpackBytes;
            m_stats.mpgs += d.mpgs;
            m_stats.mpgBytes += d.mpgBytes;
            m_stats.mscals += d.mscals;
            m_stats.programChanges += d.programChanges;
            m_stats.programMemoHits += d.programMemoHits;
            m_stats.planTasks += d.planTasks;
            for (uint32_t i = 0; i < kVifGuardCount; ++i)
                m_stats.guards[i] += d.guards[i];
            m_decoded = DecodeCounts{};
        }
        const uint64_t refs = m_stats.refNs - m_kickRefBefore, sinks = m_stats.sinkNs - m_kickSinkBefore;
        if (m_planning)
        {
            m_stats.planNs += m_kickDecodeTicks;
            m_stats.walkNs += m_kickDecodeTicks + m_kickExecTicks - std::min(m_kickExecTicks, refs + sinks);
            if (m_execGuard != kVifGuardNone)
            {
                m_guard = m_execGuard;
                m_guardText = m_execGuardText;
                ++m_stats.guards[m_execGuard];
            }
            m_planning = false;
        }
        else
            m_stats.walkNs += (nowNs() - m_kickStart) - refs - sinks;
        m_calNs1 = clockNs();
        m_calTicks1 = __rdtsc();
    }

    bool Vif1Reader::kickDecode(const KickView &k, const RamView &ram, uint32_t mxcsr, Path1Sink &sink)
    {
        const uint64_t start = nowNs();
        // The stream as ranges: each DMA tag's upper 8 bytes (TTE), then its payload. The decoder is a small state
        // machine over them, so a code whose data starts in the next range (a code in a DMA tag) continues there.
        struct Walk final : WalkVisitor
        {
            Vif1Reader *self;
            const KickView *k;
            const RamView *ram;
            uint32_t mxcsr;
            Path1Sink *sink;
            bool tte;
            bool plan = false; // (R3) the kick is decoded into m_ops (Vif1Reader::executePlan runs it)
            bool stopped = false;
            // The code in progress.
            uint32_t code = 0, codeAt = 0;
            uint8_t partial[4] = {};
            uint32_t partialFill = 0;
            uint32_t left = 0;     // data bytes still to come
            enum Dest : uint8_t { None, Data, Micro, Mask, Row, Col, View } dest = None;
            uint32_t destAt = 0;   // byte offset in the destination (VU memory wraps at 16 KB)
            uint32_t viewFirst = 0, viewCount = 0; // dest View: the UNPACK's quadwords
            uint32_t offset = 0;   // stream offset of the next byte
            const void *owner = nullptr; // (way B2) the kept mesh whose bytes bytes() is given (record()), or null

            void bytes(const uint8_t *p, uint32_t n)
            {
                uint32_t at = 0;
                while (at < n && !stopped)
                {
                    if (left)
                    {
                        if (dest == View)
                        {
                            // All of its data in this range: a view. Otherwise copied as before.
                            if (n - at >= left)
                            {
                                if (plan)
                                    self->planView(viewFirst, viewCount, p + at, owner);
                                else
                                    self->addView(viewFirst, viewCount, p + at, owner);
                                at += left;
                                offset += left;
                                left = 0;
                                continue;
                            }
                            if (plan)
                                self->planData(viewFirst, viewCount, 1u);
                            else
                            {
                                ++self->m_stats.viewsCopiedInstead;
                                self->materialiseOverlap(viewFirst, viewCount);
                            }
                            dest = Data;
                            destAt = viewFirst * 16u;
                        }
                        const uint32_t take = std::min(left, n - at);
                        sinkData(p + at, take);
                        at += take;
                        offset += take;
                        left -= take;
                        continue;
                    }
                    // Assemble the next code word.
                    const uint32_t take = std::min(4u - partialFill, n - at);
                    std::memcpy(partial + partialFill, p + at, take);
                    partialFill += take;
                    at += take;
                    offset += take;
                    if (partialFill < 4u)
                        continue;
                    partialFill = 0;
                    std::memcpy(&code, partial, 4);
                    codeAt = offset - 4u;
                    decode();
                }
            }

            void sinkData(const uint8_t *p, uint32_t n)
            {
                switch (dest)
                {
                case Data:
                {
                    if (plan)
                    {
                        self->planBytes(p, n, destAt);
                        destAt = (destAt + n) & 0x3FFFu;
                        break;
                    }
                    uint32_t done = 0;
                    while (done < n)
                    {
                        const uint32_t room = std::min(n - done, 0x4000u - destAt);
                        std::memcpy(self->m_data.data() + destAt, p + done, room);
                        done += room;
                        destAt = (destAt + room) & 0x3FFFu;
                    }
                    break;
                }
                case Micro:
                {
                    const uint32_t room = destAt < 0x4000u ? std::min(n, 0x4000u - destAt) : 0u;
                    if (room)
                        std::memcpy(self->m_micro.data() + destAt, p, room);
                    destAt += n;
                    break;
                }
                case Mask:
                    std::memcpy(reinterpret_cast<uint8_t *>(&self->m_vif.mask) + destAt, p, n);
                    destAt += n;
                    break;
                case Row:
                    std::memcpy(reinterpret_cast<uint8_t *>(self->m_vif.row) + destAt, p, n);
                    destAt += n;
                    break;
                case Col:
                    std::memcpy(reinterpret_cast<uint8_t *>(self->m_vif.col) + destAt, p, n);
                    destAt += n;
                    break;
                default:
                    break;
                }
            }

            void stop(uint32_t g, const char *what)
            {
                self->guard(g, *k, codeAt, code, what);
                stopped = true;
            }

            void decode()
            {
                Vif1Reader &r = *self;
                VifRegs &v = r.m_vif;
                const uint8_t op = (code >> 24) & 0x7Fu;
                const uint32_t imm = code & 0xFFFFu, num = (code >> 16) & 0xFFu;
                ++r.m_decoded.codes;
                ++r.m_decoded.codesByOp[op];
                if (code & 0x80000000u)
                    ++r.m_decoded.interruptBits;
                const bool fc = static_cast<int64_t>(k->cycle) == r.m_faultCycle;
                dest = None;
                destAt = 0;
                switch (op)
                {
                case 0x00: // NOP
                case 0x07: // MARK (the reader keeps no MARK register)
                case 0x10: // FLUSHE
                case 0x11: // FLUSH
                case 0x13: // FLUSHA: every run is complete before the next code, as in the runtime
                    return;
                case 0x01: v.cycle = imm; return;
                case 0x02:
                    v.ofst = imm & 0x3FFu;
                    v.tops = v.base & 0x3FFu;
                    if (!(r.m_fault == VifFault::OffsetDbf && fc))
                        v.dbf = false;
                    return;
                case 0x03: v.base = imm & 0x3FFu; return;
                case 0x04: v.itops = imm & 0x3FFu; return;
                case 0x05: v.mode = imm & 3u; return;
                case 0x20: dest = Mask; left = 4; return;
                case 0x30: dest = Row; left = 16; return;
                case 0x31: dest = Col; left = 16; return;
                case 0x4A: // MPG
                {
                    dest = Micro;
                    destAt = imm * 8u;
                    left = (num ? num : 256u) * 8u;
                    ++r.m_decoded.mpgs;
                    r.m_decoded.mpgBytes += left;
                    r.m_programDirty = true;
                    if (r.m_fault == VifFault::DropMpg && fc && r.m_faultMpg++ == r.m_faultN)
                        dest = None;
                    return;
                }
                case 0x14: // MSCAL
                {
                    v.top = v.tops & 0x3FFu;
                    v.itop = v.itops & 0x3FFu;
                    if (!(r.m_fault == VifFault::TopsSwap && fc))
                    {
                        v.tops = v.dbf ? (v.base & 0x3FFu) : ((v.base + v.ofst) & 0x3FFu);
                        v.dbf = !v.dbf;
                    }
                    ++r.m_decoded.mscals;
                    const bool skip = r.m_fault == VifFault::SkipMscal && fc && r.m_faultMscal++ == r.m_faultN;
                    if (!skip && !(plan ? r.planRun(*k, imm * 8u, codeAt) : r.runProgram(*k, imm * 8u, codeAt, mxcsr, *sink)))
                        stopped = true;
                    ++r.m_mscalInKick;
                    return;
                }
                default:
                    break;
                }
                if ((op & 0x60u) == 0x60u)
                {
                    // UNPACK: only V4-32 (vn 3, vl 0), unmasked, CL = WL, mode 0.
                    if ((op & 0x1Fu) != 0x0Cu || (op & 0x10u) || (v.cycle & 0xFFu) != ((v.cycle >> 8) & 0xFFu) || (v.mode & 3u) != 0u)
                    {
                        stop(kVifGuardUnpack, "UNPACK other than V4-32, unmasked, CL = WL, mode 0");
                        return;
                    }
                    const uint32_t n = num ? num : 256u;
                    uint32_t addr = (imm & 0x3FFu) + ((imm & 0x8000u) ? v.tops : 0u);
                    if (r.m_fault == VifFault::UnpackDest && fc)
                        ++addr;
                    addr &= 0x3FFu;
                    left = n * 16u;
                    // (Way B5) Also the skin program's input (VU memory 512 on, without TOPS) when its triangles go to the
                    // GPU, so that its blocks in a kept mesh are named.
                    if (r.m_viewsOn && addr + n <= 0x400u &&
                        ((imm & 0x8000u) ? addr >= 0x100u : addr >= 0x200u && ((r.m_options.gpuPrograms >> rc::vu1::kSkin) & 1u)))
                    {
                        dest = View;
                        viewFirst = addr;
                        viewCount = n;
                    }
                    else
                    {
                        const bool counted = r.m_viewsOn && (imm & 0x8000u);
                        if (plan)
                            r.planData(addr, n, counted ? 1u : 0u);
                        else
                        {
                            if (counted)
                                ++r.m_stats.viewsCopiedInstead;
                            if (!r.m_views.empty())
                                r.materialiseOverlap(addr, n);
                        }
                        dest = Data;
                        destAt = addr * 16u;
                    }
                    ++r.m_decoded.unpacks;
                    r.m_decoded.unpackBytes += left;
                    return;
                }
                stop(kVifGuardCode, "a VIF code the reader does not implement");
            }

            // A draw the game recorded itself: what its packet's codes would have done.
            void record(const rc::rd::draw3d::Record &r, const rc::rd::draw3d::Frame &f, uint32_t at) override
            {
                if (stopped)
                    return;
                const auto step = [&](uint32_t c, uint32_t where)
                {
                    code = c;
                    codeAt = at + where;
                    decode();
                };
                switch (r.kind)
                {
                case rc::rd::draw3d::Kind::State:
                    step(0x01000404u, 0u);                            // STCYCL 4, 4
                    step(0x6C008000u | (r.bytes / 16u) << 16, 4u);    // UNPACK to the input buffer
                    offset = at + 8u;
                    bytes(f.bytes.data() + r.data, r.bytes);
                    step(0x14000000u | r.entry / 8u, r.runAt);        // MSCAL
                    break;
                case rc::rd::draw3d::Kind::Mesh:
                case rc::rd::draw3d::Kind::Draw:
                {
                    const uint8_t *data = r.kind == rc::rd::draw3d::Kind::Draw ? f.bytes.data() + r.data : r.mesh->bytes.data();
                    owner = r.kind == rc::rd::draw3d::Kind::Mesh && r.mesh->serial ? r.mesh.get() : nullptr;
                    for (const rc::rd::draw3d::Mesh::Step &s : r.mesh->steps)
                    {
                        step(s.code, s.at);
                        if (stopped)
                            return;
                        offset = at + s.at + 4u;
                        if (s.bytes)
                            bytes(data + s.data, s.bytes);
                    }
                    break;
                }
                case rc::rd::draw3d::Kind::None:
                    break;
                }
                offset = at + r.streamBytes;
                owner = nullptr;
            }

            bool present(const WalkRange &w) const
            {
                if (!ram->present || !w.bytes)
                    return true;
                const uint32_t first = RamView::pageOf(w.physAddr, w.scratch), last = RamView::pageOf(w.physAddr + w.bytes - 1u, w.scratch);
                for (uint32_t page = first; page <= last; ++page)
                    if (!ram->has(page))
                        return false;
                return true;
            }

            void range(const WalkRange &w) override
            {
                if (stopped || (w.isTag && !tte) || !w.bytes)
                    return;
                if (!present(w))
                {
                    codeAt = offset;
                    stop(kVifGuardPage, "a range on a page the RAM view does not hold");
                    return;
                }
                if (w.isTag)
                    bytes(w.data + 8, 8);
                else
                    bytes(w.data, w.bytes);
            }
        } walk;
        walk.self = this;
        walk.k = &k;
        walk.ram = &ram;
        walk.mxcsr = mxcsr;
        walk.sink = &sink;
        walk.tte = k.tte;
        walk.plan = m_planning;
        const WalkResult wr = walkChain(k, ram, &walk, m_options.streamHash);
        if (!walk.stopped && (wr.absentPageReads || wr.untranslatable))
            walk.stop(kVifGuardPage, "the walk read a page the RAM view does not hold");
        if (!walk.stopped && (walk.left || walk.partialFill))
        {
            walk.codeAt = walk.offset;
            walk.stop(kVifGuardTruncated, walk.left ? "a code's data cut by the end of the stream" : "bytes left after the last code");
        }
        if (m_planning)
        {
            // What the decoder did not reach (a guard stopped it) is not in the plan; the plan ends here.
            pushOp({Op::End, 0, 0, 0, 0, 0, 0, 0, -1, nullptr});
            if (m_planTasks)
                m_pool->close();
            m_kickDecodeTicks = nowNs() - start;
        }
        else if (!m_views.empty())
            materialise(kViewEnd); // the RAM view is only the kick's
        return !walk.stopped;
    }
}
