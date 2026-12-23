#include "VitalImport.h"

#include "VitalParams.h"
#include "VitalWavetable.h"
#include "../dsp/Modulation.h"
#include "../dsp/TensionAdsr.h"

#include <cmath>
#include <functional>
#include <unordered_map>

// See VitalImport.h. Vital's raw values are turned into what its engine uses
// (the scale from synth_parameters.cpp), then into ilanaSynth's units.
// Vital sources read: src/common/synth_parameters.cpp, load_save.cpp,
// line_generator.cpp, src/interface/look_and_feel/synth_strings.h,
// src/synthesis/framework/synth_module.cpp (value scales), utils.cpp
// (effect order), modules/producers_module.cpp and filters_module.cpp
// (routing), modules/modulation_connection_processor.cpp (bipolar, power,
// amount), modulators/envelope.cpp (stage curves), modulators/synth_lfo.cpp
// (envelope modes), modules/synth_voice_handler.cpp (envelope 1 squared),
// producers/synth_oscillator.cpp (unison, warps, FM / RM, wave frame),
// effects/distortion.cpp, effects/reverb.cpp and modules/chorus_module.cpp
// (mixes), modules/equalizer_module.cpp (band modes).

namespace vitalimport
{
namespace
{
// Calibration factors, fitted against Vital's own renders (tools/vital_ab.py,
// tools/vital_probe.py). ILANA_VITAL_CAL="name=value,..." overrides them
// (calibration runs only).
float cal (const char* name, float fallback)
{
    static const juce::StringPairArray overrides = []
    {
        juce::StringPairArray pairs;
        for (const auto& item : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("ILANA_VITAL_CAL", {}), ",", ""))
            if (item.contains ("="))
                pairs.set (item.upToFirstOccurrenceOf ("=", false, false).trim(), item.fromFirstOccurrenceOf ("=", false, false).trim());
        return pairs;
    }();
    const auto value = overrides[name];
    return value.isNotEmpty() ? value.getFloatValue() : fallback;
}

const std::unordered_map<std::string, const ParamInfo*>& paramTable()
{
    static const auto table = []
    {
        std::unordered_map<std::string, const ParamInfo*> map;
        for (const auto& info : vitalParams)
            map[info.name] = &info;
        return map;
    }();
    return table;
}

const ParamInfo* infoFor (const juce::String& name)
{
    const auto& table = paramTable();
    const auto it = table.find (name.toStdString());
    return it != table.end() ? it->second : nullptr;
}

float applyScale (Scale scale, float raw)
{
    switch (scale)
    {
        case Scale::Quadratic:   return raw * raw;
        case Scale::Cubic:       return raw * raw * raw;
        case Scale::Quartic:     return raw * raw * raw * raw;
        case Scale::SquareRoot:  return std::sqrt (std::max (0.0f, raw));
        case Scale::Exponential: return std::exp2 (raw);
        case Scale::Indexed:     return std::round (raw);
        case Scale::Linear:      break;
    }
    return raw;
}

float midiToHz (float note) { return 440.0f * std::exp2 ((note - 69.0f) / 12.0f); }

// Vital's LFO and modulation remap shapes: points (x, y with y = 0 at the
// top), a power per segment and an optional smooth (cosine) transition
// (LineGenerator::render). Sampled into an ilanaSynth curve (y -1..1); a
// segment whose power fits ilanaSynth's tension (k = 5 tension, the same
// e^(k t) family) keeps one point, a stronger or smoothed one is split.
struct Line
{
    std::vector<std::pair<float, float>> points;
    std::vector<float> powers;
    bool smooth = false;

    bool parse (const juce::var& v)
    {
        if (! v.isObject())
            return false;
        const auto* pts = v["points"].getArray();
        const auto* pws = v["powers"].getArray();
        const int n = (int) v.getProperty ("num_points", 0);
        if (pts == nullptr || n < 1)
            return false;
        for (int i = 0; i < n && i * 2 + 1 < pts->size(); ++i)
            points.push_back ({ (float) (*pts)[i * 2], (float) (*pts)[i * 2 + 1] });
        for (int i = 0; i < (int) points.size(); ++i)
            powers.push_back (pws != nullptr && i < pws->size() ? (float) (*pws)[i] : 0.0f);
        smooth = (bool) v.getProperty ("smooth", false);
        return ! points.empty();
    }

    static float powerScale (float t, float power)
    {
        if (std::abs (power) < 0.01f)
            return t;
        return (std::exp (power * t) - 1.0f) / (std::exp (power) - 1.0f);
    }

    static float smoothTransition (float t) { return 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * t); }

    // Vital's value (1 - y) at phase x in 0..1.
    float valueAt (float x) const
    {
        if (points.size() == 1)
            return 1.0f - points[0].second;
        if (x <= points.front().first)
            return 1.0f - points.front().second;
        for (size_t i = 0; i + 1 < points.size(); ++i)
        {
            const auto& a = points[i];
            const auto& b = points[i + 1];
            if (x <= b.first)
            {
                auto t = b.first > a.first ? (x - a.first) / (b.first - a.first) : 1.0f;
                if (smooth)
                    t = smoothTransition (t);
                t = juce::jlimit (0.0f, 1.0f, powerScale (t, powers[i]));
                return 1.0f - (a.second + t * (b.second - a.second));
            }
        }
        return 1.0f - points.back().second;
    }

    LfoCurve toCurve() const
    {
        LfoCurve curve;
        curve.points.clear();
        const auto add = [&curve] (float x, float value, float tension)
        { curve.points.push_back ({ x, juce::jlimit (-1.0f, 1.0f, 2.0f * value - 1.0f), tension }); };

        if (points.front().first > 0.0f)
            add (0.0f, valueAt (0.0f), 0.0f);
        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto x = points[i].first;
            const auto value = 1.0f - points[i].second;
            const auto last = i + 1 == points.size();
            const auto power = last ? 0.0f : powers[i];
            const auto split = ! last && (smooth || std::abs (power) > 5.0f);
            add (x, value, split ? 0.0f : power / 5.0f);
            if (split)
            {
                const auto nextX = points[i + 1].first;
                constexpr int pieces = 12;
                for (int k = 1; k < pieces; ++k)
                {
                    const auto px = x + (nextX - x) * (float) k / (float) pieces;
                    add (px, valueAt (px), 0.0f);
                }
            }
        }
        if (points.back().first < 1.0f)
            add (1.0f, valueAt (1.0f), 0.0f);
        curve.sanitise();
        return curve;
    }
};

struct Converter
{
    const juce::var& settings;
    Conversion& out;

    Converter (const juce::var& s, Conversion& o) : settings (s), out (o) {}

    bool has (const juce::String& name) const { return settings.hasProperty (juce::Identifier (name)); }

    // The raw value as saved (else Vital's default).
    float raw (const juce::String& name) const
    {
        const auto id = juce::Identifier (name);
        const auto* info = infoFor (name);
        if (! settings.hasProperty (id))
            return info != nullptr ? info->def : 0.0f;
        // (A damaged file can hold anything: a choice stays in its list, a knob
        // within one travel of its range, and what isn't a number is the default.)
        const auto value = (float) (double) settings[id];
        if (! std::isfinite (value))
            return info != nullptr ? info->def : 0.0f;
        if (info == nullptr)
            return juce::jlimit (-1.0e6f, 1.0e6f, value);
        const auto over = info->scale == Scale::Indexed ? 0.0f : info->max - info->min;
        return juce::jlimit (info->min - over, info->max + over, value);
    }

    // What Vital's engine uses (the value scale applied).
    float eng (const juce::String& name) const
    {
        const auto* info = infoFor (name);
        return info != nullptr ? applyScale (info->scale, raw (name)) : raw (name);
    }

    int idx (const juce::String& name) const { return (int) std::lround (raw (name)); }
    bool on (const juce::String& name) const
    {
        // A filter at MIX below half passes mostly dry: here (no filter MIX)
        // it counts as off rather than fully wet.
        for (auto* filter : { "filter_1_", "filter_2_", "filter_fx_" })
            if (name == juce::String (filter) + "on")
                return raw (name) > 0.5f && raw (juce::String (filter) + "mix") >= 0.5f;
        return raw (name) > 0.5f;
    }

    void set (const juce::String& id, float value) { out.values.push_back ({ id, value }); }
    void note (const juce::String& text) { out.notes.addIfNotAlreadyThere (text); }

    // ---- What each Vital parameter becomes ---------------------------------

    // A modulatable mapping: the ilanaSynth parameter (or explicit mod
    // destination) and the function from Vital's raw value to its unit.
    enum class Kind { Param, Explicit, ExplicitOctaves };
    struct Target
    {
        Kind kind = Kind::Param;
        juce::String id;       // parameter (Param, and for setting the base)
        int destination = 0;   // explicit destination
        float span = 1.0f;     // explicit: unit per depth 1 (octaves for ExplicitOctaves)
        std::function<float (float)> fromRaw;
    };
    std::unordered_map<std::string, Target> targets;

    static int explicitDest (const char* name) { return Mod::getDestinationNames().indexOf (name); }

    void map (const juce::String& vital, Kind kind, const juce::String& id, int destination, float span,
              std::function<float (float)> fromRaw)
    {
        targets[vital.toStdString()] = Target { kind, id, destination, span, std::move (fromRaw) };
    }

    // ---- Parameter conversions -------------------------------------------------
    static constexpr const char* oscPrefix[3] = { "osc1", "osc2", "sub" };

    // Vital oscillator 1-3 -> ilanaSynth OSC 1-3.
    void oscillators()
    {
        for (int o = 0; o < 3; ++o)
        {
            const juce::String v = "osc_" + juce::String (o + 1) + "_";
            const juce::String p = oscPrefix[o];
            const auto isOn = on (v + "on");
            set (p + "_on", isOn ? 1.0f : 0.0f);
            if (! isOn)
                continue;
            set (p + "_mode", 0.0f);

            // Level: Vital squares the knob (quadratic).
            map (v + "level", Kind::Explicit, p + "_level", explicitDest (o == 0 ? "Osc1 Level" : o == 1 ? "Osc2 Level" : "Osc3 Level"), 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r * r); });
            map (v + "pan", Kind::Explicit, p + "_pan", explicitDest (o == 0 ? "Osc1 Pan" : o == 1 ? "Osc2 Pan" : "Osc3 Pan"), Mod::Range::oscPan,
                 [] (float r) { return juce::jlimit (-1.0f, 1.0f, r); });

            // Pitch: transpose in semitones plus tune (-1..1 semitone).
            const auto transpose = raw (v + "transpose") + std::round (raw ("voice_transpose"));
            auto semis = std::round (transpose);
            auto fine = (transpose - semis) * 100.0f + (raw (v + "tune") + raw ("voice_tune")) * 100.0f;
            if (std::abs (fine) > 100.0f) // (past FINE's reach: whole semitones go to SEMI)
            {
                const auto whole = std::round (fine / 100.0f);
                semis += whole;
                fine -= whole * 100.0f;
            }
            set (p + "_semi", juce::jlimit (-24.0f, 24.0f, semis));
            if (std::abs (semis) > 24.0f)
                note ("Oscillator " + juce::String (o + 1) + " transpose " + juce::String ((int) semis) + " st is past +-24: clamped.");
            set (p + "_fine", juce::jlimit (-100.0f, 100.0f, fine));
            map (v + "transpose", Kind::Explicit, {}, explicitDest (o == 0 ? "Osc1 Pitch" : o == 1 ? "Osc2 Pitch" : "Osc3 Pitch"), 48.0f,
                 [] (float r) { return r; });
            map (v + "tune", Kind::Explicit, {}, explicitDest (o == 0 ? "Osc1 Pitch" : o == 1 ? "Osc2 Pitch" : "Osc3 Pitch"), 48.0f,
                 [] (float r) { return r; });

            // Unison. Vital: the outer voices sit at +-detune_range (semitones,
            // default 2) x unison_detune^2 / 100 ... in cents: cents = range x
            // detune_engine (setPhaseIncMults), spread by detune_power.
            const auto voices = juce::jlimit (1, 16, idx (v + "unison_voices"));
            set (p + "_unison", (float) voices);
            const auto range = raw (v + "detune_range");
            map (v + "unison_detune", Kind::Explicit, p + "_detune", explicitDest (o == 0 ? "Osc1 Detune" : o == 1 ? "Osc2 Detune" : "Osc3 Detune"), Mod::Range::detuneCents,
                 [range] (float r) { return juce::jlimit (0.0f, 200.0f, range * r * r * detuneScale ()); });
            if (std::abs (raw (v + "detune_power") - 1.5f) > 0.5f && voices > 2)
                note ("Unison detune curve (DETUNE POWER) is not modelled: voices are spread evenly.");
            map (v + "unison_blend", Kind::Explicit, p + "_uni_blend", explicitDest (o == 0 ? "Osc1 Unison Blend" : o == 1 ? "Osc2 Unison Blend" : "Osc3 Unison Blend"), 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
            map (v + "stereo_spread", Kind::Explicit, p + "_spread", explicitDest (o == 0 ? "Osc1 Spread" : o == 1 ? "Osc2 Spread" : "Osc3 Spread"), 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
            // Unison stacks: same order as ilanaSynth's list from Center Drop on.
            {
                static const int stackMap[] = { 0, 4, 4, 2, 5, 6, 6, 7, 8, 9, 10 };
                const auto stack = juce::jlimit (0, 10, idx (v + "stack_style"));
                set (p + "_uni_mode", (float) stackMap[stack]);
                if (stack == 2 || stack == 6)
                    note ("Unison stack \"" + juce::String (stack == 2 ? "Center Drop 24" : "2x Power Chord") + "\" became the nearest stack.");
            }
            if (std::abs (raw (v + "frame_spread")) > 0.5f && voices > 1)
                set (p + "_uni_frame", juce::jlimit (0.0f, 1.0f, std::abs (raw (v + "frame_spread")) / 128.0f));
            if (std::abs (raw (v + "distortion_spread")) > 0.01f && voices > 1)
                set (p + "_uni_warp", juce::jlimit (0.0f, 1.0f, std::abs (raw (v + "distortion_spread")) * 2.0f));

            // Frame: Vital's WAVE FRAME is the frame number itself (0..256),
            // held at the table's last frame; here FRAME spans the table.
            const auto last = (float) std::max (1, tableFrames[(size_t) o] - 1);
            map (v + "wave_frame", Kind::Explicit, p + "_frame", explicitDest (o == 0 ? "Osc1 Frame" : o == 1 ? "Osc2 Frame" : "Osc3 Frame"), 1.0f,
                 [last] (float r) { return juce::jlimit (0.0f, 1.0f, juce::jmin (r, last) / last); });

            if (! on (v + "midi_track"))
                note ("Oscillator " + juce::String (o + 1) + " ignores the keyboard in Vital (KEYTRACK off); here it follows the keys.");
            if (raw (v + "random_phase") < 0.99f || std::abs (raw (v + "phase") - 0.5f) > 0.01f)
                note ("Oscillator start phase and RANDOM PHASE have no match: phases are free running.");

            warp (o, v, p);
            spectral (o, v, p);
        }
    }

    static float detuneScale() { return cal ("detuneScale", 0.93f); }

    void warp (int o, const juce::String& v, const juce::String& p)
    {
        const auto type = idx (v + "distortion_type");
        const auto amount = raw (v + "distortion_amount");
        const auto warpDest = explicitDest (o == 0 ? "Osc1 Warp" : o == 1 ? "Osc2 Warp" : "Osc3 Warp");
        auto warpTo = [&] (int mode, std::function<float (float)> f)
        {
            set (p + "_warp", (float) mode);
            map (v + "distortion_amount", Kind::Explicit, p + "_warp_amt", warpDest, 1.0f,
                 [f] (float r) { return juce::jlimit (0.0f, 1.0f, f (juce::jlimit (0.0f, 1.0f, r))); });
        };
        switch (type)
        {
            case 0: set (p + "_warp", 0.0f); break;
            // Vital sync and formant: the cycle plays 2^(8 a - 4) times (1/16..16x,
            // 1x at the middle); ilanaSynth sync 1 + 7 a (1..8x), formant 1 + 15 a.
            // Below 1x (Vital plays part of the cycle) there is no match.
            case 1:
            case 2:
            {
                const auto top = type == 1 ? 7.0f : 15.0f;
                warpTo (type == 1 ? 1 : 16, [top] (float a) { return (std::exp2 (8.0f * a - 4.0f) - 1.0f) / top; });
                if (amount < 0.45f)
                    note (juce::String (type == 1 ? "Sync" : "Formant") + " warp below 1x (part of the cycle) has no match: plays the whole cycle.");
                if (type == 1 && amount > 0.875f)
                    note ("Sync warp past 8x is held at 8x.");
                break;
            }
            // Quantize: Vital 2^(0.85 (1-a)^3 bits + 1) steps; ilanaSynth 2^(1 + 8 (1 - a)).
            case 3: warpTo (7, [] (float a) { const auto d = 1.0f - a; return 1.0f - (0.85f * d * d * d * 8.0f) / 8.0f; }); break;
            // Bend: centred at 0.5 in Vital.
            case 4:
                set (p + "_warp", amount >= 0.5f ? 2.0f : 3.0f);
                map (v + "distortion_amount", Kind::Explicit, p + "_warp_amt", warpDest, 1.0f,
                     [] (float r) { return juce::jlimit (0.0f, 1.0f, std::abs (r - 0.5f) * 2.0f); });
                break;
            case 5:
                warpTo (17, [] (float a) { return std::abs (a - 0.5f) * 2.0f; });
                note ("Squeeze warp is approximated (ilanaSynth squeezes symmetrically).");
                break;
            case 6: warpTo (4, [] (float a) { return a / 0.95f; }); break;
            case 7: case 8: case 10: case 11:
            {
                // FM / RM from another oscillator: ilanaSynth's FM matrix.
                // Vital's oscillator A is the next one round, B the one after (producers_module).
                const auto other = (type == 7 || type == 10) ? (o + 1) % 3 : (o + 2) % 3;
                set (p + "_warp", 0.0f);
                if (type == 7 || type == 8)
                {
                    fmRoutes.push_back ({ o, other });
                }
                else
                {
                    // ilanaSynth's RING MOD fades OSC 1 (and what is mixed
                    // before it) into it times OSC 2, as Vital's RM fades into
                    // the carrier times the other oscillator.
                    if ((o == 0 && other == 1) || (o == 1 && other == 0))
                        fmRoutes.push_back ({ o, other, true });
                    note ("Ring modulation from another oscillator is approximated by RING MOD (OSC 1 x OSC 2).");
                }
                break;
            }
            case 9: case 12:
                set (p + "_warp", 0.0f);
                note ("FM / RM from the sample oscillator has no match: left off.");
                break;
            default: break;
        }
    }

    // Vital's FM moves the phase by 6 a^2 cycles x the modulator's raw output
    // (before its level: a silent modulator still bends). ilanaSynth's FM
    // follows the modulator after its level and, measured with sines, bends
    // half a cycle per unit of FM (so 12 a^2), up to the knob's end at 1.
    static float fmScale() { return cal ("fmScale", 12.0f); }
    struct FmRoute { int target, source; bool ring = false; };
    std::vector<FmRoute> fmRoutes;

    void fmLevels()
    {
        for (const auto& route : fmRoutes)
        {
            const juce::String v = "osc_" + juce::String (route.target + 1) + "_";
            const juce::String sv = "osc_" + juce::String (route.source + 1) + "_";
            if (! on (sv + "on"))
            {
                note ("Oscillator " + juce::String (route.target + 1) + "'s FM comes from an oscillator that is off: no FM.");
                continue;
            }
            auto level = raw (sv + "level");
            level *= level;
            if (level < 0.05f)
            {
                // A modulator only: full level here, kept out of the mix.
                const juce::String sp = oscPrefix[route.source];
                map (sv + "level", Kind::Explicit, sp + "_level", 0, 1.0f, [] (float) { return 1.0f; });
                set (sp + "_out", 0.0f);
                level = 1.0f;
            }
            if (route.ring)
            {
                map (v + "distortion_amount", Kind::Explicit, "ring_mod", explicitDest ("Ring Mod"), 1.0f,
                     [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                continue;
            }
            const auto cell = fmCell (route.source, route.target);
            const auto amount = raw (v + "distortion_amount");
            if (amount * amount * fmScale() / level > 1.0f)
                note ("Oscillator " + juce::String (route.target + 1) + "'s FM is deeper than ilanaSynth's FM reaches: held at its deepest.");
            map (v + "distortion_amount", Kind::Explicit, cell.first, explicitDest (cell.second), 1.0f,
                 [level] (float r) { return juce::jlimit (0.0f, 1.0f, r * r * fmScale() / level); });
        }
    }

    // FM matrix cell (parameter, destination name) from source to target osc.
    static std::pair<juce::String, const char*> fmCell (int from, int to)
    {
        if (from == 1 && to == 0) return { "fm_amount", "FM Amount" };
        if (from == 2 && to == 0) return { "fm_3to1", "FM Osc3 > Osc1" };
        if (from == 0 && to == 1) return { "fm_1to2", "FM Osc1 > Osc2" };
        if (from == 2 && to == 1) return { "fm_3to2", "FM Osc3 > Osc2" };
        if (from == 0 && to == 2) return { "fm_1to3", "FM Osc1 > Osc3" };
        return { "fm_2to3", "FM Osc2 > Osc3" };
    }

    void spectral (int o, const juce::String& v, const juce::String& p)
    {
        juce::ignoreUnused (o);
        const auto type = idx (v + "spectral_morph_type");
        // Vital: None, Vocode, Formant Scale, Harmonic Stretch, Inharmonic
        // Stretch, Smear, Random Amplitudes, Low Pass, High Pass, Phase
        // Disperse, Shepard Tone, Spectral Time Skew.
        static const int modeMap[] = { 0, 4, 4, 1, 2, 5, 10, 7, 8, 9, 0, 11 };
        const auto mode = modeMap[juce::jlimit (0, 11, type)];
        set (p + "_spectral", (float) mode);
        if (type == 1)
            note ("Spectral VOCODE became Formant.");
        if (type == 10)
            note ("Spectral SHEPARD TONE has no match: left off.");
        if (mode != 0)
            map (v + "spectral_morph_amount", Kind::Param, p + "_spectral_amt", 0, 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
    }

    // ---- Filters ---------------------------------------------------------------
    // Vital models: Analog, Dirty, Ladder, Digital, Diode, Formant, Comb, Phaser.
    // Returns the ilanaSynth type; morph-able ones take BLEND as MORPH.
    int filterType (const juce::String& f, bool& usesBlend, bool& slope24)
    {
        const auto model = idx (f + "model");
        const auto style = idx (f + "style");
        const auto blend = raw (f + "blend");
        usesBlend = false;
        slope24 = style == 1;
        switch (model)
        {
            case 0: case 1: case 3:
                if (style == 2 || style == 3)
                {
                    if (style == 3) note ("Filter NOTCH SPREAD became a plain notch.");
                    return 3;
                }
                if (style == 4) note ("Filter B/P/N style became the low/band/high morph.");
                usesBlend = true;
                if (model == 1) note ("DIRTY filter: the Morph filter with drive.");
                return 11; // Morph: LP -> BP -> HP like Vital's BLEND
            case 2:
                if (std::abs (blend - std::round (blend)) > 0.2f) note ("Ladder BLEND between modes became the nearest mode.");
                return blend < 0.5f ? 4 : (blend < 1.5f ? 12 : 5);
            case 4: return 6;
            case 5:
                note ("FORMANT filter became Vowel Morph (X as morph).");
                return 27;
            case 6:
            {
                // Low High Comb, Flange+, Flange-, Band Spread Comb, Flange+, Flange-
                if (style >= 3) note ("Comb BAND SPREAD styles became a plain comb.");
                return (style == 2 || style == 5) ? 9 : 8;
            }
            case 7: return 19;
            default: return 0;
        }
    }

    void filters()
    {
        const bool f1On = on ("filter_1_on"), f2On = on ("filter_2_on");
        const bool serialBackward = f1On && f2On && on ("filter_1_filter_input"); // F2 -> F1
        const bool serialForward = ! serialBackward && f1On && f2On && on ("filter_2_filter_input"); // F1 -> F2
        // Slot order in ilanaSynth: serial runs F1 then F2; backward swaps.
        const int vitalForSlot[2] = { serialBackward ? 2 : 1, serialBackward ? 1 : 2 };
        set ("filters_parallel", (serialForward || serialBackward) ? 0.0f : 1.0f);

        for (int slot = 0; slot < 2; ++slot)
        {
            const auto vf = vitalForSlot[slot];
            const juce::String f = "filter_" + juce::String (vf) + "_";
            const juce::String p = slot == 0 ? "f1" : "f2";
            const bool isOn = on (f + "on");
            if (slot == 1)
                set ("f2_on", isOn ? 1.0f : 0.0f);
            if (! isOn)
                continue;
            bool usesBlend = false, slope24 = false;
            set (p + "_type", (float) filterType (f, usesBlend, slope24));
            set (p + "_slope", slope24 ? 1.0f : 0.0f);
            map (f + "cutoff", Kind::ExplicitOctaves, p + "_cutoff", explicitDest (slot == 0 ? "Filter1 Cutoff" : "Filter2 Cutoff"), Mod::Range::cutoffOctaves,
                 [] (float r) { return juce::jlimit (20.0f, 20000.0f, midiToHz (r) * std::exp2 (cal ("cutoffOct", 0.0f))); });
            map (f + "resonance", Kind::Explicit, p + "_reso", explicitDest (slot == 0 ? "Filter1 Reso" : "Filter2 Reso"), 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r * resoScale ()); });
            const auto dirty = idx (f + "model") == 1;
            map (f + "drive", Kind::Explicit, p + "_drive", explicitDest (slot == 0 ? "Filter1 Drive" : "Filter2 Drive"), 9.0f,
                 [dirty] (float r) { return juce::jlimit (1.0f, 10.0f, juce::Decibels::decibelsToGain (r) * (dirty ? 2.0f : 1.0f)); });
            set (p + "_keytrack", juce::jlimit (-1.0f, 1.0f, raw (f + "keytrack")));
            if (usesBlend)
                map (f + "blend", Kind::Explicit, p + "_morph", explicitDest (slot == 0 ? "Filter1 Morph" : "Filter2 Morph"), 1.0f,
                     [] (float r) { return juce::jlimit (0.0f, 1.0f, r * 0.5f); });
            else if (idx (f + "model") == 5)
                map (f + "formant_x", Kind::Explicit, p + "_morph", explicitDest (slot == 0 ? "Filter1 Morph" : "Filter2 Morph"), 1.0f,
                     [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
            if (raw (f + "mix") < 0.99f)
                note ("Filter " + juce::String (vf) + " MIX " + juce::String (juce::roundToInt (raw (f + "mix") * 100.0f)) + " % has no match: the filter is fully wet (below 50 % it is left out).");
        }

        // Each oscillator's destination: Filter 1, Filter 2, Filter 1+2, Effects, Direct Out.
        const auto routeFor = [&] (int destination)
        {
            const bool to1 = destination == 0 || destination == 2;
            const bool to2 = destination == 1 || destination == 2;
            const bool hit1 = to1 && f1On, hit2 = to2 && f2On;
            const int slot1 = serialBackward ? 2 : 1; // which ilanaSynth slot holds Vital filter 1
            if (destination == 4)
                note ("DIRECT OUT goes through the effects here.");
            if (hit1 && hit2) return 4;                               // Both
            if (hit1) return slot1 == 1 ? 1 : 2;
            if (hit2) return slot1 == 1 ? 2 : 1;
            return 3;                                                 // No filter
        };
        for (int o = 0; o < 3; ++o)
            set (juce::String (oscPrefix[o]) + "_route", (float) routeFor (idx ("osc_" + juce::String (o + 1) + "_destination")));
        sampleRoute = routeFor (idx ("sample_destination"));
    }

    static float resoScale() { return cal ("resoScale", 1.0f); }
    int sampleRoute = 3;

    // ---- Envelopes ----------------------------------------------------------------
    static constexpr const char* envPrefix[6] = { "amp", "fe", "f2e", "me", "e4", "env6" };

    void envelopes()
    {
        for (int e = 0; e < 6; ++e)
        {
            const juce::String v = "env_" + juce::String (e + 1) + "_";
            const juce::String p = envPrefix[e];
            const auto seconds = [&] (const char* stage) { return eng (v + stage); }; // quartic
            auto clampNote = [&] (float s, float max, const char* stage)
            {
                if (s > max) note ("Envelope " + juce::String (e + 1) + " " + stage + " " + juce::String (s, 1) + " s is past " + juce::String (juce::roundToInt (max)) + " s: shortened.");
                return juce::jlimit (0.0f, max, s);
            };
            set (p + "_delay", clampNote (seconds ("delay"), 5.0f, "delay"));
            set (p + "_hold", clampNote (seconds ("hold"), 5.0f, "hold"));
            map (v + "attack", Kind::ExplicitOctaves, p + "_attack", envDest (e, "Attack"), Mod::Range::attackOctaves,
                 [] (float r) { return juce::jlimit (0.001f, 5.0f, r * r * r * r); });
            map (v + "decay", Kind::ExplicitOctaves, p + "_decay", envDest (e, "Decay"), Mod::Range::decayOctaves,
                 [] (float r) { return juce::jlimit (0.005f, 5.0f, r * r * r * r); });
            map (v + "release", Kind::ExplicitOctaves, p + "_release", envDest (e, "Release"), Mod::Range::releaseOctaves,
                 [] (float r) { return juce::jlimit (0.005f, 10.0f, r * r * r * r); });
            map (v + "sustain", Kind::Explicit, p + "_sustain", envDest (e, "Sustain"), 1.0f,
                 [e] (float r) { r = juce::jlimit (0.0f, 1.0f, r); return e == 0 ? r * r : r; });
            clampNote (seconds ("attack"), 5.0f, "attack");
            clampNote (seconds ("decay"), 5.0f, "decay");
            clampNote (seconds ("release"), 10.0f, "release");
            // Stage curves: Vital's power, ilanaSynth's tension (same e^(k q) family).
            set (p + "_curve", 0.0f);
            const auto curveOf = [&] (float power)
            {
                if (std::abs (power) > 5.0f) note ("Envelope curves stronger than ilanaSynth's are held at its strongest.");
                return juce::jlimit (-1.0f, 1.0f, power / 5.0f);
            };
            // Vital's decay and release run 1 - powerScale (q, power), which is
            // ilanaSynth's tension curve read backwards with k = -power: the same
            // CURVE = power / 5 for every stage (attack's power is negated by Vital).
            const auto ap = raw (v + "attack_power"), dp = raw (v + "decay_power"), rp = raw (v + "release_power");
            if (e == 0)
            {
                // Vital squares envelope 1 for the amplitude; ilanaSynth's amp
                // envelope is the gain itself. Sustain becomes its square and
                // each stage the tension curve nearest the squared shape.
                const auto s = juce::jlimit (0.0f, 1.0f, raw (v + "sustain"));
                set (p + "_sustain", s * s);
                set (p + "_acurve", fitSquared ([&] (double q) { return vitalPower (q, -ap); }, 0.0, false));
                set (p + "_dcurve", fitSquared ([&] (double q) { return s + (1.0 - s) * (1.0 - vitalPower (q, dp)); }, s * s, true));
                set (p + "_rcurve", fitSquared ([&] (double q) { return 1.0 - vitalPower (q, rp); }, 0.0, true));
                for (auto power : { ap, dp, rp })
                    if (std::abs (power) > 5.0f) note ("Envelope curves stronger than ilanaSynth's are held at its strongest.");
                continue;
            }
            set (p + "_acurve", curveOf (ap));
            set (p + "_dcurve", curveOf (dp));
            set (p + "_rcurve", curveOf (rp));
        }
        // Vital's amplitude follows velocity only through routes.
        set ("amp_velocity", 0.0f);
        set ("filter_velocity", 0.0f);
        for (auto* p : { "f2e", "me", "e4", "env6" })
            set (juce::String (p) + "_velocity", 0.0f);
    }

    static double vitalPower (double q, double power)
    {
        return std::abs (power) < 0.005 ? q : std::expm1 (power * q) / std::expm1 (power);
    }

    // The CURVE (-1..1) whose tension stage is nearest the square of a Vital
    // stage: falling stages run from 1 down to `floor` (their value at q = 1).
    template <typename Fn>
    static float fitSquared (Fn vital, double floor, bool falling)
    {
        double best = 0.0, bestError = 1.0e30;
        for (int c = -100; c <= 100; ++c)
        {
            const auto curve = c / 100.0;
            const auto k = TensionCurve::rateFor (curve);
            double error = 0.0;
            for (int i = 0; i <= 48; ++i)
            {
                const auto q = i / 48.0;
                const auto v = vital (q);
                const auto target = v * v;
                const auto mine = falling ? floor + (1.0 - floor) * TensionCurve::shape (1.0 - q, k)
                                          : TensionCurve::shape (q, k);
                // Compared in dB-ish terms so the quiet tail counts too.
                const auto d = std::log (target + 1.0e-3) - std::log (mine + 1.0e-3);
                error += d * d;
            }
            if (error < bestError)
                bestError = error, best = curve;
        }
        return (float) best;
    }

    int envDest (int e, const char* stage) const
    {
        static const char* names[] = { "Amp", "Filt Env", "F2 Env", "Mod Env", "Env4" };
        if (e >= 5)
            return 0;
        return explicitDest ((juce::String (names[e]) + " " + stage).toRawUTF8());
    }

    // ---- LFOs -----------------------------------------------------------------------
    // Vital LFO 1-8 -> LFO 1-8; random LFO 1-4 -> LFO 9-12.
    static int lfoSourceIndex (int lfo0) { return (int) Mod::lfoSourceFor (lfo0); }

    void setRate (const juce::String& v, const juce::String& p, int lfo0)
    {
        const auto syncMode = idx (v + "sync");
        const auto tempo = idx (v + "tempo");
        // Tempo names: Freeze, 32/1, 16/1, 8/1, 4/1, 2/1, 1/1, 1/2, 1/4, 1/8, 1/16, 1/32, 1/64
        // ilanaSynth divisions: 1/1, 1/2, 1/4, 1/8, 1/16, 1/32, 1/4T, 1/8T, 1/16T, 1/8D, 1/16D
        const auto rateDest = (int) Mod::lfoRateDestinationFor (lfo0);
        if (syncMode >= 1 && syncMode <= 3)
        {
            static const float cyclesPerWhole[] = { 0.0f, 1.0f / 32, 1.0f / 16, 1.0f / 8, 1.0f / 4, 1.0f / 2, 1, 2, 4, 8, 16, 32, 64 };
            const auto t = juce::jlimit (0, 12, tempo);
            auto mult = cyclesPerWhole[t];
            if (syncMode == 2) mult /= 1.5f;      // dotted
            if (syncMode == 3) mult *= 1.5f;      // triplet
            int div = -1;
            if (syncMode == 1 && t >= 6 && t <= 11) div = t - 6;
            if (syncMode == 3 && t >= 8 && t <= 10) div = 6 + (t - 8);
            if (syncMode == 2 && (t == 9 || t == 10)) div = 9 + (t - 9);
            if (t == 0)
            {
                set (p + "_rate", 0.01f);
                set (p + "_sync", 0.0f);
                note ("LFO set to FREEZE runs at the slowest rate.");
            }
            else if (div >= 0)
            {
                set (p + "_sync", 1.0f);
                set (p + "_div", (float) div);
            }
            else
            {
                // At 120 BPM a whole note lasts 2 s.
                set (p + "_sync", 0.0f);
                set (p + "_rate", juce::jlimit (0.01f, 40.0f, mult / 2.0f));
                note ("An LFO tempo with no matching division runs free at its 120 BPM rate.");
            }
            juce::ignoreUnused (rateDest);
        }
        else
        {
            set (p + "_sync", 0.0f);
            map (v + "frequency", Kind::ExplicitOctaves, p + "_rate", rateDest, Mod::Range::lfoRateOctaves,
                 [] (float r) { return juce::jlimit (0.01f, 40.0f, std::exp2 (r)); });
            if (syncMode == 4)
                note ("Keytracked LFO rate runs at a fixed rate.");
        }
    }

    void lfos (const juce::var& root)
    {
        const auto* shapes = root["settings"]["lfos"].getArray();
        for (int l = 0; l < 8; ++l)
        {
            const juce::String v = "lfo_" + juce::String (l + 1) + "_";
            const juce::String p = "lfo" + juce::String (l + 1);
            if (! lfoUsed[(size_t) l])
                continue;
            Line line;
            const auto parsed = shapes != nullptr && l < shapes->size() && line.parse ((*shapes)[l]);
            const auto syncMode = idx (v + "sync_type");
            if (parsed && (syncMode == 2 || syncMode == 3) && envelopeLfo (l, line, syncMode == 3))
                continue;
            if (parsed)
            {
                out.lfoCurves[l] = line.toCurve();
                set (p + "_shape", 8.0f); // Curve
            }
            setRate (v, p, l);
            // Trigger, Sync, Envelope, Sustain Envelope, Loop Point, Loop Hold
            const auto syncType = idx (v + "sync_type");
            set (p + "_retrig", syncType == 1 ? 0.0f : 1.0f);
            if (syncType >= 2)
                note ("LFO " + juce::String (l + 1) + " plays once or loops a part in Vital (ENVELOPE / LOOP modes); here it repeats.");
            set (p + "_phase", juce::jlimit (0.0f, 1.0f, raw (v + "phase")));
            set (p + "_smooth", juce::jlimit (0.0f, 1.0f, raw (v + "smooth_time") > -7.0f ? (raw (v + "smooth_time") + 10.0f) / 14.0f : 0.0f));
            if (raw (v + "fade_time") > 0.01f || raw (v + "delay_time") > 0.01f)
                note ("LFO " + juce::String (l + 1) + " fade-in / delay has no match.");
            if (std::abs (raw (v + "stereo")) > 0.01f)
                set (p + "_stereo", juce::jlimit (0.0f, 1.0f, std::abs (raw (v + "stereo")) * 2.0f));
        }
        for (int r = 0; r < 4; ++r)
        {
            if (! randomUsed[(size_t) r])
                continue;
            const juce::String v = "random_" + juce::String (r + 1) + "_";
            const auto lfo0 = 8 + r;
            const juce::String p = "lfo" + juce::String (lfo0 + 1);
            // Perlin, Sample & Hold, Sine Interpolate, Lorenz Attractor
            static const int shape[] = { 18, 16, 17, 20 };
            set (p + "_shape", (float) shape[juce::jlimit (0, 3, idx (v + "style"))]);
            setRate (v, p, lfo0);
            set (p + "_retrig", idx (v + "sync_type") == 1 ? 0.0f : 1.0f);
        }
    }

    // An LFO in ENVELOPE or SUSTAIN ENVELOPE mode plays its shape once:
    // ENV 7-14 follow it (ENVELOPE runs from the start phase to the end and
    // holds there; SUSTAIN ENVELOPE holds at the phase while the key is down,
    // then runs on to the end). Its routes are scaled to the shape's span.
    std::array<int, 3> tableFrames { 257, 257, 257 }; // each oscillator's table length
    std::array<bool, 8> lfoAsEnv {};
    std::array<float, 8> lfoEnvSpan { 1, 1, 1, 1, 1, 1, 1, 1 };

    // Seconds per cycle (tempo at 120 BPM, as Vital's renderer plays).
    float lfoSeconds (const juce::String& v) const
    {
        const auto syncMode = idx (v + "sync");
        if (syncMode >= 1 && syncMode <= 3)
        {
            static const float cyclesPerWhole[] = { 0.0f, 1.0f / 32, 1.0f / 16, 1.0f / 8, 1.0f / 4, 1.0f / 2, 1, 2, 4, 8, 16, 32, 64 };
            auto mult = cyclesPerWhole[juce::jlimit (0, 12, idx (v + "tempo"))];
            if (syncMode == 2) mult /= 1.5f;
            if (syncMode == 3) mult *= 1.5f;
            return mult > 0.0f ? 2.0f / mult : 100.0f;
        }
        return 1.0f / std::exp2 (raw (v + "frequency"));
    }

    bool envelopeLfo (int l, const Line& line, bool sustainMode)
    {
        const juce::String v = "lfo_" + juce::String (l + 1) + "_";
        const auto p = "env" + juce::String (7 + l);
        const auto period = lfoSeconds (v);
        const auto phase = juce::jlimit (0.0f, 1.0f, raw (v + "phase"));
        // The part played before the hold: ENVELOPE start phase .. 1,
        // SUSTAIN ENVELOPE 0 .. phase (then phase .. 1 after the key).
        const auto x0 = sustainMode ? 0.0f : phase, x1 = sustainMode ? phase : 1.0f;
        constexpr int n = 256;
        std::vector<double> values;
        double lo = 1.0, hi = 0.0;
        for (int i = 0; i <= n; ++i)
        {
            const auto value = (double) line.valueAt (x0 + (x1 - x0) * (float) i / (float) n);
            values.push_back (value);
        }
        for (int i = 0; i <= n; ++i)
        {
            const auto value = (double) line.valueAt ((float) i / (float) n);
            lo = std::min (lo, value), hi = std::max (hi, value);
        }
        if (hi - lo < 1.0e-3)
            return false;
        for (auto& value : values)
            value = (value - lo) / (hi - lo);

        const auto seconds = std::max (1.0e-4f, (x1 - x0) * period);
        const auto peak = (int) (std::max_element (values.begin(), values.end()) - values.begin());
        int holdEnd = peak;
        while (holdEnd < n && values[(size_t) holdEnd + 1] > 0.98)
            ++holdEnd;
        const auto sustain = values.back();
        const auto at = [&] (int i) { return seconds * (float) i / (float) n; };

        const auto fit = [&] (int from, int to, bool falling, double floor)
        {
            double best = 0.0, bestError = 1.0e30;
            if (to - from < 2)
                return 0.0f;
            for (int c = -100; c <= 100; ++c)
            {
                const auto k = TensionCurve::rateFor (c / 100.0);
                double error = 0.0;
                for (int i = from; i <= to; ++i)
                {
                    const auto q = (double) (i - from) / (double) (to - from);
                    const auto mine = falling ? floor + (1.0 - floor) * TensionCurve::shape (1.0 - q, k) : TensionCurve::shape (q, k);
                    error += (mine - values[(size_t) i]) * (mine - values[(size_t) i]);
                }
                if (error < bestError)
                    bestError = error, best = c / 100.0;
            }
            return (float) best;
        };

        set (p + "_delay", 0.0f);
        set (p + "_attack", juce::jlimit (0.0005f, 5.0f, at (peak)));
        set (p + "_acurve", fit (0, peak, false, 0.0));
        set (p + "_hold", juce::jlimit (0.0f, 5.0f, at (holdEnd) - at (peak)));
        set (p + "_decay", juce::jlimit (0.005f, 5.0f, std::max (at (n) - at (holdEnd), 0.005f)));
        set (p + "_dcurve", fit (holdEnd, n, true, sustain));
        set (p + "_sustain", (float) juce::jlimit (0.0, 1.0, sustain));
        set (p + "_curve", 0.0f);
        set (p + "_velocity", 0.0f);
        set (p + "_keyrate", 0.0f);
        if (sustainMode)
        {
            // After the key: phase .. 1, taken as a release to the end value.
            set (p + "_release", juce::jlimit (0.005f, 10.0f, (1.0f - phase) * period));
            if ((line.valueAt (1.0f) - lo) / (hi - lo) > 0.1f)
                note ("LFO " + juce::String (l + 1) + " (SUSTAIN ENVELOPE) ends above its lowest value; here it falls to it.");
        }
        else
            set (p + "_release", 10.0f); // Vital holds the end value
        if (seconds > 5.0f)
            note ("LFO " + juce::String (l + 1) + " (ENVELOPE) is longer than 5 s: shortened.");
        if (lo > 0.05)
            note ("LFO " + juce::String (l + 1) + " (ENVELOPE) never reaches its bottom; its offset is left out.");
        if (idx (v + "sync") >= 1 && idx (v + "sync") <= 3)
            note ("LFO " + juce::String (l + 1) + " (ENVELOPE) is timed at 120 BPM.");
        lfoAsEnv[(size_t) l] = true;
        lfoEnvSpan[(size_t) l] = (float) (hi - lo);
        return true;
    }

    std::array<bool, 8> lfoUsed {};
    std::array<bool, 4> randomUsed {};

    // ---- Modulation ----------------------------------------------------------------
    // Vital: out = (source - 0.5 bipolar) x amount x (max - min), source 0..1.
    int sourceFor (const juce::String& s) const
    {
        const auto num = [&] (const char* prefix) { return s.fromFirstOccurrenceOf (prefix, false, false).getIntValue(); };
        if (s.startsWith ("lfo_"))
        {
            const auto l = juce::jlimit (0, 7, num ("lfo_") - 1);
            return lfoAsEnv[(size_t) l] ? (int) Mod::Source::Env7 + l : lfoSourceIndex (l);
        }
        if (s.startsWith ("random_")) return lfoSourceIndex (8 + num ("random_") - 1);
        if (s.startsWith ("env_"))
        {
            static const Mod::Source env[] = { Mod::Source::AmpEnv, Mod::Source::FilterEnv, Mod::Source::FilterEnv2,
                                               Mod::Source::ModEnv, Mod::Source::Env4, Mod::Source::Env6 };
            return (int) env[juce::jlimit (0, 5, num ("env_") - 1)];
        }
        if (s.startsWith ("macro_control_")) return (int) Mod::macroSourceFor (num ("macro_control_") - 1);
        if (s == "velocity") return (int) Mod::Source::Velocity;
        if (s == "note") return (int) Mod::Source::KeyTrack;
        if (s == "mod_wheel") return (int) Mod::Source::ModWheel;
        if (s == "aftertouch") return (int) Mod::Source::Aftertouch;
        if (s == "slide" || s == "lift") return (int) Mod::Source::Expression;
        if (s == "random") return (int) Mod::Source::Random;
        return 0;
    }

    void modulations (const juce::var& root)
    {
        const auto* list = root["settings"]["modulations"].getArray();
        if (list == nullptr)
            return;
        // Mark which LFOs are used first.
        for (const auto& m : *list)
        {
            const auto s = m["source"].toString();
            if (s.startsWith ("lfo_")) lfoUsed[(size_t) juce::jlimit (0, 7, s.substring (4).getIntValue() - 1)] = true;
            if (s.startsWith ("random_")) randomUsed[(size_t) juce::jlimit (0, 3, s.substring (7).getIntValue() - 1)] = true;
        }
    }

    // Whether a Vital parameter belongs to an oscillator, filter, sample or
    // effect that is switched off.
    bool moduleOff (const juce::String& d) const
    {
        for (int n = 1; n <= 3; ++n)
            if (d.startsWith ("osc_" + juce::String (n) + "_"))
                return ! on ("osc_" + juce::String (n) + "_on");
        if (d.startsWith ("filter_fx_"))
            return ! on ("filter_fx_on");
        for (int n = 1; n <= 2; ++n)
            if (d.startsWith ("filter_" + juce::String (n) + "_"))
                return ! on ("filter_" + juce::String (n) + "_on");
        if (d.startsWith ("sample_"))
            return ! on ("sample_on");
        for (auto* fx : { "chorus", "compressor", "delay", "distortion", "eq", "flanger", "phaser", "reverb" })
            if (d.startsWith (juce::String (fx) + "_"))
                return ! on (juce::String (fx) + "_on");
        return false;
    }

    void routes (const juce::var& root)
    {
        // Init's own routes (its velocity brightening) go: only Vital's play.
        for (int n = 1; n <= Mod::maxSlots; ++n)
            for (auto* field : { "src", "dst", "amt", "curve", "pol", "aux", "byp", "stereo" })
                set ("mod" + juce::String (n) + "_" + field, 0.0f);
        const auto* list = root["settings"]["modulations"].getArray();
        if (list == nullptr)
            return;
        int slot = 0;
        for (int i = 0; i < list->size(); ++i)
        {
            const auto& m = (*list)[i];
            const auto s = m["source"].toString();
            const auto d = m["destination"].toString();
            if (s.isEmpty() || d.isEmpty())
                continue;
            const juce::String v = "modulation_" + juce::String (i + 1) + "_";
            auto amount = raw (v + "amount");
            if (std::abs (amount) < 1.0e-6f || on (v + "bypass"))
                continue;
            const auto source = sourceFor (s);
            if (source == 0)
            {
                note ("Mod source \"" + s + "\" has no match: route " + s + " > " + d + " left out.");
                continue;
            }
            if (s.startsWith ("lfo_"))
                amount *= lfoEnvSpan[(size_t) juce::jlimit (0, 7, s.substring (4).getIntValue() - 1)];
            if (slot >= Mod::maxSlots)
            {
                note ("More than 64 routes: the rest were left out.");
                break;
            }

            const bool bipolar = on (v + "bipolar");
            float depth = 0.0f;
            int destination = 0;

            if (d.startsWith ("modulation_") && d.endsWith ("_amount"))
            {
                note ("A route that modulates another route's amount (" + s + ") has no match: left out.");
                continue;
            }
            if (d.startsWith ("macro_control_"))
            {
                note ("A route into a macro (" + s + " > " + d + ") has no match: left out.");
                continue;
            }

            const auto it = targets.find (d.toStdString());
            const auto* info = infoFor (d);
            if (it == targets.end() && moduleOff (d))
                continue; // into a module that is off: moves nothing in Vital either
            if (it == targets.end() || info == nullptr)
            {
                note ("Mod destination \"" + d + "\" has no match: route from " + s + " left out.");
                continue;
            }
            const auto& target = it->second;
            const auto base = raw (d);
            const auto delta = amount * (info->max - info->min) * (bipolar ? 0.5f : 1.0f);
            const auto from = target.fromRaw (base);
            const auto to = target.fromRaw (juce::jlimit (info->min - (info->max - info->min), info->max + (info->max - info->min), base + delta));
            switch (target.kind)
            {
                case Kind::Explicit:
                    destination = target.destination;
                    depth = (to - from) / target.span;
                    break;
                case Kind::ExplicitOctaves:
                    destination = target.destination;
                    depth = from > 0.0f && to > 0.0f ? std::log2 (to / from) / target.span : 0.0f;
                    break;
                case Kind::Param:
                    destination = Mod::destinationForParamId (target.id);
                    depth = out.toNormalised ? out.toNormalised (target.id, to) - out.toNormalised (target.id, from) : 0.0f;
                    break;
            }
            if (destination <= 0 || (target.kind == Kind::Param && ! out.toNormalised))
            {
                note ("Mod destination \"" + d + "\" has no match: route from " + s + " left out.");
                continue;
            }
            // A clamped base (a knob at its end) moves nothing: use the
            // raw difference over the knob's span instead.
            if (std::abs (depth) < 1.0e-6f)
                continue;

            const juce::String id = "mod" + juce::String (slot + 1) + "_";
            set (id + "src", (float) source);
            set (id + "dst", (float) destination);
            set (id + "amt", juce::jlimit (-1.0f, 1.0f, depth));
            set (id + "pol", bipolar ? 2.0f : 1.0f); // Bipolar / Unipolar
            if (on (v + "stereo"))
            {
                if (Mod::canBeStereo (destination)) set (id + "stereo", 1.0f);
                else note ("Stereo route into " + d + " is mono here.");
            }

            // Remap curve (line_mapping) and power, folded into one remap.
            Line mapping;
            const auto power = raw (v + "power");
            const auto hasMap = mapping.parse (m["line_mapping"]) && ! isLinear (mapping);
            if (hasMap || std::abs (power) > 0.01f)
            {
                if (! hasMap)
                    mapping.points = { { 0.0f, 1.0f }, { 1.0f, 0.0f } }, mapping.powers = { 0.0f, 0.0f };
                LfoCurve curve;
                curve.points.clear();
                constexpr int n = 48;
                for (int k = 0; k <= n; ++k)
                {
                    const auto x = (float) k / n;
                    // Vital applies the power to the source, then the map.
                    const auto shaped = Line::powerScale (x, -power);
                    curve.points.push_back ({ x, juce::jlimit (-1.0f, 1.0f, 2.0f * mapping.valueAt (juce::jlimit (0.0f, 1.0f, shaped)) - 1.0f), 0.0f });
                }
                curve.sanitise();
                out.remaps[slot] = curve;
            }
            ++slot;
        }
    }

    static bool isLinear (const Line& l)
    {
        return ! l.smooth && l.points.size() == 2 && std::abs (l.powers[0]) < 1.0e-3f
               && l.points[0] == std::make_pair (0.0f, 1.0f) && l.points[1] == std::make_pair (1.0f, 0.0f);
    }

    // ---- Effects ------------------------------------------------------------------
    // Vital order: chorus, compressor, delay, distortion, eq, filter_fx,
    // flanger, phaser, reverb (effect_chain_order, utils::decodeFloatToOrder).
    void effects()
    {
        constexpr int n = 9;
        int order[n];
        {
            int code = (int) raw ("effect_chain_order");
            for (int i = 0; i < n; ++i)
                order[i] = i;
            for (int i = 0; i < n; ++i)
            {
                const int remaining = n - i;
                const int index = remaining - 1;
                const int inversions = code % remaining;
                code /= remaining;
                const int placement = order[index - inversions];
                for (int j = index - inversions; j < index; ++j)
                    order[j] = order[j + 1];
                order[index] = placement;
            }
        }
        static const char* names[] = { "chorus", "compressor", "delay", "distortion", "eq", "filter_fx", "flanger", "phaser", "reverb" };
        int slot = 1;
        for (int i = 0; i < n && slot <= 10; ++i)
        {
            const juce::String e = names[order[i]];
            if (! on (e + "_on"))
                continue;
            const auto type = effect (order[i]);
            if (type > 0)
            {
                set ("fx_slot" + juce::String (slot), (float) type);
                fxTypes.push_back ({ slot, type });
                ++slot;
            }
        }
        for (; slot <= 10; ++slot)
            set ("fx_slot" + juce::String (slot), 0.0f);
    }

    std::vector<std::pair<int, int>> fxTypes;

    int effect (int which)
    {
        switch (which)
        {
            case 0: // chorus
                map ("chorus_dry_wet", Kind::Param, "fx_chorus_mix", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                // Measured against Vital (equal-power mix, four voices): this
                // chorus is quieter by about this much at each MIX.
                levelTrim += 0.6f * interpolate ({ { 0.0f, 0.0f }, { 0.25f, 3.4f }, { 0.5f, 6.5f }, { 1.0f, 3.5f } }, raw ("chorus_dry_wet"));
                map ("chorus_frequency", Kind::Param, "fx_chorus_rate", 0, 1.0f, [] (float r) { return juce::jlimit (0.05f, 8.0f, std::exp2 (r)); });
                set ("fx_chorus_depth", juce::jlimit (0.0f, 1.0f, raw ("chorus_mod_depth")));
                set ("fx_chorus_on", 1.0f);
                if (idx ("chorus_sync") != 0) note ("Tempo-synced chorus runs at a free rate.");
                return 7;
            case 1: // compressor: Vital's is a multiband upward/downward one (OTT style)
            {
                const auto bands = idx ("compressor_enabled_bands");
                if (bands == 3)
                {
                    set ("fx_comp_threshold", juce::jlimit (-60.0f, 0.0f, raw ("compressor_band_upper_threshold")));
                    set ("fx_comp_ratio", juce::jlimit (1.0f, 20.0f, 1.0f / std::max (0.05f, 1.0f - raw ("compressor_band_upper_ratio"))));
                    set ("fx_comp_makeup", juce::jlimit (0.0f, 24.0f, raw ("compressor_band_gain")));
                    map ("compressor_mix", Kind::Param, "fx_comp_mix", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                    return 4;
                }
                set ("fx_ott_amount", ottAmount ());
                map ("compressor_mix", Kind::Param, "fx_ott_mix", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                // (The probe's plain saw came out 8.9 dB over Vital at full mix; across
                // 200 real presets about 3 dB, which is what is taken off.)
                levelTrim -= interpolate ({ { 0.0f, 0.0f }, { 0.5f, 1.7f }, { 1.0f, 3.0f } }, raw ("compressor_mix"));
                note ("Vital's multiband compressor became OTT (its band thresholds and ratios are not copied).");
                return 20;
            }
            case 2: // delay
            {
                set ("fx_delay_on", 1.0f);
                map ("delay_dry_wet", Kind::Explicit, "fx_delay_mix", (int) Mod::Destination::FxDelayMix, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                map ("delay_feedback", Kind::Explicit, "fx_delay_feedback", (int) Mod::Destination::FxDelayFeedback, Mod::Range::delayFeedback, [] (float r) { return juce::jlimit (0.0f, 0.95f, std::abs (r)); });
                const auto style = idx ("delay_style");
                set ("fx_delay_pingpong", style >= 2 ? 1.0f : 0.0f);
                const auto sync = idx ("delay_sync");
                const auto tempo = idx ("delay_tempo");
                // Delay tempo uses the same names list (4..12 = 4/1 .. 1/64).
                static const float beatsPerWhole[] = { 0, 1.0f / 32, 1.0f / 16, 1.0f / 8, 1.0f / 4, 1.0f / 2, 1, 2, 4, 8, 16, 32, 64 };
                float ms;
                if (sync >= 1 && sync <= 3)
                {
                    auto perWhole = beatsPerWhole[juce::jlimit (1, 12, tempo)];
                    if (sync == 2) perWhole /= 1.5f;
                    if (sync == 3) perWhole *= 1.5f;
                    ms = 2000.0f / perWhole;
                    int div = -1;
                    if (sync == 1 && tempo >= 6 && tempo <= 11) div = tempo - 6;
                    if (sync == 3 && tempo >= 8 && tempo <= 10) div = 6 + tempo - 8;
                    if (sync == 2 && (tempo == 9 || tempo == 10)) div = 9 + tempo - 9;
                    if (div >= 0)
                    {
                        set ("fx_delay_sync", 1.0f);
                        set ("fx_delay_div", (float) div);
                    }
                    else
                        set ("fx_delay_sync", 0.0f);
                }
                else
                {
                    set ("fx_delay_sync", 0.0f);
                    ms = 1000.0f / std::exp2 (raw ("delay_frequency"));
                }
                set ("fx_delay_time", juce::jlimit (1.0f, 2000.0f, ms));
                set ("fx_delay_time_r", juce::jlimit (1.0f, 2000.0f, ms));
                // Vital's delay filter: a band around delay_filter_cutoff; darker
                // means more damping.
                set ("fx_delay_damping", juce::jlimit (0.0f, 1.0f, 1.0f - (raw ("delay_filter_cutoff") - 8.0f) / 128.0f));
                return 9;
            }
            case 3: // distortion
            {
                const auto type = idx ("distortion_type");
                if (type == 4 || type == 5)
                {
                    set ("fx_crush_on", 1.0f);
                    const auto drive = raw ("distortion_drive");
                    if (type == 4)
                    {
                        set ("fx_crush_bits", juce::jlimit (1.0f, 16.0f, 16.0f - (drive + 30.0f) / 60.0f * 14.0f));
                        set ("fx_crush_down", 1.0f);
                    }
                    else
                    {
                        set ("fx_crush_bits", 16.0f);
                        set ("fx_crush_down", juce::jlimit (1.0f, 32.0f, std::exp2 ((drive + 30.0f) / 60.0f * 5.0f)));
                    }
                    map ("distortion_mix", Kind::Explicit, "fx_crush_mix", (int) Mod::Destination::FxCrushMix, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                    return 3;
                }
                set ("fx_drive_on", 1.0f);
                map ("distortion_drive", Kind::Explicit, "fx_drive_amount", (int) Mod::Destination::FxDriveAmount, 19.0f, // (FxEngine.cpp: 19 per depth 1)
                     [] (float r) { return juce::jlimit (1.0f, 20.0f, juce::Decibels::decibelsToGain (r)); });
                // Below 0 dB a clipper only turns the wet part down (here the
                // drive stops at 0 dB): the mix carries that gain instead.
                const auto under = type <= 1 ? juce::Decibels::decibelsToGain (juce::jmin (0.0f, raw ("distortion_drive"))) : 1.0f;
                map ("distortion_mix", Kind::Param, "fx_drive_mix", 0, 1.0f, [under] (float r) { return juce::jlimit (0.0f, 1.0f, r * under); });
                set ("fx_drive_type", type == 1 ? 1.0f : 0.0f);
                set ("fx_fold", type == 2 || type == 3 ? 0.5f : 0.0f);
                set ("fx_fold_type", type == 3 ? 1.0f : 0.0f);
                if (idx ("distortion_filter_order") != 0)
                    note ("The distortion's own filter is left out.");
                return 2;
            }
            case 4: // eq
            {
                const auto hz = [] (float r) { return midiToHz (r); };
                set ("fx_eq_low_freq", juce::jlimit (20.0f, 800.0f, hz (raw ("eq_low_cutoff"))));
                map ("eq_low_gain", Kind::Param, "fx_eq_low_gain", 0, 1.0f, [cut = idx ("eq_low_mode") == 1] (float r) { return cut ? -18.0f : juce::jlimit (-18.0f, 18.0f, r); });
                set ("fx_eq_mid_freq", juce::jlimit (100.0f, 12000.0f, hz (raw ("eq_band_cutoff"))));
                map ("eq_band_gain", Kind::Param, "fx_eq_mid_gain", 0, 1.0f, [cut = idx ("eq_band_mode") == 1] (float r) { return cut ? -18.0f : juce::jlimit (-18.0f, 18.0f, r); });
                set ("fx_eq_mid_q", juce::jlimit (0.2f, 8.0f, 0.5f + 6.0f * raw ("eq_band_resonance") * raw ("eq_band_resonance")));
                set ("fx_eq_high_freq", juce::jlimit (1000.0f, 18000.0f, hz (raw ("eq_high_cutoff"))));
                map ("eq_high_gain", Kind::Param, "fx_eq_high_gain", 0, 1.0f, [cut = idx ("eq_high_mode") == 1] (float r) { return cut ? -18.0f : juce::jlimit (-18.0f, 18.0f, r); });
                // Vital's other modes (high pass, notch, low pass): the shelf or
                // bell turned all the way down.
                if (idx ("eq_band_mode") == 1)
                    set ("fx_eq_mid_q", 4.0f);
                if (idx ("eq_low_mode") == 1 || idx ("eq_high_mode") == 1 || idx ("eq_band_mode") == 1)
                    note ("EQ high-pass / low-pass / notch modes became shelves and a bell cut by 18 dB.");
                return 29;
            }
            case 5: // filter fx
            {
                bool usesBlend = false, slope24 = false;
                set ("fx_filter_type", (float) filterType ("filter_fx_", usesBlend, slope24));
                set ("fx_filter_slope", slope24 ? 1.0f : 0.0f);
                map ("filter_fx_cutoff", Kind::Param, "fx_filter_cutoff", 0, 1.0f, [] (float r) { return juce::jlimit (20.0f, 20000.0f, midiToHz (r)); });
                map ("filter_fx_resonance", Kind::Param, "fx_filter_reso", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r * resoScale ()); });
                map ("filter_fx_drive", Kind::Param, "fx_filter_drive", 0, 1.0f, [] (float r) { return juce::jlimit (1.0f, 10.0f, juce::Decibels::decibelsToGain (r)); });
                if (usesBlend)
                    map ("filter_fx_blend", Kind::Param, "fx_filter_morph", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r * 0.5f); });
                if (raw ("filter_fx_mix") < 0.99f)
                    note ("FX filter MIX has no match: the filter is fully wet (below 50 % it is left out).");
                return 42;
            }
            case 6: // flanger
                map ("flanger_dry_wet", Kind::Param, "fx_flanger_mix", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r * 2.0f); });
                levelTrim += interpolate ({ { 0.0f, 0.0f }, { 0.25f, 5.1f }, { 0.5f, 2.2f }, { 1.0f, 2.2f } }, raw ("flanger_dry_wet"));
                map ("flanger_feedback", Kind::Param, "fx_flanger_feedback", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 0.9f, std::abs (r)); });
                map ("flanger_frequency", Kind::Param, "fx_flanger_rate", 0, 1.0f, [] (float r) { return juce::jlimit (0.05f, 8.0f, std::exp2 (r)); });
                map ("flanger_mod_depth", Kind::Param, "fx_flanger_depth", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                return 14;
            case 7: // phaser
                set ("fx_phaser_on", 1.0f);
                levelTrim -= 2.0f; // measured over 200 presets
                map ("phaser_dry_wet", Kind::Param, "fx_phaser_mix", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                map ("phaser_feedback", Kind::Param, "fx_phaser_feedback", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 0.9f, r); });
                set ("fx_phaser_rate", juce::jlimit (0.05f, 8.0f, std::exp2 (raw ("phaser_frequency"))));
                map ("phaser_mod_depth", Kind::Param, "fx_phaser_depth", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r / 48.0f); });
                return 6;
            case 8: // reverb
            {
                set ("fx_reverb_on", 1.0f);
                set ("fx_reverb_type", 1.0f); // Hall
                // Vital mixes equal-power (dry cos, wet sin of MIX x 90 deg).
                // ilanaSynth's Hall plays dry x 2 (1 - mix), wet x 3 mix: KEEP DRY
                // passes the dry at 1 and the wet is set from Vital's sin.
                set ("fx_reverb_keep_dry", 1.0f);
                map ("reverb_dry_wet", Kind::Explicit, "fx_reverb_mix", (int) Mod::Destination::FxReverbMix, 1.0f, [] (float r)
                     { return juce::jlimit (0.0f, 1.0f, std::sin (juce::jlimit (0.0f, 1.0f, r) * juce::MathConstants<float>::halfPi) * cal ("reverbWet", 0.33f)); });
                levelTrim += juce::Decibels::gainToDecibels (std::max (0.5f, std::cos (juce::jlimit (0.0f, 1.0f, raw ("reverb_dry_wet")) * juce::MathConstants<float>::halfPi)));
                // Decay 2^x seconds (1/64 .. 64 s) onto SIZE.
                const auto decay = std::exp2 (raw ("reverb_decay_time"));
                set ("fx_reverb_size", juce::jlimit (0.0f, 1.0f, 0.5f + std::log2 (std::max (1.0e-3f, decay)) / 8.0f));
                set ("fx_reverb_damping", juce::jlimit (0.0f, 1.0f, 1.0f - (raw ("reverb_high_shelf_cutoff") - 30.0f) / 98.0f
                                                                     - raw ("reverb_high_shelf_gain") / 12.0f));
                return 13;
            }
            default: return 0;
        }
    }

    // dB the effects take off (+) or add (-) against Vital's at their MIX,
    // given back through MASTER.
    float levelTrim = 0.0f;

    static float interpolate (std::initializer_list<std::pair<float, float>> table, float x)
    {
        auto previous = *table.begin();
        for (const auto& point : table)
        {
            if (x <= point.first)
                return point.first > previous.first
                           ? previous.second + (point.second - previous.second) * (x - previous.first) / (point.first - previous.first)
                           : point.second;
            previous = point;
        }
        return previous.second;
    }

    static float ottAmount() { return cal ("ottAmount", 0.6f); }

    // ---- Voice and global ----------------------------------------------------------
    void voice()
    {
        // Volume: sqrt(raw) - 80 dB (default -6 dB, as ilanaSynth's MASTER).
        set ("master", juce::jlimit (-60.0f, 12.0f, std::sqrt (std::max (0.0f, raw ("volume"))) - 80.0f + volumeOffset ()));
        set ("output_trim", 0.0f);
        const auto poly = idx ("polyphony");
        const auto legato = on ("legato");
        set ("voice_mode", poly <= 1 ? (legato ? 2.0f : 1.0f) : 0.0f);
        set ("poly_voices", (float) juce::jlimit (1, 32, poly));
        const auto glide = eng ("portamento_time"); // 2^x seconds, -10 = off
        set ("glide", raw ("portamento_time") <= -9.9f ? 0.0f : juce::jlimit (0.0f, 2.0f, glide));
        set ("glide_legato", on ("portamento_force") ? 0.0f : 1.0f);
        set ("bend_range", juce::jlimit (0.0f, 24.0f, raw ("pitch_bend_range")));
        if (std::abs (raw ("voice_tune")) > 0.001f)
            note ("Global VOICE TUNE is folded into each oscillator's fine tune.");
        const auto velocityTrack = raw ("velocity_track");
        if (std::abs (velocityTrack) > 0.001f)
            set ("amp_velocity", juce::jlimit (0.0f, 1.0f, std::abs (velocityTrack)));
        for (int m = 0; m < 4; ++m)
            map ("macro_control_" + juce::String (m + 1), Kind::Param, "macro" + juce::String (m + 1), 0, 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
        // The noise oscillator is off unless the sample plays white noise.
        set ("noise_on", 0.0f);
        set ("noise_level", 0.0f);
        set ("subosc_on", 0.0f);
        set ("unison_random", 1.0f);
        if (on ("mpe_enabled"))
            note ("MPE was on in Vital: turn ilanaSynth's MPE on if you play it that way.");
    }

    static float volumeOffset() { return cal ("volumeOffset", 4.3f); }

    // ---- Sample oscillator ---------------------------------------------------------
    void sample (const juce::var& root)
    {
        if (! on ("sample_on"))
            return;
        const auto& s = root["settings"]["sample"];
        const auto name = s["name"].toString();
        const bool noise = name.containsIgnoreCase ("noise") && name.length() < 24;
        if (noise && on ("sample_loop") && ! on ("sample_keytrack"))
        {
            // Vital's stock noise: ilanaSynth's noise oscillator.
            set ("noise_on", 1.0f);
            map ("sample_level", Kind::Explicit, "noise_level", explicitDest ("Noise Level"), 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r * r * noiseScale ()); });
            set ("noise_type", name.containsIgnoreCase ("pink") ? 1.0f : name.containsIgnoreCase ("brown") ? 2.0f : 0.0f);
            set ("subosc_route", (float) sampleRoute);
            return;
        }

        const auto length = (int) s.getProperty ("length", 0);
        const auto rate = (int) s.getProperty ("sample_rate", 44100);
        auto decode = [length] (const juce::String& base64, std::vector<float>& to)
        {
            juce::MemoryOutputStream decoded;
            if (! juce::Base64::convertFromBase64 (decoded, base64))
                return false;
            const auto count = std::min (length, (int) (decoded.getDataSize() / 2));
            to.resize ((size_t) count);
            const auto* pcm = static_cast<const std::int16_t*> (decoded.getData());
            for (int i = 0; i < count; ++i)
                to[(size_t) i] = (float) pcm[i] / 32767.0f;
            return count > 0;
        };
        std::vector<float> left, right;
        if (length <= 0 || ! decode (s["samples"].toString(), left))
        {
            note ("The sample oscillator's audio is not in the preset: left off.");
            return;
        }
        const auto stereo = s.hasProperty ("samples_stereo") && decode (s["samples_stereo"].toString(), right);
        auto buffer = std::make_shared<juce::AudioBuffer<float>> (stereo ? 2 : 1, (int) left.size());
        buffer->copyFrom (0, 0, left.data(), (int) left.size());
        if (stereo)
            buffer->copyFrom (1, 0, right.data(), std::min ((int) right.size(), buffer->getNumSamples()));

        // OSC 4 plays it.
        out.sample = buffer;
        out.sampleOsc = 3;
        out.sampleName = name.isEmpty() ? "Vital sample" : name;
        out.sampleRate = rate;
        set ("osc4_on", 1.0f);
        set ("osc4_mode", 2.0f);
        map ("sample_level", Kind::Explicit, "osc4_level", explicitDest ("Osc4 Level"), 1.0f,
             [] (float r) { return juce::jlimit (0.0f, 1.0f, r * r); });
        set ("osc4_pan", juce::jlimit (-1.0f, 1.0f, raw ("sample_pan")));
        set ("osc4_semi", juce::jlimit (-24.0f, 24.0f, std::round (raw ("sample_transpose"))));
        set ("osc4_fine", juce::jlimit (-100.0f, 100.0f, raw ("sample_tune") * 100.0f));
        set ("osc4_sample_loop", on ("sample_loop") ? 1.0f : 0.0f);
        set ("osc4_sample_pingpong", on ("sample_bounce") ? 1.0f : 0.0f);
        set ("osc4_sample_tuned", on ("sample_keytrack") ? 1.0f : 0.0f);
        set ("osc4_route", (float) sampleRoute);
        if (on ("sample_random_phase"))
            set ("osc4_sample_start_rand", 1.0f);
    }

    static float noiseScale() { return cal ("noiseScale", 1.0f); }

    void apply (const juce::var& root)
    {
        modulations (root); // marks used LFOs
        voice();
        oscillators();
        fmLevels();
        filters();
        envelopes();
        lfos (root);
        effects();
        set ("master", juce::jlimit (-60.0f, 12.0f, std::sqrt (std::max (0.0f, raw ("volume"))) - 80.0f + volumeOffset() + levelTrim));
        sample (root);

        // Base values of every mapped knob.
        for (const auto& [name, target] : targets)
            if (target.id.isNotEmpty())
                set (target.id, target.fromRaw (raw (name)));

        routes (root);
    }
};
} // namespace

bool convert (const juce::var& root, Conversion& out)
{
    if (! root.isObject() || ! root["settings"].isObject())
    {
        out.notes.add ("Not a Vital preset (no settings).");
        return false;
    }
    const auto& settings = root["settings"];
    out.name = root["preset_name"].toString();
    out.author = root["author"].toString();
    out.comment = root["comments"].toString();
    out.category = root["preset_style"].toString();
    for (int m = 1; m <= 4; ++m)
        out.macroNames.push_back (root.getProperty (juce::Identifier ("macro" + juce::String (m)), {}).toString());

    Converter converter (settings, out);

    // Wavetables first (their frame counts place WAVE FRAME): one per Vital
    // oscillator that plays.
    std::vector<RenderedTable> renderedTables (3);
    if (const auto* tables = settings["wavetables"].getArray())
        for (int o = 0; o < 3 && o < tables->size(); ++o)
            if (converter.on ("osc_" + juce::String (o + 1) + "_on"))
            {
                renderedTables[(size_t) o] = renderWavetable ((*tables)[o]);
                if (renderedTables[(size_t) o].numFrames > 0)
                    converter.tableFrames[(size_t) o] = renderedTables[(size_t) o].numFrames;
            }
    converter.apply (root);

    if (const auto* tables = settings["wavetables"].getArray())
        for (int o = 0; o < 3 && o < tables->size(); ++o)
        {
            if (! converter.on ("osc_" + juce::String (o + 1) + "_on"))
                continue;
            auto& rendered = renderedTables[(size_t) o];
            if (rendered.numFrames <= 0)
            {
                out.notes.add ("Oscillator " + juce::String (o + 1) + "'s wavetable could not be built: it plays the Init saw.");
                continue;
            }
            Conversion::Table table;
            table.osc = o;
            table.name = rendered.name.isNotEmpty() ? rendered.name : "Vital " + juce::String (o + 1);
            for (int f = 0; f < rendered.numFrames; ++f)
                table.frames.emplace_back (rendered.samples.begin() + f * 2048, rendered.samples.begin() + (f + 1) * 2048);
            for (const auto& n : rendered.notes)
                out.notes.addIfNotAlreadyThere ("Oscillator " + juce::String (o + 1) + ": " + n);
            out.tables.push_back (std::move (table));
        }
    return true;
}

bool convertFile (const juce::File& file, Conversion& out)
{
    // Presets with embedded audio run to tens of MB at most.
    if (! file.existsAsFile() || file.getSize() > 200 * 1024 * 1024)
    {
        out.notes.add ("Could not read " + file.getFileName() + ".");
        return false;
    }
    juce::var root;
    const auto result = juce::JSON::parse (file.loadFileAsString(), root);
    if (result.failed())
    {
        out.notes.add (file.getFileName() + " is not a Vital preset (" + result.getErrorMessage() + ").");
        return false;
    }
    const auto ok = convert (root, out);
    if (out.name.isEmpty())
        out.name = file.getFileNameWithoutExtension();
    return ok;
}
} // namespace vitalimport
