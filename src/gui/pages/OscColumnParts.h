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

    static juce::Font linkFont() { return juce::Font (IlanaTheme::font (IlanaTheme::TextSize::minInteractive)); }
    static constexpr int plusWidth = 11, height = 20;
    int preferredWidth() const { return plusWidth + juce::GlyphArrangement::getStringWidthInt (linkFont(), text) + 2; }

    void paint (juce::Graphics& g) override
    {
        g.setColour ((isMouseOver() ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2).withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
        const auto y = (float) getHeight() * 0.5f;
        g.fillRect (juce::Rectangle<float> (7.0f, 1.3f).withCentre ({ 3.5f, y }));
        g.fillRect (juce::Rectangle<float> (1.3f, 7.0f).withCentre ({ 3.5f, y }));
        g.setFont (linkFont());
        IlanaTheme::drawFitted (g, text, getLocalBounds().withTrimmedLeft (plusWidth), juce::Justification::centredLeft, 1); // off-grid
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
