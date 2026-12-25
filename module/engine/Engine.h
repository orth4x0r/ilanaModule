// ilanaModule: the runtime. Turns a Patch into a plan (message thread) and
// plays it (audio thread).
//
// PER NOTE / ONCE (the plan's core rules):
//  - A PER NOTE box runs once per sounding voice of its voice group.
//  - Per-note audio into a ONCE box is summed there; per-note modulation into
//    a ONCE knob is reduced by the cable's menu (Newest / Loudest / Average).
//  - A ONCE signal into a PER NOTE box: every voice gets the same full copy.
//  - Each Notes In box is a voice group. A PER NOTE box belongs to the group of
//    the note cable that drives it, else of its per-note inputs, else the first.
//    Per-note signals crossing into another group are reduced like into ONCE.
//  - A cable that closes a loop reads the previous step (at most 64 samples),
//    through a limiter (the loop guard).
//
// Editing while notes play: boxes that survive an edit keep their DSP state
// (matched by id, kind and PER NOTE / ONCE); a new cable fades in and a removed
// one fades out over 256 samples; knob edits don't rebuild anything.
#pragma once

#include "Module.h"
#include "Patch.h"

#include <array>
#include <map>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace ilm
{
struct SplitKindCache;

struct MidiEvent
{
    int sample = 0;          // offset in the block
    enum Type { NoteOn, NoteOff, AllOff, Bend, Controller, Pressure } type = NoteOn;
    int channel = 1, note = 60; // Controller: note = the CC number; Pressure: note = the key (poly), -1 = channel
    float value = 0.0f;      // velocity 0..1, bend -1..1, controller / pressure 0..1
};

struct EngineStats
{
    int activeVoices = 0;
    int boxes = 0;
    int plansBuilt = 0;
};

class Engine
{
public:
    Engine();
    ~Engine();

    // Message thread.
    void prepare (double sampleRate, int maxBlockSize);
    // Builds a plan for the patch and hands it to the audio thread. Safe while
    // audio runs. Returns false (and keeps the old plan) on a bad patch.
    bool setPatch (const Patch& patch, std::string* error = nullptr);
    // A knob edit: no rebuild, the audio thread picks it up next step.
    void setParam (int moduleId, const std::string& paramId, float value);
    // Host automation slots (the plugin's "Knob N" parameters). Message
    // thread: slot s moves box moduleId's knob paramId (moduleId 0 = none);
    // def turns the slot's 0..1 into the knob's value (a catalog def: it
    // lives as long as the program). Bind again after every setPatch.
    static constexpr int maxSlots = 64;
    void bindSlot (int slot, int moduleId, const std::string& paramId, const ParamDef* def);
    // Audio thread, before process: the host moved slot s (0..1); its knob
    // takes the value at the next process, through the knob's smoothing.
    void setSlotValue (int slot, float normalised);
    // Message thread (tests): the value a box's knob is heading for.
    float paramTarget (int moduleId, const std::string& paramId) const;
    // Frees what the audio thread retired (call from a timer / after setPatch).
    void collectGarbage();

    // Audio thread. out has numChannels channels (2 = the main out; 4..16 add
    // OUT 2-8, a stereo pair each; an Out box set to a pair that isn't there
    // plays in the main out). MIDI OUT boxes write into midiOut (up to
    // maxMidiOut events, sample offsets in this block); numMidiOut says how many.
    void process (float* const* out, int numSamples, const MidiEvent* events, int numEvents,
                  int numChannels = 2, MidiEvent* midiOut = nullptr, int* numMidiOut = nullptr, int maxMidiOut = 0);
    // Audio thread, before process: the plugin's audio input for this block
    // (numSamples long; nullptr = none), for the Audio In box.
    void setInput (const float* left, const float* right) { hostInput[0] = left; hostInput[1] = right; }
    // Audio thread, before process: the host's clock for this block.
    void setTransport (double bpm, double beat, bool playing);
    // Any thread: macro 0..15, 0..1.
    void setMacro (int index, float value);
    float getMacro (int index) const;

    EngineStats stats() const;
    // Message thread: a box's live reading for its picture (Meter:: in
    // Module.h), from its newest voice when PER NOTE. 0 when there is none.
    float meter (int moduleId, int index) const;
    // Message thread: a split block's state for its group's title ("INTERP",
    // "NATIVE", "ERROR: ..."), "" when the group isn't a block. groupId < 0 =
    // a lone part (-its box id).
    std::string blockStatus (int groupId) const;
    // The status of the block a box runs in (a compiled-only part, a CODE box).
    std::string boxStatus (int moduleId) const;
    // Tests: the Faust program of the block a box belongs to ("" = none).
    std::string blockCode (int moduleId) const;

    struct Plan;            // opaque
    struct Shared;          // per box state that outlives plans
    struct CableState;      // per cable fade, outlives plans
private:
    const float* hostInput[2] { nullptr, nullptr };
    int stepOffset = 0;
    void runStep (Plan& plan, int n, float* const* out, int offset);
    void placeScenes (Plan& plan);
    void runBox (Plan& plan, int boxIndex, int n);
    void reduceCable (Plan& plan, int cableIndex, int n);
    void handleEvent (Plan& plan, const MidiEvent& e);
    void startNote (Plan& plan, int group, int note, float velocity);
    void releaseNote (Plan& plan, int group, int note);
    void generateNotes (Plan& plan, int n);
    int lastStepLength = 0; // the last step's samples (a note source reads its inputs' last value)
    void advanceGlide (Plan& plan, int n);
    // A knob's set value, or what the scenes make of it now.
    float knobValue (const Plan& plan, int boxIndex, int param) const;
    float groupValue (const Plan& plan, int group, const char* id, float fallback) const;
    double bentHz (const Plan& plan, int group, double hz) const;
    void sendMidi (Plan& plan, int offset);
    std::shared_ptr<Shared> makeShared (const ModuleState& m, const KindDef& kind, bool perNote);

    double sampleRate = 48000.0;
    int maxBlock = 512;
    MidiControls controls;                     // audio thread
    KeyEvent stepKeys[64] {};                  // audio thread: the keys at this step's start
    int numStepKeys = 0;
    double hostBpm = 120.0, hostBeat = 0.0;    // audio thread: the host's clock this block
    bool hostPlaying = false;
    double beat = 0.0;                         // audio thread: the clock at the step's start
    std::array<std::atomic<float>, 16> macros {};
    float macroSnapshot[16] {};                // audio thread, per block
    int numOutChannels = 2;                    // audio thread, per block
    std::array<float, 16> overshoot = [] { std::array<float, 16> a {}; a.fill (1.0f); return a; }(); // audio thread: how far each output pair is over 0 dBFS (1 = not)
    MidiEvent* midiOutBuf = nullptr;           // audio thread, per block
    int midiOutCount = 0, midiOutMax = 0;
    struct SlotBinding
    {
        std::atomic<std::int64_t> where { -1 };        // (box id << 32) | knob index in the box's (engine) kind; -1 = none
        std::atomic<const ParamDef*> def { nullptr };
        std::atomic<float> value { 0.0f };
        std::atomic<bool> dirty { false };
    };
    std::array<SlotBinding, maxSlots> slots;
    void applySlots();                         // audio thread
    std::atomic<Plan*> pending { nullptr };
    std::atomic<Plan*> retired { nullptr };
    Plan* active = nullptr;                    // audio thread
    Plan* lastBuilt = nullptr;                 // message thread: the newest plan (owned by whoever holds it)
    std::map<int, std::shared_ptr<Shared>> liveById; // message thread: the boxes of the newest patch
    SplitKindCache* splitCache = nullptr;      // message thread: split blocks' kinds (Split.h)
    std::map<int, int> blockOfMember;          // message thread: a split part's box id -> its block's
    std::map<int, int> blockOfGroup;           // message thread: group id -> block box id
    std::map<int, std::string> codeOfBlock;    // message thread: block box id -> its program
    mutable std::mutex buildLock;
    std::atomic<int> activeVoiceCount { 0 };
    std::atomic<int> boxCount { 0 };
    int plansBuilt = 0;
};
} // namespace ilm
