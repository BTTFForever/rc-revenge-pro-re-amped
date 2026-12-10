// (Vulkan R2) See gs_off.h.
#include "gs_off.h"

#include "ps2_host_platform.h"
#include "runtime/gs/gs_backend.h"
#include "runtime/gs/gs_backend_state.h"
#include "runtime/gs/gs_threaded_backend.h"
#include "runtime/gs/gs_track_batch.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string_view>

namespace
{
    std::atomic<bool> g_off{false};
    std::atomic<bool> g_revert{false};

    // Drops everything, or (after revert) hands everything to the default backend made then.
    // (Save states on the OpenGL fall-back, 2026-12-10) After a fall-back to OpenGL this wrapper stays the GS's
    // backend, so what the runtime finds by dynamic_cast must be forwarded too: the save state's backend part
    // (ps2_save_state.cpp, GSBackendStateAccess; the recording backend's the same) goes to the real backend. With the
    // emulated GS off there is none to save: ExportState says so (false) and ImportState keeps nothing, as the
    // default backend does when its rasteriser has no such state (GSHwBackend).
    class GsOffBackend final : public GSRasterBackend, public GSBackendStateAccess
    {
        uint8_t *m_vram = nullptr;
        uint32_t m_vramSize = 0u;
        mutable std::mutex m_makeMutex;
        mutable std::unique_ptr<GSRasterBackend> m_owned;
        mutable std::atomic<GSRasterBackend *> m_real{nullptr};
        bool m_warnedLocalToHost = false;

        GSRasterBackend *real() const
        {
            if (GSRasterBackend *r = m_real.load(std::memory_order_acquire))
                return r;
            if (!g_revert.load(std::memory_order_acquire))
                return nullptr;
            std::lock_guard<std::mutex> lock(m_makeMutex);
            if (GSRasterBackend *r = m_real.load(std::memory_order_acquire))
                return r;
            GSThreadedBackend::s_backendFactory = nullptr;
            m_owned = GSThreadedBackend::MakeDefault();
            if (m_vram)
                m_owned->Initialize(m_vram, m_vramSize);
            std::fprintf(stderr, "[gs-off] the emulated GS is on again (the default backend)\n");
            m_real.store(m_owned.get(), std::memory_order_release);
            g_off.store(false, std::memory_order_release);
            return m_owned.get();
        }

    public:
        void Initialize(uint8_t *vram, uint32_t vramSize) override
        {
            GSRasterBackend *const before = m_real.load(std::memory_order_acquire);
            m_vram = vram;
            m_vramSize = vramSize;
            if (GSRasterBackend *r = real(); r && before) // one made just now was initialised as it was made
                r->Initialize(vram, vramSize);
        }
        void Reset() override
        {
            if (GSRasterBackend *r = real())
                r->Reset();
        }
        void Submit(const GSPrimitiveBatch &batch) override
        {
            if (GSRasterBackend *r = real())
                r->Submit(batch);
            else
                gsFreeTrackBatch(batch); // the track shader's batch (RC_TRACK_SHADER=1) is the consumer's to free
        }
        void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override
        {
            if (GSRasterBackend *r = real())
                r->LoadClut(tex0, texclut);
        }
        void BeginTransfer(const GSTransferCommand &command) override
        {
            if (GSRasterBackend *r = real())
                r->BeginTransfer(command);
            else if (command.direction == 1u && !m_warnedLocalToHost)
            {
                m_warnedLocalToHost = true;
                std::fprintf(stderr, "[gs-off] a local-to-host transfer was started: the emulated GS is off, its data would be "
                                     "zeros (RC_VK_GS=on keeps the emulated GS)\n");
            }
        }
        void UploadImage(const uint8_t *data, uint32_t sizeBytes) override
        {
            if (GSRasterBackend *r = real())
                r->UploadImage(data, sizeBytes);
        }
        void Flush() override
        {
            if (GSRasterBackend *r = real())
                r->Flush();
        }
        void TextureFlush() override
        {
            if (GSRasterBackend *r = real())
                r->TextureFlush();
        }
        void Sync(GSSyncReason reason) override
        {
            if (GSRasterBackend *r = real())
                r->Sync(reason);
        }
        PresentationFrame Present(const GSPresentationRequest &request) override
        {
            if (GSRasterBackend *r = real())
                return r->Present(request);
            return {};
        }
        bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override
        {
            GSRasterBackend *r = real();
            return r && r->ClearFramebuffer(context, rgba);
        }
        uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override
        {
            GSRasterBackend *r = real();
            return r ? r->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
        }
        uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override
        {
            GSRasterBackend *r = real();
            return r ? r->ReadVram(psm, base, bw, x, y) : 0u;
        }
        void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override
        {
            if (GSRasterBackend *r = real())
                r->WriteVram(psm, base, bw, x, y, value);
        }
        void SnapshotVram(std::vector<uint8_t> &out) const override
        {
            if (GSRasterBackend *r = real())
                r->SnapshotVram(out);
            else if (m_vram) // GS local memory as the runtime allocated it: nothing was written
                out.assign(m_vram, m_vram + m_vramSize);
            else
                out.clear();
        }
        GSTransferSnapshot GetTransferSnapshot() const override
        {
            GSRasterBackend *r = real();
            return r ? r->GetTransferSnapshot() : GSTransferSnapshot{};
        }
        bool ExportState(GSBackendState &out) override
        {
            auto *access = dynamic_cast<GSBackendStateAccess *>(real());
            return access && access->ExportState(out);
        }
        bool ImportState(const GSBackendState &state) override
        {
            auto *access = dynamic_cast<GSBackendStateAccess *>(real());
            return access && access->ImportState(state);
        }
    };

    // VU1 programs are not run either, unless RC_VK_VU1=on: with no GS backend their PATH1 packets feed nothing, the
    // frame reader computes the same vertices from the kicks itself, and the game never reads VU1 memory or a
    // register a program sets (NOTES.md "Vulkan R2"). Kept when the VU1 timing model is on (PS2X_VU1_TIMING unset or
    // above 0: the EE then waits by the cycles the programs took).
    void installVu1()
    {
        const char *keep = std::getenv("RC_VK_VU1");
        const char *timing = std::getenv("PS2X_VU1_TIMING");
        const char *why = nullptr;
        if (keep && std::string_view(keep) == "on")
            why = "RC_VK_VU1=on";
        else if (!timing || !*timing || std::atof(timing) > 0.0)
            why = "the VU1 timing model is on (PS2X_VU1_TIMING)";
        if (why)
        {
            std::fprintf(stderr, "[gs-off] VU1 programs still run (%s)\n", why);
            return;
        }
        ps2_host_platform::g_vu1ProgramsOff.store(true, std::memory_order_release);
        std::fprintf(stderr, "[gs-off] VU1 programs are not run (VIF1 is still interpreted: registers, unpacks, PATH2); "
                             "RC_VK_VU1=on runs them\n");
    }

    bool set(const char *name)
    {
        const char *v = std::getenv(name);
        return v && *v;
    }
}

namespace rc::gsoff
{
    bool installFromEnvironment()
    {
        const char *keep = std::getenv("RC_VK_GS");
        const char *why = nullptr;
        if (keep && std::string_view(keep) == "on")
            why = "RC_VK_GS=on";
        else if (keep && *keep && std::string_view(keep) != "off")
        {
            std::fprintf(stderr, "[gs-off] RC_VK_GS=%s is not on or off; using off\n", keep);
        }
        // RC_VK_GS=off says so whatever else is set (a record then holds no reference pictures and empty GS memory).
        const bool forced = keep && std::string_view(keep) == "off";
        if (!why && !forced && set("RC_FRAME_RECORD"))
            why = "RC_FRAME_RECORD is set; RC_VK_GS=off turns it off all the same";
        if (const char *v = std::getenv("RC_VK_GS_PICTURE"); !why && !forced && v && std::string_view(v) == "always")
            why = "RC_VK_GS_PICTURE=always";
        if (const char *v = std::getenv("PS2X_GS_VK"); !why && v && *v == '1')
            why = "PS2X_GS_VK=1";
        if (!why && GSThreadedBackend::s_backendFactory)
            why = "another GS backend is installed";
        if (why)
        {
            std::fprintf(stderr, "[gs-off] the emulated GS stays on beside the native renderer (%s)\n", why);
            return false;
        }
        GSThreadedBackend::s_backendFactory = []() -> std::unique_ptr<GSRasterBackend> { return std::make_unique<GsOffBackend>(); };
        g_off.store(true, std::memory_order_release);
        std::fprintf(stderr, "[gs-off] the emulated GS draws nothing (no GS thread, no GL context): the native renderer has the "
                             "picture; RC_VK_GS=on keeps the emulated GS (F7)\n");
        installVu1();
        return true;
    }

    bool active() { return g_off.load(std::memory_order_acquire) && !g_revert.load(std::memory_order_acquire); }

    void revert()
    {
        if (!g_off.load(std::memory_order_acquire))
            return;
        ps2_host_platform::g_vu1ProgramsOff.store(false, std::memory_order_release);
        g_revert.store(true, std::memory_order_release);
    }
}
