#pragma once

// RC_WHOLE_PIXELS=1 (a switch to compare): things that move keep the steps the PS2 drew them in (a 3D line's ends at whole
// pixels, 3 by 4.5 pixels of a 1080-line window). Without it, the default, Vulkan draws them where they were computed
// (NOTES.md "Moving things at whole PS2 pixels"). No dependencies, C++17.

#include <cstdlib>

namespace rc::rd
{
    inline bool wholePixels()
    {
        static const bool whole = []
        {
            const char *v = std::getenv("RC_WHOLE_PIXELS");
            return v && v[0] == '1' && !v[1];
        }();
        return whole;
    }
}
