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

    // The fitted steel-string guitar, in a small room. Its table (version 6
    // since 2026-12-07) measures after key-up per key, so DAMPER 0.5 plays
    // Ample's release as recorded and the amp's release mustn't cut it short.
    add (B ("Modal Steel", "Pluck")
             .string (1, 0.8f, ModalSteelExcite, 0.5f, 0.0f)
             .set ("osc1_string_stiffness", 0.5f).set ("osc1_hammer_hard", 0.5f).set ("osc1_damper", 0.5f)
             .set ("osc2_on", 0).set ("sub_on", 0)
             .filter1 (LP, 20000.0f, 0.0f)
             .amp (0.001f, 5.0f, 1.0f, 4.0f).velocity (0.0f)
             .macro (1, "PLUCK", { { param ("osc1_hammer_hard"), 0.45f } })
             .macro (2, "DECAY", { { param ("osc1_string_decay"), 0.4f } })
             .macro (3, "SIZE", { { param ("osc1_modal_size"), 0.2f } })
             .macro (4, "ROOM", { { D::FxReverbMix, 0.35f } })
             .fx ({ FxReverb }).reverb (Room, 0.45f, 0.14f)
             .master (4.5f));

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
             .master (7.5f).fx ({ FxLimiter, FxReverb }).limiter (-0.5f).reverb (Room, 0.55f, 0.16f));

    // The Upright's five characters (2026-12-07; ilana: "Build a fitted room
    // engine"): Modal Upright in a Natural room (RoomReverb.h) fitted to each
    // of Ableton's Upright Piano characters (as-is renders, MIDI 21..108 at
    // velocity 80, 5 s held in 9 s slots): SIZE, DAMPING, BASS, PRE-DELAY and
    // the wet, scored on each band's held tone and tail to 3 s after key-up
    // (/tmp scripts; against the dry Modal Upright: Intimate 5.6 -> 4.7,
    // Balanced 4.0 -> 3.5, Bright 4.8 -> 4.5, Hall 8.3 -> 6.2, Pad 11.3 ->
    // 8.1). WET ON TOP keeps the dry whole; master levels each to Modal Upright
    // (+1.8 dB each with the dB-corrected upright table, 2026-12-08).
    struct Character { const char* name; float size, damping, bass, preDelay, wet, master; };
    for (const auto& c : { Character { "Upright Intimate", 0.45f, 1.0f, 1.0f, 0.05f, 0.53f, 10.4f },
                           Character { "Upright Balanced", 0.5f, 1.0f, 0.99f, 0.05f, 0.171f, 11.9f },
                           Character { "Upright Bright", 0.2f, 0.31f, 0.01f, 0.125f, 0.355f, 11.6f },
                           Character { "Upright Hall", 0.8f, 0.0f, 0.15f, 0.2f, 0.451f, 11.6f },
                           Character { "Upright Pad", 0.825f, 0.06f, 0.12f, 0.2f, 0.776f, 10.1f } })
        add (B (c.name, "Keys")
                 .piano (1, 0.8f, 0.5f, 1, 0.0f, 0.0f, 0.5f, 0.0f, 0.5f, 0.0f, 0.5f)
                 .set ("osc1_excite", ModalUprightExcite)
                 .set ("osc2_on", 0).set ("sub_on", 0)
                 .filter1 (LP, 20000.0f, 0.0f)
                 .amp (0.001f, 5.0f, 1.0f, 4.0f).velocity (0.0f)
                 .macro (1, "HAMMER", { { param ("osc1_hammer_hard"), 0.4f } })
                 .macro (2, "DECAY", { { param ("osc1_string_decay"), 0.3f } })
                 .macro (3, "DAMP", { { param ("osc1_string_damp"), 0.5f } })
                 .macro (4, "ROOM", { { D::FxReverbMix, 0.3f } })
                 .master (c.master).fx ({ FxLimiter, FxReverb }).limiter (-0.5f)
                 .reverb (Natural, c.size, c.wet, c.damping)
                 .set ("fx_reverb_bass", c.bass).set ("fx_reverb_predelay", c.preDelay).set ("fx_reverb_keep_dry", 1));
}
