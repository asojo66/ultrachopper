#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

/** The look: colours, the font, the rendered artwork and how each standard control is drawn. */
namespace theme
{
    inline const juce::Colour ink         { 0xff1f1712 }; // Text on light materials
    inline const juce::Colour softInk     { 0xff4b3d33 };
    inline const juce::Colour ivory       { 0xfff6ecd6 };
    inline const juce::Colour red         { 0xffc4150c };
    inline const juce::Colour orange      { 0xffe8761a };
    inline const juce::Colour navy        { 0xff20336f };

    juce::Font font (float height);

    //==============================================================================
    /** A rendered image, with smaller copies so that it stays smooth at any size. */
    class Picture
    {
    public:
        Picture (const void* data, int size);

        void draw (juce::Graphics&, juce::Rectangle<float> area, float angle = 0.0f) const;

        /** Keeps the shape of both ends and stretches the middle. */
        void drawStretched (juce::Graphics&, juce::Rectangle<float> area) const;

    private:
        const juce::Image& getSize (juce::Graphics&, float height) const;

        std::vector<juce::Image> sizes; // Each one is half as big as the one before.
    };

    /** Everything that is loaded from the plugin's binary. Shared by all the open editors. */
    struct Assets
    {
        Assets();

        juce::Typeface::Ptr typeface;
        Picture backdrop, wheel, spokes, hub, chain, plug, button, field, lampOff, lampOn;
    };

    //==============================================================================
    class LookAndFeel final : public juce::LookAndFeel_V4
    {
    public:
        LookAndFeel();

        void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float position,
                               float startAngle, float endAngle, juce::Slider&) override;
        juce::Label* createSliderTextBox (juce::Slider&) override;

        void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool isOver, bool isDown) override;
        void drawButtonText (juce::Graphics&, juce::TextButton&, bool isOver, bool isDown) override;
        void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool isOver, bool isDown) override;
        void drawComboBox (juce::Graphics&, int width, int height, bool isDown, int, int, int, int, juce::ComboBox&) override;

        juce::Font getComboBoxFont (juce::ComboBox&) override    { return font (17.0f); }
        juce::Font getPopupMenuFont() override                   { return font (18.0f); }

    private:
        juce::SharedResourcePointer<Assets> assets;
    };

    /** An ivory field in a chrome frame, as behind the combo boxes. */
    void drawField (juce::Graphics&, juce::Rectangle<float>);

    class Keyboard final : public juce::MidiKeyboardComponent
    {
    public:
        explicit Keyboard (juce::MidiKeyboardState&);

    private:
        void drawWhiteNote (int note, juce::Graphics&, juce::Rectangle<float>, bool isDown, bool isOver, juce::Colour, juce::Colour) override;
        void drawBlackNote (int note, juce::Graphics&, juce::Rectangle<float>, bool isDown, bool isOver, juce::Colour) override;
    };
}
