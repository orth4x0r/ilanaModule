#include "ModalFromSound.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>

namespace ModalFromSound
{
namespace
{
constexpr double twoPi = 6.283185307179586;
constexpr double t60PerTau = 6.907755; // ln (1000): a T60 is this many time constants
constexpr int poles = 4;               // the envelope filter's

float toDb (double amplitude) { return (float) (20.0 * std::log10 (amplitude + 1.0e-12)); }

// ---- The spectrum -----------------------------------------------------------------

// The analysis window: a 2 ms rise, then the falling half of a Hann (so a
// mode that dies in a few ms right at the strike still counts in full).
std::vector<float> decayWindow (int length, double rate)
{
    std::vector<float> w ((size_t) length);
    const auto rise = juce::jmax (1, juce::jmin (length / 8, (int) (0.002 * rate)));
    for (int i = 0; i < length; ++i)
    {
        const auto fall = 0.5 + 0.5 * std::cos (juce::MathConstants<double>::pi * (i + 0.5) / length);
        const auto in = i < rise ? 0.5 - 0.5 * std::cos (juce::MathConstants<double>::pi * (i + 0.5) / rise) : 1.0;
        w[(size_t) i] = (float) (fall * in);
    }
    return w;
}

// The windowed transform's magnitudes (dB), zero-padded to 2^order.
std::vector<float> spectrumDb (const float* x, const std::vector<float>& window, int order)
{
    const auto size = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> data ((size_t) size * 2, 0.0f);
    for (size_t i = 0; i < window.size(); ++i)
        data[i] = x[i] * window[i];
    fft.performFrequencyOnlyForwardTransform (data.data(), true);
    std::vector<float> mag ((size_t) size / 2);
    for (size_t k = 0; k < mag.size(); ++k)
        mag[k] = toDb (data[k]);
    return mag;
}

struct Candidate
{
    double hz = 0.0;
    float db = 0.0f;
};

// Every local peak standing `prominenceDb` over the deeper side's lowest
// point before a higher bin (looked for up to a third of an octave away),
// and no more than rangeDb under the loudest; pitch and level from a
// parabola through the three bins around it. The loudest first.
std::vector<Candidate> findCandidates (const std::vector<float>& mag, double binHz, const Settings& s)
{
    const auto lowBin = juce::jmax (2, (int) (s.lowHz / binHz));
    const auto highBin = juce::jmin ((int) mag.size() - 3, (int) (s.highHz / binHz));
    if (highBin <= lowBin)
        return {};
    const auto loudest = *std::max_element (mag.begin() + lowBin, mag.begin() + highBin + 1);
    std::vector<Candidate> found;
    for (int k = lowBin; k <= highBin; ++k)
    {
        const auto a = mag[(size_t) k - 1], b = mag[(size_t) k], c = mag[(size_t) k + 1];
        if (! (b > a && b >= c) || b < loudest - s.rangeDb)
            continue;
        const auto reach = juce::jmax (4, (int) (k * (std::exp2 (1.0 / 3.0) - 1.0)));
        const auto lowest = [&] (int step)
        {
            auto low = b;
            for (int j = k + step, n = 0; j > 0 && j < (int) mag.size() && n < reach; j += step, ++n)
            {
                if (mag[(size_t) j] > b)
                    break;
                low = juce::jmin (low, mag[(size_t) j]);
            }
            return low;
        };
        if (b - juce::jmax (lowest (-1), lowest (1)) < s.prominenceDb)
            continue;
        const auto curve = a - 2.0f * b + c;
        const auto p = curve < 0.0f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / curve) : 0.0f;
        found.push_back ({ (k + p) * binHz, b - 0.25f * (a - c) * p });
    }
    std::sort (found.begin(), found.end(), [] (const Candidate& p, const Candidate& q) { return p.db > q.db; });
    return found;
}

// ---- One mode's envelope ----------------------------------------------------------

struct Decay
{
    bool rings = false;     // rises at the strike, then falls along a line at least 10 dB
    double hzOffset = 0.0;  // its pitch less the pitch it was mixed down by
    float ring = 0.0f;      // T60, s
    float levelDb = -240.0f; // at the strike
};

// The sound mixed down by `hz`, through four one-pole low-passes `bandHz`
// wide, read every millisecond; a straight line fitted to its fall in dB
// (from five of the filter's time constants past its peak until it falls
// 30 dB or comes within 6 dB of its last fifth's median). The filter's own
// gain on a mode decaying at that rate is taken back out of the level.
Decay measureDecay (const float* x, int length, double rate, double hz, double bandHz)
{
    const auto step = juce::jmax (1, (int) (rate / 1000.0));
    const auto dt = step / rate;
    const auto pole = std::exp (-twoPi * bandHz / rate);
    const auto turn = std::polar (1.0, -twoPi * hz / rate);
    std::complex<double> phasor (1.0, 0.0);
    std::array<std::complex<double>, poles> state {};
    std::vector<std::complex<double>> y;
    y.reserve ((size_t) (length / step + 1));
    for (int i = 0; i < length; ++i)
    {
        auto in = phasor * (double) x[i];
        for (auto& v : state)
            in = v = in + pole * (v - in);
        phasor *= turn;
        if ((i & 1023) == 0)
            phasor /= std::abs (phasor);
        if (i % step == 0)
            y.push_back (2.0 * in);
    }

    Decay decay;
    if (y.size() < 16)
        return decay;
    std::vector<float> env (y.size());
    for (size_t i = 0; i < y.size(); ++i)
        env[i] = toDb (std::abs (y[i]));

    const auto tauMs = 1000.0 / (twoPi * bandHz);
    const auto peakAt = (size_t) (std::max_element (env.begin(), env.end()) - env.begin());
    const auto peakDb = env[peakAt];
    // A mode peaks just after the strike (the filter's own delay).
    if ((double) peakAt > juce::jmax (60.0, poles * 2.0 * tauMs))
        return decay;
    std::vector<float> tail (env.end() - (std::ptrdiff_t) (env.size() / 5), env.end());
    std::nth_element (tail.begin(), tail.begin() + (std::ptrdiff_t) (tail.size() / 2), tail.end());
    const auto floorDb = tail[tail.size() / 2];
    // ... and ends well under where it started (noise holds its level).
    if (peakDb - floorDb < 15.0f)
        return decay;
    const auto stopDb = juce::jmax (peakDb - 30.0f, floorDb < peakDb - 12.0f ? floorDb + 6.0f : -240.0f);
    auto end = env.size();
    for (auto i = peakAt + 1; i < env.size(); ++i)
        if (env[i] <= stopDb)
        {
            end = i;
            break;
        }
    auto from = juce::jmin (peakAt + (size_t) juce::jmax (1.0, 5.0 * tauMs), end > 8 ? end - 8 : (size_t) 0);
    if (end <= from + 4)
        from = peakAt;
    if (end <= from + 4)
        return decay;

    double sumT = 0.0, sumY = 0.0, sumTT = 0.0, sumTY = 0.0, sumYY = 0.0;
    std::complex<double> turnSum (0.0, 0.0);
    for (auto i = from; i < end; ++i)
    {
        const auto t = (double) i * dt;
        sumT += t;
        sumY += env[i];
        sumTT += t * t;
        sumTY += t * env[i];
        sumYY += (double) env[i] * env[i];
        if (i > from)
            turnSum += y[i] * std::conj (y[i - 1]); // (weighted by the level: the phase's turn per step)
    }
    const auto n = (double) (end - from);
    const auto varT = n * sumTT - sumT * sumT, varY = n * sumYY - sumY * sumY;
    if (varT <= 0.0)
        return decay;
    const auto slope = (n * sumTY - sumT * sumY) / varT; // dB per second
    const auto intercept = (sumY - slope * sumT) / n;
    const auto r2 = varY > 0.0 ? juce::square (n * sumTY - sumT * sumY) / (varT * varY) : 0.0;
    const auto fall = -slope * (double) (end - from) * dt;
    if (slope >= 0.0 || r2 < 0.6 || fall < 10.0)
        return decay;

    decay.rings = true;
    decay.hzOffset = std::arg (turnSum) / (twoPi * dt);
    decay.ring = (float) (-60.0 / slope);
    // The filter's gain on e^(-alpha t) at an offset: |wc / (wc - alpha + j dw)|^poles (alpha < wc).
    const auto wc = twoPi * bandHz, alpha = t60PerTau / decay.ring, dw = twoPi * decay.hzOffset;
    const auto gain = alpha < wc ? (double) poles * 20.0 * std::log10 (wc / std::abs (std::complex<double> (wc - alpha, dw))) : 0.0;
    decay.levelDb = (float) juce::jmin (intercept - gain, (double) peakDb + 12.0); // (never far over what the envelope reached)
    return decay;
}

// What the analysis window keeps of a mode ringing `ring` s (its level in the spectrum less its level at the strike, dB).
float windowGainDb (const std::vector<float>& window, double rate, float ring)
{
    const auto fall = std::exp (-t60PerTau / (juce::jmax (0.001f, ring) * rate));
    double sum = 0.0, held = 0.0, e = 1.0;
    for (const auto w : window)
    {
        sum += w * e;
        held += w;
        e *= fall;
    }
    return toDb (sum / juce::jmax (1.0e-12, held));
}
} // namespace

std::optional<ModalPart> analyse (const float* mono, int numSamples, double rate, const std::string& name, juce::String& error,
                                  const Settings& settings)
{
    if (mono == nullptr || numSamples <= 0 || rate < 8000.0)
    {
        error = "The sound is empty.";
        return std::nullopt;
    }
    // From the strike (where the sound first comes within 12 dB of its loudest sample), for at most maxSeconds.
    int strike = 0;
    float loudest = 0.0f;
    for (int i = 0; i < numSamples; ++i)
        if (std::isfinite (mono[i]) && std::abs (mono[i]) > loudest)
        {
            loudest = std::abs (mono[i]);
            strike = i;
        }
    if (loudest < 1.0e-5f)
    {
        error = "The sound is silent.";
        return std::nullopt;
    }
    for (int i = 0; i < strike; ++i)
        if (std::isfinite (mono[i]) && std::abs (mono[i]) >= loudest * 0.25f)
        {
            strike = i;
            break;
        }
    const auto length = juce::jmin (numSamples - strike, (int) (settings.maxSeconds * rate));
    if (length < (int) (0.05 * rate))
    {
        error = "The sound ends less than 50 ms after it starts: there is nothing ringing to measure.";
        return std::nullopt;
    }
    std::vector<float> x (mono + strike, mono + strike + length);
    for (auto& v : x)
        if (! std::isfinite (v))
            v = 0.0f;

    // The spectrum: one window from the strike (0.35 s or what there is), zero-padded 2x.
    const auto windowLength = juce::jmin (length, (int) (0.35 * rate));
    int order = 1;
    while ((1 << order) < windowLength)
        ++order;
    ++order;
    const auto window = decayWindow (windowLength, rate);
    const auto binHz = rate / (1 << order);
    auto limits = settings;
    limits.highHz = juce::jmin (settings.highHz, rate * 0.45);
    const auto candidates = findCandidates (spectrumDb (x.data(), window, order), binHz, limits);

    // The loudest candidates that ring (at most three for every mode kept, so a noisy sound stays quick).
    struct Found { double hz; float db, ring; };
    std::vector<Found> found;
    const auto debug = std::getenv ("ILANA_K4_DEBUG") != nullptr;
    for (size_t c = 0; c < candidates.size() && c < (size_t) settings.maxModes * 3 && (int) found.size() < settings.maxModes; ++c)
    {
        const auto& candidate = candidates[c];
        const auto near = std::any_of (found.begin(), found.end(), [&] (const Found& f)
        {
            return std::abs (1200.0 * std::log2 (candidate.hz / f.hz)) < settings.minCents;
        });
        if (near)
            continue;
        // The envelope filter: 0.4 of the gap to the nearest neighbour that counts (any louder candidate, or a
        // quieter one less than 20 dB down), 3 to 120 Hz (a lone mode's filter follows a ring of 10 ms).
        auto gap = 300.0;
        for (size_t o = 0; o < c; ++o)
            gap = juce::jmin (gap, std::abs (candidates[o].hz - candidate.hz));
        for (size_t o = c + 1; o < candidates.size() && o < (size_t) settings.maxModes * 3; ++o)
            if (candidates[o].db > candidate.db - 20.0f)
                gap = juce::jmin (gap, std::abs (candidates[o].hz - candidate.hz));
        const auto band = juce::jlimit (3.0, 120.0, gap * 0.4);
        auto hz = candidate.hz;
        auto decay = measureDecay (x.data(), length, rate, hz, band);
        // Once more on the pitch its phase turns at (the spectrum's peak leans toward a louder neighbour).
        if (decay.rings && std::abs (decay.hzOffset) < band)
        {
            hz += decay.hzOffset;
            if (const auto again = measureDecay (x.data(), length, rate, hz, band); again.rings)
                decay = again;
        }
        if (debug)
            std::printf ("candidate %.2f Hz %.1f dB band %.1f -> %.2f Hz rings %d ring %.3f level %.1f\n", candidate.hz, candidate.db, band, hz,
                         (int) decay.rings, decay.ring, decay.levelDb);
        if (! decay.rings)
            continue;
        auto ring = decay.ring;
        auto db = decay.levelDb;
        // A mode that dies faster than the envelope's filter follows: the line measured the filter. Its level then
        // comes from the spectrum (less what the window took), its ring from that level against the envelope's peak.
        const auto filterRing = (float) (t60PerTau / (twoPi * band));
        if (ring < 1.5f * filterRing)
        {
            ring = juce::jmin (ring, filterRing);
            db = candidate.db - windowGainDb (window, rate, ring);
        }
        found.push_back ({ hz, db, juce::jlimit (0.01f, 30.0f, ring) });
    }
    if (found.empty())
    {
        error = "No ringing modes stand out in the sound (it may be noise, or too short).";
        return std::nullopt;
    }

    ModalPart part;
    part.kind = ModalPart::Kind::body;
    part.fixedPitch = true;
    part.name = name.empty() ? "From Sound" : name;
    part.from = "Sound";
    const auto top = std::max_element (found.begin(), found.end(), [] (const Found& a, const Found& b) { return a.db < b.db; })->db;
    for (const auto& f : found)
    {
        ModalMode mode;
        mode.freq = (float) f.hz;
        mode.db = juce::jmax (-80.0f, f.db - top); // (the loudest at 0 dB)
        mode.ring = f.ring;
        part.modes.push_back (mode);
    }
    std::sort (part.modes.begin(), part.modes.end(), [] (const ModalMode& a, const ModalMode& b) { return a.freq < b.freq; });
    ModalEngineParts::normaliseBody (part);
    return part;
}

bool isSoundFile (const juce::File& file)
{
    return file.hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
}

std::optional<ModalPart> fromFile (const juce::File& file, juce::String& error, const Settings& settings)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Could not read " + file.getFileName() + " as audio.";
        return std::nullopt;
    }
    if (reader->sampleRate < 8000.0 || reader->lengthInSamples <= 0)
    {
        error = file.getFileName() + " holds no audio.";
        return std::nullopt;
    }
    // (enough for the strike to sit anywhere in the first 20 s, plus maxSeconds after it)
    const auto wanted = (juce::int64) ((20.0 + settings.maxSeconds) * reader->sampleRate);
    const auto length = (int) juce::jmin (reader->lengthInSamples, wanted);
    const auto channels = (int) juce::jlimit (1u, 2u, reader->numChannels);
    juce::AudioBuffer<float> buffer (channels, length);
    reader->read (&buffer, 0, length, 0, true, channels > 1);
    std::vector<float> mono ((size_t) length, 0.0f);
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < length; ++i)
            mono[(size_t) i] += buffer.getSample (c, i) / (float) channels;
    return analyse (mono.data(), length, reader->sampleRate, file.getFileNameWithoutExtension().toStdString(), error, settings);
}
} // namespace ModalFromSound
