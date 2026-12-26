#include "PresetBrowser.h"

#include "BoxView.h"
#include "ModuleEditor.h"
#include "gui/IlanaLookAndFeel.h"
#include "gui/MenuParent.h"
#include "gui/PresetColours.h"

namespace ilm
{
using namespace IlanaTheme;
using namespace WindowParts;
namespace
{
juce::Colour colourOf (const PresetEntry& e) { return e.source == PresetEntry::Source::factory ? PresetColours::of (e.category) : e.source == PresetEntry::Source::user ? Ui::text : accent(); }
juce::String categoryOf (const PresetEntry& e)
{
    if (e.source == PresetEntry::Source::factory) return e.category;
    return e.category.isNotEmpty() ? e.category : e.source == PresetEntry::Source::user ? juce::String ("Mine") : juce::String ("ilanaSynth");
}

// The patch as a small map: its boxes in the columns they stand in, its cables behind them.
void paintMap (juce::Graphics& g, const Patch& patch, juce::Rectangle<int> area)
{
    WindowParts::paintWell (g, area.toFloat(), 0.0f);
    std::vector<const ModuleState*> boxes;
    for (const auto& m : patch.modules) boxes.push_back (&m);
    if (boxes.empty()) return;
    std::stable_sort (boxes.begin(), boxes.end(), [] (auto* a, auto* b) { return a->x < b->x; });
    std::vector<std::vector<const ModuleState*>> columns;
    float left = 0.0f;
    for (const auto* m : boxes)
    {
        if (columns.empty() || m->x - left > 100.0f) { columns.emplace_back(); left = m->x; }
        columns.back().push_back (m);
    }
    size_t tallest = 1;
    for (auto& column : columns)
    {
        std::stable_sort (column.begin(), column.end(), [] (auto* a, auto* b) { return a->y < b->y; });
        tallest = juce::jmax (tallest, column.size());
    }
    const auto room = area.toFloat().reduced (12.0f);
    const float stepX = room.getWidth() / (float) columns.size(), stepY = juce::jmin (30.0f, room.getHeight() / (float) tallest);
    std::map<int, juce::Rectangle<float>> places;
    for (size_t c = 0; c < columns.size(); ++c)
        for (size_t r = 0; r < columns[c].size(); ++r)
        {
            const float top = room.getCentreY() - 0.5f * stepY * (float) columns[c].size();
            places[columns[c][r]->id] = juce::Rectangle<float> (stepX, stepY).withPosition (room.getX() + stepX * (float) c, top + stepY * (float) r)
                                            .withSizeKeepingCentre (juce::jmin (34.0f, stepX * 0.66f), juce::jmin (18.0f, stepY * 0.66f));
        }
    const auto colourOfBox = [&patch] (int id) { const auto* m = patch.find (id); const auto* k = m != nullptr ? findKind (m->kind) : nullptr; return k != nullptr ? BoxView::colourFor (*k) : Ui::text2; };
    for (const auto& cable : patch.cables)
    {
        const auto from = places.find (cable.fromId), to = places.find (cable.toId);
        if (from == places.end() || to == places.end()) continue;
        const juce::Point<float> a (from->second.getRight(), from->second.getCentreY()), b (to->second.getX(), to->second.getCentreY());
        const float reach = juce::jmax (8.0f, std::abs (b.x - a.x) * 0.5f);
        juce::Path wire;
        wire.startNewSubPath (a);
        wire.cubicTo (a.translated (reach, 0.0f), b.translated (-reach, 0.0f), b);
        g.setColour (colourOfBox (cable.fromId).withAlpha (cable.toParam() ? 0.28f : 0.6f));
        g.strokePath (wire, juce::PathStrokeType (cable.toParam() ? 1.0f : 1.5f));
    }
    for (const auto& [id, place] : places)
    {
        g.setColour (colourOfBox (id));
        g.fillRoundedRectangle (place, juce::jmin (4.0f, place.getHeight() * 0.3f));
    }
}

// The kinds of box in one part of the patch, in the order they stand: "Wavetable x2, Sub".
juce::String kindsIn (const Patch& patch, const std::function<bool (const KindDef&)>& wanted)
{
    std::vector<const ModuleState*> boxes;
    for (const auto& m : patch.modules) boxes.push_back (&m);
    std::stable_sort (boxes.begin(), boxes.end(), [] (auto* a, auto* b) { return a->x < b->x; });
    juce::StringArray names;
    std::vector<int> counts;
    for (const auto* m : boxes)
        if (const auto* k = findKind (m->kind); k != nullptr && wanted (*k))
        {
            const int at = names.indexOf (juce::String (k->name));
            if (at >= 0) ++counts[(size_t) at];
            else { names.add (k->name); counts.push_back (1); }
        }
    for (int i = 0; i < names.size(); ++i)
        if (counts[(size_t) i] > 1) names.set (i, names[i] + " x" + juce::String (counts[(size_t) i]));
    return names.isEmpty() ? juce::String ("None") : names.joinIntoString (", ");
}
} // namespace

PresetBrowser::PresetBrowser (ModuleEditor& e) : editor (e)
{
    styleSearch (search, "Search names, categories and tags", accent());
    search.onTextChange = [this] { setFilter (search.getText()); };
    search.onReturnKey = [this] { loadSelected (true); };
    search.onEscapeKey = [this] { if (search.isEmpty()) close(); else search.setText ({}, true); };
    search.addKeyListener (this);
    addAndMakeVisible (search);

    styleField (nameField);
    nameField.setTextToShowWhenEmpty ("Name the patch", Ui::text3);
    nameField.setJustification (juce::Justification::centredLeft);
    nameField.onReturnKey = [this] { confirmSaveAs(); };
    nameField.onEscapeKey = [this] { cancelButton.onClick(); search.grabKeyboardFocus(); };
    nameField.onTextChange = [this] { if (replaceName.isNotEmpty()) { replaceName.clear(); updateButtons(); } };
    addChildComponent (nameField);

    list.setModel (this);
    list.setRowHeight (rowH);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setOutlineThickness (0);
    list.addKeyListener (this);
    addAndMakeVisible (list);

    groups.onSelect = [this] (const juce::String& key) { setSection (key.getIntValue()); };
    addAndMakeVisible (groups);

    closeButton.setTooltip ("Close (Esc)");
    closeButton.setWantsKeyboardFocus (false);
    closeButton.onClick = [this] { close(); };
    addAndMakeVisible (closeButton);

    saveButton.setTooltip ("Save over your patch (Ctrl+S)");
    saveAsButton.setTooltip ("Save the patch under a new name, in Mine");
    deleteButton.setTooltip ("Move the chosen patch of yours to the trash");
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
    cancelButton.onClick = [this] { savingAs = false; replaceName.clear(); setStatus ({}); resized(); };
    for (auto* b : { &saveButton, &saveAsButton, &importButton, &deleteButton }) addAndMakeVisible (*b);
    for (auto* b : { &confirmButton, &cancelButton }) addChildComponent (*b);

    setWantsKeyboardFocus (true);
    setSize (1040, 600);
    reload();
    // Opens on the current patch, selected and in view.
    const auto& current = editor.currentPreset();
    for (int r = 0; r < (int) rows.size(); ++r)
        if (rows[(size_t) r].sameAs (current)) { selectRow (r); break; }
    setStatus ({});
}

PresetBrowser::~PresetBrowser()
{
    list.setModel (nullptr);
    editor.getChatTab().setAlpha (1.0f);
}

// (The CLAUDE tab's edge would stick out beside the window: away while it is open.)
void PresetBrowser::parentHierarchyChanged() { editor.getChatTab().setAlpha (getParentComponent() == &editor ? 0.0f : 1.0f); }

void PresetBrowser::show (ModuleEditor& editor, bool saveAs)
{
    auto* browser = new PresetBrowser (editor); // (the modal manager deletes it once it is closed)
    editor.addAndMakeVisible (browser);
    FloatShadow::attach (*browser, WindowParts::radius);
    browser->setBounds (windowArea (editor));
    browser->enterModalState (false, nullptr, true);
    browser->selectRow (browser->getSelectedRow()); // (in view at its real height)
    browser->search.grabKeyboardFocus();
    if (saveAs) browser->startSaveAs();
}

void PresetBrowser::close()
{
    if (isCurrentlyModal (false)) exitModalState (0);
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
    sections.push_back ({ "All", PresetEntry::Source::none, {}, (int) (factory.size() + user.size() + synth.size()) });
    // (The short lists first, so the factory's categories never push them out of view.)
    sections.push_back ({ "Mine", PresetEntry::Source::user, {}, (int) user.size() });
    sections.push_back ({ "ilanaSynth presets", PresetEntry::Source::ilanaSynth, {}, (int) synth.size() });
    sections.push_back ({ "Factory", PresetEntry::Source::factory, {}, (int) factory.size() });
    for (const auto& c : PresetLibrary::factoryCategories())
    {
        int n = 0;
        for (const auto& f : factory) n += f.category == c ? 1 : 0;
        sections.push_back ({ c, PresetEntry::Source::factory, c, n });
    }
    section = juce::jlimit (0, (int) sections.size() - 1, keep);
    groups.entries.clear();
    for (int i = 0; i < (int) sections.size(); ++i)
    {
        const auto& s = sections[(size_t) i];
        groups.entries.push_back ({ juce::String (i), s.text, s.count, s.category.isNotEmpty() ? PresetColours::of (s.category) : s.source == PresetEntry::Source::ilanaSynth ? accent()
                                                                                             : s.source == PresetEntry::Source::user ? Ui::text : juce::Colours::transparentBlack,
                                    s.source == PresetEntry::Source::factory && s.category.isEmpty() });
    }
    groups.selected = juce::String (section);
    groups.repaint();
}

void PresetBrowser::setSection (int index)
{
    section = juce::jlimit (0, (int) sections.size() - 1, index);
    groups.selected = juce::String (section);
    groups.repaint();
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
    const auto selected = getSelectedRow() >= 0 ? rows[(size_t) getSelectedRow()] : PresetEntry();
    rows.clear();
    for (const auto* listOf : { &factory, &user, &synth })
        for (const auto& e : *listOf)
            if (matches (e, words)) rows.push_back (e);
    list.updateContent();
    int keep = -1;
    for (int r = 0; r < (int) rows.size() && keep < 0 && ! selected.isNone(); ++r)
        if (rows[(size_t) r].sameAs (selected)) keep = r;
    if (keep < 0 && text.trim().isNotEmpty())
    {
        // The best match first: the name as typed, then a name starting
        // with it, then one holding it, then the first row.
        const auto typed = text.trim().toLowerCase();
        int best = 4;
        for (int r = 0; r < (int) rows.size(); ++r)
        {
            const auto n = rows[(size_t) r].name.toLowerCase();
            const int rank = n == typed ? 0 : n.startsWith (typed) ? 1 : n.contains (typed) ? 2 : 3;
            if (rank < best) { best = rank; keep = r; }
        }
    }
    if (keep >= 0) selectRow (keep);
    else list.deselectAllRows();
    list.repaint();
    repaint();
}

int PresetBrowser::findRow (const juce::String& name) const
{
    for (int r = 0; r < (int) rows.size(); ++r)
        if (rows[(size_t) r].name == name) return r;
    return -1;
}

void PresetBrowser::selectRow (int row)
{
    if (row < 0 || row >= (int) rows.size()) return;
    list.selectRow (row);
    list.scrollToEnsureRowIsOnscreen (row);
}

int PresetBrowser::getSelectedRow() const
{
    const int r = list.getSelectedRow();
    return r >= 0 && r < (int) rows.size() ? r : -1;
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
    selectRow (from < 0 ? (step > 0 ? 0 : (int) rows.size() - 1) : from + step);
    return true;
}

bool PresetBrowser::loadSelected (bool closeAfter)
{
    const int r = getSelectedRow() >= 0 ? getSelectedRow() : rows.empty() ? -1 : 0;
    if (r < 0) return false;
    const auto entry = rows[(size_t) r];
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
    if (row < 0 || row >= (int) rows.size() || e.mods.isPopupMenu()) return;
    if (rows[(size_t) row].sameAs (editor.currentPreset()) && ! editor.getModuleProcessor().patchEdited) return; // (already playing)
    loadSelected (false);
}

void PresetBrowser::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    if (row < 0 || row >= (int) rows.size()) return;
    if (! rows[(size_t) row].sameAs (editor.currentPreset())) { loadSelected (true); return; }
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
    const bool mine = r >= 0 && rows[(size_t) r].source == PresetEntry::Source::user;
    saveButton.setEnabled (editor.currentPreset().source == PresetEntry::Source::user);
    deleteButton.setButtonText (deleteArmed ? "Delete it?" : "Delete...");
    deleteButton.ink = deleteArmed ? accent() : Ui::text2;
    for (auto* b : { &saveButton, &saveAsButton, &deleteButton, &importButton }) b->setVisible (! savingAs);
    if (! mine) deleteButton.setVisible (false);
    for (auto* c : std::initializer_list<juce::Component*> { &nameField, &confirmButton, &cancelButton }) c->setVisible (savingAs);
    confirmButton.setButtonText (replaceName.isNotEmpty() ? "Replace" : "Save");
    resized();
}

void PresetBrowser::startSaveAs()
{
    savingAs = true;
    replaceName.clear();
    nameField.setText (juce::String (editor.currentPatch().name), juce::dontSendNotification);
    nameField.selectAll();
    updateButtons();
    resized();
    setStatus ("A name, then Enter. It goes in Mine.");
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
        if (rows[(size_t) r].sameAs (editor.currentPreset())) selectRow (r);
    resized();
    setStatus (message);
}

void PresetBrowser::deleteSelected()
{
    const int r = getSelectedRow();
    if (r < 0 || rows[(size_t) r].source != PresetEntry::Source::user) return;
    if (! deleteArmed)
    {
        deleteArmed = true;
        setStatus ("Click again to move " + rows[(size_t) r].name + " to the trash.");
        return;
    }
    deleteArmed = false;
    juce::String message;
    const bool ok = editor.deletePatch (rows[(size_t) r], message);
    if (ok)
    {
        reload();
        selectRow (juce::jmin (r, (int) rows.size() - 1));
    }
    setStatus (message);
}

const Patch* PresetBrowser::chosenPatch()
{
    const int r = getSelectedRow();
    if (r < 0) return nullptr;
    const auto& e = rows[(size_t) r];
    if (e.sameAs (editor.currentPreset())) return &editor.currentPatch();
    if (e.source == PresetEntry::Source::ilanaSynth) return nullptr; // (it would have to be imported first)
    if (! e.sameAs (readEntry))
    {
        std::string error;
        readEntry = e;
        readPatch = {};
        readOk = e.source == PresetEntry::Source::factory ? PresetLibrary::loadFactory (e.index, readPatch, error) : PresetLibrary::loadUser (e.file, readPatch, error);
    }
    return readOk ? &readPatch : nullptr;
}

void PresetBrowser::resized()
{
    // (The picture's own numbers, as ilanaSynth's picker.)
    const auto card = getLocalBounds();
    const int left = juce::jmin (sideW, card.getWidth() / 5);
    details = card.withLeft (card.getRight() - (card.getWidth() >= 900 ? detailsW : 0));
    const int right = details.getX() - Space::s8;
    closeButton.setBounds (card.getRight() - Space::s8 - 24, 5, 24, 24);
    searchBox = { left, 6, juce::jmin (420, juce::jmin (right, closeButton.getX() - Space::s8) - left), 24 };
    search.setBounds (searchBox.withTrimmedLeft (28).withTrimmedRight (Space::s4));
    groups.setBounds (Space::s6, 38, left - Space::s24, card.getHeight() - 38 - footH - Space::s8);
    const auto area = juce::Rectangle<int> (left - Space::s6, 38, right - left + Space::s6, card.getHeight() - 38 - footH - Space::s4);
    list.setBounds (area.withHeight (juce::jmax (1, area.getHeight() / rowH) * rowH)); // (whole rows only)

    auto foot = card.withTop (card.getBottom() - footH).withTrimmedLeft (left).withTrimmedRight (Space::s12);
    if (savingAs)
    {
        nameField.setBounds (foot.removeFromLeft (260).reduced (0, 2));
        foot.removeFromLeft (Space::s8);
        confirmButton.setBounds (foot.removeFromLeft (84).reduced (0, 2));
        foot.removeFromLeft (Space::s8);
        cancelButton.setBounds (foot.removeFromLeft (76).reduced (0, 2));
        return;
    }
    for (auto* b : { &saveButton, &saveAsButton, &importButton, &deleteButton })
    {
        b->setBounds (foot.removeFromLeft (b->preferredWidth()).reduced (0, 2));
        foot.removeFromLeft (20);
    }
}

void PresetBrowser::paint (juce::Graphics& g)
{
    paintCard (g, getLocalBounds().toFloat(), false);
    auto title = getLocalBounds().withHeight (34).withTrimmedLeft (Space::s12).withRight (searchBox.getX());
    words (g, "PATCHES", title, titleSize, Ui::text, true);
    words (g, juce::String (rows.size()) + " of " + juce::String (factory.size() + user.size() + synth.size()),
           title.withTrimmedLeft (textWidth ("PATCHES", titleSize, true) + Space::s8), 14.2f, Ui::text3);
    paintSearch (g, searchBox.toFloat());

    if (rows.empty())
    {
        const auto& s = sections[(size_t) section];
        const auto text = search.getText().trim().isNotEmpty() ? juce::String ("No patches match. Clear the search or pick All.")
                        : s.source == PresetEntry::Source::user ? "No patches of yours yet. Save as puts the patch here:\n" + PresetLibrary::userFolder().getFullPathName()
                        : s.source == PresetEntry::Source::ilanaSynth ? "No ilanaSynth presets in\n" + PresetLibrary::ilanaSynthFolder().getFullPathName()
                        : juce::String ("Nothing here.");
        g.setColour (Ui::text3);
        g.setFont (font (textSize));
        drawFitted (g, text, list.getBounds().reduced (Space::s16, 0).withHeight (80), juce::Justification::centred, 3);
    }
    paintDetails (g);

    paintRule (g, { Space::s12, getHeight() - footH, getWidth() - 2 * Space::s12, 1 });
    // What just happened, else the keys.
    const int from = (savingAs ? cancelButton.getRight() : (deleteButton.isVisible() ? deleteButton : importButton).getRight()) + Space::s24;
    const auto foot = getLocalBounds().withTop (getHeight() - footH).withTrimmedRight (Space::s12).withLeft (from);
    const auto keys = juce::String::fromUTF8 ("\xe2\x86\x91 \xe2\x86\x93 browse    Enter keep    Esc close");
    if (status.isNotEmpty()) words (g, status, foot, noteSize, Ui::text, false, juce::Justification::centredRight);
    else if (textWidth (keys, noteSize) <= foot.getWidth()) words (g, keys, foot, noteSize, Ui::text3, false, juce::Justification::centredRight);
}

void PresetBrowser::paintDetails (juce::Graphics& g)
{
    const int r = getSelectedRow();
    if (details.isEmpty()) return;
    const int x = details.getX() + Space::s8, width = details.getWidth() - Space::s8 - Space::s12, bottom = getHeight() - footH - Space::s8;
    if (r < 0)
    {
        g.setColour (Ui::text3);
        g.setFont (font (textSize));
        drawFitted (g, "Pick a patch to see its boxes, its effects and what moves in it.", juce::Rectangle<int> (x, 40, width, 60), juce::Justification::topLeft, 3);
        return;
    }
    const auto& e = rows[(size_t) r];
    words (g, e.name, { x, 40, width, 24 }, 23.0f, Ui::text, true);
    words (g, categoryOf (e), { x, 66, width, 16 }, 15.0f, colourOf (e), true);
    int y = 88;
    const auto fact = [&] (const juce::String& name, const juce::String& what)
    {
        if (y + 20 > bottom) return;
        words (g, name, { x, y, 64, 20 }, capsSize, Ui::text3);
        words (g, what, { x + 66, y, width - 66, 20 }, textSize, Ui::text);
        y += 20;
    };
    if (const auto* patch = chosenPatch())
    {
        paintMap (g, *patch, { details.getX(), y, details.getWidth(), 150 });
        y += 150 + 11;
        fact ("SOUND", kindsIn (*patch, [] (const KindDef& k) { return k.category == "Oscillators"; }));
        fact ("FILTER", kindsIn (*patch, [] (const KindDef& k) { return k.category == "Filters"; }));
        fact ("EFFECTS", kindsIn (*patch, [] (const KindDef& k) { return k.fxType != 0 || k.category == "Effects"; }));
        const auto moves = std::count_if (patch->cables.begin(), patch->cables.end(), [] (const Cable& c) { return c.toParam(); });
        fact ("MOVES", moves == 0 ? juce::String ("No modulation") : juce::String (moves) + (moves == 1 ? " modulation" : " modulations"));
        fact ("BOXES", juce::String (patch->modules.size()) + ", " + juce::String (patch->cables.size()) + " cables");
        if (! patch->scenes.empty()) fact ("SCENES", juce::String (patch->scenes.size()));
        y += Space::s8;
    }
    else if (e.source == PresetEntry::Source::ilanaSynth)
    {
        g.setColour (Ui::text3);
        g.setFont (font (textSize));
        drawFitted (g, "An ilanaSynth preset. A click imports it, and says what came across roughly.", juce::Rectangle<int> (x, y + 4, width, 54), juce::Justification::topLeft, 3);
        y += 66;
    }
    if (e.tags.isNotEmpty() && y + 36 <= bottom)
    {
        words (g, "TAGS", { x, y, width, 16 }, capsSize, Ui::text3);
        y += 17;
        int tagX = x;
        for (const auto& tag : juce::StringArray::fromTokens (e.tags, ",", {}))
        {
            const int w = textWidth (tag.trim(), textSize);
            if (tagX > x && tagX + w > x + width) { tagX = x; y += 17; }
            if (y + 16 > bottom) break;
            words (g, tag.trim(), { tagX, y, juce::jmin (w, width), 16 }, textSize, Ui::text2);
            tagX += w + 7;
        }
    }
}

void PresetBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (row < 0 || row >= (int) rows.size()) return;
    const auto& e = rows[(size_t) row];
    const bool lit = selected || e.sameAs (editor.currentPreset());
    if (lit)
    {
        g.setColour (Ui::hover.withAlpha (lit ? 0.85f : 0.4f));
        g.fillRoundedRectangle (juce::Rectangle<int> (width, height).toFloat().reduced (0.0f, 0.7f), 7.0f);
    }
    // The name, its tags in grey, and at the right its category with its colour.
    auto line = juce::Rectangle<int> (0, 0, width, height).withTrimmedLeft (Space::s12);
    auto category = line.removeFromRight (104);
    g.setColour (colourOf (e));
    g.fillEllipse (category.removeFromLeft (13).toFloat().withTrimmedRight (6.0f).withSizeKeepingCentre (6.4f, 6.4f));
    words (g, categoryOf (e), category, 14.2f, Ui::text2);
    const int nameW = juce::jmin (line.getWidth(), 200);
    words (g, e.name, line.removeFromLeft (nameW), 16.0f, Ui::text, lit);
    line = line.withTrimmedLeft (Space::s12).withTrimmedRight (Space::s16);
    // (Whole tags only.)
    juce::String shown;
    for (const auto& tag : juce::StringArray::fromTokens (e.tags, ",", {}))
    {
        const auto more = shown + (shown.isEmpty() ? "" : "   ") + tag.trim();
        if (textWidth (more, noteSize) > line.getWidth()) break;
        shown = more;
    }
    words (g, shown, line, noteSize, lit ? Ui::text2 : Ui::text3);
}
} // namespace ilm
