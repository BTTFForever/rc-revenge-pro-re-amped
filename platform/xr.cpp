// (VR_DESIGN.md, stage 2) xr.h.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include "xr.h"
#include "vr.h"
#include "xr_pad.h"

extern "C"
{
#include "rhi_native.h"
#include "vk/rhi_vk.h"
}

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rc::xr
{
    namespace
    {
        // The flat screen (menus, movies, the Track Editor, split screen): its pixels, its width and how far ahead, in metres.
        constexpr uint32_t kFlatWidth = 1920u, kFlatHeight = 1080u;
        constexpr float kFlatMetres = 3.0f, kFlatAway = 2.5f;

        struct Swapchain
        {
            XrSwapchain handle = XR_NULL_HANDLE;
            uint32_t width = 0u, height = 0u;
            std::vector<VkImage> images;
            bool taken = false; // an image is acquired: released() gives it back
        };

        enum class Shown { Nothing, Eyes, Flat };

        struct State
        {
            XrInstance instance = XR_NULL_HANDLE;
            XrSystemId system = XR_NULL_SYSTEM_ID;
            XrSession session = XR_NULL_HANDLE;
            XrSpace space = XR_NULL_HANDLE;
            bool refreshExtension = false;
            PFN_xrGetDisplayRefreshRateFB getRefresh = nullptr;
            PFN_vkCmdPipelineBarrier barrier = nullptr;
            PFN_vkCmdCopyImage copy = nullptr;

            Swapchain eyes[2], flat;
            uint32_t eyeWidth = 0u, eyeHeight = 0u;

            XrSessionState sessionState = XR_SESSION_STATE_UNKNOWN;
            bool begun = false; // between xrBeginFrame and xrEndFrame
            bool render = false, lost = false, endedByHeadset = false;
            XrTime time = 0;
            XrDuration shortest = 0;
            uint64_t frames = 0u, eyePictures = 0u, flatPictures = 0u;
            uint32_t span = 0u, spanAgain = 0u; // the last ten seconds' frames with the eyes shown; those with no new picture
            bool fresh = false;                 // this frame has a new one

            bool located = false, haveBase = false, wantBase = false, worn = false;
            XrTime baseChange = 0; // the runtime recentred: the base is taken again from this time on
            XrView views[2]{};     // this frame's
            float baseYaw = 0.0f;
            XrVector3f base{};

            Shown shown = Shown::Nothing;
            XrView shownViews[2]{}; // the head the eyes' pictures were drawn for
            uint32_t shownWidth = 0u, shownHeight = 0u;
        };
        State g;
        std::atomic<bool> g_running{false}, g_focused{false};

        bool ok(XrResult r, const char *what)
        {
            if (XR_SUCCEEDED(r))
                return true;
            char text[XR_MAX_RESULT_STRING_SIZE] = "?";
            if (g.instance)
                xrResultToString(g.instance, r, text);
            static int told = 0;
            if (told < 40)
            {
                ++told;
                std::fprintf(stderr, "[xr] %s: %s (%d)\n", what, text, static_cast<int>(r));
            }
            if (r == XR_ERROR_SESSION_LOST || r == XR_ERROR_INSTANCE_LOST || r == XR_ERROR_RUNTIME_FAILURE)
                g.lost = true;
            return false;
        }

        template <class F>
        F entry(const char *name)
        {
            PFN_xrVoidFunction f = nullptr;
            if (!ok(xrGetInstanceProcAddr(g.instance, name, &f), name))
                return nullptr;
            return reinterpret_cast<F>(f);
        }

        // rhi_vk_set_makers
        int32_t makeInstance(void *getProc, const void *info, void *instance)
        {
            const auto make = entry<PFN_xrCreateVulkanInstanceKHR>("xrCreateVulkanInstanceKHR");
            XrVulkanInstanceCreateInfoKHR ci{XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
            ci.systemId = g.system;
            ci.pfnGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(getProc);
            ci.vulkanCreateInfo = static_cast<const VkInstanceCreateInfo *>(info);
            VkResult vr = VK_ERROR_INITIALIZATION_FAILED;
            if (!make || !ok(make(g.instance, &ci, static_cast<VkInstance *>(instance), &vr), "xrCreateVulkanInstanceKHR"))
                return VK_ERROR_INITIALIZATION_FAILED;
            return vr;
        }
        void *physicalDevice(void *instance)
        {
            const auto find = entry<PFN_xrGetVulkanGraphicsDevice2KHR>("xrGetVulkanGraphicsDevice2KHR");
            XrVulkanGraphicsDeviceGetInfoKHR gi{XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
            gi.systemId = g.system;
            gi.vulkanInstance = static_cast<VkInstance>(instance);
            VkPhysicalDevice device = VK_NULL_HANDLE;
            if (!find || !ok(find(g.instance, &gi, &device), "xrGetVulkanGraphicsDevice2KHR"))
                return nullptr;
            return device;
        }
        int32_t makeDevice(void *getProc, void *physical, const void *info, void *device)
        {
            const auto make = entry<PFN_xrCreateVulkanDeviceKHR>("xrCreateVulkanDeviceKHR");
            XrVulkanDeviceCreateInfoKHR ci{XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
            ci.systemId = g.system;
            ci.pfnGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(getProc);
            ci.vulkanPhysicalDevice = static_cast<VkPhysicalDevice>(physical);
            ci.vulkanCreateInfo = static_cast<const VkDeviceCreateInfo *>(info);
            VkResult vr = VK_ERROR_INITIALIZATION_FAILED;
            if (!make || !ok(make(g.instance, &ci, static_cast<VkDevice *>(device), &vr), "xrCreateVulkanDeviceKHR"))
                return VK_ERROR_INITIALIZATION_FAILED;
            return vr;
        }

        bool makeSwapchain(Swapchain &s, int64_t format, uint32_t width, uint32_t height)
        {
            XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
            ci.format = format;
            ci.sampleCount = ci.faceCount = ci.arraySize = ci.mipCount = 1u;
            ci.width = width;
            ci.height = height;
            uint32_t n = 0u;
            if (!ok(xrCreateSwapchain(g.session, &ci, &s.handle), "xrCreateSwapchain") ||
                !ok(xrEnumerateSwapchainImages(s.handle, 0u, &n, nullptr), "xrEnumerateSwapchainImages"))
                return false;
            std::vector<XrSwapchainImageVulkan2KHR> images(n, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
            if (!ok(xrEnumerateSwapchainImages(s.handle, n, &n, reinterpret_cast<XrSwapchainImageBaseHeader *>(images.data())), "xrEnumerateSwapchainImages"))
                return false;
            for (const auto &i : images)
                s.images.push_back(i.image);
            s.width = width;
            s.height = height;
            return true;
        }

        // v turned by q.
        XrVector3f turn(const XrQuaternionf &q, const XrVector3f &v)
        {
            const XrVector3f t{2.0f * (q.y * v.z - q.z * v.y), 2.0f * (q.z * v.x - q.x * v.z), 2.0f * (q.x * v.y - q.y * v.x)};
            return {v.x + q.w * t.x + q.y * t.z - q.z * t.y, v.y + q.w * t.y + q.z * t.x - q.x * t.z, v.z + q.w * t.z + q.x * t.y - q.y * t.x};
        }
        // Into the base's axes: turned back about the vertical by its yaw.
        XrVector3f toBase(const XrVector3f &v)
        {
            const float c = std::cos(g.baseYaw), s = std::sin(g.baseYaw);
            return {c * v.x - s * v.z, v.y, s * v.x + c * v.z};
        }

        void takeBase()
        {
            const XrVector3f f = turn(g.views[0].pose.orientation, {0.0f, 0.0f, -1.0f});
            if (f.x * f.x + f.z * f.z < 0.05f) // looking straight up or down: no heading to take
                return;
            g.baseYaw = std::atan2(-f.x, -f.z);
            const XrVector3f &a = g.views[0].pose.position, &b = g.views[1].pose.position;
            g.base = {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
            g.haveBase = true;
            g.wantBase = false;
            std::fprintf(stderr, "[xr] straight ahead taken: yaw %.0f degrees, head at %.2f %.2f %.2f m\n", g.baseYaw * 57.29578f, g.base.x, g.base.y, g.base.z);
        }

        void setRunning(bool on)
        {
            g_running.store(on, std::memory_order_relaxed);
            if (!on)
            {
                rc::vr::setHeadsetHz(0);
                g_focused.store(false, std::memory_order_relaxed);
                g.begun = false;
            }
        }

        void pollEvents()
        {
            for (;;)
            {
                XrEventDataBuffer e{XR_TYPE_EVENT_DATA_BUFFER};
                if (xrPollEvent(g.instance, &e) != XR_SUCCESS)
                    return;
                if (e.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
                {
                    static const char *const kNames[] = {"unknown", "idle", "ready", "synchronized", "visible", "focused", "stopping", "loss pending", "exiting"};
                    const XrSessionState s = reinterpret_cast<const XrEventDataSessionStateChanged *>(&e)->state;
                    g.sessionState = s;
                    std::fprintf(stderr, "[xr] headset %s\n", s >= 0 && s <= 8 ? kNames[s] : "?");
                    g_focused.store(s == XR_SESSION_STATE_FOCUSED, std::memory_order_relaxed);
                    if (s == XR_SESSION_STATE_READY)
                    {
                        XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
                        bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                        if (ok(xrBeginSession(g.session, &bi), "xrBeginSession"))
                            setRunning(true);
                    }
                    else if (s == XR_SESSION_STATE_STOPPING)
                    {
                        ok(xrEndSession(g.session), "xrEndSession");
                        setRunning(false);
                    }
                    else if (s == XR_SESSION_STATE_FOCUSED && !g.worn)
                        g.wantBase = g.worn = true; // until now it may have lain on the desk
                    else if (s == XR_SESSION_STATE_LOSS_PENDING || s == XR_SESSION_STATE_EXITING)
                        g.lost = true;
                }
                else if (e.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING)
                {
                    const auto *c = reinterpret_cast<const XrEventDataReferenceSpaceChangePending *>(&e);
                    if (c->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL)
                    {
                        g.baseChange = c->changeTime;
                        g.wantBase = true;
                    }
                }
                else if (e.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING)
                    g.lost = true;
            }
        }

        // The rate the game is asked to run at: the headset's own number where it gives one, else the shortest gap between its
        // pictures so far (it may double while the graphics card is late).
        void noteRate(XrDuration period)
        {
            float hz = 0.0f;
            if (g.getRefresh && (g.frames % 90u) == 0u && XR_SUCCEEDED(g.getRefresh(g.session, &hz)) && hz > 1.0f)
                rc::vr::setHeadsetHz(static_cast<int>(std::lround(hz)));
            if (rc::vr::headsetHz() > 0 && g.getRefresh)
                return;
            if (period > 1000000 && (g.shortest == 0 || period < g.shortest))
            {
                g.shortest = period;
                rc::vr::setHeadsetHz(static_cast<int>(std::lround(1e9 / static_cast<double>(period))));
            }
        }

        bool copyInto(RhiCommandList cl, Swapchain &s, RhiTexture picture, uint32_t width, uint32_t height)
        {
            RhiNativeTexture from{};
            void *list = nullptr;
            if (!rhi_native_texture(picture, &from) || !rhi_native_command_list(cl, &list))
                return false;
            uint32_t index = 0u;
            if (!ok(xrAcquireSwapchainImage(s.handle, nullptr, &index), "xrAcquireSwapchainImage"))
                return false;
            s.taken = true;
            XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
            wi.timeout = XR_INFINITE_DURATION;
            if (!ok(xrWaitSwapchainImage(s.handle, &wi), "xrWaitSwapchainImage"))
                return false;
            const RhiTextureBarrier toCopy{picture, RHI_STATE_SHADER_READ, RHI_STATE_COPY_SRC};
            rhi_cmd_barrier(cl, &toCopy, 1u);
            const bool open = rhi_cmd_external_begin(cl); // (the barrier above goes out here)
            if (open)
            {
                const auto cb = static_cast<VkCommandBuffer>(list);
                VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.image = s.images[index];
                b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
                g.barrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, nullptr, 0u, nullptr, 1u, &b);
                VkImageCopy c{};
                c.srcSubresource = c.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
                c.extent = {width, height, 1u};
                g.copy(cb, reinterpret_cast<VkImage>(from.image), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.images[index],
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &c);
                b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; // as the runtime wants it back
                g.barrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0u, 0u, nullptr, 0u, nullptr, 1u, &b);
                rhi_cmd_external_end(cl);
            }
            const RhiTextureBarrier back{picture, RHI_STATE_COPY_SRC, RHI_STATE_SHADER_READ};
            rhi_cmd_barrier(cl, &back, 1u);
            return open;
        }

        void destroySession()
        {
            setRunning(false);
            rc::xrpad::destroy();
            rhi_wait_idle();
            for (Swapchain *s : {&g.eyes[0], &g.eyes[1], &g.flat})
            {
                if (s->handle)
                    xrDestroySwapchain(s->handle);
                *s = Swapchain{};
            }
            if (g.space)
                xrDestroySpace(g.space);
            if (g.session)
                xrDestroySession(g.session);
            g.space = XR_NULL_HANDLE;
            g.session = XR_NULL_HANDLE;
            g.shown = Shown::Nothing;
            rc::vr::setHeadset(false);
        }
    }

    bool start()
    {
        std::vector<const char *> want{XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
        uint32_t n = 0u;
        if (const XrResult r = xrEnumerateInstanceExtensionProperties(nullptr, 0u, &n, nullptr); XR_FAILED(r))
        {
            std::fprintf(stderr, "[xr] no VR software answers (OpenXR, %d): the game starts without the headset\n", static_cast<int>(r));
            return false;
        }
        std::vector<XrExtensionProperties> have(n, {XR_TYPE_EXTENSION_PROPERTIES});
        xrEnumerateInstanceExtensionProperties(nullptr, n, &n, have.data());
        const auto offered = [&](const char *name) { return std::any_of(have.begin(), have.end(), [&](const auto &e) { return !std::strcmp(e.extensionName, name); }); };
        if (!offered(want[0]))
        {
            std::fprintf(stderr, "[xr] the VR software does not take Vulkan pictures (%s): the game starts without the headset\n", want[0]);
            return false;
        }
        g.refreshExtension = offered(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        if (g.refreshExtension)
            want.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        std::snprintf(ci.applicationInfo.applicationName, sizeof ci.applicationInfo.applicationName, "RC Revenge Pro Re-Amped");
        ci.applicationInfo.applicationVersion = 1u;
        ci.applicationInfo.apiVersion = XR_API_VERSION_1_0; // the oldest is enough, and every runtime takes it
        ci.enabledExtensionCount = static_cast<uint32_t>(want.size());
        ci.enabledExtensionNames = want.data();
        XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};
        si.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        if (!ok(xrCreateInstance(&ci, &g.instance), "xrCreateInstance") || !ok(xrGetSystem(g.instance, &si, &g.system), "xrGetSystem"))
        {
            std::fprintf(stderr, "[xr] no headset is connected: the game starts without it\n");
            stop();
            return false;
        }
        XrInstanceProperties ip{XR_TYPE_INSTANCE_PROPERTIES};
        xrGetInstanceProperties(g.instance, &ip);
        XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES};
        xrGetSystemProperties(g.instance, g.system, &sp);
        std::fprintf(stderr, "[xr] %s %u.%u.%u, headset \"%s\", pictures up to %ux%u\n", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion),
                     XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion), sp.systemName, sp.graphicsProperties.maxSwapchainImageWidth,
                     sp.graphicsProperties.maxSwapchainImageHeight);
        XrGraphicsRequirementsVulkan2KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
        const auto requirements = entry<PFN_xrGetVulkanGraphicsRequirements2KHR>("xrGetVulkanGraphicsRequirements2KHR");
        if (!requirements || !ok(requirements(g.instance, g.system, &req), "xrGetVulkanGraphicsRequirements2KHR"))
        {
            stop();
            return false;
        }
        static const RhiVkMakers makers{makeInstance, physicalDevice, makeDevice};
        rhi_vk_set_makers(&makers);
        return true;
    }

    bool attach()
    {
        const auto failed = []
        {
            std::fprintf(stderr, "[xr] the headset could not be started: the game shows in its window\n");
            destroySession();
            return false;
        };
        RhiNativeDevice d{};
        if (!g.instance || !rhi_native_device(&d) || d.kind != RHI_NATIVE_VULKAN)
            return failed();
        const auto proc = reinterpret_cast<PFN_vkGetDeviceProcAddr>(d.getDeviceProcAddr);
        g.barrier = reinterpret_cast<PFN_vkCmdPipelineBarrier>(proc(static_cast<VkDevice>(d.device), "vkCmdPipelineBarrier"));
        g.copy = reinterpret_cast<PFN_vkCmdCopyImage>(proc(static_cast<VkDevice>(d.device), "vkCmdCopyImage"));
        XrGraphicsBindingVulkan2KHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
        binding.instance = static_cast<VkInstance>(d.instance);
        binding.physicalDevice = static_cast<VkPhysicalDevice>(d.physicalDevice);
        binding.device = static_cast<VkDevice>(d.device);
        binding.queueFamilyIndex = d.queueFamily;
        binding.queueIndex = 0u;
        XrSessionCreateInfo ci{XR_TYPE_SESSION_CREATE_INFO};
        ci.next = &binding;
        ci.systemId = g.system;
        if (!g.barrier || !g.copy || !ok(xrCreateSession(g.instance, &ci, &g.session), "xrCreateSession"))
            return failed();
        XrReferenceSpaceCreateInfo rs{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        rs.poseInReferenceSpace.orientation.w = 1.0f;
        if (!ok(xrCreateReferenceSpace(g.session, &rs, &g.space), "xrCreateReferenceSpace"))
            return failed();
        if (g.refreshExtension)
            g.getRefresh = entry<PFN_xrGetDisplayRefreshRateFB>("xrGetDisplayRefreshRateFB");

        uint32_t n = 0u;
        XrViewConfigurationView v[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
        if (!ok(xrEnumerateViewConfigurationViews(g.instance, g.system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2u, &n, v), "xrEnumerateViewConfigurationViews") || n != 2u)
            return failed();
        g.eyeWidth = std::max(v[0].recommendedImageRectWidth, v[1].recommendedImageRectWidth);
        g.eyeHeight = std::max(v[0].recommendedImageRectHeight, v[1].recommendedImageRectHeight);

        // The game's colours are ready for a screen, and the pictures are copied bit for bit: a format whose values the runtime
        // reads as such (sRGB), in the game's order of channels.
        n = 0u;
        xrEnumerateSwapchainFormats(g.session, 0u, &n, nullptr);
        std::vector<int64_t> formats(n);
        xrEnumerateSwapchainFormats(g.session, n, &n, formats.data());
        std::string list;
        for (const int64_t f : formats)
            list += " " + std::to_string(f);
        int64_t format = 0;
        for (const int64_t f : {static_cast<int64_t>(VK_FORMAT_R8G8B8A8_SRGB), static_cast<int64_t>(VK_FORMAT_R8G8B8A8_UNORM)})
            if (!format && std::find(formats.begin(), formats.end(), f) != formats.end())
                format = f;
        std::fprintf(stderr, "[xr] %ux%u an eye; formats%s, taken %lld%s\n", g.eyeWidth, g.eyeHeight, list.c_str(), static_cast<long long>(format),
                     format == VK_FORMAT_R8G8B8A8_UNORM ? " (the colours may be too bright)" : "");
        if (!format || !makeSwapchain(g.eyes[0], format, g.eyeWidth, g.eyeHeight) || !makeSwapchain(g.eyes[1], format, g.eyeWidth, g.eyeHeight) ||
            !makeSwapchain(g.flat, format, kFlatWidth, kFlatHeight))
            return failed();
        for (XrView &view : g.views)
            view = {XR_TYPE_VIEW};
        rc::xrpad::create(g.instance, g.session);
        g.lost = false;
        rc::vr::setHeadset(true);
        return true;
    }

    void detach()
    {
        if (!g.session)
            return;
        std::fprintf(stderr, "[xr] closed: %llu headset frames, %llu pictures for the eyes, %llu for the flat screen\n", static_cast<unsigned long long>(g.frames),
                     static_cast<unsigned long long>(g.eyePictures), static_cast<unsigned long long>(g.flatPictures));
        destroySession();
    }

    void stop()
    {
        rhi_vk_set_makers(nullptr);
        if (g.instance)
            xrDestroyInstance(g.instance);
        g = State{};
    }

    bool attached() { return g.session != XR_NULL_HANDLE; }
    bool running() { return g_running.load(std::memory_order_relaxed); }
    bool focused() { return g_focused.load(std::memory_order_relaxed); }

    void beginFrame()
    {
        if (!g.session)
            return;
        pollEvents();
        if (g.lost)
        {
            std::fprintf(stderr, "[xr] the headset left the game: it goes on in its window (VR again at the next start)\n");
            destroySession();
            return;
        }
        if (!running())
            return;
        XrFrameState fs{XR_TYPE_FRAME_STATE};
        if (!ok(xrWaitFrame(g.session, nullptr, &fs), "xrWaitFrame") || !ok(xrBeginFrame(g.session, nullptr), "xrBeginFrame"))
            return;
        g.begun = true;
        g.fresh = false;
        if (rc::xrpad::update(focused()))
            recentre();
        g.render = fs.shouldRender == XR_TRUE;
        g.time = fs.predictedDisplayTime;
        noteRate(fs.predictedDisplayPeriod);
        ++g.frames;
        XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
        li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        li.displayTime = g.time;
        li.space = g.space;
        XrViewState vs{XR_TYPE_VIEW_STATE};
        XrView now[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        uint32_t n = 0u;
        constexpr XrViewStateFlags kBoth = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT;
        if (ok(xrLocateViews(g.session, &li, &vs, 2u, &n, now), "xrLocateViews") && n == 2u && (vs.viewStateFlags & kBoth) == kBoth)
        {
            g.views[0] = now[0];
            g.views[1] = now[1];
            g.located = true;
            if (!g.haveBase || (g.wantBase && g.time >= g.baseChange))
                takeBase();
            // For the sound: the head in the game camera's axes (as in views()).
            rc::vr::Head h;
            const XrVector3f &a = now[0].pose.position, &b = now[1].pose.position;
            const XrVector3f at = toBase({(a.x + b.x) * 0.5f - g.base.x, (a.y + b.y) * 0.5f - g.base.y, (a.z + b.z) * 0.5f - g.base.z});
            const XrVector3f axes[3] = {toBase(turn(now[0].pose.orientation, {1.0f, 0.0f, 0.0f})), toBase(turn(now[0].pose.orientation, {0.0f, 1.0f, 0.0f})),
                                        toBase(turn(now[0].pose.orientation, {0.0f, 0.0f, -1.0f}))};
            for (int i = 0; i < 3; ++i)
            {
                h.axis[i][0] = axes[i].x;
                h.axis[i][1] = axes[i].y;
                h.axis[i][2] = -axes[i].z;
            }
            const float scale = rc::vr::unitsPerMetre();
            h.at[0] = at.x * scale;
            h.at[1] = at.y * scale;
            h.at[2] = -at.z * scale;
            rc::vr::setHead(h);
        }
    }

    void endFrame()
    {
        if (!g.begun)
            return;
        g.begun = false;
        // Every ten seconds of 3D: how many of the headset's frames had to show the last picture again (loads and all).
        if (g.render && g.shown == Shown::Eyes)
        {
            g.spanAgain += g.fresh ? 0u : 1u;
            if (++g.span >= 10u * static_cast<uint32_t>(std::max(rc::vr::headsetHz(), 60)))
            {
                if (g.spanAgain)
                    std::fprintf(stderr, "[xr] %u of the last %u headset frames showed a picture again\n", g.spanAgain, g.span);
                g.span = g.spanAgain = 0u;
            }
        }
        XrCompositionLayerProjectionView pv[2]{};
        XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
        const XrCompositionLayerBaseHeader *layer = nullptr;
        if (g.render && g.shown == Shown::Eyes)
        {
            for (int e = 0; e < 2; ++e)
            {
                pv[e] = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
                pv[e].pose = g.shownViews[e].pose;
                pv[e].fov = g.shownViews[e].fov;
                pv[e].subImage.swapchain = g.eyes[e].handle;
                pv[e].subImage.imageRect.extent = {static_cast<int32_t>(g.shownWidth), static_cast<int32_t>(g.shownHeight)};
            }
            projection.space = g.space;
            projection.viewCount = 2u;
            projection.views = pv;
            layer = reinterpret_cast<const XrCompositionLayerBaseHeader *>(&projection);
        }
        else if (g.render && g.shown == Shown::Flat && g.haveBase)
        {
            quad.space = g.space;
            quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            quad.subImage.swapchain = g.flat.handle;
            quad.subImage.imageRect.extent = {static_cast<int32_t>(g.shownWidth), static_cast<int32_t>(g.shownHeight)};
            quad.pose.orientation = {0.0f, std::sin(g.baseYaw * 0.5f), 0.0f, std::cos(g.baseYaw * 0.5f)};
            quad.pose.position = {g.base.x - std::sin(g.baseYaw) * kFlatAway, g.base.y, g.base.z - std::cos(g.baseYaw) * kFlatAway};
            quad.size = {kFlatMetres, kFlatMetres * static_cast<float>(g.shownHeight) / static_cast<float>(g.shownWidth)};
            layer = reinterpret_cast<const XrCompositionLayerBaseHeader *>(&quad);
        }
        XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
        ei.displayTime = g.time;
        ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        ei.layerCount = layer ? 1u : 0u;
        ei.layers = layer ? &layer : nullptr;
        ok(xrEndFrame(g.session, &ei), "xrEndFrame");
    }

    void eyeSize(uint32_t &width, uint32_t &height)
    {
        width = g.eyeWidth;
        height = g.eyeHeight;
    }
    void flatSize(uint32_t &width, uint32_t &height)
    {
        width = kFlatWidth;
        height = kFlatHeight;
    }

    rc::rd::Stereo views(float aspect)
    {
        rc::rd::Stereo s = rc::vr::panel(aspect);
        const float scale = rc::vr::unitsPerMetre(), depth = rc::vr::depth();
        XrVector3f at[2], middle{};
        for (int e = 0; e < 2; ++e)
        {
            const XrVector3f &p = g.views[e].pose.position;
            at[e] = toBase({p.x - g.base.x, p.y - g.base.y, p.z - g.base.z});
            middle = {middle.x + at[e].x * 0.5f, middle.y + at[e].y * 0.5f, middle.z + at[e].z * 0.5f};
        }
        for (int e = 0; e < 2; ++e)
        {
            rc::rd::EyeView &v = s.eye[e];
            const XrView &view = g.views[e];
            const XrVector3f axes[3] = {toBase(turn(view.pose.orientation, {1.0f, 0.0f, 0.0f})), toBase(turn(view.pose.orientation, {0.0f, 1.0f, 0.0f})),
                                        toBase(turn(view.pose.orientation, {0.0f, 0.0f, -1.0f}))};
            const float p[3] = {middle.x + (at[e].x - middle.x) * depth, middle.y + (at[e].y - middle.y) * depth, -(middle.z + (at[e].z - middle.z) * depth)};
            for (int k = 0; k < 3; ++k)
            {
                // OpenXR looks along -z, the game along +z.
                v.m[k][0] = axes[k].x;
                v.m[k][1] = axes[k].y;
                v.m[k][2] = -axes[k].z;
                v.t[k] = -(v.m[k][0] * p[0] + v.m[k][1] * p[1] + v.m[k][2] * p[2]) * scale;
            }
            v.left = std::tan(view.fov.angleLeft);
            v.right = std::tan(view.fov.angleRight);
            v.up = std::tan(view.fov.angleUp);
            v.down = std::tan(view.fov.angleDown);
        }
        return s;
    }

    void showEyes(RhiCommandList cl, RhiTexture left, RhiTexture right, uint32_t width, uint32_t height)
    {
        if (!g.begun || !g.located)
            return;
        width = std::min(width, g.eyeWidth);
        height = std::min(height, g.eyeHeight);
        if (!width || !height || !copyInto(cl, g.eyes[0], left, width, height) || !copyInto(cl, g.eyes[1], right, width, height))
            return;
        g.shown = Shown::Eyes;
        g.shownViews[0] = g.views[0];
        g.shownViews[1] = g.views[1];
        g.shownWidth = width;
        g.shownHeight = height;
        ++g.eyePictures;
        g.fresh = true;
    }

    void showFlat(RhiCommandList cl, RhiTexture picture, uint32_t width, uint32_t height)
    {
        if (!g.begun || !copyInto(cl, g.flat, picture, width, height))
            return;
        g.shown = Shown::Flat;
        g.shownWidth = width;
        g.shownHeight = height;
        ++g.flatPictures;
    }

    void released()
    {
        for (Swapchain *s : {&g.eyes[0], &g.eyes[1], &g.flat})
            if (s->taken)
            {
                s->taken = false;
                ok(xrReleaseSwapchainImage(s->handle, nullptr), "xrReleaseSwapchainImage");
            }
    }

    void recentre()
    {
        g.wantBase = true;
        g.baseChange = 0;
    }
}
