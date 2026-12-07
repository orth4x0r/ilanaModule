// ilanaModule: the FM and MSEG boxes (step 1, slice 3).
//
// FM: six sine operators on ilanaSynth's FM routings (dsp/FmAlgorithms.h: the
// nine BASIC ones and the seven DX7 ones), operator n modulating the lower
// ones as the grid draws it. A modulator's LEVEL is its depth (1 = two cycles
// of phase, about the DX7's top index), a carrier's is its loudness. Every
// level is a knob, so an ENV or LFO cable on an operator's level is that
// operator's envelope.
//
// MSEG: ilanaSynth's four-point MSEG (dsp/Mseg.h): levels, segment times,
// rate, loop; restarts on a new note.
#include "Module.h"

#include "dsp/FmAlgorithms.h"
#include "dsp/Mseg.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ilm
{
namespace
{
const NoteInfo* noteOn (const ProcessArgs& a, int port)
{
    if (port >= 0 && a.connected[port] && a.notesIn[port] != nullptr) return a.notesIn[port];
    return a.voiceNote;
}

ParamDef makeKnob (std::string id, std::string name, float mn, float mx, float def, bool log = false)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.logScale = log;
    return p;
}

ParamDef makeChoice (std::string id, std::string name, std::vector<std::string> choices, int def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = 0; p.max = (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}

constexpr int numOps = 6;

class FmModule final : public Module
{
public:
    enum { pAlgo, pOct, pSemi, pFine, pFeedback, pLevel, pRatio0, pLevel0 = pRatio0 + numOps };

    void prepare (double sr) override { sampleRate = sr; reset(); }
    void reset() override
    {
        phase.fill (0.0);
        out.fill (0.0f);
        fbHistory = { 0.0f, 0.0f };
    }

    void process (const ProcessArgs& a) override
    {
        const auto& algorithms = FmAlgorithms::all();
        const auto& algo = algorithms[(size_t) std::clamp ((int) a.param (pAlgo), 0, (int) algorithms.size() - 1)];
        const int ops = std::min (algo.numOperators, numOps);

        const auto* note = noteOn (a, 0);
        if (note != nullptr && note->started)
            reset(); // key sync, as a DX7 starts its operators
        const double baseHz = note != nullptr && note->note >= 0 ? note->hz : 130.8128;
        const double pitch = baseHz * std::pow (2.0, a.param (pOct) + a.param (pSemi) / 12.0 + a.param (pFine) / 1200.0);

        std::array<double, numOps> inc {};
        for (int k = 0; k < ops; ++k)
            inc[(size_t) k] = pitch * a.param (pRatio0 + k) / sampleRate;

        std::array<bool, numOps> carrier {};
        for (const int c : algo.carriers)
            if (c < numOps) carrier[(size_t) c] = true;
        const float carrierGain = 1.0f / std::sqrt ((float) std::max<size_t> (1, algo.carriers.size()));

        float* L = a.audioOut[0][0];
        float* R = a.audioOut[0][1];
        for (int i = 0; i < a.n; ++i)
        {
            std::array<double, numOps> pm {};
            float mix = 0.0f;
            // Routes always run from a higher operator to a lower one: the
            // highest is worked out first, so each sample is the operators' own.
            for (int k = ops - 1; k >= 0; --k)
            {
                double mod = pm[(size_t) k];
                if (k == algo.feedbackOperator)
                    mod += 0.5 * (double) a.paramAt (pFeedback, i) * 0.5 * (double) (fbHistory[0] + fbHistory[1]);
                const float s = (float) std::sin (juce::MathConstants<double>::twoPi * (phase[(size_t) k] + mod));
                out[(size_t) k] = s;
                if (k == algo.feedbackOperator)
                {
                    fbHistory[1] = fbHistory[0];
                    fbHistory[0] = s;
                }
                const float level = a.paramAt (pLevel0 + k, i);
                for (const auto& route : algo.routes)
                    if (route.first == k && route.second < numOps)
                        pm[(size_t) route.second] += 2.0 * (double) (level * s);
                if (carrier[(size_t) k])
                    mix += level * s;
                phase[(size_t) k] += inc[(size_t) k];
                phase[(size_t) k] -= std::floor (phase[(size_t) k]);
            }
            const float v = mix * carrierGain * a.paramAt (pLevel, i);
            L[i] = v;
            R[i] = v;
        }
    }

private:
    double sampleRate = 48000.0;
    std::array<double, numOps> phase {};
    std::array<float, numOps> out {};
    std::array<float, 2> fbHistory {};
};

class MsegModule final : public Module
{
public:
    enum { pLevel0, pTime0 = pLevel0 + Mseg::numPoints, pRate = pTime0 + Mseg::numPoints, pLoop, pRetrig };

    void prepare (double sr) override { mseg.prepare (sr); mseg.reset(); }
    void reset() override { mseg.reset(); }
    void process (const ProcessArgs& a) override
    {
        float levels[Mseg::numPoints], times[Mseg::numPoints];
        for (int k = 0; k < Mseg::numPoints; ++k)
        {
            levels[k] = a.param (pLevel0 + k);
            times[k] = a.param (pTime0 + k);
        }
        mseg.setParams (levels, times, a.param (pRate), a.param (pLoop) > 0.5f);
        const auto* note = noteOn (a, 0);
        if (a.param (pRetrig) > 0.5f && note != nullptr && note->started)
            mseg.reset();
        float* o = a.modOut[0];
        for (int i = 0; i < a.n; ++i)
            o[i] = mseg.getNextValue();
    }

private:
    Mseg mseg;
};
} // namespace

void addSynthKinds (std::vector<KindDef>& c)
{
    const PortDef notesIn { "notes", "Notes", PortType::Notes };
    {
        KindDef k; k.id = "fm"; k.name = "FM"; k.category = "Oscillators";
        k.inputs = { notesIn };
        k.outputs = { { "out", "Out", PortType::Audio } };
        std::vector<std::string> names;
        for (const auto& algo : FmAlgorithms::all()) names.emplace_back (algo.name);
        k.params = { makeChoice ("algorithm", "Algorithm", names, 0), makeKnob ("oct", "Octave", -4, 4, 0),
                     makeKnob ("semi", "Semi", -12, 12, 0), makeKnob ("fine", "Fine", -100, 100, 0),
                     makeKnob ("feedback", "Feedback", 0, 1, 0), makeKnob ("level", "Level", 0, 1, 0.7f) };
        k.params[1].kind = k.params[2].kind = ParamKind::Choice;
        for (int v = -4; v <= 4; ++v) k.params[1].choices.push_back (std::to_string (v));
        for (int v = -12; v <= 12; ++v) k.params[2].choices.push_back (std::to_string (v));
        k.params[3].unit = "ct";
        for (int op = 0; op < numOps; ++op)
            k.params.push_back (makeKnob ("ratio" + std::to_string (op + 1), "Ratio " + std::to_string (op + 1), 0.25f, 16.0f, 1.0f, true));
        for (int op = 0; op < numOps; ++op)
            k.params.push_back (makeKnob ("level" + std::to_string (op + 1), "Level " + std::to_string (op + 1), 0, 1, op == 0 ? 1.0f : 0.3f));
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<FmModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "mseg"; k.name = "MSEG"; k.category = "Modulators";
        k.inputs = { notesIn };
        k.outputs = { { "out", "Out", PortType::Mod } };
        const float levels[Mseg::numPoints] { 0.0f, 1.0f, 0.0f, -1.0f };
        for (int p = 0; p < Mseg::numPoints; ++p)
            k.params.push_back (makeKnob ("level" + std::to_string (p + 1), "Level " + std::to_string (p + 1), -1, 1, levels[p]));
        for (int p = 0; p < Mseg::numPoints; ++p)
            k.params.push_back (makeKnob ("time" + std::to_string (p + 1), "Time " + std::to_string (p + 1), 0.01f, 1, 0.25f));
        k.params.push_back (makeKnob ("rate", "Rate", 0.01f, 40.0f, 1.0f, true));
        k.params.back().unit = "Hz";
        ParamDef loop; loop.id = "loop"; loop.name = "Loop"; loop.kind = ParamKind::Toggle; loop.def = 1;
        ParamDef retrig; retrig.id = "retrig"; retrig.name = "Retrigger"; retrig.kind = ParamKind::Toggle; retrig.def = 1;
        k.params.push_back (loop);
        k.params.push_back (retrig);
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<MsegModule>(); };
        c.push_back (k);
    }
}
} // namespace ilm
