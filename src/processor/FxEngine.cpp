#include "ProcessorInternal.h"
#include "../dsp/FastMath.h"
#include "../dsp/airwindows/DelaySync.h"

// The effects engine's code (FxEngine.h): every effect type and its memory.
// It reads its knobs, mod and tempo through its FxHost only, so it builds and
// runs without the rest of the processor (ilanaModule's FX boxes run it).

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

void IlanaSynthAudioProcessor::FxEngine::runEffect (int type, juce::AudioBuffer<float>& buffer)
{
    switch (type)
    {
        case 1:  processAmp (buffer); break;
        case 2:  processDrive (buffer); break;
        case 3:  processCrush (buffer); break;
        case 4:  processCompressor (buffer); break;
        case 5:  processComb (buffer); break;
        case 6:  processPhaser (buffer); break;
        case 7:  processChorus (buffer); break;
        case 8:  processHaas (buffer); break;
        case 9:  processDelay (buffer); break;
        case 10: processStutter (buffer); break;
        case 11: processSmear (buffer); break;
        case 12: processFreeze (buffer); break;
        case 13: processReverb (buffer); break;
        case 14: processFlanger (buffer); break;
        case 15: processDimension (buffer); break;
        case 16: processGate (buffer); break;
        case 17: processTapeStop (buffer); break;
        case 18: processTilt (buffer); break;
        case 19: processUtility (buffer); break;
        case 20: processOtt (buffer); break;
        case 21: processLimiter (buffer); break;
        case 22: processWidener (buffer); break;
        case 23: processTremolo (buffer); break;
        case 24: processFreqShift (buffer); break;
        case 25: processRingMod (buffer); break;
        case 26: processOctaver (buffer); break;
        case 27: processVowel (buffer); break;
        case 28: processFeedback (buffer); break;
        case 29: processEq (buffer); break;
        case 30: processAirwindows (buffer); break;
        case 31: processVocoder (buffer); break;
        case 42: processFilter (buffer); break;
        default:
            if (const auto category = airwindows::categoryForFxType (type); category >= 0)
                processAirwindowsCategory (buffer, category);
            break;
    }
}

void IlanaSynthAudioProcessor::FxEngine::processDrive (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    auto& mixRamp = fxRamps[(size_t) FxRamp::DriveMix];
    mixRamp.begin (getParam ("fx_drive_on") > 0.5f ? getParam ("fx_drive_mix") : 0.0f, numSamples);
    if (getParam ("fx_drive_on") > 0.5f || mixRamp.moving())
    {
        auto& amountRamp = fxRamps[(size_t) FxRamp::DriveAmount];
        amountRamp.begin (getParam ("fx_drive_amount"), numSamples);
        const auto amountMod = getFxMod (Mod::Destination::FxDriveAmount, 19.0f);
        const auto hardClip = getParam ("fx_drive_type") > 0.5f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);

            for (int i = 0; i < numSamples; ++i)
            {
                const auto amount = juce::jlimit (1.0f, 20.0f, amountRamp.at (i) + amountMod);
                const auto driven = hardClip ? juce::jlimit (-1.0f, 1.0f, data[i] * amount) : std::tanh (data[i] * amount);
                data[i] = data[i] + (driven - data[i]) * mixRamp.at (i);
            }
        }
    }

    if (getParam ("fx_fold") > 0.001f)
    {
        auto& foldRamp = fxRamps[(size_t) FxRamp::FoldAmount];
        foldRamp.begin (getParam ("fx_fold"), numSamples);
        const auto sineFold = getParam ("fx_fold_type") > 0.5f;

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);

            for (int i = 0; i < numSamples; ++i)
            {
                const auto amount = foldRamp.at (i);
                const auto gain = 1.0f + amount * 5.0f;
                const auto compensation = 1.0f / (1.0f + amount * 1.5f);
                data[i] = (sineFold ? std::sin (data[i] * gain * juce::MathConstants<float>::halfPi)
                                    : foldTriangle (data[i] * gain)) * compensation;
            }
        }
    }
}

void IlanaSynthAudioProcessor::FxEngine::processCrush (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (getParam ("fx_crush_on") > 0.5f)
    {
        const auto bits = juce::jlimit (1.0f, 16.0f, getParam ("fx_crush_bits"));
        const auto downsample = juce::jlimit (1, 64, (int) getParam ("fx_crush_down"));
        auto& mixRamp = fxRamps[(size_t) FxRamp::CrushMix];
        mixRamp.begin (getParam ("fx_crush_mix"), numSamples);
        const auto mixMod = getFxMod (Mod::Destination::FxCrushMix, 1.0f);
        const auto levels = std::pow (2.0f, bits) - 1.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            const auto mix = juce::jlimit (0.0f, 1.0f, mixRamp.at (i) + mixMod);

            if (crushCounter == 0)
            {
                for (int channel = 0; channel < juce::jmin (2, numChannels); ++channel)
                {
                    const auto value = buffer.getSample (channel, i);
                    crushHold[channel] = std::round (value * levels) / levels;
                }
            }

            crushCounter = (crushCounter + 1) % downsample;

            for (int channel = 0; channel < juce::jmin (2, numChannels); ++channel)
            {
                const auto value = buffer.getSample (channel, i);
                buffer.setSample (channel, i, value + (crushHold[channel] - value) * mix);
            }
        }
    }

}

void IlanaSynthAudioProcessor::FxEngine::processComb (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (getParam ("fx_comb_on") > 0.5f)
    {
        const auto frequency = juce::jlimit (20.0f, 2000.0f, getParam ("fx_comb_freq") * std::exp2 (getFxMod (Mod::Destination::FxCombFreq, Mod::Range::combOctaves)));
        const auto feedback = juce::jlimit (0.0f, 0.97f, getParam ("fx_comb_feedback"));
        auto& mixRamp = fxRamps[(size_t) FxRamp::CombMix];
        mixRamp.begin (getParam ("fx_comb_mix"), numSamples);
        const auto delaySamples = juce::jlimit (1.0f, (float) (currentSampleRate * 0.149),
                                                (float) (currentSampleRate / frequency));

        combLine.setDelay (delaySamples);

        for (int channel = 0; channel < juce::jmin (2, numChannels); ++channel)
        {
            auto* data = buffer.getWritePointer (channel);

            for (int i = 0; i < numSamples; ++i)
            {
                const auto delayed = combLine.popSample (channel);
                const auto input = data[i];

                combLine.pushSample (channel, input + delayed * feedback);
                data[i] = input + delayed * mixRamp.at (i);
            }
        }
    }

}

void IlanaSynthAudioProcessor::FxEngine::processPhaser (juce::AudioBuffer<float>& buffer)
{
    if (getParam ("fx_phaser_on") > 0.5f)
    {
        phaser.setRate (juce::jlimit (0.05f, 8.0f, getParam ("fx_phaser_rate") * std::exp2 (getFxMod (Mod::Destination::FxPhaserRate, Mod::Range::phaserOctaves))));
        phaser.setDepth (getParam ("fx_phaser_depth"));
        phaser.setCentreFrequency (800.0f);
        phaser.setFeedback (getParam ("fx_phaser_feedback"));
        phaser.setMix (getParam ("fx_phaser_mix"));

        juce::dsp::AudioBlock<float> block (buffer);
        juce::dsp::ProcessContextReplacing<float> context (block);
        phaser.process (context);
    }

}

void IlanaSynthAudioProcessor::FxEngine::processChorus (juce::AudioBuffer<float>& buffer)
{
    if (getParam ("fx_chorus_on") > 0.5f)
    {
        chorus.setRate (getParam ("fx_chorus_rate"));
        chorus.setDepth (juce::jlimit (0.0f, 1.0f, getParam ("fx_chorus_depth") + getFxMod (Mod::Destination::FxChorusDepth, 1.0f)));
        chorus.setCentreDelay (7.0f);
        chorus.setFeedback (0.0f);
        chorus.setMix (getParam ("fx_chorus_mix"));

        juce::dsp::AudioBlock<float> block (buffer);
        juce::dsp::ProcessContextReplacing<float> context (block);
        chorus.process (context);
    }

}

void IlanaSynthAudioProcessor::FxEngine::processDelay (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    if (getParam ("fx_delay_on") > 0.5f)
    {
        auto timeMs = getParam ("fx_delay_time");
        auto timeMsR = getParam ("fx_delay_time_r");

        if (getParam ("fx_delay_sync") > 0.5f)
        {
            const auto beats = getSyncDivisionBeats ((int) getParam ("fx_delay_div"));
            timeMs = (float) ((60.0 / currentBpm.load()) * beats * 1000.0);
            timeMsR = timeMs;
        }

        float delaySamples[2];
        float baseDelaySamples[2];
        baseDelaySamples[0] = juce::jlimit (1.0f, (float) (currentSampleRate * (maxDelaySeconds - 0.1)),
                                            (float) (timeMs * 0.001 * currentSampleRate));
        baseDelaySamples[1] = juce::jlimit (1.0f, (float) (currentSampleRate * (maxDelaySeconds - 0.1)),
                                            (float) (timeMsR * 0.001 * currentSampleRate));
        delaySamples[0] = baseDelaySamples[0];
        delaySamples[1] = baseDelaySamples[1];
        // The delay time glides across the block from the last one (a step is a click).
        auto& timeRampL = fxRamps[(size_t) FxRamp::DelayTimeL];
        auto& timeRampR = fxRamps[(size_t) FxRamp::DelayTimeR];
        timeRampL.begin (baseDelaySamples[0], numSamples);
        timeRampR.begin (baseDelaySamples[1], numSamples);
        const auto feedback = juce::jlimit (0.0f, 0.95f, getParam ("fx_delay_feedback") + getFxMod (Mod::Destination::FxDelayFeedback, Mod::Range::delayFeedback));
        auto& mixRamp = fxRamps[(size_t) FxRamp::DelayMix];
        mixRamp.begin (getParam ("fx_delay_mix"), numSamples);
        const auto mixMod = getFxMod (Mod::Destination::FxDelayMix, 1.0f);
        const auto damping = getParam ("fx_delay_damping");
        const auto pingPong = getParam ("fx_delay_pingpong") > 0.5f;
        const auto duck = getParam ("fx_delay_duck");
        const auto dampCoeff = 1.0f - juce::jlimit (0.0f, 0.95f, damping) * 0.92f;
        const auto channels = juce::jmin (2, numChannels);

        const auto wowAmount = getParam ("fx_delay_wow");

        const auto pitchSemitones = getParam ("fx_delay_pitch");
        const auto shiftActive = std::abs (pitchSemitones) > 0.01f;
        const auto shiftRatio = std::exp2 ((double) pitchSemitones / 12.0);

        if (shiftActive)
            for (int channel = 0; channel < 2; ++channel)
                tapeShift[channel].setRatio (shiftRatio);

        const auto duckCoefficient = (float) std::exp (-1.0 / (0.05 * currentSampleRate));

        static constexpr int maxTaps = 4;
        static constexpr float tapTimes[6][maxTaps] = {
            { 0.25f, 0.5f, 0.0f, 0.0f },
            { 0.25f, 0.375f, 0.75f, 0.0f },
            { 0.375f, 0.75f, 0.0f, 0.0f },
            { 1.0f, 2.0f, 3.0f, 0.0f },
            { 0.125f, 0.25f, 0.375f, 0.5f },
            { 1.5f, 1.0f, 0.5f, 0.0f }
        };
        static constexpr float tapGains[6][maxTaps] = {
            { 0.7f, 0.5f, 0.0f, 0.0f },
            { 0.6f, 0.5f, 0.4f, 0.0f },
            { 0.6f, 0.45f, 0.0f, 0.0f },
            { 0.5f, 0.35f, 0.25f, 0.0f },
            { 0.6f, 0.55f, 0.5f, 0.45f },
            { 0.4f, 0.5f, 0.6f, 0.0f }
        };

        const auto tapsOn = getParam ("fx_taps_on") > 0.5f;
        const auto tapPattern = juce::jlimit (0, 6, (int) getParam ("fx_taps_pattern"));
        auto& tapRamp = fxRamps[(size_t) FxRamp::TapsMix];
        tapRamp.begin (tapsOn ? getParam ("fx_taps_mix") : 0.0f, numSamples);
        const auto tapsHeard = tapsOn || tapRamp.moving();
        float customTapGains[16] {};

        if (tapsHeard && tapPattern == 6)
            for (int step = 0; step < 16; ++step)
                customTapGains[step] = getParam (tapStepIds[(size_t) step]);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto mix = juce::jlimit (0.0f, 1.0f, mixRamp.at (i) + mixMod);
            baseDelaySamples[0] = delaySamples[0] = timeRampL.at (i);
            baseDelaySamples[1] = delaySamples[1] = timeRampR.at (i);

            if (wowAmount > 0.001f)
            {
                wowPhase += 0.6 / currentSampleRate;
                wowPhase -= std::floor (wowPhase);

                const auto wowScale = 1.0f + wowAmount * 0.01f
                                                * (float) std::sin (juce::MathConstants<double>::twoPi * wowPhase);

                for (int channel = 0; channel < channels; ++channel)
                    delaySamples[channel] = baseDelaySamples[channel] * wowScale;
            }

            float delayed[2] {};
            float input[2] {};
            auto dryLevel = 0.0f;

            for (int channel = 0; channel < channels; ++channel)
            {
                input[channel] = buffer.getSample (channel, i);
                dryLevel = juce::jmax (dryLevel, std::abs (input[channel]));
                delayed[channel] = delayLine.popSample (channel, delaySamples[channel], true);
            }

            duckEnvelope = dryLevel + (duckEnvelope - dryLevel) * duckCoefficient;
            const auto duckGain = 1.0f - duck * juce::jlimit (0.0f, 1.0f, duckEnvelope * 6.0f);

            for (int channel = 0; channel < channels; ++channel)
            {
                auto feedbackSource = (pingPong && channels > 1) ? delayed[1 - channel] : delayed[channel];

                tapeShift[channel].push (feedbackSource);

                if (shiftActive)
                    feedbackSource = tapeShift[channel].process();

                delayDampState[channel] += (feedbackSource - delayDampState[channel]) * dampCoeff;
                delayLine.pushSample (channel, input[channel] + delayDampState[channel] * feedback);
                buffer.setSample (channel, i, input[channel] + (delayed[channel] * duckGain - input[channel]) * mix);
            }

            if (tapsHeard)
            {
                for (int channel = 0; channel < channels; ++channel)
                {
                    auto sum = 0.0f;

                    if (tapPattern == 6)
                    {
                        for (int step = 0; step < 16; ++step)
                        {
                            if (customTapGains[step] < 0.001f)
                                continue;

                            const auto tapDelay = juce::jlimit (1.0f, (float) (currentSampleRate * (maxDelaySeconds - 0.1)),
                                                                delaySamples[channel] * (float) (step + 1) * 0.25f);
                            sum += delayLine.popSample (channel, tapDelay, false) * customTapGains[step];
                        }
                    }
                    else
                    {
                        for (int tap = 0; tap < maxTaps; ++tap)
                        {
                            const auto time = tapTimes[tapPattern][tap];

                            if (time <= 0.0f)
                                continue;

                            const auto tapDelay = juce::jlimit (1.0f, (float) (currentSampleRate * (maxDelaySeconds - 0.1)),
                                                                delaySamples[channel] * time);
                            sum += delayLine.popSample (channel, tapDelay, false) * tapGains[tapPattern][tap];
                        }
                    }

                    buffer.addSample (channel, i, sum * tapRamp.at (i));
                }
            }
        }
    }

}

void IlanaSynthAudioProcessor::FxEngine::processStutter (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    const auto stutterOn = getParam ("fx_stutter_on") > 0.5f;

    // The loop length follows DIV and the tempo while STUTTER runs: a new
    // length captures again at it (it was read only at switch-on).
    const auto beats = getSyncDivisionBeats ((int) getParam ("fx_stutter_div"));
    const auto wantedLength = juce::jlimit (16, juce::jmax (16, stutterBuffer.getNumSamples()),
                                            (int) ((60.0 / juce::jmax (20.0, currentBpm.load())) * beats * currentSampleRate));
    const auto lengthMoved = stutterOn && stutterWasOn && std::abs (wantedLength - stutterLength) > juce::jmax (16, stutterLength / 200);

    if (stutterOn && (! stutterWasOn || lengthMoved) && stutterBuffer.getNumSamples() > 0)
    {
        stutterLength = wantedLength;
        stutterWrite = 0;
        stutterRead = 0;
        stutterPosition = 0.0;
        // Capture starts with the first sound, not on silence (a preset that
        // loads with STUTTER on used to loop the silence before its first note).
        stutterRecording = false;
        stutterArmed = true;
        stutterSilent = 0;
        stutterFade = 1.0f;
    }
    else if (! stutterOn && stutterWasOn)
    {
        stutterRecording = false;
        stutterArmed = false;
    }

    stutterWasOn = stutterOn;

    if (stutterOn && stutterLength > 0 && stutterLength <= stutterBuffer.getNumSamples())
    {
        auto& mixRamp = fxRamps[(size_t) FxRamp::StutterMix];
        mixRamp.begin (getParam ("fx_stutter_mix"), numSamples);
        const auto reverse = getParam ("fx_stutter_reverse") > 0.5f;
        const auto channels = juce::jmin (2, numChannels);
        stutterRate = (float) std::exp2 (getParam ("fx_stutter_pitch") / 12.0f);

        // -80 dB in: silence. A loop whose input has been silent for a whole
        // loop fades out in 10 ms and waits for the next sound to capture
        // (bug hunt 2026-11-01: Reverse Stutter looped its first note forever
        // after the keys came up).
        constexpr auto silence = 1.0e-4f;
        const auto fadeStep = (float) (1.0 / (0.01 * currentSampleRate));
        const auto inputLevel = [&buffer, channels] (int i)
        {
            auto level = 0.0f;
            for (int channel = 0; channel < channels; ++channel)
                level = juce::jmax (level, std::abs (buffer.getSample (channel, i)));
            return level;
        };

        for (int i = 0; i < numSamples; ++i)
        {
            if (stutterArmed)
            {
                if (inputLevel (i) < silence)
                    continue; // dry, as while recording
                stutterArmed = false;
                stutterRecording = true;
                stutterWrite = 0;
                stutterSilent = 0;
                stutterFade = 1.0f;
            }

            if (stutterRecording)
            {
                for (int channel = 0; channel < channels; ++channel)
                    stutterBuffer.setSample (channel, stutterWrite, buffer.getSample (channel, i));

                if (++stutterWrite >= stutterLength)
                {
                    stutterWrite = 0;
                    stutterRead = 0;
                    stutterPosition = 0.0;
                    stutterRecording = false;
                }
            }
            else
            {
                const auto readPosition = reverse
                                              ? (double) (stutterLength - 1) - stutterPosition
                                              : stutterPosition;
                const auto index = juce::jlimit (0, stutterLength - 1, (int) readPosition);
                const auto next = (index + 1) % stutterLength;
                const auto frac = (float) (readPosition - (double) index);

                stutterSilent = inputLevel (i) < silence ? stutterSilent + 1 : 0;
                if (stutterSilent >= stutterLength)
                    stutterFade = juce::jmax (0.0f, stutterFade - fadeStep);
                else if (stutterFade < 1.0f)
                    stutterFade = juce::jmin (1.0f, stutterFade + fadeStep); // sound came back mid-fade

                for (int channel = 0; channel < channels; ++channel)
                {
                    const auto value = buffer.getSample (channel, i);
                    const auto held = (stutterBuffer.getSample (channel, index)
                                       + (stutterBuffer.getSample (channel, next)
                                          - stutterBuffer.getSample (channel, index)) * frac) * stutterFade;
                    buffer.setSample (channel, i, value + (held - value) * mixRamp.at (i));
                }

                if (stutterFade == 0.0f)
                {
                    stutterArmed = true;
                    stutterPosition = 0.0;
                    continue;
                }

                stutterPosition += (double) stutterRate;

                if (stutterPosition >= (double) stutterLength)
                    stutterPosition -= (double) stutterLength;
            }
        }
    }

}

void IlanaSynthAudioProcessor::FxEngine::processSmear (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    const auto smearOn = getParam ("fx_smear_on") > 0.5f;
    auto& smearRamp = fxRamps[(size_t) FxRamp::SmearMix];
    smearRamp.begin (getParam ("fx_smear_mix"), numSamples);
    auto& smearSwitch = fxRamps[(size_t) FxRamp::SmearSwitch];
    smearSwitch.begin (smearOn ? 1.0f : 0.0f, numSamples);
    const auto smearMod = getFxMod (Mod::Destination::FxSmearMix, 1.0f);
    const auto smearChannels = juce::jmin (2, numChannels);

    for (int channel = 0; channel < smearChannels; ++channel)
    {
        smear[channel].setParams (getParam ("fx_smear_size"), getParam ("fx_smear_density"));

        auto* data = buffer.getWritePointer (channel);

        for (int i = 0; i < numSamples; ++i)
        {
            smear[channel].push (data[i]);
            const auto smearMix = juce::jlimit (0.0f, 1.0f, smearRamp.at (i) + smearMod) * smearSwitch.at (i);

            if (smearMix > 0.001f)
            {
                const auto wet = smear[channel].process();
                data[i] = data[i] * (1.0f - smearMix) + wet * smearMix;
            }
        }
    }

}

void IlanaSynthAudioProcessor::FxEngine::processFreeze (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    const auto freezeOn = getParam ("fx_freeze_on") > 0.5f;
    const auto freezeMix = juce::jlimit (0.0f, 1.0f, getParam ("fx_freeze_mix") + getFxMod (Mod::Destination::FxFreezeMix, 1.0f));

    freeze.process (buffer.getWritePointer (0), numChannels > 1 ? buffer.getWritePointer (1) : nullptr,
                    numSamples, freezeOn, freezeOn ? freezeMix : 0.0f);

}

void IlanaSynthAudioProcessor::FxEngine::processReverb (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();

    // KEEP DRY (review 7): the reverb runs on a copy with no dry of its own,
    // and that is added to the untouched signal only while there is some
    // wet, so MIX 0 is the dry signal bit for bit.
    // Switched while it plays, the kept dry fades in or out over the block and
    // the reverb's own dry the other way (keepDry, below).
    auto& keepDry = fxRamps[(size_t) FxRamp::KeepDry];
    const auto keeping = getParam ("fx_reverb_keep_dry") > 0.5f;
    if (! reverbCopying)
        keepDry.begin (keeping ? 1.0f : 0.0f, numSamples);
    if (getParam ("fx_reverb_on") > 0.5f && (keeping || keepDry.moving()) && ! reverbCopying)
    {
        if (reverbDryScratch.getNumChannels() < numChannels || reverbDryScratch.getNumSamples() < numSamples)
            reverbDryScratch.setSize (numChannels, numSamples, false, false, true);
        juce::AudioBuffer<float> wet (reverbDryScratch.getArrayOfWritePointers(), numChannels, numSamples);
        for (int channel = 0; channel < numChannels; ++channel)
            wet.copyFrom (channel, 0, buffer, channel, 0, numSamples);

        reverbCopying = true;
        reverbWetOnly = keeping;
        processReverb (wet);
        reverbWetOnly = reverbCopying = false;
        if (keepDry.moving())
        {
            for (int channel = 0; channel < numChannels; ++channel)
            {
                buffer.applyGainRamp (channel, 0, numSamples, keepDry.from, keepDry.last);
                buffer.addFrom (channel, 0, wet, channel, 0, numSamples);
            }
            reverbKeepDryHold = juce::roundToInt (currentSampleRate * 0.05);
            return;
        }

        // (Held a moment after MIX reaches 0, while the reverb's own wet
        // gain glides down.)
        if (getParam ("fx_reverb_mix") + getFxMod (Mod::Destination::FxReverbMix, 1.0f) > 0.0f)
            reverbKeepDryHold = juce::roundToInt (currentSampleRate * 0.05);
        else
            reverbKeepDryHold = juce::jmax (0, reverbKeepDryHold - numSamples);
        if (reverbKeepDryHold > 0)
            for (int channel = 0; channel < numChannels; ++channel)
                buffer.addFrom (channel, 0, wet, channel, 0, numSamples);
        return;
    }

    if (getParam ("fx_reverb_on") > 0.5f)
    {
        const auto type = juce::jlimit (0, 7, (int) getParam ("fx_reverb_type"));

        if (type == 7)
        {
            // Natural (RoomReverb.h): a room with a decay per band.
            if (reverbScratch.getNumChannels() < numChannels || reverbScratch.getNumSamples() < numSamples)
                reverbScratch.setSize (numChannels, numSamples, false, false, true);
            for (int channel = 0; channel < numChannels; ++channel)
                reverbScratch.copyFrom (channel, 0, buffer, channel, 0, numSamples);
            RoomReverb::Params room;
            room.size = juce::jlimit (0.0f, 1.0f, getParam ("fx_reverb_size") + getFxMod (Mod::Destination::FxReverbSize, 1.0f));
            room.damping = getParam ("fx_reverb_damping");
            room.bass = getParam ("fx_reverb_bass");
            room.preDelay = getParam ("fx_reverb_predelay");
            room.width = getParam ("fx_reverb_width");
            naturalRoom.process (reverbScratch.getWritePointer (0), numChannels >= 2 ? reverbScratch.getWritePointer (1) : nullptr, numSamples, room);
            const auto wet = juce::jlimit (0.0f, 1.0f, getParam ("fx_reverb_mix") + getFxMod (Mod::Destination::FxReverbMix, 1.0f));
            for (int channel = 0; channel < numChannels; ++channel)
            {
                if (reverbCopying && keepDry.moving())
                    buffer.applyGainRamp (channel, 0, numSamples, (1.0f - keepDry.from) * (1.0f - wet), (1.0f - keepDry.last) * (1.0f - wet));
                else if (reverbWetOnly)
                    buffer.clear (channel, 0, numSamples);
                else
                    buffer.applyGain (channel, 0, numSamples, 1.0f - wet);
                buffer.addFrom (channel, 0, reverbScratch, channel, 0, numSamples, wet);
            }
            return;
        }

        if (type == 6 && reverbIrLoaded.load())
        {
            if (reverbScratch.getNumChannels() < numChannels || reverbScratch.getNumSamples() < numSamples)
                reverbScratch.setSize (numChannels, numSamples, false, false, true);

            for (int channel = 0; channel < numChannels; ++channel)
                reverbScratch.copyFrom (channel, 0, buffer, channel, 0, numSamples);

            // (Only this block's samples: the scratch can be longer.)
            juce::dsp::AudioBlock<float> block (reverbScratch);
            auto part = block.getSubBlock (0, (size_t) numSamples);
            juce::dsp::ProcessContextReplacing<float> context (part);
            convolution.process (context);

            const auto wet = juce::jlimit (0.0f, 1.0f, getParam ("fx_reverb_mix") + getFxMod (Mod::Destination::FxReverbMix, 1.0f));

            if (reverbCopying && keepDry.moving())
                buffer.applyGainRamp (0, numSamples, 1.0f - keepDry.from, 1.0f - keepDry.last);
            else if (reverbWetOnly)
                buffer.clear();
            for (int channel = 0; channel < numChannels; ++channel)
                buffer.addFrom (channel, 0, reverbScratch, channel, 0, numSamples, wet);

            return;
        }

        // IR with no impulse loaded (none picked, or a preset's file is
        // missing): no reverb, rather than a Room that sounds plausible.
        if (type == 6)
        {
            if (reverbCopying && keepDry.moving())
                buffer.applyGainRamp (0, numSamples, 1.0f - keepDry.from, 1.0f - keepDry.last);
            else if (reverbWetOnly)
                buffer.clear();
            return;
        }

        juce::Reverb::Parameters reverbParams;
        reverbParams.roomSize = juce::jlimit (0.0f, 1.0f, getParam ("fx_reverb_size") + getFxMod (Mod::Destination::FxReverbSize, 1.0f));
        reverbParams.damping = getParam ("fx_reverb_damping");
        reverbParams.width = getParam ("fx_reverb_width");
        reverbParams.wetLevel = juce::jlimit (0.0f, 1.0f, getParam ("fx_reverb_mix") + getFxMod (Mod::Destination::FxReverbMix, 1.0f));
        reverbParams.dryLevel = reverbWetOnly ? 0.0f : 1.0f - reverbParams.wetLevel;
        reverbParams.freezeMode = 0.0f;

        switch (type)
        {
            case 1: // Hall: bigger, smoother
                reverbParams.roomSize = juce::jlimit (0.0f, 1.0f, reverbParams.roomSize * 0.5f + 0.5f);
                reverbParams.damping = reverbParams.damping * 0.8f;
                break;

            case 2: // Plate: bright and wide
                reverbParams.damping = reverbParams.damping * 0.35f;
                reverbParams.width = 1.0f;
                break;

            case 4: // Spring: bright with a comb-y spring tank in front
                reverbParams.damping = reverbParams.damping * 0.25f;
                break;

            case 5: // Gated: long tank, wet-only, gated after the fact
                reverbParams.roomSize = juce::jlimit (0.0f, 1.0f, reverbParams.roomSize * 0.4f + 0.6f);
                reverbParams.wetLevel = 1.0f;
                reverbParams.dryLevel = 0.0f;
                break;

            default:
                break;
        }

        if (type == 4)
        {
            const auto springDelay = (float) (currentSampleRate * 0.008);
            springComb.setDelay (springDelay);

            for (int channel = 0; channel < juce::jmin (2, numChannels); ++channel)
            {
                auto* data = buffer.getWritePointer (channel);

                for (int i = 0; i < numSamples; ++i)
                {
                    const auto delayed = springComb.popSample (channel, springDelay, true);
                    springComb.pushSample (channel, data[i] + delayed * 0.72f);
                    data[i] += delayed * 0.4f;
                }
            }
        }

        reverb.setParameters (reverbParams);

        if (type == 5)
        {
            if (reverbScratch.getNumChannels() < numChannels || reverbScratch.getNumSamples() < numSamples)
                reverbScratch.setSize (numChannels, numSamples, false, false, true);

            for (int channel = 0; channel < numChannels; ++channel)
                reverbScratch.copyFrom (channel, 0, buffer, channel, 0, numSamples);

            if (numChannels >= 2)
                reverb.processStereo (reverbScratch.getWritePointer (0), reverbScratch.getWritePointer (1), numSamples);
            else
                reverb.processMono (reverbScratch.getWritePointer (0), numSamples);

            const auto gateCoefficient = (float) std::exp (-1.0 / (0.06 * currentSampleRate));
            const auto gateGain = juce::jlimit (0.0f, 1.0f, getParam ("fx_reverb_mix") + getFxMod (Mod::Destination::FxReverbMix, 1.0f));

            for (int i = 0; i < numSamples; ++i)
            {
                auto dryLevel = 0.0f;

                for (int channel = 0; channel < numChannels; ++channel)
                    dryLevel = juce::jmax (dryLevel, std::abs (buffer.getSample (channel, i)));

                if (dryLevel > 0.02f)
                    gatedReverbEnvelope = 1.0f;
                else
                    gatedReverbEnvelope *= gateCoefficient;

                for (int channel = 0; channel < numChannels; ++channel)
                    buffer.setSample (channel, i, (reverbCopying ? buffer.getSample (channel, i) * (1.0f - keepDry.at (i)) : buffer.getSample (channel, i))
                                                      + reverbScratch.getSample (channel, i) * gatedReverbEnvelope * gateGain);
            }
        }
        else
        {
            if (numChannels >= 2)
                reverb.processStereo (buffer.getWritePointer (0), buffer.getWritePointer (1), numSamples);
            else
                reverb.processMono (buffer.getWritePointer (0), numSamples);
        }

        if (type == 3)
        {
            // Shimmer: add an octave-up granulated layer on top of the verb.
            // It follows MIX (the shifter hears the dry part too, so at
            // MIX 0 it was an octave-up copy of the dry signal).
            const auto wetShare = reverbParams.wetLevel;
            for (int channel = 0; channel < juce::jmin (2, numChannels); ++channel)
            {
                auto* data = buffer.getWritePointer (channel);
                shimmerShift[channel].setRatio (2.0);

                for (int i = 0; i < numSamples; ++i)
                {
                    shimmerShift[channel].push (data[i]);
                    data[i] += shimmerShift[channel].process() * (0.28f * (wetShare + (1.0f - wetShare) * (reverbCopying ? keepDry.at (i) : 0.0f)));
                }
            }
        }
    }
}

void IlanaSynthAudioProcessor::FxEngine::processAmp (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());
    const auto mode = juce::jlimit (0, 2, (int) getParam ("fx_amp_mode"));
    auto& driveRamp = fxRamps[(size_t) FxRamp::AmpDrive];
    driveRamp.begin (getParam ("fx_amp_drive"), numSamples);
    const auto bass = getParam ("fx_amp_bass");
    const auto mid = getParam ("fx_amp_mid");
    const auto treble = getParam ("fx_amp_treble");
    auto& levelRamp = fxRamps[(size_t) FxRamp::AmpLevel];
    levelRamp.begin (getParam ("fx_amp_level"), numSamples);

    const auto lowCoefficient = (float) juce::jlimit (0.0, 1.0, 2.0 * juce::MathConstants<double>::pi * 250.0 / currentSampleRate);
    const auto highCoefficient = (float) juce::jlimit (0.0, 1.0, 2.0 * juce::MathConstants<double>::pi * 2200.0 / currentSampleRate);

    for (int channel = 0; channel < numChannels; ++channel)
    {
        auto* data = buffer.getWritePointer (channel);

        for (int i = 0; i < numSamples; ++i)
        {
            auto value = data[i] * driveRamp.at (i);

            switch (mode)
            {
                case 1:  value = std::tanh (value * 1.6f); break;
                case 2:  value = value / (1.0f + std::abs (value) * 0.6f); break;
                default: value = std::tanh (value + 0.15f) - 0.1489f; break;
            }

            ampLowState[channel] += (value - ampLowState[channel]) * lowCoefficient;
            ampHighState[channel] += (value - ampHighState[channel]) * highCoefficient;

            const auto low = ampLowState[channel];
            const auto high = value - ampHighState[channel];
            const auto mids = value - low - high;

            data[i] = (low * bass + mids * mid + high * treble) * levelRamp.at (i);
        }
    }
}

void IlanaSynthAudioProcessor::FxEngine::processCompressor (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());
    const auto threshold = juce::Decibels::decibelsToGain (getParam ("fx_comp_threshold"));
    const auto ratio = juce::jmax (1.0f, getParam ("fx_comp_ratio"));
    const auto attackMs = juce::jmax (0.1f, getParam ("fx_comp_attack"));
    const auto releaseMs = juce::jmax (1.0f, getParam ("fx_comp_release"));
    const auto attackCoefficient = (float) std::exp (-1.0 / ((double) attackMs * 0.001 * currentSampleRate));
    const auto releaseCoefficient = (float) std::exp (-1.0 / ((double) releaseMs * 0.001 * currentSampleRate));
    auto& makeupRamp = fxRamps[(size_t) FxRamp::CompMakeup];
    makeupRamp.begin (juce::Decibels::decibelsToGain (getParam ("fx_comp_makeup")), numSamples);
    auto& mixRamp = fxRamps[(size_t) FxRamp::CompMix];
    mixRamp.begin (getParam ("fx_comp_mix"), numSamples);
    auto deepestGain = 1.0f; // for the card's meter only

    // Stereo-linked: one detector on the louder side sets one gain for both
    // (each side on its own pulled a hard-panned sound's image to one side).
    auto envelope = juce::jmax (compEnvelope[0], compEnvelope[1]);
    for (int i = 0; i < numSamples; ++i)
    {
        auto magnitude = 0.0f;
        for (int channel = 0; channel < numChannels; ++channel)
            magnitude = juce::jmax (magnitude, std::abs (buffer.getSample (channel, i)));
        const auto coefficient = magnitude > envelope ? attackCoefficient : releaseCoefficient;
        envelope = magnitude + (envelope - magnitude) * coefficient;

        auto gain = 1.0f;

        if (envelope > threshold)
            gain = std::pow (envelope / threshold, 1.0f / ratio - 1.0f);

        deepestGain = juce::jmin (deepestGain, gain);
        const auto wet = gain * makeupRamp.at (i);
        const auto mix = mixRamp.at (i);
        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);
            data[i] = data[i] + (data[i] * wet - data[i]) * mix;
        }
    }
    compEnvelope[0] = compEnvelope[1] = envelope;

    compGainReduction.store (deepestGain);
}

void IlanaSynthAudioProcessor::FxEngine::processHaas (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = juce::jmin (2, buffer.getNumChannels());

    if (numChannels < 2)
        return;

    const auto delaySamples = juce::jlimit (1.0f, (float) (currentSampleRate * 0.055),
                                            (float) (getParam ("fx_haas_delay") * 0.001 * currentSampleRate));
    auto& mixRamp = fxRamps[(size_t) FxRamp::HaasMix];
    mixRamp.begin (getParam ("fx_haas_mix"), numSamples);
    auto& delayRamp = fxRamps[(size_t) FxRamp::HaasDelay];
    delayRamp.begin (delaySamples, numSamples);

    auto* right = buffer.getWritePointer (1);

    for (int i = 0; i < numSamples; ++i)
    {
        haasLine.setDelay (delayRamp.at (i));
        const auto input = right[i];
        haasLine.pushSample (1, input);
        const auto delayed = haasLine.popSample (1);
        right[i] = input + (delayed - input) * mixRamp.at (i);
    }
}

void IlanaSynthAudioProcessor::FxEngine::processFlanger (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto rate = juce::jlimit (0.05f, 8.0f, getParam ("fx_flanger_rate"));
    const auto depth = juce::jlimit (0.0f, 1.0f, getParam ("fx_flanger_depth"));
    const auto feedback = juce::jlimit (0.0f, 0.9f, getParam ("fx_flanger_feedback"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::FlangerMix];
    mixRamp.begin (getParam ("fx_flanger_mix"), numSamples);
    const auto increment = (double) rate / currentSampleRate;

    for (int i = 0; i < numSamples; ++i)
    {
        for (int channel = 0; channel < channels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);
            const auto base = (float) (currentSampleRate * 0.0025);
            const auto modulated = base * (1.0f + depth * 0.8f
                                                     * (float) std::sin (juce::MathConstants<double>::twoPi * flangerPhase
                                                                         + channel * 0.6));
            const auto delayed = flangerLine.popSample (channel, modulated, true);
            flangerLine.pushSample (channel, data[i] + delayed * feedback);
            data[i] = data[i] + (delayed - data[i]) * mixRamp.at (i);
        }

        flangerPhase += increment;

        if (flangerPhase >= 1.0)
            flangerPhase -= 1.0;
    }
}

void IlanaSynthAudioProcessor::FxEngine::processDimension (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto rate = juce::jlimit (0.05f, 4.0f, getParam ("fx_dim_rate"));
    const auto depth = juce::jlimit (0.0f, 1.0f, getParam ("fx_dim_depth"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::DimMix];
    mixRamp.begin (getParam ("fx_dim_mix"), numSamples);
    const auto increment = (double) rate / currentSampleRate;

    for (int i = 0; i < numSamples; ++i)
    {
        for (int channel = 0; channel < channels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);
            const auto base = (float) (currentSampleRate * (channel == 0 ? 0.012 : 0.019));
            const auto modulated = base * (1.0f + depth * 0.25f
                                                     * (float) std::sin (juce::MathConstants<double>::twoPi * dimPhase
                                                                         + channel * 2.1));
            const auto delayed = dimLine.popSample (channel, modulated, true);
            dimLine.pushSample (channel, data[i]);
            data[i] = data[i] + (delayed - data[i]) * mixRamp.at (i) * 0.8f;
        }

        dimPhase += increment;

        if (dimPhase >= 1.0)
            dimPhase -= 1.0;
    }
}

float IlanaSynthAudioProcessor::gatePatternLevel (int pattern, int step)
{
    // Bit n is step n + 1. 8 is Custom (drawn levels, never read here).
    // 9-15 are the classic trance chops (appended 2026-11-17; patches store
    // the index): 16ths, 8ths, Offbeat 8ths, Classic 1101, Trance x.xx,
    // 3-3-2 and Stutter. They are meant to be heard with LENGTH under 100 %
    // so hits next to each other open one by one.
    static constexpr juce::uint16 gatePatterns[16] = {
        0xFFFF, 0xAAAA, 0x9249, 0xEEEE, 0x0000, 0x3333, 0xF0F0, 0x0F0F, 0x0000,
        0xFFFF, 0x5555, 0x4444, 0xBBBB, 0xDDDD, 0x4949, 0x1B5F
    };

    return (gatePatterns[juce::jlimit (0, 15, pattern)] & (1u << (step & 15))) != 0 ? 1.0f : 0.0f;
}

// Trance gate. DIV is the length of one step; STEPS the pattern length; the
// pattern is one of the built-ins or Custom (16 drawable step levels).
// LENGTH is how much of each step is open: under 100 % every step is its own
// hit, so steps next to each other no longer blend into one long note.
// Locked to the host's beat position while it plays.
void IlanaSynthAudioProcessor::FxEngine::processGate (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    // M7.1: with Euclid on and aimed at the Trance Gate, the gate plays the
    // Euclid rhythm at Euclid's rate and length.
    const auto euclid = getParam ("euc_on") > 0.5f && (int) getParam ("euc_target") == 2;
    const auto stepBeats = juce::jmax (0.001, getSyncDivisionBeats ((int) getParam (euclid ? "euc_div" : "fx_gate_div")));
    const auto stepsPerSample = (currentBpm.load() / 60.0) / stepBeats / currentSampleRate;
    const auto pattern = juce::jlimit (0, 15, (int) getParam ("fx_gate_pattern"));
    // 100 % (the default and every patch before LENGTH) skips the cut, so
    // older patches play exactly as before.
    const auto length = (double) juce::jlimit (0.05f, 1.0f, getParam ("fx_gate_length"));
    const auto cutSteps = length < 0.999;
    const auto steps = euclid ? juce::jlimit (2, 32, (int) getParam ("euc_steps"))
                              : juce::jlimit (2, 16, (int) getParam ("fx_gate_steps"));
    const auto euclidHits = juce::jlimit (0, 32, (int) getParam ("euc_hits"));
    const auto euclidRotate = juce::jlimit (0, 31, (int) getParam ("euc_rotate"));
    const auto swing = (double) juce::jlimit (0.0f, 0.5f, getParam ("fx_gate_swing"));
    const auto smooth = juce::jlimit (0.0f, 1.0f, getParam ("fx_gate_smooth"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::GateMix];
    mixRamp.begin (getParam ("fx_gate_mix"), numSamples);

    // SMOOTH sets the edge times: quick clicks-free edges up to soft swells.
    const auto attackCoeff = 1.0f - std::exp (-1.0f / ((0.0005f + smooth * 0.03f) * (float) currentSampleRate));
    const auto releaseCoeff = 1.0f - std::exp (-1.0f / ((0.001f + smooth * 0.12f) * (float) currentSampleRate));

    std::array<float, 16> levels {};

    for (int step = 0; step < 16; ++step)
        levels[(size_t) step] = pattern == 8 ? getParam (gateStepIds[(size_t) step])
                                             : gatePatternLevel (pattern, step);

    // Position in steps: from the host while playing, else free-running. The
    // host's beat is the one at the start of the block, so a call on part of
    // it (the FX LFOs' or a loop's chunks) goes on by the samples already gone.
    auto position = gatePhase;
    if (hostPlaying.load())
    {
        const auto ppq = hostPpq.load();
        if (ppq != gateLastPpq)
        {
            gateLastPpq = ppq;
            gateSamplesSincePpq = 0;
        }
        position = ppq / stepBeats + (double) gateSamplesSincePpq * stepsPerSample;
        gateSamplesSincePpq += numSamples;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        // Swing pushes every second step later within its pair.
        // (floor-based, so hosts that report negative pre-roll positions work)
        const auto pairStart = 2.0 * std::floor (position * 0.5);
        const auto pair = position - pairStart;
        const auto firstOfPair = pair < 1.0 + swing;
        const auto stepCount = (long long) pairStart + (firstOfPair ? 0 : 1);
        const auto step = (int) (((stepCount % steps) + steps) % steps);

        if (step != gateLastStep)
        {
            // New cycle: re-roll Random, advance Build/Break once per cycle.
            if (step == 0)
            {
                gateRandomMask = (juce::uint16) lfoRandom.nextInt (0x10000);
                gateCycleCount = (gateCycleCount + 1) % 32;
            }

            gateLastStep = step;
        }

        auto level = euclid ? (euclidHit (step, euclidHits, steps, euclidRotate) ? 1.0f : 0.0f)
                            : levels[(size_t) (step & 15)];

        if (! euclid && pattern == 4)
            level = (gateRandomMask & (1u << step)) != 0 ? 1.0f : 0.0f;
        else if (! euclid && pattern == 6)
            level = step <= gateCycleCount % steps ? 1.0f : 0.0f;
        else if (! euclid && pattern == 7)
            level = step >= gateCycleCount % steps ? 1.0f : 0.0f;

        if (cutSteps)
        {
            // Where we are inside this step (swing makes the pair's two
            // steps 1 + SWING and 1 - SWING long).
            const auto within = firstOfPair ? pair / (1.0 + swing)
                                            : (pair - 1.0 - swing) / juce::jmax (1.0e-6, 1.0 - swing);

            if (within >= length)
                level = 0.0f;
        }

        gateEnvelope += (level - gateEnvelope) * (level > gateEnvelope ? attackCoeff : releaseCoeff);
        const auto applied = 1.0f - (1.0f - gateEnvelope) * mixRamp.at (i);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.getWritePointer (channel)[i] *= applied;

        position += stepsPerSample;
    }

    // (Wrapped on a whole number of swing pairs of the pattern, else the
    // pattern would jump where it wraps.)
    gatePhase = std::fmod (position, 2.0 * (double) steps * 64.0);
    gateDisplayStep = gateLastStep;

    if (euclid)
        euclidDisplayStep.store (gateLastStep);
}

void IlanaSynthAudioProcessor::FxEngine::processTapeStop (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto size = tapeStopBuffer.getNumSamples();

    if (size < 16)
        return;

    const auto time = juce::jmax (0.05f, getParam ("fx_tape_stop_time"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::TapeStopMix];
    mixRamp.begin (getParam ("fx_tape_stop_mix"), numSamples);
    const auto target = getParam ("fx_tape_stop_trigger") > 0.5f ? 0.0f : 1.0f;
    const auto rateStep = 1.0f / (time * (float) currentSampleRate);
    const auto fadeStep = 1.0f / (0.03f * (float) currentSampleRate);

    for (int i = 0; i < numSamples; ++i)
    {
        if (tapeStopRate < target)
            tapeStopRate = juce::jmin (target, tapeStopRate + rateStep);
        else
            tapeStopRate = juce::jmax (target, tapeStopRate - rateStep);

        // Slowing down leaves the tape behind the input. Once it is back up
        // to speed, crossfade to the live signal and re-lock the read head,
        // or that lag would stay as permanent latency.
        auto lag = (double) tapeStopWrite - tapeStopRead;

        if (lag < 0.0)
            lag += (double) size;

        const auto catchingUp = target >= 1.0f && tapeStopRate >= 1.0f && lag > 0.5;

        if (catchingUp)
            tapeStopLagFade = juce::jmax (0.0f, tapeStopLagFade - fadeStep);

        for (int channel = 0; channel < channels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);
            tapeStopBuffer.setSample (channel, tapeStopWrite, data[i]);

            const auto index = (int) tapeStopRead;
            const auto next = (index + 1) % size;
            const auto frac = (float) (tapeStopRead - (double) index);
            auto wet = tapeStopBuffer.getSample (channel, index)
                       + (tapeStopBuffer.getSample (channel, next) - tapeStopBuffer.getSample (channel, index)) * frac;

            if (catchingUp)
                wet = data[i] + (wet - data[i]) * tapeStopLagFade;

            data[i] = data[i] + (wet - data[i]) * mixRamp.at (i);
        }

        if (catchingUp && tapeStopLagFade <= 0.0f)
        {
            tapeStopRead = (double) tapeStopWrite; // advanced below with the write head
            tapeStopLagFade = 1.0f;
        }

        tapeStopWrite = (tapeStopWrite + 1) % size;
        tapeStopRead += (double) tapeStopRate;

        if (! std::isfinite (tapeStopRead))
            tapeStopRead = 0.0;
        else if (tapeStopRead >= (double) size || tapeStopRead < 0.0)
            tapeStopRead = std::fmod (std::fmod (tapeStopRead, (double) size) + (double) size, (double) size);
    }
}

void IlanaSynthAudioProcessor::FxEngine::processTilt (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto tilt = juce::jlimit (-1.0f, 1.0f, getParam ("fx_tilt"));
    const auto level = juce::Decibels::decibelsToGain (getParam ("fx_tilt_level"));
    auto& lowRamp = fxRamps[(size_t) FxRamp::TiltLow];
    auto& highRamp = fxRamps[(size_t) FxRamp::TiltHigh];
    lowRamp.begin (juce::Decibels::decibelsToGain (-tilt * 12.0f) * level, numSamples);
    highRamp.begin (juce::Decibels::decibelsToGain (tilt * 12.0f) * level, numSamples);
    const auto coefficient = (float) juce::jlimit (0.0, 1.0, 2.0 * juce::MathConstants<double>::pi * 700.0 / currentSampleRate);

    for (int channel = 0; channel < channels; ++channel)
    {
        auto* data = buffer.getWritePointer (channel);

        for (int i = 0; i < numSamples; ++i)
        {
            tiltLowState[channel] += (data[i] - tiltLowState[channel]) * coefficient;
            const auto low = tiltLowState[channel];
            const auto high = data[i] - low;
            data[i] = low * lowRamp.at (i) + high * highRamp.at (i);
        }
    }
}

// FX type 42, FILTER: the voice's filter models (FilterUnit) on the rack's
// two channels, driven by a tanh in front as the voice drives them (or inside,
// for the models that take DRIVE in their loop). Coefficients every 32
// samples, the cutoff glided in octaves over about 20 ms. A model that ever
// gives a non-finite or runaway sample is reset (the loop guard bounds a PATCH
// loop; this keeps one bad sample from sticking).
void IlanaSynthAudioProcessor::FxEngine::processFilter (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto sampleRate = currentSampleRate > 0.0 ? currentSampleRate : 48000.0;
    const auto type = juce::jlimit (0, (int) FilterType::Count - 1, juce::roundToInt (getParam (filterTypeRef)));
    const auto slope24 = getParam (filterSlopeRef) > 0.5f;
    const auto cutoff = juce::jlimit (20.0, sampleRate * 0.45, (double) getParam (filterCutoffRef));
    const auto reso = (double) juce::jlimit (0.0f, 1.0f, getParam (filterResoRef));
    const auto drive = juce::jlimit (1.0f, 10.0f, getParam (filterDriveRef));
    const auto morph = juce::jlimit (0.0f, 1.0f, getParam (filterMorphRef));
    const auto spread = juce::jlimit (0.0f, 1.0f, getParam (filterSpreadRef));
    const auto inside = FilterType::drivesInside (type);

    // Each side's target in octaves above 20 Hz (SPREAD: half an octave either way at most).
    const float target[2] { (float) std::log2 (cutoff / 20.0) + 0.5f * spread, (float) std::log2 (cutoff / 20.0) - 0.5f * spread };
    if (! filterGlideStarted)
    {
        filterOctaves[0] = target[0];
        filterOctaves[1] = target[1];
        filterGlideStarted = true;
    }
    constexpr int step = 32;
    const auto glide = 1.0f - std::exp (-(float) step / (0.02f * (float) sampleRate));
    const auto top = (float) std::log2 (sampleRate * 0.45 / 20.0);

    for (int channel = 0; channel < 2; ++channel)
    {
        filterUnits[channel].setType (type, slope24);
        filterUnits[channel].setDrive (inside ? drive : 1.0f);
    }

    for (int start = 0; start < numSamples; start += step)
    {
        const auto count = juce::jmin (step, numSamples - start);
        for (int channel = 0; channel < 2; ++channel)
            filterOctaves[channel] += (target[channel] - filterOctaves[channel]) * glide;
        const auto same = spread <= 0.0f && std::abs (filterOctaves[0] - filterOctaves[1]) < 1.0e-4f;
        FilterUnit::Coefficients coefficients[2];
        for (int channel = 0; channel < (same ? 1 : 2); ++channel)
            coefficients[channel] = FilterUnit::makeCoefficients (type, sampleRate,
                                                                  20.0 * std::exp2 ((double) juce::jlimit (0.0f, top, filterOctaves[channel])), reso, morph);
        for (int channel = 0; channel < channels; ++channel)
        {
            auto& unit = filterUnits[channel];
            unit.setCoefficients (coefficients[same ? 0 : channel]);
            auto* data = buffer.getWritePointer (channel, start);
            for (int i = 0; i < count; ++i)
            {
                const auto in = ! inside && drive > 1.0f ? FastMath::tanh (data[i] * drive) : data[i];
                auto out = unit.process (in);
                if (! std::isfinite (out) || std::abs (out) > 64.0f)
                {
                    unit.reset();
                    out = 0.0f;
                }
                data[i] = out;
            }
        }
    }
}

void IlanaSynthAudioProcessor::FxEngine::processEq (juce::AudioBuffer<float>& buffer)
{
    Biquad::Coefficients coefficients[3];
    getEqSettings().makeCoefficients (currentSampleRate, coefficients);

    const auto channels = juce::jmin (2, buffer.getNumChannels());

    for (int channel = 0; channel < channels; ++channel)
    {
        auto* data = buffer.getWritePointer (channel);

        for (int band = 0; band < 3; ++band)
        {
            auto& filter = eqBands[channel][band];
            filter.setCoefficients (coefficients[band]);

            for (int i = 0; i < buffer.getNumSamples(); ++i)
                data[i] = filter.process (data[i]);
        }
    }
}

// Vocoder (type 31): the buffer is the carrier; the modulator is the audio
// input (mono sum) or, without one, the module's own TALK.
void IlanaSynthAudioProcessor::FxEngine::processVocoder (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    Vocoder::Settings settings;
    settings.bands = (int) getParam (vocBandsRef);
    settings.width = getParam (vocWidthRef);
    settings.attackMs = getParam (vocAttackRef);
    settings.releaseMs = getParam (vocReleaseRef);
    settings.formantSemitones = getParam (vocFormantRef);
    settings.unvoiced = getParam (vocUnvoicedRef);
    settings.talkRate = getParam (vocRateRef);
    settings.levelDb = getParam (vocLevelRef);
    settings.mix = getParam (vocMixRef);

    // Auto: the input when the host gives one, else TALK. Input chosen with
    // none present gives a silent modulator.
    const auto source = (int) getParam (vocSourceRef);
    const auto haveInput = liveInputSamples > 0;
    const float* modulator = nullptr;

    if (source == 1 || (source == 0 && haveInput))
    {
        if ((int) vocoderModulator.size() < numSamples)
            vocoderModulator.resize ((size_t) numSamples);

        // (The rack can run in chunks: this one starts fxChunkStart into the block.)
        const auto valid = juce::jlimit (0, numSamples, liveInputSamples - fxChunkStart);
        const auto* inL = liveDry.getReadPointer (0) + juce::jmin (fxChunkStart, liveDry.getNumSamples());
        const auto* inR = liveDry.getReadPointer (1) + juce::jmin (fxChunkStart, liveDry.getNumSamples());
        for (int i = 0; i < numSamples; ++i)
            vocoderModulator[(size_t) i] = i < valid ? 0.5f * (inL[i] + inR[i]) : 0.0f;
        modulator = vocoderModulator.data();
    }

    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    vocoder.process (left, right, numSamples, modulator, settings);

    // For the card's band display (read only; the sound doesn't change).
    for (size_t band = 0; band < vocoderBandDisplay.size(); ++band)
        vocoderBandDisplay[band].store (vocoder.getBandLevel ((int) band), std::memory_order_relaxed);
}

// Airwindows (type 30): the chosen algorithm, its knobs, the module's mix.
void IlanaSynthAudioProcessor::FxEngine::processAirwindows (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();

    if (numSamples <= 0 || buffer.getNumChannels() == 0)
        return;

    std::array<float, airwindows::Module::numKnobs> knobs {};
    for (size_t knob = 0; knob < knobs.size(); ++knob)
        knobs[knob] = getParam (awKnobRefs[knob]);

    auto* left = buffer.getWritePointer (0);
    auto* right = left;

    if (buffer.getNumChannels() > 1)
        right = buffer.getWritePointer (1);
    else
    {
        if ((int) airwindowsMonoRight.size() < numSamples)
            airwindowsMonoRight.resize ((size_t) numSamples);
        std::copy (left, left + numSamples, airwindowsMonoRight.begin());
        right = airwindowsMonoRight.data();
    }

    airwindowsModule.process (left, right, numSamples, (int) getParam (awAlgoRef), knobs, getParam (awMixRef));
}

// An Airwindows category module (types 32-41): its chosen effect, as above.
void IlanaSynthAudioProcessor::FxEngine::processAirwindowsCategory (juce::AudioBuffer<float>& buffer, int category)
{
    const auto numSamples = buffer.getNumSamples();
    if (numSamples <= 0 || buffer.getNumChannels() == 0)
        return;

    const auto& info = airwindows::categoryModules()[(size_t) category];
    const auto& refs = awCategoryRefs[(size_t) category];
    std::array<float, airwindows::Module::numKnobs> knobs {};
    for (size_t knob = 0; knob < knobs.size(); ++knob)
        knobs[knob] = getParam (refs[knob + 1]);
    const auto choice = juce::jlimit (0, (int) info.algorithms.size() - 1, (int) getParam (refs[0]));
    const auto algorithm = info.algorithms[(size_t) choice];

    // AW Delay with SYNC on: its time knob(s) set from the host's tempo.
    if (std::strcmp (info.id, "awdelay") == 0 && getParam ("fx_awdelay_sync") > 0.5f)
    {
        const auto beats = getSyncDivisionBeats ((int) getParam ("fx_awdelay_div"));
        const auto seconds = (60.0 / juce::jmax (1.0, currentBpm.load())) * beats;
        for (int knob = 0; knob < (int) knobs.size(); ++knob)
            if (airwindows::delaysync::isTimeKnob (algorithm, knob))
                knobs[(size_t) knob] = airwindows::delaysync::knobFor (algorithm, seconds, currentSampleRate);
    }

    auto* left = buffer.getWritePointer (0);
    auto* right = left;
    if (buffer.getNumChannels() > 1)
        right = buffer.getWritePointer (1);
    else
    {
        if ((int) airwindowsMonoRight.size() < numSamples)
            airwindowsMonoRight.resize ((size_t) numSamples);
        std::copy (left, left + numSamples, airwindowsMonoRight.begin());
        right = airwindowsMonoRight.data();
    }

    awCategoryModules[(size_t) category].process (left, right, numSamples, algorithm, knobs,
                                                  getParam (refs[6]));
}

void IlanaSynthAudioProcessor::FxEngine::preloadAirwindowsCategory (int category, int choice)
{
    if (category < 0 || category >= numAwCategories)
        return;
    const auto& info = airwindows::categoryModules()[(size_t) category];
    awCategoryModules[(size_t) category].preload (info.algorithms[(size_t) juce::jlimit (0, (int) info.algorithms.size() - 1, choice)]);
}

void IlanaSynthAudioProcessor::FxEngine::processUtility (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto gain = juce::Decibels::decibelsToGain (getParam ("fx_util_gain"));
    const auto mono = getParam ("fx_util_mono") > 0.5f;
    const auto invert = getParam ("fx_util_invert") > 0.5f;

    // The signed gain glides, so INVERT fades through 0 across the block
    // instead of stepping the polarity (a click).
    const auto target = invert ? -gain : gain;
    auto& gainRamp = fxRamps[(size_t) FxRamp::UtilGain];
    gainRamp.begin (target, numSamples);

    for (int channel = 0; channel < channels; ++channel)
        if (gainRamp.moving())
            buffer.applyGainRamp (channel, 0, numSamples, gainRamp.from, target);
        else
            buffer.applyGain (channel, 0, numSamples, target);

    if (mono && channels > 1)
    {
        auto* left = buffer.getWritePointer (0);
        auto* right = buffer.getWritePointer (1);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto average = (left[i] + right[i]) * 0.5f;
            left[i] = average;
            right[i] = average;
        }
    }
}

void IlanaSynthAudioProcessor::FxEngine::processOtt (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto amount = juce::jlimit (0.0f, 1.0f, getParam ("fx_ott_amount"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::OttMix];
    mixRamp.begin (getParam ("fx_ott_mix"), numSamples);
    const auto lowCoefficient = (float) juce::jlimit (0.0, 1.0, 2.0 * juce::MathConstants<double>::pi * 200.0 / currentSampleRate);
    const auto highCoefficient = (float) juce::jlimit (0.0, 1.0, 2.0 * juce::MathConstants<double>::pi * 2000.0 / currentSampleRate);
    const auto envelopeCoefficient = (float) std::exp (-1.0 / (0.01 * currentSampleRate));
    float bandGains[3] { 1.0f, 1.0f, 1.0f }; // for the card's meters only

    for (int channel = 0; channel < channels; ++channel)
    {
        auto* data = buffer.getWritePointer (channel);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto input = data[i];
            ottLowState[channel][0] += (input - ottLowState[channel][0]) * lowCoefficient;
            const auto low = ottLowState[channel][0];
            const auto rest = input - low;
            ottHighState[channel][0] += (rest - ottHighState[channel][0]) * highCoefficient;
            const auto mid = ottHighState[channel][0];
            const auto high = rest - mid;

            const float bands[3] { low, mid, high };
            auto output = 0.0f;

            for (int band = 0; band < 3; ++band)
            {
                const auto magnitude = std::abs (bands[band]);
                auto& envelope = ottEnvelope[channel][band];
                envelope = magnitude + (envelope - magnitude) * envelopeCoefficient;

                const auto gain = juce::jlimit (0.25f, 4.0f, std::pow (envelope + 0.001f, -0.6f * amount));
                output += bands[band] * gain;
                bandGains[band] = gain;
            }

            data[i] = input + (output - input) * mixRamp.at (i);
        }
    }

    for (int band = 0; band < 3; ++band)
        ottBandGain[(size_t) band].store (bandGains[band]);
}

void IlanaSynthAudioProcessor::FxEngine::processLimiter (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    auto& ceilingRamp = fxRamps[(size_t) FxRamp::LimitCeiling];
    ceilingRamp.begin (juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 0.0f, getParam ("fx_limit_ceiling"))), numSamples);
    const auto releaseMs = juce::jmax (1.0f, getParam ("fx_limit_release"));
    const auto releaseCoefficient = (float) std::exp (-1.0 / ((double) releaseMs * 0.001 * currentSampleRate));

    auto deepestGain = 1.0f; // for the card's meter only

    // Stereo-linked, as the compressor: one envelope on the louder side.
    auto envelope = juce::jmax (limiterEnvelope[0], limiterEnvelope[1]);
    for (int i = 0; i < numSamples; ++i)
    {
        auto magnitude = 0.0f;
        for (int channel = 0; channel < channels; ++channel)
            magnitude = juce::jmax (magnitude, std::abs (buffer.getSample (channel, i)));
        const auto ceiling = ceilingRamp.at (i);

        if (magnitude > envelope)
            envelope = magnitude;
        else
            envelope = magnitude + (envelope - magnitude) * releaseCoefficient;

        const auto gain = envelope > ceiling ? ceiling / envelope : 1.0f;
        deepestGain = juce::jmin (deepestGain, gain);
        for (int channel = 0; channel < channels; ++channel)
            buffer.getWritePointer (channel)[i] *= gain;
    }
    limiterEnvelope[0] = limiterEnvelope[1] = envelope;

    limiterGainReduction.store (deepestGain);
}

void IlanaSynthAudioProcessor::FxEngine::processWidener (juce::AudioBuffer<float>& buffer)
{
    if (buffer.getNumChannels() < 2)
        return;

    const auto numSamples = buffer.getNumSamples();
    const auto width = juce::jlimit (0.0f, 2.0f, getParam ("fx_width"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::WidthMix];
    mixRamp.begin (getParam ("fx_width_mix"), numSamples);
    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);

    for (int i = 0; i < numSamples; ++i)
    {
        const auto mid = (left[i] + right[i]) * 0.5f;
        const auto side = (left[i] - right[i]) * 0.5f * width;
        const auto wetL = mid + side;
        const auto wetR = mid - side;
        const auto mix = mixRamp.at (i);
        left[i] = left[i] + (wetL - left[i]) * mix;
        right[i] = right[i] + (wetR - right[i]) * mix;
    }
}

void IlanaSynthAudioProcessor::FxEngine::processTremolo (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    const auto rate = juce::jlimit (0.05f, 20.0f, getParam ("fx_trem_rate"));
    const auto depth = juce::jlimit (0.0f, 1.0f, getParam ("fx_trem_depth"));
    const auto shape = juce::jlimit (0, 5, (int) getParam ("fx_trem_shape"));
    const auto increment = (double) rate / currentSampleRate;

    // S&H used to fall through lfoShapeValue's shapes to a constant 0: a
    // plain level drop, while its card drew random steps (ilana 2026-11-22:
    // "make S&H actually work"). It holds a new random level each cycle.
    const auto sampleHold = shape == 5;
    const auto ease = (float) (1.0 - std::exp (-1.0 / (0.002 * currentSampleRate)));

    for (int i = 0; i < numSamples; ++i)
    {
        auto value = 0.0f;
        if (sampleHold)
        {
            tremoloEased += (tremoloHeld - tremoloEased) * ease;
            value = tremoloEased;
        }
        else
        {
            value = lfoShapeValue (shape, tremoloPhase);
        }
        const auto gain = 1.0f - depth * (0.5f - 0.5f * value);

        for (int channel = 0; channel < numChannels; ++channel)
            buffer.getWritePointer (channel)[i] *= gain;

        tremoloPhase += increment;

        if (tremoloPhase >= 1.0)
        {
            tremoloPhase -= 1.0;
            if (sampleHold)
                tremoloHeld = tremoloRandom.nextFloat() * 2.0f - 1.0f;
        }
    }
}

void IlanaSynthAudioProcessor::FxEngine::processFreqShift (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto shiftHz = juce::jlimit (-2000.0f, 2000.0f, getParam ("fx_shifter_shift"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::ShifterMix];
    mixRamp.begin (getParam ("fx_shifter_mix"), numSamples);
    const auto increment = (double) shiftHz / currentSampleRate;
    constexpr auto coefficient = 0.6f;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto phaseSin = (float) std::sin (juce::MathConstants<double>::twoPi * shifterPhase);
        const auto phaseCos = (float) std::cos (juce::MathConstants<double>::twoPi * shifterPhase);

        for (int channel = 0; channel < channels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);
            const auto input = data[i];

            // First-order allpass quadrature approximation
            const auto quadrature = -coefficient * input + shifterDelay[channel] + coefficient * shifterAllpass[channel];
            shifterDelay[channel] = input;
            shifterAllpass[channel] = quadrature;

            const auto shifted = input * phaseCos - quadrature * phaseSin;
            data[i] = input + (shifted - input) * mixRamp.at (i);
        }

        shifterPhase += increment;

        if (shifterPhase >= 1.0)
            shifterPhase -= 1.0;
        else if (shifterPhase < 0.0)
            shifterPhase += 1.0;
    }
}

void IlanaSynthAudioProcessor::FxEngine::processRingMod (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto numChannels = buffer.getNumChannels();
    const auto frequency = juce::jlimit (1.0f, 5000.0f, getParam ("fx_ring_freq"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::RingMix];
    mixRamp.begin (getParam ("fx_ring_mix"), numSamples);
    const auto increment = (double) frequency / currentSampleRate;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto carrier = (float) std::sin (juce::MathConstants<double>::twoPi * ringPhase);

        for (int channel = 0; channel < numChannels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);
            data[i] = data[i] + (data[i] * carrier - data[i]) * mixRamp.at (i);
        }

        ringPhase += increment;

        if (ringPhase >= 1.0)
            ringPhase -= 1.0;
    }
}

void IlanaSynthAudioProcessor::FxEngine::processOctaver (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    auto& mixRamp = fxRamps[(size_t) FxRamp::OctaverMix];
    mixRamp.begin (getParam ("fx_octaver_mix"), numSamples);

    for (int channel = 0; channel < channels; ++channel)
    {
        auto* data = buffer.getWritePointer (channel);
        octaverShift[channel].setRatio (0.5);

        for (int i = 0; i < numSamples; ++i)
        {
            octaverShift[channel].push (data[i]);
            const auto shifted = octaverShift[channel].process();
            data[i] = data[i] + (shifted - data[i]) * mixRamp.at (i);
        }
    }
}

void IlanaSynthAudioProcessor::FxEngine::processVowel (juce::AudioBuffer<float>& buffer)
{
    static const float formant1[5] { 800.0f, 400.0f, 350.0f, 450.0f, 325.0f };
    static const float formant2[5] { 1150.0f, 1600.0f, 1700.0f, 800.0f, 700.0f };

    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto morph = juce::jlimit (0.0f, 1.0f, getParam ("fx_vowel_morph"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::VowelMix];
    mixRamp.begin (getParam ("fx_vowel_mix"), numSamples);
    const auto position = morph * 4.0f;
    const auto index = juce::jlimit (0, 3, (int) position);
    const auto frac = position - (float) index;
    const auto f1 = formant1[index] + (formant1[index + 1] - formant1[index]) * frac;
    const auto f2 = formant2[index] + (formant2[index + 1] - formant2[index]) * frac;

    for (int channel = 0; channel < channels; ++channel)
    {
        vowelFilters[channel][0].setMode (Svf::Mode::BandPass);
        vowelFilters[channel][1].setMode (Svf::Mode::BandPass);
        vowelFilters[channel][2].setMode (Svf::Mode::BandPass);
        vowelFilters[channel][0].setCutoff (f1);
        vowelFilters[channel][0].setResonance (0.82);
        vowelFilters[channel][1].setCutoff (f2);
        vowelFilters[channel][1].setResonance (0.82);
        vowelFilters[channel][2].setCutoff (juce::jlimit (100.0, currentSampleRate * 0.45, f2 * 2.4));
        vowelFilters[channel][2].setResonance (0.8);

        auto* data = buffer.getWritePointer (channel);

        for (int i = 0; i < numSamples; ++i)
        {
            const auto input = data[i];
            const auto wet = vowelFilters[channel][0].processSample (input)
                             + vowelFilters[channel][1].processSample (input) * 0.7f
                             + vowelFilters[channel][2].processSample (input) * 0.35f;
            data[i] = input + (wet - input) * mixRamp.at (i);
        }
    }
}

void IlanaSynthAudioProcessor::FxEngine::processFeedback (juce::AudioBuffer<float>& buffer)
{
    const auto numSamples = buffer.getNumSamples();
    const auto channels = juce::jmin (2, buffer.getNumChannels());
    const auto amount = juce::jlimit (0.0f, 0.95f, getParam ("fx_feedback_amount"));
    const auto delaySamples = juce::jlimit (1.0f, (float) (currentSampleRate * 0.11),
                                            (float) (getParam ("fx_feedback_delay") * 0.001 * currentSampleRate));
    const auto tone = juce::jlimit (0.0f, 1.0f, getParam ("fx_feedback_tone"));
    auto& mixRamp = fxRamps[(size_t) FxRamp::FeedbackMix];
    mixRamp.begin (getParam ("fx_feedback_mix"), numSamples);
    const auto coefficient = 1.0f - tone * 0.9f;

    for (int i = 0; i < numSamples; ++i)
    {
        for (int channel = 0; channel < channels; ++channel)
        {
            auto* data = buffer.getWritePointer (channel);
            const auto delayed = feedbackLine.popSample (channel, delaySamples, true);

            feedbackState[channel] += (delayed - feedbackState[channel]) * coefficient;
            feedbackLine.pushSample (channel, data[i] + feedbackState[channel] * amount);
            data[i] += delayed * mixRamp.at (i);
        }
    }
}

// The effects' part of prepareToPlay (as it was there, line for line).
void IlanaSynthAudioProcessor::FxEngine::prepare (double sampleRate, int samplesPerBlock, int expectedBlockSize)
{
    // (setSize leaves new memory as it found it: the tape and stutter heads
    // read a sample ahead of what they wrote, so start them from silence.)
    stutterBuffer.setSize (2, (int) (sampleRate * maxDelaySeconds), false, false, true); // a 1/1 loop down to 30 BPM
    stutterBuffer.clear();

    for (int channel = 0; channel < 2; ++channel)
    {
        tapeShift[channel].prepare (sampleRate);
        shimmerShift[channel].prepare (sampleRate);
        smear[channel].prepare (sampleRate);
    }
    freeze.prepare (sampleRate);
    for (auto& unit : filterUnits)
        unit.prepare (sampleRate);
    filterGlideStarted = false;

    haasLine.setMaximumDelayInSamples ((int) (sampleRate * 0.06));

    tapeStopBuffer.setSize (2, (int) (sampleRate * 2.0), false, false, true);
    tapeStopBuffer.clear();
    tapeStopWrite = 0;
    tapeStopRead = 0.0;
    tapeStopRate = 1.0f;
    tapeStopLagFade = 1.0f;

    for (int channel = 0; channel < 2; ++channel)
    {
        octaverShift[channel].prepare (sampleRate);

        for (auto& band : eqBands[channel])
            band.reset();

        for (int band = 0; band < 3; ++band)
        {
            vowelFilters[channel][band].setSampleRate (sampleRate);
            vowelFilters[channel][band].setMode (Svf::Mode::BandPass);
            vowelFilters[channel][band].reset();
        }
    }

    flangerPhase = 0.0;
    dimPhase = 0.0;
    tremoloPhase = 0.0;
    tremoloRandom.setSeed (0x7e301d);
    tremoloHeld = tremoloEased = 0.0f;
    shifterPhase = 0.0;
    ringPhase = 0.0;
    gatePhase = 0.0;
    gateEnvelope = 1.0f;
    gatedReverbEnvelope = 0.0f;
    reverbKeepDryHold = 0;
    duckEnvelope = 0.0f;

    for (int channel = 0; channel < 2; ++channel)
    {
        tiltLowState[channel] = 0.0f;
        tiltHighState[channel] = 0.0f;
        limiterEnvelope[channel] = 0.0f;
        shifterAllpass[channel] = 0.0f;
        shifterDelay[channel] = 0.0f;

        for (int band = 0; band < 3; ++band)
            ottEnvelope[channel][band] = 0.0f;
    }

    compEnvelope[0] = 0.0f;
    compEnvelope[1] = 0.0f;
    ampLowState[0] = 0.0f;
    ampLowState[1] = 0.0f;
    ampHighState[0] = 0.0f;
    ampHighState[1] = 0.0f;

    wowPhase = 0.0;

    crushCounter = 0;
    delayDampState[0] = 0.0f;
    delayDampState[1] = 0.0f;

    const juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) samplesPerBlock, 2 };

    haasLine.prepare (spec);
    haasLine.reset();

    feedbackLine.setMaximumDelayInSamples ((int) (sampleRate * 0.12));
    feedbackLine.prepare (spec);
    feedbackLine.reset();
    feedbackState[0] = 0.0f;
    feedbackState[1] = 0.0f;
    stutterPosition = 0.0;
    stutterRate = 1.0f;

    flangerLine.setMaximumDelayInSamples ((int) (sampleRate * 0.05));
    flangerLine.prepare (spec);
    flangerLine.reset();

    dimLine.setMaximumDelayInSamples ((int) (sampleRate * 0.15));
    dimLine.prepare (spec);
    dimLine.reset();

    springComb.setMaximumDelayInSamples ((int) (sampleRate * 0.05));
    springComb.prepare (spec);
    springComb.reset();

    chorus.prepare (spec);
    chorus.reset();

    phaser.prepare (spec);
    phaser.reset();

    convolution.prepare (spec);
    convolution.reset();

    // 8.5 s: a synced 1/1 (four beats) fits down to 30 BPM (it was 2 s,
    // so 1/1 clamped below 126 BPM and left the grid).
    delayLine.setMaximumDelayInSamples ((int) (sampleRate * maxDelaySeconds));
    delayLine.prepare (spec);
    delayLine.reset();

    combLine.setMaximumDelayInSamples ((int) (sampleRate * 0.15));
    combLine.prepare (spec);
    combLine.reset();

    reverb.setSampleRate (sampleRate);
    reverb.reset();
    naturalRoom.prepare (sampleRate);
    reverbDryScratch.setSize (2, samplesPerBlock, false, false, true);
    switchDry.setSize (2, samplesPerBlock, false, false, true);
    // (Sized here so the audio thread need not; the grows in processReverb and
    // processAirwindows stay as a guard for a longer block.)
    reverbScratch.setSize (2, juce::jmax (samplesPerBlock, expectedBlockSize), false, false, true);
    airwindowsMonoRight.assign ((size_t) juce::jmax (samplesPerBlock, expectedBlockSize), 0.0f);
    airwindowsModule.prepare (sampleRate, samplesPerBlock);
    for (auto& module : awCategoryModules)
        module.prepare (sampleRate, samplesPerBlock);
    vocoder.prepare (sampleRate);
    vocoderModulator.assign ((size_t) juce::jmax (samplesPerBlock, expectedBlockSize), 0.0f);
}

// The effects' part of a patch change (cutPatchTails), on the audio thread
// and without allocating.
void IlanaSynthAudioProcessor::FxEngine::reset()
{
    for (auto& unit : filterUnits)
        unit.reset();
    filterGlideStarted = false;

    for (int channel = 0; channel < 2; ++channel)
    {
        tapeShift[channel].reset();
        shimmerShift[channel].reset();
        octaverShift[channel].reset();
        smear[channel].reset();
        feedbackState[channel] = 0.0f;
        delayDampState[channel] = 0.0f;
    }

    freeze.reset();
    stutterBuffer.clear();
    // (Its loop is gone: STUTTER still on captures again from the next sound,
    // as when it is switched on, instead of looping the cleared buffer.)
    stutterWasOn = false;
    stutterRecording = false;
    stutterArmed = false;
    // (The tape back at speed too: stopped, it read the cleared ring as
    // silence for a whole STOP TIME.)
    tapeStopBuffer.clear(); tapeStopWrite = 0; tapeStopRead = 0.0; tapeStopRate = 1.0f; tapeStopLagFade = 1.0f;
    haasLine.reset();
    feedbackLine.reset();
    flangerLine.reset();
    dimLine.reset();
    springComb.reset();
    chorus.reset();
    phaser.reset();
    convolution.reset();
    delayLine.reset();
    combLine.reset();
    reverb.reset();
    naturalRoom.reset();
    airwindowsModule.reset();
    for (auto& module : awCategoryModules)
        module.reset();
    vocoder.reset();

    // The effects' own LFOs and followers restart too (a Dimension or flanger
    // phase left by the last patch otherwise changes how this one starts).
    flangerPhase = 0.0;
    dimPhase = 0.0;
    tremoloPhase = 0.0;
    tremoloRandom.setSeed (0x7e301d);
    tremoloHeld = tremoloEased = 0.0f;
    shifterPhase = 0.0;
    ringPhase = 0.0;
    gatePhase = 0.0;
    gateEnvelope = 1.0f;
    gatedReverbEnvelope = 0.0f;
    reverbKeepDryHold = 0;
    duckEnvelope = 0.0f;
    for (int channel = 0; channel < 2; ++channel)
    {
        limiterEnvelope[channel] = 0.0f;
        for (int band = 0; band < 3; ++band)
            ottEnvelope[channel][band] = 0.0f;
    }
    compEnvelope[0] = compEnvelope[1] = 0.0f;

    // The effects' filters and followers that the lists above leave out
    // (OTT, tilt, EQ, vowel, frequency shifter, amp, crush): their state
    // otherwise rings into the next patch.
    for (int channel = 0; channel < 2; ++channel)
    {
        for (int band = 0; band < 2; ++band)
            ottLowState[channel][band] = ottHighState[channel][band] = 0.0f;
        tiltLowState[channel] = tiltHighState[channel] = 0.0f;
        shifterAllpass[channel] = shifterDelay[channel] = 0.0f;
        ampLowState[channel] = ampHighState[channel] = 0.0f;
        crushHold[channel] = 0.0f;
        for (auto& band : eqBands[channel])
            band.reset();
        for (auto& filter : vowelFilters[channel])
            filter.reset();
    }
    crushCounter = 0;
}

// The memory one effect type keeps (delay lines, loops, tails, filters),
// emptied while other types go on running on the same engine.
void IlanaSynthAudioProcessor::FxEngine::resetMemoryOf (int type)
{
    switch (type)
    {
        case 5:  combLine.reset(); break;
        case 6:  phaser.reset(); break;
        case 7:  chorus.reset(); break;
        case 8:  haasLine.reset(); break;
        case 9:
            delayLine.reset();
            duckEnvelope = 0.0f;
            for (int channel = 0; channel < 2; ++channel)
            {
                tapeShift[channel].reset();
                delayDampState[channel] = 0.0f;
            }
            break;
        case 10:
            stutterBuffer.clear();
            stutterWasOn = stutterRecording = stutterArmed = false;
            break;
        case 11: for (auto& unit : smear) unit.reset(); break;
        case 12: freeze.reset(); break;
        case 13:
            reverb.reset();
            naturalRoom.reset();
            convolution.reset();
            springComb.reset();
            gatedReverbEnvelope = 0.0f;
            reverbKeepDryHold = 0;
            for (auto& shift : shimmerShift) shift.reset();
            break;
        case 14: flangerLine.reset(); flangerPhase = 0.0; break;
        case 15: dimLine.reset(); dimPhase = 0.0; break;
        case 17: tapeStopBuffer.clear(); tapeStopWrite = 0; tapeStopRead = 0.0; tapeStopRate = 1.0f; tapeStopLagFade = 1.0f; break;
        case 26: for (auto& shift : octaverShift) shift.reset(); break;
        case 28:
            feedbackLine.reset();
            feedbackState[0] = feedbackState[1] = 0.0f;
            break;
        case 30: airwindowsModule.reset(); break;
        case 31: vocoder.reset(); break;
        case 42:
            for (auto& unit : filterUnits)
                unit.reset();
            filterGlideStarted = false;
            break;
        default:
            if (const auto category = airwindows::categoryForFxType (type); category >= 0)
                awCategoryModules[(size_t) category].reset();
            break; // (the rest keep only a few samples of state)
    }
}
