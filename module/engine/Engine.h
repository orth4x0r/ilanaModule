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
#include <memory>
#include <mutex>
#include <vector>

namespace ilm
{
struct MidiEvent
{
    int sample = 0;          // offset in the block
    enum Type { NoteOn, NoteOff, AllOff, Bend } type = NoteOn;
    int channel = 1, note = 60;
    float value = 0.0f;      // velocity 0..1, or bend -1..1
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
    // Frees what the audio thread retired (call from a timer / after setPatch).
    void collectGarbage();

    // Audio thread. out has 2 channels of numSamples.
    void process (float* const* out, int numSamples, const MidiEvent* events, int numEvents);

    EngineStats stats() const;

    struct Plan;            // opaque
    struct Shared;          // per box state that outlives plans
    struct CableState;      // per cable fade, outlives plans
private:
    void runStep (Plan& plan, int n, float* const* out, int offset);
    void runBox (Plan& plan, int boxIndex, int n);
    void reduceCable (Plan& plan, int cableIndex, int n);
    void handleEvent (Plan& plan, const MidiEvent& e);
    std::shared_ptr<Shared> makeShared (const ModuleState& m, const KindDef& kind, bool perNote);

    double sampleRate = 48000.0;
    int maxBlock = 512;
    float bendSemitones = 0.0f;                // audio thread
    std::atomic<Plan*> pending { nullptr };
    std::atomic<Plan*> retired { nullptr };
    Plan* active = nullptr;                    // audio thread
    Plan* lastBuilt = nullptr;                 // message thread: the newest plan (owned by whoever holds it)
    std::map<int, std::shared_ptr<Shared>> liveById; // message thread: the boxes of the newest patch
    std::mutex buildLock;
    std::atomic<int> activeVoiceCount { 0 };
    std::atomic<int> boxCount { 0 };
    int plansBuilt = 0;
};
} // namespace ilm
