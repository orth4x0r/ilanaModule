#include "ProofProcessor.h"
#include "ProofEditor.h"

using namespace ilanamodule;

namespace
{
constexpr int kVoices = 8;

juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "ratio", 1 }, "FM Ratio",
                                                        juce::NormalisableRange<float> (0.25f, 8.0f, 0.01f), 2.0f));
    l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "index", 1 }, "FM Index",
                                                        juce::NormalisableRange<float> (0.0f, 20.0f, 0.01f), 3.0f));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "echo", 1 }, "MIDI Echo Out", true));
    l.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { "gen", 1 }, "MIDI Generator Out", false));
    return l;
}
} // namespace

// Background thread: interpreter build, swap, LLVM build, swap, identity check.
class ProofProcessor::Compiler : public juce::Thread
{
public:
    explicit Compiler (ProofProcessor& p) : juce::Thread ("ilanaModule compiler"), owner (p) {}

    void request (const juce::String& code)
    {
        { const juce::ScopedLock sl (lock); queued = code; hasQueued = true; }
        wake.signal();
    }

    void run() override
    {
        while (! threadShouldExit())
        {
            wake.wait (100);
            owner.collectGarbage();
            juce::String code;
            { const juce::ScopedLock sl (lock); if (! hasQueued) continue; code = queued; hasQueued = false; }
            compileAll (code.toStdString());
        }
    }

private:
    void compileAll (const std::string& code)
    {
        const int sr = owner.sampleRateInt.load();
        std::string err;
        auto interp = Engine::build (Backend::Interp, code, kVoices, sr, err);
        if (interp == nullptr)
        {
            const juce::ScopedLock sl (owner.statusLock);
            owner.status.error = juce::String (err);
            return;
        }
        {
            const juce::ScopedLock sl (owner.statusLock);
            owner.status.error = {};
            owner.status.interpMs = interp->compileMs;
            owner.status.interpTotalMs = interp->totalMs;
            owner.status.llvmMs = owner.status.llvmTotalMs = 0;
            owner.status.identityDone = false;
            owner.status.compiles++;
        }
        owner.publish (std::move (interp));
        if (threadShouldExit() || newerQueued()) return;

        auto llvm = Engine::build (Backend::Llvm, code, kVoices, sr, err);
        if (llvm == nullptr)
        {
            const juce::ScopedLock sl (owner.statusLock);
            owner.status.error = "LLVM: " + juce::String (err) + " (still playing on the interpreter)";
            return;
        }
        {
            const juce::ScopedLock sl (owner.statusLock);
            owner.status.llvmMs = llvm->compileMs;
            owner.status.llvmTotalMs = llvm->totalMs;
        }
        owner.publish (std::move (llvm));
        if (threadShouldExit() || newerQueued()) return;

        // Identity: fresh engines of both backends render the same phrase.
        std::string e2;
        auto a = Engine::build (Backend::Interp, code, kVoices, sr, e2);
        auto b = Engine::build (Backend::Llvm, code, kVoices, sr, e2);
        if (a != nullptr && b != nullptr)
        {
            const double db = differenceDb (renderPhrase (*a, sr, 2.0), renderPhrase (*b, sr, 2.0));
            const juce::ScopedLock sl (owner.statusLock);
            owner.status.identityDb = db;
            owner.status.identityDone = true;
        }
    }

    bool newerQueued() { const juce::ScopedLock sl (lock); return hasQueued; }

    ProofProcessor& owner;
    juce::CriticalSection lock;
    juce::String queued;
    bool hasQueued = false;
    juce::WaitableEvent wake;
};

ProofProcessor::ProofProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withOutput ("Main", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Out 2", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "PROOF", makeLayout())
{
    ratioParam = params.getRawParameterValue ("ratio");
    indexParam = params.getRawParameterValue ("index");
    echoParam = params.getRawParameterValue ("echo");
    genParam = params.getRawParameterValue ("gen");
    patchCode = defaultPatch();
    compiler = std::make_unique<Compiler> (*this);
    compiler->startThread (juce::Thread::Priority::low);
    compiler->request (patchCode);
}

ProofProcessor::~ProofProcessor()
{
    compiler->stopThread (5000);
    delete pending.exchange (nullptr);
    delete graveyard.exchange (nullptr);
    delete active;
}

void ProofProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const int sr = juce::roundToInt (sampleRate);
    scratch.assign (8, std::vector<float> ((size_t) juce::jmax (samplesPerBlock, 4096)));
    if (sr != sampleRateInt.exchange (sr))
        compile (getPatchCode()); // instances are initialised for one rate
}

bool ProofProcessor::isBusesLayoutSupported (const BusesLayout& layout) const
{
    if (layout.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) return false;
    if (layout.outputBuses.size() > 1)
    {
        const auto& out2 = layout.outputBuses[1];
        if (! out2.isDisabled() && out2 != juce::AudioChannelSet::stereo()) return false;
    }
    return layout.inputBuses.isEmpty();
}

bool ProofProcessor::isOut2Active() const
{
    auto* bus = getBus (false, 1);
    return bus != nullptr && bus->isEnabled();
}

void ProofProcessor::publish (std::unique_ptr<Engine> e)
{
    // Wait until the audio thread has taken the previous engine, and delete
    // what it handed back. If audio isn't running (plugin idle, no device),
    // swap directly: nobody else touches `active` then.
    for (int waited = 0; pending.load() != nullptr; ++waited)
    {
        if (compiler->threadShouldExit()) return;
        if (! audioRunning.load() && waited > 50)
        {
            delete pending.exchange (nullptr);
            break;
        }
        juce::Thread::sleep (2);
    }
    collectGarbage();
    pending.store (e.release());
}

void ProofProcessor::collectGarbage()
{
    delete graveyard.exchange (nullptr);
}

void ProofProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = juce::Time::getHighResolutionTicks();
    audioRunning.store (true);
    const int n = buffer.getNumSamples();
    buffer.clear();

    if (auto* next = pending.exchange (nullptr))
    {
        // New patch: carry the held notes over so a held chord keeps playing.
        if (active != nullptr && graveyard.load() == nullptr)
            graveyard.store (active);
        else
            delete active; // never happens in practice; keeps memory bounded
        active = next;
        for (int k = 0; k < 128; ++k) if (held[(size_t) k]) active->noteOn (k, 0.8f);
    }

    juce::MidiBuffer out;
    const bool echo = echoParam->load() > 0.5f;
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (m.isNoteOn())
        {
            held[(size_t) m.getNoteNumber()] = true;
            if (active != nullptr) active->noteOn (m.getNoteNumber(), m.getFloatVelocity());
        }
        else if (m.isNoteOff())
        {
            held[(size_t) m.getNoteNumber()] = false;
            if (active != nullptr) active->noteOff (m.getNoteNumber());
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            held.fill (false);
            if (active != nullptr) active->allNotesOff();
        }
        // Echo: the same note an octave up on channel 2, so it is plain to
        // see on the receiving track that it came through this plugin.
        if (echo && (m.isNoteOn() || m.isNoteOff()) && m.getNoteNumber() + 12 < 128)
        {
            auto e = m.isNoteOn() ? juce::MidiMessage::noteOn (2, m.getNoteNumber() + 12, m.getVelocity())
                                  : juce::MidiMessage::noteOff (2, m.getNoteNumber() + 12);
            out.addEvent (e, meta.samplePosition);
            midiOutCount.fetch_add (1);
        }
    }
    if (genParam->load() > 0.5f) generateMidiOut (out, n);
    else if (genLastNote >= 0) { out.addEvent (juce::MidiMessage::noteOff (3, genLastNote), 0); genLastNote = -1; }

    if (active != nullptr && scratch.size() >= 8) // scratch is sized in prepareToPlay
    {
        active->setShared (ratioParam->load(), indexParam->load());
        auto mainBus = getBusBuffer (buffer, false, 0);
        float* outs[2] = { mainBus.getWritePointer (0), mainBus.getWritePointer (1) };
        // The patch's two outputs: 0 = carrier -> main, 1 = modulator -> OUT 2.
        // Render into scratch-backed temporaries, then route.
        std::vector<float>& c0 = scratch[6];
        std::vector<float>& c1 = scratch[7];
        if ((int) c0.size() >= n)
        {
            std::fill (c0.begin(), c0.begin() + n, 0.0f);
            std::fill (c1.begin(), c1.begin() + n, 0.0f);
            float* tmpOut[2] = { c0.data(), c1.data() };
            active->render (tmpOut, 2, n, scratch);
            juce::FloatVectorOperations::copy (outs[0], c0.data(), n);
            juce::FloatVectorOperations::copy (outs[1], c0.data(), n);
            if (isOut2Active())
            {
                auto out2 = getBusBuffer (buffer, false, 1);
                for (int ch = 0; ch < out2.getNumChannels(); ++ch)
                    juce::FloatVectorOperations::copy (out2.getWritePointer (ch), c1.data(), n);
            }
        }
    }

    midi.swapWith (out);

    const double used = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
    const double budget = n / juce::jmax (1.0, getSampleRate());
    const float pct = (float) (100.0 * used / budget);
    cpuPercent.store (cpuPercent.load() * 0.95f + pct * 0.05f);
}

// Eighth notes from a minor pentatonic on channel 3: follows the host's
// position while it plays, its own 120 BPM clock while stopped.
void ProofProcessor::generateMidiOut (juce::MidiBuffer& out, int numSamples)
{
    static constexpr int scale[] = { 57, 60, 62, 64, 67, 69, 72, 74 };
    double bpm = 120.0, ppqStart = -1.0;
    bool playing = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) bpm = *b;
            playing = pos->getIsPlaying();
            if (playing) if (auto p = pos->getPpqPosition()) ppqStart = *p;
        }
    const double sr = juce::jmax (1.0, getSampleRate());
    const double eighthsPerSample = bpm / 60.0 * 2.0 / sr;
    double phase = playing && ppqStart >= 0 ? ppqStart * 2.0 : genPhase;
    for (int i = 0; i < numSamples; ++i)
    {
        const double next = phase + eighthsPerSample;
        if (std::floor (next) != std::floor (phase))
        {
            if (genLastNote >= 0) out.addEvent (juce::MidiMessage::noteOff (3, genLastNote), i);
            genLastNote = scale[genRandom.nextInt (8)];
            out.addEvent (juce::MidiMessage::noteOn (3, genLastNote, (juce::uint8) 100), i);
            midiOutCount.fetch_add (1);
        }
        phase = next;
    }
    genPhase = phase;
}

void ProofProcessor::compile (const juce::String& code)
{
    { const juce::ScopedLock sl (statusLock); patchCode = code; }
    compiler->request (code);
}

juce::String ProofProcessor::getPatchCode() const
{
    const juce::ScopedLock sl (statusLock);
    return patchCode;
}

ProofProcessor::Status ProofProcessor::getStatus() const
{
    const juce::ScopedLock sl (statusLock);
    return status;
}

void ProofProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = params.copyState();
    state.setProperty ("patch", getPatchCode(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void ProofProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto state = juce::ValueTree::fromXml (*xml);
        if (state.isValid())
        {
            params.replaceState (state);
            const auto code = state.getProperty ("patch").toString();
            if (code.isNotEmpty()) compile (code);
        }
    }
}

juce::AudioProcessorEditor* ProofProcessor::createEditor() { return new ProofEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ProofProcessor(); }
