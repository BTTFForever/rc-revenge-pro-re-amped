#pragma once

#include "ps2x/iop/iop_host.h"
#include "ps2x/iop/iop_types.h"
#include "ps2x/state_io.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ps2x::iop
{
    class IopSubsystem
    {
    public:
        explicit IopSubsystem(IopHost &host);
        ~IopSubsystem();

        IopSubsystem(const IopSubsystem &) = delete;
        IopSubsystem &operator=(const IopSubsystem &) = delete;
        IopSubsystem(IopSubsystem &&) noexcept;
        IopSubsystem &operator=(IopSubsystem &&) noexcept;

        void reset();

        [[nodiscard]] ModuleLoadResult loadModule(std::string_view path, const void *arguments = nullptr, uint32_t argumentSize = 0);
        // RC: modules answered as loaded (an HLE id from IopModuleManager) without running them on the interpreter
        // (PADS_CARD_DESIGN batch PC2): leaf keys as ps2PathLeafKey gives them ("sio2man", "padman", ...). Kept
        // across reset(); empty (the default) loads every module as before.
        void setHostModules(std::vector<std::string> keys);
        // RC: the host IOP mode (PADS_CARD_DESIGN batch I1, RC_IOP=host): the IOP emulator (R3000 interpreter, SIO2,
        // SPU2, CDVD, module loader) is not reset, booted or run. IOP RAM is a plain 2 MB block with the same allocator
        // (same addresses), SIF transfers and RPCs go to the HLE services (the native sound host answers its own SIDs
        // before this), every module load gets an HLE id, runEeCycles does nothing, and an RPC bind or call to a SID
        // nothing serves fails loudly (unknownRpcSid). Kept across reset(); set it before the game starts.
        void setHostMode(bool host);
        [[nodiscard]] bool hostMode() const noexcept;
        // RC: false when the library was built without the emulator (CMake PS2X_IOP_EMULATOR=OFF): the subsystem is
        // then in host mode from construction, and setHostMode(false) is refused with a log line.
        [[nodiscard]] static bool emulatorAvailable() noexcept;
        // RC: host mode only: logs (once per SID) that nothing serves this SID. Returns true in host mode.
        bool reportUnknownRpcSid(uint32_t sid, std::string_view call);
        [[nodiscard]] ModuleLoadResult loadModuleBuffer(uint32_t guestAddress, const void *arguments = nullptr, uint32_t argumentSize = 0);
        [[nodiscard]] bool stopModule(int32_t moduleId, int32_t *result = nullptr);
        void runEeCycles(uint64_t eeCycles) noexcept;

        [[nodiscard]] RpcAbi selectRpcAbi(const RpcAbiRequest &request) const;
        [[nodiscard]] bool canBindRpc(uint32_t sid) const noexcept;
        [[nodiscard]] RpcResult handleRpc(const RpcRequest &request);
        void onSifTransfer(const SifTransfer &transfer);

        // Physical IOP RAM access shared by the emulator, SIF DMA, and HLE services. Addresses are IOP addresses.
        [[nodiscard]] uint32_t allocateMemory(uint32_t size, uint32_t alignment = 16u);
        [[nodiscard]] bool freeMemory(uint32_t address);
        [[nodiscard]] bool readMemory(uint32_t address, void *destination, size_t size) const;
        [[nodiscard]] bool writeMemory(uint32_t address, const void *source, size_t size);
        [[nodiscard]] bool zeroMemory(uint32_t address, size_t size);
        [[nodiscard]] bool isMemoryRange(uint32_t address, size_t size) const;

        [[nodiscard]] DebugSnapshot debugSnapshot() const;
        // RC: the exit report (PADS_CARD_DESIGN batch PC1): the interpreter's instructions per field, SIO2 counters,
        // modules and threads (and with RC_IOP_PROFILE=1 each module's share and the host time). fields: the video
        // fields the run lasted.
        [[nodiscard]] std::vector<std::string> statsReport(uint64_t fields) const;

        void saveState(ps2x::state::Writer &out);
        void loadState(ps2x::state::Reader &in);

    private:
        class Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
