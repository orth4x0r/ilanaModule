// ilanaModule identity feature 6, PERFORM: a play page built from the patch:
// the macros it uses (big knobs, the host's Macro parameters), its scenes
// (a click jumps there: the macro's place when a macro plays them, else the
// scene is recalled) and every Throw box's pads (held while pressed; never
// saved, never an undo step). The editor shows it first when the patch has
// anything to play; the canvas is the PATCH tab.
#pragma once

#include "Canvas.h"
#include "ModuleProcessor.h"
#include "gui/HeldSliderAttachment.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace ilm
{
class PerformView : public juce::Component,
                    private juce::Timer
{
public:
    PerformView (ModuleProcessor& processor, CanvasHost& host);
    ~PerformView() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void refresh();
    // Whether the patch has anything to play here (macros in use, scenes, a Throw box).
    static bool hasSomething (const Patch& p);
    // Tests: press or let go of a Throw pad, jump to a scene.
    void pressPad (int moduleId, int pad, bool down);
    void jumpToScene (int scene);
    int numPads() const { return pads.size(); }
    int numMacroKnobs() const { return knobs.size(); }

private:
    ModuleProcessor& processor;
    CanvasHost& host;
    juce::OwnedArray<juce::Slider> knobs;
    juce::OwnedArray<HeldSliderAttachment> attachments; // (after knobs: gone first)
    juce::OwnedArray<juce::Label> knobLabels;
    juce::OwnedArray<juce::TextButton> sceneButtons;
    juce::OwnedArray<juce::Component> pads;
    struct Section { juce::String title; juce::Rectangle<int> area; };
    std::vector<Section> sections;
    std::vector<int> throwBoxes;
    std::vector<juce::String> macroTargets; // per knob: what it moves ("FILTER CUTOFF, VCA GAIN")
    int scrollY = 0;                        // the page's scroll (many Throw rows)
    int activeScene() const;                // the scene the macro sits on, or -1
    void timerCallback() override { repaint(); } // (values and the lit scene follow the host)
};
} // namespace ilm
