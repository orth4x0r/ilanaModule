// ilanaModule: the right-click library, after Unreal's Blueprint menu: a
// search field on top (type to filter every box by name, category and
// library group; Enter takes the first match), the boxes by category under
// it, saved groups last.
#pragma once

#include "Catalog.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace ilm
{
class LibraryPopup : public juce::Component,
                     private juce::ListBoxModel
{
public:
    struct Entry
    {
        bool header = false;
        juce::String text;
        std::string kindId;      // a box kind, or
        std::string savedGroup;  // a saved group
    };

    LibraryPopup (std::vector<std::string> savedGroups, std::function<void (const Entry&)> onPick);

    void setFilter (const juce::String& text);
    const std::vector<Entry>& getEntries() const { return entries; }
    bool pickFirst();            // Enter: the first box or group shown
    juce::TextEditor& getSearch() { return search; }

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    int getNumRows() override { return (int) entries.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override;
    void pick (const Entry& e);

    std::vector<std::string> saved;
    std::function<void (const Entry&)> onPick;
    std::vector<Entry> entries;
    juce::TextEditor search;
    juce::ListBox list;
};
} // namespace ilm
