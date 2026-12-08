#include "ImportIlana.h"
#include "Catalog.h"
#include "Dx7Bank.h"
#include "OscKnobs.h"
#include "Tables.h"

#include "processor/Migrations.h"
#include "dsp/OperatorEgParams.h"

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
    float value;
};
#include "IlanaParams.inc"

const std::map<std::string, float>& defaults()
{
    static const std::map<std::string, float> d = []
    {
        std::map<std::string, float> m;
        for (auto& p : ilanaParamDefaults) m[p.id] = p.value;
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

constexpr double cutoffOctaves = 9.965784; // the Filter box's cutoff knob, 20 Hz - 20 kHz
constexpr double syncBeats[] { 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 0.75, 0.375 };

class Builder
{
public:
    explicit Builder (juce::ValueTree s) : state (std::move (s))
    {
        for (int i = 0; i < state.getNumChildren(); ++i)
        {
            const auto c = state.getChild (i);
            if (c.hasType ("PARAM")) values[c.getProperty ("id").toString().toStdString()] = (float) (double) c.getProperty ("value");
        }
    }

    float v (const std::string& id) const
    {
        if (auto it = values.find (id); it != values.end()) return it->second;
        if (auto it = defaults().find (id); it != defaults().end()) return it->second;
        return 0.0f;
    }
    bool has (const std::string& id) const { return values.count (id) != 0 || defaults().count (id) != 0; }
    int i (const std::string& id) const { return (int) std::lround (v (id)); }
    bool on (const std::string& id) const { return v (id) > 0.5f; }

    IlanaImport build (const std::string& name)
    {
        IlanaImport r;
        p.name = name;
        notesIn = add ("notes_in", 0, 0);
        p.set (notesIn, "voices", (float) std::clamp (i ("poly_voices"), 1, 32));
        if (i ("voice_mode") != 0) note ("Mono / Legato voice mode: plays poly here (set Notes In's voices to 1 for mono)");
        if (on ("arp_on")) note ("The arpeggiator has no box yet: left out");

        // The amp: an envelope on a VCA, after the filters.
        vca = add ("vca", 1500, 0);
        p.set (vca, "gain", 0.0f);
        ampEnv = envBox ("amp", 1100, 700);
        p.connect (ampEnv, "out", vca, "param:gain", 1.0f);
        if (v ("amp_velocity") > 0.05f) note ("Amp velocity sensitivity has no knob here yet: every note plays at full level");

        buildFilters();
        buildDx7();
        for (int o = 0; o < 6; ++o)
            if (oscBoxes.count (o) == 0) buildOsc (o, oscPrefixes[o]);
        if (oscBoxes.empty()) note ("No oscillator was on");
        if (on ("subosc_on")) note ("The sub oscillator has no box yet: left out");
        if (v ("noise_level") > 0.0f) note ("The noise oscillator has no box yet: left out");
        bool fmLeft = false;
        for (int s = 1; s <= 6; ++s)
            for (int t = 1; t <= 6; ++t)
                fmLeft = fmLeft || (v (fmId (s, t)) != 0.0f && ! (dx7Ops.count (s - 1) != 0 && dx7Ops.count (t - 1) != 0));
        if (fmLeft || v ("ring_mod") != 0.0f) note ("FM between the oscillators and ring mod are left out (use the FM box, or a cable into a Wavetable's FM input)");
        if (on ("res_on")) note ("The voice resonator: try a BODY box after the filter");

        // The voice's end: filters -> VCA -> FX -> Out.
        int last = vca;
        int x = 1900;
        for (int slot = 1; slot <= 10; ++slot)
        {
            const auto s = "fx_slot" + std::to_string (slot);
            const int type = i (s);
            if (type <= 0) continue;
            if (on (s + "_bypass")) { note ("FX slot " + std::to_string (slot) + " was bypassed: left out"); continue; }
            const KindDef* kind = nullptr;
            for (auto& k : catalog()) if (k.fxType == type) kind = &k;
            if (kind == nullptr) { note ("FX slot " + std::to_string (slot) + ": this effect has no box yet"); continue; }
            const int fx = add (kind->id, (float) x, 0);
            x += 360;
            for (auto& par : kind->params)
                if (values.count (par.id) != 0) p.set (fx, par.id, v (par.id));
            if (std::abs (v (s + "_mix") - 1.0f) > 0.01f && has (s + "_mix")) note ("FX slot " + std::to_string (slot) + "'s slot mix (" + std::to_string ((int) std::lround (v (s + "_mix") * 100)) + "%) is left out: the effect's own mix stays");
            fxByType[type] = fx;
            p.connect (last, "out", fx, "in");
            last = fx;
        }
        out = add ("out", (float) x, 0);
        p.connect (last, "out", out, "in");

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
    // A card's height on the canvas, roughly (title, picture, its knob rows).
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
        return 220.0f + 80.0f * (float) ((knobs + 2) / 3) + 38.0f * (float) menus + 30.0f * (float) k->sections.size();
    }

    // The voice left to right in columns (Notes In, the oscillators stacked,
    // the filters, the VCA, the effects, Out), the modulators in rows under it.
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
        column (oscs);
        if (filter2 != 0 && on ("filters_parallel")) column ({ filter1, filter2 });
        else { column ({ filter1 }); column ({ filter2 }); }
        column ({ vca });
        for (auto& m : p.modules)
            if (findKind (m.kind) != nullptr && findKind (m.kind)->fxType != 0) column ({ m.id });
        column ({ out });

        // Everything else (envelopes, LFOs, macros): rows of six below.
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
    }

    int add (const std::string& kind, float x, float y)
    {
        const int id = p.add (kind, x, y);
        return id;
    }
    void note (const std::string& s)
    {
        if (std::find (notes.begin(), notes.end(), s) == notes.end()) notes.push_back (s);
    }

    // ilanaSynth's envelope (prefix amp, fe, f2e, me, e4, env6..) as an Envelope box, once each.
    int envBox (const std::string& prefix, float x, float y)
    {
        if (auto it = envs.find (prefix); it != envs.end()) return it->second;
        const int e = add ("env", x, y);
        p.set (e, "attack", std::max (0.0005f, v (prefix + "_attack")));
        p.set (e, "decay", std::max (0.001f, v (prefix + "_decay")));
        p.set (e, "sustain", v (prefix + "_sustain"));
        p.set (e, "release", std::max (0.001f, v (prefix + "_release")));
        p.set (e, "curve", v (prefix + "_curve"));
        if (v (prefix + "_delay") > 0.0f || v (prefix + "_hold") > 0.0f) note ("Envelope delay and hold are left out (" + prefix + ")");
        p.connect (notesIn, "notes", e, "notes");
        envs[prefix] = e;
        return e;
    }

    int lfoBox (int n)
    {
        if (auto it = lfos.find (n); it != lfos.end()) return it->second;
        const auto s = "lfo" + std::to_string (n);
        const int l = add ("lfo", 0, 1100 + 300.0f * (float) lfos.size());
        float rate = v (s + "_rate");
        if (on (s + "_sync"))
        {
            const int div = std::clamp (i (s + "_div"), 0, 10);
            rate = (float) (120.0 / 60.0 / syncBeats[div]);
            note ("LFO " + std::to_string (n) + " was synced: set to its rate at 120 BPM");
        }
        p.set (l, "rate", std::clamp (rate, 0.01f, 50.0f));
        const int shape = i (s + "_shape");
        if (shape > 5) note ("LFO " + std::to_string (n) + "'s shape has no match here: a sine");
        p.set (l, "shape", (float) (shape <= 5 ? shape : 0));
        p.set (l, "retrig", on (s + "_retrig") ? 1.0f : 0.0f);
        p.set (l, "phase", v (s + "_phase"));
        p.connect (notesIn, "notes", l, "notes");
        lfos[n] = l;
        return l;
    }

    void buildFilters()
    {
        auto filterBox = [this] (const std::string& f, float x, float y)
        {
            const int b = add ("filter", x, y);
            p.set (b, "type", v (f + "_type"));
            p.set (b, "cutoff", v (f + "_cutoff"));
            p.set (b, "reso", v (f + "_reso"));
            p.set (b, "morph", v (f + "_morph"));
            p.set (b, "drive", std::clamp ((v (f + "_drive") - 1.0f) / 9.0f, 0.0f, 1.0f));
            p.set (b, "slope24", i (f + "_slope") == 1 ? 1.0f : 0.0f);
            const auto envPrefix = f == "f1" ? std::string ("fe") : std::string ("f2e");
            if (const float oct = v (f + "_env"); oct != 0.0f)
                p.connect (envBox (envPrefix, 400, 700 + (f == "f1" ? 0.0f : 350.0f)), "out", b, "param:cutoff",
                           (float) std::clamp ((double) oct / cutoffOctaves, -1.0, 1.0));
            if (const float kt = v (f + "_keytrack"); kt != 0.0f)
                note ("Filter key tracking is left out (" + f + ")");
            return b;
        };
        filter1 = filterBox ("f1", 800, 0);
        // Filter 2 only when it does something (its defaults are wide open).
        const bool f2Used = i ("f2_type") != 0 || v ("f2_cutoff") < 19990.0f || v ("f2_reso") > 0.0f || v ("f2_env") != 0.0f;
        if (! f2Used)
        {
            p.connect (filter1, "out", vca, "in");
            return;
        }
        filter2 = filterBox ("f2", 1150, on ("filters_parallel") ? 400.0f : 0.0f);
        if (on ("filters_parallel"))
        {
            p.connect (filter1, "out", vca, "in");
            p.connect (filter2, "out", vca, "in");
            if (v ("filter_balance") != 0.0f) note ("Filter balance is left out: both filters at full level");
        }
        else
        {
            p.connect (filter1, "out", filter2, "in");
            p.connect (filter2, "out", vca, "in");
        }
    }

    void intoFilters (int box)
    {
        p.connect (box, "out", filter1, "in");
        if (filter2 != 0 && on ("filters_parallel")) p.connect (box, "out", filter2, "in");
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
                note ("The FM / DX7 oscillators' FM grid is no DX7 algorithm: not imported yet");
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
        voice[144] = (std::uint8_t) (24 + std::clamp (i (OperatorEg::keyOffsetId) + i (std::string (oscPrefixes[ops[0]]) + "_semi"), -24, 24));
        const auto name = state.getProperty ("presetName").toString().toUpperCase().substring (0, 10).paddedRight (' ', 10);
        for (int c = 0; c < 10; ++c) voice[(size_t) (145 + c)] = (std::uint8_t) juce::jlimit (32, 126, (int) name[c]);

        const int box = add ("dx7", 400, 600.0f * (float) oscBoxes.size());
        p.find (box)->data = dx7VoiceData (voice);
        p.find (box)->label = "DX7";
        p.set (box, "voice", 0.0f); // the one voice in its data
        for (int k = 0; k < 6; ++k)
            p.set (box, "op" + std::to_string (k + 1), std::clamp (v (std::string (oscPrefixes[k]) + "_level"), 0.0f, 1.0f));
        p.connect (notesIn, "notes", box, "notes");
        for (int k : ops)
        {
            oscBoxes[k] = box;
            dx7Ops.insert (k);
            if (i (std::string (oscPrefixes[k]) + "_amp_env") != OperatorEg::envelopeChoice)
                note ("Osc " + std::to_string (k + 1) + " played FM / DX7 on another envelope: the DX7's own here");
        }
        dx7Box = box;
        intoFilters (box);
    }

    void buildOsc (int index, const std::string& pre)
    {
        if (! on (pre + "_on")) return;
        const auto label = "Osc " + std::to_string (index + 1);
        const int mode = i (pre + "_mode");
        const float y = 600.0f * (float) oscBoxes.size();
        int box = 0;
        auto copyKnobs = [&] (int b, const std::set<std::string>& skip)
        {
            const auto* kind = findKind (p.find (b)->kind);
            for (auto& par : kind->params)
                if (skip.count (par.id) == 0 && values.count (pre + "_" + par.id) != 0) p.set (b, par.id, v (pre + "_" + par.id));
        };
        if (mode == 0)
        {
            box = add ("wavetable", 400, y);
            int table = i (pre + "_table");
            if (table >= Tables::count()) { note (label + "'s wavetable is one of ilanaSynth's drawn or user tables: Basic here"); table = 0; }
            p.set (box, "table", (float) table);
            p.set (box, "pos", v (pre + "_frame"));
            p.set (box, "warp", v (pre + "_warp"));
            p.set (box, "warp_amt", v (pre + "_warp_amt"));
            const int semi = i (pre + "_semi");
            const int oct = std::clamp ((int) std::lround (semi / 12.0), -4, 4);
            p.set (box, "oct", (float) oct);
            p.set (box, "semi", (float) std::clamp (semi - 12 * oct, -12, 12));
            p.set (box, "fine", v (pre + "_fine"));
            const int uni = i (pre + "_unison");
            if (uni > 8) note (label + ": unison " + std::to_string (uni) + " is 8 here");
            p.set (box, "unison", (float) std::clamp (uni, 1, 8));
            p.set (box, "detune", std::clamp (v (pre + "_detune") / 100.0f, 0.0f, 1.0f));
            p.set (box, "spread", v (pre + "_spread"));
            p.set (box, "level", v (pre + "_level"));
            if (i (pre + "_spectral") != 0) note (label + "'s spectral warp is left out");
            if (i (pre + "_tune") != 0) note (label + " was tuned by ratio or fixed Hz: semitones here");
        }
        else if (mode == 1)
        {
            int menu = 0;
            const int excite = i (pre + "_excite");
            const char* kindId = physicalKindFor (excite, menu);
            if (kindId == nullptr) { note (label + "'s exciter has no box"); return; }
            box = add (kindId, 400, y);
            copyKnobs (box, { "excite", "semi", "fine", "level" });
            if (findKind (kindId)->paramIndex ("excite") >= 0) p.set (box, "excite", (float) menu);
            p.set (box, "semi", v (pre + "_semi"));
            p.set (box, "fine", v (pre + "_fine"));
            p.set (box, "level", v (pre + "_level"));
            if (i (pre + "_unison") > 1) note (label + ": a Physical oscillator's unison is one string here");
        }
        else if (mode == 2 || mode == 3)
        {
            box = add (mode == 2 ? "sampler" : "granular", 400, y);
            copyKnobs (box, { "semi", "fine", "level" });
            p.set (box, "semi", v (pre + "_semi"));
            p.set (box, "fine", v (pre + "_fine"));
            p.set (box, "level", v (pre + "_level"));
            const int source = i (pre + "_sample_factory");
            const auto path = state.getProperty ("osc" + juce::String (index + 1) + "SamplePath").toString().toStdString();
            p.find (box)->data = source > 0 ? "factory:" + std::to_string (source - 1) : path;
            if (source == 0 && path.empty()) note (label + "'s sample was kept inside the preset: not imported yet (load it on the box)");
            if (i (pre + "_sample_sync") != 0 || i (pre + "_sample_stretch") != 0) note (label + ": sample SYNC / TIME are left out");
        }
        else if (mode == 4)
        {
            box = add ("audio_in", 400, y);
        }
        else
        {
            note (label + " played FM / DX7 without a DX7 algorithm (an FM grid patch): not imported yet");
            return;
        }
        if (i (pre + "_chord") != 0) note (label + "'s chord is left out");
        if (std::abs (v (pre + "_pan")) > 0.01f) note (label + "'s pan is left out");
        if (findKind (p.find (box)->kind)->inputIndex ("notes") >= 0) p.connect (notesIn, "notes", box, "notes");
        p.find (box)->label = label;
        oscBoxes[index] = box;
        if (! on (pre + "_out")) { note (label + " only fed FM (its OUT was off): not wired to the filter"); return; }
        intoFilters (box);
    }

    // The mod matrix, where both ends have a box here.
    void buildMods()
    {
        const int numSources = (int) (sizeof (ilanaModSources) / sizeof (ilanaModSources[0]));
        const int numDests = (int) (sizeof (ilanaModDests) / sizeof (ilanaModDests[0]));
        for (int slot = 1; slot <= 32; ++slot)
        {
            const auto s = "mod" + std::to_string (slot);
            const int src = i (s + "_src"), dst = i (s + "_dst");
            const float amt = v (s + "_amt");
            if (src <= 0 || dst <= 0 || amt == 0.0f || on (s + "_byp")) continue;
            const std::string srcName = src < numSources ? ilanaModSources[src] : "?";
            const std::string dstName = dst < numDests ? ilanaModDests[dst] : "?";
            const auto from = source (srcName);
            const auto to = destination (dstName);
            if (from.first == 0 || to.first == 0)
            {
                note ("Mod " + srcName + " -> " + dstName + ": " + (from.first == 0 ? "the source" : "the destination") + " has no box here yet");
                continue;
            }
            p.connect (from.first, from.second, to.first, "param:" + to.second, std::clamp (amt, -1.0f, 1.0f));
            if (i (s + "_aux") != 0) note ("Mod " + srcName + " -> " + dstName + ": its VIA source is left out");
            approximate = true;
        }
        if (approximate) note ("Mod depths are ilanaSynth's amounts as a share of the knob's travel: close, not exact");
    }

    std::pair<int, std::string> source (const std::string& name)
    {
        if (name.rfind ("LFO ", 0) == 0 && name.find (" B") == std::string::npos)
        {
            const int n = std::atoi (name.c_str() + 4);
            if (n >= 1 && n <= 16) return { lfoBox (n), "out" };
        }
        static const std::map<std::string, std::string> envNames { { "Amp Env", "amp" }, { "Filter Env", "fe" }, { "Filter 2 Env", "f2e" },
                                                                   { "Mod Env", "me" }, { "Env 5", "e4" } };
        if (auto it = envNames.find (name); it != envNames.end()) return { envBox (it->second, 400, 1700 + 300.0f * (float) envs.size()), "out" };
        if (name.rfind ("Env ", 0) == 0)
        {
            const int n = std::atoi (name.c_str() + 4);
            if (n >= 6 && n <= 16) return { envBox ("env" + std::to_string (n), 400, 1700 + 300.0f * (float) envs.size()), "out" };
        }
        if (name == "Velocity") return { notesIn, "velocity" };
        if (name == "Key Track") return { notesIn, "key" };
        if (name.rfind ("Macro ", 0) == 0)
        {
            const int n = std::atoi (name.c_str() + 6);
            if (n >= 1 && n <= 8)
            {
                if (macrosBox == 0) macrosBox = add ("macros", 0, 2600);
                return { macrosBox, "m" + std::to_string (n) };
            }
        }
        return { 0, {} };
    }

    std::pair<int, std::string> destination (const std::string& name)
    {
        if (name.rfind ("Osc", 0) == 0 && name.size() > 4)
        {
            const int o = name[3] - '1';
            const auto it = oscBoxes.find (o);
            if (it == oscBoxes.end()) return { 0, {} };
            const auto what = name.substr (5);
            if (it->second == dx7Box) return what == "Level" ? std::make_pair (dx7Box, "op" + std::to_string (o + 1)) : std::make_pair (0, std::string());
            const auto& kind = *findKind (p.find (it->second)->kind);
            static const std::map<std::string, std::vector<std::string>> params {
                { "Pitch", { "semi" } }, { "Frame", { "pos", "grain_pos" } }, { "Level", { "level" } }, { "Detune", { "detune" } },
                { "Warp", { "warp_amt" } }, { "Spread", { "spread", "grain_spread" } },
                { "Sample Start", { "sample_start", "grain_pos" } }, { "Sample End", { "sample_end" } } };
            if (auto pit = params.find (what); pit != params.end())
                for (auto& pid : pit->second)
                    if (kind.paramIndex (pid) >= 0) return { it->second, pid };
            return { 0, {} };
        }
        if (name.rfind ("Filter1 ", 0) == 0 || name.rfind ("Filter2 ", 0) == 0)
        {
            const int f = name[6] == '1' ? filter1 : filter2;
            const auto what = name.substr (8);
            if (f == 0) return { 0, {} };
            if (what == "Cutoff") return { f, "cutoff" };
            if (what == "Reso") return { f, "reso" };
            if (what == "Drive") return { f, "drive" };
            return { 0, {} };
        }
        if (name == "Amp Level") return { vca, "gain" };
        if (name.rfind ("LFO", 0) == 0 && name.size() > 8 && name.substr (name.size() - 5) == " Rate")
        {
            const int n = std::atoi (name.c_str() + 3);
            if (n >= 1 && n <= 16) return { lfoBox (n), "rate" };
        }
        return { 0, {} };
    }

    juce::ValueTree state;
    std::map<std::string, float> values;
    Patch p;
    std::vector<std::string> notes;
    std::map<std::string, int> envs;
    std::map<int, int> lfos, oscBoxes, fxByType;
    std::set<int> dx7Ops;
    int dx7Box = -1;
    int notesIn = 0, vca = 0, ampEnv = 0, filter1 = 0, filter2 = 0, out = 0, macrosBox = 0;
    bool approximate = false;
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
