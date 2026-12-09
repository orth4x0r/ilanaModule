// ilanaModule parity: the VECTOR pad (ilanaSynth's vector synthesis). A ONCE
// modulator: the hand position (X, Y), or a trip round an 8-point PATH with
// the hand as its offset, plus a slow DRIFT, mixes up to six oscillators on
// the corners of a shape (dsp/VectorShape.h, equal power). OSC 1-6 put out
// each oscillator's gain (1 for an oscillator on no corner, as ilanaSynth
// leaves it), to scale it through a VCA; X and Y the point played.
#include "Module.h"

#include "dsp/Evolve.h"
#include "dsp/VectorShape.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ilm
{
namespace
{
constexpr int numPoints = 8;
const double divBeats[] { 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 0.75, 0.375 };

enum { pX, pY, pShape, pA, pB, pC, pD, pE, pF, pPath, pRate, pSync, pDiv, pDrift, pDriftRate, pPx1, pPy1 = pPx1 + numPoints };

class VectorModule final : public Module
{
public:
    void prepare (double) override { reset(); }
    void reset() override { phase = 0.0; drift.reset(); }
    void process (const ProcessArgs& a) override
    {
        const double seconds = (double) a.n / a.sampleRate;
        float x = a.param (pX), y = a.param (pY);
        if (a.param (pPath) > 0.5f)
        {
            const double rate = a.param (pSync) > 0.5f ? (a.bpm / 60.0) / divBeats[std::clamp ((int) a.param (pDiv), 0, 10)]
                                                      : (double) a.param (pRate);
            phase = std::fmod (phase + seconds * rate, 1.0);
            // Synced and playing: locked to the host beat (end of this step).
            if (a.param (pSync) > 0.5f && a.playing)
            {
                const double cycles = (a.beat + seconds * a.bpm / 60.0) / divBeats[std::clamp ((int) a.param (pDiv), 0, 10)];
                phase = cycles - std::floor (cycles);
            }
            const auto p = pointOnPath (a, phase);
            x = p.x + (x - 0.5f);
            y = p.y + (y - 0.5f);
        }
        if (const float amount = a.param (pDrift); amount > 0.0f)
        {
            const float rate = a.param (pDriftRate);
            drift.advance (seconds, { amount * 0.5f, amount * 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
                           { rate, rate * 1.37f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f });
            x += drift.offset (0);
            y += drift.offset (1);
        }
        VectorShape::Point pos { std::clamp (x, 0.0f, 1.0f), std::clamp (y, 0.0f, 1.0f) };
        const int shape = std::clamp ((int) std::lround (a.param (pShape)), 0, VectorShape::numShapes - 1);
        if (shape != VectorShape::square) pos = VectorShape::clamp (shape, pos);
        const auto weights = VectorShape::gains (shape, pos);
        std::array<float, 6> power {}, gain {};
        std::array<bool, 6> used {};
        for (int c = 0; c < VectorShape::cornerCount (shape); ++c)
        {
            const int osc = std::clamp ((int) a.param (pA + c), 0, 5);
            power[(size_t) osc] += weights[(size_t) c] * weights[(size_t) c];
            used[(size_t) osc] = true;
        }
        for (int o = 0; o < 6; ++o)
        {
            gain[(size_t) o] = used[(size_t) o] ? std::sqrt (power[(size_t) o]) : 1.0f;
            // (A ramp from the last step's gain: no zipper on a moving path.)
            float* out = a.modOut[o];
            const float from = started ? last[(size_t) o] : gain[(size_t) o];
            for (int i = 0; i < a.n; ++i) out[i] = from + (gain[(size_t) o] - from) * (float) (i + 1) / (float) a.n;
            last[(size_t) o] = gain[(size_t) o];
        }
        std::fill_n (a.modOut[6], a.n, pos.x);
        std::fill_n (a.modOut[7], a.n, pos.y);
        started = true;
    }

private:
    static VectorShape::Point pointOnPath (const ProcessArgs& a, double ph)
    {
        std::array<VectorShape::Point, numPoints> pts {};
        for (int i = 0; i < numPoints; ++i) pts[(size_t) i] = { a.param (pPx1 + i), a.param (pPy1 + i) };
        std::array<float, numPoints> lengths {};
        float total = 0.0f;
        for (int i = 0; i < numPoints; ++i)
        {
            const auto& p = pts[(size_t) i];
            const auto& q = pts[(size_t) ((i + 1) % numPoints)];
            lengths[(size_t) i] = std::hypot (q.x - p.x, q.y - p.y);
            total += lengths[(size_t) i];
        }
        if (total <= 1.0e-6f) return pts[0];
        float remaining = (float) (ph - std::floor (ph)) * total;
        for (int i = 0; i < numPoints; ++i)
        {
            if (remaining <= lengths[(size_t) i] || i == numPoints - 1)
            {
                const float t = lengths[(size_t) i] > 0.0f ? std::clamp (remaining / lengths[(size_t) i], 0.0f, 1.0f) : 0.0f;
                const auto& p = pts[(size_t) i];
                const auto& q = pts[(size_t) ((i + 1) % numPoints)];
                return { p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t };
            }
            remaining -= lengths[(size_t) i];
        }
        return pts[0];
    }

    double phase = 0.0;
    MacroEvolve drift;
    std::array<float, 6> last {};
    bool started = false;
};

ParamDef vknob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {}, float skew = 1.0f)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit); p.skew = skew;
    return p;
}
ParamDef vchoice (std::string id, std::string name, std::vector<std::string> choices, int def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = 0.0f; p.max = (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}
} // namespace

void addVectorKind (std::vector<KindDef>& c)
{
    KindDef k; k.id = "vector"; k.name = "Vector"; k.category = "Modulators";
    for (int o = 1; o <= 6; ++o) k.outputs.push_back ({ "osc" + std::to_string (o), "Osc " + std::to_string (o), PortType::Mod });
    k.outputs.push_back ({ "x", "X", PortType::Mod });
    k.outputs.push_back ({ "y", "Y", PortType::Mod });
    const std::vector<std::string> oscs { "OSC 1", "OSC 2", "OSC 3", "OSC 4", "OSC 5", "OSC 6" };
    std::vector<std::string> shapes;
    for (const auto* n : VectorShape::names) shapes.push_back (n);
    k.params = { vknob ("x", "X", 0, 1, 0.5f), vknob ("y", "Y", 0, 1, 0.5f), vchoice ("shape", "Shape", shapes, VectorShape::square),
                 vchoice ("a", "Corner A", oscs, 0), vchoice ("b", "Corner B", oscs, 1), vchoice ("c", "Corner C", oscs, 2),
                 vchoice ("d", "Corner D", oscs, 3), vchoice ("e", "Corner E", oscs, 4), vchoice ("f", "Corner F", oscs, 5),
                 vchoice ("path", "Path", { "Off", "On" }, 0), vknob ("rate", "Path Rate", 0.01f, 10, 0.2f, "Hz", 0.3f),
                 vchoice ("sync", "Sync", { "Off", "On" }, 0),
                 vchoice ("div", "Division", { "1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/4T", "1/8T", "1/16T", "1/8D", "1/16D" }, 0),
                 vknob ("drift", "Drift", 0, 1, 0), vknob ("drift_rate", "Drift Rate", 0.01f, 2, 0.1f, "Hz", 0.4f) };
    for (int p = 1; p <= numPoints; ++p)
        k.params.push_back (vknob ("px" + std::to_string (p), "Path X" + std::to_string (p), 0, 1,
                                   (float) (0.5 + 0.35 * std::cos (6.283185307179586 * (p - 1) / numPoints))));
    for (int p = 1; p <= numPoints; ++p)
        k.params.push_back (vknob ("py" + std::to_string (p), "Path Y" + std::to_string (p), 0, 1,
                                   (float) (0.5 + 0.35 * std::sin (6.283185307179586 * (p - 1) / numPoints))));
    std::vector<std::string> xs, ys;
    for (int p = 1; p <= numPoints; ++p) { xs.push_back ("px" + std::to_string (p)); ys.push_back ("py" + std::to_string (p)); }
    k.sections = { { "PAD", { "x", "y", "shape" } }, { "CORNERS", { "a", "b", "c", "d", "e", "f" } },
                   { "PATH", { "path", "rate", "sync", "div" } }, { "DRIFT", { "drift", "drift_rate" } },
                   { "PATH X", xs }, { "PATH Y", ys } };
    k.runMode = RunMode::OnceOnly;
    k.create = [] { return std::make_unique<VectorModule>(); };
    c.push_back (k);
}
} // namespace ilm
