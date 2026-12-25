// ilanaModule: the plugin. Holds the patch (message thread) and the engine
// that plays it; the editor edits the patch through this class.
#pragma once

#include <atomic>
#include <cstdint>

#include "Engine.h"
#include "PresetLibrary.h"
#include "McpServer.h"
#include "ParameterEchoGuard.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <tuple>

namespace ilm
{
// A host automation slot ("Knob 3" free, "K3 Filter Cutoff" once a knob has
// it): an AudioParameterFloat whose name follows its knob.
class SlotParameter final : public juce::AudioParameterFloat
{
public:
    SlotParameter (int index)
        : juce::AudioParameterFloat (juce::ParameterID ("slot" + juce::String (index + 1), 1), "Knob " + juce::String (index + 1), 0.0f, 1.0f, 0.0f),
          number (index + 1)
    {
    }
    // Message thread. "" = free. True when the name changed.
    bool setKnobName (const juce::String& knob)
    {
        const auto next = knob.isEmpty() ? "Knob " + juce::String (number) : "K" + juce::String (number) + " " + knob;
        const juce::SpinLock::ScopedLockType lock (nameLock);
        if (next == name) return false;
        name = next;
        return true;
    }
    juce::String getName (int maximumStringLength) const override
    {
        const juce::SpinLock::ScopedLockType lock (nameLock);
        return maximumStringLength > 0 ? name.substring (0, maximumStringLength) : name;
    }

private:
    const int number;
    mutable juce::SpinLock nameLock;
    juce::String name { "Knob " + juce::String (number) };
};

class ModuleProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    ModuleProcessor();
    ~ModuleProcessor() override;

    // The patch a new instance opens with: ilanaSynth's day-one sound, wired.
    static Patch defaultPatch();

    // Message thread. A structural edit (boxes, cables, PER NOTE / ONCE):
    // rebuilds the plan; returns false and keeps the old patch if it is bad.
    // The host slots (Patch::hostSlots) are the host's, not the edit's: an
    // undo or an outside edit keeps the current ones (those whose box is
    // still there, the same kind, and next's for a box that comes back);
    // takeSlots (a state, a loaded preset and its undo) takes next's.
    bool applyPatch (const Patch& next, std::string* error = nullptr, bool takeSlots = false);
    // Where next's boxes sit and what they are snapped to, for the boxes here
    // too: no rebuild, nothing to hear.
    void storeLayout (const Patch& next);
    // A knob: no rebuild.
    void setKnob (int moduleId, const std::string& paramId, float value);

    // DAW automation (Bitwig style): a canvas knob the user moves gets a host
    // slot ("Knob N"; its own, else the first free, else the least recently
    // touched) and the move goes to the host as a gesture, so the host
    // records it. Continuous knobs only. Message thread.
    void touchKnob (int moduleId, const std::string& paramId, float value);
    void endKnobGestures();
    // The slot a knob has (0-based), -1 = none.
    int slotOf (int moduleId, const std::string& paramId) const;
    SlotParameter* getSlot (int index) const { return slotParams[(size_t) index]; }
    // The host moved slot knobs (automation): already in the patch and the
    // engine; the editor redraws them. (box id, knob id, value)
    std::function<void (const std::vector<std::tuple<int, std::string, float>>&)> onHostKnobs;
    // Copies host slot moves into the patch now (the processor's timer does it; tests call it).
    void followHostSlots();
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

    // The preset bar (the editor's header). The patch's name lives in the
    // patch (and so in the host's state); which list it came from and whether
    // it was edited since live here, so they outlast the editor. A loaded
    // session knows only the name: the editor finds its entry when it needs it.
    PresetEntry loadedPreset;
    bool loadedPresetKnown = true; // false after a state load, until the editor looks it up
    bool patchEdited = false;
    // The name alone (a SAVE AS): no rebuild.
    void setPatchName (const std::string& name) { patch.name = name; }
    // The macro knobs into the patch (before it is saved), and the patch's into the knobs (a preset loaded).
    void storeMacros();
    void recallMacros();

private:
    static BusesProperties busLayout();
    void timerCallback() override { engine.collectGarbage(); followHostSlots(); }
    // The slots from patch.hostSlots: engine bindings, names, and (pushValues)
    // each slot's value from its knob.
    void syncSlots (bool pushValues);
    int assignSlot (int moduleId, const std::string& paramId, const ParamDef& def);
    struct SlotState
    {
        int box = 0;
        std::string knob;
        const ParamDef* def = nullptr;
        std::uint64_t touched = 0;
        float lastKnown = 0.0f; // the value the slot had when we last set or followed it
        bool gesture = false;
    };
    std::array<SlotState, Patch::numHostSlots> slotState;
    std::uint64_t touchClock = 0;
    std::array<float, Patch::numHostSlots> slotSent; // audio thread: the last value given to the engine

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
    std::array<SlotParameter*, Patch::numHostSlots> slotParams {};
    ParameterEchoGuard echoGuard; // (after the parameters it listens to, which the base class owns: it goes first)
    std::unique_ptr<McpServer> mcp;
};
} // namespace ilm
