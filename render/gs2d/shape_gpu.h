#pragma once

// (Way B, NATIVE_3D_DESIGN.md 6) The compute dispatch that turns a list's SHAPE_BATCH triangles into Gs2dPrim records
// (shape.comp), recorded into the RHI's command list between rhi_cmd_external_begin and _end on the Vulkan device behind
// the RHI (rhi_native.h). The RHI has no compute stage of its own; this is the one place that talks to Vulkan directly.
// Needs 32-bit floats that round toward zero (RhiLimits.roundRtz32) and shaderFloat64.

#include "rhi.h"

#include <cstdint>
#include <string>

namespace rc::rd
{
    class ShapeGpu
    {
    public:
        ShapeGpu() = default;
        ~ShapeGpu();
        ShapeGpu(const ShapeGpu &) = delete;
        ShapeGpu &operator=(const ShapeGpu &) = delete;

        bool create(std::string *why = nullptr);
        void destroy();
        bool ready() const { return m_ready; }
        // `batches` batches of `in` (shape.comp's input; their triangles there or in `store`) into records in `out` and
        // their draw commands in `commands` (four words a batch), in the current frame slot's command list. False:
        // nothing recorded (the caller draws nothing of the batches).
        bool dispatch(RhiCommandList cl, RhiBuffer in, RhiBuffer out, RhiBuffer store, RhiBuffer commands, uint32_t batches);
        // (Way B2) Copies between buffers (the kept meshes into the store, the store into a larger one), before the
        // dispatch in the same command list: each region {source offset, destination offset, bytes}.
        struct Region
        {
            uint64_t from, to, bytes;
        };
        bool copy(RhiCommandList cl, RhiBuffer src, RhiBuffer dst, const Region *regions, uint32_t count);

    private:
        struct Fns;
        Fns *m_fn = nullptr;
        bool m_ready = false;
        void *m_device = nullptr;
        uint64_t m_setLayout = 0, m_layout = 0, m_pipeline = 0, m_module = 0;
        uint64_t m_pools[RHI_FRAMES_IN_FLIGHT] = {};
        uint32_t m_poolSlot = ~0u;
        uint64_t m_poolFrame[RHI_FRAMES_IN_FLIGHT] = {};
    };
}
