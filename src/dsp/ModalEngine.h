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
// Nothing is allocated on the audio thread: the parts are copied into fixed
// arrays (64 modes each), the room's lines are allocated in prepare.

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "ModalEngineParts.h"

class ModalEngine
{
public:
    static constexpr int maxModes = ModalPart::maxModes;
    static constexpr int maxBody = ModalPart::maxModes;
    static constexpr int blockSize = 32;

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        // (The built-in lists are made here, off the audio thread.)
        ModalEngineParts::exciters();
        ModalEngineParts::strings();
        ModalEngineParts::bodies();
        if (exciterPart == nullptr)
            setParts (0, 0, 0);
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
        if (&exciter != exciterPart)
        {
            exciterPart = &exciter;
            exciterType = exciter.type;
            exciterValues = exciter.values;
        }
        if (&string != stringPart)
        {
            stringPart = &string;
            stringCount = juce::jmin (maxModes, (int) string.modes.size());
            for (int n = 0; n < stringCount; ++n)
            {
                const auto& mode = string.modes[(size_t) n];
                stringRatio[n] = mode.freq;
                stringGain[n] = std::pow (10.0f, mode.db / 20.0f);
                stringRing[n] = juce::jmax (1.0e-3f, mode.ring);
            }
            stringFixed = string.fixedPitch;
            stringDirty = true;
        }
        if (&body != bodyPart)
        {
            bodyPart = &body;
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
            bodyDirty = true;
        }
    }

    void setParams (float decay, float damping, float stiffness, float position, float pressure, float speed,
                    float damper, float hammer, float buzz, bool eco)
    {
        const auto ringScale = std::exp2 ((juce::jlimit (0.0f, 1.0f, decay) - 0.75f) * 5.0f);
        const auto dampScale = std::exp2 ((juce::jlimit (0.0f, 1.0f, damping) - 0.35f) * 5.0f);
        const auto stretch = 1.0e-3f * juce::jlimit (0.0f, 1.0f, stiffness) * juce::jlimit (0.0f, 1.0f, stiffness);
        const auto at = position > 0.0f ? juce::jlimit (0.04f, 0.5f, position) : 0.11f;
        const auto damperNow = juce::jlimit (0.0f, 1.0f, damper);
        if (ringScale != ringFactor || dampScale != dampFactor || stretch != stretchB || at != exciteAt || eco != ecoOn
            || damperNow != damperAmount)
        {
            ringFactor = ringScale;
            dampFactor = dampScale;
            stretchB = stretch;
            exciteAt = at;
            damperAmount = damperNow;
            if (eco != ecoOn)
                bodyDirty = true;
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
        seed = (std::uint32_t) (randomUnit * 4294967040.0f) | 1u;
        noteHz = frequency;
        releasedAt = -1;
        elapsed = 0;
        clearMotion();
        stringDirty = bodyDirty = true;
        updateString();
        updateBody();
        envelope = 0.0f;
        swell = 0.0f;
        liftSpeed = 0.0f;
        biteEnvelope = 1.0f;
        turbulence = turbulenceIn = 0.0f;
        breathLow = breathHigh = breathLast = 0.0f;
        contactAt = 0;
        silent = false;
        untilBlock = 0;
        peakOut = 1.0e-6f;
        liveModes = modes;
        // The strike's pulse: a hammer's felt is slower and rounder, a
        // mallet's short and sharp; both shorter and sharper struck harder.
        // (Pluck: no pulse; the modes start from the finger's triangle.)
        const auto mallet = exciterType == ModalPart::Exciter::mallet;
        const auto hard = hardness;
        // (Shorter up the keyboard, as a piano's hammers are: x0.4 at C6, x2 at C2.)
        const auto contact = (double) exciterValues[ModalEngineParts::contactMs] * 1.0e-3
                             * (1.3 - 0.6 * velocityLevel) * (1.6 - 1.2 * hard)
                             * juce::jlimit (0.3, 2.0, std::pow (referenceHz / juce::jmax (20.0, frequency), 0.75));
        contactLength = juce::jmax (2, (int) (contact * sampleRate));
        contactSharp = (mallet ? 2.0f : 1.0f) + 2.0f * hard + 1.5f * velocityLevel;
        // (Its push, the pulse's sum, is set by velocity, not by how long it
        // lasts: a shorter contact is brighter, not louder. The mean of
        // sin ^ p over the contact is about sqrt (2 / (pi (p + 0.5))).)
        const auto mean = std::sqrt (2.0f / (juce::MathConstants<float>::pi * (contactSharp + 0.5f)));
        contactForce = exciterValues[ModalEngineParts::force] * std::pow (velocityLevel, 1.0f + 0.5f * hard)
                       * strikeNorm / ((float) referenceHz * (float) contactLength * mean);
        bounceAt = mallet && exciterValues[ModalEngineParts::bounce] > 0.0f ? contactLength * 3 : -1;
        if (exciterType == ModalPart::Exciter::pluck)
            pluck();
    }

    float process (float expression, bool noteHeld)
    {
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
        auto sound = buzzOn ? step<true> (expression, noteHeld) : step<false> (expression, noteHeld);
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
    int modeCount() const noexcept { return modes; }        // (tests)
    int bodyCount() const noexcept { return bodyActive; }   // (tests)

private:
    template <bool buzz>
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
            // by its slope there. Saturated, so a howl stays a howl.)
            const auto moved = buzzGain * buzzLimit * std::tanh (bodyMotion * (1.0f / buzzLimit));
            for (int n = 0; n < live; ++n)
                next[n] += moved * out[n];
        }
        pointVelocity *= halfRate;

        auto force = 0.0f;
        switch (exciterType)
        {
            case ModalPart::Exciter::bow:    force = bowForce (pointVelocity, expression, noteHeld); break;
            case ModalPart::Exciter::breath: force = breathForce (expression, noteHeld) * pushedGain; break;
            case ModalPart::Exciter::hammer:
            case ModalPart::Exciter::mallet: force = strikeForce() * pushedGain; break;
            case ModalPart::Exciter::pluck:  break;
        }

        auto bridge = 0.0f;
        for (int n = 0; n < live; ++n)
        {
            const auto value = next[n] + push[n] * force;
            qp[n] = q[n];
            q[n] = value;
            bridge += out[n] * value;
        }

        // The body: every resonator driven by the bridge, summed, and the
        // bridge straight through under them.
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
        if constexpr (buzz)
            bodyMotion = body;
        auto sound = (body + bodyDirect * bridge) * outputGain;

        // Under the note: a bowed or blown string pushes its modes off
        // centre (no sound, a slow drift); a two-pole high-pass takes it.
        const auto high = hpB0 * (sound - 2.0f * hx1 + hx2) - hpA1 * hy1 - hpA2 * hy2;
        hx2 = hx1;
        hx1 = sound;
        hy2 = hy1;
        hy1 = high;
        sound = high;

        // The room: four delay lines mixed by a Householder matrix, each
        // through a one-pole low-pass (the low end rings longer).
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

    // The bow (Modal Bowed's): it sets on over a few ms and its speed swells
    // over swellSeconds; the STK bow table gives the friction from the
    // difference of the bow's speed and the string's at the bow. Let go,
    // its pressure eases while it keeps its speed (it doesn't brake the string).
    float bowForce (float stringVelocity, float expression, bool noteHeld)
    {
        envelope += ((noteHeld ? 1.0f : 0.0f) - envelope) * (noteHeld ? attackCoefficient : releaseCoefficient);
        swell += ((noteHeld ? 1.0f : 0.0f) - swell) * swellCoefficient;
        biteEnvelope *= biteFall;
        if (envelope <= 1.0e-5f)
            return 0.0f;
        const auto stroke = envelope * (1.0f - swellDepth + swellDepth * swell);
        if (noteHeld)
            liftSpeed = stroke;
        seed = seed * 1664525u + 1013904223u;
        const auto rosin = (float) (seed >> 8) * (2.0f / 16777216.0f) - 1.0f;
        const auto bite = 1.0f + 0.6f * velocityLevel * biteEnvelope;
        const auto bow = bowSpeed * liftSpeed * bite * (1.0f + rosin * rosinJitter * exciterValues[ModalEngineParts::noise]);
        const auto pressure = juce::jlimit (0.0f, 1.0f, grip + expression * 0.75f);
        const auto difference = bow - stringVelocity;
        const auto slope = 5.0f - 4.0f * pressure;
        const auto x = std::abs (difference * slope) + 0.75f;
        const auto x2 = x * x;
        const auto table = juce::jmin (1.0f, 1.0f / (x2 * x2));   // ((|d s| + 0.75) ^ -4, as std::pow did)
        return difference * table * exciterValues[ModalEngineParts::force] * envelope;
    }

    // The breath: white noise, band-limited (one-pole low-pass at breathLowHz,
    // one-pole high-pass at breathHighHz), its level GRIP (aftertouch adds)
    // and a slow turbulence on it, while held; eased off once let go.
    float breathForce (float expression, bool noteHeld)
    {
        envelope += ((noteHeld ? 1.0f : 0.0f) - envelope) * (noteHeld ? breathAttack : releaseCoefficient);
        if (envelope <= 1.0e-5f)
            return 0.0f;
        seed = seed * 1664525u + 1013904223u;
        const auto white = (float) (seed >> 8) * (2.0f / 16777216.0f) - 1.0f;
        breathLow += (white - breathLow) * breathLowCoefficient;
        breathHigh = breathHighPole * (breathHigh + breathLow - breathLast);
        breathLast = breathLow;
        const auto pressure = juce::jlimit (0.0f, 1.0f, grip + expression * 0.75f);
        const auto level = pressure * pressure * (1.0f + turbulence) * (0.5f + 0.5f * velocityLevel);
        return breathHigh * level * envelope * exciterValues[ModalEngineParts::force];
    }

    // A strike: sin^sharp over the contact, and a mallet's bounce (a
    // third as long, bounce as strong) two contacts later.
    float strikeForce()
    {
        const auto at = contactAt++;
        if (at < contactLength)
            return contactForce * std::pow (std::sin (juce::MathConstants<float>::pi * (float) at / (float) contactLength), contactSharp);
        if (bounceAt >= 0 && at >= bounceAt)
        {
            const auto into = at - bounceAt;
            const auto length = juce::jmax (2, contactLength / 3);
            if (into < length)
                return contactForce * exciterValues[ModalEngineParts::bounce]
                       * std::pow (std::sin (juce::MathConstants<float>::pi * (float) into / (float) length), contactSharp);
        }
        return 0.0f;
    }

    // A mode's energy at the bridge (its amplitude squared, out of its last two states).
    float modeEnergy (int n) const noexcept
    {
        return (q[n] * q[n] + qp[n] * qp[n] - turn[n] * q[n] * qp[n]) * out[n] * out[n] * invSinSquared[n];
    }

    bool strikeOver() const noexcept
    {
        return contactAt >= (bounceAt >= 0 ? bounceAt + contactLength : contactLength);
    }

    // A finger's pluck at the exciter's point: the triangle's modal
    // amplitudes (Modal Bowed's PIZZ), louder with velocity, darker for a
    // soft HAMMER (6 dB an octave over pluckCorner).
    void pluck()
    {
        const auto x = juce::jmax (0.08f, exciteAt * 1.6f);
        const auto corner = pluckCorner * std::exp2 ((hardness - 0.5f) * 6.0f);
        const auto scale = exciterValues[ModalEngineParts::force] * pluckLevel / (juce::MathConstants<float>::twoPi * (float) juce::jmax (20.0, frequency));
        for (int n = 0; n < modes; ++n)
        {
            const auto k = (float) (n + 1);
            const auto triangle = 2.0f * std::sin (k * juce::MathConstants<float>::pi * x)
                                  / (k * k * juce::MathConstants<float>::pi * juce::MathConstants<float>::pi * x * (1.0f - x));
            const auto bright = 1.0f / std::sqrt (1.0f + modeHz[n] * modeHz[n] / (corner * corner));
            q[n] = qp[n] = (0.4f + 0.6f * velocityLevel) * triangle * bright * scale;
        }
    }

    void nextBlock (bool noteHeld)
    {
        untilBlock = blockSize;
        if (stringDirty)
            updateString();
        if (bodyDirty)
            updateBody();
        buzzOn = buzzGain > 0.0f && bodyActive > 0;
        if (! buzzOn)
            bodyMotion = 0.0f;
        // (The breath's turbulence: low-passed noise at the block rate.)
        if (exciterType == ModalPart::Exciter::breath)
        {
            seed = seed * 1664525u + 1013904223u;
            const auto white = (float) (seed >> 8) * (2.0f / 16777216.0f) - 1.0f;
            turbulenceIn += (white - turbulenceIn) * turbulencePole;
            turbulence = juce::jlimit (-0.9f, 0.9f, turbulenceIn * exciterValues[ModalEngineParts::noise] * 6.0f);
        }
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
        const auto driven = buzzOn || (exciterType == ModalPart::Exciter::bow || exciterType == ModalPart::Exciter::breath ? envelope > 1.0e-5f
                                                                                                                         : ! strikeOver());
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
                        + (exciterType == ModalPart::Exciter::bow || exciterType == ModalPart::Exciter::breath ? liftDb : 0.0);
        const auto releaseLoss = releaseDb * 0.1151292546;
        const auto dampLoss = (double) dampLossHigh * (double) dampFactor / scale;
        auto count = 0;
        auto shapeSum = 0.0;
        for (int n = 0; n < juce::jmin (cap, stringCount); ++n)
        {
            const auto ratio = (double) stringRatio[n];
            auto hz = stringFixed ? ratio : ratio * frequency;
            hz *= std::sqrt (1.0 + b * ratio * ratio);
            if (hz >= top)
                break;
            const auto t60 = (double) stringRing[n] * (double) ringFactor * scale;
            const auto sigma = juce::jmin (6.907755 / t60 + dampLoss * hz * hz + releaseLoss, sampleRate);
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

    void updateBody()
    {
        bodyDirty = false;
        const auto size = (double) bodySize;
        const auto count = ecoOn ? (bodyModes + 1) / 2 : bodyModes;
        auto loudest = -200.0;
        for (int j = 0; j < bodyModes; ++j)
            loudest = juce::jmax (loudest, (double) bodyDbIn[j]);
        const auto level = std::pow (10.0, (double) bodyLevelDb / 20.0);
        bodyDirect = bodyModes == 0 ? 1.0f : (float) (level * std::pow (10.0, (loudest + (double) ModalEngineParts::directDb) / 20.0));
        auto active = 0;
        for (int j = 0; j < count; ++j)
        {
            const auto hz = (bodyFixed ? (double) bodyHzIn[j] : (double) bodyHzIn[j] * frequency) / size;
            if (hz >= sampleRate * 0.45 || hz < 10.0)
                continue;
            const auto width = 2.1988 / ((double) bodyRingIn[j] * size);   // (T60 to bandwidth: 6.9078 / pi)
            const auto r = std::exp (-juce::MathConstants<double>::pi * width / sampleRate);
            // (A mode that comes in mid-note starts still; one that stays keeps its motion.)
            if (active >= bodyActive)
                bx1[active] = bx2[active] = by1[active] = by2[active] = 0.0f;
            bodyB0[active] = (float) ((1.0 - r * r) * 0.5);
            bodyA1[active] = (float) (-2.0 * r * std::cos (juce::MathConstants<double>::twoPi * hz / sampleRate));
            bodyA2[active] = (float) (r * r);
            bodyGain[active] = (float) (level * std::pow (10.0, (double) bodyDbIn[j] / 20.0));
            ++active;
        }
        bodyActive = active;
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
        std::fill (std::begin (q), std::end (q), 0.0f);
        std::fill (std::begin (qp), std::end (qp), 0.0f);
        std::fill (std::begin (bx1), std::end (bx1), 0.0f);
        std::fill (std::begin (bx2), std::end (bx2), 0.0f);
        std::fill (std::begin (by1), std::end (by1), 0.0f);
        std::fill (std::begin (by2), std::end (by2), 0.0f);
        std::fill (roomBuffer.begin(), roomBuffer.end(), 0.0f);
        std::fill (std::begin (roomLow), std::end (roomLow), 0.0f);
        std::fill (std::begin (roomAt), std::end (roomAt), 0);
        hx1 = hx2 = hy1 = hy2 = 0.0f;
        bodyMotion = 0.0f;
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
    static constexpr float pluckLevel = 1.0f, pluckCorner = 2000.0f, strikeNorm = 2800.0f;
    static constexpr float buzzTop = 0.02f, buzzLimit = 1.0e-3f;
    static constexpr double fullAdmittance = 32.0;   // (sum sin^2 over 64 modes, about 64 / 2)
    static constexpr int roomLines = 4;
    static constexpr double roomDb = -8.0, roomMs = 18.44, roomLowDecay = 38.88, roomHighDecay = 159.5;

    double sampleRate = 48000.0, frequency = 220.0, noteHz = 220.0;
    const ModalPart* exciterPart = nullptr;
    const ModalPart* stringPart = nullptr;
    const ModalPart* bodyPart = nullptr;
    ModalPart::Exciter exciterType = ModalPart::Exciter::bow;
    std::array<float, 4> exciterValues {};
    int stringCount = 0, bodyModes = 0, modes = 1, liveModes = 1, bodyActive = 0, untilBlock = 0;
    bool stringFixed = false, bodyFixed = true;
    float bodyLevelDb = 0.0f;
    long long elapsed = 0, releasedAt = -1;
    bool silent = true, stringDirty = true, bodyDirty = true, ecoOn = false, buzzOn = false;
    float ringFactor = 1.0f, dampFactor = 1.0f, stretchB = 0.0f, exciteAt = 0.11f, damperAmount = 0.0f;
    float grip = 0.5f, bowSpeed = 0.2f, hardness = 0.5f, buzzAmount = 0.0f, buzzGain = 0.0f;
    float bodySize = 1.0f, stringScale = 1.0f, velocityLevel = 0.5f;
    float envelope = 0.0f, swell = 0.0f, liftSpeed = 0.0f, biteEnvelope = 1.0f, biteFall = 0.999f;
    float attackCoefficient = 0.001f, releaseCoefficient = 0.001f, swellCoefficient = 0.001f, breathAttack = 0.001f;
    float breathLow = 0.0f, breathHigh = 0.0f, breathLast = 0.0f, breathLowCoefficient = 0.3f, breathHighPole = 0.98f;
    float turbulence = 0.0f, turbulenceIn = 0.0f, turbulencePole = 0.01f;
    int contactAt = 0, contactLength = 2, bounceAt = -1;
    float contactSharp = 2.0f, contactForce = 0.0f;
    float pushedGain = 1.0f;
    float halfRate = 24000.0f, bodyDirect = 1.0f, bodyMotion = 0.0f, peakOut = 1.0e-6f;
    float hpB0 = 1.0f, hpA1 = 0.0f, hpA2 = 0.0f, hx1 = 0.0f, hx2 = 0.0f, hy1 = 0.0f, hy2 = 0.0f;
    std::uint32_t seed = 1u;

    // The parts' values as copied in (a body's are what a later morph will interpolate).
    float stringRatio[maxModes] {}, stringGain[maxModes] {}, stringRing[maxModes] {};
    float bodyHzIn[maxBody] {}, bodyDbIn[maxBody] {}, bodyRingIn[maxBody] {};

    alignas (32) float q[maxModes] {}, qp[maxModes] {}, turn[maxModes] {}, fall[maxModes] {};
    alignas (32) float shape[maxModes] {}, push[maxModes] {}, out[maxModes] {}, modeHz[maxModes] {}, invSinSquared[maxModes] {};
    alignas (32) float bodyB0[maxBody] {}, bodyA1[maxBody] {}, bodyA2[maxBody] {}, bodyGain[maxBody] {};
    alignas (32) float bx1[maxBody] {}, bx2[maxBody] {}, by1[maxBody] {}, by2[maxBody] {};

    std::vector<float> roomBuffer;
    int roomLength[roomLines] {}, roomStart[roomLines] {}, roomAt[roomLines] {};
    float roomLow[roomLines] {}, roomFeed[roomLines] {}, roomPole[roomLines] {};
    float roomReturn = 0.0f;
};
