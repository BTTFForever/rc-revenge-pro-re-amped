// The Android app's native entry (ANDROID_DESIGN.md, stage 2). Each game version is one library (librc_usa.so, librc_eu.so),
// loaded by GameActivity (android/java) in a process of its own, after that activity has set the environment: the
// settings and the renderer are picked by static initialisers while the library loads. SDL's Java side then calls
// SDL_main on a Java thread with a stack of about 1 MB, which starts the game's main (the runtime's main.cpp, named
// rc_game_main here) on a thread with the stack a desktop program has, and waits for it.
//
//   RC_ANDROID_DATA  the version's folder (<app files>/usa or eu): the working folder, the game file, the memory cards
//                    and the log (logs/session.log, the previous run's beside it)
#include "android_main.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <android/log.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <elf.h>
#include <link.h>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

int rc_game_main(int argc, char *argv[]);

namespace
{
    constexpr size_t kMainStack = 32u << 20;
    // Android gives a thread 1 MB; Windows gives the game's threads 2.
    constexpr size_t kThreadStack = 4u << 20;

    // Before the other static initialisers, whose lines belong in the log: this file is the first of the library's
    // sources, and 101 is the first priority a program may use.
    __attribute__((constructor(101))) void openLog()
    {
        const char *data = std::getenv("RC_ANDROID_DATA");
        if (!data || !*data)
            return;
        const std::string logs = std::string(data) + "/logs", file = logs + "/session.log";
        ::mkdir(data, 0770);
        ::mkdir(logs.c_str(), 0770);
        ::rename(file.c_str(), (logs + "/session.prev.log").c_str());
        if (!std::freopen(file.c_str(), "w", stderr) || ::dup2(::fileno(stderr), STDOUT_FILENO) < 0)
            __android_log_print(ANDROID_LOG_ERROR, "rcreamped", "cannot write %s", file.c_str());
        std::setvbuf(stderr, nullptr, _IOLBF, 4096);
        std::setvbuf(stdout, nullptr, _IOLBF, 4096);
        if (::chdir(data) != 0)
            std::fprintf(stderr, "[android] cannot enter %s\n", data);
    }

    struct Arguments
    {
        int argc;
        char **argv;
    };

    int SDLCALL gameThread(void *user)
    {
        const auto *a = static_cast<Arguments *>(user);
        return rc_game_main(a->argc, a->argv);
    }

    int findBuildId(dl_phdr_info *info, size_t, void *user)
    {
        const auto own = reinterpret_cast<uintptr_t>(&findBuildId);
        bool mine = false;
        for (int i = 0; i < info->dlpi_phnum; ++i)
        {
            const ElfW(Phdr) &p = info->dlpi_phdr[i];
            mine = mine || (p.p_type == PT_LOAD && own >= info->dlpi_addr + p.p_vaddr && own < info->dlpi_addr + p.p_vaddr + p.p_memsz);
        }
        for (int i = 0; mine && i < info->dlpi_phnum; ++i)
        {
            const ElfW(Phdr) &p = info->dlpi_phdr[i];
            if (p.p_type != PT_NOTE)
                continue;
            const auto *at = reinterpret_cast<const unsigned char *>(info->dlpi_addr + p.p_vaddr), *end = at + p.p_memsz;
            while (at + sizeof(ElfW(Nhdr)) <= end)
            {
                ElfW(Nhdr) note;
                std::memcpy(&note, at, sizeof note);
                const auto *name = at + sizeof note, *bytes = name + ((note.n_namesz + 3u) & ~3u);
                if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == 4 && std::memcmp(name, "GNU", 4) == 0 && note.n_descsz >= 8)
                {
                    std::memcpy(user, bytes, 8);
                    return 1;
                }
                at = bytes + ((note.n_descsz + 3u) & ~3u);
            }
        }
        return mine ? 1 : 0;
    }
}

void rc_android::buildId(uint32_t &a, uint32_t &b)
{
    uint32_t id[2] = {0u, 0u};
    dl_iterate_phdr(findBuildId, id);
    a = id[0];
    b = id[1];
}

// Every thread the library starts (the linker's --wrap=pthread_create, CMakeLists.txt) that asks for no stack size.
extern "C" int __real_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*run)(void *), void *user);
extern "C" int __wrap_pthread_create(pthread_t *thread, const pthread_attr_t *attributes, void *(*run)(void *), void *user)
{
    if (attributes)
        return __real_pthread_create(thread, attributes, run, user);
    pthread_attr_t own;
    pthread_attr_init(&own);
    pthread_attr_setstacksize(&own, kThreadStack);
    const int result = __real_pthread_create(thread, &own, run, user);
    pthread_attr_destroy(&own);
    return result;
}

int main(int argc, char *argv[]) // SDL_main
{
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1"); // a swipe back does not end a race
    SDL_SetHint(SDL_HINT_ANDROID_ALLOW_RECREATE_ACTIVITY, "0");
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0"); // platform/vk_host.cpp handles the background
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_SetHint(SDL_HINT_APP_NAME, "RC Revenge Pro: Re-Amped");
    uint32_t a = 0, b = 0;
    rc_android::buildId(a, b);
    std::fprintf(stderr, "[android] build %08x%08x, Android API %d\n", a, b, SDL_GetAndroidSDKVersion());

    Arguments arguments{argc, argv};
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, reinterpret_cast<void *>(gameThread));
    SDL_SetStringProperty(properties, SDL_PROP_THREAD_CREATE_NAME_STRING, "rc-main");
    SDL_SetPointerProperty(properties, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, &arguments);
    SDL_SetNumberProperty(properties, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, static_cast<Sint64>(kMainStack));
    SDL_Thread *thread = SDL_CreateThreadWithProperties(properties);
    SDL_DestroyProperties(properties);
    if (!thread)
    {
        std::fprintf(stderr, "[android] cannot start the game's thread: %s\n", SDL_GetError());
        return 1;
    }
    int status = 0;
    SDL_WaitThread(thread, &status); // (the game ends the process itself: main.cpp, _Exit)
    return status;
}
