#pragma once

#include <algorithm>
#include <array>
#include <cmath>

#include "ModalPianoTable.h"

// After key-up on a version 6 table (2026-12-06, tools/modal_release.py):
// the drop measured per key in octave bands (Entry::releaseDrop), blended
// over the note's four corners at note-on, played at each slot's frequency
// and scaled by DAMPER (0.5 as recorded, 0 rings on, 1 twice the drop); and
// the key-off noise, a burst per noise band started at key-up. A table
// without them (versions 1-5) keeps ModalPiano's DAMPER rule: active() false.
struct ModalPianoRelease
{
    static constexpr int maxBands = 12, maxTimes = 16;
    static constexpr int noiseBands = ModalPianoTable::noiseBandCount;

    bool active() const { return bandCount > 0; }

    // entries/weights: the note's corners (lo/hi note x lo/hi velocity).
    void setUp (const ModalPianoTable& table, const std::array<const ModalPianoTable::Entry*, 4>& entries,
                const std::array<float, 4>& weights, float levelOffset, double sampleRate, int blockSize)
    {
        bandCount = timeCount = 0;
        std::fill (std::begin (keyOffVariance), std::end (keyOffVariance), 0.0f);
        const auto bands = (int) table.releaseBands.size(), times = (int) table.releaseTimes.size();
        if (! table.measuredRelease() || bands < 2 || bands > maxBands || times > maxTimes)
            return;
        for (const auto* e : entries)
            if (e->releaseDrop.size() != (size_t) (bands * times))
                return;
        bandCount = bands;
        timeCount = times;
        log2Low = std::log2 (table.releaseBands.front());
        for (int t = 0; t < times; ++t)
            timesNow[t] = table.releaseTimes[(size_t) t];
        for (int b = 0; b < bands; ++b)
            for (int t = 0; t < times; ++t)
            {
                auto drop = 0.0f;
                for (int i = 0; i < 4; ++i)
                    drop += weights[(size_t) i] * entries[(size_t) i]->releaseDrop[(size_t) (b * times + t)];
                drops[b * maxTimes + t] = drop;
            }
        const auto toVariance = (float) ModalPianoTable::noiseFftSize / 6.0f * (float) (sampleRate / table.rate) / 0.6931472f;
        for (int b = 0; b < noiseBands; ++b)
        {
            auto db = 0.0f, fall = 0.0f;
            for (int i = 0; i < 4; ++i)
            {
                const auto& e = *entries[(size_t) i];
                const auto has = (size_t) b < e.keyOffDb.size();
                db += weights[(size_t) i] * (has ? e.keyOffDb[(size_t) b] : -160.0f);
                fall += weights[(size_t) i] * (has ? e.keyOffFall[(size_t) b] : 0.0f);
            }
            db += levelOffset;
            keyOffVariance[b] = db < -175.0f ? 0.0f : std::pow (10.0f, db / 10.0f) * toVariance;
            keyOffFactor[b] = std::pow (10.0f, -std::max (0.0f, fall) * (float) (blockSize / sampleRate) / 10.0f);
        }
    }

    // Each band's drop (dB, as an amount to take off) this long after key-up;
    // false (nothing set) on a table without it.
    bool at (float releasedFor, float damper)
    {
        if (! active())
            return false;
        const auto n = timeCount;
        auto j = 0;
        while (j < n && timesNow[j] < releasedFor)
            ++j;
        for (int b = 0; b < bandCount; ++b)
        {
            const auto* row = drops + b * maxTimes;
            float drop;
            if (j == 0)
                drop = row[0] * releasedFor / std::max (1.0e-4f, timesNow[0]);
            else if (j < n)
                drop = row[j - 1] + (releasedFor - timesNow[j - 1]) / (timesNow[j] - timesNow[j - 1]) * (row[j] - row[j - 1]);
            else // (past the last time: its last fall carries on)
            {
                const auto fall = n > 1 ? std::min (0.0f, (row[n - 1] - row[n - 2]) / (timesNow[n - 1] - timesNow[n - 2])) : 0.0f;
                drop = row[n - 1] + fall * (releasedFor - timesNow[n - 1]);
            }
            bandDrop[b] = std::max (0.0f, -drop) * damper * 2.0f;
        }
        return true;
    }

    // The drop at a slot's frequency (log between the bands, flat past them).
    float dropAt (float hz) const
    {
        const auto x = std::clamp (std::log2 (std::max (1.0f, hz)) - log2Low, 0.0f, (float) (bandCount - 1));
        const auto i = std::min ((int) x, bandCount - 2);
        return bandDrop[i] + (x - (float) i) * (bandDrop[i + 1] - bandDrop[i]);
    }

    static float noiseBandHz (int b)
    {
        const auto lo = std::max (125.0f, ModalPianoTable::noiseBands[b][0]), hi = ModalPianoTable::noiseBands[b][1];
        return std::sqrt (lo * hi);
    }

    // The key-off burst into the voice's burst (no dampers, no felt
    // landing: DAMPER 0 has none, 0.5 up all of it). True if any started.
    bool startKeyOff (float damper, float* burstVariance, float* burstFactor) const
    {
        if (! active())
            return false;
        const auto gain = std::min (1.0f, damper * 2.0f);
        auto any = false;
        for (int b = 0; b < noiseBands; ++b)
            if (keyOffVariance[b] > 0.0f)
            {
                burstVariance[b] += keyOffVariance[b] * gain * gain;
                burstFactor[b] = keyOffFactor[b];
                any = true;
            }
        return any;
    }

private:
    int bandCount = 0, timeCount = 0;
    float timesNow[maxTimes] {}, log2Low = 0.0f;
    float drops[maxBands * maxTimes] {};
    float bandDrop[maxBands] {};
    float keyOffVariance[noiseBands] {}, keyOffFactor[noiseBands] {};
};
