#include "ModuleProcessor.h"
#include "Tables.h"
#include "compiler/Jit.h"
#include "ModuleEditor.h"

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
    // Live's late echo of the editor's own edits stays off the macros (ParameterEchoGuard.h).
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
    startTimerHz (10);
}

ModuleProcessor::~ModuleProcessor()
{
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

bool ModuleProcessor::applyPatch (const Patch& next, std::string* error)
{
    if (! engine.setPatch (next, error)) return false;
    patch = next;
    keepRawState = false;
    return true;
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

void ModuleProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (keepRawState) { destData.replaceAll (rawState.data(), rawState.size()); return; }
    for (int m = 0; m < Patch::numMacros; ++m)
        patch.macros[(size_t) m] = macroParams[(size_t) m]->get();
    const auto json = patch.toJson();
    destData.replaceAll (json.data(), json.size());
}

void ModuleProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    Patch loaded;
    std::string error;
    if (data == nullptr || sizeInBytes <= 0) return;
    const std::string raw ((const char*) data, (size_t) sizeInBytes);
    if (! Patch::fromJson (raw, loaded, error) || ! applyPatch (loaded, &error))
    {
        // Keep the session's own bytes: the next save writes them back, not the default patch.
        rawState = raw;
        keepRawState = true;
        juce::Logger::writeToLog ("ilanaModule: the saved state did not load (" + juce::String (error) + "); keeping it as it is");
        return;
    }
    for (int m = 0; m < Patch::numMacros; ++m)
        macroParams[(size_t) m]->setValueNotifyingHost (loaded.macros[(size_t) m]);
    if (onPatchReplaced) onPatchReplaced();
}
} // namespace ilm

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ilm::ModuleProcessor(); }
