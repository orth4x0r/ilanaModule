#pragma once

#include "../dsp/StepFade.h"
#include <cstring>

// One effects engine: every effect type's memory (delay lines, filters,
// envelopes, phases, ramps) and the code that runs it (roadmap step 17,
// "every node owns its state", docs/ROUTING-CPU.md A4).
//
// The rack's slots share the processor's main engine, one set of state per
// effect type, as they always did, so a patch that never asks for more renders
// exactly as before. A slot made its own INSTANCE of an effect gets an engine
// of its own (FxInstances.h), so two Delays or two Reverbs no longer share a
// delay line. The engine reads its knobs through its FxHost; the processor's
// answers with getParam, which, while an instance runs, gives that instance's
// own values (readParam's per-thread override), so the code is the same for both.
//
// Included at the end of PluginProcessor.h (it is a nested class and needs the
// processor's ParamRef, BlockRamp and FxRamp).
// What an engine reads from whatever runs it: its knobs (by ID), the mod
// matrix's FX destinations, the EQ's settings, and the clock and buffers the
// effects share. The processor's (ProcessorFxHost) answers exactly as the
// processor did before the engine had a host; ilanaModule's FX boxes give
// each box its own.
struct IlanaSynthAudioProcessor::FxHost
{
    FxHost (double& sampleRate, std::atomic<double>& bpm, std::atomic<double>& ppq, std::atomic<bool>& playing,
            juce::Random& random, juce::AudioBuffer<float>& dry, int& drySamples, int& chunkStart,
            std::array<ParamRef, 16>& tapSteps, std::array<ParamRef, 16>& gateSteps, std::atomic<int>& euclidStep)
        : currentSampleRate (sampleRate), currentBpm (bpm), hostPpq (ppq), hostPlaying (playing),
          lfoRandom (random), liveDry (dry), liveInputSamples (drySamples), fxChunkStart (chunkStart),
          tapStepIds (tapSteps), gateStepIds (gateSteps), euclidDisplayStep (euclidStep)
    {
    }
    virtual ~FxHost() = default;

    virtual float getParam (const char* id) const = 0;
    virtual float getParam (const ParamRef& ref) const = 0;
    virtual float getFxMod (Mod::Destination destination, float depth) const = 0;
    virtual EqSettings getEqSettings() const = 0;
    // Whether a knob runs through values (not a switch or a list): one that
    // moved is then eased across the block (FxEngine::processSlot).
    virtual bool isContinuous (const char* id) const = 0;

    double& currentSampleRate;
    std::atomic<double>& currentBpm;
    std::atomic<double>& hostPpq;
    std::atomic<bool>& hostPlaying;
    juce::Random& lfoRandom;
    juce::AudioBuffer<float>& liveDry;
    int& liveInputSamples;
    int& fxChunkStart;
    std::array<ParamRef, 16>& tapStepIds;
    std::array<ParamRef, 16>& gateStepIds;
    std::atomic<int>& euclidDisplayStep;
};

class IlanaSynthAudioProcessor::FxEngine
{
public:
    explicit FxEngine (FxHost& hostToUse)
        : host (hostToUse),
          currentSampleRate (hostToUse.currentSampleRate),
          currentBpm (hostToUse.currentBpm),
          hostPpq (hostToUse.hostPpq),
          hostPlaying (hostToUse.hostPlaying),
          lfoRandom (hostToUse.lfoRandom),
          liveDry (hostToUse.liveDry),
          liveInputSamples (hostToUse.liveInputSamples),
          fxChunkStart (hostToUse.fxChunkStart),
          tapStepIds (hostToUse.tapStepIds),
          gateStepIds (hostToUse.gateStepIds),
          euclidDisplayStep (hostToUse.euclidDisplayStep)
    {
    }

    // The effects' part of prepareToPlay, and of a patch change (cutPatchTails).
    void prepare (double sampleRate, int samplesPerBlock, int expectedBlockSize);
    void reset();
    void resetMemoryOf (int type); // one effect type's memory only (a shared engine)
    void resetRamps() noexcept
    {
        for (auto& ramp : fxRamps)
            ramp.reset();
        for (auto& list : knobGlides)
            list.count = 0;
        switchWas.fill (-1);
        for (auto& fades : swapFades)
            for (auto& fade : fades)
                fade.reset();
    }

    void processSlot (int type, juce::AudioBuffer<float>& buffer);

    // The effect starts after a pause: its last output is no longer what was heard.
    void forgetOutput (int type)
    {
        if (juce::isPositiveAndBelow (type, numGlideTypes))
            for (auto& fade : swapFades[(size_t) type])
                fade.reset();
    }

    // What an effect that fades in or out hears: its input fades with it, in
    // the half where its own sound is faint. A delay line that starts or
    // stops on a full-level sound keeps that edge, and plays it as a click.
    // (Not Stutter or Freeze: they would loop the fade.)
    static void fadeInput (int type, juce::AudioBuffer<float>& buffer, bool entering)
    {
        if (type == 10 || type == 12)
            return;
        const auto half = buffer.getNumSamples() / 2;
        buffer.applyGainRamp (entering ? 0 : buffer.getNumSamples() - half, half, entering ? 0.0f : 1.0f, entering ? 1.0f : 0.0f);
    }

    // Makes an Airwindows algorithm ahead of its use (off the audio thread).
    void preloadAirwindows (int algorithm) { airwindowsModule.preload (algorithm); }
    void preloadAirwindowsCategory (int category, int choice);

    void loadReverbIr (const juce::File& file);
    // The patch's impulse response on this engine: loads it when it differs
    // from what this engine holds (an empty path: none, IR plays dry).
    void syncReverbIr (const juce::String& path);

    // Live readings for a picture (any thread): what the processor's display
    // getters read, for a host that runs its own engines (ilanaModule's boxes).
    float compressorGain() const { return compGainReduction.load(); }
    float limiterGain() const { return limiterGainReduction.load(); }
    float ottGain (int band) const { return ottBandGain[(size_t) juce::jlimit (0, 2, band)].load(); }
    float vocoderBand (int band) const
    {
        return juce::isPositiveAndBelow (band, (int) vocoderBandDisplay.size()) ? vocoderBandDisplay[(size_t) band].load() : 0.0f;
    }
    void freezeBandLevels (std::array<float, SpectralFreeze::numBands>& out) const { freeze.getBands (out); }

private:
    friend class IlanaSynthAudioProcessor;

    FxHost& host;
    double& currentSampleRate;
    std::atomic<double>& currentBpm;
    std::atomic<double>& hostPpq;
    std::atomic<bool>& hostPlaying;
    juce::Random& lfoRandom;
    juce::AudioBuffer<float>& liveDry;
    int& liveInputSamples;
    int& fxChunkStart;
    std::array<ParamRef, 16>& tapStepIds;
    std::array<ParamRef, 16>& gateStepIds;
    std::atomic<int>& euclidDisplayStep;

    // The effects read their knobs here. Each effect's list remembers what it
    // read: when a knob moved since the last block (automation, a route, a
    // hand), processSlot runs the block in short pieces and these give the
    // knob's value along the way, so it glides instead of stepping once a
    // block. While nothing moves they are the host's values, untouched.
    struct KnobGlide
    {
        const void* key = nullptr;      // the ID literal, the ParamRef or the EQ / route it stands for
        const char* id = nullptr;       // a knob by its ID
        const ParamRef* ref = nullptr;  // a knob by its reference
        int destination = -1;           // a route into the effect (getFxMod)
        float depth = 0.0f;
        bool continuous = false;
        float from = 0.0f, to = 0.0f;
    };
    struct KnobGlideList
    {
        std::array<KnobGlide, 28> knobs;
        int count = 0;
        EqSettings eqFrom, eqTo;
        bool eqRead = false;
        bool listMoved = false; // a switch or a list read by the effect changed since the last block
    };
    static constexpr int glideChunk = 32;
    static constexpr int numGlideTypes = 64;
    mutable std::array<KnobGlideList, (size_t) numGlideTypes> knobGlides;
    mutable KnobGlideList* glideList = nullptr; // the running effect's
    bool knobsMoving = false;
    float glidePosition = 1.0f;

    float readKnob (const KnobGlide& knob) const
    {
        return knob.ref != nullptr ? host.getParam (*knob.ref)
               : knob.id != nullptr ? host.getParam (knob.id)
                                    : host.getFxMod ((Mod::Destination) knob.destination, knob.depth);
    }
    float glided (const KnobGlide& wanted) const;
    bool findMovedKnobs (KnobGlideList& list) const;
    void runEffect (int type, juce::AudioBuffer<float>& buffer);
    void runWithKnobs (int type, juce::AudioBuffer<float>& buffer);
    std::array<std::array<StepFade, 2>, (size_t) numGlideTypes> swapFades; // another algorithm or type picked under a sound

    // An effect's own ON switch (the types whose whole sound hangs on it):
    // flipped while it plays, the effect runs on through that block as if on
    // and fades in or out, instead of cutting.
    static const char* onSwitchOf (int type);
    const char* heldOn = nullptr; // the switch read as on while it fades
    std::array<signed char, (size_t) numGlideTypes> switchWas = unknownSwitches();
    juce::AudioBuffer<float> switchDry;
    static std::array<signed char, (size_t) numGlideTypes> unknownSwitches()
    {
        std::array<signed char, (size_t) numGlideTypes> all;
        all.fill (-1);
        return all;
    }

    float getParam (const char* id) const
    {
        if (heldOn != nullptr && std::strcmp (heldOn, id) == 0)
            return 1.0f;
        KnobGlide knob;
        knob.key = id;
        knob.id = id;
        return glided (knob);
    }
    float getParam (const ParamRef& ref) const
    {
        KnobGlide knob;
        knob.key = &ref;
        knob.ref = &ref;
        return glided (knob);
    }
    float getFxMod (Mod::Destination destination, float depth) const
    {
        KnobGlide knob;
        knob.destination = (int) destination;
        knob.depth = depth;
        return glided (knob);
    }
    EqSettings getEqSettings() const;

    void processAmp (juce::AudioBuffer<float>& buffer);
    void processDrive (juce::AudioBuffer<float>& buffer);
    void processCrush (juce::AudioBuffer<float>& buffer);
    void processCompressor (juce::AudioBuffer<float>& buffer);
    void processComb (juce::AudioBuffer<float>& buffer);
    void processPhaser (juce::AudioBuffer<float>& buffer);
    void processChorus (juce::AudioBuffer<float>& buffer);
    void processHaas (juce::AudioBuffer<float>& buffer);
    void processDelay (juce::AudioBuffer<float>& buffer);
    void processStutter (juce::AudioBuffer<float>& buffer);
    void processSmear (juce::AudioBuffer<float>& buffer);
    void processFreeze (juce::AudioBuffer<float>& buffer);
    void processReverb (juce::AudioBuffer<float>& buffer);
    void processFlanger (juce::AudioBuffer<float>& buffer);
    void processDimension (juce::AudioBuffer<float>& buffer);
    void processGate (juce::AudioBuffer<float>& buffer);
    void processTapeStop (juce::AudioBuffer<float>& buffer);
    void processTilt (juce::AudioBuffer<float>& buffer);
    void processUtility (juce::AudioBuffer<float>& buffer);
    void processAirwindows (juce::AudioBuffer<float>& buffer);
    void processAirwindowsCategory (juce::AudioBuffer<float>& buffer, int category);
    void processVocoder (juce::AudioBuffer<float>& buffer);
    void processOtt (juce::AudioBuffer<float>& buffer);
    void processLimiter (juce::AudioBuffer<float>& buffer);
    void processWidener (juce::AudioBuffer<float>& buffer);
    void processTremolo (juce::AudioBuffer<float>& buffer);
    void processFreqShift (juce::AudioBuffer<float>& buffer);
    void processRingMod (juce::AudioBuffer<float>& buffer);
    void processOctaver (juce::AudioBuffer<float>& buffer);
    void processVowel (juce::AudioBuffer<float>& buffer);
    void processFeedback (juce::AudioBuffer<float>& buffer);
    void processEq (juce::AudioBuffer<float>& buffer);
    void processFilter (juce::AudioBuffer<float>& buffer);

    //==========================================================================
    // State (moved verbatim from the processor; same initial values).
    int crushCounter = 0;
    float crushHold[2] { 0.0f, 0.0f };
    float delayDampState[2] { 0.0f, 0.0f };

    juce::AudioBuffer<float> stutterBuffer;
    int stutterLength = 0;
    int stutterWrite = 0;
    int stutterRead = 0;
    bool stutterRecording = false;
    bool stutterWasOn = false;
    // Waiting for sound to capture (switched on, or the playing stopped);
    // the loop's fade-out once its input has been silent a whole loop.
    bool stutterArmed = false;
    int stutterSilent = 0;
    float stutterFade = 1.0f;

    // The Airwindows module (FX type 30): only the chosen algorithm runs.
    airwindows::Module airwindowsModule;
    ParamRef awAlgoRef { "fx_aw_algo" }, awMixRef { "fx_aw_mix" };
    std::array<ParamRef, airwindows::Module::numKnobs> awKnobRefs { ParamRef ("fx_aw_p1"), ParamRef ("fx_aw_p2"),
        ParamRef ("fx_aw_p3"), ParamRef ("fx_aw_p4"), ParamRef ("fx_aw_p5") };
    std::vector<float> airwindowsMonoRight;
    // The Airwindows category modules (FX types 32-41), one engine each;
    // their refs: algo, p1..p5, mix.
    std::array<airwindows::Module, numAwCategories> awCategoryModules;
    std::array<std::array<ParamRef, 7>, numAwCategories> awCategoryRefs = makeAwCategoryRefs();
    // The vocoder (FX type 31).
    Vocoder vocoder;
    std::vector<float> vocoderModulator;
    ParamRef vocSourceRef { "fx_voc_source" }, vocBandsRef { "fx_voc_bands" }, vocWidthRef { "fx_voc_width" },
        vocAttackRef { "fx_voc_attack" }, vocReleaseRef { "fx_voc_release" }, vocFormantRef { "fx_voc_formant" },
        vocUnvoicedRef { "fx_voc_unvoiced" }, vocRateRef { "fx_voc_rate" }, vocLevelRef { "fx_voc_level" },
        vocMixRef { "fx_voc_mix" };
    std::array<std::atomic<float>, 24> vocoderBandDisplay {};

    juce::dsp::Chorus<float> chorus;
    juce::dsp::Phaser<float> phaser;
    juce::dsp::Convolution convolution;
    std::atomic<bool> reverbIrLoaded { false };
    juce::String reverbIrPath; // what loadReverbIr last loaded here (message thread)
    static constexpr double maxDelaySeconds = 8.5; // the delay line and the stutter loop
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> delayLine { 96000 };
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> combLine { 96000 };
    FreeverbFast reverb; // juce::Reverb, bit for bit, without the divisions
    RoomReverb naturalRoom; // (the Natural type, RoomReverb.h)

    GranularPitchShift tapeShift[2];
    GranularPitchShift shimmerShift[2];
    GranularSmear smear[2];
    SpectralFreeze freeze; // both channels in one FFT pair

    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> haasLine { 4800 };
    float compEnvelope[2] { 0.0f, 0.0f };
    float ampLowState[2] { 0.0f, 0.0f };
    float ampHighState[2] { 0.0f, 0.0f };

    double wowPhase = 0.0;

    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> flangerLine { 4800 };
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> dimLine { 9600 };
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> springComb { 4800 };
    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::Linear> feedbackLine { 9600 };
    float feedbackState[2] {};
    double stutterPosition = 0.0;
    float stutterRate = 1.0f;
    double flangerPhase = 0.0;
    double dimPhase = 0.0;
    double tremoloPhase = 0.0;
    // Tremolo S&H (shape 5): a new random level each cycle, its own generator
    // (fixed seed, restarted with the phase), eased over ~2 ms so steps don't click.
    juce::Random tremoloRandom { 0x7e301d };
    float tremoloHeld = 0.0f, tremoloEased = 0.0f;
    double shifterPhase = 0.0;
    double ringPhase = 0.0;
    double gatePhase = 0.0;
    double gateLastPpq = std::numeric_limits<double>::quiet_NaN(); // the host beat the gate last saw
    long long gateSamplesSincePpq = 0;
    float gateEnvelope = 1.0f;
    juce::uint16 gateRandomMask = 0xFFFF;
    int gateCycleCount = 8;
    int gateLastStep = -1;
    std::atomic<int> gateDisplayStep { -1 };

    float tapeStopRate = 1.0f;
    juce::AudioBuffer<float> tapeStopBuffer;
    int tapeStopWrite = 0;
    double tapeStopRead = 0.0;
    float tapeStopLagFade = 1.0f; // 1 = playing the lagging tape; fades to 0 to rejoin live
    float tiltLowState[2] {};

    // FILTER (type 42): one voice filter per side, the cutoff glided in
    // octaves (a jump would click), and its knobs.
    FilterUnit filterUnits[2];
    float filterOctaves[2] {};
    bool filterGlideStarted = false;
    ParamRef filterTypeRef { "fx_filter_type" }, filterSlopeRef { "fx_filter_slope" }, filterCutoffRef { "fx_filter_cutoff" },
        filterResoRef { "fx_filter_reso" }, filterDriveRef { "fx_filter_drive" }, filterMorphRef { "fx_filter_morph" },
        filterSpreadRef { "fx_filter_spread" };
    float tiltHighState[2] {};
    std::array<BlockRamp, (size_t) FxRamp::Count> fxRamps;

    float ottLowState[2][2] {};
    float ottHighState[2][2] {};
    float ottEnvelope[2][3] {};
    float limiterEnvelope[2] {};
    float shifterAllpass[2] {};
    float shifterDelay[2] {};
    float gatedReverbEnvelope = 0.0f;
    float duckEnvelope = 0.0f;
    GranularPitchShift octaverShift[2];
    Biquad eqBands[2][3];
    Svf vowelFilters[2][3];
    juce::AudioBuffer<float> reverbScratch;
    // KEEP DRY's wet copy, and how long its wet is still added after MIX
    // reaches 0 (review 7); reverbWetOnly while that copy is processed.
    juce::AudioBuffer<float> reverbDryScratch;
    int reverbKeepDryHold = 0;
    bool reverbWetOnly = false;
    bool reverbCopying = false; // (running on that copy)
    std::atomic<float> compGainReduction { 1.0f };
    std::atomic<float> limiterGainReduction { 1.0f };
    std::array<std::atomic<float>, 3> ottBandGain { 1.0f, 1.0f, 1.0f };

    JUCE_DECLARE_NON_COPYABLE (FxEngine)
};
