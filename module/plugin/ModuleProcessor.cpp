#include "ModuleProcessor.h"
#include "Tables.h"
#include "compiler/Jit.h"
#include "ModuleEditor.h"

#include <algorithm>
#include <limits>

namespace ilm
{
juce::AudioProcessor::BusesProperties ModuleProcessor::busLayout()
{
    // The Audio In box's input: off until the host turns it on (an
    // instrument; Live feeds it through its sidechain).
    auto buses = BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), false)
                                  .withOutput ("Output", juce::AudioChannelSet::stereo(), true);
    // OUT 2-8: off until the host turns them on; an Out box set to one that
    // is off plays in the main out.
    for (int b = 2; b <= ModuleProcessor::numOutBuses; ++b)
        buses = buses.withOutput ("Out " + juce::String (b), juce::AudioChannelSet::stereo(), false);
    return buses;
}

ModuleProcessor::ModuleProcessor()
    : juce::AudioProcessor (busLayout())
{
    events.reserve (1024);
    midiOut.resize (1024);
    for (int m = 0; m < Patch::numMacros; ++m)
    {
        auto* p = new juce::AudioParameterFloat (juce::ParameterID ("macro" + juce::String (m + 1), 1),
                                                 "Macro " + juce::String (m + 1), 0.0f, 1.0f, 0.0f);
        macroParams[(size_t) m] = p;
        addParameter (p);
    }
    static_assert (Patch::numHostSlots <= Engine::maxSlots);
    for (int k = 0; k < Patch::numHostSlots; ++k)
    {
        auto* p = new SlotParameter (k);
        slotParams[(size_t) k] = p;
        addParameter (p);
    }
    slotSent.fill (-1.0f);
    // Live's late echo of the editor's own edits stays off the macros and slots (ParameterEchoGuard.h).
    echoGuard.attach (getParameters());
    engine.prepare (48000.0, 512);
    inputCopy.setSize (2, 512); // (a block before prepareToPlay runs in whole pieces, not one sample at a time)
    // Split blocks' native code is cached here, so a patch opens on it (step 2).
    {
        const auto jitDir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ilanaModule").getChildFile ("jit-cache");
        jitDir.createDirectory();
        jit::setCacheDirectory (jitDir.getFullPathName().toStdString());
        // Faust's libraries for CODE boxes (import("stdfaust.lib")): tools/build-module.ps1
        // -Install copies them here; ILANA_FAUST_LIB points elsewhere.
        auto lib = juce::File (juce::SystemStats::getEnvironmentVariable ("ILANA_FAUST_LIB", {}));
        if (! lib.isDirectory()) lib = jitDir.getParentDirectory().getChildFile ("faustlibraries");
        if (lib.getChildFile ("stdfaust.lib").existsAsFile()) jit::setLibraryDirectory (lib.getFullPathName().toStdString());
    }
    applyPatch (defaultPatch());
    McpServer::Host h;
    h.patch = [this] { return patch; };
    h.apply = [this] (const Patch& next, const std::string& what, std::string& error)
    {
        if (applyFromOutside) return applyFromOutside (next, what, error); // the editor: undo + redraw
        return applyPatch (next, &error);
    };
    h.status = [this] (int id) { return engine.boxStatus (id); };
    h.sampleRate = [this] { return getSampleRate() > 0.0 ? getSampleRate() : 48000.0; };
    mcp = std::make_unique<McpServer> (std::move (h));
    startTimerHz (30); // (also how often automation moves the canvas knobs)
}

ModuleProcessor::~ModuleProcessor()
{
    endKnobGestures();
    mcp->stop();
    stopTimer();
}

Patch ModuleProcessor::defaultPatch()
{
    Patch p;
    p.name = "Init";
    // (A box is its card plus room either side for port names: 356 px wide,
    // 424 for a 4 column card. Gaps leave both boxes' port names whole.)
    const int notes = p.add ("notes_in", 0, 300);
    const int osc = p.add ("wavetable", 400, 80);
    const int env = p.add ("env", 400, 900);
    const int filter = p.add ("filter", 880, 80);
    const int lfo = p.add ("lfo", 880, 640);
    const int vca = p.add ("vca", 1280, 140);
    const int out = p.add ("out", 1680, 200);
    p.connect (notes, "notes", osc, "notes");
    p.connect (notes, "notes", env, "notes");
    p.connect (osc, "out", filter, "in");
    p.connect (filter, "out", vca, "in");
    p.connect (vca, "out", out, "in");
    p.set (vca, "gain", 0.0f);
    p.connect (env, "out", vca, "param:gain", 1.0f);
    p.connect (lfo, "out", filter, "param:cutoff", 0.12f);
    p.set (osc, "table", 1.0f);
    p.set (lfo, "rate", 0.3f);
    return p;
}

bool ModuleProcessor::applyPatch (const Patch& next, std::string* error, bool takeSlots)
{
    Patch copy = next;
    if (! takeSlots)
    {
        // The host's automation stays on its knobs through undo and edits.
        copy.hostSlots.clear();
        for (auto& h : patch.hostSlots)
        {
            const auto* was = patch.find (h.box);
            const auto* now = next.find (h.box);
            if (was != nullptr && now != nullptr && was->kind == now->kind) copy.hostSlots.push_back (h);
        }
        // (A box that comes back, its removal undone, gets its slots back where they are free.)
        for (auto& h : next.hostSlots)
            if (patch.find (h.box) == nullptr
                && std::none_of (copy.hostSlots.begin(), copy.hostSlots.end(), [&h] (const HostSlot& o) { return o.slot == h.slot; }))
                copy.hostSlots.push_back (h);
    }
    if (! engine.setPatch (copy, error)) return false;
    patch = std::move (copy);
    keepRawState = false;
    syncSlots (true);
    return true;
}

void ModuleProcessor::syncSlots (bool pushValues)
{
    // (Entries that point at nothing a slot can move are dropped.)
    std::vector<bool> taken ((size_t) Patch::numHostSlots, false);
    patch.hostSlots.erase (std::remove_if (patch.hostSlots.begin(), patch.hostSlots.end(), [&] (const HostSlot& h)
    {
        if (h.slot < 0 || h.slot >= Patch::numHostSlots || taken[(size_t) h.slot]) return true;
        const auto* m = patch.find (h.box);
        const auto* kind = m != nullptr ? findKind (m->kind) : nullptr;
        const int p = kind != nullptr ? kind->paramIndex (h.knob) : -1;
        if (p < 0 || kind->params[(size_t) p].kind != ParamKind::Continuous) return true;
        taken[(size_t) h.slot] = true;
        return false;
    }), patch.hostSlots.end());

    bool renamed = false;
    for (int s = 0; s < Patch::numHostSlots; ++s)
    {
        auto& st = slotState[(size_t) s];
        auto* param = slotParams[(size_t) s];
        const auto entry = std::find_if (patch.hostSlots.begin(), patch.hostSlots.end(), [s] (const HostSlot& h) { return h.slot == s; });
        if (entry == patch.hostSlots.end() || st.box != entry->box || st.knob != entry->knob)
        {
            // A new knob (or none): an open gesture belonged to the old one.
            if (st.gesture) param->endChangeGesture();
            st.gesture = false;
        }
        if (entry == patch.hostSlots.end())
        {
            if (st.box != 0) engine.bindSlot (s, 0, {}, nullptr);
            st.box = 0;
            st.knob.clear();
            st.def = nullptr;
            renamed |= param->setKnobName ({});
            continue;
        }
        const auto* m = patch.find (entry->box);
        const auto* kind = findKind (m->kind);
        const auto& def = kind->params[(size_t) kind->paramIndex (entry->knob)];
        st.box = entry->box;
        st.knob = entry->knob;
        st.def = &def;
        engine.bindSlot (s, st.box, st.knob, st.def);
        renamed |= param->setKnobName (juce::String (m->label.empty() ? kind->name : m->label) + " " + juce::String (def.name));
        if (pushValues && ! st.gesture)
        {
            const auto it = m->params.find (st.knob);
            const float n = def.normalise (it != m->params.end() ? it->second : def.def);
            if (std::abs (param->get() - n) > 1.0e-6f) param->setValueNotifyingHost (n);
            st.lastKnown = param->get();
        }
    }
    if (renamed) updateHostDisplay (ChangeDetails().withParameterInfoChanged (true));
}

int ModuleProcessor::slotOf (int moduleId, const std::string& paramId) const
{
    for (int s = 0; s < Patch::numHostSlots; ++s)
        if (slotState[(size_t) s].box == moduleId && slotState[(size_t) s].knob == paramId) return s;
    return -1;
}

int ModuleProcessor::assignSlot (int moduleId, const std::string& paramId, const ParamDef&)
{
    if (const int s = slotOf (moduleId, paramId); s >= 0) return s;
    int pick = -1;
    for (int s = 0; s < Patch::numHostSlots && pick < 0; ++s)
        if (slotState[(size_t) s].box == 0) pick = s;
    if (pick < 0) // all taken: the least recently touched (not one under the hand)
    {
        auto oldest = std::numeric_limits<std::uint64_t>::max();
        for (int s = 0; s < Patch::numHostSlots; ++s)
            if (! slotState[(size_t) s].gesture && slotState[(size_t) s].touched < oldest) { oldest = slotState[(size_t) s].touched; pick = s; }
    }
    if (pick < 0) return -1;
    patch.hostSlots.erase (std::remove_if (patch.hostSlots.begin(), patch.hostSlots.end(), [pick] (const HostSlot& h) { return h.slot == pick; }),
                           patch.hostSlots.end());
    patch.hostSlots.push_back ({ pick, moduleId, paramId });
    keepRawState = false;
    syncSlots (false);
    return slotOf (moduleId, paramId);
}

void ModuleProcessor::touchKnob (int moduleId, const std::string& paramId, float value)
{
    const auto* m = patch.find (moduleId);
    const auto* kind = m != nullptr ? findKind (m->kind) : nullptr;
    const int p = kind != nullptr ? kind->paramIndex (paramId) : -1;
    // (Menus and switches stay off the slots: a choice may load tables, which
    // only the message thread does.)
    if (p < 0 || kind->params[(size_t) p].kind != ParamKind::Continuous) return;
    const auto& def = kind->params[(size_t) p];
    const int s = assignSlot (moduleId, paramId, def);
    if (s < 0) return;
    auto& st = slotState[(size_t) s];
    auto* param = slotParams[(size_t) s];
    st.touched = ++touchClock;
    if (! st.gesture)
    {
        param->beginChangeGesture();
        st.gesture = true;
    }
    HandEdit::set (*param, def.normalise (value)); // (marked: the echo guard keeps Live's late echo off it)
    st.lastKnown = param->get();
}

void ModuleProcessor::endKnobGestures()
{
    for (int s = 0; s < Patch::numHostSlots; ++s)
        if (auto& st = slotState[(size_t) s]; st.gesture)
        {
            st.gesture = false;
            slotParams[(size_t) s]->endChangeGesture();
        }
}

void ModuleProcessor::followHostSlots()
{
    std::vector<std::tuple<int, std::string, float>> moved;
    for (int s = 0; s < Patch::numHostSlots; ++s)
    {
        auto& st = slotState[(size_t) s];
        if (st.box == 0 || st.def == nullptr || st.gesture) continue; // (under the hand: the knob leads)
        const float v = slotParams[(size_t) s]->get();
        if (std::abs (v - st.lastKnown) <= 1.0e-6f) continue;
        st.lastKnown = v;
        const float value = st.def->denormalise (v);
        if (patch.find (st.box) == nullptr) continue;
        // Into the patch without an undo step (automation is the host's);
        // the engine has it already from the audio thread, this warms it.
        patch.set (st.box, st.knob, value);
        engine.setParam (st.box, st.knob, value);
        moved.emplace_back (st.box, st.knob, value);
    }
    if (! moved.empty() && onHostKnobs) onHostKnobs (moved);
}

void ModuleProcessor::storeLayout (const Patch& next)
{
    for (auto& m : patch.modules)
        if (const auto* n = next.find (m.id)) { m.x = n->x; m.y = n->y; m.snapTo = n->snapTo; m.snapBelow = n->snapBelow; }
    for (auto& g : patch.groups)
        for (auto& n : next.groups)
            if (n.id == g.id) { g.x = n.x; g.y = n.y; }
    if (next.cables.size() == patch.cables.size())
        for (size_t i = 0; i < patch.cables.size(); ++i) patch.cables[i].via = next.cables[i].via;
}

void ModuleProcessor::setKnob (int moduleId, const std::string& paramId, float value)
{
    patch.set (moduleId, paramId, value);
    keepRawState = false;
    engine.setParam (moduleId, paramId, value);
}

void ModuleProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
    // (A host block longer than this runs in pieces: processBlock.)
    inputCopy.setSize (2, juce::jmax (1, samplesPerBlock), false, true, false);
    held[0] = 0; held[1] = 0;
}

bool ModuleProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;
    const auto input = layouts.getMainInputChannelSet();
    if (input != juce::AudioChannelSet::disabled() && input != juce::AudioChannelSet::mono() && input != juce::AudioChannelSet::stereo())
        return false;
    for (int b = 1; b < layouts.outputBuses.size(); ++b)
        if (! layouts.outputBuses[b].isDisabled() && layouts.outputBuses[b] != juce::AudioChannelSet::stereo()) return false;
    return true;
}

void ModuleProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    // An offline bounce waits for split blocks' native code, so nothing is
    // rendered on the interpreter (the plan's rule).
    if (isNonRealtime()) jit::waitIdle (30000);
    // ... and builds spectral copies and split blocks' tables as it asks for them.
    Tables::setSpectralSynchronous (isNonRealtime());
    // The clock: the host's tempo and beat (its own runs on when stopped).
    double bpm = 120.0, beat = 0.0;
    bool playing = false;
    if (auto* head = getPlayHead())
        if (const auto pos = head->getPosition())
        {
            if (const auto b = pos->getBpm()) bpm = *b;
            if (const auto q = pos->getPpqPosition()) beat = *q;
            playing = pos->getIsPlaying() && pos->getPpqPosition().hasValue(); // no PPQ: the engine's own clock runs
        }
    events.clear();
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        MidiEvent e;
        e.sample = juce::jlimit (0, buffer.getNumSamples(), meta.samplePosition);
        e.channel = m.getChannel();
        if (m.isNoteOn())
        {
            e.type = MidiEvent::NoteOn; e.note = m.getNoteNumber(); e.value = m.getFloatVelocity();
            held[e.note >> 6].fetch_or (std::uint64_t (1) << (e.note & 63), std::memory_order_relaxed);
            noteOns.fetch_add (1, std::memory_order_relaxed);
        }
        else if (m.isNoteOff())
        {
            e.type = MidiEvent::NoteOff; e.note = m.getNoteNumber();
            held[e.note >> 6].fetch_and (~(std::uint64_t (1) << (e.note & 63)), std::memory_order_relaxed);
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff()) { e.type = MidiEvent::AllOff; held[0] = 0; held[1] = 0; }
        else if (m.isPitchWheel()) { e.type = MidiEvent::Bend; e.value = (float) (m.getPitchWheelValue() - 8192) / 8192.0f; }
        else if (m.isController()) { e.type = MidiEvent::Controller; e.note = m.getControllerNumber(); e.value = (float) m.getControllerValue() / 127.0f; }
        else if (m.isChannelPressure()) { e.type = MidiEvent::Pressure; e.note = -1; e.value = (float) m.getChannelPressureValue() / 127.0f; }
        else if (m.isAftertouch()) { e.type = MidiEvent::Pressure; e.note = m.getNoteNumber(); e.value = (float) m.getAfterTouchValue() / 127.0f; }
        else continue;
        if (events.size() < events.capacity()) events.push_back (e);
    }
    if (buffer.getNumChannels() < 2) { buffer.clear(); midi.clear(); return; }

    for (int m = 0; m < Patch::numMacros; ++m)
        engine.setMacro (m, macroParams[(size_t) m]->get());
    // Host slots: a value that moved goes to its knob (automation; our own
    // edits arrive here too and land where the knob already is).
    for (int s = 0; s < Patch::numHostSlots; ++s)
        if (const float v = slotParams[(size_t) s]->get(); v != slotSent[(size_t) s])
        {
            slotSent[(size_t) s] = v;
            engine.setSlotValue (s, v);
        }

    // Every pair the engine can write: a bus the host turned off is the main out.
    float* chans[2 * numOutBuses];
    auto main = getBusBuffer (buffer, false, 0);
    for (int b = 0; b < numOutBuses; ++b)
    {
        const auto* bus = getBus (false, b);
        if (b > 0 && bus != nullptr && bus->isEnabled() && bus->getNumberOfChannels() == 2)
        {
            auto part = getBusBuffer (buffer, false, b);
            chans[2 * b] = part.getWritePointer (0);
            chans[2 * b + 1] = part.getWritePointer (1);
        }
        else
        {
            chans[2 * b] = main.getWritePointer (0);
            chans[2 * b + 1] = main.getWritePointer (1);
        }
    }
    // The input shares the buffer the engine clears: copy it out first. A host
    // block longer than inputCopy runs in pieces of that length.
    const auto* in = getBus (true, 0);
    const bool haveInput = in != nullptr && in->isEnabled() && in->getNumberOfChannels() > 0;
    const int total = buffer.getNumSamples();
    const int piece = haveInput ? juce::jmax (1, inputCopy.getNumSamples()) : juce::jmax (1, total);
    int sent = 0, firstEvent = 0, pos = 0;
    float* part[2 * numOutBuses];
    do
    {
        const int len = juce::jmin (piece, total - pos);
        const bool last = pos + len >= total;
        int count = 0; // this piece's events, their offsets made its own (events at its end start the next)
        while (firstEvent + count < (int) events.size() && (last || events[(size_t) (firstEvent + count)].sample < pos + len))
            events[(size_t) (firstEvent + count++)].sample -= pos;
        for (int c = 0; c < 2 * numOutBuses; ++c) part[c] = chans[c] + pos;
        if (haveInput)
        {
            auto inBuf = getBusBuffer (buffer, true, 0);
            for (int c = 0; c < 2; ++c)
                inputCopy.copyFrom (c, 0, inBuf, juce::jmin (c, inBuf.getNumChannels() - 1), pos, len);
            engine.setInput (inputCopy.getReadPointer (0), inputCopy.getReadPointer (1));
        }
        engine.setTransport (bpm, beat + (double) pos * bpm / (60.0 * juce::jmax (1.0, getSampleRate())), playing);
        int got = 0;
        engine.process (part, len, events.data() + firstEvent, count, 2 * numOutBuses,
                        midiOut.data() + sent, &got, (int) midiOut.size() - sent);
        for (int k = 0; k < got; ++k) midiOut[(size_t) (sent + k)].sample += pos;
        sent += got;
        firstEvent += count;
        pos += len;
    } while (pos < total);

    midi.clear();
    for (int k = 0; k < sent; ++k)
    {
        const auto& e = midiOut[(size_t) k];
        const int at = juce::jlimit (0, juce::jmax (0, buffer.getNumSamples() - 1), e.sample);
        if (e.type == MidiEvent::NoteOn)
            midi.addEvent (juce::MidiMessage::noteOn (e.channel, e.note, juce::jlimit (0.0f, 1.0f, e.value)), at);
        else if (e.type == MidiEvent::NoteOff)
            midi.addEvent (juce::MidiMessage::noteOff (e.channel, e.note), at);
    }
}

juce::AudioProcessorEditor* ModuleProcessor::createEditor() { return new ModuleEditor (*this); }

void ModuleProcessor::storeMacros()
{
    for (int m = 0; m < Patch::numMacros; ++m)
        patch.macros[(size_t) m] = macroParams[(size_t) m]->get();
}

void ModuleProcessor::recallMacros()
{
    for (int m = 0; m < Patch::numMacros; ++m)
        macroParams[(size_t) m]->setValueNotifyingHost (patch.macros[(size_t) m]);
}

void ModuleProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (keepRawState) { destData.replaceAll (rawState.data(), rawState.size()); return; }
    storeMacros();
    const auto json = patch.toJson();
    destData.replaceAll (json.data(), json.size());
}

void ModuleProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    Patch loaded;
    std::string error;
    if (data == nullptr || sizeInBytes <= 0) return;
    const std::string raw ((const char*) data, (size_t) sizeInBytes);
    if (! Patch::fromJson (raw, loaded, error) || ! applyPatch (loaded, &error, true))
    {
        // Keep the session's own bytes: the next save writes them back, not the default patch.
        rawState = raw;
        keepRawState = true;
        juce::Logger::writeToLog ("ilanaModule: the saved state did not load (" + juce::String (error) + "); keeping it as it is");
        return;
    }
    recallMacros();
    loadedPreset = {};
    loadedPresetKnown = false;
    patchEdited = false;
    if (onPatchReplaced) onPatchReplaced();
}
} // namespace ilm

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ilm::ModuleProcessor(); }
