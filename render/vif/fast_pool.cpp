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
        constexpr uint32_t kStopClaims = 0x80000000u;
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
        m_tasks.clear();
        m_segments.clear();
        m_blocks.clear();
        m_triangles = 0;
        m_mxcsr = mxcsr;
        m_options = options;
        ++m_stats.kicks;
    }

    int FastPool::add(uint32_t program, const FastConsts &consts, const FastSegment *segments, uint32_t segmentCount, const FastBlock *blocks,
                      uint32_t blockCount, uint32_t triangles)
    {
        Task t;
        t.program = program;
        t.segFirst = static_cast<uint32_t>(m_segments.size());
        t.segCount = segmentCount;
        t.blockFirst = static_cast<uint32_t>(m_blocks.size());
        t.blockCount = blockCount;
        t.triangles = triangles;
        t.outFirst = m_triangles;
        t.pre.consts = consts;
        t.pre.outcome = nullptr;
        t.pre.nine = nullptr;
        t.pre.triangles = triangles;
        m_segments.insert(m_segments.end(), segments, segments + segmentCount);
        m_blocks.insert(m_blocks.end(), blocks, blocks + blockCount);
        m_triangles += triangles;
        m_tasks.push_back(t);
        ++m_stats.tasks;
        m_stats.triangles += triangles;
        return static_cast<int>(m_tasks.size() - 1);
    }

    void FastPool::start()
    {
        if (m_tasks.empty())
            return;
        if (m_outcome.size() < m_triangles)
            m_outcome.resize(m_triangles + m_triangles / 2u);
        if (m_stateCapacity < m_tasks.size())
        {
            m_stateCapacity = m_tasks.size() + m_tasks.size() / 2u;
            m_state.reset(new std::atomic<uint8_t>[m_stateCapacity]);
        }
        for (size_t i = 0; i < m_tasks.size(); ++i)
        {
            m_state[i].store(0, std::memory_order_relaxed);
            m_tasks[i].pre.outcome = m_outcome.data() + m_tasks[i].outFirst;
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_count = static_cast<uint32_t>(m_tasks.size());
            m_next.store(0, std::memory_order_relaxed);
            ++m_generation;
            m_running = true;
        }
        m_wake.notify_all();
    }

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
        if (m_tasks.empty())
            return;
        m_next.store(kStopClaims, std::memory_order_release);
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
            const uint32_t count = m_count;
            lock.unlock();

            arena.chunk = 0;
            arena.used = 0;
            for (;;)
            {
                const uint32_t i = m_next.fetch_add(1, std::memory_order_acq_rel);
                if (i >= count)
                    break;
                uint8_t expected = 0;
                if (!m_state[i].compare_exchange_strong(expected, 1, std::memory_order_acq_rel))
                    continue;
                Task &t = m_tasks[i];
                uint32_t *nine = arena.reserve(static_cast<size_t>(t.triangles) * 36u);
                classifyFast(t.program, t.pre.consts, m_segments.data() + t.segFirst, t.segCount, m_blocks.data() + t.blockFirst, t.blockCount, m_mxcsr,
                             m_options, const_cast<uint8_t *>(t.pre.outcome), nine);
                uint32_t drawn = 0;
                for (uint32_t k = 0; k < t.triangles; ++k)
                    drawn += t.pre.outcome[k] == kOutDrawn;
                arena.commit(static_cast<size_t>(drawn) * 36u);
                t.pre.nine = nine;
                m_state[i].store(2, std::memory_order_release);
            }

            lock.lock();
            if (--m_active == 0)
                m_idle.notify_all();
        }
    }
}
