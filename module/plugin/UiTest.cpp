// ilanaModule slice 2 test: the plugin plays, saves and loads its patch, and
// the canvas's gestures edit it (add, wire, insert on a cable, PER NOTE /
// ONCE, undo, redo, delete). With a folder argument it also writes PNG
// pictures of the window.
#if defined (__linux__)
 #include <dlfcn.h>
#endif
#include "BoxView.h"
#include "GroupLibrary.h"
#include "GroupView.h"
#include "LibraryPopup.h"
#include "BoxPictures.h"
#include "FxPicture.h"
#include "ModuleEditor.h"
#include "ScenesPanel.h"
#include "MutatePanel.h"
#include "CableToolsPanel.h"
#include "CodePanel.h"
#include "PresetBrowser.h"
#include "PresetLibrary.h"
#include <thread>
#include <atomic>
#include "McpServer.h"
#include "ClaudeChat.h"
#include "compiler/Split.h"
#include "compiler/Jit.h"
#include "Module.h"
#include "gui/ConfirmOverlay.h"
#include "HandsTest.h"
#include "MonkeyTest.h"

#include <juce_gui_extra/juce_gui_extra.h>

#include <cstdio>
#include <map>

using namespace ilm;

namespace
{
int failures = 0, checks = 0;

void check (bool ok, const std::string& what)
{
    ++checks;
    if (! ok) ++failures;
    std::printf ("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}

float renderRms (ModuleProcessor& p, double seconds, std::initializer_list<int> notes)
{
    juce::AudioBuffer<float> buffer (2, 512);
    double sum = 0;
    int count = 0;
    for (int b = 0; b < (int) (seconds * 48000.0 / 512.0); ++b)
    {
        juce::MidiBuffer midi;
        if (b == 0) for (int n : notes) midi.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 100), 0);
        p.processBlock (buffer, midi);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i) { sum += buffer.getSample (c, i) * buffer.getSample (c, i); ++count; }
    }
    return (float) std::sqrt (sum / juce::jmax (1, count));
}

const Cable* findCable (const Patch& p, int from, const std::string& to, int toId)
{
    for (auto& c : p.cables)
        if (c.fromId == from && c.toId == toId && c.toPort == to) return &c;
    return nullptr;
}

void snapshot (juce::Component& c, const juce::File& folder, const juce::String& name)
{
    if (folder == juce::File()) return;
    const auto image = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
    juce::PNGImageFormat png;
    auto file = folder.getChildFile (name + ".png");
    file.deleteFile();
    juce::FileOutputStream out (file);
    if (out.openedOk()) png.writeImageToStream (image, out);
    std::printf ("     picture %s\n", file.getFullPathName().toRawUTF8());
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const bool monkey = argc > 1 && juce::String (argv[1]) == "--monkey";
    const juce::File folder = argc > 1 && ! monkey ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]) : juce::File();
    if (folder != juce::File()) folder.createDirectory();
    // Presets: a fresh MY PATCHES folder, and the repo's ilanaSynth presets
    // as the ilanaSynth folder (never the Documents ones).
    const auto patchDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("ilm-uitest-patches", {});
    patchDir.createDirectory();
    const auto repoPresets = juce::File (__FILE__).getParentDirectory().getChildFile ("../../content/user-presets");
    PresetLibrary::setFolderOverrides (patchDir, repoPresets);
    if (monkey)
    {
        const int result = runMonkey (argc > 2 ? juce::String (argv[2]).getIntValue() : 1000, argc > 3 ? juce::String (argv[3]).getLargeIntValue() : 1);
        patchDir.deleteRecursively();
        return result;
    }

    ModuleProcessor proc;
    proc.setPlayConfigDetails (0, 2, 48000.0, 512);
    proc.prepareToPlay (48000.0, 512);
    const float rms = renderRms (proc, 1.0, { 48, 55, 60 });
    check (rms > 0.01f, "the default patch plays a chord (rms " + std::to_string (rms) + ")");

    {
        juce::MemoryBlock state;
        proc.getStateInformation (state);
        ModuleProcessor other;
        other.setStateInformation (state.getData(), (int) state.getSize());
        check (other.getPatch().toJson() == proc.getPatch().toJson(), "state saves and loads the patch");
    }

    // Host quirks: a block longer than prepared, an empty one, a quick second prepare with another size.
    {
        ModuleProcessor odd;
        odd.setPlayConfigDetails (0, 2, 44100.0, 64);
        odd.prepareToPlay (44100.0, 64);
        odd.prepareToPlay (48000.0, 1024);
        juce::AudioBuffer<float> big (2, 4099), none (2, 0);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 1500);
        odd.processBlock (big, midi);
        float peak = 0.0f;
        for (int c = 0; c < 2; ++c) peak = juce::jmax (peak, big.getMagnitude (c, 0, big.getNumSamples()));
        juce::MidiBuffer empty;
        odd.processBlock (none, empty);
        check (peak > 0.0f && std::isfinite (peak), "a block longer than prepared, a 0-sample block and a re-prepare are fine");
    }


    // Live's late echo of a macro edit (from the audio thread, mid-gesture) doesn't step the parameter back.
    {
        auto* macro = proc.getMacro (2);
        macro->beginChangeGesture();
        HandEdit::set (*macro, 0.4f);
        HandEdit::set (*macro, 0.6f);
        std::thread host ([macro] { macro->setValueNotifyingHost (0.4f); });
        host.join();
        const float now = macro->get();
        macro->endChangeGesture();
        check (std::abs (now - 0.6f) < 1.0e-4f, "a host echo of an earlier macro value is put back (" + std::to_string (now) + ")");
        HandEdit::set (*macro, 0.0f);
    }

    // DAW automation: a canvas knob the user moves gets a host slot ("Knob N"),
    // the host gets the gesture; the host's automation moves the knob back.
    {
        struct HostLog final : juce::AudioProcessorListener
        {
            std::vector<std::pair<int, float>> values;
            std::vector<int> begins, ends;
            int infoChanges = 0;
            void audioProcessorParameterChanged (juce::AudioProcessor*, int index, float v) override { values.push_back ({ index, v }); }
            void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int index) override { begins.push_back (index); }
            void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int index) override { ends.push_back (index); }
            void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override { if (d.parameterInfoChanged) ++infoChanges; }
        } log;
        ModuleProcessor dawProc;
        dawProc.setPlayConfigDetails (0, 2, 48000.0, 512);
        dawProc.prepareToPlay (48000.0, 512);
        dawProc.addListener (&log);
        check (dawProc.getParameters().size() == Patch::numMacros + Patch::numHostSlots && dawProc.getSlot (0)->getName (128) == "Knob 1"
                   && dawProc.getSlot (0)->getParameterID() == "slot1" && dawProc.getSlot (0)->isAutomatable(),
               "host parameters: 16 macros and " + std::to_string (Patch::numHostSlots) + " free knob slots (\"Knob 1\", id slot1)");
        int filter = 0;
        for (auto& m : dawProc.getPatch().modules)
            if (m.kind == "filter") filter = m.id;
        const auto& fkind = *findKind ("filter");
        const auto& cutoff = fkind.params[(size_t) fkind.paramIndex ("cutoff")];
        {
            std::unique_ptr<ModuleEditor> ed (dynamic_cast<ModuleEditor*> (dawProc.createEditor()));
            ed->setSize (1060, 720);
            ed->showPerform (false);
            auto& canvas = ed->getCanvas();
            BoxView* fv = nullptr;
            for (int i = 0; i < canvas.getWorld().getNumChildComponents(); ++i)
                if (auto* v = dynamic_cast<BoxView*> (canvas.getWorld().getChildComponent (i)); v != nullptr && v->getId() == filter) fv = v;
            juce::Slider* knob = nullptr;
            if (fv != nullptr)
                knob = dynamic_cast<juce::Slider*> (fv->getComponentAt (fv->knobCentre (fkind.paramIndex ("cutoff")).toInt()));
            check (knob != nullptr, "the filter's CUTOFF knob is on its card");
            if (knob != nullptr)
            {
                knob->setValue (800.0, juce::sendNotificationSync); // (a drag's moves: BoxView's knob -> the editor)
                knob->setValue (1200.0, juce::sendNotificationSync);
                ed->knobGestureEnded();                              // (its drag end)
            }
            auto* slot = dawProc.getSlot (0);
            const int index = slot->getParameterIndex();
            const float want = cutoff.normalise (1200.0f);
            const bool sent = ! log.values.empty() && log.values.back().first == index && std::abs (log.values.back().second - want) < 1.0e-5f;
            check (dawProc.slotOf (filter, "cutoff") == 0 && log.begins == std::vector<int> { index } && log.ends == std::vector<int> { index } && sent && log.values.size() == 2,
                   "a canvas knob drag takes slot 1 and sends the host begin, values (" + std::to_string (log.values.size()) + ", last "
                       + std::to_string (log.values.empty() ? -1.0f : log.values.back().second) + " = " + std::to_string (want) + "), end");
            const auto name = slot->getName (128);
            check (name.startsWith ("K1 ") && name.contains (cutoff.name) && log.infoChanges > 0 && dawProc.getPatch().hostSlots.size() == 1,
                   "the slot is named after its knob and the host told (\"" + name.toStdString() + "\")");

            // Moving it again reuses its slot; another knob takes the next one.
            ed->knobMoved (filter, "cutoff", 900.0f);
            ed->knobMoved (filter, "reso", 0.4f);
            ed->knobGestureEnded();
            check (dawProc.slotOf (filter, "cutoff") == 0 && dawProc.slotOf (filter, "reso") == 1 && log.begins.size() == 3 && log.ends.size() == 3,
                   "a knob keeps its slot; the next knob takes the next free one");

            // The host's automation (no gesture, the audio thread): the engine's knob, then the canvas and the patch.
            std::thread host ([slot] { slot->setValueNotifyingHost (0.25f); });
            host.join();
            juce::AudioBuffer<float> buffer (2, 512);
            juce::MidiBuffer midi;
            dawProc.processBlock (buffer, midi);
            const float hostValue = cutoff.denormalise (0.25f);
            const float engineNow = dawProc.getEngine().paramTarget (filter, "cutoff");
            check (std::abs (engineNow - hostValue) < 0.01f * hostValue, "host automation moves the engine's knob on the audio thread ("
                       + std::to_string (engineNow) + " Hz, want " + std::to_string (hostValue) + ")");
            juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
            const float patchNow = dawProc.getPatch().find (filter)->params.at ("cutoff");
            check (std::abs (patchNow - hostValue) < 0.01f * hostValue && knob != nullptr && std::abs ((float) knob->getValue() - hostValue) < 0.01f * hostValue,
                   "... and, on the message thread, the patch and the canvas knob (" + std::to_string (patchNow) + ")");

            // An undo keeps the slot (the host's automation lane stays on its knob).
            ed->undo();
            check (dawProc.slotOf (filter, "cutoff") == 0, "an undo keeps the knob's host slot");

            // Saved with the state; a new instance has the same slots, names and values.
            juce::MemoryBlock state;
            dawProc.getStateInformation (state);
            ModuleProcessor other;
            other.setStateInformation (state.getData(), (int) state.getSize());
            check (other.slotOf (filter, "cutoff") == 0 && other.slotOf (filter, "reso") == 1 && other.getSlot (0)->getName (128) == name
                       && std::abs (other.getSlot (0)->get() - slot->get()) < 1.0e-5f,
                   "host slots survive saving and loading the plugin state");

            // A box removed frees its slots.
            canvas.removeBox (filter);
            check (dawProc.slotOf (filter, "cutoff") < 0 && dawProc.slotOf (filter, "reso") < 0 && dawProc.getPatch().hostSlots.empty() && slot->getName (128) == "Knob 1",
                   "removing a box frees its host slots");
            ed->undo();
            check (dawProc.slotOf (filter, "cutoff") == 0 && dawProc.slotOf (filter, "reso") == 1 && slot->getName (128) == name, "and undoing that gives them back");
            juce::StringArray notes;
            const auto held = dawProc.getPatch().hostSlots.size();
            const bool other2 = ed->loadPreset (PresetLibrary::listOf (PresetEntry::Source::factory).front(), notes);
            ed->undo();
            check (other2 && held == 2 && dawProc.getPatch().hostSlots.size() == held && dawProc.slotOf (filter, "cutoff") == 0, "undoing a preset load brings the host slots back");
            dawProc.editorBeingDeleted (ed.get());
        }
        dawProc.removeListener (&log);

        // All slots taken: the least recently touched knob gives its slot up.
        {
            ModuleProcessor full;
            Patch many;
            std::vector<int> boxes;
            for (int b = 0; b < 12; ++b) boxes.push_back (many.add ("filter", 400.0f * (float) b, 0.0f));
            full.applyPatch (many);
            static const char* const knobs[] { "cutoff", "reso", "morph", "drive" };
            for (int i = 0; i < Patch::numHostSlots; ++i)
            {
                full.touchKnob (boxes[(size_t) (i / 4)], knobs[i % 4], 0.5f);
                full.endKnobGestures();
            }
            full.touchKnob (boxes[0], "cutoff", 900.0f); // (slot 1 touched again: now the newest)
            full.endKnobGestures();
            const int last = Patch::numHostSlots;
            full.touchKnob (boxes[(size_t) (last / 4)], knobs[last % 4], 0.5f);
            full.endKnobGestures();
            full.touchKnob (boxes[0], "type", 1.0f); // (a menu: no slot)
            full.endKnobGestures();
            check (full.slotOf (boxes[0], "cutoff") == 0 && full.slotOf (boxes[0], "reso") < 0 && full.slotOf (boxes[(size_t) (last / 4)], knobs[last % 4]) == 1
                       && full.slotOf (boxes[0], "type") < 0 && (int) full.getPatch().hostSlots.size() == Patch::numHostSlots,
                   "with every slot taken the least recently touched knob gives its slot up; menus take none");
        }
    }

    {
        std::unique_ptr<ModuleEditor> editor (dynamic_cast<ModuleEditor*> (proc.createEditor()));
        check (editor != nullptr, "editor opens");
        check (IlanaTheme::menuOptions (&editor->getCanvas()).getParentComponent() == editor.get(), "menus and combo lists open inside the editor");
        editor->setSize (1060, 720);
        auto& canvas = editor->getCanvas();
        canvas.fitAll (true);
        snapshot (*editor, folder, "1-default-patch");
        for (auto& m : proc.getPatch().modules)
            if (m.kind == "filter") canvas.setHoverBox (m.id);
        snapshot (*editor, folder, "1b-hover-trace");
        canvas.setHoverBox (0);

        const auto start = proc.getPatch().toJson();
        const int before = (int) proc.getPatch().modules.size();

        // Add a box (the right-click library's action) and drop it on the
        // filter -> VCA cable: it goes in between.
        const Patch& p0 = proc.getPatch();
        int filter = 0, vca = 0, osc = 0, lfo = 0;
        for (auto& m : p0.modules)
        {
            if (m.kind == "filter") filter = m.id;
            if (m.kind == "vca") vca = m.id;
            if (m.kind == "wavetable") osc = m.id;
            if (m.kind == "lfo") lfo = m.id;
        }
        const int fx = canvas.addBox ("aw_fx", { 200.0f, 900.0f });
        check (fx != 0 && (int) proc.getPatch().modules.size() == before + 1, "library adds a box");

        // Where the filter -> VCA cable runs: halfway between the two ports.
        juce::Component& world = canvas.getWorld();
        BoxView* fv = nullptr;
        BoxView* vv = nullptr;
        BoxView* xv = nullptr;
        for (int i = 0; i < world.getNumChildComponents(); ++i)
            if (auto* v = dynamic_cast<BoxView*> (world.getChildComponent (i)))
            {
                if (v->getId() == filter) fv = v;
                if (v->getId() == vca) vv = v;
                if (v->getId() == fx) xv = v;
            }
        check (fv != nullptr && vv != nullptr && xv != nullptr, "every box has a view");
        if (fv != nullptr && vv != nullptr && xv != nullptr)
        {
            const auto a = fv->getPosition().toFloat() + fv->outputPos (0);
            const auto b = vv->getPosition().toFloat() + vv->inputPos (0);
            const auto mid = (a + b) * 0.5f;
            canvas.moveBox (fx, mid - xv->cardArea().getCentre());
            const auto& p = proc.getPatch();
            check (findCable (p, filter, "in", fx) != nullptr && findCable (p, fx, "in", vca) != nullptr && findCable (p, filter, "in", vca) == nullptr,
                   "dropping a box on a cable inserts it (filter -> airwindows -> VCA)");
        }

        // Wire the LFO to the oscillator's position knob (a mod cable).
        check (canvas.connect (lfo, "out", osc, "param:pos") && findCable (proc.getPatch(), lfo, "param:pos", osc) != nullptr,
               "a cable onto a knob");
        check (! canvas.connect (lfo, "out", osc, "notes"), "a modulation cable can't go into a notes input");
        for (int i = 0; i < world.getNumChildComponents(); ++i)
            if (auto* v = dynamic_cast<BoxView*> (world.getChildComponent (i)); v != nullptr && v->getId() == osc)
            {
                const int pos = v->getKind().paramIndex ("pos");
                const auto port = v->modPortPos (pos);
                check (std::abs (port.x - v->cardArea().getX()) < 0.5f && v->modPortAt (port) == pos,
                       "a modulated knob gets its own named port on the box's left edge");
            }

        canvas.togglePerNote (filter);
        check (! proc.getPatch().find (filter)->perNote, "PER NOTE -> ONCE");
        const float rmsAfter = renderRms (proc, 0.5, { 60 });
        check (rmsAfter > 0.01f, "the edited patch still plays (rms " + std::to_string (rmsAfter) + ")");
        canvas.fitAll();
        snapshot (*editor, folder, "2-after-edits");

        // Knob gesture = one undo step.
        editor->knobMoved (filter, "cutoff", 500.0f);
        editor->knobMoved (filter, "cutoff", 400.0f);
        editor->knobGestureEnded();
        check (std::abs (proc.getPatch().find (filter)->params.at ("cutoff") - 400.0f) < 0.01f, "knob edit lands in the patch");
        editor->undo();
        check (proc.getPatch().find (filter)->params.count ("cutoff") == 0, "a knob drag undoes in one step");

        int undos = 0;
        while (editor->undo()) ++undos;
        // (The host slot the knob drag took stays: automation is the host's, not an undo step.)
        auto withoutSlots = [] (Patch p) { p.hostSlots.clear(); return p.toJson(); };
        check (withoutSlots (proc.getPatch()) == start && proc.slotOf (filter, "cutoff") >= 0,
               "undo all the way returns the opening patch (" + std::to_string (undos) + " steps), the knob keeps its host slot");
        int redos = 0;
        while (editor->redo()) ++redos;
        check (redos == undos + 1 && proc.getPatch().find (fx) != nullptr, "redo brings every step back");

        canvas.removeBox (fx);
        const auto& p = proc.getPatch();
        check (p.find (fx) == nullptr && findCable (p, filter, "in", fx) == nullptr, "delete removes a box and its cables");

        canvas.setZoom (1.4f, { 300.0f, 300.0f });
        snapshot (*editor, folder, "3-zoomed");
        canvas.setZoom (0.42f, { 0.0f, 0.0f });
        snapshot (*editor, folder, "3b-far-titles");
        canvas.setZoom (0.32f, { 0.0f, 0.0f });
        snapshot (*editor, folder, "3c-far-slabs");
        editor->setSize (1600, 900);
        canvas.fitAll();
        snapshot (*editor, folder, "4-big-window");

        // Slice 3: an FM voice through two of ilanaSynth's effects, an MSEG on its level.
        {
            const int fm = canvas.addBox ("fm", { 0.0f, 1200.0f });
            const int delay = canvas.addBox ("fx_delay", { 360.0f, 1200.0f });
            const int reverb = canvas.addBox ("fx_reverb", { 720.0f, 1200.0f });
            const int mseg = canvas.addBox ("mseg", { 0.0f, 1750.0f });
            int notes = 0, out = 0;
            for (auto& m : proc.getPatch().modules)
            {
                if (m.kind == "notes_in") notes = m.id;
                if (m.kind == "out") out = m.id;
            }
            const bool wired = canvas.connect (notes, "notes", fm, "notes") && canvas.connect (fm, "out", delay, "in")
                            && canvas.connect (delay, "out", reverb, "in") && canvas.connect (reverb, "out", out, "in")
                            && canvas.connect (notes, "notes", mseg, "notes") && canvas.connect (mseg, "out", fm, "param:level2");
            check (fm != 0 && delay != 0 && reverb != 0 && mseg != 0 && wired, "FM, effect and MSEG boxes add and wire");
            proc.prepareToPlay (48000.0, 512);
            juce::AudioBuffer<float> buffer (2, 512);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), 0);
            double sum = 0.0;
            bool finite = true;
            for (int b = 0; b < 60; ++b)
            {
                buffer.clear();
                proc.processBlock (buffer, midi);
                midi.clear();
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 512; ++i)
                    {
                        const float v = buffer.getSample (ch, i);
                        finite = finite && std::isfinite (v);
                        sum += (double) v * v;
                    }
            }
            const auto rmsFx = (float) std::sqrt (sum / (60.0 * 1024.0));
            check (finite && rmsFx > 0.01f, "FM -> Delay -> Reverb plays (rms " + std::to_string (rmsFx) + ")");
            canvas.fitAll();
            snapshot (*editor, folder, "5-fm-fx-mseg");
        }

        // Slice 4: fold the day-one voice into one card; a sequencer drives
        // a second voice and MIDI OUT; the Macros box shows the plugin's macros.
        {
            const auto& p0 = proc.getPatch();
            std::vector<int> voice;
            int notes = 0, out = 0, fm = 0;
            for (auto& m : p0.modules)
            {
                if (m.kind == "wavetable" || m.kind == "filter" || m.kind == "env" || m.kind == "lfo" || m.kind == "vca") voice.push_back (m.id);
                if (m.kind == "notes_in") notes = m.id;
                if (m.kind == "out") out = m.id;
                if (m.kind == "fm") fm = m.id;
            }
            canvas.setPicked (voice);
            const int group = canvas.groupBoxes (canvas.getPicked(), "Day-one voice");
            check (group != 0 && proc.getPatch().groups.size() == 1 && proc.getPatch().groups[0].members.size() == voice.size(),
                   "five picked boxes become a group");
            canvas.setFolded (group, true);
            int hidden = 0;
            for (int i = 0; i < canvas.getWorld().getNumChildComponents(); ++i)
                if (auto* v = dynamic_cast<BoxView*> (canvas.getWorld().getChildComponent (i)))
                    if (! v->isVisible()) ++hidden;
            check (hidden == (int) voice.size(), "folding hides the group's boxes (" + std::to_string (hidden) + ")");
            const float foldedRms = renderRms (proc, 0.5, { 60 });
            check (foldedRms > 0.01f, "a folded group still plays (display only)");
            snapshot (*editor, folder, "6-folded-group");

            const int seq = canvas.addBox ("seq", { 0.0f, 2400.0f });
            const int midiOut = canvas.addBox ("midi_out", { 400.0f, 2400.0f });
            const int macros = canvas.addBox ("macros", { 800.0f, 2400.0f });
            const bool wired = canvas.connect (seq, "notes", fm, "notes") && canvas.connect (seq, "notes", midiOut, "notes")
                            && canvas.connect (macros, "m1", fm, "param:level2");
            juce::ignoreUnused (notes, out);
            check (seq != 0 && midiOut != 0 && macros != 0 && wired, "sequencer, MIDI OUT and Macros boxes add and wire");

            proc.getMacro (0)->setValueNotifyingHost (0.75f);
            bool knobFollows = false;
            for (int i = 0; i < canvas.getWorld().getNumChildComponents(); ++i)
                if (auto* v = dynamic_cast<BoxView*> (canvas.getWorld().getChildComponent (i)); v != nullptr && v->getId() == macros)
                    for (int c = 0; c < v->getNumChildComponents(); ++c)
                        if (auto* k = dynamic_cast<juce::Slider*> (v->getChildComponent (c)); k != nullptr && std::abs (k->getValue() - 0.75) < 1.0e-3)
                            knobFollows = true;
            check (knobFollows, "the Macros box's knob 1 follows the plugin's Macro 1");

            // MIDI OUT: the sequencer's notes leave the plugin.
            juce::AudioBuffer<float> buffer (2, 512);
            juce::MidiBuffer midi;
            int ons = 0;
            for (int b = 0; b < 100; ++b)
            {
                buffer.clear();
                midi.clear();
                proc.processBlock (buffer, midi);
                for (const auto meta : midi) ons += meta.getMessage().isNoteOn() ? 1 : 0;
            }
            check (ons >= 6, "the sequencer's notes go out as MIDI (" + std::to_string (ons) + " notes in about 1 s)");
            check (proc.getBusCount (false) == ModuleProcessor::numOutBuses && proc.producesMidi(), "the plugin has OUT 2-8 and MIDI out");

            // Saved and loaded: groups and macros come back.
            juce::MemoryBlock state;
            proc.getStateInformation (state);
            ModuleProcessor other;
            other.setStateInformation (state.getData(), (int) state.getSize());
            check (other.getPatch().groups.size() == 1 && other.getPatch().groups[0].folded && std::abs (other.getMacro (0)->get() - 0.75f) < 1.0e-3f,
                   "a saved patch keeps its groups and macros");

            canvas.fitAll();
            snapshot (*editor, folder, "7-song");
            canvas.setFolded (group, false);
            canvas.fitAll();
            snapshot (*editor, folder, "8-open-group");

            // Slice 5: the group saved to the library and dropped back in.
            const auto lib = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilm-ui-group-lib");
            lib.deleteRecursively();
            GroupLibrary::setFolder (lib.getFullPathName().toStdString());
            std::string savedAs;
            const bool saved = canvas.saveGroupToLibrary (group, savedAs);
            const auto boxesBefore = proc.getPatch().modules.size();
            const bool inserted = saved && canvas.insertSavedGroup (savedAs, { 0.0f, 3400.0f });
            check (saved && inserted && proc.getPatch().groups.size() == 2 && proc.getPatch().modules.size() == boxesBefore + voice.size(),
                   "a group saved to the library drops back in as a copy (" + savedAs + ")");
            lib.deleteRecursively();
        }

        // Slice 5: toolbox parts, Euclid, WEST and BODY on a fresh canvas.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int eu = canvas.addBox ("euclid", { 0.0f, 0.0f });
            const int osc = canvas.addBox ("wavetable", { 400.0f, 0.0f });
            const int west = canvas.addBox ("west", { 800.0f, 0.0f });
            const int body = canvas.addBox ("body", { 1200.0f, 0.0f });
            const int svf = canvas.addBox ("svf", { 1600.0f, 0.0f });
            const int out = canvas.addBox ("out", { 2000.0f, 0.0f });
            const int lfo = canvas.addBox ("lfo", { 0.0f, 600.0f });
            const int quant = canvas.addBox ("quantize", { 400.0f, 600.0f });
            const int slew = canvas.addBox ("slew", { 800.0f, 600.0f });
            const bool wired = canvas.connect (eu, "notes", osc, "notes") && canvas.connect (eu, "notes", west, "notes")
                            && canvas.connect (eu, "notes", body, "notes") && canvas.connect (osc, "out", west, "in")
                            && canvas.connect (west, "out", body, "in") && canvas.connect (body, "out", svf, "in")
                            && canvas.connect (svf, "low", out, "in") && canvas.connect (lfo, "out", quant, "in")
                            && canvas.connect (quant, "out", slew, "in") && canvas.connect (slew, "out", body, "param:size");
            check (wired, "Euclid -> Wavetable -> WEST -> BODY -> SVF -> Out, LFO -> Quantizer -> Slew on BODY's size: all wire");
            juce::AudioBuffer<float> buffer (2, 512);
            juce::MidiBuffer midi;
            double sum = 0;
            bool finite = true;
            for (int b = 0; b < 200; ++b)
            {
                buffer.clear();
                midi.clear();
                proc.processBlock (buffer, midi);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 512; ++i)
                    {
                        const float v = buffer.getSample (ch, i);
                        finite = finite && std::isfinite (v);
                        sum += (double) v * v;
                    }
            }
            const auto rms = (float) std::sqrt (sum / (200.0 * 1024.0));
            check (finite && rms > 0.001f, "the Euclid / WEST / BODY patch plays on its own (rms " + std::to_string (rms) + ")");
            canvas.fitAll();
            snapshot (*editor, folder, "9-toolbox-west-body");
        }
        // Blueprint-style: a reroute dot on a cable, dragged; compact parts.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int osc = canvas.addBox ("wavetable", { 420.0f, 0.0f });
            const int z = canvas.addBox ("z1", { 840.0f, 60.0f });
            const int sh = canvas.addBox ("sh", { 900.0f, 1000.0f });
            const int lfo = canvas.addBox ("lfo", { 420.0f, 1000.0f });
            const int out = canvas.addBox ("out", { 1300.0f, 0.0f });
            canvas.connect (n, "notes", osc, "notes");
            canvas.connect (osc, "out", z, "in");
            canvas.connect (z, "out", out, "in");
            canvas.connect (lfo, "out", sh, "in");
            int cable = -1;
            const auto& cs = proc.getPatch().cables;
            for (size_t i = 0; i < cs.size(); ++i)
                if (cs[i].fromId == z) cable = (int) i;
            canvas.addReroute (cable, { 1150.0f, 260.0f });
            const auto hit = canvas.rerouteAt ({ 1150.0f, 260.0f });
            check (cable >= 0 && proc.getPatch().cables[(size_t) cable].via.size() == 1 && hit.first == cable && hit.second == 0,
                   "double-click on a cable adds a reroute dot that can be grabbed");
            bool compact = false;
            for (int i = 0; i < canvas.getWorld().getNumChildComponents(); ++i)
                if (auto* v = dynamic_cast<BoxView*> (canvas.getWorld().getChildComponent (i)); v != nullptr && v->getId() == sh)
                    compact = v->isCompact() && v->cardArea().getWidth() < BoxView::cardWidth;
            check (compact, "a part with no knobs is a compact card");
            canvas.fitAll();
            snapshot (*editor, folder, "11-blueprint");

            // Blueprint round 2: Alt+click a port cuts its cables; comment colours; type to search.
            const auto before = proc.getPatch().cables.size();
            canvas.cutPort (lfo, "out", true);
            check (proc.getPatch().cables.size() == before - 1, "Alt+click on a port cuts its cables");
            canvas.connect (lfo, "out", sh, "in");
            const int gid = canvas.groupBoxes ({ z, out }, "Output");
            canvas.setGroupColour (gid, GroupView::palette()[1].argb);
            Patch back;
            std::string err;
            Patch::fromJson (proc.getPatch().toJson(), back, err);
            check (gid != 0 && back.groups.size() == 1 && back.groups[0].colour == GroupView::palette()[1].argb,
                   "a group's comment colour is saved with the patch");
            const int gid2 = canvas.groupBoxes ({ lfo, sh }, "Wobble");
            canvas.setGroupColour (gid2, GroupView::palette()[6].argb);
            canvas.fitAll();
            snapshot (*editor, folder, "12-blueprint-comments");

            std::string pickedKind;
            LibraryPopup popup ({ "My Voice" }, [&pickedKind] (const LibraryPopup::Entry& e) { pickedKind = e.kindId; });
            popup.setSize (300, 440);
            popup.getSearch().setText ("rev", false);
            popup.setFilter ("rev"); // the field posts its change; no message loop here
            bool reverb = false, headers = false;
            for (auto& e : popup.getEntries()) { reverb = reverb || e.kindId == "fx_reverb"; headers = headers || e.header; }
            check (reverb && ! headers, "typing \"rev\" in the library finds Reverb (no category headers while searching)");
            snapshot (popup, folder, "12-library-search");
            check (popup.pickFirst() && ! pickedKind.empty(), "Enter takes the first match (" + pickedKind + ")");
            popup.getSearch().setText ("my voice", false);
            popup.setFilter ("my voice"); // the field posts its change; no message loop here
            check (! popup.getEntries().empty() && popup.getEntries()[0].savedGroup == "My Voice", "saved groups are found by name");
        }

        // Step 1c: the Physical boxes (String, Electric Piano, Modal, Modal Engine).
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int out = canvas.addBox ("out", { 1800.0f, 0.0f });
            int x = 0;
            for (const char* id : { "string", "epiano", "modal", "modal_engine" })
            {
                const int b = canvas.addBox (id, { 380.0f + 360.0f * (float) (x % 4), 0.0f });
                canvas.connect (n, "notes", b, "notes");
                canvas.connect (b, "out", out, "in");
                ++x;
            }
            juce::AudioBuffer<float> buffer (2, 512);
            juce::MidiBuffer midi;
            double sum = 0;
            for (int b = 0; b < 60; ++b)
            {
                buffer.clear();
                midi.clear();
                if (b == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
                proc.processBlock (buffer, midi);
                for (int i = 0; i < 512; ++i) sum += (double) buffer.getSample (0, i) * buffer.getSample (0, i);
            }
            const auto rms = (float) std::sqrt (sum / (60.0 * 512.0));
            check (rms > 0.01f && std::isfinite (rms), "String + Electric Piano + Modal + Modal Engine play a note (rms " + std::to_string (rms) + ")");
            canvas.fitAll();
            snapshot (*editor, folder, "13-physical");
        }

        // Slice B: Sampler and Granular with their files, Audio In.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int smp = canvas.addBox ("sampler", { 380.0f, 0.0f });
            const int gr = canvas.addBox ("granular", { 740.0f, 0.0f });
            const int ai = canvas.addBox ("audio_in", { 740.0f, 900.0f });
            const int out = canvas.addBox ("out", { 1100.0f, 0.0f });
            canvas.connect (n, "notes", smp, "notes");
            canvas.connect (n, "notes", gr, "notes");
            canvas.connect (smp, "out", out, "in");
            canvas.connect (gr, "out", out, "in");
            canvas.connect (ai, "out", out, "in");
            canvas.setBoxData (smp, "factory:1");
            canvas.setBoxData (gr, "factory:3");
            auto dataOf = [&] (int box) { for (auto& m : proc.getPatch().modules) if (m.id == box) return m.data; return std::string ("?"); };
            check (dataOf (smp) == "factory:1" && dataOf (gr) == "factory:3", "a Sampler's and a Granular's files are set from the card");
            editor->undo();
            check (dataOf (gr).empty(), "loading a file is one undo step");
            editor->redo();
            canvas.fitAll();
            snapshot (*editor, folder, "14-samples");
        }

        // Slice C: the DX7 box, and an ilanaSynth preset imported as boxes.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int dx = canvas.addBox ("dx7", { 380.0f, 0.0f });
            const int out = canvas.addBox ("out", { 760.0f, 0.0f });
            canvas.connect (n, "notes", dx, "notes");
            canvas.connect (dx, "out", out, "in");
            canvas.setBoxData (dx, "factory:2");
            bool named = false;
            auto& w = canvas.getWorld();
            for (int i = 0; i < w.getNumChildComponents(); ++i)
                if (auto* v = dynamic_cast<BoxView*> (w.getChildComponent (i)); v != nullptr && v->getId() == dx)
                    for (auto* combo : v->getChildren())
                        if (auto* c = dynamic_cast<juce::ComboBox*> (combo))
                            named = named || c->getItemText (0).contains ("  ");
            check (named, "the DX7 card's VOICE menu names the bank's voices");
            canvas.fitAll();
            snapshot (*editor, folder, "15-dx7");

            const auto presets = juce::File (__FILE__).getParentDirectory().getChildFile ("../../content/user-presets");
            juce::StringArray report;
            proc.storeMacros(); // (the step back holds the macro knobs as they stood)
            const auto before = proc.getPatch().toJson();
            const bool retro = editor->importPreset (presets.getChildFile ("Retro Bass.ilanapreset"), report);
            int oscs = 0;
            for (auto& m : proc.getPatch().modules) oscs += m.kind == "wavetable" ? 1 : 0;
            check (retro && oscs == 2, "IMPORT: Retro Bass arrives as boxes (" + std::to_string (oscs) + " wavetables)");
            editor->undo();
            check (proc.getPatch().toJson() == before, "an import is one undo step");
            const bool ep = editor->importPreset (presets.getChildFile ("E.PIANO 1 (ROM3A) modded.ilanapreset"), report);
            check (ep && report.size() <= 2, "IMPORT: E.PIANO 1 arrives whole (" + std::to_string (report.size()) + " report notes)");
            check (! editor->importPreset (presets.getChildFile ("missing.ilanapreset"), report) && report.size() == 1, "IMPORT: a missing file reports and changes nothing");
            check (editor->isInterestedInFileDrag ({ presets.getChildFile ("Retro Bass.ilanapreset").getFullPathName() }), "a .ilanapreset can be dropped on the window");
            const float rms = renderRms (proc, 0.6, { 60 });
            check (rms > 0.005f && std::isfinite (rms), "the imported E.PIANO 1 plays (rms " + std::to_string (rms) + ")");
            snapshot (*editor, folder, "16-import");
            {
                // Its labels: one sign each, and beside the cards, off their knobs.
                bool oneSign = true, beside = true;
                int inMargin = 0;
                for (auto& [text, area] : canvas.cableWords())
                {
                    oneSign = oneSign && ! text.contains ("+ +");
                    for (auto* c : canvas.getWorld().getChildren())
                        if (auto* v = dynamic_cast<BoxView*> (c); v != nullptr && v->isVisible())
                        {
                            const auto card = v->cardArea() + v->getPosition().toFloat();
                            if (card.contains (area)) { ++inMargin; break; } // (a snapped modulator's, in its header)
                            if (! canvas.isSnapped (v->getId()) && card.reduced (0.5f).intersects (area)) { // (between two snapped cards there is no room beside)
                                beside = false; std::printf ("     %s lies on %s\n", text.toRawUTF8(), v->getTitle().toRawUTF8()); }
                        }
                }
                check (oneSign && beside && inMargin > 0, "cable labels stand beside the cards, with one sign");

                // Fit: no smaller than the words can be read; pressed again, all of it.
                canvas.setZoom (1.0f, {});
                canvas.fitStep();
                const float first = canvas.getZoom();
                canvas.fitStep();
                const float second = canvas.getZoom();
                canvas.setZoom (1.0f, {});
                canvas.fitStep();
                check (first >= Canvas::wordsZoom && second <= first && juce::approximatelyEqual (canvas.getZoom(), first),
                       "Fit keeps the words readable, pressed again it shows the whole patch (" + std::to_string (first) + ", " + std::to_string (second) + ")");
            }
        }

        // MUTATE: eight versions, audition one, back to the start.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int o = canvas.addBox ("wavetable", { 380.0f, 0.0f });
            const int f = canvas.addBox ("filter", { 760.0f, 0.0f });
            const int out = canvas.addBox ("out", { 1140.0f, 0.0f });
            canvas.connect (n, "notes", o, "notes");
            canvas.connect (o, "out", f, "in");
            canvas.connect (f, "out", out, "in");
            const auto start = proc.getPatch().toJson();
            MutatePanel panel (*editor);
            panel.makeVariations();
            panel.audition (2);
            const bool changed = proc.getPatch().toJson() != start && proc.getPatch().cables.size() == 3;
            panel.back();
            check (panel.numVariations() == 8 && changed && proc.getPatch().toJson() == start,
                   "MUTATE: eight versions, one heard, BACK returns to the start");
            editor->addChildComponent (panel);
            snapshot (panel, folder, "26-mutate");
            editor->removeChildComponent (&panel);
        }

        // Roadmap step 4: the Modal Engine split open into String, Body and Room.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int m = canvas.addBox ("modal_engine", { 380.0f, 0.0f });
            const int out = canvas.addBox ("out", { 1300.0f, 0.0f });
            canvas.connect (n, "notes", m, "notes");
            canvas.connect (m, "out", out, "in");
            const float whole = renderRms (proc, 0.5, { 57 });
            {
                juce::AudioBuffer<float> buffer (2, 512);
                juce::MidiBuffer midi;
                midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                for (int b = 0; b < 200; ++b) { proc.processBlock (buffer, midi); midi.clear(); }
            }
            const bool menu = canvas.canSplitBox (m);
            canvas.splitBox (m);
            const auto& p = proc.getPatch();
            int stages = 0;
            for (auto& box : p.modules) stages += box.kind == "me_body" || box.kind == "me_room" ? 1 : 0;
            check (menu && stages == 2 && p.find (m) != nullptr && p.groups.size() == 1,
                   "Split open: Modal Engine = String, Body, Room boxes in a group");
            const float split = renderRms (proc, 0.5, { 57 });
            check (std::abs (split - whole) < 0.05f * whole + 1e-4f, "the split Modal Engine plays as the box did (rms " + std::to_string (split) + " vs " + std::to_string (whole) + ")");
            canvas.fitAll();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            snapshot (*editor, folder, "29-split-modal-engine");
        }

        // CABLE TOOLS: shaping on the wire; the panel and the badge.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int o = canvas.addBox ("wavetable", { 380.0f, 0.0f });
            const int out = canvas.addBox ("out", { 760.0f, 0.0f });
            const int l = canvas.addBox ("lfo", { 0.0f, 560.0f });
            canvas.connect (n, "notes", o, "notes");
            canvas.connect (o, "out", out, "in");
            canvas.connect (n, "notes", l, "notes");
            canvas.connect (l, "out", o, "param:pos");
            const auto cables = proc.getPatch().cables;
            CableToolsPanel panel (*editor, cables[1]);
            CableTools t;
            t.delayMs = 120.0f; t.slewMs = 2.0f;
            panel.setTools (t, 0.7f);
            CableToolsPanel modPanel (*editor, cables.back());
            CableTools tm;
            tm.polarity = CableTools::unipolar; tm.quantize = 4; tm.curve = 0.4f;
            modPanel.setTools (tm, 0.5f);
            const auto& p = proc.getPatch();
            check (p.cables[1].tools == t && std::abs (p.cables[1].depth - 0.7f) < 1e-4f && p.cables.back().tools == tm && p.cables.size() == 4,
                   "CABLE TOOLS: the panel puts gain, slew, delay, polarity, curve and quantize on the wire");
            canvas.refresh();
            canvas.fitAll();
            snapshot (*editor, folder, "27-cable-badges");
            editor->addChildComponent (modPanel);
            snapshot (modPanel, folder, "28-cable-tools");
            editor->removeChildComponent (&modPanel);
        }

        // PERFORM: macros in use, scenes and Throw pads on one page.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int o = canvas.addBox ("wavetable", { 380.0f, 0.0f });
            const int t = canvas.addBox ("throw", { 760.0f, 0.0f });
            const int out = canvas.addBox ("out", { 1140.0f, 0.0f });
            const int mac = canvas.addBox ("macros", { 0.0f, 600.0f });
            canvas.connect (n, "notes", o, "notes");
            canvas.connect (o, "out", t, "in");
            canvas.connect (t, "out", out, "in");
            canvas.connect (mac, "m2", o, "param:pos");
            Patch withScenes = proc.getPatch();
            withScenes.scenes.push_back (withScenes.captureScene ("Intro"));
            withScenes.set (o, "level", 0.3f);
            withScenes.scenes.push_back (withScenes.captureScene ("Drop"));
            withScenes.sceneControl.source = SceneControl::byMacro;
            withScenes.sceneControl.macro = 4;
            editor->applyEdit (withScenes, "scenes");
            editor->showPerform (true);
            auto& page = editor->getPerform();
            check (editor->isPerforming() && page.numMacroKnobs() == 8 && page.numPads() == 6,
                   "PERFORM: the page shows the macros, the scenes and the Throw pads (" + std::to_string (page.numPads()) + " pads)");
            page.jumpToScene (1);
            check (std::abs (proc.getMacro (4)->get() - 1.0f) < 1.0e-4f, "PERFORM: a scene button moves the macro that plays the scenes");
            page.pressPad (t, 0, true);
            snapshot (*editor, folder, "25-perform");
            page.pressPad (t, 0, false);
            editor->showPerform (false);
            check (! editor->isPerforming() && canvas.isVisible(), "PERFORM: the PATCH tab brings the canvas back");
        }

        // SCENES: store two scenes, play them from the timeline; the panel's picture.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int o = canvas.addBox ("wavetable", { 380.0f, 0.0f });
            const int out = canvas.addBox ("out", { 760.0f, 0.0f });
            canvas.connect (n, "notes", o, "notes");
            canvas.connect (o, "out", out, "in");
            ScenesPanel panel (*editor);
            panel.storeNew();
            Patch louder = proc.getPatch();
            louder.set (o, "level", 0.2f);
            editor->applyEdit (louder, "knob");
            panel.storeNew();
            panel.setSource (SceneControl::byTimeline, 0);
            panel.addStep();
            panel.addStep();
            panel.refresh();
            const auto& p = proc.getPatch();
            check (p.scenes.size() == 2 && p.sceneControl.source == SceneControl::byTimeline && p.sceneControl.steps.size() == 2
                       && p.sceneControl.steps[1].scene == 1,
                   "SCENES: the panel stores scenes and lays out the timeline");
            const int before = (int) p.scenes.size();
            editor->undo();
            check ((int) proc.getPatch().sceneControl.steps.size() == 1 && before == 2, "SCENES: a scene edit is one undo step");
            // A length that isn't in the list (Claude or a file set it) stays when something else of the step is edited.
            Patch threeBars = proc.getPatch();
            threeBars.sceneControl.steps[0].bars = 3.0f;
            editor->applyEdit (threeBars, "scenes");
            panel.refresh();
            const std::function<juce::Button* (juce::Component&)> findGlide = [&findGlide] (juce::Component& in) -> juce::Button*
            {
                for (auto* child : in.getChildren())
                {
                    if (auto* b = dynamic_cast<juce::Button*> (child); b != nullptr && b->getButtonText() == "Glide") return b;
                    if (auto* found = findGlide (*child)) return found;
                }
                return nullptr;
            };
            if (auto* glide = findGlide (panel))
            {
                glide->setToggleState (true, juce::dontSendNotification);
                glide->onClick();
            }
            const auto step = proc.getPatch().sceneControl.steps[0];
            check (step.glide && step.bars == 3.0f, "SCENES: turning GLIDE on keeps a 3-bar step (" + std::to_string (step.bars) + " bars)");
            panel.refresh();
            editor->addChildComponent (panel); // (the window's look)
            snapshot (panel, folder, "24-scenes");
            editor->removeChildComponent (&panel);
        }

        // Polish: live meters in the effect pictures, the LFO's dot.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int o = canvas.addBox ("wavetable", { 380.0f, 0.0f });
            const int c = canvas.addBox ("fx_comp", { 760.0f, 0.0f });
            const int sh = canvas.addBox ("fx_ott", { 1140.0f, 0.0f });
            const int out = canvas.addBox ("out", { 1520.0f, 0.0f });
            const int l = canvas.addBox ("lfo", { 380.0f, 900.0f });
            canvas.connect (n, "notes", o, "notes");
            canvas.connect (o, "out", c, "in");
            canvas.connect (c, "out", sh, "in");
            canvas.connect (sh, "out", out, "in");
            canvas.connect (n, "notes", l, "notes");
            canvas.connect (l, "out", o, "param:pos");
            {
                Patch next = proc.getPatch();
                next.set (c, "fx_comp_threshold", -40.0f);
                editor->applyEdit (next, "threshold");
            }
            canvas.fitAll();
            // Hold a note while the pictures' timers run.
            juce::AudioBuffer<float> buffer (2, 512);
            for (int b = 0; b < 40; ++b)
            {
                juce::MidiBuffer midi;
                if (b == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 110), 0);
                proc.processBlock (buffer, midi);
                if (b % 4 == 0) juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
            }
            check (editor->boxMeter (c, Meter::compressor) < 0.9f && editor->boxMeter (c, Meter::input) > 0.05f,
                   "the Compressor card reads its live gain reduction");
            check (std::abs (editor->boxMeter (l, Meter::value)) > 0.0f, "the LFO card reads its value now");
            snapshot (*editor, folder, "17-live-meters");
            // A moving LFO redraws its pulse, not the whole world (it did, 30 times a second).
            {
                struct Probe : juce::CachedComponentImage
                {
                    Probe (juce::Rectangle<int> w, int& wholes, int& parts) : world (w), whole (wholes), part (parts) {}
                    void paint (juce::Graphics&) override {}
                    bool invalidateAll() override { ++whole; return true; }
                    bool invalidate (const juce::Rectangle<int>& r) override { ++(r.contains (world) ? whole : part); return true; }
                    void releaseResources() override {}
                    juce::Rectangle<int> world;
                    int &whole, &part;
                };
               #if JUCE_LINUX
                // (a bare virtual display has no window manager: the X error for its missing atom would end the run)
                juce::Desktop::getInstance().getDisplays(); // (JUCE opens the display, and sets its own handler, first)
                if (auto* x11 = dlopen ("libX11.so.6", RTLD_NOW))
                    if (auto* setHandler = (void* (*) (int (*) (void*, void*))) dlsym (x11, "XSetErrorHandler"))
                        setHandler ([] (void*, void*) { return 0; });
               #endif
                editor->addToDesktop (0); // (the canvas moves its signals only while it shows)
                editor->setVisible (true);
                juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
                int whole = 0, part = 0;
                auto& world = canvas.getWorld();
                world.setCachedComponentImage (new Probe (world.getLocalBounds(), whole, part));
                whole = part = 0;
                for (int b = 0; b < 40; ++b)
                {
                    juce::MidiBuffer midi;
                    proc.processBlock (buffer, midi);
                    if (b % 4 == 0) juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
                }
                world.setCachedComponentImage (nullptr);
                editor->removeFromDesktop();
                check (part > 0 && whole == 0, "signals on cables redraw only what moved (" + std::to_string (part) + " small, " + std::to_string (whole) + " whole)");
            }
        }

        // Step 2: split the FM box open; its group runs as one compiled block.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int fm = canvas.addBox ("fm", { 380.0f, 0.0f });
            const int out = canvas.addBox ("out", { 2400.0f, 0.0f });
            canvas.connect (n, "notes", fm, "notes");
            canvas.connect (fm, "out", out, "in");
            const float whole = renderRms (proc, 0.5, { 57 });
            {
                juce::AudioBuffer<float> buffer (2, 512);
                juce::MidiBuffer midi;
                midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                for (int b = 0; b < 8; ++b) { proc.processBlock (buffer, midi); midi.clear(); }
            }
            canvas.splitBox (fm);
            const auto& p = proc.getPatch();
            const BoxGroup* g = p.groups.empty() ? nullptr : &p.groups.back();
            int ops = 0;
            for (auto& m : p.modules) ops += m.kind == "fm_op" ? 1 : 0;
            check (g != nullptr && g->split && p.find (fm) == nullptr && ops == 2 && canvas.groupIsAllParts (g->id),
                   "Split open: the FM box becomes its operators and a VCA in a block (" + std::to_string (ops) + " operators)");
            jit::waitIdle (20000);
            const float split = renderRms (proc, 0.5, { 57 });
            const auto status = g != nullptr ? editor->blockStatus (g->id) : std::string();
            check (std::abs (split - whole) < 0.02f * whole + 1e-4f && (status == "NATIVE" || status == "INTERP"),
                   "the split block plays as the FM box did (rms " + std::to_string (split) + " vs " + std::to_string (whole) + ", " + status + ")");
            canvas.fitAll();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            snapshot (*editor, folder, "18-split-fm");
        }

        // Split the Wavetable box open: table, phase, warps and a read, as one block.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int wt = canvas.addBox ("wavetable", { 380.0f, 0.0f });
            const int out = canvas.addBox ("out", { 1600.0f, 0.0f });
            canvas.connect (n, "notes", wt, "notes");
            canvas.connect (wt, "out", out, "in");
            {
                Patch q = proc.getPatch();
                q.set (wt, "warp", 1.0f);       // Sync
                q.set (wt, "warp_amt", 0.4f);
                q.set (wt, "warp2", 10.0f);     // PD Pulse
                q.set (wt, "warp2_amt", 0.3f);
                q.set (wt, "spectral", 1.0f);
                q.set (wt, "pos", 0.3f);
                proc.applyPatch (q);
                canvas.refresh();
            }
            proc.setNonRealtime (true); // a bounce: spectral copies and the split's tables build as asked
            const float whole = renderRms (proc, 0.5, { 57 });
            {
                juce::AudioBuffer<float> buffer (2, 512);
                juce::MidiBuffer midi;
                midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                for (int b = 0; b < 8; ++b) { proc.processBlock (buffer, midi); midi.clear(); }
            }
            canvas.splitBox (wt);
            const auto& p = proc.getPatch();
            const BoxGroup* g = p.groups.empty() ? nullptr : &p.groups.back();
            int parts = 0;
            for (auto& m : p.modules) parts += m.kind.rfind ("wt_", 0) == 0 ? 1 : 0;
            check (g != nullptr && g->split && p.find (wt) == nullptr && parts == 6 && canvas.groupIsAllParts (g->id),
                   "Split open: the Wavetable box becomes table, spectral, phase, two warps and a read (" + std::to_string (parts) + " parts)");
            jit::waitIdle (20000);
            const float split = renderRms (proc, 0.5, { 57 });
            proc.setNonRealtime (false);
            const auto status = g != nullptr ? editor->blockStatus (g->id) : std::string();
            check (std::abs (split - whole) < 0.02f * whole + 1e-4f && (status == "NATIVE" || status == "INTERP"),
                   "the split Wavetable plays as the box did (rms " + std::to_string (split) + " vs " + std::to_string (whole) + ", " + status + ")");
            canvas.fitAll();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            snapshot (*editor, folder, "19-split-wavetable");
        }

        // Roadmap step 3: an Envelope, an LFO and WEST split open on the
        // canvas, as one voice: they play as the boxes did.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int wt = canvas.addBox ("wavetable", { 380.0f, 0.0f });
            const int west = canvas.addBox ("west", { 760.0f, 0.0f });
            const int vca = canvas.addBox ("vca", { 1140.0f, 0.0f });
            const int env = canvas.addBox ("env", { 700.0f, 750.0f });
            const int lfo = canvas.addBox ("lfo", { 0.0f, 750.0f });
            const int out = canvas.addBox ("out", { 1520.0f, 0.0f });
            canvas.connect (n, "notes", wt, "notes");
            canvas.connect (n, "notes", west, "notes");
            canvas.connect (n, "notes", env, "notes");
            canvas.connect (n, "notes", lfo, "notes");
            canvas.connect (wt, "out", west, "in");
            canvas.connect (west, "out", vca, "in");
            canvas.connect (vca, "out", out, "in");
            {
                Patch q = proc.getPatch();
                q.set (vca, "gain", 0.0f);
                q.connect (env, "out", vca, "param:gain", 1.0f);
                q.connect (lfo, "out", west, "param:fold", 0.3f);
                q.set (env, "release", 0.2f);
                q.set (lfo, "rate", 4.0f);
                proc.applyPatch (q);
                canvas.refresh();
            }
            const float whole = renderRms (proc, 0.5, { 57 });
            {
                juce::AudioBuffer<float> buffer (2, 512);
                juce::MidiBuffer midi;
                midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                for (int b = 0; b < 40; ++b) { proc.processBlock (buffer, midi); midi.clear(); }
            }
            const bool menus = canvas.canSplitBox (env) && canvas.canSplitBox (lfo) && canvas.canSplitBox (west);
            canvas.splitBox (env);
            canvas.splitBox (lfo);
            canvas.splitBox (west);
            const auto& p = proc.getPatch();
            int stages = 0, parts = 0, blocks = 0;
            for (auto& m : p.modules)
            {
                stages += m.kind == "env_stage" ? 1 : 0;
                parts += m.kind == "clock" || m.kind == "lfo_shape" || m.kind.rfind ("west_", 0) == 0 ? 1 : 0;
            }
            for (auto& g : p.groups) blocks += g.split && canvas.groupIsAllParts (g.id) ? 1 : 0;
            check (menus && stages == 5 && parts == 5 && blocks == 3 && p.find (env) == nullptr,
                   "Split open: Envelope = 5 stages + velocity, LFO = clock + shape, WEST = folder, vactrol, gate (" + std::to_string (stages) + " stages, "
                       + std::to_string (parts) + " parts, " + std::to_string (blocks) + " blocks)");
            jit::waitIdle (20000);
            const float split = renderRms (proc, 0.5, { 57 });
            check (std::abs (split - whole) < 0.02f * whole + 1e-4f, "the split Envelope, LFO and WEST play as the boxes did (rms " + std::to_string (split) + " vs " + std::to_string (whole) + ")");
            canvas.fitAll();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            snapshot (*editor, folder, "22-split-env-lfo-west");
            {
                bool clear = true;
                for (auto* c : canvas.getWorld().getChildren())
                    if (auto* frame = dynamic_cast<GroupView*> (c))
                        for (auto* other : canvas.getWorld().getChildren())
                            if (auto* v = dynamic_cast<BoxView*> (other); v != nullptr && (v->getId() == vca || v->getId() == out || v->getId() == wt))
                                clear = clear && ! (v->cardArea().toNearestInt() + v->getPosition()).intersects (frame->getBounds());
                check (clear, "no card outside a split block lies on its frame");
            }
        }
        // The Sequencer split open: step clock, steps, chance, and CV to Notes.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int seq = canvas.addBox ("seq", { 0.0f, 0.0f });
            const int wt = canvas.addBox ("wavetable", { 1000.0f, 0.0f });
            const int out = canvas.addBox ("out", { 1400.0f, 0.0f });
            canvas.connect (seq, "notes", wt, "notes");
            canvas.connect (wt, "out", out, "in");
            canvas.splitBox (seq);
            const auto& p = proc.getPatch();
            int cv = 0;
            for (auto& m : p.modules) cv += m.kind == "cv_notes" ? 1 : 0;
            jit::waitIdle (20000);
            const float rms = renderRms (proc, 1.0, {});
            check (cv == 1 && p.find (seq) == nullptr && rms > 0.01f, "the split Sequencer plays through CV to Notes (rms " + std::to_string (rms) + ")");
            canvas.fitAll();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            snapshot (*editor, folder, "23-split-sequencer");
        }

        // The CODE box: write Faust, APPLY, it plays; a mistake shows Faust's message.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            const int n = canvas.addBox ("notes_in", { 0.0f, 0.0f });
            const int code = canvas.addBox ("code", { 380.0f, 0.0f });
            const int out = canvas.addBox ("out", { 760.0f, 0.0f });
            canvas.connect (n, "notes", code, "notes");
            canvas.connect (code, "out", out, "in");
            jit::waitIdle (20000);
            const float first = renderRms (proc, 0.3, { 57 });
            CodePanel panel (defaultCode(), [&] (const std::string& text) { canvas.setBoxData (code, text); },
                             [&] { return editor->boxStatus (code); });
            panel.setSize (680, 460);
            {
                juce::AudioBuffer<float> buffer (2, 512);
                juce::MidiBuffer midi;
                midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                for (int b = 0; b < 8; ++b) { proc.processBlock (buffer, midi); midi.clear(); }
            }
            panel.applyNow(); // unchanged text: same program
            const float again = renderRms (proc, 0.3, { 57 });
            check (first > 0.02f && std::abs (first - again) < 0.05f * first, "a new CODE box plays its starting program (rms " + std::to_string (first) + ")");

            // A mistake: silent, and the card and the editor say why.
            canvas.setBoxData (code, "process = os.osc(freq);");
            renderRms (proc, 0.2, {}); // (the edit's fade from the old program)
            const float broken = renderRms (proc, 0.2, { 57 });
            const auto status = editor->boxStatus (code);
            check (broken < 1.0e-6f && status.rfind ("ERROR: ", 0) == 0, "a CODE mistake is silent and says why (rms " + std::to_string (broken) + ", " + status + ")");
            CodePanel shown ("process = os.osc(freq);", [] (const std::string&) {}, [&] { return editor->boxStatus (code); });
            snapshot (shown, folder, "20b-code-editor-error");
            canvas.setBoxData (code, defaultCode());
            canvas.fitAll();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            snapshot (*editor, folder, "20-code-box");
            snapshot (panel, folder, "20a-code-editor");
        }

        // The MCP server: Claude builds a patch through the tools; HTTP on 127.0.0.1 only.
        {
            Patch fresh;
            proc.applyPatch (fresh);
            canvas.refresh();
            auto& mcp = proc.getMcp();
            McpServer::previewFolder().deleteRecursively();
            auto call = [&] (const juce::String& method, juce::var params, int rid = 1)
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("jsonrpc", "2.0");
                o->setProperty ("id", rid);
                o->setProperty ("method", method);
                o->setProperty ("params", params);
                return juce::JSON::parse (juce::String (mcp.handle (juce::JSON::toString (juce::var (o)).toStdString())));
            };
            auto toolCall = [&] (const juce::String& name, const juce::String& argsJson)
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("name", name);
                o->setProperty ("arguments", juce::JSON::parse (argsJson));
                const auto r = call ("tools/call", juce::var (o));
                return std::make_pair ((bool) r["result"]["isError"], r["result"]["content"][0]["text"].toString());
            };
            const auto init = call ("initialize", juce::JSON::parse ("{\"protocolVersion\": \"2025-06-18\", \"capabilities\": {}, \"clientInfo\": {\"name\": \"test\", \"version\": \"1\"}}"));
            const auto tools = call ("tools/list", juce::var());
            check (init["result"]["serverInfo"]["name"].toString() == "ilanaModule" && tools["result"]["tools"].size() == 15,
                   "MCP: initialize and 15 tools (" + std::to_string (tools["result"]["tools"].size()) + ")");

            auto idOf = [] (const std::pair<bool, juce::String>& r) { return (int) juce::JSON::parse (r.second)["id"]; };
            const int n = idOf (toolCall ("add_box", "{\"kind\": \"notes_in\", \"x\": 0, \"y\": 0}"));
            const int c = idOf (toolCall ("add_box", "{\"kind\": \"code\", \"x\": 380, \"y\": 0, \"label\": \"Claude's tone\", \"knobs\": {\"k1\": 0.8}}"));
            const int f = idOf (toolCall ("add_box", "{\"kind\": \"filter\", \"x\": 760, \"y\": 0}"));
            const int o = idOf (toolCall ("add_box", "{\"kind\": \"out\", \"x\": 1140, \"y\": 0}"));
            const auto code = toolCall ("set_code", "{\"id\": " + juce::String (c) + ", \"code\": \"phase = (+(freq / SR) : wrap) ~ _;\\nprocess = (2.0 * phase - 1.0) * gate * 0.3 * k1;\"}");
            const auto c1 = toolCall ("connect", "{\"from\": " + juce::String (n) + ", \"from_port\": \"notes\", \"to\": " + juce::String (c) + ", \"to_port\": \"notes\"}");
            const auto c2 = toolCall ("connect", "{\"from\": " + juce::String (c) + ", \"from_port\": \"out\", \"to\": " + juce::String (f) + ", \"to_port\": \"in\"}");
            const auto c3 = toolCall ("connect", "{\"from\": " + juce::String (f) + ", \"from_port\": \"out\", \"to\": " + juce::String (o) + ", \"to_port\": \"in\"}");
            const auto knobs = toolCall ("set_knobs", "{\"id\": " + juce::String (f) + ", \"knobs\": {\"cutoff\": 900}}");
            const auto bad = toolCall ("connect", "{\"from\": " + juce::String (n) + ", \"from_port\": \"notes\", \"to\": " + juce::String (f) + ", \"to_port\": \"in\"}");
            const auto badKnob = toolCall ("set_knobs", "{\"id\": " + juce::String (f) + ", \"knobs\": {\"nope\": 1}}");
            check (n > 0 && c > 0 && f > 0 && o > 0 && ! code.first && code.second == "COMPILED" && ! c1.first && ! c2.first && ! c3.first && ! knobs.first
                       && bad.first && badKnob.first && proc.getPatch().cables.size() == 3,
                   "MCP: Claude places boxes, writes CODE (" + code.second.toStdString() + "), wires and turns knobs; bad cables and knobs are refused ("
                       + bad.second.toStdString() + " / " + badKnob.second.toStdString() + ")");
            const auto preview = toolCall ("render_preview", "{\"notes\": [48, 55], \"seconds\": 0.5, \"release\": 0.2}");
            const auto pv = juce::JSON::parse (preview.second);
            check (! preview.first && ! (bool) pv["silent"] && (bool) pv["finite"] && juce::File (pv["wav"].toString()).existsAsFile(),
                   "MCP: render_preview plays the patch and writes a WAV (peak " + pv["peak_db"].toString().toStdString() + " dB)");
            const int g = (int) juce::JSON::parse (toolCall ("make_group", "{\"ids\": [" + juce::String (c) + ", " + juce::String (f) + "], \"name\": \"Claude's voice\"}").second)["group"];
            const auto undoneTo = proc.getPatch().groups.size();
            editor->undo();
            check (g > 0 && undoneTo == 1 && proc.getPatch().groups.empty(), "MCP: grouping works and each edit is one undo step");
            editor->redo();

            // The real thing over HTTP, from another thread (the edits wait for this one).
            const bool started = mcp.start (McpServer::defaultPort + 20);
            check (started, "MCP: the server listens on 127.0.0.1 (port " + std::to_string (mcp.getPort()) + ")");
            auto post = [] (int port, const std::string& body, const std::string& extraHeader)
            {
                juce::StreamingSocket s;
                if (! s.connect ("127.0.0.1", port, 3000)) return std::string ("no connection");
                const std::string req = "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\nAccept: application/json, text/event-stream\r\n"
                                        + extraHeader + "Content-Length: " + std::to_string (body.size()) + "\r\n\r\n" + body;
                s.write (req.data(), (int) req.size());
                std::string in;
                char buf[4096];
                while (s.waitUntilReady (true, 10000) == 1)
                {
                    const int got = s.read (buf, sizeof (buf), false);
                    if (got <= 0) break;
                    in.append (buf, (size_t) got);
                }
                return in;
            };
            std::string httpPatch, httpForbidden;
            std::atomic<bool> done { false };
            const int port = mcp.getPort();
            std::thread client ([&]
            {
                httpPatch = post (port, R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"get_patch","arguments":{}}})", "");
                httpForbidden = post (port, R"({"jsonrpc":"2.0","id":8,"method":"tools/list"})", "Origin: http://evil.example\r\n");
                done = true;
            });
            for (int i = 0; i < 200 && ! done; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
            client.join();
            mcp.stop();
            check (httpPatch.rfind ("HTTP/1.1 200", 0) == 0 && httpPatch.find ("Claude's tone") != std::string::npos && httpForbidden.rfind ("HTTP/1.1 403", 0) == 0 && ! mcp.isRunning(),
                   "MCP over HTTP: tools answer; a web page's request (Origin) is refused");
            canvas.fitAll();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            snapshot (*editor, folder, "21-mcp-built");
        }

        // The CLAUDE side tab (ilana 2026-12-10): closed by default; a message
        // goes to Claude Code (here a fake one) with ilanaModule's MCP only.
        {
            check (! editor->isChatOpen() && editor->getChatTab().isVisible(), "CLAUDE: the side tab starts closed");
            snapshot (*editor, folder, "30a-claude-tab-closed");
            const auto lines = ClaudeCode::parseLine (R"({"type":"system","subtype":"init","session_id":"s-1"})");
            const auto said = ClaudeCode::parseLine (R"({"type":"assistant","message":{"content":[{"type":"text","text":"Armo un pad."},{"type":"tool_use","name":"mcp__ilanamodule__add_box","input":{"kind":"filter"}}]}})");
            const auto bad = ClaudeCode::parseLine (R"({"type":"result","subtype":"success","is_error":true,"result":"Not logged in"})");
            check (lines.size() == 1 && lines[0].kind == ChatEvent::sessionId && lines[0].text == "s-1"
                       && said.size() == 2 && said[0].text == "Armo un pad." && said[1].kind == ChatEvent::toolCall && said[1].text == "add_box  filter"
                       && bad.size() == 1 && bad[0].kind == ChatEvent::failed && ClaudeCode::parseLine ("not json").empty(),
                   "CLAUDE: Claude Code's stream-json lines read as text, tool calls, session and errors");
           #if ! JUCE_WINDOWS
            const auto fake = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilm-fake-claude.sh");
            const auto argsFile = fake.getSiblingFile ("ilm-fake-claude-args.txt");
            argsFile.deleteFile();
            fake.replaceWithText ("#!/bin/sh\nprintf '%s\\n' \"$@\" >> '" + argsFile.getFullPathName() + "'\n"
                                  "echo '{\"type\":\"system\",\"subtype\":\"init\",\"session_id\":\"fake-7\"}'\n"
                                  "echo 'some warning'\n"
                                  "echo '{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\",\"name\":\"mcp__ilanamodule__get_patch\",\"input\":{}},{\"type\":\"text\",\"text\":\"Listo: pad oscuro \\u00e1\"}]}}'\n"
                                  "echo '{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":false,\"session_id\":\"fake-7\"}'\n");
            fake.setExecutePermission (true);
            editor->showChat (true);
            auto& chat = editor->getChat();
            chat.getClaude().commandOverride = { "/bin/sh", fake.getFullPathName() }; // (through sh: no exec race on a file just written)
            chat.recheckInstall();
            check (editor->isChatOpen() && ! editor->getChatTab().isVisible() && editor->getCanvas().getRight() == chat.getX() && chat.getWidth() == ModuleEditor::chatWidth,
                   "CLAUDE: the tab opens a panel beside the canvas");
            chat.sendMessage ("hace un pad oscuro");
            for (int i = 0; i < 100 && (chat.getClaude().isBusy() || chat.numLines() < 3); ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            juce::StringArray shown;
            for (int i = 0; i < chat.numLines(); ++i) shown.add (chat.lineText (i));
            const auto args = chat.getClaude().lastArguments;
            check (shown.size() == 3 && shown[0] == "hace un pad oscuro" && shown[1] == "get_patch" && shown[2] == juce::String (juce::CharPointer_UTF8 ("Listo: pad oscuro \xc3\xa1"))
                       && chat.getClaude().getSession() == "fake-7" && proc.getMcp().isRunning(),
                   "CLAUDE: a message runs Claude Code and its reply shows (" + shown.joinIntoString (" | ").toStdString() + ")");
            check (args[2] == "-p" && args[3] == "hace un pad oscuro" && args.contains ("--strict-mcp-config") && args.contains ("dontAsk")
                       && args[args.indexOf ("--allowedTools") + 1] == "mcp__ilanamodule" && ! args.contains ("--resume")
                       && args[args.indexOf ("--mcp-config") + 1].endsWith ("mcp.json")
                       && ClaudeCode::workFolder().getChildFile ("mcp.json").loadFileAsString().contains ("127.0.0.1:" + juce::String (proc.getMcp().getPort())),
                   "CLAUDE: Claude Code gets ilanaModule's MCP only, its tools pre-allowed and nothing else");
            chat.sendMessage ("mas brillante");
            for (int i = 0; i < 100 && (chat.getClaude().isBusy() || chat.numLines() < 6); ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
            const auto again = chat.getClaude().lastArguments;
            check (again[again.indexOf ("--resume") + 1] == "fake-7" && chat.numLines() == 6, "CLAUDE: the next message continues the same conversation");
            snapshot (*editor, folder, "30-claude-chat");

            // Not signed in (ilana 2026-12-15, her login had expired): SIGN IN runs
            // `claude auth login`, and once `auth status` says signed in the
            // message goes again by itself.
            {
                const auto signedFlag = fake.getSiblingFile ("ilm-fake-claude-signed");
                signedFlag.deleteFile();
                const auto flag = signedFlag.getFullPathName();
                const auto auth = fake.getSiblingFile ("ilm-fake-claude-auth.sh");
                auth.replaceWithText ("#!/bin/sh\n"
                    "if [ \"$1\" = auth ] && [ \"$2\" = status ]; then if [ -f '" + flag + "' ]; then echo '{\"loggedIn\":true,\"loginExpiresAt\":null}'; else echo '{\"loggedIn\":false}'; fi; exit 0; fi\n"
                    "if [ \"$1\" = auth ] && [ \"$2\" = login ]; then sleep 1; touch '" + flag + "'; exit 0; fi\n"
                    "if [ -f '" + flag + "' ]; then\n"
                    "echo '{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"Pad listo\"}]}}'\n"
                    "echo '{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":false,\"session_id\":\"fake-8\"}'\n"
                    "else echo '{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":true,\"result\":\"Failed to authenticate: this login reached its time limit and cannot be renewed. Run `claude auth login`\"}'; fi\n",
                                      false, false, "\n"); // (plain \n: JUCE writes \r\n by default)
                chat.getClaude().commandOverride = { "/bin/sh", auth.getFullPathName() };
                auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
                const int before = chat.numLines();
                chat.sendMessage ("pad de nuevo");
                for (int i = 0; i < 100 && (chat.getClaude().isBusy() || ! chat.showsSignIn()); ++i) pump (50);
                pump (300);
                const bool offered = chat.showsSignIn() && chat.lineText (chat.numLines() - 1).contains ("SIGN IN");
                snapshot (*editor, folder, "30c-claude-sign-in");
                chat.signIn();
                for (int i = 0; i < 300 && chat.lineText (chat.numLines() - 1) != "Pad listo"; ++i) pump (50);
                juce::StringArray after;
                for (int i = before; i < chat.numLines(); ++i) after.add (chat.lineText (i).replace ("\n", " / "));
                check (offered && chat.lineText (chat.numLines() - 1) == "Pad listo" && ! chat.showsSignIn() && signedFlag.existsAsFile()
                           && ClaudeCode::isSignInError ("Not logged in - Please run /login") && ! ClaudeCode::isSignInError ("Claude stopped (error_max_turns)")
                           && ClaudeCode::signedIn (R"({"loggedIn":true,"loginExpiresAt":null})") && ! ClaudeCode::signedIn (R"({"loggedIn":true,"loginExpiresAt":"2020-01-01T00:00:00Z"})"),
                       "CLAUDE: a login error offers SIGN IN; after signing in the message goes again by itself (" + after.joinIntoString (" | ").toStdString() + ")");
                pump (300);
                chat.getClaude().commandOverride = { "/bin/sh", fake.getFullPathName() };
                auth.deleteFile();
                signedFlag.deleteFile();
            }

            // Not installed: the tab says how to install it.
            chat.getClaude().commandOverride = {};
            const bool installedHere = ! ClaudeCode::findCommand().isEmpty();
            chat.recheckInstall();
            check (chat.showsSetup() != installedHere, "CLAUDE: without Claude Code the tab shows the install steps");
            if (! installedHere) snapshot (*editor, folder, "30b-claude-setup");
            editor->showChat (false);
            check (! editor->isChatOpen() && editor->getChatTab().isVisible() && editor->getCanvas().getRight() == editor->getWidth(), "CLAUDE: closing gives the canvas its width back");
            proc.getMcp().stop();
            fake.deleteFile();
            argsFile.deleteFile();
           #endif
        }

        // Every box has a picture and sections (ilana 2026-12-07): all kinds
        // on one canvas, in rows by category.
        {
            juce::Image img (juce::Image::ARGB, 200, 80, true);
            juce::Graphics g (img);
            std::string missing;
            static const char* const own[] { "wavetable", "env", "lfo", "filter", "fm", "mseg", "notes_in", "code", "vca", "out" };
            for (auto& k : catalog())
            {
                const bool ownPicture = std::find_if (std::begin (own), std::end (own), [&] (const char* o) { return k.id == o; }) != std::end (own);
                const bool fx = makeFxPicture (k, juce::Colours::orange) != nullptr;
                const bool drawn = paintBoxPicture (g, { 0, 0, 200, 80 }, k, [&k] (const std::string& pid)
                {
                    const int i = k.paramIndex (pid);
                    return i >= 0 ? k.params[(size_t) i].def : 0.0f;
                }, juce::Colours::orange);
                if (! ownPicture && ! k.takesFile && ! fx && ! drawn) missing += " " + k.id;
            }
            check (missing.empty(), "every box kind has a picture" + (missing.empty() ? std::string() : " (missing:" + missing + ")"));

            // Pictures of every kind, six to a picture (10-1, 10-2, ...).
            std::vector<std::string> ids;
            for (auto& k : catalog()) ids.push_back (k.id);
            for (size_t first = 0, page = 1; first < ids.size(); first += 6, ++page)
            {
                Patch fresh;
                proc.applyPatch (fresh);
                canvas.refresh();
                for (size_t i = first; i < std::min (ids.size(), first + 6); ++i)
                    canvas.addBox (ids[i], { 440.0f * (float) (i - first), 0.0f });
                canvas.fitAll();
                snapshot (*editor, folder, "10-every-box-" + std::to_string (page));
            }
        }

        // PRESETS: the factory list carried in the plugin, MY PATCHES, the
        // ilanaSynth folder, the bar and the browser.
        {
            editor->showPerform (false);
            // (ilanaExportFactory saved 779; module/presets/factory.zip holds them all.)
            constexpr size_t factoryCount = 779;
            const auto& factory = PresetLibrary::factory();
            check (factory.size() == factoryCount, "PRESETS: the factory index has every exported preset (" + std::to_string (factory.size()) + ")");
            int bad = 0;
            std::string firstBad;
            for (const auto& e : factory)
            {
                Patch p;
                std::string error;
                if (! PresetLibrary::loadFactory (e.index, p, error) || p.name != e.name.toStdString() || p.modules.empty() || e.category.isEmpty())
                {
                    if (bad++ == 0) firstBad = e.name.toStdString() + ": " + error;
                }
            }
            check (bad == 0, "PRESETS: every factory patch parses (" + std::to_string (bad) + " bad" + (bad > 0 ? ", first " + firstBad : std::string()) + ")");
            check (PresetLibrary::factoryCategories().size() >= 10, "PRESETS: the factory patches come in categories (" + std::to_string (PresetLibrary::factoryCategories().size()) + ")");

            auto findFactory = [&] (const juce::String& name)
            {
                for (const auto& e : factory)
                    if (e.name == name) return e;
                return PresetEntry();
            };
            for (const auto* name : { "Rip Bass", "FM Monster", "Upright Balanced" })
            {
                const auto entry = findFactory (name);
                proc.storeMacros(); // (the step back holds the macro knobs as they stood)
                const auto before = proc.getPatch().toJson();
                juce::StringArray report;
                const bool ok = ! entry.isNone() && editor->loadPreset (entry, report);
                auto& bar = editor->getPresetBar();
                check (ok && proc.getPatch().name == name && bar.getName() == name && bar.getWhere().startsWith ("FACTORY") && ! bar.isEdited(),
                       std::string ("PRESETS: loading ") + name + " names the patch and the bar (" + bar.getWhere().toStdString() + ")");
                const float level = renderRms (proc, 1.0, { 60 });
                check (level > 0.001f && std::isfinite (level), std::string ("PRESETS: ") + name + " plays a note (rms " + std::to_string (level) + ")");
                editor->undo();
                check (proc.getPatch().toJson() == before, std::string ("PRESETS: loading ") + name + " is one undo step");
                editor->redo();
            }
            {
                const auto& m = proc.getPatch().modules.front();
                const auto* kind = findKind (m.kind);
                std::string knob;
                for (auto& d : kind->params) if (d.kind == ParamKind::Continuous) { knob = d.id; break; }
                editor->knobMoved (m.id, knob, 0.37f);
                editor->knobGestureEnded();
                check (editor->getPresetBar().isEdited() && proc.patchEdited, "PRESETS: an edit marks the bar EDITED");
            }

            // < >: the factory list in the browser's order, wrapping.
            {
                const auto list = PresetLibrary::listOf (PresetEntry::Source::factory);
                juce::StringArray report;
                editor->loadPreset (list[5], report);
                editor->stepPreset (1);
                const bool forward = editor->currentPreset().sameAs (list[6]);
                editor->stepPreset (-1);
                editor->stepPreset (-1);
                const bool back = editor->currentPreset().sameAs (list[4]);
                editor->loadPreset (list.back(), report);
                editor->stepPreset (1);
                const bool wraps = editor->currentPreset().sameAs (list.front());
                check (forward && back && wraps && proc.getPatch().name == list.front().name.toStdString(), "PRESETS: < > walk the list (and wrap)");
            }

            // Undoing a load puts the macro knobs back too (a load sets them), redo sets the preset's;
            // undoing any other edit leaves them where they are (they are the host's).
            {
                const auto list = PresetLibrary::listOf (PresetEntry::Source::factory);
                juce::StringArray report;
                editor->loadPreset (list[5], report);
                const auto macro = [&proc] { return proc.getMacro (5)->get(); };
                proc.getMacro (5)->setValueNotifyingHost (0.7f);
                editor->loadPreset (list[6], report);
                const float loaded = macro();
                proc.getMacro (5)->setValueNotifyingHost (0.3f);
                editor->undo();
                const float undone = macro();
                editor->redo();
                const float redone = macro();
                check (std::abs (loaded) < 1.0e-3f && std::abs (undone - 0.7f) < 1.0e-3f && std::abs (redone - 0.3f) < 1.0e-3f,
                       "PRESETS: undoing a load brings the macro knobs back, redo too (" + std::to_string (loaded) + ", " + std::to_string (undone) + ", " + std::to_string (redone) + ")");
                editor->applyEdit (proc.getPatch(), "scenes");
                proc.getMacro (5)->setValueNotifyingHost (0.9f);
                editor->undo();
                check (std::abs (macro() - 0.9f) < 1.0e-3f, "PRESETS: undoing an edit leaves the macro knobs alone");
                proc.getMacro (5)->setValueNotifyingHost (0.0f);
            }

            // SAVE AS / SAVE / the state / < > in MY PATCHES.
            {
                juce::String message;
                const auto r1 = editor->savePatchAs ("Test: Patch*", false, message);
                const auto file = patchDir.getChildFile ("Test Patch.ilmpatch");
                Patch back;
                std::string error;
                proc.storeMacros();
                const bool loads = PresetLibrary::loadUser (file, back, error);
                check (r1 == ModuleEditor::SaveAs::saved && file.existsAsFile() && loads && back.toJson() == proc.getPatch().toJson()
                           && editor->getPresetBar().getName() == "Test Patch" && editor->getPresetBar().getWhere().startsWith ("MY PATCH") && ! proc.patchEdited,
                       "PRESETS: SAVE AS writes a patch file in MY PATCHES that loads back the same (" + message.toStdString() + ")");
                const auto r2 = editor->savePatchAs ("Test Patch", false, message);
                const auto r3 = editor->savePatchAs ("Test Patch", true, message);
                check (r2 == ModuleEditor::SaveAs::exists && r3 == ModuleEditor::SaveAs::saved, "PRESETS: SAVE AS asks before replacing a patch of that name");
                check (editor->savePatchAs ("  ", false, message) == ModuleEditor::SaveAs::failed, "PRESETS: SAVE AS needs a name");

                const auto& m = proc.getPatch().modules.front();
                std::string knob;
                for (auto& d : findKind (m.kind)->params) if (d.kind == ParamKind::Continuous) { knob = d.id; break; }
                editor->knobMoved (m.id, knob, 0.61f);
                editor->knobGestureEnded();
                const bool saved = editor->savePatch (message);
                Patch again;
                PresetLibrary::loadUser (file, again, error);
                const auto* sm = again.find (m.id);
                check (saved && ! proc.patchEdited && sm != nullptr && std::abs (sm->params.at (knob) - 0.61f) < 1.0e-4f, "PRESETS: SAVE writes over the patch");

                editor->savePatchAs ("Test Patch 2", false, message);
                juce::MemoryBlock state;
                proc.getStateInformation (state);
                ModuleProcessor other;
                other.setStateInformation (state.getData(), (int) state.getSize());
                std::unique_ptr<ModuleEditor> otherEditor (dynamic_cast<ModuleEditor*> (other.createEditor()));
                check (other.getPatch().name == "Test Patch 2" && otherEditor->getPresetBar().getName() == "Test Patch 2"
                           && otherEditor->getPresetBar().getWhere().startsWith ("MY PATCH"),
                       "PRESETS: the patch's name survives the host's state, and the bar finds it");
                other.editorBeingDeleted (otherEditor.get());
                otherEditor.reset();

                juce::StringArray report;
                editor->loadPreset (PresetLibrary::userPatches().front(), report);
                editor->stepPreset (1);
                check (PresetLibrary::userPatches().size() == 2 && proc.getPatch().name == "Test Patch 2", "PRESETS: < > walk MY PATCHES");
            }

            // ilanaSynth presets, through the import.
            {
                const auto synth = PresetLibrary::ilanaSynthPresets();
                PresetEntry retro;
                for (const auto& e : synth) if (e.name == "Retro Bass") retro = e;
                juce::StringArray report;
                const bool ok = ! retro.isNone() && editor->loadPreset (retro, report);
                check (synth.size() >= 20 && ok && proc.getPatch().name == "Retro Bass" && editor->getPresetBar().getWhere().startsWith ("ILANASYNTH"),
                       "PRESETS: an ilanaSynth preset loads through the import (" + std::to_string (synth.size()) + " in the folder)");
                check (renderRms (proc, 0.8, { 48 }) > 0.001f, "PRESETS: the imported ilanaSynth preset plays");
            }

            // The browser.
            {
                PresetBrowser browser (*editor);
                const auto& sections = browser.getSections();
                check (sections.size() >= 13 && sections[0].text == "All" && sections[1].text == "Mine"
                           && sections[2].text == "ilanaSynth presets" && sections[3].text == "Factory" && sections[4].category.isNotEmpty(),
                       "PRESETS: the browser lists ALL, FACTORY by category, MY PATCHES and ILANASYNTH PRESETS");
                const int entries = (int) browser.getRows().size();
                check (entries == (int) (factoryCount + 2 + PresetLibrary::ilanaSynthPresets().size()), "PRESETS: All shows every patch");
                const int selectedBefore = browser.getSelectedRow();
                check (selectedBefore >= 0 && browser.getRows()[(size_t) selectedBefore].name == "Retro Bass", "PRESETS: the browser opens on the current patch");
                browser.getSearch().setText ("rip bass", false);
                browser.setFilter ("rip bass"); // (the field's own change message comes later, from the message loop)
                const int found = browser.getSelectedRow();
                check (found >= 0 && browser.getRows()[(size_t) found].name == "Rip Bass", "PRESETS: search finds a patch and selects it");
                browser.getSearch().setText ("", false);
                browser.setFilter ({});
                for (int i = 0; i < (int) sections.size(); ++i)
                    if (sections[(size_t) i].text == "Keys") browser.setSection (i);
                browser.selectRow (browser.findRow ("Upright Balanced"));
                const auto key = juce::KeyPress (juce::KeyPress::downKey);
                browser.handleKey (key); // (the search field passes up / down to the list)
                const int down = browser.getSelectedRow();
                const bool loaded = down >= 0 && browser.loadSelected (false);
                check (loaded && proc.getPatch().name == browser.getRows()[(size_t) down].name.toStdString() && browser.getRows()[(size_t) down].category == "Keys",
                       "PRESETS: the browser's down key and load (" + proc.getPatch().name + ")");

                // DELETE: only MY PATCHES, to the trash, asked once.
                for (int i = 0; i < (int) sections.size(); ++i)
                    if (sections[(size_t) i].source == PresetEntry::Source::user) browser.setSection (i);
                browser.selectRow (browser.findRow ("Test Patch"));
                browser.deleteSelected();
                const bool stillThere = patchDir.getChildFile ("Test Patch.ilmpatch").existsAsFile();
                browser.deleteSelected();
                check (stillThere && ! patchDir.getChildFile ("Test Patch.ilmpatch").exists() && PresetLibrary::userPatches().size() == 1,
                       "PRESETS: DELETE asks, then moves the patch to the trash (" + browser.getStatus().toStdString() + ")");
                juce::String message;
                check (! editor->deletePatch (findFactory ("Rip Bass"), message), "PRESETS: factory patches can't be deleted");

                // Pictures: the bar, and the browser open under it (the window at its first size).
                editor->setSize (1060, 720);
                juce::StringArray report;
                editor->loadPreset (findFactory ("Upright Balanced"), report);
                editor->knobMoved (proc.getPatch().modules.front().id, "level", 0.5f);
                editor->knobGestureEnded();
                snapshot (editor->getPresetBar(), folder, "30-preset-bar");
                snapshot (*editor, folder, "30b-preset-bar-window");
                PresetBrowser shown (*editor);
                for (int i = 0; i < (int) shown.getSections().size(); ++i)
                    if (shown.getSections()[(size_t) i].text == "Keys") shown.setSection (i);
                shown.selectRow (shown.findRow ("Upright Balanced"));
                editor->addChildComponent (shown);
                shown.setBounds (IlanaTheme::windowArea (*editor));
                shown.setVisible (true);
                snapshot (shown, folder, "31-preset-browser");
                snapshot (*editor, folder, "31b-preset-browser-window");
                shown.startSaveAs();
                snapshot (shown, folder, "32-preset-save-as");
                editor->removeChildComponent (&shown);
            }
        }

        proc.editorBeingDeleted (editor.get());
    }

    // Snap together: a patch no hand has placed is snapped where there is one
    // obvious place; pulled apart, dragged back, a box let in, one added at the end.
    {
        ModuleProcessor sp;
        sp.setPlayConfigDetails (0, 2, 48000.0, 512);
        sp.prepareToPlay (48000.0, 512);
        Patch p;
        p.name = "Neuro Wobble";
        const int notes = p.add ("notes_in", 0, 0), osc1 = p.add ("wavetable", 0, 0), osc2 = p.add ("wavetable", 0, 0), filter = p.add ("filter", 0, 0), vca = p.add ("vca", 0, 0);
        const int fenv = p.add ("env", 0, 0), lfo = p.add ("lfo", 0, 0), aenv = p.add ("env", 0, 0), drive = p.add ("fx_drive", 0, 0), verb = p.add ("fx_reverb", 0, 0), out = p.add ("out", 0, 0);
        for (int to : { osc1, osc2, fenv, aenv }) p.connect (notes, "notes", to, "notes");
        const auto& dk = *findKind ("fx_drive");
        const auto& rk = *findKind ("fx_reverb");
        p.connect (osc1, "out", filter, "in");
        p.connect (osc2, "out", filter, "in");
        p.connect (filter, "out", vca, "in");
        p.connect (vca, "out", drive, dk.inputs[0].id);
        p.connect (drive, dk.outputs[0].id, verb, rk.inputs[0].id);
        p.connect (verb, rk.outputs[0].id, out, "in");
        p.connect (fenv, "out", filter, "param:cutoff", 0.6f);
        p.connect (lfo, "out", filter, "param:cutoff", 0.18f);
        p.connect (lfo, "out", osc2, "param:pos", 0.35f);
        p.connect (aenv, "out", vca, "param:gain", 1.0f);
        p.set (vca, "gain", 0.0f);
        for (int o : { osc1, osc2 })
        {
            p.set (o, "table", o == osc1 ? 2.0f : 5.0f);
            p.set (o, "pos", o == osc1 ? 0.2f : 0.35f);
            p.set (o, "warp", o == osc1 ? 3.0f : 1.0f);
            p.set (o, "warp_amt", o == osc1 ? 0.35f : 0.22f);
            p.set (o, "unison", 2.0f);
            p.set (o, "level", o == osc1 ? 0.8f : 0.55f);
        }
        p.set (osc2, "oct", -1.0f);
        p.set (filter, "cutoff", 1200.0f);
        p.set (filter, "reso", 0.65f);
        p.set (filter, "drive", 0.4f);
        const auto saved = p.toJson();
        std::string error;
        check (sp.applyPatch (p, &error), "SNAP: the patch loads " + error);
        std::unique_ptr<ModuleEditor> ed (dynamic_cast<ModuleEditor*> (sp.createEditor()));
        ed->setSize (1060, 720);
        ed->showPerform (false);
        auto& canvas = ed->getCanvas();
        canvas.fitAll (true);
        auto sits = [&canvas] (int id, int on, bool below, bool mod)
        {
            const auto it = canvas.getSnaps().find (id);
            return it != canvas.getSnaps().end() && it->second.parent == on && it->second.below == below && it->second.mod == mod;
        };
        auto card = [&canvas] (int id)
        {
            for (auto* c : canvas.getWorld().getChildren())
                if (auto* v = dynamic_cast<BoxView*> (c); v != nullptr && v->getId() == id) return v->cardArea() + v->getPosition().toFloat();
            return juce::Rectangle<float>();
        };
        auto boxView = [&canvas] (int id) -> BoxView*
        {
            for (auto* c : canvas.getWorld().getChildren())
                if (auto* v = dynamic_cast<BoxView*> (c); v != nullptr && v->getId() == id) return v;
            return nullptr;
        };
        check (sits (vca, filter, false, false) && sits (drive, vca, false, false) && sits (verb, drive, true, false) && sits (out, verb, true, false),
               "SNAP: sound runs FILTER | AMP | DRIVE and down to REVERB and OUT");
        check (sits (fenv, filter, true, true) && sits (lfo, fenv, true, true) && sits (aenv, vca, true, true), "SNAP: modulators sit under what they move");
        check (! canvas.isSnapped (osc1) && ! canvas.isSnapped (osc2) && ! canvas.isSnapped (filter), "SNAP: two sounds into one filter stay cables");
        check (std::abs (card (vca).getX() - card (filter).getRight() - Snap::seam) < 1.1f && std::abs (card (fenv).getY() - card (filter).getBottom() - Snap::seam) < 1.1f
                   && std::abs (card (aenv).getY() - card (fenv).getY()) < 1.1f && std::abs (card (fenv).getWidth() - card (filter).getWidth()) < 0.6f,
               "SNAP: snapped cards touch, a stack is one width, the envelopes start on one line");
        bool apart = true;
        for (auto& a : p.modules)
            for (auto& b : p.modules)
                if (a.id < b.id && card (a.id).reduced (1.0f).intersects (card (b.id).reduced (1.0f))) apart = false;
        check (apart, "SNAP: no card lies on another");
        check (boxView (fenv)->getTitle() == "FILT ENV" && boxView (aenv)->getTitle() == "AMP ENV" && boxView (osc2)->getTitle() == "OSC 2" && boxView (osc1)->colour() != boxView (osc2)->colour(),
               "SNAP: boxes are named after what they do (" + boxView (fenv)->getTitle().toStdString() + ")");
        {
            // (a chord held, so the picture has its levels and the new meters are checked)
            juce::AudioBuffer<float> buffer (2, 512);
            juce::MidiBuffer midi;
            for (int note : { 36, 43, 48 }) midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
            for (int b = 0; b < 60; ++b) { sp.processBlock (buffer, midi); midi.clear(); }
        }
        check (sp.getEngine().meter (vca, Meter::left) > 0.001f && sp.getEngine().meter (out, Meter::right) > 0.001f && sp.getEngine().meter (filter, Meter::left) == 0.0f,
               "SNAP: AMP and OUT show the level that comes out");
        snapshot (*ed, folder, "33-snap-together");
        {
            // The right-click menus open inside the window: a box's, the cable's between two boxes, the "..." menu.
            auto picture = [&] (const std::function<void()>& open, const juce::String& name)
            {
                // (Looked at at once: a menu closes itself in a program that isn't in front, as under xvfb.)
                auto shown = [&] { int n = 0; for (auto* c : ed->getChildren()) n += c->isVisible() ? 1 : 0; return n; };
                const int before = shown();
                open();
                check (shown() > before, "MENUS: opens inside the window (" + name.toStdString() + ")");
                snapshot (*ed, folder, name);
                juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
                juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            };
            const auto right = juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier);
            auto& world = canvas.getWorld();
            auto on = [&] (juce::Component& c, juce::Point<float> at) { return [&c, &world, at, right] { c.mouseDown (handEvent (c, world, at, at, right)); }; };
            picture (on (*boxView (filter), card (filter).getTopLeft() + juce::Point<float> (20.0f, 12.0f)), "33a-box-menu");
            picture (on (canvas, { card (vca).getX(), card (vca).getY() + 14.0f }), "33b-cable-menu");
            picture ([&] { ed->moreMenu(); }, "33c-more-menu");
            picture ([&] { ConfirmOverlay::tell (ed.get(), "Couldn't import Neuro Wobble", "The file isn't an ilanaSynth preset."); }, "33d-report");
        }

        Patch round;
        check (Patch::fromJson (sp.getPatch().toJson(), round, error) && round.find (lfo)->snapTo == fenv && round.find (lfo)->snapBelow && round.toJson() == sp.getPatch().toJson(),
               "SNAP: saved and loaded with the patch");
        check (! ed->undo() && saved != sp.getPatch().toJson(), "SNAP: arranging a new patch is no undo step");

        // Pulled apart its cable shows; dragged back to the edge it snaps again.
        const auto cables = sp.getPatch().cables.size();
        canvas.pullApart (verb);
        check (! canvas.isSnapped (verb) && sp.getPatch().cables.size() == cables && sits (out, verb, true, false), "SNAP: pulled apart, the cable stays and OUT comes along");
        canvas.moveBox (verb, { card (drive).getX() - (float) BoxView::side + 9.0f, card (drive).getBottom() + 12.0f });
        check (sits (verb, drive, true, false) && sp.getPatch().cables.size() == cables, "SNAP: dropped near the edge it snaps back");
        ed->undo();
        check (! canvas.isSnapped (verb), "SNAP: a snap is one undo step");
        ed->redo();

        // By hand: the box and what hangs on it follow the mouse, and let go in the open they stay there.
        const auto outWas = card (out).getPosition(), verbWas = card (verb).getPosition();
        canvas.boxDragStarted (verb);
        canvas.boxDragged (verb, { verbWas.x - (float) BoxView::side + 300.0f, verbWas.y + 90.0f });
        const bool along = canvas.isDraggingBox() && std::abs (card (out).getX() - outWas.x - 300.0f) < 1.5f && std::abs (card (out).getY() - outWas.y - 90.0f) < 1.5f;
        canvas.boxDropped (verb);
        check (along && ! canvas.isDraggingBox() && ! canvas.isSnapped (verb) && std::abs (card (verb).getX() - verbWas.x - 300.0f) < 1.5f && sits (out, verb, true, false)
                   && sp.getPatch().cables.size() == cables, "SNAP: dragged away by hand, OUT comes along and the cable shows");
        ed->undo();
        check (sits (verb, drive, true, false), "SNAP: and undo puts it back");

        // An LFO dropped under a box moves its main knob; a loose effect let in at a seam.
        const int lfo2 = canvas.addBox ("lfo", { 3000.0f, 1500.0f });
        canvas.moveBox (lfo2, { card (osc2).getX() - (float) BoxView::side - 6.0f, card (osc2).getBottom() + 10.0f });
        check (sits (lfo2, osc2, true, true) && findCable (sp.getPatch(), lfo2, "param:pos", osc2) != nullptr, "SNAP: an LFO dropped under an oscillator moves its position");
        const int chorus = canvas.addBox ("fx_chorus", { 3000.0f, 2200.0f });
        canvas.moveBox (chorus, { card (drive).getX() - (float) BoxView::side + 20.0f, card (drive).getBottom() - 20.0f });
        check (sits (chorus, drive, true, false) && sits (verb, chorus, true, false), "SNAP: an effect dropped on a seam goes in between");
        canvas.addAtEnd ("fx_delay");
        int delay = 0;
        for (auto& m : sp.getPatch().modules) if (m.kind == "fx_delay") delay = m.id;
        check (delay != 0 && sits (delay, verb, true, false) && sits (out, delay, true, false), "SNAP: Add a box puts an effect before OUT");
        canvas.removeBox (chorus);
        check (sits (verb, drive, true, false), "SNAP: a removed box closes the gap");

        // Another oscillator in the same place keeps its cables.
        canvas.swapKind (osc1, "fm");
        check (sp.getPatch().find (osc1)->kind == "fm" && std::any_of (sp.getPatch().cables.begin(), sp.getPatch().cables.end(), [&] (auto& c) { return c.fromId == osc1 && c.toId == filter; })
                   && std::abs (sp.getPatch().find (osc1)->params.at ("level") - 0.8f) < 1.0e-5f, "SNAP: an oscillator changed to FM keeps its cables and level");

        // What isn't used waits behind "+ ...".
        auto* fv = boxView (filter);
        const int hidden = fv->numHidden(), shown = (int) fv->visibleParams().size();
        fv->showEverything();
        const bool all = fv->numHidden() == 0 && (int) fv->visibleParams().size() > shown;
        fv->hideUnused();
        check (hidden > 0 && all && fv->numHidden() == hidden, "SNAP: unused controls wait behind + (" + std::to_string (hidden) + "), and go back there");
        snapshot (*ed, folder, "34-snap-edited");

        // Every 25th factory preset (all of them with ILM_ALL_PRESETS=1): arranged with no card on another.
        {
            const auto list = PresetLibrary::listOf (PresetEntry::Source::factory);
            const size_t step = std::getenv ("ILM_ALL_PRESETS") != nullptr ? 1 : 25;
            std::string over;
            int tried = 0, bad = 0, joined = 0, drawn = 0;
            double slowest = 0.0;
            for (size_t i = 0; i < list.size(); i += step)
            {
                juce::StringArray report;
                const auto t0 = juce::Time::getMillisecondCounterHiRes();
                if (! ed->loadPreset (list[i], report)) { over += " (not loaded: " + list[i].name.toStdString() + ")"; continue; }
                slowest = juce::jmax (slowest, juce::Time::getMillisecondCounterHiRes() - t0);
                ++tried;
                const auto& now = sp.getPatch();
                joined += (int) canvas.getSnaps().size();
                for (auto& c : now.cables) if (! Snap::shownBySnap (canvas.getSnaps(), c)) ++drawn;
                bool clear = true;
                for (auto& a : now.modules)
                    for (auto& b : now.modules)
                        if (a.id < b.id && boxView (a.id)->isVisible() && boxView (b.id)->isVisible() && card (a.id).reduced (1.0f).intersects (card (b.id).reduced (1.0f))) clear = false;
                if (! clear && ++bad <= 5) over += " " + list[i].name.toStdString();
            }
            check (tried > 0 && bad == 0 && over.empty(), "SNAP: " + std::to_string (tried) + " factory presets open with no card on another (" + std::to_string (joined) + " boxes snapped, "
                                                              + std::to_string (drawn) + " cables drawn, slowest load " + std::to_string ((int) slowest) + " ms)" + over);
        }

        // The bar over it at every width: nothing on anything else.
        std::string crossed;
        for (int w : { 720, 820, 900, 1060, 1600 })
        {
            ed->setSize (w, 720);
            for (bool playing : { false, true })
            {
                ed->showPerform (playing);
                std::vector<juce::Component*> bar;
                for (auto* c : ed->getChildren())
                    if (c->isVisible() && c->getBottom() <= topBarHeight) bar.push_back (c);
                for (size_t i = 0; i < bar.size(); ++i)
                    for (size_t j = 0; j < i; ++j)
                        if (bar[i]->getBounds().intersects (bar[j]->getBounds())) crossed += " " + std::to_string (w) + ": " + bar[i]->getName().toStdString() + " / " + bar[j]->getName().toStdString();
                if (bar.size() < 9) crossed += " " + std::to_string (w) + ": only " + std::to_string (bar.size());
            }
        }
        check (crossed.empty(), "the top bar fits from 720 px up" + crossed);
        ed->showPerform (false);
        ed->setSize (720, 480);
        snapshot (*ed, folder, "35-smallest-window");
        sp.editorBeingDeleted (ed.get());
    }

    ilm::testHands (check);

    patchDir.deleteRecursively();
    std::printf ("\n%d checks, %d failed\n%s\n", checks, failures, failures == 0 ? "ALL MODULE UI TESTS PASSED" : "MODULE UI TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
