#include "Parameters.h"

namespace
{
    using FloatRange = juce::NormalisableRange<float>;

    FloatRange logRange (float low, float high)
    {
        return { low, high,
                 [] (float lo, float hi, float x) { return lo * std::pow (hi / lo, x); },
                 [] (float lo, float hi, float v) { return std::log (v / lo) / std::log (hi / lo); },
                 [] (float lo, float hi, float v) { return juce::jlimit (lo, hi, v); } };
    }

    /** Fine control near zero, for times and depths that can also be exactly zero. */
    FloatRange fromZero (float high, float centre)
    {
        FloatRange r { 0.0f, high };
        r.setSkewForCentre (centre);
        return r;
    }

    juce::String secondsToText (float s, int)
    {
        return s < 1.0f ? juce::String (s * 1000.0f, s < 0.1f ? 1 : 0) + " ms"
                        : juce::String (s, 2) + " s";
    }

    float textToSeconds (const juce::String& text)
    {
        const auto isSeconds = text.containsIgnoreCase ("s") && ! text.containsIgnoreCase ("ms");
        return text.getFloatValue() * (isSeconds ? 1.0f : 0.001f);
    }

    auto withUnit (int decimals, juce::String unit)
    {
        return [=] (float v, int) { return juce::String (v, decimals) + unit; };
    }

    juce::String percentToText (float v, int)      { return juce::String (v * 100.0f, 1) + " %"; }
    float textToPercent (const juce::String& text) { return text.getFloatValue() * 0.01f; }

    /** Starts at the second character: "#4", "b2", "3"... */
    int parseAccidentalAndOctave (const juce::String& text, int pitchClass)
    {
        auto rest = text.substring (1);

        if (rest.startsWithChar ('#'))       { ++pitchClass; rest = rest.substring (1); }
        else if (rest.startsWithIgnoreCase ("b")) { --pitchClass; rest = rest.substring (1); }

        if (rest.isEmpty() || ! rest.containsOnly ("-0123456789"))
            return -1;

        return pitchClass + 12 * (rest.getIntValue() + 1);
    }
}

namespace
{
/** The choices of the "division" parameter: bars first, then fractions of a whole note. */
namespace divisions
{
    constexpr int numBarSizes = 4;    // 8, 4, 2 and 1 bars
    constexpr int numFractions = 11;  // 1/2 to 1/2048
    constexpr int sixteenth = numBarSizes + 3;

    juce::StringArray getNames()
    {
        juce::StringArray names { "8 bars", "4 bars", "2 bars", "1 bar" };

        for (int i = 1; i <= numFractions; ++i)
            names.add ("1/" + juce::String (1 << i));

        return names;
    }

    double toQuarters (int index, double quartersPerBar) noexcept
    {
        return index < numBarSizes ? quartersPerBar * (8 >> index)
                                   : 4.0 / (2 << (index - numBarSizes));
    }
}
}

juce::String describeFrequency (double hz)
{
    const auto decimals = hz < 10.0 ? 2 : (hz < 1000.0 ? 1 : 0);
    const auto note = juce::roundToInt (uc::hzToNote (hz));
    auto text = juce::String (hz, decimals) + " Hz";

    if (note >= 0 && note < 128)
        text << " (" << juce::MidiMessage::getMidiNoteName (note, true, true, 4) << ")";

    return text;
}

double parseFrequency (const juce::String& input)
{
    const auto text = input.trim();

    if (text.isEmpty())
        return 0.0;

    // Semitones above C for the letters A to G.
    constexpr int pitchClasses[] { 9, 11, 0, 2, 4, 5, 7 };
    const auto letter = juce::CharacterFunctions::toUpperCase (text[0]);

    if (letter >= 'A' && letter <= 'G')
    {
        const auto note = parseAccidentalAndOctave (text, pitchClasses[letter - 'A']);
        return note >= 0 ? uc::noteToHz (note) : 0.0;
    }

    const auto number = text.initialSectionContainingOnly ("0123456789.,");
    const auto isKilo = text.substring (number.length()).trimStart().startsWithIgnoreCase ("k");
    return number.replaceCharacter (',', '.').getDoubleValue() * (isKilo ? 1000.0 : 1.0);
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using namespace juce;
    using FloatAttributes = AudioParameterFloatAttributes;

    AudioProcessorValueTreeState::ParameterLayout layout;

    const auto add = [&layout] (const char* paramID, const char* name, FloatRange range, float initial, FloatAttributes attributes)
    {
        layout.add (std::make_unique<AudioParameterFloat> (ParameterID { paramID, 1 }, name, range, initial, attributes));
    };

    const auto addChoice = [&layout] (const char* paramID, const char* name, StringArray options, int initial = 0)
    {
        layout.add (std::make_unique<AudioParameterChoice> (ParameterID { paramID, 1 }, name, options, initial));
    };

    const auto addSwitch = [&layout] (const char* paramID, const char* name, bool initial = false)
    {
        layout.add (std::make_unique<AudioParameterBool> (ParameterID { paramID, 1 }, name, initial));
    };

    const auto unit = [] (int decimals, const char* suffix)
    {
        return FloatAttributes().withStringFromValueFunction (withUnit (decimals, suffix));
    };

    const auto seconds = FloatAttributes().withStringFromValueFunction (secondsToText).withValueFromStringFunction (textToSeconds);
    const auto percent = FloatAttributes().withStringFromValueFunction (percentToText).withValueFromStringFunction (textToPercent);
    const auto hertz   = FloatAttributes().withStringFromValueFunction ([] (float v, int) { return describeFrequency (v); })
                                          .withValueFromStringFunction ([] (const String& t) { return (float) parseFrequency (t); });

    // The order of the choices matches the enums in dsp/Engine.h and dsp/ChopOscillator.h.
    addChoice (id::mode,      "Chop Mode", { "Cut", "Overlap", "Fit" });
    addChoice (id::source,    "Frequency Source", { "Note", "Manual", "Sync" });
    add (id::frequency,  "Frequency",         logRange (0.5f, 5000.0f), 110.0f, hertz);
    addChoice (id::division,  "Sync Division", divisions::getNames(), divisions::sixteenth);
    addChoice (id::feel,      "Sync Feel", { "Straight", "Triplet", "Dotted" });
    add (id::multiply,   "Sync Multiply",     { 1.0f, 16.0f, 1.0f },    1.0f,
         FloatAttributes().withStringFromValueFunction ([] (float v, int) { return "x" + String (roundToInt (v)); })
                          .withValueFromStringFunction ([] (const String& t) { return t.retainCharacters ("0123456789").getFloatValue(); }));
    add (id::bpm,        "Sync BPM",          { 20.0f, 400.0f, 0.01f }, 120.0f, unit (2, ""));
    addSwitch (id::projectBpm, "Sync To Project BPM", true);
    addSwitch (id::gridLock, "Lock To Grid");
    add (id::tune,       "Tune",              { -48.0f, 48.0f, 1.0f },  0.0f,   unit (0, " st"));
    add (id::fine,       "Fine Tune",         { -100.0f, 100.0f },      0.0f,   unit (1, " ct"));

    add (id::start,      "Window Start",      { 0.0f, 1.0f },           0.0f,   percent);
    add (id::length,     "Window Length",     logRange (0.1f, 5000.0f), 50.0f,  unit (2, " ms"));
    add (id::fade,       "Edge Fade",         { 0.0f, 1.0f },           0.05f,  percent);
    add (id::formant,    "Formant",           { -36.0f, 36.0f },        0.0f,   unit (1, " st"));
    addSwitch (id::reverse, "Reverse");

    addChoice (id::voiceMode, "Voice Mode", { "Poly", "Mono", "Legato" });
    addChoice (id::glideMode, "Glide Mode", { "Off", "Legato", "Always" });
    add (id::glideTime,  "Glide Time",        fromZero (5.0f, 0.3f),    0.08f,  seconds);
    add (id::bendRange,  "Pitch Bend Range",  { 0.0f, 48.0f, 1.0f },    2.0f,   unit (0, " st"));
    addSwitch (id::mpe, "MPE");

    add (id::vibRate,    "Vibrato Rate",      logRange (0.1f, 30.0f),   5.5f,   unit (2, " Hz"));
    add (id::vibDepth,   "Vibrato Depth",     fromZero (1200.0f, 60.0f), 0.0f,  unit (0, " ct"));
    add (id::vibFade,    "Vibrato Fade In",   fromZero (5.0f, 0.5f),    0.0f,   seconds);
    add (id::wheelDepth, "Mod Wheel Vibrato", fromZero (1200.0f, 60.0f), 50.0f, unit (0, " ct"));

    add (id::attack,     "Attack",            fromZero (5.0f, 0.2f),    0.002f, seconds);
    add (id::decay,      "Decay",             fromZero (10.0f, 0.5f),   0.3f,   seconds);
    add (id::sustain,    "Sustain",           { 0.0f, 1.0f },           1.0f,   percent);
    add (id::release,    "Release",           fromZero (10.0f, 0.5f),   0.05f,  seconds);
    add (id::velocity,   "Velocity Amount",   { 0.0f, 1.0f },           0.7f,   percent);
    add (id::gain,       "Gain",              { -48.0f, 24.0f },        -6.0f,  unit (1, " dB"));

    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
{
    const auto get = [&s] (const char* paramID)
    {
        auto* value = s.getRawParameterValue (paramID);
        jassert (value != nullptr);
        return value;
    };

    mode = get (id::mode);             source = get (id::source);         frequency = get (id::frequency);
    tune = get (id::tune);             fine = get (id::fine);             start = get (id::start);
    length = get (id::length);         fade = get (id::fade);             formant = get (id::formant);
    division = get (id::division);     feel = get (id::feel);             multiply = get (id::multiply);
    bpm = get (id::bpm);               projectBpm = get (id::projectBpm); gridLock = get (id::gridLock);
    reverse = get (id::reverse);       voiceMode = get (id::voiceMode);   glideMode = get (id::glideMode);
    glideTime = get (id::glideTime);   bendRange = get (id::bendRange);   mpe = get (id::mpe);
    vibRate = get (id::vibRate);       vibDepth = get (id::vibDepth);     vibFade = get (id::vibFade);
    wheelDepth = get (id::wheelDepth); attack = get (id::attack);         decay = get (id::decay);
    sustain = get (id::sustain);       release = get (id::release);       velocity = get (id::velocity);
    gain = get (id::gain);
}

uc::Settings ParameterReader::read (Tempo tempo) const noexcept
{
    const auto isOn = [] (Value v) { return v->load() >= 0.5f; };

    uc::Settings s;
    s.chopMode = (uc::ChopMode) (int) mode->load();

    const auto frequencySource = (FrequencySource) (int) source->load();
    s.fixedFrequency = frequencySource != FrequencySource::note;
    s.frequency = frequency->load();

    if (frequencySource == FrequencySource::sync)
    {
        constexpr double feels[] { 1.0, 1.5, 2.0 / 3.0 }; // Straight, triplet, dotted
        const auto quarters = divisions::toQuarters ((int) division->load(), tempo.quartersPerBar);
        s.frequency = tempo.bpm / 60.0 / quarters * feels[(int) feel->load()] * multiply->load();
    }

    s.tune = tune->load() + fine->load() * 0.01;

    s.start = start->load();
    s.lengthMs = length->load();
    s.formant = formant->load();
    s.fade = fade->load();
    s.reverse = isOn (reverse);

    s.voiceMode = (uc::VoiceMode) (int) voiceMode->load();
    s.glideMode = (uc::GlideMode) (int) glideMode->load();
    s.glideSeconds = glideTime->load();
    s.bendRange = bendRange->load();
    s.mpe = isOn (mpe);

    s.vibratoRate = vibRate->load();
    s.vibratoDepth = vibDepth->load();
    s.vibratoFadeIn = vibFade->load();
    s.wheelDepth = wheelDepth->load();

    s.attack = attack->load();
    s.decay = decay->load();
    s.sustain = sustain->load();
    s.release = release->load();
    s.velocityAmount = velocity->load();
    s.gain = juce::Decibels::decibelsToGain (gain->load());
    return s;
}
