#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "IlanaLookAndFeel.h"
#include "AnimationUtils.h"

// Response curve for the EQ module. Each band has a handle: drag
// sideways for frequency and up/down for gain.
class EqCurve : public juce::Component,
                public juce::SettableTooltipClient,
                private IlanaAnim::FrameTimer
{
public:
    explicit EqCurve (IlanaSynthAudioProcessor& p) : processorRef (p)
    {
        setTooltip ("EQ\nDrag a point sideways for frequency, up or down for gain.  Double-click a point to flatten it.");
        startPollingHz (60); // redraws when the EQ changes
    }

    // The card's colour (FX gives each effect one).
    void setColour (juce::Colour newColour)
    {
        colour = newColour;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        IlanaTheme::paintWell (g, *this, bounds, 6.0f);

        const auto plot = plotArea();

        g.setColour (juce::Colours::white.withAlpha (0.06f));

        for (const auto db : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
            g.fillRect (juce::Rectangle<float> (plot.getWidth(), db == 0.0f ? 1.2f : 1.0f).withPosition (plot.getX(), dbToY (db)));

        for (const auto hz : { 100.0f, 1000.0f, 10000.0f })
            g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withPosition (frequencyToX (hz), plot.getY()));

        // The scale: dB at the left, frequency under the plot.
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (inColumn() ? IlanaTheme::font (12.9f) : IlanaTheme::font (IlanaTheme::TextSize::tiny));
        for (const auto db : { -12.0f, 0.0f, 12.0f })
            g.drawText ((db > 0.0f ? "+" : "") + juce::String ((int) db),
                        inColumn() ? juce::Rectangle<float> (12.0f, dbToY (db) - 17.0f, 40.0f, 16.0f) : juce::Rectangle<float> (bounds.getX() + 2.0f, dbToY (db) - 6.0f, plot.getX() - bounds.getX() - 4.0f, 12.0f),
                        inColumn() ? juce::Justification::centredLeft : juce::Justification::centredRight);
        for (const auto hz : { 100.0f, 1000.0f, 10000.0f })
            g.drawText (hz >= 1000.0f ? juce::String ((int) (hz / 1000.0f)) + "k" : juce::String ((int) hz),
                        juce::Rectangle<float> (frequencyToX (hz) - 20.0f, plot.getBottom() + 1.0f, 40.0f, inColumn() ? 18.0f : 10.0f),
                        juce::Justification::centred);

        const auto settings = processorRef.getEqSettings();
        Biquad::Coefficients bands[3];
        settings.makeCoefficients (sampleRate, bands);

        juce::Path curve;

        for (int x = 0; x <= (int) plot.getWidth(); x += 2)
        {
            const auto hz = xToFrequency (plot.getX() + (float) x);
            auto magnitude = 1.0;

            for (const auto& band : bands)
                magnitude *= band.magnitude (hz, sampleRate);

            const auto y = dbToY ((float) juce::Decibels::gainToDecibels (magnitude));

            if (x == 0)
                curve.startNewSubPath (plot.getX() + (float) x, y);
            else
                curve.lineTo (plot.getX() + (float) x, y);
        }

        auto fill = curve;
        fill.lineTo (plot.getRight(), dbToY (0.0f));
        fill.lineTo (plot.getX(), dbToY (0.0f));
        fill.closeSubPath();

        g.setColour (colour.withAlpha (0.12f));
        g.fillPath (fill);
        g.setColour (colour);
        g.strokePath (curve, juce::PathStrokeType (inColumn() ? 2.4f : 1.8f));

        const char* const labels[] { "LOW", "MID", "HIGH" };

        for (int band = 0; band < 3; ++band)
        {
            const auto handle = handlePosition (settings, band);
            const auto active = band == dragBand || band == hoverBand;

            g.setColour (colour.withAlpha (active ? 0.35f : 0.18f));
            g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre (handle));
            g.setColour (juce::Colours::white);
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (handle));

            g.setColour (IlanaTheme::Ui::text2);
            g.setFont (inColumn() ? IlanaTheme::font (12.9f) : IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            g.drawText (labels[band], juce::Rectangle<float> (40.0f, inColumn() ? 16.0f : 12.0f).withCentre (handle.translated (0.0f, -15.0f)),
                        juce::Justification::centred);
        }
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto band = bandAt (event.position);

        if (band != hoverBand)
        {
            hoverBand = band;
            repaint();
        }
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        dragBand = bandAt (event.position);
        fineMouse = lastMouse = event.position;

        if (dragBand >= 0)
        {
            processorRef.beginEdit ("EQ band " + juce::String (dragBand + 1));

            for (auto* parameter : bandParameters (dragBand))
                if (parameter != nullptr)
                    parameter->beginChangeGesture();
        }
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (dragBand < 0)
            return;

        const auto parameters = bandParameters (dragBand);
        // Shift = fine (a fifth of the move), as on the knobs (Fable U6).
        const auto delta = event.position - lastMouse;
        lastMouse = event.position;
        fineMouse += event.mods.isShiftDown() ? delta * 0.2f : delta;
        const auto frequency = xToFrequency (juce::jlimit (plotArea().getX(), plotArea().getRight(), fineMouse.x));
        const auto gain = yToDb (juce::jlimit (plotArea().getY(), plotArea().getBottom(), fineMouse.y));

        if (parameters[0] != nullptr)
            HandEdit::set (*parameters[0], parameters[0]->convertTo0to1 (frequency));

        if (parameters[1] != nullptr)
            HandEdit::set (*parameters[1], parameters[1]->convertTo0to1 (gain));

        repaint();
    }

    juce::Point<float> fineMouse, lastMouse;

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragBand >= 0)
            for (auto* parameter : bandParameters (dragBand))
                if (parameter != nullptr)
                    parameter->endChangeGesture();

        processorRef.endEdit();
        dragBand = -1;
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        const auto band = bandAt (event.position);

        if (band >= 0)
            if (auto* gain = bandParameters (band)[1])
                processorRef.performEdit ("Reset EQ band " + juce::String (band + 1) + " gain",
                                          [gain] { HandEdit::set (*gain, gain->convertTo0to1 (0.0f)); });
    }

private:
    static constexpr double sampleRate = 48000.0;
    static constexpr float maxDb = 18.0f;

    // (Room at the left and below for the scale.)
    // (In an FX column, 2026-12-24: from edge to edge, with bigger words.)
    bool inColumn() const { return getProperties()["well"].toString() == "flat"; }
    juce::Rectangle<float> plotArea() const { return inColumn() ? getLocalBounds().toFloat().withTrimmedBottom (24.0f) : getLocalBounds().toFloat().reduced (8.0f, 6.0f).withTrimmedLeft (18.0f).withTrimmedBottom (10.0f); }

    float frequencyToX (float hz) const
    {
        const auto plot = plotArea();
        return plot.getX() + plot.getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0));
    }

    double xToFrequency (float x) const
    {
        const auto plot = plotArea();
        return 20.0 * std::pow (1000.0, (double) ((x - plot.getX()) / plot.getWidth()));
    }

    float dbToY (float db) const
    {
        const auto plot = plotArea();
        return plot.getCentreY() - juce::jlimit (-maxDb, maxDb, db) / maxDb * plot.getHeight() * 0.5f;
    }

    float yToDb (float y) const
    {
        const auto plot = plotArea();
        return (plot.getCentreY() - y) / (plot.getHeight() * 0.5f) * maxDb;
    }

    juce::Point<float> handlePosition (const EqSettings& settings, int band) const
    {
        const float frequencies[] { settings.lowFreq, settings.midFreq, settings.highFreq };
        const float gains[] { settings.lowGain, settings.midGain, settings.highGain };
        return { frequencyToX (frequencies[band]), dbToY (gains[band]) };
    }

    int bandAt (juce::Point<float> position) const
    {
        const auto settings = processorRef.getEqSettings();

        for (int band = 0; band < 3; ++band)
            if (handlePosition (settings, band).getDistanceFrom (position) < 12.0f)
                return band;

        return -1;
    }

    std::array<juce::RangedAudioParameter*, 2> bandParameters (int band) const
    {
        const char* const frequencyIds[] { "fx_eq_low_freq", "fx_eq_mid_freq", "fx_eq_high_freq" };
        const char* const gainIds[] { "fx_eq_low_gain", "fx_eq_mid_gain", "fx_eq_high_gain" };
        return { processorRef.apvts.getParameter (frequencyIds[band]), processorRef.apvts.getParameter (gainIds[band]) };
    }

    void timerCallback() override
    {
        const auto settings = processorRef.getEqSettings();
        const auto signature = settings.lowFreq + settings.lowGain * 3.1f + settings.midFreq * 0.7f + settings.midGain * 5.3f
                               + settings.midQ * 11.0f + settings.highFreq * 0.3f + settings.highGain * 7.7f;

        if (signature != lastSignature)
        {
            lastSignature = signature;
            repaint();
        }
    }

    IlanaSynthAudioProcessor& processorRef;
    juce::Colour colour = IlanaTheme::accent();
    int dragBand = -1;
    int hoverBand = -1;
    float lastSignature = 0.0f;
};
