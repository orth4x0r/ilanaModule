// A name to type, in a small call-out (a group's): Return or the button keeps
// it, Escape or a press outside drops it.
#pragma once

#include "PanelLook.h"

#include <functional>

namespace ilm
{
class NamePanel : public juce::Component
{
public:
    NamePanel (const juce::String& titleText, const juce::String& now, std::function<void (const juce::String&)> keepFn) : keep (std::move (keepFn))
    {
        title.setText (titleText, juce::dontSendNotification);
        PanelLook::title (title);
        WindowParts::styleField (field);
        field.setText (now, false);
        field.selectAll();
        field.onReturnKey = [this] { finish(); };
        field.onEscapeKey = [this] { dismiss(); };
        done.onClick = [this] { finish(); };
        for (auto* c : std::initializer_list<juce::Component*> { &title, &field, &done }) addAndMakeVisible (*c);
        setSize (300, 88);
    }
    void parentHierarchyChanged() override
    {
        juce::Component::SafePointer<NamePanel> safe (this);
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr && safe->field.isShowing()) safe->field.grabKeyboardFocus(); });
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (PanelLook::pad, Space::s12);
        title.setBounds (r.removeFromTop (22));
        r.removeFromTop (Space::s8);
        auto line = r.removeFromTop (28);
        done.setBounds (line.removeFromRight (72));
        line.removeFromRight (Space::s8);
        field.setBounds (line);
    }
    juce::TextEditor& getField() { return field; }
    void finish()
    {
        const auto fn = keep;
        const auto text = field.getText();
        dismiss();
        if (fn && text.trim().isNotEmpty()) fn (text.trim());
    }

private:
    void dismiss() { if (auto* box = findParentComponentOfClass<juce::CallOutBox>()) box->dismiss(); }
    std::function<void (const juce::String&)> keep;
    juce::Label title;
    juce::TextEditor field;
    WindowParts::ActionButton done { "Rename", true };
};
} // namespace ilm
