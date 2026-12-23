// The LFO box: ilanaSynth's LFO with every shape (the 16 classic ones,
// Steps, Draw and Curve, and the 14 simulated shapes of M8.1), SMOOTH,
// output B, tempo sync, key tracking and the sim triggers. The shape math
// is ilanaSynth's own (dsp/LfoShape.h, dsp/LfoSim.h, dsp/LfoCurve.h).
#include "Module.h"

#include "dsp/LfoCurve.h"
#include "dsp/LfoShape.h"
#include "dsp/LfoSim.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <array>
#include <map>
#include <memory>
#include <mutex>

namespace ilm
{
namespace
{
constexpr double syncBeats[] { 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 0.75, 0.375 };
constexpr int drawSteps = 64;

// A Draw or Curve shape's table, parsed once per distinct text. The cache
// holds weak refs; each LFO keeps its recent tables alive (the audio thread
// holds a plain pointer), so dropped shapes are freed.
struct ShapeTable
{
    bool curve = false;
    std::vector<float> values; // Draw: 64 points; Curve: LfoCurve::tableSize
};

std::shared_ptr<const ShapeTable> shapeTableFor (const std::string& data)
{
    static std::mutex lock;
    static std::map<std::string, std::weak_ptr<const ShapeTable>> cache;
    if (data.empty()) return nullptr;
    const std::lock_guard<std::mutex> guard (lock);
    if (auto it = cache.find (data); it != cache.end())
    {
        if (auto live = it->second.lock()) return live;
        cache.erase (it);
    }
    for (auto it = cache.begin(); it != cache.end();) // forget freed shapes
        it = it->second.expired() ? cache.erase (it) : std::next (it);
    auto t = std::make_shared<ShapeTable>();
    const juce::String text (data);
    if (text.startsWith ("curve:"))
    {
        t->curve = true;
        const auto curve = LfoCurve::fromString (text.fromFirstOccurrenceOf ("curve:", false, false));
        float table[LfoCurve::tableSize] {};
        curve.renderTable (table);
        t->values.assign (table, table + LfoCurve::tableSize);
    }
    else if (text.startsWith ("draw:"))
    {
        juce::StringArray parts;
        parts.addTokens (text.fromFirstOccurrenceOf ("draw:", false, false), ",", "");
        t->values.assign (drawSteps, 0.0f);
        for (int i = 0; i < drawSteps && i < parts.size(); ++i)
            t->values[(size_t) i] = juce::jlimit (-1.0f, 1.0f, parts[i].getFloatValue());
    }
    else return nullptr;
    std::shared_ptr<const ShapeTable> out = std::move (t);
    cache[data] = out;
    return out;
}

float tableValue (const std::vector<float>& t, double phase)
{
    const int size = (int) t.size();
    const double position = (phase - std::floor (phase)) * size;
    const int index = (int) position % size;
    const int next = (index + 1) % size;
    const float frac = (float) (position - std::floor (position));
    return t[(size_t) index] + (t[(size_t) next] - t[(size_t) index]) * frac;
}

class LfoModule : public Module
{
public:
    enum { pRate, pShape, pRetrig, pPhase, pSync, pDiv, pSmooth, pPhysA, pPhysB, pKick,
           pP1, pP2, pP3, pP4, pP5, pP6, pAxis, pTrigger, pLoop, pSeed, pStereo, pKey, pStep1 };

    void seedVoice (int voice) override { random.setSeed (0x1e7 + voice * 7919); }
    void prepare (double sr) override { sampleRate = sr; sim.sampleRate = sr; reset(); }
    void reset() override
    {
        phase = 0.0;
        held = random.nextFloat() * 2.0f - 1.0f; // (S&H's first step is a step too, as in ilanaSynth)
        chaos.reset (random);
        sim.restart();
        smoother.reset();
        lastShape = -1;
        beatIndex = -1;
    }
    void setData (const std::string& data) override
    {
        // Keep the last few tables alive: the audio thread may still be reading the old one.
        auto t = shapeTableFor (data);
        table.store (t.get(), std::memory_order_release);
        recent[recentNext++ % recent.size()] = std::move (t);
    }

    void process (const ProcessArgs& a) override
    {
        const auto* note = a.voiceNote;
        if (a.connected != nullptr && a.connected[0] && a.notesIn[0] != nullptr) note = a.notesIn[0];
        const bool started = note != nullptr && note->started;
        const int shape = std::clamp ((int) a.param (pShape), 0, (int) LfoSimShapes::End - 1);
        if (shape != lastShape)
        {
            if (LfoShapes::isPhysics (shape)) chaos.resetPhysics (shape, a.param (pPhysA));
            lastShape = shape;
        }

        LfoSimSettings s;
        s.shape = shape;
        for (int k = 0; k < LfoSimInfo::numParams; ++k) s.p[(size_t) k] = a.param (pP1 + k);
        s.axis = (int) a.param (pAxis);
        s.loop = a.param (pLoop) > 0.5f;
        s.seed = (int) a.param (pSeed);
        s.stereo = a.param (pStereo);
        const bool simShape = LfoSimShapes::isSim (shape);

        if (a.param (pRetrig) > 0.5f && started)
        {
            phase = a.param (pPhase);
            if (LfoShapes::isPhysics (shape)) chaos.resetPhysics (shape, a.param (pPhysA));
            smoother.reset();
        }
        // Sim triggers: each note (TRIGGER Note) or each beat division (Beat).
        const int trigger = (int) a.param (pTrigger);
        if (simShape)
        {
            if (trigger == 0 && started)
            {
                sim.trigger (s, ++seedCounter * 7919u);
                if (shape == LfoSimShapes::Pendulum && a.param (pKick) > 0.5f) sim.trigger (s, seedCounter, true, note->velocity);
            }
            else if (trigger == 2)
            {
                const double beats = syncBeats[std::clamp ((int) a.param (pDiv), 0, 10)];
                const long long idx = (long long) std::floor (a.beat / beats);
                if (beatIndex >= 0 && idx != beatIndex) sim.trigger (s, ++seedCounter * 7919u);
                beatIndex = idx;
            }
        }
        else if (started && LfoShapes::isPhysics (shape) && a.param (pKick) > 0.5f)
            chaos.kick (note->velocity);

        const auto* shapeTable = table.load (std::memory_order_acquire);
        float steps[16];
        for (int k = 0; k < 16; ++k) steps[k] = a.param (pStep1 + k);
        const bool stateful = LfoShapes::isStateful (shape);
        const bool keyTrack = a.param (pKey) > 0.5f && note != nullptr && note->note >= 0;

        float* out = a.modOut[0];
        float* outB = a.modOut[1];
        for (int i = 0; i < a.n; ++i)
        {
            double rate = a.paramAt (pRate, i);
            if (a.param (pSync) > 0.5f) rate = a.bpm / 60.0 / syncBeats[std::clamp ((int) a.param (pDiv), 0, 10)];
            // KEY: 4 Hz plays at the note's pitch (ilanaSynth's key tracked LFO).
            if (keyTrack) rate *= note->hz / 4.0;
            const double inc = std::min (0.45, rate / sampleRate);
            const float smoothK = LfoSmoother::coefficientFor (a.param (pSmooth), inc * sampleRate, sampleRate);
            float va = 0.0f, vb = 0.0f;
            if (simShape)
            {
                sim.next (s, inc, va, vb);
            }
            else
            {
                if (shape == LfoShapes::Chaos) chaos.advance (inc);
                else if (LfoShapes::isPhysics (shape)) chaos.advancePhysics (shape, inc, a.param (pPhysA), a.param (pPhysB));
                auto valueAt = [&] (double ph) -> float
                {
                    if (shape == LfoShapes::Steps) return steps[std::clamp ((int) ((ph - std::floor (ph)) * 16.0), 0, 15)];
                    if (shape == LfoShapes::SampleHold) return held;
                    if (shape == LfoShapes::Draw || shape == LfoShapes::Curve)
                        return shapeTable != nullptr && shapeTable->curve == (shape == LfoShapes::Curve) ? tableValue (shapeTable->values, ph)
                                                                                                         : lfoShapeValue (0, ph);
                    if (stateful) return chaos.value (shape, ph);
                    return lfoShapeValue (shape, ph);
                };
                va = valueAt (phase);
                // B: a quarter cycle on for the periodic shapes (S&H and the stateful ones: A).
                vb = ! stateful && shape != LfoShapes::SampleHold ? valueAt (phase + 0.25) : va;
                const double next = phase + inc;
                if (next >= 1.0)
                {
                    held = random.nextFloat() * 2.0f - 1.0f;
                    if (stateful && ! LfoShapes::isPhysics (shape)) chaos.onCycle (shape, random);
                }
                phase = next - std::floor (next);
            }
            if (smoothK < 1.0f) smoother.process (va, vb, smoothK);
            out[i] = va;
            if (outB != nullptr) outB[i] = vb;
        }
    }

private:
    double sampleRate = 48000.0, phase = 0.0;
    float held = 0.0f;
    int lastShape = -1;
    long long beatIndex = -1;
    std::uint32_t seedCounter = 0;
    LfoChaos chaos;
    LfoSim sim;
    LfoSmoother smoother;
    std::atomic<const ShapeTable*> table { nullptr };
    std::array<std::shared_ptr<const ShapeTable>, 64> recent;
    unsigned recentNext = 0;
    juce::Random random { 0x1e7 }; // its own generator (ilanaSynth's randomness rule)
};

// ------------------------------------------------------------------ Drift
// ilanaSynth's DRIFT: each note's slow "analog" pitch wander. A random walk
// (a new target about 15 times a second, a slew of about 0.17 s), stepped
// every 16 samples as the voice does; OUT is the walk times AMOUNT, -1..1,
// which ilanaSynth plays as a quarter of a semitone.
class DriftModule final : public Module
{
public:
    void prepare (double rate) override { sr = rate; }
    void reset() override { value = target = 0.0f; count = 0; }
    void process (const ProcessArgs& a) override
    {
        float* out = a.modOut[0];
        const double steps = 16.0 * 3000.0 / sr;
        const float threshold = (float) (1.0 - 0.005 * steps), slew = (float) (1.0 - std::pow (0.998, steps));
        for (int i = 0; i < a.n; ++i)
        {
            if (count == 0)
            {
                if (random.nextFloat() > threshold) target = random.nextFloat() * 2.0f - 1.0f;
                value += (target - value) * slew;
            }
            count = (count + 1) % 16;
            out[i] = value * std::clamp (a.paramAt (0, i), 0.0f, 1.0f);
        }
    }
private:
    double sr = 48000.0;
    float value = 0.0f, target = 0.0f;
    int count = 0;
    juce::Random random;
};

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
    p.min = 0; p.max = (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}
ParamDef toggle (std::string id, std::string name, bool def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Toggle; p.min = 0; p.max = 1; p.def = def ? 1.0f : 0.0f;
    return p;
}
} // namespace

// A Draw or Curve shape's table for the split LFO's Shape part (empty when
// the data is neither).
std::vector<float> lfoTableValues (const std::string& data, bool& curve)
{
    const auto hold = shapeTableFor (data);
    const auto* t = hold.get();
    curve = t != nullptr && t->curve;
    return t != nullptr ? t->values : std::vector<float> {};
}

std::vector<std::string> lfoShapeNames()
{
    return { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "S&H", "Draw", "Steps", "Curve",
             "Smooth Random", "Drunk", "Chaos (classic)", "Bounce (classic)", "Pendulum (classic)",
             "Spring (classic)", "Friction (classic)",
             "Random S&H", "Sine Random", "Perlin", "Drunk Walk",
             "Lorenz", "Rossler", "Duffing", "Logistic Map", "Henon Map", "Double Pendulum",
             "Bounce", "Pendulum", "Spring", "Friction" };
}

void addLfoKind (std::vector<KindDef>& c)
{
    KindDef k; k.id = "lfo"; k.name = "LFO"; k.category = "Modulators";
    k.inputs = { { "notes", "Notes", PortType::Notes } };
    k.outputs = { { "out", "Out", PortType::Mod }, { "out_b", "Out B", PortType::Mod } };
    k.params = { knob ("rate", "Rate", 0.01f, 50, 1, "Hz", true), choice ("shape", "Shape", lfoShapeNames(), 0),
                 toggle ("retrig", "Retrigger", true), knob ("phase", "Phase", 0, 1, 0),
                 // Appended (ilanaSynth's LFO).
                 toggle ("sync", "Sync", false),
                 choice ("div", "Division", { "1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/4T", "1/8T", "1/16T", "1/8D", "1/16D" }, 2),
                 knob ("smooth", "Smooth", 0, 1, 0), knob ("phys_a", "Physics A", 0, 1, 0.5f), knob ("phys_b", "Physics B", 0, 1, 0.5f),
                 toggle ("kick", "Kick", false) };
    for (int p = 1; p <= LfoSimInfo::numParams; ++p) k.params.push_back (knob ("p" + std::to_string (p), "Param " + std::to_string (p), 0, 1, 0.5f));
    k.params.push_back (choice ("axis", "Output", { "X", "Y", "Z", "Mix" }, 0));
    k.params.push_back (choice ("trigger", "Trigger", { "Note", "Free", "Beat" }, 0));
    k.params.push_back (toggle ("loop", "Loop", false));
    k.params.push_back (knob ("seed", "Seed", 0, 999, 0));
    k.params.back().kind = ParamKind::Choice;
    for (int s = 0; s <= 999; ++s) k.params.back().choices.push_back (s == 0 ? "Free" : std::to_string (s));
    k.params.push_back (knob ("stereo", "Stereo", 0, 1, 0));
    k.params.push_back (toggle ("key", "Key Track", false));
    for (int s = 0; s < 16; ++s)
        k.params.push_back (knob ("step" + std::to_string (s + 1), "Step " + std::to_string (s + 1), -1, 1,
                                  (float) std::sin (juce::MathConstants<double>::twoPi * s / 16.0)));
    k.runMode = RunMode::OnceDefault;
    k.create = [] { return std::make_unique<LfoModule>(); };
    c.push_back (k);

    KindDef d; d.id = "drift"; d.name = "Drift"; d.category = "Modulators";
    d.outputs = { { "out", "Out", PortType::Mod } };
    d.params = { knob ("amount", "Amount", 0, 1, 0.5f) };
    d.sections = { { "DRIFT", { "amount" } } };
    d.runMode = RunMode::PerNoteDefault;
    d.create = [] { return std::make_unique<DriftModule>(); };
    c.push_back (d);
}
} // namespace ilm
