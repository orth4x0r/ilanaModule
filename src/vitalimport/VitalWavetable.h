// Derived from Vital by Matt Tytel, GPLv3.
// Port of Vital's WavetableCreator rendering (wavetable creator JSON -> frames) for preset import.
#pragma once

#include <juce_core/juce_core.h>
#include <vector>

namespace vitalimport
{
    constexpr int kVitalWaveformSize = 2048;   // samples per frame (vital::WaveFrame::kWaveformSize)
    constexpr int kVitalMaxFrames    = 257;    // vital::kNumOscillatorWaveFrames (frame positions 0..256)

    struct RenderedTable
    {
        juce::String name, author;
        int numFrames = 0;                 // last keyframe position + 1 (1..257); shepard-only tables always 257
        std::vector<float> samples;        // numFrames * 2048, already scaled by postProcess(max_span) if fullNormalize
        juce::StringArray notes;           // anything approximated / skipped

        // What Vital's Wavetable object additionally holds (see report):
        float frequencyRatio = 1.0f;       // window_size/2048 of the last Audio File Source rendered (1.0 otherwise)
        float sampleRate     = 44100.0f;   // sample rate of that audio file (44100 otherwise)
        bool  shepard        = false;      // every component of every group is a Shepard Tone Source
        bool  fullNormalize  = true;       // creator flag; if true samples were scaled by normalizeScale
        bool  removeAllDc    = true;       // creator flag (applied during render; see notes in the .cpp)
        float maxSpan        = 0.0f;       // max over frames of (max - min) before normalisation
        float normalizeScale = 1.0f;       // 2 / maxSpan when fullNormalize && maxSpan > 0, else 1
    };

    // Renders one Vital wavetable-creator state (an element of settings.wavetables[], or a bare LineGenerator
    // state) exactly as WavetableCreator::jsonToState() + render() would. No realtime constraints.
    RenderedTable renderWavetable (const juce::var& wavetableJson);
}
