#pragma once

// The disc behind MusicHost (native sound batch 4). MusicStreamCache keeps the stream MusicHost reads ahead of it in
// memory, filled by a loader thread from another MusicDisc (the runtime's ISO reader in the game, a file offline):
// a stream of up to 16 MB (a race track's XA2) is loaded whole from its first sector; a longer one (FRONTEND.XA2,
// 48 MB) a window ahead of the reads plus its first sectors, where it loops back to. A read that finds its sectors
// loaded is a copy; one that does not reads them from the disc there and then (counted: "misses"). The data are the
// same either way; only the time a read takes depends on the cache.

#include "music_host.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rc::audio
{
    // A disc image file of 2048-byte sectors (the ISO): offline, and for tests.
    class MusicImageFile final : public MusicDisc
    {
    public:
        explicit MusicImageFile(const std::string &path);
        ~MusicImageFile() override;
        [[nodiscard]] bool isOpen() const noexcept { return m_file != nullptr; }
        bool readSectors(uint32_t lsn, uint32_t count, void *destination) override;

    private:
        std::mutex m_mutex;
        std::FILE *m_file = nullptr;
    };

    class MusicStreamCache final : public MusicDisc
    {
    public:
        static constexpr uint32_t kChunkSectors = 64u;          // 128 KB
        static constexpr uint32_t kWholeStreamSectors = 8192u;  // 16 MB
        static constexpr uint32_t kAheadSectors = 2048u;        // 4 MB ahead of the reads in a longer stream
        static constexpr uint32_t kLoopSectors = 512u;          // and its first 1 MB
        static constexpr size_t kBudgetChunks = 320u;           // 40 MB at most in memory

        explicit MusicStreamCache(MusicDisc &disc);
        ~MusicStreamCache() override;

        bool readSectors(uint32_t lsn, uint32_t count, void *destination) override;
        void streamHint(uint32_t first, uint32_t last) override;

        [[nodiscard]] uint64_t hits() const noexcept { return m_hits.load(); }
        [[nodiscard]] uint64_t misses() const noexcept { return m_misses.load(); }
        [[nodiscard]] uint64_t loadedSectors() const noexcept { return m_loaded.load(); }
        // Blocks until the loader has nothing left to do (offline: to make the counts repeatable).
        void waitIdle();

    private:
        struct Stream
        {
            uint32_t first = 0u, last = 0u;
        };
        void loader();
        // The chunks wanted now, nearest first. Caller holds m_mutex.
        std::vector<uint32_t> wanted() const;
        void evict(const std::vector<uint32_t> &keep);

        MusicDisc &m_disc;
        std::mutex m_mutex;
        std::condition_variable m_wake;
        std::condition_variable m_idle;
        std::map<uint32_t, std::shared_ptr<std::vector<uint8_t>>> m_chunks; // by chunk index (lsn / kChunkSectors)
        Stream m_stream;
        bool m_haveStream = false;
        uint32_t m_readPosition = 0u;
        bool m_stop = false;
        bool m_busy = false;
        std::atomic<uint64_t> m_hits{0u}, m_misses{0u}, m_loaded{0u};
        std::thread m_thread;
    };
}
