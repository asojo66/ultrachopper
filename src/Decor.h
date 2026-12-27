#pragma once

#include "Theme.h"

/** The bike around the controls. Nothing here changes the sound. */
namespace decor
{
    /** What the moving parts react to. */
    struct Engine
    {
        float level = 0.0f;       // Output peak, 0..1
        float frequency = 0.0f;   // Repetitions per second, 0 when silent
    };

    /** Everything that never moves: one picture, rendered by tools/ArtRenderer.cpp. */
    class Backdrop final : public juce::Component
    {
    public:
        Backdrop();
        void paint (juce::Graphics&) override;

    private:
        juce::SharedResourcePointer<theme::Assets> assets;
    };

    /** The eyes of the skull, which light up with the sound. */
    class SkullEyes final : public juce::Component
    {
    public:
        SkullEyes()                      { setInterceptsMouseClicks (false, false); }
        void update (const Engine&);
        void paint (juce::Graphics&) override;

    private:
        float glow = 0.0f;
    };

    /** The speedometer: shows the repetition rate, and the tempo when there is one. */
    class Gauge final : public juce::Component
    {
    public:
        Gauge()                          { setInterceptsMouseClicks (false, false); }
        void update (const Engine&, const juce::String& tempoText);
        void paint (juce::Graphics&) override;

    private:
        juce::SharedResourcePointer<theme::Assets> assets;
        float needle = 0.0f, frequency = 0.0f;
        juce::String tempo;
    };

    /** The drive chain. Runs while something sounds. */
    class Chain final : public juce::Component
    {
    public:
        Chain()                          { setInterceptsMouseClicks (false, false); }
        void update (const Engine&);
        void paint (juce::Graphics&) override;

    private:
        juce::SharedResourcePointer<theme::Assets> assets;
        float offset = 0.0f;
    };

    /** The fire at the end of the exhaust pipes. */
    class ExhaustFire final : public juce::Component
    {
    public:
        ExhaustFire()                    { setInterceptsMouseClicks (false, false); }
        void update (const Engine&);
        void paint (juce::Graphics&) override;

    private:
        void burn();

        juce::Image fire;
        float power = 0.0f, time = 0.0f;
    };
}
