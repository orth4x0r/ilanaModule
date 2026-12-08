// Dev tool for the Vital preset import (src/vitalimport): converts .vital
// files and renders them the way Vital's headless renderer does
// (SynthBase::renderAudioToFile: 44.1 kHz, velocity 0.7, the notes held for
// LENGTH seconds, then 0.3 x LENGTH of release), for the A/B scoring in
// tools/vital_ab.py.
//
//   ilanaVitalImport convert <in.vital> <out.ilanapreset>
//   ilanaVitalImport render  <list file> <out folder> [notes, e.g. 60 or 48,55,60] [length]
//
//   ilanaVitalImport phrases <list file> <out folder>
//
// .SerumPreset files work the same as .vital files everywhere (the Serum 2
// import, src/serumimport). phrases renders what ilanaRefHost --presets
// renders of the original synth (48 kHz, 480-sample blocks): N/note.wav (the
// home note at velocity 100, held 2 s, 3.5 s long) and N/chord.wav (home,
// +4, +7, +12 at 90), N counting the list's lines from 0; a line is
// "<path>|<home note>" (home 60 when left out). tools/serum_ab.py scores them.
//
// The list file holds one .vital path per line; render writes
// <out folder>/<line number>.wav and <line number>.txt (the import notes).
// ILANA_VITAL_ROUNDTRIP=1 renders each through a saved .ilanapreset loaded
// by a fresh processor instead (what a user gets from the import).

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>
#include <cstdlib>
#include <iostream>

#include "PluginProcessor.h"

namespace
{
constexpr double sampleRate = 44100.0;
constexpr int blockSize = 64;

juce::AudioBuffer<float> render (IlanaSynthAudioProcessor& processor, const std::vector<int>& notes, double length)
{
    processor.panic();
    processor.releaseResources();
    processor.prepareToPlay (sampleRate, blockSize);

    // Vital renders one second before the notes (free LFOs run on).
    const auto pre = ((int) sampleRate / blockSize) * blockSize;
    const auto on = (int) (length * sampleRate);
    const auto total = on + (int) (length * sampleRate * 0.3);
    juce::AudioBuffer<float> out (2, total);
    juce::AudioBuffer<float> buffer (2, blockSize);
    for (int s = -pre; s < total; s += blockSize)
    {
        buffer.clear();
        juce::MidiBuffer midi;
        if (s == 0)
            for (auto note : notes)
                midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 89), 0);
        if (on > s && on <= s + blockSize)
            for (auto note : notes)
                midi.addEvent (juce::MidiMessage::noteOff (1, note), juce::jmin (blockSize - 1, on - s));
        processor.processBlock (buffer, midi);
        if (s >= 0)
            for (int c = 0; c < 2; ++c)
                out.copyFrom (c, s, buffer, c, 0, juce::jmin (blockSize, total - s));
    }
    return out;
}

bool loadAny (IlanaSynthAudioProcessor& processor, const juce::File& file, juce::StringArray& notes)
{
    return file.hasFileExtension ("SerumPreset") ? processor.loadSerumPreset (file, notes) : processor.loadVitalPreset (file, notes);
}

// ilanaRefHost's phrases: events (on, off seconds; note; velocity) at 48 kHz.
struct Event { double on, off; int note, velocity; };
juce::AudioBuffer<float> play (IlanaSynthAudioProcessor& processor, const std::vector<Event>& events, double seconds)
{
    constexpr double rate = 48000.0;
    constexpr int block = 480;
    processor.panic();
    processor.releaseResources();
    processor.prepareToPlay (rate, block);
    const auto blocks = (int) std::ceil (seconds * rate / block);
    juce::AudioBuffer<float> out (2, blocks * block), buffer (2, block);
    for (int b = 0; b < blocks; ++b)
    {
        buffer.clear();
        juce::MidiBuffer midi;
        const auto start = b * block;
        for (const auto& e : events)
        {
            const auto on = (int) std::llround (e.on * rate), off = (int) std::llround (e.off * rate);
            if (on >= start && on < start + block) midi.addEvent (juce::MidiMessage::noteOn (1, e.note, (juce::uint8) e.velocity), on - start);
            if (off >= start && off < start + block) midi.addEvent (juce::MidiMessage::noteOff (1, e.note), off - start);
        }
        processor.processBlock (buffer, midi);
        for (int c = 0; c < 2; ++c)
            out.copyFrom (c, start, buffer, c, 0, block);
    }
    return out;
}

void write (const juce::File& file, const juce::AudioBuffer<float>& audio)
{
    file.deleteFile();
    juce::WavAudioFormat format;
    std::unique_ptr<juce::AudioFormatWriter> writer (format.createWriterFor (new juce::FileOutputStream (file), sampleRate, 2, 24, {}, 0));
    if (writer != nullptr)
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    if (argc < 4)
    {
        std::cerr << "usage: ilanaVitalImport convert <in.vital> <out.ilanapreset>\n"
                     "       ilanaVitalImport render <list file> <out folder> [notes] [length]\n";
        return 1;
    }
    const juce::String mode (argv[1]);
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    auto processor = std::make_unique<IlanaSynthAudioProcessor>();
    processor->setNonRealtime (true);
    processor->prepareToPlay (sampleRate, blockSize);

    if (mode == "convert")
    {
        juce::StringArray notes;
        const auto ok = loadAny (*processor, cwd.getChildFile (argv[2]), notes);
        for (const auto& n : notes)
            std::cout << "  " << n << "\n";
        const auto saved = ok && processor->savePresetToFile (cwd.getChildFile (argv[3]));
        // Leave without static teardown: a background table builder may still
        // be running (the known exit-time crash, HANDOFF).
        std::cout << std::flush;
        std::_Exit (saved ? 0 : 1);
    }

    if (mode == "phrases")
    {
        juce::StringArray lines;
        cwd.getChildFile (argv[2]).readLines (lines);
        const auto folder = cwd.getChildFile (argv[3]);
        int index = -1;
        for (const auto& line : lines)
        {
            if (line.trim().isEmpty())
                continue;
            ++index;
            const auto file = cwd.getChildFile (line.upToFirstOccurrenceOf ("|", false, false).trim());
            const auto home = line.contains ("|") ? line.fromFirstOccurrenceOf ("|", false, false).getIntValue() : 60;
            juce::StringArray importNotes;
            if (! loadAny (*processor, file, importNotes))
            {
                std::cout << index << " FAILED " << line << "\n";
                continue;
            }
            const auto out = folder.getChildFile (juce::String (index));
            out.createDirectory();
            juce::WavAudioFormat format;
            auto put = [&] (const char* name, const juce::AudioBuffer<float>& audio)
            {
                const auto f = out.getChildFile (name);
                f.deleteFile();
                std::unique_ptr<juce::AudioFormatWriter> w (format.createWriterFor (new juce::FileOutputStream (f), 48000.0, 2, 24, {}, 0));
                if (w != nullptr) w->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
            };
            put ("note.wav", play (*processor, { { 0.0, 2.0, home, 100 } }, 3.5));
            put ("chord.wav", play (*processor, { { 0.0, 2.0, home, 90 }, { 0.0, 2.0, home + 4, 90 }, { 0.0, 2.0, home + 7, 90 }, { 0.0, 2.0, home + 12, 90 } }, 3.5));
            out.getChildFile ("notes.txt").replaceWithText (file.getFileName() + "\n" + importNotes.joinIntoString ("\n") + "\n");
            std::cout << index << " " << file.getFileName() << "\n" << std::flush;
        }
        std::_Exit (0);
    }

    if (mode == "render")
    {
        juce::StringArray lines;
        cwd.getChildFile (argv[2]).readLines (lines);
        const auto folder = cwd.getChildFile (argv[3]);
        folder.createDirectory();
        std::vector<int> notes;
        for (const auto& n : juce::StringArray::fromTokens (argc > 4 ? juce::String (argv[4]) : juce::String ("60"), ",", ""))
            notes.push_back (n.getIntValue());
        const auto length = argc > 5 ? juce::String (argv[5]).getDoubleValue() : 2.0;
        int index = 0;
        for (const auto& line : lines)
        {
            if (line.trim().isEmpty())
                continue;
            ++index;
            juce::StringArray importNotes;
            const auto file = cwd.getChildFile (line.trim());
            if (! loadAny (*processor, file, importNotes))
            {
                std::cout << index << " FAILED " << line << "\n";
                continue;
            }
            // ILANA_VITAL_ROUNDTRIP=1: render what a saved preset brings back
            // (a fresh processor loads the .ilanapreset the import writes).
            if (juce::SystemStats::getEnvironmentVariable ("ILANA_VITAL_ROUNDTRIP", "").isNotEmpty())
            {
                const auto saved = folder.getChildFile (juce::String (index) + ".ilanapreset");
                processor->savePresetToFile (saved);
                auto fresh = std::make_unique<IlanaSynthAudioProcessor>();
                fresh->setNonRealtime (true);
                fresh->prepareToPlay (sampleRate, blockSize);
                fresh->loadPresetFromFile (saved);
                write (folder.getChildFile (juce::String (index) + ".wav"), render (*fresh, notes, length));
            }
            else
                write (folder.getChildFile (juce::String (index) + ".wav"), render (*processor, notes, length));
            folder.getChildFile (juce::String (index) + ".txt").replaceWithText (line + "\n" + importNotes.joinIntoString ("\n") + "\n");
            std::cout << index << " " << file.getFileName() << "\n" << std::flush;
        }
        std::_Exit (0);
    }
    return 1;
}
