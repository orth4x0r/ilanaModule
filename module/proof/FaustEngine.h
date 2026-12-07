// ilanaModule step 0: compile a Faust patch while the plugin runs.
//
// One Engine = one compiled patch: a factory plus a fixed pool of voice
// instances. Two backends from the same libfaust:
//   Interp: libfaust's interpreter. Compiles in milliseconds, runs slower.
//   Llvm:   libfaust's LLVM JIT. Takes longer to compile, native speed.
// The plan's "instant interpreter + background compile" is: build Interp,
// swap it in, then build Llvm on the same background thread and swap again.
//
// Nothing here touches JUCE, so the bench (ProofBench.cpp) and the plugin
// share it. Factory and instance creation and deletion are NOT real-time
// safe: only the audio thread's render() calls are.
#pragma once

#include <faust/dsp/dsp.h>
#include <faust/dsp/interpreter-dsp.h>
#include <faust/dsp/llvm-dsp.h>
#include <faust/gui/MapUI.h>

#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ilanamodule
{
enum class Backend { Interp, Llvm };

// libfaust keeps global compiler state: two compiles at once (two plugin
// instances in one Live set, or a compile racing a factory delete) crash in
// its parser. Every factory create and delete in the process takes this lock.
inline std::recursive_mutex& faustLock()
{
    static std::recursive_mutex m;
    return m;
}

inline const char* backendName (Backend b) { return b == Backend::Interp ? "interpreter" : "LLVM JIT"; }

// The step 0 test patch: two-operator FM, written with Faust primitives only
// so no library files have to ship with the plugin. Output 0 = the carrier
// (main out), output 1 = the modulator alone (OUT 2, the multi-out test).
inline const char* defaultPatch()
{
    return R"FAUST(declare name "proof-fm";
SR    = min(192000.0, max(1.0, fconstant(int fSamplingFreq, <math.h>)));
PI    = 3.14159265358979;
freq  = nentry("freq", 440, 20, 20000, 0.01);
gain  = nentry("gain", 0.5, 0, 1, 0.001);
gate  = button("gate");
ratio = hslider("ratio", 2, 0.25, 8, 0.01);
index = hslider("index", 3, 0, 20, 0.01);
wrap(x)   = x - floor(x);
phasor(f) = (+(f / SR) : wrap) ~ _;
env       = gate : (*(1 - c) : + ~ *(c)) with { c = select2(gate > 0, 0.9997, 0.995); };
modOsc    = sin(2 * PI * phasor(freq * ratio));
carrier   = sin(2 * PI * phasor(freq) + index * env * modOsc);
process   = carrier * env * gain, modOsc * env * gain * 0.5;
)FAUST";
}

struct Voice
{
    std::unique_ptr<dsp> instance;
    MapUI ui;
    FAUSTFLOAT* freq = nullptr;
    FAUSTFLOAT* gain = nullptr;
    FAUSTFLOAT* gate = nullptr;
    FAUSTFLOAT* ratio = nullptr;
    FAUSTFLOAT* index = nullptr;
    int note = -1;          // -1 = free
    int releaseLeft = 0;    // samples until a released voice counts as free
    unsigned age = 0;       // for stealing the oldest
};

class Engine
{
public:
    ~Engine()
    {
        const std::lock_guard<std::recursive_mutex> lock (faustLock());
        voices.clear(); // instances before their factory
        if (llvmFactory != nullptr) deleteDSPFactory (llvmFactory);
        if (interpFactory != nullptr) deleteInterpreterDSPFactory (interpFactory);
    }

    // Builds the factory and `numVoices` instances. Returns nullptr and fills
    // `error` on a Faust error. compileMs = factory only; totalMs includes
    // making and initialising the voices.
    static std::unique_ptr<Engine> build (Backend backend, const std::string& code, int numVoices,
                                          int sampleRate, std::string& error)
    {
        using clock = std::chrono::steady_clock;
        auto e = std::unique_ptr<Engine> (new Engine());
        e->backend = backend;
        const std::unique_lock<std::recursive_mutex> lock (faustLock());
        const auto t0 = clock::now(); // after the lock: compile time, not waiting time
        const char* argv[] = { "-single" };
        if (backend == Backend::Interp)
            e->interpFactory = createInterpreterDSPFactoryFromString ("ilanaModuleProof", code, 1, argv, error);
        else
            e->llvmFactory = createDSPFactoryFromString ("ilanaModuleProof", code, 1, argv, "", error, -1);
        const auto t1 = clock::now();
        if (e->interpFactory == nullptr && e->llvmFactory == nullptr)
            return nullptr;

        for (int i = 0; i < numVoices; ++i)
        {
            auto v = std::make_unique<Voice>();
            v->instance.reset (e->interpFactory != nullptr ? static_cast<dsp*> (e->interpFactory->createDSPInstance())
                                                           : static_cast<dsp*> (e->llvmFactory->createDSPInstance()));
            if (v->instance == nullptr) { error = "could not create a voice"; return nullptr; }
            v->instance->init (sampleRate);
            v->instance->buildUserInterface (&v->ui);
            v->freq = v->ui.getParamZone ("freq");
            v->gain = v->ui.getParamZone ("gain");
            v->gate = v->ui.getParamZone ("gate");
            v->ratio = v->ui.getParamZone ("ratio");
            v->index = v->ui.getParamZone ("index");
            e->voices.push_back (std::move (v));
        }
        const auto t2 = clock::now();
        e->numInputs = e->voices.empty() ? 0 : e->voices[0]->instance->getNumInputs();
        e->numOutputs = e->voices.empty() ? 0 : e->voices[0]->instance->getNumOutputs();
        e->compileMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
        e->totalMs = std::chrono::duration<double, std::milli> (t2 - t0).count();
        e->releaseSamples = sampleRate * 2;
        return e;
    }

    // ---- audio thread ----
    void noteOn (int note, float velocity)
    {
        Voice* pick = nullptr;
        for (auto& v : voices) if (v->note < 0) { pick = v.get(); break; }
        if (pick == nullptr) // steal the oldest
            for (auto& v : voices) if (pick == nullptr || v->age < pick->age) pick = v.get();
        if (pick->note >= 0 || pick->releaseLeft > 0)
            pick->instance->instanceClear();
        pick->note = note;
        pick->releaseLeft = 0;
        pick->age = ++ageCounter;
        set (pick->freq, 440.0f * std::pow (2.0f, (float) (note - 69) / 12.0f));
        set (pick->gain, 0.25f * velocity);
        set (pick->gate, 1.0f);
    }

    void noteOff (int note)
    {
        for (auto& v : voices)
            if (v->note == note && v->releaseLeft == 0)
            {
                set (v->gate, 0.0f);
                v->releaseLeft = releaseSamples;
            }
    }

    void allNotesOff()
    {
        for (auto& v : voices) { set (v->gate, 0.0f); v->note = -1; v->releaseLeft = 0; v->instance->instanceClear(); }
    }

    void setShared (float ratio, float index)
    {
        for (auto& v : voices) { set (v->ratio, ratio); set (v->index, index); }
    }

    bool anyActive() const
    {
        for (auto& v : voices) if (v->note >= 0) return true;
        return false;
    }

    // Adds every active voice into out[0..numOut) (each numSamples long,
    // already zeroed by the caller). scratch must hold numOutputs buffers of
    // at least numSamples.
    void render (float* const* out, int numOut, int numSamples, std::vector<std::vector<float>>& scratch)
    {
        if (numOutputs <= 0) return;
        if ((int) scratch.size() < numOutputs) return;
        float* tmp[8] {};
        for (int c = 0; c < numOutputs && c < 8; ++c) tmp[c] = scratch[(size_t) c].data();
        for (auto& v : voices)
        {
            if (v->note < 0) continue;
            v->instance->compute (numSamples, nullptr, tmp);
            for (int c = 0; c < numOut && c < numOutputs; ++c)
                for (int i = 0; i < numSamples; ++i) out[c][i] += tmp[c][i];
            if (v->releaseLeft > 0)
            {
                v->releaseLeft -= numSamples;
                if (v->releaseLeft <= 0) { v->releaseLeft = 0; v->note = -1; }
            }
        }
    }

    Backend backend = Backend::Interp;
    double compileMs = 0.0, totalMs = 0.0;
    int numInputs = 0, numOutputs = 0;

private:
    Engine() = default;
    static void set (FAUSTFLOAT* z, float v) { if (z != nullptr) *z = (FAUSTFLOAT) v; }

    interpreter_dsp_factory* interpFactory = nullptr;
    llvm_dsp_factory* llvmFactory = nullptr;
    std::vector<std::unique_ptr<Voice>> voices;
    unsigned ageCounter = 0;
    int releaseSamples = 96000;
};

// Renders one fixed phrase through an engine (used for the identity check
// between backends and by the bench). Returns the main-out samples.
inline std::vector<float> renderPhrase (Engine& e, int sampleRate, double seconds, int blockSize = 256)
{
    const int total = (int) (seconds * sampleRate);
    std::vector<float> outL ((size_t) total, 0.0f), outR ((size_t) total, 0.0f);
    std::vector<std::vector<float>> scratch ((size_t) std::max (2, e.numOutputs), std::vector<float> ((size_t) blockSize));
    e.allNotesOff();
    e.setShared (2.0f, 3.0f);
    const int notes[] = { 48, 55, 60, 64, 67, 71, 74, 79 };
    for (int pos = 0, n = 0; pos < total; pos += blockSize)
    {
        const int len = std::min (blockSize, total - pos);
        if (n < 8 && pos >= n * sampleRate / 8) e.noteOn (notes[n++], 0.8f);
        if (pos >= total / 2 && pos < total / 2 + blockSize) for (int k : notes) e.noteOff (k);
        float* out[2] = { outL.data() + pos, outR.data() + pos };
        e.render (out, 2, len, scratch);
    }
    return outL;
}

// Largest sample difference between two renders, in dB relative to the
// louder render's peak (-inf when identical).
inline double differenceDb (const std::vector<float>& a, const std::vector<float>& b)
{
    double peak = 1e-12, diff = 0.0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i)
    {
        peak = std::max (peak, (double) std::max (std::abs (a[i]), std::abs (b[i])));
        diff = std::max (diff, (double) std::abs (a[i] - b[i]));
    }
    return diff <= 0.0 ? -400.0 : 20.0 * std::log10 (diff / peak);
}
} // namespace ilanamodule
