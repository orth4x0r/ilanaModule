#include "ProcessorInternal.h"

// How an effect is run while something in it moves (FxEngine.h): a moved knob
// glides over the block, its ON switch fades, and another type or algorithm
// takes over without a click.

float IlanaSynthAudioProcessor::FxEngine::glided (const KnobGlide& wanted) const
{
    if (glideList == nullptr)
        return readKnob (wanted);

    auto& list = *glideList;
    for (int k = 0; k < list.count; ++k)
    {
        auto& knob = list.knobs[(size_t) k];
        if (knob.key != wanted.key || knob.destination != wanted.destination)
            continue;
        if (knobsMoving)
            return knob.from + (knob.to - knob.from) * glidePosition;
        return knob.to = readKnob (wanted);
    }

    const auto value = readKnob (wanted);
    if (list.count < (int) list.knobs.size())
    {
        auto& knob = list.knobs[(size_t) list.count++];
        knob = wanted;
        knob.continuous = wanted.destination >= 0 || host.isContinuous (wanted.ref != nullptr ? wanted.ref->toRawUTF8() : wanted.id);
        knob.from = knob.to = value;
    }
    return value;
}

// Each knob's way through this block: from what the effect last heard to what
// the host says now (a switch or a list goes there at once).
bool IlanaSynthAudioProcessor::FxEngine::findMovedKnobs (KnobGlideList& list) const
{
    auto moved = false;
    list.listMoved = false;
    for (int k = 0; k < list.count; ++k)
    {
        auto& knob = list.knobs[(size_t) k];
        const auto now = readKnob (knob);
        list.listMoved = list.listMoved || (! knob.continuous && now != knob.to);
        knob.from = knob.continuous ? knob.to : now;
        knob.to = now;
        moved = moved || knob.from != knob.to;
    }
    if (list.eqRead)
    {
        list.eqFrom = list.eqTo;
        list.eqTo = host.getEqSettings();
        const auto& a = list.eqFrom;
        const auto& b = list.eqTo;
        moved = moved || a.lowFreq != b.lowFreq || a.lowGain != b.lowGain || a.midFreq != b.midFreq || a.midGain != b.midGain
                || a.midQ != b.midQ || a.highFreq != b.highFreq || a.highGain != b.highGain;
    }
    return moved;
}

EqSettings IlanaSynthAudioProcessor::FxEngine::getEqSettings() const
{
    if (glideList == nullptr)
        return host.getEqSettings();
    auto& list = *glideList;
    if (! knobsMoving || ! list.eqRead)
    {
        list.eqRead = true;
        return list.eqTo = host.getEqSettings();
    }
    const auto between = [this] (float from, float to) { return from + (to - from) * glidePosition; };
    const auto& a = list.eqFrom;
    const auto& b = list.eqTo;
    EqSettings eq;
    eq.lowFreq = between (a.lowFreq, b.lowFreq);
    eq.lowGain = between (a.lowGain, b.lowGain);
    eq.midFreq = between (a.midFreq, b.midFreq);
    eq.midGain = between (a.midGain, b.midGain);
    eq.midQ = between (a.midQ, b.midQ);
    eq.highFreq = between (a.highFreq, b.highFreq);
    eq.highGain = between (a.highGain, b.highGain);
    return eq;
}

void IlanaSynthAudioProcessor::FxEngine::processSlot (int type, juce::AudioBuffer<float>& buffer)
{
    if (! juce::isPositiveAndBelow (type, numGlideTypes))
        return;
    const auto* onSwitch = onSwitchOf (type);
    if (onSwitch == nullptr)
        return runWithKnobs (type, buffer);

    auto& was = switchWas[(size_t) type];
    const auto on = host.getParam (onSwitch) > 0.5f;
    const auto flipped = was >= 0 && (was > 0) != on;
    was = on ? 1 : 0;
    if (! flipped)
        return runWithKnobs (type, buffer);

    const auto numChannels = buffer.getNumChannels(), numSamples = buffer.getNumSamples();
    if (switchDry.getNumChannels() < numChannels || switchDry.getNumSamples() < numSamples)
        switchDry.setSize (numChannels, numSamples, false, false, true); // (a longer block than announced)
    for (int channel = 0; channel < numChannels; ++channel)
        switchDry.copyFrom (channel, 0, buffer, channel, 0, numSamples);
    fadeInput (type, buffer, on);
    heldOn = onSwitch;
    runWithKnobs (type, buffer);
    heldOn = nullptr;
    const auto from = on ? 0.0f : 1.0f, to = 1.0f - from;
    for (int channel = 0; channel < numChannels; ++channel)
    {
        buffer.applyGainRamp (channel, 0, numSamples, from, to);
        buffer.addFromWithRamp (channel, 0, switchDry.getReadPointer (channel), numSamples, 1.0f - from, 1.0f - to);
        if (channel < 2 && numSamples > 0)
        {
            // This fade did the work: runWithKnobs' own ends here, or a block shorter than it
            // would carry it on into the next, and that one goes on from what was heard.
            auto& fade = swapFades[(size_t) type][(size_t) channel];
            fade.reset();
            fade.remember (buffer.getSample (channel, juce::jmax (0, numSamples - 2)), buffer.getSample (channel, numSamples - 1));
        }
    }
}

const char* IlanaSynthAudioProcessor::FxEngine::onSwitchOf (int type)
{
    switch (type)
    {
        case 3:  return "fx_crush_on";
        case 5:  return "fx_comb_on";
        case 6:  return "fx_phaser_on";
        case 7:  return "fx_chorus_on";
        case 9:  return "fx_delay_on";
        case 13: return "fx_reverb_on";
        default: return nullptr; // (Drive, Smear and Freeze fade theirs themselves; Stutter's loop starts with what it hears)
    }
}

void IlanaSynthAudioProcessor::FxEngine::runWithKnobs (int type, juce::AudioBuffer<float>& buffer)
{
    const auto total = buffer.getNumSamples();
    glideList = &knobGlides[(size_t) type];
    const auto moved = findMovedKnobs (*glideList);
    const auto swapped = glideList->listMoved;
    if (total > glideChunk && moved)
    {
        const auto blockStart = fxChunkStart;
        knobsMoving = true;
        for (int start = 0; start < total; start += glideChunk)
        {
            const auto length = juce::jmin (glideChunk, total - start);
            juce::AudioBuffer<float> part (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, length);
            fxChunkStart = blockStart + start;
            glidePosition = (float) (start + length) / (float) total;
            runEffect (type, part);
        }
        knobsMoving = false;
        fxChunkStart = blockStart;
    }
    else
    {
        runEffect (type, buffer);
    }
    glideList = nullptr;

    // Another type or algorithm picked from its menu (or a switch in the
    // effect) starts where the old one was heading (StepFade).
    for (int channel = 0; channel < juce::jmin (2, buffer.getNumChannels()) && total > 0; ++channel)
    {
        auto* data = buffer.getWritePointer (channel);
        auto& fade = swapFades[(size_t) type][(size_t) channel];
        if (swapped)
            fade.swapped();
        for (int i = 0; i < total && fade.running(); ++i)
            data[i] = fade.process (data[i]);
        fade.remember (data[juce::jmax (0, total - 2)], data[total - 1]);
    }
}
