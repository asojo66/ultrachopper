#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace uc
{

/** A symmetric low-pass at a quarter of the sample rate, used before dropping every second sample. */
struct HalfBand
{
    static constexpr int reach = 31; // Samples needed on each side of the centre.

    /** 'at (offset)' returns the input at an offset from the centre, between -reach and reach. */
    template <typename Function>
    static float apply (Function&& at) noexcept
    {
        auto sum = taps[0] * at (0);

        for (int i = 1; i <= reach; i += 2) // All the other even taps are zero.
            sum += taps[(size_t) i] * (at (-i) + at (i));

        return sum;
    }

private:
    static std::array<float, reach + 1> design() noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        std::array<float, reach + 1> result {};
        double sum = 0.0;

        for (int i = 0; i <= reach; ++i)
        {
            const auto sinc = i == 0 ? 0.5 : (i % 2 == 0 ? 0.0 : std::sin (pi * i * 0.5) / (pi * i));
            const auto x = pi * i / (reach + 1);
            const auto tap = sinc * (0.42 + 0.5 * std::cos (x) + 0.08 * std::cos (2.0 * x));
            result[(size_t) i] = (float) tap;
            sum += tap * (i == 0 ? 1.0 : 2.0);
        }

        for (auto& t : result)
            t = (float) (t / sum);

        return result;
    }

    static inline const std::array<float, reach + 1> taps = design();
};

/** Halves the sample rate of a stream that arrives in blocks. Delays it by 'reach' input samples. */
template <int maxOutput>
class Decimator
{
public:
    void reset() noexcept { buffer.fill (0.0f); }

    /** Write 2 * numOutput samples here, then call process(). */
    float* getInput() noexcept { return buffer.data() + history; }

    void process (float* output, int numOutput) noexcept
    {
        for (int i = 0; i < numOutput; ++i)
        {
            const auto* centre = buffer.data() + HalfBand::reach + 2 * i;
            output[i] += HalfBand::apply ([centre] (int offset) { return centre[offset]; });
        }

        for (int i = 0; i < history; ++i)
            buffer[(size_t) i] = buffer[(size_t) (i + 2 * numOutput)];
    }

private:
    static constexpr int history = 2 * HalfBand::reach;
    std::array<float, (size_t) (history + 2 * maxOutput)> buffer {};
};

} // namespace uc
