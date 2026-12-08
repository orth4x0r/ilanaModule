// ilanaModule step 2: the compiler service (libfaust).
//
// A split block (Split.h) is written out as one Faust program. compile()
// returns at once with libfaust's interpreter build (a few ms), so an edited
// block plays straight away; a worker thread then builds the native (LLVM JIT)
// copy and hands it to every running copy of the block (Slot), which swaps at
// its next note or with a short crossfade. Native builds are cached on disk,
// keyed by the program's text, so a preset opens on native code.
//
// libfaust keeps global compiler state: every factory create and delete in
// the process takes one lock (two at once crash its parser; step 0).
//
// Built without libfaust (ILM_FAUST undefined) every compile fails with "no
// compiler in this build" and split blocks are silent.
#pragma once

#include <atomic>
#include <memory>
#include <string>

namespace ilm::jit
{
// Sample data a program reads with soundfile("s<N>", 1) (a wavetable's mip
// levels as parts). It reads the caller's doubles, which must outlive it.
class Sound
{
public:
    virtual ~Sound() = default;
};
// parts back to back, each partLength frames, then at least silenceFrames()
// zeros (Faust's parts past the last read silence there).
std::unique_ptr<Sound> makeSound (const double* data, int parts, int partLength);
int silenceFrames();
// One running copy of a program (a Faust dsp instance).
class Instance
{
public:
    static constexpr int maxFrames = 64;
    virtual ~Instance() = default;
    virtual void init (int sampleRate) = 0;     // not real time safe
    virtual void clear() = 0;                   // state to zero (real time safe)
    // n <= maxFrames; the program runs in double precision inside. An input
    // whose pointer is nullptr reads its double buffer (doubleInput) as filled.
    virtual void compute (int n, float** in, float** out) = 0;
    virtual double* doubleInput (int index) = 0;
    virtual float* zone (const std::string& label) = 0; // a control (float even under -double), nullptr if none
    // Points the program's soundfile("s<slot>", 1) at a sound (nullptr: silence).
    // Real time safe; the sound must outlive its use.
    virtual void setSound (int slot, const Sound* sound) = 0;
    virtual int numInputs() const = 0;
    virtual int numOutputs() const = 0;
    virtual bool native() const = 0;
};

// Where a running copy picks up the native build. The worker fills incoming
// (made and initialised at sampleRate); the audio thread takes it and leaves
// the old copy in outgoing; collect() frees that on the message thread.
struct Slot
{
    std::atomic<Instance*> incoming { nullptr };
    std::atomic<Instance*> outgoing { nullptr };
    std::atomic<int> sampleRate { 48000 };
    ~Slot();
};

class Program
{
public:
    virtual ~Program() = default;
    const std::string& code() const { return text; }
    // The interpreter's compile error (empty = it compiled).
    const std::string& error() const { return err; }
    bool ok() const { return err.empty(); }
    // The native build is in (from the worker or the disk cache).
    virtual bool native() const = 0;
    // The native build failed: why (the block stays on the interpreter).
    virtual std::string nativeError() const = 0;
    // Milliseconds the interpreter and the native compile took (0 = not run).
    virtual double interpMs() const = 0;
    virtual double nativeMs() const = 0;
    // A new copy on the best build there is now (message thread; nullptr if
    // the program didn't compile).
    virtual std::unique_ptr<Instance> make() = 0;
    // Message thread: a running copy that wants the native build.
    virtual void attach (Slot* slot) = 0;
    virtual void detach (Slot* slot) = 0;

protected:
    std::string text, err;
};

enum class Mode
{
    Auto,        // interpreter now, native in the background (the plugin)
    InterpOnly,  // never build native (tests)
    NativeOnly   // build native at once, on the calling thread (tests, offline)
};

bool available();
void setMode (Mode mode);
Mode mode();
// Faust's libraries (stdfaust.lib ...) for import(): "" = none.
void setLibraryDirectory (const std::string& folder);
// Compiles a program on the interpreter only to learn its inputs and outputs
// (message thread; nothing is kept). False and why if it doesn't compile.
bool probe (const std::string& code, int& inputs, int& outputs, std::string& error);
// Where native builds are cached ("" = no disk cache).
void setCacheDirectory (const std::string& folder);
// Compiles (or finds in memory) a program for this Faust text.
std::shared_ptr<Program> compile (const std::string& code);
// Message thread: frees what running copies swapped out.
void collect();
// Waits until the worker has nothing queued (an offline bounce waits for
// native code). Returns false on timeout.
bool waitIdle (int milliseconds);
// How many native builds came from the disk cache (tests).
int diskHits();
// Tests: the worker waits this long before each native build.
void setWorkerDelay (int milliseconds);
} // namespace ilm::jit
