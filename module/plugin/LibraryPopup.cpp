#include "LibraryPopup.h"

#include "BoxView.h"
#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;

LibraryPopup::LibraryPopup (std::vector<std::string> savedGroups, std::function<void (const Entry&)> pickFn)
    : saved (std::move (savedGroups)), onPick (std::move (pickFn))
{
    search.setTextToShowWhenEmpty ("Search boxes...", Ui::text3);
    search.setFont (font (TextSize::body));
    search.onTextChange = [this] { setFilter (search.getText()); };
    search.onReturnKey = [this] { pickFirst(); };
    search.addKeyListener (this);
    search.onEscapeKey = [this] { if (auto* parent = findParentComponentOfClass<juce::CallOutBox>()) parent->dismiss(); };
    search.setColour (juce::TextEditor::backgroundColourId, Ui::raised);
    search.setColour (juce::TextEditor::outlineColourId, Ui::line);
    search.setColour (juce::TextEditor::focusedOutlineColourId, accent().withAlpha (0.7f));
    search.setColour (juce::TextEditor::textColourId, Ui::text);
    search.setIndents (10, 7);
    addAndMakeVisible (search);
    list.setModel (this);
    list.setRowHeight (rowH);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (list);
    setSize (300, 440);
    setFilter ({});
}

int LibraryPopup::firstPickable (int from, int step) const
{
    for (int r = from; r >= 0 && r < (int) entries.size(); r += step)
        if (! entries[(size_t) r].header) return r;
    return -1;
}

bool LibraryPopup::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    const int step = key == juce::KeyPress::downKey ? 1 : key == juce::KeyPress::upKey ? -1 : 0;
    if (step == 0) return false;
    const int row = firstPickable (list.getSelectedRow() + step, step);
    if (row >= 0) { list.selectRow (row); list.scrollToEnsureRowIsOnscreen (row); }
    return true;
}

// Searching, the popup is as tall as what it found (no empty well under three
// matches); browsing, it keeps the full height to scroll the library.
void LibraryPopup::fitToResults()
{
    const bool searching = search.getText().trim().isNotEmpty();
    const int rows = juce::jlimit (1, maxRows, (int) entries.size());
    const int h = searching ? 6 + 30 + 6 + rows * rowH + hintH + 6 : 440;
    if (getHeight() != h) setSize (getWidth(), h);
}

void LibraryPopup::setFilter (const juce::String& text)
{
    entries.clear();
    const auto words = juce::StringArray::fromTokens (text.toLowerCase(), " ", "");
    auto matches = [&words] (const juce::String& hay)
    {
        for (auto& w : words)
            if (w.isNotEmpty() && ! hay.contains (w)) return false;
        return true;
    };
    std::vector<std::string> sections;
    for (auto& k : catalog())
    {
        const auto section = juce::String (k.category).toUpperCase() + (k.group.empty() ? juce::String() : "  /  " + juce::String (k.group));
        const auto hay = (juce::String (k.name) + " " + k.category + " " + k.group + " " + k.id).toLowerCase();
        if (! matches (hay)) continue;
        if (std::find (sections.begin(), sections.end(), section.toStdString()) == sections.end())
        {
            sections.push_back (section.toStdString());
            if (words.isEmpty()) entries.push_back ({ true, section, {}, {} });
        }
        entries.push_back ({ false, k.name, k.id, {} });
    }
    // In catalog order the effects' submenus interleave: gather each section's
    // entries under its header when browsing.
    if (words.isEmpty())
    {
        std::vector<Entry> grouped;
        for (auto& sec : sections)
        {
            grouped.push_back ({ true, sec, {}, {} });
            for (auto& k : catalog())
            {
                const auto s = (juce::String (k.category).toUpperCase() + (k.group.empty() ? juce::String() : "  /  " + juce::String (k.group))).toStdString();
                if (s == sec) grouped.push_back ({ false, k.name, k.id, {} });
            }
        }
        entries = std::move (grouped);
    }
    bool savedHeader = false;
    for (auto& g : saved)
        if (matches (juce::String (g).toLowerCase() + " saved group"))
        {
            if (! savedHeader && words.isEmpty()) entries.push_back ({ true, "SAVED GROUPS", {}, {} });
            savedHeader = true;
            entries.push_back ({ false, g, {}, g });
        }
    list.updateContent();
    const int first = firstPickable (0, 1);
    if (first >= 0 && text.trim().isNotEmpty()) list.selectRow (first);
    else list.deselectAllRows();
    list.repaint();
    fitToResults();
    repaint();
}

bool LibraryPopup::pickFirst()
{
    if (const int sel = list.getSelectedRow(); sel >= 0 && sel < (int) entries.size() && ! entries[(size_t) sel].header) { pick (entries[(size_t) sel]); return true; }
    for (auto& e : entries)
        if (! e.header) { pick (e); return true; }
    return false;
}

void LibraryPopup::pick (const Entry& e)
{
    auto fn = onPick;
    const auto copy = e;
    if (auto* parent = findParentComponentOfClass<juce::CallOutBox>()) parent->dismiss();
    if (fn) fn (copy);
}

void LibraryPopup::resized()
{
    auto r = getLocalBounds().reduced (6);
    search.setBounds (r.removeFromTop (30));
    r.removeFromTop (6);
    if (search.getText().trim().isNotEmpty()) r.removeFromBottom (hintH);
    list.setBounds (r);
}

void LibraryPopup::paint (juce::Graphics& g)
{
    g.fillAll (Ui::bg);
    if (search.getText().trim().isEmpty()) return;
    // What Enter does, under the results.
    const auto hint = getLocalBounds().reduced (12, 6).removeFromBottom (hintH - 4);
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    g.setColour (Ui::text3);
    const int sel = list.getSelectedRow();
    if (sel < 0 || sel >= (int) entries.size() || entries[(size_t) sel].header)
        g.drawText ("NOTHING MATCHES", hint, juce::Justification::centredLeft, false);
    else
        g.drawFittedText ("ENTER ADDS " + entries[(size_t) sel].text.toUpperCase() + "     UP / DOWN CHOOSES", hint, juce::Justification::centredLeft, 1, 0.9f);
}

void LibraryPopup::selectedRowsChanged (int) { repaint(); }

void LibraryPopup::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= (int) entries.size()) return;
    const auto& e = entries[(size_t) row];
    if (e.header)
    {
        g.setColour (Ui::text3);
        g.setFont (font (TextSize::tiny, true).withKerningFactor (0.08f));
        g.drawText (e.text, 6, 0, width - 12, height, juce::Justification::bottomLeft, true);
        return;
    }
    if (selected)
    {
        g.setColour (accent().withAlpha (0.18f));
        g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 1.0f, (float) width - 4.0f, (float) height - 2.0f), 4.0f);
    }
    // The box's own colour tag, its name, and (on the right) where it lives,
    // so a search result says what kind of box it is.
    const auto* kind = e.kindId.empty() ? nullptr : findKind (e.kindId);
    if (kind != nullptr) paintTag (g, { 14.0f, (float) height * 0.5f }, BoxView::colourFor (*kind));
    // (browsing, the section header above already says it)
    auto where = search.getText().trim().isEmpty() ? juce::String() : kind != nullptr ? juce::String (kind->group.empty() ? kind->category : kind->group).toUpperCase() : juce::String ("SAVED");
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    const int whereW = juce::GlyphArrangement::getStringWidthInt (juce::Font (font (TextSize::tiny, true).withKerningFactor (0.06f)), where) + 4;
    g.setColour (Ui::text3);
    g.drawText (where, width - 10 - whereW, 0, whereW, height, juce::Justification::centredRight, false);
    g.setColour (Ui::text);
    g.setFont (font (TextSize::body));
    g.drawFittedText (e.text, 28, 0, width - 40 - whereW, height, juce::Justification::centredLeft, 1, 1.0f);
}

void LibraryPopup::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    if (row >= 0 && row < (int) entries.size() && ! entries[(size_t) row].header) pick (entries[(size_t) row]);
}

void LibraryPopup::returnKeyPressed (int row)
{
    if (row >= 0 && row < (int) entries.size() && ! entries[(size_t) row].header) pick (entries[(size_t) row]);
}
} // namespace ilm
