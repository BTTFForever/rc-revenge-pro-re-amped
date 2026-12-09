#pragma once

// (R3, NOTES "Vulkan R3: the reader at 120") The fast reader's workers. A VIF1 kick is first decoded whole (Vif1Reader's
// plan); every run of the track family whose input lies in TOPS views becomes a task here: the run's constants as
// predicted, its input (pointers into the RAM view, which is the kick's) and its texture blocks. Worker threads classify
// the tasks' triangles (rc::shape::classifyFast) while the reader executes the kick in order; at a run the reader takes
// its task's result if a worker has finished it, computes the run itself if none has started it, and waits a moment if
// one is on it. A result is only used when its constants are the run's (rc::shape::runFast), so what the workers
// predicted wrongly costs time, never a bit of the list.
//
// One kick at a time: begin() ... add() ... start() ... take() ... finish(), on the reader's thread; between finish()
// and the next begin() no worker reads a task or the RAM view. Results (FastPre::nine) stay valid until the next begin().

#include "../shape/fast_run.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace rc::rd
{
    class FastPool
    {
    public:
        struct Stats
        {
            uint64_t kicks = 0, tasks = 0, triangles = 0;
            uint64_t taken = 0;      // results a worker had finished when the run came
            uint64_t waited = 0;     // ... of them after waiting for the worker
            uint64_t own = 0;        // tasks the reader computed itself (no worker had started them)
            uint64_t timeouts = 0;   // tasks the reader computed itself after waiting too long for a worker
            uint64_t cancelled = 0;  // tasks whose run did not read the planned input
        };

        explicit FastPool(unsigned workers);
        ~FastPool();
        FastPool(const FastPool &) = delete;
        FastPool &operator=(const FastPool &) = delete;

        unsigned workers() const { return static_cast<unsigned>(m_threads.size()); }
        const Stats &stats() const { return m_stats; }

        // A new kick (the workers are idle): `mxcsr` is the kick's, `options` the fast paths' (planted faults).
        void begin(uint32_t mxcsr, const rc::shape::FastOptions &options);
        // A task: the segments and blocks are copied. Returns its number.
        int add(uint32_t program, const rc::shape::FastConsts &consts, const rc::shape::FastSegment *segments, uint32_t segmentCount,
                const rc::shape::FastBlock *blocks, uint32_t blockCount, uint32_t triangles);
        // The workers start on the tasks added.
        void start();
        // Whether task `task` was planned on exactly these segments.
        bool sameInput(int task, const rc::shape::FastSegment *segments, uint32_t segmentCount) const;
        // The task's result, or null: the caller computes the run itself.
        const rc::shape::FastPre *take(int task);
        // The task is not wanted (a worker that has not started it will not).
        void cancel(int task);
        // The kick is over: returns when no worker is on a task.
        void finish();

    private:
        struct Task
        {
            uint32_t program, segFirst, segCount, blockFirst, blockCount, triangles, outFirst;
            rc::shape::FastPre pre;
        };
        // A worker's quadwords for the kick: chunks that are never moved while a kick's results are in use.
        struct Arena
        {
            struct Chunk
            {
                uint32_t *words = nullptr;
                size_t capacity = 0; // in words
            };
            std::vector<Chunk> chunks;
            size_t chunk = 0, used = 0;
            uint64_t generation = 0;
            uint32_t *reserve(size_t words);
            void commit(size_t words) { used += words; }
            ~Arena();
        };
        void run(unsigned index);

        std::vector<std::thread> m_threads;
        std::vector<std::unique_ptr<Arena>> m_arenas;
        std::mutex m_mutex;
        std::condition_variable m_wake, m_idle;
        uint64_t m_generation = 0;
        bool m_running = false, m_stop = false;
        unsigned m_active = 0;

        // The kick's tasks: written by the reader before start(), read by the workers after.
        std::vector<Task> m_tasks;
        std::vector<rc::shape::FastSegment> m_segments;
        std::vector<rc::shape::FastBlock> m_blocks;
        std::vector<uint8_t> m_outcome;
        std::unique_ptr<std::atomic<uint8_t>[]> m_state; // 0 waiting, 1 a worker is on it, 2 done, 3 the reader's
        size_t m_stateCapacity = 0;
        uint32_t m_count = 0, m_triangles = 0, m_mxcsr = 0x1F80u;
        rc::shape::FastOptions m_options;
        alignas(64) std::atomic<uint32_t> m_next{0};
        Stats m_stats;
    };
}
