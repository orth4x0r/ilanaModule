// Dev tool: what moving a knob does to every box (ilanaSynth's tools/AutomationTest.cpp for
// ilanaModule). One note is held; a knob is swept once a block as a host's lane does it, a
// switch or a menu is flipped every 16 blocks. The patch is notes > wavetable (a plain
// sine-like table) > box > out, or notes > box > out for a box that makes sound itself.
//   ilanaModuleAutomationTest [part] [parts] [min score, default 10]   ILM_AUTO_ONLY="text"
// ILM_AUTO_DUMP=1 prints every sample (a flip every 8192, the first at the start).
// lane: samples at the 64-sample step edges against the ones inside (third difference, dB).
// flip: the sharpest third difference right at the flips against elsewhere, and its level.
#include "Catalog.h"
#include "Engine.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace ilm;

namespace
{
constexpr double sr = 48000.0;
constexpr int block = 512, warm = 48, blocks = 144, step = 64;

double third (const std::vector<float>& x, size_t i) { return std::abs ((double) x[i] - 3.0 * x[i - 1] + 3.0 * x[i - 2] - x[i - 3]); }

struct Rig { Patch patch; int box = 0; bool ok = false; };

Rig rigFor (const KindDef& kind)
{
    Rig rig;
    auto& p = rig.patch;
    const int notes = p.add ("notes_in"), out = p.add ("out");
    rig.box = kind.id == "notes_in" ? notes : p.add (kind.id);
    const PortDef *audioIn = nullptr, *audioOut = nullptr, *notesIn = nullptr;
    for (const auto& port : kind.inputs)
    {
        if (port.type == PortType::Audio && audioIn == nullptr) audioIn = &port;
        if (port.type == PortType::Notes && notesIn == nullptr) notesIn = &port;
    }
    for (const auto& port : kind.outputs)
        if (port.type == PortType::Audio && audioOut == nullptr) audioOut = &port;
    if (audioOut == nullptr)
        return rig;
    if (notesIn != nullptr)
        p.connect (notes, "notes", rig.box, notesIn->id);
    if (audioIn != nullptr)
    {
        const int osc = p.add ("wavetable");
        p.set (osc, "table", 8.0f);
        p.connect (notes, "notes", osc, "notes");
        p.connect (osc, "out", rig.box, audioIn->id);
    }
    p.connect (rig.box, audioOut->id, out, "in");
    rig.ok = true;
    return rig;
}

std::vector<float> play (const Rig& rig, const ParamDef* def, const std::function<float (int)>& valueAt)
{
    Engine e;
    e.prepare (sr, block);
    std::string error;
    if (! e.setPatch (rig.patch, &error)) { std::printf ("patch: %s\n", error.c_str()); return {}; }
    std::vector<float> l (block), r (block), out;
    float* chans[2] { l.data(), r.data() };
    for (int b = 0; b < blocks; ++b)
    {
        if (def != nullptr)
            e.setParam (rig.box, def->id, valueAt (b));
        MidiEvent on;
        on.note = 45;
        on.value = 0.8f;
        e.process (chans, block, &on, b == 2 ? 1 : 0);
        if (b >= warm)
            out.insert (out.end(), l.begin(), l.end());
    }
    return out;
}

double edges (const std::vector<float>& x, double& level)
{
    std::vector<double> ratios, levels;
    for (size_t at = step; at + step < x.size(); at += step)
    {
        double here = 0.0, inside = 1.0e-20, power = 1.0e-12;
        for (size_t i = at; i < at + 4; ++i) here += third (x, i) * third (x, i);
        for (size_t i = at - 28; i < at + 32; ++i)
        {
            if (i < at - 1 || i >= at + 5) inside += third (x, i) * third (x, i);
            power += x[i] * x[i];
        }
        here /= 4.0; inside /= 54.0; power /= 60.0;
        ratios.push_back (10.0 * std::log10 ((here + 1.0e-16) / (inside + 1.0e-16)));
        levels.push_back (10.0 * std::log10 (std::max (1.0e-20, here - inside) / power));
    }
    std::sort (ratios.begin(), ratios.end());
    std::sort (levels.begin(), levels.end());
    level = levels[levels.size() * 7 / 8];
    return ratios[ratios.size() * 7 / 8];
}
}

int main (int argc, char** argv)
{
    const int part = argc > 1 ? std::atoi (argv[1]) : 0, parts = argc > 2 ? std::atoi (argv[2]) : 1;
    const double least = argc > 3 ? std::atof (argv[3]) : 10.0;
    const char* wanted = std::getenv ("ILM_AUTO_ONLY");
    const std::string only = wanted != nullptr ? wanted : "";
    int job = 0, lanes = 0, bad = 0;
    for (const auto& kind : catalog())
    {
        if (! kind.create || job++ % parts != part)
            continue;
        const auto rig = rigFor (kind);
        if (! rig.ok)
            continue;
        const auto still = play (rig, nullptr, {});
        if (still.empty())
            continue;
        double stillLevel = 0.0;
        const auto stillEdge = std::max (0.0, edges (still, stillLevel));
        for (const auto& def : kind.params)
        {
            if (! only.empty() && (kind.id + " " + def.id).find (only) == std::string::npos)
                continue;
            ++lanes;
            const auto flips = def.kind != ParamKind::Continuous;
            auto worst = -200.0, worstLevel = -200.0;
            auto worstItem = 0;
            const int items = flips ? std::clamp ((int) (def.max - def.min) + 1, 2, 10) : 1;
            for (int item = 0; item < items; ++item)
            {
                if (flips && std::abs (def.min + (float) item - def.def) < 0.5f)
                    continue;
                const auto x = play (rig, &def, [&] (int b)
                {
                    if (flips)
                        return (b / 16) % 2 == 0 ? def.def : def.min + (float) item;
                    return def.denormalise (std::clamp ((float) (b - warm) / (float) (blocks - warm - 1), 0.0f, 1.0f));
                });
                for (float v : x)
                    if (! std::isfinite (v) || std::abs (v) > 30.0f) { ++bad; std::printf ("BAD VALUE\t%s\t%s\n", kind.id.c_str(), def.id.c_str()); break; }
                if (std::getenv ("ILM_AUTO_DUMP") != nullptr)
                    for (size_t i = 0; i < x.size(); ++i)
                        std::printf ("%d %.6f\n", (int) i, (double) x[i]);
                if (! flips)
                {
                    worst = edges (x, worstLevel) - stillEdge;
                    continue;
                }
                double at = 0.0, away = 1.0e-9;
                for (size_t i = 3; i < x.size(); ++i)
                {
                    auto& side = (i / block + warm) % 16 < 2 ? at : away;
                    side = std::max (side, third (x, i));
                }
                const auto score = 20.0 * std::log10 (at / away);
                if (at > 0.02 && score > worst) { worst = score; worstLevel = 20.0 * std::log10 (at); worstItem = item; }
            }
            if (worst > least && worstLevel > (flips ? -40.0 : -75.0))
                std::printf ("%5.1f\t%6.1f\t%s\t%s\t%s %s\n", worst, worstLevel, flips ? "flip" : "lane", kind.id.c_str(), def.id.c_str(),
                             flips && worstItem < (int) def.choices.size() ? def.choices[(size_t) worstItem].c_str() : "");
        }
        std::fflush (stdout);
    }
    std::printf ("MODULE AUTOMATION DONE: %d lanes, %d bad\n", lanes, bad);
    return bad > 0 ? 1 : 0;
}
