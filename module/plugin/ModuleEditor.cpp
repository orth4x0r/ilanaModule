#include "ModuleEditor.h"

#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
namespace
{
constexpr int headerHeight = 44;
constexpr size_t maxUndo = 200;
}

ModuleEditor::ModuleEditor (ModuleProcessor& p) : juce::AudioProcessorEditor (p), processor (p)
{
    look = std::make_unique<IlanaLookAndFeel>();
    setLookAndFeel (look.get());
    canvas = std::make_unique<Canvas> (*this);
    canvas->onViewChanged = [this] { repaint (0, 0, getWidth(), headerHeight); };
    addAndMakeVisible (*canvas);
    for (auto* b : { &undoButton, &redoButton, &fitButton }) addAndMakeVisible (*b);
    undoButton.onClick = [this] { undo(); };
    redoButton.onClick = [this] { redo(); };
    fitButton.onClick = [this] { canvas->fitAll(); };
    processor.onPatchReplaced = [this]
    {
        undoStack.clear();
        redoStack.clear();
        canvas->refresh();
    };
    setResizable (true, true);
    setResizeLimits (720, 480, 3200, 2000);
    setSize (1060, 720);
    setWantsKeyboardFocus (true);
    canvas->fitAll();
}

ModuleEditor::~ModuleEditor()
{
    processor.onPatchReplaced = nullptr;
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
    g.drawText (juce::String (juce::CharPointer_UTF8 ("right-click: add a box  \xc2\xb7  drag from a port: cable  \xc2\xb7  drop a box on a cable: insert  \xc2\xb7  ctrl+wheel: zoom  \xc2\xb7  shift-drag: pick boxes, ctrl+G: group")),
                head.withTrimmedLeft (170).withTrimmedRight (300), juce::Justification::centredLeft, true);
    g.setColour (Ui::text2);
    g.setFont (font (TextSize::body, false, true));
    g.drawText (juce::String (juce::roundToInt (canvas->getZoom() * 100.0f)) + " %",
                head.withTrimmedRight (226).withLeft (head.getRight() - 290), juce::Justification::centredRight, false);
}

void ModuleEditor::resized()
{
    auto head = getLocalBounds().withHeight (headerHeight).reduced (10, 8);
    fitButton.setBounds (head.removeFromRight (56));
    head.removeFromRight (6);
    redoButton.setBounds (head.removeFromRight (64));
    head.removeFromRight (6);
    undoButton.setBounds (head.removeFromRight (64));
    canvas->setBounds (getLocalBounds().withTrimmedTop (headerHeight));
}

void ModuleEditor::pushUndo (const juce::String& what)
{
    // A drag of a cable's depth is one step, however many moves it makes.
    if (gestureOpen && what == lastWhat && what == "depth") return;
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
    if (! processor.applyPatch (copy, &error))
    {
        DBG ("ilanaModule: edit refused: " << error);
        return false;
    }
    if (! (gestureOpen && what == lastWhat && what == "depth"))
    {
        undoStack.push_back (before);
        if (undoStack.size() > maxUndo) undoStack.erase (undoStack.begin());
        redoStack.clear();
    }
    lastWhat = what;
    gestureOpen = what == "depth";
    return true;
}

void ModuleEditor::knobMoved (int moduleId, const std::string& paramId, float value)
{
    if (! gestureOpen || lastWhat != "knob") pushUndo ("knob");
    processor.setKnob (moduleId, paramId, value);
    canvas->getWorld().repaint();
}

void ModuleEditor::knobGestureEnded()
{
    gestureOpen = false;
    lastWhat.clear();
}

bool ModuleEditor::undo()
{
    if (undoStack.empty()) return false;
    Patch p;
    std::string error;
    if (! Patch::fromJson (undoStack.back(), p, error)) return false;
    redoStack.push_back (processor.getPatch().toJson());
    undoStack.pop_back();
    processor.applyPatch (p);
    gestureOpen = false;
    canvas->refresh();
    return true;
}

bool ModuleEditor::redo()
{
    if (redoStack.empty()) return false;
    Patch p;
    std::string error;
    if (! Patch::fromJson (redoStack.back(), p, error)) return false;
    undoStack.push_back (processor.getPatch().toJson());
    redoStack.pop_back();
    processor.applyPatch (p);
    gestureOpen = false;
    canvas->refresh();
    return true;
}

bool ModuleEditor::keyPressed (const juce::KeyPress& key)
{
    const bool cmd = key.getModifiers().isCommandDown();
    if (cmd && key.getKeyCode() == 'Z') return key.getModifiers().isShiftDown() ? redo() : undo();
    if (cmd && key.getKeyCode() == 'Y') return redo();
    return false;
}
} // namespace ilm
