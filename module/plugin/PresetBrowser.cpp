#include "PresetBrowser.h"

#include "ModuleEditor.h"
#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;
namespace
{
constexpr int pad = 12, gap = 8, headH = 28, searchH = 32, footH = 32, statusH = 24, sideW = 200, sideRowH = 24;
const juce::String dot() { return juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 ")); }

void styleField (juce::TextEditor& t)
{
    t.setColour (juce::TextEditor::backgroundColourId, Ui::raised);
    t.setColour (juce::TextEditor::outlineColourId, Ui::line);
    t.setColour (juce::TextEditor::focusedOutlineColourId, accent().withAlpha (0.7f));
    t.setColour (juce::TextEditor::textColourId, Ui::text);
    t.setColour (juce::TextEditor::highlightColourId, accent().withAlpha (0.35f));
    t.setFont (font (TextSize::title));
    t.setIndents (10, 7);
}
} // namespace

// The lists on the left.
struct PresetBrowser::SectionList : juce::ListBoxModel
{
    explicit SectionList (PresetBrowser& b) : owner (b) {}
    int getNumRows() override { return (int) owner.sections.size(); }
    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (row < 0 || row >= (int) owner.sections.size()) return;
        const auto& s = owner.sections[(size_t) row];
        const bool top = s.category.isEmpty();
        if (selected)
        {
            g.setColour (accent().withAlpha (0.2f));
            g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 1.0f, (float) width - 4.0f, (float) height - 2.0f), 5.0f);
            g.setColour (accent());
            g.fillRoundedRectangle (juce::Rectangle<float> (2.0f, 5.0f, 3.0f, (float) height - 10.0f), 1.5f);
        }
        const int left = top ? 12 : 24;
        const auto count = juce::String (s.count);
        g.setFont (font (TextSize::tiny, true));
        g.setColour (Ui::text3);
        const int countW = juce::GlyphArrangement::getStringWidthInt (juce::Font (font (TextSize::tiny, true)), count) + 2;
        g.drawText (count, width - 10 - countW, 0, countW, height, juce::Justification::centredRight, false);
        g.setColour (selected ? Ui::text : top ? Ui::text : Ui::text2);
        g.setFont (top ? font (TextSize::label, true).withKerningFactor (0.06f) : font (TextSize::body));
        drawFitted (g, s.text, juce::Rectangle<int> (left, 0, width - left - countW - 16, height), juce::Justification::centredLeft, 1, TextSize::tiny);
    }
    void listBoxItemClicked (int row, const juce::MouseEvent&) override { owner.setSection (row); }
    PresetBrowser& owner;
};

PresetBrowser::PresetBrowser (ModuleEditor& e) : editor (e)
{
    sidebar = std::make_unique<SectionList> (*this);
    styleField (search);
    search.setTextToShowWhenEmpty ("Search names, categories and tags", Ui::text3);
    search.setIndents (30, 7);
    // (The well and the magnifier are painted under it, by the browser.)
    search.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    search.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    search.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    search.onTextChange = [this] { setFilter (search.getText()); };
    search.onReturnKey = [this] { loadSelected (true); };
    search.onEscapeKey = [this] { close(); };
    search.addKeyListener (this);
    addAndMakeVisible (search);

    styleField (nameField);
    nameField.setTextToShowWhenEmpty ("Name the patch", Ui::text3);
    nameField.onReturnKey = [this] { confirmSaveAs(); };
    nameField.onEscapeKey = [this] { savingAs = false; replaceName.clear(); updateButtons(); resized(); search.grabKeyboardFocus(); };
    nameField.onTextChange = [this] { if (replaceName.isNotEmpty()) { replaceName.clear(); confirmButton.setButtonText ("SAVE"); } };
    addChildComponent (nameField);

    list.setModel (this);
    list.setRowHeight (rowH);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setOutlineThickness (0);
    list.addKeyListener (this);
    addAndMakeVisible (list);

    sideList.setModel (sidebar.get());
    sideList.setRowHeight (sideRowH);
    sideList.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    sideList.setOutlineThickness (0);
    addAndMakeVisible (sideList);

    saveButton.setTooltip ("Save over your patch (Ctrl+S)");
    saveAsButton.setTooltip ("Save the patch under a new name in MY PATCHES");
    deleteButton.setTooltip ("Move the selected patch of yours to the trash");
    importButton.setTooltip ("Import an ilanaSynth preset from any folder (or drop a .ilanapreset on the window)");
    saveButton.onClick = [this]
    {
        juce::String message;
        editor.savePatch (message);
        setStatus (message);
        list.repaint();
    };
    saveAsButton.onClick = [this] { startSaveAs(); };
    deleteButton.onClick = [this] { deleteSelected(); };
    importButton.onClick = [this]
    {
        auto& ed = editor;
        close();
        ed.importClicked();
    };
    confirmButton.onClick = [this] { confirmSaveAs(); };
    cancelButton.onClick = [this] { savingAs = false; replaceName.clear(); updateButtons(); resized(); };
    confirmButton.setColour (juce::TextButton::buttonColourId, accent().withAlpha (0.35f));
    for (auto* b : { &saveButton, &saveAsButton, &deleteButton, &importButton }) addAndMakeVisible (*b);
    for (auto* b : { &confirmButton, &cancelButton }) addChildComponent (*b);

    setSize (720, 584);
    reload();
    // Opens on the current patch, selected and in view.
    const auto& current = editor.currentPreset();
    for (int r = 0; r < (int) rows.size(); ++r)
        if (! rows[(size_t) r].header && rows[(size_t) r].entry.sameAs (current)) { selectRow (r); break; }
    setStatus ({});
}

PresetBrowser::~PresetBrowser()
{
    sideList.setModel (nullptr);
    list.setModel (nullptr);
}

void PresetBrowser::reload()
{
    factory = PresetLibrary::listOf (PresetEntry::Source::factory);
    user = PresetLibrary::userPatches();
    synth = PresetLibrary::ilanaSynthPresets();
    buildSections();
    setFilter (search.getText());
}

void PresetBrowser::buildSections()
{
    const int keep = section;
    sections.clear();
    sections.push_back ({ "ALL", PresetEntry::Source::none, {}, (int) (factory.size() + user.size() + synth.size()) });
    // (The short lists first, so the factory's categories never push them out of view.)
    sections.push_back ({ "MY PATCHES", PresetEntry::Source::user, {}, (int) user.size() });
    sections.push_back ({ "ILANASYNTH PRESETS", PresetEntry::Source::ilanaSynth, {}, (int) synth.size() });
    sections.push_back ({ "FACTORY", PresetEntry::Source::factory, {}, (int) factory.size() });
    for (const auto& c : PresetLibrary::factoryCategories())
    {
        int n = 0;
        for (const auto& f : factory) n += f.category == c ? 1 : 0;
        sections.push_back ({ c, PresetEntry::Source::factory, c, n });
    }
    section = juce::jlimit (0, (int) sections.size() - 1, keep);
    sideList.updateContent();
    sideList.selectRow (section, true, true);
    sideList.repaint();
}

void PresetBrowser::setSection (int index)
{
    section = juce::jlimit (0, (int) sections.size() - 1, index);
    if (sideList.getSelectedRow() != section) sideList.selectRow (section, true, true);
    setFilter (search.getText());
}

bool PresetBrowser::matches (const PresetEntry& e, const juce::StringArray& words) const
{
    const auto& s = sections[(size_t) section];
    if (s.source != PresetEntry::Source::none && e.source != s.source) return false;
    if (s.category.isNotEmpty() && e.category != s.category) return false;
    if (words.isEmpty()) return true;
    const auto hay = (e.name + " " + e.category + " " + e.tags + " " + PresetEntry::sectionName (e.source)).toLowerCase();
    for (const auto& w : words)
        if (w.isNotEmpty() && ! hay.contains (w)) return false;
    return true;
}

void PresetBrowser::setFilter (const juce::String& text)
{
    const auto words = juce::StringArray::fromTokens (text.toLowerCase(), " ", "\"");
    const auto selected = getSelectedRow() >= 0 ? rows[(size_t) getSelectedRow()].entry : PresetEntry();
    rows.clear();
    juce::String lastHeader;
    for (const auto* listOf : { &factory, &user, &synth })
        for (const auto& e : *listOf)
        {
            if (! matches (e, words)) continue;
            const auto header = PresetEntry::sectionName (e.source) + (e.category.isNotEmpty() ? dot() + e.category.toUpperCase() : juce::String());
            if (header != lastHeader)
            {
                rows.push_back ({ true, header, {} });
                lastHeader = header;
            }
            rows.push_back ({ false, {}, e });
        }
    list.updateContent();
    int keep = -1;
    for (int r = 0; r < (int) rows.size() && keep < 0 && ! selected.isNone(); ++r)
        if (! rows[(size_t) r].header && rows[(size_t) r].entry.sameAs (selected)) keep = r;
    if (keep < 0 && text.trim().isNotEmpty())
    {
        // The best match first: the name as typed, then a name starting
        // with it, then one holding it, then the first row.
        const auto typed = text.trim().toLowerCase();
        int best = 4;
        for (int r = 0; r < (int) rows.size(); ++r)
        {
            if (rows[(size_t) r].header) continue;
            const auto n = rows[(size_t) r].entry.name.toLowerCase();
            const int rank = n == typed ? 0 : n.startsWith (typed) ? 1 : n.contains (typed) ? 2 : 3;
            if (rank < best) { best = rank; keep = r; }
        }
    }
    if (keep >= 0) selectRow (keep);
    else list.deselectAllRows();
    list.repaint();
    repaint();
}

int PresetBrowser::pickable (int from, int step) const
{
    for (int r = from; r >= 0 && r < (int) rows.size(); r += step)
        if (! rows[(size_t) r].header) return r;
    return -1;
}

int PresetBrowser::findRow (const juce::String& name) const
{
    for (int r = 0; r < (int) rows.size(); ++r)
        if (! rows[(size_t) r].header && rows[(size_t) r].entry.name == name) return r;
    return -1;
}

void PresetBrowser::selectRow (int row)
{
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header) return;
    list.selectRow (row);
    list.scrollToEnsureRowIsOnscreen (row);
}

int PresetBrowser::getSelectedRow() const
{
    const int r = list.getSelectedRow();
    return r >= 0 && r < (int) rows.size() && ! rows[(size_t) r].header ? r : -1;
}

bool PresetBrowser::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    const int step = key == juce::KeyPress::downKey ? 1 : key == juce::KeyPress::upKey ? -1 : 0;
    if (step == 0)
    {
        if (key == juce::KeyPress::escapeKey) { close(); return true; }
        return false;
    }
    const int from = list.getSelectedRow();
    const int row = pickable (from < 0 ? (step > 0 ? 0 : (int) rows.size() - 1) : from + step, step);
    if (row >= 0) selectRow (row);
    return true;
}

bool PresetBrowser::loadSelected (bool closeAfter)
{
    const int r = getSelectedRow() >= 0 ? getSelectedRow() : pickable (0, 1);
    if (r < 0) return false;
    const auto entry = rows[(size_t) r].entry;
    juce::Component::SafePointer<PresetBrowser> safe (this);
    if (closeAfter) close();
    const bool ok = editor.loadPresetAndReport (entry);
    if (safe != nullptr && ! closeAfter)
    {
        setStatus (ok ? "Loaded " + entry.name + "." : "Couldn't load " + entry.name + ".");
        list.repaint();
    }
    return ok;
}

void PresetBrowser::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header || e.mods.isPopupMenu()) return;
    if (rows[(size_t) row].entry.sameAs (editor.currentPreset()) && ! editor.getModuleProcessor().patchEdited) return; // (already playing)
    loadSelected (false);
}

void PresetBrowser::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header) return;
    if (! rows[(size_t) row].entry.sameAs (editor.currentPreset())) { loadSelected (true); return; }
    close();
}

void PresetBrowser::returnKeyPressed (int) { loadSelected (true); }

void PresetBrowser::selectedRowsChanged (int)
{
    deleteArmed = false;
    updateButtons();
    repaint();
}

void PresetBrowser::setStatus (const juce::String& s)
{
    status = s;
    updateButtons();
    repaint();
}

void PresetBrowser::updateButtons()
{
    const int r = getSelectedRow();
    const bool mine = r >= 0 && rows[(size_t) r].entry.source == PresetEntry::Source::user;
    saveButton.setEnabled (editor.currentPreset().source == PresetEntry::Source::user);
    deleteButton.setEnabled (mine);
    deleteButton.setButtonText (deleteArmed ? "DELETE?" : "DELETE");
    deleteButton.setColour (juce::TextButton::textColourOffId, deleteArmed ? accent() : Ui::text);
    for (auto* b : { &saveButton, &saveAsButton, &deleteButton, &importButton }) b->setVisible (! savingAs);
    for (auto* c : std::initializer_list<juce::Component*> { &nameField, &confirmButton, &cancelButton }) c->setVisible (savingAs);
    confirmButton.setButtonText (replaceName.isNotEmpty() ? "REPLACE" : "SAVE");
}

void PresetBrowser::startSaveAs()
{
    savingAs = true;
    replaceName.clear();
    nameField.setText (juce::String (editor.currentPatch().name), juce::dontSendNotification);
    nameField.selectAll();
    updateButtons();
    resized();
    setStatus ("SAVE AS: a name, then Enter. It goes in MY PATCHES.");
    juce::Component::SafePointer<juce::TextEditor> field (&nameField);
    juce::MessageManager::callAsync ([field] { if (field != nullptr && field->isShowing()) field->grabKeyboardFocus(); });
}

void PresetBrowser::confirmSaveAs()
{
    const auto typed = nameField.getText();
    const auto legal = PresetLibrary::legalName (typed);
    juce::String message;
    const auto result = editor.savePatchAs (typed, replaceName.isNotEmpty() && legal == replaceName, message);
    if (result == ModuleEditor::SaveAs::exists)
    {
        replaceName = legal;
        setStatus (message);
        return;
    }
    if (result == ModuleEditor::SaveAs::failed) { setStatus (message); return; }
    savingAs = false;
    replaceName.clear();
    reload();
    const auto& s = sections[(size_t) section];
    if (s.source != PresetEntry::Source::none && s.source != PresetEntry::Source::user)
        for (int i = 0; i < (int) sections.size(); ++i)
            if (sections[(size_t) i].source == PresetEntry::Source::user) setSection (i);
    for (int r = 0; r < (int) rows.size(); ++r)
        if (! rows[(size_t) r].header && rows[(size_t) r].entry.sameAs (editor.currentPreset())) selectRow (r);
    resized();
    setStatus (message);
}

void PresetBrowser::deleteSelected()
{
    const int r = getSelectedRow();
    if (r < 0 || rows[(size_t) r].entry.source != PresetEntry::Source::user) return;
    if (! deleteArmed)
    {
        deleteArmed = true;
        setStatus ("DELETE again to move " + rows[(size_t) r].entry.name + " to the trash.");
        return;
    }
    deleteArmed = false;
    juce::String message;
    const bool ok = editor.deletePatch (rows[(size_t) r].entry, message);
    if (ok)
    {
        reload();
        selectRow (juce::jmin (r, (int) rows.size() - 1));
        if (getSelectedRow() < 0) selectRow (pickable (r, -1));
    }
    setStatus (message);
}

void PresetBrowser::close()
{
    if (auto* parent = findParentComponentOfClass<juce::CallOutBox>()) parent->dismiss();
}

void PresetBrowser::resized()
{
    auto r = getLocalBounds().reduced (pad);
    r.removeFromTop (headH);
    r.removeFromTop (gap);
    auto foot = r.removeFromBottom (footH);
    r.removeFromBottom (gap / 2);
    r.removeFromBottom (statusH);
    r.removeFromBottom (gap / 2);
    sideList.setBounds (r.removeFromLeft (sideW).reduced (2));
    r.removeFromLeft (gap + 2);
    search.setBounds (r.removeFromTop (searchH));
    r.removeFromTop (gap);
    list.setBounds (r.reduced (2));

    // The footer: SAVE, SAVE AS, DELETE on the left, IMPORT FILE on the
    // right; saving as, the name field and its two buttons.
    if (savingAs)
    {
        cancelButton.setBounds (foot.removeFromRight (96));
        foot.removeFromRight (gap);
        confirmButton.setBounds (foot.removeFromRight (104));
        foot.removeFromRight (gap);
        nameField.setBounds (foot);
        return;
    }
    importButton.setBounds (foot.removeFromRight (128));
    saveButton.setBounds (foot.removeFromLeft (84));
    foot.removeFromLeft (gap);
    saveAsButton.setBounds (foot.removeFromLeft (104));
    foot.removeFromLeft (gap);
    deleteButton.setBounds (foot.removeFromLeft (104));
}

void PresetBrowser::paint (juce::Graphics& g)
{
    g.fillAll (Ui::bg);
    auto head = getLocalBounds().reduced (pad, 0).withTop (pad).withHeight (headH);
    g.setColour (accent());
    g.fillEllipse ((float) head.getX(), (float) head.getCentreY() - 3.0f, 6.0f, 6.0f);
    g.setColour (Ui::text);
    g.setFont (font (TextSize::title, true).withKerningFactor (0.06f));
    const int titleW = juce::GlyphArrangement::getStringWidthInt (juce::Font (font (TextSize::title, true).withKerningFactor (0.06f)), "PATCHES") + 4;
    g.drawText ("PATCHES", head.withTrimmedLeft (14).withWidth (titleW), juce::Justification::centredLeft, false);
    int shown = 0;
    for (const auto& row : rows) shown += row.header ? 0 : 1;
    g.setColour (Ui::text3);
    g.setFont (font (TextSize::label));
    g.drawText (juce::String (shown) + (shown == 1 ? " patch" : " patches"), head.withTrimmedLeft (14 + titleW + 10), juce::Justification::centredLeft, false);
    g.drawText (juce::String (juce::CharPointer_UTF8 ("Up/Down choose  \xc2\xb7  Enter load  \xc2\xb7  Esc close")), head, juce::Justification::centredRight, false);

    // Wells behind the lists, a magnifier in the search field.
    paintRecessedPanel (g, sideList.getBounds().toFloat().expanded (2.0f), 6.0f);
    paintRecessedPanel (g, list.getBounds().toFloat().expanded (2.0f), 6.0f);
    {
        const auto box = search.getBounds().toFloat();
        g.setColour (Ui::raised);
        g.fillRoundedRectangle (box, 6.0f);
        g.setColour (Ui::line);
        g.drawRoundedRectangle (box.reduced (0.5f), 6.0f, 1.0f);
        const auto c = juce::Point<float> (box.getX() + 15.0f, box.getCentreY() - 1.0f);
        g.setColour (Ui::text3);
        g.drawEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (c), 1.5f);
        g.drawLine (c.x + 3.6f, c.y + 3.6f, c.x + 7.0f, c.y + 7.0f, 1.6f);
    }

    if (rows.empty())
    {
        const auto& s = sections[(size_t) section];
        const auto text = search.getText().trim().isNotEmpty() ? juce::String ("Nothing matches. Clear the search or pick ALL.")
                        : s.source == PresetEntry::Source::user ? "No patches of yours yet. SAVE AS puts the patch here:\n" + PresetLibrary::userFolder().getFullPathName()
                        : s.source == PresetEntry::Source::ilanaSynth ? "No ilanaSynth presets in\n" + PresetLibrary::ilanaSynthFolder().getFullPathName()
                        : juce::String ("Nothing here.");
        g.setColour (Ui::text3);
        g.setFont (font (TextSize::body));
        g.drawFittedText (text, list.getBounds().reduced (Space::s16, 0), juce::Justification::centred, 3, 0.9f);
    }

    // The status line: what just happened, else what the selection is.
    auto statusArea = getLocalBounds().reduced (pad).removeFromBottom (footH + gap / 2 + statusH).removeFromTop (statusH);
    juce::String line = status;
    if (line.isEmpty())
        if (const int r = getSelectedRow(); r >= 0)
        {
            const auto& e = rows[(size_t) r].entry;
            line = e.source == PresetEntry::Source::factory ? e.tags
                 : e.source == PresetEntry::Source::ilanaSynth ? "ilanaSynth preset: loads through the import (it lists what came across roughly)"
                                                               : e.file.getFullPathName();
        }
    g.setColour (status.isNotEmpty() ? Ui::text : Ui::text3);
    g.setFont (font (TextSize::label));
    drawFitted (g, line, statusArea.withTrimmedLeft (4), juce::Justification::centredLeft, 1, TextSize::tiny);
}

void PresetBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= (int) rows.size()) return;
    const auto& r = rows[(size_t) row];
    if (r.header)
    {
        g.setColour (Ui::text3);
        g.setFont (font (TextSize::tiny, true).withKerningFactor (0.08f));
        g.drawText (r.text, 12, 0, width - 24, height - 4, juce::Justification::bottomLeft, true);
        return;
    }
    const auto box = juce::Rectangle<float> (3.0f, 1.0f, (float) width - 6.0f, (float) height - 2.0f);
    const bool current = r.entry.sameAs (editor.currentPreset());
    if (selected)
    {
        juce::ColourGradient fill (accent().withAlpha (0.3f), 0.0f, 0.0f, accent().withAlpha (0.1f), (float) width, 0.0f, false);
        g.setGradientFill (fill);
        g.fillRoundedRectangle (box, 5.0f);
    }
    if (current)
    {
        g.setColour (accent());
        g.fillRoundedRectangle (box.withWidth (3.0f).reduced (0.0f, 5.0f), 1.5f);
    }
    // Tags (factory) on the right, dim; the name gets the room it needs first.
    const auto nameFont = juce::Font (font (TextSize::title, current));
    const int nameW = juce::jmin (width - 40, juce::GlyphArrangement::getStringWidthInt (nameFont, r.entry.name) + 6);
    g.setColour (selected || current ? Ui::text : Ui::text.withAlpha (0.85f));
    g.setFont (nameFont);
    drawFitted (g, r.entry.name, juce::Rectangle<int> (16, 0, nameW, height), juce::Justification::centredLeft, 1, TextSize::label);
    const int tagsLeft = 16 + nameW + 16;
    if (r.entry.tags.isNotEmpty() && width - 12 - tagsLeft > 60)
    {
        g.setColour (Ui::text3);
        g.setFont (font (TextSize::tiny));
        g.drawText (r.entry.tags, tagsLeft, 0, width - 12 - tagsLeft, height, juce::Justification::centredRight, true);
    }
}
} // namespace ilm
