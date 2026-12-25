// Every effect as a small picture of what it does to a sound (2026-12-24): FX's "Add effect" list and the boxes on
// PATCH. A sign, not a reading: the effect's own column has the real curve.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace FxGlyphs
{
// The Airwindows models look like the effect they stand in for.
inline constexpr int baseOf (int type)
{
    switch (type)
    {
        case 30: case 32: case 33: case 39: return 2; // (drives)
        case 34: return 13;
        case 35: return 9;
        case 36: return 7;
        case 37: return 4;
        case 38: return 29;
        case 40: return 3;
        case 41: return 22;
        default: return type;
    }
}

inline void paint (juce::Graphics& g, int type, juce::Rectangle<float> r, juce::Colour colour, float thickness = 1.5f)
{
    constexpr float pi = juce::MathConstants<float>::pi;
    const auto at = [&] (float u, float v) { return juce::Point<float> (r.getX() + u * r.getWidth(), r.getBottom() - v * r.getHeight()); };
    juce::Path path;
    const auto curve = [&] (auto fn)
    {
        for (int i = 0; i <= 40; ++i)
        {
            const auto u = (float) i / 40.0f;
            if (i == 0)
                path.startNewSubPath (at (u, fn (u)));
            else
                path.lineTo (at (u, fn (u)));
        }
    };
    g.setColour (colour);

    switch (baseOf (type))
    {
        case 13: // a decaying tail
            for (int i = 0; i < 7; ++i)
                g.fillRect (juce::Rectangle<float> (4.0f, r.getHeight() * std::pow (0.75f, (float) i)).withBottomY (r.getBottom()).withX (r.getX() + (float) i * (r.getWidth() - 4.0f) / 6.0f));
            return;
        case 9: // echoes, each quieter
            for (int i = 0; i < 4; ++i)
            {
                const auto h = std::pow (0.6f, (float) i) * r.getHeight();
                g.fillRect (juce::Rectangle<float> (3.0f, h).withBottomY (r.getBottom()).withX (r.getX() + (float) i * (r.getWidth() - 3.0f) / 3.0f));
            }
            return;
        case 7: // two copies of a wave, a little apart
            curve ([&] (float u) { return 0.5f + 0.35f * std::sin (2.0f * pi * 1.5f * u); });
            g.strokePath (path, juce::PathStrokeType (1.4f));
            path.clear();
            g.setColour (colour.withAlpha (0.5f));
            curve ([&] (float u) { return 0.5f + 0.35f * std::sin (2.0f * pi * 1.5f * u - 0.9f); });
            g.strokePath (path, juce::PathStrokeType (1.4f));
            return;
        case 29: // a bell boost on a flat line
            curve ([&] (float u) { return 0.35f + 0.5f * std::exp (-std::pow ((u - 0.55f) / 0.16f, 2.0f)); });
            g.strokePath (path, juce::PathStrokeType (1.6f));
            return;
        case 4: // output flattening above the knee
            curve ([&] (float u) { return u < 0.45f ? u * 1.5f : 0.675f + (u - 0.45f) * 0.5f; });
            g.strokePath (path, juce::PathStrokeType (1.6f));
            return;
        case 2: // a saturating curve
            curve ([&] (float u) { return 0.5f + 0.5f * std::tanh ((u - 0.5f) * 5.0f); });
            g.strokePath (path, juce::PathStrokeType (1.6f));
            return;
        case 21: // a ceiling
            curve ([&] (float u) { return juce::jmin (u, 0.7f); });
            g.strokePath (path, juce::PathStrokeType (1.6f));
            return;
        case 6: // notches in a response
            curve ([&] (float u) { return 0.8f - 0.55f * std::exp (-std::pow ((u - 0.3f) / 0.07f, 2.0f)) - 0.55f * std::exp (-std::pow ((u - 0.7f) / 0.07f, 2.0f)); });
            g.strokePath (path, juce::PathStrokeType (1.6f));
            return;
        case 14: // a comb whose teeth close up
            curve ([&] (float u) { return 0.5f + 0.42f * std::sin (5.0f + 34.0f * u * u); });
            break;
        case 42: // a low-pass with its peak
            curve ([&] (float u) { return u < 0.6f ? 0.5f + 0.45f * std::exp (-std::pow ((u - 0.6f) / 0.14f, 2.0f)) : 0.95f * std::exp (-std::pow ((u - 0.6f) / 0.2f, 2.0f)); });
            break;
        case 20: // three bands pushed up
            for (int i = 0; i < 3; ++i)
            {
                const auto h = (i == 0 ? 0.55f : i == 1 ? 0.4f : 0.9f) * r.getHeight();
                g.fillRect (juce::Rectangle<float> (r.getWidth() / 3.0f - 4.0f, h).withBottomY (r.getBottom()).withX (r.getX() + 2.0f + (float) i * r.getWidth() / 3.0f));
            }
            return;
        case 22: // two arrows' worth of width: a fan from the middle
            for (int i = 0; i < 5; ++i)
                path.addLineSegment ({ at (0.5f, 0.05f), at ((float) i * 0.25f, 0.95f) }, 0.6f);
            break;
        case 3: // a wave in steps
            curve ([&] (float u) { return 0.5f + 0.42f * std::round (std::sin (2.0f * pi * u) * 3.0f) / 3.0f; });
            break;
        case 23: // a wave whose level swells
            curve ([&] (float u) { return 0.5f + 0.45f * std::sin (2.0f * pi * 9.0f * u) * (0.55f - 0.45f * std::cos (4.0f * pi * u)); });
            break;
        case 16: // open and closed steps
            for (int i = 0; i < 6; ++i)
                if (i != 1 && i != 4)
                    g.fillRect (juce::Rectangle<float> (4.5f, r.getHeight() * (i == 2 ? 0.6f : 0.95f)).withBottomY (r.getBottom()).withX (r.getX() + 1.0f + (float) i * 7.0f));
            return;
        case 27: // three formants
            curve ([&] (float u) { return 0.1f + 0.8f * std::exp (-std::pow ((u - 0.22f) / 0.08f, 2.0f)) + 0.6f * std::exp (-std::pow ((u - 0.55f) / 0.08f, 2.0f)) + 0.4f * std::exp (-std::pow ((u - 0.82f) / 0.07f, 2.0f)); });
            break;
        case 15: // a wave and its mirror
            curve ([&] (float u) { return 0.5f + 0.4f * std::sin (2.0f * pi * u); });
            g.strokePath (path, juce::PathStrokeType (1.4f));
            path.clear();
            curve ([&] (float u) { return 0.5f - 0.4f * std::sin (2.0f * pi * u); });
            break;
        case 1: // a shaper that clips harder on one side
            curve ([&] (float u) { return u < 0.4f ? 0.08f + 0.2f * u : juce::jmin (0.92f, 0.16f + (u - 0.4f) * 2.6f); });
            break;
        case 18: // a tilted line
            curve ([&] (float u) { return 0.5f + 0.35f * std::tanh ((u - 0.5f) * 5.0f); });
            break;
        case 5: // evenly spaced teeth
            curve ([&] (float u) { return 0.2f + 0.7f * std::pow (std::abs (std::cos (pi * 4.0f * u)), 6.0f); });
            break;
        case 10: // one slice, again and again
            for (int i = 0; i < 4; ++i)
                path.addTriangle (at ((float) i * 0.25f + 0.02f, 0.05f), at ((float) i * 0.25f + 0.02f, 0.95f), at ((float) i * 0.25f + 0.2f, 0.05f));
            g.fillPath (path);
            return;
        case 8: // the same hit, one ear later
            for (int i = 0; i < 2; ++i)
                g.fillRect (juce::Rectangle<float> (3.0f, r.getHeight() * (i == 0 ? 1.0f : 0.8f)).withBottomY (r.getBottom()).withX (r.getX() + r.getWidth() * (i == 0 ? 0.25f : 0.6f)));
            return;
        case 11: // a hit spread into grains
        case 28: // a loop coming round, quieter each time
            for (int i = 0; i < 8; ++i)
            {
                const auto level = baseOf (type) == 11 ? std::exp (-std::pow (((float) i - 2.5f) / 2.4f, 2.0f)) : std::pow (0.68f, (float) i);
                g.fillRect (juce::Rectangle<float> (2.5f, juce::jmax (1.5f, r.getHeight() * level)).withBottomY (r.getBottom()).withX (r.getX() + (float) i * (r.getWidth() - 2.5f) / 7.0f));
            }
            return;
        case 12: // a spectrum held still
        case 31: // bands that follow a voice
        {
            constexpr float bars[2][9] { { 0.75f, 0.9f, 0.8f, 0.62f, 0.7f, 0.58f, 0.45f, 0.38f, 0.25f }, { 0.35f, 0.6f, 1.0f, 0.85f, 0.4f, 0.65f, 0.8f, 0.35f, 0.2f } };
            const auto width = r.getWidth() / 9.0f;
            for (int i = 0; i < 9; ++i)
                g.fillRect (juce::Rectangle<float> (width - 1.5f, r.getHeight() * bars[baseOf (type) == 31 ? 1 : 0][i]).withBottomY (r.getBottom()).withX (r.getX() + (float) i * width));
            return;
        }
        case 17: // a tape running down
            curve ([&] (float u) { return u < 0.25f ? 0.95f : juce::jmax (0.05f, 0.95f - (u - 0.25f) * 1.8f); });
            break;
        case 19: // plain gain
            curve ([&] (float u) { return 0.5f + 0.42f * std::sin (2.0f * pi * u); });
            break;
        case 24: // partials, each moved the same way
            for (int i = 0; i < 5; ++i)
                g.fillRect (juce::Rectangle<float> (2.0f, r.getHeight() * (1.0f - 0.17f * (float) i)).withBottomY (r.getBottom()).withX (r.getX() + r.getWidth() * (0.08f + 0.2f * (float) i)));
            return;
        case 25: // a note's two sidebands
            for (int i = 0; i < 3; ++i)
                g.fillRect (juce::Rectangle<float> (2.5f, r.getHeight() * (i == 1 ? 0.35f : 0.95f)).withBottomY (r.getBottom()).withX (r.getX() + r.getWidth() * (0.25f + 0.25f * (float) i) - 1.25f));
            return;
        case 26: // a wave and the same an octave down
            curve ([&] (float u) { return 0.72f + 0.2f * std::sin (6.0f * pi * u); });
            path.startNewSubPath (at (0.0f, 0.25f));
            for (int i = 1; i <= 40; ++i)
                path.lineTo (at ((float) i / 40.0f, 0.25f + 0.2f * std::sin (3.0f * pi * (float) i / 40.0f)));
            break;
        default:
            return;
    }
    g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}
} // namespace FxGlyphs
