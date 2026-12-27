#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

/** Parameter ids. They are stored in the users' projects, so never rename one. */
namespace id
{
    inline constexpr auto mode        = "mode";
    inline constexpr auto source      = "source";
    inline constexpr auto frequency   = "frequency";
    inline constexpr auto division    = "division";
    inline constexpr auto feel        = "feel";
    inline constexpr auto multiply    = "multiply";
    inline constexpr auto bpm         = "bpm";
    inline constexpr auto projectBpm  = "projectBpm";
    inline constexpr auto gridLock    = "gridLock";
    inline constexpr auto tune        = "tune";
    inline constexpr auto fine        = "fine";
    inline constexpr auto start       = "start";
    inline constexpr auto length      = "length";
    inline constexpr auto fade        = "fade";
    inline constexpr auto formant     = "formant";
    inline constexpr auto reverse     = "reverse";
    inline constexpr auto voiceMode   = "voiceMode";
    inline constexpr auto glideMode   = "glideMode";
    inline constexpr auto glideTime   = "glideTime";
    inline constexpr auto bendRange   = "bendRange";
    inline constexpr auto mpe         = "mpe";
    inline constexpr auto vibRate     = "vibRate";
    inline constexpr auto vibDepth    = "vibDepth";
    inline constexpr auto vibFade     = "vibFade";
    inline constexpr auto wheelDepth  = "wheelDepth";
    inline constexpr auto attack      = "attack";
    inline constexpr auto decay       = "decay";
    inline constexpr auto sustain     = "sustain";
    inline constexpr auto release     = "release";
    inline constexpr auto velocity    = "velocity";
    inline constexpr auto gain        = "gain";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** "440.0 Hz (A4)" */
juce::String describeFrequency (double hz);

/** Reads "440", "1.2k", "440 Hz" or a note name such as "A4" or "Bb2". Returns 0 if it is neither. */
double parseFrequency (const juce::String& text);

/** Where the repetition rate comes from. Matches the choices of the "source" parameter. */
enum class FrequencySource { note, manual, sync };

struct Tempo
{
    double bpm = 120.0;          // Quarter notes per minute, as hosts report it.
    double quartersPerBar = 4.0;
};

/** Reads all the parameters at once. Safe to call from the audio thread. */
class ParameterReader
{
public:
    explicit ParameterReader (juce::AudioProcessorValueTreeState&);
    uc::Settings read (Tempo) const noexcept;

    bool followsProjectTempo() const noexcept   { return projectBpm->load() >= 0.5f; }
    double getOwnBpm() const noexcept           { return bpm->load(); }

    /** True when the repetitions should follow the song position. */
    bool isGridLocked() const noexcept
    {
        return gridLock->load() >= 0.5f && (FrequencySource) (int) source->load() == FrequencySource::sync;
    }


private:
    using Value = const std::atomic<float>*;
    Value mode, source, frequency, division, feel, multiply,
          bpm, projectBpm, gridLock, tune, fine, start, length, fade, formant, reverse,
          voiceMode, glideMode, glideTime, bendRange, mpe,
          vibRate, vibDepth, vibFade, wheelDepth,
          attack, decay, sustain, release, velocity, gain;
};
