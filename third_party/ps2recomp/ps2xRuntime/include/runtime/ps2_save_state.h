#pragma once

#include "ps2x/state_io.h"

#include <filesystem>
#include <functional>
#include <string>

// RC: defined only when the runtime is built with PS2X_SAVE_STATES (the game's RC_SAVE_STATES, OFF in the releases).
namespace ps2x::savestate
{
    using SaveFn = std::function<void(ps2x::state::Writer &)>;
    using LoadFn = std::function<void(ps2x::state::Reader &)>;

    void registerExtension(std::string name, SaveFn save, LoadFn load);

    void setQuickSlotPath(std::filesystem::path path);
    [[nodiscard]] std::filesystem::path quickSlotPath();
    void requestSave(std::filesystem::path path);
    void requestLoad(std::filesystem::path path);
    void requestQuickSave();
    void requestQuickLoad();

    [[nodiscard]] bool overlayMessage(std::string &text, float &alpha);
}
