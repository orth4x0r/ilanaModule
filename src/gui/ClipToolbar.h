// The CLIP engine's title-line controls (moved out of ClipEditor.h, 2026-12-24): GRID, LENGTH and the zoom.
// Included by ClipEditor.h, after the editor they drive.
#pragma once

#include "ClipEditor.h"

// The clip toolbar's names (GRID, LENGTH, ZOOM) in the style of SLOT and MODE
// beside them: the parameter menus' bold tracked caps in text3.
inline void styleToolbarLabel (juce::Label& label)
{
    label.setJustificationType (juce::Justification::centredLeft);
    label.setBorderSize ({ 0, 4, 0, 1 });
    label.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true).withKerningFactor (0.07f));
    label.setColour (juce::Label::textColourId, IlanaTheme::Ui::text3);
}

// GRID: the piano roll's snap, a menu like the parameter combos (a view
// setting of the roll, not part of the patch).
class ClipGridControl : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    ClipGridControl (ClipEditor& editorIn, const juce::String& labelText)
        : editor (editorIn)
    {
        label.setText (labelText, juce::dontSendNotification);
        styleToolbarLabel (label);
        addAndMakeVisible (label);

        for (int i = 0; i < ClipEditor::numGrids; ++i)
        {
            if (i == 4)
                combo.addSeparator();

            combo.addItem (ClipEditor::gridName (i), i + 1);
        }

        combo.setSelectedId (editor.getGrid() + 1, juce::dontSendNotification);
        combo.onChange = [this] { editor.setGrid (combo.getSelectedId() - 1); };
        addAndMakeVisible (combo);
        setTooltip ("Grid\nWhere the piano roll's notes snap, and how far the left / right arrows nudge them (T: triplets).");
        combo.setTooltip (getTooltip());
    }

    // Bare words and a chevron, its name before the value (SEQ's cards).
    void setBare()
    {
        bare = true;
        PageLook::styleMenu (combo);
        combo.getProperties().set ("textPrefix", label.getText());
        label.setVisible (false);
        resized();
    }
    juce::ComboBox& getComboBox() { return combo; }

    void resized() override
    {
        auto area = getLocalBounds();
        if (bare)
        {
            combo.setBounds (area);
            return;
        }
        label.setBounds (area.removeFromTop (13));
        combo.setBounds (area.removeFromTop (24));
    }

private:
    ClipEditor& editor;
    juce::ComboBox combo;
    juce::Label label;
    bool bare = false;
};

// LENGTH: the clip's length in bars, a menu like the parameter combos (it is
// part of the clip, so it is saved with the clips, not a parameter).
class ClipBarsControl : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    ClipBarsControl (IlanaSynthAudioProcessor& processor, const juce::String& labelText)
        : processorRef (processor)
    {
        label.setText (labelText, juce::dontSendNotification);
        styleToolbarLabel (label);
        addAndMakeVisible (label);

        for (int bars = 1; bars <= ClipState::maxBars; ++bars)
            combo.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);

        addAndMakeVisible (combo);
        combo.onChange = [this]
        {
            if (updating)
                return;

            processorRef.performEdit ("Clip length", [this]
            {
                auto clip = processorRef.getClipState().getClip (currentIndex());
                clip.bars = combo.getSelectedId();
                processorRef.getClipState().setClip (currentIndex(), clip);
                processorRef.clipsEdited();
            });
        };
        setTooltip ("Length\nHow many bars (of four beats) the clip lasts before it loops.");
        combo.setTooltip (getTooltip());
        refresh();
    }

    // Shows the chosen clip's length (called on a timer by the page).
    void refresh()
    {
        const auto bars = processorRef.getClipState().getClip (currentIndex()).bars;

        if (combo.getSelectedId() != bars)
        {
            updating = true;
            combo.setSelectedId (bars, juce::dontSendNotification);
            updating = false;
        }
    }

    // Bare words and a chevron, its name before the value (SEQ's cards).
    void setBare()
    {
        bare = true;
        PageLook::styleMenu (combo);
        combo.getProperties().set ("textPrefix", label.getText());
        label.setVisible (false);
        resized();
    }
    juce::ComboBox& getComboBox() { return combo; }

    void resized() override
    {
        auto area = getLocalBounds();
        if (bare)
        {
            combo.setBounds (area);
            return;
        }
        label.setBounds (area.removeFromTop (13));
        combo.setBounds (area.removeFromTop (24));
    }

private:
    int currentIndex() const
    {
        return juce::jlimit (0, ClipState::numClips - 1, juce::roundToInt (GenerativeWidgets::read (processorRef, "clip_index")));
    }

    IlanaSynthAudioProcessor& processorRef;
    juce::ComboBox combo;
    juce::Label label;
    bool updating = false, bare = false;
};

// ZOOM: the piano roll's zoom in time, out / fit / in, under a label like the
// menus beside it (the wheel with Ctrl does the same around the pointer).
class ClipZoomControl : public juce::Component,
                        private juce::Timer
{
public:
    ClipZoomControl (ClipEditor& editorIn, const juce::String& labelText)
        : editor (editorIn)
    {
        label.setText (labelText, juce::dontSendNotification);
        styleToolbarLabel (label);
        addAndMakeVisible (label);

        out.setButtonText (juce::CharPointer_UTF8 ("\xe2\x88\x92"));
        in.setButtonText ("+");
        fit.setButtonText ("FIT");
        out.setTooltip ("Zoom out in time (Ctrl+wheel over the roll zooms around the pointer)");
        in.setTooltip ("Zoom in in time (Ctrl+wheel over the roll zooms around the pointer)");
        out.onClick = [this] { editor.zoomBy (0.5f); refresh(); };
        in.onClick = [this] { editor.zoomBy (2.0f); refresh(); };
        fit.onClick = [this] { editor.zoomToFit(); refresh(); };

        for (auto* button : { &out, &fit, &in })
            addAndMakeVisible (button);

        refresh();
        startTimerHz (8);
    }

    // Without its name, on a card's title line.
    void setBare()
    {
        bare = true;
        label.setVisible (false);
        fit.setButtonText ("Fit");
        for (auto* button : { &out, &fit, &in })
            button->setCentred();
        resized();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        if (bare)
        {
            out.setBounds (area.removeFromLeft (22));
            in.setBounds (area.removeFromRight (22));
            fit.setBounds (area);
            return;
        }
        label.setBounds (area.removeFromTop (13));
        auto row = area.removeFromTop (24);
        const auto sideWidth = juce::jmin (28, row.getWidth() / 4);
        out.setBounds (row.removeFromLeft (sideWidth));
        in.setBounds (row.removeFromRight (sideWidth));
        fit.setBounds (row.reduced (3, 0));
    }

private:
    // A greyed FIT says why (review 8, S8-39).
    void refresh()
    {
        const auto zoomed = editor.getZoom() > 1.001f;
        fit.setEnabled (zoomed);
        out.setEnabled (zoomed);
        fit.setTooltip (zoomed ? "Fit\nShow the whole clip (or double-click the roll's ruler)."
                               : "Fit\nThe whole clip is shown already: zoom in with + (or Ctrl+wheel over the roll) first.");
    }

    void timerCallback() override { refresh(); }

    ClipEditor& editor;
    juce::Label label;
    WordButton out, fit, in;
    bool bare = false;
};
