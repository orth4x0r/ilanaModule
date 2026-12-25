// "All controls" (ilana 2026-12-23, PLAY side by side): one oscillator's wide card with everything it has, over the
// page while the columns wait dimmed behind it. Its x, Escape or a click beside it closes it. The card is an OscPage of
// its own, made when it opens and gone when it closes, so the columns never change under it.
#pragma once

#include "OscPage.h"

class OscFullView : public juce::Component
{
public:
    OscFullView (IlanaSynthAudioProcessor& processor, int osc) : processorRef (processor), page (processor)
    {
        addAndMakeVisible (page);
        page.setFullOscillator (osc);
        page.onCloseFull = [this] { close(); };
        page.onModeChanged = [this]
        {
            // (Another type is another height; the oscillator taken away by an undo or a preset takes its card along.)
            if (processorRef.isOscillatorShown (page.getFullOscillator()))
                resized();
            else
                close();
        };
        setWantsKeyboardFocus (true);
    }

    std::function<void()> onClose; // (called later, never from inside a control's own click)
    OscPage& getPage() { return page; }

    void close()
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<OscFullView> (this)]
        {
            if (safe != nullptr && safe->onClose != nullptr)
                safe->onClose();
        });
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (IlanaTheme::Ui::bg.withAlpha (0.72f));
        const auto card = page.getBounds().toFloat();
        for (int ring = 5; ring >= 1; --ring)
        {
            g.setColour (juce::Colours::black.withAlpha (0.16f));
            g.fillRect (card.expanded (0.0f, (float) (2 * ring)));
        }
    }

    void resized() override { page.setBounds (0, 0, getWidth(), page.getMinimumHeight()); }

    void mouseDown (const juce::MouseEvent&) override { close(); }
    // (The wheel does nothing here: the columns under it must not slide away.)
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey)
            return false;
        close();
        return true;
    }

private:
    IlanaSynthAudioProcessor& processorRef;
    OscPage page;
};
