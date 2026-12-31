// Dev tool: what a host's Freeze / Export does to ilanaModule (see ilanaSynth's
// tools/FreezeTest.cpp): each factory patch live, then offline on another thread.
//   ilanaModuleFreezeTest [first] [last] [instances] [offlineSeconds]
#include "ModuleProcessor.h"
#include "PresetLibrary.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>

static double rssMb() { std::ifstream f ("/proc/self/statm"); long a = 0, b = 0; f >> a >> b; return b * 4096.0 / 1048576.0; }

static void play (ilm::ModuleProcessor& p, int block, double rate, double seconds, bool paced, std::atomic<double>& slowest, std::atomic<int>& bad)
{
    juce::AudioBuffer<float> buf (juce::jmax (2, p.getTotalNumInputChannels(), p.getTotalNumOutputChannels()), block);
    const int total = (int) (rate * seconds);
    int next = 0, k = 0; std::vector<int> held;
    for (int pos = 0; pos < total; pos += block)
    {
        juce::MidiBuffer midi;
        if (pos >= next)
        {
            for (int n : held) midi.addEvent (juce::MidiMessage::noteOff (1, n), 0);
            held.clear();
            for (int n : { 36, 48, 55, 60, 64, 67 }) { held.push_back (n + (k % 5)); midi.addEvent (juce::MidiMessage::noteOn (1, n + (k % 5), (juce::uint8) (60 + 7 * (k % 9))), 0); }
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
    const int count = (int) arg (3, 1); const double seconds = arg (4, 4);
    std::vector<std::unique_ptr<ilm::ModuleProcessor>> ps;
    for (int i = 0; i < count; ++i) ps.push_back (std::make_unique<ilm::ModuleProcessor>());
    const auto& lib = ilm::PresetLibrary::factory();
    const int first = (int) arg (1, 0), last = juce::jmin ((int) lib.size() - 1, (int) arg (2, 100000));
    for (int n = first; n <= last; ++n)
    {
        ilm::Patch patch; std::string error;
        const auto own = juce::SystemStats::getEnvironmentVariable ("ILM_FREEZE_PATCH", ""); // (a patch file in place of the factory's)
        if (own.isNotEmpty() ? ! ilm::Patch::fromJson (juce::File (own).loadFileAsString().toStdString(), patch, error) : ! ilm::PresetLibrary::loadFactory (n, patch, error)) { std::printf ("%d load failed %s\n", n, error.c_str()); continue; }
        for (auto& p : ps) if (! p->applyPatch (patch, &error)) std::printf ("patch refused: %s\n", error.c_str());
        juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
        const auto before = rssMb(); double top = before;
        std::atomic<double> slow { 0 }; std::atomic<int> bad { 0 }, running { count };
        std::vector<std::thread> ts;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < count; ++i)
            ts.emplace_back ([&, i] {
                auto& p = *ps[(size_t) i];
                p.setNonRealtime (false); p.prepareToPlay (48000.0, 480);
                play (p, 480, 48000.0, juce::SystemStats::getEnvironmentVariable ("ILM_FREEZE_LIVE", "0.15").getDoubleValue(), true, slow, bad);
                p.releaseResources(); p.setNonRealtime (true); slow = 0;
                const double rate = n % 2 ? 44100.0 : 48000.0; const int block = n % 3 ? 512 : 2048;
                p.prepareToPlay (rate, block);
                play (p, block, rate, seconds, false, slow, bad);
                p.releaseResources();
                --running;
            });
        while (running > 0) { juce::MessageManager::getInstance()->runDispatchLoopUntil (3); top = juce::jmax (top, rssMb()); }
        for (auto& t : ts) t.join();
        std::printf ("%d\t%s\t%.0f\t%.0f\t%.0f ms\tslowest %.0f ms\tbad %d\n", n, lib[(size_t) n].name.toRawUTF8(), before, top - before,
                     juce::Time::getMillisecondCounterHiRes() - t0, slow.load(), bad.load());
        std::fflush (stdout);
    }
    std::puts ("FREEZE DONE");
    return 0;
}
