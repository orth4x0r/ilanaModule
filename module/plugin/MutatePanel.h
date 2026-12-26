// ilanaModule identity feature 7, MUTATE: the panel behind the header's
// MUTATE button. MAKE 8 builds eight nearby versions (Mutate.h); click one
// to hear it (a run of them is one undo step), BACK returns to where you started.
// DRIFT lets the free knobs wander while the patch plays. Locks: a box's
// right-click menu ("Lock from Mutate").
#pragma once

#include "Canvas.h"
#include "PanelLook.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace ilm
{
class MutatePanel : public juce::Component
{
public:
    explicit MutatePanel (CanvasHost& host);
    void paint (juce::Graphics&) override;
    void resized() override;

    void makeVariations();
    void audition (int index);
    void updateInfo();
    void back();
    int numVariations() const { return (int) variations.size(); }
    std::function<void()> onEdited;

private:
    void edit (const Patch& next, const juce::String& what);
    void commit (juce::Slider& s, float MutateSettings::* field);
    void settings (const std::function<void (MutateSettings&)>& change);
    CanvasHost& host;
    juce::Label title { {}, "MUTATE" }, amountLabel { {}, "AMOUNT" }, driftLabel { {}, "DRIFT" }, info, driftAmountLabel { {}, "AMOUNT" }, driftRateLabel { {}, "RATE" };
    juce::Slider amount, driftAmount, driftRate;
    WindowParts::ActionButton make { "Make 8", true }, backButton { "Back" };
    WindowParts::WordSwitch drift { "Wander while playing", true };
    juce::OwnedArray<WindowParts::WordTab> picks;
    std::vector<Patch> variations;
    std::string original;
    int current = -1;
};
} // namespace ilm
