#include <thread>
// The polish and debug rounds after M10: regressions for what they fixed.
// Included by TableTest.cpp.

namespace Polish
{
// Knobs without a step are continuous: cutoff used to move in 20 Hz steps
// (a thousandth of its range), so 440 Hz could not be set.
void runContinuousTest()
{
    IlanaSynthAudioProcessor processor;
    auto worst = 0.0f;
    for (const auto hz : { 40.0f, 440.0f, 1234.5f })
    {
        setParam (processor, "f1_cutoff", hz);
        worst = juce::jmax (worst, std::abs (processor.apvts.getRawParameterValue ("f1_cutoff")->load() - hz) / hz);
    }
    check (worst < 1.0e-4f, "cutoff is continuous (worst error " + juce::String (worst * 100.0f, 4) + " %)");
}

// ilana 2026-10-21: ENV AMOUNT, the filter envelope's VELOCITY, envelope
// TENSION and WARP ENV are gone; a patch that set them moves them into matrix
// routes and curves.
void runRedundantKnobsMigrationTest()
{
    using Source = Mod::Source;
    std::map<juce::String, float> values;
    const auto get = [&values] (const juce::String& id, float fallback)
    {
        const auto found = values.find (id);
        return found != values.end() ? found->second : fallback;
    };
    const auto set = [&values] (const juce::String& id, float value) { values[id] = value; };
    const auto destinations = Mod::getDestinationNames();
    const auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-5f; };

    // Filter 1: 2 octaves at the default 50 % VELOCITY: one route, the knob stays (it scales the FILTER ENV source now).
    values = { { "f1_env", 2.0f } };
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check (near (get ("f1_env", 9.0f), 0.0f), "migration: Filter 1 ENV AMOUNT goes to 0");
    check ((int) get ("mod1_src", 0.0f) == (int) Source::FilterEnv && (int) get ("mod1_dst", 0.0f) == destinations.indexOf ("Filter1 Cutoff")
               && near (get ("mod1_amt", 0.0f), 2.0f / 6.0f) && (int) get ("mod1_aux", 9.0f) == 0 && values.count ("mod2_src") == 0
               && near (get ("filter_velocity", 9.0f), 0.5f),
           "migration: Filter 1's amount is one FILTER ENV to cutoff route and VELOCITY stays 50 %");

    // A recipe that never stored Filter 1's amount had the old default, 1.5, and the old velocity default, 0.5.
    values.clear();
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check ((int) get ("mod1_src", 0.0f) == (int) Source::FilterEnv && near (get ("mod1_amt", 0.0f), 1.5f / 6.0f) && near (get ("filter_velocity", 9.0f), 0.5f),
           "migration: an unset Filter 1 amount counts as 1.5 octaves at 50 % velocity");

    // A patch with its own FILTER ENV routes (never velocity scaled) keeps them as they were: the share is a second route.
    values = { { "f1_env", 2.0f }, { "mod5_src", 4.0f }, { "mod5_dst", 3.0f }, { "mod5_amt", 0.3f } };
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check ((int) get ("mod1_src", 0.0f) == (int) Source::FilterEnv && near (get ("mod1_amt", 0.0f), 2.0f * 0.5f / 6.0f)
               && (int) get ("mod2_aux", 0.0f) == (int) Source::Velocity && near (get ("mod2_amt", 0.0f), 2.0f * 0.5f / 6.0f)
               && near (get ("filter_velocity", 9.0f), 0.0f),
           "migration: with other FILTER ENV routes the velocity share is a second route via VELOCITY and the knob goes to 0");

    // No amount to carry: the stored VELOCITY must not start scaling the patch's own FILTER ENV routes.
    values = { { "f1_env", 0.0f }, { "filter_velocity", 0.8f }, { "mod5_src", 4.0f }, { "mod5_dst", 3.0f } };
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check (near (get ("filter_velocity", 9.0f), 0.0f), "migration: VELOCITY goes to 0 when there is no amount to fold it into");

    // Filter 2: its source carries its own velocity (its knob); the shared VELOCITY share is a second route.
    values = { { "f1_env", 0.0f }, { "f2_env", -3.0f } };
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check ((int) get ("mod1_src", 0.0f) == (int) Source::FilterEnv2 && (int) get ("mod1_dst", 0.0f) == destinations.indexOf ("Filter2 Cutoff")
               && near (get ("mod1_amt", 0.0f), -0.25f) && (int) get ("mod2_src", 0.0f) == (int) Source::FilterEnv2
               && (int) get ("mod2_aux", 0.0f) == (int) Source::Velocity && near (get ("mod2_amt", 0.0f), -0.25f),
           "migration: Filter 2's amount is a FILTER ENV 2 route plus its velocity share");

    // Slots already in use are skipped; a patch with none free keeps its amount.
    values = { { "f1_env", 2.0f }, { "mod1_src", 8.0f }, { "mod1_dst", 3.0f } };
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check ((int) get ("mod2_src", 0.0f) == (int) Source::FilterEnv, "migration: a used slot is not overwritten");
    values.clear();
    values["f1_env"] = 2.0f;
    for (int slot = 1; slot <= Mod::maxSlots; ++slot)
    {
        values["mod" + juce::String (slot) + "_src"] = 8.0f;
        values["mod" + juce::String (slot) + "_dst"] = 3.0f;
    }
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check (near (get ("f1_env", 0.0f), 2.0f), "migration: with no free slot the amount stays");

    // Tension joins each segment's own curve, clamped like the envelope did.
    values = { { "f1_env", 0.0f }, { "amp_curve", 0.4f }, { "amp_acurve", 0.8f }, { "amp_dcurve", -0.1f } };
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check (near (get ("amp_curve", 9.0f), 0.0f) && near (get ("amp_acurve", 0.0f), 1.0f) && near (get ("amp_dcurve", 0.0f), 0.3f)
               && near (get ("amp_rcurve", 0.0f), 0.4f),
           "migration: TENSION moves into the attack, decay and release curves");

    // WARP ENV: the envelope to both warp stages at ENV AMT.
    values = { { "f1_env", 0.0f }, { "osc1_pd_env", 4.0f }, { "osc1_pd_env_amt", 0.8f }, { "osc1_warp", 13.0f }, { "osc1_warp2", 8.0f } };
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check (near (get ("osc1_pd_env", 9.0f), 0.0f) && (int) get ("mod1_src", 0.0f) == (int) Source::ModEnv
               && (int) get ("mod1_dst", 0.0f) == destinations.indexOf ("Osc1 Warp") && near (get ("mod1_amt", 0.0f), 0.8f)
               && (int) get ("mod2_src", 0.0f) == (int) Source::ModEnv && (int) get ("mod2_dst", 0.0f) == destinations.indexOf ("Osc1 Warp 2")
               && near (get ("mod2_amt", 0.0f), 0.8f),
           "migration: WARP ENV becomes one route per warp stage");
    check (destinations.indexOf ("Osc1 Warp") > 0 && destinations.indexOf ("Osc1 Warp 2") > 0, "migration: the warp destinations exist");

    // Running it again changes nothing.
    const auto before = values;
    IlanaSynthAudioProcessor::migrateRedundantKnobs (get, set);
    check (values == before, "migration: a second run changes nothing");
}

// The FILTER ENV VELOCITY knob scales the envelope source; one route with it sounds like the old amount with its velocity share.
// ilana 2026-10-23: "100% should be 100% of that knobs or sliders values".
// A route at 100 % spans its knob's whole range; a patch saved before (6
// octaves of cutoff at 100 %) has its amounts scaled on load and sounds the same.
void runModDepthRangeTest()
{
    using D = Mod::Destination;
    const auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-4f; };

    check (std::abs (20.0f * std::exp2 (Mod::Range::cutoffOctaves) - 20000.0f) < 1.0f,
           "range: 100 % takes the cutoff from 20 Hz to 20 kHz");
    check (std::abs (0.01f * std::exp2 (Mod::Range::lfoRateOctaves) - 40.0f) < 0.01f,
           "range: 100 % takes an LFO's rate from 0.01 to 40 Hz");

    std::map<juce::String, float> values {
        { "mod1_dst", (float) (int) D::Filter1Cutoff }, { "mod1_amt", 1.0f },
        { "mod2_dst", (float) (int) D::Osc1Frame }, { "mod2_amt", 0.5f },
        { "mod3_dst", (float) (int) D::Lfo7Rate }, { "mod3_amt", -0.5f },
        { "mod4_dst", (float) (int) D::Osc2Detune }, { "mod4_amt", 0.4f },
    };
    const auto get = [&values] (const juce::String& id, float fallback)
    {
        const auto found = values.find (id);
        return found != values.end() ? found->second : fallback;
    };
    const auto set = [&values] (const juce::String& id, float value) { values[id] = value; };
    const auto moved = IlanaSynthAudioProcessor::migrateModDepthRanges (get, set);
    check (moved == 3 && near (values["mod1_amt"], 6.0f / Mod::Range::cutoffOctaves) && near (values["mod2_amt"], 0.5f)
               && near (values["mod3_amt"], -2.0f / Mod::Range::lfoRateOctaves) && near (values["mod4_amt"], 0.1f),
           "migration: old cutoff, LFO rate and detune amounts keep their octaves and cents, frame stays");

    // Through a saved patch: one from before the change is scaled once; one
    // saved since loads as it is.
    IlanaSynthAudioProcessor source;
    source.setModSlotValue (0, "src", (float) (int) Mod::Source::FilterEnv);
    source.setModSlotValue (0, "dst", (float) (int) D::Filter1Cutoff);
    source.setModSlotValue (0, "amt", 0.6f);
    auto state = source.captureWholePatch();

    IlanaSynthAudioProcessor current;
    current.restoreWholePatch (state);
    check (near (current.readModSlot (0).depth, 0.6f), "migration: a patch saved since loads its amount unchanged");

    state.removeProperty ("modRangeSchema", nullptr);
    IlanaSynthAudioProcessor old;
    old.restoreWholePatch (state);
    check (near (old.readModSlot (0).depth, 0.6f * 6.0f / Mod::Range::cutoffOctaves),
           "migration: an older patch's cutoff route keeps its 3.6 octaves (" + juce::String (old.readModSlot (0).depth, 4) + ")");

    // Saved again and reloaded, it is not scaled a second time.
    IlanaSynthAudioProcessor again;
    again.restoreWholePatch (old.captureWholePatch());
    check (near (again.readModSlot (0).depth, old.readModSlot (0).depth), "migration: a migrated patch saved again is not scaled twice");
}

void runFilterEnvVelocityTest()
{
    const auto render = [] (bool oldAmount, int velocity)
    {
        IlanaSynthAudioProcessor processor;
        processor.setNonRealtime (true);
        setParam (processor, "f1_cutoff", 700.0f);
        setParam (processor, "f1_reso", 0.2f);
        setParam (processor, "filter_velocity", 0.5f);
        setParam (processor, "fe_decay", 0.3f);
        setParam (processor, "fe_sustain", 0.2f);
        if (oldAmount)
        {
            setParam (processor, "f1_env", 2.0f);
        }
        else
        {
            setParam (processor, "f1_env", 0.0f);
            setParam (processor, "mod1_src", (float) Mod::Source::FilterEnv);
            setParam (processor, "mod1_dst", (float) (int) Mod::Destination::Filter1Cutoff);
            setParam (processor, "mod1_amt", 2.0f / Mod::Range::cutoffOctaves); // 2 octaves
        }
        processor.prepareToPlay (48000.0, 512);
        std::vector<float> samples;
        auto centroid = 0.0;
        renderPeakAndCentroid (processor, 48, 30, centroid, &samples, velocity);
        return samples;
    };

    for (const auto velocity : { 30, 127 })
    {
        const auto oldWay = render (true, velocity), newWay = render (false, velocity);
        auto worst = 0.0f, peak = 0.0f;
        for (size_t i = 0; i < oldWay.size() && i < newWay.size(); ++i)
        {
            worst = juce::jmax (worst, std::abs (oldWay[i] - newWay[i]));
            peak = juce::jmax (peak, std::abs (oldWay[i]));
        }
        check (peak > 0.01f && worst < 1.0e-3f * peak,
               "FILTER ENV VELOCITY: one route plus the knob sounds like the old amount at velocity " + juce::String (velocity) + " (worst " + juce::String (worst, 6) + ", peak " + juce::String (peak, 3) + ")");
    }

    // The knob is what makes a soft note duller.
    const auto soft = [] (float knob)
    {
        IlanaSynthAudioProcessor processor;
        processor.setNonRealtime (true);
        setParam (processor, "f1_cutoff", 500.0f);
        setParam (processor, "f1_env", 0.0f);
        setParam (processor, "filter_velocity", knob);
        setParam (processor, "mod1_src", (float) Mod::Source::FilterEnv);
        setParam (processor, "mod1_dst", (float) (int) Mod::Destination::Filter1Cutoff);
        setParam (processor, "mod1_amt", 0.5f);
        processor.prepareToPlay (48000.0, 512);
        auto centroid = 0.0;
        renderPeakAndCentroid (processor, 48, 30, centroid, nullptr, 25);
        return centroid;
    };
    const auto without = soft (0.0f), with = soft (1.0f);
    check (with < without * 0.9, "FILTER ENV VELOCITY: a soft note opens the filter less with the knob up (" + juce::String (without, 0) + " -> " + juce::String (with, 0) + " Hz)");
}

// E-12: changing the oversampling re-prepares the voices, which cuts every
// note. The keys still held are played again; a key let go before the change
// is not, and the notes still end when their keys are let go.
void runOversamplingKeysTest()
{
    IlanaSynthAudioProcessor processor;
    setParam (processor, "oversampling", 1.0f);
    setParam (processor, "os_factor", 0.0f); // 2x
    setParam (processor, "amp_sustain", 1.0f);
    setParam (processor, "amp_release", 0.05f);
    processor.prepareToPlay (48000.0, 256);
    check (processor.getOversamplingFactor() == 2, "oversampling starts at 2x");

    juce::AudioBuffer<float> buffer (2, 256);
    const auto block = [&] (juce::MidiBuffer midi)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
        return buffer.getMagnitude (0, 256);
    };

    juce::MidiBuffer on;
    for (const auto note : { 48, 60, 64 })
        on.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
    block (on);
    for (int i = 0; i < 40; ++i)
        block ({});
    check (processor.getActiveVoiceCount() == 3, "three held keys sound three voices (" + juce::String (processor.getActiveVoiceCount()) + ")");

    juce::MidiBuffer off48;
    off48.addEvent (juce::MidiMessage::noteOff (1, 48), 0);
    block (off48); // a key let go before the change
    for (int i = 0; i < 400; ++i)
        block ({});
    check (processor.getActiveVoiceCount() == 2, "two keys held, two voices (" + juce::String (processor.getActiveVoiceCount()) + ")");

    processor.setOversampling (1);
    check (processor.getOversamplingFactor() == 1, "the oversampling changed");
    auto peak = 0.0f;
    for (int i = 0; i < 8; ++i)
        peak = juce::jmax (peak, block ({}));
    check (processor.getActiveVoiceCount() == 2, "the two held keys sound again after the change (" + juce::String (processor.getActiveVoiceCount()) + " voices)");
    check (peak > 0.001f, "and they are heard (peak " + juce::String (peak, 4) + ")");

    // They end when their keys are let go (nothing is left stuck).
    juce::MidiBuffer off;
    off.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
    off.addEvent (juce::MidiMessage::noteOff (1, 64), 0);
    block (off);
    auto blocks = 0;
    while (processor.getActiveVoiceCount() > 0 && blocks < 4000)
    {
        block ({});
        ++blocks;
    }
    check (processor.getActiveVoiceCount() == 0, "the replayed notes end with their keys (" + juce::String (blocks) + " blocks)");

    // A change with no key held plays nothing.
    processor.setOversampling (2);
    for (int i = 0; i < 8; ++i)
        block ({});
    check (processor.getActiveVoiceCount() == 0, "a change with no key held starts no note");
}

// Loading a patch stops the old one's voices and effect tails, easing to
// silence rather than stepping to it.
void runPatchCutTest()
{
    IlanaSynthAudioProcessor processor;
    const auto names = processor.getFactoryPresetNames();
    const auto categories = Presets::getFactoryPresetCategories();
    auto pad = -1;
    for (int i = 0; i < names.size() && pad < 0; ++i)
        if (categories[i] == "Pad")
            pad = i;
    processor.loadFactoryPreset (juce::jmax (0, pad));
    processor.prepareToPlay (48000.0, 256);

    juce::AudioBuffer<float> buffer (2, 256);
    auto maxStep = 0.0f, last = 0.0f;
    const auto run = [&] (int blocks, juce::MidiBuffer midi, bool measure)
    {
        auto peak = 0.0f;
        for (int b = 0; b < blocks; ++b)
        {
            buffer.clear();
            processor.processBlock (buffer, midi);
            midi.clear();
            const auto* data = buffer.getReadPointer (0);
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                if (measure)
                    maxStep = juce::jmax (maxStep, std::abs (data[i] - last));
                last = data[i];
            }
            peak = juce::jmax (peak, buffer.getMagnitude (0, buffer.getNumSamples()));
        }
        return peak;
    };

    juce::MidiBuffer on;
    for (const auto note : { 48, 55, 60, 64 })
        on.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 110), 0);
    const auto playing = run (190, on, false);   // about 1 s
    auto before = 0.0f;
    {
        // The largest sample-to-sample step the pad makes by itself.
        auto previous = last;
        for (int b = 0; b < 8; ++b)
        {
            buffer.clear();
            juce::MidiBuffer none;
            processor.processBlock (buffer, none);
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                before = juce::jmax (before, std::abs (buffer.getSample (0, i) - previous));
                previous = buffer.getSample (0, i);
            }
        }
        last = previous;
    }

    // The step from the old patch's last sample to silence, eased (the
    // check needs a last sample far enough from zero to make a click).
    const auto lastBeforeCut = last;
    processor.loadFactoryPreset (0);
    const auto fade = run (4, {}, true);
    const auto after = run (40, {}, false);
    check (playing > 0.05f && after < 1.0e-3f,
           "loading a patch stops the old one's sound (" + juce::String (juce::Decibels::gainToDecibels (playing), 1) + " dB -> "
               + juce::String (juce::Decibels::gainToDecibels (after), 1) + " dB)");
    check (maxStep < 0.01f && std::abs (lastBeforeCut) > 0.01f,
           "and without a click (largest step " + juce::String (maxStep, 4) + " from " + juce::String (lastBeforeCut, 4)
               + "; the pad's own steps reach " + juce::String (before, 4) + ")");
    juce::ignoreUnused (fade);
}

// ILANA_LEVEL_PROBE="A|B|...": each preset fresh, a C3-G3-C4 chord held
// 4 s at velocity 100; rms over 0-1 s and 1-4 s.
void probeLevels (const juce::String& list)
{
    for (const auto& name : juce::StringArray::fromTokens (list, "|", ""))
    {
        // ILANA_LEVEL_AFTER=1: prepared first and loaded after the preset
        // before it, as the library test does.
        IlanaSynthAudioProcessor processor;
        const auto index = processor.getFactoryPresetNames().indexOf (name);
        const auto after = juce::SystemStats::getEnvironmentVariable ("ILANA_LEVEL_AFTER", "").isNotEmpty();
        if (after)
        {
            processor.prepareToPlay (48000.0, 512);
            processor.loadFactoryPreset (juce::jmax (0, index - 1));
            processor.panic();
        }
        processor.loadFactoryPreset (juce::jmax (0, index));
        if (after)
            processor.panic();
        else
            processor.prepareToPlay (48000.0, 512);
        // As the library test measures: every macro at 0.
        if (juce::SystemStats::getEnvironmentVariable ("ILANA_LEVEL_MACROS0", "").isNotEmpty())
            for (int m = 1; m <= 4; ++m)
                processor.apvts.getParameter ("macro" + juce::String (m))->setValueNotifyingHost (0.0f);
        juce::AudioBuffer<float> buffer (2, 512);
        double early = 0.0, late = 0.0;
        int earlyCount = 0, lateCount = 0;
        for (int block = 0; block < 375; ++block)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            if (block == 0)
                for (const auto note : { 48, 55, 60 })
                    midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
            processor.processBlock (buffer, midi);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 512; ++i)
                {
                    const auto v = (double) buffer.getSample (c, i);
                    (block < 94 ? early : late) += v * v;
                    ++(block < 94 ? earlyCount : lateCount);
                }
        }
        std::cout << "LEVEL " << name << ": " << juce::Decibels::gainToDecibels (std::sqrt (early / earlyCount)) << " dB then "
                  << juce::Decibels::gainToDecibels (std::sqrt (late / lateCount)) << " dB" << std::endl;
    }
}

// ILANA_LEVEL_SEQ=<name>: the library test's sequence (one processor, every
// preset from 1 in turn, macros at 0) up to <name>; prints each rms.
void dumpState (IlanaSynthAudioProcessor& processor, const juce::String& file)
{
    juce::String out;
    for (auto* parameter : processor.getParameters())
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter))
            out << withId->paramID << " " << parameter->getValue() << "\n";
    for (int osc = 0; osc < OscillatorIds::count; ++osc)
    {
        const auto* sample = processor.getSampleForOsc (osc);
        out << "sample" << osc << " " << (sample != nullptr ? sample->getNumSamples() : -1) << " embedded " << (int) processor.isSampleEmbedded (osc) << "\n";
    }
    juce::File (file).replaceWithText (out);
}

void probeSequence (const juce::String& target)
{
    IlanaSynthAudioProcessor processor;
    processor.prepareToPlay (48000.0, 512);
    const auto names = processor.getFactoryPresetNames();
    juce::AudioBuffer<float> buffer (2, 512);
    const auto from = names.indexOf (juce::SystemStats::getEnvironmentVariable ("ILANA_LEVEL_FROM", ""));
    for (int index = juce::jmax (1, from); index < names.size(); ++index)
    {
        if (from > 0 && index > from && names[index] != target)
            continue;
        processor.loadFactoryPreset (index);
        processor.panic();
        for (int m = 1; m <= 4; ++m)
            processor.apvts.getParameter ("macro" + juce::String (m))->setValueNotifyingHost (0.0f);
        if (names[index] == target)
            if (const auto file = juce::SystemStats::getEnvironmentVariable ("ILANA_LEVEL_DUMP", ""); file.isNotEmpty())
                dumpState (processor, file);
        double sum = 0.0;
        for (int block = 0; block < 90; ++block)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            if (block == 0)
                for (const auto note : { 48, 55, 60 })
                    midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
            processor.processBlock (buffer, midi);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 512; ++i)
                    sum += (double) buffer.getSample (c, i) * buffer.getSample (c, i);
        }
        const auto db = juce::Decibels::gainToDecibels (std::sqrt (sum / (90.0 * 1024.0)));
        if (names[index] == target || index + 3 >= names.indexOf (target))
            std::cout << "SEQ " << names[index] << ": " << db << " dB" << std::endl;
        for (int m = 1; m <= 4; ++m)
            processor.apvts.getParameter ("macro" + juce::String (m))->setValueNotifyingHost (1.0f);
        for (int block = 0; block < 60; ++block)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            processor.processBlock (buffer, midi);
        }
        if (names[index] == target)
            return;
    }
}

// A patch sounds the same whatever played before it: Bounced Bell Grains
// scans its sample with a free 0.05 Hz LFO, which started wherever the last
// patch left it (18 dB quieter in its first second after Vector Strike Pad).
void runRepeatableLoadTest()
{
    const auto renderAfter = [] (const juce::String& before)
    {
        IlanaSynthAudioProcessor processor;
        processor.prepareToPlay (48000.0, 512);
        const auto names = processor.getFactoryPresetNames();
        juce::AudioBuffer<float> buffer (2, 512);
        const auto play = [&] (int blocks)
        {
            double sum = 0.0;
            for (int block = 0; block < blocks; ++block)
            {
                buffer.clear();
                juce::MidiBuffer midi;
                if (block == 0)
                    for (const auto note : { 48, 55, 60 })
                        midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
                processor.processBlock (buffer, midi);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < 512; ++i)
                        sum += (double) buffer.getSample (c, i) * buffer.getSample (c, i);
            }
            return juce::Decibels::gainToDecibels (std::sqrt (sum / (blocks * 1024.0)));
        };
        if (before.isNotEmpty())
        {
            processor.loadFactoryPreset (names.indexOf (before));
            play (200);
        }
        processor.loadFactoryPreset (names.indexOf ("Bounced Bell Grains"));
        processor.panic();
        return play (90);
    };
    const auto fresh = renderAfter ({});
    const auto after = renderAfter ("Vector Strike Pad");
    // (Grains keep their free randomness, worth a dB or so either way.)
    check (std::abs (fresh - after) < 2.0,
           "a patch sounds the same whatever played before it (" + juce::String (fresh, 1) + " dB fresh, "
               + juce::String (after, 1) + " dB after another)");
}

// Debug 2: hosts' edge cases. Every 12th preset at four sample rates and
// odd block sizes (including 0, 1 and more than announced), with MIDI edge
// cases (velocity-0 note-ons, all-notes-off, extreme bends, sustain):
// output stays finite and bounded.
void runHostEdgeTest()
{
    juce::StringArray bad;
    const auto names = IlanaSynthAudioProcessor().getFactoryPresetNames();
    int run = 0;
    for (const auto rate : { 22050.0, 44100.0, 96000.0, 192000.0 })
        for (const auto block : { 1, 17, 480 })
        {
            // A different slice of the library for each setting, through one
            // processor (building one per preset was most of the time).
            IlanaSynthAudioProcessor processor;
            for (int index = 1 + (run++ % 12); index < names.size(); index += 12)
            {
                processor.loadFactoryPreset (index);
                processor.prepareToPlay (rate, block);
                const auto seconds = block == 1 ? 0.02 : 0.2; // long enough for the all-notes-off halfway
                const auto total = (int) (rate * seconds);
                juce::AudioBuffer<float> buffer (2, juce::jmax (block * 3, 1));
                auto peak = 0.0f;
                auto finite = true;
                auto done = 0;
                for (int b = 0; done < total; ++b)
                {
                    // Every fifth block is longer than announced; one is empty.
                    const auto length = b == 3 ? 0 : (b % 5 == 4 ? block * 3 : block);
                    buffer.setSize (2, length, false, false, true);
                    buffer.clear();
                    juce::MidiBuffer midi;
                    if (b == 0)
                        for (const auto note : { 36, 60, 64, 67, 96 })
                            midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 127), 0);
                    if (b == 1)
                    {
                        midi.addEvent (juce::MidiMessage::pitchWheel (1, 16383), 0);
                        midi.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 0);
                        midi.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 0), 0); // a note-off
                    }
                    if (b == 2)
                        midi.addEvent (juce::MidiMessage::pitchWheel (1, 0), 0);
                    if (done > total / 2 && done - length <= total / 2)
                        midi.addEvent (juce::MidiMessage::allNotesOff (1), 0);
                    processor.processBlock (buffer, midi);
                    for (int c = 0; c < 2; ++c)
                        for (int i = 0; i < length; ++i)
                        {
                            const auto v = buffer.getSample (c, i);
                            finite = finite && std::isfinite (v);
                            peak = juce::jmax (peak, std::abs (v));
                        }
                    done += juce::jmax (1, length);
                }
                if (! finite || peak > 8.0f)
                    bad.add (names[index] + " @" + juce::String (rate / 1000.0, 1) + "k/" + juce::String (block)
                             + (finite ? " peak " + juce::String (peak, 1) : " not finite"));
            }
        }
    check (bad.isEmpty(), "presets stay finite and bounded at 22-192 kHz and odd block sizes (" + bad.joinIntoString (", ") + ")");
}

// A mono output bus (the processor accepts one): every preset renders
// into a one-channel buffer without touching a second channel.
void runMonoTest()
{
    juce::StringArray bad;
    const auto names = IlanaSynthAudioProcessor().getFactoryPresetNames();
    for (int index = 1; index < names.size(); index += 5)
    {
        IlanaSynthAudioProcessor processor;
        auto layout = processor.getBusesLayout();
        layout.outputBuses.getReference (0) = juce::AudioChannelSet::mono();
        if (! processor.setBusesLayout (layout))
        {
            bad.add ("mono layout refused");
            break;
        }
        processor.loadFactoryPreset (index);
        processor.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> buffer (1, 256);
        auto finite = true;
        for (int b = 0; b < 40; ++b)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            if (b == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            processor.processBlock (buffer, midi);
            for (int i = 0; i < 256; ++i)
                finite = finite && std::isfinite (buffer.getSample (0, i));
        }
        if (! finite)
            bad.add (names[index]);
    }
    check (bad.isEmpty(), "presets render into a mono output (" + bad.joinIntoString (", ") + ")");
}

// Debug 3: a host's threads. The audio thread plays notes without a break
// while this (message) thread loads presets, restores and saves state and
// moves parameters: nothing may crash, and the output stays finite.
void runConcurrencyTest()
{
    IlanaSynthAudioProcessor processor;
    processor.prepareToPlay (48000.0, 128);
    std::atomic<bool> running { true };
    std::atomic<bool> finite { true };
    std::atomic<int> blocks { 0 };
    std::thread audio ([&]
    {
        juce::AudioBuffer<float> buffer (2, 128);
        int n = 0;
        while (running.load())
        {
            buffer.clear();
            juce::MidiBuffer midi;
            if (n % 40 == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 48 + (n / 40) % 24, (juce::uint8) 100), 0);
            if (n % 40 == 30)
                midi.addEvent (juce::MidiMessage::noteOff (1, 48 + (n / 40) % 24), 0);
            processor.processBlock (buffer, midi);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 128; ++i)
                    if (! std::isfinite (buffer.getSample (c, i)))
                        finite = false;
            ++n;
            blocks = n;
        }
    });

    const auto names = processor.getFactoryPresetNames();
    juce::Random random (77);
    juce::MemoryBlock state;
    for (int round = 0; round < 60; ++round)
    {
        processor.loadFactoryPreset (1 + random.nextInt (names.size() - 1));
        const auto& parameters = processor.getParameters();
        for (int k = 0; k < 20; ++k)
            parameters[random.nextInt (parameters.size())]->setValueNotifyingHost (random.nextFloat());
        if (round % 5 == 0)
        {
            processor.getStateInformation (state);
            processor.setStateInformation (state.getData(), (int) state.getSize());
        }
        const auto target = blocks.load() + 4;
        while (blocks.load() < target && running.load())
            std::this_thread::yield();
    }
    running = false;
    audio.join();
    check (finite.load() && blocks.load() > 200,
           "presets load, state restores and parameters move while the audio thread plays (" + juce::String (blocks.load()) + " blocks)");
}

// Debug 4: hostile saved state. A host hands back whatever it stored:
// truncated, bit-flipped, or with values that make no sense (NaN, huge,
// negative, words). The patch must load without crashing and play finite.
void runStateFuzzTest()
{
    IlanaSynthAudioProcessor source;
    const auto names = source.getFactoryPresetNames();
    source.loadFactoryPreset (names.indexOf ("Bounced Bell Grains")); // an embedded sample
    source.flushAsyncUpdates();
    juce::MemoryBlock good;
    source.getStateInformation (good);
    std::unique_ptr<juce::XmlElement> xml (juce::AudioProcessor::getXmlFromBinary (good.getData(), (int) good.getSize()));
    const auto text = xml != nullptr ? xml->toString() : juce::String();

    juce::Random random (4242);
    auto badRuns = 0;
    juce::StringArray bad;
    for (int trial = 0; trial < 60; ++trial)
    {
        juce::MemoryBlock data;
        if (trial % 3 == 0)
        {
            // Raw bytes, truncated or flipped.
            data = good;
            if (random.nextBool())
                data.setSize ((size_t) random.nextInt ((int) data.getSize()));
            else
                for (int k = 0; k < 20; ++k)
                    static_cast<char*> (data.getData())[random.nextInt ((int) data.getSize())] ^= (char) (1 << random.nextInt (8));
        }
        else
        {
            // Valid XML with nonsense values.
            auto tree = juce::ValueTree::fromXml (text);
            static const char* const nonsense[] { "nan", "inf", "-inf", "1e30", "-1e30", "-7", "banana", "" };
            std::function<void (juce::ValueTree)> mangle = [&] (juce::ValueTree node)
            {
                for (int i = 0; i < node.getNumProperties(); ++i)
                    if (random.nextFloat() < 0.15f)
                        node.setProperty (node.getPropertyName (i), nonsense[random.nextInt (8)], nullptr);
                for (int c = node.getNumChildren(); --c >= 0;)
                {
                    if (random.nextFloat() < 0.05f)
                        node.removeChild (c, nullptr);
                    else
                        mangle (node.getChild (c));
                }
            };
            mangle (tree);
            if (auto out = tree.createXml())
                juce::AudioProcessor::copyXmlToBinary (*out, data);
        }

        // ILANA_FUZZ_TRACE=<dir>: write each trial's state there first, so a
        // crash leaves the state that caused it.
        if (const auto dir = juce::SystemStats::getEnvironmentVariable ("ILANA_FUZZ_TRACE", ""); dir.isNotEmpty())
        {
            juce::File (dir).getChildFile ("trial-" + juce::String (trial) + ".bin").replaceWithData (data.getData(), data.getSize());
            std::cout << "fuzz trial " << trial << std::endl;
        }

        IlanaSynthAudioProcessor target;
        target.setStateInformation (data.getData(), (int) data.getSize());
        target.flushAsyncUpdates();
        target.prepareToPlay (48000.0, 256);
        juce::AudioBuffer<float> buffer (2, 256);
        auto finite = true;
        for (int b = 0; b < 30; ++b)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            if (b == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            target.processBlock (buffer, midi);
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 256; ++i)
                    finite = finite && std::isfinite (buffer.getSample (c, i));
        }
        // Saving it again must work too.
        juce::MemoryBlock again;
        target.getStateInformation (again);
        if (! finite || again.getSize() == 0)
        {
            ++badRuns;
            bad.add (juce::String (trial) + (finite ? " (no state)" : " (not finite)"));
        }
    }
    check (badRuns == 0, "hostile saved states load, play finite and save again (" + bad.joinIntoString (", ") + ")");
}

// A host state that can't be read is not replaced by Init on the next save:
// its bytes go back to the host until the patch is edited, with a notice.
// A state from a newer build loads with a notice too.
void runUnreadableStateTest()
{
    IlanaSynthAudioProcessor processor;
    processor.flushAsyncUpdates();
    const juce::String garbage ("not an ilanaSynth state, but someone's patch");
    processor.setStateInformation (garbage.toRawUTF8(), (int) garbage.getNumBytesAsUTF8());
    processor.flushAsyncUpdates();
    const auto noticed = processor.getStateLoadNotice().isNotEmpty();
    const auto version = processor.getStateLoadNoticeVersion();
    juce::MemoryBlock kept;
    processor.getStateInformation (kept);
    check (noticed && kept == juce::MemoryBlock (garbage.toRawUTF8(), garbage.getNumBytesAsUTF8()),
           "an unreadable host state is saved back unchanged, with a notice");

    setParam (processor, "f1_cutoff", 700.0f);
    juce::MemoryBlock edited;
    processor.getStateInformation (edited);
    std::unique_ptr<juce::XmlElement> xml (juce::AudioProcessor::getXmlFromBinary (edited.getData(), (int) edited.getSize()));
    check (xml != nullptr && processor.getStateLoadNotice().isEmpty() && processor.getStateLoadNoticeVersion() != version,
           "after an edit the patch is saved instead and the notice goes");
    check (xml != nullptr && xml->getStringAttribute ("build") == ilana::buildLabel(), "a saved state names the build");

    auto newer = processor.captureWholePatch();
    newer.setProperty ("boardMixSchema", 99, nullptr);
    juce::MemoryBlock newerData;
    if (auto out = newer.createXml())
        juce::AudioProcessor::copyXmlToBinary (*out, newerData);
    IlanaSynthAudioProcessor older;
    older.setStateInformation (newerData.getData(), (int) newerData.getSize());
    check (older.getStateLoadNotice().contains ("newer"), "a state from a newer build loads with a notice");
    older.setStateInformation (edited.getData(), (int) edited.getSize());
    check (older.getStateLoadNotice().isEmpty(), "a state from this build loads with no notice");
}

// A host sending NaN for parameters (JUCE's parameters don't clamp it):
// several presets with every parameter, or a random third of them, set to
// NaN still play finite.
void runNanParameterTest()
{
    juce::StringArray bad;
    const auto names = IlanaSynthAudioProcessor().getFactoryPresetNames();
    juce::Random random (99);
    for (int index = 1; index < names.size(); index += 37)
        for (const auto share : { 1.0f, 0.33f })
        {
            IlanaSynthAudioProcessor processor;
            processor.loadFactoryPreset (index);
            processor.prepareToPlay (48000.0, 256);
            for (auto* parameter : processor.getParameters())
                if (random.nextFloat() < share)
                    parameter->setValue (std::numeric_limits<float>::quiet_NaN());
            juce::AudioBuffer<float> buffer (2, 256);
            auto finite = true;
            for (int b = 0; b < 30; ++b)
            {
                buffer.clear();
                juce::MidiBuffer midi;
                if (b == 0)
                    midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
                processor.processBlock (buffer, midi);
                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < 256; ++i)
                        finite = finite && std::isfinite (buffer.getSample (c, i));
            }
            if (! finite)
                bad.add (names[index] + (share < 1.0f ? " (a third)" : " (all)"));
        }
    check (bad.isEmpty(), "NaN parameter values from a host still play finite (" + bad.joinIntoString (", ") + ")");
}

// Debug 5: a saved project comes back as it was. Save, restore into a new
// instance, save again: the two states must match exactly (every 15th
// preset, and the resampled ones with their embedded audio and tables).
void runStateRoundTripTest()
{
    IlanaSynthAudioProcessor probe;
    const auto names = probe.getFactoryPresetNames();
    juce::Array<int> indices;
    for (int index = 1; index < names.size(); index += 15)
        indices.add (index);
    for (const auto* name : { "Bounced Bell Grains", "Tabled Cello", "Frozen Feedback Table" })
        indices.addIfNotAlreadyThere (names.indexOf (name));

    juce::StringArray bad;
    for (const auto index : indices)
    {
        IlanaSynthAudioProcessor first;
        first.loadFactoryPreset (index);
        first.flushAsyncUpdates();
        juce::MemoryBlock saved;
        first.getStateInformation (saved);

        IlanaSynthAudioProcessor second;
        second.setStateInformation (saved.getData(), (int) saved.getSize());
        second.flushAsyncUpdates();
        juce::MemoryBlock again;
        second.getStateInformation (again);

        std::unique_ptr<juce::XmlElement> a (juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize()));
        std::unique_ptr<juce::XmlElement> b (juce::AudioProcessor::getXmlFromBinary (again.getData(), (int) again.getSize()));
        if (a == nullptr || b == nullptr || ! a->isEquivalentTo (b.get(), false))
        {
            // Name the first attribute that differs, for the report.
            juce::String where;
            if (a != nullptr && b != nullptr)
                for (auto* child : a->getChildIterator())
                {
                    auto* other = b->getChildByAttribute ("id", child->getStringAttribute ("id"));
                    if (child->hasAttribute ("id") && (other == nullptr || ! child->isEquivalentTo (other, false)))
                    {
                        where = child->getStringAttribute ("id") + " " + child->getStringAttribute ("value") + " -> "
                                + (other != nullptr ? other->getStringAttribute ("value") : juce::String ("missing"));
                        break;
                    }
                    if (! child->hasAttribute ("id") && b->getChildByName (child->getTagName()) != nullptr
                        && ! child->isEquivalentTo (b->getChildByName (child->getTagName()), false))
                    {
                        where = child->getTagName();
                        break;
                    }
                }
            bad.add (names[index] + (where.isNotEmpty() ? " [" + where + "]" : juce::String()));
        }
    }
    check (bad.isEmpty(), "a saved state restores and saves again unchanged (" + bad.joinIntoString (", ") + ")");
}

// A4 stays A4 at every sample rate and oversampling setting, for a
// wavetable (Init) and a Physical string (Nylon String): the fundamental
// from the autocorrelation of the held note.
void runTuningAcrossRatesTest()
{
    juce::StringArray bad;
    auto worst = 0.0;
    for (const auto* preset : { "Init", "Nylon String" })
        for (const auto rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
            for (const auto oversample : { 0, 2, 4 })
            {
                IlanaSynthAudioProcessor processor;
                const auto names = processor.getFactoryPresetNames();
                processor.loadFactoryPreset (juce::jmax (0, names.indexOf (preset)));
                setParam (processor, "oversampling", oversample > 0 ? 1.0f : 0.0f);
                setParam (processor, "os_factor", oversample == 4 ? 1.0f : 0.0f);
                processor.prepareToPlay (rate, 512);
                juce::AudioBuffer<float> buffer (2, 512);
                std::vector<float> mono;
                const auto total = (int) (rate * 0.5);
                for (int done = 0; done < total; done += 512)
                {
                    buffer.clear();
                    juce::MidiBuffer midi;
                    if (done == 0)
                        midi.addEvent (juce::MidiMessage::noteOn (1, 69, (juce::uint8) 100), 0);
                    processor.processBlock (buffer, midi);
                    for (int i = 0; i < 512; ++i)
                        mono.push_back (buffer.getSample (0, i) + buffer.getSample (1, i));
                }
                // 100 ms from 150 ms in (past the attack).
                const auto start = (size_t) (rate * 0.15), length = (size_t) (rate * 0.1);
                const auto minLag = (int) (rate / 480.0), maxLag = (int) (rate / 400.0);
                auto bestLag = minLag;
                auto best = -1.0e30;
                std::vector<double> scores ((size_t) maxLag + 2, 0.0);
                for (int lag = minLag - 1; lag <= maxLag + 1; ++lag)
                {
                    double sum = 0.0;
                    for (size_t i = start; i < start + length; ++i)
                        sum += (double) mono[i] * mono[i + (size_t) lag];
                    scores[(size_t) lag] = sum;
                    if (lag >= minLag && lag <= maxLag && sum > best)
                    {
                        best = sum;
                        bestLag = lag;
                    }
                }
                // Parabolic interpolation around the peak.
                const auto a = scores[(size_t) bestLag - 1], b = scores[(size_t) bestLag], c = scores[(size_t) bestLag + 1];
                const auto shift = (a - 2.0 * b + c) != 0.0 ? 0.5 * (a - c) / (a - 2.0 * b + c) : 0.0;
                const auto hz = rate / ((double) bestLag + shift);
                const auto cents = 1200.0 * std::log2 (hz / 440.0);
                worst = juce::jmax (worst, std::abs (cents));
                if (std::abs (cents) > 5.0)
                    bad.add (juce::String (preset) + " @" + juce::String (rate / 1000.0, 1) + "k os" + juce::String (oversample)
                             + ": " + juce::String (cents, 1) + " ct");
            }
    check (bad.isEmpty(), "A4 in tune within 5 cents at 44.1-192 kHz, oversampled or not (worst " + juce::String (worst, 2) + " ct"
               + (bad.isEmpty() ? juce::String() : "; " + bad.joinIntoString (", ")) + ")");
}

// Debug 6: every voice lets go. A chord held half a second, released, then
// up to 15 s of silence: all voices must end (a stuck one plays on and
// burns CPU). (The slowest, a drone, takes about 8 s.)
// ILANA_VOICE_REPORT=1 prints how long each preset takes.
void runVoicesEndTest()
{
    juce::StringArray stuck;
    const auto names = IlanaSynthAudioProcessor().getFactoryPresetNames();
    const auto categories = Presets::getFactoryPresetCategories();
    const auto report = juce::SystemStats::getEnvironmentVariable ("ILANA_VOICE_REPORT", "").isNotEmpty();
    auto slowest = 0.0;
    juce::String slowestName;
    // One processor for the whole library (building one per preset was most
    // of the time): each preset starts once the last one's voices are gone.
    // At 24 kHz: release times are in seconds, so half the rate halves the work.
    IlanaSynthAudioProcessor processor;
    processor.prepareToPlay (24000.0, 512);
    for (int index = 1; index < names.size(); ++index)
    {
        if (categories[index] == "FX Input")
            continue;
        processor.loadFactoryPreset (index);
        juce::AudioBuffer<float> buffer (2, 512);
        const auto blocksPerSecond = 24000.0 / 512.0;
        auto endedAt = -1.0;
        for (int block = 0; block < (int) (15.5 * blocksPerSecond); ++block)
        {
            buffer.clear();
            juce::MidiBuffer midi;
            if (block == 0)
                for (const auto note : { 48, 55, 60 })
                    midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
            if (block == (int) (0.5 * blocksPerSecond))
                for (const auto note : { 48, 55, 60 })
                    midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
            processor.processBlock (buffer, midi);
            if (block > (int) (0.5 * blocksPerSecond) && processor.getActiveVoiceCount() == 0)
            {
                endedAt = block / blocksPerSecond - 0.5;
                break;
            }
        }
        if (report)
            std::cout << "VOICES " << names[index] << ": " << (endedAt < 0 ? juce::String ("never") : juce::String (endedAt, 2) + " s") << std::endl;
        if (endedAt < 0)
            stuck.add (names[index]);
        else if (endedAt > slowest)
        {
            slowest = endedAt;
            slowestName = names[index];
        }
    }
    check (stuck.isEmpty(), "every preset's voices end within 15 s of note-off (slowest " + slowestName + " " + juce::String (slowest, 1)
               + " s" + (stuck.isEmpty() ? juce::String() : "; stuck: " + stuck.joinIntoString (", ")) + ")");
}

// A host stopping the transport sends all-notes-off (CC 123) or all-sound-
// off (CC 120) with the keys still "held" from the plugin's point of view:
// the arp, the probability sequencer and note spray must stop with it, not
// keep generating notes.
void runTransportStopTest()
{
    juce::StringArray bad;
    for (const auto* engine : { "arp_on", "pseq_on", "spray_on" })
        for (const auto controller : { 123, 120, 1 })
        {
            // CC 1 (mod wheel) is the control: the engine must still play.
            IlanaSynthAudioProcessor processor;
            setParam (processor, engine, 1.0f);
            processor.prepareToPlay (48000.0, 512);
            juce::AudioBuffer<float> buffer (2, 512);
            auto after = 0;
            for (int block = 0; block < 400; ++block)
            {
                buffer.clear();
                juce::MidiBuffer midi;
                if (block == 0)
                    for (const auto note : { 48, 55, 60 })
                        midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
                if (block == 94) // one second in, keys never released
                    midi.addEvent (juce::MidiMessage::controllerEvent (1, controller, 0), 0);
                processor.processBlock (buffer, midi);
                // From 3 s on (well past any release), nothing may sound.
                if (block > 94 + 3 * 94)
                    after = juce::jmax (after, processor.getActiveVoiceCount());
            }
            if (controller == 1 ? after == 0 : after > 0)
                bad.add (juce::String (engine) + " CC" + juce::String (controller) + " (" + juce::String (after) + " voices)");
        }
    check (bad.isEmpty(), "arp, sequencer and spray stop on all-notes-off and all-sound-off (" + bad.joinIntoString (", ") + ")");
}

// A note that starts after the mod wheel, expression or pressure moved sees
// their current values (a voice only hears the controllers that arrive while
// it plays); the MPE master channel bends member notes; poly glide starts
// from the previous note, not from the reused voice's own last pitch.
void runControllerSeedTest()
{
    struct Sound : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override { return true; }
        bool appliesToChannel (int) override { return true; }
    };

    IlanaSynth synth;
    synth.addSound (new Sound());
    for (int i = 0; i < 2; ++i)
        synth.addVoice (new Voice());
    synth.setCurrentPlaybackSampleRate (48000.0);

    const auto setAll = [&] (const std::function<void (VoiceParams&)>& edit)
    {
        VoiceParams p;
        edit (p);
        for (int i = 0; i < synth.getNumVoices(); ++i)
            static_cast<Voice*> (synth.getVoice (i))->setParams (p);
    };
    const auto playing = [&]() -> Voice*
    {
        for (int i = 0; i < synth.getNumVoices(); ++i)
            if (synth.getVoice (i)->isVoiceActive())
                return static_cast<Voice*> (synth.getVoice (i));
        return nullptr;
    };

    setAll ([] (VoiceParams&) {});
    synth.handleController (1, 1, 127);
    synth.handleController (1, 11, 0);
    synth.handleChannelPressure (1, 64);
    synth.noteOn (1, 60, 0.8f);
    if (auto* voice = playing())
        check (std::abs (voice->getModWheel() - 1.0f) < 0.001f && voice->getExpression() < 0.001f
                   && std::abs (voice->getAftertouch() - 64.0f / 127.0f) < 0.001f,
               "a note starting after the wheel, expression and pressure moved sees them");

    synth.allNotesOff (0, false);
    synth.handleController (1, 1, 0);
    synth.noteOn (1, 62, 0.8f);
    if (auto* voice = playing())
        check (voice->getModWheel() == 0.0f, "a reused voice does not keep the old wheel value");

    synth.allNotesOff (0, false);
    setAll ([] (VoiceParams& p) { p.mpe = true; p.pitchBendRange = 48.0f; p.masterBendRange = 2.0f; });
    synth.handlePitchWheel (1, 16383);
    synth.noteOn (2, 64, 0.8f);
    if (auto* voice = playing())
        check (std::abs (voice->getBendSemitones() - 2.0) < 0.01, "MPE master-channel bend reaches a member-channel note");

    synth.allNotesOff (0, false);
    Voice::polyGlideFromLastNote = true; // (off in the product until ilana decides: it changes poly GLIDE presets)
    setAll ([] (VoiceParams& p) { p.glideTime = 0.3f; });
    synth.noteOn (1, 48, 0.8f);
    synth.noteOff (1, 48, 0.0f, true); // still releasing, so the next note takes the other voice
    synth.noteOn (1, 60, 0.8f);
    auto* second = static_cast<Voice*> (synth.getVoice (1));
    check (second->isVoiceActive() && std::abs (second->getCurrentFrequency() - juce::MidiMessage::getMidiNoteInHertz (48)) < 0.01,
           "poly glide starts from the previous note's pitch");
    Voice::polyGlideFromLastNote = false;
}

// State and presets (the state review): what a state leaves behind, what a
// load cancels, what EDITED and undo see.
void runStatePresetTest()
{
    const auto xmlOf = [] (IlanaSynthAudioProcessor& p)
    {
        juce::MemoryBlock block;
        p.getStateInformation (block);
        return std::unique_ptr<juce::XmlElement> (juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize()));
    };
    const auto load = [] (IlanaSynthAudioProcessor& p, const juce::XmlElement& xml, bool flush)
    {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (xml, block);
        p.setStateInformation (block.getData(), (int) block.getSize());
        if (flush)
            p.flushAsyncUpdates();
    };

    IlanaSynthAudioProcessor processor;

    // S8: a state with no learned CCs clears the map.
    {
        auto state = xmlOf (processor);
        state->setAttribute ("midiCcMap", "74=f1_cutoff");
        load (processor, *state, true);
        check (xmlOf (processor)->getStringAttribute ("midiCcMap") == "74=f1_cutoff", "a learned CC map loads");
        state->setAttribute ("midiCcMap", "");
        load (processor, *state, true);
        const auto after = xmlOf (processor);
        check (after->hasAttribute ("midiCcMap") && after->getStringAttribute ("midiCcMap").isEmpty(),
               "a state with no learned CCs clears the map");
    }

    // S2: a remap the patch no longer has is not saved again.
    {
        auto state = xmlOf (processor);
        state->setAttribute ("mod1Remap", "0,1,0;1,0,0");
        load (processor, *state, true);
        check (processor.isModRemapOn (0) && xmlOf (processor)->hasAttribute ("mod1Remap"), "a remap loads");
        processor.loadFactoryPreset (3);
        processor.flushAsyncUpdates();
        check (! xmlOf (processor)->hasAttribute ("mod1Remap"), "a factory preset's save carries no remap of the last state");
    }

    // S9, S10: a drawn LFO shape a state lacks is the default sine, and nan is refused.
    {
        processor.setLfoCustomPoint (0, 3, 0.9f);
        auto state = xmlOf (processor);
        state->removeAttribute ("lfo1Draw");
        load (processor, *state, true);
        const auto sine = (float) std::sin (juce::MathConstants<double>::twoPi * 3.0 / (double) IlanaSynthAudioProcessor::lfoDrawSteps);
        check (std::abs (processor.getLfoCustomPoint (0, 3) - sine) < 1.0e-5f, "a state without a drawn LFO shape gets the default");

        state->setAttribute ("lfo1Draw", "nan,0.5,inf");
        state->setAttribute ("lfo1Curve", "nan,0,0;0,0,0;1,1,0");
        load (processor, *state, true);
        auto finite = std::isfinite (processor.getLfoCustomPoint (0, 0)) && std::isfinite (processor.getLfoCustomPoint (0, 2));
        for (const auto& point : processor.getLfoCurve (0).points)
            finite = finite && std::isfinite (point.x) && std::isfinite (point.y);
        check (finite && processor.getLfoCurve (0).points.size() >= 2 && processor.getLfoCustomPoint (0, 1) == 0.5f,
               "nan in a drawn LFO shape or curve is refused");
    }

    // S1, S3: a file sample survives a load of the same state before the async update;
    // a missing file leaves the slot empty (and the path in the next save).
    {
        const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilana-state-test");
        folder.createDirectory();
        const auto file = folder.getChildFile ("sample.wav");
        file.deleteFile();
        {
            juce::WavAudioFormat format;
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (44100.0)
                                                                                     .withNumChannels (1)
                                                                                     .withBitsPerSample (16));
            if (writer != nullptr)
            {
                juce::AudioBuffer<float> buffer (1, 4410);
                for (int i = 0; i < buffer.getNumSamples(); ++i)
                    buffer.setSample (0, i, 0.5f * std::sin (0.05f * (float) i));
                writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
            }
        }

        check (processor.loadUserSample (1, file), "the test sample loads");
        const auto withSample = xmlOf (processor);
        check (withSample->getStringAttribute ("osc2SamplePath") == file.getFullPathName(), "the sample's path is saved");

        processor.loadFactoryPreset (5);
        load (processor, *withSample, false); // before any async update
        processor.flushAsyncUpdates();
        check (xmlOf (processor)->getStringAttribute ("osc2SamplePath") == file.getFullPathName(),
               "loading a state right after a factory preset keeps its sample");

        auto missing = xmlOf (processor);
        const auto gone = folder.getChildFile ("gone.wav").getFullPathName();
        missing->setAttribute ("osc2SamplePath", gone);
        const auto notices = processor.getTableNoticeVersion();
        load (processor, *missing, true);
        check (processor.getSampleForOsc (1) == nullptr && processor.getTableNoticeVersion() != notices,
               "a missing sample file empties the slot and says so");
        check (xmlOf (processor)->getStringAttribute ("osc2SamplePath") == gone, "the missing sample's path is kept for the next save");

        processor.loadFactoryPreset (5);
        check (! xmlOf (processor)->hasAttribute ("osc2SamplePath"), "a factory preset carries no sample path");
        file.deleteFile();
    }

    // S6: the EDITED hash sees tables, macro names and tuning.
    {
        IlanaSynthAudioProcessor other;
        const auto base = other.getPatchDataHash();
        other.setMacroName (0, "Edited");
        const auto named = other.getPatchDataHash();
        check (named != base, "a macro name is part of the EDITED hash");
        other.setUserTable (2, WavetableDoc::sine());
        const auto tabled = other.getPatchDataHash();
        check (tabled != named, "a patch table is part of the EDITED hash");
        juce::String error;
        if (other.loadTuningScale ("test\n 3\n 9/8\n 5/4\n 2/1\n", error))
            check (other.getPatchDataHash() != tabled, "a tuning is part of the EDITED hash");
    }

    // S5: undoing a factory load puts back the tables, macro names and samples it cleared.
    {
        IlanaSynthAudioProcessor other;
        other.setMacroName (1, "Mine");
        other.setUserTable (4, WavetableDoc::sine());
        other.getUndoManager().clearUndoHistory();
        other.beginEdit ("Load");
        other.loadFactoryPreset (7);
        other.endEdit();
        check (! other.isUserSlotEdited (4), "a factory load resets the patch tables");
        other.getUndoManager().undo();
        check (other.isUserSlotEdited (4) && other.getMacroName (1) == "Mine",
               "undoing a factory load puts back the patch tables and macro names");
    }

    // Loading a preset file inside an edit is one undo step, as a factory preset is: the steps before it stay, and undo
    // and redo give each whole patch back, with the file SAVE writes to. The host's session still starts a new history.
    {
        const juce::TemporaryFile first ("undo-own-a.ilanapreset"), second ("undo-own-b.ilanapreset");
        IlanaSynthAudioProcessor other;
        other.prepareToPlay (48000.0, 256);
        const auto lines = [&other, &xmlOf]
        {
            juce::StringArray params, rest;
            const auto xml = xmlOf (other);
            for (auto* child : xml->getChildWithTagNameIterator ("PARAM"))
                params.add (child->getStringAttribute ("id") + "=" + juce::String (child->getDoubleAttribute ("value"), 3));
            xml->deleteAllChildElementsWithTagName ("PARAM");
            params.sort (false);
            return params.joinIntoString ("\n") + xml->toString();
        };
        const auto firstDifference = [] (const juce::String& a, const juce::String& b)
        {
            const auto x = juce::StringArray::fromLines (a), y = juce::StringArray::fromLines (b);
            for (int i = 0; i < juce::jmax (x.size(), y.size()); ++i)
                if (x[i] != y[i])
                    return x[i].substring (0, 160) + " / " + y[i].substring (0, 160);
            return juce::String();
        };
        const auto names = other.getFactoryPresetNames();
        other.loadFactoryPreset (names.indexOf ("Neuro Wobble"));
        other.setMacroName (1, "Mine");
        other.setUserTable (4, WavetableDoc::sine());
        check (other.savePresetToFile (first.getFile()), "own preset undo: the first file is written");
        other.loadFactoryPreset (names.indexOf ("E.PIANO 1 (ROM1A)"));
        other.switchFxChain();
        check (other.savePresetToFile (second.getFile()), "own preset undo: the second file is written");

        check (other.loadUserPreset (first.getFile()), "own preset undo: the first file loads");
        other.getUndoManager().clearUndoHistory();
        other.performEdit ("Cutoff", [&] { other.apvts.getParameter ("f1_cutoff")->setValueNotifyingHost (0.31f); });
        const auto before = lines();
        other.performEdit ("Load own", [&] { other.loadUserPreset (second.getFile()); });
        const auto after = lines();
        check (before != after && other.getUndoManager().getUndoDescriptions().size() == 2, "own preset undo: a load is one step and keeps the one before");
        other.getUndoManager().undo();
        const auto undone = lines();
        check (undone == before && other.getLoadedPresetFile() == first.getFile(),
               "own preset undo: undo gives the whole patch and its file back " + firstDifference (before, undone));
        other.getUndoManager().redo();
        const auto redone = lines();
        check (redone == after && other.getLoadedPresetFile() == second.getFile(),
               "own preset undo: redo loads it again " + firstDifference (after, redone));
        other.getUndoManager().undo();
        check (other.getUndoManager().canUndo() && other.getUndoManager().undo()
                   && std::abs (other.apvts.getParameter ("f1_cutoff")->getValue() - 0.31f) > 0.001f,
               "own preset undo: the edit before the load can still be undone");

        juce::MemoryBlock session;
        other.getStateInformation (session);
        other.beginEdit ("Open gesture");
        other.setStateInformation (session.getData(), (int) session.getSize());
        other.endEdit();
        check (! other.getUndoManager().canUndo(), "own preset undo: a session from the host starts a new history");
        other.beginEdit ("Open gesture");
        other.restoreWholePatch (other.captureWholePatch());
        other.endEdit();
        check (! other.getUndoManager().canUndo(), "own preset undo: so does an A/B flip");
    }

    // The effects sleep through silence, but not before the longest echo is out: a 1/1 delay at 40 BPM answers a short
    // note 6 s later (they fell asleep after 2 s and the echo never came).
    {
        struct Slow : juce::AudioPlayHead
        {
            juce::Optional<PositionInfo> getPosition() const override
            {
                PositionInfo info;
                info.setBpm (40.0);
                return info;
            }
        } slow;
        IlanaSynthAudioProcessor other;
        other.setPlayHead (&slow);
        other.prepareToPlay (48000.0, 256);
        const auto set = [&other] (const char* id, float value)
        {
            auto* parameter = other.apvts.getParameter (id);
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
        };
        for (int slot = 1; slot <= IlanaSynthAudioProcessor::numFxSlots; ++slot)
            other.assignFxSlot (slot, 0);
        other.assignFxSlot (1, 9); // Delay
        set ("fx_delay_on", 1.0f);
        set ("fx_delay_sync", 1.0f);
        set ("fx_delay_div", 0.0f);
        set ("fx_delay_mix", 0.5f);
        set ("fx_delay_feedback", 0.0f);
        set ("amp_release", 0.01f);
        juce::AudioBuffer<float> buffer (2, 256);
        auto silence = 0.0f, echo = 0.0f;
        for (int i = 0; i < 48000 * 7 / 256; ++i)
        {
            juce::MidiBuffer midi;
            if (i == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 60, 1.0f), 0);
            if (i == 20) midi.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
            buffer.clear();
            other.processBlock (buffer, midi);
            const auto second = (double) i * 256.0 / 48000.0;
            if (second > 3.0 && second < 5.9) silence = juce::jmax (silence, buffer.getMagnitude (0, 256));
            if (second > 5.95) echo = juce::jmax (echo, buffer.getMagnitude (0, 256));
        }
        check (silence < 1.0e-5f && echo > 0.01f, "fx sleep: an echo 6 s after its note is still heard (" + juce::String (echo, 4) + ")");
        other.setPlayHead (nullptr);
    }

    // S4: a bounce that finishes after another patch loaded is dropped.
    {
        IlanaSynthAudioProcessor other;
        other.prepareToPlay (48000.0, 256);
        IlanaSynthAudioProcessor::BounceRequest request;
        request.targetOsc = 3;
        request.holdSeconds = 0.3;
        request.tailSeconds = 0.2;
        check (other.startBounce (request), "the bounce starts");
        other.loadFactoryPreset (7);
        const auto started = juce::Time::getMillisecondCounter();
        while (other.getBounceState() == IlanaSynthAudioProcessor::BounceState::Rendering
               && juce::Time::getMillisecondCounter() - started < 60000)
        {
            juce::Thread::sleep (20);
            other.flushAsyncUpdates();
        }
        check (other.getBounceState() == IlanaSynthAudioProcessor::BounceState::Failed && ! other.isSampleEmbedded (3),
               "a bounce finishing after a patch load is discarded (" + other.getBounceMessage() + ")");
    }

    // S14: a keyboard map loaded before any scale is saved.
    {
        IlanaSynthAudioProcessor other;
        juce::String error;
        const auto ok = other.loadTuningMapping ("12\n0\n127\n60\n69\n440\n12\n0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n", error);
        if (ok)
        {
            const auto state = xmlOf (other);
            auto* tuning = state->getChildByName ("Tuning");
            check (tuning != nullptr && tuning->getStringAttribute ("kbm").isNotEmpty(), "a keyboard map without a scale is saved");
        }
    }
}

// GLIDE takes the knob's time (it took 16 times that until 2026-11): a
// glide's one-pole reaches 1 - 1/e of the way in GLIDE seconds. Old
// patches and the factory recipes load with GLIDE x16, routes into it
// scaled to reach as far, and glide as they did.
double measureGlideTime (float glideTime, double sampleRate, int blockSize)
{
    struct Sound : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override { return true; }
        bool appliesToChannel (int) override { return true; }
    };
    IlanaSynth synth;
    synth.addSound (new Sound());
    synth.addVoice (new Voice());
    synth.setCurrentPlaybackSampleRate (sampleRate);
    VoiceParams params;
    params.glideTime = glideTime;
    auto* voice = static_cast<Voice*> (synth.getVoice (0));
    voice->setParams (params);

    juce::AudioBuffer<float> buffer (2, juce::jmax (16, blockSize));
    juce::MidiBuffer none;
    synth.noteOn (1, 48, 0.8f);
    synth.renderNextBlock (buffer, none, 0, 16);
    synth.noteOff (1, 48, 0.0f, false); // free, still at its pitch: the next note glides from there
    synth.noteOn (1, 60, 0.8f);
    const auto from = juce::MidiMessage::getMidiNoteInHertz (48), to = juce::MidiMessage::getMidiNoteInHertz (60);
    for (int done = 0; done < (int) (sampleRate * 4.0 * glideTime) + blockSize;)
    {
        buffer.clear();
        synth.renderNextBlock (buffer, none, 0, blockSize);
        done += blockSize;
        if ((voice->getCurrentFrequency() - to) / (from - to) <= std::exp (-1.0))
            return done / sampleRate;
    }
    return -1.0;
}

void runGlideTimeTest()
{
    for (const auto glide : { 0.015f, 0.05f, 0.3f })
    {
        const auto measured = measureGlideTime (glide, 48000.0, 16);
        check (std::abs (measured - glide) < 0.05 * glide + 16.0 / 48000.0,
               "GLIDE " + juce::String (glide * 1000.0f) + " ms takes its time (" + juce::String (measured * 1000.0, 1) + " ms)");
    }
    // The same whatever the host's blocks (a MIDI event splits one): each
    // sub-block steps by the samples it runs, not a whole 16.
    const auto reference = measureGlideTime (0.05f, 48000.0, 16);
    for (const auto blockSize : { 1, 7, 24, 512 })
    {
        const auto measured = measureGlideTime (0.05f, 48000.0, blockSize);
        check (std::abs (measured - reference) < 0.02 * reference + (double) blockSize / 48000.0,
               "GLIDE's time does not depend on the block size (" + juce::String (blockSize) + ": " + juce::String (measured * 1000.0, 1)
                   + " ms against " + juce::String (reference * 1000.0, 1) + ")");
    }
}

void runGlideMigrationTest()
{
    const auto near = [] (float a, float b) { return std::abs (a - b) < 1.0e-4f * juce::jmax (1.0f, std::abs (b)); };
    const auto glideDst = (float) Mod::destinationForParamId ("glide");
    const auto cutoffDst = (float) (int) Mod::Destination::Filter1Cutoff;
    {
        std::map<juce::String, float> values { { "glide", 0.002f }, { "mod1_dst", glideDst }, { "mod1_amt", 0.1f },
                                               { "mod2_dst", cutoffDst }, { "mod2_amt", 0.3f } };
        const auto get = [&values] (const juce::String& id, float fallback)
        {
            const auto found = values.find (id);
            return found != values.end() ? found->second : fallback;
        };
        const auto set = [&values] (const juce::String& id, float value) { values[id] = value; };
        check (IlanaSynthAudioProcessor::migrateGlideTime (get, set) == 2 && near (values["glide"], 0.032f)
                   && near (values["mod1_amt"], 0.1f * std::pow (16.0f, 0.13f)) && near (values["mod2_amt"], 0.3f),
               "glide migration: GLIDE x16, a route into it scaled by 16^skew, other routes alone");

        // The route reaches as far in seconds: old base + route, x16, is the new base + route
        // (values that stay under the knob's 2 s once x16).
        IlanaSynthAudioProcessor p;
        auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (p.apvts.getParameter ("glide"));
        const auto oldAt = parameter->convertFrom0to1 (parameter->convertTo0to1 (0.002f) + 0.1f);
        const auto newAt = parameter->convertFrom0to1 (parameter->convertTo0to1 (values["glide"]) + values["mod1_amt"]);
        check (std::abs (newAt - 16.0f * oldAt) < 1.0e-3f * newAt,
               "glide migration: a route into GLIDE reaches 16 times as far (" + juce::String (oldAt, 4) + " -> " + juce::String (newAt, 4) + " s)");

        std::map<juce::String, float> off { { "glide", 0.0005f } }, slow { { "glide", 0.2f } };
        IlanaSynthAudioProcessor::migrateGlideTime ([&off] (const juce::String& id, float f) { return off.count (id) ? off[id] : f; },
                                                    [&off] (const juce::String& id, float v) { off[id] = v; });
        IlanaSynthAudioProcessor::migrateGlideTime ([&slow] (const juce::String& id, float f) { return slow.count (id) ? slow[id] : f; },
                                                    [&slow] (const juce::String& id, float v) { slow[id] = v; });
        check (off["glide"] == 0.0005f && slow["glide"] == 2.0f, "glide migration: 1 ms or less stays off, past 125 ms stops at the knob's 2 s");
    }

    // Through a saved patch: once for a patch from before, never twice.
    IlanaSynthAudioProcessor source;
    auto* glide = dynamic_cast<juce::RangedAudioParameter*> (source.apvts.getParameter ("glide"));
    glide->setValueNotifyingHost (glide->convertTo0to1 (0.01f));
    const auto savedGlide = source.apvts.getRawParameterValue ("glide")->load();
    auto state = source.captureWholePatch();
    IlanaSynthAudioProcessor current;
    current.restoreWholePatch (state);
    check (current.apvts.getRawParameterValue ("glide")->load() == savedGlide, "glide migration: a patch saved since loads as it is");
    state.removeProperty ("glideSchema", nullptr);
    IlanaSynthAudioProcessor old;
    old.restoreWholePatch (state);
    const auto migrated = old.apvts.getRawParameterValue ("glide")->load();
    check (near (migrated, 16.0f * savedGlide), "glide migration: an older patch loads GLIDE x16 (" + juce::String (migrated, 4) + " s)");
    IlanaSynthAudioProcessor again;
    again.restoreWholePatch (old.captureWholePatch());
    check (again.apvts.getRawParameterValue ("glide")->load() == migrated, "glide migration: saved again, not scaled twice");

    // The factory presets: x16 too. Those that hit the knob's end (their
    // glide is shorter than before) are listed.
    juce::StringArray clamped;
    const auto names = old.getFactoryPresetNames();
    for (int index = 0; index < names.size(); ++index)
    {
        old.loadFactoryPreset (index);
        if (old.apvts.getRawParameterValue ("glide")->load() >= 1.999f)
            clamped.add (names[index]);
    }
    std::cout << "  factory presets whose GLIDE stops at 2 s: " << (clamped.isEmpty() ? juce::String ("none") : clamped.joinIntoString (", ")) << std::endl;
}

// A big chord over full voices: the steals past the spares wait for their
// voice's 8 ms fade instead of cutting it dead (a click), then all play.
void runStealPastSparesTest()
{
    struct Sound : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override { return true; }
        bool appliesToChannel (int) override { return true; }
    };
    IlanaSynth synth;
    synth.addSound (new Sound());
    for (int i = 0; i < 40; ++i)
        synth.addVoice (new Voice());
    synth.setSpareVoices (8);
    synth.setVoiceMode (IlanaSynth::Mode::Poly, 32, false);
    synth.setCurrentPlaybackSampleRate (48000.0);
    VoiceParams params;
    for (int i = 0; i < synth.getNumVoices(); ++i)
        static_cast<Voice*> (synth.getVoice (i))->setParams (params);

    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer none;
    for (int note = 30; note < 62; ++note)
        synth.noteOn (1, note, 0.8f);
    synth.renderNextBlock (buffer, none, 0, 512);

    const auto count = [&synth] (bool fading)
    {
        auto n = 0;
        for (int i = 0; i < synth.getNumVoices(); ++i)
            if (const auto* v = static_cast<Voice*> (synth.getVoice (i)); v->isVoiceActive() && v->isFadingOut() == fading)
                ++n;
        return n;
    };
    for (int note = 70; note < 82; ++note) // 12 steals, 8 spares
        synth.noteOn (1, note, 0.8f);
    check (count (true) == 12 && count (false) == 28,
           "a 12-note chord over 32 voices: 12 fade, the 4 past the spares wait (" + juce::String (count (true)) + " fading, "
               + juce::String (count (false)) + " playing)");
    for (int block = 0; block < 4; ++block)
    {
        buffer.clear();
        synth.renderNextBlock (buffer, none, 0, 128);
    }
    auto newNotes = 0;
    for (int i = 0; i < synth.getNumVoices(); ++i)
        if (const auto* v = synth.getVoice (i); v->isVoiceActive() && v->getCurrentlyPlayingNote() >= 70)
            ++newNotes;
    check (newNotes == 12 && count (false) == 32 && count (true) == 0,
           "after the fades every note of the chord plays (" + juce::String (newNotes) + " of 12)");
}

// Knobs the processor sends once a block (FM, ring, cutoff, reso, drive,
// pan) ease across the next block instead of stepping; held still they
// render exactly as before.
void runBlockGlideTest()
{
    struct Sound : public juce::SynthesiserSound
    {
        bool appliesToNote (int) override { return true; }
        bool appliesToChannel (int) override { return true; }
    };
    struct One
    {
        IlanaSynth synth;
        One()
        {
            synth.addSound (new Sound());
            synth.addVoice (new Voice());
            synth.setCurrentPlaybackSampleRate (48000.0);
        }
        Voice& voice() { return *static_cast<Voice*> (synth.getVoice (0)); }
        void render (juce::AudioBuffer<float>& buffer)
        {
            buffer.clear();
            synth.renderNextBlock (buffer, juce::MidiBuffer(), 0, buffer.getNumSamples());
        }
    };

    Wavetable table; // (with no table the oscillator is silent)
    table.buildFromFrames (TableFactory::generate (7));
    VoiceParams params;
    params.oscillators[0].table = &table;
    params.oscillators[0].level = 0.8f;
    params.oscillatorEnabled[2] = false;
    params.oscillators[0].pan = -1.0f;
    params.filter1.cutoffHz = 2000.0f;
    params.fmAmount = 0.2f;

    // Held still: the same samples whether the knobs arrive every block or once.
    {
        One once, every;
        once.voice().setParams (params);
        every.voice().setParams (params);
        once.synth.noteOn (1, 60, 0.8f);
        every.synth.noteOn (1, 60, 0.8f);
        juce::AudioBuffer<float> a (2, 512), b (2, 512);
        auto same = true;
        for (int block = 0; block < 8; ++block)
        {
            every.voice().setParams (params);
            once.render (a);
            every.render (b);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                    same = same && a.getSample (ch, i) == b.getSample (ch, i);
        }
        check (same, "knobs held still render bit for bit the same, sent every block or once");
    }

    // PAN from hard left to hard right between blocks: the left side fades
    // across the block instead of dropping at its start.
    One one;
    one.voice().setParams (params);
    one.synth.noteOn (1, 60, 0.8f);
    juce::AudioBuffer<float> buffer (2, 512);
    for (int block = 0; block < 4; ++block)
        one.render (buffer);
    params.oscillators[0].pan = 1.0f;
    one.voice().setParams (params);
    one.render (buffer);
    auto between = 0;
    for (int window = 0; window < 8; ++window)
    {
        const auto l = buffer.getRMSLevel (0, window * 64, 64), r = buffer.getRMSLevel (1, window * 64, 64);
        const auto share = l / juce::jmax (1.0e-9f, l + r);
        if (share > 0.1f && share < 0.9f)
            ++between;
    }
    check (between >= 3, "a PAN change eases across the block (" + juce::String (between) + " of 8 windows between the sides)");
}

// Blind spots: factory presets that routed neither the mod wheel nor
// aftertouch get one route each by category (applyDefaultExpression). They
// must not move the sound at wheel and pressure 0: the preset renders bit for
// bit as it does with those routes taken out again.
void runDefaultExpressionTest()
{
    fixedRandomSeeds() = true;
    struct Restore { ~Restore() { fixedRandomSeeds() = false; } } restore;
    using S = Mod::Source;
    const auto expressive = [] (const Mod::Slot& slot)
    {
        return slot.source == S::ModWheel || slot.aux == S::ModWheel || slot.source == S::Aftertouch || slot.aux == S::Aftertouch;
    };

    for (const auto* name : { "Ring Lead", "Comb Choir", "Quad Mod Pluck", "Toy Piano", "Rip Bass", "Ring Drone" })
    {
        const auto render = [name, &expressive] (bool strip, int& routes)
        {
            IlanaSynthAudioProcessor processor;
            processor.setNonRealtime (true);
            processor.prepareToPlay (48000.0, 256);
            processor.loadFactoryPreset (processor.getFactoryPresetNames().indexOf (name));
            routes = 0;
            for (int i = 0; i < Mod::maxSlots; ++i)
                if (expressive (processor.readModSlot (i)))
                {
                    ++routes;
                    if (strip)
                        processor.clearModSlot (i);
                }
            processor.panic();
            processor.releaseResources();
            processor.prepareToPlay (48000.0, 256);
            std::vector<float> out;
            juce::AudioBuffer<float> buffer (2, 256);
            for (int block = 0; block < 200; ++block)
            {
                buffer.clear();
                juce::MidiBuffer midi;
                if (block == 0)
                    for (const auto note : { 48, 60, 64 })
                        midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
                if (block == 120)
                    for (const auto note : { 48, 60, 64 })
                        midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
                processor.processBlock (buffer, midi);
                for (int c = 0; c < 2; ++c)
                    out.insert (out.end(), buffer.getReadPointer (c), buffer.getReadPointer (c) + 256);
            }
            return out;
        };
        auto routes = 0, stripped = 0;
        const auto loaded = render (false, routes);
        const auto without = render (true, stripped);
        check (routes > 0, juce::String (name) + " gets a mod wheel or aftertouch route");
        check (loaded == without, juce::String (name) + ": its wheel and aftertouch routes are silent at 0");
    }
}

// The builder's macro() reaches macros 5-8 (their own Macro 5..8 sources):
// Hexagon Choir Pad names and routes all eight.
void runEightMacroPresetTest()
{
    IlanaSynthAudioProcessor processor;
    processor.loadFactoryPreset (processor.getFactoryPresetNames().indexOf ("Hexagon Choir Pad"));
    for (int macro = 4; macro < Mod::numMacros; ++macro)
    {
        auto routed = false;
        for (int i = 0; i < Mod::maxSlots; ++i)
            routed = routed || processor.readModSlot (i).source == Mod::macroSourceFor (macro);
        check (processor.getMacroName (macro).isNotEmpty() && routed,
               "Hexagon Choir Pad names and routes macro " + juce::String (macro + 1));
    }
}

void runTests()
{
    timedRun ("Polish::runDefaultExpressionTest", [] { runDefaultExpressionTest(); });
    timedRun ("Polish::runEightMacroPresetTest", [] { runEightMacroPresetTest(); });
    timedRun ("Polish::runControllerSeedTest", [] { runControllerSeedTest(); });
    timedRun ("Polish::runTransportStopTest", [] { runTransportStopTest(); });
    timedRun ("Polish::runVoicesEndTest", [] { runVoicesEndTest(); });
    timedRun ("Polish::runTuningAcrossRatesTest", [] { runTuningAcrossRatesTest(); });
    timedRun ("Polish::runStateRoundTripTest", [] { runStateRoundTripTest(); });
    timedRun ("Polish::runStateFuzzTest", [] { runStateFuzzTest(); });
    timedRun ("Polish::runUnreadableStateTest", [] { runUnreadableStateTest(); });
    timedRun ("Polish::runNanParameterTest", [] { runNanParameterTest(); });
    timedRun ("Polish::runConcurrencyTest", [] { runConcurrencyTest(); });
    timedRun ("Polish::runMonoTest", [] { runMonoTest(); });
    timedRun ("Polish::runHostEdgeTest", [] { runHostEdgeTest(); });
    timedRun ("Polish::runContinuousTest", [] { runContinuousTest(); });
    timedRun ("Polish::runRepeatableLoadTest", [] { runRepeatableLoadTest(); });
    timedRun ("Polish::runPatchCutTest", [] { runPatchCutTest(); });
    timedRun ("Polish::runOversamplingKeysTest", [] { runOversamplingKeysTest(); });
    timedRun ("Polish::runStatePresetTest", [] { runStatePresetTest(); });
    timedRun ("Polish::runRedundantKnobsMigrationTest", [] { runRedundantKnobsMigrationTest(); });
    timedRun ("Polish::runModDepthRangeTest", [] { runModDepthRangeTest(); });
    timedRun ("Polish::runFilterEnvVelocityTest", [] { runFilterEnvVelocityTest(); });
    timedRun ("Polish::runGlideTimeTest", [] { runGlideTimeTest(); });
    timedRun ("Polish::runStealPastSparesTest", [] { runStealPastSparesTest(); });
    timedRun ("Polish::runBlockGlideTest", [] { runBlockGlideTest(); });
    timedRun ("Polish::runGlideMigrationTest", [] { runGlideMigrationTest(); });
}
} // namespace Polish

void runPolishTests()
{
    Polish::runTests();
}
