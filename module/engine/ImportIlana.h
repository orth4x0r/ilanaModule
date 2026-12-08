// ilanaModule step 1c: an ilanaSynth preset (.ilanapreset) as a patch of
// boxes. ilanaSynth's own migrations bring an old preset up to date first
// (processor/Migrations.cpp); then each part becomes the box that plays it:
//   Notes In -> each oscillator that is on (Wavetable, the Physical boxes,
//   Sampler, Granular, Audio In) -> Filter 1 (and Filter 2, in series or
//   parallel) -> VCA on the amp envelope -> the FX rack in order -> Out,
// with the filter envelope, LFOs, envelopes, velocity, key and macros wired
// as the mod matrix had them. What has no box yet, or maps only roughly, is
// listed in the result's notes (the import report).
#pragma once

#include "Patch.h"

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include <string>
#include <vector>

namespace ilm
{
struct IlanaImport
{
    bool ok = false;
    std::string error;
    Patch patch;
    std::vector<std::string> notes; // what was left out or approximated
};

IlanaImport importIlanaPreset (const juce::File& file);
IlanaImport importIlanaState (juce::ValueTree state, const std::string& name);
} // namespace ilm
