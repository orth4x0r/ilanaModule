// K6: the fitted piano and guitar parts (Grand String, Grand Board (Fitted),
// Hammer (Grand), Nylon String, Guitar Box (Fitted), Pluck (Nylon);
// src/dsp/ModalEngineParts.cpp), fitted to the Modal Piano's and Modal
// Guitar's tables the way the strings were fitted to Spitfire. Included by
// TableTest.cpp; ILANA_TEST_ONLY=k6 runs only these (a few seconds: the
// parts are there and sane, their choice indices appended, the kit piano's
// and kit guitar's level error against the tables under a bound).
//
// ILANA_K6_FIT=1 runs the fit itself (minutes) and prints the fitted
// numbers as C++ initialisers for ModalEngineParts.cpp, then the score:
// ILANA_K6_SCORE=1 only the score (kit against table, and the Modal Piano /
// Modal Guitar engines against their own tables for comparison).
// ILANA_K6_CLIPS=<dir> writes the blind-vote WAVs (48 kHz, 24-bit).
//
// The measure is the tables' own (tools/build_modal_piano.py, analyse): at
// each of the table's times a Hann frame round it (8192 points, 16384 under
// 60 Hz; the grand's early frames shorter while they still resolve the
// partials), each partial's level the largest bin within 0.2 of the note's
// pitch of it. A render is made at the table's own rate so the frames match.
// The error of a note and velocity: |rendered - table| in dB, averaged over
// its partials and times, both held up to a floor 60 dB under its loudest
// partial at the first time (so a partial both have lost counts as equal),
// after one offset for the note (its level, which the score keeps apart:
// "shape" is timbre and decay, "level" adds the loudness over the keyboard
// and velocity with one offset for the whole instrument).

#include "dsp/ModalEngine.h"
#include "dsp/ModalEngineParts.h"
#include "dsp/ModalPiano.h"
#include "dsp/ModalPianoTable.h"
#include "processor/ModalParts.h"

#include <atomic>
#include <set>
#include <numeric>
#include <thread>

namespace ModalFitLab
{
inline double noteHz (int note) { return 440.0 * std::exp2 ((note - 69) / 12.0); }

struct Instrument
{
    const ModalPianoTable* table = nullptr;
    bool guitar = false;
    double rate = 44100.0;
    int firstTime = 0;    // the first table time scored (the guitar's early ones are a fitted pluck, not measured)
    bool shortEarly = true;   // the grand's early frames are shorter (build_modal_piano.py)
};

inline Instrument grand() { return { &ModalPianoTable::get(), false, (double) ModalPianoTable::get().rate, 0, true }; }
inline Instrument nylon()
{
    const auto& t = ModalPianoTable::guitar();
    return { &t, true, (double) t.rate, t.lateTime, false };
}

// The magnitude spectrum of a Hann frame of `size` from `start` (zero past the end), as build_modal_piano.py's spectrum().
inline std::vector<float> spectrum (const std::vector<float>& x, int start, int size)
{
    const auto order = (int) std::lround (std::log2 ((double) size));
    juce::dsp::FFT fft (order);
    std::vector<float> data ((size_t) (2 * size), 0.0f);
    auto windowSum = 0.0;
    for (int i = 0; i < size; ++i)
    {
        const auto w = 0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * i / (size - 1));
        windowSum += w;
        const auto at = (size_t) (start + i);
        if (start + i >= 0 && at < x.size())
            data[(size_t) i] = (float) (w * x[at]);
    }
    fft.performFrequencyOnlyForwardTransform (data.data());
    std::vector<float> mag ((size_t) (size / 2 + 1));
    for (size_t k = 0; k < mag.size(); ++k)
        mag[k] = (float) (data[k] * 2.0 / windowSum);
    return mag;
}

// Each frequency's level (dB) at each table time from `firstTime` on: [k * times + t] (times before firstTime left at -160).
inline std::vector<float> measure (const Instrument& in, const std::vector<float>& x, double f0, const std::vector<double>& freqs)
{
    const auto& times = in.table->times;
    const auto count = (int) times.size();
    const auto size = f0 < 60.0 ? 16384 : 8192;
    const auto half = juce::jmax (2.0, 0.2 * f0);
    std::vector<float> levels (freqs.size() * (size_t) count, -160.0f);
    for (int t = in.firstTime; t < count; ++t)
    {
        const auto when = (double) times[(size_t) t];
        auto use = size;
        if (in.shortEarly && (int) (when * in.rate) < size / 2)
        {
            const auto shorter = 1 << (int) std::floor (std::log2 (juce::jmax (2.0, 2.0 * when * in.rate)));
            if (shorter < size && shorter * f0 / in.rate >= 6.0)
                use = shorter;
        }
        const auto mag = spectrum (x, juce::jmax (0, (int) (when * in.rate) - use / 2), use);
        const auto binHz = in.rate / use;
        for (size_t k = 0; k < freqs.size(); ++k)
        {
            const auto lo = juce::jmax (0, (int) std::floor ((freqs[k] - half) / binHz) + 1);
            const auto hi = juce::jmin ((int) mag.size() - 1, (int) std::ceil ((freqs[k] + half) / binHz) - 1);
            auto peak = 0.0f;
            for (int b = lo; b <= hi; ++b)
                peak = juce::jmax (peak, mag[(size_t) b]);
            if (hi < lo)
                peak = mag[(size_t) juce::jlimit (0, (int) mag.size() - 1, (int) std::lround (freqs[k] / binHz))];
            levels[k * (size_t) count + (size_t) t] = (float) (20.0 * std::log10 (peak + 1.0e-9));
        }
    }
    return levels;
}

// The table's body modes' levels as build_modal_piano.py's mode_levels() reads them: a 16384-point frame
// round each time, the largest bin within 4 Hz. [m * times + t].
inline std::vector<float> measureModes (const Instrument& in, const std::vector<float>& x, const std::vector<double>& hz)
{
    const auto& times = in.table->times;
    const auto count = (int) times.size();
    constexpr int size = 16384;
    std::vector<float> levels (hz.size() * (size_t) count, -160.0f);
    for (int t = in.firstTime; t < count; ++t)
    {
        const auto mag = spectrum (x, juce::jmax (0, (int) ((double) times[(size_t) t] * in.rate) - size / 2), size);
        const auto binHz = in.rate / size;
        for (size_t m = 0; m < hz.size(); ++m)
        {
            auto peak = 0.0f;
            for (int b = juce::jmax (0, (int) std::floor ((hz[m] - 4.0) / binHz) + 1); b <= juce::jmin ((int) mag.size() - 1, (int) std::ceil ((hz[m] + 4.0) / binHz) - 1); ++b)
                peak = juce::jmax (peak, mag[(size_t) b]);
            levels[m * (size_t) count + (size_t) t] = (float) (20.0 * std::log10 (peak + 1.0e-9));
        }
    }
    return levels;
}

// ---- Renders ------------------------------------------------------------------

inline float& labDampValue() { static float value = 0.35f; return value; }
inline float labDamp() { return labDampValue(); }
inline float& labHammer() { static float value = 0.5f; return value; }
inline double& labBodyRingCapValue() { static double value = 30.0; return value; }
inline double labBodyRingCap() { return labBodyRingCapValue(); }

struct KitParts
{
    const ModalPart* exciter = nullptr;
    const ModalPart* string = nullptr;
    const ModalPart* body = nullptr;
};

// The kit at the Physical card's defaults (DECAY 0.75, DAMP 0.35, STIFF 0, POSITION 0, HAMMER 0.5,
// SIZE and SCALE x1), the key held; its string's modes' Hz (as the engine plays them) in `hz`.
inline std::vector<float> renderKit (const KitParts& parts, double rate, double f0, float velocity, double seconds,
                                     std::vector<double>* hz = nullptr, double held = 1.0e9, float hammer = -1.0f)
{
    auto engine = std::make_unique<ModalEngine>();
    engine->prepare (rate);
    engine->setParts (*parts.exciter, *parts.string, *parts.body);
    engine->setParams (0.75f, labDamp(), 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, hammer < 0.0f ? labHammer() : hammer, 0.0f, false);
    engine->setShape (1.0f, 1.0f);
    engine->setNote (f0);
    engine->trigger (velocity, 0.37f);
    std::vector<float> out ((size_t) (seconds * rate));
    const auto heldSamples = (size_t) juce::jmin (held * rate, 1.0e12);
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = engine->process (0.0f, i < heldSamples);
    if (hz != nullptr)
    {
        hz->clear();
        for (int n = 0; n < engine->modeCount(); ++n)
            hz->push_back (engine->modeFrequency (n));
    }
    return out;
}

// The Modal Piano / Modal Guitar engine as it replays its table (the K3b knobs untouched), left channel.
inline std::vector<float> renderReplay (const Instrument& in, int note, float velocity, double seconds, double held = 1.0e9)
{
    auto piano = std::make_unique<ModalPiano>();
    piano->prepare (in.rate);
    piano->setTable (*in.table);
    piano->setShape (1.0f, 1.0f);
    piano->setParams (0.5f, 0.0f, 0.5f, 0.5f, 0.5f, false);
    piano->setNote (noteHz (note), note);
    piano->trigger (velocity, 0.37f);
    std::vector<float> out ((size_t) (seconds * in.rate));
    const auto heldSamples = (size_t) juce::jmin (held * in.rate, 1.0e12);
    for (size_t i = 0; i < out.size(); ++i)
    {
        const auto middle = piano->process (i < heldSamples);
        out[i] = middle + piano->side();
    }
    return out;
}

// Runs job (i) for i in [0, count) on a few threads.
template <typename Job>
void parallel (int count, Job&& job)
{
    std::atomic<int> next { 0 };
    const auto threads = juce::jlimit (1, 4, (int) std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (int w = 0; w < threads; ++w)
        pool.emplace_back ([&] { for (int i; (i = next++) < count;) job (i); });
    for (auto& thread : pool)
        thread.join();
}

// ---- The score -------------------------------------------------------------------

// One note and velocity measured: the table's levels and the render's, [k * times + t].
struct Cell
{
    int noteIndex = 0, velocityIndex = 0, partials = 0;
    std::vector<float> table, rendered;
    std::vector<double> modeHz;                   // the table's body modes on this note (not the strings')
    std::vector<float> modeTable, modeRendered;   // their levels, [m * times + t]
    double floor = -160.0, offset = 0.0;
    double powerOffset = 0.0;   // the same in power (all partials summed per time, to 0.3 s): the loudness a register and velocity fit to
};

inline double secondsFor (const Instrument& in) { return (double) in.table->times.back() + 0.25; }

// The table's levels for entry (n, v) and the render's at its own partials' Hz (`hz`: else the table's).
inline Cell measureCell (const Instrument& in, int n, int v, const std::vector<float>& audio, const std::vector<double>* hz, bool withModes = false)
{
    const auto& e = in.table->at (n, v);
    const auto f0 = noteHz (e.note);
    const auto times = (int) in.table->times.size();
    Cell c;
    c.noteIndex = n;
    c.velocityIndex = v;
    c.partials = e.partials;
    std::vector<double> freqs;
    for (int k = 0; k < e.partials; ++k)
        freqs.push_back (hz != nullptr && k < (int) hz->size() ? (*hz)[(size_t) k] : (double) e.ratios[(size_t) k] * f0);
    c.table.assign (e.levels.begin(), e.levels.begin() + (size_t) (e.partials * times));
    c.rendered = measure (in, audio, f0, freqs);
    // A partial the render does not play (past its modes or the top): nothing there.
    if (hz != nullptr)
        for (int k = (int) hz->size(); k < e.partials; ++k)
            for (int t = 0; t < times; ++t)
                c.rendered[(size_t) (k * times + t)] = -160.0f;
    auto loudest = -200.0;
    for (int k = 0; k < e.partials; ++k)
        loudest = juce::jmax (loudest, (double) c.table[(size_t) (k * times + in.firstTime)]);
    c.floor = loudest - 60.0;
    for (size_t m = 0; m < e.modes.size(); ++m)
        if (e.modeKind.empty() || e.modeKind[m] != ModalPianoTable::stringMode)
        {
            c.modeHz.push_back ((double) e.modes[m]);
            c.modeTable.insert (c.modeTable.end(), e.modeLevels.begin() + (std::ptrdiff_t) (m * (size_t) times),
                                e.modeLevels.begin() + (std::ptrdiff_t) ((m + 1) * (size_t) times));
        }
    if (withModes)
        c.modeRendered = measureModes (in, audio, c.modeHz);
    return c;
}

// The note's offset: the mean of table - render over the early cells (to 0.3 s) the table has over its floor.
inline void alignCell (const Instrument& in, Cell& c)
{
    const auto times = (int) in.table->times.size();
    auto sum = 0.0;
    auto count = 0;
    for (int k = 0; k < c.partials; ++k)
        for (int t = in.firstTime; t < times && in.table->times[(size_t) t] <= 0.31f; ++t)
        {
            const auto i = (size_t) (k * times + t);
            if (c.table[i] > c.floor && c.rendered[i] > -150.0f)
            {
                sum += c.table[i] - c.rendered[i];
                ++count;
            }
        }
    c.offset = count > 0 ? sum / count : 0.0;
    auto powerSum = 0.0;
    auto powerCount = 0;
    for (int t = in.firstTime; t < times && in.table->times[(size_t) t] <= 0.31f; ++t)
    {
        auto table = 1.0e-30, rendered = 1.0e-30;
        for (int k = 0; k < c.partials; ++k)
        {
            const auto i = (size_t) (k * times + t);
            table += std::pow (10.0, c.table[i] / 10.0);
            rendered += std::pow (10.0, c.rendered[i] / 10.0);
        }
        powerSum += 10.0 * std::log10 (table / rendered);
        ++powerCount;
    }
    c.powerOffset = powerCount > 0 ? powerSum / powerCount : 0.0;
}

// The cell's mean |error| (dB) with the render moved by `offset`.
inline double cellError (const Instrument& in, const Cell& c, double offset)
{
    const auto times = (int) in.table->times.size();
    auto sum = 0.0;
    auto count = 0;
    for (int k = 0; k < c.partials; ++k)
        for (int t = in.firstTime; t < times; ++t)
        {
            const auto i = (size_t) (k * times + t);
            const auto a = juce::jmax (c.floor, (double) c.table[i]);
            const auto b = juce::jmax (c.floor, (double) c.rendered[i] + offset);
            if (a <= c.floor && b <= c.floor)
                continue;
            sum += std::abs (a - b);
            ++count;
        }
    return count > 0 ? sum / count : 0.0;
}

struct Score
{
    double shape = 0.0, level = 0.0;          // dB (see the top)
    std::vector<double> byTime, byBand;       // shape by table time, by partial (1, 2, 3-4, 5-8, 9-16, 17-32, 33-64, 65+)
    std::vector<double> byNote, byVelocity;   // shape, by fit note and by velocity
    std::vector<int> notes;
};

inline Score score (const Instrument& in, std::vector<Cell>& cells, const std::vector<int>& noteIndices)
{
    Score s;
    const auto velocities = (int) in.table->velocities.size();
    s.notes = noteIndices;
    s.byNote.assign (noteIndices.size(), 0.0);
    s.byVelocity.assign ((size_t) velocities, 0.0);
    auto global = 0.0;
    for (auto& c : cells)
    {
        alignCell (in, c);
        global += c.offset / (double) cells.size();
    }
    {
        const auto times = (int) in.table->times.size();
        std::vector<double> timeSum ((size_t) times, 0.0), timeCount ((size_t) times, 0.0), bandSum (8, 0.0), bandCount (8, 0.0);
        for (const auto& c : cells)
            for (int k = 0; k < c.partials; ++k)
                for (int t = in.firstTime; t < times; ++t)
                {
                    const auto i = (size_t) (k * times + t);
                    const auto a = juce::jmax (c.floor, (double) c.table[i]);
                    const auto b = juce::jmax (c.floor, (double) c.rendered[i] + c.offset);
                    if (a <= c.floor && b <= c.floor)
                        continue;
                    const auto band = (size_t) juce::jmin (7, (int) std::ceil (std::log2 (k + 1.0)));
                    timeSum[(size_t) t] += std::abs (a - b), timeCount[(size_t) t] += 1.0;
                    bandSum[band] += std::abs (a - b), bandCount[band] += 1.0;
                }
        for (int t = 0; t < times; ++t)
            s.byTime.push_back (timeSum[(size_t) t] / juce::jmax (1.0, timeCount[(size_t) t]));
        for (int b = 0; b < 8; ++b)
            s.byBand.push_back (bandSum[(size_t) b] / juce::jmax (1.0, bandCount[(size_t) b]));
    }
    for (auto& c : cells)
    {
        const auto e = cellError (in, c, c.offset);
        s.shape += e / (double) cells.size();
        s.level += cellError (in, c, global) / (double) cells.size();
        const auto at = (size_t) (std::find (noteIndices.begin(), noteIndices.end(), c.noteIndex) - noteIndices.begin());
        if (at < s.byNote.size())
            s.byNote[at] += e / velocities;
        s.byVelocity[(size_t) c.velocityIndex] += e * velocities / (double) cells.size();
    }
    return s;
}

inline std::vector<int> everyNth (const Instrument& in, int step)
{
    std::vector<int> list;
    for (int n = 0; n < (int) in.table->notes.size(); n += step)
        list.push_back (n);
    if (list.back() != (int) in.table->notes.size() - 1)
        list.push_back ((int) in.table->notes.size() - 1);
    return list;
}

// Every (note, velocity) of `noteIndices` rendered by `render (note, velocity, hz)` and measured.
template <typename Render>
std::vector<Cell> measureAll (const Instrument& in, const std::vector<int>& noteIndices, Render&& render, bool withModes = false)
{
    const auto velocities = (int) in.table->velocities.size();
    std::vector<Cell> cells (noteIndices.size() * (size_t) velocities);
    parallel ((int) cells.size(), [&] (int i)
    {
        const auto n = noteIndices[(size_t) i / (size_t) velocities];
        const auto v = i % velocities;
        std::vector<double> hz;
        bool useHz = false;
        const auto audio = render (n, v, hz, useHz);
        cells[(size_t) i] = measureCell (in, n, v, audio, useHz ? &hz : nullptr, withModes);
    });
    return cells;
}

inline float velocityOf (const Instrument& in, int v) { return (float) in.table->velocities[(size_t) v] / 127.0f; }

inline std::vector<Cell> measureKit (const Instrument& in, const KitParts& parts, const std::vector<int>& noteIndices, bool withModes = false)
{
    return measureAll (in, noteIndices, [&] (int n, int v, std::vector<double>& hz, bool& useHz)
    {
        useHz = true;
        return renderKit (parts, in.rate, noteHz (in.table->notes[(size_t) n]), velocityOf (in, v), secondsFor (in), &hz);
    }, withModes);
}

inline std::vector<Cell> measureReplay (const Instrument& in, const std::vector<int>& noteIndices, bool withModes = false)
{
    return measureAll (in, noteIndices, [&] (int n, int v, std::vector<double>&, bool& useHz)
    {
        useHz = false;
        return renderReplay (in, in.table->notes[(size_t) n], velocityOf (in, v), secondsFor (in));
    }, withModes);
}

// The body modes' error: |rendered - table| (dB, the note's offset from its partials, both held up to its
// floor), over the modes and the times from 0.08 s, averaged over the cells.
inline double modeError (const Instrument& in, const std::vector<Cell>& cells)
{
    const auto times = (int) in.table->times.size();
    const auto from = juce::jmin (in.table->lateTime + 1, times - 1);
    auto total = 0.0;
    auto cellsWithModes = 0;
    for (const auto& c : cells)
    {
        auto sum = 0.0;
        auto count = 0;
        for (size_t m = 0; m < c.modeHz.size(); ++m)
            for (int t = from; t < times; ++t)
            {
                const auto i = m * (size_t) times + (size_t) t;
                if (i >= c.modeRendered.size())
                    continue;
                const auto a = juce::jmax (c.floor, (double) c.modeTable[i]);
                const auto b = juce::jmax (c.floor, (double) c.modeRendered[i] + c.offset);
                if (a <= c.floor && b <= c.floor)
                    continue;
                sum += std::abs (a - b);
                ++count;
            }
        if (count > 0)
        {
            total += sum / count;
            ++cellsWithModes;
        }
    }
    return cellsWithModes > 0 ? total / cellsWithModes : 0.0;
}

// ---- The fit ----------------------------------------------------------------------

// B of a stiff string from an entry's partials: (f_k / (k f_1))^2 = (1 + B k^2) / (1 + B), least squares on
// (y - 1) = B (k^2 - y) over partials 2..24.
inline double stretchOf (const ModalPianoTable::Entry& e)
{
    if (e.partials < 4)
        return 0.0;
    const auto r1 = (double) e.ratios[0];
    auto num = 0.0, den = 0.0;
    for (int k = 1; k < juce::jmin (e.partials, 24); ++k)
    {
        const auto index = (double) (k + 1);
        const auto y = std::pow ((double) e.ratios[(size_t) k] / (index * r1), 2.0);
        const auto x = index * index - y;
        num += (y - 1.0) * x;
        den += x * x;
    }
    return den > 0.0 ? juce::jlimit (0.0, 0.05, num / den) : 0.0;
}

// A note's B: its entries' over the velocities.
inline double noteStretch (const Instrument& in, int n)
{
    auto sum = 0.0;
    for (int v = 0; v < (int) in.table->velocities.size(); ++v)
        sum += stretchOf (in.table->at (n, v));
    return sum / (double) in.table->velocities.size();
}

// The string being fitted: per mode its ratio, dB and log T60 (a part's, at DECAY 0.75, SCALE x1), and
// optional registers (anchors in Hz: B, log ring scale; interpolated in log Hz, held past the ends).
struct StringFit
{
    std::vector<double> ratio, db, logRing;
    std::vector<double> anchorHz, anchorB, anchorLogRing, anchorDamp, anchorTilt, anchorDb;

    bool registers() const { return ! anchorHz.empty(); }

    // The anchors' interpolation weights at hz: (index, weight) pairs.
    std::vector<std::pair<int, double>> weightsAt (double hz) const
    {
        const auto count = (int) anchorHz.size();
        if (count == 1 || hz <= anchorHz.front())
            return { { 0, 1.0 } };
        if (hz >= anchorHz.back())
            return { { count - 1, 1.0 } };
        auto i = 0;
        while (anchorHz[(size_t) i + 1] < hz)
            ++i;
        const auto a = std::log (hz / anchorHz[(size_t) i]) / std::log (anchorHz[(size_t) i + 1] / anchorHz[(size_t) i]);
        return { { i, 1.0 - a }, { i + 1, a } };
    }

    double at (const std::vector<double>& values, double hz) const
    {
        auto sum = 0.0;
        for (const auto& [i, w] : weightsAt (hz))
            sum += w * values[(size_t) i];
        return sum;
    }

    ModalPart part (const char* name, const char* from) const
    {
        ModalPart p;
        p.kind = ModalPart::Kind::string;
        p.name = name;
        p.from = from;
        for (size_t n = 0; n < ratio.size(); ++n)
            p.modes.push_back ({ (float) ratio[n], (float) db[n], (float) std::exp (logRing[n]), 0.0f });
        for (size_t a = 0; a < anchorHz.size(); ++a)
            p.registers.push_back ({ (float) anchorHz[a], (float) anchorB[a], (float) std::exp (anchorLogRing[a]), (float) anchorDamp[a], (float) anchorTilt[a], (float) anchorDb[a] });
        return p;
    }
};

// A least-squares slope of y over x.
inline double slopeOf (const std::vector<double>& x, const std::vector<double>& y)
{
    const auto n = (double) x.size();
    auto sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        sx += x[i];
        sy += y[i];
        sxx += x[i] * x[i];
        sxy += x[i] * y[i];
    }
    const auto den = n * sxx - sx * sx;
    return den > 1.0e-12 ? (n * sxy - sx * sy) / den : 0.0;
}

// One round of the string's closed loop: from measured cells, each mode's dB moves by the early
// error and its ring time by the decay-rate error (the part's loss is 60 / T60 dB/s on top of DAMP's;
// a rate off by d dB/s moves that much). With registers the log ring splits into a per-mode and a
// per-anchor part (alternating means).
inline void correctString (const Instrument& in, StringFit& fit, const std::vector<Cell>& cells, double gain = 0.8)
{
    const auto modes = (int) fit.ratio.size();
    const auto times = (int) in.table->times.size();
    std::vector<double> dbSum ((size_t) modes, 0.0), dbCount ((size_t) modes, 0.0);
    // DAMP's loss at the lab's DAMP (dB/s over Hz^2): ModalEngine's dampLossHigh, by its factor.
    const auto dampDb = 8.685889638 * 2.0e-6 * std::exp2 ((labDamp() - 0.35) * 5.0);
    struct Target { int k; double f0, h, rate, weight; };   // h: DAMP's loss at the partial (dB/s, factor 1); rate: the total wanted
    std::vector<Target> targets;
    std::vector<std::pair<double, double>> cellTilts;   // (f0, the early error's slope over log2 (mode number))
    for (const auto& c : cells)
    {
        const auto f0 = noteHz (in.table->notes[(size_t) c.noteIndex]);
        const auto& entry = in.table->at (c.noteIndex, c.velocityIndex);
        const auto ringScale = fit.registers() ? std::exp (fit.at (fit.anchorLogRing, f0)) : 1.0;
        const auto damp = fit.registers() ? fit.at (fit.anchorDamp, f0) : 1.0;
        std::vector<double> tiltX, tiltY;
        for (int k = 0; k < juce::jmin (c.partials, modes); ++k)
        {
            auto early = 0.0;
            auto earlyCount = 0;
            std::vector<double> x, yT, yR;
            for (int t = in.firstTime; t < times; ++t)
            {
                const auto i = (size_t) (k * times + t);
                const auto T = (double) c.table[i], R = (double) c.rendered[i] + c.offset;
                if (R < -150.0)
                    continue;
                if (t < in.firstTime + 3 && T > c.floor)
                {
                    early += T - R;
                    ++earlyCount;
                }
                if (T > c.floor + 6.0 && R > c.floor + 6.0)
                {
                    x.push_back ((double) in.table->times[(size_t) t]);
                    yT.push_back (T);
                    yR.push_back (R);
                }
            }
            if (earlyCount > 0)
            {
                dbSum[(size_t) k] += early / earlyCount;
                dbCount[(size_t) k] += 1.0;
                tiltX.push_back (std::log2 (k + 1.0));
                tiltY.push_back (early / earlyCount);
            }
            if (x.size() >= 3 && x.back() - x.front() > 0.2)
            {
                const auto hz = (double) entry.ratios[(size_t) k] * f0;
                const auto h = dampDb * hz * hz;
                const auto now = 60.0 / (std::exp (fit.logRing[(size_t) k]) * ringScale) + damp * h;
                const auto sT = slopeOf (x, yT), sR = slopeOf (x, yR);
                targets.push_back ({ k, f0, h, juce::jlimit (0.5, 3000.0, now + (sR - sT)), (double) x.size() });
            }
        }
        if (tiltX.size() >= 3)
            cellTilts.push_back ({ f0, slopeOf (tiltX, tiltY) });
    }
    for (int k = 0; k < modes; ++k)
        if (dbCount[(size_t) k] > 0.0)
            fit.db[(size_t) k] += gain * dbSum[(size_t) k] / dbCount[(size_t) k];
    // Each anchor's tilt by its notes' early errors' slope over log2 (mode number), less the mean (the
    // modes' dB take that), so the dB and the tilts do not both take one slope.
    if (fit.registers() && ! cellTilts.empty())
    {
        std::vector<double> sum (fit.anchorHz.size(), 0.0), weight (fit.anchorHz.size(), 0.0);
        auto mean = 0.0;
        for (const auto& [f0, slope] : cellTilts)
            mean += slope / (double) cellTilts.size();
        for (const auto& [f0, slope] : cellTilts)
            for (const auto& [i, w] : fit.weightsAt (f0))
                sum[(size_t) i] += w * (slope - mean), weight[(size_t) i] += w;
        for (size_t i = 0; i < sum.size(); ++i)
            if (weight[i] > 0.0)
                fit.anchorTilt[i] = juce::jlimit (-24.0, 24.0, fit.anchorTilt[i] + gain * sum[i] / weight[i]);
    }
    // Ring: total rate = 60 / (ring_k ringScale (f0)) + damp (f0) h; alternating: the log rings (per mode,
    // per anchor) from the rate DAMP leaves, then each anchor's DAMP factor from the rate the rings leave.
    const auto newRing = fit.logRing;
    for (int pass = 0; pass < (fit.registers() ? 8 : 1); ++pass)
    {
        std::vector<double> sum ((size_t) modes, 0.0), weight ((size_t) modes, 0.0);
        const auto logT60 = [&] (const Target& t)
        {
            const auto damp = fit.registers() ? fit.at (fit.anchorDamp, t.f0) : 1.0;
            return std::log (60.0 / juce::jmax (1.0, t.rate - damp * t.h));
        };
        for (const auto& t : targets)
        {
            const auto rest = fit.registers() ? fit.at (fit.anchorLogRing, t.f0) : 0.0;
            sum[(size_t) t.k] += t.weight * (logT60 (t) - rest);
            weight[(size_t) t.k] += t.weight;
        }
        for (int k = 0; k < modes; ++k)
            if (weight[(size_t) k] > 0.0)
                fit.logRing[(size_t) k] = juce::jlimit (std::log (0.02), std::log (60.0), sum[(size_t) k] / weight[(size_t) k]);
        if (! fit.registers())
            break;
        const auto anchors = fit.anchorHz.size();
        std::vector<double> aSum (anchors, 0.0), aWeight (anchors, 0.0), dNum (anchors, 0.0), dDen (anchors, 0.0);
        for (const auto& t : targets)
            for (const auto& [i, w] : fit.weightsAt (t.f0))
            {
                aSum[(size_t) i] += w * t.weight * (logT60 (t) - fit.logRing[(size_t) t.k]);
                aWeight[(size_t) i] += w * t.weight;
            }
        for (size_t i = 0; i < anchors; ++i)
            if (aWeight[i] > 0.0)
                fit.anchorLogRing[i] = aSum[i] / aWeight[i];
        auto mean = 0.0;
        for (const auto value : fit.anchorLogRing)
            mean += value / (double) anchors;
        for (auto& value : fit.anchorLogRing)
            value -= mean;
        for (auto& value : fit.logRing)
            value = juce::jlimit (std::log (0.02), std::log (60.0), value + mean);
        for (const auto& t : targets)
        {
            const auto left = t.rate - 60.0 / std::exp (fit.logRing[(size_t) t.k] + fit.at (fit.anchorLogRing, t.f0));
            for (const auto& [i, w] : fit.weightsAt (t.f0))
            {
                dNum[i] += w * t.weight * left * t.h;
                dDen[i] += w * t.weight * t.h * t.h;
            }
        }
        for (size_t i = 0; i < anchors; ++i)
            if (dDen[i] > 0.0)
                fit.anchorDamp[i] = juce::jlimit (0.0, 3.0, dNum[i] / dDen[i]);
    }
    for (int k = 0; k < modes; ++k)
        fit.logRing[(size_t) k] = newRing[(size_t) k] + gain * (fit.logRing[(size_t) k] - newRing[(size_t) k]);
    for (auto& value : fit.logRing)
        value = juce::jlimit (std::log (0.02), std::log (60.0), value);
    // Untouched upper modes follow the last fitted one.
    auto lastDb = fit.db[0], lastRing = fit.logRing[0];
    for (int k = 0; k < modes; ++k)
    {
        if (dbCount[(size_t) k] > 0.0)
            lastDb = fit.db[(size_t) k], lastRing = fit.logRing[(size_t) k];
        else
            fit.db[(size_t) k] = lastDb - 1.0, fit.logRing[(size_t) k] = lastRing, lastDb -= 1.0;
    }
    // No mode stands more than 3 dB over both its neighbours: the fit would otherwise lift the modes the
    // default POSITION (0.11 of the string) leaves in a null (9, 18, 27 ...), and those would stick out
    // at any other POSITION. The part describes the string; the exciter's point stays the exciter's.
    for (int k = 1; k < modes - 1; ++k)
        fit.db[(size_t) k] = juce::jmin (fit.db[(size_t) k], juce::jmax (fit.db[(size_t) k - 1], fit.db[(size_t) k + 1]) + 3.0);
    // (The dB's overall level is free here (each note's offset takes it): matchLevel sets it.)
    const auto top = *std::max_element (fit.db.begin(), fit.db.end());
    for (auto& value : fit.db)
        value = juce::jlimit (-80.0, 0.0, value - top);
}

// The RMS (dB) of a kit's note over its first second.
inline double kitLevel (const KitParts& parts, double rate, int note, float velocity)
{
    const auto audio = renderKit (parts, rate, noteHz (note), velocity, 1.0);
    auto sum = 0.0;
    for (const auto x : audio)
        sum += (double) x * x;
    return 10.0 * std::log10 (sum / (double) audio.size() + 1.0e-30);
}

// The string's dB moved as one so the kit's C4 (the guitar's E3) at velocity 100 plays as loud as `reference`
// (K1's kit: a new part takes the level its neighbours have; the engine's quiet-mode floor is absolute).
inline void matchLevel (const Instrument& in, StringFit& fit, const KitParts& parts, const KitParts& reference)
{
    const auto note = in.guitar ? 52 : 60;
    for (int pass = 0; pass < 2; ++pass)
    {
        const auto part = fit.part ("level", "level");
        auto kit = parts;
        kit.string = &part;
        const auto difference = kitLevel (reference, in.rate, note, 100.0f / 127.0f) - kitLevel (kit, in.rate, note, 100.0f / 127.0f);
        for (auto& value : fit.db)
            value = juce::jlimit (-80.0, 24.0, value + difference);
    }
}

// The early spectrum's fit left for an exciter: every cell rendered over the early times only, its early
// error (table - render over the first three times) split into a per-note offset and a per-mode dB (what
// the string's dB takes up) by alternating means; what is left (mean |dB|) is what the exciter's
// spectrum over velocity and register gets wrong.
inline double earlyResidual (const Instrument& in, const KitParts& parts, const std::vector<int>& noteIndices, std::vector<double>* perVelocity = nullptr)
{
    const auto times = (int) in.table->times.size();
    const auto seconds = (double) in.table->times[(size_t) (in.firstTime + 2)] + 0.2;
    auto cells = measureAll (in, noteIndices, [&] (int n, int v, std::vector<double>& hz, bool& useHz)
    {
        useHz = true;
        return renderKit (parts, in.rate, noteHz (in.table->notes[(size_t) n]), velocityOf (in, v), seconds, &hz);
    });
    const auto modes = ModalPart::maxModes;
    std::vector<double> db ((size_t) modes, 0.0);
    std::vector<std::vector<double>> error (cells.size());
    for (size_t c = 0; c < cells.size(); ++c)
    {
        error[c].assign ((size_t) modes, std::nan (""));
        for (int k = 0; k < juce::jmin (modes, cells[c].partials); ++k)
        {
            auto sum = 0.0;
            auto count = 0;
            for (int t = in.firstTime; t < in.firstTime + 3; ++t)
            {
                const auto i = (size_t) (k * times + t);
                if (cells[c].table[i] > cells[c].floor && cells[c].rendered[i] > -150.0f)
                {
                    sum += cells[c].table[i] - cells[c].rendered[i];
                    ++count;
                }
            }
            if (count > 0)
                error[c][(size_t) k] = sum / count;
        }
    }
    std::vector<double> offset (cells.size(), 0.0);
    for (int pass = 0; pass < 12; ++pass)
    {
        for (size_t c = 0; c < cells.size(); ++c)
        {
            auto sum = 0.0, count = 0.0;
            for (int k = 0; k < modes; ++k)
                if (! std::isnan (error[c][(size_t) k]))
                    sum += error[c][(size_t) k] - db[(size_t) k], count += 1.0;
            offset[c] = count > 0.0 ? sum / count : 0.0;
        }
        for (int k = 0; k < modes; ++k)
        {
            auto sum = 0.0, count = 0.0;
            for (size_t c = 0; c < cells.size(); ++c)
                if (! std::isnan (error[c][(size_t) k]))
                    sum += error[c][(size_t) k] - offset[c], count += 1.0;
            db[(size_t) k] = count > 0.0 ? sum / count : 0.0;
        }
    }
    const auto velocities = (int) in.table->velocities.size();
    if (perVelocity != nullptr)
        perVelocity->assign ((size_t) velocities, 0.0);
    std::vector<double> velocityCount ((size_t) velocities, 0.0);
    auto sum = 0.0, count = 0.0;
    for (size_t c = 0; c < cells.size(); ++c)
        for (int k = 0; k < modes; ++k)
            if (! std::isnan (error[c][(size_t) k]))
            {
                const auto e = std::abs (error[c][(size_t) k] - offset[c] - db[(size_t) k]);
                sum += e, count += 1.0;
                if (perVelocity != nullptr)
                    (*perVelocity)[(size_t) cells[c].velocityIndex] += e, velocityCount[(size_t) cells[c].velocityIndex] += 1.0;
            }
    if (perVelocity != nullptr)
        for (int v = 0; v < velocities; ++v)
            (*perVelocity)[(size_t) v] /= juce::jmax (1.0, velocityCount[(size_t) v]);
    if (juce::SystemStats::getEnvironmentVariable ("ILANA_K6_TILTPROBE", "").isNotEmpty())
    {
        // (What a per-note tilt over log2 (k) could take: the cells' own slopes, then per note over the velocities.)
        std::map<int, std::vector<double>> slopes;
        for (size_t c = 0; c < cells.size(); ++c)
        {
            std::vector<double> x, y;
            for (int k = 0; k < modes; ++k)
                if (! std::isnan (error[c][(size_t) k]))
                    x.push_back (std::log2 (k + 1.0)), y.push_back (error[c][(size_t) k] - offset[c] - db[(size_t) k]);
            slopes[cells[c].noteIndex].push_back (x.size() > 2 ? slopeOf (x, y) : 0.0);
        }
        auto left = 0.0, leftCount = 0.0;
        for (size_t c = 0; c < cells.size(); ++c)
        {
            const auto& list = slopes[cells[c].noteIndex];
            auto slope = 0.0;
            for (const auto value : list)
                slope += value / (double) list.size();
            std::vector<double> x, y;
            for (int k = 0; k < modes; ++k)
                if (! std::isnan (error[c][(size_t) k]))
                    x.push_back (std::log2 (k + 1.0)), y.push_back (error[c][(size_t) k] - offset[c] - db[(size_t) k]);
            const auto mx = std::accumulate (x.begin(), x.end(), 0.0) / juce::jmax<double> (1.0, (double) x.size());
            for (size_t i = 0; i < x.size(); ++i)
                left += std::abs (y[i] - slope * (x[i] - mx)), leftCount += 1.0;
        }
        std::cout << "INFO: K6 tilt probe: residual " << sum / juce::jmax (1.0, count) << " dB, with a per-note tilt " << left / juce::jmax (1.0, leftCount) << " dB; slopes by note:";
        for (auto& [n, list] : slopes)
            std::cout << " " << in.table->notes[(size_t) n] << ":" << juce::String (std::accumulate (list.begin(), list.end(), 0.0) / (double) list.size(), 1);
        std::cout << std::endl;
    }
    return count > 0.0 ? sum / count : 0.0;
}

// ---- The body ---------------------------------------------------------------------

// One table mode seen on a note: Hz, its level 0.08 s in against the note's loudest partial then, T60.
struct SeenMode { double hz, db, t60; int note; };

inline std::vector<SeenMode> seenModes (const Instrument& in)
{
    const auto& table = *in.table;
    const auto times = (int) table.times.size();
    const auto early = juce::jmin (table.lateTime + 1, times - 1);   // (0.08 s)
    const auto top = (int) table.velocities.size() - 1;
    std::vector<SeenMode> seen;
    for (int n = 0; n < (int) table.notes.size(); ++n)
    {
        const auto& e = table.at (n, top);
        auto loudest = -200.0;
        for (int k = 0; k < e.partials; ++k)
            loudest = juce::jmax (loudest, (double) e.levels[(size_t) (k * times + early)]);
        for (size_t m = 0; m < e.modes.size(); ++m)
        {
            if (! e.modeKind.empty() && e.modeKind[m] == ModalPianoTable::stringMode)
                continue;
            const auto at = (double) e.modeLevels[m * (size_t) times + (size_t) early];
            std::vector<double> x, y;
            for (int t = early; t < times; ++t)
                if (const auto level = (double) e.modeLevels[m * (size_t) times + (size_t) t]; level > at - 50.0 && level > -150.0)
                    x.push_back ((double) table.times[(size_t) t]), y.push_back (level);
            const auto slope = x.size() >= 3 ? slopeOf (x, y) : -60.0;
            seen.push_back ({ (double) e.modes[m], at - loudest, slope < -1.0 ? juce::jmin (30.0, -60.0 / slope) : 30.0, e.note });
        }
    }
    std::sort (seen.begin(), seen.end(), [] (const SeenMode& a, const SeenMode& b) { return a.hz < b.hz; });
    return seen;
}

// The body: the table's modes merged across notes (a cluster: modes within `tolerance` (relative) of its
// running mean), each cluster kept when at least `least` notes ring it; its Hz the median, its dB the mean
// level against the notes' loudest partial, its T60 the median (held to 0.2..30 s). The most common (then
// loudest) 64, by Hz.
inline ModalPart clusterBody (const Instrument& in, const char* name, const char* from, double tolerance = 0.012, int least = 2)
{
    const auto seen = seenModes (in);
    struct Cluster { std::vector<double> hz, db, t60; std::set<int> notes; double mean = 0.0; };
    std::vector<Cluster> clusters;
    for (const auto& m : seen)
    {
        if (clusters.empty() || m.hz > clusters.back().mean * (1.0 + tolerance))
            clusters.push_back ({});
        auto& c = clusters.back();
        c.hz.push_back (m.hz);
        c.db.push_back (m.db);
        c.t60.push_back (m.t60);
        c.notes.insert (m.note);
        c.mean = std::accumulate (c.hz.begin(), c.hz.end(), 0.0) / (double) c.hz.size();
    }
    struct Kept { ModalMode mode; double score; };
    std::vector<Kept> kept;
    for (auto& c : clusters)
    {
        if ((int) c.notes.size() < least)
            continue;
        std::sort (c.hz.begin(), c.hz.end());
        std::sort (c.t60.begin(), c.t60.end());
        const auto db = std::accumulate (c.db.begin(), c.db.end(), 0.0) / (double) c.db.size();
        kept.push_back ({ { (float) c.hz[c.hz.size() / 2], (float) db, (float) juce::jlimit (0.2, labBodyRingCap(), c.t60[c.t60.size() / 2]), 0.0f },
                          (double) c.notes.size() + db / 100.0 });
    }
    std::sort (kept.begin(), kept.end(), [] (const Kept& a, const Kept& b) { return a.score > b.score; });
    if ((int) kept.size() > ModalPart::maxModes)
        kept.resize ((size_t) ModalPart::maxModes);
    ModalPart body;
    body.kind = ModalPart::Kind::body;
    body.name = name;
    body.from = from;
    body.fixedPitch = true;
    auto loudest = -200.0f;
    for (const auto& k : kept)
        loudest = juce::jmax (loudest, k.mode.db);
    for (const auto& k : kept)
    {
        auto mode = k.mode;
        mode.db -= loudest;
        body.modes.push_back (mode);
    }
    std::sort (body.modes.begin(), body.modes.end(), [] (const ModalMode& a, const ModalMode& b) { return a.freq < b.freq; });
    ModalEngineParts::normaliseBody (body);
    return body;
}

// One round of the body's closed loop: each table mode seen on a note goes to the body mode nearest it
// (within 2 %); a body mode's dB moves by its notes' mean early error (0.08 s on, three times) and its
// ring time by the decay-rate error, as the string's. Cells need their offsets (score) and mode levels.
inline void correctBody (const Instrument& in, ModalPart& body, const std::vector<Cell>& cells, double gain = 0.7)
{
    const auto times = (int) in.table->times.size();
    const auto from = juce::jmin (in.table->lateTime + 1, times - 1);
    const auto count = body.modes.size();
    std::vector<double> dbSum (count, 0.0), dbCount (count, 0.0), rateSum (count, 0.0), rateCount (count, 0.0);
    for (const auto& c : cells)
        for (size_t m = 0; m < c.modeHz.size(); ++m)
        {
            auto best = count;
            auto bestDistance = 0.02;
            for (size_t j = 0; j < count; ++j)
                if (const auto d = std::abs (std::log ((double) body.modes[j].freq / c.modeHz[m])); d < bestDistance)
                    best = j, bestDistance = d;
            if (best == count)
                continue;
            auto early = 0.0;
            auto earlyCount = 0;
            std::vector<double> x, yT, yR;
            for (int t = from; t < times; ++t)
            {
                const auto i = m * (size_t) times + (size_t) t;
                const auto T = (double) c.modeTable[i], R = (double) c.modeRendered[i] + c.offset;
                if (t < from + 3 && T > c.floor)
                    early += T - R, ++earlyCount;
                if (T > c.floor + 6.0 && R > c.floor + 6.0)
                    x.push_back ((double) in.table->times[(size_t) t]), yT.push_back (T), yR.push_back (R);
            }
            if (earlyCount > 0)
                dbSum[best] += early / earlyCount, dbCount[best] += 1.0;
            if (x.size() >= 3 && x.back() - x.front() > 0.2)
                rateSum[best] += slopeOf (x, yR) - slopeOf (x, yT), rateCount[best] += 1.0;
        }
    for (size_t j = 0; j < count; ++j)
    {
        auto& mode = body.modes[j];
        if (dbCount[j] > 0.0)
            mode.db = (float) juce::jlimit (-60.0, 24.0, (double) mode.db + gain * dbSum[j] / dbCount[j]);
        if (rateCount[j] > 0.0)
        {
            const auto rate = 60.0 / (double) mode.ring + gain * rateSum[j] / rateCount[j];
            mode.ring = (float) juce::jlimit (0.2, 30.0, 60.0 / juce::jmax (2.0, rate));
        }
    }
    auto loudest = -200.0f;
    for (const auto& mode : body.modes)
        loudest = juce::jmax (loudest, mode.db);
    for (auto& mode : body.modes)
        mode.db -= loudest;
    ModalEngineParts::normaliseBody (body);
}

// The exciter's dynamics (velocity ^ d on its level) from the cells' offsets: the mean offset per
// velocity against 20 log10 (velocity) has the slope d still wants.
inline void correctDynamics (const Instrument& in, ModalPart& exciter, const std::vector<Cell>& cells, double gain = 0.8)
{
    const auto velocities = (int) in.table->velocities.size();
    std::vector<double> sum ((size_t) velocities, 0.0), count ((size_t) velocities, 0.0);
    for (const auto& c : cells)
        sum[(size_t) c.velocityIndex] += c.powerOffset, count[(size_t) c.velocityIndex] += 1.0;
    std::vector<double> x, y;
    for (int v = 0; v < velocities; ++v)
        if (count[(size_t) v] > 0.0)
            x.push_back (20.0 * std::log10 ((double) velocityOf (in, v))), y.push_back (sum[(size_t) v] / count[(size_t) v]);
    if (x.size() < 2)
        return;
    auto& d = exciter.values[ModalEngineParts::dynamics];
    d = (float) juce::jlimit (0.0, 3.0, (double) d + gain * slopeOf (x, y));
}

// Each register's level from its notes' loudness against the table's (power offsets, against their mean:
// matchLevel sets the whole). (The mean-dB offsets would match the average partial, not the loudness: on the
// guitar's low notes that left the kit 12 dB too loud.)
inline void correctRegisterLevels (const Instrument& in, StringFit& fit, const std::vector<Cell>& cells, double gain = 0.8)
{
    if (! fit.registers())
        return;
    auto mean = 0.0;
    for (const auto& c : cells)
        mean += c.powerOffset / (double) cells.size();
    std::vector<double> sum (fit.anchorHz.size(), 0.0), weight (fit.anchorHz.size(), 0.0);
    for (const auto& c : cells)
        for (const auto& [i, w] : fit.weightsAt (noteHz (in.table->notes[(size_t) c.noteIndex])))
            sum[(size_t) i] += w * (c.powerOffset - mean), weight[(size_t) i] += w;
    for (size_t i = 0; i < sum.size(); ++i)
        if (weight[i] > 0.0)
            fit.anchorDb[i] = juce::jlimit (-48.0, 48.0, fit.anchorDb[i] + gain * sum[i] / weight[i]);
}

// ---- The whole fit ------------------------------------------------------------------

struct FitResult
{
    StringFit string;
    ModalPart exciter, stringPart, body;
    Score kit, replay;
    double kitModes = 0.0, replayModes = 0.0;
};

inline void printScore (const Instrument& in, const char* name, const Score& s, double modes)
{
    std::cout << "INFO: K6 " << name << ": shape " << juce::String (s.shape, 2) << " dB, level " << juce::String (s.level, 2)
              << " dB, board modes " << juce::String (modes, 2) << " dB; by velocity";
    for (size_t v = 0; v < s.byVelocity.size(); ++v)
        std::cout << " " << in.table->velocities[v] << ":" << juce::String (s.byVelocity[v], 2);
    std::cout << "; by time";
    for (size_t t = (size_t) in.firstTime; t < s.byTime.size(); ++t)
        std::cout << " " << juce::String (s.byTime[t], 1);
    std::cout << "; by partial (1, 2, 3-4, 5-8, 9-16, 17-32, 33-64, 65+)";
    for (const auto band : s.byBand)
        std::cout << " " << juce::String (band, 1);
    std::cout << std::endl << "INFO:   by note";
    for (size_t i = 0; i < s.notes.size(); ++i)
        std::cout << " " << in.table->notes[(size_t) s.notes[i]] << ":" << juce::String (s.byNote[i], 1);
    std::cout << std::endl;
}

// The string, body and exciter fitted to an instrument's table (see the top). `verbose` prints each round.
inline FitResult fitInstrument (const Instrument& in, bool verbose)
{
    FitResult r;
    const auto guitar = in.guitar;
    const auto fitNotes = everyNth (in, guitar ? 2 : 3);
    const KitParts reference { &ModalEngineParts::exciter (guitar ? 1 : 2), &ModalEngineParts::string (guitar ? 0 : 2),
                               &ModalEngineParts::body (guitar ? 3 : 4) };
    labBodyRingCapValue() = guitar ? juce::SystemStats::getEnvironmentVariable ("ILANA_K6_GUITAR_CAP", "30").getDoubleValue() : 30.0;
    r.body = clusterBody (in, guitar ? "Guitar Box (Fitted)" : "Grand Board (Fitted)",
                          guitar ? "K6: the Modal Guitar table's box modes, clustered over its notes and fitted"
                                 : "K6: the Modal Piano table's board modes, clustered over its 88 notes and fitted");
    r.exciter = *reference.exciter;
    r.exciter.name = guitar ? "Pluck (Nylon)" : "Hammer (Grand)";
    r.exciter.from = guitar ? "K6: a finger's pluck at the Modal Guitar table's level" : "K6: the Modal Piano table's hammer, its contact fitted";
    if (! guitar)
        r.exciter.values[ModalEngineParts::contactMs] = 0.25f;

    auto& f = r.string;
    for (int k = 0; k < ModalPart::maxModes; ++k)
    {
        f.ratio.push_back (k + 1.0);
        f.db.push_back (-3.0 * std::log2 (k + 1.0));
        f.logRing.push_back (std::log (5.0));
    }
    for (int n = 0; n < (int) in.table->notes.size(); n += 12)
    {
        f.anchorHz.push_back (noteHz (in.table->notes[(size_t) n]));
        auto sum = 0.0, count = 0.0;
        for (int m = juce::jmax (0, n - 5); m <= juce::jmin ((int) in.table->notes.size() - 1, n + 5); ++m)
            sum += noteStretch (in, m), count += 1.0;
        f.anchorB.push_back (sum / count);
        f.anchorLogRing.push_back (0.0);
        f.anchorDamp.push_back (1.0);
        f.anchorTilt.push_back (0.0);
        f.anchorDb.push_back (0.0);
    }
    const auto partName = guitar ? "Nylon String" : "Grand String";
    const auto partFrom = guitar ? "K6: the Modal Guitar table's partials (B, ring and level per register), fitted"
                                 : "K6: the Modal Piano table's partials (B, ring and level per register), fitted";
    const auto rounds = [&] (int count, const char* stage)
    {
        for (int round = 0; round < count; ++round)
        {
            const auto part = f.part (partName, partFrom);
            const KitParts kit { &r.exciter, &part, &r.body };
            auto cells = measureKit (in, kit, fitNotes);
            const auto s = score (in, cells, fitNotes);
            if (verbose)
                std::cout << "INFO: K6 " << (guitar ? "guitar " : "piano ") << stage << " round " << round << ": shape "
                          << juce::String (s.shape, 2) << " dB, level " << juce::String (s.level, 2) << " dB" << std::endl;
            correctString (in, f, cells);
            correctDynamics (in, r.exciter, cells);
            correctRegisterLevels (in, f, cells);
            const KitParts levelKit { &r.exciter, nullptr, &r.body };
            matchLevel (in, f, levelKit, reference);
        }
    };
    rounds (6, "string");

    if (! guitar)
    {
        // The hammer's contact: each candidate gets two rounds of the string on top; the best shape wins.
        auto best = 1.0e9;
        auto bestMs = r.exciter.values[ModalEngineParts::contactMs];
        auto bestFit = f;
        for (const auto ms : { 0.12f, 0.18f, 0.25f, 0.35f, 0.5f, 0.7f })
        {
            const auto saved = f;
            r.exciter.values[ModalEngineParts::contactMs] = ms;
            rounds (2, "contact");
            const auto part = f.part (partName, partFrom);
            const KitParts kit { &r.exciter, &part, &r.body };
            auto cells = measureKit (in, kit, fitNotes);
            const auto s = score (in, cells, fitNotes);
            if (verbose)
                std::cout << "INFO: K6 hammer contact " << ms << " ms: shape " << juce::String (s.shape, 2) << " dB" << std::endl;
            if (s.shape < best)
                best = s.shape, bestMs = ms, bestFit = f;
            f = saved;
        }
        r.exciter.values[ModalEngineParts::contactMs] = bestMs;
        f = bestFit;
    }

    // The body: its modes' levels and rings against the table's, then the string again on the new body.
    for (int round = 0; round < 3; ++round)
    {
        const auto part = f.part (partName, partFrom);
        const KitParts kit { &r.exciter, &part, &r.body };
        auto cells = measureKit (in, kit, fitNotes, true);
        score (in, cells, fitNotes);
        if (verbose)
            std::cout << "INFO: K6 body round " << round << ": board modes " << juce::String (modeError (in, cells), 2) << " dB" << std::endl;
        correctBody (in, r.body, cells);
        rounds (1, "string on the body");
    }
    rounds (3, "final");
    r.stringPart = f.part (partName, partFrom);
    return r;
}

// The kit's and the replay's scores over every note of the table.
inline void scoreBoth (const Instrument& in, FitResult& r)
{
    std::vector<int> all;
    for (int n = 0; n < (int) in.table->notes.size(); ++n)
        all.push_back (n);
    const KitParts kit { &r.exciter, &r.stringPart, &r.body };
    auto cells = measureKit (in, kit, all, true);
    r.kit = score (in, cells, all);
    r.kitModes = modeError (in, cells);
    auto replay = measureReplay (in, all, true);
    r.replay = score (in, replay, all);
    r.replayModes = modeError (in, replay);
}

inline juce::String f (double x, int places) { return juce::String (x, places); }

// The fitted parts as src/dsp/ModalEngineFitted.h (prefix "grand" or "nylon").
inline juce::String partsSource (const FitResult& r, const juce::String& prefix)
{
    juce::String out;
    const auto& s = r.stringPart;
    out << "// " << s.name << ": { ratio, dB, T60 }\n";
    out << "inline const ModalMode " << prefix << "String[] {\n";
    for (size_t n = 0; n < s.modes.size(); ++n)
        out << ((n % 4) == 0 ? "    " : " ") << "{ " << f (s.modes[n].freq, 1) << "f, " << f (s.modes[n].db, 2) << "f, " << f (s.modes[n].ring, 3) << "f }"
            << (n + 1 < s.modes.size() ? "," : "") << ((n % 4) == 3 || n + 1 == s.modes.size() ? "\n" : "");
    out << "};\n// " << s.name << "'s registers: { Hz, B, ring scale, DAMP factor, tilt dB/oct, dB }\n";
    out << "inline const ModalRegister " << prefix << "Registers[] {\n";
    for (size_t a = 0; a < s.registers.size(); ++a)
    {
        const auto& g = s.registers[a];
        out << "    { " << f (g.hz, 2) << "f, " << juce::String (g.b, 8) << "f, " << f (g.ringScale, 3) << "f, " << f (g.damp, 4) << "f, " << f (g.tilt, 2)
            << "f, " << f (g.db, 2) << "f }" << (a + 1 < s.registers.size() ? ",\n" : "\n");
    }
    out << "};\n// " << r.body.name << ": { Hz, dB, T60 }\n";
    out << "inline const ModalMode " << prefix << "Body[] {\n";
    for (size_t j = 0; j < r.body.modes.size(); ++j)
        out << ((j % 4) == 0 ? "    " : " ") << "{ " << f (r.body.modes[j].freq, 1) << "f, " << f (r.body.modes[j].db, 2) << "f, " << f (r.body.modes[j].ring, 2) << "f }"
            << (j + 1 < r.body.modes.size() ? "," : "") << ((j % 4) == 3 || j + 1 == r.body.modes.size() ? "\n" : "");
    out << "};\n// " << r.exciter.name << ": { force, contact ms, bounce, noise, dynamics }\n";
    out << "inline const std::array<float, ModalPart::exciterValues> " << prefix << "Exciter { ";
    for (int i = 0; i < ModalPart::exciterValues; ++i)
        out << f (r.exciter.values[(size_t) i], 3) << "f" << (i < ModalPart::exciterValues - 1 ? ", " : " };\n");
    return out;
}

inline juce::String fittedHeader (const FitResult& piano, const FitResult& guitar)
{
    juce::String out;
    out << "#pragma once\n\n"
        << "// K6: the Modal Engine's parts fitted to the Modal Piano's and Modal Guitar's tables (Grand String,\n"
        << "// Grand Board (Fitted), Hammer (Grand); Nylon String, Guitar Box (Fitted), Pluck (Nylon)). Written by\n"
        << "// the fit, never by hand: ILANA_K6_FIT=1 ILANA_K6_WRITE=src/dsp/ModalEngineFitted.h ILANA_TEST_ONLY=k6\n"
        << "// ilanaTableTest (tests/ModalFitTests.inc has the method). Included by ModalEngineParts.cpp only.\n\n"
        << "#include <array>\n\n#include \"ModalEngineParts.h\"\n\nnamespace ModalEngineFitted\n{\n"
        << partsSource (piano, "grand") << "\n" << partsSource (guitar, "nylon") << "} // namespace ModalEngineFitted\n";
    return out;
}
} // namespace ModalFitLab

#ifndef ILANA_K6_LAB_ONLY   // (the lab above builds on its own, for quick fits outside the test binary)

// ---- Blind-vote clips (ILANA_K6_CLIPS) ---------------------------------------------

namespace ModalFitClips
{
constexpr double rate = 48000.0;

struct Note { int note, velocity; };

// A patch's notes one after another, each held `held` seconds and cut (50 ms fade) at `slot`.
inline juce::AudioBuffer<float> playNotes (IlanaSynthAudioProcessor& p, const std::vector<Note>& notes, double held, double slot)
{
    const auto slotSamples = (int) (slot * rate);
    juce::AudioBuffer<float> out (2, slotSamples * (int) notes.size());
    out.clear();
    juce::AudioBuffer<float> buffer (2, 256);
    for (size_t n = 0; n < notes.size(); ++n)
    {
        p.panic();
        for (int start = 0; start < slotSamples; start += 256)
        {
            const auto length = juce::jmin (256, slotSamples - start);
            buffer.setSize (2, length, false, false, true);
            buffer.clear();
            juce::MidiBuffer midi;
            if (start == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, notes[n].note, (juce::uint8) notes[n].velocity), 0);
            if (start <= (int) (held * rate) && (int) (held * rate) < start + length)
                midi.addEvent (juce::MidiMessage::noteOff (1, notes[n].note), (int) (held * rate) - start);
            p.processBlock (buffer, midi);
            for (int channel = 0; channel < 2; ++channel)
                out.copyFrom (channel, (int) n * slotSamples + start, buffer, channel, 0, length);
        }
    }
    return out;
}

// The Spitfire grand's notes from her full-keyboard render (88 keys x velocities 20/60/124, 7 s slots,
// velocity-major: build_modal_piano.py's segment()), each from its onset, at 48 kHz, cut as playNotes cuts.
inline juce::AudioBuffer<float> spitfireNotes (const juce::File& file, const std::vector<Note>& notes, double held, double slot)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
        return {};
    const auto sourceRate = reader->sampleRate;
    const auto slotSamples = (int) (slot * rate);
    juce::AudioBuffer<float> out (2, slotSamples * (int) notes.size());
    out.clear();
    for (size_t n = 0; n < notes.size(); ++n)
    {
        const auto vi = notes[n].velocity >= 100 ? 2 : notes[n].velocity >= 40 ? 1 : 0;
        const auto ni = notes[n].note - 21;
        const auto begin = (juce::int64) std::llround ((vi * 88 + ni) * 7.0 * sourceRate);
        const auto length = (int) (7.0 * sourceRate);
        juce::AudioBuffer<float> segment (2, length);
        reader->read (&segment, 0, length, juce::jmax ((juce::int64) 0, begin - 4000), true, true);
        // The onset: where the 5 ms mean of |x| first passes 15 % of its largest, less 4 ms (as onset()).
        std::vector<float> envelope ((size_t) length, 0.0f);
        const auto span = juce::jmax (1, (int) (0.005 * sourceRate));
        auto sum = 0.0;
        for (int i = 0; i < length; ++i)
        {
            sum += std::abs (segment.getSample (0, i)) + std::abs (segment.getSample (1, i));
            if (i >= span)
                sum -= std::abs (segment.getSample (0, i - span)) + std::abs (segment.getSample (1, i - span));
            envelope[(size_t) i] = (float) (sum / span);
        }
        const auto top = *std::max_element (envelope.begin(), envelope.end());
        auto onset = 0;
        while (onset < length - 1 && envelope[(size_t) onset] <= 0.15f * top)
            ++onset;
        onset = juce::jmax (0, onset - span / 2 - (int) (0.004 * sourceRate));
        // To 48 kHz (Lagrange), from the onset.
        for (int channel = 0; channel < 2; ++channel)
        {
            juce::LagrangeInterpolator resampler;
            const auto ratio = sourceRate / rate;
            const auto available = length - onset;
            const auto wanted = juce::jmin (slotSamples, (int) (available / ratio) - 8);
            resampler.process (ratio, segment.getReadPointer (channel, onset), out.getWritePointer (channel, (int) n * slotSamples), wanted);
        }
        // Cut where the synth's notes are let go: a 50 ms fade, then nothing (the same for every source).
        const auto cut = (int) (held * rate), fade = (int) (0.05 * rate);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = cut; i < slotSamples; ++i)
                out.setSample (channel, (int) n * slotSamples + i,
                               out.getSample (channel, (int) n * slotSamples + i) * (float) juce::jmax (0.0, 1.0 - (double) (i - cut) / fade));
    }
    return out;
}

// Every source cut the same way (held notes faded out over 50 ms at `held`), then brought to one RMS
// (-20 dBFS over the clip) and held under -1 dBFS peak, so the vote is not a loudness vote.
inline void finish (juce::AudioBuffer<float>& audio, double held, double slot)
{
    const auto slotSamples = (int) (slot * rate);
    const auto cut = (int) (held * rate), fade = (int) (0.05 * rate);
    for (int start = 0; start < audio.getNumSamples(); start += slotSamples)
        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            for (int i = cut; i < slotSamples && start + i < audio.getNumSamples(); ++i)
                audio.setSample (channel, start + i, audio.getSample (channel, start + i) * (float) juce::jmax (0.0, 1.0 - (double) (i - cut) / fade));
    auto sum = 0.0;
    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
        for (int i = 0; i < audio.getNumSamples(); ++i)
            sum += (double) audio.getSample (channel, i) * audio.getSample (channel, i);
    const auto rms = std::sqrt (sum / juce::jmax (1, audio.getNumChannels() * audio.getNumSamples()));
    auto gain = rms > 0.0 ? std::pow (10.0, -20.0 / 20.0) / rms : 1.0;
    const auto peak = audio.getMagnitude (0, audio.getNumSamples());
    if (peak * gain > 0.891)
        gain = 0.891 / peak;
    audio.applyGain ((float) gain);
}

// A Modal Engine patch (Init, OSC 1 Physical, the Modal Engine's parts by choice index) or a Modal Piano /
// Modal Guitar one at the table's neutral knobs (DECAY 0.5, DAMP 0, STIFF 0.5: the replay as measured).
inline void kitPatch (IlanaSynthAudioProcessor& p, int exciter, int string, int body)
{
    ModalEngineLab::setUpPatch (p, 14, exciter, string, body);
}

inline void replayPatch (IlanaSynthAudioProcessor& p, int excite)
{
    ModalEngineLab::setUpPatch (p, excite);
    setParam (p, "osc1_string_decay", 0.5f);
    setParam (p, "osc1_string_damp", 0.0f);
    setParam (p, "osc1_string_stiffness", 0.5f);
    p.runAsyncUpdateForTest();
}

inline void writeClips (const juce::File& folder)
{
    folder.createDirectory();
    const auto& exciters = ModalEngineParts::exciters();
    const auto& strings = ModalEngineParts::strings();
    const auto& bodies = ModalEngineParts::bodies();
    const auto index = [] (const std::vector<ModalPart>& list, const char* name)
    {
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].name == name)
                return (int) i;
        return 0;
    };
    const auto hammer = index (exciters, "Hammer (Grand)"), pluck = index (exciters, "Pluck (Nylon)");
    const auto grandString = index (strings, "Grand String"), nylonString = index (strings, "Nylon String");
    const auto grandBoard = index (bodies, "Grand Board (Fitted)"), guitarBox = index (bodies, "Guitar Box (Fitted)");
    const auto write = [&folder] (const juce::String& name, juce::AudioBuffer<float> audio, double held, double slot)
    {
        finish (audio, held, slot);
        PhysModLab::writeWav (folder.getChildFile (name), audio);
        std::cout << "INFO: K6 clip " << folder.getChildFile (name).getFullPathName() << std::endl;
    };

    // Piano: C2, C4, C6 at velocity 60 then 124, each held 3.5 s in a 3.6 s slot.
    const std::vector<Note> pianoNotes { { 36, 60 }, { 60, 60 }, { 84, 60 }, { 36, 124 }, { 60, 124 }, { 84, 124 } };
    const auto held = 3.5, slot = 3.6;
    juce::StringArray key;
    {
        IlanaSynthAudioProcessor p;
        kitPatch (p, hammer, grandString, grandBoard);
        write ("piano A.wav", playNotes (p, pianoNotes, held, slot), held, slot);
    }
    {
        IlanaSynthAudioProcessor p;
        replayPatch (p, 11);
        write ("piano B.wav", playNotes (p, pianoNotes, held, slot), held, slot);
    }
    const juce::File spitfire ("/mnt/project-files/piano test spitfire.wav");
    if (spitfire.existsAsFile())
        write ("piano C.wav", spitfireNotes (spitfire, pianoNotes, held, slot), held, slot);
    // Guitar: E2, E3, E4, E5 at velocity 60 then 120.
    const std::vector<Note> guitarNotes { { 40, 60 }, { 52, 60 }, { 64, 60 }, { 76, 60 }, { 40, 120 }, { 52, 120 }, { 64, 120 }, { 76, 120 } };
    const auto guitarHeld = 2.9, guitarSlot = 3.0;
    {
        IlanaSynthAudioProcessor p;
        replayPatch (p, 12);
        write ("guitar A.wav", playNotes (p, guitarNotes, guitarHeld, guitarSlot), guitarHeld, guitarSlot);
    }
    {
        IlanaSynthAudioProcessor p;
        kitPatch (p, pluck, nylonString, guitarBox);
        write ("guitar B.wav", playNotes (p, guitarNotes, guitarHeld, guitarSlot), guitarHeld, guitarSlot);
    }
    // The showcase: the Bow on the fitted piano string and board, C2, C3, G3, C4, held 4 s each.
    {
        IlanaSynthAudioProcessor p;
        kitPatch (p, 0, grandString, grandBoard);
        const std::vector<Note> bowed { { 36, 100 }, { 48, 100 }, { 55, 100 }, { 60, 100 } };
        write ("showcase - bow on the grand string.wav", playNotes (p, bowed, 4.0, 4.6), 4.5, 4.6);
    }
    folder.getChildFile ("KEY (open after voting).txt")
        .replaceWithText ("K6 blind vote, 48 kHz 24-bit, each file brought to -20 dBFS RMS (peaks under -1 dBFS).\n"
                          "Piano files: C2, C4, C6 at velocity 60, then the same at velocity 124; each note held 3.5 s, then cut.\n"
                          "Guitar files: E2, E3, E4, E5 at velocity 60, then at velocity 120; each held 2.9 s, then cut.\n\n"
                          "piano A = the kit piano (Modal Engine: Hammer (Grand) + Grand String + Grand Board (Fitted), the card's default knobs)\n"
                          "piano B = the Modal Piano (its table replayed at DECAY 0.5, DAMP 0, STIFF 0.5)\n"
                          "piano C = Spitfire grand (her render, piano test spitfire.wav, cut from the same notes)\n"
                          "guitar A = the Modal Guitar (its table replayed at DECAY 0.5, DAMP 0, STIFF 0.5)\n"
                          "guitar B = the kit guitar (Modal Engine: Pluck (Nylon) + Nylon String + Guitar Box (Fitted))\n\n"
                          "showcase = the Bow exciter on Grand String + Grand Board (Fitted): C2, C3, G3, C4, 4 s each.\n");
}
} // namespace ModalFitClips

// ---- The tests --------------------------------------------------------------------

void runModalFitTests()
{
    using namespace ModalFitLab;
    if (juce::SystemStats::getEnvironmentVariable ("ILANA_K6_FIT", "").isNotEmpty())
    {
        auto piano = fitInstrument (grand(), true);
        auto guitar = fitInstrument (nylon(), true);
        scoreBoth (grand(), piano);
        scoreBoth (nylon(), guitar);
        printScore (grand(), "kit piano (fitted now)", piano.kit, piano.kitModes);
        printScore (grand(), "Modal Piano", piano.replay, piano.replayModes);
        printScore (nylon(), "kit guitar (fitted now)", guitar.kit, guitar.kitModes);
        printScore (nylon(), "Modal Guitar", guitar.replay, guitar.replayModes);
        const auto source = fittedHeader (piano, guitar);
        if (const auto path = juce::SystemStats::getEnvironmentVariable ("ILANA_K6_WRITE", ""); path.isNotEmpty())
            juce::File::getCurrentWorkingDirectory().getChildFile (path).replaceWithText (source);
        else
            std::cout << source << std::endl;
        return;
    }
    if (juce::SystemStats::getEnvironmentVariable ("ILANA_K6_SCORE", "").isNotEmpty())
    {
        for (const auto& in : { grand(), nylon() })
        {
            FitResult r;
            r.exciter = ModalEngineParts::exciter (in.guitar ? 6 : 5);
            r.stringPart = ModalEngineParts::string (in.guitar ? 7 : 6);
            r.body = ModalEngineParts::body (in.guitar ? 13 : 12);
            scoreBoth (in, r);
            printScore (in, in.guitar ? "kit guitar (built in)" : "kit piano (built in)", r.kit, r.kitModes);
            printScore (in, in.guitar ? "Modal Guitar" : "Modal Piano", r.replay, r.replayModes);
            std::vector<int> all;
            for (int n = 0; n < (int) in.table->notes.size(); ++n)
                all.push_back (n);
            const KitParts k1 { &ModalEngineParts::exciter (in.guitar ? 1 : 2), &ModalEngineParts::string (in.guitar ? 0 : 2),
                                &ModalEngineParts::body (in.guitar ? 3 : 4) };
            auto cells = measureKit (in, k1, all, true);
            const auto s = score (in, cells, all);
            printScore (in, in.guitar ? "K1 kit guitar (Pluck, Gut, Guitar Box)" : "K1 kit piano (Hammer, Piano Wire, Grand Board)", s, modeError (in, cells));
            // (The fitted string and exciter on K1's body: what the fitted body adds.)
            const KitParts mixed { &r.exciter, &r.stringPart, &ModalEngineParts::body (in.guitar ? 3 : 4) };
            auto mixedCells = measureKit (in, mixed, all, true);
            const auto m = score (in, mixedCells, all);
            printScore (in, in.guitar ? "fitted string and pluck on K1's Guitar Box" : "fitted string and hammer on K1's Grand Board", m, modeError (in, mixedCells));
        }
        return;
    }
    // ILANA_K6_DUMP=<dir>: the kit guitar and the Modal Guitar as the synth plays them (the blind vote's
    // patches), notes 40..88 every 4th at velocities 40, 80, 120, held 2.9 s in 3 s, 48 kHz stereo raw
    // float32 (left then right; kit-<note>-<vel>.f32, replay-<note>-<vel>.f32), for tools/db_error.py.
    if (const auto dump = juce::SystemStats::getEnvironmentVariable ("ILANA_K6_DUMP", ""); dump.isNotEmpty())
    {
        const auto dir = juce::File::getCurrentWorkingDirectory().getChildFile (dump);
        dir.createDirectory();
        std::vector<ModalFitClips::Note> notes;
        for (int note = 40; note <= 88; note += 4)
            for (const auto vel : { 40, 80, 120 })
                notes.push_back ({ note, vel });
        const auto save = [&] (const juce::String& name, const juce::AudioBuffer<float>& b, int from, int length)
        {
            juce::FileOutputStream out (dir.getChildFile (name));
            out.setPosition (0);
            out.truncate();
            for (int c = 0; c < 2; ++c)
                out.write (b.getReadPointer (c, from), (size_t) length * sizeof (float));
        };
        // ILANA_K6_PARTS=<dir>: exciter.json, string.json, body.json (ModalParts' part files) replace the
        // built-in Pluck (Nylon), Nylon String and Guitar Box (Fitted) for this run (the fit's trials);
        // the built-ins as they are written there first when the folder has none.
        if (const auto partsDir = juce::SystemStats::getEnvironmentVariable ("ILANA_K6_PARTS", ""); partsDir.isNotEmpty())
        {
            const auto folder = juce::File::getCurrentWorkingDirectory().getChildFile (partsDir);
            folder.createDirectory();
            const std::pair<const char*, ModalPart*> parts[] {
                { "exciter.json", &const_cast<ModalPart&> (ModalEngineParts::exciter (6)) },
                { "string.json", &const_cast<ModalPart&> (ModalEngineParts::string (7)) },
                { "body.json", &const_cast<ModalPart&> (ModalEngineParts::body (13)) },
            };
            for (const auto& [name, part] : parts)
            {
                const auto file = folder.getChildFile (name);
                juce::String error;
                if (! file.existsAsFile())
                    file.replaceWithText (ModalParts::toJson (*part, false));
                else if (auto loaded = ModalParts::load (file, part->kind, error))
                {
                    if (part->kind == ModalPart::Kind::body)
                        ModalEngineParts::normaliseBody (*loaded);
                    loaded->name = part->name;
                    loaded->revision = 0x7fff0000u + (std::uint32_t) juce::Random::getSystemRandom().nextInt (65535);
                    *part = *loaded;
                }
                else
                    std::cout << "FAIL: " << name << ": " << error << std::endl;
            }
        }
        const auto slot = (int) (3.0 * ModalFitClips::rate);
        const auto only = juce::SystemStats::getEnvironmentVariable ("ILANA_K6_DUMP_ONLY", "");
        for (const auto* which : { "kit", "replay" })
        {
            if (only.isNotEmpty() && only != which)
                continue;
            IlanaSynthAudioProcessor p;
            if (juce::String (which) == "kit")
                ModalFitClips::kitPatch (p, 6, 7, 13);
            else
                ModalFitClips::replayPatch (p, 12);
            const auto audio = ModalFitClips::playNotes (p, notes, 2.9, 3.0);
            for (size_t n = 0; n < notes.size(); ++n)
                save (juce::String (which) + "-" + juce::String (notes[n].note) + "-" + juce::String (notes[n].velocity) + ".f32",
                      audio, (int) n * slot, slot);
        }
        return;
    }
    if (const auto clips = juce::SystemStats::getEnvironmentVariable ("ILANA_K6_CLIPS", ""); clips.isNotEmpty())
    {
        ModalFitClips::writeClips (juce::File::getCurrentWorkingDirectory().getChildFile (clips));
        return;
    }
    std::cout << "--- Modal Engine K6 (fitted piano and guitar parts) ---" << std::endl;

    // The parts are there, appended after K1's (whose indices and names stay).
    const auto& exciters = ModalEngineParts::exciters();
    const auto& strings = ModalEngineParts::strings();
    const auto& bodies = ModalEngineParts::bodies();
    check (exciters.size() == 7 && exciters[5].name == "Hammer (Grand)" && exciters[5].type == ModalPart::Exciter::hammer
               && exciters[6].name == "Pluck (Nylon)" && exciters[6].type == ModalPart::Exciter::pluck,
           "k6: exciters 5 and 6 are Hammer (Grand) and Pluck (Nylon)");
    check (strings.size() == 8 && strings[6].name == "Grand String" && strings[7].name == "Nylon String", "k6: strings 6 and 7 are Grand String and Nylon String");
    check (bodies.size() == 14 && bodies[12].name == "Grand Board (Fitted)" && bodies[13].name == "Guitar Box (Fitted)",
           "k6: bodies 12 and 13 are Grand Board (Fitted) and Guitar Box (Fitted)");
    {
        const char* k1Exciters[] { "Bow", "Pluck", "Hammer", "Mallet", "Breath" };
        const char* k1Strings[] { "Gut", "Stiff Steel", "Piano Wire", "Bar", "Plate", "Bell" };
        const char* k1Bodies[] { "Violin", "Viola", "Cello", "Guitar Box", "Grand Board", "Upright Board", "Bar", "Plate", "Bell", "Glass", "Shell", "None" };
        auto same = true;
        for (int i = 0; i < 5; ++i)
            same = same && exciters[(size_t) i].name == k1Exciters[i] && exciters[(size_t) i].values[ModalEngineParts::dynamics] == 0.0f;
        for (int i = 0; i < 6; ++i)
            same = same && strings[(size_t) i].name == k1Strings[i] && strings[(size_t) i].registers.empty();
        for (int i = 0; i < 12; ++i)
            same = same && bodies[(size_t) i].name == k1Bodies[i];
        check (same, "k6: K1's parts keep their indices and names (no registers, no dynamics)");
        IlanaSynthAudioProcessor p;
        auto* kit = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter ("osc1_mp_body"));
        check (kit != nullptr && kit->choices.size() == 17 && kit->choices[13] == "Engine Body A" && kit->choices[14] == "Engine Body B"
                   && kit->choices[15] == "Grand Board (Fitted)" && kit->choices[16] == "Guitar Box (Fitted)",
               "k6: the kit BODY menu keeps Engine Body A and B at 13 and 14, the fitted bodies appended at 15 and 16");
        const auto a = ModalEngineParts::kitBody (13), b = ModalEngineParts::kitBody (14), c = ModalEngineParts::kitBody (15), d = ModalEngineParts::kitBody (12);
        check (a.kind == ModalEngineParts::KitBody::engineA && b.kind == ModalEngineParts::KitBody::engineB && c.kind == ModalEngineParts::KitBody::builtIn
                   && c.body == 12 && d.kind == ModalEngineParts::KitBody::builtIn && d.body == 11 && ModalEngineParts::kitBody (0).kind == ModalEngineParts::KitBody::recorded,
               "k6: kitBody maps the kit BODY choices (12 None, 13 A, 14 B, 15 the first fitted body)");
    }

    // Finite and in range.
    {
        auto ok = true;
        for (const auto* part : { &strings[6], &strings[7] })
        {
            ok = ok && part->modes.size() == (size_t) ModalPart::maxModes && ! part->registers.empty() && (int) part->registers.size() <= ModalPart::maxRegisters;
            for (const auto& mode : part->modes)
                ok = ok && std::isfinite (mode.db) && mode.db >= -80.0f && mode.db <= 24.0f && mode.ring >= 0.02f && mode.ring <= 60.0f && mode.freq > 0.0f;
            for (const auto& anchor : part->registers)
                ok = ok && anchor.hz > 20.0f && anchor.b >= 0.0f && anchor.b <= 0.1f && anchor.ringScale > 0.01f && anchor.ringScale < 100.0f
                     && anchor.damp >= 0.0f && anchor.damp <= 10.0f && std::abs (anchor.tilt) <= 24.0f && std::abs (anchor.db) <= 48.0f;
        }
        for (const auto* part : { &bodies[12], &bodies[13] })
        {
            ok = ok && ! part->modes.empty() && (int) part->modes.size() <= ModalPart::maxModes && std::isfinite (part->levelDb);
            for (const auto& mode : part->modes)
                ok = ok && std::isfinite (mode.db) && mode.freq >= 20.0f && mode.freq < 20000.0f && mode.ring >= 0.2f && mode.ring <= 30.0f;
        }
        for (const auto* part : { &exciters[5], &exciters[6] })
            for (const auto value : part->values)
                ok = ok && std::isfinite (value) && value >= 0.0f && value <= 20.0f;
        check (ok, "k6: the fitted parts' numbers are finite and in range");
        // (2026-12-09 refit: the nylon pluck has its burst and plucks brighter harder; the round-trip of
        // "brightness" through a part file below.)
        check (exciters[6].values[ModalEngineParts::noise] > 0.0f && exciters[6].values[ModalEngineParts::brightness] > 0.0f
                   && exciters[1].values[ModalEngineParts::noise] == 0.0f,
               "k6: Pluck (Nylon) has a burst and velocity brightness; the K1 Pluck has none");
        {
            juce::String error;
            const auto back = ModalParts::fromJson (ModalParts::toJson (exciters[6], false), ModalPart::Kind::exciter, error);
            check (back.has_value() && std::abs (back->values[ModalEngineParts::brightness] - exciters[6].values[ModalEngineParts::brightness]) < 1.0e-3f
                       && std::abs (back->values[ModalEngineParts::noise] - exciters[6].values[ModalEngineParts::noise]) < 1.0e-3f,
                   "k6: a pluck's burst and brightness survive a part file");
        }
    }

    // A register that changes nothing plays as no register, sample for sample (the register path
    // reduces to K1's), and a string part's registers and an exciter's dynamics survive a part file.
    {
        auto plain = strings[2];
        auto anchored = plain;
        anchored.registers.push_back ({ 261.63f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f });
        std::vector<float> a, b;
        for (auto* part : { &plain, &anchored })
        {
            ModalEngine engine;
            engine.prepare (48000.0);
            engine.setParts (exciters[2], *part, bodies[4]);
            engine.setParams (0.75f, 0.35f, 0.3f, 0.0f, 0.5f, 0.5f, 0.0f, 0.5f, 0.0f, false);
            engine.setShape (1.0f, 1.2f);
            engine.setNote (196.0);
            engine.trigger (0.8f, 0.37f);
            auto& out = part == &plain ? a : b;
            for (int i = 0; i < 24000; ++i)
                out.push_back (engine.process (0.0f, i < 12000));
        }
        check (a == b, "k6: a neutral register plays as no register, sample for sample");
        juce::String error;
        const auto back = ModalParts::fromJson (ModalParts::toJson (strings[6], false), ModalPart::Kind::string, error);
        auto same = back.has_value() && back->registers.size() == strings[6].registers.size();
        for (size_t i = 0; same && i < back->registers.size(); ++i)
            same = back->registers[i].hz == strings[6].registers[i].hz && back->registers[i].b == strings[6].registers[i].b
                   && back->registers[i].ringScale == strings[6].registers[i].ringScale && back->registers[i].damp == strings[6].registers[i].damp
                   && back->registers[i].tilt == strings[6].registers[i].tilt && back->registers[i].db == strings[6].registers[i].db;
        check (same, "k6: a fitted string's registers survive the patch's JSON exactly");
        check (! ModalParts::toJson (strings[2]).contains ("registers") && ! ModalParts::toJson (exciters[2]).contains ("dynamics"),
               "k6: a part without registers or dynamics writes its file as before");
        const auto hammer = ModalParts::fromJson (ModalParts::toJson (exciters[5], false), ModalPart::Kind::exciter, error);
        check (hammer.has_value() && hammer->values == exciters[5].values, "k6: Hammer (Grand)'s dynamics survive the patch's JSON");
        const auto old = ModalParts::fromJson ("{\"kind\": \"ilanaSynth exciter\", \"version\": 1, \"name\": \"x\", \"type\": \"Hammer\", \"force\": 1.7, "
                                               "\"contactMs\": 2.5, \"bounce\": 0, \"noise\": 0}", ModalPart::Kind::exciter, error);
        check (old.has_value() && old->values[ModalEngineParts::dynamics] == 0.0f, "k6: an exciter file without dynamics reads as 0 (as before)");
    }

    // Every exciter on the fitted strings and bodies over the keyboard: finite, sounding, bounded.
    {
        auto failed = 0, takes = 0;
        juce::String first;
        for (int e = 0; e < (int) exciters.size(); ++e)
            for (const auto s : { 6, 7 })
                for (const auto b : { 12, 13 })
                    for (const auto note : { 24, 48, 72, 100 })
                    {
                        ModalEngine engine;
                        engine.prepare (48000.0);
                        engine.setParts (e, s, b);
                        engine.setParams (0.75f, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.5f, 0.0f, false);
                        engine.setShape (1.0f, 1.0f);
                        engine.setNote (noteHz (note));
                        engine.trigger (0.9f, 0.37f);
                        auto peak = 0.0f;
                        auto finite = true;
                        for (int i = 0; i < 24000; ++i)
                        {
                            const auto x = engine.process (0.0f, i < 18000);
                            finite = finite && std::isfinite (x);
                            peak = juce::jmax (peak, std::abs (x));
                        }
                        ++takes;
                        if (! (finite && peak > 1.0e-4f && peak <= 4.0f) && failed++ == 0)
                            first = juce::String (exciters[(size_t) e].name) + " / " + strings[(size_t) s].name + " / " + bodies[(size_t) b].name + " note "
                                    + juce::String (note) + " peak " + juce::String (peak, 5);
                    }
        check (failed == 0, "k6: every exciter on the fitted strings and bodies is finite, sounding and bounded (" + juce::String (failed) + " of "
                                + juce::String (takes) + " failed; first " + first + ")");
    }

    // The fitted error (shape: timbre and decay, dB) on a quarter of the keyboard, against K1's kit.
    {
        for (const auto& in : { grand(), nylon() })
        {
            const auto notes = everyNth (in, in.guitar ? 8 : 12);
            const KitParts fitted { &exciters[in.guitar ? 6 : 5], &strings[in.guitar ? 7 : 6], &bodies[in.guitar ? 13 : 12] };
            const KitParts k1 { &exciters[in.guitar ? 1 : 2], &strings[in.guitar ? 0 : 2], &bodies[in.guitar ? 3 : 4] };
            auto a = measureKit (in, fitted, notes);
            auto b = measureKit (in, k1, notes);
            const auto now = score (in, a, notes), before = score (in, b, notes);
            const auto bound = in.guitar ? 8.5 : 7.5;
            std::cout << "INFO: K6 " << (in.guitar ? "guitar" : "piano") << " error against its table: kit " << juce::String (now.shape, 2) << " dB (level "
                      << juce::String (now.level, 2) << "), K1's kit " << juce::String (before.shape, 2) << " dB (level " << juce::String (before.level, 2)
                      << ")" << std::endl;
            check (now.shape < bound && now.shape < before.shape - 3.0 && now.level < before.level - 3.0,
                   juce::String ("k6: the fitted ") + (in.guitar ? "guitar" : "piano") + " parts' error against the table is under "
                       + juce::String (bound, 1) + " dB and 3 dB under K1's kit (" + juce::String (now.shape, 2) + " against " + juce::String (before.shape, 2) + ")");
        }
    }
}
#endif
