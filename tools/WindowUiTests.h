#pragma once

#include <memory>

// The windows over the page (ilana 2026-12-26): the wavetables open inside the plugin's window, over the page and
// clear of the title row, and close by Escape or a press outside; a menu's title line survives its trip through
// JUCE's section header; no window's button is written in capitals.
inline void runWindowUiTests (IlanaSynthAudioProcessor& processor, IlanaSynthAudioProcessorEditor& editor)
{
    const auto browsers = [&]
    {
        std::vector<TableBrowser*> found;
        findAll<TableBrowser> (editor, found);
        return found;
    };

    processor.loadFactoryPreset (juce::jmax (0, processor.getFactoryPresetNames().indexOf ("Init")));
    settle (100);
    TableBrowser::show (processor, "osc1_table", IlanaTheme::accent(), editor);
    settle (150);
    expect (browsers().size() == 1, "the wavetables open inside the plugin's window");
    if (browsers().empty())
        return;

    auto* tables = browsers().front();
    auto* parent = tables->getParentComponent();
    expect (tables->getBounds() == IlanaTheme::windowArea (*parent) && parent->getLocalBounds().contains (tables->getBounds())
                && tables->getY() > 0 && tables->getHeight() > parent->getHeight() / 2,
            "the wavetables stand over the page, clear of the title row (" + tables->getBounds().toString() + ")");

    const auto groups = tables->getGroups();
    auto filled = groups.size() > 2;
    juce::StringArray empty;
    for (const auto& group : groups)
    {
        tables->selectGroup (group);
        if (tables->getShownNames().isEmpty() && ! group.containsIgnoreCase ("fav") && ! group.containsIgnoreCase ("mine"))
            empty.add (group);
    }
    expect (filled && empty.isEmpty(), "every group of wavetables holds some (" + juce::String (groups.size()) + " groups, empty: " + empty.joinIntoString (", ") + ")");

    const auto* table = processor.apvts.getRawParameterValue ("osc1_table");
    const auto before = table->load();
    tables->pickBuiltInTable (3);
    settle (50);
    expect (std::abs (table->load() - before) > 0.5f && browsers().size() == 1, "a click puts the table in the oscillator and the window stays for the next try");

    juce::StringArray shouted;
    std::vector<juce::TextButton*> buttons;
    findAll<juce::TextButton> (*tables, buttons);
    for (auto* button : buttons)
        if (const auto text = button->getButtonText(); text.length() > 3 && text == text.toUpperCase() && text != text.toLowerCase())
            shouted.add (text);
    expect (shouted.isEmpty(), "the window's buttons are written as words, not capitals (" + shouted.joinIntoString (", ") + ")");

    tables->inputAttemptWhenModal();
    settle (150);
    expect (browsers().empty(), "a press outside closes the wavetables");

    juce::PopupMenu menu;
    MenuLook::addTitle (menu, "LFO 1", juce::Colour (0xff3fc7e8), "2 targets");
    juce::PopupMenu::MenuItemIterator lines (menu);
    const auto read = lines.next() ? MenuLook::decode (lines.getItem().text) : MenuLook::Title();
    expect (read.name == "LFO 1" && read.value == "2 targets" && read.colour == juce::Colour (0xff3fc7e8) && MenuLook::isTitle (lines.getItem().text)
                && ! MenuLook::hasRows (menu),
            "a menu's title keeps its name, its value and its colour");
}
