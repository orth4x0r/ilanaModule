// K3b: the Modal Piano's and Modal Guitar's kit edits (ModalPianoKit.h,
// ModalPianoEdits.h): neutral is the replay sample for sample, each knob
// moves the sound the way it says, every setting stays finite and bounded,
// the parameters and destinations are there. Included by TableTest.cpp;
// ILANA_TEST_ONLY=k3b runs only these. ILANA_MODAL_KIT_SKETCH=<dir> writes
// the K3b sketches (whole patches, 48 kHz).

#include "dsp/ModalPiano.h"

#include <numeric>

#if __has_include("ModalPianoOld.tmp.h")
 #include "ModalPianoOld.tmp.h"
 #define ILANA_K3B_OLD_REFERENCE 1
#endif

namespace ModalKitLab
{
constexpr double rate = 48000.0;

struct Setting
{
    ModalPianoKit::Knobs knobs;
    bool setKnobs = true;  // (false: setEdits never called, the replay as it was)
    float decay = 0.5f, damp = 0.0f, stiff = 0.5f, hammer = 0.5f, damper = 0.5f, size = 1.0f, scale = 1.0f;
    bool eco = false;
};

inline const ModalPianoTable& tableOf (bool guitar) { return guitar ? ModalPianoTable::guitar() : ModalPianoTable::get(); }

inline double hzOf (int note) { return 440.0 * std::exp2 ((note - 69) / 12.0); }

// One voice, left channel (middle + side); `perBlock (sample, piano)` runs every 32 samples first.
template <typename Piano, typename PerBlock>
std::vector<float> renderWith (Piano& piano, bool guitar, int note, float velocity, const Setting& s, double seconds, double releaseAt,
                               PerBlock&& perBlock)
{
    piano.prepare (rate);
    piano.setTable (tableOf (guitar));
    piano.setShape (s.size, s.scale);
    piano.setParams (s.decay, s.damp, s.stiff, s.hammer, s.damper, s.eco);
    if constexpr (std::is_same_v<Piano, ModalPiano>)
        if (s.setKnobs)
            piano.setEdits (s.knobs);
    piano.setNote (hzOf (note), note);
    piano.trigger (velocity, 0.37f);
    std::vector<float> out ((size_t) (seconds * rate));
    for (size_t i = 0; i < out.size(); ++i)
    {
        if (i % ModalPiano::blockSize == 0)
            perBlock ((int) i, piano);
        const auto middle = piano.process ((double) i < releaseAt * rate);
        out[i] = middle + piano.side();
    }
    return out;
}

inline std::vector<float> render (bool guitar, int note, float velocity, const Setting& s, double seconds = 0.8, double releaseAt = 0.6)
{
    ModalPiano piano;
    return renderWith (piano, guitar, note, velocity, s, seconds, releaseAt, [] (int, ModalPiano&) {});
}

// The magnitude at hz over [from, to) seconds (a Hann-windowed single DFT bin).
inline double levelAt (const std::vector<float>& x, double hz, double from, double to)
{
    const auto a = (size_t) (from * rate), b = juce::jmin (x.size(), (size_t) (to * rate));
    std::complex<double> sum {};
    auto windowSum = 0.0;
    for (size_t i = a; i < b; ++i)
    {
        const auto w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * (double) (i - a) / (double) (b - a));
        sum += w * (double) x[i] * std::polar (1.0, -juce::MathConstants<double>::twoPi * hz * (double) i / rate);
        windowSum += w;
    }
    return 2.0 * std::abs (sum) / juce::jmax (1.0e-9, windowSum);
}

// The strongest frequency between lo and hi Hz (0.5 Hz steps over a 0.5 s window, then refined).
inline double peakBetween (const std::vector<float>& x, double lo, double hi, double from, double to)
{
    auto best = lo, bestLevel = -1.0;
    for (auto hz = lo; hz <= hi; hz += 0.5)
        if (const auto level = levelAt (x, hz, from, to); level > bestLevel)
        {
            bestLevel = level;
            best = hz;
        }
    for (auto hz = best - 0.5; hz <= best + 0.5; hz += 0.05)
        if (const auto level = levelAt (x, hz, from, to); level > bestLevel)
        {
            bestLevel = level;
            best = hz;
        }
    return best;
}

// The power spectrum's centroid over [from, from + 16384 samples), 30 Hz up.
inline double centroid (const std::vector<float>& x, double from)
{
    constexpr int order = 14, n = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> buffer (2 * n, 0.0f);
    const auto a = (size_t) (from * rate);
    for (int i = 0; i < n && a + (size_t) i < x.size(); ++i)
        buffer[(size_t) i] = x[a + (size_t) i] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) n));
    fft.performFrequencyOnlyForwardTransform (buffer.data());
    auto weighted = 0.0, total = 0.0;
    for (int k = (int) (30.0 * n / rate); k < n / 2; ++k)
    {
        const auto power = (double) buffer[(size_t) k] * buffer[(size_t) k];
        weighted += power * k * rate / n;
        total += power;
    }
    return weighted / juce::jmax (1.0e-30, total);
}

inline double energy (const std::vector<float>& x, double from, double to)
{
    auto sum = 0.0;
    for (auto i = (size_t) (from * rate); i < juce::jmin (x.size(), (size_t) (to * rate)); ++i)
        sum += (double) x[i] * x[i];
    return sum;
}

inline double peakOf (const std::vector<float>& x)
{
    auto peak = 0.0;
    for (const auto v : x)
        peak = std::max (peak, (double) std::abs (v));
    return peak;
}

inline bool kitFinite (const std::vector<float>& x)
{
    return std::all_of (x.begin(), x.end(), [] (float v) { return std::isfinite (v); });
}

inline double db (double x) { return 20.0 * std::log10 (juce::jmax (1.0e-12, x)); }

inline double kitRms (const std::vector<float>& x) { return std::sqrt (energy (x, 0.0, (double) x.size() / rate) / (double) juce::jmax ((size_t) 1, x.size())); }

// The largest sample-to-sample step after `from` seconds.
inline double largestStep (const std::vector<float>& x, double from)
{
    auto step = 0.0;
    for (auto i = juce::jmax ((size_t) 1, (size_t) (from * rate)); i < x.size(); ++i)
        step = std::max (step, (double) std::abs (x[i] - x[i - 1]));
    return step;
}

// The _mp_body choice of a Modal Engine body (its index in ModalEngineParts::bodies, +1; K6's appended
// ones come after Engine Body A and B: ModalEngineParts::kitBody).
inline int bodyChoice (const char* name)
{
    const auto& bodies = ModalEngineParts::bodies();
    for (size_t i = 0; i < bodies.size(); ++i)
        if (bodies[i].name == name)
            return (int) i + ((int) i < ModalEngineParts::kitFirstBodies ? 1 : 3);
    return 0;
}

inline const ModalPart& bodyNamed (const char* name) { return ModalEngineParts::body (bodyChoice (name) - 1); }

// ILANA_MODAL_KIT_SKETCH=<dir>: the K3b sketches, whole patches (OSC 1 alone), 48 kHz 24-bit, about -14 LUFS by
// the take's RMS and under -1 dBFS peak (the same gain for a sketch's two takes, so they compare).
inline void renderSketches (const juce::File& folder)
{
    using Params = std::vector<std::pair<const char*, float>>;
    using Events = std::vector<std::pair<double, std::vector<int>>>;
    const auto morphDst = (float) Mod::destinationForParamId ("osc1_mp_morph");
    const Events line { { 0.0, { 48 } }, { 1.1, { 55 } }, { 2.2, { 60, 64 } }, { 3.3, { 43, 55, 59, 62 } }, { 4.8, {} } };
    const Events held { { 0.0, { 48, 60 } }, { 5.2, {} } };
    const Events guitarLine { { 0.0, { 40 } }, { 0.5, { 47 } }, { 1.0, { 52 } }, { 1.5, { 56 } }, { 2.0, { 59 } }, { 2.5, { 64 } },
                              { 3.2, { 40, 47, 52, 56, 59, 64 } }, { 4.8, {} } };
    struct Take { const char* name; Params params; };
    struct Sketch { const char* file; int excite; Events events; double seconds; std::vector<Take> takes; };
    const Params sweep { { "osc1_mp_body", (float) bodyChoice ("Bell") }, { "osc1_mp_morph", 0.0f }, { "lfo1_retrig", 1.0f }, { "lfo1_shape", 2.0f },
                         { "lfo1_rate", 0.19f }, { "mod1_src", 1.0f }, { "mod1_dst", morphDst }, { "mod1_amt", 1.0f }, { "mod1_pol", 1.0f } };
    const std::vector<Sketch> sketches {
        { "01-piano-default-then-stretch-up.wav", 11, line, 5.4, { { "default", {} }, { "stretch", { { "osc1_mp_stretch", 1.0f } } } } },
        { "02-piano-default-then-attack-off.wav", 11, line, 5.4, { { "default", {} }, { "attack-off", { { "osc1_mp_attack", 0.0f } } } } },
        { "03-piano-default-then-cello-body.wav", 11, line, 5.4, { { "default", {} }, { "cello", { { "osc1_mp_body", (float) bodyChoice ("Cello") } } } } },
        { "04-piano-morph-sweep-to-bell.wav", 11, held, 5.6, { { "sweep", sweep } } },
        { "05-guitar-hardness-low-then-high.wav", 12, guitarLine, 5.4, { { "low", { { "osc1_hammer_hard", 0.0f } } }, { "high", { { "osc1_hammer_hard", 1.0f } } } } },
        { "06-guitar-default-then-glass-body.wav", 12, guitarLine, 5.4, { { "default", {} }, { "glass", { { "osc1_mp_body", (float) bodyChoice ("Glass") } } } } },
    };
    folder.createDirectory();
    for (const auto& sketch : sketches)
    {
        std::vector<juce::AudioBuffer<float>> takes;
        for (const auto& take : sketch.takes)
        {
            IlanaSynthAudioProcessor p;
            ModalEngineLab::setUpPatch (p, sketch.excite);
            // (The modal pack's neutral knobs: the recording as measured.)
            for (const auto& [id, value] : Params { { "osc1_string_decay", 0.5f }, { "osc1_string_damp", 0.0f }, { "osc1_string_stiffness", 0.5f },
                                                    { "osc1_hammer_hard", 0.5f }, { "osc1_damper", 0.5f }, { "amp_release", 0.5f } })
                setParam (p, id, value);
            for (const auto& [id, value] : take.params)
                setParam (p, id, value);
            p.runAsyncUpdateForTest();
            takes.push_back (ModalEngineLab::renderPatch (p, sketch.events, sketch.seconds));
        }
        // One file: the takes one after another, half a second apart, one gain.
        const auto gap = (int) (0.5 * rate);
        auto length = 0;
        for (const auto& t : takes)
            length += t.getNumSamples() + gap;
        juce::AudioBuffer<float> audio (2, length);
        audio.clear();
        auto at = 0;
        for (const auto& t : takes)
        {
            for (int channel = 0; channel < 2; ++channel)
                audio.copyFrom (channel, at, t, channel, 0, t.getNumSamples());
            at += t.getNumSamples() + gap;
        }
        auto power = 0.0;
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < audio.getNumSamples(); ++i)
                power += (double) audio.getSample (channel, i) * audio.getSample (channel, i) / (2.0 * audio.getNumSamples());
        auto gain = std::pow (10.0, -14.0 / 20.0) / juce::jmax (1.0e-9, std::sqrt (power));
        gain = juce::jmin (gain, 0.89 / juce::jmax (1.0e-9, (double) audio.getMagnitude (0, audio.getNumSamples())));
        audio.applyGain ((float) gain);
        const auto file = folder.getChildFile (sketch.file);
        PhysModLab::writeWav (file, audio);
        std::cout << "wrote " << file.getFullPathName() << " (gain " << juce::String (db (gain), 1) << " dB)" << std::endl;
    }
}
} // namespace ModalKitLab

void runModalKitTests()
{
    using namespace ModalKitLab;
    std::cout << "--- Modal Piano / Guitar kit edits (K3b) ---" << std::endl;
    const auto verbose = juce::SystemStats::getEnvironmentVariable ("ILANA_TEST_ONLY", "").contains ("k3b");
    ModalEngineParts::bodies();

    if (const auto dir = juce::SystemStats::getEnvironmentVariable ("ILANA_MODAL_KIT_SKETCH", ""); dir.isNotEmpty())
        renderSketches (juce::File (dir));

    const int notes[] { 28, 45, 60, 76, 96 };
    const float velocities[] { 0.2f, 0.6f, 1.0f };

#if ILANA_K3B_OLD_REFERENCE
    // (Kept out of the repository: the replay as it was before K3b, sample for sample.)
    {
        auto differ = 0, renders = 0;
        for (const auto guitar : { false, true })
            for (const auto note : notes)
                for (const auto velocity : velocities)
                    for (const auto size : { 1.0f, 1.7f, 3.0f })
                    {
                        Setting s;
                        s.size = size;
                        ModalPianoOld old;
                        ModalPiano now;
                        const auto a = renderWith (old, guitar, note, velocity, s, 0.8, 0.6, [] (int, ModalPianoOld&) {});
                        const auto b = renderWith (now, guitar, note, velocity, s, 0.8, 0.6, [] (int, ModalPiano&) {});
                        ++renders;
                        differ += a != b ? 1 : 0;
                    }
        check (differ == 0, "modal kit: the kit at neutral is the pre-K3b replay sample for sample (" + juce::String (differ) + " of "
                                + juce::String (renders) + " differ)");
    }
#endif

    // Neutral is the replay: setEdits never called, called neutral, and neutral with a MORPH set (no body): the same samples.
    {
        auto differ = 0, renders = 0;
        for (const auto guitar : { false, true })
            for (const auto note : notes)
                for (const auto velocity : velocities)
                    for (const auto size : { 1.0f, 2.5f })
                    {
                        Setting never;
                        never.setKnobs = false;
                        never.size = size;
                        auto neutral = never;
                        neutral.setKnobs = true;
                        auto morphOnly = neutral;
                        morphOnly.knobs.morph = 0.37f;
                        const auto a = render (guitar, note, velocity, never), b = render (guitar, note, velocity, neutral),
                                   c = render (guitar, note, velocity, morphOnly);
                        renders += 2;
                        differ += (a != b ? 1 : 0) + (a != c ? 1 : 0);
                    }
        check (differ == 0, "modal kit: neutral knobs and no body are the replay, sample for sample (" + juce::String (differ) + " of "
                                + juce::String (renders) + " differ)");
    }

    // STRETCH moves the upper partials apart (up: sharp of where they were; down: flat).
    for (const auto guitar : { false, true })
    {
        const auto note = guitar ? 45 : 48;
        const auto f = hzOf (note);
        Setting base, up, down;
        up.knobs.stretch = 1.0f;
        down.knobs.stretch = -1.0f;
        const auto a = render (guitar, note, 0.7f, base, 0.7), b = render (guitar, note, 0.7f, up, 0.7), c = render (guitar, note, 0.7f, down, 0.7);
        const auto peak = [&] (const std::vector<float>& x, double lo, double hi) { return peakBetween (x, lo * f, hi * f, 0.05, 0.55); };
        const auto p8 = peak (a, 7.7, 8.4), p8Up = peak (b, 7.9, 9.0), p8Down = peak (c, 7.2, 8.2);
        const auto p1 = peak (a, 0.97, 1.03), p1Up = peak (b, 0.97, 1.03);
        if (verbose)
            std::cout << "INFO: " << (guitar ? "guitar" : "piano") << " 8th partial " << juce::String (p8, 1) << " Hz, STRETCH +1 "
                      << juce::String (p8Up, 1) << ", -1 " << juce::String (p8Down, 1) << "; 1st " << juce::String (p1, 2) << " / " << juce::String (p1Up, 2) << std::endl;
        check (p8Up > p8 * 1.015 && p8Down < p8 * 0.99 && std::abs (p1Up - p1) < 0.01 * p1,
               juce::String ("modal kit: STRETCH moves the ") + (guitar ? "guitar's" : "piano's") + " 8th partial up (" + juce::String (p8, 1) + " to "
                   + juce::String (p8Up, 1) + " Hz) and down (" + juce::String (p8Down, 1) + " Hz); the first stays");
    }

    // HARDNESS (the HAMMER / PLUCK knob) raises the spectral centroid.
    for (const auto guitar : { false, true })
    {
        Setting soft, hard;
        soft.hammer = 0.0f;
        hard.hammer = 1.0f;
        const auto a = centroid (render (guitar, 52, 0.6f, soft, 0.6), 0.01), b = centroid (render (guitar, 52, 0.6f, hard, 0.6), 0.01);
        check (b > a * 1.08, juce::String ("modal kit: HARDNESS raises the ") + (guitar ? "guitar's" : "piano's") + " spectral centroid ("
                                 + juce::String (a, 0) + " to " + juce::String (b, 0) + " Hz)");
    }

    // ATTACK 0: the piano's recorded thump (the attack's energy under 150 Hz, for a C5 whose partials are all above it)
    // goes; the guitar's pluck noise (above 4 kHz, the first 20 ms) falls.
    {
        Setting on, off;
        off.knobs.attack = 0.0f;
        const auto a = render (false, 72, 0.9f, on, 0.3), b = render (false, 72, 0.9f, off, 0.3);
        auto thump = 0.0, without = 0.0;
        for (auto hz = 30.0; hz < 150.0; hz += 5.0)
        {
            thump += std::pow (levelAt (a, hz, 0.0, 0.06), 2.0);
            without += std::pow (levelAt (b, hz, 0.0, 0.06), 2.0);
        }
        check (10.0 * std::log10 (thump / juce::jmax (1.0e-30, without)) > 10.0,
               "modal kit: ATTACK 0 takes the piano's recorded thump away (under 150 Hz, the first 60 ms: " + juce::String (10.0 * std::log10 (thump + 1.0e-30), 1)
                   + " to " + juce::String (10.0 * std::log10 (without + 1.0e-30), 1) + " dB)");
        check (kitFinite (b) && energy (b, 0.0, 0.3) > 0.3 * energy (a, 0.0, 0.3), "modal kit: ATTACK 0 keeps the piano note (its partials start at once)");
        const auto g = render (true, 52, 0.9f, on, 0.3), h = render (true, 52, 0.9f, off, 0.3);
        auto noise = 0.0, noiseOff = 0.0;
        for (auto hz = 6000.0; hz < 12000.0; hz += 97.0)
        {
            noise += std::pow (levelAt (g, hz, 0.0, 0.02), 2.0);
            noiseOff += std::pow (levelAt (h, hz, 0.0, 0.02), 2.0);
        }
        check (noiseOff < noise * 0.8, "modal kit: ATTACK 0 takes the guitar's pluck noise down (" + juce::String (10.0 * std::log10 (noise / juce::jmax (1.0e-30, noiseOff)), 1) + " dB)");
    }

    // TILT: the upper partials ring longer (up) or shorter (down); the fundamental keeps its decay.
    {
        Setting flat, longer, shorter;
        longer.knobs.tilt = 1.0f;
        shorter.knobs.tilt = -1.0f;
        const auto f = hzOf (60);
        const auto fall = [&] (const std::vector<float>& x, double partial)
        {
            const auto hz = peakBetween (x, (partial - 0.15) * f, (partial + 0.25) * f, 0.05, 0.4);
            return db (levelAt (x, hz, 0.05, 0.3)) - db (levelAt (x, hz, 0.6, 0.85));
        };
        const auto a = render (false, 60, 0.8f, flat, 1.6, 1.6), b = render (false, 60, 0.8f, longer, 1.6, 1.6), c = render (false, 60, 0.8f, shorter, 1.6, 1.6);
        const auto f6 = fall (a, 6.0), f6Long = fall (b, 6.0), f6Short = fall (c, 6.0), f1 = fall (a, 1.0), f1Long = fall (b, 1.0);
        check (f6Long < f6 - 2.0 && f6Short > f6 + 2.0 && std::abs (f1Long - f1) < 1.0,
               "modal kit: TILT slows the 6th partial's fall (" + juce::String (f6, 1) + " dB to " + juce::String (f6Long, 1) + ") or speeds it ("
                   + juce::String (f6Short, 1) + "); the fundamental's stays (" + juce::String (f1, 1) + ", " + juce::String (f1Long, 1) + ")");
    }

    // ODD/EVEN: odd partials up and even ones down, about 6 dB each (12 dB between neighbours).
    {
        Setting base, odd;
        odd.knobs.oddEven = 1.0f;
        const auto f = hzOf (57);
        const auto a = render (false, 57, 0.7f, base, 0.6), b = render (false, 57, 0.7f, odd, 0.6);
        const auto ratio = [&] (const std::vector<float>& x)
        {
            const auto h3 = peakBetween (x, 2.95 * f, 3.1 * f, 0.05, 0.5), h4 = peakBetween (x, 3.95 * f, 4.15 * f, 0.05, 0.5);
            return db (levelAt (x, h3, 0.05, 0.5)) - db (levelAt (x, h4, 0.05, 0.5));
        };
        const auto before = ratio (a), after = ratio (b);
        check (after - before > 9.0 && after - before < 15.0, "modal kit: ODD/EVEN +1 lifts the 3rd partial over the 4th by about 12 dB ("
                                                                  + juce::String (before, 1) + " to " + juce::String (after, 1) + " dB)");
    }

    // BODY: the Cello's (or Glass's) resonances come in where the recording had none; at MORPH 0 the board is the recording's.
    {
        const std::pair<bool, const char*> swaps[] { { false, "Cello" }, { true, "Glass" }, { false, "Bell" } };
        for (const auto& [guitar, name] : swaps)
        {
            const auto& body = bodyNamed (name);
            const auto note = 60;
            const auto f = hzOf (note);
            // The body's loudest mode away from the note's partials.
            auto chosen = -1.0;
            auto chosenDb = -1000.0f;
            for (const auto& mode : body.modes)
            {
                const auto n = std::round (mode.freq / f);
                const auto far = n < 1.0 ? mode.freq < 0.85 * f : std::abs (mode.freq - n * f) > 0.08 * f;
                if (far && mode.freq > 60.0f && mode.freq < 1000.0f && mode.db > chosenDb)
                {
                    chosenDb = mode.db;
                    chosen = mode.freq;
                }
            }
            Setting recorded, swapped;
            swapped.knobs.body = &body;
            const auto a = render (guitar, note, 0.8f, recorded, 0.9), b = render (guitar, note, 0.8f, swapped, 0.9);
            // (A body's own ringing after the strike, 40 to 200 ms: audible, within 60 dB of the note's peak.)
            const auto before = db (levelAt (a, chosen, 0.04, 0.2)), after = db (levelAt (b, chosen, 0.04, 0.2)), top = db (peakOf (a));
            if (verbose)
                std::cout << "INFO: " << name << " mode " << juce::String (chosen, 1) << " Hz: " << juce::String (before, 1) << " to " << juce::String (after, 1)
                          << " dB (peak " << juce::String (top, 1) << ")" << std::endl;
            check (chosen > 0.0 && after > before + 6.0 && after > top - 60.0 && kitFinite (b),
                   juce::String ("modal kit: BODY ") + name + " on the " + (guitar ? "guitar" : "piano") + " rings its mode at " + juce::String (chosen, 1)
                       + " Hz (" + juce::String (before, 1) + " to " + juce::String (after, 1) + " dB, the note's peak " + juce::String (top, 1) + ")");
            // The partials take on the body's colour: their level changes follow its response (Q 8 resonances, as the engine's).
            {
                std::vector<double> change, response;
                const auto board = ModalPianoKitParts::recorded (tableOf (guitar), note, true); // (the response it had)
                for (int n = 1; n <= 16; ++n)
                {
                    const auto hz = peakBetween (a, (n - 0.08) * f, (n + 0.15) * f, 0.1, 0.6);
                    if (hz > 6000.0)
                        break;
                    change.push_back (db (levelAt (b, hz, 0.1, 0.6)) - db (levelAt (a, hz, 0.1, 0.6)));
                    const auto responseOf = [hz] (const ModalPart& part)
                    {
                        auto sum = 0.0, power = 1.0e-30;
                        for (const auto& mode : part.modes)
                        {
                            const auto x = 8.0 * (hz / mode.freq - mode.freq / hz);
                            sum += std::pow (10.0, mode.db / 10.0) / (1.0 + x * x);
                            power += std::pow (10.0, mode.db / 10.0);
                        }
                        return 10.0 * std::log10 (0.3 + (double) part.modes.size() * sum / power);
                    };
                    response.push_back (responseOf (body) - responseOf (board));
                }
                const auto mean = [] (const std::vector<double>& v) { return std::accumulate (v.begin(), v.end(), 0.0) / (double) juce::jmax ((size_t) 1, v.size()); };
                const auto mc = mean (change), mr = mean (response);
                auto sxy = 0.0, sxx = 0.0, syy = 0.0;
                for (size_t i = 0; i < change.size(); ++i)
                {
                    sxy += (change[i] - mc) * (response[i] - mr);
                    sxx += (change[i] - mc) * (change[i] - mc);
                    syy += (response[i] - mr) * (response[i] - mr);
                }
                const auto r = sxy / std::sqrt (juce::jmax (1.0e-12, sxx * syy));
                check (r > 0.5, juce::String ("modal kit: BODY ") + name + " moves the " + (guitar ? "guitar's" : "piano's") + " partials toward its resonances (correlation "
                                    + juce::String (r, 2) + " over " + juce::String ((int) change.size()) + " partials)");
            }
            auto zero = swapped;
            zero.knobs.morph = 0.0f;
            const auto c = render (guitar, note, 0.8f, zero, 0.9);
            if (verbose)
            {
                std::cout << "INFO: " << name << " modes";
                for (const auto& mode : body.modes)
                    std::cout << " " << juce::String (mode.freq, 0) << "/" << juce::String (mode.db, 0);
                std::cout << std::endl;
            }
            check (c == a, juce::String ("modal kit: BODY ") + name + " at MORPH 0 is the recording, sample for sample");
            check (std::abs (db (kitRms (b)) - db (kitRms (a))) < 4.0, juce::String ("modal kit: BODY ") + name + " keeps the note's level ("
                                                                       + juce::String (db (kitRms (b)) - db (kitRms (a)), 1) + " dB)");
        }
    }

    // MORPH swept by an LFO (0.5 Hz, every block) makes no clicks: no step larger than the steady renders' at either end.
    for (const auto guitar : { false, true })
    {
        const auto& bell = bodyNamed ("Bell");
        Setting at0, at1;
        at0.knobs.body = at1.knobs.body = &bell;
        at0.knobs.morph = 0.0f;
        const auto a = render (guitar, 48, 0.8f, at0, 2.0, 2.0), b = render (guitar, 48, 0.8f, at1, 2.0, 2.0);
        ModalPiano piano;
        auto swept = at0;
        const auto c = renderWith (piano, guitar, 48, 0.8f, swept, 2.0, 2.0, [&swept] (int i, ModalPiano& p)
                                   {
                                       swept.knobs.morph = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * 1.5f * (float) i / (float) rate);
                                       p.setEdits (swept.knobs);
                                   });
        const auto steady = std::max (largestStep (a, 0.1), largestStep (b, 0.1));
        check (kitFinite (c) && largestStep (c, 0.1) < 1.3 * steady + 1.0e-4,
               juce::String ("modal kit: a swept MORPH on the ") + (guitar ? "guitar" : "piano") + " steps no more than the steady ends ("
                   + juce::String (largestStep (c, 0.1), 5) + " against " + juce::String (steady, 5) + ")");
    }

    // Finite and bounded: every body, every knob at its ends, eco, SIZE small and giant.
    {
        auto finite = true;
        auto worst = 0.0;
        juce::String worstName;
        const auto& bodies = ModalEngineParts::bodies();
        for (const auto guitar : { false, true })
            for (const auto note : { 28, 60, 96 })
            {
                Setting plain;
                const auto reference = peakOf (render (guitar, note, 1.0f, plain, 0.5));
                for (int b = -1; b < (int) bodies.size(); ++b)
                    for (const auto extreme : { -1.0f, 1.0f })
                    {
                        Setting s;
                        s.knobs = { extreme, extreme, extreme, extreme > 0.0f ? 1.0f : 0.0f, 0.7f, b < 0 ? nullptr : &bodies[(size_t) b] };
                        s.eco = extreme > 0.0f;
                        s.size = b % 3 == 0 ? 0.3f : b % 3 == 1 ? 3.5f : 1.0f;
                        const auto x = render (guitar, note, 1.0f, s, 0.5, 0.3);
                        finite = finite && kitFinite (x);
                        if (const auto ratio = peakOf (x) / juce::jmax (1.0e-9, reference); ratio > worst)
                        {
                            worst = ratio;
                            worstName = juce::String (guitar ? "guitar " : "piano ") + juce::String (note) + " " + (b < 0 ? "Recorded" : bodies[(size_t) b].name.c_str());
                        }
                    }
            }
        check (finite && worst < 6.0, "modal kit: every body and knob end stays finite and within 16 dB of the plain note's peak (worst x"
                                          + juce::String (worst, 2) + ", " + worstName + ")");
    }

    // The parameters: per oscillator, neutral by default; the floats are appended destinations each voice reads.
    {
        IlanaSynthAudioProcessor p;
        for (const auto* prefix : { "osc1", "osc2", "sub", "osc4", "osc5", "osc6" })
        {
            const juce::String osc (prefix);
            auto* body = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (osc + "_mp_body"));
            check (body != nullptr && body->getIndex() == 0 && body->choices.size() == (int) ModalEngineParts::bodies().size() + 3 && ! body->isAutomatable(),
                   "modal kit: " + osc + "_mp_body lists Recorded, the engine's bodies and its body A and B, Recorded by default, not automated");
            const std::pair<const char*, float> knobs[] { { "_mp_morph", 1.0f }, { "_mp_stretch", 0.0f }, { "_mp_tilt", 0.0f }, { "_mp_odd_even", 0.0f }, { "_mp_attack", 1.0f } };
            for (const auto& [suffix, neutral] : knobs)
            {
                const auto id = osc + suffix;
                auto* knob = dynamic_cast<juce::AudioParameterFloat*> (p.apvts.getParameter (id));
                const auto destination = Mod::destinationForParamId (id);
                check (knob != nullptr && knob->get() == neutral && destination >= (int) Mod::Destination::Count && voiceKnobOffsetFor (destination) >= 0,
                       "modal kit: " + id + " defaults to " + juce::String (neutral) + ", an appended destination (" + juce::String (destination) + ") each voice reads");
            }
        }
    }

    // A patch: Modal Piano with BODY Engine Body A plays the Modal Engine's body A (its menu's), and differs from Recorded.
    {
        std::vector<juce::AudioBuffer<float>> takes;
        for (const auto choice : { 0, ModalEngineParts::kitFirstBodies + 1, bodyChoice ("Cello") })
        {
            IlanaSynthAudioProcessor p;
            ModalEngineLab::setUpPatch (p, 11, 0, 0, 2); // (the engine's body A: Cello)
            setParam (p, "osc1_mp_body", (float) choice);
            p.runAsyncUpdateForTest();
            takes.push_back (ModalEngineLab::renderPatch (p, { { 0.0, { 60 } }, { 0.8, {} } }, 1.0));
        }
        auto sameAsCello = true, sameAsRecorded = true;
        for (int i = 0; i < takes[0].getNumSamples(); ++i)
        {
            sameAsCello = sameAsCello && takes[1].getSample (0, i) == takes[2].getSample (0, i);
            sameAsRecorded = sameAsRecorded && takes[1].getSample (0, i) == takes[0].getSample (0, i);
        }
        check (sameAsCello && ! sameAsRecorded && takes[1].getMagnitude (0, takes[1].getNumSamples()) > 1.0e-4f,
               "modal kit: BODY Engine Body A plays the Modal Engine's body A (Cello here), in a whole patch");
    }

    // CPU: one voice's render time, neutral against every edit on (a body, TILT, STRETCH, ODD/EVEN).
    {
        const auto time = [] (const Setting& s)
        {
            auto best = 1.0e9;
            for (int run = 0; run < 3; ++run)
            {
                const auto start = juce::Time::getMillisecondCounterHiRes();
                for (const auto note : { 36, 60, 84 })
                    render (false, note, 0.8f, s, 2.0, 1.5);
                best = std::min (best, juce::Time::getMillisecondCounterHiRes() - start);
            }
            return best;
        };
        Setting neutral, all;
        all.knobs = { 0.5f, 0.5f, 0.5f, 0.5f, 0.6f, &bodyNamed ("Cello") };
        const auto a = time (neutral), b = time (all);
        std::cout << "INFO: modal kit CPU: neutral " << juce::String (a, 1) << " ms, every edit on " << juce::String (b, 1) << " ms (x"
                  << juce::String (b / juce::jmax (1.0e-3, a), 2) << ") for 3 x 2 s" << std::endl;
        check (b < a * 3.0, "modal kit: every edit on costs under 3x the neutral replay (x" + juce::String (b / juce::jmax (1.0e-3, a), 2) + ")");
    }
}
