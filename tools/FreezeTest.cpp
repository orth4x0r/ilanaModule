// Dev tool: what a host's Freeze / Export does to the plugin. Each preset is
// played live for a moment, then switched to offline (setNonRealtime, a new
// prepareToPlay at another block size / rate) and rendered as fast as it goes on
// another thread, then switched back. Reports peak memory growth and the slowest block.
//   ilanaFreezeTest [first] [last] [instances] [offlineSeconds] [filter: "spectral" keeps presets that move SPEC AMT]
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>
#include <unistd.h>
#include "PluginProcessor.h"

namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }
static void pump (int ms)
{
    const auto end = juce::Time::getMillisecondCounterHiRes() + ms;
    while (juce::Time::getMillisecondCounterHiRes() < end)
        if (! juce::detail::dispatchNextMessageOnSystemQueue (true)) juce::Thread::sleep (1);
}

static double rssMb()
{
    std::ifstream f ("/proc/self/statm"); long a = 0, b = 0; f >> a >> b; return b * 4096.0 / 1048576.0;
}
static void play (IlanaSynthAudioProcessor& p, int block, double rate, double seconds, bool paced, std::atomic<double>& slowest, std::atomic<int>& bad)
{
    juce::AudioBuffer<float> buf (2, block);
    const int total = (int) (rate * seconds);
    int next = 0, k = 0; std::vector<int> held;
    for (int pos = 0; pos < total; pos += block)
    {
        juce::MidiBuffer midi;
        if (pos >= next)
        {
            for (int n : held) midi.addEvent (juce::MidiMessage::noteOff (1, n), 0);
            held.clear();
            for (int n : { 36, 48, 55, 60, 64, 67, 71, 74 }) { held.push_back (n + (k % 5)); midi.addEvent (juce::MidiMessage::noteOn (1, n + (k % 5), (juce::uint8) (60 + 7 * (k % 9))), 0); }
            ++k; next += (int) (rate * 0.45);
        }
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        buf.clear();
        p.processBlock (buf, midi);
        const auto dt = juce::Time::getMillisecondCounterHiRes() - t0;
        if (dt > slowest.load()) slowest = dt;
        if (! std::isfinite (buf.getMagnitude (0, block))) ++bad;
        if (paced) juce::Thread::sleep ((int) (1000.0 * block / rate));
    }
}
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto arg = [&] (int i, double d) { return argc > i ? atof (argv[i]) : d; };
    const int count = (int) arg (3, 1); const double seconds = arg (4, 6);
    const bool spectralOnly = argc > 5 && juce::String (argv[5]) == "spectral";
    std::vector<std::unique_ptr<IlanaSynthAudioProcessor>> ps;
    for (int i = 0; i < count; ++i) ps.push_back (std::make_unique<IlanaSynthAudioProcessor>());
    const auto names = ps[0]->getFactoryPresetNames();
    const int first = (int) arg (1, 0), last = juce::jmin ((int) names.size() - 1, (int) arg (2, 100000));
    for (int n = first; n <= last; ++n)
    {
        for (auto& p : ps) p->loadFactoryPreset (n);
        // ILANA_FREEZE_SPECTRAL="oscs mode blend source": SPEC AMT of the first oscs swept by a route.
        if (const auto words = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("ILANA_FREEZE_SPECTRAL", ""), false); words.size() >= 4)
            for (auto& p : ps)
            {
                const auto set = [&] (const juce::String& id, float v) {
                    for (auto* q : p->getParameters())
                        if (auto* w = dynamic_cast<juce::RangedAudioParameter*> (q); w != nullptr && w->paramID == id) { w->setValueNotifyingHost (w->convertTo0to1 (v)); return; }
                    std::printf ("no %s\n", id.toRawUTF8());
                };
                for (int o = 0; o < words[0].getIntValue(); ++o)
                {
                    const juce::String osc = o == 0 ? "osc1" : o == 1 ? "osc2" : "sub", m = "mod" + juce::String (o + 1);
                    set (osc + "_on", 1); set (osc + "_mode", 0); set (osc + "_spectral", (float) words[1].getIntValue()); set (osc + "_spectral_amt", 0.0f);
                    set (osc + "_frame_blend", (float) words[2].getIntValue());
                    set (m + "_src", (float) words[3].getIntValue()); set (m + "_dst", (float) Mod::destinationForParamId (osc + "_spectral_amt")); set (m + "_amt", 1.0f);
                }
                set ("lfo1_retrig", 0.0f); set ("amp_release", 1.5f);
            }
        if (spectralOnly)
        {
            bool uses = false;
            for (auto* q : ps[0]->getParameters())
                if (auto* w = dynamic_cast<juce::AudioProcessorParameterWithID*> (q))
                    if (w->paramID.contains ("spectral") && ! w->paramID.contains ("am") && q->getValue() > 0.0f) uses = true;
            if (! uses) continue;
        }
        pump (5);
        const auto before = rssMb(); double top = before;
        std::atomic<double> slow { 0 }; std::atomic<int> bad { 0 }, running { count };
        std::vector<std::thread> ts;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < count; ++i)
            ts.emplace_back ([&, i] {
                auto& p = *ps[(size_t) i];
                p.setNonRealtime (false); p.prepareToPlay (48000.0, 480);
                play (p, 480, 48000.0, 0.15, true, slow, bad);
                p.releaseResources(); p.setNonRealtime (true); slow = 0;
                const double rate = n % 2 ? 44100.0 : 48000.0; const int block = n % 3 ? 512 : 2048;
                p.prepareToPlay (rate, block);
                play (p, block, rate, seconds, false, slow, bad);
                p.releaseResources();
                --running;
            });
        while (running > 0) { pump (3); top = juce::jmax (top, rssMb()); }
        for (auto& t : ts) t.join();
        std::printf ("%d\t%s\t%.0f\t%.0f\t%.0f ms\tslowest %.0f ms\tbad %d\n", n, names[n].toRawUTF8(), before, top - before,
                     juce::Time::getMillisecondCounterHiRes() - t0, slow.load(), bad.load());
        std::fflush (stdout);
    }
    std::puts ("FREEZE DONE");
    return 0;
}
