// A packed KnobControl's value and name, and one drawn as a bar in a row (setBar, 2026-12-23): what its parent draws under the slider's line. Included at
// the foot of ParamControls.h; the line, thumb and value are the look-and-feel's (drawBarKnob).
#pragma once

#include "ParamControls.h"

inline void KnobControl::paintBarExtras (juce::Graphics& g)
{
    const auto line = juce::Rectangle<float> ((float) barInset, (float) getHeight() * 0.5f - 2.0f, barLength, 4.0f);
    const auto base = (float) juce::jlimit (0.0, 1.0, slider.valueToProportionOfLength (slider.getValue()));

    // Each route into it: a thin line above the bar, from the value as far as the route reaches.
    auto y = line.getY() - 4.0f;
    for (const auto& dot : modRouting.routings)
    {
        if (y < 0.0f)
            break;
        const juce::NormalisableRange<float> range ((float) slider.getMinimum(), (float) slider.getMaximum());
        const auto at = [&] (float amount)
        {
            if (ringConfig.unit == ModRingConfig::Unit::travel || ! ringOnOwnValue)
                return juce::jlimit (0.0f, 1.0f, base + amount * (ringConfig.unit == ModRingConfig::Unit::travel ? ringConfig.scale : 1.0f));
            return (float) juce::jlimit (0.0, 1.0, slider.valueToProportionOfLength (ringConfig.modulated (range, (float) slider.getValue(), amount)));
        };
        const auto a = dot.bipolar ? at (-std::abs (dot.depth)) : juce::jmin (base, at (dot.depth));
        const auto b = dot.bipolar ? at (std::abs (dot.depth)) : juce::jmax (base, at (dot.depth));
        g.setColour (modSourceColour (dot.source).withAlpha (dot.bypass ? 0.3f : 0.95f));
        g.fillRoundedRectangle (line.getX() + barLength * a, y, juce::jmax (3.0f, barLength * (b - a)), 2.0f, 1.0f);
        y -= 3.0f;
    }

    // A source dragged over the page: the bar says it takes it, brighter with the mouse on it.
    if (dragSource != 0 && isModulatable())
    {
        g.setColour (modSourceColour (dragSource).withAlpha (dragHover ? 1.0f : 0.5f));
        g.drawRoundedRectangle (line.expanded (5.0f, 6.0f), 8.0f, dragHover ? 2.0f : 1.2f); // off-grid
    }
}

inline void KnobControl::paintPackedText (juce::Graphics& g) const
{
    const auto on = isEnabled() ? 1.0f : 0.5f;
    auto& mutableSlider = const_cast<KnobSlider&> (slider);
    auto value = mutableSlider.getTextFromValue (mutableSlider.getValue());
    const auto inner = knobBounds.toFloat().reduced (packedD * 0.1f);
    // The number in one size for a dial of this size, as big as the ring holds (a unit or a % goes on a
    // second, smaller line under it: "300" over "ms", "80" over "%"; a value with no unit stays on one
    // line, four characters at most so it keeps clear of the ring: "x1.0", "+1.5"). The name under the dial
    // says what it is.
    auto unit = juce::String();
    if (value.endsWithChar ('%'))
    {
        unit = "%";
        value = value.dropLastCharacters (1);
    }
    else if (value.containsChar (' '))
    {
        unit = value.fromLastOccurrenceOf (" ", false, false);
        value = value.upToLastOccurrenceOf (" ", false, false);
        // ("20.0" kHz is "20": a whole number needs no decimal; a long unit word, "stages", is the name's job.)
        if (unit == "kHz" && value.endsWith (".0"))
            value = value.dropLastCharacters (2);
        if (unit.length() > 3)
            unit = {};
    }
    // (A zero needs no sign: "+0.0" is "0.0", UI review 31.)
    if ((value.startsWithChar ('+') || value.startsWithChar ('-')) && value.length() > 1 && value.substring (1).containsOnly ("0."))
        value = value.substring (1);
    if (value.length() > 4 && value.containsChar ('.'))
        value = value.dropLastCharacters (value.length() - 4).trimCharactersAtEnd (".");
    // ("5.00" is "5.0": two decimals in one digit's dial came within 2 px of the ring, UI review 25.)
    if (value.length() == 4 && juce::CharacterFunctions::isDigit (value[0]) && value[1] == '.')
        value = juce::String (value.getDoubleValue(), 1);

    // A small dial (the wave card's AMT knobs, 19 units) has no room for two lines: the number
    // came to sit on the ring (UI review 30). A % there goes without saying, so the number stands alone.
    if (packedValueUnits() < 22.0f * kPackedValueScale && unit == "%")
        unit = {};

    // (While a value is typed over the dial, the box is the value.)
    if (valueEditor != nullptr)
        value = unit = {};

    // A ring held or hovered: its depth in the dial, in the source's colour.
    const auto* hot = hotRouting();
    auto hotColour = juce::Colours::white;
    if (hot != nullptr)
    {
        value = hotDepthText (*hot);
        unit = packedValueUnits() < 22.0f * kPackedValueScale ? "" : "%";
        hotColour = modSourceColour (hot->source);
    }

    // Grabbed, the number grows a little and the name turns white; released, both settle back (~150 ms).
    const auto grab = IlanaTheme::fade (const_cast<KnobControl&> (*this), 77, slider.isGrabbed() ? 1.0f : 0.0f, 24.0f);
    g.setColour ((hot != nullptr ? hotColour : IlanaTheme::Ui::text).withMultipliedAlpha (on));
    const auto drawn = IlanaTheme::font (packedValueUnits() * (1.0f + 0.07f * grab), true, true);
    g.setFont (drawn);
    if (unit.isNotEmpty())
    {
        const auto numberH = drawn.getHeight();
        const auto unitFont = drawn.withHeight (numberH * (calmGap > 0 ? 0.7f : 0.78f));
        const auto total = numberH + unitFont.getHeight() - 1.0f;
        // (A pixel above the middle: the unit's foot keeps 3 px from the ring's end caps.)
        const auto top = calmGap > 0 ? inner.getCentreY() - numberH * 0.66f : inner.getCentreY() - total * 0.5f - 1.0f;
        const auto box = inner.toNearestInt().expanded (1, 0); // off-grid
        IlanaTheme::drawFitted (g, value, juce::Rectangle<float> (box.getX(), top, box.getWidth(), numberH).toNearestInt(), juce::Justification::centred, 1);
        g.setFont (unitFont);
        g.setColour ((hot != nullptr ? hotColour : IlanaTheme::Ui::text2).withMultipliedAlpha (on));
        IlanaTheme::drawFitted (g, unit, juce::Rectangle<float> (box.getX(), top + numberH * (calmGap > 0 ? 0.84f : 1.0f) - (calmGap > 0 ? 0.0f : 1.0f), box.getWidth(), unitFont.getHeight()).toNearestInt(), juce::Justification::centred, 1);
    }
    else
        IlanaTheme::drawFitted (g, value, inner.toNearestInt().expanded (1, 0), juce::Justification::centred, 1); // off-grid

    const auto fine = slider.isFine();
    const auto atEnd = endName();
    const auto name = hot != nullptr && label.getText().isNotEmpty()  ? hotSourceName (*hot)
                      : atEnd.isNotEmpty() && label.getText().isNotEmpty() ? atEnd
                      : fine && label.getText().isNotEmpty()             ? juce::String ("FINE")
                                                                          : label.getText();
    if (name.isNotEmpty() && ! packedNameArea.isEmpty())
    {
        g.setColour (hot != nullptr        ? hotColour
                     : atEnd.isNotEmpty() ? juce::Colours::white
                     : fine               ? IlanaTheme::accent()
                                    : (calmGap > 0 ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3).interpolatedWith (IlanaTheme::Ui::text, grab).withMultipliedAlpha (on));
        // (Under the screen floor at a small zoom the same words are wider: no tracking, so neighbours' names keep apart.)
        const auto nameFont = IlanaTheme::font (packedNameUnits(), calmGap == 0);
        const auto packedNameArea = this->packedNameArea.withTrimmedTop (calmGap);
        g.setFont (nameFont.withKerningFactor (nameFont.getHeight() > 6.2f ? 0.0f : 0.08f));
        const auto lineHeight = (int) std::ceil (nameFont.getHeight()) + 1;
        if (packedNameWrap && name.containsChar (' ')
            && (packedNameAlwaysWraps
                || juce::GlyphArrangement::getStringWidth (juce::Font (nameFont), name) > (float) (packedNameArea.getWidth() - 2 * packedPadX - 8) - 2.0f))
        {
            auto area = packedNameArea;
            IlanaTheme::drawFitted (g, name.upToFirstOccurrenceOf (" ", false, false), area.removeFromTop (lineHeight), juce::Justification::centredTop, 1);
            IlanaTheme::drawFitted (g, name.fromFirstOccurrenceOf (" ", false, false), area.removeFromTop (lineHeight), juce::Justification::centredTop, 1);
        }
        else
            IlanaTheme::drawFitted (g, name, packedNameArea, juce::Justification::centredTop, 1);
    }
}
