// ilanaModule step 1c: ilanaSynth's Physical oscillator as boxes, on its own
// string engine (dsp/KarplusStrong.h: every exciter, the modal instruments
// and the Modal Engine).
//
// ilanaSynth's card shows only the knobs the chosen exciter reads
// (gui/PhysicalView.h physicalControlRows). A box can't change its knobs as
// a menu moves, so the exciters are four boxes by family, each with the
// knobs its family reads:
//   String         Burst, Noise, Saw, Pulse, Bow, Bright Hammer, Osc In, Piano, Feedback
//   Electric Piano Tine, Reed
//   Modal          Modal Piano, Guitar, Bowed, Steel, Upright (+ the kit's edits)
//   Modal Engine   exciter, string and body parts, each with a morph to a second
// The knobs' ranges and defaults are ilanaSynth's own (OscKinds.inc, generated
// from its parameter layout), so an imported patch sounds the same.
//
// Each box is one string per instance (PER NOTE: one per voice). The modal
// instruments play in stereo (their side signal); the rest are mono on both
// sides. OSC IN (and the Physical exciters' live input) reads the box's IN.
#include "Module.h"
#include "OscKnobs.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include "dsp/KarplusStrong.h"
#include "dsp/ModalEngineParts.h"
#include "dsp/Voice.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ilm
{
namespace
{
struct OscParamSpec
{
    const char* id;
    const char* name;
    float min, max, def, skew;
    ParamKind kind;
    const char* unit;
    std::vector<const char*> choices;
};

const std::vector<OscParamSpec>& oscSpecs()
{
    static const std::vector<OscParamSpec> specs {
#include "OscKinds.inc"
    };
    return specs;
}

// ilanaSynth's knob (by id without "osc1_"), under the box's own label.
ParamDef oscKnobImpl (const char* id, const char* label)
{
    for (auto& s : oscSpecs())
        if (std::strcmp (s.id, id) == 0)
        {
            ParamDef p;
            p.id = s.id; p.name = label;
            p.min = s.min; p.max = s.max; p.def = s.def; p.skew = s.skew;
            p.kind = s.kind; p.unit = s.unit;
            for (auto* c : s.choices) p.choices.push_back (c);
            return p;
        }
    jassertfalse; // OscKinds.inc lost a knob: run ilmFxCatalogGen again
    ParamDef p; p.id = id; p.name = label;
    return p;
}

ParamDef plainKnob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {})
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit);
    return p;
}

// An exciter menu that lists only the family's exciters (its value is the
// position in the list; the box maps it to ilanaSynth's exciter number).
ParamDef exciteMenu (const std::vector<int>& excites, int def)
{
    const auto& all = oscSpecs();
    const auto it = std::find_if (all.begin(), all.end(), [] (auto& s) { return std::strcmp (s.id, "excite") == 0; });
    ParamDef p;
    p.id = "excite"; p.name = "Exciter";
    p.kind = ParamKind::Choice;
    for (int e : excites) p.choices.push_back (it != all.end() && e < (int) it->choices.size() ? it->choices[(size_t) e] : "?");
    p.min = 0.0f; p.max = (float) excites.size() - 1.0f; p.def = (float) def;
    return p;
}

struct Family
{
    std::vector<int> excites;          // ilanaSynth's exciter numbers, in the menu's order
};

const Family& stringFamily()   { static const Family f { { 0, 1, 2, 3, 4, 5, 6, 9, 10 } }; return f; }
const Family& electricFamily() { static const Family f { { 7, 8 } }; return f; }
const Family& modalFamily()    { static const Family f { { 11, 12, 13, 15, 16 } }; return f; }
const Family& engineFamily()   { static const Family f { { 14 } }; return f; }

// Knob slots every box reads by name (absent knobs read ilanaSynth's default).
enum Slot
{
    sExcite, sDecay, sDamp, sSustain, sStiff, sPickup, sPosition, sHardness, sPickPos, sSlap,
    sGrip, sSpeed, sBuzz, sRattle, sSplit, sClick, sHammer, sDamper, sRegister,
    sEpDistance, sEpPosition, sFbGain, sFbDistance, sSize, sScale,
    sMeExciter, sMeString, sMeBody, sMeBodyB, sMeMorph, sMeExciterB, sMeExcMorph,
    sMpBody, sMpMorph, sMpStretch, sMpTilt, sMpOddEven, sMpAttack,
    sSemi, sFine, sLevel, numSlots
};

const char* const slotIds[numSlots] {
    "excite", "string_decay", "string_damp", "string_sustain", "string_stiffness", "string_pickup", "string_excite_pos",
    "string_pick_hardness", "string_pick_pos", "string_slap", "bow_pressure", "bow_speed", "bridge_buzz", "fret_rattle",
    "string_split", "string_click", "hammer_hard", "damper", "register", "ep_distance", "ep_position", "fb_gain",
    "fb_distance", "modal_size", "modal_scale", "me_exciter", "me_string", "me_body", "me_body_b", "me_morph",
    "me_exciter_b", "me_exc_morph", "mp_body", "mp_morph", "mp_stretch", "mp_tilt", "mp_odd_even", "mp_attack",
    "semi", "fine", "level"
};

class PhysicalModule final : public Module
{
public:
    enum { inNotes, inAudio };

    PhysicalModule (const Family& f, const KindDef& kind) : family (f)
    {
        for (int s = 0; s < numSlots; ++s)
        {
            index[s] = kind.paramIndex (slotIds[s]);
            fallback[s] = 0.0f;
            for (auto& spec : oscSpecs())
                if (std::strcmp (spec.id, slotIds[s]) == 0) fallback[s] = spec.def;
        }
        fallback[sLevel] = 0.8f;
    }

    void prepare (double rate) override
    {
        sampleRate = rate;
        string.prepare (rate);
        reset();
    }
    void reset() override
    {
        string.reset();
        peak = 0.0f;
        playing = false;
        lastHz = 0.0;
    }
    bool holdsVoice() const override { return true; }
    bool voiceActive() const override { return playing && (gate || peak > 1.0e-4f); }

    void process (const ProcessArgs& a) override
    {
        const auto* note = a.connected[inNotes] && a.notesIn[inNotes] != nullptr ? a.notesIn[inNotes] : a.voiceNote;
        const auto v = [&] (int s) { return index[s] >= 0 ? a.param (index[s]) : fallback[s]; };
        const int pick = std::clamp ((int) std::lround (v (sExcite)), 0, (int) family.excites.size() - 1);
        excite = family.excites[(size_t) pick];

        const double hz = note != nullptr && note->note >= 0 ? note->hz * std::exp2 (((double) v (sSemi) + (double) v (sFine) / 100.0) / 12.0) : 0.0;
        if (note != nullptr && note->started && hz > 0.0)
        {
            keyTrack = std::clamp ((float) (note->note - 60) / 48.0f, -1.0f, 1.0f);
            string.setFrequency (hz);
            lastHz = hz;
            configure (v);
            string.trigger (note->velocity);
            playing = true;
        }
        else
        {
            if (hz > 0.0 && std::abs (hz - lastHz) > 1.0e-6 * hz)
            {
                string.setFrequency (hz);
                lastHz = hz;
            }
            configure (v);
        }
        gate = note != nullptr && note->gate;

        float* outL = a.audioOut[0][0];
        float* outR = a.audioOut[0][1];
        if (! playing)
        {
            std::fill (outL, outL + a.n, 0.0f);
            std::fill (outR, outR + a.n, 0.0f);
            return;
        }
        const float trim = Voice::exciterTrimFor (excite, Voice::currentExciterLevels);
        const bool external = excite == (int) KarplusStrong::Excite::External;
        const float* inL = a.audioIn[inAudio][0];
        const float* inR = a.audioIn[inAudio][1];
        float level = 0.0f;
        for (int i = 0; i < a.n; ++i)
        {
            const float input = 0.5f * (inL[i] + inR[i]);
            if (! external && a.connected[inAudio]) string.addLiveInput (input);
            const float raw = string.process (0.0f, gate, external ? input : 0.0f);
            const float side = string.side();
            const float g = trim * (index[sLevel] >= 0 ? a.paramAt (index[sLevel], i) : fallback[sLevel]);
            const float l = (raw + side) * g, r = (raw - side) * g;
            outL[i] = std::isfinite (l) ? l : 0.0f;
            outR[i] = std::isfinite (r) ? r : 0.0f;
            level = std::max (level, std::abs (outL[i]) + std::abs (outR[i]));
        }
        // The voice ends once the string has died away after its key is up.
        peak = std::max (level, peak * 0.97f);
        if (! std::isfinite (peak)) { string.reset(); peak = 0.0f; }
    }

private:
    // ilanaSynth's Voice::configureString, for one string with no stereo route.
    template <typename Value>
    void configure (const Value& v)
    {
        auto stiffness = v (sStiff), damping = v (sDamp), decay = v (sDecay);
        if (const float reg = v (sRegister); reg > 0.0f)
        {
            const auto amount = reg * 2.0f;
            const auto t = std::clamp (keyTrack * 2.0f, -1.0f, 1.0f);
            stiffness = std::clamp (stiffness + amount * (0.16f + 0.35f * std::max (0.0f, t) - 0.1f * std::max (0.0f, -t)), 0.0f, 1.0f);
            damping = std::clamp (damping - amount * 0.25f * t, 0.0f, 1.0f);
            decay = std::clamp (decay - amount * 0.05f * t, 0.0f, 1.0f);
        }
        string.setParams ((KarplusStrong::Excite) std::clamp (excite, 0, KarplusStrong::numExcites - 1), v (sSustain), damping, decay);
        string.setPhysicalParams (stiffness, v (sPickup), v (sPosition), v (sHardness), v (sPickPos), v (sSlap) > 0.5f);
        string.setBowAndBuzz (v (sGrip), v (sSpeed), v (sBuzz), v (sRattle));
        string.setSplit (v (sSplit));
        string.setClick (v (sClick));
        string.setKeysParams (v (sHammer), v (sDamper));
        string.setEco (false);
        string.setFeedbackParams (v (sFbGain), v (sFbDistance));
        string.setModalShape (v (sSize), v (sScale));
        const auto part = [&] (int s) { return (int) std::lround (v (s)); };
        if (string.isModal())
        {
            const auto choice = ModalEngineParts::kitBody (part (sMpBody));
            const auto* body = choice.kind == ModalEngineParts::KitBody::recorded ? nullptr
                               : choice.kind == ModalEngineParts::KitBody::builtIn ? &ModalEngineParts::body (choice.body)
                               : choice.kind == ModalEngineParts::KitBody::engineA ? &ModalEngineParts::body (part (sMeBody))
                                                                                  : &ModalEngineParts::body (part (sMeBodyB));
            string.setModalEdits ({ v (sMpStretch), v (sMpTilt), v (sMpOddEven), v (sMpAttack), v (sMpMorph), body });
        }
        if (string.isModalEngine())
            string.setModalEngineParts (part (sMeExciter), part (sMeString), part (sMeBody), part (sMeExciterB), v (sMeExcMorph),
                                        part (sMeBodyB), v (sMeMorph), {});
        if (string.isElectric())
            string.setElectricParams (v (sEpDistance), v (sEpPosition));
    }

    const Family& family;
    int index[numSlots];
    float fallback[numSlots];
    KarplusStrong string;
    double sampleRate = 48000.0, lastHz = 0.0;
    int excite = 0;
    float keyTrack = 0.0f, peak = 0.0f;
    bool playing = false, gate = false;
};

void addKind (std::vector<KindDef>& c, const char* id, const char* name, const Family& family,
              std::vector<ParamDef> params, std::vector<SectionDef> sections)
{
    KindDef k;
    k.id = id; k.name = name; k.category = "Oscillators"; k.group = "PHYSICAL";
    k.inputs = { { "notes", "Notes", PortType::Notes }, { "in", "In", PortType::Audio } };
    k.outputs = { { "out", "Out", PortType::Audio } };
    params.push_back (plainKnob ("semi", "Semi", -24, 24, 0, "st"));
    params.push_back (plainKnob ("fine", "Fine", -100, 100, 0, "ct"));
    params.push_back (plainKnob ("level", "Level", 0, 1, 0.8f));
    sections.push_back ({ "OUTPUT", { "semi", "fine", "level" } });
    k.params = std::move (params);
    k.sections = std::move (sections);
    k.runMode = RunMode::PerNoteDefault;
    const std::string kindId = id;
    k.create = [&family, kindId] { return std::make_unique<PhysicalModule> (family, *findKind (kindId)); };
    c.push_back (std::move (k));
}
} // namespace

ParamDef oscKnob (const char* id, const char* label) { return oscKnobImpl (id, label); }

void addPhysicalKinds (std::vector<KindDef>& c)
{
    addKind (c, "string", "String", stringFamily(),
             { exciteMenu (stringFamily().excites, 0), oscKnob ("string_decay", "Decay"), oscKnob ("string_damp", "Damp"),
               oscKnob ("string_sustain", "Sustain"), oscKnob ("string_stiffness", "Stiff"), oscKnob ("register", "Register"),
               oscKnob ("damper", "Damper"), oscKnob ("bridge_buzz", "Buzz"), oscKnob ("fret_rattle", "Rattle"),
               oscKnob ("string_split", "Split"),
               oscKnob ("string_slap", "Slap"), oscKnob ("string_excite_pos", "Position"), oscKnob ("string_pick_hardness", "Hardness"),
               oscKnob ("hammer_hard", "Hammer"), oscKnob ("bow_pressure", "Grip"), oscKnob ("bow_speed", "Speed"),
               oscKnob ("fb_gain", "Amp Gain"), oscKnob ("fb_distance", "Distance"),
               oscKnob ("string_pickup", "Pickup"), oscKnob ("string_click", "Click") },
             { { "EXCITER", { "excite", "string_slap", "string_excite_pos", "string_pick_hardness", "hammer_hard" } },
               { "BOW & FEEDBACK", { "bow_pressure", "bow_speed", "fb_gain", "fb_distance" } },
               { "STRING", { "string_decay", "string_damp", "string_sustain", "string_stiffness", "register", "damper" } },
               { "PICKUP & BUZZ", { "string_pickup", "string_click", "bridge_buzz", "fret_rattle", "string_split" } } });

    addKind (c, "epiano", "Electric Piano", electricFamily(),
             { exciteMenu (electricFamily().excites, 0), oscKnob ("hammer_hard", "Hammer"), oscKnob ("ep_distance", "Distance"),
               oscKnob ("ep_position", "Offset"), oscKnob ("string_decay", "Decay"), oscKnob ("string_damp", "Damp"),
               oscKnob ("damper", "Damper") },
             { { "HAMMER & PICKUP", { "excite", "hammer_hard", "ep_distance", "ep_position" } },
               { "TINE", { "string_decay", "string_damp", "damper" } } });

    addKind (c, "modal", "Modal", modalFamily(),
             { exciteMenu (modalFamily().excites, 0), oscKnob ("hammer_hard", "Hammer"), oscKnob ("modal_size", "Size"),
               oscKnob ("modal_scale", "Scale"),
               oscKnob ("string_slap", "Pizz"), oscKnob ("string_excite_pos", "Position"), oscKnob ("bow_pressure", "Grip"),
               oscKnob ("bow_speed", "Speed"), oscKnob ("bridge_buzz", "Wolf"),
               oscKnob ("string_decay", "Decay"), oscKnob ("string_damp", "Damp"), oscKnob ("string_stiffness", "Stiff"),
               oscKnob ("damper", "Damper"),
               oscKnob ("mp_body", "Body"), oscKnob ("mp_morph", "Morph"), oscKnob ("mp_stretch", "Stretch"),
               oscKnob ("mp_tilt", "Tilt"), oscKnob ("mp_odd_even", "Odd / Even"), oscKnob ("mp_attack", "Attack") },
             { { "EXCITER", { "excite", "hammer_hard", "modal_size", "modal_scale" } },
               { "BOW (MODAL BOWED)", { "string_slap", "string_excite_pos", "bow_pressure", "bow_speed", "bridge_buzz" } },
               { "STRING", { "string_decay", "string_damp", "string_stiffness", "damper" } },
               { "KIT", { "mp_body", "mp_morph", "mp_stretch", "mp_tilt", "mp_odd_even", "mp_attack" } } });

    addKind (c, "modal_engine", "Modal Engine", engineFamily(),
             { oscKnob ("me_exciter", "Exciter"), oscKnob ("me_exciter_b", "Exciter B"), oscKnob ("me_exc_morph", "Exc Morph"),
               oscKnob ("string_excite_pos", "Position"), oscKnob ("bow_pressure", "Grip"), oscKnob ("bow_speed", "Speed"),
               oscKnob ("hammer_hard", "Hammer"),
               oscKnob ("me_string", "String"), oscKnob ("string_decay", "Decay"), oscKnob ("string_damp", "Damp"),
               oscKnob ("string_stiffness", "Stiff"), oscKnob ("bridge_buzz", "Buzz"),
               oscKnob ("me_body", "Body"), oscKnob ("me_body_b", "Body B"), oscKnob ("me_morph", "Morph"),
               oscKnob ("modal_size", "Size"), oscKnob ("modal_scale", "Scale"), oscKnob ("damper", "Damper") },
             { { "EXCITER", { "me_exciter", "me_exciter_b", "me_exc_morph", "string_excite_pos", "bow_pressure", "bow_speed", "hammer_hard" } },
               { "STRING", { "me_string", "string_decay", "string_damp", "string_stiffness", "bridge_buzz" } },
               { "BODY", { "me_body", "me_body_b", "me_morph", "modal_size", "modal_scale", "damper" } } });
}

// The ilanaSynth exciter number each family box's menu entry plays, for the
// preset import: the box and its menu position, or nullptr for none.
const char* physicalKindFor (int excite, int& menuIndex)
{
    const std::pair<const char*, const Family*> families[] { { "string", &stringFamily() }, { "epiano", &electricFamily() },
                                                             { "modal", &modalFamily() }, { "modal_engine", &engineFamily() } };
    for (auto& [id, fam] : families)
        for (size_t i = 0; i < fam->excites.size(); ++i)
            if (fam->excites[i] == excite) { menuIndex = (int) i; return id; }
    menuIndex = 0;
    return nullptr;
}
} // namespace ilm
