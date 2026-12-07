#include "sdrdrv_shadow.h"

#include <cstdio>
#include <cstring>

namespace rc::audio
{
    namespace
    {
        constexpr int kReportedMax = 40; // differences printed in full
        constexpr uint32_t kAttr = 0x19Au;
        constexpr uint32_t kStatus = 0x344u;
        constexpr uint16_t kAttrTransferMask = 0x30u;

        const char *commandName(uint32_t function)
        {
            switch (function & 0xfff0u)
            {
            case SdrdrvHost::kInit: return "Init";
            case SdrdrvHost::kSetParam: return "SetParam";
            case SdrdrvHost::kGetParam: return "GetParam";
            case SdrdrvHost::kSetSwitch: return "SetSwitch";
            case SdrdrvHost::kGetSwitch: return "GetSwitch";
            case SdrdrvHost::kSetAddr: return "SetAddr";
            case SdrdrvHost::kGetAddr: return "GetAddr";
            case SdrdrvHost::kSetCoreAttr: return "SetCoreAttr";
            case SdrdrvHost::kProcBatch: return "ProcBatch";
            case SdrdrvHost::kVoiceTrans: return "VoiceTrans";
            case SdrdrvHost::kVoiceTransStatus: return "VoiceTransStatus";
            case SdrdrvHost::kSetEffectAttr: return "SetEffectAttr";
            case SdrdrvHost::kClearEffectWorkArea: return "ClearEffectWorkArea";
            default: return "?";
            }
        }
    }

    SdrdrvShadow::SdrdrvShadow(std::string reportPath) : m_host(*this, *this), m_reportPath(std::move(reportPath))
    {
        std::fprintf(stderr, "[audioshadow] on: every sdrdrv RPC also runs through SdrdrvHost and is compared%s%s\n",
                     m_reportPath.empty() ? "" : "; report in ", m_reportPath.c_str());
    }

    void SdrdrvShadow::rpcCall(uint32_t function, const uint8_t *send, size_t sendBytes)
    {
        m_inCall = true;
        m_function = function;
        m_send.assign(send, send + sendBytes);
        m_irxLog.clear();
    }

    void SdrdrvShadow::spuWrite(uint32_t offset, uint16_t value)
    {
        // The end of a DMA that was not started by an sdrdrv RPC: libsd's interrupt handler for the music driver.
        bool foreign = false;
        if ((offset & ~0x400u) == kAttr)
        {
            const uint32_t core = offset >> 10;
            const uint16_t before = m_registers[(offset & 0x7feu) >> 1];
            if (m_foreignDma[core] && (before & kAttrTransferMask) != 0u && value == (before & ~kAttrTransferMask))
            {
                m_foreignDma[core] = false;
                foreign = m_inCall;
            }
        }
        m_registers[(offset & 0x7feu) >> 1] = value;
        if (m_inCall)
            m_irxLog.push_back({{SpuEvent::Write, offset, value, 0u}, false, foreign});
        else
            ++m_outside;
    }

    void SdrdrvShadow::spuRead(uint32_t offset, uint16_t value)
    {
        m_registers[(offset & 0x7feu) >> 1] = value;
        if (m_inCall)
            m_irxLog.push_back({{SpuEvent::Write, offset, value, 0u}, true, false});
    }

    void SdrdrvShadow::spuDmaStart(uint32_t core)
    {
        if (m_inCall)
            m_irxLog.push_back({{SpuEvent::DmaStart, core, 0u, 0u}, false, false});
        else
            m_foreignDma[core & 1u] = true;
    }

    void SdrdrvShadow::spuDma(uint32_t core, bool toSpu, const uint8_t *bytes, size_t count)
    {
        if (m_inCall && toSpu)
            m_irxLog.push_back({{SpuEvent::Dma, core, static_cast<uint32_t>(count), hashBytes(bytes, count)}, false, false});
    }

    void SdrdrvShadow::spuReset()
    {
        m_registers.fill(0u);
        m_foreignDma = {};
    }

    void SdrdrvShadow::rpcReply(const uint8_t *reply, size_t replyBytes)
    {
        if (!m_inCall)
            return;
        m_inCall = false;
        // The music's DMA interrupt, if one was served in this RPC: the handler's status polls and ATTR read before
        // its write, its ATTR polls after, all on the DMA's core.
        for (size_t i = 0u; i < m_irxLog.size(); ++i)
        {
            if (!m_irxLog[i].foreign || m_irxLog[i].read)
                continue; // the handler's write only: the reads marked below are part of the same interrupt
            ++m_musicInterrupts;
            const uint32_t base = m_irxLog[i].event.a & 0x400u;
            size_t before = i;
            if (before > 0u && m_irxLog[before - 1u].read && m_irxLog[before - 1u].event.a == base + kAttr)
                m_irxLog[--before].foreign = true;
            while (before > 0u && m_irxLog[before - 1u].read && m_irxLog[before - 1u].event.a == base + kStatus)
                m_irxLog[--before].foreign = true;
            for (size_t after = i + 1u; after < m_irxLog.size() && m_irxLog[after].read && m_irxLog[after].event.a == base + kAttr; ++after)
            {
                m_irxLog[after].foreign = true;
                if ((m_irxLog[after].event.b & kAttrTransferMask) == 0u)
                    break;
            }
        }
        m_irxEvents.clear();
        m_irxReads.clear();
        for (const Access &access : m_irxLog)
        {
            if (access.foreign)
                continue;
            if (access.read)
                m_irxReads.emplace_back(static_cast<uint16_t>(access.event.a), static_cast<uint16_t>(access.event.b));
            else
                m_irxEvents.push_back(access.event);
        }
        m_hostEvents.clear();
        m_readCursor = 0u;
        const uint64_t missesBefore = m_readMisses, iopBefore = m_iopDifferences, unsupportedBefore = m_host.unsupported();

        const auto hostReply = m_host.call(m_function, m_send.data(), m_send.size());
        // The DMA's interrupt came inside this RPC on the IOP: the IRX's events go on with the handler's ATTR write.
        for (uint32_t core = 0u; core < 2u; ++core)
            if (m_host.transferPending(core) && m_irxEvents.size() > m_hostEvents.size() &&
                m_irxEvents[m_hostEvents.size()].kind == SpuEvent::Write &&
                m_irxEvents[m_hostEvents.size()].a == core * 0x400u + kAttr)
                m_host.transferInterrupt(core);

        const bool writesSame = firstDifference(m_hostEvents, m_irxEvents) < 0;
        const bool replySame = replyBytes <= hostReply.size() && std::memcmp(hostReply.data(), reply, replyBytes) == 0;
        const bool readsSame = m_readMisses == missesBefore && m_readCursor == m_irxReads.size() &&
                               m_iopDifferences == iopBefore && m_host.unsupported() == unsupportedBefore;
        for (Tally *tally : {&m_tallies[m_function & 0xfff0u], &m_total})
        {
            ++tally->calls;
            tally->same += writesSame && replySame && readsSame ? 1u : 0u;
            tally->writes += writesSame ? 0u : 1u;
            tally->replies += replySame ? 0u : 1u;
            tally->reads += readsSame ? 0u : 1u;
        }
        if ((!writesSame || !replySame || !readsSame) && m_reported < kReportedMax)
        {
            ++m_reported;
            std::fprintf(stderr, "[audioshadow] differs: rpc %llu (frame %u) %04x %s, args", static_cast<unsigned long long>(m_total.calls),
                         m_frame, m_function, commandName(m_function));
            for (size_t i = 4u; i + 4u <= m_send.size() && i < 28u; i += 4u)
            {
                uint32_t word;
                std::memcpy(&word, m_send.data() + i, 4u);
                std::fprintf(stderr, " %x", word);
            }
            std::fprintf(stderr, "\n");
            if (!writesSame)
                std::fprintf(stderr, "[audioshadow]   writes: %s\n", describeDifference(m_hostEvents, m_irxEvents).c_str());
            if (!replySame)
            {
                uint32_t host = 0u, irx = 0u;
                std::memcpy(&host, hostReply.data(), 4u);
                if (replyBytes >= 4u)
                    std::memcpy(&irx, reply, 4u);
                std::fprintf(stderr, "[audioshadow]   reply: host %08x, IRX %08x (%zu bytes)\n", host, irx, replyBytes);
            }
            if (!readsSame)
                std::fprintf(stderr, "[audioshadow]   reads: the host took %zu of the IRX's %zu, %llu not the IRX's next; IOP RAM %llu, "
                                     "unsupported %llu\n",
                             m_readCursor, m_irxReads.size(), static_cast<unsigned long long>(m_readMisses - missesBefore),
                             static_cast<unsigned long long>(m_iopDifferences - iopBefore),
                             static_cast<unsigned long long>(m_host.unsupported() - unsupportedBefore));
        }
    }

    void SdrdrvShadow::write16(uint32_t offset, uint16_t value)
    {
        m_hostEvents.push_back({SpuEvent::Write, offset, value, 0u});
    }

    uint16_t SdrdrvShadow::read16(uint32_t offset)
    {
        if (m_readCursor < m_irxReads.size() && m_irxReads[m_readCursor].first == offset)
            return m_irxReads[m_readCursor++].second;
        ++m_readMisses;
        return m_registers[(offset & 0x7feu) >> 1];
    }

    void SdrdrvShadow::dmaWrite(uint32_t core, const uint8_t *bytes, size_t count)
    {
        m_hostEvents.push_back({SpuEvent::DmaStart, core, 0u, 0u});
        m_hostEvents.push_back({SpuEvent::Dma, core, static_cast<uint32_t>(count), hashBytes(bytes, count)});
    }

    bool SdrdrvShadow::read(uint32_t address, void *destination, size_t bytes)
    {
        return m_readIop && m_readIop(address, destination, bytes);
    }

    // The IRX has already stored its own: compare, never write.
    bool SdrdrvShadow::write(uint32_t address, const void *source, size_t bytes)
    {
        std::vector<uint8_t> now(bytes);
        if (!m_readIop || !m_readIop(address, now.data(), bytes) || std::memcmp(now.data(), source, bytes) != 0)
            ++m_iopDifferences;
        return true;
    }

    void SdrdrvShadow::frame(uint32_t gameFrame)
    {
        m_frame = gameFrame;
        if (gameFrame % 600u != 0u)
            return;
        std::fprintf(stderr, "[audioshadow] frame %u: %llu sdrdrv RPCs, %llu identical, %llu differ (writes %llu, reply %llu, reads %llu)\n",
                     gameFrame, static_cast<unsigned long long>(m_total.calls), static_cast<unsigned long long>(m_total.same),
                     static_cast<unsigned long long>(m_total.calls - m_total.same), static_cast<unsigned long long>(m_total.writes),
                     static_cast<unsigned long long>(m_total.replies), static_cast<unsigned long long>(m_total.reads));
        writeReport();
    }

    void SdrdrvShadow::writeReport() const
    {
        if (m_reportPath.empty())
            return;
        std::FILE *out = std::fopen(m_reportPath.c_str(), "w");
        if (!out)
            return;
        std::fprintf(out, "%-24s %8s %8s %8s %8s %8s\n", "command", "calls", "same", "writes", "reply", "reads");
        for (const auto &[function, tally] : m_tallies)
            std::fprintf(out, "%04x %-19s %8llu %8llu %8llu %8llu %8llu\n", function, commandName(function),
                         static_cast<unsigned long long>(tally.calls), static_cast<unsigned long long>(tally.same),
                         static_cast<unsigned long long>(tally.writes), static_cast<unsigned long long>(tally.replies),
                         static_cast<unsigned long long>(tally.reads));
        std::fprintf(out, "frame %u: %llu sdrdrv RPCs, %llu identical, %llu with other writes, %llu with another reply, %llu with other "
                          "reads; host: %llu unsupported, %llu status timeouts; %llu SPU2 writes between the RPCs; %llu DMA interrupts "
                          "of the music's inside an RPC: %s\n",
                     m_frame, static_cast<unsigned long long>(m_total.calls), static_cast<unsigned long long>(m_total.same),
                     static_cast<unsigned long long>(m_total.writes), static_cast<unsigned long long>(m_total.replies),
                     static_cast<unsigned long long>(m_total.reads), static_cast<unsigned long long>(m_host.unsupported()),
                     static_cast<unsigned long long>(m_host.timeouts()), static_cast<unsigned long long>(m_outside),
                     static_cast<unsigned long long>(m_musicInterrupts),
                     m_total.calls != 0u && m_total.same == m_total.calls ? "PASS" : "FAIL");
        std::fclose(out);
    }
}
