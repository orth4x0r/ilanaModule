// The dials a packed card draws (a ring with its value inside), the bar a knob becomes in a row, and the window's grip:
// IlanaLookAndFeel's, included at its foot.
#pragma once

#include "IlanaLookAndFeel.h"

inline void IlanaLookAndFeel::drawCornerResizer (juce::Graphics& g, int w, int h, bool over, bool dragging)
{
    g.setColour (over || dragging ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3.withMultipliedAlpha (0.6f));
    const auto size = (float) juce::jmin (w, h);
    for (const auto reach : { 0.35f, 0.62f })
        g.drawLine ((float) w - size * reach, (float) h - 3.0f, (float) w - 3.0f, (float) h - size * reach, 1.2f);
}

inline void IlanaLookAndFeel::drawPackedDial (juce::Graphics& g, int x, int y, int width, int height, float targetPos,
                     float rotaryStartAngle, float rotaryEndAngle, juce::Slider& slider)
{
    using namespace IlanaTheme;

    const auto hover = animatedHover (&slider, slider.isMouseOver() || slider.isMouseButtonDown(), 12.0f);
    auto gliding = false;
    const auto sliderPos = fadeValue (&slider, 90, targetPos, 20.0f, (! slider.isMouseButtonDown() || justReset (slider)) && IlanaAnim::showing (slider), gliding);
    if (gliding)
        slider.repaint();

    const auto area = juce::Rectangle<int> (x, y, width, height).toFloat();
    const auto centre = area.getCentre();
    const auto lineWidth = juce::jmin (area.getWidth(), area.getHeight()) >= 33.0f ? 2.8f : 2.4f;
    const auto arcRadius = juce::jmax (4.0f, juce::jmin (area.getWidth(), area.getHeight()) * 0.5f - lineWidth * 0.5f - 0.3f);
    const auto enabled = slider.isEnabled();
    const auto angle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);
    const auto flare = valueFlare (&slider, targetPos, slider.isMouseOverOrDragging());

    if (slider.hasKeyboardFocus (false))
    {
        g.setColour (accent().withAlpha (0.6f));
        g.drawEllipse (juce::Rectangle<float> (arcRadius * 2.0f + 5.0f, arcRadius * 2.0f + 5.0f).withCentre (centre), 1.2f);
    }

    const auto stroke = juce::PathStrokeType (lineWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    juce::Path backgroundArc;
    backgroundArc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour (Ui::track.interpolatedWith (juce::Colours::white, 0.14f * hover));
    g.strokePath (backgroundArc, stroke);

    auto originPos = 0.0f;
    if (slider.getMinimum() < 0.0 && slider.getMaximum() > 0.0)
        originPos = (float) slider.valueToProportionOfLength (0.0);
    const auto originAngle = rotaryStartAngle + originPos * (rotaryEndAngle - rotaryStartAngle);
    const auto fill = enabled && ! idleArc (slider) ? slider.findColour (juce::Slider::rotarySliderFillColourId) : idleArcColour (slider);

    if (std::abs (sliderPos - originPos) > 0.001f)
        strokeValueArc (g, centre, arcRadius, originAngle, angle, rotaryStartAngle, rotaryEndAngle, fill, 0.2f * flare + 0.18f * hover, stroke);
    else
    {
        // At its zero: a dot there, so the ring says where it starts from.
        g.setColour (fill);
        g.fillEllipse (juce::Rectangle<float> (3.2f, 3.2f).withCentre (centre.getPointOnCircumference (arcRadius, originAngle)));
    }

    paintDragGhost (g, slider, centre, arcRadius, lineWidth, angle, rotaryStartAngle, rotaryEndAngle);
    paintDefaultNotch (g, slider, centre, arcRadius, lineWidth, hover, sliderPos, rotaryStartAngle, rotaryEndAngle);
    paintRingMarks (g, slider, centre, arcRadius, lineWidth, rotaryStartAngle, rotaryEndAngle);

    if (flare > 0.01f || (hover > 0.01f && hover < 0.99f))
        slider.repaint();
}

inline void IlanaLookAndFeel::drawBarKnob (juce::Graphics& g, float targetPos, juce::Slider& slider)
{
    using namespace IlanaTheme;
    auto gliding = false;
    const auto position = fadeValue (&slider, 90, targetPos, 20.0f, (! slider.isMouseButtonDown() || justReset (slider)) && IlanaAnim::showing (slider), gliding);
    if (gliding)
        slider.repaint();
    const auto length = (float) slider.getProperties().getWithDefault ("barKnob", 0.0f);
    const auto line = juce::Rectangle<float> (5.0f, (float) slider.getHeight() * 0.5f - 2.0f, length, 4.0f);
    const auto on = slider.isEnabled() ? 1.0f : 0.5f;
    g.setColour (Ui::track);
    g.fillRoundedRectangle (line, 2.0f);
    g.setColour (slider.findColour (juce::Slider::rotarySliderFillColourId).withMultipliedAlpha (on));
    g.fillRoundedRectangle (line.withWidth (juce::jmax (4.0f, length * position)), 2.0f);
    g.setColour (Ui::text.withMultipliedAlpha (on));
    const auto thumb = juce::Point<float> (line.getX() + length * position, line.getCentreY());
    g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (thumb));
    if (slider.hasKeyboardFocus (false))
    {
        g.setColour (accent());
        g.drawEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (thumb), 1.2f);
    }
    g.setColour (Ui::text.withMultipliedAlpha (on));
    g.setFont (font (TextSize::body + 1.0f, true, true));
    drawFitted (g, slider.getTextFromValue (slider.getValue()), slider.getLocalBounds().withTrimmedLeft ((int) line.getRight() + Space::s4), juce::Justification::centredRight, 1);
}
