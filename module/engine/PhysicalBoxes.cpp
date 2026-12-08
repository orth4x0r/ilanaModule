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
#include "dsp/PianoTuning.h"
#include "dsp/Voice.h"
#include "dsp/VoiceInternal.h"

#include <algorithm>
#include <array>
#include <atomic>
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
    sSemi, sFine, sLevel, sPan, sTrimOld, sUnison, sUniMode, sDetune, sUniBlend, sSpread, sCouple, sChord, sMeOutput, numSlots
};

const char* const slotIds[numSlots] {
    "excite", "string_decay", "string_damp", "string_sustain", "string_stiffness", "string_pickup", "string_excite_pos",
    "string_pick_hardness", "string_pick_pos", "string_slap", "bow_pressure", "bow_speed", "bridge_buzz", "fret_rattle",
    "string_split", "string_click", "hammer_hard", "damper", "register", "ep_distance", "ep_position", "fb_gain",
    "fb_distance", "modal_size", "modal_scale", "me_exciter", "me_string", "me_body", "me_body_b", "me_morph",
    "me_exciter_b", "me_exc_morph", "mp_body", "mp_morph", "mp_stretch", "mp_tilt", "mp_odd_even", "mp_attack",
    "semi", "fine", "level", "pan", "trim_old", "unison", "uni_mode", "detune", "uni_blend", "spread", "couple", "chord", "me_output"
};

class PhysicalModule final : public Module
{
public:
    enum { inNotes, inAudio };

    // fixedStage: the split Modal Engine's Body and Room boxes (step 4).
    PhysicalModule (const Family& f, const KindDef& kind, ModalEngine::Stage fixed = ModalEngine::Stage::full)
        : family (f), fixedStage (fixed)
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
        // The unison strings are made when UNISON first asks for them (warm):
        // a string's buffers are large, and most boxes play one.
        const int ready = std::max (1, preparedLanes.load());
        for (int u = 0; u < ready; ++u) lane (u).prepare (rate);
        reset();
    }
    void reset() override
    {
        for (int u = 0, ready = preparedLanes.load(); u < ready; ++u) lane (u).reset();
        peak = 0.0f;
        playing = false;
        lastHz = 0.0;
    }
    bool holdsVoice() const override { return true; }
    bool voiceActive() const override { return playing && (gate || peak > 1.0e-4f); }
    // Message thread: the strings UNISON asks for, made before the audio thread may play them.
    void warm (const float* params) override
    {
        if (index[sUnison] < 0) return;
        const int want = std::clamp ((int) std::lround (params[index[sUnison]]), 1, maxLanes);
        const int ready = preparedLanes.load();
        if (want <= ready) return;
        for (int u = ready; u < want; ++u)
        {
            auto string = std::make_unique<KarplusStrong>();
            string->prepare (sampleRate);
            string->reset();
            extraStrings[(size_t) u] = std::move (string);
        }
        preparedLanes.store (want);
    }

    void process (const ProcessArgs& a) override
    {
        const auto* note = a.connected[inNotes] && a.notesIn[inNotes] != nullptr ? a.notesIn[inNotes] : a.voiceNote;
        const auto v = [&] (int s) { return index[s] >= 0 ? a.param (index[s]) : fallback[s]; };
        const int pick = std::clamp ((int) std::lround (v (sExcite)), 0, (int) family.excites.size() - 1);
        excite = family.excites[(size_t) pick];
        stage = fixedStage != ModalEngine::Stage::full ? fixedStage
                : index[sMeOutput] >= 0 && v (sMeOutput) > 0.5f ? ModalEngine::Stage::string : ModalEngine::Stage::full;
        // (Body and Room take the stage before's sound, not a voice's note level.)
        const bool staged = stage == ModalEngine::Stage::body || stage == ModalEngine::Stage::room;

        const double hz = note != nullptr && note->note >= 0 ? note->hz * std::exp2 (((double) v (sSemi) + (double) v (sFine) / 100.0) / 12.0) : 0.0;
        const bool start = note != nullptr && note->started && hz > 0.0;
        if (start)
        {
            // ilanaSynth's unison on a string: up to eight strings, detuned as
            // its unison layout detunes them, the centre ones at full level and
            // the rest at BLEND, together at the level of one.
            lanes = std::clamp ((int) std::lround (v (sUnison)), 1, std::max (1, preparedLanes.load()));
            // With REGISTER up, a hammered note has no more strings than a grand's
            // (one in the lowest bass, two in the low bass, three from the tenor).
            if (v (sRegister) > 0.0f && lanes > 1
                && (excite == (int) KarplusStrong::Excite::Hammer || excite == (int) KarplusStrong::Excite::Piano))
                lanes = std::min (lanes, note->note < 35 ? 1 : (note->note < 47 ? 2 : 3));
            const int mode = (int) std::lround (v (sUniMode));
            const int chord = (int) std::lround (v (sChord));
            float power = 0.0f;
            for (int u = 0; u < lanes; ++u)
            {
                const float position = lanes > 1 ? (float) u / (float) (lanes - 1) * 2.0f - 1.0f : 0.0f;
                laneCents[(size_t) u] = (float) (100.0 * (chordInterval (chord, u) + (lanes > 1 ? unisonStackInterval (mode, u, lanes) : 0)));
                lanePosition[(size_t) u] = lanes > 1 ? (float) unisonDetunePosition (mode, position) : 0.0f;
                const bool centre = lanes == 1 || u == (lanes - 1) / 2 || u == lanes / 2;
                laneGain[(size_t) u] = centre ? 1.0f : std::clamp (v (sUniBlend), 0.0f, 1.0f);
                power += laneGain[(size_t) u] * laneGain[(size_t) u];
            }
            const float norm = 1.0f / std::sqrt (std::max (1.0e-6f, power));
            for (int u = 0; u < lanes; ++u) laneGain[(size_t) u] *= norm;
            keyTrack = std::clamp ((float) (note->note - 60) / 48.0f, -1.0f, 1.0f);
            lastHz = hz;
            setFrequencies (hz, v (sDetune));
            for (int u = 0; u < lanes; ++u) configure (lane (u), v);
            for (int u = 0; u < lanes; ++u) lane (u).trigger (note->velocity);
            playing = true;
        }
        else
        {
            if (hz > 0.0 && (std::abs (hz - lastHz) > 1.0e-6 * hz || v (sDetune) != lastDetune))
            {
                lastHz = hz;
                setFrequencies (hz, v (sDetune));
            }
            for (int u = 0; u < lanes; ++u) configure (lane (u), v);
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
        // An ilanaSynth patch saved before this exciter's level trim plays untrimmed, as it did there.
        const bool oldTrim = index[sTrimOld] >= 0 && a.param (index[sTrimOld]) > 0.5f;
        const float trim = oldTrim ? 1.0f : Voice::exciterTrimFor (excite, Voice::currentExciterLevels);
        const bool external = excite == (int) KarplusStrong::Excite::External;
        // Coupled strings share the bridge, which soaks up their in-phase motion.
        const float couple = v (sCouple);
        const float bridgeGain = lanes > 1 && couple > 0.0f ? -couple * couple * 30.0f * PianoTuning::get().coupling / (float) lanes : 0.0f;
        const float spread = std::clamp (v (sSpread), 0.0f, 1.0f);
        const float* inL = a.audioIn[inAudio][0];
        const float* inR = a.audioIn[inAudio][1];
        float level = 0.0f;
        for (int i = 0; i < a.n; ++i)
        {
            const float input = 0.5f * (inL[i] + inR[i]);
            const float g = index[sLevel] >= 0 ? a.paramAt (index[sLevel], i) : fallback[sLevel];
            const float pan = index[sPan] >= 0 ? a.paramAt (index[sPan], i) : 0.0f;
            float l = 0.0f, r = 0.0f, sum = 0.0f;
            for (int u = 0; u < lanes; ++u)
            {
                auto& string = lane (u);
                if (! external && ! staged && a.connected[inAudio]) string.addLiveInput (input);
                if (staged)
                {
                    // The stage before's (centred) sound in, the same out on both sides.
                    const float y = string.process (0.0f, gate, 0.5f * (inL[i] + inR[i]));
                    l = r = y;
                    continue;
                }
                const float raw = string.process (0.0f, gate, external ? input : 0.0f) * trim;
                const float side = string.side() * trim;
                sum += raw;
                // ilanaSynth's constant-power pan: centred, each side is 0.7071 of the string.
                const float lanePan = std::clamp (pan + (lanes > 1 ? spread * ((float) u / (float) (lanes - 1) * 2.0f - 1.0f) : 0.0f), -1.0f, 1.0f);
                const float angle = (lanePan * 0.5f + 0.5f) * 1.5707963f;
                const float gl = laneGain[(size_t) u] * g;
                l += (raw + side) * gl * std::cos (angle);
                r += (raw - side) * gl * std::sin (angle);
            }
            if (bridgeGain != 0.0f)
                for (int u = 0; u < lanes; ++u) lane (u).addBridgeInput (bridgeGain * sum);
            outL[i] = std::isfinite (l) ? l : 0.0f;
            outR[i] = std::isfinite (r) ? r : 0.0f;
            level = std::max (level, std::abs (outL[i]) + std::abs (outR[i]));
        }
        // The voice ends once the strings have died away after the key is up.
        peak = std::max (level, peak * 0.97f);
        if (! std::isfinite (peak)) { reset(); }
    }

private:
    // ilanaSynth's Voice::configureString, for one string with no stereo route.
    void setFrequencies (double hz, float detune)
    {
        lastDetune = detune;
        for (int u = 0; u < lanes; ++u)
            lane (u).setFrequency (hz * std::exp2 ((laneCents[(size_t) u] + lanePosition[(size_t) u] * detune) / 1200.0));
    }

    template <typename Value>
    void configure (KarplusStrong& string, const Value& v)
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
            string.setModalEngineStage (stage);
        if (string.isModalEngine())
            string.setModalEngineParts (part (sMeExciter), part (sMeString), part (sMeBody), part (sMeExciterB), v (sMeExcMorph),
                                        part (sMeBodyB), v (sMeMorph), {});
        if (string.isElectric())
            string.setElectricParams (v (sEpDistance), v (sEpPosition));
    }

    const Family& family;
    ModalEngine::Stage fixedStage = ModalEngine::Stage::full, stage = ModalEngine::Stage::full;
    int index[numSlots];
    float fallback[numSlots];
    static constexpr int maxLanes = 8;
    // String 0 lives here; the unison strings are made on demand (each is large).
    KarplusStrong firstString;
    std::array<std::unique_ptr<KarplusStrong>, maxLanes> extraStrings;
    KarplusStrong& lane (int u) { return u == 0 ? firstString : *extraStrings[(size_t) u]; }
    int lanes = 1;
    std::atomic<int> preparedLanes { 1 };
    std::array<float, maxLanes> laneGain { 1.0f }, laneCents {}, lanePosition {};
    float lastDetune = 0.0f;
    double sampleRate = 48000.0, lastHz = 0.0;
    int excite = 0;
    float keyTrack = 0.0f, peak = 0.0f;
    bool playing = false, gate = false;
};

void addKind (std::vector<KindDef>& c, const char* id, const char* name, const Family& family,
              std::vector<ParamDef> params, std::vector<SectionDef> sections, bool engineOutput = false)
{
    if (engineOutput)
    {
        // Appended: the split's string stage gives the bridge, for Modal Engine Body.
        ParamDef o; o.id = "me_output"; o.name = "Output"; o.kind = ParamKind::Choice;
        o.choices = { "Full", "String only" }; o.min = 0; o.max = 1; o.def = 0;
        params.push_back (o);
    }
    KindDef k;
    k.id = id; k.name = name; k.category = "Oscillators"; k.group = "PHYSICAL";
    k.inputs = { { "notes", "Notes", PortType::Notes }, { "in", "In", PortType::Audio } };
    k.outputs = { { "out", "Out", PortType::Audio } };
    params.push_back (plainKnob ("semi", "Semi", -24, 24, 0, "st"));
    params.push_back (plainKnob ("fine", "Fine", -100, 100, 0, "ct"));
    params.push_back (plainKnob ("level", "Level", 0, 1, 0.8f));
    params.push_back (plainKnob ("pan", "Pan", -1, 1, 0)); // appended: unison strings spread
    {
        ParamDef t; t.id = "trim_old"; t.name = "Level Match"; t.kind = ParamKind::Choice;
        t.choices = { "Current", "Old (ilanaSynth)" }; t.min = 0; t.max = 1; t.def = 0;
        params.push_back (t); // appended: imported patches saved before an exciter's trim
    }
    // Appended: unison strings (ilanaSynth plays up to eight), coupled at the bridge.
    {
        ParamDef u; u.id = "unison"; u.name = "Unison"; u.kind = ParamKind::Choice;
        u.choices = { "1", "2", "3", "4", "5", "6", "7", "8" }; u.min = 1; u.max = 8; u.def = 1;
        params.push_back (u);
    }
    params.push_back (oscKnob ("uni_mode", "Mode"));
    params.push_back (oscKnob ("detune", "Detune"));
    params.push_back (oscKnob ("uni_blend", "Blend"));
    params.push_back (oscKnob ("spread", "Spread"));
    params.push_back (oscKnob ("couple", "Coupling"));
    params.push_back (oscKnob ("chord", "Chord"));
    sections.push_back ({ "OUTPUT", { "semi", "fine", "level", "pan", "trim_old" } });
    sections.push_back ({ "UNISON", { "unison", "uni_mode", "chord", "detune", "uni_blend", "spread", "couple" } });
    k.params = std::move (params);
    k.sections = std::move (sections);
    k.runMode = RunMode::PerNoteDefault;
    const std::string kindId = id;
    k.create = [&family, kindId] { return std::make_unique<PhysicalModule> (family, *findKind (kindId)); };
    c.push_back (std::move (k));
}
// The split Modal Engine's Body and Room: audio in (the stage before), notes
// in (each note is its own engine, struck with the string), no level or pan.
void addStageKind (std::vector<KindDef>& c, const char* id, const char* name, ModalEngine::Stage stage,
                   std::vector<ParamDef> params, std::vector<SectionDef> sections)
{
    KindDef k;
    k.id = id; k.name = name; k.category = "Shapers"; k.group = "PHYSICAL";
    k.inputs = { { "notes", "Notes", PortType::Notes }, { "in", "In", PortType::Audio } };
    k.outputs = { { "out", "Out", PortType::Audio } };
    k.params = std::move (params);
    k.sections = std::move (sections);
    k.runMode = RunMode::PerNoteDefault;
    const std::string kindId = id;
    k.create = [kindId, stage] { return std::make_unique<PhysicalModule> (engineFamily(), *findKind (kindId), stage); };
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
               { "BODY", { "me_body", "me_body_b", "me_morph", "modal_size", "modal_scale", "damper", "me_output" } } },
             true);

    // Roadmap step 4: the Modal Engine split open (Split.h splitBox) is the
    // box above on OUTPUT String only (the bridge), then these two, each its
    // own Modal Engine playing one stage, so the chain sounds as the box.
    addStageKind (c, "me_body", "Modal Engine Body", ModalEngine::Stage::body,
                  { oscKnob ("me_body", "Body"), oscKnob ("me_body_b", "Body B"), oscKnob ("me_morph", "Morph"), oscKnob ("modal_size", "Size") },
                  { { "BODY", { "me_body", "me_body_b", "me_morph", "modal_size" } } });
    addStageKind (c, "me_room", "Modal Engine Room", ModalEngine::Stage::room, {}, {});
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
