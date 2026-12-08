// ilanaModule: the module catalog. Every kind of box, its ports and knobs,
// in one machine-readable list (catalogJson() writes it out), so the canvas,
// the patch file and later the MCP server all read the same description.
//
// Rules (ilanaSynth's): a kind's id, its port ids and its param ids are never
// renamed once a patch may hold them; new ones are appended.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ilm
{
class Module;
struct PartGen; // Split.h: a part's Faust code inside a split (compiled) block

enum class PortType
{
    Audio, // stereo audio (two channels)
    Notes, // a note stream: pitch, velocity, gate per voice
    Mod,   // one control signal at audio rate (ENV 0..1, LFO -1..1, ...)
    // Only between parts inside one compiled block (Split.h):
    Phase, // a wavetable phase: pitch for the mip level, phase 0..1, gain
    Table  // which wavetable (no signal: the block reads it as it builds)
};

// Phase and Table cables join parts in one compiled block only.
inline bool insideBlockOnly (PortType t) { return t == PortType::Phase || t == PortType::Table; }
// An output of type from can go into an input of type to (knobs take Audio and Mod).
inline bool cableFits (PortType from, PortType to)
{
    if (from == PortType::Notes || to == PortType::Notes || insideBlockOnly (from) || insideBlockOnly (to)) return from == to;
    return true;
}

struct PortDef
{
    std::string id, name;
    PortType type = PortType::Audio;
};

enum class ParamKind { Continuous, Choice, Toggle };

struct ParamDef
{
    std::string id, name;
    float min = 0.0f, max = 1.0f, def = 0.0f;
    ParamKind kind = ParamKind::Continuous;
    bool logScale = false;                // modulation moves it in octaves (cutoff, rate)
    float skew = 1.0f;                    // JUCE-style skew of the knob's travel (ilanaSynth's FX knobs)
    std::vector<std::string> choices;     // Choice: min 0, max choices-1
    std::string unit;

    float normalise (float value) const;   // 0..1, in the knob's own feel
    float denormalise (float norm) const;  // back, rounded for choices and toggles
};

// A titled group of knobs on the box's card (ilanaSynth's card sections).
struct SectionDef
{
    std::string title;
    std::vector<std::string> params; // param ids, in order
};

// Where a box may run. Fixed kinds can't be switched by the user.
enum class RunMode { PerNoteDefault, OnceDefault, PerNoteOnly, OnceOnly };

struct KindDef
{
    std::string id, name, category;
    std::string group;                    // a submenu inside the category (the FX library's SPACE, DRIVE, ...)
    std::vector<PortDef> inputs, outputs;
    std::vector<ParamDef> params;
    RunMode runMode = RunMode::PerNoteDefault;
    bool noteSource = false;              // a voice group of its own (Notes In, sequencers)
    bool takesKeys = false;               // a note source that hears the host's keys (Arpeggiator, Spray)
    int fxType = 0;                       // an effect box: its ilanaSynth FX type (the picture's)
    bool takesFile = false;               // plays a file (ModuleState::data): the card offers Load and takes drops
    std::vector<SectionDef> sections;     // the card's knob groups (Sections.cpp); a knob in none goes last
    std::function<std::unique_ptr<Module>()> create;
    // A part a split block can compile (Split.h): writes its outputs as Faust
    // signals. A part with no create runs compiled even on its own.
    std::function<void (PartGen&)> part;

    bool defaultPerNote() const { return runMode == RunMode::PerNoteDefault || runMode == RunMode::PerNoteOnly; }
    bool canSwitch() const { return runMode == RunMode::PerNoteDefault || runMode == RunMode::OnceDefault; }
    int inputIndex (const std::string& portId) const;
    int outputIndex (const std::string& portId) const;
    int paramIndex (const std::string& paramId) const;
};

const std::vector<KindDef>& catalog();
const KindDef* findKind (const std::string& id);
// Whether a knob matters with the box's other settings (Sections.cpp); hidden
// knobs keep their values and cables.
bool isParamShown (const KindDef& kind, const std::string& paramId, const std::function<float (const std::string&)>& value);
// The name a knob shows (the LFO's sim parameters are named per shape).
std::string paramLabel (const KindDef& kind, int param, const std::function<float (const std::string&)>& value);

// The whole catalog as JSON (kinds, ports, params, choices): for tools and Claude.
std::string catalogJson();
} // namespace ilm
