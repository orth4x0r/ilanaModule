#pragma once

#include "WavetableOscillator.h"

#include <cstdint>
#include <utility>

#if defined(_M_X64) || defined(__x86_64__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__)
 #define ILANA_UNISON_SSE 1
 #include <emmintrin.h>
 #include <xmmintrin.h>
#else
 #define ILANA_UNISON_SSE 0
#endif

// All the unison voices of one oscillator, rendered together.
//
// A WavetableOscillator per unison voice repeats the same work sixteen times
// a sample; here the voices sit side by side in arrays and SSE handles four
// at once (as Vital does). (An eight-wide AVX2 version measured no faster:
// the per-lane table reads dominate, not the arithmetic.) Phases are 32-bit fixed point: a full cycle is
// 2^32, so wrapping is free integer overflow, the top 11 bits index the
// 2048-sample frame and the rest are the interpolation fraction.
//
// The voice asks for one sum per sample (mono for FM, left and right for the
// filter buses); each unison voice's gain and pan are folded into per-lane
// weights once per block.
class UnisonBank
{
public:
    static constexpr int maxLanes = 16;
    static constexpr int laneWidth = 4;

    struct Sums
    {
        float mono = 0.0f;
        float left = 0.0f;
        float right = 0.0f;
    };

    UnisonBank()
    {
        for (int lane = 0; lane < maxLanes; ++lane)
            frequency[lane] = 440.0;

        refreshAllLanes();
    }

    void setSampleRate (double newSampleRate)
    {
        // A spectral copy (SpectralCache) may have been freed while this voice
        // sat idle: let go of it, the next block hands over the live one.
        if (tableFromCache)
        {
            table = fadeTable = pendingTable = nullptr;
            tableFromCache = false;
        }
        sampleRate = newSampleRate;
        refreshAllLanes();
    }

    // Called every block: tables are swapped by pointer, never rebuilt in
    // place, but the cached level rows are refreshed here anyway.
    //
    // fromCache: a spectrally warped copy from SpectralCache (kept alive for
    // seconds after it is replaced). Moving from one such copy to another of
    // the same frame count (a SPEC AMT sweep: 2026-10-30, ilana: "spectral
    // warps dont automate cleanly, theyre stepping") crossfades over about
    // the time since the last change (2-100 ms), so a sweep glides from copy
    // to copy instead of stepping. A change during a fade waits for its end.
    void setWavetable (const Wavetable* newTable, bool fromCache = false)
    {
        if (newTable == table)
        {
            pendingTable = nullptr;
        }
        else if (fromCache && tableFromCache && ! hardSwitch && table != nullptr && newTable != nullptr
                 && table->getNumFrames() > 0 && newTable->getNumFrames() == table->getNumFrames() && sampleRate > 0.0)
        {
            if (fadeTable != nullptr)
                pendingTable = newTable;
            else
                beginTableFade (newTable);
        }
        else
        {
            table = newTable;
            fadeTable = pendingTable = nullptr;
        }

        tableFromCache = fromCache;
        hardSwitch = false;
        refreshAllLanes();
    }

    // A new note: its first table is taken as it is (the last note's copy
    // is not faded from). A fade the last note left unfinished is dropped
    // here too: the copy it faded from may have been freed while the voice
    // sat idle (SpectralCache keeps old copies 3 s), and setWavetable keeps
    // the fade going when the new note's table is the same copy.
    void switchTableHard() noexcept
    {
        hardSwitch = true;
        warpRamp.fresh = warpRamp2.fresh = true;
        fadeTable = pendingTable = nullptr;
        // (The last note's own copy may be gone too.)
        if (tableFromCache)
            table = nullptr;
    }

    // Whether this bank plays, fades from or is about to play a table.
    bool holds (const Wavetable* other) const noexcept
    {
        return other == table || other == fadeTable || other == pendingTable;
    }

    const Wavetable* getWavetable() const noexcept { return table; }

    void setFrequency (int lane, double newFrequency)
    {
        frequency[lane] = newFrequency;
        refreshLane (lane);
    }

    // The first count lanes at base x ratio[lane]: the voice's sub-block
    // update, so it is kept lean (one division, inline level search).
    void setFrequencies (double base, const double* ratios, int count)
    {
        if (sampleRate <= 0.0)
            return;

        const auto baseCycles = base / sampleRate;
        const auto hasTable = table != nullptr && table->getNumFrames() > 0;
        const auto limit = 0.5 / (double) Wavetable::numHarmonics / stretch; // top harmonic at Nyquist

        for (int lane = 0; lane < count; ++lane)
        {
            frequency[lane] = base * ratios[lane];
            auto cycles = baseCycles * ratios[lane];
            incrementCycles[lane] = cycles;

            if (cycles >= 1.0 || cycles < 0.0)
                cycles -= fastFloor (cycles);

            increment[lane] = toFixedStep (cycles);

            if (hasTable)
            {
                // Wavetable::getLevelForFrequency: halve the harmonics until
                // the top one is under Nyquist.
                auto level = 0;
                for (auto top = incrementCycles[lane]; level < Wavetable::numLevels - 1 && top > limit; top *= 0.5)
                    ++level;

                rows[lane] = table->getLevelFrames (level);
                rowLevel[lane] = level;
                if (fadeTable != nullptr)
                    fadeRows[lane] = fadeTable->getLevelFrames (level);
            }
            else
            {
                rows[lane] = nullptr;
            }
        }

        if (twin && count == 1)
            copyLaneZeroToTwin();
    }

    // Warps raise the harmonics, so they move the table level too. Only the
    // stretch is updated here: set the lanes' frequencies after the warps
    // (the voice does, every sub-block) and they pick up the new level.
    //
    // rampSamples: the amount runs to the new one over that many samples
    // (the voice's sub-block) instead of stepping there; a step moves the
    // whole cycle at once, which Sync, Formant and the PD resonances turn
    // into a click. A new mode or a new note takes its amount at once.
    void setWarp (int newMode, float newAmount, int rampSamples = 0)
    {
        if (updateWarp (warpMode, warpAmount, warpRamp, newMode, newAmount, rampSamples))
            updateStretch();
    }

    // The PD chain's second stage, applied after the first.
    void setWarp2 (int newMode, float newAmount, int rampSamples = 0)
    {
        if (updateWarp (warpMode2, warpAmount2, warpRamp2, newMode, newAmount, rampSamples))
            updateStretch();
    }

    // Per-voice spreads: each lane's frame position and warp amount drift
    // across the stack by up to half the range either way (0 = off). The lane
    // positions (-1..1) come with the lane count from setWeights.
    void setSpreads (float newFrameSpread, float newWarpSpread)
    {
        frameSpread = juce::jlimit (0.0f, 1.0f, newFrameSpread);
        const auto clamped = juce::jlimit (0.0f, 1.0f, newWarpSpread);

        if (clamped != warpSpread)
        {
            warpSpread = clamped;
            updateStretch();
        }
    }

    void resetPhase (int lane, double newPhase)
    {
        phase[lane] = toFixed (newPhase - fastFloor (newPhase));
        if (lane == 0 && twin && lastCount == 1)
            phase[1] = phase[0];
    }
    float getPhase (int lane) const { return (float) ((double) phase[lane] * phaseToDouble); }
    bool lane0Wrapped() const { return wrapped; }

    // Per-lane gains (unison blend) and pans for the first count lanes; the
    // rest are silenced. count also sets how many lanes run.
    void setWeights (const float* gains, const float* panL, const float* panR, int count)
    {
        count = juce::jlimit (0, maxLanes, count);
        std::copy (gains, gains + count, lastGains);
        std::copy (panL, panL + count, lastPanL);
        std::copy (panR, panR + count, lastPanR);
        lastCount = count;

        // Stereo twin (2026-10-30, ilana: "process it twice like a unison"): one voice with a stereo route
        // plays as two lanes at the same pitch and phase, lane 0 heard only on the left and lane 1 only on
        // the right, so a stereo FRAME or WARP route can move them apart. Both lanes run in the same
        // 4-wide group, so it costs about what two unison voices do.
        if (twin && count == 1)
        {
            numGroups = 1;
            numLanesInUse = 2;
            for (int lane = 0; lane < maxLanes; ++lane)
            {
                lanePosition[lane] = 0.0f;
                laneSide[lane] = 0.0f;
                weightMono[lane] = weightLeft[lane] = weightRight[lane] = 0.0f;
            }
            weightMono[0] = weightMono[1] = 0.5f * gains[0];
            weightLeft[0] = gains[0] * panL[0];
            weightRight[1] = gains[0] * panR[0];
            laneSide[0] = 1.0f;
            laneSide[1] = -1.0f;
            copyLaneZeroToTwin();
            phase[1] = phase[0];
            return;
        }
        numGroups = (count + laneWidth - 1) / laneWidth;
        numLanesInUse = count;

        for (int lane = 0; lane < maxLanes; ++lane)
            lanePosition[lane] = count > 1 ? (float) lane / (float) (count - 1) * 2.0f - 1.0f : 0.0f;

        for (int lane = 0; lane < maxLanes; ++lane)
        {
            const auto gain = lane < count ? gains[lane] : 0.0f;
            weightMono[lane] = gain;
            weightLeft[lane] = lane < count ? gain * panL[lane] : 0.0f;
            weightRight[lane] = lane < count ? gain * panR[lane] : 0.0f;
            // Which side a stereo route pushes this lane to: +1 hard left, -1 hard right, by its pan.
            const auto l = lane < count ? panL[lane] : 0.0f, r = lane < count ? panR[lane] : 0.0f;
            laneSide[lane] = l + r > 0.0f ? (l - r) / (l + r) : 0.0f;
        }
    }

    // A stereo route on this oscillator: whether one voice plays as a left / right twin (set once a route
    // exists, so the lane count doesn't flicker with the route's value), and the left lane's offsets
    // (the right lane gets the opposite) for the frame position and the warp amount.
    void setStereo (bool shouldTwin, float frameOffset, float warpOffset)
    {
        if (shouldTwin != twin)
        {
            twin = shouldTwin;
            if (lastCount > 0)
                setWeights (lastGains, lastPanL, lastPanR, lastCount);
        }
        stereoFrame = frameOffset;
        if (warpOffset != stereoWarp)
        {
            stereoWarp = warpOffset;
            updateStretch();
        }
    }

    // One output sample. phaseModulation is in cycles and shared by every
    // lane; rate bends the frequency (through-zero and exponential FM, 1 is
    // the plain pitch); oversample runs two half steps and averages them.
    // render() for one voice with no warp and no oversampling, its checks
    // made once for a run of samples: the rows to read, then renderSingle()
    // per sample (the same operations as render()'s one-voice path).
    struct SingleRead
    {
        const float* row0 = nullptr;
        const float* row1 = nullptr;
        float frac = 0.0f;
        bool lerp = false;
    };

    bool canRenderSingle (bool oversample) const
    {
        return fadeTable == nullptr && warpRamp.left == 0 && warpRamp2.left == 0 && table != nullptr && table->getNumFrames() > 0 && sampleRate > 0.0 && numGroups > 0 && numLanesInUse == 1
               && ! oversample && ! ((warpMode != Warp::Off && warpAmount > 0.0f) || (warpMode2 != Warp::Off && warpAmount2 > 0.0f));
    }

    SingleRead singleRead (const WavetableOscillator::FrameRead& frames) const
    {
        SingleRead read;
        read.lerp = frames.frac > 0.0f && frames.frame1 != frames.frame0;
        read.row0 = rows[0][frames.frame0];
        read.row1 = read.lerp ? rows[0][frames.frame1] : nullptr;
        read.frac = frames.frac;
        return read;
    }

    Sums renderSingle (const SingleRead& rows0, double phaseModulation, double rate) noexcept
    {
        Sums out;
        const auto modulation = toFixed (phaseModulation - fastFloor (phaseModulation));
        const auto stepScale = rate * 1.0;
        const auto lane0Step = incrementCycles[0] * stepScale;
        const auto step = stepScale == 1.0 ? increment[0] : toFixedStep (lane0Step - fastFloor (lane0Step));
        constexpr auto scale = 1.0f / (float) (1 << fractionBits);

        const auto before = phase[0];
        const auto read = before + modulation;
        const auto index = (int) (read >> (32 - frameBits));
        const auto f = (float) (std::int32_t) (read & ((1u << fractionBits) - 1u)) * scale;
        const auto* row0 = rows0.row0;
        auto y0 = row0[index], y1 = row0[index + 1], y2 = row0[index + 2], y3 = row0[index + 3];

        if (rows0.lerp)
        {
            const auto* next = rows0.row1 + index;
            y0 = y0 + (next[0] - y0) * rows0.frac;
            y1 = y1 + (next[1] - y1) * rows0.frac;
            y2 = y2 + (next[2] - y2) * rows0.frac;
            y3 = y3 + (next[3] - y3) * rows0.frac;
        }

        const auto c1 = 0.5f * (y2 - y0);
        const auto c2 = (y0 + (y2 + y2)) - 0.5f * (5.0f * y1 + y3);
        const auto c3 = 0.5f * (3.0f * (y1 - y2) + (y3 - y0));
        auto value = c2 + f * c3;
        value = c1 + f * value;
        value = y1 + f * value;

        out.mono += value * weightMono[0];
        out.left += value * weightLeft[0];
        out.right += value * weightRight[0];
        phase[0] = before + step;
        wrapped = lane0Step > 0.0 && (lane0Step >= 1.0 || phase[0] < before);
        ++samplesSinceSwitch;
        return out;
    }

    Sums render (double phaseModulation, const WavetableOscillator::FrameRead& frames, double rate, bool oversample)
    {
        ++samplesSinceSwitch;

        if (warpRamp.left > 0 || warpRamp2.left > 0)
            stepWarps();

        if (fadeTable == nullptr)
            return renderTable (phaseModulation, frames, rate, oversample);

        // Mid-fade: the old copy first, from the same phases (put back
        // after), then the new one, which moves the phases on.
        alignas (16) std::uint32_t savedPhase[maxLanes];
        std::copy (phase, phase + maxLanes, savedPhase);
        const auto savedWrapped = wrapped;
        const auto* current = table;
        std::swap (rows, fadeRows);
        table = fadeTable;
        const auto from = renderTable (phaseModulation, frames, rate, oversample);
        std::swap (rows, fadeRows);
        table = current;
        std::copy (savedPhase, savedPhase + maxLanes, phase);
        wrapped = savedWrapped;
        auto out = renderTable (phaseModulation, frames, rate, oversample);

        const auto w = fadePosition;
        out.mono = from.mono + (out.mono - from.mono) * w;
        out.left = from.left + (out.left - from.left) * w;
        out.right = from.right + (out.right - from.right) * w;

        fadePosition += fadeStep;
        if (fadePosition >= 1.0f)
        {
            fadeTable = nullptr;
            if (pendingTable != nullptr)
            {
                beginTableFade (pendingTable);
                pendingTable = nullptr;
            }
        }

        return out;
    }

    bool isFadingTable() const noexcept { return fadeTable != nullptr; }

private:
    Sums renderTable (double phaseModulation, const WavetableOscillator::FrameRead& frames, double rate, bool oversample)
    {
        Sums out;

        if (table == nullptr || table->getNumFrames() == 0 || sampleRate <= 0.0 || numGroups == 0)
            return out;

        if (numLanesInUse > 1 && (frameSpread > 0.0f || warpSpread > 0.0f || stereoFrame != 0.0f || stereoWarp != 0.0f))
            return renderSpread (phaseModulation, frames, rate, oversample);

        const auto modulation = toFixed (phaseModulation - fastFloor (phaseModulation));
        const auto warping = (warpMode != Warp::Off && warpAmount > 0.0f)
                             || (warpMode2 != Warp::Off && warpAmount2 > 0.0f);
        const auto lerpFrames = frames.frac > 0.0f && frames.frame1 != frames.frame0;
        // Sync alone (the common case) runs vectorised; the result is the
        // same as warpedRead's, operation for operation.
        const auto syncOnly = warping && warpMode == Warp::Sync && warpAmount > 0.0f
                              && ! (warpMode2 != Warp::Off && warpAmount2 > 0.0f);
        juce::ignoreUnused (syncOnly);
        const auto numLanes = numGroups * laneWidth;

        // Steps for this sample. The plain pitch uses the cached increments;
        // FM rates and oversampling scale them here.
        const auto stepScale = rate * (oversample ? 0.5 : 1.0);
        const auto plainStep = stepScale == 1.0;
        const std::uint32_t* steps = increment;

        const auto lane0Step = incrementCycles[0] * stepScale;
        const auto substeps = oversample ? 2 : 1;

        // One voice (every FM operator, most oscillators): lane 0 alone, the
        // same operations in the same order as the vector path, without the
        // three silent lanes (their phases are left where they are).
        if (numLanesInUse == 1 && ! warping)
        {
            const auto step = plainStep ? increment[0] : toFixedStep (lane0Step - fastFloor (lane0Step));
            const auto* row0 = rows[0][frames.frame0];
            const auto* row1 = lerpFrames ? rows[0][frames.frame1] : nullptr;
            constexpr auto scale = 1.0f / (float) (1 << fractionBits);

            for (int sub = 0; sub < substeps; ++sub)
            {
                const auto before = phase[0];
                const auto read = before + modulation;
                const auto index = (int) (read >> (32 - frameBits));
                const auto f = (float) (std::int32_t) (read & ((1u << fractionBits) - 1u)) * scale;
                auto y0 = row0[index], y1 = row0[index + 1], y2 = row0[index + 2], y3 = row0[index + 3];

                if (lerpFrames)
                {
                    const auto* next = row1 + index;
                    y0 = y0 + (next[0] - y0) * frames.frac;
                    y1 = y1 + (next[1] - y1) * frames.frac;
                    y2 = y2 + (next[2] - y2) * frames.frac;
                    y3 = y3 + (next[3] - y3) * frames.frac;
                }

                const auto c1 = 0.5f * (y2 - y0);
                const auto c2 = (y0 + (y2 + y2)) - 0.5f * (5.0f * y1 + y3);
                const auto c3 = 0.5f * (3.0f * (y1 - y2) + (y3 - y0));
                auto value = c2 + f * c3;
                value = c1 + f * value;
                value = y1 + f * value;

                out.mono += value * weightMono[0];
                out.left += value * weightLeft[0];
                out.right += value * weightRight[0];
                phase[0] = before + step;
                wrapped = lane0Step > 0.0 && (lane0Step >= 1.0 || phase[0] < before);
            }

            if (oversample)
            {
                out.mono *= 0.5f;
                out.left *= 0.5f;
                out.right *= 0.5f;
            }

            return out;
        }

        if (! plainStep)
        {
            for (int lane = 0; lane < numLanes; ++lane)
            {
                const auto step = incrementCycles[lane] * stepScale;
                scaledIncrement[lane] = toFixedStep (step - fastFloor (step));
            }

            steps = scaledIncrement;
        }

       #if ILANA_UNISON_SSE
        auto accMono = _mm_setzero_ps();
        auto accLeft = _mm_setzero_ps();
        auto accRight = _mm_setzero_ps();
        const auto modulationVec = _mm_set1_epi32 ((int) modulation);
        const auto fractionMask = _mm_set1_epi32 ((1 << fractionBits) - 1);
        const auto fractionScale = _mm_set1_ps (1.0f / (float) (1 << fractionBits));
        const auto frameFrac = _mm_set1_ps (frames.frac);
        const auto half = _mm_set1_ps (0.5f);
        const auto three = _mm_set1_ps (3.0f);
       #endif


        for (int sub = 0; sub < substeps; ++sub)
        {
            const auto lane0Before = phase[0];

            for (int group = 0; group < numGroups; ++group)
            {
                const auto first = group * laneWidth;
                alignas (16) std::int32_t index[laneWidth];
                alignas (16) float fraction[laneWidth];
                alignas (16) float gain[laneWidth] { 1.0f, 1.0f, 1.0f, 1.0f };

               #if ILANA_UNISON_SSE
                const auto phases = _mm_load_si128 (reinterpret_cast<const __m128i*> (phase + first));
                __m128 fractionVec;

                if (! warping)
                {
                    const auto read = _mm_add_epi32 (phases, modulationVec);
                    _mm_store_si128 (reinterpret_cast<__m128i*> (index), _mm_srli_epi32 (read, 32 - frameBits));
                    fractionVec = _mm_mul_ps (_mm_cvtepi32_ps (_mm_and_si128 (read, fractionMask)), fractionScale);
                }
                else if (syncOnly)
                {
                    syncRead (_mm_add_epi32 (phases, modulationVec), index, fraction);
                    fractionVec = _mm_load_ps (fraction);
                }
                else
                {
                    for (int lane = 0; lane < laneWidth; ++lane)
                        warpedRead (phase[first + lane] + modulation, index[lane], fraction[lane], gain[lane]);

                    fractionVec = _mm_load_ps (fraction);
                }

                __m128 y0, y1, y2, y3;
                loadTaps (first, frames.frame0, index, y0, y1, y2, y3);

                if (lerpFrames)
                {
                    __m128 z0, z1, z2, z3;
                    loadTaps (first, frames.frame1, index, z0, z1, z2, z3);
                    y0 = _mm_add_ps (y0, _mm_mul_ps (_mm_sub_ps (z0, y0), frameFrac));
                    y1 = _mm_add_ps (y1, _mm_mul_ps (_mm_sub_ps (z1, y1), frameFrac));
                    y2 = _mm_add_ps (y2, _mm_mul_ps (_mm_sub_ps (z2, y2), frameFrac));
                    y3 = _mm_add_ps (y3, _mm_mul_ps (_mm_sub_ps (z3, y3), frameFrac));
                }

                // The same Catmull-Rom cubic as WavetableOscillator, in
                // Horner form: y1 + f (c1 + f (c2 + f c3)).
                const auto c1 = _mm_mul_ps (half, _mm_sub_ps (y2, y0));
                const auto c2 = _mm_sub_ps (_mm_add_ps (y0, _mm_add_ps (y2, y2)),
                                            _mm_mul_ps (half, _mm_add_ps (_mm_mul_ps (_mm_set1_ps (5.0f), y1), y3)));
                const auto c3 = _mm_mul_ps (half, _mm_add_ps (_mm_mul_ps (three, _mm_sub_ps (y1, y2)), _mm_sub_ps (y3, y0)));
                auto value = _mm_add_ps (c2, _mm_mul_ps (fractionVec, c3));
                value = _mm_add_ps (c1, _mm_mul_ps (fractionVec, value));
                value = _mm_add_ps (y1, _mm_mul_ps (fractionVec, value));

                if (warping)
                    value = _mm_mul_ps (value, _mm_load_ps (gain));

                accMono = _mm_add_ps (accMono, _mm_mul_ps (value, _mm_load_ps (weightMono + first)));
                accLeft = _mm_add_ps (accLeft, _mm_mul_ps (value, _mm_load_ps (weightLeft + first)));
                accRight = _mm_add_ps (accRight, _mm_mul_ps (value, _mm_load_ps (weightRight + first)));

                const auto stepVec = _mm_loadu_si128 (reinterpret_cast<const __m128i*> (steps + first));
                _mm_store_si128 (reinterpret_cast<__m128i*> (phase + first), _mm_add_epi32 (phases, stepVec));
               #else
                for (int lane = 0; lane < laneWidth; ++lane)
                {
                    const auto l = first + lane;

                    if (! warping)
                    {
                        const auto read = phase[l] + modulation;
                        index[lane] = (std::int32_t) (read >> (32 - frameBits));
                        fraction[lane] = (float) (read & ((1u << fractionBits) - 1u)) / (float) (1 << fractionBits);
                    }
                    else
                    {
                        warpedRead (phase[l] + modulation, index[lane], fraction[lane], gain[lane]);
                    }

                    const auto* taps = rows[l][frames.frame0] + index[lane];
                    float y[4] { taps[0], taps[1], taps[2], taps[3] };

                    if (lerpFrames)
                    {
                        const auto* next = rows[l][frames.frame1] + index[lane];
                        for (int k = 0; k < 4; ++k)
                            y[k] += (next[k] - y[k]) * frames.frac;
                    }

                    const auto f = fraction[lane];
                    const auto c1 = 0.5f * (y[2] - y[0]);
                    const auto c2 = y[0] + 2.0f * y[2] - 0.5f * (5.0f * y[1] + y[3]);
                    const auto c3 = 0.5f * (3.0f * (y[1] - y[2]) + y[3] - y[0]);
                    const auto value = (y[1] + f * (c1 + f * (c2 + f * c3))) * gain[lane];

                    out.mono += value * weightMono[l];
                    out.left += value * weightLeft[l];
                    out.right += value * weightRight[l];
                    phase[l] += steps[l];
                }
               #endif
            }

            // Hard sync listens for lane 0 passing the end of its cycle
            // going forwards. Like the old per-voice oscillator, only the
            // last oversampled half step counts.
            wrapped = lane0Step > 0.0 && (lane0Step >= 1.0 || phase[0] < lane0Before);
        }

       #if ILANA_UNISON_SSE
        out.mono = horizontalSum (accMono);
        out.left = horizontalSum (accLeft);
        out.right = horizontalSum (accRight);
       #endif

        if (oversample)
        {
            out.mono *= 0.5f;
            out.left *= 0.5f;
            out.right *= 0.5f;
        }

        return out;
    }

    // The unison stack with a frame or warp spread: one lane at a time, as the
    // scalar branch of render() does, each lane reading its own frame pair and
    // warping by its own amount. (Not the hot path: only stacks that use a
    // spread come here.)
    Sums renderSpread (double phaseModulation, const WavetableOscillator::FrameRead& frames, double rate, bool oversample)
    {
        Sums out;
        const auto modulation = toFixed (phaseModulation - fastFloor (phaseModulation));
        const auto stepScale = rate * (oversample ? 0.5 : 1.0);
        const auto substeps = oversample ? 2 : 1;
        const auto lane0Step = incrementCycles[0] * stepScale;
        const auto warping = warpMode != Warp::Off || warpMode2 != Warp::Off;

        for (int sub = 0; sub < substeps; ++sub)
        {
            const auto lane0Before = phase[0];

            for (int lane = 0; lane < numLanesInUse; ++lane)
            {
                auto laneFrames = frames;

                if (frameSpread > 0.0f || stereoFrame != 0.0f)
                    laneFrames = WavetableOscillator::frameReadFor (table, juce::jlimit (0.0f, 1.0f, frames.position + 0.5f * frameSpread * lanePosition[lane]
                                                                                                         + stereoFrame * laneSide[lane]),
                                                                    frames.stepped);

                std::int32_t index;
                float fraction, gain = 1.0f;

                if (warping)
                {
                    const auto amount = juce::jlimit (0.0f, 1.0f, warpAmount + 0.5f * warpSpread * lanePosition[lane] + stereoWarp * laneSide[lane]);
                    warpedRead (phase[lane] + modulation, amount, index, fraction, gain);
                }
                else
                {
                    const auto read = phase[lane] + modulation;
                    index = (std::int32_t) (read >> (32 - frameBits));
                    fraction = (float) (read & ((1u << fractionBits) - 1u)) / (float) (1 << fractionBits);
                }

                const auto* taps = rows[lane][laneFrames.frame0] + index;
                float y[4] { taps[0], taps[1], taps[2], taps[3] };

                if (laneFrames.frac > 0.0f && laneFrames.frame1 != laneFrames.frame0)
                {
                    const auto* next = rows[lane][laneFrames.frame1] + index;
                    for (int k = 0; k < 4; ++k)
                        y[k] += (next[k] - y[k]) * laneFrames.frac;
                }

                const auto c1 = 0.5f * (y[2] - y[0]);
                const auto c2 = y[0] + 2.0f * y[2] - 0.5f * (5.0f * y[1] + y[3]);
                const auto c3 = 0.5f * (3.0f * (y[1] - y[2]) + y[3] - y[0]);
                const auto value = (y[1] + fraction * (c1 + fraction * (c2 + fraction * c3))) * gain;

                out.mono += value * weightMono[lane];
                out.left += value * weightLeft[lane];
                out.right += value * weightRight[lane];

                const auto step = incrementCycles[lane] * stepScale;
                phase[lane] += stepScale == 1.0 ? increment[lane] : toFixedStep (step - fastFloor (step));
            }

            wrapped = lane0Step > 0.0 && (lane0Step >= 1.0 || phase[0] < lane0Before);
        }

        if (oversample)
        {
            out.mono *= 0.5f;
            out.left *= 0.5f;
            out.right *= 0.5f;
        }

        return out;
    }

    static constexpr int frameBits = 11; // 2^11 = Wavetable::frameSize
    static constexpr int fractionBits = 32 - frameBits;
    static constexpr double phaseToDouble = 1.0 / 4294967296.0;
    static_assert ((1 << frameBits) == Wavetable::frameSize);

    static std::uint32_t toFixed (double cycles) noexcept
    {
        // cycles is in [0, 1); the int64 step keeps the cast well defined.
        return (std::uint32_t) (std::int64_t) (cycles * 4294967296.0);
    }

    // Steps round to nearest, so the pitch has no bias (truncating would
    // run every lane a fraction of a step flat).
    static std::uint32_t toFixedStep (double cycles) noexcept
    {
        return (std::uint32_t) (std::int64_t) (cycles * 4294967296.0 + 0.5);
    }

    // A warp amount on its way to a new one (setWarp).
    struct WarpRamp
    {
        float target = 0.0f, step = 0.0f;
        int left = 0;
        bool fresh = true; // the next amount is taken as it is
    };

    static bool updateWarp (int& mode, float& amount, WarpRamp& ramp, int newMode, float newAmount, int rampSamples)
    {
        const auto m = Warp::isOscillatorWarp (newMode) ? newMode : Warp::Off;
        const auto a = juce::jlimit (0.0f, 1.0f, newAmount);
        const auto jump = std::exchange (ramp.fresh, false) || rampSamples <= 1 || m != mode || m == Warp::Off;

        if (m == mode && std::abs (a - ramp.target) < 1.0e-4f && (ramp.left == 0 || ! jump))
            return false;

        mode = m;
        ramp.target = a;
        ramp.left = jump ? 0 : rampSamples;
        ramp.step = jump ? 0.0f : (a - amount) / (float) rampSamples;
        if (jump)
            amount = a;
        return true;
    }

    void stepWarps()
    {
        const auto step = [] (float& amount, WarpRamp& ramp)
        {
            if (ramp.left <= 0)
                return false;
            amount = --ramp.left > 0 ? juce::jlimit (0.0f, 1.0f, amount + ramp.step) : ramp.target;
            return ramp.left == 0;
        };
        const auto first = step (warpAmount, warpRamp), second = step (warpAmount2, warpRamp2);
        if (first || second)
            updateStretch();
    }

    // The warp chain on one lane, exactly as WavetableOscillator runs it.
    void warpedRead (std::uint32_t fixedPhase, std::int32_t& index, float& fraction, float& gain) const
    {
        warpedRead (fixedPhase, warpAmount, index, fraction, gain);
    }

    // The same with the first stage's amount given (a spread moves it per lane).
    void warpedRead (std::uint32_t fixedPhase, float amount1, std::int32_t& index, float& fraction, float& gain) const
    {
        auto modulatedPhase = (double) fixedPhase * phaseToDouble;
        auto silent = false;
        gain = 1.0f;

        if (warpMode != Warp::Off && amount1 > 0.0f)
            modulatedPhase = WavetableOscillator::applyStage (warpMode, amount1, modulatedPhase, silent, gain);

        if (warpMode2 != Warp::Off && warpAmount2 > 0.0f && ! silent)
        {
            auto gain2 = 1.0f;
            modulatedPhase = WavetableOscillator::applyStage (warpMode2, warpAmount2, modulatedPhase, silent, gain2);
            gain *= gain2;
        }

        if (silent)
        {
            index = 0;
            fraction = 0.0f;
            gain = 0.0f;
            return;
        }

        const auto samplePosition = modulatedPhase * (double) Wavetable::frameSize;
        index = juce::jlimit (0, Wavetable::frameSize - 1, (int) samplePosition);
        fraction = (float) (samplePosition - (double) index);
    }

   #if ILANA_UNISON_SSE
    // Warp::apply's Sync on four lanes, two at a time in doubles, with the
    // same operations as warpedRead: phase = u / 2^32, p = phase (1 + 7a),
    // p - floor (p) (p >= 0, so floor is truncation), then the frame
    // position, its index and fraction.
    void syncRead (__m128i fixedPhases, std::int32_t* index, float* fraction) const noexcept
    {
        const auto ratio = _mm_set1_pd (1.0 + (double) juce::jlimit (0.0f, 1.0f, warpAmount) * 7.0);
        const auto toCycles = _mm_set1_pd (phaseToDouble);
        const auto frameSize = _mm_set1_pd ((double) Wavetable::frameSize);
        const auto offset = _mm_set1_pd (2147483648.0);
        // Unsigned to double: flip the sign bit, convert as signed, add 2^31.
        const auto flipped = _mm_xor_si128 (fixedPhases, _mm_set1_epi32 ((int) 0x80000000u));

        for (int half = 0; half < 2; ++half)
        {
            const auto signedPair = half == 0 ? flipped : _mm_shuffle_epi32 (flipped, _MM_SHUFFLE (1, 0, 3, 2));
            const auto unsignedPair = _mm_add_pd (_mm_cvtepi32_pd (signedPair), offset);
            const auto p = _mm_mul_pd (_mm_mul_pd (unsignedPair, toCycles), ratio);
            const auto whole = _mm_cvtepi32_pd (_mm_cvttpd_epi32 (p));
            const auto position = _mm_mul_pd (_mm_sub_pd (p, whole), frameSize);
            auto integer = _mm_cvttpd_epi32 (position);
            // jlimit (0, frameSize - 1): the position is under frameSize, so
            // only the top needs the clamp, as a guard.
            alignas (16) std::int32_t ints[4];
            _mm_store_si128 (reinterpret_cast<__m128i*> (ints), integer);
            ints[0] = juce::jmin (ints[0], Wavetable::frameSize - 1);
            ints[1] = juce::jmin (ints[1], Wavetable::frameSize - 1);
            integer = _mm_load_si128 (reinterpret_cast<const __m128i*> (ints));
            const auto frac = _mm_sub_pd (position, _mm_cvtepi32_pd (integer));
            alignas (16) double fractions[2];
            _mm_store_pd (fractions, frac);
            index[half * 2] = ints[0];
            index[half * 2 + 1] = ints[1];
            fraction[half * 2] = (float) fractions[0];
            fraction[half * 2 + 1] = (float) fractions[1];
        }
    }

    // Each lane's four cubic taps are adjacent (frames carry a guard sample
    // before and two after), so one unaligned load per lane fetches them;
    // the transpose turns four lanes' taps into four tap vectors.
    void loadTaps (int first, int frame, const std::int32_t* index,
                   __m128& y0, __m128& y1, __m128& y2, __m128& y3) const noexcept
    {
        y0 = _mm_loadu_ps (rows[first + 0][frame] + index[0]);
        y1 = _mm_loadu_ps (rows[first + 1][frame] + index[1]);
        y2 = _mm_loadu_ps (rows[first + 2][frame] + index[2]);
        y3 = _mm_loadu_ps (rows[first + 3][frame] + index[3]);
        _MM_TRANSPOSE4_PS (y0, y1, y2, y3);
    }

    static float horizontalSum (__m128 v) noexcept
    {
        const auto high = _mm_movehl_ps (v, v);
        const auto pair = _mm_add_ps (v, high);
        return _mm_cvtss_f32 (_mm_add_ss (pair, _mm_shuffle_ps (pair, pair, 1)));
    }
   #endif

    void updateStretch()
    {
        // A warp spread raises some voices' amounts: size the table level for the top one.
        // (And a ramp for the higher of its two ends.)
        const auto topAmount = juce::jmin (1.0f, juce::jmax (warpAmount, warpRamp.target) + 0.5f * warpSpread + std::abs (stereoWarp));
        stretch = warpMode != Warp::Off ? Warp::harmonicStretch (warpMode, topAmount) : 1.0;

        if (warpMode2 != Warp::Off)
            stretch *= Warp::harmonicStretch (warpMode2, juce::jmax (warpAmount2, warpRamp2.target));
    }

    void copyLaneZeroToTwin()
    {
        frequency[1] = frequency[0];
        incrementCycles[1] = incrementCycles[0];
        increment[1] = increment[0];
        rows[1] = rows[0];
        fadeRows[1] = fadeRows[0];
        rowLevel[1] = rowLevel[0];
    }

    // Start fading from the playing table to next, over about the time since
    // the last change: a steady sweep becomes a straight line between copies.
    void beginTableFade (const Wavetable* next)
    {
        const auto shortest = juce::jmax (1, (int) (sampleRate * 0.002));
        const auto longest = juce::jmax (shortest, (int) (sampleRate * 0.1));
        const auto length = (int) juce::jlimit ((std::uint32_t) shortest, (std::uint32_t) longest, samplesSinceSwitch);
        fadeTable = table;
        table = next;

        // The levels are the same for every table: the new rows at the old ones.
        for (int lane = 0; lane < maxLanes; ++lane)
        {
            fadeRows[lane] = rows[lane];
            rows[lane] = rows[lane] != nullptr ? table->getLevelFrames (rowLevel[lane]) : nullptr;
        }

        fadePosition = 0.0f;
        fadeStep = 1.0f / (float) length;
        samplesSinceSwitch = 0;
    }

    void refreshAllLanes()
    {
        for (int lane = 0; lane < maxLanes; ++lane)
            refreshLane (lane);
    }

    // The increment and the band-limited table level follow the frequency.
    void refreshLane (int lane)
    {
        incrementCycles[lane] = sampleRate > 0.0 ? frequency[lane] / sampleRate : 0.0;
        increment[lane] = toFixedStep (incrementCycles[lane] - fastFloor (incrementCycles[lane]));

        if (table != nullptr && table->getNumFrames() > 0 && sampleRate > 0.0)
        {
            const auto level = table->getLevelForFrequency (frequency[lane] * stretch, sampleRate);
            rows[lane] = table->getLevelFrames (level);
            rowLevel[lane] = level;
            if (fadeTable != nullptr)
                fadeRows[lane] = fadeTable->getLevelFrames (level);
        }
        else
            rows[lane] = nullptr;
    }

    alignas (16) std::uint32_t phase[maxLanes] {};
    alignas (16) std::uint32_t increment[maxLanes] {};
    alignas (16) std::uint32_t scaledIncrement[maxLanes] {};
    alignas (16) float weightMono[maxLanes] {};
    alignas (16) float weightLeft[maxLanes] {};
    alignas (16) float weightRight[maxLanes] {};
    double incrementCycles[maxLanes] {};
    double frequency[maxLanes] {};
    const float* const* rows[maxLanes] {};
    const float* const* fadeRows[maxLanes] {}; // the faded-from table's, mid-fade

    const Wavetable* table = nullptr;
    const Wavetable* fadeTable = nullptr;    // the copy being faded from
    const Wavetable* pendingTable = nullptr; // the next copy, once the fade ends
    float fadePosition = 0.0f, fadeStep = 0.0f;
    int rowLevel[maxLanes] {};
    std::uint32_t samplesSinceSwitch = 0;
    bool tableFromCache = false;
    bool hardSwitch = false;
    double sampleRate = 44100.0;
    double stretch = 1.0;
    int numGroups = 0;
    int numLanesInUse = 0;
    int warpMode = Warp::Off;
    float warpAmount = 0.0f;
    int warpMode2 = Warp::Off;
    float warpAmount2 = 0.0f;
    WarpRamp warpRamp, warpRamp2;
    float frameSpread = 0.0f;
    float warpSpread = 0.0f;
    float lanePosition[maxLanes] {};
    float laneSide[maxLanes] {};
    float stereoFrame = 0.0f;
    float stereoWarp = 0.0f;
    bool twin = false;
    float lastGains[maxLanes] {}, lastPanL[maxLanes] {}, lastPanR[maxLanes] {};
    int lastCount = 0;
    bool wrapped = false;
};
