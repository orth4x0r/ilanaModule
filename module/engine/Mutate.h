// ilanaModule identity feature 7, MUTATE: nearby versions of a patch.
// Knobs and modulation depths only (cables never move: rewiring at random
// sounds bad in every tool that tries it). Continuous knobs move by up to
// AMOUNT of their travel (in the knob's own feel); a knob or a whole box can
// be locked. Some boxes never mutate (Notes In, Out, Macros, MIDI Out,
// Capture, Throw, Scenes-free plumbing), nor do choices and toggles.
// DRIFT (Engine): the same knobs wander slowly while the patch plays.
#pragma once

#include "Patch.h"

#include <cstdint>

namespace ilm
{
struct KindDef;
struct ParamDef;

// Whether a knob may mutate or drift at all (its kind, its type).
bool mutable_ (const KindDef& kind, const ParamDef& param);
// Whether the patch's locks hold this knob ("<box>.<knob>" or "<box>.*").
bool mutateLocked (const Patch& patch, int boxId, const std::string& knob);
// A nearby version: every free knob and mod depth moved by up to amount (0..1).
Patch mutatePatch (const Patch& patch, float amount, std::uint32_t seed);
} // namespace ilm
