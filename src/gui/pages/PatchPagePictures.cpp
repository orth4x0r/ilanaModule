// The pictures on PATCH (2026-12-24, "Build all six"): the small one inside each box, and the "+ West + Body
// + Oscillator" words under the boxes that each note runs through.
#include "PatchPage.h"

#include "OscPage.h"

namespace
{
constexpr float pi = juce::MathConstants<float>::pi;

// A curve across an area: fn takes 0..1 along it and gives -1..1.
template <typename Fn>
juce::Path curveIn (juce::Rectangle<float> area, int steps, Fn&& fn)
{
    juce::Path path;
    for (int i = 0; i <= steps; ++i)
    {
        const auto t = (float) i / (float) steps;
        const juce::Point<float> point (area.getX() + t * area.getWidth(), area.getCentreY() - juce::jlimit (-1.0f, 1.0f, (float) fn (t)) * area.getHeight() * 0.5f);
        if (i == 0)
            path.startNewSubPath (point);
        else
            path.lineTo (point);
    }
    return path;
}

void strokeLine (juce::Graphics& g, const juce::Path& path, float thickness = 2.0f)
{
    g.strokePath (path, juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}
} // namespace

// The oscillator's own wave: its table at the frame it is set to, or a sign for a type with no single wave.
juce::Path PatchPage::wavePicture (int osc, juce::Rectangle<float> area) const
{
    const juce::String prefix (OscillatorIds::prefixes[(size_t) osc]);
    const auto mode = juce::roundToInt (read (prefix + "_mode"));
    if (OscMode::playsWavetable (mode))
        if (const auto* table = processorRef.getWavetable (juce::roundToInt (read (prefix + "_table"))); table != nullptr && table->getNumFrames() > 0)
        {
            const auto position = juce::jlimit (0.0f, 1.0f, read (prefix + "_frame")) * (float) (table->getNumFrames() - 1);
            const auto first = (int) position, second = juce::jmin (first + 1, table->getNumFrames() - 1);
            const auto* a = table->getFrameData (0, first);
            const auto* b = table->getFrameData (0, second);
            const auto blend = position - (float) first;
            const auto at = [a, b, blend] (int i) { return a[i] + (b[i] - a[i]) * blend; };
            auto peak = 0.05f;
            for (int i = 0; i < Wavetable::frameSize; i += 8)
                peak = juce::jmax (peak, std::abs (at (i)));
            return curveIn (area, 128, [&] (float t) { return at (juce::jmin (Wavetable::frameSize - 1, (int) (t * (float) Wavetable::frameSize))) / peak; });
        }
    if (mode == OscMode::granular)
    {
        // Overlapping grains.
        juce::Path grains;
        for (int k = 0; k < 5; ++k)
            grains.addPath (curveIn (area.withWidth (area.getWidth() * 0.36f).translated (area.getWidth() * 0.16f * (float) k, 0.0f), 32,
                                     [k] (float t) { return std::sin (pi * t) * (1.4f - 0.25f * (float) (k % 3)) - 0.9f; }));
        return grains;
    }
    // A sample (or the live input): a hit and its tail.
    juce::Path bars;
    for (int k = 0; k < 24; ++k)
    {
        const auto t = (float) k / 23.0f;
        const auto level = juce::jmin (1.0f, t * 12.0f + 0.2f) * std::exp (-2.4f * t) * (0.65f + 0.35f * std::sin (k * 2.3f + 1.0f));
        const auto x = area.getX() + t * area.getWidth();
        bars.startNewSubPath (x, area.getCentreY() - level * area.getHeight() * 0.5f);
        bars.lineTo (x, area.getCentreY() + level * area.getHeight() * 0.5f);
    }
    return bars;
}

void PatchPage::paintPicture (juce::Graphics& g, const PatchGraph::Node& node, juce::Rectangle<float> area) const
{
    if (isLfo (node))
        return paintLfoPicture (g, node, area);
    const auto colour = colourOf (node).withMultipliedAlpha (node.bypassed ? 0.45f : 1.0f);
    g.setColour (colour);
    if (! isVoice (node))
        return FxGlyphs::paint (g, node.kind, area.reduced (2.0f, 1.0f), colour, 2.0f);

    const auto kind = localKind (node);
    if (kind < VoiceRouting::numOscSources)
    {
        const auto mode = juce::roundToInt (read (juce::String (OscillatorIds::prefixes[(size_t) kind]) + "_mode"));
        if (mode != OscMode::physical)
            return strokeLine (g, wavePicture (kind, area.reduced (0.0f, 2.0f)), OscMode::playsWavetable (mode) ? 2.0f : 1.5f);
        // A string, swinging.
        for (const auto swing : { 1.0f, 0.45f, -0.45f, -1.0f })
        {
            g.setColour (swing == 1.0f ? colour : colour.withMultipliedAlpha (0.5f));
            strokeLine (g, curveIn (area, 32, [swing] (float t) { return swing * std::sin (pi * t); }), swing == 1.0f ? 2.0f : 1.1f);
        }
        return;
    }
    if (kind == VoiceRouting::subNoiseSource)
    {
        if (read ("subosc_on") < 0.5f && sourceOn (kind))
        {
            juce::Random noise (7);
            return strokeLine (g, curveIn (area, 48, [&noise] (float) { return noise.nextFloat() * 1.8f - 0.9f; }), 1.4f);
        }
        const auto shape = juce::roundToInt (read ("sub_shape"));
        if (shape == 0)
            return strokeLine (g, curveIn (area.reduced (0.0f, 2.0f), 64, [] (float t) { return std::sin (4.0f * pi * t); }));
        juce::Path wave;
        const auto top = area.getY() + 2.0f, bottom = area.getBottom() - 1.0f, cycle = area.getWidth() / 3.0f;
        wave.startNewSubPath (area.getX(), bottom);
        for (int k = 0; k < 3; ++k)
        {
            const auto x = area.getX() + cycle * (float) k;
            if (shape == 1)
            {
                wave.lineTo (x, top);
                wave.lineTo (x + cycle * 0.5f, top);
                wave.lineTo (x + cycle * 0.5f, bottom);
            }
            else
            {
                wave.lineTo (x + cycle, top);
            }
            wave.lineTo (x + cycle, bottom);
        }
        return g.strokePath (wave, juce::PathStrokeType (1.8f));
    }
    const auto stage = kind - stageKind;
    if (stage == VoiceRouting::west)
        return strokeLine (g, curveIn (area.reduced (0.0f, 2.0f), 96, [] (float t) { return std::sin (3.2f * std::sin (2.0f * pi * t)); }));
    if (stage == VoiceRouting::body)
        return strokeLine (g, curveIn (area, 128, [] (float t) { return std::exp (-3.0f * t) * std::sin (18.0f * pi * t); }), 1.6f);

    // A filter: its own response, 20 Hz to 20 kHz.
    const juce::String prefix (stage == VoiceRouting::f1 ? "f1" : "f2");
    const auto type = juce::roundToInt (read (prefix + "_type"));
    const auto cutoff = (double) juce::jmax (20.0f, read (prefix + "_cutoff"));
    const auto reso = (double) read (prefix + "_reso");
    const auto steep = read (prefix + "_slope") > 0.5f;
    // (It stops where it leaves the picture, rather than running along the floor.)
    juce::Path curve;
    auto inside = false;
    for (int i = 0; i <= 72; ++i)
    {
        const auto t = (float) i / 72.0f;
        const auto ratio = 20.0 * std::pow (1000.0, (double) t) / cutoff;
        const auto db = (float) (20.0 * std::log10 (std::abs (FilterType::response (type, steep, reso, { 0.0, ratio }, 0.5, cutoff)) + 1.0e-9));
        const juce::Point<float> point (area.getX() + t * area.getWidth(), juce::jmap (juce::jlimit (-30.0f, 18.0f, db), -30.0f, 18.0f, area.getBottom(), area.getY()));
        if (db > -30.0f || inside)
        {
            if (inside)
                curve.lineTo (point);
            else
                curve.startNewSubPath (point);
        }
        inside = db > -30.0f;
    }
    strokeLine (g, curve);
}

// What the pictures show, for the page's timer: the canvas redraws when it changes.
juce::String PatchPage::pictureState () const
{
    juce::String state;
    if (! hasVoice)
        return state;
    for (const auto* prefix : OscillatorIds::prefixes)
        for (const auto* id : { "_mode", "_table", "_frame", "_out" })
            state << read (prefix + juce::String (id)) << ',';
    for (const auto* id : { "f1_type", "f1_cutoff", "f1_reso", "f1_slope", "f2_type", "f2_cutoff", "f2_reso", "f2_slope", "sub_shape", "subosc_on", "noise_on" })
        state << read (id) << ',';
    return state;
}

//==============================================================================
void PatchPage::layoutAddLinks ()
{
    const auto half = noteHalf().translated (view.getX(), view.getY());
    auto spare = false;
    for (int osc = 0; hasVoice && osc < VoiceRouting::numOscSources; ++osc)
        spare = spare || ! processorRef.isOscillatorShown (osc);
    const std::array<std::pair<QuietLink*, bool>, 3> links { { { &westLink, hasVoice && ! keptStages[VoiceRouting::west] },
                                                               { &bodyLink, hasVoice && ! keptStages[VoiceRouting::body] },
                                                               { &oscLink, spare } } };
    auto width = 0;
    for (const auto& [link, wanted] : links)
        width += wanted ? link->preferredWidth() + Space::s16 : 0;
    // Under the filters while there is room, else against the half's edge.
    const auto underFilters = view.getX() + juce::roundToInt ((columnStep + view.getOrigin().x) * view.getZoom());
    auto x = juce::jlimit (half.getX() + 12, juce::jmax (half.getX() + 12, half.getRight() - width), underFilters);
    for (const auto& [link, wanted] : links)
    {
        const auto room = wanted && ! half.isEmpty() && x + link->preferredWidth() <= half.getRight() - Space::s8;
        link->setVisible (room);
        if (! room)
            continue;
        link->setBounds (x, half.getBottom() - 24, link->preferredWidth(), QuietLink::height); // off-grid
        x += link->preferredWidth() + Space::s16;
    }
}

// Everything that reached VOICES goes through the stage first; one undo step.
void PatchPage::addStage (int stage)
{
    auto patch = voiceShown;
    const auto through = VoiceRouting::bitOf (stage);
    const auto reroute = [through] (std::uint8_t& mask)
    {
        if ((mask & VoiceRouting::toOut) != 0)
            mask = (std::uint8_t) ((mask & ~VoiceRouting::toOut) | through);
    };
    for (auto& mask : patch.source)
        reroute (mask);
    for (int other = 0; other < VoiceRouting::numStages; ++other)
        if (other != stage && keptStages[(size_t) other])
            reroute (patch.stage[(size_t) other]);
    patch.stage[(size_t) stage] = VoiceRouting::toOut;
    processorRef.performEdit (stage == VoiceRouting::west ? "Add West" : "Add Body", [this, patch, stage]
    {
        processorRef.setRouteCables (patch, true);
        if (stage == VoiceRouting::body)
            if (auto* on = processorRef.apvts.getParameter ("res_on"))
                on->setValueNotifyingHost (1.0f);
    });
    refresh (true);
}

void PatchPage::showOscillatorMenu ()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("ADD OSCILLATOR");
    for (const auto mode : OscRole::modeMenuOrder())
        menu.addItem (mode + 1, OscRole::modeName (mode));
    juce::Component::SafePointer<PatchPage> safe (this);
    MenuLook::show (menu, IlanaTheme::menuOptions (&oscLink), [safe] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        for (int osc = 0; osc < VoiceRouting::numOscSources; ++osc)
            if (! safe->processorRef.isOscillatorShown (osc))
            {
                safe->processorRef.performEdit ("Add oscillator", [safe, osc, result] { safe->processorRef.addOscillator (osc, result - 1); });
                return safe->refresh (true);
            }
    });
}
