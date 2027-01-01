// ilanaModule: every ilanaSynth effect as a box. Each box runs ilanaSynth's
// own FxEngine (src/processor/FxEngine.*) through an FxHost of its own: the
// engine reads the box's knobs where the synth would read its parameters, so
// an effect sounds as it does in the synth's rack. The knob list comes from
// ilanaSynth's parameter layout (FxKinds.inc, written by
// module/tools/FxCatalogGen.cpp).
#include "Module.h"

#include "PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace ilm
{
namespace
{
using Processor = IlanaSynthAudioProcessor;
using ProcessorParams::ParamRef;

struct FxParamSpec
{
    const char* id;
    const char* name;
    float min, max, def, skew;
    ParamKind kind;
    const char* unit;
    std::vector<const char*> choices;
};

struct FxKindSpec
{
    int type;
    const char* id;
    const char* name;
    const char* group;
    std::vector<FxParamSpec> params;
};

const std::vector<FxKindSpec>& fxSpecs()
{
    static const std::vector<FxKindSpec> specs {
#include "FxKinds.inc"
    };
    return specs;
}

// The rack turns these on when an effect is put in a slot (assignFxSlot): a
// box starts on too.
bool startsOn (const char* id)
{
    for (const char* on : { "fx_drive_on", "fx_crush_on", "fx_comb_on", "fx_phaser_on", "fx_chorus_on", "fx_delay_on",
                            "fx_smear_on", "fx_reverb_on" })
        if (std::strcmp (id, on) == 0)
            return true;
    return false;
}

// TUNED FX (identity feature 4): the knobs that follow the newest note when
// TRACK is on. Hz knobs play the note (times 2^(OFFSET/12)); ms knobs take
// its period, so a delay or a feedback line rings at the note's pitch.
struct TrackSpec { const char* kind; std::vector<const char*> hz, ms; };
const std::vector<TrackSpec>& trackSpecs()
{
    static const std::vector<TrackSpec> specs {
        { "fx_comb", { "fx_comb_freq" }, {} },
        { "fx_delay", {}, { "fx_delay_time", "fx_delay_time_r" } },
        { "fx_feedback", {}, { "fx_feedback_delay" } },
        { "fx_ring_mod", { "fx_ring_freq" }, {} },
        { "fx_eq", { "fx_eq_mid_freq" }, {} },
        { "fx_filter", { "fx_filter_cutoff" }, {} },
    };
    return specs;
}
const NoteInfo* trackNote (const ProcessArgs& a, int port)
{
    if (port >= 0 && a.connected[port] && a.notesIn[port] != nullptr) return a.notesIn[port];
    return a.voiceNote;
}
const TrackSpec* trackSpecFor (const char* kind)
{
    for (const auto& t : trackSpecs())
        if (std::strcmp (t.kind, kind) == 0) return &t;
    return nullptr;
}

// One kind's knobs by ID, shared by its boxes (ParamRef caches point here).
struct KindParams
{
    explicit KindParams (const FxKindSpec& spec)
    {
        entries.resize (spec.params.size());
        for (size_t i = 0; i < spec.params.size(); ++i)
        {
            auto& e = entries[i];
            e.id = spec.params[i].id;
            e.index = (int) i;
            e.discrete = spec.params[i].kind != ParamKind::Continuous;
            e.fallback = spec.params[i].def;
            byId.emplace (spec.params[i].id, (int) i);
        }
    }
    const ProcessorParams::ParamCacheEntry* find (const char* id) const
    {
        const auto it = byId.find (id);
        return it != byId.end() ? &entries[(size_t) it->second] : nullptr;
    }
    std::vector<ProcessorParams::ParamCacheEntry> entries;
    std::unordered_map<std::string, int> byId;
};

class FxBox final : public Module
{
public:
    FxBox (const FxKindSpec& specToUse, const KindParams& paramsToUse)
        : spec (specToUse), params (paramsToUse)
    {
        values.resize (spec.params.size());
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = spec.params[i].def;
        if (! values.empty()) algorithm = values[0];
        for (int step = 0; step < 16; ++step)
        {
            tapIds[(size_t) step] = "fx_taps_step" + juce::String (step + 1);
            gateIds[(size_t) step] = "fx_gate_step" + juce::String (step + 1);
        }
        dry.setSize (2, maxChunk);
        dry.clear();
        engine = std::make_unique<Processor::FxEngine> (host);
        tracked.assign (spec.params.size(), 0);
        trackedNow.assign (spec.params.size(), 0.0f);
        trackable = trackSpecFor (spec.id) != nullptr; // only those kinds have the TRACK knobs
        if (const auto* t = trackSpecFor (spec.id))
            for (size_t i = 0; i < spec.params.size(); ++i)
            {
                for (const auto* id : t->hz) if (std::strcmp (id, spec.params[i].id) == 0) tracked[i] = 1;
                for (const auto* id : t->ms) if (std::strcmp (id, spec.params[i].id) == 0) tracked[i] = 2;
            }
    }

    void prepare (double sr) override
    {
        sampleRate = sr;
        engine->prepare (sr, maxChunk, maxChunk);
        warmAlgorithm (algorithm);
    }
    void reset() override { engine->reset(); sleep = {}; }
    void warm (const float* p) override
    {
        // (Never `values`: the audio thread is reading and writing those.)
        if (! spec.params.empty()) warmAlgorithm (algorithm = p[0]);
    }

    void process (const ProcessArgs& a) override
    {
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = a.param ((int) i);
        // TRACK: the tracked knobs follow the newest note (OFFSET in semitones).
        trackHz = 0.0;
        if (const int track = (int) spec.params.size(); trackable && a.param (track) > 0.5f)
            if (const auto* note = trackNote (a, 1); note != nullptr && note->note >= 0 && note->hz > 0.0)
            {
                trackHz = note->hz * std::exp2 ((double) a.param (track + 1) / 12.0);
                for (size_t i = 0; i < values.size(); ++i)
                    if (tracked[i] != 0)
                    {
                        const double v = tracked[i] == 1 ? trackHz : 1000.0 / trackHz;
                        values[i] = (float) std::clamp (v, (double) spec.params[i].min, (double) spec.params[i].max);
                    }
            }
        glideTracked (a);
        // The patch's clock, as the synth's processor gives its effects the host's.
        bpm.store (a.bpm, std::memory_order_relaxed);
        ppq.store (a.beat, std::memory_order_relaxed);
        playing.store (a.playing, std::memory_order_relaxed);
        float* out[2] { a.audioOut[0][0], a.audioOut[0][1] };
        std::copy_n (a.audioIn[0][0], a.n, out[0]);
        std::copy_n (a.audioIn[0][1], a.n, out[1]);
        const float decay = std::exp (-(float) a.n / (0.15f * (float) sampleRate));
        float inPeak = 0.0f;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < a.n; ++i) inPeak = std::max (inPeak, std::abs (out[c][i]));
        juce::AudioBuffer<float> buffer (out, 2, a.n);
        if (sleep.skips (inPeak))
        {
            buffer.clear();
            inMeter.store (0.0f, std::memory_order_relaxed);
            outMeter.store (0.0f, std::memory_order_relaxed);
            return;
        }
        engine->processSlot (spec.type, buffer);
        const float outPeak = std::max (buffer.getMagnitude (0, 0, a.n), buffer.getMagnitude (1, 0, a.n));
        sleep.ran (outPeak, a.n, sampleRate);
        inMeter.store (std::max (inMeter.load (std::memory_order_relaxed) * decay, inPeak), std::memory_order_relaxed);
        outMeter.store (std::max (outMeter.load (std::memory_order_relaxed) * decay, outPeak), std::memory_order_relaxed);
    }

    float meter (int index) const override
    {
        if (index == Meter::input) return inMeter.load (std::memory_order_relaxed);
        if (index == Meter::output) return outMeter.load (std::memory_order_relaxed);
        if (index == Meter::compressor) return engine->compressorGain();
        if (index == Meter::limiter) return engine->limiterGain();
        if (index >= Meter::ott && index < Meter::ott + 3) return engine->ottGain (index - Meter::ott);
        if (index >= Meter::vocoder && index < Meter::freeze)
            return engine->vocoderBand (index - Meter::vocoder);
        if (index >= Meter::freeze && index < Meter::freeze + SpectralFreeze::numBands)
        {
            std::array<float, SpectralFreeze::numBands> bands {};
            engine->freezeBandLevels (bands);
            return bands[(size_t) (index - Meter::freeze)];
        }
        return 0.0f;
    }

private:
    struct Host final : Processor::FxHost
    {
        explicit Host (FxBox& b)
            : FxHost (b.sampleRate, b.bpm, b.ppq, b.playing, b.random, b.dry, b.drySamples, b.chunkStart, b.tapIds, b.gateIds,
                      b.euclidStep),
              box (b)
        {
        }
        float getParam (const char* id) const override
        {
            const auto* e = box.params.find (id);
            return e != nullptr ? box.read (*e) : 0.0f;
        }
        float getParam (const ParamRef& ref) const override
        {
            auto* e = ref.entry.load (std::memory_order_relaxed);
            if (e == nullptr)
            {
                e = box.params.find (ref.toRawUTF8());
                if (e == nullptr)
                    return 0.0f;
                ref.entry.store (e, std::memory_order_relaxed);
            }
            return box.read (*e);
        }
        // (A knob that moved glides over the step: FxEngine::runWithKnobs.)
        bool isContinuous (const char* id) const override
        {
            const auto* e = box.params.find (id);
            return e != nullptr && ! e->discrete;
        }
        float getFxMod (Mod::Destination, float) const override { return 0.0f; } // cables move the knobs themselves
        EqSettings getEqSettings() const override
        {
            EqSettings s;
            s.lowFreq = getParam ("fx_eq_low_freq");
            s.lowGain = getParam ("fx_eq_low_gain");
            s.midFreq = getParam ("fx_eq_mid_freq");
            s.midGain = getParam ("fx_eq_mid_gain");
            s.midQ = getParam ("fx_eq_mid_q");
            s.highFreq = getParam ("fx_eq_high_freq");
            s.highGain = getParam ("fx_eq_high_gain");
            return s;
        }
        FxBox& box;
    };

    float read (const ProcessorParams::ParamCacheEntry& e) const
    {
        const auto v = values[(size_t) e.index];
        if (! std::isfinite (v))
            return e.fallback;
        return e.discrete ? std::round (v) : v;
    }

    // Airwindows algorithms are made ahead of their use, off the audio thread.
    void warmAlgorithm (float choice)
    {
        if (const auto category = airwindows::categoryForFxType (spec.type); category >= 0 && ! values.empty())
            engine->preloadAirwindowsCategory (category, (int) std::round (choice));
    }

    const FxKindSpec& spec;
    const KindParams& params;
    std::vector<float> values;        // audio thread
    float algorithm = 0.0f;           // message thread: the last one warmed
    // TRACK turned under a sound: its knobs glide to the note, or back, over some 10 ms (a new
    // note still tunes them at once). A delay that jumps plays its jump again on every repeat.
    void glideTracked (const ProcessArgs& a)
    {
        if (! trackable)
            return;
        const int on = trackHz > 0.0 ? 1 : 0;
        if (trackWas >= 0 && on != trackWas)
            trackGlide = (int) (0.06 * sampleRate);
        trackWas = on;
        const float share = trackGlide > 0 ? 1.0f - std::exp (-(float) a.n / (float) (0.01 * sampleRate)) : 1.0f;
        trackGlide = std::max (0, trackGlide - a.n);
        for (size_t i = 0; i < values.size(); ++i)
            if (tracked[i] != 0)
            {
                trackedNow[i] += (values[i] - trackedNow[i]) * (trackGlide > 0 ? share : 1.0f);
                values[i] = trackedNow[i];
            }
    }

    std::vector<float> trackedNow; // per knob: the value in use
    int trackWas = -1, trackGlide = 0;
    std::vector<int> tracked; // per knob: 0 no, 1 Hz, 2 ms (TUNED FX)
    bool trackable = false;
    double trackHz = 0.0;

    // What the engine shares with a processor, the box's own.
    double sampleRate = 48000.0;
    SilenceSleep sleep;
    std::atomic<double> bpm { 120.0 }, ppq { 0.0 };
    std::atomic<bool> playing { false };
    juce::Random random;
    juce::AudioBuffer<float> dry;
    int drySamples = 0, chunkStart = 0;
    std::array<ParamRef, 16> tapIds, gateIds;
    std::atomic<int> euclidStep { -1 };

    std::atomic<float> inMeter { 0.0f }, outMeter { 0.0f };
    Host host { *this };
    std::unique_ptr<Processor::FxEngine> engine;
};
} // namespace

void addFxKinds (std::vector<KindDef>& c)
{
    static std::vector<std::unique_ptr<KindParams>> kindParams;
    if (kindParams.empty())
        for (const auto& spec : fxSpecs())
            kindParams.push_back (std::make_unique<KindParams> (spec));

    const PortDef audioIn { "in", "In", PortType::Audio }, audioOut { "out", "Out", PortType::Audio };
    for (size_t s = 0; s < fxSpecs().size(); ++s)
    {
        const auto& spec = fxSpecs()[s];
        KindDef k;
        k.id = spec.id;
        k.name = spec.name;
        k.category = "Effects";
        k.fxType = spec.type;
        k.group = juce::String (spec.group).toUpperCase().toStdString();
        k.inputs = { audioIn };
        k.outputs = { audioOut };
        for (const auto& p : spec.params)
        {
            ParamDef d;
            d.id = p.id;
            d.name = p.name;
            d.min = p.min;
            d.max = p.max;
            d.def = startsOn (p.id) ? 1.0f : p.def;
            d.skew = p.skew;
            d.kind = p.kind;
            d.unit = p.unit;
            for (const auto* choice : p.choices)
                d.choices.emplace_back (choice);
            k.params.push_back (std::move (d));
        }
        if (trackSpecFor (spec.id) != nullptr)
        {
            // TUNED FX: a Notes input and TRACK / OFFSET, after the effect's own knobs.
            k.inputs.push_back ({ "notes", "Notes", PortType::Notes });
            ParamDef track;
            track.id = "track"; track.name = "Track Notes"; track.min = 0; track.max = 1; track.def = 0;
            track.kind = ParamKind::Choice; track.choices = { "Off", "On" };
            ParamDef offset;
            offset.id = "track_offset"; offset.name = "Track Offset"; offset.min = -48; offset.max = 48; offset.def = 0; offset.unit = "st";
            k.params.push_back (track);
            k.params.push_back (offset);
        }
        k.runMode = RunMode::OnceDefault;
        const auto* kp = kindParams[s].get();
        k.create = [&spec, kp] { return std::make_unique<FxBox> (spec, *kp); };
        c.push_back (std::move (k));
    }
}
} // namespace ilm
