// ilanaModule step 2: split blocks. See Split.h.
#include "Split.h"

#include "Jit.h"
#include "../Module.h"

#include "dsp/FmAlgorithms.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <set>

namespace ilm
{
// ----------------------------------------------------------------- helpers
namespace
{
std::string num (double v)
{
    if (! std::isfinite (v)) v = 0.0;
    char b[40];
    std::snprintf (b, sizeof (b), "%.17g", v);
    std::string s (b);
    if (s.find_first_of (".eEn") == std::string::npos) s += ".0";
    if (s[0] == '-') s = "(" + s + ")";
    return s;
}

std::string clampExpr (const std::string& x, double lo, double hi)
{
    return "max(" + num (lo) + ", min(" + num (hi) + ", " + x + "))";
}

// A knob's value <-> its normalised travel (ParamDef::normalise / denormalise).
std::string normExpr (const ParamDef& d, const std::string& v)
{
    if (d.max <= d.min) return "0.0";
    const auto c = clampExpr (v, d.min, d.max);
    if (d.logScale && d.min > 0.0f)
        return "(log(" + c + " / " + num (d.min) + ") / " + num (std::log ((double) d.max / d.min)) + ")";
    const auto lin = "((" + c + " - " + num (d.min) + ") / " + num ((double) d.max - d.min) + ")";
    if (d.skew != 1.0f && d.skew > 0.0f) return "pow(" + lin + ", " + num (d.skew) + ")";
    return lin;
}

std::string denormExpr (const ParamDef& d, const std::string& n)
{
    const auto c = clampExpr (n, 0.0, 1.0);
    std::string v;
    if (d.logScale && d.min > 0.0f) v = num (d.min) + " * pow(" + num ((double) d.max / d.min) + ", " + c + ")";
    else if (d.skew != 1.0f && d.skew > 0.0f) v = num (d.min) + " + pow(" + c + ", " + num (1.0 / d.skew) + ") * " + num ((double) d.max - d.min);
    else v = num (d.min) + " + " + c + " * " + num ((double) d.max - d.min);
    if (d.kind != ParamKind::Continuous) v = "floor(" + v + " + 0.5)";
    return clampExpr (v, d.min, d.max);
}

// select(index, {a, b, c}): a when index rounds to 0, b at 1, ...; the last for anything past.
std::string selectN (const std::string& index, const std::vector<std::string>& options)
{
    std::string e = options.back();
    for (int i = (int) options.size() - 2; i >= 0; --i)
        e = "select2(int(" + index + " + 0.5) == " + std::to_string (i) + ", " + e + ", " + options[(size_t) i] + ")";
    return e;
}

std::string mono (const std::vector<std::string>& ch)
{
    return ch.size() >= 2 ? "(0.5 * (" + ch[0] + " + " + ch[1] + "))" : ch[0];
}

ParamDef pknob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {}, bool log = false)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit); p.logScale = log;
    return p;
}

ParamDef psteps (std::string id, std::string name, int from, int to, int def)
{
    ParamDef p = pknob (std::move (id), std::move (name), (float) from, (float) to, (float) def);
    p.kind = ParamKind::Choice;
    for (int v = from; v <= to; ++v) p.choices.push_back (std::to_string (v));
    return p;
}

// --------------------------------------------------------- the block's code
struct BlockProgram
{
    std::shared_ptr<jit::Program> jit;
    enum class InKind { AudioL, AudioR, Mod, Knob, Freq }; // Freq: the note's pitch in Hz, in double
    struct In { InKind kind; int index; };    // port or param index of the block kind
    std::vector<In> inputs;                   // the Faust program's inputs, in order
    struct Out { int port; int ch; bool audio; };
    std::vector<Out> outputs;                 // its outputs, in order
    std::vector<int> sliders;                 // params set as controls ("k<p>")
    int notesPort = -1;
    bool keySync = false;                     // PER NOTE: clear at each new note (a part asked)
};

std::mutex& registryLock()
{
    static std::mutex m;
    return m;
}
std::map<const KindDef*, std::weak_ptr<BlockProgram>>& registry()
{
    static std::map<const KindDef*, std::weak_ptr<BlockProgram>> r;
    return r;
}

// --------------------------------------------------- one running copy
class CompiledModule final : public Module
{
public:
    explicit CompiledModule (std::shared_ptr<BlockProgram> p) : prog (std::move (p))
    {
        if (prog->jit != nullptr) cur = prog->jit->make();
    }
    ~CompiledModule() override
    {
        if (prog->jit != nullptr) prog->jit->detach (&slot);
    }

    void prepare (double sr) override
    {
        sampleRate = sr;
        slot.sampleRate.store ((int) std::lround (sr));
        if (cur != nullptr) { cur->init ((int) std::lround (sr)); bind (cur.get(), zones); }
        fadeFrom.reset();
        fadeLeft = 0;
        constants.assign ((size_t) std::max<size_t> (1, prog->inputs.size()) * maxChunk, 0.0f);
        temp.assign ((size_t) std::max<size_t> (1, prog->outputs.size()) * maxChunk, 0.0f);
        if (prog->jit != nullptr && ! attached && ! (cur != nullptr && cur->native()))
        {
            prog->jit->attach (&slot);
            attached = true;
        }
    }

    void reset() override
    {
        if (cur != nullptr) cur->clear();
    }

    void process (const ProcessArgs& a) override
    {
        const int numOut = (int) prog->outputs.size();
        // Outputs to silence first (a block that didn't compile stays silent).
        for (auto& o : prog->outputs)
        {
            float* dst = o.audio ? a.audioOut[o.port][o.ch] : a.modOut[o.port];
            std::fill_n (dst, a.n, 0.0f);
        }
        const NoteInfo* note = a.voiceNote;
        if (prog->notesPort >= 0 && a.connected[prog->notesPort] && a.notesIn[prog->notesPort] != nullptr)
            note = a.notesIn[prog->notesPort];
        const bool started = a.voice >= 0 && note != nullptr && note->started; // a new note in this voice

        // The native build arrived: swap (at a note start at once, else fading).
        if (Instance* inc = slot.incoming.load (std::memory_order_acquire);
            inc != nullptr && fadeLeft == 0 && slot.outgoing.load (std::memory_order_acquire) == nullptr)
        {
            slot.incoming.store (nullptr, std::memory_order_release);
            std::unique_ptr<Instance> next (inc);
            Zones nextZones;
            bind (next.get(), nextZones);
            if (started || cur == nullptr) slot.outgoing.store (cur.release(), std::memory_order_release);
            else
            {
                fadeFrom = std::move (cur);
                fadeZones = zones;
                fadeLeft = fadeLength;
            }
            zones = nextZones;
            cur = std::move (next);
        }
        if (cur == nullptr) return;
        if (started && prog->keySync) cur->clear();

        auto setZones = [&] (Zones& z)
        {
            for (size_t i = 0; i < prog->sliders.size(); ++i)
                if (z.knobs[i] != nullptr) *z.knobs[i] = a.param (prog->sliders[i]);

            if (z.gate != nullptr) *z.gate = note != nullptr && note->gate ? 1.0f : 0.0f;
            if (z.vel != nullptr) *z.vel = note != nullptr ? note->velocity : 0.0f;
        };

        float* ins[256];
        const int numIn = std::min ((int) prog->inputs.size(), 256);
        for (int i = 0; i < numIn; ++i)
        {
            const auto& in = prog->inputs[(size_t) i];
            switch (in.kind)
            {
                case BlockProgram::InKind::AudioL: ins[i] = const_cast<float*> (a.audioIn[in.index][0]); break;
                case BlockProgram::InKind::AudioR: ins[i] = const_cast<float*> (a.audioIn[in.index][1]); break;
                case BlockProgram::InKind::Mod:    ins[i] = const_cast<float*> (a.modIn[in.index]); break;
                case BlockProgram::InKind::Freq: ins[i] = nullptr; break;
                case BlockProgram::InKind::Knob:
                    if (a.paramMoving (in.index)) ins[i] = const_cast<float*> (a.paramCurve[in.index]);
                    else
                    {
                        float* c = constants.data() + (size_t) i * maxChunk;
                        std::fill_n (c, a.n, a.param (in.index));
                        ins[i] = c;
                    }
                    break;
            }
        }
        float* outs[256];
        for (int o = 0; o < numOut && o < 256; ++o)
        {
            const auto& d = prog->outputs[(size_t) o];
            outs[o] = d.audio ? a.audioOut[d.port][d.ch] : a.modOut[d.port];
        }
        const double hz = note != nullptr && note->note >= 0 ? note->hz : 130.8128;
        auto setFreq = [&] (Instance* inst)
        {
            for (int i = 0; i < numIn; ++i)
                if (prog->inputs[(size_t) i].kind == BlockProgram::InKind::Freq)
                    if (double* d = inst->doubleInput (i)) std::fill_n (d, a.n, hz);
        };
        setZones (zones);
        setFreq (cur.get());
        cur->compute (a.n, ins, outs);

        if (fadeFrom != nullptr)
        {
            float* old[256];
            for (int o = 0; o < numOut && o < 256; ++o) old[o] = temp.data() + (size_t) o * maxChunk;
            setZones (fadeZones);
            setFreq (fadeFrom.get());
            fadeFrom->compute (a.n, ins, old);
            for (int o = 0; o < numOut && o < 256; ++o)
                for (int i = 0; i < a.n; ++i)
                {
                    const float t = (float) std::max (0, fadeLeft - i) / (float) fadeLength; // old's share
                    outs[o][i] = outs[o][i] * (1.0f - t) + old[o][i] * t;
                }
            fadeLeft = std::max (0, fadeLeft - a.n);
            if (fadeLeft == 0) slot.outgoing.store (fadeFrom.release(), std::memory_order_release);
        }
    }

private:
    using Instance = jit::Instance;
    struct Zones
    {
        float* knobs[maxParams] {};
        float* gate = nullptr;
        float* vel = nullptr;
    };
    void bind (Instance* inst, Zones& z)
    {
        for (size_t i = 0; i < prog->sliders.size() && i < (size_t) maxParams; ++i)
            z.knobs[i] = inst->zone ("k" + std::to_string (prog->sliders[i]));
        z.gate = inst->zone ("ngate");
        z.vel = inst->zone ("nvel");
    }

    static constexpr int fadeLength = 512;
    std::shared_ptr<BlockProgram> prog;
    std::unique_ptr<Instance> cur, fadeFrom;
    Zones zones, fadeZones;
    jit::Slot slot;
    bool attached = false;
    int fadeLeft = 0;
    double sampleRate = 48000.0;
    std::vector<float> constants, temp;
};
} // namespace

const std::string& faustPrelude()
{
    static const std::string p = R"FAUST(declare name "ilanaModule split block";
SR = min(192000.0, max(1.0, fconstant(int fSamplingFreq, <math.h>)));
PI = 3.141592653589793;
TWOPI = 6.283185307179586;
wrap(x) = x - floor(x);
ngate = hslider("ngate", 0.0, 0.0, 1.0, 0.0);
nvel = hslider("nvel", 0.0, 0.0, 1.0, 0.0);
)FAUST";
    return p;
}

// ------------------------------------------------------------ the cache
struct SplitKindCache
{
    std::map<std::string, std::shared_ptr<KindDef>> kinds; // by signature
};
SplitKindCache* makeSplitKindCache() { return new SplitKindCache(); }
void freeSplitKindCache (SplitKindCache* c) { delete c; }

int blockIdForGroup (int groupId)
{
    return groupId > 0 ? 1000000000 + groupId : 1500000000 + (-groupId);
}

std::string blockStatus (const KindDef& kind)
{
    std::shared_ptr<BlockProgram> p;
    {
        const std::lock_guard<std::mutex> l (registryLock());
        if (auto it = registry().find (&kind); it != registry().end()) p = it->second.lock();
    }
    if (p == nullptr || p->jit == nullptr) return "";
    if (! p->jit->ok()) return "ERROR: " + p->jit->error();
    return p->jit->native() ? "NATIVE" : "INTERP";
}

// ------------------------------------------------------------- expansion
namespace
{
struct Block
{
    int groupId = 0;
    std::string name;
    std::vector<const ModuleState*> members;
    std::set<int> ids;
};

std::string paramKey (int memberId, const std::string& param) { return std::to_string (memberId) + "." + param; }

// Builds one block: its kind (ports, knobs), its Faust code and the rewiring.
bool buildBlock (const Block& b, const Patch& patch, KindDef& kind, BlockProgram& prog, std::string& code,
                 ModuleState& box, std::string& error)
{
    const int blockId = blockIdForGroup (b.groupId);
    auto inBlock = [&b] (int id) { return b.ids.count (id) != 0; };
    std::map<int, const KindDef*> kindOf;
    for (auto* m : b.members) kindOf[m->id] = findKind (m->kind);

    // Knobs: every member's, then the internal cables' depths.
    std::map<std::pair<int, std::string>, int> knobIndex;
    for (auto* m : b.members)
        for (auto& d : kindOf[m->id]->params)
        {
            ParamDef p = d;
            p.id = paramKey (m->id, d.id);
            p.name = d.name;
            const auto f = m->params.find (d.id);
            box.params[p.id] = f != m->params.end() ? f->second : d.def;
            knobIndex[{ m->id, d.id }] = (int) kind.params.size();
            kind.params.push_back (p);
        }

    // Cables by kind.
    std::vector<const Cable*> internal;
    for (auto& c : patch.cables)
        if (inBlock (c.fromId) && inBlock (c.toId)) internal.push_back (&c);
    std::map<const Cable*, int> depthParam;
    for (size_t j = 0; j < internal.size(); ++j)
    {
        ParamDef p = pknob ("~c" + std::to_string (j), "Cable " + std::to_string (j + 1), -16.0f, 16.0f, 1.0f);
        depthParam[internal[j]] = (int) kind.params.size();
        box.params[p.id] = internal[j]->depth;
        kind.params.push_back (p);
    }
    if (kind.params.size() > (size_t) maxParams)
    {
        error = "split block '" + b.name + "' has too many knobs (" + std::to_string (kind.params.size()) + ", most " + std::to_string (maxParams) + ")";
        return false;
    }

    // Ports crossing the edge.
    int notesFrom = -1;
    std::string notesFromPort;
    std::map<std::pair<int, std::string>, int> boundaryIn, boundaryOut; // (member, port) -> block port
    std::set<int> knobInputs;                                         // params moved from outside
    for (auto& c : patch.cables)
    {
        const bool fromIn = inBlock (c.fromId), toIn = inBlock (c.toId);
        if (fromIn == toIn) continue;
        if (toIn)
        {
            const auto* tk = kindOf[c.toId];
            if (c.toParam())
            {
                const auto it = knobIndex.find ({ c.toId, c.paramId() });
                if (it != knobIndex.end()) knobInputs.insert (it->second);
                continue;
            }
            const int ip = tk->inputIndex (c.toPort);
            if (ip < 0) continue;
            if (tk->inputs[(size_t) ip].type == PortType::Notes)
            {
                if (notesFrom >= 0 && (notesFrom != c.fromId || notesFromPort != c.fromPort))
                {
                    error = "split block '" + b.name + "' takes notes from two sources";
                    return false;
                }
                notesFrom = c.fromId;
                notesFromPort = c.fromPort;
                continue;
            }
            const std::pair<int, std::string> key { c.toId, c.toPort };
            if (boundaryIn.count (key) == 0)
            {
                boundaryIn[key] = (int) kind.inputs.size();
                kind.inputs.push_back ({ paramKey (c.toId, c.toPort), tk->inputs[(size_t) ip].name, tk->inputs[(size_t) ip].type });
            }
        }
        else
        {
            const auto* fk = kindOf[c.fromId];
            const int op = fk->outputIndex (c.fromPort);
            if (op < 0) continue;
            const std::pair<int, std::string> key { c.fromId, c.fromPort };
            if (boundaryOut.count (key) == 0)
            {
                boundaryOut[key] = (int) kind.outputs.size();
                kind.outputs.push_back ({ paramKey (c.fromId, c.fromPort), fk->outputs[(size_t) op].name, fk->outputs[(size_t) op].type });
            }
        }
    }
    if (notesFrom >= 0)
    {
        prog.notesPort = (int) kind.inputs.size();
        kind.inputs.push_back ({ "notes", "Notes", PortType::Notes });
    }
    if (kind.inputs.size() > (size_t) maxPorts || kind.outputs.size() > (size_t) maxPorts)
    {
        error = "split block '" + b.name + "' has too many cables crossing its edge (most " + std::to_string (maxPorts) + " in, " + std::to_string (maxPorts) + " out)";
        return false;
    }

    // Faust inputs: boundary ports, then knobs moved from outside.
    std::vector<std::string> args;
    std::map<std::pair<int, std::string>, std::vector<std::string>> boundaryExpr;
    for (auto& [key, port] : boundaryIn)
    {
        std::vector<std::string> ch;
        if (kind.inputs[(size_t) port].type == PortType::Audio)
        {
            for (int c = 0; c < 2; ++c)
            {
                ch.push_back ("x" + std::to_string (args.size()));
                args.push_back (ch.back());
                prog.inputs.push_back ({ c == 0 ? BlockProgram::InKind::AudioL : BlockProgram::InKind::AudioR, port });
            }
        }
        else
        {
            ch.push_back ("x" + std::to_string (args.size()));
            args.push_back (ch.back());
            prog.inputs.push_back ({ BlockProgram::InKind::Mod, port });
        }
        boundaryExpr[key] = ch;
    }
    std::map<int, std::string> knobInputName;
    for (int p : knobInputs)
    {
        knobInputName[p] = "x" + std::to_string (args.size());
        args.push_back (knobInputName[p]);
        prog.inputs.push_back ({ BlockProgram::InKind::Knob, p });
    }
    args.push_back ("nfreq"); // the note's pitch, an input so it stays double (controls are float)
    prog.inputs.push_back ({ BlockProgram::InKind::Freq, 0 });

    // Loops: a cable back to a part still being worked out is one sample late.
    std::set<const Cable*> feedback;
    {
        std::map<int, int> state;
        std::function<void (int)> visit = [&] (int id)
        {
            state[id] = 1;
            for (auto* c : internal)
            {
                if (c->toId != id) continue;
                const int s = state[c->fromId];
                if (s == 1) feedback.insert (c);
                else if (s == 0) visit (c->fromId);
            }
            state[id] = 2;
        };
        for (auto* m : b.members)
            if (state[m->id] == 0) visit (m->id);
    }

    // Signals.
    auto outName = [] (int id, int port, int ch) { return "p" + std::to_string (id) + "_o" + std::to_string (port) + "_" + std::to_string (ch); };
    std::vector<std::string> defs, fbArgs, fbExprs;
    std::map<std::pair<int, std::pair<int, int>>, std::string> fbArgOf; // (member, (port, ch)) -> f arg
    auto sourceChannels = [&] (const Cable& c) -> std::vector<std::string>
    {
        const auto* fk = kindOf[c.fromId];
        const int op = fk->outputIndex (c.fromPort);
        const bool audio = fk->outputs[(size_t) op].type == PortType::Audio;
        std::vector<std::string> ch;
        for (int k = 0; k < (audio ? 2 : 1); ++k)
        {
            if (feedback.count (&c) != 0)
            {
                const auto key = std::make_pair (c.fromId, std::make_pair (op, k));
                if (fbArgOf.count (key) == 0)
                {
                    fbArgOf[key] = "f" + std::to_string (fbArgs.size());
                    fbArgs.push_back (fbArgOf[key]);
                    fbExprs.push_back (outName (c.fromId, op, k));
                }
                ch.push_back (fbArgOf[key]);
            }
            else ch.push_back (outName (c.fromId, op, k));
        }
        return ch;
    };
    auto sliderName = [&prog] (int p)
    {
        if (std::find (prog.sliders.begin(), prog.sliders.end(), p) == prog.sliders.end()) prog.sliders.push_back (p);
        return "k" + std::to_string (p);
    };

    for (auto* m : b.members)
    {
        const auto& mk = *kindOf[m->id];
        PartGen g;
        g.name = "p" + std::to_string (m->id);
        // Inputs.
        for (size_t ip = 0; ip < mk.inputs.size(); ++ip)
        {
            const auto& port = mk.inputs[ip];
            const bool audio = port.type == PortType::Audio;
            std::vector<std::vector<std::string>> terms (audio ? 2 : 1);
            bool any = false;
            if (port.type == PortType::Notes) any = notesFrom >= 0;
            else
            {
                if (auto it = boundaryExpr.find ({ m->id, port.id }); it != boundaryExpr.end())
                {
                    any = true;
                    for (size_t k = 0; k < terms.size(); ++k) terms[k].push_back (it->second[std::min (k, it->second.size() - 1)]);
                }
                for (auto* c : internal)
                {
                    if (c->toId != m->id || c->toParam() || c->toPort != port.id) continue;
                    any = true;
                    const auto src = sourceChannels (*c);
                    const auto depth = sliderName (depthParam[c]);
                    for (size_t k = 0; k < terms.size(); ++k)
                    {
                        const std::string s = audio ? src[std::min (k, src.size() - 1)] : mono (src);
                        terms[k].push_back (s + " * " + depth);
                    }
                }
            }
            std::vector<std::string> ch;
            for (size_t k = 0; k < terms.size(); ++k)
            {
                if (terms[k].empty()) { ch.push_back ("0.0"); continue; }
                std::string sum;
                for (auto& t : terms[k]) sum += (sum.empty() ? "" : " + ") + t;
                const auto n = g.name + "_i" + std::to_string (ip) + "_" + std::to_string (k);
                defs.push_back (n + " = " + sum + ";");
                ch.push_back (n);
            }
            g.in.push_back (ch);
            g.connected.push_back (any);
        }
        // Knobs.
        for (auto& d : mk.params)
        {
            const int p = knobIndex[{ m->id, d.id }];
            std::string base = knobInputs.count (p) != 0 ? knobInputName[p] : sliderName (p);
            std::vector<std::string> mods;
            for (auto* c : internal)
            {
                if (c->toId != m->id || ! c->toParam() || c->paramId() != d.id) continue;
                mods.push_back (mono (sourceChannels (*c)) + " * " + sliderName (depthParam[c]));
            }
            if (! mods.empty())
            {
                std::string n = normExpr (d, base);
                for (auto& t : mods) n += " + " + t;
                base = denormExpr (d, n);
            }
            const auto kn = g.name + "_k_" + d.id;
            defs.push_back (kn + " = " + base + ";");
            g.knob.push_back (kn);
        }
        if (! mk.part)
        {
            error = "'" + mk.name + "' can't go in a split block";
            return false;
        }
        mk.part (g);
        prog.keySync = prog.keySync || g.keySync;
        for (auto& d : g.defs) defs.push_back (d);
        for (size_t op = 0; op < mk.outputs.size(); ++op)
        {
            const bool audio = mk.outputs[op].type == PortType::Audio;
            const auto& o = op < g.out.size() ? g.out[op] : std::vector<std::string> {};
            for (int k = 0; k < (audio ? 2 : 1); ++k)
            {
                const std::string e = o.empty() ? "0.0" : o[std::min ((size_t) k, o.size() - 1)];
                defs.push_back (outName (m->id, (int) op, k) + " = " + e + ";");
            }
        }
    }

    // Outputs.
    std::vector<std::string> outs;
    for (auto& [key, port] : boundaryOut)
    {
        const auto* fk = kindOf[key.first];
        const int op = fk->outputIndex (key.second);
        const bool audio = kind.outputs[(size_t) port].type == PortType::Audio;
        for (int k = 0; k < (audio ? 2 : 1); ++k)
        {
            outs.push_back (outName (key.first, op, k));
            prog.outputs.push_back ({ port, k, audio });
        }
    }
    if (outs.empty()) outs.push_back ("0.0"); // nothing leaves: a silent output the box ignores

    // The program.
    std::string allArgs;
    for (auto& f : fbArgs) allArgs += (allArgs.empty() ? "" : ", ") + f;
    for (auto& x : args) allArgs += (allArgs.empty() ? "" : ", ") + x;
    std::string results;
    for (auto& f : fbExprs) results += (results.empty() ? "" : ", ") + f;
    for (auto& o : outs) results += (results.empty() ? "" : ", ") + o;
    std::string body = "(" + results + ") with {\n";
    for (int p : prog.sliders)
        body += "  k" + std::to_string (p) + " = hslider(\"k" + std::to_string (p) + "\", 0.0, -1000000000.0, 1000000000.0, 0.0);\n";
    for (auto& d : defs) body += "  " + d + "\n";
    body += "}";
    code = faustPrelude();
    if (allArgs.empty()) code += "process = " + body + ";\n";
    else
    {
        code += "core(" + allArgs + ") = " + body + ";\n";
        if (fbArgs.empty()) code += "process = core;\n";
        else
        {
            std::string bus, cut;
            for (size_t i = 0; i < fbArgs.size(); ++i) { bus += (i ? ", " : "") + std::string ("_"); cut += (i ? ", " : "") + std::string ("!"); }
            for (size_t i = 0; i < outs.size(); ++i) cut += ", _";
            code += "process = core ~ (" + bus + ") : (" + cut + ");\n";
        }
    }

    box.id = blockId;
    box.kind = ""; // set by the caller (the kind's id)
    box.x = b.members.front()->x;
    box.y = b.members.front()->y;
    box.perNote = false;
    for (auto* m : b.members)
    {
        const auto* mk = kindOf[m->id];
        box.perNote = box.perNote || (mk->canSwitch() ? m->perNote : mk->defaultPerNote());
    }
    kind.name = b.name.empty() ? "Split" : b.name;
    kind.category = "Split";
    kind.runMode = RunMode::PerNoteDefault;
    return true;
}
} // namespace

bool expandSplits (const Patch& in, SplitExpansion& out, SplitKindCache& cache, std::string& error)
{
    out = {};
    std::vector<Block> blocks;
    std::set<int> taken;
    for (auto& g : in.groups)
    {
        if (! g.split) continue;
        Block b;
        b.groupId = g.id;
        b.name = g.name;
        for (int id : g.members)
            if (const auto* m = in.find (id); m != nullptr && taken.count (id) == 0)
            {
                const auto* k = findKind (m->kind);
                if (k == nullptr || ! k->part)
                {
                    error = "'" + (k != nullptr ? k->name : m->kind) + "' can't go in a split block ('" + g.name + "')";
                    return false;
                }
                b.members.push_back (m);
                b.ids.insert (id);
                taken.insert (id);
            }
        if (! b.members.empty()) blocks.push_back (std::move (b));
    }
    for (auto& m : in.modules) // parts with no box of their own run as a block of one
    {
        if (taken.count (m.id) != 0) continue;
        const auto* k = findKind (m.kind);
        if (k == nullptr || ! k->part || k->create) continue;
        Block b;
        b.groupId = -m.id;
        b.name = k->name;
        b.members.push_back (&m);
        b.ids.insert (m.id);
        taken.insert (m.id);
        blocks.push_back (std::move (b));
    }

    out.patch = in;
    if (blocks.empty()) return true;

    // Drop the members; add one box per block.
    out.patch.modules.clear();
    for (auto& m : in.modules)
        if (taken.count (m.id) == 0) out.patch.modules.push_back (m);

    std::map<int, int> blockOf; // member -> block id
    std::set<std::string> used;
    for (auto& b : blocks)
    {
        auto kind = std::make_shared<KindDef>();
        auto prog = std::make_shared<BlockProgram>();
        std::string code;
        ModuleState box;
        if (! buildBlock (b, in, *kind, *prog, code, box, error)) return false;

        // The signature: the code and the kind's shape. Same signature, same
        // kind object, so the engine keeps the running copies.
        std::string sig = code;
        for (auto& p : kind->inputs) sig += "|i" + p.id + std::to_string ((int) p.type);
        for (auto& p : kind->outputs) sig += "|o" + p.id + std::to_string ((int) p.type);
        for (auto& p : kind->params) sig += "|p" + p.id + num (p.min) + num (p.max) + num (p.def) + std::to_string ((int) p.kind) + (p.logScale ? "l" : "") + num (p.skew);
        std::shared_ptr<KindDef> shared;
        if (auto it = cache.kinds.find (sig); it != cache.kinds.end()) shared = it->second;
        else
        {
            uint64_t h = 1469598103934665603ull;
            for (unsigned char c : sig) { h ^= c; h *= 1099511628211ull; }
            char hex[17];
            std::snprintf (hex, sizeof (hex), "%016llx", (unsigned long long) h);
            kind->id = std::string ("split:") + hex;
            prog->jit = jit::compile (code);
            auto p = prog;
            kind->create = [p] { return std::make_unique<CompiledModule> (p); };
            {
                const std::lock_guard<std::mutex> l (registryLock());
                registry()[kind.get()] = prog;
            }
            shared = kind;
            cache.kinds[sig] = shared;
        }
        used.insert (sig);
        box.kind = shared->id;
        out.kinds[shared->id] = shared;
        out.groupOfBlock[box.id] = b.groupId;
        out.codeOfBlock[box.id] = code;
        for (auto* m : b.members) { out.blockOfMember[m->id] = box.id; blockOf[m->id] = box.id; }
        out.patch.modules.push_back (box);
    }
    // Forget kinds no block uses now (their running copies go with the old plan).
    for (auto it = cache.kinds.begin(); it != cache.kinds.end();)
    {
        if (used.count (it->first) == 0)
        {
            {
                const std::lock_guard<std::mutex> l (registryLock());
                registry().erase (it->second.get());
            }
            it = cache.kinds.erase (it);
        }
        else ++it;
    }

    // Rewire: cables inside a block are its code; the rest point at blocks.
    out.patch.cables.clear();
    for (auto& c : in.cables)
    {
        const auto fb = blockOf.find (c.fromId), tb = blockOf.find (c.toId);
        const bool fromBlock = fb != blockOf.end(), toBlock = tb != blockOf.end();
        if (fromBlock && toBlock && fb->second == tb->second) continue;
        Cable r = c;
        if (fromBlock) { r.fromId = fb->second; r.fromPort = paramKey (c.fromId, c.fromPort); }
        if (toBlock)
        {
            r.toId = tb->second;
            const auto* m = in.find (c.toId);
            const auto* k = m != nullptr ? findKind (m->kind) : nullptr;
            if (c.toParam()) r.toPort = "param:" + paramKey (c.toId, c.paramId());
            else if (k != nullptr && k->inputIndex (c.toPort) >= 0 && k->inputs[(size_t) k->inputIndex (c.toPort)].type == PortType::Notes)
            {
                r.toPort = "notes";
                bool dup = false;
                for (auto& e : out.patch.cables) dup = dup || e.sameEnds (r);
                if (dup) continue;
            }
            else r.toPort = paramKey (c.toId, c.toPort);
        }
        out.patch.cables.push_back (std::move (r));
    }
    return true;
}

// ------------------------------------------------------------ the parts
namespace
{
// The Operator: a sine with its own phase, FM in (PM: 1 = two cycles, as
// the FM box), self feedback (the DX7's average of the last two samples).
void opPart (PartGen& g)
{
    const auto& k = g.knob; // ratio, level, feedback, oct, semi, fine
    const auto pitch = g.def ("hz", g.freq + " * pow(2.0, " + k[3] + " + " + k[4] + " / 12.0 + " + k[5] + " / 1200.0)");
    const auto inc = g.def ("inc", pitch + " * " + k[0] + " / SR");
    const auto ph = g.def ("ph", g.name + "_inc' : (+ : wrap) ~ _");
    (void) inc;
    const auto pm = g.def ("pm", "2.0 * " + mono (g.in[1]));
    const auto s = g.def ("s", "(\\(sp).(sin(TWOPI * (" + ph + " + " + pm + " + 0.25 * " + k[2] + " * (sp + sp'))))) ~ _");
    g.out = { { k[1] + " * " + s } };
    g.keySync = true; // phases start at 0 on each note, as the FM box's
}

void vcaPart (PartGen& g)
{
    g.out = { { g.in[0][0] + " * " + g.knob[0], g.in[0][1] + " * " + g.knob[0] } };
}

void mixPart (PartGen& g)
{
    std::string l = "0.0", r = "0.0";
    for (int p = 0; p < 4; ++p)
    {
        l += " + " + g.in[(size_t) p][0] + " * " + g.knob[(size_t) p];
        r += " + " + g.in[(size_t) p][1] + " * " + g.knob[(size_t) p];
    }
    g.out = { { l, r } };
}

void mathPart (PartGen& g)
{
    const auto x = g.def ("x", g.in[0][0]);
    const auto y = g.def ("y", g.connected[1] ? g.in[1][0] : g.knob[1]);
    const auto r = selectN (g.knob[0], { x + " + " + y, x + " - " + y, x + " * " + y, "min(" + x + ", " + y + ")",
                                         "max(" + x + ", " + y + ")", "abs(" + x + ")", "(0.0 - " + x + ")", "(" + x + " + 1.0) * 0.5" });
    g.out = { { "(" + r + ") * " + g.knob[2] + " + " + g.knob[3] } };
}

void xfadePart (PartGen& g)
{
    const auto m = g.def ("m", clampExpr (g.knob[0], 0.0, 1.0));
    const auto ga = g.def ("ga", "select2(int(" + g.knob[1] + " + 0.5) == 1, 1.0 - " + m + ", cos(" + m + " * TWOPI * 0.25))");
    const auto gb = g.def ("gb", "select2(int(" + g.knob[1] + " + 0.5) == 1, " + m + ", sin(" + m + " * TWOPI * 0.25))");
    g.out = { { g.in[0][0] + " * " + ga + " + " + g.in[1][0] + " * " + gb, g.in[0][1] + " * " + ga + " + " + g.in[1][1] + " * " + gb } };
}

void slewPart (PartGen& g)
{
    const auto coef = [&] (const std::string& s) { return "(1.0 - exp(-1.0 / (max(" + s + ", 0.00001) * SR)))"; };
    const auto up = g.def ("up", coef (g.knob[0]));
    const auto down = g.def ("down", coef (g.knob[1]));
    const auto x = g.def ("x", g.in[0][0]);
    g.out = { { g.def ("y", "(\\(yp).(yp + (" + x + " - yp) * select2(" + x + " > yp, " + down + ", " + up + "))) ~ _") } };
}

void z1Part (PartGen& g)
{
    g.out = { { "(" + g.in[0][0] + ")'", "(" + g.in[0][1] + ")'" } };
}

void onePolePart (PartGen& g)
{
    const auto fc = g.def ("fc", "max(5.0, min(0.45 * SR, " + g.knob[1] + "))");
    const auto gg = g.def ("g", "tan(0.5 * TWOPI * " + fc + " / SR)");
    const auto k = g.def ("k", gg + " / (1.0 + " + gg + ")");
    std::vector<std::string> o;
    for (int c = 0; c < 2; ++c)
    {
        const auto x = g.def ("x" + std::to_string (c), g.in[0][(size_t) c]);
        const auto st = g.def ("st" + std::to_string (c), "(\\(sp).(sp + 2.0 * " + k + " * (" + x + " - sp))) ~ _");
        const auto lp = g.def ("lp" + std::to_string (c), st + "' + " + k + " * (" + x + " - " + st + "')");
        o.push_back ("select2(int(" + g.knob[0] + " + 0.5) == 1, " + lp + ", " + x + " - " + lp + ")");
    }
    g.out = { o };
}

void svfPart (PartGen& g)
{
    const auto fc = g.def ("fc", "max(5.0, min(0.45 * SR, " + g.knob[0] + "))");
    const auto res = g.def ("res", clampExpr (g.knob[1], 0.0, 1.0));
    const auto gg = g.def ("g", "tan(0.5 * TWOPI * " + fc + " / SR)");
    const auto k = g.def ("k", "2.0 - 1.98 * " + res);
    const auto a1 = g.def ("a1", "1.0 / (1.0 + " + gg + " * (" + gg + " + " + k + "))");
    const auto a2 = g.def ("a2", gg + " * " + a1);
    const auto a3 = g.def ("a3", gg + " * " + a2);
    std::vector<std::string> low, band, high, notch;
    for (int c = 0; c < 2; ++c)
    {
        const auto cs = std::to_string (c);
        const auto x = g.def ("x" + cs, g.in[0][(size_t) c]);
        const auto upd = g.name + "_upd" + cs;
        g.defs.push_back (upd + "(i1, i2) = 2.0 * v1 - i1, 2.0 * v2 - i2 with { v3 = " + x + " - i2; v1 = " + a1 + " * i1 + " + a2
                          + " * v3; v2 = i2 + " + a2 + " * i1 + " + a3 + " * v3; };");
        const auto st = g.name + "_st" + cs;
        const auto i1 = g.def ("i1" + cs, "(" + upd + " ~ (_, _)) : (_, !) : mem");
        const auto i2 = g.def ("i2" + cs, "(" + upd + " ~ (_, _)) : (!, _) : mem");
        (void) st;
        const auto v3 = g.def ("v3" + cs, x + " - " + i2);
        const auto v1 = g.def ("v1" + cs, a1 + " * " + i1 + " + " + a2 + " * " + v3);
        const auto v2 = g.def ("v2" + cs, i2 + " + " + a2 + " * " + i1 + " + " + a3 + " * " + v3);
        const auto hp = g.def ("hp" + cs, x + " - " + k + " * " + v1 + " - " + v2);
        low.push_back (v2); band.push_back (v1); high.push_back (hp); notch.push_back (v2 + " + " + hp);
    }
    g.out = { low, band, high, notch };
}

void comparePart (PartGen& g)
{
    const auto x = g.def ("x", g.in[0][0]);
    const auto y = g.def ("y", g.connected[1] ? g.in[1][0] : g.knob[0]);
    const auto h = g.knob[1];
    g.out = { { g.def ("hi", "(\\(hp).(float(select2(hp > 0.5, " + x + " > " + y + " + " + h + ", " + x + " > " + y + " - " + h + ")))) ~ _") } };
}

void logicPart (PartGen& g)
{
    const auto a = g.def ("a", "float(" + g.in[0][0] + " > " + g.knob[1] + ")");
    const auto b = g.def ("b", "float(" + g.in[1][0] + " > " + g.knob[1] + ")");
    g.out = { { selectN (g.knob[0], { a + " * " + b, "max(" + a + ", " + b + ")", "float(" + a + " != " + b + ")",
                                       "1.0 - " + a + " * " + b, "1.0 - " + a }) } };
}

void dcBlockPart (PartGen& g)
{
    const auto p = g.def ("p", "exp(0.0 - TWOPI * 5.0 / SR)");
    std::vector<std::string> o;
    for (int c = 0; c < 2; ++c)
    {
        const auto x = g.def ("x" + std::to_string (c), g.in[0][(size_t) c]);
        o.push_back (g.def ("y" + std::to_string (c), "(\\(yp).(" + x + " - " + x + "' + " + p + " * yp)) ~ _"));
    }
    g.out = { o };
}

// The raw delay line inside a block: up to 250 ms (a Karplus loop needs
// far less; the box on its own keeps 2 s).
void delayLinePart (PartGen& g)
{
    const auto d = g.def ("d", "max(1.0, min(0.25 * 192000.0 - 2.0, " + g.knob[0] + " * 0.001 * SR))");
    const auto whole = g.def ("w", "int(" + d + ")");
    const auto frac = g.def ("fr", d + " - float(" + whole + ")");
    const auto fb = g.def ("fb", clampExpr (g.knob[1], -0.99, 0.99));
    std::vector<std::string> o;
    for (int c = 0; c < 2; ++c)
    {
        const auto cs = std::to_string (c);
        const auto x = g.def ("x" + cs, g.in[0][(size_t) c]);
        const auto rd = [&] (const std::string& sig, const std::string& w) // b[n - w] read as sig delayed (w - 1)
        { return "(" + sig + " @ max(0, " + w + " - 1))"; };
        const auto buf = g.def ("b" + cs, "(\\(bp).(" + x + " + " + fb + " * (" + rd ("bp", whole) + " + (" + rd ("bp", whole + " + 1") + " - "
                                          + rd ("bp", whole) + ") * " + frac + "))) ~ _");
        const auto wet = g.def ("wet" + cs, "(" + buf + "' @ max(0, " + whole + " - 1)) + ((" + buf + "' @ " + whole + ") - (" + buf + "' @ max(0, " + whole + " - 1))) * " + frac);
        o.push_back (x + " * (1.0 - " + g.knob[2] + ") + " + wet + " * " + g.knob[2]);
    }
    g.out = { o };
}

void attach (std::vector<KindDef>& c, const char* id, std::function<void (PartGen&)> part)
{
    for (auto& k : c)
        if (k.id == id) { k.part = std::move (part); return; }
}
} // namespace

void addToolboxParts (std::vector<KindDef>& c)
{
    attach (c, "vca", vcaPart);
    attach (c, "mix", mixPart);
    attach (c, "math", mathPart);
    attach (c, "xfade", xfadePart);
    attach (c, "slew", slewPart);
    attach (c, "z1", z1Part);
    attach (c, "onepole", onePolePart);
    attach (c, "svf", svfPart);
    attach (c, "compare", comparePart);
    attach (c, "logic", logicPart);
    attach (c, "dc_block", dcBlockPart);
    attach (c, "delay_line", delayLinePart);
}

void addPartKinds (std::vector<KindDef>& c)
{
    KindDef k;
    k.id = "fm_op";
    k.name = "Operator";
    k.category = "Toolbox";
    k.group = "FM PARTS";
    k.inputs = { { "notes", "Notes", PortType::Notes }, { "pm", "FM In", PortType::Audio } };
    k.outputs = { { "out", "Out", PortType::Audio } };
    k.params = { pknob ("ratio", "Ratio", 0.25f, 16.0f, 1.0f, {}, true), pknob ("level", "Level", 0, 1, 1),
                 pknob ("feedback", "Feedback", 0, 1, 0), psteps ("oct", "Octave", -4, 4, 0),
                 psteps ("semi", "Semi", -12, 12, 0), pknob ("fine", "Fine", -100, 100, 0, "ct") };
    k.runMode = RunMode::PerNoteDefault;
    k.part = opPart; // no box of its own: always compiled
    c.push_back (k);
}

// ------------------------------------------------------------ splitting
bool canSplit (const std::string& kindId) { return kindId == "fm"; }

int splitBox (Patch& patch, int boxId)
{
    const auto* fm = patch.find (boxId);
    if (fm == nullptr || fm->kind != "fm") return 0;
    const ModuleState src = *fm;
    const auto* kind = findKind ("fm");
    auto value = [&] (const std::string& id)
    {
        const auto f = src.params.find (id);
        if (f != src.params.end()) return f->second;
        const int p = kind->paramIndex (id);
        return p >= 0 ? kind->params[(size_t) p].def : 0.0f;
    };
    const auto& algorithms = FmAlgorithms::all();
    const auto& algo = algorithms[(size_t) std::clamp ((int) value ("algorithm"), 0, (int) algorithms.size() - 1)];
    const int ops = std::min (algo.numOperators, 6);

    BoxGroup g;
    g.name = "FM (split)";
    g.split = true;
    std::vector<int> opId ((size_t) ops);
    for (int o = 0; o < ops; ++o)
    {
        const int id = patch.add ("fm_op", src.x + 220.0f * (float) (ops - 1 - o), src.y + (float) (o % 2) * 150.0f);
        opId[(size_t) o] = id;
        auto* m = patch.find (id);
        m->perNote = src.perNote;
        m->label = "OP " + std::to_string (o + 1);
        m->params["ratio"] = value ("ratio" + std::to_string (o + 1));
        m->params["level"] = value ("level" + std::to_string (o + 1));
        m->params["feedback"] = o == algo.feedbackOperator ? value ("feedback") : 0.0f;
        m->params["oct"] = value ("oct");
        m->params["semi"] = value ("semi");
        m->params["fine"] = value ("fine");
        g.members.push_back (id);
    }
    const int vca = patch.add ("vca", src.x + 220.0f * (float) ops, src.y);
    patch.find (vca)->perNote = src.perNote;
    patch.find (vca)->label = "FM OUT";
    patch.set (vca, "gain", value ("level"));
    g.members.push_back (vca);

    for (const auto& route : algo.routes)
        if (route.first < ops && route.second < ops)
            patch.connect (opId[(size_t) route.first], "out", opId[(size_t) route.second], "pm", 1.0f);
    const float carrierGain = 1.0f / std::sqrt ((float) std::max<size_t> (1, algo.carriers.size()));
    for (const int c : algo.carriers)
        if (c < ops) patch.connect (opId[(size_t) c], "out", vca, "in", carrierGain);

    // The FM box's cables move to the parts: notes to every operator, its
    // knobs' modulation to the operators' (levels, ratios) or the VCA's.
    std::vector<Cable> moved;
    for (auto& c : patch.cables)
        if (c.fromId == boxId || c.toId == boxId) moved.push_back (c);
    for (auto& c : moved)
    {
        if (c.fromId == boxId) { patch.connect (vca, "out", c.toId, c.toPort, c.depth, c.reduce); continue; }
        if (! c.toParam()) // notes
        {
            for (int id : opId) patch.connect (c.fromId, c.fromPort, id, "notes", c.depth, c.reduce);
            continue;
        }
        const auto p = c.paramId();
        auto toOps = [&] (const std::string& knob) { for (int id : opId) patch.connect (c.fromId, c.fromPort, id, "param:" + knob, c.depth, c.reduce); };
        if (p == "level") patch.connect (c.fromId, c.fromPort, vca, "param:gain", c.depth, c.reduce);
        else if (p == "oct" || p == "semi" || p == "fine") toOps (p);
        else if (p == "feedback" && algo.feedbackOperator >= 0 && algo.feedbackOperator < ops)
            patch.connect (c.fromId, c.fromPort, opId[(size_t) algo.feedbackOperator], "param:feedback", c.depth, c.reduce);
        else if (p.rfind ("ratio", 0) == 0 || p.rfind ("level", 0) == 0)
        {
            const int o = std::atoi (p.c_str() + (p[0] == 'r' ? 5 : 5)) - 1;
            if (o >= 0 && o < ops) patch.connect (c.fromId, c.fromPort, opId[(size_t) o], "param:" + p.substr (0, 5), c.depth, c.reduce);
        }
    }
    // The FM box leaves (and any group it was in).
    patch.remove (boxId);
    g.id = patch.nextId++;
    g.x = src.x;
    g.y = src.y;
    patch.groups.push_back (g);
    return g.id;
}
} // namespace ilm
