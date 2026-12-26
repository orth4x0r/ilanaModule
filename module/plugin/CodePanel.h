// ilanaModule step 2b: the CODE box's editor. Faust source in a code editor,
// APPLY (or Ctrl+Enter) compiles it into the box; the box's status (COMPILED,
// or Faust's error) shows under the text.
#pragma once

#include "gui/WindowParts.h"

#include <juce_gui_extra/juce_gui_extra.h>

#include <functional>
#include <string>

namespace ilm
{
class CodePanel : public juce::Component, private juce::Timer
{
public:
    CodePanel (const std::string& code, std::function<void (const std::string&)> apply, std::function<std::string()> status);
    void resized() override;
    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;
    std::string text() const { return document.getAllContent().toStdString(); }
    void applyNow();

private:
    void timerCallback() override;
    juce::CodeDocument document;
    juce::CPlusPlusCodeTokeniser tokeniser; // close enough for Faust's operators and comments
    juce::CodeEditorComponent editor { document, &tokeniser };
    WindowParts::ActionButton apply { "APPLY" };
    std::function<void (const std::string&)> onApply;
    std::function<std::string()> getStatus;
    juce::String status;
};
} // namespace ilm
