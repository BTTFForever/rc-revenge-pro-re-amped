#pragma once

// (R3, NOTES "Vulkan R3: the reader at 120") The fast reader's workers. A VIF1 kick is first decoded whole (Vif1Reader's
// plan); every run of the track family whose input lies in TOPS views becomes a task here: the run's constants as
// predicted, its input (pointers into the RAM view, which is the kick's) and its texture blocks. Worker threads classify
// the tasks' triangles (rc::shape::classifyFast) while the reader executes the kick in order; at a run the reader takes
// its task's result if a worker has finished it, computes the run itself if none has started it, and waits a moment if
// one is on it. A result is only used when its constants are the run's (rc::shape::runFast), so what the workers
// predicted wrongly costs time, never a bit of the list.
//
// One kick at a time: begin(), then add() ... close() on the thread that decodes the kick (the planner) while take() /
// cancel() ... finish() run on the thread that executes it (R3b: the two may be different threads, and the workers
// start on a task as soon as it is added); between finish() and the next begin() no worker reads a task or the RAM
// view. Results (FastPre::nine) stay valid until the next begin(). The tasks' storage is fixed (nothing moves while
// a worker reads it): a kick with more tasks than fit gets no task for the rest (add returns -1: the run computes).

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
            uint64_t overflow = 0;   // runs that got no task because the kick's storage was full
        };

        explicit FastPool(unsigned workers);
        ~FastPool();
        FastPool(const FastPool &) = delete;
        FastPool &operator=(const FastPool &) = delete;

        unsigned workers() const { return static_cast<unsigned>(m_threads.size()); }
        Stats stats() const
        {
            Stats s = m_stats;
            s.kicks = m_planStats.kicks, s.tasks = m_planStats.tasks, s.triangles = m_planStats.triangles, s.overflow = m_planStats.overflow;
            return s;
        }

        // A new kick (the workers are idle): `mxcsr` is the kick's, `options` the fast paths' (planted faults). The
        // workers wake and take tasks as they are added.
        void begin(uint32_t mxcsr, const rc::shape::FastOptions &options);
        // A task: the segments and blocks are copied. Returns its number, or -1 (no room: no task).
        int add(uint32_t program, const rc::shape::FastConsts &consts, const rc::shape::FastSegment *segments, uint32_t segmentCount,
                const rc::shape::FastBlock *blocks, uint32_t blockCount, uint32_t triangles);
        // No more tasks in this kick (a worker that finds none left goes back to sleep).
        void close();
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

        // The kick's tasks: each written by the planner before it is published (m_published), read by the workers and
        // the executor after. Fixed arrays.
        static constexpr uint32_t kMaxTasks = 1u << 14, kMaxSegments = 1u << 18, kMaxBlocks = 1u << 16, kMaxTriangles = 1u << 20;
        std::unique_ptr<Task[]> m_tasks;
        std::unique_ptr<rc::shape::FastSegment[]> m_segments;
        std::unique_ptr<rc::shape::FastBlock[]> m_blocks;
        std::unique_ptr<uint8_t[]> m_outcome;
        std::unique_ptr<std::atomic<uint8_t>[]> m_state; // 0 waiting, 1 a worker is on it, 2 done, 3 the reader's
        uint32_t m_mxcsr = 0x1F80u;
        rc::shape::FastOptions m_options;
        // The planner's (its own cache lines: the executor and the workers are other threads).
        alignas(64) uint32_t m_count = 0;
        uint32_t m_segmentsUsed = 0, m_blocksUsed = 0, m_triangles = 0;
        Stats m_planStats; // kicks, tasks, triangles, overflow
        alignas(64) std::atomic<uint32_t> m_published{0}; // tasks the workers may take
        std::atomic<bool> m_closed{false}, m_stopClaims{false};
        alignas(64) std::atomic<uint32_t> m_next{0};
        alignas(64) Stats m_stats; // the executor's: taken, waited, own, timeouts, cancelled
    };
}
