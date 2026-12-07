#include "LibraryPopup.h"

#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;

LibraryPopup::LibraryPopup (std::vector<std::string> savedGroups, std::function<void (const Entry&)> pickFn)
    : saved (std::move (savedGroups)), onPick (std::move (pickFn))
{
    search.setTextToShowWhenEmpty ("Search boxes...", Ui::text3);
    search.setFont (font (TextSize::label));
    search.onTextChange = [this] { setFilter (search.getText()); };
    search.onReturnKey = [this] { pickFirst(); };
    search.onEscapeKey = [this] { if (auto* parent = findParentComponentOfClass<juce::CallOutBox>()) parent->dismiss(); };
    addAndMakeVisible (search);
    list.setModel (this);
    list.setRowHeight (24);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (list);
    setFilter ({});
    setSize (300, 440);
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
    list.repaint();
}

bool LibraryPopup::pickFirst()
{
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
    list.setBounds (r);
}

void LibraryPopup::paint (juce::Graphics& g) { g.fillAll (Ui::bg); }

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
    g.setColour (Ui::text);
    g.setFont (font (TextSize::label));
    g.drawText (e.text, 14, 0, width - 20, height, juce::Justification::centredLeft, true);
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
