#pragma once

// The fitted pair (2026-12-06, 1.1 roadmap 3b; ilana: "rerun both all fit
// improvements"): the steel-string guitar (excite 15, fitted from Ample
// Guitar M) and the upright piano (excite 16, fitted from Ableton's Upright
// Piano) as their scores like them. The steel's DAMPER 0.1 and 1 s release
// are part of its fit: Ample's notes ring on after the key is up, and a
// note that stops dead at key-up scored 19.4 against 12.9 with them
// (tools/modal_guitar_refit/score.py, both round-robin takes). The upright
// plays as Modal Grand does, its master 1.3 dB under Modal Grand's so the
// two fingerprint level. Appended after every earlier preset (indices
// never move). Included from PresetLibrary.h inside Presets::Library, after
// PresetPack11.h.

inline void addFitPresets (const std::function<void (const FactoryPreset&)>& add)
{
    using B = Builder;
    constexpr int ModalSteelExcite = 15, ModalUprightExcite = 16;

    // The fitted steel-string guitar, in a small room.
    add (B ("Modal Steel", "Pluck")
             .string (1, 0.8f, ModalSteelExcite, 0.5f, 0.0f)
             .set ("osc1_string_stiffness", 0.5f).set ("osc1_hammer_hard", 0.5f).set ("osc1_damper", 0.1f)
             .set ("osc2_on", 0).set ("sub_on", 0)
             .filter1 (LP, 20000.0f, 0.0f)
             .amp (0.001f, 5.0f, 1.0f, 1.0f).velocity (0.0f)
             .macro (1, "PLUCK", { { param ("osc1_hammer_hard"), 0.45f } })
             .macro (2, "DECAY", { { param ("osc1_string_decay"), 0.4f } })
             .macro (3, "SIZE", { { param ("osc1_modal_size"), 0.2f } })
             .macro (4, "ROOM", { { D::FxReverbMix, 0.35f } })
             .fx ({ FxReverb }).reverb (Room, 0.45f, 0.14f)
             .master (3.3f));

    // The fitted upright piano, its knobs as Modal Grand's but a 4 s release:
    // its table (version 6) measures after key-up per key, DAMPER 0.5 plays
    // it as recorded (the dampers stop the bass gently, 20 to 27 dB down 1.2
    // to 2.5 s after key-up, and the top above C6 rings on with the key-off
    // noise), so the amp's release mustn't cut it short.
    add (B ("Modal Upright", "Keys")
             .piano (1, 0.8f, 0.5f, 1, 0.0f, 0.0f, 0.5f, 0.0f, 0.5f, 0.0f, 0.5f)
             .set ("osc1_excite", ModalUprightExcite)
             .set ("osc2_on", 0).set ("sub_on", 0)
             .filter1 (LP, 20000.0f, 0.0f)
             .amp (0.001f, 5.0f, 1.0f, 4.0f).velocity (0.0f)
             .macro (1, "HAMMER", { { param ("osc1_hammer_hard"), 0.4f } })
             .macro (2, "DECAY", { { param ("osc1_string_decay"), 0.3f } })
             .macro (3, "DAMP", { { param ("osc1_string_damp"), 0.5f } })
             .macro (4, "ROOM", { { D::FxReverbMix, 0.3f } })
             .master (5.7f).fx ({ FxLimiter, FxReverb }).limiter (-0.5f).reverb (Room, 0.55f, 0.16f));
}
