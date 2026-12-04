#pragma once

// The 1.1 pack (2026-12-04, 1.1 roadmap item 5 and K5; ilana: "just follow and
// execute the roadmap"): 24 presets in her taste. Arca (crushed, warped
// physical models: bowed and guitar bodies at impossible sizes, folded and
// gated), Crystal Castles (bitcrushed chip leads, broken arps), jane remover
// and underscores (glassy plucks, pitched modal bells, detuned stacks),
// trance (supersaw plucks, gated pads), drum and bass (reese, neuro) and the
// new Modal Engine exciter (excite 14) with its MORPH on a macro, an LFO and
// an envelope. Her own tricks run through them: chaos LFOs on frames,
// envelopes on timbre, performance macros (4-8 per preset, each audible) and
// gate build-ups. Levels are set by `master` to the library's median (a
// fingerprint rms of about -22 to -24 dB). Appended after every earlier
// preset (indices never move). Included from PresetLibrary.h inside
// Presets::Library, after PresetPackModal.h.

inline void addPack11Presets (const std::function<void (const FactoryPreset&)>& add)
{
    using B = Builder;
    enum EngineExciter { EBow = 0, EPluck, EHammer, EMallet, EBreath };
    enum EngineString { SGut = 0, SSteelStiff, SPianoWire, SBar, SPlate, SBell };
    enum EngineBody { BdViolin = 0, BdViola, BdCello, BdGuitarBox, BdGrand, BdUpright, BdBar, BdPlate, BdBell, BdGlass, BdShell, BdNone };
    constexpr int ModalGuitarExcite = 12, ModalBowedExcite = 13, ModalEngineExcite = 14;

    // The Modal Bowed on OSC 1 (as the modal pack's), alone, FILTER 1 open.
    const auto bowed = [] (const char* name, const char* category, float size, float scale)
    {
        return B (name, category)
            .set ("osc1_on", 1).set ("osc1_mode", 1).set ("osc1_excite", ModalBowedExcite)
            .set ("osc1_level", 0.8f)
            .set ("osc1_modal_size", size).set ("osc1_modal_scale", scale)
            .set ("osc2_on", 0).set ("sub_on", 0).set ("subosc_on", 0)
            .filter1 (LP, 20000.0f, 0.0f);
    };

    // The Modal Guitar on OSC 1 (as the modal pack's).
    const auto guitar = [] (const char* name, const char* category, float size, float scale)
    {
        return B (name, category)
            .string (1, 0.8f, ModalGuitarExcite, 0.5f, 0.0f)
            .set ("osc1_string_stiffness", 0.5f).set ("osc1_hammer_hard", 0.5f).set ("osc1_damper", 0.35f)
            .set ("osc1_modal_size", size).set ("osc1_modal_scale", scale)
            .set ("osc2_on", 0).set ("sub_on", 0)
            .filter1 (LP, 20000.0f, 0.0f);
    };

    // The Modal Engine on OSC 1: exciter, string and body from its menus.
    const auto engine = [] (const char* name, const char* category, int exciter, int string, int body, float size, float scale)
    {
        return B (name, category)
            .set ("osc1_on", 1).set ("osc1_mode", 1).set ("osc1_excite", ModalEngineExcite)
            .set ("osc1_level", 0.8f)
            .set ("osc1_me_exciter", (float) exciter).set ("osc1_me_string", (float) string).set ("osc1_me_body", (float) body)
            .set ("osc1_modal_size", size).set ("osc1_modal_scale", scale)
            .set ("osc2_on", 0).set ("sub_on", 0).set ("subosc_on", 0)
            .filter1 (LP, 20000.0f, 0.0f);
    };

    // ---- Arca: crushed, warped physical models -----------------------------------

    // A cello string on a body a quarter of its size, bowed hard into a sine
    // fold, crushed and chopped into sixteenths: the body collapses on itself.
    add (bowed ("Collapsed Cello", "Lead", 0.28f, 2.0f)
             .filter1 (LP, 7000.0f, 0.1f)
             .set ("osc1_bow_pressure", 0.7f).set ("osc1_bridge_buzz", 0.35f)
             .amp (0.02f, 0.3f, 1.0f, 0.4f)
             .lfo (1, Chaos, 0.35f, true).mod (Lfo1, Target (param ("osc1_modal_size"), 0.12f))
             .menv (0.001f, 0.35f, 0.0f, 0.3f).mod (ModEnv, Target (param ("osc1_bow_pressure"), 0.3f))
             .macro (1, "FOLD", { { param ("fx_fold"), 0.55f } })
             .macro (2, "COLLAPSE", { { param ("osc1_modal_size"), -0.3f } })
             .macro (3, "GRIP", { { param ("osc1_bow_pressure"), 0.3f } })
             .macro (4, "CHOP", { { param ("fx_gate_mix"), -0.8f } })
             .macro (5, "BITS", { { param ("fx_crush_bits"), -0.55f } })
             .macro (6, "WOLF", { { param ("osc1_bridge_buzz"), 0.6f } })
             .fx ({ FxDrive, FxCrush, FxGate, FxReverb })
             .driveFx (2.5f, 0.6f, 0.25f).set ("fx_fold_type", 1)
             .crush (10.0f, 2.0f, 0.55f)
             .gateSteps (D1_16, "9099090990990909", 0.08f)
             .reverb (Room, 0.5f, 0.15f)
             .master (-9.9f));

    // A guitar plucked on a box the size of a room (SIZE x4), folded until
    // the pick is a rasp, then cut by a gate that shuffles its rhythm.
    add (guitar ("Gutted Guitar Gate", "Pluck", 4.0f, 0.6f)
             .set ("osc1_hammer_hard", 0.8f).set ("osc1_string_decay", 0.62f).set ("osc1_damper", 0.12f)
             .amp (0.001f, 5.0f, 1.0f, 1.5f)
             .lfo (1, SampleHold, 3.0f, true).mod (Lfo1, Target (param ("osc1_modal_size"), 0.1f))
             .macro (1, "FOLD", { { param ("fx_fold"), 0.6f } })
             .macro (2, "BODY", { { param ("osc1_modal_size"), -0.3f } })
             .macro (3, "PICK", { { param ("osc1_hammer_hard"), -0.6f } })
             .macro (4, "CHOP", { { param ("fx_gate_mix"), -0.85f } })
             .macro (5, "RING", { { param ("osc1_string_decay"), 0.3f } })
             .fx ({ FxDrive, FxGate, FxDelay })
             .driveFx (3.0f, 0.7f, 0.35f)
             .gateSteps (D1_16T, "9009909009090990", 0.1f, 0.12f)
             .delay (D1_8D, 0.3f, 0.22f, true)
             .master (3.9f));

    // A violin string bowed on a body five times too big, its size wandering
    // on a chaos LFO: a wail that never plays the same note twice.
    add (bowed ("Warped Violin Wail", "Lead", 3.5f, 0.6f)
             .set ("osc1_bow_pressure", 0.55f).set ("osc1_bow_speed", 0.6f)
             .amp (0.04f, 0.3f, 1.0f, 0.6f)
             .legato (0.03f)
             .lfo (1, Chaos, 0.5f).mod (Lfo1, Target (param ("osc1_modal_size"), 0.2f))
             .lfo (2, SmoothRandom, 0.7f).mod (Lfo2, Target (param ("osc1_bow_speed"), 0.25f))
             .macro (1, "WARP", { { D::Lfo1Rate, 0.5f } })
             .macro (2, "SIZE", { { param ("osc1_modal_size"), 0.3f } })
             .macro (3, "GRIP", { { param ("osc1_bow_pressure"), 0.35f } })
             .macro (4, "CRUSH", { { param ("fx_crush_bits"), -0.6f }, { D::FxCrushMix, 0.5f } })
             .macro (5, "FOLD", { { param ("fx_fold"), 0.5f } })
             .macro (6, "ECHO", { { D::FxDelayMix, 0.4f } })
             .fx ({ FxDrive, FxCrush, FxDelay })
             .driveFx (2.0f, 0.45f, 0.2f)
             .crush (12.0f, 2.0f, 0.3f)
             .delay (D1_8D, 0.35f, 0.18f, true)
             .master (-1.8f));

    // A viola bowed slowly on a giant body, swelling in, chopped by a random
    // gate and shifted off-key: static that blooms into a chord.
    add (bowed ("Fiddle Static Bloom", "Pad", 2.6f, 1.2f)
             .set ("osc1_bow_pressure", 0.5f)
             .amp (0.5f, 0.3f, 1.0f, 2.5f)
             .lfo (1, SmoothRandom, 0.25f).mod (Lfo1, Target (param ("osc1_bridge_buzz"), 0.3f))
             .macro (1, "STATIC", { { param ("fx_shifter_mix"), 0.5f }, { param ("fx_shifter_shift"), 0.08f } })
             .macro (2, "CHOP", { { param ("fx_gate_mix"), -0.8f } })
             .macro (3, "SWELL", { { D::AmpAttack, 0.35f } })
             .macro (4, "WOLF", { { param ("osc1_bridge_buzz"), 0.7f } })
             .macro (5, "BODY", { { param ("osc1_modal_size"), -0.25f } })
             .macro (6, "HALL", { { D::FxReverbMix, 0.35f } })
             .fx ({ FxFreqShift, FxGate, FxReverb })
             .set ("fx_shifter_shift", 14.0f).set ("fx_shifter_mix", 0.2f)
             .gate (D1_8, 4, 0.2f)
             .reverb (Hall, 0.85f, 0.3f)
             .master (-3.0f));

    // ---- Crystal Castles: bitcrushed chips, broken arps ---------------------------

    // A pulse lead through a 6-bit crusher: its width wobbles on a chaos LFO,
    // the pitch droops after every note and a late vibrato leans in.
    add (B ("Broken Console Lead", "Lead")
             .osc1 (Pwm, 0.3f, 0.7f).osc2 (SquareSweep, 0.5f, 0.35f, 12, 7.0f)
             .filter1 (LP, 9000.0f, 0.1f)
             .amp (0.002f, 0.3f, 0.85f, 0.2f).legato (0.04f)
             .lfo (1, Chaos, 0.6f).mod (Lfo1, D::Osc1Frame, 0.35f)
             .lfo (2, Sine, 5.5f, true).mod (Lfo2, D::Osc1Pitch, 0.012f, 0.0f, Wheel)
             .menv (0.001f, 0.12f, 0.0f, 0.1f).mod (ModEnv, D::Osc1Pitch, 0.04f)
             .macro (1, "BITS", { { param ("fx_crush_bits"), -0.6f } })
             .macro (2, "RATE", { { param ("fx_crush_down"), 0.6f } })
             .macro (3, "WIDTH", { { D::Osc1Frame, 0.45f } })
             .macro (4, "DROOP", { { D::Osc1Pitch, 0.05f } })
             .macro (5, "ECHO", { { D::FxDelayMix, 0.4f } })
             .fx ({ FxCrush, FxDelay })
             .crush (6.0f, 3.0f, 0.75f)
             .delay (D1_8D, 0.3f, 0.18f, true)
             .master (-1.7f));

    // A broken arp: random notes in sixteenths on a bitwise table, the gate
    // short, the crusher hard and the echo throwing it back.
    add (B ("Glitch Arp Wreck", "Arp")
             .osc1 (Bitwise, 0.25f, 0.7f).osc2 (SquareSync, 0.4f, 0.35f, 12)
             .filter1 (LP, 4200.0f, 0.15f, 1.5f, 1.2f).fenv (0.001f, 0.12f, 0.0f, 0.1f)
             .amp (0.001f, 0.18f, 0.0f, 0.1f)
             .arp (ArpRandom, D1_16, 2, 0.45f)
             .lfo (1, SampleHold, 6.0f).mod (Lfo1, D::Osc1Frame, 0.4f)
             .macro (1, "BITS", { { param ("fx_crush_bits"), -0.6f } })
             .macro (2, "GLITCH", { { D::Lfo1Rate, 0.5f }, { D::Osc1Frame, 0.3f } })
             .macro (3, "CUTOFF", { { D::Filter1Cutoff, 0.4f } })
             .macro (4, "ECHO", { { D::FxDelayMix, 0.45f } })
             .macro (5, "DECAY", { { D::AmpDecay, 0.35f } })
             .fx ({ FxCrush, FxTilt, FxDelay })
             .crush (7.0f, 3.0f, 0.65f).set ("fx_tilt", -0.35f)
             .delay (D1_16D, 0.5f, 0.22f, true)
             .master (0.4f));

    // A stepped table struck short, a quick pitch drop on every hit: a chip
    // pluck from a dying cartridge, nudged by random bit loss.
    add (B ("Dead Pixel Pluck", "Pluck")
             .osc1 (Stepped, 0.35f, 0.7f).osc2 (Digital, 0.3f, 0.4f, 12)
             .filter1 (LP, 2200.0f, 0.2f, 3.0f, 1.1f).fenv (0.001f, 0.2f, 0.0f, 0.15f)
             .amp (0.001f, 0.3f, 0.0f, 0.2f)
             .menv (0.001f, 0.06f, 0.0f, 0.05f).mod (ModEnv, D::Osc1Pitch, 0.06f)
             .mod (Rnd, D::Osc1Frame, 0.25f)
             .macro (1, "BITS", { { param ("fx_crush_bits"), -0.5f } })
             .macro (2, "DROP", { { D::MeDecay, 0.4f }, { D::Osc1Pitch, 0.03f } })
             .macro (3, "SNAP", { { D::Filter1Cutoff, 0.4f } })
             .macro (4, "ECHO", { { D::FxDelayMix, 0.4f } })
             .macro (5, "DECAY", { { D::AmpDecay, 0.4f } })
             .fx ({ FxCrush, FxDelay, FxReverb })
             .crush (6.0f, 2.0f, 0.65f)
             .delay (D1_8D, 0.4f, 0.2f, true)
             .reverb (Room, 0.4f, 0.1f)
             .master (-7.5f));

    // A saw siren, sample-and-held in pitch, ring-modulated and crushed: the
    // rave horn from a broken arcade.
    add (B ("Rave Siren Lead", "Lead")
             .osc1 (Basic, 0.0f, 0.65f).unison (1, 3, 18.0f, 0.7f)
             .osc2 (HardSync, 0.4f, 0.3f, -12)
             .filter1 (LadderLP, 4500.0f, 0.25f, 1.0f, 1.3f).fenv (0.002f, 0.35f, 0.5f, 0.2f)
             .amp (0.003f, 0.3f, 0.9f, 0.25f).mono (0.03f)
             .lfoSync (1, SampleHold, D1_16).mod (Lfo1, D::Osc1Pitch, 0.04f)
             .lfo (2, Tri, 0.4f).mod (Lfo2, D::Filter1Cutoff, 0.25f)
             .macro (1, "SIREN", { { D::Osc1Pitch, 0.08f } })
             .macro (2, "RING", { { param ("fx_ring_mix"), 0.6f } })
             .macro (3, "BITS", { { param ("fx_crush_bits"), -0.5f } })
             .macro (4, "CUTOFF", { { D::Filter1Cutoff, 0.4f } })
             .macro (5, "ECHO", { { D::FxDelayMix, 0.4f } })
             .fx ({ FxRingMod, FxCrush, FxDelay })
             .set ("fx_ring_freq", 330.0f).set ("fx_ring_mix", 0.15f)
             .crush (8.0f, 3.0f, 0.5f)
             .delay (D1_8D, 0.3f, 0.2f, true)
             .master (2.8f));

    // ---- jane remover / underscores: glassy plucks, modal bells, detuned stacks ----

    // A glass table with an FM bell on top, plucked fast through a bright
    // chorus and a ping-pong echo: the hyperpop pluck.
    add (B ("Glass Hyperpluck", "Pluck")
             .osc1 (GlassHarmonics, 0.35f, 0.65f).unison (1, 3, 9.0f, 0.8f)
             .osc2 (Fm12, 0.3f, 0.4f, 12)
             .fm (0.15f)
             .filter1 (LP, 6500.0f, 0.15f, 2.0f, 1.2f, 0.4f).fenv (0.001f, 0.3f, 0.0f, 0.2f)
             .amp (0.001f, 0.55f, 0.0f, 0.35f)
             .menv (0.001f, 0.25f, 0.0f, 0.2f).mod (ModEnv, D::Osc1Frame, 0.35f)
             .lfo (1, Chaos, 0.4f).mod (Lfo1, D::Osc2Frame, 0.3f)
             .macro (1, "GLASS", { { D::Osc1Frame, 0.4f } })
             .macro (2, "FM", { { D::FmAmount, 0.5f } })
             .macro (3, "DECAY", { { D::AmpDecay, 0.35f }, { D::FeDecay, 0.35f } })
             .macro (4, "DETUNE", { { D::Osc1Detune, 0.4f } })
             .macro (5, "ECHO", { { D::FxDelayMix, 0.4f } })
             .macro (6, "SPARKLE", { { D::Osc2Level, 0.35f } })
             .fx ({ FxChorus, FxDelay, FxReverb })
             .chorus (0.4f, 0.4f, 0.35f)
             .delay (D1_8D, 0.45f, 0.22f, true)
             .reverb (Plate, 0.5f, 0.15f)
             .master (-4.9f));

    // A mallet on a bell string and a bell body, an octave up: the modal bell
    // of an underscores chorus. SIZE shrinks it to a music box, a macro bends
    // the body from the bell toward the glass.
    add (engine ("Pitched Modal Bell", "Keys", EMallet, SBell, BdBell, 0.6f, 1.0f)
             .set ("osc1_semi", 12)
             .set ("osc1_me_body_b", BdGlass)
             .set ("osc1_hammer_hard", 0.45f).set ("osc1_string_decay", 0.7f).set ("osc1_damper", 0.2f)
             .amp (0.001f, 5.0f, 1.0f, 1.2f).velocity (0.3f)
             .menv (0.001f, 0.6f, 0.0f, 0.4f).mod (ModEnv, Target (param ("osc1_me_morph"), 0.5f))
             .macro (1, "MORPH", { { param ("osc1_me_morph"), 0.7f } })
             .macro (2, "SIZE", { { param ("osc1_modal_size"), 0.5f } })
             .macro (3, "STRIKE", { { param ("osc1_hammer_hard"), 0.45f } })
             .macro (4, "DECAY", { { param ("osc1_string_decay"), 0.25f } })
             .macro (5, "ECHO", { { D::FxDelayMix, 0.4f } })
             .macro (6, "SHIMMER", { { D::FxReverbMix, 0.35f } })
             .fx ({ FxChorus, FxDelay, FxReverb })
             .chorus (0.3f, 0.3f, 0.25f)
             .delay (D1_8D, 0.4f, 0.18f, true)
             .reverb (Shimmer, 0.7f, 0.22f)
             .master (6.7f));

    // A hammer on a bell string through a glass body, a Lydian spray of
    // grace notes and a crusher: a tiny broken chime box.
    add (engine ("Heartbreak Chimes", "Pluck", EHammer, SBell, BdGlass, 0.5f, 0.8f)
             .set ("osc1_me_body_b", BdShell)
             .set ("osc1_hammer_hard", 0.6f).set ("osc1_string_decay", 0.6f).set ("osc1_damper", 0.25f)
             .amp (0.001f, 3.0f, 1.0f, 0.8f).velocity (0.3f)
             .scale (Lydian, C).spray (3, 12, SprayUp, 90.0f, 0.8f, 0.25f)
             .lfo (1, SmoothRandom, 0.3f).mod (Lfo1, Target (param ("osc1_modal_size"), 0.1f))
             .macro (1, "SPRAY", { { param ("spray_spread"), 0.5f } })
             .macro (2, "BODY", { { param ("osc1_me_morph"), 0.9f } })
             .macro (3, "BITS", { { param ("fx_crush_bits"), -0.5f }, { D::FxCrushMix, 0.4f } })
             .macro (4, "DECAY", { { param ("osc1_string_decay"), 0.3f } })
             .macro (5, "ECHO", { { D::FxDelayMix, 0.4f } })
             .fx ({ FxCrush, FxDelay, FxReverb })
             .crush (11.0f, 2.0f, 0.15f)
             .delay (D1_16D, 0.4f, 0.2f, true)
             .reverb (Hall, 0.7f, 0.25f)
             .master (-4.9f));

    // Seven detuned saws and an octave of glass above, a long slow chorus and
    // a chord that falls apart as the detune opens: the hyperpop stack.
    add (B ("Detuned Heartbreak Stack", "Chords")
             .osc1 (SoftSaw, 0.2f, 0.55f).unison (1, 7, 28.0f, 1.0f, Hypersaw)
             .osc2 (GlassHarmonics, 0.3f, 0.3f, 12).unison (2, 3, 14.0f, 0.8f)
             .chord (1, 5)
             .filter1 (LadderLP, 3800.0f, 0.15f, 1.5f, 1.2f, 0.3f).fenv (0.01f, 0.5f, 0.6f, 0.5f)
             .amp (0.01f, 0.6f, 0.85f, 0.7f)
             .lfo (1, Chaos, 0.2f).mod (Lfo1, D::Osc1Frame, 0.25f).mod (Lfo1, D::Osc1Detune, 0.2f)
             .macro (1, "DETUNE", { { D::Osc1Detune, 0.5f } })
             .macro (2, "GLASS", { { D::Osc2Level, 0.4f } })
             .macro (3, "CUTOFF", { { D::Filter1Cutoff, 0.4f } })
             .macro (4, "WIDTH", { { D::Osc1Spread, 0.15f }, { param ("fx_chorus_mix"), 0.4f } })
             .macro (5, "HALL", { { D::FxReverbMix, 0.35f } })
             .macro (6, "DRIFT", { { D::Lfo1Rate, 0.5f } })
             .fx ({ FxChorus, FxReverb })
             .chorus (0.25f, 0.45f, 0.4f)
             .reverb (Hall, 0.8f, 0.3f)
             .master (-4.1f));

    // A formant-table lead in a hurry for the key: a quick glide, a late
    // wheel vibrato, a freq-shifted double and a long tilt-bright echo.
    add (B ("Autotune Tears Lead", "Lead")
             .osc1 (VowelsFemale, 0.35f, 0.65f).unison (1, 2, 10.0f, 0.6f)
             .osc2 (Basic, 0.0f, 0.3f, 12).unison (2, 3, 12.0f, 0.7f, Hypersaw)
             .filter1 (LP, 7500.0f, 0.1f, 1.0f, 1.1f).fenv (0.003f, 0.4f, 0.6f, 0.3f)
             .amp (0.004f, 0.3f, 0.9f, 0.3f).legato (0.06f)
             .lfo (1, Sine, 5.8f, true).mod (Lfo1, D::Osc1Pitch, 0.014f, 0.0f, Wheel)
             .lfo (2, Chaos, 0.3f).mod (Lfo2, D::Osc1Frame, 0.3f)
             .macro (1, "VOWEL", { { D::Osc1Frame, 0.45f } })
             .macro (2, "SAW", { { D::Osc2Level, 0.4f } })
             .macro (3, "SHIFT", { { param ("fx_shifter_mix"), 0.5f } })
             .macro (4, "ECHO", { { D::FxDelayMix, 0.4f } })
             .macro (5, "CUTOFF", { { D::Filter1Cutoff, 0.4f } })
             .fx ({ FxFreqShift, FxTilt, FxDelay, FxReverb })
             .set ("fx_shifter_shift", 7.0f).set ("fx_shifter_mix", 0.1f).set ("fx_tilt", 0.2f)
             .delay (D1_8D, 0.35f, 0.22f, true)
             .reverb (Plate, 0.55f, 0.15f)
             .master (-2.4f));

    // ---- trance: supersaw plucks, gated pads -------------------------------------

    // The trance pluck: a hypersaw through a fast filter, then a x.xx gate
    // and a dotted echo. The gate opens on a macro.
    add (B ("Supersaw Gate Pluck", "Pluck")
             .osc1 (Basic, 0.0f, 0.7f).unison (1, 9, 26.0f, 0.9f, Hypersaw)
             .filter1 (LP, 800.0f, 0.2f, 4.0f, 1.2f, 0.4f).fenv (0.001f, 0.25f, 0.0f, 0.2f)
             .amp (0.001f, 0.5f, 0.0f, 0.3f)
             .macro (1, "CUTOFF", { { D::Filter1Cutoff, 0.45f } })
             .macro (2, "DECAY", { { D::FeDecay, 0.4f }, { D::AmpDecay, 0.3f } })
             .macro (3, "CHOP", { { param ("fx_gate_mix"), -0.8f } })
             .macro (4, "DETUNE", { { D::Osc1Detune, 0.4f } })
             .macro (5, "ECHO", { { D::FxDelayMix, 0.4f } })
             .fx ({ FxGate, FxDelay, FxReverb })
             .gate (D1_16, 13, 0.12f)
             .delay (D1_8D, 0.45f, 0.25f, true)
             .reverb (Hall, 0.65f, 0.15f)
             .master (0.1f));

    // A pad of two hypersaws chopped into the classic trance gate; a macro
    // drags it shut to a build, another opens the filter.
    add (B ("Sunrise Gated Pad", "Pad")
             .osc1 (Basic, 0.0f, 0.6f).unison (1, 9, 20.0f, 1.0f, Hypersaw)
             .osc2 (WarmPad, 0.4f, 0.4f, 12).unison (2, 3, 12.0f, 0.8f)
             .filter1 (LadderLP, 2400.0f, 0.15f, 0.8f, 1.2f, 0.3f).fenv (0.4f, 0.8f, 0.7f, 0.8f)
             .amp (0.15f, 0.6f, 0.9f, 1.0f)
             .lfo (1, Tri, 0.15f).mod (Lfo1, D::Filter1Cutoff, 0.25f)
             .macro (1, "CUTOFF", { { D::Filter1Cutoff, 0.45f } })
             .macro (2, "GATE", { { param ("fx_gate_mix"), -0.85f } })
             .macro (3, "SMOOTH", { { param ("fx_gate_smooth"), 0.6f } })
             .macro (4, "WARM", { { D::Osc2Level, 0.4f } })
             .macro (5, "HALL", { { D::FxReverbMix, 0.35f } })
             .macro (6, "SWEEP", { { D::Lfo1Rate, 0.5f } })
             .fx ({ FxGate, FxChorus, FxReverb })
             .gateSteps (D1_16, "9909909909909909", 0.15f)
             .chorus (0.2f, 0.35f, 0.3f)
             .reverb (Hall, 0.85f, 0.3f)
             .master (-5.4f));

    // A minor stab chord on a hypersaw, struck with a quick filter and
    // let go to a hall: the break-down chord that lifts the room.
    add (B ("Anthem Stab Chord", "Chords")
             .osc1 (Basic, 0.0f, 0.65f).unison (1, 7, 24.0f, 0.9f, Hypersaw).chord (1, 5)
             .osc2 (SawToSquare, 0.4f, 0.3f, 12)
             .filter1 (LP, 1200.0f, 0.15f, 3.5f, 1.2f, 0.4f).fenv (0.002f, 0.5f, 0.2f, 0.5f)
             .amp (0.002f, 0.7f, 0.5f, 0.6f)
             .macro (1, "CUTOFF", { { D::Filter1Cutoff, 0.45f } })
             .macro (2, "STAB", { { D::FeDecay, -0.35f }, { D::AmpDecay, -0.3f } })
             .macro (3, "TOP", { { D::Osc2Level, 0.4f } })
             .macro (4, "HALL", { { D::FxReverbMix, 0.35f } })
             .macro (5, "ECHO", { { D::FxDelayMix, 0.35f } })
             .fx ({ FxDelay, FxReverb })
             .delay (D1_8D, 0.4f, 0.15f, true)
             .reverb (Hall, 0.8f, 0.25f)
             .master (-5.1f));

    // An up-and-down hypersaw arp, an offbeat gate and a long build: the
    // filter opens by hand and the gate tightens to thirty-seconds.
    add (B ("Euphoric Build Arp", "Arp")
             .osc1 (Basic, 0.0f, 0.65f).unison (1, 7, 22.0f, 0.9f, Hypersaw)
             .filter1 (LadderLP, 1500.0f, 0.25f, 2.0f, 1.2f, 0.3f).fenv (0.002f, 0.2f, 0.1f, 0.15f)
             .amp (0.002f, 0.25f, 0.2f, 0.15f)
             .arp (ArpUpDown, D1_16, 2, 0.55f)
             .lfo (1, Chaos, 0.2f).mod (Lfo1, D::Filter1Cutoff, 0.2f)
             .macro (1, "BUILD", { { D::Filter1Cutoff, 0.5f }, { D::Filter1Reso, 0.2f } })
             .macro (2, "CHOP", { { param ("fx_gate_mix"), -0.8f } })
             .macro (3, "DECAY", { { D::AmpDecay, 0.4f } })
             .macro (4, "ECHO", { { D::FxDelayMix, 0.4f } })
             .macro (5, "DETUNE", { { D::Osc1Detune, 0.4f } })
             .fx ({ FxGate, FxDelay, FxReverb })
             .gate (D1_16, 6, 0.1f).set ("fx_gate_steps", 16)
             .delay (D1_8D, 0.45f, 0.25f, true)
             .reverb (Hall, 0.7f, 0.2f)
             .master (2.6f));

    // ---- drum and bass: reese and neuro ------------------------------------------

    // The reese: two detuned reese tables, a half-time filter wobble, drive
    // and a clamp to mono below the mix.
    add (B ("Rinse Reese", "Bass")
             .osc1 (ReeseT, 0.3f, 0.65f).unison (1, 3, 16.0f, 0.5f)
             .osc2 (ReeseT, 0.5f, 0.4f, -12, 9.0f)
             .sub (0, 0.35f)
             .filter1 (LadderDrive, 650.0f, 0.3f, 1.5f, 1.6f, 0.3f).fenv (0.001f, 0.3f, 0.35f, 0.2f)
             .amp (0.002f, 0.3f, 0.95f, 0.15f).mono (0.02f)
             .lfoSync (1, Tri, D1_2).mod (Lfo1, D::Filter1Cutoff, 0.3f)
             .lfo (2, Chaos, 0.3f).mod (Lfo2, D::Osc1Frame, 0.25f)
             .macro (1, "CUTOFF", { { D::Filter1Cutoff, 0.45f } })
             .macro (2, "WOBBLE", { { D::Lfo1Rate, 0.3f }, { D::Filter1Reso, 0.2f } })
             .macro (3, "GRIT", { { D::FxDriveAmount, 0.5f }, { D::Filter1Drive, 0.3f } })
             .macro (4, "DETUNE", { { D::Osc2Detune, 0.4f }, { D::Osc1Detune, 0.3f } })
             .macro (5, "SUB", { { param ("subosc_level"), 0.65f } })
             .fx ({ FxDrive, FxOtt, FxUtility })
             .driveFx (2.5f, 0.4f)
             .ott (0.3f, 0.3f)
             .set ("fx_util_mono", 1)
             .master (-6.0f));

    // The neuro bass: a neuro table and a growl table through a talking
    // filter, chaos on the frames and the vowel, a crush at the end.
    add (B ("Neuro Teeth", "Bass")
             .osc1 (NeuroT, 0.3f, 0.45f).unison (1, 3, 14.0f, 0.25f)
             .osc2 (GrowlT, 0.4f, 0.25f, -12)
             .sub (0, 1.0f)
             .filter1 (Talking, 900.0f, 0.4f, 1.0f, 1.8f, 0.2f).morph (1, 0.4f).fenv (0.001f, 0.35f, 0.3f, 0.2f)
             .amp (0.002f, 0.3f, 0.95f, 0.12f).mono (0.02f)
             .lfo (1, Chaos, 0.5f).mod (Lfo1, D::Osc1Frame, 0.4f).mod (Lfo1, D::Filter1Morph, 0.3f)
             .lfoSync (2, Tri, D1_4).mod (Lfo2, D::Filter1Cutoff, 0.3f)
             .macro (1, "TALK", { { D::Filter1Morph, 0.45f } })
             .macro (2, "CHAOS", { { D::Lfo1Rate, 0.5f }, { D::Osc1Frame, 0.3f } })
             .macro (3, "CUTOFF", { { D::Filter1Cutoff, 0.45f } })
             .macro (4, "CRUSH", { { param ("fx_crush_bits"), -0.5f }, { D::FxCrushMix, 0.4f } })
             .macro (5, "GROWL", { { D::Osc2Level, 0.4f }, { D::Filter1Reso, 0.2f } })
             .fx ({ FxDrive, FxCrush, FxOtt, FxUtility })
             .driveFx (3.0f, 0.5f).crush (11.0f, 2.0f, 0.15f).ott (0.3f, 0.3f)
             .set ("fx_util_mono", 1)
             .master (-0.7f));

    // A tearout bass: a wavefold table synced and folded harder by an
    // envelope on the frame, a fold effect after: the sound opens and rips.
    add (B ("Tearout Fold Bass", "Bass")
             .osc1 (Wavefold, 0.2f, 0.65f).unison (1, 2, 12.0f, 0.4f)
             .osc2 (HardSync, 0.3f, 0.3f, -12)
             .sub (1, 0.3f)
             .filter1 (Ms20LP, 1400.0f, 0.3f, 1.0f, 1.6f, 0.2f).fenv (0.001f, 0.25f, 0.4f, 0.15f)
             .amp (0.002f, 0.3f, 0.95f, 0.12f).mono (0.015f)
             .menv (0.001f, 0.4f, 0.4f, 0.2f).mod (ModEnv, D::Osc1Frame, 0.5f)
             .lfoSync (1, SawDown, D1_8).mod (Lfo1, D::Osc1Warp, 0.3f)
             .warp (1, WSync, 0.3f)
             .macro (1, "FOLD", { { param ("fx_fold"), 0.5f }, { D::Osc1Frame, 0.3f } })
             .macro (2, "RIP", { { D::Osc1Warp, 0.5f } })
             .macro (3, "CUTOFF", { { D::Filter1Cutoff, 0.4f } })
             .macro (4, "SPEED", { { D::Lfo1Rate, 0.4f } })
             .macro (5, "GRIT", { { D::FxDriveAmount, 0.5f } })
             .fx ({ FxDrive, FxLimiter })
             .driveFx (2.5f, 0.5f, 0.25f).limiter (-0.5f)
             .master (-6.4f));

    // A half-step reese: slower and darker, the filter breathing on a saw
    // every beat, a heavy sub and a comb for the air.
    add (B ("Half Step Reese", "Bass")
             .osc1 (ReeseT, 0.2f, 0.65f).unison (1, 2, 12.0f, 0.4f)
             .osc2 (WarmSub, 0.0f, 0.5f, -12)
             .filter1 (DiodeLP, 480.0f, 0.3f, 1.2f, 1.5f, 0.3f).fenv (0.002f, 0.4f, 0.5f, 0.25f)
             .amp (0.003f, 0.3f, 1.0f, 0.2f).mono (0.03f)
             .lfoSync (1, SawDown, D1_4).mod (Lfo1, D::Filter1Cutoff, 0.35f)
             .macro (1, "BREATH", { { D::Filter1Cutoff, 0.45f } })
             .macro (2, "SPEED", { { D::Lfo1Rate, 0.4f } })
             .macro (3, "SUB", { { D::Osc2Level, 0.4f } })
             .macro (4, "GRIT", { { D::FxDriveAmount, 0.5f }, { D::Filter1Drive, 0.3f } })
             .macro (5, "AIR", { { param ("fx_comb_mix"), 0.5f } })
             .fx ({ FxDrive, FxComb, FxComp })
             .driveFx (2.0f, 0.35f)
             .set ("fx_comb_on", 1).set ("fx_comb_freq", 160.0f).set ("fx_comb_feedback", 0.4f).set ("fx_comb_mix", 0.1f)
             .comp (-16.0f, 3.0f, 2.0f)
             .master (0.3f));

    // ---- The Modal Engine, with MORPH on a macro, an LFO and an envelope ---------

    // A bowed gut string on a violin body that melts into glass: MORPH on a
    // macro, a slow chaos LFO and the swell of the bow.
    add (engine ("Violin To Glass Morph", "Pad", EBow, SGut, BdViolin, 1.0f, 1.0f)
             .set ("osc1_me_body_b", BdGlass)
             .set ("osc1_bow_pressure", 0.45f).set ("osc1_bow_speed", 0.5f)
             .amp (0.35f, 0.3f, 1.0f, 2.0f)
             .lfo (1, Chaos, 0.12f).mod (Lfo1, Target (param ("osc1_me_morph"), 0.35f))
             .macro (1, "MORPH", { { param ("osc1_me_morph"), 0.9f } })
             .macro (2, "GRIP", { { param ("osc1_bow_pressure"), 0.35f } })
             .macro (3, "SIZE", { { param ("osc1_modal_size"), 0.3f } })
             .macro (4, "SWELL", { { D::AmpAttack, 0.35f } })
             .macro (5, "WOLF", { { param ("osc1_bridge_buzz"), 0.6f } })
             .macro (6, "HALL", { { D::FxReverbMix, 0.35f } })
             .fx ({ FxChorus, FxReverb })
             .chorus (0.2f, 0.3f, 0.25f)
             .reverb (Hall, 0.85f, 0.3f)
             .master (-7.9f));

    // A mallet on a piano wire, a bell body that becomes a grand's board a
    // moment after the strike (an envelope on MORPH), a hall behind it.
    add (engine ("Bell To Board Strike", "Keys", EMallet, SPianoWire, BdBell, 1.0f, 1.0f)
             .set ("osc1_me_body_b", BdGrand)
             .set ("osc1_hammer_hard", 0.55f).set ("osc1_damper", 0.2f)
             .amp (0.001f, 5.0f, 1.0f, 1.0f).velocity (0.3f)
             .menv (0.001f, 0.9f, 0.0f, 0.5f).mod (ModEnv, Target (param ("osc1_me_morph"), 0.9f))
             .macro (1, "MORPH", { { param ("osc1_me_morph"), 0.9f } })
             .macro (2, "STRIKE", { { param ("osc1_hammer_hard"), 0.4f } })
             .macro (3, "SIZE", { { param ("osc1_modal_size"), 0.3f } })
             .macro (4, "DECAY", { { param ("osc1_string_decay"), 0.25f } })
             .macro (5, "ROOM", { { D::FxReverbMix, 0.35f } })
             .fx ({ FxReverb })
             .reverb (Hall, 0.7f, 0.2f)
             .master (3.4f));

    // A breath across a bar that turns into a hammer (EXC MORPH) on a shell
    // body that opens into a plate: a played, breathing, then struck lead.
    add (engine ("Breath Bar Hammer", "Lead", EBreath, SBar, BdShell, 1.0f, 1.0f)
             .set ("osc1_me_exciter_b", EHammer).set ("osc1_me_body_b", BdPlate)
             .set ("osc1_bow_pressure", 0.55f).set ("osc1_hammer_hard", 0.5f)
             .set ("osc1_string_decay", 0.45f).set ("osc1_damper", 0.5f)
             .amp (0.03f, 0.3f, 1.0f, 0.5f).velocity (0.5f).legato (0.03f)
             .lfo (1, Sine, 5.5f, true).mod (Lfo1, D::Osc1Pitch, 0.01f, 0.0f, Wheel)
             .lfo (2, SmoothRandom, 0.4f).mod (Lfo2, Target (param ("osc1_me_morph"), 0.3f))
             .macro (1, "STRIKE", { { param ("osc1_me_exc_morph"), 0.9f } })
             .macro (2, "PLATE", { { param ("osc1_me_morph"), 0.9f } })
             .macro (3, "BREATH", { { param ("osc1_bow_pressure"), 0.35f } })
             .macro (4, "SIZE", { { param ("osc1_modal_size"), 0.3f } })
             .macro (5, "ECHO", { { D::FxDelayMix, 0.4f } })
             .fx ({ FxDelay, FxReverb })
             .delay (D1_8D, 0.4f, 0.18f, true)
             .reverb (Plate, 0.5f, 0.15f)
             .master (12.7f));
}
