#include "ModuleProcessor.h"
#include "ModuleEditor.h"

namespace ilm
{
ModuleProcessor::ModuleProcessor()
    : juce::AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    events.reserve (1024);
    engine.prepare (48000.0, 512);
    applyPatch (defaultPatch());
    startTimerHz (10);
}

ModuleProcessor::~ModuleProcessor() { stopTimer(); }

Patch ModuleProcessor::defaultPatch()
{
    Patch p;
    p.name = "Init";
    // (A box is its card plus room either side for port names: 356 px wide.)
    const int notes = p.add ("notes_in", 0, 300);
    const int osc = p.add ("wavetable", 360, 80);
    const int env = p.add ("env", 360, 640);
    const int filter = p.add ("filter", 720, 80);
    const int lfo = p.add ("lfo", 720, 640);
    const int vca = p.add ("vca", 1080, 140);
    const int out = p.add ("out", 1440, 200);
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
    return true;
}

void ModuleProcessor::setKnob (int moduleId, const std::string& paramId, float value)
{
    patch.set (moduleId, paramId, value);
    engine.setParam (moduleId, paramId, value);
}

void ModuleProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
}

bool ModuleProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void ModuleProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    events.clear();
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        MidiEvent e;
        e.sample = juce::jlimit (0, buffer.getNumSamples(), meta.samplePosition);
        e.channel = m.getChannel();
        if (m.isNoteOn()) { e.type = MidiEvent::NoteOn; e.note = m.getNoteNumber(); e.value = m.getFloatVelocity(); }
        else if (m.isNoteOff()) { e.type = MidiEvent::NoteOff; e.note = m.getNoteNumber(); }
        else if (m.isAllNotesOff() || m.isAllSoundOff()) e.type = MidiEvent::AllOff;
        else if (m.isPitchWheel()) { e.type = MidiEvent::Bend; e.value = (float) (m.getPitchWheelValue() - 8192) / 8192.0f; }
        else continue;
        if (events.size() < events.capacity()) events.push_back (e);
    }
    if (buffer.getNumChannels() < 2) { buffer.clear(); return; }
    float* chans[2] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    engine.process (chans, buffer.getNumSamples(), events.data(), (int) events.size());
    for (int c = 2; c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, buffer.getNumSamples());
}

juce::AudioProcessorEditor* ModuleProcessor::createEditor() { return new ModuleEditor (*this); }

void ModuleProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto json = patch.toJson();
    destData.replaceAll (json.data(), json.size());
}

void ModuleProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    Patch loaded;
    std::string error;
    if (! Patch::fromJson (std::string ((const char*) data, (size_t) sizeInBytes), loaded, error)) return;
    if (applyPatch (loaded) && onPatchReplaced) onPatchReplaced();
}
} // namespace ilm

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ilm::ModuleProcessor(); }
