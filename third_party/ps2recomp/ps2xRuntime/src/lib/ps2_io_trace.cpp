// RC: the pad and memory card traces (runtime/ps2_io_trace.h).
#include "runtime/ps2_io_trace.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace ps2_io_trace
{
    namespace
    {
        struct Trace
        {
            std::FILE *file = nullptr;
            std::mutex mutex;

            explicit Trace(const char *variable, const char *header)
            {
                const char *path = std::getenv(variable);
                if (!path || !*path)
                    return;
                file = std::fopen(path, "w");
                if (!file)
                {
                    std::fprintf(stderr, "[io-trace] %s: cannot write %s\n", variable, path);
                    return;
                }
                std::fprintf(file, "%s\n", header);
                std::fflush(file);
                std::fprintf(stderr, "[io-trace] %s=%s\n", variable, path);
            }

            void write(const char *format, va_list args, bool flush)
            {
                std::lock_guard<std::mutex> lock(mutex);
                std::vfprintf(file, format, args);
                std::fputc('\n', file);
                if (flush)
                    std::fflush(file);
            }
        };

        Trace &pad()
        {
            static Trace trace("RC_PAD_TRACE", "# rc pad trace 1");
            return trace;
        }

        Trace &card()
        {
            static Trace trace("RC_CARD_TRACE", "# rc card trace 1");
            return trace;
        }

        std::atomic<const std::atomic<uint64_t> *> g_field{nullptr};
        std::atomic<uint64_t> g_logicFrame{0u};

        void hex(char *out, const uint8_t *data, int count)
        {
            static const char digits[] = "0123456789abcdef";
            for (int i = 0; i < count; ++i)
            {
                out[i * 2] = digits[data[i] >> 4];
                out[i * 2 + 1] = digits[data[i] & 15];
            }
            out[count * 2] = '\0';
        }
    }

    bool padOn()
    {
        static const bool on = pad().file != nullptr;
        return on;
    }

    bool cardOn()
    {
        static const bool on = card().file != nullptr;
        return on;
    }

    void padLine(const char *format, ...)
    {
        if (!padOn())
            return;
        va_list args;
        va_start(args, format);
        pad().write(format, args, false);
        va_end(args);
    }

    void cardLine(const char *format, ...)
    {
        if (!cardOn())
            return;
        va_list args;
        va_start(args, format);
        card().write(format, args, true);
        va_end(args);
    }

    void setFieldCounter(const std::atomic<uint64_t> *counter) { g_field.store(counter); }

    uint64_t field()
    {
        const std::atomic<uint64_t> *counter = g_field.load(std::memory_order_relaxed);
        return counter ? counter->load(std::memory_order_relaxed) : 0u;
    }

    void beginLogicFrame()
    {
        const uint64_t frame = g_logicFrame.fetch_add(1u, std::memory_order_relaxed) + 1u;
        if (!padOn())
            return;
        Trace &trace = pad();
        std::lock_guard<std::mutex> lock(trace.mutex);
        std::fflush(trace.file); // the previous frame, whole
        std::fprintf(trace.file, "F %llu %llu\n", static_cast<unsigned long long>(frame),
                     static_cast<unsigned long long>(field()));
    }

    uint64_t logicFrame() { return g_logicFrame.load(std::memory_order_relaxed); }

    void padState(int32_t state0, int32_t state1, const uint8_t *keys, const uint8_t *analog, const uint8_t *pressure)
    {
        if (!padOn())
            return;
        char k[65], a[17], p[65];
        hex(k, keys, 32);
        hex(a, analog, 8);
        hex(p, pressure, 32);
        padLine("S %d %d k=%s a=%s p=%s", state0, state1, k, a, p);
    }

    uint64_t hashBytes(const uint8_t *data, uint32_t size)
    {
        uint64_t hash = 1469598103934665603ull;
        for (uint32_t i = 0; data && i < size; ++i)
        {
            hash ^= data[i];
            hash *= 1099511628211ull;
        }
        return hash;
    }
}
