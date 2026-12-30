#pragma once

// The live native renderer under RC_RENDERER=vk RC_VK_PICTURE=native (renderer plan P1 step 7 batch 5 for the 2D, step 8
// batch 4 for the 3D; RENDERER_2D_DESIGN.md section 20, RENDERER_3D_DESIGN.md sections 12 and 20, RENDERER_FRAME_RECORD.md
// section 8 "The vk host loop").
//
// Reader (EE thread): an rc::rec::Consumer in the capture's live list (render/record/capture.h addLiveConsumer). It
// drives step 8's FrameReader (VIF1 reader + the C++ VU1 references + the GIF reader: one GS register file across PATH1
// and PATH3, started from reset with the game). At each cycle close the cycle's draw list (uploads into the frame
// buffers, the flip's clear, TEXTURE uploads, K2's triangles, K1) is published to a Mailbox with DISPFB2 and the command
// ranges of the cycle's VIF1 kicks; a list sink (live_host: the DLST writer) may take a copy.
// (Step 8 batch 4) K2 is drawn, and FrameBlit is no longer run: a picture made only of uploads (logos, movie pictures,
// the loading splash) is shown from the target the uploads were drawn into, as the chained replay (rc_replay --consumer vk)
// shows every picture (RENDERER_3D_DESIGN.md 19.7, 20.1).
//
// Presenter (main thread, the vk host's present): every list published since the last frame, in order, is recorded
// (with Options::dropSuperseded, the live default since 2026-12-10, but for those a later list of the frame wholly
// redraws: their TEXTURE commands only) through Gs2dVk (render/gs2d) into its two targets (FBP 0x0, 0x50) in the caller's command list; the picture to show is
// target[DISPFB2.FBP] (the top rows of 640 x 256). Never waits for the GPU (the lists of two frames may be in flight:
// Gs2dVk keeps one record buffer a frame slot). With timestamps on it times the whole of each frame's lists and each
// VIF1 kick's draws (U3, RENDERER_3D_DESIGN.md 20.4).
//
// Neither half includes a runtime header; rc_replay's live2d consumer runs the same two classes on a dump.

#include "../frame/frame_reader.h"
#include "../gs2d/gs2d_vk.h"
#include "../gs2d/gs_state.h"

#include "rhi.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace rc::live
{
    // One closed display cycle.
    struct Published
    {
        uint64_t cycle = 0;
        uint64_t dispfb2 = 0;
        uint32_t fbp = 0, width = 640, height = 240; // the picture: DISPFB2's FBP, 640 x the version's lines
        rc::rd::DrawList list;
        std::vector<uint32_t> k2Ranges; // the cycle's VIF1 kicks: command index begin, end pairs of `list`
        rc::rd::SubpixSide subpix;      // (sub-pixel positions) beside `list`: its VU1 vertices' codes, or empty
        double readerMs = 0.0;          // the reader's time in this cycle (on the EE thread, or the reader thread: batch 6)
    };

    // The EE thread pushes, the presenter takes everything at once. Nothing is dropped that a later list depends on:
    // past kMaxPending lists the oldest is reduced to its TEXTURE and IMAGE_BLIT commands (textures and uploads into the
    // targets persist; its draws are of a picture nobody will see), carried into the next one.
    class Mailbox
    {
    public:
        static constexpr size_t kMaxPending = 16;
        void push(Published &&p);
        void take(std::vector<Published> &out); // appends, oldest first
        uint64_t pushed() const { return m_pushed; }
        uint64_t stripped() const { return m_stripped; }

    private:
        std::mutex m_mutex;
        std::deque<Published> m_queue;
        uint64_t m_pushed = 0, m_stripped = 0;
    };

    class Reader final : public rc::rec::Consumer
    {
    public:
        struct Stats
        {
            uint64_t cycles = 0, path1Kicks = 0, path3Kicks = 0, guarded = 0;
            double ns = 0.0, path1Ns = 0.0, maxCycleNs = 0.0, maxPath1Ns = 0.0;
        };
        // live: start from reset (the game's live reader); false: from the dump's first keyframe (rc_replay).
        // fast (P2 step 9 batch 2; RC_VK_READER=fast in the game): FrameReader::Options::fast, the same lists.
        // views (P2 step 9 batch 6; RC_VK_READER_VIEWS=0 in the game turns them off): FrameReader::Options::views.
        // (R3) workers, pipeline: FrameReader::Options::workers and pipeline (RC_VK_READER_WORKERS, RC_VK_READER_PIPE in
        // the game): threads inside a VIF1 kick; the same lists.
        // subpixel (the enhanced picture; Gif2dReader::Options::cullKeepsSubpixel): triangles that cover none of the GS's
        // sample points stay in the lists. The lists then differ from the exact picture's (more triangles).
        // positions (NOTES "Vulkan: sub-pixel positions"; with fast): FrameReader::Options::subpix, Published::subpix
        // filled. The lists are the same.
        Reader(Mailbox &box, bool live, bool fast = false, bool views = true, unsigned workers = 0, bool pipeline = false, unsigned planThread = 0,
               bool subpixel = false, bool positions = false);
        // (P2 step 9 batch 6) The thread the reader runs on, for its report: "the EE thread" (default) or "the reader thread".
        void setThreadName(const char *name) { m_threadName = name; }

        void open(const rc::rec::FileInfo &info) override;
        void keyframe(const rc::rec::Keyframe &kf) override;
        void cycleBegin(uint64_t cycle) override;
        void hw(uint32_t address, uint32_t width, uint64_t value, uint32_t callerRa) override;
        void kick(const rc::rec::KickView &k, const rc::rec::RamView &ram) override;
        void cycleEnd(const rc::rec::CycleInfo &info, const uint8_t *refRgba) override;

        const Stats &stats() const { return m_stats; }
        rc::rd::FrameReader &frame() { return m_frame; }
        // Live: a line on stderr every `every` cycles (0: never) with the reader's time and the K2 kicks.
        void setReportEvery(uint64_t every) { m_reportEvery = every; }
        // (step 8 batch 4) Called at each cycle close with the list before it is published (the DLST writer).
        using ListSink = std::function<void(uint64_t cycle, const rc::rd::DrawList &list, uint32_t k2Kicks, const rc::rd::SubpixSide &subpix)>;
        void setListSink(ListSink sink) { m_sink = std::move(sink); }

    private:
        using Clock = std::chrono::steady_clock;
        Mailbox &m_box;
        rc::rd::FrameReader m_frame;
        ListSink m_sink;
        bool m_live;
        uint32_t m_height = 240;
        double m_cycleNs = 0.0;
        Stats m_stats, m_window;
        uint64_t m_reportEvery = 0, m_windowFirst = 0;
        // (R3) The report's second line: where the window's time went, and each cycle's time for the percentiles.
        rc::rd::Vif1Reader::Stats m_vifWindow{};
        rc::rd::FrameReader::Stats m_frameWindow{};
        uint64_t m_poolWindow[6] = {};
        std::vector<float> m_windowMs, m_allMs;

    public:
        // (R3) "stages ..." for cycles since `vifBefore` / `frameBefore` / `poolBefore` (the reader's counters then).
        std::string stagesLine(const rc::rd::Vif1Reader::Stats &vifBefore, const rc::rd::FrameReader::Stats &frameBefore, const uint64_t *poolBefore,
                               uint64_t cycles, std::vector<float> &ms) const;
        std::string totalStagesLine();

    private:
        const char *m_threadName = "the EE thread";
    };

    class Presenter
    {
    public:
        struct Options
        {
            rc::rd::Gs2dVk::BlendMode blend = rc::rd::Gs2dVk::kBlendAuto; // RC_VK_BLEND=ff | read
            bool timestamps = true;
            // (Vulkan R4, NOTES "Vulkan R4") The enhanced picture: Gs2dVk::Options::scaled, the targets at the size
            // record()'s Request asks for. False: the exact picture, 640 x 256 targets, as before.
            bool scaled = false;
            // (NOTES "Vulkan: sub-pixel positions") With scaled: the lists' Published::subpix are drawn (Gs2dVk::record's
            // `subpix`): the VU1 vertices at their float positions. False: the lists' 1/16-pixel positions.
            bool positions = false;
            // (Vulkan: the presenter drops stale lists, 2026-12-10) With several lists in one frame (the GPU fell behind),
            // a list that a later one of the same frame wholly redraws is not drawn: dropSuperseded() below. Its TEXTURE
            // commands are still applied. Off: every list is drawn (rc_replay's default).
            bool dropSuperseded = false;
            // (stale lists, a test: rc_replay RC_REPLAY_DROP=2) a held-back list is never dropped at the next frame and
            // the list after it is always drawn again, so those paths are exercised; the pictures must not change.
            bool testHeldBackDrawn = false;
        };
        // (Vulkan R4, scaled) What the host wants this frame: the size in pixels the whole picture (640 x the version's
        // lines) should have (the window's render request, ps2_display_options.h; 0: as it is), the supersampling
        // factor per axis (1, 1.41421 or 2) and the texture filter options. A new size is taken once it has been asked
        // for at three frames running (a window edge being dragged does not resample every frame).
        struct Request
        {
            uint32_t width = 0, height = 0;
            float supersample = 1.0f;
            uint8_t overlayFilter = 0, worldFilter = 0;
            const rc::rd::Stereo *stereo = nullptr; // (VR_DESIGN.md) lists with 3D drawn once an eye
        };
        // The picture to present: rows [0, height) of `texture` (texHeight rows), width 640. Scaled: the texture is
        // texWidth x texHeight host pixels and the picture its top left pictureWidth x pictureHeight (width * scaleX by
        // height * scaleY, not whole numbers).
        struct View
        {
            RhiTexture texture{};
            uint32_t width = 0, height = 0, texHeight = 0;
            uint64_t cycle = 0;
            bool valid = false;
            RhiTexture right{}; // (VR_DESIGN.md) the right eye's picture (texture is the left one's), or none
            uint32_t texWidth = 0;
            float pictureWidth = 0.0f, pictureHeight = 0.0f, scaleX = 1.0f, scaleY = 1.0f;
        };
        struct Stats
        {
            uint64_t frames = 0, lists = 0, framesWithLists = 0, otherFbp = 0, failures = 0;
            // (stale lists) lists not drawn because a later list of the same frame redraws everything they drew (`lists`
            // counts the drawn ones), and the frames that had more than one list
            uint64_t dropped = 0, framesWithSeveral = 0;
            // (stale lists) lists held back to the next frame (see record()), and of them those whose depth then had to
            // be restored by drawing the list after them again
            uint64_t deferred = 0, redrawn = 0;
            uint64_t gpuSamples = 0, readPrims = 0, barriers = 0, draws = 0;
            uint64_t floatPrims = 0, floatVertices = 0; // (sub-pixel positions) Gs2dVk::ListStats
            double gpuMs = 0.0, maxGpuMs = 0.0;
            // (step 8 batch 4, U3) K2 on the GPU: each VIF1 kick's draws between two timestamps, and per frame their sum.
            uint64_t k2KicksTimed = 0, k2FramesTimed = 0, k2KicksUntimed = 0;
            double k2Ms = 0.0, maxK2KickMs = 0.0, k2FrameMs = 0.0, maxK2FrameMs = 0.0;
            // (Vulkan R4) The host's own pass (the picture into the window: crop, resolve or FXAA) between the frame
            // slot's timestamps kPresentStamp and kPresentStamp + 1, where the host wrote them.
            uint64_t presentSamples = 0;
            double presentMs = 0.0, maxPresentMs = 0.0;
        };
        // (Vulkan as the default: the slow-GPU guard) The frame slot read at this frame's record(): fresh when that slot
        // had lists with timestamps; their GPU time, how many lists, and the host's pass of the same frame (0 if none).
        struct GpuSample
        {
            bool fresh = false;
            double listsMs = 0.0, presentMs = 0.0;
            uint32_t lists = 0;
        };
        const GpuSample &lastGpuSample() const { return m_sample; }
        static constexpr uint32_t kPresentStamp = 254u;

        Presenter() = default;
        ~Presenter();
        Presenter(const Presenter &) = delete;
        Presenter &operator=(const Presenter &) = delete;

        // Makes Gs2dVk and fills both targets and the depth with zeros: GS memory at the machine's reset.
        bool create(const Options &o, std::string *why);
        // (rc_replay) The targets and depth from a picture of GS memory (a keyframe's GSVR): FBP 0x0 and 0x50 CT32, ZBP 0xa0
        // Z32, 640 x 256. Outside a frame; waits for the GPU.
        bool seedFromMemory(const uint8_t *gsMemory, uint32_t bytes);
        void destroy();
        // In the caller's frame (after rhi_wait_frame): collects the GPU time of the frame slot just recycled, records
        // `lists` (oldest first) into cl and puts the picture to show in a sampled state.
        // (stale lists, Options::dropSuperseded) Lists a later one of the frame wholly redraws are not drawn
        // (dropSuperseded). Of the rest, the one before the newest is held back to the next frame (its TEXTURE commands
        // applied now) when nothing this frame needs it: it draws into the other colour target, which the newest picture
        // and the lists after it do not touch; every target it touches it first overwrites whole (a clear holding all it
        // does there), so it does not depend on when it is drawn; where a later list touches the same target (the depth)
        // that list first overwrites all it wrote; the newest list is likewise self-contained, and no list after it
        // uploads a texture. At the next frame it goes first: normally the next list's clear drops it; if it must be
        // drawn and the depth it writes is not then overwritten before it is read, the newest list of this frame is
        // drawn again after it (it is self-contained, so that restores exactly what it left). `lists` gets the held-back
        // list put in front of it.
        View record(RhiCommandList cl, std::vector<Published> &lists, const Request *request = nullptr);
        const View &view() const { return m_view; }
        // The shown picture read back as RGBA8 (width x height). Waits for the GPU; outside a frame (it starts its own).
        // (Vulkan R4) scaled: the picture's host pixels; *width and *height say how many (640 x height when not scaled).
        bool readShown(std::vector<uint8_t> &rgba, uint32_t *width = nullptr, uint32_t *height = nullptr, bool right = false);
        const Stats &stats() const { return m_stats; }
        // A window of the stats (reset by takeWindow): the periodic report's figures.
        Stats takeWindow()
        {
            Stats w = m_window;
            m_window = Stats{};
            return w;
        }
        rc::rd::Gs2dVk &gs2d() { return m_vk; }

    private:
        rc::rd::Gs2dVk m_vk;
        Options m_opt;
        View m_view;
        uint32_t m_viewTarget = 0;
        Stats m_stats, m_window;
        rc::rd::DrawList m_merged;
        rc::rd::SubpixSide m_mergedSubpix; // (sub-pixel positions) beside m_merged
        std::vector<uint32_t> m_ranges;
        std::vector<uint8_t> m_drop;
        // (stale lists) The list held back from the last frame, the list drawn after it then (drawn again if the depth
        // it left is still needed), and which of the three targets that list touched.
        bool m_haveDeferred = false;
        Published m_deferred, m_redraw;
        bool m_deferredAfter[3] = {};
        bool m_stamped[RHI_FRAMES_IN_FLIGHT] = {};
        uint32_t m_k2Stamps[RHI_FRAMES_IN_FLIGHT] = {}; // K2 ranges timed in the slot's frame
        uint32_t m_slotLists[RHI_FRAMES_IN_FLIGHT] = {}; // lists recorded in the slot's frame
        GpuSample m_sample;
        bool m_created = false;
        // (Vulkan R4, scaled) the scale asked for, for how many frames, and the picture's lines it was computed with
        float m_wantX = 0.0f, m_wantY = 0.0f, m_appliedX = 0.0f, m_appliedY = 0.0f;
        uint32_t m_wantFrames = 0, m_lines = 240;
        bool m_scaleApplied = false;
        void fillView(View &v) const;
        bool applyRequest(RhiCommandList cl, const Request &request);
    };

    // Appends `from`'s commands (payloads rebased) to `to`; persistentOnly: TEXTURE and IMAGE_BLIT commands only;
    // texturesOnly: TEXTURE commands only.
    void appendList(rc::rd::DrawList &to, const rc::rd::DrawList &from, bool persistentOnly = false, bool texturesOnly = false);

    // (Vulkan: the presenter drops stale lists, 2026-12-10) Which of `lists` (oldest first, drawn in that order into the
    // same targets) need not be drawn: drop[i] = 1 where every pixel list i writes, in each of the three things a list
    // draws into (colour target FBP 0x0, colour target FBP 0x50, the depth), is overwritten before anything reads it by
    // a later list of `lists`: the first command of the later lists that touches that target is a clear (or a frame
    // upload) with every channel written whose rectangle holds all of list i's writes there. Everything else a list does
    // is kept by the caller (its TEXTURE commands). The last list is never dropped (it is the picture), nor a list that
    // writes a target no later list redraws (its pixels outlive this frame). Mirrors Gs2dVk::build's rules (a draw
    // without a supported state draws nothing), counting any other access as a read. Returns how many are dropped.
    uint32_t dropSuperseded(const std::vector<Published> &lists, std::vector<uint8_t> &drop);
}
