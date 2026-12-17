// (Way B, NATIVE_3D_DESIGN.md 6) shape_gpu.h. The Vulkan objects are made through the device's own vkGetDeviceProcAddr
// (rhi_native_device), so nothing here links a Vulkan library.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include "shape_gpu.h"

extern "C"
{
#include "rhi_native.h"
}

#include "spv_shape_comp.h"

#include <cstring>
#include <vector>

namespace rc::rd
{
    struct ShapeGpu::Fns
    {
        PFN_vkCreateShaderModule createShaderModule;
        PFN_vkDestroyShaderModule destroyShaderModule;
        PFN_vkCreateDescriptorSetLayout createSetLayout;
        PFN_vkDestroyDescriptorSetLayout destroySetLayout;
        PFN_vkCreatePipelineLayout createLayout;
        PFN_vkDestroyPipelineLayout destroyLayout;
        PFN_vkCreateComputePipelines createPipelines;
        PFN_vkDestroyPipeline destroyPipeline;
        PFN_vkCreateDescriptorPool createPool;
        PFN_vkDestroyDescriptorPool destroyPool;
        PFN_vkResetDescriptorPool resetPool;
        PFN_vkAllocateDescriptorSets allocateSets;
        PFN_vkUpdateDescriptorSets updateSets;
        PFN_vkCmdBindPipeline bindPipeline;
        PFN_vkCmdBindDescriptorSets bindSets;
        PFN_vkCmdDispatch dispatch;
        PFN_vkCmdPipelineBarrier barrier;
        PFN_vkCmdCopyBuffer copyBuffer;
    };

    namespace
    {
        constexpr uint32_t kSetsPerPool = 256u;
        constexpr uint32_t kBindings = 4u; // the input, the records, the store, the draw commands
    }

    ShapeGpu::~ShapeGpu() { destroy(); }

    bool ShapeGpu::create(std::string *why)
    {
        destroy();
        const auto fail = [&](const char *w)
        {
            if (why)
                *why = w;
            destroy();
            return false;
        };
        const RhiLimits *lim = rhi_limits();
        if (!lim || !lim->roundRtz32 || !lim->shaderFloat64)
            return fail("no 32-bit floats rounding toward zero, or no doubles in shaders");
        RhiNativeDevice nd{};
        if (!rhi_native_device(&nd) || nd.kind != RHI_NATIVE_VULKAN || !nd.device || !nd.getDeviceProcAddr)
            return fail("no Vulkan device");
        PFN_vkGetDeviceProcAddr gdp;
        std::memcpy(&gdp, &nd.getDeviceProcAddr, sizeof(gdp));
        VkDevice dev = static_cast<VkDevice>(nd.device);
        m_device = nd.device;
        m_fn = new Fns{};
        bool all = true;
        const auto load = [&](auto &f, const char *name)
        {
            PFN_vkVoidFunction p = gdp(dev, name);
            std::memcpy(&f, &p, sizeof(p));
            all = all && p;
        };
        load(m_fn->createShaderModule, "vkCreateShaderModule");
        load(m_fn->destroyShaderModule, "vkDestroyShaderModule");
        load(m_fn->createSetLayout, "vkCreateDescriptorSetLayout");
        load(m_fn->destroySetLayout, "vkDestroyDescriptorSetLayout");
        load(m_fn->createLayout, "vkCreatePipelineLayout");
        load(m_fn->destroyLayout, "vkDestroyPipelineLayout");
        load(m_fn->createPipelines, "vkCreateComputePipelines");
        load(m_fn->destroyPipeline, "vkDestroyPipeline");
        load(m_fn->createPool, "vkCreateDescriptorPool");
        load(m_fn->destroyPool, "vkDestroyDescriptorPool");
        load(m_fn->resetPool, "vkResetDescriptorPool");
        load(m_fn->allocateSets, "vkAllocateDescriptorSets");
        load(m_fn->updateSets, "vkUpdateDescriptorSets");
        load(m_fn->bindPipeline, "vkCmdBindPipeline");
        load(m_fn->bindSets, "vkCmdBindDescriptorSets");
        load(m_fn->dispatch, "vkCmdDispatch");
        load(m_fn->barrier, "vkCmdPipelineBarrier");
        load(m_fn->copyBuffer, "vkCmdCopyBuffer");
        if (!all)
            return fail("a Vulkan entry point is missing");

        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sm.codeSize = sizeof(spv_shape_comp);
        sm.pCode = spv_shape_comp;
        VkShaderModule module = VK_NULL_HANDLE;
        if (m_fn->createShaderModule(dev, &sm, nullptr, &module) != VK_SUCCESS)
            return fail("vkCreateShaderModule");
        m_module = reinterpret_cast<uint64_t>(module);

        VkDescriptorSetLayoutBinding b[kBindings]{};
        for (uint32_t i = 0; i < kBindings; ++i)
        {
            b[i].binding = i;
            b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            b[i].descriptorCount = 1u;
            b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = kBindings;
        dl.pBindings = b;
        VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
        if (m_fn->createSetLayout(dev, &dl, nullptr, &setLayout) != VK_SUCCESS)
            return fail("vkCreateDescriptorSetLayout");
        m_setLayout = reinterpret_cast<uint64_t>(setLayout);
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1u;
        pl.pSetLayouts = &setLayout;
        VkPipelineLayout layout = VK_NULL_HANDLE;
        if (m_fn->createLayout(dev, &pl, nullptr, &layout) != VK_SUCCESS)
            return fail("vkCreatePipelineLayout");
        m_layout = reinterpret_cast<uint64_t>(layout);
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cp.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        cp.stage.module = module;
        cp.stage.pName = "main";
        cp.layout = layout;
        VkPipeline pipeline = VK_NULL_HANDLE;
        if (m_fn->createPipelines(dev, VK_NULL_HANDLE, 1u, &cp, nullptr, &pipeline) != VK_SUCCESS)
            return fail("vkCreateComputePipelines");
        m_pipeline = reinterpret_cast<uint64_t>(pipeline);
        for (uint32_t s = 0; s < RHI_FRAMES_IN_FLIGHT; ++s)
        {
            const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kBindings * kSetsPerPool};
            VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            dp.maxSets = kSetsPerPool;
            dp.poolSizeCount = 1u;
            dp.pPoolSizes = &size;
            VkDescriptorPool pool = VK_NULL_HANDLE;
            if (m_fn->createPool(dev, &dp, nullptr, &pool) != VK_SUCCESS)
                return fail("vkCreateDescriptorPool");
            m_pools[s] = reinterpret_cast<uint64_t>(pool);
        }
        m_ready = true;
        return true;
    }

    void ShapeGpu::destroy()
    {
        if (m_fn && m_device)
        {
            VkDevice dev = static_cast<VkDevice>(m_device);
            for (uint64_t &p : m_pools)
                if (p)
                    m_fn->destroyPool(dev, reinterpret_cast<VkDescriptorPool>(p), nullptr), p = 0;
            if (m_pipeline)
                m_fn->destroyPipeline(dev, reinterpret_cast<VkPipeline>(m_pipeline), nullptr);
            if (m_layout)
                m_fn->destroyLayout(dev, reinterpret_cast<VkPipelineLayout>(m_layout), nullptr);
            if (m_setLayout)
                m_fn->destroySetLayout(dev, reinterpret_cast<VkDescriptorSetLayout>(m_setLayout), nullptr);
            if (m_module)
                m_fn->destroyShaderModule(dev, reinterpret_cast<VkShaderModule>(m_module), nullptr);
        }
        m_pipeline = m_layout = m_setLayout = m_module = 0;
        delete m_fn;
        m_fn = nullptr;
        m_device = nullptr;
        m_ready = false;
        m_poolSlot = ~0u;
    }

    bool ShapeGpu::copy(RhiCommandList cl, RhiBuffer src, RhiBuffer dst, const Region *regions, uint32_t count)
    {
        if (!m_ready || !count)
            return count == 0u;
        uint64_t srcBuf = 0, srcSize = 0, dstBuf = 0, dstSize = 0;
        void *cbp = nullptr;
        if (!rhi_native_buffer(src, &srcBuf, &srcSize) || !rhi_native_buffer(dst, &dstBuf, &dstSize))
            return false;
        if (!rhi_cmd_external_begin(cl))
            return false;
        if (!rhi_native_command_list(cl, &cbp) || !cbp)
        {
            rhi_cmd_external_end(cl);
            return false;
        }
        VkCommandBuffer cb = static_cast<VkCommandBuffer>(cbp);
        // Earlier copies into the store (a source now) and the dispatches' reads of it before these writes.
        VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        before.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT;
        before.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        m_fn->barrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      0u, 1u, &before, 0u, nullptr, 0u, nullptr);
        std::vector<VkBufferCopy> r(count);
        for (uint32_t i = 0; i < count; ++i)
            r[i] = VkBufferCopy{regions[i].from, regions[i].to, regions[i].bytes};
        m_fn->copyBuffer(cb, reinterpret_cast<VkBuffer>(srcBuf), reinterpret_cast<VkBuffer>(dstBuf), count, r.data());
        rhi_cmd_external_end(cl);
        return true;
    }

    bool ShapeGpu::dispatch(RhiCommandList cl, RhiBuffer in, RhiBuffer out, RhiBuffer store, RhiBuffer commands, uint32_t batches)
    {
        if (!m_ready || !batches)
            return false;
        uint64_t inBuf = 0, inSize = 0, outBuf = 0, outSize = 0, storeBuf = 0, storeSize = 0, cmdBuf = 0, cmdSize = 0;
        void *cbp = nullptr;
        if (!rhi_native_buffer(in, &inBuf, &inSize) || !rhi_native_buffer(out, &outBuf, &outSize) || !rhi_native_buffer(store, &storeBuf, &storeSize) ||
            !rhi_native_buffer(commands, &cmdBuf, &cmdSize))
            return false;
        VkDevice dev = static_cast<VkDevice>(m_device);
        // A frame slot's pool is reset when the slot comes round again (its earlier frame's work is done by then).
        const uint32_t slot = rhi_frame_slot();
        VkDescriptorPool pool = reinterpret_cast<VkDescriptorPool>(m_pools[slot]);
        if (slot != m_poolSlot)
        {
            m_fn->resetPool(dev, pool, 0);
            m_poolSlot = slot;
        }
        VkDescriptorSetLayout setLayout = reinterpret_cast<VkDescriptorSetLayout>(m_setLayout);
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = pool;
        ai.descriptorSetCount = 1u;
        ai.pSetLayouts = &setLayout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (m_fn->allocateSets(dev, &ai, &set) != VK_SUCCESS)
        {
            m_fn->resetPool(dev, pool, 0);
            if (m_fn->allocateSets(dev, &ai, &set) != VK_SUCCESS)
                return false;
        }
        VkDescriptorBufferInfo bi[kBindings]{};
        const uint64_t bufs[kBindings] = {inBuf, outBuf, storeBuf, cmdBuf};
        for (uint32_t i = 0; i < kBindings; ++i)
        {
            bi[i].buffer = reinterpret_cast<VkBuffer>(bufs[i]);
            bi[i].range = VK_WHOLE_SIZE;
        }
        VkWriteDescriptorSet wr[kBindings]{};
        for (uint32_t i = 0; i < kBindings; ++i)
        {
            wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            wr[i].dstSet = set;
            wr[i].dstBinding = i;
            wr[i].descriptorCount = 1u;
            wr[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            wr[i].pBufferInfo = &bi[i];
        }
        m_fn->updateSets(dev, kBindings, wr, 0u, nullptr);
        if (!rhi_cmd_external_begin(cl))
            return false;
        if (!rhi_native_command_list(cl, &cbp) || !cbp)
        {
            rhi_cmd_external_end(cl);
            return false;
        }
        VkCommandBuffer cb = static_cast<VkCommandBuffer>(cbp);
        m_fn->bindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, reinterpret_cast<VkPipeline>(m_pipeline));
        m_fn->bindSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, reinterpret_cast<VkPipelineLayout>(m_layout), 0u, 1u, &set, 0u, nullptr);
        // The host's writes of the input (an upload buffer written this frame) and the copies into the store before the
        // shader reads them; the shader's records and draw commands before the draws read them.
        VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        before.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        before.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        m_fn->barrier(cb, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0u, 1u, &before, 0u, nullptr, 0u,
                      nullptr);
        m_fn->dispatch(cb, batches < 65535u ? batches : 65535u, (batches + 65534u) / 65535u, 1u); // (rows of 65,535: the least limit)
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        after.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        after.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        m_fn->barrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                      VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0u, 1u, &after, 0u,
                      nullptr, 0u, nullptr);
        rhi_cmd_external_end(cl);
        return true;
    }
}
