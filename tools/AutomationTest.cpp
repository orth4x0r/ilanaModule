// Dev tool: what a host's automation does to every knob. A lane is played the way a
// VST3 host sends it (one value a block, on the audio thread) while a note is held,
// and the sound is checked for steps at the block edges ("zipper"), for clicks when a
// switch flips, and for values that are not finite.
//   ilanaAutomationTest <group|all> [part] [parts] [minimum score, default 10]
// Groups: warp, spectral, osc, filter, strings, sample, fx, voice, more. part/parts splits the
// work over several processes. ILANA_AUTO_ONLY="text" keeps the lanes whose name has it.
//
// score: how much sharper (third difference, dB) the samples at a block edge are than the
// ones inside a block, minus the same for the patch with the knob standing still.
// level: that excess against the sound itself, dB (under about -80 nobody hears it).
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <cstdio>
#include <functional>
#include <thread>
#include "PluginProcessor.h"

namespace
{
using Settings = std::vector<std::pair<juce::String, float>>;
constexpr int block = 512;
constexpr double rate = 48000.0;
constexpr int warmBlocks = 40, sweepBlocks = 110;

struct Scenario
{
    juce::String name;
    Settings settings;
    std::function<bool (const juce::String&)> lanes;
};

struct Result
{
    std::vector<float> sound;
    bool finite = true;
};

juce::RangedAudioParameter* find (IlanaSynthAudioProcessor& p, const juce::String& id) { return p.apvts.getParameter (id); }

Result render (IlanaSynthAudioProcessor& p, const Scenario& s, const juce::String& lane, bool toggles)
{
    p.loadFactoryPreset (0);
    for (auto* q : p.getParameters())
        q->setValueNotifyingHost (q->getDefaultValue());
    for (const auto& [id, value] : s.settings)
    {
        if (id.startsWith ("fx_slot") && id.length() == 8) // (with its own ON switch, as the rack's menu sets it)
            p.assignFxSlot (id.getTrailingIntValue(), (int) value);
        if (auto* q = find (p, id))
            q->setValueNotifyingHost (q->convertTo0to1 (value));
        else
            std::printf ("no parameter %s\n", id.toRawUTF8());
    }
    p.runAsyncUpdateForTest();
    p.setNonRealtime (true);
    p.prepareToPlay (rate, block);
    Result out;
    std::thread audio ([&]
    {
        auto* q = lane.isEmpty() ? nullptr : find (p, lane);
        juce::AudioBuffer<float> buffer (2, block);
        for (int b = 0; b < warmBlocks + sweepBlocks; ++b)
        {
            juce::MidiBuffer midi;
            if (b == 2)
            {
                midi.addEvent (juce::MidiMessage::noteOn (1, 45, (juce::uint8) 100), 0);
                midi.addEvent (juce::MidiMessage::noteOn (1, 52, (juce::uint8) 90), 0);
            }
            if (q != nullptr)
            {
                const auto t = juce::jlimit (0.0f, 1.0f, (float) (b - warmBlocks) / (float) (sweepBlocks - 1));
                q->setValueNotifyingHost (toggles ? ((b / 20) % 2 == 0 ? 0.0f : 1.0f) : t);
            }
            buffer.clear();
            p.processBlock (buffer, midi);
            for (int i = 0; i < block; ++i)
            {
                const auto x = buffer.getSample (0, i);
                out.finite = out.finite && std::isfinite (x) && std::isfinite (buffer.getSample (1, i));
                if (b >= warmBlocks)
                    out.sound.push_back (x);
            }
        }
    });
    audio.join();
    return out;
}

double third (const std::vector<float>& x, size_t i) { return (double) x[i] - 3.0 * x[i - 1] + 3.0 * x[i - 2] - x[i - 3]; }

struct Edges { double ratio = 0.0, level = -200.0; };
Edges edgesOf (const std::vector<float>& x)
{
    // Per block edge against its own neighbourhood, so a sound that changes does not count;
    // the median of the worst quarter, so neither does one odd sample.
    std::vector<double> ratios, levels;
    for (size_t at = block; at + block < x.size(); at += block)
    {
        double edge = 0.0, inside = 1.0e-20, power = 1.0e-12;
        for (size_t i = at; i < at + 4; ++i) edge += third (x, i) * third (x, i);
        for (size_t i = at - 128; i < at + 128; ++i)
        {
            if (i < at - 1 || i >= at + 5) inside += third (x, i) * third (x, i);
            power += x[i] * x[i];
        }
        edge /= 4.0; inside /= 250.0; power /= 256.0;
        ratios.push_back (10.0 * std::log10 ((edge + 1.0e-16) / (inside + 1.0e-16)));
        levels.push_back (10.0 * std::log10 (juce::jmax (1.0e-20, edge - inside) / power));
    }
    std::sort (ratios.begin(), ratios.end());
    std::sort (levels.begin(), levels.end());
    return { ratios[ratios.size() * 7 / 8], levels[levels.size() * 7 / 8] };
}

double difference (const std::vector<float>& a, const std::vector<float>& b)
{
    double d = 0.0, s = 1.0e-12;
    for (size_t i = 0; i < juce::jmin (a.size(), b.size()); ++i) { d += (a[i] - b[i]) * (a[i] - b[i]); s += a[i] * a[i]; }
    return 10.0 * std::log10 (d / s + 1.0e-20);
}

std::vector<Scenario> scenariosFor (const juce::String& group, IlanaSynthAudioProcessor& p)
{
    std::vector<Scenario> all;
    const Settings plain { { "osc1_on", 1 }, { "osc1_table", 8 }, { "osc1_frame", 0 }, { "osc2_on", 0 }, { "sub_on", 0 }, { "f1_cutoff", 20000 }, { "f1_reso", 0 },
                           { "f1_drive", 1 }, { "amp_sustain", 1 } };
    const auto with = [&] (const Settings& more) { auto s = plain; s.insert (s.end(), more.begin(), more.end()); return s; };
    const auto choices = [&] (const char* id) { auto* c = dynamic_cast<juce::AudioParameterChoice*> (find (p, id)); return c != nullptr ? c->choices : juce::StringArray(); };
    const auto is = [&] (const juce::String& g) { return group == "all" || group == g; };
    const auto exactly = [] (juce::StringArray ids) { return [ids] (const juce::String& id) { return ids.contains (id); }; };

    if (is ("warp"))
    {
        const auto names = choices ("osc1_warp");
        for (int m = 1; m < names.size(); ++m)
            all.push_back ({ "WARP " + names[m], with ({ { "osc2_on", 1 }, { "osc2_level", 0.3f }, { "osc2_table", 8 }, { "osc2_semi", 7 }, { "osc1_warp", (float) m } }),
                             exactly ({ "osc1_warp_amt" }) });
        const auto second = choices ("osc1_warp2");
        for (int m = 1; m < second.size(); ++m)
            all.push_back ({ "WARP 2 " + second[m], with ({ { "osc2_on", 1 }, { "osc2_level", 0.3f }, { "osc2_table", 8 }, { "osc2_semi", 7 }, { "osc1_warp2", (float) m } }),
                             exactly ({ "osc1_warp2_amt" }) });
        for (int m : { 1, 2, 6, 11 })
            all.push_back ({ "WARP unison " + names[m], with ({ { "osc1_unison", 6 }, { "osc1_warp", (float) m }, { "osc1_warp_amt", 0.4f }, { "osc1_table", 2 }, { "osc1_frame", 0.5f } }),
                             exactly ({ "osc1_warp_amt", "osc1_uni_warp", "osc1_uni_frame", "osc1_uni_blend", "osc1_detune", "osc1_spread", "osc1_frame" }) });
    }
    if (is ("spectral"))
    {
        const auto names = choices ("osc1_spectral");
        for (int m = 0; m < names.size(); ++m)
            for (int blend = 0; blend < 3; ++blend)
                all.push_back ({ "SPECTRAL " + names[m] + " blend " + juce::String (blend), with ({ { "osc1_table", 2 }, { "osc1_frame", 0.5f }, { "osc1_spectral", (float) m }, { "osc1_frame_blend", (float) blend } }),
                                 exactly (m == 0 ? juce::StringArray { "osc1_frame" } : juce::StringArray { "osc1_spectral_amt", "osc1_frame" }) });
    }
    if (is ("osc"))
    {
        all.push_back ({ "OSC plain", with ({ { "osc2_on", 1 }, { "osc2_table", 8 }, { "sub_on", 1 }, { "sub_table", 8 }, { "osc4_on", 1 }, { "osc4_table", 8 }, { "subosc_on", 1 }, { "noise_on", 0 } }),
                         [] (const juce::String& id) { return ((id.startsWith ("osc") || id.startsWith ("sub")) && ! id.contains ("warp") && ! id.contains ("string") && ! id.contains ("sample") && ! id.contains ("grain"))
                                                                || id.startsWith ("fm_") || id.startsWith ("ring_mod") || id.startsWith ("hard_sync") || id.startsWith ("drift") || id.startsWith ("tune") || id.startsWith ("fm"); } });
        for (int mode = 1; mode < 3; ++mode)
            all.push_back ({ "OSC fm mode " + juce::String (mode), with ({ { "osc2_on", 1 }, { "osc2_table", 8 }, { "sub_on", 1 }, { "sub_table", 8 }, { "fm_mode", (float) mode } }),
                             [] (const juce::String& id) { return id.startsWith ("fm"); } });
        all.push_back ({ "OSC sub and noise", with ({ { "osc1_level", 0 }, { "subosc_on", 1 }, { "subosc_level", 0.8f }, { "noise_on", 0 } }), [] (const juce::String& id) { return id.startsWith ("sub") || id.startsWith ("noise"); } });
    }
    if (is ("filter"))
    {
        const auto names = choices ("f1_type");
        for (int m = 0; m < names.size(); ++m)
            all.push_back ({ "FILTER " + names[m], with ({ { "f1_type", (float) m }, { "f1_cutoff", 900 }, { "f1_reso", 0.4f } }),
                             [] (const juce::String& id) { return id.startsWith ("f1_") && id != "f1_env"; } });
        all.push_back ({ "FILTER 2", with ({ { "f2_on", 1 }, { "f2_cutoff", 900 }, { "filters_parallel", 1 } }),
                         [] (const juce::String& id) { return id.startsWith ("f2_") || id.startsWith ("filter"); } });
        all.push_back ({ "WEST", with ({ { "west_on", 1 } }), [] (const juce::String& id) { return id.startsWith ("west"); } });
    }
    if (is ("strings"))
    {
        const auto names = choices ("osc1_excite");
        for (int m = 0; m < names.size(); ++m)
            all.push_back ({ "STRING " + names[m], with ({ { "osc1_mode", 1 }, { "osc1_excite", (float) m } }),
                             [m] (const juce::String& id) { return (id.startsWith ("osc1_") && ! id.contains ("warp") && ! id.contains ("sample") && ! id.contains ("grain") && ! id.contains ("uni"))
                                                                   || (m == 0 && (id.startsWith ("body") || id.startsWith ("sym"))); } });
    }
    if (is ("sample"))
        for (int mode : { 2, 3 })
            all.push_back ({ mode == 2 ? "SAMPLE" : "GRAINS", with ({ { "osc1_mode", (float) mode }, { "osc1_sample_factory", 3 }, { "osc1_sample_loop", 1 } }),
                             [] (const juce::String& id) { return id.startsWith ("osc1_") && ! id.contains ("warp") && ! id.contains ("string") && ! id.contains ("uni"); } });
    if (is ("fx"))
    {
        const auto names = choices ("fx_slot1");
        for (int m = 1; m < names.size(); ++m)
            all.push_back ({ "FX " + names[m], with ({ { "fx_slot1", (float) m } }),
                             [] (const juce::String& id) { return id.startsWith ("fx_") && (! id.startsWith ("fx_slot") || id.startsWith ("fx_slot1_")) && ! id.startsWith ("fx_gate_step") && ! id.startsWith ("fx_taps_step"); } });
    }
    if (is ("voice"))
        all.push_back ({ "VOICE", with ({ { "vec_on", 1 }, { "osc2_on", 1 }, { "osc2_table", 8 } }),
                         [] (const juce::String& id) { return ! (id.startsWith ("osc") || id.startsWith ("sub") || id.startsWith ("fx_") || id.startsWith ("f1_") || id.startsWith ("mod") || id.startsWith ("lfo")
                                                                || id.startsWith ("env") || id.startsWith ("pseq") || id.startsWith ("spray") || id.startsWith ("cable") || id.startsWith ("west") || id.startsWith ("fm")); } });
    if (is ("more"))
    {
        const auto starts = [] (juce::StringArray prefixes)
        {
            return [prefixes] (const juce::String& id) { for (const auto& x : prefixes) if (id.startsWith (x)) return true; return false; };
        };
        const auto bodies = choices ("body_type");
        for (int k = 0; k < bodies.size(); ++k)
        {
            all.push_back ({ "BODY " + bodies[k], with ({ { "res_on", 1 }, { "body_type", (float) k } }), starts ({ "res_", "body_", "amp_" }) });
            all.push_back ({ "BODY string " + bodies[k], with ({ { "res_on", 1 }, { "body_type", (float) k }, { "osc1_mode", 1 }, { "body_coupling_mode", 2 }, { "body_coupling", 0.5f } }), starts ({ "res_", "body_" }) });
        }
        const auto boards = choices ("sb_model");
        for (int k = 0; k < boards.size(); ++k)
            all.push_back ({ "SOUNDBOARD " + boards[k], with ({ { "sb_on", 1 }, { "sb_model", (float) k } }), starts ({ "sb_" }) });
        all.push_back ({ "SYMPATHETIC", with ({ { "sym_on", 1 }, { "sym_amount", 0.6f } }), starts ({ "sym_" }) });
        all.push_back ({ "PARALLEL RACK", with ({ { "fx_routing", 1 }, { "fx_slot1", 7 }, { "fx_slot2", 1 }, { "fx_slot3", 29 } }), starts ({ "fx_slot" }) });
        for (int band = 1; band < 4; ++band)
            all.push_back ({ "BAND " + juce::String (band), with ({ { "fx_slot1", 7 }, { "fx_slot1_band", (float) band } }), starts ({ "fx_slot1", "fx_split" }) });
        all.push_back ({ "TAPS", with ({ { "fx_slot1", 9 }, { "fx_taps_on", 1 } }), starts ({ "fx_taps_mix", "fx_taps_on", "fx_delay" }) });
        const auto reverbs = choices ("fx_reverb_type");
        for (int k = 0; k < reverbs.size(); ++k)
            all.push_back ({ "REVERB " + reverbs[k], with ({ { "fx_slot1", 13 }, { "fx_reverb_type", (float) k } }), starts ({ "fx_reverb" }) });
        for (int serial = 0; serial < 2; ++serial)
            all.push_back ({ serial ? "TWO FILTERS serial" : "TWO FILTERS parallel", with ({ { "f2_on", 1 }, { "f2_cutoff", 2500 }, { "f1_cutoff", 900 }, { "filters_parallel", serial ? 0.0f : 1.0f } }), starts ({ "f1_", "f2_", "filter" }) });
        all.push_back ({ "WARP both", with ({ { "osc1_warp", 1 }, { "osc1_warp2", 6 }, { "osc1_warp_amt", 0.3f }, { "osc1_warp2_amt", 0.3f }, { "osc1_unison", 4 } }), starts ({ "osc1_" }) });
    }
    if (group == "menus")
    {
        all.push_back ({ "MENUS plain", with ({ { "osc2_on", 1 }, { "osc2_table", 8 }, { "f1_cutoff", 1500 } }), {} });
        all.push_back ({ "MENUS body", with ({ { "res_on", 1 }, { "west_on", 1 }, { "sb_on", 1 } }), {} });
        all.push_back ({ "MENUS string", with ({ { "osc1_mode", 1 } }), {} });
        for (int type : { 2, 9, 13, 30 })
            all.push_back ({ "MENUS fx " + juce::String (type), with ({ { "fx_slot1", (float) type } }), {} });
    }
    return all;
}
}

// The same patch in other conditions. "blocks": blocks of 64 and 441 samples against 512 (a
// sound must not depend on the buffer). "live": not offline, blocks paced, against offline (the
// second half, once its background builds are in). "modes": each WARP picked from its menu while
// a note plays, and put back: the sharpest third difference at the switch against elsewhere.
std::vector<float> renderStill (IlanaSynthAudioProcessor& p, const Settings& settings, int size, bool offline, const std::function<void (int)>& beforeBlock = {})
{
    p.loadFactoryPreset (0);
    for (auto* q : p.getParameters())
        q->setValueNotifyingHost (q->getDefaultValue());
    for (const auto& [id, value] : settings)
    {
        if (id.startsWith ("fx_slot") && id.length() == 8)
            p.assignFxSlot (id.getTrailingIntValue(), (int) value);
        if (auto* q = find (p, id))
            q->setValueNotifyingHost (q->convertTo0to1 (value));
        else
            std::printf ("no parameter %s\n", id.toRawUTF8());
    }
    p.runAsyncUpdateForTest();
    p.setNonRealtime (! offline ? false : true);
    p.prepareToPlay (rate, size);
    const int total = 48000, first = 882 * 2;
    std::vector<float> out;
    for (int at = 0, b = 0; at < total; at += size, ++b)
    {
        if (beforeBlock)
            beforeBlock (b);
        std::thread audio ([&]
        {
            juce::AudioBuffer<float> buffer (2, size);
            buffer.clear();
            juce::MidiBuffer midi;
            if (first >= at && first < at + size)
            {
                midi.addEvent (juce::MidiMessage::noteOn (1, 45, (juce::uint8) 100), first - at);
                midi.addEvent (juce::MidiMessage::noteOn (1, 52, (juce::uint8) 90), first - at);
            }
            p.processBlock (buffer, midi);
            for (int i = 0; i < size; ++i)
            {
                out.push_back (buffer.getSample (0, i));
                out.push_back (buffer.getSample (1, i));
            }
        });
        audio.join();
        if (! offline)
            juce::Thread::sleep (3);
    }
    return out;
}

double apart (const std::vector<float>& a, const std::vector<float>& b, size_t from)
{
    double d = 0.0, s = 1.0e-9;
    for (size_t i = from; i < juce::jmin (a.size(), b.size()); ++i)
    {
        d += (a[i] - b[i]) * (a[i] - b[i]);
        s += a[i] * a[i];
    }
    return 10.0 * std::log10 (d / s + 1.0e-20);
}

int conditions (const juce::String& which, IlanaSynthAudioProcessor& p, const juce::String& group, int part, int parts, double least)
{
    int job = 0;
    for (const auto& s : scenariosFor (group, p))
        for (int variant = 0; variant < 2; ++variant)
        {
            if (job++ % parts != part)
                continue;
            auto settings = s.settings;
            // (Variant 1: LFO 1 sweeps the amount.)
            for (const char* id : { "osc1_warp_amt", "osc1_warp2_amt", "osc1_spectral_amt" })
                settings.push_back ({ id, variant == 0 ? 0.6f : 0.3f });
            if (variant == 1)
            {
                const auto spectral = s.name.startsWith ("SPECTRAL");
                const auto second = s.name.startsWith ("WARP 2");
                const auto* to = dynamic_cast<juce::AudioParameterChoice*> (find (p, "mod1_dst"));
                const auto want = spectral ? "Osc 1 Spectral" : second ? "Osc 1 Warp 2" : "Osc 1 Warp";
                int destination = to->choices.indexOf (want, true);
                if (destination < 0) for (int i = 0; i < to->choices.size(); ++i) if (to->choices[i].containsIgnoreCase (spectral ? "spec" : second ? "warp 2" : "warp")) { destination = i; break; }
                if (job <= 2) std::printf ("route to %s\n", to->choices[destination].toRawUTF8());
                settings.push_back ({ "mod1_src", 1 });
                settings.push_back ({ "mod1_dst", (float) destination });
                settings.push_back ({ "mod1_amt", 0.5f });
            }
            const auto name = s.name + (variant == 0 ? "" : " + LFO");
            if (which == "blocks")
            {
                const auto a = renderStill (p, settings, 512, true);
                for (int size : { 64, 441 })
                {
                    const auto d = apart (a, renderStill (p, settings, size, true), 0);
                    if (d > least) std::printf ("%6.1f\tblocks of %d\t%s\n", d, size, name.toRawUTF8());
                }
            }
            else if (which == "live")
            {
                const auto d = apart (renderStill (p, settings, 512, true), renderStill (p, settings, 512, false), 48000);
                if (d > least) std::printf ("%6.1f\tlive\t%s\n", d, name.toRawUTF8());
            }
            else if (which == "menus")
            {
                // Every menu of the patch's own section, to each of its items and back.
                if (variant == 1)
                    continue;
                for (auto* raw : p.getParameters())
                {
                    auto* q = dynamic_cast<juce::RangedAudioParameter*> (raw);
                    auto* menu = dynamic_cast<juce::AudioParameterChoice*> (raw);
                    if (q == nullptr || (menu == nullptr && ! q->paramID.endsWith ("_table")))
                        continue;
                    const auto& id = q->paramID;
                    if (! (id.startsWith ("osc1_") || id.startsWith ("f1_") || id.startsWith ("f2_") || id.startsWith ("fm_") || id.startsWith ("body_") || id.startsWith ("west_") || id.startsWith ("sb_")
                           || (id.startsWith ("fx_") && ! id.startsWith ("fx_slot"))))
                        continue;
                    if (! id.contains (juce::SystemStats::getEnvironmentVariable ("ILANA_AUTO_ONLY", "")))
                        continue;
                    const auto items = menu != nullptr ? juce::jmin (12, menu->choices.size()) : 6;
                    auto worst = -200.0, worstAt = 0.0; auto worstItem = 0;
                    const auto home = q->convertTo0to1 ([&] { for (const auto& [i, v] : settings) if (i == id) return v; return q->convertFrom0to1 (q->getDefaultValue()); }());
                    for (int item = 0; item < items; ++item)
                    {
                        const auto there = q->convertTo0to1 ((float) item);
                        if (there == home) continue;
                        const auto out = renderStill (p, settings, 512, true, [&] (int b) { if (b >= 30) q->setValueNotifyingHost ((b / 10) % 2 == 1 ? there : home); });
                        if (const auto path = juce::SystemStats::getEnvironmentVariable ("ILANA_AUTO_DUMP", ""); path.isNotEmpty()) // raw 32-bit floats, stereo
                            juce::File (path).getChildFile (id + " " + juce::String (item) + ".f32").replaceWithData (out.data(), out.size() * sizeof (float));
                        double at = 0.0, away = 1.0e-9;
                        for (size_t i = 30 * 1024 + 6; i < out.size(); i += 2)
                        {
                            const auto t = (double) std::abs (out[i] - 3.0 * out[i - 2] + 3.0 * out[i - 4] - out[i - 6]);
                            auto& side = (i / 1024) % 10 < 2 ? at : away;
                            side = juce::jmax (side, t);
                        }
                        const auto score = 20.0 * std::log10 (at / away);
                        if (at > 0.02 && score > worst) { worst = score; worstAt = at; worstItem = item; }
                    }
                    if (worst > least) std::printf ("%6.1f\t%6.1f\tpicking %s %s\t%s\n", worst, 20.0 * std::log10 (worstAt), id.toRawUTF8(), menu != nullptr ? menu->choices[worstItem].toRawUTF8() : juce::String (worstItem).toRawUTF8(), name.toRawUTF8());
                    std::fflush (stdout);
                }
            }
            else if (which == "modes" && variant == 0)
            {
                for (const char* id : { "osc1_warp", "osc1_warp2", "osc1_spectral", "osc1_frame_blend", "osc1_warp_env" })
                {
                    auto* q = find (p, id);
                    if (q == nullptr) continue;
                    const auto there = q->convertTo0to1 ([&] { for (const auto& [i, v] : settings) if (i == id) return v; return 0.0f; }());
                    if (there == 0.0f) continue;
                    const auto out = renderStill (p, settings, 512, true, [&] (int b) { if (b >= 30) q->setValueNotifyingHost ((b / 10) % 2 == 1 ? 0.0f : there); });
                    double at = 0.0, away = 1.0e-9;
                    for (size_t i = 30 * 1024 + 6; i < out.size(); i += 2)
                    {
                        const auto t = std::abs (out[i] - 3.0 * out[i - 2] + 3.0 * out[i - 4] - out[i - 6]);
                        auto& which2 = (i / 1024) % 10 == 0 ? at : away;
                        which2 = juce::jmax (which2, (double) t);
                    }
                    const auto score = 20.0 * std::log10 (at / away);
                    if (score > least && at > 0.001) std::printf ("%6.1f\t%6.1f\tswitching %s\t%s\n", score, 20.0 * std::log10 (at), id, name.toRawUTF8());
                }
            }
            std::fflush (stdout);
        }
    std::printf ("CONDITIONS DONE\n");
    return 0;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const juce::String group = argc > 1 ? argv[1] : "all";
    const int part = argc > 2 ? atoi (argv[2]) : 0, parts = argc > 3 ? atoi (argv[3]) : 1;
    const double least = argc > 4 ? atof (argv[4]) : 10.0;
    const auto only = juce::SystemStats::getEnvironmentVariable ("ILANA_AUTO_ONLY", "");
    fixedRandomSeeds() = true;
    IlanaSynthAudioProcessor p;
    if (const auto which = juce::SystemStats::getEnvironmentVariable ("ILANA_AUTO_CONDITION", ""); which.isNotEmpty())
        return conditions (which, p, group, part, parts, least);
    int played = 0, heard = 0, bad = 0, job = 0;

    for (const auto& s : scenariosFor (group, p))
    {
        if (job++ % parts != part)
            continue;
        std::vector<float> still;
        Edges stillEdges;
        for (auto* raw : p.getParameters())
        {
            auto* q = dynamic_cast<juce::RangedAudioParameter*> (raw);
            if (q == nullptr || ! q->isAutomatable() || ! s.lanes (q->paramID) || ! (s.name + " " + q->paramID).contains (only))
                continue;
            if (still.empty())
            {
                auto r = render (p, s, {}, false);
                still = std::move (r.sound);
                stillEdges = edgesOf (still);
            }
            const auto toggles = dynamic_cast<juce::AudioParameterBool*> (raw) != nullptr;
            const auto id = q->paramID;
            const auto r = render (p, s, id, toggles);
            ++played;
            const auto change = difference (still, r.sound);
            if (const auto path = juce::SystemStats::getEnvironmentVariable ("ILANA_AUTO_DUMP", ""); path.isNotEmpty()) // raw 32-bit floats
                juce::File (path).getChildFile (s.name + " " + id + ".f32").replaceWithData (r.sound.data(), r.sound.size() * sizeof (float));
            if (! r.finite) { ++bad; std::printf ("NOT FINITE\t%s\t%s\n", s.name.toRawUTF8(), id.toRawUTF8()); }
            if (change < -90.0)
                continue;
            ++heard;
            auto peak = 0.0f;
            for (auto x : r.sound) peak = juce::jmax (peak, std::abs (x));
            if (toggles)
            {
                // The sharpest sample at a flip against the sharpest anywhere else.
                double at = 0.0, away = 1.0e-9;
                for (size_t i = 3; i < r.sound.size(); ++i)
                {
                    const auto b = (int) i / block + warmBlocks;
                    (b % 20 == 0 ? at : away) = juce::jmax (b % 20 == 0 ? at : away, std::abs (third (r.sound, i)));
                }
                const auto score = 20.0 * std::log10 (at / away), level = 20.0 * std::log10 (at + 1.0e-10);
                if (score > least && level > -60.0)
                    std::printf ("%5.1f\t%6.1f\tflip\tpeak %.2f\t%s\t%s\n", score, level, peak, s.name.toRawUTF8(), id.toRawUTF8());
                continue;
            }
            const auto e = edgesOf (r.sound);
            const auto score = e.ratio - juce::jmax (0.0, stillEdges.ratio);
            if ((score > least && e.level > -90.0) || peak > 4.0f)
                std::printf ("%5.1f\t%6.1f\tlane\tpeak %.2f\t%s\t%s\n", score, e.level, peak, s.name.toRawUTF8(), id.toRawUTF8());
        }
        std::fflush (stdout);
    }
    std::printf ("AUTOMATION DONE: %d lanes, %d heard, %d not finite\n", played, heard, bad);
    return bad > 0 ? 1 : 0;
}
