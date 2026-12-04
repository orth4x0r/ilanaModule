// K4: a Modal Engine body from a sound (src/processor/ModalFromSound.*).
// A sound made of known decaying modes gives those modes back (pitch, level,
// ring time); a part from a WAV file is a body the engine plays; silence,
// noise and a too-short sound are refused with a reason. Included by
// TableTest.cpp; ILANA_TEST_ONLY=k4 runs only these. ILANA_K4_SOUND=<file>
// prints the modes found in that file (a look at a real recording).

#include "processor/ModalFromSound.h"

namespace ModalFromSoundLab
{
constexpr double rate = 48000.0;

struct Known { double hz; float db; float ring; };

// The modes struck at once (each from its own phase), a little noise under them.
inline std::vector<float> strike (const std::vector<Known>& modes, double seconds, float noiseDb, double leadIn = 0.0)
{
    std::vector<float> out ((size_t) ((seconds + leadIn) * rate), 0.0f);
    juce::Random random (17);
    const auto noise = std::pow (10.0f, noiseDb / 20.0f);
    for (auto& v : out)
        v = noise * (random.nextFloat() * 2.0f - 1.0f);
    const auto start = (size_t) (leadIn * rate);
    for (size_t m = 0; m < modes.size(); ++m)
    {
        const auto amp = 0.3 * std::pow (10.0, modes[m].db / 20.0);
        const auto tau = modes[m].ring / 6.9078;
        const auto phase = 0.7 * (double) m;
        for (size_t i = start; i < out.size(); ++i)
        {
            const auto t = (double) (i - start) / rate;
            out[i] += (float) (amp * std::exp (-t / tau) * std::sin (6.283185307179586 * modes[m].hz * t + phase));
        }
    }
    return out;
}

inline const ModalMode* nearest (const ModalPart& part, double hz)
{
    const ModalMode* best = nullptr;
    for (const auto& mode : part.modes)
        if (best == nullptr || std::abs (std::log (mode.freq / hz)) < std::abs (std::log (best->freq / hz)))
            best = &mode;
    return best;
}
} // namespace ModalFromSoundLab

void runModalFromSoundTests()
{
    using namespace ModalFromSoundLab;
    std::cout << "--- K4: a body from a sound ---" << std::endl;

    // A body-like set: low air and wood modes (some close together, some quick), bright plate modes up top.
    const std::vector<Known> known {
        { 98.0, -6.0f, 0.9f }, { 186.5, 0.0f, 0.45f }, { 205.0, -8.0f, 0.3f }, { 287.0, -4.0f, 0.12f },
        { 440.0, -10.0f, 0.6f }, { 803.0, -3.0f, 0.2f }, { 1210.0, -14.0f, 0.08f }, { 2350.0, -9.0f, 0.15f },
        { 3900.0, -18.0f, 0.05f }, { 6100.0, -20.0f, 1.8f },
    };
    const auto sound = strike (known, 3.0, -80.0f, 0.2);
    juce::String error;
    const auto part = ModalFromSound::analyse (sound.data(), (int) sound.size(), rate, "Test Box", error);
    check (part.has_value(), "k4: a struck set of modes gives a body (" + error + ")");
    if (part.has_value())
    {
        check (part->kind == ModalPart::Kind::body && part->fixedPitch, "k4: the part is a body in fixed Hz");
        check (part->name == "Test Box" && part->from == "Sound", "k4: the part is named after the sound");
        check ((int) part->modes.size() <= ModalPart::maxModes, "k4: at most 64 modes");
        check (std::is_sorted (part->modes.begin(), part->modes.end(), [] (const ModalMode& a, const ModalMode& b) { return a.freq < b.freq; }),
               "k4: the modes are sorted by pitch");
        // Every known mode is found: pitch within 0.5 % (0.3 % but for the one 10 % from a louder mode), level within 2.5 dB of the loudest's 0, ring within 25 %.
        int foundCount = 0;
        for (const auto& k : known)
        {
            const auto* mode = nearest (*part, k.hz);
            if (mode == nullptr)
                continue;
            const auto pitchOk = std::abs (mode->freq / k.hz - 1.0) < (k.hz == 205.0 ? 0.005 : 0.003);
            const auto levelOk = std::abs (mode->db - k.db) < 2.5f;
            const auto ringOk = std::abs (std::log (mode->ring / k.ring)) < std::log (1.25f);
            foundCount += pitchOk ? 1 : 0;
            check (pitchOk && levelOk && ringOk,
                   "k4: mode " + juce::String (k.hz) + " Hz back as " + juce::String (mode->freq, 2) + " Hz, " + juce::String (mode->db, 1) + " dB (wanted "
                       + juce::String (k.db, 1) + "), ring " + juce::String (mode->ring, 3) + " s (wanted " + juce::String (k.ring, 3) + ")");
        }
        check (foundCount == (int) known.size(), "k4: all " + juce::String ((int) known.size()) + " modes found (" + juce::String (foundCount) + ")");
        // Nothing made up: no more than a few extra modes beyond the known ones.
        check (part->modes.size() <= known.size() + 3, "k4: few invented modes (" + juce::String ((int) part->modes.size()) + " for "
                                                           + juce::String ((int) known.size()) + ")");
        check (std::isfinite (part->levelDb), "k4: the body's level worked out");
    }

    // Through a WAV file (stereo, 44.1 kHz, the strike half a second in).
    {
        const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilana-k4-test");
        folder.createDirectory();
        const auto file = folder.getChildFile ("Glass Knock.wav");
        file.deleteFile();
        const auto wave = strike ({ { 523.0, 0.0f, 1.2f }, { 1430.0, -6.0f, 0.7f }, { 2780.0, -12.0f, 0.4f } }, 2.0, -90.0f, 0.5);
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), rate, 2, 24, {}, 0));
            if (writer != nullptr)
            {
                stream.release();
                juce::AudioBuffer<float> buffer (2, (int) wave.size());
                for (int c = 0; c < 2; ++c)
                    buffer.copyFrom (c, 0, wave.data(), (int) wave.size());
                writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
            }
        }
        check (ModalFromSound::isSoundFile (file) && ! ModalFromSound::isSoundFile (folder.getChildFile ("x.json")), "k4: sound files are told from part files");
        error.clear();
        const auto fromWav = ModalFromSound::fromFile (file, error);
        check (fromWav.has_value() && fromWav->name == "Glass Knock" && fromWav->modes.size() >= 3,
               "k4: a body from a WAV file (" + error + ")");
        if (fromWav.has_value())
            if (const auto* mode = nearest (*fromWav, 523.0))
                check (std::abs (mode->freq / 523.0 - 1.0) < 0.003 && std::abs (std::log (mode->ring / 1.2f)) < std::log (1.25f),
                       "k4: the WAV's 523 Hz mode: " + juce::String (mode->freq, 2) + " Hz, " + juce::String (mode->ring, 2) + " s");
        // (a part made from it goes through the part file round trip as any body)
        if (fromWav.has_value())
        {
            juce::String jsonError;
            const auto back = ModalParts::fromJson (ModalParts::toJson (*fromWav), ModalPart::Kind::body, jsonError);
            check (back.has_value() && back->modes.size() == fromWav->modes.size(), "k4: the body saves and loads as a part file (" + jsonError + ")");
        }
        error.clear();
        check (! ModalFromSound::fromFile (folder.getChildFile ("missing.wav"), error).has_value() && error.isNotEmpty(),
               "k4: a missing file is refused with a reason");
        folder.deleteRecursively();
    }

    // Refused: silence, white noise, a click with nothing after it.
    {
        std::vector<float> silence ((size_t) rate, 0.0f);
        error.clear();
        check (! ModalFromSound::analyse (silence.data(), (int) silence.size(), rate, "s", error).has_value() && error.isNotEmpty(), "k4: silence is refused");
        std::vector<float> noise ((size_t) rate * 2);
        juce::Random random (3);
        for (auto& v : noise)
            v = random.nextFloat() * 2.0f - 1.0f;
        error.clear();
        const auto fromNoise = ModalFromSound::analyse (noise.data(), (int) noise.size(), rate, "n", error);
        check (! fromNoise.has_value() || fromNoise->modes.size() <= 2, "k4: white noise gives no body, or a stray mode or two ("
                                                                           + juce::String (fromNoise.has_value() ? (int) fromNoise->modes.size() : 0) + ")");
        std::vector<float> click ((size_t) (rate * 0.03), 0.0f);
        click[10] = 0.9f;
        error.clear();
        check (! ModalFromSound::analyse (click.data(), (int) click.size(), rate, "c", error).has_value() && error.isNotEmpty(), "k4: a 30 ms click is refused");
        std::vector<float> bad { std::numeric_limits<float>::quiet_NaN(), 0.5f };
        bad.resize ((size_t) rate, 0.0f);
        error.clear();
        const auto fromBad = ModalFromSound::analyse (bad.data(), (int) bad.size(), rate, "b", error);
        check (! fromBad.has_value() || std::all_of (fromBad->modes.begin(), fromBad->modes.end(), [] (const ModalMode& m) { return std::isfinite (m.freq) && std::isfinite (m.db) && std::isfinite (m.ring); }),
               "k4: a NaN in the sound gives no body or a finite one");
    }

    // A look at a real recording.
    const auto look = juce::SystemStats::getEnvironmentVariable ("ILANA_K4_SOUND", "");
    if (look.isNotEmpty())
    {
        error.clear();
        if (const auto found = ModalFromSound::fromFile (juce::File (look), error))
        {
            std::cout << "  " << found->modes.size() << " modes in " << look << " (level " << found->levelDb << " dB)" << std::endl;
            for (const auto& mode : found->modes)
                std::cout << "    " << juce::String (mode.freq, 1) << " Hz  " << juce::String (mode.db, 1) << " dB  " << juce::String (mode.ring, 3) << " s" << std::endl;
        }
        else
            std::cout << "  " << look << ": " << error << std::endl;
    }
}
