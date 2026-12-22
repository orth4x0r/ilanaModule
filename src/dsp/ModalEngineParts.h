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

// K6: a string's register anchor. A string part may carry a few (fitted
// ones: the piano's B and loss change along the keyboard); between them the
// engine interpolates in log Hz by the note's pitch, held past the ends.
// None: the part plays as before, bit for bit.
struct ModalRegister
{
    float hz = 261.63f;     // the anchor's note pitch
    float b = 0.0f;         // its stiffness B (on top of STIFF's): f_n = r_n f0 sqrt ((1 + B r_n^2) / (1 + B))
    float ringScale = 1.0f; // its ring times' factor
    float damp = 1.0f;      // its factor on DAMP's loss (the upper modes' extra loss, a string's material)
    float tilt = 0.0f;      // dB per octave of mode number over the first mode (a bright or dark register)
    float db = 0.0f;        // its level (the instrument's loudness along the keyboard)
};

struct ModalPart
{
    enum class Kind { exciter, string, body };
    enum class Exciter { bow, pluck, hammer, mallet, breath };
    static constexpr int maxModes = 64;
    static constexpr int maxRegisters = 16;
    static constexpr int exciterValues = 6;

    Kind kind = Kind::string;
    std::string name, from;      // its name, and where its numbers came from
    bool fixedPitch = false;     // "fixed": freq is Hz; "ratio": freq is a ratio to the note
    std::vector<ModalMode> modes; // at most maxModes, sorted by freq
    std::vector<ModalRegister> registers; // a string's (K6), at most maxRegisters, sorted by hz; empty: none
    // An exciter's: its type and values (what each means: ModalEngineParts::ExciterValue).
    Exciter type = Exciter::bow;
    std::array<float, exciterValues> values {};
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
// hammer and mallet), a bounce (the mallet's second touch, 0..1), its
// noise (the bow's rosin jitter, the breath's turbulence, 0..1) and (K6)
// its dynamics: a strike's or pluck's level goes as velocity ^ dynamics on
// top of its own law (0: as before; the fitted ones from the tables' velocity
// layers, 0..3; no knob, a part file's "dynamics").
// A pluck reads three of them its own way (2026-12-09, the kit guitar's
// attack): noise is the pluck's burst, a short noise the finger and nail make
// as they leave the string, fed into the bridge so the body knocks with it
// (0: none, as before); contactMs its decay time (ms); bounce its colour (0
// dark .. 1 bright). brightness (index 5, any exciter, 0 as before) is how
// much brighter a pluck gets with velocity, in octaves of its corner from
// velocity 0.5 to 1 (a part file's "brightness").
enum ExciterValue { force = 0, contactMs = 1, bounce = 2, noise = 3, dynamics = 4, brightness = 5 };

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

// The Modal Piano's and Modal Guitar's kit BODY choice (oscN_mp_body, K3b): 0 the recording's own board;
// 1..12 the first twelve built-in bodies; 13 and 14 the oscillator's Modal Engine body A and B as they
// play; from 15 (K6, appended) the built-in bodies after the first twelve, in order.
struct KitBody
{
    enum Kind { recorded, builtIn, engineA, engineB };
    Kind kind = recorded;
    int body = 0;   // builtIn: the built-in body's index
};
constexpr int kitFirstBodies = 12;
constexpr KitBody kitBody (int choice)
{
    return choice <= 0                    ? KitBody { KitBody::recorded, 0 }
           : choice <= kitFirstBodies     ? KitBody { KitBody::builtIn, choice - 1 }
           : choice == kitFirstBodies + 1 ? KitBody { KitBody::engineA, 0 }
           : choice == kitFirstBodies + 2 ? KitBody { KitBody::engineB, 0 }
                                          : KitBody { KitBody::builtIn, choice - 3 };
}
} // namespace ModalEngineParts
