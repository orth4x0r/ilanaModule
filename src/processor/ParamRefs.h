#pragma once

// The processor's parameter references, split out of PluginProcessor.h
// (file-length ratchet): the cache entry a read lands on, the ID that
// remembers it, and the per-module ID groups built once so the audio thread
// never allocates strings. IlanaSynthAudioProcessor uses them by these names.

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>

#include "../dsp/LfoSim.h"

namespace ProcessorParams
{
struct ParamCacheEntry
{
    const char* id = nullptr;
    std::uint32_t hash = 0;
    const std::atomic<float>* value = nullptr;
    int index = -1;        // in paramCacheIds (an FX instance's own values are kept by it)
    int destination = -1;
    int parameterIndex = -1; // in getParameters() (the learned CCs' values, ccOverrides)
    bool discrete = false; // a choice, int or bool: read back rounded
    float fallback = 0.0f; // the default, read in place of a non-finite value
};

// A parameter ID that remembers where its value lives: the first read
// looks it up, later reads go straight to it. Assigned and passed
// around like the juce::String it wraps.
class ParamRef
{
public:
    ParamRef() = default;
    ParamRef (const juce::String& newId) : id (newId) {}
    ParamRef (const char* newId) : id (newId) {}
    ParamRef (const ParamRef& other) : id (other.id) {}

    ParamRef& operator= (const ParamRef& other)
    {
        id = other.id;
        entry.store (nullptr, std::memory_order_relaxed);
        return *this;
    }

    const char* toRawUTF8() const { return id.toRawUTF8(); }
    operator const juce::String&() const { return id; }
    operator juce::StringRef() const { return id; }

    juce::String id;
    mutable std::atomic<const ParamCacheEntry*> entry { nullptr };
};

namespace Ids
{
struct OscCoreIds
{
    ParamRef on, table, frame, level, pan, semi, fine, unison, detune, spread, spectral, spectralAmount, chord, out, frameBlend;
};
struct ModSlotIds { ParamRef src, dst, amt, curve, polarity, aux, bypass, stereo; };
struct ModSlotRaw
{
    std::atomic<float>* src = nullptr;
    std::atomic<float>* dst = nullptr;
    std::atomic<float>* amt = nullptr;
    std::atomic<float>* curve = nullptr;
    std::atomic<float>* polarity = nullptr;
    std::atomic<float>* aux = nullptr;
    std::atomic<float>* bypass = nullptr;
    std::atomic<float>* stereo = nullptr;
};
struct LfoIds
{
    ParamRef shape, rate, sync, div, retrig, phase, key, physA, physB, kick;
    std::array<ParamRef, 16> steps;
    std::array<ParamRef, LfoSimInfo::numParams> sim;
    ParamRef smooth, axis, trigger, loop, seed, stereo, fire;
};
struct OscShapeIds { ParamRef warp, warpAmount, unisonMode, unisonBlend, route, frameSpread, warpSpread, scale, scaleRoot; };
struct OperatorIds
{
    ParamRef tune, ratio, snap, fixedHz, keyLevel, feedbackType, warp2, warp2Amount, pdEnv, pdEnvAmount;
};
struct EnvelopeExtraIds { ParamRef delay, hold, keyRate, attackCurve, decayCurve, releaseCurve; };
struct ExtraEnvIds { ParamRef attack, decay, sustain, release, curve, velocity; };
struct FxSlotIds { ParamRef type, bypass, solo, mix, band; };
} // namespace Ids
} // namespace ProcessorParams
