#pragma once

// K3b, "knobs on the measurements": the Modal Piano's and Modal Guitar's
// kit-style edits on top of the table replay (ModalPiano.h; the code is in
// ModalPianoEdits.h). This is their state, plain data. Every knob at its
// neutral setting (and no body chosen) skips all of it, so the replay plays
// the recording bit for bit as before.
//
//   BODY      a Modal Engine body part (built-in or the oscillator's edited
//             copy) in place of the table's board modes, or MORPHed toward
//             it with K2's pairing (ModalMorph.h): each table mode paired
//             with the nearest body mode in log pitch, a pair gliding log
//             Hz and dB, the rest fading out (the table's) or in (the
//             body's). The body's modes ring at their own T60 (x DECAY,
//             x SIZE), together as loud as the table's board modes were
//             0.05 s in (at least 24 dB under the partials then); and the partials take on the new body's colour
//             against the old one's (Lorentzian responses, Q 8, the
//             difference held to +-9 dB, the note's loudness kept).
//   STRETCH   adds inharmonicity B (up to 1e-3) to the measured partials
//             (above 0), or pulls them in as 1 / sqrt (1 + |B| n^2) (below).
//   TILT      the upper partials ring longer (above 0) or shorter: partial
//             n reads the measured curve at t / 2^(0.8 TILT min (log2 n, 5)).
//   ODD/EVEN  odd partials up and even ones down (or the other way), 6 dB
//             each at the ends.
//   ATTACK    the level of the grand's recorded hammer attack, or of the
//             guitar's modelled pluck noise; under 1 the partials start
//             that much sooner (0: at once, no thump).
// RING (DECAY) and HARDNESS (HAMMER) are the oscillator's own knobs.

#include <cstdint>

#include "ModalEngineParts.h"

struct ModalPianoKit
{
    // What the voice sets (setEdits): the knobs, and the body part (null: the table's own).
    struct Knobs
    {
        float stretch = 0.0f, tilt = 0.0f, oddEven = 0.0f, attack = 1.0f, morph = 1.0f;
        const ModalPart* body = nullptr;
    };

    static constexpr int maxTarget = ModalPart::maxModes;
    static constexpr int maxTable = 16;                  // ModalPiano::maxModes
    static constexpr int maxPairs = maxTable + maxTarget;
    static constexpr int maxPartials = 100;              // ModalPiano::maxPartials
    static constexpr float morphGlideSeconds = 0.015f;

    float stretch = 0.0f, tilt = 0.0f, oddEven = 0.0f, attack = 1.0f;
    float morphTarget = 1.0f, morphNow = 1.0f;
    float tiltFactor[maxPartials] {};

    // The body part as copied in (the voice's pointer is only compared: an edited part may go).
    const ModalPart* part = nullptr;
    std::uint32_t revision = 0;
    bool wanted = false, targetFixed = true;
    int targetCount = 0;
    float targetHz[maxTarget] {}, targetDb[maxTarget] {}, targetRing[maxTarget] {};

    // This note's (trigger): it plays the edited body; the pairing; each slot's log Hz either side,
    // the body's level at 0.05 s and its fall; the partials' colours either side and their weights.
    bool bodyOn = false;
    int pairs = 0;
    int slotA[maxPairs] {}, slotB[maxPairs] {};
    double lnHzA[maxPairs] {}, lnHzB[maxPairs] {};
    float hzA[maxPairs] {}, hzB[maxPairs] {}; // (the ends exactly: MORPH 0 is the replay to the bit)
    float bodyFrom = 0.05f; // (s: the body's modes fall from here, the attack's hand-over or 0.05 s)
    float startDbB[maxPairs] {}, ringB[maxPairs] {}, shareA[maxPairs] {}, shareB[maxPairs] {};
    int countA = 0, countB = 0;
    double lnTarget[maxTarget] {};
    float colourA[maxPartials] {}, colourB[maxPartials] {}, colourNow[maxPartials] {}, weight[maxPartials] {};
    int tiltSegment[maxPartials] {};

    // Whether the partials' levels carry a kit term (updatePitch).
    bool shapes() const noexcept { return bodyOn || oddEven != 0.0f || stretch != 0.0f; }
};
