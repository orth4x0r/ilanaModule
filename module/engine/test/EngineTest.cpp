// ilanaModule engine tests (step 1, slice 1). Headless: builds patches, plays
// MIDI into the engine and checks what comes out.
#include "Capture.h"
#include "Mutate.h"
#include "dsp/SamplePlayer.h"
#include "dsp/KarplusStrong.h"
#include "Engine.h"
#include "compiler/Jit.h"
#include "compiler/Split.h"
#include "GroupLibrary.h"
#include "ImportIlana.h"
#include "Dx7Bank.h"
#include "Module.h"
#include "Tables.h"

#include "dsp/WavetableDoc.h"
#include "dsp/WavetableOscillator.h"

#include <set>
#include <juce_core/juce_core.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <thread>
#include <vector>

using namespace ilm;

namespace
{
int failures = 0, checks = 0;

void check (bool ok, const std::string& what)
{
    ++checks;
    if (! ok) ++failures;
    std::printf ("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}

constexpr double sr = 48000.0;
constexpr int block = 512;

struct Render
{
    std::vector<float> l, r;
    int maxVoices = 0;
    float peak() const
    {
        float p = 0;
        for (size_t i = 0; i < l.size(); ++i) p = std::max ({ p, std::abs (l[i]), std::abs (r[i]) });
        return p;
    }
    bool finite() const
    {
        for (size_t i = 0; i < l.size(); ++i)
            if (! std::isfinite (l[i]) || ! std::isfinite (r[i])) return false;
        return true;
    }
    float rms (size_t from, size_t to) const
    {
        double s = 0;
        to = std::min (to, l.size());
        for (size_t i = from; i < to; ++i) s += 0.5 * (l[i] * l[i] + r[i] * r[i]);
        return to > from ? (float) std::sqrt (s / (double) (to - from)) : 0.0f;
    }
    // The biggest sample-to-sample step in a range: a click shows up here.
    float maxStep (size_t from, size_t to) const
    {
        float m = 0;
        to = std::min (to, l.size());
        for (size_t i = std::max<size_t> (from, 1); i < to; ++i)
            m = std::max ({ m, std::abs (l[i] - l[i - 1]), std::abs (r[i] - r[i - 1]) });
        return m;
    }
    // Upward zero crossings per second of the left channel (a rough pitch).
    double crossingsHz (size_t from, size_t to) const
    {
        int n = 0;
        to = std::min (to, l.size());
        for (size_t i = from + 1; i < to; ++i)
            if (l[i - 1] <= 0.0f && l[i] > 0.0f) ++n;
        return n * sr / (double) (to - from);
    }
};

// Plays the engine for `seconds`; `at` is called before each block with the
// block's first sample and may add events or edit the patch.
Render play (Engine& e, double seconds, const std::function<void (int64_t, std::vector<MidiEvent>&)>& at = {})
{
    Render out;
    const int64_t total = (int64_t) (seconds * sr);
    std::vector<float> L (block), R (block);
    float* chans[2] = { L.data(), R.data() };
    for (int64_t pos = 0; pos < total; pos += block)
    {
        std::vector<MidiEvent> events;
        if (at) at (pos, events);
        const int n = (int) std::min<int64_t> (block, total - pos);
        e.process (chans, n, events.data(), (int) events.size());
        out.l.insert (out.l.end(), L.begin(), L.begin() + n);
        out.r.insert (out.r.end(), R.begin(), R.begin() + n);
        out.maxVoices = std::max (out.maxVoices, e.stats().activeVoices);
        e.collectGarbage();
    }
    return out;
}

MidiEvent on (int note, float vel = 0.8f, int sample = 0) { MidiEvent m; m.type = MidiEvent::NoteOn; m.note = note; m.value = vel; m.sample = sample; return m; }
MidiEvent off (int note, int sample = 0) { MidiEvent m; m.type = MidiEvent::NoteOff; m.note = note; m.sample = sample; return m; }

// Notes In -> Wavetable -> Filter -> VCA (gain from an envelope) -> Out, an
// LFO (ONCE) on the cutoff: the day-one patch.
struct DayOne
{
    Patch p;
    int notes, osc, filter, env, vca, lfo, out;
    DayOne()
    {
        notes = p.add ("notes_in"); osc = p.add ("wavetable"); filter = p.add ("filter");
        env = p.add ("env"); vca = p.add ("vca"); lfo = p.add ("lfo"); out = p.add ("out");
        p.connect (notes, "notes", osc, "notes");
        p.connect (notes, "notes", env, "notes");
        p.connect (osc, "out", filter, "in");
        p.connect (filter, "out", vca, "in");
        p.set (vca, "gain", 0.0f);
        p.connect (env, "out", vca, "param:gain", 1.0f);
        p.connect (vca, "out", out, "in");
        p.connect (lfo, "out", filter, "param:cutoff", 0.15f);
        p.set (env, "release", 0.2f);
        p.set (osc, "table", 1.0f);
    }
};

bool build (Engine& e, const Patch& p)
{
    std::string error;
    const bool ok = e.setPatch (p, &error);
    if (! ok) std::printf ("  setPatch: %s\n", error.c_str());
    return ok;
}

void testCatalog()
{
    juce::var v;
    check (juce::JSON::parse (juce::String (catalogJson()), v).wasOk() && v.getProperty ("kinds", {}).size() == (int) catalog().size(),
           "catalog JSON parses and lists every kind (" + std::to_string (catalog().size()) + ")");
    bool ids = true;
    for (auto& k : catalog()) ids = ids && (k.create != nullptr || k.part != nullptr) && findKind (k.id) == &k;
    check (ids, "every kind has a factory and is found by id");
    bool sectionsOk = true, allSectioned = true;
    for (auto& k : catalog())
    {
        std::map<std::string, int> seen;
        for (auto& sec : k.sections)
            for (auto& id : sec.params)
            {
                if (k.paramIndex (id) < 0) { sectionsOk = false; std::printf ("  %s: section %s names %s\n", k.id.c_str(), sec.title.c_str(), id.c_str()); }
                if (++seen[id] > 1) { sectionsOk = false; std::printf ("  %s: %s in two sections\n", k.id.c_str(), id.c_str()); }
            }
        for (auto& p : k.params)
            if (! k.params.empty() && seen.count (p.id) == 0) { allSectioned = false; std::printf ("  %s: %s in no section\n", k.id.c_str(), p.id.c_str()); }
    }
    check (sectionsOk && allSectioned, "card sections: every knob in exactly one section, every name a knob");
    check (Tables::count() > 100 && Tables::names().size() == (size_t) Tables::count(), "factory wavetables listed");
    const auto* env = findKind ("env");
    const auto& attack = env->params[(size_t) env->paramIndex ("attack")];
    check (std::abs (attack.denormalise (attack.normalise (0.25f)) - 0.25f) < 1e-4f, "log knob normalise round trip");
}

void testJson()
{
    DayOne d;
    d.p.name = "day one";
    d.p.find (d.lfo)->perNote = true;
    d.p.connect (d.env, "out", d.filter, "param:cutoff", 0.3f, Reduce::Loudest);
    const auto json = d.p.toJson();
    Patch back;
    std::string error;
    const bool ok = Patch::fromJson (json, back, error);
    check (ok && back.toJson() == json && back.nextId == d.p.nextId, "patch JSON round trip");
    {
        Patch r = d.p;
        r.cables.front().via = { { 120.0f, 40.0f }, { 300.0f, -20.0f } };
        Patch rb;
        std::string err;
        check (Patch::fromJson (r.toJson(), rb, err) && rb.cables.front().via.size() == 2 && rb.cables.front().via[1][1] == -20.0f,
               "a cable's reroute dots survive the patch file");
    }
    Patch bad;
    check (! Patch::fromJson ("{\"format\": 99}", bad, error), "a newer patch format is refused");
}

void testBadPatches()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    p.add ("no_such_box");
    check (! e.setPatch (p), "unknown box kind refused");
    Patch q;
    const int n = q.add ("notes_in"), f = q.add ("filter");
    q.connect (n, "notes", f, "in");
    check (! e.setPatch (q), "notes into an audio input refused");
    Patch r;
    const int o = r.add ("wavetable"), f2 = r.add ("filter");
    r.connect (o, "out", f2, "param:nope");
    check (! e.setPatch (r), "cable to a missing knob refused");
}

void testDayOne()
{
    Engine e;
    e.prepare (sr, block);
    DayOne d;
    check (build (e, d.p), "day-one patch builds");
    auto out = play (e, 2.0, [] (int64_t pos, std::vector<MidiEvent>& ev)
    {
        if (pos == 0) { ev.push_back (on (48)); ev.push_back (on (55, 0.7f, 100)); ev.push_back (on (60, 0.6f, 200)); }
        if (pos == block * 94) { ev.push_back (off (48, 3)); ev.push_back (off (55, 3)); ev.push_back (off (60, 3)); }
    });
    check (out.finite(), "day-one: no NaN or inf");
    const float held = out.rms (4800, 40000);
    check (held > 0.02f && out.peak() < 4.0f, "day-one: sounds while held (rms " + std::to_string (held) + ", peak " + std::to_string (out.peak()) + ")");
    check (out.maxVoices == 3, "day-one: three voices (" + std::to_string (out.maxVoices) + ")");
    check (e.stats().activeVoices == 0 && out.rms (out.l.size() - 4800, out.l.size()) < 1e-4f, "day-one: voices end after the release");
}

// PER NOTE audio into a ONCE box is summed: two notes together equal the
// two rendered alone, added.
void testSumming()
{
    auto render = [] (std::vector<int> notes)
    {
        Engine e;
        e.prepare (sr, block);
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
        p.connect (n, "notes", o, "notes");
        p.connect (o, "out", out, "in");
        build (e, p);
        return play (e, 0.5, [notes] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) for (int note : notes) ev.push_back (on (note));
        });
    };
    const auto a = render ({ 60 }), b = render ({ 67 }), both = render ({ 60, 67 });
    float err = 0;
    for (size_t i = 0; i < both.l.size(); ++i) err = std::max (err, std::abs (both.l[i] - a.l[i] - b.l[i]));
    check (err < 1e-4f && a.rms (0, a.l.size()) > 0.01f, "PER NOTE into ONCE sums the voices (max error " + std::to_string (err) + ")");
}

// A ONCE oscillator follows the newest note.
void testOnceFollowsNewest()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
    p.find (o)->perNote = false;
    p.connect (n, "notes", o, "notes");
    p.connect (o, "out", out, "in");
    build (e, p);
    auto r = play (e, 1.0, [] (int64_t pos, std::vector<MidiEvent>& ev)
    {
        if (pos == 0) ev.push_back (on (57));               // A3 220 Hz
        if (pos == block * 47) ev.push_back (on (69));      // A4 440 Hz, held with the first
    });
    const double first = r.crossingsHz (4800, 22000), second = r.crossingsHz (30000, 47000);
    check (std::abs (first - 220.0) < 8.0 && std::abs (second - 440.0) < 8.0,
           "ONCE box plays the newest note (" + std::to_string ((int) first) + " Hz then " + std::to_string ((int) second) + " Hz)");
}

// The reduce menu: per-note velocity onto a ONCE knob.
void testReduce()
{
    auto gainFor = [] (Reduce mode, bool cable)
    {
        Engine e;
        e.prepare (sr, block);
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), vca = p.add ("vca"), out = p.add ("out");
        p.find (o)->perNote = false;
        p.find (vca)->perNote = false;
        p.connect (n, "notes", o, "notes");
        p.connect (o, "out", vca, "in");
        p.connect (vca, "out", out, "in");
        if (cable) { p.set (vca, "gain", 0.0f); p.connect (n, "velocity", vca, "param:gain", 1.0f, mode); }
        build (e, p);
        auto r = play (e, 0.6, [] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) { ev.push_back (on (60, 0.8f)); ev.push_back (on (64, 0.2f, 10)); }
        });
        return r.rms (9600, 28800);
    };
    const float ref = gainFor (Reduce::Newest, false);
    const float newest = gainFor (Reduce::Newest, true) / ref;
    const float loudest = gainFor (Reduce::Loudest, true) / ref;
    const float average = gainFor (Reduce::Average, true) / ref;
    check (std::abs (newest - 0.2f) < 0.01f && std::abs (loudest - 0.8f) < 0.01f && std::abs (average - 0.5f) < 0.01f,
           "reduce menu: newest " + std::to_string (newest) + ", loudest " + std::to_string (loudest) + ", average " + std::to_string (average));
}

// Edits while a note plays: no click, boxes keep their state.
void testEdits()
{
    Engine e;
    e.prepare (sr, block);
    DayOne d;
    d.p.find (d.lfo)->params["rate"] = 0.5f;
    build (e, d.p);
    const int64_t editAt = block * 40;
    std::vector<std::pair<std::string, int64_t>> edits;
    int step = 0;
    auto r = play (e, 2.4, [&] (int64_t pos, std::vector<MidiEvent>& ev)
    {
        if (pos == 0) ev.push_back (on (52));
        if (pos >= editAt && (pos - editAt) % (block * 16) == 0 && step < 5)
        {
            switch (step)
            {
                case 0: d.p.set (d.filter, "cutoff", 600.0f); edits.push_back ({ "knob edit", pos }); break;
                case 1: d.p.disconnect (d.lfo, "out", d.filter, "param:cutoff"); edits.push_back ({ "cable removed", pos }); break;
                case 2: d.p.connect (d.lfo, "out", d.filter, "param:reso", 0.3f); edits.push_back ({ "cable added", pos }); break;
                case 3: { const int mix = d.p.add ("mix"); d.p.disconnect (d.vca, "out", d.out, "in");
                          d.p.connect (d.vca, "out", mix, "in1"); d.p.connect (mix, "out", d.out, "in");
                          edits.push_back ({ "box inserted on a cable", pos }); break; }
                case 4: d.p.remove (d.filter); d.p.connect (d.osc, "out", d.vca, "in"); edits.push_back ({ "box removed", pos }); break;
            }
            ++step;
            build (e, d.p);
        }
    });
    const float before = r.maxStep (4800, (size_t) editAt);
    for (auto& [name, pos] : edits)
    {
        // Not steeper than the sound before the edit or the sound it leads to
        // (a removed filter leaves a raw saw, whose own edge is steep).
        const float around = r.maxStep ((size_t) pos, (size_t) pos + 1024);
        const float after = r.maxStep ((size_t) pos + 1024, (size_t) pos + block * 16);
        check (around <= std::max (before, after) * 1.6f + 0.002f,
               "edit while playing, " + name + ": no click (max step " + std::to_string (around) + " vs " + std::to_string (std::max (before, after)) + ")");
    }
    check (r.rms ((size_t) editAt + block * 16 * 4 + 2048, (size_t) editAt + block * 16 * 5) > 0.02f, "still sounding after the edits (state kept)");
    check (r.finite(), "edits: no NaN");
}

// A loop: filter out back into its own input through a Mix.
void testFeedback()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), mix = p.add ("mix"), f = p.add ("filter"), out = p.add ("out");
    p.find (mix)->perNote = true;
    p.connect (n, "notes", o, "notes");
    p.connect (o, "out", mix, "in1");
    p.connect (mix, "out", f, "in");
    p.connect (f, "out", mix, "in2", 3.0f); // way past unity: the guard must hold it
    p.connect (f, "out", out, "in");
    p.set (f, "reso", 0.9f);
    check (build (e, p), "feedback patch builds");
    auto r = play (e, 2.0, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (45, 1.0f)); });
    check (r.finite() && r.peak() < 50.0f && r.rms (48000, 96000) > 0.01f,
           "feedback loop stays bounded (peak " + std::to_string (r.peak()) + ")");
}

void testStealing()
{
    Engine e;
    e.prepare (sr, block);
    DayOne d;
    d.p.set (d.notes, "voices", 2.0f);
    build (e, d.p);
    auto r = play (e, 1.5, [] (int64_t pos, std::vector<MidiEvent>& ev)
    {
        if (pos == 0) { ev.push_back (on (60)); ev.push_back (on (64, 0.8f, 50)); ev.push_back (on (67, 0.8f, 100)); }
        if (pos == block * 40) { ev.push_back (off (60)); ev.push_back (off (64)); ev.push_back (off (67)); }
    });
    check (r.maxVoices == 2 && r.finite(), "voices = 2: a third note steals (max " + std::to_string (r.maxVoices) + ")");
    check (e.stats().activeVoices == 0, "stolen voices end too");
}

// A looping sample never ends by itself: once its envelope has closed it,
// the released voice must stop running. An echo inside the voice must still
// be heard after its gap, and an envelope on a ONCE box must finish its move.
void testSilentVoicesEnd()
{
    auto voicesAfter = [] (const Patch& p, double seconds, Render& r)
    {
        Engine e;
        e.prepare (sr, block);
        check (build (e, p), "a looping sampler patch builds");
        r = play (e, seconds, [] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            for (int k = 0; k < 6; ++k)
            {
                if (pos == block * 10 * k) ev.push_back (on (48 + k * 3));
                if (pos == block * (10 * k + 8)) ev.push_back (off (48 + k * 3));
            }
        });
        return e.stats().activeVoices;
    };
    auto looping = [] (Patch& p, int& env, int& vca, int& out)
    {
        const int n = p.add ("notes_in"), s = p.add ("sampler");
        env = p.add ("env"); vca = p.add ("vca"); out = p.add ("out");
        p.connect (n, "notes", s, "notes");
        p.connect (n, "notes", env, "notes");
        p.connect (s, "out", vca, "in");
        p.connect (env, "out", vca, "param:gain", 1.0f);
        p.set (vca, "gain", 0.0f);
        p.set (env, "release", 0.05f);
        p.set (s, "sample_loop", 1.0f);
        for (auto& m : p.modules) if (m.id == s) m.data = "factory:0";
    };
    int env, vca, out;
    Render r;
    {
        Patch p;
        looping (p, env, vca, out);
        p.connect (vca, "out", out, "in");
        const int left = voicesAfter (p, 2.5, r);
        check (left == 0 && r.peak() > 0.02f, "a looping sample's voices end once they are silent (" + std::to_string (left) + " of 6 left)");
    }
    {
        Patch p;
        looping (p, env, vca, out);
        const int echo = p.add ("fx_delay");
        p.find (echo)->perNote = true;
        p.set (echo, "fx_delay_on", 1.0f);
        p.set (echo, "fx_delay_time", 1500.0f);
        p.set (echo, "fx_delay_time_r", 1500.0f);
        p.set (echo, "fx_delay_mix", 0.5f);
        p.connect (vca, "out", echo, "in");
        p.connect (echo, "out", out, "in");
        const int left = voicesAfter (p, 1.4, r);
        Render again;
        voicesAfter (p, 2.4, again);
        const float heard = again.rms ((size_t) (1.6 * sr), (size_t) (2.1 * sr));
        check (left > 0 && heard > 1.0e-3f, "an echo inside the voice is still heard after its gap (rms " + std::to_string (heard) + ")");
    }
    {
        Patch p;
        looping (p, env, vca, out);
        p.connect (vca, "out", out, "in");
        const int slow = p.add ("env"), lp = p.add ("filter");
        p.find (lp)->perNote = false;
        p.set (slow, "release", 2.0f);
        for (auto& m : p.modules) if (m.kind == "notes_in") p.connect (m.id, "notes", slow, "notes");
        p.connect (slow, "out", lp, "param:cutoff", 0.5f);
        p.connect (lp, "out", out, "in");
        const int left = voicesAfter (p, 1.6, r);
        check (left > 0, "a voice whose envelope still moves a ONCE box runs on (" + std::to_string (left) + ")");
    }
}

void testPerNoteSwitch()
{
    // A stateless box with two notes (the level must not move), then a box
    // with state (a filter) under one note: its new copy fades in.
    for (int which = 0; which < 2; ++which)
    {
        Engine e;
        e.prepare (sr, block);
        DayOne d;
        build (e, d.p);
        const int64_t at = block * 30;
        auto r = play (e, 1.0, [&] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) { ev.push_back (on (55)); if (which == 0) ev.push_back (on (62)); }
            if (pos == at) { d.p.find (which == 0 ? d.vca : d.filter)->perNote = false; build (e, d.p); }
        });
        const float before = r.maxStep (12000, (size_t) at);
        const float around = r.maxStep ((size_t) at, (size_t) at + 1024);
        check (r.finite() && around <= before * 1.6f + 0.002f && r.rms ((size_t) at + 4800, (size_t) at + 9600) > 0.02f,
               std::string ("PER NOTE -> ONCE switch while playing (") + (which == 0 ? "VCA, 2 notes" : "filter, 1 note")
                   + "): no click (" + std::to_string (around) + " vs " + std::to_string (before) + ")");
    }
}

void benchCpu()
{
    Engine e;
    e.prepare (sr, block);
    DayOne d;
    d.p.set (d.osc, "unison", 4.0f);
    d.p.set (d.filter, "type", 4.0f);
    build (e, d.p);
    const double seconds = 10.0;
    const auto t0 = std::chrono::steady_clock::now();
    auto r = play (e, seconds, [] (int64_t pos, std::vector<MidiEvent>& ev)
    {
        if (pos == 0) for (int k = 0; k < 8; ++k) ev.push_back (on (48 + k * 3, 0.7f, k));
    });
    const double took = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("cpu: day-one patch, 8 voices x 4 unison, ladder filter: %.2f%% of one core (%.3f s for %.0f s)\n",
                 100.0 * took / seconds, took, seconds);
    check (r.finite(), "bench render finite");
}
} // namespace

// Slice 3: every ilanaSynth effect as a box. Each plays a held note through
// it: never NaN, never runs away; most change the sound (some wait for a
// trigger or a tempo, so they may pass the note through).
size_t residentKb()
{
    juce::File status ("/proc/self/status");
    for (auto& line : juce::StringArray::fromLines (status.loadFileAsString()))
        if (line.startsWith ("VmRSS:")) return (size_t) line.fromFirstOccurrenceOf (":", false, false).trim().getLargeIntValue();
    return 0;
}

void testFxBoxes()
{
    int kinds = 0, changed = 0, silent = 0;
    std::string bad;
    Render dry;
    {
        Engine e;
        e.prepare (sr, block);
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
        p.connect (n, "notes", o, "notes");
        p.connect (o, "out", out, "in");
        p.set (o, "table", 1.0f);
        build (e, p);
        dry = play (e, 1.0, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
    }
    const auto before = residentKb();
    for (const auto& k : catalog())
    {
        if (k.id.rfind ("fx_", 0) != 0) continue;
        ++kinds;
        Engine e;
        e.prepare (sr, block);
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), fx = p.add (k.id), out = p.add ("out");
        p.connect (n, "notes", o, "notes");
        p.connect (o, "out", fx, "in");
        p.connect (fx, "out", out, "in");
        p.set (o, "table", 1.0f);
        if (! build (e, p)) { bad += " " + k.id + "(build)"; continue; }
        auto r = play (e, 1.0, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
        if (! r.finite() || r.peak() > 8.0f) bad += " " + k.id + "(peak " + std::to_string (r.peak()) + ")";
        if (r.rms (4800, 48000) < 1e-3f) ++silent;
        float diff = 0;
        for (size_t i = 0; i < r.l.size(); ++i) diff = std::max (diff, std::abs (r.l[i] - dry.l[i]));
        if (diff > 1e-3f) ++changed;
    }
    check (kinds >= 41, "every ilanaSynth effect is a box (" + std::to_string (kinds) + ")");
    check (bad.empty(), "effect boxes: no NaN, no runaway" + (bad.empty() ? std::string() : ":" + bad));
    check (changed >= kinds - 6, "effect boxes change the sound (" + std::to_string (changed) + " of " + std::to_string (kinds)
                                     + ", " + std::to_string (silent) + " silent)");
    const auto after = residentKb();
    std::printf ("  (memory after running every effect box once: %+.1f MB)\n", ((double) after - (double) before) / 1024.0);
}

void testFxBoxMemory()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
    p.connect (n, "notes", o, "notes");
    int last = o;
    for (int k = 0; k < 8; ++k)
    {
        const int fx = p.add ("fx_delay");
        p.connect (last, "out", fx, "in");
        last = fx;
    }
    p.connect (last, "out", out, "in");
    const auto before = residentKb();
    check (build (e, p), "eight Delay boxes in a row build");
    const auto mb = ((double) residentKb() - (double) before) / 1024.0;
    std::printf ("  (one ONCE effect box: about %.1f MB)\n", mb / 8.0);
    check (mb / 8.0 < 40.0, "an effect box stays under 40 MB");
}

// FM: a 2-Op Stack with the modulator at 0 plays a sine at the note's pitch;
// turning the modulator up adds partials (the waveform's steps grow).

// ------------------------------------------------------------ step 2: split blocks
Render playChord (const Patch& p, double seconds = 1.0)
{
    Engine e;
    e.prepare (sr, block);
    if (! build (e, p)) return {};
    return play (e, seconds, [] (int64_t pos, std::vector<MidiEvent>& ev)
    {
        static const bool single = std::getenv ("ILM_SINGLE") != nullptr;
        if (pos == 0) { ev.push_back (on (57, 0.8f)); if (! single) ev.push_back (on (64, 0.6f, 100)); }
        if (single) return;
        if (pos == block * 20) ev.push_back (on (69, 0.7f, 7));
        if (pos == block * 60) ev.push_back (off (57));
    });
}

// Largest difference between two renders, dB under the louder one's peak.
double diffDb (const Render& a, const Render& b)
{
    double peak = 1e-12, d = 0.0;
    for (size_t i = 0; i < a.l.size() && i < b.l.size(); ++i)
    {
        peak = std::max ({ peak, (double) std::abs (a.l[i]), (double) std::abs (b.l[i]) });
        d = std::max ({ d, (double) std::abs (a.l[i] - b.l[i]), (double) std::abs (a.r[i] - b.r[i]) });
    }
    if (a.l.size() != b.l.size() || a.l.empty()) return 999.0;
    return d <= 0.0 ? -400.0 : 20.0 * std::log10 (d / peak);
}

Patch fmPatch (int algorithm)
{
    Patch p;
    const int n = p.add ("notes_in"), fm = p.add ("fm"), out = p.add ("out");
    p.connect (n, "notes", fm, "notes");
    p.connect (fm, "out", out, "in");
    p.set (fm, "algorithm", (float) algorithm);
    p.set (fm, "feedback", 0.6f);
    for (int o = 1; o <= 6; ++o) { p.set (fm, "level" + std::to_string (o), 0.15f * (float) o); p.set (fm, "ratio" + std::to_string (o), 0.5f + 0.75f * (float) o); }
    p.set (fm, "fine", 7.0f);
    return p;
}

// A random block of parts with random cables (loops included), fed by notes.
Patch randomBlock (uint32_t seed)
{
    auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return (float) (seed >> 8) / 16777216.0f; };
    Patch p;
    const int n = p.add ("notes_in"), out = p.add ("out");
    // No thresholds (Comparator, Logic) and no cables onto stepped knobs: a
    // last-bit difference there flips a step, which is not a compiler error.
    const char* kinds[] { "fm_op", "fm_op", "fm_op", "vca", "svf", "onepole", "math", "slew", "z1", "xfade", "dc_block", "fm_op", "vca", "mix", "delay_line" };
    BoxGroup g;
    g.name = "random";
    g.split = true;
    std::vector<int> ids;
    const int count = 4 + (int) (rnd() * 6.0f);
    for (int i = 0; i < count; ++i)
    {
        const int id = p.add (kinds[(size_t) (rnd() * 14.99f)]);
        ids.push_back (id);
        g.members.push_back (id);
        const auto* k = findKind (p.find (id)->kind);
        for (auto& d : k->params) p.set (id, d.id, d.denormalise (0.15f + 0.7f * rnd()));
        if (k->id == "fm_op") p.connect (n, "notes", id, "notes");
    }
    p.connect (ids[0], "out", out, "in");
    if (findKind (p.find (ids[0])->kind)->outputs[0].type == PortType::Mod) p.cables.back().toPort = "param:level";
    for (int c = 0; c < count * 2; ++c)
    {
        const int a = ids[(size_t) (rnd() * (float) count * 0.999f)], b = ids[(size_t) (rnd() * (float) count * 0.999f)];
        const auto* ka = findKind (p.find (a)->kind);
        const auto* kb = findKind (p.find (b)->kind);
        const auto& from = ka->outputs[(size_t) (rnd() * (float) ka->outputs.size() * 0.999f)];
        const auto& target = kb->params.empty() ? ParamDef() : kb->params[(size_t) (rnd() * (float) kb->params.size() * 0.999f)];
        if (rnd() < 0.3f && ! kb->params.empty() && target.kind == ParamKind::Continuous)
            p.connect (a, from.id, b, "param:" + target.id, 0.2f * (rnd() - 0.5f));
        else
        {
            std::vector<const PortDef*> ins;
            for (auto& q : kb->inputs) if (q.type != PortType::Notes) ins.push_back (&q);
            // Small depths: loops stay contractive (a deep FM loop is chaotic,
            // and chaos grows the last bit of any two builds apart).
            if (! ins.empty()) p.connect (a, from.id, b, ins[(size_t) (rnd() * (float) ins.size() * 0.999f)]->id, 0.02f + 0.13f * rnd());
        }
    }
    g.id = p.nextId++;
    p.groups.push_back (g);
    return p;
}

// Roadmap step 3: Envelope, LFO, MSEG, WEST and Sequencer split open play
// what their boxes play.
Patch modPatch (const char* kind, float base, float depth, std::function<void (Patch&, int)> set, int& box)
{
    Patch p;
    const int n = p.add ("notes_in"), w = p.add ("wavetable"), vca = p.add ("vca"), out = p.add ("out");
    box = p.add (kind);
    p.connect (n, "notes", w, "notes");
    p.connect (w, "out", vca, "in");
    p.set (vca, "gain", base);
    if (! findKind (kind)->inputs.empty() && findKind (kind)->inputs[0].type == PortType::Notes) p.connect (n, "notes", box, "notes");
    p.connect (box, "out", vca, "param:gain", depth);
    p.connect (vca, "out", out, "in");
    set (p, box);
    return p;
}

void testModSplits()
{
    if (! jit::available()) return;
    auto compare = [] (const char* what, const std::vector<std::pair<std::string, std::function<void (Patch&, int)>>>& cases,
                       const char* kind, float base, float depth, double limit, double seconds)
    {
        std::string bad;
        double worst = -400.0, worstInterp = -400.0;
        for (auto& c : cases)
        {
            int box = 0;
            const auto whole = modPatch (kind, base, depth, c.second, box);
            auto split = whole;
            const int group = splitBox (split, box);
            jit::setMode (jit::Mode::NativeOnly);
            const auto a = playChord (whole, seconds), b = playChord (split, seconds);
            jit::setMode (jit::Mode::InterpOnly);
            const auto i = playChord (split, seconds);
            const double d = diffDb (a, b), di = diffDb (b, i);
            worst = std::max (worst, d);
            worstInterp = std::max (worstInterp, di);
            if (std::getenv ("ILM_DEBUG") != nullptr && ! (d < limit))
                for (size_t t = 0; t < a.l.size(); ++t)
                    if (std::abs (a.l[t] - b.l[t]) > 1e-3f) { std::printf ("  %s first diff at %zu: %g vs %g\n", c.first.c_str(), t, a.l[t], b.l[t]); break; }
            if (group <= 0 || ! (d < limit) || a.rms (0, a.l.size()) < 1e-3f)
                bad += " " + c.first + " " + std::to_string (d) + " dB (rms " + std::to_string (a.rms (0, a.l.size())) + " vs " + std::to_string (b.rms (0, b.l.size())) + ");";
            if (! (di < -100.0)) bad += " " + c.first + " interp " + std::to_string (di) + " dB;";
        }
        check (bad.empty(), std::string ("split ") + what + " = the " + what + " box, " + std::to_string (cases.size()) + " settings (worst " + std::to_string (worst)
                                + " dB; interpreter = native, worst " + std::to_string (worstInterp) + " dB)" + bad);
    };
    using Cases = std::vector<std::pair<std::string, std::function<void (Patch&, int)>>>;
    compare ("Envelope", Cases {
        { "plain", [] (Patch&, int) {} },
        { "fast + curves", [] (Patch& p, int e) { p.set (e, "attack", 0.02f); p.set (e, "decay", 0.1f); p.set (e, "sustain", 0.4f); p.set (e, "release", 0.15f);
                                                  p.set (e, "curve", 0.5f); p.set (e, "a_curve", -0.3f); p.set (e, "r_curve", 0.7f); } },
        { "delay + hold", [] (Patch& p, int e) { p.set (e, "delay", 0.05f); p.set (e, "hold", 0.08f); p.set (e, "attack", 0.03f); p.set (e, "decay", 0.2f); } },
        { "velocity + key rate", [] (Patch& p, int e) { p.set (e, "velocity", 0.8f); p.set (e, "keyrate", 0.6f); p.set (e, "attack", 0.05f); } },
        { "long release", [] (Patch& p, int e) { p.set (e, "release", 0.6f); p.set (e, "sustain", 1.0f); p.set (e, "d_curve", -0.9f); } },
    }, "env", 0.0f, 1.0f, -90.0, 1.2);
    compare ("LFO", Cases {
        { "sine", [] (Patch& p, int l) { p.set (l, "rate", 3.0f); } },
        { "triangle retrig phase", [] (Patch& p, int l) { p.set (l, "shape", 1.0f); p.set (l, "rate", 5.0f); p.set (l, "phase", 0.3f); } },
        { "saw up", [] (Patch& p, int l) { p.set (l, "shape", 2.0f); p.set (l, "rate", 7.0f); } },
        { "saw down free", [] (Patch& p, int l) { p.set (l, "shape", 3.0f); p.set (l, "rate", 2.0f); p.set (l, "retrig", 0.0f); } },
        { "square smooth", [] (Patch& p, int l) { p.set (l, "shape", 4.0f); p.set (l, "rate", 4.0f); p.set (l, "smooth", 0.3f); } },
        { "steps", [] (Patch& p, int l) { p.set (l, "shape", 7.0f); p.set (l, "rate", 2.5f); p.set (l, "step3", 0.9f); } },
        { "draw", [] (Patch& p, int l) { p.set (l, "shape", 6.0f); p.set (l, "rate", 3.0f);
                                         std::string d = "draw:"; for (int i = 0; i < 64; ++i) d += (i ? "," : "") + std::to_string (std::sin (i * 0.3) * 0.8);
                                         p.find (l)->data = d; } },
        { "sync 1/16", [] (Patch& p, int l) { p.set (l, "sync", 1.0f); p.set (l, "div", 4.0f); } },
        { "key track", [] (Patch& p, int l) { p.set (l, "key", 1.0f); p.set (l, "rate", 0.05f); p.set (l, "shape", 1.0f); } },
    }, "lfo", 0.5f, 0.5f, -90.0, 1.0);
    compare ("MSEG", Cases {
        { "loop", [] (Patch& p, int m) { p.set (m, "rate", 3.0f); } },
        { "one shot", [] (Patch& p, int m) { p.set (m, "loop", 0.0f); p.set (m, "rate", 2.0f); p.set (m, "level4", 0.5f); } },
        { "uneven times", [] (Patch& p, int m) { p.set (m, "time1", 0.05f); p.set (m, "time3", 0.9f); p.set (m, "rate", 4.0f); p.set (m, "level2", -0.4f); } },
    }, "mseg", 0.5f, 0.5f, -90.0, 1.0);

    // WEST: the oversampled fold and the gate, on the oscillator.
    {
        std::string bad;
        double worst = -400.0, worstInterp = -400.0;
        const std::vector<std::pair<std::string, std::function<void (Patch&, int)>>> cases {
            { "plain", [] (Patch&, int) {} },
            { "hard fold 4 stages", [] (Patch& p, int w) { p.set (w, "fold", 0.9f); p.set (w, "stages", 4.0f); p.set (w, "symmetry", 0.3f); } },
            { "low-pass slow", [] (Patch& p, int w) { p.set (w, "mode", 1.0f); p.set (w, "decay", 4.0f); p.set (w, "resonance", 0.7f); } },
            { "hard fold, gate held open", [] (Patch& p, int w) { p.set (w, "fold", 0.9f); p.set (w, "stages", 4.0f); p.set (w, "open", 1.0f); p.set (w, "strike", 0.0f); } },
            { "vca open", [] (Patch& p, int w) { p.set (w, "mode", 2.0f); p.set (w, "open", 0.4f); p.set (w, "fold", 0.1f); p.set (w, "stages", 1.0f); } },
        };
        for (auto& c : cases)
        {
            Patch whole;
            const int n = whole.add ("notes_in"), osc = whole.add ("wavetable"), w = whole.add ("west"), out = whole.add ("out");
            whole.connect (n, "notes", osc, "notes");
            whole.connect (n, "notes", w, "notes");
            whole.connect (osc, "out", w, "in");
            whole.connect (w, "out", out, "in");
            c.second (whole, w);
            auto split = whole;
            const int group = splitBox (split, w);
            jit::setMode (jit::Mode::NativeOnly);
            const auto a = playChord (whole, 0.8), b = playChord (split, 0.8);
            jit::setMode (jit::Mode::InterpOnly);
            const auto i = playChord (split, 0.8);
            const double d = diffDb (a, b), di = diffDb (b, i);
            worst = std::max (worst, d);
            worstInterp = std::max (worstInterp, di);
            if (group <= 0 || ! (d < -100.0) || a.rms (0, a.l.size()) < 1e-3f)
                bad += " " + c.first + " " + std::to_string (d) + " dB (rms " + std::to_string (a.rms (0, a.l.size())) + " vs " + std::to_string (b.rms (0, b.l.size())) + ");";
            if (! (di < -100.0)) bad += " " + c.first + " interp " + std::to_string (di) + " dB;";
        }
        check (bad.empty(), "split WEST = the WEST box, " + std::to_string (cases.size()) + " settings (worst " + std::to_string (worst) + " dB; interpreter = native, worst "
                                + std::to_string (worstInterp) + " dB)" + bad);
    }

    // Sequencer: its parts play the same notes, a step (64 samples) later at most twice.
    {
        auto notesOf = [] (const Patch& p, double seconds)
        {
            Engine e;
            e.prepare (sr, block);
            std::vector<std::pair<int64_t, int>> ons;
            if (! build (e, p)) { std::printf ("  (the sequencer patch didn't build)\n"); return ons; }
            std::vector<float> L (block), R (block);
            float* chans[2] = { L.data(), R.data() };
            MidiEvent midi[64];
            for (int64_t pos = 0; pos < (int64_t) (seconds * sr); pos += block)
            {
                int count = 0;
                e.process (chans, block, nullptr, 0, 2, midi, &count, 64);
                for (int k = 0; k < count; ++k)
                    if (midi[k].type == MidiEvent::NoteOn && midi[k].value > 0.0f) ons.push_back ({ pos + midi[k].sample, midi[k].note });
                e.collectGarbage();
            }
            return ons;
        };
        Patch whole;
        const int q = whole.add ("seq"), mo = whole.add ("midi_out");
        whole.connect (q, "notes", mo, "notes");
        whole.set (q, "swing", 0.2f);
        whole.set (q, "steps", 7.0f);
        whole.set (q, "gate", 1.0f);
        auto split = whole;
        const int group = splitBox (split, q);
        jit::setMode (jit::Mode::NativeOnly);
        const auto a = notesOf (whole, 2.0), b = notesOf (split, 2.0);
        bool same = ! a.empty() && a.size() == b.size();
        int64_t late = 0;
        for (size_t i = 0; same && i < a.size(); ++i)
        {
            same = a[i].second == b[i].second && b[i].first >= a[i].first - 1;
            late = std::max (late, b[i].first - a[i].first);
        }
        check (group > 0 && same && late <= 2 * block + maxChunk,
               "split Sequencer plays the box's notes (" + std::to_string (a.size()) + " vs " + std::to_string (b.size()) + " notes, at most " + std::to_string (late) + " samples late)");
    }

    // An LFO on a random or simulated shape doesn't split.
    {
        Patch p;
        const int l = p.add ("lfo");
        p.set (l, "shape", 11.0f);
        check (! canSplit ("lfo", p.find (l)) && splitBox (p, l) == 0 && canSplit ("lfo"), "an LFO splits only on a periodic, Draw or Curve shape");
    }
    // A split Envelope keeps its voice through the release (and lets it go after).
    {
        int box = 0;
        auto p = modPatch ("env", 0.0f, 1.0f, [] (Patch& q, int e) { q.set (e, "release", 0.3f); }, box);
        splitBox (p, box);
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        std::vector<float> L (block), R (block);
        float* chans[2] = { L.data(), R.data() };
        MidiEvent m = on (60);
        e.process (chans, block, &m, 1);
        for (int i = 0; i < 40; ++i) e.process (chans, block, nullptr, 0);
        m = off (60);
        e.process (chans, block, &m, 1);
        for (int i = 0; i < 20; ++i) e.process (chans, block, nullptr, 0);
        const int during = e.stats().activeVoices;
        for (int i = 0; i < 400; ++i) e.process (chans, block, nullptr, 0);
        check (during == 1 && e.stats().activeVoices == 0, "a split Envelope holds its voice through the release, then frees it (" + std::to_string (during) + ", " + std::to_string (e.stats().activeVoices) + ")");
    }
}

void testSplitBlocks()
{
    check (jit::available(), "the compiler is in this build (libfaust)");
    if (! jit::available()) return;

    // The FM box split open plays what the FM box plays.
    for (int algo : { 0, 4, 12, 15 })
    {
        const auto whole = fmPatch (algo);
        auto split = whole;
        const int fmId = whole.modules[1].id;
        const int group = splitBox (split, fmId);
        jit::setMode (jit::Mode::NativeOnly);
        const auto a = playChord (whole), b = playChord (split);
        jit::setMode (jit::Mode::InterpOnly);
        const auto c = playChord (split);
        const auto dNative = diffDb (a, b), dInterp = diffDb (b, c);
        check (group > 0 && a.rms (0, a.l.size()) > 0.01f && dNative < -90.0,
               "split FM (algorithm " + std::to_string (algo) + ") = the FM box (" + std::to_string (dNative) + " dB)");
        check (dInterp < -120.0, "split FM: interpreter = native code (" + std::to_string (dInterp) + " dB)");
    }

    // The Wavetable box split open plays what the box plays (one voice).
    {
        struct Case { const char* name; std::function<void (Patch&, int)> set; double limit; };
        const std::vector<Case> cases {
            { "plain", [] (Patch& p, int w) { p.set (w, "pos", 0.37f); }, -90.0 },
            { "table 3 low note", [] (Patch& p, int w) { p.set (w, "table", 3.0f); p.set (w, "pos", 0.8f); p.set (w, "oct", -2.0f); }, -90.0 },
            { "sync + bend", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::Sync); p.set (w, "warp_amt", 0.45f);
                                                    p.set (w, "warp2", 2.0f); p.set (w, "warp2_amt", 0.3f); }, -90.0 },
            { "sync", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::Sync); p.set (w, "warp_amt", 0.45f); }, -90.0 },
            { "bend", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::BendPlus); p.set (w, "warp_amt", 0.3f); }, -90.0 },
            { "bend2", [] (Patch& p, int w) { p.set (w, "warp2", 2.0f); p.set (w, "warp2_amt", 0.3f); }, -90.0 },
            { "pwm", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::Pwm); p.set (w, "warp_amt", 0.6f); }, -90.0 },
            { "mirror + quantize", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::Mirror); p.set (w, "warp_amt", 0.5f);
                                                          p.set (w, "warp2", 7.0f); p.set (w, "warp2_amt", 0.5f); }, -90.0 },
            { "PD saw", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::PdSaw); p.set (w, "warp_amt", 0.7f); }, -90.0 },
            { "PD square", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::PdSquare); p.set (w, "warp_amt", 0.4f); }, -90.0 },
            { "PD pulse", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::PdPulse); p.set (w, "warp_amt", 0.5f); }, -90.0 },
            { "PD res II", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::PdRes2); p.set (w, "warp_amt", 0.6f); }, -90.0 },
            { "formant", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::Formant); p.set (w, "warp_amt", 0.3f); }, -90.0 },
            { "asym + squeeze", [] (Patch& p, int w) { p.set (w, "warp", (float) Warp::Asym); p.set (w, "warp_amt", 0.3f);
                                                       p.set (w, "warp2", 15.0f); p.set (w, "warp2_amt", 0.25f); }, -90.0 },
            { "spectral", [] (Patch& p, int w) { p.set (w, "spectral", 1.0f); p.set (w, "spectral_amt", 0.6f); p.set (w, "pos", 0.5f); }, -90.0 },
            { "ratio + pan", [] (Patch& p, int w) { p.set (w, "tune", 1.0f); p.set (w, "ratio", 1.5f); p.set (w, "pan", -0.4f); p.set (w, "fine", 13.0f); }, -90.0 },
        };
        Tables::setSpectralSynchronous (true); // (the worker's tables and spectral copies at once)
        std::string bad;
        double worst = -400.0, worstInterp = -400.0;
        for (auto& c : cases)
        {
            Patch whole;
            const int n = whole.add ("notes_in"), w = whole.add ("wavetable"), out = whole.add ("out");
            whole.connect (n, "notes", w, "notes");
            whole.connect (w, "out", out, "in");
            c.set (whole, w);
            auto split = whole;
            const int group = splitBox (split, w);
            jit::setMode (jit::Mode::NativeOnly);
            const auto a = playChord (whole, 0.5), b = playChord (split, 0.5);
            jit::setMode (jit::Mode::InterpOnly);
            const auto i = playChord (split, 0.5);
            const double d = diffDb (a, b), di = diffDb (b, i);
            worst = std::max (worst, d);
            worstInterp = std::max (worstInterp, di);
            if (group <= 0 || ! (d < c.limit) || a.rms (0, a.l.size()) < 1e-3f)
                bad += std::string (" ") + c.name + " " + std::to_string (d) + " dB (rms " + std::to_string (a.rms (0, a.l.size())) + " vs " + std::to_string (b.rms (0, b.l.size())) + ");";
            if (! (di < -120.0)) bad += std::string (" ") + c.name + " interp " + std::to_string (di) + " dB;";
        }
        Tables::setSpectralSynchronous (false);
        check (bad.empty(), "split Wavetable = the Wavetable box, " + std::to_string (cases.size()) + " settings (worst " + std::to_string (worst) + " dB; interpreter = native, worst "
                                + std::to_string (worstInterp) + " dB)" + bad);
    }

    // Each toolbox part compiled = its own box (fed by a wavetable and a slow LFO).
    {
        std::string bad;
        double worstPart = -400.0;
        for (const char* id : { "vca", "mix", "math", "xfade", "slew", "z1", "onepole", "svf", "compare", "logic", "dc_block", "delay_line" })
        {
            Patch p;
            const int n = p.add ("notes_in"), osc = p.add ("wavetable"), lfo = p.add ("lfo"), part = p.add (id), out = p.add ("out");
            p.connect (n, "notes", osc, "notes");
            const auto* k = findKind (id);
            for (auto& q : k->inputs)
            {
                if (q.type == PortType::Audio) p.connect (osc, "out", part, q.id, 0.7f);
                else if (q.type == PortType::Mod) p.connect (lfo, "out", part, q.id, 0.9f);
            }
            for (auto& d : k->params) // (the Slew box reads its knobs once a step, its part every sample)
                if (d.kind == ParamKind::Continuous && std::string (id) != "slew") { p.connect (lfo, "out", part, "param:" + d.id, 0.2f); break; }
            p.set (lfo, "rate", 3.0f);
            if (std::string (id) == "slew") p.set (part, "rise", 0.01f);
            for (size_t o = 0; o < k->outputs.size(); ++o)
            {
                if (k->outputs[o].type == PortType::Audio) p.connect (part, k->outputs[o].id, out, "in", 0.5f);
                else
                {
                    const int vca = p.add ("vca");
                    p.connect (osc, "out", vca, "in");
                    p.connect (part, k->outputs[o].id, vca, "param:gain", 0.5f);
                    p.connect (vca, "out", out, "in", 0.5f);
                }
            }
            jit::setMode (jit::Mode::NativeOnly);
            const auto native = playChord (p, 0.5);
            BoxGroup g; g.name = id; g.split = true; g.members = { part }; g.id = p.nextId++;
            p.groups.push_back (g);
            const auto compiled = playChord (p, 0.5);
            const double d = diffDb (native, compiled);
            if (! (d < -66.0) || native.rms (0, native.l.size()) < 1e-3f) bad += std::string (" ") + id + " " + std::to_string (d) + " dB;";
            worstPart = std::max (worstPart, d);
        }
        // (The boxes keep float state, the compiled parts double: long
        // feedback paths drift apart in the last bits.)
        check (bad.empty(), "each toolbox part compiled = its own box (worst " + std::to_string (worstPart) + " dB)" + bad);
    }

    // Random blocks: the interpreter and native code agree (the plan's -120 dB).
    int agreed = 0, built = 0, sounding = 0, chaotic = 0;
    std::string worst;
    for (uint32_t seed = 1; seed <= 24; ++seed)
    {
        const auto p = randomBlock (seed * 7919u);
        jit::setMode (jit::Mode::InterpOnly);
        const auto a = playChord (p, 0.5);
        jit::setMode (jit::Mode::NativeOnly);
        const auto b = playChord (p, 0.5);
        if (a.l.empty() || b.l.empty()) { worst += " seed " + std::to_string (seed) + " didn't build;"; continue; }
        ++built;
        if (a.rms (0, a.l.size()) > 1e-4f) ++sounding;
        const double d = diffDb (a, b);
        Render a0 = a, b0 = b; // the first 1024 samples: before chaos can grow a last-bit difference
        a0.l.resize (1024); a0.r.resize (1024); b0.l.resize (1024); b0.r.resize (1024);
        const double early = diffDb (a0, b0);
        if (const char* dbg = std::getenv ("ILM_SEED"); dbg != nullptr && (uint32_t) std::atoi (dbg) == seed)
        {
            for (size_t i : { 24, 40, 64, 100, 128, 200, 256, 400, 512, 800, 1024 })
                std::printf ("  %zu: %.3g vs %.3g (diff %.3g)\n", i, a.l[i], b.l[i], a.l[i] - b.l[i]);
            for (size_t i = 0; i < a.l.size(); ++i)
                if (a.l[i] != b.l[i])
                {
                    std::printf ("first diff at %zu: %.9g vs %.9g (prev %.9g %.9g)\n", i, a.l[i], b.l[i], i ? a.l[i-1] : 0.f, i ? b.l[i-1] : 0.f);
                    break;
                }
            Engine e; e.prepare (sr, block); build (e, p);
            std::printf ("%s\n", e.blockCode (p.groups.back().members.front()).c_str());
        }
        if (d < -120.0 || (a.peak() < 1e-6f && b.peak() < 1e-6f)) ++agreed;
        else if (early < -110.0) ++chaotic; // agree, then a feedback loop amplifies the last bit
        else worst += " seed " + std::to_string (seed) + ": " + std::to_string (d) + " dB, early " + std::to_string (early) + " (peaks " + std::to_string (a.peak()) + ", " + std::to_string (b.peak()) + ");";
        if (! a.finite() || ! b.finite()) worst += " seed " + std::to_string (seed) + " not finite;";
    }
    // On ARM64, LLVM uses hardware FMA while the interpreter does not; a 1-ULP
    // double difference stays bit-exact for thousands of samples (early < -110 dB)
    // before a chaotic coupled-FM feedback loop amplifies it.
    check (built == 24 && agreed + chaotic == 24 && agreed >= 22 && worst.empty() && sounding >= 10,
           "24 random blocks: interpreter = native (" + std::to_string (agreed) + " under -120 dB, " + std::to_string (chaotic)
           + " agree then diverge chaotically, " + std::to_string (sounding) + " sound)" + worst);

    // Auto: plays at once on the interpreter, then swaps to native code without a click.
    {
        jit::setMode (jit::Mode::Auto);
        jit::setWorkerDelay (300);
        auto p = fmPatch (2);
        const int group = splitBox (p, p.modules[1].id);
        p.find (p.groups.back().members.back())->params["gain"] = 0.4123f; // a program no test built yet
        Engine e;
        e.prepare (sr, block);
        check (build (e, p), "auto: split block builds");
        const auto first = e.blockStatus (group);
        bool swapped = false;
        int swapBlock = -1;
        auto r = play (e, 2.0, [&] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) ev.push_back (on (60));
            if (! swapped && pos > block * 4) { jit::waitIdle (20000); swapped = true; swapBlock = (int) (pos / block); }
        });
        const auto after = e.blockStatus (group);
        jit::setWorkerDelay (0);
        const auto steady = r.maxStep (24000, 72000);
        const auto around = r.maxStep ((size_t) swapBlock * block, (size_t) swapBlock * block + 4096);
        check (first == "INTERP" && after == "NATIVE", "auto: interpreter first (" + first + "), native after (" + after + ")");
        check (r.finite() && around <= steady * 1.5f + 1e-4f, "auto: the swap to native code doesn't click (" + std::to_string (around) + " vs " + std::to_string (steady) + ")");
        // A knob turn doesn't rebuild the program.
        const auto code = e.blockCode (p.groups.back().members.front());
        e.setParam (p.groups.back().members.front(), "level", 0.05f);
        p.set (p.groups.back().members.front(), "level", 0.05f);
        build (e, p);
        check (! code.empty() && e.blockCode (p.groups.back().members.front()) == code && e.blockStatus (group) == "NATIVE",
               "a knob turn keeps the compiled program");
    }

    // The disk cache: a native build comes back from disk in a new process.
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilm-jit-test");
        dir.deleteRecursively();
        dir.createDirectory();
        jit::setCacheDirectory (dir.getFullPathName().toStdString());
        jit::setMode (jit::Mode::NativeOnly);
        auto p = fmPatch (3);
        splitBox (p, p.modules[1].id);
        p.find (p.groups.back().members.back())->params["gain"] = 0.3721f;
        playChord (p, 0.1); // builds and saves (the program dies with the engine)
        const int before = jit::diskHits();
        jit::setMode (jit::Mode::InterpOnly); // would stay on the interpreter without the cache
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        check (dir.getNumberOfChildFiles (juce::File::findFiles) >= 1 && jit::diskHits() == before + 1 && e.blockStatus (p.groups.back().id) == "NATIVE",
               "native code comes back from the disk cache");
        jit::setCacheDirectory ("");
        dir.deleteRecursively();
    }

    // A loop inside a block is one sample late: a 1-sample delay fed back
    // into itself through a VCA rings at half the sample rate's period.
    {
        jit::setMode (jit::Mode::NativeOnly);
        Patch p;
        const int n = p.add ("notes_in"), op = p.add ("fm_op"), z = p.add ("z1"), vca = p.add ("vca"), out = p.add ("out");
        p.connect (n, "notes", op, "notes");
        p.connect (op, "out", vca, "in");
        p.connect (vca, "out", z, "in");
        p.connect (z, "out", vca, "in", -0.5f);
        p.connect (vca, "out", out, "in");
        BoxGroup g; g.name = "loop"; g.split = true; g.members = { op, z, vca }; g.id = p.nextId++;
        p.groups.push_back (g);
        Engine e;
        e.prepare (sr, block);
        check (build (e, p) && e.blockCode (op).find ("~") != std::string::npos, "a loop inside a block compiles (one sample late)");
    }

    // Only parts go in a block.
    {
        Patch p;
        const int a = p.add ("fm_op"), f = p.add ("filter");
        BoxGroup g; g.name = "bad"; g.split = true; g.members = { a, f }; g.id = p.nextId++;
        p.groups.push_back (g);
        Engine e;
        e.prepare (sr, block);
        std::string err;
        check (! e.setPatch (p, &err) && err.find ("can't go in a split block") != std::string::npos, "a box that isn't a part is refused in a block (" + err + ")");
    }
    // A lone Operator runs as a block of one.
    {
        jit::setMode (jit::Mode::NativeOnly);
        Patch p;
        const int n = p.add ("notes_in"), op = p.add ("fm_op"), out = p.add ("out");
        p.connect (n, "notes", op, "notes");
        p.connect (op, "out", out, "in");
        const auto r = playChord (p, 0.5);
        check (r.rms (0, r.l.size()) > 0.05f && r.finite(), "a lone Operator plays");
        if (std::getenv ("ILM_DUMP_CODE") != nullptr) { Engine e; e.prepare (sr, block); build (e, p); std::printf ("%s\n", e.blockCode (op).c_str()); }
    }

    // The CODE box: Faust in the box's data, compiled like a split block.
    {
        jit::setMode (jit::Mode::NativeOnly);
        auto codePatch = [] (const std::string& code, bool fed)
        {
            Patch p;
            const int n = p.add ("notes_in"), c = p.add ("code"), out = p.add ("out");
            p.connect (n, "notes", c, "notes");
            p.connect (c, "out", out, "in");
            p.find (c)->data = code;
            if (fed)
            {
                const int osc = p.add ("wavetable");
                p.connect (n, "notes", osc, "notes");
                p.connect (osc, "out", c, "in");
            }
            return p;
        };
        const auto def = playChord (codePatch ("", false), 0.5);
        check (def.rms (0, def.l.size()) > 0.02f && def.finite(), "the CODE box's starting program plays (rms " + std::to_string (def.rms (0, def.l.size())) + ")");

        // Half the input = a VCA at 0.5.
        auto half = codePatch ("process = _ * k1, _ * k1;", true);
        half.set (half.modules[1].id, "k1", 0.5f);
        auto vca = half;
        vca.find (vca.modules[1].id)->kind = "vca";
        vca.find (vca.modules[1].id)->params = { { "gain", 0.5f } };
        vca.find (vca.modules[1].id)->data.clear();
        vca.cables.erase (std::remove_if (vca.cables.begin(), vca.cables.end(), [&] (const Cable& c) { return c.toId == vca.modules[1].id && c.toPort == "notes"; }), vca.cables.end());
        const auto a = playChord (half, 0.5), b = playChord (vca, 0.5);
        check (a.rms (0, a.l.size()) > 0.02f && diffDb (a, b) < -100.0, "CODE '_ * k1' = a VCA (" + std::to_string (diffDb (a, b)) + " dB)");

        // A mistake: the patch still builds, the box is silent and says why.
        {
            auto p = codePatch ("process = sin(;", false);
            Engine e;
            e.prepare (sr, block);
            const bool ok = build (e, p);
            const auto status = e.boxStatus (p.modules[1].id);
            const auto r = play (e, 0.2, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (60)); });
            check (ok && status.rfind ("ERROR: ", 0) == 0 && r.peak() == 0.0f, "CODE with a mistake: silent, and the box says why (" + status + ")");
        }
        {
            auto p = codePatch ("process = _, _, _, _, _ :> _;", false);
            Engine e;
            e.prepare (sr, block);
            build (e, p);
            const auto status = e.boxStatus (p.modules[1].id);
            check (status.find ("most 4") != std::string::npos, "CODE with five inputs is refused (" + status + ")");
        }
        // Faust's libraries, when there are some.
        if (const char* lib = std::getenv ("ILM_FAUST_LIB"))
        {
            jit::setLibraryDirectory (lib);
            const auto r = playChord (codePatch ("import(\"stdfaust.lib\");\nprocess = os.osc(freq) * en.asr(0.01, 1.0, 0.2, gate) * 0.3 * k1;", false), 0.5);
            check (r.rms (0, r.l.size()) > 0.02f, "CODE imports stdfaust.lib (os.osc, en.asr)");
            jit::setLibraryDirectory ("");
        }
    }

    // Wavetable parts left ungrouped run as one block (the cables join them);
    // phase and table cables don't leave a block or go into other inputs.
    {
        jit::setMode (jit::Mode::NativeOnly);
        Tables::setSpectralSynchronous (true);
        auto chain = [] (bool grouped)
        {
            Patch p;
            const int n = p.add ("notes_in"), t = p.add ("wt_table"), ph = p.add ("wt_phase"), w = p.add ("wt_warp"), rd = p.add ("wt_read"), out = p.add ("out");
            p.set (t, "table", 2.0f);
            p.set (w, "mode", 1.0f);
            p.set (w, "amount", 0.3f);
            p.set (rd, "pos", 0.4f);
            p.connect (n, "notes", ph, "notes");
            p.connect (t, "table", rd, "table");
            p.connect (ph, "phase", w, "phase");
            p.connect (w, "phase", rd, "phase");
            p.connect (rd, "out", out, "in");
            if (grouped)
            {
                BoxGroup g; g.name = "wt"; g.split = true; g.members = { t, ph, w, rd }; g.id = p.nextId++;
                p.groups.push_back (g);
            }
            return p;
        };
        const auto loose = playChord (chain (false), 0.5), grouped = playChord (chain (true), 0.5);
        check (loose.rms (0, loose.l.size()) > 0.05f && diffDb (loose, grouped) < -120.0,
               "ungrouped wavetable parts play as one block (" + std::to_string (diffDb (loose, grouped)) + " dB from the grouped ones)");

        // Off the test's synchronous mode: the worker builds the table's copy, then it plays.
        {
            Tables::setSpectralSynchronous (false);
            auto p = chain (false);
            p.set (p.modules[1].id, "table", 5.0f); // a table no test read yet
            Engine e;
            e.prepare (sr, block);
            build (e, p);
            const auto first = play (e, 0.3, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (60)); });
            std::this_thread::sleep_for (std::chrono::milliseconds (800));
            const auto later = play (e, 0.3, [] (int64_t, std::vector<MidiEvent>&) {});
            check (later.rms (0, later.l.size()) > 0.05f, "the worker's table copy arrives and plays (rms " + std::to_string (later.rms (0, later.l.size()))
                                                              + ", first 0.3 s " + std::to_string (first.rms (0, first.l.size())) + ")");
            Tables::setSpectralSynchronous (true);
        }
        // A Table Read with nothing in plays the first table at the note.
        Patch lone;
        const int n = lone.add ("notes_in"), rd = lone.add ("wt_read"), out = lone.add ("out");
        lone.connect (n, "notes", rd, "notes");
        lone.connect (rd, "out", out, "in");
        const auto r = playChord (lone, 0.5);
        check (r.rms (0, r.l.size()) > 0.05f && r.finite(), "a lone Table Read plays the first table");

        auto refused = [] (Patch p, const char* what)
        {
            Engine e;
            e.prepare (sr, block);
            std::string err;
            const bool ok = e.setPatch (p, &err);
            check (! ok && err.find ("only join parts") != std::string::npos, std::string (what) + " (" + err + ")");
        };
        {
            auto p = chain (true);
            const int outside = p.add ("wt_read");
            p.connect (p.groups.back().members[1], "phase", outside, "phase"); // the Phase part's
            p.groups.back().members.erase (p.groups.back().members.begin()); // the table leaves the group
            refused (p, "a phase cable leaving a block is refused");
        }
        {
            Patch p;
            const int t = p.add ("wt_table"), v = p.add ("vca");
            p.cables.push_back ({ t, "table", v, "in", 1.0f });
            refused (p, "a table cable into an audio input is refused");
        }
        Tables::setSpectralSynchronous (false);
    }
    jit::setMode (jit::Mode::Auto);
}

void testFm()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int n = p.add ("notes_in"), fm = p.add ("fm"), out = p.add ("out");
    p.connect (n, "notes", fm, "notes");
    p.connect (fm, "out", out, "in");
    p.set (fm, "level2", 0.0f);
    check (build (e, p), "FM box builds");
    auto sine = play (e, 0.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
    const auto hz = sine.crossingsHz (4800, 24000);
    check (std::abs (hz - 220.0) < 4.0, "FM: carrier alone at the note's pitch (" + std::to_string (hz) + " Hz)");
    p.set (fm, "level2", 0.8f);
    build (e, p);
    auto bright = play (e, 0.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
    check (bright.finite() && bright.maxStep (4800, 24000) > sine.maxStep (4800, 24000) * 1.5f,
           "FM: the modulator brightens it");
    p.set (fm, "algorithm", 15.0f); // DX7 32: six carriers
    p.set (fm, "feedback", 1.0f);
    build (e, p);
    auto six = play (e, 0.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
    check (six.finite() && six.peak() < 4.0f && six.rms (4800, 24000) > 0.05f, "FM: six operators with feedback stay bounded");
}

// MSEG on a VCA's gain: the level follows the shape (rises then falls).
void testMseg()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), v = p.add ("vca"), m = p.add ("mseg"), out = p.add ("out");
    p.connect (n, "notes", o, "notes");
    p.connect (n, "notes", m, "notes");
    p.connect (o, "out", v, "in");
    p.connect (v, "out", out, "in");
    p.set (o, "table", 1.0f);
    p.set (v, "gain", 0.0f);
    p.set (m, "level4", 0.0f);
    p.set (m, "loop", 0.0f);
    p.connect (m, "out", v, "param:gain", 1.0f);
    check (build (e, p), "MSEG patch builds");
    auto r = play (e, 1.2, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
    // Rate 1 Hz, four equal segments 0 -> 1 -> 0 -> -1(set 0) : loudest near 0.25 s, quiet at 0.5 s.
    const float peakZone = r.rms (10000, 14000), low = r.rms (23000, 25000), start = r.rms (0, 1500);
    check (r.finite() && peakZone > low * 3.0f && peakZone > start * 3.0f,
           "MSEG shapes the level (" + std::to_string (start) + " / " + std::to_string (peakZone) + " / " + std::to_string (low) + ")");
}

// Slice 4: a sequencer is a voice group of its own, on the clock. At 120 BPM
// in 1/16 a step is 125 ms: 8 steps a second, each starting at its step.
void testSequencer()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int sq = p.add ("seq"), o = p.add ("wavetable"), env = p.add ("env"), v = p.add ("vca"), mo = p.add ("midi_out"), out = p.add ("out");
    p.connect (sq, "notes", o, "notes");
    p.connect (sq, "notes", env, "notes");
    p.connect (o, "out", v, "in");
    p.set (v, "gain", 0.0f);
    p.connect (env, "out", v, "param:gain", 1.0f);
    p.connect (v, "out", out, "in");
    p.connect (sq, "notes", mo, "notes");
    p.set (env, "release", 0.01f);
    p.set (o, "table", 1.0f);
    check (build (e, p), "sequencer patch builds");

    std::vector<MidiEvent> sent;
    Render r;
    std::vector<float> L (block), R (block);
    float* chans[2] = { L.data(), R.data() };
    MidiEvent midi[64];
    for (int64_t pos = 0; pos < (int64_t) sr * 2; pos += block)
    {
        e.setTransport (120.0, (double) pos / sr * 2.0, true);
        int count = 0;
        e.process (chans, block, nullptr, 0, 2, midi, &count, 64);
        for (int k = 0; k < count; ++k) { auto m = midi[k]; m.sample += (int) pos; sent.push_back (m); }
        r.l.insert (r.l.end(), L.begin(), L.end());
        r.r.insert (r.r.end(), R.begin(), R.end());
    }
    int ons = 0, offs = 0;
    bool onGrid = true;
    for (auto& m : sent)
    {
        if (m.sample >= (int) sr * 2) continue; // the last block runs past 2 s
        if (m.type == MidiEvent::NoteOn)
        {
            ++ons;
            const double stepPos = m.sample / (sr * 0.125);
            const bool ok = std::abs (stepPos - std::round (stepPos)) * sr * 0.125 < maxChunk + 1.0;
            if (! ok) std::printf ("  off grid: note on at sample %d\n", m.sample);
            onGrid = onGrid && ok;
        }
        if (m.type == MidiEvent::NoteOff) ++offs;
    }
    check (ons == 16 && std::abs (ons - offs) <= 1, "sequencer: 16 steps in 2 s at 120 BPM 1/16 (" + std::to_string (ons) + " on, " + std::to_string (offs) + " off)");
    check (onGrid, "sequencer: notes start on their steps (within one 64-sample step)");
    check (! sent.empty() && sent.front().note == 48 && sent.front().channel == 1, "MIDI OUT: the first step is the root (C3) on channel 1");
    check (r.finite() && r.rms (0, r.l.size()) > 0.01f, "sequencer plays the oscillator");

    // Stopped: the sequencer runs on at the host's tempo.
    e.setTransport (90.0, 0.0, false);
    int stoppedOns = 0;
    for (int b = 0; b < (int) (sr / block); ++b)
    {
        int count = 0;
        e.process (chans, block, nullptr, 0, 2, midi, &count, 64);
        for (int k = 0; k < count; ++k) stoppedOns += midi[k].type == MidiEvent::NoteOn ? 1 : 0;
    }
    check (stoppedOns >= 5 && stoppedOns <= 7, "sequencer runs on when the host is stopped (" + std::to_string (stoppedOns) + " steps in 1 s at 90 BPM)");
}

// Out boxes: OUT 2-8 into their pair; a pair the host doesn't give plays in the main out.
void testBuses()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
    p.connect (n, "notes", o, "notes");
    p.connect (o, "out", out, "in");
    p.set (o, "table", 1.0f);
    p.set (out, "bus", 2.0f); // Out 3
    build (e, p);
    std::vector<std::vector<float>> ch (6, std::vector<float> (block));
    float* chans[6];
    for (int c = 0; c < 6; ++c) chans[c] = ch[(size_t) c].data();
    auto energy = [&] (int c) { double s = 0; for (float x : ch[(size_t) c]) s += x * x; return s; };
    MidiEvent noteOn = on (57);
    double main6 = 0, bus6 = 0, main2 = 0;
    for (int b = 0; b < 20; ++b)
    {
        e.process (chans, block, b == 0 ? &noteOn : nullptr, b == 0 ? 1 : 0, 6);
        main6 += energy (0) + energy (1);
        bus6 += energy (4) + energy (5);
    }
    for (int b = 0; b < 10; ++b)
    {
        e.process (chans, block, nullptr, 0, 2);
        main2 += energy (0) + energy (1);
    }
    check (bus6 > 1.0 && main6 < 1.0e-9, "an Out box set to Out 3 plays only in channels 5-6");
    check (main2 > 1.0, "with only the main out, Out 3 plays in the main out");
}

// The Macros box: the plugin's macros as modulation (glides to them).
void testMacros()
{
    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), v = p.add ("vca"), m = p.add ("macros"), out = p.add ("out");
    p.connect (n, "notes", o, "notes");
    p.connect (o, "out", v, "in");
    p.connect (v, "out", out, "in");
    p.set (o, "table", 1.0f);
    p.set (v, "gain", 0.0f);
    p.connect (m, "m3", v, "param:gain", 1.0f);
    build (e, p);
    auto quiet = play (e, 0.3, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
    e.setMacro (2, 1.0f);
    auto loud = play (e, 0.3);
    check (quiet.rms (4800, 14000) < 0.002f && loud.rms (4800, 14000) > 0.05f, "macro 3 on a VCA's gain opens it");
}

// Runs one box on its own, outside the engine, for `n` samples (n <= maxChunk
// per call, repeated). `mod` / `audio` give the inputs per sample (empty =
// not cabled). Returns output port `outPort`'s left channel (or mod values).
struct BoxRun
{
    const KindDef* kind;
    std::unique_ptr<Module> m;
    std::vector<float> params;
    NoteInfo note;
    explicit BoxRun (const char* id) : kind (findKind (id)), m (kind->create())
    {
        for (auto& pd : kind->params) params.push_back (pd.def);
        m->prepare (sr);
        m->reset();
        note.note = 60; note.gate = true; note.velocity = 0.8f;
    }
    void set (const char* id, float v) { params[(size_t) kind->paramIndex (id)] = v; }
    // mod[port](i), audio[port](i) -> value; returns outputs [port] over all samples.
    std::vector<std::vector<float>> run (int total, const std::vector<std::function<float (int)>>& in, bool audioOut)
    {
        const int nOut = (int) kind->outputs.size(), nIn = (int) kind->inputs.size();
        std::vector<std::vector<float>> result ((size_t) nOut);
        std::vector<std::vector<float>> inBuf ((size_t) nIn, std::vector<float> (maxChunk)), outBuf ((size_t) nOut * 2, std::vector<float> (maxChunk));
        std::vector<float> zero (maxChunk, 0.0f);
        for (int start = 0; start < total; start += maxChunk)
        {
            const int n = std::min (maxChunk, total - start);
            const float* modIn[maxPorts] {}; const float* audioCh[maxPorts][2] {}; const float* const* audioPtrs[maxPorts] {};
            bool connected[maxPorts] {};
            for (int p = 0; p < nIn; ++p)
            {
                connected[p] = p < (int) in.size() && in[(size_t) p] != nullptr;
                for (int i = 0; i < n; ++i) inBuf[(size_t) p][(size_t) i] = connected[p] ? in[(size_t) p] (start + i) : 0.0f;
                modIn[p] = inBuf[(size_t) p].data();
                audioCh[p][0] = audioCh[p][1] = inBuf[(size_t) p].data();
                audioPtrs[p] = audioCh[p];
            }
            float* modOut[maxPorts] {}; float* audioOutCh[maxPorts][2] {}; float* const* audioOutPtrs[maxPorts] {};
            for (int p = 0; p < nOut; ++p)
            {
                modOut[p] = outBuf[(size_t) p * 2].data();
                audioOutCh[p][0] = outBuf[(size_t) p * 2].data();
                audioOutCh[p][1] = outBuf[(size_t) p * 2 + 1].data();
                audioOutPtrs[p] = audioOutCh[p];
            }
            const float* curves[maxParams] {};
            ProcessArgs a;
            a.n = n; a.sampleRate = sr; a.voice = 0;
            note.started = start == 0;
            a.voiceNote = &note;
            a.audioIn = audioPtrs; a.modIn = modIn; a.connected = connected;
            a.audioOut = audioOutPtrs; a.modOut = modOut;
            a.paramStart = params.data(); a.paramCurve = curves;
            m->process (a);
            for (int p = 0; p < nOut; ++p)
                result[(size_t) p].insert (result[(size_t) p].end(), outBuf[(size_t) p * 2].begin(), outBuf[(size_t) p * 2].begin() + n);
        }
        (void) audioOut;
        return result;
    }
};

double rmsOf (const std::vector<float>& v, size_t from)
{
    double s = 0;
    for (size_t i = from; i < v.size(); ++i) s += v[i] * v[i];
    return std::sqrt (s / (double) std::max<size_t> (1, v.size() - from));
}

// The toolbox's small parts, each on its own.
void testToolbox()
{
    auto c = [] (float v) { return std::function<float (int)> ([v] (int) { return v; }); };
    {
        BoxRun b ("math");
        b.set ("op", 2.0f); b.set ("b", 0.5f); b.set ("offset", 0.1f);
        auto out = b.run (64, { c (0.6f) }, false);
        check (std::abs (out[0].back() - 0.4f) < 1e-5f, "math: A x B (knob B) + offset");
    }
    {
        BoxRun b ("xfade");
        b.set ("law", 0.0f); b.set ("mix", 0.25f);
        auto out = b.run (64, { c (1.0f), c (0.0f) }, true);
        check (std::abs (out[0].back() - 0.75f) < 1e-5f, "crossfade: linear 25% toward B");
    }
    {
        BoxRun b ("quantize");
        b.set ("scale", 1.0f); // major from C
        auto out = b.run (64, { c (6.2f / 60.0f) }, false); // F# -> F or G: nearest is G (7)? 6.2 is closer to 7 than 5
        check (std::abs (out[0].back() * 60.0f - 7.0f) < 1e-3f, "quantizer: 6.2 st snaps to G in C major");
    }
    {
        BoxRun b ("sh");
        auto trig = std::function<float (int)> ([] (int i) { return (i % 100) < 50 ? 1.0f : 0.0f; });
        auto ramp = std::function<float (int)> ([] (int i) { return (float) i; });
        auto out = b.run (300, { ramp, trig }, false);
        check (out[0][150] == 100.0f && out[0][99] == 0.0f, "sample & hold: takes the input on the trigger's rise");
    }
    {
        BoxRun b ("slew");
        b.set ("rise", 0.01f);
        auto out = b.run ((int) (sr * 0.01), { c (1.0f) }, false);
        check (std::abs (out[0].back() - 0.632f) < 0.02f, "slew: one time constant reaches 63%");
    }
    {
        BoxRun b ("logic");
        b.set ("op", 2.0f); // XOR
        auto out = b.run (64, { c (1.0f), c (0.0f) }, false);
        check (out[0].back() == 1.0f, "logic: 1 XOR 0 = 1");
        BoxRun cmp ("compare");
        auto o2 = cmp.run (64, { c (0.3f), c (0.6f) }, false);
        check (o2[0].back() == 0.0f, "comparator: 0.3 > 0.6 is 0");
    }
    {
        BoxRun b ("delay_line");
        b.set ("time", 1.0f); b.set ("mix", 1.0f); // 48 samples
        auto impulse = std::function<float (int)> ([] (int i) { return i == 0 ? 1.0f : 0.0f; });
        auto out = b.run (128, { impulse }, true);
        int at = -1;
        for (int i = 0; i < 128; ++i) if (std::abs (out[0][(size_t) i]) > 0.5f && at < 0) at = i;
        check (at == 48 && std::abs (out[0][48] - 1.0f) < 1e-4f, "delay line: 1 ms = 48 samples later (" + std::to_string (at) + ")");
        BoxRun z ("z1");
        auto oz = z.run (64, { impulse }, true);
        check (oz[0][1] == 1.0f && oz[0][0] == 0.0f, "1-sample delay");
    }
    {
        auto sine = [] (double hz) { return std::function<float (int)> ([hz] (int i) { return (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / sr); }); };
        BoxRun lp ("onepole");
        lp.set ("cutoff", 200.0f);
        const double low = rmsOf (lp.run (9600, { sine (50) }, true)[0], 4800), high = rmsOf (lp.run (9600, { sine (5000) }, true)[0], 4800);
        check (low > 0.6 && high < 0.04, "1-pole low: passes 50 Hz, cuts 5 kHz");
        BoxRun svf ("svf");
        svf.set ("cutoff", 1000.0f); svf.set ("reso", 0.0f);
        auto o = svf.run (9600, { sine (8000) }, true);
        check (rmsOf (o[0], 4800) < 0.05 && rmsOf (o[2], 4800) > 0.6, "SVF: low cuts 8 kHz, high passes it");
    }
}

// Releasing the held key while an arp note sounds sends its NoteOff (it used to be written into a dead buffer).
void testArpRelease()
{
    for (const bool allOff : { false, true })
    {
        Engine e;
        e.prepare (sr, block);
        Patch p;
        const int ar = p.add ("arp"), mo = p.add ("midi_out");
        p.connect (ar, "notes", mo, "notes");
        p.set (ar, "gate", 1.0f); // each arp note holds to the next step: the key-up lands while one sounds
        check (build (e, p), "arp patch builds");
        std::vector<float> L (block), R (block);
        float* chans[2] = { L.data(), R.data() };
        MidiEvent midi[64];
        int ons = 0, offs = 0;
        bool held[128] {};
        const int keyUpBlock = (int) (0.61 * sr) / block;
        for (int b = 0; b < (int) (1.5 * sr) / block; ++b)
        {
            e.setTransport (120.0, (double) b * block / sr * 2.0, true);
            MidiEvent in[1];
            int n = 0;
            if (b == 0) in[n++] = on (60);
            if (b == keyUpBlock)
            {
                if (allOff) { MidiEvent m; m.type = MidiEvent::AllOff; in[n++] = m; }
                else in[n++] = off (60);
            }
            int count = 0;
            e.process (chans, block, in, n, 2, midi, &count, 64);
            for (int k = 0; k < count; ++k)
            {
                if (midi[k].type == MidiEvent::NoteOn) { ++ons; held[midi[k].note & 127] = true; }
                if (midi[k].type == MidiEvent::NoteOff) { ++offs; held[midi[k].note & 127] = false; }
            }
        }
        const bool stuck = std::any_of (std::begin (held), std::end (held), [] (bool h) { return h; });
        check (ons > 0 && ! stuck, std::string ("arp: ") + (allOff ? "All Notes Off" : "key-up") + " while a note sounds leaves nothing stuck ("
                                       + std::to_string (ons) + " on, " + std::to_string (offs) + " off)");
    }
}

// Spray: overlapping keys whose extra notes land on the same pitches (and on
// each other's keys) must all end when the keys go up. NoteSpray sends one
// note-off for a pitch it started twice; each started voice must still end.
void testSprayRelease()
{
    for (const int strum : { 0, 1 })
    {
        Engine e;
        e.prepare (sr, block);
        Patch p;
        const int sp = p.add ("spray"), mo = p.add ("midi_out");
        p.connect (sp, "notes", mo, "notes");
        p.set (sp, "voices", 32.0f);
        p.set (sp, "count", 8.0f);     // 8 extra notes per key
        p.set (sp, "range", 2.0f);     // within 2 semitones: they pile onto few pitches
        p.set (sp, "spread", 40.0f);
        p.set (sp, "strum", (float) strum);
        check (build (e, p), "spray patch builds");
        std::vector<float> L (block), R (block);
        float* chans[2] = { L.data(), R.data() };
        MidiEvent midi[256];
        int ons = 0, offs = 0;
        int held[128] {};
        const int keys[] { 60, 61, 62, 63, 64 };
        const int total = (int) (1.5 * sr) / block;
        for (int b = 0; b < total; ++b)
        {
            MidiEvent in[8];
            int n = 0;
            // Keys go down a few blocks apart (overlapping), then up in another order.
            for (int k = 0; k < 5; ++k)
            {
                if (b == k * 3) in[n++] = on (keys[k]);
                if (b == 60 + ((k * 2) % 5) * 4) in[n++] = off (keys[k]);
            }
            int count = 0;
            e.process (chans, block, in, n, 2, midi, &count, 256);
            for (int k = 0; k < count; ++k)
            {
                if (midi[k].type == MidiEvent::NoteOn) { ++ons; ++held[midi[k].note & 127]; }
                if (midi[k].type == MidiEvent::NoteOff) { ++offs; held[midi[k].note & 127] = std::max (0, held[midi[k].note & 127] - 1); }
            }
        }
        const int stuck = (int) std::count_if (std::begin (held), std::end (held), [] (int h) { return h > 0; });
        check (ons > 10 && stuck == 0, std::string ("spray") + (strum ? " + strum" : "") + ": overlapping keys leave nothing stuck ("
                                           + std::to_string (ons) + " on, " + std::to_string (offs) + " off, " + std::to_string (stuck) + " stuck)");
    }
}

// The Euclid sequencer's pattern and the Notes In key split.
void testEuclidAndSplit()
{
    int hits = 0;
    std::string pattern;
    auto hit = [] (int i) { return (i * 3) % 8 < 3; }; // E(3,8)
    for (int i = 0; i < 8; ++i) { hits += hit (i); pattern += hit (i) ? "x" : "."; }
    check (hits == 3 && pattern == "x..x..x.", "euclid: 3 in 8 is x..x..x. (" + pattern + ")");

    Engine e;
    e.prepare (sr, block);
    Patch p;
    const int eu = p.add ("euclid"), mo = p.add ("midi_out");
    p.connect (eu, "notes", mo, "notes");
    p.set (eu, "pulses", 3.0f);
    p.set (eu, "steps", 8.0f);
    check (build (e, p), "euclid patch builds");
    std::vector<float> L (block), R (block);
    float* chans[2] = { L.data(), R.data() };
    MidiEvent midi[64];
    int ons = 0;
    for (int64_t pos = 0; pos < (int64_t) sr * 2; pos += block) // 2 s at 120 BPM 1/16 = 16 steps = 2 bars of 8
    {
        e.setTransport (120.0, (double) pos / sr * 2.0, true);
        int count = 0;
        e.process (chans, block, nullptr, 0, 2, midi, &count, 64);
        for (int k = 0; k < count; ++k) ons += midi[k].type == MidiEvent::NoteOn ? 1 : 0;
    }
    // The last block runs past 2 s, so step 17 (a hit: step 1 of bar 3) plays too.
    check (ons == 7, "euclid: 3 of 8 steps play (" + std::to_string (ons) + " notes in 17 steps)");

    // Two Notes In boxes split at C4: each plays only its half.
    Engine s;
    s.prepare (sr, block);
    Patch q;
    const int lo = q.add ("notes_in"), hi = q.add ("notes_in"), oLo = q.add ("wavetable"), oHi = q.add ("wavetable"), out = q.add ("out"), out2 = q.add ("out");
    q.set (lo, "high", 59.0f);
    q.set (hi, "low", 60.0f);
    q.set (out2, "bus", 1.0f);
    q.connect (lo, "notes", oLo, "notes"); q.connect (hi, "notes", oHi, "notes");
    q.set (oLo, "table", 1.0f); q.set (oHi, "table", 1.0f);
    q.connect (oLo, "out", out, "in"); q.connect (oHi, "out", out2, "in");
    check (build (s, q), "key split patch builds");
    std::vector<std::vector<float>> ch (4, std::vector<float> (block));
    float* c4[4];
    for (int k = 0; k < 4; ++k) c4[k] = ch[(size_t) k].data();
    MidiEvent low = on (48);
    double mainE = 0, auxE = 0;
    for (int b = 0; b < 10; ++b)
    {
        s.process (c4, block, b == 0 ? &low : nullptr, b == 0 ? 1 : 0, 4);
        for (float x : ch[0]) mainE += x * x;
        for (float x : ch[2]) auxE += x * x;
    }
    check (mainE > 1.0 && auxE < 1.0e-9, "key split: C3 plays only the low Notes In's oscillator");
}

// WEST and BODY on ilanaSynth's DSP.

// CAPTURE (identity feature 2): a take recorded from a cable plays back in a
// Sampler, a Granular and (as frames) a Wavetable box set to its slot.
void testCapture()
{
    {
        Engine e;
        e.prepare (sr, block);
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), c = p.add ("capture"), out = p.add ("out");
        p.connect (n, "notes", o, "notes"); p.connect (o, "out", c, "in"); p.connect (c, "out", out, "in");
        p.set (c, "slot", 2.0f); p.set (c, "record", 1.0f); p.set (c, "length", 3.0f); // 1 bar
        check (build (e, p), "capture: the recorder builds");
        auto played = play (e, 2.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
        const auto* take = Capture::current (2);
        const int len = take != nullptr ? take->buffer.getNumSamples() : 0;
        check (take != nullptr && std::abs (len - (int) (sr * 2.0)) < block * 2 && take->buffer.getMagnitude (0, 0, len) > 0.05f && played.rms (4800, 40000) > 0.02f,
               "capture: RECORD takes one bar and passes the input through (" + std::to_string (len) + " samples)");
    }
    Capture::buildTableNow (2);
    for (const char* player : { "sampler", "granular", "wavetable" })
    {
        Engine e;
        e.prepare (sr, block);
        Patch p;
        const int n = p.add ("notes_in"), s = p.add (player), out = p.add ("out");
        p.connect (n, "notes", s, "notes"); p.connect (s, "out", out, "in");
        p.find (s)->data = Capture::dataForSlot (2);
        check (build (e, p), std::string ("capture: a ") + player + " set to the slot builds");
        auto o = play (e, 0.6, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (60)); });
        check (o.finite() && o.rms (2400, 24000) > 0.01f, std::string ("capture: a ") + player + " plays the take (rms " + std::to_string (o.rms (2400, 24000)) + ")");
    }
    check (Capture::table (2) != nullptr, "capture: the take becomes a wavetable");
}


// THROW (identity feature 3): each pad changes the audio while held and the
// input comes back after it is let go.
void testThrow()
{
    auto sine = std::function<float (int)> ([] (int i) { return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * i / sr); });
    const char* pads[] { "stutter", "stutter2", "reverse", "dive", "freeze", "crush" };
    std::string bad;
    for (const char* pad : pads)
    {
        BoxRun t ("throw");
        t.set ("quantize", 0.0f);
        // Press the pad by its gate cable from 0.25 s to 0.75 s.
        const int gatePort = 1 + (int) (std::find_if (std::begin (pads), std::end (pads), [&] (const char* p) { return std::string (p) == pad; }) - std::begin (pads));
        std::vector<std::function<float (int)>> in (7);
        in[0] = sine;
        in[(size_t) gatePort] = [] (int i) { return i >= (int) (sr * 0.25) && i < (int) (sr * 0.75) ? 1.0f : 0.0f; };
        auto o = t.run ((int) sr, in, true);
        double during = 0, after = 0;
        for (int i = (int) (sr * 0.45); i < (int) (sr * 0.7); ++i) during += std::abs (o[0][(size_t) i] - sine (i));
        for (int i = (int) (sr * 0.8); i < (int) sr; ++i) after += std::abs (o[0][(size_t) i] - sine (i));
        bool finite = true; for (float x : o[0]) finite = finite && std::isfinite (x) && std::abs (x) < 2.0f;
        if (! finite || during < 50.0 || after > 1.0e-3) bad += std::string (" ") + pad + "(" + std::to_string ((int) during) + "/" + std::to_string (after) + ")";
    }
    check (bad.empty(), "THROW: every pad changes the audio while held and lets go cleanly" + (bad.empty() ? std::string() : ":" + bad));
}


// SCENES (identity feature 1): a macro morphs the knobs that differ between
// scenes; the timeline plays them in bars; the patch file keeps them.
void testScenes()
{
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
    p.connect (n, "notes", o, "notes"); p.connect (o, "out", out, "in");
    p.set (o, "level", 0.1f);
    p.scenes.push_back (p.captureScene ("quiet"));
    p.set (o, "level", 0.8f);
    p.scenes.push_back (p.captureScene ("loud"));
    p.sceneControl.source = SceneControl::byMacro;
    p.sceneControl.macro = 3;
    auto level = [&] (float macro)
    {
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        e.setMacro (3, macro);
        auto r = play (e, 0.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (60)); });
        return r.rms (12000, 24000);
    };
    const float lo = level (0.0f), mid = level (0.5f), hi = level (1.0f);
    check (hi > lo * 5.0f && mid > lo * 2.5f && mid < hi * 0.8f,
           "scenes: a macro morphs between them (rms " + std::to_string (lo) + ", " + std::to_string (mid) + ", " + std::to_string (hi) + ")");
    // The timeline: one bar of each, no glide (120 BPM: a bar is 2 s).
    p.sceneControl.source = SceneControl::byTimeline;
    p.sceneControl.steps = { { 0, 1.0f, false }, { 1, 1.0f, false } };
    {
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        auto r = play (e, 3.0, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (60)); });
        const float first = r.rms ((int) (sr * 1.0), (int) (sr * 1.5)), second = r.rms ((int) (sr * 2.4), (int) (sr * 2.9));
        check (second > first * 5.0f, "scenes: the timeline plays scene 1 after one bar (rms " + std::to_string (first) + " then " + std::to_string (second) + ")");
    }
    Patch back;
    std::string err;
    check (Patch::fromJson (p.toJson(), back, err) && back.scenes.size() == 2 && back.scenes[1].params[o]["level"] == 0.8f
               && back.sceneControl.source == SceneControl::byTimeline && back.sceneControl.steps.size() == 2
               && back.scenes[0].depths.size() == p.cables.size(),
           "scenes: the patch file keeps scenes, depths and the timeline");
    // Scenes reach the note boxes: the timeline chains patterns into a song (pattern A for a bar, then B).
    {
        Patch q;
        const int sq = q.add ("seq"), mo = q.add ("midi_out");
        q.connect (sq, "notes", mo, "notes");
        for (int st = 1; st <= 16; ++st) q.set (sq, "step" + std::to_string (st), 0.0f);
        q.set (sq, "root", 48.0f);
        q.scenes.push_back (q.captureScene ("A"));
        q.set (sq, "root", 60.0f);
        for (int st = 1; st <= 16; st += 2) q.set (sq, "step" + std::to_string (st), 7.0f);
        q.scenes.push_back (q.captureScene ("B"));
        q.set (sq, "root", 36.0f); // the box's own knob: neither scene
        q.sceneControl.source = SceneControl::byTimeline;
        q.sceneControl.steps = { { 0, 1.0f, false }, { 1, 1.0f, false } };
        Engine e;
        e.prepare (sr, block);
        check (build (e, q), "scenes: sequencer song patch builds");
        std::vector<float> L (block), R (block);
        float* chans[2] = { L.data(), R.data() };
        MidiEvent midi[64];
        std::set<int> barA, barB, barC;
        for (int64_t pos = 0; pos < (int64_t) (sr * 5.9); pos += block) // 120 BPM: a bar is 2 s; A, B, then A again (loop)
        {
            e.setTransport (120.0, (double) pos / sr * 2.0, true);
            int count = 0;
            e.process (chans, block, nullptr, 0, 2, midi, &count, 64);
            for (int k = 0; k < count; ++k)
                if (midi[k].type == MidiEvent::NoteOn)
                    (pos < (int64_t) (sr * 1.95) ? barA : pos < (int64_t) (sr * 3.95) ? barB : barC).insert (midi[k].note);
        }
        auto list = [] (const std::set<int>& n) { std::string t; for (int x : n) t += std::to_string (x) + " "; return t; };
        check (barA == std::set<int> { 48 } && barB == std::set<int> { 60, 67 } && barC == std::set<int> { 48 },
               "scenes: the timeline chains sequencer patterns (bar 1: " + list (barA) + "bar 2: " + list (barB) + "bar 3: " + list (barC) + ")");
    }
    Patch applied = back;
    applied.applyScene (applied.scenes[0]);
    check (applied.find (o)->params["level"] == 0.1f, "scenes: recalling a scene puts its knobs back");
}


// MUTATE (identity feature 7): nearby versions move free knobs and mod
// depths only; locks hold; DRIFT makes the free knobs wander while playing.
void testMutate()
{
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), f = p.add ("filter"), out = p.add ("out"), l = p.add ("lfo");
    p.connect (n, "notes", o, "notes"); p.connect (o, "out", f, "in"); p.connect (f, "out", out, "in");
    p.connect (n, "notes", l, "notes"); p.connect (l, "out", f, "param:cutoff", 0.3f);
    p.mutate.locks = { std::to_string (f) + ".reso" };
    const auto m = mutatePatch (p, 0.2f, 42);
    bool sameCables = m.cables.size() == p.cables.size(), within = true, moved = false;
    for (size_t i = 0; i < p.cables.size() && sameCables; ++i) sameCables = m.cables[i].sameEnds (p.cables[i]);
    for (auto& box : m.modules)
    {
        const auto* kind = findKind (box.kind);
        const auto* before = p.find (box.id);
        for (auto& def : kind->params)
        {
            const float b = before->params.count (def.id) ? before->params.at (def.id) : def.def;
            const float a = box.params.count (def.id) ? box.params.at (def.id) : def.def;
            if (std::abs (def.normalise (a) - def.normalise (b)) > 0.2001f) within = false;
            if (a != b) moved = true;
        }
    }
    const float resoBefore = p.find (f)->params.count ("reso") ? p.find (f)->params.at ("reso") : findKind ("filter")->params[(size_t) findKind ("filter")->paramIndex ("reso")].def;
    const bool locked = (m.find (f)->params.count ("reso") ? m.find (f)->params.at ("reso") : resoBefore) == resoBefore;
    const bool outFixed = m.find (out)->params == p.find (out)->params && m.find (n)->params == p.find (n)->params;
    check (sameCables && within && moved && locked && outFixed && m.cables.back().depth != 0.3f,
           "mutate: free knobs and mod depths move within AMOUNT; cables, locks, Notes In and Out stay");
    auto spread = [&] (bool drift)
    {
        Patch q;
        const int qn = q.add ("notes_in"), qo = q.add ("wavetable"), qout = q.add ("out");
        q.connect (qn, "notes", qo, "notes"); q.connect (qo, "out", qout, "in");
        q.mutate.drift = drift; q.mutate.driftAmount = 0.5f; q.mutate.driftRate = 3.0f;
        q.mutate.locks = { std::to_string (qo) + ".pos", std::to_string (qo) + ".pan", std::to_string (qo) + ".detune" };
        Engine e;
        e.prepare (sr, block);
        build (e, q);
        auto r = play (e, 3.0, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (60)); });
        float lo = 1e9f, hi = 0;
        for (int w = 1; w < 12; ++w) { const float v = r.rms ((size_t) (w * 12000), (size_t) (w * 12000 + 6000)); lo = std::min (lo, v); hi = std::max (hi, v); }
        return hi / std::max (lo, 1.0e-6f);
    };
    const float still = spread (false), wander = spread (true);
    check (still < 1.05f && wander > 1.3f, "mutate: DRIFT makes the knobs wander (rms spread " + std::to_string (still) + " off, " + std::to_string (wander) + " on)");
    Patch back;
    std::string err;
    check (Patch::fromJson (m.toJson(), back, err) && back.mutate.locks.size() == 1, "mutate: the patch file keeps the locks");
}

// CABLE TOOLS (identity feature 8): polarity, curve, quantize, slew and delay
// right on the wire.
void testCableTools()
{
    // A macro through a shaped wire into Math (A + 0), read on its meter.
    auto through = [] (const CableTools& t, float macro, double seconds)
    {
        Patch p;
        const int m = p.add ("macros"), x = p.add ("math");
        p.connect (m, "m1", x, "a");
        p.cables.back().tools = t;
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        e.setMacro (0, macro);
        play (e, seconds);
        return e.meter (x, Meter::value);
    };
    CableTools t;
    check (std::abs (through (t, 0.3f, 0.2) - 0.3f) < 1e-3f, "cable tools: a plain wire passes the macro");
    t.polarity = CableTools::invert;
    const float inv = through (t, 0.3f, 0.2);
    t.polarity = CableTools::bipolar;
    const float bi = through (t, 0.3f, 0.2);
    t.polarity = CableTools::normal; t.curve = 0.5f;
    const float curved = through (t, 0.3f, 0.2);
    t.curve = 0.0f; t.quantize = 4; // 4 steps
    const float q = through (t, 0.3f, 0.2);
    t.quantize = 1;
    const float semi = through (t, 6.4f / 60.0f, 0.2);
    check (std::abs (inv + 0.3f) < 1e-3f && std::abs (bi + 0.4f) < 1e-3f && std::abs (curved - 0.09f) < 1e-3f
               && std::abs (q - 0.25f) < 1e-4f && std::abs (semi * 60.0f - 6.0f) < 1e-3f,
           "cable tools: invert " + std::to_string (inv) + ", bipolar " + std::to_string (bi) + ", curve " + std::to_string (curved)
               + ", 4 steps " + std::to_string (q) + ", semitones " + std::to_string (semi * 60.0f));
    t = {};
    t.slewMs = 200.0f;
    const float early = through (t, 1.0f, 0.1), late = through (t, 1.0f, 2.0);
    check (early > 0.2f && early < 0.6f && late > 0.99f, "cable tools: SLEW glides (0.1 s " + std::to_string (early) + ", 2 s " + std::to_string (late) + ")");

    // Audio: a note through a delayed and an inverted wire.
    auto note = [] (const CableTools& t)
    {
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), out = p.add ("out");
        p.connect (n, "notes", o, "notes"); p.connect (o, "out", out, "in");
        p.cables.back().tools = t;
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        // (The note waits until the new cable has faded in.)
        return play (e, 0.4, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos <= 4800 && pos + block > 4800) ev.push_back (on (60, 0.8f, (int) (4800 - pos))); });
    };
    auto onset = [] (const Render& r) { for (size_t i = 0; i < r.l.size(); ++i) if (std::abs (r.l[i]) > 1e-4f) return (int) i; return -1; };
    const auto plain = note ({});
    CableTools d; d.delayMs = 10.0f;
    const auto late2 = note (d);
    CableTools iv; iv.polarity = CableTools::invert;
    const auto flipped = note (iv);
    float worst = 0.0f, shift = 0.0f;
    for (size_t i = 0; i + 480 < plain.l.size(); ++i)
    {
        worst = std::max (worst, std::abs (plain.l[i] + flipped.l[i]));
        shift = std::max (shift, std::abs (plain.l[i] - late2.l[i + 480]));
    }
    check (onset (plain) >= 0 && onset (late2) == onset (plain) + 480 && shift < 1e-5f,
           "cable tools: DELAY 10 ms = 480 samples later (" + std::to_string (onset (late2) - onset (plain)) + ")");
    check (worst < 1e-5f && plain.rms (0, plain.l.size()) > 0.01f, "cable tools: INVERT flips the audio");

    // Voice to voice: each note keeps its own wire memory.
    {
        Patch p;
        const int n = p.add ("notes_in"), o = p.add ("wavetable"), f = p.add ("filter"), out = p.add ("out");
        p.connect (n, "notes", o, "notes"); p.connect (o, "out", f, "in"); p.connect (f, "out", out, "in");
        p.cables[1].tools.delayMs = 5.0f; p.cables[1].tools.slewMs = 0.1f;
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        auto r = play (e, 0.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) { ev.push_back (on (60)); ev.push_back (on (67)); } });
        check (r.finite() && r.rms (12000, 24000) > 0.01f, "cable tools: per-note wires play two notes");
    }

    Patch p;
    const int m = p.add ("macros"), x = p.add ("math");
    p.connect (m, "m1", x, "a");
    p.cables.back().tools.curve = -0.25f; p.cables.back().tools.delayMs = 12.0f; p.cables.back().tools.quantize = 5;
    Patch back;
    std::string err;
    check (Patch::fromJson (p.toJson(), back, err) && back.cables.back().tools == p.cables.back().tools
               && Patch::fromJson (Patch().toJson(), back, err) && p.toJson().find ("tools") != std::string::npos,
           "cable tools: the patch file keeps them (" + p.cables.back().tools.badge() + ")");
}

#include "BugHuntTests.inc"

// Roadmap step 4: the Modal Engine split into String, Body and Room boxes
// plays what the box plays. (Within float rounding: the box scales by LEVEL
// and pan after its body, the split before it, and the body's long-ringing
// resonators carry that last bit: about -77 dB of the peak, a gain of 1.00000.)
void testModalEngineSplit()
{
    struct Case { const char* name; std::function<void (Patch&, int)> set; };
    const std::vector<Case> cases {
        { "bow, gut, violin", [] (Patch&, int) {} },
        { "pluck, nylon, guitar box", [] (Patch& p, int m) { p.set (m, "me_exciter", 6.0f); p.set (m, "me_string", 7.0f); p.set (m, "me_body", 3.0f); } },
        { "hammer, morph to cello, size", [] (Patch& p, int m) { p.set (m, "me_exciter", 2.0f); p.set (m, "me_string", 2.0f); p.set (m, "me_body_b", 2.0f);
                                                                  p.set (m, "me_morph", 0.5f); p.set (m, "modal_size", 0.7f); } },
        { "bow with BUZZ", [] (Patch& p, int m) { p.set (m, "bridge_buzz", 0.5f); } },
        { "breath, bell, exc morph", [] (Patch& p, int m) { p.set (m, "me_exciter", 4.0f); p.set (m, "me_string", 5.0f); p.set (m, "me_body", 8.0f);
                                                             p.set (m, "me_exciter_b", 3.0f); p.set (m, "me_exc_morph", 0.4f); } },
    };
    for (auto& c : cases)
    {
        Patch whole;
        const int n = whole.add ("notes_in"), m = whole.add ("modal_engine"), out = whole.add ("out");
        whole.connect (n, "notes", m, "notes"); whole.connect (m, "out", out, "in");
        c.set (whole, m);
        auto split = whole;
        const int group = splitBox (split, m);
        // (Same string seeds in both: the bow's and breath's noise. The notes
        // wait until the new cables have faded in.)
        auto render = [] (const Patch& p)
        {
            KarplusStrong::restartSeeds();
            Engine e;
            e.prepare (sr, block);
            build (e, p);
            return play (e, 2.0, [] (int64_t pos, std::vector<MidiEvent>& ev)
            {
                if (pos == block * 20) { ev.push_back (on (57, 0.8f)); ev.push_back (on (64, 0.6f, 100)); }
                if (pos == block * 40) ev.push_back (on (69, 0.7f, 7));
                if (pos == block * 90) ev.push_back (off (57));
            });
        };
        const auto a = render (whole);
        const auto b = render (split);
        const double d = diffDb (a, b);
        check (group > 0 && split.modules.size() == 5 && a.rms (0, a.l.size()) > 1e-3f && d < -70.0,
               std::string ("Modal Engine split (") + c.name + ") = the box (" + std::to_string (d) + " dB)");
    }
    check (canSplit ("modal_engine") && ! canSplit ("granular"), "Modal Engine splits; Granular stays whole");
}

void testWestAndBody()
{
    auto sine = std::function<float (int)> ([] (int i) { return 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * i / sr); });
    {
        BoxRun w ("west");
        auto out = w.run ((int) sr, { sine }, true);
        const double early = rmsOf (std::vector<float> (out[0].begin() + 240, out[0].begin() + 4800), 0);
        const double late = rmsOf (std::vector<float> (out[0].begin() + 38400, out[0].end()), 0);
        float gateMax = 0; for (float g : out[1]) gateMax = std::max (gateMax, g);
        check (early > 0.05 && late < early * 0.05 && gateMax > 0.3f, "WEST: a strike opens the gate, then it closes (early " + std::to_string (early) + ", late " + std::to_string (late) + ")");
    }
    {
        BoxRun b ("body");
        b.set ("strike", 1.0f); b.set ("amount", 1.0f); b.set ("decay", 0.6f);
        auto out = b.run ((int) (sr * 0.5), {}, true);
        bool finite = true; for (float x : out[0]) finite = finite && std::isfinite (x);
        check (finite && rmsOf (std::vector<float> (out[0].begin(), out[0].begin() + 4800), 0) > 0.001, "BODY: STRIKE rings a bar with no input");
        BoxRun cl ("body");
        cl.set ("type", 0.0f); cl.set ("amount", 1.0f);
        auto o2 = cl.run ((int) (sr * 0.3), { sine }, true);
        finite = true; for (float x : o2[0]) finite = finite && std::isfinite (x);
        check (finite && rmsOf (o2[0], 4800) > 0.05, "BODY: Classic resonates its input");
    }
    {
        // MODAL BODY: an impulse rings each Modal Engine body (longer than the
        // input), MIX 0 passes the input untouched, MORPH reaches body B.
        auto click = std::function<float (int)> ([] (int i) { return i == 0 ? 1.0f : 0.0f; });
        const auto& names = findKind ("modal_body")->params[0].choices;
        std::string quiet;
        bool finite = true;
        for (size_t b = 0; b < names.size(); ++b)
        {
            BoxRun m ("modal_body");
            m.set ("body", (float) b); m.set ("mix", 1.0f);
            auto o = m.run ((int) (sr * 0.2), { click }, true);
            for (float x : o[0]) finite = finite && std::isfinite (x) && std::abs (x) < 8.0f;
            if (names[b] != "None" && rmsOf (std::vector<float> (o[0].begin() + 240, o[0].begin() + 2400), 0) < 1.0e-4) quiet += " " + names[b];
        }
        check (finite && quiet.empty(), "MODAL BODY: every body rings an impulse (" + std::to_string (names.size()) + " bodies" + (quiet.empty() ? std::string() : ", quiet:" + quiet) + ")");
        BoxRun dry ("modal_body");
        dry.set ("mix", 0.0f);
        auto o = dry.run (4800, { sine }, true);
        float err = 0; for (int i = 0; i < 4800; ++i) err = std::max (err, std::abs (o[0][(size_t) i] - sine (i)));
        check (err < 1.0e-6f, "MODAL BODY: MIX 0 is the dry input");
        BoxRun a ("modal_body"), bm ("modal_body");
        a.set ("mix", 1.0f); bm.set ("mix", 1.0f); bm.set ("morph", 1.0f);
        auto oa = a.run (4800, { click }, true), ob = bm.run (4800, { click }, true);
        double diff = 0; for (int i = 0; i < 4800; ++i) diff += std::abs (oa[0][(size_t) i] - ob[0][(size_t) i]);
        check (diff > 1.0e-3, "MODAL BODY: MORPH 1 plays body B");
    }
    {
        // TUNED FX: a tracked comb rings at the note (autocorrelation peak at its period).
        juce::Random rng (7);
        std::vector<float> noise ((size_t) sr / 2);
        for (auto& x : noise) x = rng.nextFloat() * 0.4f - 0.2f;
        auto noiseIn = std::function<float (int)> ([&noise] (int i) { return noise[(size_t) i % noise.size()]; });
        auto period = [&] (double hz)
        {
            BoxRun c ("fx_comb");
            c.set ("track", 1.0f); c.set ("fx_comb_feedback", 0.9f); c.set ("fx_comb_mix", 1.0f);
            c.note.hz = hz;
            auto o = c.run ((int) sr / 2, { noiseIn }, true);
            int best = 0; double bestV = -1e9;
            for (int lag = 40; lag < 600; ++lag)
            {
                double v = 0;
                for (size_t i = 4800; i + (size_t) lag < o[0].size(); ++i) v += o[0][i] * o[0][i + (size_t) lag];
                if (v > bestV) { bestV = v; best = lag; }
            }
            return best;
        };
        const int p220 = period (220.0), p440 = period (440.0);
        check (std::abs (p220 - 218) <= 2 && std::abs (p440 - 109) <= 2,
               "TUNED FX: a tracked comb rings at the note (lags " + std::to_string (p220) + ", " + std::to_string (p440) + ")");
    }
}

// A group saved to the library and dropped back in as a copy.
// Step 1c: ilanaSynth's Physical exciters as four boxes. Every exciter of
// every family plays a held note (Osc In needs an input: its own check).
void testPhysical()
{
    const std::pair<const char*, int> kinds[] { { "string", 9 }, { "epiano", 2 }, { "modal", 5 }, { "modal_engine", 1 } };
    std::string quiet;
    bool finite = true;
    for (auto& [id, count] : kinds)
        for (int x = 0; x < count; ++x)
        {
            if (std::string (id) == "string" && x == 6) continue; // Osc In
            Patch p;
            const int n = p.add ("notes_in"), s = p.add (id), o = p.add ("out");
            p.connect (n, "notes", s, "notes");
            p.connect (s, "out", o, "in");
            if (std::string (id) != "modal_engine") p.set (s, "excite", (float) x);
            Engine e;
            e.prepare (sr, block);
            if (! build (e, p)) { quiet += std::string (" ") + id + "(build)"; continue; }
            auto out = play (e, 1.2, [] (int64_t pos, std::vector<MidiEvent>& ev)
            {
                if (pos == 0) ev.push_back (on (60, 0.8f));
                if (pos == block * 80) ev.push_back (off (60));
            });
            finite = finite && out.finite() && out.peak() < 8.0f;
            const float held = out.rms (2400, 24000);
            std::printf ("     %s %d: rms %.4f peak %.3f\n", id, x, held, out.peak());
            if (held < 0.003f) quiet += std::string (" ") + id + ":" + std::to_string (x);
            if (std::string (id) == "string" && x == 0)
            {
                // Autocorrelation over 60-1000 Hz (a pluck's harmonics fool zero crossings).
                std::vector<double> corr (800, 0.0);
                for (int lag = 48; lag < 800; ++lag)
                {
                    double c = 0, e0 = 0, e1 = 0;
                    for (size_t i = 4800; i < 14400; ++i)
                    {
                        c += (double) out.l[i] * out.l[i + (size_t) lag];
                        e0 += (double) out.l[i] * out.l[i];
                        e1 += (double) out.l[i + (size_t) lag] * out.l[i + (size_t) lag];
                    }
                    corr[(size_t) lag] = c / (std::sqrt (e0 * e1) + 1e-12);
                }
                // The first lag close to the best (not its octave below).
                const double top = *std::max_element (corr.begin(), corr.end());
                int best = 48;
                for (int lag = 49; lag < 799; ++lag)
                    if (corr[(size_t) lag] > 0.9 * top && corr[(size_t) lag] >= corr[(size_t) lag - 1] && corr[(size_t) lag] >= corr[(size_t) lag + 1]) { best = lag; break; }
                const double hz = sr / (double) std::max (1, best);
                check (std::abs (hz - 261.6) < 15.0, "a plucked String plays the note's pitch (" + std::to_string ((int) hz) + " Hz)");
            }
        }
    check (quiet.empty(), "every Physical exciter sounds" + (quiet.empty() ? std::string() : " (quiet:" + quiet + ")"));
    check (finite, "the Physical boxes stay finite and under +18 dB");

    // Osc In: a wavetable drives the string through its IN.
    Patch p;
    const int n = p.add ("notes_in"), w = p.add ("wavetable"), s = p.add ("string"), o = p.add ("out");
    p.connect (n, "notes", w, "notes");
    p.connect (n, "notes", s, "notes");
    p.connect (w, "out", s, "in");
    p.connect (s, "out", o, "in");
    p.set (s, "excite", 6.0f);
    Engine e;
    e.prepare (sr, block);
    build (e, p);
    auto out = play (e, 0.6, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
    check (out.finite() && out.rms (2400, 24000) > 0.003f, "Osc In: the string rings from its IN (rms " + std::to_string (out.rms (2400, 24000)) + ")");

    // Memory: a PER NOTE box is 32 strings.
    {
        Patch m;
        const int mn = m.add ("notes_in"), mo = m.add ("out");
        for (const char* id : { "string", "modal", "modal_engine", "epiano" })
        {
            const int b = m.add (id);
            m.connect (mn, "notes", b, "notes");
            m.connect (b, "out", mo, "in");
        }
        Engine me;
        me.prepare (sr, block);
        const auto before = residentKb();
        build (me, m);
        const auto mb = ((double) residentKb() - (double) before) / 1024.0;
        std::printf ("  (one PER NOTE Physical box, 32 strings: about %.1f MB)\n", mb / 4.0);
        check (mb / 4.0 < 64.0, "a PER NOTE Physical box stays under 64 MB");
    }
}

// Slice B: the Sampler and Granular boxes on a factory sound and on a WAV
// file, an SFZ with two zones, the box's file saved in the patch, Audio In.
void testSamples()
{
    auto playBox = [] (const char* id, const std::string& data, int note, double seconds = 0.6)
    {
        Patch p;
        const int n = p.add ("notes_in"), s = p.add (id), o = p.add ("out");
        p.connect (n, "notes", s, "notes");
        p.connect (s, "out", o, "in");
        for (auto& m : p.modules) if (m.id == s) m.data = data;
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        return play (e, seconds, [note] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) ev.push_back (on (note));
            if (pos == block * 40) ev.push_back (off (note));
        });
    };
    for (int f = 0; f < 5; ++f)
    {
        auto out = playBox ("sampler", "factory:" + std::to_string (f), 60);
        check (out.finite() && out.peak() > 0.05f, "Sampler plays factory sound " + std::to_string (f) + " (peak " + std::to_string (out.peak()) + ")");
    }
    // A WAV of a 440 Hz sine, root A3 by the Root knob: note 69 plays it at 440.
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilm-sample-test");
    dir.createDirectory();
    const auto wav = dir.getChildFile ("sine440.wav");
    {
        juce::AudioBuffer<float> b (1, 48000);
        for (int i = 0; i < 48000; ++i) b.setSample (0, i, 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * i / 48000.0));
        wav.deleteFile();
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (new juce::FileOutputStream (wav), 48000.0, 1, 24, {}, 0));
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
    {
        Patch p;
        const int n = p.add ("notes_in"), s = p.add ("sampler"), o = p.add ("out");
        p.connect (n, "notes", s, "notes");
        p.connect (s, "out", o, "in");
        p.set (s, "sample_root", 69.0f);
        for (auto& m : p.modules) if (m.id == s) m.data = wav.getFullPathName().toStdString();
        Patch back;
        std::string err;
        check (Patch::fromJson (p.toJson(), back, err) && back.modules[1].data == p.modules[1].data, "a box's file is saved with the patch");
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        auto out = play (e, 0.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (81)); });
        const double hz = out.crossingsHz (2400, 21600);
        check (std::abs (hz - 880.0) < 10.0, "Sampler: a WAV rooted at A3 plays A4 an octave up (" + std::to_string ((int) hz) + " Hz)");
    }
    // An SFZ with two zones: the low key plays the sine, the high key the sine an octave up by its pitch_keycenter.
    const auto sfz = dir.getChildFile ("two.sfz");
    sfz.replaceWithText ("<region> sample=sine440.wav lokey=0 hikey=59 pitch_keycenter=69\n"
                         "<region> sample=sine440.wav lokey=60 hikey=127 pitch_keycenter=57\n");
    {
        auto low = playBox ("sampler", sfz.getFullPathName().toStdString(), 57, 0.4);
        auto high = playBox ("sampler", sfz.getFullPathName().toStdString(), 60, 0.4);
        const double lowHz = low.crossingsHz (2400, 14400), highHz = high.crossingsHz (2400, 14400);
        check (std::abs (lowHz - 220.0) < 6.0 && std::abs (highHz - 440.0 * std::exp2 (3.0 / 12.0)) < 10.0,
               "Sampler: an SFZ's zones pick by key (" + std::to_string ((int) lowHz) + ", " + std::to_string ((int) highHz) + " Hz)");
    }
    {
        auto out = playBox ("granular", "factory:1", 60, 0.8);
        check (out.finite() && out.rms (4800, 19200) > 0.005f, "Granular plays grains of a sample (rms " + std::to_string (out.rms (4800, 19200)) + ")");
    }
    {
        auto out = playBox ("sampler", (dir.getChildFile ("missing.wav")).getFullPathName().toStdString(), 60, 0.2);
        check (out.finite() && out.peak() == 0.0f, "Sampler: a missing file is silent, not a crash");
    }
    // Audio In passes the plugin's input.
    {
        Patch p;
        const int a = p.add ("audio_in"), o = p.add ("out");
        p.connect (a, "out", o, "in");
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        std::vector<float> in (block, 0.25f), L (block), R (block);
        float* chans[2] = { L.data(), R.data() };
        e.setInput (in.data(), in.data());
        e.process (chans, block, nullptr, 0);
        e.setInput (in.data(), in.data());
        e.process (chans, block, nullptr, 0);
        check (std::abs (L[block - 1] - 0.25f * 0.8f) < 0.02f, "Audio In: the input comes out (" + std::to_string (L[block - 1]) + ")");
    }
    dir.deleteRecursively();
}

void testGroupLibrary()
{
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilm-group-lib-test");
    tmp.deleteRecursively();
    GroupLibrary::setFolder (tmp.getFullPathName().toStdString());
    Patch p;
    const int n = p.add ("notes_in", 0, 0), o = p.add ("wavetable", 200, 40), f = p.add ("filter", 400, 40), out = p.add ("out", 600, 0);
    p.connect (n, "notes", o, "notes");
    p.connect (o, "out", f, "in");
    p.connect (f, "out", out, "in");
    p.set (f, "cutoff", 900.0f);
    BoxGroup g; g.id = p.nextId++; g.name = "My Voice"; g.members = { o, f }; g.x = 200; g.y = 40;
    p.groups.push_back (g);
    const Patch part = p.extractGroup (g.id);
    check (part.modules.size() == 2 && part.cables.size() == 1 && part.groups.size() == 1, "extract group: its 2 boxes and the 1 cable between them");
    std::string a, b;
    const bool saved = GroupLibrary::save (part, a) && GroupLibrary::save (part, b);
    check (saved && a == "My Voice" && b == "My Voice 2" && GroupLibrary::names().size() == 2, "library: saved twice = My Voice, My Voice 2");
    Patch loaded;
    check (GroupLibrary::load ("My Voice", loaded) && loaded.modules.size() == 2, "library: loads back");
    const auto before = p.modules.size();
    const int ng = p.insert (loaded, 1000, 500);
    bool moved = true, cutoff = false;
    for (size_t i = before; i < p.modules.size(); ++i)
    {
        moved = moved && p.modules[i].x >= 1000 && p.modules[i].y >= 500 && p.modules[i].id != o && p.modules[i].id != f;
        if (p.modules[i].kind == "filter") cutoff = std::abs (p.modules[i].params["cutoff"] - 900.0f) < 1e-3f;
    }
    const auto* ins = [&]() -> const BoxGroup* { for (auto& gg : p.groups) if (gg.id == ng) return &gg; return nullptr; }();
    check (p.modules.size() == before + 2 && p.cables.size() == 4 && moved && cutoff && ins != nullptr && ins->members.size() == 2,
           "insert: a copy under new ids at the drop point, cable and knobs kept, in its own group");
    Engine e;
    e.prepare (sr, block);
    check (build (e, p), "the patch with the inserted group builds");
    tmp.deleteRecursively();
}

#include "QuietTests.h"

void testMeters()
{
    // A saw into a Compressor: the box's meters show the input, the output
    // and the gain reduction; the LFO's value moves.
    Patch p;
    const int n = p.add ("notes_in"), o = p.add ("wavetable"), c = p.add ("fx_comp"), out = p.add ("out"), l = p.add ("lfo");
    p.connect (n, "notes", o, "notes");
    p.connect (o, "out", c, "in");
    p.connect (c, "out", out, "in");
    p.connect (l, "out", o, "param:pos");
    p.set (c, "fx_comp_threshold", -40.0f);
    p.set (l, "rate", 5.0f);
    Engine e;
    e.prepare (sr, block);
    check (build (e, p), "meters patch builds");
    check (e.meter (c, Meter::input) == 0.0f, "meters: silent before a note");
    std::vector<float> lfoValues;
    play (e, 0.5, [&] (int64_t pos, std::vector<MidiEvent>& ev)
    {
        if (pos == 0) ev.push_back (on (60));
        lfoValues.push_back (e.meter (l, Meter::value));
    });
    const float in = e.meter (c, Meter::input), outPeak = e.meter (c, Meter::output), gr = e.meter (c, Meter::compressor);
    check (in > 0.05f && outPeak > 0.01f && gr < 0.9f,
           "meters: Compressor in " + std::to_string (in) + ", out " + std::to_string (outPeak) + ", gain " + std::to_string (gr));
    const auto [lo, hi] = std::minmax_element (lfoValues.begin(), lfoValues.end());
    check (*hi - *lo > 0.5f, "meters: the LFO's value moves (" + std::to_string (*lo) + " .. " + std::to_string (*hi) + ")");
    check (e.meter (999, Meter::value) == 0.0f, "meters: an unknown box reads 0");
}

void testDx7()
{
    auto playVoice = [] (const std::string& data, int voice, int note, double seconds = 1.5)
    {
        Patch p;
        const int n = p.add ("notes_in"), d = p.add ("dx7"), o = p.add ("out");
        p.connect (n, "notes", d, "notes");
        p.connect (d, "out", o, "in");
        p.find (d)->data = data;
        p.set (d, "voice", (float) voice);
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        return play (e, seconds, [note] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) ev.push_back (on (note));
            if (pos == block * 40) ev.push_back (off (note));
        });
    };
    // The default: ROM 1A's E.PIANO 1.
    const auto ep = playVoice ("", 10, 60, 6.0);
    check (ep.finite() && ep.peak() > 0.1f && ep.peak() < 2.0f, "DX7: E.PIANO 1 plays (peak " + std::to_string (ep.peak()) + ")");
    check (ep.rms (ep.l.size() - 4800, ep.l.size()) < 0.001f, "DX7: the note dies away after its key is up");
    const auto bank = loadDx7Bank ("");
    check (bank != nullptr && bank->voices.size() == 32 && bank->names[10] == "E.PIANO 1", "DX7: ROM 1A's voice 11 is E.PIANO 1");

    std::string bad;
    for (int b = 0; b < numDx7FactoryBanks(); ++b)
        for (int v = 0; v < 32; v += 3)
        {
            const auto out = playVoice ("factory:" + std::to_string (b), v, 48 + v % 24, 0.8);
            if (! out.finite() || out.peak() > 4.0f) bad += " " + dx7FactoryBankName (b) + "/" + std::to_string (v + 1) + " (" + std::to_string (out.peak()) + ")";
        }
    check (bad.empty(), "DX7: the ROM banks' voices stay finite and under +12 dB" + bad);

    // One voice as data round-trips byte for byte and plays the same.
    const auto one = dx7VoiceData (bank->voices[10]);
    const auto back = loadDx7Bank (one);
    check (back != nullptr && back->voices.size() == 1 && back->voices[0] == bank->voices[10], "DX7: a voice saved as data loads back the same");
    const auto ep2 = playVoice (one, 0, 60, 6.0);
    float diff = 0;
    for (size_t i = 0; i < ep.l.size(); ++i) diff = std::max (diff, std::abs (ep.l[i] - ep2.l[i]));
    check (diff < 1.0e-6f, "DX7: ...and plays the same");

    // A .syx file: the ROM bank written out loads its 32 voices; junk reports.
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilm-dx7-test");
    dir.createDirectory();
    const auto rom = juce::File (__FILE__).getParentDirectory().getChildFile ("../../../resources/dx7/rom1b.syx");
    const auto copy = dir.getChildFile ("bank.syx");
    rom.copyFileTo (copy);
    const auto fromFile = loadDx7Bank (copy.getFullPathName().toStdString());
    check (fromFile != nullptr && fromFile->voices.size() == 32 && fromFile->voices[0] == loadDx7Bank ("factory:1")->voices[0], "DX7: a .syx bank loads from a file");
    const auto junk = dir.getChildFile ("junk.syx");
    junk.replaceWithText ("not sysex");
    std::string err;
    check (loadDx7Bank (junk.getFullPathName().toStdString(), &err) == nullptr && ! err.empty(), "DX7: a file with no voices reports why");
    check (playVoice (junk.getFullPathName().toStdString(), 0, 60, 0.3).peak() == 0.0f, "DX7: ...and is silent, not a crash");
    dir.deleteRecursively();
}

void testImportIlana()
{
    // Every filter model passes sound through the Filter box (303 Acid and
    // Moog Drive were silent: DRIVE 0 reached their loop as a gain of 0).
    {
        std::string silentTypes;
        for (int t = 0; t < (int) findKind ("filter")->params[0].choices.size(); ++t)
        {
            Patch q;
            const int n = q.add ("notes_in"), o = q.add ("wavetable"), f = q.add ("filter"), out = q.add ("out");
            q.connect (n, "notes", o, "notes"); q.connect (o, "out", f, "in"); q.connect (f, "out", out, "in");
            q.set (f, "type", (float) t); q.set (f, "cutoff", 346.0f); q.set (f, "reso", 0.8f);
            Engine pe; pe.prepare (sr, block); build (pe, q);
            const auto o2 = play (pe, 0.3, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (60)); });
            if (! o2.finite() || o2.peak() < 0.02f) silentTypes += " " + findKind ("filter")->params[0].choices[(size_t) t];
        }
        check (silentTypes.empty(), "every Filter model sounds" + (silentTypes.empty() ? std::string() : " (silent:" + silentTypes + ")"));
    }
    // Every saved ilanaSynth preset in the repo becomes a patch that builds
    // and plays a finite note.
    const char* importDir = std::getenv ("ILM_IMPORT_DIR");
    const auto dir = importDir != nullptr ? juce::File (importDir)
                                          : juce::File (__FILE__).getParentDirectory().getChildFile ("../../../content/user-presets");
    const auto files = dir.findChildFiles (juce::File::findFiles, false, "*.ilanapreset");
    check (files.size() >= 20, "import: the user presets are found (" + std::to_string (files.size()) + ")");
    std::string bad, silent;
    int notesTotal = 0;
    for (const auto& f : files)
    {
        const auto r = importIlanaPreset (f);
        const auto name = f.getFileNameWithoutExtension().toStdString();
        notesTotal += (int) r.notes.size();
        if (std::getenv ("ILM_IMPORT_NOTES") != nullptr)
            for (auto& n : r.notes) std::printf ("NOTE|%s|%s\n", name.c_str(), n.c_str());
        if (const char* dump = std::getenv ("ILM_DUMP_IMPORT"); dump != nullptr && name == dump)
        {
            std::printf ("%s\n", r.patch.toJson().c_str());
            for (auto& n : r.notes) std::printf ("  note: %s\n", n.c_str());
        }
        // ILM_PROBE_IMPORT=<name>: the peak at each audio box's output (the patch cut there).
        if (const char* probe = std::getenv ("ILM_PROBE_IMPORT"); probe != nullptr && name == probe)
            for (const auto& m : r.patch.modules)
            {
                const auto* k = findKind (m.kind);
                if (k == nullptr || k->outputs.empty() || k->outputs[0].type != PortType::Audio || m.kind == "out") continue;
                Patch cut = r.patch;
                for (auto& o : r.patch.modules) if (o.kind == "out") cut.remove (o.id);
                const int o2 = cut.add ("out");
                cut.connect (m.id, "out", o2, "in");
                Engine pe; pe.prepare (sr, block); build (pe, cut);
                auto res = play (pe, 3.5, [] (int64_t pos, std::vector<MidiEvent>& ev)
                {
                    if (pos == 0) { ev.push_back (on (60)); ev.push_back (on (64)); }
                    if (pos == block * 60) { ev.push_back (off (60)); ev.push_back (off (64)); }
                });
                std::printf ("PROBE %d %s %s peak %.3f tail rms %.4f\n", m.id, m.kind.c_str(), m.label.c_str(), res.peak(), res.rms ((size_t) (2.6 * sr), (size_t) (3.4 * sr)));
            }
        Engine e;
        e.prepare (sr, block);
        if (! r.ok || ! build (e, r.patch)) { bad += " " + name + (r.error.empty() ? "" : " (" + r.error + ")"); continue; }
        auto out = play (e, 1.2, [] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) { ev.push_back (on (60)); ev.push_back (on (64)); }
            if (pos == block * 60) { ev.push_back (off (60)); ev.push_back (off (64)); }
        });
        if (! out.finite() || out.peak() > 8.0f) bad += " " + name + " (peak " + std::to_string (out.peak()) + ")";
        else if (out.peak() < 1.0e-4f) silent += " " + name;
    }
    check (bad.empty(), "import: every user preset builds and stays finite" + (bad.empty() ? std::string() : ":" + bad));
    check (silent.empty(), "import: every user preset makes sound" + (silent.empty() ? std::string() : " (silent:" + silent + ")"));
    std::printf ("     (%d import notes over %d presets)\n", notesTotal, files.size());

    // Retro Bass: its oscillators, Filter 1 and the amp envelope's VCA arrive.
    const auto retro = importIlanaPreset (dir.getChildFile ("Retro Bass.ilanapreset"));
    int oscs = 0, filters = 0, vcas = 0, outs = 0;
    for (const auto& m : retro.patch.modules)
    {
        if (m.kind == "wavetable") ++oscs;
        if (m.kind == "filter") ++filters;
        if (m.kind == "vca") ++vcas;
        if (m.kind == "out") ++outs;
    }
    check (retro.ok && oscs >= 1 && filters >= 1 && vcas == 1 && outs == 1,
           "import: Retro Bass = " + std::to_string (oscs) + " wavetable(s), " + std::to_string (filters) + " filter(s), a VCA and an Out");

    // E.PIANO 1 (ROM3A) modded: its six FM / DX7 oscillators as one DX7 box
    // on algorithm 5, the envelopes byte for byte.
    const auto epiano = importIlanaPreset (dir.getChildFile ("E.PIANO 1 (ROM3A) modded.ilanapreset"));
    const ModuleState* dx7 = nullptr;
    for (const auto& m : epiano.patch.modules) if (m.kind == "dx7") dx7 = &m;
    const auto voice = dx7 != nullptr ? loadDx7Bank (dx7->data) : nullptr;
    int savedR1 = -1, savedL3 = -1; // OSC 1 = operator 1, at byte 105 of the voice
    if (auto xml = juce::XmlDocument::parse (dir.getChildFile ("E.PIANO 1 (ROM3A) modded.ilanapreset")))
        for (auto* e : xml->getChildWithTagNameIterator ("PARAM"))
        {
            if (e->getStringAttribute ("id") == "osc1_eg_r1") savedR1 = juce::roundToInt (e->getDoubleAttribute ("value"));
            if (e->getStringAttribute ("id") == "osc1_eg_l3") savedL3 = juce::roundToInt (e->getDoubleAttribute ("value"));
        }
    check (voice != nullptr && voice->voices.size() == 1 && voice->voices[0][134] == 4
           && savedR1 >= 0 && voice->voices[0][105] == savedR1 && voice->voices[0][111] == savedL3,
           "import: E.PIANO 1 = one DX7 box on algorithm 5, envelopes as saved");

    const auto missing = importIlanaPreset (dir.getChildFile ("no such preset.ilanapreset"));
    check (! missing.ok && ! missing.error.empty(), "import: a missing file reports an error");
}


MidiEvent cc (int number, float value, int sample = 0) { MidiEvent m; m.type = MidiEvent::Controller; m.note = number; m.value = value; m.sample = sample; return m; }

// A plain voice: Notes In -> osc (kind) -> VCA on an envelope -> Out.
struct Voice1
{
    Patch p;
    int notes, osc, env, vca, out;
    explicit Voice1 (const char* kind = "wavetable")
    {
        notes = p.add ("notes_in"); osc = p.add (kind); env = p.add ("env"); vca = p.add ("vca"); out = p.add ("out");
        if (findKind (kind)->inputIndex ("notes") >= 0) p.connect (notes, "notes", osc, "notes");
        p.connect (notes, "notes", env, "notes");
        p.connect (osc, "out", vca, "in");
        p.set (vca, "gain", 0.0f);
        p.connect (env, "out", vca, "param:gain", 1.0f);
        p.connect (vca, "out", out, "in");
        p.set (env, "attack", 0.0005f);
        p.set (env, "sustain", 1.0f);
        p.set (env, "release", 0.01f);
    }
};

// Notes In's MODE, GLIDE, pedal and controller outputs.
void testVoiceSettings()
{
    // Legato: the second key, pressed while the first is held, doesn't
    // start the envelope again (a 0.3 s attack keeps rising).
    {
        Voice1 v;
        v.p.set (v.notes, "mode", 2.0f);
        v.p.set (v.env, "attack", 0.3f);
        Engine e;
        e.prepare (sr, block);
        check (build (e, v.p), "legato patch builds");
        auto r = play (e, 0.6, [] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) ev.push_back (on (57));
            if (pos == 9728) ev.push_back (on (64)); // ~0.2 s
        });
        const float before = r.rms (8000, 9600), after = r.rms (10400, 12000);
        check (after > before * 0.9f && r.maxVoices == 1, "legato: one voice, the envelope goes on (" + std::to_string (before) + " -> " + std::to_string (after) + ")");
        const auto hz = r.crossingsHz (24000, 28800);
        check (std::abs (hz - 329.6) < 8.0, "legato: plays the new key (" + std::to_string (hz) + " Hz)");
        auto back = play (e, 0.3, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (off (64)); });
        const auto hzBack = back.crossingsHz (4800, 14400);
        check (std::abs (hzBack - 220.0) < 6.0, "mono: key up returns to the held key (" + std::to_string (hzBack) + " Hz)");
    }
    // GLIDE: the pitch slides from A3 to A4 (halfway there after a while, there in the end).
    {
        Voice1 v;
        v.p.set (v.notes, "mode", 1.0f);
        v.p.set (v.notes, "glide", 0.1f);
        Engine e;
        e.prepare (sr, block);
        build (e, v.p);
        auto r = play (e, 1.0, [] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) ev.push_back (on (57));
            if (pos == 12288) ev.push_back (on (69));
        });
        const auto early = r.crossingsHz (12288, 12288 + 2400), late = r.crossingsHz (40000, 48000);
        check (early > 230.0 && early < 420.0 && std::abs (late - 440.0) < 8.0,
               "glide: slides to the new pitch (" + std::to_string (early) + " -> " + std::to_string (late) + " Hz)");
    }
    // Sustain pedal holds a released key until the pedal comes up.
    {
        Voice1 v;
        Engine e;
        e.prepare (sr, block);
        build (e, v.p);
        auto r = play (e, 0.6, [] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) { ev.push_back (cc (64, 1.0f)); ev.push_back (on (57)); }
            if (pos == 4608) ev.push_back (off (57));
            if (pos == 19968) ev.push_back (cc (64, 0.0f));
        });
        check (r.rms (14000, 19000) > 0.05f && r.rms (24000, 28000) < 0.001f, "sustain pedal holds the note, lets go with the pedal");
    }
    // Mod wheel and RANDOM outputs move a VCA.
    {
        Patch p;
        const int n = p.add ("notes_in"), osc = p.add ("wavetable"), vca = p.add ("vca"), out = p.add ("out");
        p.connect (n, "notes", osc, "notes");
        p.connect (osc, "out", vca, "in");
        p.set (vca, "gain", 0.0f);
        p.connect (n, "wheel", vca, "param:gain", 1.0f);
        p.connect (vca, "out", out, "in");
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        auto r = play (e, 0.4, [] (int64_t pos, std::vector<MidiEvent>& ev)
        {
            if (pos == 0) ev.push_back (on (57));
            if (pos == 9728) ev.push_back (cc (1, 1.0f));
        });
        check (r.rms (2000, 9000) < 0.001f && r.rms (12000, 19000) > 0.05f, "mod wheel output opens a VCA");
    }
}

// Envelope DELAY / VELOCITY, Filter KEY TRACK.
void testEnvAndFilterExtras()
{
    {
        Voice1 v;
        v.p.set (v.env, "delay", 0.1f);
        Engine e;
        e.prepare (sr, block);
        build (e, v.p);
        auto r = play (e, 0.3, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
        check (r.rms (0, 4000) < 0.001f && r.rms (6000, 12000) > 0.05f, "envelope DELAY waits before the attack");
    }
    {
        Voice1 v;
        v.p.set (v.env, "velocity", 1.0f);
        Engine e;
        e.prepare (sr, block);
        build (e, v.p);
        auto soft = play (e, 0.2, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57, 0.25f)); });
        play (e, 0.2, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (off (57)); });
        auto loud = play (e, 0.2, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57, 1.0f)); });
        const float ratio = loud.rms (2000, 9000) / std::max (1.0e-6f, soft.rms (2000, 9000));
        check (std::abs (ratio - 4.0f) < 0.4f, "envelope VELOCITY scales the level (x" + std::to_string (ratio) + ")");
    }
    {
        Patch p;
        const int n = p.add ("notes_in"), osc = p.add ("wavetable"), f = p.add ("filter"), out = p.add ("out");
        p.connect (n, "notes", osc, "notes");
        p.connect (osc, "out", f, "in");
        p.connect (f, "out", out, "in");
        p.set (osc, "table", 1.0f);
        p.set (f, "cutoff", 300.0f);
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        auto plain = play (e, 0.3, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (84)); });
        play (e, 0.1, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (off (84)); });
        p.set (f, "keytrack", 1.0f);
        build (e, p);
        auto tracked = play (e, 0.3, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (84)); });
        check (tracked.rms (4000, 12000) > plain.rms (4000, 12000) * 2.0f, "filter KEY TRACK opens the cutoff up the keyboard");
    }
}

// Every LFO shape stays in -1..1 (and moves); SYNC follows the tempo.
void testLfoShapes()
{
    const auto* kind = findKind ("lfo");
    const int numShapes = (int) kind->params[(size_t) kind->paramIndex ("shape")].choices.size();
    check (numShapes == 30, "LFO has ilanaSynth's 30 shapes");
    std::string bad;
    for (int shape = 0; shape < numShapes; ++shape)
    {
        Patch p;
        const int n = p.add ("notes_in"), osc = p.add ("wavetable"), vca = p.add ("vca"), l = p.add ("lfo"), out = p.add ("out");
        p.connect (n, "notes", osc, "notes");
        p.connect (osc, "out", vca, "in");
        p.connect (vca, "out", out, "in");
        p.set (vca, "gain", 0.5f);
        p.connect (l, "out", vca, "param:gain", 0.5f);
        p.set (l, "shape", (float) shape);
        p.set (l, "rate", 8.0f);
        if (shape == 6) p.find (l)->data = "draw:" + std::string ("1,-1,1,-1");
        Engine e;
        e.prepare (sr, block);
        build (e, p);
        auto r = play (e, 0.5, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
        if (! r.finite() || r.peak() > 1.5f) bad += " " + std::to_string (shape);
    }
    check (bad.empty(), "every LFO shape stays bounded:" + (bad.empty() ? std::string (" all") : bad));
    // SYNC 1/4 at 120 BPM = 2 Hz on a VCA: about 2 square pulses a second.
    Patch p;
    const int n = p.add ("notes_in"), osc = p.add ("wavetable"), vca = p.add ("vca"), l = p.add ("lfo"), out = p.add ("out");
    p.connect (n, "notes", osc, "notes");
    p.connect (osc, "out", vca, "in");
    p.connect (vca, "out", out, "in");
    p.set (vca, "gain", 0.5f);
    p.connect (l, "out", vca, "param:gain", 0.5f);
    p.set (l, "shape", 4.0f);
    p.set (l, "sync", 1.0f);
    p.set (l, "div", 2.0f);
    p.set (l, "retrig", 0.0f);
    Engine e;
    e.prepare (sr, block);
    e.setTransport (120.0, 0.0, false);
    build (e, p);
    auto r = play (e, 2.0, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
    int edges = 0;
    bool loud = false;
    for (size_t i = 0; i + 480 < r.l.size(); i += 480)
    {
        const bool nowLoud = r.rms (i, i + 480) > 0.05f;
        if (nowLoud && ! loud) ++edges;
        loud = nowLoud;
    }
    check (edges >= 3 && edges <= 5, "LFO SYNC 1/4 at 120 BPM pulses twice a second (" + std::to_string (edges) + " in 2 s)");
}

// The Sub and Noise boxes play; the full Wavetable's unison, tuning, chord,
// built-in and spectral tables.
void testOscParts()
{
    for (const char* kind : { "sub", "noise" })
    {
        Voice1 v (kind);
        Engine e;
        e.prepare (sr, block);
        check (build (e, v.p), std::string (kind) + " box builds");
        auto r = play (e, 1.0, [] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (57)); });
        check (r.finite() && r.rms (4000, 14000) > 0.02f, std::string (kind) + " box sounds");
        if (std::string (kind) == "sub")
        {
            const auto hz = r.crossingsHz (4800, 43200);
            check (std::abs (hz - 110.0) < 2.0, "sub plays an octave down (" + std::to_string (hz) + " Hz)");
        }
    }
    auto render = [] (const std::function<void (Patch&, int)>& setup, int note = 57)
    {
        Voice1 v;
        setup (v.p, v.osc);
        Engine e;
        e.prepare (sr, block);
        build (e, v.p);
        return play (e, 0.4, [note] (int64_t pos, std::vector<MidiEvent>& ev) { if (pos == 0) ev.push_back (on (note)); });
    };
    auto wide = render ([] (Patch& p, int o) { p.set (o, "unison", 16.0f); p.set (o, "detune", 40.0f); p.set (o, "uni_mode", 1.0f); });
    check (wide.finite() && wide.peak() < 2.0f && wide.rms (4800, 19000) > 0.05f, "wavetable: 16 unison voices (Hypersaw) play, bounded");
    double sideL = 0, sideR = 0;
    for (size_t i = 4800; i < 19000; ++i) { sideL += wide.l[i] * wide.l[i]; sideR += (wide.l[i] - wide.r[i]) * (wide.l[i] - wide.r[i]); }
    check (sideR > sideL * 0.05, "wavetable: SPREAD makes the unison stereo");
    auto ratio = render ([] (Patch& p, int o) { p.set (o, "tune", 1.0f); p.set (o, "ratio", 2.0f); });
    check (std::abs (ratio.crossingsHz (4800, 19000) - 440.0) < 8.0, "wavetable: RATIO 2 plays an octave up");
    auto fixed = render ([] (Patch& p, int o) { p.set (o, "tune", 2.0f); p.set (o, "fixed_hz", 300.0f); });
    check (std::abs (fixed.crossingsHz (4800, 19000) - 300.0) < 6.0, "wavetable: FIXED 300 Hz ignores the key");
    auto builtIn = render ([] (Patch& p, int o) { p.set (o, "table", (float) (Tables::numFactory() + 3)); });
    check (Tables::count() > Tables::numFactory() && builtIn.rms (4800, 19000) > 0.02f, "wavetable: a built-in pack table plays");
    Tables::setSpectralSynchronous (true);
    auto plain = render ([] (Patch& p, int o) { p.set (o, "table", 1.0f); });
    auto warped = render ([] (Patch& p, int o) { p.set (o, "table", 1.0f); p.set (o, "spectral", 2.0f); p.set (o, "spectral_amt", 0.8f); });
    Tables::setSpectralSynchronous (false);
    double diff = 0;
    for (size_t i = 4800; i < 19000; ++i) diff += std::abs (plain.l[i] - warped.l[i]);
    check (warped.finite() && diff > 50.0, "wavetable: a spectral warp changes the wave");
    // A box's own table (a patch table, as the import embeds it).
    WavetableDoc doc = WavetableDoc::sine();
    juce::MemoryOutputStream xml;
    doc.toValueTree().createXml()->writeTo (xml);
    const std::string data = "doc:" + juce::Base64::toBase64 (xml.getData(), xml.getDataSize()).toStdString();
    check (Tables::fromData (data) != nullptr, "wavetable: a patch table from the box's data builds");
}

int main (int argc, char** argv)
{
    // --kinds: every non-FX box's ports and knobs, one line each (for the import's mapping).
    // --render-import <dir>: for each preset in <dir>/index.csv (ilanaPresetRender
    // with ILANA_RENDER_FILES=content/user-presets), the imported patch's
    // note.wav and chord.wav as <dir>/<index>/module_note.wav, module_chord.wav,
    // the same phrases, for an A/B in dB (tools/import_ab.py).
    if (argc > 2 && std::string (argv[1]) == "--render-import")
    {
        const juce::File dir (argv[2]);
        juce::StringArray rows;
        rows.addLines (dir.getChildFile ("index.csv").loadFileAsString());
        const auto presets = std::getenv ("ILM_PRESET_DIR") != nullptr ? juce::File (std::getenv ("ILM_PRESET_DIR"))
                                                                      : juce::File (__FILE__).getParentDirectory().getChildFile ("../../../content/user-presets");
        for (int row = 1; row < rows.size(); ++row)
        {
            juce::StringArray cols;
            cols.addTokens (rows[row], ",", "\"");
            if (cols.size() < 4) continue;
            const auto index = cols[0].getIntValue();
            const auto name = cols[1].unquoted();
            const int home = cols[3].getIntValue();
            const auto r = importIlanaPreset (presets.getChildFile (name + ".ilanapreset"));
            if (! r.ok) { std::printf ("%s: %s\n", name.toRawUTF8(), r.error.c_str()); continue; }
            struct Ev { double t; int note; bool on; float vel; };
            auto renderTo = [&] (const std::vector<Ev>& evs, const char* file)
            {
                Engine e; e.prepare (sr, block); build (e, r.patch);
                auto out = play (e, 3.5, [&] (int64_t pos, std::vector<MidiEvent>& ev)
                {
                    for (auto& x : evs)
                    {
                        const auto at = (int64_t) std::llround (x.t * sr);
                        if (at >= pos && at < pos + block)
                            ev.push_back (x.on ? on (x.note, x.vel, (int) (at - pos)) : off (x.note, (int) (at - pos)));
                    }
                });
                juce::AudioBuffer<float> buf (2, (int) out.l.size());
                buf.copyFrom (0, 0, out.l.data(), (int) out.l.size());
                buf.copyFrom (1, 0, out.r.data(), (int) out.r.size());
                const auto f = dir.getChildFile (juce::String (index)).getChildFile (file);
                f.deleteFile();
                juce::WavAudioFormat wav;
                if (auto stream = std::unique_ptr<juce::OutputStream> (f.createOutputStream().release()))
                    if (auto* w = wav.createWriterFor (stream.get(), sr, 2, 24, {}, 0))
                    {
                        stream.release();
                        std::unique_ptr<juce::AudioFormatWriter> writer (w);
                        writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
                    }
            };
            renderTo ({ { 0.0, home, true, 100 / 127.0f }, { 2.0, home, false, 0 } }, "module_note.wav");
            std::vector<Ev> chord;
            for (int k : { 0, 4, 7, 12 }) { chord.push_back ({ 0.0, home + k, true, 90 / 127.0f }); chord.push_back ({ 2.0, home + k, false, 0 }); }
            renderTo (chord, "module_chord.wav");
            std::vector<Ev> line;
            const int steps[] { 0, 3, 5, 7, 10, 7, 5, 3 };
            for (int k = 0; k < 8; ++k) { line.push_back ({ k * 0.25, home + steps[k], true, 100 / 127.0f }); line.push_back ({ k * 0.25 + 0.2, home + steps[k], false, 0 }); }
            renderTo (line, "module_line.wav");
            std::printf ("%d %s\n", index, name.toRawUTF8());
        }
        return 0;
    }
    if (argc > 1 && std::string (argv[1]) == "--kinds")
    {
        for (auto& k : catalog())
        {
            if (k.fxType != 0) continue;
            std::printf ("%s [%s] in:", k.id.c_str(), k.name.c_str());
            for (auto& q : k.inputs) std::printf (" %s", q.id.c_str());
            std::printf (" out:");
            for (auto& q : k.outputs) std::printf (" %s", q.id.c_str());
            std::printf ("\n  params:");
            for (auto& q : k.params) std::printf (" %s(%g..%g%s)", q.id.c_str(), q.min, q.max, q.kind == ParamKind::Continuous ? "" : "c");
            std::printf ("\n");
        }
        return 0;
    }
    if (const char* only = std::getenv ("ILM_ONLY"); only != nullptr && std::string (only) == "import")
    {
        testImportIlana();
        std::printf ("\n%d checks, %d failed\n", checks, failures);
        return failures == 0 ? 0 : 1;
    }
    if (const char* only = std::getenv ("ILM_ONLY"); only != nullptr && std::string (only) == "hunt")
    {
        runBugHuntTests();
        std::printf ("\n%d checks, %d failed\n", checks, failures);
        return failures == 0 ? 0 : 1;
    }
    if (const char* only = std::getenv ("ILM_ONLY"); only != nullptr && std::string (only) == "capture")
    {
        testCapture();
        testThrow();
        testScenes();
        testMutate();
        testCableTools();
        testModalEngineSplit();
        std::printf ("\n%d checks, %d failed\n", checks, failures);
        return failures == 0 ? 0 : 1;
    }
    if (const char* only = std::getenv ("ILM_ONLY"); only != nullptr && std::string (only) == "voices")
    {
        testStealing();
        testSilentVoicesEnd();
        std::printf ("\n%d checks, %d failed\n", checks, failures);
        return failures == 0 ? 0 : 1;
    }
    if (const char* only = std::getenv ("ILM_ONLY"); only != nullptr && std::string (only) == "split")
    {
        Tables::setSpectralSynchronous (true);
        testSplitBlocks();
        testModSplits();
        std::printf ("\n%d checks, %d failed\n", checks, failures);
        return failures == 0 ? 0 : 1;
    }
    testCatalog();
    runBugHuntTests();
    testJson();
    testBadPatches();
    testDayOne();
    testSumming();
    testOnceFollowsNewest();
    testReduce();
    testEdits();
    testFeedback();
    testStealing();
    testSilentVoicesEnd();
    testPerNoteSwitch();
    testFxBoxes();
    testFxBoxMemory();
    testFm();
    testMseg();
    testSequencer();
    testBuses();
    testMacros();
    testToolbox();
    testEuclidAndSplit();
    testArpRelease();
    testSprayRelease();
    testWestAndBody();
    testCapture();
    testThrow();
    testScenes();
    testMutate();
    testCableTools();
    testPhysical();
    testModalEngineSplit();
    testSamples();
    testGroupLibrary();
    testMeters();
    testCeiling();
    testSilenceSleep();
    testDx7();
    testVoiceSettings();
    testEnvAndFilterExtras();
    testLfoShapes();
    testOscParts();
    testImportIlana();
    testSplitBlocks();
    testModSplits();
    benchCpu();
    std::printf ("\n%d checks, %d failed\n%s\n", checks, failures, failures == 0 ? "ALL ENGINE TESTS PASSED" : "ENGINE TESTS FAILED");
    return failures == 0 ? 0 : 1;
}
