// The Wavetable box: ilanaSynth's full wavetable oscillator. Its UnisonBank
// (16 voices, SSE), the unison modes and blend, frame / warp spread, two warp
// stages (the second can be FM / Ring / FM Noise from the WARP input), the
// spectral warps and FRAME BLEND Spectral (copies built on a worker by
// Tables::spectral), the chord stacks, pan, semitone / ratio / fixed tuning,
// scale quantise and level key scaling. The voice's layout math is
// VoiceInternal.h's and Voice::updateUnisonLayout's.
#include "Module.h"
#include "Tables.h"
#include "Capture.h"

#include "dsp/Generative.h"
#include "dsp/NoiseColours.h"
#include "dsp/SpectralWarp.h"
#include "dsp/UnisonBank.h"
#include "dsp/VoiceInternal.h"

#include <algorithm>
#include <cmath>

namespace ilm
{
namespace
{
std::vector<std::string> toStrings (const juce::StringArray& a)
{
    std::vector<std::string> out;
    for (auto& s : a) out.push_back (s.toStdString());
    return out;
}
ParamDef knob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {}, bool log = false)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit); p.logScale = log;
    return p;
}
ParamDef choice (std::string id, std::string name, std::vector<std::string> choices, int def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = 0; p.max = (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}
ParamDef steps (std::string id, std::string name, int from, int to, int def)
{
    ParamDef p = knob (std::move (id), std::move (name), (float) from, (float) to, (float) def);
    p.kind = ParamKind::Choice;
    for (int v = from; v <= to; ++v) p.choices.push_back (std::to_string (v));
    return p;
}

class WavetableModule : public Module
{
public:
    enum { pTable, pPos, pWarp, pWarpAmt, pOct, pSemi, pFine, pUnison, pDetune, pSpread, pLevel, pFm,
           pWarp2, pWarp2Amt, pUniMode, pUniBlend, pUniFrame, pUniWarp, pSpectral, pSpectralAmt, pFrameBlend,
           pTune, pRatio, pFixedHz, pScale, pScaleRoot, pKeyLevel, pChord, pPan, pFmMode, pFeedback, pPhaseRand, pPitch, pFbType };
    static constexpr int maxLanes = UnisonBank::maxLanes;

    void seedVoice (int voice) override { random.setSeed (0x7a6e + voice * 7919); }
    void prepare (double sr) override
    {
        sampleRate = sr;
        Tables::startWorkers();
        bank.setSampleRate (sr);
        noise.prepare (sr);
        reset();
    }
    void warm (const float* params) override { Tables::warm ((int) params[pTable]); }
    void setData (const std::string& data) override
    {
        // "capture:N": the latest take of Capture slot N, cut into frames (CAPTURE).
        captureSlot.store (Capture::slotFromData (data), std::memory_order_release);
        own.store (captureSlot.load() >= 0 ? nullptr : Tables::fromData (data), std::memory_order_release);
    }
    void reset() override
    {
        const float rand = lastPhaseRand;
        for (int u = 0; u < maxLanes; ++u)
        {
            // ilanaSynth's start phases: eighths of a cycle, voices 9-16 in between, plus the jitter.
            auto phase = (u < 8 ? (double) u / 8.0 : (double) (u - 8) / 8.0 + 1.0 / 16.0) + (double) random.nextFloat() * rand;
            bank.resetPhase (u, phase - std::floor (phase));
        }
        bank.switchTableHard();
        previous = fbHistory = fbFiltered = 0.0f;
        noise.reset();
    }

    void process (const ProcessArgs& a) override
    {
        float* L = a.audioOut[0][0];
        float* R = a.audioOut[0][1];
        lastPhaseRand = a.param (pPhaseRand);
        const int capture = captureSlot.load (std::memory_order_acquire);
        const Wavetable* base = capture >= 0 ? Capture::table (capture) : own.load (std::memory_order_acquire);
        if (base == nullptr && capture < 0) base = Tables::get ((int) a.param (pTable));
        if (base == nullptr) { std::fill_n (L, a.n, 0.0f); std::fill_n (R, a.n, 0.0f); return; }

        // Spectral warp / blend: the worker's copy once it is built (the plain table until then).
        const int spectral = (int) a.param (pSpectral);
        const int frameBlend = (int) a.param (pFrameBlend);
        const Wavetable* table = base;
        bool fromCache = false;
        if (spectral > SpectralWarp::Off || frameBlend == FrameBlend::spectral)
            if (const auto* copy = Tables::spectral (base, spectral, (int) std::lround (std::clamp (a.param (pSpectralAmt), 0.0f, 1.0f) * 63.0f),
                                                      frameBlend == FrameBlend::spectral))
            {
                table = copy;
                fromCache = true;
            }
        bank.setWavetable (table, fromCache);

        const auto* note = a.connected[0] && a.notesIn[0] != nullptr ? a.notesIn[0] : a.voiceNote;
        const double noteHz = note != nullptr && note->note >= 0 ? note->hz : 130.8128; // C3 without a note
        const int midiNote = note != nullptr && note->note >= 0 ? note->note : 48;

        // The unison layout (Voice::updateUnisonLayout).
        const int lanes = std::clamp ((int) a.param (pUnison), 1, maxLanes);
        const int mode = (int) a.param (pUniMode);
        const int chord = (int) a.param (pChord);
        const float detune = std::clamp (a.param (pDetune), 0.0f, 200.0f);
        const float blend = std::clamp (a.param (pUniBlend), 0.0f, 1.0f);
        const float spread = std::clamp (a.param (pSpread), 0.0f, 1.0f);
        const float pan = std::clamp (a.param (pPan), -1.0f, 1.0f);
        double ratios[maxLanes];
        float gains[maxLanes], panL[maxLanes], panR[maxLanes];
        float power = 0.0f;
        for (int u = 0; u < lanes; ++u)
        {
            const float position = lanes > 1 ? std::clamp ((float) u / (float) (lanes - 1) * 2.0f - 1.0f, -1.0f, 1.0f) : 0.0f;
            const double offset = (double) chordInterval (chord, u) + (double) unisonStackInterval (mode, u, lanes)
                                  + unisonDetunePosition (mode, position) * (double) detune / 100.0;
            ratios[u] = std::exp2 (offset / 12.0);
            const bool centre = u == (lanes - 1) / 2 || u == lanes / 2;
            gains[u] = centre ? 1.0f : blend;
            power += gains[u] * gains[u];
            const float p = std::clamp (pan + (lanes > 1 ? spread * position : 0.0f), -1.0f, 1.0f);
            const float angle = (p * 0.5f + 0.5f) * juce::MathConstants<float>::halfPi;
            panL[u] = std::cos (angle);
            panR[u] = std::sin (angle);
        }
        const float norm = 1.0f / std::sqrt (std::max (1.0e-6f, power));
        for (int u = 0; u < lanes; ++u) gains[u] *= norm;
        bank.setWeights (gains, panL, panR, lanes);

        // Pitch: semitones (+ scale quantise), a ratio of the note, or a fixed pitch.
        const int tune = (int) a.param (pTune);
        const double semis = a.param (pOct) * 12.0 + a.param (pSemi) + a.param (pPitch);
        const double bendAndGlide = noteHz / (440.0 * std::exp2 ((midiNote - 69) / 12.0)); // the note's bend and glide as a factor
        double baseHz;
        if (tune == OscTuning::Fixed) baseHz = a.param (pFixedHz);
        else if (tune == OscTuning::Ratio) baseHz = noteHz * a.param (pRatio) * std::exp2 ((semis + a.param (pFine) / 100.0) / 12.0);
        else
        {
            double scaleShift = 0.0;
            if (const int scale = (int) a.param (pScale); scale > 0)
            {
                const int target = midiNote + (int) std::lround (semis);
                scaleShift = (double) (Scales::quantize (target, scale, (int) a.param (pScaleRoot)) - target);
            }
            baseHz = 440.0 * std::exp2 ((midiNote - 69 + semis + scaleShift + a.param (pFine) / 100.0) / 12.0) * bendAndGlide;
        }

        // Warps: stage one as the oscillator's own (FM / Ring / FM Noise take the WARP input),
        // stage two through the bank, or FM / Ring / FM Noise too.
        const int warp1 = (int) a.param (pWarp);
        const int warp2 = Warp::modeForStageTwoChoice ((int) a.param (pWarp2));
        const float warpAmt = std::clamp (a.param (pWarpAmt), 0.0f, 1.0f);
        const float warp2Amt = std::clamp (a.param (pWarp2Amt), 0.0f, 1.0f);
        bank.setWarp (warp1, warpAmt, a.n);
        bank.setWarp2 (warp2, warp2Amt, a.n);
        bank.setSpreads (a.param (pUniFrame), a.param (pUniWarp));
        bank.setFrequencies (baseHz, ratios, lanes);

        const float keyLevel = a.param (pKeyLevel);
        const float keyGain = keyLevel != 0.0f ? std::clamp (juce::Decibels::decibelsToGain (keyLevel * 6.0f * (midiNote - 60) / 12.0f, -120.0f), 0.0f, 4.0f) : 1.0f;
        const float fmAmt = a.param (pFm);
        const int fmMode = (int) a.param (pFmMode);
        const float feedback = a.param (pFeedback);
        const int fbType = (int) a.param (pFbType);
        const float fbCoeff = (float) (1.0 - std::exp (-6.283185307179586 * std::clamp (8.0 * baseHz, 500.0, 0.45 * sampleRate) / sampleRate));
        const float* fmL = a.audioIn[1][0];
        const float* fmR = a.audioIn[1][1];
        const float* wL = a.audioIn[2][0];
        const float* wR = a.audioIn[2][1];
        const bool stepped = frameBlend == FrameBlend::stepped;
        const bool usesNoise = warp1 == Warp::NoiseFm || warp2 == Warp::NoiseFm;

        for (int i = 0; i < a.n; ++i)
        {
            // FEEDBACK as ilanaSynth takes it: the last sample (Plain), the average of
            // the last two smoothed by a one-pole near 8x the pitch (Smooth), or
            // that average alone (DX7).
            const float fed = fbType == FmFeedback::Filtered ? fbFiltered
                              : fbType == FmFeedback::Dx7    ? 0.5f * (previous + fbHistory)
                                                             : previous;
            double fmIn = (double) fmAmt * 0.5 * (fmL[i] + fmR[i]) + (double) feedback * fed;
            const float source = 0.5f * (wL[i] + wR[i]);
            const float noiseIn = usesNoise ? noise.process (NoiseColours::white, random.nextFloat() * 2.0f - 1.0f) : 0.0f;
            const double phase = (fmMode == 0 ? fmIn : 0.0)
                                 + (warp1 == Warp::Fm ? (double) (warpAmt * source) : 0.0)
                                 + (warp1 == Warp::NoiseFm ? (double) (warpAmt * noiseIn) : 0.0)
                                 + (warp2 == Warp::Fm ? (double) (warp2Amt * source) : 0.0)
                                 + (warp2 == Warp::NoiseFm ? (double) (warp2Amt * noiseIn) : 0.0);
            const double rate = fmMode == 1 ? 1.0 + 4.0 * fmIn : fmMode == 2 ? std::exp2 (std::clamp (2.0 * fmIn, -4.0, 4.0)) : 1.0;
            const float ring = (warp1 == Warp::Ring ? 1.0f + (source - 1.0f) * warpAmt : 1.0f)
                               * (warp2 == Warp::Ring ? 1.0f + (source - 1.0f) * warp2Amt : 1.0f);
            const auto frames = WavetableOscillator::frameReadFor (bank.getWavetable(), std::clamp (a.paramAt (pPos, i), 0.0f, 1.0f), stepped);
            const auto sums = bank.render (phase, frames, rate, false);
            const float gain = std::clamp (a.paramAt (pLevel, i), 0.0f, 1.0f) * keyGain * ring;
            const float clamped = std::clamp (sums.mono * gain, -2.0f, 2.0f);
            if (fbType == FmFeedback::Filtered) fbFiltered += fbCoeff * (0.5f * (clamped + previous) - fbFiltered);
            fbHistory = previous;
            previous = clamped;
            L[i] = sums.left * gain;
            R[i] = sums.right * gain;
        }
    }

private:
    double sampleRate = 48000.0;
    UnisonBank bank;
    NoiseColours::Generator noise;
    float previous = 0.0f, lastPhaseRand = 0.0f, fbHistory = 0.0f, fbFiltered = 0.0f;
    std::atomic<const Wavetable*> own { nullptr };
    std::atomic<int> captureSlot { -1 };
    juce::Random random { 0x7a6e };
};
} // namespace

void addWavetableKind (std::vector<KindDef>& c)
{
    KindDef k; k.id = "wavetable"; k.name = "Wavetable"; k.category = "Oscillators";
    k.inputs = { { "notes", "Notes", PortType::Notes }, { "fm", "FM", PortType::Audio },
                 { "warp_in", "Warp In", PortType::Audio } }; // FM / Ring warps' source (ilanaSynth: the other oscillator)
    k.outputs = { { "out", "Out", PortType::Audio } };
    k.params = { choice ("table", "Table", Tables::names(), 0), knob ("pos", "Position", 0, 1, 0),
                 choice ("warp", "Warp", toStrings (Warp::getNames()), 0), knob ("warp_amt", "Amount", 0, 1, 0),
                 steps ("oct", "Octave", -4, 4, 0), steps ("semi", "Semi", -24, 24, 0), knob ("fine", "Fine", -100, 100, 0, "ct"),
                 steps ("unison", "Unison", 1, 16, 1), knob ("detune", "Detune", 0, 200, 15, "ct"), knob ("spread", "Spread", 0, 1, 0.5f),
                 knob ("level", "Level", 0, 1, 0.7f), knob ("fm_amt", "FM", 0, 4, 0),
                 // Appended: the rest of ilanaSynth's oscillator.
                 choice ("warp2", "Stage 2", toStrings (Warp::getStageTwoNames()), 0), knob ("warp2_amt", "Amount 2", 0, 1, 0),
                 choice ("uni_mode", "Unison Mode", toStrings (UnisonMode::getNames()), 0), knob ("uni_blend", "Blend", 0, 1, 1),
                 knob ("uni_frame", "Frame Spr", 0, 1, 0), knob ("uni_warp", "Warp Spr", 0, 1, 0),
                 choice ("spectral", "Spectral", toStrings (SpectralWarp::getNames()), 0), knob ("spectral_amt", "Amount", 0, 1, 0.5f),
                 choice ("frame_blend", "Frame Blend", { "Crossfade", "Spectral", "Stepped" }, 0),
                 choice ("tune", "Tuning", toStrings (OscTuning::getModeNames()), 0),
                 knob ("ratio", "Ratio", 0.0625f, 32, 1, "x", true), knob ("fixed_hz", "Fixed", 1, 20000, 440, "Hz", true),
                 choice ("scale", "Scale", toStrings (Scales::getNames()), 0), choice ("scale_root", "Root", toStrings (Scales::getRootNames()), 0),
                 knob ("key_level", "Key Level", -1, 1, 0),
                 choice ("chord", "Chord", { "Off", "Octave", "Fifth", "Power", "Major", "Minor", "Sus4" }, 0),
                 knob ("pan", "Pan", -1, 1, 0), choice ("fm_mode", "FM Mode", { "Phase", "Through-Zero", "Exponential" }, 0),
                 knob ("feedback", "Feedback", 0, 1, 0), knob ("phase_rand", "Phase Random", 0, 1, 0),
                 // A smooth pitch offset for modulation (SEMI steps): ilanaSynth's pitch routes land here.
                 knob ("pitch", "Pitch", -48, 48, 0, "st"),
                 // Appended: how FEEDBACK is taken (ilanaSynth's FB TYPE; Cross Pair plays as Plain in one box).
                 choice ("fb_type", "FB Type", { "Plain", "Smooth", "Cross Pair", "DX7" }, 0) };
    k.params[8].skew = 0.6f;
    k.runMode = RunMode::PerNoteDefault;
    k.create = [] { return std::make_unique<WavetableModule>(); };
    c.push_back (k);
}
} // namespace ilm
