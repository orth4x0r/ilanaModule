// ilanaModule: the plugin. Holds the patch (message thread) and the engine
// that plays it; the editor edits the patch through this class.
#pragma once

#include <atomic>
#include <cstdint>

#include "Engine.h"
#include "McpServer.h"
#include "ParameterEchoGuard.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>

namespace ilm
{
class ModuleProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    ModuleProcessor();
    ~ModuleProcessor() override;

    // The patch a new instance opens with: ilanaSynth's day-one sound, wired.
    static Patch defaultPatch();

    // Message thread. A structural edit (boxes, cables, PER NOTE / ONCE):
    // rebuilds the plan; returns false and keeps the old patch if it is bad.
    bool applyPatch (const Patch& next, std::string* error = nullptr);
    // A knob: no rebuild.
    void setKnob (int moduleId, const std::string& paramId, float value);
    const Patch& getPatch() const { return patch; }
    std::function<void()> onPatchReplaced; // the editor's hook (state loaded)

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "ilanaModule"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; } // (reverb, delay and feedback boxes ring on; as ilanaSynth)
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    Engine& getEngine() { return engine; }
    // Note activity for the canvas (F4): keys held now (by pitch) and a count of note-ons.
    bool keyHeld (int note) const { return note >= 0 && note < 128 && ((held[note >> 6].load (std::memory_order_relaxed) >> (note & 63)) & 1u) != 0; }
    int noteOnCount() const { return noteOns.load (std::memory_order_relaxed); }
    // The MCP server (off until the header's MCP button): Claude builds patches live.
    McpServer& getMcp() { return *mcp; }
    // An edit from outside the canvas (MCP): applied, one undo step, the canvas redrawn.
    std::function<bool (const Patch&, const std::string&, std::string&)> applyFromOutside;
    // The 16 macro knobs (host parameters "Macro 1" ... "Macro 16").
    juce::AudioParameterFloat* getMacro (int index) const { return macroParams[(size_t) index]; }
    static constexpr int numOutBuses = 8; // main + OUT 2-8

private:
    static BusesProperties busLayout();
    void timerCallback() override { engine.collectGarbage(); }

    Engine engine;
    std::atomic<std::uint64_t> held[2] {};
    std::atomic<int> noteOns { 0 };
    Patch patch;
    std::string rawState;      // a saved state that failed to load: kept and saved back until a real edit
    bool keepRawState = false;
    std::vector<MidiEvent> events;
    std::vector<MidiEvent> midiOut;
    juce::AudioBuffer<float> inputCopy; // the Audio In box's input, out of the buffer the engine clears
    std::array<juce::AudioParameterFloat*, Patch::numMacros> macroParams {};
    ParameterEchoGuard echoGuard; // (after the parameters it listens to, which the base class owns: it goes first)
    std::unique_ptr<McpServer> mcp;
};
} // namespace ilm
