#pragma once

// The 2D packet drawn on Vulkan (renderer plan P1 step 7 batch 2; RENDERER_2D_DESIGN.md sections 4-8): a draw list
// (gs_state.h) replayed through the vendored RHI into two RGBA8 colour targets (FBP 0x0 and 0x50, 640 x 256) and one
// D32F depth texture holding Z * 2^-24.
//
// Every primitive becomes a record in one storage buffer (Gs2dPrim): its window coordinates, colours, texture
// coordinates, Z, the reference's edge functions and 1 / area (as double bits) and the plan's per-pixel parameters.
// The vertex shader only places vertices (GS coordinates moved half a pixel, an 8192 x 8192 viewport at -4096 so the
// positions are exact); gs2d.frag computes everything per pixel as the software GS does (weights in doubles, colour,
// texture coordinates, the bilinear filter, texture function, alpha test, the source term of the blend and Z). The
// blend is fixed function with dual-source factors (4.2: OFF, MIX, MIXSUB), and every combination of blend
// configuration x {triangles, points} x depth compare x depth write x colour mask (and the RGB_ONLY-without-Z alpha
// blend) is a pipeline made at create(). Lines are expanded on the CPU (gs_model's expandLine) to one point a pixel;
// the clear is two flat triangles. RGB_ONLY / FB_ONLY / ZB_ONLY with a write on failing pixels (plan.split) is drawn as
// two draws per group of primitives that cannot overlap (5.2), the alpha decided on the CPU where it is one value.
//
// The exact blend (batch 4b, RENDERER_2D_DESIGN.md 18 and 19): where the device has dynamic rendering local read
// (RhiLimits.localRead), the plans with a fractional blend factor (not exactBlend) are drawn by the READ pipelines
// instead: blend disabled, gs2d.frag's GS2D_DSTREAD build reads its own pixel of the target as an input attachment and
// computes the GS rule in integers. Their batches are cut into groups of primitives that cannot overlap (the split's
// rule), and a by-region barrier goes before each group when anything was drawn in the pass since the last one; the
// pass is begun readable. Every other plan is drawn through fixed function as before, in the same pass. Without local
// read (or with Options::blend kBlendFixed) every plan is fixed function: divergence D-2D-1.
//
// (Step 8 batch 2, RENDERER_3D_DESIGN.md 10.2) The barriers and the split's groups go by covered pixels (GsCoverMap,
// gs_cover.h) instead of by boxes: a reading primitive gets a barrier before it only when a pixel it covers was written
// since the last barrier (or it is the pass's first reading primitive and something was drawn before it), and a split
// group ends only before a primitive that shares a pixel with it. The box rule stays as Options::grouping kGroupBoxes.
// K2 (PATH1's triangle lists, thousands a kick) is drawn by the same path; between consecutive draws only the
// pipeline, bind groups and scissor that changed are recorded.
//
// (Vulkan R4, NOTES "Vulkan R4: picture features") Options::scaled, set before create(): the enhanced picture. The same
// lists are drawn into targets of the picture's size in the window (setScale: a factor per axis, not a whole number),
// positions scaled (a GS pixel edge x on the host pixel edge ceil(x * scale)), through the GS2D_SCALED builds of the
// shaders: the GPU's coverage and barycentric weights instead of the software GS's edge functions, the same texture
// function, alpha test, blend (the exact one by local read where the device has it) and Z. Line pixels and points are
// drawn as their GS pixel's rectangle, an IMAGE_BLIT as a filtered picture, and the texture filter options apply
// (Options::overlayFilter, worldFilter). Without it nothing here changes: the exact picture, 640 x 256.
//
// Needs a device made with rhi_init (headless is enough) offering dual-source blending and a D32F attachment,
// and for the exact picture shaderFloat64 (the RHI edit of decision U2): create() refuses otherwise. One thread.

#include "gs_cover.h"
#include "gs_plan.h"
#include "gs_state.h"
#include "shape_gpu.h"
#include "stereo.h"

#include "rhi.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace rc::rd
{
    // One primitive (or one flat triangle of the clear, or one point of a line) as the shaders read it: 44 words,
    // std430 (all 4-byte scalars).
    struct Gs2dPrim
    {
        int32_t px[3], py[3];      // window coordinates in 1/16 pixel (X - OFX); flat records: placed so the vertex
                                   // shader's half pixel lands where it should (points: pixel * 16)
        uint32_t rgba[3];          // vertex colours (flat records: rgba[2])
        float s[3], t[3], q[3];
        uint32_t z[3];             // vertex Z as sent (flat records: the final Z in z[2])
        uint32_t invArea[2];       // the double 1.0 / area, low and high words
        int32_t ea[3], eb[3];      // edge functions, area made positive (gsTriSetup)
        uint32_t ec[6];            // c[i] as double bits, low and high words
        uint32_t flags;            // Gs2dPrimFlags
        uint32_t blend;            // term 0-1, factor 2-3, ks 4-7, kd 8-11, config 12-13, fix 16-23, abcd 24-31
        uint32_t test;             // atst 0-2, aref 4-11, tfx 12-13, tcc 14, linear 15, wrapU 16-17, wrapV 18-19, tw 20-23, th 24-27
        uint32_t clampU, clampV;   // region MIN | MAX << 16
        uint32_t fault;            // bits 0-2: shader-side planted faults (Gs2dVk::kFault* >> 16); scaled: bits 8-9 the
                                   // texture filter (1 sharp bilinear, 2 footprint sampling), bits 10-14 its taps
        uint32_t reserved[3];      // zero; scaled: the scale per axis (two floats), the target's width | height << 16
    };
    static_assert(sizeof(Gs2dPrim) == 44 * 4, "Gs2dPrim is 44 words");

    enum Gs2dPrimFlags : uint32_t
    {
        kPrimFlat = 1u,          // no weights: colour rgba[2], Z z[2] (the clear, line pixels, points)
        kPrimIip = 2u,
        kPrimTme = 4u,
        kPrimFst = 8u,
        kPrimPartShift = 4u,     // bits 4-5: 0 discard where the alpha test fails, 2 discard where it passes, 3 alpha
                                 // by blend (no discard; out1.a 1 where it passes, 0 where it fails)
        kPrimBias = 1u << 6,     // the source bias of 4.3 is on
        kPrimEdgeBiasShift = 8u, // bits 8-10: the edge functions' top-left bias
        kPrimProbeUv = 1u << 11, // probe build: write uf, vf, fu, fv instead of w0, w1, w2, invQ
        kPrimFloatPos = 1u << 12, // (scaled) px, py hold floats in pixels, not 1/16-pixel integers
    };
    enum Gs2dPart : uint32_t
    {
        kPartPass = 0, kPartFail = 2, kPartAlphaBlend = 3,
    };

    class Gs2dVk
    {
    public:
        static constexpr uint32_t kWidth = 640, kHeight = 256;
        // Planted faults (RENDERER_2D_DESIGN.md 9.3); the TEXA fault is the reader's (Gif2dReader::Options).
        enum Fault : uint32_t
        {
            kFaultAtstLess = 1u << 0,       // ATST LEQUAL drawn as LESS
            kFaultDropFail = 1u << 1,       // the failing part of the split left out
            kFaultSplitPerBatch = 1u << 2,  // the split issued per batch instead of per group
            kFaultZGequal = 1u << 3,        // ZTST GREATER drawn as GEQUAL
            kFaultFixOffByOne = 1u << 4,    // FIX + 1
            kFaultColourSwap = 1u << 5,     // a vertex colour's R and G swapped
            kFaultNoBarrier = 1u << 6,      // (read mode) the barrier before a reading group left out
            kFaultOneGroup = 1u << 7,       // (read mode) a reading batch drawn as one group
            // (step 8 batch 2, RENDERER_3D_DESIGN.md 10.3 and 11.4) the pixel rule's and K2's faults
            kFaultNoFirstBarrier = 1u << 8,   // (read, pixel rule) no barrier at a pass's first reading primitive
            kFaultCoverOwnBatch = 1u << 9,    // (read, pixel rule) a reading batch sees only its own batch's stamps
            kFaultNoStampOther = 1u << 10,    // (read, pixel rule) non-reading primitives leave no stamps
            kFaultEpochNoBarrier = 1u << 11,  // (read, pixel rule) the read epoch advanced where a barrier was due, no barrier
            kFaultGequalAsGreater = 1u << 12, // ZTST GEQUAL drawn as GREATER
            kFaultZOffByOne = 1u << 13,       // the Z of a triangle's first vertex one more
            kFaultRepeatAsClamp = 1u << 14,   // CLAMP's REPEAT drawn as CLAMP
            kFaultNoQ = 1u << 15,             // Q left out (1.0 at every vertex)
            kFaultNoHalfPixel = 1u << 16,   // (shader) the half pixel left out of the position
            kFaultBiasAlways = 1u << 17,    // (shader) the bias applied where a < b
            kFaultTexelRow = 1u << 18,      // (shader) the texel fetch one row down
            kFaultDrawCulled = 1u << 19,      // a triangle the cull leaves out (no area, box outside the scissor) drawn
            kFaultCullDrawn = 1u << 20,       // every 16th triangle that would be drawn left out
        };
        // How the exact blend's barriers and the split's groups are decided (RENDERER_3D_DESIGN.md 10.2).
        enum Grouping : uint32_t
        {
            kGroupPixels = 0, // (default, step 8 batch 2) by covered pixels: GsCoverMap
            kGroupBoxes = 1,  // (step 7 batch 4b) groups of primitives with pairwise disjoint scissored boxes inside a batch
        };
        // How the plans with a fractional blend factor are drawn (RENDERER_2D_DESIGN.md 18.2).
        enum BlendMode : uint32_t
        {
            kBlendAuto = 0,  // the read where the device has local read, else fixed function
            kBlendFixed = 1, // fixed function (dual-source, 4.2), the bias as sourceBias says: D-2D-1
            kBlendRead = 2,  // the destination read; create() fails without local read
        };
        struct Options
        {
            BlendMode blend = kBlendAuto;
            // 4.3's source bias, for the fixed-function blend only (never set on a reading record). On: per inexact
            // layer -1..+1 against the GS on the RTX 2060's 8-bit blender, against -1..+2 without it (RENDERER_2D_DESIGN.md
            // 15.3, the batch 4 review's choice in 17.1).
            bool sourceBias = true;
            Grouping grouping = kGroupPixels;
            uint32_t faults = 0;
            // A measurement, not a way to draw (RENDERER_3D_DESIGN.md 18.5): every draw's scissor is cut to one pixel, so
            // the GPU time left is the draws, binds and barriers; the difference to a normal run is the fragments' time.
            bool measureNoFill = false;
            // (Vulkan R4) The enhanced picture (see the top of this file); read by create() only.
            bool scaled = false;
            // (scaled) The texture filter options (ps2_display_options.h OverlayFilter / WorldFilter values): the 2D
            // overlay's (triangles whose three vertices carry Q = 1.0's next float) and the world's.
            uint8_t overlayFilter = 0, worldFilter = 0;
        };
        struct Stats
        {
            uint64_t lists = 0, draws = 0, prims = 0, records = 0, linePixels = 0, points = 0, clears = 0, textures = 0;
            uint64_t splitPrims = 0, splitGroups = 0, decidedOnCpu = 0, unsupported = 0, spritesSkipped = 0;
            uint64_t culled = 0, beyondViewport = 0;
            uint64_t readPrims = 0, readGroups = 0, barriers = 0; // the exact blend: primitives drawn by READ, their groups, barriers issued
            uint64_t coverPixels = 0;  // pixels the cover map looked at or stamped (the pixel rule's work)
            uint64_t zAbove24 = 0;     // drawn triangles with a vertex Z at or above 2^24 (the shader clamps it)
        };
        // The last draw()'s figures: reading primitives, groups and barriers, and the GPU time of its command list
        // (timestamps from before the first pass to after the last; 0 where the device has no timestamps).
        struct ListStats
        {
            uint64_t readPrims = 0, readGroups = 0, barriers = 0, draws = 0;
            uint64_t prims = 0, splitGroups = 0, beyondViewport = 0, zAbove24 = 0, coverPixels = 0;
            uint64_t binds = 0;      // pipeline, bind group and scissor commands recorded (only what changed between draws)
            double gpuMs = 0.0;
            double buildMs = 0.0, coverMs = 0.0; // CPU: building the records and draws; of it, the cover map's spans and stamps
            uint32_t rangeStamps = 0, rangesUnstamped = 0; // (step 8 batch 4) record()'s ranges timed, and those past the cap
            uint64_t floatPrims = 0, floatVertices = 0; // (sub-pixel positions) triangles drawn at float positions; their vertices with a code
            uint64_t shapeBatches = 0, shapeTriangles = 0; // (way B) SHAPE_BATCH commands drawn, their triangles
        };

        Gs2dVk() = default;
        ~Gs2dVk();
        Gs2dVk(const Gs2dVk &) = delete;
        Gs2dVk &operator=(const Gs2dVk &) = delete;

        // Targets, shaders and every pipeline. False (and *why) when the device lacks a feature or creation failed.
        bool create(std::string *why = nullptr);
        void destroy();
        void setOptions(const Options &o) { m_opt = o; }
        // (Vulkan R4, scaled) The targets made again for the scale (at least 1 an axis; held to the device's largest
        // render target), their pictures resampled into the new ones (bilinear) and the depth cleared, recorded into
        // the caller's command list between two lists. False: not scaled, or the new targets could not be made (the old
        // ones stay). The scale in force and the targets' size:
        bool setScale(RhiCommandList cl, float sx, float sy);
        float scaleX() const { return m_sx; }
        float scaleY() const { return m_sy; }
        uint32_t targetWidth() const { return m_tw; }
        uint32_t targetHeight() const { return m_th; }
        bool scaled() const { return m_scaled; }
        const Options &options() const { return m_opt; }

        // The colour target `target` (0: FBP 0x0, 1: FBP 0x50) and the depth texture from CPU planes (640 x 256 RGBA
        // words; Z values below 2^24), both required.
        bool seed(uint32_t target, const uint32_t *rgba, const uint32_t *z);
        // Replays a draw list (TEXTURE, STATE, SCREEN_PRIMS, CLEAR, and (batch 5) IMAGE_BLIT into FBP 0x0 / 0x50, in list
        // order with the draws; scope and other commands are skipped) into the targets:
        // its own frame (rhi_wait_frame), submitted and waited for, with the GPU time in lastList().
        bool draw(const DrawList &list);
        // (batch 5, live) The same recorded into the caller's command list, in the caller's frame: no wait, no submit.
        // stamps: timestamps 0 and 1 of the frame slot around the passes (the caller reads them when the slot comes round).
        // (step 8 batch 4) ranges: begin, end command index pairs; with stamps, each pair that draws anything gets
        // timestamps 2 + 2k and 3 + 2k around its draws (k counts the stamped pairs, at most kMaxRangeStamps;
        // lastList().rangeStamps says how many).
        static constexpr uint32_t kMaxRangeStamps = 126u;
        // (NOTES "Vulkan: sub-pixel positions") subpix: the channel beside `list` (scaled only): its triangles' vertices with
        // a code are placed at their float positions (kPrimFloatPos). Null: the list's 1/16-pixel positions.
        bool record(const DrawList &list, RhiCommandList cl, bool stamps = false, const std::vector<uint32_t> *ranges = nullptr,
                    const SubpixSide *subpix = nullptr);
        // (batch 5, live) The colour target `target` put in SHADER_READ for the presenter to sample (the next record()
        // takes it back); its id, or 0.
        RhiTexture sampleTarget(RhiCommandList cl, uint32_t target);
        // (VR_DESIGN.md) The next record() draws a list with 3D blocks once an eye: the left eye into the targets, the right
        // one into a second set, made at its first use. Null: one picture, as ever. drewStereo(): the last record() did.
        void setStereo(const Stereo *s) { m_wantStereo = s && m_scaled && gpuShape(); if (m_wantStereo) m_stereo = *s; }
        bool drewStereo() const { return m_drewStereo; }
        RhiTexture sampleRight(RhiCommandList cl, uint32_t target);
        bool readRight(uint32_t target, std::vector<uint32_t> &rgba);
        // Read-back: the colour target as RGBA words (targetWidth() x targetHeight(): 640 x 256 unless scaled), the depth
        // as Z values (false if a depth is not an integer Z).
        bool readColour(uint32_t target, std::vector<uint32_t> &rgba);
        bool readDepth(std::vector<uint32_t> &z);
        // T7: the triangles of `list` drawn with the probe shader into an RGBA32_UINT target: per pixel the bits of
        // w0, w1, w2, invQ (uv false) or of uf, vf, fu, fv (uv true); 640 x 256 x 4 words, zero where nothing drew.
        bool probe(const DrawList &list, bool uv, std::vector<uint32_t> &out);

        const Stats &stats() const { return m_stats; }
        const ListStats &lastList() const { return m_last; }
        // The device has local read (known after create()), and whether the options in force draw by the read.
        bool readAvailable() const { return m_haveRead; }
        bool readMode() const { return m_haveRead && m_opt.blend != kBlendFixed; }
        // (Way B, NATIVE_3D_DESIGN.md 6) SHAPE_BATCH commands are drawn (scaled, a device with round-toward-zero floats,
        // the fixed-function blend: a batch has no read path); otherwise they are skipped, so a reader must not make them
        // (FrameReader::Options::gpuPrograms).
        bool gpuShape() const { return m_shape.ready() && !readMode(); }

    private:
        struct Draw
        {
            uint32_t target, key, first, count;
            RhiTexture texture;
            RhiRect scissor;
            bool points;
            bool read;    // a READ pipeline (key: readKey)
            bool barrier; // the first draw of a reading group: a barrier before it unless nothing was drawn since the last
            int32_t blit = -1; // (batch 5) an IMAGE_BLIT, not a draw: index into m_blits
            bool mesh = false; // (way B) records of the compute dispatch's output (m_meshOut)
            uint32_t indirect = 0; // (way B2) mesh: the batch whose draw command (m_meshCommands) it is
            uint32_t indirectCount = 1; // (way B3) mesh: the commands from there drawn by it (batches of one state)
        };
        struct Blit
        {
            uint32_t target;
            RhiRect rect;
            uint64_t offset; // in m_blitStage
            RhiTexture picture{}; // (scaled) the upload as a texture, drawn into the rectangle
        };
        std::vector<Blit> m_blits;
        const SubpixSide *m_subpix = nullptr; // record()'s, during build()
        uint32_t m_subpixMask = 0;            // the code's bits drawn (RC_VK_SUBPIXEL_BITS)
        std::vector<uint32_t> m_cmdDraw; // build(): the index of the first draw made from each command (and the count at the end)
        RhiBuffer m_blitStage{}; // the list's IMAGE_BLIT pixels (destroyed, deferred, once recorded)
        bool build(const DrawList &list, std::vector<Draw> &draws, std::vector<RhiTexture> &fresh, RhiCommandList cl);
        bool upload(const std::vector<Gs2dPrim> &records);
        void transition(RhiCommandList cl, RhiTexture t, RhiState &current, RhiState to);
        uint32_t pipelineKey(uint32_t config, bool alphaBlend, bool points, uint32_t compare, bool depthWrite, uint32_t mask) const;
        uint32_t readKey(bool points, uint32_t compare, bool depthWrite, uint32_t mask) const;

        Options m_opt;
        Stats m_stats;
        ListStats m_last;
        bool m_created = false, m_haveRead = false;
        RhiBindGroupLayout m_layouts[3]{};
        RhiBindGroupLayout m_readLayouts[3]{}; // group 0: the target as an input attachment (slot 0); groups 1 and 2 shared
        RhiShader m_vert{}, m_vertPoints{}, m_frag{}, m_fragProbe{}, m_fragRead{}, m_seedVert{}, m_seedFrag{};
        // (Vulkan R4) the enhanced picture: the scale, the targets' size, the picture blit
        bool m_scaled = false;
        float m_sx = 1.0f, m_sy = 1.0f;
        uint32_t m_tw = kWidth, m_th = kHeight;
        RhiShader m_blitVert{}, m_blitFrag{};
        RhiPipeline m_blitPipeline{};
        RhiSampler m_linear{};
        bool makeTargets(uint32_t w, uint32_t h, RhiTexture targets[2], RhiTexture &depth);
        void drawPicture(RhiCommandList cl, RhiTexture picture, uint32_t target, float x, float y, float w, float h, const RhiRect &scissor);
        RhiRect hostRect(int x0, int y0, int x1, int y1) const; // GS pixels x0..x1, y0..y1 inclusive as host pixels
        std::vector<RhiPipeline> m_pipelines; // by pipelineKey
        std::vector<RhiPipeline> m_readPipelines; // by readKey (64, where local read)
        RhiPipeline m_seedPipeline{}, m_probePipeline{};
        RhiSampler m_sampler{};
        RhiTexture m_targets[2]{}, m_depth{}, m_probeTarget{}, m_dummy{};
        RhiState m_targetState[2]{RHI_STATE_UNDEFINED, RHI_STATE_UNDEFINED}, m_depthState = RHI_STATE_UNDEFINED;
        RhiState m_probeState = RHI_STATE_UNDEFINED;
        RhiBuffer m_records[RHI_FRAMES_IN_FLIGHT]{}; // by frame slot (batch 5: live, lists of two frames are in flight)
        uint64_t m_recordBytes[RHI_FRAMES_IN_FLIGHT] = {};
        std::unordered_map<uint32_t, RhiTexture> m_textures; // TEXTURE id -> its latest upload
        std::vector<RhiTexture> m_retired;                    // replaced uploads, given back after the next submit
        // The replaced uploads kept for later ones of the same size. The game changes about 17 of its animated textures 20
        // times a second, and a new texture is a memory allocation of the driver's each: 1.3 - 2.4 ms on the window's
        // thread in one picture. A texture is used again once the frames that may read it are done; one nobody wanted
        // for a while goes.
        struct Spare
        {
            RhiTexture texture;
            uint64_t frame; // rhi_frame_number when given back
        };
        std::unordered_map<uint32_t, std::vector<Spare>> m_spare; // width | height << 16 -> oldest first
        std::unordered_map<uint32_t, uint32_t> m_texSize;         // texture -> its key in m_spare
        uint64_t m_spareLooked = 0; // the frame the old ones were last looked for
        RhiTexture takeTexture(uint32_t w, uint32_t h);
        void giveBackRetired();
        RhiBuffer m_texStage[RHI_FRAMES_IN_FLIGHT]{};
        uint64_t m_texStageBytes[RHI_FRAMES_IN_FLIGHT] = {};
        std::vector<Gs2dPrim> m_scratch;
        // (VR_DESIGN.md) The right eye's targets, in the ordinary ones' place while its picture is drawn or read.
        bool m_wantStereo = false, m_stereoList = false, m_drewStereo = false;
        Stereo m_stereo;
        RhiTexture m_rightTargets[2]{}, m_rightDepth{};
        RhiState m_rightState[2]{RHI_STATE_UNDEFINED, RHI_STATE_UNDEFINED}, m_rightDepthState = RHI_STATE_UNDEFINED;
        uint32_t m_rightW = 0, m_rightH = 0;
        uint32_t m_eyeRecords = 0, m_eyeBatches = 0;  // the first record and draw command of the right eye's copies
        std::vector<uint32_t> m_meshConstEntries;     // the first word of each entry in m_meshConsts
        bool rightTargets(RhiCommandList cl);
        void swapEyes();
        // (Way B) The list's SHAPE_BATCH and SHAPE_MESH commands: the compute shader's input, made by build() (shape.comp:
        // batches, constants, streamed triangles), its output records and its draw commands, a buffer of each per frame
        // slot.
        ShapeGpu m_shape;
        std::vector<uint32_t> m_meshBatches, m_meshConsts, m_meshData;
        uint32_t m_meshRecords = 0;
        int32_t m_meshConstsAt = -1; // the list's last SHAPE_CONSTS: its first word in m_meshConsts
        uint32_t m_meshConstsLast = 0, m_meshConstsLastBytes = 0; // (way B5) the last entry's word and size
        RhiBuffer m_meshIn[RHI_FRAMES_IN_FLIGHT]{}, m_meshOut[RHI_FRAMES_IN_FLIGHT]{}, m_meshCommands[RHI_FRAMES_IN_FLIGHT]{};
        uint64_t m_meshInBytes[RHI_FRAMES_IN_FLIGHT] = {}, m_meshOutBytes[RHI_FRAMES_IN_FLIGHT] = {}, m_meshCommandBytes[RHI_FRAMES_IN_FLIGHT] = {};
        // The constants' entry: its first word in m_meshConsts (the last one again when they are the same). (Way B5)
        // An entry is `bytes` long: the twenty quadwords, and the skin program's bones after them.
        uint32_t meshConsts(const uint8_t *consts, uint32_t bytes);
        bool meshUpload(RhiCommandList cl);
        // (Way B2) The kept meshes on the GPU (the store): their bytes uploaded at their first draw, at `word`, found by
        // their serial (rc::rd::draw3d). The SHAPE_MESH batches of the list being built: their triangles' places are
        // set by meshUpload once the meshes are in the store.
        struct MeshRef
        {
            uint32_t batch;   // index in m_meshBatches
            uint64_t serial;
            uint32_t offset;  // the triangles' first byte in the mesh
            uint32_t bytes;   // the triangles' bytes
        };
        std::vector<MeshRef> m_meshRefs;
        struct Resident
        {
            uint64_t word;    // in m_store
            uint64_t bytes;   // the mesh's, rounded up to 16
            uint64_t used;    // m_frames when last drawn
        };
        std::unordered_map<uint64_t, Resident> m_resident;
        RhiBuffer m_store{};
        uint64_t m_storeBytes = 0, m_storeUsed = 0;
        RhiBuffer m_storeStage[RHI_FRAMES_IN_FLIGHT]{};
        uint64_t m_storeStageBytes[RHI_FRAMES_IN_FLIGHT] = {};
        uint64_t m_frames = 0;
    public:
        struct StoreStats
        {
            uint64_t uploads = 0, uploadBytes = 0, grown = 0, resets = 0, missing = 0, storeBytes = 0, storeUsed = 0, resident = 0;
        };
        const StoreStats &storeStats() const { return m_storeStats; }
    private:
        StoreStats m_storeStats;
        GsCoverMap m_cover;          // the pixel rule (Options::grouping kGroupPixels)
        std::vector<GsSpan> m_spans; // the covered pixels of the batch being flushed
    };
}
