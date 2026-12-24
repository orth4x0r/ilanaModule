// FxDisplay's compressor pictures (COMP, LIMITER, GATE, OTT ...), moved out of FxDisplays.h (2026-12-24).
// Included by FxDisplays.h, after the class.
#pragma once

#include "FxDisplays.h"

inline void FxDisplay::paintDynamicsColumn (juce::Graphics& g) const
{
    auto all = getLocalBounds().toFloat();
    auto live = all.removeFromBottom (type == 20 ? all.getHeight() * 0.47f : 62.0f);
    g.setColour (IlanaTheme::Ui::panel);
    g.fillRect (live.withHeight (5.0f));
    live.removeFromTop (5.0f);

    const auto plot = all.reduced (12.0f);
    const auto toX = [plot] (float db) { return plot.getX() + (db - floorDb) / (topDb - floorDb) * plot.getWidth(); };
    const auto toY = [plot] (float db) { return plot.getBottom() - (juce::jlimit (floorDb, topDb, db) - floorDb) / (topDb - floorDb) * plot.getHeight(); };
    for (const auto db : { -48.0f, -24.0f, 0.0f })
    {
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRect (all.withHeight (1.0f).withY (toY (db)));
        g.fillRect (all.withWidth (1.0f).withX (toX (db)));
        paintNote (g, juce::String ((int) db), { toX (db) + (db < 0.0f ? 5.0f : -13.0f), all.getBottom() - 19.0f, 30.0f, 16.0f }, juce::Justification::centredLeft);
    }
    const float dashes[] { 3.0f, 4.0f };
    g.setColour (juce::Colours::white.withAlpha (0.22f));
    g.drawDashedLine ({ toX (floorDb), toY (floorDb), toX (topDb), toY (topDb) }, dashes, 2, 1.2f);
    if (type == 4 || type == 21)
    {
        const auto db = type == 4 ? param ("fx_comp_threshold") : param ("fx_limit_ceiling");
        g.setColour (colour.withAlpha (0.4f));
        g.drawDashedLine (type == 4 ? juce::Line<float> (toX (db), all.getY(), toX (db), all.getBottom()) : juce::Line<float> (all.getX(), toY (db), all.getRight(), toY (db)), dashes, 2, 1.0f);
    }

    juce::Path curve;
    for (int i = 0; i <= 66; ++i)
    {
        const auto inDb = floorDb + (topDb - floorDb) * (float) i / 66.0f;
        const juce::Point<float> point (toX (inDb), toY (dynamicsOutDb (inDb)));
        if (i == 0)
            curve.startNewSubPath (point);
        else
            curve.lineTo (point);
    }
    g.setColour (colour);
    g.strokePath (curve, juce::PathStrokeType (traceWidth(), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    if (inputLevel >= 0.004f)
    {
        const auto inDb = juce::jlimit (floorDb, topDb, juce::Decibels::gainToDecibels (inputLevel, floorDb));
        paintPlace (g, { toX (inDb), toY (dynamicsOutDb (inDb)) });
    }

    if (type != 20)
    {
        // How much it holds the level down: 0 to -24 dB.
        auto line = live.reduced (12.0f, 8.0f);
        auto words = line.removeFromTop (20.0f);
        paintNote (g, "Reduction", words, juce::Justification::centredLeft);
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (14.3f, true));
        g.drawText (dbText (meterGr[0]) + " dB", words, juce::Justification::centredRight, false);
        const auto bar = line.withSizeKeepingCentre (line.getWidth(), 6.0f);
        g.setColour (IlanaTheme::Ui::track);
        g.fillRoundedRectangle (bar, 3.0f);
        g.setColour (colour);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, -meterGr[0] / 24.0f)), 3.0f);
        return;
    }

    // LOW, MID and HIGH: each band's gain up or down from its zero line, -12 to +12 dB.
    static const char* const bandNames[] { "LOW", "MID", "HIGH" };
    const auto width = (live.getWidth() - 24.0f - 16.0f) / 3.0f;
    for (int band = 0; band < 3; ++band)
    {
        const auto column = live.withX (live.getX() + 12.0f + (float) band * (width + 8.0f)).withWidth (width);
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (14.3f, true));
        g.drawText (dbText (meterGr[(size_t) band], true) + " dB", column.withHeight (20.0f).translated (0.0f, 7.0f), juce::Justification::centred, false);
        paintNote (g, bandNames[band], column.withTrimmedTop (column.getHeight() - 24.0f), juce::Justification::centred);
        const auto box = column.withTrimmedTop (33.0f).withTrimmedBottom (25.0f);
        g.setColour (IlanaTheme::Ui::panel.withMultipliedBrightness (0.85f));
        g.fillRoundedRectangle (box, 4.0f);
        const auto db = juce::jlimit (-12.0f, 12.0f, meterGr[(size_t) band]);
        const auto zero = box.getCentreY(), edge = zero - db / 12.0f * box.getHeight() * 0.5f;
        const auto bar = juce::Rectangle<float>::leftTopRightBottom (box.getX(), juce::jmin (zero, edge), box.getRight(), juce::jmax (zero, edge));
        g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.7f), 0.0f, edge, colour.withAlpha (0.25f), 0.0f, zero, false));
        g.fillRect (bar);
        g.setColour (colour);
        if (std::abs (db) > 0.05f)
            g.fillRoundedRectangle (juce::Rectangle<float> (box.getWidth(), 3.0f).withPosition (box.getX(), db > 0.0f ? edge : edge - 3.0f), 1.5f);
        g.setColour (juce::Colours::white.withAlpha (0.15f));
        g.fillRect (box.withHeight (1.0f).withY (zero));
    }
}

inline void FxDisplay::paintDynamics (juce::Graphics& g)
{
    if (inColumn())
    {
        paintDynamicsColumn (g);
        return;
    }
    auto area = plotArea();
    // OTT's three band meters take the width the curve and its readings leave (about 500 px stood
    // empty between them, UI review 27), up to 240.
    const auto curveWidth = juce::jmin (area.getWidth(), juce::jmax (180.0f, area.getHeight() * 2.2f));
    const auto ottMeters = juce::jlimit (34.0f, 240.0f, area.getWidth() - curveWidth - 18.0f - 190.0f - 6.0f);
    const auto meters = area.removeFromRight (type == 20 ? ottMeters : 14.0f);
    area.removeFromRight (6.0f);
    // The curve is a picture of its own shape, not a line stretched over
    // the whole card: it keeps a 2.2 : 1 plot and the spare width carries
    // the settings as labelled readings (UI review 15, V15-2).
    const auto plotWidth = juce::jmin (area.getWidth(), juce::jmax (180.0f, area.getHeight() * 2.2f));
    const auto plot = area.withWidth (plotWidth);
    auto readout = area.withTrimmedLeft (plotWidth + 18.0f);

    const auto toX = [plot] (float db) { return plot.getX() + (db - floorDb) / (topDb - floorDb) * plot.getWidth(); };
    const auto toY = [plot] (float db) { return plot.getBottom() - (juce::jlimit (floorDb, topDb, db) - floorDb) / (topDb - floorDb) * plot.getHeight(); };

    g.setColour (juce::Colours::white.withAlpha (0.06f));
    for (const auto db : { -48.0f, -36.0f, -24.0f, -12.0f, 0.0f })
    {
        g.fillRect (juce::Rectangle<float> (plot.getWidth(), 1.0f).withPosition (plot.getX(), toY (db)));
        g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withPosition (toX (db), plot.getY()));
    }
    g.setColour (juce::Colours::white.withAlpha (0.12f));
    const float dashes[] { 3.0f, 3.0f };
    g.drawDashedLine ({ toX (floorDb), toY (floorDb), toX (topDb), toY (topDb) }, dashes, 2, 1.0f);

    // The dB scale: the same on both axes (input across, output up).
    if (plot.getHeight() > 34.0f)
        for (const auto db : { -48.0f, -24.0f, 0.0f })
        {
            const auto name = db < -0.5f ? juce::String::fromUTF8 ("\xe2\x88\x92") + juce::String ((int) -db) : juce::String ("0");
            paintTick (g, name, juce::Rectangle<float> (toX (db) + 3.0f, plot.getBottom() - 10.0f, 22.0f, 10.0f), juce::Justification::centredLeft);
            if (db > -40.0f && plot.getHeight() >= 70.0f) // a short plot's side ticks would sit on the curve
                paintTick (g, name, juce::Rectangle<float> (plot.getX() + 2.0f, toY (db) + 1.0f, 22.0f, 10.0f), juce::Justification::centredLeft);
        }

    juce::Path curve;
    for (int i = 0; i <= 66; ++i)
    {
        const auto inDb = floorDb + (topDb - floorDb) * (float) i / 66.0f;
        const juce::Point<float> point (toX (inDb), toY (dynamicsOutDb (inDb)));
        if (i == 0)
            curve.startNewSubPath (point);
        else
            curve.lineTo (point);
    }
    g.setColour (colour);
    g.strokePath (curve, juce::PathStrokeType (traceWidth(), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // The threshold or ceiling, as a quiet marker.
    if (type == 4 || type == 21)
    {
        const auto db = type == 4 ? param ("fx_comp_threshold") : param ("fx_limit_ceiling");
        g.setColour (colour.withAlpha (0.35f));
        if (type == 4)
            g.drawDashedLine ({ toX (db), plot.getY(), toX (db), plot.getBottom() }, dashes, 2, 1.0f);
        else
            g.drawDashedLine ({ plot.getX(), toY (db), plot.getRight(), toY (db) }, dashes, 2, 1.0f);
    }

    // Where the signal sits on the curve now.
    if (inputLevel >= 0.004f)
    {
        const auto inDb = juce::jlimit (floorDb, topDb, juce::Decibels::gainToDecibels (inputLevel, floorDb));
        const juce::Point<float> centre (toX (inDb), toY (dynamicsOutDb (inDb)));
        paintPlace (g, centre);
    }

    if (type == 20)
        paintOttMeters (g, meters);
    else
        paintGrMeter (g, meters, meterGr[0]);

    // The settings, named, beside the curve.
    if (readout.getWidth() >= 110.0f)
    {
        std::vector<std::pair<juce::String, juce::String>> rows;
        if (type == 4)
        {
            rows.push_back ({ "THRESHOLD", dbText (param ("fx_comp_threshold")) + " dB" });
            rows.push_back ({ "RATIO", juce::String (param ("fx_comp_ratio"), 1) + " : 1" });
            rows.push_back ({ "MAKEUP", dbText (param ("fx_comp_makeup"), true) + " dB" });
        }
        else if (type == 21)
        {
            rows.push_back ({ "CEILING", dbText (param ("fx_limit_ceiling")) + " dB" });
        }
        else
        {
            // (AMOUNT is the knob beside the picture: the readout lists only what no knob shows, UI review 26.)
            static const char* const bandNames[] { "LOW", "MID", "HIGH" };
            for (size_t band = 0; band < 3; ++band)
                rows.push_back ({ bandNames[band], dbText (meterGr[band], true) + " dB" });
        }
        if (type != 20)
            rows.push_back ({ "REDUCTION", dbText (meterGr[0]) + " dB" });

        // (A low picture shows the first readings that fit, a line each, never overlapped.)
        rows.resize ((size_t) juce::jlimit (1, (int) rows.size(), (int) (readout.getHeight() / 12.0f)));
        const auto rowHeight = juce::jmin (16.0f, readout.getHeight() / (float) rows.size());
        auto column = readout.withHeight (rowHeight * (float) rows.size()).withCentre (readout.getCentre()).withWidth (juce::jmin (readout.getWidth(), 190.0f));
        for (const auto& row : rows)
        {
            auto line = column.removeFromTop (rowHeight);
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            IlanaTheme::drawFitted (g, row.first, line.removeFromLeft (84.0f).toNearestInt(), juce::Justification::centredLeft, 1);
            g.setColour (IlanaTheme::Ui::text2);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
            IlanaTheme::drawFitted (g, row.second, line.toNearestInt(), juce::Justification::centredLeft, 1);
        }
    }

    paintCaption (g, "IN / OUT", type == 20 ? "BANDS" : "GR " + juce::String (meterGr[0], 1) + " dB");
}
