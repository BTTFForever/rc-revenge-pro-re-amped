#pragma once

// What the two MusicHost checks share (native sound batch 4): matching the host's stream-thread work with the
// emulated path's, which comes as one stream of SPU2 events (or log lines) between and around the RPCs.
//
// The host's work comes in groups (one stream-thread iteration, or one RPC's log lines); the emulated path's as
// single items in order. A group matches when the next items of the reference are the group's items. When they are
// not, the group differs; the matcher then looks further on in the reference for the group (the items it skips are
// counted) and goes on from there, so one difference does not make every later group differ. A group is decided
// once the reference has enough items after it (or at finish()), so it can be fed live.

#include "sdrdrv_check.h"

#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace rc::audio
{
    inline std::string describe(const std::string &line) { return "\"" + line + "\""; }

    // The IRX's lines and the host's are compared without their newlines and trailing spaces.
    inline std::string normalizeLine(std::string line)
    {
        std::string out;
        for (char c : line)
            if (c != '\n' && c != '\r')
                out += c;
        while (!out.empty() && out.back() == ' ')
            out.pop_back();
        return out;
    }

    template <typename T>
    class GroupMatcher
    {
    public:
        struct Stats
        {
            uint64_t groups = 0u, same = 0u, differ = 0u, resynced = 0u, unmatched = 0u;
            uint64_t excused = 0u; // groups with no counterpart that the excuse accepted (counted in differ and unmatched too)
            uint64_t items = 0u, referenceSkipped = 0u, referenceLeft = 0u;
            int64_t latencyMin = 0, latencyMax = 0;
            double latencySum = 0.0;
            uint64_t latencyCount = 0u;
        };

        // name: for the report lines; report: where differences are described (the first reportMax of them).
        GroupMatcher(std::string name, std::function<void(const std::string &)> report, int reportMax)
            : m_name(std::move(name)), m_report(std::move(report)), m_reportMax(reportMax)
        {
        }

        void host(std::vector<T> items, uint64_t sample, std::string label = {})
        {
            m_host.push_back({std::move(items), sample, std::move(label)});
            process(false);
        }
        void reference(T item, uint64_t sample)
        {
            m_reference.push_back({std::move(item), sample});
            if (m_reference.size() >= m_decideAt)
                process(false);
        }
        void finish()
        {
            process(true);
            m_stats.referenceLeft += m_reference.size();
            m_reference.clear();
        }
        [[nodiscard]] const Stats &stats() const noexcept { return m_stats; }
        [[nodiscard]] bool pass() const noexcept
        {
            return m_stats.differ == m_stats.excused && m_stats.unmatched == m_stats.excused && m_stats.referenceSkipped == 0u &&
                   m_stats.referenceLeft == 0u;
        }
        // A group the reference has no counterpart for at all (not found further on) is accepted if excuse(sample)
        // says so: the owner knows when the IRX can have been kept from doing it (an RPC that stopped it first).
        void setExcuse(std::function<bool(uint64_t sample)> excuse) { m_excuse = std::move(excuse); }
        [[nodiscard]] size_t pendingHost() const noexcept { return m_host.size(); }
        [[nodiscard]] size_t pendingReference() const noexcept { return m_reference.size(); }

    private:
        struct Group
        {
            std::vector<T> items;
            uint64_t sample;
            std::string label;
        };
        struct Item
        {
            T item;
            uint64_t sample;
        };
        static constexpr size_t kSlack = 4096u;    // reference items wanted past a group before it is called different
        static constexpr size_t kSearchMax = 400000u;

        bool equalAt(const Group &group, size_t from) const
        {
            if (from + group.items.size() > m_reference.size())
                return false;
            for (size_t i = 0u; i < group.items.size(); ++i)
                if (!(group.items[i] == m_reference[from + i].item))
                    return false;
            return true;
        }

        void matched(const Group &group, size_t from)
        {
            const int64_t latency = static_cast<int64_t>(group.sample) - static_cast<int64_t>(m_reference[from].sample);
            if (m_stats.latencyCount == 0u || latency < m_stats.latencyMin)
                m_stats.latencyMin = latency;
            if (m_stats.latencyCount == 0u || latency > m_stats.latencyMax)
                m_stats.latencyMax = latency;
            m_stats.latencySum += static_cast<double>(latency);
            ++m_stats.latencyCount;
            m_stats.items += group.items.size();
            m_reference.erase(m_reference.begin(), m_reference.begin() + static_cast<long>(from + group.items.size()));
        }

        void process(bool final)
        {
            m_decideAt = ~size_t{0};
            while (!m_host.empty())
            {
                Group &group = m_host.front();
                ++m_stats.groups;
                if (group.items.empty())
                {
                    ++m_stats.same;
                    m_host.pop_front();
                    continue;
                }
                size_t common = 0u;
                while (common < group.items.size() && common < m_reference.size() && group.items[common] == m_reference[common].item)
                    ++common;
                if (common == group.items.size())
                {
                    ++m_stats.same;
                    matched(group, 0u);
                    m_host.pop_front();
                    continue;
                }
                // Not decided yet: more of the reference may still come.
                if (!final && m_host.size() < 16u)
                {
                    if (common == m_reference.size()) // so far the same: wait for the rest of it
                    {
                        --m_stats.groups;
                        m_decideAt = group.items.size();
                        return;
                    }
                    if (m_reference.size() < group.items.size() * 2u + kSlack) // different: wait for room to look on
                    {
                        --m_stats.groups;
                        m_decideAt = group.items.size() * 2u + kSlack;
                        return;
                    }
                }
                ++m_stats.differ;
                if (m_reported < m_reportMax && m_report)
                {
                    ++m_reported;
                    std::vector<T> window;
                    for (size_t i = 0u; i < m_reference.size() && i < group.items.size() + 4u; ++i)
                        window.push_back(m_reference[i].item);
                    char head[160];
                    std::snprintf(head, sizeof(head), "%s differs: %s at sample %llu, %zu items, at item %zu: ", m_name.c_str(),
                                  group.label.c_str(), static_cast<unsigned long long>(group.sample), group.items.size(), common);
                    std::string text = head;
                    text += "host";
                    for (size_t i = common > 2u ? common - 2u : 0u; i < group.items.size() && i < common + 3u; ++i)
                        text += (i == common ? " [" : " ") + describe(group.items[i]) + (i == common ? "]" : "");
                    text += " | IRX";
                    for (size_t i = common > 2u ? common - 2u : 0u; i < window.size() && i < common + 3u; ++i)
                    {
                        char at[32];
                        std::snprintf(at, sizeof(at), "@%llu", static_cast<unsigned long long>(m_reference[i].sample));
                        text += (i == common ? " [" : " ") + describe(window[i]) + (i == common ? std::string("]") + at : "");
                    }
                    if (common >= m_reference.size())
                        text += " [end]";
                    m_report(text);
                }
                size_t found = ~size_t{0};
                for (size_t from = 1u; from + group.items.size() <= m_reference.size() && from < kSearchMax; ++from)
                    if (equalAt(group, from))
                    {
                        found = from;
                        break;
                    }
                if (found != ~size_t{0})
                {
                    ++m_stats.resynced;
                    m_stats.referenceSkipped += found;
                    matched(group, found);
                }
                else
                {
                    ++m_stats.unmatched;
                    m_stats.excused += m_excuse && m_excuse(group.sample) ? 1u : 0u;
                }
                m_host.pop_front();
            }
        }

        std::string m_name;
        std::function<void(const std::string &)> m_report;
        std::function<bool(uint64_t)> m_excuse;
        int m_reportMax;
        int m_reported = 0;
        std::deque<Group> m_host;
        std::deque<Item> m_reference;
        size_t m_decideAt = ~size_t{0};
        Stats m_stats;
    };
}
