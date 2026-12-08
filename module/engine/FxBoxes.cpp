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
        for (int step = 0; step < 16; ++step)
        {
            tapIds[(size_t) step] = "fx_taps_step" + juce::String (step + 1);
            gateIds[(size_t) step] = "fx_gate_step" + juce::String (step + 1);
        }
        dry.setSize (2, maxChunk);
        dry.clear();
        engine = std::make_unique<Processor::FxEngine> (host);
    }

    void prepare (double sr) override
    {
        sampleRate = sr;
        engine->prepare (sr, maxChunk, maxChunk);
        warmAlgorithm();
    }
    void reset() override { engine->reset(); }
    void warm (const float* p) override
    {
        std::copy_n (p, values.size(), values.begin());
        warmAlgorithm();
    }

    void process (const ProcessArgs& a) override
    {
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = a.param ((int) i);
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
        engine->processSlot (spec.type, buffer);
        const float outPeak = std::max (buffer.getMagnitude (0, 0, a.n), buffer.getMagnitude (1, 0, a.n));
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
    void warmAlgorithm()
    {
        if (const auto category = airwindows::categoryForFxType (spec.type); category >= 0 && ! values.empty())
            engine->preloadAirwindowsCategory (category, (int) std::round (values[0]));
    }

    const FxKindSpec& spec;
    const KindParams& params;
    std::vector<float> values;

    // What the engine shares with a processor, the box's own.
    double sampleRate = 48000.0;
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
        k.runMode = RunMode::OnceDefault;
        const auto* kp = kindParams[s].get();
        k.create = [&spec, kp] { return std::make_unique<FxBox> (spec, *kp); };
        c.push_back (std::move (k));
    }
}
} // namespace ilm
