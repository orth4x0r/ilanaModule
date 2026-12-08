// ilanaModule: pins and cables coloured by what they carry (after Unreal's
// Blueprints, ilana 2026-12-07): audio warm white, notes green, modulation
// blue. A pin is filled when a cable is plugged in, a ring when it is free;
// notes pins are Blueprint's exec arrows.
#pragma once

#include "Catalog.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace ilm::PinStyle
{
inline juce::Colour colour (PortType t)
{
    switch (t)
    {
        case PortType::Notes: return juce::Colour (0xff9be15d);
        case PortType::Mod:   return juce::Colour (0xff9aa7ff);
        case PortType::Phase: return juce::Colour (0xffffc857); // yellow: a wavetable phase
        case PortType::Table: return juce::Colour (0xffe07bd6); // pink: a wavetable
        default:              return juce::Colour (0xfff1e4cf);
    }
}

inline void paint (juce::Graphics& g, juce::Point<float> c, PortType t, bool connected, juce::Colour background)
{
    const auto col = colour (t);
    if (t == PortType::Notes)
    {
        // The exec arrow: a pentagon pointing right.
        juce::Path p;
        p.startNewSubPath (c.x - 6.0f, c.y - 6.0f);
        p.lineTo (c.x + 1.0f, c.y - 6.0f);
        p.lineTo (c.x + 7.0f, c.y);
        p.lineTo (c.x + 1.0f, c.y + 6.0f);
        p.lineTo (c.x - 6.0f, c.y + 6.0f);
        p.closeSubPath();
        g.setColour (background);
        g.fillPath (p);
        g.setColour (col);
        if (connected) g.fillPath (p);
        else g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::mitered));
        return;
    }
    const auto ring = juce::Rectangle<float> (11.0f, 11.0f).withCentre (c);
    g.setColour (background);
    g.fillEllipse (ring.expanded (1.0f));
    g.setColour (col);
    g.drawEllipse (ring, 2.2f);
    if (connected) g.fillEllipse (ring.reduced (2.6f));
}
} // namespace ilm::PinStyle
