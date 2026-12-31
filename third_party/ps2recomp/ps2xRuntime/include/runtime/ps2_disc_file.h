#pragma once
// RC (Android): the disc image is a file another app hands over (the system's file picker): an open file descriptor and no
// path the program may open again. The app names it kDiscFdPrefix + <number> in RC_DISC_IMAGE (platform/android_main.cpp),
// and the three readers of the image (PS2CdImage, sceCdRead, the disc index of the overrides) read it here. Any other name
// is a path. Reads give their own offset (pread), so the readers do not move each other's position.
#if defined(__ANDROID__)
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace ps2_disc_file
{
    inline constexpr char kDiscFdPrefix[] = "/rc-disc-fd/";

    // The descriptor of the image, kept for the run (one image a run); -1: it cannot be opened.
    inline int descriptor(const std::filesystem::path &path)
    {
        static std::mutex mutex;
        static std::string openPath;
        static int openFd = -1;
        const std::string name = path.string();
        if (name.rfind(kDiscFdPrefix, 0) == 0)
            return std::atoi(name.c_str() + sizeof kDiscFdPrefix - 1);
        std::lock_guard<std::mutex> lock(mutex);
        if (openFd < 0 || openPath != name)
        {
            if (openFd >= 0)
                ::close(openFd);
            openFd = ::open(name.c_str(), O_RDONLY | O_CLOEXEC);
            openPath = name;
        }
        return openFd;
    }

    inline bool readAt(const std::filesystem::path &path, uint64_t offset, void *destination, size_t size)
    {
        const int fd = descriptor(path);
        auto *out = static_cast<uint8_t *>(destination);
        while (fd >= 0 && size > 0)
        {
            const ssize_t got = ::pread(fd, out, size, static_cast<off_t>(offset));
            if (got < 0 && errno == EINTR)
                continue;
            if (got <= 0)
                return false;
            out += got;
            offset += static_cast<uint64_t>(got);
            size -= static_cast<size_t>(got);
        }
        return fd >= 0;
    }

    // -1: unknown.
    inline int64_t size(const std::filesystem::path &path)
    {
        struct stat info{};
        const int fd = descriptor(path);
        return fd >= 0 && ::fstat(fd, &info) == 0 ? static_cast<int64_t>(info.st_size) : -1;
    }

    // A stream of its own for a reader that seeks (PS2CdImage, the only one).
    inline std::FILE *stream(const std::filesystem::path &path)
    {
        const int fd = descriptor(path), copy = fd >= 0 ? ::fcntl(fd, F_DUPFD_CLOEXEC, 0) : -1;
        return copy >= 0 ? ::fdopen(copy, "rb") : nullptr;
    }
}
#endif
