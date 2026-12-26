#pragma once

#include <juce_graphics/juce_graphics.h>

#include "IlanaLookAndFeel.h"

// A preset category's colour in a browser: its dot in the groups and beside each preset (both synths' browsers).
namespace PresetColours
{
inline juce::Colour of (const juce::String& category)
{
    static const std::pair<const char*, juce::uint32> colours[] {
        { "Bass", 0xffff5a4a }, { "Lead", 0xff5b8cff }, { "Brass", 0xffe0a040 }, { "Wind", 0xff58b8d0 }, { "Pluck", 0xfff2c83d },
        { "Pad", 0xffb46bff }, { "Keys", 0xff8fcf4f }, { "Chords", 0xff3ecf9a }, { "Arp", 0xffff5fa2 }, { "Drone", 0xff5fe0b8 },
        { "Drums", 0xffb8bec8 }, { "FX", 0xffd99058 }, { "Generative", 0xff45a8e8 },
    };
    for (const auto& [name, argb] : colours)
        if (category == name)
            return juce::Colour (argb);
    return IlanaTheme::Ui::text3;
}
} // namespace PresetColours
