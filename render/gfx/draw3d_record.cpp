#include "draw3d_record.h"

namespace rc::rd::draw3d
{
    namespace
    {
        Frame g_frames[2];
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
}
