#pragma once

// K3: the Modal Engine's edited parts (the card's EDIT row). Editing a part
// makes the oscillator its own copy of it: the modes as drawn (`edited`),
// the six handle knobs over them (STRETCH, TILT, SPREAD, RING, PAN or
// ODD/EVEN, MODES) and what plays (`played`, worked out from the two). An
// oscillator's copies travel with the patch (embedded: a patch sounds the
// same when the part's file is gone) and are one piece of the patch's data
// for undo (IlanaSynthAudioProcessor::PatchData).
//
// Nothing here is ever changed once made: an edit builds a new OscState and
// the processor hands it to the audio thread by one atomic pointer, keeping
// the old one alive in the RetireQueue until the audio thread has moved on.
//
// The part files: JSON in Documents/ilanaSynth Modal/{Bodies, Strings,
// Exciters}:
//   {"kind": "ilanaSynth body" | "ilanaSynth string" | "ilanaSynth exciter",
//    "version": 1, "name", "from", "pitch": "fixed" | "ratio",
//    "modes": [{"hz" or "ratio", "db", "ring", "pan"}]}
// an exciter's: "type" (Bow, Pluck, Hammer, Mallet, Breath) and its values
// ("force", "contactMs", "bounce", "noise") in place of the modes. A file is
// checked as it is read: at most 64 modes, every number held to a sane
// range, a file that is not a part of the kind asked for is refused with a
// message.

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include <array>
#include <memory>
#include <optional>

#include "../dsp/ModalEngineParts.h"

namespace ModalParts
{
// The copies an oscillator can hold. The EDIT row's tabs edit the first four;
// exciter B (MORPH TO) takes a part file from its menu.
enum Slot { exciterA = 0, string = 1, bodyA = 2, bodyB = 3, exciterB = 4, numSlots = 5 };

ModalPart::Kind kindOf (int slot);

// The handle knobs: each acts on every mode at once, kept apart from the
// drawn modes so it can be turned back. Neutral as made.
struct Handles
{
    float stretch = 0.0f;  // -1..1: the modes' log spacing from the lowest, x0.5..x1.5
    float tilt = 0.0f;     // dB per octave over the lowest mode, -6..6
    float spread = 0.0f;   // 0..1: each mode off its place by its own fixed amount, up to 40 cents
    float ring = 1.0f;     // every ring time, x0.25..x4
    float pan = 0.0f;      // -1..1: every other mode toward the left, the rest toward the right (data: the engine plays mono)
    float oddEven = 0.0f;  // -1..1: a string's odd modes up and its even ones down, 6 dB each at the ends
    int modes = ModalPart::maxModes; // the lowest n modes play

    bool operator== (const Handles& other) const;
    bool operator!= (const Handles& other) const { return ! operator== (other); }
};

// One edited part.
struct Part
{
    ModalPart edited;   // as drawn: modes sorted by pitch (an exciter: its type and values)
    Handles handles;
    ModalPart played;   // render (edited, handles), with its own revision
    bool isCopy = true; // made from a built-in part or COPY FROM (reads "(copy)"); a part file's, until it is edited

    juce::String displayName() const { return juce::String (edited.name) + (isCopy ? " (copy)" : ""); }
};

// An oscillator's ADVANCED switch and its copies (null: the menu's part).
struct OscState
{
    bool advanced = false;
    std::array<std::shared_ptr<const Part>, numSlots> parts;

    bool isDefault() const;
};

// What plays: the lowest `modes` modes, each moved by the handles; a body's
// level worked out again (ModalEngineParts::normaliseBody). A new revision.
ModalPart render (const ModalPart& edited, const Handles& handles);
std::shared_ptr<const Part> makePart (ModalPart edited, const Handles& handles, bool isCopy);

// One drawn mode as it plays, and back (the editor drags what it shows).
ModalMode renderMode (const ModalPart& edited, const Handles& handles, int index);
ModalMode unrenderMode (const ModalPart& edited, const Handles& handles, int index, ModalMode shown);

// The part a slot plays now: its copy's, else the menu's built-in part.
const ModalPart& builtIn (int slot, int choice);

// ---- Files ------------------------------------------------------------------

juce::String kindWord (ModalPart::Kind kind);   // "body", "string", "exciter"
juce::String exciterName (ModalPart::Exciter type);
// (rounded: a file's numbers to 0.01 Hz, 1e-5 of a ratio, 0.01 dB, 1 ms; the patch keeps them exact.)
juce::String toJson (const ModalPart& part, bool rounded = true);
// A part from a file's text, checked and held to range; nothing and a reason when it is not one.
std::optional<ModalPart> fromJson (const juce::String& text, ModalPart::Kind expected, juce::String& error);

// Documents/ilanaSynth Modal/<Bodies | Strings | Exciters> (tests and ilanaSnapshot point folderOverride elsewhere).
inline juce::File& folderOverride() { static juce::File folder; return folder; }
juce::File folder (ModalPart::Kind kind);
// The part files there, by name (the menus' USER group).
juce::Array<juce::File> userFiles (ModalPart::Kind kind);
bool save (const ModalPart& part, const juce::File& file, juce::String& error);
std::optional<ModalPart> load (const juce::File& file, ModalPart::Kind expected, juce::String& error);

// ---- The patch's state ------------------------------------------------------

// The "ModalEngine" child of the patch state: one "Osc" per oscillator that is not at its defaults.
inline const juce::Identifier stateTag { "ModalEngine" };
juce::ValueTree toValueTree (const std::array<std::shared_ptr<const OscState>, 6>& states);
std::array<std::shared_ptr<const OscState>, 6> fromValueTree (const juce::ValueTree& tree);
bool sameState (const std::shared_ptr<const OscState>& a, const std::shared_ptr<const OscState>& b);
} // namespace ModalParts
