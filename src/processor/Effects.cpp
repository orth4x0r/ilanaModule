#include "ProcessorInternal.h"
#include "PatchGraphRunner.h"
#include "PatchGraphState.h"
#include "../dsp/FastMath.h"
#include "../dsp/airwindows/DelaySync.h"
#include "../SafeXml.h"

// The FX engines' host here: the processor's own knobs, mod and clock
// (FxEngine.h). Defined here (as the rack is), not in the header, so that FxEngine.cpp, which
// other hosts link, never refers to the processor.
struct IlanaSynthAudioProcessor::ProcessorFxHost final : FxHost
{
    explicit ProcessorFxHost (IlanaSynthAudioProcessor& ownerToUse)
        : FxHost (ownerToUse.currentSampleRate, ownerToUse.currentBpm, ownerToUse.hostPpq, ownerToUse.hostPlaying,
                  ownerToUse.lfoRandom, ownerToUse.liveDry, ownerToUse.liveInputSamples, ownerToUse.fxChunkStart,
                  ownerToUse.tapStepIds, ownerToUse.gateStepIds, ownerToUse.euclidDisplayStep),
          owner (ownerToUse)
    {
    }

    float getParam (const char* id) const override { return owner.getParam (id); }
    float getParam (const ParamRef& ref) const override { return owner.getParam (ref); }
    float getFxMod (Mod::Destination destination, float depth) const override { return owner.getFxMod (destination, depth); }
    bool isContinuous (const char* id) const override
    {
        const auto* entry = owner.findParam (id);
        return entry != nullptr && ! entry->discrete;
    }
    EqSettings getEqSettings() const override { return owner.getEqSettings(); }

    IlanaSynthAudioProcessor& owner;
};

std::unique_ptr<IlanaSynthAudioProcessor::FxHost> IlanaSynthAudioProcessor::makeFxHost()
{
    return std::make_unique<ProcessorFxHost> (*this);
}

// The rack. PATCHER on: the slots as the nodes of the patcher's graph
// (processEffectsPatched). Otherwise the rack's routing (fx_routing): SERIES,
// each effect feeds the next one (as every patch before it was added);
// PARALLEL, each effect hears the rack's input and their outputs are averaged.
//
// Roadmap step 17: SERIES and PARALLEL run through the rack's compiled graph
// (getFxRackGraph), which renders exactly what the fixed loop renders
// (ILANA_TEST_ONLY=graph). The plan is made on the message thread for the slots as
// they are; for the moment after a slot is added, removed, bypassed or
// soloed, until the new plan is in, the fixed loop runs instead (the same
// sound). Offline the plan is made here, at once.
//
// The patcher's LFO boxes (FxLfo.h): while any of their cables moves a knob,
// the rack runs in chunks of FxLfo::chunk samples and the LFOs step between
// them (the effects read their knobs once per call). Without one, nothing
// here changes what runs.
void IlanaSynthAudioProcessor::processEffects (juce::AudioBuffer<float>& buffer)
{
    const auto* program = fxLfoProgram.load (std::memory_order_acquire);
    if (program == nullptr || program->numRoutes == 0)
    {
        if (fxLfoRunning)
        {
            for (auto& mods : fxLfoSlotMods)
                mods.count = 0;
            fxLfoRunning = false;
        }
        fxBlockLength = buffer.getNumSamples();
        processEffectsNow (buffer);
        fxClock += buffer.getNumSamples();
        return;
    }

    fxLfoRunning = true;
    const auto total = buffer.getNumSamples();
    fxBlockLength = total;
    for (int start = 0; start < total; start += FxLfo::chunk)
    {
        const auto length = juce::jmin (FxLfo::chunk, total - start);
        advanceFxLfos (*program, length);
        if (start == 0 && length == total)
        {
            processEffectsNow (buffer);
            break;
        }
        juce::AudioBuffer<float> part (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, length);
        fxChunkStart = start;
        processEffectsNow (part);
        fxChunkStart = 0;
    }
    fxClock += total;
}

// The LFOs' values for the chunk about to run (each slot's offsets), then
// on by the chunk.
void IlanaSynthAudioProcessor::advanceFxLfos (const FxLfoProgram& program, int numSamples)
{
    const auto sampleRate = juce::jmax (1.0, currentSampleRate);
    const auto bpm = juce::jlimit (20.0, 999.0, currentBpm.load());
    const auto playing = hostPlaying.load();
    const auto ppq = hostPpq.load();
    if (ppq != fxLfoLastPpq)
    {
        fxLfoLastPpq = ppq;
        fxLfoSamplesSincePpq = 0;
    }
    const auto ppqNow = ppq + (double) fxLfoSamplesSincePpq / sampleRate * bpm / 60.0;
    fxLfoSamplesSincePpq += numSamples;

    // RETRIG: notes since the last chunk.
    const auto notes = noteOnCount.load (std::memory_order_relaxed);
    const auto newNote = notes != fxLfoLastNoteCount;
    fxLfoLastNoteCount = notes;

    std::array<float, FxLfo::maxLfos> outputs {};
    for (int l = 0; l < FxLfo::maxLfos; ++l)
    {
        if (! program.used[(size_t) l])
            continue;
        const auto& settings = program.settings[(size_t) l];
        auto& state = fxLfoStates[(size_t) l];

        double cyclesPerSample = settings.rateHz / sampleRate;
        double synced = -1.0;
        if (settings.sync)
        {
            const auto beats = FxLfo::divisionBeats (settings.division);
            cyclesPerSample = bpm / 60.0 / beats / sampleRate;
            if (playing)
            {
                const auto atEnd = (ppqNow + (double) numSamples / sampleRate * bpm / 60.0) / beats;
                synced = atEnd - std::floor (atEnd);
            }
        }

        // (The bar decides a synced LFO while the transport plays.)
        if (settings.retrig && newNote && synced < 0.0)
            state.retrigger (settings);

        const auto shapeValue = state.smooth (settings, state.shapeValue (settings), cyclesPerSample, numSamples, sampleRate);
        outputs[(size_t) l] = FxLfo::output (settings, shapeValue);
        fxLfoShownValue[(size_t) l].store (shapeValue, std::memory_order_relaxed);
        fxLfoShownPhase[(size_t) l].store ((float) std::fmod (state.phase + settings.phase, 1.0), std::memory_order_relaxed);

        state.advance (settings, cyclesPerSample, numSamples, synced);
    }

    for (auto& mods : fxLfoSlotMods)
        mods.count = 0;
    for (int r = 0; r < program.numRoutes; ++r)
    {
        const auto& route = program.routes[(size_t) r];
        auto& mods = fxLfoSlotMods[(size_t) route.slot];
        const auto offset = outputs[(size_t) route.lfo] * route.amount;
        // (Two LFOs on one knob add up.)
        auto k = 0;
        while (k < mods.count && mods.index[(size_t) k] != route.index)
            ++k;
        if (k == mods.count)
        {
            mods.index[(size_t) k] = route.index;
            mods.parameter[(size_t) k] = route.parameter;
            mods.offset[(size_t) k] = 0.0f;
            ++mods.count;
        }
        mods.offset[(size_t) k] = juce::jlimit (-1.0f, 1.0f, mods.offset[(size_t) k] + offset);
    }
}

void IlanaSynthAudioProcessor::resetFxLfos()
{
    for (int l = 0; l < FxLfo::maxLfos; ++l)
        fxLfoStates[(size_t) l].reset (l + 1);
    fxLfoLastPpq = -1.0;
    fxLfoSamplesSincePpq = 0;
    fxLfoLastNoteCount = noteOnCount.load (std::memory_order_relaxed);
}

float IlanaSynthAudioProcessor::getFxLfoPhase (int id) const
{
    return juce::isPositiveAndBelow (id - 1, FxLfo::maxLfos) ? fxLfoShownPhase[(size_t) (id - 1)].load (std::memory_order_relaxed) : 0.0f;
}

float IlanaSynthAudioProcessor::getFxLfoOffset (int slotIndex, const juce::String& parameterId) const
{
    const auto* entry = findParam (parameterId.toRawUTF8());
    if (entry == nullptr || ! juce::isPositiveAndBelow (slotIndex, numFxSlots))
        return 0.0f;
    const auto& mods = fxLfoSlotMods[(size_t) slotIndex];
    for (int k = 0; k < mods.count; ++k)
        if (mods.index[(size_t) k] == entry->index)
            return mods.offset[(size_t) k];
    return 0.0f;
}

void IlanaSynthAudioProcessor::processEffectsNow (juce::AudioBuffer<float>& buffer)
{
    if (getParam (fxPatcherRef) > 0.5f)
        return processEffectsPatched (buffer);

    // A slot on its way out (bypassed since the last block) or back in fades
    // over this block (so does one soloed or un-soloed), in the fixed loop: the compiled plan leaves a bypassed
    // slot out at once. (Live a new plan is a block late, so the fade was
    // heard; Freeze and Export compile at once and cut with a click.)
    for (int index = 0; index < numFxSlots; ++index)
        if (isFxSlotActive (index) != fxSlotLive[(size_t) index]
            || (fxSlotLive[(size_t) index] && (getParam (fxSlotIds[(size_t) index].solo) > 0.5f) != (slotSoloRamps[(size_t) index].last > 0.5f)))
        {
            processEffectsFixed (buffer);
            return;
        }

    const auto signature = fxRackSignature();
    const auto* plan = fxRackRunner->activePlan();

    if (plan == nullptr || plan->tag != signature)
    {
        if (isNonRealtime())
        {
            compileFxRackPlan (signature);
            plan = fxRackRunner->activePlan();
        }
        else if (! fxRackCompileWanted.exchange (true))
        {
            triggerAsyncUpdate();
        }
    }

    if (plan != nullptr && plan->tag == signature)
        return processEffectsGraph (buffer, *fxRackRunner);

    processEffectsFixed (buffer);
}

// The fixed loop (the rack before step 17, and its stand-in while a new plan
// is on its way).
void IlanaSynthAudioProcessor::processEffectsFixed (juce::AudioBuffer<float>& buffer)
{
    if (getParam (fxRoutingRef) > 0.5f)
        return processEffectsParallel (buffer);

    for (int slot = 1; slot <= numFxSlots; ++slot)
    {
        if (! fxSlotRuns (slot - 1))
        {
            clearFxSlotMeters (slot - 1);
            continue;
        }

        runFxSlot (slot, buffer);
    }

    sanitiseBuffer (buffer);
}

// The rack sleeps through silence: once its input and output have both been
// under -110 dB for 9 s (longer than the delay line: every echo out, every tail rung out, nothing the effects make on
// their own), the effects stop running and the output is silence, until the
// input is above -110 dB again. Effects that sound without input (feedback,
// self-oscillation) keep their output up, so they never sleep.
void IlanaSynthAudioProcessor::processEffectsUnlessAsleep (juce::AudioBuffer<float>& buffer)
{
    constexpr auto silence = 3.0e-6f;
    const auto peakOf = [&buffer]
    {
        auto peak = 0.0f;
        for (int channel = 0; channel < juce::jmin (2, buffer.getNumChannels()); ++channel)
        {
            const auto range = juce::FloatVectorOperations::findMinAndMax (buffer.getReadPointer (channel), buffer.getNumSamples());
            peak = juce::jmax (peak, -range.getStart(), range.getEnd());
        }
        return peak;
    };

    const auto inputSilent = peakOf() < silence;
    if (fxAsleep && inputSilent)
    {
        buffer.clear();
        for (int slot = 0; slot < numFxSlots; ++slot)
            clearFxSlotMeters (slot);
        return;
    }

    fxAsleep = false;
    processEffects (buffer);

    if (inputSilent && peakOf() < silence)
    {
        fxSilentSamples += buffer.getNumSamples();
        fxAsleep = fxSilentSamples >= (int) ((FxEngine::maxDelaySeconds + 0.5) * juce::jmax (1.0, baseSampleRate)) && ! disableFxSleep;
    }
    else
    {
        fxSilentSamples = 0;
    }
}

bool IlanaSynthAudioProcessor::isFxSlotActive (int index)
{
    const auto& ids = fxSlotIds[(size_t) index];
    return (int) getParam (ids.type) != 0 && getParam (ids.bypass) <= 0.5f;
}

// A slot to run this block: a working one, or one bypassed since it last
// ran, which runs once more with its wet part ramped out (runFxSlot) so
// bypassing is not a step.
bool IlanaSynthAudioProcessor::fxSlotRuns (int index)
{
    return isFxSlotActive (index) || fxSlotLive[(size_t) index];
}

void IlanaSynthAudioProcessor::clearFxSlotMeters (int index)
{
    fxSlotCpu[(size_t) index].store (0.0f);
    fxSlotIn[(size_t) index].store (0.0f);
    fxSlotOut[(size_t) index].store (0.0f);
}

// PARALLEL: every working slot runs on its own copy of the rack's input
// (with its own MIX, band and solo exactly as in series), and the copies are
// averaged: out = (1 / N) * sum of the N branches. Averaging, not 1 / sqrt(N),
// because each branch carries the dry signal (MIX below 100 %, a band split's
// untouched part) and EQ / drive / dynamics keep the branches correlated:
// N branches that leave the signal alone give back exactly the input, and a
// rack with one working slot sounds the same in either routing. A soloed
// slot is heard alone (with any other soloed ones, averaged among them);
// the others keep running so their tails and meters stay live.
void IlanaSynthAudioProcessor::processEffectsParallel (juce::AudioBuffer<float>& buffer)
{
    const auto numChannels = buffer.getNumChannels();
    const auto numSamples = buffer.getNumSamples();
    auto active = 0, soloed = 0, fading = 0;

    for (int index = 0; index < numFxSlots; ++index)
    {
        if (! isFxSlotActive (index))
        {
            clearFxSlotMeters (index);
            if (fxSlotLive[(size_t) index])
                ++fading; // (one more block, ramping out)
            continue;
        }

        ++active;
        if (getParam (fxSlotIds[(size_t) index].solo) > 0.5f)
            ++soloed;
    }

    if (active + fading > 0)
    {
        if (fxParallelIn.getNumChannels() < numChannels || fxParallelIn.getNumSamples() < numSamples)
            fxParallelIn.setSize (numChannels, numSamples, false, false, true);
        fxBranch.setSize (numChannels, numSamples, false, false, true); // (the slot works on its whole length)

        for (int channel = 0; channel < numChannels; ++channel)
            fxParallelIn.copyFrom (channel, 0, buffer, channel, 0, numSamples);
        buffer.clear();

        // Each branch's share of the output, taken over the block: one on its
        // way in or out (a bypass, a solo) doesn't step the others' level.
        // (From or to an empty rack each branch fades from or to the dry itself.)
        const auto wasEmpty = std::none_of (fxSlotLive.begin(), fxSlotLive.end(), [] (bool live) { return live; });

        for (int slot = 1; slot <= numFxSlots; ++slot)
        {
            if (! fxSlotRuns (slot - 1))
            {
                fxParallelShares[(size_t) (slot - 1)].last = 0.0f;
                continue;
            }
            const auto isLive = isFxSlotActive (slot - 1);
            const auto isSoloed = isLive && getParam (fxSlotIds[(size_t) (slot - 1)].solo) > 0.5f;
            auto& share = fxParallelShares[(size_t) (slot - 1)];
            if (wasEmpty)
                share.reset();
            share.begin (active == 0 ? 1.0f / (float) fading
                         : soloed > 0 ? (isSoloed ? 1.0f / (float) soloed : 0.0f)
                                      : (isLive ? 1.0f / (float) active : 0.0f), numSamples);

            for (int channel = 0; channel < numChannels; ++channel)
                fxBranch.copyFrom (channel, 0, fxParallelIn, channel, 0, numSamples);

            runFxSlot (slot, fxBranch);

            for (int channel = 0; channel < numChannels; ++channel)
            {
                if (share.moving())
                    buffer.addFromWithRamp (channel, 0, fxBranch.getReadPointer (channel), numSamples, share.from, share.last);
                else if (share.last > 0.0f)
                    buffer.addFrom (channel, 0, fxBranch, channel, 0, numSamples, share.last);
            }
        }
    }

    sanitiseBuffer (buffer);
}

// One working slot on the buffer, in place: its MIX, band and solo, the
// level meters and the CPU share.
void IlanaSynthAudioProcessor::runFxSlot (int slot, juce::AudioBuffer<float>& buffer)
{
    // A slot that is its own instance reads its own copy of its effect's
    // settings (while its card isn't the one in front) and runs on its own
    // engine (engineForSlot).
    struct OwnValues
    {
        const float* previous;
        ~OwnValues() { swapFxParamValues (previous); }
    } ownValues { swapFxParamValues (slotValues[(size_t) (slot - 1)].load (std::memory_order_acquire)) };
    // Its LFO cables' offsets, while it runs (readParam).
    struct LfoMods
    {
        const FxLfoSlotMods* previous;
        ~LfoMods() { swapFxLfoMods (previous); }
    } lfoMods { swapFxLfoMods (fxLfoSlotMods[(size_t) (slot - 1)].count > 0 ? &fxLfoSlotMods[(size_t) (slot - 1)] : nullptr) };

    {
        const auto& ids = fxSlotIds[(size_t) (slot - 1)];
        const auto type = (int) getParam (ids.type);
        // A slot bypassed since it last ran comes here once more: its wet part
        // ramps out over the block (the same ramp as MIX), alone, not soloed.
        const auto working = isFxSlotActive (slot - 1);
        const auto solo = working && getParam (ids.solo) > 0.5f;
        const auto startTicks = juce::Time::getHighResolutionTicks();
        const auto numChannels = buffer.getNumChannels();
        const auto numSamples = buffer.getNumSamples();
        auto& soloRamp = slotSoloRamps[(size_t) (slot - 1)];
        soloRamp.begin (solo ? 1.0f : 0.0f, numSamples);
        // The slot's blend eases across the block from the last one.
        auto& blendRamp = slotBlendRamps[(size_t) (slot - 1)];
        const auto entering = working && fxSlotFaded[(size_t) (slot - 1)];
        if (entering)
        {
            engineForSlot (slot - 1).forgetOutput (type);
            // Back from a bypass: the wet part ramps in from the dry.
            fxSlotFaded[(size_t) (slot - 1)] = false;
            blendRamp.last = 0.0f;
        }
        fxSlotLive[(size_t) (slot - 1)] = working;
        if (! working)
            fxSlotFaded[(size_t) (slot - 1)] = true;
        blendRamp.begin (working ? getParam (ids.mix) : 0.0f, numSamples);
        const auto blend = blendRamp.last;
        const auto blendFrom = blendRamp.from;
        const auto band = (int) getParam (ids.band);
        const auto levelOf = [&buffer, numChannels, numSamples]
        {
            auto sum = 0.0f;
            for (int channel = 0; channel < numChannels; ++channel)
            {
                const auto* data = buffer.getReadPointer (channel);
                for (int i = 0; i < numSamples; ++i)
                    sum += data[i] * data[i];
            }
            return std::sqrt (sum / (float) juce::jmax (1, numChannels * numSamples));
        };
        const auto levelIn = levelOf();

        // MIX is 0 and has been since the last block: the slot passes the
        // signal untouched, so the effect is not run (a bypassed slot is
        // skipped the same way; its memory stays as it was).
        if (blend <= 0.0f && blendFrom <= 0.0f && ! solo && ! soloRamp.moving() && band == 0)
        {
            fxSlotIn[(size_t) (slot - 1)].store (fxSlotIn[(size_t) (slot - 1)].load() * 0.8f + levelIn * 0.2f);
            fxSlotOut[(size_t) (slot - 1)].store (fxSlotOut[(size_t) (slot - 1)].load() * 0.8f + levelIn * 0.2f);
            fxSlotCpu[(size_t) (slot - 1)].store (fxSlotCpu[(size_t) (slot - 1)].load() * 0.9f);
            fxSlotPrevType[(size_t) (slot - 1)] = type;
            return;
        }

        // Skipped for longer than the longest delay memory (maxDelaySeconds): whatever it
        // holds is stale and would replay as new echoes, so it starts empty.
        // (A shared engine is left alone while another slot of the type runs.)
        if (fxClock - fxSlotLastRun[(size_t) (slot - 1)] > (std::int64_t) (FxEngine::maxDelaySeconds * juce::jmax (1.0, currentSampleRate)) + fxBlockLength)
        {
            auto shared = false, othersRunning = false;
            if (slotEngines[(size_t) (slot - 1)].load (std::memory_order_acquire) == nullptr)
                for (int other = 0; other < numFxSlots; ++other)
                    if (other != slot - 1 && fxClock - fxSlotLastRun[(size_t) other] <= 2 * (std::int64_t) expectedBlockSize)
                    {
                        othersRunning = true;
                        shared = shared || (int) getParam (fxSlotIds[(size_t) other].type) == type;
                    }
            // Another slot of another type runs on the same engine: only this
            // type's memory starts empty (a whole reset cut that slot's reverb
            // tail, Freeze or Stutter loop).
            if (othersRunning && ! shared)
                engineForSlot (slot - 1).resetMemoryOf (type);
            else if (! shared)
                engineForSlot (slot - 1).reset();
        }
        fxSlotLastRun[(size_t) (slot - 1)] = fxClock;

        // A different effect than last block (swapped or chosen while playing):
        // its wet part fades in as the old one's fades out across this block,
        // instead of one cutting to the other with a click.
        const auto previousType = fxSlotPrevType[(size_t) (slot - 1)];
        fxSlotPrevType[(size_t) (slot - 1)] = type;
        const auto typeChanged = working && previousType > 0 && previousType != type && band == 0;

        if (band > 0 && numChannels == 2)
        {
            processSlotBand (slot - 1, type, band, buffer, soloRamp, blend, blendFrom);
        }
        else if (solo || soloRamp.moving() || typeChanged || blend < 0.999f || blendFrom < 0.999f)
        {
            // (Sized in prepareToPlay; the grow is for a longer block than announced.)
            if (fxScratch.getNumChannels() < numChannels || fxScratch.getNumSamples() < numSamples)
                fxScratch.setSize (numChannels, numSamples, false, false, true);
            if (typeChanged && (fxScratchOld.getNumChannels() < numChannels || fxScratchOld.getNumSamples() < numSamples))
                fxScratchOld.setSize (numChannels, numSamples, false, false, true);

            // The effect gets a view of exactly this block (it works on getNumSamples()).
            juce::AudioBuffer<float> scratch (fxScratch.getArrayOfWritePointers(), numChannels, numSamples);
            for (int channel = 0; channel < numChannels; ++channel)
                scratch.copyFrom (channel, 0, buffer, channel, 0, numSamples);

            if (! solo && (entering || typeChanged || ! working))
                FxEngine::fadeInput (type, scratch, working);
            engineForSlot (slot - 1).processSlot (type, scratch);

            if (typeChanged)
            {
                juce::AudioBuffer<float> old (fxScratchOld.getArrayOfWritePointers(), numChannels, numSamples);
                for (int channel = 0; channel < numChannels; ++channel)
                    old.copyFrom (channel, 0, buffer, channel, 0, numSamples);
                FxEngine::fadeInput (previousType, old, false);
                engineForSlot (slot - 1).processSlot (previousType, old);
                for (int channel = 0; channel < numChannels; ++channel)
                {
                    scratch.applyGainRamp (channel, 0, numSamples, 0.0f, 1.0f);
                    scratch.addFromWithRamp (channel, 0, old.getReadPointer (channel), numSamples, 1.0f, 0.0f);
                }
                sanitiseBuffer (scratch);
            }

            for (int channel = 0; channel < numChannels; ++channel)
            {
                if (soloRamp.moving())
                {
                    // SOLO takes the dry part away (or gives it back) over the block.
                    auto* out = buffer.getWritePointer (channel);
                    const auto* wet = scratch.getReadPointer (channel);
                    for (int i = 0; i < numSamples; ++i)
                        out[i] = wet[i] + (out[i] - wet[i]) * (1.0f - blendRamp.at (i)) * (1.0f - soloRamp.at (i));
                }
                else if (solo)
                {
                    buffer.copyFrom (channel, 0, scratch, channel, 0, numSamples);
                }
                else if (blendRamp.moving())
                {
                    buffer.applyGainRamp (channel, 0, numSamples, 1.0f - blendFrom, 1.0f - blend);
                    buffer.addFromWithRamp (channel, 0, scratch.getReadPointer (channel), numSamples, blendFrom, blend);
                }
                else
                {
                    buffer.applyGain (channel, 0, numSamples, 1.0f - blend);
                    buffer.addFrom (channel, 0, scratch, channel, 0, numSamples, blend);
                }
            }
        }
        else
        {
            engineForSlot (slot - 1).processSlot (type, buffer);
        }

        // An effect whose output is not finite has latched: it starts empty.
        // (The band splitter's filters too: a NaN they kept would come back
        // every block.)
        if (sanitiseBuffer (buffer))
        {
            engineForSlot (slot - 1).reset();
            fxSplit[(size_t) (slot - 1)].reset();
        }

        {
            auto& in = fxSlotIn[(size_t) (slot - 1)];
            auto& out = fxSlotOut[(size_t) (slot - 1)];
            in.store (in.load() * 0.8f + levelIn * 0.2f);
            out.store (out.load() * 0.8f + levelOf() * 0.2f);
        }

        const auto elapsedSeconds = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - startTicks);
        const auto availableSeconds = (double) numSamples / juce::jmax (1.0, currentSampleRate);
        const auto usage = (float) juce::jlimit (0.0, 1.0, elapsedSeconds / juce::jmax (1.0e-9, availableSeconds));

        auto& cpu = fxSlotCpu[(size_t) (slot - 1)];
        cpu.store (cpu.load() * 0.9f + usage * 0.1f);
    }
}

void IlanaSynthAudioProcessor::processSlotBand (int slot, int type, int band, juce::AudioBuffer<float>& buffer, const BlockRamp& solo, float blend, float blendFrom)
{
    const auto numSamples = buffer.getNumSamples();
    if (fxBand.getNumChannels() < 2 || fxBand.getNumSamples() < numSamples)
        fxBand.setSize (2, numSamples, false, false, true);
    if (fxScratch.getNumChannels() < 2 || fxScratch.getNumSamples() < numSamples)
        fxScratch.setSize (2, numSamples, false, false, true);

    auto& split = fxSplit[(size_t) slot];
    const auto lowTo = getParam ("fx_split_low");
    const auto highTo = juce::jmax (lowTo * 1.5f, getParam ("fx_split_high"));
    const auto rate = juce::jmax (1.0, currentSampleRate);
    const auto lowFrom = split.lastLow, highFrom = split.lastHigh;
    // The crossovers at these frequencies (their coefficients only when they moved).
    const auto setSplit = [&] (float lowHz, float highHz)
    {
        if (split.lastBand != band || split.lastLow != lowHz || split.lastHigh != highHz || split.lastRate != rate)
        {
            const auto fresh = split.lastBand != band || split.lastRate != rate;
            const auto low = juce::IIRCoefficients::makeLowPass (rate, juce::jlimit (20.0, rate * 0.45, (double) lowHz), 0.70710678);
            const auto lowCut = juce::IIRCoefficients::makeHighPass (rate, juce::jlimit (20.0, rate * 0.45, (double) lowHz), 0.70710678);
            const auto high = juce::IIRCoefficients::makeLowPass (rate, juce::jlimit (20.0, rate * 0.45, (double) highHz), 0.70710678);
            const auto highCut = juce::IIRCoefficients::makeHighPass (rate, juce::jlimit (20.0, rate * 0.45, (double) highHz), 0.70710678);
            const auto allpass = [rate] (float hz)
            {
                return juce::IIRCoefficients::makeAllPass (rate, juce::jlimit (20.0, rate * 0.45, (double) hz), 0.70710678);
            };
            for (int channel = 0; channel < 2; ++channel)
            {
                split.allLow[(size_t) channel].setCoefficients (allpass (lowHz));
                split.allHigh[(size_t) channel].setCoefficients (allpass (highHz));
                if (fresh)
                {
                    split.allLow[(size_t) channel].reset();
                    split.allHigh[(size_t) channel].reset();
                }
            }
            for (int stage = 0; stage < 2; ++stage)
                for (int channel = 0; channel < 2; ++channel)
                {
                    // Low: below the low split. Mid: above it and below the
                    // high one. High: above the high split.
                    auto& a = split.lowA[(size_t) stage][(size_t) channel];
                    auto& b = split.lowB[(size_t) stage][(size_t) channel];
                    a.setCoefficients (band == 1 ? low : (band == 2 ? lowCut : highCut));
                    b.setCoefficients (high);
                    if (fresh)
                    {
                        a.reset();
                        b.reset();
                    }
                }
            split.lastBand = band;
            split.lastLow = lowHz;
            split.lastHigh = highHz;
            split.lastRate = rate;
        }
    };
    // (A split that moves does so in steps of 32 samples, not once a block.)
    const auto splitMoves = split.lastBand == band && split.lastRate == rate && (lowFrom != lowTo || highFrom != highTo);
    const auto stepLength = splitMoves ? 32 : juce::jmax (1, numSamples);

    auto* left = buffer.getWritePointer (0);
    auto* right = buffer.getWritePointer (1);
    auto* bandL = fxBand.getWritePointer (0);
    auto* bandR = fxBand.getWritePointer (1);

    // The part the slot works on, taken out of the signal.
    if (band >= 4)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const auto part = band == 4 ? 0.5f * (left[i] + right[i]) : 0.5f * (left[i] - right[i]);
            bandL[i] = bandR[i] = part;
        }
    }
    else
    {
        fxBand.copyFrom (0, 0, buffer, 0, 0, numSamples);
        fxBand.copyFrom (1, 0, buffer, 1, 0, numSamples);
        for (int start = 0; start < numSamples; start += stepLength)
        {
            const auto length = juce::jmin (stepLength, numSamples - start);
            const auto position = (float) (start + length) / (float) numSamples;
            if (splitMoves)
                setSplit (lowFrom + (lowTo - lowFrom) * position, highFrom + (highTo - highFrom) * position);
            else
                setSplit (lowTo, highTo);
            for (int channel = 0; channel < 2; ++channel)
            {
                auto* data = fxBand.getWritePointer (channel, start);
                for (int stage = 0; stage < 2; ++stage)
                {
                    split.lowA[(size_t) stage][(size_t) channel].processSamples (data, length);
                    if (band == 2)
                        split.lowB[(size_t) stage][(size_t) channel].processSamples (data, length);
                }
                // Everything else, which passes around the slot: the signal
                // through the crossovers' allpasses less the band, so the two sum
                // to a flat response.
                auto* rest = buffer.getWritePointer (channel, start);
                if (band != 3)
                    split.allLow[(size_t) channel].processSamples (rest, length);
                if (band != 1)
                    split.allHigh[(size_t) channel].processSamples (rest, length);
            }
        }
    }

    for (int i = 0; i < numSamples; ++i)
    {
        if (band == 4)
            left[i] -= bandL[i], right[i] -= bandL[i];
        else if (band == 5)
            left[i] -= bandL[i], right[i] += bandL[i];
        else
            left[i] -= bandL[i], right[i] -= bandR[i];
    }

    // The slot on its band, with its blend and solo as on the full signal.
    juce::AudioBuffer<float> scratch (fxScratch.getArrayOfWritePointers(), 2, numSamples);
    scratch.copyFrom (0, 0, fxBand, 0, 0, numSamples);
    scratch.copyFrom (1, 0, fxBand, 1, 0, numSamples);
    engineForSlot (slot).processSlot (type, scratch);
    const auto dry = (1.0f - solo.last) * (1.0f - blend), dryFrom = (1.0f - solo.from) * (1.0f - blendFrom);
    const auto wet = solo.last > 0.5f ? 1.0f : blend, wetFrom = solo.from > 0.5f ? 1.0f : blendFrom;
    const auto wetStep = numSamples > 0 ? (wet - wetFrom) / (float) numSamples : 0.0f;
    const auto dryStep = numSamples > 0 ? (dry - dryFrom) / (float) numSamples : 0.0f;
    for (int channel = 0; channel < 2; ++channel)
    {
        auto* out = scratch.getWritePointer (channel);
        const auto* in = fxBand.getReadPointer (channel);
        for (int i = 0; i < numSamples; ++i)
            out[i] = out[i] * (wetFrom + wetStep * (float) i) + in[i] * (dryFrom + dryStep * (float) i);
    }

    // Soloed, the slot's band is all that is heard.
    if (solo.moving())
        buffer.applyGainRamp (0, numSamples, 1.0f - solo.from, 1.0f - solo.last);
    else if (solo.last > 0.5f)
        buffer.clear();

    const auto* wetL = scratch.getReadPointer (0);
    const auto* wetR = scratch.getReadPointer (1);
    for (int i = 0; i < numSamples; ++i)
    {
        if (band == 4 || band == 5)
        {
            // Mid or side stays mono: the slot's two channels averaged.
            const auto part = 0.5f * (wetL[i] + wetR[i]);
            left[i] += part;
            right[i] += band == 4 ? part : -part;
        }
        else
        {
            left[i] += wetL[i];
            right[i] += wetR[i];
        }
    }
}

EqSettings IlanaSynthAudioProcessor::getEqSettings() const
{
    EqSettings settings;
    settings.lowFreq = getParam ("fx_eq_low_freq");
    settings.lowGain = getParam ("fx_eq_low_gain");
    settings.midFreq = getParam ("fx_eq_mid_freq");
    settings.midGain = getParam ("fx_eq_mid_gain");
    settings.midQ = getParam ("fx_eq_mid_q");
    settings.highFreq = getParam ("fx_eq_high_freq");
    settings.highGain = getParam ("fx_eq_high_gain");
    return settings;
}

void IlanaSynthAudioProcessor::assignFxSlot (int slot, int type)
{
    const auto set = [this] (const juce::String& id, float value)
    {
        if (auto* parameter = apvts.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    };

    set ("fx_slot" + juce::String (slot), (float) type);

    // Freeze and Stutter are momentary performance triggers, so they are left
    // off; the classic modules below otherwise stay silent until enabled.
    const char* enableId = nullptr;

    switch (type)
    {
        case 2:  enableId = "fx_drive_on"; break;
        case 3:  enableId = "fx_crush_on"; break;
        case 5:  enableId = "fx_comb_on"; break;
        case 6:  enableId = "fx_phaser_on"; break;
        case 7:  enableId = "fx_chorus_on"; break;
        case 9:  enableId = "fx_delay_on"; break;
        case 11: enableId = "fx_smear_on"; break;
        case 13: enableId = "fx_reverb_on"; break;
        default: break;
    }

    if (enableId != nullptr)
        set (enableId, 1.0f);

    // Airwindows: its algorithm is made here, off the audio thread.
    if (type == 30)
        preloadAirwindows ((int) getParam ("fx_aw_algo"));
    if (const auto category = airwindows::categoryForFxType (type); category >= 0)
        preloadAirwindowsCategory (category, (int) getParam (makeAwCategoryRefs()[(size_t) category][0]));
}

void IlanaSynthAudioProcessor::randomizeFxChain()
{
    juce::Random random;
    constexpr int typeCount = numFxTypes;

    const auto set = [this] (const juce::String& id, float value)
    {
        if (auto* parameter = apvts.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    };

    // Each effect at most once: the rack keeps one set of settings per type,
    // so a second copy would only mirror the first (V7-42).
    std::vector<bool> used ((size_t) typeCount + 1, false);
    for (int slot = 1; slot <= numFxSlots; ++slot)
    {
        auto type = random.nextFloat() < 0.15f ? 0 : 1 + random.nextInt (typeCount);
        while (type > 0 && used[(size_t) type])
            type = 1 + random.nextInt (typeCount);
        if (type > 0)
            used[(size_t) type] = true;
        assignFxSlot (slot, type);
        set ("fx_slot" + juce::String (slot) + "_bypass", 0.0f);
        set ("fx_slot" + juce::String (slot) + "_mix", 0.6f + random.nextFloat() * 0.4f);
    }

    set ("fx_drive_on", 1.0f);
    set ("fx_drive_amount", 2.0f + random.nextFloat() * 6.0f);
    set ("fx_delay_on", 1.0f);
    set ("fx_delay_sync", 1.0f);
    set ("fx_delay_div", (float) (2 + random.nextInt (4)));
    set ("fx_delay_feedback", 0.2f + random.nextFloat() * 0.4f);
    set ("fx_reverb_on", 1.0f);
    set ("fx_reverb_type", (float) random.nextInt (6));
    set ("fx_reverb_mix", 0.15f + random.nextFloat() * 0.3f);
}

bool IlanaSynthAudioProcessor::saveFxChainToFile (const juce::File& file)
{
    return makeFxChainXml()->writeTo (file);
}

std::unique_ptr<juce::XmlElement> IlanaSynthAudioProcessor::makeFxChainXml()
{
    auto root = std::make_unique<juce::XmlElement> ("ilanafxchain");
    auto& xml = *root;
    const auto tree = apvts.copyState();

    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto id = tree.getChild (i).getProperty ("id").toString();

        if (! id.startsWith ("fx_"))
            continue;

        if (const auto* value = apvts.getRawParameterValue (id))
        {
            auto* element = xml.createNewChildElement ("p");
            element->setAttribute ("id", id);
            element->setAttribute ("v", (double) value->load());
        }
    }

    if (const auto fx = getFxPatch(); ! fx.isDefault())
        xml.addChildElement (FxPatchData::toValueTree (fx).createXml().release());

    return root;
}


bool IlanaSynthAudioProcessor::loadFxChainFromFile (const juce::File& file)
{
    std::unique_ptr<juce::XmlElement> xml (SafeXml::parse (file));

    return xml != nullptr && applyFxChainXml (*xml);
}

bool IlanaSynthAudioProcessor::applyFxChainXml (const juce::XmlElement& chain)
{
    const auto* xml = &chain;

    if (! xml->hasTagName ("ilanafxchain"))
        return false;

    // A chain file saved before the rack had a routing switch is series.
    if (xml->getChildByAttribute ("id", "fx_routing") == nullptr)
        if (auto* routing = apvts.getParameter ("fx_routing"))
            routing->setValueNotifyingHost (routing->getDefaultValue());

    for (auto* element = xml->getFirstChildElement(); element != nullptr; element = element->getNextElement())
    {
        const auto id = element->getStringAttribute ("id");

        if (id.isEmpty())
            continue;

        // jlimit lets NaN through: a "nan" in a chain file stayed in the knob.
        const auto value = (float) element->getDoubleAttribute ("v");
        if (auto* parameter = apvts.getParameter (id); parameter != nullptr && std::isfinite (value))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }

    // Its instances and patcher graph (none in a chain saved before step 17).
    const auto* fx = xml->getChildByName (FxPatchData::patchTag.toString());
    setFxPatch (fx != nullptr ? FxPatchData::fromValueTree (juce::ValueTree::fromXml (*fx)) : FxPatchData::Patch {});
    return true;
}

juce::String IlanaSynthAudioProcessor::captureFxChain()
{
    juce::String state;
    const auto tree = apvts.copyState();

    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto id = tree.getChild (i).getProperty ("id").toString();

        if (! id.startsWith ("fx_"))
            continue;

        if (const auto* value = apvts.getRawParameterValue (id))
            state += id + "=" + juce::String (value->load(), 6) + ";";
    }

    // The instances and the patcher graph ride along (step 17).
    if (const auto fx = getFxPatch(); ! fx.isDefault())
    {
        const auto text = FxPatchData::toValueTree (fx).toXmlString (juce::XmlElement::TextFormat().singleLine());
        state += "fxpatch=" + juce::Base64::toBase64 (text) + ";";
    }

    return state;
}

void IlanaSynthAudioProcessor::applyFxChain (const juce::String& state)
{
    const auto tokens = juce::StringArray::fromTokens (state, ";", "");

    // A chain stored before the rack had a routing switch was series.
    if (! state.contains ("fx_routing="))
        if (auto* routing = apvts.getParameter ("fx_routing"))
            routing->setValueNotifyingHost (routing->getDefaultValue());

    FxPatchData::Patch fx;
    for (const auto& token : tokens)
    {
        const auto id = token.upToFirstOccurrenceOf ("=", false, false);
        const auto text = token.fromFirstOccurrenceOf ("=", false, false);

        if (id.isEmpty())
            continue;

        if (id == "fxpatch")
        {
            juce::MemoryOutputStream decoded;
            if (juce::Base64::convertFromBase64 (decoded, text))
                if (const auto xml = SafeXml::parse (decoded.toString()))
                    fx = FxPatchData::fromValueTree (juce::ValueTree::fromXml (*xml));
            continue;
        }

        if (auto* parameter = apvts.getParameter (id); parameter != nullptr && std::isfinite (text.getFloatValue()))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (text.getFloatValue()));
    }
    // After the slots are set (a chain from before step 17: no instances).
    setFxPatch (fx);
}

void IlanaSynthAudioProcessor::switchFxChain()
{
    if (showingChainA)
    {
        chainA = captureFxChain();

        if (chainBValid)
            applyFxChain (chainB);
        else
        {
            chainB = chainA;
            chainBValid = true;
        }

        showingChainA = false;
    }
    else
    {
        chainB = captureFxChain();
        chainBValid = true;
        applyFxChain (chainA);
        showingChainA = true;
    }
}

void IlanaSynthAudioProcessor::copyFxChainToOtherBank()
{
    if (showingChainA)
    {
        chainA = captureFxChain();
        chainB = chainA;
        chainBValid = true;
    }
    else
    {
        chainB = captureFxChain();
        chainA = chainB;
    }
}

// Roadmap step A: the rack as a graph. Each slot with an effect is a node
// (ref = its slot number), wired as SERIES or PARALLEL wires it today.
PatchGraph::Graph IlanaSynthAudioProcessor::getFxRackGraph (bool ignoreBypass)
{
    std::vector<PatchGraph::RackSlot> slots;
    for (int index = 0; index < numFxSlots; ++index)
    {
        const auto& ids = fxSlotIds[(size_t) index];
        PatchGraph::RackSlot slot;
        slot.type = (int) getParam (ids.type);
        slot.bypassed = ! ignoreBypass && getParam (ids.bypass) > 0.5f;
        slot.solo = getParam (ids.solo) > 0.5f;
        if (auto* parameter = apvts.getParameter ("fx_slot" + juce::String (index + 1)))
            slot.label = parameter->getCurrentValueAsText().toUpperCase().toStdString();
        slots.push_back (std::move (slot));
    }
    return PatchGraph::rackGraph (slots, getParam (fxRoutingRef) > 0.5f);
}

// The rack through a compiled graph: every node runs its slot exactly as the
// fixed loop does (MIX, band, solo, meters, CPU share), so a graph from
// getFxRackGraph renders what processEffects renders.
void IlanaSynthAudioProcessor::processEffectsGraph (juce::AudioBuffer<float>& buffer, PatchGraph::Runner& runner)
{
    for (int index = 0; index < numFxSlots; ++index)
        if (! isFxSlotActive (index))
            clearFxSlotMeters (index);

    runner.process (buffer, [this] (const PatchGraph::CompiledNode& node, PatchGraph::NodeBuffers& io, int)
    {
        if (node.ref >= 1 && node.ref <= numFxSlots && io.numOutputs > 0)
            runFxSlot (node.ref, *io.out[0]);
    });

    sanitiseBuffer (buffer);
}

//==============================================================================
// Roadmap step 17: the effects' memory in engines (FxEngine.h).


IlanaSynthAudioProcessor::FxEngine& IlanaSynthAudioProcessor::engineForSlot (int slotIndex) const
{
    if (juce::isPositiveAndBelow (slotIndex, numFxSlots))
        if (auto* own = slotEngines[(size_t) slotIndex].load (std::memory_order_acquire))
            return *own;
    return *fxMain;
}

void IlanaSynthAudioProcessor::resetFxEngineRamps() noexcept
{
    fxMain->resetRamps();
    for (auto& engine : slotEngines)
        if (auto* own = engine.load (std::memory_order_acquire))
            own->resetRamps();
}

void IlanaSynthAudioProcessor::prepareFxEngines (double sampleRate, int samplesPerBlock)
{
    resetFxLfos();
    fxMain->prepare (sampleRate, samplesPerBlock, expectedBlockSize);
    for (auto& engine : slotEngines)
        if (auto* own = engine.load (std::memory_order_acquire))
            own->prepare (sampleRate, samplesPerBlock, expectedBlockSize);
    fxEngineBlockSize = samplesPerBlock;
}

void IlanaSynthAudioProcessor::resetFxEngines()
{
    resetFxLfos();
    fxPatchRunner->reset(); // the patcher's loops start empty
    fxMain->reset();
    for (auto& engine : slotEngines)
        if (auto* own = engine.load (std::memory_order_acquire))
            own->reset();
}

// The card displays read the engine the card stands for: the slot its
// controls are showing (displayEngineFor), else the shared one.
float IlanaSynthAudioProcessor::getCompGainReduction (int slot) const { return displayEngine (4, slot).compGainReduction.load(); }
float IlanaSynthAudioProcessor::getLimiterGainReduction (int slot) const { return displayEngine (21, slot).limiterGainReduction.load(); }
float IlanaSynthAudioProcessor::getOttBandGain (int band, int slot) const { return displayEngine (20, slot).ottBandGain[(size_t) juce::jlimit (0, 2, band)].load(); }
void IlanaSynthAudioProcessor::getFreezeBands (std::array<float, SpectralFreeze::numBands>& out, int slot) const { displayEngine (12, slot).freeze.getBands (out); }
int IlanaSynthAudioProcessor::getGateDisplayStep() const { return displayEngine (16).gateDisplayStep.load(); }

float IlanaSynthAudioProcessor::getVocoderBandLevel (int band, int slot) const
{
    const auto& engine = displayEngine (31, slot);
    return juce::isPositiveAndBelow (band, (int) engine.vocoderBandDisplay.size()) ? engine.vocoderBandDisplay[(size_t) band].load() : 0.0f;
}

