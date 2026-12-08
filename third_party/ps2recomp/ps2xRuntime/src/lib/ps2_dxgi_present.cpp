// RC: the window's OpenGL picture presented through a DXGI flip-model swap chain (ps2_dxgi_present.h; NOTES.md
// "DXGI presentation (2026-12-08)"). Windows.h lives here only: raylib's names clash with it.
#include "ps2_dxgi_present.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <GL/gl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace
{
    // GL (core 3.0+) names not in the Windows SDK's 1.1 header.
    constexpr GLenum kReadFramebuffer = 0x8CA8, kDrawFramebuffer = 0x8CA9, kReadFramebufferBinding = 0x8CAA,
                     kDrawFramebufferBinding = 0x8CA6, kColorAttachment0 = 0x8CE0, kFramebufferComplete = 0x8CD5,
                     kFramebufferSrgb = 0x8DB9, kDeviceLuid = 0x9599, kRasterizerDiscard = 0x8C89;
    constexpr GLenum kAccessWriteDiscardNV = 0x0002;

    using GenFramebuffers = void(APIENTRY *)(GLsizei, GLuint *);
    using DeleteFramebuffers = void(APIENTRY *)(GLsizei, const GLuint *);
    using BindFramebuffer = void(APIENTRY *)(GLenum, GLuint);
    using FramebufferTexture2D = void(APIENTRY *)(GLenum, GLenum, GLenum, GLuint, GLint);
    using CheckFramebufferStatus = GLenum(APIENTRY *)(GLenum);
    using BlitFramebuffer = void(APIENTRY *)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
    using GetUnsignedBytev = void(APIENTRY *)(GLenum, GLubyte *);
    using GetExtensionsString = const char *(WINAPI *)(HDC);
    using DXOpenDevice = HANDLE(WINAPI *)(void *);
    using DXCloseDevice = BOOL(WINAPI *)(HANDLE);
    using DXRegisterObject = HANDLE(WINAPI *)(HANDLE, void *, GLuint, GLenum, GLenum);
    using DXUnregisterObject = BOOL(WINAPI *)(HANDLE, HANDLE);
    using DXLockObjects = BOOL(WINAPI *)(HANDLE, GLint, HANDLE *);

    template <typename T>
    void release(T *&object)
    {
        if (object)
            object->Release();
        object = nullptr;
    }

    struct State
    {
        bool active = false, tearing = false, failed = false;
        HWND window = nullptr;
        ID3D11Device *device = nullptr;
        ID3D11DeviceContext *context = nullptr;
        IDXGISwapChain1 *swapChain = nullptr;
        ID3D11Texture2D *shared = nullptr; // what OpenGL writes (WGL_NV_DX_interop2), copied to the back buffer
        UINT flags = 0u;                   // the swap chain's
        int width = 0, height = 0;
        HANDLE interopDevice = nullptr, interopObject = nullptr;
        GLuint texture = 0u, framebuffer = 0u;
        GenFramebuffers genFramebuffers = nullptr;
        DeleteFramebuffers deleteFramebuffers = nullptr;
        BindFramebuffer bindFramebuffer = nullptr;
        FramebufferTexture2D framebufferTexture2D = nullptr;
        CheckFramebufferStatus checkFramebufferStatus = nullptr;
        BlitFramebuffer blitFramebuffer = nullptr;
        DXOpenDevice dxOpenDevice = nullptr;
        DXCloseDevice dxCloseDevice = nullptr;
        DXRegisterObject dxRegisterObject = nullptr;
        DXUnregisterObject dxUnregisterObject = nullptr;
        DXLockObjects dxLockObjects = nullptr, dxUnlockObjects = nullptr;
        // mode (window thread only)
        int interval = 0;
        bool vrr = false;
        int monitorHz = 0;
        std::chrono::steady_clock::time_point lastPresent{};
        // statistics
        std::mutex statsMutex;
        uint64_t presents = 0u, timedPresents = 0u;
        double presentMsMax = 0.0, presentMsSum = 0.0;
        // capture
        std::atomic<bool> captureWanted{false};
        bool captured = false;
        std::vector<uint8_t> capture;
        int captureWidth = 0, captureHeight = 0;
    };
    State s;

    void *glProc(const char *name)
    {
        void *proc = reinterpret_cast<void *>(wglGetProcAddress(name));
        const auto value = reinterpret_cast<intptr_t>(proc);
        if (value == 0 || value == 1 || value == 2 || value == 3 || value == -1)
            return nullptr;
        return proc;
    }

    bool hasWord(const char *list, const char *name)
    {
        if (!list)
            return false;
        const size_t n = std::strlen(name);
        for (const char *p = std::strstr(list, name); p; p = std::strstr(p + n, name))
            if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0'))
                return true;
        return false;
    }

    // The D3D adapter OpenGL draws on: by LUID (GL_EXT_memory_object_win32) when the driver tells it, else the
    // high-performance one (what NvOptimusEnablement / AmdPowerXpressRequestHighPerformance pick for GL), else the default.
    IDXGIAdapter1 *pickAdapter(std::string &how)
    {
        IDXGIFactory1 *factory = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
            return nullptr;
        IDXGIAdapter1 *adapter = nullptr;
        if (const auto getLuid = reinterpret_cast<GetUnsignedBytev>(glProc("glGetUnsignedBytevEXT")))
        {
            while (glGetError() != GL_NO_ERROR)
            {
            }
            GLubyte luid[8] = {};
            getLuid(kDeviceLuid, luid);
            if (glGetError() == GL_NO_ERROR)
            {
                IDXGIAdapter1 *candidate = nullptr;
                for (UINT i = 0; !adapter && factory->EnumAdapters1(i, &candidate) != DXGI_ERROR_NOT_FOUND; ++i)
                {
                    DXGI_ADAPTER_DESC1 desc{};
                    if (SUCCEEDED(candidate->GetDesc1(&desc)) && std::memcmp(&desc.AdapterLuid, luid, sizeof(luid)) == 0)
                    {
                        adapter = candidate;
                        how = "the GL device's LUID";
                    }
                    else
                        candidate->Release();
                }
            }
        }
        if (!adapter)
        {
            IDXGIFactory6 *factory6 = nullptr;
            if (SUCCEEDED(factory->QueryInterface(__uuidof(IDXGIFactory6), reinterpret_cast<void **>(&factory6))))
            {
                if (SUCCEEDED(factory6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1),
                                                                   reinterpret_cast<void **>(&adapter))))
                    how = "high-performance preference";
                factory6->Release();
            }
        }
        factory->Release();
        return adapter;
    }

    void releaseTarget()
    {
        if (s.interopObject && s.dxUnregisterObject)
            s.dxUnregisterObject(s.interopDevice, s.interopObject);
        s.interopObject = nullptr;
        if (s.texture)
            glDeleteTextures(1, &s.texture);
        s.texture = 0u;
        release(s.shared);
    }

    // The shared texture at the swap chain's size, registered with GL and attached to the blit framebuffer.
    bool createTarget(std::string &error)
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(s.width);
        desc.Height = static_cast<UINT>(s.height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(s.device->CreateTexture2D(&desc, nullptr, &s.shared)))
        {
            error = "CreateTexture2D failed";
            return false;
        }
        glGenTextures(1, &s.texture);
        s.interopObject = s.dxRegisterObject(s.interopDevice, s.shared, s.texture, GL_TEXTURE_2D, kAccessWriteDiscardNV);
        if (!s.interopObject)
        {
            char text[64];
            std::snprintf(text, sizeof text, "wglDXRegisterObjectNV failed (%lu)", GetLastError());
            error = text;
            return false;
        }
        GLint drawBinding = 0;
        glGetIntegerv(kDrawFramebufferBinding, &drawBinding);
        s.bindFramebuffer(kDrawFramebuffer, s.framebuffer);
        bool complete = false;
        if (s.dxLockObjects(s.interopDevice, 1, &s.interopObject))
        {
            s.framebufferTexture2D(kDrawFramebuffer, kColorAttachment0, GL_TEXTURE_2D, s.texture, 0);
            complete = s.checkFramebufferStatus(kDrawFramebuffer) == kFramebufferComplete;
            s.dxUnlockObjects(s.interopDevice, 1, &s.interopObject);
        }
        s.bindFramebuffer(kDrawFramebuffer, static_cast<GLuint>(drawBinding));
        if (!complete)
        {
            error = "the shared texture is not a complete GL framebuffer";
            return false;
        }
        return true;
    }

    void teardown()
    {
        releaseTarget();
        if (s.framebuffer && s.deleteFramebuffers)
            s.deleteFramebuffers(1, &s.framebuffer);
        s.framebuffer = 0u;
        if (s.interopDevice && s.dxCloseDevice)
            s.dxCloseDevice(s.interopDevice);
        s.interopDevice = nullptr;
        release(s.swapChain);
        if (s.context)
        {
            s.context->ClearState();
            s.context->Flush();
        }
        release(s.context);
        release(s.device);
        s.active = false;
    }

    // Something went wrong mid-run: back to OpenGL's own SwapBuffers for the rest of the run (logged once).
    void fail(const char *what, long code)
    {
        std::fprintf(stderr, "[present] DXGI presentation stopped: %s (0x%08lx); OpenGL SwapBuffers from here on\n", what,
                     static_cast<unsigned long>(code));
        teardown();
        s.failed = true;
    }

    bool clientSize(int &width, int &height)
    {
        RECT rect{};
        if (!GetClientRect(s.window, &rect))
            return false;
        width = rect.right - rect.left;
        height = rect.bottom - rect.top;
        return true;
    }

    bool resize(int width, int height)
    {
        releaseTarget();
        s.context->ClearState();
        s.context->Flush();
        const HRESULT hr = s.swapChain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, s.flags);
        if (FAILED(hr))
        {
            fail("ResizeBuffers failed", hr);
            return false;
        }
        s.width = width;
        s.height = height;
        std::string error;
        if (!createTarget(error))
        {
            fail(error.c_str(), 0);
            return false;
        }
        std::fprintf(stderr, "[present] DXGI swap chain resized to %dx%d\n", width, height);
        return true;
    }

    void readBack()
    {
        D3D11_TEXTURE2D_DESC desc{};
        s.shared->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ID3D11Texture2D *staging = nullptr;
        if (FAILED(s.device->CreateTexture2D(&desc, nullptr, &staging)))
            return;
        s.context->CopyResource(staging, s.shared);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(s.context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped)))
        {
            s.capture.resize(static_cast<size_t>(desc.Width) * desc.Height * 4u);
            for (UINT y = 0; y < desc.Height; ++y)
            {
                uint8_t *row = s.capture.data() + static_cast<size_t>(y) * desc.Width * 4u;
                std::memcpy(row, static_cast<const uint8_t *>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch, desc.Width * 4u);
                for (UINT x = 0; x < desc.Width; ++x)
                    row[x * 4u + 3u] = 255u; // the window ignores alpha; the PNG should too
            }
            s.context->Unmap(staging, 0);
            s.captureWidth = static_cast<int>(desc.Width);
            s.captureHeight = static_cast<int>(desc.Height);
            s.captured = true;
        }
        staging->Release();
    }

    // The swap: OpenGL's back buffer into the shared texture (flipped: GL's rows run bottom up), that to the swap
    // chain's back buffer, then Present. Returns false when DXGI is not presenting (the caller swaps with OpenGL).
    bool present()
    {
        if (!s.active)
            return false;
        const auto start = std::chrono::steady_clock::now();
        int width = 0, height = 0;
        if (!clientSize(width, height) || width <= 0 || height <= 0)
            return true; // minimised: nothing to show
        if ((width != s.width || height != s.height) && !resize(width, height))
            return false;

        if (!s.dxLockObjects(s.interopDevice, 1, &s.interopObject))
        {
            fail("wglDXLockObjectsNV failed", static_cast<long>(GetLastError()));
            return false;
        }
        GLint readBinding = 0, drawBinding = 0, readBuffer = 0;
        glGetIntegerv(kReadFramebufferBinding, &readBinding);
        glGetIntegerv(kDrawFramebufferBinding, &drawBinding);
        const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST), srgb = glIsEnabled(kFramebufferSrgb),
                        discard = glIsEnabled(kRasterizerDiscard);
        if (scissor)
            glDisable(GL_SCISSOR_TEST);
        if (srgb)
            glDisable(kFramebufferSrgb);
        if (discard)
            glDisable(kRasterizerDiscard);
        s.bindFramebuffer(kReadFramebuffer, 0u);
        glGetIntegerv(GL_READ_BUFFER, &readBuffer);
        glReadBuffer(GL_BACK);
        s.bindFramebuffer(kDrawFramebuffer, s.framebuffer);
        s.blitFramebuffer(0, 0, width, height, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        s.bindFramebuffer(kReadFramebuffer, static_cast<GLuint>(readBinding));
        if (readBinding == 0)
            glReadBuffer(static_cast<GLenum>(readBuffer));
        s.bindFramebuffer(kDrawFramebuffer, static_cast<GLuint>(drawBinding));
        if (scissor)
            glEnable(GL_SCISSOR_TEST);
        if (srgb)
            glEnable(kFramebufferSrgb);
        if (discard)
            glEnable(kRasterizerDiscard);
        s.dxUnlockObjects(s.interopDevice, 1, &s.interopObject);

        ID3D11Texture2D *back = nullptr;
        HRESULT hr = s.swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void **>(&back));
        if (FAILED(hr))
        {
            fail("GetBuffer failed", hr);
            return false;
        }
        s.context->CopyResource(back, s.shared);
        back->Release();
        if (s.captureWanted.exchange(false, std::memory_order_acq_rel))
            readBack();

        // The modes: V-Sync on: Present(1, 0). Off: Present(0, ALLOW_TEARING) (tears only when the window has the
        // screen to itself; composed, the desktop shows the newest picture at its refresh). Variable refresh with
        // V-Sync off or adaptive: Present(0, ALLOW_TEARING), the game's cap (3 below the screen's rate) keeping it in
        // the range; with V-Sync on, Present(1, 0) (never tears). Adaptive without variable refresh: Present(1, 0)
        // when the picture is on time, Present(0, ALLOW_TEARING) when more than a refresh has passed since the last
        // present (the swap_control_tear behaviour: a late picture tears instead of waiting for the next refresh).
        UINT sync = 0u, flags = 0u;
        if (s.interval > 0)
            sync = 1u;
        else if (s.interval < 0 && !s.vrr)
        {
            const double period = 1.0 / static_cast<double>(s.monitorHz > 0 ? s.monitorHz : 60);
            const double since = std::chrono::duration<double>(start - s.lastPresent).count();
            sync = since > period * 1.05 ? 0u : 1u;
        }
        if (sync == 0u && s.tearing)
            flags = DXGI_PRESENT_ALLOW_TEARING;
        hr = s.swapChain->Present(sync, flags);
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG)
        {
            const HRESULT reason = s.device->GetDeviceRemovedReason();
            fail("device lost", reason != S_OK ? reason : hr);
            return false;
        }
        if (FAILED(hr))
        {
            fail("Present failed", hr);
            return false;
        }
        const auto end = std::chrono::steady_clock::now();
        s.lastPresent = end;
        const double ms = std::chrono::duration<double, std::milli>(end - start).count();
        std::lock_guard<std::mutex> lock(s.statsMutex);
        ++s.presents;
        ++s.timedPresents;
        s.presentMsSum += ms;
        s.presentMsMax = std::max(s.presentMsMax, ms);
        return true;
    }
}

// raylib's EndDrawing -> SwapScreenBuffer -> glfwSwapBuffers, redirected here by -Wl,--wrap=glfwSwapBuffers.
extern "C" void __real_glfwSwapBuffers(void *window);
extern "C" void __wrap_glfwSwapBuffers(void *window)
{
    if (!present())
        __real_glfwSwapBuffers(window);
}

namespace ps2_dxgi_present
{
    bool initialize()
    {
        if (s.active || s.failed)
            return s.active;
        const auto fallback = [](const std::string &why)
        {
            std::fprintf(stderr, "[present] OpenGL SwapBuffers (DXGI flip model not used: %s)\n", why.c_str());
            teardown();
            s.failed = true;
            return false;
        };
        if (const char *v = std::getenv("PS2X_PRESENT_DXGI"); v && *v == '0')
            return fallback("PS2X_PRESENT_DXGI=0");
        const HDC dc = wglGetCurrentDC();
        if (!dc || !wglGetCurrentContext())
            return fallback("no current GL context");
        s.window = WindowFromDC(dc);
        if (!s.window)
            return fallback("no window");

        const auto getExtensions = reinterpret_cast<GetExtensionsString>(glProc("wglGetExtensionsStringARB"));
        if (!getExtensions || !hasWord(getExtensions(dc), "WGL_NV_DX_interop2"))
            return fallback("the GL driver has no WGL_NV_DX_interop2");
        s.genFramebuffers = reinterpret_cast<GenFramebuffers>(glProc("glGenFramebuffers"));
        s.deleteFramebuffers = reinterpret_cast<DeleteFramebuffers>(glProc("glDeleteFramebuffers"));
        s.bindFramebuffer = reinterpret_cast<BindFramebuffer>(glProc("glBindFramebuffer"));
        s.framebufferTexture2D = reinterpret_cast<FramebufferTexture2D>(glProc("glFramebufferTexture2D"));
        s.checkFramebufferStatus = reinterpret_cast<CheckFramebufferStatus>(glProc("glCheckFramebufferStatus"));
        s.blitFramebuffer = reinterpret_cast<BlitFramebuffer>(glProc("glBlitFramebuffer"));
        s.dxOpenDevice = reinterpret_cast<DXOpenDevice>(glProc("wglDXOpenDeviceNV"));
        s.dxCloseDevice = reinterpret_cast<DXCloseDevice>(glProc("wglDXCloseDeviceNV"));
        s.dxRegisterObject = reinterpret_cast<DXRegisterObject>(glProc("wglDXRegisterObjectNV"));
        s.dxUnregisterObject = reinterpret_cast<DXUnregisterObject>(glProc("wglDXUnregisterObjectNV"));
        s.dxLockObjects = reinterpret_cast<DXLockObjects>(glProc("wglDXLockObjectsNV"));
        s.dxUnlockObjects = reinterpret_cast<DXLockObjects>(glProc("wglDXUnlockObjectsNV"));
        if (!s.genFramebuffers || !s.deleteFramebuffers || !s.bindFramebuffer || !s.framebufferTexture2D || !s.checkFramebufferStatus ||
            !s.blitFramebuffer || !s.dxOpenDevice || !s.dxCloseDevice || !s.dxRegisterObject || !s.dxUnregisterObject ||
            !s.dxLockObjects || !s.dxUnlockObjects)
            return fallback("missing GL or WGL functions");

        std::string adapterHow = "the default adapter";
        IDXGIAdapter1 *adapter = pickAdapter(adapterHow);
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        HRESULT hr = D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                       D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 4, D3D11_SDK_VERSION, &s.device, nullptr, &s.context);
        if (hr == E_INVALIDARG) // no 11_1 runtime
            hr = D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels + 1, 3, D3D11_SDK_VERSION, &s.device, nullptr, &s.context);
        std::wstring adapterName;
        if (adapter)
        {
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc)))
                adapterName = desc.Description;
            adapter->Release();
        }
        if (FAILED(hr))
        {
            char text[64];
            std::snprintf(text, sizeof text, "D3D11CreateDevice failed (0x%08lx)", static_cast<unsigned long>(hr));
            return fallback(text);
        }

        // The factory that made the device, for the swap chain.
        IDXGIDevice1 *dxgiDevice = nullptr;
        IDXGIAdapter *deviceAdapter = nullptr;
        IDXGIFactory2 *factory = nullptr;
        if (FAILED(s.device->QueryInterface(__uuidof(IDXGIDevice1), reinterpret_cast<void **>(&dxgiDevice))) ||
            FAILED(dxgiDevice->GetAdapter(&deviceAdapter)) ||
            FAILED(deviceAdapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void **>(&factory))))
        {
            release(dxgiDevice);
            release(deviceAdapter);
            return fallback("no DXGI 1.2 factory");
        }
        if (adapterName.empty())
        {
            DXGI_ADAPTER_DESC desc{};
            if (SUCCEEDED(deviceAdapter->GetDesc(&desc)))
                adapterName = desc.Description;
        }
        dxgiDevice->SetMaximumFrameLatency(2);
        release(dxgiDevice);
        release(deviceAdapter);
        {
            IDXGIFactory5 *factory5 = nullptr;
            BOOL allow = FALSE;
            if (SUCCEEDED(factory->QueryInterface(__uuidof(IDXGIFactory5), reinterpret_cast<void **>(&factory5))))
            {
                if (FAILED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof(allow))))
                    allow = FALSE;
                factory5->Release();
            }
            s.tearing = allow == TRUE;
        }
        s.flags = s.tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
        if (!clientSize(s.width, s.height))
        {
            factory->Release();
            return fallback("GetClientRect failed");
        }
        s.width = std::max(s.width, 1);
        s.height = std::max(s.height, 1);
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = static_cast<UINT>(s.width);
        desc.Height = static_cast<UINT>(s.height);
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 3;
        desc.Scaling = DXGI_SCALING_NONE;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        desc.Flags = s.flags;
        hr = factory->CreateSwapChainForHwnd(s.device, s.window, &desc, nullptr, nullptr, &s.swapChain);
        if (FAILED(hr))
        {
            desc.Scaling = DXGI_SCALING_STRETCH; // NONE needs Windows 8+; some drivers refuse it
            hr = factory->CreateSwapChainForHwnd(s.device, s.window, &desc, nullptr, nullptr, &s.swapChain);
        }
        if (SUCCEEDED(hr))
            factory->MakeWindowAssociation(s.window, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
        factory->Release();
        if (FAILED(hr))
        {
            char text[96];
            std::snprintf(text, sizeof text, "CreateSwapChainForHwnd failed (0x%08lx; the driver may present this window itself)",
                          static_cast<unsigned long>(hr));
            return fallback(text);
        }
        s.interopDevice = s.dxOpenDevice(s.device);
        if (!s.interopDevice)
        {
            char text[64];
            std::snprintf(text, sizeof text, "wglDXOpenDeviceNV failed (%lu)", GetLastError());
            return fallback(text);
        }
        s.genFramebuffers(1, &s.framebuffer);
        std::string error;
        if (!createTarget(error))
            return fallback(error);
        s.active = true;
        s.lastPresent = std::chrono::steady_clock::now();
        char name[128] = {};
        WideCharToMultiByte(CP_UTF8, 0, adapterName.c_str(), -1, name, sizeof name - 1, nullptr, nullptr);
        std::fprintf(stderr, "[present] DXGI flip model (flip discard, 3 buffers, tearing %s) on %s (%s), %dx%d, "
                             "OpenGL picture shared through WGL_NV_DX_interop2\n",
                     s.tearing ? "allowed" : "not supported", name, adapterHow.c_str(), s.width, s.height);
        return true;
    }

    bool active() { return s.active; }

    void setMode(int interval, bool vrr, int monitorHz)
    {
        s.interval = interval;
        s.vrr = vrr;
        if (monitorHz > 0)
            s.monitorHz = monitorHz;
    }

    void shutdown()
    {
        if (s.active)
            teardown();
    }

    Stats takeStats()
    {
        Stats out;
        out.active = s.active;
        out.tearing = s.tearing;
        {
            std::lock_guard<std::mutex> lock(s.statsMutex);
            out.presents = s.presents;
            out.timedPresents = s.timedPresents;
            out.presentMsMax = s.presentMsMax;
            out.presentMsSum = s.presentMsSum;
            s.timedPresents = 0u;
            s.presentMsMax = s.presentMsSum = 0.0;
        }
        if (!s.active || !s.swapChain)
            return out;
        DXGI_FRAME_STATISTICS stats{};
        if (SUCCEEDED(s.swapChain->GetFrameStatistics(&stats)))
        {
            out.statsValid = true;
            out.shown = stats.PresentCount;
            out.syncRefresh = stats.SyncRefreshCount;
            out.presentRefresh = stats.PresentRefreshCount;
        }
        IDXGISwapChainMedia *media = nullptr;
        if (SUCCEEDED(s.swapChain->QueryInterface(__uuidof(IDXGISwapChainMedia), reinterpret_cast<void **>(&media))))
        {
            DXGI_FRAME_STATISTICS_MEDIA mediaStats{};
            if (SUCCEEDED(media->GetFrameStatisticsMedia(&mediaStats)))
                out.composition = static_cast<int>(mediaStats.CompositionMode);
            media->Release();
        }
        return out;
    }

    void requestCapture()
    {
        if (s.active)
            s.captureWanted.store(true, std::memory_order_release);
    }

    bool takeCapture(std::vector<uint8_t> &rgba, int &width, int &height)
    {
        if (!s.captured)
            return false;
        s.captured = false;
        rgba.swap(s.capture);
        width = s.captureWidth;
        height = s.captureHeight;
        return true;
    }
}
