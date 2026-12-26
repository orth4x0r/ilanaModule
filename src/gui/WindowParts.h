#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

#include "FloatShadow.h"
#include "HeaderWidgets.h"
#include "IlanaLookAndFeel.h"

// What every window and pop-up is made of (ilana 2026-12-26, "Build all of it, both synths"; the pictures are in
// ui-rethink-windows-2026-12-26): a plain card with a soft shadow, a title, words for the quiet actions, one filled
// button for the main one, a dark search field, a list of categories with their dots and counts.
namespace WindowParts
{
inline constexpr float radius = 11.0f;
inline constexpr float titleSize = 16.7f, textSize = 14.5f, noteSize = 13.4f, capsSize = 12.9f; // (12.2, 10.6, 9.8 and 9.4 px in the pictures)
inline const juce::Colour favourite { 0xfff2c83d };

inline int textWidth (const juce::String& text, float size, bool bold = false)
{
    return juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (size, bold)), text) + 1;
}

inline void words (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area, float size, juce::Colour colour,
                   bool bold = false, juce::Justification place = juce::Justification::centredLeft)
{
    g.setColour (colour);
    g.setFont (IlanaTheme::font (size, bold));
    IlanaTheme::drawFitted (g, text, area, place, 1);
}

// A window's card. `lifted`: a small window's, a step lighter than the page's cards it floats over.
inline void paintCard (juce::Graphics& g, juce::Rectangle<float> card, bool lifted = true)
{
    g.setColour (lifted ? IlanaTheme::Ui::panel.interpolatedWith (IlanaTheme::Ui::raised, 0.55f) : IlanaTheme::Ui::panel);
    g.fillRoundedRectangle (card, radius);
}

inline void paintRule (juce::Graphics& g, juce::Rectangle<int> line)
{
    g.setColour (juce::Colours::white.withAlpha (0.065f));
    g.fillRect (line.withHeight (1));
}

// A dark field with a magnifier; the text editor sits on it.
inline void paintSearch (juce::Graphics& g, juce::Rectangle<float> box)
{
    g.setColour (IlanaTheme::Ui::well);
    g.fillRoundedRectangle (box, 7.0f);
    const auto centre = juce::Point<float> (box.getX() + 14.0f, box.getCentreY() - 0.6f);
    g.setColour (IlanaTheme::Ui::text2);
    g.drawEllipse (juce::Rectangle<float> (7.6f, 7.6f).withCentre (centre), 1.4f);
    g.drawLine ({ centre.translated (2.9f, 2.9f), centre.translated (5.8f, 5.8f) }, 1.5f);
}

inline void styleSearch (juce::TextEditor& search, const juce::String& hint, juce::Colour colour)
{
    search.setTextToShowWhenEmpty (hint, IlanaTheme::Ui::text3);
    for (const auto id : { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId, juce::TextEditor::shadowColourId })
        search.setColour (id, juce::Colours::transparentBlack);
    search.setColour (juce::TextEditor::textColourId, IlanaTheme::Ui::text);
    search.setColour (juce::TextEditor::highlightColourId, colour.withAlpha (0.35f));
    search.setFont (juce::Font (IlanaTheme::font (textSize)));
    search.setIndents (0, 4);
}

// A graph's or a list's dark bed.
inline void paintWell (juce::Graphics& g, juce::Rectangle<float> bed, float corner = 8.0f)
{
    g.setColour (IlanaTheme::Ui::well);
    g.fillRoundedRectangle (bed, corner);
}

// A field to type in, dark and with no outline.
inline void styleField (juce::TextEditor& field)
{
    field.setColour (juce::TextEditor::backgroundColourId, IlanaTheme::Ui::well);
    for (const auto id : { juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId, juce::TextEditor::shadowColourId })
        field.setColour (id, juce::Colours::transparentBlack);
    field.setColour (juce::TextEditor::textColourId, IlanaTheme::Ui::text);
    field.setFont (juce::Font (IlanaTheme::font (textSize)));
    field.setIndents (Space::s8, 0);
    field.setJustification (juce::Justification::centredLeft);
}

// The window's main action (filled in the accent) or an ordinary one (a raised key).
class ActionButton : public juce::TextButton
{
public:
    explicit ActionButton (const juce::String& text = {}, bool isMain = false) : juce::TextButton (text), main (isMain) {}

    std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)> glyph; // (drawn left of the words)
    void setMain (bool shouldBeMain) { main = shouldBeMain; repaint(); }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto box = getLocalBounds().toFloat();
        const auto lit = over || down || getToggleState();
        const auto fill = main ? IlanaTheme::accent().interpolatedWith (juce::Colours::white, down || getToggleState() ? 0.28f : over ? 0.12f : 0.0f)
                               : lit ? IlanaTheme::Ui::hover.brighter (0.08f) : IlanaTheme::Ui::hover.withAlpha (0.75f);
        g.setColour (fill.withMultipliedAlpha (isEnabled() ? 1.0f : 0.4f));
        g.fillRoundedRectangle (box, 8.0f);
        if (hasKeyboardFocus (false))
        {
            g.setColour (IlanaTheme::Ui::text.withAlpha (0.7f));
            g.drawRoundedRectangle (box.reduced (0.75f), 7.5f, 1.5f);
        }
        const auto ink = (main ? IlanaTheme::Ui::header : IlanaTheme::Ui::text).withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f);
        const juce::Font font (IlanaTheme::font (15.3f, main));
        g.setFont (font);
        g.setColour (ink);
        auto area = getLocalBounds();
        if (glyph != nullptr)
        {
            const auto room = 16;
            const auto across = room + juce::GlyphArrangement::getStringWidthInt (font, getButtonText());
            area = area.withSizeKeepingCentre (juce::jmin (across, getWidth()), getHeight());
            glyph (g, area.removeFromLeft (room).toFloat().withSizeKeepingCentre (11.0f, 11.0f).translated (-2.0f, 0.0f), ink);
            g.setColour (ink);
            g.setFont (font);
        }
        IlanaTheme::drawFitted (g, getButtonText(), area, juce::Justification::centred, 1);
    }

private:
    bool main = false;
};

// A quiet action as words, with a small drawing before them if it has one.
class TextAction : public juce::TextButton
{
public:
    explicit TextAction (const juce::String& text = {}, float fontSize = textSize, bool isBold = false) : juce::TextButton (text), size (fontSize), bold (isBold) {}

    std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)> glyph;
    juce::Colour ink { IlanaTheme::Ui::text2 };
    int preferredWidth() const { return textWidth (getButtonText(), size, bold) + (glyph != nullptr ? glyphRoom : 0) + 2; }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto colour = (over || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : ink).withMultipliedAlpha (isEnabled() ? 1.0f : 0.45f);
        auto area = getLocalBounds();
        if (glyph != nullptr)
            glyph (g, area.removeFromLeft (glyphRoom).toFloat().withSizeKeepingCentre (12.0f, 12.0f).translated (-2.5f, 0.0f), colour);
        words (g, getButtonText(), area, size, colour, bold);
    }

private:
    static constexpr int glyphRoom = 17;
    float size;
    bool bold;
};

// One of a few views to pick from: the one shown stands on a raised key.
class WordTab : public juce::TextButton
{
public:
    explicit WordTab (const juce::String& text = {}) : juce::TextButton (text) {}
    int preferredWidth() const { return textWidth (getButtonText(), textSize, true) + 2 * Space::s12; }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto shown = getToggleState();
        if (shown || over)
        {
            g.setColour (IlanaTheme::Ui::hover.withAlpha (shown ? 0.85f : 0.4f));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.5f);
        }
        words (g, getButtonText(), getLocalBounds(), textSize, shown || over || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2, shown, juce::Justification::centred);
    }
};

// A window's own small keys at its top right. The text stays the button's name (keyboard, tests, readers).
class GlyphButton : public juce::TextButton
{
public:
    enum class Glyph { cross, window, star };
    explicit GlyphButton (Glyph which, const juce::String& text = {}) : juce::TextButton (text), glyph (which) {}

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto c = getLocalBounds().toFloat().getCentre();
        g.setColour (over || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        if (glyph == Glyph::cross)
        {
            g.drawLine ({ c.translated (-3.6f, -3.6f), c.translated (3.6f, 3.6f) }, 1.5f);
            g.drawLine ({ c.translated (-3.6f, 3.6f), c.translated (3.6f, -3.6f) }, 1.5f);
        }
        else if (glyph == Glyph::window)
        {
            juce::Path front, back;
            front.addRectangle (juce::Rectangle<float> (8.0f, 8.0f).withCentre (c.translated (-1.8f, 1.8f)));
            back.startNewSubPath (c.translated (-2.2f, -2.4f));
            back.lineTo (c.translated (-2.2f, -5.6f));
            back.lineTo (c.translated (5.6f, -5.6f));
            back.lineTo (c.translated (5.6f, 2.2f));
            back.lineTo (c.translated (2.4f, 2.2f));
            g.strokePath (front, juce::PathStrokeType (1.3f));
            g.strokePath (back, juce::PathStrokeType (1.3f));
        }
        else
        {
            if (getToggleState())
                g.setColour (favourite);
            g.fillPath (IlanaIcons::make (getToggleState() ? IlanaIcons::Icon::Star : IlanaIcons::Icon::StarOutline,
                                          juce::Rectangle<float> (14.0f, 14.0f).withCentre (c)));
        }
    }

private:
    Glyph glyph;
};

// "Sort  Name v": a name, the choice, a chevron. A click opens its menu.
class QuietMenu : public juce::TextButton
{
public:
    explicit QuietMenu (const juce::String& nameIn) : title (nameIn) {}

    void setChoice (const juce::String& text) { if (choice != text) { choice = text; repaint(); } }
    const juce::String& getChoice() const { return choice; }
    int preferredWidth() const { return textWidth (title, noteSize) + 7 + textWidth (choice, textSize) + 17; }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        auto area = getLocalBounds();
        words (g, title, area.removeFromLeft (textWidth (title, noteSize) + 7), noteSize, IlanaTheme::Ui::text3);
        const auto room = juce::jmin (textWidth (choice, textSize), area.getWidth() - 15);
        words (g, choice, area.removeFromLeft (room), textSize, IlanaTheme::Ui::text);
        juce::Path chevron;
        const auto c = juce::Point<float> ((float) area.getX() + 9.5f, (float) getHeight() * 0.5f);
        chevron.startNewSubPath (c.translated (-3.2f, -1.7f));
        chevron.lineTo (c.translated (0.0f, 1.7f));
        chevron.lineTo (c.translated (3.2f, -1.7f));
        g.setColour (over || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.strokePath (chevron, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    juce::String title, choice;
};

// A switch with its words before it.
class WordSwitch : public juce::TextButton
{
public:
    explicit WordSwitch (const juce::String& text = {}, bool wordsAfter = false) : juce::TextButton (text), after (wordsAfter) { setClickingTogglesState (true); }

    static constexpr int switchWidth = 21, switchHeight = 12;
    juce::Colour onColour; // (the accent unless the window has a colour of its own)
    int preferredWidth() const { return textWidth (getButtonText(), textSize) + 10 + switchWidth; }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        auto area = getLocalBounds();
        const auto knob = (after ? area.removeFromLeft (switchWidth) : area.removeFromRight (switchWidth)).toFloat().withSizeKeepingCentre ((float) switchWidth, (float) switchHeight);
        IlanaTheme::paintSwitch (g, knob, IlanaTheme::fade (*this, 0, getToggleState() ? 1.0f : 0.0f), onColour.isTransparent() ? IlanaTheme::accent() : onColour, over ? 1.0f : 0.0f);
        words (g, getButtonText(), after ? area.withTrimmedLeft (Space::s8) : area.withTrimmedRight (Space::s8), textSize, over || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
    }

private:
    bool after = false;
};

// The groups down a browser's left side: a dot in each one's colour, its name, how many it holds.
class CategoryList : public juce::Component,
                     public juce::TooltipClient
{
public:
    struct Entry
    {
        juce::String key, label;
        int count = 0; // (-1: a place with no number)
        juce::Colour colour;
        bool gapBefore = false;
        bool star = false; // (the favourites: a star in the dot's place)
        juce::String tip;
    };

    std::vector<Entry> entries;
    juce::String selected;
    bool marks = true; // (dots and stars before the names; the wavetables' groups have none)
    std::function<void (const juce::String&)> onSelect, onMenu; // (a click, a right-click)

    juce::String getTooltip() override { return juce::isPositiveAndBelow (hovered, (int) entries.size()) ? entries[(size_t) hovered].tip : juce::String(); }

    void paint (juce::Graphics& g) override
    {
        for (size_t i = 0; i < entries.size(); ++i)
        {
            const auto& entry = entries[i];
            const auto row = rowBounds ((int) i);
            const auto isSelected = entry.key == selected;

            if (entry.gapBefore)
                paintRule (g, { row.getX() + Space::s6, row.getY() - gap / 2 - 1, row.getWidth() - 2 * Space::s6, 1 });

            if (isSelected || (int) i == hovered)
            {
                g.setColour (IlanaTheme::Ui::hover.withAlpha (isSelected ? 0.85f : 0.4f));
                g.fillRoundedRectangle (row.toFloat(), 6.5f);
            }

            auto line = row.reduced (Space::s6, 0);
            const auto mark = line.removeFromLeft (marks ? 20 : Space::s4).toFloat().withTrimmedRight (6.0f);
            if (entry.star)
            {
                g.setColour (favourite);
                g.fillPath (IlanaIcons::make (IlanaIcons::Icon::Star, mark.withSizeKeepingCentre (13.0f, 13.0f)));
            }
            else if (! entry.colour.isTransparent())
            {
                g.setColour (entry.colour);
                g.fillEllipse (mark.withSizeKeepingCentre (6.8f, 6.8f));
            }

            if (entry.count >= 0)
                words (g, juce::String (entry.count), line.removeFromRight (36).withTrimmedRight (Space::s4), 13.7f,
                       isSelected ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3, false, juce::Justification::centredRight);
            words (g, entry.label, line, 15.3f, isSelected ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2, isSelected);
        }
    }

    void mouseMove (const juce::MouseEvent& event) override { setHovered (rowAt (event.y)); }
    void mouseExit (const juce::MouseEvent&) override { setHovered (-1); }

    void mouseDown (const juce::MouseEvent& event) override
    {
        if (const auto row = rowAt (event.y); juce::isPositiveAndBelow (row, (int) entries.size()))
        {
            if (event.mods.isPopupMenu())
            {
                if (onMenu != nullptr)
                    onMenu (juce::String (entries[(size_t) row].key));
                return;
            }
            selected = entries[(size_t) row].key;
            repaint();
            if (onSelect != nullptr)
                onSelect (selected);
        }
    }

private:
    static constexpr int gap = 9; // off-grid

    // The rows keep the picture's step while they fit, and close up in a lower window.
    float step() const
    {
        auto gaps = 0;
        for (const auto& entry : entries)
            gaps += entry.gapBefore ? gap : 0;
        return entries.empty() ? 24.4f : juce::jmin (24.4f, (float) (getHeight() - gaps) / (float) entries.size());
    }

    juce::Rectangle<int> rowBounds (int index) const
    {
        auto y = 0.0f;
        const auto rowStep = step();
        for (int i = 0; i <= index && i < (int) entries.size(); ++i)
            y += (entries[(size_t) i].gapBefore ? (float) gap : 0.0f) + (i < index ? rowStep : 0.0f);
        return { 0, juce::roundToInt (y), getWidth(), (int) rowStep - 2 };
    }

    int rowAt (int y) const
    {
        for (int i = 0; i < (int) entries.size(); ++i)
            if (rowBounds (i).expanded (0, 1).contains (getWidth() / 2, y))
                return i;
        return -1;
    }

    void setHovered (int row)
    {
        if (row != hovered)
        {
            hovered = row;
            repaint();
        }
    }

    int hovered = -1;
};
} // namespace WindowParts
