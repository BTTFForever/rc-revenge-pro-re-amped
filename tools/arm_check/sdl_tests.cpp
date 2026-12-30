// SDL3 for the ARM64 command-line tests (ANDROID_DESIGN.md stage 1), which have no window, sound or gamepads: threads,
// locks, clocks and the Vulkan loader are real; everything else the shared code mentions reports failure. The app links
// the real SDL3 (stage 2), never this.
#define SDL_FUNCTION_POINTER_IS_VOID_POINTER 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <dlfcn.h>
#include <mutex>
#include <thread>
#include <unistd.h>

struct SDL_Mutex { std::recursive_mutex m; };
struct SDL_Condition { std::condition_variable_any c; };
struct SDL_Semaphore { std::mutex m; std::condition_variable c; Uint32 n; };
struct SDL_Thread { std::thread t; int status = 0; };

extern "C" {

SDL_Mutex *SDL_CreateMutex(void) { return new SDL_Mutex; }
void SDL_DestroyMutex(SDL_Mutex *m) { delete m; }
void SDL_LockMutex(SDL_Mutex *m) { if (m) m->m.lock(); }
bool SDL_TryLockMutex(SDL_Mutex *m) { return !m || m->m.try_lock(); }
void SDL_UnlockMutex(SDL_Mutex *m) { if (m) m->m.unlock(); }
SDL_Condition *SDL_CreateCondition(void) { return new SDL_Condition; }
void SDL_DestroyCondition(SDL_Condition *c) { delete c; }
void SDL_BroadcastCondition(SDL_Condition *c) { c->c.notify_all(); }
void SDL_WaitCondition(SDL_Condition *c, SDL_Mutex *m) { c->c.wait(m->m); }
bool SDL_WaitConditionTimeout(SDL_Condition *c, SDL_Mutex *m, Sint32 ms)
{
    if (ms < 0) { c->c.wait(m->m); return true; }
    return c->c.wait_for(m->m, std::chrono::milliseconds(ms)) == std::cv_status::no_timeout;
}
SDL_Semaphore *SDL_CreateSemaphore(Uint32 n) { auto *s = new SDL_Semaphore; s->n = n; return s; }
void SDL_DestroySemaphore(SDL_Semaphore *s) { delete s; }
void SDL_SignalSemaphore(SDL_Semaphore *s) { { std::lock_guard l(s->m); ++s->n; } s->c.notify_one(); }
bool SDL_WaitSemaphoreTimeout(SDL_Semaphore *s, Sint32 ms)
{
    std::unique_lock l(s->m);
    if (ms < 0) s->c.wait(l, [&] { return s->n > 0; });
    else if (!s->c.wait_for(l, std::chrono::milliseconds(ms), [&] { return s->n > 0; })) return false;
    --s->n;
    return true;
}
SDL_Thread *SDL_CreateThreadRuntime(SDL_ThreadFunction fn, const char *, void *data, SDL_FunctionPointer, SDL_FunctionPointer)
{
    auto *t = new SDL_Thread;
    t->t = std::thread([t, fn, data] { t->status = fn(data); });
    return t;
}
SDL_Thread *SDL_CreateThreadWithPropertiesRuntime(SDL_PropertiesID, SDL_FunctionPointer, SDL_FunctionPointer) { return nullptr; }
void SDL_WaitThread(SDL_Thread *t, int *status) { if (!t) return; t->t.join(); if (status) *status = t->status; delete t; }
void SDL_DetachThread(SDL_Thread *t) { if (t) t->t.detach(); } // (left allocated: the thread writes its status)
Uint64 SDL_GetTicksNS(void)
{
    static const auto start = std::chrono::steady_clock::now();
    return static_cast<Uint64>(std::chrono::nanoseconds(std::chrono::steady_clock::now() - start).count());
}
Uint64 SDL_GetTicks(void) { return SDL_GetTicksNS() / 1000000u; }
void SDL_DelayNS(Uint64 ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); }
void SDL_Delay(Uint32 ms) { SDL_DelayNS(ms * 1000000ull); }
int SDL_GetAtomicInt(SDL_AtomicInt *a) { return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST); }
int SDL_SetAtomicInt(SDL_AtomicInt *a, int v) { return __atomic_exchange_n(&a->value, v, __ATOMIC_SEQ_CST); }
int SDL_AddAtomicInt(SDL_AtomicInt *a, int v) { return __atomic_fetch_add(&a->value, v, __ATOMIC_SEQ_CST); }
void *SDL_GetAtomicPointer(void **a) { return __atomic_load_n(a, __ATOMIC_SEQ_CST); }
bool SDL_CompareAndSwapAtomicPointer(void **a, void *old, void *now)
{
    return __atomic_compare_exchange_n(a, &old, now, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
int SDL_GetNumLogicalCPUCores(void) { return static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN)); }
const char *SDL_GetError(void) { return "the tests have no SDL3"; }
void SDL_GUIDToString(SDL_GUID, char *text, int size) { if (size > 0) text[0] = 0; }
SDL_FunctionPointer SDL_Vulkan_GetVkGetInstanceProcAddr(void)
{
    static void *library = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    return library ? dlsym(library, "vkGetInstanceProcAddr") : nullptr;
}
char const *const *SDL_Vulkan_GetInstanceExtensions(Uint32 *count)
{
    static const char *const names[] = {"VK_KHR_surface", "VK_KHR_android_surface"};
    *count = 2;
    return names;
}

// Reported as failing or absent.
bool SDL_AddEventWatch(SDL_EventFilter, void *) { return {}; }
int SDL_AddGamepadMappingsFromFile(const char *) { return {}; }
SDL_JoystickID SDL_AttachVirtualJoystick(const SDL_VirtualJoystickDesc *) { return {}; }
void SDL_CloseGamepad(SDL_Gamepad *) {}
void SDL_CloseJoystick(SDL_Joystick *) {}
SDL_PropertiesID SDL_CreateProperties(void) { return {}; }
void SDL_DestroyAudioStream(SDL_AudioStream *) {}
void SDL_DestroyProperties(SDL_PropertiesID) {}
bool SDL_DetachVirtualJoystick(SDL_JoystickID) { return {}; }
bool SDL_GamepadConnected(SDL_Gamepad *) { return {}; }
bool SDL_GetAudioDeviceFormat(SDL_AudioDeviceID, SDL_AudioSpec *, int *) { return {}; }
const char * SDL_GetAudioDeviceName(SDL_AudioDeviceID) { return {}; }
SDL_AudioDeviceID SDL_GetAudioStreamDevice(SDL_AudioStream *) { return {}; }
float SDL_GetAudioStreamGain(SDL_AudioStream *) { return {}; }
int SDL_GetAudioStreamQueued(SDL_AudioStream *) { return {}; }
bool SDL_GetBooleanProperty(SDL_PropertiesID, const char *, bool) { return {}; }
const char * SDL_GetCurrentAudioDriver(void) { return {}; }
const char * SDL_GetCurrentVideoDriver(void) { return {}; }
Sint16 SDL_GetGamepadAxis(SDL_Gamepad *, SDL_GamepadAxis) { return {}; }
SDL_GamepadAxis SDL_GetGamepadAxisFromString(const char *) { return {}; }
bool SDL_GetGamepadButton(SDL_Gamepad *, SDL_GamepadButton) { return {}; }
SDL_GamepadButton SDL_GetGamepadButtonFromString(const char *) { return {}; }
SDL_GamepadButtonLabel SDL_GetGamepadButtonLabelForType(SDL_GamepadType, SDL_GamepadButton) { return {}; }
SDL_Joystick * SDL_GetGamepadJoystick(SDL_Gamepad *) { return {}; }
char * SDL_GetGamepadMapping(SDL_Gamepad *) { return {}; }
const char * SDL_GetGamepadName(SDL_Gamepad *) { return {}; }
const char * SDL_GetGamepadPath(SDL_Gamepad *) { return {}; }
Uint16 SDL_GetGamepadProduct(SDL_Gamepad *) { return {}; }
SDL_PropertiesID SDL_GetGamepadProperties(SDL_Gamepad *) { return {}; }
const char * SDL_GetGamepadSerial(SDL_Gamepad *) { return {}; }
const char * SDL_GetGamepadStringForAxis(SDL_GamepadAxis) { return {}; }
const char * SDL_GetGamepadStringForButton(SDL_GamepadButton) { return {}; }
SDL_GamepadType SDL_GetGamepadType(SDL_Gamepad *) { return {}; }
Uint16 SDL_GetGamepadVendor(SDL_Gamepad *) { return {}; }
SDL_JoystickID * SDL_GetGamepads(int *) { return {}; }
SDL_GUID SDL_GetJoystickGUID(SDL_Joystick *) { return {}; }
const char * SDL_GetJoystickNameForID(SDL_JoystickID) { return {}; }
const char * SDL_GetJoystickPathForID(SDL_JoystickID) { return {}; }
Uint16 SDL_GetJoystickProductForID(SDL_JoystickID) { return {}; }
Uint16 SDL_GetJoystickVendorForID(SDL_JoystickID) { return {}; }
SDL_JoystickID * SDL_GetJoysticks(int *) { return {}; }
void * SDL_GetPointerProperty(SDL_PropertiesID, const char *, void *) { return {}; }
SDL_PropertiesID SDL_GetWindowProperties(SDL_Window *) { return {}; }
bool SDL_GetWindowSizeInPixels(SDL_Window *, int *, int *) { return {}; }
bool SDL_InitSubSystem(SDL_InitFlags) { return {}; }
bool SDL_IsGamepad(SDL_JoystickID) { return {}; }
SDL_AudioStream * SDL_OpenAudioDeviceStream(SDL_AudioDeviceID, const SDL_AudioSpec *, SDL_AudioStreamCallback, void *) { return {}; }
SDL_Gamepad * SDL_OpenGamepad(SDL_JoystickID) { return {}; }
SDL_Joystick * SDL_OpenJoystick(SDL_JoystickID) { return {}; }
bool SDL_PollEvent(SDL_Event *) { return {}; }
bool SDL_PutAudioStreamData(SDL_AudioStream *, const void *, int) { return {}; }
void SDL_RemoveEventWatch(SDL_EventFilter, void *) {}
bool SDL_ResumeAudioStreamDevice(SDL_AudioStream *) { return {}; }
bool SDL_RumbleGamepad(SDL_Gamepad *, Uint16, Uint16, Uint32) { return {}; }
bool SDL_RumbleGamepadTriggers(SDL_Gamepad *, Uint16, Uint16, Uint32) { return {}; }
bool SDL_SendGamepadEffect(SDL_Gamepad *, const void *, int) { return {}; }
bool SDL_SetAudioStreamGain(SDL_AudioStream *, float) { return {}; }
bool SDL_SetCurrentThreadPriority(SDL_ThreadPriority) { return {}; }
bool SDL_SetGamepadLED(SDL_Gamepad *, Uint8, Uint8, Uint8) { return {}; }
bool SDL_SetGamepadPlayerIndex(SDL_Gamepad *, int) { return {}; }
bool SDL_SetHint(const char *, const char *) { return {}; }
bool SDL_SetJoystickVirtualAxis(SDL_Joystick *, int, Sint16) { return {}; }
bool SDL_SetJoystickVirtualButton(SDL_Joystick *, int, bool) { return {}; }
bool SDL_SetNumberProperty(SDL_PropertiesID, const char *, Sint64) { return {}; }
bool SDL_SetPointerProperty(SDL_PropertiesID, const char *, void *) { return {}; }
bool SDL_SetStringProperty(SDL_PropertiesID, const char *, const char *) { return {}; }
void SDL_UpdateGamepads(void) {}
bool SDL_Vulkan_CreateSurface(SDL_Window *, VkInstance, const struct VkAllocationCallbacks *, VkSurfaceKHR *) { return {}; }

} // extern "C"
