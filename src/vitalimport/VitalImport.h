#pragma once

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "../dsp/LfoCurve.h"

// Vital (.vital) preset import (1.1 roadmap, item V). A .vital file is JSON:
// every knob's raw value under "settings", the modulation list, the LFO
// shapes, the wavetables as Vital's wavetable-creator recipes and the sample.
// convert() reads it and returns what an ilanaSynth patch needs; the
// processor applies it on top of Init (IlanaSynthAudioProcessor::
// loadVitalPreset, src/processor/VitalImport.cpp). Everything that has no
// match or only a near one is listed in notes, so nothing changes silently.
//
// The meaning of every Vital value comes from Vital's own source (Matt
// Tytel, GPLv3; personal-use build): src/common/synth_parameters.cpp for the
// ranges and scales, src/synthesis/* for what the engine does with them. The
// files read are listed in the Vital provenance list (docs/HANDOFF-HISTORY.md).
namespace vitalimport
{
struct Conversion
{
    juce::String name, author, comment, category;
    // Plain parameter values (the units each parameter stores), applied in
    // order after Init.
    std::vector<std::pair<juce::String, float>> values;

    // Wavetables: rendered frames (2048 samples each) for an ilanaSynth
    // oscillator (0-based; 2 is OSC 3), installed in a user table slot.
    struct Table
    {
        int osc = 0;
        juce::String name;
        std::vector<std::vector<float>> frames;
    };
    std::vector<Table> tables;

    // The sample oscillator's audio, played by an ilanaSynth oscillator in
    // Sample mode (-1: none).
    int sampleOsc = -1;
    juce::String sampleName;
    double sampleRate = 44100.0;
    std::shared_ptr<juce::AudioBuffer<float>> sample;

    std::map<int, LfoCurve> lfoCurves;   // LFO index (0-based) -> Curve shape
    std::map<int, LfoCurve> remaps;      // mod slot (0-based) -> remap curve
    std::vector<juce::String> macroNames; // up to 4

    juce::StringArray notes; // what was approximated or left out

    // In, set before converting: a parameter's value to its knob travel, 0..1
    // (the processor's own ranges). A route into a plain parameter (most
    // effect knobs) is a share of that travel; without this it is left out.
    std::function<float (const juce::String& id, float value)> toNormalised;
};

// Parses and converts. Returns false (with a note) when the file is not a
// Vital preset.
bool convert (const juce::var& root, Conversion& out);
bool convertFile (const juce::File& file, Conversion& out);
} // namespace vitalimport
