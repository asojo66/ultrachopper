#pragma once

#include "SampleData.h"

namespace uc
{

enum class ChopMode
{
    cut,      // Each repetition interrupts the previous one, like retriggering a sampler.
    overlap,  // Each repetition rings to the end of the window on top of the next ones.
    fit       // The window is squeezed or stretched to last exactly one repetition.
};

struct ChopSettings
{
    ChopMode mode = ChopMode::cut;
    double start = 0.0;    // Window start, in source samples.
    double length = 1.0;   // Window length, in source samples.
    double speed = 1.0;    // Source samples per output sample (not used by 'fit').
    float fade = 0.0f;     // 0..1, how much of each repetition is spent fading in and out.
    bool reverse = false;
};

/** Repeats a window of a sample at an arbitrary, continuously variable rate.

    Repetitions start between output samples, at the exact fractional position, so pitch is
    accurate at any frequency. Every jump this causes is smoothed with a PolyBLEP step, which
    removes most of the aliasing. That takes one sample of delay.
*/
class ChopOscillator
{
public:
    using Frame = std::array<float, 2>;
    static constexpr int maxOverlap = 32;

    void restart() noexcept
    {
        for (auto& g : grains)
            g.active = false;

        phase = 1.0; // The next sample starts a repetition.
        jumping = false;
        pending = {};
    }

    /** Continues from another point of the repetition (0..1), as if it had been running all along. */
    void jumpTo (double newPhase) noexcept
    {
        phase = newPhase;
        jumping = true;
    }

    double getPhase() const noexcept { return phase; }

    /** 'increment' is repetitions per output sample, and must be below 0.5. */
    Frame process (const SampleData& sample, const ChopSettings& s, double increment) noexcept
    {
        Frame before {}, now {}; // PolyBLEP corrections for the previous and the current sample.

        const auto addStep = [&] (const Frame& height, double age)
        {
            const auto a = (float) std::clamp (age, 0.0, 1.0);

            for (size_t ch = 0; ch < 2; ++ch)
            {
                before[ch] += height[ch] * 0.5f * a * a;
                now[ch]    -= height[ch] * 0.5f * (1.0f - a) * (1.0f - a);
            }
        };

        phase += increment;

        for (auto& g : grains)
        {
            if (! g.active)
                continue;

            if (g.mode == ChopMode::fit)
            {
                g.offset = std::clamp (phase, 0.0, 1.0) * g.length;
                continue;
            }

            g.offset += s.speed;

            if (g.offset >= g.length)
            {
                addStep (scaled (render (sample, g, g.length, 1.0), -1.0f), (g.offset - g.length) / s.speed);
                g.active = false;
            }
        }

        if (phase >= 1.0 || jumping)
        {
            phase -= std::floor (phase);
            const auto elapsed = phase / increment;    // Samples since the repetition began...
            const auto age = std::min (elapsed, 1.0);  // ...and since we switched to it.
            jumping = false;

            for (auto& g : grains)
            {
                if (g.active && ! (g.mode == ChopMode::overlap && s.mode == ChopMode::overlap))
                {
                    const auto end = g.mode == ChopMode::fit ? g.length : std::max (0.0, g.offset - age * s.speed);
                    addStep (scaled (render (sample, g, end, g.mode == ChopMode::overlap ? 0.0 : 1.0), -1.0f), age);
                    g.active = false;
                }
            }

            auto& g = findSlot();

            if (g.active)
                addStep (scaled (render (sample, g, g.offset, 0.0), -1.0f), age);

            startGrain (g, sample, s, increment, elapsed);

            if (g.offset - age * s.speed < g.length || g.mode == ChopMode::fit)
            {
                const auto speed = g.mode == ChopMode::fit ? g.length * increment : s.speed;
                addStep (render (sample, g, std::max (0.0, g.offset - age * speed),
                                 g.mode == ChopMode::cut ? std::max (0.0, phase - age * increment) : 0.0), age);
            }
            else
            {
                g.active = false; // The window was already over.
            }
        }

        for (const auto& g : grains)
        {
            if (g.active)
            {
                const auto v = render (sample, g, g.offset, g.mode == ChopMode::cut ? phase : 0.0);
                now[0] += v[0];
                now[1] += v[1];
            }
        }

        const Frame out { pending[0] + before[0], pending[1] + before[1] };
        pending = now;
        return out;
    }

private:
    struct Grain
    {
        bool active = false, reverse = false;
        ChopMode mode = ChopMode::cut;
        int level = 0;
        double start = 0.0, window = 0.0; // The chosen window.
        double length = 0.0;              // How much of it gets played.
        double offset = 0.0;              // How much has been played.
        float fade = 0.0f, gain = 1.0f;
    };

    static Frame scaled (Frame f, float gain) noexcept { return { f[0] * gain, f[1] * gain }; }

    void startGrain (Grain& g, const SampleData& sample, const ChopSettings& s, double increment, double elapsed) noexcept
    {
        const auto fit = s.mode == ChopMode::fit;
        const auto speed = fit ? s.length * increment : s.speed;

        g.active = true;
        g.reverse = s.reverse;
        g.mode = s.mode;
        g.level = sample.levelForSpeed (speed);
        g.start = s.start;
        g.window = g.length = s.length;
        g.offset = elapsed * speed;
        g.fade = s.fade;
        g.gain = 1.0f;

        if (s.mode == ChopMode::overlap)
        {
            const auto sourcePerPeriod = speed / increment;
            g.length = std::min (s.length, maxOverlap * sourcePerPeriod);
            g.gain = (float) (1.0 / std::sqrt (std::max (1.0, g.length / sourcePerPeriod)));
        }

        // A fade shorter than the PolyBLEP step would be a jump that nothing smooths, so
        // leave those edges hard and let the step deal with them.
        const auto heardSamples = std::min (g.length / speed, s.mode == ChopMode::overlap ? 1.0e9 : 1.0 / increment);

        if (0.5 * s.fade * heardSamples < 2.0)
            g.fade = 0.0f;
    }

    /** 'progress' is how far through the repetition we are, for grains that get cut by the next one. */
    static Frame render (const SampleData& sample, const Grain& g, double offset, double progress) noexcept
    {
        const auto gain = g.gain * envelope (std::max (progress, offset / g.length), g.fade);

        if (gain == 0.0f)
            return {};

        return scaled (sample.read (g.level, g.start + (g.reverse ? g.window - offset : offset)), gain);
    }

    static float envelope (double x, float fade) noexcept
    {
        if (fade <= 0.0f)
            return 1.0f;

        const auto edge = (float) (2.0 * std::min (x, 1.0 - x)) / fade;

        if (edge >= 1.0f)  return 1.0f;
        if (edge <= 0.0f)  return 0.0f;

        return edge * edge * (3.0f - 2.0f * edge);
    }

    Grain& findSlot() noexcept
    {
        auto* oldest = &grains[0];

        for (auto& g : grains)
        {
            if (! g.active)
                return g;

            if (g.offset > oldest->offset)
                oldest = &g;
        }

        return *oldest;
    }

    std::array<Grain, maxOverlap + 8> grains;
    double phase = 1.0;
    bool jumping = false;
    Frame pending {};
};

} // namespace uc
