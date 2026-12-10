#include "ModuleEditor.h"
#include "ScenesPanel.h"
#include "MutatePanel.h"

#include "ImportIlana.h"
#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
namespace
{
constexpr int headerHeight = 44;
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
    canvas->onViewChanged = [this] { repaint (0, 0, getWidth(), headerHeight); };
    addAndMakeVisible (*canvas);
    perform = std::make_unique<PerformView> (processor, *this);
    addChildComponent (*perform);
    for (auto* t : { &performTab, &patchTab })
    {
        t->setClickingTogglesState (false);
        t->setColour (juce::TextButton::buttonOnColourId, IlanaTheme::accent());
        addAndMakeVisible (*t);
    }
    performTab.onClick = [this] { showPerform (true); };
    patchTab.onClick = [this] { showPerform (false); };
    for (auto* b : { &undoButton, &redoButton, &fitButton, &importButton, &mcpButton, &scenesButton, &mutateButton }) addAndMakeVisible (*b);
    mutateButton.setTooltip ("Mutate: eight nearby versions of the patch (knobs and mod depths, never cables), and DRIFT");
    mutateButton.onClick = [this] { showMutate(); };
    scenesButton.setTooltip ("Scenes: store the patch's knobs and cable depths, morph them with a macro or play them on a timeline in bars");
    scenesButton.onClick = [this] { showScenes(); };
    mcpButton.onClick = [this] { mcpClicked(); };
    chatTab.onClick = [this] { showChat (true); };
    addAndMakeVisible (chatTab);
    updateMcpButton();
    processor.applyFromOutside = [this] (const Patch& next, const std::string& what, std::string& error)
    {
        const auto before = processor.getPatch().toJson();
        if (! processor.applyPatch (next, &error)) return false;
        undoStack.push_back (before);
        if (undoStack.size() > maxUndo) undoStack.erase (undoStack.begin());
        redoStack.clear();
        lastWhat = what;
        gestureOpen = false;
        refreshViews();
        return true;
    };
    importButton.setTooltip ("Import an ilanaSynth preset as boxes (or drop a .ilanapreset on the window)");
    importButton.onClick = [this] { importClicked(); };
    undoButton.onClick = [this] { undo(); };
    redoButton.onClick = [this] { redo(); };
    fitButton.onClick = [this] { canvas->fitAll(); };
    // Host automation moved slot knobs: the canvas shows them (no undo step).
    processor.onHostKnobs = [this] (const std::vector<std::tuple<int, std::string, float>>& moved)
    {
        for (auto& [box, knob, value] : moved) canvas->showKnobValue (box, knob, value);
    };
    processor.onPatchReplaced = [this]
    {
        undoStack.clear();
        redoStack.clear();
        refreshViews();
        showPerform (PerformView::hasSomething (processor.getPatch())); // a new patch opens on its play page
    };
    setResizable (true, true);
    setResizeLimits (720, 480, 3200, 2000);
    setSize (1060, 720);
    setWantsKeyboardFocus (true);
    canvas->fitAll (true);
    showPerform (PerformView::hasSomething (processor.getPatch()));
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
    for (auto* b : { &fitButton, &importButton }) b->setVisible (! on);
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
    const auto head = getLocalBounds().withHeight (headerHeight);
    g.setColour (Ui::header);
    g.fillRect (head);
    g.setColour (Ui::line);
    g.fillRect (head.withTop (head.getBottom() - 1));
    g.setColour (accent());
    g.setFont (font (TextSize::large, true).withKerningFactor (0.04f));
    g.drawText ("ilanaModule", head.withTrimmedLeft (16).withWidth (150), juce::Justification::centredLeft, false);
    g.setColour (Ui::text3);
    g.setFont (font (TextSize::label));
    // (the canvas shows one hint at a time, for what's happening: see Canvas::currentHint)
    g.setColour (Ui::text2);
    g.setFont (font (TextSize::body, false, true));
    if (! isPerforming())
    g.drawText (juce::String (juce::roundToInt (canvas->getZoom() * 100.0f)) + " %",
                head.withTrimmedRight (226).withLeft (head.getRight() - 290), juce::Justification::centredRight, false);
}

void ModuleEditor::resized()
{
    auto head = getLocalBounds().withHeight (headerHeight).reduced (10, 8);
    const bool performing = perform != nullptr && perform->isVisible();
    if (! performing) { fitButton.setBounds (head.removeFromRight (56)); head.removeFromRight (6); }
    redoButton.setBounds (head.removeFromRight (64));
    head.removeFromRight (6);
    undoButton.setBounds (head.removeFromRight (64));
    head.removeFromRight (16);
    if (! performing) { importButton.setBounds (head.removeFromRight (78)); head.removeFromRight (6); }
    scenesButton.setBounds (head.removeFromRight (84));
    head.removeFromRight (6);
    mutateButton.setBounds (head.removeFromRight (84));
    head.removeFromRight (6);
    mcpButton.setBounds (head.removeFromRight (mcpButton.getToggleState() ? 120 : 64));
    auto content = getLocalBounds().withTrimmedTop (headerHeight);
    if (isChatOpen()) chat->setBounds (content.removeFromRight (chatWidth));
    canvas->setBounds (content);
    perform->setBounds (content);
    chatTab.setVisible (! isChatOpen());
    chatTab.setBounds (content.getRight() - 26, content.getY() + 16, 26, 96);
    chatTab.toFront (false);
    auto tabs = getLocalBounds().withHeight (headerHeight).reduced (0, 8).withTrimmedLeft (160).withWidth (190);
    performTab.setBounds (tabs.removeFromLeft (100));
    tabs.removeFromLeft (4);
    patchTab.setBounds (tabs.removeFromLeft (80));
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
    auto& mcp = processor.getMcp();
    const bool on = mcp.isRunning();
    mcpButton.setToggleState (on, juce::dontSendNotification);
    mcpButton.setButtonText (on ? "MCP :" + juce::String (mcp.getPort()) : juce::String ("MCP"));
    const auto url = "http://127.0.0.1:" + juce::String (on ? mcp.getPort() : McpServer::defaultPort) + "/mcp";
    mcpButton.setTooltip (on ? "Claude can build patches here (this computer only). In a terminal:\nclaude mcp add --transport http ilanamodule " + url + "\n(copied when you turned it on). Click to turn it off."
                             : "Let Claude build patches live over MCP (this computer only). Off until you click.");
    resized();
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
    undoStack.push_back (processor.getPatch().toJson());
    if (undoStack.size() > maxUndo) undoStack.erase (undoStack.begin());
    redoStack.clear();
    lastWhat = what;
    gestureOpen = true;
}

bool ModuleEditor::applyEdit (const Patch& next, const juce::String& what)
{
    const auto before = processor.getPatch().toJson();
    std::string error;
    Patch copy = next;
    if (! processor.applyPatch (copy, &error, what == "import preset")) // (a new patch: its own host slots, none)
    {
        DBG ("ilanaModule: edit refused: " << error);
        return false;
    }
    if (! (gestureOpen && what == lastWhat && coalesces (what)))
    {
        undoStack.push_back (before);
        if (undoStack.size() > maxUndo) undoStack.erase (undoStack.begin());
        redoStack.clear();
    }
    lastWhat = what;
    gestureOpen = coalesces (what);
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
bool ModuleEditor::stepHistory (std::vector<std::string>& from, std::vector<std::string>& to)
{
    while (! from.empty())
    {
        Patch p;
        std::string error;
        if (! Patch::fromJson (from.back(), p, error)) { from.pop_back(); continue; }
        const auto now = processor.getPatch().toJson();
        if (! processor.applyPatch (p, &error)) { from.pop_back(); continue; } // refused (e.g. a Code box that no longer compiles): skip it, try the next
        from.pop_back();
        to.push_back (now);
        gestureOpen = false;
        refreshViews();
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
    return false;
}
// ------------------------------------------------------------ preset import
bool ModuleEditor::importPreset (const juce::File& file, juce::StringArray& report)
{
    const auto result = importIlanaPreset (file);
    report.clear();
    if (! result.ok)
    {
        report.add (result.error);
        return false;
    }
    for (const auto& n : result.notes) report.add (n);
    if (! applyEdit (result.patch, "import preset")) return false;
    canvas->refresh();
    canvas->fitAll (true);
    return true;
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
