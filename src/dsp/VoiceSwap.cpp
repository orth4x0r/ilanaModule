#include "Voice.h"

// A sound swapped for another under a held note (StepFade.h): what counts as a
// swap, and the render around which the cut is taken out.

bool Voice::swapsSound (const VoiceParams& a, const VoiceParams& b)
{
    for (int osc = 0; osc < VoiceParams::numOscillators; ++osc)
    {
        const auto &x = a.oscillators[(size_t) osc], &y = b.oscillators[(size_t) osc];
        if (x.baseTable != y.baseTable || x.spectralMode != y.spectralMode || x.frameBlend != y.frameBlend
            || x.warpMode != y.warpMode || x.warpMode2 != y.warpMode2 || x.pdEnv != y.pdEnv
            || x.route != y.route || x.ampEnv != y.ampEnv || x.tuneMode != y.tuneMode || x.feedbackType != y.feedbackType
            || x.unison != y.unison || x.unisonMode != y.unisonMode
            || x.stringMode != y.stringMode || x.stringExcite != y.stringExcite || x.stringSlap != y.stringSlap
            || x.sampleMode != y.sampleMode || x.sample != y.sample || x.sampleReverse != y.sampleReverse
            || x.granularMode != y.granularMode || x.liveMode != y.liveMode)
            return true;
    }
    return a.filter1.type != b.filter1.type || a.filter1.slope24 != b.filter1.slope24
           || a.filter2.type != b.filter2.type || a.filter2.slope24 != b.filter2.slope24
           || a.fmMode != b.fmMode || a.hardSync != b.hardSync || a.bodyType != b.bodyType
           || a.bodyCouplingMode != b.bodyCouplingMode || a.noiseType != b.noiseType || a.fmNoiseType != b.fmNoiseType
           || a.subOscRoute != b.subOscRoute || a.subOscTable != b.subOscTable
           || a.west.mode != b.west.mode || a.west.position != b.west.position || a.west.stages != b.west.stages
           || a.west.source != b.west.source;
}

// A voice adds to what is in the buffer, so its own samples are what it added.
void Voice::renderNextBlock (juce::AudioBuffer<float>& outputBuffer, int startSample, int numSamples)
{
    if (numSamples <= 0 || ! isVoiceActive())
    {
        soundSwapped = false;
        for (auto& fade : swapFade)
            fade.reset();
        return renderVoice (outputBuffer, startSample, numSamples);
    }

    const auto channels = juce::jmin (2, outputBuffer.getNumChannels());
    const auto end = startSample + numSamples - 1, secondToLast = juce::jmax (startSample, end - 1);
    const auto fading = soundSwapped || swapFade[0].running() ? juce::jmin (numSamples, StepFade::length) : 0;
    float mixed[2][StepFade::length], mixedEnd[2][2] {};
    for (int channel = 0; channel < channels; ++channel)
    {
        const auto* data = outputBuffer.getReadPointer (channel);
        std::copy (data + startSample, data + startSample + fading, mixed[channel]);
        mixedEnd[channel][0] = data[secondToLast];
        mixedEnd[channel][1] = data[end];
    }

    renderVoice (outputBuffer, startSample, numSamples);

    for (int channel = 0; channel < channels; ++channel)
    {
        auto* data = outputBuffer.getWritePointer (channel);
        auto& fade = swapFade[channel];
        if (soundSwapped)
            fade.swapped();
        for (int i = 0; i < fading && fade.running(); ++i)
            data[startSample + i] = mixed[channel][i] + fade.process (data[startSample + i] - mixed[channel][i]);
        fade.remember (data[secondToLast] - mixedEnd[channel][0], data[end] - mixedEnd[channel][1]);
    }
    soundSwapped = false;
}
