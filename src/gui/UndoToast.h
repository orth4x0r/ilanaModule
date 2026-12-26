// The undo note: after a click that throws something away (Remove, Init,
// Clear, a random roll, a load), a small note at the bottom of the page names
// the step with an UNDO key, for a few seconds (Impeccable re-score, H9:
// recover from a slip without knowing the shortcut). ilana picked it
// 2026-10-28 with the shortcut sheet.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "WindowParts.h"

class UndoToast : public juce::Component,
                  private juce::Timer
{
public:
    static constexpr int height = 34;
    static constexpr int shownMs = 4500;

    UndoToast()
    {
        undoButton.setButtonText ("Undo");
       #if JUCE_MAC
        undoButton.setTooltip ("Undo this step (Cmd+Z)");
       #else
        undoButton.setTooltip ("Undo this step (Ctrl+Z)");
       #endif
        undoButton.onClick = [this]
        {
            hide();

            if (const auto run = action; run != nullptr)
                run();
        };
        addAndMakeVisible (undoButton);
        setInterceptsMouseClicks (false, true);
    }

    std::function<void()> onUndo;

    // Whether a step's name is one the note is for: a click that throws
    // something away. (A knob turn, an added route or a move is not.)
    static bool isDestructive (const juce::String& step)
    {
        for (const auto* prefix : { "Remove", "Delete", "Random", "Dice", "Init ", "Load ", "Clear", "Shake" })
            if (step.startsWith (prefix))
                return true;

        return false;
    }

    void show (const juce::String& step)
    {
        undoButton.setButtonText ("Undo");
       #if JUCE_MAC
        undoButton.setTooltip ("Undo this step (Cmd+Z)");
       #else
        undoButton.setTooltip ("Undo this step (Ctrl+Z)");
       #endif
        action = [this] { if (onUndo != nullptr) onUndo(); };
        showText (step, shownMs);
    }

    // After an undo or redo (usability flair, pass 1): what it changed
    // ("Undid F1 RESO 60 % to 25 %") for a moment, with a key that redoes
    // it, or SHOW when the knob is on another page.
    void showNote (const juce::String& note, const juce::String& buttonText, std::function<void()> buttonAction)
    {
        undoButton.setButtonText (buttonText);
        undoButton.setTooltip (buttonText == "Show" ? "Show the page this knob is on"
                                                    : buttonText == "Redo" ? "Redo it" : "Undo it again");
        action = std::move (buttonAction);
        showText (note, noteMs);
    }

    static constexpr int noteMs = 2500;

    // A hint that stays until hidden, with its key (click to assign, UI
    // review 31, item 26: "Click a knob to assign LFO 1", CANCEL).
    void showSticky (const juce::String& note, const juce::String& buttonText, std::function<void()> buttonAction)
    {
        undoButton.setButtonText (buttonText);
        undoButton.setTooltip ("Cancel (Esc)");
        action = std::move (buttonAction);
        showText (note, noteMs);
        stopTimer();
    }

private:
    void showText (const juce::String& step, int milliseconds)
    {
        text = step;
        undoButton.ink = IlanaTheme::accent(); // (the theme's, now)
        if (! std::exchange (hasShadow, getParentComponent() != nullptr))
            FloatShadow::attach (*this, WindowParts::radius);
        setSize (preferredWidth(), height);
        resized();
        setVisible (true);
        toFront (false);
        repaint();
        startTimer (milliseconds);
    }

public:

    void hide()
    {
        stopTimer();
        setVisible (false);
    }

    const juce::String& getText() const { return text; }
    juce::Button& getUndoButton() { return undoButton; }

    int preferredWidth() const
    {
        const auto textWidth = juce::GlyphArrangement::getStringWidthInt (IlanaTheme::font (textSize), text);
        return juce::jlimit (200, 560, 14 + textWidth + Space::s24 + buttonWidth() + 14);
    }

    void resized() override
    {
        undoButton.setBounds (getLocalBounds().removeFromRight (buttonWidth() + 14).withTrimmedRight (14));
    }

    void paint (juce::Graphics& g) override
    {
        WindowParts::paintCard (g, getLocalBounds().toFloat());
        WindowParts::words (g, text, getLocalBounds().withTrimmedLeft (14).withTrimmedRight (buttonWidth() + Space::s16), textSize, IlanaTheme::Ui::text); // off-grid
    }

private:
    static constexpr float textSize = 15.0f;
    int buttonWidth() const { return undoButton.preferredWidth(); }

    void timerCallback() override { hide(); }

    WindowParts::TextAction undoButton { "Undo", 15.3f, true };
    bool hasShadow = false;
    juce::String text;
    std::function<void()> action;
};
