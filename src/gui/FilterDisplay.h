#pragma once

#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <complex>
#include <optional>
#include <vector>

#include "../PluginProcessor.h"
#include "../dsp/FilterUnit.h"
#include "../dsp/WestCoastTuning.h"
#include "HeldSliderAttachment.h"
#include "IlanaLookAndFeel.h"
#include "AnimationUtils.h"
#include "DisplayStyle.h"
#include "FilterWidgets.h"

class FilterDisplay : public juce::Component,
                      public juce::DragAndDropTarget,
                      public juce::SettableTooltipClient,
                      public IlanaAnim::PageAnimated,
                      private IlanaAnim::FrameTimer
{
public:
    IlanaAnim::MorphSource shapeMorph { *this }; // (its old shape fades out over a new one: preset load, type change)

    explicit FilterDisplay (IlanaSynthAudioProcessor& processor) : processorRef (processor)
    {
        scopeL.assign (fftSize, 0.0f);
        scopeR.assign (fftSize, 0.0f);
        windowBuffer.assign (fftSize, 0.0f);
        fftInput.assign (fftSize, {});
        fftOutput.assign (fftSize, {});

        setMouseCursor (juce::MouseCursor::UpDownLeftRightResizeCursor);
        setTooltip (defaultTip());
        startTimerHz (30);
    }

    ~FilterDisplay() override { endGestures(); }

    void visibilityChanged() override
    {
        if (isVisible())
            appear = 0.0f;
    }

    void replayAppear() override { appear = 0.0f; }

    // A DX7 voice has no filter: the response says so (N16-2 / I15-2), as
    // PLAY's FILTER OFF note does. The curves step back.
    void setVoiceOff (bool off)
    {
        if (voiceOff != off)
        {
            voiceOff = off;
            repaint();
        }
    }
    bool isVoiceOff() const { return voiceOff; }

    // A source chip dropped on the graph counts as a drop on CUTOFF (UI
    // review 31, item 27): filter 1's, or filter 2's on a card of filter 2.
    // One route per source and knob, as on the knob itself.
    int dropDestination() const { return (int) (onlyFilter == 1 ? Mod::Destination::Filter2Cutoff : Mod::Destination::Filter1Cutoff); }

    bool isInterestedInDragSource (const SourceDetails& details) override
    {
        return ! voiceOff && details.description.toString().startsWith ("modsource:");
    }

    void itemDragEnter (const SourceDetails&) override { setDropHover (true); }
    void itemDragExit (const SourceDetails&) override { setDropHover (false); }

    void itemDropped (const SourceDetails& details) override
    {
        setDropHover (false);
        dropSource (details.description.toString().fromFirstOccurrenceOf ("modsource:", false, false).getIntValue());
    }

    // The drop itself; true when it added a route. Public for the tests.
    bool dropSource (int source)
    {
        if (source <= 0)
            return false;
        const auto destination = dropDestination();
        for (int slot = 0; slot < Mod::maxSlots; ++slot)
            if (const auto routing = processorRef.readModSlot (slot); (int) routing.source == source && routing.destination == destination)
                return false;
        processorRef.performEdit ("Add modulation", [this, source, destination] { processorRef.assignModSlot (source, destination, 0.35f); });
        return true;
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (! dropHover)
            return;
        const auto area = getLocalBounds().toFloat().reduced (1.5f);
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.fillRoundedRectangle (area, 6.0f);
        g.setColour (IlanaTheme::accent());
        g.drawRoundedRectangle (area, 6.0f, 2.0f);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        g.drawText (onlyFilter == 1 ? "DROP ON FILTER 2 CUTOFF" : "DROP ON CUTOFF", area.reduced (10.0f, 8.0f).toNearestInt(), juce::Justification::topLeft);
    }

    void paint (juce::Graphics& g) override
    {
        IlanaAnim::countPaint ("filter");
        const PaintCache knobsReadOnce (*this);
        // Smoothing and decay steps (tuned at 30 Hz) since the last paint,
        // however long ago that was.
        {
            const auto now = juce::Time::getMillisecondCounterHiRes();
            paintTicks = lastPaintMs > 0.0 ? (float) juce::jlimit (0.0, 300.0, (now - lastPaintMs) * 0.03) : 1.0f;
            lastPaintMs = now;
        }

        const auto bounds = getLocalBounds().toFloat();

        g.setOpacity (juce::jlimit (0.0f, 1.0f, appear));
        g.addTransform (juce::AffineTransform::translation (0.0f, (1.0f - juce::jlimit (0.0f, 1.0f, appear)) * 10.0f));

        IlanaTheme::paintWell (g, *this, bounds, 6.0f);

        const auto plot = plotBounds();

        // A graph this size carries a full grid: every 1-2-5 step of the
        // frequency axis named, the dB steps labelled (N16-4); the small
        // ones (PLAY's) keep the three decades.
        const auto big = ! isCompact();

        if (big)
        {
            g.setColour (juce::Colours::white.withAlpha (0.035f));
            for (const auto frequency : { 50.0, 200.0, 500.0, 2000.0, 5000.0 })
                g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withX (plot.getX() + (float) frequencyToX (frequency) * plot.getWidth()).withY (plot.getY()));
        }

        // A card that shows one filter (PLAY's) is the curve and its marker only: no grid, axis or spectrum.
        const auto bare = onlyFilter >= 0;

        if (! bare)
        {
        g.setColour (juce::Colours::white.withAlpha (0.07f));

        for (const auto frequency : { 100.0, 1000.0, 10000.0 })
        {
            const auto x = plot.getX() + (float) frequencyToX (frequency) * plot.getWidth();
            g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withX (x));
        }

        // The frequency axis, named as on the scope.
        g.setColour (big ? IlanaTheme::Ui::text3 : IlanaTheme::Ui::text3.withAlpha (0.6f));
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
        const std::vector<std::pair<double, const char*>> frequencyNames = big
            ? std::vector<std::pair<double, const char*>> { { 50.0, "50" }, { 100.0, "100" }, { 200.0, "200" }, { 500.0, "500" }, { 1000.0, "1k" },
                                                            { 2000.0, "2k" }, { 5000.0, "5k" }, { 10000.0, "10k" } }
            : std::vector<std::pair<double, const char*>> { { 100.0, "100" }, { 1000.0, "1k" }, { 10000.0, "10k" } };
        for (const auto& [frequency, name] : frequencyNames)
        {
            const auto x = plot.getX() + (float) frequencyToX (frequency) * plot.getWidth();
            g.drawText (name, juce::Rectangle<float> (x + 3.0f, (big ? bounds.getBottom() : plot.getBottom()) - 13.0f, 30.0f, 11.0f), juce::Justification::centredLeft);
        }
        if (big)
            g.drawText ("Hz", juce::Rectangle<float> (plot.getRight() - 26.0f, bounds.getBottom() - 13.0f, 26.0f, 11.0f), juce::Justification::centredRight);
        else if (onlyFilter < 0)
        {
            // PLAY's graph names the chain in its corner (mockup v4): F1 -> F2 in series, F1 + F2 in parallel.
            // (F1 alone has no chain to name: its tab is lit right above, 2026-12-23.)
            if (namesChain())
                g.drawText (readParam ("filters_parallel") > 0.5f ? juce::String ("F1 + F2") : juce::String::fromUTF8 ("F1 \xe2\x86\x92 F2"),
                            juce::Rectangle<float> (plot.getX() + 5.0f, plot.getY() + 2.0f, chainNameWidth, 11.0f), juce::Justification::centredLeft);
        }
        g.setColour (juce::Colours::white.withAlpha (0.07f));

        g.setColour (juce::Colours::white.withAlpha (0.05f));

        for (const auto db : { -36.0, -24.0, -12.0, 0.0, 12.0 })
        {
            if (! big && db != 0.0) // (a small graph: the 0 dB line alone)
                continue;
            const auto y = plot.getY() + (float) dbToY (db) * plot.getHeight();
            g.setColour (juce::Colours::white.withAlpha (db == 0.0 ? (big ? 0.1f : 0.07f) : 0.05f));
            g.fillRect (juce::Rectangle<float> (plot.getWidth(), 1.0f).withY (y));
        }

        drawSpectrum (g, plot);
        drawSweepBands (g, plot);
        }

        // The modulated response, faint, under the set one (UI review 4,
        // V23 and S4): the curve and markers you drag stay where the knobs
        // are, and modulation shows as a moving shadow.
        if ((shows (0) && isModulated (0)) || (shows (1) && isModulated (1)))
        {
            if (shows (1))
                drawCurve (g, plot, 1, filterColour (1), true);
            if (shows (0))
                drawCurve (g, plot, 0, filterColour (0), true);
        }

        if (shows (1) && ! filter2Replaced())
            drawCurve (g, plot, 1, filterColour (1), false);
        if (shows (0))
            drawCurve (g, plot, 0, filterColour (0), false);

        // WEST's low-pass gate, dashed, where it is open now (or fully
        // struck while nothing plays): UI review 6, I6-16. (Not in a card that shows one filter.)
        if (onlyFilter < 0 && readParam ("west_on") > 0.5f && juce::roundToInt (readParam ("west_mode")) != 2)
            drawWestCurve (g, plot);

        const auto markers = markerCentres (plot);
        // (A card of one filter, PLAY's, shows its markers only under the pointer.)
        const auto showMarkers = onlyFilter < 0 || isMouseOver() || isMouseButtonDown();

        for (int filterIndex = 1; filterIndex >= 0; --filterIndex)
            if (big && showMarkers && shows (filterIndex) && isModulated (filterIndex) && ! (filterIndex == 1 && filter2Replaced()))
                drawModMarker (g, plot, filterIndex, markers[(size_t) filterIndex], filterColour (filterIndex));

        // (A small graph: a Filter 2 that passes everything has no marker until the mouse is over it.)
        if (showMarkers && shows (1) && ! filter2Replaced() && (big || isMouseOver() || isMouseButtonDown() || ! isPassThrough (processorRef, 1)))
            drawMarker (g, plot, markers[1], 1, filterColour (1));
        if (showMarkers && shows (0))
            drawMarker (g, plot, markers[0], 0, filterColour (0));

        readoutBoxDrawn = {};
        if (big)
            for (int filterIndex = 1; filterIndex >= 0; --filterIndex)
                if (! (filterIndex == 1 && filter2Replaced()))
                    drawReadout (g, plot, markers[(size_t) filterIndex], filterIndex);

        // The dB scale, on small plates over the curves so a curve never runs through a number.
        if (big)
        {
            const auto tiny = IlanaTheme::font (IlanaTheme::TextSize::tiny);
            g.setFont (tiny);
            for (const auto db : { -36.0, -24.0, -12.0, 0.0, 12.0 })
            {
                const auto y = plot.getY() + (float) dbToY (db) * plot.getHeight();
                const auto text = (db > 0.0 ? "+" : "") + juce::String ((int) db) + (db == 0.0 ? " dB" : "");
                const auto width = juce::GlyphArrangement::getStringWidth (tiny, text) + 1.0f;
                g.setColour (IlanaTheme::Ui::well.withAlpha (0.82f));
                g.fillRoundedRectangle (juce::Rectangle<float> (plot.getX() + 1.0f, y - 12.0f, width + 4.0f, 11.0f), 2.0f);
                g.setColour (IlanaTheme::Ui::text3);
                g.drawText (text, juce::Rectangle<float> (plot.getX() + 3.0f, y - 12.0f, 40.0f, 11.0f), juce::Justification::centredLeft);
            }
        }

        if (voiceOff && onlyFilter < 0)
            drawVoiceOff (g, bounds);

        IlanaTheme::paintGlassOverlay (g, bounds, 6.0f);
    }

    // Where the two set-value markers are drawn (and grabbed): inside the
    // plot, and fanned apart when they would overlap (both at 20 kHz on
    // Init). Component coordinates; the UI test reads them.
    std::array<juce::Point<float>, 2> getMarkerCentres() const { return markerCentres (plotBounds()); }

    // The filter a click here drags: the nearest set marker, else the
    // nearest cutoff across, so a click anywhere picks a filter.
    int filterAt (juce::Point<float> position) const
    {
        if (onlyFilter >= 0)
            return onlyFilter;

        const auto markers = getMarkerCentres();
        auto best = -1;
        auto bestDistance = 1.0e9f;

        for (int filterIndex = 0; filterIndex < (filter2Replaced() ? 1 : 2); ++filterIndex)
        {
            const auto marker = markers[(size_t) filterIndex];
            const auto distance = marker.getDistanceFrom (position) < 24.0f
                                      ? marker.getDistanceFrom (position)
                                      : 24.0f + std::abs (marker.x - position.x);

            if (distance < bestDistance - 0.5f)
            {
                bestDistance = distance;
                best = filterIndex;
            }
        }

        return best;
    }

    // A filter whose settings pass everything: its response stays within
    // 1.5 dB of flat up to 5 kHz (a Low Pass open at 20 kHz) and nothing
    // pulls its cutoff down (ENV AMT below 0, KEY TRK, a route). Its curve
    // and card are dimmed, as an off module's would be (UI review 8, V8-39).
    // `idleMacrosIgnored`: a route from a macro that sits at 0 now pulls nothing
    // (PLAY's DX7 note, I14-3: the voices' DARKEN macro routes to Filter 1).
    static bool isPassThrough (const IlanaSynthAudioProcessor& p, int filterIndex, bool idleMacrosIgnored = false)
    {
        const juce::String prefix (filterIndex == 0 ? "f1" : "f2");
        const auto read = [&p, &prefix] (const char* suffix)
        {
            const auto* value = p.apvts.getRawParameterValue (prefix + suffix);
            return value != nullptr ? value->load() : 0.0f;
        };

        // Filter 2 switched off passes everything, whatever its settings.
        if (filterIndex == 1)
            if (const auto* on = p.apvts.getRawParameterValue ("f2_on"); on != nullptr && on->load() < 0.5f)
                return true;

        if (read ("_env") < -0.001f || std::abs (read ("_keytrack")) > 0.001f || std::abs (read ("_fm")) > 0.001f)
            return false;

        // Disperser is an all-pass chain: flat to look at, but it smears the
        // phase it is there for (it read as an open filter, "FILTER OFF").
        if ((int) read ("_type") == FilterType::Disperser)
            return false;

        // A route into the cutoff, or into RESO, MORPH or ENV AMT (which
        // can bend an open curve), shapes the sound.
        using D = Mod::Destination;
        const auto first = filterIndex == 0;
        const int shaping[] { (int) (first ? D::Filter1Cutoff : D::Filter2Cutoff), (int) (first ? D::Filter1Reso : D::Filter2Reso),
                              (int) (first ? D::Filter1Morph : D::Filter2Morph), (int) (first ? D::Filter1Env : D::Filter2Env) };
        for (int slot = 0; slot < Mod::maxSlots; ++slot)
        {
            const auto routing = p.readModSlot (slot);
            if (std::find (std::begin (shaping), std::end (shaping), routing.destination) != std::end (shaping)
                && routing.source != Mod::Source::None && std::abs (routing.depth) > 1.0e-4f)
            {
                const auto macro = Mod::macroIndexFor (routing.source);
                const auto* macroValue = macro >= 0 ? p.apvts.getRawParameterValue ("macro" + juce::String (macro + 1)) : nullptr;
                if (! (idleMacrosIgnored && macroValue != nullptr && macroValue->load() < 0.001f))
                    return false;
            }
        }

        const auto cutoff = (double) juce::jlimit (20.0f, 20000.0f, read ("_cutoff"));
        const auto type = (int) read ("_type");
        for (int i = 0; i <= 24; ++i)
        {
            const auto frequency = 20.0 * std::pow (250.0, i / 24.0);
            const auto h = FilterType::response (type, read ("_slope") > 0.5f, (double) read ("_reso"),
                                                 std::complex<double> (0.0, frequency / cutoff),
                                                 juce::jlimit (0.0, 1.0, (double) read ("_morph")), cutoff);
            if (std::abs (20.0 * std::log10 (juce::jmax (1.0e-6, std::abs (h)))) > 1.5)
                return false;
        }
        // Above 5 kHz too, at a looser 3 dB: a low pass at 8 kHz was flat to
        // 5 kHz, counted as open, and Filter 2's switch could not turn it on.
        for (const auto frequency : { 8000.0, 12000.0 })
        {
            const auto h = FilterType::response (type, read ("_slope") > 0.5f, (double) read ("_reso"),
                                                 std::complex<double> (0.0, frequency / cutoff),
                                                 juce::jlimit (0.0, 1.0, (double) read ("_morph")), cutoff);
            if (std::abs (20.0 * std::log10 (juce::jmax (1.0e-6, std::abs (h)))) > 3.0)
                return false;
        }
        return true;
    }

    // The ring of a modulated cutoff, where it is drawn now (or nothing),
    // for the tooltip and the UI test.
    std::optional<juce::Point<float>> getModRingCentre (int filterIndex) const
    {
        const auto plot = plotBounds();
        if (! isModulated (filterIndex))
            return {};
        const auto set = markerCentres (plot)[(size_t) filterIndex];
        const auto live = modRingCentre (plot, filterIndex, set);
        if (live.getDistanceFrom (set) < 2.0f)
            return {};
        return live;
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        // The hollow ring is named where it is (UI review 6, S6-21).
        juce::String tip = defaultTip();
        for (int filterIndex = 0; filterIndex < 2; ++filterIndex)
            if (const auto ring = getModRingCentre (filterIndex); ring.has_value() && ring->getDistanceFrom (event.position) < markerSize)
                tip = "Filter " + juce::String (filterIndex + 1) + "'s cutoff as modulated right now (the ring follows the "
                      "modulation; the solid marker " + juce::String (filterIndex + 1) + " is where its knob is set).";
        setTooltip (tip);
    }

private:
    static constexpr float markerSize = 10.0f;
    // Markers stay this far inside the plot's edges (S6-21).
    static constexpr float markerInset = 14.0f;

    static juce::String defaultTip()
    {
        return "Drag across the graph to set the nearest filter's cutoff, up or down for its resonance. "
               "Each numbered marker sits on its filter's response at the cutoff; a faint curve and a hollow ring (tied "
               "to its marker) show the cutoff as modulated now. A dashed curve is WEST's low-pass gate.";
    }

    static juce::Colour filterColour (int filterIndex) { return FilterColours::filter (filterIndex); }

    // WEST in Filter 2's place: Filter 2 isn't in the path.
    // (Not while the ROUTING cables decide: there WEST is its own stage.)
    bool filter2Replaced() const
    {
        return readParam ("west_on") > 0.5f && juce::roundToInt (readParam ("west_pos")) == 1 && readParam ("route_cables") < 0.5f;
    }

    // A small graph (PLAY's) plots edge to edge, its frequency names faint inside the plot.
    bool isCompact() const { return getHeight() < 150 || getWidth() < 400; }
    juce::Rectangle<float> plotBounds() const { return getLocalBounds().toFloat().reduced (isCompact() ? 0.0f : 10.0f, isCompact() ? 3.0f : 12.0f); } // (PLAY's runs to the card's edges)

    // A filter's own level at its cutoff: the response's peak within a
    // quarter octave of it (a notch's or a comb's dip at the exact cutoff
    // would put the marker on the floor), in the plot's dB.
    float markerDb (int filterIndex, bool withMod) const
    {
        const auto cutoff = cutoffOf (filterIndex, withMod);
        auto peak = -1.0e9;
        for (int i = -4; i <= 4; ++i)
            peak = juce::jmax (peak, 20.0 * std::log10 (juce::jmax (1.0e-6, std::abs (response (filterIndex, cutoff * std::exp2 (0.0625 * i), withMod)))));
        return (float) peak;
    }

    // A marker's place before it is kept inside the plot: x at the cutoff
    // (as set, or with the live modulation), y on the filter's own response
    // there (UI review 6, V6-18 / S6-21: a filter open at 20 kHz sits high
    // on the right, not in the corner).
    juce::Point<float> rawMarker (juce::Rectangle<float> plot, int filterIndex, bool withMod) const
    {
        return { plot.getX() + (float) frequencyToX (cutoffOf (filterIndex, withMod)) * plot.getWidth(),
                 plot.getY() + (float) dbToY (markerDb (filterIndex, withMod)) * plot.getHeight() };
    }

    std::array<juce::Point<float>, 2> markerCentres (juce::Rectangle<float> plot) const
    {
        const auto inside = plot.reduced (markerSize * 0.5f + markerInset);
        std::array<juce::Point<float>, 2> centres;

        for (int filterIndex = 0; filterIndex < 2; ++filterIndex)
        {
            const auto raw = rawMarker (plot, filterIndex, false);
            centres[(size_t) filterIndex] = { juce::jlimit (inside.getX(), inside.getRight(), raw.x),
                                              juce::jlimit (inside.getY(), inside.getBottom(), raw.y) };
        }

        // Overlapping markers fan apart up and down, each kept on its own
        // cutoff's line (filter 1 above when they are level), the pair kept
        // inside the plot: side by side they still read as one blob at
        // 20 kHz (V7-18, UI review 8, V8-9).
        auto& a = centres[0];
        auto& b = centres[1];
        const auto gap = markerSize + 8.0f;

        if (std::abs (a.x - b.x) < gap && std::abs (a.y - b.y) < gap && ! filter2Replaced() && inside.getHeight() < gap * 1.5f)
        {
            // (A graph too short to stack them, PLAY's: side by side, with a
            // clear gap.)
            const auto wide = markerSize + 24.0f;
            const auto firstLeft = cutoffOf (0, false) <= cutoffOf (1, false);
            const auto middle = juce::jlimit (inside.getX() + wide * 0.5f, inside.getRight() - wide * 0.5f, (a.x + b.x) * 0.5f);
            a.x = middle + (firstLeft ? -wide : wide) * 0.5f;
            b.x = middle + (firstLeft ? wide : -wide) * 0.5f;
        }
        else if (std::abs (a.x - b.x) < gap && std::abs (a.y - b.y) < gap && ! filter2Replaced())
        {
            const auto firstAbove = a.y <= b.y + 0.5f;
            const auto middle = juce::jlimit (inside.getY() + gap * 0.5f, inside.getBottom() - gap * 0.5f, (a.y + b.y) * 0.5f);
            a.y = middle + (firstAbove ? -gap : gap) * 0.5f;
            b.y = middle + (firstAbove ? gap : -gap) * 0.5f;
        }

        return centres;
    }

    bool isModulated (int filterIndex) const
    {
        return std::abs (cutoffOf (filterIndex, true) / cutoffOf (filterIndex, false) - 1.0) > 0.005
               || std::abs (resonanceOf (filterIndex, true) - resonanceOf (filterIndex, false)) > 0.002
               || std::abs (processorRef.getModDisplay (filterIndex == 0 ? Mod::Destination::Filter1Morph
                                                                         : Mod::Destination::Filter2Morph)) > 0.002f;
    }

    void timerCallback() override
    {
        appear = juce::jmin (1.0f, appear + 0.12f * frameTicks());

        const auto falling = decaying() && juce::Time::getMillisecondCounterHiRes() - lastLiveMs < 4000.0;

        const auto live = processorRef.getActiveVoiceCount() > 0 || processorRef.getOutputPeak() > 1.0e-5f;

        if (live)
            lastLiveMs = juce::Time::getMillisecondCounterHiRes();

        const auto sweeping = IlanaAnim::showing (*this) && updateSweepBands();

        // While sound plays, every frame: the spectrum under the curve
        // slides between audio blocks (copyScopeDataSmooth) instead of
        // stepping at the host's block rate (ilana, 2026-11-14).
        if (IlanaAnim::showing (*this) && ((live && blocksArriving.check (processorRef.getUiEpoch())) || appear < 1.0f || falling || sweeping || changeGate.check (processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this)
                                                                                                                                                                          ^ IlanaAnim::phaseSignature ((float) resonanceOf (0, true), 21) ^ IlanaAnim::phaseSignature ((float) resonanceOf (1, true), 22))))
            repaint();
    }

    // The stretch of the frequency axis each modulated cutoff has swept lately
    // (as 0..1 along the axis): it grows with the swing and closes in slowly
    // while the swing narrows; a filter with no modulation has none. True
    // while any band is open, so a patch without modulation costs nothing.
    bool updateSweepBands()
    {
        auto moving = false;
        for (int i = 0; i < 2; ++i)
        {
            const auto current = frequencyToX (cutoffOf (i, true));
            auto& lo = sweepLo[(size_t) i];
            auto& hi = sweepHi[(size_t) i];

            // (A cutoff moved by hand, not modulated, leaves no band.)
            if (! sweepSeen[(size_t) i] || ! isModulated (i))
            {
                lo = hi = current;
                sweepSeen[(size_t) i] = true;
                continue;
            }

            const auto before = hi - lo;
            lo = juce::jmin (current, lo + (current - lo) * 0.03 * (double) frameTicks());
            hi = juce::jmax (current, hi + (current - hi) * 0.03 * (double) frameTicks());
            if (hi - lo < 0.002)
                lo = hi = current;

            moving = moving || hi - lo > 0.0 || before > 0.0;
        }
        return moving;
    }

    // A faint column behind the curves for each modulated filter.
    void drawSweepBands (juce::Graphics& g, juce::Rectangle<float> plot) const
    {
        for (int i = 1; i >= 0; --i)
        {
            if (i == 1 && filter2Replaced())
                continue;

            const auto lo = sweepLo[(size_t) i], hi = sweepHi[(size_t) i];
            if (hi - lo < 0.012)
                continue;

            const auto x0 = plot.getX() + (float) lo * plot.getWidth();
            const auto x1 = plot.getX() + (float) hi * plot.getWidth();
            g.setColour (filterColour (i).withAlpha (0.07f));
            g.fillRect (juce::Rectangle<float> (x0, plot.getY(), x1 - x0, plot.getHeight()));
            g.setColour (filterColour (i).withAlpha (0.16f));
            g.fillRect (juce::Rectangle<float> (x0, plot.getY(), 1.0f, plot.getHeight()));
            g.fillRect (juce::Rectangle<float> (x1 - 1.0f, plot.getY(), 1.0f, plot.getHeight()));
        }
    }

    static double frequencyToX (double frequency)
    {
        return std::log (frequency / 20.0) / std::log (1000.0);
    }

    static double xToFrequency (double proportion)
    {
        return 20.0 * std::pow (1000.0, proportion);
    }

    // +24 to -48 dB; a small graph shows +18 to -30 so its slopes read steeper.
    double dbToY (double db) const
    {
        return isCompact() ? juce::jlimit (0.0, 1.0, (18.0 - db) / 48.0)
                           : juce::jlimit (0.0, 1.0, (24.0 - db) / 72.0);
    }

    // A parameter as the hand has it: while this graph drags a filter, the
    // values it set; while a knob of it is held, the knob's value; else the
    // parameter. (A VST3 host - Live - echoes each edit back a block late and
    // the parameter steps back a frame for a moment; drawn from it, the curve
    // stuttered while the knob moved smoothly. Vital's graph reads its
    // sliders the same way.)
    float readParam (const char* id) const
    {
        if (isMouseButtonDown() || juce::Time::getMillisecondCounterHiRes() - dragReleasedMs < HeldSliderAttachment::holdMs)
            for (const auto& [dragId, value] : dragValues)
                if (std::strcmp (dragId, id) == 0)
                    return value;

        if (auto* parameter = processorRef.apvts.getParameter (id))
            if (const auto held = HeldSliderAttachment::heldValue (*parameter))
                return *held;

        if (const auto* value = processorRef.apvts.getRawParameterValue (id))
            return value->load();

        return 0.0f;
    }

    // The cutoff as set, or as the newest note hears it: its routes, and
    // while notes sound the ENV AMT sweep (with its velocity scaling) and KEY
    // TRACK, as Voice::updateFilterCoefficients adds them (the faint curve
    // only followed routes; a filter-envelope pluck never moved it).
    double cutoffOf (int filterIndex, bool withMod) const
    {
        using D = Mod::Destination;
        const auto first = filterIndex == 0;
        const auto base = (double) readParam (first ? "f1_cutoff" : "f2_cutoff");

        if (! withMod)
            return juce::jlimit (20.0, 20000.0, base);

        auto octaves = (double) processorRef.getModDisplay (first ? D::Filter1Cutoff : D::Filter2Cutoff) * (double) Mod::Range::cutoffOctaves;

        if (processorRef.getActiveVoiceCount() > 0)
        {
            const auto velocity = processorRef.getMonitorVelocity();
            const auto velocityScale = [velocity] (float amount) { return 1.0f - amount + amount * velocity; };
            auto envScale = velocityScale (readParam ("filter_velocity"));

            if (! first)
                envScale *= velocityScale (readParam ("f2e_velocity"));

            const auto envAmount = (double) readParam (first ? "f1_env" : "f2_env")
                                   + (double) processorRef.getModDisplay (first ? D::Filter1Env : D::Filter2Env) * (double) Mod::Range::filterEnvOctaves;
            const auto envelope = (double) (first ? processorRef.getEnvMonitorFilter() : processorRef.getEnvMonitorFilter2());
            octaves += envAmount * envelope * (double) envScale
                       + (double) readParam (first ? "f1_keytrack" : "f2_keytrack") * (double) processorRef.getMonitorKeyTrackOctaves();
        }

        return juce::jlimit (20.0, 20000.0, base * std::exp2 (octaves));
    }

    // RESONANCE as set, or with its routes.
    double resonanceOf (int filterIndex, bool withMod) const
    {
        const auto first = filterIndex == 0;
        const auto reso = (double) readParam (first ? "f1_reso" : "f2_reso");
        return withMod ? juce::jlimit (0.0, 1.0, reso + (double) processorRef.getModDisplay (first ? Mod::Destination::Filter1Reso
                                                                                                    : Mod::Destination::Filter2Reso))
                       : reso;
    }

    // The two filters side by side, as the voice mixes them (BALANCE fades
    // one out; WEST in Filter 2's place takes its share and is drawn apart).
    std::complex<double> parallelSum (double frequency, bool withMod) const
    {
        const auto [balance, replaced] = parallelSettings();
        const auto gain1 = juce::jmin (1.0, 1.0 - balance);
        const auto gain2 = juce::jmin (1.0, 1.0 + balance);
        const auto second = replaced ? std::complex<double>() : response (1, frequency, withMod) * gain2;
        return (response (0, frequency, withMod) * gain1 + second) * 0.7071;
    }

    // What one filter's response reads: its knobs (and their routes, withMod). The curves ask for hundreds of
    // frequencies a frame; reading the knobs (a parameter lookup each) for every one made the graph PLAY's
    // costliest paint (2.7 ms a frame on ilana's PC, 2026-12-10), so a paint reads them once (stageCache).
    struct Stage
    {
        double cutoff = 1000.0, reso = 0.0, morph = 0.0;
        int type = 0;
        bool slope24 = false;
    };

    Stage readStage (int filterIndex, bool withMod) const
    {
        Stage stage;
        stage.cutoff = cutoffOf (filterIndex, withMod);
        stage.reso = resonanceOf (filterIndex, withMod);
        stage.type = (int) readParam (filterIndex == 0 ? "f1_type" : "f2_type");
        stage.slope24 = readParam (filterIndex == 0 ? "f1_slope" : "f2_slope") > 0.5f;
        stage.morph = juce::jlimit (0.0, 1.0, (double) readParam (filterIndex == 0 ? "f1_morph" : "f2_morph")
                                                  + (withMod ? (double) processorRef.getModDisplay (filterIndex == 0 ? Mod::Destination::Filter1Morph
                                                                                                                     : Mod::Destination::Filter2Morph)
                                                             : 0.0));
        return stage;
    }

    Stage stageOf (int filterIndex, bool withMod) const
    {
        if (! paintCaching)
            return readStage (filterIndex, withMod);
        auto& slot = stageCache[(size_t) (filterIndex * 2 + (withMod ? 1 : 0))];
        if (! slot.has_value())
            slot = readStage (filterIndex, withMod);
        return *slot;
    }

    std::pair<double, bool> parallelSettings() const
    {
        if (paintCaching && parallelCache.has_value())
            return *parallelCache;
        const std::pair<double, bool> settings { (double) readParam ("filter_balance"), filter2Replaced() };
        if (paintCaching)
            parallelCache = settings;
        return settings;
    }

    // While a paint runs: the knobs read once (they can't change mid-paint).
    struct PaintCache
    {
        explicit PaintCache (const FilterDisplay& d) : display (d) { display.paintCaching = true; }
        ~PaintCache()
        {
            display.paintCaching = false;
            for (auto& slot : display.stageCache)
                slot.reset();
            display.parallelCache.reset();
        }
        const FilterDisplay& display;
    };
    mutable bool paintCaching = false;
    mutable std::array<std::optional<Stage>, 4> stageCache;
    mutable std::optional<std::pair<double, bool>> parallelCache;

    std::complex<double> response (int filterIndex, double frequency, bool withMod) const
    {
        const auto stage = stageOf (filterIndex, withMod);
        return FilterType::response (stage.type, stage.slope24, stage.reso, std::complex<double> (0.0, frequency / stage.cutoff),
                                     stage.morph, stage.cutoff);
    }

    // WEST's gate: the vactrol's 2-pole low-pass (dsp/WestCoast.h) at the
    // live conductance, or fully open while nothing plays.
    void drawWestCurve (juce::Graphics& g, juce::Rectangle<float> plot)
    {
        const auto& t = WestCoastTuning::get();
        const auto live = juce::jlimit (0.0f, 1.0f, processorRef.getWestGateLevel());
        const auto c = (double) (processorRef.getActiveVoiceCount() > 0 ? live : 1.0f);
        const auto cutoff = (double) t.closedHz * std::pow ((double) t.openHz / (double) t.closedHz, std::pow (c, (double) t.cutoffCurve));
        const auto damping = 2.0 * (1.0 - 0.9 * (double) juce::jlimit (0.0f, 1.0f, readParam ("west_res"))) * 0.7071;
        const auto width = juce::jmax (2, (int) plot.getWidth());
        juce::Path path;
        for (int x = 0; x < width; x += 2)
        {
            const std::complex<double> s (0.0, xToFrequency ((double) x / (double) (width - 1)) / cutoff);
            const auto h = 1.0 / (s * s + damping * s + 1.0);
            const auto y = plot.getY() + (float) dbToY (20.0 * std::log10 (juce::jmax (1.0e-6, std::abs (h)))) * plot.getHeight();
            if (x == 0)
                path.startNewSubPath (plot.getX() + (float) x, y);
            else
                path.lineTo (plot.getX() + (float) x, y);
        }
        juce::Path dashed;
        const float dashes[] { 5.0f, 4.0f };
        juce::PathStrokeType (1.4f).createDashedStroke (dashed, path, dashes, 2);
        g.setColour (FilterColours::west().withAlpha (0.85f));
        g.fillPath (dashed);

        // Named at its knee.
        const auto kneeX = plot.getX() + (float) frequencyToX (juce::jlimit (40.0, 12000.0, cutoff)) * plot.getWidth();
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
        // (Left of the knee, or right of it where it would stand on the chain's name in the corner.)
        const auto toRight = kneeX - 44.0f < plot.getX() + (namesChain() ? 5.0f + chainNameWidth : 2.0f);
        g.drawText ("WEST", juce::Rectangle<float> (toRight ? kneeX + 6.0f : kneeX - 44.0f, plot.getY() + (float) dbToY (0.0) * plot.getHeight() - 15.0f, 40.0f, 12.0f),
                    toRight ? juce::Justification::centredLeft : juce::Justification::centredRight);
    }

    // Both filters play: PLAY's graph names how they are wired.
    bool namesChain() const { return onlyFilter < 0 && isCompact() && ! isPassThrough (processorRef, 1) && ! filter2Replaced(); }
    static constexpr float chainNameWidth = 44.0f;

    // The response as set (solid, glowing), or with the modulation (faint).
    void drawCurve (juce::Graphics& g, juce::Rectangle<float> plot, int filterIndex, juce::Colour colour, bool withMod)
    {
        const auto width = juce::jmax (2, (int) plot.getWidth());
        const auto parallel = readParam ("filters_parallel") > 0.5f;

        juce::Path path;
        path.preallocateSpace (width * 3 + 3);

        for (int x = 0; x < width; ++x)
        {
            const auto frequency = xToFrequency ((double) x / (double) (width - 1));

            auto h = response (filterIndex, frequency, withMod);

            if (parallel)
            {
                h = parallelSum (frequency, withMod);
            }
            else if (filterIndex == 1)
            {
                h = response (0, frequency, withMod) * response (1, frequency, withMod);
            }

            const auto db = 20.0 * std::log10 (juce::jmax (1.0e-6, std::abs (h)));
            const auto y = plot.getY() + (float) dbToY (db) * plot.getHeight();
            const auto px = plot.getX() + (float) x;

            if (x == 0)
                path.startNewSubPath (px, y);
            else
                path.lineTo (px, y);
        }

        if (withMod)
        {
            // The modulated shadow: the same round-capped trace, thinner and faint; dashed in a small graph.
            if (isCompact())
            {
                juce::Path dashed;
                const float dashes[] { 3.0f, 4.0f };
                juce::PathStrokeType (1.3f).createDashedStroke (dashed, path, dashes, 2);
                g.setColour (colour.withAlpha (parallel ? 0.35f : 0.5f));
                g.fillPath (dashed);
                return;
            }
            IlanaTrace::paintTrace (g, path, colour.withAlpha (parallel ? 0.22f : 0.3f), 1.2f);
            return;
        }

        // A filter that passes everything draws quietly (V8-39). The look is
        // the oscillator, LFO and envelope displays' (DisplayStyle.h): one
        // 1.6 px round trace and a soft fill under the filter that ends the
        // chain (F1 alone, or both in series); parallel is thinner so the
        // two read as a pair.
        const auto open = (isPassThrough (processorRef, filterIndex) ? 0.45f : 1.0f) * (voiceOff ? 0.5f : 1.0f);

        if (! parallel && filterIndex == 0)
            IlanaTrace::paintArea (g, path, colour.withAlpha (open), plot.getBottom(), plot.getX(), plot.getRight());

        IlanaTrace::paintTrace (g, path, colour.withAlpha (open * (parallel ? 0.7f : 1.0f)), parallel ? 1.2f : IlanaTrace::width);
    }

    void drawSpectrum (juce::Graphics& g, juce::Rectangle<float> plot)
    {
        processorRef.copyScopeDataSmooth (scopeL.data(), scopeR.data(), fftSize);
        const auto sampleRate = juce::jmax (8000.0, processorRef.getCurrentSampleRate());

        for (int i = 0; i < fftSize; ++i)
            windowBuffer[(size_t) i] = (scopeL[(size_t) i] + scopeR[(size_t) i]) * 0.5f;

        juce::dsp::WindowingFunction<float> window ((size_t) fftSize,
                                                    juce::dsp::WindowingFunction<float>::hann, true);
        window.multiplyWithWindowingTable (windowBuffer.data(), (size_t) fftSize);

        for (int i = 0; i < fftSize; ++i)
            fftInput[(size_t) i] = { windowBuffer[(size_t) i], 0.0f };

        fft.perform (fftInput.data(), fftOutput.data(), false);

        const auto width = juce::jmax (2, (int) plot.getWidth());

        if ((int) spectrumSmoothed.size() != width)
            spectrumSmoothed.assign ((size_t) width, 0.0f);

        juce::Path path;
        path.startNewSubPath (plot.getX(), plot.getBottom());

        std::vector<float> buckets ((size_t) width, 0.0f);
        auto peakNormalized = 0.0f;

        for (int x = 0; x < width; ++x)
        {
            const auto frequencyLow = 20.0 * std::pow (1000.0, (double) x / (double) width);
            const auto frequencyHigh = 20.0 * std::pow (1000.0, (double) (x + 1) / (double) width);
            const auto binLow = juce::jlimit (1, fftSize / 2 - 1, (int) (frequencyLow * (double) fftSize / sampleRate));
            const auto binHigh = juce::jlimit (1, fftSize / 2 - 1, (int) (frequencyHigh * (double) fftSize / sampleRate));

            auto magnitude = 0.0f;

            for (int bin = binLow; bin <= binHigh; ++bin)
                magnitude = juce::jmax (magnitude, std::abs (fftOutput[(size_t) bin]));

            // (Low down a bin is many pixels wide: run between its neighbours, not in steps.)
            if (binHigh <= binLow + 1)
            {
                const auto place = juce::jlimit (1.0, (double) (fftSize / 2 - 2), frequencyLow * (double) fftSize / sampleRate);
                const auto part = (float) (place - std::floor (place));
                magnitude = std::abs (fftOutput[(size_t) place]) * (1.0f - part) + std::abs (fftOutput[(size_t) place + 1]) * part;
            }

            const auto normalized = magnitude / (float) fftSize * 4.0f;
            buckets[(size_t) x] = normalized;
            peakNormalized = juce::jmax (peakNormalized, normalized);
        }

        if (peakNormalized > 0.01f)
        {
            const auto targetGain = juce::jlimit (0.25f, 8.0f, 0.9f / peakNormalized);
            spectrumGain = IlanaAnim::approach (spectrumGain, targetGain, 0.12f, paintTicks);
        }

        for (int x = 0; x < width; ++x)
        {
            const auto db = juce::Decibels::gainToDecibels (buckets[(size_t) x] * spectrumGain, -80.0f);
            const auto target = juce::jlimit (0.0f, 0.42f, (db + 80.0f) / 84.0f * 0.42f);

            spectrumSmoothed[(size_t) x] = IlanaAnim::approach (spectrumSmoothed[(size_t) x], target, 0.4f, paintTicks);
            path.lineTo (plot.getX() + (float) x, plot.getBottom() - spectrumSmoothed[(size_t) x] * plot.getHeight());
        }

        path.lineTo (plot.getRight(), plot.getBottom());
        path.closeSubPath();

        g.setColour (juce::Colours::white.withAlpha (0.09f));
        g.fillPath (path);
    }

    mutable juce::Rectangle<float> readoutBoxDrawn; // the tag drawn first this paint
    // "F1  3.2 kHz  ·  RESO 35%" beside a marker: its cutoff and resonance in
    // numbers, on the side with room.
    void drawReadout (juce::Graphics& g, juce::Rectangle<float> plot, juce::Point<float> centre, int filterIndex) const
    {
        const auto cutoff = readParam (filterIndex == 0 ? "f1_cutoff" : "f2_cutoff");
        const auto reso = readParam (filterIndex == 0 ? "f1_reso" : "f2_reso");
        const auto hz = cutoff >= 1000.0f ? juce::String (cutoff / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (cutoff)) + " Hz";
        const auto text = "F" + juce::String (filterIndex + 1) + "  " + hz + juce::String (juce::CharPointer_UTF8 ("  \xc2\xb7  RESO ")) + juce::String (juce::roundToInt (reso * 100.0f)) + "%";
        const auto font = IlanaTheme::font (IlanaTheme::TextSize::tiny, true);
        const auto width = (float) juce::GlyphArrangement::getStringWidthInt (font, text) + 12.0f;
        const auto fitsRight = centre.x + markerSize + 6.0f + width <= plot.getRight();
        // The side with room first, then the other; level with the marker, then
        // above it, then below: the first place no trace runs through (P-10).
        const auto parallel = readParam ("filters_parallel") > 0.5f;
        const auto traceY = [&] (int index, float px)
        {
            const auto frequency = xToFrequency ((double) juce::jlimit (0.0f, 1.0f, (px - plot.getX()) / plot.getWidth()));
            auto h = response (index, frequency, false);
            if (parallel)
                h = parallelSum (frequency, false);
            else if (index == 1)
                h = response (0, frequency, false) * response (1, frequency, false);
            return plot.getY() + (float) dbToY (20.0 * std::log10 (juce::jmax (1.0e-6, std::abs (h)))) * plot.getHeight();
        };
        const auto crossings = [&] (juce::Rectangle<float> candidate)
        {
            auto count = 0;
            for (auto px = candidate.getX(); px <= candidate.getRight(); px += 4.0f)
                for (int index = 0; index < (filter2Replaced() ? 1 : 2); ++index)
                    if (const auto y = traceY (index, px); y > candidate.getY() - 2.0f && y < candidate.getBottom() + 2.0f)
                        ++count;
            return count;
        };
        juce::Rectangle<float> box;
        auto fewest = 1 << 20;
        for (const auto lift : { 0.0f, -20.0f, 20.0f, -36.0f, 36.0f })
            for (const auto flip : { false, true })
            {
                const auto onLeft = fitsRight == flip;
                auto candidate = juce::Rectangle<float> (width, 15.0f).withCentre ({ onLeft ? centre.x - markerSize - 6.0f - width * 0.5f : centre.x + markerSize + 6.0f + width * 0.5f, centre.y + lift });
                candidate = candidate.withY (juce::jlimit (plot.getY() + 16.0f, plot.getBottom() - 30.0f, candidate.getY()));
                if (candidate.getX() < plot.getX() || candidate.getRight() > plot.getRight())
                    continue;
                // (Never over the other filter's tag: with both cutoffs near the
                // right edge the two used to print on top of each other, review 21.)
                if (const auto count = crossings (candidate) + (candidate.intersects (readoutBoxDrawn) ? 1000 : 0); count < fewest)
                {
                    fewest = count;
                    box = candidate;
                }
            }
        if (box.isEmpty())
        {
            const auto onLeft = ! fitsRight;
            box = juce::Rectangle<float> (width, 15.0f).withCentre ({ onLeft ? centre.x - markerSize - 6.0f - width * 0.5f : centre.x + markerSize + 6.0f + width * 0.5f, centre.y });
            box = box.withY (juce::jlimit (plot.getY() + 16.0f, plot.getBottom() - 30.0f, box.getY()));
        }
        readoutBoxDrawn = box;
        g.setColour (IlanaTheme::Ui::bg.withAlpha (0.72f));
        g.fillRoundedRectangle (box, 7.0f);
        g.setColour (filterColour (filterIndex).withAlpha (0.5f));
        g.drawRoundedRectangle (box.reduced (0.5f), 7.0f, 1.0f);
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (font);
        IlanaTheme::drawFitted (g, text, box.reduced (6.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1);
    }

    // "FILTER OFF · a DX7 voice has no filter": a plate over the dimmed curves.
    void drawVoiceOff (juce::Graphics& g, juce::Rectangle<float> bounds) const
    {
        g.setColour (IlanaTheme::Ui::bg.withAlpha (0.5f));
        g.fillRoundedRectangle (bounds, 6.0f);
        const auto plate = juce::Rectangle<float> (juce::jmin (bounds.getWidth() - 40.0f, 520.0f), juce::jmin (bounds.getHeight() - 8.0f, 58.0f)).withCentre (bounds.getCentre());
        g.setColour (IlanaTheme::Ui::panel.withAlpha (0.94f));
        g.fillRoundedRectangle (plate, 8.0f);
        g.setColour (IlanaTheme::Ui::line);
        g.drawRoundedRectangle (plate.reduced (0.5f), 8.0f, 1.0f);
        auto inner = plate.reduced (12.0f, 6.0f).toNearestInt();
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        IlanaTheme::drawFitted (g, juce::String ("FILTER OFF") + juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 ")) + "a DX7 voice has no filter",
                                inner.removeFromTop (inner.getHeight() / 2 + 2), juce::Justification::centred, 1);
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
        IlanaTheme::drawFitted (g, "Turn a CUTOFF down to bring one in.", inner, juce::Justification::centred, 1);
    }

    // The set value: a solid, numbered marker (the one you drag; its height
    // is the resonance), with a faint line at its cutoff to the curve's
    // corner.
    void drawMarker (juce::Graphics& g, juce::Rectangle<float> plot, juce::Point<float> centre, int filterIndex, juce::Colour colour) const
    {
        if (! isCompact())
        {
            g.setColour (colour.withAlpha (0.25f));
            g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withX (centre.x - 0.5f).withY (plot.getY()));
        }

        const auto dot = juce::Rectangle<float> (markerSize, markerSize).withCentre (centre);
        g.setColour (IlanaTheme::Ui::bg.withAlpha (0.8f));
        g.fillEllipse (dot.expanded (1.5f));
        g.setColour (colour);
        g.fillEllipse (dot);
        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
        g.drawText (juce::String (filterIndex + 1), dot, juce::Justification::centred);
    }

    // Where the modulation has the cutoff right now: a faint ring on the set
    // marker's line, tied to it by a thin stroke.
    juce::Point<float> modRingCentre (juce::Rectangle<float> plot, int filterIndex, juce::Point<float> setCentre) const
    {
        const auto inside = plot.reduced (markerSize * 0.5f + markerInset);
        return { juce::jlimit (inside.getX(), inside.getRight(), rawMarker (plot, filterIndex, true).x), setCentre.y };
    }

    void drawModMarker (juce::Graphics& g, juce::Rectangle<float> plot, int filterIndex, juce::Point<float> setCentre,
                        juce::Colour colour) const
    {
        const auto live = modRingCentre (plot, filterIndex, setCentre);

        if (live.getDistanceFrom (setCentre) < 2.0f)
            return;

        g.setColour (colour.withAlpha (0.35f));
        g.drawLine ({ setCentre, live }, 1.0f);
        g.setColour (colour.withAlpha (0.55f));
        g.drawEllipse (juce::Rectangle<float> (markerSize - 1.0f, markerSize - 1.0f).withCentre (live), 1.3f);
        // (No "MOD" word: it landed on the curve or a marker wherever the
        // modulation took it, V7-18 / S7-11. The ring's tooltip names it.)
    }

    // Drag anywhere on the graph: the nearest filter's marker follows the
    // mouse, left / right for the cutoff and up / down for the resonance,
    // as one gesture per parameter (so a host records one undo step and
    // automation writes a clean move).
    void mouseDown (const juce::MouseEvent& event) override
    {
        endGestures();
        dragValues.clear();
        draggingFilter = filterAt (event.position);
        dragOffset = {};
        dragStartY = event.position.y;
        dragStartReso = draggingFilter >= 0 ? readParam (draggingFilter == 0 ? "f1_reso" : "f2_reso") : 0.0f;

        if (draggingFilter >= 0)
        {
            // A grabbed marker moves on from where it is (one drawn inset at
            // the plot's edge, or fanned apart, doesn't jump on the click);
            // a click elsewhere brings the cutoff to the mouse.
            if (getMarkerCentres()[(size_t) draggingFilter].getDistanceFrom (event.position) < markerSize)
                dragOffset = rawMarker (plotBounds(), draggingFilter, false) - event.position;

            processorRef.beginEdit ("Filter " + juce::String (draggingFilter + 1) + " graph");
            beginGestures (draggingFilter);
            fineMouse = lastMouse = event.position;
            applyDrag (event.position);
        }
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (draggingFilter < 0)
            return;
        // Shift = fine (a fifth of the move), as on the knobs and mod rings (Fable U6).
        const auto delta = event.position - lastMouse;
        lastMouse = event.position;
        fineMouse += event.mods.isShiftDown() ? delta * 0.2f : delta;
        applyDrag (fineMouse);
    }

    juce::Point<float> fineMouse, lastMouse;

    void mouseUp (const juce::MouseEvent&) override
    {
        dragReleasedMs = juce::Time::getMillisecondCounterHiRes();
        endGestures();
        processorRef.endEdit();
    }

    void applyDrag (juce::Point<float> mouse)
    {
        const auto plot = plotBounds();
        const auto position = mouse + dragOffset;
        const auto proportion = (double) juce::jlimit (0.0f, 1.0f, (position.x - plot.getX()) / plot.getWidth());
        const auto frequency = juce::jlimit (20.0, 20000.0, xToFrequency (proportion));
        // The marker rides on the response, so up and down move the
        // resonance from where it was: the plot's height is the whole range.
        const auto reso = juce::jlimit (0.0f, 1.0f, dragStartReso + (dragStartY - mouse.y) / juce::jmax (40.0f, plot.getHeight() * 0.8f));

        setParameter (draggingFilter == 0 ? "f1_cutoff" : "f2_cutoff", (float) frequency);
        setParameter (draggingFilter == 0 ? "f1_reso" : "f2_reso", reso);
    }

    void beginGestures (int filterIndex)
    {
        for (const auto* id : { filterIndex == 0 ? "f1_cutoff" : "f2_cutoff", filterIndex == 0 ? "f1_reso" : "f2_reso" })
            if (auto* parameter = processorRef.apvts.getParameter (id))
            {
                parameter->beginChangeGesture();
                openGestures.push_back (parameter);
            }
    }

    void endGestures()
    {
        for (auto* parameter : openGestures)
            parameter->endChangeGesture();

        openGestures.clear();
    }

    void setParameter (const char* id, float plainValue)
    {
        if (auto* parameter = processorRef.apvts.getParameter (id))
        {
            const auto normalised = parameter->convertTo0to1 (plainValue);
            HandEdit::set (*parameter, normalised);
            // (What the drag set, as the curve draws it: the parameter's own snapping.)
            const auto shown = parameter->convertFrom0to1 (normalised);
            for (auto& [dragId, value] : dragValues)
                if (std::strcmp (dragId, id) == 0)
                {
                    value = shown;
                    return;
                }
            dragValues.push_back ({ id, shown });
        }
    }

    // The values this graph's drag has set ({id, plain}), drawn instead of the parameters while it drags.
    std::vector<std::pair<const char*, float>> dragValues;
    double dragReleasedMs = -1.0e9;

    std::vector<juce::RangedAudioParameter*> openGestures;

    IlanaSynthAudioProcessor& processorRef;
    int draggingFilter = -1;
    juce::Point<float> dragOffset; // a grabbed marker's set place minus the mouse
    float dragStartY = 0.0f, dragStartReso = 0.0f;
    float paintTicks = 1.0f; // smoothing steps (at 30 Hz) this paint stands for
    double lastPaintMs = 0.0, lastLiveMs = 0.0;

    // Something still falling (peaks, spectrum): keep painting until it rests.
    bool decaying() const
    {
        auto level = 0.0f;
        for (const auto v : spectrumSmoothed)
            level = juce::jmax (level, v);
        return level > 0.002f;
    }
    IlanaAnim::ChangeGate changeGate;
    IlanaAnim::BlocksArriving blocksArriving;
    float appear = 1.0f;
    double sweepLo[2] { 0.0, 0.0 }, sweepHi[2] { 0.0, 0.0 };
    bool sweepSeen[2] { false, false };
    bool voiceOff = false, dropHover = false;
    int onlyFilter = -1;
    void setDropHover (bool hover)
    {
        if (hover != dropHover)
        {
            dropHover = hover;
            repaint();
        }
    }
    bool shows (int filterIndex) const { return onlyFilter < 0 || onlyFilter == filterIndex; }

    static constexpr int fftSize = 2048;
    juce::dsp::FFT fft { 11 };
    std::vector<float> scopeL, scopeR, windowBuffer, spectrumSmoothed;
    std::vector<std::complex<float>> fftInput, fftOutput;
    float spectrumGain = 1.0f;
};
