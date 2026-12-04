#pragma once

// K4: a Modal Engine body from a sound. Drop a WAV (a knock on a box, a
// struck glass, a bell, a hit plate) and the synth finds the modes that ring
// in it: each one's pitch, level and ring time. Only those numbers are kept,
// never the audio: the result is an ordinary body part (fixed Hz, loudest
// mode at 0 dB, at most ModalPart::maxModes modes, sorted by pitch) that the
// EDIT row opens as a new copy, ready to edit, save and MORPH.
//
// How the modes are found:
//  1. The sound is mixed to mono and read from its strike (where it first
//     comes within 12 dB of its loudest sample) for at most `maxSeconds`.
//  2. Candidates: one spectrum from the strike (0.35 s under a window that
//     rises in 2 ms and falls as half a Hann, so a mode that dies in a few ms
//     still shows), zero-padded 2x. A local peak counts when it stands
//     `prominenceDb` over the lowest point before a higher one on its deeper
//     side and no more than `rangeDb` under the loudest.
//  3. Each candidate, loudest first: the sound mixed down by its pitch and
//     low-passed (four poles, 0.4 of the gap to its nearest neighbour, 3 to
//     120 Hz) gives its envelope. A mode's envelope peaks at the strike,
//     falls along a line (r^2 >= 0.6, at least 10 dB) and ends at least
//     15 dB down; noise does none of that and is dropped. The line's slope
//     is the ring time (T60), its start the level (the filter's own gain
//     taken out); the envelope's phase turn moves the pitch off the
//     spectrum's peak (which leans toward a louder neighbour), and the
//     envelope is read once more there. A mode quicker than the filter can
//     follow takes its level from the spectrum.
//  4. At most ModalPart::maxModes, none within `minCents` of a louder one;
//     the loudest at 0 dB; sorted by pitch.

#include <juce_audio_formats/juce_audio_formats.h>

#include <optional>
#include <vector>

#include "../dsp/ModalEngineParts.h"

namespace ModalFromSound
{
struct Settings
{
    double maxSeconds = 8.0;
    double lowHz = 40.0, highHz = 12000.0;
    float prominenceDb = 3.0f;
    float rangeDb = 60.0f;
    float minCents = 25.0f;
    int maxModes = ModalPart::maxModes;
};

// The body ringing in `mono` (sample rate `rate`), named `name`; nothing and a reason when it holds none.
std::optional<ModalPart> analyse (const float* mono, int numSamples, double rate, const std::string& name, juce::String& error,
                                  const Settings& settings = {});

// The same from an audio file (any format JUCE reads: WAV, AIFF, FLAC, OGG, MP3 where built in).
std::optional<ModalPart> fromFile (const juce::File& file, juce::String& error, const Settings& settings = {});

// The file kinds it takes (for the drop targets).
bool isSoundFile (const juce::File& file);
} // namespace ModalFromSound
