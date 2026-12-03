#include "OscPage.h"
#include "../ConfirmOverlay.h"

#include "PageHelpers.h"

FrameScrubber::FrameScrubber ()
{
    setSliderStyle (juce::Slider::LinearHorizontal);
    setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    setTooltip ("Frame\nDrag across the table's frames: the same as the picture's own drag and the FRAME knob.");
}

void FrameScrubber::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat().reduced (2.0f, 0.0f);
    const auto position = (float) valueToProportionOfLength (getValue());
    constexpr int ticks = 64;
    for (int i = 0; i < ticks; ++i)
    {
        const auto t = (float) i / (float) (ticks - 1);
        const auto x = area.getX() + t * area.getWidth();
        const auto major = i % 8 == 0;
        g.setColour ((t <= position ? colour : IlanaTheme::Ui::text3).withAlpha (t <= position ? 0.9f : 0.5f));
        g.fillRect (juce::Rectangle<float> (1.0f, major ? 8.0f : 5.0f).withCentre ({ x, area.getCentreY() }));
    }
    const auto thumb = juce::Rectangle<float> (4.0f, (float) getHeight() - 4.0f).withCentre ({ area.getX() + position * area.getWidth(), area.getCentreY() });
    g.setColour (juce::Colours::white.withAlpha (isMouseOverOrDragging() ? 1.0f : 0.85f));
    g.fillRoundedRectangle (thumb, 2.0f);
}

bool OperatorEnvThumb::update (const IlanaSynthAudioProcessor& p, int osc)
{
    const auto now = OperatorEnv::read (p, OscRole::prefix (osc));

    if (valid && now == settings)
        return false;

    settings = now;
    valid = true;
    const auto run = OperatorEnv::run (settings);
    const auto total = juce::jmax (1.0, OperatorEnv::blocksToSeconds ((int) run.values.size() - 1));
    const auto step = std::max<size_t> (1, run.values.size() / 400);
    points.clear();

    for (size_t i = 0; i < run.values.size(); i += step)
        points.push_back ({ (float) std::sqrt (OperatorEnv::blocksToSeconds ((int) i) / total),
                            juce::jlimit (0.0f, 1.0f, 1.0f + (float) run.values[i] / 10.0f) });

    keyUp = (float) std::sqrt (OperatorEnv::blocksToSeconds (run.stageEnd[2]) / total);
    return true;
}

void OperatorEnvThumb::paint (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour, bool lit) const
{
    IlanaTheme::paintWell (g, area, 6.0f);
    const auto plot = area.reduced (8.0f, 8.0f);
    g.setColour (juce::Colours::white.withAlpha (0.18f));
    const float dashes[] { 3.0f, 3.0f };
    const auto x = plot.getX() + keyUp * plot.getWidth();
    g.drawDashedLine ({ x, plot.getY(), x, plot.getBottom() }, dashes, 2, 1.0f);

    juce::Path line, fill;
    for (size_t i = 0; i < points.size(); ++i)
    {
        const juce::Point<float> point (plot.getX() + points[i].x * plot.getWidth(), plot.getBottom() - points[i].y * plot.getHeight());
        if (i == 0)
        {
            line.startNewSubPath (point);
            fill.startNewSubPath (point.x, plot.getBottom());
        }
        else
            line.lineTo (point);
        fill.lineTo (point);
    }
    if (points.empty())
        return;
    fill.lineTo (plot.getX() + points.back().x * plot.getWidth(), plot.getBottom());
    fill.closeSubPath();
    g.setColour (colour.withAlpha (lit ? 0.16f : 0.06f));
    g.fillPath (fill);
    g.setColour (colour.withAlpha (lit ? 0.9f : 0.3f));
    g.strokePath (line, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

UnisonSpreadView::UnisonSpreadView (IlanaSynthAudioProcessor& p, int index)
    : processorRef (p), prefix (OscillatorIds::prefixes[(size_t) index])
{
    setInterceptsMouseClicks (false, true);
    setTooltip ("SPREAD: the unison voices, one bar each: across by where SPREAD pans them, up (sharp) or down (flat) by DETUNE, "
                "the side voices as bright as BLEND makes them (picture only)");
}

void UnisonSpreadView::setColour (juce::Colour newColour)
{
    colour = newColour;
    repaint();
}

void UnisonSpreadView::update ()
{
    const auto voiceCount = juce::jlimit (1, 16, juce::roundToInt (read ("_unison")));
    const auto detune = norm ("_detune", read ("_detune"));
    const auto width = norm ("_spread", read ("_spread"));
    const auto mix = norm ("_uni_blend", read ("_uni_blend"));

    if (voiceCount != voices || std::abs (detune - spread) > 0.002f || std::abs (width - pan) > 0.002f || std::abs (mix - blend) > 0.002f)
    {
        voices = voiceCount;
        spread = detune;
        pan = width;
        blend = mix;
        isActive = voiceCount > 1;
        repaint();
    }
}

void UnisonSpreadView::paint (juce::Graphics& g)
{
        const auto area = getLocalBounds().toFloat();
        IlanaTheme::paintWell (g, area, 4.0f);
        const auto plot = area.reduced (8.0f, 4.0f);
        const auto mid = plot.getCentreY();
        g.setColour (IlanaTheme::Ui::line);
        g.drawHorizontalLine (juce::roundToInt (mid), plot.getX(), plot.getRight());
        g.setColour (IlanaTheme::Ui::line.withAlpha (0.6f));
        g.drawVerticalLine (juce::roundToInt (plot.getCentreX()), plot.getY(), plot.getBottom());

        // (L and R at the ends of the field, small, in the well's own grey.)
        g.setColour (IlanaTheme::Ui::text3.withAlpha (0.8f));
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true));
        IlanaTheme::drawFitted (g, "L", area.withWidth (12.0f).withTrimmedLeft (3.0f).toNearestInt(), juce::Justification::centredLeft, 1);
        IlanaTheme::drawFitted (g, "R", area.withLeft (area.getRight() - 12.0f).withTrimmedRight (3.0f).toNearestInt(), juce::Justification::centredRight, 1);
        IlanaTheme::drawFitted (g, "SPREAD", area.reduced (6.0f, 3.0f).withHeight (12.0f).toNearestInt(), juce::Justification::centredLeft, 1); // off-grid

        const auto count = voices;
        const auto half = plot.getWidth() * 0.5f - 6.0f;
        const auto reach = half * juce::jlimit (0.0f, 1.0f, pan);
        const auto depth = plot.getHeight() * 0.5f - 1.0f;
        const auto barW = juce::jlimit (3.0f, 6.0f, plot.getWidth() / (float) juce::jmax (8, 3 * count));
        for (int i = 0; i < count; ++i)
        {
            const auto position = count == 1 ? 0.0f : ((float) i - (float) (count - 1) * 0.5f) / ((float) (count - 1) * 0.5f);
            // (A square-root scale, so a usual 10 to 30 ct detune reads as height, not as dots.)
            const auto offset = position * std::sqrt (juce::jlimit (0.0f, 1.0f, spread));
            const auto length = juce::jmax (3.0f, std::abs (offset) * depth);
            const auto x = plot.getCentreX() + position * reach;
            const auto bar = offset >= 0.0f ? juce::Rectangle<float> (x - barW * 0.5f, mid - length, barW, length)
                                            : juce::Rectangle<float> (x - barW * 0.5f, mid, barW, length);
            const auto centre = std::abs (position) < 0.5f / (float) juce::jmax (1, count - 1) || count == 1;
            g.setColour (colour.withAlpha (centre ? 0.95f : 0.3f + 0.65f * juce::jlimit (0.0f, 1.0f, blend)));
            g.fillRoundedRectangle (bar, juce::jmin (2.0f, barW * 0.5f));
        }
    }

float UnisonSpreadView::read (const char* suffix) const
{
    const auto id = prefix + suffix;
    const auto* value = processorRef.apvts.getRawParameterValue (id);
    const auto plain = value != nullptr ? value->load() : 0.0f;

    if (const auto config = modRingConfigFor (id); config.destination != 0)
        if (const auto* parameter = processorRef.apvts.getParameter (id))
        {
            return config.modulated (parameter->getNormalisableRange(), plain, processorRef.getModDisplay (config.destination));
        }

    return plain;
}

float UnisonSpreadView::norm (const char* suffix, float plain) const
{
    if (auto* parameter = processorRef.apvts.getParameter (prefix + suffix))
        return parameter->convertTo0to1 (plain);
    return 0.5f;
}

StringPartialsView::StringPartialsView (IlanaSynthAudioProcessor& p, int index)
    : processorRef (p), prefix (OscillatorIds::prefixes[(size_t) index])
{
    setTooltip ("PARTIALS: the string's overtones, 1 to 16 from the left, as they sound.\n"
                "DAMP: fades the upper ones (more damp, fewer bars on the right).\n"
                "STIFF: pushes them sharp and uneven.\n"
                "POSITION: where the string is struck, which mutes the partials that have a node there.");
    startTimerHz (60); // every frame, so the bars glide at the display's refresh (it reads three values)
}

void StringPartialsView::setColour (juce::Colour newColour)
{
    colour = newColour;
    repaint();
}

void StringPartialsView::setCompact (bool shouldBeCompact)
{
    if (compact == shouldBeCompact)
        return;
    compact = shouldBeCompact;
    repaint();
}

void StringPartialsView::update ()
{
    if (eased[0] < 0.0f)
        follow (0.0f);
}

void StringPartialsView::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    g.setColour (IlanaTheme::Ui::text3);
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
    // A tall view (two rows) names itself above the bars, a one-row view beside them.
    const auto tall = ! compact && area.getHeight() >= 44.0f;
    auto titleArea = juce::Rectangle<float>();
    if (! compact)
    {
        titleArea = tall ? area.removeFromTop (14.0f) : area.removeFromLeft (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), "PARTIALS") + 2.0f);
        IlanaTheme::drawFitted (g, "PARTIALS", titleArea, juce::Justification::centredLeft, 1);
    }

    // While a control moves, the view says which one and what it does to
    // the bars (a tall view: beside the title).
    if (tall && caption.isNotEmpty() && hold > 0.0f)
    {
        g.setColour (colour.withAlpha (juce::jlimit (0.0f, 1.0f, hold * 2.0f)));
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
        g.drawText (caption, titleArea.withLeft (titleArea.getX() + juce::GlyphArrangement::getStringWidth (IlanaTheme::font (IlanaTheme::TextSize::tiny, true), "PARTIALS") + 8.0f)
                                 .withRight (getLocalBounds().toFloat().getRight()).toNearestInt(),
                    juce::Justification::centredLeft, true);
    }

    if (! tall && ! compact)
        area.removeFromLeft (8.0f);
    const auto plot = area.reduced (0.0f, 2.0f);

    const auto damp = eased[0], stiff = eased[1];
    // (At 0 the string plays its natural strike with no comb.)
    const auto combed = eased[2] > 0.001f;
    const auto pos = juce::jlimit (0.02f, 0.5f, combed ? eased[2] : 0.125f);
    constexpr int count = 16;
    const auto slot = plot.getWidth() / (float) count;
    for (int n = 1; n <= count; ++n)
    {
        const auto comb = combed ? 0.3f + 0.7f * std::abs (std::sin (juce::MathConstants<float>::pi * (float) n * pos)) : 1.0f;
        // (Drawn on a square-root scale, so the upper partials still show in a 28 px row.)
        const auto level = std::sqrt (juce::jlimit (0.02f, 1.0f, comb / std::pow ((float) n, 0.55f + 1.4f * damp) * (1.0f + 0.4f * stiff * (float) (n % 3))));
        const auto bar = juce::Rectangle<float> (juce::jmin (tall ? 7.0f : 4.0f, slot * 0.6f), plot.getHeight() * level)
                             .withCentre ({ plot.getX() + slot * ((float) n - 0.5f), plot.getBottom() - plot.getHeight() * level * 0.5f });
        // The control being moved lights the bars it shapes: DAMP the
        // upper half, STIFF every third, POSITION the ones it mutes.
        const auto shaped = hold > 0.0f
                            && ((moving == 0 && n > count / 2) || (moving == 1 && n % 3 != 0) || (moving == 2 && comb < 0.55f));
        g.setColour ((shaped ? colour.brighter (0.35f) : colour).withAlpha (juce::jlimit (0.0f, 1.0f, 0.45f + 0.5f * level + (shaped ? 0.2f * juce::jmin (1.0f, hold * 2.0f) : 0.0f))));
        g.fillRoundedRectangle (bar, 2.0f);
    }
}

// With its routes, as the newest note hears it.
float StringPartialsView::read (const char* suffix) const
{
    return modulatedParamValue (processorRef, prefix + suffix);
}

void StringPartialsView::follow (float seconds)
{
    // POSITION as the string takes it: half the knob (or a legacy PICK POS).
    const std::array<float, 3> now { read ("_string_damp"), read ("_string_stiffness"),
                                     0.5f * juce::jmax (read ("_string_excite_pos"), read ("_string_pick_pos")) };
    auto changed = false;

    for (size_t i = 0; i < 3; ++i)
    {
        if (std::abs (now[i] - target[i]) > 0.0005f)
        {
            if (target[i] >= 0.0f)
            {
                moving = (int) i;
                hold = 1.2f;
                static const char* const names[] { "DAMP fades the upper partials", "STIFF pushes them sharp",
                                                   "POSITION mutes the partials with a node there" };
                caption = names[i];
            }

            target[i] = now[i];
        }

        if (eased[i] < 0.0f)
            eased[i] = now[i];
        else if (std::abs (eased[i] - target[i]) > 0.0005f)
        {
            eased[i] = seconds > 0.0f ? IlanaAnim::approach (eased[i], target[i], 0.35f, seconds * 60.0f) : target[i];
            changed = true;
        }
        else
            eased[i] = target[i];
    }

    if (hold > 0.0f)
    {
        hold = juce::jmax (0.0f, hold - seconds);
        changed = true;
    }

    if (changed || target != lastTarget)
    {
        lastTarget = target;
        repaint();
    }
}

OscStatusView::OscStatusView (IlanaSynthAudioProcessor& p, int index)
    : processorRef (p), osc (index), colour (IlanaTheme::oscColour (index))
{}

void OscStatusView::update (const juce::String& chipTextIn, juce::Colour chipColourIn, bool isLink, const juce::String& tip)
{
    const auto* levelValue = processorRef.apvts.getRawParameterValue (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_level");
    const auto newLevel = levelValue != nullptr ? juce::jlimit (0.0f, 1.0f, levelValue->load()) : 0.0f;

    if (chipTextIn != chipText || chipColourIn != chipColour || isLink != link || ! juce::approximatelyEqual (newLevel, level))
    {
        chipText = chipTextIn;
        chipColour = chipColourIn;
        link = isLink;
        level = newLevel;
        setMouseCursor (link ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        setTooltip (tip);
        repaint();
    }
}

void OscStatusView::setColour (juce::Colour newColour)
{
    colour = newColour;
    repaint();
}

void OscStatusView::mouseUp (const juce::MouseEvent& event)
{
    if (link && onClick != nullptr && ! event.mouseWasDraggedSinceMouseDown() && getLocalBounds().contains (event.getPosition()))
        onClick();
}

void OscStatusView::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();

    if (part == Part::meterCell)
    {
        const auto db = level > 0.0005f ? juce::String (juce::roundToInt (juce::Decibels::gainToDecibels (level))) + " dB" : juce::String ("-inf");
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedLabel, false, true));
        IlanaTheme::drawFitted (g, db, juce::Rectangle<float> (area.getX(), cellMiddle - 13.0f, area.getWidth(), 11.0f).toNearestInt(),
                                juce::Justification::centred, 1);
        const auto track = juce::Rectangle<float> (area.getX() + 6.0f, cellMiddle + 1.0f, juce::jmax (0.0f, area.getWidth() - 12.0f), 5.0f);
        g.setColour (IlanaTheme::Ui::track);
        g.fillRoundedRectangle (track, 2.5f);
        g.setColour (colour.withAlpha (0.95f));
        g.fillRoundedRectangle (track.withWidth (juce::jmax (5.0f, track.getWidth() * level)), 2.5f);
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true).withKerningFactor (0.09f));
        IlanaTheme::drawFitted (g, "OUT", area.withTop (nameTop).toNearestInt(), juce::Justification::centredTop, 1);
        return;
    }

    if (part == Part::barOnly)
    {
        // The packed MIX panel's meter: OUT, the bar, the level in dB; given the height (UI review 31, item 14),
        // a thicker bar with marks at -12 and 0 dB under it, as the master meter has.
        const auto tall = area.getHeight() >= 22.0f; // (room for the marks and their numbers under the bar)
        const auto valueW = valueWidth;
        const auto trackH = tall ? 8.0f : 5.0f;
        const auto trackY = tall ? area.getY() + juce::jmax (1.0f, (area.getHeight() - trackH - 13.0f) * 0.5f) : area.getCentreY() - 2.5f;
        const auto track = juce::Rectangle<float> (area.getX() + 26.0f, trackY, juce::jmax (0.0f, area.getWidth() - 26.0f - valueW - 4.0f), trackH);
        const auto line = juce::Rectangle<float> (area.getX(), track.getCentreY() - 7.0f, area.getWidth(), 14.0f);
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true).withKerningFactor (0.09f));
        IlanaTheme::drawFitted (g, "OUT", line.withWidth (24.0f).toNearestInt(), juce::Justification::centredLeft, 1);
        const auto db = level > 0.0005f ? juce::String (juce::roundToInt (juce::Decibels::gainToDecibels (level))) + " dB" : juce::String ("-inf");
        g.setColour (IlanaTheme::Ui::track);
        g.fillRoundedRectangle (track, trackH * 0.5f);
        g.setColour (colour.withAlpha (0.95f));
        g.fillRoundedRectangle (track.withWidth (juce::jmax (trackH, track.getWidth() * level)), trackH * 0.5f);
        if (tall)
        {
            const auto markFont = IlanaTheme::font (IlanaTheme::TextSize::packedLabel, false, true);
            g.setFont (markFont);
            for (const auto& [mark, text] : { std::pair<float, const char*> { -12.0f, "-12" }, { 0.0f, "0" } })
            {
                const auto x = track.getX() + track.getWidth() * juce::Decibels::decibelsToGain (mark);
                g.setColour (IlanaTheme::Ui::text3.withAlpha (0.8f));
                g.fillRect (juce::Rectangle<float> (1.0f, 3.0f).withCentre ({ x, track.getBottom() + 2.5f }));
                const auto textW = (float) juce::GlyphArrangement::getStringWidthInt (markFont, text) + 2.0f;
                const auto textX = juce::jlimit (track.getX(), track.getRight() - textW, x - textW * 0.5f);
                IlanaTheme::drawFitted (g, text, juce::Rectangle<float> (textX, track.getBottom() + 4.0f, textW, 10.0f).toNearestInt(), juce::Justification::centred, 1);
            }
        }
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedLabel, false, true));
        IlanaTheme::drawFitted (g, db, line.withLeft (area.getRight() - valueW).toNearestInt(), juce::Justification::centredRight, 1);
        return;
    }

    if (chipText.isNotEmpty() && part != Part::barOnly)
    {
        const auto font = IlanaTheme::font (6.8f, true).withKerningFactor (0.06f);
        const auto width = juce::jmin (area.getWidth(), (float) juce::GlyphArrangement::getStringWidthInt (juce::Font (font), chipText) + 24.0f);
        const auto chip = juce::Rectangle<float> (width, 12.0f).withCentre ({ area.getX() + width * 0.5f, area.getCentreY() });
        g.setColour (chipColour.withAlpha (0.2f));
        g.fillRoundedRectangle (chip, 6.0f);
        g.setColour (chipColour.withAlpha (0.75f));
        g.drawRoundedRectangle (chip.reduced (0.5f), 6.0f, 1.0f);
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ chip.getX() + 7.5f, chip.getCentreY() }));
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (font);
        IlanaTheme::drawFitted (g, chipText, chip.withTrimmedLeft (17.0f).withTrimmedRight (7.0f), juce::Justification::centredLeft, 1);
        return;
    }

    if (part == Part::chipOnly)
        return;

    g.setColour (IlanaTheme::Ui::text3);
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
    IlanaTheme::drawFitted (g, "OUT", area.withWidth (30.0f), juce::Justification::centredLeft, 1);
    const auto track = juce::Rectangle<float> (area.getX() + 34.0f, area.getCentreY() - 3.0f, juce::jmax (0.0f, area.getWidth() - 40.0f), 6.0f);
    g.setColour (IlanaTheme::Ui::track);
    g.fillRoundedRectangle (track, 3.0f);
    g.setColour (colour.withAlpha (0.9f));
    g.fillRoundedRectangle (track.withWidth (track.getWidth() * level), 3.0f);
}

void PackedChip::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const auto lit = isMouseOver() ? 1.0f : 0.0f;
    if (solid)
    {
        g.setColour (IlanaTheme::Ui::raised.interpolatedWith (IlanaTheme::Ui::hover, 0.5f * lit));
        g.fillRoundedRectangle (bounds, 4.0f);
        g.setColour (IlanaTheme::Ui::line);
        g.drawRoundedRectangle (bounds, 4.0f, 1.0f);
    }
    else
    {
        juce::Path outline;
        outline.addRoundedRectangle (bounds, 4.0f);
        juce::Path dashed;
        const float dashes[] { 3.0f, 2.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);
        g.setColour (IlanaTheme::Ui::line.interpolatedWith (IlanaTheme::Ui::text3, 0.6f * lit));
        g.fillPath (dashed);
    }
    g.setColour ((solid ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3).interpolatedWith (IlanaTheme::Ui::text, 0.5f * lit));
    g.setFont (chipFont());
    IlanaTheme::drawFitted (g, text, getLocalBounds().reduced (3, 0), juce::Justification::centred, 1);
}

void PackedChip::mouseUp (const juce::MouseEvent& event)
{
    if (isEnabled() && onClick != nullptr && ! event.mouseWasDraggedSinceMouseDown() && getLocalBounds().contains (event.getPosition()))
        onClick();
}

void TuningPopover::visibilityChanged ()
{
    if (isVisible())
        juce::Desktop::getInstance().addGlobalMouseListener (this);
    else
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
}

void TuningPopover::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (IlanaTheme::Ui::raised);
    g.fillRoundedRectangle (area, 7.0f);
    g.setColour (IlanaTheme::Ui::line.brighter (0.25f));
    g.drawRoundedRectangle (area, 7.0f, 1.0f);
    g.setColour (IlanaTheme::accent());
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedBody, true).withKerningFactor (0.06f));
    g.drawText ("STRING TUNING", juce::Rectangle<int> (pad, 0, getWidth() - 2 * pad, headerH), juce::Justification::centredLeft, false);
    g.setColour (IlanaTheme::Ui::line);
    g.fillRect (1, headerH, getWidth() - 2, 1);
}

void TuningPopover::resized ()
{
    auto x = pad;
    for (auto* child : getChildren())
    {
        if (auto* knob = dynamic_cast<KnobControl*> (child))
        {
            knob->setBounds (KnobControl::packedBoundsFor ({ x + (cell - 40) / 2, headerH + 6 + 6, 40, dial + 10 }));
            x += cell;
        }
    }
}

void TuningPopover::mouseDown (const juce::MouseEvent& event)
{
    if (! isVisible() || event.eventComponent == nullptr)
        return;
    if (event.eventComponent == this || isParentOf (event.eventComponent))
        return;
    if (isOwnButton != nullptr && isOwnButton (event.eventComponent))
        return;
    if (onClose != nullptr)
        onClose();
}

void OscDropTile::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat().reduced (1.0f);
    juce::Path outline, dashed;
    outline.addRoundedRectangle (area, 8.0f);
    const float dashes[] { 4.0f, 4.0f };
    juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);
    if (dragHover)
    {
        g.setColour (IlanaTheme::accent().withAlpha (0.08f));
        g.fillRoundedRectangle (area, 8.0f);
    }
    g.setColour (dragHover ? IlanaTheme::accent() : IlanaTheme::Ui::line);
    g.fillPath (dashed);
    if (captionTop > 0 && captionTop + 14 < getHeight())
    {
        g.setColour (dragHover ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
        g.drawText (dragHover ? "drop to add it as a new oscillator" : "or drop a wavetable, sample or .sfz here",
                    juce::Rectangle<int> (0, captionTop, getWidth(), 16), juce::Justification::centred, false);
    }
}

bool OscDropTile::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (files.size() != 1)
        return false;
    const juce::File file (files[0]);
    for (const auto* extension : { "wav", "aif", "aiff", "flac", "ogg", "mp3", "m4a", "sf2", "sfz" })
        if (file.hasFileExtension (extension))
            return true;
    return false;
}

void OscDropTile::filesDropped (const juce::StringArray& files, int, int)
{
    setDragHover (false);
    if (files.size() == 1 && onFileDropped != nullptr)
        onFileDropped (juce::File (files[0]));
}

void OscDropTile::setDragHover (bool hover)
{
    dragHover = hover;
    repaint();
}

OscPage::OscPage (IlanaSynthAudioProcessor& p)
    : processorRef (p),
      subShape (p.apvts, "sub_shape", "WAVE"),
      subOctave (p.apvts, "sub_octave", "OCTAVE"), noiseType (p.apvts, "noise_type", "TYPE")
      , symOn (p.apvts, "sym_on", "ON"), symManual (p.apvts, "sym_manual", "Manual tuning"), looseBoth (p.apvts, "tune_loose_both", "Sharp and flat")
      , symAmount (p.apvts, "sym_amount", "AMOUNT"), symDecay (p.apvts, "sym_decay", "DECAY")
      , symCount (p.apvts, "sym_count", "COUNT")
      , sbOn (p.apvts, "sb_on", "SOUNDBOARD"), sbModel (p.apvts, "sb_model", "MODEL"), sbMix (p.apvts, "sb_mix", "MIX"), sbTone (p.apvts, "sb_tone", "TONE")
      , sbSize (p.apvts, "sb_size", "SIZE"), stretch (p.apvts, "stretch", "STRETCH")
      , pedalRes (p.apvts, "pedal_res", "PEDAL RESONANCE"), mechKey (p.apvts, "mech_key", "KEY NOISE")
      , mechDamper (p.apvts, "mech_damper", "DAMPER NOISE"), mechPedal (p.apvts, "mech_pedal", "PEDAL NOISE")
{
        IlanaTheme::identityColourListeners (&p).add (this);

        for (int i = 0; i < OscillatorIds::count; ++i)
        {
            const juce::String prefix (OscillatorIds::prefixes[(size_t) i]);
            controls[(size_t) i] = std::make_unique<OscControls> (p.apvts, prefix, i);
            controls[(size_t) i]->setColour (oscColour (i));
            groupExciteMenu (controls[(size_t) i]->excite);
            nameTableMenu (controls[(size_t) i]->table);
            groupWarpMenu (controls[(size_t) i]->warp, i, [this] (int other) { return processorRef.isOscillatorShown (other); });
            groupWarpMenu (controls[(size_t) i]->warp2, i, [this] (int other) { return processorRef.isOscillatorShown (other); }, true);
            waveDisplays[(size_t) i] = std::make_unique<WaveDisplay> (
                p, prefix + "_table", prefix + "_frame", prefix + "_unison",
                prefix + "_spread", prefix + "_detune", false, juce::String {},
                prefix + "_mode", i, oscColour (i), false);
            // The card's well opens on the cycle, as the design draws it; its
            // corner chip still steps to every frame at once (3D) and the
            // harmonics (UI review 5, V6; design round 2).
            waveDisplays[(size_t) i]->setViewMode (0);
            waveDisplays[(size_t) i]->onWavetableDrop = [this, i] (const juce::File& file) { askDroppedFile (i, file); };
            loadButtons[(size_t) i] = std::make_unique<juce::TextButton> ("LOAD...");
            editButtons[(size_t) i] = std::make_unique<juce::TextButton> ("EDIT");
            styleJumpLink (*editButtons[(size_t) i], "TABLE");
            // RESAMPLE: one name for the resampler, apart from the Bounce
            // LFO shapes (UI review 7, I7-25).
            bounceButtons[(size_t) i] = std::make_unique<juce::TextButton> ("RESAMPLE");
            aux[(size_t) i] = std::make_unique<CardAux> (p, i);
        }

        for (int i = 0; i < OscillatorIds::count; ++i)
        {
            const juce::String prefix (OscillatorIds::prefixes[(size_t) i]);
            physical[(size_t) i] = std::make_unique<PhysicalControls> (p.apvts, prefix);
            physical[(size_t) i]->setColour (oscColour (i));
            auto& physicalControls = *physical[(size_t) i];
            addChildComponents (physicalControls.stiffness, physicalControls.pickup, physicalControls.click, physicalControls.excitePos,
                                physicalControls.hardness, physicalControls.pickPos, physicalControls.slap,
                                physicalControls.bowPressure, physicalControls.bowSpeed,
                                physicalControls.bridgeBuzz, physicalControls.fretRattle,
                                physicalControls.hammer, physicalControls.couple,
                                physicalControls.damper, physicalControls.registerMap,
                                physicalControls.epDistance, physicalControls.epPosition,
                                physicalControls.fbGain, physicalControls.fbDistance,
                                physicalControls.modalSize, physicalControls.modalScale,
                                physicalControls.resAmount, physicalControls.resOn, physicalControls.resBoard);
            physicalControls.resAmount.setIdentityColour (juce::Colour (0xffe9724c));
            physicalControls.resOn.setSwitchColour (juce::Colour (0xffe9724c));
            physicalControls.resOn.setPackedName (ToggleControl::NamePlace::leftFlush);
            physicalControls.resAmount.setInlineKnob (true);
            physicalControls.resBoard.setCompactLayout (true);
            // The card's one inline style, as the string's DECAY and DAMP.
            for (auto* knob : { &physicalControls.stiffness, &physicalControls.pickup, &physicalControls.click, &physicalControls.excitePos, &physicalControls.hardness,
                                &physicalControls.pickPos, &physicalControls.bowPressure, &physicalControls.bowSpeed, &physicalControls.bridgeBuzz,
                                &physicalControls.fretRattle, &physicalControls.hammer, &physicalControls.couple, &physicalControls.damper,
                                &physicalControls.registerMap, &physicalControls.epDistance, &physicalControls.epPosition, &physicalControls.fbGain,
                                &physicalControls.fbDistance, &physicalControls.modalSize, &physicalControls.modalScale })
                knob->setInlineKnob (true);
            physicalControls.slap.setInlineLabel (true);
            // (The short names the grid has room for, as the list names them.)
            physicalControls.bridgeBuzz.setLabelText ("BUZZ");
            physicalControls.fretRattle.setLabelText ("RATTLE");
            physicalControls.excitePos.setLabelText ("POSITION");
            physicalControls.couple.setLabelText ("COUPLE");
            // (Review 23's names: what each does to the sound; the parameters keep their ids and tooltips.)
            controls[(size_t) i]->stringDecay.setLabelText ("RING TIME");
            controls[(size_t) i]->stringDamp.setLabelText ("DARKEN");

            // The card's controls for each entry of the shared physical list.
            auto& osc = *controls[(size_t) i];
            auto& lookup = physicalLookup[(size_t) i];
            lookup["_string_decay"] = &osc.stringDecay;
            lookup["_string_damp"] = &osc.stringDamp;
            lookup["_string_sustain"] = &osc.stringSustain;
            lookup["_excite"] = &osc.excite;
            lookup["_string_stiffness"] = &physicalControls.stiffness;
            lookup["_register"] = &physicalControls.registerMap;
            lookup["_damper"] = &physicalControls.damper;
            lookup["_couple"] = &physicalControls.couple;
            lookup["_string_slap"] = &physicalControls.slap;
            lookup["_string_excite_pos"] = &physicalControls.excitePos;
            lookup["_string_pick_hardness"] = &physicalControls.hardness;
            lookup["_string_pick_pos"] = &physicalControls.pickPos;
            lookup["_hammer_hard"] = &physicalControls.hammer;
            lookup["_bow_pressure"] = &physicalControls.bowPressure;
            lookup["_bow_speed"] = &physicalControls.bowSpeed;
            lookup["_fb_gain"] = &physicalControls.fbGain;
            lookup["_fb_distance"] = &physicalControls.fbDistance;
            lookup["_modal_size"] = &physicalControls.modalSize;
            lookup["_modal_scale"] = &physicalControls.modalScale;
            lookup["_string_pickup"] = &physicalControls.pickup;
            lookup["_string_click"] = &physicalControls.click;
            lookup["_bridge_buzz"] = &physicalControls.bridgeBuzz;
            lookup["_fret_rattle"] = &physicalControls.fretRattle;
            lookup["_ep_distance"] = &physicalControls.epDistance;
            lookup["_ep_position"] = &physicalControls.epPosition;
        }

        for (int i = 0; i < 6; ++i)
            symNotes[(size_t) i] = std::make_unique<KnobControl> (p.apvts, "sym_note" + juce::String (i + 1),
                                                                    "NOTE " + juce::String (i + 1));

        for (auto& item : controls)
        {
            auto& osc = *item;
            addChildComponents (osc.grainPosition, osc.grainScan, osc.grainFreeze, osc.grainSize, osc.grainDensity,
                                osc.grainSpray, osc.grainPitch, osc.grainSpread, osc.grainLive,
                                osc.spectral, osc.frameBlend, osc.spectralAmt, osc.warp, osc.uniMode, osc.scale, osc.scaleRoot,
                                osc.warpAmt, osc.uniBlend, osc.uniFrame, osc.uniWarp, osc.warp2, osc.warp2Amt);
            addChildComponents (osc.on, osc.mode, osc.table, osc.excite,
                                osc.level, osc.pan, osc.semi, osc.fine,
                                osc.unison, osc.detune, osc.spread, osc.stringDecay,
                                osc.stringDamp, osc.stringSustain, osc.sampleTuned,
                                osc.sampleLoop, osc.sampleReverse, osc.sampleLoopOwn, osc.sampleSnap, osc.sampleLoopXfade, osc.sampleStart,
                                osc.sampleEnd, osc.sampleFadeIn, osc.sampleFadeOut, osc.sampleRoot,
                                osc.sampleSync, osc.sampleBpm, osc.sampleStretch, osc.samplePlayback, osc.samplePingPong, osc.sampleStartRandom, osc.sampleStartSafe, osc.sampleQuality,
                                osc.chord, osc.ampEnv, osc.tune, osc.ratio, osc.fixedHz,
                                osc.egOut, osc.trim, osc.feedback, osc.feedbackType);
        }

        for (int i = 0; i < OscillatorIds::count; ++i)
        {
            const juce::String prefix (OscillatorIds::prefixes[(size_t) i]);
            auto& osc = *controls[(size_t) i];
            auto& card = *aux[(size_t) i];

            // The card's grid: knobs with their name and value to the right
            // of the dial, menus 18 px high under a small name.
            for (auto* knob : cardKnobs (osc))
                knob->setInlineKnob (true);
            for (auto* menu : { &osc.warp, &osc.warp2, &osc.spectral, &osc.tune, &osc.ampEnv, &osc.uniMode, &osc.scale, &osc.scaleRoot,
                                &osc.chord, &osc.excite, &osc.table, &osc.frameBlend, &osc.feedbackType, &osc.mode, &osc.sampleSync, &osc.sampleStretch,
                                &osc.samplePlayback, &osc.sampleQuality })
                menu->setCompactLayout (true);
            for (auto* toggle : { &osc.sampleTuned, &osc.sampleLoop, &osc.sampleReverse, &osc.sampleLoopOwn, &osc.sampleSnap, &osc.samplePingPong, &osc.sampleStartSafe, &osc.grainLive, &osc.grainFreeze })
                toggle->setInlineLabel (true);
            osc.on.setBareSwitch (true);
            osc.on.setSwitchColour (oscColour (i));
            // The type menu picks through the processor (one undo step; an
            // operator's tuning goes when it leaves FM / DX7).
            OscRole::bindModeMenu (osc.mode, processorRef, i);

            // The short names the grid has room for (the tooltips keep the full ones).
            osc.warpAmt.setLabelText ("AMT");
            osc.warp2Amt.setLabelText ("AMT");
            osc.spectralAmt.setLabelText ("AMT");
            osc.unison.setLabelText ("VOICES");
            osc.uniMode.setLabelText ("MODE");

            // An amount whose stage is Off keeps its place and shows a faded dash.
            osc.warpAmt.setDashWhen ([this, prefix] { return readChoice (prefix + "_warp") == 0; });
            osc.warp2Amt.setDashWhen ([this, prefix] { return readChoice (prefix + "_warp2") == 0; });
            osc.spectralAmt.setDashWhen ([this, prefix] { return readChoice (prefix + "_spectral") == 0; });
            // The sample's BPM counts only when SYNC asks for it (a length
            // gives the tempo itself).
            osc.sampleBpm.setDashWhen ([this, prefix] { return readChoice (prefix + "_sample_sync") != SampleTempo::bpm; });

            addChildComponent (card.stringView);
            card.stringView.setColour (oscColour (i));
            card.stringView.setCompact (true);
            addChildComponent (card.opEnvGraph);
            card.opEnvGraph.setReadOnly (true);
            card.opEnvGraph.setCompact (true);
            card.opEnvGraph.onOpen = [this, i]
            {
                if (auto* editor = findParentComponentOfClass<IlanaSynthAudioProcessorEditor>())
                    editor->showOperatorEnvelope (i);
            };
            card.spreadView.setColour (oscColour (i));
            card.partials.setColour (oscColour (i));
            addChildComponent (card.partials);
            card.status.setColour (oscColour (i));
            card.status.onClick = [i]
            {
                if (FmOperatorInfo::hooks().openOperator != nullptr)
                    FmOperatorInfo::hooks().openOperator (i);
            };
            addChildComponent (card.spreadView);
            addChildComponent (card.status);

            // The packed header and panels (review 23).
            const auto family = oscColour (i);
            card.typeBar.setColour (family);
            card.typeBar.setItems ({ "WAVETABLE", "PHYSICAL", "SAMPLE", "GRANULAR", "LIVE", "FM / DX7" },
                                   { "A table of waveforms: pick a frame, warp it, stack voices",
                                     "A plucked, struck or bowed string, a tine or a reed",
                                     "A recording, a multisample or an SF2 / SFZ",
                                     "A cloud of tiny grains cut from a sample",
                                     "The audio input, played as an oscillator",
                                     "An operator: a sine tuned by ratio, on its OP ENV" });
            card.typeBar.getChosen = [this, i]
            {
                const auto mode = getMode (i);
                return mode == OscMode::fmOperator ? 5 : mode;
            };
            card.typeBar.onChoose = [this, i] (int segment)
            {
                const int modes[] { OscMode::wavetable, OscMode::physical, OscMode::sample, OscMode::granular, OscMode::live, OscMode::fmOperator };
                OscRole::chooseMode (processorRef, i, modes[juce::jlimit (0, 5, segment)]);
                updateModeVisibility();
                updateEnabled();
            };
            card.routeBar.setColour (family);
            card.routeBar.setEqual (false);
            card.routeBar.setItems ({ "AUTO", "F1", "F2", "BOTH", "NONE" },
                                    { "Follows the Serial / Parallel switch (into Filter 1 when serial, both when parallel)",
                                      "Through Filter 1 only", "Through Filter 2 only", "Through both filters", "Straight to the output, past the filters" });
            card.routeBar.setTooltip ("Which filter this oscillator goes through");
            card.routeBar.getChosen = [this, i] { return routeToSegment (readChoice (juce::String (OscillatorIds::prefixes[(size_t) i]) + "_route")); };
            card.routeBar.onChoose = [this, i] (int segment)
            {
                if (auto* parameter = processorRef.apvts.getParameter (juce::String (OscillatorIds::prefixes[(size_t) i]) + "_route"))
                    processorRef.performEdit ("OSC " + juce::String (i + 1) + " filter route", [parameter, segment]
                    {
                        parameter->beginChangeGesture();
                        HandEdit::set (*parameter, parameter->convertTo0to1 ((float) segmentToRoute (segment)));
                        parameter->endChangeGesture();
                    });
            };
            card.outBar.setPart (OscStatusView::Part::barOnly);
            for (auto* step : { &card.prevTable, &card.nextTable })
            {
                step->setColour (juce::TextButton::buttonColourId, IlanaTheme::Ui::raised);
                step->setColour (juce::TextButton::textColourOffId, IlanaTheme::Ui::text);
            }
            card.prevTable.setTooltip ("The previous wavetable in the list");
            card.nextTable.setTooltip ("The next wavetable in the list");
            card.prevTable.onClick = [this, i] { stepHeader (i, -1); };
            card.nextTable.onClick = [this, i] { stepHeader (i, 1); };
            card.exciterPills.setColour (family);
            card.exciterPills.setItems (tintedExciterIcons());
            // (The six types, 2026-11-11: an icon picks its type's first engine, the modal one where there is one;
            // a click on the type in use keeps its engine.)
            card.exciterPills.getChosen = [this, i] { return Exciters::typeOf (readChoice (juce::String (OscillatorIds::prefixes[(size_t) i]) + "_excite")); };
            card.exciterPills.onChoose = [this, i] (int type)
            {
                const auto now = readChoice (juce::String (OscillatorIds::prefixes[(size_t) i]) + "_excite");
                if (Exciters::typeOf (now) != type)
                    chooseExciter (i, Exciters::types()[(size_t) type].engines.front());
            };
            addChildComponent (card.exciterPills);
            // The type's engine switch (MODAL / the older waveguide ones), minilogue style.
            card.exciterSwitch.setColour (family);
            card.exciterSwitch.setTooltip ("Which engine plays this exciter type: MODAL is the measured instrument, the others the older waveguide models");
            card.exciterSwitch.getChosen = [this, i] { return Exciters::positionOf (readChoice (juce::String (OscillatorIds::prefixes[(size_t) i]) + "_excite")); };
            card.exciterSwitch.onChoose = [this, i] (int position)
            {
                const auto& engines = Exciters::types()[(size_t) Exciters::typeOf (readChoice (juce::String (OscillatorIds::prefixes[(size_t) i]) + "_excite"))].engines;
                if (position >= 0 && position < (int) engines.size())
                    chooseExciter (i, engines[(size_t) position]);
            };
            addChildComponent (card.exciterSwitch);
            addChildComponent (card.typeBar);
            addChildComponent (card.routeBar);
            addChildComponent (card.outBar);
            addChildComponent (card.prevTable);
            addChildComponent (card.nextTable);

            addChildComponent (waveDisplay (i));
            scrubbers[(size_t) i].setColour (oscColour (i));
            scrubberAttachments.push_back (std::make_unique<HeldSliderAttachment> (
                p.apvts, prefix + "_frame", scrubbers[(size_t) i]));
            addChildComponent (scrubbers[(size_t) i]);
            setupLoadButton (loadButton (i), prefix + "_table", 0);
            addChildComponent (loadButton (i));
            auto& edit = *editButtons[(size_t) i];
            edit.setTooltip ("Edit this wavetable: draw frames, set harmonics, formulas and morphs.\n"
                             "A factory table is copied into one of the patch's 16 tables first.");
            edit.onClick = [this, i] { openTableEditor (i); };
            addChildComponent (edit);
            auto& bounce = *bounceButtons[(size_t) i];
            bounce.setTooltip ("Resample: play the whole patch (optionally with its effects) and put the result on this "
                               "oscillator: one note as a tuned sample or a wavetable, or a multisample (several notes "
                               "and velocity layers, one zone each). The result is saved inside the patch.");
            bounce.onClick = [this, i] { showBounceMenu (i); };
            addChildComponent (bounce);

            // The header's actions read as buttons, not as tabs (UI review 6,
            // V40): a raised box at the controls' height.
            for (auto* button : { &loadButton (i), &edit, &bounce })
                styleHeaderButton (*button);

            // The Operator Env has one editor, on FM's operator card; here a
            // picture of it and a link there (UI review 8, S8-4).
            styleJumpLink (card.opEnvButton, "OP ENV");
            card.opEnvButton.setTooltip ("This operator plays its OP ENV: edit it on the FM page");
            card.opEnvButton.onClick = [this, i]
            {
                if (auto* editor = findParentComponentOfClass<IlanaSynthAudioProcessorEditor>())
                    editor->showOperatorEnvelope (i);
            };
            addChildComponent (card.opEnvButton);

            // The header's x removes the oscillator (ilana 2026-10-26: "an easier way to ... delete oscs").
            card.removeButton.setTooltip ("Remove this oscillator (undo brings it back). Drag the header to move the card; right-click it to duplicate");
            card.removeButton.onClick = [this, i] { removeOscillatorCard (i); };
            styleHeaderButton (card.removeButton);
            card.removeButton.getProperties().set ("packedButton", true);
            addChildComponent (card.removeButton);
            card.moreButton.setTooltip ("This oscillator's menu: switch it off, duplicate, remove, copy, paste, init or recolour it");
            card.moreButton.onClick = [this, i] { showOscMenu (i, &aux[(size_t) i]->moreButton); };
            styleHeaderButton (card.moreButton);
            card.moreButton.getProperties().set ("packedButton", true);
            addChildComponent (card.moreButton);

            // OCT - and OCT +: SEMI down or up by twelve (no parameter of their own), greyed at the end of its range.
            for (auto* octave : { &card.octDown, &card.octUp })
            {
                styleHeaderButton (*octave);
                octave->getProperties().set ("packedButton", true);
                addChildComponent (*octave);
            }
            card.octDown.setTooltip ("OCT -\nOne octave down: SEMI less twelve.");
            card.octUp.setTooltip ("OCT +\nOne octave up: SEMI plus twelve.");
            card.octDown.onClick = [this, i] { stepOctave (i, -1); };
            card.octUp.onClick = [this, i] { stepOctave (i, 1); };
            card.frameTag.setTooltip ("The frame of the table playing now (modulation included). Drag across the picture to move FRAME");
            card.frameTag.setInterceptsMouseClicks (false, false);
            addChildComponent (card.frameTag);
            // The header's exciter (a Physical card, UI review 31, item 16): the menu picks through the processor as the
            // icons do (one undo step, Modal Piano's own starting values).
            osc.excite.setPopupOverride ([this, i]
            {
                auto& box = controls[(size_t) i]->excite.getComboBox();
                juce::PopupMenu menu;
                for (const auto& [group, members] : Exciters::groups())
                {
                    menu.addSectionHeader (group);
                    for (const auto excite : members)
                        menu.addItem (excite + 1, Exciters::name (excite), true, box.getSelectedId() == excite + 1);
                }
                juce::Component::SafePointer<OscPage> safe (this);
                menu.showMenuAsync (IlanaTheme::menuOptions (&box), [safe, i] (int result)
                {
                    if (safe != nullptr && result > 0)
                        safe->chooseExciter (i, result - 1);
                });
            });

            card.sampleLoadButton.setButtonText ("LOAD...");
            card.sampleLoadButton.setTooltip ("Load a sample or an SF2 / SFZ multisample, or pick a factory sample.  You can also drop a .wav or .sfz file on the picture");
            card.sampleLoadButton.onClick = [this, i] { waveDisplay (i).showSampleMenu (aux[(size_t) i]->sampleLoadButton); };
            styleHeaderButton (card.sampleLoadButton);
            addChildComponent (card.sampleLoadButton);

            // The sample's name in the header, a menu button as the table's is (a click is LOAD's menu).
            card.sampleNameButton.setTooltip ("The sample this oscillator plays. Click to load another or pick a factory sample");
            card.sampleNameButton.ownMenu = [this, i] { waveDisplay (i).showSampleMenu (aux[(size_t) i]->sampleNameButton); };
            addChildComponent (card.sampleNameButton);
            addChildComponent (card.xfadeBar);

            // Roadmap step 44: the sample (a resampled sound too) out as a WAV.
            card.sampleSliceButton.setButtonText ("SLICE");
            card.sampleSliceButton.setTooltip ("Cut the sample into slices, each on its own key: by transients, by beat (equal parts) or at markers you place. "
                                               "Right-click the wave for the same choices; right-click a slice to play it backwards");
            card.sampleSliceButton.onClick = [this, i] { waveDisplay (i).showSliceMenu (aux[(size_t) i]->sampleSliceButton); };
            styleHeaderButton (card.sampleSliceButton);
            addChildComponent (card.sampleSliceButton);

            card.sampleExportButton.setButtonText ("EXPORT");
            card.sampleExportButton.setTooltip ("Save this sample as a WAV file: the played range (START to END, with REVERSE and the "
                                                "fades, as the card plays it) or the whole sample. A resampled sound is saved the same way.");
            card.sampleExportButton.onClick = [this, i] { showExportMenu (i); };
            styleHeaderButton (card.sampleExportButton);
            addChildComponent (card.sampleExportButton);

            // Roadmap step 36: the zone map editor.
            card.sampleZonesButton.setButtonText ("ZONES");
            card.sampleZonesButton.setTooltip ("Edit the zone map: drag each zone's keys and velocities, set its root note and level, "
                                               "add samples, hear a zone, and choose what plays outside the zones, round robin and "
                                               "velocity blending.");
            card.sampleZonesButton.onClick = [this, i]
            {
                if (auto* editor = findParentComponentOfClass<IlanaSynthAudioProcessorEditor>())
                    editor->openZoneEditor (i, oscColour (i));
            };
            styleHeaderButton (card.sampleZonesButton);
            addChildComponent (card.sampleZonesButton);

            // Step 29: DETECT finds the sample's pitch and sets ROOT to it.
            card.sampleDetectButton.setButtonText ("DETECT");
            card.sampleDetectButton.setTooltip ("Find the pitch of the sample and set ROOT to it. You can still change ROOT by hand");
            card.sampleDetectButton.onClick = [this, i]
            {
                const auto message = processorRef.detectSampleRoot (i);
                // Found: the ROOT knob shows the note. Otherwise say why not.
                if (! message.startsWith ("Root set"))
                    ConfirmOverlay::tell (nullptr, "Detect root note", message);
            };
            styleHeaderButton (card.sampleDetectButton);
            addChildComponent (card.sampleDetectButton);
        }

        // The TABLE lists open the wavetable browser.
        for (int i = 0; i < OscillatorIds::count; ++i)
        {
            auto* control = &controls[(size_t) i]->table;
            const auto id = juce::String (OscillatorIds::prefixes[(size_t) i]) + "_table";
            control->setPopupOverride ([this, i, control, id]
            {
                const auto colour = oscColour (i);
                juce::Component::SafePointer<OscPage> safe (this);
                TableBrowser::show (processorRef, id, colour, control->getComboBox(), [this, i] { loadButton (i).triggerClick(); },
                                    [safe, id] (const juce::File& file)
                                    {
                                        if (safe != nullptr)
                                            safe->loadTableFile (id, 0, file, Wavetable::LoadMode::Automatic);
                                    });
            });
        }

        // The strip under the oscillators: voice, stereo, noise, sub, strings
        // and soundboard in one card, no tabs.
        voiceSpread = std::make_unique<KnobControl> (p.apvts, "voice_spread", "SPREAD");
        unisonRandom = std::make_unique<KnobControl> (p.apvts, "unison_random", "PHASE");
        // The oscillators' analogue drift (the vector pad's drift is WANDER:
        // UI review 6, I6-25).
        drift = std::make_unique<KnobControl> (p.apvts, "drift", "DRIFT");
        // A random offset per note, up to 40 ct (LOOSE), sharp or flat or flat only.
        tuneLoose = std::make_unique<KnobControl> (p.apvts, "tune_loose", "LOOSE");
        // The switch is the sub's alone, and says so; the noise has its
        // own level and colour beside it (V8-14, V8-15).
        subOscOn = std::make_unique<ToggleControl> (p.apvts, "subosc_on", "SUB");
        subOscLevel = std::make_unique<KnobControl> (p.apvts, "subosc_level", "LEVEL", IlanaTheme::accent(), true);
        noiseStrip = std::make_unique<KnobControl> (p.apvts, "noise_level", "LEVEL", IlanaTheme::Ui::text2, false);
        noiseColourStrip = std::make_unique<KnobControl> (p.apvts, "noise_color", "COLOUR", IlanaTheme::Ui::text2, false);
        addChildComponents (subShape, subOctave, noiseType, *subOscLevel, *noiseStrip, *noiseColourStrip, *subOscOn, *voiceSpread, *unisonRandom, *drift, *tuneLoose,
                            symOn, symAmount, symDecay, symCount, symManual, looseBoth,
                            sbOn, sbModel, sbMix, sbTone, sbSize, stretch, pedalRes, mechKey, mechDamper, mechPedal);
        // The strings' six notes live in the tuning popover (MANUAL TUNING's chevron opens it).
        for (auto& note : symNotes)
            tuningPopover.addAndMakeVisible (*note);
        addChildComponent (tuningPopover);
        sbOn.showAsSwitch();

        for (auto* knob : stripKnobs())
        {
            knob->setInlineKnob (true);
            knob->setCapDialLikeRings (true);
        }
        for (auto* menu : { &subShape, &subOctave, &sbModel, &noiseType })
            menu->setCompactLayout (true);
        // Under its OCTAVE name the menu reads "-1" / "-2", as the mockup's
        // (re-selected so the box shows the new text, as the exciter menu does).
        {
            auto& box = subOctave.getComboBox();
            const auto selectedId = box.getSelectedId();
            for (int item = 0; item < box.getNumItems(); ++item)
                box.changeItemText (box.getItemId (item), box.getItemText (item).upToFirstOccurrenceOf (" ", false, false));
            box.setSelectedId (0, juce::dontSendNotification);
            box.setSelectedId (selectedId, juce::dontSendNotification);
        }
        symManual.setInlineLabel (true);
        looseBoth.setInlineLabel (true);
        // (The one-row strip, ilana's mockup 2026-10-22: each card's name in its header, its switch at the header's right.)
        for (auto* group : { subOscOn.get(), &symOn, &sbOn })
            group->setBareSwitch (true);
        subOscOn->getButton().setTooltip ("Switch the sub oscillator on or off");
        symOn.getButton().setTooltip ("Sympathetic strings: shared drone strings that ring with everything you play");
        sbOn.getButton().setTooltip ("The acoustic keys' body: soundboard, stretch tuning, sustain pedal (CC64) resonance and the action's noises");

        tuneButton.setTooltip ("The sympathetic strings' six notes (with Manual tuning on)");
        tuneButton.onClick = [this] { showTuning (! tuningPopover.isVisible() || tuningGrow.isClosing()); };
        tuningPopover.isOwnButton = [this] (juce::Component* c) { return c == &tuneButton || tuneButton.isParentOf (c) || c == &symManual || symManual.isParentOf (c); };
        tuningPopover.onClose = [this] { showTuning (false); };
        styleHeaderButton (tuneButton);
        addChildComponent (tuneButton);
        // Switching Manual tuning on opens its notes.
        symManual.getButton().onClick = [this]
        {
            if (symManual.getButton().getToggleState())
                showTuning (true);
            else
                showTuning (false);
        };

        // (Not drawn: the tests pick an oscillator by this list, as they did by the old tabs.)
        oscTabs.setName ("OSC tabs");
        oscTabs.onPick = [this] (int osc) { selectOscillator (osc); };
        addChildComponent (oscTabs);

        for (const auto* prefix : OscillatorIds::prefixes)
            for (const auto* suffix : listenedSuffixes)
                processorRef.apvts.addParameterListener (juce::String (prefix) + suffix, this);

        for (const auto* id : listenedIds)
            processorRef.apvts.addParameterListener (id, this);

        // Controls that do nothing in the oscillator's current settings dim
        // (one rule for every page, EffectRules).
        for (int i = 0; i < OscillatorIds::count; ++i)
        {
            const juce::String prefix (OscillatorIds::prefixes[(size_t) i]);
            auto& osc = *controls[(size_t) i];
            effectRules.add (osc.spectralAmt, effectRules.choiceIsNot (prefix + "_spectral", 0), "SPECTRAL is Off");
            effectRules.add (osc.warpAmt, effectRules.choiceIsNot (prefix + "_warp", 0), "WARP is Off");
            effectRules.add (osc.scaleRoot, effectRules.choiceIsNot (prefix + "_scale", 0), "SCALE is Off");

            effectRules.add (osc.detune, effectRules.isAbove (prefix + "_unison", 1.5f), "UNISON is 1");
            // Grains have no unison blend or spread: the knobs keep their
            // columns, dimmed, with a dash for the value.
            for (auto* knob : { &osc.uniBlend, &osc.uniFrame, &osc.uniWarp, &osc.spread })
            {
                effectRules.add (*knob, [this, i, voices = effectRules.isAbove (prefix + "_unison", 1.5f)] { return voices() && getMode (i) != 3; },
                                 "UNISON is 1 (a Granular oscillator has no unison blend or spread)");
                knob->setDashWhen ([this, i] { return getMode (i) == 3; });
            }

            // The sample's own controls dim until there is a sample (S14-3).
            for (juce::Component* control : { (juce::Component*) &osc.sampleLoop, (juce::Component*) &osc.sampleReverse, (juce::Component*) &osc.sampleSnap, (juce::Component*) &osc.sampleStart,
                                              (juce::Component*) &osc.sampleEnd, (juce::Component*) &osc.sampleFadeIn, (juce::Component*) &osc.sampleFadeOut,
                                              (juce::Component*) &osc.sampleSync, (juce::Component*) &osc.sampleBpm, (juce::Component*) &osc.sampleStretch,
                                              (juce::Component*) &osc.samplePlayback, (juce::Component*) &osc.sampleStartRandom, (juce::Component*) &osc.sampleQuality })
                effectRules.add (*control, [this, i]
                                 {
                                     const auto* sample = processorRef.getSampleForOsc (i);
                                     return sample != nullptr && sample->getNumSamples() >= 2;
                                 },
                                 "load a sample first");

            // Step 29: ROOT is for a plain sample; a multisample keeps its zone roots.
            effectRules.add (osc.sampleRoot, [this, i]
                             {
                                 const auto* sample = processorRef.getSampleForOsc (i);
                                 return sample != nullptr && sample->getNumSamples() >= 2 && sample->zones.empty();
                             },
                             "load a plain sample (a multisample has a root per zone)");

            // Step 27: LOOP PTS only acts while LOOP is on.
            effectRules.add (osc.sampleLoopOwn, [this, i, loopOn = effectRules.isOn (prefix + "_sample_loop")]
                             {
                                 const auto* sample = processorRef.getSampleForOsc (i);
                                 return sample != nullptr && sample->getNumSamples() >= 2 && loopOn();
                             },
                             "turn LOOP on (and load a sample) first");
            // Step 34: ping-pong turns the loop, so it needs one: LOOP or a Sustain Loop.
            effectRules.add (osc.samplePingPong, [this, i, loopOn = effectRules.isOn (prefix + "_sample_loop"), prefix]
                             {
                                 const auto* sample = processorRef.getSampleForOsc (i);
                                 const auto playback = juce::roundToInt (readFloat (prefix + "_sample_playback"));
                                 return sample != nullptr && sample->getNumSamples() >= 2 && playback != 1 && (loopOn() || playback == 2);
                             },
                             "turn LOOP on or pick Sustain Loop (and load a sample) first");
            // Step 35: TRANSIENT SAFE moves a random start, so it needs one.
            effectRules.add (osc.sampleStartSafe, [this, i, prefix]
                             {
                                 const auto* sample = processorRef.getSampleForOsc (i);
                                 return sample != nullptr && sample->getNumSamples() >= 2 && readFloat (prefix + "_sample_start_rand") > 0.0f;
                             },
                             "turn RANDOM START up first");
            // Step 28: the crossfade blends the loop's wrap, so it needs LOOP too.
            effectRules.add (osc.sampleLoopXfade, [this, i, loopOn = effectRules.isOn (prefix + "_sample_loop")]
                             {
                                 const auto* sample = processorRef.getSampleForOsc (i);
                                 return sample != nullptr && sample->getNumSamples() >= 2 && loopOn();
                             },
                             "turn LOOP on (and load a sample) first");
        }

        // One way to add an oscillator here: the dashed row under the last card
        // (UI review 6, S33).
        addButton.setTooltip ("Add the next oscillator, switched on");
        addButton.onClick = [this] { addOscillatorOfType (-1); };
        addChildComponent (addButton);
        // FM / DX7 has its own way in (an operator: a sine tuned by ratio on
        // the Operator EG), beside the plain one.
        addFmButton.setTooltip ("Add the next oscillator as an FM / DX7 operator: a sine tuned by ratio, on its OP ENV");
        addFmButton.onClick = [this] { addOscillatorOfType (OscMode::fmOperator); };
        addChildComponent (addFmButton);
        // On PLAY, with room under one or two cards, both buttons sit on the drop tile.
        addChildComponent (dropTile);
        dropTile.onFileDropped = [this] (const juce::File& file) { addOscillatorFromFile (file); };

        lastRevealVersion = processorRef.getRevealVersion();
        updateModeVisibility();
        updateEnabled();
        startTimerHz (5);
        IlanaTheme::uiScaleListeners().push_back (this);
    }

void OscPage::uiScaleChanged ()
{
    if (getWidth() > 0 && ! juce::approximatelyEqual (laidOutScale, IlanaTheme::uiScaleRef()))
    {
        laidOutScale = IlanaTheme::uiScaleRef();
        layoutPage();
        repaint();
    }
}

OscPage::~OscPage ()
{
    IlanaTheme::identityColourListeners (&processorRef).remove (this);
    auto& listeners = IlanaTheme::uiScaleListeners();
    listeners.erase (std::remove (listeners.begin(), listeners.end(), static_cast<IlanaTheme::UiScaleListener*> (this)), listeners.end());
    for (const auto* prefix : OscillatorIds::prefixes)
        for (const auto* suffix : listenedSuffixes)
            processorRef.apvts.removeParameterListener (juce::String (prefix) + suffix, this);

    for (const auto* id : listenedIds)
        processorRef.apvts.removeParameterListener (id, this);
}

void OscPage::identityColoursChanged ()
{
    for (int i = 0; i < OscillatorIds::count; ++i)
    {
        const auto colour = oscColour (i);
        auto& osc = *controls[(size_t) i];
        auto& card = *aux[(size_t) i];
        osc.setColour (colour);
        osc.on.setSwitchColour (colour);
        physical[(size_t) i]->setColour (colour);
        waveDisplay (i).setTraceColour (colour);
        for (auto* view : { &card.status, &card.outBar })
            view->setColour (colour);
        card.stringView.setColour (colour);
        card.spreadView.setColour (colour);
        card.partials.setColour (colour);
        card.typeBar.setColour (colour);
        card.routeBar.setColour (colour);
        scrubbers[(size_t) i].setColour (colour);
    }

    resized(); // (the packed layout sets the card switches' colours)
    repaint();
}

void OscPage::parameterChanged (const juce::String&, float)
{
    // Parameter changes can arrive on the audio thread (host automation),
    // so defer the GUI work to the message thread.
    triggerAsyncUpdate();
}

void OscPage::handleAsyncUpdate ()
{
    updateModeVisibility();
    updateEnabled();
    // (updateEnabled lights every control its mode uses; the effect rules dim the ones that do nothing
    // right now. Apply them here too, not only on the next timer tick, so nothing flashes lit.)
    effectRules.apply();
}

void OscPage::timerCallback ()
{
    if (bouncingOsc >= 0)
        updateBounce();

    if (! isVisible())
        return;

    if (const auto version = processorRef.getRevealVersion(); version != lastRevealVersion)
    {
        lastRevealVersion = version;
        updateModeVisibility();
        updateEnabled();
    }
    else
    {
        updateTabItems();

        if (layoutKey() != shownKey)
            updateModeVisibility();
        else
            updateCardPictures();
    }

    effectRules.apply();

    // The header line is laid out from its menus' words (layoutCardHeader): a new table or blend lays it out again.
    juce::String words;
    for (const auto& each : controls)
        words << each->table.getComboBox().getText() << '|' << each->frameBlend.getComboBox().getText() << '|' << each->excite.getComboBox().getText() << '|';
    if (words != shownHeaderWords)
    {
        shownHeaderWords = words;
        resized();
    }

    // The TEMPO row's RENDERING note comes and goes with the renders.
    if (const auto rendering = processorRef.getStretchRendersPending() > 0; rendering != shownRendering)
    {
        shownRendering = rendering;
        repaint();
    }
}

void OscPage::paint (juce::Graphics& g)
{
    IlanaTheme::paintPageBackground (g, getLocalBounds());

    for (const auto& card : cards)
        paintOscCard (g, card);

    if (! embedded)
        paintStrip (g);
}

void OscPage::mouseDown (const juce::MouseEvent& event)
{
    dragOsc = -1;
    for (const auto& card : cards)
        if (card.header.contains (event.getPosition()))
        {
            if (event.mods.isPopupMenu() && event.x < card.bounds.getX() + 28)
                showColourPicker (card.osc);
            else if (event.mods.isPopupMenu())
                showOscMenu (card.osc);
            else if (cards.size() > 1)
                dragOsc = card.osc;
            return;
        }
}

void OscPage::mouseDrag (const juce::MouseEvent& event)
{
    if (dragOsc < 0 || (! dragging && event.getDistanceFromDragStart() < 5))
        return;

    dragging = true;
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
    {
        const auto inViewport = viewport->getLocalPoint (this, event.getPosition());
        viewport->autoScroll (inViewport.x, inViewport.y, 30, 12);
    }
    const auto position = dropPosition (event.y);
    if (position != dropAt)
    {
        dropAt = position;
        repaint();
    }
}

void OscPage::mouseUp (const juce::MouseEvent&)
{
    const auto osc = dragOsc, position = dropAt;
    const auto moved = dragging && position >= 0 && position != positionOf (osc);
    dragOsc = dropAt = -1;
    dragging = false;
    setMouseCursor (juce::MouseCursor::NormalCursor);
    repaint();

    if (moved)
    {
        const auto name = "OSC " + juce::String (osc + 1);
        auto& p = processorRef;
        auto landed = osc;
        p.performEdit ("Move " + name, [&p, &landed, osc, position] { landed = p.moveOscillator (osc, position); });
        selected = landed;
        updateModeVisibility();
        updateEnabled();
    }
}

void OscPage::mouseMove (const juce::MouseEvent& event)
{
    auto overHeader = false;
    for (const auto& card : cards)
        overHeader = overHeader || card.header.contains (event.getPosition());
    setMouseCursor (overHeader && cards.size() > 1 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
}

void OscPage::paintOverChildren (juce::Graphics& g)
{
    if (! dragging || dragOsc < 0)
        return;

    for (const auto& card : cards)
        if (card.osc == dragOsc)
        {
            g.setColour (oscColour (dragOsc));
            g.drawRoundedRectangle (card.bounds.toFloat().reduced (0.5f), 10.0f, 2.0f);
        }

    // The line between the cards it would land between (the gap's middle).
    if (dropAt < 0 || dropAt == positionOf (dragOsc))
        return;

    const auto target = dropAt > positionOf (dragOsc) ? dropAt + 1 : dropAt;
    const auto y = target < (int) cards.size() ? cards[(size_t) target].bounds.getY() - juce::jmax (1, gapNow()) / 2
                                               : cards.back().bounds.getBottom() + juce::jmax (1, gapNow()) / 2;
    const auto& first = cards.front().bounds;
    g.setColour (oscColour (dragOsc));
    g.fillRoundedRectangle (juce::Rectangle<float> ((float) first.getX() + 4.0f, (float) y - 1.5f, (float) first.getWidth() - 8.0f, 3.0f), 1.5f);
}

int OscPage::positionOf (int osc) const
{
    for (size_t i = 0; i < cards.size(); ++i)
        if (cards[i].osc == osc)
            return (int) i;
    return -1;
}

int OscPage::dropPosition (int y) const
{
    auto position = 0;
    for (const auto& card : cards)
        if (card.osc != dragOsc && y > card.bounds.getCentreY())
            ++position;
    return position;
}

void OscPage::duplicate (int osc)
{
    auto& p = processorRef;
    auto copy = -1;
    p.performEdit ("Duplicate OSC " + juce::String (osc + 1), [&p, &copy, osc] { copy = p.duplicateOscillator (osc); });
    if (copy >= 0)
        selected = copy;
    updateModeVisibility();
    updateEnabled();
}

std::vector<float> OscPage::scrollStops () const
{
    std::vector<float> stops;
    const auto half = (float) juce::jmax (1, gapNow()) * 0.5f;
    for (const auto& card : cards)
        stops.push_back (juce::jmax (0.0f, (float) card.bounds.getY() - half));
    return stops;
}

int OscPage::getMinimumHeight () const
{
    return contentHeight (minimumHeights());
}

int OscPage::referenceHeightFor (int shown) const
{
    // (Sized by the wavetable card PLAY's bands were approved under, 28 px warp rows and 12 px chip: the OSC tab's
    // cards are 6 px taller, and the oscillators scroll that little rather than the bands shrinking, ilana 2026-10-22.)
    const auto wavetableCard = 1 + cardHeaderHeight + panelTop + panelTitleH + (2 * 28 + 1 + 3 + 12) + panelTail + 1 + cardPad + 1;
    // (Never more than the three cards PLAY shows at once: a fourth card, and the add row under a third, scroll.)
    const auto counted = juce::jmin (shown, embeddedAddRowBelow);
    auto total = topNow() + (embedded ? 0 : stripHeight()) + bottomNow() + counted * (wavetableCard + gapNow());
    if (counted < embeddedAddRowBelow)
        total += addRowHeight + gapNow();
    return total;
}

void OscPage::resized ()
{
    laidOutScale = IlanaTheme::uiScaleRef();
    layoutPage();
}

void OscPage::selectOscillator (int osc)
{
    if (osc < 0 || osc >= OscillatorIds::count || ! processorRef.isOscillatorShown (osc))
        return;

    selected = osc;
    updateModeVisibility();
    updateEnabled();
    scrollTo (osc);
}

void OscPage::setEmbedded (bool shouldEmbed)
{
    if (embedded == shouldEmbed)
        return;

    embedded = shouldEmbed;
    updateModeVisibility();
}

void OscPage::addOscillatorFromFile (const juce::File& file)
{
    if (! file.existsAsFile() || ! canAdd())
        return;
    const auto before = numShown();
    addOscillatorOfType (-1);
    if (numShown() == before)
        return;
    juce::Component::SafePointer<OscPage> safeThis (this);
    const auto index = selected;
    juce::MessageManager::callAsync ([safeThis, index, file]
    {
        if (safeThis != nullptr)
            safeThis->waveDisplay (index).filesDropped ({ file.getFullPathName() }, 0, 0);
    });
}

void OscPage::addOscillatorOfType (int mode)
{
    for (int i = 0; i < OscillatorIds::count; ++i)
        if (! processorRef.isOscillatorShown (i))
        {
            processorRef.performEdit ((mode == OscMode::fmOperator ? "Add FM / DX7 OSC " : "Add OSC ") + juce::String (i + 1), [this, i, mode]
            {
                if (mode >= 0)
                    processorRef.addOscillator (i, mode);
                else
                    processorRef.addOscillator (i);
            });
            selected = i;
            break;
        }

    updateModeVisibility();
    updateEnabled();
    // The new card scrolls into view, then slides down and fades in.
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<OscPage> (this), osc = selected]
    {
        if (safe == nullptr)
            return;
        safe->scrollTo (osc);
        IlanaAnim::CardMotion::reveal (*safe, safe->getCardBounds (osc), [page = safe.getComponent()] (juce::Graphics& g)
                                       { IlanaTheme::paintPageBackground (g, page->getLocalBounds()); });
    });
}

void OscPage::removeOscillatorCard (int osc)
{
    auto picture = IlanaAnim::CardMotion::picture (*this, getCardBounds (osc));
    const auto area = getCardBounds (osc);
    auto& p = processorRef;
    p.performEdit ("Remove OSC " + juce::String (osc + 1), [&p, osc] { p.removeOscillator (osc); });
    updateModeVisibility();
    updateEnabled();
    IlanaAnim::CardMotion::collapse (*this, area, std::move (picture));
}

juce::Rectangle<int> OscPage::getCardBounds (int osc) const
{
    for (const auto& card : cards)
        if (card.osc == osc)
            return card.bounds;

    return {};
}

void OscPage::styleHeaderButton (juce::TextButton& button)
{
    button.setColour (juce::TextButton::buttonColourId, IlanaTheme::Ui::raised);
    button.setColour (juce::TextButton::textColourOffId, IlanaTheme::Ui::text);
}

auto OscPage::kindOf (int osc) const
     -> Kind
{
    switch (getMode (osc))
    {
        case 1: return Kind::physical;
        case 2: return Kind::sample;
        case 3: return Kind::grain;
        case 4: return Kind::live;
        case OscMode::fmOperator: return Kind::fm;
        default: return Kind::wavetable;
    }
}

auto OscPage::slotsFor (int index) const
     -> std::vector<Slot>
{
    auto& osc = *controls[(size_t) index];
    const auto kind = kindOf (index);
    const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
    std::vector<Slot> slots;
    const auto add = [&slots] (juce::Component& item, int row, int col, int span = 1) { slots.push_back ({ &item, row, col, span }); };
    switch (kind)
    {
        case Kind::wavetable:
        {
            // (Panels, review 23: the cells below are only the list of what shows;
            // layoutWavetablePanels places them; the table's menu is the header's.)
            add (osc.table, 0, 0);
            add (osc.frameBlend, 0, 0);
            add (osc.warp, 0, 0);
            add (osc.warpAmt, 0, 0);
            add (osc.spectral, 0, 0);
            add (osc.spectralAmt, 0, 0);
            add (osc.warp2, 0, 0);
            add (osc.warp2Amt, 0, 0);
            add (osc.level, 1, 0);
            add (osc.pan, 1, 0);
            add (osc.tune, 1, 0);
            const auto tuning = OscRole::tuning (processorRef, index);
            add (tuning == OscTuning::Ratio ? (juce::Component&) osc.ratio
                                            : tuning == OscTuning::Fixed ? (juce::Component&) osc.fixedHz : (juce::Component&) osc.semi, 1, 0);
            add (osc.fine, 1, 0);
            add (osc.ampEnv, 1, 0);
            add (osc.scale, 1, 0);
            if (readChoice (prefix + "_scale") != 0)
                add (osc.scaleRoot, 1, 0);
            add (osc.chord, 1, 0);
            add (osc.uniMode, 2, 0);
            add (osc.unison, 2, 0);
            add (osc.detune, 2, 0);
            add (osc.uniBlend, 2, 0);
            add (osc.spread, 2, 0);
            add (osc.uniFrame, 2, 0);
            add (osc.uniWarp, 2, 0);
            break;
        }
        case Kind::fm:
        {
            // Panels (review 23): the list of what shows; layoutFmPanels places it.
            // OUTPUT is the Operator EG's level; on another envelope the
            // oscillator's LEVEL stands there. An operator has no unison spread
            // (review 8, I8-15); a table's shapers show only while one is in use.
            const auto tuning = OscRole::tuning (processorRef, index);
            add (osc.table, 0, 0);
            add (osc.feedback, 0, 0);
            add (osc.feedbackType, 0, 0);
            add (osc.semi, 1, 0);
            add (osc.fine, 1, 0);
            if (tuning == OscTuning::Ratio)
                add (osc.ratio, 1, 0);
            if (tuning == OscTuning::Fixed)
                add (osc.fixedHz, 1, 0);
            add (osc.tune, 1, 0);
            add (osc.scale, 1, 0);
            if (readChoice (prefix + "_scale") != 0)
                add (osc.scaleRoot, 1, 0);
            add (osc.chord, 1, 0);
            add (OscRole::usesOperatorEg (processorRef, index) ? (juce::Component&) osc.egOut : (juce::Component&) osc.level, 2, 0);
            add (osc.pan, 2, 0);
            add (osc.ampEnv, 2, 0);
            // An operator has no unison (review 8, I8-15): on the Operator EG its VOICES knob
            // shows only once raised; on another envelope it stands in the last panel.
            if (! OscRole::usesOperatorEg (processorRef, index) || readFloat (prefix + "_unison") > 1.5f)
                add (osc.unison, 3, 0);
            if (! OscRole::usesOperatorEg (processorRef, index))
            {
                // (The whole unison, as the wavetable card's, so the panel is not left with one dial.)
                add (osc.uniMode, 3, 0);
                add (osc.detune, 3, 0);
                add (osc.uniBlend, 3, 0);
                add (osc.spread, 3, 0);
                const std::pair<ComboControl*, KnobControl*> shapers[] { { &osc.warp, &osc.warpAmt }, { &osc.warp2, &osc.warp2Amt },
                                                                        { &osc.spectral, &osc.spectralAmt } };
                for (const auto& [menu, amount] : shapers)
                    if (readChoice (prefix + juce::String (menu == &osc.warp ? "_warp" : menu == &osc.warp2 ? "_warp2" : "_spectral")) != 0)
                    {
                        add (*menu, 3, 0);
                        add (*amount, 3, 0);
                    }
            }
            break;
        }
        case Kind::physical:
        {
            // Panels (review 23): the list of what shows; layoutPhysicalPanels places it.
            const auto rows = physicalControlRows (juce::roundToInt (readFloat (prefix + "_excite")));
            const auto& lookup = physicalLookup[(size_t) index];
            for (const auto& row : rows)
                for (const auto& spec : row.second)
                {
                    const juce::String suffix (spec.suffix);
                    const auto found = lookup.find (suffix);
                    if (suffix != "_excite" && found != lookup.end() && processorRef.apvts.getParameter (prefix + suffix) != nullptr)
                        add (*found->second, 0, 0);
                }
            auto& phys = *physical[(size_t) index];
            add (phys.resAmount, 1, 0);
            add (phys.resOn, 1, 0);
            add (phys.resBoard, 1, 0);
            add (osc.level, 1, 0);
            add (osc.pan, 1, 0);
            add (osc.semi, 1, 0);
            add (osc.fine, 1, 0);
            add (osc.chord, 1, 0);
            add (osc.uniMode, 2, 0);
            add (osc.unison, 2, 0);
            add (osc.detune, 2, 0);
            add (osc.uniBlend, 2, 0);
            add (osc.spread, 2, 0);
            break;
        }
        case Kind::grain:
        {
            // Panels (review 23): the list of what shows; layoutGranularPanels places it.
            add (osc.grainPosition, 0, 0);
            add (osc.grainScan, 0, 0);
            add (osc.grainFreeze, 0, 0);
            add (osc.grainSize, 0, 0);
            add (osc.grainDensity, 0, 0);
            add (osc.grainSpray, 0, 0);
            add (osc.grainPitch, 0, 0);
            if (IlanaSynthAudioProcessor::isEffectBuild)
                add (osc.grainLive, 0, 0);
            add (osc.semi, 1, 0);
            add (osc.fine, 1, 0);
            add (osc.sampleTuned, 1, 0);
            add (osc.sampleReverse, 1, 0);
            add (osc.scale, 1, 0);
            if (readChoice (prefix + "_scale") != 0)
                add (osc.scaleRoot, 1, 0);
            add (osc.chord, 1, 0);
            add (osc.level, 2, 0);
            add (osc.pan, 2, 0);
            add (osc.ampEnv, 2, 0);
            // BLEND and SPREAD keep their places, dimmed with a dash: grains have no
            // unison blend or spread (controls dim in place); STEREO is the grains' own.
            add (osc.uniMode, 3, 0);
            add (osc.unison, 3, 0);
            add (osc.detune, 3, 0);
            add (osc.uniBlend, 3, 0);
            add (osc.spread, 3, 0);
            add (osc.grainSpread, 3, 0);
            break;
        }
        case Kind::live:
            // The input itself: no pitch, shape or unison.
            add (osc.level, 0, 0);
            add (osc.pan, 0, 1);
            add (osc.ampEnv, 0, 5);
            break;
        case Kind::sample:
            // Panels (review 23): the list of what shows; layoutSamplePanels places it.
            add (osc.sampleTuned, 0, 0);
            add (osc.sampleLoop, 0, 0);
            add (osc.sampleReverse, 0, 0);
            add (osc.sampleLoopOwn, 0, 0);
            add (osc.sampleSnap, 0, 0);
            add (osc.sampleLoopXfade, 0, 0);
            add (osc.semi, 1, 0);
            add (osc.fine, 1, 0);
            add (osc.sampleRoot, 1, 0);
            add (osc.scale, 1, 0);
            if (readChoice (prefix + "_scale") != 0)
                add (osc.scaleRoot, 1, 0);
            add (osc.chord, 1, 0);
            add (osc.level, 2, 0);
            add (osc.pan, 2, 0);
            add (osc.ampEnv, 2, 0);
            add (osc.uniMode, 3, 0);
            add (osc.unison, 3, 0);
            add (osc.detune, 3, 0);
            add (osc.uniBlend, 3, 0);
            add (osc.spread, 3, 0);
            add (osc.sampleStart, 4, 0);
            add (osc.sampleEnd, 4, 0);
            add (osc.sampleFadeIn, 4, 0);
            add (osc.sampleFadeOut, 4, 0);
            add (osc.sampleSync, 5, 0);
            add (osc.sampleStretch, 5, 0);
            add (osc.sampleBpm, 5, 0);
            add (osc.samplePlayback, 6, 0);
            add (osc.sampleQuality, 6, 0);
            add (osc.samplePingPong, 6, 0);
            add (osc.sampleStartSafe, 6, 0);
            add (osc.sampleStartRandom, 6, 0);
            break;
    }

    return slots;
}

bool OscPage::physicalRowsMerged (int osc) const
{
    return isElectric (osc);
}

int OscPage::rowsOf (int osc) const
{
    const auto kind = kindOf (osc);
    if (kind == Kind::physical)
        return physicalRowsMerged (osc) ? 3 : 4;
    // An operator's third row (UNISON and any shapers in use) is only there while it holds something.
    if (kind == Kind::fm)
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) osc]);
        auto third = readFloat (prefix + "_unison") > 1.5f;
        for (const auto* stage : { "_warp", "_warp2", "_spectral" })
            third = third || readChoice (prefix + stage) != 0;
        return third ? 3 : 2;
    }
    return numRows (kind, kind != Kind::sample || unisonShown (osc));
}

bool OscPage::showsRendering (int osc) const
{
    return processorRef.getStretchRendersPending() > 0
           && readFloat (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_sample_stretch") > 1.5f;
}

juce::String OscPage::rowNameOf (int osc, int row) const
{
        const auto kind = kindOf (osc);
        // TIME's engines render a copy in the background: the TEMPO row says so meanwhile.
        if (kind == Kind::sample && row == 2 && showsRendering (osc))
            return juce::String (juce::CharPointer_UTF8 ("TEMPO \xc2\xb7 RENDERING"));
        if (kind != Kind::physical)
            return rowName (kind, row);
        if (physicalRowsMerged (osc))
        {
            const auto tine = juce::roundToInt (readFloat (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_excite")) == 7;
            return row == 0 ? (tine ? "TINE" : "REED") : row == 1 ? "PITCH" : "UNISON";
        }
        return row == 0 ? "STRING" : row == 1 ? "EXCITER" : row == 2 ? "PITCH" : "UNISON";
    }

std::vector<IconPicker::Item> OscPage::exciterIcons ()
{
    return {
        { "Burst", "Pluck. A short click of noise plucks the string.", { { "M1 9L3 9 4 3 5 13 6 5 7 11 8 6 9 10 11 8 17 8", 1.5f } } },
        { "Noise", "Pluck. A longer noise burst rubs the string.", { { "M1 9L2 5 3 11 4 4 5 12 6 7 7 10 8 2 9 13 10 6 11 11 12 4 13 9 14 6 15 12 16 7 17 9", 1.5f } } },
        { "Saw", "Pluck. A saw wave drives the string.", { { "M1 12L8 3V12L15 3V12H17", 1.5f } } },
        { "Pulse", "Pluck. A pulse wave drives the string.", { { "M1 12V4H7V12H12V4H17", 1.5f } } },
        { "Bow", "Bow. A steady bow keeps the string sounding.", { { "M2 12L15 2M5 14L17 4M3 5L15 13", 1.5f }, { "M4 6L6 7M11 10L13 11", 0.7f } } },
        { "Bright Hammer", "Strike. A hard felt strike: HAMMER sets the brightness.", { { "M4 3H12V7H4ZM8 7V13M1 14H17", 1.5f }, { "M14 2L15 4M16 6H18", 1.0f } } },
        { "Osc In", "Driven. Another oscillator drives the string.", { { "M1 8H7M4 5L7 8 4 11M9 8Q11 0 13 8T17 8", 1.5f } } },
        { "Tine", "Electric piano. A struck tine and its pickup.", { { "M2 3H13V5H5V13M2 3V14M11 9H17V14H11ZM8 12H11", 1.5f } } },
        { "Reed", "Electric piano. A struck reed and its pickup.", { { "M2 4H16L11 11H2ZM2 14H16M3 6H11", 1.5f } } },
        { "Piano", "Strike. A felt strike; HAMMER sets brightness.", { { "M1 3H17V14H1ZM6 3V14M12 3V14", 1.1f }, { "M4 3H7V9H4ZM10 3H13V9H10Z", 0.0f } } },
        { "Feedback", "Driven. The amp pushes sound back at the string.", { { "M15 5A6 6 0 1 0 15 11M12 2L16 5 12 7M5 8H11", 1.5f } } },
        { "Modal Piano", "Strike. A measured grand, partial by partial.", { { "M1 8H17V15H1ZM6 8V15M12 8V15", 1.1f }, { "M1 4Q3 1 5 4T9 4T13 4T17 4", 1.2f } } },
        { "Modal Guitar", "Pluck. A measured nylon guitar, partial by partial; SIZE the box, SCALE the neck.",
          // (A filled guitar, body low and neck up to the right: the outline read as a hook. UI review 30.)
          { { "M1.3 11.2A4.1 4.1 0 1 0 9.5 11.2A4.1 4.1 0 1 0 1.3 11.2ZM6.6 7.4A3 3 0 1 0 12.6 7.4A3 3 0 1 0 6.6 7.4Z", 0.0f },
            { "M11 6L15.6 1.9", 1.8f }, { "M14.6 0.9L16.8 3.1", 1.7f } } },
        { "Modal Bowed", "Bow. A bowed string's modes in a body: SIZE flows violin, viola, cello.",
          // (A filled violin, upright, waisted, its bow behind it: the outline with a line through read as a struck-out 8.)
          { { "M9 4.5C6.5 4.5 5.4 6 5.9 7.5C6.2 8.3 7.1 8.6 7.1 9.2C7.1 9.8 5 10.5 5 12.5C5 14.6 7 15.6 9 15.6C11 15.6 13 14.6 13 12.5"
              "C13 10.5 10.9 9.8 10.9 9.2C10.9 8.6 11.8 8.3 12.1 7.5C12.6 6 11.5 4.5 9 4.5Z", 0.0f },
            { "M9 0.8V5", 1.7f }, { "M1 13.5L17 6.5", 1.2f } } },
        { "Modal Engine", "Build. An exciter, a string and a body, each picked from a list of parts.",
          // (Three links in a row: exciter, string, body.)
          { { "M1 6H5V10H1ZM7 6H11V10H7ZM13 6H17V10H13Z", 1.3f }, { "M5 8H7M11 8H13", 1.3f } } } };
}

std::vector<IconPicker::Item> OscPage::tintedExciterIcons ()
{
    const auto engines = exciterIcons();
    static const int glyphOf[] { 9, 12, 13, 7, 2, 10 }; // piano, guitar, bowed, e-piano, driven, feedback
    static const char* const tips[] {
        "MODAL a measured grand, partial by partial; HAMMER the waveguide piano; BRIGHT its first, harder hammer.",
        "MODAL a measured nylon guitar (SIZE the box, SCALE the neck); BURST and NOISE pluck the waveguide string.",
        "MODAL a bowed string's modes in a body (SIZE flows violin, viola, cello); LEGACY the waveguide bow; ENGINE builds one from parts.",
        "TINE a struck tine and its pickup; REED a struck reed and its pickup.",
        "A wave drives the string: SAW, PULSE, or OSC IN (another oscillator).",
        "The amp pushes sound back at the string." };
    std::vector<IconPicker::Item> items;
    for (int t = 0; t < (int) Exciters::types().size(); ++t)
    {
        auto item = engines[(size_t) glyphOf[t]];
        item.name = juce::String (Exciters::types()[(size_t) t].name).toLowerCase();
        item.name = item.name.substring (0, 1).toUpperCase() + item.name.substring (1);
        item.tip = tips[t];
        // (No family tints: the icons stand in the label grey and only the chosen one takes the oscillator's colour, audit 29.
        // Hovering one names it in the tooltip.)
        item.tint = {};
        items.push_back (item);
    }
    return items;
}

juce::String OscPage::physicalHint (int osc) const
{
    static const char* const hints[] {
        "A short click of noise plucks the string.",
        "A longer noise burst rubs the string.",
        "A saw wave drives the string.",
        "A pulse wave drives the string.",
        "A steady bow keeps the string sounding.",
        "A hard felt strike: HAMMER sets the brightness.",
        "Another oscillator drives the string.",
        "A struck tine and its pickup.",
        "A struck reed and its pickup.",
        "A felt strike; HAMMER sets brightness.",
        "The amp pushes sound back at the string.",
        "A measured grand, partial by partial.",
        "A measured nylon guitar; SIZE the box, SCALE the neck.",
        "A bowed string's modes; SIZE flows violin, viola, cello.",
        "An exciter, a string and a body, each from a list of parts." };
    return hints[juce::jlimit (0, 14, juce::roundToInt (readFloat (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_excite")))];
}

bool OscPage::unisonShown (int osc) const
{
    return readFloat (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_unison") > 1.5f;
}

juce::String OscPage::rowName (Kind kind, int row)
{
    switch (kind)
    {
        case Kind::wavetable: return row == 0 ? "SHAPE" : row == 1 ? "PITCH" : "UNISON";
        case Kind::fm: return row == 0 ? "PITCH" : row == 1 ? "WAVE" : "UNISON";
        // (Its third row is the wavetable's UNISON row, named as on every
        // card; its tooltip says they are copies of the string, I11-9.)
        case Kind::physical: return row == 0 ? "STRING" : row == 1 ? "PITCH" : "UNISON";
        case Kind::grain: return row == 0 ? "GRAINS" : row == 1 ? "PITCH" : "UNISON";
        case Kind::live: return "LEVEL";
        case Kind::sample: return row == 0 ? "SAMPLE" : row == 1 ? "PITCH & LEVEL" : row == 2 ? "TEMPO" : row == 3 ? "PLAYBACK" : "UNISON";
    }

    return {};
}

int OscPage::numRows (Kind kind, bool unisonRow)
{
    return kind == Kind::live ? 1 : kind == Kind::sample ? (unisonRow ? 5 : 4) : 3;
}

int OscPage::panelCardHeight (int osc) const
{
    if (kindOf (osc) == Kind::physical)
        return 1 + cardHeaderHeight + physTopH + panelGap + physBottomH + cardPad + 1;

    // A sample card: the wavetable card's panel row, then a short row of RANGE, TEMPO and PLAYBACK,
    // the wave on the left over both.
    if (kindOf (osc) == Kind::sample)
        return 1 + cardHeaderHeight + sampleTopH + panelGap + sampleBottomH + cardPad + 1;

    // (A live or FM / DX7 card is the wavetable card's height with two warp rows.)
    // A granular card is one row of panels, as tall as its tallest panel (MIX) needs.
    if (kindOf (osc) == Kind::grain)
        return 1 + cardHeaderHeight + grainH + cardPad + 1;

    // (A live or FM / DX7 card keeps its two warp rows and the chip line under them.)
    const auto content = kindOf (osc) == Kind::wavetable ? waveContentHeight() : 2 * warpRowH() + 1 + 3 + warpChipH();
    return 1 + cardHeaderHeight + panelTop + panelTitleH + content + panelTail + 1 + cardPad + 1;
}

int OscPage::minimumCardHeight (int osc) const
{
    if (usesPanels (kindOf (osc)))
        return panelCardHeight (osc);

    switch (kindOf (osc))
    {
        case Kind::sample:
        {
            const auto rows = numRows (Kind::sample, readFloat (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_unison") > 1.5f);
            return 1 + cardHeaderHeight + 8 + sampleWaveMin + 8 + sampleGroupHeight (rows) + 8 + 1;
        }
        // (A Physical card's fourth row, EXCITER, at the same row height and gap.)
        default: return compactCardMin + (rowsOf (osc) - 3) * (26 + rowGap) + twoRowRoom (osc);
    }
}

int OscPage::maximumCardHeight (int osc) const
{
    if (usesPanels (kindOf (osc)))
        return panelCardHeight (osc);

    // (A card beside folded ones keeps its condensed height: ilana
    // 2026-10-15, the one grown into their room was far too tall.)
    return compactCardMax + (rowsOf (osc) - 3) * (28 + rowGap) + twoRowRoom (osc);
}

std::vector<int> OscPage::shownList () const
{
    std::vector<int> shown;
    for (int osc = 0; osc < OscillatorIds::count; ++osc)
        if (processorRef.isOscillatorShown (osc))
            shown.push_back (osc);
    return shown;
}

std::vector<int> OscPage::minimumHeights () const
{
    std::vector<int> heights;
    for (const auto osc : shownList())
        heights.push_back (minimumCardHeight (osc));
    return heights;
}

int OscPage::contentHeight (const std::vector<int>& heights) const
{
    auto total = topNow() + (embedded ? 0 : stripHeight()) + bottomNow();
    for (const auto height : heights)
        total += height + gapNow();
    if (canAdd())
        total += addRowHeight + gapNow();
    return total;
}

void OscPage::layoutPage ()
{
    cards.clear();
    const auto shown = shownList();
    auto heights = minimumHeights();
    const auto slack = getHeight() - contentHeight (heights);

    // Spare height goes to a sample's waveform, else to the wavetable
    // cards up to their roomy size; the strip stays at the foot.
    if (slack > 0 && ! heights.empty())
    {
        std::vector<size_t> samples, compacts;
        for (size_t i = 0; i < shown.size(); ++i)
        {
            const auto kind = kindOf (shown[i]);
            if (kind == Kind::sample)
                continue;
            if (kind != Kind::live)
                compacts.push_back (i);
        }

        if (! samples.empty())
            for (const auto i : samples)
                heights[i] += slack / (int) samples.size();
        else if (! compacts.empty())
            for (const auto i : compacts)
                heights[i] = juce::jmin (maximumCardHeight (shown[i]), heights[i] + slack / (int) compacts.size());
    }

    // The strip keeps one size however many cards there are (ilana 2026-10-21: it shrank with a second
    // oscillator); the page scrolls when cards and strip do not fit.

    const auto width = getWidth() - sideMargin * 2;
    auto y = topNow();

    for (size_t i = 0; i < shown.size(); ++i)
    {
        CardGeometry card;
        card.osc = shown[i];
        card.kind = kindOf (shown[i]);
        card.bounds = { sideMargin, y, width, heights[i] };
        layoutCard (card);
        cards.push_back (card);
        y += heights[i] + gapNow();
    }

    addArea = {};
    addButton.setVisible (canAdd());
    addFmButton.setVisible (canAdd());

    if (canAdd())
    {
        for (int i = 0; i < OscillatorIds::count; ++i)
            if (! processorRef.isOscillatorShown (i))
            {
                addButton.setLabel ("+  ADD OSC " + juce::String (i + 1));
                break;
            }

        // On PLAY with fewer than three cards, the room left under them is one drop tile (mockup v4) with the
        // two buttons side by side in its middle; otherwise the row adds a Wavetable, its right end FM / DX7.
        const auto tileHeight = getHeight() - y - 2;
        const auto tile = embedded && numShown() < embeddedAddRowBelow && tileHeight >= tileMinHeight;
        auto* host = tile ? static_cast<juce::Component*> (&dropTile) : static_cast<juce::Component*> (this);
        for (auto* button : { &addButton, &addFmButton })
        {
            if (button->getParentComponent() != host)
                host->addAndMakeVisible (button);
            button->setSolid (tile);
        }
        dropTile.setVisible (tile);

        if (tile)
        {
            addArea = { sideMargin, y, width, tileHeight };
            dropTile.setBounds (addArea);
            const auto buttonsWidth = 2 * tileButtonWidth + 10;
            const auto buttonsTop = (tileHeight - tileButtonHeight - 22) / 2;
            auto row = juce::Rectangle<int> ((width - buttonsWidth) / 2, buttonsTop, buttonsWidth, tileButtonHeight);
            addButton.setBounds (row.removeFromLeft (tileButtonWidth));
            addFmButton.setBounds (row.removeFromRight (tileButtonWidth));
            dropTile.setCaptionTop (buttonsTop + tileButtonHeight + 6);
            y += tileHeight;
        }
        else
        {
            addArea = { sideMargin, y, width, addRowHeight };
            auto row = addArea;
            addFmButton.setBounds (row.removeFromRight (addFmWidth));
            row.removeFromRight (gap);
            addButton.setBounds (row);
            y += addRowHeight + gapNow();
        }
    }
    else
    {
        dropTile.setVisible (false);
    }

    // (Embedded on PLAY: the cards alone, no strip below them.)
    if (embedded)
    {
        stripArea = {};
        stripPanels.clear();
        return;
    }

    const auto stripY = juce::jmax (y, getHeight() - bottomMargin - stripHeight());
    stripArea = { sideMargin, stripY, width, stripHeight() };
    layoutStrip();
}

juce::Rectangle<int> OscPage::cellRect (const CardGeometry& card, int row, int col, int span) const
{
    const auto cellWidth = (float) (card.gridWidth - (card.columns - 1) * colGap) / (float) card.columns;
    const auto left = card.gridX + juce::roundToInt ((float) col * (cellWidth + (float) colGap));
    const auto right = card.gridX + juce::roundToInt ((float) (col + span) * (cellWidth + (float) colGap) - (float) colGap);
    return { left, card.rowY[(size_t) row], right - left, card.rowHeight };
}

void OscPage::placeSlot (const CardGeometry& card, const Slot& slot) const
{
    const auto cell = cellRect (card, slot.row, slot.col, slot.span);

    if (dynamic_cast<KnobControl*> (slot.item) != nullptr)
        slot.item->setBounds (cell.expanded (0, 3)); // (room for the modulation rings)
    else if (dynamic_cast<ComboControl*> (slot.item) != nullptr)
        slot.item->setBounds (cell.withSizeKeepingCentre (cell.getWidth(), 28));
    else
        slot.item->setBounds (cell);
}

auto OscPage::columnsFor (int left, int width, int pitch, int unison) const
     -> Columns
{
    if (pitch <= 0)
        pitch = pitchColumn();
    if (unison <= 0)
        unison = unisonColumn();
    Columns c;
    const auto total = width - 2 - 2 * cardPad;
    c.w[1] = pitch;
    c.w[2] = mixW;
    c.w[3] = unison;
    c.w[0] = total - pitch - mixW - unison - 3 * panelGap;
    auto x = left + 1 + cardPad;
    for (int i = 0; i < 4; ++i)
    {
        c.x[i] = x;
        x += c.w[i] + panelGap;
    }
    return c;
}

juce::Rectangle<int> OscPage::panelContent (juce::Rectangle<int> panel)
{
    return { panel.getX() + 6, panel.getY() + panelTop + panelTitleH, panel.getWidth() - 12,
             juce::jmax (0, panel.getHeight() - panelTop - panelTitleH - panelTail - 1) };
}

void OscPage::placeKnob (KnobControl& knob, int x, int y, int width, int dial)
{
    knob.setBounds (KnobControl::packedBoundsFor ({ x, y, width, dial + nameLine }));
}

void OscPage::layoutMixBlock (CardGeometry& card, juce::Rectangle<int> c, KnobControl& level)
{
        const auto index = card.osc;
        auto& osc = *controls[(size_t) index];
        auto& pieces = *aux[(size_t) index];
        const auto cellH = mainDial + nameLine;
        const auto meterH = juce::jlimit (outH, 2 * outH, c.getHeight() - cellH - filterH - 6);
        const auto gapH = juce::jmax (3, (c.getHeight() - cellH - filterH - meterH) / 2);
        const auto top = c.getY();
        placeKnob (level, c.getX(), top, knobCell, mainDial);
        placeKnob (osc.pan, c.getX() + knobCell, top, knobCell, mainDial);
        const auto envX = c.getX() + 2 * knobCell + 3;
        osc.ampEnv.setBounds ({ envX, top + 4, c.getRight() - envX, menuH });
        const auto filterY = top + cellH + gapH;
        const auto labelW = filterLabelWidth();
        // (FILTER keeps its tracking, as OUT under it: filterLabelWidth. The five segments take 5 px more than the content's width: AUTO, BOTH and NONE stay whole at the small zoom.)
        card.labels.push_back ({ { c.getX() - 2, filterY, labelW, filterH }, "FILTER" });
        pieces.routeBar.setBounds ({ c.getX() + labelW - 2, filterY, c.getWidth() - labelW + 5, filterH });
        pieces.outBar.setBounds ({ c.getX(), c.getBottom() - meterH, c.getWidth(), meterH });
    }

// The MIX block's FILTER name: 38 px keeps its letter-spacing, as OUT under it (UI polish
// 2026-11-25). Under 100 % zoom the text floor makes the five route segments wider, so the
// name gives the 10 px back and fits itself, as before.
int OscPage::filterLabelWidth()
{
    return IlanaTheme::uiScaleRef() < 0.99f ? 28 : 38;
}

void OscPage::layoutUnisonBlock (CardGeometry& card, juce::Rectangle<int> c, std::initializer_list<KnobControl*> knobs)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const auto cellH = mainDial + nameLine;
    const auto count = juce::jmax (1, (int) knobs.size());
    const auto cell = juce::jmin (64, c.getWidth() / count);
    auto x = c.getX() + (c.getWidth() - cell * count) / 2;
    for (auto* knob : knobs)
    {
        placeKnob (*knob, x, c.getY(), cell, mainDial);
        x += cell;
    }
    const auto lowY = c.getY() + cellH + 4;
    const auto lowH = c.getBottom() - lowY;
    // The mode menu reads on the title line, "UNISON  Classic v", as "TABLE Drive Saw v" in the card header, and the
    // SPREAD picture takes the panel's whole width under the rings with its name inside (UI polish 2026-11-25,
    // ilana: the 62 px column with SPREAD under the menu had "the spacing all off").
    const auto titleW = juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::innerTitleFont()), "UNISON");
    osc.uniMode.setBounds ({ c.getX() + titleW + 8, c.getY() - panelTitleH - 3, juce::jmin (90, c.getWidth() - titleW - 8), menuH }); // off-grid
    const auto rowW = juce::jmin (c.getWidth(), cell * count);
    pieces.spreadView.setBounds ({ c.getX() + (c.getWidth() - rowW) / 2, lowY, rowW, lowH });
}

void OscPage::placeScaleChord (int index, int x, int y1, int y2, int width)
{
    auto& osc = *controls[(size_t) index];
    if (readChoice (juce::String (OscillatorIds::prefixes[(size_t) index]) + "_scale") != 0)
    {
        const auto rootW = 36;
        osc.scale.setBounds ({ x, y1, width - rootW - 4, menuH });
        osc.scaleRoot.setBounds ({ x + width - rootW, y1, rootW, menuH });
    }
    else
    {
        osc.scale.setBounds ({ x, y1, width, menuH });
        osc.scaleRoot.setBounds ({});
    }
    osc.chord.setBounds ({ x, y2, width, menuH });
}

void OscPage::placeOctaveButtons (int index, juce::Rectangle<int> area)
{
    auto& pieces = *aux[(size_t) index];
    const auto half = (area.getWidth() - 4) / 2;
    pieces.octDown.setBounds (area.withWidth (half));
    pieces.octUp.setBounds (area.withTrimmedLeft (half + 4));
}

bool OscPage::isBareHeader (ComboControl& menu)
{
    const auto& props = menu.getComboBox().getProperties();
    return (bool) props.getWithDefault ("bare", false) && (bool) props.getWithDefault ("packedMenu", false);
}

int OscPage::packedButtonWidth (const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (IlanaTheme::TextSize::packedTextHeight, true).withKerningFactor (0.07f)), text) + 16;
}

void OscPage::layoutCardHeader (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const auto centre = card.header.getCentreY();
    osc.on.setBounds (juce::Rectangle<int> (30, 17).withCentre ({ card.header.getRight() - 6 - 15, centre }));
    auto right = card.header.withRight (osc.on.getX() - 6);
    // (The "..." next to the switch, the x left of it: a slip by the switch opens a menu, it no longer removes the
    // oscillator. One 4 px gap between every header button, UI review 31, item 30.)
    if (pieces.moreButton.isVisible())
    {
        pieces.moreButton.setBounds (right.removeFromRight (21).withSizeKeepingCentre (21, 16));
        right.removeFromRight (4);
    }
    if (pieces.removeButton.isVisible())
    {
        pieces.removeButton.setBounds (right.removeFromRight (17).withSizeKeepingCentre (17, 16));
        right.removeFromRight (4);
    }

    // (From the right: a sample card reads LOAD, RESAMPLE, EXPORT, SLICE, ZONES, DETECT.)
    for (auto* button : { &loadButton (index), &pieces.sampleDetectButton, &pieces.sampleZonesButton, &pieces.sampleSliceButton, &pieces.sampleExportButton, &pieces.opEnvButton,
                          editButtons[(size_t) index].get(), bounceButtons[(size_t) index].get(), &pieces.sampleLoadButton })
        if (button != nullptr && button->isVisible())
        {
            const auto width = packedButtonWidth (button->getButtonText());
            button->setBounds (right.removeFromRight (width).withSizeKeepingCentre (width, 16));
            right.removeFromRight (4);
        }

    // The name and the type bar.
    card.captionArea = {};
    auto x = card.bounds.getX() + 68; // (past OSC n at FILTER's title size: UI review 31, item 39)
    pieces.typeBar.setBounds ({ x, centre - 8, juce::jmin (pieces.typeBar.preferredWidth(), juce::jmax (0, right.getRight() - x - 4)), 17 });
    x = pieces.typeBar.getRight() + 7;
    // (The even gaps only while the line keeps its status words whole, else the old 4 px: a crowded FM card's.)
    const auto startX = x;
    for (const auto [stepGap, groupGap] : { std::pair<int, int> { 8, 12 }, { 4, 4 } })
    {
        x = startX;

        // What the engine plays, with ‹ › (UI review 31, item 16): the table, FM's WAVE, or a Physical card's EXCITER.
        if (card.kind == Kind::wavetable || card.kind == Kind::fm || card.kind == Kind::physical)
        {
            auto& what = card.kind == Kind::physical ? osc.excite : osc.table;
            // (UI polish 2026-11-26: a bare menu is as wide as its words, so the ‹ › follow its chevron and every
            // group in the line keeps one 12 px gap; the slack goes after FRAME. A long name still stops at 124.)
            const auto natural = isBareHeader (what) ? IlanaLookAndFeel::bareNaturalWidth (what.getComboBox()) : 124;
            what.setBounds (juce::Rectangle<int> (juce::jlimit (0, juce::jmin (124, natural), right.getRight() - x - 4), menuH).withPosition (x, centre - menuH / 2));
            x = what.getRight() + (isBareHeader (what) ? stepGap : 4);
            pieces.prevTable.setBounds ({ x, centre - 8, 24, 16 });
            pieces.nextTable.setBounds ({ x + 27, centre - 8, 24, 16 });
            x += 51 + (isBareHeader (what) ? groupGap : 4);
        }


        if (card.kind == Kind::wavetable)
        {
            // FRAME BLEND: how the table reads between frames, beside the table it reads.
            // (4 px after the steps, as the steps sit 4 px after the table's menu.)
            const auto natural = isBareHeader (osc.frameBlend) ? IlanaLookAndFeel::bareNaturalWidth (osc.frameBlend.getComboBox()) : 138;
            osc.frameBlend.setBounds (juce::Rectangle<int> (juce::jlimit (0, juce::jmin (138, natural), right.getRight() - x - 4), menuH).withPosition (x, centre - menuH / 2));
            x = osc.frameBlend.getRight() + (isBareHeader (osc.frameBlend) ? groupGap : 4);
            // The frame playing now, in the header's free run (the card's picture shows only a slim bar).
            const auto frameW = juce::jlimit (0, 84, right.getRight() - x - 4);
            pieces.frameTag.setBounds ({ x, centre - 8, frameW, 16 });
            x += frameW + 4;
        }

        if (card.kind == Kind::sample || card.kind == Kind::grain)
        {
            const auto width = juce::jlimit (0, 124, right.getRight() - x - 4);
            pieces.sampleNameButton.setBounds ({ x, centre - 8, width, 16 });
            x += width + 4;
        }

        if (right.getRight() - x - 2 >= 60)
            break;
    }

    const auto statusWidth = juce::jlimit (0, 190, right.getRight() - x - 2);
    card.statusArea = { x, centre - 9, statusWidth, 18 };
}

void OscPage::layoutWavetablePanels (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const auto tint = oscColour (index);
    const auto inner = card.bounds.reduced (1);
    const auto rowArea = inner.withTrimmedTop (cardHeaderHeight).reduced (cardPad, 0).withTrimmedBottom (cardPad);
    const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
    const auto panelRect = [&] (int column) { return juce::Rectangle<int> (cols.x[column], rowArea.getY(), cols.w[column], rowArea.getHeight()); };
    const auto addPanel = [&] (int column, const juce::String& title) { card.panels.push_back ({ panelRect (column), title, {}, tint }); return panelContent (panelRect (column)); };
    const auto middle = [] (juce::Rectangle<int> area, int height) { return area.getY() + (area.getHeight() - height) / 2; };

    card.rows = 0;
    card.well = {};

    // WAVE
    {
        const auto c = addPanel (0, "WAVE");
        // (The warp menus and their rings keep their size at the panel's right edge; the picture takes everything left of them,
        // so no empty tail is left where FRAME's dial was. Dragging across the picture scrubs the frame.)
        const auto controlsW = 108 + 3 + ampCell;
        const auto picture = juce::Rectangle<int> (c.getX(), c.getY(), juce::jmax (juce::jmin (180, c.getWidth() / 2), c.getWidth() - 7 - controlsW), c.getHeight());
        waveDisplay (index).setBounds (picture);
        for (auto& item : scrubbers)
            item.setBounds ({});

        const auto columnX = picture.getRight() + 7;
        const auto columnW = juce::jmax (0, c.getRight() - columnX);
        const auto rows = wavetableWarpRows;
        const auto comboW = juce::jmax (40, juce::jmin (108, columnW - ampCell - 3));
        ComboControl* menus[] { &osc.warp, &osc.spectral, &osc.warp2 };
        KnobControl* amounts[] { &osc.warpAmt, &osc.spectralAmt, &osc.warp2Amt };
        auto y = middle (c, waveContentHeight());
        for (int r = 0; r < rows; ++r)
        {
            menus[r]->setBounds ({ columnX, y + (warpRowH() - menuH) / 2, comboW, menuH });
            // (The ring centres on the menu beside it; the three share one AMT heading in the title row, since a
            // 24 px ring and a name under it no longer fit a 30 px row.)
            placeKnob (*amounts[r], columnX + comboW + 3, y + (warpRowH() - warpDial()) / 2, ampCell, warpDial() - nameLine);
            amounts[r]->setLabelText ({});
            y += warpRowH() + 1;
        }
        const auto amtFont = IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true).withKerningFactor (0.09f);
        const auto amtW = juce::GlyphArrangement::getStringWidthInt (amtFont, "AMT") + 2;
        card.labels.push_back ({ { columnX + comboW + 3 + (ampCell - amtW) / 2, c.getY() - panelTitleH, amtW, panelTitleH }, "AMT" });
    }

    // PITCH: SEMI, FINE and the TUNING menu with OCT - / OCT + under it; SCALE, then CHORD, each named
    // (UI review 31, items 9, 14, 30). The rows share the height: no blank band under them.
    {
        const auto c = addPanel (1, "PITCH");
        const auto cellH = mainDial + nameLine;
        const auto top = c.getY();
        const auto tuning = OscRole::tuning (processorRef, index);
        KnobControl& first = tuning == OscTuning::Ratio ? osc.ratio : tuning == OscTuning::Fixed ? osc.fixedHz : osc.semi;
        placeKnob (first, c.getX(), top, knobCell, mainDial);
        placeKnob (osc.fine, c.getX() + knobCell, top, knobCell, mainDial);
        const auto tuneX = c.getX() + 2 * knobCell + 3;
        osc.tune.setBounds ({ tuneX, top + 4, c.getRight() - tuneX, menuH });
        placeOctaveButtons (index, { tuneX, top + 4 + menuH + 4, c.getRight() - tuneX, 14 });
        const auto gapH = juce::jlimit (3, 8, (c.getHeight() - cellH - 2 * menuH) / 3);
        const auto y1 = top + cellH + gapH;
        placeScaleChord (index, c.getX(), y1, y1 + menuH + gapH, c.getWidth());
    }

    // MIX and UNISON: the one arrangement every engine shares.
    layoutMixBlock (card, addPanel (2, "MIX"), osc.level);
    layoutUnisonBlock (card, addPanel (3, "UNISON"), { &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread, &osc.uniFrame, &osc.uniWarp });

    pieces.status.setBounds (card.statusArea);
}

void OscPage::layoutPhysicalPanels (CardGeometry& card)
{
        const auto index = card.osc;
        auto& osc = *controls[(size_t) index];
        auto& phys = *physical[(size_t) index];
        auto& pieces = *aux[(size_t) index];
        const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
        const auto excite = juce::roundToInt (readFloat (prefix + "_excite"));
        const auto electric = isElectric (index);
        const auto tint = oscColour (index);
        const auto resonance = juce::Colour (0xffe9724c), grey = juce::Colour (0xff8b8f99);
        const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
        const auto right = cols.x[3] + cols.w[3];
        const auto top = card.bounds.getY() + 28 - v2Top, lowY = top + physTopH + panelGap;

        card.rows = 0;
        card.well = {};

        const juce::Rectangle<int> tonePanel (cols.x[0], top, 156, physTopH);
        const juce::Rectangle<int> exciterPanel (cols.x[0] + 160, top, cols.w[0] - 160, physTopH);
        const auto pitchPanel = juce::Rectangle<int> (cols.x[1], top, cols.w[1], physTopH);
        const auto mixPanel = juce::Rectangle<int> (cols.x[2], top, cols.w[2], physTopH);
        const auto unisonPanel = juce::Rectangle<int> (cols.x[3], top, cols.w[3], physTopH);
        const juce::Rectangle<int> resPanel (cols.x[0], lowY, 156, physBottomH);
        // Which control goes where, from the exciter in use.
        const auto specs = physicalControlRows (excite);
        const auto& lookup = physicalLookup[(size_t) index];
        const auto find = [&] (const juce::String& suffix) -> juce::Component*
        {
            const auto found = lookup.find (suffix);
            return found != lookup.end() && processorRef.apvts.getParameter (prefix + suffix) != nullptr ? found->second : nullptr;
        };
        std::vector<KnobControl*> toneKnobs, exciterKnobs, moreKnobs;
        ToggleControl* slap = nullptr;
        const juce::StringArray toneSuffixes { "_string_decay", "_string_damp", "_string_stiffness" };
        for (const auto& spec : specs[0].second)
            if (auto* knob = dynamic_cast<KnobControl*> (find (spec.suffix)))
                (toneSuffixes.contains (spec.suffix) ? toneKnobs : moreKnobs).push_back (knob);
        for (const auto& spec : specs[1].second)
        {
            if (juce::String (spec.suffix) == "_string_slap")
                slap = dynamic_cast<ToggleControl*> (find (spec.suffix));
            else if (auto* knob = dynamic_cast<KnobControl*> (find (spec.suffix)))
                exciterKnobs.push_back (knob);
        }
        // (The mockup reads PICKUP right after the exciter's own knobs, before the amp's.)
        if (auto pickup = std::find (exciterKnobs.begin(), exciterKnobs.end(), &phys.pickup); pickup != exciterKnobs.end())
        {
            exciterKnobs.erase (pickup);
            const auto amp = std::find (exciterKnobs.begin(), exciterKnobs.end(), &phys.fbGain);
            exciterKnobs.insert (amp, &phys.pickup);
        }
        // (CLICK is the pickup's: it reads right after it.)
        if (auto click = std::find (exciterKnobs.begin(), exciterKnobs.end(), &phys.click); click != exciterKnobs.end())
        {
            exciterKnobs.erase (click);
            const auto pickup = std::find (exciterKnobs.begin(), exciterKnobs.end(), &phys.pickup);
            exciterKnobs.insert (pickup == exciterKnobs.end() ? pickup : pickup + 1, &phys.click);
        }

        // (A tine or reed, or Modal Piano, keeps only DAMPER under MORE, so MORE is one knob wide
        // and the picture takes the rest of the row: UI review 27 found DAMPER alone in a 270 px panel.)
        const auto narrowMore = electric || moreKnobs.size() <= 1;
        const auto moreX = cols.x[0] + 160;
        const juce::Rectangle<int> morePanel (moreX, lowY, narrowMore ? 62 : cols.x[1] - moreX, physBottomH);
        const auto stringX = narrowMore ? morePanel.getRight() + panelGap : cols.x[1] + panelGap;
        const juce::Rectangle<int> stringPanel (stringX, lowY, right - stringX, physBottomH);

        card.panels.push_back ({ tonePanel, "TONE", {}, tint });
        card.panels.push_back ({ exciterPanel, "EXCITER", {}, tint });
        card.panels.push_back ({ pitchPanel, "PITCH", {}, tint });
        card.panels.push_back ({ mixPanel, "MIX", {}, tint });
        card.panels.push_back ({ unisonPanel, "UNISON", {}, tint });
        card.panels.push_back ({ resPanel, "RESONANCE", {}, resonance });
        card.panels.push_back ({ morePanel, "MORE", {}, grey });
        card.panels.push_back ({ stringPanel, "STRING", {}, tint });

        // TONE: RING TIME, DARKEN, STIFF in 46 px cells; the partials' strip under them, named at its left.
        {
            auto x = tonePanel.getX() + 7;
            for (auto* knob : toneKnobs)
            {
                // (19, not 17: a modulated RING TIME's ring and live dot touched the TONE title, UI review 26.)
                placeKnob (*knob, x, tonePanel.getY() + physDialY, 46, mainDial);
                x += 46;
            }
            if (! electric)
            {
                pieces.partials.setCompact (true);
                pieces.partials.setBounds (inPanel (tonePanel, 55, 67, 93, 13));
                card.labels.push_back ({ inPanel (tonePanel, 7, 67, 46, 13), "PARTIALS" });
            }
            else
            {
                pieces.partials.setBounds ({});
            }
        }

        // EXCITER: the chosen exciter's name by the title, SLAP at the title's right, the icons, then the knobs centred.
        {
            // (2026-11-11, ilana: "pack em tighter", "integrate the picker in the exciter section", then "the off center of
            // it all is bad": the engine switch centred in the title row between EXCITER and SLAP, the six type icons packed
            // 3 px apart and centred under it, the knobs centred below: one centre line. The lit icon names the type.)
            syncExciterSwitch (index);
            const auto centreX = exciterPanel.getCentreX();
            const auto switchW = pieces.exciterSwitch.size() > 1 ? pieces.exciterSwitch.idealWidth() : 0;
            pieces.exciterSwitch.setBounds (switchW > 0 ? juce::Rectangle<int> (centreX - switchW / 2, exciterPanel.getY() + 3, switchW, 16)
                                                        : juce::Rectangle<int>());
            if (slap != nullptr)
                slap->setBounds ({ exciterPanel.getRight() - 55, exciterPanel.getY() + 5, 48, 12 });
            const auto iconsW = pieces.exciterPills.size() * 22 + (pieces.exciterPills.size() - 1) * 3;
            pieces.exciterPills.setBounds ({ centreX - iconsW / 2, exciterPanel.getY() + 21, iconsW, 18 });
            const auto n = (int) exciterKnobs.size();
            const auto cell = n > 0 ? juce::jmin (52, (exciterPanel.getWidth() - 14) / n) : 52;
            auto x = exciterPanel.getX() + (exciterPanel.getWidth() - n * cell) / 2;
            for (auto* knob : exciterKnobs)
            {
                placeKnob (*knob, x, exciterPanel.getY() + 42, cell, mainDial); // (42: clear of the icon row)
                x += cell;
            }
        }

        // PITCH: SEMI and FINE centred, CHORD under them on MIX's FILTER line (2026-11-17, ilana: "some stuff is off
        // center": the dials sat 2 px under MIX's and the menu 3 px under the FILTER row, 2 px off the panel's foot).
        placeKnob (osc.semi, pitchPanel.getCentreX() - 46, pitchPanel.getY() + physDialY, 46, mainDial);
        placeKnob (osc.fine, pitchPanel.getCentreX(), pitchPanel.getY() + physDialY, 46, mainDial);
        osc.chord.setBounds (inPanel (pitchPanel, 8, physMenuY, pitchPanel.getWidth() - 16, menuH));

        // MIX: LEVEL, PAN and the OUT meter in one row of three cells, the FILTER route under them as on the wavetable
        // card (UI reviews 27 and 28).
        {
            const auto x0 = mixPanel.getX() + (mixPanel.getWidth() - 3 * 48) / 2, y = mixPanel.getY() + physDialY;
            placeKnob (osc.level, x0, y, 48, mainDial);
            placeKnob (osc.pan, x0 + 48, y, 48, mainDial);
            pieces.outBar.setBounds ({ x0 + 96, y, 48, mainDial + nameLine + 4 });
            pieces.outBar.setCellLines ((float) (osc.level.getY() + juce::roundToInt (osc.level.getDialCentre().y) - y),
                                        (float) (osc.level.getY() + osc.level.getPackedNameArea().getY() - y));
        }
        {
            const auto labelW = filterLabelWidth(), filterY = mixPanel.getY() + physMenuY + menuH - filterH; // (bottoms on one line with CHORD and the unison mode)
            card.labels.push_back ({ { mixPanel.getX() + 6, filterY, labelW, filterH }, "FILTER" });
            pieces.routeBar.setBounds ({ mixPanel.getX() + 6 + labelW, filterY, mixPanel.getWidth() - 12 - labelW + 3, filterH });
        }

        // UNISON: VOICES, DETUNE, BLEND and SPREAD in 44 px cells centred in the panel, the mode menu under them across the
        // panel's width (as CHORD sits under PITCH's dials and FILTER under MIX's).
        {
            auto x = unisonPanel.getX() + (unisonPanel.getWidth() - 4 * 44) / 2;
            for (auto* knob : { &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread })
            {
                placeKnob (*knob, x, unisonPanel.getY() + physDialY, 44, mainDial);
                x += 44;
            }
            osc.uniMode.setBounds (inPanel (unisonPanel, 8, physMenuY, unisonPanel.getWidth() - 16, menuH));
            pieces.spreadView.setBounds ({});
        }

        // RESONANCE: AMOUNT, the SYMPATHETIC switch over the BOARD menu.
        placeKnob (phys.resAmount, resPanel.getX() + 5, resPanel.getY() + 16, 42, mainDial);
        phys.resOn.setBounds (inPanel (resPanel, 53, 17, 95, 12));
        phys.resBoard.setBounds (inPanel (resPanel, 53, 37, 95, menuH));

        // MORE: the string's other knobs from its left edge, in up to 46 px cells.
        {
            const auto n = (int) moreKnobs.size();
            const auto cell = n > 0 ? juce::jmin (46, (morePanel.getWidth() - 12) / n) : 46;
            auto x = morePanel.getX() + 8;
            for (auto* knob : moreKnobs)
            {
                placeKnob (*knob, x, morePanel.getY() + 16, cell, mainDial);
                x += cell;
            }
        }

        // STRING: the string (or, on a tine or reed, the table's picture) across the rest of the row.
        {
            const auto picture = inPanel (stringPanel, 8, 18, stringPanel.getWidth() - 16, 35);
            pieces.stringView.setBounds (picture);
            waveDisplay (index).setBounds (picture);
            pieces.opEnvGraph.setBounds ({});
        }

        pieces.status.setBounds (card.statusArea);
    }

void OscPage::layoutFmPanels (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
    const auto tint = oscColour (index);
    const auto opEnv = OscRole::usesOperatorEg (processorRef, index);
    const auto inner = card.bounds.reduced (1);
    const auto rowArea = inner.withTrimmedTop (cardHeaderHeight).reduced (cardPad, 0).withTrimmedBottom (cardPad);
    const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
    const auto panelRect = [&] (int column) { return juce::Rectangle<int> (cols.x[column], rowArea.getY(), cols.w[column], rowArea.getHeight()); };
    const auto addPanel = [&] (int column, const juce::String& title) { card.panels.push_back ({ panelRect (column), title, {}, tint }); return panelContent (panelRect (column)); };
    const auto middle = [] (juce::Rectangle<int> area, int height) { return area.getY() + (area.getHeight() - height) / 2; };
    const auto cellH = mainDial + nameLine;

    card.rows = 0;
    card.well = {};

    // WAVE: the picture, FEEDBACK, then FB TYPE (the WAVE menu is in the header with its ‹ ›, UI review 31, item 16).
    {
        const auto c = addPanel (0, "WAVE");
        const auto menuW = 108, feedbackCell = 38;
        const auto menuX = c.getRight() - menuW;
        const auto feedbackX = menuX - 5 - feedbackCell;
        waveDisplay (index).setBounds ({ c.getX(), c.getY(), juce::jmax (40, feedbackX - 5 - c.getX()), c.getHeight() });
        for (auto& item : scrubbers)
            item.setBounds ({});
        const auto knobY = middle (c, cellH);
        placeKnob (osc.feedback, feedbackX, knobY, feedbackCell, mainDial);
        // (FB TYPE on the dial's middle line, as a menu beside a knob sits.)
        osc.feedbackType.setBounds ({ menuX, knobY + mainDial / 2 - menuH / 2, menuW, menuH });
    }

    // PITCH: SEMI, FINE and RATIO or FIXED HZ, the TUNING menu (OCT - / OCT + under it on Semitones); SCALE, then CHORD.
    {
        const auto c = addPanel (1, "PITCH");
        const auto top = c.getY();
        const auto pitchCell = 33; // (the TUNING menu keeps room for "Ratio")
        const auto tuning = OscRole::tuning (processorRef, index);
        auto x = c.getX();
        placeKnob (osc.semi, x, top, pitchCell, mainDial);
        x += pitchCell;
        placeKnob (osc.fine, x, top, pitchCell, mainDial);
        x += pitchCell;
        if (tuning != OscTuning::Semitones)
        {
            placeKnob (tuning == OscTuning::Ratio ? osc.ratio : osc.fixedHz, x, top, pitchCell, mainDial);
            x += pitchCell;
        }
        osc.tune.setBounds ({ x + 3, top + 4, c.getRight() - x - 3, menuH });
        placeOctaveButtons (index, { x + 3, top + 4 + menuH + 4, c.getRight() - x - 3, 14 });
        const auto gapH = juce::jlimit (3, 8, (c.getHeight() - cellH - 2 * menuH) / 3);
        const auto y1 = top + cellH + gapH;
        placeScaleChord (index, c.getX(), y1, y1 + menuH + gapH, c.getWidth());
    }

    // MIX: OUTPUT (or LEVEL), PAN, ENV, FILTER and OUT, as every engine's.
    layoutMixBlock (card, addPanel (2, "MIX"), opEnv ? osc.egOut : osc.level);

    // ENVELOPE (the Operator EG's graph, what it does and UNISON) or UNISON (and shapers in use).
    {
        const auto c = addPanel (3, opEnv ? "ENVELOPE" : "UNISON");
        pieces.opEnvGraph.setBounds ({});
        pieces.spreadView.setBounds ({});
        if (opEnv)
        {
            const auto raised = readFloat (prefix + "_unison") > 1.5f;
            const auto knobX = c.getRight() - (raised ? knobCell + 7 : 0);
            const auto room = knobX - c.getX() - (raised ? 7 : 0);
            const auto graphW = juce::jmax (40, room * 50 / 100), graphH = c.getHeight();
            const auto hintX = c.getX() + graphW + 8, hintW = knobX - hintX - (raised ? 7 : 0);
            pieces.opEnvGraph.setBounds ({ c.getX(), middle (c, graphH), graphW, graphH });
            card.labels.push_back ({ { hintX, c.getY() + 2, hintW, c.getHeight() - 4 }, "The operator's own envelope: its level over the note.", 4, true, 0.0f });
            if (raised)
                placeKnob (osc.unison, c.getRight() - knobCell, middle (c, cellH), knobCell, mainDial);
        }
        else
        {
            // (The wavetable card's UNISON: the dials on top, the mode menu and the SPREAD picture under them; while the
            // table's shapers are in use they take the picture's place, each menu with its AMT.)
            layoutUnisonBlock (card, c, { &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread });
            const std::pair<ComboControl*, KnobControl*> shapers[] { { &osc.warp, &osc.warpAmt }, { &osc.warp2, &osc.warp2Amt },
                                                                    { &osc.spectral, &osc.spectralAmt } };
            const juce::StringArray stages { "_warp", "_warp2", "_spectral" };
            auto inUse = 0;
            for (int i = 0; i < 3; ++i)
                inUse += readChoice (prefix + stages[i]) != 0 ? 1 : 0;
            if (inUse > 0)
            {
                const auto area = pieces.spreadView.getBounds();
                pieces.spreadView.setBounds ({});
                const auto columnW = (area.getWidth() - 4 * (inUse - 1)) / inUse;
                auto used = 0;
                for (int i = 0; i < 3; ++i)
                    if (readChoice (prefix + stages[i]) != 0)
                    {
                        const auto x = area.getX() + used * (columnW + 4);
                        const auto menuW = juce::jmax (30, columnW - ampCell - 3);
                        const auto dialY = area.getY() + juce::jmax (0, (area.getHeight() - ampDial - nameLine) / 2);
                        shapers[i].first->setBounds ({ x, dialY + ampDial / 2 - menuH / 2, menuW, menuH });
                        placeKnob (*shapers[i].second, x + menuW + 3, dialY, ampCell, ampDial);
                        ++used;
                    }
            }
        }
    }

    pieces.status.setBounds (card.statusArea);
}

void OscPage::layoutSamplePanels (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
    const auto tint = oscColour (index);
    const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
    const auto topY = card.bounds.getY() + 28 - v2Top, lowY = topY + sampleTopH + panelGap;
    const auto addPanel = [&] (juce::Rectangle<int> area, const juce::String& title) { card.panels.push_back ({ area, title, {}, tint }); return area; };

    card.rows = 0;
    card.well = {};

    // WAVE: the picture (its name line, the wave, the keys) and the switches' column at the right.
    {
        const auto panel = addPanel ({ cols.x[0], topY, cols.w[0], sampleTopH + panelGap + sampleBottomH }, "WAVE");
        // The picture takes the panel's content area, as the wavetable card's WAVE does; the switches stand in one
        // column at its right, six rows of one height, the first on the picture's top and the last on its bottom.
        const auto c = panelContent (panel);
        const auto toggleW = 136, toggleX = c.getRight() - toggleW;
        waveDisplay (index).setBounds ({ c.getX(), c.getY(), toggleX - 11 - c.getX(), c.getHeight() });
        for (auto& item : scrubbers)
            item.setBounds ({});
        constexpr int rowH = 16, rows = 6;
        const auto rowY = [&] (int row) { return c.getY() + row * (c.getHeight() - rowH) / (rows - 1); };
        auto row = 0;
        for (auto* toggle : { &osc.sampleTuned, &osc.sampleLoop, &osc.sampleReverse, &osc.sampleLoopOwn, &osc.sampleSnap })
            toggle->setBounds ({ toggleX, rowY (row++), toggleW, rowH });
        osc.sampleLoopXfade.setBounds ({});
        pieces.xfadeBar.setBounds ({ toggleX, rowY (row), toggleW, rowH });
        pieces.xfadeBar.setAccent (tint);
    }

    // PITCH: SEMI, FINE and ROOT; SCALE, then CHORD, each named (UI review 31, item 9).
    {
        const auto panel = addPanel ({ cols.x[1], topY, cols.w[1], sampleTopH }, "PITCH");
        const auto c = panelContent (panel);
        auto x = panel.getX() + 7;
        for (auto* knob : { &osc.semi, &osc.fine, &osc.sampleRoot })
        {
            placeKnob (*knob, x, c.getY(), 47, mainDial);
            x += 49;
        }
        const auto cellH = mainDial + nameLine;
        const auto gapH = juce::jlimit (2, 8, (c.getHeight() - cellH - 2 * menuH) / 3);
        const auto y1 = c.getY() + cellH + gapH;
        placeScaleChord (index, c.getX() + 2, y1, y1 + menuH + gapH, c.getWidth() - 4);
    }

    // MIX and UNISON: the one arrangement every engine shares (UI review 31, item 15).
    layoutMixBlock (card, panelContent (addPanel ({ cols.x[2], topY, cols.w[2], sampleTopH }, "MIX")), osc.level);
    layoutUnisonBlock (card, panelContent (addPanel ({ cols.x[3], topY, cols.w[3], sampleTopH }, "UNISON")),
                       { &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread });

    // RANGE: START, END, FADE IN, FADE OUT.
    {
        const auto panel = addPanel ({ cols.x[1], lowY, cols.w[1], sampleBottomH }, "RANGE");
        auto x = panel.getX() + 4;
        for (auto* knob : { &osc.sampleStart, &osc.sampleEnd, &osc.sampleFadeIn, &osc.sampleFadeOut })
        {
            placeKnob (*knob, x, panel.getY() + 17, 38, mainDial);
            x += 38;
        }
    }

    // TEMPO: SYNC over TIME, and BPM.
    {
        const auto panel = addPanel ({ cols.x[2], lowY, cols.w[2], sampleBottomH }, "TEMPO");
        osc.sampleSync.setBounds (inPanel (panel, 8, 18, 100, menuH));
        osc.sampleStretch.setBounds (inPanel (panel, 8, 41, 100, menuH));
        placeKnob (osc.sampleBpm, panel.getX() + 114, panel.getY() + 17, 43, mainDial);
    }

    // PLAYBACK: MODE over QUALITY, PING-PONG over TRANSIENT SAFE, and RANDOM.
    {
        const auto panel = addPanel ({ cols.x[3], lowY, cols.w[3], sampleBottomH }, "PLAYBACK");
        osc.samplePlayback.setBounds (inPanel (panel, 8, 18, 111, menuH));
        osc.sampleQuality.setBounds (inPanel (panel, 8, 41, 111, menuH));
        osc.samplePingPong.setBounds (inPanel (panel, 127, 18, 91, 13));
        osc.sampleStartSafe.setBounds (inPanel (panel, 127, 42, 91, 13));
        placeKnob (osc.sampleStartRandom, panel.getX() + 220, panel.getY() + 17, 45, mainDial);
    }

    pieces.status.setBounds (card.statusArea);
}

void OscPage::layoutGranularPanels (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
    const auto tint = oscColour (index);
    const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
    const auto topY = card.bounds.getY() + 28 - v2Top;
    const auto addPanel = [&] (int column, const juce::String& title)
    {
        const juce::Rectangle<int> area (cols.x[column], topY, cols.w[column], grainH);
        card.panels.push_back ({ area, title, {}, tint });
        return area;
    };

    card.rows = 0;
    card.well = {};

    // CLOUD: the picture takes what the knobs' 3 x 2 grid leaves; FREEZE (and LIVE) sit on its foot.
    {
        const auto panel = addPanel (0, "CLOUD");
        const auto knobsX = panel.getRight() - 13 - 3 * 50;
        const juce::Rectangle<int> picture (panel.getX() + 8, panel.getY() + 18, knobsX - 8 - (panel.getX() + 8), 85);
        waveDisplay (index).setBounds (picture);
        for (auto& item : scrubbers)
            item.setBounds ({});
        KnobControl* grains[] { &osc.grainPosition, &osc.grainScan, &osc.grainSize, &osc.grainDensity, &osc.grainSpray, &osc.grainPitch };
        for (int i = 0; i < 6; ++i)
            placeKnob (*grains[i], knobsX + (i % 3) * 50, panel.getY() + (i < 3 ? 17 : 65), 50, mainDial);
        osc.grainFreeze.setBounds (inPanel (panel, 14, 83, 40, 13));
        osc.grainFreeze.toFront (false);
        if (IlanaSynthAudioProcessor::isEffectBuild)
        {
            osc.grainLive.setBounds ({ picture.getX() + 4, picture.getY() + 4, juce::jmin (40, picture.getWidth() - 8), 12 });
            osc.grainLive.toFront (false);
        }
    }

    // PITCH: SEMI and FINE; TUNED and REVERSE; SCALE, then CHORD, each named (UI review 31, item 9).
    {
        const auto panel = addPanel (1, "PITCH");
        const auto c = panelContent (panel);
        placeKnob (osc.semi, panel.getX() + 34, c.getY(), 46, mainDial);
        placeKnob (osc.fine, panel.getX() + 80, c.getY(), 46, mainDial);
        const auto toggleY = c.getY() + mainDial + nameLine + 2;
        osc.sampleTuned.setBounds ({ panel.getX() + 8, toggleY, 68, 13 });
        osc.sampleReverse.setBounds ({ panel.getX() + 80, toggleY, 72, 13 });
        const auto y1 = toggleY + 13 + 3;
        placeScaleChord (index, c.getX() + 2, y1, y1 + menuH + 2, c.getWidth() - 4);
    }

    // MIX and UNISON: the one arrangement every engine shares (UI review 31, item 15).
    layoutMixBlock (card, panelContent (addPanel (2, "MIX")), osc.level);
    layoutUnisonBlock (card, panelContent (addPanel (3, "UNISON")), { &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread, &osc.grainSpread });

    pieces.status.setBounds (card.statusArea);
}

void OscPage::layoutLivePanels (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const auto tint = oscColour (index);
    const auto inner = card.bounds.reduced (1);
    const auto rowArea = inner.withTrimmedTop (cardHeaderHeight).reduced (cardPad, 0).withTrimmedBottom (cardPad);
    const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
    // (A live input has no unison: INPUT takes the room, MIX keeps its own width at the card's right.)
    const auto mixX = cols.x[3] + cols.w[3] - cols.w[2];
    const juce::Rectangle<int> inputPanel (cols.x[0], rowArea.getY(), mixX - panelGap - cols.x[0], rowArea.getHeight());
    const juce::Rectangle<int> mixPanel (mixX, rowArea.getY(), cols.w[2], rowArea.getHeight());

    card.rows = 0;
    card.well = {};
    card.panels.push_back ({ inputPanel, "INPUT", {}, tint });
    card.panels.push_back ({ mixPanel, "MIX", {}, tint });

    waveDisplay (index).setBounds (panelContent (inputPanel));
    for (auto& item : scrubbers)
        item.setBounds ({});

    // (MIX is the MIX every engine shows, at its width: UI review 31 found the OUT bar stretched to 645 px here.)
    layoutMixBlock (card, panelContent (mixPanel), osc.level);
    pieces.status.setBounds (card.statusArea);
}

void OscPage::layoutCard (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const auto inner = card.bounds.reduced (1);
    card.header = inner.withHeight (cardHeaderHeight);
    const auto body = inner.withTrimmedTop (cardHeaderHeight);

    layoutCardHeader (card);

    if (usesPanels (card.kind))
    {
        if (card.kind == Kind::physical)
            layoutPhysicalPanels (card);
        else if (card.kind == Kind::live)
            layoutLivePanels (card);
        else if (card.kind == Kind::fm)
            layoutFmPanels (card);
        else if (card.kind == Kind::sample)
            layoutSamplePanels (card);
        else if (card.kind == Kind::grain)
            layoutGranularPanels (card);
        else
            layoutWavetablePanels (card);
        return;
    }

    card.rows = rowsOf (index);
    card.columns = 9;
    const auto roomy = card.bounds.getHeight() > compactCardMax + (card.rows - 3) * (28 + rowGap) + twoRowRoom (index);
    card.rowHeight = juce::jlimit (26, 28, (body.getHeight() - (card.rows - 1) * rowGap - 8) / card.rows);
    const auto rowsHeight = card.rowHeight * card.rows + rowGap * (card.rows - 1);
    const auto padTop = juce::jmax (4, (body.getHeight() - rowsHeight) / 2);
    card.well = { body.getX() + 10, body.getY() + juce::jmin (5, padTop), wellWidth, body.getHeight() - 2 * juce::jmin (5, padTop) };
    card.labelX = card.well.getRight() + 10;
    card.gridX = card.labelX + rowLabelWidth + 8;
    card.gridWidth = inner.getRight() - 10 - card.gridX;

    const auto spacing = roomy ? juce::jmax (rowGap, (body.getHeight() - card.rowHeight * card.rows) / (card.rows + 1)) : rowGap;
    for (int r = 0; r < card.rows; ++r)
        card.rowY[(size_t) r] = roomy ? body.getY() + spacing + r * (card.rowHeight + spacing)
                                      : body.getY() + padTop + r * (card.rowHeight + rowGap);

    for (const auto& slot : slotsFor (index))
        placeSlot (card, slot);

    // The well: the wavetable (with its slim line), the operator's envelope
    // or the string.
    const auto electric = card.kind == Kind::physical && isElectric (index);
    waveDisplay (index).setBounds (card.well);
    pieces.opEnvGraph.setBounds (card.well);
    pieces.stringView.setBounds (card.well);
    for (auto& item : scrubbers)
        item.setBounds ({});
    juce::ignoreUnused (electric);

    // The right-hand cells: the FM chip or the output bar in PITCH's, the
    // unison picture in UNISON's.
    // The string's partials take the right-hand cells the string, the
    // exciter and PITCH leave free (two or three columns, down to PITCH);
    // free cells left in the EXCITER row say what the exciter does.
    card.hintArea = {};
    if (card.kind == Kind::physical)
    {
        const auto slots = slotsFor (index);
        const auto pitchRow = card.rows - 2;
        const auto used = [&slots] (int row, int col)
        {
            for (const auto& slot : slots)
                if (slot.row == row && col >= slot.col && col < slot.col + slot.span)
                    return true;
            return false;
        };
        const auto freeRun = [&] (int fromRow, int fromCol)
        {
            for (int r = fromRow; r <= pitchRow; ++r)
                for (int c = fromCol; c < 9; ++c)
                    if (used (r, c))
                        return false;
            return true;
        };
        auto top = pitchRow;
        while (top > 0 && freeRun (top - 1, 7))
            --top;
        const auto from = freeRun (top, 6) ? 6 : 7;
        pieces.partials.setBounds (cellRect (card, top, from, 9 - from).getUnion (cellRect (card, pitchRow, from, 9 - from)).reduced (4, 0));

        if (! physicalRowsMerged (index))
        {
            auto last = 0;
            for (const auto& slot : slots)
                if (slot.row == 1)
                    last = juce::jmax (last, slot.col + slot.span);
            const auto to = top <= 1 ? from : 9;
            if (to - last >= 2)
                card.hintArea = cellRect (card, 1, last, to - last).reduced (6, 0);
        }
    }

    pieces.status.setBounds (card.statusArea);
    // (A wavetable's UNISON row keeps FRM SPR and WRP SPR in columns 6 and 7: the picture takes the last cell, A16-1.)
    if (card.kind != Kind::live)
        pieces.spreadView.setBounds (card.kind == Kind::wavetable ? cellRect (card, 2, 8, 1) : cellRect (card, card.rows - 1, 6, 3));
}

void OscPage::paintOscCard (juce::Graphics& g, const CardGeometry& card) const
{
    const auto index = card.osc;
    const auto tint = oscColour (index);
    const auto off = isOff (index);

    if (off)
        g.beginTransparencyLayer (0.55f);

    IlanaTheme::paintCard (g, card.bounds.toFloat(), 10.0f, tint);
    g.setColour (IlanaTheme::Ui::line.withAlpha (0.6f));
    g.fillRect (juce::Rectangle<int> (card.bounds.getX() + 1, card.header.getBottom() - 1, card.bounds.getWidth() - 2, 1));

    const auto centre = card.header.getCentreY();
    IlanaTheme::paintTag (g, { (float) card.bounds.getX() + 14.0f, (float) centre }, tint);
    g.setColour (IlanaTheme::Ui::text);
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::moduleTitle, true)); // (FILTER's size: UI review 31, item 39)
    IlanaTheme::drawFitted (g, "OSC " + juce::String (index + 1), juce::Rectangle<int> (card.bounds.getX() + 23, centre - 9, 46, 18), juce::Justification::centredLeft, 1);

    if (usesPanels (card.kind))
    {
        paintPanels (g, card);
        if (off)
            g.endTransparencyLayer();
        return;
    }

    // Each row named at its left, in the oscillator's colour.
    if (card.kind == Kind::sample)
        IlanaTheme::paintRecessedPanel (g, card.group.toFloat(), 8.0f);

    for (int r = 0; r < card.rows; ++r)
    {
        g.setColour (tint.withAlpha (0.8f));
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        // (An operator's third row is there only for UNISON or a shaper in use.)
        auto name = rowNameOf (index, r);
        if (card.kind == Kind::fm && r == 2)
        {
            auto shaper = false;
            for (const auto& slot : slotsFor (index))
                shaper = shaper || (slot.row == 2 && slot.item != &controls[(size_t) index]->unison);
            if (! shaper && ! unisonShown (index))
                continue;
            if (shaper)
                name = unisonShown (index) ? "MORE" : "SHAPE";
        }
        IlanaTheme::drawFitted (g, name,
                                juce::Rectangle<int> (card.labelX, card.rowY[(size_t) r], card.labelWidth, card.rowHeight), juce::Justification::centredLeft, 1);
    }

    if (! card.hintArea.isEmpty())
    {
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
        IlanaTheme::drawFitted (g, physicalHint (index), card.hintArea, juce::Justification::centredLeft, 2);
    }

    for (const auto y : card.separatorY)
    {
        g.setColour (IlanaTheme::Ui::line.withAlpha (0.8f));
        g.fillRect (juce::Rectangle<int> (card.group.getX() + 8, y, card.group.getWidth() - 16, 1));
    }

    if (off)
        g.endTransparencyLayer();
}

void OscPage::paintPanels (juce::Graphics& g, const CardGeometry& card) const
{
    paintPanelList (g, card.panels);

    g.setColour (IlanaTheme::Ui::text3);
    for (const auto& label : card.labels)
    {
        g.setColour (label.bright ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3);
        g.setFont (label.size > 0.0f ? IlanaTheme::font (label.size) : label.hint ? IlanaTheme::font (7.6f) : IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true).withKerningFactor (0.09f));
        IlanaTheme::drawFitted (g, label.text, label.area, label.hint && label.size <= 0.0f ? juce::Justification::topLeft : juce::Justification::centredLeft, label.lines);
    }
}

void OscPage::paintPanelList (juce::Graphics& g, const std::vector<CardGeometry::Panel>& panels) const
{
    for (const auto& panel : panels)
    {
        const auto area = panel.area.toFloat();
        g.setColour (IlanaTheme::Ui::raised.interpolatedWith (IlanaTheme::Ui::panel, 0.55f));
        g.fillRoundedRectangle (area, 7.0f);
        {
            juce::Path shape;
            shape.addRoundedRectangle (area, 7.0f);
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (panel.area.withHeight (2));
            g.setColour (panel.colour);
            g.fillPath (shape);
        }
        g.setColour (IlanaTheme::Ui::line);
        g.drawRoundedRectangle (area.reduced (0.5f), 6.5f, 1.0f);
        g.setColour (panel.colour);
        g.fillRect (panel.area.withHeight (2).reduced (5, 0));

        const auto titleFont = IlanaTheme::innerTitleFont(); // (one inner title style: UI review 31, item 39)
        const auto titleArea = juce::Rectangle<int> (panel.area.getX() + 6, panel.area.getY() + panelTop, panel.area.getWidth() - 12, panelTitleH - 1);
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (titleFont);
        const auto titleWidth = juce::GlyphArrangement::getStringWidthInt (juce::Font (titleFont), panel.title) + 6;
        IlanaTheme::drawFitted (g, panel.title, titleArea, juce::Justification::centredLeft, 1);
        if (panel.note.isNotEmpty())
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedLabel));
            IlanaTheme::drawFitted (g, panel.note, titleArea.withTrimmedLeft (titleWidth), juce::Justification::centredLeft, 1);
        }
    }
}

int OscPage::textWidth (const juce::String& text, float size, bool bold)
{
    return juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (size, bold)), text) + 2;
}

void OscPage::placeStripRow (juce::Rectangle<int> card, std::initializer_list<juce::Component*> items, int cell) const
{
    const auto content = card.reduced (stripPad, 0);
    const auto widthOf = [cell] (juce::Component* item) { return dynamic_cast<KnobControl*> (item) != nullptr ? cell : stripMenuW; };
    auto used = 0;
    for (auto* item : items)
        used += widthOf (item);
    const auto each = (float) juce::jmax (0, content.getWidth() - used) / (float) juce::jmax (1, (int) items.size());
    auto x = (float) content.getX() + each * 0.5f;
    for (auto* item : items)
    {
        const auto left = juce::roundToInt (x);
        if (auto* knob = dynamic_cast<KnobControl*> (item)) // (the name's room is two lines: two-word names wrap)
            knob->setBounds (KnobControl::packedBoundsFor ({ left, card.getY() + stripDialTop, cell, stripDial + nameLine + stripWrapLine }));
        else // (a compact menu: its name over an 18 px box, centred on the dials)
            item->setBounds ({ left, card.getY() + stripDialTop + 2, stripMenuW, 32 });
        x += (float) widthOf (item) + each;
    }
}

void OscPage::placeLaneMenu (juce::Rectangle<int> card, const juce::String& name, ComboControl& menu)
{
    const auto lane = juce::Rectangle<int> (card.getX() + stripPad, card.getY() + stripLaneTop, card.getWidth() - 2 * stripPad, stripLaneH);
    const auto nameW = textWidth (name, stripLaneText, true) + 4;
    laneLabels.push_back ({ lane.withWidth (nameW), name });
    menu.setBounds (lane.withTrimmedLeft (nameW + 2));
}

void OscPage::layoutStrip ()
{
    stripPanels.clear();
    laneLabels.clear();

    // The mockup's widths (152, 108, 102, 160, 160, 324 of 1006 px), to the page's width.
    static constexpr int weights[] { 182, 104, 102, 147, 147, 324 };
    static const char* const titles[] { "STEREO", "NOISE", "SUB", "STRINGS", "SOUNDBOARD", "KEYS" };
    const auto avail = (float) (stripArea.getWidth() - 5 * stripGap);
    std::array<juce::Rectangle<int>, 6> card;
    auto x = stripArea.getX();
    for (size_t i = 0; i < card.size(); ++i)
    {
        const auto width = i + 1 == card.size() ? stripArea.getRight() - x : juce::roundToInt ((float) weights[i] * avail / 1006.0f);
        card[i] = { x, stripArea.getY(), width, stripCardH };
        stripPanels.push_back ({ card[i], titles[i], {}, IlanaTheme::accent() });
        x += width + stripGap;
    }

    // The switches at the headers' right.
    for (const auto& [toggle, index] : { std::pair<ToggleControl*, size_t> { subOscOn.get(), 2 }, { &symOn, 3 }, { &sbOn, 4 } })
        toggle->setBounds ({ card[index].getRight() - stripPad - 26, card[index].getY() + (stripHeaderH - 14) / 2 + 1, 26, 14 });

    placeStripRow (card[0], { voiceSpread.get(), unisonRandom.get(), drift.get(), tuneLoose.get() }, stripCellStereo);
    looseBoth.setBounds (card[0].withTrimmedLeft (stripPad).withTrimmedRight (stripPad).withTop (card[0].getY() + stripLaneTop).withHeight (stripLaneH).withSizeKeepingCentre (card[0].getWidth() - 2 * stripPad, 15));
    placeStripRow (card[1], { noiseStrip.get(), noiseColourStrip.get() });
    placeStripRow (card[2], { subOscLevel.get(), &subOctave }, 36);
    placeStripRow (card[3], { &symAmount, &symCount, &symDecay });
    placeStripRow (card[4], { &sbSize, &sbTone, &sbMix });
    placeStripRow (card[5], { &stretch, &pedalRes, &mechKey, &mechDamper, &mechPedal }, 62); // (room for RESONANCE)

    placeLaneMenu (card[1], "TYPE", noiseType);
    placeLaneMenu (card[2], "WAVE", subShape);
    placeLaneMenu (card[4], "MODEL", sbModel);
    {
        const auto lane = juce::Rectangle<int> (card[3].getX() + stripPad, card[3].getY() + stripLaneTop, card[3].getWidth() - 2 * stripPad, stripLaneH);
        tuneButton.setBounds (lane.withLeft (lane.getRight() - 22));
        symManual.setBounds (lane.withTrimmedRight (26).withSizeKeepingCentre (lane.getWidth() - 26, 15));
        stringsCard = card[3];
    }

    if (tuningPopover.isVisible())
        tuningPopover.setBounds (tuningBounds());
}

juce::Rectangle<int> OscPage::tuningBounds () const
{
    const auto width = TuningPopover::widthFor (6), height = TuningPopover::height;
    const auto left = juce::jlimit (sideMargin, getWidth() - sideMargin - width, stringsCard.getCentreX() - width / 2);
    return { left, stringsCard.getY() - height - 4, width, height };
}

void OscPage::showTuning (bool show)
{
    show = show && readBool ("sym_manual") && ! embedded;
    if (show == (tuningPopover.isVisible() && ! tuningGrow.isClosing()))
        return;

    if (show)
    {
        tuningPopover.setBounds (tuningBounds());
        tuningPopover.setVisible (true);
        tuningPopover.toFront (false);
        tuningGrow.open (getLocalPoint (&tuneButton, tuneButton.getLocalBounds().getCentre()).toFloat());
    }
    else
    {
        tuningGrow.close ([safe = juce::Component::SafePointer<juce::Component> (&tuningPopover)]
                          {
                              if (safe != nullptr)
                                  safe->setVisible (false);
                          });
    }
    tuneButton.setToggleState (show, juce::dontSendNotification);
}

bool OscPage::closeTuning ()
{
    if (! tuningPopover.isVisible() || tuningGrow.isClosing())
        return false;
    showTuning (false);
    return true;
}

void OscPage::paintStrip (juce::Graphics& g) const
{
    for (const auto& panel : stripPanels)
    {
        const auto area = panel.area.toFloat();
        g.setColour (IlanaTheme::Ui::raised.interpolatedWith (IlanaTheme::Ui::panel, 0.55f));
        g.fillRoundedRectangle (area, 7.0f);
        {
            juce::Path shape;
            shape.addRoundedRectangle (area, 7.0f);
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (panel.area.withHeight (2));
            g.setColour (panel.colour);
            g.fillPath (shape);
        }
        g.setColour (IlanaTheme::Ui::line);
        g.drawRoundedRectangle (area.reduced (0.5f), 6.5f, 1.0f);
        g.fillRect (panel.area.getX() + 1, panel.area.getY() + stripHeaderH, panel.area.getWidth() - 2, 1);

        g.setColour (panel.colour);
        g.setFont (IlanaTheme::font (stripTitleText, true).withKerningFactor (0.06f));
        IlanaTheme::drawFitted (g, panel.title, juce::Rectangle<int> (panel.area.getX() + stripPad, panel.area.getY() + 2, panel.area.getWidth() - 2 * stripPad - 30, stripHeaderH - 2),
                                juce::Justification::centredLeft, 1);
    }

    g.setColour (IlanaTheme::Ui::text2);
    g.setFont (IlanaTheme::font (stripLaneText, true).withKerningFactor (0.06f));
    for (const auto& [area, name] : laneLabels)
        g.drawText (name, area, juce::Justification::centredLeft, false);
}

void OscPage::applyStripStyle ()
{
    for (auto* knob : { voiceSpread.get(), unisonRandom.get(), drift.get(), tuneLoose.get(), noiseStrip.get(), noiseColourStrip.get(), subOscLevel.get(),
                        &symAmount, &symCount, &symDecay, &sbSize, &sbTone, &sbMix, &stretch, &pedalRes, &mechKey, &mechDamper, &mechPedal })
    {
        knob->setPackedDial ((float) stripDial);
        knob->setPackedNameWrap (true, true); // (two-word names on two lines, as the mockup's)
        knob->setPackedNameSize (stripNameText);
    }
    for (auto& note : symNotes)
        note->setPackedDial ((float) stripDial);
    for (auto* menu : { &subShape, &sbModel, &noiseType })
    {
        menu->setPackedMenu (true);
        menu->getComboBox().getProperties().set ("textPrefix", juce::String()); // (the name stands before the box)
        menu->getComboBox().getProperties().set ("packedMenuSize", stripTitleText);
    }
    symManual.setPackedName (ToggleControl::NamePlace::right);
    symManual.setRightNameSize (stripNameText);
    looseBoth.setPackedName (ToggleControl::NamePlace::right);
    looseBoth.setRightNameSize (stripNameText);
    if (! tuneButton.getProperties().contains ("packedButton"))
        tuneButton.getProperties().set ("packedButton", true);
}

void OscPage::scrollTo (int osc)
{
    auto* viewport = findParentComponentOfClass<juce::Viewport>();

    if (viewport == nullptr)
        return;

    const auto area = osc >= 0 ? getCardBounds (osc) : stripArea;

    if (area.isEmpty())
        return;

    const auto top = viewport->getViewPositionY();
    const auto height = viewport->getViewHeight();

    if (area.getY() < top)
        viewport->setViewPosition (0, juce::jmax (0, area.getY() - topMargin));
    else if (area.getBottom() + bottomMargin > top + height)
        viewport->setViewPosition (0, area.getBottom() + bottomMargin - height);
}

juce::String OscPage::layoutKey () const
{
    juce::String key;
    for (const auto osc : shownList())
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) osc]);
        key << osc << ":" << getMode (osc) << (OscRole::usesOperatorEg (processorRef, osc) ? "o" : "-") << OscRole::tuning (processorRef, osc)
            << (readFloat (prefix + "_unison") > 1.5f ? "u" : "-") << (isElectric (osc) ? "e" : "-")
            << (getMode (osc) == 1 ? juce::String (juce::roundToInt (readFloat (prefix + "_excite"))) : juce::String()) << ";";
    }
    key << (readBool ("sym_manual") ? "m" : "-") << (canAdd() ? "+" : "=");
    return key;
}

std::vector<KnobControl*> OscPage::cardKnobs (OscControls& osc)
{
    return { &osc.level, &osc.pan, &osc.semi, &osc.fine, &osc.unison, &osc.detune, &osc.spread,
             &osc.stringDecay, &osc.stringDamp, &osc.stringSustain, &osc.sampleStart, &osc.sampleEnd,
             &osc.sampleFadeIn, &osc.sampleFadeOut, &osc.sampleLoopXfade, &osc.sampleStartRandom, &osc.sampleRoot, &osc.sampleBpm, &osc.warpAmt, &osc.uniBlend, &osc.uniFrame, &osc.uniWarp, &osc.spectralAmt,
             &osc.grainPosition, &osc.grainScan, &osc.grainSize, &osc.grainDensity, &osc.grainSpray, &osc.grainPitch,
             &osc.grainSpread, &osc.warp2Amt, &osc.ratio, &osc.fixedHz, &osc.egOut,
             &osc.trim, &osc.feedback };
}

std::vector<KnobControl*> OscPage::stripKnobs ()
{
    std::vector<KnobControl*> knobs { voiceSpread.get(), unisonRandom.get(),
                                      drift.get(), tuneLoose.get(), noiseStrip.get(), noiseColourStrip.get(), subOscLevel.get(), &symAmount,
                                      &symDecay, &symCount, &sbMix, &sbTone, &sbSize, &stretch, &pedalRes, &mechKey,
                                      &mechDamper, &mechPedal };
    for (auto& note : symNotes)
        knobs.push_back (note.get());
    return knobs;
}

bool OscPage::readBool (const juce::String& id) const
{
    if (const auto* value = processorRef.apvts.getRawParameterValue (id))
        return value->load() > 0.5f;

    return true;
}

float OscPage::readFloat (const juce::String& id) const
{
    const auto* value = processorRef.apvts.getRawParameterValue (id);
    return value != nullptr ? value->load() : 0.0f;
}

bool OscPage::isOff (int index) const
{
    return ! readBool (juce::String (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, index)]) + "_on");
}

int OscPage::numShown () const
{
    auto count = 0;
    for (int i = 0; i < OscillatorIds::count; ++i)
        count += processorRef.isOscillatorShown (i) ? 1 : 0;
    return count;
}

void OscPage::updateTabItems ()
{

    const auto shown = shownList();

    oscTabs.setOscillators (shown, [this] (int osc) { return ! isOff (osc); },
                            [this] (int osc)
                            {
                                const auto role = OscRole::describe (processorRef, osc);
                                return "OSC " + juce::String (osc + 1) + ": " + OscRole::modeName (getMode (osc))
                                       + (role.isNotEmpty() ? ", " + OscRole::describeLong (processorRef, osc) : juce::String())
                                       + (isOff (osc) ? ", switched off" : "") + ".  Right-click its header to switch it off or remove it.";
                            },
                            [this] (int osc)
                            {
                                if (osc != selected || isOff (osc))
                                    return juce::String();
                                // (The tag is the type: FM / DX7 for an operator.)
                                return OscRole::modeName (getMode (osc)).toUpperCase();
                            });
    oscTabs.setSelectedOsc (selected);

    for (int osc = 0; osc < OscillatorIds::count; ++osc)
        if (const auto name = juce::String (OscRole::outputKnobName (processorRef, osc)); controls[(size_t) osc]->egOut.getLabelText() != name)
            controls[(size_t) osc]->egOut.setLabelText (name);
}

void OscPage::updateStatus (int index)
{
        auto& view = aux[(size_t) index]->status;
        const auto tint = oscColour (index);
        juce::StringArray candidates;
        auto colour = tint;
        const auto sources = OscRole::sources (processorRef, index);
        const auto targets = OscRole::targets (processorRef, index);

        if (! sources.empty())
            colour = oscColour (sources.front());
        else if (! targets.empty())
            colour = oscColour (targets.front());

        if (OscRole::isOperator (processorRef, index))
        {
            const auto role = OscRole::describe (processorRef, index);
            candidates.add ("OPERATOR  " + role);
            candidates.add (role.isNotEmpty() ? role : juce::String ("OPERATOR"));
            candidates.add ("OP");
        }
        else if (const auto role = OscRole::describeLong (processorRef, index); role.isNotEmpty())
        {
            candidates.add (role);
            candidates.add (OscRole::describe (processorRef, index));
            candidates.add ("FM");
        }

        juce::String chip;
        const auto room = juce::jmax (40, view.getWidth() - 26);
        for (const auto& candidate : candidates)
            if (candidate.isNotEmpty() && juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (6.8f, true).withKerningFactor (0.06f)), candidate) <= room)
            {
                chip = candidate;
                break;
            }

        const auto link = chip.isNotEmpty() && FmOperatorInfo::hooks().openOperator != nullptr;
        const auto full = OscRole::describeLong (processorRef, index);
        view.update (chip, colour, link, chip.isEmpty() ? "The oscillator's output level" : full + (link ? "\nClick to open it on the FM page" : ""));
        aux[(size_t) index]->outBar.update ({}, tint, false, "The oscillator's output level (its LEVEL, before the filters)");
    }

void OscPage::updateCardPictures ()
{
    for (const auto index : shownList())
    {
        aux[(size_t) index]->spreadView.update();
        aux[(size_t) index]->partials.update();
        if (kindOf (index) == Kind::wavetable)
        {
            const auto [frame, total] = waveDisplay (index).getFramePlaying();
            aux[(size_t) index]->frameTag.setFrame (frame, total);
        }
        aux[(size_t) index]->octDown.setEnabled (canStepOctave (index, -1));
        aux[(size_t) index]->octUp.setEnabled (canStepOctave (index, 1));
        updateStatus (index);
        dimSampleButtons (index);

        const auto* sample = processorRef.getSampleForOsc (index);
        aux[(size_t) index]->sampleNameButton.setCaptionAndName (kindOf (index) == Kind::grain ? "SOURCE" : "SAMPLE",
                                                                 sample != nullptr && sample->getNumSamples() >= 2 ? (sample->name.isNotEmpty() ? sample->name : juce::String ("Loaded sample")) : juce::String ("None"));
    }

    getProperties().set ("caption", OscRole::describeLong (processorRef, selected)); // for the UI test
}

void OscPage::showColourPicker (int band)
{
    for (const auto& card : cards)
        if (card.osc == band)
            SectionColourPicker::show (processorRef, SectionColours::oscKey (band), "OSC " + juce::String (band + 1), *this,
                                       juce::Rectangle<int> (card.bounds.getX() + 4, card.header.getY(), 20, card.header.getHeight()));
}

void OscPage::showOscMenu (int band, juce::Component* target)
{
    const auto on = ! isOff (band);
    juce::PopupMenu menu;
    menu.addSectionHeader ("OSC " + juce::String (band + 1));
    menu.addItem (1, on ? "Switch off" : "Switch on");
    menu.addItem (3, "Duplicate oscillator", canAdd());
    menu.addItem (2, "Remove oscillator", numShown() > 1);
    ModuleMenu::addItems (menu, processorRef, ModuleMenu::Kind::Oscillator, band);
    menu.addSeparator();
    menu.addItem (4, "Colour...");
    juce::Component::SafePointer<OscPage> safe (this);
    menu.showMenuAsync (target != nullptr ? IlanaTheme::menuOptions (target)
                                          : IlanaTheme::menuOptions (this).withMousePosition(),
                        [safe, band, on] (int result)
                        {
                            if (safe == nullptr || result == 0)
                                return;

                            auto& p = safe->processorRef;
                            const auto name = "OSC " + juce::String (band + 1);

                            if (result == 4)
                            {
                                safe->showColourPicker (band);
                                return;
                            }

                            if (result == 2)
                                safe->removeOscillatorCard (band);
                            else if (result == 3)
                                safe->duplicate (band);
                            else if (auto* parameter = p.apvts.getParameter (juce::String (OscillatorIds::prefixes[(size_t) band]) + "_on"))
                                p.performEdit (name + (on ? " off" : " on"), [parameter, on]
                                {
                                    parameter->beginChangeGesture();
                                    HandEdit::set (*parameter, on ? 0.0f : 1.0f);
                                    parameter->endChangeGesture();
                                });

                            safe->updateModeVisibility();
                            safe->updateEnabled();
                        });
}

WaveDisplay& OscPage::waveDisplay (int index)
{
    return *waveDisplays[(size_t) juce::jlimit (0, OscillatorIds::count - 1, index)];
}

juce::TextButton& OscPage::loadButton (int index)
{
    return *loadButtons[(size_t) juce::jlimit (0, OscillatorIds::count - 1, index)];
}

int OscPage::getMode (int oscIndex) const
{
    const auto id = juce::String (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, oscIndex)]) + "_mode";
    const auto* value = processorRef.apvts.getRawParameterValue (id);
    return value != nullptr ? (int) value->load() : 0;
}

void OscPage::setupLoadButton (juce::TextButton& button, const juce::String& tableId, int tableChoiceOffset)
{
    button.setTooltip ("Load a wavetable (.wav of single-cycle frames), or turn any recording into a wavetable");
    button.onClick = [this, &button, tableId, tableChoiceOffset]
    {
        if (chooserOpen)
            return;

        juce::PopupMenu menu;
        menu.addItem (1, "Load wavetable file...");
        menu.addItem (2, "Make a wavetable from any audio...");
        menu.addItem (4, "Vocode: harmonics follow the audio's spectrum...");
        menu.addItem (5, "Time slice: equal slices of the audio, one cycle each...");
        menu.addSeparator();
        menu.addItem (3, "(Any audio: the pitch is detected and one cycle per frame is taken across the file)", false);

        juce::Component::SafePointer<OscPage> safeMenu (this);
        menu.showMenuAsync (IlanaTheme::menuOptions (&button),
                            [safeMenu, tableId, tableChoiceOffset] (int result)
                            {
                                if (safeMenu != nullptr && (result == 1 || result == 2 || result == 4 || result == 5))
                                    safeMenu->chooseTable (tableId, tableChoiceOffset,
                                                           result == 2 ? Wavetable::LoadMode::Resynthesize
                                                           : result == 4 ? Wavetable::LoadMode::Vocode
                                                           : result == 5 ? Wavetable::LoadMode::TimeSlice
                                                                         : Wavetable::LoadMode::Automatic);
                            });
    };
}

void OscPage::chooseTable (const juce::String& tableId, int tableChoiceOffset, Wavetable::LoadMode mode)
{
    chooserOpen = true;

    for (int index = 0; index < OscillatorIds::count; ++index)
        loadButton (index).setEnabled (false);

    if (tableChooser == nullptr)
        tableChooser = std::make_unique<juce::FileChooser> (
            "Load Wavetable or Audio",
            juce::File::getSpecialLocation (juce::File::userMusicDirectory),
            "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");

    juce::Component::SafePointer<OscPage> safeThis (this);

    tableChooser->launchAsync (juce::FileBrowserComponent::openMode
                                   | juce::FileBrowserComponent::canSelectFiles,
                               [safeThis, tableId, tableChoiceOffset, mode] (const juce::FileChooser& chooser)
                               {
                                   if (safeThis == nullptr)
                                       return;

                                   safeThis->chooserOpen = false;
                                   safeThis->updateEnabled();

                                   const auto file = chooser.getResult();

                                   if (file.existsAsFile())
                                       safeThis->loadTableFile (tableId, tableChoiceOffset, file, mode);
                               });
}

void OscPage::loadTableFile (const juce::String& tableId, int tableChoiceOffset, const juce::File& file, Wavetable::LoadMode mode)
{
    const auto factoryCount = TableFactory::getNumFactoryTables();
    const auto domain = juce::jmax (0, readTableChoiceIndex (tableId) - tableChoiceOffset);
    // A User table selected is replaced; with a factory table
    // selected the file goes to a free User slot (never over
    // another oscillator's table).
    auto slot = domain >= factoryCount && domain < factoryCount + IlanaSynthAudioProcessor::numUserSlots
                    ? juce::jlimit (0, IlanaSynthAudioProcessor::numUserSlots - 1, domain - factoryCount)
                    : processorRef.findFreeUserSlot();

    if (slot < 0)
    {
        ConfirmOverlay::tell (nullptr, "Load wavetable", "All " + juce::String (IlanaSynthAudioProcessor::numUserSlots) + " patch tables are in use. Pick a User table to replace it.");
        return;
    }

    processorRef.beginEdit ("Load wavetable"); // the table and the choice: one undo step
    if (processorRef.loadUserWavetable (slot, file, mode))
    {
        if (auto* parameter = processorRef.apvts.getParameter (tableId))
            HandEdit::set (*parameter, parameter->convertTo0to1 ((float) (tableChoiceOffset + factoryCount + slot)));
    }
    else
    {
        ConfirmOverlay::tell (nullptr, "Load wavetable", "Couldn't read " + file.getFileName() + " as a wavetable.");
    }
    processorRef.endEdit();
}

void OscPage::askDroppedFile (int oscIndex, const juce::File& file)
{
    const auto tableId = juce::String (OscillatorIds::prefixes[(size_t) oscIndex]) + "_table";
    juce::PopupMenu menu;
    menu.addSectionHeader (file.getFileName());
    menu.addItem (1, "Load as a wavetable");
    menu.addItem (2, "Make a wavetable from this audio");
    menu.addItem (4, "Vocode: harmonics follow the audio's spectrum");
    menu.addItem (5, "Time slice: equal slices, one cycle each");
    menu.addSeparator();
    menu.addItem (6, "Use as a sample instead");

    juce::Component::SafePointer<OscPage> safeThis (this);
    menu.showMenuAsync (IlanaTheme::menuOptions (&waveDisplay (oscIndex)),
                        [safeThis, tableId, file, oscIndex] (int result)
                        {
                            if (safeThis == nullptr || result == 0)
                                return;

                            if (result == 6)
                                safeThis->waveDisplay (oscIndex).loadSampleFile (file);
                            else
                                safeThis->loadTableFile (tableId, 0, file,
                                                         result == 2 ? Wavetable::LoadMode::Resynthesize
                                                         : result == 4 ? Wavetable::LoadMode::Vocode
                                                         : result == 5 ? Wavetable::LoadMode::TimeSlice
                                                                       : Wavetable::LoadMode::Automatic);
                        });
}

std::vector<juce::Component*> OscPage::componentsOf (int i)
{
    auto& osc = *controls[(size_t) i];
    auto& phys = *physical[(size_t) i];
    auto& pieces = *aux[(size_t) i];
    return { &osc.on, &osc.sampleTuned, &osc.sampleLoop, &osc.sampleReverse, &osc.sampleLoopOwn, &osc.sampleSnap, &osc.mode, &osc.table, &osc.frameBlend,
             &osc.excite, &osc.chord, &osc.ampEnv, &osc.warp, &osc.uniMode, &osc.scale, &osc.scaleRoot, &osc.spectral,
             &osc.level, &osc.pan, &osc.semi, &osc.fine, &osc.unison, &osc.detune, &osc.spread,
             &osc.stringDecay, &osc.stringDamp, &osc.stringSustain, &osc.sampleStart, &osc.sampleEnd,
             &osc.sampleFadeIn, &osc.sampleFadeOut, &osc.sampleLoopXfade, &osc.sampleRoot, &osc.sampleSync, &osc.sampleBpm, &osc.sampleStretch, &osc.samplePlayback, &osc.samplePingPong, &osc.sampleStartRandom, &osc.sampleStartSafe, &osc.sampleQuality,
             &osc.warpAmt, &osc.uniBlend, &osc.uniFrame, &osc.uniWarp, &osc.spectralAmt,
             &osc.grainPosition, &osc.grainScan, &osc.grainFreeze, &osc.grainSize, &osc.grainDensity, &osc.grainSpray, &osc.grainPitch,
             &osc.grainSpread, &osc.grainLive, &osc.warp2, &osc.warp2Amt,
             &osc.tune, &osc.ratio, &osc.fixedHz, &osc.egOut, &osc.trim, &osc.feedback, &osc.feedbackType,
             &phys.stiffness, &phys.pickup, &phys.click, &phys.excitePos, &phys.hardness,
             &phys.pickPos, &phys.bowPressure, &phys.bowSpeed, &phys.bridgeBuzz, &phys.fretRattle,
             &phys.hammer, &phys.couple, &phys.damper, &phys.registerMap, &phys.slap,
             &phys.epDistance, &phys.epPosition, &phys.fbGain, &phys.fbDistance, &phys.modalSize, &phys.modalScale, &waveDisplay (i), &scrubbers[(size_t) i], &loadButton (i), editButtons[(size_t) i].get(),
             bounceButtons[(size_t) i].get(), &pieces.stringView, &pieces.opEnvGraph, &pieces.spreadView, &pieces.partials, &pieces.status,
             &pieces.opEnvButton, &pieces.sampleLoadButton, &pieces.sampleSliceButton, &pieces.sampleExportButton, &pieces.sampleZonesButton, &pieces.sampleDetectButton, &pieces.sampleNameButton,
             &pieces.removeButton, &pieces.moreButton, &pieces.octDown, &pieces.octUp, &pieces.frameTag,
             &pieces.typeBar, &pieces.routeBar, &pieces.outBar, &pieces.prevTable, &pieces.nextTable, &pieces.exciterPills, &pieces.exciterSwitch,
             &phys.resAmount, &phys.resOn, &phys.resBoard };
}

void OscPage::applyCardStyle (int index)
{
    const auto kind = kindOf (index);
    const auto panels = usesPanels (kind);
    auto& osc = *controls[(size_t) index];

    for (auto* knob : { &osc.level, &osc.pan, &osc.semi, &osc.fine, &osc.ratio, &osc.fixedHz, &osc.unison, &osc.detune, &osc.spread,
                        &osc.uniBlend, &osc.uniFrame, &osc.uniWarp, &osc.egOut, &osc.sampleStart, &osc.sampleEnd,
                        &osc.sampleFadeIn, &osc.sampleFadeOut, &osc.sampleLoopXfade, &osc.sampleRoot, &osc.sampleBpm, &osc.sampleStartRandom,
                        &osc.grainPosition, &osc.grainScan, &osc.grainSize, &osc.grainDensity, &osc.grainSpray, &osc.grainPitch, &osc.grainSpread })
        knob->setPackedDial (panels ? (float) mainDial : 0.0f);
    // (VOICES at the same dial as its row on every card, as mockup v4: UI review 26 found it 7 px off the row's baseline.)
    osc.unison.setPackedDial (panels ? (float) mainDial : 0.0f);
    osc.feedback.setPackedDial (kind == Kind::fm ? (float) mainDial : 0.0f);
    osc.sampleLoopXfade.setPackedDial (panels ? (float) mainDial : 0.0f); // (the regular dial, third row of the toggle grid)
    // (The unit of an operator's OUTPUT and of a cloud's SIZE sits under the number, as on every packed dial,
    // so "0.0 dB" and "80 ms" keep clear of the ring.)
    osc.egOut.setPackedValueRoom (panels ? 12 : 0);
    // (The same for a ratio and a cloud's SCAN: "×1.00" and "0.00x" lose their last digit's room, not their size.)
    osc.ratio.setPackedValueRoom (panels ? 12 : 0);
    osc.fixedHz.setPackedValueRoom (panels ? 12 : 0);
    osc.grainScan.setPackedValueRoom (panels ? 12 : 0);
    osc.grainSize.setPackedValueRoom (panels ? 12 : 0);
    for (auto* knob : { &osc.warpAmt, &osc.warp2Amt, &osc.spectralAmt })
    {
        knob->setPackedDial (panels ? (float) ampDial : 0.0f);
        knob->setPackedValueSize (panels ? (float) ampValueDial * KnobControl::kPackedValueScale : 0.0f);
        knob->setLabelText ("AMT"); // (the wavetable card names them once, over the column: layoutWavetablePanels)
    }

    for (auto* menu : { &osc.warp, &osc.warp2, &osc.spectral, &osc.tune, &osc.ampEnv, &osc.scale, &osc.scaleRoot, &osc.chord, &osc.uniMode, &osc.feedbackType, &osc.sampleSync, &osc.sampleStretch, &osc.samplePlayback, &osc.sampleQuality })
        menu->setPackedMenu (panels);
    osc.table.setPackedMenu (kind == Kind::wavetable || kind == Kind::fm);
    osc.frameBlend.setPackedMenu (kind == Kind::wavetable);
    // Header-line menus draw bare (no well): they read as words in a line of words (UI polish 2026-11-25).
    for (auto* menu : { &osc.table, &osc.frameBlend, &osc.excite, &osc.uniMode })
        menu->getComboBox().getProperties().set ("bare", true);
    waveDisplay (index).setFrameReadout (kind != Kind::wavetable);

    // Physical (review 23): its own knobs packed too, the switch with its name under it.
    const auto string = kind == Kind::physical;
    auto& phys = *physical[(size_t) index];
    for (auto* knob : { &phys.stiffness, &phys.pickup, &phys.click, &phys.excitePos, &phys.hardness, &phys.pickPos, &phys.bowPressure, &phys.bowSpeed,
                        &phys.bridgeBuzz, &phys.fretRattle, &phys.hammer, &phys.couple, &phys.damper, &phys.registerMap,
                        &phys.epDistance, &phys.epPosition, &phys.fbGain, &phys.fbDistance, &phys.modalSize, &phys.modalScale, &phys.resAmount,
                        &osc.stringDecay, &osc.stringDamp, &osc.stringSustain })
        knob->setPackedDial (string ? (float) mainDial : 0.0f);
    phys.slap.setPackedName (string ? ToggleControl::NamePlace::leftFlush : ToggleControl::NamePlace::none);
    // The sample card's switches: the pill with its name to the right, as the packed menus read.
    for (auto* toggle : { &osc.sampleTuned, &osc.sampleLoop, &osc.sampleReverse, &osc.sampleLoopOwn, &osc.sampleSnap, &osc.samplePingPong, &osc.sampleStartSafe,
                          &osc.grainFreeze, &osc.grainLive })
    {
        toggle->setPackedName (kind == Kind::sample || kind == Kind::grain ? ToggleControl::NamePlace::leftFlush : ToggleControl::NamePlace::none);
        toggle->setSwitchColour (oscColour (index)); // (the card's amber, not the app's orange)
    }
    // (FREEZE and LIVE are chips on the cloud picture: the pill first, its name after.)
    for (auto* toggle : { &osc.grainFreeze, &osc.grainLive })
    {
        const auto chip = kind == Kind::grain;
        auto& properties = toggle->getButton().getProperties();
        if (chip)
        {
            properties.remove ("switch");
            properties.set ("pill", true);
            properties.set ("pillFontSize", 6.0f); // the mock's small chip caption
        }
        else
        {
            properties.set ("switch", true);
            properties.remove ("pill");
        }
        toggle->getButton().setColour (juce::TextButton::buttonOnColourId, oscColour (index));
        toggle->setPackedName (ToggleControl::NamePlace::none);
        toggle->setBareSwitch (chip);
        toggle->getButton().repaint();
    }
    osc.sampleStartRandom.setLabelText (kind == Kind::sample ? "RANDOM" : "RANDOM START");
    osc.samplePlayback.setLabelText (kind == Kind::sample ? "MODE" : "PLAYBACK");
    phys.resBoard.setPackedMenu (string);
    osc.ampEnv.setLabelText (panels ? "ENV" : "ENVELOPE");
    osc.tune.setLabelText ("TUNING");
    // (These two say what they are by their value alone.)
    osc.scaleRoot.getComboBox().getProperties().set ("textPrefix", juce::String());
    // (The Physical card's mode menu spans the UNISON panel under the dials, as CHORD does under PITCH's: it is
    // named like CHORD, 2026-11-17 ilana.)
    osc.uniMode.getComboBox().getProperties().set ("textPrefix", kind == Kind::physical ? juce::String ("MODE") : juce::String());
    osc.scaleRoot.getComboBox().repaint();
    osc.uniMode.getComboBox().repaint();

    // The header's buttons: the packed size, whatever the type.
    auto& pieces = *aux[(size_t) index];
    for (auto* button : { &loadButton (index), &pieces.sampleLoadButton, &pieces.sampleDetectButton, &pieces.sampleZonesButton, &pieces.sampleSliceButton, &pieces.sampleExportButton, &pieces.opEnvButton,
                          editButtons[(size_t) index].get(), bounceButtons[(size_t) index].get(), &pieces.prevTable, &pieces.nextTable })
        if (button != nullptr && ! button->getProperties().contains ("packedButton"))
            button->getProperties().set ("packedButton", true);
    pieces.status.setPart (panels ? OscStatusView::Part::chipOnly : OscStatusView::Part::either);
}

void OscPage::updateModeVisibility ()
{
        if (! processorRef.isOscillatorShown (selected))
            for (int i = 0; i < OscillatorIds::count; ++i)
                if (processorRef.isOscillatorShown (i))
                {
                    selected = i;
                    break;
                }

        for (int i = 0; i < OscillatorIds::count; ++i)
            for (auto* component : componentsOf (i))
                component->setVisible (false);

        for (const auto index : shownList())
        {
            const auto kind = kindOf (index);
            applyCardStyle (index);
            auto& osc = *controls[(size_t) index];
            auto& pieces = *aux[(size_t) index];
            const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
            const auto exciteNow = juce::roundToInt (readFloat (prefix + "_excite"));
            osc.stringSustain.setLabelText (exciteNow == 10 ? "FEEDBACK" : "SUSTAIN");
            // (The modal guitar's HAMMER is its pluck; the bowed string's its vibrato, SLAP its pizzicato and BUZZ its wolf.)
            physical[(size_t) index]->hammer.setLabelText (exciteNow == 12 ? "PLUCK" : exciteNow == 13 ? "VIBRATO" : "HAMMER");
            physical[(size_t) index]->slap.setLabelText (exciteNow == 13 ? "PIZZ" : "SLAP");
            physical[(size_t) index]->bridgeBuzz.setLabelText (exciteNow == 13 ? "WOLF" : "BUZZ");
            // (SIZE's and SCALE's rings carry the real instruments, which a drag snaps to unless Alt is held
            // (ModalMarks.h); the STRING picture and the drag's info line name them.)
            for (auto* knob : { &physical[(size_t) index]->modalSize, &physical[(size_t) index]->modalScale })
            {
                const auto scale = knob == &physical[(size_t) index]->modalScale;
                auto& properties = knob->getSlider().getProperties();
                if (const auto marks = ModalMarks::ringMarks (exciteNow, scale); marks.isNotEmpty())
                {
                    properties.set ("ringMarks", marks);
                    properties.set ("ringMarkNames", ModalMarks::ringMarkNames (exciteNow, scale));
                }
                else
                {
                    properties.remove ("ringMarks");
                    properties.remove ("ringMarkNames");
                }
                knob->getSlider().repaint();
            }

            for (const auto& slot : slotsFor (index))
                slot.item->setVisible (true);

            osc.on.setVisible (true);
            // (The header's type bar replaces the type menu; it stays as the model of the choice.)
            osc.mode.setVisible (false);
            pieces.typeBar.setVisible (true);
            pieces.typeBar.refresh();
            const auto wavetableCard = usesPanels (kind) && kind == Kind::wavetable;
            // (The ‹ › step what the engine plays: the table, FM's wave, a Physical card's exciter. UI review 31, item 16.)
            const auto steps = wavetableCard || kind == Kind::fm || kind == Kind::physical;
            pieces.prevTable.setVisible (steps);
            pieces.nextTable.setVisible (steps);
            const auto what = kind == Kind::physical ? juce::String ("exciter") : kind == Kind::fm ? juce::String ("wave") : juce::String ("wavetable in the list");
            pieces.prevTable.setTooltip ("The previous " + what);
            pieces.nextTable.setTooltip ("The next " + what);
            osc.excite.setVisible (kind == Kind::physical);
            osc.excite.setPackedMenu (kind == Kind::physical);
            osc.excite.setLabelText ("EXCITER");
            pieces.frameTag.setVisible (wavetableCard);
            pieces.moreButton.setVisible (true);
            const auto octaves = (wavetableCard || kind == Kind::fm) && OscRole::tuning (processorRef, index) == OscTuning::Semitones;
            pieces.octDown.setVisible (octaves);
            pieces.octUp.setVisible (octaves);
            pieces.routeBar.setVisible (wavetableCard || kind == Kind::live || kind == Kind::fm || kind == Kind::sample || kind == Kind::grain || kind == Kind::physical);
            pieces.outBar.setVisible (wavetableCard || kind == Kind::live || kind == Kind::fm || kind == Kind::sample || kind == Kind::grain
                                      || (kind == Kind::physical && usesPanels (kind)));
            pieces.outBar.setPart (kind == Kind::physical ? OscStatusView::Part::meterCell : OscStatusView::Part::barOnly);
            pieces.exciterPills.setVisible (kind == Kind::physical);
            if (kind == Kind::physical)
            {
                pieces.exciterPills.refresh();
                syncExciterSwitch (index);
            }
            pieces.exciterSwitch.setVisible (kind == Kind::physical && pieces.exciterSwitch.size() > 1);
            if (wavetableCard || kind == Kind::live || kind == Kind::fm || kind == Kind::sample || kind == Kind::grain)
                pieces.routeBar.refresh();
            // An FM / DX7 oscillator plays a plain cycle: no table tools
            // (UI review 8, I8-15, S8-9, V8-16); on the Operator EG no
            // resampling either.
            const auto opEnv = kind == Kind::fm && OscRole::usesOperatorEg (processorRef, index);
            // An FM operator reads as one (UI review 9, I9-6): its type says
            // FM / DX7 and its table is its WAVE. Ratio, Fixed Hz and OP ENV
            // are its own: a Wavetable's menus don't offer them.
            osc.table.setLabelText (kind == Kind::fm ? "WAVE" : "TABLE");
            OscRole::showOperatorChoices (&osc.tune.getComboBox(), &osc.ampEnv.getComboBox(), kind == Kind::fm,
                                          getMode (index) != OscMode::wavetable, readChoice (prefix + "_amp_env"));

            editButtons[(size_t) index]->setVisible (kind == Kind::wavetable);
            // LOAD loads what the mode plays: a wavetable (LOAD...), or a
            // sample or SF2 / SFZ multisample (LOAD, UI review 4, V30; review
            // 7, I7-24).
            loadButton (index).setVisible (kind == Kind::wavetable);
            pieces.sampleLoadButton.setVisible (kind == Kind::sample || kind == Kind::grain);
            pieces.sampleNameButton.setVisible (kind == Kind::sample || kind == Kind::grain);
            pieces.sampleSliceButton.setVisible (kind == Kind::sample);
            pieces.sampleExportButton.setVisible (kind == Kind::sample);
            pieces.sampleZonesButton.setVisible (kind == Kind::sample);
            pieces.sampleDetectButton.setVisible (kind == Kind::sample);
            bounceButtons[(size_t) index]->setVisible (kind != Kind::live && ! opEnv);
            pieces.opEnvButton.setVisible (false); // (the envelope picture opens the editor on a click)
            pieces.removeButton.setVisible (numShown() > 1);

            // The well: the table (slim line), the string, the operator's
            // envelope, the sample, the live meter.
            const auto electric = kind == Kind::physical && isElectric (index);
            auto& wave = waveDisplay (index);
            wave.setVisible (kind != Kind::physical || electric);
            if (wave.isCompact() != (kind != Kind::sample))
                wave.setCompact (kind != Kind::sample);
            wave.setSlim (kind == Kind::wavetable);
            pieces.stringView.setVisible (kind == Kind::physical && ! electric);
            pieces.opEnvGraph.setVisible (opEnv);
            pieces.opEnvGraph.setSource (prefix, oscColour (index));
            pieces.partials.setVisible (kind == Kind::physical && ! electric);
            pieces.status.setVisible (true);
            pieces.xfadeBar.setVisible (kind == Kind::sample);
            pieces.xfadeBar.setAlpha (readFloat (prefix + "_sample_loop") > 0.5f ? 1.0f : 0.45f);
            pieces.spreadView.setVisible (kind != Kind::live && kind != Kind::physical && (kind != Kind::fm || ! opEnv));

        }

        // The strip.
        applyStripStyle();
        for (auto* item : std::initializer_list<juce::Component*> { voiceSpread.get(), unisonRandom.get(), drift.get(), tuneLoose.get(), &looseBoth, noiseStrip.get(), noiseColourStrip.get(),
                                                                    &noiseType, subOscOn.get(), &subShape, subOscLevel.get(), &subOctave, &symOn, &symAmount,
                                                                    &symCount, &symDecay, &symManual, &sbOn, &sbModel, &sbSize, &sbTone, &sbMix,
                                                                    &stretch, &pedalRes, &mechKey, &mechDamper, &mechPedal })
            item->setVisible (! embedded);

        // The chevron opens the six notes while Manual tuning is on.
        tuneButton.setVisible (! embedded);
        tuneButton.setEnabled (readBool ("sym_manual"));
        tuneButton.setAlpha (readBool ("sym_manual") ? 1.0f : IlanaTheme::dimmedAlpha);
        if (! readBool ("sym_manual") || embedded)
            showTuning (false);

        updateTabItems();
        shownKey = layoutKey();
        getProperties().set ("caption", OscRole::describeLong (processorRef, selected)); // for the UI test
        resized();
        updateCardPictures();
        repaint();
        if (onModeChanged != nullptr)
            onModeChanged();
    }

bool OscPage::isElectric (int index) const
{
    const auto excite = juce::roundToInt (readFloat (juce::String (OscillatorIds::prefixes[(size_t) index]) + "_excite"));
    return getMode (index) == 1 && (excite == 7 || excite == 8);
}

void OscPage::setGroupEnabled (std::initializer_list<juce::Component*> controls, bool enabled)
{
    for (auto* control : controls)
    {
        control->setEnabled (enabled);
        control->setAlpha (enabled ? 1.0f : IlanaTheme::dimmedAlpha);
    }
}

void OscPage::updateEnabled ()
{
    // The sub's controls follow its switch; noise has its own level.
    const auto subIsOn = readBool ("subosc_on");
    for (auto* control : { static_cast<juce::Component*> (&subShape), static_cast<juce::Component*> (&subOctave),
                           static_cast<juce::Component*> (subOscLevel.get()) })
        if (control != nullptr && control->getAlpha() != (subIsOn ? 1.0f : IlanaTheme::dimmedAlpha))
            control->setAlpha (subIsOn ? 1.0f : IlanaTheme::dimmedAlpha);
    // COLOUR stays a live knob at any noise level (V15-14).
    if (noiseColourStrip->getAlpha() != 1.0f)
        noiseColourStrip->setAlpha (1.0f);

    const auto boardOn = readBool ("sb_on");
    sbModel.setAlpha (boardOn ? 1.0f : IlanaTheme::dimmedAlpha);
    for (auto* control : { &sbMix, &sbTone, &sbSize })
        control->setAlpha (boardOn ? 1.0f : IlanaTheme::dimmedAlpha);

    // The strings' controls dim while the strings are off; manual notes
    // past STRINGS are not sounding.
    const auto stringsOn = readBool ("sym_on");
    for (auto* control : { &symAmount, &symDecay, &symCount })
        control->setAlpha (stringsOn ? 1.0f : IlanaTheme::dimmedAlpha);
    symManual.setAlpha (stringsOn ? 1.0f : IlanaTheme::dimmedAlpha);
    const auto stringCount = juce::roundToInt (readFloat ("sym_count"));
    for (int i = 0; i < (int) symNotes.size(); ++i)
        symNotes[(size_t) i]->setAlpha (stringsOn && i < stringCount ? 1.0f : IlanaTheme::dimmedAlpha);

    for (int index = 0; index < OscillatorIds::count; ++index)
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
        const auto enabled = readBool (prefix + "_on");
        auto& physicalControls = *physical[(size_t) index];
        setGroupEnabled ({ &physicalControls.stiffness, &physicalControls.pickup, &physicalControls.click,
                           &physicalControls.excitePos, &physicalControls.hardness,
                           &physicalControls.pickPos, &physicalControls.slap,
                           &physicalControls.bowPressure, &physicalControls.bowSpeed,
                           &physicalControls.bridgeBuzz, &physicalControls.fretRattle,
                           &physicalControls.hammer, &physicalControls.couple,
                           &physicalControls.damper, &physicalControls.registerMap,
                           &physicalControls.epDistance, &physicalControls.epPosition,
                           &physicalControls.fbGain, &physicalControls.fbDistance,
                           &physicalControls.modalSize, &physicalControls.modalScale }, enabled);

        auto& osc = *controls[(size_t) index];
        setGroupEnabled ({ &osc.mode, &osc.table, &osc.frameBlend, &osc.excite, &osc.level,
                           &osc.pan, &osc.semi, &osc.fine, &osc.unison, &osc.detune,
                           &osc.spread, &osc.stringDecay, &osc.stringDamp, &osc.stringSustain,
                           &osc.sampleTuned, &osc.sampleLoop, &osc.sampleReverse, &osc.sampleLoopOwn, &osc.sampleSnap, &osc.sampleLoopXfade, &osc.sampleRoot,
                           &osc.sampleStart, &osc.sampleEnd, &osc.sampleFadeIn, &osc.sampleFadeOut,
                           &osc.sampleSync, &osc.sampleBpm, &osc.sampleStretch, &osc.samplePlayback, &osc.samplePingPong, &osc.sampleStartRandom, &osc.sampleStartSafe, &osc.sampleQuality,
                           &osc.chord, &osc.warp, &osc.warpAmt, &osc.spectral, &osc.spectralAmt,
                           &osc.grainPosition, &osc.grainScan, &osc.grainFreeze, &osc.grainSize, &osc.grainDensity,
                           &osc.grainSpray, &osc.grainPitch, &osc.grainSpread, &osc.grainLive,
                           &osc.uniMode, &osc.scale, &osc.scaleRoot, &osc.uniBlend, &osc.uniFrame, &osc.uniWarp, &osc.ampEnv,
                           &osc.warp2, &osc.warp2Amt,
                           &osc.tune, &osc.ratio, &osc.fixedHz, &osc.egOut, &osc.trim, &osc.feedback,
                           &osc.feedbackType }, enabled);

        // An amount whose stage or envelope is Off does nothing: dim it
        // (it keeps its place and shows a dash).
        if (enabled)
        {
            osc.warp2Amt.setAlpha (readChoice (prefix + "_warp2") > 0 ? 1.0f : IlanaTheme::dimmedAlpha);

            // A string or exciter knob the exciter in use ignores dims too.
            if (readChoice (prefix + "_mode") == 1)
            {
                const auto excite = readChoice (prefix + "_excite");
                const auto unison = juce::roundToInt (readFloat (prefix + "_unison"));
                for (const auto& [suffix, component] : physicalLookup[(size_t) index])
                    if (suffix != "_excite")
                        component->setAlpha (physicalKnobApplies (excite, suffix, unison) ? 1.0f : IlanaTheme::dimmedAlpha);
            }
        }

        for (auto* knob : { &osc.warpAmt, &osc.warp2Amt, &osc.spectralAmt, &osc.uniBlend, &osc.uniFrame, &osc.uniWarp, &osc.spread })
            knob->refreshValueText();

        // At one voice the unison rings carry no meaning: draw their value arcs in the idle grey (still draggable), so
        // raising VOICES is what lights the row (audit 13).
        {
            const auto oneVoice = juce::roundToInt (readFloat (prefix + "_unison")) <= 1;
            for (auto* knob : { &osc.detune, &osc.uniBlend, &osc.uniFrame, &osc.uniWarp, &osc.spread })
            {
                auto& properties = knob->getSlider().getProperties();
                if (oneVoice != (bool) properties.getWithDefault ("idleArc", false))
                {
                    properties.set ("idleArc", oneVoice);
                    knob->getSlider().repaint();
                }
            }
        }

        // A switched-off oscillator dims in place, the same size.
        const auto alpha = enabled ? 1.0f : 0.55f;
        auto& pieces = *aux[(size_t) index];
        waveDisplay (index).setAlpha (alpha);
        waveDisplay (index).setEnabled (enabled);
        loadButton (index).setEnabled (! chooserOpen && enabled);
        loadButton (index).setAlpha (alpha);
        editButtons[(size_t) index]->setEnabled (enabled);
        editButtons[(size_t) index]->setAlpha (alpha);
        bounceButtons[(size_t) index]->setEnabled (enabled && bouncingOsc < 0);
        bounceButtons[(size_t) index]->setAlpha (alpha);
        pieces.stringView.setAlpha (alpha);
        pieces.opEnvGraph.setAlpha (alpha);
        pieces.spreadView.setAlpha (alpha);
        pieces.partials.setAlpha (alpha);
        pieces.status.setAlpha (alpha);
        pieces.opEnvButton.setAlpha (alpha);
        pieces.sampleLoadButton.setAlpha (alpha);
        pieces.sampleNameButton.setAlpha (alpha);
        pieces.sampleSliceButton.setAlpha (alpha);
        pieces.sampleExportButton.setAlpha (alpha);
        pieces.sampleZonesButton.setAlpha (alpha);
        pieces.sampleDetectButton.setAlpha (alpha);
        dimSampleButtons (index);
        // The FILTER choice, the OUT bar and the remove cross dim too, so an
        // off card reads as off at a glance (Impeccable audit, P1).
        pieces.routeBar.setAlpha (alpha);
        pieces.outBar.setAlpha (alpha);
        pieces.removeButton.setAlpha (alpha);
        pieces.moreButton.setAlpha (alpha);
        pieces.octDown.setAlpha (alpha);
        pieces.octUp.setAlpha (alpha);
        pieces.frameTag.setAlpha (alpha);
    }

    effectRules.apply();
}

// With no sample loaded, EXPORT, SLICE, ZONES and DETECT have nothing to act on:
// dim and disable them so LOAD... and RESAMPLE are the lit ones (audit 6).
void OscPage::dimSampleButtons (int index)
{
    auto& pieces = *aux[(size_t) index];
    const auto* sample = processorRef.getSampleForOsc (index);
    const auto loaded = sample != nullptr && sample->getNumSamples() >= 2;
    const auto baseAlpha = pieces.sampleLoadButton.getAlpha(); // 1 or the off-card dim
    for (auto* button : { &pieces.sampleExportButton, &pieces.sampleSliceButton, &pieces.sampleZonesButton, &pieces.sampleDetectButton })
    {
        button->setEnabled (loaded);
        button->setAlpha (loaded ? baseAlpha : juce::jmin (baseAlpha, IlanaTheme::dimmedAlpha * 0.6f));
    }
}

juce::String OscPage::voiceModeName () const
{
    static const char* const names[] { "POLY", "MONO", "LEGATO" };
    return names[juce::jlimit (0, 2, readChoice ("voice_mode"))];
}

int OscPage::readChoice (const juce::String& id) const
{
    const auto* value = processorRef.apvts.getRawParameterValue (id);
    return value != nullptr ? juce::roundToInt (value->load()) : 0;
}

void OscPage::showBounceMenu (int index)
{
    if (bouncingOsc >= 0)
        return;
    juce::PopupMenu menu;
    menu.addSectionHeader ("Resample the patch into OSC " + juce::String (index + 1));
    menu.addItem (1, "As a sample (tuned, one note)");
    menu.addItem (2, "As a wavetable (cut into single cycles)");
    menu.addItem (5, "As a multisample (" + juce::String (bounceRequest.numCaptures()) + " renders: notes x velocity layers)");
    menu.addSeparator();
    menu.addItem (3, "Include the effects", true, bounceRequest.withFx);
    menu.addItem (4, "Mute the other oscillators", true, bounceRequest.muteOthers);
    juce::PopupMenu notes, lengths;
    for (int note : { 36, 48, 60, 72 })
        notes.addItem (100 + note, juce::MidiMessage::getMidiNoteName (note, true, true, 4), true, bounceRequest.note == note);
    for (double hold : { 0.5, 1.0, 2.0, 4.0, 8.0 })
        lengths.addItem (300 + (int) (hold * 2.0), juce::String (hold, hold < 1.0 ? 1 : 0) + " s held",
                         true, std::abs (bounceRequest.holdSeconds - hold) < 1.0e-3);
    menu.addSubMenu ("Note (one sample)", notes);
    menu.addSubMenu ("Length", lengths);
    juce::PopupMenu tails, ranges, spacings, layers;
    for (double tail : { 0.0, 0.5, 1.0, 2.0, 4.0 })
        tails.addItem (700 + (int) (tail * 2.0), tail == 0.0 ? juce::String ("No tail") : juce::String (tail, tail < 1.0 ? 1 : 0) + " s tail",
                       true, std::abs (bounceRequest.tailSeconds - tail) < 1.0e-3);
    menu.addSubMenu ("Tail after release", tails);
    menu.addSectionHeader ("Multisample");
    const std::pair<int, int> rangeChoices[] { { 36, 84 }, { 24, 96 }, { 48, 72 }, { 36, 72 }, { 48, 96 }, { 24, 60 } };
    for (int r = 0; r < 6; ++r)
        ranges.addItem (800 + r, juce::MidiMessage::getMidiNoteName (rangeChoices[r].first, true, true, 4) + " to "
                                     + juce::MidiMessage::getMidiNoteName (rangeChoices[r].second, true, true, 4),
                        true, bounceRequest.noteLow == rangeChoices[r].first && bounceRequest.noteHigh == rangeChoices[r].second);
    for (int step : { 1, 2, 3, 4, 6, 12 })
        spacings.addItem (900 + step, step == 12 ? juce::String ("Every octave") : "Every " + juce::String (step) + (step == 1 ? " semitone" : " semitones"),
                          true, bounceRequest.spacing == step);
    for (int count = 1; count <= 4; ++count)
        layers.addItem (1000 + count, count == 1 ? juce::String ("1 velocity layer") : juce::String (count) + " velocity layers",
                        true, bounceRequest.velocityLayers == count);
    menu.addSubMenu ("Note range", ranges);
    menu.addSubMenu ("Note spacing", spacings);
    menu.addSubMenu ("Velocity layers", layers);

    juce::Component::SafePointer<OscPage> safe (this);
    menu.showMenuAsync (IlanaTheme::menuOptions (bounceButtons[(size_t) index].get()),
                        [safe, index] (int result)
                        {
                            if (safe == nullptr || result == 0)
                                return;
                            auto& request = safe->bounceRequest;
                            if (result == 1 || result == 2 || result == 5)
                            {
                                request.targetOsc = index;
                                request.toTable = result == 2;
                                request.multi = result == 5;
                                if (safe->processorRef.startBounce (request))
                                {
                                    safe->bouncingOsc = index;
                                    safe->updateBounce();
                                }
                                return;
                            }
                            if (result == 3) request.withFx = ! request.withFx;
                            if (result == 4) request.muteOthers = ! request.muteOthers;
                            if (result >= 100 && result < 300) request.note = result - 100;
                            if (result >= 300 && result < 700) request.holdSeconds = (result - 300) / 2.0;
                            if (result >= 700 && result < 800) request.tailSeconds = (result - 700) / 2.0;
                            if (result >= 800 && result < 900)
                            {
                                const std::pair<int, int> choices[] { { 36, 84 }, { 24, 96 }, { 48, 72 }, { 36, 72 }, { 48, 96 }, { 24, 60 } };
                                request.noteLow = choices[result - 800].first;
                                request.noteHigh = choices[result - 800].second;
                            }
                            if (result >= 900 && result < 1000) request.spacing = result - 900;
                            if (result >= 1000 && result < 1100) request.velocityLayers = result - 1000;
                            safe->showBounceMenu (index); // keep choosing
                        });
}

void OscPage::showExportMenu (int index)
{
    const auto* sample = processorRef.getSampleForOsc (index);
    juce::PopupMenu menu;
    if (sample == nullptr || sample->getNumSamples() < 2)
    {
        menu.addItem (1, "Load a sample first", false);
        menu.showMenuAsync (IlanaTheme::menuOptions (&aux[(size_t) index]->sampleExportButton));
        return;
    }
    menu.addItem (1, "Export Played Range as WAV...");
    menu.addItem (2, sample->zones.empty() ? juce::String ("Export Whole Sample as WAV...")
                                           : juce::String ("Export Whole Region as WAV (the one under middle C)..."));
    const auto name = sample->name.isNotEmpty() ? sample->name : juce::String ("Sample");
    juce::Component::SafePointer<OscPage> safe (this);
    menu.showMenuAsync (IlanaTheme::menuOptions (&aux[(size_t) index]->sampleExportButton),
                        [safe, index, name] (int result)
                        {
                            if (safe == nullptr || result == 0)
                                return;
                            const auto range = result == 1;
                            const auto suggested = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                                                       .getChildFile (juce::File::createLegalFileName (name + (range ? " (range)" : "")) + ".wav");
                            safe->exportChooser = std::make_unique<juce::FileChooser> ("Export sample as WAV", suggested, "*.wav");
                            safe->exportChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                                                              [safe, index, range] (const juce::FileChooser& chooser)
                                                              {
                                                                  auto target = chooser.getResult();
                                                                  if (safe == nullptr || target == juce::File())
                                                                      return;
                                                                  target = target.withFileExtension ("wav");
                                                                  juce::String error;
                                                                  if (! safe->processorRef.exportSampleWav (index, target, range, error))
                                                                      ConfirmOverlay::tell (nullptr, "Export sample", error);
                                                              });
                        });
}

void OscPage::updateBounce ()
{
    const auto state = processorRef.getBounceState();
    auto& button = *bounceButtons[(size_t) juce::jlimit (0, OscillatorIds::count - 1, bouncingOsc)];
    if (state == IlanaSynthAudioProcessor::BounceState::Rendering)
    {
        button.setButtonText ("RESAMPLING " + juce::String (juce::roundToInt (processorRef.getBounceProgress() * 100.0f)) + "%");
        if (bounceButtonWide != bouncingOsc)
        {
            bounceButtonWide = bouncingOsc;
            resized();
        }
        for (auto& other : bounceButtons)
            other->setEnabled (false);
        return;
    }
    button.setButtonText ("RESAMPLE");
    for (auto& other : bounceButtons)
        other->setEnabled (true);
    if (state == IlanaSynthAudioProcessor::BounceState::Done)
        selected = bouncingOsc; // the bounced oscillator stays shown
    bouncingOsc = -1;
    bounceButtonWide = -1;
    const auto message = processorRef.getBounceMessage();
    if (state == IlanaSynthAudioProcessor::BounceState::Failed)
        ConfirmOverlay::tell (this, "Resample", message);
    else
        button.setTooltip (message);
    updateModeVisibility();
    updateEnabled();
}

void OscPage::chooseExciter (int index, int choice)
{
    processorRef.performEdit ("OSC " + juce::String (index + 1) + " exciter", [this, index, choice] { processorRef.chooseExciter (index, choice); });
    updateModeVisibility();
    updateEnabled();
}

void OscPage::syncExciterSwitch (int index)
{
    auto& pieces = *aux[(size_t) index];
    const auto& type = Exciters::types()[(size_t) Exciters::typeOf (readChoice (juce::String (OscillatorIds::prefixes[(size_t) index]) + "_excite"))];
    juce::StringArray positions;
    for (const auto* label : type.positions)
        positions.add (label);
    pieces.exciterSwitch.setPositions (positions);
    pieces.exciterSwitch.refresh();
}

void OscPage::stepHeader (int index, int step)
{
    if (kindOf (index) != Kind::physical)
    {
        stepTable (index, step);
        return;
    }
    // (In the types' order, 2026-11-11: through each type's engines in turn.)
    const auto now = readChoice (juce::String (OscillatorIds::prefixes[(size_t) index]) + "_excite");
    const auto& order = Exciters::order();
    const auto at = (int) (std::find (order.begin(), order.end(), now) - order.begin());
    const auto next = juce::jlimit (0, (int) order.size() - 1, at + step);
    if (at < (int) order.size() && order[(size_t) next] != now)
        chooseExciter (index, order[(size_t) next]);
}

bool OscPage::canStepOctave (int index, int direction) const
{
    if (const auto* parameter = processorRef.apvts.getParameter (juce::String (OscillatorIds::prefixes[(size_t) index]) + "_semi"))
    {
        const auto range = parameter->getNormalisableRange();
        const auto target = range.convertFrom0to1 (parameter->getValue()) + 12.0f * (float) direction;
        return target >= range.start - 0.001f && target <= range.end + 0.001f;
    }
    return false;
}

void OscPage::stepOctave (int index, int direction)
{
    if (! canStepOctave (index, direction))
        return;
    if (auto* parameter = processorRef.apvts.getParameter (juce::String (OscillatorIds::prefixes[(size_t) index]) + "_semi"))
    {
        const auto target = parameter->getNormalisableRange().convertFrom0to1 (parameter->getValue()) + 12.0f * (float) direction;
        processorRef.performEdit ("OSC " + juce::String (index + 1) + (direction > 0 ? " octave up" : " octave down"), [parameter, target]
        {
            parameter->beginChangeGesture();
            HandEdit::set (*parameter, parameter->convertTo0to1 (target));
            parameter->endChangeGesture();
        });
    }
    updateCardPictures();
}

void OscPage::stepTable (int index, int step)
{
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (juce::String (OscillatorIds::prefixes[(size_t) index]) + "_table")))
    {
        // Stepping skips the empty User slots (there are hundreds); the built-in tables follow them.
        const auto factoryCount = TableFactory::getNumFactoryTables();
        const auto builtInBase = factoryCount + IlanaSynthAudioProcessor::numUserSlots;
        const auto usable = [&] (int i) { return i < factoryCount || i >= builtInBase || processorRef.isUserSlotEdited (i - factoryCount); };
        auto next = choice->getIndex();
        do
            next += step;
        while (next >= 0 && next < choice->choices.size() && ! usable (next));
        next = juce::jlimit (0, choice->choices.size() - 1, next);
        if (! usable (next))
            next = choice->getIndex();
        if (next >= builtInBase)
            BuiltInTables::build (next - builtInBase); // ready before the first note
        if (next != choice->getIndex())
            processorRef.performEdit ("OSC " + juce::String (index + 1) + " table", [choice, next]
            {
                choice->beginChangeGesture();
                HandEdit::set (*choice, choice->convertTo0to1 ((float) next));
                choice->endChangeGesture();
            });
    }
}

void OscPage::openTableEditor (int index)
{
    const auto id = juce::String (OscillatorIds::prefixes[(size_t) index]) + "_table";
    const auto factoryCount = TableFactory::getNumFactoryTables();
    const auto choice = readTableChoiceIndex (id);
    const auto builtInBase = factoryCount + IlanaSynthAudioProcessor::numUserSlots;
    auto slot = choice < builtInBase ? choice - factoryCount : -1;

    if (slot < 0)
    {
        slot = processorRef.findFreeUserSlot();
        if (slot < 0)
        {
            ConfirmOverlay::tell (nullptr, "Wavetable editor", "All " + juce::String (IlanaSynthAudioProcessor::numUserSlots) + " patch tables are in use. Pick a User table to edit it.");
            return;
        }
        auto doc = WavetableDoc::fromFactory (0);
        if (choice < factoryCount)
            doc = WavetableDoc::fromFactory (choice);
        else
            BuiltInTables::load (choice - builtInBase, doc);
        doc.name << " edit";
        // The copy and the switch to it are one undo step.
        processorRef.beginEdit ("Edit a copy of the table");
        processorRef.setUserTable (slot, doc);
        if (auto* parameter = processorRef.apvts.getParameter (id))
        {
            parameter->beginChangeGesture();
            HandEdit::set (*parameter, parameter->convertTo0to1 ((float) (factoryCount + slot)));
            parameter->endChangeGesture();
        }
        processorRef.endEdit();
    }

    if (auto* editor = findParentComponentOfClass<IlanaSynthAudioProcessorEditor>())
        editor->openWavetableEditor (slot, oscColour (index));
}

int OscPage::readTableChoiceIndex (const juce::String& tableId) const
{
    if (auto* param = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (tableId)))
        return param->getIndex();

    return 0;
}

OscPageViewport::OscPageViewport (IlanaSynthAudioProcessor& processor)
{
    setScrollBarsShown (true, false);
    auto* page = new OscPage (processor);
    page->onModeChanged = [this] { resized(); };
    setViewedComponent (page, true);
}

void OscPageViewport::setOverlayScroll (bool overlay)
{
    overlayScroll = overlay;
    setScrollBarsShown (! overlay, false);
}

void OscPageViewport::resized ()
{
    juce::Viewport::resized();
    if (auto* page = getPage())
    {
        const auto width = (float) getWidth(), height = (float) getHeight();
        const auto widest = juce::jlimit (1.0f, maxScale, width / minimumVirtualWidth);

        auto chosen = 1.0f;
        for (auto scale = widest; scale > 1.005f; scale -= 0.02f)
        {
            page->setSize (juce::jmax (1, juce::roundToInt (width / scale)), juce::jmax (1, juce::roundToInt (height / scale)));
            if (page->getMinimumHeight() <= juce::roundToInt (height / scale))
            {
                chosen = scale;
                break;
            }
        }

        chosenScale = chosen;
        stopTimer();
        setOvershoot (0.0f);

        if (chosen > 1.0f)
        {
            page->setSize (juce::roundToInt (width / chosen), juce::roundToInt (height / chosen));
            return;
        }

        const auto needed = page->getMinimumHeight();
        const auto scrolls = needed > getHeight();
        page->setSize (juce::jmax (1, getWidth() - (scrolls && ! overlayScroll ? getScrollBarThickness() : 0)),
                       juce::jmax (getHeight(), needed));
    }
}

void OscPageViewport::mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    auto* page = getPage();
    const auto maxY = (float) maxScroll();
    if (page == nullptr || maxY <= 0.0f || wheel.deltaY == 0.0f)
    {
        juce::Viewport::mouseWheelMove (event, wheel);
        return;
    }

    if (! isTimerRunning())
        current = target = (float) getViewPositionY();

    target -= wheel.deltaY * wheelPixels;
    // (Past an end the target goes on at a third of the pace, and never more than overshootMax over.)
    if (target < 0.0f)
        target = juce::jmax (-overshootMax, target * 0.35f);
    else if (target > maxY)
        target = juce::jmin (maxY + overshootMax, maxY + (target - maxY) * 0.35f);
    lastWheel = juce::Time::getMillisecondCounter();
    startTimerHz (60);
}

void OscPageViewport::jumpTo (int y)
{
    stopTimer();
    setOvershoot (0.0f);
    current = target = (float) juce::jlimit (0, maxScroll(), y);
    setViewPosition (0, (int) current);
}

void OscPageViewport::visibleAreaChanged (const juce::Rectangle<int>& area)
{
    juce::Viewport::visibleAreaChanged (area);
    // (Moved by something else, its own scroll bar or a card brought into view: the glide starts from there.)
    if (! gliding && ! isTimerRunning())
        current = target = (float) area.getY();
    if (onViewMoved)
        onViewMoved();
}

int OscPageViewport::maxScroll () const
{
    const auto* page = getPage();
    return page == nullptr ? 0 : juce::jmax (0, juce::roundToInt ((float) page->getHeight() * chosenScale) - getHeight());
}

float OscPageViewport::nearestStop (float y, float maxY) const
{
    const auto* page = getPage();
    if (page == nullptr || maxY <= 0.0f)
        return y;
    auto best = y;
    auto bestDistance = snapRange;
    const auto consider = [&] (float stop)
    {
        stop = juce::jlimit (0.0f, maxY, stop);
        if (std::abs (stop - y) < bestDistance)
        {
            best = stop;
            bestDistance = std::abs (stop - y);
        }
    };
    consider (0.0f);
    consider (maxY);
    for (const auto stop : page->scrollStops())
        consider (stop * chosenScale);
    return best;
}

void OscPageViewport::setOvershoot (float pixels)
{
    overshoot = pixels;
    if (auto* page = getPage())
        page->setTransform (juce::AffineTransform::scale (chosenScale).translated (0.0f, -overshoot));
}

void OscPageViewport::timerCallback ()
{
    const auto maxY = (float) maxScroll();
    // (Once the wheel rests, a target past an end springs back to it.)
    if (juce::Time::getMillisecondCounter() - lastWheel > 90)
        target = nearestStop (juce::jlimit (0.0f, maxY, target), maxY);

    current = IlanaAnim::approach (current, target, 0.22f, frameTicks()); // (0.22 a 60 Hz tick, at any frame rate)
    if (std::abs (target - current) < 0.5f)
    {
        current = target;
        stopTimer();
    }

    const auto inside = juce::jlimit (0.0f, maxY, current);
    const juce::ScopedValueSetter<bool> moving (gliding, true);
    setOvershoot (current - inside);
    setViewPosition (0, juce::roundToInt (inside));
}
