#include "gif2d_reader.h"

#include "../gfx/draw3d_record.h"
#include "../gfx/draw2d_record.h"

#include "../gfx/tags.h"
#include "../record/chain_walk.h"
#include "gs_model.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>

namespace rc::rd
{
    using namespace rc::rec;

    bool path1Writes(uint8_t addr)
    {
        // PATH1's registers (RENDERER_3D_DESIGN.md 3.5: PRIM, RGBAQ, ST, XYZ2/3, TEX0_1, CLAMP_1, TEX1_1, MIPTBP1/2_1,
        // TEXA, SCISSOR_1, ALPHA_1, TEST_1, PABE, ZBUF_1) and the other vertex registers (UV, XYZF2, XYZF3, FOG). Used
        // only after a guard of the VIF1 reader stopped a kick: those registers are then no longer known.
        switch (addr)
        {
        case kGsPrim: case kGsRgbaq: case kGsSt: case kGsUv: case kGsXyzf2: case kGsXyz2: case kGsXyzf3: case kGsXyz3: case kGsFog:
        case kGsTex0: case kGsClamp: case kGsTex1: case kGsMiptbp1: case kGsMiptbp2: case kGsTexa: case kGsScissor: case kGsAlpha:
        case kGsTest: case kGsPabe: case kGsZbuf:
            return true;
        default:
            return false;
        }
    }

    namespace
    {
        // The defaults of RENDERER_2D_DESIGN.md 3.1 for a register a draw needs and the reader does not know.
        bool defaultOf(uint8_t addr, uint64_t &v)
        {
            switch (addr)
            {
            case kGsZbuf: case kGsZbuf + 1: v = 0x10000A0u; return true;
            case kGsPabe: v = 0; return true;
            case kGsFba: case kGsFba + 1: v = 0; return true;
            case kGsColclamp: v = 1; return true;
            case kGsDthe: v = 0; return true;
            case kGsPrmodecont: v = 1; return true;
            case kGsTex1: case kGsTex1 + 1: v = 0x60u; return true;
            case kGsClamp: case kGsClamp + 1: v = 5u; return true;
            case kGsTexa: v = 0x80u; return true;
            default: return false;
            }
        }
        bool isVertexReg(uint8_t a) { return a == kGsXyz2 || a == kGsXyzf2 || a == kGsXyz3 || a == kGsXyzf3; }
        // The Q the reference GS gives a vertex for a written Q (gif_walk.cpp's referenceQ: 0.0 reads as 1.0).
        inline uint32_t referenceQ(uint32_t bits)
        {
            float q;
            std::memcpy(&q, &bits, 4);
            return q == 0.0f ? 0x3F800000u : bits;
        }
        // (P2 step 9 batch 2) The tags Options::path1Direct recognises: the fields the walker reads (NLOOP, PRE, FLG, NREG;
        // EOP and, without PRE, the PRIM field change nothing it does) and the first three descriptors.
        constexpr uint64_t kTagFields = 0x7FFFull | (1ull << 46) | (3ull << 58) | (15ull << 60);
        constexpr uint64_t kTriangleTag = 3ull | (3ull << 60); // NLOOP 3, PACKED, NREG 3
        constexpr uint64_t kTriangleRegs = 0x512u;             // ST, RGBAQ, XYZ2
        bool isLatchReg(uint8_t a) { return a == kGsRgbaq || a == kGsSt || a == kGsUv || a == kGsFog; }
        bool usesTexa(const Tex0 &t)
        {
            if (t.psm == kPsmCt24 || t.psm == kPsmCt16 || t.psm == kPsmCt16s)
                return true;
            return t.indexed() && (t.cpsm == kPsmCt16 || t.cpsm == kPsmCt16s);
        }
        // Two triangles whose six vertices are the four corners of an axis-aligned rectangle.
        bool rectanglePair(const GsVertex *a, const GsVertex *b)
        {
            uint16_t xs[2], ys[2];
            uint32_t nx = 0, ny = 0;
            const GsVertex *v[6] = {a, a + 1, a + 2, b, b + 1, b + 2};
            for (const GsVertex *p : v)
            {
                bool hx = false, hy = false;
                for (uint32_t i = 0; i < nx; ++i)
                    hx |= xs[i] == p->x;
                for (uint32_t i = 0; i < ny; ++i)
                    hy |= ys[i] == p->y;
                if (!hx)
                {
                    if (nx == 2)
                        return false;
                    xs[nx++] = p->x;
                }
                if (!hy)
                {
                    if (ny == 2)
                        return false;
                    ys[ny++] = p->y;
                }
            }
            if (nx != 2 || ny != 2)
                return false;
            // Each triangle has three distinct corners.
            for (const GsVertex *t : {a, b})
                for (int i = 0; i < 3; ++i)
                    for (int j = i + 1; j < 3; ++j)
                        if (t[i].x == t[j].x && t[i].y == t[j].y)
                            return false;
            return true;
        }
    }

    Gif2dReader::Gif2dReader() : Gif2dReader(Options{}) {}

    Gif2dReader::Gif2dReader(Options options) : m_opt(options), m_cache(m_shadow.memory())
    {
        m_shadow.setObserver(this);
        m_path1Feed.self = this;
        if (m_opt.frameUploads)
            m_shadow.memory().setTransferLog(&m_xfers);
    }

    void Gif2dReader::flushUploads()
    {
        if (m_xfers.empty())
            return;
        const GsMemory &mem = m_shadow.memory();
        // One rectangle a target: the union of the transfers since the last flush (no draw lies between them, and the
        // pixels are read from the shadow, which holds the last value of each).
        int x0[2] = {INT32_MAX, INT32_MAX}, y0[2] = {INT32_MAX, INT32_MAX}, x1[2] = {-1, -1}, y1[2] = {-1, -1};
        size_t keep = 0;
        for (size_t i = 0; i < m_xfers.size(); ++i)
        {
            const GsMemory::TransferRect &r = m_xfers[i];
            ++m_stats.frameUploads;
            // CT32 at FBW 10 from a page-row boundary: in a 640-wide buffer FBP 0x50 is line 256 of FBP 0x0, so a transfer
            // is placed by its line in [0, 512) (the Europe loading screen uploads 640 x 512 at FBP 0x0, both buffers).
            const uint32_t page = r.dbp / 32u;
            if (r.dbw != 10u || r.psm != kPsmCt32 || (r.dbp % 32u) != 0u || (page % 10u) != 0u || page / 10u * 32u >= 512u)
            {
                ++m_stats.frameUploadsOther;
                continue;
            }
            const int base = static_cast<int>(page / 10u * 32u);
            const int gx0 = static_cast<int>(r.x), gx1 = static_cast<int>(std::min<uint32_t>(r.x + r.w, 640u)) - 1;
            const int gy0 = base + static_cast<int>(r.y), gy1 = std::min(base + static_cast<int>(r.y + r.h), 512) - 1;
            for (int t = 0; t < 2; ++t)
            {
                const int ty0 = std::max(gy0, t * 256) - t * 256, ty1 = std::min(gy1, t * 256 + 255) - t * 256;
                if (ty1 < ty0 || gx1 < gx0)
                    continue;
                x0[t] = std::min(x0[t], gx0);
                x1[t] = std::max(x1[t], gx1);
                y0[t] = std::min(y0[t], ty0);
                y1[t] = std::max(y1[t], ty1);
            }
            // A transfer whose data has not all arrived (it goes on in the next kick) is copied again at the next flush.
            if (r.serial == mem.serial() && mem.transferOpen())
            {
                m_xfers[keep++] = r;
                --m_stats.frameUploads;
            }
        }
        m_xfers.resize(keep);
        for (int t = 0; t < 2; ++t)
        {
            if (x1[t] < x0[t] || y1[t] < y0[t])
                continue;
            closePrims();
            const uint32_t w = static_cast<uint32_t>(x1[t] - x0[t] + 1), h = static_cast<uint32_t>(y1[t] - y0[t] + 1);
            DrawCmd &c = m_list.add(kOpImageBlit);
            c.a = t ? 0x50u : 0u;
            c.b = static_cast<uint32_t>(x0[t]) | static_cast<uint32_t>(y0[t]) << 16;
            c.c = w | h << 16;
            std::vector<uint32_t> row(w);
            for (uint32_t y = 0; y < h; ++y)
            {
                for (uint32_t x = 0; x < w; ++x)
                    row[x] = mem.read32(t ? 0x50u * 32u : 0u, 10u, static_cast<uint32_t>(x0[t]) + x, static_cast<uint32_t>(y0[t]) + y);
                m_list.append(row.data(), w * 4u);
            }
            ++m_stats.frameUploadBlits;
        }
    }

    void Gif2dReader::Path1Feed::reg(uint8_t addr, uint64_t value)
    {
        if (addr >= kGsBitbltbuf && addr <= kGsHwreg)
        {
            // Never seen on PATH1 (RENDERER_3D_DESIGN.md 3.5); applied as PATH3 applies it, and counted.
            ++self->m_stats.path1Transfers;
            ++self->m_regSerial;
            self->m_shadow.memory().writeRegister(addr, value);
            self->m_regs[addr] = value;
            self->m_prov[addr] = kProvStream;
            return;
        }
        if (codes && (addr == kGsXyz2 || addr == kGsXyz3 || addr == kGsXyzf2 || addr == kGsXyzf3))
        {
            const uint32_t at = self->m_path1Walker.packedAt();
            if (at != ~0u)
                self->m_vertexCode = codes[at / 16u];
        }
        self->reg(addr, value);
        self->m_vertexCode = 0u;
    }

    void Gif2dReader::Path1Feed::image(const uint8_t *data, uint32_t bytes)
    {
        ++self->m_stats.path1Transfers;
        self->m_shadow.memory().imageData(data, bytes);
    }

    void Gif2dReader::beginPath1Kick()
    {
        closePrims();
        m_kickFirstCmd = static_cast<uint32_t>(m_list.cmds.size());
        m_kickPrims = m_kickDropped = m_kickTransfers = 0;
        ++m_stats.path1Kicks;
        m_inPath1 = true;
    }

    void Gif2dReader::feedPath1(const uint8_t *data, uint32_t bytes, const uint32_t *codes)
    {
        if (!m_started)
            return;
        ++m_stats.path1Packets;
        m_stats.path1Bytes += bytes;
        if (m_opt.path1Direct && bytes >= 16u && !m_path1Walker.tagOpen())
        {
            // (P2 step 9 batch 2, RENDERER_P2_DESIGN.md 4.4) The fast reader's sink. With no tag open the packet starts
            // with a tag, so what the walker would do with it depends on the packet's bytes and the reader's state only.
            uint64_t lo, hi;
            std::memcpy(&lo, data, 8);
            std::memcpy(&hi, data + 8, 8);
            if (bytes == 160u && (lo & kTagFields) == kTriangleTag && (hi & 0xFFFu) == kTriangleRegs)
            {
                uint32_t nine[36];
                std::memcpy(nine, data + 16, sizeof(nine));
                const uint32_t corners[3] = {codes ? codes[3] : 0u, codes ? codes[6] : 0u, codes ? codes[9] : 0u};
                if (path1Triangle(nine, codes ? corners : nullptr))
                {
                    ++m_stats.path1Triangles;
                    return;
                }
                ++m_stats.path1TrianglesWalked;
            }
            else if (bytes == 16u && (lo & 0x7FFFu) == 0u && !((lo >> 46) & 1u))
            {
                // NLOOP 0 without PRE: the walker reads the tag and nothing else (the next packet starts a tag again).
                ++m_stats.path1Flushes;
                return;
            }
            else if (m_opt.stateMemo && stateOnlyPacket(data, bytes))
            {
                const bool bytesOnly = fastFault(Options::kFastFaultStateMemo);
                if (m_stateMemoValid && bytes == m_stateMemo.size() && static_cast<int64_t>(m_cycle) != m_opt.faultCycle &&
                    (bytesOnly || (m_regSerial == m_stateMemoRegSerial && m_shadow.memory().writes() == m_stateMemoWrites)) &&
                    std::memcmp(data, m_stateMemo.data(), bytes) == 0)
                {
                    ++m_stats.stateMemoHits;
                    return;
                }
                ++m_stats.path1Walked;
                m_path1Feed.codes = codes;
                m_path1Walker.feed(data, bytes, m_path1Feed);
                m_path1Feed.codes = nullptr;
                m_stateMemo.assign(data, data + bytes);
                m_stateMemoRegSerial = m_regSerial;
                m_stateMemoWrites = m_shadow.memory().writes();
                m_stateMemoValid = true;
                return;
            }
            else
                ++m_stats.path1Walked;
        }
        m_path1Feed.codes = codes;
        m_path1Walker.feed(data, bytes, m_path1Feed);
        m_path1Feed.codes = nullptr;
        // Every PATH1 packet is one tag with EOP (RENDERER_3D_DESIGN.md 3.5): one left open is counted, and the next
        // packet continues it as the GS would.
        if (m_path1Walker.tagOpen())
            ++m_stats.path1OpenTags;
    }

    void Gif2dReader::endPath1Kick(bool guarded)
    {
        closePrims();
        m_inPath1 = false;
        if (!guarded)
            return;
        ++m_stats.path1Guarded;
        ++m_regSerial;
        for (uint32_t a = 0; a < kGsRegFile; ++a)
            if (path1Writes(static_cast<uint8_t>(a)))
                m_prov[a] = kProvUnknown;
        m_queued = 0;
        m_stateDirty = true;
    }

    void Gif2dReader::open(const FileInfo &) {}

    void Gif2dReader::keyframe(const Keyframe &kf)
    {
        // The first keyframe, and one after a save-state load, start the shadow; later ones hold the same texture memory.
        if (m_started && !(kf.header.flags & kKeyAfterStateLoad))
            return;
        if (!m_shadow.loadKeyframe(kf))
            return;
        ++m_regSerial;
        std::memset(m_prov, 0, sizeof(m_prov));
        if (const StateChunk *regs = kf.find(kStateGsRegs); m_opt.seed && regs && regs->bytes >= kGsRegFile * 8u)
        {
            std::memcpy(m_regs, regs->data, kGsRegFile * 8u);
            for (uint32_t a = 0; a < kGsRegFile; ++a)
                if (a != kGsHwreg)
                    m_prov[a] = kProvSeeded;
        }
        m_queued = 0;
        m_stateDirty = true;
        m_started = true;
        ++m_stats.keyframesLoaded;
    }

    void Gif2dReader::cycleBegin(uint64_t cycle)
    {
        m_list.clear();
        m_subpix.clear();
        m_shapeConstsValid = false;
        m_shapeBatchEnd = ~size_t(0);
        m_cycle = cycle;
        m_cycleRegWrites = 0;
        m_primsOpen = false;
        m_haveListState = false;
        m_cyclePrims = 0;
        m_kickFirstCmd = 0;
    }

    void Gif2dReader::cycleEnd(const CycleInfo &, const uint8_t *)
    {
        if (!m_xfers.empty())
            flushUploads();
        closePrims();
        ++m_stats.cycles;
    }

    void Gif2dReader::feed(const uint8_t *data, uint32_t bytes)
    {
        if (bytes)
            m_shadow.path3(data, bytes);
    }

    void Gif2dReader::startBlank()
    {
        ++m_regSerial;
        std::memset(m_prov, 0, sizeof(m_prov));
        m_queued = 0;
        m_stateDirty = true;
        m_started = true;
    }

    void Gif2dReader::feedPath3(const uint8_t *data, uint32_t bytes)
    {
        if (!m_started)
            return;
        closePrims();
        m_kickFirstCmd = static_cast<uint32_t>(m_list.cmds.size());
        m_kickPrims = m_kickDropped = m_kickTransfers = 0;
        ++m_stats.kicks;
        feed(data, bytes);
        closePrims();
    }

    void Gif2dReader::kick(const KickView &k, const RamView &ram)
    {
        if (!m_started)
            return;
        closePrims();
        m_kickFirstCmd = static_cast<uint32_t>(m_list.cmds.size());
        m_kickPrims = m_kickDropped = m_kickTransfers = 0;
        // Channel 1 (PATH1) comes in through beginPath1Kick / feedPath1 / endPath1Kick (FrameReader).
        if (k.channel != 2u)
            return;
        ++m_stats.kicks;
        if (m_opt.seed && k.regs)
            for (uint32_t a = 0; a < kGsRegFile; ++a)
                if (m_prov[a] == kProvUnknown && a != kGsHwreg)
                {
                    m_regs[a] = k.regs[a];
                    m_prov[a] = kProvSeeded;
                    m_stateDirty = true;
                    ++m_regSerial;
                }
        const GsMemory &mem = m_shadow.memory();
        const uint64_t transfersBefore = mem.stats().transfers, imageBefore = m_shadow.walker().stats().imageBytes;
        const uint64_t droppedBefore = m_shadow.walker().stats().droppedBytes;
        const uint64_t trx[4] = {mem.bitbltbuf(), mem.trxpos(), mem.trxreg(), mem.trxdir()};

        // Spans in stream order; each becomes a scope command where the walk passes its offset.
        std::vector<uint32_t> order(k.spanCount);
        for (uint32_t i = 0; i < k.spanCount; ++i)
            order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&k](uint32_t a, uint32_t b) { return k.spans[a].streamOffset < k.spans[b].streamOffset; });
        struct Feed final : WalkVisitor
        {
            Gif2dReader *self;
            const KickView *k;
            const std::vector<uint32_t> *order;
            uint32_t next = 0;
            void scope(const Span &s) { self->scope(s); }
            void until(uint32_t offset)
            {
                while (next < order->size() && k->spans[(*order)[next]].streamOffset <= offset)
                    scope(k->spans[(*order)[next++]]);
            }
            void range(const WalkRange &r) override
            {
                if (r.isTag || !r.bytes)
                {
                    until(r.streamOffset);
                    return;
                }
                uint32_t at = 0;
                while (true)
                {
                    until(r.streamOffset + at);
                    // The next span inside this range: feed up to it (spans sit on quadwords).
                    uint32_t end = r.bytes;
                    if (next < order->size())
                    {
                        const uint32_t so = k->spans[(*order)[next]].streamOffset;
                        if (so < r.streamOffset + r.bytes)
                            end = (so - r.streamOffset) & ~15u;
                    }
                    if (end <= at)
                        end = std::min(r.bytes, at + 16u);
                    self->feed(r.data + at, end - at);
                    at = end;
                    if (at >= r.bytes)
                        break;
                }
            }
        } feed;
        feed.self = this;
        feed.k = &k;
        feed.order = &order;
        m_kick = &k;
        const WalkResult w = walkChain(k, ram, &feed);
        feed.until(~0u);
        m_kick = nullptr;
        if (!m_xfers.empty())
            flushUploads();
        closePrims();
        m_stats.absentPages += w.absentPageReads;
        m_stats.walkerDropped += m_shadow.walker().stats().droppedBytes - droppedBefore;

        const uint64_t trxAfter[4] = {mem.bitbltbuf(), mem.trxpos(), mem.trxreg(), mem.trxdir()};
        for (uint32_t i = 0; i < 4; ++i)
        {
            m_regs[kGsBitbltbuf + i] = trxAfter[i];
            if (trxAfter[i] != trx[i])
                m_prov[kGsBitbltbuf + i] = kProvStream;
        }
        m_kickTransfers = static_cast<uint32_t>((mem.stats().transfers - transfersBefore) + (m_shadow.walker().stats().imageBytes != imageBefore));
        if (m_kickTransfers && (m_kickPrims || m_kickDropped))
            ++m_stats.kicksWithTransfersAndDraws;
    }

    void Gif2dReader::scope(const Span &s)
    {
        if (!s.tag || (s.op != rc::gfx::OpBegin && s.op != rc::gfx::OpEnd))
            return;
        closePrims();
        DrawCmd &c = m_list.add(s.op == rc::gfx::OpBegin ? kOpScopeBegin : kOpScopeEnd, s.tag->payload, s.tag->payloadBytes);
        c.a = s.tag->kind;
        c.b = s.tag->seq;
        c.c = s.guestAddr;
        ++m_stats.scopeCmds;
    }

    void Gif2dReader::reg(uint8_t addr, uint64_t value)
    {
        ++m_regSerial;
        if (static_cast<int64_t>(m_cycle) == m_opt.faultCycle && addr == m_opt.faultN)
        {
            ++m_cycleRegWrites;
            return; // planted fault: every write of this register in the cycle is lost
        }
        ++m_stats.regWrites;
        if (addr >= 0x80u)
            return;
        m_regs[addr] = value;
        m_prov[addr] = kProvStream;
        if (addr == kGsTex0 || addr == kGsTex0 + 1)
        {
            // (step 8 batch 2) The GS's CLUT buffer: a TEX0 write loads it from memory as CLD says, and an indexed texture
            // is read through it, not through memory as it is at the draw (PATH3 re-uploads palettes between kicks while
            // PATH1 keeps drawing with the TEX0 it wrote earlier).
            if (!m_opt.clutMemo)
            {
                if (m_clut.write(m_shadow.memory(), Tex0::unpack(value), m_regs[kGsTexclut]))
                    ++m_stats.clutLoads;
            }
            else
            {
                // (P2 step 9 batch 2) The CLUT memo: a write is idempotent (Clut::write with CLD 0-5 leaves the buffer and CBP0/1
                // as the same write left them, if memory and TEXCLUT are unchanged), so the same TEX0 again changes nothing.
                const uint64_t texclut = m_regs[kGsTexclut], writes = m_shadow.memory().writes();
                if (m_clutMemoValid && value == m_clutMemoTex0 && texclut == m_clutMemoTexclut &&
                    (writes == m_clutMemoWrites || fastFault(Options::kFastFaultClutMemo)))
                    ++m_stats.clutMemoHits;
                else
                {
                    const uint64_t hits = m_clutLoads.hits;
                    m_clutLoads.faultIgnoreWrites = fastFault(Options::kFastFaultClutMemo);
                    if (m_clut.writeMemo(m_shadow.memory(), Tex0::unpack(value), texclut, m_clutLoads))
                        ++m_stats.clutLoads;
                    m_stats.clutLoadsFromMemo += m_clutLoads.hits - hits;
                    m_clutMemoValid = true;
                    m_clutMemoTex0 = value;
                    m_clutMemoTexclut = texclut;
                    m_clutMemoWrites = writes;
                }
            }
            m_stateDirty = true;
        }
        if (isVertexReg(addr))
        {
            vertex(addr, value);
            return;
        }
        if (addr == kGsPrim)
            m_queued = 0;
        if (addr == kGsScanmsk || addr == kGsDimx || addr == kGsTexclut || addr == kGsFogcol || addr == kGsFog || addr == kGsTex2 ||
            addr == kGsTex2 + 1)
            ++m_stats.sideRegs[addr];
        if (!isLatchReg(addr))
            m_stateDirty = true;
    }

    void Gif2dReader::draw2d(uint32_t index, bool textured, uint64_t lo, uint64_t hi)
    {
        if (index == 0u)
        {
            std::memcpy(m_draw2dPlace, &lo, 8);
            std::memcpy(m_draw2dPlace + 2, &hi, 8);
            return;
        }
        if (textured && (index & 1u))
        {
            m_draw2dAt[0] = lo;
            m_draw2dAt[1] = hi;
            return;
        }
        uint32_t q = 0x3F800000u; // a tag's without ST
        uint64_t at = lo, zrgba = hi;
        if (textured)
        {
            at = m_draw2dAt[0];
            zrgba = m_draw2dAt[1];
            q = static_cast<uint32_t>(hi);
            reg(kGsSt, lo);
        }
        float xy[2];
        std::memcpy(xy, &at, 8);
        const draw2d::Placed x = draw2d::place(m_draw2dPlace[0], xy[0], m_draw2dPlace[1]),
                             y = draw2d::place(m_draw2dPlace[2], xy[1], m_draw2dPlace[3]);
        reg(kGsRgbaq, zrgba >> 32 | static_cast<uint64_t>(q) << 32);
        float qv;
        std::memcpy(&qv, &q, 4);
        m_vertexQ = qv == 0.0f ? 0x3F800000u : q; // as the GS (gif_walk.cpp referenceQ)
        // A line always has its code, so that the renderer draws its ends where they are (a line without: the PS2's pixels).
        const uint32_t type = static_cast<uint32_t>(m_regs[kGsPrim] & 7u);
        m_vertexCode = type == kPrimLine || type == kPrimLineStrip ? draw2d::codeAlways(x, y) : draw2d::codeOf(x, y);
        ++m_stats.draw2dVertices;
        reg(kGsXyz2, static_cast<uint64_t>(x.fixed) | static_cast<uint64_t>(y.fixed) << 16 | zrgba << 32);
        m_vertexCode = 0u;
    }

    bool Gif2dReader::stateOnlyPacket(const uint8_t *data, uint32_t bytes)
    {
        // One PACKED tag whose data are register writes that leave the vertex queue, the vertex Q and GS memory alone:
        // PRIM, TEX0 and CLAMP descriptors, NOP, and A+D to any register below the transfer registers (0x50) except RGBAQ,
        // ST, UV, XYZF2, XYZ2 (0x01-0x05), XYZF3 and XYZ3. Writing such a packet twice in a row is writing it once.
        if (bytes < 32u)
            return false;
        uint64_t lo, hi;
        std::memcpy(&lo, data, 8);
        std::memcpy(&hi, data + 8, 8);
        const uint32_t nloop = static_cast<uint32_t>(lo & 0x7FFFu);
        uint32_t nreg = static_cast<uint32_t>(lo >> 60) & 15u;
        if (nreg == 0u)
            nreg = 16u;
        if (((lo >> 58) & 3u) != 0u || nloop == 0u || 16u + static_cast<uint64_t>(nloop) * nreg * 16u != bytes)
            return false;
        bool anyAd = false;
        for (uint32_t i = 0; i < nreg; ++i)
        {
            const uint32_t d = static_cast<uint32_t>(hi >> (4u * i)) & 15u;
            if (d == 0xEu)
                anyAd = true;
            else if (d != 0x0u && (d < 0x6u || d > 0x9u) && d != 0xFu)
                return false;
        }
        if (anyAd)
            for (uint32_t l = 0; l < nloop; ++l)
                for (uint32_t i = 0; i < nreg; ++i)
                    if (((hi >> (4u * i)) & 15u) == 0xEu)
                    {
                        const uint8_t a = data[16u + (l * nreg + i) * 16u + 8u];
                        if ((a >= 0x01u && a <= 0x05u) || a == 0x0Cu || a == 0x0Du || a >= 0x50u)
                            return false;
                    }
        return true;
    }

    bool Gif2dReader::feedPath1Triangle(const uint32_t *nine, const uint32_t *codes)
    {
        // feedPath1's first branch for a 160-byte packet with the triangle tag: the same conditions, the same counters.
        if (!m_started || !m_opt.path1Direct || m_path1Walker.tagOpen() || !path1Triangle(nine, codes))
            return false;
        ++m_stats.path1Packets;
        m_stats.path1Bytes += 160u;
        ++m_stats.path1Triangles;
        ++m_stats.path1FastTriangles;
        return true;
    }

    bool Gif2dReader::shapeState()
    {
        if (!m_started || m_path1Walker.tagOpen() || m_queued != 0u || (m_regs[kGsPrim] & 7u) != kPrimTriangle)
        {
            ++m_stats.shapeDropped;
            return false;
        }
        if (!m_xfers.empty())
            flushUploads();
        if (m_stateDirty || m_shadow.memory().serial() != m_stateSerial)
        {
            buildState(m_state, m_needSeeded, m_needDefault, m_dropReason);
            m_plan = planState(m_state);
            m_stateSerial = m_shadow.memory().serial();
            m_stateDirty = false;
        }
        if (m_dropReason)
        {
            ++m_stats.shapeDropped;
            return false;
        }
        closePrims();
        emitState(m_state, m_plan);
        return true;
    }

    void Gif2dReader::shapeBatch(uint32_t program, const uint8_t *consts, uint32_t constBytes, const uint8_t *tris, uint32_t count)
    {
        if (constBytes > kShapeConstMaxBytes || !shapeState())
            return;
        const uint32_t triBytes = shapeTriangleBytes(program);
        // (Way B3) Right after a batch of the same program and constants (nothing written between: the same state), the
        // triangles join it: one batch and one draw for the many one-triangle blocks of the effects.
        if (m_shapeBatchEnd == m_list.cmds.size() && m_list.cmds.back().op == kOpShapeBatch && m_list.cmds.back().b + count <= 64u &&
            m_shapeBatchProgram == program && m_shapeBatchConstBytes == constBytes && std::memcmp(m_shapeBatchConsts, consts, constBytes) == 0)
        {
            DrawCmd &last = m_list.cmds.back();
            last.b += count;
            m_list.append(tris, count * triBytes);
            std::memcpy(m_list.payload.data() + last.payloadOffset + 4u, &last.b, 4u); // the head's count
            ++m_stats.shapeBatchesJoined;
        }
        else
        {
            const uint32_t head[4] = {program, count, constBytes, 0u};
            DrawCmd &c = m_list.add(kOpShapeBatch, head, 16u);
            c.a = program;
            c.b = count;
            c.d = m_cyclePrims;
            m_list.append(consts, constBytes);
            m_list.append(tris, count * triBytes);
            m_shapeBatchEnd = m_list.cmds.size();
            m_shapeBatchProgram = program;
            m_shapeBatchConstBytes = constBytes;
            std::memcpy(m_shapeBatchConsts, consts, constBytes);
        }
        m_cyclePrims += count;
        m_kickPrims += count;
        ++m_stats.shapeBatches;
        m_stats.shapeTriangles += count;
    }

    void Gif2dReader::shapeMesh(uint32_t program, const uint8_t *consts, uint32_t constBytes, const rc::rd::draw3d::Mesh &mesh, uint32_t offset, uint32_t count)
    {
        if (constBytes > kShapeConstMaxBytes || !shapeState())
            return;
        // The constants once while they stay the same (a SHAPE_CONSTS command; the list's SHAPE_MESH commands use the
        // last one before them), the mesh kept for the renderer, then the command.
        if (!m_shapeConstsValid || m_shapeConstBytes != constBytes || std::memcmp(m_shapeConsts, consts, constBytes) != 0)
        {
            std::memcpy(m_shapeConsts, consts, constBytes);
            m_shapeConstBytes = constBytes;
            m_shapeConstsValid = true;
            m_list.add(kOpShapeConsts, consts, constBytes);
            ++m_stats.shapeConsts;
        }
        if (mesh.serial != m_keptSerial || m_cycle != m_keptCycle)
        {
            rc::rd::draw3d::keepMesh(mesh, m_cycle);
            m_keptSerial = mesh.serial;
            m_keptCycle = m_cycle;
        }
        const uint32_t head[6] = {program, count, static_cast<uint32_t>(mesh.serial), static_cast<uint32_t>(mesh.serial >> 32), offset,
                                  static_cast<uint32_t>(mesh.bytes.size())};
        DrawCmd &c = m_list.add(kOpShapeMesh, head, sizeof(head));
        c.a = program;
        c.b = count;
        c.d = m_cyclePrims;
        m_cyclePrims += count;
        m_kickPrims += count;
        ++m_stats.shapeBatches;
        ++m_stats.shapeMeshBatches;
        m_stats.shapeTriangles += count;
    }

    bool Gif2dReader::path1Triangle(const uint32_t *w, const uint32_t *codes)
    {
        // What the walker does with the packet (gif_walk.cpp packed(): per corner ST, then RGBAQ with the ST's Q, then XYZ2,
        // or XYZ3 with ADC, after vertexQ) and what reg() and vertex() do with those writes, for a triangle list with an
        // empty queue. Anything else goes back to the walker untouched.
        const bool ignoreAdc = fastFault(Options::kFastFaultAdc);
        if (m_queued != 0u || (m_regs[kGsPrim] & 7u) != kPrimTriangle || static_cast<int64_t>(m_cycle) == m_opt.faultCycle ||
            (!ignoreAdc && (w[35] & 0x8000u)))
            return false;
        ++m_regSerial;
        GsVertex v[3];
        uint32_t vq = 0x3F800000u;
        const uint16_t u = static_cast<uint16_t>(m_regs[kGsUv] & 0x3FFFu), uv = static_cast<uint16_t>((m_regs[kGsUv] >> 16) & 0x3FFFu);
        for (uint32_t c = 0; c < 3; ++c)
        {
            const uint32_t *q = w + 12u * c;
            const uint32_t qBits = q[2];
            vq = referenceQ(qBits);
            const uint64_t rgbaq = (q[4] & 0xFFu) | (q[5] & 0xFFu) << 8 | (q[6] & 0xFFu) << 16 | static_cast<uint64_t>(q[7] & 0xFFu) << 24 |
                                   static_cast<uint64_t>(qBits) << 32;
            const bool adc = !ignoreAdc && (q[11] & 0x8000u);
            const uint8_t addr = adc ? kGsXyz3 : kGsXyz2;
            m_regs[kGsSt] = q[0] | static_cast<uint64_t>(q[1]) << 32;
            m_regs[kGsRgbaq] = rgbaq;
            m_regs[addr] = (q[8] & 0xFFFFu) | (q[9] & 0xFFFFu) << 16 | static_cast<uint64_t>(q[10]) << 32;
            m_prov[kGsSt] = m_prov[kGsRgbaq] = m_prov[addr] = kProvStream;
            GsVertex &x = v[c];
            x = GsVertex{};
            x.x = static_cast<uint16_t>(q[8]);
            x.y = static_cast<uint16_t>(q[9]);
            x.z = q[10];
            x.r = static_cast<uint8_t>(q[4]);
            x.g = static_cast<uint8_t>(q[5]);
            x.b = static_cast<uint8_t>(q[6]);
            x.a = static_cast<uint8_t>(q[7]);
            if (vq != qBits)
                ++m_stats.vertexQNotRgbaq;
            std::memcpy(&x.q, &vq, 4);
            std::memcpy(&x.s, &q[0], 4);
            std::memcpy(&x.t, &q[1], 4);
            x.u = u;
            x.v = uv;
            if (adc)
                ++m_stats.verticesNoKick;
            if ((q[8] | q[9]) >> 16)
                ++m_stats.path1VerticesBeyond16;
        }
        m_stats.regWrites += 9u;
        m_stats.vertices += 3u;
        m_vertexQ = vq;
        m_primCodes = codes && (codes[0] | codes[1] | codes[2]) ? codes : nullptr;
        primitive(v, 3u);
        m_primCodes = nullptr;
        return true;
    }

    void Gif2dReader::vertex(uint8_t addr, uint64_t value)
    {
        ++m_stats.vertices;
        GsVertex v{};
        v.x = static_cast<uint16_t>(value & 0xFFFFu);
        v.y = static_cast<uint16_t>((value >> 16) & 0xFFFFu);
        const bool fogForm = addr == kGsXyzf2 || addr == kGsXyzf3;
        if (fogForm)
        {
            v.z = static_cast<uint32_t>((value >> 32) & 0xFFFFFFu);
            v.fog = static_cast<uint8_t>(value >> 56);
            v.flags = kVertexXyzf;
            ++m_stats.xyzfVertices;
        }
        else
            v.z = static_cast<uint32_t>(value >> 32);
        const uint64_t c = m_regs[kGsRgbaq];
        v.r = static_cast<uint8_t>(c);
        v.g = static_cast<uint8_t>(c >> 8);
        v.b = static_cast<uint8_t>(c >> 16);
        v.a = static_cast<uint8_t>(c >> 24);
        // Q as the reference gives the vertex (GifSink::vertexQ), not the RGBAQ register's.
        if (m_vertexQ != static_cast<uint32_t>(c >> 32))
            ++m_stats.vertexQNotRgbaq;
        const uint32_t qb = m_vertexQ, sb = static_cast<uint32_t>(m_regs[kGsSt]), tb = static_cast<uint32_t>(m_regs[kGsSt] >> 32);
        std::memcpy(&v.q, &qb, 4);
        std::memcpy(&v.s, &sb, 4);
        std::memcpy(&v.t, &tb, 4);
        v.u = static_cast<uint16_t>(m_regs[kGsUv] & 0x3FFFu);
        v.v = static_cast<uint16_t>((m_regs[kGsUv] >> 16) & 0x3FFFu);
        const bool kick = addr == kGsXyz2 || addr == kGsXyzf2;
        if (!kick)
            ++m_stats.verticesNoKick;

        // Primitive assembly as the GS (gs_frontend.cpp vertexKick): the queue fills, a drawing vertex draws once
        // enough are there, then the queue advances by the type's rule whether it drew or not.
        const uint32_t type = static_cast<uint32_t>(m_regs[kGsPrim] & 7u);
        static const uint32_t kNeeded[8] = {1, 2, 2, 3, 3, 3, 2, 0};
        const uint32_t needed = kNeeded[type];
        if (!needed)
            return; // reserved type: the GS ignores the vertex
        m_queue[m_queued < 3 ? m_queued : 2] = v;
        m_queueCode[m_queued < 3 ? m_queued : 2] = m_vertexCode;
        ++m_queued;
        if (m_queued < needed)
            return;
        if (kick)
        {
            m_primCodes = (m_queueCode[0] | m_queueCode[1] | (needed > 2 ? m_queueCode[2] : 0u)) ? m_queueCode : nullptr;
            primitive(m_queue, needed);
            m_primCodes = nullptr;
        }
        switch (type)
        {
        case kPrimLineStrip:
            m_queue[0] = m_queue[1];
            m_queueCode[0] = m_queueCode[1];
            m_queued = 1;
            break;
        case kPrimTriStrip:
            m_queue[0] = m_queue[1];
            m_queue[1] = m_queue[2];
            m_queueCode[0] = m_queueCode[1];
            m_queueCode[1] = m_queueCode[2];
            m_queued = 2;
            break;
        case kPrimTriFan:
            m_queue[1] = m_queue[2];
            m_queueCode[1] = m_queueCode[2];
            m_queued = 2;
            break;
        default:
            m_queued = 0;
            break;
        }
    }

    uint64_t Gif2dReader::value(uint8_t addr, uint16_t group, uint16_t &needSeeded, uint16_t &needDefault, bool &missing)
    {
        switch (m_prov[addr])
        {
        case kProvStream: return m_regs[addr];
        case kProvSeeded:
        {
            needSeeded |= group;
            uint64_t d;
            if (!defaultOf(addr, d) || d != m_regs[addr])
                m_needSeededOff |= group; // live, without the recorded file, the default would be wrong or missing
            return m_regs[addr];
        }
        case kProvDefault: needDefault |= group; return m_regs[addr];
        default: break;
        }
        uint64_t v;
        if (defaultOf(addr, v))
        {
            m_regs[addr] = v;
            m_prov[addr] = kProvDefault;
            needDefault |= group;
            return v;
        }
        missing = true;
        return 0;
    }

    bool Gif2dReader::buildState(GsState &s, uint16_t &needSeeded, uint16_t &needDefault, uint32_t &dropReason)
    {
        std::memset(&s, 0, sizeof(s));
        needSeeded = needDefault = 0;
        m_needSeededOff = 0;
        dropReason = 0;
        bool missing = false;
        const bool ac = value(kGsPrmodecont, kGrpPrim, needSeeded, needDefault, missing) & 1u;
        uint64_t prim = value(kGsPrim, kGrpPrim, needSeeded, needDefault, missing) & 0x7FFu;
        if (!ac)
            prim = (value(kGsPrmode, kGrpPrim, needSeeded, needDefault, missing) & 0x7F8u) | (prim & 7u);
        static const uint16_t kClass[8] = {kPrimPoint, kPrimLine, kPrimLine, kPrimTriangle, kPrimTriangle, kPrimTriangle, kPrimSprite, 7};
        s.prim = static_cast<uint16_t>((prim & ~7ull) | kClass[prim & 7u]);
        const uint8_t c = static_cast<uint8_t>(s.ctxt());
        s.frame = value(kGsFrame + c, kGrpFrame, needSeeded, needDefault, missing);
        s.zbuf = value(kGsZbuf + c, kGrpZbuf, needSeeded, needDefault, missing);
        s.scissor = value(kGsScissor + c, kGrpScissor, needSeeded, needDefault, missing);
        s.xyoffset = value(kGsXyoffset + c, kGrpXyoffset, needSeeded, needDefault, missing);
        s.test = value(kGsTest + c, kGrpTest, needSeeded, needDefault, missing);
        if (s.abe())
            s.alpha = value(kGsAlpha + c, kGrpAlpha, needSeeded, needDefault, missing);
        s.pabe = static_cast<uint8_t>(value(kGsPabe, kGrpPabe, needSeeded, needDefault, missing) & 1u);
        s.fba = static_cast<uint8_t>(value(kGsFba + c, kGrpFba, needSeeded, needDefault, missing) & 1u);
        s.colclamp = static_cast<uint8_t>(value(kGsColclamp, kGrpColclamp, needSeeded, needDefault, missing) & 1u);
        s.dthe = static_cast<uint8_t>(value(kGsDthe, kGrpDthe, needSeeded, needDefault, missing) & 1u);
        s.texture = 0xFFFFFFFFu;
        m_stateTexture = nullptr;
        if (s.tme())
        {
            s.tex0 = value(kGsTex0 + c, kGrpTex0, needSeeded, needDefault, missing);
            s.tex1 = value(kGsTex1 + c, kGrpTex1, needSeeded, needDefault, missing);
            s.clamp = value(kGsClamp + c, kGrpClamp, needSeeded, needDefault, missing);
            if ((s.tex1 >> 2) & 7u)
            {
                s.miptbp1 = value(kGsMiptbp1 + c, kGrpMiptbp, needSeeded, needDefault, missing);
                s.miptbp2 = value(kGsMiptbp2 + c, kGrpMiptbp, needSeeded, needDefault, missing);
            }
            const Tex0 t = Tex0::unpack(s.tex0);
            if (usesTexa(t))
                s.texa = value(kGsTexa, kGrpTexa, needSeeded, needDefault, missing);
            if (t.indexed() && t.cld != 1u)
                ++m_stats.cldOther;
            if (!missing)
            {
                const Clut *clut = t.indexed() && m_clut.loads() ? &m_clut : nullptr; // before the first load: memory
                const CachedTexture &e = m_cache.get(t, m_opt.faultIgnoreTexa ? Texa::unpack(0x80ull << 32) : Texa::unpack(s.texa), clut, m_opt.clutMemo);
                if (e.valid)
                {
                    s.texture = textureId(&e);
                    s.textureGeneration = e.generation;
                    s.texAlphaMin = e.alphaMin;
                    s.texAlphaMax = e.alphaMax;
                    m_stateTexture = &e;
                }
            }
        }
        // Groups known from the stream: every group the state reads that was neither seeded nor defaulted.
        uint16_t reads = kGrpFrame | kGrpZbuf | kGrpScissor | kGrpXyoffset | kGrpTest | kGrpPrim | kGrpPabe | kGrpFba | kGrpColclamp | kGrpDthe;
        if (s.abe())
            reads |= kGrpAlpha;
        if (s.tme())
        {
            reads |= kGrpTex0 | kGrpTex1 | kGrpClamp;
            if ((s.tex1 >> 2) & 7u)
                reads |= kGrpMiptbp;
            if (usesTexa(Tex0::unpack(s.tex0)))
                reads |= kGrpTexa;
        }
        s.known = static_cast<uint16_t>(reads & ~(needSeeded | needDefault));
        if (missing)
            dropReason = 2;
        else if (((s.frame >> 16) & 0x3Fu) == 0u)
            dropReason = 1;
        return dropReason == 0;
    }

    GsState Gif2dReader::currentState()
    {
        GsState s;
        uint16_t a, b;
        uint32_t r;
        buildState(s, a, b, r);
        return s;
    }

    uint32_t Gif2dReader::textureId(const CachedTexture *t)
    {
        auto it = m_textureIds.find(t);
        if (it != m_textureIds.end())
            return it->second;
        const uint32_t id = static_cast<uint32_t>(m_textureIds.size());
        m_textureIds.emplace(t, id);
        return id;
    }

    void Gif2dReader::closePrims()
    {
        if (!m_primsOpen)
            return;
        DrawCmd &c = m_list.cmds.back();
        if (c.a != kKindTriangles || (c.b & 1u))
            c.c &= ~kPrimsRectPairs;
        m_primsOpen = false;
    }

    void Gif2dReader::emitState(const GsState &s, const GsPlan &p)
    {
        if (m_haveListState && s == m_listState)
            return;
        closePrims();
        if (m_opt.textures && s.tme() && m_stateTexture && s.texture != 0xFFFFFFFFu)
        {
            if (m_sentGeneration.size() <= s.texture)
                m_sentGeneration.resize(s.texture + 1u, 0u);
            if (m_sentGeneration[s.texture] != s.textureGeneration)
            {
                const CachedTexture &e = *m_stateTexture;
                DrawCmd &t = m_list.add(kOpTexture, e.rgba.data(), static_cast<uint32_t>(e.rgba.size()));
                t.a = s.texture;
                t.b = s.textureGeneration;
                t.c = static_cast<uint32_t>(e.key.width) | static_cast<uint32_t>(e.key.height) << 16;
                m_sentGeneration[s.texture] = s.textureGeneration;
                ++m_stats.textureCmds;
                m_stats.textureBytes += e.rgba.size();
            }
        }
        DrawCmd &c = m_list.add(kOpState, &s, sizeof(GsState));
        c.a = p.unsupported ? 1u : 0u;
        m_listState = s;
        m_haveListState = true;
        ++m_stats.stateCmds;
    }

    // (Sub-pixel channel) The codes of the n vertices just appended to the open SCREEN_PRIMS command: a span for the
    // command at its first vertex with a code (zeros for the vertices before it), then one code a vertex.
    void Gif2dReader::noteCodes(uint32_t n)
    {
        const uint32_t cmd = static_cast<uint32_t>(m_list.cmds.size() - 1u);
        const bool open = !m_subpix.spans.empty() && m_subpix.spans.back().cmd == cmd;
        if (!m_primCodes)
        {
            if (open)
                m_subpix.codes.insert(m_subpix.codes.end(), n, 0u);
            return;
        }
        if (!open)
        {
            const uint32_t before = m_list.cmds.back().payloadBytes / static_cast<uint32_t>(sizeof(GsVertex)) - n;
            // PATH3's codes are the 2D records' (draw2d), PATH1's the VU1 programs'; a kick's commands are its own.
            m_subpix.spans.push_back({cmd, static_cast<uint32_t>(m_subpix.codes.size()), m_inPath1 ? 0u : 1u});
            m_subpix.codes.insert(m_subpix.codes.end(), before, 0u);
        }
        for (uint32_t i = 0; i < n; ++i)
        {
            m_subpix.codes.push_back(m_primCodes[i]);
            m_stats.subpixVertices += m_primCodes[i] ? 1u : 0u;
        }
    }

    void Gif2dReader::primitive(const GsVertex *v, uint32_t n)
    {
        if (!m_xfers.empty())
            flushUploads();
        if (m_inPath1 && !m_opt.path1Prims)
        {
            ++m_stats.path1PrimsLeftOut;
            return;
        }
        ++m_stats.prims;
        if (m_stateDirty || m_shadow.memory().serial() != m_stateSerial)
        {
            buildState(m_state, m_needSeeded, m_needDefault, m_dropReason);
            m_plan = planState(m_state);
            m_stateSerial = m_shadow.memory().serial();
            m_stateDirty = false;
        }
        const uint32_t type = m_state.primType();
        const uint32_t kind = type == kPrimPoint ? kKindPoints : type == kPrimLine ? kKindLines : type == kPrimSprite ? kKindSprites : kKindTriangles;
        ++m_stats.primsByKind[kind];
        if (m_needSeeded | m_needDefault)
        {
            if (!m_seenClear)
                ++m_stats.neededBeforeFirstClear;
            else
            {
                // (P2 step 9 batch 5) The groups' bits one by one: a loop over all groups for every primitive (every K2
                // primitive needs FBA seeded) was a third of this function's time.
                for (uint32_t m = m_needSeeded; m; m &= m - 1u)
                    ++m_stats.neededSeeded[__builtin_ctz(m)];
                for (uint32_t m = m_needSeededOff; m; m &= m - 1u)
                    ++m_stats.neededSeededNotDefault[__builtin_ctz(m)];
                for (uint32_t m = m_needDefault; m; m &= m - 1u)
                    ++m_stats.neededDefault[__builtin_ctz(m)];
            }
        }
        if (m_dropReason)
        {
            ++m_stats.dropped;
            ++(m_dropReason == 1 ? m_stats.droppedFbw0 : m_stats.droppedUnknown);
            ++m_kickDropped;
            return;
        }
        for (uint32_t m = m_plan.guards & ~1u & ((1u << kGuardCount) - 1u); m; m &= m - 1u) // (batch 5) the set bits only
            ++m_stats.guardPrims[__builtin_ctz(m)];
        const uint32_t zpsm = static_cast<uint32_t>((m_state.zbuf >> 24) & 0xFu);
        if (zpsm != 0u)
            for (uint32_t i = 0; i < n; ++i)
                if (v[i].z >= (1u << 24))
                {
                    ++m_stats.zAbove24;
                    break;
                }
        if ((m_regs[kGsScanmsk] & 3u) || (m_state.tme() && Tex0::unpack(m_state.tex0).csm))
            ++m_stats.sideRegsNonZero;
        if (m_opt.cullOffscreen && kind == kKindTriangles)
        {
            // The reference's early exits: no area, or a bounding box outside the scissor. No pixel and no later state
            // depends on such a triangle.
            const uint32_t ofx = static_cast<uint32_t>(m_state.xyoffset & 0xFFFFu), ofy = static_cast<uint32_t>((m_state.xyoffset >> 32) & 0xFFFFu);
            GsTri t;
            // (batch 5) The fast reader takes the cull's decision without the rest of the set-up (gsTriBounds).
            if (m_opt.path1Direct ? !gsTriBounds(v, ofx, ofy, t.minX, t.maxX, t.minY, t.maxY) : !gsTriSetup(v, ofx, ofy, t))
            {
                ++m_stats.culledZeroArea;
                return;
            }
            if (m_opt.path1Direct && fastFault(Options::kFastFaultCull))
            {
                const int64_t mx = std::min({static_cast<int64_t>(v[0].x), static_cast<int64_t>(v[1].x), static_cast<int64_t>(v[2].x)}) - ofx;
                const int64_t my = std::min({static_cast<int64_t>(v[0].y), static_cast<int64_t>(v[1].y), static_cast<int64_t>(v[2].y)}) - ofy;
                t.minX = static_cast<int>(mx >= 0 ? mx / 16 : -((-mx + 15) / 16));
                t.minY = static_cast<int>(my >= 0 ? my / 16 : -((-my + 15) / 16));
            }
            if (m_opt.cullKeepsSubpixel)
            {
                --t.minX;
                --t.minY;
            }
            const int sx0 = static_cast<int>(m_state.scissor & 0x7FFu), sx1 = static_cast<int>((m_state.scissor >> 16) & 0x7FFu);
            const int sy0 = static_cast<int>((m_state.scissor >> 32) & 0x7FFu), sy1 = static_cast<int>((m_state.scissor >> 48) & 0x7FFu);
            if (std::max(t.minX, sx0) > std::min(t.maxX, sx1) || std::max(t.minY, sy0) > std::min(t.maxY, sy1))
            {
                ++m_stats.culledOffscreen;
                return;
            }
        }

        ++m_kickPrims;
        const bool ate = m_state.test & 1u;
        const uint32_t ztst = static_cast<uint32_t>((m_state.test >> 17) & 3u);
        if (kind == kKindSprites && !m_state.tme() && !m_state.abe() && !ate && ztst == kDepthAlways)
        {
            emitState(m_state, m_plan);
            DrawCmd &c = m_list.add(kOpClear, v, 2u * sizeof(GsVertex));
            c.a = static_cast<uint32_t>(v[1].r) | static_cast<uint32_t>(v[1].g) << 8 | static_cast<uint32_t>(v[1].b) << 16 |
                  static_cast<uint32_t>(v[1].a) << 24;
            c.b = v[1].z;
            c.d = m_cyclePrims++;
            ++m_stats.clears;
            m_seenClear = true;
            return;
        }
        if (!m_primsOpen || m_primsKind != kind || !m_haveListState || m_listState != m_state)
        {
            closePrims();
            emitState(m_state, m_plan);
            DrawCmd &c = m_list.add(kOpScreenPrims);
            c.a = kind;
            c.b = 0;
            c.c = kPrimsOneColour | (kind == kKindTriangles ? kPrimsRectPairs : 0u);
            c.d = m_cyclePrims;
            m_primsOpen = true;
            m_primsKind = kind;
            ++m_stats.primCmds;
        }
        m_list.append(v, n * static_cast<uint32_t>(sizeof(GsVertex)));
        noteCodes(n);
        DrawCmd &c = m_list.cmds.back();
        ++c.b;
        for (uint32_t i = 1; i < n; ++i)
            if (std::memcmp(&v[i].r, &v[0].r, 4) != 0)
                c.c &= ~kPrimsOneColour;
        if (kind == kKindTriangles && !(c.b & 1u) && (c.c & kPrimsRectPairs))
        {
            const GsVertex *all = m_list.vertices(c);
            if (!rectanglePair(all + (c.b - 2u) * 3u, all + (c.b - 1u) * 3u))
                c.c &= ~kPrimsRectPairs;
        }
        ++m_cyclePrims;
    }
}
