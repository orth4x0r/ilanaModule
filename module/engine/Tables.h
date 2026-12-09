// ilanaModule: the wavetables a Wavetable box can play: ilanaSynth's factory
// tables (TableFactory), then its built-in packs (BuiltInTables), each built
// once, on the message thread, the first time a patch asks for it; and a
// box's own table (its data: "doc:<WavetableDoc XML, base64>" or a file).
// The audio thread only reads.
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
// How many of count() are factory tables (the rest are the built-in packs).
int numFactory();
// ilanaSynth's table choice (factory, 256 patch slots, built-ins) as an index
// here, or -1 for a patch slot (that table travels in the box's data).
int fromIlanaChoice (int choice);
// A box's own table from its data, built and kept for the process's life
// (message thread); nullptr if the data holds none.
const Wavetable* fromData (const std::string& data);
// Spectral warps (SpectralWarp, FRAME BLEND Spectral) of a table, built on a
// worker thread. Audio thread: the copy if it is ready, else nullptr (and it
// is asked for). step is 0..63 (amount * 63).
const Wavetable* spectral (const Wavetable* base, int mode, int step, bool blend);
// Tests and offline renders: build spectral copies on the asking thread.
// Per thread (the audio thread of the instance that renders offline).
void setSpectralSynchronous (bool synchronous);
bool spectralSynchronous();
// Message thread (prepare / table edits): start the worker thread now, so the
// audio thread never creates it.
void startWorkers();
} // namespace ilm::Tables
