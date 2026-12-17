#include "frame_reader.h"

#include "../gfx/draw3d_record.h"

#include <pthread.h>
#include <x86intrin.h>
#include <xmmintrin.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace rc::rd
{
    using namespace rc::rec;

    namespace
    {
        // A packet whose first GIF tag is PACKED with only A+D descriptors: the game's state packets on PATH1
        // (RENDERER_3D_DESIGN.md 3.5, NLOOP 6 NREG 1 A+D: SCISSOR, ZBUF...).
        bool stateOnly(const uint8_t *data, uint32_t bytes)
        {
            if (bytes < 16u)
                return false;
            uint64_t lo, hi;
            std::memcpy(&lo, data, 8);
            std::memcpy(&hi, data + 8, 8);
            const uint32_t flg = static_cast<uint32_t>(lo >> 58) & 3u, nreg = static_cast<uint32_t>(lo >> 60) & 15u, nloop = lo & 0x7FFFu;
            if (flg != 0u || nloop == 0u)
                return false;
            for (uint32_t i = 0; i < (nreg ? nreg : 16u); ++i)
                if (((hi >> (4u * i)) & 15u) != 0xEu)
                    return false;
            return true;
        }
    }

    FrameReader::FrameReader() : FrameReader(Options{}) {}

    FrameReader::Options FrameReader::resolve(Options o)
    {
        if (o.fast)
        {
            o.gif.path1Direct = true;
            o.gif.clutMemo = true;
            o.gif.stateMemo = true;
        }
        return o;
    }

    FrameReader::FrameReader(const Options &options) : m_opt(resolve(options)), m_gif(m_opt.gif)
    {
        m_bridge.self = this;
        if (m_opt.fast)
        {
            Vif1Reader::Options v = m_vif.options();
            v.library = Vu1Library::Lean;
            v.directEntries = true;
            v.fastPaths = m_opt.fastPaths;
            v.fastFault = m_opt.fastFault;
            v.fastFaultPrograms = m_opt.fastFaultPrograms;
            v.fastFaultCycle = m_opt.fastFaultCycle;
            v.views = m_opt.fastPaths && m_opt.views;
            v.streamHash = false; // (batch 5) never read by the reader
            v.programMemo = true;
            v.sampledTiming = true;
            v.workers = m_opt.fastPaths && m_opt.views ? m_opt.workers : 0u;
            m_vif.setOptions(v);
        }
        if (m_opt.fast && m_opt.gpuPrograms)
        {
            Vif1Reader::Options v = m_vif.options();
            v.gpuPrograms = m_opt.gpuPrograms;
            m_vif.setOptions(v);
        }
        if (m_opt.subpix)
        {
            // (Sub-pixel channel) The strict reader carries it too (rc_replay compares the two readers' codes).
            Vif1Reader::Options v = m_vif.options();
            v.subpix = true;
            m_vif.setOptions(v);
        }
    }

    // --- (R3) The pipeline: the VIF1 reader on its own thread, the GIF reader on the caller's ------------------------
    // What the VIF1 reader sends to its sink is a stream of four things in an order: a run begins (the side tags up to
    // its offset become scope commands), a packet, a triangle (nine quadwords), and the kick's end. Nothing comes back:
    // a triangle the GIF reader cannot take directly is sent through its walker as the packet it stands for, which the
    // GIF side builds itself. So the stream can be written on one thread and read on another, and the list is the one
    // the same calls make on one thread. The queue is a chain of chunks, one writer and one reader; the writer publishes
    // its position every few kilobytes.
    struct FrameReader::Pipe
    {
        static constexpr uint32_t kChunkBytes = 1u << 18, kPublishEvery = 4096u, kPartBytes = 1u << 16;
        // (R3b) The reader's thread, when it has read all that is published, sleeps; the writer wakes it once this much
        // more is there (and at the kick's end). The GIF side is several times faster than the VIF side, so it works in
        // these batches behind it instead of spinning beside it; what is left for it at the kick's end is at most one.
        static constexpr uint32_t kWakeEvery = 1u << 17;
        enum Event : uint32_t
        {
            kRunBegin = 1, // a: the run's stream offset
            kPacket,       // a: bytes; the packet
            kPacketPart,   // a: bytes; a piece of a packet too large for one event (kPacket ends it)
            kTriangle,     // nine quadwords
            kTriangleRef,  // a pointer to nine quadwords (a worker's, writable) and the three positions' w
            // (Sub-pixel channel) The triangles' pad 1: the three corners' codes follow the nine quadwords (kTriangle: in
            // the event; kTriangleRef: at the pointer's word 36).
            kCodes,        // a: words; the codes of the next packet, one a quadword (Path1Sink::packetSub)
            kBatch,        // (way B) a: the program, pad: the count; the triangles (the constants: the last kConsts)
            kConsts,       // (way B2) a: bytes; the constants of the kBatch and kBatchMesh events after it
            kBatchMesh,    // (way B2) a: the program, pad: the count; the kept mesh (a pointer) and the triangles' byte offset in it
            kNextChunk,
            kEnd,          // a: the kick's result
        };
        struct Header
        {
            uint32_t type, a, size, pad; // size: the whole event's, a multiple of 16
        };
        struct Chunk
        {
            alignas(64) std::atomic<uint32_t> published{0};
            alignas(64) std::atomic<Chunk *> next{nullptr};
            uint8_t *data = nullptr;
            Chunk() { data = static_cast<uint8_t *>(_mm_malloc(kChunkBytes, 64)); }
            ~Chunk() { _mm_free(data); }
        };

        FrameReader *self = nullptr;
        Chunk *head = nullptr;
        // The writer (the VIF thread, during a kick).
        Chunk *wChunk = nullptr;
        uint32_t wPos = 0, wPublished = 0;
        uint64_t events = 0, bytes = 0, wakeAt = 0;
        // The reader's sleep: `sleeping` is set before it looks once more and waits; the writer looks at it after it
        // publishes (both in the one total order, so one of the two sees the other).
        std::atomic<bool> sleeping{false};
        std::mutex sleepMutex;
        std::condition_variable sleepWake;
        bool planned = false; // the kick has a plan (Vif1Reader::kickBegin)
        bool split = false; // the job: kickExecute (another thread decodes the plan), or the whole kick
        // The plan's thread (Options::planThread 2): one decode a kick.
        std::thread planThread;
        std::mutex planMutex;
        std::condition_variable planWake;
        bool planPending = false, planStop = false;
        std::atomic<int> planResult{-1}; // -1: at work
        uint64_t planNs = 0;
        bool direct = false; // triangles go as triangles (FrameReader::Bridge::triangle's condition)

        // The job.
        std::thread thread;
        std::mutex mutex;
        std::condition_variable wake;
        bool pending = false, stop = false;
        const rc::rec::KickView *jobKick = nullptr;
        const rc::rec::RamView *jobRam = nullptr;
        uint32_t jobMxcsr = 0, callerMxcsr = 0;

        explicit Pipe(FrameReader *reader) : self(reader)
        {
            head = new Chunk;
            sink.pipe = this;
            thread = std::thread(&Pipe::run, this);
        }
        ~Pipe()
        {
            {
                std::lock_guard<std::mutex> lock(mutex);
                stop = true;
            }
            wake.notify_all();
            thread.join();
            if (planThread.joinable())
            {
                {
                    std::lock_guard<std::mutex> lock(planMutex);
                    planStop = true;
                }
                planWake.notify_all();
                planThread.join();
            }
            for (Chunk *c = head; c;)
            {
                Chunk *n = c->next.load();
                delete c;
                c = n;
            }
        }

        void publish(bool wakeNow = false)
        {
            wChunk->published.store(wPos, std::memory_order_seq_cst);
            wPublished = wPos;
            if (wakeNow || bytes >= wakeAt)
            {
                wakeAt = bytes + kWakeEvery;
                if (sleeping.load(std::memory_order_seq_cst))
                {
                    std::lock_guard<std::mutex> lock(sleepMutex);
                    sleepWake.notify_one();
                }
            }
        }
        // Room for an event of `payload` bytes; returns its payload. The event is visible to the reader after done().
        uint8_t *put(uint32_t type, uint32_t a, uint32_t payload, uint32_t pad = 0u)
        {
            const uint32_t size = 16u + ((payload + 15u) & ~15u);
            if (wPos + size + 16u > kChunkBytes)
            {
                Chunk *n = wChunk->next.load(std::memory_order_relaxed);
                if (!n)
                {
                    n = new Chunk;
                    wChunk->next.store(n, std::memory_order_release);
                }
                n->published.store(0, std::memory_order_relaxed);
                const Header h{kNextChunk, 0u, 16u, 0u};
                std::memcpy(wChunk->data + wPos, &h, 16);
                wPos += 16u;
                publish(true);
                wChunk = n;
                wPos = wPublished = 0;
            }
            const Header h{type, a, size, pad};
            std::memcpy(wChunk->data + wPos, &h, 16);
            ++events;
            bytes += size;
            return wChunk->data + wPos + 16u;
        }
        void done(uint32_t payload, bool now = false)
        {
            wPos += 16u + ((payload + 15u) & ~15u);
            if (now || wPos - wPublished >= kPublishEvery)
                publish(now);
        }

        struct Sink final : Path1Sink
        {
            Pipe *pipe = nullptr;
            void runBegin(const Vu1Run &run) override
            {
                if (pipe->self->m_tap)
                    pipe->self->m_tap->runBegin(run);
                pipe->put(kRunBegin, run.streamOffset, 0u);
                pipe->done(0u);
            }
            void packet(const uint8_t *data, uint32_t bytes) override
            {
                if (pipe->self->m_tap && !pipe->self->m_tap->packet(data, bytes))
                    return;
                send(data, bytes);
            }
            void send(const uint8_t *data, uint32_t bytes)
            {
                while (bytes > kPartBytes)
                {
                    std::memcpy(pipe->put(kPacketPart, kPartBytes, kPartBytes), data, kPartBytes);
                    pipe->done(kPartBytes);
                    data += kPartBytes;
                    bytes -= kPartBytes;
                }
                std::memcpy(pipe->put(kPacket, bytes, bytes), data, bytes);
                pipe->done(bytes);
            }
            void packetSub(const uint8_t *data, uint32_t bytes, const uint32_t *codes) override
            {
                if (pipe->self->m_tap && !pipe->self->m_tap->packet(data, bytes))
                    return;
                // The codes first, as an event of their own (a packet too large for them goes without).
                const uint32_t words = bytes / 16u;
                if (words * 4u <= kPartBytes)
                {
                    std::memcpy(pipe->put(kCodes, words, words * 4u), codes, words * 4u);
                    pipe->done(words * 4u);
                }
                send(data, bytes);
            }
            bool triangle(const uint32_t *nine) override { return triangleSub(nine, nullptr); }
            bool triangleSub(const uint32_t *nine, const uint32_t *codes) override
            {
                if (!pipe->direct)
                    return false;
                uint8_t *at = pipe->put(kTriangle, 0u, codes ? 160u : 144u, codes ? 1u : 0u);
                std::memcpy(at, nine, 144u);
                if (codes)
                {
                    std::memcpy(at + 144, codes, 12u);
                    std::memset(at + 156, 0, 4u);
                }
                pipe->done(codes ? 160u : 144u);
                return true;
            }
            bool triangleW(uint32_t *nine, const uint32_t tw[3]) override { return triangleWSub(nine, tw, nullptr); }
            bool triangleWSub(uint32_t *nine, const uint32_t tw[3], const uint32_t *codes) override
            {
                if (!pipe->direct)
                {
                    nine[11] = tw[0], nine[23] = tw[1], nine[35] = tw[2];
                    return false;
                }
                // codes: nine + 36 (fast_simd.h emitQuick), kept with the worker's quadwords until the kick ends
                uint8_t *at = pipe->put(kTriangleRef, 0u, 24u, codes == nine + 36 ? 1u : 0u);
                std::memcpy(at, &nine, sizeof(nine));
                std::memcpy(at + 8, tw, 12);
                pipe->done(24u);
                return true;
            }
            // (Way B2) The constants of the last kConsts event this kick (a kick's events start without any).
            alignas(16) uint8_t consts[kShapeConstMaxBytes] = {};
            uint32_t constBytes = 0;
            bool constsSent = false;
            bool shapeBatch(uint32_t program, const uint8_t *consts, uint32_t constBytes, const uint8_t *tris, uint32_t count, const void *owner) override
            {
                const uint32_t triBytes = shapeTriangleBytes(program);
                if (!pipe->direct || (!owner && count * triBytes > kPartBytes) || constBytes > kShapeConstMaxBytes)
                    return false;
                // (Way B3) The constants once while they stay the same, for kept and streamed triangles alike.
                if (!constsSent || constBytes != this->constBytes || std::memcmp(this->consts, consts, constBytes) != 0)
                {
                    std::memcpy(this->consts, consts, constBytes);
                    this->constBytes = constBytes;
                    constsSent = true;
                    std::memcpy(pipe->put(kConsts, constBytes, constBytes), consts, constBytes);
                    pipe->done(constBytes);
                }
                if (owner)
                {
                    // A kept mesh's triangles: named (its pointer, which the kick's records keep alive, and the offset).
                    const uint64_t offset = static_cast<uint64_t>(tris - static_cast<const rc::rd::draw3d::Mesh *>(owner)->bytes.data());
                    uint8_t *at = pipe->put(kBatchMesh, program, 16u, count);
                    std::memcpy(at, &owner, sizeof(owner));
                    std::memcpy(at + 8, &offset, 8);
                    pipe->done(16u);
                    return true;
                }
                std::memcpy(pipe->put(kBatch, program, count * triBytes, count), tris, count * triBytes);
                pipe->done(count * triBytes);
                return true;
            }
            void runEnd(const Vu1Run &run, uint8_t *vuData, float (*vf)[4]) override
            {
                if (pipe->self->m_tap)
                    pipe->self->m_tap->runEnd(run, vuData, vf);
            }
            bool readsVuMemory() const override { return pipe->self->m_tap && pipe->self->m_tap->readsVuMemory(); }
        } sink;

        void runPlan()
        {
            pthread_setname_np(pthread_self(), "rc-plan");
            std::unique_lock<std::mutex> lock(planMutex);
            for (;;)
            {
                planWake.wait(lock, [this] { return planPending || planStop; });
                if (planStop)
                    return;
                planPending = false;
                lock.unlock();
                _mm_setcsr(callerMxcsr);
                const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
                const bool ok = self->m_vif.kickDecode(*jobKick, *jobRam, jobMxcsr, sink);
                planNs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
                planResult.store(ok ? 1 : 0, std::memory_order_release);
                lock.lock();
            }
        }

        void run()
        {
            pthread_setname_np(pthread_self(), "rc-vif");
            std::unique_lock<std::mutex> lock(mutex);
            for (;;)
            {
                wake.wait(lock, [this] { return pending || stop; });
                if (stop)
                    return;
                pending = false;
                lock.unlock();
                // Under the caller's MXCSR, as the VIF1 reader ran on the caller's thread (its runs set their own).
                _mm_setcsr(callerMxcsr);
                bool ok;
                if (split)
                    ok = self->m_vif.kickExecute(*jobKick, jobMxcsr, sink);
                else
                {
                    // The whole kick here: a kick without a plan, or the plan first (Options::planThread 0).
                    ok = self->m_vif.kickDecode(*jobKick, *jobRam, jobMxcsr, sink);
                    if (planned)
                        ok = self->m_vif.kickExecute(*jobKick, jobMxcsr, sink) && ok;
                }
                put(kEnd, ok ? 1u : 0u, 0u);
                done(0u, true); // nothing of the reader is touched on this thread after this
                lock.lock();
            }
        }
    };

    FrameReader::~FrameReader() = default;

    bool FrameReader::pipedKick(const KickView &k, const RamView &ram, uint32_t mxcsr)
    {
        using Clock = std::chrono::steady_clock;
        if (!m_pipe)
            m_pipe = std::make_unique<Pipe>(this);
        Pipe &p = *m_pipe;
        const Clock::time_point t0 = Clock::now();
        p.wChunk = p.head;
        p.wPos = p.wPublished = 0;
        p.head->published.store(0, std::memory_order_relaxed);
        p.direct = m_opt.fast && !m_opt.collectPath1 && (!m_tap || m_tap->fastTriangles());
        p.sink.constsSent = false;
        const uint64_t eventsBefore = p.events, bytesBefore = p.bytes;
        p.wakeAt = p.bytes + Pipe::kWakeEvery;
        // (R3b) A planned kick (the VIF1 reader's workers): this thread decodes the stream into the plan while the VIF
        // thread executes the plan's operations as they come, and reads the events after. Else the VIF thread does both.
        const bool planned = m_vif.kickBegin(k, mxcsr, p.sink);
        const bool split = planned && m_opt.planThread != 0u;
        const bool ownThread = split && m_opt.planThread == 2u;
        if (ownThread)
        {
            if (!p.planThread.joinable())
                p.planThread = std::thread(&Pipe::runPlan, &p);
            p.planResult.store(-1, std::memory_order_relaxed);
        }
        {
            std::lock_guard<std::mutex> lock(p.mutex);
            p.planned = planned;
            p.split = split;
            p.jobKick = &k;
            p.jobRam = &ram;
            p.jobMxcsr = mxcsr;
            p.callerMxcsr = _mm_getcsr();
            p.pending = true;
        }
        p.wake.notify_one();
        bool decoded = true;
        if (ownThread)
        {
            {
                std::lock_guard<std::mutex> lock(p.planMutex);
                p.planPending = true;
            }
            p.planWake.notify_one();
        }
        else if (split)
        {
            decoded = m_vif.kickDecode(k, ram, mxcsr, p.sink);
            m_stats.pipeDecodeNs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
        }

        // This thread: the events, in order, into the GIF reader.
        Pipe::Chunk *chunk = p.head;
        uint32_t at = 0;
        bool ok = true;
        uint64_t waitNs = 0;
        std::vector<uint8_t> &big = m_path1Big;
        big.clear();
        uint32_t sampleTick = 0;
        for (bool end = false; !end;)
        {
            uint32_t avail = chunk->published.load(std::memory_order_acquire);
            if (avail == at)
            {
                const Clock::time_point w0 = Clock::now();
                for (uint32_t spins = 0; (avail = chunk->published.load(std::memory_order_acquire)) == at; ++spins)
                {
                    if (spins < 64u)
                    {
                        _mm_pause();
                        continue;
                    }
                    // Nothing more yet: sleep until the writer has a batch (or the end). The time limit is only a
                    // net under the wake (a lost one would cost a millisecond, not the kick).
                    p.sleeping.store(true, std::memory_order_seq_cst);
                    {
                        std::unique_lock<std::mutex> lock(p.sleepMutex);
                        if (chunk->published.load(std::memory_order_seq_cst) == at)
                        {
                            p.sleepWake.wait_for(lock, std::chrono::milliseconds(1));
                            ++m_stats.pipeSleeps;
                        }
                    }
                    p.sleeping.store(false, std::memory_order_seq_cst);
                }
                waitNs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - w0).count());
            }
            while (at < avail && !end)
            {
                Pipe::Header h;
                std::memcpy(&h, chunk->data + at, 16);
                uint8_t *payload = chunk->data + at + 16u;
                at += h.size;
                // (R3b) This side's time by kind of event, sampled (one event in eight; TSC ticks).
                const bool timed = (sampleTick++ & 7u) == 0u;
                const uint64_t e0 = timed ? __rdtsc() : 0u;
                const uint32_t kind = h.type;
                switch (h.type)
                {
                case Pipe::kRunBegin:
                    scopesUntil(h.a);
                    break;
                case Pipe::kPacketPart:
                    big.insert(big.end(), payload, payload + h.a);
                    break;
                case Pipe::kCodes:
                    m_path1Codes.assign(reinterpret_cast<const uint32_t *>(payload), reinterpret_cast<const uint32_t *>(payload) + h.a);
                    break;
                case Pipe::kPacket:
                {
                    const uint32_t *codes = m_path1Codes.empty() ? nullptr : m_path1Codes.data();
                    if (!big.empty())
                    {
                        big.insert(big.end(), payload, payload + h.a);
                        if (codes && m_path1Codes.size() * 16u != big.size())
                            codes = nullptr;
                        gifPacket(big.data(), static_cast<uint32_t>(big.size()), codes);
                        big.clear();
                    }
                    else
                        gifPacket(payload, h.a, codes && m_path1Codes.size() * 16u == h.a ? codes : nullptr);
                    m_path1Codes.clear();
                    break;
                }
                case Pipe::kTriangle:
                case Pipe::kTriangleRef:
                {
                    uint32_t *nine = reinterpret_cast<uint32_t *>(payload);
                    if (h.type == Pipe::kTriangleRef)
                    {
                        uint32_t tw[3];
                        std::memcpy(&nine, payload, sizeof(nine));
                        std::memcpy(tw, payload + 8, 12);
                        nine[11] = tw[0], nine[23] = tw[1], nine[35] = tw[2];
                    }
                    if (!m_gif.feedPath1Triangle(nine, h.pad ? nine + 36 : nullptr))
                    {
                        // The packet the triangle stands for, through the walker: one PACKED tag with EOP, NLOOP 3, NREG 3,
                        // ST RGBAQ XYZ2 (the fields the fast path checked in the tag it found; the tag's other bits are
                        // read by nothing: no PRE, three registers).
                        alignas(16) uint8_t packet[160];
                        const uint64_t tag[2] = {3ull | (1ull << 15) | (3ull << 60), 0x512ull};
                        std::memcpy(packet, tag, 16);
                        std::memcpy(packet + 16, nine, 144);
                        const uint32_t quads[10] = {0u, 0u, 0u, h.pad ? nine[36] : 0u, 0u, 0u, h.pad ? nine[37] : 0u, 0u, 0u, h.pad ? nine[38] : 0u};
                        gifPacket(packet, 160u, h.pad ? quads : nullptr);
                        ++m_stats.pipeTrianglesWalked;
                    }
                    break;
                }
                case Pipe::kBatch:
                    m_gif.shapeBatch(h.a, m_pipeConsts, m_pipeConstBytes, payload, h.pad);
                    break;
                case Pipe::kConsts:
                    m_pipeConstBytes = h.a;
                    std::memcpy(m_pipeConsts, payload, h.a);
                    break;
                case Pipe::kBatchMesh:
                {
                    const rc::rd::draw3d::Mesh *mesh;
                    uint64_t offset;
                    std::memcpy(&mesh, payload, sizeof(mesh));
                    std::memcpy(&offset, payload + 8, 8);
                    m_gif.shapeMesh(h.a, m_pipeConsts, m_pipeConstBytes, *mesh, static_cast<uint32_t>(offset), h.pad);
                    break;
                }
                case Pipe::kNextChunk:
                    chunk = chunk->next.load(std::memory_order_acquire);
                    at = 0;
                    avail = 0;
                    break;
                case Pipe::kEnd:
                    ok = h.a != 0u;
                    end = true;
                    break;
                default:
                    break;
                }
                if (timed)
                {
                    const uint64_t dt = (__rdtsc() - e0) * 8u;
                    if (kind == Pipe::kTriangle || kind == Pipe::kTriangleRef)
                        m_stats.pipeTriangleTicks += dt;
                    else if (kind == Pipe::kRunBegin)
                        m_stats.pipeScopeTicks += dt;
                    else
                        m_stats.pipePacketTicks += dt;
                }
            }
        }
        if (ownThread)
        {
            // (The plan ended before the VIF thread read its end: a moment at most.)
            int r;
            while ((r = p.planResult.load(std::memory_order_acquire)) < 0)
                _mm_pause();
            decoded = r != 0;
            m_stats.pipeDecodeNs += p.planNs;
        }
        m_vif.kickEnd();
        ok = ok && decoded;
        ++m_stats.pipeKicks;
        m_stats.pipeNs += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
        m_stats.pipeWaitNs += waitNs;
        m_stats.pipeEvents += p.events - eventsBefore;
        m_stats.pipeBytes += p.bytes - bytesBefore;
        return ok;
    }

    void FrameReader::setFault(VifFault f, int64_t cycle, uint32_t n)
    {
        m_fault = f;
        m_faultCycle = cycle;
        m_faultN = n;
        if (f != VifFault::Packet)
            m_vif.setFault(f, cycle, n);
    }

    void FrameReader::startLive()
    {
        m_vif.reset();
        m_gif.startBlank();
        m_started = true;
    }

    void FrameReader::open(const FileInfo &info) { m_gif.open(info); }

    void FrameReader::keyframe(const Keyframe &kf)
    {
        // As the GIF reader's shadow: the first keyframe, and one after a save-state load, start the reader; later ones
        // hold what the kicks since have built (the checks compare them before this is called).
        if ((kf.header.flags & kKeyFinal) == 0 && (!m_started || (kf.header.flags & kKeyAfterStateLoad)))
        {
            if (m_vif.seed(kf))
                ++m_stats.seeds;
            else
            {
                ++m_stats.seedMissing;
                m_vif.reset();
            }
            m_started = true;
        }
        m_gif.keyframe(kf);
    }

    void FrameReader::cycleBegin(uint64_t cycle)
    {
        if (const uint8_t want = m_gpuWanted.load(std::memory_order_relaxed); want != m_vif.options().gpuPrograms)
        {
            Vif1Reader::Options v = m_vif.options();
            v.gpuPrograms = want;
            m_vif.setOptions(v);
            m_opt.gpuPrograms = want;
        }
        m_cycle = cycle;
        m_faultSeen = 0;
        m_path1Ranges.clear();
        m_gif.cycleBegin(cycle);
    }

    void FrameReader::hw(uint32_t address, uint32_t, uint64_t value, uint32_t)
    {
        const uint32_t phys = address & 0x1FFFFFFFu;
        if (phys >= 0x10003C00u && phys < 0x10003E00u)
            m_vif.hw(phys, value);
    }

    void FrameReader::kick(const KickView &k, const RamView &ram)
    {
        if (k.channel == 1u)
        {
            if (!m_opt.deferPath1)
                kickPath1(k, ram, k.mxcsr);
            return;
        }
        if (k.channel == 2u)
            ++m_stats.path3Kicks;
        m_gif.kick(k, ram);
    }

    void FrameReader::cycleEnd(const CycleInfo &info, const uint8_t *refRgba) { m_gif.cycleEnd(info, refRgba); }

    void FrameReader::scopesUntil(uint32_t offset)
    {
        while (m_kick && m_nextSpan < m_spanOrder.size() && m_kick->spans[m_spanOrder[m_nextSpan]].streamOffset <= offset)
            m_gif.scope(m_kick->spans[m_spanOrder[m_nextSpan++]]);
    }

    void FrameReader::Bridge::runBegin(const Vu1Run &run)
    {
        self->scopesUntil(run.streamOffset);
        if (self->m_tap)
            self->m_tap->runBegin(run);
    }

    void FrameReader::Bridge::packet(const uint8_t *data, uint32_t bytes) { packetSub(data, bytes, nullptr); }

    void FrameReader::Bridge::packetSub(const uint8_t *data, uint32_t bytes, const uint32_t *codes)
    {
        FrameReader &f = *self;
        if (f.m_tap && !f.m_tap->packet(data, bytes))
            return;
        f.gifPacket(data, bytes, codes);
    }

    void FrameReader::gifPacket(const uint8_t *data, uint32_t bytes, const uint32_t *codes)
    {
        FrameReader &f = *this;
        if (f.m_fault == VifFault::Packet && static_cast<int64_t>(f.m_cycle) == f.m_faultCycle && stateOnly(data, bytes) && f.m_faultSeen++ == f.m_faultN)
        {
            ++f.m_stats.packetsDropped;
            return;
        }
        if (!f.m_opt.fast)
            f.m_path1Hash.update(data, bytes);
        if (f.m_opt.collectPath1)
        {
            f.m_path1Bytes.insert(f.m_path1Bytes.end(), data, data + bytes);
            f.m_path1Packets.push_back(bytes);
        }
        f.m_gif.feedPath1(data, bytes, codes);
    }

    bool FrameReader::Bridge::triangle(const uint32_t *nine) { return triangleSub(nine, nullptr); }

    bool FrameReader::Bridge::triangleWSub(uint32_t *nine, const uint32_t tw[3], const uint32_t *codes)
    {
        nine[11] = tw[0], nine[23] = tw[1], nine[35] = tw[2];
        return triangleSub(nine, codes);
    }

    bool FrameReader::Bridge::triangleSub(const uint32_t *nine, const uint32_t *codes)
    {
        // Only where packet() would have done nothing but feed the GIF reader: no collection, no hash (the fast reader
        // has none), no tap that wants the packet. The planted packet fault drops state packets only.
        FrameReader &f = *self;
        if (!f.m_opt.fast || f.m_opt.collectPath1 || (f.m_tap && !f.m_tap->fastTriangles()))
            return false;
        return f.m_gif.feedPath1Triangle(nine, codes);
    }

    bool FrameReader::Bridge::shapeBatch(uint32_t program, const uint8_t *consts, uint32_t constBytes, const uint8_t *tris, uint32_t count, const void *owner)
    {
        FrameReader &f = *self;
        if (!f.m_opt.fast || f.m_opt.collectPath1 || (f.m_tap && !f.m_tap->fastTriangles()))
            return false;
        if (owner)
        {
            const rc::rd::draw3d::Mesh &mesh = *static_cast<const rc::rd::draw3d::Mesh *>(owner);
            f.m_gif.shapeMesh(program, consts, constBytes, mesh, static_cast<uint32_t>(tris - mesh.bytes.data()), count);
            return true;
        }
        f.m_gif.shapeBatch(program, consts, constBytes, tris, count);
        return true;
    }

    void FrameReader::Bridge::runEnd(const Vu1Run &run, uint8_t *vuData, float (*vf)[4])
    {
        if (self->m_tap)
            self->m_tap->runEnd(run, vuData, vf);
    }

    bool FrameReader::Bridge::readsVuMemory() const { return self->m_tap && self->m_tap->readsVuMemory(); }

    bool FrameReader::kickPath1(const KickView &k, const RamView &ram, uint32_t mxcsr)
    {
        ++m_stats.path1Kicks;
        m_path1Hash = Hash64{};
        m_path1Bytes.clear();
        m_path1Packets.clear();
        const uint32_t firstCmd = static_cast<uint32_t>(m_gif.list().cmds.size());
        m_gif.beginPath1Kick();
        m_kick = &k;
        m_spanOrder.resize(k.spanCount);
        for (uint32_t i = 0; i < k.spanCount; ++i)
            m_spanOrder[i] = i;
        std::stable_sort(m_spanOrder.begin(), m_spanOrder.end(), [&k](uint32_t a, uint32_t b) { return k.spans[a].streamOffset < k.spans[b].streamOffset; });
        m_nextSpan = 0;
        // (R3) On two threads when asked for, unless a tap needs every call on this one.
        const bool piped = m_opt.pipeline && m_opt.fast && (!m_tap || m_tap->anyThread());
        const bool ok = piped ? pipedKick(k, ram, mxcsr) : m_vif.kick(k, ram, mxcsr, m_bridge);
        scopesUntil(~0u);
        m_kick = nullptr;
        m_gif.endPath1Kick(!ok);
        m_path1Ranges.push_back(firstCmd);
        m_path1Ranges.push_back(static_cast<uint32_t>(m_gif.list().cmds.size()));
        if (!ok)
            ++m_stats.guardedKicks;
        m_path1Count = m_path1Hash.length();
        m_path1HashValue = m_path1Hash.finish();
        return ok;
    }
}
