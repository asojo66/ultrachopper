#pragma once

#include <juce_graphics/juce_graphics.h>

/** Where things are in the editor at its base size.

    The background image is rendered from these numbers (see tools/ArtRenderer.cpp), so run that
    program again after changing any of them.
*/
namespace layout
{
    using Area = juce::Rectangle<int>;

    inline constexpr int width = 1160, height = 880;

    inline const Area header   { 0, 0, width, 210 };
    inline const Area chain    { 0, 210, width, 18 };
    inline const Area screen   { 16, 241, 1128, 176 };
    inline const Area pipes    { -8, 429, 1002, 48 };
    inline const Area keyboard { 16, 800, 1128, 68 };

    inline const Area repeat   { 16, 489, 580, 141 };
    inline const Area window   { 610, 489, 534, 141 };
    inline const Area play     { 16, 646, 336, 142 };
    inline const Area vibrato  { 366, 646, 300, 142 };
    inline const Area level    { 680, 646, 464, 142 };

    inline const juce::Point<float> gaugeCentre { 938.0f, 139.0f };
    inline constexpr float gaugeRadius = 69.0f;

    inline const juce::Point<float> skullCentre { 668.0f, 104.0f };
    inline constexpr float skullScale = 58.0f; // Half the width of the skull.

    inline const juce::Point<float> eagleCentre { 938.0f, 48.0f };

    inline constexpr float pipeRadius = 8.5f;
    inline constexpr float pipeHeights[] { 442.0f, 464.0f };
    inline constexpr float pipeEnds[] { 968.0f, 994.0f };

    inline constexpr float chainPitch = 22.0f; // The pattern repeats every two links.
}
