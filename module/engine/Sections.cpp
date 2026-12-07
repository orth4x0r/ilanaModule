// ilanaModule: each box's card sections (ilana 2026-12-07: "sections, like
// the og synth"). Knobs grouped and titled as on ilanaSynth's cards. One
// table for the hand-made boxes; the effect boxes are grouped by what their
// knobs do (the main knobs, time, steps, euclid, mix), from the ids
// ilanaSynth gave them.
#include "Catalog.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace ilm
{
namespace
{
std::vector<std::string> numbered (const std::string& stem, int from, int to)
{
    std::vector<std::string> out;
    for (int i = from; i <= to; ++i) out.push_back (stem + std::to_string (i));
    return out;
}

const std::map<std::string, std::vector<SectionDef>>& table()
{
    static const std::map<std::string, std::vector<SectionDef>> t {
        { "notes_in", { { "VOICES", { "voices", "channel" } }, { "KEY RANGE", { "low", "high" } } } },
        { "wavetable", { { "TABLE", { "table", "pos" } }, { "WARP", { "warp", "warp_amt" } },
                         { "PITCH", { "oct", "semi", "fine" } }, { "UNISON", { "unison", "detune", "spread" } },
                         { "OUTPUT", { "level", "fm_amt" } } } },
        { "filter", { { "MODEL", { "type", "slope24" } }, { "FILTER", { "cutoff", "reso", "morph", "drive" } } } },
        { "env", { { "STAGES", { "attack", "decay", "sustain", "release" } }, { "SHAPE", { "curve" } } } },
        { "lfo", { { "SHAPE", { "shape", "retrig" } }, { "TIME", { "rate", "phase" } } } },
        { "vca", { { "AMP", { "gain" } } } },
        { "mix", { { "LEVELS", { "level1", "level2", "level3", "level4" } } } },
        { "aw_fx", { { "ALGORITHM", { "algorithm" } }, { "KNOBS", { "k1", "k2", "k3", "k4", "k5" } }, { "MIX", { "mix" } } } },
        { "out", { { "OUTPUT", { "bus", "level" } } } },
        { "fm", [] {
              std::vector<SectionDef> s { { "ALGORITHM", { "algorithm", "feedback", "level" } }, { "PITCH", { "oct", "semi", "fine" } } };
              s.push_back ({ "RATIOS", numbered ("ratio", 1, 6) });
              s.push_back ({ "LEVELS", numbered ("level", 1, 6) });
              return s; }() },
        { "mseg", [] {
              std::vector<SectionDef> s { { "PLAYBACK", { "rate", "loop", "retrig" } } };
              s.push_back ({ "LEVELS", numbered ("level", 1, 4) });
              s.push_back ({ "TIMES", numbered ("time", 1, 4) });
              return s; }() },
        { "seq", [] {
              std::vector<SectionDef> s { { "CLOCK", { "rate", "steps", "gate", "swing" } },
                                          { "NOTES", { "voices", "root", "density", "velocity" } } };
              s.push_back ({ "STEPS", numbered ("step", 1, 16) });
              return s; }() },
        { "euclid", { { "PATTERN", { "steps", "pulses", "rotate" } }, { "CLOCK", { "rate", "gate", "swing" } },
                      { "NOTE", { "voices", "note", "velocity", "accent" } } } },
        { "macros", { { "BANK", { "bank" } } } },
        { "midi_out", { { "MIDI", { "channel" } } } },
        { "west", { { "FOLDER", { "stages", "fold", "symmetry" } }, { "LOW-PASS GATE", { "mode", "decay", "resonance" } },
                    { "STRIKE", { "strike", "open" } } } },
        { "body", { { "BODY", { "type", "quality", "material", "size", "decay" } }, { "TUNING", { "offset", "keytrack" } },
                    { "MIX", { "amount", "strike" } } } },
        { "math", { { "OPERATION", { "op", "b" } }, { "OUTPUT", { "gain", "offset" } } } },
        { "xfade", { { "CROSSFADE", { "law", "mix" } } } },
        { "quantize", { { "SCALE", { "scale", "root" } } } },
        { "slew", { { "SLEW", { "rise", "fall" } } } },
        { "delay_line", { { "LINE", { "time", "feedback" } }, { "MIX", { "mix" } } } },
        { "logic", { { "GATE", { "op", "threshold" } } } },
        { "compare", { { "COMPARE", { "b", "hysteresis" } } } },
        { "onepole", { { "FILTER", { "mode", "cutoff" } } } },
        { "svf", { { "FILTER", { "cutoff", "reso" } } } },
    };
    return t;
}

bool has (const std::string& id, const char* part) { return id.find (part) != std::string::npos; }
bool endsWith (const std::string& id, const char* tail)
{
    const std::string t (tail);
    return id.size() >= t.size() && id.compare (id.size() - t.size(), t.size(), t) == 0;
}

// An effect box: main knobs, then time, steps, euclid, mix.
std::vector<SectionDef> fxSections (const KindDef& k)
{
    std::vector<SectionDef> s { { [&] { std::string n = k.name; std::transform (n.begin(), n.end(), n.begin(), ::toupper); return n; }(), {} },
                                { "TIME", {} }, { "STEPS", {} }, { "EUCLID", {} }, { "MIX", {} } };
    for (auto& p : k.params)
    {
        const auto& id = p.id;
        int at = 0;
        if (has (id, "euclid") || id.rfind ("euc_", 0) == 0) at = 3;
        else if (has (id, "_step") && std::isdigit ((unsigned char) id.back())) at = 2;
        else if (endsWith (id, "_mix") || endsWith (id, "_level") || has (id, "_dry") || endsWith (id, "_makeup")) at = 4;
        else if (has (id, "_sync") || has (id, "_div") || has (id, "_rate") || has (id, "_time") || has (id, "_attack")
                 || has (id, "_release") || has (id, "_swing")) at = 1;
        s[(size_t) at].params.push_back (id);
    }
    s.erase (std::remove_if (s.begin(), s.end(), [] (auto& sec) { return sec.params.empty(); }), s.end());
    return s;
}
} // namespace

void addSections (std::vector<KindDef>& c)
{
    for (auto& k : c)
    {
        if (k.id.rfind ("fx_", 0) == 0) { k.sections = fxSections (k); continue; }
        const auto it = table().find (k.id);
        if (it != table().end()) k.sections = it->second;
    }
}
} // namespace ilm
