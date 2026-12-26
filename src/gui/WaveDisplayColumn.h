// WaveDisplay as PLAY's oscillator columns show a table (2026-12-23): included at the foot of WaveDisplay.h.
#pragma once

#include "WaveDisplay.h"

inline void WaveDisplay::setColumn (bool shouldBeColumn)
{
    if (column == shouldBeColumn)
        return;

    column = shouldBeColumn;
    // (A column opens on the view it was left on, the stack of frames the first time.)
    const auto* settings = tableBrowserSettings();
    const auto view = ! shouldBeColumn ? 0 : settings != nullptr ? settings->getIntValue (columnViewKey(), 1) : 1;
    stack3d = view == 1;
    viewMode = view == 2 ? 2 : 0;
    modeEpoch = ~(juce::uint64) 0;
    resized();
    repaint();
}

inline void WaveDisplay::setColumnView (int view)
{
    stack3d = view == 1;
    viewMode = view == 2 ? 2 : 0;
    if (auto* settings = tableBrowserSettings())
        settings->setValue (columnViewKey(), juce::jlimit (0, 2, view));
    updateViewButtons();
    repaint();
}

inline juce::Rectangle<int> WaveDisplay::columnViewSegment (bool threeD) const
{
    auto area = columnAreas().view;
    const auto left = area.removeFromLeft (area.getWidth() / 2);
    return threeD ? area : left;
}

// The name, then ‹ ›; at the right the frame count, and before it the 2D | 3D switch (a table whose frames differ).
inline WaveDisplay::SlimAreas WaveDisplay::columnAreas() const
{
    using namespace IlanaTheme;
    auto line = getLocalBounds().removeFromTop (columnHeader).reduced (Space::s12, 0);
    SlimAreas areas;
    const auto nameW = juce::GlyphArrangement::getStringWidthInt (juce::Font (font (TextSize::body + 1.5f, true)), getTableName()) + 2;
    if (canShowFrames())
    {
        line.removeFromRight (52); // off-grid (the frame count)
        areas.view = line.removeFromRight (52).withSizeKeepingCentre (52, 18); // off-grid
        line.removeFromRight (Space::s4);
    }
    areas.name = line.removeFromLeft (juce::jlimit (0, juce::jmax (0, line.getWidth() - 34), nameW)); // off-grid
    line.removeFromLeft (Space::s4);
    areas.previous = line.removeFromLeft (14); // off-grid
    areas.next = line.removeFromLeft (14); // off-grid
    return areas;
}

inline void WaveDisplay::paintColumn (juce::Graphics& g) const
{
    using namespace IlanaTheme;
    const auto* table = processorRef.getWavetable (resolveTableIndex());
    if (table == nullptr || table->getNumFrames() == 0)
        return;

    const auto frame = displayedFrame;
    const auto moving = ! isStaticTable (table);
    const auto view = shownViewMode();
    const auto plot = getLocalBounds().toFloat().withTrimmedLeft ((float) Space::s12).withTrimmedRight ((float) Space::s12)
                          .withTrimmedTop ((float) Space::s8).withTrimmedBottom (14.0f); // off-grid

    if (view == 1)
        drawColumnStack (g, table, plot);
    else
    {
        const auto flat = plot.withTrimmedTop ((float) Space::s16);
        if (view == 2)
            drawSpectrum (g, shownCycle (table, frame), flat);
        else
        {
            const auto halfHeight = flat.getHeight() * 0.44f;
            const auto* cycle = shownCycle (table, frame);
            if (hasWarp())
            {
                drawFrame (g, cycle, flat, flat.getCentreY(), halfHeight, traceColour.withAlpha (0.25f), 1.0f);
                drawWarpedFrame (g, cycle, flat, flat.getCentreY(), halfHeight);
            }
            else
                drawFrame (g, cycle, flat, flat.getCentreY(), halfHeight, traceColour, 2.0f);
        }
    }

    // The table's name and its steps.
    const auto areas = columnAreas();
    const auto hovered = isMouseOver (true);
    g.setColour (Ui::text);
    g.setFont (font (TextSize::body + 1.5f, true));
    drawFitted (g, getTableName(), areas.name, juce::Justification::centredLeft, 1);
    g.setColour (hovered ? Ui::text : Ui::text2);
    for (const auto& [area, direction] : { std::pair<juce::Rectangle<int>, float> { areas.previous, -1.0f }, { areas.next, 1.0f } })
    {
        const auto c = area.toFloat().getCentre();
        juce::Path arrow;
        arrow.startNewSubPath (c.x - 2.0f * direction, c.y - 4.0f);
        arrow.lineTo (c.x + 2.0f * direction, c.y);
        arrow.lineTo (c.x - 2.0f * direction, c.y + 4.0f);
        g.strokePath (arrow, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const auto countArea = getLocalBounds().removeFromTop (columnHeader).reduced (Space::s12, 0).removeFromRight (70); // off-grid
    if (moving)
    {
        const auto frames = table->getNumFrames();
        g.setColour (Ui::text2);
        g.setFont (font (TextSize::minInteractive, false, true));
        g.drawText (juce::String (juce::jlimit (0, frames - 1, juce::roundToInt (frame * (float) (frames - 1))) + 1) + " / " + juce::String (frames),
                    countArea, juce::Justification::centredRight, false);
    }

    // 2D | 3D, always in sight; the one shown is filled. (The harmonics, from the "..." menu, light neither.)
    if (moving)
        for (const auto threeD : { false, true })
        {
            const auto segment = columnViewSegment (threeD);
            const auto on = view == (threeD ? 1 : 0);
            if (on)
            {
                g.setColour (Ui::hover);
                g.fillRoundedRectangle (segment.toFloat(), 5.0f);
            }
            g.setColour (on ? Ui::text : Ui::text2);
            g.setFont (font (TextSize::minInteractive, on));
            drawFitted (g, threeD ? "3D" : "2D", segment, juce::Justification::centred, 1);
        }

    // The frame slider: the routes into FRAME lie on it.
    if (moving)
    {
        const auto track = frameTrack();
        g.setColour (Ui::track);
        g.fillRoundedRectangle (track, track.getHeight() * 0.5f);
        drawFrameRoutes (g, track);
        const auto thumb = juce::Rectangle<float> (10.0f, 10.0f);
        const auto set = juce::jlimit (0.0f, 1.0f, readValue (frameId));
        g.setColour (traceColour);
        g.fillEllipse (thumb.withCentre ({ track.getX() + track.getWidth() * set, track.getCentreY() }));
        // (Moved by a route, the place it plays now is a white dot on the same line.)
        if (std::abs (frame - set) > 0.005f)
        {
            g.setColour (juce::Colours::white);
            g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ track.getX() + track.getWidth() * frame, track.getCentreY() }));
        }
    }

    if (sampleDragHover)
    {
        g.setColour (traceColour);
        g.drawRect (getLocalBounds(), 2);
    }
}

// The stack of frames, the one playing bright in its place. The quiet frames are drawn once into an image and kept
// until the table, a warp or the size changes, so a modulated FRAME redraws one line.
inline void WaveDisplay::drawColumnStack (juce::Graphics& g, const Wavetable* table, juce::Rectangle<float> plot) const
{
    constexpr int shownFrames = 20;
    constexpr float depthX = 38.0f, depthY = 44.0f;
    const auto width = plot.getWidth() - depthX, height = plot.getHeight() - depthY;
    const auto numFrames = table->getNumFrames();
    const auto stages = readWarp();
    const auto warped = hasWarp();

    const auto trace = [&] (const float* data, float q)
    {
        const auto x0 = plot.getX() + depthX * q, y0 = plot.getY() + depthY * (1.0f - q) + height * 0.5f;
        juce::Path path;
        const auto points = juce::jmax (2, (int) (width / 1.5f));
        for (int i = 0; i <= points; ++i)
        {
            const auto t = (double) i / (double) points;
            const auto sample = warped ? warpedSampleAt (stages, data, t) : data[juce::jlimit (1, Wavetable::frameSize, (int) (t * (Wavetable::frameSize - 1)) + 1)];
            const auto x = x0 + width * (float) t, y = y0 - juce::jlimit (-1.15f, 1.15f, sample) * height * 0.43f;
            i == 0 ? path.startNewSubPath (x, y) : path.lineTo (x, y);
        }
        return path;
    };

    const auto scale = juce::jmax (0.5f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto key = (juce::uint64) (juce::pointer_sized_uint) table * 0x9e3779b97f4a7c15ull ^ warpSignature() ^ (juce::uint64) processorRef.getSampleEpoch() * 31ull
                     ^ ((juce::uint64) traceColour.getARGB() << 20) ^ (juce::uint64) juce::roundToInt (scale * 100.0f) * 7919ull
                     ^ (juce::uint64) (getWidth() * 4096 + getHeight()) * 104729ull ^ (juce::uint64) (numFrames * 131 + readChoice (tableId));
    const auto now = juce::Time::getMillisecondCounterHiRes();
    stackBehind = key != stackKey && stackImage.isValid() && now - stackBuiltAt < 90.0;
    if (key != stackKey && ! stackBehind)
    {
        const auto rows = waterfallRows (table);
        stackImage = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                                  juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), true);
        juce::Graphics layer (stackImage);
        layer.addTransform (juce::AffineTransform::scale (scale));
        const auto count = juce::jmin (shownFrames, juce::jmax (2, numFrames));
        for (int i = count - 1; i >= 0; --i)
        {
            const auto q = (float) i / (float) (count - 1);
            const auto line = trace (rows[(size_t) juce::jlimit (0, numFrames - 1, juce::roundToInt (q * (float) (numFrames - 1)))], q);
            auto under = line;
            under.lineTo (plot.getX() + depthX * q + width, plot.getY() + depthY * (1.0f - q) + height);
            under.lineTo (plot.getX() + depthX * q, plot.getY() + depthY * (1.0f - q) + height);
            under.closeSubPath();
            layer.setColour (IlanaTheme::Ui::well.withAlpha (0.55f));
            layer.fillPath (under);
            layer.setColour (traceColour.withAlpha (0.55f - 0.39f * q));
            layer.strokePath (line, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        stackKey = key;
        stackBuiltAt = now;
    }
    g.drawImage (stackImage, getLocalBounds().toFloat());

    g.setColour (traceColour);
    g.strokePath (trace (shownCycle (table, displayedFrame), juce::jlimit (0.0f, 1.0f, displayedFrame)),
                  juce::PathStrokeType (2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// The routes into the frame, over its track.
inline void WaveDisplay::drawFrameRoutes (juce::Graphics& g, juce::Rectangle<float> track) const
{
    const auto frame = juce::jlimit (0.0f, 1.0f, readValue (frameId));
    const auto xAt = [&track] (float proportion) { return track.getX() + track.getWidth() * proportion; };

    for (const auto& route : frameRoutes())
    {
        const auto colour = modSourceColour ((int) route.data.source);
        const auto reach = routeReach (route.data, frame);
        const auto low = Mod::isBipolarRoute (route.data) ? juce::jlimit (0.0f, 1.0f, frame - std::abs (route.data.depth)) : juce::jmin (frame, reach);
        const auto high = Mod::isBipolarRoute (route.data) ? reach : juce::jmax (frame, reach);
        const auto thick = column ? track.getHeight() : 6.0f;
        g.setColour (colour.withAlpha (column ? 0.85f : 0.4f));
        g.fillRoundedRectangle ({ xAt (low), track.getCentreY() - thick * 0.5f, juce::jmax (1.0f, xAt (high) - xAt (low)), thick }, thick * 0.5f);
        // (A column's slider is 3 px: the band lies on it, its handle shows while the mouse is on the picture.)
        if (column && ! isMouseOver (true))
            continue;
        const auto handle = juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ xAt (reach), track.getCentreY() });
        g.setColour (IlanaTheme::Ui::bg);
        g.fillEllipse (handle.expanded (1.5f)); // off-grid
        g.setColour (colour);
        g.fillEllipse (handle);
    }
}

inline int WaveDisplay::routeHandleAt (juce::Point<float> position) const
{
    if (! frameTrackShown())
        return -1;

    const auto track = frameTrack();
    const auto frame = juce::jlimit (0.0f, 1.0f, readValue (frameId));

    for (const auto& route : frameRoutes())
    {
        const auto x = track.getX() + track.getWidth() * routeReach (route.data, frame);
        if (std::abs (position.x - x) <= 8.0f && std::abs (position.y - track.getCentreY()) <= 9.0f)
            return route.slot;
    }

    return -1;
}

inline bool WaveDisplay::frameTrackShown () const
{
    if (! isTableMode() || subTableMapping)
        return false;

    const auto* table = processorRef.getWavetable (resolveTableIndex());
    return table != nullptr && table->getNumFrames() > 1 && ! isStaticTable (table);
}
