// ilanaModule step 0 proof plugin: a bare instrument that compiles a Faust
// patch while it runs (interpreter first, LLVM JIT moments later), sends MIDI
// out and has a second stereo output. It answers the three step 0 questions
// on ilana's PC in Live: does runtime compiling work inside Live, does Live
// take MIDI from a VST3 instrument ("MIDI From" on another track), and does
// multi-out show up. Not a product; ilanaModule proper starts at step 1.
#pragma once

#include "FaustEngine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

class ProofProcessor : public juce::AudioProcessor
{
public:
    ProofProcessor();
    ~ProofProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "ilanaModule Proof"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 2.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Message thread: queue a compile of `code` (replaces any queued one).
    void compile (const juce::String& code);
    juce::String getPatchCode() const;

    struct Status
    {
        juce::String backend = "none";   // what is playing now
        juce::String error;
        double interpMs = 0, llvmMs = 0;  // factory compile times of the last patch
        double interpTotalMs = 0, llvmTotalMs = 0;
        double identityDb = 0; bool identityDone = false;
        int compiles = 0;
    };
    Status getStatus() const;
    float getCpuPercent() const { return cpuPercent.load(); }
    int getMidiOutCount() const { return midiOutCount.load(); }
    bool isOut2Active() const;

    juce::AudioProcessorValueTreeState params;

private:
    class Compiler;
    friend class Compiler;
    void publish (std::unique_ptr<ilanamodule::Engine> e); // compiler thread; waits for the audio thread
    void collectGarbage();                                  // compiler thread
    void generateMidiOut (juce::MidiBuffer& midi, int numSamples);

    std::unique_ptr<Compiler> compiler;
    std::atomic<ilanamodule::Engine*> pending { nullptr };   // compiler -> audio
    std::atomic<ilanamodule::Engine*> graveyard { nullptr }; // audio -> compiler (deleted there)
    ilanamodule::Engine* active = nullptr;                   // audio thread only
    std::atomic<bool> audioRunning { false };

    std::array<bool, 128> held {};                           // audio thread: notes down now
    std::vector<std::vector<float>> scratch;
    std::atomic<int> sampleRateInt { 48000 };

    juce::String patchCode;
    mutable juce::CriticalSection statusLock;
    Status status;

    std::atomic<float> cpuPercent { 0.0f };
    std::atomic<int> midiOutCount { 0 };
    juce::Random genRandom { 1234 };
    double genPhase = 0.0;      // internal clock when the host is stopped, in eighths
    int genLastNote = -1;
    double lastPpq = -1.0;

    std::atomic<float>* ratioParam = nullptr;
    std::atomic<float>* indexParam = nullptr;
    std::atomic<float>* echoParam = nullptr;
    std::atomic<float>* genParam = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProofProcessor)
};
