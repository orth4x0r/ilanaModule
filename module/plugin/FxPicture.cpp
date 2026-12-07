#include "FxPicture.h"

#include "gui/FxDisplays.h"

#include <map>

namespace ilm
{
namespace
{
// The box's knobs as stand-alone parameters (ranges, choices) for the
// picture to read. No meters yet: the picture shows the settings.
struct BoxFxHost final : FxDisplayHost
{
    explicit BoxFxHost (const KindDef& kind)
    {
        for (auto& p : kind.params)
        {
            const juce::ParameterID pid { juce::String (p.id), 1 };
            std::unique_ptr<juce::RangedAudioParameter> param;
            if (p.kind == ParamKind::Choice)
            {
                juce::StringArray names;
                for (auto& c : p.choices) names.add (c);
                param = std::make_unique<juce::AudioParameterChoice> (pid, p.name, names, (int) (p.def - p.min));
            }
            else if (p.kind == ParamKind::Toggle)
                param = std::make_unique<juce::AudioParameterBool> (pid, p.name, p.def > 0.5f);
            else
                param = std::make_unique<juce::AudioParameterFloat> (pid, p.name, juce::NormalisableRange<float> (p.min, p.max, 0.0f, p.skew), p.def);
            auto value = std::make_unique<std::atomic<float>> (p.def);
            params[p.id] = std::move (param);
            values[p.id] = std::move (value);
        }
    }

    void set (const std::string& id, float v)
    {
        const auto it = values.find (id);
        if (it == values.end()) return;
        it->second->store (v);
        auto& param = *params[id];
        param.setValue (param.convertTo0to1 (v));
    }

    juce::RangedAudioParameter* parameter (const juce::String& id) override
    {
        const auto it = params.find (id.toStdString());
        return it != params.end() ? it->second.get() : nullptr;
    }
    const std::atomic<float>* rawValue (const juce::String& id) override
    {
        const auto it = values.find (id.toStdString());
        return it != values.end() ? it->second.get() : nullptr;
    }
    double bpm() const override { return 120.0; }
    float outputPeak() const override { return 0.0f; }
    float compGainReduction (int) const override { return 1.0f; }
    float limiterGainReduction (int) const override { return 1.0f; }
    float ottBandGain (int, int) const override { return 1.0f; }
    float vocoderBandLevel (int, int) const override { return 0.0f; }
    void freezeBands (std::array<float, SpectralFreeze::numBands>& out, int) const override { out.fill (0.0f); }

    std::map<std::string, std::unique_ptr<juce::RangedAudioParameter>> params;
    std::map<std::string, std::unique_ptr<std::atomic<float>>> values;
};

class BoxFxPicture final : public FxPicture
{
public:
    BoxFxPicture (const KindDef& kind, juce::Colour tint) : host (kind), display (host)
    {
        display.setType (kind.fxType, tint);
        display.setInterceptsMouseClicks (false, false); // (the FILTER graph's drag is the rack's; the box has knobs)
    }
    juce::Component& component() override { return display; }
    void set (const std::string& id, float v) override { host.set (id, v); display.repaint(); }

private:
    BoxFxHost host;
    FxDisplay display;
};
} // namespace

std::unique_ptr<FxPicture> makeFxPicture (const KindDef& kind, juce::Colour tint)
{
    if (kind.fxType <= 0 || ! FxDisplay::hasDisplay (kind.fxType)) return nullptr;
    return std::make_unique<BoxFxPicture> (kind, tint);
}
} // namespace ilm
