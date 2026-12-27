#pragma once

#include "Decor.h"
#include "Layout.h"
#include "WaveformView.h"

/** All the controls, laid out at a fixed size. The editor scales it to fit the window. */
class MainPanel final : public juce::Component,
                        private juce::ChangeListener,
                        private juce::Timer
{
public:
    static constexpr int baseWidth = layout::width, baseHeight = layout::height;

    explicit MainPanel (UltraChopperProcessor&);
    ~MainPanel() override;

    void load (const juce::File&);
    void loadDefault();

    void resized() override;

private:
    struct Knob : juce::Component
    {
        Knob (juce::AudioProcessorValueTreeState&, const char* paramID, const juce::String& name, const juce::String& tooltip);
        void resized() override;

        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
        juce::AudioProcessorValueTreeState::SliderAttachment attachment;
    };

    /** Looks like a knob, but only shows a value. */
    struct ReadOnlyKnob : juce::Component
    {
        ReadOnlyKnob (const juce::String& name, double low, double high, const juce::String& tooltip);
        void resized() override;

        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
    };

    struct Choice : juce::Component
    {
        Choice (juce::AudioProcessorValueTreeState&, const char* paramID, const juce::String& name, const juce::String& tooltip);
        void resized() override;

        juce::Label label;
        juce::ComboBox box;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
    };

    struct Switch : juce::ToggleButton
    {
        Switch (juce::AudioProcessorValueTreeState&, const char* paramID, const juce::String& name, const juce::String& tooltip);
        juce::AudioProcessorValueTreeState::ButtonAttachment attachment;
    };

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void chooseFile();
    void updateControls();

    UltraChopperProcessor& processor;
    juce::AudioProcessorValueTreeState& state { processor.parameters };

    decor::Backdrop backdrop;
    decor::SkullEyes eyes;
    decor::Gauge gauge;
    decor::Chain chain;
    decor::ExhaustFire fire;

    /** The name of the sample, or what went wrong. */
    struct NamePlate : juce::Label
    {
        void paint (juce::Graphics&) override;
    };

    NamePlate sampleName;
    juce::TextButton loadButton { "Load sample..." }, defaultButton { "Default sample" }, zoomWindowButton { "Zoom window" }, zoomAllButton { "Zoom all" };
    WaveformView waveform { processor };
    theme::Keyboard keyboard { processor.keyboard };

    Choice source { state, id::source, "Pitch from", "Note: the piano roll sets the repetition rate. Manual: the Freq knob does. Sync: the tempo of the project does. In the last two, notes only trigger the sound." };
    Choice mode { state, id::mode, "Repeats", "Cut: each repetition interrupts the last one. Overlap: repetitions ring on top of each other. Fit: the whole window is squeezed into each repetition." };
    Knob frequency { state, id::frequency, "Freq", "Repetitions per second. You can type a number or a note, such as A2." };
    Knob division { state, id::division, "Every", "Repeats once per this note value, following the tempo of the project." };
    Choice feel { state, id::feel, "Feel", "Triplet repeats 3 times where 2 would fit. Dotted lasts one and a half times as long." };
    Knob multiply { state, id::multiply, "Multiply", "Repeats this many times as often." };
    Knob ownBpm { state, id::bpm, "BPM", "The tempo to follow when Project BPM is off." };
    ReadOnlyKnob projectBpm { "BPM", 20.0, 400.0, "The tempo of the project. Turn Project BPM off to choose another one." };
    Switch followProject { state, id::projectBpm, "Project BPM", "Follows the tempo of the project. Turn it off to set your own, starting from the current one." };
    Switch gridLock { state, id::gridLock, "Lock to grid", "Repetitions follow the song position, wherever the notes start. Works while the project is playing." };
    Knob tune { state, id::tune, "Tune", "Transposes the notes." };
    Knob fine { state, id::fine, "Fine", "Fine tuning, in cents." };

    Knob start { state, id::start, "Start", "Where the window starts." };
    Knob length { state, id::length, "Length", "How long the window is." };
    Knob fade { state, id::fade, "Fade", "Fades the edges of every repetition: low is harsh, high is smooth." };
    Knob formant { state, id::formant, "Formant", "Playback speed of the content. Changes the colour without changing the note." };
    Switch reverse { state, id::reverse, "Reverse", "Plays the window backwards." };

    Choice voiceMode { state, id::voiceMode, "Voices", "Mono and Legato play one note at a time. Legato does not restart the envelope on tied notes." };
    Choice glideMode { state, id::glideMode, "Glide", "Portamento. Off, only between overlapping notes, or always." };
    Knob glideTime { state, id::glideTime, "Time", "How long a slide between notes takes." };
    Knob bendRange { state, id::bendRange, "Bend", "Pitch bend range." };
    Switch mpe { state, id::mpe, "MPE", "Per-note pitch bend, pressure and slide." };

    Knob vibRate { state, id::vibRate, "Rate", "Vibrato speed." };
    Knob vibDepth { state, id::vibDepth, "Depth", "Vibrato that is always on." };
    Knob vibFade { state, id::vibFade, "Fade in", "How long the vibrato takes to appear." };
    Knob wheelDepth { state, id::wheelDepth, "Wheel", "Vibrato added by the mod wheel or aftertouch." };

    Knob attack { state, id::attack, "Attack", "Attack time." };
    Knob decay { state, id::decay, "Decay", "Decay time." };
    Knob sustain { state, id::sustain, "Sustain", "Sustain level." };
    Knob release { state, id::release, "Release", "Release time." };
    Knob velocity { state, id::velocity, "Velocity", "How much the note velocity changes the volume." };
    Knob gain { state, id::gain, "Gain", "Output volume." };

    std::unique_ptr<juce::FileChooser> chooser;
};

class UltraChopperEditor final : public juce::AudioProcessorEditor,
                                 public juce::FileDragAndDropTarget
{
public:
    explicit UltraChopperEditor (UltraChopperProcessor&);
    ~UltraChopperEditor() override;

    void resized() override;
    void paintOverChildren (juce::Graphics&) override;

    bool isInterestedInFileDrag (const juce::StringArray&) override  { return true; }
    void fileDragEnter (const juce::StringArray&, int, int) override { setDragging (true); }
    void fileDragExit (const juce::StringArray&) override            { setDragging (false); }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void setDragging (bool);

    theme::LookAndFeel lookAndFeel;
    MainPanel panel;
    juce::TooltipWindow tooltips { this };
    bool isDragging = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UltraChopperEditor)
};
