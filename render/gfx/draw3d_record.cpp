#include "draw3d_record.h"

#include <atomic>
#include <mutex>
#include <unordered_map>

namespace rc::rd::draw3d
{
    namespace
    {
        Frame g_frames[2];

        struct Kept
        {
            std::shared_ptr<const Mesh> mesh;
            uint64_t cycle = 0;
        };
        std::mutex g_keptMutex;
        std::unordered_map<uint64_t, Kept> g_kept;
        uint64_t g_keptSwept = 0;
        std::atomic<uint64_t> g_serial{0};
    }

    uint32_t &memoryEpoch()
    {
        static uint32_t epoch = 0;
        return epoch;
    }

    Frame &frame(uint32_t half) { return g_frames[half & 1u]; }

    const Frame *frameOf(uint32_t tagAddress)
    {
        for (const Frame &f : g_frames)
            if (!f.records.empty() && tagAddress >= f.first && tagAddress - f.first < f.records.size() * 16u)
                return &f;
        return nullptr;
    }

    uint64_t nextMeshSerial() { return g_serial.fetch_add(1u, std::memory_order_relaxed) + 1u; }

    void keepMesh(const Mesh &mesh, uint64_t cycle)
    {
        std::lock_guard<std::mutex> lock(g_keptMutex);
        auto it = g_kept.find(mesh.serial);
        if (it == g_kept.end())
            g_kept.emplace(mesh.serial, Kept{mesh.shared_from_this(), cycle});
        else
            it->second.cycle = cycle;
        if (cycle >= g_keptSwept + 256u || cycle < g_keptSwept)
        {
            g_keptSwept = cycle;
            std::erase_if(g_kept, [cycle](const auto &k) { return cycle > k.second.cycle + 1200u || cycle < k.second.cycle; });
        }
    }

    std::shared_ptr<const Mesh> keptMesh(uint64_t serial)
    {
        std::lock_guard<std::mutex> lock(g_keptMutex);
        auto it = g_kept.find(serial);
        return it == g_kept.end() ? nullptr : it->second.mesh;
    }
}
