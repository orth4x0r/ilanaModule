#include "CodePanel.h"

#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;

CodePanel::CodePanel (const std::string& code, std::function<void (const std::string&)> applyFn, std::function<std::string()> statusFn)
    : onApply (std::move (applyFn)), getStatus (std::move (statusFn))
{
    document.replaceAllContent (juce::String (code));
    document.clearUndoHistory();
    // A dark scheme (JUCE's default is for white paper).
    juce::CodeEditorComponent::ColourScheme cs;
    cs.set ("Error", juce::Colour (0xffff6b6b));
    cs.set ("Comment", juce::Colour (0xff7d8590));
    cs.set ("Keyword", juce::Colour (0xffc792ea));
    cs.set ("Operator", juce::Colour (0xff89ddff));
    cs.set ("Identifier", juce::Colour (0xffe6e6e6));
    cs.set ("Integer", juce::Colour (0xfff78c6c));
    cs.set ("Float", juce::Colour (0xfff78c6c));
    cs.set ("String", juce::Colour (0xffc3e88d));
    cs.set ("Bracket", juce::Colour (0xffffcb6b));
    cs.set ("Punctuation", juce::Colour (0xff89ddff));
    cs.set ("Preprocessor Text", juce::Colour (0xffc792ea));
    editor.setColourScheme (cs);
    editor.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 15.0f, juce::Font::plain));
    editor.setTabSize (4, true);
    editor.setColour (juce::CodeEditorComponent::backgroundColourId, Ui::well);
    editor.setColour (juce::CodeEditorComponent::defaultTextColourId, Ui::text);
    editor.setColour (juce::CodeEditorComponent::lineNumberBackgroundId, Ui::well);
    editor.setColour (juce::CodeEditorComponent::lineNumberTextId, Ui::text3);
    editor.setColour (juce::CodeEditorComponent::highlightColourId, accent().withAlpha (0.3f));
    editor.setColour (juce::CaretComponent::caretColourId, accent());
    addAndMakeVisible (editor);
    apply.setTooltip ("Compile this into the box (Ctrl+Enter)");
    apply.onClick = [this] { applyNow(); };
    addAndMakeVisible (apply);
    setSize (680, 460);
    startTimerHz (4);
    timerCallback();
}

void CodePanel::applyNow()
{
    if (onApply) onApply (text());
    timerCallback();
}

bool CodePanel::keyPressed (const juce::KeyPress& k)
{
    if (k.getKeyCode() == juce::KeyPress::returnKey && k.getModifiers().isCommandDown()) { applyNow(); return true; }
    return false;
}

void CodePanel::timerCallback()
{
    const juce::String now (getStatus ? getStatus() : std::string());
    if (now != status) { status = now; repaint(); }
}

void CodePanel::resized()
{
    auto r = getLocalBounds().reduced (Space::s12);
    auto bottom = r.removeFromBottom (34);
    apply.setBounds (bottom.removeFromRight (110).reduced (0, 3));
    r.removeFromBottom (6);
    editor.setBounds (r);
}

void CodePanel::paint (juce::Graphics& g)
{
    WindowParts::paintWell (g, editor.getBounds().toFloat().expanded (4.0f));
    auto r = getLocalBounds().reduced (Space::s12).removeFromBottom (34).withTrimmedRight (120);
    const bool bad = status.startsWith ("ERROR");
    g.setColour (bad ? juce::Colour (0xffff6b6b) : Ui::text3);
    g.setFont (font (WindowParts::textSize));
    const auto shown = status.isEmpty() ? juce::String ("Not applied yet")
                     : status == "NATIVE" ? juce::String ("Compiled, native code")
                     : status == "INTERP" ? juce::String ("Compiled, native code on the way")
                     : status;
    g.drawFittedText (shown, r, juce::Justification::centredLeft, 2);
}
} // namespace ilm
