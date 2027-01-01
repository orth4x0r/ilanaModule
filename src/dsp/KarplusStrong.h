#pragma once

#if defined(_M_X64) || defined(__x86_64__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__)
 #include <xmmintrin.h>
#endif

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <vector>

#include "DamperTaper.h"
#include "ElectricPiano.h"
#include "ModalBowed.h"
#include "ModalEngine.h"
#include "ModalPiano.h"
#include "PianoString.h"
#include "FeedbackGuitar.h"
#include "PianoTuning.h"
#include "RatePole.h"

#if defined (_MSC_VER)
 #define ILANA_NOINLINE __declspec (noinline)
 #define ILANA_KS_INLINE __forceinline
#else
 #define ILANA_NOINLINE __attribute__ ((noinline))
 #define ILANA_KS_INLINE inline __attribute__ ((always_inline))
#endif

class KarplusStrong
{
public:
    enum class Excite
    {
        Burst = 0,
        Noise,
        Saw,
        Pulse,
        Bow,
        Hammer,  // M4: a felt hammer strikes, harder with velocity
        External, // M4: driven by the other oscillators (the FM matrix inputs)
        Tine,     // M7.3: a Rhodes-style tine and tone bar (ElectricPiano)
        Reed,     // M7.3: a Wurlitzer-style reed
        Piano,    // M8.2: a nonlinear felt hammer on a split waveguide (PianoString)
        Feedback, // M8.5: a pluck, then an amp and speaker in the loop (FeedbackLoop)
        ModalPiano, // a grand rebuilt from its measured partials (ModalPiano)
        ModalGuitar, // a nylon-string guitar rebuilt the same way (ModalPiano, the guitar's table)
        ModalBowed,  // a bowed string's modes in a violin-family body (ModalBowed)
        ModalEngine, // K1: exciter, string, body and room from menus of parts (ModalEngine)
        ModalSteel,  // 3b: a steel-string dreadnought rebuilt the same way (ModalPiano, the steel guitar's table)
        ModalUpright // 3b: an upright piano rebuilt the same way (ModalPiano, the upright's table, a modelled strike)
    };

    static constexpr int numExcites = 17;
    bool isElectric() const { return excite == Excite::Tine || excite == Excite::Reed; }
    bool isPiano() const { return excite == Excite::Piano; }
    bool isModal() const { return excite == Excite::ModalPiano || excite == Excite::ModalGuitar || excite == Excite::ModalSteel
                                  || excite == Excite::ModalUpright; }
    bool isBowedModal() const { return excite == Excite::ModalBowed; }
    bool isModalEngine() const { return excite == Excite::ModalEngine; }
    // (Modal Bowed, chords) The share of its noise a bowed voice plays and
    // how much it counts toward the chord's (ModalBowed::setNoiseShare).
    void setBowedNoiseShare (float share) noexcept { bowedModal.setNoiseShare (share); }
    float bowedNoiseWeight() const noexcept { return isBowedModal() ? bowedModal.noiseWeight() : 0.0f; }
    // Stereo exciters (the Modal Piano): (left - right) / 2 of the sample
    // process() last returned, which is their middle. 0 for the rest.
    float side() const { return isModal() ? modal.side() : 0.0f; }

    KarplusStrong()
        : random (nextSeed())
    {
    }

    explicit KarplusStrong (int seed)
        : random (seed)
    {
    }

    // A stereo twin (Voice::stringTwin) draws the same noise as the string it
    // pairs with, so the two only differ where their knobs do.
    void matchNoise (const KarplusStrong& other) { random.setSeed (other.random.getSeed()); }

    static int bufferSizeFor (double rate) { return juce::nextPowerOfTwo ((int) (rate / 15.0) + 1); }
    // The piano model's lines hold about 2.4 periods, so A0 (27.5 Hz) needs
    // rate / 11.5: the plain buffer at 44.1 kHz, a buffer of its own at 48 kHz
    // and up (bufferSizeFor's 4096 clamped A0 39 cents sharp there).
    static int pianoBufferSizeFor (double rate) { return juce::nextPowerOfTwo ((int) (rate / 11.0) + 1); }

    // A scratch shared with the other strings of one voice (at least
    // bufferSizeFor long, never used by two strings at once); without one
    // the string keeps its own, which grows on its first plucks.
    void setSharedScratch (std::vector<float>* scratch) noexcept { sharedScratch = scratch; }

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        loopSetupDirty = true;
        glideCoefficient = KnobGlide<float>::coefficientFor (glideSeconds, sampleRate);

        const auto size = bufferSizeFor (sampleRate);
        buffer.assign ((size_t) size, 0.0f);
        bufferB.assign ((size_t) size, 0.0f);
        electric.prepare (sampleRate);
        if (const auto pianoSize = pianoBufferSizeFor (sampleRate); pianoSize > size)
        {
            pianoBuffer.assign ((size_t) pianoSize, 0.0f);
            piano.prepare (sampleRate, pianoBuffer.data(), (int) pianoBuffer.size());
        }
        else
        {
            pianoBuffer = {};
            piano.prepare (sampleRate, buffer.data(), (int) buffer.size());
        }
        modal.prepare (sampleRate);
        bowedModal.prepare (sampleRate);
        modalEngine.prepare (sampleRate);
        feedbackLoop.prepare (sampleRate);
        reset();
    }

    void reset()
    {
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        std::fill (bufferB.begin(), bufferB.end(), 0.0f);
        writePosition = writePositionB = 0;
        lastStrikeFrequency = 0.0;
        lowpassState = lowpassStateB = 0.0f;
        phase = 0.0;
        for (auto& stage : dispersionPairState) stage[0] = stage[1] = 0.0f;
        for (auto& stage : dispersionPairIn) stage[0] = stage[1] = 0.0f;
        slapRemaining = 0;
        hammerElapsed = hammerTotal = 0;
        resetHorizontal();
        pushLow = outputDcIn = outputDcOut = 0.0f;
        thiranInput = thiranOutput = 0.0f;
        bridgeInput = 0.0f;
        snapGlides = true;
        electric.reset();
        piano.reset();
        modal.reset();
        bowedModal.reset();
        modalEngine.reset();
        feedbackLoop.reset();
    }

    void setFrequency (double hz)
    {
        electric.setFrequency (hz);
        frequency = juce::jlimit (15.0, sampleRate * 0.45, hz);
        loopSetupDirty = true;
        const auto midiNote = juce::roundToInt (69.0 + 12.0 * std::log2 (juce::jmax (1.0, hz) / 440.0));
        piano.setNote (hz, midiNote);
        modal.setNote (hz, midiNote);
        bowedModal.setNote (hz);
        modalEngine.setNote (hz);
        updateHammerFeedback();
        updatePianoDispersion();
    }

    void setParams (Excite newExcite, float newSustainLevel, float newDamping, float newDecay)
    {
        excite = newExcite;
        loopSetupDirty = true;
        updatePairShape();
        if (isElectric())
            electric.setModel (excite == Excite::Tine ? ElectricPiano::Model::Tine : ElectricPiano::Model::Reed);
        updateDispersionDelay();
        sustainLevel = juce::jlimit (0.0f, 1.0f, newSustainLevel);
        damping = juce::jlimit (0.0f, 1.0f, newDamping);
        decay = juce::jlimit (0.0f, 1.0f, newDecay);

        // The loop low-pass runs once a sample: kept at its 48 kHz sound in
        // seconds, or a string rings brighter and longer at 96 kHz or with
        // OVERSAMPLE (the hammer designs its own below, for the real rate).
        lowpassCoefficient = onePoleFrom48k (1.0f - damping * 0.96f, sampleRate);
        loopSetupDirty = true;
        feedback = 0.90f + decay * 0.0995f;
        updateHammerFeedback();
        updatePianoDispersion();
        updatePiano();
    }

    // M8.5: the Feedback exciter's amp: FEEDBACK is the string's SUSTAIN.
    void setFeedbackParams (float gain, float distance)
    {
        feedbackLoop.setParams (excite == Excite::Feedback ? sustainLevel : 0.0f, gain, distance);
    }

    // M8.2: Eco quality lightens the Piano exciter (fewer allpasses, one
    // polarisation, no longitudinal modes).
    void setEco (bool newEco)
    {
        eco = newEco;
        updatePiano();
    }

    void setPhysicalParams (float newStiffness, float newPickup, float newExcitationPosition,
                            float newPickHardness, float newPickPosition, bool newSlap)
    {
        stiffness = juce::jlimit (0.0f, 1.0f, newStiffness);
        loopSetupDirty = true;
        // The three positions are fractions of the string: past the middle a
        // position only mirrors the first half, so the knob's whole travel
        // covers bridge (0) to middle (1) and the fraction is half of it.
        pickupPosition = 0.5f * juce::jlimit (0.0f, 1.0f, newPickup);
        // PICK POS and POSITION were two combs on the same burst, one sound
        // to the ear: the card shows POSITION only, and a patch that set the
        // other keeps its larger value there.
        excitationPosition = 0.5f * juce::jlimit (0.0f, 1.0f, juce::jmax (newExcitationPosition, newPickPosition));
        pickHardness = juce::jlimit (0.0f, 1.0f, newPickHardness);
        pickPosition = 0.0f;
        slap = newSlap;
        // Per sample, so the stretch in Hz shrinks at higher rates. Kept so on
        // purpose: holding it at 48 kHz's stretch pulls the heard pitch of a
        // stiff string (Nylon String) 8 cents sharp at 96 kHz, though the
        // fundamental itself stays in tune.
        dispersionCoefficient = -0.95f * stiffness;
        loopSetupDirty = true;
        updateDispersionDelay();
        updatePianoDispersion();
        updatePiano();
    }

    void setBowAndBuzz (float pressure, float speed, float bridgeBuzz, float fretRattle)
    {
        bowPressure = juce::jlimit (0.0f, 1.0f, pressure);
        bowSpeed = juce::jlimit (0.0f, 1.0f, speed);
        buzz = juce::jlimit (0.0f, 1.0f, bridgeBuzz);
        rattle = juce::jlimit (0.0f, 1.0f, fretRattle);
        updatePairShape();
        if (isBowedModal() || isModalEngine())
            updatePiano();
    }

    // The modal exciters' SIZE and SCALE, as factors (1: as recorded).
    void setModalShape (float size, float scale)
    {
        modal.setShape (size, scale);
        bowedModal.setShape (size, scale);
        modalEngine.setShape (size, scale);
    }
    void setModalEdits (const ModalPianoKit::Knobs& knobs) { modal.setEdits (knobs); } // K3b: the Modal Piano's and Guitar's kit edits

    // The Modal Engine's parts by their choice indices (oscN_me_exciter, _me_string, _me_body), K2's second exciter
    // and body and the two morphs (_me_exciter_b, _me_exc_morph, _me_body_b, _me_morph), and K3's edited parts
    // (ModalParts.h) in place of the menus' where given (custom: exciter A, string, body A, body B, exciter B).
    void setModalEngineParts (int exciterIndex, int stringIndex, int bodyIndex, int exciterBIndex, float exciterMorph,
                              int bodyBIndex, float bodyMorph, const std::array<const ModalPart*, 5>& custom)
    {
        const auto pick = [&custom] (int slot, const ModalPart& builtIn) -> const ModalPart& { return custom[(size_t) slot] != nullptr ? *custom[(size_t) slot] : builtIn; };
        modalEngine.setParts (pick (0, ModalEngineParts::exciter (exciterIndex)), pick (1, ModalEngineParts::string (stringIndex)),
                              pick (2, ModalEngineParts::body (bodyIndex)));
        modalEngine.setMorph (pick (4, ModalEngineParts::exciter (exciterBIndex)), exciterMorph, pick (3, ModalEngineParts::body (bodyBIndex)), bodyMorph);
    }

    // The second vibration direction of a plucked string (0 = off, the plain
    // single loop): a real string also moves sideways, a hair out of tune,
    // and the two beat against each other as the note decays.
    // How much of the raw pluck snap the pickup hears at each note start
    // (1 = all of it, the plain string; 0 = none, a clean pluck).
    void setClick (float amount)
    {
        click = juce::jlimit (0.0f, 1.0f, amount);
    }

    void setSplit (float amount)
    {
        split = juce::jlimit (0.0f, 1.0f, amount);
        updatePairShape();
    }

    // M4 keys: hammer hardness (felt, 0..1) and how strongly the damper stops
    // the string once the note is released (0 = rings on as before).
    void setKeysParams (float newHammerHardness, float newDamper)
    {
        hammerHardness = juce::jlimit (0.0f, 1.0f, newHammerHardness);
        damper = juce::jlimit (0.0f, 1.0f, newDamper);
        updatePiano();
    }

    // M7.3: the tine or reed's knobs (DECAY, DAMP, pickup distance and
    // position, hammer hardness, damper).
    void setElectricParams (float distance, float position)
    {
        electric.setParams (decay, damping, distance, position, hammerHardness, damper);
    }

    // M7.5: live audio driving the string (or tine / reed) on the next
    // sample, whatever the exciter.
    void addLiveInput (float value)
    {
        // Scaled so a string driven at its pitch comes out near the input's
        // level (the loop resonates, so a little goes a long way).
        if (isElectric())
            electric.addForce (value * 0.02f);
        else if (isPiano())
            piano.addBridgeInput (value * 0.1f);
        else if (isModal() || isBowedModal() || isModalEngine())
            return;
        else
            bridgeInput += value * 0.1f;
    }

    // Force arriving from the bridge (the other strings of the same note);
    // it is added on the next sample. It acts once per trip round the loop,
    // so scale it by pitch: the same loss per second in every register
    // (calibrated at C3; lower strings keep their long bass sustain),
    // rather than wiping out the treble.
    void addBridgeInput (float value)
    {
        if (isPiano())
            piano.addBridgeInput (value * (float) juce::jmin (1.0, 130.81 / frequency));
        else if (isModal() || isBowedModal() || isModalEngine())
            return;
        else
            bridgeInput += value * (float) juce::jmin (1.0, 130.81 / frequency);
    }

    void trigger (float velocity)
    {
        if (buffer.empty())
            return;

        const auto level = juce::jlimit (0.0f, 1.0f, velocity);
        // A new note starts on the knobs as they are; moves after this glide.
        snapGlides = true;

        if (const auto stagesNow = frequency < 100.0 ? 6 : (frequency < 150.0 ? 4 : 2); stagesNow != plainStages)
        {
            plainStages = stagesNow;
            updateDispersionDelay();
        }

        // A re-struck key keeps its tine or string moving, as the real one
        // does; another key is another tine or string, so a voice reused for
        // a new pitch does not carry the last note's motion into it (the
        // tine's modes would ring on at the new pitch, the piano's lines be
        // read at the new lengths).
        const auto sameKey = std::abs (frequency / juce::jmax (1.0, lastStrikeFrequency) - 1.0) < 0.002;
        lastStrikeFrequency = frequency;

        if (isElectric())
        {
            if (! sameKey)
                electric.reset();
            strikeVelocity = level;
            electric.trigger (level);
            return;
        }

        if (isPiano())
        {
            if (! sameKey)
                piano.reset();
            strikeVelocity = level;
            piano.trigger (level, random.nextFloat());
            return;
        }

        if (isModal())
        {
            strikeVelocity = level;
            modal.trigger (level, random.nextFloat());
            return;
        }

        if (isBowedModal())
        {
            strikeVelocity = level;
            bowedModal.trigger (level, random.nextFloat());
            return;
        }

        if (isModalEngine())
        {
            strikeVelocity = level;
            modalEngine.trigger (level, random.nextFloat());
            return;
        }

        // A bowed string starts still; the bow sets it moving (processBowed).
        if (excite == Excite::Bow)
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            bowNeckWrite = bowBridgeWrite = 0;
            bowDcInput = bowDcOutput = 0.0f;
            lowpassState = 0.0f;
            strikeVelocity = level;
            bowRamp = 0.0f;
            // A low string takes longer to speak: the bow's push builds over
            // 30 ms, up to three times that below A3.
            const auto rampSeconds = 0.03 * juce::jlimit (1.0, 3.0, 220.0 / frequency);
            bowRampCoefficient = (float) (1.0 - std::exp (-1.0 / (rampSeconds * sampleRate)));
            bridgeInput = 0.0f;
            return;
        }

        // A hammer puts no energy in the string up front: it pushes during a
        // short contact instead (see process). Harder hammers and faster keys
        // mean a shorter contact, so a brighter tone.
        if (excite == Excite::Hammer || excite == Excite::External)
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            writePosition = 0;
            lowpassState = 0.0f;
            phase = 0.0;
            for (auto& stage : dispersionPairState) stage[0] = 0.0f;
            for (auto& stage : dispersionPairIn) stage[0] = 0.0f;
            slapRemaining = slap ? slapSamples() : 0;
            slapLevel = level;
            slapPhase = 0.0;
            strikeVelocity = level;
            bridgeInput = 0.0f;

            if (excite == Excite::Hammer)
                startHammer (level);
            return;
        }

        for (auto& value : buffer)
            value = (random.nextFloat() * 2.0f - 1.0f) * level * (excite == Excite::Bow ? 0.02f : 1.0f);

        // Hardness 1 (the default) keeps the raw burst; lower values soften it.
        if (pickHardness < 1.0f || excitationPosition > 0.0f)
        {
            // The loop recirculates the last `period` samples of the buffer:
            // the pick and strike positions are combs round that circle (a
            // partner past its end would be noise the string never plays, and
            // the comb would only half work).
            const auto size = (int) buffer.size();
            const auto period = juce::jlimit (2, size - 1, (int) (sampleRate / frequency));
            const auto first = size - period;
            const auto exciteOffset = juce::jlimit (1, period - 1, (int) (period * excitationPosition));
            // A softer pick or finger lets fewer harmonics through: the
            // burst's low-pass cutoff runs from 2 x the note (0) to 128 x (1),
            // so HARDNESS means the same on every key.
            const auto cutoff = frequency * std::pow (2.0, 6.0 * (double) pickHardness + 1.0);
            const auto smoothing = pickHardness < 1.0f
                                       ? (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * cutoff / sampleRate))
                                       : 1.0f;

            const auto combDepth = juce::jmin (1.0f, 16.0f * excitationPosition);
            const auto combMakeup = 1.0f / std::sqrt (1.0f + combDepth * combDepth);
            std::vector<float>& raw = sharedScratch != nullptr && sharedScratch->capacity() >= buffer.size() ? *sharedScratch : combScratch;
            raw.assign (buffer.begin() + first, buffer.end());
            auto smooth = 0.0f;

            for (int i = 0; i < period; ++i)
            {
                auto value = raw[(size_t) i];

                // A pluck at a fraction x of the string leaves no energy in
                // the harmonics that have a node there: the full comb
                // (1 - z^-offset) does exactly that, and its depth fades in
                // over the knob's first eighth so the bottom has no jump.
                if (excitationPosition > 0.0f)
                    value = (value - combDepth * raw[(size_t) ((i + exciteOffset) % period)]) * combMakeup;

                smooth += (value - smooth) * smoothing;
                buffer[(size_t) (first + i)] = pickHardness < 1.0f ? smooth : value;
            }

            // The pickup hears the string `period * position` behind the loop's
            // read point, which at the start of a note is the buffer before the
            // shaped cycle: the raw burst there is the sharp slap a real
            // string never makes. Play the shaped cycle there instead; CLICK
            // brings the raw burst back (1, as before) for a harder snap.
            if (click < 1.0f)
                for (int i = first - 1; i >= 0; --i)
                {
                    const auto shapedCycle = buffer[(size_t) (i + period)];
                    buffer[(size_t) i] = shapedCycle + click * (buffer[(size_t) i] - shapedCycle);
                }
        }

        writePosition = writePositionB = 0;
        lowpassState = lowpassStateB = 0.0f;
        phase = 0.0;
        for (auto& stage : dispersionPairState) stage[0] = stage[1] = 0.0f;
        for (auto& stage : dispersionPairIn) stage[0] = stage[1] = 0.0f;
        slapRemaining = slap ? slapSamples() : 0;
        slapLevel = level;
            slapPhase = 0.0;
        strikeVelocity = level;

        // The pick leaves the string at an angle: part of the burst moves it
        // sideways (direction B), the rest up and down (A).
        if (split > 0.0f)
        {
            const auto b = splitShare();
            const auto a = 1.0f / std::sqrt (1.0f + b * b);
            for (size_t i = 0; i < buffer.size(); ++i)
            {
                bufferB[i] = buffer[i] * a * b;
                buffer[i] *= a;
            }
        }
    }

    // Kept out of line: inlined into the voice's per-sample loop, this large
    // function slowed the wavetable path beside it (~14 % more CPU).
    void setModalEngineStage (ModalEngine::Stage s) noexcept { modalEngine.setStage (s); }   // (ilanaModule's split; body/room read externalInput)
    ILANA_NOINLINE float process (float expression = 0.0f, bool noteHeld = true, float externalInput = 0.0f)
    {
        if (buffer.empty())
            return 0.0f;

        if (isElectric())
            return electric.process (noteHeld);

        if (isPiano())
            return piano.process (noteHeld);

        if (isModal())
            return modal.process (noteHeld);

        if (isBowedModal())
            return bowedModal.process (expression, noteHeld);

        if (isModalEngine())
            return modalEngine.process (expression, noteHeld, externalInput);

        if (excite == Excite::Bow)
            return processBowed (expression, noteHeld);

        if (excite == Excite::Hammer)
            return processHammered (noteHeld);

        const auto size = (int) buffer.size();
        // The loop's pitch, delays and allpass coefficient follow the
        // setters (at most once a sub-block): worked out again only then.
        if (loopSetupDirty)
            prepareLoop();
        if (snapGlides)
            snapToTargets();
        // A pitch moved by a bend, a glide or vibrato once a sub-block: the read
        // point glides there too (a step is a tick each time).
        // (Not the FEEDBACK exciter: which note its howl settles on hangs on the
        // first few periods, and its presets were levelled as they are.)
        if (excite == Excite::Feedback)
            glidedPeriod.snap (cachedPeriod);
        else if (glidedPeriod.moving (cachedPeriod))
            glidedPeriod.step (cachedPeriod, (double) glideCoefficient, 1.0e-6);
        const auto period = glidedPeriod.value;
        // (The KS hammer, two loops in two halves, plays in processHammered.)
        const auto loopSize = size;
        const auto useDispersion = loopUseDispersion;
        // Modulation moves the knobs once a block: the loop's delay and
        // allpass glide there (a step in either is a click every block).
        if ((glidedDelay.moving (loopDelay) || glidedCoefficient.moving (loopCoefficient)))
        {
            glidedDelay.step (loopDelay, (double) glideCoefficient, 1.0e-6);
            glidedCoefficient.step (loopCoefficient, glideCoefficient, 1.0e-7f);
        }
        const auto delay = glidedDelay.value;
        const auto coefficient = glidedCoefficient.value;

        auto readPosition = (double) writePosition - period
                            + delay;

        while (readPosition < 0.0)
            readPosition += (double) size;
        while (readPosition >= (double) size)
            readPosition -= (double) size;

        auto delayed = 0.0f;
        {
            const auto index = (int) readPosition;
            const auto nextIndex = index + 1 < size ? index + 1 : (index + 1) % size;
            const auto fraction = (float) (readPosition - (double) index);
            delayed = buffer[(size_t) index]
                    + (buffer[(size_t) nextIndex] - buffer[(size_t) index]) * fraction;
        }

        // The second direction (see setSplit) reads its own loop, a hair longer.
        const auto splitOn = split > 0.0f && ! bufferB.empty();
        auto delayedB = 0.0f;
        if (splitOn)
            delayedB = readSplit (period, delay, size);

        if (useDispersion)
        {
            if (splitOn)
            {
                // Both directions through the same stiffness allpasses, one lane each.
                disperseSplitPair (delayed, delayedB, coefficient);
            }
            else
            {
                for (int stage = 0; stage < dispersionStages(); ++stage)
                {
                    const auto next = coefficient * delayed + dispersionPairIn[stage][0]
                                      - coefficient * dispersionPairState[stage][0];
                    dispersionPairIn[stage][0] = delayed;
                    dispersionPairState[stage][0] = next;
                    delayed = next;
                }
            }
        }

        auto output = delayed;

        if (rattle > 0.0f)
            output += (random.nextFloat() * 2.0f - 1.0f) * rattle * strikeVelocity
                      * std::abs (delayed) * 8.0f;

        if (pickupGlide.moving (pickupPosition))
            pickupGlide.step (pickupPosition, glideCoefficient, 1.0e-6f);

        if (pickupGlide.value > 0.0f)
        {
            auto tap = (double) writePosition - period + delay - period * (double) pickupGlide.value;
            while (tap < 0.0)
                tap += (double) loopSize;
            while (tap >= (double) loopSize)
                tap -= (double) loopSize;
            const auto tapIndex = (int) tap;
            const auto tapNext = tapIndex + 1 < loopSize ? tapIndex + 1 : (tapIndex + 1) % loopSize;
            const auto tapFraction = (float) (tap - (double) tapIndex);
            // The full comb (a pickup over a node hears no harmonic that has
            // one there), its depth fading in over the knob's first eighth.
            const auto depth = juce::jmin (1.0f, 16.0f * pickupGlide.value);
            output = (output - depth * (buffer[(size_t) tapIndex]
                                        + (buffer[(size_t) tapNext] - buffer[(size_t) tapIndex]) * tapFraction))
                     / pickupNorm (depth);
        }

        if (splitOn)
        {
            output += splitOutputGain * delayedB;
            lowpassStateB += (delayedB - lowpassStateB) * lowpassCoefficient;
        }

        lowpassState += (delayed - lowpassState) * lowpassCoefficient;

        auto excitation = 0.0f;

        switch (excite)
        {
            case Excite::Noise:
                excitation = (random.nextFloat() * 2.0f - 1.0f) * sustainLevel;
                break;

            case Excite::Saw:
                excitation = (float) (2.0 * phase - 1.0) * sustainLevel;
                break;

            case Excite::Pulse:
                excitation = (phase < 0.5 ? 1.0f : -1.0f) * sustainLevel;
                break;


            case Excite::External:
                excitation = juce::jlimit (-2.0f, 2.0f, externalInput) * (0.02f + sustainLevel * 0.3f)
                             * (0.25f + 0.75f * strikeVelocity);
                break;

            case Excite::Feedback:
                // The amp hears the pickup and pushes the string back
                // through the air.
                excitation = feedbackLoop.process (output);
                break;

            case Excite::Burst:
            default:
                break;
        }

        excitation += bridgeInput;
        bridgeInput = 0.0f;

        phase += cachedPhaseStep;

        if (phase >= 1.0)
            phase -= 1.0;

        auto loopValue = lowpassState * feedback;

        // Dampers: once the key is up, felt lands on the string. The loss is
        // per trip round the loop, so low strings die away more slowly.
        if (damper > 0.0f && ! noteHeld)
            loopValue *= damperLoss.get (damper, cachedPeriod, sampleRate); // see DamperTaper.h

        // Bridge buzz (jawari): the string grazes the bridge on loud swings,
        // flattening the peaks on every pass. The curve only ever reduces
        // magnitude, so it adds bright harmonics that fade with the note but
        // can never feed energy into the loop.
        if (buzz > 0.0f)
        {
            const auto contact = 0.04f;
            loopValue -= buzz * 0.8f * (loopValue - contact * std::tanh (loopValue / contact));
        }

        if (splitOn)
        {
            // The sideways loop rings a little longer than the one the bridge
            // hears (it couples less), and gets its share of whatever excites.
            const auto shareB = splitShare();
            const auto shareA = 1.0f / std::sqrt (1.0f + shareB * shareB);
            auto loopValueB = lowpassStateB * (1.0f - (1.0f - feedback) * 0.6f);
            if (damper > 0.0f && ! noteHeld)
                loopValueB *= damperLoss.get (damper, cachedPeriod, sampleRate);
            bufferB[(size_t) writePositionB] = loopValueB + excitation * shareA * shareB;
            writePositionB = writePositionB + 1 < loopSize ? writePositionB + 1 : (writePositionB + 1) % loopSize;
            excitation *= shareA;
        }

        buffer[(size_t) writePosition] = loopValue + excitation;
        writePosition = writePosition + 1 < loopSize ? writePosition + 1 : (writePosition + 1) % loopSize;

        if (slapRemaining > 0)
        {
            const auto envelope = (float) slapRemaining / (float) juce::jmax (1, slapSamples());
            output += (random.nextFloat() * 2.0f - 1.0f) * envelope * envelope * envelope * slapLevel * 10.0f; // a slap you can hear over the string
            // ... and the knock under it: the body of the instrument answering the hit
            output += (float) std::sin (slapPhase) * envelope * envelope * slapLevel * 3.0f;
            slapPhase += juce::MathConstants<double>::twoPi * 110.0 / sampleRate;
            --slapRemaining;
        }

        if (stiffness == 0.0f && ! pickupGlide.moving (0.0f) && slapRemaining == 0
            && buzz == 0.0f && rattle == 0.0f && excite != Excite::External)
            return output;

        return std::isfinite (output) ? juce::jlimit (-8.0f, 8.0f, output) : 0.0f;
    }

    // A stereo twin (Voice::stringTwin): this string is the left side and
    // `right` the right one, both played in one call. They share the pitch,
    // the exciter and the loop's shape (a stereo route only moves the
    // knobs), so the per-sample setup is paid once and the two loops' sums
    // interleave; each side does exactly the arithmetic process() would, so
    // the result is the same as two process() calls bit for bit. What the
    // shared path doesn't cover (split, buzz, rattle, slap, the KS hammer,
    // the electric and feedback exciters) plays as two calls; the bow and
    // the Piano have their own paired paths below.
    ILANA_NOINLINE void processPair (KarplusStrong& right, float expression, bool noteHeld, float externalInput,
                                     float& outLeft, float& outRight)
    {
        auto& left = *this;
        if (left.pairShape && right.pairShape && left.excite == right.excite && (left.slapRemaining | right.slapRemaining) == 0
            && ! left.buffer.empty() && left.buffer.size() == right.buffer.size())
        {
            // process()'s setup, which it would do first thing anyway.
            if (left.loopSetupDirty)
                left.prepareLoop();
            if (right.loopSetupDirty)
                right.prepareLoop();
            if (left.snapGlides)
                left.snapToTargets();
            if (right.snapGlides)
                right.snapToTargets();
            if (left.cachedPeriod == right.cachedPeriod && left.writePosition == right.writePosition
                && left.loopUseDispersion == right.loopUseDispersion && left.plainStages == right.plainStages)
            {
                processPairedLoops (right, noteHeld, externalInput, outLeft, outRight);
                return;
            }
        }
        else if (left.isPiano() && right.isPiano() && ! left.buffer.empty() && ! right.buffer.empty()
                 && PianoString::processPair (left.piano, right.piano, noteHeld, outLeft, outRight))
        {
            return;
        }
        else if (left.excite == Excite::Bow && right.excite == Excite::Bow && ! left.buffer.empty() && ! right.buffer.empty())
        {
            // Two bowed strings: both reads first, then both finishes. Each
            // side keeps its own state, so the order changes nothing.
            const auto stepL = left.bowRead();
            const auto stepR = right.bowRead();
            outLeft = left.bowFinish (stepL, expression, noteHeld);
            outRight = right.bowFinish (stepR, expression, noteHeld);
            return;
        }
        else if (left.excite == Excite::Hammer && right.excite == Excite::Hammer && ! left.buffer.empty() && ! right.buffer.empty())
        {
            // Two KS hammer strings: both reads, the four polarisations'
            // stiffness chains in one 4-lane pass, then both finishes.
            auto stepL = left.hammerRead();
            auto stepR = right.hammerRead();
            if (left.loopUseDispersion && right.loopUseDispersion)
                disperseHammeredQuad (left, right, stepL, stepR);
            else
            {
                if (left.loopUseDispersion)
                    left.disperseHammeredPair (stepL.delayed, stepL.horizontal);
                if (right.loopUseDispersion)
                    right.disperseHammeredPair (stepR.delayed, stepR.horizontal);
            }
            outLeft = left.hammerFinish (stepL, noteHeld);
            outRight = right.hammerFinish (stepR, noteHeld);
            return;
        }
        outLeft = left.process (expression, noteHeld, externalInput);
        outRight = right.process (expression, noteHeld, externalInput);
    }

private:
    // processPair's shared path (with no slap sounding): a plucked or
    // driven string without split, buzz or rattle. Kept by the setters.
    bool pairShape = true;
    void updatePairShape() noexcept
    {
        pairShape = (excite == Excite::Burst || excite == Excite::Noise || excite == Excite::Saw || excite == Excite::Pulse
                     || excite == Excite::External)
                    && split <= 0.0f && buzz == 0.0f && rattle == 0.0f;
    }

    // process()'s plucked-string loop for two strings at once (see
    // processPair): the same steps in the same order on each side.
    void processPairedLoops (KarplusStrong& right, bool noteHeld, float externalInput, float& outLeft, float& outRight) noexcept
    {
        auto& left = *this;
        const auto size = (int) buffer.size();
        const auto period = cachedPeriod;
        const auto position = writePosition;

        const auto read = [&] (KarplusStrong& s)
        {
            if (s.glidedDelay.moving (s.loopDelay) || s.glidedCoefficient.moving (s.loopCoefficient))
            {
                s.glidedDelay.step (s.loopDelay, (double) s.glideCoefficient, 1.0e-6);
                s.glidedCoefficient.step (s.loopCoefficient, s.glideCoefficient, 1.0e-7f);
            }
            if (s.glidedPeriod.moving (s.cachedPeriod))
                s.glidedPeriod.step (s.cachedPeriod, (double) s.glideCoefficient, 1.0e-6);
            auto readPosition = (double) position - s.glidedPeriod.value + s.glidedDelay.value;
            while (readPosition < 0.0)
                readPosition += (double) size;
            while (readPosition >= (double) size)
                readPosition -= (double) size;
            const auto index = (int) readPosition;
            const auto nextIndex = index + 1 < size ? index + 1 : (index + 1) % size;
            const auto fraction = (float) (readPosition - (double) index);
            const auto* data = s.buffer.data();
            return data[index] + (data[nextIndex] - data[index]) * fraction;
        };
        auto delayedL = read (left);
        auto delayedR = read (right);

        // The stiffness allpasses: the two chains side by side.
        if (loopUseDispersion)
        {
            const auto cl = left.glidedCoefficient.value, cr = right.glidedCoefficient.value;
            const auto stages = dispersionStages();
            for (int stage = 0; stage < stages; ++stage)
            {
                auto& inL = left.dispersionPairIn[stage][0];
                auto& stateL = left.dispersionPairState[stage][0];
                auto& inR = right.dispersionPairIn[stage][0];
                auto& stateR = right.dispersionPairState[stage][0];
                const auto nextL = cl * delayedL + inL - cl * stateL;
                const auto nextR = cr * delayedR + inR - cr * stateR;
                inL = delayedL;
                stateL = nextL;
                inR = delayedR;
                stateR = nextR;
                delayedL = nextL;
                delayedR = nextR;
            }
        }

        const auto finish = [&] (KarplusStrong& s, float delayed)
        {
            auto* data = s.buffer.data();
            auto out = delayed;
            if (s.pickupGlide.moving (s.pickupPosition))
                s.pickupGlide.step (s.pickupPosition, s.glideCoefficient, 1.0e-6f);
            const auto pickup = s.pickupGlide.value;
            if (pickup > 0.0f)
            {
                auto tap = (double) position - s.glidedPeriod.value + s.glidedDelay.value - s.glidedPeriod.value * (double) pickup;
                while (tap < 0.0)
                    tap += (double) size;
                while (tap >= (double) size)
                    tap -= (double) size;
                const auto tapIndex = (int) tap;
                const auto tapNext = tapIndex + 1 < size ? tapIndex + 1 : (tapIndex + 1) % size;
                const auto tapFraction = (float) (tap - (double) tapIndex);
                const auto depth = juce::jmin (1.0f, 16.0f * pickup);
                out = (out - depth * (data[tapIndex] + (data[tapNext] - data[tapIndex]) * tapFraction))
                      / s.pickupNorm (depth);
            }

            const auto lowpass = s.lowpassState + (delayed - s.lowpassState) * s.lowpassCoefficient;
            s.lowpassState = lowpass;

            auto excitation = 0.0f;
            switch (s.excite)
            {
                case Excite::Noise:    excitation = (s.random.nextFloat() * 2.0f - 1.0f) * s.sustainLevel; break;
                case Excite::Saw:      excitation = (float) (2.0 * s.phase - 1.0) * s.sustainLevel; break;
                case Excite::Pulse:    excitation = (s.phase < 0.5 ? 1.0f : -1.0f) * s.sustainLevel; break;
                case Excite::External: excitation = juce::jlimit (-2.0f, 2.0f, externalInput) * (0.02f + s.sustainLevel * 0.3f)
                                                    * (0.25f + 0.75f * s.strikeVelocity); break;
                default: break;
            }
            excitation += s.bridgeInput;
            s.bridgeInput = 0.0f;

            auto phase = s.phase + s.cachedPhaseStep;
            if (phase >= 1.0)
                phase -= 1.0;
            s.phase = phase;

            auto loopValue = lowpass * s.feedback;
            if (s.damper > 0.0f && ! noteHeld)
                loopValue *= s.damperLoss.get (s.damper, period, s.sampleRate);

            const auto plain = s.stiffness == 0.0f && ! s.pickupGlide.moving (0.0f) && s.excite != Excite::External;
            data[position] = loopValue + excitation;
            s.writePosition = position + 1 < size ? position + 1 : (position + 1) % size;
            return plain ? out : (std::isfinite (out) ? juce::jlimit (-8.0f, 8.0f, out) : 0.0f);
        };
        outLeft = finish (left, delayedL);
        outRight = finish (right, delayedR);
    }

    // Piano strings are much stiffer than the lengths of wire the Physical
    // mode was built for: more allpass stages make the upper partials
    // audibly sharp, as in a real piano's bass.
    static constexpr int maxDispersionStages = 8;
    // The per-sample loop's setup (see process), with the caches below.
    void prepareLoop()
    {
        loopSetupDirty = false;
        // The divisions below are cached on their inputs: the pitch moves
        // at most once a sub-block, so they rarely need doing.
        if (frequency != cachedFrequency || sampleRate != cachedSampleRate)
        {
            cachedFrequency = frequency;
            cachedSampleRate = sampleRate;
            cachedPeriod = sampleRate / frequency;
            cachedPhaseStep = frequency / sampleRate;
        }
        const auto period = cachedPeriod;
        const auto hammered = excite == Excite::Hammer;
        const auto useDispersion = hammered ? pianoCoefficient != 0.0f : (stiffness > 0.0f && period > 3.5);
        const auto stages = (double) dispersionStages();
        // The allpasses delay the fundamental by their phase delay there, less
        // than at DC: taking the DC delay off instead leaves a stiff string
        // sharp (a hundred cents at full STIFF).
        const auto fullDelay = ! useDispersion ? 0.0
                               : hammered ? (double) dispersionDelay
                                          : stages * allpassPhaseDelay ((double) dispersionCoefficient,
                                                                        juce::MathConstants<double>::twoPi / juce::jmax (2.0, period));
        auto delay = useDispersion ? juce::jmin (fullDelay, period - 1.25) : 0.0;
        auto coefficient = dispersionCoefficient;
        if (delay < fullDelay)
        {
            if (delay != cachedShortDelay || stages != cachedShortStages)
            {
                cachedShortDelay = delay;
                cachedShortStages = stages;
                cachedShortCoefficient = (float) ((stages - delay) / (stages + delay));
            }
            coefficient = cachedShortCoefficient;
        }

        // Piano strings: the designed allpass, and the loop's exact delay at
        // the fundamental taken off so the note stays in tune.
        if (hammered)
        {
            delay = pianoLoopDelay;
            coefficient = pianoCoefficient;
        }
        // The damping low-pass in the loop delays the fundamental too (about
        // (1 - c) / c samples): take its phase delay off as well, or the
        // string sits flat by about 0.7 samples (11 cents at A4, 48 kHz).
        if (! hammered)
        {
            // Cached: the pitch and damping change at most once a sub-block.
            if (period != lowpassDelayPeriod || lowpassCoefficient != lowpassDelayCoefficient)
            {
                const auto omega = juce::MathConstants<double>::twoPi / juce::jmax (2.0, period);
                const auto pole = 1.0 - (double) lowpassCoefficient;
                lowpassDelay = std::atan2 (pole * std::sin (omega), 1.0 - pole * std::cos (omega)) / omega;
                lowpassDelayPeriod = period;
                lowpassDelayCoefficient = lowpassCoefficient;
            }
            delay = juce::jmin (delay + lowpassDelay, period - 1.25);
        }

        loopUseDispersion = useDispersion;
        loopDelay = delay;
        loopCoefficient = coefficient;
    }

    int slapSamples() const { return (int) (sampleRate * 0.025); }

    // The glides' starting points: a note starts on the knobs as they are.
    void snapToTargets()
    {
        snapGlides = false;
        glidedDelay.snap (loopDelay);
        glidedPeriod.snap (cachedPeriod);
        glidedCoefficient.snap (loopCoefficient);
        pickupGlide.snap (pickupPosition);
        bowPositionGlide.snap (juce::jlimit (0.06, 0.5, excitationPosition > 0.0f ? (double) excitationPosition : 0.127));
    }
    int dispersionStages() const { return excite == Excite::Hammer ? maxDispersionStages : plainStages; }
    void updateDispersionDelay()
    {
        dispersionDelay = (float) dispersionStages() * (1.0f - dispersionCoefficient) / (1.0f + dispersionCoefficient);
        loopSetupDirty = true;
    }

    // A stiff piano string's partials run sharp: partial n sits at
    // n f0 sqrt (1 + B n^2), and that stretch (largest in the bass, where the
    // loop is long) is much of what makes a piano sound like one. STIFF maps
    // to the inharmonicity B; the allpass coefficient is solved so that a
    // reference partial lands where B puts it, and the loop is shortened by
    // the exact allpass and damping delay at the fundamental.
    static double allpassPhaseDelay (double a, double w)
    {
        const auto e = std::polar (1.0, -w);
        return -std::arg ((a + e) / (1.0 + a * e)) / w;
    }

    static double lowpassPhaseDelay (double w, double a)
    {
        return -std::arg (a / (1.0 - (1.0 - a) * std::polar (1.0, -w))) / w;
    }

    double lowpassPhaseDelay (double w) const { return lowpassPhaseDelay (w, (double) lowpassCoefficient); }

    void updatePianoDispersion()
    {
        if (excite != Excite::Hammer)
            return;

        if (std::abs (frequency - pianoFrequency) < frequency * 0.002 && stiffness == pianoStiffness
            && lowpassCoefficient == pianoLowpass)
            return;

        pianoFrequency = frequency;
        pianoStiffness = stiffness;
        pianoLowpass = lowpassCoefficient;

        const auto period = sampleRate / frequency;
        const auto w0 = juce::MathConstants<double>::twoPi / period;
        const auto dampingDelay = lowpassPhaseDelay (w0);
        const auto horizontalDampingDelay = lowpassPhaseDelay (w0, (double) horizontalLowpass);
        pianoCoefficient = 0.0f;
        loopSetupDirty = true;
        pianoLoopDelay = juce::jmin (dampingDelay, period - 1.25);
        loopSetupDirty = true;
        horizontalLoopDelay = juce::jmin (horizontalDampingDelay, period - 1.25);

        const auto reference = juce::jmin (12, (int) (0.3 * sampleRate / frequency));
        if (stiffness <= 0.0f || reference < 2 || period < 8.0)
            return;

        // Up to half the knob this is the curve the grand piano was fitted
        // with; above it the exponent runs on to 4 (b = 0.1, a bell's partials)
        // so the top of the knob is audible on a piano string too.
        const auto above = juce::jmax (0.0, 2.0 * (double) stiffness - 1.0);
        const auto b = 1.0e-5 * std::pow (10.0, 3.0 * (double) stiffness + above * above);
        const auto n = (double) reference;
        const auto wTarget = n * w0 * std::sqrt (1.0 + b * n * n) / std::sqrt (1.0 + b);
        const auto needed = juce::MathConstants<double>::twoPi * n / wTarget - period; // negative
        const auto stages = (double) maxDispersionStages;
        const auto error = [&] (double a) { return stages * (allpassPhaseDelay (a, wTarget) - allpassPhaseDelay (a, w0)) - needed; };

        auto low = -0.95, high = 0.0;
        if (error (low) > 0.0)
            high = low; // as far as the filter goes
        else
            for (int iteration = 0; iteration < 30; ++iteration)
            {
                const auto middle = 0.5 * (low + high);
                (error (middle) > 0.0 ? high : low) = middle;
            }

        // The loop cannot be shorter than the filters' own delay.
        auto a = high;
        while (a < -0.01 && stages * allpassPhaseDelay (a, w0) + dampingDelay > period - 2.0)
            a *= 0.8;

        pianoCoefficient = (float) a;
        loopSetupDirty = true;
        pianoLoopDelay = stages * allpassPhaseDelay (a, w0) + dampingDelay;
        loopSetupDirty = true;
        horizontalLoopDelay = juce::jmin (period - 1.25, stages * allpassPhaseDelay (a, w0) + horizontalDampingDelay);
    }

    // Commuted piano synthesis (Smith and Van Duyne): rather than model the
    // hammer, string and soundboard together, the string is driven by what
    // the hammer and board would give it. That is the felt's push (shorter
    // and brighter for harder hammers and faster keys), plus the board's
    // knock: a short burst of wooden resonance, longer in the bass, brighter
    // for a harder strike. Both pass the strike point, which notches out the
    // partials with a node there.
    void startHammer (float level)
    {
        const auto& tuning = PianoTuning::get();
        const auto hardness = juce::jlimit (0.0f, 1.0f, hammerHardness * tuning.hardnessKnob
                                                         + level * tuning.hardnessVelocity - 0.1f);
        const auto period = sampleRate / frequency;
        // 0 in the treble .. 1 in the deep bass.
        const auto bassness = (float) juce::jlimit (0.0, 1.0, std::log2 (523.25 / frequency) / 4.0);

        // Contact time: shorter for harder, faster strikes and for the small
        // treble hammers. Up high the felt stays on for most of a cycle,
        // which leaves an almost pure fundamental, as in a real C7 (its 2nd
        // partial is ~40 dB down).
        const auto registerScale = juce::jlimit (0.2, 1.8, std::pow (220.0 / frequency, (double) tuning.contactRegister));
        const auto contactMs = ((double) tuning.contactBase + (double) tuning.contactSlope * (1.0 - (double) hardness)) * registerScale;
        hammerLength = juce::jmax (4, (int) (sampleRate * contactMs * 0.001));
        if (frequency > (double) tuning.trebleFrequency)
            hammerLength = juce::jmax (hammerLength, (int) (period * (double) tuning.trebleContact));
        // Felt stiffens as it compresses: a harder strike gives a sharper
        // force peak, so more upper partials; less so in the treble.
        const auto treble = (float) juce::jlimit (0.0, 1.0, (frequency - 500.0) / 1500.0);
        // In the treble the push becomes a raised cosine a cycle long: its
        // spectrum has a null at the 2nd partial and very low sidelobes.
        hammerShape = (1.0f + tuning.shapeHardness * hardness) * (1.0f - treble) + 2.0f * treble;
        // Same strike energy in every register: a short treble contact pushes harder.
        hammerLevel = std::pow (level, tuning.velocityCurve) * 8.0f * std::sqrt (20.0f / (float) (hammerLength + 20));
        // No hammer hits a note's strings exactly evenly; the difference is
        // what feeds the aftersound of coupled strings.
        hammerLevel *= 0.85f + 0.3f * random.nextFloat();

        // Strike point along the string; 1/8 by default like a grand.
        const auto offset = period * (excitationPosition > 0.0f ? (double) excitationPosition : (double) tuning.strikePosition);
        hammerOffset = juce::jlimit (1.0, (double) hammerHistorySize - 1.0, offset);
        hammerReflection = tuning.strikeReflection;

        // The board's knock: filtered noise with a fast decay.
        const auto knockSeconds = 0.012 + 0.045 * (double) bassness;
        knockLength = (int) (sampleRate * knockSeconds * 4.0);
        knockDecay = (float) std::exp (-1.0 / (sampleRate * knockSeconds));
        const auto knockCutoff = 700.0 + 5500.0 * (double) (hardness * hardness);
        knockCoefficient = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * knockCutoff / sampleRate));
        // Filtering lowers the noise's level; put it back, then keep it a
        // quiet wooden tick under the note.
        const auto filteredLevel = std::sqrt (knockCoefficient / (2.0f - knockCoefficient)) * 0.8f;
        knockLevel = hammerLevel * tuning.knock / juce::jmax (0.05f, filteredLevel);
        knockEnvelope = 1.0f;
        knockLow1 = knockLow2 = 0.0f;

        // Heard directly too: the thump of felt and wood, strongest in the bass.
        thumpLength = (int) (sampleRate * 0.03);
        thumpDecay = (float) std::exp (-1.0 / (sampleRate * 0.007));
        thumpCoefficient = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * (160.0 + 240.0 * (double) hardness) / sampleRate));
        thumpLevel = tuning.thump * std::pow (level, 1.5f) * (0.25f + 0.6f * bassness);
        thumpEnvelope = 1.0f;
        thumpLow1 = thumpLow2 = 0.0f;

        std::fill (hammerHistory.begin(), hammerHistory.end(), 0.0f);
        hammerHistoryWrite = 0;
        hammerElapsed = 0;
        // The push is high-passed (zero net area) so it never leaves an offset
        // in the string; its negative tail needs a few more milliseconds.
        pushLow = 0.0f;
        pushCoefficient = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * juce::jmin (20.0, frequency * 0.25) / sampleRate));
        hammerRaisedCosine = treble > 0.5f;
        hammerTotal = juce::jmax (hammerLength * 4, knockLength) + (int) std::ceil (hammerOffset) + 2
                      + (int) (5.0 / (juce::MathConstants<double>::twoPi * juce::jmin (20.0, frequency * 0.25)) * sampleRate);
        outputDcIn = outputDcOut = 0.0f;
        thiranInput = thiranOutput = 0.0f;
        resetHorizontal();
    }

    float hammerExcitation()
    {
        const auto elapsed = hammerElapsed++;
        auto raw = hammerForce ((double) elapsed);
        pushLow += (raw - pushLow) * pushCoefficient;
        raw -= pushLow;

        hammerHistory[(size_t) hammerHistoryWrite] = raw;
        const auto readIndex = (hammerHistoryWrite - (int) hammerOffset + hammerHistorySize) % hammerHistorySize;
        hammerHistoryWrite = (hammerHistoryWrite + 1) % hammerHistorySize;
        return raw - hammerReflection * hammerHistory[(size_t) readIndex];
    }

    // Heard directly, never fed round the string: noise circulating in the
    // loop is exactly what makes a digital plucked string.
    float hammerThump()
    {
        auto value = 0.0f;

        if (hammerElapsed <= thumpLength)
        {
            const auto noise = random.nextFloat() * 2.0f - 1.0f;
            thumpLow1 += (noise - thumpLow1) * thumpCoefficient;
            thumpLow2 += (thumpLow1 - thumpLow2) * thumpCoefficient;
            thumpEnvelope *= thumpDecay;
            value += thumpLow2 * thumpEnvelope * thumpLevel * 6.0f;
        }

        if (hammerElapsed <= knockLength)
        {
            const auto noise = random.nextFloat() * 2.0f - 1.0f;
            knockLow1 += (noise - knockLow1) * knockCoefficient;
            knockLow2 += (knockLow1 - knockLow2) * knockCoefficient;
            value += knockLow2 * knockEnvelope * knockLevel;
            knockEnvelope *= knockDecay;
        }

        return value;
    }

    // A piano string's decay is set in seconds, not per trip round the loop:
    // otherwise the treble (many trips per second) would die almost at once.
    // DECAY maps to a T60 at middle C of 0.5-25 s, and higher strings ring
    // shorter, but only gently: T60 falls as (261.6 / f)^0.7.
    void updateHammerFeedback()
    {
        if (excite != Excite::Hammer)
            return;

        const auto& tuning = PianoTuning::get();

        // The voice calls this every sub-block; the 80 bisection steps below
        // were half a Hammered Strings voice's CPU. Same inputs, same answer.
        const std::array<double, 10> inputs { frequency, sampleRate, (double) decay, (double) damping,
                                              (double) tuning.t60Scale, (double) tuning.t60Range, (double) tuning.t60Register,
                                              (double) tuning.lossTop, (double) tuning.lossBottom, (double) tuning.promptRatio };
        if (hammerDesignValid && inputs == hammerDesignInputs)
        {
            lowpassCoefficient = hammerDesign[0];
            loopSetupDirty = true;
            feedback = hammerDesign[1];
            horizontalLowpass = hammerDesign[2];
            horizontalFeedback = hammerDesign[3];
            return;
        }
        const auto t60Middle = (double) tuning.t60Scale * std::pow ((double) tuning.t60Range, (double) decay);
        const auto t60 = juce::jlimit (0.05, 40.0, t60Middle * std::pow (261.63 / frequency, (double) tuning.t60Register));

        // A real string's upper partials die in about 1-3 s whatever the
        // note, so the loss filter is designed in seconds too: the
        // fundamental rings for DECAY's T60, the partials around 1.5 kHz for
        // DAMP's (3 s down to 0.1 s). A fixed per-pass filter would leave a
        // long bass string bright and buzzing for many seconds, which is the
        // sound of a digital plucked string.
        // Loss grows with the square of frequency (Bank's piano-string
        // model). Anchored at 2 kHz, where a real grand's partials ring for
        // several seconds: 20 s with DAMP at 0, 7 s at 0.25, 0.3 s at 1.
        const auto upper = juce::jmin (sampleRate * 0.4, juce::jmax (2000.0, 2.0 * frequency));
        const auto lossAt2k = 6.91 / ((double) tuning.lossTop * std::pow ((double) tuning.lossBottom / (double) tuning.lossTop, (double) damping));
        const auto passGain = [this] (double seconds) { return std::pow (10.0, -3.0 / (seconds * frequency)); };
        const auto w0 = juce::MathConstants<double>::twoPi * frequency / sampleRate;
        const auto w1 = juce::MathConstants<double>::twoPi * juce::jmin (upper, sampleRate * 0.45) / sampleRate;
        const auto magnitude = [] (double pole, double w)
        {
            return (1.0 - pole) / std::sqrt (1.0 - 2.0 * pole * std::cos (w) + pole * pole);
        };

        // One-pole loss filter for a fundamental T60 (and the same extra
        // loss towards 2 kHz): find the pole giving the wanted ratio.
        const auto design = [&] (double fundamentalT60, float& coefficient, float& gain)
        {
            const auto lossUpper = 6.91 / fundamentalT60 + lossAt2k * (upper * upper - frequency * frequency) / (2000.0 * 2000.0);
            const auto upperT60 = juce::jmin (fundamentalT60 * 0.95, 6.91 / lossUpper);
            const auto wanted = passGain (upperT60) / passGain (fundamentalT60);
            auto low = 0.0, high = 0.999;
            for (int iteration = 0; iteration < 40; ++iteration)
            {
                const auto pole = 0.5 * (low + high);
                (magnitude (pole, w1) / magnitude (pole, w0) > wanted ? low : high) = pole;
            }
            const auto pole = 0.5 * (low + high);
            coefficient = (float) (1.0 - pole);
            gain = (float) juce::jmin (0.99995, passGain (fundamentalT60) / magnitude (pole, w0));
        };

        // Two polarisations: the vertical motion pushes the bridge hard, so
        // it radiates the loud prompt sound and dies fast; the horizontal
        // barely couples, and rings on as the quiet aftersound. DECAY sets
        // the aftersound; the prompt sound lasts promptRatio of it.
        design (juce::jmax (0.05, t60 * (double) tuning.promptRatio), lowpassCoefficient, feedback);
        loopSetupDirty = true;
        design (t60, horizontalLowpass, horizontalFeedback);

        hammerDesignInputs = inputs;
        hammerDesign = { lowpassCoefficient, feedback, horizontalLowpass, horizontalFeedback };
        hammerDesignValid = true;
    }

    std::array<double, 10> hammerDesignInputs {};
    std::array<float, 4> hammerDesign {};
    bool hammerDesignValid = false;

    // The horizontal polarisation: the same string (same stiffness filter),
    // in the upper half of the buffer, taking aftersound's share of the
    // strike and losing energy far more slowly.
    float readHorizontal (double period)
    {
        const auto half = (int) buffer.size() / 2;
        const auto length = juce::jlimit (1.5, (double) half - 2.0, period - horizontalLoopDelay);
        if (length != horizontalTap.length)
            horizontalTap = thiranTapFor (length);
        auto readIndex = horizontalWrite - horizontalTap.whole;
        while (readIndex < 0)
            readIndex += half;
        const auto input = buffer[(size_t) (half + (readIndex < half ? readIndex : readIndex % half))];
        const auto a = horizontalTap.a;
        const auto delayed = a * input + horizontalThiranIn - a * horizontalThiranOut;
        horizontalThiranIn = input;
        horizontalThiranOut = delayed;
        return delayed;
    }

    // The sideways share of a pluck, and how much of that loop reaches the output.
    float splitShare() const noexcept { return 0.7f * split; }
    static constexpr float splitOutputGain = 0.6f;
    static constexpr double splitDetune = 0.0028;

    // The second direction's delayed sample: its own loop in bufferB, longer
    // by splitDetune so the two beat; the allpass and damping delays come off
    // the same as in the first.
    float readSplit (double period, double delay, int size) noexcept
    {
        auto position = (double) writePositionB - period * (1.0 + splitDetune) + delay;
        while (position < 0.0)
            position += (double) size;
        while (position >= (double) size)
            position -= (double) size;
        const auto index = (int) position;
        const auto next = index + 1 < size ? index + 1 : 0;
        const auto fraction = (float) (position - (double) index);
        return bufferB[(size_t) index] + (bufferB[(size_t) next] - bufferB[(size_t) index]) * fraction;
    }

    // Both directions through the stiffness allpasses (lane 0 the first, lane
    // 1 the second): the same arithmetic per lane.
    void disperseSplitPair (float& first, float& second, float coefficient) noexcept
    {
        const auto stages = dispersionStages();
       #if defined(_M_X64) || defined(__x86_64__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__)
        const auto c = _mm_set1_ps (coefficient);
        auto x = _mm_set_ps (0.0f, 0.0f, second, first);
        for (int stage = 0; stage < stages; ++stage)
        {
            const auto next = _mm_sub_ps (_mm_add_ps (_mm_mul_ps (c, x), _mm_load_ps (dispersionPairIn[stage])),
                                          _mm_mul_ps (c, _mm_load_ps (dispersionPairState[stage])));
            _mm_store_ps (dispersionPairIn[stage], x);
            _mm_store_ps (dispersionPairState[stage], next);
            x = next;
        }
        alignas (16) float out[4];
        _mm_store_ps (out, x);
        first = out[0];
        second = out[1];
       #else
        for (int lane = 0; lane < 2; ++lane)
        {
            auto& x = lane == 0 ? first : second;
            for (int stage = 0; stage < stages; ++stage)
            {
                const auto next = coefficient * x + dispersionPairIn[stage][lane] - coefficient * dispersionPairState[stage][lane];
                dispersionPairIn[stage][lane] = x;
                dispersionPairState[stage][lane] = next;
                x = next;
            }
        }
       #endif
    }

    // Both polarisations through the piano stiffness allpasses (lane 0 the
    // vertical, lane 1 the horizontal): the same arithmetic per lane.
    void disperseHammeredPair (float& vertical, float& horizontal) noexcept
    {
       #if defined(_M_X64) || defined(__x86_64__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__)
        const auto c = _mm_set1_ps (pianoCoefficient);
        auto x = _mm_set_ps (0.0f, 0.0f, horizontal, vertical);
        for (int stage = 0; stage < maxDispersionStages; ++stage)
        {
            const auto next = _mm_sub_ps (_mm_add_ps (_mm_mul_ps (c, x), _mm_load_ps (dispersionPairIn[stage])),
                                          _mm_mul_ps (c, _mm_load_ps (dispersionPairState[stage])));
            _mm_store_ps (dispersionPairIn[stage], x);
            _mm_store_ps (dispersionPairState[stage], next);
            x = next;
        }
        alignas (16) float out[4];
        _mm_store_ps (out, x);
        vertical = out[0];
        horizontal = out[1];
       #else
        for (int lane = 0; lane < 2; ++lane)
        {
            auto& x = lane == 0 ? vertical : horizontal;
            for (int stage = 0; stage < maxDispersionStages; ++stage)
            {
                const auto next = pianoCoefficient * x + dispersionPairIn[stage][lane] - pianoCoefficient * dispersionPairState[stage][lane];
                dispersionPairIn[stage][lane] = x;
                dispersionPairState[stage][lane] = next;
                x = next;
            }
        }
       #endif
    }

    // The rest of the horizontal loop, after its allpasses.
    float finishHorizontal (float delayed, float drive, bool noteHeld)
    {
        const auto half = (int) buffer.size() / 2;
        horizontalLowState += (delayed - horizontalLowState) * horizontalLowpass;
        auto loopValue = horizontalLowState * horizontalFeedback;
        if (damper > 0.0f && ! noteHeld)
            loopValue *= damperLoss.get (damper, cachedPeriod, sampleRate);

        buffer[(size_t) (half + horizontalWrite)] = loopValue + drive * PianoTuning::get().aftersound;
        horizontalWrite = horizontalWrite + 1 < half ? horizontalWrite + 1 : (horizontalWrite + 1) % half;
        return delayed;
    }

    void resetHorizontal()
    {
        horizontalWrite = 0;
        horizontalThiranIn = horizontalThiranOut = horizontalLowState = 0.0f;
        for (auto& stage : dispersionPairIn) stage[1] = 0.0f;
        for (auto& stage : dispersionPairState) stage[1] = 0.0f;
    }

    // A bowed string as two waveguides either side of the bow (the STK
    // Bowed model): waves reflect, inverted, at the nut and at the bridge,
    // where the string also loses energy. The bow grips while the string
    // moves with it and slips once the velocity difference grows (the
    // friction table); more pressure flattens the table, so the bow holds
    // on to larger differences. Both lines share the string's buffer.
    float processBowed (float expression, bool noteHeld)
    {
        return bowFinish (bowRead(), expression, noteHeld);
    }

    // The bowed string in two halves (processPair runs two strings' halves
    // side by side): the waveguides' reads ...
    struct BowStep
    {
        double period;
        float lpc, bridgeOut, neckOut;
    };
    ILANA_KS_INLINE BowStep bowRead() noexcept
    {
        const auto size = (int) buffer.size();
        const auto half = size / 2;
        // The pitch's period, the bridge's lowpass and the loop's length
        // change only with the knobs: worked out again only then (the same
        // sums, so the same values).
        if (frequency != bowCacheFrequency || lowpassCoefficient != bowCacheLowpass || sampleRate != bowCacheRate)
        {
            bowCacheFrequency = frequency;
            bowCacheLowpass = lowpassCoefficient;
            bowCacheRate = sampleRate;
            bowCachePeriod = sampleRate / frequency;
            // Below A3 the bridge passes less treble, in proportion to the pitch: a
            // real low string is much duller than a fixed cutoff would leave it,
            // and its raw sawtooth buzzed.
            bowCacheLpc = frequency >= 220.0 ? lowpassCoefficient
                                             : (float) juce::jmax (0.03, (double) lowpassCoefficient * frequency / 220.0);
            bowCacheBase = juce::jmax (4.0, bowCachePeriod - 1.0 - (1.0 - (double) bowCacheLpc) / (double) bowCacheLpc);
        }
        const auto period = bowCachePeriod;
        // The bow's place glides to the knob: a jump moves both waveguides'
        // read points at once, a click every block under modulation.
        const auto target = juce::jlimit (0.06, 0.5, excitationPosition > 0.0f ? (double) excitationPosition : 0.127);
        if (snapGlides)
            snapToTargets();
        if (bowPositionGlide.moving (target))
            bowPositionGlide.step (target, (double) glideCoefficient, 1.0e-7);
        const auto position = bowPositionGlide.value;
        const auto lpc = bowCacheLpc;
        const auto base = bowCacheBase;
        const auto bridgeLength = juce::jlimit (2.0, (double) half - 2.0, base * position);
        const auto neckLength = juce::jlimit (2.0, (double) half - 2.0, base * (1.0 - position));

        const auto readLine = [this, half] (int offset, int write, double length)
        {
            auto read = (double) write - length;
            while (read < 0.0)
                read += (double) half;
            const auto index = (int) read;
            const auto fraction = (float) (read - (double) index);
            const auto a = buffer[(size_t) (offset + index)];
            const auto next = index + 1 < half ? index + 1 : (index + 1) % half;
            const auto b = buffer[(size_t) (offset + next)];
            return a + (b - a) * fraction;
        };

        const auto bridgeOut = readLine (0, bowBridgeWrite, bridgeLength);
        const auto neckOut = readLine (half, bowNeckWrite, neckLength);
        return { period, lpc, bridgeOut, neckOut };
    }

    // ... and the rest of the sample.
    ILANA_KS_INLINE float bowFinish (const BowStep& step, float expression, bool noteHeld) noexcept
    {
        const auto half = (int) buffer.size() / 2;
        const auto period = step.period;
        const auto lpc = step.lpc;
        const auto bridgeOut = step.bridgeOut;
        const auto neckOut = step.neckOut;

        // Bridge: loss and damping on every reflection (DECAY and DAMP).
        lowpassState += (bridgeOut - lowpassState) * lpc;
        auto bridgeReflection = -lowpassState * feedback;
        if (damper > 0.0f && ! noteHeld)
            bridgeReflection *= damperLoss.get (damper, period, sampleRate);
        // The bridge's buzz (as on the plucked string) flattens the peaks
        // that come back from it.
        if (buzz > 0.0f)
        {
            const auto contact = 0.04f;
            bridgeReflection -= buzz * 0.8f * (bridgeReflection - contact * std::tanh (bridgeReflection / contact));
        }
        const auto neckReflection = -neckOut;
        const auto stringVelocity = bridgeReflection + neckReflection;

        auto bowForce = 0.0f;

        if (noteHeld)
        {
            const auto pressure = juce::jlimit (0.0f, 1.0f, bowPressure + expression * 0.75f);
            bowRamp += (1.0f - bowRamp) * bowRampCoefficient;
            const auto bowVelocity = (0.03f + 0.2f * bowSpeed) * (0.6f + 0.4f * strikeVelocity) * bowRamp;
            const auto difference = bowVelocity - stringVelocity;
            const auto slope = 5.0f - 4.0f * pressure;
            const auto table = juce::jmin (1.0f, std::pow (std::abs ((difference + 0.001f) * slope) + 0.75f, -4.0f));
            bowForce = difference * table + (random.nextFloat() * 2.0f - 1.0f) * 0.0005f * bowSpeed * bowRamp;
        }

        bowForce += bridgeInput;
        bridgeInput = 0.0f;

        buffer[(size_t) bowBridgeWrite] = juce::jlimit (-4.0f, 4.0f, neckReflection + bowForce);
        buffer[(size_t) (half + bowNeckWrite)] = juce::jlimit (-4.0f, 4.0f, bridgeReflection + bowForce);
        bowBridgeWrite = bowBridgeWrite + 1 < half ? bowBridgeWrite + 1 : (bowBridgeWrite + 1) % half;
        bowNeckWrite = bowNeckWrite + 1 < half ? bowNeckWrite + 1 : (bowNeckWrite + 1) % half;

        // The bow's steady push leaves an offset on the bridge: block DC.
        const auto blocked = bridgeOut - bowDcInput + 0.995f * bowDcOutput;
        bowDcInput = bridgeOut;
        bowDcOutput = std::isfinite (blocked) ? blocked : 0.0f;

        auto output = bowDcOutput * bowOutputGain;
        if (rattle > 0.0f)
            output += (random.nextFloat() * 2.0f - 1.0f) * rattle * strikeVelocity * std::abs (output) * 8.0f;
        return std::isfinite (output) ? juce::jlimit (-8.0f, 8.0f, output) : 0.0f;
    }

    // The KS hammer string (two polarisations, one per half of the buffer)
    // in three steps, so processPair can run two strings' stiffness chains
    // as one: the reads, the chains, then the rest of the sample. The same
    // arithmetic, in the same order, as the general loop in process().
    float processHammered (bool noteHeld)
    {
        auto step = hammerRead();
        if (loopUseDispersion)
            disperseHammeredPair (step.delayed, step.horizontal);
        return hammerFinish (step, noteHeld);
    }

    struct HammerStep
    {
        double period;
        float delayed, horizontal;
    };
    ILANA_KS_INLINE HammerStep hammerRead() noexcept
    {
        if (loopSetupDirty)
            prepareLoop();
        if (snapGlides)
            snapToTargets();
        const auto period = cachedPeriod;
        const auto loopSize = (int) buffer.size() / 2;
        // The vertical polarisation through its Thiran allpass (see process()).
        const auto length = period - loopDelay;
        if (length != verticalTap.length)
            verticalTap = thiranTapFor (length);
        auto readIndex = writePosition - verticalTap.whole;
        while (readIndex < 0)
            readIndex += loopSize;
        const auto input = buffer[(size_t) (readIndex < loopSize ? readIndex : readIndex % loopSize)];
        const auto a = verticalTap.a;
        const auto delayed = a * input + thiranInput - a * thiranOutput;
        thiranInput = input;
        thiranOutput = delayed;
        const auto horizontal = readHorizontal (period);
        return { period, delayed, horizontal };
    }

    ILANA_KS_INLINE float hammerFinish (const HammerStep& step, bool noteHeld) noexcept
    {
        const auto loopSize = (int) buffer.size() / 2;
        const auto period = step.period;
        const auto delayed = step.delayed;
        auto output = delayed;

        if (rattle > 0.0f)
            output += (random.nextFloat() * 2.0f - 1.0f) * rattle * strikeVelocity * std::abs (delayed) * 8.0f;

        if (pickupGlide.moving (pickupPosition))
            pickupGlide.step (pickupPosition, glideCoefficient, 1.0e-6f);

        if (pickupGlide.value > 0.0f)
        {
            auto tap = (double) writePosition - period + loopDelay - period * (double) pickupGlide.value;
            while (tap < 0.0)
                tap += (double) loopSize;
            while (tap >= (double) loopSize)
                tap -= (double) loopSize;
            const auto tapIndex = (int) tap;
            const auto tapNext = tapIndex + 1 < loopSize ? tapIndex + 1 : (tapIndex + 1) % loopSize;
            const auto tapFraction = (float) (tap - (double) tapIndex);
            const auto depth = juce::jmin (1.0f, 16.0f * pickupGlide.value);
            output = (output - depth * (buffer[(size_t) tapIndex]
                                        + (buffer[(size_t) tapNext] - buffer[(size_t) tapIndex]) * tapFraction))
                     / pickupNorm (depth);
        }

        lowpassState += (delayed - lowpassState) * lowpassCoefficient;

        auto excitation = 0.0f;
        if (hammerElapsed < hammerTotal)
        {
            excitation = hammerExcitation();
            output += hammerThump();
        }
        const auto drive = excitation;
        excitation += bridgeInput;
        bridgeInput = 0.0f;

        phase += cachedPhaseStep;
        if (phase >= 1.0)
            phase -= 1.0;

        auto loopValue = lowpassState * feedback;
        if (damper > 0.0f && ! noteHeld)
            loopValue *= damperLoss.get (damper, period, sampleRate);
        if (buzz > 0.0f)
        {
            const auto contact = 0.04f;
            loopValue -= buzz * 0.8f * (loopValue - contact * std::tanh (loopValue / contact));
        }

        buffer[(size_t) writePosition] = loopValue + excitation;
        writePosition = writePosition + 1 < loopSize ? writePosition + 1 : (writePosition + 1) % loopSize;

        output += finishHorizontal (step.horizontal, drive, noteHeld);

        if (slapRemaining > 0)
        {
            const auto envelope = (float) slapRemaining / (float) juce::jmax (1, slapSamples());
            output += (random.nextFloat() * 2.0f - 1.0f) * envelope * envelope * envelope * slapLevel * 10.0f;
            output += (float) std::sin (slapPhase) * envelope * envelope * slapLevel * 3.0f;
            slapPhase += juce::MathConstants<double>::twoPi * 110.0 / sampleRate;
            --slapRemaining;
        }

        // A 10 Hz DC blocker on what we hear (see process()).
        const auto blocked = output - outputDcIn + 0.9987f * outputDcOut;
        outputDcIn = output;
        outputDcOut = std::isfinite (blocked) ? blocked : 0.0f;
        output = outputDcOut;

        return std::isfinite (output) ? juce::jlimit (-8.0f, 8.0f, output) : 0.0f;
    }

    // Two hammer strings' stiffness chains as one: left's two polarisations
    // in lanes 0-1, right's in 2-3 (each side's own coefficient).
    static void disperseHammeredQuad (KarplusStrong& left, KarplusStrong& right, HammerStep& l, HammerStep& r) noexcept
    {
       #if defined(_M_X64) || defined(__x86_64__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__)
        const auto c = _mm_set_ps (right.pianoCoefficient, right.pianoCoefficient, left.pianoCoefficient, left.pianoCoefficient);
        auto x = _mm_set_ps (r.horizontal, r.delayed, l.horizontal, l.delayed);
        for (int stage = 0; stage < maxDispersionStages; ++stage)
        {
            const auto pairOf = [stage] (float (&a)[maxDispersionStages][4], float (&b)[maxDispersionStages][4])
            {
                return _mm_loadh_pi (_mm_loadl_pi (_mm_setzero_ps(), reinterpret_cast<const __m64*> (a[stage])),
                                     reinterpret_cast<const __m64*> (b[stage]));
            };
            const auto next = _mm_sub_ps (_mm_add_ps (_mm_mul_ps (c, x), pairOf (left.dispersionPairIn, right.dispersionPairIn)),
                                          _mm_mul_ps (c, pairOf (left.dispersionPairState, right.dispersionPairState)));
            _mm_storel_pi (reinterpret_cast<__m64*> (left.dispersionPairIn[stage]), x);
            _mm_storeh_pi (reinterpret_cast<__m64*> (right.dispersionPairIn[stage]), x);
            _mm_storel_pi (reinterpret_cast<__m64*> (left.dispersionPairState[stage]), next);
            _mm_storeh_pi (reinterpret_cast<__m64*> (right.dispersionPairState[stage]), next);
            x = next;
        }
        alignas (16) float out[4];
        _mm_store_ps (out, x);
        l.delayed = out[0];
        l.horizontal = out[1];
        r.delayed = out[2];
        r.horizontal = out[3];
       #else
        left.disperseHammeredPair (l.delayed, l.horizontal);
        right.disperseHammeredPair (r.delayed, r.horizontal);
       #endif
    }

    // Hammer force over the contact: a raised half-sine, flatter for soft felt.
    // Below the treble the felt's force rises fast and relaxes more slowly
    // (t e^-t): its spectrum falls smoothly with no nulls, as a real
    // hammer's does. In the treble it is a raised cosine a cycle long.
    float hammerForce (double elapsed) const
    {
        if (elapsed < 0.0)
            return 0.0f;

        if (hammerRaisedCosine)
        {
            if (elapsed >= (double) hammerLength)
                return 0.0f;
            const auto shape = std::sin (juce::MathConstants<double>::pi * elapsed / (double) hammerLength);
            return hammerLevel * (float) std::pow (shape, (double) hammerShape);
        }

        // Harder felt: a sharper peak (smaller time constant for the same
        // contact), set through hammerShape.
        const auto tau = (double) hammerLength / (2.0 + (double) hammerShape);
        const auto x = elapsed / tau;
        return x > 10.0 ? 0.0f : hammerLevel * 0.75f * (float) (x * std::exp (1.0 - x));
    }

    void updatePiano()
    {
        if (isPiano())
            piano.setParams (decay, damping, stiffness, hammerHardness, damper, excitationPosition * 2.0f, eco);
        else if (isModal())
        {
            modal.setTable (excite == Excite::ModalGuitar ? ModalPianoTable::guitar()
                            : excite == Excite::ModalSteel ? ModalPianoTable::steel()
                            : excite == Excite::ModalUpright ? ModalPianoTable::upright()
                                                           : ModalPianoTable::get());
            modal.setParams (decay, damping, stiffness, hammerHardness, damper, eco);
        }
        else if (isBowedModal())
            bowedModal.setParams (decay, damping, stiffness, excitationPosition, bowPressure, bowSpeed, damper, slap, eco, hammerHardness, buzz); // (BUZZ is its WOLF)
        else if (isModalEngine())
            modalEngine.setParams (decay, damping, stiffness, excitationPosition, bowPressure, bowSpeed, damper, hammerHardness, buzz, eco);
    }

public:
    // Each plugin instance starts the seed sequence over, so every instance
    // renders the same; the first instance in a process gets the seeds it
    // always had.
    static void restartSeeds() { seedCounter().store (0); }

private:
    static std::atomic<std::uint32_t>& seedCounter()
    {
        static std::atomic<std::uint32_t> counter { 0 };
        return counter;
    }

    static int nextSeed()
    {
        // Unsigned, so a long session wraps instead of overflowing an int
        // (undefined); the same seeds as before until then.
        return (int) (seedCounter().fetch_add (1) * 7919u + 12345u);
    }

    std::vector<float> buffer;
    std::vector<float> pianoBuffer; // the piano's lines when buffer is too short for A0 (48 kHz and up)
    std::vector<float> combScratch;
    std::vector<float>* sharedScratch = nullptr;
    juce::Random random;
    double sampleRate = 44100.0;
    double frequency = 440.0;
    double lastStrikeFrequency = 0.0; // the pitch trigger() last struck (0: none since reset)
    double phase = 0.0;
    int writePosition = 0;
    float lowpassState = 0.0f;
    float lowpassCoefficient = 0.5f;
    float feedback = 0.99f;
    float sustainLevel = 0.0f;
    float damping = 0.35f;
    float decay = 0.75f;
    float stiffness = 0.0f;
    float pickupPosition = 0.0f;
    float excitationPosition = 0.0f;
    float pickHardness = 1.0f;
    float pickPosition = 0.0f;
    float dispersionCoefficient = 0.0f;
    float dispersionDelay = 1.0f;
    double lowpassDelay = 0.0, lowpassDelayPeriod = -1.0;
    DamperTaper::Cache damperLoss;
    bool loopSetupDirty = true, loopUseDispersion = false;
    double loopDelay = 0.0;
    float loopCoefficient = 0.0f;
    // Modulated knobs glide to their block's value over a few milliseconds.
    static constexpr double glideSeconds = 0.0025; // per stage
    float glideCoefficient = 0.008f;
    bool snapGlides = true;
    KnobGlide<double> glidedDelay, glidedPeriod, bowPositionGlide;
    KnobGlide<float> glidedCoefficient, pickupGlide;
    double cachedFrequency = -1.0, cachedSampleRate = -1.0, cachedPeriod = 1.0, cachedPhaseStep = 0.0;
    double cachedShortDelay = -1.0, cachedShortStages = -1.0;
    float cachedShortCoefficient = 0.0f;

    // A Thiran read's whole delay and allpass coefficient for one length.
    struct ThiranTap
    {
        double length = -1.0;
        int whole = 0;
        float a = 0.0f;
    };
    static ThiranTap thiranTapFor (double length)
    {
        ThiranTap tap;
        tap.length = length;
        tap.whole = (int) std::floor (length - 0.5);
        const auto part = length - (double) tap.whole; // 0.5 .. 1.5
        tap.a = (float) ((1.0 - part) / (1.0 + part));
        return tap;
    }
    ThiranTap verticalTap, horizontalTap;
    float lowpassDelayCoefficient = -1.0f;
    bool slap = false;
    int slapRemaining = 0;
    double slapPhase = 0.0;
    int plainStages = 2; // the plucked string's dispersion allpasses (more on a low note, where a stiff string is inharmonic by far more cents)
    float slapLevel = 0.0f;
    float bowPressure = 0.0f, bowSpeed = 0.5f, buzz = 0.0f, rattle = 0.0f, strikeVelocity = 0.0f;
    float hammerHardness = 0.5f, damper = 0.0f, bridgeInput = 0.0f;
    float bowRamp = 0.0f, bowRampCoefficient = 0.001f;
    // The pickup comb's level makeup, sqrt (1 + depth^2), kept for the
    // depth it was worked out for (the depth only moves while it glides).
    float pickupNormDepth = -1.0f, pickupNormValue = 1.0f;
    float pickupNorm (float depth) noexcept
    {
        if (depth != pickupNormDepth)
        {
            pickupNormDepth = depth;
            pickupNormValue = std::sqrt (1.0f + depth * depth);
        }
        return pickupNormValue;
    }

    int bowNeckWrite = 0, bowBridgeWrite = 0;
    double bowCacheFrequency = -1.0, bowCacheRate = -1.0, bowCachePeriod = 1.0, bowCacheBase = 4.0;
    float bowCacheLowpass = -1.0f, bowCacheLpc = 0.5f;
    float bowDcInput = 0.0f, bowDcOutput = 0.0f;
    static constexpr float bowOutputGain = 2.0f;
    float hammerLevel = 0.0f, hammerShape = 1.0f;
    double hammerOffset = 1.0;
    int hammerLength = 1, hammerElapsed = 0, hammerTotal = 0;
    bool hammerRaisedCosine = false;
    float hammerReflection = 0.9f;
    float pianoCoefficient = 0.0f, pianoStiffness = -1.0f, pianoLowpass = -1.0f;
    double pianoLoopDelay = 0.0, pianoFrequency = 0.0;
    static constexpr int hammerHistorySize = 512;
    std::array<float, hammerHistorySize> hammerHistory {};
    int hammerHistoryWrite = 0;
    int knockLength = 0, thumpLength = 0;
    float knockDecay = 0.0f, knockCoefficient = 0.1f, knockLevel = 0.0f, knockEnvelope = 0.0f, knockLow1 = 0.0f, knockLow2 = 0.0f;
    float thumpDecay = 0.0f, thumpCoefficient = 0.02f, thumpLevel = 0.0f, thumpEnvelope = 0.0f, thumpLow1 = 0.0f, thumpLow2 = 0.0f;
    float pushLow = 0.0f, pushCoefficient = 0.001f, outputDcIn = 0.0f, outputDcOut = 0.0f;
    float thiranInput = 0.0f, thiranOutput = 0.0f;
    float horizontalLowpass = 0.5f, horizontalFeedback = 0.99f;
    float horizontalThiranIn = 0.0f, horizontalThiranOut = 0.0f, horizontalLowState = 0.0f;
    // The stiffness allpasses' state per stage: lane 0 the string (or the
    // vertical polarisation), lane 1 a piano string's horizontal one.
    alignas (16) float dispersionPairIn[maxDispersionStages][4] {};
    alignas (16) float dispersionPairState[maxDispersionStages][4] {};
    int horizontalWrite = 0;
    std::vector<float> bufferB;
    int writePositionB = 0;
    float lowpassStateB = 0.0f;
    float split = 0.0f;
    float click = 1.0f;
    double horizontalLoopDelay = 0.0;
    Excite excite = Excite::Burst;
    ElectricPiano electric;
    PianoString piano;
    ModalPiano modal;
    ModalBowed bowedModal;
    ModalEngine modalEngine;
    FeedbackLoop feedbackLoop;
    bool eco = false;
};
