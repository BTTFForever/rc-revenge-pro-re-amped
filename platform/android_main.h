#pragma once
// The Android app's native entry (platform/android_main.cpp).
#include <cstdint>

namespace rc_android
{
    // The library's build id (the linker's --build-id) as two numbers: it names the pipeline cache's file, one a build.
    void buildId(uint32_t &a, uint32_t &b);
}
