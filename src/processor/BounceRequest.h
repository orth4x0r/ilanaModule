#pragma once

// The resampler's request (IlanaSynthAudioProcessor::BounceRequest; Bounce.cpp).

#include <vector>

// M8.6: resample to oscillator. The patch plays one note on a copy of
// the processor, off the audio thread, and the result lands on an
// oscillator: as its sample (Sample mode) or resynthesised into a patch
// wavetable (Wavetable mode).
struct BounceRequest
{
    int targetOsc = 0;
    bool toTable = false;
    bool withFx = true;         // false: the voice alone, every effect off
    bool muteOthers = true;     // the other oscillators switched off after
    int note = 60, velocity = 100;
    double holdSeconds = 2.0, tailSeconds = 2.0;
    // Roadmap step 41: a multisample. One render per note on the grid
    // (noteLow, noteLow + spacing, ... up to noteHigh) and per velocity
    // layer, each becoming a zone of one embedded multisample on the
    // target oscillator. All the renders share one gain, so the
    // loudness between notes and layers is what the patch played.
    bool multi = false;
    int noteLow = 36, noteHigh = 84, spacing = 3, velocityLayers = 1;

    // The root notes of the grid and the velocities of the layers.
    std::vector<int> multiNotes() const;
    std::vector<int> multiVelocities() const;
    int numCaptures() const { return (int) (multiNotes().size() * multiVelocities().size()); }
};
