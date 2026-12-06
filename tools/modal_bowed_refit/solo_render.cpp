// Renders Modal Bowed notes for the Spitfire Solo Strings refit (2026-12-06, solo.py):
// the engine alone at the Physical card's defaults (as size_level.cpp), one
// float32 mono file per note and seed, 48 kHz, the note on at 0.
//
//   g++ -O2 -std=c++20 -Isrc -Ibuild/_deps/juce-src/modules -DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 \
//       -DJUCE_STANDALONE_APPLICATION=1 -DNDEBUG tools/modal_bowed_refit/solo_render.cpp -o solo_render -lpthread
//   ./solo_render OUTDIR SIZE PIZZ HELD SECONDS SEEDS MIDIS [SIZELEVEL] [VELOCITY]
//
// SEEDS and MIDIS are comma lists (seed k is written OUTDIR/<midi>_<k>.f32).
// SIZELEVEL 1 keeps SIZE's loudness correction on (default off).

#include "dsp/ModalBowed.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace juce
{
    this_will_fail_to_link_if_some_of_your_compile_units_are_built_in_release_mode::this_will_fail_to_link_if_some_of_your_compile_units_are_built_in_release_mode() noexcept {}
}

static std::vector<double> list (const char* s)
{
    std::vector<double> v;
    std::stringstream in (s);
    std::string item;
    while (std::getline (in, item, ','))
        if (! item.empty())
            v.push_back (std::atof (item.c_str()));
    return v;
}

int main (int argc, char** argv)
{
    if (argc < 8)
    {
        std::fprintf (stderr, "usage: solo_render OUTDIR SIZE PIZZ HELD SECONDS SEEDS MIDIS [SIZELEVEL] [VELOCITY]\n");
        return 2;
    }
    const std::string outDir = argv[1];
    const auto size = std::atof (argv[2]);
    const auto pizz = std::atoi (argv[3]) != 0;
    const auto held = std::atof (argv[4]), seconds = std::atof (argv[5]);
    const auto seeds = list (argv[6]), midis = list (argv[7]);
    const auto sizeLevel = argc > 8 && std::atoi (argv[8]) != 0;
    const auto velocity = argc > 9 ? (float) std::atof (argv[9]) : 0.8f;
    constexpr double rate = 48000.0;
    {
        ModalBowed warm;
        warm.prepare (rate);
        ModalBowedLayers::waitUntilBuilt();
    }
    const int jobs = (int) (seeds.size() * midis.size());
    std::atomic<int> next { 0 };
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < std::max (1u, std::thread::hardware_concurrency()); ++t)
        pool.emplace_back ([&]
        {
            for (int j; (j = next++) < jobs;)
            {
                const auto midi = midis[(size_t) j / seeds.size()];
                const auto k = (int) ((size_t) j % seeds.size());
                auto m = std::make_unique<ModalBowed>();
                m->prepare (rate);
                m->setSizeLevel (sizeLevel);
                m->setShape ((float) size, std::getenv ("SCALE") ? (float) std::atof (std::getenv ("SCALE")) : 1.0f);
                m->setParams (0.75f, 0.35f, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, pizz, false, 0.5f, 0.0f);
                m->setNote (440.0 * std::pow (2.0, (midi - 69) / 12.0));
                m->trigger (velocity, (float) seeds[(size_t) k]);
                const auto total = (int) (seconds * rate), on = (int) (held * rate);
                std::vector<float> y ((size_t) total);
                for (int i = 0; i < total; ++i)
                    y[(size_t) i] = m->process (0.0f, i < on);
                char path[1024];
                std::snprintf (path, sizeof (path), "%s/%d_%d.f32", outDir.c_str(), (int) midi, k);
                if (auto* f = std::fopen (path, "wb"))
                {
                    std::fwrite (y.data(), sizeof (float), y.size(), f);
                    std::fclose (f);
                }
            }
        });
    for (auto& t : pool)
        t.join();
    return 0;
}
