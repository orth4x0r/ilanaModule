// ilanaModule's patch browser: over the whole page under the top bar, after
// ilanaSynth's (src/gui/PresetPanel.h), made of the same WindowParts.
//   left    the lists: All, Mine, ilanaSynth presets, Factory and its
//           categories (each with its count and its colour)
//   top     search: names, categories, tags and folders (every word)
//   list    click loads and keeps browsing, double-click loads and closes;
//           up / down choose, Enter loads and closes, Esc closes
//   right   the chosen patch: its boxes and cables as a small map, what
//           makes the sound, its effects, what moves, its tags
//   foot    Save (over your patch), Save as (a name field in place of the
//           words), Import file (an ilanaSynth preset from anywhere), Delete
//           (your patches only, to the trash, asks once)
#pragma once

#include "PresetLibrary.h"

#include "gui/WindowParts.h"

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

    // Over the page, under the top bar (saveAs: with the name field open). The modal manager deletes it once it closes.
    static void show (ModuleEditor&, bool saveAs = false);
    void close();

    // The lists on the left: 0 = All, then Mine, ilanaSynth presets, Factory and its categories.
    struct Section
    {
        juce::String text;
        PresetEntry::Source source = PresetEntry::Source::none; // none = All
        juce::String category;  // a factory category, "" = the whole list
        int count = 0;
    };

    void setFilter (const juce::String& text);
    void setSection (int index);
    int getSection() const { return section; }
    const std::vector<Section>& getSections() const { return sections; }
    const std::vector<PresetEntry>& getRows() const { return rows; }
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
    void parentHierarchyChanged() override;
    void paint (juce::Graphics&) override;
    void inputAttemptWhenModal() override { close(); }

private:
    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override;
    void selectedRowsChanged (int lastRowSelected) override;
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;
    void setStatus (const juce::String&);
    void updateButtons();
    bool matches (const PresetEntry& e, const juce::StringArray& words) const;
    void buildSections();

    ModuleEditor& editor;
    std::vector<PresetEntry> factory, user, synth;
    std::vector<Section> sections;
    std::vector<PresetEntry> rows;
    int section = 0;
    // The chosen patch, read once for the right side.
    const Patch* chosenPatch();
    void paintDetails (juce::Graphics&);
    PresetEntry readEntry;
    Patch readPatch;
    bool readOk = false;
    juce::Rectangle<int> searchBox, details;
    juce::String status;
    juce::String replaceName; // SAVE AS: the name that exists, armed to replace on the next press
    bool deleteArmed = false;
    bool savingAs = false;
    juce::TextEditor search, nameField;
    juce::ListBox list;
    WindowParts::CategoryList groups;
    WindowParts::GlyphButton closeButton { WindowParts::GlyphButton::Glyph::cross, "Close" };
    WindowParts::TextAction saveButton { "Save" }, saveAsButton { "Save as..." }, importButton { "Import file..." }, deleteButton { "Delete..." };
    WindowParts::ActionButton confirmButton { "Save", true }, cancelButton { "Cancel" };
    static constexpr int rowH = 25, footH = 28, sideW = 200, detailsW = 258;
};
} // namespace ilm
