#include "ImportIlana.h"
#include "Catalog.h"
#include "Dx7Bank.h"
#include "OscKnobs.h"
#include "Tables.h"

#include "processor/FxPatch.h"
#include "processor/Migrations.h"
#include "dsp/LfoShape.h"
#include "dsp/Modulation.h"
#include "dsp/OperatorEgParams.h"
#include "dsp/Voice.h"
#include "dsp/VoiceInternal.h"
#include "dsp/VectorShape.h"
#include "dsp/VoiceRouting.h"
#include "dsp/WavetableOscillator.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace ilm
{
namespace
{
struct IlanaParamDefault
{
    const char* id;
    float value, min, max, skew;
    bool discrete;
};
#include "IlanaParams.inc"

const std::map<std::string, const IlanaParamDefault*>& ilanaParams()
{
    static const std::map<std::string, const IlanaParamDefault*> d = []
    {
        std::map<std::string, const IlanaParamDefault*> m;
        for (auto& p : ilanaParamDefaults) m[p.id] = &p;
        return m;
    }();
    return d;
}

// ilanaSynth's FM matrix ids, 1-based (Dx7Presets.h's fmId): the first
// three oscillators keep their pre-DX7 names.
std::string fmId (int source, int target)
{
    static const char* legacy[3][3] { { "fm_feedback", "fm_1to2", "fm_1to3" },
                                      { "fm_amount", "fm_fb2", "fm_2to3" },
                                      { "fm_3to1", "fm_3to2", "fm_fb3" } };
    if (source <= 3 && target <= 3) return legacy[source - 1][target - 1];
    return source == target ? "fm_fb" + std::to_string (source) : "fm_" + std::to_string (source) + "to" + std::to_string (target);
}

const char* const oscPrefixes[] { "osc1", "osc2", "sub", "osc4", "osc5", "osc6" };
constexpr float centrePan = 1.41421356f; // a centred box's L or R is 0.7071 of its mono: an input that averages L and R needs this back

// The envelope behind ilanaSynth's envelope choices (amp env menu: 0 amp, 1 filter,
// 2 filter 2, 3 mod, 4 env 5, 5.. env 6-16; 16 MSEG; 17 the Operator Env).
std::string envPrefixFor (int index)
{
    static const char* first[] { "amp", "fe", "f2e", "me", "e4" };
    if (index >= 0 && index < 5) return first[index];
    if (index >= 5 && index <= 15) return "env" + std::to_string (index + 1);
    return {};
}

// How a mod route moves its destination at 100 % (Mod::Range): over the
// parameter's own travel (Norm), by so many units (Linear), or octaves.
enum class Move { Norm, Linear, Octaves };
struct DestSpec
{
    std::string id;     // the ilanaSynth parameter it moves ("" = nothing here)
    Move move = Move::Norm;
    float units = 1.0f;
    std::string why;    // why it has no box, for the report
};

// A signal: the sum of box outputs, each at a gain.
struct Term
{
    int box = 0;
    std::string port = "out";
    float gain = 1.0f;
};
using Sig = std::vector<Term>;
Sig scaled (Sig s, float g)
{
    for (auto& t : s) t.gain *= g;
    return s;
}
Sig operator+ (Sig a, const Sig& b)
{
    a.insert (a.end(), b.begin(), b.end());
    return a;
}

class Builder
{
public:
    explicit Builder (juce::ValueTree s) : state (std::move (s))
    {
        for (int c = 0; c < state.getNumChildren(); ++c)
        {
            const auto child = state.getChild (c);
            if (child.hasType ("PARAM")) values[child.getProperty ("id").toString().toStdString()] = (float) (double) child.getProperty ("value");
        }
    }

    float v (const std::string& id) const
    {
        if (auto it = values.find (id); it != values.end()) return it->second;
        if (auto it = ilanaParams().find (id); it != ilanaParams().end()) return it->second->value;
        return 0.0f;
    }
    bool has (const std::string& id) const { return values.count (id) != 0 || ilanaParams().count (id) != 0; }
    int i (const std::string& id) const { return (int) std::lround (v (id)); }
    bool on (const std::string& id) const { return v (id) > 0.5f; }

    IlanaImport build (const std::string& name)
    {
        IlanaImport r;
        p.name = name;
        presetName = name;
        readModSlots();

        if (on ("route_cables"))
        {
            VoiceRouting::Patch cables;
            for (int c = 0; c < VoiceRouting::numCableParams; ++c)
            {
                const auto mask = VoiceRouting::fromParamMask ((std::uint8_t) std::clamp (i (VoiceRouting::cableParamId (c)), 0, 31));
                if (c < VoiceRouting::numSources) cables.source[(size_t) c] = mask;
                else cables.stage[(size_t) (c - VoiceRouting::numSources)] = mask;
            }
            routing = VoiceRouting::compile (cables);
        }
        // ilanaSynth's note engine: the ARP, and EUCLID in Notes mode (alone it
        // plays the held chord on its rhythm), as the Arpeggiator box, which
        // takes the keys and plays the voices in their place.
        const bool euclidNotes = on ("euc_on") && i ("euc_target") == 0;
        const bool pseq = on ("pseq_on");
        const bool arp = on ("arp_on") || euclidNotes || pseq;
        // NOTE SPRAY / STRUM (no arp): the Spray box takes the keys.
        const bool spray = ! arp && (on ("spray_on") || i ("spray_strum") != 0 || (on ("gen_snap") && i ("gen_scale") > 0));
        notesIn = add (arp ? "arp" : spray ? "spray" : "notes_in", arp ? (pseq ? "Probability Seq" : on ("arp_on") ? "Arpeggiator" : "Euclid Chords") : spray ? "Spray" : "");
        if (spray)
        {
            p.set (notesIn, "spray", on ("spray_on") ? 1.0f : 0.0f);
            for (auto [mine, theirs] : { std::pair { "count", "spray_count" }, { "range", "spray_range" }, { "direction", "spray_direction" },
                                         { "spread", "spray_spread" }, { "chance", "spray_chance" }, { "velocity", "spray_velocity" },
                                         { "strum", "spray_strum" }, { "strum_time", "spray_strum_time" },
                                         { "scale", "gen_scale" }, { "root", "gen_root" }, { "snap", "gen_snap" } })
                bind (notesIn, mine, theirs);
        }
        else if (arp && (on ("spray_on") || i ("spray_strum") != 0))
            note ("SPRAY / STRUM before the arpeggiator is left out (the arpeggiator hears the keys)");
        if (pseq)
        {
            // The probability sequencer: the arpeggiator's PROBABILITY pattern.
            p.set (notesIn, "pattern", 9.0f);
            for (auto [mine, theirs] : { std::pair { "div", "pseq_div" }, { "steps", "pseq_length" }, { "gate", "pseq_gate" },
                                         { "scale", "gen_scale" }, { "root", "gen_root" } })
                bind (notesIn, mine, theirs);
            for (int s = 1; s <= 16; ++s)
            {
                bind (notesIn, "prob" + std::to_string (s), "pseq_chance" + std::to_string (s));
                bind (notesIn, "range" + std::to_string (s), "pseq_range" + std::to_string (s));
                bind (notesIn, "ratchet" + std::to_string (s), "pseq_ratchet" + std::to_string (s));
            }
        }
        else if (arp && on ("arp_on"))
        {
            for (auto [mine, theirs] : { std::pair { "pattern", "arp_mode" }, { "div", "arp_div" }, { "octaves", "arp_octaves" },
                                         { "gate", "arp_gate" }, { "chance", "arp_chance" }, { "steps", "arp_steps" },
                                         { "scale", "gen_scale" }, { "root", "gen_root" } })
                bind (notesIn, mine, theirs);
            for (int s = 1; s <= 16; ++s)
                for (const char* lane : { "vel", "len", "pitch" })
                    bind (notesIn, lane + std::to_string (s), std::string ("arp_") + lane + std::to_string (s));
        }
        else if (arp)
        {
            p.set (notesIn, "pattern", 7.0f); // Chord
            bind (notesIn, "div", "euc_div");
            bind (notesIn, "gate", "euc_gate");
        }
        if (arp && euclidNotes)
        {
            p.set (notesIn, "rhythm", 1.0f);
            bind (notesIn, "euc_steps", "euc_steps");
            bind (notesIn, "euc_hits", "euc_hits");
            bind (notesIn, "euc_rotate", "euc_rotate");
        }
        if (on ("euc_on") && i ("euc_target") == 1) note ("EUCLID striking the exciter has no box yet: left out");
        if (on ("euc_on") && i ("euc_target") == 2) note ("EUCLID as a trance gate has no box yet: left out");
        p.set (notesIn, "voices", (float) std::clamp (i ("poly_voices"), 1, 32));
        bind (notesIn, "mode", "voice_mode");
        bind (notesIn, "glide", "glide", [] (float s) { return std::clamp (s, 0.0f, 5.0f); });
        bind (notesIn, "glide_legato", "glide_legato");
        p.set (notesIn, "bend", (float) std::clamp ((int) std::lround (v ("bend_range")), 0, 24));
        buildVector();

        // The voice: oscillators -> buses (Filter 1, Filter 2, no filter) ->
        // filters -> WEST -> BODY -> amp VCA (-> Amp Level) -> FX -> Out.
        buildOscillators();
        buildDrift();
        // VOICE SPREAD: each note's own random pan on every oscillator (here the
        // note's RANDOM: ilanaSynth draws the two apart).
        if (const float spread = v ("voice_spread"); spread > 0.0f)
            for (auto& m : p.modules)
                if (const auto* k = findKind (m.kind); k != nullptr && k->paramIndex ("pan") >= 0 && k->category == "Oscillators")
                    p.connect (notesIn, "random", m.id, "param:pan", 0.5f * spread);
        buildVoiceEnd();
        // PAN routes move every oscillator's pan (ilanaSynth adds them to each one's).
        if (routed ("voice_pan_route"))
            for (auto& m : p.modules)
                if (const auto* k = findKind (m.kind); k != nullptr && k->paramIndex ("pan") >= 0 && k->category == "Oscillators")
                    bindRoute (m.id, "pan", "voice_pan_route", [base = m.params.count ("pan") != 0 ? m.params.at ("pan") : 0.0f] (float x) { return base + x; });
        buildFx();
        buildMods();
        for (int m = 0; m < 8; ++m)
            if (has ("macro" + std::to_string (m + 1))) p.macros[(size_t) m] = std::clamp (v ("macro" + std::to_string (m + 1)), 0.0f, 1.0f);

        layout();
        r.ok = true;
        r.patch = std::move (p);
        r.notes = std::move (notes);
        return r;
    }

private:
    //==========================================================================
    // Bindings: which box knob plays each ilanaSynth parameter, so a mod route
    // into that parameter lands on the knob with the same swing.
    struct Binding
    {
        int box = 0;
        std::string param;
        std::function<float (float)> convert; // ilanaSynth value -> the knob's
    };

    void bind (int box, const std::string& param, const std::string& ilanaId, std::function<float (float)> convert = {})
    {
        if (! convert) convert = [] (float x) { return x; };
        const auto* def = paramDef (box, param);
        if (def == nullptr) return;
        p.set (box, param, std::clamp (convert (v (ilanaId)), def->min, def->max));
        owners[ilanaId].push_back ({ box, param, std::move (convert) });
    }
    // A knob that only takes routes (its value is set apart).
    void bindRoute (int box, const std::string& param, const std::string& ilanaId, std::function<float (float)> convert)
    {
        owners[ilanaId].push_back ({ box, param, std::move (convert) });
    }

    const ParamDef* paramDef (int box, const std::string& param) const
    {
        const auto* m = p.find (box);
        const auto* k = m != nullptr ? findKind (m->kind) : nullptr;
        if (k == nullptr) return nullptr;
        const int index = k->paramIndex (param);
        return index >= 0 ? &k->params[(size_t) index] : nullptr;
    }

    static float ilanaNorm (const IlanaParamDefault& d, float x)
    {
        const float t = std::clamp ((x - d.min) / std::max (1.0e-9f, d.max - d.min), 0.0f, 1.0f);
        return d.skew != 1.0f ? std::pow (t, d.skew) : t;
    }
    static float ilanaDenorm (const IlanaParamDefault& d, float n)
    {
        n = std::clamp (n, 0.0f, 1.0f);
        return d.min + (d.skew != 1.0f ? std::pow (n, 1.0f / d.skew) : n) * (d.max - d.min);
    }

    // The depth a cable into the binding's knob needs for an ilanaSynth route of
    // `amount` into `spec`: the slope of the knob's own travel against the
    // route, measured around the value the preset holds.
    float depthFor (const Binding& b, const DestSpec& spec, float amount) const
    {
        const auto* def = paramDef (b.box, b.param);
        if (def == nullptr) return 0.0f;
        const float x = v (spec.id);
        const auto it = ilanaParams().find (spec.id);
        auto knobAt = [&] (float delta)
        {
            float moved = x;
            if (spec.move == Move::Linear) moved = x + delta * spec.units;
            else if (spec.move == Move::Octaves) moved = x * std::exp2 (delta * spec.units);
            else if (it != ilanaParams().end()) moved = ilanaDenorm (*it->second, ilanaNorm (*it->second, x) + delta);
            else moved = x + delta;
            return def->normalise (std::clamp (b.convert (moved), def->min, def->max));
        };
        // Norm moves stop at the travel's ends: measure inside them.
        float lo = -0.05f, hi = 0.05f;
        if (spec.move == Move::Norm && it != ilanaParams().end())
        {
            const float n = ilanaNorm (*it->second, x);
            lo = std::max (-0.05f, -n);
            hi = std::min (0.05f, 1.0f - n);
            if (hi - lo < 0.02f) { lo = std::max (-0.5f, -n); hi = std::min (0.5f, 1.0f - n); }
        }
        float slope = (knobAt (hi) - knobAt (lo)) / std::max (1.0e-6f, hi - lo);
        if (std::abs (slope) < 1.0e-4f) slope = (knobAt (0.5f) - knobAt (-0.5f)); // pinned at an end: the wide view
        return amount * slope;
    }

    //==========================================================================
    int add (const std::string& kind, const std::string& label = {})
    {
        const int id = p.add (kind, 0, 0);
        if (! label.empty()) p.find (id)->label = label;
        return id;
    }
    void note (const std::string& s)
    {
        if (std::find (notes.begin(), notes.end(), s) == notes.end()) notes.push_back (s);
    }
    void wire (const Sig& from, int box, const std::string& port)
    {
        for (const auto& t : from)
            if (t.box != 0 && t.gain != 0.0f) p.connect (t.box, t.port, box, port, t.gain);
    }
    // A junction: one box whose output is the sum (a VCA at full gain).
    // The exciter level generation the patch plays at (ilanaSynth's
    // updateExciterLevelMatch): an older one only while an oscillator still
    // plays an exciter from before its trim.
    int exciterLevels() const
    {
        const int saved = std::clamp (state.hasProperty ("exciterLevels") ? (int) state.getProperty ("exciterLevels") : 0,
                                      0, Voice::currentExciterLevels);
        for (const char* pre : oscPrefixes)
        {
            const std::string pr = pre;
            if (! has (pr + "_mode") || i (pr + "_mode") != 1) continue;
            const int excite = i (pr + "_excite");
            if (Voice::exciterTrim (excite) != 1.0f && Voice::exciterTrimLevel (excite) > saved) return saved;
        }
        return Voice::currentExciterLevels;
    }

    Sig junction (const Sig& in, const std::string& label, bool perNote = true)
    {
        const int j = add ("vca", label);
        p.find (j)->perNote = perNote;
        p.set (j, "gain", 1.0f);
        wire (in, j, "in");
        return { { j } };
    }

    //==========================================================================
    // Envelopes, LFOs and the other sources, made the first time a route needs them.
    int envBox (const std::string& prefix)
    {
        if (auto it = envs.find (prefix); it != envs.end()) return it->second;
        static const std::map<std::string, std::string> names { { "amp", "Amp Env" }, { "fe", "Filter Env" }, { "f2e", "Filter 2 Env" },
                                                                { "me", "Mod Env" }, { "e4", "Env 5" } };
        const auto label = names.count (prefix) != 0 ? names.at (prefix) : "Env " + prefix.substr (3);
        const int e = add ("env", label);
        for (auto [param, suffix] : { std::pair<const char*, const char*> { "attack", "_attack" }, { "decay", "_decay" }, { "sustain", "_sustain" },
                                      { "release", "_release" }, { "curve", "_curve" }, { "delay", "_delay" }, { "hold", "_hold" },
                                      { "a_curve", "_acurve" }, { "d_curve", "_dcurve" }, { "r_curve", "_rcurve" }, { "keyrate", "_keyrate" } })
            if (has (prefix + suffix)) bind (e, param, prefix + suffix);
        const auto velocityId = prefix == "fe" ? std::string ("filter_velocity") : prefix + "_velocity";
        if (has (velocityId)) bind (e, "velocity", velocityId);
        p.connect (notesIn, "notes", e, "notes");
        envs[prefix] = e;
        return e;
    }

    int lfoBox (int n)
    {
        if (auto it = lfos.find (n); it != lfos.end()) return it->second;
        const auto s = "lfo" + std::to_string (n);
        const int l = add ("lfo", "LFO " + std::to_string (n));
        const auto* kind = findKind ("lfo");
        for (const auto& par : kind->params)
            if (has (s + "_" + par.id)) bind (l, par.id, s + "_" + par.id);
        if (has (s + "_trigger") && i (s + "_trigger") == 3)
        {
            note ("LFO " + std::to_string (n) + ": the Generative trigger plays as Free here");
            p.set (l, "trigger", 1.0f);
        }
        const int shape = i (s + "_shape");
        if (shape == LfoShapes::Draw)
        {
            juce::String text = state.getProperty ("lfo" + juce::String (n) + "Draw").toString();
            if (text.isNotEmpty()) p.find (l)->data = "draw:" + text.toStdString();
        }
        else if (shape == LfoShapes::Curve)
        {
            juce::String text = state.getProperty ("lfo" + juce::String (n) + "Curve").toString();
            if (text.isNotEmpty()) p.find (l)->data = "curve:" + text.toStdString();
        }
        // ilanaSynth's LFOs run once for the synth unless a note restarts or tunes them.
        p.find (l)->perNote = on (s + "_retrig") || on (s + "_key") || i (s + "_trigger") == 0 && on (s + "_retrig");
        p.connect (notesIn, "notes", l, "notes");
        lfos[n] = l;
        return l;
    }

    int msegBoxFor()
    {
        if (msegBox != 0) return msegBox;
        msegBox = add ("mseg", "MSEG");
        for (int k = 1; k <= 4; ++k)
        {
            bind (msegBox, "level" + std::to_string (k), "mseg_level" + std::to_string (k));
            bind (msegBox, "time" + std::to_string (k), "mseg_time" + std::to_string (k));
        }
        bind (msegBox, "rate", "mseg_rate");
        bind (msegBox, "loop", "mseg_loop");
        p.set (msegBox, "retrig", 1.0f);
        p.connect (notesIn, "notes", msegBox, "notes");
        return msegBox;
    }

    int clockShBox()
    {
        if (clockSh != 0) return clockSh;
        clockSh = add ("lfo", "Clocked S&H");
        p.set (clockSh, "shape", (float) LfoShapes::SampleHold);
        p.set (clockSh, "sync", 1.0f);
        p.set (clockSh, "div", (float) std::clamp (i ("clock_div"), 0, 10));
        p.set (clockSh, "trigger", 2.0f); // on the beat
        p.find (clockSh)->perNote = false;
        return clockSh;
    }

    // The box output behind an ilanaSynth mod source, and the factor its
    // range differs by (Key Track: ilanaSynth +-48 keys, Notes In's +-60).
    struct Source
    {
        int box = 0;
        std::string port;
        float scale = 1.0f;
    };
    Source source (int index)
    {
        using S = Mod::Source;
        const auto s = (S) index;
        if (const int lfo = Mod::lfoIndexFor (s); lfo >= 0) return { lfoBox (lfo + 1), "out" };
        if (const int lfo = Mod::lfoBIndexFor (s); lfo >= 0) return { lfoBox (lfo + 1), "out_b" };
        if (const int m = Mod::macroIndexFor (s); m >= 0)
        {
            if (macrosBox == 0) { macrosBox = add ("macros"); p.find (macrosBox)->perNote = false; }
            return { macrosBox, "m" + std::to_string (m + 1) };
        }
        if (s >= S::Env6 && s <= S::Env16) return { envBox ("env" + std::to_string (6 + index - (int) S::Env6)), "out" };
        switch (s)
        {
            case S::AmpEnv:     return { envBox ("amp"), "out" };
            case S::FilterEnv:  return { envBox ("fe"), "out" };
            case S::FilterEnv2: return { envBox ("f2e"), "out" };
            case S::ModEnv:     return { envBox ("me"), "out" };
            case S::Env4:       return { envBox ("e4"), "out" };
            case S::Velocity:   return { notesIn, "velocity" };
            case S::KeyTrack:   return { notesIn, "key", 60.0f / 48.0f };
            case S::Random:     return { notesIn, "random" };
            case S::ModWheel:   return { notesIn, "wheel" };
            case S::Aftertouch: return { notesIn, "pressure" };
            case S::Expression: return { notesIn, "expression" };
            case S::ClockSh:    return { clockShBox(), "out" };
            case S::Mseg:       return { msegBoxFor(), "out" };
            case S::VectorX:    return vectorBox != 0 ? Source { vectorBox, "x" } : Source {};
            case S::VectorY:    return vectorBox != 0 ? Source { vectorBox, "y" } : Source {};
            default:            return {};
        }
    }

    //==========================================================================
    // The oscillators.
    void buildOscillators()
    {
        buildDx7();
        for (int o = 0; o < 6; ++o)
            if (oscBoxes.count (o) == 0) buildOsc (o, oscPrefixes[o]);
        if (oscBoxes.empty() && ! on ("subosc_on") && ! (on ("noise_on") && v ("noise_level") > 0.0f)) note ("No oscillator was on");

        // FM between the oscillators (not the DX7's own): source -> target's FM input.
        std::set<int> fmTargets;
        for (int s = 1; s <= 6; ++s)
            for (int t = 1; t <= 6; ++t)
            {
                const auto id = fmId (s, t);
                const float amount = v (id);
                if (amount == 0.0f && ! routed (id)) continue;
                if (dx7Ops.count (s - 1) != 0 && dx7Ops.count (t - 1) != 0) continue;
                const auto src = oscBoxes.find (s - 1), dst = oscBoxes.find (t - 1);
                if (src == oscBoxes.end() || dst == oscBoxes.end()) continue;
                // OSC IN: a Physical oscillator struck by the others' FM sum, at its IN.
                if (s != t && i (std::string (oscPrefixes[t - 1]) + "_mode") == 1
                    && i (std::string (oscPrefixes[t - 1]) + "_excite") == (int) KarplusStrong::Excite::External
                    && findKind (p.find (dst->second)->kind)->inputIndex ("in") >= 0)
                {
                    const int from = fmSource (s - 1, src->second);
                    if (routed (id))
                    {
                        const int vca = add ("vca", "FM " + std::to_string (s) + ">" + std::to_string (t));
                        bind (vca, "gain", id);
                        p.connect (from, "out", vca, "in");
                        p.connect (vca, "out", dst->second, "in", centrePan);
                    }
                    else p.connect (from, "out", dst->second, "in", amount * centrePan);
                    continue;
                }
                if (p.find (dst->second)->kind != "wavetable")
                {
                    note ("FM into Osc " + std::to_string (t) + " is left out: only a Wavetable box takes FM here");
                    continue;
                }
                if (s == t)
                {
                    bind (dst->second, "feedback", id);
                    if (i (std::string (oscPrefixes[t - 1]) + "_fb_type") == FmFeedback::Cross) note ("Osc " + std::to_string (t) + "'s Cross Pair feedback plays as Plain here");
                    continue;
                }
                fmTargets.insert (dst->second);
                const int from = fmSource (s - 1, src->second);
                if (routed (id))
                {
                    // A route moves this cell: through a VCA whose gain is the cell.
                    const int vca = add ("vca", "FM " + std::to_string (s) + ">" + std::to_string (t));
                    bind (vca, "gain", id);
                    p.connect (from, "out", vca, "in");
                    p.connect (vca, "out", dst->second, "fm", 1.0f);
                }
                else p.connect (from, "out", dst->second, "fm", amount);
            }
        // FM NOISE: one noise (ilanaSynth's FM noise: Colour = white through its
        // one-pole, else a coloured noise) into each oscillator's FM.
        int fmNoiseBox = 0;
        float fmNoiseScale = 1.0f;
        for (int o = 1; o <= 6; ++o)
        {
            const std::string id = "fm_noise" + std::to_string (o);
            if (v (id) == 0.0f && ! routed (id)) continue;
            const auto dst = oscBoxes.find (o - 1);
            if (dst == oscBoxes.end() || p.find (dst->second)->kind != "wavetable")
            {
                note ("FM Noise into Osc " + std::to_string (o) + ": only a Wavetable box takes FM here");
                continue;
            }
            if (fmNoiseBox == 0)
            {
                fmNoiseBox = add ("noise", "FM Noise");
                p.find (fmNoiseBox)->perNote = true;
                const int type = i ("fm_noise_type");
                p.set (fmNoiseBox, "type", (float) std::max (0, type - 1));
                const float colour = type == 0 ? v ("fm_noise_color") : 1.0f;
                p.set (fmNoiseBox, "colour", colour);
                p.set (fmNoiseBox, "level", 1.0f);
                // The box halves its noise and makes up the colour's lost level; the FM noise does neither.
                fmNoiseScale = 2.0f;
                if (colour < 0.999f)
                {
                    const auto cutoff = std::min (0.45 * 48000.0, 200.0 * std::pow (100.0, (double) colour));
                    const auto coeff = (float) (1.0 - std::exp (-6.283185307179586 * cutoff / 48000.0));
                    fmNoiseScale /= std::pow (coeff / (2.0f - coeff), -0.25f);
                }
                p.connect (notesIn, "notes", fmNoiseBox, "notes");
            }
            fmTargets.insert (dst->second);
            if (routed (id))
            {
                const int vca = add ("vca", "FM Noise > " + std::to_string (o));
                bind (vca, "gain", id);
                p.connect (fmNoiseBox, "out", vca, "in");
                p.connect (vca, "out", dst->second, "fm", fmNoiseScale / centrePan);
            }
            else p.connect (fmNoiseBox, "out", dst->second, "fm", v (id) * fmNoiseScale / centrePan);
        }
        for (int box : fmTargets) p.set (box, "fm_amt", centrePan);

        // FM / Ring warps hear the other oscillator (osc 1 hears osc 2; the rest osc 1).
        for (auto& [o, box] : oscBoxes)
        {
            if (p.find (box)->kind != "wavetable") continue;
            const std::string pre = oscPrefixes[o];
            const int w1 = i (pre + "_warp"), w2 = Warp::modeForStageTwoChoice (i (pre + "_warp2"));
            const bool needs = w1 == Warp::Fm || w1 == Warp::Ring || w2 == Warp::Fm || w2 == Warp::Ring;
            if (! needs) continue;
            const auto from = oscBoxes.find (o == 0 ? 1 : 0);
            if (from == oscBoxes.end()) { note ("Osc " + std::to_string (o + 1) + "'s FM / Ring warp has no other oscillator to hear"); continue; }
            p.connect (from->second, "out", box, "warp_in", centrePan);
        }
    }

    // The oscillators in FM / DX7 mode on their Operator Env, as one DX7 box
    // playing them as a DX7 voice: the envelopes byte for byte, the
    // algorithm, feedback and each operator's tuning back in the DX7's terms.
    void buildDx7()
    {
        std::vector<int> ops;
        for (int o = 0; o < 6; ++o)
            if (on (std::string (oscPrefixes[o]) + "_on") && i (std::string (oscPrefixes[o]) + "_mode") == 5)
                ops.push_back (o);
        if (ops.empty()) return;
        // None on the Operator Env: ilanaSynth plays them as sine operators on
        // their own envelopes, which the Wavetable path below does.
        if (std::none_of (ops.begin(), ops.end(), [&] (int o) { return i (std::string (oscPrefixes[o]) + "_amp_env") == OperatorEg::envelopeChoice; }))
            return;

        // The algorithm: as saved, or the DX7 one whose routes the matrix holds.
        int algorithm = i (OperatorEg::dx7AlgorithmId) - 1;
        if (algorithm < 0 || algorithm > 31)
        {
            algorithm = -1;
            for (int a = 0; a < 32 && algorithm < 0; ++a)
            {
                const auto r = Dx7::routing (a);
                bool same = true;
                for (int s = 0; s < 6 && same; ++s)
                    for (int t = 0; t < 6 && same; ++t)
                        if (s != t) same = r.modulates[(size_t) s][(size_t) t] == (v (fmId (s + 1, t + 1)) != 0.0f);
                if (same) algorithm = a;
            }
            if (algorithm < 0)
            {
                // An FM grid that is no DX7 algorithm: the oscillators play as sine
                // Wavetable boxes and the grid becomes cables (buildOscillators).
                note ("The FM / DX7 oscillators' FM grid is no DX7 algorithm: played as sine Wavetables on their FM cables (the Operator Env's DX7 envelopes are left out)");
                return;
            }
        }
        const auto routes = Dx7::routing (algorithm);

        Dx7::Voice voice {};
        for (int k = 0; k < 6; ++k)
        {
            const std::string pre = oscPrefixes[k];
            auto* d = voice.data() + (5 - k) * 21; // operator k + 1
            for (const auto& field : OperatorEg::operatorFields())
                d[field.offset] = (std::uint8_t) std::clamp (i (pre + field.suffix), 0, field.maximum);
            if (std::find (ops.begin(), ops.end(), k) == ops.end()) d[16] = 0; // off: silent
            // Tuning: ratio (coarse 0 = 0.5, fine 0-99 %) or fixed (10^coarse * 10^(fine/100) Hz).
            if (i (pre + "_tune") == 2)
            {
                const double l = std::log10 (std::max (1.0, (double) v (pre + "_fixed_hz")));
                const int coarse = std::clamp ((int) std::floor (l), 0, 3);
                d[17] = 1;
                d[18] = (std::uint8_t) coarse;
                d[19] = (std::uint8_t) std::clamp ((int) std::lround ((l - coarse) * 100.0), 0, 99);
            }
            else
            {
                const double ratio = std::max (0.5, (double) v (pre + "_ratio"));
                const int coarse = ratio < 1.0 ? 0 : std::min (31, (int) std::floor (ratio));
                d[17] = 0;
                d[18] = (std::uint8_t) coarse;
                d[19] = (std::uint8_t) std::clamp ((int) std::lround ((ratio / (coarse == 0 ? 0.5 : coarse) - 1.0) * 100.0), 0, 99);
            }
            // Detune: the cents ilanaSynth's import set at note 60, back to the DX7's -7..+7.
            d[20] = 7;
            if (const double cents = v (pre + "_fine"); cents != 0.0 && d[17] == 0)
            {
                const auto logfreq = 50857777.0 + (double) ((1 << 24) / 12) * 60;
                const auto perStep = 0.0209 * std::exp (-0.396 * logfreq / (1 << 24)) / 7.0 * logfreq / (1 << 24) * 1200.0;
                d[20] = (std::uint8_t) std::clamp (7 + (int) std::lround (cents / perStep), 0, 14);
            }
        }
        for (const auto& field : OperatorEg::voiceFields())
            voice[(size_t) field.offset] = (std::uint8_t) std::clamp (i (field.suffix), 0, field.maximum);
        voice[134] = (std::uint8_t) algorithm;
        if (routes.feedbackOp >= 0)
        {
            const float f = v (fmId (routes.feedbackOp + 1, routes.feedbackOp + 1));
            voice[135] = (std::uint8_t) (f > 0.0f ? std::clamp ((int) std::lround (8.0 + std::log2 ((double) f)), 0, 7) : 0);
        }
        voice[136] = 1; // osc key sync
        // KEY OFFSET is the voice's transpose (the key its scaling follows); the
        // oscillators' SEMI the pitch, here the box's SEMI on top of the transpose.
        const int keyOffset = std::clamp (i (OperatorEg::keyOffsetId), -24, 24);
        voice[144] = (std::uint8_t) (24 + keyOffset);
        const auto name = state.getProperty ("presetName").toString().upToFirstOccurrenceOf (" (", false, false).toUpperCase().substring (0, 10).paddedRight (' ', 10);
        for (int c = 0; c < 10; ++c) voice[(size_t) (145 + c)] = (std::uint8_t) juce::jlimit (32, 126, (int) name[c]);

        const int box = add ("dx7", "DX7");
        p.find (box)->data = dx7VoiceData (voice);
        p.set (box, "voice", 0.0f); // the one voice in its data
        p.set (box, "semi", (float) std::clamp (i (std::string (oscPrefixes[ops[0]]) + "_semi") - keyOffset, -24, 24));
        // ilanaSynth hears a carrier at LEVEL x its envelope x 2 / 16, centred
        // (0.7071 a side; the box plays its mono on both): LEVEL 0.354 here.
        // (On another envelope ilanaSynth drops the x 2: measured, 0.5 matches.)
        p.set (box, "level", i (std::string (oscPrefixes[ops[0]]) + "_amp_env") == OperatorEg::envelopeChoice ? 0.5f / centrePan : 0.5f);
        for (int k = 0; k < 6; ++k)
        {
            const std::string pre = oscPrefixes[k];
            bind (box, "op" + std::to_string (k + 1), pre + "_level", [] (float x) { return std::clamp (x, 0.0f, 1.0f); });
            // Its wavetable (Sine plays the DX7's sine) and frame.
            if (std::find (ops.begin(), ops.end(), k) == ops.end()) continue;
            const int table = Tables::fromIlanaChoice (i (pre + "_table"));
            if (table < 0) note ("Osc " + std::to_string (k + 1) + "'s own wavetable as an FM / DX7 operator plays as a sine here");
            p.set (box, "table" + std::to_string (k + 1), (float) (table < 0 ? 8 : table));
            bind (box, "frame" + std::to_string (k + 1), pre + "_frame");
        }
        // Pitch routes (the first operator's: one pitch for the whole voice here).
        bindRoute (box, "pitch", std::string (oscPrefixes[ops[0]]) + "_pitch_route", [] (float x) { return x; });
        for (size_t k = 1; k < ops.size(); ++k)
            if (routed (std::string (oscPrefixes[ops[k]]) + "_pitch_route") && ! routed (std::string (oscPrefixes[ops[0]]) + "_pitch_route"))
                note ("Pitch routes into one FM / DX7 operator alone are left out (the DX7 box has one pitch)");
        // The LFO knobs take the routes (the wheel's and pressure's vibrato).
        for (auto [mine, theirs] : { std::pair { "lfo_rate", "opeg_lfo_speed" }, { "pmd", "opeg_lfo_pmd" }, { "amd", "opeg_lfo_amd" } })
            bindRoute (box, mine, theirs, [base = (float) i (theirs)] (float x) { return x - base; });
        p.connect (notesIn, "notes", box, "notes");
        for (int k : ops)
        {
            oscBoxes[k] = box;
            dx7Ops.insert (k);
            if (i (std::string (oscPrefixes[k]) + "_amp_env") != OperatorEg::envelopeChoice)
                note ("Osc " + std::to_string (k + 1) + " played FM / DX7 on another envelope: the DX7's own here");
            if (routed (std::string (oscPrefixes[k]) + "_eg_out") || routed (std::string (oscPrefixes[k]) + "_eg_r1") || routed (std::string (oscPrefixes[k]) + "_eg_r4"))
                note ("Routes into the Operator Env's knobs are left out (the DX7 box plays its envelopes as stored)");
        }
        dx7Box = box;
        addToBuses (ops[0], { { box } });
    }

    // The VECTOR pad: a Vector box whose OSC outputs scale the oscillators on its corners.
    void buildVector()
    {
        if (! on ("vec_on")) return;
        vectorBox = add ("vector", "Vector");
        for (auto [mine, theirs] : { std::pair { "x", "vec_x" }, { "y", "vec_y" }, { "shape", "vec_shape" }, { "a", "vec_a" }, { "b", "vec_b" },
                                     { "c", "vec_c" }, { "d", "vec_d" }, { "e", "vec_e" }, { "f", "vec_f" }, { "path", "vec_path" },
                                     { "rate", "vec_rate" }, { "sync", "vec_sync" }, { "div", "vec_div" }, { "drift", "vec_drift" },
                                     { "drift_rate", "vec_drift_rate" } })
            bind (vectorBox, mine, theirs);
        for (int k = 1; k <= 8; ++k)
        {
            bind (vectorBox, "px" + std::to_string (k), "vec_px" + std::to_string (k));
            bind (vectorBox, "py" + std::to_string (k), "vec_py" + std::to_string (k));
        }
        const int shape = std::clamp (i ("vec_shape"), 0, VectorShape::numShapes - 1);
        static const char* corners[] { "vec_a", "vec_b", "vec_c", "vec_d", "vec_e", "vec_f" };
        for (int c = 0; c < VectorShape::cornerCount (shape); ++c) vectorOscs.insert (std::clamp (i (corners[c]), 0, 5));
    }
    // An oscillator on a vector corner: its output through a VCA on the Vector's gain for it.
    int vectorScaled (int osc, int box)
    {
        if (vectorBox == 0 || vectorOscs.count (osc) == 0 || dx7Ops.count (osc) != 0) return box;
        if (auto it = vectorVcas.find (box); it != vectorVcas.end()) return it->second;
        const int vca = add ("vca", "Vector Osc " + std::to_string (osc + 1));
        p.set (vca, "gain", 0.0f);
        p.connect (vectorBox, "osc" + std::to_string (osc + 1), vca, "param:gain", 1.0f);
        p.connect (box, "out", vca, "in");
        vectorVcas[box] = vca;
        return vca;
    }

    // DRIFT: a Drift box (each note's own walk) on every oscillator's FINE,
    // a quarter of a semitone at full AMOUNT, as ilanaSynth's voice plays it.
    void buildDrift()
    {
        if (v ("drift") <= 0.0f && ! routed ("drift")) return;
        std::set<int> boxes;
        for (auto& [index, box] : oscBoxes) boxes.insert (box);
        if (subBox > 0) boxes.insert (subBox);
        if (boxes.empty()) return;
        const int drift = add ("drift", "Drift");
        bind (drift, "amount", "drift", [] (float x) { return std::clamp (x, 0.0f, 1.0f); });
        for (int box : boxes)
        {
            const auto* fine = paramDef (box, "fine");
            if (fine != nullptr && fine->kind == ParamKind::Continuous)
                p.connect (drift, "out", box, "param:fine", 25.0f / (fine->max - fine->min));
            else if (const auto* pitch = paramDef (box, "pitch"); pitch != nullptr)
                p.connect (drift, "out", box, "param:pitch", 0.25f / (pitch->max - pitch->min));
        }
    }

    // Copies every knob the box shares with the oscillator (same id after the prefix).
    void bindSame (int box, const std::string& pre, const std::set<std::string>& skip)
    {
        const auto* kind = findKind (p.find (box)->kind);
        for (auto& par : kind->params)
            if (skip.count (par.id) == 0 && has (pre + "_" + par.id)) bind (box, par.id, pre + "_" + par.id);
    }

    void buildOsc (int index, const std::string& pre)
    {
        if (! on (pre + "_on")) return;
        const auto label = "Osc " + std::to_string (index + 1);
        int mode = i (pre + "_mode");
        int box = 0;
        if (mode == 5) mode = 0; // FM / DX7 without a DX7 algorithm: a Wavetable on the FM grid (sine table at 0)
        if (mode == 0)
        {
            box = add ("wavetable", label);
            bindSame (box, pre, { "table", "oct", "semi", "pos", "fm_amt", "feedback", "fm_mode", "phase_rand", "ratio", "pitch" });
            const int choice = i (pre + "_table");
            int table = i (pre + "_mode") == 5 ? 0 : Tables::fromIlanaChoice (choice);
            if (table < 0) // the preset's own table (drawn, imported or edited)
            {
                const auto doc = patchTable (choice - Tables::numFactory());
                if (doc.empty()) { note (label + "'s own wavetable wasn't in the preset: Basic here"); table = 0; }
                else { p.find (box)->data = doc; table = 0; }
            }
            p.set (box, "table", (float) std::max (0, table));
            bind (box, "pos", pre + "_frame");
            p.set (box, "oct", 0.0f);
            bind (box, "semi", pre + "_semi", [] (float x) { return std::clamp (std::round (x), -24.0f, 24.0f); });
            bindRoute (box, "pitch", pre + "_pitch_route", [] (float x) { return x; });
            bind (box, "ratio", pre + "_ratio", [snap = i (pre + "_ratio_snap")] (float x) { return (float) OscTuning::snapRatio ((double) x, snap); });
            p.set (box, "fm_mode", (float) std::clamp (i ("fm_mode"), 0, 2));
            bind (box, "phase_rand", "unison_random");
            if (i (pre + "_mode") == 5) p.set (box, "table", 0.0f);
            // The warp envelope: an envelope onto both warp amounts.
            if (const int pd = i (pre + "_pd_env"); pd > 0 && v (pre + "_pd_env_amt") != 0.0f)
            {
                const auto src = pd == 17 ? Source { msegBoxFor(), "out" } : Source { envBox (envPrefixFor (pd - 1)), "out" };
                if (src.box != 0)
                {
                    p.connect (src.box, src.port, box, "param:warp_amt", v (pre + "_pd_env_amt"));
                    if (i (pre + "_warp2") != 0) p.connect (src.box, src.port, box, "param:warp2_amt", v (pre + "_pd_env_amt"));
                }
            }
        }
        else if (mode == 1)
        {
            int menu = 0;
            const int excite = i (pre + "_excite");
            const char* kindId = physicalKindFor (excite, menu);
            if (kindId == nullptr) { note (label + "'s exciter has no box"); return; }
            box = add (kindId, label);
            bindSame (box, pre, { "excite", "semi" });
            if (findKind (kindId)->paramIndex ("excite") >= 0) p.set (box, "excite", (float) menu);
            if (Voice::exciterTrimFor (excite, exciterLevels()) != Voice::exciterTrimFor (excite, Voice::currentExciterLevels))
                p.set (box, "trim_old", 1.0f);
            // Unison strings play inside the box (coupled at the bridge), up to eight as in ilanaSynth.
            // (ilanaSynth's Eco quality plays at most four.)
            bind (box, "unison", pre + "_unison", [eco = i ("quality") == 0] (float x) { return std::clamp (x, 1.0f, eco ? 4.0f : 8.0f); });
            if (i (pre + "_unison") > 8) note (label + ": unison " + std::to_string (i (pre + "_unison")) + " is 8 here (as ilanaSynth plays it)");
            bind (box, "semi", pre + "_semi");
            bindRoute (box, "semi", pre + "_pitch_route", [base = v (pre + "_semi")] (float x) { return base + x; });
        }
        else if (mode == 2 || mode == 3)
        {
            box = add (mode == 2 ? "sampler" : "granular", label);
            bindSame (box, pre, { "semi" });
            // A granular oscillator's SAMPLE START routes move its grain position.
            if (mode == 3)
                bindRoute (box, "grain_pos", pre + "_sample_start", [base = v (pre + "_grain_pos"), s0 = v (pre + "_sample_start")] (float x)
                           { return std::clamp (base + (x - s0), 0.0f, 1.0f); });
            bind (box, "semi", pre + "_semi");
            bindRoute (box, "semi", pre + "_pitch_route", [base = v (pre + "_semi")] (float x) { return base + x; });
            const int factory = i (pre + "_sample_factory");
            const auto path = state.getProperty ("osc" + juce::String (index + 1) + "SamplePath").toString().toStdString();
            std::string data = factory > 0 ? "factory:" + std::to_string (factory - 1) : path;
            if (factory == 0)
            {
                const auto embedded = embeddedSample (index, label);
                if (! embedded.empty()) data = embedded;
                else if (path.empty()) note (label + "'s sample wasn't in the preset: the box plays its default");
                else if (! juce::File (juce::String::fromUTF8 (path.c_str())).existsAsFile()) note (label + "'s sample file is missing: " + path);
            }
            p.find (box)->data = data;
            if (i (pre + "_sample_sync") != 0 || i (pre + "_sample_stretch") != 0) note (label + ": sample SYNC / TIME are left out");
            if (i (pre + "_sample_round_robin") != 0 || v (pre + "_sample_vel_blend") != 0.0f) note (label + ": round robin / velocity blend are left out");
        }
        else if (mode == 4)
        {
            box = add ("audio_in", label);
            // The oscillator's level folds into the gain (the box has no level knob).
            const float level = has (pre + "_level") ? v (pre + "_level") : 1.0f;
            if (juce::Decibels::decibelsToGain (v ("in_gain")) * level > 2.0f) note (label + ": Audio In louder than +6 dB is held at +6 dB here");
            bind (box, "gain", "in_gain", [level] (float db) { return std::clamp (juce::Decibels::decibelsToGain (db) * level, 0.0f, 2.0f); });
            if (v (pre + "_pan") != 0.0f) note (label + ": Audio In's pan is left out");
        }
        else return;

        if (findKind (p.find (box)->kind)->inputIndex ("notes") >= 0) p.connect (notesIn, "notes", box, "notes");
        oscBoxes[index] = box;
        const auto copies = (mode == 2 || mode == 3) ? unisonCopies (box, pre, label) : std::vector<int> { box };
        if (has (pre + "_out") && ! on (pre + "_out"))
        {
            // Only feeds FM (and, Osc 2, the ring mod).
            if (index == 1 && (v ("ring_mod") > 0.0f || routed ("ring_mod"))) ringSource = { { vectorScaled (1, box) } };
            return;
        }
        Sig all;
        for (int b : copies) all.push_back ({ b });
        addToBuses (index, all);
    }

    // ilanaSynth's unison on a Physical / Sample / Granular oscillator: up to
    // eight strings (or players), each its own box here, detuned as the
    // unison layout detunes them, the centre ones at full level and the rest
    // at BLEND, together at the level of one.
    std::vector<int> unisonCopies (int box, const std::string& pre, const std::string& label)
    {
        const int count = std::clamp (i (pre + "_unison"), 1, i ("quality") == 0 ? 4 : 8);
        if (i (pre + "_unison") > 8) note (label + ": unison " + std::to_string (i (pre + "_unison")) + " is 8 here (as ilanaSynth plays it)");
        if (count == 1) return { box };
        const int mode = i (pre + "_uni_mode");
        const float detune = v (pre + "_detune"), blend = v (pre + "_uni_blend"), fine = v (pre + "_fine"), level = v (pre + "_level");
        std::vector<float> gains ((size_t) count), cents ((size_t) count);
        float power = 0.0f;
        for (int u = 0; u < count; ++u)
        {
            const float position = (float) u / (float) (count - 1) * 2.0f - 1.0f;
            cents[(size_t) u] = (float) (100.0 * unisonStackInterval (mode, u, count) + unisonDetunePosition (mode, position) * (double) detune);
            const bool centre = u == (count - 1) / 2 || u == count / 2;
            gains[(size_t) u] = centre ? 1.0f : blend;
            power += gains[(size_t) u] * gains[(size_t) u];
        }
        const float norm = 1.0f / std::sqrt (std::max (1.0e-6f, power));
        std::vector<int> boxes;
        const auto original = *p.find (box);
        for (int u = 0; u < count; ++u)
        {
            int b = box;
            if (u > 0)
            {
                b = add (original.kind, label + " " + std::to_string (u + 1));
                p.find (b)->params = original.params;
                p.find (b)->data = original.data;
                p.connect (notesIn, "notes", b, "notes");
                // The copy takes the same routes.
                for (auto& [id, list] : owners)
                {
                    const auto n = list.size();
                    for (size_t k = 0; k < n; ++k)
                        if (list[k].box == box && list[k].param != "fine" && list[k].param != "level" && list[k].param != "pan") list.push_back ({ b, list[k].param, list[k].convert });
                }
            }
            const float g = gains[(size_t) u] * norm, offset = cents[(size_t) u];
            bind (b, "fine", pre + "_fine", [offset] (float x) { return std::clamp (x + offset, -100.0f, 100.0f); });
            bind (b, "level", pre + "_level", [g] (float x) { return x * g; });
            const float position = (float) u / (float) (count - 1) * 2.0f - 1.0f;
            // ilanaSynth adds the string's spread offset to the oscillator's pan.
            bind (b, "pan", pre + "_pan", [position, spreadV = v (pre + "_spread")] (float x) { return std::clamp (x + spreadV * position, -1.0f, 1.0f); });
            bindRoute (b, "pan", pre + "_spread", [position, basePan = v (pre + "_pan")] (float x) { return std::clamp (basePan + x * position, -1.0f, 1.0f); });
            if (std::abs (fine + offset) > 100.0f) note (label + ": a unison string past 100 cents is held at 100 here");
            boxes.push_back (b);
        }
        // (bind on the original added a second fine/level binding: drop the first.)
        for (const char* param : { "fine", "level", "pan" })
        {
            auto& list = owners[pre + "_" + param];
            for (size_t k = 0; k < list.size(); ++k)
                if (list[k].box == box && list[k].param == param) { list.erase (list.begin() + (long) k); break; }
        }
        (void) level;
        return boxes;
    }

    // A wavetable kept in the preset (ilanaSynth's Wavetables child, by slot), as the box's data.
    std::string patchTable (int slot)
    {
        const auto tables = state.getChildWithName ("Wavetables");
        for (int c = 0; c < tables.getNumChildren(); ++c)
        {
            const auto doc = tables.getChild (c);
            if ((int) doc.getProperty ("slot", -1) != slot) continue;
            auto copy = doc.createCopy();
            copy.removeProperty ("slot", nullptr);
            const auto xml = copy.toXmlString();
            juce::MemoryOutputStream encoded;
            return "doc:" + juce::Base64::toBase64 (xml.toRawUTF8(), xml.getNumBytesAsUTF8()).toStdString();
        }
        return {};
    }

    // A sample kept inside the preset (its Samples child): written next to the
    // user's ilanaModule samples as WAV (an SFZ for a multisample).
    std::string embeddedSample (int osc, const std::string& label)
    {
        const auto samples = state.getChildWithName ("Samples");
        juce::ValueTree tree;
        for (int c = 0; c < samples.getNumChildren(); ++c)
            if ((int) samples.getChild (c).getProperty ("osc", -1) == osc) tree = samples.getChild (c);
        if (! tree.isValid()) return {};
        auto dir = sampleDir().getChildFile (juce::File::createLegalFileName (presetName));
        dir.createDirectory();
        auto stem = juce::File::createLegalFileName ("osc" + juce::String (osc + 1) + " " + tree.getProperty ("name").toString());
        if (tree.getNumChildren() == 0)
        {
            const auto wav = dir.getChildFile (stem + ".wav");
            if (! writeWav (tree, wav)) { note (label + "'s sample couldn't be read from the preset"); return {}; }
            return wav.getFullPathName().toStdString();
        }
        juce::String sfz;
        sfz << "// " << tree.getProperty ("name").toString() << ", from the ilanaSynth preset " << juce::String (presetName) << "\n";
        int written = 0;
        for (int z = 0; z < tree.getNumChildren(); ++z)
        {
            const auto zone = tree.getChild (z);
            const auto wav = dir.getChildFile (stem + " " + juce::String (z + 1) + " " + juce::File::createLegalFileName (zone.getProperty ("name").toString()) + ".wav");
            if (! writeWav (zone, wav)) continue;
            sfz << "<region> sample=" << wav.getFileName()
                << " lokey=" << (int) zone.getProperty ("loKey", 0) << " hikey=" << (int) zone.getProperty ("hiKey", 127)
                << " lovel=" << (int) zone.getProperty ("loVel", 1) << " hivel=" << (int) zone.getProperty ("hiVel", 127)
                << " pitch_keycenter=" << juce::roundToInt ((double) zone.getProperty ("root", 60.0));
            const double root = (double) zone.getProperty ("root", 60.0);
            if (const double cents = (root - std::round (root)) * 100.0; std::abs (cents) > 0.5) sfz << " tune=" << juce::roundToInt (-cents);
            if (const double gain = (double) zone.getProperty ("gain", 1.0); gain > 0.0 && std::abs (gain - 1.0) > 1.0e-3)
                sfz << " volume=" << juce::String (juce::Decibels::gainToDecibels (gain), 2);
            if ((bool) zone.getProperty ("loop", false))
                sfz << " loop_mode=loop_continuous loop_start=" << (int) zone.getProperty ("loopStart", 0) << " loop_end=" << (int) zone.getProperty ("loopEnd", 0);
            sfz << "\n";
            ++written;
        }
        if (written == 0) { note (label + "'s multisample couldn't be read from the preset"); return {}; }
        const auto file = dir.getChildFile (stem + ".sfz");
        file.replaceWithText (sfz);
        return file.getFullPathName().toStdString();
    }

    static juce::File sampleDir()
    {
        if (const char* over = std::getenv ("ILM_SAMPLE_DIR"); over != nullptr && *over != 0) return juce::File (juce::String::fromUTF8 (over));
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("ilanaModule").getChildFile ("Samples");
    }

    // ilanaSynth's embedded sample (Bounce.cpp decodeSample): base64 of gzip'd 16-bit interleaved frames.
    static bool writeWav (const juce::ValueTree& tree, const juce::File& file)
    {
        const auto rate = (double) tree.getProperty ("rate", 0.0);
        const auto channels = (int) tree.getProperty ("channels", 0);
        const auto length = (int) tree.getProperty ("length", 0);
        if (! std::isfinite (rate) || rate < 1000.0 || rate > 400000.0 || channels < 1 || channels > 2 || length < 2 || length > (int) (rate * 120.0))
            return false;
        juce::MemoryBlock block;
        if (! block.fromBase64Encoding (tree.getProperty ("data").toString()) || block.getSize() == 0) return false;
        // Check the claimed length against what the data can hold (gzip packs at
        // most ~1032:1) before allocating for it.
        if ((double) length * channels * 2.0 > (double) block.getSize() * 1032.0 + 1024.0) return false;
        juce::MemoryInputStream in (block, false);
        juce::GZIPDecompressorInputStream zip (in);
        juce::AudioBuffer<float> buffer (channels, length);
        for (int n = 0; n < length; ++n)
            for (int ch = 0; ch < channels; ++ch)
            {
                if (zip.isExhausted()) return false;
                buffer.setSample (ch, n, (float) zip.readShort() / 32767.0f);
            }
        file.deleteFile();
        auto stream = file.createOutputStream();
        if (stream == nullptr) return false;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> owned (stream.release());
        std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (owned.get(), rate, (unsigned int) channels, 24, {}, 0));
        if (writer == nullptr) return false;
        owned.release(); // the writer owns it now
        return writer->writeFromAudioSampleBuffer (buffer, 0, length);
    }

    //==========================================================================
    // Buses: what goes into Filter 1, Filter 2, or past both (ilanaSynth's ROUTE).
    // Each oscillator (sub and noise too) is multiplied by its own envelope when
    // any oscillator picks one (ilanaSynth's per-oscillator AMP ENV).
    // ilanaSynth's "alternate amp routing": any oscillator on its own envelope,
    // or the Operator Env playing, and every oscillator is shaped by the
    // envelope it picks while the amp envelope no longer shapes the voice.
    bool perOscEnvs()
    {
        if (! dx7Ops.empty()) return true;
        for (int o = 0; o < 6; ++o)
            if (on (std::string (oscPrefixes[o]) + "_on") && i (std::string (oscPrefixes[o]) + "_amp_env") != 0
                && dx7Ops.count (o) == 0)
                return true;
        return false;
    }

    // An oscillator as an FM source: with per-oscillator envelopes (or the
    // Operator Env) ilanaSynth's modulators are shaped by their envelope too,
    // so its own VCA on that envelope; else the box itself.
    int fmSource (int osc, int box)
    {
        box = vectorScaled (osc, box);
        if (! perOscEnvs() || dx7Ops.count (osc) != 0) return box;
        if (auto it = fmVcas.find (osc); it != fmVcas.end()) return it->second;
        int envIndex = std::clamp (i (std::string (oscPrefixes[osc]) + "_amp_env"), 0, 17);
        if (envIndex == 17) envIndex = 0;
        const int vca = add ("vca", "Osc " + std::to_string (osc + 1) + " FM Env");
        p.set (vca, "gain", 0.0f);
        const auto src = envIndex == 16 ? Source { msegBoxFor(), "out" } : Source { envBox (envPrefixFor (envIndex)), "out" };
        if (src.box != 0) p.connect (src.box, src.port, vca, "param:gain", 1.0f);
        p.connect (box, "out", vca, "in");
        fmVcas[osc] = vca;
        return vca;
    }

    Sig throughEnv (int envIndex, const Sig& in)
    {
        if (! perOscEnvs() || envIndex < 0) return in;
        auto it = envVcas.find (envIndex);
        if (it == envVcas.end())
        {
            const int vca = add ("vca", "Osc Env " + std::to_string (envIndex + 1));
            p.set (vca, "gain", 0.0f);
            const auto src = envIndex == 16 ? Source { msegBoxFor(), "out" } : Source { envBox (envPrefixFor (envIndex)), "out" };
            if (src.box != 0) p.connect (src.box, src.port, vca, "param:gain", 1.0f);
            it = envVcas.emplace (envIndex, vca).first;
        }
        wire (in, it->second, "in");
        return { { it->second } };
    }

    // route: 0 Default, 1 Filter 1, 2 Filter 2, 3 No filter, 4 Both.
    void addToBuses (int osc, const Sig& in, int routeOverride = -1)
    {
        Sig s = in;
        if (osc >= 0 && vectorBox != 0 && vectorOscs.count (osc) != 0 && dx7Ops.count (osc) == 0)
        {
            s.clear();
            for (const auto& t : in) s.push_back ({ vectorScaled (osc, t.box), "out", t.gain });
        }
        int envIndex = 0;
        int route = routeOverride;
        if (osc >= 0)
        {
            const std::string pre = oscPrefixes[osc];
            envIndex = std::clamp (i (pre + "_amp_env"), 0, 17);
            // The DX7 box on the Operator Env: its own envelopes are its level.
            if (dx7Ops.count (osc) != 0 && envIndex == OperatorEg::envelopeChoice) envIndex = -1;
            if (envIndex == 17) envIndex = 0;
            if (route < 0) route = i (pre + "_route");
        }
        // Ring mod works on the buses osc 1 and 2 feed (bus * (1 - r + r * osc 2)).
        const bool ring = (osc == 0 || osc == 1) && (v ("ring_mod") > 0.0f || routed ("ring_mod"));
        if (osc == 1 && ring) ringSource = s;
        const auto signal = throughEnv (envIndex, s);
        preFilter = preFilter + signal; // each once (BODY hears them all, before the filters)
        const bool parallel = on ("filters_parallel");
        auto put = [&] (int bus)
        {
            if (ring) ringBuses[bus] = ringBuses[bus] + signal;
            else buses[bus] = buses[bus] + signal;
        };
        if (routing.on)
        {
            // The ROUTING cables: one bus per distinct set of destinations (sub + noise share one).
            const int bus = routing.busOf[(size_t) (osc >= 0 ? osc : VoiceRouting::subNoiseSource)];
            if (bus != VoiceRouting::mutedBus) put (bus);
            return;
        }
        switch (route)
        {
            case 1: put (0); break;
            case 2: put (1); break;
            case 3: put (2); break;
            case 4: put (0); if (parallel) put (1); break;
            default: put (0); if (parallel) put (1); break;
        }
        if (route == 2 || (parallel && route != 1 && route != 3)) needFilter2 = true;
    }

    //==========================================================================
    // Filters, WEST, BODY, the amp.
    int filterBox (const std::string& f, const std::string& label)
    {
        const int b = add ("filter", label);
        bind (b, "type", f + "_type");
        bind (b, "cutoff", f + "_cutoff");
        bind (b, "reso", f + "_reso");
        bind (b, "morph", f + "_morph");
        bind (b, "drive", f + "_drive", [] (float x) { return std::clamp ((x - 1.0f) / 9.0f, 0.0f, 1.0f); });
        p.set (b, "slope24", i (f + "_slope") == 1 ? 1.0f : 0.0f);
        bind (b, "keytrack", f + "_keytrack");
        // AUDIO FM: Osc 2 moves the cutoff at audio rate, FM x 4 octaves at full swing.
        if (const float fm = v (f + "_fm"); fm != 0.0f)
        {
            if (const auto o2 = oscBoxes.find (1); o2 != oscBoxes.end() && dx7Ops.count (1) == 0)
                p.connect (fmSource (1, o2->second), "out", b, "param:cutoff", 4.0f * fm * centrePan / Mod::Range::cutoffOctaves);
            if (routed (f + "_fm_route")) note (std::string ("Routes into Filter ") + (f[1] == '1' ? "1" : "2") + "'s FM are left out");
        }
        const auto envPrefix = f == "f1" ? std::string ("fe") : std::string ("f2e");
        const float oct = v (f + "_env");
        if (routed (f + "_env"))
        {
            // The env amount moves: the envelope times a knob (Math), then the cutoff.
            const int math = add ("math", label + " Env Amt");
            p.set (math, "op", 2.0f);
            bind (math, "b", f + "_env", [] (float o) { return std::clamp (o / Mod::Range::cutoffOctaves, -1.0f, 1.0f); });
            p.connect (envBox (envPrefix), "out", math, "a");
            p.connect (math, "out", b, "param:cutoff", 1.0f);
        }
        else if (oct != 0.0f)
            p.connect (envBox (envPrefix), "out", b, "param:cutoff", std::clamp (oct / Mod::Range::cutoffOctaves, -1.0f, 1.0f));
        if (routed (f + "_fm_route")) note ("Routes into Filter FM are left out");
        return b;
    }

    void buildVoiceEnd()
    {
        // Sub and noise (the SUB / NOISE card) join the buses on the amp envelope.
        if (on ("subosc_on"))
        {
            const int sub = add ("sub", "Sub");
            bind (sub, "shape", "sub_shape");
            bind (sub, "octave", "sub_octave");
            bind (sub, "colour", "sub_colour");
            bind (sub, "level", "subosc_level");
            p.connect (notesIn, "notes", sub, "notes");
            addToBuses (-1, { { sub } }, i ("subosc_route"));
            subBox = sub;
        }
        if (on ("noise_on") && (v ("noise_level") > 0.0f || routed ("noise_level")))
        {
            const int noise = add ("noise", "Noise");
            bind (noise, "type", "noise_type");
            bind (noise, "colour", "noise_color");
            bind (noise, "level", "noise_level");
            p.connect (notesIn, "notes", noise, "notes");
            addToBuses (-1, { { noise } }, 0);
        }

        // Ring mod on the buses osc 1 and 2 fed.
        for (int bus = 0; bus < VoiceRouting::maxBuses; ++bus)
        {
            if (ringBuses[bus].empty()) continue;
            if (ringSource.empty()) { buses[bus] = buses[bus] + ringBuses[bus]; continue; }
            const int ring = add ("ring", "Ring Mod");
            bind (ring, "amount", "ring_mod");
            wire (ringBuses[bus], ring, "in");
            wire (scaled (ringSource, centrePan), ring, "mod");
            buses[bus] = buses[bus] + Sig { { ring } };
        }

        const bool parallel = on ("filters_parallel");
        // Filter 2 off (f2_on) passes its bus through, as does a wide-open one (left out to save a box).
        const bool f2Used = on ("f2_on")
                            && (i ("f2_type") != 0 || v ("f2_cutoff") < 19990.0f || v ("f2_reso") > 0.0f || v ("f2_env") != 0.0f
                                || routed ("f2_cutoff") || routed ("f2_reso") || routed ("f2_env") || routed ("f2_morph"));
        const bool body = on ("res_on") && (v ("res_amount") > 0.001f || routed ("res_amount"));
        const bool classic = i ("body_type") == 0;
        const bool bodyInChain = routing.on && routing.used[VoiceRouting::body];
        int bodyBox = 0;
        Sig afterFilters;
        if (routing.on) afterFilters = cableStages (f2Used, body, classic, bodyBox);
        else
        {
            const bool westReplacesF2 = on ("west_on") && i ("west_pos") == 1;
            filter1 = filterBox ("f1", "Filter 1");
            wire (buses[0], filter1, "in");
            Sig second; // what Filter 2's place gives
            if (westReplacesF2) second = west (parallel ? buses[1] : Sig { { filter1 } } + buses[1]);
            else if (f2Used)
            {
                filter2 = filterBox ("f2", "Filter 2");
                if (! parallel) p.connect (filter1, "out", filter2, "in");
                wire (buses[1], filter2, "in");
                second = { { filter2 } };
            }
            else second = parallel ? buses[1] : Sig { { filter1 } } + buses[1];
            if (parallel)
            {
                const float bal = v ("filter_balance");
                afterFilters = Sig { { filter1, "out", std::min (1.0f, 1.0f - bal) * 0.70710678f } } + scaled (second, std::min (1.0f, 1.0f + bal) * 0.70710678f);
                if (routed ("filter_balance")) note ("Routes into Filter Balance are left out");
            }
            else afterFilters = second;
            afterFilters = afterFilters + buses[2];
            if (on ("west_on") && ! westReplacesF2) afterFilters = west (afterFilters);
        }

        // BODY. Classic (type 0) rings in line after the filters. The material
        // bodies hear every oscillator before the filters, struck through the
        // amp envelope, and ring on after it: the dry voice keeps 1 - AMOUNT.
        // (Cabled into the chain, it ran among the cables above.)
        if (body && ! bodyInChain)
        {
            bodyBox = makeBody();
            if (classic)
            {
                bind (bodyBox, "amount", "res_amount");
                wire (afterFilters, bodyBox, "in");
                afterFilters = { { bodyBox } };
            }
            else
            {
                p.set (bodyBox, "amount", 1.0f);
                wire (bodyExcite(), bodyBox, "in");
                if (v ("body_coupling") > 0.0f && i ("body_coupling_mode") > 1) note ("BODY coupling back into the strings is left out (the strings still ring the body)");
            }
        }

        // The amp: per-oscillator envelopes already shaped each one; otherwise the amp envelope here.
        vca = add ("vca", "Amp");
        wire (afterFilters, vca, "in");
        if (perOscEnvs())
        {
            p.set (vca, "gain", 1.0f);
            const float vel = v ("amp_velocity");
            if (vel > 0.0f) { p.set (vca, "gain", 1.0f - vel); p.connect (notesIn, "velocity", vca, "param:gain", vel); }
        }
        else
        {
            p.set (vca, "gain", 0.0f);
            p.connect (envBox ("amp"), "out", vca, "param:gain", 1.0f);
        }
        voiceOut = { { vca } };
        if (body && ! classic && ! bodyInChain)
        {
            const float amount = std::clamp (v ("res_amount"), 0.0f, 1.0f);
            if (routed ("res_amount"))
            {
                // A routed AMOUNT: a Crossfade (linear) from the dry voice to the body.
                const int x = add ("xfade", "Body Amount");
                p.set (x, "law", 0.0f);
                bind (x, "mix", "res_amount", [] (float a) { return std::clamp (a, 0.0f, 1.0f); });
                p.connect (vca, "out", x, "a");
                p.connect (bodyBox, "out", x, "b");
                voiceOut = { { x } };
            }
            else voiceOut = Sig { { vca, "out", 1.0f - amount }, { bodyBox, "out", amount } };
        }
        // AMP LEVEL routes scale the voice by 1 + route (0..2): a VCA at half, doubled after.
        if (routed ("amp_level_route"))
        {
            const int level = add ("vca", "Amp Level");
            p.set (level, "gain", 0.5f);
            bindRoute (level, "gain", "amp_level_route", [] (float x) { return 0.5f * (1.0f + x); });
            wire (voiceOut, level, "in");
            voiceOut = { { level, "out", 2.0f } };
        }
    }

    // ilanaSynth's BODY box (its knobs; the AMOUNT and the input are the caller's).
    int makeBody()
    {
        const int bodyBox = add ("body", "BODY");
        bind (bodyBox, "type", "body_type");
        bind (bodyBox, "decay", "res_decay");
        bind (bodyBox, "material", "body_material");
        bind (bodyBox, "size", "body_size");
        bind (bodyBox, "offset", "res_offset");
        bind (bodyBox, "keytrack", "res_keytrack");
        // BRIDGE coupling strikes the body as each note starts (with a string playing).
        bool strings = false;
        for (auto& [o, box] : oscBoxes) strings = strings || (i (std::string (oscPrefixes[o]) + "_mode") == 1 && dx7Ops.count (o) == 0);
        p.set (bodyBox, "strike", i ("body_type") != 0 && i ("body_coupling_mode") == 1 && strings ? std::clamp (v ("body_coupling"), 0.0f, 1.0f) : 0.0f);
        bind (bodyBox, "quality", "quality");
        bind (bodyBox, "legacy", "body_legacy_level");
        p.connect (notesIn, "notes", bodyBox, "notes");
        return bodyBox;
    }

    // What strikes a material body: every oscillator before the filters,
    // through the amp envelope (a share of it with coupling mode 1).
    Sig bodyExcite()
    {
        const int excite = add ("vca", "Body Excite");
        p.connect (envBox ("amp"), "out", excite, "param:gain", 1.0f);
        p.set (excite, "gain", 0.0f);
        float share = 1.0f;
        const bool bridge = i ("body_coupling_mode") == 1;
        if (bridge)
            share = on ("body_legacy_level") ? 0.2f : 0.2f + 0.8f * (1.0f - v ("body_coupling"));
        wire (scaled (preFilter, share), excite, "in");
        // BRIDGE coupling: each string's bridge force (its raw sound, before
        // its level and pan) at COUPLE x 0.2 rings the body too. Added onto
        // the mix cable when the string already reaches the body that way.
        if (const float couple = v ("body_coupling"); bridge && couple > 0.0f)
            for (auto& [o, box] : oscBoxes)
                if (i (std::string (oscPrefixes[o]) + "_mode") == 1 && dx7Ops.count (o) == 0)
                {
                    const float level = std::max (0.05f, v (std::string (oscPrefixes[o]) + "_level"));
                    const float depth = couple * 0.2f / (centrePan * level);
                    bool added = false;
                    for (auto& c : p.cables)
                        if (c.fromId == box && c.fromPort == "out" && c.toId == excite && c.toPort == "in")
                        {
                            c.depth += depth;
                            added = true;
                        }
                    if (! added) p.connect (box, "out", excite, "in", depth);
                }
        return { { excite } };
    }

    // The ROUTING cables (VoiceRouting): the used stages in order, each
    // hearing the buses and stages cabled into it, OUT what reaches it. Two
    // filters into one place mix as PARALLEL does (BALANCE, 0.7071).
    Sig cableStages (bool f2Used, bool body, bool classic, int& bodyBox)
    {
        using namespace VoiceRouting;
        Sig node[numStages + 1];
        for (int bus = 0; bus < routing.numBuses; ++bus)
            for (int n = 0; n <= numStages; ++n)
                if ((routing.busMask[(size_t) bus] & bitOf (n)) != 0) node[n] = node[n] + buses[bus];
        const float bal = v ("filter_balance");
        const float gain1 = std::min (1.0f, 1.0f - bal) * 0.70710678f, gain2 = std::min (1.0f, 1.0f + bal) * 0.70710678f;
        for (int k = 0; k < routing.numOrdered; ++k)
        {
            const int stage = routing.order[(size_t) k];
            Sig out;
            if (stage == f1)
            {
                filter1 = filterBox ("f1", "Filter 1");
                wire (node[stage], filter1, "in");
                out = { { filter1 } };
            }
            else if (stage == f2)
            {
                if (f2Used)
                {
                    filter2 = filterBox ("f2", "Filter 2");
                    wire (node[stage], filter2, "in");
                    out = { { filter2 } };
                }
                else out = node[stage];
            }
            else if (stage == VoiceRouting::west) out = on ("west_on") ? this->west (node[stage]) : node[stage];
            else if (body)
            {
                bodyBox = makeBody();
                if (classic)
                {
                    bind (bodyBox, "amount", "res_amount");
                    wire (node[stage], bodyBox, "in");
                    out = { { bodyBox } };
                }
                else
                {
                    // A material body in the chain: struck as ever and rung by a share of the audio, then mixed with the dry.
                    p.set (bodyBox, "amount", 1.0f);
                    wire (bodyExcite() + scaled (node[stage], bodyAudioShare), bodyBox, "in");
                    const float amount = std::clamp (v ("res_amount"), 0.0f, 1.0f);
                    if (routed ("res_amount"))
                    {
                        const auto dry = node[stage].size() == 1 ? node[stage] : junction (node[stage], "Body Dry");
                        const int x = add ("xfade", "Body Amount");
                        p.set (x, "law", 0.0f);
                        bind (x, "mix", "res_amount", [] (float a) { return std::clamp (a, 0.0f, 1.0f); });
                        wire (dry, x, "a");
                        p.connect (bodyBox, "out", x, "b");
                        out = { { x } };
                    }
                    else out = scaled (node[stage], 1.0f - amount) + Sig { { bodyBox, "out", amount } };
                }
            }
            else out = node[stage];
            const auto paired = stage == f1 || stage == f2 ? routing.filterPairInto : 0;
            for (int n = 0; n <= numStages; ++n)
                if ((routing.stageOut[(size_t) stage] & bitOf (n)) != 0)
                    node[n] = node[n] + ((paired & bitOf (n)) != 0 ? scaled (out, stage == f1 ? gain1 : gain2) : out);
        }
        return node[VoiceRouting::out];
    }

    Sig west (const Sig& in)
    {
        const int w = add ("west", "WEST");
        bind (w, "fold", "west_fold");
        bind (w, "symmetry", "west_sym");
        bind (w, "stages", "west_stages");
        bind (w, "mode", "west_mode");
        bind (w, "decay", "west_decay");
        bind (w, "resonance", "west_res");
        bind (w, "strike", "west_strike");
        bind (w, "open", "west_open");
        p.connect (notesIn, "notes", w, "notes");
        wire (in, w, "in");
        if (const int src = i ("west_src"); src > 0)
        {
            const auto s = source (src);
            if (s.box != 0) p.connect (s.box, s.port, w, "control", 1.0f);
            else note ("WEST's strike source has no box here: struck by the notes");
        }
        return { { w } };
    }

    //==========================================================================
    // The FX rack: the patcher's graph when it is on, else SERIES or PARALLEL.
    const KindDef* fxKind (int type) const
    {
        if (type == 30) return findKind ("aw_fx");
        for (auto& k : catalog())
            if (k.fxType == type) return &k;
        return nullptr;
    }

    // A box for the effect in slot s (1-based), its knobs from the slot's own
    // instance values or the type's parameters. Returns 0 if it has no box.
    int fxBox (int slot, const FxPatchData::Instance* instance)
    {
        const auto s = "fx_slot" + std::to_string (slot);
        const int type = i (s);
        const auto* kind = fxKind (type);
        if (kind == nullptr) { note ("FX slot " + std::to_string (slot) + ": this effect has no box yet"); return 0; }
        const int fx = add (kind->id);
        std::map<std::string, float> own;
        if (instance != nullptr && instance->hasValues && instance->type == type)
            for (auto& [id, value] : instance->values) own[id.toStdString()] = value;
        auto valueOf = [&] (const std::string& id) { return own.count (id) != 0 ? own[id] : v (id); };
        if (type == 30)
        {
            static const std::pair<const char*, const char*> aw[] { { "algorithm", "fx_aw_algo" }, { "k1", "fx_aw_p1" }, { "k2", "fx_aw_p2" },
                                                                    { "k3", "fx_aw_p3" }, { "k4", "fx_aw_p4" }, { "k5", "fx_aw_p5" }, { "mix", "fx_aw_mix" } };
            for (auto [param, id] : aw)
            {
                p.set (fx, param, valueOf (id));
                if (own.count (id) == 0) owners[id].push_back ({ fx, param, [] (float x) { return x; } });
            }
        }
        else
            for (auto& par : kind->params)
            {
                if (! has (par.id) && own.count (par.id) == 0) continue;
                p.set (fx, par.id, std::clamp (valueOf (par.id), par.min, par.max));
                if (own.count (par.id) == 0) owners[par.id].push_back ({ fx, par.id, [] (float x) { return x; } });
            }
        if (i (s + "_band") != 0) note ("FX slot " + std::to_string (slot) + " worked on one band only: the whole signal here");
        if (on (s + "_solo")) note ("FX slot " + std::to_string (slot) + " was soloed: playing with the rest here");
        fxBySlot[slot] = fx;
        return fx;
    }

    // MASTER plus the preset's own level (output_trim), in dB, as ilanaSynth sums them.
    float masterDb() const { return v ("master") + v ("output_trim"); }
    float masterBoost() const { return std::max (1.0f, juce::Decibels::decibelsToGain (masterDb())); }

    bool slotWorks (int slot) const
    {
        const auto s = "fx_slot" + std::to_string (slot);
        return i (s) > 0 && ! on (s + "_bypass");
    }

    // An effect in its slot's BLEND (fx_slotN_mix): wet at the blend plus dry at the rest.
    Sig slotSignal (int slot, const Sig& in, const FxPatchData::Instance* instance)
    {
        const int fx = fxBox (slot, instance);
        if (fx == 0) return in;
        const auto s = "fx_slot" + std::to_string (slot);
        const float blend = std::clamp (v (s + "_mix"), 0.0f, 1.0f);
        if (blend >= 0.999f && ! routed (s + "_mix")) { wire (in, fx, "in"); return { { fx } }; }
        const auto dry = in.size() == 1 ? in : junction (in, "FX " + std::to_string (slot) + " In", false);
        wire (dry, fx, "in");
        if (routed (s + "_mix"))
        {
            // A routed BLEND: a Crossfade (linear, as ilanaSynth's) whose MIX takes the routes.
            const int x = add ("xfade", "FX " + std::to_string (slot) + " Blend");
            p.find (x)->perNote = false;
            p.set (x, "law", 0.0f);
            bind (x, "mix", s + "_mix", [] (float b) { return std::clamp (b, 0.0f, 1.0f); });
            wire (dry, x, "a");
            p.connect (fx, "out", x, "b");
            return { { x } };
        }
        return scaled (dry, 1.0f - blend) + Sig { { fx, "out", blend } };
    }

    void buildFx()
    {
        const auto fxTree = state.getChildWithName (FxPatchData::patchTag);
        const auto fxPatch = fxTree.isValid() ? FxPatchData::fromValueTree (fxTree) : FxPatchData::Patch {};
        auto instanceFor = [&] (int slot) -> const FxPatchData::Instance* { return &fxPatch.slots[(size_t) (slot - 1)]; };
        // The piano extras and the sympathetic strings run on the voices' sum, before the FX.
        const bool keysUsed = on ("sb_on") || v ("pedal_res") > 0.0f || v ("mech_key") > 0.0f || v ("mech_damper") > 0.0f || v ("mech_pedal") > 0.0f;
        if (keysUsed)
        {
            const int keys = add ("acoustic_keys", "Acoustic Keys");
            p.set (keys, "board", on ("sb_on") ? 1.0f : 0.0f);
            bind (keys, "model", "sb_model");
            for (auto [mine, theirs] : { std::pair { "mix", "sb_mix" }, { "tone", "sb_tone" }, { "size", "sb_size" }, { "pedal_res", "pedal_res" },
                                         { "stretch", "stretch" }, { "key", "mech_key" }, { "damper", "mech_damper" }, { "pedal", "mech_pedal" } })
                bind (keys, mine, theirs);
            wire (junction (voiceOut, "Voices", false), keys, "in");
            voiceOut = { { keys } };
        }
        if (on ("sym_on") && v ("sym_amount") > 0.0f)
        {
            const int sym = add ("sympathetic", "Sympathetic");
            for (auto [mine, theirs] : { std::pair { "amount", "sym_amount" }, { "decay", "sym_decay" }, { "count", "sym_count" },
                                         { "scale", "gen_scale" }, { "root", "gen_root" }, { "manual", "sym_manual" } })
                bind (sym, mine, theirs);
            for (int s = 1; s <= 6; ++s) bind (sym, "note" + std::to_string (s), "sym_note" + std::to_string (s));
            wire (keysUsed ? voiceOut : junction (voiceOut, "Voices", false), sym, "in");
            voiceOut = { { sym } };
        }
        // ilanaSynth's DC blocker before the effects (the Out box runs the one after them).
        {
            const int dc = add ("dc_block", "DC Block");
            wire (voiceOut, dc, "in"); // (a ONCE box: the voices sum into it)
            voiceOut = { { dc } };
        }
        Sig signal = voiceOut;

        if (on ("fx_patcher") && fxPatch.hasGraph)
        {
            // The graph: every node a box (slots by ref), cables with their gains, loops kept.
            std::map<PatchGraph::NodeId, int> into;  // a node's input junction (or its box)
            std::map<PatchGraph::NodeId, Sig> outOf; // what a node's output is
            outOf[PatchGraph::inputNodeId] = voiceOut;
            for (const auto& node : fxPatch.graph.nodes())
            {
                if (node.isInput() || node.id == PatchGraph::outputNodeId) continue;
                const int slot = node.ref;
                if (slot < 1 || slot > 10 || ! slotWorks (slot) || node.bypassed)
                {
                    const auto j = junction ({}, node.bypassed ? "Bypassed" : "Through", false);
                    into[node.id] = j[0].box;
                    outOf[node.id] = j;
                    continue;
                }
                const int jIn = junction ({}, "FX " + std::to_string (slot) + " In", false)[0].box;
                into[node.id] = jIn;
                outOf[node.id] = slotSignal (slot, { { jIn } }, instanceFor (slot));
            }
            out = add ("out", "Out");
            const float boost = masterBoost();
            bool reachesOut = false;
            // ilanaSynth's loop guards: what a loop's closing cable carries passes a
            // limiter at 0 dBFS (before the cable's gain), and so does the output of a
            // graph with a loop.
            const auto plan = PatchGraph::compile (fxPatch.graph);
            std::set<int> loopCables;
            for (const auto& loop : plan.loops) loopCables.insert (loop.cable);
            int outGuard = 0;
            if (plan.hasFeedback())
            {
                outGuard = add ("loop_guard", "Output Guard");
                p.connect (outGuard, "out", out, "in", boost);
            }
            const auto& cables = fxPatch.graph.cables();
            for (size_t ci = 0; ci < cables.size(); ++ci)
            {
                const auto& c = cables[ci];
                auto from = outOf.find (c.from.node);
                if (from == outOf.end()) continue;
                Sig source = from->second;
                if (loopCables.count ((int) ci) != 0)
                {
                    const int guard = add ("loop_guard", "Loop Guard");
                    wire (source, guard, "in");
                    source = { { guard } };
                }
                if (c.to.node == PatchGraph::outputNodeId)
                {
                    if (outGuard != 0) wire (scaled (source, c.gain), outGuard, "in");
                    else wire (scaled (source, c.gain * boost), out, "in");
                    reachesOut = true;
                    continue;
                }
                if (auto to = into.find (c.to.node); to != into.end()) wire (scaled (source, c.gain), to->second, "in");
            }
            if (! reachesOut) note ("The FX graph had no cable to its output: silent there too");
            // Junctions with one input collapse in the layout only; the sound is the same.
        }
        else
        {
            const bool parallel = i ("fx_routing") == 1;
            Sig sum;
            int working = 0;
            for (int slot = 1; slot <= 10; ++slot)
            {
                if (i ("fx_slot" + std::to_string (slot)) <= 0) continue;
                if (! slotWorks (slot)) { note ("FX slot " + std::to_string (slot) + " was bypassed: left out"); continue; }
                if (parallel) { sum = sum + slotSignal (slot, voiceOut, instanceFor (slot)); ++working; }
                else signal = slotSignal (slot, signal, instanceFor (slot));
            }
            if (parallel && working > 0) signal = scaled (sum, 1.0f / (float) working);
            out = add ("out", "Out");
            wire (scaled (signal, masterBoost()), out, "in");
        }
        // MASTER: the Out's level up to 0 dB; above it, the cables into Out carry the rest.
        bind (out, "level", "master", [trim = v ("output_trim")] (float db) { return std::clamp (juce::Decibels::decibelsToGain (db + trim), 0.0f, 1.0f); });
        p.set (out, "clip", on ("master_clip") ? 1.0f : 0.0f);
        bind (out, "clip_gain", "master_clip_gain");
        p.set (out, "dc_block", 1.0f);

        // The FX LFOs (the patcher's LFO boxes) and what they move.
        std::map<int, int> fxLfoBoxes;
        for (const auto& lfo : fxPatch.lfos)
        {
            const auto& st = lfo.settings;
            const int l = add ("lfo", "FX LFO " + std::to_string (lfo.id));
            p.find (l)->perNote = false;
            p.set (l, "shape", (float) FxLfo::shapeOf (st.shape));
            p.set (l, "rate", std::clamp (st.rateHz, 0.01f, 50.0f));
            p.set (l, "sync", st.sync ? 1.0f : 0.0f);
            if (st.division < 3) note ("FX LFO " + std::to_string (lfo.id) + "'s multi-bar division is 1/1 here");
            p.set (l, "div", (float) std::clamp (st.division - 3, 0, 10));
            p.set (l, "phase", st.phase);
            p.set (l, "smooth", st.smooth);
            p.set (l, "retrig", st.retrig ? 1.0f : 0.0f);
            p.set (l, "trigger", st.retrig ? 0.0f : 1.0f);
            juce::String draw;
            for (size_t k = 0; k < st.drawn.size(); ++k) draw << (k == 0 ? "" : ",") << juce::String (st.drawn[k], 4);
            p.find (l)->data = "draw:" + draw.toStdString();
            int port = l;
            if (! st.bipolar)
            {
                port = add ("mod_shaper", "FX LFO " + std::to_string (lfo.id) + " 0..1");
                p.find (port)->perNote = false;
                p.set (port, "polarity", 1.0f);
                p.set (port, "source", 1.0f);
                p.connect (l, "out", port, "in");
            }
            fxLfoBoxes[lfo.id] = port;
        }
        for (const auto& route : fxPatch.lfoRoutes)
        {
            const auto lfo = fxLfoBoxes.find (route.lfo);
            const auto fx = fxBySlot.find (route.slot + 1);
            const auto* settings = fxPatch.findLfo (route.lfo);
            if (lfo == fxLfoBoxes.end() || fx == fxBySlot.end() || settings == nullptr) continue;
            if (route.param == FxPatchData::mixParam) { note ("An FX LFO on a slot's BLEND is left out"); continue; }
            const auto param = route.param.toStdString() == "fx_aw_algo" ? std::string ("algorithm") : route.param.toStdString();
            const auto* def = paramDef (fx->second, param);
            if (def == nullptr) { note ("An FX LFO on " + param + " has no knob here"); continue; }
            if (def->kind != ParamKind::Continuous) { note ("An FX LFO on " + param + " is left out (ilanaSynth ignores routes to a choice or toggle)"); continue; }
            p.connect (lfo->second, "out", fx->second, "param:" + param, route.amount * settings->settings.depth);
        }
    }

    //==========================================================================
    // The mod matrix.
    struct Slot
    {
        int index = 0, src = 0, dst = 0, aux = 0, polarity = 0;
        float amount = 0.0f, curve = 0.0f;
        std::string remap;
        DestSpec dest;
    };
    std::vector<Slot> slots;
    std::set<std::string> routedIds;
    bool routed (const std::string& id) const { return routedIds.count (id) != 0; }

    // The ilanaSynth parameter an explicit destination moves (Mod::Destination), and how far.
    DestSpec explicitDest (int d) const
    {
        using D = Mod::Destination;
        const auto dest = (D) d;
        const std::string name = d < (int) (sizeof (ilanaModDests) / sizeof (ilanaModDests[0])) ? ilanaModDests[d] : "";
        // Per oscillator: the table OscSlots.cpp keeps.
        static const D oscTable[6][10] {
            { D::Osc1Pitch, D::Osc1Frame, D::Osc1Level, D::Osc1SampleStart, D::Osc1SampleEnd, D::Osc1Detune, D::Osc1Pan, D::Osc1Warp, D::Osc1Blend, D::Osc1Spread },
            { D::Osc2Pitch, D::Osc2Frame, D::Osc2Level, D::Osc2SampleStart, D::Osc2SampleEnd, D::Osc2Detune, D::Osc2Pan, D::Osc2Warp, D::Osc2Blend, D::Osc2Spread },
            { D::SubPitch, D::SubFrame, D::SubLevel, D::SubSampleStart, D::SubSampleEnd, D::SubDetune, D::SubPan, D::SubWarp, D::SubBlend, D::SubSpread },
            { D::Osc4Pitch, D::Osc4Frame, D::Osc4Level, D::Osc4SampleStart, D::Osc4SampleEnd, D::Osc4Detune, D::Osc4Pan, D::Osc4Warp, D::Osc4Blend, D::Osc4Spread },
            { D::Osc5Pitch, D::Osc5Frame, D::Osc5Level, D::Osc5SampleStart, D::Osc5SampleEnd, D::Osc5Detune, D::Osc5Pan, D::Osc5Warp, D::Osc5Blend, D::Osc5Spread },
            { D::Osc6Pitch, D::Osc6Frame, D::Osc6Level, D::Osc6SampleStart, D::Osc6SampleEnd, D::Osc6Detune, D::Osc6Pan, D::Osc6Warp, D::Osc6Blend, D::Osc6Spread } };
        for (int o = 0; o < 6; ++o)
            for (int f = 0; f < 10; ++f)
                if (oscTable[o][f] == dest)
                {
                    const std::string pre = oscPrefixes[o];
                    switch (f)
                    {
                        case 0: return { pre + "_pitch_route", Move::Linear, 48.0f };
                        case 1: return { pre + "_frame" };
                        case 2: return { pre + "_level" };
                        case 3: return { pre + "_sample_start" };
                        case 4: return { pre + "_sample_end" };
                        case 5: return { pre + "_detune", Move::Linear, Mod::Range::detuneCents };
                        case 6: return { pre + "_pan", Move::Linear, Mod::Range::oscPan };
                        case 7: return { pre + "_warp_amt", Move::Linear, 1.0f };
                        case 8: return { pre + "_uni_blend", Move::Linear, 1.0f };
                        default: return { pre + "_spread", Move::Linear, 1.0f };
                    }
                }
        for (int lfo = 0; lfo < Mod::numLfoSources; ++lfo)
            if (dest == Mod::lfoRateDestinationFor (lfo)) return { "lfo" + std::to_string (lfo + 1) + "_rate", Move::Octaves, Mod::Range::lfoRateOctaves };
        static const std::pair<D, const char*> envs[] { { D::AmpAttack, "amp" }, { D::FeAttack, "fe" }, { D::MeAttack, "me" }, { D::F2eAttack, "f2e" }, { D::E4Attack, "e4" } };
        for (auto [first, prefix] : envs)
        {
            const int stage = d - (int) first;
            if (stage < 0 || stage > 3) continue;
            if (stage == 0) return { std::string (prefix) + "_attack", Move::Octaves, Mod::Range::attackOctaves };
            if (stage == 1) return { std::string (prefix) + "_decay", Move::Octaves, Mod::Range::decayOctaves };
            if (stage == 2) return { std::string (prefix) + "_sustain" };
            return { std::string (prefix) + "_release", Move::Octaves, Mod::Range::releaseOctaves };
        }
        switch (dest)
        {
            case D::NoiseLevel:      return { "noise_level" };
            case D::Filter1Cutoff:   return { "f1_cutoff", Move::Octaves, Mod::Range::cutoffOctaves };
            case D::Filter2Cutoff:   return { "f2_cutoff", Move::Octaves, Mod::Range::cutoffOctaves };
            case D::Filter1Reso:     return { "f1_reso" };
            case D::Filter2Reso:     return { "f2_reso" };
            case D::Filter1Drive:    return { "f1_drive", Move::Linear, 9.0f };
            case D::Filter2Drive:    return { "f2_drive", Move::Linear, 9.0f };
            case D::Filter1Env:      return { "f1_env", Move::Linear, Mod::Range::filterEnvOctaves };
            case D::Filter2Env:      return { "f2_env", Move::Linear, Mod::Range::filterEnvOctaves };
            case D::Filter1Morph:    return { "f1_morph" };
            case D::Filter2Morph:    return { "f2_morph" };
            case D::Filter1Fm:       return { "f1_fm_route", Move::Linear, 1.0f, "Filter FM has no knob here" };
            case D::Filter2Fm:       return { "f2_fm_route", Move::Linear, 1.0f, "Filter FM has no knob here" };
            case D::AmpLevel:        return { "amp_level_route", Move::Linear, 1.0f };
            case D::Pan:             return { "voice_pan_route", Move::Linear, 1.0f };
            case D::Drift:           return { "drift" };
            case D::MsegRate:        return { "mseg_rate", Move::Octaves, Mod::Range::msegRateOctaves };
            case D::ResAmount:       return { "res_amount" };
            case D::ResDecay:        return { "res_decay" };
            case D::ResOffset:       return { "res_offset", Move::Linear, Mod::Range::resOffsetSemitones };
            case D::RingMod:         return { "ring_mod" };
            case D::FmAmount:        return { "fm_amount" };
            case D::FmFeedback:      return { "fm_feedback" };
            case D::Fm1to2:          return { "fm_1to2" };
            case D::Fm1to3:          return { "fm_1to3" };
            case D::Fm2to3:          return { "fm_2to3" };
            case D::Fm3to1:          return { "fm_3to1" };
            case D::Fm3to2:          return { "fm_3to2" };
            case D::Fm2Feedback:     return { "fm_fb2" };
            case D::Fm3Feedback:     return { "fm_fb3" };
            case D::FxDriveAmount:   return { "fx_drive_amount" };
            case D::FxCrushMix:      return { "fx_crush_mix" };
            case D::FxCombFreq:      return { "fx_comb_freq", Move::Octaves, Mod::Range::combOctaves };
            case D::FxPhaserRate:    return { "fx_phaser_rate", Move::Octaves, Mod::Range::phaserOctaves };
            case D::FxChorusDepth:   return { "fx_chorus_depth" };
            case D::FxDelayMix:      return { "fx_delay_mix" };
            case D::FxDelayFeedback: return { "fx_delay_feedback", Move::Linear, Mod::Range::delayFeedback };
            case D::FxSmearMix:      return { "fx_smear_mix" };
            case D::FxFreezeMix:     return { "fx_freeze_mix" };
            case D::FxReverbMix:     return { "fx_reverb_mix" };
            case D::FxReverbSize:    return { "fx_reverb_size" };
            default: break;
        }
        return { "", Move::Norm, 1.0f, name.empty() ? "an unknown destination" : name + " has no knob here" };
    }

    DestSpec destFor (int d) const
    {
        if (Mod::isExplicitDestination (d)) return explicitDest (d);
        const int index = Mod::paramDestinationIndex (d);
        if (index < 0) return { "", Move::Norm, 1.0f, "an unknown destination" };
        const std::string id = Mod::getParamDestinations()[(size_t) index].id;
        if (id == "master") return { id }; // dB, its own travel
        return { id };
    }

    void readModSlots()
    {
        for (int n = 1; n <= Mod::maxSlots; ++n)
        {
            const auto s = "mod" + std::to_string (n);
            if (! has (s + "_src")) break;
            Slot slot;
            slot.index = n;
            slot.src = i (s + "_src");
            slot.dst = i (s + "_dst");
            slot.amount = v (s + "_amt");
            if (slot.src <= 0 || slot.dst <= 0 || slot.amount == 0.0f || on (s + "_byp")) continue;
            slot.aux = i (s + "_aux");
            slot.polarity = i (s + "_pol");
            slot.curve = v (s + "_curve");
            slot.remap = state.getProperty ("mod" + juce::String (n) + "Remap").toString().toStdString();
            slot.dest = destFor (slot.dst);
            if (! slot.dest.id.empty()) routedIds.insert (slot.dest.id);
            slots.push_back (slot);
        }
    }

    bool inertRoute (const std::string& id) const
    {
        for (int o = 0; o < 6; ++o)
        {
            const std::string pre = std::string (oscPrefixes[o]) + "_";
            if (id.rfind (pre, 0) != 0) continue;
            if (! on (pre + "on")) return true;
            const auto it = oscBoxes.find (o);
            if (it == oscBoxes.end()) return true;
            const auto* m = p.find (it->second);
            const auto* k = m != nullptr ? findKind (m->kind) : nullptr;
            const auto suffix = id.substr (pre.size());
            if (suffix.find ("route") != std::string::npos) return false;
            return k != nullptr && k->paramIndex (suffix) < 0 && m->kind != "dx7";
        }
        if (id.rfind ("subosc_", 0) == 0) return ! on ("subosc_on");
        if (id.rfind ("fx_", 0) == 0 && id.rfind ("fx_slot", 0) != 0)
        {
            for (const auto& m : p.modules)
                if (const auto* k = findKind (m.kind); k != nullptr && k->paramIndex (id) >= 0) return false;
            return true;
        }
        return false;
    }

    std::string srcName (int s) const
    {
        return s >= 0 && s < (int) (sizeof (ilanaModSources) / sizeof (ilanaModSources[0])) ? ilanaModSources[s] : "?";
    }
    std::string dstName (int d) const
    {
        return d >= 0 && d < (int) (sizeof (ilanaModDests) / sizeof (ilanaModDests[0])) ? ilanaModDests[d] : "?";
    }

    void buildMods()
    {
        // Every source first: a route into an envelope's knobs needs its box,
        // which a later route's source may be what makes.
        for (const auto& slot : slots)
            if (! slot.dest.id.empty())
            {
                source (slot.src);
                if (slot.aux != 0) source (slot.aux);
            }
        for (const auto& slot : slots)
        {
            const auto label = "Mod " + srcName (slot.src) + " -> " + dstName (slot.dst);
            if (slot.dest.id.empty()) { note (label + ": " + slot.dest.why); continue; }
            const auto owner = owners.find (slot.dest.id);
            if (owner == owners.end() || owner->second.empty())
            {
                // A route ilanaSynth doesn't hear either (an oscillator that is off or
                // doesn't read that knob, an effect not in the rack) needs no note.
                if (! inertRoute (slot.dest.id))
                    note (label + ": " + (slot.dest.why.empty() ? std::string ("nothing here plays that knob") : slot.dest.why));
                continue;
            }
            auto from = source (slot.src);
            if (from.box == 0) { note (label + ": the source has no box here"); continue; }

            // Shaped routes (polarity, curve, a drawn remap, a VIA source) through a Mod Shaper.
            const bool bipolarSrc = Mod::isBipolarSource ((Mod::Source) slot.src);
            const bool remapOn = ! slot.remap.empty();
            if (slot.polarity != 0 || slot.curve != 0.0f || remapOn || slot.aux != 0)
            {
                const int shaper = add ("mod_shaper", "Shape " + std::to_string (slot.index));
                p.set (shaper, "polarity", (float) std::clamp (slot.polarity, 0, 3));
                p.set (shaper, "source", bipolarSrc ? 1.0f : 0.0f);
                p.set (shaper, "curve", std::clamp (slot.curve, -1.0f, 1.0f));
                if (remapOn) p.find (shaper)->data = "curve:" + slot.remap;
                p.connect (from.box, from.port, shaper, "in", from.scale);
                if (slot.aux != 0)
                {
                    const auto via = source (slot.aux);
                    if (via.box != 0)
                    {
                        p.set (shaper, "via_range", Mod::isBipolarSource ((Mod::Source) slot.aux) ? 1.0f : 0.0f);
                        p.connect (via.box, via.port, shaper, "via", via.scale);
                    }
                    else note (label + ": its VIA source has no box here");
                }
                from = { shaper, "out", 1.0f };
            }
            for (const auto& b : owner->second)
            {
                const float depth = depthFor (b, slot.dest, slot.amount) * from.scale;
                if (depth == 0.0f) continue;
                p.connect (from.box, from.port, b.box, "param:" + b.param, depth);
            }
        }
    }

    //==========================================================================
    // Layout: the voice left to right in columns, everything else in rows under it.
    static float cardHeight (const std::string& kindId)
    {
        const auto* k = findKind (kindId);
        if (k == nullptr) return 400.0f;
        int knobs = 0, menus = 0;
        for (const auto& par : k->params)
        {
            bool numeric = ! par.choices.empty();
            for (const auto& c : par.choices) numeric = numeric && c.find_first_not_of ("-+0123456789.") == std::string::npos;
            (par.kind == ParamKind::Continuous || numeric ? knobs : menus)++;
        }
        return std::min (900.0f, 220.0f + 80.0f * (float) ((knobs + 2) / 3) + 38.0f * (float) menus + 30.0f * (float) k->sections.size());
    }

    void layout()
    {
        constexpr float columnStep = 420.0f, gap = 60.0f;
        std::set<int> placed;
        float x = 0.0f, bottom = 0.0f;
        auto column = [&] (const std::vector<int>& ids)
        {
            float y = 0.0f;
            bool any = false;
            for (int id : ids)
            {
                auto* m = p.find (id);
                if (id <= 0 || m == nullptr || placed.count (id) != 0) continue;
                m->x = x; m->y = y;
                y += cardHeight (m->kind) + gap;
                placed.insert (id);
                any = true;
            }
            bottom = std::max (bottom, y);
            if (any) x += columnStep;
        };
        column ({ notesIn });
        std::vector<int> oscs;
        for (auto& [index, box] : oscBoxes) oscs.push_back (box);
        oscs.push_back (subBox);
        for (auto& m : p.modules) if (m.kind == "noise") oscs.push_back (m.id);
        column (oscs);
        std::vector<int> shaping;
        for (auto& [e, box] : envVcas) shaping.push_back (box);
        for (auto& m : p.modules) if (m.kind == "ring") shaping.push_back (m.id);
        column (shaping);
        if (filter2 != 0 && on ("filters_parallel")) column ({ filter1, filter2 });
        else { column ({ filter1 }); column ({ filter2 }); }
        std::vector<int> after;
        for (auto& m : p.modules) if (m.kind == "west" || m.kind == "body") after.push_back (m.id);
        column (after);
        column ({ vca });
        std::vector<int> sum;
        for (auto& m : p.modules) if (m.kind == "acoustic_keys" || m.kind == "sympathetic" || m.kind == "dc_block") sum.push_back (m.id);
        column (sum);
        for (auto& m : p.modules)
            if (const auto* k = findKind (m.kind); k != nullptr && (k->fxType != 0 || m.kind == "aw_fx" || m.kind == "xfade")) column ({ m.id });
        column ({ out });

        // Everything else (envelopes, LFOs, macros, shapers, junctions): rows of six below.
        float rowY = bottom + gap, rowH = 0.0f, mx = 0.0f;
        int inRow = 0;
        for (auto& m : p.modules)
        {
            if (placed.count (m.id) != 0) continue;
            if (inRow == 6) { rowY += rowH + gap; rowH = 0.0f; mx = 0.0f; inRow = 0; }
            m.x = mx; m.y = rowY;
            mx += columnStep;
            rowH = std::max (rowH, cardHeight (m.kind));
            ++inRow;
        }
        // Keep every box inside the 8000 world (a big preset could run past it).
        for (auto& m : p.modules) { m.x = std::clamp (m.x, 0.0f, 7400.0f); m.y = std::clamp (m.y, 0.0f, 7600.0f); }
    }

    juce::ValueTree state;
    std::string presetName;
    std::map<std::string, float> values;
    Patch p;
    std::vector<std::string> notes;
    std::map<std::string, std::vector<Binding>> owners;
    std::map<std::string, int> envs;
    std::map<int, int> lfos, oscBoxes, fxBySlot, envVcas, fmVcas, vectorVcas;
    std::set<int> vectorOscs;
    int vectorBox = 0;
    std::set<int> dx7Ops;
    VoiceRouting::Table routing; // (off: the fixed chain)
    Sig buses[VoiceRouting::maxBuses], ringBuses[VoiceRouting::maxBuses], ringSource, voiceOut, preFilter;
    bool needFilter2 = false;
    int dx7Box = -1;
    int notesIn = 0, vca = 0, filter1 = 0, filter2 = 0, out = 0, macrosBox = 0, msegBox = 0, clockSh = 0, subBox = 0;
};
} // namespace

IlanaImport importIlanaState (juce::ValueTree state, const std::string& name)
{
    IlanaImport r;
    if (! state.isValid() || ! state.hasType ("PARAMS"))
    {
        r.error = "not an ilanaSynth preset";
        return r;
    }
    state = state.createCopy();
    // ilanaSynth's migrations, as its own load runs them: on the state as
    // saved, then on it with every parameter it lacks at its default.
    Migrations::runSaved (state, Migrations::SavedStage::beforeDefaults);
    std::set<std::string> present;
    for (int c = 0; c < state.getNumChildren(); ++c)
        if (state.getChild (c).hasType ("PARAM")) present.insert (state.getChild (c).getProperty ("id").toString().toStdString());
    for (auto& d : ilanaParamDefaults)
        if (present.count (d.id) == 0)
        {
            juce::ValueTree param ("PARAM");
            param.setProperty ("id", d.id, nullptr);
            param.setProperty ("value", d.value, nullptr);
            state.appendChild (param, nullptr);
        }
    Migrations::runSaved (state, Migrations::SavedStage::afterDefaults);
    Builder b (state);
    return b.build (name);
}

IlanaImport importIlanaPreset (const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr)
    {
        IlanaImport r;
        r.error = "can't read " + file.getFileName().toStdString();
        return r;
    }
    auto state = juce::ValueTree::fromXml (*xml);
    const auto name = state.getProperty ("presetName", file.getFileNameWithoutExtension()).toString();
    return importIlanaState (state, file.getFileNameWithoutExtension().toStdString().empty() ? name.toStdString() : file.getFileNameWithoutExtension().toStdString());
}
} // namespace ilm
