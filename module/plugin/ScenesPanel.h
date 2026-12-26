// ilanaModule identity feature 1, SCENES: the panel behind the header's
// SCENES button. Store the patch as a scene, recall or delete one, pick what
// plays them (off, a macro, the timeline) and lay out the timeline in bars
// (each step: a scene, its length, and whether it glides into the next).
// Every change is one undo step through the editor.
#pragma once

#include "Canvas.h"
#include "PanelLook.h"
#include "PressCombo.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace ilm
{
class ScenesPanel : public juce::Component
{
public:
    explicit ScenesPanel (CanvasHost& host);
    void paint (juce::Graphics&) override;
    void resized() override;
    // Rebuilds the rows from the patch (after any edit).
    void refresh();

    // Tests and the MCP: the same edits the buttons make.
    void storeNew();
    void store (int scene);
    void recall (int scene);
    void remove (int scene);
    void setSource (int source, int macro);
    void addStep();
    // After each edit (the editor refreshes the canvas).
    std::function<void()> onEdited;

private:
    void edit (const std::function<void (Patch&)>& change, const juce::String& what);
    CanvasHost& host;
    juce::Label title { {}, "SCENES" };
    WindowParts::TextAction storeButton { "+ Store scene" }, addStepButton { "+ Step" };
    PressCombo source;
    WindowParts::WordSwitch loop { "Loop" };
    juce::Label sourceLabel { {}, "PLAYED BY" }, timelineLabel { {}, "TIMELINE" };
    juce::OwnedArray<juce::Component> rows;
};
} // namespace ilm
