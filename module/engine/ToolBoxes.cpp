// ilanaModule step 1, slice 5: the toolbox. Small parts for building your own
// things out of cables (the plan's list): math, crossfade, sample and hold,
// slew, quantizer, logic, comparator, a raw delay line, a one-sample delay and
// the 1-pole and SVF filter cores. The note splitter is Notes In's key range
// (two Notes In boxes with different ranges split the keyboard).
//
// Mod signals here are plain numbers: an LFO's -1..1, an envelope's 0..1,
// Notes In's Key ((note - 60) / 60, so 1/60 per semitone).
#include "Module.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ilm
{
namespace
{
ParamDef tknob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {}, bool log = false)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit); p.logScale = log;
    return p;
}

ParamDef tchoice (std::string id, std::string name, std::vector<std::string> choices, int def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = 0; p.max = (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}

constexpr float twoPi = 6.283185307179586f;

// An input, or the knob standing in for it when nothing is cabled in.
inline float inOr (const ProcessArgs& a, int port, int param, int i)
{
    return a.connected[port] ? a.modIn[port][i] : a.paramAt (param, i);
}

// ------------------------------------------------------------------ Math
class MathModule final : public Module
{
public:
    enum { pOp, pB, pGain, pOffset };
    void prepare (double) override {}
    void process (const ProcessArgs& a) override
    {
        const int op = (int) a.param (pOp);
        for (int i = 0; i < a.n; ++i)
        {
            const float x = a.modIn[0][i], y = inOr (a, 1, pB, i);
            float r = 0.0f;
            switch (op)
            {
                case 0: r = x + y; break;
                case 1: r = x - y; break;
                case 2: r = x * y; break;
                case 3: r = std::min (x, y); break;
                case 4: r = std::max (x, y); break;
                case 5: r = std::abs (x); break;
                case 6: r = -x; break;
                default: r = (x + 1.0f) * 0.5f; break; // bipolar to unipolar
            }
            a.modOut[0][i] = r * a.paramAt (pGain, i) + a.paramAt (pOffset, i);
        }
    }
};

// ------------------------------------------------------------- Crossfade
class XfadeModule final : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs& a) override
    {
        const bool power = (int) a.param (1) == 1;
        for (int i = 0; i < a.n; ++i)
        {
            const float m = std::clamp (a.paramAt (0, i), 0.0f, 1.0f);
            float ga = 1.0f - m, gb = m;
            if (power) { ga = std::cos (m * twoPi * 0.25f); gb = std::sin (m * twoPi * 0.25f); }
            for (int c = 0; c < 2; ++c)
                a.audioOut[0][c][i] = a.audioIn[0][c][i] * ga + a.audioIn[1][c][i] * gb;
        }
    }
};

// ------------------------------------------------------ Sample and hold
// Takes the input on a trigger's rising edge (past 0.5); with no trigger
// cabled in, on each new note.
class SampleHoldModule final : public Module
{
public:
    void prepare (double) override {}
    void reset() override { held = 0.0f; high = false; }
    void process (const ProcessArgs& a) override
    {
        const bool noteTrig = ! a.connected[1] && a.voiceNote != nullptr && a.voiceNote->started;
        for (int i = 0; i < a.n; ++i)
        {
            bool take = noteTrig && i == 0;
            if (a.connected[1])
            {
                const float t = a.modIn[1][i];
                const bool now = high ? t > 0.45f : t > 0.5f;
                take = now && ! high;
                high = now;
            }
            if (take) held = a.modIn[0][i];
            a.modOut[0][i] = held;
        }
    }
private:
    float held = 0.0f;
    bool high = false;
};

// ------------------------------------------------------------------ Slew
class SlewModule final : public Module
{
public:
    void prepare (double s) override { sr = (float) s; }
    void reset() override { y = 0.0f; }
    void process (const ProcessArgs& a) override
    {
        const float up = coef (a.param (0)), down = coef (a.param (1));
        for (int i = 0; i < a.n; ++i)
        {
            const float x = a.modIn[0][i];
            y += (x - y) * (x > y ? up : down);
            a.modOut[0][i] = y;
        }
    }
private:
    float coef (float seconds) const { return 1.0f - std::exp (-1.0f / (std::max (seconds, 1.0e-5f) * sr)); }
    float sr = 48000.0f, y = 0.0f;
};

// ------------------------------------------------------------- Quantizer
// In Key units (1/60 per semitone, so Notes In's Key and a sequencer's line
// up): snaps to the nearest note of the scale from ROOT.
const std::array<std::array<bool, 12>, 8> scales {{
    {{ 1,1,1,1,1,1,1,1,1,1,1,1 }}, // chromatic
    {{ 1,0,1,0,1,1,0,1,0,1,0,1 }}, // major
    {{ 1,0,1,1,0,1,0,1,1,0,1,0 }}, // minor
    {{ 1,0,1,1,0,1,0,1,0,1,1,0 }}, // dorian
    {{ 1,1,0,1,0,1,0,1,1,0,1,0 }}, // phrygian
    {{ 1,0,1,0,1,0,0,1,0,1,0,0 }}, // major pentatonic
    {{ 1,0,0,1,0,1,0,1,0,0,1,0 }}, // minor pentatonic
    {{ 1,0,1,1,0,1,0,1,1,0,0,1 }}, // harmonic minor
}};

class QuantizeModule final : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs& a) override
    {
        const auto& scale = scales[(size_t) std::clamp ((int) a.param (0), 0, (int) scales.size() - 1)];
        const int root = (int) a.param (1);
        for (int i = 0; i < a.n; ++i)
        {
            const float st = a.modIn[0][i] * 60.0f;
            const int base = (int) std::floor (st);
            int best = base;
            float bestDist = 1.0e9f;
            for (int d = -6; d <= 7; ++d)
            {
                const int cand = base + d;
                if (! scale[(size_t) (((cand - root) % 12 + 12) % 12)]) continue;
                const float dist = std::abs ((float) cand - st);
                if (dist < bestDist) { bestDist = dist; best = cand; }
            }
            a.modOut[0][i] = (float) best / 60.0f;
        }
    }
};

// ----------------------------------------------------------------- Logic
class LogicModule final : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs& a) override
    {
        const int op = (int) a.param (0);
        for (int i = 0; i < a.n; ++i)
        {
            const float th = a.paramAt (1, i);
            const bool x = a.modIn[0][i] > th, y = a.modIn[1][i] > th;
            bool r = false;
            switch (op)
            {
                case 0: r = x && y; break;
                case 1: r = x || y; break;
                case 2: r = x != y; break;
                case 3: r = ! (x && y); break;
                default: r = ! x; break;
            }
            a.modOut[0][i] = r ? 1.0f : 0.0f;
        }
    }
};

// ------------------------------------------------------------ Comparator
class CompareModule final : public Module
{
public:
    void prepare (double) override {}
    void reset() override { high = false; }
    void process (const ProcessArgs& a) override
    {
        for (int i = 0; i < a.n; ++i)
        {
            const float x = a.modIn[0][i], y = inOr (a, 1, 0, i), hyst = a.paramAt (1, i);
            high = high ? x > y - hyst : x > y + hyst;
            a.modOut[0][i] = high ? 1.0f : 0.0f;
        }
    }
private:
    bool high = false;
};

// ------------------------------------------------------------ Delay line
// A raw delay line (up to 2 s, linear read, feedback): the part to build
// combs, flangers and Karplus loops from. Not the FX Delay.
class DelayLineModule final : public Module
{
public:
    void prepare (double s) override
    {
        sr = (float) s;
        size = (int) (s * 2.0) + 4;
        for (auto& b : buf) b.assign ((size_t) size, 0.0f);
        write = 0;
    }
    void reset() override { for (auto& b : buf) std::fill (b.begin(), b.end(), 0.0f); }
    void process (const ProcessArgs& a) override
    {
        for (int i = 0; i < a.n; ++i)
        {
            const float d = std::clamp (a.paramAt (0, i) * 0.001f * sr, 1.0f, (float) (size - 3));
            const float fb = std::clamp (a.paramAt (1, i), -0.99f, 0.99f), mix = a.paramAt (2, i);
            // Whole samples and fraction apart: a float read position near
            // the buffer's end has no fraction left (2 s = 96000 samples).
            const int whole = (int) d;
            const float back = d - (float) whole; // read this far before r0
            int r0 = write - whole;
            if (r0 < 0) r0 += size;
            const int r1 = r0 > 0 ? r0 - 1 : size - 1;
            const float frac = back;
            for (int c = 0; c < 2; ++c)
            {
                auto& b = buf[(size_t) c];
                const float wet = b[(size_t) r0] + (b[(size_t) r1] - b[(size_t) r0]) * frac;
                const float x = a.audioIn[0][c][i];
                const float fed = x + wet * fb;
                b[(size_t) write] = std::isfinite (fed) ? fed : 0.0f; // a NaN/inf must not circulate
                a.audioOut[0][c][i] = x * (1.0f - mix) + wet * mix;
            }
            if (++write >= size) write = 0;
        }
    }
private:
    std::array<std::vector<float>, 2> buf;
    float sr = 48000.0f;
    int size = 0, write = 0;
};

// ------------------------------------------------------- One-sample delay
class UnitDelayModule final : public Module
{
public:
    void prepare (double) override {}
    void reset() override { last = { 0.0f, 0.0f }; }
    void process (const ProcessArgs& a) override
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < a.n; ++i)
            {
                const float x = a.audioIn[0][c][i];
                a.audioOut[0][c][i] = last[(size_t) c];
                last[(size_t) c] = x;
            }
    }
private:
    std::array<float, 2> last {};
};

// --------------------------------------------------------------- 1-pole
// ----------------------------------------------------------- DC Block
// ilanaSynth's DC blocker: a 5 Hz one-pole high-pass (y = x - x1 + p * y1),
// which it runs before and after its effects.
class DcBlockModule final : public Module
{
public:
    void prepare (double s) override { pole = (float) std::exp (-(double) twoPi * 5.0 / std::max (1.0, s)); reset(); }
    void reset() override { x1 = { 0.0f, 0.0f }; y1 = { 0.0f, 0.0f }; }
    void process (const ProcessArgs& a) override
    {
        for (int c = 0; c < 2; ++c)
        {
            float x = x1[(size_t) c], y = y1[(size_t) c];
            for (int i = 0; i < a.n; ++i)
            {
                const float in = a.audioIn[0][c][i];
                y = in - x + pole * y;
                x = in;
                a.audioOut[0][c][i] = y;
            }
            x1[(size_t) c] = std::isfinite (x) ? x : 0.0f;
            y1[(size_t) c] = std::isfinite (y) && std::abs (y) > 1.0e-20f ? y : 0.0f;
        }
    }
private:
    float pole = 0.9993f;
    std::array<float, 2> x1 {}, y1 {};
};

// ----------------------------------------------------------- Loop Guard
// ilanaSynth's FX patcher loop guard: a limiter with a 0 dBFS ceiling (the
// CEILING knob), instant attack and a 200 ms release, its gain set every 16
// samples and glided there, a clip catching the rest. Put it in a feedback
// loop so the loop holds at the ceiling instead of growing.
class LoopGuardModule final : public Module
{
public:
    void prepare (double s) override { release = (float) std::exp (-16.0 / (0.2 * std::max (1.0, s))); reset(); }
    void reset() override { envelope = 0.0f; gain = 1.0f; }
    void process (const ProcessArgs& a) override
    {
        const float ceiling = juce::Decibels::decibelsToGain (a.param (0));
        for (int c = 0; c < 2; ++c) std::copy_n (a.audioIn[0][c], a.n, a.audioOut[0][c]);
        for (int from = 0; from < a.n; from += 16)
        {
            const int n = std::min (16, a.n - from);
            float peak = 0.0f;
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < n; ++i)
                {
                    float& x = a.audioOut[0][c][from + i];
                    if (! std::isfinite (x)) x = x == x ? std::copysign (ceiling, x) : 0.0f;
                    peak = std::max (peak, std::abs (x));
                }
            // (Under the ceiling with nothing held: the envelope just follows the peak.)
            if (peak <= ceiling && envelope <= ceiling && gain == 1.0f) { envelope = peak; continue; }
            envelope = std::max (peak, envelope * release);
            const float target = envelope > ceiling ? ceiling / envelope : 1.0f;
            if (target == 1.0f && gain == 1.0f) continue;
            const float step = (target - gain) / (float) n;
            for (int c = 0; c < 2; ++c)
            {
                float g = gain;
                for (int i = 0; i < n; ++i)
                {
                    g += step;
                    float& x = a.audioOut[0][c][from + i];
                    x = std::clamp (x * g, -ceiling, ceiling);
                }
            }
            gain = target;
        }
    }
private:
    float release = 0.998f, envelope = 0.0f, gain = 1.0f;
};

class OnePoleModule final : public Module
{
public:
    void prepare (double s) override { sr = (float) s; }
    void reset() override { z = { 0.0f, 0.0f }; }
    void process (const ProcessArgs& a) override
    {
        const bool high = (int) a.param (0) == 1;
        for (int i = 0; i < a.n; ++i)
        {
            const float fc = std::clamp (a.paramAt (1, i), 5.0f, 0.45f * sr);
            const float g = std::tan (0.5f * twoPi * fc / sr), k = g / (1.0f + g);
            for (int c = 0; c < 2; ++c)
            {
                const float x = a.audioIn[0][c][i];
                const float v = (x - z[(size_t) c]) * k, lp = v + z[(size_t) c];
                z[(size_t) c] = lp + v;
                a.audioOut[0][c][i] = high ? x - lp : lp;
            }
        }
        for (auto& v : z) if (! std::isfinite (v)) v = 0.0f; // don't latch NaN/inf
    }
private:
    float sr = 48000.0f;
    std::array<float, 2> z {};
};

// ------------------------------------------------------------------ SVF
// The trapezoidal state-variable core (Simper): low, band, high and notch at
// once, for building your own filters.
class SvfModule final : public Module
{
public:
    void prepare (double s) override { sr = (float) s; }
    void reset() override { ic1 = ic2 = { 0.0f, 0.0f }; }
    void process (const ProcessArgs& a) override
    {
        for (int i = 0; i < a.n; ++i)
        {
            const float fc = std::clamp (a.paramAt (0, i), 5.0f, 0.45f * sr);
            const float res = std::clamp (a.paramAt (1, i), 0.0f, 1.0f);
            const float g = std::tan (0.5f * twoPi * fc / sr), k = 2.0f - 1.98f * res;
            const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
            for (int c = 0; c < 2; ++c)
            {
                const auto ch = (size_t) c;
                const float v0 = a.audioIn[0][c][i];
                const float v3 = v0 - ic2[ch];
                const float v1 = a1 * ic1[ch] + a2 * v3, v2 = ic2[ch] + a2 * ic1[ch] + a3 * v3;
                ic1[ch] = 2.0f * v1 - ic1[ch];
                ic2[ch] = 2.0f * v2 - ic2[ch];
                const float hp = v0 - k * v1 - v2;
                a.audioOut[0][c][i] = v2;
                a.audioOut[1][c][i] = v1;
                a.audioOut[2][c][i] = hp;
                a.audioOut[3][c][i] = v2 + hp;
            }
        }
        for (size_t c = 0; c < 2; ++c) // don't latch NaN/inf
            if (! std::isfinite (ic1[c]) || ! std::isfinite (ic2[c])) ic1[c] = ic2[c] = 0.0f;
    }
private:
    float sr = 48000.0f;
    std::array<float, 2> ic1 {}, ic2 {};
};
} // namespace

void addToolKinds (std::vector<KindDef>& c)
{
    const PortDef modA { "a", "A", PortType::Mod }, modB { "b", "B", PortType::Mod };
    const PortDef modIn { "in", "In", PortType::Mod }, modOut { "out", "Out", PortType::Mod };
    const PortDef audioIn { "in", "In", PortType::Audio }, audioOut { "out", "Out", PortType::Audio };
    auto add = [&c] (KindDef k, const char* group, RunMode mode)
    {
        k.category = "Toolbox";
        k.group = group;
        k.runMode = mode;
        c.push_back (std::move (k));
    };
    {
        KindDef k; k.id = "math"; k.name = "Math";
        k.inputs = { modA, modB }; k.outputs = { modOut };
        k.params = { tchoice ("op", "Op", { "A + B", "A - B", "A x B", "Min", "Max", "|A|", "-A", "A to 0..1" }, 0),
                     tknob ("b", "B", -1, 1, 0), tknob ("gain", "Gain", -2, 2, 1), tknob ("offset", "Offset", -1, 1, 0) };
        k.create = [] { return std::make_unique<MathModule>(); };
        add (k, "MATH", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "xfade"; k.name = "Crossfade";
        k.inputs = { { "a", "A", PortType::Audio }, { "b", "B", PortType::Audio } }; k.outputs = { audioOut };
        k.params = { tknob ("mix", "Mix", 0, 1, 0.5f), tchoice ("law", "Law", { "Linear", "Equal power" }, 1) };
        k.create = [] { return std::make_unique<XfadeModule>(); };
        add (k, "MATH", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "quantize"; k.name = "Quantizer";
        k.inputs = { modIn }; k.outputs = { modOut };
        k.params = { tchoice ("scale", "Scale", { "Chromatic", "Major", "Minor", "Dorian", "Phrygian", "Major penta", "Minor penta", "Harmonic minor" }, 2),
                     tchoice ("root", "Root", { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0) };
        k.create = [] { return std::make_unique<QuantizeModule>(); };
        add (k, "MATH", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "sh"; k.name = "Sample & Hold";
        k.inputs = { modIn, { "trig", "Trigger", PortType::Mod } }; k.outputs = { modOut };
        k.create = [] { return std::make_unique<SampleHoldModule>(); };
        add (k, "TIME", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "slew"; k.name = "Slew";
        k.inputs = { modIn }; k.outputs = { modOut };
        k.params = { tknob ("rise", "Rise", 0.0001f, 10, 0.05f, "s", true), tknob ("fall", "Fall", 0.0001f, 10, 0.05f, "s", true) };
        k.create = [] { return std::make_unique<SlewModule>(); };
        add (k, "TIME", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "delay_line"; k.name = "Delay Line";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.params = { tknob ("time", "Time", 0.1f, 2000, 10, "ms", true), tknob ("feedback", "Feedback", -0.99f, 0.99f, 0),
                     tknob ("mix", "Mix", 0, 1, 1) };
        k.create = [] { return std::make_unique<DelayLineModule>(); };
        add (k, "TIME", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "z1"; k.name = "1-Sample Delay";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.create = [] { return std::make_unique<UnitDelayModule>(); };
        add (k, "TIME", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "logic"; k.name = "Logic";
        k.inputs = { modA, modB }; k.outputs = { modOut };
        k.params = { tchoice ("op", "Op", { "AND", "OR", "XOR", "NAND", "NOT A" }, 0), tknob ("threshold", "Threshold", -1, 1, 0.5f) };
        k.create = [] { return std::make_unique<LogicModule>(); };
        add (k, "LOGIC", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "compare"; k.name = "Comparator";
        k.inputs = { modA, modB }; k.outputs = { modOut };
        k.params = { tknob ("b", "B", -1, 1, 0), tknob ("hysteresis", "Hysteresis", 0, 0.5f, 0.01f) };
        k.create = [] { return std::make_unique<CompareModule>(); };
        add (k, "LOGIC", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "onepole"; k.name = "1-Pole";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.params = { tchoice ("mode", "Mode", { "Low", "High" }, 0), tknob ("cutoff", "Cutoff", 20, 20000, 1000, "Hz", true) };
        k.create = [] { return std::make_unique<OnePoleModule>(); };
        add (k, "FILTER CORES", RunMode::PerNoteDefault);
    }
    {
        KindDef k; k.id = "dc_block"; k.name = "DC Block";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.create = [] { return std::make_unique<DcBlockModule>(); };
        add (k, "FILTER CORES", RunMode::OnceDefault);
    }
    {
        KindDef k; k.id = "loop_guard"; k.name = "Loop Guard";
        k.inputs = { audioIn }; k.outputs = { audioOut };
        k.params = { tknob ("ceiling", "Ceiling", -24, 6, 0, "dB") };
        k.create = [] { return std::make_unique<LoopGuardModule>(); };
        add (k, "FILTER CORES", RunMode::OnceDefault);
    }
    {
        KindDef k; k.id = "svf"; k.name = "SVF";
        k.inputs = { audioIn };
        k.outputs = { { "low", "Low", PortType::Audio }, { "band", "Band", PortType::Audio },
                      { "high", "High", PortType::Audio }, { "notch", "Notch", PortType::Audio } };
        k.params = { tknob ("cutoff", "Cutoff", 20, 20000, 1000, "Hz", true), tknob ("reso", "Resonance", 0, 1, 0.3f) };
        k.create = [] { return std::make_unique<SvfModule>(); };
        add (k, "FILTER CORES", RunMode::PerNoteDefault);
    }
}
} // namespace ilm
