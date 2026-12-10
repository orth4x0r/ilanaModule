// ilanaModule's preset bar, in the header, after ilanaSynth's preset display
// (src/gui/HeaderWidgets.h PresetDisplay): one rounded field with < and >
// at its ends (the previous / next patch in the list the patch came from)
// and, between them, where the patch is from over its name, in the accent
// ("FACTORY · BASS · EDITED"). A click on the name opens the browser.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace ilm
{
class PresetBar : public juce::Component, public juce::SettableTooltipClient
{
public:
    PresetBar();

    std::function<void()> onPrev, onNext, onOpen;

    void setPreset (const juce::String& name, const juce::String& where, bool edited);
    void showNotice (const juce::String& text); // a word in place of "where" for a moment ("SAVED")
    juce::String getName() const { return name; }
    juce::String getWhere() const { return where; }
    bool isEdited() const { return edited; }

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

    static constexpr int arrowWidth = 30;

private:
    int zoneAt (juce::Point<int> p) const; // -1 prev, 0 name, 1 next
    juce::String name, where, notice;
    bool edited = false;
    int hover = 2; // (none)
    int noticeCount = 0;
};
} // namespace ilm
