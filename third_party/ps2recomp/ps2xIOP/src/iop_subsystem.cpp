#include "ps2x/iop/iop_subsystem.h"

#include "iop_service.h"
#include "iop_module_manager.h"
#ifndef PS2X_IOP_EMULATOR
#define PS2X_IOP_EMULATOR 1
#endif
#if PS2X_IOP_EMULATOR
#include "emulator/iop_emulator.h"
#endif
#include "emulator/core/iop_memory.h"
#include "module_factories.h"
#include "ps2x/iop/ps2_path.h"

#include <cstdint>
#include <cstdio>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ps2x::iop
{
#if !PS2X_IOP_EMULATOR
    namespace detail
    {
        // RC: the build without the IOP emulator (PS2X_IOP_EMULATOR=0). The subsystem stays in host mode, so none of
        // these is reached; each answers as an emulator with nothing loaded would.
        class IopEmulator
        {
        public:
            explicit IopEmulator(IopHost &) {}
            void reset() {}
            ModuleLoadResult loadModule(std::string_view, const void *, uint32_t) { return {true, -1, -1}; }
            ModuleLoadResult loadModuleBuffer(uint32_t, const void *, uint32_t) { return {true, -1, -1}; }
            bool stopModule(int32_t, int32_t *) { return false; }
            void runEeCycles(uint64_t) noexcept {}
            uint64_t eeCyclesUntilBatch() const noexcept { return UINT64_MAX; }
            RpcResult handleRpc(const RpcRequest &) { return {}; }
            bool hasRpcServer(uint32_t) const noexcept { return false; }
            void onSifTransfer(const SifTransfer &) {}
            uint32_t allocateMemory(uint32_t, uint32_t) { return 0u; }
            bool freeMemory(uint32_t) { return false; }
            bool readMemory(uint32_t, void *, size_t) const { return false; }
            bool writeMemory(uint32_t, const void *, size_t) { return false; }
            bool zeroMemory(uint32_t, size_t) { return false; }
            bool isMemoryRange(uint32_t, size_t) const { return false; }
            uint64_t cycles() const noexcept { return 0u; }
            uint64_t instructions() const noexcept { return 0u; }
            uint32_t loadedModuleCount() const noexcept { return 0u; }
            uint32_t threadCount() const noexcept { return 0u; }
            std::vector<std::string> describeThreads() const { return {}; }
            uint32_t rpcServerCount() const noexcept { return 0u; }
            std::vector<std::string> statsReport(uint64_t) const { return {}; }
            void saveState(ps2x::state::Writer &) {}
            void loadState(ps2x::state::Reader &) {}
        };
    }
#endif

    class IopSubsystem::Impl
    {
    public:
        explicit Impl(IopHost &hostRef)
            : host(hostRef),
              emulator(hostRef)
        {
            coreServices.emplace_back(detail::createMcservService(host));
            coreServices.emplace_back(detail::createDbcmanService(host));
            coreServices.emplace_back(detail::createLibSdService(host));
            refreshServiceModuleKeys();
            rebuildRoutes();
            if (!IopSubsystem::emulatorAvailable())
            {
                hostMode = true; // RC: no emulator in this build: host mode from the start
                hostMemory.reset();
            }
        }

        bool serviceActive(const detail::IopService &service) const
        {
            return moduleManager.isLoaded(service.moduleAliases());
        }

        void refreshServiceModuleKeys()
        {
            std::vector<std::string> keys;
            for (const auto &service : coreServices)
            {
                for (std::string_view alias : service->moduleAliases())
                    keys.emplace_back(alias);
            }
            moduleManager.setServiceModuleKeys(std::move(keys));
        }

        void rebuildRoutes()
        {
            routes.clear();
            lastError.clear();
            for (const auto &service : coreServices)
            {
                if (!serviceActive(*service))
                    continue;
                for (const uint32_t sid : service->sids())
                {
                    if (!routes.emplace(sid, service.get()).second)
                    {
                        std::ostringstream out;
                        out << "duplicate IOP SID 0x" << std::hex << sid << " in core services";
                        lastError = out.str();
                        routes.clear();
                        return;
                    }
                }
            }
        }

        void recordLoadOutcome(std::string_view path, bool hle)
        {
            constexpr size_t maxOutcomes = 32u;
            if (loadOutcomes.size() >= maxOutcomes || !loggedLoadPaths.emplace(path).second)
                return;
            std::string message = hle ? "[IOP:HLE] fallback module='" : "[IOP:load-failed] module='";
            message.append(path);
            message += hle ? "' physical IRX unavailable; using registered HLE provider"
                           : "' no HLE provider accepted the module; physical IRX was not loaded";
            loadOutcomes.push_back(message);
            host.log(hle ? LogLevel::Info : LogLevel::Warning, message);
        }

        void flushEeCycles() noexcept
        {
            if (hostMode)
                return; // RC: host IOP mode: nothing to run
            if (pendingEeCycles != 0u)
            {
                const uint64_t cycles = pendingEeCycles;
                pendingEeCycles = 0u;
                emulator.runEeCycles(cycles);
            }
            eeCycleBudget = emulator.eeCyclesUntilBatch();
        }

        IopHost &host;
        uint64_t pendingEeCycles = 0u;
        uint64_t eeCycleBudget = 0u;
        detail::ServiceList coreServices;
        std::unordered_map<uint32_t, detail::IopService *> routes;
        std::vector<std::string> loadOutcomes;
        std::unordered_set<std::string> loggedLoadPaths;
        std::string lastError;
        detail::IopModuleManager moduleManager;
        detail::IopEmulator emulator;
        std::unordered_set<std::string> hostModules; // RC: setHostModules (batch PC2)
        // RC: the host IOP mode (batch I1): IOP RAM and its allocator without the emulator, and its counters.
        bool hostMode = false;
        detail::IopMemory hostMemory;
        uint64_t hostRpcCalls = 0u;
        uint64_t hostSifTransfers = 0u;
        uint64_t hostModuleLoads = 0u;
        std::unordered_set<uint32_t> unknownSids;

        static bool iopRamRange(uint32_t address, size_t size) noexcept
        {
            // As IopEmulator::isMemoryRange: KUSEG, KSEG0 and KSEG1 views of the 2 MB of RAM.
            const bool physicalSegment = address < detail::IopMemory::RamSize;
            const bool cachedSegment = address >= 0x80000000u && address < 0x80200000u;
            const bool uncachedSegment = address >= 0xA0000000u && address < 0xA0200000u;
            if (!physicalSegment && !cachedSegment && !uncachedSegment)
                return false;
            const uint32_t physical = detail::IopMemory::physicalAddress(address);
            return physical <= detail::IopMemory::RamSize && size <= detail::IopMemory::RamSize - physical;
        }
    };

    IopSubsystem::IopSubsystem(IopHost &host)
        : m_impl(std::make_unique<Impl>(host))
    {
    }

    IopSubsystem::~IopSubsystem() = default;
    IopSubsystem::IopSubsystem(IopSubsystem &&) noexcept = default;
    IopSubsystem &IopSubsystem::operator=(IopSubsystem &&) noexcept = default;

    void IopSubsystem::reset()
    {
        m_impl->pendingEeCycles = 0u;
        m_impl->eeCycleBudget = 0u;
        m_impl->moduleManager.reset();
        m_impl->loadOutcomes.clear();
        m_impl->loggedLoadPaths.clear();
        for (auto &service : m_impl->coreServices)
        {
            if (service)
            {
                service->reset();
            }
        }
        if (m_impl->hostMode)
        {
            // RC: host IOP mode: a cleared RAM block and allocator (the addresses the emulator's reset gives); the
            // emulator itself is not reset. resetAudio as the emulator's reset does (the emulated SPU2's PCM queue).
            m_impl->hostMemory.reset();
            m_impl->host.resetAudio();
        }
        else
            m_impl->emulator.reset();
        m_impl->refreshServiceModuleKeys();
        m_impl->rebuildRoutes();
    }

    ModuleLoadResult IopSubsystem::loadModule(std::string_view path, const void *arguments, uint32_t argumentSize)
    {
        m_impl->flushEeCycles();
        const ParsedPs2Path parsed = parsePs2Path(path);
        if (!parsed)
            return {true, -1, -1};

        // RC: a host module (setHostModules) never reaches the interpreter: the HLE id below.
        // RC: in the host IOP mode every module is a host module (batch I1).
        const bool hostModule = m_impl->hostMode || m_impl->hostModules.contains(ps2PathLeafKey(parsed));
        if (parsed.device != Ps2PathDevice::Rom0 && !hostModule)
        {
            ModuleLoadResult physical = m_impl->emulator.loadModule(path, arguments, argumentSize);
            if (physical.moduleId > 0)
            {
                m_impl->moduleManager.observePhysicalLoad(physical.moduleId, path);
                m_impl->rebuildRoutes();
                return physical;
            }
        }

        ModuleLoadResult hle = m_impl->moduleManager.loadHle(path);
        if (m_impl->hostMode)
            ++m_impl->hostModuleLoads;
        if (hle.moduleId > 0)
        {
            m_impl->rebuildRoutes();
            // RC: host mode looks for no module file, so there is no fallback to report.
            if (parsed.device != Ps2PathDevice::Rom0 && !m_impl->hostMode)
                m_impl->recordLoadOutcome(path, true);
        }
        else
        {
            m_impl->recordLoadOutcome(path, false);
        }
        return hle;
    }

    void IopSubsystem::setHostModules(std::vector<std::string> keys)
    {
        m_impl->hostModules.clear();
        for (std::string &key : keys)
            m_impl->hostModules.emplace(std::move(key));
    }

    bool IopSubsystem::emulatorAvailable() noexcept
    {
        return PS2X_IOP_EMULATOR != 0;
    }

    void IopSubsystem::setHostMode(bool host)
    {
        if (!host && !emulatorAvailable())
        {
            // RC: built without the IOP emulator: host mode is the only one.
            m_impl->host.log(LogLevel::Warning,
                             "[iop] emulated IOP unavailable (built with PS2X_IOP_EMULATOR=OFF): staying in host mode");
            return;
        }
        if (m_impl->hostMode == host)
            return;
        m_impl->hostMode = host;
        m_impl->pendingEeCycles = 0u;
        m_impl->eeCycleBudget = 0u;
        if (host)
            m_impl->hostMemory.reset();
    }

    bool IopSubsystem::hostMode() const noexcept
    {
        return m_impl->hostMode;
    }

    bool IopSubsystem::reportUnknownRpcSid(uint32_t sid, std::string_view call)
    {
        if (!m_impl->hostMode)
            return false;
        if (m_impl->unknownSids.insert(sid).second)
        {
            char message[256];
            std::snprintf(message, sizeof(message),
                          "[iop] host mode: %.*s to SID 0x%08x failed: no host server for it (a module the host IOP "
                          "mode does not replace; RC_IOP=emu runs the IRX)",
                          static_cast<int>(call.size()), call.data(), sid);
            m_impl->host.log(LogLevel::Error, message);
        }
        return true;
    }

    ModuleLoadResult IopSubsystem::loadModuleBuffer(uint32_t guestAddress, const void *arguments, uint32_t argumentSize)
    {
        if (m_impl->hostMode)
        {
            // RC: host IOP mode: an IRX image from EE memory cannot be answered by name; refused loudly.
            char message[160];
            std::snprintf(message, sizeof(message),
                          "[iop] host mode: sceSifLoadModuleBuffer at 0x%08x refused (no emulator; RC_IOP=emu runs it)",
                          guestAddress);
            m_impl->host.log(LogLevel::Error, message);
            return {true, -1, -1};
        }
        m_impl->flushEeCycles();
        return m_impl->emulator.loadModuleBuffer(guestAddress, arguments, argumentSize);
    }

    bool IopSubsystem::stopModule(int32_t moduleId, int32_t *result)
    {
        m_impl->flushEeCycles();
        if (m_impl->moduleManager.stopHle(moduleId, result))
        {
            m_impl->rebuildRoutes();
            return true;
        }
        if (m_impl->hostMode)
            return false; // RC: host IOP mode: nothing runs on an emulator
        if (!m_impl->emulator.stopModule(moduleId, result))
            return false;
        m_impl->moduleManager.observePhysicalStop(moduleId);
        m_impl->rebuildRoutes();
        return true;
    }

    void IopSubsystem::runEeCycles(uint64_t eeCycles) noexcept
    {
        if (m_impl->hostMode)
            return; // RC: host IOP mode: EE cycles are not forwarded (PS2Runtime skips the call as well)
        m_impl->pendingEeCycles += eeCycles;
        if (m_impl->pendingEeCycles >= m_impl->eeCycleBudget)
            m_impl->flushEeCycles();
    }

    RpcAbi IopSubsystem::selectRpcAbi(const RpcAbiRequest &request) const
    {
        for (const auto &service : m_impl->coreServices)
        {
            if (service && m_impl->serviceActive(*service))
            {
                const RpcAbi selected = service->selectRpcAbi(request);
                if (selected != RpcAbi::RuntimeDefault)
                {
                    return selected;
                }
            }
        }
        return RpcAbi::RuntimeDefault;
    }

    bool IopSubsystem::canBindRpc(uint32_t sid) const noexcept
    {
        if (m_impl->routes.find(sid) != m_impl->routes.end())
        {
            return true;
        }
        if (m_impl->hostMode)
            return false;
        return m_impl->emulator.hasRpcServer(sid);
    }

    RpcResult IopSubsystem::handleRpc(const RpcRequest &request)
    {
        m_impl->flushEeCycles();
        const auto route = m_impl->routes.find(request.sid);
        detail::IopService *hle = route != m_impl->routes.end() ? route->second : nullptr;

        if (m_impl->hostMode)
        {
            // RC: host IOP mode: the HLE services only; a SID nothing serves fails loudly (RC_RpcResult::failed).
            ++m_impl->hostRpcCalls;
            if (hle)
                return hle->handleRpc(request);
            reportUnknownRpcSid(request.sid, "sceSifCallRpc");
            RpcResult failed{};
            failed.failed = true;
            failed.serverDispatchPolicy = ServerDispatchPolicy::Suppress;
            return failed;
        }

        RpcResult emulated = m_impl->emulator.handleRpc(request);
        if (emulated.handled || !hle)
        {
            return emulated;
        }
        return hle->handleRpc(request);
    }

    void IopSubsystem::onSifTransfer(const SifTransfer &transfer)
    {
        m_impl->flushEeCycles();
        for (auto &service : m_impl->coreServices)
        {
            if (service && m_impl->serviceActive(*service))
            {
                service->onSifTransfer(transfer);
            }
        }
        if (m_impl->hostMode)
        {
            ++m_impl->hostSifTransfers;
            return; // RC: host IOP mode (the emulator's own handler does nothing with the data either)
        }
        m_impl->emulator.onSifTransfer(transfer);
    }

    uint32_t IopSubsystem::allocateMemory(uint32_t size, uint32_t alignment)
    {
        return m_impl->hostMode ? m_impl->hostMemory.allocate(size, alignment) : m_impl->emulator.allocateMemory(size, alignment);
    }

    bool IopSubsystem::freeMemory(uint32_t address)
    {
        return m_impl->hostMode ? m_impl->hostMemory.freeAllocation(address) : m_impl->emulator.freeMemory(address);
    }

    bool IopSubsystem::readMemory(uint32_t address, void *destination, size_t size) const
    {
        if (m_impl->hostMode)
            return Impl::iopRamRange(address, size) && m_impl->hostMemory.readRam(address, destination, size);
        return m_impl->emulator.readMemory(address, destination, size);
    }

    bool IopSubsystem::writeMemory(uint32_t address, const void *source, size_t size)
    {
        if (m_impl->hostMode)
            return Impl::iopRamRange(address, size) && m_impl->hostMemory.writeRam(address, source, size);
        return m_impl->emulator.writeMemory(address, source, size);
    }

    bool IopSubsystem::zeroMemory(uint32_t address, size_t size)
    {
        if (m_impl->hostMode)
            return Impl::iopRamRange(address, size) && m_impl->hostMemory.zeroRam(address, size);
        return m_impl->emulator.zeroMemory(address, size);
    }

    bool IopSubsystem::isMemoryRange(uint32_t address, size_t size) const
    {
        if (m_impl->hostMode)
            return Impl::iopRamRange(address, size);
        return m_impl->emulator.isMemoryRange(address, size);
    }

    DebugSnapshot IopSubsystem::debugSnapshot() const
    {
        m_impl->flushEeCycles();
        DebugSnapshot snapshot;
        if (m_impl->hostMode)
        {
            // RC: host IOP mode: no emulator to describe.
            snapshot.hostMode = true;
            snapshot.diagnostics = m_impl->loadOutcomes;
            snapshot.diagnostics.push_back("IOP: host mode (RC_IOP=host): no IOP emulator; RC_IOP=emu runs it");
            if (!m_impl->lastError.empty())
                snapshot.diagnostics.push_back(m_impl->lastError);
            for (const auto &service : m_impl->coreServices)
            {
                DebugService row;
                row.name = service->name();
                row.sids.assign(service->sids().begin(), service->sids().end());
                row.active = m_impl->serviceActive(*service);
                service->appendDebugMetrics(row.metrics);
                snapshot.services.push_back(std::move(row));
            }
            return snapshot;
        }
        snapshot.emulatorCycles = m_impl->emulator.cycles();
        snapshot.emulatorInstructions = m_impl->emulator.instructions();
        snapshot.emulatorLoadedModules = m_impl->emulator.loadedModuleCount();
        snapshot.emulatorThreads = m_impl->emulator.threadCount();
        snapshot.emulatorRpcServers = m_impl->emulator.rpcServerCount();
        snapshot.diagnostics = m_impl->loadOutcomes;
        for (std::string &line : m_impl->emulator.describeThreads())
            snapshot.diagnostics.push_back(std::move(line));
        if (!m_impl->lastError.empty())
        {
            snapshot.diagnostics.push_back(m_impl->lastError);
        }

        for (const auto &service : m_impl->coreServices)
        {
            DebugService row;
            row.name = service->name();
            row.sids.assign(service->sids().begin(), service->sids().end());
            row.active = m_impl->serviceActive(*service);
            service->appendDebugMetrics(row.metrics);
            snapshot.services.push_back(std::move(row));
        }
        return snapshot;
    }

    std::vector<std::string> IopSubsystem::statsReport(uint64_t fields) const
    {
        if (m_impl->hostMode)
        {
            // RC: host IOP mode (batch I1): nothing ran on an IOP; what the host answered instead.
            char line[256];
            std::snprintf(line, sizeof(line),
                          "mode=host (no IOP emulator) instructions=0 ee_cycle_forwards=0 fields=%llu host_time_us/field=0",
                          static_cast<unsigned long long>(fields));
            std::vector<std::string> lines{line};
            std::snprintf(line, sizeof(line),
                          "host module_loads=%llu rpc_calls=%llu (HLE services; the native sound's are counted apart) "
                          "sif_transfers=%llu unknown_sids=%zu",
                          static_cast<unsigned long long>(m_impl->hostModuleLoads),
                          static_cast<unsigned long long>(m_impl->hostRpcCalls),
                          static_cast<unsigned long long>(m_impl->hostSifTransfers), m_impl->unknownSids.size());
            lines.emplace_back(line);
            return lines;
        }
        m_impl->flushEeCycles();
        return m_impl->emulator.statsReport(fields);
    }

    void IopSubsystem::saveState(ps2x::state::Writer &out)
    {
        if (m_impl->hostMode)
        {
            // RC: host IOP mode (decision 13): its own block, the module records and the RAM block with its allocator.
            out.section(ps2x::state::fourcc("IOPH"));
            m_impl->moduleManager.serialize(out);
            m_impl->hostMemory.serialize(out);
            return;
        }
        m_impl->flushEeCycles();
        out.section(ps2x::state::fourcc("IOPS"));
        m_impl->moduleManager.serialize(out);
        m_impl->emulator.saveState(out);
    }

    void IopSubsystem::loadState(ps2x::state::Reader &in)
    {
        if (m_impl->hostMode)
        {
            // RC: host IOP mode (decision 13); the save state's version keeps an emu-mode state from reaching this.
            in.section(ps2x::state::fourcc("IOPH"));
            m_impl->moduleManager.serialize(in);
            m_impl->hostMemory.serialize(in);
            m_impl->rebuildRoutes();
            return;
        }
        in.section(ps2x::state::fourcc("IOPS"));
        m_impl->moduleManager.serialize(in);
        m_impl->emulator.loadState(in);
        m_impl->pendingEeCycles = 0u;
        m_impl->eeCycleBudget = 0u;
        m_impl->rebuildRoutes();
    }
}
