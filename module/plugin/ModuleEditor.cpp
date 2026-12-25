#include "ModuleEditor.h"
#include "ScenesPanel.h"
#include "MutatePanel.h"
#include "PresetBrowser.h"

#include "ImportIlana.h"
#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
namespace
{
constexpr int headerHeight = topBarHeight;
constexpr size_t maxUndo = 200;
bool coalesces (const juce::String& what) { return what == "depth" || what == "mutate" || what == "move reroute"; }
}

ModuleEditor::ModuleEditor (ModuleProcessor& p) : juce::AudioProcessorEditor (p), processor (p)
{
    // One look shared by the open editors and the process default while any is
    // open: menus, alerts and file browsers shown on the desktop draw in it
    // too, and its last scope dismisses open menus before the look goes.
    defaultLook = std::make_unique<DefaultLookAndFeelScope>();
    look = &defaultLook->get();
    setLookAndFeel (look);
    // Menus and combo lists open inside the editor (IlanaTheme::menuOptions), as in ilanaSynth.
    getProperties().set ("ilanaCalloutHost", true);
    tooltipWindow = std::make_unique<juce::TooltipWindow> (this, 900);
    canvas = std::make_unique<Canvas> (*this);
    canvas->onViewChanged = [this] { updateZoomButton(); };
    addAndMakeVisible (*canvas);
    perform = std::make_unique<PerformView> (processor, *this);
    addChildComponent (*perform);
    for (auto* t : { &performTab, &patchTab })
        addAndMakeVisible (*t);
    performTab.onClick = [this] { showPerform (true); };
    patchTab.onClick = [this] { showPerform (false); };
    for (auto* b : { &saveButton, &undoButton, &redoButton, &scenesButton, &mutateButton, &zoomButton, &fitButton, &moreButton }) addAndMakeVisible (*b);
    addAndMakeVisible (presetBar);
    presetBar.onPrev = [this] { stepPreset (-1); };
    presetBar.onNext = [this] { stepPreset (1); };
    presetBar.onOpen = [this] { showPresets(); };
    mutateButton.setTooltip ("Mutate: eight nearby versions of the patch (knobs and mod depths, never cables), and DRIFT");
    mutateButton.onClick = [this] { showMutate(); };
    scenesButton.setTooltip ("Scenes: store the patch's knobs and cable depths, morph them with a macro or play them on a timeline in bars");
    scenesButton.onClick = [this] { showScenes(); };
    saveButton.setTooltip ("Save this patch: over your own, or under a new name");
    saveButton.onClick = [this] { saveClicked(); };
    undoButton.setTooltip ("Undo (Ctrl+Z)");
    redoButton.setTooltip ("Redo (Ctrl+Shift+Z)");
    fitButton.setTooltip ("The whole patch in the window (F)");
    zoomButton.onClick = [this] { zoomMenu(); };
    moreButton.onClick = [this] { moreMenu(); };
    chatTab.onClick = [this] { showChat (true); };
    addAndMakeVisible (chatTab);
    updateMcpButton();
    processor.applyFromOutside = [this] (const Patch& next, const std::string& what, std::string& error)
    {
        const auto before = processor.getPatch().toJson();
        if (! processor.applyPatch (next, &error)) return false;
        undoStack.push_back ({ before });
        if (undoStack.size() > maxUndo) undoStack.erase (undoStack.begin());
        redoStack.clear();
        lastWhat = what;
        gestureOpen = false;
        updateHistoryButtons();
        refreshViews();
        markEdited();
        return true;
    };
    undoButton.onClick = [this] { undo(); };
    redoButton.onClick = [this] { redo(); };
    fitButton.onClick = [this] { canvas->fitStep(); };
    // Host automation moved slot knobs: the canvas shows them (no undo step).
    processor.onHostKnobs = [this] (const std::vector<std::tuple<int, std::string, float>>& moved)
    {
        for (auto& [box, knob, value] : moved) canvas->showKnobValue (box, knob, value);
    };
    processor.onPatchReplaced = [this]
    {
        undoStack.clear();
        redoStack.clear();
        canvas->forgetLooks();
        refreshViews();
        refreshPresetBar();
        showPerform (PerformView::hasSomething (processor.getPatch())); // a new patch opens on its play page
    };
    setResizable (true, true);
    setResizeLimits (720, 480, 3200, 2000);
    setSize (1060, 720);
    setWantsKeyboardFocus (true);
    canvas->fitAll (true);
    showPerform (PerformView::hasSomething (processor.getPatch()));
    refreshPresetBar();
}

void ModuleEditor::showMutate()
{
    knobGestureEnded(); // a new visit never folds into an earlier run of auditions
    auto panel = std::make_unique<MutatePanel> (*this);
    panel->onEdited = [this] { refreshCanvasSoon(); };
    juce::CallOutBox::launchAsynchronously (std::move (panel), mutateButton.getBounds(), this);
}

void ModuleEditor::refreshCanvasSoon()
{
    juce::Component::SafePointer<ModuleEditor> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->canvas->refresh(); });
}

void ModuleEditor::showPerform (bool on)
{
    if (on) perform->refresh();
    else canvas->refresh(); // (the page may have recalled a scene)
    perform->setVisible (on);
    canvas->setVisible (! on);
    performTab.setToggleState (on, juce::dontSendNotification);
    patchTab.setToggleState (! on, juce::dontSendNotification);
    resized();
    repaint();
}

bool ModuleEditor::isPerforming() const { return perform->isVisible(); }

ModuleEditor::~ModuleEditor()
{
    processor.onPatchReplaced = nullptr;
    processor.applyFromOutside = nullptr;
    processor.onHostKnobs = nullptr;
    processor.endKnobGestures(); // (a knob destroyed mid-drag: the host's gesture closes)
    // Children first (their attachments and menus use the look), then the look.
    juce::PopupMenu::dismissAllActiveMenus();
    tooltipWindow.reset();
    chat.reset();
    perform.reset();
    canvas.reset();
    setLookAndFeel (nullptr);
}

void ModuleEditor::paint (juce::Graphics& g)
{
    using namespace IlanaTheme;
    g.setColour (Ui::header);
    g.fillRect (getLocalBounds().withHeight (headerHeight));
    // The logo: two sounds into one.
    const auto tile = juce::Rectangle<float> (14.0f, 14.0f, 28.0f, 28.0f);
    g.setColour (accent());
    g.fillRoundedRectangle (tile, 7.0f);
    g.setColour (juce::Colours::white);
    juce::Path p;
    p.startNewSubPath (20.0f, 21.0f);
    p.cubicTo (28.0f, 21.0f, 28.0f, 28.0f, 36.0f, 28.0f);
    p.cubicTo (28.0f, 28.0f, 28.0f, 35.0f, 20.0f, 35.0f);
    g.strokePath (p, juce::PathStrokeType (2.0f));
    for (auto at : { juce::Point<float> (20.0f, 21.0f), { 20.0f, 35.0f }, { 36.0f, 28.0f } })
        g.fillEllipse (juce::Rectangle<float> (5.2f, 5.2f).withCentre (at));
}

void ModuleEditor::resized()
{
    auto head = getLocalBounds().withHeight (headerHeight).withTrimmedLeft (50).withTrimmedRight (8);
    const bool performing = perform != nullptr && perform->isVisible();
    auto left = [&head] (juce::Component& c, int w, int h, int gap) { c.setBounds (head.removeFromLeft (w).withSizeKeepingCentre (w, h)); head.removeFromLeft (gap); };
    auto right = [&head] (juce::Component& c, int w, int gap) { c.setBounds (head.removeFromRight (w).withSizeKeepingCentre (w, 32)); head.removeFromRight (gap); };
    left (patchTab, patchTab.idealWidth(), 32, 4);
    left (performTab, performTab.idealWidth(), 32, 10);
    right (moreButton, moreButton.idealWidth(), 4);
    const bool zooms = ! performing && getWidth() >= 900; // (a narrow window keeps the preset's room; F and the wheel still work)
    fitButton.setVisible (zooms);
    zoomButton.setVisible (zooms);
    if (zooms)
    {
        right (fitButton, fitButton.idealWidth(), 0);
        right (zoomButton, 62, 6);
    }
    right (mutateButton, mutateButton.idealWidth(), 2);
    right (scenesButton, scenesButton.idealWidth(), 8);
    // The preset, SAVE and the two arrows stay together in what is left.
    const int beside = 12 + saveButton.idealWidth() + 10 + 2 * undoButton.idealWidth();
    left (presetBar, juce::jlimit (120, 420, head.getWidth() - beside), 32, 12);
    left (saveButton, saveButton.idealWidth(), 32, 10);
    left (undoButton, undoButton.idealWidth(), 32, 0);
    left (redoButton, redoButton.idealWidth(), 32, 0);
    auto content = getLocalBounds().withTrimmedTop (headerHeight);
    if (isChatOpen()) chat->setBounds (content.removeFromRight (chatWidth));
    canvas->setBounds (content);
    perform->setBounds (content);
    chatTab.setVisible (! isChatOpen());
    chatTab.setBounds (content.getRight() - 17, content.getY() + 14, 17, 74);
    chatTab.toFront (false);
}

void ModuleEditor::saveClicked()
{
    // Over the user patch it is, else SAVE AS in the browser.
    juce::String message;
    if (currentPreset().source == PresetEntry::Source::user && savePatch (message)) return;
    showPresets (true);
}

void ModuleEditor::updateZoomButton()
{
    zoomButton.setButtonText (juce::String (juce::roundToInt (canvas->getZoom() * 100.0f)) + "%");
}

void ModuleEditor::zoomMenu()
{
    juce::PopupMenu m;
    for (int z : { 50, 75, 100, 125, 150, 200 }) m.addItem (z, juce::String (z) + "%", true, juce::roundToInt (canvas->getZoom() * 100.0f) == z);
    juce::Component::SafePointer<ModuleEditor> safe (this);
    m.showMenuAsync (IlanaTheme::menuOptions (&zoomButton), [safe] (int r)
    {
        if (safe != nullptr && r > 0) safe->canvas->setZoom ((float) r / 100.0f, safe->canvas->getLocalBounds().getCentre().toFloat());
    });
}

void ModuleEditor::moreMenu()
{
    auto& mcp = processor.getMcp();
    juce::PopupMenu m;
    m.addItem (1, "Import an ilanaSynth preset...");
    m.addSeparator();
    m.addSectionHeader (mcp.isRunning() ? "MCP IS ON (PORT " + juce::String (mcp.getPort()) + ")" : juce::String ("MCP: CLAUDE BUILDS PATCHES LIVE"));
    m.addItem (2, "MCP server (this computer only)", true, mcp.isRunning());
    if (mcp.isRunning()) m.addItem (3, "Copy the command that connects Claude Code");
    juce::Component::SafePointer<ModuleEditor> safe (this);
    m.showMenuAsync (IlanaTheme::menuOptions (&moreButton), [safe] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->importClicked();
        if (r == 2) safe->mcpClicked();
        if (r == 3) juce::SystemClipboard::copyTextToClipboard ("claude mcp add --transport http ilanamodule http://127.0.0.1:" + juce::String (safe->processor.getMcp().getPort()) + "/mcp");
    });
}

void ModuleEditor::updateHistoryButtons()
{
    undoButton.setEnabled (! undoStack.empty());
    redoButton.setEnabled (! redoStack.empty());
}

void ModuleEditor::showScenes()
{
    auto panel = std::make_unique<ScenesPanel> (*this);
    panel->onEdited = [this] { refreshCanvasSoon(); };
    juce::CallOutBox::launchAsynchronously (std::move (panel), scenesButton.getBounds(), this); // (inside the window: its look)
}

ChatPanel& ModuleEditor::getChat()
{
    if (chat == nullptr)
    {
        chat = std::make_unique<ChatPanel> ([this] { return ensureMcp(); });
        chat->onClose = [this] { showChat (false); };
        addChildComponent (*chat);
    }
    return *chat;
}

void ModuleEditor::showChat (bool open)
{
    auto& panel = getChat();
    panel.setVisible (open);
    if (open) panel.recheckInstall(); // (installed since the last look?)
    resized();
    if (open && panel.getInput().isShowing()) panel.getInput().grabKeyboardFocus();
}

// The chat needs the MCP server: it turns it on (as the MCP button does).
int ModuleEditor::ensureMcp()
{
    auto& mcp = processor.getMcp();
    if (! mcp.isRunning()) mcp.start();
    updateMcpButton();
    return mcp.isRunning() ? mcp.getPort() : 0;
}

void ModuleEditor::updateMcpButton()
{
    const bool on = processor.getMcp().isRunning();
    moreButton.setLit (on);
    moreButton.setTooltip (on ? "Import, and the MCP server (on, port " + juce::String (processor.getMcp().getPort()) + ")" : juce::String ("Import, and the MCP server"));
}

void ModuleEditor::mcpClicked()
{
    auto& mcp = processor.getMcp();
    if (mcp.isRunning()) mcp.stop();
    else if (! mcp.start())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "MCP", "No free port from " + juce::String (McpServer::defaultPort) + " up.");
    else juce::SystemClipboard::copyTextToClipboard ("claude mcp add --transport http ilanamodule http://127.0.0.1:" + juce::String (mcp.getPort()) + "/mcp");
    updateMcpButton();
}

void ModuleEditor::pushUndo (const juce::String& what)
{
    // A drag of a cable's depth (or a run of Mutate auditions) is one step.
    if (gestureOpen && what == lastWhat && coalesces (what)) return;
    undoStack.push_back ({ processor.getPatch().toJson() });
    if (undoStack.size() > maxUndo) undoStack.erase (undoStack.begin());
    redoStack.clear();
    lastWhat = what;
    gestureOpen = true;
    updateHistoryButtons();
}

bool ModuleEditor::applyEdit (const Patch& next, const juce::String& what)
{
    const bool newPatch = what == "import preset" || what == "load preset";
    if (newPatch) processor.storeMacros(); // (undoing the load puts them back)
    const auto before = processor.getPatch().toJson();
    std::string error;
    Patch copy = next;
    if (! processor.applyPatch (copy, &error, newPatch)) // (a new patch: its own host slots, none)
    {
        DBG ("ilanaModule: edit refused: " << error);
        return false;
    }
    if (! (gestureOpen && what == lastWhat && coalesces (what)))
    {
        undoStack.push_back ({ before, newPatch });
        if (undoStack.size() > maxUndo) undoStack.erase (undoStack.begin());
        redoStack.clear();
    }
    lastWhat = what;
    gestureOpen = coalesces (what);
    updateHistoryButtons();
    if (! newPatch) markEdited();
    if (perform != nullptr && perform->isVisible())
    {
        // (Later: the edit may come from one of the page's own buttons.)
        juce::Component::SafePointer<PerformView> safe (perform.get());
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->refresh(); });
    }
    return true;
}

void ModuleEditor::knobMoved (int moduleId, const std::string& paramId, float value)
{
    if (! gestureOpen || lastWhat != "knob") pushUndo ("knob");
    processor.setKnob (moduleId, paramId, value);
    processor.touchKnob (moduleId, paramId, value); // the host records it (a slot: "K3 Filter Cutoff")
    canvas->getWorld().repaint();
    markEdited();
}

void ModuleEditor::knobGestureEnded()
{
    processor.endKnobGestures();
    gestureOpen = false;
    lastWhat.clear();
}

// The canvas, and the play page when it's showing, redraw from the patch.
void ModuleEditor::refreshViews()
{
    canvas->refresh();
    if (perform != nullptr && perform->isVisible()) perform->refresh();
}

// Apply first, then move the entry between the stacks; an entry that
// doesn't parse is dropped (it would block every older step).
bool ModuleEditor::stepHistory (std::vector<HistoryStep>& from, std::vector<HistoryStep>& to)
{
    while (! from.empty())
    {
        Patch p;
        std::string error;
        if (! Patch::fromJson (from.back().patch, p, error)) { from.pop_back(); continue; }
        const bool macros = from.back().macros;
        if (macros) processor.storeMacros();
        const auto now = processor.getPatch().toJson();
        if (! processor.applyPatch (p, &error, macros)) { from.pop_back(); continue; } // refused (e.g. a Code box that no longer compiles): skip it, try the next
        from.pop_back();
        if (macros) processor.recallMacros();
        to.push_back ({ now, macros });
        gestureOpen = false;
        refreshViews();
        // (Back past a load or a save: the entry is the one the name finds.)
        if (processor.loadedPreset.isNone() || juce::String (processor.getPatch().name) != processor.loadedPreset.name)
        {
            processor.loadedPreset = {};
            processor.loadedPresetKnown = false;
        }
        processor.patchEdited = true;
        refreshPresetBar();
        return true;
    }
    return false;
}

bool ModuleEditor::undo() { return stepHistory (undoStack, redoStack); }
bool ModuleEditor::redo() { return stepHistory (redoStack, undoStack); }

bool ModuleEditor::keyPressed (const juce::KeyPress& key)
{
    const bool cmd = key.getModifiers().isCommandDown();
    if (cmd && key.getKeyCode() == 'Z') return key.getModifiers().isShiftDown() ? redo() : undo();
    if (cmd && key.getKeyCode() == 'Y') return redo();
    if (cmd && key.getKeyCode() == 'S')
    {
        saveClicked();
        return true;
    }
    return false;
}
// ------------------------------------------------------------ preset import
bool ModuleEditor::importPreset (const juce::File& file, juce::StringArray& report)
{
    PresetEntry entry;
    entry.source = PresetEntry::Source::ilanaSynth;
    entry.file = file;
    entry.name = file.getFileNameWithoutExtension();
    // (In the ilanaSynth folder it's that list's entry: < > walk from it.)
    const auto folder = PresetLibrary::ilanaSynthFolder();
    if (file.isAChildOf (folder) && file.getParentDirectory() != folder)
        entry.category = file.getParentDirectory().getRelativePathFrom (folder).replaceCharacter ('\\', '/');
    return loadPreset (entry, report);
}

// ------------------------------------------------------------ presets
const PresetEntry& ModuleEditor::currentPreset()
{
    if (! processor.loadedPresetKnown)
    {
        const auto name = juce::String (processor.getPatch().name);
        processor.loadedPreset = name == "Init" ? PresetEntry() : PresetLibrary::findByName (name);
        processor.loadedPresetKnown = true;
    }
    return processor.loadedPreset;
}

void ModuleEditor::markEdited()
{
    if (processor.patchEdited) return;
    processor.patchEdited = true;
    refreshPresetBar();
}

void ModuleEditor::refreshPresetBar()
{
    const auto& e = currentPreset();
    const auto name = juce::String (processor.getPatch().name);
    const auto dot = juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 "));
    juce::String where;
    if (e.isNone()) where = name.isEmpty() || name == "Init" ? "NEW PATCH" : "PATCH";
    else
    {
        where = e.source == PresetEntry::Source::factory ? juce::String ("FACTORY") : e.source == PresetEntry::Source::user ? juce::String ("MY PATCH") : juce::String ("ILANASYNTH");
        if (e.category.isNotEmpty()) where << dot << e.category;
    }
    presetBar.setPreset (name, where, processor.patchEdited);
    updateHistoryButtons();
}

bool ModuleEditor::loadPreset (const PresetEntry& entry, juce::StringArray& report)
{
    report.clear();
    Patch next;
    std::string error;
    bool ok = false;
    switch (entry.source)
    {
        case PresetEntry::Source::factory: ok = PresetLibrary::loadFactory (entry.index, next, error); break;
        case PresetEntry::Source::user: ok = PresetLibrary::loadUser (entry.file, next, error); break;
        case PresetEntry::Source::ilanaSynth:
        {
            auto result = importIlanaPreset (entry.file);
            ok = result.ok;
            error = result.error;
            for (const auto& n : result.notes) report.add (n);
            next = std::move (result.patch);
            break;
        }
        case PresetEntry::Source::none: error = "nothing to load"; break;
    }
    if (! ok)
    {
        report.clear();
        report.add (error);
        return false;
    }
    knobGestureEnded();
    const auto what = entry.source == PresetEntry::Source::ilanaSynth ? "import preset" : "load preset";
    if (! applyEdit (next, what))
    {
        report.add ("the patch didn't load (" + juce::String (entry.name) + ")");
        return false;
    }
    processor.recallMacros(); // (the preset's macro knobs are part of its sound)
    processor.loadedPreset = entry;
    processor.loadedPresetKnown = true;
    processor.patchEdited = false;
    canvas->forgetLooks();
    canvas->refresh();
    canvas->fitAll (true);
    refreshPresetBar();
    return true;
}

bool ModuleEditor::loadPresetAndReport (const PresetEntry& entry)
{
    juce::StringArray report;
    const bool ok = loadPreset (entry, report);
    showReport (entry.name, report, ok);
    return ok;
}

bool ModuleEditor::stepPreset (int delta)
{
    const auto current = currentPreset();
    const auto list = PresetLibrary::listOf (current.isNone() ? PresetEntry::Source::factory : current.source);
    if (list.empty()) return false;
    const int n = (int) list.size();
    int at = -1;
    for (int i = 0; i < n && at < 0; ++i)
        if (list[(size_t) i].sameAs (current)) at = i;
    const int next = at < 0 ? (delta > 0 ? 0 : n - 1) : ((at + delta) % n + n) % n;
    return loadPresetAndReport (list[(size_t) next]);
}

bool ModuleEditor::savePatch (juce::String& message)
{
    const auto current = currentPreset();
    if (current.source != PresetEntry::Source::user)
    {
        message = "This patch isn't one of yours yet: SAVE AS gives it a name.";
        return false;
    }
    processor.storeMacros();
    Patch copy = processor.getPatch();
    copy.name = current.name.toStdString();
    std::string error;
    if (! PresetLibrary::writeUser (copy, current.file, error))
    {
        message = "Couldn't save: " + juce::String (error);
        return false;
    }
    processor.setPatchName (copy.name);
    processor.patchEdited = false;
    refreshPresetBar();
    presetBar.showNotice ("SAVED");
    message = "Saved " + current.name + ".";
    return true;
}

ModuleEditor::SaveAs ModuleEditor::savePatchAs (const juce::String& typed, bool replace, juce::String& message)
{
    const auto name = PresetLibrary::legalName (typed);
    if (name.isEmpty())
    {
        message = "Type a name first.";
        return SaveAs::failed;
    }
    const auto file = PresetLibrary::userFileFor (name);
    if (file.exists() && ! replace)
    {
        message = juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x9c")) + name + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x9d")) + " is already in MY PATCHES. SAVE again to replace it.";
        return SaveAs::exists;
    }
    processor.storeMacros();
    Patch copy = processor.getPatch();
    copy.name = name.toStdString();
    std::string error;
    if (! PresetLibrary::writeUser (copy, file, error))
    {
        message = "Couldn't save: " + juce::String (error);
        return SaveAs::failed;
    }
    processor.setPatchName (copy.name);
    PresetEntry entry;
    entry.source = PresetEntry::Source::user;
    entry.file = file;
    entry.name = name;
    processor.loadedPreset = entry;
    processor.loadedPresetKnown = true;
    processor.patchEdited = false;
    refreshPresetBar();
    presetBar.showNotice ("SAVED");
    message = "Saved " + name + " in MY PATCHES.";
    return SaveAs::saved;
}

bool ModuleEditor::deletePatch (const PresetEntry& entry, juce::String& message)
{
    if (entry.source != PresetEntry::Source::user || ! entry.file.isAChildOf (PresetLibrary::userFolder()))
    {
        message = "Only your own patches can be deleted.";
        return false;
    }
    if (! entry.file.moveToTrash() || entry.file.exists())
    {
        message = "Couldn't move " + entry.name + " to the trash.";
        return false;
    }
    if (entry.sameAs (currentPreset()))
    {
        // (The patch stays as it is, now saved nowhere.)
        processor.loadedPreset = {};
        processor.patchEdited = true;
        refreshPresetBar();
    }
    message = "Moved " + entry.name + " to the trash.";
    return true;
}

void ModuleEditor::showPresets (bool saveAs)
{
    auto browser = std::make_unique<PresetBrowser> (*this);
    if (saveAs) browser->startSaveAs();
    juce::CallOutBox::launchAsynchronously (std::move (browser), presetBar.getBounds(), this); // (inside the window: its look)
}

void ModuleEditor::importClicked()
{
    const auto presets = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("ilanaSynth Presets");
    chooser = std::make_unique<juce::FileChooser> ("Import an ilanaSynth preset", presets.isDirectory() ? presets : juce::File(), "*.ilanapreset");
    juce::Component::SafePointer<ModuleEditor> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
    {
        if (safe == nullptr || ! fc.getResult().existsAsFile()) return;
        juce::StringArray report;
        const bool ok = safe->importPreset (fc.getResult(), report);
        safe->showReport (fc.getResult().getFileNameWithoutExtension(), report, ok);
    });
}

bool ModuleEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && juce::File (files[0]).hasFileExtension ("ilanapreset");
}

void ModuleEditor::filesDropped (const juce::StringArray& files, int, int)
{
    if (! isInterestedInFileDrag (files)) return;
    juce::StringArray report;
    const bool ok = importPreset (juce::File (files[0]), report);
    showReport (juce::File (files[0]).getFileNameWithoutExtension(), report, ok);
}

// What the import left out or played roughly, in the window (nothing to
// read when it all came across).
void ModuleEditor::showReport (const juce::String& name, const juce::StringArray& report, bool ok)
{
    if (report.isEmpty()) return;
    auto text = juce::String();
    for (const auto& line : report) text << juce::String (juce::CharPointer_UTF8 ("\xc2\xb7 ")) << line << "\n";
    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::NoIcon)
                                      .withTitle ((ok ? "Imported " : "Couldn't import ") + name)
                                      .withMessage (text.trimEnd())
                                      .withButton ("OK")
                                      .withAssociatedComponent (this),
                                  nullptr);
}
} // namespace ilm
