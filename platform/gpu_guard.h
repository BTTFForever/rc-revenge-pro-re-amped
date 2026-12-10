// (Vulkan as the default, 2026-12-10; NOTES "Vulkan as the default") The slow-GPU guard of the enhanced native picture.
//
// The presenter draws every list the reader publishes. A GPU that needs longer than a frame for a list therefore falls
// behind (lists pile up and are drawn several a frame) instead of the frame rate dropping gently. The guard watches the
// GPU time of each frame with lists (the presenter's timestamps: the lists' time over their number, plus the host's own
// pass into the window) against the frame time at the window loop's frame cap, and when it is consistently over budget
// it steps the picture's cost down one step at a time: anti-aliasing 4x -> 2x -> FXAA -> off, then the render scale
// (the targets' size against the window) 1 -> 0.75 -> 0.5. When the GPU has had plenty of room for a while it steps back
// up one step, never above the player's settings: the Anti-aliasing setting is a ceiling, and settings.ini is never
// written. Every step is logged ([vk-guard]).
//
// Hysteresis: a step down needs 60% of a window over 90% of the budget (a window: 48 sampled frames, or at least 6 over
// half a second, so a GPU already far behind, a few frames a second, is still answered within seconds); a window whose
// median is over twice the budget steps down twice. A step up needs the 90th percentile of every window for upDelay
// seconds under 40% of the budget (a step up at most doubles the pixels drawn). upDelay starts at 10 s and doubles (to
// 320 s) each time a step down follows a step up within 30 s, so a GPU on the edge settles instead of oscillating.
// After any change samples are ignored for 36 frames, or 6 and a quarter of a second (the targets are made again after
// three frames asking, and timestamps come back two frames late).
//
// Switches: RC_VK_GPU_GUARD=0 turns it off (tests, measurements). RC_VK_GPU_GUARD_TEST_SLOW=<ms> (a test: a slower
// GPU) adds <ms> for every million pixels of the targets to each list's time, and makes the host loop wait that long for
// each list drawn, so the frame really takes that long and stepping down really helps. (A factor on the measured time
// was tried first: at a few frames a second this GPU clocks down and the measured times grow, so the fake fed itself.) The exact picture (RC_VK_RESOLUTION=native) is never
// guarded. Header only, no dependencies beyond the standard library: the host calls it from its present.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace rc::guard
{
    class GpuGuard
    {
    public:
        static constexpr int kAaOff = 0, kAaFxaa = 1, kAa2x = 2, kAa4x = 3; // ps2_host_display::AntiAliasing
        static constexpr int kScaleSteps = 3;
        static constexpr float kScales[kScaleSteps] = {1.0f, 0.75f, 0.5f};

        void configure(bool enabled, double slowMsPerMegapixel)
        {
            m_enabled = enabled;
            m_start = Clock::now();
            m_slow = slowMsPerMegapixel > 0.0 ? slowMsPerMegapixel : 0.0;
        }
        bool enabled() const { return m_enabled; }
        double slowMsPerMegapixel() const { return m_slow; }

        // The anti-aliasing to draw with this frame: the setting, or below it while the guard has stepped down.
        int antiAliasing(int setting)
        {
            noteSetting(setting);
            return std::min(setting, m_aaCap);
        }
        // The render scale to apply to the window's request (1 unless the guard stepped past anti-aliasing off).
        float scale() const { return kScales[m_scaleStep]; }

        // One frame's GPU sample (fresh: the presenter read a frame slot that had lists). budgetMs: the frame time at the
        // frame cap; targetPixels: the targets' size now. Returns the ms the host should wait to play a slower GPU
        // (RC_VK_GPU_GUARD_TEST_SLOW), else 0.
        double sample(bool fresh, double listsMs, uint32_t lists, double presentMs, double budgetMs, double targetPixels)
        {
            if (!m_enabled || !fresh || budgetMs <= 0.0)
                return 0.0;
            lists = std::max(1u, lists);
            const double extra = m_slow * targetPixels / 1e6; // a list's fake time
            const double cost = listsMs / lists + presentMs + extra;
            const double wait = extra * lists;
            ++m_samplesAll;
            m_sumAll += cost;
            const Clock::time_point now = Clock::now();
            if (m_settle)
            {
                --m_settle;
                if (m_settle && !(m_settle <= kSettleFrames - kSettleMin && seconds(m_changed, now) >= kSettleSeconds))
                    return wait;
                m_settle = 0;
                return wait;
            }
            if (m_window.empty())
                m_windowStart = now;
            m_window.push_back(cost);
            if (m_window.size() < kWindow && !(m_window.size() >= kWindowMin && seconds(m_windowStart, now) >= kWindowSeconds))
                return wait;
            evaluate(budgetMs);
            m_window.clear();
            return wait;
        }

        // The closing line.
        void report() const
        {
            if (!m_enabled)
                return;
            std::fprintf(stderr, "[vk-guard] %u step%s down, %u up; at exit anti-aliasing cap %s, render scale %.2f; %llu frames sampled, "
                                 "%.3f ms a frame on average%s\n",
                         m_downs, m_downs == 1u ? "" : "s", m_ups, aaName(m_aaCap), static_cast<double>(scale()),
                         static_cast<unsigned long long>(m_samplesAll), m_samplesAll ? m_sumAll / static_cast<double>(m_samplesAll) : 0.0,
                         m_slow > 0.0 ? " (RC_VK_GPU_GUARD_TEST_SLOW: the samples include the fake time)" : "");
        }

        static const char *aaName(int aa)
        {
            static const char *const kNames[4] = {"off", "FXAA", "2x", "4x"};
            return aa >= 0 && aa < 4 ? kNames[aa] : "?";
        }

    private:
        using Clock = std::chrono::steady_clock;
        static constexpr size_t kWindow = 48, kWindowMin = 6;
        static constexpr uint32_t kSettleFrames = 36, kSettleMin = 6;
        static constexpr double kWindowSeconds = 0.5, kSettleSeconds = 0.25, kSevere = 2.0;
        static double seconds(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }
        static constexpr double kOver = 0.90, kOverShare = 0.60, kRoom = 0.40, kOscillation = 30.0, kFirstUpDelay = 10.0, kMaxUpDelay = 320.0;

        bool m_enabled = false;
        double m_slow = 0.0;
        int m_setting = -1;
        int m_aaCap = kAa4x;  // the anti-aliasing cap (4x: none)
        int m_scaleStep = 0;  // index into kScales
        uint32_t m_settle = 0;
        Clock::time_point m_windowStart{}, m_changed{}, m_start{};
        double since() const { return seconds(m_start, Clock::now()); } // the log's time: seconds since the window opened
        std::vector<double> m_window;
        bool m_roomy = false;
        Clock::time_point m_roomySince{}, m_lastUp{};
        bool m_everUp = false, m_floorLogged = false;
        double m_upDelay = kFirstUpDelay;
        uint32_t m_downs = 0, m_ups = 0;
        uint64_t m_samplesAll = 0;
        double m_sumAll = 0.0;

        // A change of the player's setting starts the guard afresh from it (the new setting is the new ceiling).
        void noteSetting(int setting)
        {
            if (setting == m_setting)
                return;
            const bool first = m_setting < 0;
            if (!first && m_enabled && (m_aaCap < kAa4x || m_scaleStep))
                std::fprintf(stderr, "[vk-guard] %.1f s: anti-aliasing setting %s -> %s: the guard starts again from the setting\n", since(), aaName(m_setting), aaName(setting));
            m_setting = setting;
            m_aaCap = kAa4x;
            m_scaleStep = 0;
            m_upDelay = kFirstUpDelay;
            m_everUp = false;
            restart();
        }

        void restart()
        {
            m_settle = kSettleFrames;
            m_changed = Clock::now();
            m_window.clear();
            m_roomy = false;
        }

        int effectiveAa() const { return std::min(m_setting, m_aaCap); }

        std::string levelName() const
        {
            char text[96];
            std::snprintf(text, sizeof text, "anti-aliasing %s, render scale %.2f", aaName(effectiveAa()), static_cast<double>(scale()));
            return text;
        }

        void evaluate(double budget)
        {
            std::vector<double> sorted = m_window;
            std::sort(sorted.begin(), sorted.end());
            const double median = sorted[sorted.size() / 2], p90 = sorted[sorted.size() * 9 / 10];
            size_t over = 0;
            for (double v : m_window)
                over += v > budget * kOver ? 1u : 0u;
            const Clock::time_point now = Clock::now();
            if (static_cast<double>(over) >= kOverShare * static_cast<double>(m_window.size()))
            {
                m_roomy = false;
                const std::string before = levelName();
                const bool severe = median > kSevere * budget;
                if (!stepDown())
                {
                    if (!m_floorLogged)
                        std::fprintf(stderr, "[vk-guard] %.1f s: GPU over budget: %.2f ms a frame (median), %zu of %zu frames over %.2f ms, at the "
                                             "lowest step already (%s)\n", since(), median, over, m_window.size(), budget * kOver, levelName().c_str());
                    m_floorLogged = true;
                    return;
                }
                m_floorLogged = false;
                if (severe)
                    stepDown(); // far behind: a second step at once (nothing happens at the lowest step)
                ++m_downs;
                if (m_everUp && std::chrono::duration<double>(now - m_lastUp).count() < kOscillation)
                    m_upDelay = std::min(kMaxUpDelay, m_upDelay * 2.0);
                std::fprintf(stderr, "[vk-guard] %.1f s: GPU over budget: %.2f ms a frame (median; 90th percentile %.2f), %zu of %zu frames over "
                                     "%.2f ms (90%% of %.2f ms)%s: %s -> %s (the settings are unchanged; back up after %.0f s with room)\n",
                             since(), median, p90, over, m_window.size(), budget * kOver, budget, severe ? ", over twice the budget: two steps" : "",
                             before.c_str(), levelName().c_str(), m_upDelay);
                restart();
                return;
            }
            const bool below = effectiveAa() < m_setting || m_scaleStep > 0;
            if (!below || p90 >= budget * kRoom)
            {
                m_roomy = false;
                return;
            }
            if (!m_roomy)
            {
                m_roomy = true;
                m_roomySince = now;
                return;
            }
            if (std::chrono::duration<double>(now - m_roomySince).count() < m_upDelay)
                return;
            const std::string before = levelName();
            stepUp();
            ++m_ups;
            m_everUp = true;
            m_lastUp = now;
            std::fprintf(stderr, "[vk-guard] %.1f s: GPU with room for %.0f s: %.2f ms a frame (90th percentile %.2f, under %.2f ms, 40%% of "
                                 "%.2f ms): %s -> %s\n",
                         since(), m_upDelay, median, p90, budget * kRoom, budget, before.c_str(), levelName().c_str());
            restart();
        }

        bool stepDown()
        {
            const int aa = effectiveAa();
            if (aa > kAaOff)
            {
                m_aaCap = aa - 1;
                return true;
            }
            if (m_scaleStep + 1 < kScaleSteps)
            {
                ++m_scaleStep;
                return true;
            }
            return false;
        }

        void stepUp()
        {
            if (m_scaleStep > 0)
            {
                --m_scaleStep;
                return;
            }
            const int aa = effectiveAa() + 1;
            m_aaCap = aa >= m_setting ? kAa4x : aa;
        }
    };
}
