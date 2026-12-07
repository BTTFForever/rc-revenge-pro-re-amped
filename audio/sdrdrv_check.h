#pragma once

// What the two SdrdrvHost checks share (native sound batch 3): the SPU2 events of one RPC as a list that can be
// compared, whether they came from the emulated path (IopSpu2's trace hooks, or an RC_AUDIO_TRACE file) or from
// SdrdrvHost through a recording port.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace rc::audio
{
    struct SpuEvent
    {
        enum Kind : uint8_t
        {
            Write,    // a: register offset (the data port included), b: value
            DmaStart, // a: core
            Dma,      // a: core, b: bytes, hash: of the bytes
        };
        Kind kind = Write;
        uint32_t a = 0u;
        uint32_t b = 0u;
        uint64_t hash = 0u;

        bool operator==(const SpuEvent &other) const noexcept
        {
            return kind == other.kind && a == other.a && b == other.b && hash == other.hash;
        }
    };

    inline uint64_t hashBytes(const uint8_t *bytes, size_t count) noexcept
    {
        uint64_t hash = 0xcbf29ce484222325ull; // FNV-1a
        for (size_t i = 0u; i < count; ++i)
            hash = (hash ^ bytes[i]) * 0x100000001b3ull;
        return hash;
    }

    inline std::string describe(const SpuEvent &event)
    {
        char text[64];
        switch (event.kind)
        {
        case SpuEvent::Write:
            std::snprintf(text, sizeof(text), "%03x=%04x", event.a, event.b);
            break;
        case SpuEvent::DmaStart:
            std::snprintf(text, sizeof(text), "dmastart c%u", event.a);
            break;
        default:
            std::snprintf(text, sizeof(text), "dma c%u %u bytes #%08x", event.a, event.b,
                          static_cast<uint32_t>(event.hash));
            break;
        }
        return text;
    }

    // The first index at which the lists differ, or -1 if they are the same.
    inline long firstDifference(const std::vector<SpuEvent> &a, const std::vector<SpuEvent> &b) noexcept
    {
        const size_t common = a.size() < b.size() ? a.size() : b.size();
        for (size_t i = 0u; i < common; ++i)
            if (!(a[i] == b[i]))
                return static_cast<long>(i);
        return a.size() == b.size() ? -1 : static_cast<long>(common);
    }

    // Both lists around their first difference, for a report line.
    inline std::string describeDifference(const std::vector<SpuEvent> &host, const std::vector<SpuEvent> &irx)
    {
        const long at = firstDifference(host, irx);
        if (at < 0)
            return "same";
        const auto window = [at](const std::vector<SpuEvent> &list) {
            std::string text;
            const size_t from = at > 2 ? static_cast<size_t>(at) - 2u : 0u;
            for (size_t i = from; i < list.size() && i < static_cast<size_t>(at) + 4u; ++i)
                text += (i == static_cast<size_t>(at) ? " [" : " ") + describe(list[i]) + (i == static_cast<size_t>(at) ? "]" : "");
            if (static_cast<size_t>(at) >= list.size())
                text += " [end]";
            return text;
        };
        char head[96];
        std::snprintf(head, sizeof(head), "event %ld of host %zu / IRX %zu: host", at, host.size(), irx.size());
        return std::string(head) + window(host) + " | IRX" + window(irx);
    }
}
