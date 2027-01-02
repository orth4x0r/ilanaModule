#include "Engine.h"
#include "BoxSwap.h"
#include "Mutate.h"

#include <limits>
#include <optional>
#include "compiler/Jit.h"
#include "compiler/Split.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ilm
{
namespace
{
constexpr int fadeSamples = 256;      // a cable or an Out box fading in or out
constexpr float smoothSeconds = 0.01f; // knob edits glide this fast (no zipper)

float towards (float from, float to, float step)
{
    if (from < to) return std::min (to, from + step);
    return std::max (to, from - step);
}

// The loop guard: a feedback cable can't run away. Unity for small signals,
// a soft wall at +-4.
inline float loopGuard (float x)
{
    if (! std::isfinite (x)) return 0.0f;
    return 4.0f * std::tanh (x * 0.25f);
}

// A released voice this quiet for this long is over (runStep's end).
constexpr float silenceLevel = 3.1623e-6f; // -110 dB
constexpr double silenceSeconds = 0.25, rememberedSilenceSeconds = 4.0; // (4 s: an echo inside the voice can come back)

// What a scene holds for a box's knob: a box in the scene has every knob it
// doesn't name at its default (only moved knobs are stored); none for a box
// the scene doesn't know (added later). A split block (box 0) names its knobs
// "<member>.<knob>", each its member's in the scenes ("~c" depth knobs: none).
std::optional<float> sceneKnob (const Scene& scene, int box, const ParamDef& def)
{
    std::string knob = def.id;
    if (box == 0)
    {
        const auto dot = def.id.find ('.');
        if (dot == std::string::npos || dot == 0 || ! std::all_of (def.id.begin(), def.id.begin() + (long) dot, [] (char ch) { return ch >= '0' && ch <= '9'; })) return {};
        box = std::atoi (def.id.substr (0, dot).c_str());
        knob = def.id.substr (dot + 1);
    }
    const auto b = scene.params.find (box);
    if (b == scene.params.end()) return {};
    const auto it = b->second.find (knob);
    return it != b->second.end() ? std::clamp (it->second, def.min, def.max) : def.def;
}

struct GroupState
{
    std::array<NoteInfo, maxVoices> voices {};
    std::array<uint64_t, maxVoices> order {};
    std::array<bool, maxVoices> active {};
    uint64_t counter = 0;
    int newest = -1;              // the last voice started (stays after it ends)
    // Notes In's MODE / GLIDE / pedal (sequencers stay poly, no glide).
    std::array<double, maxVoices> glideHz {};   // each voice's pitch before bend, gliding to its note's (0 = none yet)
    std::array<bool, maxVoices> pedalHeld {};   // key up while the sustain pedal is down
    std::array<int, maxVoices> silentFor {};    // samples a released voice has been silent
    std::array<bool, maxVoices> releaseLate {}; // key up in the step its note began: the gate drops after that step
    bool pedal = false;
    int held[maxVoices] {};       // mono: the keys down, oldest first
    int heldCount = 0;
    std::array<std::uint32_t, 128> heardOn {};  // per key: the channels (bits) whose note-ons this box took, still down
    std::uint32_t pedalOn = 0;                  // the channels whose pedal it holds
    uint32_t seed = 0x5eedu;
    float nextRandom() { seed = seed * 1664525u + 1013904223u; return (float) (seed >> 8) / 16777216.0f; }
    // Per step, at the step's start:
    int activeList[maxVoices] {};
    int activeCount = 0;
    int newestActive = -1;
};
} // namespace

// ------------------------------------------------------------------ state
struct Engine::Shared
{
    int moduleId = 0;
    const KindDef* kind = nullptr;
    std::shared_ptr<const KindDef> ownedKind; // a split block's kind (Split.h), kept while the box lives
    bool perNote = true;
    int instances = 1;
    std::vector<std::unique_ptr<Module>> modules;
    std::vector<float> outStore;
    int stride = 0;                // floats per instance
    std::vector<int> outOffset;    // per output port, inside an instance
    BoxSwap swap;                  // audio thread: menus and switches turned under a held note
    int lastN = 0;                 // audio thread: samples in outStore
    std::unique_ptr<std::atomic<float>[]> target; // knob values (message thread writes)
    std::vector<float> smooth;     // audio thread: where each knob is now, normalised
    // Audio thread: what the last normalise and denormalise of each knob gave, so a knob at rest costs neither.
    struct KnobMemo { float target, targetNorm, norm, value; }; // (NaN: nothing yet)
    std::vector<KnobMemo> memo;
    std::vector<float> driftNow, driftTo; // audio thread: MUTATE's DRIFT, each knob's wander (normalised offsets)
    uint32_t driftSeed = 1;
    std::atomic<float> fade { 0.0f }; // Out boxes: their share of the main out
    std::unique_ptr<GroupState> group; // note sources (Notes In, sequencers)
    std::array<int, maxVoices> midiSent; // MIDI OUT boxes: the note each voice has on (-1: none)
    int midiChannel = 1;                 // MIDI OUT boxes: the channel those notes went out on
    std::string data;                    // the box's file (ModuleState::data)
    int firstModOut = -1;                // the first modulation output (for Meter::value)
    std::unique_ptr<std::atomic<float>[]> shownMod; // per instance: that output's last value
    std::atomic<int> shownVoice { 0 };   // the newest voice (PER NOTE), for the pictures
    Shared() { midiSent.fill (-1); }

    float* audioOut (int inst, int port, int ch) { return outStore.data() + inst * stride + outOffset[(size_t) port] + ch * maxChunk; }
    float* modOut (int inst, int port) { return outStore.data() + inst * stride + outOffset[(size_t) port]; }
    void warm()
    {
        float values[maxParams] {};
        for (size_t p = 0; p < kind->params.size(); ++p) values[p] = target[p].load (std::memory_order_relaxed);
        for (auto& m : modules) m->warm (values);
    }
    // SCENES: warm the tables a scene's values pick, too (the knobs reach them without a knob edit).
    // `box` is the box's id in the scenes, 0 for a split block.
    void warmScene (const Scene& scene, int box)
    {
        float values[maxParams] {};
        bool any = false;
        for (size_t p = 0; p < kind->params.size(); ++p)
        {
            const auto& def = kind->params[p];
            values[p] = target[p].load (std::memory_order_relaxed);
            if (const auto v = sceneKnob (scene, box, def)) { values[p] = *v; any = true; }
        }
        if (any)
            for (auto& m : modules) m->warm (values);
    }
};

struct Engine::CableState
{
    std::atomic<float> gain { 0.0f }; // 0 = silent, 1 = fully in
    float depthNow = 0.0f;            // audio thread
};

namespace
{
enum class Transfer { Single, SameVoice, ReduceSum, ReduceMenu, NotesSame, NotesNewest };

// CABLE TOOLS: the wire's own memory (slew and delay), one slot per voice
// when the cable runs voice to voice, else one. Built off the audio thread.
struct CableToolState
{
    // Forgets one voice's memory (a new note must not hear the last one's).
    void clear (int slot)
    {
        slew[(size_t) slot * 2] = slew[(size_t) slot * 2 + 1] = 0.0f;
        filled[(size_t) slot] = 0;
    }
    int slots = 1, ringLength = 0;
    std::vector<float> slew;    // slots * 2
    std::vector<float> ring;    // slots * 2 * ringLength
    std::vector<int> pos;       // slots
    std::vector<int> filled;    // slots: samples written since it was cleared (what is older reads as silence)
};

// The tools on n samples of one channel (in may equal out).
// The channels of one step start at one write place; the last one moves it on.
void runCableTools (const CableTools& t, CableToolState& st, int slot, int ch, bool lastChannel, const float* in, float* out, int n, double sampleRate)
{
    const float power = t.curve != 0.0f ? std::pow (4.0f, t.curve) : 1.0f;
    const float q = t.quantizeStep();
    const float ks = t.slewMs > 0.0f ? 1.0f - std::exp (-1.0f / (t.slewMs * 0.001f * (float) sampleRate)) : 1.0f;
    float& y = st.slew[(size_t) (slot * 2 + ch)];
    const bool delay = t.delayMs > 0.0f && st.ringLength > 0;
    const int d = delay ? std::clamp ((int) std::lround (t.delayMs * 0.001 * sampleRate), 1, st.ringLength - 1) : 0;
    float* ring = delay ? st.ring.data() + (size_t) (slot * 2 + ch) * (size_t) st.ringLength : nullptr;
    int w = delay ? st.pos[(size_t) slot] : 0;
    const int filled = delay ? st.filled[(size_t) slot] : 0;
    for (int i = 0; i < n; ++i)
    {
        float x = in[i];
        switch (t.polarity)
        {
            case CableTools::invert:   x = -x; break;
            case CableTools::unipolar: x = (x + 1.0f) * 0.5f; break;
            case CableTools::bipolar:  x = x * 2.0f - 1.0f; break;
            case CableTools::rectify:  x = std::abs (x); break;
            default: break;
        }
        if (power != 1.0f) x = std::copysign (std::pow (std::abs (x), power), x);
        if (q > 0.0f) x = std::round (x / q) * q;
        if (ks < 1.0f) { y += (x - y) * ks; x = y; }
        if (delay)
        {
            ring[w] = x;
            int r = w - d;
            if (r < 0) r += st.ringLength;
            x = filled + i >= d ? ring[r] : 0.0f;
            if (++w == st.ringLength) w = 0;
        }
        out[i] = std::isfinite (x) ? x : 0.0f;
    }
    if (delay && lastChannel)
    {
        st.pos[(size_t) slot] = w;
        st.filled[(size_t) slot] = std::min (st.ringLength, filled + n);
    }
}
}

struct PlanCable
{
    std::shared_ptr<Engine::CableState> state;
    Cable ends;
    int from = 0, to = 0;          // plan box indices
    int fromPort = 0;
    PortType fromType = PortType::Audio;
    int toPort = -1;               // input index, or -1 for a knob
    int toParam = -1;
    PortType toType = PortType::Audio;
    float depth = 1.0f, target = 1.0f;
    Reduce reduce = Reduce::Newest;
    bool feedback = false;
    Transfer transfer = Transfer::Single;
    // Per step (audio thread):
    float g0 = 0, g1 = 0, d0 = 0, d1 = 0;
    bool reduced = false;
    std::vector<float> sceneDepth; // SCENES: the depth in each scene (empty: not scene-controlled)
    std::shared_ptr<CableToolState> tools; // CABLE TOOLS (null: a plain wire)
    bool toolsStereo = false;
    bool silent() const { return g0 == 0.0f && g1 == 0.0f; }
};

struct PlanBox
{
    std::shared_ptr<Engine::Shared> shared;
    bool dying = false;
    bool isOut = false;
    bool isMidiOut = false;
    float fadeTarget = 1.0f;
    int group = -1;                // plan group index (-1: none)
    bool perNote = false;          // runs per voice (PER NOTE and in a group)
    std::vector<int> in, out;      // cable indices
    bool connected[maxPorts] {};
    bool modded[maxParams] {};
    // SCENES: knob p in scene k at [p * numScenes + k]; NaN = every scene agrees (the knob stays free).
    std::vector<float> sceneVals;
    bool driftable[maxParams] {}; // MUTATE DRIFT: the knobs that wander
};

struct PlanGroup
{
    int box = 0;
    GroupState* state = nullptr;
    Engine::Shared* shared = nullptr;
    bool dying = false;
    std::vector<int> members;      // per-note boxes of this group
    std::vector<int> holders;      // live members whose box says when a voice ends
    std::vector<int> audioOuts;    // cables where a voice's audio leaves the group (none: nothing says it is silent)
    std::vector<int> modHolders;   // holders whose modulation leaves the group (an envelope on a ONCE effect)
    bool remembers = false;        // a voice can come back after a gap (an effect or delay per note)
};

struct Engine::Plan
{
    std::vector<PlanBox> boxes;    // in run order
    std::vector<PlanCable> cables;
    std::vector<PlanGroup> groups;
    std::vector<float> cableScratch; // 2 * maxChunk per cable (reduced signals)
    std::vector<float> toolScratch;  // 2 * maxChunk (a voice-to-voice cable's tools)
    std::vector<float> inAudio, inMod, curves, base, zero;
    std::vector<float> outSum;
    // SCENES (Patch::scenes): what plays them, and this step's place (audio thread).
    int numScenes = 0;
    SceneControl sceneControl;
    double timelineBeats = 0.0;
    int sceneA = 0, sceneB = 0;
    float sceneF = 0.0f;
    // MUTATE DRIFT (Patch::mutate).
    bool drift = false;
    float driftAmount = 0.0f, driftRate = 0.05f;
};

// ------------------------------------------------------------------ engine
Engine::Engine() = default;

Engine::~Engine()
{
    delete pending.exchange (nullptr);
    delete retired.exchange (nullptr);
    delete active;
    freeSplitKindCache (splitCache);
}

void Engine::prepare (double newSampleRate, int maxBlockSize)
{
    // Called while audio is stopped (the host's prepareToPlay contract).
    const std::lock_guard<std::mutex> lock (buildLock);
    sampleRate = newSampleRate;
    maxBlock = maxBlockSize;
    for (auto& [id, s] : liveById)
    {
        for (auto& m : s->modules) m->prepare (sampleRate);
        if (s->group != nullptr) *s->group = GroupState(); // no held keys or gates survive (a stuck note)
    }
    // CABLE TOOLS: the delay rings follow the new rate (audio is stopped).
    const int ringLength = (int) std::ceil (CableTools::maxDelayMs * 0.001 * sampleRate) + 2;
    for (Plan* plan : { lastBuilt, active })
        if (plan != nullptr)
            for (auto& pc : plan->cables)
                if (pc.tools != nullptr)
                {
                    for (int slot = 0; slot < pc.tools->slots; ++slot) pc.tools->clear (slot);
                    if (pc.tools->ringLength > 0 && pc.tools->ringLength != ringLength)
                    {
                        pc.tools->ringLength = ringLength;
                        pc.tools->ring.assign ((size_t) pc.tools->slots * 2 * (size_t) ringLength, 0.0f);
                        std::fill (pc.tools->pos.begin(), pc.tools->pos.end(), 0);
                    }
                }
}

std::shared_ptr<Engine::Shared> Engine::makeShared (const ModuleState& m, const KindDef& kind, bool perNote)
{
    auto s = std::make_shared<Shared>();
    s->moduleId = m.id;
    s->kind = &kind;
    s->perNote = perNote;
    // Every PER NOTE box keeps maxVoices instances, so a group's voice count
    // is a live knob.
    s->instances = perNote ? maxVoices : 1;
    for (int i = 0; i < s->instances; ++i)
    {
        auto mod = kind.create();
        mod->seedVoice (i);
        mod->prepare (sampleRate);
        s->modules.push_back (std::move (mod));
    }
    int offset = 0;
    for (auto& port : kind.outputs)
    {
        s->outOffset.push_back (offset);
        offset += (port.type == PortType::Audio ? 2 : 1) * maxChunk;
    }
    s->stride = std::max (offset, 1);
    for (size_t port = 0; port < kind.outputs.size() && s->firstModOut < 0; ++port)
        if (kind.outputs[port].type == PortType::Mod) s->firstModOut = (int) port;
    s->shownMod.reset (new std::atomic<float>[(size_t) s->instances]);
    for (int i = 0; i < s->instances; ++i) s->shownMod[i].store (0.0f);
    s->outStore.assign ((size_t) (s->stride * s->instances), 0.0f);
    s->swap.prepare (*s->kind, s->instances);
    s->target.reset (new std::atomic<float>[kind.params.size() + 1]);
    s->smooth.resize (kind.params.size());
    constexpr float none = std::numeric_limits<float>::quiet_NaN();
    s->memo.assign (kind.params.size(), { none, 0.0f, none, 0.0f });
    for (size_t p = 0; p < kind.params.size(); ++p)
    {
        const auto& def = kind.params[p];
        const auto it = m.params.find (def.id);
        const float v = it != m.params.end() ? std::clamp (it->second, def.min, def.max) : def.def;
        s->target[p].store (v);
        s->smooth[p] = def.normalise (v);
    }
    if (kind.noteSource) s->group = std::make_unique<GroupState>();
    s->data = m.data;
    for (auto& mod : s->modules) mod->setData (m.data);
    s->warm();
    return s;
}

bool Engine::setPatch (const Patch& original, std::string* error)
{
    const std::lock_guard<std::mutex> lock (buildLock);
    collectGarbage();
    auto fail = [error] (const std::string& why) { if (error != nullptr) *error = why; return false; };

    // 0. Split blocks (Split.h): their parts become one compiled box each.
    if (splitCache == nullptr) splitCache = makeSplitKindCache();
    SplitExpansion expansion;
    {
        std::string why;
        if (! expandSplits (original, expansion, *splitCache, why)) return fail (why);
    }
    const Patch& patch = expansion.patch;
    auto lookupKind = [&expansion] (const std::string& id) -> const KindDef*
    {
        if (auto it = expansion.kinds.find (id); it != expansion.kinds.end()) return it->second.get();
        return findKind (id);
    };

    // 1. Check the patch.
    std::map<int, const KindDef*> kinds;
    for (auto& m : patch.modules)
    {
        const auto* k = lookupKind (m.kind);
        if (k == nullptr) return fail ("unknown box kind '" + m.kind + "'");
        if (kinds.count (m.id) != 0) return fail ("two boxes with id " + std::to_string (m.id));
        if (k->inputs.size() > (size_t) maxPorts || k->outputs.size() > (size_t) maxPorts || k->params.size() > (size_t) maxParams)
            return fail ("box kind '" + m.kind + "' is too big");
        kinds[m.id] = k;
    }
    for (auto& c : patch.cables)
    {
        if (kinds.count (c.fromId) == 0 || kinds.count (c.toId) == 0) return fail ("a cable to a missing box");
        const auto* from = kinds[c.fromId];
        const auto* to = kinds[c.toId];
        const int op = from->outputIndex (c.fromPort);
        if (op < 0) return fail ("'" + from->id + "' has no output '" + c.fromPort + "'");
        const auto fromType = from->outputs[(size_t) op].type;
        if (c.toParam())
        {
            if (to->paramIndex (c.paramId()) < 0) return fail ("'" + to->id + "' has no knob '" + c.paramId() + "'");
            if (fromType == PortType::Notes) return fail ("notes can't move a knob");
            if (insideBlockOnly (fromType)) return fail ("phase and table cables only join parts in one block");
        }
        else
        {
            const int ip = to->inputIndex (c.toPort);
            if (ip < 0) return fail ("'" + to->id + "' has no input '" + c.toPort + "'");
            const bool notesIn = to->inputs[(size_t) ip].type == PortType::Notes;
            if (notesIn != (fromType == PortType::Notes)) return fail ("notes only go into a notes input");
            if (fromType == PortType::Notes && ! from->noteSource) return fail ("notes come from a note source");
            if (insideBlockOnly (fromType) || insideBlockOnly (to->inputs[(size_t) ip].type))
                return fail ("phase and table cables only join parts in one block");
        }
    }

    auto plan = std::make_unique<Plan>();
    Plan* prev = lastBuilt;

    // 2. Boxes: reuse a box's state when its id, kind and PER NOTE / ONCE match.
    std::map<int, std::shared_ptr<Shared>> live;
    std::map<const Shared*, int> indexOf;
    for (auto& m : patch.modules)
    {
        const auto& kind = *kinds[m.id];
        const bool perNote = kind.canSwitch() ? m.perNote : kind.defaultPerNote();
        std::shared_ptr<Shared> s;
        if (auto it = liveById.find (m.id); it != liveById.end() && it->second->kind == &kind && it->second->perNote == perNote)
        {
            s = it->second;
            for (size_t p = 0; p < kind.params.size(); ++p)
            {
                const auto& def = kind.params[p];
                const auto f = m.params.find (def.id);
                s->target[p].store (f != m.params.end() ? std::clamp (f->second, def.min, def.max) : def.def);
            }
            if (s->data != m.data)
            {
                s->data = m.data;
                for (auto& mod : s->modules) mod->setData (m.data);
            }
            s->warm();
        }
        else
        {
            s = makeShared (m, kind, perNote);
            if (auto it = expansion.kinds.find (m.kind); it != expansion.kinds.end()) s->ownedKind = it->second;
        }
        live[m.id] = s;
        if (original.scenes.size() >= 2)
            for (const auto& scene : original.scenes) s->warmScene (scene, original.find (m.id) != nullptr ? m.id : 0);
        PlanBox b;
        b.shared = s;
        b.isOut = kind.id == "out";
        b.isMidiOut = kind.id == "midi_out";
        indexOf[s.get()] = (int) plan->boxes.size();
        plan->boxes.push_back (std::move (b));
    }

    // 3. What the last plan had that this one dropped keeps playing while it
    //    fades: an Out box until its fade is done, any box while a cable out
    //    of it still sounds into a box that stays.
    if (prev != nullptr)
    {
        for (bool changed = true; changed;)
        {
            changed = false;
            for (size_t i = 0; i < prev->boxes.size(); ++i)
            {
                const auto& pb = prev->boxes[i];
                if (indexOf.count (pb.shared.get()) != 0) continue;
                bool keep = pb.isOut && pb.shared->fade.load (std::memory_order_relaxed) > 0.0f;
                if (pb.isMidiOut) // a dropped MIDI OUT box stays for one plan to send its note offs
                    for (int sent : pb.shared->midiSent) keep = keep || sent >= 0;
                for (int ci : pb.out)
                {
                    const auto& pc = prev->cables[(size_t) ci];
                    if (indexOf.count (prev->boxes[(size_t) pc.to].shared.get()) != 0
                        && pc.state->gain.load (std::memory_order_relaxed) > 0.0f)
                        keep = true;
                }
                if (! keep) continue;
                PlanBox b;
                b.shared = pb.shared;
                b.isOut = pb.isOut;
                b.isMidiOut = pb.isMidiOut;
                b.dying = true;
                b.fadeTarget = 0.0f;
                indexOf[pb.shared.get()] = (int) plan->boxes.size();
                plan->boxes.push_back (std::move (b));
                changed = true;
            }
        }
    }

    // 4. Cables: the patch's (a matching old cable keeps its fade), then old
    //    ones still sounding between boxes that remain, fading out.
    auto addCable = [&] (const Cable& c, int from, int to, std::shared_ptr<CableState> state, float target)
    {
        const auto& fk = *plan->boxes[(size_t) from].shared->kind;
        const auto& tk = *plan->boxes[(size_t) to].shared->kind;
        PlanCable pc;
        pc.ends = c;
        pc.from = from; pc.to = to;
        pc.fromPort = fk.outputIndex (c.fromPort);
        pc.fromType = fk.outputs[(size_t) pc.fromPort].type;
        if (c.toParam()) { pc.toParam = tk.paramIndex (c.paramId()); pc.toType = PortType::Mod; }
        else { pc.toPort = tk.inputIndex (c.toPort); pc.toType = tk.inputs[(size_t) pc.toPort].type; }
        pc.depth = c.depth;
        pc.reduce = c.reduce;
        pc.target = target;
        pc.state = std::move (state);
        const int ci = (int) plan->cables.size();
        plan->boxes[(size_t) from].out.push_back (ci);
        auto& tb = plan->boxes[(size_t) to];
        tb.in.push_back (ci);
        if (pc.toPort >= 0) tb.connected[pc.toPort] = true;
        else tb.modded[pc.toParam] = true;
        plan->cables.push_back (std::move (pc));
    };

    std::vector<bool> prevUsed (prev != nullptr ? prev->cables.size() : 0, false);
    for (auto& c : patch.cables)
    {
        const auto* fs = live[c.fromId].get();
        const auto* ts = live[c.toId].get();
        std::shared_ptr<CableState> state;
        if (prev != nullptr)
            for (size_t i = 0; i < prev->cables.size(); ++i)
            {
                const auto& pc = prev->cables[i];
                if (! prevUsed[i] && pc.ends.sameEnds (c) && prev->boxes[(size_t) pc.from].shared.get() == fs
                    && prev->boxes[(size_t) pc.to].shared.get() == ts)
                {
                    state = pc.state;
                    prevUsed[i] = true;
                    break;
                }
            }
        if (state == nullptr)
        {
            state = std::make_shared<CableState>();
            state->depthNow = c.depth;
        }
        addCable (c, indexOf[fs], indexOf[ts], std::move (state), 1.0f);
    }
    if (prev != nullptr)
        for (size_t i = 0; i < prev->cables.size(); ++i)
        {
            const auto& pc = prev->cables[i];
            if (prevUsed[i] || pc.state->gain.load (std::memory_order_relaxed) <= 0.0f) continue;
            const auto f = indexOf.find (prev->boxes[(size_t) pc.from].shared.get());
            const auto t = indexOf.find (prev->boxes[(size_t) pc.to].shared.get());
            if (f == indexOf.end() || t == indexOf.end()) continue;
            addCable (pc.ends, f->second, t->second, pc.state, 0.0f);
        }

    // 5. Run order: sources first. A cable back to a box still waiting on
    //    this one closes a loop: it reads the previous step (the loop guard).
    {
        const int nb = (int) plan->boxes.size();
        std::vector<int> state ((size_t) nb, 0), order;
        std::vector<std::pair<int, size_t>> stack;
        for (int root = 0; root < nb; ++root)
        {
            if (state[(size_t) root] != 0) continue;
            stack.push_back ({ root, 0 });
            state[(size_t) root] = 1;
            while (! stack.empty())
            {
                auto& [b, next] = stack.back();
                const auto& ins = plan->boxes[(size_t) b].in;
                if (next < ins.size())
                {
                    auto& pc = plan->cables[(size_t) ins[next++]];
                    if (state[(size_t) pc.from] == 1) pc.feedback = true;
                    else if (state[(size_t) pc.from] == 0)
                    {
                        state[(size_t) pc.from] = 1;
                        stack.push_back ({ pc.from, 0 });
                    }
                }
                else
                {
                    state[(size_t) b] = 2;
                    order.push_back (b);
                    stack.pop_back();
                }
            }
        }
        std::vector<int> newIndex ((size_t) nb);
        std::vector<PlanBox> sorted;
        for (int i = 0; i < nb; ++i) { newIndex[(size_t) order[(size_t) i]] = i; sorted.push_back (std::move (plan->boxes[(size_t) order[(size_t) i]])); }
        plan->boxes = std::move (sorted);
        for (auto& pc : plan->cables) { pc.from = newIndex[(size_t) pc.from]; pc.to = newIndex[(size_t) pc.to]; }
    }

    // 6. Voice groups: one per Notes In box. A PER NOTE box joins the group of
    //    the notes cable that drives it, else of a per-note box feeding it,
    //    else the first group.
    for (int b = 0; b < (int) plan->boxes.size(); ++b)
    {
        auto& box = plan->boxes[(size_t) b];
        if (box.shared->group == nullptr) continue;
        PlanGroup g;
        g.box = b;
        g.state = box.shared->group.get();
        g.shared = box.shared.get();
        g.dying = box.dying;
        box.group = (int) plan->groups.size();
        plan->groups.push_back (std::move (g));
    }
    for (int b = 0; b < (int) plan->boxes.size(); ++b)
    {
        auto& box = plan->boxes[(size_t) b];
        if (box.shared->group == nullptr)
        {
            int byNotes = -1, byVoice = -1;
            for (int ci : box.in)
            {
                const auto& pc = plan->cables[(size_t) ci];
                const auto& from = plan->boxes[(size_t) pc.from];
                if (pc.fromType == PortType::Notes && byNotes < 0) byNotes = from.group;
                if (! pc.feedback && from.perNote && byVoice < 0) byVoice = from.group;
            }
            box.group = byNotes >= 0 ? byNotes : byVoice >= 0 ? byVoice : (plan->groups.empty() ? -1 : 0);
        }
        box.perNote = box.shared->perNote && box.group >= 0;
        if (box.perNote)
        {
            auto& g = plan->groups[(size_t) box.group];
            g.members.push_back (b);
            if (! box.dying && box.shared->modules[0]->holdsVoice()) g.holders.push_back (b);
        }
    }
    for (auto& pc : plan->cables)
    {
        const auto& from = plan->boxes[(size_t) pc.from];
        const auto& to = plan->boxes[(size_t) pc.to];
        if (pc.fromType == PortType::Notes)
            pc.transfer = to.perNote && to.group == from.group ? Transfer::NotesSame : Transfer::NotesNewest;
        else if (! from.perNote) pc.transfer = Transfer::Single;
        else if (to.perNote && to.group == from.group) pc.transfer = Transfer::SameVoice;
        else if (pc.fromType == PortType::Audio && pc.toType == PortType::Audio) pc.transfer = Transfer::ReduceSum;
        else pc.transfer = Transfer::ReduceMenu;
    }
    // What tells that a released voice has gone silent (runStep's end).
    for (int ci = 0; ci < (int) plan->cables.size(); ++ci)
    {
        const auto& pc = plan->cables[(size_t) ci];
        const auto& from = plan->boxes[(size_t) pc.from];
        if (! from.perNote) continue;
        auto& g = plan->groups[(size_t) from.group];
        if (pc.transfer == Transfer::ReduceSum) g.audioOuts.push_back (ci);
        else if (pc.transfer == Transfer::ReduceMenu && pc.fromType == PortType::Mod
                 && std::find (g.holders.begin(), g.holders.end(), pc.from) != g.holders.end())
            g.modHolders.push_back (pc.from);
        else if (pc.transfer == Transfer::SameVoice && pc.ends.tools.delayMs > 0.0f) g.remembers = true;
    }
    for (auto& g : plan->groups)
        for (int b : g.members)
        {
            const auto& kind = *plan->boxes[(size_t) b].shared->kind;
            g.remembers = g.remembers || kind.category == "Effects" || kind.id == "delay_line"
                       || plan->boxes[(size_t) b].shared->ownedKind != nullptr; // (a compiled block can hold a delay)
        }

    // 6a. CABLE TOOLS: each shaped wire's memory, kept from the last plan
    //     when it still fits (so editing a knob doesn't click the wire).
    {
        std::map<const CableState*, std::shared_ptr<CableToolState>> kept;
        if (prev != nullptr)
            for (auto& pc : prev->cables)
                if (pc.tools != nullptr) kept[pc.state.get()] = pc.tools;
        for (auto& pc : plan->cables)
        {
            const auto& t = pc.ends.tools;
            if (! t.active() || pc.fromType == PortType::Notes) continue;
            pc.toolsStereo = pc.fromType == PortType::Audio && pc.toType == PortType::Audio && pc.transfer != Transfer::ReduceMenu;
            const int slots = pc.transfer == Transfer::SameVoice ? maxVoices : 1;
            const int ringLength = t.delayMs > 0.0f ? (int) std::ceil (CableTools::maxDelayMs * 0.001 * sampleRate) + 2 : 0;
            if (auto it = kept.find (pc.state.get()); it != kept.end() && it->second->slots == slots && it->second->ringLength == ringLength)
            {
                pc.tools = it->second;
                continue;
            }
            auto st = std::make_shared<CableToolState>();
            st->slots = slots;
            st->ringLength = ringLength;
            st->slew.assign ((size_t) slots * 2, 0.0f);
            st->ring.assign ((size_t) slots * 2 * (size_t) ringLength, 0.0f);
            st->pos.assign ((size_t) slots, 0);
            st->filled.assign ((size_t) slots, 0);
            pc.tools = std::move (st);
        }
    }

    // 6b. SCENES: the knobs and depths that differ between scenes follow them.
    const int numScenes = (int) original.scenes.size();
    if (numScenes >= 2 && original.sceneControl.source != SceneControl::off)
    {
        plan->numScenes = numScenes;
        plan->sceneControl = original.sceneControl;
        for (auto& st : plan->sceneControl.steps) st.scene = std::clamp (st.scene, 0, numScenes - 1);
        for (auto& st : plan->sceneControl.steps) plan->timelineBeats += std::max (0.0f, st.bars) * 4.0;
        for (auto& box : plan->boxes)
        {
            if (box.dying) continue;
            const auto* m = original.find (box.shared->moduleId);
            const auto* bm = m == nullptr ? patch.find (box.shared->moduleId) : nullptr; // (a split block)
            if (m == nullptr && bm == nullptr) continue;
            const auto& kind = *box.shared->kind;
            std::vector<float> vals (kind.params.size() * (size_t) numScenes, std::numeric_limits<float>::quiet_NaN());
            bool any = false;
            for (size_t p = 0; p < kind.params.size(); ++p)
            {
                const auto& def = kind.params[p];
                const auto& ownParams = (m != nullptr ? m : bm)->params;
                const auto own = ownParams.find (def.id);
                const float now = own != ownParams.end() ? own->second : def.def;
                bool differs = false;
                for (int k = 0; k < numScenes; ++k)
                {
                    const float v = sceneKnob (original.scenes[(size_t) k], m != nullptr ? m->id : 0, def).value_or (now);
                    vals[p * (size_t) numScenes + (size_t) k] = v;
                    differs = differs || v != vals[p * (size_t) numScenes];
                }
                if (! differs)
                    for (int k = 0; k < numScenes; ++k) vals[p * (size_t) numScenes + (size_t) k] = std::numeric_limits<float>::quiet_NaN();
                any = any || differs;
            }
            if (any) box.sceneVals = std::move (vals);
        }
        for (auto& pc : plan->cables)
        {
            if (pc.target == 0.0f) continue; // fading out
            std::vector<float> d ((size_t) numScenes, pc.depth);
            bool differs = false;
            for (int k = 0; k < numScenes; ++k)
            {
                const auto ok = expansion.originalCableKey.find (pc.ends.key());
                if (auto it = original.scenes[(size_t) k].depths.find (ok != expansion.originalCableKey.end() ? ok->second : pc.ends.key()); it != original.scenes[(size_t) k].depths.end()) d[(size_t) k] = it->second;
                differs = differs || d[(size_t) k] != d[0];
            }
            if (differs) pc.sceneDepth = std::move (d);
        }
    }

    // 6c. MUTATE DRIFT: the free knobs wander (Mutate.h says which).
    if (original.mutate.drift && original.mutate.driftAmount > 0.0f)
    {
        plan->drift = true;
        plan->driftAmount = original.mutate.driftAmount;
        plan->driftRate = original.mutate.driftRate;
        for (auto& box : plan->boxes)
        {
            if (box.dying) continue;
            const auto& kind = *box.shared->kind;
            const bool isBlock = original.find (box.shared->moduleId) == nullptr;
            for (size_t p = 0; p < kind.params.size() && p < (size_t) maxParams; ++p)
            {
                const auto& id = kind.params[p].id;
                bool locked = false;
                if (isBlock)
                {
                    // A block's own cable-depth knobs ("~c<j>") never drift; "<member>.<knob>" follows the member's lock.
                    if (! id.empty() && id[0] == '~') continue;
                    const auto dot = id.find ('.');
                    if (dot != std::string::npos && dot > 0)
                        locked = mutateLocked (original, std::atoi (id.substr (0, dot).c_str()), id.substr (dot + 1));
                }
                else locked = mutateLocked (original, box.shared->moduleId, id);
                box.driftable[p] = mutable_ (kind, kind.params[p]) && ! locked;
            }
            if (box.shared->driftNow.size() != kind.params.size())
            {
                box.shared->driftNow.assign (kind.params.size(), 0.0f);
                box.shared->driftTo.assign (kind.params.size(), 0.0f);
                box.shared->driftSeed = (uint32_t) box.shared->moduleId * 2654435761u + 1u;
            }
        }
    }

    // 7. Scratch, sized once here so the audio thread never allocates.
    plan->cableScratch.assign (plan->cables.size() * 2 * maxChunk + 1, 0.0f);
    plan->toolScratch.assign ((size_t) 2 * maxChunk, 0.0f);
    plan->inAudio.assign ((size_t) maxPorts * 2 * maxChunk, 0.0f);
    plan->inMod.assign ((size_t) maxPorts * maxChunk, 0.0f);
    plan->curves.assign ((size_t) maxParams * maxChunk, 0.0f);
    plan->base.assign ((size_t) maxParams * maxChunk, 0.0f);
    plan->zero.assign ((size_t) maxChunk, 0.0f);
    plan->outSum.assign ((size_t) 2 * maxChunk, 0.0f);

    // 8. Hand it over.
    liveById = std::move (live);
    blockOfMember = expansion.blockOfMember;
    blockOfGroup.clear();
    for (auto& [block, group] : expansion.groupOfBlock) blockOfGroup[group] = block;
    codeOfBlock = expansion.codeOfBlock;
    boxCount.store ((int) patch.modules.size());
    ++plansBuilt;
    lastBuilt = plan.release();
    if (auto* old = pending.exchange (lastBuilt)) delete old; // the audio thread never saw it
    return true;
}

void Engine::setParam (int moduleId, const std::string& paramId, float value)
{
    const std::lock_guard<std::mutex> lock (buildLock);
    std::string id = paramId;
    if (auto b = blockOfMember.find (moduleId); b != blockOfMember.end()) // a split part: its block's knob
    {
        id = std::to_string (moduleId) + "." + paramId;
        moduleId = b->second;
    }
    const auto it = liveById.find (moduleId);
    if (it == liveById.end()) return;
    auto& s = *it->second;
    const int p = s.kind->paramIndex (id);
    if (p < 0) return;
    const auto& def = s.kind->params[(size_t) p];
    s.target[p].store (std::clamp (value, def.min, def.max), std::memory_order_relaxed);
    s.warm();
}

void Engine::bindSlot (int slot, int moduleId, const std::string& paramId, const ParamDef* def)
{
    if (slot < 0 || slot >= maxSlots) return;
    auto& b = slots[(size_t) slot];
    std::int64_t where = -1;
    if (moduleId > 0 && def != nullptr)
    {
        const std::lock_guard<std::mutex> lock (buildLock);
        std::string id = paramId;
        if (auto blk = blockOfMember.find (moduleId); blk != blockOfMember.end()) // a split part: its block's knob
        {
            id = std::to_string (moduleId) + "." + paramId;
            moduleId = blk->second;
        }
        if (const auto it = liveById.find (moduleId); it != liveById.end())
            if (const int p = it->second->kind->paramIndex (id); p >= 0)
                where = ((std::int64_t) moduleId << 32) | (std::int64_t) p;
    }
    b.where.store (-1, std::memory_order_release); // (never the old knob with the new def)
    b.def.store (where >= 0 ? def : nullptr, std::memory_order_release);
    b.where.store (where, std::memory_order_release);
}

void Engine::setSlotValue (int slot, float normalised)
{
    if (slot < 0 || slot >= maxSlots) return;
    slots[(size_t) slot].value.store (normalised, std::memory_order_relaxed);
    slots[(size_t) slot].dirty.store (true, std::memory_order_release);
}

void Engine::applySlots()
{
    for (auto& b : slots)
    {
        if (! b.dirty.load (std::memory_order_acquire) || ! b.dirty.exchange (false, std::memory_order_acq_rel)) continue;
        const auto where = b.where.load (std::memory_order_acquire);
        const auto* def = b.def.load (std::memory_order_acquire);
        if (where < 0 || def == nullptr) continue;
        const int id = (int) (where >> 32), p = (int) (where & 0xffffffff);
        for (auto& box : active->boxes) // (the plan holds the box: no lookup tables, no locks)
        {
            if (box.shared == nullptr || box.shared->moduleId != id) continue;
            if (p < (int) box.shared->kind->params.size())
            {
                const auto& kd = box.shared->kind->params[(size_t) p];
                box.shared->target[p].store (std::clamp (def->denormalise (b.value.load (std::memory_order_relaxed)), kd.min, kd.max), std::memory_order_relaxed);
            }
            break;
        }
    }
}

float Engine::paramTarget (int moduleId, const std::string& paramId) const
{
    const std::lock_guard<std::mutex> lock (buildLock);
    std::string id = paramId;
    if (auto b = blockOfMember.find (moduleId); b != blockOfMember.end())
    {
        id = std::to_string (moduleId) + "." + paramId;
        moduleId = b->second;
    }
    const auto it = liveById.find (moduleId);
    if (it == liveById.end()) return 0.0f;
    const int p = it->second->kind->paramIndex (id);
    return p < 0 ? 0.0f : it->second->target[p].load (std::memory_order_relaxed);
}

void Engine::collectGarbage()
{
    delete retired.exchange (nullptr);
    jit::collect();
}

std::string Engine::blockStatus (int groupId) const
{
    const auto b = blockOfGroup.find (groupId);
    if (b == blockOfGroup.end()) return {};
    const auto it = liveById.find (b->second);
    return it == liveById.end() ? std::string() : ilm::blockStatus (*it->second->kind);
}

std::string Engine::boxStatus (int moduleId) const
{
    const auto b = blockOfMember.find (moduleId);
    if (b == blockOfMember.end()) return {};
    const auto it = liveById.find (b->second);
    return it == liveById.end() ? std::string() : ilm::blockStatus (*it->second->kind);
}

std::string Engine::blockCode (int moduleId) const
{
    if (auto b = blockOfMember.find (moduleId); b != blockOfMember.end()) moduleId = b->second;
    const auto it = codeOfBlock.find (moduleId);
    return it == codeOfBlock.end() ? std::string() : it->second;
}

float Engine::meter (int moduleId, int index) const
{
    if (auto b = blockOfMember.find (moduleId); b != blockOfMember.end()) moduleId = b->second;
    const auto it = liveById.find (moduleId);
    if (it == liveById.end() || it->second == nullptr) return 0.0f;
    const auto& sh = *it->second;
    const int inst = sh.perNote ? std::clamp (sh.shownVoice.load (std::memory_order_relaxed), 0, sh.instances - 1) : 0;
    if (index == Meter::value) return sh.shownMod != nullptr ? sh.shownMod[inst].load (std::memory_order_relaxed) : 0.0f;
    return inst < (int) sh.modules.size() ? sh.modules[(size_t) inst]->meter (index) : 0.0f;
}

EngineStats Engine::stats() const
{
    EngineStats s;
    s.activeVoices = activeVoiceCount.load();
    s.boxes = boxCount.load();
    s.plansBuilt = plansBuilt;
    return s;
}

// ------------------------------------------------------------------ audio thread
void Engine::setTransport (double bpm, double hostBeatNow, bool playing)
{
    hostBpm = std::clamp (bpm > 0.0 ? bpm : 120.0, 20.0, 999.0);
    hostBeat = hostBeatNow;
    hostPlaying = playing;
}

void Engine::setMacro (int index, float value)
{
    if (index >= 0 && index < (int) macros.size()) macros[(size_t) index].store (std::clamp (value, 0.0f, 1.0f), std::memory_order_relaxed);
}

float Engine::getMacro (int index) const
{
    return index >= 0 && index < (int) macros.size() ? macros[(size_t) index].load (std::memory_order_relaxed) : 0.0f;
}

void Engine::process (float* const* out, int numSamples, const MidiEvent* events, int numEvents,
                      int numChannels, MidiEvent* midiOut, int* numMidiOut, int maxMidiOut)
{
    if (pending.load (std::memory_order_acquire) != nullptr && retired.load (std::memory_order_acquire) == nullptr)
        if (auto* fresh = pending.exchange (nullptr))
        {
            if (active != nullptr) retired.store (active, std::memory_order_release);
            active = fresh;
        }

    numOutChannels = std::max (2, numChannels & ~1);
    for (int c = 0; c < numOutChannels; ++c) std::fill_n (out[c], numSamples, 0.0f);
    midiOutBuf = midiOut;
    midiOutMax = midiOut != nullptr ? maxMidiOut : 0;
    midiOutCount = 0;
    if (numMidiOut != nullptr) *numMidiOut = 0;
    for (size_t m = 0; m < macros.size(); ++m) macroSnapshot[m] = macros[m].load (std::memory_order_relaxed);
    // While the host plays, its clock; stopped, the engine's own runs on.
    if (hostPlaying) beat = hostBeat;
    if (active == nullptr) return;
    applySlots();

    int pos = 0, e = 0;
    while (pos < numSamples)
    {
        if (active->numScenes >= 2) placeScenes (*active); // (before the step's notes: a scene can hold another KEY LOW or VOICES)
        while (e < numEvents && events[e].sample <= pos) handleEvent (*active, events[e++]);
        const int end = e < numEvents ? std::min (numSamples, events[e].sample) : numSamples;
        const int n = std::min (maxChunk, end - pos);
        runStep (*active, n, out, pos);
        numStepKeys = 0;
        beat += (double) n * hostBpm / (60.0 * sampleRate);
        pos += n;
    }
    while (e < numEvents) handleEvent (*active, events[e++]);
    numStepKeys = 0; // (keys after the last step are heard by none this block)
    if (numMidiOut != nullptr) *numMidiOut = midiOutCount;
    hostInput[0] = hostInput[1] = nullptr; // (one block only)
}

namespace
{
double noteHz (int note) { return 440.0 * std::pow (2.0, (note - 69) / 12.0); }
} // namespace

float Engine::knobValue (const Plan& plan, int boxIndex, int param) const
{
    const auto& box = plan.boxes[(size_t) boxIndex];
    if (! box.sceneVals.empty())
        if (const float* v = box.sceneVals.data() + (size_t) param * (size_t) plan.numScenes; std::isfinite (v[0]))
        {
            const float a = v[plan.sceneA], b = v[plan.sceneB];
            return box.shared->kind->params[(size_t) param].kind == ParamKind::Continuous ? a + (b - a) * plan.sceneF : (plan.sceneF < 0.5f ? a : b);
        }
    return box.shared->target[param].load (std::memory_order_relaxed);
}

float Engine::groupValue (const Plan& plan, int group, const char* id, float fallback) const
{
    const auto& g = plan.groups[(size_t) group];
    const int i = g.shared->kind->paramIndex (id);
    return i >= 0 ? knobValue (plan, g.box, i) : fallback;
}

double Engine::bentHz (const Plan& plan, int group, double hz) const
{
    return hz * std::exp2 ((double) controls.bend * groupValue (plan, group, "bend", 2.0f) / 12.0);
}

void Engine::startNote (Plan& plan, int group, int note, float velocity)
{
    auto& g = plan.groups[(size_t) group];
    if (g.dying) return;
    auto& gs = *g.state;
    const int mode = (int) groupValue (plan, group, "mode", 0.0f); // Poly, Mono, Legato
    const float glide = groupValue (plan, group, "glide", 0.0f);
    const bool glideLegatoOnly = groupValue (plan, group, "glide_legato", 0.0f) > 0.5f;
    const int numVoices = mode != 0 ? 1 : std::clamp ((int) groupValue (plan, group, "voices", 1.0f), 1, maxVoices);

    int pick = -1;
    bool keyHeld = false; // mono: another key is still down
    if (mode != 0)
    {
        pick = 0;
        keyHeld = gs.voices[0].gate && gs.active[0];
        if (gs.heldCount >= maxVoices) { std::copy (gs.held + 1, gs.held + gs.heldCount, gs.held); --gs.heldCount; }
        gs.held[gs.heldCount++] = note;
    }
    for (int v = 0; v < numVoices && pick < 0; ++v)
        if (! gs.active[(size_t) v]) pick = v;
    const bool fresh = ! gs.active[(size_t) std::max (0, pick)] && pick >= 0;
    if (pick < 0)
    {
        // Steal: the oldest released voice, else the oldest. A stolen
        // voice keeps its state (envelopes go on from where they are).
        uint64_t best = UINT64_MAX;
        for (int pass = 0; pass < 2 && pick < 0; ++pass)
            for (int v = 0; v < numVoices; ++v)
                if ((pass == 1 || ! gs.voices[(size_t) v].gate) && gs.order[(size_t) v] < best)
                {
                    best = gs.order[(size_t) v];
                    pick = v;
                }
    }
    auto& voice = gs.voices[(size_t) pick];
    voice.note = note;
    voice.velocity = std::clamp (velocity, 0.0f, 1.0f);
    voice.gate = true;
    gs.releaseLate[(size_t) pick] = false;
    // LEGATO: a key pressed while another is down slides there without starting the envelopes again.
    // (A note that started in this same step stays started: two keys at once still begin the note.)
    voice.started = voice.started || ! (mode == 2 && keyHeld);
    voice.random = gs.nextRandom() * 2.0f - 1.0f;
    voice.pressure = 0.0f;
    gs.pedalHeld[(size_t) pick] = false;
    // GLIDE (ilanaSynth's): the voice slides from its last pitch, exponentially, GLIDE seconds per e-fold.
    const bool slide = glide > 0.0005f && gs.glideHz[(size_t) pick] > 0.0 && (mode == 0 || ! glideLegatoOnly || keyHeld);
    if (! slide) gs.glideHz[(size_t) pick] = noteHz (note);
    voice.hz = bentHz (plan, group, gs.glideHz[(size_t) pick]);
    gs.active[(size_t) pick] = true;
    gs.order[(size_t) pick] = ++gs.counter;
    gs.newest = pick;
    if (fresh && voice.started)
    {
        // The voice starts from nothing: its boxes, what they last put out
        // (a feedback cable reads it) and its own cables' memory.
        for (int b : g.members)
        {
            auto& box = *plan.boxes[(size_t) b].shared;
            box.modules[(size_t) pick]->reset();
            box.swap.forget (pick);
            std::fill_n (box.outStore.data() + pick * box.stride, box.stride, 0.0f);
        }
        for (auto& pc : plan.cables)
            if (pc.tools != nullptr && pc.transfer == Transfer::SameVoice && std::find (g.members.begin(), g.members.end(), pc.to) != g.members.end())
                pc.tools->clear (pick);
    }
}

void Engine::releaseNote (Plan& plan, int group, int note)
{
    auto& gs = *plan.groups[(size_t) group].state;
    // (The key leaves the list in POLY too: MODE can have turned since it went down.)
    const int before = gs.heldCount;
    gs.heldCount = (int) (std::remove (gs.held, gs.held + gs.heldCount, note) - gs.held);
    if ((int) groupValue (plan, group, "mode", 0.0f) != 0)
    {
        // Mono: back to the newest key still down, if any (no new attack).
        auto& v = gs.voices[0];
        if (before != gs.heldCount && v.gate && v.note == note && gs.heldCount > 0)
        {
            v.note = gs.held[gs.heldCount - 1];
            const float glide = groupValue (plan, group, "glide", 0.0f);
            if (glide <= 0.0005f) gs.glideHz[0] = noteHz (v.note);
            v.hz = bentHz (plan, group, gs.glideHz[0]);
            return;
        }
    }
    // One key up frees one voice: the oldest still held with that note (a new press of the
    // same pitch may already have started before the old key's note off).
    int pick = -1;
    for (int i = 0; i < maxVoices; ++i)
    {
        const auto& v = gs.voices[(size_t) i];
        if (! v.gate || v.note != note || gs.pedalHeld[(size_t) i] || gs.releaseLate[(size_t) i]) continue;
        if (pick < 0 || gs.order[(size_t) i] < gs.order[(size_t) pick]) pick = i;
    }
    if (pick < 0) return;
    auto& v = gs.voices[(size_t) pick];
    if (gs.pedal) gs.pedalHeld[(size_t) pick] = true;
    else if (v.started) gs.releaseLate[(size_t) pick] = true; // not heard yet: the gate drops after this step
    else v.gate = false;
}

static std::uint32_t channelBit (int channel) { return 1u << (channel & 31); }

void Engine::handleEvent (Plan& plan, const MidiEvent& e)
{
    if ((e.type == MidiEvent::NoteOn || e.type == MidiEvent::NoteOff) && numStepKeys < (int) std::size (stepKeys))
        stepKeys[numStepKeys++] = { e.note, e.type == MidiEvent::NoteOn ? std::max (1.0e-3f, e.value) : 0.0f };
    if (e.type == MidiEvent::Bend)
    {
        controls.bend = std::clamp (e.value, -1.0f, 1.0f);
        for (int gi = 0; gi < (int) plan.groups.size(); ++gi)
        {
            auto& gs = *plan.groups[(size_t) gi].state;
            for (int v = 0; v < maxVoices; ++v)
                if (gs.voices[(size_t) v].note >= 0 && gs.glideHz[(size_t) v] > 0.0)
                    gs.voices[(size_t) v].hz = bentHz (plan, gi, gs.glideHz[(size_t) v]);
        }
        return;
    }
    if (e.type == MidiEvent::Controller)
    {
        const int cc = std::clamp (e.note, 0, 127);
        controls.cc[cc] = std::clamp (e.value, 0.0f, 1.0f);
        if (cc == 1) controls.wheel = controls.cc[cc];
        if (cc == 11) controls.expression = controls.cc[cc];
        if (cc == 64)
        {
            const bool down = e.value >= 0.5f;
            for (int gi = 0; gi < (int) plan.groups.size(); ++gi)
            {
                auto& g = plan.groups[(size_t) gi];
                if (g.shared->kind->id != "notes_in") continue;
                const int channel = (int) groupValue (plan, gi, "channel", 0.0f);
                auto& gs = *g.state;
                const auto bit = channelBit (e.channel);
                // (A pedal it heard go down goes up here too, whatever CHANNEL says by then.)
                if (channel != 0 && channel != e.channel && (down || (gs.pedalOn & bit) == 0)) continue;
                gs.pedalOn = down ? gs.pedalOn | bit : gs.pedalOn & ~bit;
                gs.pedal = down;
                if (! down)
                    for (int v = 0; v < maxVoices; ++v)
                        if (gs.pedalHeld[(size_t) v]) { gs.pedalHeld[(size_t) v] = false; gs.voices[(size_t) v].gate = false; }
            }
        }
        return;
    }
    if (e.type == MidiEvent::Pressure)
    {
        if (e.note < 0) controls.pressure = std::clamp (e.value, 0.0f, 1.0f);
        else
            for (auto& g : plan.groups)
                for (auto& v : g.state->voices)
                    if (v.gate && v.note == e.note) v.pressure = std::clamp (e.value, 0.0f, 1.0f);
        return;
    }

    for (int gi = 0; gi < (int) plan.groups.size(); ++gi)
    {
        auto& g = plan.groups[(size_t) gi];
        if (e.type == MidiEvent::AllOff)
        {
            for (auto& v : g.state->voices) v.gate = false;
            g.state->heldCount = 0;
            g.state->heardOn.fill (0);
            g.state->pedalHeld.fill (false);
            g.state->releaseLate.fill (false);
            if (g.shared->kind->takesKeys && ! g.shared->modules.empty()) g.shared->modules[0]->keyInput (-1, 0.0f);
            continue;
        }
        // MIDI plays the Notes In boxes; a sequencer plays its own notes; an
        // arpeggiator hears the keys and plays its own notes from them.
        const auto& kind = *g.shared->kind;
        const bool arp = kind.takesKeys;
        if (kind.id != "notes_in" && ! arp) continue;
        const int channel = (int) groupValue (plan, gi, "channel", 0.0f);
        // (A key it heard go down goes up here too, whatever CHANNEL says by then.)
        const bool isOn = e.type == MidiEvent::NoteOn && e.value > 0.0f;
        auto& heard = g.state->heardOn[(size_t) std::clamp (e.note, 0, 127)];
        const auto bit = channelBit (e.channel);
        if (channel != 0 && channel != e.channel && (isOn || (heard & bit) == 0)) continue;
        // KEY LOW / HIGH: two Notes In boxes with different ranges split the keyboard.
        const int lo = (int) groupValue (plan, gi, "low", 0.0f);
        const int hi = (int) groupValue (plan, gi, "high", 127.0f);
        if (isOn && (e.note < lo || e.note > hi)) continue;
        heard = isOn ? heard | bit : heard & ~bit;
        if (arp)
        {
            if (! g.shared->modules.empty())
                g.shared->modules[0]->keyInput (e.note, e.type == MidiEvent::NoteOn ? e.value : 0.0f);
            continue;
        }
        if (e.type == MidiEvent::NoteOn && e.value > 0.0f) startNote (plan, gi, e.note, e.value);
        else releaseNote (plan, gi, e.note);
    }
}

// GLIDE: each voice's pitch eases toward its note (once per step).
void Engine::advanceGlide (Plan& plan, int n)
{
    for (int gi = 0; gi < (int) plan.groups.size(); ++gi)
    {
        const float glide = groupValue (plan, gi, "glide", 0.0f);
        auto& gs = *plan.groups[(size_t) gi].state;
        const double k = glide > 0.0005f ? 1.0 - std::exp (-(double) n / (glide * sampleRate)) : 1.0;
        for (int v = 0; v < maxVoices; ++v)
        {
            auto& voice = gs.voices[(size_t) v];
            if (! gs.active[(size_t) v] || voice.note < 0) continue;
            const double target = noteHz (voice.note);
            auto& hz = gs.glideHz[(size_t) v];
            if (hz == target) continue;
            hz += (target - hz) * k;
            if (std::abs (hz - target) < target * 1.0e-6) hz = target;
            voice.hz = bentHz (plan, gi, hz);
        }
    }
}

// The sequencers' notes for this step (at its start).
void Engine::generateNotes (Plan& plan, int n)
{
    for (int gi = 0; gi < (int) plan.groups.size(); ++gi)
    {
        auto& g = plan.groups[(size_t) gi];
        if (g.dying || g.shared->kind->id == "notes_in") continue;
        float values[maxParams] {};
        const auto& kind = *g.shared->kind;
        // (SCENES reach the note boxes too: a scene can hold another pattern, the timeline chains them into a song.)
        for (size_t p = 0; p < kind.params.size(); ++p) values[p] = knobValue (plan, g.box, (int) p);
        NoteGenArgs a;
        a.n = n;
        a.sampleRate = sampleRate;
        a.bpm = hostBpm;
        a.beat = beat;
        a.playing = hostPlaying;
        a.params = values;
        a.controls = &controls;
        // Inputs (CV to Notes): the cables' last values from the step before.
        float inputs[maxPorts] {}, peaks[maxPorts] {};
        bool connected[maxPorts] {};
        if (! kind.inputs.empty() && lastStepLength > 0)
            for (int ci : plan.boxes[(size_t) g.box].in)
            {
                const auto& pc = plan.cables[(size_t) ci];
                if (pc.toPort < 0 || pc.toPort >= maxPorts || pc.fromType == PortType::Notes) continue;
                const auto& from = plan.boxes[(size_t) pc.from];
                int sv = 0;
                if (from.perNote && from.group >= 0) sv = std::max (0, plan.groups[(size_t) from.group].state->newest);
                const float* src = pc.fromType == PortType::Audio ? from.shared->audioOut (sv, pc.fromPort, 0) : from.shared->modOut (sv, pc.fromPort);
                const float amount = pc.g1 * pc.d1;
                float peak = src[0] * amount;
                for (int i = 1; i < lastStepLength; ++i) peak = std::max (peak, src[i] * amount);
                inputs[pc.toPort] += src[lastStepLength - 1] * amount;
                peaks[pc.toPort] = connected[pc.toPort] ? std::max (peaks[pc.toPort], peak) : peak;
                connected[pc.toPort] = true;
            }
        a.inputs = inputs;
        a.peaks = peaks;
        a.connected = connected;
        NoteEvent ev[160];
        const int count = g.shared->modules[0]->generateNotes (a, ev, 160);
        for (int k = 0; k < count; ++k)
        {
            if (ev[k].velocity > 0.0f) startNote (plan, gi, ev[k].note, ev[k].velocity);
            else releaseNote (plan, gi, ev[k].note);
        }
    }
}

// MIDI OUT boxes: the notes of the voice group cabled in, as MIDI.
void Engine::sendMidi (Plan& plan, int offset)
{
    for (int bi = 0; bi < (int) plan.boxes.size(); ++bi)
    {
        auto& box = plan.boxes[(size_t) bi];
        if (! box.isMidiOut) continue;
        auto& s = *box.shared;
        auto push = [&] (MidiEvent::Type type, int channel, int note, float value)
        {
            if (midiOutCount >= midiOutMax) return false;
            MidiEvent m;
            m.sample = offset;
            m.type = type;
            m.channel = channel;
            m.note = note;
            m.value = value;
            midiOutBuf[midiOutCount++] = m;
            return true;
        };
        const auto& kind = *s.kind;
        const int channel = std::clamp ((int) knobValue (plan, bi, kind.paramIndex ("channel")), 1, 16);
        const bool fed = ! box.dying && box.connected[0] && box.group >= 0;
        const GroupState* gs = fed ? plan.groups[(size_t) box.group].state : nullptr;
        // All NoteOffs first, then the NoteOns: a voice taking a pitch another voice just released
        // must not have its new note ended by that release.
        for (int pass = 0; pass < 2; ++pass)
            for (int v = 0; v < maxVoices; ++v)
            {
                int& sent = s.midiSent[(size_t) v];
                const NoteInfo* voice = gs != nullptr ? &gs->voices[(size_t) v] : nullptr;
                if (pass == 0)
                {
                    const bool restart = voice != nullptr && voice->started && voice->gate;
                    const bool keep = voice != nullptr && voice->gate && voice->note == sent && channel == s.midiChannel;
                    // (A dropped event leaves `sent` as it was: tried again next step.)
                    if (sent >= 0 && (restart || ! keep))
                        if (push (MidiEvent::NoteOff, s.midiChannel, sent, 0.0f)) sent = -1;
                }
                // Legato and mono change a held voice's note without a restart: a held voice with nothing sent gets its note on.
                else if (voice != nullptr && voice->gate && sent < 0)
                    if (push (MidiEvent::NoteOn, channel, voice->note, std::max (voice->velocity, 1.0f / 127.0f))) sent = voice->note;
            }
        s.midiChannel = channel;
    }
}

void Engine::reduceCable (Plan& plan, int ci, int n)
{
    auto& pc = plan.cables[(size_t) ci];
    pc.reduced = true;
    auto& src = *plan.boxes[(size_t) pc.from].shared;
    const auto& gs = *plan.groups[(size_t) plan.boxes[(size_t) pc.from].group].state;
    float* outL = plan.cableScratch.data() + (size_t) ci * 2 * maxChunk;
    float* outR = outL + maxChunk;
    std::fill_n (outL, 2 * maxChunk, 0.0f);
    const bool audio = pc.fromType == PortType::Audio;

    auto chan = [&] (int v, int ch) -> const float*
    {
        return audio ? src.audioOut (v, pc.fromPort, ch) : src.modOut (v, pc.fromPort);
    };

    if (pc.transfer == Transfer::ReduceSum)
    {
        for (int k = 0; k < gs.activeCount; ++k)
        {
            const int v = gs.activeList[k];
            const float* l = chan (v, 0);
            const float* r = chan (v, 1);
            for (int i = 0; i < n; ++i) { outL[i] += l[i]; outR[i] += r[i]; }
        }
        return;
    }

    // The menu: one value out of all the voices' (mono).
    if (gs.activeCount == 0) return;
    switch (pc.reduce)
    {
        case Reduce::Newest:
        {
            const float* l = chan (gs.newestActive, 0);
            const float* r = chan (gs.newestActive, 1);
            for (int i = 0; i < n; ++i) outL[i] = 0.5f * (l[i] + r[i]);
            break;
        }
        case Reduce::Loudest:
            for (int k = 0; k < gs.activeCount; ++k)
            {
                const int v = gs.activeList[k];
                const float* l = chan (v, 0);
                const float* r = chan (v, 1);
                for (int i = 0; i < n; ++i)
                {
                    const float x = 0.5f * (l[i] + r[i]);
                    if (k == 0 || std::abs (x) > std::abs (outL[i])) outL[i] = x;
                }
            }
            break;
        case Reduce::Average:
        {
            const float scale = 1.0f / (float) gs.activeCount;
            for (int k = 0; k < gs.activeCount; ++k)
            {
                const int v = gs.activeList[k];
                const float* l = chan (v, 0);
                const float* r = chan (v, 1);
                for (int i = 0; i < n; ++i) outL[i] += 0.5f * (l[i] + r[i]) * scale;
            }
            break;
        }
    }
    std::copy_n (outL, n, outR);
}

void Engine::runBox (Plan& plan, int bi, int n)
{
    auto& box = plan.boxes[(size_t) bi];
    auto& s = *box.shared;
    const auto& kind = *s.kind;
    const int numIn = (int) kind.inputs.size();
    const int numOut = (int) kind.outputs.size();
    const int numParams = (int) kind.params.size();

    // Knobs: glide toward the set value, in the knob's own feel.
    float paramStart[maxParams];
    const float* curve[maxParams];
    const float k = 1.0f - std::exp (-(float) n / (smoothSeconds * (float) sampleRate));
    for (int p = 0; p < numParams; ++p)
    {
        const auto& def = kind.params[(size_t) p];
        auto& memo = s.memo[(size_t) p];
        if (const float target = knobValue (plan, bi, p); memo.target != target)
        {
            memo.target = target;
            memo.targetNorm = def.normalise (target);
        }
        float targetNorm = memo.targetNorm;
        if (plan.drift && box.driftable[p] && ! box.modded[p] && (size_t) p < s.driftNow.size())
        {
            // A slow wander: glide toward a random place within DRIFT AMOUNT, then pick another.
            auto& now = s.driftNow[(size_t) p];
            auto& to = s.driftTo[(size_t) p];
            const float kd = 1.0f - std::exp (-6.2831853f * plan.driftRate * (float) n / (float) sampleRate);
            now += (to - now) * kd;
            if (std::abs (to - now) < 0.1f * plan.driftAmount + 1.0e-4f)
            {
                s.driftSeed = s.driftSeed * 1664525u + 1013904223u;
                to = ((float) (s.driftSeed >> 8) / 16777216.0f * 2.0f - 1.0f) * plan.driftAmount;
            }
            targetNorm = std::clamp (targetNorm + now, 0.0f, 1.0f);
        }
        // Choices and toggles jump (no steps in between).
        const bool glides = def.kind == ParamKind::Continuous;
        const float s0 = glides ? s.smooth[(size_t) p] : targetNorm;
        float s1 = glides ? s0 + (targetNorm - s0) * k : targetNorm;
        if (std::abs (s1 - targetNorm) < 1.0e-5f) s1 = targetNorm;
        s.smooth[(size_t) p] = s1;
        if (s1 == s0 && ! box.modded[p])
        {
            if (memo.norm != s1)
            {
                memo.norm = s1;
                memo.value = def.denormalise (s1);
            }
            paramStart[p] = memo.value;
            curve[p] = nullptr;
            continue;
        }
        float* base = plan.base.data() + p * maxChunk;
        for (int i = 0; i < n; ++i) base[i] = s0 + (s1 - s0) * (float) (i + 1) / (float) n;
        paramStart[p] = def.denormalise (base[0]);
        curve[p] = nullptr;
        if (s1 != s0 && ! box.modded[p])
        {
            float* c = plan.curves.data() + p * maxChunk;
            for (int i = 0; i < n; ++i) c[i] = def.denormalise (base[i]);
            curve[p] = c;
        }
    }

    for (int ci : box.in)
    {
        const auto& pc = plan.cables[(size_t) ci];
        if (! pc.reduced && ! pc.silent() && (pc.transfer == Transfer::ReduceSum || pc.transfer == Transfer::ReduceMenu))
            reduceCable (plan, ci, n);
    }

    const float* audioCh[maxPorts][2];
    const float* const* audioInPorts[maxPorts];
    const float* modIn[maxPorts];
    const NoteInfo* notes[maxPorts];
    float* outCh[maxPorts][2];
    float* const* audioOutPorts[maxPorts];
    float* modOutPorts[maxPorts];

    GroupState* gs = box.group >= 0 ? plan.groups[(size_t) box.group].state : nullptr;
    int single = 0;
    const int* list = box.perNote ? gs->activeList : &single;
    const int count = box.perNote ? gs->activeCount : 1;

    for (int k2 = 0; k2 < count; ++k2)
    {
        const int v = list[k2];

        // Inputs.
        for (int p = 0; p < numIn; ++p)
        {
            notes[p] = nullptr;
            const auto type = kind.inputs[(size_t) p].type;
            if (! box.connected[p] || type == PortType::Notes)
            {
                audioCh[p][0] = audioCh[p][1] = plan.zero.data();
                modIn[p] = plan.zero.data();
            }
            else if (type == PortType::Audio)
            {
                float* l = plan.inAudio.data() + p * 2 * maxChunk;
                std::fill_n (l, 2 * maxChunk, 0.0f);
                audioCh[p][0] = l; audioCh[p][1] = l + maxChunk;
                modIn[p] = plan.zero.data();
            }
            else
            {
                float* m = plan.inMod.data() + p * maxChunk;
                std::fill_n (m, maxChunk, 0.0f);
                modIn[p] = m;
                audioCh[p][0] = audioCh[p][1] = plan.zero.data();
            }
            audioInPorts[p] = audioCh[p];
        }

        for (int p = 0; p < numParams; ++p)
            if (box.modded[p])
                std::copy_n (plan.base.data() + p * maxChunk, n, plan.curves.data() + p * maxChunk);

        for (int ci : box.in)
        {
            const auto& pc = plan.cables[(size_t) ci];
            if (pc.transfer == Transfer::NotesSame || pc.transfer == Transfer::NotesNewest)
            {
                const auto& from = plan.boxes[(size_t) pc.from];
                const auto& fg = *plan.groups[(size_t) from.group].state;
                if (pc.transfer == Transfer::NotesSame) notes[pc.toPort] = &fg.voices[(size_t) v];
                else notes[pc.toPort] = fg.newest >= 0 ? &fg.voices[(size_t) fg.newest] : nullptr;
                continue;
            }
            if (pc.silent()) continue;

            auto& src = *plan.boxes[(size_t) pc.from].shared;
            const float* sl;
            const float* sr;
            if (pc.transfer == Transfer::ReduceSum || pc.transfer == Transfer::ReduceMenu)
            {
                sl = plan.cableScratch.data() + (size_t) ci * 2 * maxChunk;
                sr = sl + maxChunk;
            }
            else
            {
                const int sv = pc.transfer == Transfer::SameVoice ? v : 0;
                if (pc.fromType == PortType::Audio) { sl = src.audioOut (sv, pc.fromPort, 0); sr = src.audioOut (sv, pc.fromPort, 1); }
                else sl = sr = src.modOut (sv, pc.fromPort);
            }

            if (pc.tools != nullptr)
            {
                // CABLE TOOLS: voice to voice, each voice's own memory; else the
                // wire runs once a step (on the first voice) into its scratch.
                const bool own = pc.transfer == Transfer::SameVoice;
                float* tl = own ? plan.toolScratch.data() : plan.cableScratch.data() + (size_t) ci * 2 * maxChunk;
                float* tr = tl + maxChunk;
                if (own || k2 == 0)
                {
                    const int slot = own ? v : 0;
                    if (pc.toolsStereo)
                    {
                        runCableTools (pc.ends.tools, *pc.tools, slot, 0, false, sl, tl, n, sampleRate);
                        runCableTools (pc.ends.tools, *pc.tools, slot, 1, true, sr, tr, n, sampleRate);
                    }
                    else
                    {
                        // Mono: the mix of both sides (a mod signal is the same on both).
                        if (sl != sr) for (int i = 0; i < n; ++i) tr[i] = 0.5f * (sl[i] + sr[i]);
                        runCableTools (pc.ends.tools, *pc.tools, slot, 0, true, sl != sr ? tr : sl, tl, n, sampleRate);
                        std::copy_n (tl, n, tr);
                    }
                }
                sl = tl;
                sr = tr;
            }

            const float a0 = pc.g0 * pc.d0, a1 = pc.g1 * pc.d1;
            const float step = (a1 - a0) / (float) n;
            const bool guard = pc.feedback;
            if (pc.toParam >= 0)
            {
                float* c = plan.curves.data() + pc.toParam * maxChunk;
                for (int i = 0; i < n; ++i)
                {
                    float x = 0.5f * (sl[i] + sr[i]);
                    if (guard) x = loopGuard (x);
                    c[i] += x * (a0 + step * (float) (i + 1));
                }
            }
            else if (pc.toType == PortType::Audio)
            {
                float* l = plan.inAudio.data() + pc.toPort * 2 * maxChunk;
                float* r = l + maxChunk;
                for (int i = 0; i < n; ++i)
                {
                    const float g = a0 + step * (float) (i + 1);
                    l[i] += (guard ? loopGuard (sl[i]) : sl[i]) * g;
                    r[i] += (guard ? loopGuard (sr[i]) : sr[i]) * g;
                }
            }
            else
            {
                float* m = plan.inMod.data() + pc.toPort * maxChunk;
                for (int i = 0; i < n; ++i)
                {
                    float x = 0.5f * (sl[i] + sr[i]);
                    if (guard) x = loopGuard (x);
                    m[i] += x * (a0 + step * (float) (i + 1));
                }
            }
        }

        for (int p = 0; p < numParams; ++p)
            if (box.modded[p])
            {
                const auto& def = kind.params[(size_t) p];
                float* c = plan.curves.data() + p * maxChunk;
                for (int i = 0; i < n; ++i) c[i] = def.denormalise (c[i]);
                curve[p] = c;
                paramStart[p] = c[0];
            }

        for (int p = 0; p < numOut; ++p)
        {
            if (kind.outputs[(size_t) p].type == PortType::Audio)
            {
                outCh[p][0] = s.audioOut (v, p, 0);
                outCh[p][1] = s.audioOut (v, p, 1);
                modOutPorts[p] = nullptr;
            }
            else
            {
                outCh[p][0] = outCh[p][1] = nullptr;
                modOutPorts[p] = s.modOut (v, p);
            }
            audioOutPorts[p] = outCh[p];
        }

        NoteInfo* voiceNote = nullptr;
        if (gs != nullptr)
        {
            if (box.perNote) voiceNote = &gs->voices[(size_t) v];
            else if (gs->newest >= 0) voiceNote = &gs->voices[(size_t) gs->newest];
        }

        ProcessArgs args;
        args.n = n;
        args.sampleRate = sampleRate;
        args.voice = box.perNote ? v : -1;
        args.voiceNote = voiceNote;
        args.audioIn = audioInPorts;
        args.modIn = modIn;
        args.connected = box.connected;
        args.notesIn = notes;
        args.audioOut = audioOutPorts;
        args.modOut = modOutPorts;
        args.paramStart = paramStart;
        args.paramCurve = curve;
        args.bpm = hostBpm;
        args.beat = beat;
        args.playing = hostPlaying;
        args.macros = macroSnapshot;
        args.controls = &controls;
        args.keys = stepKeys;
        args.numKeys = numStepKeys;
        for (int c = 0; c < 2; ++c) args.hostIn[c] = hostInput[c] != nullptr ? hostInput[c] + stepOffset : nullptr;
        s.swap.look (v, paramStart, args, s.lastN);
        for (int p = 0; p < numIn; ++p)
            if (box.connected[p] && kind.inputs[(size_t) p].type == PortType::Audio)
                for (int c = 0; c < 2; ++c)
                    s.swap.fadeInput (v, plan.inAudio.data() + (p * 2 + c) * maxChunk, n);
        s.modules[(size_t) v]->process (args);
        // A non-finite output would poison the boxes downstream for good: zero it here.
        for (int p = 0; p < numOut; ++p)
        {
            const bool audio = kind.outputs[(size_t) p].type == PortType::Audio;
            for (int c = 0; c < (audio ? 2 : 1); ++c)
            {
                float* o = audio ? outCh[p][c] : modOutPorts[p];
                for (int i = 0; i < n; ++i)
                    if (! std::isfinite (o[i])) o[i] = 0.0f;
            }
        }
        s.swap.fade (v, args);
        if (s.firstModOut >= 0) s.shownMod[v].store (modOutPorts[s.firstModOut][n - 1], std::memory_order_relaxed);
        if (box.perNote && gs != nullptr && gs->newest == v) s.shownVoice.store (v, std::memory_order_relaxed);
    }
    s.lastN = n;
}

// SCENES: this step's two scenes and the morph between them.
void Engine::placeScenes (Plan& plan)
{
    const int last = plan.numScenes - 1;
    const auto& ctl = plan.sceneControl;
    if (ctl.source == SceneControl::byMacro)
    {
        const float pos = std::clamp (macroSnapshot[std::clamp (ctl.macro, 0, 15)], 0.0f, 1.0f) * (float) last;
        plan.sceneA = std::min ((int) pos, last);
        plan.sceneB = std::min (plan.sceneA + 1, last);
        plan.sceneF = pos - (float) plan.sceneA;
        return;
    }
    if (ctl.steps.empty() || plan.timelineBeats <= 0.0) { plan.sceneA = plan.sceneB = 0; plan.sceneF = 0.0f; return; }
    double t = std::max (0.0, beat);
    t = ctl.loop ? std::fmod (t, plan.timelineBeats) : std::min (t, plan.timelineBeats - 1.0e-9);
    const int count = (int) ctl.steps.size();
    for (int k = 0; k < count; ++k)
    {
        const double len = std::max (0.0f, ctl.steps[(size_t) k].bars) * 4.0;
        if (t < len || k == count - 1)
        {
            const auto& st = ctl.steps[(size_t) k];
            plan.sceneA = st.scene;
            const bool hasNext = ctl.loop || k + 1 < count;
            plan.sceneB = st.glide && hasNext ? ctl.steps[(size_t) ((k + 1) % count)].scene : st.scene;
            plan.sceneF = st.glide && hasNext && len > 0.0 ? (float) std::clamp (t / len, 0.0, 1.0) : 0.0f;
            return;
        }
        t -= len;
    }
}

void Engine::runStep (Plan& plan, int n, float* const* out, int offset)
{
    stepOffset = offset;
    const float fadeStep = (float) n / (float) fadeSamples;
    const float depthK = 1.0f - std::exp (-(float) n / (float) fadeSamples);
    for (auto& pc : plan.cables)
    {
        pc.g0 = pc.state->gain.load (std::memory_order_relaxed);
        pc.g1 = towards (pc.g0, pc.target, fadeStep);
        pc.d0 = pc.state->depthNow;
        const float depth = pc.sceneDepth.empty() ? pc.depth
                            : pc.sceneDepth[(size_t) plan.sceneA] + (pc.sceneDepth[(size_t) plan.sceneB] - pc.sceneDepth[(size_t) plan.sceneA]) * plan.sceneF;
        pc.d1 = pc.d0 + (depth - pc.d0) * depthK;
        if (std::abs (pc.d1 - depth) < 1.0e-5f) pc.d1 = depth;
        pc.reduced = false;
    }

    generateNotes (plan, n);
    advanceGlide (plan, n);

    int sounding = 0;
    for (auto& g : plan.groups)
    {
        auto& gs = *g.state;
        gs.activeCount = 0;
        gs.newestActive = -1;
        uint64_t newestOrder = 0;
        for (int v = 0; v < maxVoices; ++v)
            if (gs.active[(size_t) v])
            {
                gs.activeList[gs.activeCount++] = v;
                if (gs.order[(size_t) v] >= newestOrder) { newestOrder = gs.order[(size_t) v]; gs.newestActive = v; }
            }
        sounding += gs.activeCount;
    }

    for (int b = 0; b < (int) plan.boxes.size(); ++b)
    {
        auto& box = plan.boxes[(size_t) b];
        if (box.dying)
        {
            // A dropped box runs only while something of it still sounds.
            bool needed = box.isOut && box.shared->fade.load (std::memory_order_relaxed) > 0.0f;
            for (int ci : box.out) needed = needed || ! plan.cables[(size_t) ci].silent();
            if (! needed) continue;
        }
        runBox (plan, b, n);
    }
    if (midiOutMax > 0) sendMidi (plan, offset);
    // A key up in the step its note began: the note was heard for this step, now it ends.
    for (auto& g : plan.groups)
        for (int v = 0; v < maxVoices; ++v)
            if (g.state->releaseLate[(size_t) v]) { g.state->releaseLate[(size_t) v] = false; g.state->voices[(size_t) v].gate = false; }

    // The outs: every Out box into its pair (OUT 2-8, or the main out when
    // the host gave no such pair), each fading in or out.
    for (int bi = 0; bi < (int) plan.boxes.size(); ++bi)
    {
        auto& box = plan.boxes[(size_t) bi];
        if (! box.isOut) continue;
        auto& s = *box.shared;
        const float f0 = s.fade.load (std::memory_order_relaxed);
        const float f1 = towards (f0, box.fadeTarget, fadeStep);
        s.fade.store (f1, std::memory_order_relaxed);
        if (f0 == 0.0f && f1 == 0.0f) continue;
        const float* l = s.audioOut (0, 0, 0);
        const float* r = s.audioOut (0, 0, 1);
        const int busIndex = s.kind->paramIndex ("bus");
        const int bus = busIndex >= 0 ? (int) knobValue (plan, bi, busIndex) : 0;
        const int pair = 2 * bus + 1 < numOutChannels ? 2 * bus : 0;
        for (int i = 0; i < n; ++i)
        {
            const float g = f0 + (f1 - f0) * (float) (i + 1) / (float) n;
            out[pair][offset + i] += l[i] * g;
            out[pair + 1][offset + i] += r[i] * g;
        }
    }
    for (int c = 0; c < numOutChannels; ++c)
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (out[c][offset + i])) out[c][offset + i] = 0.0f;

    // The ceiling: nothing over 0 dBFS leaves the plugin, whatever the knobs do. A pair is turned down only while it
    // is over (at once, and back up over 100 ms), so a patch that stays under is bit for bit as it was.
    const float hold = std::exp (-1.0f / (0.1f * (float) sampleRate));
    for (int c = 0; c + 1 < numOutChannels; c += 2)
    {
        float& over = overshoot[std::min ((size_t) c / 2, overshoot.size() - 1)];
        float* l = out[c] + offset;
        float* r = out[c + 1] + offset;
        for (int i = 0; i < n; ++i)
        {
            over = std::max ({ 1.0f, std::abs (l[i]), std::abs (r[i]), 1.0f + (over - 1.0f) * hold });
            if (over > 1.0f)
            {
                l[i] = std::clamp (l[i] / over, -1.0f, 1.0f);
                r[i] = std::clamp (r[i] / over, -1.0f, 1.0f);
            }
        }
        if (over < 1.0f + 1.0e-5f) over = 1.0f;
    }

    for (auto& pc : plan.cables)
    {
        pc.state->gain.store (pc.g1, std::memory_order_relaxed);
        pc.state->depthNow = pc.d1;
    }

    // Voices end when the key is up and every envelope of the group is done
    // (a group without envelopes ends with the key). A looping sample or a
    // ringing string never says it is done, so a released voice that has gone
    // silent ends too (ilanaSynth's rule: under -110 dB; a little longer here,
    // for a slow tremolo). Not while its envelope still moves a ONCE box.
    auto voiceSilent = [&plan, n] (const PlanGroup& g, int v)
    {
        for (int b : g.modHolders)
            if (plan.boxes[(size_t) b].shared->modules[(size_t) v]->voiceActive()) return false;
        for (int ci : g.audioOuts)
        {
            const auto& pc = plan.cables[(size_t) ci];
            for (int ch = 0; ch < 2; ++ch)
            {
                const float* x = plan.boxes[(size_t) pc.from].shared->audioOut (v, pc.fromPort, ch);
                for (int i = 0; i < n; ++i)
                    if (std::abs (x[i]) > silenceLevel) return false;
            }
        }
        return true;
    };
    for (auto& g : plan.groups)
    {
        auto& gs = *g.state;
        for (int v = 0; v < maxVoices; ++v)
        {
            auto& voice = gs.voices[(size_t) v];
            voice.started = false;
            if (! gs.active[(size_t) v] || voice.gate) { gs.silentFor[(size_t) v] = 0; continue; }
            bool still = false;
            for (int b : g.holders)
                still = still || plan.boxes[(size_t) b].shared->modules[(size_t) v]->voiceActive();
            if (still && ! g.audioOuts.empty())
            {
                auto& silent = gs.silentFor[(size_t) v];
                silent = voiceSilent (g, v) ? silent + n : 0;
                still = silent < (int) (sampleRate * (g.remembers ? rememberedSilenceSeconds : silenceSeconds));
            }
            gs.active[(size_t) v] = still;
        }
    }
    activeVoiceCount.store (sounding, std::memory_order_relaxed);
    lastStepLength = n;
}
} // namespace ilm
