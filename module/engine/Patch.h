// ilanaModule: a patch is plain data. Boxes with ids that never change,
// cables between their ports, and each box's knob values. Saved as JSON,
// versioned from day one.
#pragma once

#include <map>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ilm
{
// How a per-note signal is reduced when it lands somewhere that runs once
// (or in another voice group). ilana: "the menu is important".
enum class Reduce { Newest = 0, Loudest, Average };

struct ModuleState
{
    int id = 0;               // stable: never reused inside a patch
    std::string kind;         // a catalog id
    bool perNote = true;      // PER NOTE or ONCE
    std::map<std::string, float> params; // knob values (missing = the default)
    float x = 0, y = 0;       // canvas position
    std::string label;        // the user's name for the box, empty = the kind's
    std::string data;         // a file the box plays (a sample, SF2, SFZ) or "factory:N"; empty = its default
    // Snapped boxes touch and need no cable drawn between them (Snap.h). The box
    // this one is snapped to: 0 = none, undecided = never arranged (an old or
    // imported patch: the canvas arranges it when it opens). Looks only: the
    // engine reads the cables.
    static constexpr int undecided = -1;
    int snapTo = undecided;
    bool snapBelow = false;   // under that box; else at its right
};

// CABLE TOOLS (identity feature 8): shaping right on the wire, without a
// box. In order: polarity, curve, quantize, slew, delay; then the cable's
// depth (its gain). All at their defaults the cable is a plain wire.
struct CableTools
{
    enum Polarity { normal, invert, unipolar, bipolar, rectify };
    static constexpr float maxDelayMs = 500.0f, maxSlewMs = 2000.0f;
    int polarity = normal;
    float curve = 0.0f;       // -1..1: power 4^curve on |x| (0 = straight)
    int quantize = 0;         // 0 off, 1 semitones (1/60, Notes In's KEY), 2.. = quantizeSteps()
    float slewMs = 0.0f;      // 0..2000: a 1-pole glide (on audio: a low-pass)
    float delayMs = 0.0f;     // 0..500
    static const std::vector<std::string>& polarityNames();
    static const std::vector<std::string>& quantizeNames();
    // The step quantize rounds to (0 = off).
    float quantizeStep() const;
    bool active() const { return polarity != normal || curve != 0.0f || quantize != 0 || slewMs > 0.0f || delayMs > 0.0f; }
    bool operator== (const CableTools& o) const
    {
        return polarity == o.polarity && curve == o.curve && quantize == o.quantize && slewMs == o.slewMs && delayMs == o.delayMs;
    }
    bool operator!= (const CableTools& o) const { return ! (*this == o); }
    // A short label for the badge on the wire ("INV CRV ~40ms").
    std::string badge() const;
};

struct Cable
{
    int fromId = 0;
    std::string fromPort;     // an output port id
    int toId = 0;
    std::string toPort;       // an input port id, or "param:<id>" for a knob
    float depth = 1.0f;       // audio: gain; to a knob: -1..1 of its range
    Reduce reduce = Reduce::Newest;
    // Reroute dots the cable passes through, in order (canvas only; after
    // Blueprint's reroute nodes).
    std::vector<std::array<float, 2>> via;
    CableTools tools;

    bool toParam() const { return toPort.rfind ("param:", 0) == 0; }
    std::string paramId() const { return toParam() ? toPort.substr (6) : std::string(); }
    // "from:port>to:port": a cable's name in a scene.
    std::string key() const { return std::to_string (fromId) + ":" + fromPort + ">" + std::to_string (toId) + ":" + toPort; }
    bool sameEnds (const Cable& o) const
    {
        return fromId == o.fromId && fromPort == o.fromPort && toId == o.toId && toPort == o.toPort;
    }
};

// A foldable group of boxes on the canvas (display only: the engine never
// reads it). Folded, the canvas shows one card in place of its boxes.
struct BoxGroup
{
    int id = 0;
    std::string name;
    std::vector<int> members;
    bool folded = false;
    float x = 0, y = 0;       // where the folded card sits
    uint32_t colour = 0;      // comment-box tint (ARGB); 0 = the default grey
    // A split block (roadmap step 2): its parts run as one compiled program,
    // a cable between them one sample late at most. Every member must be a
    // part (KindDef::part).
    bool split = false;
};

// SCENES (identity feature 1): a scene is the patch's knobs and cable depths
// at one moment. With two or more scenes and a SOURCE, the engine plays the
// knobs and depths that differ between scenes from the scenes: a macro
// morphs through them in order, or the timeline plays them in bars (a step
// can glide into the next step's scene: a build). Knobs every scene agrees
// on stay free.
struct Scene
{
    std::string name;
    std::map<int, std::map<std::string, float>> params; // box id -> knob -> value
    std::map<std::string, float> depths;                 // cableKey() -> depth
};
struct SceneStep
{
    int scene = 0;
    float bars = 4.0f;
    bool glide = false; // morph into the next step's scene over this step
};
struct SceneControl
{
    enum Source { off = 0, byMacro = 1, byTimeline = 2 };
    int source = off;
    int macro = 0;          // 0..15
    bool loop = true;       // the timeline starts again after its last step
    std::vector<SceneStep> steps;
};

// MUTATE (identity feature 7): how far a mutation moves knobs, the locked
// knobs ("<box id>.<knob>", "<box id>.*" = the whole box) and DRIFT: the free
// knobs wander slowly while the patch plays (Engine).
struct MutateSettings
{
    float amount = 0.15f;      // 0..1 of a knob's travel
    bool drift = false;
    float driftAmount = 0.1f;  // 0..1 of a knob's travel
    float driftRate = 0.05f;   // Hz, how fast the wander turns
    std::vector<std::string> locks;
};

// A host automation slot (the plugin's "Knob N" parameters): the box knob it
// moves. Assigned when the user first moves a knob, kept with the patch.
struct HostSlot
{
    int slot = 0;             // 0-based
    int box = 0;
    std::string knob;
};

struct Patch
{
    static constexpr int formatVersion = 2; // 2: Wavetable DETUNE in cents (was 0..1 = 0..50 ct)
    static constexpr int numMacros = 16;
    // Host parameters "Knob 1".."Knob N" (with the macros and the VST3
    // wrapper's Bypass: 64 in all, the most Live lists without Configure).
    static constexpr int numHostSlots = 47;
    std::string name;
    std::vector<ModuleState> modules;
    std::vector<Cable> cables;
    std::vector<BoxGroup> groups;
    std::array<float, numMacros> macros {}; // the plugin's macro knobs, 0..1
    std::vector<Scene> scenes;
    SceneControl sceneControl;
    MutateSettings mutate;
    std::vector<HostSlot> hostSlots; // the knobs the host's slot parameters move
    int nextId = 1;

    int add (const std::string& kind, float x = 0, float y = 0); // returns the new id (catalog default run mode)
    ModuleState* find (int id);
    const ModuleState* find (int id) const;
    void remove (int id);    // and its cables (and leaves its group, frees its host slots)
    bool connect (int fromId, const std::string& fromPort, int toId, const std::string& toPort,
                  float depth = 1.0f, Reduce reduce = Reduce::Newest);
    void disconnect (int fromId, const std::string& fromPort, int toId, const std::string& toPort);
    void set (int id, const std::string& param, float value);

    // A group as a patch of its own (its boxes, the cables between them, the
    // group): what the library saves. Empty when there is no such group.
    Patch extractGroup (int groupId) const;
    // Adds another patch's boxes, cables and groups under new ids, moved so
    // its top-left box lands at (x, y). Returns the new group's id (0 = none).
    int insert (const Patch& part, float x, float y);

    // SCENES: the patch as it is now, as a scene; a scene's values put back
    // into the patch's knobs and cable depths.
    Scene captureScene (const std::string& name) const;
    void applyScene (const Scene& scene);

    std::string toJson() const;
    static bool fromJson (const std::string& json, Patch& out, std::string& error);
};
} // namespace ilm
