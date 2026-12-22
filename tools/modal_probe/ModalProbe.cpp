// Dev tool: drives one ModalEngine directly (no synth around it) over a grid of
// parts and knobs and prints, per case, the level, the peak, how much of the
// time the safety limit is working, and how harmonic-flat ("saw-like") the
// held tone is. ILANA_PROBE_WAV=dir writes each case as a WAV.
//   ilanaModalProbe [howl values...]
#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/ModalEngine.h"
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct Result { double rmsDb, peak, limited, flat, tailDb; };

static Result run (int exc, int str, int body, float howl, float decay, float grip, float noteHz, float vel,
                   std::vector<float>* keep, double sr = 48000.0)
{
    ModalEngine e;
    e.prepare (sr);
    e.setParts (exc, str, body);
    e.setParams (decay, 0.35f, 0.0f, 0.0f, grip, 0.5f, 0.35f, 0.5f, howl, false);
    e.setShape (1.0f, 1.0f);
    e.setNote (noteHz);
    e.trigger (vel, 0.37f);
    const int held = (int) (2.0 * sr), total = (int) (3.5 * sr);
    double sum = 0, peak = 0, lim = 0, tail = 0;
    std::vector<float> x ((size_t) total);
    for (int i = 0; i < total; ++i)
    {
        const auto s = e.process (0.0f, i < held);
        x[(size_t) i] = s;
        if (i > sr / 2 && i < held) { sum += s * s; if (std::abs (s) > 2.0f) ++lim; }
        if (i > held + (int) (1.0 * sr)) tail += s * s;
        peak = juce::jmax (peak, (double) std::abs (s));
    }
    const auto n = held - sr / 2;
    // Harmonic flatness: DFT magnitudes at k * f0, k = 1..16, over the held part;
    // a saw falls 6 dB/oct, a struck string far faster. Report the slope in dB/oct.
    double sx = 0, sy = 0, sxx = 0, sxy = 0; int m = 0;
    for (int k = 1; k <= 16; ++k)
    {
        const auto w = juce::MathConstants<double>::twoPi * k * noteHz / sr;
        if (k * noteHz > sr * 0.45) break;
        double re = 0, im = 0;
        for (int i = (int) (sr / 2); i < held; ++i) { re += x[(size_t) i] * std::cos (w * i); im += x[(size_t) i] * std::sin (w * i); }
        const auto db = 10.0 * std::log10 ((re * re + im * im) / (n * n) + 1e-20);
        const auto lx = std::log2 ((double) k);
        sx += lx; sy += db; sxx += lx * lx; sxy += lx * db; ++m;
    }
    const auto slope = (m * sxy - sx * sy) / (m * sxx - sx * sx);
    if (keep) *keep = x;
    return { 10.0 * std::log10 (sum / n + 1e-20), peak, lim / n, slope, 10.0 * std::log10 (tail / (total - held - sr) + 1e-20) };
}

// ILANA_PROBE_MODE=levels: per body, its levelDb against a dense grid's;
// breath level by DECAY and string; the Hammer (Grand) peaks over the keyboard;
// eco against full level per body.
static double denseLevel (const ModalPart& body, int points)
{
    constexpr double rate = 48000.0, pi = 3.14159265358979323846;
    auto loudest = -200.0;
    for (const auto& mode : body.modes) loudest = std::max (loudest, (double) mode.db);
    const auto direct = std::pow (10.0, (loudest + (double) ModalEngineParts::directDb) / 20.0);
    auto power = 0.0;
    for (int i = 0; i < points; ++i)
    {
        const auto hz = 60.0 * std::pow (8000.0 / 60.0, (i + 0.5) / points);
        const auto z1 = std::polar (1.0, -2.0 * pi * hz / rate);
        const auto z2 = z1 * z1;
        std::complex<double> response (direct, 0.0);
        for (const auto& mode : body.modes)
        {
            if (mode.freq >= rate * 0.45) continue;
            const auto width = 2.1988 / (double) mode.ring;
            const auto r = std::exp (-pi * width / rate);
            const auto b0 = (1.0 - r * r) * 0.5;
            const auto a1 = -2.0 * r * std::cos (2.0 * pi * mode.freq / rate);
            response += std::pow (10.0, mode.db / 20.0) * b0 * (1.0 - z2) / (1.0 + a1 * z1 + r * r * z2);
        }
        power += std::norm (response) / points;
    }
    return -10.0 * std::log10 (std::max (1.0e-12, power));
}

static double rmsOf (int exc, int str, int body, float decay, float hz, float vel, bool eco, double sr, double* peak = nullptr, float scale = 1.0f)
{
    ModalEngine e;
    e.prepare (sr);
    e.setParts (exc, str, body);
    e.setParams (decay, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.35f, 0.5f, 0.0f, eco);
    e.setShape (1.0f, scale);
    e.setNote (hz);
    e.trigger (vel, 0.37f);
    double sum = 0, pk = 0;
    const int n = (int) (1.5 * sr);
    for (int i = 0; i < n; ++i) { const auto x = e.process (0.0f, true); sum += x * x; pk = std::max (pk, (double) std::abs (x)); }
    if (peak) *peak = pk;
    return 10.0 * std::log10 (sum / n + 1e-20);
}

static int levels()
{
    const auto& bodies = ModalEngineParts::bodies();
    std::printf ("body levelDb: name, now, dense (200k points)\n");
    for (const auto& b : bodies)
        if (! b.modes.empty() && b.fixedPitch)
            std::printf ("  %-22s %7.2f %7.2f\n", b.name.c_str(), b.levelDb, denseLevel (b, 200000));
    std::printf ("eco - full (dB), Hammer on Steel at C2..C6, per body\n");
    for (int b = 0; b < (int) bodies.size(); ++b)
    {
        std::printf ("  %-22s", bodies[(size_t) b].name.c_str());
        for (int note = 36; note <= 84; note += 12)
        {
            const auto hz = (float) (440.0 * std::pow (2.0, (note - 69) / 12.0));
            std::printf (" %6.1f", rmsOf (2, 1, b, 0.75f, hz, 0.8f, true, 48000) - rmsOf (2, 1, b, 0.75f, hz, 0.8f, false, 48000));
        }
        std::printf ("\n");
    }
    std::printf ("Breath level (dB) by string at DECAY 0.25/0.5/0.75/1, A3, Violin; then 96k - 48k at 0.75\n");
    for (int s = 0; s < (int) ModalEngineParts::strings().size(); ++s)
    {
        std::printf ("  %-14s", ModalEngineParts::strings()[(size_t) s].name.c_str());
        for (auto d : { 0.25f, 0.5f, 0.75f, 1.0f }) std::printf (" %6.1f", rmsOf (4, s, 0, d, 220.0f, 0.8f, false, 48000));
        std::printf ("  | sr %5.1f", rmsOf (4, s, 0, 0.75f, 220.0f, 0.8f, false, 96000) - rmsOf (4, s, 0, 0.75f, 220.0f, 0.8f, false, 48000));
        std::printf ("  | bow %6.1f\n", rmsOf (0, s, 0, 0.75f, 220.0f, 0.8f, false, 48000));
    }
    std::printf ("Hammer (Grand) on Grand String + Grand Board (Fitted): note vel peak rms\n");
    for (int note = 21; note <= 108; note += 6)
        for (auto v : { 0.5f, 1.0f })
        {
            double pk = 0;
            const auto r = rmsOf (5, 6, 12, 0.75f, (float) (440.0 * std::pow (2.0, (note - 69) / 12.0)), v, false, 48000, &pk);
            std::printf ("  %3d %.1f %5.2f %6.1f\n", note, v, pk, r);
        }
    return 0;
}

int main (int argc, char** argv)
{
    if (const char* mode = std::getenv ("ILANA_PROBE_MODE"); mode != nullptr && juce::String (mode) == "levels")
        return levels();
    // ILANA_PROBE_MODE=eco OUT.wav: a hammered C6 on Stiff Steel through the Cello body, full then Eco.
    if (const char* mode = std::getenv ("ILANA_PROBE_MODE"); mode != nullptr && juce::String (mode) == "eco" && argc > 1)
    {
        std::vector<float> all;
        for (const auto eco : { false, true })
        {
            ModalEngine e;
            e.prepare (48000.0);
            e.setParts (2, 1, 2);
            e.setParams (0.75f, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.35f, 0.5f, 0.0f, eco);
            e.setShape (1.0f, 1.0f);
            e.setNote (1046.5);
            e.trigger (0.8f, 0.37f);
            for (int i = 0; i < 96000; ++i) all.push_back (e.process (0.0f, i < 72000));
            all.insert (all.end(), 24000, 0.0f);
        }
        juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
        f.deleteFile();
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (new juce::FileOutputStream (f), 48000.0, 1, 24, {}, 0));
        juce::AudioBuffer<float> b (1, (int) all.size());
        for (size_t i = 0; i < all.size(); ++i) b.setSample (0, (int) i, all[i]);
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        return 0;
    }

    std::vector<float> howls;
    for (int i = 1; i < argc; ++i) howls.push_back ((float) std::atof (argv[i]));
    if (howls.empty()) howls = { 0.0f, 0.3f, 0.5f, 0.7f, 0.85f, 1.0f };
    const char* excN[] { "Bow", "Pluck", "Hammer", "Mallet", "Breath", "HamGrand", "PluckNylon" };
    const char* strN[] { "Gut", "Steel", "Wire", "Bar", "Plate", "Bell", "GrandStr", "Nylon" };
    const auto wavDir = juce::SystemStats::getEnvironmentVariable ("ILANA_PROBE_WAV", "");
    const auto bodies = std::atoi (std::getenv ("ILANA_PROBE_BODIES") ? std::getenv ("ILANA_PROBE_BODIES") : "6");
    const auto note = std::getenv ("ILANA_PROBE_HZ") ? (float) std::atof (std::getenv ("ILANA_PROBE_HZ")) : 220.0f;
    std::printf ("exc        str      body howl   rmsDb  peak  lim%%  slope  tailDb\n");
    for (int exc = 0; exc < 7; ++exc)
        for (int str = 0; str < 8; ++str)
            for (int body = 0; body < bodies; ++body)
                for (auto h : howls)
                {
                    if (const char* only = std::getenv ("ILANA_PROBE_ONLY"))   // "exciter,string,body;..." to render only those
                    {
                        const auto want = juce::StringArray::fromTokens (only, ";", "");
                        if (! want.contains (juce::String (exc) + "," + juce::String (str) + "," + juce::String (body)))
                            continue;
                    }
                    std::vector<float> x;
                    const auto r = run (exc, str, body, h, 0.75f, 0.5f, note, 0.8f, wavDir.isEmpty() ? nullptr : &x);
                    std::printf ("%-10s %-8s %4d %4.2f %7.1f %5.2f %5.1f %6.1f %7.1f\n", excN[exc], strN[str], body, h, r.rmsDb, r.peak,
                                 100.0 * r.limited, r.flat, r.tailDb);
                    if (wavDir.isNotEmpty())
                    {
                        juce::File f (wavDir + juce::String::formatted ("/%s-%s-b%d-h%.2f.wav", excN[exc], strN[str], body, h));
                        f.deleteFile();
                        juce::WavAudioFormat fmt;
                        std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (new juce::FileOutputStream (f), 48000.0, 1, 24, {}, 0));
                        juce::AudioBuffer<float> b (1, (int) x.size());
                        for (size_t i = 0; i < x.size(); ++i) b.setSample (0, (int) i, x[i] * 0.25f);
                        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                    }
                }
}
