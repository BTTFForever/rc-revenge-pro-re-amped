#pragma once

// Binaural (VR_DESIGN.md, "Sound around the player"): the sounds that have a place in the world, played for headphones as the
// two ears would hear them from there. A sound's own samples come from the mixer apart from the rest (Spu2Mixer::setApart);
// each ear gets them later the farther it is from the sound, through a filter measured on a dummy head (hrtf_kemar.inc).
// Not thread-safe: the caller holds the audio lock.

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace rc::audio
{
    class Spu2Mixer;

    // Where the sounds are, as the game last said (each of its sound frames).
    struct SpatialScene
    {
        static constexpr uint32_t kVoices = 48u; // core * 24 + voice
        struct Source
        {
            bool placed = false;
            uint32_t serial = 0u; // another number: another sound
            float at[3] = {};     // from the game's camera, in its axes (right, up, ahead), in game units
        };
        bool on = false;
        std::array<Source, kVoices> source{};
    };
    // The player's head in the game camera's axes: its own axes (right, up, ahead) as rows, its place in game units.
    struct SpatialHead
    {
        float axis[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
        float at[3] = {};
    };

    class Binaural
    {
    public:
        static constexpr size_t kMaxFrames = 240u;
        // Adds the placed sounds of the mixer's last render (at most kMaxFrames) to its output.
        void mix(const Spu2Mixer &mixer, const SpatialScene &scene, const SpatialHead &head, int16_t *out, size_t frames);
        [[nodiscard]] uint32_t playing() const noexcept { return m_playing; } // the sounds heard in the last mix

    private:
        static constexpr size_t kTaps = 64u, kLine = 512u; // the filter; the sound's last samples (a power of two)
        struct Ear
        {
            alignas(32) std::array<float, kTaps> filter{}; // backwards in time
            float delay = 0.0f;
        };
        struct Voice
        {
            bool started = false;
            uint32_t serial = 0u;
            size_t quiet = 0u; // samples since its last sound
            std::array<Ear, 2> ear{};
            std::array<float, kLine> line{};
            std::array<std::array<float, kTaps>, 2> delayed{}; // each ear's last samples, delayed, before its filter
            size_t head = 0u;
        };
        static void aim(const float *direction, std::array<Ear, 2> &ear);

        std::array<std::unique_ptr<Voice>, SpatialScene::kVoices> m_voices;
        uint32_t m_playing = 0u;
    };
}
