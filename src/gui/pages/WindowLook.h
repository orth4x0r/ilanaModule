// PATCH's floating windows (an effect's, an LFO box's) in the pages' own look (2026-12-24): a plain card with its name
// in its colour, the picture from edge to edge, menus and switches two to a line, then ring knobs in a row.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../ParamControls.h"
#include "PageLook.h"

namespace WindowLook
{
inline constexpr int width = 330, title = 34, display = 96, line = 26, dial = 44, pitch = dial + 34, columns = 4;

inline void paint (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& name, juce::Colour colour)
{
    // (It floats over the canvas: a shadow and a hairline, where the pages' cards have neither.)
    const auto card = bounds.toFloat().reduced (1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (card.translated (0.0f, 2.0f), PageLook::radius);
    g.setColour (IlanaTheme::Ui::panel);
    g.fillRoundedRectangle (card, PageLook::radius);
    g.setColour (IlanaTheme::Ui::line);
    g.drawRoundedRectangle (card, PageLook::radius, 1.0f);
    g.setColour (colour);
    g.setFont (IlanaTheme::font (PageLook::titleSize, true));
    IlanaTheme::drawFitted (g, name, bounds.withHeight (title).withTrimmedLeft (PageLook::inset).withTrimmedRight (80), juce::Justification::centredLeft, 1); // off-grid
}

inline bool isDial (const juce::Component* item) { return dynamic_cast<const KnobControl*> (item) != nullptr; }

inline void style (juce::Component& item)
{
    if (auto* knob = dynamic_cast<KnobControl*> (&item))
    {
        knob->setInlineKnob (false);
        PageLook::styleDial (*knob, dial, 15.0f);
    }
    else if (auto* menu = dynamic_cast<ComboControl*> (&item))
        PageLook::styleMenu (*menu, true);
    else if (auto* toggle = dynamic_cast<ToggleControl*> (&item))
    {
        toggle->setPackedName (ToggleControl::NamePlace::leftFlush);
        toggle->setFlushNameSize (PageLook::noteSize);
    }
}

// The menus and switches, then the knobs, across `width` from `top`; returns the height they take.
inline int layout (const std::vector<juce::Component*>& items, int top)
{
    juce::Rectangle<int> area (0, top, width, 10000); // off-grid
    std::vector<juce::Component*> sides, dials;
    for (auto* item : items)
        (isDial (item) ? dials : sides).push_back (item);
    for (size_t k = 0; k < sides.size(); k += 2)
    {
        auto row = area.removeFromTop (line).reduced (PageLook::inset, 0);
        const auto half = (row.getWidth() - Space::s16) / 2;
        for (size_t s = k; s < juce::jmin (k + 2, sides.size()); ++s)
        {
            sides[s]->setBounds (row.removeFromLeft (half).withSizeKeepingCentre (half, 22)); // off-grid
            row.removeFromLeft (Space::s16);
        }
    }
    if (! dials.empty())
        area.removeFromTop (Space::s8);
    // (A last row with fewer knobs stands in the middle, on the same step.)
    for (size_t k = 0; k < dials.size(); k += (size_t) columns)
    {
        const auto count = (int) juce::jmin ((size_t) columns, dials.size() - k);
        const auto across = juce::jmin (columns, juce::jmax (count, (int) dials.size()));
        const auto cell = (area.getWidth() - 2 * Space::s8) / across;
        const auto row = area.removeFromTop (pitch);
        const auto left = row.getCentreX() - cell * count / 2;
        for (int d = 0; d < count; ++d)
            PageLook::placeDial (static_cast<KnobControl&> (*dials[k + (size_t) d]), left + d * cell + cell / 2, row.getY() + dial / 2, dial, cell);
    }
    return area.getY() - top;
}

// The pop-ups a source's chip opens (AMP ENV, LFO 1, OP PITCH...), as in ilana's pictures of 2026-12-26: the name, its
// menus and what it moves on the title line, the graph from edge to edge, then one row of knobs. (off-grid: the
// pictures' numbers)
namespace Popup
{
inline constexpr int width = 490, wideWidth = 700, graph = 106, tallGraph = 170, knobBand = 86, line = 32, edge = 14, dial = 36;

inline void style (KnobControl& knob) { PageLook::styleDial (knob, dial, 15.2f, 12.6f); }

// Knobs in a row from the left edge, `pitch` apart; the band starts at `top`.
inline void placeKnob (KnobControl& knob, int index, int pitch, int top)
{
    PageLook::placeDial (knob, 34 + index * pitch, top + 34, dial, pitch - 2);
}
} // namespace Popup
} // namespace WindowLook
