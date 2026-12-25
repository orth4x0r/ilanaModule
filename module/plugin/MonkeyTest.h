// ilanaModule: the random hand on the whole window (tools/MonkeyHand.h).
//   ilanaModuleUiTest --monkey [actions] [seed]
// Checked on the way: the sound stays finite, cards never cover each other,
// undo then redo puts the patch back, a saved patch opens as it was.
#pragma once

#include "../../tools/MonkeyHand.h"
#include "BoxView.h"
#include "GroupView.h"
#include "ModuleEditor.h"
#include "PresetLibrary.h"

#include <cstdio>

namespace ilm
{
struct MonkeyWindow final : juce::Component
{
    explicit MonkeyWindow (juce::Component& editor)
    {
        setOpaque (true);
        addAndMakeVisible (editor);
        setSize (editor.getWidth(), editor.getHeight());
#if JUCE_LINUX
        // (A bare Xvfb has no window manager: the title bar's property names a missing atom.)
        // (JUCE loads X itself, so it is asked for by name, once its display is open.)
        juce::Desktop::getInstance().getDisplays();
        if (auto* x = dlopen ("libX11.so.6", RTLD_LAZY))
            if (auto* setHandler = (void* (*) (int (*) (void*, void*))) dlsym (x, "XSetErrorHandler"))
                setHandler ([] (void*, void*) { return 0; });
#endif
        addToDesktop (juce::ComponentPeer::windowHasTitleBar);
        setVisible (true);
        toFront (true);
    }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
};

inline int runMonkey (int actions, juce::int64 seed)
{
    ModuleProcessor processor;
    processor.setPlayConfigDetails (0, 2, 48000.0, 512);
    processor.prepareToPlay (48000.0, 512);
    juce::Random random (seed ^ 0x5eed);
    std::unique_ptr<ModuleEditor> editor (dynamic_cast<ModuleEditor*> (processor.createEditor()));
    MonkeyWindow window (*editor);
    MonkeyHand::settle (200);
    const auto presets = PresetLibrary::listOf (PresetEntry::Source::factory);

    int failures = 0;
    std::map<std::string, int> seen;
    auto fail = [&] (int step, const std::string& what, const std::string& detail = {})
    {
        ++failures;
        if (++seen[what] > 4) return;
        std::printf ("FAIL: step %d: %s %s (%s)\n", step, what.c_str(), detail.c_str(), processor.getPatch().name.c_str());
        MonkeyHand::printLast();
    };
    juce::AudioBuffer<float> buffer (2, 512);
    std::vector<int> held;
    float loudest = 0.0f;
    auto render = [&] (int step)
    {
        juce::MidiBuffer midi;
        if (random.nextInt (6) == 0)
        {
            held.push_back (30 + random.nextInt (60));
            midi.addEvent (juce::MidiMessage::noteOn (1, held.back(), 0.8f), random.nextInt (512));
        }
        else if (! held.empty() && random.nextInt (5) == 0)
        {
            midi.addEvent (juce::MidiMessage::noteOff (1, held.front()), random.nextInt (512));
            held.erase (held.begin());
        }
        buffer.clear();
        processor.processBlock (buffer, midi);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
                if (! std::isfinite (buffer.getSample (c, i))) { fail (step, "the sound isn't finite"); return; }
        loudest = juce::jmax (loudest, buffer.getMagnitude (0, 512));
    };
    // Where the cards are, and whether the patch holds together.
    auto look = [&] (int step)
    {
        const auto& patch = processor.getPatch();
        for (auto& c : patch.cables)
            if (patch.find (c.fromId) == nullptr || patch.find (c.toId) == nullptr) fail (step, "a cable to a box that is gone");
        for (size_t i = 0; i < patch.cables.size(); ++i)
            for (size_t j = 0; j < i; ++j)
                if (patch.cables[i].sameEnds (patch.cables[j])) fail (step, "the same cable twice", std::to_string (patch.cables[i].fromId) + " > " + std::to_string (patch.cables[i].toId) + " " + patch.cables[i].toPort);
        for (auto& [id, l] : editor->getCanvas().getSnaps())
            if (patch.find (id) == nullptr || patch.find (l.parent) == nullptr) fail (step, "a snap to a box that is gone");
        if (editor->isPerforming() || editor->getCanvas().isDraggingBox()) return;
        auto& world = editor->getCanvas().getWorld();
        std::vector<BoxView*> boxes;
        for (auto* child : world.getChildren())
            if (auto* v = dynamic_cast<BoxView*> (child); v != nullptr && v->isVisible()) boxes.push_back (v);
        auto card = [] (BoxView* v) { return v->cardArea() + v->getPosition().toFloat(); };
        auto name = [&] (BoxView* v) { return v->getKind().id + " " + std::to_string (v->getId()) + " at " + card (v).toNearestInt().toString().toStdString(); };
        for (size_t i = 0; i < boxes.size(); ++i)
        {
            if (! world.getLocalBounds().toFloat().contains (card (boxes[i]))) fail (step, "a card outside the canvas's world", name (boxes[i]));
            for (size_t j = 0; j < i; ++j)
                if (card (boxes[i]).reduced (1.5f).intersects (card (boxes[j]).reduced (1.5f))) fail (step, "two cards cover each other", name (boxes[i]) + " / " + name (boxes[j]));
        }
    };

    MonkeyHand hand (window, seed);
    for (int i = 0; i < actions; ++i)
    {
        if (i % 40 == 0) { MonkeyHand::note ("canvas"); editor->showPerform (false); if (random.nextBool()) editor->getCanvas().fitAll (random.nextBool()); }
        if (i % 150 == 149)
        {
            const auto& preset = presets[(size_t) random.nextInt ((int) presets.size())];
            MonkeyHand::note ("preset " + preset.name.toStdString());
            juce::StringArray report;
            editor->loadPreset (preset, report);
        }
        if (i % 400 == 399)
        {
            editor->setSize (720 + random.nextInt (900), 480 + random.nextInt (500));
            window.setSize (editor->getWidth(), editor->getHeight());
        }
        hand.step();
        render (i);
        look (i);
        if (i % 40 == 39)
        {
            juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
            MonkeyHand::settle (20);
            processor.storeMacros(); // (undoing a preset load stores them: the same on both sides)
            const auto before = processor.getPatch().toJson();
            int done = 0;
            for (int back = 1 + random.nextInt (6); done < back && editor->undo(); ++done) { look (i); render (i); }
            int again = 0;
            for (; again < done && editor->redo(); ++again) look (i);
            processor.storeMacros();
            if (again != done) fail (i, "redo stops early", std::to_string (again) + " of " + std::to_string (done));
            else if (const auto after = processor.getPatch().toJson(); done > 0 && after != before)
            {
                size_t at = 0;
                while (at < before.size() && at < after.size() && before[at] == after[at]) ++at;
                if (const auto* folder = std::getenv ("ILANA_MONKEY_DUMP"))
                {
                    juce::File (folder).getChildFile ("before.json").replaceWithText (before);
                    juce::File (folder).getChildFile ("after.json").replaceWithText (after);
                }
                fail (i, "undo and redo change the patch", before.substr (at > 80 ? at - 80 : 0, 160) + "  ||  " + after.substr (at > 80 ? at - 80 : 0, 160));
            }
            juce::MemoryBlock state;
            processor.getStateInformation (state);
            ModuleProcessor other;
            other.setStateInformation (state.getData(), (int) state.getSize());
            if (other.getPatch().toJson() != processor.getPatch().toJson()) fail (i, "a saved patch opens changed");
        }
        if (random.nextInt (500) == 0)
        {
            MonkeyHand::note ("editor reopened");
            window.removeChildComponent (editor.get());
            processor.editorBeingDeleted (editor.get());
            editor.reset();
            editor.reset (dynamic_cast<ModuleEditor*> (processor.createEditor()));
            window.addAndMakeVisible (*editor);
            window.setSize (editor->getWidth(), editor->getHeight());
        }
    }
    std::printf ("MONKEY %s: seed %lld, %d actions, %d failures, loudest %.2f\n", failures == 0 ? "PASSED" : "FAILED", (long long) seed, actions, failures, loudest);
    window.removeChildComponent (editor.get());
    processor.editorBeingDeleted (editor.get());
    editor.reset();
    return failures == 0 ? 0 : 1;
}
} // namespace ilm
