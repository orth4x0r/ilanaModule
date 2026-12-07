// ilanaModule: what a box's DSP sees. The engine gathers each box's inputs
// (summing, reducing, fading cables) and its modulated knobs; the module only
// reads ProcessArgs and writes its outputs.
#pragma once

#include "Catalog.h"

#include <cstdint>

namespace ilm
{
constexpr int maxChunk = 64;  // samples per step; a feedback cable is one step late (the loop guard)
constexpr int maxVoices = 32; // per voice group
constexpr int maxPorts = 8;   // inputs or outputs of one box
constexpr int maxParams = 32; // knobs of one box (the Delay has 31)

// One voice's note, as a Notes cable carries it.
struct NoteInfo
{
    int note = -1;           // MIDI note, -1 = none yet
    float velocity = 0.0f;   // 0..1
    bool gate = false;       // key held
    bool started = false;    // a note began at the start of this step (retrigger)
    double hz = 440.0;       // pitch with bend
};

struct ProcessArgs
{
    int n = 0;                 // samples this step (1..maxChunk)
    double sampleRate = 48000.0;
    int voice = -1;            // the voice this instance plays (-1 for ONCE boxes)
    // The note this instance follows when no Notes cable says otherwise: its
    // voice's note (PER NOTE), the group's newest note (ONCE), or nullptr.
    const NoteInfo* voiceNote = nullptr;

    // Inputs, by port index (the catalog's order). Audio: [port][channel];
    // a port with no cable reads silence (a zero buffer, never null).
    const float* const* const* audioIn = nullptr;
    const float* const* modIn = nullptr;     // [port]
    const bool* connected = nullptr;         // [input port]: any cable in?
    const NoteInfo* const* notesIn = nullptr;// [port]: the note for this voice (nullptr = none)

    float* const* const* audioOut = nullptr; // [port][channel]
    float* const* modOut = nullptr;          // [port]

    // Knobs: the value at the start of the step, and per sample when modulated.
    const float* paramStart = nullptr;       // [param], in the knob's own units
    const float* const* paramCurve = nullptr;// [param] -> n values, or nullptr when no cable moves it

    float param (int p) const { return paramStart[p]; }
    float paramAt (int p, int i) const { return paramCurve[p] != nullptr ? paramCurve[p][i] : paramStart[p]; }
    bool paramMoving (int p) const { return paramCurve[p] != nullptr; }
};

class Module
{
public:
    virtual ~Module() = default;
    // Message thread, before the box is used (and again on a new sample rate).
    virtual void prepare (double sampleRate) = 0;
    // Clears state (a voice reused for a stolen note keeps its state: no reset).
    virtual void reset() {}
    // Message thread, whenever knob values change: get ready for them without
    // touching what the audio thread uses (build a table, make an algorithm).
    virtual void warm (const float* /*params*/) {}
    virtual void process (const ProcessArgs& args) = 0;
    // For voice ending: an envelope says whether it is still sounding.
    virtual bool holdsVoice() const { return false; }
    virtual bool voiceActive() const { return false; }
};
} // namespace ilm
