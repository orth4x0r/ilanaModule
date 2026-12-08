// ilanaModule: the files the Sampler and Granular boxes play (ModuleState::
// data: a path to a WAV / AIFF / FLAC / OGG / MP3, an SF2 or SFZ, or
// "factory:N" for ilanaSynth's factory sounds; empty = factory:0). Loaded
// once on the message thread, shared by every box, kept while the plugin runs.
#pragma once

#include <memory>
#include <string>

struct SampleData;

namespace ilm
{
std::shared_ptr<SampleData> loadBoxSample (const std::string& data, std::string* error = nullptr);
std::string boxSampleName (const std::string& data);
int numFactorySamples();
} // namespace ilm
