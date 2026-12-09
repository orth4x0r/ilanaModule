// ilanaModule step 2: split blocks.
//
// A split block is a group of parts (KindDef::part) that runs as ONE compiled
// program: the engine sees a single box whose ports are the cables crossing
// the group's edge, whose knobs are every part's knobs, and whose sound comes
// from the Faust program the parts write together (Jit.h). Inside, cables are
// plain signals: a loop between parts is one sample late (the plan's z^-1),
// not one 64-sample step as between boxes. A part on its own on the canvas
// that has no native box runs as a block of one.
//
// How the parts write Faust: each part gets its inputs and knobs as Faust
// expressions and returns its outputs as expressions (PartGen). Knobs are
// controls set once per step (no recompile when a knob turns); a knob a
// cable from outside the block moves is an input signal instead (sample
// accurate). A cable between parts onto a knob adds in the knob's own feel
// (normalised), as the engine does between boxes. Cable depths are controls.
#pragma once

#include "../Catalog.h"
#include "../Patch.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ilm
{
struct PartGen
{
    // Per input port: its channels (audio 2, mod 1), "0.0" when nothing is in.
    std::vector<std::vector<std::string>> in;
    std::vector<bool> connected;
    // Per knob: its value in its own units.
    std::vector<std::string> knob;
    // The note: frequency (Hz, with bend and glide), gate 0/1, velocity 0..1;
    // start is 1 on a note's first sample; key its MIDI note. The clock: beat (per sample) and bpm.
    std::string freq = "nfreq", gate = "ngate", velocity = "nvel", start = "nstart", beat = "nbeat", bpm = "nbpm", key = "nkey";
    // A unique prefix for the part's own definitions.
    std::string name;
    // Extra definitions (Faust, "x = ...;"), for state and helpers.
    std::vector<std::string> defs;
    // To fill: per output port, its channels.
    std::vector<std::vector<std::string>> out;
    // The block starts from silence at each new note of its voice (the FM
    // box's key sync). Only PER NOTE blocks do this.
    bool keySync = false;

    // The box's data (the CODE box's source), and an error a part reports
    // (the block still builds; the part stays silent and the error shows).
    std::string data, error;

    // Keeps the voice sounding while above 0 (an envelope's release): the
    // block holds its voice like an Envelope box. Empty = doesn't hold.
    std::string active;

    // Per knob: the block's param index (for knobs the C++ side reads, such
    // as a wavetable choice).
    std::vector<int> knobParam;

    // Wavetables: a Table cable carries a slot number (in[] holds it as text,
    // "-1" when nothing is in); the block resolves slots to tables as it runs
    // and a part reads one with soundfile("s<slot>", 1), a part per mip level
    // (Wavetable::numLevels), each frame Wavetable::frameSize + 3 long.
    struct TableSlot
    {
        int source = -1;   // a slot this one warps (spectral), or -1
        int table = -1;    // a source slot's table choice (param), -1 = the first table
        int spectral = -1, amount = -1, blend = -1; // a spectral slot's params
    };
    std::vector<TableSlot>* tables = nullptr;
    std::vector<int> tableOut; // per output: its slot (Table outputs), else -1
    int addTable (const TableSlot& t)
    {
        tables->push_back (t);
        return (int) tables->size() - 1;
    }

    // Helpers.
    std::string def (const std::string& local, const std::string& expr) // adds name_local = expr; returns the name
    {
        const auto n = name + "_" + local;
        defs.push_back (n + " = " + expr + ";");
        return n;
    }
};

// Faust prelude every program starts with (SR, PI, wrap, the note controls).
const std::string& faustPrelude();

struct SplitKindCache; // keeps synthetic kinds alive between patches

// What expanding a patch's split blocks gives the engine.
struct SplitExpansion
{
    Patch patch;                                      // split members replaced by one box per block
    std::map<std::string, std::shared_ptr<const KindDef>> kinds; // the blocks' kinds, by id
    // A member box's knob: the block box and its param id ("<memberId>.<knob>").
    std::map<int, int> blockOfMember;                 // member id -> block box id
    std::map<int, int> groupOfBlock;                  // block box id -> group id (negative: a lone part)
    std::map<std::string, std::string> originalCableKey; // a rewired cable's key -> its key in the unexpanded patch (scenes' depths)
    std::map<int, std::string> codeOfBlock;           // block box id -> the Faust program (for tests)
};

// Expands every split group and every lone compiled-only part. Returns false
// (and why) when a split group can't be a block (a member that isn't a part,
// notes from two sources). The cache keeps a block's kind (and so its running
// copies' state) while its structure doesn't change.
bool expandSplits (const Patch& in, SplitExpansion& out, SplitKindCache& cache, std::string& error);

SplitKindCache* makeSplitKindCache();
void freeSplitKindCache (SplitKindCache*);

// The block box id for a split group or lone part (stable).
int blockIdForGroup (int groupId);

// The engine's status of a block, for the group's title: "INTERP", "NATIVE",
// or an error. Any thread.
std::string blockStatus (const KindDef& blockKind);

// Opens a big block as parts (the advanced right-click "Split"): the FM box
// becomes six Operators and a VCA in a split group, wired as its algorithm;
// Wavetable, Envelope, LFO, MSEG, WEST and Sequencer their parts (roadmap
// steps 2 and 3; compiler/ModParts.cpp).
// Returns the new group's id, 0 if this box can't split.
int splitBox (Patch& patch, int boxId);
// Whether a kind splits (with the box: whether this box does; an LFO splits
// only on a periodic, Draw or Curve shape).
bool canSplit (const std::string& kindId, const ModuleState* box = nullptr);

// The CODE box's starting program (when its data is empty).
const std::string& defaultCode();

// The part kinds (Operator, VCA, ...), and Faust code for the toolbox's
// parts (they also have native boxes for use on their own).
void addPartKinds (std::vector<KindDef>& catalog);
void addToolboxParts (std::vector<KindDef>& catalog);
} // namespace ilm
