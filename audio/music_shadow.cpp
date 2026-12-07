#include "music_shadow.h"

#include <cstdio>
#include <cstring>

namespace rc::audio
{
    namespace
    {
        constexpr uint32_t kCoreStride = 0x400u;
        constexpr uint32_t kAttr = 0x19Au;
        constexpr uint32_t kKonHigh = 0x1A2u;
        constexpr uint32_t kStatusX = 0x344u;
        constexpr uint16_t kStatusDmaReady = 0x80u;
        constexpr uint16_t kStatusWriteBusy = 0x400u;
        constexpr uint16_t kAttrHostBits = 0x70u; // the transfer mode and the IRQ enable
        constexpr uint32_t kMusicVoice = 23u;
        constexpr uint32_t kVoiceAddressBase = 0x1C0u;
        constexpr uint32_t kVoiceAddressStride = 12u;
        constexpr int kReportMax = 8;

        bool isMusicKeyOn(uint32_t offset, uint16_t value)
        {
            return (offset & ~kCoreStride) == kKonHigh && (value & (1u << (kMusicVoice - 16u))) != 0u;
        }

        const char *commandName(uint32_t function)
        {
            switch (function & 0xfff0u)
            {
            case MusicHost::kStart: return "Start";
            case MusicHost::kClose: return "Close";
            case MusicHost::kSwitch: return "Switch";
            case MusicHost::kPause: return "Pause";
            case MusicHost::kSetVol: return "SetVol";
            case MusicHost::kFileSize: return "FileSize";
            case MusicHost::kLastSector: return "LastSector";
            case MusicHost::kSwitchFront: return "SwitchFront";
            case MusicHost::kInit: return "Init";
            case MusicHost::kOpen: return "Open";
            case MusicHost::kTerm: return "Term";
            case MusicHost::kSwitchChannel: return "SwitchChannel";
            case MusicHost::kStop: return "Stop";
            case MusicHost::kStreamMode: return "StreamMode";
            case MusicHost::kOpenCd: return "OpenCD";
            default: return "?";
            }
        }

        void report(const std::string &text) { std::fprintf(stderr, "[musicshadow] %s\n", text.c_str()); }
    }

    MusicShadow::MusicShadow(std::string reportPath, MusicDisc &disc)
        : m_host(*this, disc), m_reportPath(std::move(reportPath)), m_stream("stream thread", report, kReportMax),
          m_lines("log", report, kReportMax), m_rpcLines("rpc log", report, kReportMax)
    {
        m_host.setLog([this](const std::string &line) { m_hostLines.push_back(normalizeLine(line)); });
        m_stream.setExcuse([this](uint64_t sample) { return excused(sample); });
        m_lines.setExcuse([this](uint64_t sample) { return excused(sample); });
        m_lines.setSkipExcuse(splitInterruptLines);
        m_lines.setLooseEqual(samePlayPositionAside);
    }

    bool MusicShadow::excused(uint64_t sample) const
    {
        for (const auto &[at, function] : m_stops)
            if (at >= sample && at <= sample + kPreempted)
                return true;
        return false;
    }

    // ---- the host's SPU2: recorded only

    void MusicShadow::write16(uint32_t offset, uint16_t value)
    {
        if (m_unit)
            m_unit->push_back({SpuEvent::Write, offset, value, 0u});
        if ((offset & ~kCoreStride) == kAttr)
            m_hostAttr[offset >> 10 & 1u] = value;
        if (isMusicKeyOn(offset, value))
            ++m_hostKeyOns[offset >> 10 & 1u];
    }

    uint16_t MusicShadow::read16(uint32_t offset)
    {
        const uint16_t emulated = m_readSpu ? m_readSpu(offset) : uint16_t{0};
        if ((offset & ~kCoreStride) == kAttr)
            return static_cast<uint16_t>((emulated & ~kAttrHostBits) | (m_hostAttr[offset >> 10 & 1u] & kAttrHostBits));
        if ((offset & ~kCoreStride) == kStatusX)
            return static_cast<uint16_t>((emulated & ~kStatusWriteBusy) | kStatusDmaReady);
        return emulated;
    }

    void MusicShadow::dmaWrite(uint32_t core, const uint8_t *bytes, size_t count)
    {
        if (!m_unit)
            return;
        m_unit->push_back({SpuEvent::DmaStart, core, 0u, 0u});
        m_unit->push_back({SpuEvent::Dma, core, static_cast<uint32_t>(count), hashBytes(bytes, count)});
    }

    // ---- the emulated path

    // An SPU2 event of the IRX's stream thread (or the end of one of its DMAs, inside an sdrdrv RPC).
    void MusicShadow::stream(const SpuEvent &event)
    {
        m_stream.reference(event, m_sample);
    }

    void MusicShadow::rpcCall(uint32_t sid, uint32_t function, const uint8_t *send, size_t sendBytes)
    {
        if (sid == SdrdrvHost::kSid)
        {
            m_inSdr = true;
            return;
        }
        if (sid != MusicHost::kSid)
            return;
        m_inMusic = true;
        m_sawRpc = true;
        m_function = function;
        m_send.assign(send, send + sendBytes);
        m_irxUnit.clear();
        const uint32_t command = function & 0xfff0u;
        if (overtakesIteration(command))
            m_stops.push_back({m_sample, command});
        if (m_stops.size() > 64u)
            m_stops.erase(m_stops.begin());
    }

    void MusicShadow::rpcReply(uint32_t sid, const uint8_t *reply, size_t replyBytes)
    {
        if (sid == SdrdrvHost::kSid)
        {
            m_inSdr = false;
            return;
        }
        if (sid != MusicHost::kSid || !m_inMusic)
            return;
        m_inMusic = false;
        // The lines of a callback the host took before this RPC belong before the RPC's own.
        if (!m_hostLines.empty())
        {
            if (m_sawLines)
                m_lines.host(std::move(m_hostLines), m_sample, "callback");
            m_hostLines.clear();
        }
        std::vector<SpuEvent> hostUnit;
        m_unit = &hostUnit;
        const auto hostReply = m_host.call(m_function, m_send.data(), m_send.size());
        m_unit = nullptr;
        char label[48];
        std::snprintf(label, sizeof(label), "rpc %04x", m_function);
        if (m_sawLines && !m_hostLines.empty())
            m_rpcLines.host(std::move(m_hostLines), m_sample, label);
        m_hostLines.clear();

        const bool writesSame = firstDifference(hostUnit, m_irxUnit) < 0;
        bool replySame = true, statusSame = true;
        const size_t words = std::min(replyBytes, MusicHost::kReplyBytes) / 4u;
        for (size_t w = 0u; w < words; ++w)
        {
            const bool same = std::memcmp(hostReply.data() + w * 4u, reply + w * 4u, 4u) == 0;
            (w >= 3u && w <= 5u ? statusSame : replySame) &= same;
        }
        for (Tally *tally : {&m_tallies[m_function & 0xfff0u], &m_total})
        {
            ++tally->calls;
            tally->same += writesSame && replySame && statusSame ? 1u : 0u;
            tally->writes += writesSame ? 0u : 1u;
            tally->replies += replySame ? 0u : 1u;
            tally->status += statusSame ? 0u : 1u;
        }
        if ((!writesSame || !replySame) && m_reported < kReportMax)
        {
            ++m_reported;
            int32_t data = 0;
            if (m_send.size() >= 4u)
                std::memcpy(&data, m_send.data(), 4u);
            std::fprintf(stderr, "[musicshadow] rpc %04x %s(%d) at sample %llu differs%s%s\n", m_function, commandName(m_function), data,
                         static_cast<unsigned long long>(m_sample), writesSame ? "" : (": " + describeDifference(hostUnit, m_irxUnit)).c_str(),
                         replySame ? "" : " (reply)");
        }
    }

    void MusicShadow::spuWrite(uint32_t offset, uint16_t value)
    {
        const SpuEvent event{SpuEvent::Write, offset, value, 0u};
        bool foreign = false;
        if ((offset & ~kCoreStride) == kAttr)
        {
            const uint32_t core = offset >> 10 & 1u;
            // The end of a DMA the music started outside the RPCs: libsd's handler clears ATTR's transfer bits.
            if (m_foreignDma[core] && (m_attr[core] & 0x30u) != 0u && value == (m_attr[core] & 0xffcfu))
            {
                m_foreignDma[core] = false;
                foreign = m_inSdr || m_inMusic;
            }
            m_attr[core] = value;
        }
        if (m_inMusic)
        {
            if (foreign)
                stream(event);
            else
                m_irxUnit.push_back(event);
        }
        else if (m_inSdr)
        {
            if (foreign)
                stream(event);
        }
        else
        {
            stream(event);
            if (isMusicKeyOn(offset, value))
                ++m_irxKeyOns[offset >> 10 & 1u];
        }
    }

    void MusicShadow::spuDmaStart(uint32_t core)
    {
        const SpuEvent event{SpuEvent::DmaStart, core, 0u, 0u};
        if (m_inMusic)
            m_irxUnit.push_back(event);
        else if (!m_inSdr)
        {
            m_foreignDma[core & 1u] = true;
            stream(event);
        }
    }

    void MusicShadow::spuDma(uint32_t core, bool toSpu, const uint8_t *bytes, size_t count)
    {
        if (!toSpu)
            return;
        const SpuEvent event{SpuEvent::Dma, core, static_cast<uint32_t>(count), hashBytes(bytes, count)};
        if (m_inMusic)
            m_irxUnit.push_back(event);
        else if (!m_inSdr)
            stream(event);
    }

    void MusicShadow::spuReset()
    {
        m_foreignDma = {};
        m_attr = {};
    }

    void MusicShadow::clock(uint64_t sample)
    {
        m_sample = sample;
        if (m_inMusic || !m_readSpu)
            return;
        // Until the emulated path has made the host's key-ons, its voice 23 is not yet the host's.
        if (m_irxKeyOns[0] < m_hostKeyOns[0] || m_irxKeyOns[1] < m_hostKeyOns[1])
            return;
        uint32_t nax[2];
        for (uint32_t core = 0u; core < 2u; ++core)
        {
            const uint32_t at = core * kCoreStride + kVoiceAddressBase + kMusicVoice * kVoiceAddressStride + 8u;
            nax[core] = ((static_cast<uint32_t>(m_readSpu(at)) << 16) | m_readSpu(at + 2u)) & 0xFFFFFu;
        }
        m_host.poll(nax[0], nax[1]);
        // The callback's lines are a group of their own (an RPC of the IRX's can log between them and the iteration).
        if (m_sawLines && !m_hostLines.empty())
            m_lines.host(std::move(m_hostLines), m_sample, "callback");
        m_hostLines.clear();
        if (!m_host.iterationPending())
            return;
        std::vector<SpuEvent> events;
        m_unit = &events;
        m_host.runPending();
        m_unit = nullptr;
        ++m_iterations;
        char label[48];
        std::snprintf(label, sizeof(label), "iteration %llu", static_cast<unsigned long long>(m_iterations));
        m_stream.host(std::move(events), m_sample, label);
        if (m_sawLines && !m_hostLines.empty())
            m_lines.host(std::move(m_hostLines), m_sample, label);
        m_hostLines.clear();
    }

    void MusicShadow::witness(const char *line)
    {
        // The module's start (its loader and its RPC server thread) logs before the first RPC; the host has none.
        if (!m_sawRpc)
        {
            ++m_startupLines;
            return;
        }
        if (!m_sawLines)
        {
            m_sawLines = true;
            m_hostLines.clear(); // from here on: the lines before the first witness line were not compared
        }
        // Inside a MUSICIRX RPC the lines are the RPC's, but for an IRQ callback's (an interrupt can come there too).
        std::string text = normalizeLine(line);
        if (m_inMusic && !isCallbackLine(text))
            m_rpcLines.reference(std::move(text), m_sample);
        else
            m_lines.reference(std::move(text), m_sample);
    }

    bool MusicShadow::pass() const
    {
        const auto &s = m_stream.stats();
        // pass() of the matchers also wants nothing left over, which a running game always has: not asked here.
        const auto passing = [](const auto &x) {
            return x.differ == x.excused + x.excusedResynced + x.split + x.loose && x.unmatched == x.excused &&
                   x.referenceSkipped == x.excusedSkipped;
        };
        return m_total.calls != 0u && m_total.writes == 0u && m_total.replies == 0u && passing(s) &&
               (!m_sawLines || (passing(m_lines.stats()) && passing(m_rpcLines.stats()))) && m_host.unsupported() == 0u &&
               m_host.discFailures() == 0u;
    }

    std::string MusicShadow::summary() const
    {
        const auto &s = m_stream.stats();
        const auto &l = m_lines.stats();
        const auto &r = m_rpcLines.stats();
        char text[1024];
        std::snprintf(text, sizeof(text),
                      "frame %u: %llu MUSICIRX RPCs, %llu identical, %llu with other writes, %llu with another reply, %llu with "
                      "status words differing (accepted when nothing else does); stream thread %llu iterations, %llu the same, %llu differ (%llu found "
                      "further on, %llu not found; accepted: %llu overtaken by an RPC, %llu resyncs after them), %llu of the IRX's skipped "
                      "(%llu accepted), %llu pending; log %s (%llu start-up lines not compared): RPCs %llu groups, %llu the same, %llu "
                      "differ; stream thread %llu groups, %llu the same, %llu differ (accepted: %llu split interrupts, %llu overtaken, %llu "
                      "play position only), "
                      "%llu skipped (%llu accepted); host: %llu sectors, %llu disc failures, %llu unsupported, %llu timeouts: %s",
                      m_frame, static_cast<unsigned long long>(m_total.calls), static_cast<unsigned long long>(m_total.same),
                      static_cast<unsigned long long>(m_total.writes), static_cast<unsigned long long>(m_total.replies),
                      static_cast<unsigned long long>(m_total.status),
                      static_cast<unsigned long long>(s.groups), static_cast<unsigned long long>(s.same),
                      static_cast<unsigned long long>(s.differ), static_cast<unsigned long long>(s.resynced),
                      static_cast<unsigned long long>(s.unmatched), static_cast<unsigned long long>(s.excused),
                      static_cast<unsigned long long>(s.excusedResynced), static_cast<unsigned long long>(s.referenceSkipped),
                      static_cast<unsigned long long>(s.excusedSkipped),
                      static_cast<unsigned long long>(m_stream.pendingReference()), m_sawLines ? "witnessed" : "absent",
                      static_cast<unsigned long long>(m_startupLines), static_cast<unsigned long long>(r.groups),
                      static_cast<unsigned long long>(r.same), static_cast<unsigned long long>(r.differ),
                      static_cast<unsigned long long>(l.groups), static_cast<unsigned long long>(l.same),
                      static_cast<unsigned long long>(l.differ), static_cast<unsigned long long>(l.split),
                      static_cast<unsigned long long>(l.excused + l.excusedResynced), static_cast<unsigned long long>(l.loose),
                      static_cast<unsigned long long>(l.referenceSkipped), static_cast<unsigned long long>(l.excusedSkipped),
                      static_cast<unsigned long long>(m_host.sectorsRead()), static_cast<unsigned long long>(m_host.discFailures()),
                      static_cast<unsigned long long>(m_host.unsupported()), static_cast<unsigned long long>(m_host.timeouts()),
                      pass() ? "PASS" : "FAIL");
        return text;
    }

    void MusicShadow::frame(uint32_t gameFrame)
    {
        m_frame = gameFrame;
        if (gameFrame % 600u != 0u)
            return;
        std::fprintf(stderr, "[musicshadow] %s\n", summary().c_str());
        writeReport();
    }

    void MusicShadow::writeReport() const
    {
        if (m_reportPath.empty())
            return;
        std::FILE *out = std::fopen(m_reportPath.c_str(), "w");
        if (!out)
            return;
        std::fprintf(out, "%-24s %8s %8s %8s %8s %8s\n", "command", "calls", "same", "writes", "reply", "status");
        for (const auto &[function, tally] : m_tallies)
            std::fprintf(out, "%04x %-19s %8llu %8llu %8llu %8llu %8llu\n", function, commandName(function),
                         static_cast<unsigned long long>(tally.calls), static_cast<unsigned long long>(tally.same),
                         static_cast<unsigned long long>(tally.writes), static_cast<unsigned long long>(tally.replies),
                         static_cast<unsigned long long>(tally.status));
        std::fprintf(out, "%s\n", summary().c_str());
        std::fclose(out);
    }
}
