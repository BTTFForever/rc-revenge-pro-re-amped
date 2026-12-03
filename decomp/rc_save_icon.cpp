// The game's memory card icon as the window's icon: decoded and drawn from the player's own disc, never shipped. See
// rc_save_icon.h.
#include "rc_decomp.h"
#include "rc_save_icon.h"
#include "rc_save_icon_draw.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace rc::saveIcon {

void (*applyWindowIcon)(const char *path) = nullptr;

namespace {

constexpr const char *kIconFile = "icon.ico";

std::vector<uint8_t> readFile(const char *path)
{
    std::vector<uint8_t> b;
    if (std::FILE *f = std::fopen(path, "rb"))
    {
        uint8_t chunk[16384];
        for (size_t n; (n = std::fread(chunk, 1, sizeof chunk, f)) > 0;)
            b.insert(b.end(), chunk, chunk + n);
        std::fclose(f);
    }
    return b;
}

} // namespace

void capture()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    // The game save icon (the first of the three the load/save code is handed; the other two are the same van in
    // livelier poses, and iconSize2G's is the track save's).
    const uint32_t data = *static_cast<uint32_t *>(guest_host(sym::loadSaveVarG + 0x100u));
    const uint32_t size = *static_cast<uint32_t *>(guest_host(sym::iconSize1G));
    if (data == 0u || size < 20u || size > 0x40000u)
        return;
    std::vector<uint8_t> bytes(size);
    std::memcpy(bytes.data(), guest_host(data), size);
    draw::Model model;
    if (!draw::decode(bytes, model, 0))
        return;
    // Its resting pose from the front three-quarters, a little above, at the sizes Windows asks for.
    draw::View view;
    view.yaw = 30.0f;
    view.pitch = 15.0f;
    std::vector<std::pair<int, std::vector<uint8_t>>> images;
    for (const int s : {16, 24, 32, 48, 64, 256})
        images.emplace_back(s, draw::png(draw::render(model, s, view), s, s));
    const std::vector<uint8_t> ico = draw::ico(images);
    if (readFile(kIconFile) != ico)
    {
        if (std::FILE *f = std::fopen(kIconFile, "wb"))
        {
            const bool ok = std::fwrite(ico.data(), 1, ico.size(), f) == ico.size();
            if (std::fclose(f) != 0 || !ok)
                std::remove(kIconFile);
        }
    }
    if (applyWindowIcon)
        applyWindowIcon(kIconFile);
}

} // namespace rc::saveIcon
