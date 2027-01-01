#pragma once

#include "Module.h"
#include "dsp/StepFade.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ilm
{
// A menu or a switch turned while a box sounds (another filter type, effect
// algorithm, body; ON / OFF) cuts from one sound to another. Every box's audio
// outputs pass through here, so the cut is heard as a fade of 128 samples from
// where the old sound was heading (src/dsp/StepFade.h). Free while nothing turns.
class BoxSwap
{
public:
    void prepare (const KindDef& kind, int instances)
    {
        switches.clear();
        for (size_t p = 0; p < kind.params.size(); ++p)
            if (kind.params[p].kind != ParamKind::Continuous)
                switches.push_back ((int) p);
        int audioPorts = 0;
        for (const auto& port : kind.outputs)
            if (port.type == PortType::Audio)
                ++audioPorts;
        if (audioPorts == 0)
            switches.clear();
        seen.assign ((size_t) instances, 0);
        fades.assign (switches.empty() ? 0 : (size_t) (instances * audioPorts), {});
        ports = audioPorts;
    }

    // The instance starts from nothing (a new note): its next settings are its first.
    void forget (int instance)
    {
        seen[(size_t) instance] = 0;
        for (int p = 0; p < ports && ! fades.empty(); ++p)
            for (auto& fade : fades[(size_t) (instance * ports + p)])
                fade.reset();
    }

    // Before the box runs: the outputs still hold the step before (lastN samples).
    void look (int instance, const float* params, const ProcessArgs& args, int lastN)
    {
        if (switches.empty())
            return;
        std::uint32_t key = 2166136261u;
        for (const int p : switches)
            key = (key ^ (std::uint32_t) (int) std::lround (params[p])) * 16777619u;
        key |= 1u; // (0: none yet)
        auto& was = seen[(size_t) instance];
        if (was != 0 && was != key && lastN > 0)
            eachFade (instance, args, [lastN] (StepFade& fade, const float* out)
            {
                if (fade.running()) // (turned again at once: the fade under way covers it)
                    return;
                fade.remember (out[lastN > 1 ? lastN - 2 : 0], out[lastN - 1]);
                fade.swapped();
            });
        was = key;
    }

    // After it ran.
    void fade (int instance, const ProcessArgs& args)
    {
        if (! switches.empty())
            eachFade (instance, args, [&args] (StepFade& fade, float* out)
            {
                for (int i = 0; i < args.n && fade.running(); ++i)
                    out[i] = fade.process (out[i]);
            });
    }

private:
    template <typename Fn>
    void eachFade (int instance, const ProcessArgs& args, Fn&& fn)
    {
        auto* mine = fades.data() + instance * ports;
        for (int p = 0, port = 0; port < ports; ++p)
            if (args.audioOut[p][0] != nullptr)
            {
                for (int c = 0; c < 2; ++c)
                    fn (mine[port][(size_t) c], args.audioOut[p][c]);
                ++port;
            }
    }

    std::vector<int> switches;             // the knobs that are menus or switches
    std::vector<std::uint32_t> seen;       // per instance: their settings at its last step
    std::vector<std::array<StepFade, 2>> fades; // per instance and audio output
    int ports = 0;
};
} // namespace ilm
