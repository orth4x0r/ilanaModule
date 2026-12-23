// Derived from Vital by Matt Tytel, GPLv3.
// Copyright 2013-2019 Matt Tytel (original Vital sources: src/common/wavetable/*, line_generator.*,
// src/synthesis/lookups/wave_frame.*, wavetable.*, load_save.cpp helpers). This file is a faithful port of
// WavetableCreator::jsonToState()/render() onto juce::var / juce::dsp::FFT for use at preset import time.
//
// Vital is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation, either version 3 of the License, or (at your option)
// any later version.

#include "VitalWavetable.h"
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace vitalimport
{
namespace
{
using cplx = std::complex<float>;
constexpr int kN = kVitalWaveformSize;          // 2048
constexpr int kNumRealComplex = kN / 2 + 1;     // 1025
constexpr float kPi = 3.1415926535897932384626433832795f;
constexpr int kNumFramesMax = kVitalMaxFrames;  // kNumOscillatorWaveFrames (257)
constexpr float kDefaultFrequencyRatio = 1.0f;
constexpr float kDefaultSampleRate = 44100.0f;
constexpr int kDefaultFileSampleRate = 44100;
constexpr float kPcmScale = 32767.0f;

// ---------------------------------------------------------------------------------------------------------
// juce::var helpers (nlohmann::json replacement)
// ---------------------------------------------------------------------------------------------------------
bool has (const juce::var& v, const char* key)
{
    auto* o = v.getDynamicObject();
    return o != nullptr && o->hasProperty (key);
}
juce::var prop (const juce::var& v, const char* key)
{
    auto* o = v.getDynamicObject();
    return o != nullptr ? o->getProperty (key) : juce::var();
}
double numOr (const juce::var& v, const char* key, double def)
{
    if (! has (v, key)) return def;
    auto p = prop (v, key);
    if (p.isVoid() || p.isString() || p.isObject() || p.isArray()) return def;
    // (A damaged file can hold anything: a number an int holds, or the default.)
    const auto value = (double) p;
    return std::isfinite (value) ? std::fmin (1.0e9, std::fmax (value, -1.0e9)) : def;
}
bool boolOr (const juce::var& v, const char* key, bool def)
{
    if (! has (v, key)) return def;
    auto p = prop (v, key);
    if (p.isVoid()) return def;
    return (bool) p;
}
juce::String strOr (const juce::var& v, const char* key, const juce::String& def)
{
    if (! has (v, key)) return def;
    auto p = prop (v, key);
    return p.isString() ? p.toString() : def;
}
const juce::Array<juce::var>* arr (const juce::var& v) { return v.getArray(); }

int compareVersionStrings (juce::String a, juce::String b) // LoadSave::compareVersionStrings
{
    a = a.trim();
    b = b.trim();
    if (a.isEmpty() && b.isEmpty())
        return 0;
    juce::String ma = a.upToFirstOccurrenceOf (".", false, true);
    juce::String mb = b.upToFirstOccurrenceOf (".", false, true);
    if (! ma.containsOnly ("0123456789")) ma = "0";
    if (! mb.containsOnly ("0123456789")) mb = "0";
    int va = ma.getIntValue(), vb = mb.getIntValue();
    if (va > vb) return 1;
    if (va < vb) return -1;
    return compareVersionStrings (a.fromFirstOccurrenceOf (".", false, true),
                                  b.fromFirstOccurrenceOf (".", false, true));
}

std::vector<uint8_t> fromBase64 (const juce::String& s)
{
    juce::MemoryOutputStream out;
    juce::Base64::convertFromBase64 (out, s);
    auto* p = static_cast<const uint8_t*> (out.getData());
    return std::vector<uint8_t> (p, p + out.getDataSize());
}
inline int16_t floatToPcm (float f) // utils::floatToPcmData: clamp(f*32767, +-32767) then implicit int16 conversion
{
    float v = std::fmin (kPcmScale, std::fmax (f * kPcmScale, -kPcmScale));
    return (int16_t) v;
}

// ---------------------------------------------------------------------------------------------------------
// WaveFrame
// ---------------------------------------------------------------------------------------------------------
juce::dsp::FFT& fft()
{
    static thread_local juce::dsp::FFT f (11);
    return f;
}

struct Frame
{
    int index = 0;
    float ratio = kDefaultFrequencyRatio;
    float rate = kDefaultSampleRate;
    float time[kN] = {};
    cplx freq[kN] = {};

    void clear()
    {
        ratio = kDefaultFrequencyRatio;
        rate = kDefaultSampleRate;
        for (int i = 0; i < kN; ++i) { freq[i] = 0.0f; time[i] = 0.0f; }
    }
    void multiply (float v)
    {
        for (int i = 0; i < kN; ++i) { time[i] *= v; freq[i] *= v; }
    }
    float maxZeroOffset() const
    {
        float m = 0.0f;
        for (int i = 0; i < kN; ++i) m = std::max (m, std::fabs (time[i]));
        return m;
    }
    void normalize (bool allowPositiveGain)
    {
        constexpr float kMaxInverseMult = 0.0000001f;
        float mx = maxZeroOffset();
        float mn = allowPositiveGain ? kMaxInverseMult : 1.0f;
        float norm = 1.0f / std::max (mn, mx);
        for (int i = 0; i < kN; ++i) time[i] *= norm;
    }
    void addFrom (const Frame& s)
    {
        for (int i = 0; i < kN; ++i) { time[i] += s.time[i]; freq[i] += s.freq[i]; }
    }
    void copy (const Frame& o)
    {
        for (int i = 0; i < kN; ++i) { freq[i] = o.freq[i]; time[i] = o.time[i]; }
    }
    void toFreq()
    {
        std::vector<float> buf (2 * kN, 0.0f);
        std::memcpy (buf.data(), time, kN * sizeof (float));
        fft().performRealOnlyForwardTransform (buf.data(), true);
        for (int i = 0; i < kNumRealComplex; ++i) freq[i] = cplx (buf[2 * i], buf[2 * i + 1]);
        for (int i = kNumRealComplex; i < kN; ++i) freq[i] = 0.0f; // upper half never affects the time domain
    }
    void toTime()
    {
        std::vector<float> buf (2 * kN, 0.0f);
        for (int i = 0; i < kNumRealComplex; ++i) { buf[2 * i] = freq[i].real(); buf[2 * i + 1] = freq[i].imag(); }
        fft().performRealOnlyInverseTransform (buf.data());
        std::memcpy (time, buf.data(), kN * sizeof (float));
    }
    void removedDc()
    {
        float offset = freq[0].imag();
        freq[0] = 0.0f;
        for (int i = 0; i < kN; ++i) time[i] -= offset;
    }
};

// ---------------------------------------------------------------------------------------------------------
// Tweens
// ---------------------------------------------------------------------------------------------------------
inline float linearTween (float a, float b, float t) { return a + t * (b - a); }

float cubicTween (float prev, float from, float to, float next, float rangePrev, float range, float rangeNext, float t)
{
    float slopeFrom = 0.0f, slopeTo = 0.0f;
    if (rangePrev > 0.0f) slopeFrom = (to - prev) / (1.0f + rangePrev / range);
    if (rangeNext > 0.0f) slopeTo = (next - from) / (1.0f + rangeNext / range);
    float delta = to - from;
    float movement = linearTween (from, to, t);
    float smooth = t * (1.0f - t) * ((1.0f - t) * (slopeFrom - delta) + t * (delta - slopeTo));
    return movement + smooth;
}

// vital::futils::exp2 / exp: Vital uses a polynomial approximation here (not libm), reproduced lane-wise.
inline float vitalExp2 (float exponent)
{
    constexpr float c0 = 1.0f;
    constexpr float c1 = (float) (16970.0 / 24483.0);
    constexpr float c2 = (float) (1960.0 / 8161.0);
    constexpr float c3 = (float) (1360.0 / 24483.0);
    constexpr float c4 = (float) (80.0 / 8161.0);
    constexpr float c5 = (float) (32.0 / 24483.0);

    int integer = (int) std::floor (exponent + 0.5f); // utils::roundToInt
    float t = exponent - (float) integer;
    uint32_t bits = (uint32_t) (integer + 127) << 23;  // utils::pow2ToFloat
    float intPow;
    std::memcpy (&intPow, &bits, 4);

    float cubic = t * (t * (t * c5 + c4) + c3) + c2;
    float interpolate = t * (t * cubic + c1) + c0;
    return intPow * interpolate;
}
inline float vitalExp (float exponent) { return vitalExp2 (exponent * 1.44269504089f); }

inline float powerScaleF (float value, float power) // futils::powerScale (mono)
{
    constexpr float kMinPower = 0.01f;
    if (std::fabs (power) < kMinPower) return value;
    float numerator = vitalExp (power * value) - 1.0f;
    float denominator = vitalExp (power) - 1.0f;
    return numerator / denominator;
}
inline double highResPowerScale (double value, double power) // anonymous powerScale in filter/warp
{
    constexpr float kMinPower = 0.01f;
    if (std::fabs (power) < kMinPower) return value;
    double absValue = std::fabs (value);
    double numerator = std::exp (power * absValue) - 1.0f;
    double denominator = std::exp (power) - 1.0f;
    if (value >= 0.0f) return numerator / denominator;
    return -numerator / denominator;
}
inline float clampf (float v, float lo, float hi) { return std::fmin (hi, std::fmax (v, lo)); }

// ---------------------------------------------------------------------------------------------------------
// LineGenerator (resolution 2048)
// ---------------------------------------------------------------------------------------------------------
struct LineGen
{
    static constexpr int kMaxPoints = 100;
    std::pair<float, float> points[kMaxPoints] = {};
    float powers[kMaxPoints] = {};
    int numPoints = 2;
    bool smooth = false;
    juce::String name;
    float buffer[kN + 3] = {};

    LineGen() { initLinear(); }

    void initLinear()
    {
        points[0] = { 0.0f, 1.0f };
        points[1] = { 1.0f, 0.0f };
        powers[0] = 0.0f; powers[1] = 0.0f;
        numPoints = 2;
        name = "Linear";
        smooth = false;
        render();
    }

    static bool isValidJson (const juce::var& d)
    {
        return has (d, "num_points") && has (d, "points") && has (d, "powers")
            && prop (d, "points").isArray() && prop (d, "powers").isArray();
    }

    void jsonToState (const juce::var& data)
    {
        numPoints = (int) numOr (data, "num_points", 2);
        auto pointData = prop (data, "points");
        auto powerData = prop (data, "powers");
        name = strOr (data, "name", "");
        smooth = boolOr (data, "smooth", false);

        // (A damaged line can hold fewer points than powers, or claim more than it holds.)
        int numRead = std::min ({ kMaxPoints, powerData.size(), pointData.size() / 2 });
        for (int i = 0; i < numRead; ++i)
        {
            points[i] = { (float) (double) pointData[2 * i], (float) (double) pointData[2 * i + 1] };
            powers[i] = (float) (double) powerData[i];
        }
        numPoints = std::max (1, std::min (numPoints, kMaxPoints));
        render();
    }

    juce::var stateToJson() const
    {
        juce::Array<juce::var> pointData, powerData;
        for (int i = 0; i < numPoints; ++i)
        {
            pointData.add ((double) points[i].first);
            pointData.add ((double) points[i].second);
            powerData.add ((double) powers[i]);
        }
        auto* o = new juce::DynamicObject();
        o->setProperty ("num_points", numPoints);
        o->setProperty ("points", pointData);
        o->setProperty ("powers", powerData);
        o->setProperty ("name", name);
        o->setProperty ("smooth", smooth);
        return juce::var (o);
    }

    static float smoothTransition (float t) { return 0.5f * std::sin ((t - 0.5f) * kPi) + 0.5f; }

    void render() // loop_ == false (never set by the wavetable creator)
    {
        int n = std::max (1, numPoints);
        int pointIndex = 0;
        std::pair<float, float> lastPoint = points[pointIndex];
        float currentPower = 0.0f;
        std::pair<float, float> currentPoint = points[pointIndex];
        for (int i = 0; i < kN; ++i)
        {
            float x = i / (kN - 1.0f);
            float t = 1.0f;
            if (currentPoint.first > lastPoint.first)
                t = (x - lastPoint.first) / (currentPoint.first - lastPoint.first);
            if (smooth)
                t = smoothTransition (t);
            t = clampf (powerScaleF (t, currentPower), 0.0f, 1.0f);
            float y = lastPoint.second + t * (currentPoint.second - lastPoint.second);
            buffer[i + 1] = 1.0f - y;

            while (x > currentPoint.first && pointIndex < n)
            {
                currentPower = powers[pointIndex % n];
                pointIndex++;
                lastPoint = currentPoint;
                currentPoint = points[pointIndex % n];
                if (pointIndex >= n)
                {
                    currentPoint.first += 1.0f;
                    break;
                }
            }
        }
        buffer[0] = buffer[1];
        buffer[kN + 1] = buffer[kN];
        buffer[kN + 2] = buffer[kN];
    }
    const float* data() const { return buffer + 1; }
};

// ---------------------------------------------------------------------------------------------------------
// Vital's utils::RandomGenerator (std::mt19937 + uniform_real_distribution<float>), reproduced explicitly so the
// result does not depend on the standard library implementation (this matches libstdc++).
// ---------------------------------------------------------------------------------------------------------
struct VitalRandom
{
    std::mt19937 engine;
    float lo, hi;
    VitalRandom (float mn, float mx) : engine (0), lo (mn), hi (mx) {}
    void seed (int s) { engine.seed ((uint32_t) s); }
    float next()
    {
        float ret = (float) (engine() - std::mt19937::min()) / 4294967296.0f; // generate_canonical<float,24>
        if (ret >= 1.0f) ret = std::nextafter (1.0f, 0.0f);
        return (ret * (hi - lo)) + lo;
    }
};

// ---------------------------------------------------------------------------------------------------------
// Keyframe interpolation (WavetableComponent::interpolate)
// ---------------------------------------------------------------------------------------------------------
enum InterpStyle { kInterpNone = 0, kInterpLinear = 1, kInterpCubic = 2 };

template <class K>
int indexFromPosition (const std::vector<K>& keys, int position)
{
    int index = 0;
    for (auto& k : keys)
    {
        if (position < k.pos) break;
        ++index;
    }
    return index;
}

template <class K>
void insertKey (std::vector<K>& keys, const K& key)
{
    keys.insert (keys.begin() + indexFromPosition (keys, key.pos), key);
}

template <class K>
void interpolateKeys (const std::vector<K>& keys, int style, K& dest, float position)
{
    int n = (int) keys.size();
    if (n == 0) return;

    int index = indexFromPosition (keys, (int) position) - 1;
    int clamped = std::min (std::max (index, 0), n - 1);
    const K& from = keys[(size_t) clamped];

    if (index < 0 || index >= n - 1 || style == kInterpNone)
        dest.copyFrom (from);
    else if (style == kInterpLinear)
    {
        const K& to = keys[(size_t) index + 1];
        int fromPos = keys[(size_t) index].pos, toPos = keys[(size_t) index + 1].pos;
        float t = (1.0f * position - fromPos) / (toPos - fromPos);
        dest.interpolate (from, to, t);
    }
    else if (style == kInterpCubic)
    {
        int nextIndex = index + 2, prevIndex = index - 1;
        if (nextIndex >= n) nextIndex = index;
        if (prevIndex < 0) prevIndex = index + 1;
        const K& to = keys[(size_t) index + 1];
        const K& next = keys[(size_t) nextIndex];
        const K& prev = keys[(size_t) prevIndex];
        int fromPos = keys[(size_t) index].pos, toPos = keys[(size_t) index + 1].pos;
        float t = (1.0f * position - fromPos) / (toPos - fromPos);
        dest.smooth (prev, from, to, next, t);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Components
// ---------------------------------------------------------------------------------------------------------
enum class CType { Wave, Line, File, Shepard, Phase, Window, Filter, Slew, Fold, Warp };

struct Component
{
    int interp = kInterpLinear;
    virtual ~Component() = default;
    virtual CType type() const = 0;
    virtual void render (Frame& wf, float position) = 0;
    virtual void load (const juce::var& data, juce::StringArray& notes) = 0;
    virtual int lastKeyframePosition() const = 0;
    virtual bool hasKeyframes() const { return true; }
    virtual void prerender() {}
};

template <class K>
struct Keyed : Component
{
    std::vector<K> keys;
    K compute;

    int lastKeyframePosition() const override
    {
        if (keys.empty()) return 0;
        if (! hasKeyframes()) return kNumFramesMax - 1;
        return keys.back().pos;
    }
    void interpolateCompute (float position) { interpolateKeys (keys, interp, compute, position); }

    // reads keyframes (sorted insert like insertNewKeyframe) and interpolation_style
    template <class Fn>
    void loadKeys (const juce::var& data, Fn&& readKey)
    {
        keys.clear();
        if (auto* a = arr (prop (data, "keyframes")))
            for (auto& jk : *a)
            {
                K k;
                k.pos = std::max (0, std::min (kNumFramesMax - 1, (int) numOr (jk, "position", 0)));
                readKey (k, jk);
                insertKey (keys, k);
            }
        if (has (data, "interpolation_style")) interp = (int) numOr (data, "interpolation_style", kInterpLinear);
    }
};

// ---- Wave Source -----------------------------------------------------------------------------------------
void linearFrequencyInterpolate (Frame* dest, const Frame* from, const Frame* to, float t)
{
    for (int i = 0; i < kNumRealComplex; ++i)
    {
        float amplitudeFrom = std::sqrt (std::abs (from->freq[i]));
        float amplitudeTo = std::sqrt (std::abs (to->freq[i]));
        float amplitude = linearTween (amplitudeFrom, amplitudeTo, t);
        amplitude *= amplitude;

        float phaseFrom = std::arg (from->freq[i]);
        float phaseDelta = std::arg (std::conj (from->freq[i]) * to->freq[i]);
        float phase = phaseFrom + t * phaseDelta;
        if (amplitudeFrom == 0)
            phase = std::arg (to->freq[i]);
        dest->freq[i] = std::polar (amplitude, phase);
    }

    float dcFrom = from->freq[0].real(); // NB: reads after dest was written (dest may alias from, as in Vital)
    float dcTo = to->freq[0].real();
    dest->freq[0] = linearTween (dcFrom, dcTo, t);

    int last = kNumRealComplex - 1;
    float lastFrom = from->freq[last].real();
    float lastTo = to->freq[last].real();
    dest->freq[last] = linearTween (lastFrom, lastTo, t);

    dest->toTime();
}

struct WSKey
{
    int pos = 0;
    int mode = 1; // WaveSource::kFrequency
    std::unique_ptr<Frame> wf { new Frame() };

    WSKey() = default;
    WSKey (const WSKey& o) : pos (o.pos), mode (o.mode), wf (new Frame (*o.wf)) {}
    WSKey& operator= (const WSKey& o) { pos = o.pos; mode = o.mode; *wf = *o.wf; return *this; }

    void copyFrom (const WSKey& k) { wf->copy (*k.wf); }

    void interpolate (const WSKey& from, const WSKey& to, float t)
    {
        if (mode == 1)
            linearFrequencyInterpolate (wf.get(), from.wf.get(), to.wf.get(), t);
        else
        {
            for (int i = 0; i < kN; ++i)
                wf->time[i] = linearTween (from.wf->time[i], to.wf->time[i], t);
            wf->toFreq();
        }
    }

    void smooth (const WSKey& prevK, const WSKey& fromK, const WSKey& toK, const WSKey& nextK, float t)
    {
        const Frame* prev = prevK.wf.get(); const Frame* from = fromK.wf.get();
        const Frame* to = toK.wf.get(); const Frame* next = nextK.wf.get();
        float rangePrev = (float) (fromK.pos - prevK.pos);
        float range = (float) (toK.pos - fromK.pos);
        float rangeNext = (float) (nextK.pos - toK.pos);

        if (mode == 1)
        {
            for (int i = 0; i < kNumRealComplex; ++i)
            {
                float aPrev = std::sqrt (std::abs (prev->freq[i]));
                float aFrom = std::sqrt (std::abs (from->freq[i]));
                float aTo = std::sqrt (std::abs (to->freq[i]));
                float aNext = std::sqrt (std::abs (next->freq[i]));
                float amplitude = cubicTween (aPrev, aFrom, aTo, aNext, rangePrev, range, rangeNext, t);
                amplitude *= amplitude;

                float dFrom = std::arg (std::conj (prev->freq[i]) * from->freq[i]);
                float dTo = std::arg (std::conj (from->freq[i]) * to->freq[i]);
                float dNext = std::arg (std::conj (to->freq[i]) * next->freq[i]);
                float phasePrev = std::arg (prev->freq[i]);
                float phaseFrom = phasePrev;
                if (aFrom) phaseFrom += dFrom;
                float phaseTo = phaseFrom;
                if (aTo) phaseTo += dTo;
                float phaseNext = phaseTo;
                if (aNext) phaseNext += dNext;

                float phase = cubicTween (phasePrev, phaseFrom, phaseTo, phaseNext, rangePrev, range, rangeNext, t);
                wf->freq[i] = std::polar (amplitude, phase);
            }
            float dcPrev = prev->freq[0].real(), dcFrom = from->freq[0].real();
            float dcTo = to->freq[0].real(), dcNext = next->freq[0].real();
            wf->freq[0] = cubicTween (dcPrev, dcFrom, dcTo, dcNext, rangePrev, range, rangeNext, t);
            int last = kNumRealComplex - 1;
            wf->freq[last] = cubicTween (prev->freq[last].real(), from->freq[last].real(), to->freq[last].real(),
                                         next->freq[last].real(), rangePrev, range, rangeNext, t);
            wf->toTime();
        }
        else
        {
            for (int i = 0; i < kN; ++i)
                wf->time[i] = cubicTween (prev->time[i], from->time[i], to->time[i], next->time[i],
                                          rangePrev, range, rangeNext, t);
            wf->toFreq();
        }
    }
};

void loadWaveKeys (Keyed<WSKey>& c, const juce::var& data, int mode, juce::StringArray& notes)
{
    c.loadKeys (data, [&] (WSKey& k, const juce::var& jk)
    {
        k.mode = mode;
        auto bytes = fromBase64 (strOr (jk, "wave_data", ""));
        if (bytes.size() < kN * sizeof (float))
            notes.add ("Wave Source keyframe has short wave_data; zero padded");
        size_t n = std::min (bytes.size(), kN * sizeof (float));
        if (n > 0) std::memcpy (k.wf->time, bytes.data(), n);
        k.wf->toFreq();
    });
    c.compute.mode = mode;
}

struct WaveSourceC : Keyed<WSKey>
{
    int mode = 1; // kFrequency
    CType type() const override { return CType::Wave; }
    void load (const juce::var& data, juce::StringArray& notes) override
    {
        mode = (int) numOr (data, "interpolation", 1);
        loadWaveKeys (*this, data, mode, notes);
    }
    void render (Frame& wf, float position) override
    {
        compute.mode = mode;
        interpolateCompute (position);
        wf.copy (*compute.wf);
    }
};

struct ShepardC : WaveSourceC
{
    Frame loop;
    CType type() const override { return CType::Shepard; }
    bool hasKeyframes() const override { return false; }
    void render (Frame& wf, float position) override
    {
        if (keys.empty()) return;
        Frame* key = keys[0].wf.get();
        for (int i = 0; i < kN / 2; ++i)
        {
            loop.freq[i * 2] = key->freq[i];
            loop.freq[i * 2 + 1] = 0.0f;
        }
        loop.toTime();

        // compute_frame_->interpolate(keyframe, loop_frame_, t): WaveSourceKeyframe::interpolate with t
        WSKey loopKey;
        loopKey.wf->copy (loop);
        loopKey.mode = mode;
        compute.mode = mode;
        compute.interpolate (keys[0], loopKey, position / (kNumFramesMax - 1.0f));
        wf.copy (*compute.wf);
    }
};

// ---- Line Source -----------------------------------------------------------------------------------------
struct LineKey
{
    int pos = 0;
    LineGen lg;
    float pull = 0.0f;

    void copyFrom (const LineKey& k)
    {
        lg.numPoints = k.lg.numPoints;
        lg.smooth = k.lg.smooth;
        for (int i = 0; i < lg.numPoints; ++i) { lg.points[i] = k.lg.points[i]; lg.powers[i] = k.lg.powers[i]; }
    }
    void interpolate (const LineKey& from, const LineKey& to, float t)
    {
        float relativePower = from.pull - to.pull;
        float adjustedT = powerScaleF (t, relativePower);
        int n = from.lg.numPoints;
        lg.numPoints = n;
        lg.smooth = from.lg.smooth;
        for (int i = 0; i < n; ++i)
        {
            auto fp = from.lg.points[i];
            auto tp = to.lg.points[i];
            lg.points[i] = { linearTween (fp.first, tp.first, adjustedT), linearTween (fp.second, tp.second, adjustedT) };
            lg.powers[i] = linearTween (from.lg.powers[i], to.lg.powers[i], adjustedT);
        }
    }
    void smooth (const LineKey&, const LineKey&, const LineKey&, const LineKey&, float) {} // base no-op
};

struct LineC : Keyed<LineKey>
{
    CType type() const override { return CType::Line; }
    void load (const juce::var& data, juce::StringArray&) override
    {
        loadKeys (data, [] (LineKey& k, const juce::var& jk)
        {
            k.pull = (float) numOr (jk, "pull_power", 0.0);
            if (has (jk, "line")) k.lg.jsonToState (prop (jk, "line"));
        });
    }
    void render (Frame& wf, float position) override
    {
        interpolateCompute (position);
        compute.lg.render();
        std::memcpy (wf.time, compute.lg.data(), kN * sizeof (float));
        for (int i = 0; i < kN; ++i) wf.time[i] = wf.time[i] * 2.0f - 1.0f;
        wf.toFreq();
    }
};

// ---- Audio File Source -----------------------------------------------------------------------------------
struct FileKey
{
    int pos = 0;
    double start = 0.0, fade = 1.0;
    void copyFrom (const FileKey& k) { start = k.start; fade = k.fade; }
    void interpolate (const FileKey& from, const FileKey& to, float t)
    {
        start = linearTween ((float) from.start, (float) to.start, t);
        fade = linearTween ((float) from.fade, (float) to.fade, t);
    }
    void smooth (const FileKey&, const FileKey&, const FileKey&, const FileKey&, float) {}
};

struct FileC : Keyed<FileKey>
{
    enum Fade { WaveBlend, NoInterpolate, TimeInterpolate, FreqInterpolate };
    enum Phase { PNone, PClear, PVocode };

    std::vector<float> data; // [0] = extra leading sample, [1..size] = audio, then 3 extra
    int size = 0;
    int sampleRate = kDefaultFileSampleRate;
    bool loaded = false;
    double windowSize = kN;
    int fadeStyle = WaveBlend, phaseStyle = PNone;
    bool normalizeGain = false, normalizeMult = false;
    int randomSeed = 0;
    float overriddenPhase[kN] = {};
    Frame fromFrame, toFrame;

    CType type() const override { return CType::File; }

    void load (const juce::var& d, juce::StringArray& notes) override
    {
        normalizeGain = boolOr (d, "normalize_gain", false);
        normalizeMult = has (d, "normalize_mult") ? boolOr (d, "normalize_mult", true) : true;
        windowSize = std::fmin (1.0e6, std::fmax (1.0, numOr (d, "window_size", kN)));
        fadeStyle = (int) numOr (d, "fade_style", WaveBlend);
        phaseStyle = (int) numOr (d, "phase_style", PNone);
        if (has (d, "random_seed")) randomSeed = (int) numOr (d, "random_seed", 0);
        else if (phaseStyle == PVocode)
            notes.add ("Audio File Source: vocode phase without random_seed (Vital would use a random one); used seed 0");
        writePhaseOverrideBuffer();

        loadKeys (d, [] (FileKey& k, const juce::var& jk)
        {
            k.start = std::fmin (1.0e8, std::fmax (numOr (jk, "start_position", 0.0), -1.0e8));
            k.fade = std::fmin (1.0, std::fmax (numOr (jk, "window_fade", 1.0), 0.0));
        });

        int sr = has (d, "audio_sample_rate") ? (int) numOr (d, "audio_sample_rate", kDefaultFileSampleRate)
                                              : kDefaultFileSampleRate;
        auto bytes = fromBase64 (strOr (d, "audio_file", ""));
        int n = (int) (bytes.size() / sizeof (int16_t));
        std::vector<float> audio ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            int16_t s;
            std::memcpy (&s, bytes.data() + 2 * (size_t) i, 2);
            audio[(size_t) i] = s * (1.0f / kPcmScale);
        }
        loadBuffer (audio.data(), n, sr);
    }

    void writePhaseOverrideBuffer()
    {
        if (phaseStyle == PClear)
        {
            for (int i = 0; i < kN / 2; ++i)
            {
                overriddenPhase[2 * i] = -0.5f * kPi;
                overriddenPhase[2 * i + 1] = 0.5f * kPi;
            }
        }
        else if (phaseStyle == PVocode)
        {
            VitalRandom rng (-kPi, kPi);
            rng.seed (randomSeed);
            for (int i = 0; i < kN; ++i) overriddenPhase[i] = rng.next();
        }
    }

    void loadBuffer (const float* buffer, int n, int sr)
    {
        sampleRate = sr;
        size = n;
        data.assign ((size_t) n + 4, 0.0f); // kExtraBufferSamples
        if (n > 0) std::memcpy (data.data() + 1, buffer, (size_t) n * sizeof (float));
        data[0] = data[1];
        for (int i = 1; i < 4; ++i) data[(size_t) size + (size_t) i] = data[(size_t) n];
        loaded = true;
    }

    float sample (float position) const
    {
        const float* b = data.data();
        float cp = clampf (position, 0.0f, (float) (size - 1));
        int s = (int) cp;
        float t = cp - s;
        float halfT = t * 0.5f;
        float halfT2 = t * halfT;
        float halfT3 = halfT2 * t;
        float halfThreeT3 = halfT3 * 3.0f;
        float c0 = halfT2 * 2.0f - halfT3 - halfT;
        float c1 = (halfThreeT3 - halfT2 * 5.0f) + 1.0f;
        float c2 = (halfT + halfT2 * 4.0f) - halfThreeT3;
        float c3 = halfT3 - halfT2;
        float row01 = c0 * b[s] + c1 * b[s + 1];
        float row012 = row01 + c2 * b[s + 2];
        return row012 + c3 * b[s + 3];
    }

    void renderWaveBlend (Frame& wf)
    {
        double ws = windowSize, start = compute.start, fadeP = compute.fade;
        double windowRatio = ws / kN;
        int middle = kN / 2;
        // (A start before the file's own counts back round the frame.)
        const auto startAt = (long long) (start / windowRatio + ws / 2.0f + middle) % kN;
        int startIndex = (int) (startAt < 0 ? startAt + kN : startAt);

        for (int i = 0; i < kN; ++i)
        {
            double t = i / (kN * 1.0);
            double position = start + t * ws;
            int w = (startIndex + i) % kN;
            wf.time[w] = sample ((float) position);
        }
        int fadeSamples = (int) (fadeP * kN);
        double fadeSize = fadeSamples * windowRatio;
        for (int i = 0; i < fadeSamples; ++i)
        {
            double t = i / (fadeSamples - 1.0f);
            double fade = 0.5 + 0.5 * std::cos (kPi * t);
            int w = (startIndex + i) % kN;
            double position = start + ws + t * fadeSize;
            double existing = wf.time[w];
            double fadeValue = sample ((float) position);
            wf.time[w] = (float) linearTweenD (existing, fadeValue, fade);
        }
        wf.toFreq();
    }
    static double linearTweenD (double a, double b, double t) { return t * (b - a) + a; } // utils::interpolate(double)

    void renderNoInterpolate (Frame& wf)
    {
        double cyclesIn = compute.start / windowSize;
        int cycle = (int) cyclesIn;
        double startIndex = cycle * windowSize;
        for (int i = 0; i < kN; ++i)
        {
            double t = i / (kN * 1.0);
            wf.time[i] = sample ((float) (startIndex + t * windowSize));
        }
        wf.toFreq();
    }

    void renderTimeInterpolate (Frame& wf)
    {
        double cyclesIn = compute.start / windowSize;
        int fromCycle = (int) cyclesIn;
        int toCycle = fromCycle + 1;
        float transition = (float) (cyclesIn - fromCycle);
        double sFrom = fromCycle * windowSize, sTo = toCycle * windowSize;
        for (int i = 0; i < kN; ++i)
        {
            double t = i / (kN * 1.0);
            float a = sample ((float) (sFrom + t * windowSize));
            float b = sample ((float) (sTo + t * windowSize));
            wf.time[i] = a + transition * (b - a);
        }
        wf.toFreq();
    }

    void renderFreqInterpolate (Frame& wf)
    {
        double cyclesIn = compute.start / windowSize;
        int fromCycle = (int) cyclesIn;
        int toCycle = fromCycle + 1;
        float transition = (float) (cyclesIn - fromCycle);
        double sFrom = fromCycle * windowSize, sTo = toCycle * windowSize;
        for (int i = 0; i < kN; ++i)
        {
            double t = i / (kN * 1.0);
            fromFrame.time[i] = sample ((float) (sFrom + t * windowSize));
            toFrame.time[i] = sample ((float) (sTo + t * windowSize));
        }
        fromFrame.toFreq();
        toFrame.toFreq();
        linearFrequencyInterpolate (&fromFrame, &fromFrame, &toFrame, transition); // dest aliases from, as in Vital
        wf.copy (fromFrame);
    }

    void renderKeyframe (Frame& wf)
    {
        if (size <= 0) { wf.clear(); return; }
        if (fadeStyle == WaveBlend) renderWaveBlend (wf);
        else if (fadeStyle == NoInterpolate) renderNoInterpolate (wf);
        else if (fadeStyle == TimeInterpolate) renderTimeInterpolate (wf);
        else if (fadeStyle == FreqInterpolate) renderFreqInterpolate (wf);

        if (phaseStyle == PClear || phaseStyle == PVocode)
            for (int i = 0; i < kN; ++i)
                wf.freq[i] = std::polar (std::abs (wf.freq[i]), overriddenPhase[i]);
        wf.toTime();
    }

    void render (Frame& wf, float position) override
    {
        if (! loaded) { wf.clear(); return; }
        interpolateCompute (position);
        renderKeyframe (wf);
        wf.ratio = (float) (windowSize / kN);
        wf.rate = (float) sampleRate;
        if (normalizeMult) wf.normalize (normalizeGain);
        wf.toFreq();
    }
};

// ---- Modifiers -------------------------------------------------------------------------------------------
struct PhaseKey
{
    int pos = 0; float phase = 0.0f, mix = 1.0f;
    void copyFrom (const PhaseKey& k) { phase = k.phase; mix = k.mix; }
    void interpolate (const PhaseKey& a, const PhaseKey& b, float t)
    { phase = linearTween (a.phase, b.phase, t); mix = linearTween (a.mix, b.mix, t); }
    void smooth (const PhaseKey&, const PhaseKey&, const PhaseKey&, const PhaseKey&, float) {}
};

struct PhaseC : Keyed<PhaseKey>
{
    enum { Normal, EvenOdd, Harmonic, HarmonicEvenOdd, Clear };
    int style = Normal;
    CType type() const override { return CType::Phase; }
    void load (const juce::var& d, juce::StringArray&) override
    {
        loadKeys (d, [] (PhaseKey& k, const juce::var& jk)
        { k.phase = (float) numOr (jk, "phase", 0.0); k.mix = (float) numOr (jk, "mix", 1.0); });
        style = (int) numOr (d, "style", Normal);
    }
    static cplx multiplyAndMix (cplx value, cplx mult, float mix)
    {
        cplx result = value * mult;
        return mix * result + (1.0f - mix) * value;
    }
    void render (Frame& wf, float position) override
    {
        interpolateCompute (position);
        float mix = compute.mix;
        cplx phaseShift = std::polar (1.0f, -compute.phase);
        if (style == Harmonic)
        {
            for (int i = 0; i < kN; ++i) wf.freq[i] = multiplyAndMix (wf.freq[i], phaseShift, mix);
        }
        else if (style == HarmonicEvenOdd)
        {
            cplx oddShift = 1.0f / phaseShift;
            for (int i = 0; i < kN; i += 2)
            {
                wf.freq[i] = multiplyAndMix (wf.freq[i], phaseShift, mix);
                wf.freq[i + 1] = multiplyAndMix (wf.freq[i + 1], oddShift, mix);
            }
        }
        else if (style == Normal)
        {
            cplx current = 1.0f;
            for (int i = 0; i < kN; ++i)
            {
                wf.freq[i] = multiplyAndMix (wf.freq[i], current, mix);
                current *= phaseShift;
            }
        }
        else if (style == EvenOdd)
        {
            cplx current = 1.0f;
            for (int i = 0; i < kN; i += 2)
            {
                wf.freq[i] = multiplyAndMix (wf.freq[i], current, mix);
                cplx oddShift = 1.0f / (current * phaseShift);
                wf.freq[i + 1] = multiplyAndMix (wf.freq[i + 1], oddShift, mix);
                current *= phaseShift * phaseShift;
            }
        }
        else if (style == Clear)
        {
            for (int i = 0; i < kN; ++i) wf.freq[i] = std::abs (wf.freq[i]);
        }
        wf.toTime();
    }
};

struct FilterKey
{
    int pos = 0; float cutoff = 4.0f, shape = 0.5f;
    void copyFrom (const FilterKey& k) { shape = k.shape; cutoff = k.cutoff; }
    void interpolate (const FilterKey& a, const FilterKey& b, float t)
    { shape = linearTween (a.shape, b.shape, t); cutoff = linearTween (a.cutoff, b.cutoff, t); }
    void smooth (const FilterKey&, const FilterKey&, const FilterKey&, const FilterKey&, float) {}
};

struct FilterC : Keyed<FilterKey>
{
    enum { LowPass, BandPass, HighPass, Comb };
    int style = LowPass;
    bool normalize = true;
    CType type() const override { return CType::Filter; }
    void load (const juce::var& d, juce::StringArray&) override
    {
        loadKeys (d, [] (FilterKey& k, const juce::var& jk)
        { k.cutoff = (float) numOr (jk, "cutoff", 4.0); k.shape = (float) numOr (jk, "shape", 0.5); });
        style = (int) numOr (d, "style", LowPass);
        normalize = boolOr (d, "normalize", true);
    }
    static float combWave (float t, float power)
    {
        float range = t - std::floor (t);
        return (float) (2.0f * highResPowerScale (1.0f - std::fabs (2.0f * range - 1.0f), power));
    }
    float multiplier (float index) const
    {
        constexpr float kMinPower = -9.0f, kMaxPower = 9.0f;
        constexpr int kMaxSlopeReach = 128;
        float cutoffIndex = std::pow (2.0f, compute.cutoff);
        float cutoffDelta = index - cutoffIndex;
        float sh2 = compute.shape * compute.shape;
        float slope = 1.0f / (1.0f + sh2 * ((float) kMaxSlopeReach - 1.0f));
        float power = kMinPower + compute.shape * (kMaxPower - kMinPower);

        if (style == LowPass) return clampf (1.0f - slope * cutoffDelta, 0.0f, 1.0f);
        if (style == BandPass) return clampf (1.0f - std::fabs (slope * cutoffDelta), 0.0f, 1.0f);
        if (style == HighPass) return clampf (1.0f + slope * cutoffDelta, 0.0f, 1.0f);
        if (style == Comb) return combWave (index / (cutoffIndex * 2.0f), power);
        return 0.0f;
    }
    void render (Frame& wf, float position) override
    {
        interpolateCompute (position);
        for (int i = 0; i < kNumRealComplex; ++i) wf.freq[i] *= multiplier ((float) i);
        wf.toTime();
        if (normalize)
        {
            wf.normalize (true);
            wf.toFreq();
        }
    }
};

struct SlewKey
{
    int pos = 0; float up = 0.0f, down = 0.0f;
    void copyFrom (const SlewKey& k) { down = k.down; up = k.up; }
    void interpolate (const SlewKey& a, const SlewKey& b, float t)
    { down = linearTween (a.down, b.down, t); up = linearTween (a.up, b.up, t); }
    void smooth (const SlewKey&, const SlewKey&, const SlewKey&, const SlewKey&, float) {}
};

struct SlewC : Keyed<SlewKey>
{
    CType type() const override { return CType::Slew; }
    void load (const juce::var& d, juce::StringArray&) override
    {
        loadKeys (d, [] (SlewKey& k, const juce::var& jk)
        { k.up = (float) numOr (jk, "up_run_rise", 0.0); k.down = (float) numOr (jk, "down_run_rise", 0.0); });
    }
    void render (Frame& wf, float position) override
    {
        interpolateCompute (position);
        float minSlewLimit = 1.0f / kN;
        float maxUp = (2.0f / kN) / std::max (compute.up, minSlewLimit);
        float maxDown = (2.0f / kN) / std::max (compute.down, minSlewLimit);
        float current = wf.time[0];
        for (int i = 1; i < 2 * kN; ++i)
        {
            int index = i % kN;
            float target = wf.time[index];
            float delta = target - current;
            if (delta > 0.0f) current += std::min (delta, maxUp);
            else current -= std::min (-delta, maxDown);
            wf.time[index] = current;
        }
        wf.toFreq();
    }
};

struct FoldKey
{
    int pos = 0; float boost = 1.0f;
    void copyFrom (const FoldKey& k) { boost = k.boost; }
    void interpolate (const FoldKey& a, const FoldKey& b, float t) { boost = linearTween (a.boost, b.boost, t); }
    void smooth (const FoldKey&, const FoldKey&, const FoldKey&, const FoldKey&, float) {}
};

struct FoldC : Keyed<FoldKey>
{
    CType type() const override { return CType::Fold; }
    void load (const juce::var& d, juce::StringArray&) override
    { loadKeys (d, [] (FoldKey& k, const juce::var& jk) { k.boost = (float) numOr (jk, "fold_boost", 1.0); }); }
    void render (Frame& wf, float position) override
    {
        interpolateCompute (position);
        float maxValue = std::max (1.0f, wf.maxZeroOffset());
        for (int i = 0; i < kN; ++i)
        {
            float value = clampf (wf.time[i] / maxValue, -1.0f, 1.0f);
            float adjusted = maxValue * compute.boost * std::asin (value);
            wf.time[i] = std::sin (adjusted);
        }
        wf.toFreq();
    }
};

struct WarpKey
{
    int pos = 0; float h = 0.0f, v = 0.0f;
    void copyFrom (const WarpKey& k) { h = k.h; v = k.v; }
    void interpolate (const WarpKey& a, const WarpKey& b, float t)
    { h = linearTween (a.h, b.h, t); v = linearTween (a.v, b.v, t); }
    void smooth (const WarpKey&, const WarpKey&, const WarpKey&, const WarpKey&, float) {}
};

struct WarpC : Keyed<WarpKey>
{
    bool hAsym = false, vAsym = false;
    CType type() const override { return CType::Warp; }
    void load (const juce::var& d, juce::StringArray&) override
    {
        loadKeys (d, [] (WarpKey& k, const juce::var& jk)
        { k.h = (float) numOr (jk, "horizontal_power", 0.0); k.v = (float) numOr (jk, "vertical_power", 0.0); });
        hAsym = boolOr (d, "horizontal_asymmetric", false);
        vAsym = boolOr (d, "vertical_asymmetric", false);
    }
    void render (Frame& wf, float position) override
    {
        interpolateCompute (position);
        for (int i = 0; i < kN; ++i) wf.freq[i] = wf.time[i];
        for (int i = 0; i < kN; ++i)
        {
            float horizontal = i / (kN - 1.0f);
            float warped = 0.0f;
            if (hAsym) warped = (float) highResPowerScale (horizontal, compute.h);
            else warped = (float) (0.5f * highResPowerScale (2.0f * horizontal - 1.0f, compute.h) + 0.5f);

            float floatIndex = (kN - 1) * warped;
            int index = (int) floatIndex;
            index = index > kN - 2 ? kN - 2 : (index < 0 ? 0 : index);

            float vFrom = wf.freq[index].real();
            float vTo = wf.freq[index + 1].real();
            float vertical = linearTween (vFrom, vTo, floatIndex - index);
            vertical = clampf (vertical, -1.0f, 1.0f);
            if (vAsym) wf.time[i] = (float) (2.0f * highResPowerScale (0.5f * vertical + 0.5f, compute.v) - 1.0f);
            else wf.time[i] = (float) highResPowerScale (vertical, compute.v);
        }
        wf.toFreq();
    }
};

struct WindowKey
{
    int pos = 0; float left = 0.25f, right = 0.75f;
    void copyFrom (const WindowKey& k) { left = k.left; right = k.right; }
    void interpolate (const WindowKey& a, const WindowKey& b, float t)
    { left = linearTween (a.left, b.left, t); right = linearTween (a.right, b.right, t); }
    void smooth (const WindowKey&, const WindowKey&, const WindowKey&, const WindowKey&, float) {}
};

struct WindowC : Keyed<WindowKey>
{
    enum { Cos, HalfSin, Linear, Square, Wiggle };
    int shape = Cos;
    CType type() const override { return CType::Window; }
    void load (const juce::var& d, juce::StringArray&) override
    {
        loadKeys (d, [] (WindowKey& k, const juce::var& jk)
        { k.left = (float) numOr (jk, "left_position", 0.25); k.right = (float) numOr (jk, "right_position", 0.75); });
        shape = (int) numOr (d, "window_shape", Cos);
    }
    float applyWindow (float t) const
    {
        if (shape == Cos) return 0.5f - 0.5f * std::cos (kPi * t);
        if (shape == HalfSin) return std::sin (kPi * t / 2.0f);
        if (shape == Square) return t < 1.0f ? 0.0f : 1.0f;
        if (shape == Wiggle) return t * std::cos (kPi * (t * 1.5f + 0.5f));
        return t;
    }
    void render (Frame& wf, float position) override
    {
        interpolateCompute (position);
        for (int i = 0; i < kN; ++i)
        {
            float t = i / (kN - 1.0f);
            if (t >= compute.left) break;
            wf.time[i] *= applyWindow (t / compute.left);
        }
        // Vital starts at i == kWaveformSize (one past the frame, harmless there); that sample is never read.
        for (int i = kN - 1; i >= 0; --i)
        {
            float t = i / (kN - 1.0f);
            if (t <= compute.right) break;
            wf.time[i] *= applyWindow ((1.0f - t) / (1.0f - compute.right));
        }
        wf.toFreq();
    }
};

std::unique_ptr<Component> createComponent (const juce::String& type)
{
    if (type == "Wave Source") return std::make_unique<WaveSourceC>();
    if (type == "Line Source") return std::make_unique<LineC>();
    if (type == "Audio File Source") return std::make_unique<FileC>();
    if (type == "Shepard Tone Source") return std::make_unique<ShepardC>();
    if (type == "Phase Shift") return std::make_unique<PhaseC>();
    if (type == "Wave Window") return std::make_unique<WindowC>();
    if (type == "Frequency Filter") return std::make_unique<FilterC>();
    if (type == "Slew Limiter") return std::make_unique<SlewC>();
    if (type == "Wave Folder") return std::make_unique<FoldC>();
    if (type == "Wave Warp") return std::make_unique<WarpC>();
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------
// WavetableCreator::updateJson
// ---------------------------------------------------------------------------------------------------------
void setProp (juce::var& v, const char* key, const juce::var& value)
{
    if (auto* o = v.getDynamicObject()) o->setProperty (key, value);
}

void convertBufferToPcm (juce::var& comp, const char* field)
{
    if (! has (comp, field)) return;
    auto bytes = fromBase64 (prop (comp, field).toString());
    int n = (int) (bytes.size() / sizeof (float));
    std::vector<int16_t> pcm ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        float f;
        std::memcpy (&f, bytes.data() + 4 * (size_t) i, 4);
        pcm[(size_t) i] = floatToPcm (f);
    }
    setProp (comp, field, juce::Base64::toBase64 (pcm.data(), sizeof (int16_t) * (size_t) n));
}

void convertPcmToFloatBuffer (juce::var& kf, const char* field)
{
    if (! has (kf, field)) return;
    auto bytes = fromBase64 (prop (kf, field).toString());
    int n = (int) (bytes.size() / sizeof (int16_t));
    std::vector<float> f ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        int16_t s;
        std::memcpy (&s, bytes.data() + 2 * (size_t) i, 2);
        f[(size_t) i] = s * (1.0f / kPcmScale);
    }
    setProp (kf, field, juce::Base64::toBase64 (f.data(), sizeof (float) * (size_t) n));
}

// calls fn(componentVar&) for every component of every group (data is a deep clone, so edits stick)
template <class Fn>
void forEachComponent (juce::var& data, Fn&& fn)
{
    if (auto* groups = prop (data, "groups").getArray())
        for (auto& g : *groups)
            if (auto* comps = prop (g, "components").getArray())
                for (auto& c : *comps)
                    fn (c);
}

juce::var updateJson (const juce::var& in)
{
    juce::var data = in.clone();
    juce::String version = "0.0.0";
    if (has (data, "version")) version = prop (data, "version").toString();

    if (compareVersionStrings (version, "0.3.3") < 0)
    {
        static const char* kOldOrder[] = { "Wave Source", "Line Source", "Audio File Source", "Phase Shift", "Wave Window",
                                           "Frequency Filter", "Slew Limiter", "Wave Folder", "Wave Warp" };
        forEachComponent (data, [&] (juce::var& c)
        {
            auto t = prop (c, "type");
            if (! t.isString())
            {
                int i = (int) t;
                if (i >= 0 && i < 9) setProp (c, "type", kOldOrder[i]);
            }
        });
    }

    if (compareVersionStrings (version, "0.3.7") < 0)
        forEachComponent (data, [&] (juce::var& c)
        {
            if (prop (c, "type").toString() == "Audio File Source") convertBufferToPcm (c, "audio_file");
        });

    if (compareVersionStrings (version, "0.3.8") < 0)
        setProp (data, "remove_all_dc", false);

    if (compareVersionStrings (version, "0.3.9") < 0 && compareVersionStrings (version, "0.3.7") >= 0)
        forEachComponent (data, [&] (juce::var& c)
        {
            auto t = prop (c, "type").toString();
            if (t == "Wave Source" || t == "Shepard Tone Source")
                if (auto* kfs = prop (c, "keyframes").getArray())
                    for (auto& kf : *kfs) convertPcmToFloatBuffer (kf, "wave_data");
        });

    if (compareVersionStrings (version, "0.4.7") < 0)
        setProp (data, "full_normalize", false);

    if (compareVersionStrings (version, "0.7.7") < 0)
    {
        LineGen converter;
        forEachComponent (data, [&] (juce::var& c)
        {
            if (prop (c, "type").toString() != "Line Source") return;
            int numPoints = (int) numOr (c, "num_points", 0);
            setProp (c, "num_points", numPoints + 2);
            converter.numPoints = std::min (numPoints + 2, LineGen::kMaxPoints);
            if (auto* kfs = prop (c, "keyframes").getArray())
                for (auto& kf : *kfs)
                {
                    auto pointData = prop (kf, "points");
                    auto powerData = prop (kf, "powers");
                    if (numPoints < 1 || numPoints + 2 > LineGen::kMaxPoints || pointData.size() < 2 * numPoints
                        || powerData.size() < numPoints)
                        continue; // malformed legacy keyframe (Vital would read out of range / throw)
                    auto P = [&] (int i) { return (float) (double) pointData[i]; };
                    for (int i = 0; i < numPoints; ++i)
                    {
                        float x = P (2 * i), y = P (2 * i + 1);
                        converter.points[i + 1] = { x, y * 0.5f + 0.5f };
                        converter.powers[i + 1] = (float) (double) powerData[i];
                    }
                    float startX = P (0), startY = P (1);
                    float endX = P (2 * (numPoints - 1)), endY = P (2 * (numPoints - 1) + 1);
                    float rangeX = startX - endX + 1.0f;
                    float y = endY;
                    if (rangeX < 0.001f) y = 0.5f * (startY + endY);
                    else
                    {
                        float t = (1.0f - endX) / rangeX;
                        y = endY + t * (startY - endY);
                    }
                    converter.points[0] = { 0.0f, y * 0.5f + 0.5f };
                    converter.points[numPoints + 1] = { 1.0f, y * 0.5f + 0.5f };
                    converter.powers[0] = 0.0f;
                    converter.powers[numPoints + 1] = 0.0f;
                    setProp (kf, "line", converter.stateToJson());
                }
        });
    }
    return data;
}

// ---------------------------------------------------------------------------------------------------------
// WavetableCreator
// ---------------------------------------------------------------------------------------------------------
struct Group
{
    std::vector<std::unique_ptr<Component>> components;

    bool isShepard() const
    {
        for (auto& c : components)
            if (c->type() != CType::Shepard) return false;
        return true;
    }
    int lastKeyframePosition() const
    {
        int last = 0;
        for (auto& c : components) last = std::max (last, c->lastKeyframePosition());
        return last;
    }
    void render (Frame& wf, float position) const
    {
        wf.index = (int) position;
        for (auto& c : components) c->render (wf, position);
    }
};

RenderedTable renderCreator (const juce::var& data, juce::StringArray notes, juce::String name, juce::String author,
                             bool removeAllDc, bool fullNormalize)
{
    std::vector<Group> groups;
    if (auto* jg = prop (data, "groups").getArray())
        for (auto& g : *jg)
        {
            Group group;
            if (auto* jc = prop (g, "components").getArray())
                for (auto& c : *jc)
                {
                    auto type = prop (c, "type").toString();
                    auto comp = createComponent (type);
                    if (comp == nullptr)
                    {
                        notes.add ("Unknown wavetable component type '" + type + "' skipped (Vital would assert)");
                        continue;
                    }
                    comp->load (c, notes);
                    group.components.push_back (std::move (comp));
                }
            groups.push_back (std::move (group));
        }

    RenderedTable out;
    out.name = name;
    out.author = author;
    out.removeAllDc = removeAllDc;
    out.fullNormalize = fullNormalize;

    int lastWaveframe = 0;
    bool shepard = ! groups.empty();
    for (auto& g : groups)
    {
        lastWaveframe = std::max (lastWaveframe, g.lastKeyframePosition());
        shepard = shepard && g.isShepard();
    }

    out.numFrames = lastWaveframe + 1;
    out.shepard = shepard;
    out.samples.assign ((size_t) out.numFrames * kN, 0.0f);

    auto computeFrame = std::make_unique<Frame>();         // persists across groups/frames, as in Vital
    auto combine = std::make_unique<Frame>();

    float maxSpan = 0.0f;
    for (int position = 0; position < out.numFrames; ++position)
    {
        combine->clear();
        combine->index = position;
        computeFrame->index = position;
        for (auto& g : groups)
        {
            g.render (*computeFrame, (float) position);
            combine->addFrom (*computeFrame);
        }
        if (groups.size() > 1) combine->multiply (1.0f / (float) groups.size());
        if (removeAllDc) combine->removedDc();

        float maxValue = 0.0f, minValue = 0.0f;
        for (int i = 0; i < kN; ++i)
        {
            if (! std::isfinite (combine->time[i])) combine->time[i] = 0.0f; // (a damaged file's numbers)
            maxValue = std::max (combine->time[i], maxValue);
            minValue = std::min (combine->time[i], minValue);
        }
        std::memcpy (out.samples.data() + (size_t) position * kN, combine->time, kN * sizeof (float));
        maxSpan = std::max (maxValue - minValue, maxSpan);
    }

    out.frequencyRatio = computeFrame->ratio;
    out.sampleRate = computeFrame->rate;
    out.maxSpan = maxSpan;

    // Wavetable::postProcess(max_span): only wave_data scaling is relevant to playback of the time-domain frames
    // (the rest rewrites per-harmonic normalised phases used by Vital's spectral/unison features).
    if (fullNormalize && maxSpan > 0.0f)
    {
        float scale = 2.0f / maxSpan;
        out.normalizeScale = scale;
        for (auto& s : out.samples) s *= scale;
    }
    out.notes = notes;
    return out;
}
} // namespace

RenderedTable renderWavetable (const juce::var& wavetableJson)
{
    juce::StringArray notes;

    if (LineGen::isValidJson (wavetableJson))
    {
        // WavetableCreator::initFromLineGenerator: a bare line-generator state becomes a one-keyframe Line Source.
        LineGen generator;
        generator.jsonToState (wavetableJson);

        auto* kf = new juce::DynamicObject();
        kf->setProperty ("position", 0);
        kf->setProperty ("pull_power", 0.0);
        kf->setProperty ("line", generator.stateToJson());
        juce::Array<juce::var> kfs;
        kfs.add (juce::var (kf));
        auto* comp = new juce::DynamicObject();
        comp->setProperty ("type", "Line Source");
        comp->setProperty ("keyframes", kfs);
        comp->setProperty ("interpolation_style", 1);
        comp->setProperty ("num_points", 4);
        juce::Array<juce::var> comps;
        comps.add (juce::var (comp));
        auto* grp = new juce::DynamicObject();
        grp->setProperty ("components", comps);
        juce::Array<juce::var> grps;
        grps.add (juce::var (grp));
        auto* root = new juce::DynamicObject();
        root->setProperty ("groups", grps);
        return renderCreator (juce::var (root), notes, generator.name, "", true, true);
    }

    juce::var data = updateJson (wavetableJson);
    juce::String name = has (data, "name") ? prop (data, "name").toString() : juce::String();
    juce::String author = has (data, "author") ? prop (data, "author").toString() : juce::String();
    bool removeAllDc = has (data, "remove_all_dc") ? boolOr (data, "remove_all_dc", true) : true;
    bool fullNormalize = has (data, "full_normalize") ? boolOr (data, "full_normalize", false) : false;
    return renderCreator (data, notes, name, author, removeAllDc, fullNormalize);
}

} // namespace vitalimport
