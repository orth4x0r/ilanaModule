#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "IlanaLookAndFeel.h"
#include "WindowParts.h"

// The preset browser's right side: what the preset is, a picture of its oscillators, what it runs through, its
// macros and its tags (ilana 2026-12-26, ui-rethink-windows-2026-12-26/1-preset-picker.png).
namespace PresetDetails
{
inline constexpr int inset = 8, right = Space::s12;      // the text's edges (the picture goes from edge to edge)
inline constexpr int nameTop = 40, pictureTop = 88, pictureHeight = 128; // off-grid

struct Facts
{
    juce::String name, category, author, bank, alsoIn, comment;
    juce::Colour colour;
    juce::StringArray tags, macros;
    bool loaded = false; // (its patch is the one playing: it can be read)
};

// One oscillator's sound as a line across `area`: its table's frame, its sample, or its engine's own sign.
inline void paintOscillator (juce::Graphics& g, const IlanaSynthAudioProcessor& processor, int osc, juce::Rectangle<float> area, juce::Colour colour)
{
    const juce::String prefix (OscillatorIds::prefixes[(size_t) osc]);
    const auto read = [&] (const char* id) { const auto* raw = processor.apvts.getRawParameterValue (prefix + id); return raw != nullptr ? raw->load() : 0.0f; };
    const auto mode = (int) read ("_mode");
    constexpr int points = 160;
    std::vector<float> line ((size_t) points + 1, 0.0f);

    if (OscMode::playsWavetable (mode))
    {
        if (const auto* table = processor.getWavetable ((int) read ("_table")); table != nullptr && table->getNumFrames() > 0)
        {
            const auto frame = juce::jlimit (0, table->getNumFrames() - 1, juce::roundToInt (read ("_frame") * (float) (table->getNumFrames() - 1)));
            const auto* data = table->getFrameData (0, frame);
            for (int i = 0; i <= points; ++i)
                line[(size_t) i] = data[juce::jmin (Wavetable::frameSize - 1, i * Wavetable::frameSize / points)];
        }
    }
    else if (const auto* sample = mode == OscMode::sample || mode == OscMode::granular ? processor.getSampleForOsc (osc) : nullptr;
             sample != nullptr && sample->buffer.getNumSamples() > points && sample->buffer.getNumChannels() > 0)
    {
        // (Its loudness, drawn both ways round the middle.)
        const auto step = sample->buffer.getNumSamples() / points;
        for (int i = 0; i <= points; ++i)
            line[(size_t) i] = sample->buffer.getMagnitude (0, juce::jmin (i * step, sample->buffer.getNumSamples() - juce::jmin (step, 4096)), juce::jmin (step, 4096))
                               * (i % 2 == 0 ? 1.0f : -1.0f);
    }
    else
    {
        // A struck or bowed body (and LIVE's input): a tone that rings away.
        for (int i = 0; i <= points; ++i)
        {
            const auto t = (float) i / (float) points;
            line[(size_t) i] = std::sin (t * juce::MathConstants<float>::twoPi * 9.0f) * (mode == OscMode::physical ? std::exp (-3.2f * t) : 0.45f);
        }
    }

    auto loudest = 0.05f;
    for (const auto v : line)
        loudest = juce::jmax (loudest, std::abs (v));
    juce::Path path;
    for (int i = 0; i <= points; ++i)
    {
        const juce::Point<float> at (area.getX() + area.getWidth() * (float) i / (float) points,
                                     area.getCentreY() - line[(size_t) i] / loudest * area.getHeight() * 0.46f);
        i == 0 ? path.startNewSubPath (at) : path.lineTo (at);
    }
    auto fill = path;
    fill.lineTo (area.getRight(), area.getCentreY());
    fill.lineTo (area.getX(), area.getCentreY());
    fill.closeSubPath();
    g.setColour (colour.withAlpha (0.14f));
    g.fillPath (fill);
    g.setColour (colour);
    g.strokePath (path, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

inline void paintOscillators (juce::Graphics& g, const IlanaSynthAudioProcessor& processor, juce::Rectangle<int> area)
{
    g.setColour (IlanaTheme::Ui::well);
    g.fillRect (area);

    std::vector<int> shown;
    for (int osc = 0; osc < OscillatorIds::count; ++osc)
        if (const auto* on = processor.apvts.getRawParameterValue (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_on");
            processor.isOscillatorShown (osc) && (on == nullptr || on->load() > 0.5f))
            shown.push_back (osc);
    if (shown.empty())
        return WindowParts::words (g, "No oscillator is on", area, WindowParts::noteSize, IlanaTheme::Ui::text3, false, juce::Justification::centred);

    auto rows = area.reduced (inset, Space::s4).withTrimmedRight (Space::s4);
    const auto height = rows.getHeight() / juce::jmax (1, (int) shown.size());
    for (const auto osc : shown)
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) osc]);
        const auto text = [&] (const char* id) { auto* p = processor.apvts.getParameter (prefix + id); return p != nullptr ? p->getCurrentValueAsText() : juce::String(); };
        const auto mode = (int) processor.apvts.getRawParameterValue (prefix + "_mode")->load();
        const auto* sample = processor.getSampleForOsc (osc);
        const auto named = mode == OscMode::wavetable ? text ("_table")
                         : (mode == OscMode::sample || mode == OscMode::granular) && sample != nullptr && sample->name.isNotEmpty() ? sample->name
                         : juce::String (OscMode::names[(size_t) juce::jlimit (0, OscMode::count - 1, mode)]);
        const auto colour = IlanaTheme::oscColour (osc);
        auto row = rows.removeFromTop (height);
        auto left = row.removeFromLeft (62); // off-grid
        if (height >= 34)
        {
            left = left.withSizeKeepingCentre (left.getWidth(), 28); // off-grid
            WindowParts::words (g, "OSC " + juce::String (osc + 1), left.removeFromTop (14), 14.2f, colour, true);
            WindowParts::words (g, named, left.withTrimmedRight (Space::s4), 13.4f, IlanaTheme::Ui::text2);
        }
        else
            WindowParts::words (g, "OSC " + juce::String (osc + 1), left, 13.0f, colour, true);
        paintOscillator (g, processor, osc, row.toFloat().withSizeKeepingCentre ((float) row.getWidth(), juce::jmin (74.0f, (float) height - 7.0f)), colour);
    }
}

inline void paint (juce::Graphics& g, const IlanaSynthAudioProcessor& processor, const Facts& facts, juce::Rectangle<int> card, int bottom)
{
    using namespace WindowParts;
    using namespace IlanaTheme;
    const auto x = card.getX() + inset, width = card.getWidth() - inset - right;
    const auto line = [&] (int y, int height) { return juce::Rectangle<int> (x, card.getY() + y, width, height); };

    words (g, facts.name, line (nameTop, 24).withTrimmedRight (Space::s24), 23.0f, Ui::text, true);
    {
        auto under = line (nameTop + 26, 16);
        words (g, facts.category, under, 15.0f, facts.colour, true);
        under.removeFromLeft (facts.category.isEmpty() ? 0 : textWidth (facts.category, 15.0f, true) + Space::s8);
        juce::StringArray notes;
        if (facts.author.isNotEmpty())
            notes.add ("by " + facts.author);
        if (facts.bank.isNotEmpty())
            notes.add ("DX7 " + facts.bank + (facts.alsoIn.isNotEmpty() ? ", also in " + facts.alsoIn : juce::String()));
        words (g, notes.joinIntoString (juce::String::fromUTF8 ("  \xc2\xb7  ")), under, 14.2f, Ui::text3);
    }

    auto y = card.getY() + pictureTop;
    const auto room = [&] (int height) { return y + height <= bottom; };
    if (facts.loaded)
    {
        paintOscillators (g, processor, { card.getX(), y, card.getWidth(), pictureHeight });
        y += pictureHeight + 11;

        const auto text = [&] (const juce::String& id) { auto* p = processor.apvts.getParameter (id); return p != nullptr ? p->getCurrentValueAsText() : juce::String(); };
        const auto value = [&] (const juce::String& id) { const auto* raw = processor.apvts.getRawParameterValue (id); return raw != nullptr ? raw->load() : 0.0f; };
        const auto fact = [&] (const juce::String& title, const juce::String& what)
        {
            if (! room (20))
                return;
            words (g, title, { x, y, 64, 20 }, capsSize, Ui::text3);
            words (g, what, { x + 66, y, width - 66, 20 }, textSize, Ui::text);
            y += 20;
        };
        juce::StringArray effects;
        for (int slot = 1; slot <= IlanaSynthAudioProcessor::numFxSlots; ++slot)
            if (const auto id = "fx_slot" + juce::String (slot); juce::roundToInt (value (id)) > 0 && value (id + "_bypass") < 0.5f)
                effects.add (text (id));
        auto routes = 0;
        for (int slot = 0; slot < Mod::maxSlots; ++slot)
            routes += processor.readModSlot (slot).source != Mod::Source::None ? 1 : 0;
        fact ("FILTER", text ("f1_type") + (value ("f2_on") > 0.5f ? ", " + text ("f2_type") : juce::String()));
        fact ("EFFECTS", effects.isEmpty() ? juce::String ("None") : effects.size() > 3 ? effects.joinIntoString (", ", 0, 2) + " + " + juce::String (effects.size() - 2)
                                                                                        : effects.joinIntoString (", "));
        fact ("MOVES", routes == 0 ? juce::String ("No modulation") : juce::String (routes) + (routes == 1 ? " modulation" : " modulations"));
        y += Space::s8;
    }
    else
        y += Space::s8;

    std::vector<int> macros;
    for (int m = 0; m < facts.macros.size(); ++m)
        if (facts.macros[m].isNotEmpty())
            macros.push_back (m);
    if (! macros.empty() && room (70))
    {
        words (g, "MACROS", { x, y, width, 16 }, capsSize, Ui::text3);
        y += 20;
        const auto cell = width / 4;
        for (size_t k = 0; k < macros.size(); ++k)
        {
            if (k % 4 == 0 && k > 0)
                y += 48;
            if (! room (46))
                break;
            const auto* raw = facts.loaded ? processor.apvts.getRawParameterValue ("macro" + juce::String (macros[k] + 1)) : nullptr;
            const auto amount = raw != nullptr ? juce::jlimit (0.0f, 1.0f, raw->load()) : 0.0f;
            const auto centre = juce::Point<float> ((float) (x + cell * (int) (k % 4)) + (float) cell * 0.5f, (float) y + 14.0f);
            constexpr auto from = juce::MathConstants<float>::pi * 1.25f, sweep = juce::MathConstants<float>::pi * 1.5f;
            juce::Path track;
            track.addCentredArc (centre.x, centre.y, 11.0f, 11.0f, 0.0f, from, from + sweep, true);
            g.setColour (Ui::track);
            g.strokePath (track, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (amount > 0.01f)
            {
                juce::Path lit;
                lit.addCentredArc (centre.x, centre.y, 11.0f, 11.0f, 0.0f, from, from + sweep * amount, true);
                g.setColour (Ui::text2);
                g.strokePath (lit, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            g.setColour (Ui::text);
            g.fillEllipse (juce::Rectangle<float> (3.4f, 3.4f).withCentre (centre.getPointOnCircumference (11.0f, from + sweep * amount)));
            words (g, facts.macros[macros[k]], { x + cell * (int) (k % 4) + 1, y + 28, cell - 2, 14 }, capsSize, Ui::text2, false, juce::Justification::centred);
        }
        y += 54;
    }

    if (! facts.tags.isEmpty() && room (36))
    {
        words (g, "TAGS", { x, y, width, 16 }, capsSize, Ui::text3);
        y += 17;
        auto tagX = x;
        for (const auto& tag : facts.tags)
        {
            const auto w = textWidth (tag, textSize);
            if (tagX > x && tagX + w > x + width)
            {
                tagX = x;
                y += 17;
            }
            if (! room (16))
                break;
            words (g, tag, { tagX, y, juce::jmin (w, width), 16 }, textSize, Ui::text2);
            tagX += w + 7;
        }
        y += 26;
    }

    if (facts.comment.isNotEmpty() && room (32))
    {
        g.setColour (Ui::text3);
        g.setFont (font (14.2f));
        drawFitted (g, facts.comment, juce::Rectangle<int> (x, y, width, juce::jmin (62, bottom - y)), juce::Justification::topLeft, juce::jlimit (1, 4, (bottom - y) / 15));
    }
}
} // namespace PresetDetails
