#include "SerumImport.h"

#include "SerumParams.h"
#include "../dsp/Modulation.h"
#include "../dsp/TableFactory.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>
#include <functional>
#include <set>
#include <unordered_map>

// See SerumImport.h. Serum modules and what they become here:
//   Oscillator0-2 (A, B, C)  -> OSC 1, OSC 2, OSC 3 (wavetable or sample)
//   Oscillator3 (noise)      -> the noise generator
//   Oscillator4 (sub)        -> the sub (an octave or two down), else OSC 4
//   VoiceFilter0-1           -> FILTER 1-2; RoutingSlot0-6 -> each one's route
//   Env0-3                   -> AMP, FILT, FILT 2 and MOD envelopes
//   LFO0-9                   -> LFO 1-10
//   ModSlot0-63              -> the mod matrix; Macro0-7 -> macros 1-8
//   FXRack0 (main)           -> the FX slots, in order (bus racks: notes)
//   Global0                  -> voice mode, glide, bend, master volume

namespace serumimport
{
namespace
{
float cal (const char* name, float fallback)
{
    static const juce::StringPairArray overrides = []
    {
        juce::StringPairArray pairs;
        for (const auto& item : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("ILANA_SERUM_CAL", {}), ",", ""))
            if (item.contains ("="))
                pairs.set (item.upToFirstOccurrenceOf ("=", false, false).trim(), item.fromFirstOccurrenceOf ("=", false, false).trim());
        return pairs;
    }();
    const auto value = overrides[name];
    return value.isNotEmpty() ? value.getFloatValue() : fallback;
}

const std::unordered_map<std::string, const ParamSpec*>& specTable()
{
    static const auto table = []
    {
        std::unordered_map<std::string, const ParamSpec*> map;
        for (const auto& spec : serumParams)
            map[spec.path] = &spec;
        return map;
    }();
    return table;
}

const ParamSpec* specFor (const juce::String& path)
{
    const auto& table = specTable();
    const auto it = table.find (path.toStdString());
    return it != table.end() ? it->second : nullptr;
}

// A host position (0..1) to the stored value, through the probed points.
float plainAt (const ParamSpec& spec, float position)
{
    const auto x = juce::jlimit (0.0f, 1.0f, position) * (float) (ParamSpec::points - 1);
    const auto i = juce::jlimit (0, ParamSpec::points - 2, (int) x);
    const auto t = x - (float) i;
    return spec.values[i] + (spec.values[i + 1] - spec.values[i]) * t;
}

// The stored value back to a host position (the points rise or fall).
float positionOf (const ParamSpec& spec, float plain)
{
    const auto first = spec.values[0], last = spec.values[ParamSpec::points - 1];
    const bool rising = last >= first;
    if (rising ? plain <= first : plain >= first) return 0.0f;
    if (rising ? plain >= last : plain <= last) return 1.0f;
    for (int i = 0; i + 1 < ParamSpec::points; ++i)
    {
        const auto a = spec.values[i], b = spec.values[i + 1];
        if ((rising && plain >= a && plain <= b) || (! rising && plain <= a && plain >= b))
            return ((float) i + (b != a ? (plain - a) / (b - a) : 0.0f)) / (float) (ParamSpec::points - 1);
    }
    return 0.0f;
}

float hzFromFilterFreq (float x) { return 8.0f * std::pow (22050.0f / 8.0f, juce::jlimit (0.0f, 1.0f, x)); }

struct Converter
{
    const juce::var& data;
    Conversion& out;
    juce::File folder; // Serum's preset folder, for tables and samples

    Converter (const juce::var& d, Conversion& o, juce::File f) : data (d), out (o), folder (std::move (f)) {}

    void set (const juce::String& id, float value) { out.values.push_back ({ id, value }); }
    void note (const juce::String& text) { out.notes.addIfNotAlreadyThere (text); }

    // ---- Reading values --------------------------------------------------------
    // A module by its path ("Oscillator0/WTOsc0").
    juce::var module (const juce::String& path) const
    {
        juce::var m = data;
        for (const auto& part : juce::StringArray::fromTokens (path, "/", ""))
            m = m.getProperty (juce::Identifier (part), {});
        return m;
    }

    bool stored (const juce::String& path, const juce::String& key) const
    {
        const auto params = module (path)["plainParams"];
        return params.isObject() && params.hasProperty (juce::Identifier (key));
    }

    // A number as stored, else Serum's default.
    float num (const juce::String& path, const juce::String& key, float fallback = 0.0f) const
    {
        const auto params = module (path)["plainParams"];
        if (params.isObject() && params.hasProperty (juce::Identifier (key)))
        {
            const auto v = params[juce::Identifier (key)];
            if (v.isDouble() || v.isInt() || v.isInt64() || v.isBool())
                return (float) (double) v;
        }
        if (const auto* spec = specFor (path + "." + key))
            return spec->defString == nullptr ? plainAt (*spec, spec->def) : fallback;
        return fallback;
    }

    juce::String str (const juce::String& path, const juce::String& key, const juce::String& fallback = {}) const
    {
        const auto params = module (path)["plainParams"];
        if (params.isObject() && params.hasProperty (juce::Identifier (key)))
            return params[juce::Identifier (key)].toString();
        if (const auto* spec = specFor (path + "." + key))
            if (spec->defString != nullptr && spec->defString[0] != 0)
                return spec->defString;
        return fallback;
    }

    bool on (const juce::String& path, const juce::String& key, bool fallback = false) const
    {
        return num (path, key, fallback ? 1.0f : 0.0f) > 0.5f;
    }

    // ---- Modulatable mappings (as the Vital import) ------------------------------
    enum class Kind { Param, Explicit, ExplicitOctaves };
    struct Target
    {
        Kind kind = Kind::Param;
        juce::String id;
        int destination = 0;
        float span = 1.0f;
        std::function<float (float)> fromPlain; // Serum's stored value -> ilanaSynth's
    };
    std::unordered_map<std::string, Target> targets; // "Module/path.kParam"

    static int explicitDest (const char* name) { return Mod::getDestinationNames().indexOf (name); }

    void map (const juce::String& path, const juce::String& key, Kind kind, const juce::String& id, int destination, float span,
              std::function<float (float)> fromPlain)
    {
        targets[(path + "." + key).toStdString()] = Target { kind, id, destination, span, std::move (fromPlain) };
        if (id.isNotEmpty())
            set (id, targets[(path + "." + key).toStdString()].fromPlain (num (path, key)));
    }

    static constexpr const char* oscPrefix[3] = { "osc1", "osc2", "sub" };
    static juce::String oscName (int o) { return juce::String::charToString ((juce::juce_wchar) ('A' + o)); }

    // ---- Oscillators ------------------------------------------------------------
    std::array<int, 3> tableFrames { 1, 1, 1 };
    std::array<bool, 3> oscOn {};
    struct FmRoute { int target, source; juce::String path, amountKey; bool ring = false; };   // (each warp its own amount)
    std::vector<FmRoute> fmRoutes;

    void oscillators()
    {
        for (int o = 0; o < 3; ++o)
        {
            const juce::String v = "Oscillator" + juce::String (o);
            const juce::String p = oscPrefix[o];
            const auto isOn = on (v, "kParamEnable", o == 0);
            oscOn[(size_t) o] = isOn;
            set (p + "_on", isOn ? 1.0f : 0.0f);
            if (! isOn)
                continue;

            const auto type = str (v, "kParamType", "kOsc_WT");
            const auto levelDest = explicitDest (o == 0 ? "Osc1 Level" : o == 1 ? "Osc2 Level" : "Osc3 Level");
            map (v, "kParamVolume", Kind::Explicit, p + "_level", levelDest, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r * levelScale()); });
            map (v, "kParamPan", Kind::Explicit, p + "_pan", explicitDest (o == 0 ? "Osc1 Pan" : o == 1 ? "Osc2 Pan" : "Osc3 Pan"), Mod::Range::oscPan,
                 [] (float r) { return juce::jlimit (-1.0f, 1.0f, r / 50.0f); });

            // Pitch: octave, semitones and the coarse knob (fractional
            // semitones) together; fine in cents.
            const auto semisTotal = num (v, "kParamOctave") * 12.0f + num (v, "kParamPitch") + num (v, "kParamCoarsePit") + num ("Global0", "kParamTranspose");
            const auto semis = std::round (semisTotal);
            set (p + "_semi", juce::jlimit (-24.0f, 24.0f, semis));
            if (std::abs (semis) > 24.0f)
                note ("Oscillator " + oscName (o) + " is transposed " + juce::String ((int) semis) + " semitones: held at +-24.");
            set (p + "_fine", juce::jlimit (-100.0f, 100.0f, (semisTotal - semis) * 100.0f + num (v, "kParamFine")));
            const auto pitchDest = explicitDest (o == 0 ? "Osc1 Pitch" : o == 1 ? "Osc2 Pitch" : "Osc3 Pitch");
            map (v, "kParamFine", Kind::Explicit, {}, pitchDest, 48.0f, [] (float r) { return r / 100.0f; });
            map (v, "kParamCoarsePit", Kind::Explicit, {}, pitchDest, 48.0f, [] (float r) { return r; });
            map (v, "kParamPitch", Kind::Explicit, {}, pitchDest, 48.0f, [] (float r) { return r; });
            map (v, "kParamOctave", Kind::Explicit, {}, pitchDest, 48.0f, [] (float r) { return r * 12.0f; });
            if (! on (v, "kParamPitchTrack", true))
                note ("Oscillator " + oscName (o) + " ignores the keyboard in Serum; here it follows the keys.");
            if (std::abs (num (v, "kParamHzOffset")) > 0.5f)
                note ("Oscillator " + oscName (o) + "'s Hz offset has no match.");

            // Unison: voices, detune (0..1 of the unison range, default 2 st),
            // blend, width, stack.
            const auto voices = juce::jlimit (1, 16, (int) std::lround (num (v, "kParamUnison", 1.0f)));
            set (p + "_unison", (float) voices);
            const auto range = num (v, "kParamUnisonRange", 2.0f);
            map (v, "kParamDetune", Kind::Explicit, p + "_detune", explicitDest (o == 0 ? "Osc1 Detune" : o == 1 ? "Osc2 Detune" : "Osc3 Detune"),
                 Mod::Range::detuneCents, [range] (float r) { return juce::jlimit (0.0f, 200.0f, r * range * 100.0f * detuneScale()); });
            map (v, "kParamDetuneWid", Kind::Explicit, p + "_uni_blend", explicitDest (o == 0 ? "Osc1 Unison Blend" : o == 1 ? "Osc2 Unison Blend" : "Osc3 Unison Blend"),
                 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r / 100.0f); });
            map (v, "kParamUnisonStereo", Kind::Explicit, p + "_spread", explicitDest (o == 0 ? "Osc1 Spread" : o == 1 ? "Osc2 Spread" : "Osc3 Spread"),
                 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, std::abs (r) / 100.0f); });
            {
                const auto stack = str (v, "kParamUnisonStack", "kOff");
                float mode = 0.0f; // Classic
                if (stack.startsWith ("kOctaveFifth")) mode = 6.0f; // Power Chord
                else if (stack.startsWith ("kOctave")) mode = stack.endsWith ("1") ? 2.0f : 5.0f; // Octaves / 2x Octaves
                else if (stack.startsWith ("kCenter")) mode = 4.0f; // Center Drop
                else if (stack != "kOff" && stack.isNotEmpty()) note ("Unison stack " + stack.fromFirstOccurrenceOf ("k", false, false) + " became the nearest stack.");
                if (str (v, "kParamDetuneMode", "kDetuneLinear") == "kDetuneSuper") mode = mode == 0.0f ? 1.0f : mode; // Hypersaw
                set (p + "_uni_mode", mode);
            }
            if (std::abs (num (v, "kParamUnisonWarp")) > 1.0f || std::abs (num (v, "kParamUnisonWarp2")) > 1.0f)
                set (p + "_uni_warp", juce::jlimit (0.0f, 1.0f, std::max (std::abs (num (v, "kParamUnisonWarp")), std::abs (num (v, "kParamUnisonWarp2"))) / 100.0f));

            if (type == "kOsc_WT" || type.isEmpty())
                wavetable (o, v, p);
            else if (type == "kOsc_Sample")
                sample (o, v, p);
            else
            {
                const auto kind = type == "kOsc_MultiSample" ? "multisample" : type == "kOsc_Granular" ? "granular" : "spectral";
                note ("Oscillator " + oscName (o) + " is a Serum " + juce::String (kind) + " oscillator: it plays its wavetable instead.");
                wavetable (o, v, p);
            }
        }
    }

    static float levelScale() { return cal ("levelScale", 1.0f); }
    static float detuneScale() { return cal ("detuneScale", 0.5f); }

    // ---- Wavetables ---------------------------------------------------------------
    void wavetable (int o, const juce::String& v, const juce::String& p)
    {
        set (p + "_mode", 0.0f);
        const auto wt = v + "/WTOsc" + juce::String (o);
        const auto m = module (wt);
        // No path: Serum's own default table. Some presets start it with "/".
        auto rel = m["relativePathToWT"].toString().replaceCharacter ('\\', '/').trimCharactersAtStart ("/");
        const auto defaultTable = rel.isEmpty();
        if (defaultTable)
            rel = "S2 Tables/Default Shapes.wav";
        auto frames = loadTable (rel, defaultTable ? 0 : (int) m.getProperty ("numFrames", 0));
        if (frames.empty())
        {
            note ("Oscillator " + oscName (o) + "'s wavetable \"" + rel + "\" was not found in Serum's Tables folder: it plays the Init saw.");
        }
        else
        {
            tableFrames[(size_t) o] = (int) frames.size();
            Conversion::Table table;
            table.osc = o;
            table.name = juce::File::createFileWithoutCheckingPath (rel.replaceCharacter ('\\', '/')).getFileNameWithoutExtension();
            table.frames = std::move (frames);
            out.tables.push_back (std::move (table));
        }

        // WT POS is the frame number, 1..256, held at the table's last frame.
        const auto last = (float) std::max (1, tableFrames[(size_t) o] - 1);
        map (wt, "kParamTablePos", Kind::Explicit, p + "_frame", explicitDest (o == 0 ? "Osc1 Frame" : o == 1 ? "Osc2 Frame" : "Osc3 Frame"), 1.0f,
             [last] (float r) { return juce::jlimit (0.0f, 1.0f, (juce::jmin (r, last + 1.0f) - 1.0f) / last); });
        if (tableFrames[(size_t) o] > 1 && std::abs (num (wt, "kParamUnisonWTPos")) > 1.0f)
            set (p + "_uni_frame", juce::jlimit (0.0f, 1.0f, std::abs (num (wt, "kParamUnisonWTPos")) / 100.0f));

        warp (o, wt, p, "kParamWarpMenu", "kParamWarp", false);
        warp (o, wt, p, "kParamWarpMenu2", "kParamWarp2", true);
        if (num (wt, "kParamRandomPhase", 100.0f) < 99.0f)
            note ("Oscillator " + oscName (o) + "'s start phase is not copied: phases run free.");
    }

    // A Serum table: 2048-sample frames in a WAV under Tables/.
    std::vector<std::vector<float>> loadTable (const juce::String& relative, int numFrames) const
    {
        std::vector<std::vector<float>> frames;
        if (relative.isEmpty() || folder == juce::File())
            return frames;
        auto rel = relative.replaceCharacter ('\\', '/').trimCharactersAtStart ("/");
        auto file = folder.getChildFile ("Tables").getChildFile (rel);
        if (! file.existsAsFile())
            return frames;
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples < 2048)
            return frames;
        const auto length = (int) std::min<juce::int64> (reader->lengthInSamples, 2048 * 256);
        juce::AudioBuffer<float> buffer (1, length);
        reader->read (&buffer, 0, length, 0, true, false);
        auto count = length / 2048;
        if (numFrames >= 2048)
            count = std::min (count, numFrames / 2048);
        for (int f = 0; f < count; ++f)
            frames.emplace_back (buffer.getReadPointer (0) + f * 2048, buffer.getReadPointer (0) + (f + 1) * 2048);
        return frames;
    }

    // Serum's warp menu to ilanaSynth's WARP (or WARP 2, whose list is in
    // another order), the FM matrix, ring mod or the spectral warp.
    void warp (int o, const juce::String& wt, const juce::String& p, const char* menuKey, const char* amountKey, bool second)
    {
        const auto mode = str (wt, menuKey, "kOff");
        if (mode == "kOff" || mode.isEmpty())
            return;
        const auto warpDest = explicitDest (o == 0 ? "Osc1 Warp" : o == 1 ? "Osc2 Warp" : "Osc3 Warp");
        const juce::String id = p + (second ? "_warp2" : "_warp");
        static const juce::StringArray warp1 { "Off", "Sync", "Bend +", "Bend -", "PWM", "Mirror", "Asym", "Quantize", "FM", "Ring",
                                               "PD Saw", "PD Square", "PD Pulse", "PD Res I", "PD Res II", "PD Res III", "Formant", "Squeeze", "FM Noise" };
        static const juce::StringArray warp2 { "Off", "Sync", "Bend +", "Bend -", "PWM", "Mirror", "Asym", "Quantize", "PD Saw", "PD Square", "PD Pulse",
                                               "PD Res I", "PD Res II", "PD Res III", "Formant", "Squeeze", "FM", "Ring", "FM Noise" };
        const auto& names = second ? warp2 : warp1;
        auto to = [&] (const char* name, std::function<float (float)> f)
        {
            set (id, (float) names.indexOf (name));
            if (second)
                set (id + "_amt", juce::jlimit (0.0f, 1.0f, f (num (wt, amountKey))));
            else
                map (wt, amountKey, Kind::Explicit, id + "_amt", warpDest, 1.0f, [f] (float r) { return juce::jlimit (0.0f, 1.0f, f (r)); });
        };
        const auto linear = [] (float a) { return a; };
        // Another oscillator: "OSC" is the next one round, "OSC2" the one after.
        const auto other = [&] (bool secondOther) { return (o + (secondOther ? 2 : 1)) % 3; };

        if (mode == "kSync") to ("Sync", linear);
        else if (mode == "kBendPos" || mode == "kBendPosNeg") to ("Bend +", linear);
        else if (mode == "kBendNeg") to ("Bend -", linear);
        else if (mode == "kPWM") to ("PWM", linear);
        else if (mode == "kMirror" || mode == "kFlip") to ("Mirror", linear);
        else if (mode.startsWith ("kASYM")) to ("Asym", linear);
        else if (mode == "kQuantize") to ("Quantize", linear);
        else if (mode == "kSelfPD") to ("PD Saw", linear);
        else if (mode == "kFM_NOISE" || mode == "kFMX_NOISE" || mode == "kFMP_NOISE") to ("FM Noise", linear);
        else if (mode == "kFM_OSC" || mode == "kFM_OSC2" || mode == "kFMX_OSC" || mode == "kFMX_OSC2" || mode == "kFMP_OSC" || mode == "kFMP_OSC2"
                 || mode == "kPD_OSC" || mode == "kPD_OSC2")
        {
            const auto source = other (mode.endsWith ("2"));
            fmRoutes.push_back ({ o, source, wt, amountKey });
            if (mode.startsWith ("kPD")) note ("Oscillator " + oscName (o) + "'s phase distortion by another oscillator became FM.");
        }
        else if (mode == "kRM_OSC" || mode == "kRM_OSC2" || mode == "kAM_OSC" || mode == "kAM_OSC2")
        {
            const auto source = other (mode.endsWith ("2"));
            if ((o == 0 && source == 1) || (o == 1 && source == 0))
            {
                fmRoutes.push_back ({ o, source, wt, amountKey, true });
                note ("Ring / amplitude modulation between A and B became RING MOD.");
            }
            else
                note ("Ring modulation of oscillator " + oscName (o) + " by " + oscName (source) + " has no match: left out.");
        }
        else if (mode == "kFilterLPF" || mode == "kFilterHPF" || mode == "kEvenOdd")
        {
            // The spectral warp does these: LOW PASS, HIGH PASS, ODD/EVEN.
            const auto spectral = mode == "kFilterLPF" ? 7.0f : mode == "kFilterHPF" ? 8.0f : 3.0f;
            set (p + "_spectral", spectral);
            set (p + "_spectral_amt", juce::jlimit (0.0f, 1.0f, num (wt, amountKey)));
        }
        else
        {
            auto name = mode.fromFirstOccurrenceOf ("k", false, false);
            if (mode.startsWith ("kDist")) name = "distortion " + name.substring (4);
            note ("Oscillator " + oscName (o) + "'s warp " + name + " has no match: left out.");
        }
    }

    static float fmScale() { return cal ("fmScale", 1.0f); }

    void fmLevels()
    {
        for (const auto& route : fmRoutes)
        {
            if (! oscOn[(size_t) route.source])
            {
                note ("Oscillator " + oscName (route.target) + "'s FM comes from an oscillator that is off: no FM.");
                continue;
            }
            if (route.ring)
            {
                map (route.path, route.amountKey, Kind::Explicit, "ring_mod", explicitDest ("Ring Mod"), 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
                continue;
            }
            const auto [id, dest] = fmCell (route.source, route.target);
            map (route.path, route.amountKey, Kind::Explicit, id, explicitDest (dest), 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r * fmScale()); });
        }
    }

    static std::pair<juce::String, const char*> fmCell (int from, int to)
    {
        if (from == 1 && to == 0) return { "fm_amount", "FM Amount" };
        if (from == 2 && to == 0) return { "fm_3to1", "FM Osc3 > Osc1" };
        if (from == 0 && to == 1) return { "fm_1to2", "FM Osc1 > Osc2" };
        if (from == 2 && to == 1) return { "fm_3to2", "FM Osc3 > Osc2" };
        if (from == 0 && to == 2) return { "fm_1to3", "FM Osc1 > Osc3" };
        return { "fm_2to3", "FM Osc2 > Osc3" };
    }

    // ---- Sample oscillator --------------------------------------------------------
    void sample (int o, const juce::String& v, const juce::String& p)
    {
        const auto so = module (v + "/SampleOsc" + juce::String (o));
        auto buffer = std::make_shared<juce::AudioBuffer<float>>();
        double rate = (double) so.getProperty ("sampleRate", 44100);
        juce::String name;
        if (const auto* channels = so["embedded_audio"]["data"].getArray(); channels != nullptr && ! channels->isEmpty())
        {
            const auto n = (*channels)[0].getArray() != nullptr ? (*channels)[0].getArray()->size() : 0;
            buffer->setSize (juce::jlimit (1, 2, channels->size()), n);
            for (int c = 0; c < buffer->getNumChannels(); ++c)
                if (const auto* samples = (*channels)[c].getArray())
                    for (int i = 0; i < n && i < samples->size(); ++i)
                        buffer->setSample (c, i, (float) (double) (*samples)[i]);
            rate = (double) so["embedded_audio"].getProperty ("sampleRate", rate);
            name = "Serum sample";
        }
        else
        {
            const auto rel = so["relativePathToSample"].toString().replaceCharacter ('\\', '/').trimCharactersAtStart ("/");
            const auto file = folder.getChildFile ("Samples").getChildFile (rel);
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            if (rel.isNotEmpty() && file.existsAsFile())
                if (std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file)); reader != nullptr)
                {
                    const auto length = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) reader->sampleRate * 60);
                    buffer->setSize ((int) juce::jlimit (1u, 2u, reader->numChannels), length);
                    reader->read (buffer.get(), 0, length, 0, true, true);
                    rate = reader->sampleRate;
                    name = file.getFileNameWithoutExtension();
                }
        }
        if (buffer->getNumSamples() == 0)
        {
            note ("Oscillator " + oscName (o) + "'s sample was not found: it plays the Init saw.");
            set (p + "_mode", 0.0f);
            return;
        }
        if (out.sample != nullptr)
        {
            note ("Only one sample oscillator is carried over: oscillator " + oscName (o) + " plays the Init saw.");
            set (p + "_mode", 0.0f);
            return;
        }
        out.sample = buffer;
        out.sampleOsc = o;
        out.sampleName = name;
        out.sampleRate = rate;
        set (p + "_mode", 2.0f);
        const auto loop = str (v, "kParamLoopMode", "kOneShot");
        set (p + "_sample_loop", loop != "kOneShot" && loop.isNotEmpty() ? 1.0f : 0.0f);
        set (p + "_sample_pingpong", loop == "kPingPong" ? 1.0f : 0.0f);
        set (p + "_sample_reverse", on (v, "kParamReverse") ? 1.0f : 0.0f);
        set (p + "_sample_start", juce::jlimit (0.0f, 1.0f, num (v, "kParamStart") / 100.0f));
        set (p + "_sample_end", juce::jlimit (0.0f, 1.0f, num (v, "kParamEnd", 100.0f) / 100.0f));
        set (p + "_sample_tuned", on (v, "kParamPitchTrack", true) ? 1.0f : 0.0f);
        set (p + "_sample_root", (float) juce::jlimit (0, 127, (int) so.getProperty ("baseNote", 60)));
        if (stored (v, "kParamLoopStart") || stored (v, "kParamLoopEnd"))
        {
            set (p + "_sample_loop_own", 1.0f);
            set (p + "_sample_loop_start", juce::jlimit (0.0f, 1.0f, num (v, "kParamLoopStart") / 100.0f));
            set (p + "_sample_loop_end", juce::jlimit (0.0f, 1.0f, num (v, "kParamLoopEnd", 100.0f) / 100.0f));
        }
        if (num (v, "kParamRandomStart") > 1.0f)
            set (p + "_sample_start_rand", 1.0f);
    }

    // ---- Noise and sub ------------------------------------------------------------
    void noiseAndSub()
    {
        set ("noise_on", 0.0f);
        set ("noise_level", 0.0f);
        set ("subosc_on", 0.0f);
        const juce::String n = "Oscillator3";
        if (on (n, "kParamEnable"))
        {
            const auto rel = module (n + "/NoiseOsc3")["relativePathToNoiseSample"].toString();
            const auto type = str (n + "/NoiseOsc3", "kParamNoiseType", {});
            set ("noise_on", 1.0f);
            map (n, "kParamVolume", Kind::Explicit, "noise_level", explicitDest ("Noise Level"), 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r * noiseScale()); });
            const auto lower = (type + " " + rel).toLowerCase();
            set ("noise_type", lower.contains ("pink") ? 1.0f : lower.contains ("brown") ? 2.0f : 0.0f);
            if (rel.isNotEmpty() && ! lower.contains ("noise") && ! lower.contains ("white") && ! lower.contains ("pink") && ! lower.contains ("brown"))
                note ("The noise oscillator plays \"" + juce::File::createFileWithoutCheckingPath (rel).getFileNameWithoutExtension()
                      + "\" in Serum; here plain noise.");
        }

        const juce::String s = "Oscillator4";
        if (on (s, "kParamEnable"))
        {
            const auto octave = (int) std::lround (num (s, "kParamOctave"));
            const auto shape = str (s + "/SubOsc4", "kParamShape", "kSine");
            if (octave == -1 || octave == -2)
            {
                // ilanaSynth's sub: one or two octaves down.
                set ("subosc_on", 1.0f);
                map (s, "kParamVolume", Kind::Param, "subosc_level", 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r * subScale()); });
                set ("sub_octave", octave == -1 ? 0.0f : 1.0f);
                set ("sub_shape", shape == "kSquare" || shape == "kPulse" || shape == "kRoundRect" ? 1.0f : shape == "kSaw" ? 2.0f : 0.0f);
                if (shape == "kTriangle" || shape == "kPulse" || shape == "kRoundRect")
                    note ("The sub's " + shape.substring (1) + " shape became the nearest one.");
            }
            else
            {
                // At any other octave, OSC 4 plays the shape from the factory tables.
                const auto names = TableFactory::getFactoryTableNames();
                const auto table = shape == "kTriangle" ? names.indexOf ("Triangle") : shape == "kSine" ? names.indexOf ("Sine") : names.indexOf ("Basic");
                set ("osc4_on", 1.0f);
                set ("osc4_mode", 0.0f);
                set ("osc4_table", (float) juce::jmax (0, table));
                set ("osc4_frame", shape == "kSaw" ? 0.0f : shape == "kSquare" || shape == "kPulse" || shape == "kRoundRect" ? 0.34f : 0.0f);
                map (s, "kParamVolume", Kind::Explicit, "osc4_level", explicitDest ("Osc4 Level"), 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r * subScale()); });
                set ("osc4_semi", (float) juce::jlimit (-24, 24, octave * 12 + (int) std::lround (num (s, "kParamCoarsePit"))));
                set ("osc4_pan", juce::jlimit (-1.0f, 1.0f, num (s, "kParamPan") / 50.0f));
                set ("osc4_unison", 1.0f);
                subOnOsc4 = true;
                if (shape != "kSine" && shape != "kTriangle" && shape != "kSaw")
                    note ("The sub's shape became the nearest Basic frame.");
            }
        }
    }

    bool subOnOsc4 = false;
    static float noiseScale() { return cal ("noiseScale", 0.25f); }

    // ---- Filters ------------------------------------------------------------------
    // Serum's filter names to ilanaSynth's types: { type, 24 dB slope }.
    // 6 dB filters (MgL6, L6, H6 ...) play as 12 dB ones (cutoff moved, below).
    bool sixDb = false;
    // A 12 dB filter meets a 6 dB one at fc around 1 kHz (the middle of what
    // a note's harmonics span) when its cutoff is sqrt (fc x 1 kHz).
    static float sixDbCutoff (float hz, bool six) { return six ? std::sqrt (hz * cal ("sixDbMeet", 1000.0f)) : hz; }
    std::pair<int, bool> filterType (const juce::String& name, bool& usesVar)
    {
        usesVar = false;
        sixDb = name.endsWith ("6") && ! name.endsWith ("36");
        auto slope24 = name.endsWith ("24") || name.endsWith ("18");
        const auto starts = [&] (const char* s) { return name.startsWith (s); };
        if (starts ("MgL") || name == "PZ_SVF" || name == "ZDF_A" || name == "L6" || name == "L12" || name == "L18" || name == "L24")
            return { 0, slope24 };
        if (starts ("LadderAcid")) return { 25, false };
        if (starts ("Ladder")) return { 4, false };
        if (name == "DirtyMg") return { 26, false };
        if (name == "HP12" || starts ("H6") || name == "H12" || name == "H18" || name == "H24") return { 2, slope24 };
        if (name == "B12" || name == "B24" || name == "BP12" || starts ("Exp")) return { 1, slope24 };
        if (name == "N12" || name == "N24" || name == "NN12" || name == "BandReject") return { 3, slope24 };
        if (starts ("Comb") || starts ("DistComb") || name == "Combs" || name == "Comb2") return { name.contains ("N") && ! name.contains ("NN") ? 9 : 8, false };
        if (starts ("Flange")) return { name.contains ("N") ? 9 : 8, false };
        if (starts ("Phase")) return { 19, false };
        if (starts ("Formant")) { usesVar = true; return { 27, false }; }
        if (starts ("Scream")) return { 7, false };
        if (name == "Diffuser" || name == "Allpasses" || name == "Reverb1") return { 38, false };
        if (starts ("LH") || starts ("LB") || starts ("LN") || starts ("BN") || starts ("BPN") || starts ("HB") || starts ("HN")
            || starts ("LPH") || name == "DJMixer")
        {
            // Serum's morphing pairs (low to high, low to band...): MORPH.
            usesVar = true;
            note ("Filter " + name + " (a Serum morphing filter) became the Morph filter.");
            return { 11, false };
        }
        note ("Filter type " + name + " has no match: a low pass plays.");
        return { 0, slope24 };
    }

    std::array<bool, 2> filterOn {};

    void filters()
    {
        for (int f = 0; f < 2; ++f)
            filterOn[(size_t) f] = on ("VoiceFilter" + juce::String (f), "kParamEnable");
        // Filter 1's output into filter 2 is serial; otherwise parallel.
        const auto f1Dest = str ("RoutingSlot5", "kParamRoutingDest", "kRoutingDestMaster");
        const bool serial = filterOn[0] && filterOn[1] && f1Dest == "kRoutingDestFilter";
        set ("filters_parallel", serial ? 0.0f : 1.0f);
        set ("f2_on", filterOn[1] ? 1.0f : 0.0f);

        for (int f = 0; f < 2; ++f)
        {
            const juce::String v = "VoiceFilter" + juce::String (f);
            const juce::String p = f == 0 ? "f1" : "f2";
            if (! filterOn[(size_t) f])
                continue;
            bool usesVar = false;
            const auto [type, slope24] = filterType (str (v, "kParamType", "MgL12"), usesVar);
            set (p + "_type", (float) type);
            set (p + "_slope", slope24 ? 1.0f : 0.0f);
            // Key track: Serum's cutoff follows the note from a lower note than
            // ilanaSynth's (60), so the cutoff here is raised by the difference.
            const auto keyShift = on (v, "kParamKeyTrack") ? std::exp2 ((60.0f - keyTrackPivot()) / 12.0f) : 1.0f;
            const bool six = sixDb;
            map (v, "kParamFreq", Kind::ExplicitOctaves, p + "_cutoff", explicitDest (f == 0 ? "Filter1 Cutoff" : "Filter2 Cutoff"), Mod::Range::cutoffOctaves,
                 [keyShift, six] (float r) { return juce::jlimit (20.0f, 20000.0f, sixDbCutoff (hzFromFilterFreq (r), six) * keyShift); });
            map (v, "kParamReso", Kind::Explicit, p + "_reso", explicitDest (f == 0 ? "Filter1 Reso" : "Filter2 Reso"), 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r / 100.0f * resoScale()); });
            map (v, "kParamDrive", Kind::Explicit, p + "_drive", explicitDest (f == 0 ? "Filter1 Drive" : "Filter2 Drive"), 9.0f,
                 [] (float r) { return juce::jlimit (1.0f, 10.0f, 1.0f + r / 100.0f * driveScale()); });
            if (usesVar)
                map (v, "kParamVar", Kind::Explicit, p + "_morph", explicitDest (f == 0 ? "Filter1 Morph" : "Filter2 Morph"), 1.0f,
                     [] (float r) { return juce::jlimit (0.0f, 1.0f, r / 100.0f); });
            set (p + "_keytrack", on (v, "kParamKeyTrack") ? 1.0f : 0.0f);
            if (num (v, "kParamWet", 100.0f) < 99.0f)
                note ("Filter " + juce::String (f + 1) + " MIX " + juce::String (juce::roundToInt (num (v, "kParamWet", 100.0f))) + " % has no match: the filter is fully wet.");
        }

        // Each source's route: Filter (balance -100 filter 1 .. 100 filter 2),
        // Main (with the effects), Direct (past them) or none.
        static const char* names[] = { "osc1", "osc2", "sub" };
        for (int slot = 0; slot < 5; ++slot)
        {
            const juce::String r = "RoutingSlot" + juce::String (slot);
            auto dest = str (r, "kParamRoutingDest", slot == 0 ? "kRoutingDestFilter" : "kRoutingDestMaster");
            // Sent only to an FX bus (its own output off): the bus effects
            // are left out, so it plays dry through the main effects.
            if (dest == "kRoutingDestNone" && (num (r, "kParamFXBus1Level") > 0.0f || num (r, "kParamFXBus2Level") > 0.0f))
            {
                dest = "kRoutingDestMaster";
                note ("A source heard only through an FX bus plays dry here (the bus effects are left out).");
            }
            float route = 3.0f; // No filter
            if (dest == "kRoutingDestFilter")
            {
                const auto balance = num (r, "kParamFilterBalance", -100.0f);
                const bool to1 = filterOn[0] && balance < 99.0f;
                const bool to2 = filterOn[1] && balance > -99.0f;
                if (serial && to1) route = 1.0f;
                else route = to1 && to2 ? 4.0f : to1 ? 1.0f : to2 ? 2.0f : 3.0f;
                if (to1 && to2 && ! serial)
                    note ("A filter balance between FILTER 1 and 2 became both filters.");
            }
            else if (dest == "kRoutingDestDirect")
                note ("DIRECT OUT goes through the effects here.");
            if (slot < 3)
            {
                if (dest == "kRoutingDestNone" && oscOn[(size_t) slot])
                    set (juce::String (names[slot]) + "_out", 0.0f); // a modulator only
                set (juce::String (names[slot]) + "_route", route);
            }
            else if (slot == 3)
                set ("subosc_route", route); // the noise and the sub share a route here
            else if (subOnOsc4)
                set ("osc4_route", route);
        }
    }

    // From Serum's renders (calibration presets, tools/serum_ab.py): its key
    // track follows from about note 33; its sub plays 8 dB and its noise
    // 12 dB below what the same level gives here.
    static float keyTrackPivot() { return cal ("keyTrackPivot", 33.0f); }
    static float driveTrim() { return cal ("driveTrim", 1.0f); }
    static float subScale() { return cal ("subScale", 0.39f); }
    static float resoScale() { return cal ("resoScale", 0.9f); }
    static float driveScale() { return cal ("driveScale", 4.0f); }

    // ---- Envelopes ----------------------------------------------------------------
    static constexpr const char* envPrefix[4] = { "amp", "fe", "f2e", "me" };

    int envDest (int e, const char* stage) const
    {
        static const char* names[] = { "Amp", "Filt Env", "F2 Env", "Mod Env" };
        return explicitDest ((juce::String (names[e]) + " " + stage).toRawUTF8());
    }

    // Serum's curve knob (0..100, 50 straight) to ilanaSynth's tension.
    static float curveOf (float serum, bool falling)
    {
        const auto c = juce::jlimit (-1.0f, 1.0f, (serum - 50.0f) / 50.0f * curveScale());
        return falling ? -c : c;
    }
    static float curveScale() { return cal ("curveScale", 1.0f); }

    void envelopes()
    {
        for (int e = 0; e < 4; ++e)
        {
            const juce::String v = "Env" + juce::String (e);
            const juce::String p = envPrefix[e];
            auto clampNote = [&] (float s, float max, const char* stage)
            {
                if (s > max) note ("Envelope " + juce::String (e + 1) + " " + stage + " " + juce::String (s, 1) + " s is past " + juce::String (juce::roundToInt (max)) + " s: shortened.");
                return juce::jlimit (0.0f, max, s);
            };
            set (p + "_delay", 0.0f);
            set (p + "_hold", clampNote (num (v, "kParamHold"), 5.0f, "hold"));
            clampNote (num (v, "kParamAttack"), 5.0f, "attack");
            clampNote (num (v, "kParamDecay"), 5.0f, "decay");
            clampNote (num (v, "kParamRelease"), 10.0f, "release");
            map (v, "kParamAttack", Kind::ExplicitOctaves, p + "_attack", envDest (e, "Attack"), Mod::Range::attackOctaves,
                 [] (float r) { return juce::jlimit (0.001f, 5.0f, r); });
            map (v, "kParamDecay", Kind::ExplicitOctaves, p + "_decay", envDest (e, "Decay"), Mod::Range::decayOctaves,
                 [] (float r) { return juce::jlimit (0.005f, 5.0f, r); });
            map (v, "kParamRelease", Kind::ExplicitOctaves, p + "_release", envDest (e, "Release"), Mod::Range::releaseOctaves,
                 [] (float r) { return juce::jlimit (0.005f, 10.0f, r); });
            map (v, "kParamSustain", Kind::Explicit, p + "_sustain", envDest (e, "Sustain"), 1.0f,
                 [] (float r) { return juce::jlimit (0.0f, 1.0f, r); });
            set (p + "_curve", 0.0f);
            set (p + "_acurve", curveOf (num (v, "kParamCurve1", 50.0f), false));
            set (p + "_dcurve", curveOf (num (v, "kParamCurve2", 50.0f), true));
            set (p + "_rcurve", curveOf (num (v, "kParamCurve3", 50.0f), true));
            if (num (v, "kParamStart") > 0.01f || num (v, "kParamEnd") > 0.01f)
                note ("Envelope " + juce::String (e + 1) + "'s START / END levels have no match.");
        }
        // Serum's amplitude follows velocity only through routes.
        for (auto* p : { "amp", "filter", "f2e", "me" })
            set (juce::String (p) + "_velocity", 0.0f);
    }

    // ---- LFOs ---------------------------------------------------------------------
    std::array<bool, 10> lfoUsed {};

    // Serum's LFO points: x 0..1, y 0..1 with 0 at the top; a curve per
    // segment (0.5 straight). No points: Serum's default triangle.
    LfoCurve lfoCurve (const juce::var& curve) const
    {
        LfoCurve result;
        result.points.clear();
        const auto* xs = curve["xVals"].getArray();
        const auto* ys = curve["yVals"].getArray();
        const auto* cs = curve["curveVals"].getArray();
        const int n = (int) curve.getProperty ("numPoints", 0);
        if (xs == nullptr || ys == nullptr || n < 1)
        {
            result.points = { { 0.0f, -1.0f, 0.0f }, { 0.5f, 1.0f, 0.0f }, { 1.0f, -1.0f, 0.0f } };
            return result;
        }
        const auto count = std::min ({ n + 1, xs->size(), ys->size() });
        for (int i = 0; i < count; ++i)
        {
            const auto c = cs != nullptr && i < cs->size() ? (float) (double) (*cs)[i] : 0.5f;
            const auto tension = juce::jlimit (-1.0f, 1.0f, (0.5f - c) * 2.0f * cal ("lfoCurveScale", 2.0f));
            result.points.push_back ({ juce::jlimit (0.0f, 1.0f, (float) (double) (*xs)[i]),
                                       juce::jlimit (-1.0f, 1.0f, 1.0f - 2.0f * (float) (double) (*ys)[i]), tension });
        }
        result.sanitise();
        return result;
    }

    void lfos()
    {
        for (int l = 0; l < 10; ++l)
        {
            if (! lfoUsed[(size_t) l])
                continue;
            const juce::String v = "LFO" + juce::String (l);
            const juce::String p = "lfo" + juce::String (l + 1);
            const auto type = str (v, "kParamType", "Curve");
            if (type == "Lorenz") set (p + "_shape", 20.0f);
            else if (type == "Rossler") set (p + "_shape", 21.0f);
            else if (type == "RandomSH") set (p + "_shape", 16.0f);
            else
            {
                if (type == "Path") note ("LFO " + juce::String (l + 1) + " is an XY path in Serum: its curve plays here.");
                out.lfoCurves[l] = lfoCurve (module (v)["curveData"]);
                set (p + "_shape", 8.0f); // Curve
            }

            // Rate: synced (default) or free.
            const auto rate = num (v, "kParamRate", 50.0f);
            if (on (v, "kParamBeatSync", true))
            {
                const auto beats = syncedBeats (v, rate);
                static const std::pair<float, int> divisions[] = { { 4.0f, 0 }, { 2.0f, 1 }, { 1.0f, 2 }, { 0.5f, 3 }, { 0.25f, 4 }, { 0.125f, 5 },
                                                                   { 2.0f / 3.0f, 6 }, { 1.0f / 3.0f, 7 }, { 1.0f / 6.0f, 8 }, { 0.75f, 9 }, { 0.375f, 10 } };
                int best = -1;
                for (const auto& [b, div] : divisions)
                    if (std::abs (std::log2 (beats / b)) < 0.03f)
                        best = div;
                if (best >= 0)
                {
                    set (p + "_sync", 1.0f);
                    set (p + "_div", (float) best);
                }
                else
                {
                    set (p + "_sync", 0.0f);
                    set (p + "_rate", juce::jlimit (0.01f, 40.0f, 2.0f / beats)); // at 120 BPM
                    note ("LFO " + juce::String (l + 1) + "'s synced rate has no matching division: it runs free at its 120 BPM speed.");
                }
            }
            else
            {
                set (p + "_sync", 0.0f);
                set (p + "_rate", juce::jlimit (0.01f, 40.0f, freeHz (v, rate)));
            }
            const auto mode = str (v, "kParamMode", "Trig");
            set (p + "_retrig", mode == "Free" ? 0.0f : 1.0f);
            if (mode == "Envelope")
                note ("LFO " + juce::String (l + 1) + " runs once in Serum (ENV mode); here it repeats.");
            set (p + "_phase", juce::jlimit (0.0f, 1.0f, num (v, "kParamPhase") / 360.0f));
            set (p + "_smooth", juce::jlimit (0.0f, 1.0f, num (v, "kParamSmooth") / 100.0f));
            if (num (v, "kParamRise") > 0.01f || num (v, "kParamDelay") > 0.01f)
                note ("LFO " + juce::String (l + 1) + " rise / delay has no match.");
        }
    }

    // Beats per cycle of a synced LFO. Serum stores RATE as 100 x knob^4;
    // its display at knob 0, 0.1 .. 1 (read by the probe) is 32 bar, 16 bar,
    // 8 bar, 2 bar, bar, 1/4, 1/8, 1/16, 1/64, 1/128, fast, and the knob is
    // continuous between them (log of the beats, straight in between).
    static float knobOfRate (float rate) { return std::pow (juce::jlimit (0.0f, 1.0f, rate / 100.0f), 0.25f); }
    float syncedBeats (const juce::String& v, float rate) const
    {
        static const float log2Beats[] = { 7.0f, 6.0f, 5.0f, 3.0f, 2.0f, 0.0f, -1.0f, -2.0f, -4.0f, -5.0f, -6.0f };
        const auto x = knobOfRate (rate) * 10.0f;
        const auto i = juce::jlimit (0, 9, (int) x);
        auto beats = std::exp2 (log2Beats[i] + (log2Beats[i + 1] - log2Beats[i]) * (x - (float) i));
        if (on (v, "kParamDotted")) beats *= 1.5f;
        if (on (v, "kParamTriplets")) beats *= 2.0f / 3.0f;
        if (on (v, "kParamRate10x")) beats /= 10.0f;
        return beats;
    }
    // Free rate: the stored RATE is the rate in Hz (Serum's renders: knob
    // 0.5 stores 6.25 and runs at 6.25 Hz, 0.75 stores 31.6 and runs at 31.6 Hz).
    float freeHz (const juce::String& v, float rate) const
    {
        auto hz = rate;
        if (on (v, "kParamRate10x")) hz *= 10.0f;
        return hz;
    }

    // ---- Modulation ---------------------------------------------------------------
    // Serum's source numbers (found by statistics over the factory presets
    // and calibration renders): 2-5 ENV 1-4, 6-15 LFO 1-10, 16 velocity,
    // 17 note, 25-32 macros 1-8, and those below.
    int sourceFor (int s) const
    {
        if (s >= 2 && s <= 5)
        {
            static const Mod::Source env[] = { Mod::Source::AmpEnv, Mod::Source::FilterEnv, Mod::Source::FilterEnv2, Mod::Source::ModEnv };
            return (int) env[s - 2];
        }
        if (s >= 6 && s <= 15) return (int) Mod::lfoSourceFor (s - 6);
        // Serum 2's source numbers, from its renders (a held note with the
        // source turned all the way up on oscillator A's level; tools/RefHost
        // --presets on calibration presets): 1 and 18-20 are silent there
        // (controllers at rest: mod wheel, aftertouch, poly aftertouch,
        // pitch bend), 21-22 give each note its own level (note-on random),
        // 23-24 alternate note to note.
        if (s == 1) return (int) Mod::Source::ModWheel;
        if (s == 16) return (int) Mod::Source::Velocity;
        if (s == 17) return (int) Mod::Source::KeyTrack;
        if (s == 18 || s == 19) return (int) Mod::Source::Aftertouch;
        if (s == 21 || s == 22) return (int) Mod::Source::Random;
        if (s >= 25 && s <= 32) return (int) Mod::macroSourceFor (s - 25);
        return 0;
    }

    void markUsed()
    {
        for (int i = 0; i < 64; ++i)
        {
            const auto slot = module ("ModSlot" + juce::String (i));
            if (const auto* source = slot["source"].getArray(); source != nullptr && ! source->isEmpty())
                for (auto s : { (int) (*source)[0], source->size() > 1 ? (int) (*source)[1] : 0 })
                    if (s >= 6 && s <= 15)
                        lfoUsed[(size_t) (s - 6)] = true;
        }
    }

    void routes()
    {
        for (int n = 1; n <= Mod::maxSlots; ++n)
            for (auto* field : { "src", "dst", "amt", "curve", "pol", "aux", "byp", "stereo" })
                set ("mod" + juce::String (n) + "_" + field, 0.0f);
        int slot = 0;
        for (int i = 0; i < 64; ++i)
        {
            const juce::String v = "ModSlot" + juce::String (i);
            const auto m = module (v);
            const auto* sourceList = m["source"].getArray();
            if (sourceList == nullptr || sourceList->isEmpty())
                continue;
            const auto amount = num (v, "kParamAmount") / 100.0f * num (v, "kParamOut", 100.0f) / 100.0f;
            if (std::abs (amount) < 1.0e-5f || on (v, "kParamBypass"))
                continue;
            const auto serumSource = (int) (*sourceList)[0];
            const auto auxSource = sourceList->size() > 1 ? (int) (*sourceList)[1] : 0;
            const auto source = sourceFor (serumSource);
            const auto destType = m["destModuleTypeString"].toString();
            const auto destKey = m["destModuleParamName"].toString();
            const auto destId = (int) m.getProperty ("destModuleID", 0);
            const auto label = "source " + juce::String (serumSource) + " > " + destType + " " + juce::String (destId + 1) + " " + destKey.fromFirstOccurrenceOf ("kParam", false, false);
            if (source == 0)
            {
                note ("Mod source " + juce::String (serumSource) + " has no match yet: route " + label + " left out.");
                continue;
            }
            if (slot >= Mod::maxSlots)
            {
                note ("More than 64 routes: the rest were left out.");
                break;
            }
            const auto path = destPath (destType, destId);
            const auto it = targets.find ((path + "." + destKey).toStdString());
            const auto* spec = specFor (path + "." + destKey);
            if (it == targets.end() || spec == nullptr || spec->defString != nullptr)
            {
                if (! destOff (destType, destId))
                    note ("Mod destination " + destType + " " + destKey.fromFirstOccurrenceOf ("kParam", false, false) + " has no match: route left out.");
                continue;
            }
            // Serum moves the knob's host position by the amount (bipolar:
            // half each way); the stored values on both ends become ilanaSynth's.
            const bool bipolar = on (v, "kParamBipolar");
            const auto base = num (path, destKey);
            const auto basePos = positionOf (*spec, base);
            const auto from = it->second.fromPlain (base);
            const auto to = it->second.fromPlain (plainAt (*spec, basePos + amount * (bipolar ? 0.5f : 1.0f)));
            const auto& target = it->second;
            float depth = 0.0f;
            int destination = 0;
            switch (target.kind)
            {
                case Kind::Explicit: destination = target.destination; depth = (to - from) / target.span; break;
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
                note ("Mod destination " + destType + " " + destKey.fromFirstOccurrenceOf ("kParam", false, false) + " has no match: route left out.");
                continue;
            }
            if (std::abs (depth) < 1.0e-6f)
                continue;
            const juce::String id = "mod" + juce::String (slot + 1) + "_";
            set (id + "src", (float) source);
            set (id + "dst", (float) destination);
            set (id + "amt", juce::jlimit (-1.0f, 1.0f, depth));
            set (id + "pol", bipolar ? 2.0f : 1.0f);
            if (auxSource != 0)
            {
                if (const auto aux = sourceFor (auxSource); aux != 0)
                    set (id + "aux", (float) aux);
                else
                    note ("Aux source " + juce::String (auxSource) + " has no match: route " + label + " plays without it.");
            }
            if (std::abs (num (v, "kParamCurveIn")) > 1.0f)
                set (id + "curve", juce::jlimit (-1.0f, 1.0f, num (v, "kParamCurveIn") / 100.0f));
            ++slot;
        }
    }

    // The module path of a destination ("WTOsc" 1 -> "Oscillator1/WTOsc1").
    static juce::String destPath (const juce::String& type, int id)
    {
        const auto n = juce::String (id);
        if (type == "WTOsc" || type == "SampleOsc" || type == "MultiSampleOsc" || type == "GranularOsc" || type == "SpectralOsc"
            || type == "NoiseOsc" || type == "SubOsc")
            return "Oscillator" + n + "/" + type + n;
        return type + n;
    }

    bool destOff (const juce::String& type, int id) const
    {
        if (type == "Oscillator" || type.endsWith ("Osc"))
            return id < 3 ? ! oscOn[(size_t) id] : ! on ("Oscillator" + juce::String (id), "kParamEnable");
        if (type == "VoiceFilter")
            return id < 2 && ! filterOn[(size_t) id];
        return false;
    }

    // ---- Effects --------------------------------------------------------------------
    // FXRack0 is the main rack; FXRack1 and 2 are the two buses.
    std::vector<std::pair<int, int>> fxTypes;
    float levelTrim = 0.0f;

    // An effect's own setting (FX settings are not host parameters: their
    // defaults are Serum's usual ones, kept here).
    static float fx (const juce::var& e, const char* key, float fallback)
    {
        const auto params = e["plainParams"];
        if (params.isObject() && params.hasProperty (key))
            return (float) (double) params[key];
        return fallback;
    }
    static juce::String fxs (const juce::var& e, const char* key, const juce::String& fallback)
    {
        const auto params = e["plainParams"];
        if (params.isObject() && params.hasProperty (key))
            return params[key].toString();
        return fallback;
    }

    void effects()
    {
        int slot = 1;
        std::set<int> used;
        const auto* list = module ("FXRack0")["FX"].getArray();
        if (list != nullptr)
            for (const auto& entry : *list)
            {
                if (slot > 10)
                {
                    note ("More than 10 effects: the rest were left out.");
                    break;
                }
                const auto type = effect (entry, used);
                if (type > 0)
                {
                    set ("fx_slot" + juce::String (slot), (float) type);
                    // The FX filter has no mix of its own: the slot's blend is its MIX.
                    if (type == 42)
                    {
                        const auto wet = fx (entry["FXFilter"], "kParamWet", 100.0f);
                        set ("fx_slot" + juce::String (slot) + "_mix", juce::jlimit (0.0f, 1.0f, wet / 100.0f));
                    }
                    fxTypes.push_back ({ slot, type });
                    used.insert (type);
                    ++slot;
                }
            }
        for (; slot <= 10; ++slot)
            set ("fx_slot" + juce::String (slot), 0.0f);
        for (int bus = 1; bus <= 2; ++bus)
            if (const auto* busList = module ("FXRack" + juce::String (bus))["FX"].getArray(); busList != nullptr && ! busList->isEmpty())
                note ("FX bus " + juce::String (bus) + "'s effects (sends) are left out.");
    }

    int effect (const juce::var& entry, const std::set<int>& used)
    {
        const auto type = (int) entry.getProperty ("type", -1);
        auto once = [&] (int t, const char* name)
        {
            if (used.count (t) == 0)
                return true;
            note (juce::String ("A second ") + name + " has no slot of its own here: left out.");
            return false;
        };
        const auto mix = [] (float wet) { return juce::jlimit (0.0f, 1.0f, wet / 100.0f); };
        switch (type)
        {
            case 0: // distortion
            {
                const auto e = entry["FXDistortion"];
                const auto mode = fxs (e, "kParamMode", "kTube");
                if (mode == "kDownsample")
                {
                    if (! once (3, "bit crusher")) return 0;
                    set ("fx_crush_on", 1.0f);
                    set ("fx_crush_bits", 16.0f);
                    set ("fx_crush_down", juce::jlimit (1.0f, 32.0f, std::exp2 (fx (e, "kParamDrive", 25.0f) / 100.0f * 5.0f)));
                    set ("fx_crush_mix", mix (fx (e, "kParamWet", 100.0f)));
                    return 3;
                }
                if (! once (2, "distortion")) return 0;
                // Serum keeps its distortion's level (an init saw through it is
                // about as loud at any drive); this one gets louder, by this much
                // over Serum's renders (dB at drive 0, 25, 50, 100; tube mode, with
                // the other modes' difference at 50 added).
                {
                    const auto drive = juce::jlimit (0.0f, 100.0f, fx (e, "kParamDrive", 25.0f));
                    static const float at[] = { 6.0f, 17.6f, 18.0f, 14.2f, 10.3f };
                    const auto x = drive / 25.0f;
                    const auto i = juce::jlimit (0, 3, (int) x);
                    auto excess = at[i] + (at[i + 1] - at[i]) * (x - (float) i);
                    excess += mode == "kHardClip" ? 1.5f : mode == "kTapeSat" ? -3.5f : mode == "kXShaperAsym" || mode == "kXShaper" ? 4.0f
                              : mode == "kSinFold" || mode == "kLinFold" ? -11.4f : 0.0f;
                    levelTrim -= excess * mix (fx (e, "kParamWet", 100.0f)) * driveTrim();
                }
                set ("fx_drive_on", 1.0f);
                set ("fx_drive_amount", juce::jlimit (1.0f, 20.0f, 1.0f + fx (e, "kParamDrive", 25.0f) / 100.0f * 19.0f));
                set ("fx_drive_mix", mix (fx (e, "kParamWet", 100.0f)));
                set ("fx_drive_type", mode == "kHardClip" || mode == "kDiode1" || mode == "kDiode2" || mode == "kZeroSquare" ? 1.0f : 0.0f);
                const auto fold = mode == "kSinFold" || mode == "kLinFold" || mode == "kSineShaper";
                set ("fx_fold", fold ? 0.5f : 0.0f);
                set ("fx_fold_type", mode == "kLinFold" ? 1.0f : 0.0f);
                if (fx (e, "kParamFreq", 0.0f) > 0.0f)
                    note ("The distortion's own filter is left out.");
                return 2;
            }
            case 1: // flanger
            {
                if (! once (14, "flanger")) return 0;
                const auto e = entry["FXFlanger"];
                set ("fx_flanger_mix", mix (fx (e, "kParamWet", 100.0f)));
                set ("fx_flanger_feedback", juce::jlimit (0.0f, 0.9f, std::abs (fx (e, "kParamFeedback", 50.0f)) / 100.0f));
                set ("fx_flanger_rate", juce::jlimit (0.05f, 8.0f, fx (e, "kParamRate", 0.5f)));
                set ("fx_flanger_depth", juce::jlimit (0.0f, 1.0f, fx (e, "kParamDepth", 50.0f) / 100.0f));
                return 14;
            }
            case 2: // phaser
            {
                if (! once (6, "phaser")) return 0;
                const auto e = entry["FXPhaser"];
                set ("fx_phaser_on", 1.0f);
                set ("fx_phaser_mix", mix (fx (e, "kParamWet", 100.0f)));
                set ("fx_phaser_feedback", juce::jlimit (0.0f, 0.9f, std::abs (fx (e, "kParamFeedback", 50.0f)) / 100.0f));
                set ("fx_phaser_rate", juce::jlimit (0.05f, 8.0f, fx (e, "kParamRate", 0.5f)));
                set ("fx_phaser_depth", juce::jlimit (0.0f, 1.0f, fx (e, "kParamDepth", 50.0f) / 100.0f));
                return 6;
            }
            case 3: // chorus
            {
                if (! once (7, "chorus")) return 0;
                const auto e = entry["FXChorus"];
                set ("fx_chorus_on", 1.0f);
                set ("fx_chorus_mix", mix (fx (e, "kParamWet", 50.0f)));
                set ("fx_chorus_rate", juce::jlimit (0.05f, 8.0f, fx (e, "kParamRate", 0.8f)));
                set ("fx_chorus_depth", juce::jlimit (0.0f, 1.0f, fx (e, "kParamDepth", 30.0f) / 100.0f));
                return 7;
            }
            case 4: // delay
            {
                if (! once (9, "delay")) return 0;
                const auto e = entry["FXDelay"];
                set ("fx_delay_on", 1.0f);
                set ("fx_delay_mix", mix (fx (e, "kParamWet", 25.0f)));
                set ("fx_delay_feedback", juce::jlimit (0.0f, 0.95f, fx (e, "kParamFeedback", 40.0f) / 100.0f));
                set ("fx_delay_pingpong", fxs (e, "kParamMode", "kStereo") == "kPingPong" ? 1.0f : 0.0f);
                set ("fx_delay_sync", 1.0f);
                set ("fx_delay_div", 3.0f); // 1/8, Serum's usual
                if (e["plainParams"].hasProperty ("kParamTimeL") || e["plainParams"].hasProperty ("kParamTimeR"))
                    note ("The delay's own time is not read yet: it plays 1/8.");
                return 9;
            }
            case 5: // compressor (Serum's multiband one is OTT-like)
            {
                const auto e = entry["FXComp"];
                const auto multiband = e["plainParams"].hasProperty ("kParamGain0") || e["plainParams"].hasProperty ("kParamGain2")
                                       || e["plainParams"].hasProperty ("kParamRatioBelow");
                if (multiband)
                {
                    if (! once (20, "multiband compressor")) return 0;
                    set ("fx_ott_amount", juce::jlimit (0.0f, 1.0f, cal ("ottAmount", 0.6f)));
                    set ("fx_ott_mix", mix (fx (e, "kParamWet", 100.0f)));
                    note ("Serum's multiband compressor became OTT (its band settings are not copied).");
                    return 20;
                }
                if (! once (4, "compressor")) return 0;
                set ("fx_comp_threshold", juce::jlimit (-60.0f, 0.0f, fx (e, "kParamThreshold", -18.0f)));
                set ("fx_comp_ratio", juce::jlimit (1.0f, 20.0f, fx (e, "kParamRatio", 4.0f)));
                set ("fx_comp_makeup", juce::jlimit (0.0f, 24.0f, fx (e, "kParamMakeup", 0.0f)));
                set ("fx_comp_mix", mix (fx (e, "kParamWet", 100.0f)));
                return 4;
            }
            case 6: // reverb
            {
                if (! once (13, "reverb")) return 0;
                const auto e = entry["FXReverb"];
                set ("fx_reverb_on", 1.0f);
                set ("fx_reverb_type", 1.0f); // Hall
                set ("fx_reverb_keep_dry", 1.0f);
                set ("fx_reverb_mix", juce::jlimit (0.0f, 1.0f, fx (e, "kParamWet", 30.0f) / 100.0f * cal ("reverbWet", 0.5f)));
                set ("fx_reverb_size", juce::jlimit (0.0f, 1.0f, fx (e, "kParamSize", 50.0f) / 100.0f));
                set ("fx_reverb_damping", juce::jlimit (0.0f, 1.0f, 1.0f - fx (e, "kParamHighCut", 70.0f) / 100.0f));
                const auto kind = fxs (e, "kParamType", "kPlate");
                if (kind != "kHall" && kind != "kPlate")
                    note ("Serum's " + kind.substring (1) + " reverb became the Hall.");
                return 13;
            }
            case 7: // EQ
            {
                if (! once (29, "EQ")) return 0;
                const auto e = entry["FXEQ"];
                set ("fx_eq_low_freq", juce::jlimit (20.0f, 800.0f, fx (e, "kParamFreq1", 200.0f)));
                set ("fx_eq_low_gain", juce::jlimit (-18.0f, 18.0f, fx (e, "kParamGain1", 0.0f)));
                set ("fx_eq_high_freq", juce::jlimit (1000.0f, 18000.0f, fx (e, "kParamFreq2", 4000.0f)));
                set ("fx_eq_high_gain", juce::jlimit (-18.0f, 18.0f, fx (e, "kParamGain2", 0.0f)));
                note ("Serum's EQ bands became a low and a high shelf.");
                return 29;
            }
            case 8: // filter
            {
                if (! once (42, "FX filter")) return 0;
                const auto e = entry["FXFilter"];
                bool usesVar = false;
                // The effect's filter defaults to MgL6 (the one type no preset
                // stores there), the voice filters to MgL12.
                const auto [t, slope24] = filterType (fxs (e, "kParamType", "MgL6"), usesVar);
                set ("fx_filter_type", (float) t);
                set ("fx_filter_slope", slope24 ? 1.0f : 0.0f);
                set ("fx_filter_cutoff", juce::jlimit (20.0f, 20000.0f, sixDbCutoff (hzFromFilterFreq (fx (e, "kParamFreq", 0.5f)), sixDb)));
                set ("fx_filter_reso", juce::jlimit (0.0f, 1.0f, fx (e, "kParamReso", 10.0f) / 100.0f * resoScale()));
                set ("fx_filter_drive", juce::jlimit (1.0f, 10.0f, 1.0f + fx (e, "kParamDrive", 0.0f) / 100.0f * driveScale()));
                if (usesVar)
                    set ("fx_filter_morph", juce::jlimit (0.0f, 1.0f, fx (e, "kParamVar", 0.0f) / 100.0f));
                return 42;
            }
            case 9: // hyper / dimension
            {
                if (! once (15, "dimension")) return 0;
                const auto e = entry["FXHyperD"];
                set ("fx_dim_mix", juce::jlimit (0.0f, 1.0f, std::max (fx (e, "kParamWet", 50.0f), fx (e, "kParamDimEWet", 0.0f)) / 100.0f));
                set ("fx_dim_depth", juce::jlimit (0.0f, 1.0f, fx (e, "kParamDetune", 25.0f) / 100.0f));
                note ("Serum's Hyper / Dimension became DIMENSION.");
                return 15;
            }
            case 10: // bode (frequency shifter)
            {
                if (! once (24, "frequency shifter")) return 0;
                const auto e = entry["FXBode"];
                set ("fx_shifter_shift", juce::jlimit (-2000.0f, 2000.0f, fx (e, "kParamShift", 0.0f)));
                set ("fx_shifter_mix", mix (fx (e, "kParamWet", 100.0f)));
                note ("Serum's frequency shifter: its shift is taken as Hz (approximate).");
                return 24;
            }
            case 11:
                note ("Serum's convolution effect became nothing (no impulse loader here).");
                return 0;
            case 12: // utility
            {
                if (! once (19, "utility")) return 0;
                const auto e = entry["FXUtils"];
                set ("fx_util_gain", juce::jlimit (-24.0f, 24.0f, fx (e, "kParamGain", 0.0f)));
                set ("fx_util_mono", fx (e, "kParamWidth", 100.0f) < 1.0f ? 1.0f : 0.0f);
                return 19;
            }
            default:
                note ("A Serum band splitter in the FX rack: its bands play unsplit.");
                return 0;
        }
    }

    // ---- Voice and global -------------------------------------------------------------
    void voice()
    {
        const juce::String g = "Global0";
        const auto mono = on (g, "kParamMonoToggle");
        set ("voice_mode", mono ? (on (g, "kParamLegato") ? 2.0f : 1.0f) : 0.0f);
        set ("poly_voices", (float) juce::jlimit (1, 32, (int) std::lround (num (g, "kParamPolyCount", 8.0f))));
        set ("glide", juce::jlimit (0.0f, 2.0f, num (g, "kParamPortamentoTime")));
        set ("glide_legato", on (g, "kParamPortaAlways") ? 0.0f : 1.0f);
        set ("bend_range", juce::jlimit (0.0f, 24.0f, std::abs (num (g, "kParamBendRangeUp", 2.0f))));
        for (int m = 0; m < 8; ++m)
        {
            const juce::String v = "Macro" + juce::String (m);
            map (v, "kParamValue", Kind::Param, "macro" + juce::String (m + 1), 0, 1.0f, [] (float r) { return juce::jlimit (0.0f, 1.0f, r / 100.0f); });
            out.macroNames.push_back (module (v)["name"].toString());
        }
        set ("unison_random", 1.0f);
        if (std::abs (num (g, "kParamMasterTuning") - 0.5f) > 0.01f && stored (g, "kParamMasterTuning"))
            note ("Global MASTER TUNING is not copied.");
        if (num ("Global0", "kParamModWheel") > 0.5f)
            note ("Serum saves the mod wheel at " + juce::String (juce::roundToInt (num ("Global0", "kParamModWheel"))) + " %; here it starts at 0.");
        if (on ("Arp0", "kParamEnabled") || on ("ClipPlayer0", "kParamEnabled"))
            note ("Serum's arpeggiator / clip player is not carried over.");
    }

    // Main volume: Serum stores the knob's square (0.25 at its default, the
    // middle) and plays 1.41 x that (+3 dB at the top, -9 dB at the default).
    void master()
    {
        const auto v = juce::jmax (1.0e-4f, num ("Global0", "kParamMasterVolume", 0.25f));
        const auto db = juce::Decibels::gainToDecibels (1.4125f * v);
        set ("master", juce::jlimit (-60.0f, 12.0f, db + volumeOffset() + levelTrim));
        set ("output_trim", 0.0f);
    }
    static float volumeOffset() { return cal ("volumeOffset", 10.0f); }

    void apply()
    {
        markUsed();
        voice();
        oscillators();
        noiseAndSub();
        fmLevels();
        filters();
        envelopes();
        lfos();
        effects();
        master();
        routes();
    }
};
} // namespace

juce::File serumFolder()
{
    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("ILANA_SERUM_DIR", ""); dir.isNotEmpty())
        return juce::File (dir);
    const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Xfer").getChildFile ("Serum 2 Presets");
    return folder.isDirectory() ? folder : juce::File();
}

bool convert (const SerumFile& file, Conversion& out)
{
    const auto& data = file.data;
    if (! data.isObject() || ! data.hasProperty ("Oscillator0"))
    {
        out.notes.add ("Not a Serum 2 preset (no oscillators).");
        return false;
    }
    const auto pick = [&] (const char* key) { const auto v = data[key].toString(); return v.isNotEmpty() ? v : file.metadata[key].toString(); };
    out.name = pick ("presetName");
    out.author = pick ("presetAuthor");
    out.comment = pick ("presetDescription");
    if (const auto* tags = file.metadata["tags"].getArray(); tags != nullptr && ! tags->isEmpty())
        out.category = (*tags)[0].toString();

    const auto folder = serumFolder();
    if (folder == juce::File())
        out.notes.add ("Serum 2's folder (Documents/Xfer/Serum 2 Presets) was not found: wavetables play the Init saw.");
    Converter converter (data, out, folder);
    converter.apply();
    return true;
}

bool convertFile (const juce::File& file, Conversion& out)
{
    SerumFile serum;
    juce::String error;
    if (! file.existsAsFile() || file.getSize() > 512 * 1024 * 1024 || ! readSerumFile (file, serum, error))
    {
        out.notes.add (file.getFileName() + " could not be read: " + (error.isNotEmpty() ? error : juce::String ("missing or too large")) + ".");
        return false;
    }
    const auto ok = convert (serum, out);
    if (out.name.isEmpty())
        out.name = file.getFileNameWithoutExtension();
    return ok;
}
} // namespace serumimport
