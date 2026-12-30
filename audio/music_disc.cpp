#include "music_disc.h"

#include <algorithm>
#include <cstring>
#include <set>

#ifndef _WIN32
#define _fseeki64 fseeko // off_t has 64 bits on ARM64
#endif

namespace rc::audio
{
    namespace
    {
        constexpr uint32_t kSector = 2048u;
    }

    MusicImageFile::MusicImageFile(const std::string &path) : m_file(std::fopen(path.c_str(), "rb")) {}

    MusicImageFile::~MusicImageFile()
    {
        if (m_file)
            std::fclose(m_file);
    }

    bool MusicImageFile::readSectors(uint32_t lsn, uint32_t count, void *destination)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_file)
            return false;
        if (_fseeki64(m_file, static_cast<long long>(lsn) * kSector, SEEK_SET) != 0)
            return false;
        return std::fread(destination, kSector, count, m_file) == count;
    }

    MusicStreamCache::MusicStreamCache(MusicDisc &disc) : m_disc(disc), m_thread([this] { loader(); }) {}

    MusicStreamCache::~MusicStreamCache()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_all();
        m_thread.join();
    }

    void MusicStreamCache::streamHint(uint32_t first, uint32_t last)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (last <= first)
                return;
            m_stream = {first, last};
            m_haveStream = true;
            m_readPosition = first;
        }
        m_wake.notify_all();
    }

    std::vector<uint32_t> MusicStreamCache::wanted() const
    {
        std::vector<uint32_t> chunks;
        if (!m_haveStream)
            return chunks;
        const uint32_t first = m_stream.first, last = m_stream.last;
        const auto add = [&](uint32_t from, uint32_t to) { // sectors [from, to), clipped to the stream
            from = std::max(from, first);
            to = std::min(to, last);
            for (uint32_t c = from / kChunkSectors; from < to && c <= (to - 1u) / kChunkSectors; ++c)
                if (std::find(chunks.begin(), chunks.end(), c) == chunks.end())
                    chunks.push_back(c);
        };
        if (last - first <= kWholeStreamSectors)
        {
            const uint32_t position = std::clamp(m_readPosition, first, last);
            add(position, last); // from where it reads, then the rest
            add(first, position);
        }
        else
        {
            const uint32_t position = std::clamp(m_readPosition, first, last);
            add(position, position + kAheadSectors);
            add(first, first + kLoopSectors);
            if (position + kAheadSectors > last) // the loop back comes inside the window
                add(first, first + (position + kAheadSectors - last));
        }
        return chunks;
    }

    void MusicStreamCache::evict(const std::vector<uint32_t> &keep)
    {
        for (auto it = m_chunks.begin(); it != m_chunks.end() && m_chunks.size() > kBudgetChunks;)
            if (std::find(keep.begin(), keep.end(), it->first) == keep.end())
                it = m_chunks.erase(it);
            else
                ++it;
    }

    void MusicStreamCache::loader()
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        for (;;)
        {
            if (m_stop)
                return;
            uint32_t next = ~0u;
            const std::vector<uint32_t> want = wanted();
            for (uint32_t c : want)
                if (m_chunks.find(c) == m_chunks.end())
                {
                    next = c;
                    break;
                }
            if (next == ~0u)
            {
                m_busy = false;
                m_idle.notify_all();
                m_wake.wait(lock);
                continue;
            }
            m_busy = true;
            lock.unlock();
            auto data = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(kChunkSectors) * kSector);
            // A chunk past the end of the image is read sector by sector, as far as it goes.
            bool ok = m_disc.readSectors(next * kChunkSectors, kChunkSectors, data->data());
            lock.lock();
            if (ok)
            {
                m_chunks[next] = std::move(data);
                m_loaded += kChunkSectors;
                evict(want);
            }
            else
            {
                // Leave it to the reads (they will miss and go to the disc); do not ask again for this stream.
                m_haveStream = false;
            }
        }
    }

    bool MusicStreamCache::readSectors(uint32_t lsn, uint32_t count, void *destination)
    {
        auto *out = static_cast<uint8_t *>(destination);
        bool hit = true;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            for (uint32_t s = 0u; s < count && hit; ++s)
                hit = m_chunks.find((lsn + s) / kChunkSectors) != m_chunks.end();
            if (hit)
                for (uint32_t s = 0u; s < count; ++s)
                {
                    const auto &chunk = *m_chunks[(lsn + s) / kChunkSectors];
                    std::memcpy(out + static_cast<size_t>(s) * kSector,
                                chunk.data() + static_cast<size_t>((lsn + s) % kChunkSectors) * kSector, kSector);
                }
            m_readPosition = lsn + count;
        }
        m_wake.notify_all();
        if (hit)
        {
            ++m_hits;
            return true;
        }
        ++m_misses;
        return m_disc.readSectors(lsn, count, destination);
    }

    void MusicStreamCache::waitIdle()
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_idle.wait(lock, [this] {
            if (m_busy || m_stop)
                return m_stop;
            for (uint32_t c : wanted())
                if (m_chunks.find(c) == m_chunks.end())
                    return false;
            return true;
        });
    }
}
