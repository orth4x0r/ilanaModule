// ilanaModule's patch browser: a call-out under the header's preset bar
// (inside the window), after ilanaSynth's (src/gui/PresetPanel.h).
//   left    the lists: ALL, MY PATCHES, ILANASYNTH PRESETS, FACTORY and
//           its categories (each with its count)
//   top     search: names, categories, tags and folders (every word)
//   list    click loads and keeps browsing, double-click loads and closes;
//           up / down choose, Enter loads and closes, Esc closes
//   footer  SAVE (over your patch), SAVE AS (a name field in place of the
//           buttons), DELETE (your patches only, to the trash, asks once),
//           IMPORT FILE (an ilanaSynth preset from anywhere)
#pragma once

#include "PresetLibrary.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace ilm
{
class ModuleEditor;

class PresetBrowser : public juce::Component,
                      private juce::ListBoxModel,
                      private juce::KeyListener
{
public:
    explicit PresetBrowser (ModuleEditor&);
    ~PresetBrowser() override;

    struct Row
    {
        bool header = false;
        juce::String text; // a header's
        PresetEntry entry;
    };
    // The lists on the left: 0 = ALL, then MY PATCHES, ILANASYNTH PRESETS, FACTORY and its categories.
    struct Section
    {
        juce::String text;
        PresetEntry::Source source = PresetEntry::Source::none; // none = ALL
        juce::String category;  // a factory category, "" = the whole list
        int count = 0;
    };

    void setFilter (const juce::String& text);
    void setSection (int index);
    int getSection() const { return section; }
    const std::vector<Section>& getSections() const { return sections; }
    const std::vector<Row>& getRows() const { return rows; }
    int findRow (const juce::String& name) const;
    void selectRow (int row);
    int getSelectedRow() const;
    // Loads the selected row (close: and closes the browser, as Enter does).
    bool loadSelected (bool close);
    void startSaveAs();
    void confirmSaveAs();
    void deleteSelected(); // asks first: the second press deletes
    juce::String getStatus() const { return status; }
    juce::TextEditor& getSearch() { return search; }
    juce::TextEditor& getNameField() { return nameField; }
    void reload(); // the lists from disk again
    bool handleKey (const juce::KeyPress& key) { return keyPressed (key, &search); } // (as the search field passes it on)

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override;
    void selectedRowsChanged (int lastRowSelected) override;
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;
    int pickable (int from, int step) const;
    void setStatus (const juce::String&);
    void updateButtons();
    void close();
    bool matches (const PresetEntry& e, const juce::StringArray& words) const;
    void buildSections();

    struct SectionList;
    ModuleEditor& editor;
    std::vector<PresetEntry> factory, user, synth;
    std::vector<Section> sections;
    std::vector<Row> rows;
    int section = 0;
    juce::String status;
    juce::String replaceName; // SAVE AS: the name that exists, armed to replace on the next press
    bool deleteArmed = false;
    bool savingAs = false;
    juce::TextEditor search, nameField;
    juce::ListBox list;
    std::unique_ptr<SectionList> sidebar; // (before the list that shows it: it goes last)
    juce::ListBox sideList;
    juce::TextButton saveButton { "SAVE" }, saveAsButton { "SAVE AS" }, deleteButton { "DELETE" }, importButton { "IMPORT FILE" },
        confirmButton { "SAVE" }, cancelButton { "CANCEL" };
    static constexpr int rowH = 30, headerRowH = 26;
};
} // namespace ilm
