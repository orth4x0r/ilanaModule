// ilanaModule step 0 bench: how long the test patch takes to compile with
// each libfaust backend, what it costs to run, and whether the two backends
// sound the same. No JUCE, no audio device.
//
//   ilanaModuleProofBench [patch.dsp]
//
// Prints a small table; the same numbers show live in the plugin.
#include "FaustEngine.h"

#include <cstdio>
#include <fstream>
#include <sstream>

using namespace ilanamodule;

static double median (std::vector<double> v)
{
    std::sort (v.begin(), v.end());
    return v.empty() ? 0.0 : v[v.size() / 2];
}

int main (int argc, char** argv)
{
    std::string code = defaultPatch();
    if (argc > 1)
    {
        std::ifstream f (argv[1]);
        std::stringstream ss; ss << f.rdbuf();
        code = ss.str();
    }
    const int sr = 48000, voices = 8, runs = 7;
    std::printf ("libfaust %s, %d voices, %d Hz, median of %d runs\n\n", getCLibFaustVersion(), voices, sr, runs);
    std::printf ("%-12s %10s %12s %12s %14s %14s\n", "backend", "first ms", "compile ms", "+voices ms", "x real time", "% of a core");

    std::vector<float> renders[2];
    for (Backend b : { Backend::Interp, Backend::Llvm })
    {
        std::vector<double> compile, total;
        std::unique_ptr<Engine> keep;
        double first = 0.0;
        for (int r = 0; r < runs; ++r)
        {
            // libfaust reuses a factory for code it has seen (keyed by a hash
            // of the code), so each run changes the default gain a hair to
            // force a real compile. A plugin edit is always new code too.
            std::string variant = code;
            const auto at = variant.find ("0.5, 0, 1");
            if (at != std::string::npos)
                variant.replace (at, 3, std::to_string (0.5 + 1e-6 * (r + (b == Backend::Llvm ? 100 : 0))).substr (0, 8));
            std::string err;
            auto e = Engine::build (b, variant, voices, sr, err);
            if (e == nullptr) { std::printf ("%s failed: %s\n", backendName (b), err.c_str()); return 1; }
            if (r == 0) first = e->compileMs;
            compile.push_back (e->compileMs);
            total.push_back (e->totalMs);
            keep = std::move (e);
        }
        // Speed: the fixed phrase (8 notes stacked one by one, released at 5 s), 10 s of audio.
        const double seconds = 10.0;
        const auto t0 = std::chrono::steady_clock::now();
        auto out = renderPhrase (*keep, sr, seconds);
        const double wall = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        const double realtime = seconds / wall;      // how many times faster than real time
        const double core = 100.0 / realtime;        // the phrase: up to 8 notes, released half way
        renders[b == Backend::Llvm ? 1 : 0] = renderPhrase (*keep, sr, 2.0);
        std::printf ("%-12s %10.2f %12.2f %12.2f %13.0fx %13.3f%%\n", backendName (b), first, median (compile),
                     median (total) - median (compile), realtime, core);
    }
    const double diff = differenceDb (renders[0], renders[1]);
    std::printf ("\ninterpreter vs LLVM, 2 s phrase: max difference %.1f dB (plan target: below -120 dB) -> %s\n", diff,
                 diff < -120.0 ? "PASS" : "FAIL");
    return diff < -120.0 ? 0 : 2;
}
