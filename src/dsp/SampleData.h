#pragma once

#include "HalfBand.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace uc
{

/** An immutable, decoded sample, plus octave-spaced low-passed copies of it.

    Squeezing a long window into a very short period means reading the audio many times faster
    than it was recorded. Reading from the copy that matches the speed keeps that alias-free.
*/
class SampleData
{
public:
    static constexpr int numChannels = 2;
    static constexpr int peakBlock = 64;

    struct Peak { float lo = 0.0f, hi = 0.0f; };

    /** Pass the same pointer twice for mono material. */
    SampleData (const float* left, const float* right, int numSamples, double rate)
        : sampleRate (rate), length (numSamples)
    {
        levels.push_back (makeLevel (length));

        for (int ch = 0; ch < numChannels; ++ch)
            std::copy_n (ch == 0 ? left : right, length, levels[0].audio[(size_t) ch].begin() + pad);

        while (levels.back().length > 32 && levels.size() < 16)
            levels.push_back (halve (levels.back()));

        buildPeaks();
    }

    int getLength() const noexcept          { return length; }
    double getSampleRate() const noexcept   { return sampleRate; }

    /** Picks the copy to read from when moving 'speed' source samples per output sample. */
    int levelForSpeed (double speed) const noexcept
    {
        if (speed <= 1.42)
            return 0;

        return std::min ((int) std::ceil (std::log2 (speed) - 0.5), (int) levels.size() - 1);
    }

    /** Cubic interpolated read of both channels. 'position' is always in samples of the original audio. */
    std::array<float, numChannels> read (int levelIndex, double position) const noexcept
    {
        const auto& level = levels[(size_t) std::min (levelIndex, (int) levels.size() - 1)];
        const auto p = position * level.scale;

        if (! (p > -1.0 && p < (double) level.length))
            return {};

        const auto index = (int) (p + 1.0) - 1; // Rounds down, as p is above -1.
        const auto t = (float) (p - index);

        const auto before = t * (t * (1.0f - 0.5f * t) - 0.5f);
        const auto after1 = t * (t * (2.0f - 1.5f * t) + 0.5f);
        const auto after2 = t * t * (0.5f * t - 0.5f);
        const auto here = 1.0f - before - after1 - after2;

        const auto channel = [&] (size_t ch)
        {
            const auto* s = level.audio[ch].data() + pad + index;
            return before * s[-1] + here * s[0] + after1 * s[1] + after2 * s[2];
        };

        return { channel (0), channel (1) };
    }

    /** Lowest and highest value (both channels) in a range, for drawing. */
    Peak getPeak (double from, double to) const noexcept
    {
        const auto first = std::clamp ((int) from, 0, length - 1);
        const auto last  = std::clamp ((int) std::ceil (to), first + 1, length);

        Peak result { 1.0e9f, -1.0e9f };
        const auto include = [&result] (float lo, float hi)
        {
            result.lo = std::min (result.lo, lo);
            result.hi = std::max (result.hi, hi);
        };

        if (last - first >= peakBlock * 4)
        {
            for (int b = first / peakBlock; b <= (last - 1) / peakBlock; ++b)
                include (peaks[(size_t) b].lo, peaks[(size_t) b].hi);
        }
        else
        {
            for (const auto& channel : levels[0].audio)
                for (int i = first; i < last; ++i)
                    include (channel[(size_t) (i + pad)], channel[(size_t) (i + pad)]);
        }

        return result;
    }

private:
    static constexpr int pad = 4; // Silent samples on both sides, so that read() needs no edge cases.

    struct Level
    {
        std::array<std::vector<float>, numChannels> audio;
        int length = 0;
        double scale = 1.0;
    };

    static Level makeLevel (int size)
    {
        Level l;
        l.length = size;

        for (auto& a : l.audio)
            a.assign ((size_t) (size + 2 * pad), 0.0f);

        return l;
    }

    static Level halve (const Level& in)
    {
        auto out = makeLevel ((in.length + 1) / 2);
        out.scale = in.scale * 0.5;

        for (size_t ch = 0; ch < out.audio.size(); ++ch)
            for (int n = 0; n < out.length; ++n)
                out.audio[ch][(size_t) (n + pad)] = HalfBand::apply ([&] (int offset)
                {
                    const auto i = 2 * n + offset;
                    return i >= 0 && i < in.length ? in.audio[ch][(size_t) (i + pad)] : 0.0f;
                });

        return out;
    }

    void buildPeaks()
    {
        peaks.resize ((size_t) ((length + peakBlock - 1) / peakBlock));

        for (size_t b = 0; b < peaks.size(); ++b)
        {
            Peak p { 1.0e9f, -1.0e9f };
            const auto end = std::min (length, ((int) b + 1) * peakBlock);

            for (const auto& channel : levels[0].audio)
                for (int i = (int) b * peakBlock; i < end; ++i)
                {
                    p.lo = std::min (p.lo, channel[(size_t) (i + pad)]);
                    p.hi = std::max (p.hi, channel[(size_t) (i + pad)]);
                }

            peaks[b] = p;
        }
    }

    std::vector<Level> levels;
    std::vector<Peak> peaks;
    double sampleRate;
    int length;
};

} // namespace uc
