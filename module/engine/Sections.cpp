// ilanaModule: each box's card sections (ilana 2026-12-07: "sections, like
// the og synth"). Knobs grouped and titled as on ilanaSynth's cards. One
// table for the hand-made boxes; the effect boxes are grouped by what their
// knobs do (the main knobs, time, steps, euclid, mix), from the ids
// ilanaSynth gave them.
#include "Catalog.h"
#include "dsp/airwindows/Categories.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cctype>
#include <cstring>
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
        { "notes_in", { { "VOICES", { "voices", "channel", "mode" } }, { "GLIDE", { "glide", "glide_legato", "bend" } },
                        { "KEY RANGE", { "low", "high" } } } },
        { "wavetable", { { "TABLE", { "table", "pos", "frame_blend" } },
                         { "WARP", { "warp", "warp_amt", "warp2", "warp2_amt" } },
                         { "SPECTRAL", { "spectral", "spectral_amt" } },
                         { "PITCH", { "oct", "semi", "fine", "pitch", "tune", "ratio", "fixed_hz", "scale", "scale_root" } },
                         { "UNISON", { "unison", "uni_mode", "chord", "detune", "spread", "uni_blend", "uni_frame", "uni_warp", "phase_rand" } },
                         { "FM", { "fm_amt", "fm_mode", "feedback", "fb_type" } },
                         { "OUTPUT", { "level", "pan", "key_level" } } } },
        { "filter", { { "MODEL", { "type", "slope24" } }, { "FILTER", { "cutoff", "reso", "morph", "drive", "keytrack" } } } },
        { "env", { { "STAGES", { "delay", "attack", "hold", "decay", "sustain", "release" } },
                   { "SHAPE", { "curve", "a_curve", "d_curve", "r_curve" } }, { "SCALING", { "velocity", "keyrate" } } } },
        { "lfo", [] {
              std::vector<SectionDef> s { { "SHAPE", { "shape", "retrig", "key", "smooth" } },
                                          { "TIME", { "rate", "sync", "div", "phase" } },
                                          { "PHYSICS", { "phys_a", "phys_b", "kick" } },
                                          { "SIM", { "p1", "p2", "p3", "p4", "p5", "p6", "axis", "trigger", "loop", "seed", "stereo" } } };
              s.push_back ({ "STEPS", numbered ("step", 1, 16) });
              return s; }() },
        { "vca", { { "AMP", { "gain" } } } },
        { "fm_op", { { "OPERATOR", { "ratio", "level", "feedback" } }, { "PITCH", { "oct", "semi", "fine" } } } },
        { "wt_table", { { "TABLE", { "table" } } } },
        { "wt_spectral", { { "SPECTRAL", { "mode", "amount", "blend" } } } },
        { "wt_phase", { { "PITCH", { "oct", "semi", "fine", "ratio" } } } },
        { "wt_warp", { { "WARP", { "mode", "amount" } } } },
        { "wt_read", { { "READ", { "pos", "level", "pan" } } } },
        { "code", { { "KNOBS", { "k1", "k2", "k3", "k4", "k5", "k6", "k7", "k8" } } } },
        { "env_stage", { { "STAGE", { "mode", "start", "time", "level" } }, { "SHAPE", { "curve", "keyrate" } } } },
        { "env_vel", { { "SCALING", { "amount" } } } },
        { "clock", { { "TIME", { "rate", "sync", "div" } }, { "START", { "phase", "retrig", "oneshot", "key" } } } },
        { "lfo_shape", [] {
              std::vector<SectionDef> s { { "SHAPE", { "shape", "offset", "smooth" } } };
              s.push_back ({ "STEPS", numbered ("step", 1, 16) });
              return s; }() },
        { "mseg_points", [] {
              std::vector<SectionDef> s { { "LEVELS", numbered ("level", 1, 4) } };
              s.push_back ({ "TIMES", numbered ("time", 1, 4) });
              s.push_back ({ "END", { "hold" } });
              return s; }() },
        { "west_fold", { { "FOLDER", { "stages", "fold", "symmetry" } } } },
        { "west_vactrol", { { "CELL", { "decay", "strike", "open" } } } },
        { "west_lpg", { { "LOW-PASS GATE", { "mode", "resonance" } } } },
        { "step_clock", { { "CLOCK", { "rate", "steps", "gate", "swing" } } } },
        { "seq_steps", { { "STEPS", numbered ("step", 1, 16) } } },
        { "seq_chance", { { "DENSITY", { "chance" } } } },
        { "cv_notes", { { "NOTES", { "voices", "root", "velocity" } } } },
        { "sub", { { "WAVE", { "shape", "octave" } }, { "OUTPUT", { "colour", "level" } } } },
        { "noise", { { "NOISE", { "type", "colour", "level" } } } },
        { "ring", { { "RING", { "amount" } } } },
        { "mod_shaper", { { "RANGE", { "source", "polarity", "via_range" } }, { "SHAPE", { "curve" } } } },
        { "mix", { { "LEVELS", { "level1", "level2", "level3", "level4" } } } },
        { "aw_fx", { { "ALGORITHM", { "algorithm" } }, { "KNOBS", { "k1", "k2", "k3", "k4", "k5" } }, { "MIX", { "mix" } } } },
        { "out", { { "OUTPUT", { "bus", "level", "dc_block" } }, { "SOFT CLIP", { "clip", "clip_gain" } } } },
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
        { "arp", [] {
              std::vector<SectionDef> s { { "PATTERN", { "pattern", "div", "octaves", "gate", "chance", "scale", "root" } },
                                          { "VOICES", { "voices", "channel", "low", "high", "mode", "glide", "glide_legato", "bend" } },
                                          { "STEPS", { "steps" } },
                                          { "RHYTHM", { "rhythm", "euc_steps", "euc_hits", "euc_rotate" } } };
              s.push_back ({ "VELOCITY", numbered ("vel", 1, 16) });
              s.push_back ({ "STEP GATE", numbered ("len", 1, 16) });
              s.push_back ({ "TRANSPOSE", numbered ("pitch", 1, 16) });
              s.push_back ({ "CHANCE", numbered ("prob", 1, 16) });
              s.push_back ({ "RANGE", numbered ("range", 1, 16) });
              s.push_back ({ "RATCHET", numbered ("ratchet", 1, 16) });
              return s; }() },
        { "euclid", { { "PATTERN", { "steps", "pulses", "rotate" } }, { "CLOCK", { "rate", "gate", "swing" } },
                      { "NOTE", { "voices", "note", "velocity", "accent" } } } },
        { "macros", { { "BANK", { "bank" } } } },
        { "midi_out", { { "MIDI", { "channel" } } } },
        { "west", { { "FOLDER", { "stages", "fold", "symmetry" } }, { "LOW-PASS GATE", { "mode", "decay", "resonance" } },
                    { "STRIKE", { "strike", "open" } } } },
        { "body", { { "BODY", { "type", "quality", "material", "size", "decay" } }, { "TUNING", { "offset", "keytrack" } },
                    { "MIX", { "amount", "strike", "legacy" } } } },
        { "acoustic_keys", { { "SOUNDBOARD", { "board", "model", "mix", "tone", "size" } }, { "PEDAL", { "pedal_res", "stretch" } },
                             { "ACTION NOISE", { "key", "damper", "pedal" } } } },
        { "modal_body", { { "BODY", { "body", "body_b", "morph", "size" } }, { "MIX", { "mix", "direct", "gain" } } } },
        { "sympathetic", { { "STRINGS", { "amount", "decay", "count" } }, { "TUNING", { "manual", "scale", "root" } },
                           { "NOTES", { "note1", "note2", "note3", "note4", "note5", "note6" } } } },
        { "loop_guard", { { "LIMIT", { "ceiling" } } } },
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
                                { "TIME", {} }, { "STEPS", {} }, { "EUCLID", {} }, { "MIX", {} }, { "TRACK", {} } };
    for (auto& p : k.params)
    {
        const auto& id = p.id;
        int at = 0;
        if (id == "track" || id == "track_offset") at = 5;
        else if (has (id, "euclid") || id.rfind ("euc_", 0) == 0) at = 3;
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

// ---------------------------------------------------------------- shown knobs
#include "dsp/LfoShape.h"
#include "dsp/LfoSim.h"

namespace ilm
{
// Knobs that only matter for some settings (playable first: ilana's depth
// rule). A hidden knob keeps its value and its cables.
namespace
{
// An Airwindows box's knob "fx_<id>_pN": the chosen algorithm's own knob
// (its name, or nothing past the knobs it has), else nullptr.
const airwindows::Knob* awKnob (const std::string& id, const std::function<float (const std::string&)>& value, bool& isAw, bool& past)
{
    isAw = past = false;
    if (id.rfind ("fx_aw", 0) != 0) return nullptr;
    const auto p = id.rfind ("_p");
    if (p == std::string::npos || p + 2 >= id.size() || ! std::isdigit ((unsigned char) id[p + 2])) return nullptr;
    const auto prefix = id.substr (3, p - 3); // "awtape" (or "aw", the all-in-one)
    const int knob = std::atoi (id.c_str() + p + 2) - 1;
    const int choice = (int) std::lround (value ("fx_" + prefix + "_algo"));
    int algorithm = -1;
    if (prefix == "aw") algorithm = choice;
    else
        for (auto& m : airwindows::categoryModules())
            if (prefix == m.id && choice >= 0 && choice < (int) m.algorithms.size()) algorithm = m.algorithms[(size_t) choice];
    if (algorithm < 0 || algorithm >= airwindows::count() || knob < 0 || knob >= 5) return nullptr;
    isAw = true;
    const auto& info = airwindows::registry()[(size_t) algorithm];
    if (knob >= info.numKnobs) { past = true; return nullptr; }
    return &info.knobs[knob];
}
} // namespace

bool isParamShown (const KindDef& kind, const std::string& id, const std::function<float (const std::string&)>& value)
{
    {
        // An Airwindows effect shows only the knobs it has.
        bool aw = false, past = false;
        awKnob (id, value, aw, past);
        if (aw && past) return false;
    }
    // An Airwindows effect with its own Dry/Wet: the box's MIX (left at full)
    // would be a second knob doing the same job, so it steps aside.
    if (id.rfind ("fx_aw", 0) == 0 && id.size() > 4 && id.compare (id.size() - 4, 4, "_mix") == 0)
    {
        const int pi = kind.paramIndex (id);
        if (pi >= 0 && value (id) >= kind.params[(size_t) pi].max - 1.0e-4f)
        {
            const auto prefix = id.substr (0, id.size() - 4);
            for (int n = 1; n <= 5; ++n)
            {
                bool aw = false, past = false;
                if (const auto* k = awKnob (prefix + "_p" + std::to_string (n), value, aw, past))
                {
                    const std::string name = k->name;
                    if (name == "Dry/Wet" || name == "Wet" || name == "DryWet" || name == "Wetness" || name == "Mix") return false;
                }
            }
        }
    }
    auto v = [&] (const char* p) { return value (p); };
    if (kind.id == "lfo")
    {
        const int shape = (int) v ("shape");
        const bool sim = LfoSimShapes::isSim (shape);
        if (id == "rate") return v ("sync") < 0.5f;
        if (id == "div") return v ("sync") > 0.5f || (sim && (int) v ("trigger") == 2);
        if (id == "phys_a" || id == "phys_b") return LfoShapes::isPhysics (shape);
        if (id == "kick") return LfoShapes::isPhysics (shape) || shape == LfoSimShapes::Pendulum;
        if (id.size() == 2 && id[0] == 'p' && id[1] >= '1' && id[1] <= '6')
            return sim && LfoSimInfo::get (shape).params[(size_t) (id[1] - '1')].name != nullptr;
        if (id == "axis") return sim && LfoSimInfo::get (shape).usesAxis;
        if (id == "loop") return sim && LfoSimInfo::get (shape).usesLoop;
        if (id == "stereo") return sim && LfoSimInfo::get (shape).usesStereo;
        if (id == "seed") return sim && LfoSimInfo::get (shape).usesSeed;
        if (id == "trigger") return sim;
        if (id.rfind ("step", 0) == 0) return shape == LfoShapes::Steps;
        return true;
    }
    if (kind.id == "wavetable")
    {
        const int tune = (int) v ("tune");
        if (id == "ratio") return tune == 1;
        if (id == "fixed_hz") return tune == 2;
        if (id == "scale") return tune == 0;
        if (id == "scale_root") return tune == 0 && v ("scale") > 0.5f;
        if (id == "warp_amt") return v ("warp") > 0.5f;
        if (id == "warp2_amt") return v ("warp2") > 0.5f;
        if (id == "spectral_amt") return v ("spectral") > 0.5f;
        if (id == "uni_mode" || id == "chord" || id == "detune" || id == "spread" || id == "uni_blend"
            || id == "uni_frame" || id == "uni_warp" || id == "phase_rand")
            return v ("unison") > 1.5f;
        if (id == "fm_mode") return v ("fm_amt") > 0.0f || v ("feedback") > 0.0f;
        if (id == "fb_type") return v ("feedback") > 0.0f;
        return true;
    }
    if (kind.id == "string" || kind.id == "epiano" || kind.id == "modal" || kind.id == "modal_engine")
    {
        if (id == "uni_mode" || id == "detune" || id == "uni_blend" || id == "spread" || id == "couple")
            return v ("unison") > 1.5f;
        return true;
    }
    if (kind.id == "notes_in")
    {
        if (id == "glide_legato") return v ("mode") > 0.5f;
        return true;
    }
    if (kind.id == "arp")
    {
        if (id == "glide_legato") return v ("mode") > 0.5f;
        const int pattern = (int) v ("pattern");
        const bool probability = pattern == 9;
        if (id == "scale") return pattern == 8 || probability;
        if (id == "root") return (pattern == 8 || probability) && v ("scale") > 0.5f;
        if (id == "octaves" || id == "chance") return ! probability;
        if (id.rfind ("euc_", 0) == 0) return v ("rhythm") > 0.5f;
        // The step lanes past STEPS rest unseen (Probability has its own three).
        for (const char* lane : { "vel", "len", "pitch", "prob", "range", "ratchet" })
            if (id.rfind (lane, 0) == 0 && id.size() > std::strlen (lane) && std::isdigit ((unsigned char) id[std::strlen (lane)]))
            {
                const bool own = std::strcmp (lane, "prob") == 0 || std::strcmp (lane, "range") == 0 || std::strcmp (lane, "ratchet") == 0;
                return own == probability && std::stoi (id.substr (std::strlen (lane))) <= (int) v ("steps");
            }
        return true;
    }
    return true;
}

// The name a knob shows (the LFO's sim parameters are named per shape).
std::string paramLabel (const KindDef& kind, int param, const std::function<float (const std::string&)>& value)
{
    const auto& def = kind.params[(size_t) param];
    {
        // An Airwindows effect's knobs carry its own names (not 1-5).
        bool aw = false, past = false;
        if (const auto* k = awKnob (def.id, value, aw, past))
        {
            // (Airwindows names are cut to 7 letters in the plugins: spelled out where it fits)
            static const std::pair<const char*, const char*> full[] {
                { "Pressre", "Pressure" }, { "HighPas", "High Pass" }, { "Highpas", "High Pass" }, { "HeadBmp", "Head Bump" },
                { "Headbmp", "Head Bump" }, { "NonLin", "Nonlinear" }, { "Nonlin", "Nonlinear" }, { "MeWines", "Mewiness" },
                { "Mewines", "Mewiness" }, { "Rez", "Resonance" }, { "LowPass", "Low Pass" }, { "Lowpass", "Low Pass" },
                { "Sustan", "Sustain" }, { "Thrshld", "Threshold" }, { "Thresh", "Threshold" }, { "Freqncy", "Frequency" },
                { "Rsonant", "Resonant" }, { "Densty", "Density" }, { "Intensy", "Intensity" },
                { "RmSize", "Room Size" }, { "SideHiP", "Side HP" }, { "MonoBs", "Mono Bass" }, { "Mid HiP", "Mid HP" },
                { "Feedbk", "Feedback" }, { "FMSpeed", "FM Speed" }, { "FMDepth", "FM Depth" }, { "Compres", "Compress" } };
            for (auto& [from, to] : full)
                if (std::string (k->name) == from) return to;
            return k->name;
        }
    }
    if (kind.id == "lfo" && def.id.size() == 2 && def.id[0] == 'p')
    {
        const int shape = (int) value ("shape");
        if (LfoSimShapes::isSim (shape))
            if (const char* n = LfoSimInfo::get (shape).params[(size_t) (def.id[1] - '1')].name)
                return juce::String (n).toLowerCase().toStdString();
    }
    return def.name;
}
} // namespace ilm
