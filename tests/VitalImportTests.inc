// The Vital preset import (1.1 roadmap, item V; src/vitalimport): a small
// .vital written here (no Vital files in the repository) converts with the
// mappings calibrated against Vital's own renders (tools/vital_ab.py), and
// loads and plays. Included by TableTest.cpp; ILANA_TEST_ONLY=vital runs only these.

namespace VitalLab
{
// One Wave Source keyframe of 2048 samples, as Vital stores it (base64 floats).
inline juce::var waveSource (std::function<float (double)> wave, const juce::String& name)
{
    std::vector<float> samples (2048);
    for (int i = 0; i < 2048; ++i)
        samples[(size_t) i] = wave ((double) i / 2048.0);
    auto* keyframe = new juce::DynamicObject();
    keyframe->setProperty ("position", 0);
    keyframe->setProperty ("wave_data", juce::Base64::toBase64 (samples.data(), samples.size() * sizeof (float)));
    auto* component = new juce::DynamicObject();
    component->setProperty ("type", "Wave Source");
    component->setProperty ("interpolation", 1);
    component->setProperty ("interpolation_style", 1);
    component->setProperty ("keyframes", juce::Array<juce::var> { juce::var (keyframe) });
    auto* group = new juce::DynamicObject();
    group->setProperty ("components", juce::Array<juce::var> { juce::var (component) });
    auto* table = new juce::DynamicObject();
    table->setProperty ("name", name);
    table->setProperty ("author", "");
    table->setProperty ("version", "1.0.7");
    table->setProperty ("full_normalize", true);
    table->setProperty ("remove_all_dc", true);
    table->setProperty ("groups", juce::Array<juce::var> { juce::var (group) });
    return juce::var (table);
}

struct Route { juce::String source, destination; float amount; bool bipolar = false; };

inline juce::var preset (const std::map<juce::String, float>& values, const std::vector<Route>& routes = {})
{
    auto* settings = new juce::DynamicObject();
    for (const auto& [name, value] : values)
        settings->setProperty (juce::Identifier (name), value);
    const auto saw = waveSource ([] (double x) { return (float) (1.0 - 2.0 * x); }, "Saw");
    settings->setProperty ("wavetables", juce::Array<juce::var> { saw, saw, saw });
    juce::Array<juce::var> lfos; // Vital's default triangle
    for (int l = 0; l < 8; ++l)
        lfos.add (juce::JSON::parse (R"({"name":"Triangle","num_points":3,"points":[0.0,1.0,0.5,0.0,1.0,1.0],"powers":[0.0,0.0,0.0],"smooth":false})"));
    settings->setProperty ("lfos", lfos);
    juce::Array<juce::var> modulations;
    for (int i = 0; i < 64; ++i)
    {
        auto* m = new juce::DynamicObject();
        m->setProperty ("source", i < (int) routes.size() ? routes[(size_t) i].source : juce::String());
        m->setProperty ("destination", i < (int) routes.size() ? routes[(size_t) i].destination : juce::String());
        modulations.add (juce::var (m));
        if (i < (int) routes.size())
        {
            settings->setProperty (juce::Identifier ("modulation_" + juce::String (i + 1) + "_amount"), routes[(size_t) i].amount);
            settings->setProperty (juce::Identifier ("modulation_" + juce::String (i + 1) + "_bipolar"), routes[(size_t) i].bipolar ? 1.0f : 0.0f);
        }
    }
    settings->setProperty ("modulations", modulations);
    auto* root = new juce::DynamicObject();
    root->setProperty ("preset_name", "Vital Test");
    root->setProperty ("author", "Tester");
    root->setProperty ("comments", "made in a test");
    root->setProperty ("preset_style", "Lead");
    root->setProperty ("synth_version", "1.0.7");
    root->setProperty ("settings", juce::var (settings));
    return juce::var (root);
}

inline float valueOf (const vitalimport::Conversion& conversion, const juce::String& id, float fallback = -12345.0f)
{
    auto value = fallback;
    for (const auto& [name, v] : conversion.values) // the last one set wins
        if (name == id)
            value = v;
    return value;
}

inline bool near (float a, float b, float tolerance) { return std::abs (a - b) <= tolerance; }
} // namespace VitalLab

static void runVitalImportTests()
{
    using namespace VitalLab;

    // The basics: name, author, oscillator 1 on, its wavetable built.
    {
        vitalimport::Conversion conversion;
        const auto ok = vitalimport::convert (preset ({ { "osc_1_on", 1.0f } }), conversion);
        check (ok && conversion.name == "Vital Test" && conversion.author == "Tester" && conversion.category == "Lead",
               "vital: a preset converts, with its name, author and style");
        check (valueOf (conversion, "osc1_on") == 1.0f && valueOf (conversion, "osc2_on") == 0.0f,
               "vital: oscillator 1 on, 2 off (Vital's defaults)");
        check (conversion.tables.size() == 1 && conversion.tables[0].osc == 0 && conversion.tables[0].frames.size() == 1
                   && conversion.tables[0].frames[0].size() == 2048,
               "vital: the playing oscillator's wavetable is built (" + juce::String ((int) conversion.tables.size()) + " tables)");
        // Init's own routes (its velocity brightening) are cleared.
        bool cleared = true;
        for (int n = 1; n <= Mod::maxSlots; ++n)
            cleared = cleared && valueOf (conversion, "mod" + juce::String (n) + "_src") == 0.0f;
        check (cleared, "vital: no mod routes but Vital's");
    }

    // Filter: Vital's cutoff is a MIDI note; a route adds semitones (128 per 1.0).
    {
        vitalimport::Conversion conversion;
        vitalimport::convert (preset ({ { "osc_1_on", 1.0f }, { "filter_1_on", 1.0f }, { "filter_1_cutoff", 69.0f } },
                                      { { "env_2", "filter_1_cutoff", 0.25f } }),
                              conversion);
        check (near (valueOf (conversion, "f1_cutoff"), 440.0f, 1.0f), "vital: cutoff 69 is 440 Hz (" + juce::String (valueOf (conversion, "f1_cutoff")) + ")");
        const auto depth = valueOf (conversion, "mod1_amt");
        check (valueOf (conversion, "mod1_src") == (float) Mod::Source::FilterEnv
                   && near (depth * Mod::Range::cutoffOctaves, 32.0f / 12.0f, 0.02f),
               "vital: ENV 2 > cutoff 0.25 is 32 semitones from FILTER ENV (" + juce::String (depth * Mod::Range::cutoffOctaves * 12.0f) + ")");
    }

    // A filter at MIX below half is left out (it passes mostly dry in Vital).
    {
        vitalimport::Conversion conversion;
        vitalimport::convert (preset ({ { "osc_1_on", 1.0f }, { "filter_fx_on", 1.0f }, { "filter_fx_mix", 0.0f }, { "filter_fx_cutoff", 8.0f } }),
                              conversion);
        check (valueOf (conversion, "fx_filter_on", 0.0f) == 0.0f, "vital: an FX filter at MIX 0 stays off");
    }

    // Amp envelope: Vital squares envelope 1 for the gain.
    {
        vitalimport::Conversion conversion;
        vitalimport::convert (preset ({ { "osc_1_on", 1.0f }, { "env_1_sustain", 0.5f } }), conversion);
        check (near (valueOf (conversion, "amp_sustain"), 0.25f, 1.0e-4f), "vital: amp sustain 0.5 plays at 0.25 gain");
    }

    // FM: osc 2's A source is osc 3; a silent modulator plays at full level, unheard.
    {
        vitalimport::Conversion conversion;
        vitalimport::convert (preset ({ { "osc_1_on", 1.0f }, { "osc_2_on", 1.0f }, { "osc_3_on", 1.0f }, { "osc_3_level", 0.0f },
                                        { "osc_2_distortion_type", 7.0f }, { "osc_2_distortion_amount", 0.2f } }),
                              conversion);
        check (valueOf (conversion, "fm_2to3", 0.0f) == 0.0f && near (valueOf (conversion, "fm_3to2", 0.0f), 0.2f * 0.2f * 12.0f, 1.0e-3f),
               "vital: osc 2's FM from oscillator A is OSC 3 > OSC 2");
        check (valueOf (conversion, "sub_level") == 1.0f && valueOf (conversion, "sub_out") == 0.0f,
               "vital: the silent modulator plays at full level, out of the mix");
    }

    // An LFO in ENVELOPE mode becomes an envelope (ENV 7 for LFO 1).
    {
        vitalimport::Conversion conversion;
        vitalimport::convert (preset ({ { "osc_1_on", 1.0f }, { "lfo_1_sync_type", 2.0f }, { "lfo_1_sync", 0.0f }, { "lfo_1_frequency", 0.0f } },
                                      { { "lfo_1", "osc_1_transpose", 0.25f } }),
                              conversion);
        check (valueOf (conversion, "mod1_src") == (float) Mod::Source::Env7, "vital: a one-shot LFO routes from ENV 7");
    }

    // Loads into the synth and plays.
    {
        const auto file = juce::File::createTempFile (".vital");
        file.replaceWithText (juce::JSON::toString (preset ({ { "osc_1_on", 1.0f }, { "filter_1_on", 1.0f }, { "filter_1_cutoff", 80.0f } })));
        IlanaSynthAudioProcessor processor;
        processor.prepareToPlay (48000.0, 512);
        juce::StringArray notes;
        const auto loaded = processor.loadVitalPreset (file, notes);
        juce::AudioBuffer<float> buffer (2, 512);
        double energy = 0.0;
        for (int block = 0; block < 40; ++block)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            if (block == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            processor.processBlock (buffer, midi);
            energy += buffer.getRMSLevel (0, 0, 512);
        }
        check (loaded && processor.getCurrentPresetName() == "Vital Test" && energy > 0.1,
               "vital: the preset loads and plays (energy " + juce::String (energy, 3) + ")");
        file.deleteFile();
    }

    // Routes into the effects and the spectral amount arrive, with their depth.
    {
        const auto file = juce::File::createTempFile (".vital");
        file.replaceWithText (juce::JSON::toString (preset ({ { "osc_1_on", 1.0f }, { "osc_1_spectral_morph_type", 7.0f }, { "osc_1_spectral_morph_amount", 0.25f },
                                                              { "reverb_on", 1.0f }, { "reverb_dry_wet", 0.0f }, { "delay_on", 1.0f }, { "delay_dry_wet", 0.2f },
                                                              { "delay_feedback", 0.0f }, { "chorus_on", 1.0f }, { "chorus_dry_wet", 0.0f },
                                                              { "distortion_on", 1.0f }, { "distortion_drive", 0.0f }, { "flanger_on", 1.0f }, { "flanger_dry_wet", 0.0f } },
                                                            { { "macro_control_1", "osc_1_spectral_morph_amount", 0.5f }, { "macro_control_1", "delay_dry_wet", 0.5f },
                                                              { "macro_control_1", "delay_feedback", 0.25f }, { "macro_control_1", "chorus_dry_wet", 0.4f },
                                                              { "macro_control_1", "reverb_dry_wet", 0.5f }, { "macro_control_1", "distortion_drive", 0.25f },
                                                              { "macro_control_1", "flanger_dry_wet", 0.5f } })));
        IlanaSynthAudioProcessor processor;
        juce::StringArray notes;
        processor.loadVitalPreset (file, notes);
        file.deleteFile();
        const auto depthInto = [&processor] (int destination)
        {
            for (int n = 1; n <= Mod::maxSlots; ++n)
            {
                const auto id = "mod" + juce::String (n) + "_";
                if (destination > 0 && (int) processor.apvts.getRawParameterValue (id + "dst")->load() == destination
                    && processor.apvts.getRawParameterValue (id + "src")->load() > 0.0f)
                    return processor.apvts.getRawParameterValue (id + "amt")->load();
            }
            return 0.0f;
        };
        const auto spectral = depthInto (Mod::destinationForParamId ("osc1_spectral_amt")), chorus = depthInto (Mod::destinationForParamId ("fx_chorus_mix")),
                   flanger = depthInto (Mod::destinationForParamId ("fx_flanger_mix")), delay = depthInto ((int) Mod::Destination::FxDelayMix),
                   feedback = depthInto ((int) Mod::Destination::FxDelayFeedback), reverb = depthInto ((int) Mod::Destination::FxReverbMix),
                   drive = depthInto ((int) Mod::Destination::FxDriveAmount);
        check (std::abs (spectral) > 0.05f, "vital: a macro into the spectral amount arrives (" + juce::String (spectral) + ")");
        check (near (chorus, 0.4f, 0.01f) && flanger > 0.3f, "vital: macros into the chorus and flanger MIX arrive (" + juce::String (chorus) + ", " + juce::String (flanger) + ")");
        check (near (delay, 0.5f, 0.01f) && near (feedback, 0.5f, 0.05f), "vital: macros into the delay's MIX and FEEDBACK arrive (" + juce::String (delay) + ", " + juce::String (feedback) + ")");
        check (reverb > 0.1f && drive > 0.05f, "vital: macros into the reverb MIX and the drive arrive (" + juce::String (reverb) + ", " + juce::String (drive) + ")");
    }

    // VOICE TUNE (all oscillators, in semitones) is in every fine tune.
    {
        vitalimport::Conversion conversion;
        vitalimport::convert (preset ({ { "osc_1_on", 1.0f }, { "osc_1_tune", 0.1f }, { "voice_tune", 0.25f } }), conversion);
        check (near (valueOf (conversion, "osc1_fine"), 35.0f, 0.01f), "vital: VOICE TUNE is in the oscillator's fine tune (" + juce::String (valueOf (conversion, "osc1_fine")) + ")");
    }

    // A damaged file: an effect order out of range, a line with fewer points
    // than powers. It converts without reading past its tables.
    {
        for (const float order : { 1.0e9f, -5.0f, 40319.0f, 362879.0f })
        {
            vitalimport::Conversion conversion;
            check (vitalimport::convert (preset ({ { "osc_1_on", 1.0f }, { "effect_chain_order", order } }), conversion),
                   "vital: an effect order of " + juce::String (order) + " converts");
        }
        const auto table = vitalimport::renderWavetable (juce::JSON::parse (
            R"({"name":"d","version":"1.0.7","groups":[{"components":[{"type":"Line Source","interpolation":1,"interpolation_style":1,"num_points":90,
                "keyframes":[{"position":0,"line":{"num_points":90,"points":[0.0,0.0,1.0,1.0],"powers":[0,0,0,0,0,0,0,0]}}]}]}]})"));
        bool finite = true;
        for (const float x : table.samples) finite = finite && std::isfinite (x);
        check (table.numFrames >= 1 && finite, "vital: a line with more powers than points still draws");
    }

    // Not a Vital file: refused with a note.
    {
        vitalimport::Conversion conversion;
        const auto ok = vitalimport::convert (juce::JSON::parse ("{\"hello\": 1}"), conversion);
        check (! ok && ! conversion.notes.isEmpty(), "vital: a file that isn't a Vital preset is refused");
    }
}
