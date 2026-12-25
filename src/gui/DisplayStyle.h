#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "../ParameterEchoGuard.h"
#include "IlanaLookAndFeel.h"

#include <cmath>
#include <vector>

// One drawing style for the synth's trace displays: the oscillator wave
// (WaveDisplay), the LFO and envelope graphs, and later the filter response
// (roadmap step 26 applies it there). Before this the LFO and envelope
// graphs stroked with butt ends and a different width from the oscillator's
// rounded 1.6 px trace, so side by side they looked like different
// instruments (ilana, 2026-10-10).
//
//   trace     a 1.6 px curved, round-capped line in the display's colour
//   area      the soft fill under a trace, 12 % of the colour
//   motion    anything that moves (a playhead, a phase dot) reads its
//             published value through IlanaAnim::PhaseTracker / EnvTracker
//             (AnimationUtils.h), which run on between audio blocks at the
//             display's frame rate; repaints come from the FrameClock,
//             gated by IlanaAnim::ChangeGate
namespace IlanaTrace
{
inline constexpr float width = 2.4f;
inline constexpr float areaTop = 0.32f, areaBottom = 0.03f; // (the fill under a trace fades to its base)

inline juce::PathStrokeType stroke (float lineWidth = width)
{
    return juce::PathStrokeType (lineWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
}

inline void paintTrace (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float lineWidth = width)
{
    g.setColour (colour);
    g.strokePath (path, stroke (lineWidth));
}

// A shape under a trace in its colour: strongest at its far edge, nearly gone at `baseY`.
inline void fillFading (juce::Graphics& g, const juce::Path& shape, juce::Colour colour, float baseY)
{
    const auto bounds = shape.getBounds();
    const auto farEdge = baseY - bounds.getY() >= bounds.getBottom() - baseY ? bounds.getY() : bounds.getBottom();
    g.setGradientFill (juce::ColourGradient (colour.withMultipliedAlpha (areaTop), 0.0f, farEdge, colour.withMultipliedAlpha (areaBottom), 0.0f, baseY, false));
    g.fillPath (shape);
}

// A point on a trace that can be dragged: a ring in the trace's colour, dark inside; lighter under the mouse.
inline void paintHandle (juce::Graphics& g, juce::Point<float> centre, juce::Colour colour, bool hovered = false)
{
    const auto ring = juce::Rectangle<float> (8.0f, 8.0f).withCentre (centre);
    if (hovered)
    {
        g.setColour (colour.withAlpha (0.35f));
        g.fillEllipse (ring.expanded ((float) IlanaTheme::Space::s4));
    }
    // (Two fills: a stroked circle costs several times as much, and these are painted every frame.)
    g.setColour (colour);
    g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (centre));
    g.setColour (hovered ? juce::Colours::white : IlanaTheme::Ui::well);
    g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (centre));
}

// Where the sound is on a trace now: a white dot in a soft disc of the trace's colour.
inline void paintPlace (juce::Graphics& g, juce::Point<float> centre, juce::Colour colour, float alpha = 1.0f)
{
    g.setColour (colour.withMultipliedAlpha (0.3f * alpha));
    g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre (centre));
    g.setColour (juce::Colours::white.withAlpha (alpha));
    g.fillEllipse (juce::Rectangle<float> (7.2f, 7.2f).withCentre (centre));
}

// The trace closed down to `baseY` between its first and last x, filled softly.
inline void paintArea (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float baseY, float fromX, float toX)
{
    auto filled = path;
    filled.lineTo (toX, baseY);
    filled.lineTo (fromX, baseY);
    filled.closeSubPath();
    fillFading (g, filled, colour, baseY);
}
} // namespace IlanaTrace

// Shared by the editors whose drag writes parameters directly (step, gate,
// tap and MSEG editors, the vector pad's path points): the host's change
// gesture is opened on exactly the parameters the drag touches and closed on
// mouse-up, and their starting values are kept so Escape can put them back
// (UI review 14, G-03, G-15). Message thread only.
namespace IlanaDrag
{
class Gestures
{
public:
    // Opens the gesture on `parameter` the first time the drag touches it.
    void open (juce::RangedAudioParameter* parameter)
    {
        if (parameter == nullptr)
            return;

        for (const auto& item : touched)
            if (item.parameter == parameter)
                return;

        parameter->beginChangeGesture();
        touched.push_back ({ parameter, parameter->getValue() });
    }

    void set (juce::RangedAudioParameter* parameter, float normalised)
    {
        if (parameter == nullptr)
            return;

        open (parameter);
        HandEdit::set (*parameter, juce::jlimit (0.0f, 1.0f, normalised));
    }

    // Escape: every touched parameter back to its value at the drag's start.
    // The drag then ignores the mouse until it is released.
    void cancel()
    {
        for (const auto& item : touched)
            HandEdit::set (*item.parameter, item.start);

        wasCancelled = true;
    }

    // Closes the gestures. Call on mouse-up (and after a one-shot write).
    void end()
    {
        for (const auto& item : touched)
            item.parameter->endChangeGesture();

        touched.clear();
    }

    void begin() { wasCancelled = false; }
    bool isOpen() const { return ! touched.empty(); }
    bool cancelled() const { return wasCancelled; }

private:
    struct Item { juce::RangedAudioParameter* parameter; float start; };
    std::vector<Item> touched;
    bool wasCancelled = false;
};

// A fast sweep skips columns between mouse events: `write (index, value)` for
// every column from the last one painted to this one, the value running
// linearly between them. `lastIndex < 0` means nothing was painted yet.
template <typename Write>
inline void paintRun (int lastIndex, float lastValue, int index, float value, Write&& write)
{
    if (lastIndex < 0 || lastIndex == index)
    {
        write (index, value);
        return;
    }

    const auto count = std::abs (index - lastIndex);
    const auto direction = index > lastIndex ? 1 : -1;

    for (int i = 1; i <= count; ++i)
        write (lastIndex + direction * i, lastValue + (value - lastValue) * (float) i / (float) count);
}
} // namespace IlanaDrag
