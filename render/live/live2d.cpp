#include "live2d.h"

#include "../tex/gs_layout.h"
#include "../vif/fast_pool.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace rc::live
{
    using namespace rc::rec;
    using namespace rc::rd;

    void appendList(DrawList &to, const DrawList &from, bool persistentOnly)
    {
        for (const DrawCmd &c : from.cmds)
        {
            if (persistentOnly && c.op != kOpTexture && c.op != kOpImageBlit)
                continue;
            DrawCmd &n = to.add(c.op, from.data(c), c.payloadBytes);
            const uint32_t offset = n.payloadOffset;
            n = c;
            n.payloadOffset = offset;
        }
    }

    // --- Mailbox -------------------------------------------------------------------------------------------------
    void Mailbox::push(Published &&p)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_pushed;
        m_queue.push_back(std::move(p));
        while (m_queue.size() > kMaxPending)
        {
            // The presenter is behind (a minimised window, a stall): the oldest list's draws are of a picture nobody will
            // see, but its TEXTURE commands name generations later lists rely on and its uploads stay in the targets.
            Published &oldest = m_queue.front();
            Published &next = m_queue[1];
            DrawList merged;
            appendList(merged, oldest.list, true);
            const uint32_t shift = static_cast<uint32_t>(merged.cmds.size());
            appendList(merged, next.list);
            next.list = std::move(merged);
            for (uint32_t &r : next.k2Ranges)
                r += shift;
            m_queue.pop_front();
            ++m_stripped;
        }
    }

    void Mailbox::take(std::vector<Published> &out)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (Published &p : m_queue)
            out.push_back(std::move(p));
        m_queue.clear();
    }

    // --- Reader ----------------------------------------------------------------------------------------------------
    namespace
    {
        FrameReader::Options readerOptions(bool fast, bool views, unsigned workers, bool pipeline, unsigned planThread, bool subpixel)
        {
            FrameReader::Options o;
            o.fast = fast;
            o.views = views;
            o.workers = fast ? workers : 0u;
            o.pipeline = fast && pipeline;
            o.planThread = static_cast<uint8_t>(planThread);
            o.gif.cullOffscreen = true;
            o.gif.cullKeepsSubpixel = subpixel;
            o.gif.path1Prims = true;   // (step 8 batch 4) K2 is drawn
            o.gif.frameUploads = true; // uploads into the frame buffers, in order with the draws
            return o;
        }
    }

    Reader::Reader(Mailbox &box, bool live, bool fast, bool views, unsigned workers, bool pipeline, unsigned planThread, bool subpixel)
        : m_box(box), m_frame(readerOptions(fast, views, workers, pipeline, planThread, subpixel)), m_live(live)
    {
        if (live)
            m_frame.startLive();
    }

    void Reader::open(const FileInfo &info)
    {
        m_frame.open(info);
        if (info.header.height)
            m_height = info.header.height;
    }

    void Reader::keyframe(const Keyframe &kf)
    {
        // Live: only a save-state load sends one (the capture's live keyframe). Off-line: the dump's, as the frame
        // reader and FrameBlit take them (the first, and one after a load).
        m_frame.keyframe(kf);
    }

    void Reader::cycleBegin(uint64_t cycle)
    {
        m_cycleNs = 0.0;
        m_frame.cycleBegin(cycle);
    }

    void Reader::hw(uint32_t address, uint32_t width, uint64_t value, uint32_t callerRa)
    {
        m_frame.hw(address, width, value, callerRa);
    }

    void Reader::kick(const KickView &k, const RamView &ram)
    {
        const Clock::time_point t0 = Clock::now();
        const uint64_t guarded = m_frame.stats().guardedKicks;
        m_frame.kick(k, ram);
        const double ns = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
        m_cycleNs += ns;
        if (k.channel == 1u)
        {
            ++m_stats.path1Kicks;
            ++m_window.path1Kicks;
            m_stats.path1Ns += ns;
            m_window.path1Ns += ns;
            m_stats.maxPath1Ns = std::max(m_stats.maxPath1Ns, ns);
            m_window.maxPath1Ns = std::max(m_window.maxPath1Ns, ns);
            if (m_frame.stats().guardedKicks != guarded)
            {
                ++m_stats.guarded;
                ++m_window.guarded;
                if (m_live && m_stats.guarded <= 5u)
                    std::fprintf(stderr, "[vk-native] cycle %llu: a guard stopped a VIF1 kick: %s\n",
                                 static_cast<unsigned long long>(k.cycle), m_frame.guardText().c_str());
            }
        }
        else if (k.channel == 2u)
        {
            ++m_stats.path3Kicks;
            ++m_window.path3Kicks;
        }
    }

    void Reader::cycleEnd(const CycleInfo &info, const uint8_t *refRgba)
    {
        const Clock::time_point t0 = Clock::now();
        m_frame.cycleEnd(info, refRgba);
        Published p;
        p.cycle = info.end.cycle;
        p.dispfb2 = info.end.dispfb2;
        p.fbp = static_cast<uint32_t>(info.end.dispfb2 & 0x1FFu);
        p.width = 640u;
        p.height = info.end.refHeight ? info.end.refHeight : m_height;
        p.list = m_frame.list();
        p.k2Ranges = m_frame.path1Ranges();
        if (m_sink)
            m_sink(p.cycle, p.list, static_cast<uint32_t>(p.k2Ranges.size() / 2u));
        m_cycleNs += static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
        p.readerMs = m_cycleNs / 1e6;
        m_box.push(std::move(p));
        ++m_stats.cycles;
        ++m_window.cycles;
        m_stats.ns += m_cycleNs;
        m_window.ns += m_cycleNs;
        m_stats.maxCycleNs = std::max(m_stats.maxCycleNs, m_cycleNs);
        m_window.maxCycleNs = std::max(m_window.maxCycleNs, m_cycleNs);
        if (m_reportEvery)
        {
            m_windowMs.push_back(static_cast<float>(m_cycleNs / 1e6));
            m_allMs.push_back(static_cast<float>(m_cycleNs / 1e6));
        }
        if (m_reportEvery && m_window.cycles >= m_reportEvery)
        {
            const Stats &w = m_window;
            std::fprintf(stderr,
                         "[vk-native] cycles %llu-%llu: reader %.2f ms a cycle on %s (largest %.2f); VIF1 kicks %llu, %.2f ms each "
                         "(largest %.2f); PATH3 kicks %llu; guarded %llu\n",
                         static_cast<unsigned long long>(m_windowFirst), static_cast<unsigned long long>(info.end.cycle), w.ns / w.cycles / 1e6, m_threadName,
                         w.maxCycleNs / 1e6, static_cast<unsigned long long>(w.path1Kicks), w.path1Kicks ? w.path1Ns / w.path1Kicks / 1e6 : 0.0,
                         w.maxPath1Ns / 1e6, static_cast<unsigned long long>(w.path3Kicks), static_cast<unsigned long long>(w.guarded));
            std::fprintf(stderr, "[vk-native] cycles %llu-%llu: %s\n", static_cast<unsigned long long>(m_windowFirst),
                         static_cast<unsigned long long>(info.end.cycle), stagesLine(m_vifWindow, m_frameWindow, m_poolWindow, w.cycles, m_windowMs).c_str());
            m_vifWindow = m_frame.vif().stats();
            m_frameWindow = m_frame.stats();
            if (const rc::rd::FastPool *pool = m_frame.vif().pool())
            {
                const rc::rd::FastPool::Stats &ps = pool->stats();
                const uint64_t now[6] = {ps.tasks, ps.taken, ps.waited, ps.own, ps.timeouts, ps.cancelled};
                std::copy(now, now + 6, m_poolWindow);
            }
            m_windowMs.clear();
            m_window = Stats{};
            m_windowFirst = info.end.cycle + 1u;
        }
    }

    std::string Reader::stagesLine(const rc::rd::Vif1Reader::Stats &vb, const rc::rd::FrameReader::Stats &fb, const uint64_t *pb, uint64_t cycles,
                                   std::vector<float> &ms) const
    {
        // Per cycle. The VIF1 reader's times are TSC ticks; its split between the references and its sink (the GIF
        // reader, or the pipeline's queue) is sampled (one sink call in eight). With the pipeline the VIF thread's parts
        // and the GIF reader's run side by side: "kick" is what the cycle waits for.
        const rc::rd::Vif1Reader::Stats &v = m_frame.vif().stats();
        const rc::rd::FrameReader::Stats &f = m_frame.stats();
        const double n = cycles ? static_cast<double>(cycles) : 1.0, t = m_frame.vif().nsPerTick() / 1e6;
        std::sort(ms.begin(), ms.end());
        const auto pct = [&](double q) { return ms.empty() ? 0.0 : static_cast<double>(ms[std::min(ms.size() - 1, static_cast<size_t>(q * static_cast<double>(ms.size())))]); };
        char line[1024];
        int at = std::snprintf(line, sizeof line, "stages, ms a cycle: cycle median %.2f, 95th percentile %.2f, 99th %.2f; VIF walk %.2f (plan %.2f), "
                               "references %.2f (", pct(0.5), pct(0.95), pct(0.99), static_cast<double>(v.walkNs - vb.walkNs) * t / n,
                               static_cast<double>(v.planNs - vb.planNs) * t / n, static_cast<double>(v.refNs - vb.refNs) * t / n);
        bool first = true;
        for (uint32_t p = 0; p < rc::rd::kVu1ProgramCount; ++p)
            if (v.refNsByProgram[p] != vb.refNsByProgram[p])
            {
                at += std::snprintf(line + at, sizeof line - static_cast<size_t>(at), "%s%s %.2f", first ? "" : ", ", rc::rd::vu1Program(p).name,
                                    static_cast<double>(v.refNsByProgram[p] - vb.refNsByProgram[p]) * t / n);
                first = false;
            }
        at += std::snprintf(line + at, sizeof line - static_cast<size_t>(at), "), sink %.2f", static_cast<double>(v.sinkNs - vb.sinkNs) * t / n);
        if (f.pipeKicks != fb.pipeKicks)
            at += std::snprintf(line + at, sizeof line - static_cast<size_t>(at),
                                "; pipeline: kick %.2f, the plan's decoding beside the runs %.2f, this thread waiting for the VIF thread %.2f (%.0f sleeps), "
                                "the GIF reader's triangles %.2f, packets %.2f, scopes %.2f; %.2f MB of events",
                                static_cast<double>(f.pipeNs - fb.pipeNs) / 1e6 / n, static_cast<double>(f.pipeDecodeNs - fb.pipeDecodeNs) / 1e6 / n,
                                static_cast<double>(f.pipeWaitNs - fb.pipeWaitNs) / 1e6 / n, static_cast<double>(f.pipeSleeps - fb.pipeSleeps) / n,
                                static_cast<double>(f.pipeTriangleTicks - fb.pipeTriangleTicks) * t / n,
                                static_cast<double>(f.pipePacketTicks - fb.pipePacketTicks) * t / n,
                                static_cast<double>(f.pipeScopeTicks - fb.pipeScopeTicks) * t / n,
                                static_cast<double>(f.pipeBytes - fb.pipeBytes) / 1048576.0 / n);
        if (const rc::rd::FastPool *pool = m_frame.vif().pool())
        {
            const rc::rd::FastPool::Stats &ps = pool->stats();
            const rc::shape::FastCounts fc = v.fast.total(), fcb = vb.fast.total();
            at += std::snprintf(line + at, sizeof line - static_cast<size_t>(at),
                                "; workers %u: %.0f tasks a cycle, %.0f taken (%.0f after a wait), %.0f the reader's own, %.0f timed out, %.0f other input, "
                                "%.1f other constants; %.0f of %.0f fast runs used a worker's result",
                                pool->workers(), static_cast<double>(ps.tasks - pb[0]) / n, static_cast<double>(ps.taken - pb[1]) / n,
                                static_cast<double>(ps.waited - pb[2]) / n, static_cast<double>(ps.own - pb[3]) / n,
                                static_cast<double>(ps.timeouts - pb[4]) / n, static_cast<double>(ps.cancelled - pb[5]) / n,
                                static_cast<double>(fc.preRejected - fcb.preRejected) / n, static_cast<double>(fc.preRuns - fcb.preRuns) / n,
                                static_cast<double>(fc.runs - fcb.runs) / n);
        }
        return line;
    }

    std::string Reader::totalStagesLine()
    {
        const uint64_t none[6] = {};
        return stagesLine(rc::rd::Vif1Reader::Stats{}, rc::rd::FrameReader::Stats{}, none, m_stats.cycles, m_allMs);
    }

    // --- Presenter -------------------------------------------------------------------------------------------------
    Presenter::~Presenter() { destroy(); }

    bool Presenter::create(const Options &o, std::string *why)
    {
        m_opt = o;
        Gs2dVk::Options vo;
        vo.blend = o.blend;
        vo.scaled = o.scaled;
        // (Vulkan R4) The enhanced picture blends by fixed function unless the read was asked for: the exact blend's
        // barriers go by the GS pixels a primitive may touch, and at a larger size neighbouring triangles share those
        // (a barrier a triangle: 2,500 a frame on level 18, 56 ms of GPU). Fixed function is within a level a layer of
        // the GS's rule (divergence D-2D-1), which the enhanced picture does not promise anyway.
        if (o.scaled && o.blend == Gs2dVk::kBlendAuto)
            vo.blend = Gs2dVk::kBlendFixed;
        m_vk.setOptions(vo);
        if (!m_vk.create(why))
            return false;
        // The targets start as GS memory does at reset: zero (alpha 0), Z 0.
        const std::vector<uint32_t> zero(static_cast<size_t>(Gs2dVk::kWidth) * Gs2dVk::kHeight, 0u);
        if (!m_vk.seed(0u, zero.data(), zero.data()) || !m_vk.seed(1u, zero.data(), zero.data()))
        {
            if (why)
                *why = "seeding the targets failed";
            m_vk.destroy();
            return false;
        }
        m_created = true;
        return true;
    }

    bool Presenter::seedFromMemory(const uint8_t *mem, uint32_t bytes)
    {
        if (!m_created || !mem || bytes < kGsMemBytes)
            return false;
        const LayoutTables &lt = layoutTables();
        const uint32_t w = Gs2dVk::kWidth, h = Gs2dVk::kHeight;
        std::vector<uint32_t> planes[2], z(static_cast<size_t>(w) * h);
        for (uint32_t t = 0; t < 2; ++t)
        {
            planes[t].resize(static_cast<size_t>(w) * h);
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x)
                    std::memcpy(&planes[t][y * w + x], mem + (gsAddr32(lt, t ? 0x50u * 32u : 0u, 10u, x, y) & (kGsBytes - 1u)), 4);
        }
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x)
            {
                uint32_t v;
                std::memcpy(&v, mem + (gsAddrZ32(lt, 0xa0u * 32u, 10u, x, y) & (kGsBytes - 1u)), 4);
                z[y * w + x] = v & 0xFFFFFFu;
            }
        // seed() writes the depth with each target: the second call leaves the Z plane as read.
        return m_vk.seed(0u, planes[0].data(), z.data()) && m_vk.seed(1u, planes[1].data(), z.data());
    }

    void Presenter::destroy()
    {
        if (!m_created)
            return;
        rhi_wait_idle();
        m_vk.destroy();
        m_created = false;
    }

    void Presenter::fillView(View &v) const
    {
        v.texWidth = m_vk.targetWidth();
        v.texHeight = m_vk.targetHeight();
        v.scaleX = m_vk.scaleX();
        v.scaleY = m_vk.scaleY();
        v.pictureWidth = static_cast<float>(v.width) * v.scaleX;
        v.pictureHeight = static_cast<float>(v.height) * v.scaleY;
    }

    // (Vulkan R4, scaled) The scale the request asks for, as the GL path computes it (NOTES "Window-based render
    // resolution and anti-aliasing"): the picture's size in the window times the supersampling factor over the PS2
    // picture's 640 x lines, per axis, at least 1. True when the targets were made again.
    bool Presenter::applyRequest(RhiCommandList cl, const Request &request)
    {
        if (!request.width || !request.height)
            return false;
        const float k = std::clamp(request.supersample, 1.0f, 4.0f);
        const float sx = std::max(1.0f, static_cast<float>(request.width) * k / 640.0f);
        const float sy = std::max(1.0f, static_cast<float>(request.height) * k / static_cast<float>(std::max(m_lines, 1u)));
        if (sx != m_wantX || sy != m_wantY)
        {
            m_wantX = sx;
            m_wantY = sy;
            m_wantFrames = 0;
        }
        ++m_wantFrames;
        if (m_scaleApplied && (m_wantFrames < 3u || (sx == m_appliedX && sy == m_appliedY)))
            return false;
        m_appliedX = sx;
        m_appliedY = sy;
        const uint32_t oldW = m_vk.targetWidth(), oldH = m_vk.targetHeight();
        if (!m_vk.setScale(cl, sx, sy))
        {
            if (!m_scaleApplied)
                std::fprintf(stderr, "[vk-native] render scale %.4f x %.4f: the targets could not be made\n", sx, sy);
            m_scaleApplied = true;
            return false;
        }
        std::fprintf(stderr, "[vk-native] render scale %.4f x %.4f (%s): picture %ux%u for 640x%u PS2 pixels, supersampling %.2f an axis, targets %ux%u\n",
                     m_vk.scaleX(), m_vk.scaleY(), !m_scaleApplied ? "start" : "window changed, targets resampled", request.width, request.height, m_lines,
                     k, m_vk.targetWidth(), m_vk.targetHeight());
        m_scaleApplied = true;
        return oldW != m_vk.targetWidth() || oldH != m_vk.targetHeight();
    }

    Presenter::View Presenter::record(RhiCommandList cl, std::vector<Published> &lists, const Request *request)
    {
        if (!m_created)
            return m_view;
        ++m_stats.frames;
        ++m_window.frames;
        const uint32_t slot = rhi_frame_slot();
        m_sample = GpuSample{};
        if (m_stamped[slot])
        {
            // This slot's last lists are done (rhi_wait_frame recycled it): their GPU time, and K2's (U3).
            m_stamped[slot] = false;
            uint64_t ns[RHI_MAX_TIMESTAMPS] = {};
            const uint32_t n = rhi_read_timestamps(ns, RHI_MAX_TIMESTAMPS);
            if (n >= 2u && ns[0] && ns[1] >= ns[0])
            {
                const double ms = static_cast<double>(ns[1] - ns[0]) / 1e6;
                m_sample.fresh = true;
                m_sample.listsMs = ms;
                m_sample.lists = std::max(1u, m_slotLists[slot]);
                for (Stats *s : {&m_stats, &m_window})
                {
                    ++s->gpuSamples;
                    s->gpuMs += ms;
                    s->maxGpuMs = std::max(s->maxGpuMs, ms);
                }
            }
            double frameK2 = 0.0;
            uint32_t timed = 0;
            for (uint32_t k = 0; k < m_k2Stamps[slot]; ++k)
            {
                const uint32_t b = 2u + 2u * k, e = b + 1u;
                if (e >= n || !ns[b] || ns[e] < ns[b])
                    continue;
                const double ms = static_cast<double>(ns[e] - ns[b]) / 1e6;
                frameK2 += ms;
                ++timed;
                for (Stats *s : {&m_stats, &m_window})
                {
                    ++s->k2KicksTimed;
                    s->k2Ms += ms;
                    s->maxK2KickMs = std::max(s->maxK2KickMs, ms);
                }
            }
            if (timed)
                for (Stats *s : {&m_stats, &m_window})
                {
                    ++s->k2FramesTimed;
                    s->k2FrameMs += frameK2;
                    s->maxK2FrameMs = std::max(s->maxK2FrameMs, frameK2);
                }
            m_k2Stamps[slot] = 0;
            if (n > kPresentStamp + 1u && ns[kPresentStamp] && ns[kPresentStamp + 1u] >= ns[kPresentStamp])
            {
                const double ms = static_cast<double>(ns[kPresentStamp + 1u] - ns[kPresentStamp]) / 1e6;
                m_sample.presentMs = ms;
                for (Stats *s : {&m_stats, &m_window})
                {
                    ++s->presentSamples;
                    s->presentMs += ms;
                    s->maxPresentMs = std::max(s->maxPresentMs, ms);
                }
            }
        }
        if (m_opt.scaled && request)
        {
            // (Vulkan R4) The texture filter options for this frame's lists, and the targets at the size asked for:
            // made again between two lists, before this frame's.
            Gs2dVk::Options vo = m_vk.options();
            vo.overlayFilter = request->overlayFilter;
            vo.worldFilter = request->worldFilter;
            m_vk.setOptions(vo);
            if (!lists.empty())
                m_lines = lists.back().height ? lists.back().height : m_lines;
            if (applyRequest(cl, *request) && m_view.valid)
            {
                // the picture shown is the resampled one until the next list
                m_view.texture = m_vk.sampleTarget(cl, m_viewTarget);
                fillView(m_view);
            }
        }
        if (lists.empty())
            return m_view;
        ++m_stats.framesWithLists;
        ++m_window.framesWithLists;
        m_stats.lists += lists.size();
        m_window.lists += lists.size();
        const DrawList *one = &lists.front().list;
        const std::vector<uint32_t> *ranges = &lists.front().k2Ranges;
        if (lists.size() > 1u)
        {
            m_merged.clear();
            m_ranges.clear();
            for (const Published &p : lists)
            {
                const uint32_t shift = static_cast<uint32_t>(m_merged.cmds.size());
                appendList(m_merged, p.list);
                for (uint32_t r : p.k2Ranges)
                    m_ranges.push_back(r + shift);
            }
            one = &m_merged;
            ranges = &m_ranges;
        }
        if (m_vk.record(*one, cl, m_opt.timestamps, ranges))
        {
            m_stamped[slot] = m_opt.timestamps && rhi_timestamps_supported();
            m_slotLists[slot] = static_cast<uint32_t>(lists.size());
            const Gs2dVk::ListStats &l = m_vk.lastList();
            m_k2Stamps[slot] = m_stamped[slot] ? l.rangeStamps : 0u;
            for (Stats *s : {&m_stats, &m_window})
            {
                s->readPrims += l.readPrims;
                s->barriers += l.barriers;
                s->draws += l.draws;
                s->k2KicksUntimed += l.rangesUnstamped;
            }
        }
        else
        {
            ++m_stats.failures;
            ++m_window.failures;
        }

        const Published &last = lists.back();
        View v;
        v.cycle = last.cycle;
        v.width = last.width;
        v.height = last.height;
        if (last.fbp != 0x0u && last.fbp != 0x50u)
        {
            ++m_stats.otherFbp; // drawn as Gs2dVk's plan does: FBP 0x50 is target 1, anything else target 0
            ++m_window.otherFbp;
        }
        m_viewTarget = last.fbp == 0x50u ? 1u : 0u;
        v.texture = m_vk.sampleTarget(cl, m_viewTarget);
        fillView(v);
        v.valid = v.texture.id != 0u;
        m_view = v;
        return m_view;
    }

    bool Presenter::readShown(std::vector<uint8_t> &rgba, uint32_t *width, uint32_t *height)
    {
        if (!m_view.valid)
            return false;
        // The picture's part of the target: 640 x height, or scaled its host pixels.
        const uint32_t tw = m_vk.targetWidth(), th = m_vk.targetHeight();
        const uint32_t w = std::min(tw, static_cast<uint32_t>(std::lround(m_view.pictureWidth)));
        const uint32_t h = std::min(th, static_cast<uint32_t>(std::lround(m_view.pictureHeight)));
        const size_t bytes = static_cast<size_t>(w) * h * 4u;
        std::vector<uint32_t> words;
        if (!w || !h || !m_vk.readColour(m_viewTarget, words) || words.size() < static_cast<size_t>(tw) * h)
            return false;
        rgba.resize(bytes);
        for (uint32_t y = 0; y < h; ++y)
            std::memcpy(rgba.data() + static_cast<size_t>(y) * w * 4u, words.data() + static_cast<size_t>(y) * tw, w * 4u);
        if (width)
            *width = w;
        if (height)
            *height = h;
        // readColour left the target in COPY_SRC: back to SHADER_READ for the next present.
        RhiCommandList cl = rhi_begin_commands();
        m_vk.sampleTarget(cl, m_viewTarget);
        rhi_submit(cl);
        rhi_wait_idle();
        return true;
    }
}
