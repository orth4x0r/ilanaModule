// ilanaModule: an effect box's picture is ilanaSynth's own FX picture
// (gui/FxDisplays.h), reading the box's knobs through an FxDisplayHost.
#pragma once

#include "Catalog.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace ilm
{
class FxPicture
{
public:
    virtual ~FxPicture() = default;
    virtual juce::Component& component() = 0;
    // A knob's value changed (the box's own value, in the knob's units).
    virtual void set (const std::string& paramId, float value) = 0;
};

// Null when ilanaSynth draws no picture for this effect.
// meter: the box's live readings (Meter:: in Module.h), for the picture's meters.
std::unique_ptr<FxPicture> makeFxPicture (const KindDef& kind, juce::Colour tint, std::function<float (int)> meter = {});
} // namespace ilm
