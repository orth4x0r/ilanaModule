#pragma once

// The Modal Engine exciter (K1): one fixed chain, EXCITER -> STRING -> BODY
// -> ROOM, each link a part picked from a menu (ModalEngineParts.h).
//
// The physical core is Modal Bowed's (ModalBowed.h), copied here clean so
// the fitted engine stays as it is: the string is a bank of up to 64 damped
// two-pole modes (at the string part's ratios to the note), updated per
// sample. The exciter acts at one point (POSITION): each mode feels the
// force by its shape there, sin (n pi x). The bow works out its friction
// from the modes' velocity at that point with the STK bow table (slope
// 5 - 4 x pressure), as Modal Bowed's does; the pluck sets the modes moving
// from a triangle; the hammer and the mallet push with a short force pulse
// (its length and sharpness from velocity and HAMMER); the breath pushes
// with filtered noise while the note is held. The bridge force (each mode's
// motion weighed by its slope there and the part's gain) drives the body:
// a parallel bank of fixed-Hz two-pole resonators (the body part's modes,
// SIZE dividing their Hz), plus a little of the bridge straight through.
// A small room (four delay lines, as Modal Bowed's) follows.
//
// The knobs (the Physical card's, so every modulation route exists):
//   DECAY, DAMP  the string's losses: all modes, the upper ones more
//   STIFF        stretches the string's partials on top of its part
//   POSITION     where the exciter acts (0: 0.11 of the string)
//   GRIP         the bow's pressure, the breath's (aftertouch adds)
//   SPEED        the bow's speed
//   HAMMER       the hammer's and mallet's hardness, the pluck's brightness
//   SIZE         the body's size (divides its Hz); SCALE the string's
//                length (a longer one loses less, stretches less)
//   DAMPER       how fast the string stops once let go
//   BUZZ         the body pushes back on the string (as WOLF does on Modal
//                Bowed): every string mode feels the body's motion. High,
//                it can run away into a howl; that is allowed. Only the
//                output is guarded: a soft limit over the engine's normal
//                level and a reset of the voice if anything goes non-finite.
//   Eco          half the string's modes and half the body's.
//
// K2, two morphs (setMorph; 0 skips each, so a note there is K1's sample
// for sample):
//   MORPH        body A to body B. Each A mode is paired once with the
//                nearest B mode in log pitch (greedy, the closest pair
//                first; worked out when a part changes); a pair moves its
//                log Hz, dB and log ring time across MORPH, a mode left
//                over fades out (A's) or in (B's). The coefficients follow
//                at the block rate (32 samples) behind a short glide, so a
//                modulated MORPH steps smoothly; SIZE scales the morphed body.
//   EXC MORPH    exciter A to exciter B: both run side by side and their
//                forces cross linearly (a bow keeps pushing while a strike
//                hits once: Bow to Hammer at 0.5 is a bowed note with a
//                half-force hammer onset). Each has its own state and noise.
//
// K3, edited parts: a part may be an oscillator's own copy (the card's EDIT
// row, processor/ModalParts.h) instead of a built-in one; setParts and
// setMorph copy a part in again when its address or its revision changes.
//
// Nothing is allocated on the audio thread: the parts are copied into fixed
// arrays (64 modes each), the room's lines are allocated in prepare.

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "ModalEngineParts.h"
#include "ModalMorph.h"

class ModalEngine
{
public:
    static constexpr int maxModes = ModalPart::maxModes;
    static constexpr int maxBody = ModalPart::maxModes;
    static constexpr int maxSlots = 2 * maxBody;   // a morph's: every A mode, then the B modes left over
    static constexpr int blockSize = 32;

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        morphGlide = (float) (1.0 - std::exp (-(double) blockSize / (morphGlideSeconds * sampleRate)));
        howlRise = (float) (1.0 - std::exp (-(double) blockSize / (0.005 * sampleRate)));
        howlFall = (float) (1.0 - std::exp (-(double) blockSize / (0.05 * sampleRate)));
        howlListen = (long long) (0.1 * sampleRate);
        // (Noise per sample spreads over the whole band: at a higher rate less
        // of it lands in the band the string and body hear. These keep the
        // breath and the pluck's burst as loud at 96 kHz as at 48.)
        breathRate = (float) std::pow (48000.0 / sampleRate, breathRateExponent);
        burstRate = (float) std::sqrt (sampleRate / 48000.0);
        updateHowlRelease();
        // (The built-in lists are made here, off the audio thread.)
        ModalEngineParts::exciters();
        ModalEngineParts::strings();
        ModalEngineParts::bodies();
        if (excA.part == nullptr)
            setParts (0, 0, 0);
        if (excB.part == nullptr)
            setMorph (0, 0.0f, 0, 0.0f);
        prepareRoom();
        stringDirty = bodyDirty = true;
        reset();
    }

    void reset()
    {
        clearMotion();
        silent = true;
        untilBlock = 0;
    }

    void setNote (double hz)
    {
        hz = juce::jlimit (20.0, sampleRate * 0.45, hz);
        if (hz != frequency)
        {
            frequency = hz;
            stringDirty = true;
            if (! bodyFixed)
                bodyDirty = true;
            if (! bodyFixed || ! bodyBFixed)
            {
                bodyDirty = true;
                pairsDirty = true;
            }
        }
    }

    // The parts by their choice indices (oscN_me_exciter, _me_string, _me_body).
    void setParts (int exciterIndex, int stringIndex, int bodyIndex)
    {
        setParts (ModalEngineParts::exciter (exciterIndex), ModalEngineParts::string (stringIndex), ModalEngineParts::body (bodyIndex));
    }

    // The parts themselves (copied: the engine keeps no reference to the
    // modes). A swap mid-note keeps the string's and body's motion.
    void setParts (const ModalPart& exciter, const ModalPart& string, const ModalPart& body)
    {
        if (&exciter != excA.part || exciter.revision != excA.revision)
        {
            const auto swapped = ! silent && (exciter.type != excA.type || exciter.values != excA.values);
            excA.part = &exciter;
            excA.revision = exciter.revision;
            excA.type = exciter.type;
            excA.values = exciter.values;
            if (swapped)
                restartIdle (excA);
        }
        if (&string != stringPart || string.revision != stringRevision)
        {
            stringPart = &string;
            stringRevision = string.revision;
            stringCount = juce::jmin (maxModes, (int) string.modes.size());
            for (int n = 0; n < stringCount; ++n)
            {
                const auto& mode = string.modes[(size_t) n];
                stringRatio[n] = mode.freq;
                stringGain[n] = std::pow (10.0f, mode.db / 20.0f);
                stringRing[n] = juce::jmax (1.0e-3f, mode.ring);
            }
            stringFixed = string.fixedPitch;
            registerCount = juce::jmin (ModalPart::maxRegisters, (int) string.registers.size());
            for (int a = 0; a < registerCount; ++a)
            {
                const auto& anchor = string.registers[(size_t) a];
                registerLnHz[a] = std::log (juce::jmax (1.0, (double) anchor.hz));
                registerB[a] = juce::jlimit (0.0, 0.1, (double) anchor.b);
                registerLnRing[a] = std::log (juce::jlimit (0.01, 100.0, (double) anchor.ringScale));
                registerDamp[a] = juce::jlimit (0.0, 10.0, (double) anchor.damp);
                registerTilt[a] = juce::jlimit (-24.0, 24.0, (double) anchor.tilt);
                registerDb[a] = juce::jlimit (-48.0, 48.0, (double) anchor.db);
            }
            stringDirty = true;
        }
        if (&body != bodyPart || body.revision != bodyRevision)
        {
            bodyPart = &body;
            bodyRevision = body.revision;
            bodyModes = juce::jmin (maxBody, (int) body.modes.size());
            for (int j = 0; j < bodyModes; ++j)
            {
                const auto& mode = body.modes[(size_t) j];
                bodyHzIn[j] = mode.freq;
                bodyDbIn[j] = mode.db;
                bodyRingIn[j] = juce::jmax (1.0e-3f, mode.ring);
            }
            bodyFixed = body.fixedPitch;
            bodyLevelDb = body.levelDb;
            pickEcoBody (bodyHzIn, bodyDbIn, bodyRingIn, bodyModes, ecoIndex, ecoGain);
            bodyDirty = true;
            pairsDirty = true;
        }
    }

    // K2: the second exciter and body by their choice indices
    // (oscN_me_exciter_b, _me_body_b) and the two morphs, 0..1
    // (oscN_me_exc_morph, _me_morph). At 0 the B part is not played.
    void setMorph (int exciterBIndex, float exciterMorph, int bodyBIndex, float bodyMorph)
    {
        setMorph (ModalEngineParts::exciter (exciterBIndex), exciterMorph, ModalEngineParts::body (bodyBIndex), bodyMorph);
    }

    void setMorph (const ModalPart& exciterB, float exciterMorph, const ModalPart& bodyB, float bodyMorph)
    {
        if (&exciterB != excB.part || exciterB.revision != excB.revision)
        {
            const auto swapped = ! silent && (exciterB.type != excB.type || exciterB.values != excB.values);
            excB.part = &exciterB;
            excB.revision = exciterB.revision;
            excB.type = exciterB.type;
            excB.values = exciterB.values;
            if (swapped)
                restartIdle (excB);
        }
        if (&bodyB != bodyBPart || bodyB.revision != bodyBRevision)
        {
            bodyBPart = &bodyB;
            bodyBRevision = bodyB.revision;
            bodyBModes = juce::jmin (maxBody, (int) bodyB.modes.size());
            for (int j = 0; j < bodyBModes; ++j)
            {
                const auto& mode = bodyB.modes[(size_t) j];
                bodyBHzIn[j] = mode.freq;
                bodyBDbIn[j] = mode.db;
                bodyBRingIn[j] = juce::jmax (1.0e-3f, mode.ring);
            }
            bodyBFixed = bodyB.fixedPitch;
            bodyBLevelDb = bodyB.levelDb;
            auto aloneGain = 1.0f;   // (B's never plays alone: buildPairs works out its gain)
            pickEcoBody (bodyBHzIn, bodyBDbIn, bodyBRingIn, bodyBModes, ecoIndexB, aloneGain);
            pairsDirty = true;
            if (bodyMorphNow > 0.0f)
                bodyDirty = true;
        }
        excMorphTarget = std::isfinite (exciterMorph) ? juce::jlimit (0.0f, 1.0f, exciterMorph) : 0.0f;
        bodyMorphTarget = std::isfinite (bodyMorph) ? juce::jlimit (0.0f, 1.0f, bodyMorph) : 0.0f;
    }

    void setParams (float decay, float damping, float stiffness, float position, float pressure, float speed,
                    float damper, float hammer, float buzz, bool eco)
    {
        const auto ringScale = std::exp2 ((juce::jlimit (0.0f, 1.0f, decay) - 0.75f) * 5.0f);
        const auto dampScale = std::exp2 ((juce::jlimit (0.0f, 1.0f, damping) - 0.35f) * 5.0f);
        const auto stretch = 1.0e-3f * juce::jlimit (0.0f, 1.0f, stiffness) * juce::jlimit (0.0f, 1.0f, stiffness);
        // (POSITION: 0.11 of the string at 0, the middle at 1, with nothing
        // between. It was 0.11 at 0 but 0.04 just over it, with the knob's
        // first fifth dead at 0.04: its first touch jumped.)
        const auto at = 0.11f + 0.78f * juce::jlimit (0.0f, 0.5f, position);
        const auto damperNow = juce::jlimit (0.0f, 1.0f, damper);
        if (ringScale != ringFactor || dampScale != dampFactor || stretch != stretchB || at != exciteAt || eco != ecoOn
            || damperNow != damperAmount)
        {
            ringFactor = ringScale;
            dampFactor = dampScale;
            stretchB = stretch;
            exciteAt = at;
            damperAmount = damperNow;
            updateHowlRelease();
            if (eco != ecoOn)
            {
                bodyDirty = pairsDirty = true;
                // (Eco's set of body modes is another, MORPH's slots too: they start still)
                std::fill (std::begin (by1), std::end (by1), 0.0f), std::fill (std::begin (by2), std::end (by2), 0.0f);
                std::fill (std::begin (bx1), std::end (bx1), 0.0f), std::fill (std::begin (bx2), std::end (bx2), 0.0f);
            }
            ecoOn = eco;
            stringDirty = true;
        }
        grip = juce::jlimit (0.0f, 1.0f, pressure);
        bowSpeed = 0.05f + 0.3f * juce::jlimit (0.0f, 1.0f, speed);
        hardness = juce::jlimit (0.0f, 1.0f, hammer);
        const auto b = juce::jlimit (0.0f, 1.0f, buzz);
        if (b != buzzAmount)
        {
            buzzAmount = b;
            buzzGain = buzzTop * b * b;
        }
    }

    // SIZE and SCALE as factors (1: as the parts are written).
    void setShape (float size, float scale)
    {
        size = juce::jlimit (0.1f, 10.0f, size);
        scale = juce::jlimit (0.1f, 10.0f, scale);
        if (size != bodySize)
        {
            bodySize = size;
            bodyDirty = true;
        }
        if (scale != stringScale)
        {
            stringScale = scale;
            stringDirty = true;
        }
    }

    void trigger (float velocity, float randomUnit)
    {
        velocityLevel = juce::jlimit (0.0f, 1.0f, velocity);
        excA.seed = (std::uint32_t) (randomUnit * 4294967040.0f) | 1u;
        excB.seed = (excA.seed * 2654435761u) | 1u;   // (B's own noise)
        // (A note struck again while it rings keeps its string and body moving,
        // as a real one does: the new strike adds to them. It used to zero them,
        // and the room's tail, a click on every fast repeat. Another pitch on a
        // ringing voice still starts the string still; the room always rings on.)
        const auto restrike = ! silent && frequency == noteHz;
        noteHz = frequency;
        releasedAt = -1;
        elapsed = 0;
        // (A new note starts at its own morphs, not gliding from the last one's.)
        excMorphNow = excMorphTarget;
        bodyMorphNow = bodyMorphTarget;
        updateMorphState();
        if (silent)
            clearMotion();
        else if (! restrike)
            clearString();
        howlRef = 0.0f;
        howlFade = 1.0f;
        stringDirty = bodyDirty = true;
        updateString();
        updateBody();
        silent = false;
        untilBlock = 0;
        // (K6: the floor the quiet modes are skipped under is -90 dB of the note's loudest, from an
        // energy of 1e-10 (about -104 dBFS out): it started at 1e-6, over most notes' own energy, so a
        // soft note's partials stopped at about -64 dBFS, 20 dB into a pianissimo piano note's decay.)
        peakOut = 1.0e-10f;
        liveModes = modes;
        startExciter (excA);
        startExciter (excB);
        if (excA.type == ModalPart::Exciter::pluck)
            pluck (excA, twoExciters ? excMixA : 1.0f);
        if (twoExciters && excB.type == ModalPart::Exciter::pluck)
            pluck (excB, excMixB);
    }

    float process (float expression, bool noteHeld, float input = 0.0f)
    {
        if (stage == Stage::body || stage == Stage::room)
            return processStage (noteHeld, input);
        if (silent)
            return 0.0f;
        if (! noteHeld && releasedAt < 0)
        {
            releasedAt = elapsed;
            stringDirty = true;   // (the damper's and the lifted bow's losses)
        }
        if (untilBlock == 0)
            nextBlock (noteHeld);
        --untilBlock;
        ++elapsed;
        auto sound = twoExciters ? (buzzOn ? step<true, true> (expression, noteHeld) : step<false, true> (expression, noteHeld))
                                 : (buzzOn ? step<true, false> (expression, noteHeld) : step<false, false> (expression, noteHeld));
        if (stage == Stage::string)
            return std::isfinite (sound) ? sound : (clearMotion(), 0.0f);
        if (! std::isfinite (sound))
        {
            // (A runaway past what floats hold: start the voice's motion over.)
            clearMotion();
            return 0.0f;
        }
        // The safety limit: clean up to softFrom (well over the engine's
        // normal level), then a tanh knee toward softTop.
        const auto magnitude = std::abs (sound);
        if (magnitude > softFrom)
            sound = std::copysign (softFrom + (softTop - softFrom) * std::tanh ((magnitude - softFrom) / (softTop - softFrom)), sound);
        return sound;
    }

    bool isSilent() const noexcept { return silent; }

    // ilanaModule's split Modal Engine: one engine per stage, each set as the
    // whole one (same parts and knobs), so the chain of three plays the same
    // as the engine alone. full plays everything; string gives the bridge
    // (times the output gain; with BUZZ it still runs its body for the
    // string to feel); body takes that bridge as `input` and gives the body
    // and the high-pass; room takes that and adds the room and the safety
    // limit. Body and room never go silent by themselves (their host ends them).
    enum class Stage { full, string, body, room };
    void setStage (Stage s) noexcept { stage = s; }
    Stage getStage() const noexcept { return stage; }
    int modeCount() const noexcept { return modes; }        // (tests)
    float modeFrequency (int n) const noexcept { return modeHz[juce::jlimit (0, maxModes - 1, n)]; }   // (tests: a string mode's Hz as played)
    int bodyCount() const noexcept { return bodyActive; }   // (tests)
    bool morphingBody() const noexcept { return bodySlots; }   // (tests: the body plays the morph's slots)
    bool playingTwoExciters() const noexcept { return twoExciters; }   // (tests)

private:
    // One exciter's state: K2 runs two side by side (A, and B under EXC MORPH).
    struct Drive
    {
        const ModalPart* part = nullptr;   // (compared, never read after setParts: an edited part may be gone)
        std::uint32_t revision = 0;
        ModalPart::Exciter type = ModalPart::Exciter::bow;
        std::array<float, ModalPart::exciterValues> values {};
        float envelope = 0.0f, swell = 0.0f, liftSpeed = 0.0f, biteEnvelope = 1.0f;
        float breathLow = 0.0f, breathHigh = 0.0f, breathLast = 0.0f;
        float turbulence = 0.0f, turbulenceIn = 0.0f;
        int contactAt = 0, contactLength = 2, bounceAt = -1;
        float contactSharp = 2.0f, contactForce = 0.0f;
        std::uint32_t seed = 1u;

        bool sustained() const noexcept { return type == ModalPart::Exciter::bow || type == ModalPart::Exciter::breath; }
    };

    // An exciter's force on the string this sample.
    float driveForce (Drive& d, float pointVelocity, float expression, bool noteHeld)
    {
        switch (d.type)
        {
            case ModalPart::Exciter::bow:    return bowForce (d, pointVelocity, expression, noteHeld);
            case ModalPart::Exciter::breath: return breathForce (d, expression, noteHeld) * pushedGain;
            case ModalPart::Exciter::hammer:
            case ModalPart::Exciter::mallet: return strikeForce (d) * pushedGain;
            case ModalPart::Exciter::pluck:  break;
        }
        return 0.0f;
    }

    // The strike's pulse: a hammer's felt is slower and rounder, a mallet's
    // short and sharp; both shorter and sharper struck harder. (Pluck: no
    // pulse; the modes start from the finger's triangle.)
    void startExciter (Drive& d)
    {
        d.envelope = 0.0f;
        d.swell = 0.0f;
        d.liftSpeed = 0.0f;
        d.biteEnvelope = 1.0f;
        d.turbulence = d.turbulenceIn = 0.0f;
        d.breathLow = d.breathHigh = d.breathLast = 0.0f;
        d.contactAt = 0;
        const auto mallet = d.type == ModalPart::Exciter::mallet;
        const auto hard = hardness;
        // (Shorter up the keyboard, as a piano's hammers are: x0.4 at C6, x2 at C2.)
        const auto contact = (double) d.values[ModalEngineParts::contactMs] * 1.0e-3
                             * (1.3 - 0.6 * velocityLevel) * (1.6 - 1.2 * hard)
                             * juce::jlimit (0.3, 2.0, std::pow (referenceHz / juce::jmax (20.0, frequency), 0.75));
        d.contactLength = juce::jmax (4, (int) (contact * sampleRate));   // (2 samples was one of force: sin (0) is 0)
        d.contactSharp = (mallet ? 2.0f : 1.0f) + 2.0f * hard + 1.5f * velocityLevel;
        // (Its push, the pulse's sum, is set by velocity, not by how long it
        // lasts: a shorter contact is brighter, not louder. The mean of
        // sin ^ p over the contact is about sqrt (2 / (pi (p + 0.5))).)
        const auto mean = std::sqrt (2.0f / (juce::MathConstants<float>::pi * (d.contactSharp + 0.5f)));
        d.contactForce = d.values[ModalEngineParts::force] * std::pow (velocityLevel, 1.0f + 0.5f * hard)
                         * strikeNorm / ((float) referenceHz * (float) d.contactLength * mean);
        d.bounceAt = mallet && d.values[ModalEngineParts::bounce] > 0.0f ? d.contactLength * 3 : -1;
        if (d.values[ModalEngineParts::dynamics] > 0.0f)   // (K6: the fitted hammers' wider velocity range)
            d.contactForce *= std::pow (velocityLevel, d.values[ModalEngineParts::dynamics]);
    }

    // An exciter swapped in mid-note (a new part under a held or ringing
    // note): its pulse worked out again for the new part but already over,
    // so a strike doesn't fire late (it used to: a 2-sample click with the
    // last part's force); a bow or breath sets on from where it is.
    void restartIdle (Drive& d)
    {
        const auto envelope = d.envelope, swell = d.swell, lift = d.liftSpeed;
        startExciter (d);
        d.envelope = envelope;
        d.swell = swell;
        d.liftSpeed = lift;
        d.biteEnvelope = 0.0f;
        d.contactAt = 1 << 30;
    }

    // Whether the morphs play their B side (at 0 they cost nothing) and the
    // exciters' shares.
    void updateMorphState() noexcept
    {
        twoExciters = excMorphNow > 0.0f && excB.part != nullptr && excB.part != excA.part;
        excMixA = 1.0f - excMorphNow;
        excMixB = excMorphNow;
    }

    bool bodyMorphWanted() const noexcept
    {
        return bodyMorphNow > 0.0f && bodyBPart != nullptr && bodyBPart != bodyPart;
    }

    template <bool buzz, bool two>
    float step (float expression, bool noteHeld)
    {
        // The modes' next state without the exciter, and their velocity at
        // the exciter's point.
        float next[maxModes];
        auto pointVelocity = 0.0f;
        const auto live = liveModes;
        for (int n = 0; n < live; ++n)
        {
            next[n] = turn[n] * q[n] - fall[n] * qp[n];
            pointVelocity += shape[n] * (next[n] - qp[n]);
        }
        if constexpr (buzz)
        {
            // (BUZZ: the body's motion moves the bridge; each mode feels it
            // by its slope there. buzzNow is BUZZ's gain held to the howl's
            // level (nextBlock); the tanh is only a last guard, far over it.)
            const auto moved = buzzNow * buzzCap * std::tanh (bodyMotion * (1.0f / buzzCap));
            for (int n = 0; n < live; ++n)
                next[n] += moved * out[n];
        }
        pointVelocity *= halfRate;

        auto force = driveForce (excA, pointVelocity, expression, noteHeld);
        if constexpr (two)
            force = force * excMixA + driveForce (excB, pointVelocity, expression, noteHeld) * excMixB;

        auto bridge = 0.0f;
        for (int n = 0; n < live; ++n)
        {
            const auto value = next[n] + push[n] * force;
            qp[n] = q[n];
            q[n] = value;
            bridge += out[n] * value;
        }
        if (burstLevel > 0.0f)
            bridge += burst();

        // The body: every resonator driven by the bridge, summed, and the
        // bridge straight through under them.
        auto body = 0.0f;
        const auto bodies = buzz || stage != Stage::string ? bodyActive : 0;   // (the string stage needs its body only for BUZZ)
        for (int j = 0; j < bodies; ++j)
        {
            const auto y = bodyB0[j] * (bridge - bx2[j]) - bodyA1[j] * by1[j] - bodyA2[j] * by2[j];
            bx2[j] = bx1[j];
            bx1[j] = bridge;
            by2[j] = by1[j];
            by1[j] = y;
            body += bodyGain[j] * y;
        }
        if constexpr (buzz)
        {
            bodyMotion = body;
            bodySquares += body * body;
        }
        if (stage == Stage::string)
            return bridge * outputGain;
        return bodyAndRoom (body, bridge);
    }

    // The split stages (Stage::body and Stage::room) on one sample.
    float processStage (bool noteHeld, float input)
    {
        if (untilBlock == 0)
            nextBlock (noteHeld);
        --untilBlock;
        ++elapsed;
        if (stage == Stage::room)
        {
            auto sound = roomOn (input);
            if (! std::isfinite (sound)) { clearMotion(); return 0.0f; }
            const auto magnitude = std::abs (sound);
            if (magnitude > softFrom)
                sound = std::copysign (softFrom + (softTop - softFrom) * std::tanh ((magnitude - softFrom) / (softTop - softFrom)), sound);
            return sound;
        }
        const auto bridge = input * (1.0f / outputGain);
        auto body = 0.0f;
        for (int j = 0; j < bodyActive; ++j)
        {
            const auto y = bodyB0[j] * (bridge - bx2[j]) - bodyA1[j] * by1[j] - bodyA2[j] * by2[j];
            bx2[j] = bx1[j];
            bx1[j] = bridge;
            by2[j] = by1[j];
            by1[j] = y;
            body += bodyGain[j] * y;
        }
        const auto sound = highPass ((body + bodyDirect * bridge) * outputGain);
        if (! std::isfinite (sound)) { clearMotion(); return 0.0f; }
        return sound;
    }

    float highPass (float sound)
    {
        const auto high = hpB0 * (sound - 2.0f * hx1 + hx2) - hpA1 * hy1 - hpA2 * hy2;
        hx2 = hx1;
        hx1 = sound;
        hy2 = hy1;
        hy1 = high;
        return high;
    }

    float roomOn (float sound)
    {
        float* line = roomBuffer.data();
        auto sum = 0.0f;
        for (int r = 0; r < roomLines; ++r)
        {
            roomLow[r] = roomFeed[r] * line[roomStart[r] + roomAt[r]] + roomPole[r] * roomLow[r];
            sum += roomLow[r];
        }
        sum *= 2.0f / (float) roomLines;
        for (int r = 0; r < roomLines; ++r)
        {
            line[roomStart[r] + roomAt[r]] = roomLow[r] - sum + ((r & 1) != 0 ? -sound : sound);
            if (++roomAt[r] == roomLength[r])
                roomAt[r] = 0;
        }
        return sound + roomReturn * (roomLow[0] - roomLow[1] + roomLow[2] - roomLow[3]);
    }

    // The whole engine's tail: body over the bridge, the high-pass, the room.
    float bodyAndRoom (float body, float bridge)
    {
        auto sound = (body + bodyDirect * bridge) * outputGain;

        // Under the note: a bowed or blown string pushes its modes off
        // centre (no sound, a slow drift); a two-pole high-pass takes it.
        sound = highPass (sound);

        // The room: four delay lines mixed by a Householder matrix, each
        // through a one-pole low-pass (the low end rings longer).
        return roomOn (sound);
    }

    // The bow (Modal Bowed's): it sets on over a few ms and its speed swells
    // over swellSeconds; the STK bow table gives the friction from the
    // difference of the bow's speed and the string's at the bow. Let go,
    // its pressure eases while it keeps its speed (it doesn't brake the string).
    float bowForce (Drive& d, float stringVelocity, float expression, bool noteHeld)
    {
        d.envelope += ((noteHeld ? 1.0f : 0.0f) - d.envelope) * (noteHeld ? attackCoefficient : releaseCoefficient);
        d.swell += ((noteHeld ? 1.0f : 0.0f) - d.swell) * swellCoefficient;
        d.biteEnvelope *= biteFall;
        if (d.envelope <= 1.0e-5f)
            return 0.0f;
        const auto stroke = d.envelope * (1.0f - swellDepth + swellDepth * d.swell);
        if (noteHeld)
            d.liftSpeed = stroke;
        d.seed = d.seed * 1664525u + 1013904223u;
        const auto rosin = (float) (d.seed >> 8) * (2.0f / 16777216.0f) - 1.0f;
        const auto bite = 1.0f + 0.6f * velocityLevel * d.biteEnvelope;
        const auto bow = bowSpeed * d.liftSpeed * bite * (1.0f + rosin * rosinJitter * d.values[ModalEngineParts::noise]);
        const auto pressure = juce::jlimit (0.0f, 1.0f, grip + expression * 0.75f);
        const auto difference = bow - stringVelocity;
        const auto slope = 5.0f - 4.0f * pressure;
        const auto x = std::abs (difference * slope) + 0.75f;
        const auto x2 = x * x;
        const auto table = juce::jmin (1.0f, 1.0f / (x2 * x2));   // ((|d s| + 0.75) ^ -4, as std::pow did)
        return difference * table * d.values[ModalEngineParts::force] * d.envelope;
    }

    // The breath: white noise, band-limited (one-pole low-pass at breathLowHz,
    // one-pole high-pass at breathHighHz), its level GRIP (aftertouch adds)
    // and a slow turbulence on it, while held; eased off once let go.
    float breathForce (Drive& d, float expression, bool noteHeld)
    {
        d.envelope += ((noteHeld ? 1.0f : 0.0f) - d.envelope) * (noteHeld ? breathAttack : releaseCoefficient);
        if (d.envelope <= 1.0e-5f)
            return 0.0f;
        d.seed = d.seed * 1664525u + 1013904223u;
        const auto white = (float) (d.seed >> 8) * (2.0f / 16777216.0f) - 1.0f;
        d.breathLow += (white - d.breathLow) * breathLowCoefficient;
        d.breathHigh = breathHighPole * (d.breathHigh + d.breathLow - d.breathLast);
        d.breathLast = d.breathLow;
        const auto pressure = juce::jlimit (0.0f, 1.0f, grip + expression * 0.75f);
        const auto level = pressure * pressure * (1.0f + d.turbulence) * (0.5f + 0.5f * velocityLevel);
        return d.breathHigh * level * d.envelope * d.values[ModalEngineParts::force] * breathRate;
    }

    // The breath's turbulence: low-passed noise at the block rate.
    void breathTurbulence (Drive& d)
    {
        d.seed = d.seed * 1664525u + 1013904223u;
        const auto white = (float) (d.seed >> 8) * (2.0f / 16777216.0f) - 1.0f;
        d.turbulenceIn += (white - d.turbulenceIn) * turbulencePole;
        d.turbulence = juce::jlimit (-0.9f, 0.9f, d.turbulenceIn * d.values[ModalEngineParts::noise] * 6.0f);
    }

    // A strike: sin^sharp over the contact, and a mallet's bounce (a
    // third as long, bounce as strong) two contacts later.
    float strikeForce (Drive& d)
    {
        const auto at = d.contactAt++;
        if (at < d.contactLength)
            return d.contactForce * std::pow (std::sin (juce::MathConstants<float>::pi * (float) at / (float) d.contactLength), d.contactSharp);
        if (d.bounceAt >= 0 && at >= d.bounceAt)
        {
            const auto into = at - d.bounceAt;
            const auto length = juce::jmax (2, d.contactLength / 3);
            if (into < length)
                return d.contactForce * d.values[ModalEngineParts::bounce]
                       * std::pow (std::sin (juce::MathConstants<float>::pi * (float) into / (float) length), d.contactSharp);
        }
        return 0.0f;
    }

    // A mode's energy at the bridge (its amplitude squared, out of its last two states).
    float modeEnergy (int n) const noexcept
    {
        return (q[n] * q[n] + qp[n] * qp[n] - turn[n] * q[n] * qp[n]) * out[n] * out[n] * invSinSquared[n];
    }

    static bool strikeOver (const Drive& d) noexcept
    {
        return d.contactAt >= (d.bounceAt >= 0 ? d.bounceAt + d.contactLength : d.contactLength);
    }

    // Whether an exciter still drives the string (a bow or breath while its
    // envelope is up, a strike until its pulse and bounce are over).
    static bool isDriving (const Drive& d) noexcept
    {
        return d.sustained() ? d.envelope > 1.0e-5f : ! strikeOver (d);
    }

    // A finger's pluck at the exciter's point: the triangle's modal
    // amplitudes (Modal Bowed's PIZZ), louder with velocity, darker for a
    // soft HAMMER (6 dB an octave over pluckCorner).
    // (EXC MORPH: each plucking exciter adds its share; the motion starts at 0.)
    void pluck (const Drive& d, float share)
    {
        const auto x = juce::jmax (0.08f, exciteAt * 1.6f);
        auto corner = pluckCorner * std::exp2 ((hardness - 0.5f) * 6.0f);
        if (d.values[ModalEngineParts::brightness] != 0.0f)   // (brighter plucked harder)
            corner *= std::exp2 (d.values[ModalEngineParts::brightness] * 2.0f * (velocityLevel - 0.5f));
        auto scale = d.values[ModalEngineParts::force] * pluckLevel / (juce::MathConstants<float>::twoPi * (float) juce::jmax (20.0, frequency));
        if (d.values[ModalEngineParts::dynamics] > 0.0f)   // (K6: the fitted plucks' wider velocity range)
            scale *= std::pow (velocityLevel, d.values[ModalEngineParts::dynamics]);
        if (d.values[ModalEngineParts::noise] > 0.0f)
        {
            // The pluck's burst: its level at the reference pitch's (so it doesn't
            // follow the string's 1 / f), its decay and colour from the part.
            const auto atReference = d.values[ModalEngineParts::force] * pluckLevel / (juce::MathConstants<float>::twoPi * (float) referenceHz)
                                     * (d.values[ModalEngineParts::dynamics] > 0.0f ? std::pow (velocityLevel, d.values[ModalEngineParts::dynamics]) : 1.0f);
            burstLevel += burstNorm * d.values[ModalEngineParts::noise] * (0.4f + 0.6f * velocityLevel) * atReference * share;
            const auto ms = juce::jmax (0.2f, d.values[ModalEngineParts::contactMs]);
            burstFall = (float) std::exp (-1.0 / (ms * 1.0e-3 * sampleRate));
            const auto colourHz = juce::jmin (0.45 * sampleRate, 400.0 * std::exp2 (5.5 * juce::jlimit (0.0f, 1.0f, d.values[ModalEngineParts::bounce])));
            burstPole = (float) std::exp (-juce::MathConstants<double>::twoPi * colourHz / sampleRate);
            burstSeed = d.seed ^ 0x9e3779b9u;
        }
        for (int n = 0; n < modes; ++n)
        {
            const auto k = (float) (n + 1);
            const auto triangle = 2.0f * std::sin (k * juce::MathConstants<float>::pi * x)
                                  / (k * k * juce::MathConstants<float>::pi * juce::MathConstants<float>::pi * x * (1.0f - x));
            const auto bright = 1.0f / std::sqrt (1.0f + modeHz[n] * modeHz[n] / (corner * corner));
            q[n] = qp[n] = q[n] + (0.4f + 0.6f * velocityLevel) * triangle * bright * scale * share;
        }
    }

    // The pluck's burst, one sample: white noise through a one-pole low-pass,
    // falling away (ended once it is far under the string).
    float burst() noexcept
    {
        burstSeed = burstSeed * 1664525u + 1013904223u;
        const auto white = (float) (burstSeed >> 8) * (2.0f / 16777216.0f) - 1.0f;
        burstLow = white + burstPole * (burstLow - white);
        const auto sample = burstLevel * burstLow * burstRate;
        burstLevel *= burstFall;
        if (burstLevel < 1.0e-9f)
            burstLevel = 0.0f;
        return sample;
    }

    void nextBlock (bool noteHeld)
    {
        untilBlock = blockSize;
        // The morphs glide toward their targets (about morphGlideSeconds), the
        // body's coefficients following each block while it moves.
        if (bodyMorphNow != bodyMorphTarget)
        {
            bodyMorphNow += (bodyMorphTarget - bodyMorphNow) * morphGlide;
            if (std::abs (bodyMorphTarget - bodyMorphNow) < 1.0e-4f)
                bodyMorphNow = bodyMorphTarget;
            if (bodyMorphWanted() || bodySlots)
                bodyDirty = true;
        }
        else if (bodySlots != bodyMorphWanted())
            bodyDirty = true;   // (a part changed under a still MORPH)
        if (excMorphNow != excMorphTarget)
        {
            excMorphNow += (excMorphTarget - excMorphNow) * morphGlide;
            if (std::abs (excMorphTarget - excMorphNow) < 1.0e-4f)
                excMorphNow = excMorphTarget;
        }
        {
            const auto wasTwo = twoExciters;
            updateMorphState();
            if (twoExciters != wasTwo && releasedAt >= 0)
                stringDirty = true;   // (the lifted bow's or breath's loss)
            // (B idle: its strike's clock keeps time, so a later EXC MORPH
            // does not strike late.)
            if (! twoExciters)
                excB.contactAt = (int) juce::jmin (elapsed, (long long) (1 << 30));
        }
        if (stringDirty)
            updateString();
        if (bodyDirty)
            updateBody();
        updateHowl (noteHeld);
        // (The breath's turbulence: low-passed noise at the block rate.)
        if (excA.type == ModalPart::Exciter::breath)
            breathTurbulence (excA);
        if (twoExciters && excB.type == ModalPart::Exciter::breath)
            breathTurbulence (excB);
        // Tiny states to zero (no denormals in a long tail).
        for (int n = 0; n < modes; ++n)
            if (std::abs (q[n]) < 1.0e-18f && std::abs (qp[n]) < 1.0e-18f)
                q[n] = qp[n] = 0.0f;
        for (int j = 0; j < bodyActive; ++j)
            if (std::abs (by1[j]) < 1.0e-18f && std::abs (by2[j]) < 1.0e-18f)
                by1[j] = by2[j] = bx1[j] = bx2[j] = 0.0f;
        for (int r = 0; r < roomLines; ++r)
            if (std::abs (roomLow[r]) < 1.0e-18f)
                roomLow[r] = 0.0f;
        // Once nothing drives the string, its modes that have died away (under
        // -90 dB of the loudest the note has been) are skipped, from the top.
        // (Under EXC MORPH an exciter with no share no longer drives: at 1, B's K1 note.)
        const auto driven = buzzOn || (twoExciters ? (excMixA > 0.0f && isDriving (excA)) || isDriving (excB) : isDriving (excA));
        auto loudest = 0.0f;
        for (int n = 0; n < liveModes; ++n)
            loudest = juce::jmax (loudest, modeEnergy (n));
        peakOut = juce::jmax (peakOut, loudest);
        if (! driven)
        {
            const auto floor = peakOut * 1.0e-9f;   // (-90 dB in energy)
            while (liveModes > 0)
            {
                const auto n = liveModes - 1;
                if (modeEnergy (n) > floor)
                    break;
                q[n] = qp[n] = 0.0f;
                --liveModes;
            }
        }
        else
            liveModes = modes;
        // Silent once let go, the exciter done and the string, body and room died away.
        if (! noteHeld && ! driven && liveModes == 0)
        {
            auto body = 0.0f, room = 0.0f;
            for (int j = 0; j < bodyActive; ++j)
                body += (std::abs (by1[j]) + std::abs (by2[j])) * bodyGain[j];
            for (int r = 0; r < roomLines; ++r)
                room += std::abs (roomLow[r]);
            if (body * outputGain + room * roomReturn < 3.0e-5f)
                silent = true;
        }
    }

    // HOWL (BUZZ): the body's motion fed back into the string. Past a point
    // the loop gains more than the string loses and the note runs away. It
    // used to run until the output's safety limit clipped it, a square-ish
    // drone at +12 dB that went on after the key was let go (2026-12-10,
    // ilana: "howl just turns the synth into a saw wave"). Now the loop's
    // gain is held back once the body's level passes the howl's ceiling (a
    // few dB over the note's own attack, kept between howlFloor and
    // howlTop), so a runaway settles there as a ringing mode, not a clipped
    // wave; and once let go the loop fades (faster with more DAMPER), so
    // the note ends.
    void updateHowl (bool noteHeld)
    {
        const auto rms = std::sqrt (bodySquares * (1.0f / (float) blockSize));
        bodySquares = 0.0f;
        if (noteHeld)
            howlFade = 1.0f;
        else
            howlFade *= howlReleaseFall;
        buzzOn = buzzGain > 0.0f && bodyActive > 0 && howlFade > 1.0e-3f;
        if (! buzzOn)
        {
            bodyMotion = 0.0f;
            bodyLevel = 0.0f;
            buzzNow = 0.0f;
            return;
        }
        if (elapsed <= howlListen)
            howlRef = juce::jmax (howlRef, rms);
        bodyLevel += (rms - bodyLevel) * (rms > bodyLevel ? howlRise : howlFall);
        const auto ceiling = juce::jlimit (howlFloor, howlTop, howlRef * howlOver) / outputGain;
        const auto r = bodyLevel / ceiling;
        const auto r2 = r * r, r4 = r2 * r2;
        buzzNow = buzzGain * howlFade / (1.0f + r4 * r4);
        buzzCap = 4.0f * ceiling;
    }

    // Let go, the howl's loop fades in 1.5 s at DAMPER 0, 0.1 s at 1 (to -60 dB).
    void updateHowlRelease() noexcept
    {
        const auto seconds = 1.5 - 1.4 * (double) damperAmount;
        howlReleaseFall = (float) std::exp (-6.9077553 * (double) blockSize / (seconds * sampleRate));
    }

    void updateString()
    {
        stringDirty = false;
        const auto k = 1.0 / sampleRate;
        halfRate = (float) (0.5 * sampleRate);
        const auto top = sampleRate * 0.45;
        const auto cap = ecoOn ? maxModes / 2 : maxModes;
        const auto scale = (double) stringScale;
        const auto b = (double) stretchB / (scale * scale * scale);
        // Let go: the damper's loss (up to damperDb a second), and a bowed or
        // blown string's fade once the bow or breath lifts.
        auto releaseDb = 0.0;
        if (releasedAt >= 0)
            releaseDb = damperDb * (double) damperAmount
                        + ((excA.sustained() && (! twoExciters || excMixA > 0.0f)) || (twoExciters && excB.sustained()) ? liftDb : 0.0);
        const auto releaseLoss = releaseDb * 0.1151292546;
        const auto dampLoss = (double) dampLossHigh * (double) dampFactor / scale;
        // K6: a part's registers add their B (as STIFF's, SCALE thinning it the
        // same way; the first mode kept at pitch) and scale its ring times.
        auto registerStretch = 0.0, registerTune = 1.0, registerRing = 1.0, registerDampLoss = dampLoss, registerTiltDb = 0.0, registerLevelDb = 0.0;
        if (registerCount > 0)
        {
            const auto anchor = registerAt (std::log (frequency));
            registerStretch = anchor.b / (scale * scale * scale);
            registerTune = 1.0 / std::sqrt (1.0 + b + registerStretch);
            registerRing = std::exp (anchor.lnRing);
            registerDampLoss = dampLoss * anchor.damp;
            registerTiltDb = anchor.tilt;
            registerLevelDb = anchor.db;
        }
        auto count = 0;
        auto shapeSum = 0.0;
        for (int n = 0; n < juce::jmin (cap, stringCount); ++n)
        {
            const auto ratio = (double) stringRatio[n];
            auto hz = stringFixed ? ratio : ratio * frequency;
            if (registerCount > 0)
                hz *= std::sqrt (1.0 + (b + registerStretch) * ratio * ratio) * registerTune;
            else
                hz *= std::sqrt ((1.0 + b * ratio * ratio) / (1.0 + b));
            if (hz >= top)
                break;
            auto t60 = (double) stringRing[n] * (double) ringFactor * scale;
            auto sigma = 0.0;
            if (registerCount > 0)
                sigma = juce::jmin (6.907755 / (t60 * registerRing) + registerDampLoss * hz * hz + releaseLoss, sampleRate);
            else
                sigma = juce::jmin (6.907755 / t60 + dampLoss * hz * hz + releaseLoss, sampleRate);
            const auto decay = std::exp (-sigma * k);
            const auto w = juce::MathConstants<double>::twoPi * hz * k;
            turn[n] = (float) (2.0 * decay * std::cos (w));
            fall[n] = (float) (decay * decay);
            modeHz[n] = (float) hz;
            const auto sine = std::sin (w);
            invSinSquared[n] = (float) (1.0 / juce::jmax (1.0e-9, sine * sine));
            const auto index = (double) (n + 1);
            shape[n] = (float) std::sin (index * juce::MathConstants<double>::pi * (double) exciteAt);
            shapeSum += (double) shape[n] * shape[n];
            // (The bridge's share: the mode's slope there, its Hz over topHz (on a
            // harmonic string Modal Bowed's index over the mode count, without
            // that count's cap of 64, which lifted every note under 187 Hz), by
            // the part's gain. A struck mode's swing goes as 1 / Hz, so a
            // strike plays about as loud on every note and every part.)
            out[n] = (float) (hz / topHz) * stringGain[n];
            if (registerCount > 0 && (registerTiltDb != 0.0 || registerLevelDb != 0.0))
                out[n] *= (float) std::pow (10.0, (registerLevelDb + registerTiltDb * std::log2 ((double) n + 1.0)) / 20.0);
            ++count;
        }
        // Modes that come in mid-note (a part swap, a bend) start still.
        for (int n = modes; n < count; ++n)
            q[n] = qp[n] = 0.0f;
        modes = juce::jmax (1, count);
        if (count == 0)
            turn[0] = fall[0] = shape[0] = out[0] = 0.0f;
        liveModes = juce::jmin (liveModes, modes);
        // The force on mode n is 2 k phi_n (v_bow - v_string) table / sum phi^2
        // (the string's mass cancels between the bow's admittance and its push).
        const auto admittance = juce::jmax (1.0e-6, shapeSum);
        for (int n = 0; n < modes; ++n)
            push[n] = (float) (2.0 * k * (double) shape[n] / admittance);
        // (A force that is not worked out from the string's motion (a strike,
        // the breath) is undone from that sum: a string with fewer modes under
        // the top (a Bell, a Bar, a high note) would otherwise take it louder,
        // 12 dB for 16 modes against 64.)
        pushedGain = (float) (admittance / fullAdmittance);
        attackCoefficient = (float) (1.0 - std::exp (-1.0 / (attackSeconds * juce::jlimit (1.0, 2.5, 220.0 / frequency) * sampleRate)));
        releaseCoefficient = (float) (1.0 - std::exp (-1.0 / (releaseSeconds * sampleRate)));
        swellCoefficient = (float) (1.0 - std::exp (-1.0 / (swellSeconds * sampleRate)));
        breathAttack = (float) (1.0 - std::exp (-1.0 / (breathAttackSeconds * sampleRate)));
        biteFall = (float) std::exp (-1.0 / (0.08 * sampleRate));
        breathLowCoefficient = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * juce::jmin (breathLowHz, top) / sampleRate));
        breathHighPole = (float) std::exp (-juce::MathConstants<double>::twoPi * breathHighHz / sampleRate);
        turbulencePole = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * turbulenceHz * blockSize / sampleRate));
        // The high-pass under the note: half its pitch, 20-60 Hz.
        {
            const auto hz = juce::jlimit (20.0, 60.0, 0.5 * noteHz);
            const auto w0 = juce::MathConstants<double>::twoPi * hz / sampleRate;
            const auto alpha = std::sin (w0) / juce::MathConstants<double>::sqrt2;
            const auto cw = std::cos (w0);
            const auto a0 = 1.0 + alpha;
            hpB0 = (float) ((1.0 + cw) * 0.5 / a0);
            hpA1 = (float) (-2.0 * cw / a0);
            hpA2 = (float) ((1.0 - alpha) / a0);
        }
    }

    // K6: the registers' B, log ring scale and DAMP factor at a log Hz (linear between anchors, held past the ends).
    struct Register { double b = 0.0, lnRing = 0.0, damp = 1.0, tilt = 0.0, db = 0.0; };
    Register registerAt (double lnHz) const noexcept
    {
        if (registerCount == 1 || lnHz <= registerLnHz[0])
            return { registerB[0], registerLnRing[0], registerDamp[0], registerTilt[0], registerDb[0] };
        const auto last = registerCount - 1;
        if (lnHz >= registerLnHz[last])
            return { registerB[last], registerLnRing[last], registerDamp[last], registerTilt[last], registerDb[last] };
        auto i = 0;
        while (i < last - 1 && registerLnHz[i + 1] < lnHz)
            ++i;
        const auto span = registerLnHz[i + 1] - registerLnHz[i];
        const auto a = span > 1.0e-9 ? (lnHz - registerLnHz[i]) / span : 0.0;
        const auto mix = [a] (double x, double y) { return x + a * (y - x); };
        return { mix (registerB[i], registerB[i + 1]), mix (registerLnRing[i], registerLnRing[i + 1]), mix (registerDamp[i], registerDamp[i + 1]),
                 mix (registerTilt[i], registerTilt[i + 1]), mix (registerDb[i], registerDb[i + 1]) };
    }

    void updateBody()
    {
        bodyDirty = false;
        if (bodyMorphWanted())
        {
            updateMorphedBody();
            return;
        }
        bodySlots = false;   // (Back from the morph's slots: resonator k was slot k, so each mode keeps its motion.)
        const auto size = (double) bodySize;
        const auto count = ecoOn ? (bodyModes + 1) / 2 : bodyModes;
        auto loudest = -200.0;
        for (int j = 0; j < bodyModes; ++j)
            loudest = juce::jmax (loudest, (double) bodyDbIn[j]);
        const auto level = std::pow (10.0, (double) bodyLevelDb / 20.0);
        bodyDirect = bodyModes == 0 ? 1.0f : (float) (level * std::pow (10.0, (loudest + (double) ModalEngineParts::directDb) / 20.0));
        const auto modeLevel = ecoOn ? level * (double) ecoGain : level;
        // (Each mode keeps its own resonator, j, in or out of range: they used
        // to be packed, so a mode leaving the range mid-note (SIZE or the
        // note moving) handed every later resonator its neighbour's motion
        // under new coefficients, a click. One out of range rests silent.)
        auto active = 0;
        for (int k = 0; k < count; ++k)
        {
            // (Slot k plays mode j: all of them in order, or Eco's loudest half in order.)
            const auto j = ecoOn ? ecoIndex[k] : k;
            const auto hz = (bodyFixed ? (double) bodyHzIn[j] : (double) bodyHzIn[j] * frequency) / size;
            if (k >= bodyActive)
                bx1[k] = bx2[k] = by1[k] = by2[k] = 0.0f;
            if (hz >= sampleRate * 0.45 || hz < 10.0)
            {
                bodyB0[k] = bodyA1[k] = bodyA2[k] = bodyGain[k] = 0.0f;
                bx1[k] = bx2[k] = by1[k] = by2[k] = 0.0f;
                continue;
            }
            const auto width = 2.1988 / ((double) bodyRingIn[j] * size);   // (T60 to bandwidth: 6.9078 / pi)
            const auto r = std::exp (-juce::MathConstants<double>::pi * width / sampleRate);
            bodyB0[k] = (float) ((1.0 - r * r) * 0.5);
            bodyA1[k] = (float) (-2.0 * r * std::cos (juce::MathConstants<double>::twoPi * hz / sampleRate));
            bodyA2[k] = (float) (r * r);
            bodyGain[k] = (float) (modeLevel * std::pow (10.0, (double) bodyDbIn[j] / 20.0));
            active = k + 1;   // (one past the last mode in range: the ones over it cost nothing)
        }
        bodyActive = active;
    }

    // Eco's body: the loudest half of its modes by their power over a log
    // grid (a mode's dB, and its width over its Hz), kept in Hz order, and the
    // gain that brings that half's power to the whole body's. It used to be the
    // lower half, which dropped every high formant: a Cello body under Eco was
    // 7.5 dB quieter at C6, a Violin's 2.4. (Worked out when a part changes;
    // MORPH's body B has its own.)
    static void pickEcoBody (const float* hz, const float* db, const float* ring, int count, int* index, float& gain)
    {
        float weight[maxBody];
        int order[maxBody];
        auto total = 0.0;
        for (int j = 0; j < count; ++j)
        {
            weight[j] = modePower (hz[j], db[j], ring[j]);
            total += weight[j];
            order[j] = j;
        }
        const auto half = (count + 1) / 2;
        std::partial_sort (order, order + half, order + count, [&weight] (int a, int b) { return weight[a] > weight[b] || (weight[a] == weight[b] && a < b); });
        std::sort (order, order + half);
        auto kept = 0.0;
        for (int k = 0; k < half; ++k)
        {
            index[k] = order[k];
            kept += weight[order[k]];
        }
        gain = ecoGainFor (total, kept);
    }

    static float modePower (float hz, float db, float ring) { return std::pow (10.0f, db / 10.0f) / (ring * juce::jmax (10.0f, hz)); }
    static float ecoGainFor (double total, double played) { return played > 0.0 ? (float) juce::jlimit (1.0, 2.0, std::sqrt (total / played)) : 1.0f; }

    // A body's direct path under its modes (K1's: directDb under its loudest mode, by its level).
    static double directGain (const float* db, int count, float levelDb)
    {
        if (count == 0)
            return 1.0;
        auto loudest = -200.0;
        for (int j = 0; j < count; ++j)
            loudest = juce::jmax (loudest, (double) db[j]);
        return std::pow (10.0, (double) levelDb / 20.0) * std::pow (10.0, (loudest + (double) ModalEngineParts::directDb) / 20.0);
    }

    // MORPH's pairing (ModalMorph.h): each A mode with the nearest B mode in
    // log pitch, one to one, the closest pair first. The A modes are slots
    // 0..A-1 in order; the B modes left over follow. Under Eco only the pairs
    // with one of the loudest half of A's or B's modes play, A's first (it
    // was the lower half of each body: MORPH at 1 left a note up to 7.5 dB
    // down), and the gains bring each body back to its whole power.
    void buildPairs()
    {
        pairsDirty = false;
        for (int j = 0; j < bodyModes; ++j)
        {
            lnHzA[j] = std::log (bodyFixed ? (double) bodyHzIn[j] : (double) bodyHzIn[j] * frequency);
            lnRingA[j] = std::log ((double) bodyRingIn[j]);
        }
        for (int k = 0; k < bodyBModes; ++k)
        {
            lnHzB[k] = std::log (bodyBFixed ? (double) bodyBHzIn[k] : (double) bodyBHzIn[k] * frequency);
            lnRingB[k] = std::log ((double) bodyBRingIn[k]);
        }
        slotCount = ModalMorph::pairNearest<maxBody> (lnHzA, bodyModes, lnHzB, bodyBModes, slotA, slotB);
        slotGainA = slotGainB = 1.0f;
        auto countA = bodyModes;
        if (ecoOn)
        {
            bool keptA[maxBody] {}, keptB[maxBody] {};
            for (int k = 0; k < (bodyModes + 1) / 2; ++k)
                keptA[ecoIndex[k]] = true;
            for (int k = 0; k < (bodyBModes + 1) / 2; ++k)
                keptB[ecoIndexB[k]] = true;
            int pairA[maxSlots], pairB[maxSlots];
            std::copy_n (slotA, slotCount, pairA);
            std::copy_n (slotB, slotCount, pairB);
            auto totalA = 0.0, totalB = 0.0, playedA = 0.0, playedB = 0.0;
            auto slot = 0;
            for (const auto withA : { true, false })
            {
                for (int s = 0; s < slotCount; ++s)
                {
                    const auto a = pairA[s], b = pairB[s];
                    const auto isA = a >= 0 && keptA[a], plays = withA ? isA : ! isA && b >= 0 && keptB[b];
                    const auto powerA = a >= 0 ? (double) modePower (bodyHzIn[a], bodyDbIn[a], bodyRingIn[a]) : 0.0;
                    const auto powerB = b >= 0 ? (double) modePower (bodyBHzIn[b], bodyBDbIn[b], bodyBRingIn[b]) : 0.0;
                    if (withA)
                    {
                        totalA += powerA;
                        totalB += powerB;
                    }
                    if (! plays)
                        continue;
                    playedA += powerA;
                    playedB += powerB;
                    slotA[slot] = a;
                    slotB[slot] = b;
                    ++slot;
                }
                if (withA)
                    countA = slot;
            }
            slotCount = slot;
            slotGainA = ecoGainFor (totalA, playedA);
            slotGainB = ecoGainFor (totalB, playedB);
        }
        // (Slots that were B's and are now another's start still.)
        for (int s = countA; s < maxSlots; ++s)
            bx1[s] = bx2[s] = by1[s] = by2[s] = 0.0f;
    }

    // The body under MORPH: every slot's mode between A's and B's (log Hz,
    // dB, log ring time; a lone A mode fading out, a lone B mode in), SIZE
    // over all of it. Slots stay in place while MORPH moves (an out-of-range
    // one rests silent), so each keeps its motion.
    void updateMorphedBody()
    {
        if (! bodySlots)
        {
            // (Into the slots: resonator k is slot k, so each mode keeps its motion.)
            for (int s = bodyActive; s < maxSlots; ++s)
                bx1[s] = bx2[s] = by1[s] = by2[s] = 0.0f;
            bodySlots = true;
            pairsDirty = true;
        }
        if (pairsDirty)
            buildPairs();
        const auto m = (double) bodyMorphNow;
        const auto keep = 1.0 - m;
        const auto size = (double) bodySize;
        const auto ecoA = (double) slotGainA, ecoB = (double) slotGainB;
        const auto levelA = ecoA * std::pow (10.0, (double) bodyLevelDb / 20.0);
        const auto levelB = ecoB * std::pow (10.0, (double) bodyBLevelDb / 20.0);
        const auto levelBoth = (keep * ecoA + m * ecoB) * std::pow (10.0, (keep * (double) bodyLevelDb + m * (double) bodyBLevelDb) / 20.0);
        bodyDirect = (float) (keep * directGain (bodyDbIn, bodyModes, bodyLevelDb) + m * directGain (bodyBDbIn, bodyBModes, bodyBLevelDb));
        for (int s = 0; s < slotCount; ++s)
        {
            const auto a = slotA[s], b = slotB[s];
            double hz, ring, gain;
            if (a >= 0 && b >= 0)
            {
                // (At 1, B's own values: K1's body B to the bit.)
                hz = m >= 1.0 ? (bodyBFixed ? (double) bodyBHzIn[b] : (double) bodyBHzIn[b] * frequency) : std::exp (keep * lnHzA[a] + m * lnHzB[b]);
                ring = m >= 1.0 ? (double) bodyBRingIn[b] : std::exp (keep * lnRingA[a] + m * lnRingB[b]);
                gain = levelBoth * std::pow (10.0, (keep * (double) bodyDbIn[a] + m * (double) bodyBDbIn[b]) / 20.0);
            }
            else if (a >= 0)
            {
                hz = bodyFixed ? (double) bodyHzIn[a] : (double) bodyHzIn[a] * frequency;
                ring = (double) bodyRingIn[a];
                gain = keep * levelA * std::pow (10.0, (double) bodyDbIn[a] / 20.0);
            }
            else
            {
                hz = bodyBFixed ? (double) bodyBHzIn[b] : (double) bodyBHzIn[b] * frequency;
                ring = (double) bodyBRingIn[b];
                gain = m * levelB * std::pow (10.0, (double) bodyBDbIn[b] / 20.0);
            }
            hz /= size;
            if (hz >= sampleRate * 0.45 || hz < 10.0 || gain <= 0.0)
            {
                bodyB0[s] = bodyA1[s] = bodyA2[s] = bodyGain[s] = 0.0f;
                bx1[s] = bx2[s] = by1[s] = by2[s] = 0.0f;
                continue;
            }
            const auto width = 2.1988 / (ring * size);
            const auto r = std::exp (-juce::MathConstants<double>::pi * width / sampleRate);
            bodyB0[s] = (float) ((1.0 - r * r) * 0.5);
            bodyA1[s] = (float) (-2.0 * r * std::cos (juce::MathConstants<double>::twoPi * hz / sampleRate));
            bodyA2[s] = (float) (r * r);
            bodyGain[s] = (float) gain;
        }
        bodyActive = slotCount;
    }

    // The room's lines (prime lengths near roomMs times the ratios), each
    // line's gain for roomLowDecay dB a second at DC and its low-pass's pole
    // for roomHighDecay dB a second at 4 kHz (Modal Bowed's room at the violin's size).
    void prepareRoom()
    {
        static constexpr double ratios[roomLines] { 0.8013, 0.9137, 1.0798, 1.2052 };
        const auto isPrime = [] (int n) { for (int d = 3; d * d <= n; d += 2) if (n % d == 0) return false; return true; };
        auto meanSquare = 0.0;
        auto total = 0;
        for (int r = 0; r < roomLines; ++r)
        {
            auto length = juce::jmax (3, (int) std::lround (roomMs * 1.0e-3 * sampleRate * ratios[r])) | 1;
            while (! isPrime (length))
                length += 2;
            roomLength[r] = length;
            roomStart[r] = total;
            total += length;
            const auto seconds = (double) length / sampleRate;
            const auto feed = std::pow (10.0, -roomLowDecay * seconds / 20.0);
            const auto extra = juce::jmax (0.0, roomHighDecay - roomLowDecay) * seconds;
            const auto c = (std::pow (10.0, extra / 10.0) - 1.0) / (2.0 * (1.0 - std::cos (juce::MathConstants<double>::twoPi * 4000.0 / sampleRate)));
            const auto pole = c > 1.0e-12 ? ((2.0 * c + 1.0) - std::sqrt (4.0 * c + 1.0)) / (2.0 * c) : 0.0;
            roomPole[r] = (float) pole;
            roomFeed[r] = (float) (feed * (1.0 - pole));
            meanSquare += feed * feed / roomLines;
        }
        roomBuffer.assign ((size_t) total, 0.0f);   // (prepare only)
        roomReturn = (float) (std::pow (10.0, roomDb / 20.0) * std::sqrt ((1.0 - meanSquare) / roomLines));
    }

    void clearMotion()
    {
        clearString();
        std::fill (roomBuffer.begin(), roomBuffer.end(), 0.0f);
        std::fill (std::begin (roomLow), std::end (roomLow), 0.0f);
        std::fill (std::begin (roomAt), std::end (roomAt), 0);
    }

    // The string's, the body's and the high-pass's motion (not the room's).
    void clearString()
    {
        std::fill (std::begin (q), std::end (q), 0.0f);
        std::fill (std::begin (qp), std::end (qp), 0.0f);
        std::fill (std::begin (bx1), std::end (bx1), 0.0f);
        std::fill (std::begin (bx2), std::end (bx2), 0.0f);
        std::fill (std::begin (by1), std::end (by1), 0.0f);
        std::fill (std::begin (by2), std::end (by2), 0.0f);
        hx1 = hx2 = hy1 = hy2 = 0.0f;
        bodyMotion = bodySquares = bodyLevel = howlRef = buzzNow = 0.0f;
        howlFade = 1.0f;
        burstLevel = burstLow = 0.0f;
    }

    // (Level: a default Bow / Gut / Violin note within a dB or two of a
    // default Modal Bowed note; the other exciters' force values sit them
    // near it, ModalEngineParts.cpp.)
    static constexpr float outputGain = 19600.0f;
    static constexpr float softFrom = 2.0f, softTop = 4.0f;
    static constexpr double topHz = 12000.0, referenceHz = 220.0, attackSeconds = 0.003, releaseSeconds = 0.3, swellSeconds = 0.2, breathAttackSeconds = 0.03;
    static constexpr float swellDepth = 0.7f, rosinJitter = 0.08536f;
    static constexpr double breathLowHz = 2500.0, breathHighHz = 120.0, turbulenceHz = 4.0;
    static constexpr float dampLossHigh = 2.0e-6f;   // (DAMP at its default: a mode at 5 kHz loses 50 / s)
    static constexpr double damperDb = 80.0, liftDb = 20.0;
    static constexpr float pluckLevel = 1.0f, pluckCorner = 2000.0f, strikeNorm = 2800.0f, burstNorm = 1.0f;
    static constexpr float buzzTop = 0.02f;
    // The howl's ceiling: howlOver times the body's loudest block in the
    // note's first howlListen samples, in output units held to howlFloor..howlTop.
    static constexpr float howlOver = 2.0f, howlFloor = 0.05f, howlTop = 0.35f;
    static constexpr double fullAdmittance = 32.0;   // (sum sin^2 over 64 modes, about 64 / 2)
    static constexpr int roomLines = 4;
    static constexpr double roomDb = -8.0, roomMs = 18.44, roomLowDecay = 38.88, roomHighDecay = 159.5;

    double sampleRate = 48000.0, frequency = 220.0, noteHz = 220.0;
    // (The parts last copied in, by address and revision: compared, never read.)
    const ModalPart* stringPart = nullptr;
    const ModalPart* bodyPart = nullptr;
    std::uint32_t stringRevision = 0, bodyRevision = 0, bodyBRevision = 0;
    Drive excA, excB;   // the exciter, and K2's second one (EXC MORPH)
    int stringCount = 0, bodyModes = 0, modes = 1, liveModes = 1, bodyActive = 0, untilBlock = 0;
    bool stringFixed = false, bodyFixed = true;
    float bodyLevelDb = 0.0f;
    long long elapsed = 0, releasedAt = -1;
    Stage stage = Stage::full;
    bool silent = true, stringDirty = true, bodyDirty = true, ecoOn = false, buzzOn = false;
    int ecoIndex[maxBody] {}, ecoIndexB[maxBody] {};   // (Eco's modes of bodies A and B)
    float ecoGain = 1.0f, slotGainA = 1.0f, slotGainB = 1.0f;
    float ringFactor = 1.0f, dampFactor = 1.0f, stretchB = 0.0f, exciteAt = 0.11f, damperAmount = 0.0f;
    float grip = 0.5f, bowSpeed = 0.2f, hardness = 0.5f, buzzAmount = 0.0f, buzzGain = 0.0f;
    float bodySize = 1.0f, stringScale = 1.0f, velocityLevel = 0.5f;
    float burstLevel = 0.0f, burstLow = 0.0f, burstFall = 0.0f, burstPole = 0.0f;   // (the pluck's burst)
    std::uint32_t burstSeed = 1u;
    float biteFall = 0.999f;
    float attackCoefficient = 0.001f, releaseCoefficient = 0.001f, swellCoefficient = 0.001f, breathAttack = 0.001f;
    float breathLowCoefficient = 0.3f, breathHighPole = 0.98f, turbulencePole = 0.01f;
    float pushedGain = 1.0f;
    float halfRate = 24000.0f, bodyDirect = 1.0f, bodyMotion = 0.0f, peakOut = 1.0e-6f;
    float breathRate = 1.0f, burstRate = 1.0f;
    static constexpr double breathRateExponent = 0.3;   // (measured: 96 kHz was 0.3-2.8 dB louder, 1.8 on average)
    float bodySquares = 0.0f, bodyLevel = 0.0f, howlRef = 0.0f, buzzNow = 0.0f, buzzCap = 1.0f, howlFade = 1.0f;
    float howlRise = 0.5f, howlFall = 0.05f, howlReleaseFall = 0.99f;
    long long howlListen = 4800;
    float hpB0 = 1.0f, hpA1 = 0.0f, hpA2 = 0.0f, hx1 = 0.0f, hx2 = 0.0f, hy1 = 0.0f, hy2 = 0.0f;

    // K2's morphs: targets (setMorph), the gliding values the engine plays,
    // the exciters' shares and whether B plays.
    static constexpr double morphGlideSeconds = 0.015;
    float morphGlide = 0.1f;
    float bodyMorphTarget = 0.0f, bodyMorphNow = 0.0f, excMorphTarget = 0.0f, excMorphNow = 0.0f;
    float excMixA = 1.0f, excMixB = 0.0f;
    bool twoExciters = false;

    // The parts' values as copied in.
    float stringRatio[maxModes] {}, stringGain[maxModes] {}, stringRing[maxModes] {};
    int registerCount = 0;   // K6: the string's register anchors (0: none, K1's string)
    double registerLnHz[ModalPart::maxRegisters] {}, registerB[ModalPart::maxRegisters] {}, registerLnRing[ModalPart::maxRegisters] {},
           registerDamp[ModalPart::maxRegisters] {}, registerTilt[ModalPart::maxRegisters] {},
           registerDb[ModalPart::maxRegisters] {};
    float bodyHzIn[maxBody] {}, bodyDbIn[maxBody] {}, bodyRingIn[maxBody] {};
    // Body B (MORPH) and the pairing: slot s plays A's kept mode slotA[s] and
    // B's slotB[s] (-1: none); the A modes come first, in A's order, so slot
    // k is resonator k without MORPH. bodySlots: B's slots are in use too.
    const ModalPart* bodyBPart = nullptr;
    int bodyBModes = 0, slotCount = 0;
    bool bodyBFixed = true, pairsDirty = true, bodySlots = false;
    float bodyBLevelDb = 0.0f;
    float bodyBHzIn[maxBody] {}, bodyBDbIn[maxBody] {}, bodyBRingIn[maxBody] {};
    int slotA[maxSlots] {}, slotB[maxSlots] {};
    double lnHzA[maxBody] {}, lnRingA[maxBody] {}, lnHzB[maxBody] {}, lnRingB[maxBody] {};

    alignas (32) float q[maxModes] {}, qp[maxModes] {}, turn[maxModes] {}, fall[maxModes] {};
    alignas (32) float shape[maxModes] {}, push[maxModes] {}, out[maxModes] {}, modeHz[maxModes] {}, invSinSquared[maxModes] {};
    alignas (32) float bodyB0[maxSlots] {}, bodyA1[maxSlots] {}, bodyA2[maxSlots] {}, bodyGain[maxSlots] {};
    alignas (32) float bx1[maxSlots] {}, bx2[maxSlots] {}, by1[maxSlots] {}, by2[maxSlots] {};

    std::vector<float> roomBuffer;
    int roomLength[roomLines] {}, roomStart[roomLines] {}, roomAt[roomLines] {};
    float roomLow[roomLines] {}, roomFeed[roomLines] {}, roomPole[roomLines] {};
    float roomReturn = 0.0f;
};
