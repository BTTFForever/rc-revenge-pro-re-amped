#include "live_host.h"

#include "../../platform/vr.h"
#include "../shape/fast_run.h"
#include "runtime/ps2_check_log.h"

#include "kick_queue.h"
#include "live2d.h"

#include "../frame/dlst.h"
#include "../record/capture.h"
#include "../../tools/rc_replay/png.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace rc::live
{
    namespace
    {
        // (R3b) The thread that decodes a planned kick, by the processors there are (measured: NOTES "Vulkan R3").
        unsigned kDefaultPlanThread(unsigned processors) { return processors >= 8u ? 2u : 1u; }
    }

    namespace
    {
        struct Host
        {
            Mailbox box;
            std::unique_ptr<Reader> reader;
            std::unique_ptr<KickQueue> queue; // (P2 step 9 batch 6) the reader's thread; null with RC_VK_READER_THREAD=0
            std::unique_ptr<Presenter> presenter;
            bool gpu = false;
            bool enhanced = true; // (Vulkan R4) RC_VK_RESOLUTION is not native
            bool positions = false; // (sub-pixel positions) the channel is on: enhanced, fast reader, RC_VK_SUBPIXEL not 0
            bool dropStale = true; // (stale lists) Presenter::Options::dropSuperseded; RC_VK_DROP_STALE=0 turns it off
            std::vector<Published> pending;
            std::string shotDir;
            std::vector<uint64_t> shotAt; // sorted
            bool shotDue = false;
            uint32_t shotWaits = 0;
            uint64_t shots = 0;
            uint64_t reportEvery = 600, reportFrames = 0; // the presenter's periodic line (RC_VK_NATIVE_REPORT, in frames with lists)
            uint64_t windowFirstCycle = 0;
        };
        Host *g_host = nullptr;

        bool on(const char *name, const char *value)
        {
            const char *v = std::getenv(name);
            return v && std::string_view(v) == value;
        }
    }

    bool installFromEnvironment(bool fullNativeByDefault)
    {
        if (g_host)
            return true;
        const char *picture = std::getenv("RC_VK_PICTURE");
        const bool pictureSet = picture && *picture;
        if (!(pictureSet ? std::string_view(picture) == "native" : fullNativeByDefault))
        {
            if (pictureSet && std::string_view(picture) != "gs")
                std::fprintf(stderr, "[vk-native] RC_VK_PICTURE=%s is not gs or native; using gs\n", picture);
            return false;
        }
        g_host = new Host();
        // (Vulkan R4) RC_VK_RESOLUTION=native: the exact picture (640 x 240 / 256). Default (window): the enhanced one.
        if (const char *v = std::getenv("RC_VK_RESOLUTION"); v && *v)
        {
            if (std::string_view(v) == "native" || std::string_view(v) == "exact")
                g_host->enhanced = false;
            else if (std::string_view(v) != "window")
                std::fprintf(stderr, "[vk-native] RC_VK_RESOLUTION=%s is not native or window; using window\n", v);
        }
        // (P2 step 9 batch 2) RC_VK_READER=fast: the fast reader (lean references, triangles straight into the list, the
        // memos); its lists are the strict reader's (check (e)). Default: the strict reader of P1.
        // (Vulkan as the default) With the renderer not named by RC_RENDERER, unset means fast; RC_VK_READER=strict the strict one.
        const char *readerName = std::getenv("RC_VK_READER");
        const bool fast = readerName && *readerName ? std::string_view(readerName) == "fast" : fullNativeByDefault;
        // (P2 step 9 batch 6) RC_VK_READER_VIEWS=0: the fast reader without its TOPS views (to time them).
        const bool views = !on("RC_VK_READER_VIEWS", "0");
        // (P2 step 9 batch 6, RENDERER_P2_DESIGN.md 8) The reader on its own thread behind a KickQueue (the default);
        // RC_VK_READER_THREAD=0 keeps it on the EE thread, as in P1: the same lists either way.
        const bool threaded = !on("RC_VK_READER_THREAD", "0");
        // (R3, NOTES "Vulkan R3: the reader at 120") Threads inside a VIF1 kick, with the fast reader: RC_VK_READER_PIPE
        // (default 1; 0 off) runs the VIF1 reader and the GIF reader side by side, RC_VK_READER_WORKERS=<n> (default by
        // the processors this process may use; 0 none) classifies the track's triangles ahead of the runs on n threads.
        // The lists are the same with any setting. RC_TEST_AFFINITY_MASK=<hex> (a test) restricts the process to those
        // logical processors first, to see how a smaller machine does.
        unsigned processors = std::max(1u, std::thread::hardware_concurrency());
#ifdef _WIN32
        if (const char *v = std::getenv("RC_TEST_AFFINITY_MASK"); v && *v)
        {
            const DWORD_PTR mask = static_cast<DWORD_PTR>(std::strtoull(v, nullptr, 16));
            if (mask && SetProcessAffinityMask(GetCurrentProcess(), mask))
                std::fprintf(stderr, "[vk-native] RC_TEST_AFFINITY_MASK: the process runs on logical processors 0x%llx only\n",
                             static_cast<unsigned long long>(mask));
            else
                std::fprintf(stderr, "[vk-native] RC_TEST_AFFINITY_MASK=%s could not be set\n", v);
        }
        {
            DWORD_PTR mine = 0, all = 0;
            if (GetProcessAffinityMask(GetCurrentProcess(), &mine, &all) && mine)
                processors = static_cast<unsigned>(__builtin_popcountll(static_cast<unsigned long long>(mine)));
        }
#endif
        const bool pipeline = fast && !on("RC_VK_READER_PIPE", "0") && (processors >= 3u || on("RC_VK_READER_PIPE", "1"));
        unsigned workers = !fast || !views ? 0u : processors >= 12u ? 3u : processors >= 8u ? 2u : processors >= 4u ? 1u : 0u;
        if (const char *v = std::getenv("RC_VK_READER_WORKERS"); v && *v && fast && views)
            workers = std::min(8u, static_cast<unsigned>(std::strtoul(v, nullptr, 10)));
        // (R3b) Who decodes a planned kick while the VIF thread runs it: RC_VK_READER_PLAN=vif|reader|own.
        unsigned planThread = kDefaultPlanThread(processors);
        if (const char *v = std::getenv("RC_VK_READER_PLAN"); v && *v)
            planThread = std::strcmp(v, "own") == 0 ? 2u : std::strcmp(v, "reader") == 0 ? 1u : 0u;
        if (!pipeline || !workers)
            planThread = 0u;
        // (NOTES "Vulkan: sub-pixel positions") The enhanced picture with the fast reader places the VU1 programs' vertices
        // at the positions they computed, finer than the GS's 1/16 pixel, through a channel beside the lists (the lists
        // are the same). RC_VK_SUBPIXEL=0 turns it off (A/B comparisons): the 1/16-pixel positions of the lists.
        g_host->positions = g_host->enhanced && fast && !on("RC_VK_SUBPIXEL", "0");
        g_host->reader = std::make_unique<Reader>(g_host->box, true, fast, views, workers, pipeline, planThread, g_host->enhanced, g_host->positions);
        std::fprintf(stderr, "[vk-native] sub-pixel positions: %s\n",
                     g_host->positions ? "on (the VU1 programs' float positions beside the lists; RC_VK_SUBPIXEL=0 turns them off)"
                     : !g_host->enhanced ? "off (the exact picture)"
                     : !fast             ? "off (the strict reader)"
                                         : "off (RC_VK_SUBPIXEL=0)");
        uint64_t every = 600;
        if (const char *v = std::getenv("RC_VK_NATIVE_REPORT"); v && *v)
            every = std::strtoull(v, nullptr, 10);
        g_host->reader->setReportEvery(every);
        g_host->reportEvery = every;
        if (threaded)
        {
            g_host->reader->setThreadName("the reader thread");
            KickQueue::Options qo;
            qo.reportEvery = every;
            if (const char *v = std::getenv("RC_VK_READER_TEST_DELAY_MS"); v && *v)
                qo.testDelayMs = static_cast<uint32_t>(std::strtoul(v, nullptr, 10));
            g_host->queue = std::make_unique<KickQueue>(*g_host->reader, qo);
        }
        // (step 8 batch 4) RC_FRAME_RECORD_DRAWLISTS=1: each recorded cycle's list into the dump (DLST), for the live check.
        g_host->reader->setListSink([](uint64_t cycle, const rc::rd::DrawList &list, uint32_t k2Kicks, const rc::rd::SubpixSide &subpix)
                                    {
                                        if (ps2x::checklog::on()) // the corpus: each display cycle's list
                                        {
                                            rc::rec::Hash64 hash;
                                            if (!list.cmds.empty())
                                                hash.update(list.cmds.data(), list.cmds.size() * sizeof(list.cmds[0]));
                                            if (!list.payload.empty())
                                                hash.update(list.payload.data(), list.payload.size());
                                            ps2x::checklog::line("L %llu %u %llu %llu %016llx", static_cast<unsigned long long>(cycle), k2Kicks,
                                                                 static_cast<unsigned long long>(list.cmds.size()),
                                                                 static_cast<unsigned long long>(list.payload.size()),
                                                                 static_cast<unsigned long long>(hash.finish()));
                                            // The native 2D draws' positions past the list's 1/16 pixel (draw2d_record.h).
                                            rc::rec::Hash64 fine;
                                            uint32_t vertices = 0;
                                            for (size_t i = 0; i < subpix.spans.size(); ++i)
                                            {
                                                const rc::rd::SubpixSide::Span &span = subpix.spans[i];
                                                if (!span.centred)
                                                    continue;
                                                const size_t end = i + 1 < subpix.spans.size() ? subpix.spans[i + 1].first : subpix.codes.size();
                                                fine.update(&span.cmd, sizeof span.cmd);
                                                fine.update(subpix.codes.data() + span.first, (end - span.first) * sizeof(uint32_t));
                                                vertices += static_cast<uint32_t>(end - span.first);
                                            }
                                            ps2x::checklog::line("N %llu %u %016llx", static_cast<unsigned long long>(cycle), vertices,
                                                                 static_cast<unsigned long long>(fine.finish()));
                                        }
                                        if (!rc::rec::drawListWanted(cycle))
                                            return;
                                        std::vector<uint8_t> payload;
                                        rc::rd::encodeDlst(list, cycle, k2Kicks, payload);
                                        rc::rec::recordDrawList(cycle, std::move(payload));
                                    });
        if (const char *dir = std::getenv("RC_VK_SHOT_DIR"); dir && *dir)
        {
            g_host->shotDir = dir;
            if (const char *at = std::getenv("RC_VK_SHOT_AT"))
                for (const char *p = at; *p;)
                {
                    char *end = nullptr;
                    const uint64_t c = std::strtoull(p, &end, 10);
                    if (end == p)
                        break;
                    g_host->shotAt.push_back(c);
                    p = *end ? end + 1 : end;
                }
            std::sort(g_host->shotAt.begin(), g_host->shotAt.end());
        }
        rc::rec::addLiveConsumer(threaded ? static_cast<rc::rec::Consumer *>(g_host->queue.get()) : g_host->reader.get());
        std::fprintf(stderr, "[vk-native] RC_VK_PICTURE=native: the %s frame reader%s runs on %s; the native picture (K2 and K1) is "
                             "presented (F7 toggles the emulated GS picture)\n", fast ? "fast" : "strict", fast && !views ? " (no TOPS views)" : "",
                     threaded ? "its own thread (the EE thread queues kicks and changed pages; RC_VK_READER_THREAD=0: on the EE thread)" : "the EE thread");
        if (fast)
            std::fprintf(stderr, "[vk-native] inside a VIF1 kick: %s, %u worker thread%s for the track's triangles, the plan decoded on %s (%u logical "
                                 "processors; RC_VK_READER_PIPE, RC_VK_READER_WORKERS, RC_VK_READER_PLAN)\n",
                         pipeline ? "the VIF1 reader on its own thread beside the GIF reader" : "one thread", workers, workers == 1u ? "" : "s",
                         !workers ? "no thread (no plan)" : planThread == 2u ? "its own thread" : planThread == 1u ? "the reader's thread" : "the VIF thread",
                         processors);
        return true;
    }

    void uninstall()
    {
        if (!g_host)
            return;
        rc::rec::Consumer *consumer = g_host->queue ? static_cast<rc::rec::Consumer *>(g_host->queue.get()) : g_host->reader.get();
        rc::rec::removeLiveConsumer(consumer);
        if (g_host->queue)
            g_host->queue->stop();
        destroyGpu();
        delete g_host;
        g_host = nullptr;
        std::fprintf(stderr, "[vk-native] the native renderer is off for this run (the frame reader left the capture)\n");
    }

    bool nativeEnabled() { return g_host != nullptr; }
    bool enhanced() { return g_host && g_host->enhanced; }
    uint32_t presentStamp() { return Presenter::kPresentStamp; }

    bool createGpu(std::string *why)
    {
        if (!g_host)
            return false;
        Presenter::Options o;
        if (on("RC_VK_BLEND", "ff"))
            o.blend = rc::rd::Gs2dVk::kBlendFixed;
        else if (on("RC_VK_BLEND", "read"))
            o.blend = rc::rd::Gs2dVk::kBlendRead;
        o.scaled = g_host->enhanced;
        o.positions = g_host->positions;
        // (Vulkan: the presenter drops stale lists, 2026-12-10) A frame that has several lists (the GPU fell behind)
        // draws only those the newest picture needs; RC_VK_DROP_STALE=0 draws every one, as before.
        o.dropSuperseded = !on("RC_VK_DROP_STALE", "0");
        g_host->dropStale = o.dropSuperseded;
        g_host->presenter = std::make_unique<Presenter>();
        if (!g_host->presenter->create(o, why))
        {
            g_host->presenter.reset();
            return false;
        }
        g_host->gpu = true;
        rc::rd::Gs2dVk &vk = g_host->presenter->gs2d();
        // (Way B, NATIVE_3D_DESIGN.md 6) The VU1 programs' triangles are computed on the GPU where the renderer can draw
        // them (the enhanced picture, a device with round-toward-zero floats); RC_DRAW3D_GPU=trdr,... limits it to some
        // programs (default every one that has the path). RC_DRAW3D=records: way A, on the CPU. The frame records and the
        // comparisons with the original keep the CPU's triangles unless RC_DRAW3D=gpu asks: their draw lists hold them.
        {
            const char *mode = std::getenv("RC_DRAW3D");
            const char *record = std::getenv("RC_FRAME_RECORD");
            const bool asked = mode && *mode;
            const bool want = asked ? std::strcmp(mode, "gpu") == 0
                                    : !(record && *record) && !on("RC_VK_VU1", "on") && !on("RC_SHADOW", "1") && !on("RC_DECOMP", "0");
            uint8_t programs = 0;
            if (want && vk.gpuShape() && g_host->reader)
            {
                const char *only = std::getenv("RC_DRAW3D_GPU");
                programs = 1u | 2u | 4u | 8u | 16u; // TRdr (program 0), Env (1), water (2), skin (3), TERdr (4)
                if (only && *only)
                    programs = (std::strstr(only, "trdr") ? 1u : 0u) | (std::strstr(only, "env") ? 2u : 0u) | (std::strstr(only, "water") ? 4u : 0u) |
                               (std::strstr(only, "skin") ? 8u : 0u) | (std::strstr(only, "terdr") ? 16u : 0u);
                g_host->reader->frame().setGpuPrograms(programs);
            }
            rc::vr::setAvailable(programs == 31u);
            rc::shape::g_everyTriangleOnGpu.store(rc::vr::on(), std::memory_order_relaxed);
            std::fprintf(stderr, "[vk-native] 3D triangles: %s\n",
                         programs ? "on the GPU (way B)"
                         : want   ? "on the CPU: the renderer cannot on the GPU (the exact picture, the exact blend, or no round-toward-zero or 64-bit floats)"
                                  : "on the CPU (way A)");
        }
        std::fprintf(stderr, "[vk-native] Gs2dVk ready: blend %s (local read %s); %s\n",
                     vk.readMode() ? "by local read (exact)" : "fixed function with the source bias (D-2D-1)", vk.readAvailable() ? "yes" : "no",
                     g_host->enhanced ? "the enhanced picture: targets at the picture's size in the window (RC_VK_RESOLUTION=native: the exact picture)"
                                      : "the exact picture, 640 x 256 targets (RC_VK_RESOLUTION=native)");
        return true;
    }

    void destroyGpu()
    {
        if (g_host && g_host->reader)
            g_host->reader->frame().setGpuPrograms(0u); // (way B) batches only for a renderer that draws them
        if (g_host && g_host->presenter)
        {
            g_host->presenter->destroy();
            g_host->presenter.reset();
        }
        if (g_host)
            g_host->gpu = false;
    }

    HostView recordFrame(RhiCommandList cl, const HostRequest *request)
    {
        HostView out;
        if (!g_host || !g_host->gpu)
            return out;
        std::vector<Published> &lists = g_host->pending;
        lists.clear();
        g_host->box.take(lists);
        Presenter::Request want;
        if (request && g_host->enhanced)
        {
            want.width = request->width;
            want.height = request->height;
            want.supersample = request->supersample;
            want.overlayFilter = static_cast<uint8_t>(std::clamp(request->overlayFilter, 0, 2));
            want.worldFilter = static_cast<uint8_t>(std::clamp(request->worldFilter, 0, 5));
            want.stereo = request->stereo;
        }
        const Presenter::View v = g_host->presenter->record(cl, lists, request && g_host->enhanced ? &want : nullptr);
        if (!g_host->shotDir.empty() && !g_host->shotAt.empty() && v.valid && v.cycle >= g_host->shotAt.front() && !lists.empty())
            g_host->shotDue = true;
        if (!lists.empty() && g_host->reportEvery && ++g_host->reportFrames >= g_host->reportEvery)
        {
            // (step 8 batch 4) The presenter's window: GPU time of the frames' lists and K2's (U3).
            const Presenter::Stats w = g_host->presenter->takeWindow();
            std::fprintf(stderr,
                         "[vk-native] presenter cycles %llu-%llu: %llu frames with lists, %llu lists drawn, %llu dropped, %llu held back; GPU %.3f ms a frame (largest %.3f); K2 %.3f ms "
                         "a VIF1 kick (largest %.3f, %llu timed, %llu not), %.3f ms a frame (largest %.3f); %.1f barriers, %.0f draws a frame; "
                         "the window's pass %.3f ms (largest %.3f); targets %ux%u\n",
                         static_cast<unsigned long long>(g_host->windowFirstCycle), static_cast<unsigned long long>(v.cycle),
                         static_cast<unsigned long long>(w.framesWithLists), static_cast<unsigned long long>(w.lists),
                         static_cast<unsigned long long>(w.dropped), static_cast<unsigned long long>(w.deferred), w.gpuSamples ? w.gpuMs / w.gpuSamples : 0.0, w.maxGpuMs, w.k2KicksTimed ? w.k2Ms / w.k2KicksTimed : 0.0,
                         w.maxK2KickMs, static_cast<unsigned long long>(w.k2KicksTimed), static_cast<unsigned long long>(w.k2KicksUntimed),
                         w.k2FramesTimed ? w.k2FrameMs / w.k2FramesTimed : 0.0, w.maxK2FrameMs,
                         w.framesWithLists ? static_cast<double>(w.barriers) / w.framesWithLists : 0.0,
                         w.framesWithLists ? static_cast<double>(w.draws) / w.framesWithLists : 0.0,
                         w.presentSamples ? w.presentMs / w.presentSamples : 0.0, w.maxPresentMs, v.texWidth, v.texHeight);
            g_host->reportFrames = 0;
            g_host->windowFirstCycle = v.cycle + 1u;
        }
        out.texture = v.texture;
        out.right = v.right;
        out.width = v.width;
        out.height = v.height;
        out.texHeight = v.texHeight;
        out.cycle = v.cycle;
        out.valid = v.valid;
        out.texWidth = v.texWidth;
        out.pictureWidth = v.pictureWidth;
        out.pictureHeight = v.pictureHeight;
        const Presenter::GpuSample &gs = g_host->presenter->lastGpuSample();
        out.gpuFresh = gs.fresh;
        out.gpuListsMs = gs.listsMs;
        out.gpuPresentMs = gs.presentMs;
        out.gpuLists = gs.lists;
        return out;
    }

    bool shotPending() { return g_host && g_host->shotDue; }

    void afterPresent(const uint8_t *gsPixels, uint32_t gsWidth, uint32_t gsHeight)
    {
        if (!g_host || !g_host->gpu || !g_host->shotDue)
            return;
        // (P2 step 9 batch 6) With the reader on its own thread a list can reach a present that carries no emulated GS
        // picture; the pair is then taken at the next present that has one (at most 60 presents later; then the native
        // picture alone), so each pair is still of one present.
        if (!(gsPixels && gsWidth && gsHeight) && !ps2x::checklog::on() && ++g_host->shotWaits <= 60u) // (the corpus: no pairs)
            return;
        g_host->shotWaits = 0;
        g_host->shotDue = false;
        Presenter &p = *g_host->presenter;
        const Presenter::View &v = p.view();
        while (!g_host->shotAt.empty() && g_host->shotAt.front() <= v.cycle)
            g_host->shotAt.erase(g_host->shotAt.begin());
        std::vector<uint8_t> rgba;
        uint32_t shotWidth = v.width, shotHeight = v.height; // (Vulkan R4) the enhanced picture: its host pixels
        if (!p.readShown(rgba, &shotWidth, &shotHeight))
        {
            std::fprintf(stderr, "[vk-native] screenshot of cycle %llu: read-back failed\n", static_cast<unsigned long long>(v.cycle));
            return;
        }
        const std::string base = g_host->shotDir + "/native_" + std::to_string(v.cycle);
        bool ok = rc::replay::writePng(base + ".png", rgba.data(), shotWidth, shotHeight);
        if (std::FILE *f = std::fopen((base + ".rgba").c_str(), "wb"))
        {
            ok = std::fwrite(rgba.data(), 1, rgba.size(), f) == rgba.size() && ok;
            std::fclose(f);
        }
        else
            ok = false;
        std::vector<uint8_t> right;
        if (v.right.id && p.readShown(right, &shotWidth, &shotHeight, true))
            ok = rc::replay::writePng(base + "_right.png", right.data(), shotWidth, shotHeight) && ok;
        ++g_host->shots;
        std::fprintf(stderr, "[vk-native] screenshot: cycle %llu (%ux%u) -> %s.png%s\n", static_cast<unsigned long long>(v.cycle), shotWidth,
                     shotHeight, base.c_str(), ok ? "" : " (write failed)");
        // (step 8 batch 4) The emulated GS picture handed to the same present, beside it (gs_<cycle>.png / .rgba, its own size).
        if (gsPixels && gsWidth && gsHeight)
        {
            const std::string gs = g_host->shotDir + "/gs_" + std::to_string(v.cycle);
            bool gok = rc::replay::writePng(gs + ".png", gsPixels, gsWidth, gsHeight);
            if (std::FILE *f = std::fopen((gs + ".rgba").c_str(), "wb"))
            {
                const size_t n = static_cast<size_t>(gsWidth) * gsHeight * 4u;
                gok = std::fwrite(gsPixels, 1, n, f) == n && gok;
                std::fclose(f);
            }
            std::fprintf(stderr, "[vk-native] screenshot: emulated GS picture of the same present (%ux%u) -> %s.png%s\n", gsWidth, gsHeight,
                         gs.c_str(), gok ? "" : " (write failed)");
        }
    }

    void report()
    {
        if (!g_host)
            return;
        // (P2 step 9 batch 6) The reader thread is drained and ended first: its figures are then final and its own.
        if (g_host->queue)
        {
            g_host->queue->stop();
            const KickQueue::Stats q = g_host->queue->stats();
            const double c = q.cycles ? static_cast<double>(q.cycles) : 1.0, rc = q.readerCycles ? static_cast<double>(q.readerCycles) : 1.0;
            std::fprintf(stderr,
                         "[vk-native] reader thread: %llu cycles queued, %llu read; the EE thread %.2f ms a cycle (largest %.2f; %llu kicks, %.1f MB of "
                         "pages compared and %.2f MB copied a cycle); the reader thread %.2f ms a cycle (largest %.2f; pages into its image %.2f); "
                         "%llu waits at a cycle close (%.1f ms in all, largest %.1f); at most %u closed cycles waiting\n",
                         static_cast<unsigned long long>(q.cycles), static_cast<unsigned long long>(q.readerCycles), q.eeNs / c / 1e6,
                         q.maxCycleEeNs / 1e6, static_cast<unsigned long long>(q.kicks), static_cast<double>(q.pagesCompared) * 4096.0 / c / 1048576.0,
                         static_cast<double>(q.pagesCopied) * 4096.0 / c / 1048576.0, q.readerNs / rc / 1e6, q.maxCycleReaderNs / 1e6,
                         q.applyNs / rc / 1e6, static_cast<unsigned long long>(q.waits), q.waitNs / 1e6, q.maxWaitNs / 1e6, q.maxClosedWaiting);
        }
        const Reader::Stats &r = g_host->reader->stats();
        std::fprintf(stderr,
                     "[vk-native] reader: %llu cycles, %.2f ms a cycle on %s (largest %.2f); %llu VIF1 kicks, %.2f ms each (largest %.2f); "
                     "%llu PATH3 kicks; %llu guarded VIF1 kicks; %llu frame uploads not drawn (not CT32 / FBW 10); %llu lists published, "
                     "%llu reduced to textures and uploads\n",
                     static_cast<unsigned long long>(r.cycles), r.cycles ? r.ns / r.cycles / 1e6 : 0.0, g_host->queue ? "the reader thread" : "the EE thread",
                     r.maxCycleNs / 1e6,
                     static_cast<unsigned long long>(r.path1Kicks), r.path1Kicks ? r.path1Ns / r.path1Kicks / 1e6 : 0.0, r.maxPath1Ns / 1e6,
                     static_cast<unsigned long long>(r.path3Kicks), static_cast<unsigned long long>(r.guarded),
                     static_cast<unsigned long long>(g_host->reader->frame().gif().stats().frameUploadsOther),
                     static_cast<unsigned long long>(g_host->box.pushed()), static_cast<unsigned long long>(g_host->box.stripped()));
        {
            // (Way B) The triangle blocks computed on the GPU; a dropped one (its state could not be made) is not drawn.
            const auto &g = g_host->reader->frame().gif().stats();
            std::fprintf(stderr, "[vk-native] 3D on the GPU: %llu batches (%llu of them from kept meshes, %llu constant sets; %llu streamed ones joined to the one before), %llu triangles, %llu batches dropped\n",
                         static_cast<unsigned long long>(g.shapeBatches), static_cast<unsigned long long>(g.shapeMeshBatches),
                         static_cast<unsigned long long>(g.shapeConsts), static_cast<unsigned long long>(g.shapeBatchesJoined),
                         static_cast<unsigned long long>(g.shapeTriangles),
                         static_cast<unsigned long long>(g.shapeDropped));
            if (g_host->presenter)
            {
                // (Way B2) The kept meshes on the graphics card.
                const rc::rd::Gs2dVk::StoreStats &m = g_host->presenter->gs2d().storeStats();
                std::fprintf(stderr, "[vk-native] mesh store: %llu meshes uploaded (%.1f MB), %llu not found, grown %llu times, started again %llu times; at exit %llu "
                                     "meshes, %.1f of %.1f MB\n",
                             static_cast<unsigned long long>(m.uploads), static_cast<double>(m.uploadBytes) / 1048576.0, static_cast<unsigned long long>(m.missing),
                             static_cast<unsigned long long>(m.grown), static_cast<unsigned long long>(m.resets), static_cast<unsigned long long>(m.resident),
                             static_cast<double>(m.storeUsed) / 1048576.0, static_cast<double>(m.storeBytes) / 1048576.0);
            }
        }
        std::fprintf(stderr, "[vk-native] PATH1 triangle vertices with X or Y outside the GS's 16 bits (they wrap): %llu\n",
                     static_cast<unsigned long long>(g_host->reader->frame().gif().stats().path1VerticesBeyond16));
        std::fprintf(stderr, "[vk-native] native 2D vertices (RC_DRAW2D): %llu; triangles' vertices with a sub-pixel position: %llu\n",
                     static_cast<unsigned long long>(g_host->reader->frame().gif().stats().draw2dVertices),
                     static_cast<unsigned long long>(g_host->reader->frame().gif().stats().subpixVertices));
        std::fprintf(stderr, "[vk-native] reader %s\n", g_host->reader->totalStagesLine().c_str());
        if (g_host->presenter)
        {
            const Presenter::Stats &s = g_host->presenter->stats();
            const rc::rd::Gs2dVk::Stats &g = g_host->presenter->gs2d().stats();
            std::fprintf(stderr, "[vk-native] Gs2dVk: %llu split primitives in %llu groups, %llu line pixels, %llu points, %llu culled\n",
                         static_cast<unsigned long long>(g.splitPrims), static_cast<unsigned long long>(g.splitGroups),
                         static_cast<unsigned long long>(g.linePixels), static_cast<unsigned long long>(g.points), static_cast<unsigned long long>(g.culled));
            std::fprintf(stderr,
                         "[vk-native] presenter: %llu frames, %llu with lists, %llu lists drawn (%llu failed), %llu lists dropped (a later list "
                         "redrew all they drew; %llu held back a frame, %llu of them with the list after drawn again; %llu frames had more than "
                         "one list; %s), %llu other FBP; GPU %.3f ms a frame with lists on average (largest %.3f, %llu samples); K2 %.3f ms a VIF1 kick (largest %.3f, "
                         "%llu timed), %.3f ms a frame (largest %.3f); %llu draws, %llu reading primitives, "
                         "%llu barriers; Gs2dVk: %llu primitives (%llu at float positions, %llu vertices with a code), %llu clears, %llu textures, "
                         "%llu unsupported states; %llu screenshots\n",
                         static_cast<unsigned long long>(s.frames), static_cast<unsigned long long>(s.framesWithLists),
                         static_cast<unsigned long long>(s.lists), static_cast<unsigned long long>(s.failures),
                         static_cast<unsigned long long>(s.dropped), static_cast<unsigned long long>(s.deferred),
                         static_cast<unsigned long long>(s.redrawn), static_cast<unsigned long long>(s.framesWithSeveral),
                         g_host->dropStale ? "RC_VK_DROP_STALE=0 draws them" : "RC_VK_DROP_STALE=0: every list drawn",
                         static_cast<unsigned long long>(s.otherFbp),
                         s.gpuSamples ? s.gpuMs / s.gpuSamples : 0.0, s.maxGpuMs, static_cast<unsigned long long>(s.gpuSamples),
                         s.k2KicksTimed ? s.k2Ms / s.k2KicksTimed : 0.0, s.maxK2KickMs, static_cast<unsigned long long>(s.k2KicksTimed),
                         s.k2FramesTimed ? s.k2FrameMs / s.k2FramesTimed : 0.0, s.maxK2FrameMs,
                         static_cast<unsigned long long>(s.draws), static_cast<unsigned long long>(s.readPrims),
                         static_cast<unsigned long long>(s.barriers), static_cast<unsigned long long>(g.prims),
                         static_cast<unsigned long long>(s.floatPrims), static_cast<unsigned long long>(s.floatVertices),
                         static_cast<unsigned long long>(g.clears), static_cast<unsigned long long>(g.textures),
                         static_cast<unsigned long long>(g.unsupported), static_cast<unsigned long long>(g_host->shots));
        }
    }
}
