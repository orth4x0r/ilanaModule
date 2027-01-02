// The 2026-12-22 bug hunt: one test per bug found, each seen failing first.
// Included by EngineTest.cpp; ILM_ONLY=hunt runs only these.

namespace HuntLab
{
// Plays `patch` into its MIDI OUT box and returns the notes still on at the end.
struct Player
{
    Engine e;
    std::vector<float> L = std::vector<float> (block), R = std::vector<float> (block);
    std::multiset<int> sounding;
    int ons = 0, lastChannel = 0;
    explicit Player (const Patch& p) { e.prepare (sr, block); build (e, p); }
    void run (int blocks, const std::vector<MidiEvent>& first = {})
    {
        float* chans[2] = { L.data(), R.data() };
        for (int b = 0; b < blocks; ++b)
        {
            MidiEvent midi[64];
            int count = 0;
            e.process (chans, block, b == 0 ? first.data() : nullptr, b == 0 ? (int) first.size() : 0, 2, midi, &count, 64);
            for (int k = 0; k < count; ++k)
            {
                if (midi[k].type == MidiEvent::NoteOn) { ++ons; lastChannel = midi[k].channel; sounding.insert (midi[k].note); }
                if (midi[k].type == MidiEvent::NoteOff)
                    if (const auto it = sounding.find (midi[k].note); it != sounding.end()) sounding.erase (it);
            }
        }
    }
    std::string list() const { std::string t; for (int n : sounding) t += " " + std::to_string (n); return t.empty() ? " none" : t; }
};

inline MidiEvent pedal (bool down, int channel = 1)
{
    MidiEvent m;
    m.type = MidiEvent::Controller; m.note = 64; m.value = down ? 1.0f : 0.0f; m.channel = channel;
    return m;
}
}

// A scene holds only the knobs moved from their defaults: the others are at
// their defaults in it, not wherever they are now.
void testSceneDefaults()
{
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
    p.connect (n, "notes", o, "notes"); p.connect (o, "out", out, "in");
    p.scenes.push_back (p.captureScene ("as made"));
    p.set (o, "level", 0.02f);
    p.scenes.push_back (p.captureScene ("quiet"));
    p.sceneControl.source = SceneControl::byMacro;
    p.sceneControl.macro = 3;
    Patch saved;
    std::string err;
    check (Patch::fromJson (p.toJson(), saved, err), "scenes: the patch with a scene at the defaults saves");
    const auto level = [&] (const Patch& patch, float macro)
    {
        Engine e;
        e.prepare (sr, block);
        build (e, patch);
        e.setMacro (3, macro);
        return play (e, 0.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (60)); }).rms (12000, 24000);
    };
    for (const auto* patch : { &p, &saved })
    {
        const float made = level (*patch, 0.0f), quiet = level (*patch, 1.0f);
        check (made > quiet * 5.0f && quiet > 0.0f, std::string ("scenes: a scene stored at the default LEVEL plays the default") + (patch == &saved ? ", saved too" : "")
                                                       + " (rms " + std::to_string (made) + " against " + std::to_string (quiet) + ")");
    }
    // A box added after the scenes were stored is in neither: its knobs stay as they are.
    const int late = p.add ("filter");
    p.set (late, "cutoff", 500.0f);
    p.applyScene (p.scenes[0]);
    const auto& knobs = p.find (o)->params;
    const auto level0 = knobs.find ("level");
    check (level0 == knobs.end() || level0->second > 0.5f, "scenes: recalling a scene puts a knob back to its default");
    check (p.find (late)->params["cutoff"] == 500.0f, "scenes: recalling a scene leaves a box added after it alone");
}

// CABLE TOOLS: DELAY keeps left and right together when the host's blocks
// don't divide by the engine's step, and a new note never hears the last one.
void testCableToolMemory()
{
    {
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
        p.connect (n, "notes", o, "notes"); p.connect (o, "out", out, "in");
        p.cables.back().tools.delayMs = 10.0f;
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        std::vector<float> L (block), R (block);
        float* chans[2] = { L.data(), R.data() };
        float apart = 0.0f, peak = 0.0f;
        for (int b = 0; b < 300; ++b)
        {
            const auto note = on (60);
            e.process (chans, b % 3 == 0 ? 100 : 77, &note, b == 0 ? 1 : 0);
            for (int i = 0; i < (b % 3 == 0 ? 100 : 77); ++i)
            {
                apart = std::max (apart, std::abs (L[(size_t) i] - R[(size_t) i]));
                peak = std::max (peak, std::abs (L[(size_t) i]));
            }
        }
        check (peak > 0.05f && apart < peak * 1e-3f, "cable tools: DELAY keeps a centred sound centred at any block size (sides " + std::to_string (apart)
                                                         + " apart, peak " + std::to_string (peak) + ")");
    }
    {
        DayOne d;
        for (auto& c : d.p.cables)
            if (c.fromId == d.osc && c.toId == d.filter) c.tools.delayMs = 400.0f;
        d.p.set (d.env, "release", 0.02f);
        Engine e;
        e.prepare (sr, block);
        build (e, d.p);
        const auto r = play (e, 1.4, [] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) ev.push_back (on (72));
            if (pos == 94 * block) ev.push_back (off (72)); // about 0.5 s
            if (pos == 94 * block + 8 * block) ev.push_back (on (36));
        });
        const auto second = (size_t) (102 * block);
        check (r.rms (second - 40 * block, second - 9 * block) > 0.01f && r.rms (second + 1024, second + 17000) < 1e-4f,
               "cable tools: a new note doesn't play the last one's delay line (rms " + std::to_string (r.rms (second + 1024, second + 17000)) + ")");
    }
}

// Notes that must end however the settings were turned while the key was down.
void testHeldKeyChanges()
{
    const auto patch = [] (const char* knob = nullptr, float v = 0.0f)
    {
        Patch p;
        const int n = p.add ("notes_in"), mo = p.add ("midi_out");
        p.connect (n, "notes", mo, "notes");
        if (knob != nullptr) p.set (n, knob, v);
        return p;
    };
    {
        // MONO with 60 down, turned to POLY, 60 up, back to MONO: 60 is not a key still down.
        HuntLab::Player t (patch ("mode", 1.0f));
        const int box = 1;
        t.run (4, { on (60) });
        t.e.setParam (box, "mode", 0.0f);
        t.run (4, { off (60) });
        t.e.setParam (box, "mode", 1.0f);
        t.run (4, { on (64) });
        t.run (4, { off (64) });
        check (t.ons >= 2 && t.sounding.empty(), "notes in: a key let go in POLY isn't brought back by MONO (still on:" + t.list() + ")");
    }
    {
        HuntLab::Player t (patch());
        t.run (4, { on (60) });
        t.e.setParam (1, "channel", 2.0f);
        t.run (4, { off (60) });
        check (t.ons == 1 && t.sounding.empty(), "notes in: turning CHANNEL under a held key still hears the key go up (still on:" + t.list() + ")");
        t.run (4, { on (62) });
        check (t.ons == 1, "notes in: CHANNEL 2 doesn't play channel 1's new notes");
    }
    {
        HuntLab::Player t (patch());
        t.run (4, { on (60), HuntLab::pedal (true) });
        t.run (4, { off (60) });
        t.e.setParam (1, "channel", 2.0f);
        t.run (4, { HuntLab::pedal (false) });
        check (t.ons == 1 && t.sounding.empty(), "notes in: turning CHANNEL under the pedal still hears it go up (still on:" + t.list() + ")");
    }
    for (const auto* kind : { "arp", "spray" })
    {
        Patch p;
        const int k = p.add (kind), mo = p.add ("midi_out");
        p.connect (k, "notes", mo, "notes");
        HuntLab::Player t (p);
        t.e.setTransport (120.0, 0.0, false);
        t.run (20, { on (60) });
        t.e.setParam (k, "channel", 2.0f);
        t.run (4, { off (60) });
        t.run (60);
        const int before = t.ons;
        t.run (60);
        check (before > 0 && t.ons == before && t.sounding.empty(), std::string (kind) + ": turning CHANNEL under a held key still hears the key go up (still on:" + t.list() + ")");
    }
    {
        // The host stops and starts the plugin (prepareToPlay) with a key down: every key is forgotten.
        Patch p;
        const int k = p.add ("arp"), mo = p.add ("midi_out");
        p.connect (k, "notes", mo, "notes");
        HuntLab::Player t (p);
        t.e.setTransport (120.0, 0.0, false);
        t.run (20, { on (60) });
        t.e.prepare (sr, block);
        t.ons = 0;
        t.run (120);
        check (t.ons == 0, "arp: a key held when the host restarts the plugin doesn't play on for ever (" + std::to_string (t.ons) + " notes)");
    }
}

// THROW: no pad steps. A steady 0.5 goes in, so any jump is the pad's own.
void testThrowClicks()
{
    for (const char* pad : { "stutter", "dive" })
    {
        BoxRun t ("throw");
        t.set ("quantize", 0.0f);
        std::vector<std::function<float (int)>> in (7);
        in[0] = [] (int) { return 0.5f; };
        in[std::string (pad) == "stutter" ? 1u : 4u] = [] (int i) { return i >= (int) (sr * 0.25) && i < (int) (sr * 0.75) ? 1.0f : 0.0f; };
        const auto o = t.run ((int) sr, in, true);
        float step = 0.0f;
        int at = 0;
        for (int i = (int) (sr * 0.24); i < (int) sr; ++i)
            if (const float s = std::abs (o[0][(size_t) i] - o[0][(size_t) i - 1]); s > step) { step = s; at = i; }
        check (step < 0.02f, std::string ("THROW: ") + pad + " doesn't click (biggest step " + std::to_string (step) + " at " + std::to_string (at / sr) + " s)");
    }
}

// Each voice has its own randomness: two notes' noise adds as two noises
// (x 1.41), not as one twice as loud, and S&H gives each note its own steps.
void testVoiceRandomness()
{
    const auto noise = [] (int notes)
    {
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("noise"), out = p.add ("out");
        p.connect (n, "notes", o, "notes"); p.connect (o, "out", out, "in");
        p.set (o, "level", 0.1f);
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        return play (e, 1.0, [notes] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) for (int k = 0; k < notes; ++k) ev.push_back (on (60 + k)); }).rms (12000, 48000);
    };
    const float one = noise (1), two = noise (2);
    check (one > 0.0f && two > one * 1.2f && two < one * 1.7f, "noise: two notes are two noises (x " + std::to_string (two / one) + ")");

    // (The LFO straight into OUT: two notes with the same steps would be twice one.)
    const auto steps = [] (int notes)
    {
        Patch p;
        const int n = p.add ("notes_in"), l = p.add ("lfo"), out = p.add ("out");
        p.connect (n, "notes", l, "notes"); p.connect (l, "out", out, "in", 0.1f);
        p.set (l, "shape", 5.0f); // S&H
        p.set (l, "rate", 4.0f);
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        return play (e, 1.0, [notes] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 8 * block) for (int k = 0; k < notes; ++k) ev.push_back (on (60 + k)); }).l;
    };
    const auto a = steps (1), b = steps (2);
    float apart = 0.0f;
    for (size_t i = 0; i < a.size(); ++i) apart = std::max (apart, std::abs (2.0f * a[i] - b[i]));
    const auto first = (size_t) (10 * block);
    check (apart > 0.005f && std::abs (a[first]) > 1e-4f, "lfo: S&H gives each note its own steps, from the first one (apart " + std::to_string (apart)
                                                             + ", first " + std::to_string (a[first]) + ")");
}

// SCENES reach a Notes In box's own knobs (GLIDE, KEY LOW, VOICES...), an Out's
// bus and a MIDI Out's channel, from the first note on.
void testSceneNoteKnobs()
{
    Patch p;
    const int n = p.add ("notes_in"), m = p.add ("midi_out");
    p.connect (n, "notes", m, "notes");
    p.scenes.push_back (p.captureScene ("whole keyboard"));
    p.set (n, "low", 72.0f);
    p.set (n, "mode", 1.0f);
    p.set (m, "channel", 5.0f);
    p.scenes.push_back (p.captureScene ("high mono"));
    p.sceneControl.source = SceneControl::byMacro;
    p.sceneControl.macro = 3;
    struct Played { int ons, sounding, lastChannel; };
    const auto played = [&p] (float macro, const std::vector<MidiEvent>& events)
    {
        HuntLab::Player player (p);
        player.e.setMacro (3, macro);
        player.run (4, events);
        return Played { player.ons, (int) player.sounding.size(), player.lastChannel };
    };
    check (played (0.0f, { on (48) }).ons == 1 && played (1.0f, { on (48) }).ons == 0, "scenes: KEY LOW follows the scene, from the first note");
    check (played (0.0f, { on (74), on (77) }).sounding == 2 && played (1.0f, { on (74), on (77) }).sounding == 1, "scenes: MODE follows the scene (two keys: two notes, then one)");
    const int first = played (0.0f, { on (74) }).lastChannel, second = played (1.0f, { on (74) }).lastChannel;
    check (first == 1 && second == 5, "scenes: a MIDI Out's CHANNEL follows the scene (" + std::to_string (first) + ", " + std::to_string (second) + ")");

    // A key held while the scene moves away from it still ends.
    HuntLab::Player held (p);
    held.run (4, { on (48) });
    held.e.setMacro (3, 1.0f);
    held.run (4);
    held.run (4, { off (48) });
    check (held.sounding.empty(), "scenes: a key held through a scene change still ends (still on:" + held.list() + ")");

    // OUT's bus.
    Patch q;
    const int a = q.add ("notes_in"), o = q.add ("wavetable"), out = q.add ("out");
    q.connect (a, "notes", o, "notes"); q.connect (o, "out", out, "in");
    q.scenes.push_back (q.captureScene ("main"));
    q.set (out, "bus", 1.0f);
    q.scenes.push_back (q.captureScene ("out 2"));
    q.set (out, "bus", 0.0f);
    q.sceneControl = p.sceneControl;
    Engine e;
    e.prepare (sr, block);
    build (e, q);
    e.setMacro (3, 1.0f);
    std::vector<std::vector<float>> ch (4, std::vector<float> (block));
    float* c4[4];
    for (int k = 0; k < 4; ++k) c4[k] = ch[(size_t) k].data();
    const MidiEvent key = on (60);
    double mainE = 0.0, auxE = 0.0;
    for (int b = 0; b < 10; ++b)
    {
        e.process (c4, block, b == 0 ? &key : nullptr, b == 0 ? 1 : 0, 4);
        for (float x : ch[0]) mainE += x * x;
        for (float x : ch[2]) auxE += x * x;
    }
    check (auxE > 0.01 && mainE < 1.0e-9, "scenes: an Out's BUS follows the scene");
}

// Two recorders in one Capture slot (two copies of the plugin share the slots)
// each get their own take, and a recorder that goes away mid-take gives its up.
void testCaptureTogether()
{
    constexpr int slot = 6;
    Capture::prepareSlot (slot, sr);
    auto* a = Capture::beginTake (slot);
    auto* b = Capture::beginTake (slot);
    check (a != nullptr && b != nullptr && a != b, "capture: two recorders in one slot write two takes");
    Capture::publish (slot, a, 1000, sr);
    Capture::publish (slot, b, 2000, sr);
    check (b == nullptr || Capture::current (slot) == b, "capture: the last one done is the slot's take");

    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), c = p.add ("capture"), out = p.add ("out");
    p.connect (n, "notes", o, "notes"); p.connect (o, "out", c, "in"); p.connect (c, "out", out, "in");
    p.set (c, "slot", (float) slot); p.set (c, "record", 1.0f); p.set (c, "length", 1.0f); // 1 beat
    for (int k = 0; k < 8; ++k) { HuntLab::Player gone (p); gone.run (4); }
    const auto before = Capture::version (slot);
    HuntLab::Player stays (p);
    stays.run ((int) (sr / block));
    check (Capture::version (slot) == before + 1, "capture: a slot still records after recorders that never finished");
}

// Dragging a mod cable's drawn curve makes a table per move: the old ones go.
void testShaperCurvesFreed()
{
    Patch p;
    const int s = p.add ("mod_shaper");
    Engine e;
    e.prepare (sr, block);
    for (int k = 0; k < 600; ++k)
    {
        p.find (s)->data = "curve:0,-1,0;1," + std::to_string (k * 0.001) + ",0";
        build (e, p);
        std::vector<float> L (block), R (block);
        float* chans[2] = { L.data(), R.data() };
        e.process (chans, block, nullptr, 0);
    }
    const int live = numModCurveTables();
    check (live > 0 && live <= 80, "mod shaper: 600 curves in a row don't all stay in memory (" + std::to_string (live) + ")");
}

// A menu or a switch turned under a held note: no click, in any box (BoxSwap.h).
// A pitch that moves on a plucked string: no tick at each step.
void testTurnsUnderANote()
{
    const auto third = [] (const std::vector<float>& x, size_t i) { return std::abs (x[i] - 3.0f * x[i - 1] + 3.0f * x[i - 2] - x[i - 3]); };
    // notes > a smooth table > the box > out; `turn` is called before each of 60 blocks.
    const auto play = [] (const char* kind, const std::function<void (Engine&, int, int)>& turn)
    {
        Patch p;
        const int n = p.add ("notes_in"), b = p.add (kind), out = p.add ("out");
        if (std::string (kind) == "string") p.connect (n, "notes", b, "notes");
        else
        {
            const int o = p.add ("wavetable");
            p.set (o, "table", 8.0f);
            p.connect (n, "notes", o, "notes"); p.connect (o, "out", b, "in");
        }
        p.connect (b, "out", out, "in");
        HuntLab::Player t (p);
        MidiEvent on; on.note = 45; on.value = 0.8f;
        t.run (20, { on });
        std::vector<float> x;
        for (int k = 0; k < 60; ++k)
        {
            turn (t.e, b, k);
            t.run (1);
            x.insert (x.end(), t.L.begin(), t.L.end());
        }
        return x;
    };
    struct Turn { const char *kind, *knob; float other; };
    for (const auto& turn : { Turn { "onepole", "mode", 1 }, Turn { "fx_phaser", "fx_phaser_on", 0 }, Turn { "fx_chorus", "fx_chorus_on", 0 },
                              Turn { "fx_reverb", "fx_reverb_on", 0 }, Turn { "modal_body", "direct", 0 } })
    {
        const auto* def = &findKind (turn.kind)->params[(size_t) findKind (turn.kind)->paramIndex (turn.knob)];
        const auto x = play (turn.kind, [&] (Engine& e, int box, int k) { if (k % 15 == 0) e.setParam (box, turn.knob, k % 30 == 0 ? turn.other : def->def); });
        float worst = 0.0f;
        for (size_t i = 3; i < x.size(); ++i) worst = std::max (worst, third (x, i));
        check (worst < 0.05f, std::string ("turned under a note: ") + turn.kind + " " + turn.knob + " does not click (" + std::to_string (worst) + ")");
    }
    const auto x = play ("string", [] (Engine& e, int box, int k) { e.setParam (box, "semi", -12.0f + 24.0f * (float) k / 59.0f); });
    std::vector<float> ratios;
    for (size_t at = 64 * 32; at + 64 < x.size(); at += 64)
    {
        float here = 0.0f, around = 1.0e-9f;
        for (size_t i = at; i < at + 4; ++i) here = std::max (here, third (x, i));
        for (size_t i = at - 28; i < at + 32; ++i) if (i < at - 1 || i >= at + 5) around = std::max (around, third (x, i));
        ratios.push_back (here / around);
    }
    std::sort (ratios.begin(), ratios.end());
    check (ratios[ratios.size() * 3 / 4] < 2.0f, "a pitch moving on a plucked string does not tick (" + std::to_string (ratios[ratios.size() * 3 / 4]) + ")");
}

void runBugHuntTests()
{
    testTurnsUnderANote();
    testSceneDefaults();
    testCableToolMemory();
    testHeldKeyChanges();
    testThrowClicks();
    testVoiceRandomness();
    testSceneNoteKnobs();
    testCaptureTogether();
    testShaperCurvesFreed();
}
