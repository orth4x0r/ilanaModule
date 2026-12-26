#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>

#include "../dsp/BuiltInTables.h"
#include "../dsp/Wavetable.h"

// A wavetable as its small picture: twelve of its frames one behind the other, one of them lit (the wavetable browser's
// tiles, ilana's picture of 2026-12-26).
namespace TableStack
{
inline constexpr int layers = BuiltInTables::Preview::layers, points = BuiltInTables::Preview::points, lit = 4;

// The value at a point of a layer, for a table that plays from memory.
inline float sampleOf (const Wavetable& table, int layer, int point)
{
    const auto frame = layer * (table.getNumFrames() - 1) / (layers - 1);
    return table.getFrameData (0, frame)[juce::jmin (Wavetable::frameSize - 1, point * Wavetable::frameSize / (points - 1))];
}

// Back to front; each frame hides a little of those behind it, so the front ones read. (off-grid: the picture's numbers)
template <typename ValueAt>
void paint (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour ink, juce::Colour behind, ValueAt&& valueAt)
{
    constexpr float across = 16.0f, up = 26.0f;
    const auto width = area.getWidth() - across, height = area.getHeight() - up;
    const auto curve = [&] (int layer)
    {
        const auto depth = (float) layer / (float) (layers - 1);
        const auto left = area.getX() + across * depth, middle = area.getY() + up * (1.0f - depth) + height * 0.5f;
        juce::Path path;
        path.preallocateSpace (points * 3);
        for (int i = 0; i < points; ++i)
        {
            const juce::Point<float> at (left + width * (float) i / (float) (points - 1),
                                         middle - juce::jlimit (-1.0f, 1.0f, valueAt (layer, i)) * height * 0.5f);
            if (i == 0)
                path.startNewSubPath (at);
            else
                path.lineTo (at);
        }
        return path;
    };

    for (int layer = layers; --layer >= 0;)
    {
        const auto depth = (float) layer / (float) (layers - 1);
        const auto path = curve (layer);
        auto body = path;
        const auto foot = area.getY() + up * (1.0f - depth) + height;
        body.lineTo (area.getX() + across * depth + width, foot);
        body.lineTo (area.getX() + across * depth, foot);
        body.closeSubPath();
        g.setColour (behind.withAlpha (0.55f));
        g.fillPath (body);
        g.setColour (ink.withAlpha (0.55f - 0.39f * depth));
        g.strokePath (path, juce::PathStrokeType (1.0f));
    }
    g.setColour (ink);
    g.strokePath (curve (lit), juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}
} // namespace TableStack
