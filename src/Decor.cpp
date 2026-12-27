#include "Decor.h"
#include "Layout.h"
#include "Parameters.h"

using juce::Colour;
using juce::Graphics;
using juce::Path;
using juce::Point;
using juce::Rectangle;

namespace decor
{

Backdrop::Backdrop()
{
    setInterceptsMouseClicks (false, false);
    setBufferedToImage (true);
    setOpaque (true);
}

void Backdrop::paint (Graphics& g)
{
    assets->backdrop.draw (g, getLocalBounds().toFloat());
}

//==============================================================================
void SkullEyes::update (const Engine& e)
{
    const auto target = juce::jmax (juce::jmin (1.0f, std::pow (e.level, 0.4f) * 1.25f), glow * 0.85f);
    const auto next = target < 0.02f ? 0.0f : target;

    if (std::abs (next - glow) > 0.004f)
    {
        glow = next;
        repaint();
    }
}

void SkullEyes::paint (Graphics& g)
{
    if (glow <= 0.0f)
        return;

    // Where the sockets are in the rendered skull
    const auto centre = layout::skullCentre - getPosition().toFloat();

    for (const auto side : { -1.0f, 1.0f })
    {
        const auto eye = centre.translated (side * 0.35f * layout::skullScale, 0.14f * layout::skullScale);
        const auto light = [&] (float radius, Colour inside, Colour outside)
        {
            g.setGradientFill ({ inside.withMultipliedAlpha (glow), eye, outside.withAlpha (0.0f), eye.translated (radius, 0.0f), true });
            g.fillEllipse (Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (eye));
        };

        light (13.0f + 9.0f * glow, theme::orange.withAlpha (0.75f), theme::red);
        light (4.0f + 5.0f * glow, Colour (0xffffffd0), theme::orange);
    }
}

//==============================================================================
namespace
{
    /** From 1 Hz to 10 kHz */
    float toProportion (float hz)
    {
        return hz > 0.0f ? juce::jlimit (0.0f, 1.0f, std::log10 (juce::jmax (1.0f, hz)) / 4.0f) : 0.0f;
    }
}

void Gauge::update (const Engine& e, const juce::String& tempoText)
{
    // The needle shakes a little, like on an old bike.
    const auto shake = e.frequency > 0.0f ? (juce::Random::getSystemRandom().nextFloat() - 0.5f) * 0.012f : 0.0f;
    const auto next = needle + (toProportion (e.frequency) - needle) * 0.35f + shake;

    if (std::abs (next - needle) > 0.0005f || ! juce::exactlyEqual (e.frequency, frequency) || tempoText != tempo)
    {
        needle = next;
        frequency = e.frequency;
        tempo = tempoText;
        repaint();
    }
}

void Gauge::paint (Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    const auto centre = area.getCentre();
    const auto radius = layout::gaugeRadius;
    const auto toAngle = [] (float proportion) { return juce::jmap (proportion, -2.0f, 2.0f); };
    const auto at = [&] (float distance, float angle) { return centre.getPointOnCircumference (radius * distance, angle); };

    const auto zone = [&] (float from, float to, Colour colour)
    {
        Path p;
        p.addCentredArc (centre.x, centre.y, radius * 0.80f, radius * 0.80f, 0.0f, toAngle (from), toAngle (to), true);
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (radius * 0.06f));
    };
    zone (0.0f, 0.25f, theme::navy);
    zone (0.75f, 1.0f, theme::red); // Where chops have long become notes

    g.setFont (theme::font (radius * 0.23f));

    for (int decade = 0; decade <= 4; ++decade)
    {
        for (int i = 1; i < 10 && ! (decade == 4 && i > 1); ++i)
        {
            const auto a = toAngle (((float) decade + std::log10 ((float) i)) / 4.0f);
            g.setColour (theme::ink);
            g.drawLine ({ at (i == 1 ? 0.67f : 0.75f, a), at (0.83f, a) }, i == 1 ? 2.2f : 0.9f);
        }

        constexpr const char* labels[] { "1", "10", "100", "1k", "10k" };
        g.drawText (labels[decade], Rectangle<float> (40.0f, 16.0f).withCentre (at (0.54f, toAngle ((float) decade / 4.0f))), juce::Justification::centred);
    }

    Path stars;
    for (const auto x : { -0.24f, 0.24f })
        stars.addStar (centre.translated (x * radius, -0.245f * radius), 5, radius * 0.022f, radius * 0.055f, 0.0f);
    g.setColour (theme::red);
    g.fillPath (stars);
    g.setColour (theme::navy);
    g.setFont (theme::font (radius * 0.17f));
    g.drawText ("USA", Rectangle<float> (40.0f, 12.0f).withCentre (centre.translated (0.0f, -0.25f * radius)), juce::Justification::centred);

    // The odometer
    const auto readout = Rectangle<float> (radius * 1.0f, radius * 0.27f).withCentre (centre.translated (0.0f, radius * 0.45f));
    g.setGradientFill (juce::ColourGradient::vertical (Colour (0xff050404), readout.getY(), Colour (0xff3a3431), readout.getCentreY()));
    g.fillRoundedRectangle (readout, 2.5f);
    g.setColour (theme::softInk);
    g.drawRoundedRectangle (readout, 2.5f, 1.0f);
    g.setColour (juce::Colours::white);
    g.setFont (theme::font (radius * 0.26f));
    g.drawText (frequency > 0.0f ? describeFrequency (frequency).upToFirstOccurrenceOf (" (", false, false) : juce::String ("0 Hz"), readout, juce::Justification::centred);

    auto below = tempo;

    if (below.isEmpty() && frequency > 0.0f)
        below = describeFrequency (frequency).fromFirstOccurrenceOf ("(", false, false).upToFirstOccurrenceOf (")", false, false);

    g.setColour (theme::ink);
    g.drawText (below, readout.translated (0.0f, radius * 0.25f), juce::Justification::centred);

    // The needle and its shadow
    const auto a = toAngle (juce::jlimit (-0.02f, 1.02f, needle));
    Path hand;
    hand.startNewSubPath (at (0.74f, a));
    hand.lineTo (at (0.055f, a + 1.57f));
    hand.lineTo (at (0.22f, a + juce::MathConstants<float>::pi));
    hand.lineTo (at (0.055f, a - 1.57f));
    hand.closeSubPath();
    g.setColour (juce::Colours::black.withAlpha (0.25f));
    g.fillPath (hand, juce::AffineTransform::translation (2.0f, 3.5f));
    g.setColour (theme::red);
    g.fillPath (hand);
    g.setColour (juce::Colours::white.withAlpha (0.35f));
    g.drawLine ({ at (0.12f, a), at (0.70f, a) }, 0.8f);
    assets->hub.draw (g, Rectangle<float> (radius * 1.35f, radius * 1.35f).withCentre (centre));

    // The reflection on the glass
    Path glass;
    glass.addCentredArc (centre.x, centre.y, radius * 0.84f, radius * 0.84f, 0.0f, -1.35f, 0.55f, true);
    glass.quadraticTo (centre.translated (-radius * 0.05f, -radius * 0.35f), at (0.84f, -1.35f));
    glass.closeSubPath();
    g.setGradientFill (juce::ColourGradient::vertical (juce::Colours::white.withAlpha (0.28f), area.getY(), juce::Colours::white.withAlpha (0.03f), centre.y));
    g.fillPath (glass);
}

//==============================================================================
void Chain::update (const Engine& e)
{
    if (e.frequency <= 0.0f)
        return;

    offset = std::fmod (offset + juce::jlimit (0.3f, 9.0f, 1.5f + std::log2 (juce::jmax (0.5f, e.frequency))), 2.0f * layout::chainPitch);
    repaint();
}

void Chain::paint (Graphics& g)
{
    constexpr auto width = 2.0f * layout::chainPitch;

    for (auto x = offset - width; x < (float) getWidth(); x += width)
        assets->chain.draw (g, { x, 0.0f, width, (float) getHeight() });
}

//==============================================================================
namespace
{
    float hash (int x, int y) noexcept
    {
        auto h = (juce::uint32) x * 374761393u + (juce::uint32) y * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return (float) ((h ^ (h >> 16)) & 0xffff) / 65535.0f;
    }

    float noise (float x, float y) noexcept
    {
        const auto ix = std::floor (x), iy = std::floor (y);
        const auto fx = x - ix, fy = y - iy;
        const auto sx = fx * fx * (3.0f - 2.0f * fx), sy = fy * fy * (3.0f - 2.0f * fy);
        const auto i = (int) ix, j = (int) iy;
        const auto top = hash (i, j) + (hash (i + 1, j) - hash (i, j)) * sx;
        const auto bottom = hash (i, j + 1) + (hash (i + 1, j + 1) - hash (i, j + 1)) * sx;
        return top + (bottom - top) * sy;
    }

    float turbulence (float x, float y) noexcept
    {
        return 0.55f * noise (x, y) + 0.30f * noise (x * 2.1f + 5.0f, y * 2.1f) + 0.15f * noise (x * 4.3f, y * 4.3f + 9.0f);
    }
}

void ExhaustFire::update (const Engine& e)
{
    const auto next = juce::jmax (juce::jmin (1.0f, std::pow (e.level, 0.4f) * 1.25f), power * 0.8f);

    if (next < 0.02f && power <= 0.0f)
        return;

    power = next < 0.02f ? 0.0f : next;
    time += 1.0f / 30.0f;
    burn();
    repaint();
}

/** Turbulence blown out of each pipe, coloured by how hot it is. */
void ExhaustFire::burn()
{
    const auto w = getWidth(), h = getHeight();

    if (w <= 0 || h <= 0)
        return;

    if (fire.getWidth() != w || fire.getHeight() != h)
        fire = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());

    juce::Image::BitmapData pixels (fire, juce::Image::BitmapData::writeOnly);
    const auto origin = getPosition().toFloat();

    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            auto heat = 0.0f;

            for (int pipe = 0; pipe < 2; ++pipe)
            {
                const auto distance = (float) x + 0.5f + origin.x - layout::pipeEnds[pipe];

                if (distance < 0.0f || power <= 0.0f)
                    continue;

                const auto reach = ((float) layout::width - layout::pipeEnds[pipe] - 6.0f) * power;
                const auto along = distance / reach;
                const auto seed = (float) pipe * 37.0f;
                // The further it gets, the more it dances and the more it breaks up.
                const auto sway = (turbulence (distance * 0.022f - time * 5.0f + seed, seed) - 0.5f) * 30.0f * along;
                const auto across = ((float) y + 0.5f + origin.y - layout::pipeHeights[pipe] + sway) / (11.0f + 5.0f * std::sin (juce::jmin (1.0f, along) * 3.1f));
                const auto detail = turbulence (distance * 0.045f - time * 8.0f + seed, across * 1.3f + seed);
                const auto body = 1.0f - along * (0.65f + 0.9f * detail) - across * across * (0.65f + 0.6f * along);
                heat = juce::jmax (heat, body * juce::jmin (1.0f, distance * 0.25f + 0.4f));
            }

            const auto t = juce::jlimit (0.0f, 1.0f, heat * 1.5f);
            const auto alpha = juce::jlimit (0.0f, 1.0f, heat * 3.2f);
            pixels.setPixelColour (x, y, Colour::fromFloatRGBA (juce::jmin (1.0f, 0.70f + t * 0.9f), juce::jlimit (0.0f, 1.0f, 0.06f + 1.15f * t * t + 0.25f * t),
                                                                juce::jlimit (0.0f, 1.0f, 1.3f * (t - 0.45f)), alpha));
        }
}

void ExhaustFire::paint (Graphics& g)
{
    if (power <= 0.0f || ! fire.isValid())
        return;

    const auto area = getLocalBounds().toFloat();
    const Point<float> glow { area.getX() + area.getWidth() * 0.35f, area.getCentreY() };
    g.setGradientFill ({ theme::orange.withAlpha (0.5f * power), glow, theme::orange.withAlpha (0.0f), glow.translated (area.getWidth() * 0.6f, 0.0f), true });
    g.fillRect (area);
    g.setOpacity (1.0f);
    g.setImageResamplingQuality (Graphics::highResamplingQuality);
    g.drawImageAt (fire, 0, 0);
}

} // namespace decor
