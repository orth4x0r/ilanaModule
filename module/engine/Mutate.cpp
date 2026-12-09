#include "Mutate.h"

#include "Catalog.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace ilm
{
bool mutable_ (const KindDef& kind, const ParamDef& param)
{
    for (const char* fixed : { "notes_in", "out", "macros", "midi_out", "capture", "throw", "audio_in", "cv_notes" })
        if (kind.id == fixed) return false;
    if (param.kind != ParamKind::Continuous) return false;
    for (const char* fixed : { "voices", "track_offset", "bend", "glide" })
        if (param.id == fixed) return false;
    return true;
}

bool mutateLocked (const Patch& patch, int boxId, const std::string& knob)
{
    const auto id = std::to_string (boxId);
    for (auto& l : patch.mutate.locks)
        if (l == id + ".*" || l == id + "." + knob) return true;
    return false;
}

Patch mutatePatch (const Patch& patch, float amount, std::uint32_t seed)
{
    Patch next = patch;
    std::mt19937 rng (seed);
    std::normal_distribution<float> step (0.0f, 0.5f);
    const float a = std::clamp (amount, 0.0f, 1.0f);
    for (auto& m : next.modules)
    {
        const auto* kind = findKind (m.kind);
        if (kind == nullptr) continue;
        for (auto& def : kind->params)
        {
            if (! mutable_ (*kind, def) || mutateLocked (patch, m.id, def.id)) continue;
            const auto it = m.params.find (def.id);
            const float now = it != m.params.end() ? it->second : def.def;
            const float norm = std::clamp (def.normalise (now) + std::clamp (step (rng), -1.0f, 1.0f) * a, 0.0f, 1.0f);
            m.params[def.id] = def.denormalise (norm);
        }
    }
    // Modulation depths (cables into knobs), -1..1, and only where the target box isn't locked whole.
    for (auto& c : next.cables)
        if (c.toParam() && ! mutateLocked (patch, c.toId, "*") && ! mutateLocked (patch, c.toId, c.paramId()))
            {
            const float limit = std::max (1.0f, std::abs (c.depth)); // an imported depth beyond 1 isn't cut back
            c.depth = std::clamp (c.depth + std::clamp (step (rng), -1.0f, 1.0f) * a, -limit, limit);
        }
    return next;
}
} // namespace ilm
