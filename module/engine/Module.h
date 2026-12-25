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
constexpr int maxPorts = 12;  // inputs or outputs of one box
constexpr int maxParams = 128; // knobs of one box (the Delay has 31, the Arpeggiator 68)

// One voice's note, as a Notes cable carries it.
struct NoteInfo
{
    int note = -1;           // MIDI note, -1 = none yet
    float velocity = 0.0f;   // 0..1
    bool gate = false;       // key held
    bool started = false;    // a note began at the start of this step (retrigger)
    double hz = 440.0;       // pitch with bend (and glide)
    float random = 0.0f;     // -1..1, drawn at note on (ilanaSynth's RANDOM source)
    float pressure = 0.0f;   // poly aftertouch 0..1
};

// The MIDI controllers the host sent, as they stand (all channels).
struct MidiControls
{
    float wheel = 0.0f;       // CC 1
    float expression = 1.0f;  // CC 11
    float pressure = 0.0f;    // channel aftertouch
    float bend = 0.0f;        // -1..1
    float cc[128] {};
};

// A key pressed or let go at the start of this step (every channel and group):
// for the boxes that answer each key, such as the piano's mechanical noises.
struct KeyEvent
{
    int note = 60;
    float velocity = 0.0f; // 0 = released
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

    // The clock: tempo, the beat at the step's start (the host's while it
    // plays, else the engine's own, running on at the same tempo), playing.
    double bpm = 120.0;
    double beat = 0.0;
    bool playing = false;
    // The plugin's macros (16), 0..1.
    const float* macros = nullptr;
    // MIDI controllers (never null inside the engine).
    const MidiControls* controls = nullptr;
    // The plugin's audio input for this step (left, right), nullptr = none.
    const float* hostIn[2] { nullptr, nullptr };
    // The keys pressed or let go at this step's start (never null inside the engine).
    const KeyEvent* keys = nullptr;
    int numKeys = 0;

    float param (int p) const { return paramStart[p]; }
    float paramAt (int p, int i) const { return paramCurve[p] != nullptr ? paramCurve[p][i] : paramStart[p]; }
    bool paramMoving (int p) const { return paramCurve[p] != nullptr; }
};

// A note a note source box (a sequencer) plays, at the start of a step.
struct NoteEvent
{
    int note = 60;
    float velocity = 0.8f; // 0 = note off
};

// What a note source sees when it is asked for this step's notes: its knobs
// (as set, unmodulated) and the clock.
struct NoteGenArgs
{
    int n = 0;
    double sampleRate = 48000.0;
    double bpm = 120.0, beat = 0.0;
    bool playing = false;
    const float* params = nullptr;
    // MIDI controllers (the sustain pedal latches an arpeggiator's keys).
    const MidiControls* controls = nullptr;
    // Per modulation input: what its cables held at the end of the last step
    // (a note source that plays from signals: CV to Notes), 0 with none.
    const float* inputs = nullptr;
    const float* peaks = nullptr;     // and their highest value over that step (a trigger)
    const bool* connected = nullptr;
};

class Module
{
public:
    virtual ~Module() = default;
    // Once, when it is made, before prepare: this copy's voice, so that each
    // voice's randomness (noise, S&H, start phases) is its own and repeatable.
    virtual void seedVoice (int /*voice*/) {}
    // Message thread, before the box is used (and again on a new sample rate).
    virtual void prepare (double sampleRate) = 0;
    // Clears state (a voice reused for a stolen note keeps its state: no reset).
    virtual void reset() {}
    // Message thread, whenever knob values change: get ready for them without
    // touching what the audio thread uses (build a table, make an algorithm).
    virtual void warm (const float* /*params*/) {}
    // Message thread: the box's file (ModuleState::data) was set or changed.
    // Load it here and hand it to the audio thread without blocking it.
    virtual void setData (const std::string& /*data*/) {}
    virtual void process (const ProcessArgs& args) = 0;
    // For voice ending: an envelope says whether it is still sounding.
    virtual bool holdsVoice() const { return false; }
    virtual bool voiceActive() const { return false; }
    // Note sources (KindDef::noteSource) other than Notes In: this step's notes
    // for the box's voice group. Called once per step, on instance 0.
    virtual int generateNotes (const NoteGenArgs&, NoteEvent* /*out*/, int /*max*/) { return 0; }
    // Note sources that play the host's keys their own way (the arpeggiator):
    // a key pressed (velocity > 0) or let go, before generateNotes; note -1
    // lets every key go (All Notes Off).
    virtual void keyInput (int /*note*/, float /*velocity*/) {}
    // Any thread, for the card's picture: a live reading (Meter, below); 0 = none.
    virtual float meter (int /*index*/) const { return 0.0f; }
};

// An effect box sleeps through silence, as ilanaSynth's rack does: once its input and output have both been under
// -110 dB for longer than any effect remembers (the delay line holds 8.5 s), it stops running until the input is
// above that again. What sounds by itself (feedback, noise) keeps its output up, so it never sleeps.
struct SilenceSleep
{
    static constexpr float silence = 3.0e-6f;
    static constexpr double seconds = 9.0;
    inline static bool disabled = false; // (tests)
    // Before the effect: true = skip it, its output is silence.
    bool skips (float inputPeak)
    {
        inputSilent = inputPeak < silence;
        return ! disabled && inputSilent && silentFor >= seconds;
    }
    // After it ran.
    void ran (float outputPeak, int n, double sampleRate) { silentFor = inputSilent && outputPeak < silence ? silentFor + (double) n / sampleRate : 0.0; }
    bool inputSilent = false;
    double silentFor = 0.0;
};

// What Module::meter and Engine::meter read.
namespace Meter
{
enum : int
{
    input = 0,          // effect boxes: the input's peak (0..1+), decaying
    output = 1,         // effect boxes: the output's peak
    compressor = 2,     // Compressor: gain (1 = no reduction)
    limiter = 3,        // Limiter: gain
    ott = 4,            // OTT: bands 4..6, gain
    vocoder = 16,       // Vocoder: band levels 16..
    freeze = 64,        // Spectral Freeze: band levels 64..
    value = 200,        // a box with a modulation output: its value now (the engine keeps it)
    left = 210,         // VCA, Out: the level that comes out, peak, decaying
    right = 211,
};
}
// How many drawn Mod Shaper curves are in memory (tests).
int numModCurveTables();
} // namespace ilm
