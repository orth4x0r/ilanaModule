#pragma once

// The Modal Engine's parts (ModalEngine.h): the chain EXCITER -> STRING ->
// BODY -> ROOM, each link chosen from a list. A part is plain data the
// engine copies in (never code): a string as modes at ratios to the note, a
// body as modes at fixed Hz, an exciter as its type and a few values. The
// built-in lists live in ModalEngineParts.cpp, each one copied from a
// fitted engine's data or from physics (never a reference into a fitted
// engine, so those stay as they are). Later phases read the same structs
// from files and morph between two of them, mode by mode.
//
// The choices' order is the parameters' (oscN_me_exciter, _me_string,
// _me_body): append only.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct ModalMode
{
    float freq = 1.0f;  // a string's: ratio to the note; a body's: Hz
    float db = 0.0f;    // the mode's gain at the bridge (string) or out of the body
    float ring = 1.0f;  // T60 in seconds (a string's at DECAY 0.75, DAMP 0, SCALE x1; a body's at SIZE x1)
    float pan = 0.0f;   // -1 left .. 1 right (kept for later; the engine plays mono)
};

struct ModalPart
{
    enum class Kind { exciter, string, body };
    enum class Exciter { bow, pluck, hammer, mallet, breath };
    static constexpr int maxModes = 64;

    Kind kind = Kind::string;
    std::string name, from;      // its name, and where its numbers came from
    bool fixedPitch = false;     // "fixed": freq is Hz; "ratio": freq is a ratio to the note
    std::vector<ModalMode> modes; // at most maxModes, sorted by freq
    // An exciter's: its type and values (what each means: ModalEngineParts::ExciterValue).
    Exciter type = Exciter::bow;
    std::array<float, 4> values {};
    // A body's: the gain (dB) that brings its average response to unity
    // (ModalEngineParts::normaliseBody, worked out once when it is built).
    float levelDb = 0.0f;
    // K3: 0 for a built-in part; an edited copy (ModalParts.h) takes a new
    // number each time it changes, so the engine copies it in again even if
    // it comes back at an address it saw before.
    std::uint32_t revision = 0;
};

namespace ModalEngineParts
{
// An exciter part's values: its force (a factor), its contact time (ms: the
// hammer and mallet), a bounce (the mallet's second touch, 0..1) and its
// noise (the bow's rosin jitter, the breath's turbulence, 0..1).
enum ExciterValue { force = 0, contactMs = 1, bounce = 2, noise = 3 };

// The built-in lists, in the parameters' order (built on first use: call
// them once off the audio thread, as ModalEngine::prepare does).
const std::vector<ModalPart>& exciters();
const std::vector<ModalPart>& strings();
const std::vector<ModalPart>& bodies();

// An entry by its choice index (clamped to the list).
const ModalPart& exciter (int index);
const ModalPart& string (int index);
const ModalPart& body (int index);

// The body's levelDb: its response (the modes as ModalEngine plays them at
// 48 kHz, SIZE x1, plus the direct path) averaged in power over a log grid
// from 60 Hz to 8 kHz, brought to unity.
void normaliseBody (ModalPart& body);

// The direct path's gain under a body's modes: directDb under its loudest mode.
constexpr float directDb = -12.0f;
} // namespace ModalEngineParts
