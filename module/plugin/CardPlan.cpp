#include "CardPlan.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <map>

namespace ilm
{
namespace
{
const std::map<std::string, CardPlan>& handMade()
{
    using P = CardPlan;
    static const std::map<std::string, CardPlan> plans = []
    {
        std::map<std::string, CardPlan> t;
        auto add = [&t] (const char* id, int picture, std::vector<std::string> core) -> P&
        {
            auto& p = t[id];
            p.picture = picture;
            p.core = std::move (core);
            return p;
        };
        add ("notes_in", 52, { "voices", "mode", "glide" }).textRows = true;
        {
            auto& p = add ("wavetable", 98, { "oct", "semi", "pan", "level", "unison", "detune", "spread", "uni_blend" });
            p.pictureMenu = "table";
            p.pictureSlider = "pos";
            p.quiet = "unison"; // (one voice: the four knobs under it have nothing to do either)
            p.pairs = { { "warp", "warp_amt" }, { "warp2", "warp2_amt" }, { "spectral", "spectral_amt" }, { "fm_mode", "fm_amt" }, { "fb_type", "feedback" } };
        }
        add ("filter", 112, { "cutoff", "reso", "drive" }).titleMenu = "type";
        add ("env", 64, { "attack", "decay", "sustain", "release" });
        add ("lfo", 64, { "rate", "div", "smooth", "phase", "phys_a", "phys_b", "kick", "p1", "p2", "p3", "p4", "p5", "p6", "step1" }).pictureMenu = "shape";
        add ("vector", 196, { "x", "y", "rate", "drift" }).titleMenu = "shape";
        add ("throw", 60, { "stutter", "reverse", "dive", "freeze", "crush" });
        add ("fm", 98, { "algorithm", "oct", "semi", "feedback", "level", "ratio1", "ratio2", "ratio3", "ratio4", "ratio5", "ratio6",
                         "level1", "level2", "level3", "level4", "level5", "level6" }).pictureMenu = "algorithm";
        add ("seq", 60, { "rate", "steps", "gate", "swing", "root", "density", "step1" });
        add ("arp", 60, { "div", "octaves", "gate", "chance", "steps", "swing", "vel1" }).titleMenu = "pattern";
        add ("spray", 60, { "count", "range", "chance", "spread", "velocity", "voices" }).titleMenu = "spray";
        add ("string", 84, { "excite", "string_decay", "string_damp", "string_stiffness", "string_excite_pos", "register", "damper", "pan", "level" });
        add ("epiano", 84, { "excite", "hammer_hard", "ep_distance", "ep_position", "string_decay", "string_damp", "damper", "pan", "level" });
        add ("modal", 84, { "excite", "hammer_hard", "modal_size", "modal_scale", "string_excite_pos", "string_decay", "string_damp", "damper", "level" });
        add ("modal_engine", 84, { "me_exciter", "me_string", "me_body", "me_morph", "modal_size", "modal_scale", "string_excite_pos", "hammer_hard", "string_decay",
                                   "damper", "level" });
        add ("sampler", 84, { "sample_start", "sample_end", "sample_loop", "semi", "pan", "level" });
        add ("granular", 84, { "grain_pos", "grain_size", "grain_density", "grain_spray", "grain_pitch", "grain_spread", "pan", "level" });
        add ("dx7", 98, { "voice", "op1", "op2", "op3", "op4", "op5", "op6", "semi", "level" });
        add ("body", 60, { "amount", "decay", "material", "size", "offset", "keytrack" }).titleMenu = "type";
        add ("acoustic_keys", 60, { "mix", "tone", "size", "pedal_res" }).titleMenu = "board";
        add ("sympathetic", 60, { "amount", "decay", "count" });
        add ("out", 60, { "level" });
        add ("fx_drive", 60, { "fx_drive_amount", "fx_drive_mix" }).titleMenu = "fx_drive_type";
        add ("fx_delay", 60, { "fx_delay_time", "fx_delay_time_r", "fx_delay_feedback", "fx_delay_damping", "fx_delay_mix", "fx_delay_duck" });
        add ("fx_reverb", 60, { "fx_reverb_size", "fx_reverb_damping", "fx_reverb_mix" }).titleMenu = "fx_reverb_type";
        add ("fx_trance_gate", 60, { "fx_gate_pattern", "fx_gate_div", "fx_gate_steps", "fx_gate_swing", "fx_gate_smooth", "fx_gate_length", "fx_gate_mix", "fx_gate_step1" });
        add ("fx_filter", 72, { "fx_filter_cutoff", "fx_filter_reso", "fx_filter_drive" }).titleMenu = "fx_filter_type";
        add ("wt_warp", 60, {}).pairs = { { "mode", "amount" } };
        add ("wt_spectral", 60, { "blend" }).pairs = { { "mode", "amount" } };
        t["wt_warp"].core = { "mode", "amount" };
        t["wt_spectral"].core = { "mode", "amount", "blend" };
        return t;
    }();
    return plans;
}

// The rest: all of a small box; of a big one, what is not a rare extra.
CardPlan made (const KindDef& k)
{
    CardPlan p;
    p.picture = k.category == "Oscillators" ? 84 : k.id == "code" ? 92 : 60;
    auto ends = [] (const std::string& id, const char* tail) { return juce::String (id).endsWith (tail); };
    for (auto& d : k.params)
    {
        if (d.id == "track" || d.id == "track_offset" || d.id == "legacy" || d.id == "trim_old") continue;
        p.core.push_back (d.id);
        // Its one choice of character goes beside the title.
        if (p.titleMenu.empty() && d.kind == ParamKind::Choice
            && (d.id == "type" || d.id == "mode" || d.id == "op" || d.id == "law" || d.id == "bank" || ends (d.id, "_type") || ends (d.id, "_mode") || ends (d.id, "_algo")))
            p.titleMenu = d.id;
    }
    return p;
}
} // namespace

const CardPlan& cardPlan (const KindDef& kind)
{
    if (const auto it = handMade().find (kind.id); it != handMade().end()) return it->second;
    static std::map<std::string, CardPlan> rest;
    const auto it = rest.find (kind.id);
    return it != rest.end() ? it->second : rest.emplace (kind.id, made (kind)).first->second;
}

std::string sectionOf (const KindDef& kind, const std::string& paramId)
{
    for (auto& s : kind.sections)
        if (std::find (s.params.begin(), s.params.end(), paramId) != s.params.end())
        {
            // ("SPECTRAL" -> "Spectral"; FM, OTT and the like stay as they are)
            const auto t = juce::String (s.title);
            return (t.length() <= 3 ? t : t.substring (0, 1).toUpperCase() + t.substring (1).toLowerCase()).toStdString();
        }
    return {};
}
} // namespace ilm
