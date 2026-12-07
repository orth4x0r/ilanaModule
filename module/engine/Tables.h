// ilanaModule: the wavetables a Wavetable box can play. For now ilanaSynth's
// factory tables (TableFactory), each built once, on the message thread, the
// first time a patch asks for it. The audio thread only reads.
#pragma once

#include <string>
#include <vector>

class Wavetable;

namespace ilm::Tables
{
int count();
std::vector<std::string> names();
// Builds the table if it isn't yet (message thread; slow the first time).
void warm (int index);
// The built table, or nullptr if warm() hasn't run for it (lock free).
const Wavetable* get (int index);
} // namespace ilm::Tables
