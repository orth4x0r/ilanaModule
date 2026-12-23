// ilanaModule identity feature 2, CAPTURE: eight slots a Capture box records
// any cable into. A Sampler or Granular box with data "capture:N" plays slot
// N's latest take; a Wavetable box with that data plays it cut into frames
// (built on a worker after each take). Capture again from those: resampling
// inside the patch.
//
// Each slot keeps four takes' worth of memory, allocated off the audio
// thread (prepareSlot); a take is written into one that is neither the
// current nor the previous take nor another recorder's (every copy of the
// plugin shares the slots), then published with one atomic store, so a box
// reading the current take is never written under. Tables built from
// takes are kept (the last 16 per slot) and never freed while in use.
#pragma once

#include <cstdint>
#include <string>

struct SampleData;
class Wavetable;

namespace ilm::Capture
{
constexpr int numSlots = 8;
constexpr double maxSeconds = 16.0;

// Message thread (a box's prepare): make sure slot can hold maxSeconds at rate.
void prepareSlot (int slot, double rate);

// Audio thread, the recorder: a take's buffer to write (2 channels, at least
// maxSeconds long), nullptr if the slot isn't prepared or two recorders are
// in it already. publish() ends it; cancel() gives it back unpublished (any
// thread).
SampleData* beginTake (int slot);
void cancel (SampleData* take);
void publish (int slot, SampleData* take, int length, double rate);
// How many samples beginTake's buffer holds.
int capacity (int slot);

// Any thread: the latest take (nullptr: none yet) and a counter that moves
// on each new take.
const SampleData* current (int slot);
std::uint32_t version (int slot);
// The latest take as a wavetable (frames of 2048 cut in order, up to 256), or
// nullptr until the worker has built one.
const Wavetable* table (int slot);

// "capture:N" (1-based in the text) -> slot 0..7, else -1.
int slotFromData (const std::string& data);
std::string dataForSlot (int slot);

// Tests: build the wavetable for the latest take now, on this thread.
void buildTableNow (int slot);
} // namespace ilm::Capture
