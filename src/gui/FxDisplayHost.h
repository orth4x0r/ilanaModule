#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

#include "../PluginProcessor.h"

// Where an FX picture reads its effect: the knobs (and their ranges), the
// mod that moves them, the tempo and the engine's live meters. ilanaSynth's
// processor answers for its FX rack (ProcessorFxDisplayHost, below); another
// plugin (ilanaModule's effect boxes) answers for its own engines.
struct FxDisplayHost
{
    virtual ~FxDisplayHost() = default;
    virtual juce::RangedAudioParameter* parameter (const juce::String& id) = 0;
    virtual const std::atomic<float>* rawValue (const juce::String& id) = 0;
    virtual float fxLfoOffset (int /*slot*/, const juce::String& /*id*/) const { return 0.0f; }
    virtual float modDisplay (int /*destination*/) const { return 0.0f; }
    virtual double bpm() const = 0;
    virtual float slotInLevel (int /*slot*/) const { return 0.0f; }
    virtual float outputPeak() const = 0;
    virtual float compGainReduction (int slot) const = 0;
    virtual float limiterGainReduction (int slot) const = 0;
    virtual float ottBandGain (int band, int slot) const = 0;
    virtual float vocoderBandLevel (int band, int slot) const = 0;
    virtual void freezeBands (std::array<float, SpectralFreeze::numBands>& out, int slot) const = 0;
    virtual void beginEdit (const juce::String& /*what*/) {}
    virtual void endEdit() {}
};

struct ProcessorFxDisplayHost final : FxDisplayHost
{
    explicit ProcessorFxDisplayHost (IlanaSynthAudioProcessor& p) : processor (p) {}
    juce::RangedAudioParameter* parameter (const juce::String& id) override { return processor.apvts.getParameter (id); }
    const std::atomic<float>* rawValue (const juce::String& id) override { return processor.apvts.getRawParameterValue (id); }
    float fxLfoOffset (int slot, const juce::String& id) const override { return processor.getFxLfoOffset (slot, id); }
    float modDisplay (int destination) const override { return processor.getModDisplay (destination); }
    double bpm() const override { return processor.getCurrentBpm(); }
    float slotInLevel (int slot) const override { return processor.getFxSlotInLevel (slot); }
    float outputPeak() const override { return processor.getOutputPeak(); }
    float compGainReduction (int slot) const override { return processor.getCompGainReduction (slot); }
    float limiterGainReduction (int slot) const override { return processor.getLimiterGainReduction (slot); }
    float ottBandGain (int band, int slot) const override { return processor.getOttBandGain (band, slot); }
    float vocoderBandLevel (int band, int slot) const override { return processor.getVocoderBandLevel (band, slot); }
    void freezeBands (std::array<float, SpectralFreeze::numBands>& out, int slot) const override { processor.getFreezeBands (out, slot); }
    void beginEdit (const juce::String& what) override { processor.beginEdit (what); }
    void endEdit() override { processor.endEdit(); }
    IlanaSynthAudioProcessor& processor;
};
