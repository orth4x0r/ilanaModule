// ilanaModule step 2: the compiler service. See Jit.h.
#include "Jit.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#if ILM_FAUST
 #include <faust/dsp/dsp.h>
 #include <faust/dsp/interpreter-dsp.h>
 #include <faust/dsp/llvm-dsp.h>
 #include <faust/gui/MapUI.h>
 #include <faust/gui/Soundfile.h>
#endif
#include <cstdlib>

namespace ilm::jit
{
Slot::~Slot()
{
    delete incoming.exchange (nullptr);
    delete outgoing.exchange (nullptr);
}

namespace
{
std::atomic<Mode> currentMode { Mode::Auto };
std::atomic<int> hits { 0 };
std::atomic<int> workerDelay { 0 };

std::recursive_mutex& faustLock()
{
    static std::recursive_mutex m;
    return m;
}

std::mutex& slotsLock()
{
    static std::mutex m;
    return m;
}

std::set<Slot*>& allSlots()
{
    static std::set<Slot*> s;
    return s;
}

uint64_t fnv1a (const std::string& s)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return h;
}

std::string& cacheFolder()
{
    static std::string folder;
    return folder;
}
std::mutex& cacheFolderLock()
{
    static std::mutex m;
    return m;
}
} // namespace

#if ILM_FAUST
namespace
{
// Compile options: double precision inside (FM phases, long envelopes);
// the plugin's buffers stay float.
// (Call under faustLock: the library folder is read here.)
std::string& libraryFolder()
{
    static std::string folder;
    return folder;
}
struct Args
{
    Args()
    {
        const std::lock_guard<std::recursive_mutex> l (faustLock());
        lib = libraryFolder();
        list.push_back ("-double");
        if (! lib.empty()) { list.push_back ("-I"); list.push_back (lib.c_str()); }
    }
    std::string lib;
    std::vector<const char*> list;
    int count() const { return (int) list.size(); }
    const char** data() { return list.data(); }
};

// Owns a factory; instances keep it alive.
struct Factory
{
    interpreter_dsp_factory* interp = nullptr;
    llvm_dsp_factory* llvm = nullptr;
    ~Factory()
    {
        const std::lock_guard<std::recursive_mutex> l (faustLock());
        if (llvm != nullptr) deleteDSPFactory (llvm);
        if (interp != nullptr) deleteInterpreterDSPFactory (interp);
    }
};

// A Soundfile over the caller's doubles (one channel).
class FaustSound final : public Sound
{
public:
    FaustSound (const double* data, int parts, int partLength)
    {
        sf = new Soundfile (1, 1, parts, true);
        auto** bufs = static_cast<double**> (sf->fBuffers);
        delete[] bufs[0];
        bufs[0] = const_cast<double*> (data);
        for (int p = 0; p < MAX_SOUNDFILE_PARTS; ++p)
        {
            const bool real = p < parts;
            sf->fLength[p] = real ? partLength : BUFFER_SIZE;
            sf->fOffset[p] = real ? p * partLength : parts * partLength;
            sf->fSR[p] = 48000;
        }
    }
    ~FaustSound() override
    {
        static_cast<double**> (sf->fBuffers)[0] = new double[1];
        delete sf;
    }
    Soundfile* sf = nullptr;
};

const FaustSound& silentSound()
{
    static const std::vector<double> zeros (BUFFER_SIZE, 0.0);
    static const FaustSound s (zeros.data(), 0, 0);
    return s;
}

// MapUI plus the program's soundfiles "s<N>".
struct InstanceUI final : public MapUI
{
    void addSoundfile (const char* label, const char*, Soundfile** zone) override
    {
        const std::string l (label);
        if (l.size() < 2 || l[0] != 's') return;
        const int slot = std::atoi (l.c_str() + 1);
        if (slot < 0 || slot > 1024) return;
        if ((int) sounds.size() <= slot) sounds.resize ((size_t) slot + 1);
        sounds[(size_t) slot].push_back (zone);
        *zone = silentSound().sf;
    }
    std::vector<std::vector<Soundfile**>> sounds;
};

class FaustInstance final : public Instance
{
public:
    FaustInstance (std::shared_ptr<Factory> f, ::dsp* d, bool isNative) : factory (std::move (f)), dsp (d), nat (isNative) {}
    ~FaustInstance() override { delete dsp; }
    void init (int sr) override
    {
        dsp->init (sr);
        if (! uiBuilt) { dsp->buildUserInterface (&ui); uiBuilt = true; }
        const int ni = dsp->getNumInputs(), no = dsp->getNumOutputs();
        din.assign ((size_t) std::max (1, ni) * maxFrames, 0.0);
        dout.assign ((size_t) std::max (1, no) * maxFrames, 0.0);
        inPtr.assign ((size_t) std::max (1, ni), nullptr);
        outPtr.assign ((size_t) std::max (1, no), nullptr);
        for (int i = 0; i < ni; ++i) inPtr[(size_t) i] = din.data() + (size_t) i * maxFrames;
        for (int o = 0; o < no; ++o) outPtr[(size_t) o] = dout.data() + (size_t) o * maxFrames;
    }
    void clear() override { dsp->instanceClear(); }
    // Compiled with -double, a Faust program's buffers are doubles (its
    // controls stay FAUSTFLOAT, float), whatever the headers say.
    void compute (int n, float** in, float** out) override
    {
        const int ni = (int) inPtr.size(), no = (int) outPtr.size();
        for (int i = 0; i < ni && i < dsp->getNumInputs(); ++i)
            if (in[i] != nullptr)
                for (int k = 0; k < n; ++k) inPtr[(size_t) i][k] = (double) in[i][k];
        dsp->compute (n, reinterpret_cast<FAUSTFLOAT**> (inPtr.data()), reinterpret_cast<FAUSTFLOAT**> (outPtr.data()));
        for (int o = 0; o < no && o < dsp->getNumOutputs(); ++o)
            for (int k = 0; k < n; ++k) out[o][k] = (float) outPtr[(size_t) o][k];
    }
    float* zone (const std::string& label) override { return ui.getParamZone (label); }
    void setSound (int slot, const Sound* sound) override
    {
        if (slot < 0 || slot >= (int) ui.sounds.size()) return;
        Soundfile* sf = sound != nullptr ? static_cast<const FaustSound*> (sound)->sf : silentSound().sf;
        for (auto* z : ui.sounds[(size_t) slot]) *z = sf;
    }
    double* doubleInput (int index) override { return index >= 0 && index < (int) inPtr.size() && index < dsp->getNumInputs() ? inPtr[(size_t) index] : nullptr; }
    int numInputs() const override { return dsp->getNumInputs(); }
    int numOutputs() const override { return dsp->getNumOutputs(); }
    bool native() const override { return nat; }

private:
    std::shared_ptr<Factory> factory; // before dsp: destroyed after it
    ::dsp* dsp = nullptr;
    InstanceUI ui;
    bool uiBuilt = false;
    std::vector<double> din, dout;
    std::vector<double*> inPtr, outPtr;
    bool nat = false;
};

class FaustProgram;

// The background worker: native builds, one at a time.
class Worker
{
public:
    static Worker& get()
    {
        static Worker w;
        return w;
    }
    void queue (std::shared_ptr<FaustProgram> p)
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            jobs.push_back (std::move (p));
            if (! thread.joinable()) thread = std::thread ([this] { run(); });
        }
        wake.notify_all();
    }
    bool waitIdle (int ms)
    {
        std::unique_lock<std::mutex> l (lock);
        return idle.wait_for (l, std::chrono::milliseconds (ms), [this] { return jobs.empty() && ! busy; });
    }
    ~Worker()
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            quit = true;
        }
        wake.notify_all();
        if (thread.joinable()) thread.join();
    }

private:
    void run();
    std::mutex lock;
    std::condition_variable wake, idle;
    std::deque<std::weak_ptr<FaustProgram>> jobs;
    std::thread thread;
    bool quit = false, busy = false;
};

class FaustProgram final : public Program, public std::enable_shared_from_this<FaustProgram>
{
public:
    explicit FaustProgram (const std::string& code) { text = code; }

    bool native() const override { return nativeFactory.load() != nullptr; }
    std::string nativeError() const override
    {
        const std::lock_guard<std::mutex> l (lock);
        return nativeErr;
    }
    double interpMs() const override { return msInterp; }
    double nativeMs() const override { return msNative.load(); }

    std::unique_ptr<Instance> make() override
    {
        std::shared_ptr<Factory> f;
        {
            const std::lock_guard<std::mutex> l (lock);
            f = nativeHolder != nullptr ? nativeHolder : interpHolder;
        }
        return makeFrom (f);
    }

    void attach (Slot* slot) override
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            slots.insert (slot);
        }
        const std::lock_guard<std::mutex> g (slotsLock());
        allSlots().insert (slot);
    }
    void detach (Slot* slot) override
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            slots.erase (slot);
        }
        const std::lock_guard<std::mutex> g (slotsLock());
        allSlots().erase (slot);
    }

    // Interpreter (or the disk cache's native build); returns false on a
    // Faust error (in err).
    bool buildFirst()
    {
        if (loadCached()) return true;
        if (mode() == Mode::NativeOnly)
        {
            buildNative();
            if (native()) return true;
            err = nativeErr;
            return false;
        }
        const auto t0 = std::chrono::steady_clock::now();
        std::string e;
        auto f = std::make_shared<Factory>();
        {
            const std::lock_guard<std::recursive_mutex> l (faustLock());
            Args args;
            f->interp = createInterpreterDSPFactoryFromString ("ilanaModule", text, args.count(), args.data(), e);
        }
        msInterp = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        if (f->interp == nullptr) { err = e.empty() ? "the interpreter could not build it" : e; return false; }
        interpHolder = std::move (f);
        return true;
    }

    void buildNative()
    {
        if (native()) return;
        const auto t0 = std::chrono::steady_clock::now();
        std::string e;
        auto f = std::make_shared<Factory>();
        {
            const std::lock_guard<std::recursive_mutex> l (faustLock());
            Args args;
            f->llvm = createDSPFactoryFromString ("ilanaModule", text, args.count(), args.data(), "", e, -1);
        }
        msNative = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        if (f->llvm == nullptr)
        {
            const std::lock_guard<std::mutex> l (lock);
            nativeErr = e.empty() ? "the native compile failed" : e;
            return;
        }
        saveCached (f->llvm);
        publish (std::move (f));
    }

private:
    std::unique_ptr<Instance> makeFrom (const std::shared_ptr<Factory>& f)
    {
        if (f == nullptr) return nullptr;
        ::dsp* d = nullptr;
        {
            const std::lock_guard<std::recursive_mutex> l (faustLock());
            d = f->llvm != nullptr ? static_cast<::dsp*> (f->llvm->createDSPInstance())
                                   : static_cast<::dsp*> (f->interp->createDSPInstance());
        }
        if (d == nullptr) return nullptr;
        return std::make_unique<FaustInstance> (f, d, f->llvm != nullptr);
    }

    void publish (std::shared_ptr<Factory> f)
    {
        std::set<Slot*> targets;
        {
            const std::lock_guard<std::mutex> l (lock);
            nativeHolder = f;
            nativeFactory.store (f->llvm);
            targets = slots;
        }
        // Each running copy gets its own native copy, made here, ready to swap.
        for (auto* s : targets)
        {
            auto inst = makeFrom (f);
            if (inst == nullptr) continue;
            inst->init (s->sampleRate.load());
            const std::lock_guard<std::mutex> l (lock);
            if (slots.count (s) == 0) continue; // detached meanwhile
            delete s->incoming.exchange (inst.release());
        }
    }

    std::string cachePath() const
    {
        std::string folder;
        {
            const std::lock_guard<std::mutex> l (cacheFolderLock());
            folder = cacheFolder();
        }
        if (folder.empty()) return {};
        std::string key = text;
        key += "|"; key += getCLibFaustVersion();
        key += "|"; key += getDSPMachineTarget();
        Args args;
        for (auto* a : args.list) { key += "|"; key += a; }
        char hex[17];
        std::snprintf (hex, sizeof (hex), "%016llx", (unsigned long long) fnv1a (key));
        return folder + "/" + hex + ".ilmjit";
    }

    bool loadCached()
    {
        const auto path = cachePath();
        if (path.empty()) return false;
        if (! std::ifstream (path).good()) return false;
        std::string e;
        auto f = std::make_shared<Factory>();
        {
            const std::lock_guard<std::recursive_mutex> l (faustLock());
            f->llvm = readDSPFactoryFromMachineFile (path, getDSPMachineTarget(), e);
        }
        if (f->llvm == nullptr) return false;
        ++hits;
        const std::lock_guard<std::mutex> l (lock);
        nativeHolder = f;
        nativeFactory.store (f->llvm);
        return true;
    }

    void saveCached (llvm_dsp_factory* f)
    {
        const auto path = cachePath();
        if (path.empty()) return;
        const std::lock_guard<std::recursive_mutex> l (faustLock());
        writeDSPFactoryToMachineFile (f, path, getDSPMachineTarget());
    }

    mutable std::mutex lock;
    std::shared_ptr<Factory> interpHolder, nativeHolder;
    std::atomic<llvm_dsp_factory*> nativeFactory { nullptr };
    std::set<Slot*> slots;
    std::string nativeErr;
    double msInterp = 0.0;
    std::atomic<double> msNative { 0.0 };
};

void Worker::run()
{
    for (;;)
    {
        std::shared_ptr<FaustProgram> job;
        {
            std::unique_lock<std::mutex> l (lock);
            busy = false;
            idle.notify_all();
            wake.wait (l, [this] { return quit || ! jobs.empty(); });
            if (quit) return;
            job = jobs.front().lock();
            jobs.pop_front();
            busy = job != nullptr;
        }
        if (job != nullptr)
        {
            if (const int ms = workerDelay.load(); ms > 0) std::this_thread::sleep_for (std::chrono::milliseconds (ms));
            job->buildNative();
        }
    }
}

std::mutex& programsLock()
{
    static std::mutex m;
    return m;
}
std::map<std::string, std::weak_ptr<FaustProgram>>& programs()
{
    static std::map<std::string, std::weak_ptr<FaustProgram>> p;
    return p;
}

class FailedProgram final : public Program
{
public:
    FailedProgram (const std::string& code, const std::string& why) { text = code; err = why; }
    bool native() const override { return false; }
    std::string nativeError() const override { return err; }
    double interpMs() const override { return 0.0; }
    double nativeMs() const override { return 0.0; }
    std::unique_ptr<Instance> make() override { return nullptr; }
    void attach (Slot*) override {}
    void detach (Slot*) override {}
};
} // namespace

bool available() { return true; }

std::shared_ptr<Program> compile (const std::string& code)
{
    {
        const std::lock_guard<std::mutex> l (programsLock());
        auto& map = programs();
        for (auto it = map.begin(); it != map.end();) // drop the dead
            it = it->second.expired() ? map.erase (it) : std::next (it);
        if (auto it = map.find (code); it != map.end())
            if (auto p = it->second.lock()) return p;
    }
    auto p = std::make_shared<FaustProgram> (code);
    if (! p->buildFirst())
        return std::make_shared<FailedProgram> (code, p->error());
    if (! p->native() && mode() == Mode::Auto) Worker::get().queue (p);
    const std::lock_guard<std::mutex> l (programsLock());
    programs()[code] = p;
    return p;
}

bool waitIdle (int milliseconds) { return Worker::get().waitIdle (milliseconds); }

bool probe (const std::string& code, int& inputs, int& outputs, std::string& error)
{
    const std::lock_guard<std::recursive_mutex> l (faustLock());
    Args args;
    std::string e;
    auto* f = createInterpreterDSPFactoryFromString ("ilanaModuleProbe", code, args.count(), args.data(), e);
    if (f == nullptr) { error = e.empty() ? "it doesn't compile" : e; return false; }
    auto* d = f->createDSPInstance();
    inputs = d != nullptr ? d->getNumInputs() : 0;
    outputs = d != nullptr ? d->getNumOutputs() : 0;
    delete d;
    deleteInterpreterDSPFactory (f);
    return true;
}

void setLibraryDirectory (const std::string& folder)
{
    const std::lock_guard<std::recursive_mutex> l (faustLock());
    libraryFolder() = folder;
}

std::unique_ptr<Sound> makeSound (const double* data, int parts, int partLength)
{
    return std::make_unique<FaustSound> (data, std::clamp (parts, 0, MAX_SOUNDFILE_PARTS), partLength);
}
int silenceFrames() { return BUFFER_SIZE; }

#else // no libfaust in this build

namespace
{
class NoProgram final : public Program
{
public:
    explicit NoProgram (const std::string& code) { text = code; err = "no compiler in this build (libfaust)"; }
    bool native() const override { return false; }
    std::string nativeError() const override { return err; }
    double interpMs() const override { return 0.0; }
    double nativeMs() const override { return 0.0; }
    std::unique_ptr<Instance> make() override { return nullptr; }
    void attach (Slot*) override {}
    void detach (Slot*) override {}
};
} // namespace

bool available() { return false; }
std::shared_ptr<Program> compile (const std::string& code) { return std::make_shared<NoProgram> (code); }
bool waitIdle (int) { return true; }
std::unique_ptr<Sound> makeSound (const double*, int, int) { return std::make_unique<Sound>(); }
bool probe (const std::string&, int&, int&, std::string& error) { error = "no compiler in this build (libfaust)"; return false; }
void setLibraryDirectory (const std::string&) {}
int silenceFrames() { return 1024; }
#endif

void setMode (Mode m) { currentMode.store (m); }
Mode mode() { return currentMode.load(); }
int diskHits() { return hits.load(); }
void setWorkerDelay (int milliseconds) { workerDelay.store (milliseconds); }

void setCacheDirectory (const std::string& folder)
{
    const std::lock_guard<std::mutex> l (cacheFolderLock());
    cacheFolder() = folder;
}

void collect()
{
    const std::lock_guard<std::mutex> g (slotsLock());
    for (auto* s : allSlots())
        delete s->outgoing.exchange (nullptr);
}
} // namespace ilm::jit
