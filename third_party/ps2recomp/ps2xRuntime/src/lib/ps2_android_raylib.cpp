// RC: raylib on Android. The app's window, input and sound are SDL3's (platform/vk_host.cpp, audio/native_sound.cpp), so
// raylib's own window, which would need an Android activity of its own, is left out: these stand in for the functions
// the runtime's desktop window loop, overlay and old sound path mention. They report no window and no sound device and do
// nothing else; the header still gives the types and key codes.
#include "raylib.h"

extern "C" {

void BeginDrawing(void) {}
void ClearBackground(Color) {}
void CloseAudioDevice(void) {}
void CloseWindow(void) {}
void DisableCursor(void) {}
void DrawLine(int, int, int, int, Color) {}
void DrawRectangle(int, int, int, int, Color) {}
void DrawRectangleRec(Rectangle, Color) {}
void DrawText(const char *, int, int, int, Color) {}
void DrawTexturePro(Texture2D, Rectangle, Rectangle, Vector2, float, Color) {}
void DrawTriangle(Vector2, Vector2, Vector2, Color) {}
void EnableCursor(void) {}
void EndDrawing(void) {}
bool ExportImage(Image, const char *) { return {}; }
Color Fade(Color, float) { return {}; }
Image GenImageColor(int, int, Color) { return {}; }
int GetCurrentMonitor(void) { return {}; }
float GetFrameTime(void) { return {}; }
int GetMonitorHeight(int) { return {}; }
Vector2 GetMonitorPosition(int) { return {}; }
int GetMonitorRefreshRate(int) { return {}; }
int GetMonitorWidth(int) { return {}; }
Vector2 GetMouseDelta(void) { return {}; }
int GetRenderHeight(void) { return {}; }
int GetRenderWidth(void) { return {}; }
int GetScreenHeight(void) { return {}; }
int GetScreenWidth(void) { return {}; }
double GetTime(void) { return {}; }
void HideCursor(void) {}
void InitAudioDevice(void) {}
void InitWindow(int, int, const char *) {}
bool IsAudioDeviceReady(void) { return {}; }
bool IsCursorHidden(void) { return {}; }
bool IsKeyDown(int) { return {}; }
bool IsKeyPressed(int) { return {}; }
bool IsMouseButtonDown(int) { return {}; }
bool IsMouseButtonPressed(int) { return {}; }
bool IsSoundPlaying(Sound) { return {}; }
bool IsWindowFocused(void) { return {}; }
bool IsWindowMaximized(void) { return {}; }
bool IsWindowMinimized(void) { return {}; }
bool IsWindowReady(void) { return {}; }
bool IsWindowState(unsigned int) { return {}; }
AudioStream LoadAudioStream(unsigned int, unsigned int, unsigned int) { return {}; }
Image LoadImageFromScreen(void) { return {}; }
Sound LoadSoundFromWave(Wave) { return {}; }
Texture2D LoadTextureFromImage(Image) { return {}; }
Wave LoadWaveFromMemory(const char *, const unsigned char *, int) { return {}; }
void MaximizeWindow(void) {}
int MeasureText(const char *, int) { return {}; }
void PlayAudioStream(AudioStream) {}
void PlaySound(Sound) {}
void PollInputEvents(void) {}
void RestoreWindow(void) {}
void SetAudioStreamBufferSizeDefault(int) {}
void SetAudioStreamCallback(AudioStream, AudioCallback) {}
void SetConfigFlags(unsigned int) {}
void SetExitKey(int) {}
void SetMasterVolume(float) {}
void SetSoundPitch(Sound, float) {}
void SetSoundVolume(Sound, float) {}
void SetTargetFPS(int) {}
void SetTextureFilter(Texture2D, int) {}
void SetWindowPosition(int, int) {}
void SetWindowSize(int, int) {}
void ShowCursor(void) {}
void StopAudioStream(AudioStream) {}
void StopSound(Sound) {}
void ToggleBorderlessWindowed(void) {}
void ToggleFullscreen(void) {}
void UnloadAudioStream(AudioStream) {}
void UnloadImage(Image) {}
void UnloadSound(Sound) {}
void UnloadTexture(Texture2D) {}
void UnloadWave(Wave) {}
void UpdateTexture(Texture2D, const void *) {}
void WaitTime(double) {}
bool WindowShouldClose(void) { return true; }

// raylib's GLFW, as ps2_runtime.cpp declares it.
struct GLFWmonitor;
struct GLFWvidmode;
void rlDrawRenderBatchActive(void) {}
void glfwSwapInterval(int) {}
int glfwExtensionSupported(const char *) { return 0; }
GLFWmonitor **glfwGetMonitors(int *count) { *count = 0; return nullptr; }
const GLFWvidmode *glfwGetVideoModes(GLFWmonitor *, int *count) { *count = 0; return nullptr; }

} // extern "C"
