// ilanaModule identity feature 8, CABLE TOOLS: the panel a click on a cable
// opens (or its right-click menu's "Cable tools..."). Gain, polarity, curve,
// quantize, slew and a short delay right on the wire (Patch.h CableTools),
// so a patch needs no extra boxes for them. A shaped wire wears a badge.
#pragma once

#include "Canvas.h"
#include "PanelLook.h"
#include "PressCombo.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace ilm
{
class CableToolsPanel : public juce::Component
{
public:
    // `cable` = the cable's ends (Cable::sameEnds finds it again after edits).
    CableToolsPanel (CanvasHost& host, const Cable& cable);
    void paint (juce::Graphics&) override;
    void resized() override;

    // For tests: set and apply one tool as the controls do.
    void setTitle (const juce::String& text, juce::Colour colour); // (the canvas gives the cards' own names)
    void setTools (const CableTools& t, float depth);
    std::function<void()> onEdited;

private:
    void apply();
    void readFrom (const Cable& c);
    CanvasHost& host;
    Cable ends;
    bool audio = false;
    bool depthTouched = false; // the user (or setTools) set the depth; else apply() keeps the cable's own
    juce::Label title, gainLabel { {}, "GAIN" }, polarityLabel { {}, "POLARITY" }, curveLabel { {}, "CURVE" },
        quantizeLabel { {}, "QUANTIZE" }, slewLabel { {}, "SLEW" }, delayLabel { {}, "DELAY" }, info;
    juce::Slider gain, curve, slew, delay;
    PressCombo polarity, quantize;
    WindowParts::TextAction reset { "Reset" };
};
} // namespace ilm
