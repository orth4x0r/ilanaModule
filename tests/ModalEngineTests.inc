// The Modal Engine (K1): every exciter x string x body renders, part swaps,
// howl safety, eco, its level against Modal Bowed, and its CPU. Included by
// TableTest.cpp; ILANA_TEST_ONLY=modalengine runs only these.
// ILANA_MODAL_ENGINE_DUMP=1 prints the board modes and the piano's stretch
// the built-in parts were drawn from (src/dsp/ModalEngineParts.cpp).

#include "dsp/ModalPianoTable.h"
#include "dsp/ModalEngine.h"
#include "dsp/ModalBowed.h"

namespace ModalEngineLab
{
// The tables' body modes that recur across notes, clustered on a 1/12-octave
// grid: Hz (median), how many notes ring them, mean level 0.08 s in and T60.
inline void dumpTableModes (const ModalPianoTable& table, const char* name)
{
    const auto times = (int) table.times.size();
    const auto early = juce::jmin (table.lateTime + 1, times - 1);
    struct Bin { std::vector<double> hz, db, t60; };
    std::map<int, Bin> bins;
    const auto velocity = (int) table.velocities.size() - 1;
    for (int n = 0; n < (int) table.notes.size(); ++n)
    {
        const auto& e = table.at (n, velocity);
        for (size_t m = 0; m < e.modes.size(); ++m)
        {
            if (! e.modeKind.empty() && e.modeKind[m] == ModalPianoTable::stringMode)
                continue;
            const auto hz = (double) e.modes[m];
            const auto key = (int) std::lround (12.0 * std::log2 (hz / 27.5));
            const auto a = (double) e.modeLevels[m * (size_t) times + (size_t) early];
            const auto last = times - 1;
            const auto b = (double) e.modeLevels[m * (size_t) times + (size_t) last];
            const auto span = (double) table.times[(size_t) last] - (double) table.times[(size_t) early];
            const auto slope = span > 0.0 ? (a - b) / span : 0.0;
            auto& bin = bins[key];
            bin.hz.push_back (hz);
            bin.db.push_back (a);
            bin.t60.push_back (slope > 0.5 ? 60.0 / slope : 120.0);
        }
    }
    std::cout << "INFO: " << name << " body modes (bin: count, Hz, dB at 0.08 s, T60)" << std::endl;
    for (auto& [key, bin] : bins)
    {
        if (bin.hz.size() < 3)
            continue;
        auto hz = bin.hz, t60 = bin.t60;
        std::sort (hz.begin(), hz.end());
        std::sort (t60.begin(), t60.end());
        auto db = 0.0;
        for (const auto d : bin.db)
            db += d / (double) bin.db.size();
        std::cout << "  " << key << ": " << bin.hz.size() << "  " << juce::String (hz[hz.size() / 2], 1) << " Hz  "
                  << juce::String (db, 1) << " dB  " << juce::String (t60[t60.size() / 2], 2) << " s" << std::endl;
    }
}

// The grand's stretch: B from the partials' ratios (f_n = n f1 sqrt ((1 + B n^2) / (1 + B))).
inline void dumpPianoStretch()
{
    const auto& table = ModalPianoTable::get();
    const auto velocity = (int) table.velocities.size() - 1;
    for (int n = 0; n < (int) table.notes.size(); ++n)
    {
        const auto& e = table.at (n, velocity);
        if (e.partials < 8)
            continue;
        const auto r1 = (double) e.ratios[0];
        // Least squares on (f_n / (n f_1))^2 = (1 + B n^2) / (1 + B) ~ 1 + B (n^2 - 1).
        auto num = 0.0, den = 0.0;
        for (int k = 1; k < juce::jmin (e.partials, 16); ++k)
        {
            const auto index = (double) (k + 1);
            const auto ratio = (double) e.ratios[(size_t) k] / (index * r1);
            num += (ratio * ratio - 1.0) * (index * index - 1.0);
            den += (index * index - 1.0) * (index * index - 1.0);
        }
        std::cout << "INFO: piano note " << e.note << " B " << juce::String (num / den, 7) << std::endl;
    }
}

constexpr double rate = 48000.0;

struct Knobs
{
    float decay = 0.75f, damp = 0.35f, stiff = 0.0f, position = 0.0f, grip = 0.5f, speed = 0.5f, damper = 0.0f, hammer = 0.5f,
          buzz = 0.0f, size = 1.0f, scale = 1.0f;
    bool eco = false;
};

struct Take
{
    double peak = 0.0, rms = 0.0;
    bool finite = true;
};

// One voice of the engine: the note held for `held` seconds, then `release` more.
inline Take renderEngine (ModalEngine& engine, int exciter, int string, int body, double hz, float velocity, double held, double release,
                          const Knobs& k = {}, std::vector<float>* audio = nullptr)
{
    engine.setParts (exciter, string, body);
    engine.setParams (k.decay, k.damp, k.stiff, 0.5f * k.position, k.grip, k.speed, k.damper, k.hammer, k.buzz, k.eco);
    engine.setShape (k.size, k.scale);
    engine.setNote (hz);
    engine.trigger (velocity, 0.37f);
    Take take;
    const auto heldSamples = (int) (held * rate), total = heldSamples + (int) (release * rate);
    auto sum = 0.0;
    for (int i = 0; i < total; ++i)
    {
        const auto x = engine.process (0.0f, i < heldSamples);
        take.finite = take.finite && std::isfinite (x);
        take.peak = std::max (take.peak, (double) std::abs (x));
        sum += (double) x * x;
        if (audio != nullptr)
            audio->push_back (x);
    }
    take.rms = std::sqrt (sum / juce::jmax (1, total));
    return take;
}

inline double db (double x) { return 20.0 * std::log10 (juce::jmax (1.0e-12, x)); }

inline double midiHz (int note) { return 440.0 * std::exp2 ((note - 69) / 12.0); }

// A whole patch: Init, OSC 1 Physical on `excite`, the Modal Engine's parts,
// `notes` struck together for `held` seconds then `release` more; RMS of the left channel.
inline juce::AudioBuffer<float> renderPatch (IlanaSynthAudioProcessor& p, const std::vector<std::pair<double, std::vector<int>>>& events,
                                             double seconds)
{
    juce::AudioBuffer<float> out (2, (int) (seconds * rate));
    out.clear();   // (the last part block is not rendered)
    juce::AudioBuffer<float> buffer (2, 256);
    std::vector<int> playing;
    size_t next = 0;
    for (int start = 0; start + 256 <= out.getNumSamples(); start += 256)
    {
        buffer.clear();
        juce::MidiBuffer midi;
        while (next < events.size() && events[next].first * rate < start + 256)
        {
            for (const auto note : playing)
                midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
            playing = events[next].second;
            for (const auto note : playing)
                midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
            ++next;
        }
        p.processBlock (buffer, midi);
        for (int channel = 0; channel < 2; ++channel)
            out.copyFrom (channel, start, buffer, channel, 0, 256);
    }
    return out;
}

inline void setUpPatch (IlanaSynthAudioProcessor& p, int excite, int exciter = 0, int string = 0, int body = 0)
{
    p.setNonRealtime (true);
    p.prepareToPlay (rate, 256);
    p.loadFactoryPreset (0);
    // (OSC 1 alone: Init also sounds the sub oscillator an octave down.)
    for (const auto* other : { "osc2_on", "sub_on", "subosc_on", "osc4_on", "osc5_on", "osc6_on", "noise_on" })
        setParam (p, other, 0.0f);
    setParam (p, "osc1_mode", 1.0f);
    setParam (p, "osc1_excite", (float) excite);
    setParam (p, "osc1_me_exciter", (float) exciter);
    setParam (p, "osc1_me_string", (float) string);
    setParam (p, "osc1_me_body", (float) body);
    p.runAsyncUpdateForTest();
}

inline double rmsOf (const juce::AudioBuffer<float>& audio, double from, double to)
{
    auto sum = 0.0;
    const auto a = (int) (from * rate), b = juce::jmin (audio.getNumSamples(), (int) (to * rate));
    for (int i = a; i < b; ++i)
        sum += (double) audio.getSample (0, i) * audio.getSample (0, i);
    return std::sqrt (sum / juce::jmax (1, b - a));
}

// ILANA_MODAL_ENGINE_SKETCH=<dir>: the K1 sketches (48 kHz, 24-bit): a
// held C3, then a short line and a chord, each brought to about -14 LUFS
// (the RMS of the whole take, a stand-in) and held under -1 dBFS peak.
inline void renderSketches (const juce::File& folder)
{
    struct Sketch { const char* file; int exciter, string, body; float buzz; };
    const Sketch sketches[] {
        { "01-bow-gut-cello.wav", 0, 0, 2, 0.0f },
        { "02-bow-gut-bell-body-howl.wav", 0, 0, 8, 0.85f },
        { "03-hammer-piano-wire-grand-board.wav", 2, 2, 4, 0.0f },
        { "04-mallet-bar-bar.wav", 3, 3, 6, 0.0f },
        { "05-pluck-stiff-steel-guitar-box.wav", 1, 1, 3, 0.0f },
        { "06-breath-gut-glass.wav", 4, 0, 9, 0.0f },
        { "07-bow-bell-string-shell.wav", 0, 5, 10, 0.0f },
    };
    folder.createDirectory();
    // A held C3 (1.4 s), then C3 E3 G3 B3 short, then a C3 E3 G3 chord.
    const std::vector<std::pair<double, std::vector<int>>> events {
        { 0.0, { 48 } }, { 1.4, { 52 } }, { 1.7, { 55 } }, { 2.0, { 59 } }, { 2.3, { 48, 52, 55 } }, { 3.3, {} } };
    for (const auto& sketch : sketches)
    {
        IlanaSynthAudioProcessor p;
        setUpPatch (p, 14, sketch.exciter, sketch.string, sketch.body);
        setParam (p, "amp_release", 0.6f);
        setParam (p, "osc1_bridge_buzz", sketch.buzz);
        p.runAsyncUpdateForTest();
        auto audio = renderPatch (p, events, 4.2);
        auto power = 0.0;
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < audio.getNumSamples(); ++i)
                power += (double) audio.getSample (channel, i) * audio.getSample (channel, i) / (2.0 * audio.getNumSamples());
        auto gain = std::pow (10.0, -14.0 / 20.0) / juce::jmax (1.0e-9, std::sqrt (power));
        gain = juce::jmin (gain, 0.89 / juce::jmax (1.0e-9, (double) audio.getMagnitude (0, audio.getNumSamples())));
        audio.applyGain ((float) gain);
        const auto file = folder.getChildFile (sketch.file);
        PhysModLab::writeWav (file, audio);   // (48 kHz, 24-bit)
        std::cout << "wrote " << file.getFullPathName() << " (gain " << juce::String (db (gain), 1) << " dB)" << std::endl;
    }
}

// K2: the second exciter and body and the two morphs.
struct Morph
{
    int exciterB = 0;
    float excMorph = 0.0f;
    int bodyB = 0;
    float bodyMorph = 0.0f;
};

// renderEngine with K2's morphs; `perBlock (sample, engine)` runs every 32
// samples first (an LFO on a morph), when given.
template <typename PerBlock>
inline Take renderMorph (ModalEngine& engine, int exciter, int string, int body, const Morph& m, double hz, float velocity, double held,
                         double release, const Knobs& k, std::vector<float>* audio, PerBlock&& perBlock)
{
    engine.setParts (exciter, string, body);
    engine.setMorph (m.exciterB, m.excMorph, m.bodyB, m.bodyMorph);
    engine.setParams (k.decay, k.damp, k.stiff, 0.5f * k.position, k.grip, k.speed, k.damper, k.hammer, k.buzz, k.eco);
    engine.setShape (k.size, k.scale);
    engine.setNote (hz);
    engine.trigger (velocity, 0.37f);
    Take take;
    const auto heldSamples = (int) (held * rate), total = heldSamples + (int) (release * rate);
    auto sum = 0.0;
    for (int i = 0; i < total; ++i)
    {
        if (i % ModalEngine::blockSize == 0)
            perBlock (i, engine);
        const auto x = engine.process (0.0f, i < heldSamples);
        take.finite = take.finite && std::isfinite (x);
        take.peak = std::max (take.peak, (double) std::abs (x));
        sum += (double) x * x;
        if (audio != nullptr)
            audio->push_back (x);
    }
    take.rms = std::sqrt (sum / juce::jmax (1, total));
    return take;
}

inline Take renderMorph (ModalEngine& engine, int exciter, int string, int body, const Morph& m, double hz, float velocity, double held,
                         double release, const Knobs& k = {}, std::vector<float>* audio = nullptr)
{
    return renderMorph (engine, exciter, string, body, m, hz, velocity, held, release, k, audio, [] (int, ModalEngine&) {});
}

// The largest step from one sample to the next, after `from` samples (the onset left out).
inline double largestJump (const std::vector<float>& audio, size_t from)
{
    auto jump = 0.0;
    for (size_t i = juce::jmax ((size_t) 1, from); i < audio.size(); ++i)
        jump = std::max (jump, (double) std::abs (audio[i] - audio[i - 1]));
    return jump;
}

inline double differenceRms (const std::vector<float>& a, const std::vector<float>& b)
{
    auto sum = 0.0;
    const auto n = juce::jmin (a.size(), b.size());
    for (size_t i = 0; i < n; ++i)
        sum += ((double) a[i] - b[i]) * ((double) a[i] - b[i]);
    return std::sqrt (sum / (double) juce::jmax ((size_t) 1, n));
}

inline double rmsOfVector (const std::vector<float>& a)
{
    return differenceRms (a, std::vector<float> (a.size(), 0.0f));
}

// ILANA_MODAL_ENGINE_SKETCH_K2=<dir>: the K2 sketches (48 kHz, 24-bit,
// about -14 LUFS by whole-take RMS, under -1 dBFS peak), whole patches.
inline void renderK2Sketches (const juce::File& folder)
{
    using Params = std::vector<std::pair<const char*, float>>;
    const auto morphDst = (float) Mod::destinationForParamId ("osc1_me_morph");
    const auto excDst = (float) Mod::destinationForParamId ("osc1_me_exc_morph");
    // (LFO 1 retriggered, a rising saw, unipolar: 0 -> 1 over each period.)
    const auto saw = [] (float destination, float hz)
    {
        return Params { { "lfo1_retrig", 1.0f }, { "lfo1_shape", 2.0f }, { "lfo1_rate", hz }, { "mod1_src", 1.0f }, { "mod1_dst", destination },
                        { "mod1_amt", 1.0f }, { "mod1_pol", 1.0f } };
    };
    // (A sine LFO, 0 -> 1 -> 0, unipolar.)
    const auto sine = [] (float destination, float hz)
    {
        return Params { { "lfo1_retrig", 1.0f }, { "lfo1_shape", 0.0f }, { "lfo1_rate", hz }, { "lfo1_phase", 0.75f }, { "mod1_src", 1.0f },
                        { "mod1_dst", destination }, { "mod1_amt", 1.0f }, { "mod1_pol", 1.0f } };
    };
    const auto join = [] (Params a, const Params& b) { a.insert (a.end(), b.begin(), b.end()); return a; };
    using Events = std::vector<std::pair<double, std::vector<int>>>;
    struct Sketch { const char* file; int exciter, string, body, exciterB, bodyB; Params params; Events events; double seconds; };
    const Events heldC3 { { 0.0, { 48 } }, { 5.0, {} } };
    Events arpeggio;
    for (int i = 0; i < 16; ++i)
        arpeggio.push_back ({ 0.28 * i, { std::array<int, 4> { 48, 55, 60, 64 }[(size_t) (i % 4)] + (i >= 8 ? -5 : 0) } });
    arpeggio.push_back ({ 0.28 * 16, {} });
    const Events strikes { { 0.0, { 48 } }, { 1.2, { 55 } }, { 2.4, { 52 } }, { 3.6, { 48 } }, { 4.8, {} } };
    const Sketch sketches[] {
        { "01-bow-cello-to-bell-morph-sweep.wav", 0, 0, 2, 0, 8, saw (morphDst, 0.2f), heldC3, 5.6 },
        { "02-pluck-guitar-box-to-glass-morph-half.wav", 1, 1, 3, 1, 9, { { "osc1_me_morph", 0.5f } }, arpeggio, 5.6 },
        { "03-bow-to-hammer-exciter-morph-sweep.wav", 0, 2, 4, 2, 4, join (sine (excDst, 0.4f), { { "osc1_hammer_hard", 0.6f } }),
          { { 0.0, { 48 } }, { 2.5, { 43 } }, { 5.0, {} } }, 5.6 },
        { "04-mallet-to-breath-exciter-morph-half.wav", 3, 3, 6, 4, 6, { { "osc1_me_exc_morph", 0.5f }, { "osc1_bow_pressure", 0.7f } }, strikes, 5.6 },
        { "05-howl-bow-bell-buzz-morph-sweep.wav", 0, 0, 8, 0, 9,
          join (sine (morphDst, 0.3f), { { "osc1_bridge_buzz", 0.85f }, { "osc1_bow_pressure", 0.8f } }), heldC3, 5.6 },
    };
    folder.createDirectory();
    for (const auto& sketch : sketches)
    {
        IlanaSynthAudioProcessor p;
        setUpPatch (p, 14, sketch.exciter, sketch.string, sketch.body);
        setParam (p, "osc1_me_exciter_b", (float) sketch.exciterB);
        setParam (p, "osc1_me_body_b", (float) sketch.bodyB);
        setParam (p, "amp_release", 0.6f);
        for (const auto& [id, value] : sketch.params)
            setParam (p, id, value);
        p.runAsyncUpdateForTest();
        auto audio = renderPatch (p, sketch.events, sketch.seconds);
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
} // namespace ModalEngineLab

void runModalEngineK2Tests (bool verbose);

void runModalEngineTests()
{
    using namespace ModalEngineLab;
    if (juce::SystemStats::getEnvironmentVariable ("ILANA_MODAL_ENGINE_DUMP", "").isNotEmpty())
    {
        dumpTableModes (ModalPianoTable::get(), "grand");
        dumpTableModes (ModalPianoTable::guitar(), "guitar");
        dumpPianoStretch();
        return;
    }
    // ILANA_MODAL_ENGINE_SWEEP=1: each exciter's level (RMS, dB) by string over C2..C7, through each body (mean).
    if (juce::SystemStats::getEnvironmentVariable ("ILANA_MODAL_ENGINE_SWEEP", "").isNotEmpty())
    {
        ModalEngine engine;
        engine.prepare (rate);
        for (int e = 0; e < (int) ModalEngineParts::exciters().size(); ++e)
            for (int s = 0; s < (int) ModalEngineParts::strings().size(); ++s)
            {
                juce::String line = juce::String (ModalEngineParts::exciters()[(size_t) e].name) + " / " + ModalEngineParts::strings()[(size_t) s].name + ":";
                for (int note = 36; note <= 96; note += 12)
                {
                    auto sum = 0.0;
                    const auto bodies = (int) ModalEngineParts::bodies().size();
                    for (int b = 0; b < bodies; ++b)
                        sum += db (renderEngine (engine, e, s, b, midiHz (note), 0.8f, 0.5, 0.25).rms) / bodies;
                    line << " " << juce::String (sum, 1);
                }
                std::cout << line << std::endl;
            }
        return;
    }
    if (const auto sketch = juce::SystemStats::getEnvironmentVariable ("ILANA_MODAL_ENGINE_SKETCH", ""); sketch.isNotEmpty())
    {
        renderSketches (juce::File (sketch));
        return;
    }
    if (const auto sketch = juce::SystemStats::getEnvironmentVariable ("ILANA_MODAL_ENGINE_SKETCH_K2", ""); sketch.isNotEmpty())
    {
        renderK2Sketches (juce::File (sketch));
        return;
    }
    std::cout << "--- Modal Engine (K1) ---" << std::endl;
    const auto verbose = juce::SystemStats::getEnvironmentVariable ("ILANA_TEST_ONLY", "").contains ("modalengine");

    // The parameters' menus name the built-in lists, in order.
    {
        IlanaSynthAudioProcessor p;
        const std::pair<const char*, const std::vector<ModalPart>*> menus[] {
            { "osc1_me_exciter", &ModalEngineParts::exciters() }, { "sub_me_string", &ModalEngineParts::strings() },
            { "osc6_me_body", &ModalEngineParts::bodies() } };
        for (const auto& [id, list] : menus)
        {
            auto* choice = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (id));
            auto same = choice != nullptr && choice->choices.size() == (int) list->size();
            for (int i = 0; same && i < choice->choices.size(); ++i)
                same = choice->choices[i] == juce::String ((*list)[(size_t) i].name);
            check (same, juce::String ("modal engine: ") + id + " lists the built-in parts");
            check (choice != nullptr && choice->getIndex() == 0, juce::String ("modal engine: ") + id + " defaults to the first part");
        }
        auto* excite = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter ("osc2_excite"));
        check (excite != nullptr && excite->choices[14] == "Modal Engine", "modal engine: excite choice 14");
        for (const auto& part : ModalEngineParts::bodies())
            check ((int) part.modes.size() <= ModalPart::maxModes && std::isfinite (part.levelDb), "modal engine: body " + juce::String (part.name) + " in range");
    }

    // Every exciter x string x body: finite, sounding, under the safety limit's knee.
    {
        ModalEngine engine;
        engine.prepare (rate);
        const auto& exciters = ModalEngineParts::exciters();
        const auto& strings = ModalEngineParts::strings();
        const auto& bodies = ModalEngineParts::bodies();
        auto failed = 0, combos = 0, knee = 0;
        auto loudest = 0.0, quietest = 1.0e9;
        juce::String loudestName, quietestName, firstFail;
        std::map<int, std::pair<double, int>> exciterRms;
        for (int e = 0; e < (int) exciters.size(); ++e)
            for (int s = 0; s < (int) strings.size(); ++s)
                for (int b = 0; b < (int) bodies.size(); ++b)
                    for (const auto note : { 36, 57, 84 })
                        for (const auto velocity : { 0.45f, 1.0f })
                        {
                            const auto take = renderEngine (engine, e, s, b, midiHz (note), velocity, 0.5, 0.25);
                            const auto name = juce::String (exciters[(size_t) e].name) + " / " + strings[(size_t) s].name + " / " + bodies[(size_t) b].name
                                              + " note " + juce::String (note) + " v" + juce::String (velocity, 2);
                            ++combos;
                            // (Bounded: under the safety limit's top; how many reach its knee is printed.)
                            const auto ok = take.finite && take.peak > 1.0e-4 && take.peak <= 4.0;
                            knee += take.peak > 2.0 ? 1 : 0;
                            if (! ok && failed++ == 0)
                                firstFail = name + " (peak " + juce::String (take.peak, 5) + ", finite " + juce::String ((int) take.finite) + ")";
                            if (take.peak > loudest) { loudest = take.peak; loudestName = name; }
                            if (take.rms < quietest) { quietest = take.rms; quietestName = name; }
                            if (juce::SystemStats::getEnvironmentVariable ("ILANA_MODAL_ENGINE_TABLE", "").isNotEmpty())
                                std::cout << "TAKE " << name << " peak " << juce::String (db (take.peak), 1) << " rms " << juce::String (db (take.rms), 1) << std::endl;
                            if (note == 57 && velocity == 1.0f)
                            {
                                exciterRms[e].first += db (take.rms);
                                exciterRms[e].second += 1;
                            }
                        }
        if (verbose)
        {
            std::cout << "INFO: " << combos << " takes; loudest peak " << juce::String (db (loudest), 1) << " dB (" << loudestName << "), quietest rms "
                      << juce::String (db (quietest), 1) << " dB (" << quietestName << "); " << knee << " reach the soft limit's knee" << std::endl;
            for (const auto& [e, sum] : exciterRms)
                std::cout << "INFO: " << exciters[(size_t) e].name << " mean rms at A3 " << juce::String (sum.first / sum.second, 1) << " dB" << std::endl;
        }
        check (failed == 0, "modal engine: every exciter x string x body x note x velocity is finite, sounding and bounded ("
                                + juce::String (failed) + " of " + juce::String (combos) + " fail; first: " + firstFail + ")");
    }

    // A part swap mid-note (each list stepped every 50 ms, all three at once) keeps playing.
    {
        ModalEngine engine;
        engine.prepare (rate);
        engine.setParts (0, 0, 0);
        engine.setParams (0.75f, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.5f, 0.0f, false);
        engine.setShape (1.0f, 1.0f);
        engine.setNote (220.0);
        engine.trigger (0.8f, 0.5f);
        auto finite = true;
        auto peak = 0.0f, late = 0.0f;
        const auto total = (int) (3.0 * rate);
        for (int i = 0; i < total; ++i)
        {
            if (i % (int) (0.05 * rate) == 0)
            {
                const auto k = i / (int) (0.05 * rate);
                engine.setParts (k % 5 == 4 ? 0 : k % 5, (k * 7) % 6, (k * 5) % 12);
            }
            const auto x = engine.process (0.0f, true);
            finite = finite && std::isfinite (x);
            peak = std::max (peak, std::abs (x));
            if (i > total - (int) rate)
                late = std::max (late, std::abs (x));
        }
        check (finite && peak <= 4.0f && late > 1.0e-4f, "modal engine: parts swapped mid-note keep playing (peak " + juce::String (peak, 3)
                                                             + ", last second " + juce::String (late, 4) + ")");
    }

    // BUZZ all the way up, bowed into the Bell body: it may howl, it stays finite and bounded.
    {
        ModalEngine engine;
        engine.prepare (rate);
        Knobs howl;
        howl.buzz = 1.0f;
        howl.grip = 1.0f;
        howl.speed = 1.0f;
        auto worst = 0.0, loudest = 0.0;
        auto finite = true;
        for (const auto string : { 0, 5 })
            for (const auto note : { 36, 48, 57, 72 })
            {
                const auto quiet = renderEngine (engine, 0, string, 8, midiHz (note), 1.0f, 2.0, 0.5);
                const auto take = renderEngine (engine, 0, string, 8, midiHz (note), 1.0f, 2.0, 0.5, howl);
                finite = finite && take.finite;
                worst = std::max (worst, take.peak);
                loudest = std::max (loudest, db (take.rms) - db (quiet.rms));
            }
        if (verbose)
            std::cout << "INFO: BUZZ 1 on the Bell body: peak " << juce::String (worst, 3) << ", up to " << juce::String (loudest, 1)
                      << " dB over BUZZ 0" << std::endl;
        check (finite && worst <= 4.0, "modal engine: BUZZ at its top into the Bell body stays finite and bounded (peak " + juce::String (worst, 3) + ")");
    }

    // HOWL (BUZZ) at its top on every exciter, on strings and bodies that ran
    // away before 2026-12-10: the howl settles under the safety limit (it used
    // to sit in it, a clipped square-ish drone, ilana's "saw wave") and dies
    // once the note is let go (it used to drone on).
    {
        ModalEngine engine;
        engine.prepare (rate);
        Knobs howl;
        howl.buzz = 1.0f;
        howl.damper = 0.35f;
        auto worst = 0.0, worstTail = -200.0;
        juce::String where;
        for (int exciter = 0; exciter < (int) ModalEngineParts::exciters().size(); ++exciter)
            for (const auto string : { 1, 2, 7 })
                for (const auto body : { 0, 2 })
                {
                    engine.reset();
                    std::vector<float> audio;
                    const auto take = renderEngine (engine, exciter, string, body, 220.0, 0.8f, 2.0, 3.0, howl, &audio);
                    auto tail = 0.0, held = 0.0;
                    for (auto i = (size_t) (0.3 * rate); i < (size_t) (2.0 * rate); ++i)   // (after the strike's own peak)
                        held = std::max (held, (double) std::abs (audio[i]));
                    const auto from = (size_t) (4.0 * rate);
                    for (auto i = from; i < audio.size(); ++i)
                        tail += (double) audio[i] * audio[i];
                    const auto tailDb = db (std::sqrt (tail / (double) (audio.size() - from)));
                    juce::ignoreUnused (take);
                    if (held > worst || tailDb > worstTail)
                        where = juce::String (exciter) + "/" + juce::String (string) + "/" + juce::String (body);
                    worst = std::max (worst, held);
                    worstTail = std::max (worstTail, tailDb);
                }
        check (worst < 2.0 && worstTail < -50.0, "modal engine: HOWL at its top settles under the limit and dies once let go (peak "
                                                    + juce::String (worst, 3) + ", tail " + juce::String (worstTail, 1) + " dB, at " + where + ")");
    }

    // STIFF keeps the note at pitch, even on a short string (SCALE x0.25 used to be about half a semitone sharp).
    {
        ModalEngine engine;
        engine.prepare (rate);
        Knobs stiff;
        stiff.stiff = 1.0f;
        stiff.scale = 0.25f;
        renderEngine (engine, 0, 0, 0, 220.0, 0.8f, 0.05, 0.0, stiff);
        const auto cents = 1200.0 * std::log2 ((double) engine.modeFrequency (0) / 220.0);
        check (std::abs (cents) < 0.5, "modal engine: STIFF keeps the first mode at pitch (" + juce::String (cents, 2) + " cents)");
    }

    // POSITION moves smoothly off 0 (0 used to be 0.11 of the string and the next step 0.04).
    {
        ModalEngine engine;
        engine.prepare (rate);
        Knobs at0, atStep;
        atStep.position = 0.02f;
        engine.reset();
        const auto a = renderEngine (engine, 2, 0, 0, 220.0, 0.8f, 0.5, 0.0, at0);
        engine.reset();
        const auto b = renderEngine (engine, 2, 0, 0, 220.0, 0.8f, 0.5, 0.0, atStep);
        const auto step = std::abs (db (a.rms) - db (b.rms));
        check (step < 0.5, "modal engine: POSITION's first step moves the level under 0.5 dB (" + juce::String (step, 2) + " dB)");
    }

    // A note struck again while it rings doesn't click: the string keeps its motion.
    {
        ModalEngine engine;
        engine.prepare (rate);
        engine.setParts (2, 0, 0);
        engine.setParams (0.75f, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.5f, 0.0f, false);
        engine.setShape (1.0f, 1.0f);
        engine.setNote (220.0);
        engine.trigger (0.8f, 0.37f);
        auto last = 0.0f, jumpBefore = 0.0f;
        for (int i = 0; i < (int) (0.3 * rate); ++i)
        {
            const auto x = engine.process (0.0f, true);
            if (i > (int) (0.2 * rate))
                jumpBefore = std::max (jumpBefore, std::abs (x - last));
            last = x;
        }
        engine.trigger (0.0f, 0.5f);   // (velocity 0: nothing added, so any jump is the restart's own)
        const auto first = engine.process (0.0f, true);
        const auto jump = std::abs (first - last);
        check (jump <= 2.0f * jumpBefore + 1.0e-4f, "modal engine: striking a ringing note again doesn't click (jump " + juce::String (jump, 4)
                                                        + " against " + juce::String (jumpBefore, 4) + ")");
    }

    // Eco: half the string's modes, half the body's, and still a note.
    {
        ModalEngine full, eco;
        full.prepare (rate);
        eco.prepare (rate);
        Knobs light;
        light.eco = true;
        const auto a = renderEngine (full, 0, 0, 0, midiHz (45), 0.8f, 0.5, 0.1);
        const auto b = renderEngine (eco, 0, 0, 0, midiHz (45), 0.8f, 0.5, 0.1, light);
        check (eco.modeCount() <= ModalEngine::maxModes / 2 && full.modeCount() > ModalEngine::maxModes / 2
                   && eco.bodyCount() * 2 <= full.bodyCount() + 1 && b.finite && b.rms > a.rms * 0.25,
               "modal engine: eco halves the modes (" + juce::String (full.modeCount()) + " -> " + juce::String (eco.modeCount()) + " string, "
                   + juce::String (full.bodyCount()) + " -> " + juce::String (eco.bodyCount()) + " body; rms " + juce::String (db (b.rms) - db (a.rms), 1) + " dB)");
    }

    // Eco keeps the body's loudest half and its level: a hammered note through
    // every body, C2..C6, within 2 dB of the full engine (the Cello body's C6
    // was 7.5 dB down when Eco kept the lower half).
    {
        auto worst = 0.0;
        juce::String where;
        for (int body = 0; body < (int) ModalEngineParts::bodies().size(); ++body)
            for (int note = 36; note <= 84; note += 12)
            {
                ModalEngine full, eco;
                full.prepare (rate);
                eco.prepare (rate);
                Knobs light;
                light.eco = true;
                const auto a = renderEngine (full, 2, 1, body, midiHz (note), 0.8f, 1.0, 0.0);
                const auto b = renderEngine (eco, 2, 1, body, midiHz (note), 0.8f, 1.0, 0.0, light);
                const auto gap = std::abs (db (b.rms) - db (a.rms));
                if (gap > worst)
                    where = juce::String (ModalEngineParts::bodies()[(size_t) body].name) + " at " + juce::String (note);
                worst = std::max (worst, gap);
            }
        check (worst < 2.0, "modal engine: Eco keeps each body's level within 2 dB (worst " + juce::String (worst, 2) + " dB, " + where + ")");
    }

    // The same under MORPH, from its first touch to body B alone (Eco kept the
    // lower half of each body there: a note could be 7.5 dB down).
    {
        auto worst = 0.0;
        juce::String where;
        const auto count = (int) ModalEngineParts::bodies().size();
        for (int body = 0; body < count; ++body)
            for (const auto amount : { 0.02f, 0.5f, 1.0f })
                for (const auto note : { 48, 72, 84 })
                {
                    ModalEngine full, eco;
                    full.prepare (rate);
                    eco.prepare (rate);
                    Knobs light;
                    light.eco = true;
                    const Morph m { 0, 0.0f, (body + 1) % count, amount };
                    const auto a = renderMorph (full, 2, 1, body, m, midiHz (note), 0.8f, 0.6, 0.0);
                    const auto b = renderMorph (eco, 2, 1, body, m, midiHz (note), 0.8f, 0.6, 0.0, light);
                    const auto gap = std::abs (db (b.rms) - db (a.rms));
                    if (gap > worst)
                        where = juce::String (ModalEngineParts::bodies()[(size_t) body].name) + " MORPH " + juce::String (amount, 2) + " at " + juce::String (note);
                    worst = std::max (worst, gap);
                }
        check (worst < 2.0, "modal engine: Eco keeps the level under MORPH too, within 2 dB (worst " + juce::String (worst, 2) + " dB, " + where + ")");
    }

    // The breath as loud at 96 kHz as at 48 (within 2 dB; it was up to 2.8 dB louder).
    {
        auto worst = 0.0;
        for (const auto string : { 0, 1, 5, 6 })
        {
            double level[2] {};
            for (int which = 0; which < 2; ++which)
            {
                const auto sr = which == 0 ? 48000.0 : 96000.0;
                ModalEngine engine;
                engine.prepare (sr);
                engine.setParts (4, string, 0);
                engine.setParams (0.75f, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.5f, 0.0f, false);
                engine.setShape (1.0f, 1.0f);
                engine.setNote (220.0);
                engine.trigger (0.8f, 0.37f);
                auto sum = 0.0;
                const auto n = (int) (1.5 * sr);
                for (int i = 0; i < n; ++i)
                {
                    const auto x = engine.process (0.0f, true);
                    sum += (double) x * x;
                }
                level[which] = db (std::sqrt (sum / n));
            }
            worst = std::max (worst, std::abs (level[1] - level[0]));
        }
        check (worst < 2.0, "modal engine: Breath at 96 kHz within 2 dB of 48 kHz (" + juce::String (worst, 2) + " dB)");
    }

    // A default note: within 3 dB RMS of a default Modal Bowed note (the whole patch, Init).
    {
        for (const auto note : { 48, 57, 67 })
        {
            double levels[2] {};
            for (int which = 0; which < 2; ++which)
            {
                IlanaSynthAudioProcessor p;
                setUpPatch (p, which == 0 ? 13 : 14);
                const auto audio = renderPatch (p, { { 0.0, { note } }, { 2.0, {} } }, 2.5);
                levels[which] = db (rmsOf (audio, 0.1, 2.0));
            }
            const auto difference = levels[1] - levels[0];
            if (verbose)
                std::cout << "INFO: note " << note << " Modal Bowed " << juce::String (levels[0], 1) << " dB, Modal Engine "
                          << juce::String (levels[1], 1) << " dB" << std::endl;
            check (std::abs (difference) <= 3.0, "modal engine: a default note " + juce::String (note) + " is level with Modal Bowed's ("
                                                    + juce::String (difference, 1) + " dB)");
        }
    }

    if (verbose)
    {
        ModalBowed bowed;
        bowed.prepare (rate);
        bowed.setParams (0.75f, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, false, false);
        bowed.setShape (1.0f, 1.0f);
        bowed.setNote (220.0);
        bowed.trigger (0.79f, 0.37f);
        auto sum = 0.0, peak = 0.0;
        for (int i = 0; i < (int) (2.0 * rate); ++i)
        {
            const auto x = bowed.process (0.0f, true);
            sum += (double) x * x;
            peak = std::max (peak, (double) std::abs (x));
        }
        ModalEngine engine;
        engine.prepare (rate);
        const auto take = renderEngine (engine, 0, 0, 0, 220.0, 0.79f, 2.0, 0.0);
        std::cout << "INFO: raw A3: Modal Bowed rms " << juce::String (db (std::sqrt (sum / (2.0 * rate))), 1) << " peak " << juce::String (db (peak), 1)
                  << "; Modal Engine rms " << juce::String (db (take.rms), 1) << " peak " << juce::String (db (take.peak), 1) << std::endl;
    }

    // CPU of one voice against Modal Bowed's (printed, not failed): the default
    // note at A3 and a C2 on the Bell string and body, 4 s held, best of 3.
    {
        const auto time = [] (auto& engine, auto&& play)
        {
            auto best = 1.0e9;
            for (int pass = 0; pass < 3; ++pass)
            {
                const auto start = juce::Time::getMillisecondCounterHiRes();
                play (engine);
                best = std::min (best, juce::Time::getMillisecondCounterHiRes() - start);
            }
            return best;
        };
        const auto seconds = 4.0;
        ModalBowed bowed;
        bowed.prepare (rate);
        const auto bowedMs = time (bowed, [&] (ModalBowed& b)
        {
            b.setParams (0.75f, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, false, false);
            b.setShape (1.0f, 1.0f);
            b.setNote (220.0);
            b.trigger (0.8f, 0.37f);
            auto sink = 0.0f;
            for (int i = 0; i < (int) (seconds * rate); ++i)
                sink += b.process (0.0f, true);
            juce::ignoreUnused (sink);
        });
        ModalEngine engine;
        engine.prepare (rate);
        const auto engineMs = time (engine, [&] (ModalEngine& e) { renderEngine (e, 0, 0, 0, 220.0, 0.8f, seconds, 0.0); });
        const auto bellMs = time (engine, [&] (ModalEngine& e) { renderEngine (e, 0, 5, 8, midiHz (36), 0.8f, seconds, 0.0); });
        const auto heavyMs = time (engine, [&] (ModalEngine& e) { renderEngine (e, 4, 4, 1, midiHz (36), 0.8f, seconds, 0.0); });
        const auto pluckMs = time (engine, [&] (ModalEngine& e) { renderEngine (e, 1, 0, 0, 220.0, 0.8f, seconds, 0.0); });
        const auto percent = [seconds] (double ms) { return juce::String (100.0 * ms / 1000.0 / seconds, 3) + " %"; };
        std::cout << "INFO: CPU one voice (of one core): Modal Bowed A3 " << percent (bowedMs) << "; Modal Engine bow/gut/violin A3 "
                  << percent (engineMs) << " (x" << juce::String (engineMs / bowedMs, 2) << "), bow/bell/bell C2 " << percent (bellMs)
                  << ", breath/plate/viola C2 " << percent (heavyMs) << ", pluck/gut/violin A3 " << percent (pluckMs) << std::endl;
    }
    runModalEngineK2Tests (verbose);
}

// K2: body B + MORPH, exciter B + EXC MORPH.
void runModalEngineK2Tests (bool verbose)
{
    using namespace ModalEngineLab;
    std::cout << "--- Modal Engine (K2 morphs) ---" << std::endl;
    const auto& exciters = ModalEngineParts::exciters();
    const auto& bodies = ModalEngineParts::bodies();
    const auto exciterCount = (int) exciters.size(), bodyCount = (int) bodies.size();

    // The parameters: the B menus list the built-in parts, everything defaults
    // to K1's sound, and both morphs are per-voice modulation destinations.
    {
        IlanaSynthAudioProcessor p;
        for (const auto* prefix : { "osc1", "osc2", "sub", "osc4", "osc5", "osc6" })
        {
            const juce::String osc (prefix);
            const std::pair<juce::String, const std::vector<ModalPart>*> menus[] { { osc + "_me_body_b", &bodies }, { osc + "_me_exciter_b", &exciters } };
            for (const auto& [id, list] : menus)
            {
                auto* choice = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter (id));
                auto same = choice != nullptr && choice->choices.size() == (int) list->size() && choice->getIndex() == 0;
                for (int i = 0; same && i < choice->choices.size(); ++i)
                    same = choice->choices[i] == juce::String ((*list)[(size_t) i].name);
                check (same, "modal engine K2: " + id + " lists the built-in parts, first by default");
            }
            for (const auto* suffix : { "_me_morph", "_me_exc_morph" })
            {
                const auto id = osc + suffix;
                auto* knob = dynamic_cast<juce::AudioParameterFloat*> (p.apvts.getParameter (id));
                const auto destination = Mod::destinationForParamId (id);
                check (knob != nullptr && knob->get() == 0.0f && knob->range.start == 0.0f && knob->range.end == 1.0f
                           && destination >= (int) Mod::Destination::Count && voiceKnobOffsetFor (destination) >= 0,
                       "modal engine K2: " + id + " is 0..1 at 0, an appended destination (" + juce::String (destination) + ") each voice reads");
            }
        }
    }

    // MORPH 0 and EXC MORPH 0 are K1, sample for sample, whatever B is.
    {
        auto mismatched = 0, renders = 0;
        juce::String first;
        for (int e = 0; e < exciterCount; ++e)
            for (const auto s : { 0, 2, 5 })
                for (int b = 0; b < bodyCount; ++b)
                {
                    ModalEngine k1, k2;
                    k1.prepare (rate);
                    k2.prepare (rate);
                    std::vector<float> a, c;
                    renderEngine (k1, e, s, b, midiHz (48), 0.8f, 0.4, 0.15, {}, &a);
                    const Morph other { (e + 2) % exciterCount, 0.0f, (b + 5) % bodyCount, 0.0f };
                    renderMorph (k2, e, s, b, other, midiHz (48), 0.8f, 0.4, 0.15, {}, &c);
                    ++renders;
                    if (a != c && mismatched++ == 0)
                        first = juce::String (exciters[(size_t) e].name) + " / " + juce::String (s) + " / " + bodies[(size_t) b].name;
                }
        check (mismatched == 0, "modal engine K2: MORPH 0 and EXC MORPH 0 render K1's samples exactly (" + juce::String (mismatched) + " of "
                                    + juce::String (renders) + " differ; first " + first + ")");
    }

    // The whole patch: B parts picked, both morphs at 0, is the default patch's output exactly.
    {
        juce::AudioBuffer<float> takes[2];
        for (int which = 0; which < 2; ++which)
        {
            IlanaSynthAudioProcessor p;
            setUpPatch (p, 14, 0, 0, 2);
            if (which == 1)
            {
                setParam (p, "osc1_me_body_b", 8.0f);
                setParam (p, "osc1_me_exciter_b", 2.0f);
                p.runAsyncUpdateForTest();
            }
            takes[which] = renderPatch (p, { { 0.0, { 48 } }, { 0.6, { 55, 60 } }, { 1.2, {} } }, 1.6);
        }
        auto same = true;
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < takes[0].getNumSamples(); ++i)
                same = same && takes[0].getSample (channel, i) == takes[1].getSample (channel, i);
        check (same, "modal engine K2: a patch with body B and exciter B picked and both morphs at 0 is the default patch, sample for sample");
    }

    // MORPH 1 with A = X and B = Y is K1 with body Y, for every pair, plucked
    // and bowed. Not to the bit: the slots sum the same resonators (same
    // coefficients) in another order, and that last-bit rounding, carried by
    // the low high-pass and the room, ends near -80 dB under the note.
    {
        auto worst = 0.0;
        juce::String worstName;
        auto pairs = 0;
        for (const auto e : { 1, 0 })
            for (int x = 0; x < bodyCount; ++x)
                for (int y = 0; y < bodyCount; ++y)
                {
                    if (x == y)
                        continue;
                    ModalEngine k1, k2;
                    k1.prepare (rate);
                    k2.prepare (rate);
                    std::vector<float> a, c;
                    renderEngine (k1, e, 0, y, midiHz (57), 0.8f, 0.4, 0.1, {}, &a);
                    renderMorph (k2, e, 0, x, { 0, 0.0f, y, 1.0f }, midiHz (57), 0.8f, 0.4, 0.1, {}, &c);
                    const auto relative = differenceRms (a, c) / juce::jmax (1.0e-9, rmsOfVector (a));
                    ++pairs;
                    if (relative > worst)
                    {
                        worst = relative;
                        worstName = juce::String (exciters[(size_t) e].name) + " " + bodies[(size_t) x].name + " -> " + bodies[(size_t) y].name;
                    }
                }
        if (verbose)
            std::cout << "INFO: MORPH 1 against K1's body B: worst difference " << juce::String (db (worst), 1) << " dB under the note (" << worstName
                      << ", " << pairs << " pairs)" << std::endl;
        check (worst < 3.0e-4, "modal engine K2: MORPH 1 is body B's K1 sound within -70 dB (worst " + juce::String (db (worst), 1) + " dB, " + worstName + ")");
    }

    // EXC MORPH 1 with A = X and B = a strike or pluck (no noise of its own:
    // a bow's or breath's B draws its own) is K1 with exciter B, sample for
    // sample (A runs at no share and no longer counts as driving the string).
    {
        auto worst = 0.0;
        juce::String worstName;
        for (int x = 0; x < exciterCount; ++x)
            for (const auto y : { 1, 2, 3 })
            {
                if (x == y)
                    continue;
                ModalEngine k1, k2;
                k1.prepare (rate);
                k2.prepare (rate);
                std::vector<float> a, c;
                renderEngine (k1, y, 0, 3, midiHz (52), 0.8f, 0.6, 0.0, {}, &a);
                renderMorph (k2, x, 0, 3, { y, 1.0f, 0, 0.0f }, midiHz (52), 0.8f, 0.6, 0.0, {}, &c);
                const auto relative = differenceRms (a, c) / juce::jmax (1.0e-9, rmsOfVector (a));
                if (relative > worst)
                {
                    worst = relative;
                    worstName = juce::String (exciters[(size_t) x].name) + " -> " + exciters[(size_t) y].name;
                }
            }
        check (worst == 0.0, "modal engine K2: EXC MORPH 1 is exciter B's K1 sound exactly (worst " + juce::String (db (worst), 1) + " dB, " + worstName + ")");
    }

    // A MORPH LFO (and MORPH jumped 0 <-> 1) has no clicks: its largest step
    // from one sample to the next stays within that of a still MORPH (bowed
    // C3, Cello to Bell; Bow to Breath for EXC MORPH).
    {
        Knobs k;
        const auto from = (size_t) (0.3 * rate);
        const auto jumpOf = [&] (const Morph& m, auto&& perBlock)
        {
            ModalEngine engine;
            engine.prepare (rate);
            std::vector<float> audio;
            const auto take = renderMorph (engine, 0, 0, 2, m, midiHz (48), 0.8f, 3.0, 0.0, k, &audio, perBlock);
            return std::make_pair (largestJump (audio, from), take.finite);
        };
        const auto none = [] (int, ModalEngine&) {};
        for (const auto exciterSide : { false, true })
        {
            auto still = 0.0;
            for (const auto value : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
                still = std::max (still, jumpOf (exciterSide ? Morph { 4, value, 0, 0.0f } : Morph { 0, 0.0f, 8, value }, none).first);
            const auto set = [exciterSide] (ModalEngine& engine, float value)
            {
                if (exciterSide)
                    engine.setMorph (4, value, 0, 0.0f);
                else
                    engine.setMorph (0, 0.0f, 8, value);
            };
            const auto lfo = jumpOf ({}, [&] (int i, ModalEngine& engine)
            {
                set (engine, 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * 1.5f * (float) i / (float) rate));
            });
            const auto steps = jumpOf ({}, [&] (int i, ModalEngine& engine) { set (engine, (i / (int) (0.25 * rate)) % 2 == 1 ? 1.0f : 0.0f); });
            if (verbose)
                std::cout << "INFO: " << (exciterSide ? "EXC MORPH" : "MORPH") << " largest step: still " << juce::String (still, 4) << ", LFO "
                          << juce::String (lfo.first, 4) << ", jumped 0/1 every 0.25 s " << juce::String (steps.first, 4) << std::endl;
            check (lfo.second && steps.second && lfo.first <= 1.25 * still && steps.first <= 1.5 * still,
                   juce::String ("modal engine K2: ") + (exciterSide ? "EXC MORPH" : "MORPH") + " moved has no clicks (largest step: still "
                       + juce::String (still, 4) + ", LFO " + juce::String (lfo.first, 4) + ", jumped " + juce::String (steps.first, 4) + ")");
        }
    }

    // Every body pair at MORPH 0.5 (bowed and plucked, low and high): finite,
    // sounding, bounded. The slots: every A mode plus B's left over.
    {
        auto failed = 0, takes = 0, maxSlots = 0;
        juce::String firstFail;
        for (int x = 0; x < bodyCount; ++x)
            for (int y = 0; y < bodyCount; ++y)
                for (const auto e : { 0, 1 })
                    for (const auto note : { 40, 76 })
                    {
                        ModalEngine engine;
                        engine.prepare (rate);
                        const auto take = renderMorph (engine, e, 0, x, { 0, 0.0f, y, 0.5f }, midiHz (note), 0.9f, 0.4, 0.1);
                        ++takes;
                        maxSlots = std::max (maxSlots, engine.bodyCount());
                        const auto ok = take.finite && take.peak > 1.0e-4 && take.peak <= 4.0 && (x == y || engine.morphingBody());
                        if (! ok && failed++ == 0)
                            firstFail = juce::String (bodies[(size_t) x].name) + " -> " + bodies[(size_t) y].name + " note " + juce::String (note)
                                        + " (peak " + juce::String (take.peak, 4) + ")";
                    }
        check (failed == 0 && maxSlots <= ModalEngine::maxSlots, "modal engine K2: every body pair at MORPH 0.5 is finite, sounding and bounded ("
                                                                     + juce::String (failed) + " of " + juce::String (takes) + " fail; " + firstFail + ")");
    }

    // Every exciter pair at EXC MORPH 0.5 and 1: finite, sounding, bounded.
    {
        auto failed = 0, takes = 0;
        juce::String firstFail;
        for (int x = 0; x < exciterCount; ++x)
            for (int y = 0; y < exciterCount; ++y)
                for (const auto amount : { 0.5f, 1.0f })
                    for (const auto body : { 0, 8 })
                        for (const auto velocity : { 0.45f, 1.0f })
                        {
                            ModalEngine engine;
                            engine.prepare (rate);
                            const auto take = renderMorph (engine, x, 0, body, { y, amount, 0, 0.0f }, midiHz (57), velocity, 0.4, 0.2);
                            ++takes;
                            const auto ok = take.finite && take.peak > 1.0e-4 && take.peak <= 4.0 && (x == y || engine.playingTwoExciters());
                            if (! ok && failed++ == 0)
                                firstFail = juce::String (exciters[(size_t) x].name) + " -> " + exciters[(size_t) y].name + " at " + juce::String (amount, 1)
                                            + " (peak " + juce::String (take.peak, 4) + ")";
                        }
        check (failed == 0, "modal engine K2: every exciter pair at EXC MORPH 0.5 and 1 is finite, sounding and bounded (" + juce::String (failed)
                                + " of " + juce::String (takes) + " fail; " + firstFail + ")");
    }

    // Bow to Hammer at 0.5: the bow keeps bowing (a held note) and the hammer strikes once at the onset.
    {
        ModalEngine bowOnly, mixed;
        bowOnly.prepare (rate);
        mixed.prepare (rate);
        std::vector<float> a, c;
        renderEngine (bowOnly, 0, 0, 2, midiHz (48), 0.9f, 2.0, 0.0, {}, &a);
        renderMorph (mixed, 0, 0, 2, { 2, 0.5f, 0, 0.0f }, midiHz (48), 0.9f, 2.0, 0.0, {}, &c);
        const auto window = [] (const std::vector<float>& x, double from, double to)
        {
            auto sum = 0.0;
            for (auto i = (size_t) (from * rate); i < (size_t) (to * rate); ++i)
                sum += (double) x[i] * x[i];
            return std::sqrt (sum / ((to - from) * rate));
        };
        const auto onset = db (window (c, 0.0, 0.03)) - db (window (a, 0.0, 0.03));
        const auto held = db (window (c, 1.5, 2.0));
        if (verbose)
            std::cout << "INFO: Bow -> Hammer 0.5: onset " << juce::String (onset, 1) << " dB over the bow alone; held "
                      << juce::String (held - db (window (a, 1.5, 2.0)), 1) << " dB against it" << std::endl;
        check (onset > 3.0 && held > db (window (a, 1.5, 2.0)) - 12.0, "modal engine K2: Bow -> Hammer at 0.5 strikes at the onset ("
                                                                         + juce::String (onset, 1) + " dB) and keeps bowing");
    }

    // BUZZ at its top under both morphs moving (bowed into Bell -> Glass, Bow -> Breath): finite and bounded.
    {
        Knobs howl;
        howl.buzz = 1.0f;
        howl.grip = 1.0f;
        howl.speed = 1.0f;
        auto worst = 0.0;
        auto finite = true;
        for (const auto note : { 36, 48, 60, 72 })
            for (const auto string : { 0, 5 })
            {
                ModalEngine engine;
                engine.prepare (rate);
                const auto take = renderMorph (engine, 0, string, 8, {}, midiHz (note), 1.0f, 2.0, 0.5, howl, nullptr, [] (int i, ModalEngine& e)
                {
                    const auto t = (float) i / (float) rate;
                    e.setMorph (4, 0.5f + 0.5f * std::sin (3.0f * t), 9, 0.5f - 0.5f * std::cos (4.0f * t));
                });
                finite = finite && take.finite;
                worst = std::max (worst, take.peak);
            }
        check (finite && worst <= 4.0, "modal engine K2: BUZZ at its top under moving morphs stays finite and bounded (peak " + juce::String (worst, 3) + ")");
    }

    // A route from a per-note source (velocity) into MORPH: each voice reads its own MORPH.
    {
        double levels[2] {};
        juce::AudioBuffer<float> takes[2];
        for (int which = 0; which < 2; ++which)
        {
            IlanaSynthAudioProcessor p;
            setUpPatch (p, 14, 1, 0, 2);
            setParam (p, "osc1_me_body_b", 8.0f);
            if (which == 1)
            {
                setParam (p, "mod1_src", 6.0f);   // Velocity
                setParam (p, "mod1_dst", (float) Mod::destinationForParamId ("osc1_me_morph"));
                setParam (p, "mod1_amt", 1.0f);
            }
            p.runAsyncUpdateForTest();
            takes[which] = renderPatch (p, { { 0.0, { 57 } }, { 0.8, {} } }, 1.0);
            levels[which] = rmsOf (takes[which], 0.0, 0.8);
        }
        auto difference = 0.0;
        for (int i = 0; i < takes[0].getNumSamples(); ++i)
            difference = std::max (difference, (double) std::abs (takes[0].getSample (0, i) - takes[1].getSample (0, i)));
        Mod::Slot slot;
        slot.source = Mod::Source::Velocity;
        slot.destination = Mod::destinationForParamId ("osc1_me_morph");
        slot.depth = 1.0f;
        check (isVoiceKnobSlot (slot) && difference > 1.0e-3 && levels[1] > 0.0,
               "modal engine K2: velocity into MORPH is a per-voice route that moves the body (largest change " + juce::String (difference, 4) + ")");
    }

    // CPU of one voice (printed, not failed): K1's default note against
    // MORPH 0.5 (Violin -> Bell, still and swept by an LFO) and EXC MORPH 0.5
    // (Bow -> Hammer), A3, 4 s held, best of 3.
    {
        const auto seconds = 4.0;
        const auto time = [&] (const Morph& m, int body, bool sweep)
        {
            auto best = 1.0e9;
            auto slots = 0;
            for (int pass = 0; pass < 3; ++pass)
            {
                ModalEngine engine;
                engine.prepare (rate);
                const auto start = juce::Time::getMillisecondCounterHiRes();
                if (sweep)
                    renderMorph (engine, 0, 0, body, m, 220.0, 0.8f, seconds, 0.0, {}, nullptr, [&] (int i, ModalEngine& e)
                    {
                        e.setMorph (m.exciterB, m.excMorph, m.bodyB, 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) rate));
                    });
                else
                    renderMorph (engine, 0, 0, body, m, 220.0, 0.8f, seconds, 0.0);
                best = std::min (best, juce::Time::getMillisecondCounterHiRes() - start);
                slots = engine.bodyCount();
            }
            return std::make_pair (best, slots);
        };
        const auto k1 = time ({}, 0, false);
        const auto still = time ({ 0, 0.0f, 8, 0.5f }, 0, false);
        const auto swept = time ({ 0, 0.0f, 8, 0.5f }, 0, true);
        const auto twoExciters = time ({ 2, 0.5f, 0, 0.0f }, 0, false);
        const auto both = time ({ 2, 0.5f, 8, 0.5f }, 0, true);
        const auto percent = [seconds] (double ms) { return juce::String (100.0 * ms / 1000.0 / seconds, 3) + " %"; };
        const auto times = [&] (double ms) { return " (x" + juce::String (ms / k1.first, 2) + ")"; };
        std::cout << "INFO: CPU one voice (of one core), bow/gut A3: K1 violin " << percent (k1.first) << " (" << k1.second << " body modes); MORPH 0.5 violin -> bell "
                  << percent (still.first) << times (still.first) << " (" << still.second << " slots), swept " << percent (swept.first) << times (swept.first)
                  << "; EXC MORPH 0.5 bow -> hammer " << percent (twoExciters.first) << times (twoExciters.first) << "; both, swept "
                  << percent (both.first) << times (both.first) << std::endl;
    }
}

#include "ModalPartsTests.inc"
