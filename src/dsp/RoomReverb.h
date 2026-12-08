#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// The reverb's "Natural" type (2026-12-07, 1.1: a room fitted to the Upright
// Piano's characters, ilana's pick: "Build a fitted room engine"). A feedback
// delay network: 16 delay lines mixed by a Hadamard matrix, each line's
// feedback split in three bands (one-pole crossovers at 250 Hz and 3 kHz)
// whose gains give each band its own decay time, so a room's lows can ring
// longer than its mids and its highs die first, as a real room's do.
// In front of it a pre-delay and a few early reflections; the lines' read
// points wander a little (a slow sine each, under a sample) so long tails
// don't ring metallic.
//
//   SIZE       the mid decay time, 0.2 to 12 s (log), and the room's
//              dimensions (the lines' lengths and the early reflections'
//              times, as SIZE^0.5)
//   DAMPING    how much faster the highs die: 1x at 0 to 8x at 1
//   BASS       the lows' decay against the mids': 0.5x at 0 to 2x at 1
//              (1x at 0.5)
//   PRE-DELAY  0 to 250 ms before the room hears the note
//   WIDTH      the wet's stereo spread, as the other types
// Nothing per voice; about 16 lines x (a read, three one-poles) per sample.
class RoomReverb
{
public:
    static constexpr int lines = 16;

    struct Params
    {
        float size = 0.5f, damping = 0.5f, bass = 0.5f, preDelay = 0.0f, width = 1.0f;
    };

    static float decaySeconds (float size) { return 0.2f * std::pow (60.0f, std::clamp (size, 0.0f, 1.0f)); }

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        const auto scale = (float) (sampleRate / 48000.0);
        // (Longest line at SIZE 1: 97 ms; the pre-delay up to 250 ms; the
        // early taps up to 80 ms after it.)
        for (int i = 0; i < lines; ++i)
            delay[(size_t) i].assign ((size_t) (0.11 * sampleRate) + 8, 0.0f);
        pre.assign ((size_t) (0.34 * sampleRate) + 8, 0.0f);
        lpLowCoef = 1.0f - std::exp (-2.0f * 3.14159265f * 250.0f / (float) sampleRate);
        lpHighCoef = 1.0f - std::exp (-2.0f * 3.14159265f * 3000.0f / (float) sampleRate);
        dcCoef = 1.0f - std::exp (-2.0f * 3.14159265f * 20.0f / (float) sampleRate);
        (void) scale;
        lastSize = -1.0f;
        reset();
    }

    void reset()
    {
        for (auto& d : delay)
            std::fill (d.begin(), d.end(), 0.0f);
        std::fill (pre.begin(), pre.end(), 0.0f);
        lowState.fill (0.0f);
        highState.fill (0.0f);
        dcState = { 0.0f, 0.0f };
        writePos = prePos = 0;
        phase = 0.0;
    }

    // left/right in place: the wet only (the caller mixes the dry).
    void process (float* left, float* right, int numSamples, const Params& p)
    {
        setUp (p);
        const auto preLength = (int) pre.size();
        const auto lineLength = (int) delay[0].size();
        const auto preSamples = std::clamp ((int) std::lround (std::clamp (p.preDelay, 0.0f, 1.0f) * 0.25f * (float) sampleRate), 0, preLength - 2);
        const auto w = std::clamp (p.width, 0.0f, 1.0f);
        const auto wetA = 0.5f * (1.0f + w), wetB = 0.5f * (1.0f - w);
        const auto phaseStep = 2.0 * 3.141592653589793 * 0.3 / sampleRate;

        for (int n = 0; n < numSamples; ++n)
        {
            const auto inL = left[n], inR = right != nullptr ? right[n] : left[n];
            // The pre-delay (mono in: the room hears one source).
            pre[(size_t) prePos] = 0.5f * (inL + inR);
            const auto readAt = [&] (int back) { auto i = prePos - back; if (i < 0) i += preLength; return pre[(size_t) i]; };
            const auto in = readAt (preSamples);

            // Early reflections: a few taps after the pre-delay, alternately left and right.
            auto earlyL = 0.0f, earlyR = 0.0f;
            for (int t = 0; t < taps; ++t)
            {
                const auto v = readAt (std::min (preLength - 1, preSamples + tapDelay[t])) * tapGain[t];
                (t & 1 ? earlyR : earlyL) += v;
            }

            // The lines' outputs (read with a slow wander), filtered per band.
            std::array<float, lines> out {};
            for (int i = 0; i < lines; ++i)
            {
                const auto wander = 0.6f * (float) std::sin (phase * (1.0 + 0.137 * i) + i);
                auto pos = (float) writePos - lineDelay[(size_t) i] - wander;
                while (pos < 0.0f)
                    pos += (float) lineLength;
                auto i0 = (int) pos;
                const auto frac = pos - (float) i0;
                if (i0 >= lineLength) // (a hair under 0 plus the length can round up to it)
                    i0 -= lineLength;
                const auto i1 = i0 + 1 >= lineLength ? 0 : i0 + 1;
                const auto& d = delay[(size_t) i];
                const auto x = d[(size_t) i0] + frac * (d[(size_t) i1] - d[(size_t) i0]);
                lowState[(size_t) i] += lpLowCoef * (x - lowState[(size_t) i]);
                highState[(size_t) i] += lpHighCoef * (x - highState[(size_t) i]);
                const auto low = lowState[(size_t) i], high = x - highState[(size_t) i], mid = x - low - high;
                out[(size_t) i] = gLow[(size_t) i] * low + gMid[(size_t) i] * mid + gHigh[(size_t) i] * high;
            }

            // The wet: even lines left, odd right.
            auto wetL = earlyL, wetR = earlyR;
            for (int i = 0; i < lines; i += 2)
            {
                wetL += out[(size_t) i] * (i & 2 ? -1.0f : 1.0f);
                wetR += out[(size_t) i + 1] * (i & 2 ? -1.0f : 1.0f);
            }
            wetL *= outGain;
            wetR *= outGain;

            // Mix (Hadamard, 16: four butterfly stages), feed back with the input.
            hadamard (out);
            for (int i = 0; i < lines; ++i)
                delay[(size_t) i][(size_t) writePos] = out[(size_t) i] + in * (i & 1 ? 0.25f : -0.25f);

            // (No DC builds up in the tank's low band.)
            dcState[0] += dcCoef * (wetL - dcState[0]);
            dcState[1] += dcCoef * (wetR - dcState[1]);
            wetL -= dcState[0];
            wetR -= dcState[1];

            left[n] = wetA * wetL + wetB * wetR;
            if (right != nullptr)
                right[n] = wetA * wetR + wetB * wetL;

            if (++writePos >= lineLength)
                writePos = 0;
            if (++prePos >= preLength)
                prePos = 0;
            phase += phaseStep;
            if (phase > 1.0e6)
                phase -= 2.0 * 3.141592653589793 * 1.0e5;
        }
    }

private:
    static constexpr int taps = 8;

    static void hadamard (std::array<float, lines>& x)
    {
        for (int h = 1; h < lines; h *= 2)
            for (int i = 0; i < lines; i += 2 * h)
                for (int j = i; j < i + h; ++j)
                {
                    const auto a = x[(size_t) j], b = x[(size_t) j + h];
                    x[(size_t) j] = a + b;
                    x[(size_t) j + h] = a - b;
                }
        for (auto& v : x)
            v *= 0.25f; // (1 / sqrt 16: the matrix keeps the energy)
    }

    void setUp (const Params& p)
    {
        if (p.size == lastSize && p.damping == lastDamping && p.bass == lastBass)
            return;
        lastSize = p.size;
        lastDamping = p.damping;
        lastBass = p.bass;
        const auto size = std::clamp (p.size, 0.0f, 1.0f);
        const auto dims = std::sqrt (0.15f + 0.85f * size); // (the room's dimensions)
        // Line lengths: mutually prime-ish, 29 to 97 ms at SIZE 1.
        static constexpr float base[lines] { 29.3f, 31.7f, 36.1f, 39.7f, 43.3f, 47.9f, 51.1f, 55.7f,
                                             59.3f, 63.1f, 67.9f, 71.3f, 77.1f, 83.9f, 89.3f, 97.1f };
        const auto maxLine = (float) delay[0].size() - 4.0f;
        const auto t60 = decaySeconds (size);
        const auto t60High = t60 / (1.0f + 7.0f * std::clamp (p.damping, 0.0f, 1.0f));
        const auto t60Low = t60 * std::pow (2.0f, 2.0f * std::clamp (p.bass, 0.0f, 1.0f) - 1.0f);
        for (int i = 0; i < lines; ++i)
        {
            const auto samples = std::min (maxLine, base[i] * 0.001f * dims * (float) sampleRate);
            lineDelay[(size_t) i] = samples;
            const auto gain = [&] (float t) { return std::min (0.9995f, std::pow (10.0f, -3.0f * samples / (t * (float) sampleRate))); };
            gLow[(size_t) i] = gain (t60Low);
            gMid[(size_t) i] = gain (t60);
            gHigh[(size_t) i] = gain (t60High);
        }
        // Early reflections: 5 to 80 ms (x dims), falling 1/distance.
        static constexpr float tapMs[taps] { 5.3f, 9.1f, 14.7f, 21.3f, 29.9f, 41.1f, 57.7f, 79.3f };
        for (int t = 0; t < taps; ++t)
        {
            tapDelay[t] = (int) (tapMs[t] * 0.001f * dims * (float) sampleRate);
            tapGain[t] = 0.35f * 5.3f / (tapMs[t] + 5.0f);
        }
        // (The wet's level about the same at any SIZE: a longer tail sums more;
        // about as loud as the dry at MIX 1, so WET ON TOP reaches a big room.)
        outGain = 1.5f / std::sqrt (std::max (0.2f, t60));
    }

    double sampleRate = 48000.0, phase = 0.0;
    std::array<std::vector<float>, lines> delay;
    std::vector<float> pre;
    std::array<float, lines> lineDelay {}, gLow {}, gMid {}, gHigh {}, lowState {}, highState {};
    std::array<float, 2> dcState {};
    int tapDelay[taps] {};
    float tapGain[taps] {};
    float lpLowCoef = 0.0f, lpHighCoef = 0.0f, dcCoef = 0.0f, outGain = 0.5f;
    float lastSize = -1.0f, lastDamping = -1.0f, lastBass = -1.0f;
    int writePos = 0, prePos = 0;
};
