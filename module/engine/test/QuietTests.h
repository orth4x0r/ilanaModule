// Included by EngineTest.cpp: what the engine does at the edges of loudness, the ceiling at 0 dBFS and the effects
// and knobs that rest while nothing plays.
void testCeiling()
{
    const auto patchAt = [] (float level)
    {
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), f = p.add ("fx_eq"), out = p.add ("out");
        p.connect (n, "notes", o, "notes");
        p.connect (o, "out", f, "in");
        p.connect (f, "out", out, "in");
        p.set (f, "fx_eq_low_gain", 18.0f);
        p.set (f, "fx_eq_mid_gain", 18.0f);
        p.set (out, "level", level);
        return p;
    };
    const auto chord = [] (int64_t pos, std::vector<MidiEvent>& ev)
    {
        if (pos == 0) for (int k = 0; k < 8; ++k) ev.push_back (on (36 + 7 * k, 1.0f));
        if (pos >= (int64_t) sr && pos < (int64_t) sr + block) for (int k = 0; k < 8; ++k) ev.push_back (off (36 + 7 * k));
    };
    Engine loud, quiet;
    loud.prepare (sr, block);
    quiet.prepare (sr, block);
    check (build (loud, patchAt (1.0f)) && build (quiet, patchAt (0.01f)), "ceiling: the patches build");
    const auto a = play (loud, 1.5, chord), b = play (quiet, 1.5, chord);
    check (b.peak() * 100.0f > 2.0f && b.peak() < 1.0f, "ceiling: the patch would come out over 0 dBFS (" + std::to_string (b.peak() * 100.0f) + ")");
    check (a.finite() && a.peak() <= 1.0f && a.peak() > 0.9f, "ceiling: nothing over 0 dBFS leaves the plugin (" + std::to_string (a.peak()) + ")");
}

// An effect asleep must sound like one that never sleeps: the longest echo still comes, and what is played later is the same.
void testSilenceSleep()
{
    const auto render = [] (bool asleepAllowed, double seconds, const char* fx, const std::vector<std::pair<const char*, float>>& knobs, double& cpuAtRest)
    {
        SilenceSleep::disabled = ! asleepAllowed;
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), f = p.add (fx), out = p.add ("out");
        p.connect (n, "notes", o, "notes");
        p.connect (o, "out", f, "in");
        p.connect (f, "out", out, "in");
        for (const auto& [id, value] : knobs) p.set (f, id, value);
        Engine e;
        e.prepare (sr, block);
        e.setTransport (30.0, 0.0, false);
        check (build (e, p), std::string ("sleep: the ") + fx + " patch builds");
        std::chrono::steady_clock::time_point from;
        cpuAtRest = 0.0;
        const auto r = play (e, seconds, [&] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            const auto at = [&] (double t) { return pos >= (int64_t) (t * sr) && pos < (int64_t) (t * sr) + block; };
            if (at (0.0) || at (seconds - 1.0)) ev.push_back (on (60));
            if (at (0.1)) ev.push_back (off (60));
            if (at (seconds - 2.5)) from = std::chrono::steady_clock::now();
            if (at (seconds - 1.5)) cpuAtRest = std::chrono::duration<double> (std::chrono::steady_clock::now() - from).count();
        });
        SilenceSleep::disabled = false;
        return r;
    };
    double restAwake = 0.0, restAsleep = 0.0;
    // One echo 8 s after a short note (1/1 at 30 BPM), nothing in between.
    const std::vector<std::pair<const char*, float>> echo { { "fx_delay_sync", 1.0f }, { "fx_delay_div", 0.0f }, { "fx_delay_mix", 0.5f }, { "fx_delay_feedback", 0.0f } };
    const auto awake = render (false, 24.0, "fx_delay", echo, restAwake), asleep = render (true, 24.0, "fx_delay", echo, restAsleep);
    check (awake.rms ((size_t) (8.0 * sr), (size_t) (8.2 * sr)) > 0.01f, "sleep: the echo comes 8 s after the note");
    check (awake.l == asleep.l && awake.r == asleep.r, "sleep: a delay that may sleep sounds exactly like one that never does");
    const auto reverbAwake = render (false, 24.0, "fx_reverb", {}, restAwake), reverbAsleep = render (true, 24.0, "fx_reverb", {}, restAsleep);
    check (reverbAsleep.rms ((size_t) (23.2 * sr), (size_t) (24.0 * sr)) > 0.5f * reverbAwake.rms ((size_t) (23.2 * sr), (size_t) (24.0 * sr)),
           "sleep: a reverb wakes with the next note");
    check (restAsleep < 0.7 * restAwake, "sleep: a silent reverb costs less (" + std::to_string (restAwake * 100.0) + " % -> " + std::to_string (restAsleep * 100.0) + " % of a core)");
}
