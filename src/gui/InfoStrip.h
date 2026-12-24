#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "IlanaLookAndFeel.h"
#include "AnimationUtils.h"

// The live line: what a control says while you work it (a knob's full value during a drag, the range while you type
// one), over the tabs in the header, where nothing is needed meanwhile. What a control is for is its tooltip's to say
// (until 2026-12-23 this line repeated it while the mouse rested; one top bar has no spare row for that). Never takes a click.
class InfoStrip : public juce::Component,
                  private IlanaAnim::FrameTimer
{
public:
    // Shown at once, until the control clears it (usability flair, pass 3).
    // Message thread only; a window shows only its own.
    struct Live
    {
        juce::Component::SafePointer<juce::Component> owner;
        juce::String title, description;
        bool warning = false;
    };
    static Live& live()
    {
        static Live line;
        return line;
    }
    static void say (juce::Component& owner, const juce::String& title, const juce::String& description, bool warning = false)
    {
        live() = { &owner, title, description, warning };
    }
    static void clear (juce::Component& owner)
    {
        if (live().owner == &owner)
            live() = {};
    }

    InfoStrip()
    {
        setInterceptsMouseClicks (false, false);
        startTimerHz (20);
    }

    // Whether the line is showing, and what it says, for the tests.
    bool isShowingLine() const { return target > 0.5f; }
    juce::String getShownTitle() const { return isShowingLine() ? title : juce::String(); }

    void paint (juce::Graphics& g) override
    {
        if (shown <= 0.01f)
            return;

        g.setOpacity (juce::jlimit (0.0f, 1.0f, shown));
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (IlanaTheme::Ui::header);
        g.fillRect (bounds);

        auto textArea = getLocalBounds();
        const auto titleFont = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::body, true));
        const auto titleWidth = juce::jmin (280, juce::GlyphArrangement::getStringWidthInt (titleFont, title) + 16);

        g.setColour (warning ? juce::Colour (0xffff5656) : IlanaTheme::accent());
        g.setFont (titleFont);
        g.drawText (title, textArea.removeFromLeft (titleWidth), juce::Justification::centredLeft, true);

        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body));
        const auto descriptionArea = textArea.reduced (0, 2);
        IlanaTheme::drawFitted (g, description, descriptionArea, juce::Justification::centredLeft, 2);
    }

    // Reads the live line now (the timer does, 20 times a second; the tests call it).
    void refresh() { step(); }

private:
    void timerCallback() override { step(); }

    void step()
    {
        const auto& line = live();
        const auto mine = line.owner != nullptr && line.title.isNotEmpty() && line.owner->getTopLevelComponent() == getTopLevelComponent();
        if (mine && (line.title != title || line.description != description || line.warning != warning))
        {
            title = line.title;
            description = line.description;
            warning = line.warning;
            repaint();
        }
        target = mine ? 1.0f : 0.0f;
        if (shown == target)
            return;
        shown = mine ? 1.0f : juce::jmax (0.0f, shown - 0.5f * frameTicks());
        repaint();
    }

    juce::String title, description;
    float shown = 0.0f, target = 0.0f;
    bool warning = false;
};
