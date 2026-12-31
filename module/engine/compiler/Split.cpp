// ilanaModule step 2: split blocks. See Split.h.
#include "Split.h"

#include "Jit.h"
#include "SplitHelpers.h"
#include "../Module.h"

#include "../Tables.h"
#include "dsp/FmAlgorithms.h"
#include "dsp/Voice.h"
#include "dsp/SpectralWarp.h"
#include "dsp/Wavetable.h"
#include "dsp/WavetableOscillator.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <thread>
#include <cstdio>
#include <functional>
#include <mutex>
#include <set>

namespace ilm
{
// ----------------------------------------------------------------- helpers
namespace
{
using namespace splitgen;

// --------------------------------------------------------- the block's code
struct BlockProgram
{
    std::shared_ptr<jit::Program> jit;
    // Freq: the note's pitch in Hz; Start: 1 on a note's first sample; Beat:
    // the clock's beat at each sample (all three double buffers).
    enum class InKind { AudioL, AudioR, Mod, Knob, Freq, Start, Beat };
    struct In { InKind kind; int index; };    // port or param index of the block kind
    std::vector<In> inputs;                   // the Faust program's inputs, in order
    struct Out { int port; int ch; bool audio; };
    std::vector<Out> outputs;                 // its outputs, in order
    std::vector<int> sliders;                 // params set as controls ("k<p>")
    int notesPort = -1;
    bool keySync = false;                     // PER NOTE: clear at each new note (a part asked)
    std::vector<PartGen::TableSlot> tables;   // the wavetables its parts read (soundfile "s<slot>")
    std::string partError;                    // a part's own error (a CODE box that doesn't compile)
    bool holdsVoice = false;                  // a part keeps its voice sounding (an envelope's release)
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

// ------------------------------------------------ wavetables as sounds
// A wavetable as doubles a block reads (soundfile parts = mip levels, each
// numFrames x (frameSize + 3), the frames' guard samples kept), built on a
// worker the first time a block asks and kept for the process's life (the
// audio thread holds plain pointers), as Tables::spectral's copies.
class TableSounds
{
public:
    static constexpr int stride = Wavetable::frameSize + 3;

    static TableSounds& get()
    {
        // Heap-allocated and never freed: a worker still running after the
        // shutdown wait must not touch a destroyed map or mutex.
        static TableSounds* t = new TableSounds;
        struct Guard { TableSounds* p; ~Guard() { p->shutdown(); } };
        static Guard guard { t };
        return *t;
    }
    // Message thread: have the worker running before the audio thread asks.
    void ensureStarted()
    {
        const std::lock_guard<std::mutex> l (lock);
        start();
    }
    // Audio thread: the sound if it is built, else nullptr (and it is asked for).
    const jit::Sound* find (const Wavetable* table)
    {
        if (table == nullptr || table->getNumFrames() <= 0) return nullptr;
        if (Tables::spectralSynchronous())
        {
            const std::lock_guard<std::mutex> l (lock);
            auto& e = built[table];
            if (e == nullptr) e = build (table);
            e->used = nowMs();
            return e->sound.get();
        }
        std::unique_lock<std::mutex> l (lock, std::try_to_lock);
        if (! l.owns_lock()) return nullptr;
        if (auto it = built.find (table); it != built.end())
        {
            it->second->used = nowMs();
            return it->second->sound.get();
        }
        if (std::find (wanted.begin(), wanted.end(), table) == wanted.end() && wanted.size() < 64)
        {
            wanted.push_back (table);
            if (started) wake.notify_one(); // (started off the audio thread: see ensureStarted)
        }
        return nullptr;
    }
    void shutdown()
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            quit = true;
        }
        wake.notify_all();
        // Not a join: this runs while the library unloads, where a thread that
        // still has to exit can't finish. Give it a moment, then let it go.
        if (! worker.joinable()) return;
        for (int i = 0; i < 100 && ! finished.load(); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (2));
        worker.detach();
    }

private:
    TableSounds() { wanted.reserve (64); }
    struct Entry
    {
        std::vector<double> data;
        std::unique_ptr<jit::Sound> sound;
        int64_t used = 0;
    };
    // Entries are kept while a block asks for them every block; one unasked for
    // a long while (its table is gone or unused) is retired by the worker and
    // freed after a grace period, never on the audio thread. (Keyed by address:
    // this outlives a retired spectral copy's own grace period.)
    static constexpr size_t budget = 32;
    static constexpr int64_t idleMs = 90000, graceMs = 60000;
    static int64_t nowMs()
    {
        return (int64_t) std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void start() // (lock held)
    {
        if (started) return;
        started = true;
        worker = std::thread ([this]
        {
            run();
            finished.store (true); // (the last touch of this object)
        });
    }
    void sweep() // (worker, lock held)
    {
        const int64_t now = nowMs();
        retired.erase (std::remove_if (retired.begin(), retired.end(), [now] (const auto& r) { return now - r.second > graceMs; }), retired.end());
        for (auto it = built.begin(); it != built.end() && built.size() > budget;)
            if (it->second != nullptr && now - it->second->used > idleMs)
            {
                retired.emplace_back (std::move (it->second), now);
                it = built.erase (it);
            }
            else ++it;
    }
    static std::unique_ptr<Entry> build (const Wavetable* t)
    {
        auto e = std::make_unique<Entry>();
        const int frames = t->getNumFrames();
        const size_t part = (size_t) frames * stride;
        e->data.assign (part * Wavetable::numLevels + (size_t) jit::silenceFrames(), 0.0);
        for (int lv = 0; lv < Wavetable::numLevels; ++lv)
            for (int f = 0; f < frames; ++f)
            {
                const float* src = t->getFrameData (lv, f);
                double* dst = e->data.data() + (size_t) lv * part + (size_t) f * stride;
                for (int i = 0; i < stride; ++i) dst[i] = (double) src[i];
            }
        e->sound = jit::makeSound (e->data.data(), Wavetable::numLevels, (int) part);
        return e;
    }
    void run()
    {
        for (;;)
        {
            const Wavetable* t = nullptr;
            {
                std::unique_lock<std::mutex> l (lock);
                wake.wait_for (l, std::chrono::seconds (5), [this] { return quit || ! wanted.empty(); });
                if (quit) return;
                sweep();
                if (wanted.empty()) continue;
                t = wanted.front();
            }
            auto e = build (t);
            const std::lock_guard<std::mutex> l (lock);
            wanted.erase (std::find (wanted.begin(), wanted.end(), t));
            e->used = nowMs();
            // (An offline render may have built it meanwhile and be reading it: keep that one.)
            if (auto& kept = built[t]; kept == nullptr) kept = std::move (e);
        }
    }
    std::mutex lock;
    std::condition_variable wake;
    std::vector<const Wavetable*> wanted;
    std::map<const Wavetable*, std::unique_ptr<Entry>> built;
    std::vector<std::pair<std::unique_ptr<Entry>, int64_t>> retired;
    std::thread worker;
    bool started = false, quit = false;
    std::atomic<bool> finished { false };
};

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
        TableSounds::get().ensureStarted();
        Tables::startWorkers();
        slot.sampleRate.store ((int) std::lround (sr));
        delete slot.incoming.exchange (nullptr); // built for the old rate; attach() below asks again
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
        else if (attached && ! (cur != nullptr && cur->native())) prog->jit->attach (&slot); // asks again for the native copy, now at this rate
    }

    void reset() override
    {
        if (cur != nullptr) cur->clear();
    }

    void warm (const float* params) override
    {
        for (auto& t : prog->tables)
            if (t.source < 0 && t.spectral < 0)
            {
                const int index = t.table >= 0 ? (int) params[t.table] : 0;
                Tables::warm (index);
                TableSounds::get().find (Tables::get (index)); // start its double copy now
            }
    }

    void process (const ProcessArgs& a) override
    {
        const int numOut = (int) prog->outputs.size();
        // Outputs to silence first (a block that didn't compile stays silent).
        for (auto& o : prog->outputs)
        {
            float* dst = o.port < 0 ? activeBuf : o.audio ? a.audioOut[o.port][o.ch] : a.modOut[o.port];
            std::fill_n (dst, a.n, 0.0f);
        }
        const NoteInfo* note = a.voiceNote;
        if (prog->notesPort >= 0 && a.connected[prog->notesPort] && a.notesIn[prog->notesPort] != nullptr)
            note = a.notesIn[prog->notesPort];
        const bool started = a.voice >= 0 && note != nullptr && note->started; // a new note in this voice
        const bool noteStart = note != nullptr && note->started;

        // The native build arrived: swap (at a note start at once, else fading).
        Instance* inc = nullptr;
        if (fadeLeft == 0 && slot.outgoing.load (std::memory_order_acquire) == nullptr)
            inc = slot.incoming.exchange (nullptr, std::memory_order_acq_rel);
        if (inc != nullptr)
        {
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
        if (cur == nullptr) { active = 0.0f; return; }
        if (started && prog->keySync) cur->clear();

        auto setZones = [&] (Zones& z)
        {
            for (size_t i = 0; i < prog->sliders.size(); ++i)
                if (z.knobs[i] != nullptr) *z.knobs[i] = a.param (prog->sliders[i]);

            if (z.gate != nullptr) *z.gate = note != nullptr && note->gate ? 1.0f : 0.0f;
            if (z.vel != nullptr) *z.vel = note != nullptr ? note->velocity : 0.0f;
            if (z.bpm != nullptr) *z.bpm = (float) a.bpm;
            if (z.key != nullptr) *z.key = note != nullptr && note->note >= 0 ? (float) note->note : 60.0f;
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
                case BlockProgram::InKind::Freq:
                case BlockProgram::InKind::Start:
                case BlockProgram::InKind::Beat: ins[i] = nullptr; break;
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
            outs[o] = d.port < 0 ? activeBuf : d.audio ? a.audioOut[d.port][d.ch] : a.modOut[d.port];
        }
        // (should the program have more outputs than listed, they land in a sink, never a stray pointer)
        for (int o = std::max (0, numOut); o < 256 && o < numOut + 16; ++o) outs[o] = sinkBuf;
        const double hz = note != nullptr && note->note >= 0 ? note->hz : 130.8128;
        const double beatStep = a.bpm / (60.0 * sampleRate);
        auto setFreq = [&] (Instance* inst)
        {
            for (int i = 0; i < numIn; ++i)
            {
                const auto kind = prog->inputs[(size_t) i].kind;
                double* d = kind == BlockProgram::InKind::Freq || kind == BlockProgram::InKind::Start || kind == BlockProgram::InKind::Beat
                                ? inst->doubleInput (i) : nullptr;
                if (d == nullptr) continue;
                if (kind == BlockProgram::InKind::Freq) std::fill_n (d, a.n, hz);
                else if (kind == BlockProgram::InKind::Start) { std::fill_n (d, a.n, 0.0); d[0] = noteStart ? 1.0 : 0.0; }
                else for (int s = 0; s < a.n; ++s) d[s] = a.beat + (double) s * beatStep;
            }
        };
        // Wavetables: each slot's table (spectral slots warp their source's).
        const int numTables = std::min ((int) prog->tables.size(), maxTables);
        const jit::Sound* sounds[maxTables];
        if (numTables > 0)
        {
            const Wavetable* resolved[maxTables];
            int state[maxTables] {}; // 0 = to do, 1 = doing, 2 = done
            for (int k = 0; k < numTables; ++k) sounds[k] = TableSounds::get().find (resolveTable (a, k, numTables, resolved, state));
            for (int k = 0; k < numTables; ++k)
            {
                cur->setSound (k, sounds[k]);
                if (fadeFrom != nullptr) fadeFrom->setSound (k, sounds[k]);
            }
        }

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
        if (prog->holdsVoice && a.n > 0) active = activeBuf[a.n - 1];
    }

    bool holdsVoice() const override { return prog->holdsVoice; }
    bool voiceActive() const override { return active > 0.0f; }

private:
    using Instance = jit::Instance;
    struct Zones
    {
        float* knobs[maxParams] {};
        float* gate = nullptr;
        float* vel = nullptr;
        float* bpm = nullptr;
        float* key = nullptr;
    };
    void bind (Instance* inst, Zones& z)
    {
        for (size_t i = 0; i < prog->sliders.size() && i < (size_t) maxParams; ++i)
            z.knobs[i] = inst->zone ("k" + std::to_string (prog->sliders[i]));
        z.gate = inst->zone ("ngate");
        z.vel = inst->zone ("nvel");
        z.bpm = inst->zone ("nbpm");
        z.key = inst->zone ("nkey");
    }

    // A slot's table; a spectral slot warps its source's (worker-built copy).
    const Wavetable* resolveTable (const ProcessArgs& a, int k, int numTables, const Wavetable** resolved, int* state) const
    {
        if (k < 0 || k >= numTables || state[k] == 1) return nullptr;
        if (state[k] == 2) return resolved[k];
        state[k] = 1;
        const auto& t = prog->tables[(size_t) k];
        const Wavetable* w = nullptr;
        if (t.source >= 0 || t.spectral >= 0)
        {
            w = resolveTable (a, t.source, numTables, resolved, state);
            const int mode = t.spectral >= 0 ? (int) a.param (t.spectral) : 0;
            const bool blend = t.blend >= 0 && a.param (t.blend) >= 0.5f;
            if (w != nullptr && (mode > SpectralWarp::Off || blend))
            {
                const int step = t.amount >= 0 ? (int) std::lround (std::clamp (a.param (t.amount), 0.0f, 1.0f) * 63.0f) : 32;
                if (const auto* copy = Tables::spectral (w, mode, step, blend)) w = copy;
            }
        }
        else w = Tables::get (t.table >= 0 ? (int) a.param (t.table) : 0);
        state[k] = 2;
        return resolved[k] = w;
    }

    static constexpr int fadeLength = 512;
    static constexpr int maxTables = 64;
    std::shared_ptr<BlockProgram> prog;
    std::unique_ptr<Instance> cur, fadeFrom;
    Zones zones, fadeZones;
    jit::Slot slot;
    bool attached = false;
    int fadeLeft = 0;
    double sampleRate = 48000.0;
    std::vector<float> constants, temp;
    float activeBuf[maxChunk] {};
    float sinkBuf[maxChunk] {};
    float active = 0.0f;
};
} // namespace

const std::string& faustPrelude()
{
    static const std::string p = R"FAUST(declare name "ilanaModule split block";
SR = min(768000.0, max(1.0, fconstant(int fSamplingFreq, <math.h>)));
PI = 3.141592653589793;
TWOPI = 6.283185307179586;
wrap(x) = x - floor(x);
ngate = hslider("ngate", 0.0, 0.0, 1.0, 0.0);
nvel = hslider("nvel", 0.0, 0.0, 1.0, 0.0);
nbpm = hslider("nbpm", 120.0, 1.0, 1000.0, 0.0);
nkey = hslider("nkey", 60.0, 0.0, 127.0, 0.0);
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
    if (! p->partError.empty()) return "ERROR: " + p->partError;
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
    // Expansion runs before the engine checks ports: a bad from_port stops here.
    for (auto* c : internal)
        if (kindOf[c->fromId] == nullptr || kindOf[c->fromId]->outputIndex (c->fromPort) < 0)
        {
            error = "split block '" + b.name + "': a cable comes from a port that doesn't exist (" + std::to_string (c->fromId) + ":" + c->fromPort + ")";
            return false;
        }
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
            if (insideBlockOnly (tk->inputs[(size_t) ip].type))
            {
                error = "a " + std::string (tk->inputs[(size_t) ip].type == PortType::Phase ? "phase" : "table") + " cable into '" + b.name + "' comes from outside it (they only join parts in one block)";
                return false;
            }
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
            if (insideBlockOnly (fk->outputs[(size_t) op].type))
            {
                error = "a " + std::string (fk->outputs[(size_t) op].type == PortType::Phase ? "phase" : "table") + " cable leaves '" + b.name + "' (they only join parts in one block)";
                return false;
            }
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
    args.push_back ("nstart"); // 1 on the first sample of a note
    prog.inputs.push_back ({ BlockProgram::InKind::Start, 0 });
    args.push_back ("nbeat"); // the clock's beat, per sample
    prog.inputs.push_back ({ BlockProgram::InKind::Beat, 0 });
    std::vector<std::string> actives;

    auto outType = [&] (const Cable& c)
    {
        const auto* fk = kindOf[c.fromId];
        const int op = fk->outputIndex (c.fromPort);
        return op >= 0 ? fk->outputs[(size_t) op].type : PortType::Mod;
    };
    auto isTable = [&] (const Cable& c) { return outType (c) == PortType::Table; };
    // Table outputs: a slot each (the part fills it in).
    std::map<std::pair<int, int>, int> tableOut; // (member, output) -> slot
    for (auto* m : b.members)
        for (size_t op = 0; op < kindOf[m->id]->outputs.size(); ++op)
            if (kindOf[m->id]->outputs[op].type == PortType::Table)
            {
                tableOut[{ m->id, (int) op }] = (int) prog.tables.size();
                prog.tables.emplace_back();
            }

    // Loops: a cable back to a part still being worked out is one sample late.
    std::set<const Cable*> feedback;
    {
        std::map<int, int> state;
        std::function<void (int)> visit = [&] (int id)
        {
            state[id] = 1;
            for (auto* c : internal)
            {
                if (c->toId != id || isTable (*c)) continue; // a table is no signal: no loop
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
        if (op < 0) return { "0.0" }; // checked above; never index with -1
        const auto type = fk->outputs[(size_t) op].type;
        std::vector<std::string> ch;
        if (type == PortType::Table) return { std::to_string (tableOut[{ c.fromId, op }]) };
        for (int k = 0; k < chans (type); ++k)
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
            if (insideBlockOnly (port.type))
            {
                // A wavetable or a phase: the first cable in, as it is (no depth, no sum).
                std::vector<std::string> ch;
                for (auto* c : internal)
                    if (c->toId == m->id && ! c->toParam() && c->toPort == port.id && outType (*c) == port.type) { ch = sourceChannels (*c); break; }
                g.connected.push_back (! ch.empty());
                if (ch.empty()) ch.assign ((size_t) chans (port.type), port.type == PortType::Table ? "-1" : "0.0");
                g.in.push_back (ch);
                continue;
            }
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
                    if (c->toId != m->id || c->toParam() || c->toPort != port.id || insideBlockOnly (outType (*c))) continue;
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
                if (c->toId != m->id || ! c->toParam() || c->paramId() != d.id || insideBlockOnly (outType (*c))) continue;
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
            g.knobParam.push_back (p);
        }
        if (! mk.part)
        {
            error = "'" + mk.name + "' can't go in a split block";
            return false;
        }
        g.tables = &prog.tables;
        g.data = m->data;
        for (size_t op = 0; op < mk.outputs.size(); ++op)
            g.tableOut.push_back (mk.outputs[op].type == PortType::Table ? tableOut[{ m->id, (int) op }] : -1);
        mk.part (g);
        prog.keySync = prog.keySync || g.keySync;
        if (! g.active.empty()) actives.push_back (g.active);
        if (! g.error.empty() && prog.partError.empty())
            prog.partError = (b.members.size() > 1 ? (m->label.empty() ? mk.name : m->label) + ": " : std::string()) + g.error;
        for (auto& d : g.defs) defs.push_back (d);
        for (size_t op = 0; op < mk.outputs.size(); ++op)
        {
            if (mk.outputs[op].type == PortType::Table) continue; // no signal
            const auto& o = op < g.out.size() ? g.out[op] : std::vector<std::string> {};
            for (int k = 0; k < chans (mk.outputs[op].type); ++k)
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
    if (outs.empty()) // nothing leaves: a silent output the box ignores (into activeBuf, so compute() always has a target per Faust output)
    {
        outs.push_back ("0.0");
        prog.outputs.push_back ({ -1, 0, false });
    }
    if (! actives.empty())
    {
        // The parts that keep a voice: one more output, above 0 while any still sounds.
        std::string a = actives.front();
        for (size_t i = 1; i < actives.size(); ++i) a = "max(" + a + ", " + actives[i] + ")";
        outs.push_back ("(" + a + ")");
        prog.outputs.push_back ({ -1, 0, false });
        prog.holdsVoice = true;
    }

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
    // Parts with no box of their own run as a block; such parts joined by
    // cables run as one (a Table -> Table Read chain works ungrouped).
    std::map<int, int> root;
    std::function<int (int)> findRoot = [&] (int id) { return root[id] == id ? id : root[id] = findRoot (root[id]); };
    std::vector<const ModuleState*> lone;
    for (auto& m : in.modules)
    {
        if (taken.count (m.id) != 0) continue;
        const auto* k = findKind (m.kind);
        if (k == nullptr || ! k->part || k->create) continue;
        lone.push_back (&m);
        root[m.id] = m.id;
    }
    for (auto& c : in.cables)
        if (root.count (c.fromId) != 0 && root.count (c.toId) != 0)
        {
            const int a = findRoot (c.fromId), b = findRoot (c.toId);
            if (a != b) root[std::max (a, b)] = std::min (a, b);
        }
    std::map<int, Block> loneBlocks;
    for (auto* m : lone)
    {
        auto& b = loneBlocks[findRoot (m->id)];
        b.members.push_back (m);
        b.ids.insert (m->id);
        taken.insert (m->id);
    }
    for (auto& [first, b] : loneBlocks)
    {
        b.groupId = -first;
        b.name = b.members.size() == 1 ? findKind (b.members.front()->kind)->name : std::string ("Parts");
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
        if (r.key() != c.key()) out.originalCableKey[r.key()] = c.key();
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


// ------------------------------------------------- wavetable parts
// The Wavetable box opened up (roadmap step 2): Table -> (Spectral)* -> Read,
// Phase -> (Warp)* -> Read. A Phase cable carries three signals: the pitch
// the mip level is picked for (Hz, times each warp's harmonic stretch), the
// phase 0..1 and a gain (PWM's silent part, the PD resonance and Formant
// windows). The maths is ilanaSynth's (WavetableOscillator.h, Warp::).

// The slot a Table input names ("-1": nothing in, the first table).
int tableSlotIn (PartGen& g, size_t input)
{
    const int k = std::atoi (g.in[input][0].c_str());
    if (k >= 0) return k;
    return g.addTable ({});
}

void wtTablePart (PartGen& g)
{
    auto& slot = (*g.tables)[(size_t) g.tableOut[0]];
    slot.table = g.knobParam[0];
}

void wtSpectralPart (PartGen& g)
{
    const int src = tableSlotIn (g, 0);
    auto& slot = (*g.tables)[(size_t) g.tableOut[0]];
    slot.source = src;
    slot.spectral = g.knobParam[0];
    slot.amount = g.knobParam[1];
    slot.blend = g.knobParam[2];
}

// The note's own phase (a Read or Warp with nothing in).
std::vector<std::string> notePhase (PartGen& g)
{
    const auto inc = g.def ("ninc", "floor(wrap(" + g.freq + " / SR) * 4294967296.0 + 0.5) / 4294967296.0");
    const auto ph = g.def ("nph", "(" + inc + " : (+ : wrap) ~ _) : mem");
    g.keySync = true;
    return { g.freq, ph, "1.0" };
}

void wtPhasePart (PartGen& g)
{
    const auto& k = g.knob; // oct, semi, fine, ratio
    const auto hz = g.def ("hz", g.freq + " * " + k[3] + " * pow(2.0, (" + k[0] + " * 12.0 + " + k[1] + " + " + k[2] + " / 100.0) / 12.0)");
    // The box's phase is 32-bit fixed point: steps of whole 2^-32 cycles
    // (a double sums those exactly), so sync jumps land where the box's do.
    const auto inc = g.def ("inc", "floor(wrap(" + hz + " / SR) * 4294967296.0 + 0.5) / 4294967296.0");
    // The phase read at sample n is the sum of the steps before it (ilanaSynth reads, then steps).
    const auto acc = g.def ("acc", "(" + inc + " : (+ : wrap) ~ _) : mem");
    const auto ph = g.def ("ph", "wrap(" + acc + " + " + mono (g.in[1]) + ")");
    g.out = { { hz, ph, "1.0" } };
    g.keySync = true; // the phase starts at 0 on each note, as the box's first voice
}

void wtWarpPart (PartGen& g)
{
    const auto in = g.connected[0] ? g.in[0] : notePhase (g);
    const auto& h = in[0];
    const auto& p = in[1];
    const auto& gin = in[2];
    const auto m = g.knob[0];
    auto d = [&g] (const char* n, const std::string& e) { return g.def (n, e); };
    const auto a = d ("a", "max(0.0, min(1.0, " + g.knob[1] + "))");
    const auto on = d ("on", "(" + m + " > 0.5) & (" + a + " > 0.0)");
    const auto ks = d ("ks", "0.5 - " + a + " * 0.49");   // PD Saw / Square knee
    const auto kp = d ("kp", "1.0 - " + a + " * 0.95");   // PD Pulse knee
    const auto q = d ("q", "wrap(" + p + " + 0.25)");       // PD reads a quarter on
    const auto sync = d ("sync", "wrap(" + p + " * (1.0 + " + a + " * 7.0))");
    const auto bp = d ("bp", "pow(" + p + ", pow(2.0, (-2.5) * " + a + "))");
    const auto bm = d ("bm", "pow(" + p + ", pow(2.0, 2.5 * " + a + "))");
    const auto pw = d ("pw", p + " / (1.0 - " + a + " * 0.95)");
    const auto turn = d ("turn", "1.0 - " + a + " * 0.5");
    const auto mir = d ("mir", "select2(" + p + " < " + turn + ", (1.0 - " + p + ") / max(1e-9, 1.0 - " + turn + "), " + p + " / " + turn + ")");
    const auto knee = d ("knee", "0.5 - " + a + " * 0.47");
    const auto asy = d ("asy", "select2(" + p + " < " + knee + ", 0.5 + 0.5 * (" + p + " - " + knee + ") / (1.0 - " + knee + "), 0.5 * " + p + " / " + knee + ")");
    const auto stp = d ("stp", "pow(2.0, 1.0 + (1.0 - " + a + ") * 8.0)");
    const auto qz = d ("qz", "floor(" + p + " * " + stp + ") / " + stp);
    const auto saw = d ("saw", "wrap(select2(" + q + " < " + ks + ", 0.5 + 0.5 * (" + q + " - " + ks + ") / (1.0 - " + ks + "), 0.5 * " + q + " / " + ks + ") - 0.25)");
    const auto half = d ("half", "select2(" + q + " < 0.5, " + q + " - 0.5, " + q + ")");
    const auto rise = d ("rise", "select2(" + half + " < " + ks + ", 0.5, 0.5 * " + half + " / " + ks + ")");
    const auto sq = d ("sq", "wrap(select2(" + q + " < 0.5, 0.5 + " + rise + ", " + rise + ") - 0.25)");
    const auto pul = d ("pul", "wrap(select2(" + q + " < " + kp + ", 1.0, " + q + " / " + kp + ") - 0.25)");
    const auto x16 = d ("x16", "wrap(" + p + " * (1.0 + " + a + " * 15.0))"); // PD resonance and Formant
    const auto dep = d ("dep", "min(1.0, " + a + " * 4.0)");
    const auto w1 = "1.0 - " + p;
    const auto w2 = "1.0 - abs(2.0 * " + p + " - 1.0)";
    const auto w3 = "min(1.0, 2.0 * (1.0 - " + p + "))";
    const auto squ = d ("squ", "max(0.0, min(1.0, 0.5 + (" + p + " - 0.5) * (1.0 + " + a + " * 7.0)))");
    const auto pwOk = "(" + pw + " < 1.0)";

    const auto phase = selectN (m, { p, sync, bp, bm, "select2(" + pwOk + ", 0.0, " + pw + ")", mir, asy, qz, saw, sq, pul, x16, x16, x16, x16, squ });
    const auto gain = selectN (m, { "1.0", "1.0", "1.0", "1.0", "select2(" + pwOk + ", 0.0, 1.0)", "1.0", "1.0", "1.0", "1.0", "1.0", "1.0",
                                    "1.0 - " + dep + " * (1.0 - (" + w1 + "))", "1.0 - " + dep + " * (1.0 - (" + w2 + "))", "1.0 - " + dep + " * (1.0 - " + w3 + ")",
                                    "1.0 - " + dep + " * (0.5 + 0.5 * cos(TWOPI * " + p + "))", "1.0" });
    // Warp::harmonicStretch (raw amount, as ilanaSynth).
    const auto ar = g.knob[1];
    const auto stretch = selectN (m, { "1.0", "1.0 + " + ar + " * 7.0", "1.0 + " + ar + " * 2.0", "1.0 + " + ar + " * 2.0", "1.0 / (1.0 - " + ar + " * 0.95)",
                                       "1.0 + " + ar, "0.5 / (0.5 - " + ar + " * 0.47)", "1.0", "0.5 / " + ks, "0.5 / " + ks, "1.0 / " + kp,
                                       "1.0 + " + ar + " * 15.0", "1.0 + " + ar + " * 15.0", "1.0 + " + ar + " * 15.0", "1.0 + " + ar + " * 15.0", "1.0 + " + ar + " * 7.0" });
    g.out = { { d ("h", h + " * " + stretch), d ("p", "select2(" + on + ", " + p + ", " + phase + ")"),
                d ("g", gin + " * select2(" + on + ", 1.0, " + gain + ")") } };
}

void wtReadPart (PartGen& g)
{
    const int slot = tableSlotIn (g, 0);
    const auto in = g.connected[1] ? g.in[1] : notePhase (g);
    const auto& k = g.knob; // pos, level, pan
    const std::string sf = "soundfile(\"s" + std::to_string (slot) + "\", 1)";
    const auto st = std::to_string (Wavetable::frameSize + 3);
    auto d = [&g] (const char* n, const std::string& e) { return g.def (n, e); };
    // Wavetable::getLevelForFrequency: halve the harmonics until they fit under Nyquist.
    const auto lv = d ("lv", "int(max(0.0, min(" + std::to_string (Wavetable::numLevels - 1) + ".0, ceil(log(max(1e-9, "
                                 + std::to_string (Wavetable::numHarmonics) + ".0 * " + in[0] + " / (SR * 0.5))) / log(2.0) - 1e-9))))");
    const auto nf = d ("nf", "max(1, int((" + lv + ", 0) : " + sf + " : (_, !, !)) / " + st + ")");
    const auto sc = d ("sc", "max(0.0, min(1.0, " + k[0] + ")) * (" + nf + " - 1)");
    const auto f0 = d ("f0", "int(" + sc + ")");
    const auto f1 = d ("f1", "min(" + f0 + " + 1, " + nf + " - 1)");
    const auto ff = d ("ff", sc + " - " + f0);
    const auto sp = d ("sp", in[1] + " * " + std::to_string (Wavetable::frameSize) + ".0");
    const auto ix = d ("ix", "max(0, min(" + std::to_string (Wavetable::frameSize - 1) + ", int(" + sp + ")))");
    const auto fr = d ("fr", sp + " - " + ix);
    auto cubic = [&] (const std::string& f, const char* n)
    {
        std::string y[4];
        for (int t = 0; t < 4; ++t)
            y[t] = d ((std::string (n) + std::to_string (t)).c_str(), "(" + lv + ", " + f + " * " + st + " + " + ix + " + " + std::to_string (t) + ") : " + sf + " : (!, !, _)");
        return d (n, "0.5 * (2.0 * " + y[1] + " + (" + y[2] + " - " + y[0] + ") * " + fr + " + (2.0 * " + y[0] + " - 5.0 * " + y[1] + " + 4.0 * " + y[2] + " - " + y[3] + ") * "
                       + fr + " * " + fr + " + (3.0 * " + y[1] + " - " + y[0] + " - 3.0 * " + y[2] + " + " + y[3] + ") * " + fr + " * " + fr + " * " + fr + ")");
    };
    const auto v0 = cubic (f0, "va");
    const auto v1 = cubic (f1, "vb");
    const auto v = d ("v", "(" + v0 + " + (" + v1 + " - " + v0 + ") * " + ff + ") * " + in[2] + " * max(0.0, min(1.0, " + k[1] + "))");
    // The box's equal-power pan.
    const auto ang = d ("ang", "(max(-1.0, min(1.0, " + k[2] + ")) * 0.5 + 0.5) * PI * 0.5");
    g.out = { { v + " * cos(" + ang + ")", v + " * sin(" + ang + ")" } };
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

// ------------------------------------------------------------- CODE box
// The CODE box (roadmap step 2b): Faust source in the box's data, compiled
// like a split block. Its program sees freq, gate, vel, k1..k8 and the
// prelude (SR, PI, TWOPI, wrap); process takes up to four inputs (In L, In R,
// Mod A, Mod B, in that order) and gives up to three outputs (Out L, Out R,
// Mod Out; one output plays on both sides). Faust's libraries import when the
// plugin has them (jit::setLibraryDirectory).
const std::string& defaultCode()
{
    static const std::string c = R"FAUST(// CODE: Faust. You have freq, gate, vel, k1..k8, SR, PI, TWOPI, wrap(x).
// process takes up to 4 inputs (In L, In R, Mod A, Mod B) and gives up to
// 3 outputs (Out L, Out R, Mod Out). import("stdfaust.lib"); works too.
phase = (+(freq / SR) : wrap) ~ _;
tone = sin(TWOPI * phase) + k2 * sin(2.0 * TWOPI * phase);
process = tone * gate * (0.05 + 0.4 * k1);
)FAUST";
    return c;
}

namespace
{
std::string codeEnvironment (const std::string& user, const std::vector<std::pair<std::string, std::string>>& names)
{
    std::string e = "environment {\n";
    for (auto& [n, v] : names) e += n + " = " + v + ";\n";
    return e + user + "\n}";
}

std::string pick (int index, int count) // "(!, _, !)": one of count signals
{
    std::string s = "(";
    for (int i = 0; i < count; ++i) s += (i ? ", " : "") + std::string (i == index ? "_" : "!");
    return s + ")";
}

void codePart (PartGen& g)
{
    const auto& user = g.data.empty() ? defaultCode() : g.data;
    std::vector<std::pair<std::string, std::string>> names { { "freq", g.freq }, { "gate", g.gate }, { "vel", g.velocity } };
    std::vector<std::pair<std::string, std::string>> probeNames { { "freq", "440.0" }, { "gate", "0.0" }, { "vel", "0.0" } };
    for (int k = 0; k < 8; ++k)
    {
        names.push_back ({ "k" + std::to_string (k + 1), g.knob[(size_t) k] });
        probeNames.push_back ({ "k" + std::to_string (k + 1), "0.5" });
    }
    int ins = 0, outs = 0;
    std::string err;
    const auto probe = faustPrelude() + "u = " + codeEnvironment (user, probeNames) + ";\nprocess = u.process;\n";
    if (! jit::probe (probe, ins, outs, err))
    {
        // The first line of Faust's message, without the file name it gives.
        auto line = err.substr (0, err.find ('\n'));
        if (const auto c = line.rfind ("ERROR : "); c != std::string::npos) line = line.substr (c + 8);
        g.error = line.empty() ? "it doesn't compile" : line;
        return;
    }
    if (ins > 4) { g.error = "process takes " + std::to_string (ins) + " inputs (most 4: In L, In R, Mod A, Mod B)"; return; }
    if (outs > 3) { g.error = "process gives " + std::to_string (outs) + " outputs (most 3: Out L, Out R, Mod Out)"; return; }
    if (outs == 0) return;
    const auto env = g.def ("u", codeEnvironment (user, names));
    const std::string feed[4] { g.in[1][0], g.in[1][1], g.in[2][0], g.in[3][0] };
    std::string args;
    for (int i = 0; i < ins; ++i) args += (i ? ", " : "") + feed[i];
    const auto y = g.def ("y", ins > 0 ? "(" + args + ") : " + env + ".process" : env + ".process");
    auto ch = [&] (int i) { return outs == 1 ? y : "(" + y + " : " + pick (i, outs) + ")"; };
    g.out = { { ch (0), outs >= 2 ? ch (1) : ch (0) }, { outs >= 3 ? ch (2) : "0.0" } };
}
} // namespace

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

    auto names = [] (const juce::StringArray& a)
    {
        std::vector<std::string> v;
        for (auto& x : a) v.push_back (x.toStdString());
        return v;
    };
    auto choice = [] (std::string id, std::string name, std::vector<std::string> choices, int def)
    {
        ParamDef p = pknob (std::move (id), std::move (name), 0.0f, (float) choices.size() - 1.0f, (float) def);
        p.kind = ParamKind::Choice;
        p.choices = std::move (choices);
        return p;
    };
    {
        KindDef t;
        t.id = "wt_table"; t.name = "Table"; t.category = "Toolbox"; t.group = "WAVETABLE PARTS";
        t.outputs = { { "table", "Table", PortType::Table } };
        t.params = { choice ("table", "Table", Tables::names(), 0) };
        t.runMode = RunMode::PerNoteDefault;
        t.part = wtTablePart;
        c.push_back (t);
    }
    {
        KindDef t;
        t.id = "wt_spectral"; t.name = "Spectral"; t.category = "Toolbox"; t.group = "WAVETABLE PARTS";
        t.inputs = { { "table", "Table", PortType::Table } };
        t.outputs = { { "table", "Table", PortType::Table } };
        t.params = { choice ("mode", "Spectral", names (SpectralWarp::getNames()), 1), pknob ("amount", "Amount", 0, 1, 0.5f),
                     choice ("blend", "Frame Blend", { "Crossfade", "Spectral" }, 0) };
        t.runMode = RunMode::PerNoteDefault;
        t.part = wtSpectralPart;
        c.push_back (t);
    }
    {
        KindDef t;
        t.id = "wt_phase"; t.name = "Phase"; t.category = "Toolbox"; t.group = "WAVETABLE PARTS";
        t.inputs = { { "notes", "Notes", PortType::Notes }, { "pm", "FM In", PortType::Audio } };
        t.outputs = { { "phase", "Phase", PortType::Phase } };
        t.params = { psteps ("oct", "Octave", -4, 4, 0), psteps ("semi", "Semi", -24, 24, 0), pknob ("fine", "Fine", -100, 100, 0, "ct"),
                     pknob ("ratio", "Ratio", 0.0625f, 32.0f, 1.0f, "x", true) };
        t.runMode = RunMode::PerNoteDefault;
        t.part = wtPhasePart;
        c.push_back (t);
    }
    {
        KindDef t;
        t.id = "wt_warp"; t.name = "Warp"; t.category = "Toolbox"; t.group = "WAVETABLE PARTS";
        t.inputs = { { "phase", "Phase", PortType::Phase }, { "notes", "Notes", PortType::Notes } };
        t.outputs = { { "phase", "Phase", PortType::Phase } };
        std::vector<std::string> modes;
        const auto all = names (Warp::getStageTwoNames());
        for (int i = 0; i < 16 && i < (int) all.size(); ++i) modes.push_back (all[(size_t) i]); // not FM / Ring / FM Noise
        t.params = { choice ("mode", "Warp", modes, 1), pknob ("amount", "Amount", 0, 1, 0) };
        t.runMode = RunMode::PerNoteDefault;
        t.part = wtWarpPart;
        c.push_back (t);
    }
    {
        KindDef t;
        t.id = "wt_read"; t.name = "Table Read"; t.category = "Toolbox"; t.group = "WAVETABLE PARTS";
        t.inputs = { { "table", "Table", PortType::Table }, { "phase", "Phase", PortType::Phase }, { "notes", "Notes", PortType::Notes } };
        t.outputs = { { "out", "Out", PortType::Audio } };
        t.params = { pknob ("pos", "Position", 0, 1, 0), pknob ("level", "Level", 0, 1, 0.7f), pknob ("pan", "Pan", -1, 1, 0) };
        t.runMode = RunMode::PerNoteDefault;
        t.part = wtReadPart;
        c.push_back (t);
    }

    {
        KindDef t;
        t.id = "code"; t.name = "Code"; t.category = "Toolbox"; t.group = "CODE";
        t.inputs = { { "notes", "Notes", PortType::Notes }, { "in", "In", PortType::Audio },
                     { "mod_a", "Mod A", PortType::Mod }, { "mod_b", "Mod B", PortType::Mod } };
        t.outputs = { { "out", "Out", PortType::Audio }, { "mod_out", "Mod Out", PortType::Mod } };
        for (int k = 1; k <= 8; ++k) t.params.push_back (pknob ("k" + std::to_string (k), "K" + std::to_string (k), 0, 1, 0.5f));
        t.runMode = RunMode::PerNoteDefault;
        t.part = codePart;
        c.push_back (t);
    }
}

// ------------------------------------------------------------ splitting
bool canSplitMod (const std::string& kindId, const ModuleState* box); // ModParts.cpp
int splitModBox (Patch& patch, int boxId);

bool canSplit (const std::string& kindId, const ModuleState* box)
{
    return kindId == "fm" || kindId == "wavetable" || kindId == "modal_engine" || canSplitMod (kindId, box);
}

namespace
{
int splitWavetable (Patch& patch, int boxId);
int splitFm (Patch& patch, int boxId);
int splitModalEngine (Patch& patch, int boxId);
} // namespace

int splitBox (Patch& patch, int boxId)
{
    const auto* m = patch.find (boxId);
    if (m == nullptr) return 0;
    if (m->kind == "fm") return splitFm (patch, boxId);
    if (m->kind == "wavetable") return splitWavetable (patch, boxId);
    if (m->kind == "modal_engine") return splitModalEngine (patch, boxId);
    return splitModBox (patch, boxId);
}

namespace
{
// The Wavetable box as parts: Table -> Spectral -> Table Read, Phase -> Warp
// -> Warp -> Table Read. One voice: unison, chords, scale, fixed pitch, key
// level and the FM / Ring warps stay with the box (the group's name says so
// when the box used them). FEEDBACK becomes a cable from the Read back to the
// Phase's FM in (one sample late, as the box's Plain feedback).
int splitWavetable (Patch& patch, int boxId)
{
    const ModuleState src = *patch.find (boxId);
    const auto* kind = findKind ("wavetable");
    auto value = [&] (const std::string& id)
    {
        const auto f = src.params.find (id);
        if (f != src.params.end()) return f->second;
        const int p = kind->paramIndex (id);
        return p >= 0 ? kind->params[(size_t) p].def : 0.0f;
    };
    // Warp choices as the Warp part lists them (stage two's order, no FM / Ring / FM Noise).
    auto warpChoice = [] (int mode) { return mode < Warp::Fm ? mode : mode > Warp::Ring && mode < Warp::NoiseFm ? mode - 2 : -1; };
    const int w1 = warpChoice ((int) value ("warp"));
    const int w2c = (int) value ("warp2");
    const int w2 = w2c < 16 ? w2c : -1;
    bool lost = value ("unison") > 1.5f || value ("chord") > 0.5f || value ("scale") > 0.5f || value ("key_level") != 0.0f
                || (int) value ("tune") == OscTuning::Fixed || (int) value ("fm_mode") != 0 || value ("pitch") != 0.0f
                || (w1 < 0 && value ("warp_amt") > 0.0f) || (w2 < 0 && value ("warp2_amt") > 0.0f) || (int) value ("frame_blend") == FrameBlend::stepped;

    BoxGroup g;
    g.split = true;
    auto add = [&] (const char* k, float dx, float dy, const char* label)
    {
        const int id = patch.add (k, src.x + dx, src.y + dy);
        auto* m = patch.find (id);
        m->perNote = src.perNote;
        m->label = label;
        g.members.push_back (id);
        return id;
    };
    const int table = add ("wt_table", 0.0f, 0.0f, "TABLE");
    patch.set (table, "table", value ("table"));
    int tableOut = table;
    const int spectral = (int) value ("spectral");
    const bool blend = (int) value ("frame_blend") == FrameBlend::spectral;
    if (spectral > SpectralWarp::Off || blend)
    {
        const int sp = add ("wt_spectral", 250.0f, 0.0f, "SPECTRAL");
        patch.set (sp, "mode", (float) spectral);
        patch.set (sp, "amount", value ("spectral_amt"));
        patch.set (sp, "blend", blend ? 1.0f : 0.0f);
        patch.connect (table, "table", sp, "table", 1.0f);
        tableOut = sp;
    }
    const int phase = add ("wt_phase", 0.0f, 250.0f, "PHASE");
    patch.set (phase, "oct", value ("oct"));
    patch.set (phase, "semi", value ("semi"));
    patch.set (phase, "fine", value ("fine"));
    patch.set (phase, "ratio", (int) value ("tune") == OscTuning::Ratio ? value ("ratio") : 1.0f);
    int phaseOut = phase;
    std::vector<int> warps;
    if (w1 > 0)
    {
        const int w = add ("wt_warp", 250.0f, 250.0f, "WARP 1");
        patch.set (w, "mode", (float) w1);
        patch.set (w, "amount", value ("warp_amt"));
        patch.connect (phaseOut, "phase", w, "phase", 1.0f);
        phaseOut = w;
        warps.push_back (w);
    }
    if (w2 > 0)
    {
        const int w = add ("wt_warp", 500.0f, 250.0f, "WARP 2");
        patch.set (w, "mode", (float) w2);
        patch.set (w, "amount", value ("warp2_amt"));
        patch.connect (phaseOut, "phase", w, "phase", 1.0f);
        phaseOut = w;
        warps.push_back (w);
    }
    const int read = add ("wt_read", 760.0f, 120.0f, "READ");
    patch.set (read, "pos", value ("pos"));
    patch.set (read, "level", value ("level"));
    patch.set (read, "pan", value ("pan"));
    patch.connect (tableOut, "table", read, "table", 1.0f);
    patch.connect (phaseOut, "phase", read, "phase", 1.0f);
    if (const float fb = value ("feedback"); fb > 0.0f)
    {
        // The box feeds back its mono sum; the Read's pan halves it twice over.
        const float pan = std::clamp (value ("pan"), -1.0f, 1.0f);
        const float ang = (pan * 0.5f + 0.5f) * 1.5707964f;
        const float scale = 0.5f * (std::cos (ang) + std::sin (ang));
        patch.connect (read, "out", phase, "pm", fb / std::max (0.05f, scale));
    }

    std::vector<Cable> moved;
    for (auto& c : patch.cables)
        if (c.fromId == boxId || c.toId == boxId) moved.push_back (c);
    const float fmAmt = value ("fm_amt");
    for (auto& c : moved)
    {
        if (c.fromId == boxId) { connectLike (patch, c, read, "out", c.toId, c.toPort, c.depth); continue; }
        if (c.toPort == "notes")
        {
            connectLike (patch, c, c.fromId, c.fromPort, phase, "notes", c.depth);
            continue;
        }
        if (c.toPort == "fm") { if (fmAmt > 0.0f) connectLike (patch, c, c.fromId, c.fromPort, phase, "pm", c.depth * fmAmt); continue; }
        if (! c.toParam()) { lost = true; continue; } // the FM / Ring warps' source
        const auto p = c.paramId();
        if (p == "pos" || p == "level" || p == "pan") connectLike (patch, c, c.fromId, c.fromPort, read, "param:" + p, c.depth);
        else if (p == "oct" || p == "semi" || p == "fine" || p == "ratio") connectLike (patch, c, c.fromId, c.fromPort, phase, "param:" + p, c.depth);
        else if (p == "warp_amt" && w1 > 0) connectLike (patch, c, c.fromId, c.fromPort, warps.front(), "param:amount", c.depth);
        else if (p == "warp2_amt" && w2 > 0) connectLike (patch, c, c.fromId, c.fromPort, warps.back(), "param:amount", c.depth);
        else if (p == "spectral_amt" && tableOut != table) connectLike (patch, c, c.fromId, c.fromPort, tableOut, "param:amount", c.depth);
        else lost = true;
    }
    g.name = lost ? "Wavetable (split, 1 voice)" : "Wavetable (split)";
    patch.remove (boxId);
    g.id = patch.nextId++;
    g.x = src.x;
    g.y = src.y;
    patch.groups.push_back (g);
    return g.id;
}

// Roadmap step 4: the Modal Engine as three boxes, natively (not compiled):
// the box itself on OUTPUT String only (exciter and string, the bridge out),
// then Modal Engine Body (the body and its high-pass) and Modal Engine Room.
// The cuts are where nothing flows back (the bow reads the string, so they
// stay together; with BUZZ the string box keeps running its own body for
// the string to feel). A plain group, not a compiled block: each box is
// ilanaSynth's engine playing one stage, so the chain sounds as the box.
// Unison strings are summed before the body (the box's each have their own).
int splitModalEngine (Patch& patch, int boxId)
{
    ModuleState src = *patch.find (boxId);
    auto value = [&] (const std::string& id)
    {
        const auto f = src.params.find (id);
        if (f != src.params.end()) return f->second;
        const auto* kind = findKind ("modal_engine");
        const int p = kind->paramIndex (id);
        return p >= 0 ? kind->params[(size_t) p].def : 0.0f;
    };
    BoxGroup g;
    patch.set (boxId, "me_output", 1.0f);
    patch.find (boxId)->label = "STRING";
    auto add = [&] (const char* k, float dx, const char* label)
    {
        const int id = patch.add (k, src.x + dx, src.y);
        auto* m = patch.find (id);
        m->perNote = src.perNote;
        m->label = label;
        return id;
    };
    const int body = add ("me_body", 270.0f, "BODY");
    for (const char* k : { "me_body", "me_body_b", "me_morph", "modal_size" })
        if (const auto f = src.params.find (k); f != src.params.end()) patch.set (body, k, f->second);
    const int room = add ("me_room", 540.0f, "ROOM");
    g.members = { boxId, body, room };

    std::vector<Cable> moved;
    for (auto& c : patch.cables)
        if (c.fromId == boxId || c.toId == boxId) moved.push_back (c);
    for (auto& c : moved)
    {
        if (c.fromId == boxId)
        {
            patch.disconnect (c.fromId, c.fromPort, c.toId, c.toPort);
            connectLike (patch, c, room, "out", c.toId, c.toPort, c.depth);
            for (auto& cc : patch.cables)
                if (cc.fromId == room && cc.toId == c.toId && cc.toPort == c.toPort) { cc.tools = c.tools; cc.via = c.via; }
            continue;
        }
        if (c.toPort == "notes")
        {
            connectLike (patch, c, c.fromId, c.fromPort, body, "notes", c.depth);
            connectLike (patch, c, c.fromId, c.fromPort, room, "notes", c.depth);
            continue;
        }
        // The body's knobs move the Body box (and the string box's own body, for BUZZ).
        if (c.toParam())
            if (const auto p = c.paramId(); p == "me_body" || p == "me_body_b" || p == "me_morph" || p == "modal_size")
                connectLike (patch, c, c.fromId, c.fromPort, body, "param:" + p, c.depth);
    }
    patch.connect (boxId, "out", body, "in", 1.0f);
    patch.connect (body, "out", room, "in", 1.0f);
    const bool lanes = value ("unison") > 1.5f;
    g.name = lanes ? "Modal Engine (split, unison summed)" : "Modal Engine (split)";
    g.id = patch.nextId++;
    g.x = src.x;
    g.y = src.y;
    patch.groups.push_back (g);
    return g.id;
}

int splitFm (Patch& patch, int boxId)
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
        if (c.fromId == boxId) { connectLike (patch, c, vca, "out", c.toId, c.toPort, c.depth); continue; }
        if (! c.toParam()) // notes
        {
            for (int id : opId) connectLike (patch, c, c.fromId, c.fromPort, id, "notes", c.depth);
            continue;
        }
        const auto p = c.paramId();
        auto toOps = [&] (const std::string& knob) { for (int id : opId) connectLike (patch, c, c.fromId, c.fromPort, id, "param:" + knob, c.depth); };
        if (p == "level") connectLike (patch, c, c.fromId, c.fromPort, vca, "param:gain", c.depth);
        else if (p == "oct" || p == "semi" || p == "fine") toOps (p);
        else if (p == "feedback" && algo.feedbackOperator >= 0 && algo.feedbackOperator < ops)
            connectLike (patch, c, c.fromId, c.fromPort, opId[(size_t) algo.feedbackOperator], "param:feedback", c.depth);
        else if (p.rfind ("ratio", 0) == 0 || p.rfind ("level", 0) == 0)
        {
            const int o = std::atoi (p.c_str() + (p[0] == 'r' ? 5 : 5)) - 1;
            if (o >= 0 && o < ops) connectLike (patch, c, c.fromId, c.fromPort, opId[(size_t) o], "param:" + p.substr (0, 5), c.depth);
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
} // namespace
} // namespace ilm
