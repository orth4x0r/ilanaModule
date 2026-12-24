// The look every page shares since ilana's "Side by side" PLAY (2026-12-23), carried over on 2026-12-24 ("Build all
// six"): plain cards with no outline, a bold coloured name, bare menus, small switches, pictures from edge to edge,
// ring knobs with their names below. PLAY's own numbers.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../IlanaLookAndFeel.h"
#include "../ParamControls.h"

namespace PageLook
{
inline constexpr int margin = 14, topGap = 8, gap = 11, footGap = 8; // the page's edges and the space between its cards
inline constexpr int titleY = 17, header = 32, inset = Space::s12;   // a card's title line, where its picture starts, its text's edge
inline constexpr float radius = 11.0f;
inline constexpr float titleSize = 16.7f, bigTitleSize = 17.8f, menuSize = 15.0f, nameSize = 12.9f, noteSize = 14.3f;

// The cards' area: everything between the top bar and the dock.
inline juce::Rectangle<int> cards (juce::Rectangle<int> page)
{
    return page.withTrimmedTop (topGap).withTrimmedBottom (footGap).reduced (margin, 0);
}

inline juce::Rectangle<int> switchIn (juce::Rectangle<int> card)
{
    return juce::Rectangle<int> (26, 15).withCentre ({ card.getRight() - 22, card.getY() + titleY });
}

inline int titleWidth (const juce::String& title, float size = titleSize)
{
    return juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (size, true)), title);
}

inline void paintChevron (juce::Graphics& g, juce::Point<float> centre, juce::Colour colour)
{
    juce::Path chevron;
    chevron.startNewSubPath (centre.translated (-3.4f, -1.6f));
    chevron.lineTo (centre.translated (0.0f, 1.7f));
    chevron.lineTo (centre.translated (3.4f, -1.6f));
    g.setColour (colour);
    g.strokePath (chevron, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// A line of words on a card's title line, from `x`.
inline void paintNote (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area, juce::Justification place = juce::Justification::centredLeft,
                       juce::Colour colour = IlanaTheme::Ui::text3, float size = noteSize)
{
    const auto f = juce::Font (IlanaTheme::font (size));
    g.setColour (colour);
    g.setFont (f);
    g.drawText (IlanaTheme::fittedHint (text, f, (float) area.getWidth()), area, place, false);
}

inline juce::Rectangle<int> titleLine (juce::Rectangle<int> card)
{
    return juce::Rectangle<int> (card.getX() + inset, card.getY() + titleY - 11, card.getWidth() - 2 * inset, 22);
}

// A card: a plain fill, its name on the title line, a quiet note after it.
inline void paintPanel (juce::Graphics& g, juce::Rectangle<int> card, const juce::String& title = {}, juce::Colour colour = IlanaTheme::Ui::text,
                        const juce::String& note = {}, int noteRoom = 0, float size = titleSize)
{
    g.setColour (IlanaTheme::Ui::panel);
    g.fillRoundedRectangle (card.toFloat(), radius);
    if (title.isEmpty())
        return;
    const auto line = titleLine (card);
    const auto width = titleWidth (title, size);
    g.setColour (colour);
    g.setFont (IlanaTheme::font (size, true));
    g.drawText (title, line.withWidth (width + 4), juce::Justification::centredLeft, false);
    if (note.isNotEmpty())
        paintNote (g, note, line.withTrimmedLeft (width + Space::s12).withTrimmedRight (noteRoom));
}

// A picture that ends its card: square at the top, the card's corners at the foot.
inline juce::Path footShape (juce::Rectangle<float> area)
{
    juce::Path shape;
    shape.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight(), radius, radius, false, false, true, true);
    return shape;
}

inline void paintFootWell (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setColour (IlanaTheme::Ui::well);
    g.fillPath (footShape (area.toFloat()));
}

// A menu as bare words and a chevron, its name (if any) small before it.
inline void styleMenu (juce::ComboBox& box, bool bold = false, float size = menuSize)
{
    auto& properties = box.getProperties();
    properties.set ("packedMenu", true);
    properties.set ("bare", true);
    properties.set ("calmName", true);
    properties.set ("boldValue", bold);
    properties.set ("packedMenuSize", size);
    properties.set ("packedNameSize", nameSize);
}

inline void styleMenu (ComboControl& menu, bool bold = false, float size = menuSize)
{
    menu.setPackedMenu (true);
    styleMenu (menu.getComboBox(), bold, size);
}

// A menu's value in a colour of its own (an oscillator's name).
inline void setMenuColour (juce::ComboBox& box, juce::Colour colour)
{
    const auto value = (juce::int64) colour.getARGB();
    if ((juce::int64) box.getProperties().getWithDefault ("valueColour", (juce::int64) 0) == value)
        return;
    box.getProperties().set ("valueColour", value);
    box.repaint();
}

// The width a menu takes with its longest choice, so nothing beside it moves when the choice does.
inline int menuWidth (const juce::ComboBox& box)
{
    const auto f = IlanaLookAndFeel::packedValueFont (box);
    auto widest = 0;
    for (int i = 0; i < box.getNumItems(); ++i)
        widest = juce::jmax (widest, juce::GlyphArrangement::getStringWidthInt (f, box.getItemText (i)));
    const auto now = juce::GlyphArrangement::getStringWidthInt (f, IlanaLookAndFeel::comboValueText (box));
    return IlanaLookAndFeel::bareNaturalWidth (box) + juce::jmax (0, widest - now);
}

inline void styleSwitch (ToggleControl& toggle)
{
    toggle.showAsSwitch();
    toggle.setBareSwitch (true);
    toggle.getButton().getProperties().set ("switchHeight", 12.0f);
}

inline void styleDial (KnobControl& knob, int dial, float value = 16.7f, float name = nameSize, int nameGap = 3)
{
    knob.setPackedDial ((float) dial);
    knob.setPackedNameSize (name);
    knob.setPackedValueSize (value);
    knob.setPackedValueRoom (Space::s12);
    knob.setCalmName (nameGap);
    knob.setPackedNameWrap (false);
}

inline void placeDial (KnobControl& knob, int centreX, int centreY, int dial, int width)
{
    knob.setBounds (KnobControl::packedBoundsFor ({ centreX - width / 2, centreY - dial / 2, width, dial + 21 }));
}
} // namespace PageLook
