// ilanaModule: snapped boxes (ilana 2026-12-23, "Snap together"). Boxes that
// touch are connected, so most cables need not be drawn: sound runs sideways
// (FILTER | AMP) and down a stack of effects; a modulator sits under the box
// it moves. ModuleState::snapTo stores who a box is snapped to; the cables
// stay the truth: a snap without a cable behind it isn't one. No sizes and
// no drawing here except place(), which takes the cards' sizes.
#pragma once

#include "Catalog.h"
#include "Patch.h"

#include <functional>
#include <map>
#include <vector>

namespace ilm::Snap
{
struct Link
{
    int parent = 0;     // the box this one touches
    bool below = false; // under it, else at its right
    bool mod = false;   // a modulator under what it moves (else sound or notes)
    int owner = 0;      // mod: the box at the top of the stack, the one it sits under
};
using Links = std::map<int, Link>;

struct Size { float w = 0, h = 0; };
struct Point { float x = 0, y = 0; };

constexpr float seam = 2.0f; // between two snapped cards

// Envelopes, LFOs, ...: boxes that live under what they move (the Macros box,
// which moves many things, stays on its own).
bool isModulator (const KindDef& kind);

// The snaps that hold: both boxes there and in the same group, a cable behind
// each, one box per side, no circles.
Links links (const Patch& patch);
// The cable a snap stands for (a seam or a label shows it, no line).
bool shownBySnap (const Links& links, const Cable& c);
// Every box snapped under or beside this one, itself first.
std::vector<int> withFollowers (const Links& links, int id);
int headOf (const Links& links, int id);
int childOf (const Links& links, int id, bool below); // 0 = none

// Is this patch still to be arranged (no box has ever been placed by hand here)?
bool undecided (const Patch& patch);
// Snaps every box that has one obvious place. Heights: a stack of effects
// starts a new one before it gets taller than a window.
void autoSnap (Patch& patch, const std::function<float (int)>& heightOf);

// Where each box of a snapped family sits, from its first box (0, 0).
std::map<int, Point> place (const Links& links, int head, const std::map<int, Size>& sizes);
// Lays the whole patch out left to right along its cables: the families of
// snapped boxes in columns, loose modulators in a row under them. Writes x, y
// (a card's corner minus inset, the room a box keeps for its ports).
void arrange (Patch& patch, const Links& links, const std::map<int, Size>& sizes, float inset);
} // namespace ilm::Snap
