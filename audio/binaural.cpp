#include "binaural.h"

#include "spu2_mixer.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rc::audio
{
    namespace
    {
        constexpr int kAzimuths = 72, kElevations = 14; // by 5 and 10 degrees, from -40 up
        constexpr int16_t kFilters[kElevations * kAzimuths * 64] = {
#include "hrtf_kemar.inc"
        };
        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr float kHeadDelay = 0.0875f / 343.0f * 48000.0f; // a head's radius, in samples of sound's way
        constexpr float kLeastDelay = 2.0f;                       // room for the interpolation

        // The left ear's filter towards (azimuth to the right, elevation), in radians, between the four nearest of the grid.
        void leftFilter(float azimuth, float elevation, float *out)
        {
            const float e = std::clamp((elevation * 180.0f / kPi + 40.0f) / 10.0f, 0.0f, static_cast<float>(kElevations - 1));
            float a = azimuth * 180.0f / kPi / 5.0f;
            a -= std::floor(a / kAzimuths) * kAzimuths;
            const int e0 = std::min(static_cast<int>(e), kElevations - 2), a0 = static_cast<int>(a) % kAzimuths, a1 = (a0 + 1) % kAzimuths;
            const float ef = e - static_cast<float>(e0), af = a - std::floor(a);
            const int16_t *f[4] = {kFilters + (e0 * kAzimuths + a0) * 64, kFilters + (e0 * kAzimuths + a1) * 64, kFilters + ((e0 + 1) * kAzimuths + a0) * 64,
                                   kFilters + ((e0 + 1) * kAzimuths + a1) * 64};
            const float w[4] = {(1.0f - ef) * (1.0f - af), (1.0f - ef) * af, ef * (1.0f - af), ef * af};
            for (int i = 0; i < 64; ++i)
                out[63 - i] = (w[0] * f[0][i] + w[1] * f[1][i] + w[2] * f[2][i] + w[3] * f[3][i]) * (1.0f / 8192.0f);
        }
        // How much later than the head's middle an ear hears it (its way round a ball), by the sine towards that ear.
        float earDelay(float towards)
        {
            const float angle = std::acos(std::clamp(towards, -1.0f, 1.0f));
            return kLeastDelay + kHeadDelay * (1.0f + (angle < kPi * 0.5f ? -std::cos(angle) : angle - kPi * 0.5f));
        }
    }

    // direction: a unit vector in the head's axes.
    void Binaural::aim(const float *direction, std::array<Ear, 2> &ear)
    {
        const float azimuth = std::atan2(direction[0], direction[2]), elevation = std::asin(std::clamp(direction[1], -1.0f, 1.0f));
        leftFilter(azimuth, elevation, ear[0].filter.data());
        leftFilter(-azimuth, elevation, ear[1].filter.data()); // the head is the same on both sides
        ear[0].delay = earDelay(-direction[0]);
        ear[1].delay = earDelay(direction[0]);
    }

    void Binaural::mix(const Spu2Mixer &mixer, const SpatialScene &scene, const SpatialHead &head, int16_t *out, size_t frames)
    {
        frames = std::min(frames, kMaxFrames);
        m_playing = 0u;
        std::array<std::array<float, kMaxFrames>, 2> sum{};
        for (uint32_t v = 0u; v < SpatialScene::kVoices; ++v)
        {
            const SpatialScene::Source &source = scene.source[v];
            const float *in = mixer.apart(v);
            if (!source.placed || !in)
            {
                if (m_voices[v])
                    m_voices[v]->started = false;
                continue;
            }
            if (!m_voices[v])
                m_voices[v] = std::make_unique<Voice>();
            Voice &voice = *m_voices[v];
            if (!voice.started || voice.serial != source.serial)
            {
                voice.line.fill(0.0f);
                voice.delayed = {};
                voice.started = false;
                voice.serial = source.serial;
                voice.quiet = kLine;
            }
            bool sounds = false;
            for (size_t f = 0u; f < frames && !sounds; ++f)
                sounds = in[f] != 0.0f;
            voice.quiet = sounds ? 0u : voice.quiet + frames;
            if (voice.quiet > kLine) // and nothing of it is left in the filters
            {
                voice.started = false;
                continue;
            }
            ++m_playing;

            std::array<Ear, 2> next;
            float to[3], direction[3];
            for (int i = 0; i < 3; ++i)
                to[i] = source.at[i] - head.at[i];
            const float length = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
            for (int i = 0; i < 3; ++i)
                direction[i] = length > 0.01f ? (head.axis[i][0] * to[0] + head.axis[i][1] * to[1] + head.axis[i][2] * to[2]) / length : i == 2 ? 1.0f : 0.0f;
            aim(direction, next);
            if (!voice.started)
            {
                voice.ear = next;
                voice.started = true;
            }

            for (size_t f = 0u; f < frames; ++f)
                voice.line[(voice.head + f) & (kLine - 1u)] = in[f];
            const float step = 1.0f / static_cast<float>(frames);
            for (size_t e = 0u; e < 2u; ++e)
            {
                const Ear &from = voice.ear[e], &till = next[e];
                std::array<float, kTaps + kMaxFrames> x;
                std::copy(voice.delayed[e].begin(), voice.delayed[e].end(), x.begin());
                for (size_t f = 0u; f < frames; ++f)
                {
                    // The delay glides over the render; between samples, a cubic through the four around.
                    const float delay = from.delay + (till.delay - from.delay) * static_cast<float>(f + 1u) * step;
                    const size_t whole = static_cast<size_t>(delay);
                    const float t = delay - static_cast<float>(whole);
                    const size_t at = voice.head + f + kLine - whole;
                    const auto s = [&](size_t back) { return voice.line[(at + 1u - back) & (kLine - 1u)]; }; // 0: one later
                    const float a = s(0u), b = s(1u), c = s(2u), d = s(3u);
                    x[kTaps + f] = b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
                }
                for (size_t f = 0u; f < frames; ++f)
                {
                    const float *p = x.data() + f + 1u;
                    float y0 = 0.0f, y1 = 0.0f;
                    for (size_t i = 0u; i < kTaps; ++i)
                    {
                        y0 += from.filter[i] * p[i];
                        y1 += till.filter[i] * p[i];
                    }
                    sum[e][f] += y0 + (y1 - y0) * static_cast<float>(f + 1u) * step;
                }
                std::copy(x.begin() + static_cast<std::ptrdiff_t>(frames), x.begin() + static_cast<std::ptrdiff_t>(frames + kTaps), voice.delayed[e].begin());
            }
            voice.ear = next;
            voice.head = (voice.head + frames) & (kLine - 1u);
        }
        if (!m_playing)
            return;
        for (size_t f = 0u; f < frames; ++f)
            for (size_t e = 0u; e < 2u; ++e)
                out[f * 2u + e] = static_cast<int16_t>(std::clamp(static_cast<float>(out[f * 2u + e]) + sum[e][f], -32768.0f, 32767.0f));
    }
}
