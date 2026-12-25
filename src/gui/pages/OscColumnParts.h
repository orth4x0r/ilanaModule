// The small parts of PLAY's oscillator columns (ilana 2026-12-23, "Side by side"): the quiet "+ Warp 2" links for what
// is off, and the slider under the columns.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../IlanaLookAndFeel.h"

// "+ Warp 2": something this oscillator could use and does not. Words, no box.
class QuietLink : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    std::function<void()> onClick;

    void setText (const juce::String& newText)
    {
        if (text == newText)
            return;
        text = newText;
        repaint();
    }
    const juce::String& getText() const { return text; }

    // A link with no "+": it goes somewhere instead of adding something.
    void setPlain() { plain = true; }

    // The one thing a card's title line offers ("+ Add modulation"): in the title's own white.
    void setBright() { bright = true; }

    // Over something drawn (PATCH's cables): its words stay readable.
    void setGround (juce::Colour colour) { ground = colour; }

    static juce::Font linkFont() { return juce::Font (IlanaTheme::font (IlanaTheme::TextSize::minInteractive)); }
    static constexpr int plusWidth = 11, height = 20;
    int preferredWidth() const { return (plain ? 0 : plusWidth) + juce::GlyphArrangement::getStringWidthInt (linkFont(), text) + 2; }

    void paint (juce::Graphics& g) override
    {
        if (! ground.isTransparent())
        {
            g.setColour (ground);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
        }
        g.setColour ((isMouseOver() || bright ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2).withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
        const auto y = (float) getHeight() * 0.5f;
        if (! plain)
        {
            g.fillRect (juce::Rectangle<float> (7.0f, 1.3f).withCentre ({ 3.5f, y }));
            g.fillRect (juce::Rectangle<float> (1.3f, 7.0f).withCentre ({ 3.5f, y }));
        }
        g.setFont (linkFont());
        IlanaTheme::drawFitted (g, text, getLocalBounds().withTrimmedLeft (plain ? 0 : plusWidth), juce::Justification::centredLeft, 1); // off-grid
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseUp (const juce::MouseEvent& event) override
    {
        if (isEnabled() && onClick != nullptr && ! event.mods.isPopupMenu() && getLocalBounds().contains (event.getPosition()))
            onClick();
    }

private:
    juce::String text;
    juce::Colour ground;
    bool plain = false, bright = false;
};

// A button as plain words (or, with no words to show, a small cross): "Switch to FM / DX7", "OP PITCH · OP LFO".
class WordButton : public juce::TextButton
{
public:
    explicit WordButton (bool crossOnly = false) : cross (crossOnly) {}

    int preferredWidth() const { return juce::GlyphArrangement::getStringWidthInt (QuietLink::linkFont(), getButtonText()) + 2; }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        if (lit)
        {
            // (One of two, or a mode that is on: its own fill, dark words.)
            if (getToggleState())
            {
                g.setColour (IlanaTheme::accent());
                g.fillRoundedRectangle (getLocalBounds().toFloat(), 5.0f);
            }
            g.setColour (getToggleState() ? IlanaTheme::Ui::header : over ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::minInteractive, getToggleState()));
            g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred, false);
            return;
        }
        if (centred && getToggleState())
        {
            g.setColour (IlanaTheme::Ui::hover);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
        }
        g.setColour ((over || getToggleState() || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2).withMultipliedAlpha (isEnabled() ? 1.0f : 0.45f));
        if (cross)
        {
            const auto c = getLocalBounds().toFloat().getCentre();
            g.drawLine ({ c.translated (-3.5f, -3.5f), c.translated (3.5f, 3.5f) }, 1.4f);
            g.drawLine ({ c.translated (-3.5f, 3.5f), c.translated (3.5f, -3.5f) }, 1.4f);
            return;
        }
        if (strong)
            g.setColour (IlanaTheme::Ui::text);
        g.setFont (strong ? juce::Font (IlanaTheme::font (14.5f, true)) : QuietLink::linkFont());
        IlanaTheme::drawFitted (g, getButtonText(), getLocalBounds(), centred ? juce::Justification::centred : left ? juce::Justification::centredLeft : juce::Justification::centredRight, 1);
    }

    // Words in the middle of a button that can stay lit (a tool: "Draw").
    void setCentred() { centred = true; }
    void setStrong() { strong = true; } // (a reading that is also a button: "100%")
    void setLeft() { left = true; } // (words that start on their edge)

    // The chosen one filled in the accent ("Chain 1").
    void setLit() { lit = true; }

private:
    bool cross = false, centred = false, lit = false, left = false, strong = false;
};

// "+ Effect" on a title line, as a button (the tests and the keyboard press it).
class PlusWordButton : public juce::TextButton
{
public:
    explicit PlusWordButton (const juce::String& words) : juce::TextButton (words) {}

    static juce::Font wordFont() { return juce::Font (IlanaTheme::font (14.5f)); }
    static constexpr int plusWidth = 13;
    int preferredWidth() const { return plusWidth + juce::GlyphArrangement::getStringWidthInt (wordFont(), getButtonText()) + 2; }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto y = (float) getHeight() * 0.5f;
        g.setColour (over || hasKeyboardFocus (false) ? IlanaTheme::accent() : IlanaTheme::Ui::text);
        g.fillRect (juce::Rectangle<float> (8.4f, 1.4f).withCentre ({ 4.2f, y }));
        g.fillRect (juce::Rectangle<float> (1.4f, 8.4f).withCentre ({ 4.2f, y }));
        g.setFont (wordFont());
        IlanaTheme::drawFitted (g, getButtonText(), getLocalBounds().withTrimmedLeft (plusWidth), juce::Justification::centredLeft, 1);
    }
};

// A header's plain glyph button (the "+" that adds an oscillator): no box, brighter under the mouse.
class PlusButton : public juce::TextButton
{
public:
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto c = getLocalBounds().toFloat().getCentre();
        g.setColour (over || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.fillRoundedRectangle (juce::Rectangle<float> (11.0f, 1.8f).withCentre (c), 0.9f);
        g.fillRoundedRectangle (juce::Rectangle<float> (1.8f, 11.0f).withCentre (c), 0.9f);
    }
};

// The slider under the columns (more than three oscillators): a bright thumb as wide as the part in view.
class OscColumnBar : public juce::ScrollBar
{
public:
    OscColumnBar() : juce::ScrollBar (false) {}

    void paint (juce::Graphics& g) override
    {
        const auto track = getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), 5.0f); // off-grid
        g.setColour (IlanaTheme::Ui::track);
        g.fillRoundedRectangle (track, 2.5f);
        const auto total = getMaximumRangeLimit() - getMinimumRangeLimit();
        if (total <= 0.0)
            return;
        const auto left = (float) ((getCurrentRangeStart() - getMinimumRangeLimit()) / total) * track.getWidth();
        const auto width = juce::jmin (track.getWidth(), (float) (getCurrentRangeSize() / total) * track.getWidth());
        g.setColour (isMouseOverOrDragging() ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.fillRoundedRectangle (juce::Rectangle<float> (track.getX() + left, track.getY(), width, track.getHeight()), 2.5f);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
};
