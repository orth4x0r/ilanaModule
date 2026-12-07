// ilanaModule step 1, slice 4: the boxes that make a patch a song.
//
// SEQUENCER: a step sequencer that is a note source of its own: a voice group
// like Notes In, its notes from its steps on the clock (the host's while it
// plays, else the engine's own at the host's tempo). Each step is a pitch
// (semitones from ROOT); DENSITY is the chance a step plays, SWING delays the
// odd steps. Several sequencers = several voice groups = a generative song in
// one plugin.
//
// MACROS: the plugin's macro knobs (1-8 or 9-16) as modulation outputs.
//
// MIDI OUT: the notes of the voice group cabled in, sent out of the plugin
// on a MIDI channel (to drive other instruments from a sequencer).
#include "Module.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>

namespace ilm
{
namespace
{
ParamDef songKnob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {})
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit);
    return p;
}

ParamDef songChoice (std::string id, std::string name, std::vector<std::string> choices, int def, float first = 0.0f)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = first; p.max = first + (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}

std::vector<std::string> numbers (int from, int to)
{
    std::vector<std::string> out;
    for (int v = from; v <= to; ++v) out.push_back (std::to_string (v));
    return out;
}

constexpr int numSteps = 16;
constexpr double rateBeats[] { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };

// The clock part of every step sequencer: steps on the beat grid (with
// swing), a note per playing step, held for GATE of a step. A subclass says
// which steps play and their pitch.
class StepSource : public Module
{
public:
    struct Layout { int steps, rate, gate, swing, velocity; };
    explicit StepSource (Layout l) : layout (l) {}

    void prepare (double) override {}
    void reset() override {}

    // Per voice: the notes stream's gate, velocity and key, as Notes In.
    void process (const ProcessArgs& a) override
    {
        const auto* note = a.voiceNote;
        const float gate = note != nullptr && note->gate ? 1.0f : 0.0f;
        const float vel = note != nullptr ? note->velocity : 0.0f;
        const float key = note != nullptr && note->note >= 0 ? (float) (note->note - 60) / 60.0f : 0.0f;
        std::fill_n (a.modOut[1], a.n, gate);
        std::fill_n (a.modOut[2], a.n, vel);
        std::fill_n (a.modOut[3], a.n, key);
    }

    int generateNotes (const NoteGenArgs& a, NoteEvent* out, int max) override
    {
        int count = 0;
        auto emit = [&] (int note, float velocity)
        {
            if (count < max) out[count++] = { note, velocity };
        };
        const int rate = std::clamp ((int) a.params[layout.rate], 0, (int) std::size (rateBeats) - 1);
        const double stepBeats = rateBeats[rate];
        const double b0 = a.beat;
        const double b1 = b0 + (double) a.n * a.bpm / (60.0 * a.sampleRate);

        // A jump (the host moved its playhead, started, or the rate changed):
        // pick up at the next step from here.
        if (lastStep == LLONG_MIN || stepBeats != lastStepBeats || b0 < lastBeat - 1.0e-6 || b0 > lastBeat + 0.25)
            lastStep = (long long) std::ceil (b0 / stepBeats - 1.0e-9) - 1;
        lastStepBeats = stepBeats;

        const int steps = std::clamp ((int) a.params[layout.steps], 1, numSteps);
        const double swing = std::clamp ((double) a.params[layout.swing], 0.0, 0.75);
        const double gate = std::clamp ((double) a.params[layout.gate], 0.02, 1.0);
        for (;;)
        {
            const long long next = lastStep + 1;
            const double at = (double) next * stepBeats + ((next & 1) != 0 ? swing * stepBeats : 0.0);
            if (held >= 0 && offBeat <= std::min (at, b1))
            {
                emit (held, 0.0f);
                held = -1;
            }
            if (at >= b1) break;
            lastStep = next;
            if (held >= 0)
            {
                emit (held, 0.0f);
                held = -1;
            }
            const int index = (int) (((next % steps) + steps) % steps);
            float velocity = std::clamp (a.params[layout.velocity], 0.01f, 1.0f);
            const int pitch = stepNote (index, steps, a.params, velocity);
            if (pitch < 0) continue;
            emit (std::clamp (pitch, 0, 127), velocity);
            held = std::clamp (pitch, 0, 127);
            offBeat = at + gate * stepBeats;
        }
        lastBeat = b1;
        return count;
    }

protected:
    // The note step `index` (of `steps`) plays, or -1 for a rest.
    virtual int stepNote (int index, int steps, const float* params, float& velocity) = 0;
    juce::Random random { 1 };

private:
    Layout layout;
    long long lastStep = LLONG_MIN;
    double lastStepBeats = 0.0, lastBeat = 0.0, offBeat = 0.0;
    int held = -1;
};

class SequencerModule final : public StepSource
{
public:
    enum { pVoices, pSteps, pRate, pGate, pSwing, pRoot, pDensity, pVelocity, pStep0 };
    SequencerModule() : StepSource ({ pSteps, pRate, pGate, pSwing, pVelocity }) {}
protected:
    int stepNote (int index, int, const float* p, float&) override
    {
        if (random.nextFloat() >= p[pDensity]) return -1;
        return (int) std::lround (p[pRoot] + std::round (p[pStep0 + index]));
    }
};

// EUCLID: PULSES hits spread as evenly as they go over STEPS (Bjorklund's
// pattern, by the bucket rule), turned by ROTATE. ACCENT raises the first hit.
class EuclidModule final : public StepSource
{
public:
    enum { pVoices, pSteps, pPulses, pRotate, pRate, pGate, pSwing, pNote, pVelocity, pAccent };
    EuclidModule() : StepSource ({ pSteps, pRate, pGate, pSwing, pVelocity }) {}

    static bool hit (int index, int steps, int pulses, int rotate)
    {
        pulses = std::clamp (pulses, 0, steps);
        if (pulses == 0) return false;
        const int i = ((index - rotate) % steps + steps) % steps;
        return (i * pulses) % steps < pulses;
    }
protected:
    int stepNote (int index, int steps, const float* p, float& velocity) override
    {
        if (! hit (index, steps, (int) p[pPulses], (int) p[pRotate])) return -1;
        if (((index - (int) p[pRotate]) % steps + steps) % steps == 0)
            velocity = std::clamp (velocity + p[pAccent], 0.01f, 1.0f);
        return (int) std::lround (p[pNote]);
    }
};

class MacrosModule final : public Module
{
public:
    void prepare (double sr) override { sampleRate = sr; }
    void process (const ProcessArgs& a) override
    {
        const int bank = (int) a.param (0) == 1 ? 8 : 0;
        const float k = 1.0f - std::exp (-1.0f / (0.01f * (float) sampleRate)); // 10 ms glide
        for (int m = 0; m < 8; ++m)
        {
            const float target = a.macros != nullptr ? a.macros[bank + m] : 0.0f;
            float now = smooth[(size_t) m];
            for (int i = 0; i < a.n; ++i)
            {
                now += (target - now) * k;
                a.modOut[m][i] = now;
            }
            smooth[(size_t) m] = now;
        }
    }
private:
    double sampleRate = 48000.0;
    std::array<float, 8> smooth {};
};

class MidiOutModule final : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs&) override {} // the engine sends the notes (Engine::sendMidi)
};
} // namespace

void addSongKinds (std::vector<KindDef>& c)
{
    {
        KindDef k; k.id = "seq"; k.name = "Sequencer"; k.category = "Notes";
        k.outputs = { { "notes", "Notes", PortType::Notes }, { "gate", "Gate", PortType::Mod },
                      { "velocity", "Velocity", PortType::Mod }, { "key", "Key", PortType::Mod } };
        k.params = { songChoice ("voices", "Voices", numbers (1, maxVoices), 8, 1.0f),
                     songChoice ("steps", "Steps", numbers (1, numSteps), numSteps, 1.0f),
                     songChoice ("rate", "Rate", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3),
                     songKnob ("gate", "Gate", 0.02f, 1.0f, 0.5f), songKnob ("swing", "Swing", 0.0f, 0.75f, 0.0f),
                     songKnob ("root", "Root", 24, 96, 48), songKnob ("density", "Density", 0, 1, 1),
                     songKnob ("velocity", "Velocity", 0, 1, 0.8f) };
        static const int pattern[numSteps] { 0, 12, 7, 3, 0, 10, 7, 15, 0, 12, 7, 3, 5, 10, 7, 19 };
        for (int s = 0; s < numSteps; ++s)
            k.params.push_back (songKnob ("step" + std::to_string (s + 1), "Step " + std::to_string (s + 1), -24, 24, (float) pattern[s], "st"));
        k.runMode = RunMode::PerNoteOnly;
        k.noteSource = true;
        k.create = [] { return std::make_unique<SequencerModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "euclid"; k.name = "Euclid"; k.category = "Notes";
        k.outputs = { { "notes", "Notes", PortType::Notes }, { "gate", "Gate", PortType::Mod },
                      { "velocity", "Velocity", PortType::Mod }, { "key", "Key", PortType::Mod } };
        k.params = { songChoice ("voices", "Voices", numbers (1, maxVoices), 3, 1.0f),
                     songChoice ("steps", "Steps", numbers (1, numSteps), numSteps, 1.0f),
                     songChoice ("pulses", "Pulses", numbers (0, numSteps), 5),
                     songChoice ("rotate", "Rotate", numbers (0, numSteps - 1), 0),
                     songChoice ("rate", "Rate", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3),
                     songKnob ("gate", "Gate", 0.02f, 1.0f, 0.5f), songKnob ("swing", "Swing", 0.0f, 0.75f, 0.0f),
                     songKnob ("note", "Note", 24, 96, 36), songKnob ("velocity", "Velocity", 0, 1, 0.7f),
                     songKnob ("accent", "Accent", 0, 1, 0.3f) };
        k.runMode = RunMode::PerNoteOnly;
        k.noteSource = true;
        k.create = [] { return std::make_unique<EuclidModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "macros"; k.name = "Macros"; k.category = "Modulators";
        for (int m = 1; m <= 8; ++m)
            k.outputs.push_back ({ "m" + std::to_string (m), "Macro " + std::to_string (m), PortType::Mod });
        k.params = { songChoice ("bank", "Macros", { "1-8", "9-16" }, 0) };
        k.runMode = RunMode::OnceOnly;
        k.create = [] { return std::make_unique<MacrosModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "midi_out"; k.name = "MIDI Out"; k.category = "Outputs";
        k.inputs = { { "notes", "Notes", PortType::Notes } };
        k.params = { songChoice ("channel", "Channel", numbers (1, 16), 1, 1.0f) };
        k.runMode = RunMode::OnceOnly;
        k.create = [] { return std::make_unique<MidiOutModule>(); };
        c.push_back (k);
    }
}
} // namespace ilm
