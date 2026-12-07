// ilanaModule's window: a slim header (name, zoom, undo) over the canvas.
// The editor is the canvas's host: it edits the processor's patch and keeps
// the undo history (whole patches, small as JSON).
#pragma once

#include "Canvas.h"
#include "ModuleProcessor.h"

#include <juce_audio_processors/juce_audio_processors.h>

class IlanaLookAndFeel;

namespace ilm
{
class ModuleEditor : public juce::AudioProcessorEditor, public CanvasHost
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
    void knobMoved (int moduleId, const std::string& paramId, float value) override;
    void knobGestureEnded() override;
    juce::RangedAudioParameter* macroParam (int index) override { return index >= 0 && index < Patch::numMacros ? processor.getMacro (index) : nullptr; }

    bool undo();
    bool redo();
    Canvas& getCanvas() { return *canvas; }

private:
    void pushUndo (const juce::String& what);

    ModuleProcessor& processor;
    std::unique_ptr<IlanaLookAndFeel> look;
    std::unique_ptr<Canvas> canvas;
    juce::TextButton undoButton { "UNDO" }, redoButton { "REDO" }, fitButton { "FIT" };
    std::vector<std::string> undoStack, redoStack;
    juce::String lastWhat;
    bool gestureOpen = false;
};
} // namespace ilm
