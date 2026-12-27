#include "Theme.h"

#include <BinaryData.h>

using juce::Colour;
using juce::Graphics;
using juce::Path;
using juce::Rectangle;

namespace theme
{

namespace
{
    juce::Image halve (const juce::Image& source)
    {
        juce::Image result (juce::Image::ARGB, source.getWidth() / 2, source.getHeight() / 2, true, juce::SoftwareImageType());
        const juce::Image::BitmapData from (source, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData to (result, juce::Image::BitmapData::writeOnly);

        for (int y = 0; y < result.getHeight(); ++y)
            for (int x = 0; x < result.getWidth(); ++x)
            {
                const auto* above = from.getPixelPointer (x * 2, y * 2);
                const auto* below = from.getPixelPointer (x * 2, y * 2 + 1);
                auto* pixel = to.getPixelPointer (x, y);

                for (int i = 0; i < 4; ++i) // The colours are premultiplied, so they can simply be averaged.
                    pixel[i] = (juce::uint8) ((above[i] + above[i + 4] + below[i] + below[i + 4] + 2) / 4);
            }

        return result;
    }
}

Picture::Picture (const void* data, int size)
{
    const auto image = juce::ImageFileFormat::loadFrom (data, (size_t) size);
    jassert (image.isValid());
    sizes.push_back (juce::SoftwareImageType().convert (image).convertedToFormat (juce::Image::ARGB));

    while (sizes.back().getHeight() > 24)
        sizes.push_back (halve (sizes.back()));
}

const juce::Image& Picture::getSize (Graphics& g, float height) const
{
    const auto pixels = height * g.getInternalContext().getPhysicalPixelScaleFactor();
    auto best = sizes.begin();

    while (best + 1 != sizes.end() && (float) (best + 1)->getHeight() >= pixels * 0.99f)
        ++best;

    return *best;
}

void Picture::draw (Graphics& g, Rectangle<float> area, float angle) const
{
    const auto& image = getSize (g, area.getHeight());
    g.setOpacity (1.0f);
    g.setImageResamplingQuality (Graphics::highResamplingQuality);
    g.drawImageTransformed (image, juce::AffineTransform::scale (area.getWidth() / (float) image.getWidth(), area.getHeight() / (float) image.getHeight())
                                       .translated (area.getX(), area.getY())
                                       .rotated (angle, area.getCentreX(), area.getCentreY()));
}

void Picture::drawStretched (Graphics& g, Rectangle<float> area) const
{
    const auto& image = getSize (g, area.getHeight());
    const auto end = image.getWidth() * 2 / 5;
    const auto endWidth = (float) end * area.getHeight() / (float) image.getHeight();
    const auto part = [&] (int from, int width, Rectangle<float> destination)
    {
        const auto source = image.getClippedImage ({ from, 0, width, image.getHeight() });
        g.drawImageTransformed (source, juce::AffineTransform::scale (destination.getWidth() / (float) source.getWidth(), destination.getHeight() / (float) source.getHeight())
                                            .translated (destination.getX(), destination.getY()));
    };

    g.setOpacity (1.0f);
    g.setImageResamplingQuality (Graphics::highResamplingQuality);
    part (end, image.getWidth() - 2 * end, area.reduced (endWidth - 0.6f, 0.0f)); // Overlaps a little, to leave no gaps.
    part (0, end, area.withWidth (endWidth));
    part (image.getWidth() - end, end, area.withLeft (area.getRight() - endWidth));
}

#define ULTRACHOPPER_ASSET(name) BinaryData::name, BinaryData::name##Size

Assets::Assets()
    : typeface (juce::Typeface::createSystemTypefaceFor (ULTRACHOPPER_ASSET (BarlowCondensedSemiBold_ttf))),
      backdrop (ULTRACHOPPER_ASSET (backdrop_jpg)),
      wheel (ULTRACHOPPER_ASSET (wheel_png)),
      spokes (ULTRACHOPPER_ASSET (spokes_png)),
      hub (ULTRACHOPPER_ASSET (hub_png)),
      chain (ULTRACHOPPER_ASSET (chain_png)),
      plug (ULTRACHOPPER_ASSET (plug_png)),
      button (ULTRACHOPPER_ASSET (button_png)),
      field (ULTRACHOPPER_ASSET (field_png)),
      lampOff (ULTRACHOPPER_ASSET (lampOff_png)),
      lampOn (ULTRACHOPPER_ASSET (lampOn_png))
{
}

#undef ULTRACHOPPER_ASSET

juce::Font font (float height)
{
    const juce::SharedResourcePointer<Assets> assets;
    return juce::Font (juce::FontOptions (assets->typeface).withHeight (height));
}

//==============================================================================
LookAndFeel::LookAndFeel()
{
    setDefaultSansSerifTypeface (assets->typeface);

    setColour (juce::ResizableWindow::backgroundColourId, ivory);
    setColour (juce::Label::textColourId, ink);

    setColour (juce::Slider::textBoxTextColourId, ink);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, orange.withAlpha (0.5f));
    setColour (juce::TextEditor::backgroundColourId, ivory);
    setColour (juce::TextEditor::textColourId, ink);
    setColour (juce::TextEditor::highlightedTextColourId, ink);
    setColour (juce::CaretComponent::caretColourId, ink);

    setColour (juce::ComboBox::textColourId, ink);
    setColour (juce::PopupMenu::backgroundColourId, ivory);
    setColour (juce::PopupMenu::textColourId, ink);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, red);
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::ToggleButton::textColourId, ink);
    setColour (juce::TooltipWindow::backgroundColourId, ivory);
    setColour (juce::TooltipWindow::textColourId, ink);
    setColour (juce::TooltipWindow::outlineColourId, softInk);
}

/** A whitewall wheel. The spokes turn with the value, which is painted on the white of the tyre. */
void LookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int width, int height, float position,
                                    float startAngle, float endAngle, juce::Slider& slider)
{
    const auto area = Rectangle<int> (x, y, width, height).toFloat();
    const auto centre = area.getCentre();
    const auto radius = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f - 1.0f;
    const auto angle = startAngle + position * (endAngle - startAngle);
    const auto unit = radius / 97.0f; // The pictures show 128 units on each side of the centre.
    const auto picture = Rectangle<float> (256.0f * unit, 256.0f * unit).withCentre (centre);

    if (! slider.isEnabled())
        g.beginTransparencyLayer (0.38f);

    assets->wheel.draw (g, picture);

    const auto arc = [&] (float from, float to, float thickness, Colour colour)
    {
        Path p;
        p.addCentredArc (centre.x, centre.y, 79.0f * unit, 79.0f * unit, 0.0f, from, to, true);
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (thickness * unit, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };

    // Knobs that go both ways start from their zero.
    const auto range = slider.getRange();
    const auto zero = range.getStart() < 0.0 && range.getEnd() > 0.0 ? (float) slider.valueToProportionOfLength (0.0) : 0.0f;
    const auto zeroAngle = startAngle + zero * (endAngle - startAngle);
    const auto from = juce::jmin (zeroAngle, angle), to = juce::jmax (zeroAngle, angle);

    if (to - from > 0.01f)
    {
        arc (from, to, 12.5f, slider.isMouseOverOrDragging() ? orange : red);
        arc (from + 0.02f, to - 0.02f, 3.0f, juce::Colours::white.withAlpha (0.35f));
    }

    assets->spokes.draw (g, picture, angle);
    assets->hub.draw (g, picture);

    if (! slider.isEnabled())
        g.endTransparencyLayer();
}

juce::Label* LookAndFeel::createSliderTextBox (juce::Slider& slider)
{
    auto* box = LookAndFeel_V4::createSliderTextBox (slider);
    box->setFont (font (17.0f));
    return box;
}

void LookAndFeel::drawButtonBackground (Graphics& g, juce::Button& button, const Colour&, bool isOver, bool isDown)
{
    // In the picture the plate is 76 x 26 units in the middle of 88 x 40.
    const auto area = button.getLocalBounds().toFloat().reduced (2.0f).withTrimmedBottom (2.0f);
    const auto unit = area.getHeight() / 26.0f;
    assets->button.drawStretched (g, area.expanded (6.0f * unit, 7.0f * unit));

    if (isOver || isDown)
    {
        g.setColour ((isDown ? ink : orange).withAlpha (isDown ? 0.25f : 0.22f));
        g.fillRoundedRectangle (area, 6.5f * unit);
    }
}

void LookAndFeel::drawButtonText (Graphics& g, juce::TextButton& button, bool, bool)
{
    const auto area = button.getLocalBounds().withTrimmedBottom (2);
    g.setFont (font (17.0f));
    g.setColour (juce::Colours::white.withAlpha (0.8f)); // Engraved
    g.drawText (button.getButtonText(), area.toFloat().translated (0.0f, 1.0f), juce::Justification::centred);
    g.setColour (ink);
    g.drawText (button.getButtonText(), area, juce::Justification::centred);
}

/** An indicator lamp. */
void LookAndFeel::drawToggleButton (Graphics& g, juce::ToggleButton& button, bool isOver, bool)
{
    const auto size = juce::jmin (24.0f, (float) button.getHeight());
    const auto lamp = Rectangle<float> (size, size).withCentre ({ size * 0.5f + 1.0f, (float) button.getHeight() * 0.5f });

    if (button.getToggleState())
    {
        g.setGradientFill ({ orange.withAlpha (0.55f), lamp.getCentre(), orange.withAlpha (0.0f), lamp.getCentre().translated (size * 0.75f, 0.0f), true });
        g.fillEllipse (lamp.expanded (size * 0.25f));
    }

    (button.getToggleState() ? assets->lampOn : assets->lampOff).draw (g, lamp.expanded (size * 0.10f));
    g.setFont (font (17.0f));
    g.setColour (isOver ? red : ink);
    g.drawText (button.getButtonText(), button.getLocalBounds().withTrimmedLeft ((int) size + 6), juce::Justification::centredLeft);
}

void drawField (Graphics& g, Rectangle<float> area)
{
    // In the picture the frame is 77 x 27 units in the middle of 88 x 40.
    const juce::SharedResourcePointer<Assets> assets;
    const auto unit = area.getHeight() / 27.0f;
    assets->field.drawStretched (g, area.expanded (5.5f * unit, 6.5f * unit));
}

void LookAndFeel::drawComboBox (Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto area = Rectangle<int> (width, height).toFloat().reduced (1.0f);
    drawField (g, area);

    const juce::Point<float> c { area.getRight() - 14.0f, area.getCentreY() };
    Path arrow;
    arrow.addTriangle (c.x - 5.5f, c.y - 3.0f, c.x + 5.5f, c.y - 3.0f, c.x, c.y + 4.5f);
    g.setColour (box.isMouseOver (true) ? orange : red);
    g.fillPath (arrow);
}

//==============================================================================
Keyboard::Keyboard (juce::MidiKeyboardState& s) : MidiKeyboardComponent (s, horizontalKeyboard)
{
    setOpaque (false);
    setColour (whiteNoteColourId, juce::Colours::transparentBlack);
    setColour (shadowColourId, juce::Colours::transparentBlack);
    setColour (keySeparatorLineColourId, juce::Colours::transparentBlack);
}

void Keyboard::drawWhiteNote (int note, Graphics& g, Rectangle<float> area, bool isDown, bool isOver, Colour, Colour)
{
    const auto key = area.reduced (0.5f, 0.0f).withTrimmedBottom (isDown ? 0.5f : 3.0f);
    const auto addShape = [] (Rectangle<float> r)
    {
        Path p;
        p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), 3.0f, 3.0f, false, false, true, true);
        return p;
    };

    g.setColour (Colour (0xff2a1d14)); // The gaps, and the front edge that goes down with the key
    g.fillRect (area);
    g.setColour (Colour (0xffb9a888));
    g.fillPath (addShape (key.withBottom (area.getBottom() - 0.5f)));

    auto fill = juce::ColourGradient::vertical (Colour (0xffcfc3aa), key.getY(), Colour (0xfffffcf3), key.getBottom());
    fill.addColour (0.12, Colour (0xfff3ead8));

    if (isDown)
    {
        fill = juce::ColourGradient::vertical (Colour (0xff7e0c06), key.getY(), Colour (0xffff9a3c), key.getBottom());
        fill.addColour (0.4, red);
    }

    g.setGradientFill (fill);
    g.fillPath (addShape (key));
    g.setGradientFill (juce::ColourGradient::horizontal (juce::Colours::white.withAlpha (0.7f), key.getX(), juce::Colours::black.withAlpha (0.14f), key.getRight()));
    g.strokePath (addShape (key.reduced (0.6f)), juce::PathStrokeType (1.0f));

    if (isOver && ! isDown)
    {
        g.setColour (orange.withAlpha (0.25f));
        g.fillPath (addShape (key));
    }

    if (note % 12 == 0)
    {
        g.setFont (font (14.0f));
        g.setColour (isDown ? juce::Colours::white : softInk);
        g.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, getOctaveForMiddleC()), key.withTrimmedBottom (2.0f), juce::Justification::centredBottom);
    }
}

void Keyboard::drawBlackNote (int, Graphics& g, Rectangle<float> area, bool isDown, bool isOver, Colour)
{
    const auto shape = [] (Rectangle<float> r, float corner)
    {
        Path p;
        p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), corner, corner, false, false, true, true);
        return p;
    };

    g.setColour (juce::Colours::black.withAlpha (0.28f)); // Shadow on the white keys
    g.fillPath (shape (area.translated (isDown ? 1.0f : 2.2f, isDown ? 0.5f : 1.5f), 3.0f));
    g.setColour (Colour (0xff0c0a0a));
    g.fillPath (shape (area, 2.5f));

    const auto top = area.reduced (area.getWidth() * 0.16f, 0.0f).withTrimmedBottom (area.getHeight() * (isDown ? 0.06f : 0.13f));
    auto fill = juce::ColourGradient::horizontal (Colour (0xff4a4646), top.getX(), Colour (0xff1c1919), top.getRight());

    if (isDown)
        fill = juce::ColourGradient::vertical (Colour (0xff7e0c06), top.getY(), orange, top.getBottom());

    g.setGradientFill (fill);
    g.fillPath (shape (top, 2.0f));
    g.setGradientFill (juce::ColourGradient::vertical (juce::Colours::white.withAlpha (0.0f), top.getY(), (isOver ? orange : juce::Colours::white).withAlpha (0.55f), top.getBottom()));
    g.fillPath (shape (top.withTop (top.getBottom() - top.getHeight() * 0.35f).reduced (1.0f, 0.0f), 2.0f));
}

} // namespace theme
