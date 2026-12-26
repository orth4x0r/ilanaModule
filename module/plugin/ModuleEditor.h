// ilanaModule's window: one bar (TopBar.h) over the canvas.
// The editor is the canvas's host: it edits the processor's patch and keeps
// the undo history (whole patches, small as JSON).
#pragma once

#include "Canvas.h"
#include "ClaudeChat.h"
#include "PerformView.h"
#include "ModuleProcessor.h"
#include "PresetBar.h"
#include "TopBar.h"

#include "gui/ConfirmOverlay.h"
#include <juce_audio_processors/juce_audio_processors.h>

class IlanaLookAndFeel;
class DefaultLookAndFeelScope;

namespace ilm
{
class ModuleEditor : public juce::AudioProcessorEditor, public CanvasHost, public juce::FileDragAndDropTarget
{
public:
    explicit ModuleEditor (ModuleProcessor&);
    ~ModuleEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    // CanvasHost
    const Patch& currentPatch() const override { return processor.getPatch(); }
    bool applyEdit (const Patch& next, const juce::String& what) override;
    void storeLayout (const Patch& next) override { processor.storeLayout (next); }
    void knobMoved (int moduleId, const std::string& paramId, float value) override;
    void knobGestureEnded() override;
    float boxMeter (int moduleId, int index) override { return processor.getEngine().meter (moduleId, index); }
    bool keyHeld (int note) override { return processor.keyHeld (note); }
    int noteOnCount() override { return processor.noteOnCount(); }
    std::string blockStatus (int groupId) override { return processor.getEngine().blockStatus (groupId); }
    std::string boxStatus (int moduleId) override { return processor.getEngine().boxStatus (moduleId); }
    juce::RangedAudioParameter* macroParam (int index) override { return index >= 0 && index < Patch::numMacros ? processor.getMacro (index) : nullptr; }

    // An ilanaSynth preset (.ilanapreset) as this patch (one undo step). The
    // import report (what was left out or approximated) comes back in report.
    bool importPreset (const juce::File& file, juce::StringArray& report);
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

    bool undo();
    bool redo();
    Canvas& getCanvas() { return *canvas; }

    // ---- Presets (the header's bar and its browser, PresetLibrary).
    // The entry the patch was loaded from or saved to (none: a new or
    // unsaved patch); a loaded session finds its entry by name here.
    const PresetEntry& currentPreset();
    // Loads an entry as the patch: one undo step; its macros too. An
    // ilanaSynth preset goes through the import, whose report comes back.
    bool loadPreset (const PresetEntry& entry, juce::StringArray& report);
    // loadPreset, then the import report in the window (as IMPORT shows it).
    bool loadPresetAndReport (const PresetEntry& entry);
    // < >: the previous / next entry in the current patch's list (wraps;
    // a patch from no list starts the factory list).
    bool stepPreset (int delta);
    // SAVE: over the current user patch (false when it isn't one).
    bool savePatch (juce::String& message);
    // SAVE AS: a new user patch called typed. An existing one is replaced
    // only with replace (else exists and nothing is written).
    enum class SaveAs { saved, exists, failed };
    SaveAs savePatchAs (const juce::String& typed, bool replace, juce::String& message);
    // A user patch to the trash (never another list's).
    bool deletePatch (const PresetEntry& entry, juce::String& message);
    // The browser, over the page under the bar (saveAs: with the name field open).
    void showPresets (bool saveAs = false);
    PresetBar& getPresetBar() { return presetBar; }
    ModuleProcessor& getModuleProcessor() { return processor; }
    void refreshPresetBar();
    // IMPORT FILE (the browser's): a file chooser for a .ilanapreset anywhere.
    void importClicked();

private:
    void pushUndo (const juce::String& what);
    void refreshViews();
    // A step back: the patch, and whether it crosses a preset load, which also
    // set the macro knobs (else those are the host's and stay as they are).
    struct HistoryStep { std::string patch; bool macros = false; };
    bool stepHistory (std::vector<HistoryStep>& from, std::vector<HistoryStep>& to);
    void markEdited();

    ModuleProcessor& processor;
    // (First member, so last to go: the look every child and open menu draws with.)
    std::unique_ptr<DefaultLookAndFeelScope> defaultLook;
    IlanaLookAndFeel* look = nullptr;
    std::unique_ptr<juce::TooltipWindow> tooltipWindow;
    std::unique_ptr<Canvas> canvas;
    std::unique_ptr<PerformView> perform;
    PresetBar presetBar;
    ConfirmOverlay questions; // (questions and reports, over the whole window)
    BarButton patchTab { "PATCH", BarButton::Look::tab }, performTab { "PERFORM", BarButton::Look::tab };
    BarButton saveButton { "SAVE", BarButton::Look::filled }, undoButton { "Undo", BarButton::Look::undo }, redoButton { "Redo", BarButton::Look::redo };
    BarButton scenesButton { "SCENES", BarButton::Look::word }, mutateButton { "MUTATE", BarButton::Look::word };
    BarButton zoomButton { "100%", BarButton::Look::menu }, fitButton { "Fit", BarButton::Look::word }, moreButton { "More", BarButton::Look::dots };
    void saveClicked();
    void zoomMenu();
    void moreMenu();
    void updateHistoryButtons();
    void updateZoomButton();
    void mcpClicked();
public:
    void showReport (const juce::String& name, const juce::StringArray& report, bool ok);
    // SCENES: the panel (a call-out under the button); tests open it directly.
    void showScenes();
    void showMutate();
    // A panel changed the patch: the canvas redraws its boxes after this event.
    void refreshCanvasSoon();
    // PERFORM / PATCH tabs.
    void showPerform (bool perform);
    bool isPerforming() const;
    PerformView& getPerform() { return *perform; }
    // The CLAUDE side tab (closed by default): a chat that edits this patch.
    void showChat (bool open);
    bool isChatOpen() const { return chat != nullptr && chat->isVisible(); }
    ChatPanel& getChat();
    ChatTab& getChatTab() { return chatTab; }
    static constexpr int chatWidth = 360;
private:
    void updateMcpButton(); // (the light on "...")
    int ensureMcp();
    std::unique_ptr<ChatPanel> chat;
    ChatTab chatTab;
    std::unique_ptr<juce::FileChooser> chooser;
    std::vector<HistoryStep> undoStack, redoStack;
    juce::String lastWhat;
    bool gestureOpen = false;
};
} // namespace ilm
