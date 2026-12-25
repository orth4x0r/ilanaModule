// ilanaModule slice 1 boxes, each a thin adapter over ilanaSynth's own DSP:
// WavetableOscillator, FilterUnit (all 39 models), TensionAdsr, the LFO shapes
// and the Airwindows module. Plus the plumbing boxes (Notes In, VCA, Mix, Out).
#include "Module.h"
#include "Tables.h"

#include "dsp/FilterUnit.h"
#include "dsp/TensionAdsr.h"
#include "dsp/WavetableOscillator.h"
#include "dsp/airwindows/AirwindowsModule.h"
#include "dsp/airwindows/Registry.h"

#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>

namespace ilm
{
namespace
{
std::vector<std::string> toStrings (const juce::StringArray& a)
{
    std::vector<std::string> out;
    for (auto& s : a) out.push_back (s.toStdString());
    return out;
}

ParamDef knob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {}, bool log = false)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit); p.logScale = log;
    return p;
}

ParamDef choice (std::string id, std::string name, std::vector<std::string> choices, int def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = 0; p.max = (float) std::max<size_t> (1, p.choices.size()) - 1.0f; p.def = (float) def;
    return p;
}

ParamDef toggle (std::string id, std::string name, bool def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Toggle; p.min = 0; p.max = 1; p.def = def ? 1.0f : 0.0f;
    return p;
}

const NoteInfo* noteFor (const ProcessArgs& a, int port)
{
    if (port >= 0 && a.connected[port] && a.notesIn[port] != nullptr) return a.notesIn[port];
    return a.voiceNote;
}

// ---------------------------------------------------------------- Notes In
// The voice group's source: MIDI from the host. Its outputs are the voice's
// note (for oscillators, envelopes) and plain signals of it.
class NotesInModule : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs& a) override
    {
        const auto* note = a.voiceNote;
        const float gate = note != nullptr && note->gate ? 1.0f : 0.0f;
        const float vel = note != nullptr ? note->velocity : 0.0f;
        const float key = note != nullptr && note->note >= 0 ? (float) (note->note - 60) / 60.0f : 0.0f;
        // Output 0 is the notes stream itself (the engine hands it on).
        std::fill_n (a.modOut[1], a.n, gate);
        std::fill_n (a.modOut[2], a.n, vel);
        std::fill_n (a.modOut[3], a.n, key);
        // Appended outputs: this note's random, the wheel, pressure, expression, bend.
        const MidiControls none;
        const auto& c = a.controls != nullptr ? *a.controls : none;
        std::fill_n (a.modOut[4], a.n, note != nullptr ? note->random : 0.0f);
        std::fill_n (a.modOut[5], a.n, c.wheel);
        std::fill_n (a.modOut[6], a.n, std::max (c.pressure, note != nullptr ? note->pressure : 0.0f));
        std::fill_n (a.modOut[7], a.n, c.expression);
        std::fill_n (a.modOut[8], a.n, c.bend);
    }
};

// ---------------------------------------------------------------- Filter
class FilterModule : public Module
{
public:
    enum { pType, pCutoff, pReso, pMorph, pDrive, pSlope, pKeyTrack };
    void prepare (double sr) override
    {
        sampleRate = sr;
        left.prepare (sr);
        right.prepare (sr);
        driven[0].reserve (8192);
        driven[1].reserve (8192);
    }
    void reset() override { left.reset(); right.reset(); }
    void process (const ProcessArgs& a) override
    {
        const int type = (int) a.param (pType);
        const bool slope = a.param (pSlope) > 0.5f;
        left.setType (type, slope);
        right.setType (type, slope);
        // DRIVE 0..1 is ilanaSynth's 1..10: 303 Acid and Moog Drive take it
        // inside their loop, every other model gets a tanh in front (as
        // ilanaSynth's voice does). At 0 the input passes untouched.
        const float drive = 1.0f + 9.0f * std::clamp (a.param (pDrive), 0.0f, 1.0f);
        const bool inside = FilterType::drivesInside (type);
        left.setDrive (inside ? drive : 1.0f);
        right.setDrive (inside ? drive : 1.0f);
        const float* inL = a.audioIn[0][0];
        const float* inR = a.audioIn[0][1];
        if (! inside && drive > 1.0f)
        {
            driven[0].resize ((size_t) a.n);
            driven[1].resize ((size_t) a.n);
            for (int s = 0; s < a.n; ++s)
            {
                driven[0][(size_t) s] = std::tanh (inL[s] * drive);
                driven[1][(size_t) s] = std::tanh (inR[s] * drive);
            }
            inL = driven[0].data();
            inR = driven[1].data();
        }
        float* outL = a.audioOut[0][0];
        float* outR = a.audioOut[0][1];
        // KEY TRACK: the cutoff follows the note, 1 = an octave per octave from C3.
        double keyFactor = 1.0;
        if (const float kt = a.param (pKeyTrack); kt != 0.0f && a.voiceNote != nullptr && a.voiceNote->note >= 0)
            keyFactor = std::exp2 ((double) kt * (a.voiceNote->note - 60) / 12.0);
        // Coefficients every 16 samples, as ilanaSynth's voices do.
        for (int start = 0; start < a.n; start += 16)
        {
            const int len = std::min (16, a.n - start);
            const auto c = FilterUnit::makeCoefficients (type, sampleRate,
                                                         std::clamp ((double) a.paramAt (pCutoff, start) * keyFactor, 16.0, sampleRate * 0.45),
                                                         a.paramAt (pReso, start), a.paramAt (pMorph, start));
            left.setCoefficients (c);
            right.setCoefficients (c);
            left.processBlock (inL + start, outL + start, len);
            right.processBlock (inR + start, outR + start, len);
        }
        // A state that blew up to NaN/inf would stay dead for good: clear it and go silent for this block.
        bool bad = false;
        for (int i = 0; i < a.n && ! bad; ++i) bad = ! std::isfinite (outL[i]) || ! std::isfinite (outR[i]);
        if (bad)
        {
            left.reset(); right.reset();
            std::fill_n (outL, a.n, 0.0f);
            std::fill_n (outR, a.n, 0.0f);
        }
    }
private:
    double sampleRate = 48000.0;
    FilterUnit left, right;
    std::vector<float> driven[2];
};

// ---------------------------------------------------------------- Envelope
class EnvModule : public Module
{
public:
    enum { pA, pD, pS, pR, pCurve, pDelay, pHold, pACurve, pDCurve, pRCurve, pVelocity, pKeyRate };
    void prepare (double sr) override { env.setSampleRate (sr); env.reset(); }
    void reset() override { env.reset(); wasGate = false; }
    bool holdsVoice() const override { return true; }
    bool voiceActive() const override { return env.isActive(); }
    void process (const ProcessArgs& a) override
    {
        TensionAdsr::Parameters p;
        p.attack = a.param (pA); p.decay = a.param (pD); p.sustain = a.param (pS); p.release = a.param (pR);
        p.curve = a.param (pCurve);
        p.delay = a.param (pDelay); p.hold = a.param (pHold);
        p.attackCurve = a.param (pACurve); p.decayCurve = a.param (pDCurve); p.releaseCurve = a.param (pRCurve);
        const auto* note = noteFor (a, 0);
        // ilanaSynth's rate key scaling: every stage shrinks up the keyboard
        // (100% = half as long per octave above C3).
        if (const float rate = a.param (pKeyRate); rate != 0.0f && note != nullptr && note->note >= 0)
        {
            const float factor = std::exp2 (-rate * (float) (note->note - 60) / 12.0f);
            p.attack *= factor; p.decay *= factor; p.release *= factor; p.delay *= factor; p.hold *= factor;
        }
        env.setParameters (p);
        // VELOCITY: how much the note's velocity scales the output (ilanaSynth's 1 - v + v * vel).
        if (note != nullptr && note->started) velocity = note->velocity;
        const float vel = a.param (pVelocity);
        const float scale = 1.0f - vel + vel * velocity;
        const bool gate = note != nullptr && note->gate;
        if (note != nullptr && note->started && gate) env.noteOn();
        else if (gate && ! wasGate) env.noteOn();
        else if (! gate && wasGate) env.noteOff();
        wasGate = gate;
        float* out = a.modOut[0];
        for (int i = 0; i < a.n; ++i) out[i] = env.getNextSample() * scale;
    }
private:
    TensionAdsr env;
    bool wasGate = false;
    float velocity = 1.0f;
};

// ---------------------------------------------------------------- VCA / Mix / Out
// The level a box puts out, for its card's picture (Meter::left / right).
struct OutLevel
{
    void prepare (double sr) { perSample = (float) (-1.0 / (0.12 * std::max (1.0, sr))); }
    void read (const ProcessArgs& a)
    {
        const float decay = std::exp (perSample * (float) a.n);
        for (int c = 0; c < 2; ++c)
        {
            float peak = 0.0f;
            for (int i = 0; i < a.n; ++i) peak = std::max (peak, std::abs (a.audioOut[0][c][i]));
            auto& l = level[(size_t) c];
            l.store (std::max (l.load (std::memory_order_relaxed) * decay, peak), std::memory_order_relaxed);
        }
    }
    float at (int index) const
    {
        return index == Meter::left || index == Meter::right ? level[index == Meter::right ? 1 : 0].load (std::memory_order_relaxed) : 0.0f;
    }
    float perSample = -1.0f / 5760.0f;
    std::array<std::atomic<float>, 2> level { 0.0f, 0.0f };
};

class VcaModule : public Module
{
public:
    void prepare (double sr) override { level.prepare (sr); }
    float meter (int index) const override { return level.at (index); }
    void process (const ProcessArgs& a) override
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < a.n; ++i)
                a.audioOut[0][c][i] = a.audioIn[0][c][i] * a.paramAt (0, i);
        level.read (a);
    }
private:
    OutLevel level;
};

class MixModule : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs& a) override
    {
        for (int c = 0; c < 2; ++c)
        {
            float* out = a.audioOut[0][c];
            std::fill_n (out, a.n, 0.0f);
            for (int p = 0; p < 4; ++p)
                if (a.connected[p])
                    for (int i = 0; i < a.n; ++i) out[i] += a.audioIn[p][c][i] * a.paramAt (p, i);
        }
    }
};

class OutModule : public Module
{
public:
    void prepare (double sr) override { pole = (float) std::exp (-juce::MathConstants<double>::twoPi * 5.0 / std::max (1.0, sr)); level.prepare (sr); reset(); }
    float meter (int index) const override { return level.at (index); }
    void reset() override { for (auto& s : dc) s[0] = s[1] = 0.0f; }
    void process (const ProcessArgs& a) override
    {
        // Appended: ilanaSynth's SOFT CLIP after the level (tanh, with its gain in
        // front), and its DC BLOCK (a 5 Hz one-pole high-pass) before both.
        const bool clip = a.param (2) > 0.5f;
        const float drive = juce::Decibels::decibelsToGain (a.param (3));
        const bool block = a.param (4) > 0.5f;
        for (int c = 0; c < 2; ++c)
        {
            float x1 = dc[(size_t) c][0], y1 = dc[(size_t) c][1];
            for (int i = 0; i < a.n; ++i)
            {
                float x = a.audioIn[0][c][i];
                if (block) { y1 = x - x1 + pole * y1; x1 = x; x = y1; }
                x *= a.paramAt (0, i);
                a.audioOut[0][c][i] = clip ? std::tanh (x * drive) : x;
            }
            dc[(size_t) c][0] = std::isfinite (x1) ? x1 : 0.0f;
            dc[(size_t) c][1] = std::isfinite (y1) && std::abs (y1) > 1.0e-20f ? y1 : 0.0f;
        }
        level.read (a);
    }
private:
    OutLevel level;
    float pole = 0.9993f;
    std::array<std::array<float, 2>, 2> dc {};
};

// ---------------------------------------------------------------- Airwindows FX
class AirwindowsBox : public Module
{
public:
    void prepare (double sr) override
    {
        sampleRate = sr;
        fx.prepare (sr, maxChunk);
        fx.preload (0);
    }
    void warm (const float* params) override { fx.preload ((int) params[0]); }
    void reset() override { fx.reset(); sleep = {}; }
    void process (const ProcessArgs& a) override
    {
        const auto peakOf = [&a] (const float* l, const float* r)
        {
            float peak = 0.0f;
            for (int i = 0; i < a.n; ++i) peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
            return peak;
        };
        float* L = a.audioOut[0][0];
        float* R = a.audioOut[0][1];
        std::copy_n (a.audioIn[0][0], a.n, L);
        std::copy_n (a.audioIn[0][1], a.n, R);
        const std::array<float, 5> knobs { a.param (1), a.param (2), a.param (3), a.param (4), a.param (5) };
        if (sleep.skips (peakOf (L, R)))
        {
            std::fill_n (L, a.n, 0.0f);
            std::fill_n (R, a.n, 0.0f);
            return;
        }
        fx.process (L, R, a.n, (int) a.param (0), knobs, a.param (6));
        sleep.ran (peakOf (L, R), a.n, sampleRate);
    }
private:
    SilenceSleep sleep;
    double sampleRate = 48000.0;
    airwindows::Module fx;
};

std::vector<std::string> airwindowsNames()
{
    std::vector<std::string> names;
    for (const auto& info : airwindows::registry())
        names.push_back (std::string (info.category) + " / " + info.name);
    return names;
}

} // namespace

void addFxKinds (std::vector<KindDef>& c);
void addSynthKinds (std::vector<KindDef>& c);
void addSongKinds (std::vector<KindDef>& c);
void addToolKinds (std::vector<KindDef>& c);
void addShapeKinds (std::vector<KindDef>& c);
void addPhysicalKinds (std::vector<KindDef>& c);
void addSampleKinds (std::vector<KindDef>& c);
void addDx7Kinds (std::vector<KindDef>& c);
void addSections (std::vector<KindDef>& c);
void addLfoKind (std::vector<KindDef>& c);
void addVectorKind (std::vector<KindDef>& c);
void addThrowKind (std::vector<KindDef>& c);
void addWavetableKind (std::vector<KindDef>& c);
void addVoicePartKinds (std::vector<KindDef>& c);
void addPartKinds (std::vector<KindDef>& c);    // compiler/Split.cpp
void addToolboxParts (std::vector<KindDef>& c);
void addModPartKinds (std::vector<KindDef>& c); // compiler/ModParts.cpp

namespace
{
std::vector<KindDef> buildCatalog()
{
    std::vector<KindDef> c;
    const PortDef audioIn { "in", "In", PortType::Audio }, audioOut { "out", "Out", PortType::Audio };
    const PortDef notesIn { "notes", "Notes", PortType::Notes };

    {
        KindDef k; k.id = "notes_in"; k.name = "Notes In"; k.category = "Notes";
        k.outputs = { { "notes", "Notes", PortType::Notes }, { "gate", "Gate", PortType::Mod },
                      { "velocity", "Velocity", PortType::Mod }, { "key", "Key", PortType::Mod },
                      { "random", "Random", PortType::Mod }, { "wheel", "Mod Wheel", PortType::Mod },
                      { "pressure", "Pressure", PortType::Mod }, { "expression", "Expression", PortType::Mod },
                      { "bend", "Bend", PortType::Mod } };
        k.params = { knob ("voices", "Voices", 1, (float) maxVoices, 16), knob ("channel", "Channel", 0, 16, 0) };
        k.params[0].kind = ParamKind::Choice; k.params[1].kind = ParamKind::Choice;
        for (int v = 1; v <= maxVoices; ++v) k.params[0].choices.push_back (std::to_string (v));
        k.params[0].min = 1; k.params[0].max = (float) maxVoices;
        k.params[1].choices.push_back ("All");
        for (int ch = 1; ch <= 16; ++ch) k.params[1].choices.push_back (std::to_string (ch));
        // Key range (appended): the note splitter.
        static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        std::vector<std::string> keys;
        for (int key = 0; key < 128; ++key) keys.push_back (std::string (names[key % 12]) + std::to_string (key / 12 - 2));
        k.params.push_back (choice ("low", "Key Low", keys, 0));
        k.params.push_back (choice ("high", "Key High", keys, 127));
        // Appended: ilanaSynth's voice settings.
        k.params.push_back (choice ("mode", "Mode", { "Poly", "Mono", "Legato" }, 0));
        k.params.push_back (knob ("glide", "Glide", 0, 5, 0, "s"));
        k.params.back().skew = 0.35f;
        k.params.push_back (toggle ("glide_legato", "Glide Legato Only", false));
        k.params.push_back (knob ("bend", "Bend Range", 0, 24, 2, "st"));
        k.params.back().kind = ParamKind::Choice;
        for (int st = 0; st <= 24; ++st) k.params.back().choices.push_back (std::to_string (st));
        k.runMode = RunMode::PerNoteOnly;
        k.noteSource = true;
        k.create = [] { return std::make_unique<NotesInModule>(); };
        c.push_back (k);
    }
    addWavetableKind (c);
    {
        KindDef k; k.id = "filter"; k.name = "Filter"; k.category = "Filters";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.params = { choice ("type", "Type", toStrings (FilterType::getNames()), 0),
                     knob ("cutoff", "Cutoff", 20, 20000, 2000, "Hz", true), knob ("reso", "Resonance", 0, 1, 0.2f),
                     knob ("morph", "Morph", 0, 1, 0), knob ("drive", "Drive", 0, 1, 0), toggle ("slope24", "24 dB", false),
                     knob ("keytrack", "Key Track", -1, 1, 0) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<FilterModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "env"; k.name = "Envelope"; k.category = "Modulators";
        k.inputs = { notesIn }; k.outputs = { { "out", "Out", PortType::Mod } };
        k.params = { knob ("attack", "Attack", 0, 10, 0.005f, "s", true), knob ("decay", "Decay", 0, 10, 0.3f, "s", true),
                     knob ("sustain", "Sustain", 0, 1, 0.7f), knob ("release", "Release", 0, 20, 0.3f, "s", true),
                     knob ("curve", "Curve", -1, 1, 0),
                     // Appended (ilanaSynth's DAHDSR, stage bends, velocity, key rate).
                     knob ("delay", "Delay", 0, 10, 0, "s"), knob ("hold", "Hold", 0, 10, 0, "s"),
                     knob ("a_curve", "Bend A", -1, 1, 0), knob ("d_curve", "Bend D", -1, 1, 0),
                     knob ("r_curve", "Bend R", -1, 1, 0), knob ("velocity", "Velocity", 0, 1, 0),
                     knob ("keyrate", "Key Rate", 0, 1, 0) };
        k.params[0].min = 0.0005f; k.params[1].min = 0.001f; k.params[3].min = 0.001f; // log knobs need a floor
        k.params[5].skew = k.params[6].skew = 0.4f;
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<EnvModule>(); };
        c.push_back (k);
    }
    addLfoKind (c);
    addVectorKind (c);
    addThrowKind (c);
    addVoicePartKinds (c);
    {
        KindDef k; k.id = "vca"; k.name = "VCA"; k.category = "Utility";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.params = { knob ("gain", "Gain", 0, 1, 1) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<VcaModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "mix"; k.name = "Mix"; k.category = "Utility";
        k.inputs = { { "in1", "In 1", PortType::Audio }, { "in2", "In 2", PortType::Audio },
                     { "in3", "In 3", PortType::Audio }, { "in4", "In 4", PortType::Audio } };
        k.outputs = { audioOut };
        k.params = { knob ("level1", "Level 1", 0, 1, 1), knob ("level2", "Level 2", 0, 1, 1),
                     knob ("level3", "Level 3", 0, 1, 1), knob ("level4", "Level 4", 0, 1, 1) };
        k.runMode = RunMode::OnceDefault;
        k.create = [] { return std::make_unique<MixModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "aw_fx"; k.name = "Airwindows"; k.category = "Effects";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.params = { choice ("algorithm", "Algorithm", airwindowsNames(), 0),
                     knob ("k1", "A", 0, 1, 0.5f), knob ("k2", "B", 0, 1, 0.5f), knob ("k3", "C", 0, 1, 0.5f),
                     knob ("k4", "D", 0, 1, 0.5f), knob ("k5", "E", 0, 1, 0.5f), knob ("mix", "Mix", 0, 1, 1) };
        k.runMode = RunMode::OnceDefault;
        k.create = [] { return std::make_unique<AirwindowsBox>(); };
        c.push_back (k);
    }
    addSynthKinds (c); // FM and MSEG (SynthBoxes.cpp)
    addSongKinds (c);  // sequencer, macros, MIDI OUT (SongBoxes.cpp)
    addShapeKinds (c); // WEST and BODY (ShapeBoxes.cpp)
    addPhysicalKinds (c); // String, Electric Piano, Modal, Modal Engine (PhysicalBoxes.cpp)
    addSampleKinds (c);   // Sampler, Granular, Audio In (SampleBoxes.cpp)
    addDx7Kinds (c);      // DX7 (Dx7Box.cpp)
    addFxKinds (c);    // every ilanaSynth effect (FxBoxes.cpp)
    addToolKinds (c);  // the toolbox's small parts (ToolBoxes.cpp)
    addPartKinds (c);  // parts that only run compiled, in split blocks (compiler/Split.cpp)
    addModPartKinds (c); // ENV, LFO / MSEG, WEST and sequencer parts (compiler/ModParts.cpp)
    addToolboxParts (c); // Faust code for the toolbox parts (and VCA, Mix)
    {
        KindDef k; k.id = "out"; k.name = "Out"; k.category = "Outputs";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.params = { knob ("level", "Level", 0, 1, 0.8f),
                     choice ("bus", "Output", { "Main", "Out 2", "Out 3", "Out 4", "Out 5", "Out 6", "Out 7", "Out 8" }, 0),
                     toggle ("clip", "Soft Clip", false), knob ("clip_gain", "Clip Gain", 0, 24, 0, "dB"),
                     toggle ("dc_block", "DC Block", false) };
        k.runMode = RunMode::OnceOnly;
        k.create = [] { return std::make_unique<OutModule>(); };
        c.push_back (k);
    }
    addSections (c);   // each card's titled knob groups (Sections.cpp)
    return c;
}
} // namespace

const std::vector<KindDef>& catalog()
{
    static const std::vector<KindDef> c = buildCatalog();
    return c;
}
} // namespace ilm
