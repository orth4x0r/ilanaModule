// ilanaSynth's SUB and NOISE cards as boxes (VoiceRender's dedicated sub:
// the Sine / PWM / Analog table at frame 0, an octave or two down, COLOUR
// into a tanh; the noise: NoiseColours' six colours, COLOUR as a one-pole).
#include "Module.h"
#include "Tables.h"

#include "dsp/LfoCurve.h"
#include "dsp/NoiseColours.h"
#include "dsp/WavetableOscillator.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>

namespace ilm
{
namespace
{
ParamDef knob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {})
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit);
    return p;
}
ParamDef choice (std::string id, std::string name, std::vector<std::string> choices, int def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = 0; p.max = (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}

const NoteInfo* noteFor (const ProcessArgs& a)
{
    if (a.connected[0] && a.notesIn[0] != nullptr) return a.notesIn[0];
    return a.voiceNote;
}

// ilanaSynth's table choices for SUB SHAPE: Sine, PWM (square), Analog (saw).
int subTable (int shape) { return shape == 0 ? 8 : (shape == 1 ? 6 : 10); }

float colourSub (float wave, float colour)
{
    if (colour <= 0.0005f) return wave;
    const auto drive = 1.0f + 6.0f * colour;
    return std::tanh (wave * drive) / std::tanh (drive);
}

class SubModule : public Module
{
public:
    enum { pShape, pOctave, pColour, pLevel };
    void prepare (double sr) override { osc.setSampleRate (sr); reset(); }
    void warm (const float* params) override { Tables::warm (subTable ((int) params[pShape])); }
    void reset() override { osc.resetPhase (0.0); }
    void process (const ProcessArgs& a) override
    {
        float* L = a.audioOut[0][0];
        float* R = a.audioOut[0][1];
        const auto* table = Tables::get (subTable ((int) a.param (pShape)));
        if (table == nullptr) { std::fill_n (L, a.n, 0.0f); std::fill_n (R, a.n, 0.0f); return; }
        const auto* note = noteFor (a);
        const double hz = note != nullptr && note->note >= 0 ? note->hz : 130.8128;
        osc.setWavetable (table);
        osc.setFrequency (hz * std::exp2 ((a.param (pOctave) < 0.5f ? -12.0 : -24.0) / 12.0));
        osc.setFramePosition (0.0f);
        const float colour = a.param (pColour);
        for (int i = 0; i < a.n; ++i)
        {
            const float s = colourSub (osc.getNextSample (0.0), colour) * a.paramAt (pLevel, i) * 0.7071f;
            L[i] = s;
            R[i] = s;
        }
    }
private:
    WavetableOscillator osc;
};

class NoiseModule : public Module
{
public:
    enum { pType, pColour, pLevel };
    void seedVoice (int voice) override { random.setSeed (0x9015e + voice * 7919); }
    void prepare (double sr) override { sampleRate = sr; generator.prepare (sr); }
    void reset() override { generator.reset(); low = 0.0f; }
    void process (const ProcessArgs& a) override
    {
        float* L = a.audioOut[0][0];
        float* R = a.audioOut[0][1];
        const int type = std::clamp ((int) a.param (pType), 0, NoiseColours::count - 1);
        // COLOUR under 1: a one-pole low-pass (about 200 Hz at 0), part of the lost level made up.
        float coeff = 1.0f, gain = 1.0f;
        if (const float colour = a.param (pColour); colour < 0.999f)
        {
            const auto cutoff = std::min (0.45 * sampleRate, 200.0 * std::pow (100.0, (double) std::clamp (colour, 0.0f, 1.0f)));
            coeff = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * cutoff / sampleRate));
            gain = std::pow (coeff / (2.0f - coeff), -0.25f);
        }
        for (int i = 0; i < a.n; ++i)
        {
            float v = generator.process (type, random.nextFloat() * 2.0f - 1.0f) * a.paramAt (pLevel, i) * 0.5f;
            if (coeff < 1.0f)
            {
                low += coeff * (v - low);
                v = low * gain;
            }
            L[i] = v;
            R[i] = v;
        }
    }
private:
    double sampleRate = 48000.0;
    NoiseColours::Generator generator;
    float low = 0.0f;
    juce::Random random { 0x9015e };
};
// ilanaSynth's RING MOD: osc 1's signal times osc 2's, faded in by AMOUNT
// (in * (1 - amount + amount * mod)).
class RingModule : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs& a) override
    {
        const float* modL = a.audioIn[1][0];
        const float* modR = a.audioIn[1][1];
        for (int i = 0; i < a.n; ++i)
        {
            const float r = a.paramAt (0, i);
            const float m = 0.5f * (modL[i] + modR[i]);
            const float g = 1.0f - r + r * m;
            a.audioOut[0][0][i] = a.audioIn[0][0][i] * g;
            a.audioOut[0][1][i] = a.audioIn[0][1][i] * g;
        }
    }
};

// A mod route's shaping, as an ilanaSynth matrix slot does it (Mod::shape):
// POLARITY (the source's own range, 0..1, -1..1, 0..-1), CURVE, an optional
// drawn remap (data "curve:..."), and VIA: a second source scaling it 0..1.
// A drawn remap's table, shared by the voices (as LfoBox.cpp's shapes): the
// cache holds weak refs, each module keeps its recent ones alive (the audio
// thread holds a plain pointer), so a dragged curve's old tables are freed.
std::atomic<int> liveCurves { 0 }; // (tests)
struct CurveTable
{
    explicit CurveTable (const juce::String& text) : values (LfoCurve::tableSize + 1)
    {
        const auto curve = LfoCurve::fromString (text);
        for (int i = 0; i <= LfoCurve::tableSize; ++i) values[(size_t) i] = curve.valueAt ((double) i / LfoCurve::tableSize);
        ++liveCurves;
    }
    ~CurveTable() { --liveCurves; }
    JUCE_DECLARE_NON_COPYABLE (CurveTable)
    std::vector<float> values;
};

std::shared_ptr<const CurveTable> curveTableFor (const std::string& data)
{
    static std::mutex lock;
    static std::map<std::string, std::weak_ptr<const CurveTable>> cache;
    const std::lock_guard<std::mutex> guard (lock);
    if (auto it = cache.find (data); it != cache.end())
        if (auto live = it->second.lock()) return live;
    for (auto it = cache.begin(); it != cache.end();) // forget freed curves
        it = it->second.expired() ? cache.erase (it) : std::next (it);
    auto table = std::make_shared<const CurveTable> (juce::String (data).substring (6));
    cache[data] = table;
    return table;
}

class ModShaperModule : public Module
{
public:
    enum { pPolarity, pBipolarSource, pCurve, pViaBipolar };
    void prepare (double) override {}
    void setData (const std::string& data) override
    {
        if (data.rfind ("curve:", 0) != 0) { remap.store (nullptr); return; }
        auto table = curveTableFor (data);
        remap.store (&table->values);
        recent[recentNext++ % recent.size()] = std::move (table);
    }
    void process (const ProcessArgs& a) override
    {
        const int polarity = (int) a.param (pPolarity);
        const bool bipolarSource = a.param (pBipolarSource) > 0.5f;
        const float exponent = std::exp2 (a.param (pCurve) * 3.0f);
        const bool curved = a.param (pCurve) != 0.0f;
        const bool viaBipolar = a.param (pViaBipolar) > 0.5f;
        const auto* table = remap.load();
        for (int i = 0; i < a.n; ++i)
        {
            float value = a.modIn[0][i];
            const bool negative = polarity == 3;
            if ((polarity == 1 || negative) && bipolarSource) value = 0.5f * (value + 1.0f);
            else if (polarity == 2 && ! bipolarSource) value = 2.0f * value - 1.0f;
            if (curved) value = value >= 0.0f ? std::pow (value, exponent) : -std::pow (-value, exponent);
            if (table != nullptr)
            {
                const bool bipolar = polarity == 2 || (polarity == 0 && bipolarSource);
                const float x = std::clamp (bipolar ? 0.5f * (value + 1.0f) : value, 0.0f, 1.0f);
                const float pos = x * (float) LfoCurve::tableSize;
                const int idx = std::min ((int) pos, LfoCurve::tableSize - 1);
                const float y = (*table)[(size_t) idx] + ((*table)[(size_t) idx + 1] - (*table)[(size_t) idx]) * (pos - (float) idx);
                value = bipolar ? y : 0.5f * (y + 1.0f);
            }
            if (negative) value = -value;
            if (a.connected[1])
            {
                const float via = a.modIn[1][i];
                value *= std::clamp (viaBipolar ? 0.5f * (via + 1.0f) : via, 0.0f, 1.0f);
            }
            a.modOut[0][i] = value;
        }
    }
private:
    std::atomic<const std::vector<float>*> remap { nullptr };
    std::array<std::shared_ptr<const CurveTable>, 64> recent;
    unsigned recentNext = 0;
};
} // namespace

void addVoicePartKinds (std::vector<KindDef>& c)
{
    const PortDef notesIn { "notes", "Notes", PortType::Notes };
    {
        KindDef k; k.id = "sub"; k.name = "Sub"; k.category = "Oscillators";
        k.inputs = { notesIn };
        k.outputs = { { "out", "Out", PortType::Audio } };
        k.params = { choice ("shape", "Shape", { "Sine", "Square", "Saw" }, 0), choice ("octave", "Octave", { "-1", "-2" }, 0),
                     knob ("colour", "Colour", 0, 1, 0), knob ("level", "Level", 0, 1, 0.5f) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<SubModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "noise"; k.name = "Noise"; k.category = "Oscillators";
        k.inputs = { notesIn }; // (which voice group it plays in)
        k.outputs = { { "out", "Out", PortType::Audio } };
        std::vector<std::string> types;
        for (auto* n : NoiseColours::names) types.push_back (n);
        k.params = { choice ("type", "Colour", types, 0), knob ("colour", "Tone", 0, 1, 1), knob ("level", "Level", 0, 1, 0.5f) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<NoiseModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "ring"; k.name = "Ring Mod"; k.category = "Shapers";
        k.inputs = { { "in", "In", PortType::Audio }, { "mod", "Mod", PortType::Audio } };
        k.outputs = { { "out", "Out", PortType::Audio } };
        k.params = { knob ("amount", "Amount", 0, 1, 1) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<RingModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "mod_shaper"; k.name = "Mod Shaper"; k.category = "Modulators";
        k.inputs = { { "in", "In", PortType::Mod }, { "via", "Via", PortType::Mod } };
        k.outputs = { { "out", "Out", PortType::Mod } };
        k.params = { choice ("polarity", "Polarity", { "Natural", "Unipolar", "Bipolar", "Negative" }, 0),
                     choice ("source", "Source", { "0..1", "-1..1" }, 0), knob ("curve", "Curve", -1, 1, 0),
                     choice ("via_range", "Via", { "0..1", "-1..1" }, 0) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<ModShaperModule>(); };
        c.push_back (k);
    }
}
int numModCurveTables() { return liveCurves.load(); }
} // namespace ilm
