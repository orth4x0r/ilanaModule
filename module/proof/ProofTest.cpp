// ilanaModule step 0 host test: drives the proof plugin's processor the way a
// host does and checks the three step 0 behaviours plus the compile swap.
//   ilanaModuleProofTest [screenshot.png]
#include "ProofEditor.h"
#include "ProofProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace
{
int failures = 0;
void check (bool ok, const juce::String& what)
{
    std::printf ("%s  %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}

struct Run
{
    float mainPeak = 0, out2Peak = 0;
    int midiOut = 0;
};

Run play (ProofProcessor& p, int blocks, juce::MidiBuffer first = {})
{
    Run r;
    juce::AudioBuffer<float> buf (4, 256);
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer midi;
        if (b == 0) midi = first;
        p.processBlock (buf, midi);
        r.mainPeak = juce::jmax (r.mainPeak, buf.getMagnitude (0, 0, 256));
        r.out2Peak = juce::jmax (r.out2Peak, buf.getMagnitude (2, 0, 256));
        r.midiOut += midi.getNumEvents();
    }
    return r;
}

bool waitFor (std::function<bool()> cond, ProofProcessor& p, int ms = 5000)
{
    for (int t = 0; t < ms; t += 10)
    {
        if (cond()) return true;
        play (p, 1); // keep the audio side taking swaps
        juce::Thread::sleep (10);
    }
    return cond();
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    ProofProcessor p;
    check (p.getBusCount (false) == 2 && p.isOut2Active(), "two stereo outputs (main + OUT 2)");
    p.enableAllBuses();
    p.setRateAndBufferSizeDetails (48000.0, 256);
    check (p.getTotalNumOutputChannels() == 4 && p.isOut2Active(), "host layout: 4 output channels, OUT 2 on");
    p.prepareToPlay (48000.0, 256);

    check (waitFor ([&] { return p.getStatus().llvmMs > 0; }, p), "default patch: interpreter then LLVM compiled");
    auto s = p.getStatus();
    std::printf ("      interpreter %.2f ms, LLVM %.2f ms\n", s.interpMs, s.llvmMs);
    check (waitFor ([&] { return p.getStatus().identityDone; }, p), "identity check ran");
    s = p.getStatus();
    check (s.identityDb < -120.0, "interpreter and LLVM sound the same (" + juce::String (s.identityDb, 1) + " dB)");

    juce::MidiBuffer on;
    on.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
    auto r = play (p, 40, on);
    check (r.mainPeak > 0.01f, "a held note sounds on the main out (peak " + juce::String (r.mainPeak, 3) + ")");
    check (r.out2Peak > 0.01f, "OUT 2 carries the modulator (peak " + juce::String (r.out2Peak, 3) + ")");
    check (r.midiOut >= 1, "MIDI echo goes out (" + juce::String (r.midiOut) + " events)");

    // Recompile while the note is held: the note must keep sounding.
    const int before = p.getStatus().compiles;
    p.compile (juce::String (ilanamodule::defaultPatch()).replace ("0.9997", "0.9998"));
    check (waitFor ([&] { auto st = p.getStatus(); return st.compiles > before && st.llvmMs > 0; }, p), "recompile while playing");
    r = play (p, 20);
    check (r.mainPeak > 0.01f, "held note still sounds after the swap (peak " + juce::String (r.mainPeak, 3) + ")");

    // A broken patch reports an error and keeps the last good one playing.
    p.compile ("process = this is not faust;");
    check (waitFor ([&] { return p.getStatus().error.isNotEmpty(); }, p), "broken patch reports an error");
    r = play (p, 20);
    check (r.mainPeak > 0.01f, "last good patch keeps playing after an error");

    // Generator: MIDI out with no input.
    juce::MidiBuffer off;
    off.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
    play (p, 1, off);
    p.params.getParameter ("echo")->setValueNotifyingHost (0.0f);
    p.params.getParameter ("gen")->setValueNotifyingHost (1.0f);
    r = play (p, 200); // ~1 s at 48 kHz: 120 BPM eighths -> about 4 notes
    check (r.midiOut >= 4, "generator sends notes with no input (" + juce::String (r.midiOut) + " events)");

    // State round trip keeps the patch text.
    p.compile (ilanamodule::defaultPatch());
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    ProofProcessor q;
    q.setStateInformation (mb.getData(), (int) mb.getSize());
    check (q.getPatchCode().contains ("proof-fm"), "patch text saved with the session");

    // Several instances compiling at once (one Live set, many tracks).
    {
        std::vector<std::unique_ptr<ProofProcessor>> many;
        for (int i = 0; i < 6; ++i)
        {
            many.push_back (std::make_unique<ProofProcessor>());
            many.back()->enableAllBuses();
            many.back()->setRateAndBufferSizeDetails (48000.0, 256);
            many.back()->prepareToPlay (48000.0, 256);
        }
        for (int round = 0; round < 3; ++round)
            for (int i = 0; i < 6; ++i)
                many[(size_t) i]->compile (juce::String (ilanamodule::defaultPatch()).replace ("0.995)", "0.99" + juce::String (i) + juce::String (round) + ")"));
        bool allDone = true;
        for (auto& m : many)
            allDone = allDone && waitFor ([&] { auto st = m->getStatus(); return st.compiles >= 1 && st.llvmMs > 0 && st.error.isEmpty(); }, *m, 10000);
        check (allDone, "6 instances compiling at the same time");
    }

    if (argc > 1)
    {
        waitFor ([&] { return p.getStatus().identityDone; }, p);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        ed->setSize (980, 640);
        juce::Thread::sleep (300);
        for (int i = 0; i < 5; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (img, os);
        std::printf ("wrote %s\n", f.getFullPathName().toRawUTF8());
    }
    std::printf ("\n%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
