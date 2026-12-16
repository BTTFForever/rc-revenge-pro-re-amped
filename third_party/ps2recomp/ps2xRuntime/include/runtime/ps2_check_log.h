#pragma once

// RC (the reference corpus, tools/corpus/corpus.py): RC_CHECK_LOG=<file>, a test aid. What a corpus run is compared by,
// a line each, the first letter its kind (NOTES.md "The reference corpus"). Off (the default) it is a null test.
// Lines of one kind come from one thread and keep their order; kinds from different threads mix freely.

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace ps2x::checklog
{
    inline std::FILE *file() noexcept
    {
        static std::FILE *const value = []() -> std::FILE *
        {
            const char *path = std::getenv("RC_CHECK_LOG");
            std::FILE *f = path && *path ? std::fopen(path, "wb") : nullptr;
            if (f)
                std::setvbuf(f, nullptr, _IOFBF, 1u << 16);
            return f;
        }();
        return value;
    }

    inline bool on() noexcept { return file() != nullptr; }

#if defined(__GNUC__)
    __attribute__((format(gnu_printf, 1, 2)))
#endif
    inline void line(const char *format, ...)
    {
        std::FILE *const f = file();
        if (!f)
            return;
        static std::mutex mutex;
        std::lock_guard<std::mutex> lock(mutex);
        va_list args;
        va_start(args, format);
        std::vfprintf(f, format, args);
        va_end(args);
        std::fputc('\n', f);
    }
}
