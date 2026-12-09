// ilanaModule roadmap step 3: ENV, LFO, MSEG, WEST and the Sequencer split
// open into parts that run compiled (see Split.h).
//
// ENV: a chain of Stages. Each stage starts on a note, on key up, or when the
// stage before it ends (its END into this one's GO); idle it passes its IN
// through, running it ramps (or holds) from where its IN stood to its LEVEL,
// then holds there. The last stage that has started speaks. A DAHDSR is five
// stages: Delay, Attack, Hold, Decay (to the sustain level), Release (on key
// up). A Key Up stage keeps its voice sounding until it ends, as the
// Envelope box does.
//
// LFO and MSEG: a Clock (rate or tempo sync, retrigger, one shot) gives a
// phase 0..1 any Shape reads: the LFO's shapes (with SMOOTH and output B) or
// the MSEG's breakpoints. Any phase works: a Math part can bend it first.
//
// WEST: the Folder (ilanaSynth's 4x oversampled antiderivative wavefolder),
// the Vactrol (the LED cell: strike, OPEN, CONTROL, its slow fall) and the
// Low-Pass Gate the vactrol's level opens.
//
// SEQUENCER: a Step Clock on the beat (steps, rate, swing, gate), Steps (a
// pitch per step) and Chance (DENSITY); their gate and pitch play notes
// through a CV to Notes box (a voice group of its own, as the Sequencer).
#include "Split.h"
#include "SplitHelpers.h"

#include "dsp/LfoShape.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ilm
{
std::vector<float> lfoTableValues (const std::string& data, bool& curve); // LfoBox.cpp
std::vector<std::string> lfoShapeNames();                                 // LfoBox.cpp

using namespace splitgen;

namespace
{
constexpr double syncBeats[] { 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 0.75, 0.375 };
constexpr double stepBeats[] { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };

ParamDef pchoice (std::string id, std::string name, std::vector<std::string> choices, int def)
{
    ParamDef p = pknob (std::move (id), std::move (name), 0.0f, (float) choices.size() - 1.0f, (float) def);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    return p;
}

ParamDef ptoggle (std::string id, std::string name, bool def)
{
    ParamDef p = pknob (std::move (id), std::move (name), 0, 1, def ? 1.0f : 0.0f);
    p.kind = ParamKind::Toggle;
    return p;
}

std::string table (const std::vector<double>& values)
{
    std::string e = "waveform{";
    for (size_t i = 0; i < values.size(); ++i)
    {
        auto v = num (values[i]);
        if (v[0] == '(') v = v.substr (1, v.size() - 2); // a waveform takes plain numbers
        e += (i ? ", " : "") + v;
    }
    return e + "}";
}

// The note's edges: on (a note starts, or the gate rises), off (the gate falls).
std::string noteOn (PartGen& g)
{
    return g.def ("on", "(" + g.start + " > 0.5) | ((" + g.gate + " > 0.5) & (" + g.gate + "' <= 0.5))");
}
std::string noteOff (PartGen& g)
{
    return g.def ("off", "(" + g.gate + " <= 0.5) & (" + g.gate + "' > 0.5)");
}
std::string rising (const std::string& x) { return "((" + x + " > 0.5) & ((" + x + ")' <= 0.5))"; }

// ------------------------------------------------------------------ ENV
// Stage: knobs mode (Ramp / Hold), start (Go / Note On / Key Up), time,
// level, curve, key rate. TensionAdsr's stages exactly: a ramp is at least a
// sample long and lands on its level on its last sample; a hold of 0 takes
// no time (the next stage starts on the same sample).
void stagePart (PartGen& g)
{
    const auto& k = g.knob;
    const auto on = noteOn (g), off = noteOff (g);
    const auto go = g.def ("go", rising (g.in[2][0]));
    const auto hold = g.def ("hold", "int(" + k[0] + " + 0.5) == 1");
    const auto mode = g.def ("start", "int(" + k[1] + " + 0.5)");
    const auto st = g.def ("st", selectN (mode, { go, on, off }));
    const auto tm = g.def ("tm", "max(0.0, " + k[2] + ") * pow(2.0, 0.0 - " + k[5] + " * (" + g.key + " - 60.0) / 12.0)");
    const auto len = g.def ("len", "select2(" + hold + ", max(1.0, " + tm + " * SR), " + tm + " * SR)");
    const auto last = g.def ("last", "ceil(" + len + ")");
    const auto n = g.def ("n", "(\\(np).(select2(" + st + ", select2(" + on + ", select2(np > 0.0, 0.0, np + 1.0), 0.0), 1.0))) ~ _");
    const auto src = g.def ("src", "select2(" + mode + " == 0, (" + g.in[1][0] + ")', " + g.in[1][0] + ")");
    const auto v0 = g.def ("v0", "(\\(vp).(select2(" + st + ", vp, " + src + "))) ~ _");
    const auto lvl = g.def ("lvl", k[3]);
    const auto kr = g.def ("kr", "0.0 - " + clampExpr (k[4], -1.0, 1.0) + " * 5.0");
    const auto flat = g.def ("flat", "abs(" + kr + ") < 0.000000000001");
    const auto den = g.def ("den", "select2(" + flat + ", exp(" + kr + ") - 1.0, 1.0)");
    g.defs.push_back (g.name + "_shp(q) = select2(" + flat + ", (exp(" + kr + " * q) - 1.0) / " + den + ", q);");
    const auto q = g.def ("q", "min(1.0, " + n + " / " + len + ")");
    const auto ramp = g.def ("ramp", "select2(" + n + " >= " + len + ", select2(" + lvl + " >= " + v0 + ", " + lvl + " + (" + v0 + " - " + lvl + ") * "
                                         + g.name + "_shp(1.0 - " + q + "), " + v0 + " + (" + lvl + " - " + v0 + ") * " + g.name + "_shp(" + q + ")), " + lvl + ")");
    const auto own = g.def ("own", "select2(" + hold + ", " + ramp + ", " + lvl + ")");
    const auto ended = g.def ("ended", n + " >= " + last + " + 1.0");
    const auto next = g.def ("next", "float(" + ended + " & (" + st + " | (1 - (" + ended + ")')))");
    g.out = { { "select2(" + n + " > 0.0, " + g.in[1][0] + ", " + own + ")" }, { next } };
    g.active = "select2(" + mode + " == 2, 0.0, select2(" + n + " > 0.0, " + g.gate + ", float(" + n + " <= " + last + ")))";
}

// Velocity: how much the note's velocity scales what comes in (the Envelope box's VELOCITY).
void envVelocityPart (PartGen& g)
{
    g.out = { { g.in[1][0] + " * (1.0 - " + g.knob[0] + " + " + g.knob[0] + " * " + g.velocity + ")" } };
}

// ---------------------------------------------------------------- CLOCK
// The phase the box's LFO and MSEG keep: it reads at the phase, then moves
// on by this sample's rate (wrapping, or stopping at 1 in ONE SHOT).
// Knobs: rate, sync, division, phase (where a reset starts), retrigger,
// key track, one shot. Out: PHASE, CYCLE (1 as it wraps), RESTART (1 as it
// resets: a note with RETRIGGER on, or RESET rising).
void clockPart (PartGen& g)
{
    const auto& k = g.knob;
    std::vector<std::string> beats;
    for (double b : syncBeats) beats.push_back (num (b));
    const auto rate = g.def ("rate", "select2(" + k[1] + " > 0.5, " + k[0] + ", " + g.bpm + " / 60.0 / " + selectN (k[2], beats) + ")"
                                         + " * select2(" + k[5] + " > 0.5, 1.0, " + g.freq + " / 4.0)");
    const auto inc = g.def ("inc", "min(0.45, max(0.0, " + rate + ") / SR)");
    const auto rst = g.def ("rst", "((" + k[4] + " > 0.5) & (" + g.start + " > 0.5)) | " + rising (g.in[1][0]));
    const auto sv = g.def ("sv", "wrap(" + k[3] + ")");
    g.defs.push_back (g.name + "_adv(p) = select2(" + k[6] + " > 0.5, wrap(p + " + inc + "), min(1.0, p + " + inc + "));");
    const auto s = g.def ("s", "(\\(sp).(" + g.name + "_adv(select2(" + rst + ", sp, " + sv + ")))) ~ _");
    const auto ph = g.def ("ph", "select2(" + rst + ", " + s + "', " + sv + ")");
    g.out = { { ph }, { "float((" + ph + " < (" + ph + ")') & (" + rst + " == 0))" }, { "float(" + rst + ")" } };
}

// The LFO's shapes on a phase: Sine, Triangle, Saw Up, Saw Down, Square,
// S&H (a new random value each cycle), Steps, Table (the box's Draw or
// Curve, kept in the part's data). B reads OFFSET further on. SMOOTH glides
// both by the clock's own rate (read from the phase's steps), starting over
// at a RESET (the Clock's RESTART: a retrigger).
void shapePart (PartGen& g)
{
    const auto& k = g.knob; // shape, offset, smooth, step1..16
    const auto ph = g.def ("ph", g.in[0][0]);
    std::vector<std::string> steps;
    for (int s = 0; s < 16; ++s) steps.push_back (k[(size_t) (3 + s)]);
    bool curve = false;
    const auto values = lfoTableValues (g.data, curve);
    std::string tableRead = "sin(TWOPI * wrap(x))";
    if (! values.empty())
    {
        std::vector<double> v (values.begin(), values.end());
        const int size = (int) v.size();
        g.defs.push_back (g.name + "_tab(i) = (" + table (v) + ", int(i)) : rdtable;");
        tableRead = "(\\(pos).(" + g.name + "_tab(int(pos) % " + std::to_string (size) + ") + (" + g.name + "_tab((int(pos) + 1) % " + std::to_string (size)
                    + ") - " + g.name + "_tab(int(pos) % " + std::to_string (size) + ")) * (pos - floor(pos))))(wrap(x) * " + num (size) + ")";
    }
    // S&H: a new value at each wrap of the phase (from a generator of its own).
    const auto rnd = g.def ("rnd", "(+(12345) : *(1103515245)) ~ _");
    const auto wrapped = g.def ("wrapped", "(" + ph + " < (" + ph + ")')");
    const auto held = g.def ("held", "(\\(hp).(select2(" + wrapped + ", hp, float(" + rnd + ") / 2147483648.0))) ~ _");
    g.defs.push_back (g.name + "_at(x) = " + selectN (k[0], { "sin(TWOPI * wrap(x))", "1.0 - 4.0 * abs(wrap(x) - 0.5)", "2.0 * wrap(x) - 1.0",
                                                                  "1.0 - 2.0 * wrap(x)", "select2(wrap(x) < 0.5, -1.0, 1.0)", held,
                                                                  selectN ("min(15.0, max(0.0, floor(wrap(x) * 16.0)))", steps), tableRead }) + ";");
    const auto a = g.def ("a", g.name + "_at(" + ph + ")");
    const auto b = g.def ("b", "select2(int(" + k[0] + " + 0.5) == 5, " + g.name + "_at(" + ph + " + " + k[1] + "), " + a + ")");
    // SMOOTH (LfoSmoother): a glide of SMOOTH cycles (at most 4 s); off at 0.
    const auto inc = g.def ("inc", "min(0.45, wrap(" + ph + " - (" + ph + ")'))");
    const auto sec = g.def ("sec", "min(4.0, " + k[2] + " / max(0.01, " + inc + " * SR))");
    const auto coef = g.def ("coef", "select2(" + k[2] + " <= 0.0, 1.0 - exp(-1.0 / max(1.0, " + sec + " * SR)), 1.0)");
    const auto first = g.def ("first", "(1 - (1 : mem)) | (" + g.in[1][0] + " > 0.5)"); // and at a RESET (the clock's restart)
    g.defs.push_back (g.name + "_sm(x) = (\\(y).(select2(" + first + ", y + (x - y) * " + coef + ", x))) ~ _;");
    g.out = { { g.name + "_sm(" + a + ")" }, { g.name + "_sm(" + b + ")" } };
}

// The MSEG's breakpoints on a phase: four levels joined by straight lines,
// each segment TIME long (the four times share the cycle); LOOP BACK runs
// the last segment back to the first level.
void breakpointsPart (PartGen& g)
{
    const auto& k = g.knob; // level1..4, time1..4, loop back
    const auto ph = g.def ("ph", g.in[0][0]);
    std::vector<std::string> lv, t;
    for (int i = 0; i < 4; ++i)
    {
        lv.push_back (g.def ("l" + std::to_string (i), clampExpr (k[(size_t) i], -1.0, 1.0)));
        t.push_back (g.def ("t" + std::to_string (i), "max(0.01, " + k[(size_t) (4 + i)] + ")"));
    }
    const auto total = g.def ("total", t[0] + " + " + t[1] + " + " + t[2] + " + " + t[3]);
    std::vector<std::string> d, c;
    std::string cum = "0.0";
    for (int i = 0; i < 4; ++i)
    {
        d.push_back (g.def ("d" + std::to_string (i), t[(size_t) i] + " / " + total));
        c.push_back (g.def ("c" + std::to_string (i), cum));
        cum = c.back() + " + " + d.back();
    }
    auto seg = [&] (int i)
    {
        const auto to = i < 3 ? lv[(size_t) i + 1] : "select2(" + k[8] + " > 0.5, " + lv[0] + ", " + lv[3] + ")";
        const auto local = "select2(" + d[(size_t) i] + " > 0.0001, 0.0, (" + ph + " - " + c[(size_t) i] + ") / " + d[(size_t) i] + ")";
        return lv[(size_t) i] + " + (" + to + " - " + lv[(size_t) i] + ") * " + clampExpr (local, 0.0, 1.0);
    };
    std::string e = seg (3);
    for (int i = 2; i >= 0; --i) e = "select2(" + ph + " < " + c[(size_t) i] + " + " + d[(size_t) i] + ", " + e + ", " + seg (i) + ")";
    g.out = { { e } };
}

// ----------------------------------------------------------------- WEST
// The fold's FIR (Wavefolder::firTaps): 32 taps, 4 phases of 8.
const std::array<double, 32>& foldTaps()
{
    static const auto taps = []
    {
        std::array<float, 32> t {};
        double sum = 0.0;
        for (int i = 0; i < 32; ++i)
        {
            const double m = (double) i - 31 * 0.5;
            const double x = 3.141592653589793 * m / 4.0 * 0.9;
            const double sinc = std::abs (m) < 1.0e-9 ? 1.0 : std::sin (x) / x;
            const double w = 0.42 - 0.5 * std::cos (6.283185307179586 * i / 31) + 0.08 * std::cos (2.0 * 6.283185307179586 * i / 31);
            t[(size_t) i] = (float) (sinc * w);
            sum += sinc * w;
        }
        std::array<double, 32> out {};
        for (int i = 0; i < 32; ++i) out[(size_t) i] = (double) (float) ((double) t[(size_t) i] / sum);
        return out;
    }();
    return taps;
}

// Folder: knobs fold, symmetry, stages. Four times oversampled, each stage
// antiderivative-antialiased (its own last input carried across samples),
// then a 5 Hz-ish DC block, as the box's StereoWavefolder.
void folderPart (PartGen& g)
{
    const auto& k = g.knob;
    const auto& taps = foldTaps();
    const auto gain = g.def ("gain", "0.35 + 11.65 * " + k[0] + " * " + k[0]);
    const auto makeUp = g.def ("makeup", "1.0 / sin(0.5 * PI * min(1.0, " + gain + "))");
    const auto bias = g.def ("bias", "0.5 * " + k[1]);
    const auto stages = g.def ("stages", "int(max(1.0, min(4.0, " + k[2] + ")) + 0.5)");
    const auto stretch = g.def ("stretch", "1.0 + 0.35 * " + gain + " / float(" + stages + ")");
    g.defs.push_back (g.name + "_y(x, l) = select2(abs(x - l) < 0.00001, (cos(0.5 * PI * l) - cos(0.5 * PI * x)) / (0.5 * PI * select2(abs(x - l) < 0.00001, x - l, 1.0)), sin(0.5 * PI * 0.5 * (x + l)));");
    std::vector<std::string> outs;
    for (int c = 0; c < 2; ++c)
    {
        const auto in = g.def ("in" + std::to_string (c), g.in[0][(size_t) c]);
        const std::string cs = std::to_string (c);
        std::vector<std::string> x (4);
        for (int p = 0; p < 4; ++p)
        {
            std::string sum = "0.0";
            for (int t = 0; t < 8; ++t) sum += " + " + num (taps[(size_t) (t * 4 + p)]) + " * " + (t == 0 ? in : in + "@" + std::to_string (t));
            x[(size_t) p] = g.def ("x" + cs + "_0_" + std::to_string (p), "(" + sum + ") * 4.0 * " + gain + " + " + bias);
        }
        std::vector<std::vector<std::string>> ys; // per stage, its 4 outputs (unstretched)
        for (int s = 0; s < 4; ++s)
        {
            std::vector<std::string> y (4);
            for (int p = 0; p < 4; ++p)
            {
                const auto last = p == 0 ? "(" + x[3] + ")'" : x[(size_t) p - 1];
                y[(size_t) p] = g.def ("y" + cs + "_" + std::to_string (s) + "_" + std::to_string (p), g.name + "_y(" + x[(size_t) p] + ", " + last + ")");
            }
            ys.push_back (y);
            if (s < 3)
                for (int p = 0; p < 4; ++p)
                    x[(size_t) p] = g.def ("x" + cs + "_" + std::to_string (s + 1) + "_" + std::to_string (p), y[(size_t) p] + " * " + stretch);
        }
        std::vector<std::string> folded (4);
        for (int p = 0; p < 4; ++p)
            folded[(size_t) p] = g.def ("f" + cs + "_" + std::to_string (p),
                                        selectN (stages + " - 1", { ys[0][(size_t) p], ys[1][(size_t) p], ys[2][(size_t) p], ys[3][(size_t) p] }) + " * " + makeUp);
        std::string down = "0.0";
        for (int t = 0; t < 32; ++t)
        {
            const auto& f = folded[(size_t) (3 - t % 4)];
            down += " + " + num (taps[(size_t) t]) + " * " + (t < 4 ? f : f + "@" + std::to_string (t / 4));
        }
        const auto y = g.def ("down" + cs, down);
        outs.push_back (g.def ("dc" + cs, "(\\(yp).(" + y + " - " + y + "' + 0.9995 * yp)) ~ _"));
    }
    g.out = { outs };
}

// Vactrol: the LED cell. Knobs decay, strike, open. Lit by OPEN plus a
// strike on each note (velocity, 10 ms) or, with a cable in CONTROL, by
// that; rises in 12 ms, falls slower the darker it gets (WestCoastTuning).
void vactrolPart (PartGen& g)
{
    const auto& k = g.knob;
    const auto cnt = g.def ("cnt", "(\\(cp).(select2(" + g.start + " > 0.5, select2(cp > 0.0, 0.0, cp + 1.0), 1.0))) ~ _");
    const auto sv = g.def ("sv", "(\\(vp).(select2(" + g.start + " > 0.5, vp, " + g.velocity + "))) ~ _");
    const auto struck = g.def ("struck", "(" + cnt + " >= 1.0) & (" + cnt + " <= max(1.0, floor(" + num ((double) 0.01f) + " * SR)))");
    const auto control = g.def ("control", k[2] + " + 2.0 * " + k[1] + " * select2(" + std::string (g.connected[1] ? "1" : "0") + ", select2(" + struck + ", 0.0, " + sv + "), " + g.in[1][0] + ")");
    const auto target = g.def ("target", clampExpr (control, 0.0, 2.0));
    const auto decay = g.def ("decay", clampExpr (k[0], 0.05f, 8.0));
    // (WestCoastTuning's numbers are floats: the same roundings here.)
    g.defs.push_back (g.name + "_sec(c) = select2(" + target + " > c, " + num ((double) 0.2f) + " * " + decay + " * (1.0 + 6.5 * (1.0 - c)) * (1.0 + 6.5 * (1.0 - c)) / (4.25 * 4.25), "
                      + num ((double) 0.012f) + ");");
    // Vactrol::process: the step is worked out again only when the time
    // changes and (the direction turned, or 8 samples went by).
    g.defs.push_back (g.name + "_loop(c, st, cd, lr, ls) = c2, st2, cd2, lr2, ls2 with { r = float(" + target + " > c); sec = " + g.name + "_sec(c);"
                      " re = (sec != ls) & ((r != lr) | (cd <= 0.0)); st2 = select2(re, st, 1.0 - exp(-1.0 / (max(0.0001, sec) * SR)));"
                      " cd2 = select2(re, cd, 8.0) - 1.0; lr2 = select2(re, lr, r); ls2 = select2(re, ls, sec);"
                      " c2 = max(0.0, min(1.0, c + (" + target + " - c) * st2)); };");
    const auto cond = g.def ("cond", g.name + "_loop ~ (_, _, _, _, _) : (_, !, !, !, !)");
    g.out = { { cond } };
}

// Low-Pass Gate: knobs mode (Combo, Low-pass, VCA), resonance. LEVEL (the
// vactrol's) opens the cutoff (30 Hz..18 kHz on its square root) and, in
// Combo and VCA, the gain (level^2.8).
void lpgPart (PartGen& g)
{
    const auto& k = g.knob;
    const auto c = g.def ("c", clampExpr (g.in[1][0], 0.0, 1.0));
    // LowPassGate::updateCoefficients: exact on the way up; on the way down
    // worked out every 8 samples and run on in between along the last slope.
    // (lc carries the last conductance + 1: it starts at "none", -1.)
    g.defs.push_back (g.name + "_gc(x) = tan(PI * min(30.0 * pow(2.0, sqrt(x) * " + num (std::log2 (18000.0 / 30.0)) + "), SR * 0.45) / SR);");
    g.defs.push_back (g.name + "_gn(x) = select2(x > 0.0, 0.0, pow(2.0, " + num ((double) 2.8f) + " * log(x) / log(2.0)));");
    g.defs.push_back (g.name + "_coef(gp, np, g0, n0, gs, ns, cd, age, lc1) = go, no, g0o, n0o, gso, nso, cdo, ageo, lco with {"
                      " a1 = age + 1.0; lc = lc1 - 1.0; run = cd > 0.0; same = (" + c + " == lc); fresh = (run == 0) & (same == 0);"
                      " exact = (" + c + " > lc) | (lc < 0.0); gN = " + g.name + "_gc(" + c + "); nN = " + g.name + "_gn(" + c + ");"
                      " go = select2(run, select2(fresh, gp, gN), gp + gs); no = select2(run, select2(fresh, np, nN), np + ns);"
                      " g0o = select2(fresh, g0, gN); n0o = select2(fresh, n0, nN); ageo = select2(fresh, a1, 0.0); lco = select2(fresh, lc1, " + c + " + 1.0);"
                      " slope = fresh & (exact == 0); gso = select2(slope, gs, (gN - g0) / a1); nso = select2(slope, ns, (nN - n0) / a1);"
                      " cdo = select2(run, select2(slope, cd, 7.0), cd - 1.0); };");
    const auto gg = g.def ("g", g.name + "_coef ~ (_, _, _, _, _, _, _, _, _) : (_, !, !, !, !, !, !, !, !)");
    const auto gain = g.def ("gain", g.name + "_coef ~ (_, _, _, _, _, _, _, _, _) : (!, _, !, !, !, !, !, !, !)");
    const auto damp = g.def ("damp", "2.0 * (1.0 - 0.9 * " + clampExpr (k[1], 0.0, 1.0) + ") * 0.7071");
    const auto mode = g.def ("mode", "int(" + k[0] + " + 0.5)");
    std::vector<std::string> outs;
    for (int ch = 0; ch < 2; ++ch)
    {
        const std::string cs = std::to_string (ch);
        const auto x = g.def ("x" + cs, g.in[0][(size_t) ch]);
        // The SVF (two states), as LowPassGate::filter: s1, s2 carried.
        // The SVF (LowPassGate::filter): two states carried, the low-pass out.
        g.defs.push_back (g.name + "_loop" + cs + "(s1, s2) = s1n, s2n, lp with { hp = (" + x + " - (" + damp + " + " + gg + ") * s1 - s2) / (1.0 + " + damp + " * " + gg
                          + " + " + gg + " * " + gg + "); bp = " + gg + " * hp + s1; s1n = " + gg + " * hp + bp; lp = " + gg + " * bp + s2; s2n = " + gg + " * bp + lp; };");
        const auto lp = g.def ("lp" + cs, g.name + "_loop" + cs + " ~ (_, _) : (!, !, _)");
        outs.push_back ("select2(" + mode + " == 2, " + lp + ", " + x + ") * select2(" + mode + " == 1, " + gain + ", 1.0)");
    }
    g.out = { outs };
}

// ------------------------------------------------------------ SEQUENCER
// Step Clock: knobs steps, rate, gate, swing. On the clock's beat: STEP (the
// step's number, 0..steps-1), TRIG (1 on a step's first sample), GATE (high
// for GATE of a step). Odd steps start SWING of a step late.
void stepClockPart (PartGen& g)
{
    const auto& k = g.knob;
    std::vector<std::string> beats;
    for (double b : stepBeats) beats.push_back (num (b));
    const auto sb = g.def ("sb", selectN (k[1], beats));
    const auto sw = g.def ("sw", clampExpr (k[3], 0.0, 0.75));
    const auto b = g.def ("b", g.beat);
    g.defs.push_back (g.name + "_at(i) = i * " + sb + " + select2(i - 2.0 * floor(i * 0.5) > 0.5, 0.0, " + sw + " * " + sb + ");");
    const auto k0 = g.def ("k0", "floor(" + b + " / " + sb + ")");
    const auto idx = g.def ("idx", "select2(" + b + " < " + g.name + "_at(" + k0 + "), " + k0 + ", " + k0 + " - 1.0)");
    const auto steps = g.def ("steps", "max(1.0, floor(" + k[0] + " + 0.5))");
    const auto step = g.def ("step", idx + " - " + steps + " * floor(" + idx + " / " + steps + ")");
    const auto trig = g.def ("trig", "float((" + idx + " != (" + idx + ")') | (1 - (1 : mem)))"); // (and on the first sample)
    const auto gate = g.def ("gate", "float(" + b + " - " + g.name + "_at(" + idx + ") < " + clampExpr (k[2], 0.02, 1.0) + " * " + sb + ")");
    g.out = { { step }, { trig }, { gate } };
}

// Steps: a pitch (semitones) per step, picked by STEP.
void stepsPart (PartGen& g)
{
    std::vector<std::string> v;
    for (int s = 0; s < 16; ++s) v.push_back ("floor(" + g.knob[(size_t) s] + " + 0.5)");
    g.out = { { selectN ("min(15.0, max(0.0, " + g.in[0][0] + "))", v) } };
}

// Chance: on each TRIG a new draw; GATE passes when it lands under CHANCE.
void chancePart (PartGen& g)
{
    const auto rnd = g.def ("rnd", "(+(12345) : *(1103515245)) ~ _");
    const auto u = g.def ("u", "float(" + rnd + ") / 4294967296.0 + 0.5");
    const auto pass = g.def ("pass", "(\\(pp).(select2(" + rising (g.in[1][0]) + ", pp, float(" + u + " < " + g.knob[0] + ")))) ~ _");
    g.out = { { g.in[0][0] + " * " + pass } };
}

void addKind (std::vector<KindDef>& c, KindDef k) { c.push_back (std::move (k)); }
} // namespace

void addModPartKinds (std::vector<KindDef>& c)
{
    const PortDef notes { "notes", "Notes", PortType::Notes };
    {
        KindDef k; k.id = "env_stage"; k.name = "Stage"; k.category = "Toolbox"; k.group = "ENV PARTS";
        k.inputs = { notes, { "in", "In", PortType::Mod }, { "go", "Go", PortType::Mod } };
        k.outputs = { { "out", "Out", PortType::Mod }, { "end", "End", PortType::Mod } };
        k.params = { pchoice ("mode", "Mode", { "Ramp", "Hold" }, 0), pchoice ("start", "Start", { "Go", "Note On", "Key Up" }, 0),
                     pknob ("time", "Time", 0, 20, 0.3f, "s"), pknob ("level", "Level", -1, 1, 1), pknob ("curve", "Curve", -1, 1, 0),
                     pknob ("keyrate", "Key Rate", 0, 1, 0) };
        k.params[2].skew = 0.3f;
        k.runMode = RunMode::PerNoteDefault;
        k.part = stagePart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "env_vel"; k.name = "Velocity"; k.category = "Toolbox"; k.group = "ENV PARTS";
        k.inputs = { notes, { "in", "In", PortType::Mod } };
        k.outputs = { { "out", "Out", PortType::Mod } };
        k.params = { pknob ("amount", "Velocity", 0, 1, 1) };
        k.runMode = RunMode::PerNoteDefault;
        k.part = envVelocityPart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "clock"; k.name = "Clock"; k.category = "Toolbox"; k.group = "LFO / MSEG PARTS";
        k.inputs = { notes, { "reset", "Reset", PortType::Mod } };
        k.outputs = { { "phase", "Phase", PortType::Mod }, { "cycle", "Cycle", PortType::Mod }, { "restart", "Restart", PortType::Mod } };
        k.params = { pknob ("rate", "Rate", 0.01f, 50, 1, "Hz", true), ptoggle ("sync", "Sync", false),
                     pchoice ("div", "Division", { "1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/4T", "1/8T", "1/16T", "1/8D", "1/16D" }, 2),
                     pknob ("phase", "Phase", 0, 1, 0), ptoggle ("retrig", "Retrigger", true), ptoggle ("key", "Key Track", false),
                     ptoggle ("oneshot", "One Shot", false) };
        k.runMode = RunMode::OnceDefault;
        k.part = clockPart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "lfo_shape"; k.name = "Shape"; k.category = "Toolbox"; k.group = "LFO / MSEG PARTS";
        k.inputs = { { "phase", "Phase", PortType::Mod }, { "reset", "Reset", PortType::Mod } };
        k.outputs = { { "out", "Out", PortType::Mod }, { "out_b", "Out B", PortType::Mod } };
        k.params = { pchoice ("shape", "Shape", { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "S&H", "Steps", "Table" }, 0),
                     pknob ("offset", "B Offset", 0, 1, 0.25f), pknob ("smooth", "Smooth", 0, 1, 0) };
        for (int s = 0; s < 16; ++s)
            k.params.push_back (pknob ("step" + std::to_string (s + 1), "Step " + std::to_string (s + 1), -1, 1,
                                       (float) std::sin (6.283185307179586 * s / 16.0)));
        k.runMode = RunMode::OnceDefault;
        k.part = shapePart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "mseg_points"; k.name = "Breakpoints"; k.category = "Toolbox"; k.group = "LFO / MSEG PARTS";
        k.inputs = { { "phase", "Phase", PortType::Mod } };
        k.outputs = { { "out", "Out", PortType::Mod } };
        const float levels[4] { 0.0f, 1.0f, 0.0f, -1.0f };
        for (int p = 0; p < 4; ++p) k.params.push_back (pknob ("level" + std::to_string (p + 1), "Level " + std::to_string (p + 1), -1, 1, levels[p]));
        for (int p = 0; p < 4; ++p) k.params.push_back (pknob ("time" + std::to_string (p + 1), "Time " + std::to_string (p + 1), 0.01f, 1, 0.25f));
        k.params.push_back (ptoggle ("hold", "Hold Last", false)); // off = loop back to level 1
        k.runMode = RunMode::PerNoteDefault;
        k.part = breakpointsPart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "west_fold"; k.name = "Folder"; k.category = "Toolbox"; k.group = "WEST PARTS";
        k.inputs = { { "in", "In", PortType::Audio } };
        k.outputs = { { "out", "Out", PortType::Audio } };
        k.params = { pknob ("fold", "Fold", 0, 1, 0.3f), pknob ("symmetry", "Symmetry", -1, 1, 0), psteps ("stages", "Stages", 1, 4, 3) };
        k.runMode = RunMode::PerNoteDefault;
        k.part = folderPart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "west_vactrol"; k.name = "Vactrol"; k.category = "Toolbox"; k.group = "WEST PARTS";
        k.inputs = { notes, { "control", "Control", PortType::Mod } };
        k.outputs = { { "out", "Level", PortType::Mod } };
        k.params = { pknob ("decay", "Decay", 0.05f, 8.0f, 1.0f), pknob ("strike", "Strike", 0, 1, 1), pknob ("open", "Open", 0, 1, 0) };
        k.runMode = RunMode::PerNoteDefault;
        k.part = vactrolPart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "west_lpg"; k.name = "Low-Pass Gate"; k.category = "Toolbox"; k.group = "WEST PARTS";
        k.inputs = { { "in", "In", PortType::Audio }, { "level", "Level", PortType::Mod } };
        k.outputs = { { "out", "Out", PortType::Audio } };
        k.params = { pchoice ("mode", "Gate", { "Combo", "Low-pass", "VCA" }, 0), pknob ("resonance", "Resonance", 0, 1, 0.2f) };
        k.runMode = RunMode::PerNoteDefault;
        k.part = lpgPart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "step_clock"; k.name = "Step Clock"; k.category = "Toolbox"; k.group = "SEQUENCER PARTS";
        k.outputs = { { "step", "Step", PortType::Mod }, { "trig", "Trig", PortType::Mod }, { "gate", "Gate", PortType::Mod } };
        k.params = { psteps ("steps", "Steps", 1, 16, 16), pchoice ("rate", "Rate", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3),
                     pknob ("gate", "Gate", 0.02f, 1.0f, 0.5f), pknob ("swing", "Swing", 0.0f, 0.75f, 0.0f) };
        k.runMode = RunMode::OnceDefault;
        k.part = stepClockPart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "seq_steps"; k.name = "Steps"; k.category = "Toolbox"; k.group = "SEQUENCER PARTS";
        k.inputs = { { "step", "Step", PortType::Mod } };
        k.outputs = { { "pitch", "Pitch", PortType::Mod } };
        static const int pattern[16] { 0, 12, 7, 3, 0, 10, 7, 15, 0, 12, 7, 3, 5, 10, 7, 19 };
        for (int s = 0; s < 16; ++s)
            k.params.push_back (pknob ("step" + std::to_string (s + 1), "Step " + std::to_string (s + 1), -24, 24, (float) pattern[s], "st"));
        k.runMode = RunMode::OnceDefault;
        k.part = stepsPart;
        addKind (c, k);
    }
    {
        KindDef k; k.id = "seq_chance"; k.name = "Chance"; k.category = "Toolbox"; k.group = "SEQUENCER PARTS";
        k.inputs = { { "gate", "Gate", PortType::Mod }, { "trig", "Trig", PortType::Mod } };
        k.outputs = { { "gate", "Gate", PortType::Mod } };
        k.params = { pknob ("chance", "Chance", 0, 1, 1) };
        k.runMode = RunMode::OnceDefault;
        k.part = chancePart;
        addKind (c, k);
    }
}

// ------------------------------------------------------------ splitting
namespace
{
struct Splitter
{
    Patch& patch;
    const ModuleState src;
    const KindDef* kind;
    BoxGroup g;
    bool lost = false, approx = false; // approx: knobs the parts have no copy of

    Splitter (Patch& p, int boxId) : patch (p), src (*p.find (boxId)), kind (findKind (src.kind)) { g.split = true; }

    float value (const std::string& id) const
    {
        const auto f = src.params.find (id);
        if (f != src.params.end()) return f->second;
        const int p = kind->paramIndex (id);
        return p >= 0 ? kind->params[(size_t) p].def : 0.0f;
    }
    int add (const char* k, float dx, float dy, const std::string& label, bool member = true)
    {
        const int id = patch.add (k, src.x + dx, src.y + dy);
        auto* m = patch.find (id);
        m->perNote = src.perNote;
        m->label = label;
        if (member) g.members.push_back (id);
        return id;
    }
    std::vector<Cable> cables() const
    {
        std::vector<Cable> moved;
        for (auto& c : patch.cables)
            if (c.fromId == src.id || c.toId == src.id) moved.push_back (c);
        return moved;
    }
    int finish (const std::string& name)
    {
        g.name = lost ? name + " (split, some cables dropped)" : approx ? name + " (split, approximated)" : name + " (split)";
        patch.remove (src.id);
        g.id = patch.nextId++;
        g.x = src.x;
        g.y = src.y;
        patch.groups.push_back (g);
        return g.id;
    }
};

int splitEnv (Patch& patch, int boxId)
{
    Splitter s (patch, boxId);
    const float curve = s.value ("curve");
    struct StageDef { const char* label; int mode, start; const char* time; float level; const char* bend; };
    const StageDef defs[] { { "DELAY", 1, 1, "delay", 0.0f, nullptr }, { "ATTACK", 0, 0, "attack", 1.0f, "a_curve" },
                            { "HOLD", 1, 0, "hold", 1.0f, nullptr }, { "DECAY", 0, 0, "decay", -1.0f, "d_curve" },
                            { "RELEASE", 0, 2, "release", 0.0f, "r_curve" } };
    std::vector<int> st;
    for (int i = 0; i < 5; ++i)
    {
        const auto& d = defs[i];
        const int id = s.add ("env_stage", 300.0f * (float) i, 0.0f, d.label);
        patch.set (id, "mode", (float) d.mode);
        patch.set (id, "start", (float) d.start);
        patch.set (id, "time", s.value (d.time));
        patch.set (id, "level", d.level < 0.0f ? s.value ("sustain") : d.level);
        patch.set (id, "curve", std::clamp (curve + (d.bend != nullptr ? s.value (d.bend) : 0.0f), -1.0f, 1.0f));
        patch.set (id, "keyrate", s.value ("keyrate"));
        if (! st.empty())
        {
            patch.connect (st.back(), "out", id, "in", 1.0f);
            if (d.start == 0) patch.connect (st.back(), "end", id, "go", 1.0f);
        }
        st.push_back (id);
    }
    const int vel = s.add ("env_vel", 300.0f * 5.0f, 0.0f, "VELOCITY");
    patch.set (vel, "amount", s.value ("velocity"));
    patch.connect (st.back(), "out", vel, "in", 1.0f);

    for (auto& c : s.cables())
    {
        if (c.fromId == boxId) { connectLike (patch, c, vel, "out", c.toId, c.toPort, c.depth); continue; }
        if (! c.toParam()) // notes
        {
            for (int id : st) connectLike (patch, c, c.fromId, c.fromPort, id, "notes", c.depth);
            connectLike (patch, c, c.fromId, c.fromPort, vel, "notes", c.depth);
            continue;
        }
        const auto p = c.paramId();
        auto to = [&] (int id, const char* knob) { connectLike (patch, c, c.fromId, c.fromPort, id, std::string ("param:") + knob, c.depth); };
        if (p == "delay") to (st[0], "time");
        else if (p == "attack") to (st[1], "time");
        else if (p == "hold") to (st[2], "time");
        else if (p == "decay") to (st[3], "time");
        else if (p == "sustain") to (st[3], "level");
        else if (p == "release") to (st[4], "time");
        else if (p == "curve") { to (st[1], "curve"); to (st[3], "curve"); to (st[4], "curve"); }
        else if (p == "a_curve") to (st[1], "curve");
        else if (p == "d_curve") to (st[3], "curve");
        else if (p == "r_curve") to (st[4], "curve");
        else if (p == "velocity") to (vel, "amount");
        else if (p == "keyrate") for (int id : st) to (id, "keyrate");
        else s.lost = true;
    }
    return s.finish ("Envelope");
}

int splitLfo (Patch& patch, int boxId)
{
    Splitter s (patch, boxId);
    const int shape = (int) s.value ("shape");
    const int clock = s.add ("clock", 0.0f, 0.0f, "CLOCK");
    for (const char* k : { "rate", "sync", "div", "phase", "retrig", "key" }) patch.set (clock, k, s.value (k));
    const int sh = s.add ("lfo_shape", 300.0f, 0.0f, "SHAPE");
    // The box's order: Sine..Square, S&H, Draw, Steps, Curve -> the Shape's.
    const int mapped = shape <= 4 ? shape : shape == 5 ? 5 : shape == 7 ? 6 : 7;
    patch.set (sh, "shape", (float) mapped);
    patch.set (sh, "smooth", s.value ("smooth"));
    for (int k = 1; k <= 16; ++k) patch.set (sh, "step" + std::to_string (k), s.value ("step" + std::to_string (k)));
    if (shape == 6 || shape == 8) patch.find (sh)->data = s.src.data;
    // The parts have no Trigger (Free, Beat), Loop or Stereo.
    if ((int) s.value ("trigger") != 0 || s.value ("loop") > 0.5f || s.value ("stereo") > 0.0f) s.approx = true;
    patch.connect (clock, "phase", sh, "phase", 1.0f);
    patch.connect (clock, "restart", sh, "reset", 1.0f);
    for (auto& c : s.cables())
    {
        if (c.fromId == boxId) { connectLike (patch, c, sh, c.fromPort == "out_b" ? "out_b" : "out", c.toId, c.toPort, c.depth); continue; }
        if (! c.toParam()) { connectLike (patch, c, c.fromId, c.fromPort, clock, "notes", c.depth); continue; }
        const auto p = c.paramId();
        if (p == "rate" || p == "phase") connectLike (patch, c, c.fromId, c.fromPort, clock, "param:" + p, c.depth);
        else if (p == "smooth" || p.rfind ("step", 0) == 0) connectLike (patch, c, c.fromId, c.fromPort, sh, "param:" + p, c.depth);
        else s.lost = true;
    }
    return s.finish ("LFO");
}

int splitMseg (Patch& patch, int boxId)
{
    Splitter s (patch, boxId);
    const int clock = s.add ("clock", 0.0f, 0.0f, "CLOCK");
    patch.set (clock, "rate", std::clamp (s.value ("rate"), 0.01f, 40.0f));
    patch.set (clock, "retrig", s.value ("retrig"));
    patch.set (clock, "oneshot", s.value ("loop") > 0.5f ? 0.0f : 1.0f);
    const int pts = s.add ("mseg_points", 300.0f, 0.0f, "BREAKPOINTS");
    for (int k = 1; k <= 4; ++k)
    {
        patch.set (pts, "level" + std::to_string (k), s.value ("level" + std::to_string (k)));
        patch.set (pts, "time" + std::to_string (k), s.value ("time" + std::to_string (k)));
    }
    patch.set (pts, "hold", s.value ("loop") > 0.5f ? 0.0f : 1.0f);
    patch.connect (clock, "phase", pts, "phase", 1.0f);
    for (auto& c : s.cables())
    {
        if (c.fromId == boxId) { connectLike (patch, c, pts, "out", c.toId, c.toPort, c.depth); continue; }
        if (! c.toParam()) { connectLike (patch, c, c.fromId, c.fromPort, clock, "notes", c.depth); continue; }
        const auto p = c.paramId();
        if (p == "rate") connectLike (patch, c, c.fromId, c.fromPort, clock, "param:rate", c.depth);
        else if (p.rfind ("level", 0) == 0 || p.rfind ("time", 0) == 0) connectLike (patch, c, c.fromId, c.fromPort, pts, "param:" + p, c.depth);
        else s.lost = true;
    }
    return s.finish ("MSEG");
}

int splitWest (Patch& patch, int boxId)
{
    Splitter s (patch, boxId);
    const int fold = s.add ("west_fold", 0.0f, 0.0f, "FOLDER");
    for (const char* k : { "fold", "symmetry", "stages" }) patch.set (fold, k, s.value (k));
    const int vac = s.add ("west_vactrol", 0.0f, 300.0f, "VACTROL");
    for (const char* k : { "decay", "strike", "open" }) patch.set (vac, k, s.value (k));
    const int lpg = s.add ("west_lpg", 300.0f, 150.0f, "LOW-PASS GATE");
    patch.set (lpg, "mode", s.value ("mode"));
    patch.set (lpg, "resonance", s.value ("resonance"));
    patch.connect (fold, "out", lpg, "in", 1.0f);
    patch.connect (vac, "out", lpg, "level", 1.0f);
    for (auto& c : s.cables())
    {
        if (c.fromId == boxId)
        {
            if (c.fromPort == "gate") connectLike (patch, c, vac, "out", c.toId, c.toPort, c.depth);
            else connectLike (patch, c, lpg, "out", c.toId, c.toPort, c.depth);
            continue;
        }
        if (c.toPort == "in") { connectLike (patch, c, c.fromId, c.fromPort, fold, "in", c.depth); continue; }
        if (c.toPort == "notes") { connectLike (patch, c, c.fromId, c.fromPort, vac, "notes", c.depth); continue; }
        if (c.toPort == "control") { connectLike (patch, c, c.fromId, c.fromPort, vac, "control", c.depth); continue; }
        const auto p = c.paramId();
        if (p == "fold" || p == "symmetry" || p == "stages") connectLike (patch, c, c.fromId, c.fromPort, fold, "param:" + p, c.depth);
        else if (p == "decay" || p == "strike" || p == "open") connectLike (patch, c, c.fromId, c.fromPort, vac, "param:" + p, c.depth);
        else if (p == "mode" || p == "resonance") connectLike (patch, c, c.fromId, c.fromPort, lpg, "param:" + p, c.depth);
        else s.lost = true;
    }
    return s.finish ("WEST");
}

// The Sequencer: Step Clock -> Steps (pitch) and Chance (density) inside the
// block; their pitch and gate play through a CV to Notes box beside it (a
// note source: it can't be a part), which takes over the box's voices, root
// and velocity and its cables out.
int splitSeq (Patch& patch, int boxId)
{
    Splitter s (patch, boxId);
    const int clock = s.add ("step_clock", 0.0f, 0.0f, "STEP CLOCK");
    for (const char* k : { "steps", "rate", "gate", "swing" }) patch.set (clock, k, s.value (k));
    const int steps = s.add ("seq_steps", 300.0f, -80.0f, "STEPS");
    for (int k = 1; k <= 16; ++k) patch.set (steps, "step" + std::to_string (k), s.value ("step" + std::to_string (k)));
    const int chance = s.add ("seq_chance", 300.0f, 300.0f, "CHANCE");
    for (int id : s.g.members) patch.find (id)->perNote = false; // the clock runs once (the box's own steps do)
    patch.set (chance, "chance", s.value ("density"));
    patch.connect (clock, "step", steps, "step", 1.0f);
    patch.connect (clock, "gate", chance, "gate", 1.0f);
    patch.connect (clock, "trig", chance, "trig", 1.0f);
    const int notes = s.add ("cv_notes", 640.0f, 40.0f, "NOTES", false);
    patch.find (notes)->perNote = true;
    patch.set (notes, "voices", s.value ("voices"));
    patch.set (notes, "root", s.value ("root"));
    patch.set (notes, "velocity", s.value ("velocity"));
    patch.connect (steps, "pitch", notes, "pitch", 1.0f);
    patch.connect (chance, "gate", notes, "gate", 1.0f);
    patch.connect (clock, "trig", notes, "trig", 1.0f);
    for (auto& c : s.cables())
    {
        if (c.fromId == boxId) { connectLike (patch, c, notes, c.fromPort, c.toId, c.toPort, c.depth); continue; }
        const auto p = c.toParam() ? c.paramId() : std::string();
        if (p == "gate" || p == "swing") connectLike (patch, c, c.fromId, c.fromPort, clock, "param:" + p, c.depth);
        else if (p == "density") connectLike (patch, c, c.fromId, c.fromPort, chance, "param:chance", c.depth);
        else if (p.rfind ("step", 0) == 0 && p.size() > 4) connectLike (patch, c, c.fromId, c.fromPort, steps, "param:" + p, c.depth);
        else s.lost = true; // note sources' knobs don't take cables
    }
    return s.finish ("Sequencer");
}
} // namespace

bool canSplitMod (const std::string& kindId, const ModuleState* box)
{
    if (kindId == "env" || kindId == "mseg" || kindId == "west" || kindId == "seq") return true;
    if (kindId == "lfo")
    {
        if (box == nullptr) return true;
        const auto f = box->params.find ("shape");
        const int shape = f != box->params.end() ? (int) f->second : 0;
        return shape <= 8; // the periodic shapes, Draw and Curve (not the random or simulated ones)
    }
    return false;
}

int splitModBox (Patch& patch, int boxId)
{
    const auto* m = patch.find (boxId);
    if (m == nullptr || ! canSplitMod (m->kind, m)) return 0;
    if (m->kind == "env") return splitEnv (patch, boxId);
    if (m->kind == "lfo") return splitLfo (patch, boxId);
    if (m->kind == "mseg") return splitMseg (patch, boxId);
    if (m->kind == "west") return splitWest (patch, boxId);
    if (m->kind == "seq") return splitSeq (patch, boxId);
    return 0;
}
} // namespace ilm
