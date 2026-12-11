// The fast reader's workers: see fast_pool.h.
#include "fast_pool.h"

#include <pthread.h>
#include <xmmintrin.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace rc::rd
{
    using namespace rc::shape;

    namespace
    {
        constexpr size_t kChunkWords = (1u << 20) / 4u; // 1 MB
    }

    FastPool::Arena::~Arena()
    {
        for (Chunk &c : chunks)
            _mm_free(c.words);
    }

    uint32_t *FastPool::Arena::reserve(size_t words)
    {
        if (chunk < chunks.size() && used + words > chunks[chunk].capacity)
        {
            ++chunk;
            used = 0;
        }
        while (chunk < chunks.size() && chunks[chunk].capacity < words)
            ++chunk; // (a task larger than a chunk: its own, below)
        if (chunk >= chunks.size())
        {
            Chunk c;
            c.capacity = std::max(words, kChunkWords);
            c.words = static_cast<uint32_t *>(_mm_malloc(c.capacity * 4u, 64));
            chunks.push_back(c);
            chunk = chunks.size() - 1;
            used = 0;
        }
        return chunks[chunk].words + used;
    }

    FastPool::FastPool(unsigned workers)
        : m_tasks(new Task[kMaxTasks]), m_segments(new FastSegment[kMaxSegments]), m_blocks(new FastBlock[kMaxBlocks]), m_outcome(new uint8_t[kMaxTriangles]),
          m_state(new std::atomic<uint8_t>[kMaxTasks])
    {
        for (unsigned i = 0; i < workers; ++i)
            m_arenas.push_back(std::make_unique<Arena>());
        for (unsigned i = 0; i < workers; ++i)
            m_threads.emplace_back(&FastPool::run, this, i);
    }

    FastPool::~FastPool()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_all();
        for (std::thread &t : m_threads)
            t.join();
    }

    void FastPool::begin(uint32_t mxcsr, const FastOptions &options)
    {
        m_count = m_segmentsUsed = m_blocksUsed = m_triangles = 0;
        m_mxcsr = mxcsr;
        m_options = options;
        ++m_planStats.kicks;
        m_published.store(0, std::memory_order_relaxed);
        m_next.store(0, std::memory_order_relaxed);
        m_closed.store(false, std::memory_order_relaxed);
        m_stopClaims.store(false, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            ++m_generation;
            m_running = true;
        }
        m_wake.notify_all();
    }

    int FastPool::add(uint32_t program, const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks,
                      uint32_t blockCount, uint32_t triangles)
    {
        if (m_count >= kMaxTasks || m_segmentsUsed + segmentCount > kMaxSegments || m_blocksUsed + blockCount > kMaxBlocks ||
            m_triangles + triangles > kMaxTriangles)
        {
            ++m_planStats.overflow;
            return -1;
        }
        Task &t = m_tasks[m_count];
        t.program = program;
        t.segFirst = m_segmentsUsed;
        t.segCount = segmentCount;
        t.blockFirst = m_blocksUsed;
        t.blockCount = blockCount;
        t.triangles = triangles;
        t.outFirst = m_triangles;
        t.pre.consts = consts;
        t.pre.outcome = m_outcome.get() + m_triangles;
        t.pre.nine = nullptr;
        t.pre.triangles = triangles;
        std::copy(segments, segments + segmentCount, m_segments.get() + m_segmentsUsed);
        std::copy(blocks, blocks + blockCount, m_blocks.get() + m_blocksUsed);
        m_segmentsUsed += segmentCount;
        m_blocksUsed += blockCount;
        m_triangles += triangles;
        m_state[m_count].store(0, std::memory_order_relaxed);
        ++m_planStats.tasks;
        m_planStats.triangles += triangles;
        m_published.store(++m_count, std::memory_order_release);
        return static_cast<int>(m_count - 1u);
    }

    void FastPool::close() { m_closed.store(true, std::memory_order_release); }

    bool FastPool::sameInput(int task, const FastSegment *segments, uint32_t segmentCount) const
    {
        const Task &t = m_tasks[static_cast<size_t>(task)];
        if (t.segCount != segmentCount)
            return false;
        for (uint32_t i = 0; i < segmentCount; ++i)
        {
            const FastSegment &a = m_segments[t.segFirst + i], &b = segments[i];
            if (a.first != b.first || a.count != b.count || a.data != b.data)
                return false;
        }
        return true;
    }

    void FastPool::cancel(int task)
    {
        uint8_t expected = 0;
        m_state[static_cast<size_t>(task)].compare_exchange_strong(expected, 3, std::memory_order_acq_rel);
        ++m_stats.cancelled;
    }

    const FastPre *FastPool::take(int task)
    {
        std::atomic<uint8_t> &state = m_state[static_cast<size_t>(task)];
        uint8_t s = state.load(std::memory_order_acquire);
        if (s == 0)
        {
            if (state.compare_exchange_strong(s, 3, std::memory_order_acq_rel))
            {
                ++m_stats.own;
                return nullptr;
            }
        }
        if (s == 1)
        {
            // A worker is on it: a run is a few microseconds of work, so wait for it (a moment: the worker's thread may
            // have lost its processor, and then the run is computed here; the worker's result is not used).
            for (uint32_t spin = 0; spin < 4000u; ++spin)
            {
                _mm_pause();
                if ((s = state.load(std::memory_order_acquire)) == 2)
                    break;
            }
            if (s != 2)
            {
                ++m_stats.timeouts;
                return nullptr;
            }
            ++m_stats.waited;
        }
        if (s != 2)
            return nullptr;
        ++m_stats.taken;
        return &m_tasks[static_cast<size_t>(task)].pre;
    }

    void FastPool::finish()
    {
        m_stopClaims.store(true, std::memory_order_release);
        std::unique_lock<std::mutex> lock(m_mutex);
        m_running = false;
        m_idle.wait(lock, [this] { return m_active == 0; });
    }

    void FastPool::run(unsigned index)
    {
        char name[16];
        std::snprintf(name, sizeof name, "rc-shape-%u", index);
        pthread_setname_np(pthread_self(), name);
        Arena &arena = *m_arenas[index];
        uint64_t seen = 0;
        std::unique_lock<std::mutex> lock(m_mutex);
        for (;;)
        {
            m_wake.wait(lock, [&] { return m_stop || m_generation != seen; });
            if (m_stop)
                return;
            seen = m_generation;
            if (!m_running)
                continue; // woke after the kick it was called for had ended
            ++m_active;
            lock.unlock();

            arena.chunk = 0;
            arena.used = 0;
            uint32_t idle = 0;
            for (;;)
            {
                if (m_stopClaims.load(std::memory_order_acquire))
                    break;
                uint32_t i = m_next.load(std::memory_order_acquire);
                if (i >= m_published.load(std::memory_order_acquire))
                {
                    // None to take: the planner is still decoding (wait a moment for its next task), or has closed.
                    if (m_closed.load(std::memory_order_acquire) && i >= m_published.load(std::memory_order_acquire))
                        break;
                    if (++idle < 64u)
                        _mm_pause();
                    else
                        std::this_thread::yield();
                    continue;
                }
                if (!m_next.compare_exchange_weak(i, i + 1u, std::memory_order_acq_rel))
                    continue;
                idle = 0;
                uint8_t expected = 0;
                if (!m_state[i].compare_exchange_strong(expected, 1, std::memory_order_acq_rel))
                    continue;
                Task &t = m_tasks[i];
                uint32_t *nine = arena.reserve(static_cast<size_t>(t.triangles) * rc::shape::kNineStride);
                classifyFast(t.program, t.pre.consts, m_segments.get() + t.segFirst, t.segCount, m_blocks.get() + t.blockFirst, t.blockCount, m_mxcsr,
                             m_options, const_cast<uint8_t *>(t.pre.outcome), nine);
                uint32_t drawn = 0;
                for (uint32_t k = 0; k < t.triangles; ++k)
                    drawn += t.pre.outcome[k] == kOutDrawn;
                arena.commit(static_cast<size_t>(drawn) * rc::shape::kNineStride);
                t.pre.nine = nine;
                m_state[i].store(2, std::memory_order_release);
            }

            lock.lock();
            if (--m_active == 0)
                m_idle.notify_all();
        }
    }
}
