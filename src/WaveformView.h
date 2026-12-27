#pragma once

#include "PluginProcessor.h"
#include "Theme.h"

/** Shows the sample and lets the user drag the window that gets repeated.

    Wheel zooms, dragging the strip at the bottom scrolls, and a double click toggles between
    the window and the whole sample.
*/
class WaveformView final : public juce::Component,
                           public juce::SettableTooltipClient,
                           private juce::Timer
{
public:
    explicit WaveformView (UltraChopperProcessor&);

    void sampleChanged();
    void showAll();
    void showWindow();

    void paint (juce::Graphics&) override;
    void resized() override                      { waveformDirty = true; }
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class Target { none, startEdge, endEdge, window, scroll };

    void timerCallback() override;
    void windowChanged();
    void setView (double newStart, double newLength);
    void setWindow (double newStart, double newLength);

    // Everything in samples of the source.
    juce::Range<double> getWindow() const;
    juce::Range<double> findActivePart() const;
    double toSample (float x) const              { return viewStart + x / (float) getWidth() * viewLength; }
    float toX (double position) const            { return (float) ((position - viewStart) / viewLength * getWidth()); }

    juce::Rectangle<int> getWaveArea() const     { return getLocalBounds().withTrimmedBottom (stripHeight); }
    juce::Rectangle<int> getStrip() const        { return getLocalBounds().removeFromBottom (stripHeight); }
    Target findTarget (juce::Point<float>) const;
    juce::Path createWaveform (juce::Rectangle<float>, double from, double length) const;

    static constexpr int stripHeight = 22;

    UltraChopperProcessor& processor;
    juce::SharedResourcePointer<theme::Assets> assets;
    UltraChopperProcessor::SamplePtr sample;
    juce::ParameterAttachment start, length;
    double startValue = 0.0, lengthValue = 1.0; // Parameter values: 0..1 and milliseconds.
    float frequency = 0.0f;                     // Of the last note played.
    juce::Range<double> active;                 // The part of the window that is heard.

    double viewStart = 0.0, viewLength = 1.0;
    juce::Path waveform, overview;
    bool waveformDirty = true;

    Target dragging = Target::none;
    juce::Range<double> windowAtMouseDown;
    double viewStartAtMouseDown = 0.0, sampleAtMouseDown = 0.0;
};
