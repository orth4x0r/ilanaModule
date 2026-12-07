#pragma once

#include "../vitalimport/VitalImport.h"
#include "SerumFile.h"

// Serum 2 preset (.SerumPreset) import (1.1 roadmap, the stretch item after
// the Vital import). The file is read by SerumFile.h; convert() turns its
// modules into what an ilanaSynth patch needs, in the Vital import's
// Conversion (the processor applies both the same way: IlanaSynthAudioProcessor::
// loadSerumPreset, src/processor/VitalImport.cpp). Everything with no match or
// only a near one is listed in notes.
//
// Serum saves only the settings that differ from its defaults. The defaults
// and the meaning of every stored value come from Serum 2 itself: ilanaRefHost
// --probe moved each of its host parameters and read back what it saved
// (tools/serum_probe_table.py turns that into SerumParams.h). Wavetables are
// stored as paths into Serum's Tables folder, read from the user's Serum 2
// install (Documents/Xfer/Serum 2 Presets, or ILANA_SERUM_DIR).
namespace serumimport
{
using Conversion = vitalimport::Conversion;

bool convert (const SerumFile& file, Conversion& out);
bool convertFile (const juce::File& file, Conversion& out);

// Serum 2's preset folder (holds Tables/, Samples/, Presets/), or {} when
// it isn't installed.
juce::File serumFolder();
} // namespace serumimport
