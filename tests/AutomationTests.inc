// Automation and menu picks under a held note (2027-01-01): a moved knob glides
// over the block, a flipped switch and a picked item do not click, offline as
// live. Included by TableTest.cpp; ILANA_TEST_ONLY=automation runs only these.
// (tools/AutomationTest.cpp sweeps every knob the same way.)

void runAutomationTests()
{
    fixedRandomSeeds() = true;
    struct Restore { ~Restore() { fixedRandomSeeds() = false; } } restore;
    using Settings = std::vector<std::pair<const char*, float>>;
    constexpr int block = 512, warm = 30, blocks = 70;

    // One note on a smooth sine-like table, one knob moved by move (block -> 0..1), on the
    // audio thread as a host does it, or on this one as a menu does.
    const auto render = [] (const Settings& settings, const char* id, bool fromHost, const std::function<float (int)>& move, int size = block)
    {
        IlanaSynthAudioProcessor p;
        p.loadFactoryPreset (0);
        for (auto* q : p.getParameters())
            q->setValueNotifyingHost (q->getDefaultValue());
        const auto set = [&p] (const char* name, float value)
        {
            if (juce::String (name) == "fx_slot1")
                p.assignFxSlot (1, (int) value);
            auto* q = p.apvts.getParameter (name);
            if (q == nullptr)
                check (false, juce::String ("automation: there is no knob ") + name);
            if (q != nullptr)
                q->setValueNotifyingHost (q->convertTo0to1 (value));
        };
        for (const auto& [name, value] : Settings { { "osc1_on", 1 }, { "osc1_table", 8 }, { "osc1_frame", 0 }, { "osc2_on", 0 }, { "sub_on", 0 },
                                                    { "f1_cutoff", 20000 }, { "f1_reso", 0 }, { "f1_drive", 1 }, { "amp_sustain", 1 } })
            set (name, value);
        for (const auto& [name, value] : settings)
            set (name, value);
        p.runAsyncUpdateForTest();
        p.setNonRealtime (true);
        p.prepareToPlay (48000.0, size);
        auto* q = p.apvts.getParameter (id);
        std::vector<float> out;
        for (int b = 0; b < blocks; ++b)
        {
            if (! fromHost && b >= warm)
                q->setValueNotifyingHost (move (b));
            std::thread audio ([&]
            {
                if (fromHost)
                    q->setValueNotifyingHost (move (b));
                juce::AudioBuffer<float> buffer (2, size);
                buffer.clear();
                juce::MidiBuffer midi;
                if (b == 1)
                    midi.addEvent (juce::MidiMessage::noteOn (1, 45, (juce::uint8) 100), 0);
                p.processBlock (buffer, midi);
                if (b >= warm)
                    out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + size);
            });
            audio.join();
        }
        return out;
    };
    const auto third = [] (const std::vector<float>& x, size_t i)
    { return std::abs ((double) x[i] - 3.0 * x[i - 1] + 3.0 * x[i - 2] - x[i - 3]); };

    // Knobs: the samples at the block edges are no sharper than the ones inside.
    const auto edge = [&third] (const std::vector<float>& x)
    {
        std::vector<double> ratios;
        for (size_t at = block; at + block < x.size(); at += block)
        {
            double here = 0.0, around = 1.0e-9;
            for (size_t i = at; i < at + 4; ++i)
                here = juce::jmax (here, third (x, i));
            for (size_t i = at - 200; i < at + 200; ++i)
                if (i < at - 1 || i >= at + 5)
                    around = juce::jmax (around, third (x, i));
            ratios.push_back (here / around);
        }
        std::sort (ratios.begin(), ratios.end());
        return ratios[ratios.size() * 3 / 4];
    };
    const auto ramp = [] (int b) { return juce::jlimit (0.0f, 1.0f, (float) (b - warm) / (float) (blocks - warm - 1)); };
    struct Lane { const char* id; Settings settings; };
    for (const auto& lane : { Lane { "osc1_warp_amt", { { "osc1_warp", 9 } } }, Lane { "osc1_warp2_amt", { { "osc1_warp2", 9 } } },
                              Lane { "f1_morph", { { "f1_type", 20 }, { "f1_cutoff", 900 } } }, Lane { "amp_sustain", {} },
                              Lane { "fx_awmod_p2", { { "fx_slot1", 37 } } }, Lane { "fx_eq_high_gain", { { "fx_slot1", 29 } } },
                              Lane { "sb_mix", { { "sb_on", 1 } } }, Lane { "res_offset", { { "res_on", 1 } } } })
    {
        const auto worst = edge (render (lane.settings, lane.id, true, ramp));
        check (worst < 2.0, juce::String ("automation: ") + lane.id + " glides over the block (edge " + juce::String (worst, 2) + ")");
    }

    // Switches and menus: nothing at the flip sharper than a soft edge.
    const auto sharpest = [&third] (const std::vector<float>& x)
    {
        auto most = 0.0;
        for (size_t i = 3; i < x.size(); ++i)
            most = juce::jmax (most, third (x, i));
        return most;
    };
    const auto flips = [] (int b) { return (b / 10) % 2 == 0 ? 0.0f : 1.0f; };
    for (const auto& lane : { Lane { "fx_slot1_bypass", { { "fx_slot1", 7 } } }, Lane { "fx_slot1_bypass", { { "fx_slot1", 2 }, { "fx_drive_amount", 8 } } },
                              Lane { "fx_slot1_solo", { { "fx_slot1", 7 }, { "fx_slot1_mix", 0.3f } } }, Lane { "fx_drive_on", { { "fx_slot1", 2 }, { "fx_drive_amount", 8 } } },
                              Lane { "fx_chorus_on", { { "fx_slot1", 7 } } }, Lane { "sb_on", {} }, Lane { "west_on", {} }, Lane { "res_on", {} }, Lane { "osc1_out", {} } })
    {
        const auto worst = sharpest (render (lane.settings, lane.id, true, flips));
        check (worst < 0.02, juce::String ("automation: ") + lane.id + " flips without a click (" + juce::String (worst, 4) + ")");
    }
    // (A block shorter than the fades: the switch is over before they are.)
    for (const auto& lane : { Lane { "fx_chorus_on", { { "fx_slot1", 7 } } }, Lane { "fx_phaser_on", { { "fx_slot1", 6 } } } })
    {
        const auto worst = sharpest (render (lane.settings, lane.id, true, flips, 64));
        check (worst < 0.02, juce::String ("automation: ") + lane.id + " flips without a click at 64 samples (" + juce::String (worst, 4) + ")");
    }
    for (const auto& lane : { Lane { "osc1_warp", {} }, Lane { "osc1_warp2", {} }, Lane { "f1_type", { { "f1_cutoff", 1500 } } }, Lane { "osc1_route", { { "f1_cutoff", 1500 } } } })
    {
        IlanaSynthAudioProcessor p;
        const auto item = p.apvts.getParameter (lane.id)->convertTo0to1 (juce::String (lane.id).contains ("warp") ? 11.0f : 1.0f);
        auto settings = lane.settings;
        settings.push_back ({ "osc1_warp_amt", 0.6f });
        settings.push_back ({ "osc1_warp2_amt", 0.6f });
        const auto before = sharpest (render (settings, lane.id, false, [] (int) { return 0.0f; }));
        const auto picked = render (settings, lane.id, false, [&] (int b) { return (b / 10) % 2 == 0 ? 0.0f : item; });
        // (Only the samples around the pick: the picked sound may be sharp itself.)
        auto worst = 0.0;
        for (size_t at = 10 * block; at + 8 < picked.size(); at += 10 * block)
            for (size_t i = at; i < at + 6; ++i)
                worst = juce::jmax (worst, third (picked, i));
        check (worst < before + 0.02, juce::String ("automation: picking from ") + lane.id + " does not click (" + juce::String (worst, 4) + ")");
    }

    // A Freeze right after an edit: a lane that returns to a value the edit
    // passed through is not taken for the host's echo (ParameterEchoGuard).
    {
        IlanaSynthAudioProcessor p;
        p.setNonRealtime (true);
        auto* q = p.apvts.getParameter ("f1_cutoff");
        q->setValueNotifyingHost (0.2f);
        q->setValueNotifyingHost (0.8f);
        std::thread ([&] { q->setValueNotifyingHost (0.2f); }).join();
        check (std::abs (q->getValue() - 0.2f) < 0.001f, "automation: a freeze started right after an edit plays the lane");
    }
}
