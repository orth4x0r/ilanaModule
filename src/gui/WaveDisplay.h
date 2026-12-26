#pragma once

#include <juce_dsp/juce_dsp.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "../dsp/EpTuning.h"
#include "ConfirmOverlay.h"
#include "HeldSliderAttachment.h"
#include "../dsp/MultiSample.h"

#include <array>
#include <cmath>
#include <functional>
#include <vector>

#include "../PluginProcessor.h"
#include "../SamplePaths.h"
#include "../dsp/SampleFactory.h"
#include "../dsp/SampleRange.h"
#include "../dsp/Voice.h"
#include "IlanaLookAndFeel.h"
#include "ParamControls.h"
#include "AnimationUtils.h"
#include "DisplayStyle.h"
#include "TableBrowser.h"
#include "PhysicalView.h"
#include "SamplePortability.h"

// Roadmap step 42: the editor sets this to open the sample browser for an
// oscillator (given how to load a chosen file into it); empty without an editor.
inline std::function<void (int, std::function<bool (const juce::File&)>)>& sampleBrowserHook()
{
    static std::function<void (int, std::function<bool (const juce::File&)>)> hook;
    return hook;
}

class WaveDisplay : public juce::Component,
                    public juce::SettableTooltipClient,
                    public juce::FileDragAndDropTarget,
                    public juce::DragAndDropTarget,
                    private IlanaAnim::FrameTimer
{
public:
    IlanaAnim::MorphSource shapeMorph { *this }; // (its old shape fades out over a new one: preset load, type change)

    // The FRAME knob beside the picture says which frame: the card's picture needs no readout of its own.
    // The 2D / 3D flip a click makes (the snapshot tool and the UI tests set it directly).
    void setStack3d (bool shouldBe3d) { if (stack3d != shouldBe3d) { stack3d = shouldBe3d; updateViewButtons(); repaint(); } }
    // Where the handle of a FRAME route sits (the picture's own coordinates), for the UI tests: {-1, -1} when there is none.
    juce::Point<float> frameRouteHandle (int slot) const
    {
        if (! frameTrackShown())
            return { -1.0f, -1.0f };

        const auto track = frameTrack();
        const auto frame = juce::jlimit (0.0f, 1.0f, readValue (frameId));

        for (const auto& route : frameRoutes())
            if (route.slot == slot)
                return { track.getX() + track.getWidth() * routeReach (route.data, frame), track.getCentreY() };

        return { -1.0f, -1.0f };
    }
    void setFrameReadout (bool shouldShow) { if (frameReadout != shouldShow) { frameReadout = shouldShow; repaint(); } }
    WaveDisplay (IlanaSynthAudioProcessor& processor,
                 juce::String tableIdIn,
                 juce::String frameIdIn,
                 juce::String unisonIdIn,
                 juce::String spreadIdIn,
                 juce::String detuneIdIn,
                 bool subTableMappingIn = false,
                 juce::String shapeIdIn = {},
                 juce::String modeIdIn = {},
                 int oscIndexIn = 0,
                 juce::Colour traceColourIn = IlanaTheme::accent(),
                 bool followsThemeIn = false)
        : processorRef (processor),
          tableId (std::move (tableIdIn)),
          frameId (std::move (frameIdIn)),
          unisonId (std::move (unisonIdIn)),
          spreadId (std::move (spreadIdIn)),
          detuneId (std::move (detuneIdIn)),
          shapeId (std::move (shapeIdIn)),
          modeId (std::move (modeIdIn)),
          oscIndex (oscIndexIn),
          traceColour (traceColourIn),
          followsTheme (followsThemeIn),
          subTableMapping (subTableMappingIn)
    {
        const juce::String samplePrefix (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, oscIndex)]);
        startId = samplePrefix + "_sample_start";
        grainPositionId = samplePrefix + "_grain_pos";
        grainFreezeId = samplePrefix + "_grain_freeze";
        endId = samplePrefix + "_sample_end";
        fadeInId = samplePrefix + "_sample_fade_in";
        fadeOutId = samplePrefix + "_sample_fade_out";
        reverseId = samplePrefix + "_sample_reverse";
        loopId = samplePrefix + "_sample_loop";
        loopOwnId = samplePrefix + "_sample_loop_own";
        loopFromId = samplePrefix + "_sample_loop_start";
        loopToId = samplePrefix + "_sample_loop_end";
        xfadeId = samplePrefix + "_sample_loop_xfade";
        snapId = samplePrefix + "_sample_snap";

        displayedFrame = readValue (frameId);

        setTooltip (tableTooltip);

        // The view as a segmented switch above the plot (UI review 6, V21):
        // the cycle (WAVE), every frame (3D) or the harmonics (SPEC).
        static const char* const viewNames[] { "WAVE", "3D", "SPEC" };
        static const char* const viewTips[] { "One cycle of the frame playing now",
                                              "Every frame of the table, the one playing now lit",
                                              "The cycle's harmonics, warps included" };

        for (int view = 0; view < 3; ++view)
        {
            auto& button = viewButtons[(size_t) view];
            button.setButtonText (viewNames[view]);
            button.setClickingTogglesState (false);
            button.setTooltip (viewTips[view]);
            IlanaTheme::makePill (button, followsTheme ? IlanaTheme::accent() : traceColour);
            button.onClick = [this, view]
            {
                viewPicked = true;
                pickedTable = resolveTableIndex();
                setViewMode (view);
            };
            addChildComponent (button);
        }

        // The table's name on the display, with arrows to step through the
        // tables (V5-27): click the name for the browser.
        for (auto* arrow : { &previousTable, &nextTable })
        {
            arrow->setButtonText (arrow == &previousTable ? "<" : ">");
            arrow->setTooltip (arrow == &previousTable ? "Previous wavetable" : "Next wavetable");
            arrow->onClick = [this, arrow] { stepTable (arrow == &previousTable ? -1 : 1); };
            addChildComponent (*arrow);
        }

        updateViewButtons();

        startTimerHz (30);
    }

    ~WaveDisplay() override
    {
        stopPreview();
        endGestures();
    }

    // PLAY's strips: the picture only (no view switch, names or readouts).
    void setCompact (bool shouldBeCompact)
    {
        compact = shouldBeCompact;
        modeEpoch = ~(juce::uint64) 0;
        resized();
        repaint();
    }

    // The picture with a slim line over its top (the table's name between
    // arrows, a chip that cycles the view) and the frame's number at its foot:
    // the OSC cards' 150 px well. Set after setCompact.
    void setSlim (bool shouldBeSlim)
    {
        slim = shouldBeSlim;
        repaint();
    }

    bool isSlim() const { return slim; }

    // PLAY's oscillator columns (2026-12-23): the picture runs edge to edge, the table's name and ‹ › over its top left,
    // the frame count at its right, a frame slider along its foot (WaveDisplayColumn.h draws a table so).
    void setColumn (bool shouldBeColumn);
    bool isColumn() const { return column; }
    // A column's view: 0 the one cycle (2D), 1 every frame (3D), 2 the harmonics. Kept per oscillator in the settings.
    void setColumnView (int view);
    int getColumnView() const { return shownViewMode(); }
    bool canShowFrames() const { return isTableMode() && ! subTableMapping && ! isStaticTable (processorRef.getWavetable (resolveTableIndex())); }
    juce::Point<float> getColumnViewTarget (bool threeD) const { return columnViewSegment (threeD).getCentre().toFloat(); } // (for the UI tests)

    // The trace and the view pills in another colour (colour coding).
    void setTraceColour (juce::Colour colour)
    {
        if (followsTheme || colour == traceColour)
            return;

        traceColour = colour;

        for (auto& button : viewButtons)
            IlanaTheme::makePill (button, traceColour);

        repaint();
    }

    void setViewMode (int mode)
    {
        viewMode = juce::jlimit (0, 2, mode);
        updateViewButtons();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = wellArea();

        if (column)
        {
            g.fillAll (IlanaTheme::Ui::well);
            if (isTableMode() && ! isPhysicalString() && ! isElectricPiano())
            {
                paintColumn (g);
                return;
            }
        }

        paintChrome (g);
        if (! column)
            IlanaTheme::paintWell (g, bounds, 6.0f);

        const auto borderColour = sampleDragHover ? traceColour : column ? juce::Colours::transparentBlack : IlanaTheme::Ui::line;
        const auto borderThickness = sampleDragHover ? 2.0f : 1.0f;

        if (isLiveInput())
        {
            g.setColour (borderColour);
            g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, borderThickness);
            const auto level = processorRef.getInputLevel();
            auto plot = bounds.reduced (14.0f, 12.0f);
            g.setColour (traceColour);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::title, true));
            g.drawText (readChoice (modeId) == 4 ? "LIVE INPUT" : "LIVE GRAINS", plot.removeFromTop (22.0f).toNearestInt(),
                        juce::Justification::centredLeft);
            g.setColour (IlanaTheme::Ui::text2);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
            g.drawText (IlanaSynthAudioProcessor::isEffectBuild ? "the audio coming into ilanaSynth FX"
                                                                : "needs ilanaSynth FX (the effect plugin)",
                        plot.removeFromTop (18.0f).toNearestInt(), juce::Justification::centredLeft);
            auto meter = plot.removeFromBottom (10.0f);
            g.setColour (juce::Colours::white.withAlpha (0.06f));
            g.fillRoundedRectangle (meter, 3.0f);
            const auto db = level > 1.0e-5f ? juce::jlimit (0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels (level) / 60.0f) : 0.0f;
            g.setColour (traceColour.withAlpha (0.85f));
            g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * db), 3.0f);
            IlanaTheme::paintGlassOverlay (g, bounds, 6.0f);
            return;
        }

        if (! isSampleMode())
        {
            g.setColour (borderColour);
            g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, borderThickness);
        }
        else
        {
            if (loadFlash > 0.01f)
            {
                g.setColour (traceColour.withAlpha (0.25f * loadFlash));
                g.fillRoundedRectangle (bounds, column ? 0.0f : 6.0f);
            }

            g.setColour (borderColour);
            g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, borderThickness + loadFlash * 1.5f);
            drawSample (g);
            IlanaTheme::paintGlassOverlay (g, bounds, 6.0f);
            return;
        }

        if (isPhysicalString())
        {
            drawString (g, bounds.reduced (compact ? 6.0f : 12.0f));
            IlanaTheme::paintGlassOverlay (g, bounds, 6.0f);
            return;
        }

        if (isElectricPiano())
        {
            g.setColour (borderColour);
            g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, borderThickness);
            drawPickup (g, bounds.reduced (compact ? 6.0f : 12.0f));
            IlanaTheme::paintGlassOverlay (g, bounds, 6.0f);
            return;
        }

        const auto tableIndex = resolveTableIndex();
        const auto frame = displayedFrame;
        // The table behind the choice; the spectral warp and FRAME BLEND are
        // applied to the shown frames here (shownCycle), at the warp's live
        // amount, so the picture follows the knob and its modulation at once.
        const auto* table = processorRef.getWavetable (tableIndex);

        if (table == nullptr || table->getNumFrames() == 0)
        {
            IlanaTheme::paintGlassOverlay (g, bounds, 6.0f);
            return;
        }

        auto plot = bounds.reduced (10.0f, compact ? 5.0f : 10.0f);

        // The OSC card's well (design round 2): a quarter grid behind the
        // picture, the picture under the full height (the slim line shows
        // over its top only while the mouse is on it).
        if (slim)
        {
            g.setColour (juce::Colours::white.withAlpha (0.05f));
            for (int i = 1; i < 4; ++i)
            {
                g.fillRect (juce::Rectangle<float> (bounds.getWidth() - 2.0f, 1.0f).withPosition (bounds.getX() + 1.0f, bounds.getY() + bounds.getHeight() * (float) i / 4.0f));
                g.fillRect (juce::Rectangle<float> (1.0f, bounds.getHeight() - 2.0f).withPosition (bounds.getX() + bounds.getWidth() * (float) i / 4.0f, bounds.getY() + 1.0f));
            }
            plot.removeFromBottom (8.0f); // (the frame's number)
        }

        if (shownViewMode() == 1)
        {
            drawWaterfall (g, table, frame, plot);
        }
        else if (shownViewMode() == 2)
        {
            drawSpectrum (g, shownCycle (table, frame), plot);
        }
        else
        {
            const auto centreY = plot.getCentreY();
            const auto halfHeight = plot.getHeight() * 0.44f;

            drawFrame (g, frameRow (table, 0), plot, centreY, halfHeight, juce::Colours::white.withAlpha (0.12f), 1.0f);

            const auto frameCount = table->getNumFrames();
            const auto* cycle = shownCycle (table, frame);

            // With a warp (or the PD chain) on, the trace is the warped cycle
            // at the knob settings, over a faint copy of the plain frame.
            if (hasWarp())
            {
                drawFrame (g, cycle, plot, centreY, halfHeight, traceColour.withAlpha (0.25f), 1.0f);
                drawWarpedFrame (g, cycle, plot, centreY, halfHeight);
            }
            else
            {
                drawFrame (g, cycle, plot, centreY, halfHeight, traceColour, 2.0f); // (the sheet's 2 px trace)
            }

            // The x axis is the phase of one cycle, so the frame isn't marked
            // on it (UI review 4, V11): a slim scrubber along the plot's foot
            // and a readout under it say where in the table the cycle comes
            // from. (Unison shows on the UNISON knob, not as marks here.)
            if (! isStaticTable (processorRef.getWavetable (tableIndex)))
                drawFramePosition (g, frameCount, frame, plot);
        }

        if (slim)
            paintSlimLine (g, table);
        else if (compact)
            paintPickerIcon (g);

        IlanaTheme::paintGlassOverlay (g, bounds, 6.0f);
    }

    // The change-wavetable icon (roadmap step 20): three stacked cycles, in the
    // picture's top-left corner. Always showing, so changing the table is
    // obvious; it opens the same browser as the table's name does.
    bool hasPicker() const { return ! column && (compact || slim) && isTableMode() && ! subTableMapping; }

    juce::Rectangle<int> pickerArea() const
    {
        if (slim)
            return slimAreas().picker.withSizeKeepingCentre (pickerSize, pickerSize);

        return juce::Rectangle<int> (pickerSize, pickerSize).withPosition (4, 4);
    }

    void paintPickerIcon (juce::Graphics& g) const
    {
        if (! hasPicker())
            return;

        const auto box = pickerArea().toFloat();
        g.setColour (traceColour.withAlpha (pickerHover ? 0.28f : 0.14f));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (traceColour.withAlpha (pickerHover ? 1.0f : 0.75f));

        // Three cycles, the middle one the longest: a table's stack of frames.
        const auto inner = box.reduced (3.0f, 2.5f);

        for (int row = 0; row < 3; ++row)
        {
            const auto y = inner.getY() + inner.getHeight() * ((float) row + 0.5f) / 3.0f;
            const auto amplitude = row == 1 ? 2.0f : 1.4f;
            juce::Path wave;

            for (int x = 0; x <= 12; ++x)
            {
                const auto px = inner.getX() + inner.getWidth() * (float) x / 12.0f;
                const auto py = y - amplitude * std::sin ((float) x / 12.0f * juce::MathConstants<float>::twoPi + (float) row * 0.9f);

                if (x == 0)
                    wave.startNewSubPath (px, py);
                else
                    wave.lineTo (px, py);
            }

            g.strokePath (wave, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    std::function<void()> ownTableBrowser; // (the page's browser, which can also load a file: the oscillator columns)
    void openTableBrowser()
    {
        if (ownTableBrowser != nullptr)
        {
            ownTableBrowser();
            return;
        }
        TableBrowser::show (processorRef, tableId, traceColour, *this);
    }

    // Where the slim line's view chip and arrows sit, for the UI tests.
    juce::Point<float> getSlimTarget (int which) const // 0 view chip, 1 previous, 2 next
    {
        const auto areas = slimAreas();
        return (which == 0 ? areas.view : which == 1 ? areas.previous : areas.next).getCentre().toFloat();
    }

    // The slim line's parts: arrow, name, arrow, view chip.
    struct SlimAreas { juce::Rectangle<int> picker, previous, name, next, view; };

    SlimAreas slimAreas() const
    {
        if (column)
            return columnAreas();
        auto line = getLocalBounds().removeFromTop (slimHeader).reduced (2, 1);
        SlimAreas areas;
        areas.view = line.removeFromRight (32);
        areas.picker = line.removeFromLeft (pickerSize + 2);
        areas.previous = line.removeFromLeft (13);
        areas.next = line.removeFromRight (13);
        areas.name = line.reduced (1, 0);
        return areas;
    }

    void paintSlimLine (juce::Graphics& g, const Wavetable* table) const
    {
        const auto areas = slimAreas();
        const auto font = IlanaTheme::font (IlanaTheme::TextSize::tiny);

        // The table's name, its arrows and the view chip show over the top of
        // the picture while the mouse is on the well (the design's well is the
        // picture alone); a view other than WAVE keeps its chip showing.
        const auto hovered = isMouseOver (true);
        if (hovered)
        {
            g.setColour (IlanaTheme::Ui::well.withAlpha (0.85f));
            g.fillRoundedRectangle (getLocalBounds().toFloat().removeFromTop ((float) slimHeader + 1.0f).reduced (1.0f, 1.0f), 5.0f);
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (font);
            g.drawText (juce::String::fromUTF8 ("\xe2\x80\xb9"), areas.previous, juce::Justification::centred);
            g.drawText (juce::String::fromUTF8 ("\xe2\x80\xba"), areas.next, juce::Justification::centred);
            g.setColour (IlanaTheme::Ui::text2);
            IlanaTheme::drawFitted (g, getTableName(), areas.name, juce::Justification::centredLeft, 1);
        }

        static const char* const names[] { "WAVE", "3D", "SPEC" };
        if (hovered || shownViewMode() != 0)
        {
            const auto chip = areas.view.toFloat().reduced (0.0f, 1.0f);
            g.setColour (traceColour.withAlpha (0.18f));
            g.fillRoundedRectangle (chip, 4.0f);
            g.setColour (traceColour);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            IlanaTheme::drawFitted (g, names[juce::jlimit (0, 2, shownViewMode())], areas.view, juce::Justification::centred, 1);
        }

        paintPickerIcon (g);

        // The frame the cycle comes from, at the picture's foot.
        if (frameReadout && table != nullptr && table->getNumFrames() > 1 && ! isStaticTable (table) && shownViewMode() != 2)
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (font);
            IlanaTheme::drawFitted (g, "FRAME " + juce::String (juce::jlimit (0, table->getNumFrames() - 1, juce::roundToInt (displayedFrame * (float) (table->getNumFrames() - 1)))),
                                    getLocalBounds().removeFromBottom (15).withTrimmedBottom (3).withTrimmedLeft (8), juce::Justification::centredLeft, 1);
        }
    }

    // The frame playing now, from 1, and the table's frame count ({ 0, 0 } when the oscillator plays no table of
    // several frames): an OSC card header's FRAME readout (UI review 31, item 16).
    std::pair<int, int> getFramePlaying() const
    {
        if (! isTableMode() || isPhysicalString() || isElectricPiano())
            return { 0, 0 };

        const auto* table = processorRef.getWavetable (resolveTableIndex());

        if (table == nullptr || isStaticTable (table) || table->getNumFrames() < 2)
            return { 0, 0 };

        const auto frames = table->getNumFrames();
        return { juce::jlimit (0, frames - 1, juce::roundToInt (displayedFrame * (float) (frames - 1))) + 1, frames };
    }

    // The frame readout under the plot ("FRAME 12 / 64"), empty when the
    // view shows no table, the table has one frame, or the view is SPEC (the
    // UI test reads it).
    juce::String getFrameReadout() const
    {
        if (shownViewMode() == 2 || ! isTableMode() || isPhysicalString() || isElectricPiano())
            return {};

        const auto* table = processorRef.getWavetable (resolveTableIndex());

        if (table == nullptr || isStaticTable (table))
            return {};

        return frameText (table->getNumFrames(), displayedFrame, frameIsMoving (table->getNumFrames()));
    }

    // A drag on a table: across scrubs the frame (the scrubber under the
    // plot follows the mouse), up and down change the first WARP's amount when a warp is
    // chosen. Each parameter moves inside one gesture, so a host records one
    // undo step and automation writes a clean move. Grains: across moves the
    // read position.
    void mouseDown (const juce::MouseEvent& event) override
    {
        endGestures();

        if (hasPicker() && ! event.mods.isPopupMenu() && pickerArea().expanded (2).contains (event.getPosition()))
        {
            pressInHeader = true;
            openTableBrowser();
            return;
        }

        pressInHeader = (! compact && event.position.y < (float) headerHeight)
                        || (slim && isTableMode() && event.position.y < (float) (column ? columnHeader : slimHeader));

        if (pressInHeader)
        {
            if (! event.mods.isPopupMenu())
                mouseDownOnHeader (event);

            return;
        }

        // Step 32: a right-click on a marker removes it.
        if (event.mods.isPopupMenu() && isSampleMode() && ! compact)
            if (const auto marker = sliceMarkerAt (event.position.x); marker > 0)
            {
                auto cuts = sliceCutFractions();
                cuts.erase (cuts.begin() + (marker - 1));
                setSliceMarkers (cuts, "Remove slice marker");
                return;
            }

        if (! event.mods.isPopupMenu())
        {
            if (isGranularMode())
            {
                processorRef.beginEdit (editName());
                beginGesture (grainPositionId);
                setPositionFromX (event.position.x);
                return;
            }

            // A plain or multi sample: START and END are the two handles on the wave
            // (V14 / S14-4: the loop markers are dragged where they are drawn).
            if (isSampleMode() && ! compact)
                if (const auto handle = sampleHandleAt (event.position.x, event.position.y); handle != 0)
                {
                    handleDrag = handle;
                    processorRef.beginEdit (editName());
                    beginGesture (handleParamId (handle));
                    setHandleFromX (event.position.x);
                    return;
                }

            // Step 32: a marker (a hand-placed slice cut) is dragged where it is drawn.
            if (isSampleMode() && ! compact)
                if (const auto marker = sliceMarkerAt (event.position.x); marker > 0)
                {
                    markerDrag = marker;
                    markerDragFraction = xToSampleFraction (event.position.x);
                    repaint();
                    return;
                }

            if (! isTableMode())
                return;

            if (const auto slot = routeHandleAt (event.position); slot >= 0)
            {
                routeDragSlot = slot;
                processorRef.beginEdit ("Frame modulation depth");
                setRouteDepthFromX (event.position.x);
                return;
            }

            processorRef.beginEdit (editName());
            beginGesture (frameId);

            if (canDragWarp())
            {
                beginGesture (warpAmountId());
                warpAtDragStart = readPlain (warpAmountId());
            }

            dragStartY = event.position.y;
            dragging = true;
            // (A click on a card's small picture flips 2D and 3D, so only a drag moves the frame there.)
            if (! (compact || slim))
                setFrameFromX (event.position.x);
            repaint();
            return;
        }

        showSampleMenu (*this, sliceAt (event.position));
    }

    // The slice under the pointer in a sliced sample's picture, else -1.
    int sliceAt (juce::Point<float> position) const
    {
        if (! isSampleMode() || compact || position.y < (float) headerHeight)
            return -1;
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        if (sample == nullptr || ! sample->isSliced() || sample->sliceStarts.size() < 2)
            return -1;
        const auto at = (int) (xToSampleFraction (position.x) * (float) sample->getNumSamples());
        for (size_t i = 0; i + 1 < sample->sliceStarts.size(); ++i)
            if (at >= sample->sliceStarts[i] && at < sample->sliceStarts[i + 1])
                return (int) i;
        return (int) sample->sliceStarts.size() - 2;
    }

    // Plays one slice backwards (or forwards again): the zone map's REVERSE,
    // from the wave itself.
    void toggleSliceReverse (int slice)
    {
        auto zones = processorRef.getSampleZones (oscIndex);
        for (auto& zone : zones)
            if (zone.origin == slice)
            {
                zone.reverse = ! zone.reverse;
                const juce::String name = zone.reverse ? "Reverse slice" : "Play slice forwards";
                processorRef.setSampleZones (oscIndex, std::move (zones), name);
                repaint();
                return;
            }
    }

    bool sliceIsReversed (int slice) const
    {
        for (const auto& zone : processorRef.getSampleZones (oscIndex))
            if (zone.origin == slice)
                return zone.reverse;
        return false;
    }

    // Roadmap step 32: slices, each on its own key. The choices sit at the top
    // of the sample menu (and under the card's SLICE button), not in a submenu
    // of a submenu: by transients, by beat, at markers.
    void addSliceItems (juce::PopupMenu& menu, int slice)
    {
        const auto* shown = isSampleMode() ? processorRef.getSampleForOsc (oscIndex) : nullptr;
        const auto sliceable = shown != nullptr && shown->getNumSamples() > 1 && (shown->zones.empty() || shown->isSliced());
        const auto slicing = processorRef.getSampleSlices (oscIndex);
        juce::PopupMenu transientMenu, equalMenu, keyMenu;
        const auto byTransients = slicing.mode == SampleSlicer::transients;

        if (slice >= 0)
        {
            menu.addItem (reverseSliceItem, "Reverse Slice " + juce::String (slice + 1), true, sliceIsReversed (slice));
            menu.addSeparator();
        }

        transientMenu.addItem (sliceFewerItem, "Fewer Slices", true, byTransients && slicing.sensitivity < 0.4f);
        transientMenu.addItem (sliceMediumItem, "Medium", true, byTransients && slicing.sensitivity >= 0.4f && slicing.sensitivity < 0.7f);
        transientMenu.addItem (sliceMoreItem, "More Slices", true, byTransients && slicing.sensitivity >= 0.7f);
        menu.addSubMenu ("Slice by Transients", transientMenu, sliceable, nullptr, byTransients);
        for (const auto parts : { 2, 4, 8, 16, 32, 64 })
            equalMenu.addItem (sliceEqualItem + parts, juce::String (parts) + " Equal Parts", true,
                               slicing.mode == SampleSlicer::equal && slicing.count == parts);
        menu.addSubMenu ("Slice by Beat", equalMenu, sliceable, nullptr, slicing.mode == SampleSlicer::equal);
        menu.addItem (sliceMarkersItem, "Slice at Markers (double-click the wave to add one, right-click to remove)", sliceable,
                      slicing.mode == SampleSlicer::markers);
        for (const auto key : { 24, 36, 48, 60 })
            keyMenu.addItem (sliceKeyItem + key, juce::MidiMessage::getMidiNoteName (key, true, true, 3), true, slicing.baseKey == key);
        menu.addSubMenu ("First Slice on Key", keyMenu, sliceable);
        menu.addItem (sliceOffItem, "Remove Slices", slicing.mode != SampleSlicer::off);
    }

    // The card's SLICE button: just the slice choices.
    void showSliceMenu (juce::Component& target)
    {
        juce::PopupMenu menu;
        addSliceItems (menu, -1);
        juce::Component::SafePointer<WaveDisplay> safeThis (this);
        MenuLook::show (menu, IlanaTheme::menuOptions (&target),
                            [safeThis] (int result)
                            {
                                if (safeThis != nullptr && result >= sliceItemBase && result < sliceItemBase + 1000)
                                    safeThis->applySliceMenu (result);
                            });
    }

    // The sample menu: the factory samples, then a file (a sample, or an SF2
    // / SFZ multisample). The display's right-click and the OSC card's LOAD
    // button open it (UI review 7, I7-24).
    void showSampleMenu (juce::Component& target, int slice = -1)
    {
        juce::PopupMenu menu;
        constexpr int loadFileItem = 10000;
        constexpr int embedItem = 10001, embedAllItem = 10002, collectItem = 10003, relinkItem = 10004;
        constexpr int browseItem = 10005;
        menu.addItem (browseItem, "Browse Samples...", sampleBrowserHook() != nullptr);
        menu.addItem (loadFileItem, "Load Sample or SoundFont (SF2 / SFZ)...");

        // Roadmap step 38: a SoundFont's presets, by bank, to switch between.
        constexpr int presetItemBase = 20000;
        const juce::File soundFont (processorRef.getSamplePath (oscIndex));
        const auto presets = soundFont.hasFileExtension ("sf2") && isSampleMode() ? MultiSample::listSf2Presets (soundFont)
                                                                                  : std::vector<MultiSample::Sf2Preset> {};
        if (presets.size() > 1)
        {
            auto [currentBank, currentProgram] = processorRef.getSoundFontPreset (oscIndex);
            if (currentBank < 0)
                currentBank = presets.front().bank, currentProgram = presets.front().program;
            const auto label = [] (const MultiSample::Sf2Preset& preset)
            {
                return juce::String (preset.program + 1).paddedLeft ('0', 3) + "  " + preset.name;
            };
            juce::PopupMenu presetMenu;
            const auto oneBank = presets.front().bank == presets.back().bank;
            for (size_t i = 0; i < presets.size();)
            {
                juce::PopupMenu bankMenu;
                const auto bank = presets[i].bank;
                auto& into = oneBank ? presetMenu : bankMenu;
                for (; i < presets.size() && presets[i].bank == bank; ++i)
                    into.addItem (presetItemBase + (int) i, label (presets[i]), true,
                                  presets[i].bank == currentBank && presets[i].program == currentProgram);
                if (! oneBank)
                    presetMenu.addSubMenu ("Bank " + juce::String (bank), bankMenu, true, nullptr, bank == currentBank);
            }
            menu.addSubMenu ("SoundFont Preset", presetMenu);
        }

        menu.addSeparator();
        addSliceItems (menu, slice);
        menu.addSeparator();
        menu.addSectionHeader ("Factory Samples");

        const auto paramId = juce::String (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, oscIndex)])
                             + "_sample_factory";
        const auto current = (int) readPlain (paramId);

        for (int i = 0; i < SampleFactory::getNumFactorySamples(); ++i)
            menu.addItem (i + 1, SampleFactory::getFactorySampleName (i), true, current == i + 1);

        // Portable presets (roadmap step 31): keep the audio in the patch, copy
        // the files into a folder, or find the ones that moved.
        {
            auto anyFile = false;
            for (int i = 0; i < OscillatorIds::count; ++i)
                anyFile = anyFile || processorRef.isSampleFromFile (i);
            const auto embedded = processorRef.isSampleEmbedded (oscIndex);
            menu.addSeparator();
            menu.addSectionHeader ("Portable Preset");
            menu.addItem (embedItem, embedded ? "This Sample Is Stored in the Patch" : "Store This Sample in the Patch",
                          processorRef.isSampleFromFile (oscIndex), embedded);
            menu.addItem (embedAllItem, "Store All Samples in the Patch", anyFile);
            menu.addItem (collectItem, "Collect Sample Files Into a Folder...", anyFile);
            menu.addItem (relinkItem, "Find Missing Samples...", ! processorRef.getMissingSamples().empty());
        }

        juce::Component::SafePointer<WaveDisplay> safeThis (this);

        MenuLook::show (menu, IlanaTheme::menuOptions (&target),
                            [safeThis, paramId, presets, slice] (int result)
                            {
                                if (safeThis == nullptr || result <= 0)
                                    return;

                                if (result == loadFileItem)
                                {
                                    safeThis->chooseSampleFile();
                                    return;
                                }

                                if (result == reverseSliceItem)
                                {
                                    safeThis->toggleSliceReverse (slice);
                                    return;
                                }

                                if (result >= sliceItemBase && result < sliceItemBase + 1000)
                                {
                                    safeThis->applySliceMenu (result);
                                    return;
                                }

                                if (result == browseItem)
                                {
                                    if (auto hook = sampleBrowserHook())
                                        hook (safeThis->oscIndex, [safeThis] (const juce::File& file)
                                        {
                                            if (safeThis == nullptr || ! file.existsAsFile()) // (in the background, as a drop)
                                                return false;
                                            safeThis->loadSampleFile (file);
                                            return true;
                                        });
                                    return;
                                }

                                if (result >= presetItemBase && result - presetItemBase < (int) presets.size())
                                {
                                    const auto preset = presets[(size_t) (result - presetItemBase)];
                                    safeThis->loadSoundFontPreset (preset.bank, preset.program, preset.name);
                                    return;
                                }

                                if (result >= embedItem && result != browseItem)
                                {
                                    auto& processor = safeThis->processorRef;
                                    if (result == embedItem || result == embedAllItem)
                                        SamplePortability::embed (processor, safeThis->oscIndex, result == embedAllItem, safeThis.getComponent());
                                    else if (result == collectItem)
                                        SamplePortability::collect (processor, safeThis.getComponent());
                                    else
                                        SamplePortability::promptMissing (processor, safeThis.getComponent());
                                    safeThis->repaint();
                                    return;
                                }

                                safeThis->processorRef.performEdit (safeThis->editName(), [&]
                                {
                                    if (auto* parameter = safeThis->processorRef.apvts.getParameter (paramId))
                                        HandEdit::set (*parameter, parameter->convertTo0to1 ((float) result));

                                    safeThis->switchToSampleMode();
                                });
                            });
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (pressInHeader)
            return;

        if (routeDragSlot >= 0)
        {
            setRouteDepthFromX (event.position.x);
            return;
        }

        if (handleDrag != 0)
        {
            setHandleFromX (event.position.x);
            return;
        }

        if (markerDrag > 0)
        {
            markerDragFraction = xToSampleFraction (event.position.x);
            repaint();
            return;
        }

        if (isGranularMode())
            setPositionFromX (event.position.x);

        if (! dragging || ! isTableMode())
            return;

        setFrameFromX (event.position.x);

        if (canDragWarp())
        {
            // A full sweep of the amount takes about 1.5 display heights
            // (shift for fine steps).
            const auto span = (float) juce::jmax (60, getHeight()) * (event.mods.isShiftDown() ? 6.0f : 1.5f);
            setPlain (warpAmountId(), juce::jlimit (0.0f, 1.0f, warpAtDragStart + (dragStartY - event.position.y) / span));
        }

        repaint();
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        stopPreview();

        if (std::exchange (pressInHeader, false))
            return;

        if (std::exchange (routeDragSlot, -1) >= 0)
        {
            processorRef.endEdit();
            return;
        }

        if ((compact || slim) && dragging && isTableMode() && ! subTableMapping && ! event.mouseWasDraggedSinceMouseDown())
        {
            if (column)
                setColumnView (shownViewMode() == 1 ? 0 : 1);
            else
                stack3d = ! stack3d;
            updateViewButtons();
            repaint();
        }

        if (const auto marker = std::exchange (markerDrag, 0); marker > 0)
        {
            auto cuts = sliceCutFractions();
            if (marker - 1 < (int) cuts.size())
                cuts[(size_t) (marker - 1)] = markerDragFraction;
            setSliceMarkers (cuts, "Move slice marker");
            return;
        }

        endGestures();
        processorRef.endEdit();
        handleDrag = 0;

        if (dragging)
        {
            dragging = false;
            repaint();
        }
    }

    // Double-click on a warped table sets the warp amount back to zero.
    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        if (hasZoomableSample() && ! event.mods.isPopupMenu() && event.position.y >= (float) headerHeight)
        {
            const auto slicing = processorRef.getSampleSlices (oscIndex);
            if (const auto handle = sampleHandleAt (event.position.x, event.position.y); handle != 0)
                openPositionEditor (handle);
            else if (slicing.mode == SampleSlicer::markers && event.position.y >= samplePlotArea().getY())
            {
                // Step 32: at markers, a double-click cuts a new slice there.
                auto cuts = sliceCutFractions();
                cuts.push_back (xToSampleFraction (event.position.x));
                setSliceMarkers (cuts, "Add slice marker");
            }
            else if (! sampleView.isFull())
                setSampleView ({});
            else
            {
                const auto plot = samplePlotArea();
                setSampleView (SampleRange::zoomed (sampleView, (event.position.x - plot.getX()) / juce::jmax (1.0f, plot.getWidth()),
                                                    4.0, sampleLength()));
            }

            return;
        }

        if (event.mods.isPopupMenu() || ! isTableMode() || ! canDragWarp())
            return;

        processorRef.performEdit ("Reset OSC " + juce::String (oscIndex + 1) + " warp", [this]
        {
            beginGesture (warpAmountId());
            setPlain (warpAmountId(), 0.0f);
            endGestures();
        });
    }

    // ---------------------------------------------------------------- slices (step 32)

    // The position (0..1 of the whole sample) under x, given the zoom window.
    float xToSampleFraction (float x) const
    {
        const auto plot = samplePlotArea();
        return (float) sampleView.fromView (juce::jlimit (0.0f, 1.0f, (x - plot.getX()) / juce::jmax (1.0f, plot.getWidth())));
    }

    // The inner cuts of a sliced sample, as fractions (not 0 or the end).
    std::vector<float> sliceCutFractions() const
    {
        std::vector<float> cuts;
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        if (sample == nullptr || ! sample->isSliced())
            return cuts;
        const auto length = (float) juce::jmax (1, sample->getNumSamples());
        for (size_t i = 1; i + 1 < sample->sliceStarts.size(); ++i)
            cuts.push_back ((float) sample->sliceStarts[i] / length);
        return cuts;
    }

    // 1.. for the inner cut under x (within 6 px) while slicing at markers, else 0.
    int sliceMarkerAt (float x) const
    {
        if (processorRef.getSampleSlices (oscIndex).mode != SampleSlicer::markers)
            return 0;
        const auto plot = samplePlotArea();
        const auto cuts = sliceCutFractions();
        auto best = 0;
        auto bestDistance = 6.0f;
        for (size_t i = 0; i < cuts.size(); ++i)
            if (const auto distance = std::abs (sampleFractionToX (plot, cuts[i]) - x); distance <= bestDistance)
                bestDistance = distance, best = (int) i + 1;
        return best;
    }

    void setSliceMarkers (std::vector<float> cuts, const juce::String& undoName)
    {
        auto slicing = processorRef.getSampleSlices (oscIndex);
        slicing.mode = SampleSlicer::markers;
        slicing.markers = std::move (cuts);
        processorRef.setSampleSlices (oscIndex, slicing, undoName);
        repaint();
    }

    void applySliceMenu (int result)
    {
        auto slicing = processorRef.getSampleSlices (oscIndex);
        auto name = juce::String ("Slice sample");
        if (result == sliceOffItem)
            slicing.mode = SampleSlicer::off, name = "Remove slices";
        else if (result >= sliceFewerItem && result <= sliceMoreItem)
        {
            slicing.mode = SampleSlicer::transients;
            slicing.sensitivity = result == sliceFewerItem ? 0.25f : result == sliceMediumItem ? 0.5f : 0.8f;
        }
        else if (result > sliceEqualItem && result <= sliceEqualItem + 128)
            slicing.mode = SampleSlicer::equal, slicing.count = result - sliceEqualItem;
        else if (result == sliceMarkersItem)
        {
            // Markers start where the slices are now, or at the attacks.
            auto cuts = sliceCutFractions();
            if (cuts.empty())
                if (const auto* sample = processorRef.getSampleForOsc (oscIndex); sample != nullptr && sample->getNumSamples() > 1)
                {
                    auto attacks = SampleSlicer::settingsOf (*sample);
                    attacks.mode = SampleSlicer::transients;
                    const auto bounds = SampleSlicer::boundaries (*sample, attacks);
                    for (size_t i = 1; i + 1 < bounds.size(); ++i)
                        cuts.push_back ((float) bounds[i] / (float) sample->getNumSamples());
                }
            slicing.mode = SampleSlicer::markers;
            slicing.markers = cuts;
        }
        else if (result > sliceKeyItem && result <= sliceKeyItem + 127)
        {
            slicing.baseKey = result - sliceKeyItem;
            name = "Move slices to " + juce::MidiMessage::getMidiNoteName (slicing.baseKey, true, true, 3);
            if (slicing.mode == SampleSlicer::off)
                slicing.mode = SampleSlicer::transients;
        }
        if (! processorRef.setSampleSlices (oscIndex, slicing, name))
            ConfirmOverlay::tell (this, "Slice", "Only a plain sample can be sliced (a multisample already has its zones).");
        repaint();
    }

    void drawSlices (juce::Graphics& g, const SampleData& sample, juce::Rectangle<float> plot) const
    {
        const auto length = (float) juce::jmax (1, sample.getNumSamples());
        const auto manual = sample.sliceMode == SampleSlicer::markers;
        const auto at = [&] (size_t i)
        {
            return sampleFractionToX (plot, (int) i == markerDrag ? markerDragFraction : (float) sample.sliceStarts[i] / length);
        };
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
        for (size_t i = 0; i + 1 < sample.sliceStarts.size(); ++i)
        {
            const auto x = at (i), nextX = at (i + 1);
            if (i > 0)
            {
                g.setColour (traceColour.withAlpha (manual ? 0.95f : 0.6f));
                g.fillRect (juce::Rectangle<float> (manual ? 1.5f : 1.0f, plot.getHeight()).withPosition (x - 0.5f, plot.getY()));
            }
            // (Under the START flag's row, so the first slice's label shows too.)
            if (nextX - x > 16.0f && plot.getHeight() > 50.0f)
            {
                const auto key = sample.sliceBaseKey + (int) i;
                const auto label = juce::String ((int) i + 1)
                                   + (nextX - x > 62.0f ? juce::String (juce::CharPointer_UTF8 ("  \xc2\xb7  ")) + juce::MidiMessage::getMidiNoteName (key, true, true, 3) : juce::String());
                // On a dark tag, so the label reads over the wave's attack.
                const auto tagWidth = juce::jmin (nextX - x - 4.0f, juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), label) + 6.0f);
                const auto tag = juce::Rectangle<float> (x + 2.0f, plot.getY() + 18.0f, tagWidth, 13.0f);
                g.setColour (juce::Colours::black.withAlpha (0.6f));
                g.fillRoundedRectangle (tag, 2.0f);
                g.setColour (IlanaTheme::Ui::text2);
                g.drawText (label, tag.withTrimmedLeft (3.0f), juce::Justification::centredLeft, true);
            }
        }
    }

    // The undo step's name for a drag or pick on this display.
    juce::String editName() const { return "OSC " + juce::String (oscIndex + 1) + " display"; }

    // A multisample's zone count (0 for a plain sample; the UI test).
    int getZoneCount() const
    {
        const auto* sample = isSampleMode() ? processorRef.getSampleForOsc (oscIndex) : nullptr;
        return sample != nullptr && sample->zones.size() > 1 ? (int) sample->zones.size() : 0;
    }

    // The view shown: a table whose frames are all one cycle shows as WAVE
    // until a view is picked by hand.
    int getViewMode() const { return shownViewMode(); }
    int getOscIndex() const { return oscIndex; }
    bool isDraggingWarp() const { return dragging && canDragWarp(); }

    // Set by a wavetable oscillator's card: a dropped audio file asks what it is for.
    std::function<void (const juce::File&)> onWavetableDrop;

    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        if (files.size() != 1)
            return false;

        const auto extension = juce::File (files[0]).getFileExtension().toLowerCase();

        return extension == ".wav" || extension == ".aif" || extension == ".aiff"
               || extension == ".flac" || extension == ".ogg" || extension == ".mp3" || extension == ".m4a"
               || extension == ".sf2" || extension == ".sfz";
    }

    // A modulation source dropped on the picture routes it to this oscillator's FRAME (the knob that used to sit beside it).
    bool isInterestedInDragSource (const SourceDetails& details) override
    {
        return details.description.toString().startsWith ("modsource:") && frameDestination() != Mod::Destination::None && isTableMode();
    }

    void itemDragEnter (const SourceDetails&) override
    {
        sampleDragHover = true;
        repaint();
    }

    void itemDragExit (const SourceDetails&) override
    {
        sampleDragHover = false;
        repaint();
    }

    void itemDropped (const SourceDetails& details) override
    {
        sampleDragHover = false;
        const auto source = details.description.toString().fromFirstOccurrenceOf ("modsource:", false, false).getIntValue();
        const auto destination = (int) frameDestination();

        for (int slot = 0; slot < Mod::maxSlots; ++slot)
        {
            const auto existing = processorRef.readModSlot (slot);
            if ((int) existing.source == source && existing.destination == destination && existing.aux == Mod::Source::None)
            {
                FloatingNote::show (*this, Mod::getSourceNames()[source] + " already drives FRAME (row " + juce::String (slot + 1) + " on MATRIX)");
                repaint();
                return;
            }
        }

        processorRef.performEdit ("Add modulation", [this, source, destination] { processorRef.assignModSlot (source, destination, 0.35f); });
        FloatingNote::show (*this, Mod::getSourceNames()[source] + " now drives FRAME");
        repaint();
    }

    void fileDragEnter (const juce::StringArray&, int, int) override
    {
        sampleDragHover = true;
        repaint();
    }

    void fileDragExit (const juce::StringArray&) override
    {
        sampleDragHover = false;
        repaint();
    }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        sampleDragHover = false;

        if (files.size() != 1)
            return;

        const juce::File file (files[0]);

        if (! file.existsAsFile())
            return;

        // A wavetable oscillator asks what the audio is for (wavetable, one
        // of the make-a-table ways, or a sample); everything else takes it as a sample.
        const auto soundFont = file.hasFileExtension ("sf2") || file.hasFileExtension ("sfz");
        if (onWavetableDrop != nullptr && ! soundFont && ! isSampleMode() && modeId.isNotEmpty() && readChoice (modeId) == 0)
        {
            onWavetableDrop (file);
            return;
        }

        loadSampleFile (file);
    }

    // Loads a chosen or dropped file; a file that can't be read says why
    // (roadmap step 43) instead of doing nothing. The file is decoded in the
    // background (a big SoundFont takes seconds): the well says "LOADING"
    // meanwhile, and the old sound plays on until the new one is ready (a SoundFont preset pick too).
    void loadSampleFile (const juce::File& file)
    {
        loadingName = file.getFileName();
        processorRef.loadUserSampleInBackground (oscIndex, file, whenLoaded (++loadingRequest, "Load sample", true));
        repaint();
    }

    void loadSoundFontPreset (int bank, int program, const juce::String& name)
    {
        if (processorRef.selectSoundFontPresetInBackground (oscIndex, bank, program, whenLoaded (++loadingRequest, "SoundFont Preset", false)))
            loadingName = name;
        repaint();
    }

    // A background load landing (the mode switch is the processor's: it happens with the window closed too).
    std::function<void (IlanaSynthAudioProcessor::SampleLoadResult)> whenLoaded (int request, const juce::String& title, bool toSampleMode)
    {
        return [safeThis = juce::Component::SafePointer<WaveDisplay> (this), &processor = processorRef, osc = oscIndex, mode = modeId, request, title, toSampleMode] (IlanaSynthAudioProcessor::SampleLoadResult result)
        {
            if (result == IlanaSynthAudioProcessor::SampleLoadResult::loaded && toSampleMode)
                switchToSampleMode (processor, osc, mode);
            if (safeThis == nullptr)
                return;
            if (safeThis->loadingRequest == request)
                safeThis->loadingName.clear();
            if (result == IlanaSynthAudioProcessor::SampleLoadResult::failed)
                ConfirmOverlay::tell (safeThis.getComponent(), title, processor.getLastSampleError());
            safeThis->repaint();
        };
    }

    // The file still decoding (empty when none): the UI test reads it.
    const juce::String& getLoadingName() const { return loadingName; }

    void paintOverChildren (juce::Graphics& g) override
    {
        if (loadingName.isEmpty())
            return;
        // Over whatever the well shows: the file being read.
        const auto bounds = wellArea();
        g.setColour (IlanaTheme::Ui::panel.withAlpha (0.72f));
        g.fillRoundedRectangle (bounds, 6.0f);
        auto text = bounds.reduced ((float) Space::s12, (float) Space::s4);
        g.setColour (traceColour);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        g.drawText ("LOADING", text.removeFromTop (text.getHeight() * 0.5f).toNearestInt(), juce::Justification::centredBottom);
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
        IlanaTheme::drawFitted (g, loadingName, text.toNearestInt(), juce::Justification::centredTop);
    }

    void resized() override
    {
        // The header line above the plot: the table's name between its
        // arrows at the left, the view switch at the right.
        auto header = getLocalBounds().removeFromTop (headerHeight);
        auto views = header.removeFromRight (juce::jmin (114, header.getWidth() / 2));
        const auto viewWidth = views.getWidth() / 3;

        for (auto& button : viewButtons)
            button.setBounds (views.removeFromLeft (viewWidth).reduced (1, 1));

        header.removeFromRight (6);
        previousTable.setBounds (header.removeFromLeft (20).reduced (0, 1));
        nextTable.setBounds (header.removeFromRight (20).reduced (0, 1));
        tableNameArea = header.reduced (4, 0);
    }

    // The table's name as the header shows it (the UI test reads it).
    juce::String getTableName() const
    {
        if (auto* param = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (tableId)))
            return param->getCurrentChoiceName();

        return {};
    }

    bool isCompact() const { return compact; }

    void chooseSampleFile()
    {
        fileChooser = std::make_unique<juce::FileChooser> ("Load sample or SoundFont",
                                                           juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a;*.sf2;*.sfz");
        juce::Component::SafePointer<WaveDisplay> safeThis (this);
        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safeThis] (const juce::FileChooser& chooser)
                                  {
                                      if (safeThis == nullptr || ! chooser.getResult().existsAsFile())
                                          return;
                                      safeThis->loadSampleFile (chooser.getResult());
                                  });
    }

private:
    bool frameReadout = true;
    // A click on a table's picture flips between the classic cycle (2D) and the 3D stack of frames.
    bool stack3d = false;
    // A table whose frames are all the same cycle (a sine operator's): 3D
    // and a frame readout say nothing about it (UI review 7, V7-31).
    bool isStaticTable (const Wavetable* table) const
    {
        if (table == nullptr)
            return true;

        if (table != staticTable)
        {
            staticTable = table;
            staticFrames = true;
            const auto* first = table->getFrameData (0, 0);

            for (int frame = 1; frame < table->getNumFrames() && staticFrames; ++frame)
            {
                const auto* data = table->getFrameData (0, frame);

                for (int i = 1; i <= Wavetable::frameSize; ++i)
                    if (std::abs (data[i] - first[i]) > 1.0e-4f)
                    {
                        staticFrames = false;
                        break;
                    }
            }
        }

        return staticFrames;
    }

    int shownViewMode() const
    {
        // PLAY's strip is too small for the harmonics: it shows the cycle
        // (UI review 8, S8-34). Its picture is 150 px wide now, so a table
        // whose frames differ shows as the lit 3D stack, as Serum 2's and
        // Vital's strips do (UI review 17, R17-7).
        if (compact && ! slim)
            return stack3d && ! singleCycle && isTableMode() && ! subTableMapping && ! isStaticTable (processorRef.getWavetable (resolveTableIndex())) ? 1 : 0;

        if (singleCycle)
            return 0;
        if (slim && stack3d && viewMode == 0 && isTableMode() && ! subTableMapping && ! isStaticTable (processorRef.getWavetable (resolveTableIndex())))
            return 1;
        if (viewMode == 1 && ! (viewPicked && pickedTable == resolveTableIndex()) && isTableMode() && ! subTableMapping
            && isStaticTable (processorRef.getWavetable (resolveTableIndex())))
            return 0;

        return viewMode;
    }

    bool isSampleMode() const
    {
        const auto mode = modeId.isNotEmpty() ? readChoice (modeId) : 0;
        return mode == 2 || mode == 3;
    }

    // M7.5: the Live mode, or live grains, play the audio input.
    bool isLiveInput() const
    {
        if (modeId.isEmpty())
            return false;
        const auto mode = readChoice (modeId);
        return mode == 4 || (mode == 3 && readChoice (modeId.upToLastOccurrenceOf ("_mode", false, false) + "_grain_live") > 0);
    }

    // A Physical oscillator's string (the Tine and Reed excites show their
    // pickup instead): it has no wavetable to show.
    bool isPhysicalString() const
    {
        return modeId.isNotEmpty() && readChoice (modeId) == 1 && ! isElectricPiano();
    }

    // The string at rest after a strike: its first modes, weighted by where it
    // is struck (EXCITE POS; Auto is about an eighth of the way along).
    void drawString (juce::Graphics& g, juce::Rectangle<float> area) const
    {
        const auto prefix = modeId.upToLastOccurrenceOf ("_mode", false, false);
        const auto excite = juce::jlimit (0, 11, readChoice (prefix + "_excite"));
        const auto position = readPlain (prefix + "_string_excite_pos");
        const auto strike = position > 0.005f ? juce::jlimit (0.02f, 0.5f, position) : 0.125f;

        // Named in the header above the plot (not on it), the caption only
        // where both fit.
        if (! compact)
            drawHeaderText (g, "STRING", excite == 11 || excite == 12 || excite == 15 || excite == 16 ? Exciters::name (excite).toLowerCase() // (no strike position)
                                                      : Exciters::name (excite).toLowerCase() + " at "
                                             + (position > 0.005f ? juce::String (juce::roundToInt (strike * 100.0f)) + "%" : juce::String ("auto")));

        const auto left = area.getX() + 8.0f, right = area.getRight() - 8.0f, mid = area.getCentreY() + area.getHeight() * 0.18f;
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.fillRoundedRectangle (left - 4.0f, mid - 12.0f, 4.0f, 24.0f, 1.5f);
        g.fillRoundedRectangle (right, mid - 9.0f, 5.0f, 18.0f, 1.5f);

        const auto heightAt = [strike] (double x)
        {
            auto y = 0.0;
            for (int n = 1; n <= 12; ++n)
                y += std::sin (juce::MathConstants<double>::pi * n * strike) * std::sin (juce::MathConstants<double>::pi * n * x) / (n * n);
            return y;
        };
        const auto scale = area.getHeight() * 0.55f / (float) juce::jmax (0.05, heightAt (strike));
        juce::Path string;
        for (int i = 0; i <= 120; ++i)
        {
            const auto x = (double) i / 120.0;
            const auto px = left + (right - left) * (float) x, py = mid - (float) heightAt (x) * scale;
            if (i == 0) string.startNewSubPath (px, py); else string.lineTo (px, py);
        }
        g.setColour (traceColour.withAlpha (0.25f));
        g.strokePath (string, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved));
        g.setColour (traceColour);
        g.strokePath (string, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved));
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ left + (right - left) * strike, mid - (float) heightAt (strike) * scale }));
    }

    // M7.3: a Physical oscillator on the Tine or Reed excite shows its pickup.
    bool isElectricPiano() const
    {
        if (modeId.isEmpty() || readChoice (modeId) != 1)
            return false;
        return readChoice (modeId.upToLastOccurrenceOf ("_mode", false, false) + "_excite") >= 7;
    }

    // The pickup's response across the tine's (or reed's) swing, as the
    // model computes it (ElectricPiano), with the swing of a medium and a
    // hard note marked: the further the swing reaches over the curve's
    // bends, the more it barks or growls.
    void drawPickup (juce::Graphics& g, juce::Rectangle<float> area) const
    {
        const auto prefix = modeId.upToLastOccurrenceOf ("_mode", false, false);
        const auto tine = readChoice (prefix + "_excite") == 7;
        const auto& t = tine ? EpTuning::get().tine : EpTuning::get().reed;
        const auto distance = t.distance * std::pow (2.0f, (readPlain (prefix + "_ep_distance") - 0.5f) * 4.0f);
        const auto offset = (t.offset + t.offsetRange * (readPlain (prefix + "_ep_position") - 0.5f)) * distance;
        const auto pickup = [tine, distance, offset] (float x)
        {
            if (tine)
            {
                const auto u = (x - offset) / distance;
                return 1.0f / (1.0f + u * u);
            }
            auto z = (x + offset) / distance;
            if (z > 0.8f)
                z = 0.8f + 0.17f * std::tanh ((z - 0.8f) / 0.17f);
            return 1.0f / (1.0f - z);
        };
        const auto swing = 0.5f * (t.ampLow + t.ampHigh);
        const auto range = swing * 1.6f;

        // The title and caption in the header, the caption dropped when
        // both don't fit ("REED PICKUPcharge vs reed position": UI review
        // 6, V16 and S32).
        if (! compact)
            drawHeaderText (g, tine ? "TINE PICKUP" : "REED PICKUP", tine ? "flux vs tine position" : "charge vs reed position");

        auto low = 1.0e9f, high = -1.0e9f;
        constexpr int points = 160;
        std::array<float, points + 1> values {};
        for (int i = 0; i <= points; ++i)
        {
            values[(size_t) i] = pickup (-range + 2.0f * range * (float) i / (float) points);
            low = juce::jmin (low, values[(size_t) i]);
            high = juce::jmax (high, values[(size_t) i]);
        }
        const auto toX = [area, range] (float x) { return area.getX() + (x + range) / (2.0f * range) * area.getWidth(); };

        // The swing of a medium and of a hard note, centred on rest.
        for (const auto& [reach, alpha] : { std::pair<float, float> { swing * 0.35f, 0.16f }, { swing, 0.08f } })
        {
            g.setColour (traceColour.withAlpha (alpha));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (toX (-reach), area.getY(), toX (reach), area.getBottom()));
        }
        g.setColour (juce::Colours::white.withAlpha (0.25f));
        g.drawVerticalLine ((int) toX (0.0f), area.getY(), area.getBottom());

        juce::Path path;
        for (int i = 0; i <= points; ++i)
        {
            const auto x = area.getX() + area.getWidth() * (float) i / (float) points;
            const auto y = area.getBottom() - (values[(size_t) i] - low) / juce::jmax (1.0e-6f, high - low) * area.getHeight() * 0.9f;
            if (i == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
        }
        g.setColour (traceColour);
        g.strokePath (path, juce::PathStrokeType (1.8f));

        // "rest" under the plot, at the rest line, off the curve.
        if (! compact)
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            g.drawText ("rest", juce::Rectangle<float> (toX (0.0f) - 20.0f, footerArea().getY(), 40.0f, footerArea().getHeight()).toNearestInt(),
                        juce::Justification::centred);
        }
    }

    bool isGranularMode() const
    {
        return modeId.isNotEmpty() && readChoice (modeId) == 3;
    }

    // Picking or dropping a sample switches a wavetable or string oscillator
    // to Sample; a granular one stays granular.
    void switchToSampleMode()
    {
        if (! isSampleMode())
            switchToSampleMode (processorRef, oscIndex, modeId);
    }

    static void switchToSampleMode (IlanaSynthAudioProcessor& processor, int osc, const juce::String& modeParam)
    {
        if (modeParam.isEmpty())
            return;
        if (auto* raw = processor.apvts.getRawParameterValue (modeParam))
            if (const auto current = juce::roundToInt (raw->load()); current == 2 || current == 3)
                return; // (Sample or Granular already: isSampleMode)

        // (Through the processor, so an operator's ratio tuning goes too.)
        if (modeParam == juce::String (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, osc)]) + "_mode")
            processor.setOscillatorMode (osc, OscMode::sample);
        else if (auto* parameter = processor.apvts.getParameter (modeParam))
            HandEdit::set (*parameter, parameter->convertTo0to1 (2.0f));
    }

    // ---- Step 30: zoom, typed positions and the preview note (a plain or multi
    // sample on a full-size display; grains and the small PLAY cards keep their own). ----

    bool hasZoomableSample() const
    {
        if (! isSampleMode() || compact || isGranularMode())
            return false;
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        return sample != nullptr && sample->getNumSamples() >= 2;
    }

    int sampleLength() const
    {
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        return sample != nullptr ? sample->getNumSamples() : 1;
    }

    void setSampleView (SampleRange::View view)
    {
        sampleView = view;
        repaint();
    }

    struct SampleChips { juce::Rectangle<float> zoomOut, zoomIn, play, sliceLabel, sliceLess, sliceMore; };

    // The slice stepper (audit 7): while the sample is sliced by transients or by beat, "SLICES n" with - and +
    // in the header's status line steps the sensitivity (Fewer / Medium / More) or the part count.
    bool hasSliceStepper() const
    {
        if (column || ! hasZoomableSample()) // (a column has no room for it: its menu and All controls do)
            return false;
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        const auto mode = processorRef.getSampleSlices (oscIndex).mode;
        return sample != nullptr && sample->isSliced() && (mode == SampleSlicer::transients || mode == SampleSlicer::equal);
    }

    static constexpr int sliceParts[] { 2, 4, 8, 16, 32, 64 };

    // The slice menu item a step of -1 or +1 stands for, or 0 at the end of the range.
    int sliceStepItem (int direction) const
    {
        const auto slicing = processorRef.getSampleSlices (oscIndex);
        if (slicing.mode == SampleSlicer::transients)
        {
            const auto level = slicing.sensitivity < 0.4f ? 0 : slicing.sensitivity < 0.7f ? 1 : 2;
            const auto target = level + direction;
            return target < 0 || target > 2 ? 0 : target == 0 ? sliceFewerItem : target == 1 ? sliceMediumItem : sliceMoreItem;
        }
        auto index = 0;
        for (int i = 0; i < (int) std::size (sliceParts); ++i)
            if (sliceParts[i] <= slicing.count)
                index = i;
        const auto target = index + direction;
        return target < 0 || target >= (int) std::size (sliceParts) ? 0 : sliceEqualItem + sliceParts[target];
    }

    // The three chips at the header's right: zoom out, zoom in and the
    // preview note.
    SampleChips sampleChips() const
    {
        const auto header = getLocalBounds().toFloat().removeFromTop ((float) headerHeight).reduced (4.0f, 0.0f);
        // (Bigger than they were, 26 x 20: about 11 px of glyph in a 20 x 16
        // chip was a small target and easy to miss, review 21.)
        const auto height = juce::jmin (18.0f, header.getHeight());
        const auto y = header.getY() + (header.getHeight() - height) * 0.5f;
        SampleChips chips;
        // (Wider again, 30 and 36: the header's height is fixed by the plot below it.)
        chips.play = { header.getRight() - 36.0f, y, 36.0f, height };
        chips.zoomIn = { chips.play.getX() - 3.0f - 30.0f, y, 30.0f, height };
        chips.zoomOut = { chips.zoomIn.getX() - 3.0f - 30.0f, y, 30.0f, height };
        if (hasSliceStepper())
        {
            chips.sliceMore = { chips.zoomOut.getX() - 12.0f - 30.0f, y, 30.0f, height };
            chips.sliceLess = { chips.sliceMore.getX() - 3.0f - 30.0f, y, 30.0f, height };
            chips.sliceLabel = { chips.sliceLess.getX() - 4.0f - 76.0f, y, 76.0f, height };
        }
        return chips;
    }

    void paintSampleChips (juce::Graphics& g) const
    {
        const auto chips = sampleChips();
        const auto atMinimum = sampleView.span() <= SampleRange::minSpan (sampleLength()) * 1.001;

        const auto chip = [&g] (juce::Rectangle<float> area, bool lit, bool dim)
        {
            g.setColour (lit ? IlanaTheme::Ui::raised.brighter (0.25f) : IlanaTheme::Ui::raised);
            g.fillRoundedRectangle (area, 3.0f);
            g.setColour ((dim ? IlanaTheme::Ui::text3 : IlanaTheme::Ui::text).withAlpha (dim ? 0.5f : 1.0f));
        };

        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        chip (chips.zoomOut, false, sampleView.isFull());
        g.drawText (juce::String::fromUTF8 ("\xe2\x88\x92"), chips.zoomOut, juce::Justification::centred, false);
        chip (chips.zoomIn, false, atMinimum);
        g.drawText ("+", chips.zoomIn, juce::Justification::centred, false);
        if (! chips.sliceLabel.isEmpty())
        {
            const auto* sample = processorRef.getSampleForOsc (oscIndex);
            g.setColour (IlanaTheme::Ui::text2);
            g.drawText ("SLICES " + juce::String (sample != nullptr ? (int) sample->zones.size() : 0), chips.sliceLabel, juce::Justification::centredRight, false);
            chip (chips.sliceLess, false, sliceStepItem (-1) == 0);
            g.drawText (juce::String::fromUTF8 ("\xe2\x88\x92"), chips.sliceLess, juce::Justification::centred, false);
            chip (chips.sliceMore, false, sliceStepItem (1) == 0);
            g.drawText ("+", chips.sliceMore, juce::Justification::centred, false);
        }
        g.setColour (IlanaTheme::Ui::text);
        chip (chips.play, previewing, false);
        juce::Path triangle;
        const auto centre = chips.play.getCentre();
        triangle.addTriangle (centre.x - 3.5f, centre.y - 4.5f, centre.x - 3.5f, centre.y + 4.5f, centre.x + 4.5f, centre.y);
        g.fillPath (triangle);
    }

    // The preview is the patch itself holding middle C, so START, END, LOOP,
    // the fades and the filter are all heard as they will play.
    void startPreview()
    {
        if (previewing)
            return;
        previewing = true;
        processorRef.triggerPreviewNote (previewNote, true, 0.8f);
        repaint();
    }

    void stopPreview()
    {
        if (! std::exchange (previewing, false))
            return;
        processorRef.triggerPreviewNote (previewNote, false);
        repaint();
    }

    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        if (hasZoomableSample())
        {
            const auto plot = samplePlotArea();
            const auto anchor = (event.position.x - plot.getX()) / juce::jmax (1.0f, plot.getWidth());

            if (event.mods.isCommandDown() || event.mods.isCtrlDown())
            {
                setSampleView (SampleRange::zoomed (sampleView, anchor, std::exp ((double) wheel.deltaY * 3.0), sampleLength()));
                return;
            }

            if (! sampleView.isFull())
            {
                const auto delta = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
                setSampleView (SampleRange::panned (sampleView, -(double) delta * 1.5));
                return;
            }
        }

        juce::Component::mouseWheelMove (event, wheel);
    }

    void mouseMagnify (const juce::MouseEvent& event, float scaleFactor) override
    {
        if (! hasZoomableSample() || scaleFactor <= 0.0f)
        {
            juce::Component::mouseMagnify (event, scaleFactor);
            return;
        }

        const auto plot = samplePlotArea();
        setSampleView (SampleRange::zoomed (sampleView, (event.position.x - plot.getX()) / juce::jmax (1.0f, plot.getWidth()),
                                            (double) scaleFactor, sampleLength()));
    }

    // The parameter and name behind a handle: 1 START, 2 END, 3 LOOP START,
    // 4 LOOP END (roadmap step 27).
    const juce::String& handleParamId (int handle) const
    {
        return handle == 1 ? startId : handle == 2 ? endId : handle == 3 ? loopFromId : loopToId;
    }

    static juce::String handleName (int handle)
    {
        return handle == 1 ? "START" : handle == 2 ? "END" : handle == 3 ? "LOOP START" : "LOOP END";
    }

    // Whether the loop has its own span on the wave: LOOP on and LOOP PTS on.
    bool ownLoopShown() const { return isSampleMode() && ! compact && readPlain (loopId) > 0.5f && readPlain (loopOwnId) > 0.5f; }

    // The loop's span as it plays: the markers held inside START..END.
    SampleRange::Loop shownLoop() const
    {
        return SampleRange::resolveLoop (readPlain (startId), readPlain (endId), readPlain (loopFromId), readPlain (loopToId), 0.0);
    }

    // Roadmap step 28: with SNAP on, a marker jumps to the nearest zero crossing
    // of the wave, within about 12 px of the view (at most 50 ms), so a cut or
    // a loop point does not click.
    float snapToZero (float fraction) const
    {
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        if (sample == nullptr || sample->getNumSamples() < 2 || readPlain (snapId) < 0.5f)
            return fraction;

        const auto frames = sample->getNumSamples();
        const auto plot = samplePlotArea();
        const auto framesPerPixel = sampleView.span() * (double) frames / (double) juce::jmax (1.0f, plot.getWidth());
        const auto radius = juce::jlimit (8, juce::jmax (8, juce::roundToInt (0.05 * sample->sampleRate)), (int) (framesPerPixel * 12.0));
        const auto* left = sample->buffer.getReadPointer (0);
        const auto* right = sample->getNumChannels() > 1 ? sample->buffer.getReadPointer (1) : nullptr;
        const auto snapped = SampleRange::nearestZeroCrossing (left, right, frames, (double) fraction * frames, radius);
        return juce::jlimit (0.0f, 1.0f, (float) (snapped / (double) frames));
    }

    // A handle's position held where it may go: START and END keep a gap,
    // the loop's markers stay between them.
    float clampHandle (int handle, float fraction) const
    {
        const auto gap = sampleGap();
        const auto start = readPlain (startId), end = readPlain (endId);
        const auto loop = shownLoop();
        switch (handle)
        {
            case 1:  return juce::jmin (fraction, end - gap);
            case 2:  return juce::jmax (fraction, start + gap);
            case 3:  return juce::jlimit (start, juce::jmax (start, (float) loop.to - gap), fraction);
            default: return juce::jlimit (juce::jmin (end, (float) loop.from + gap), end, fraction);
        }
    }

    // Type a START or END: milliseconds by default, "s" for seconds, "smp" for
    // sample frames.
    void openPositionEditor (int handle)
    {
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        if (sample == nullptr)
            return;

        const auto& id = handleParamId (handle);
        const auto plot = samplePlotArea();
        const auto x = sampleFractionToX (plot, readPlain (id));

        positionEditor = std::make_unique<juce::TextEditor>();
        auto& editor = *positionEditor;
        editor.setMultiLine (false);
        editor.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
        editor.setColour (juce::TextEditor::backgroundColourId, IlanaTheme::Ui::raised);
        editor.setColour (juce::TextEditor::textColourId, IlanaTheme::Ui::text);
        editor.setColour (juce::TextEditor::outlineColourId, traceColour);
        editor.setColour (juce::TextEditor::focusedOutlineColourId, traceColour);
        editor.setTooltip (handleName (handle) + juce::String (": a time in ms (120), seconds (0.5 s) or sample frames (4410 smp). Return sets it, Escape keeps it."));
        editor.setText (SampleRange::formatPosition (readPlain (id), sample->sampleRate, sample->getNumSamples()), false);

        const auto width = 96, height = 18;
        const auto left = juce::jlimit (plot.getX(), plot.getRight() - (float) width, x - (float) width * 0.5f);
        // (The loop's flags sit a row inside START's and END's.)
        const auto top = handle == 1 ? plot.getY() + 15.0f
                       : handle == 2 ? plot.getBottom() - (float) height - 15.0f
                       : handle == 3 ? plot.getY() + 31.0f
                                     : plot.getBottom() - (float) height - 31.0f;
        editor.setBounds (juce::Rectangle<int> (width, height).withPosition ((int) left, (int) top));

        juce::Component::SafePointer<WaveDisplay> safeThis (this);
        editor.onReturnKey = [safeThis, handle]
        {
            if (safeThis != nullptr)
                safeThis->commitPositionEditor (handle);
        };
        const auto close = [safeThis]
        {
            juce::MessageManager::callAsync ([safeThis]
            {
                if (safeThis != nullptr)
                    safeThis->positionEditor.reset();
            });
        };
        editor.onEscapeKey = close;
        editor.onFocusLost = close;

        addAndMakeVisible (editor);
        editor.grabKeyboardFocus();
        editor.selectAll();
    }

    void commitPositionEditor (int handle)
    {
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        if (positionEditor == nullptr || sample == nullptr)
            return;

        const auto typed = SampleRange::parsePosition (positionEditor->getText(), sample->sampleRate, sample->getNumSamples());
        if (! typed.has_value())
        {
            positionEditor->setColour (juce::TextEditor::textColourId, juce::Colour (0xffff6b6b));
            positionEditor->applyColourToAllText (juce::Colour (0xffff6b6b));
            return;
        }

        setSamplePosition (handle, (float) *typed);
        juce::Component::SafePointer<WaveDisplay> safeThis (this);
        juce::MessageManager::callAsync ([safeThis]
        {
            if (safeThis != nullptr)
                safeThis->positionEditor.reset();
        });
    }

public:
    // START (handle 1), END (2), LOOP START (3) or LOOP END (4) to a position
    // as a fraction of the sample, as a typed entry sets it: one undo step, and the zoom window follows a
    // position that is outside it (the UI test calls this).
    void setSamplePosition (int handle, float fraction)
    {
        const auto id = handleParamId (handle);
        const auto value = clampHandle (handle, snapToZero (fraction));

        processorRef.performEdit (editName(), [this, id, value]
        {
            beginGesture (id);
            setPlain (id, juce::jlimit (0.0f, 1.0f, value));
            endGestures();
        });

        if ((double) value < sampleView.lo || (double) value > sampleView.hi)
            sampleView = SampleRange::centred (sampleView, (double) value);

        repaint();
    }

    // The handle a press at this spot would grab (1 START, 2 END, 3 LOOP START,
    // 4 LOOP END, 0 none), for the UI test.
    int handleAtForTest (float x, float y) const { return sampleHandleAt (x, y); }
    juce::Rectangle<float> samplePlotForTest() const { return samplePlotArea(); }
    float sampleXForTest (double fraction) const { return sampleFractionToX (samplePlotArea(), fraction); }

    // The typed-position box, for the UI test.
    void showPositionEditor (int handle) { openPositionEditor (handle); }

    // The zoom window, for the UI test.
    SampleRange::View getSampleView() const { return sampleView; }
    void zoomSample (double anchor, double factor) { setSampleView (SampleRange::zoomed (sampleView, anchor, factor, sampleLength())); }

private:

    // The sample's plot as drawSample lays it out horizontally.
    juce::Rectangle<float> samplePlotArea() const { return wellArea().reduced (10.0f, compact ? 5.0f : 10.0f); }

    // 1: the START handle, 2: END, 3: LOOP START, 4: LOOP END (the last two
    // only while the loop has its own span), 0: none, for a press at x (within
    // 9 px; the nearer one when several are). Handles sitting on one another
    // (a loop edge at START) go by the height of the press: the flags at the
    // plot's top and bottom are START's and END's.
    int sampleHandleAt (float x, float y = -1.0f) const
    {
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        if (sample == nullptr || sample->getNumSamples() < 2)
            return 0;

        const auto plot = samplePlotArea();
        // (A handle outside the zoomed window can't be grabbed.)
        const auto startX = sampleFractionToX (plot, juce::jlimit (0.0f, 1.0f, readPlain (startId)));
        const auto endX = sampleFractionToX (plot, juce::jlimit (0.0f, 1.0f, readPlain (endId)));
        const auto inside = [&plot] (float handleX) { return handleX >= plot.getX() - 1.0f && handleX <= plot.getRight() + 1.0f; };
        const auto nearStart = inside (startX) ? std::abs (x - startX) : 1.0e9f;
        const auto nearEnd = inside (endX) ? std::abs (x - endX) : 1.0e9f;

        if (ownLoopShown())
        {
            const auto loop = shownLoop();
            const auto loopFromX = sampleFractionToX (plot, loop.from);
            const auto loopToX = sampleFractionToX (plot, loop.to);
            const auto nearFrom = inside (loopFromX) ? std::abs (x - loopFromX) : 1.0e9f;
            const auto nearTo = inside (loopToX) ? std::abs (x - loopToX) : 1.0e9f;
            // The edge flags' rows: START's at the top, END's at the bottom.
            const auto onStartFlag = y < plot.getY() + 15.0f, onEndFlag = y > plot.getBottom() - 15.0f;
            // (The range's edges win on their flags, the loop's anywhere else.)
            const auto bias = [] (bool preferRange) { return preferRange ? 0.0f : 2.0f; };
            const std::array<std::pair<float, int>, 4> candidates { {
                { nearStart + bias (y < 0.0f || onStartFlag), 1 },
                { nearEnd + bias (y < 0.0f || onEndFlag), 2 },
                { nearFrom + 1.0f, 3 },
                { nearTo + 1.0f, 4 } } };
            auto best = candidates[0];
            for (const auto& candidate : candidates)
                if (candidate.first < best.first)
                    best = candidate;
            return best.first > 9.0f ? 0 : best.second;
        }

        if (juce::jmin (nearStart, nearEnd) > 9.0f)
            return 0;
        return nearStart <= nearEnd ? 1 : 2;
    }

    // Where a position (0..1 of the whole sample) sits in the plot, given the
    // zoom window.
    float sampleFractionToX (juce::Rectangle<float> plot, double fraction) const
    {
        return plot.getX() + (float) sampleView.toView (fraction) * plot.getWidth();
    }

    // The least START and END may be apart: 1 % of the sample, or 16 sample
    // frames of a long one (zoomed in, a handle can be placed that close).
    float sampleGap() const
    {
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        return sample == nullptr ? 0.01f : juce::jmin (0.01f, 16.0f / (float) juce::jmax (1, sample->getNumSamples()));
    }

    void setHandleFromX (float x)
    {
        const auto plot = samplePlotArea();
        const auto position = (float) sampleView.fromView (juce::jlimit (0.0f, 1.0f, (x - plot.getX()) / juce::jmax (1.0f, plot.getWidth())));
        // (They never cross: a little of the sample stays between them, and the
        // loop's edges stay between START and END.)
        setPlain (handleParamId (handleDrag), clampHandle (handleDrag, snapToZero (position)));
        repaint();
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (std::exchange (pickerHover, false))
            repaint();
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto overPicker = hasPicker() && pickerArea().expanded (2).contains (event.getPosition());

        if (std::exchange (pickerHover, overPicker) != overPicker)
            repaint();

        if (overPicker)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            return;
        }

        setMouseCursor (isSampleMode() && ! compact && sampleHandleAt (event.position.x, event.position.y) != 0 ? juce::MouseCursor::LeftRightResizeCursor
                                                                                             : juce::MouseCursor::NormalCursor);
    }

    void setPositionFromX (float x)
    {
        const auto plotWidth = (float) juce::jmax (1, getWidth() - 20);

        if (auto* parameter = processorRef.apvts.getParameter (grainPositionId))
            HandEdit::set (*parameter, juce::jlimit (0.0f, 1.0f, (x - 10.0f) / plotWidth));
    }

    void drawGrainCloud (juce::Graphics& g, juce::Rectangle<float> plot, float centreY, float halfHeight) const
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, oscIndex)]);
        // With their routes, as the newest note hears them (the cloud sat
        // at the bare knobs while an LFO or envelope moved them).
        const auto position = juce::jlimit (0.0f, 1.0f, readModulated (grainPositionId));
        const auto spray = readModulated (prefix + "_grain_spray");
        const auto density = readModulated (prefix + "_grain_density");
        const auto size = readModulated (prefix + "_grain_size");
        const auto positionX = plot.getX() + position * plot.getWidth();
        const auto halfSpray = spray * 0.25f * plot.getWidth();

        // The window grains are drawn from.
        const auto band = juce::Rectangle<float> (positionX - halfSpray, plot.getY(), halfSpray * 2.0f, plot.getHeight())
                              .getIntersection (plot);
        g.setColour (traceColour.withAlpha (0.12f));
        g.fillRect (band);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRect (plot.withRight (band.getX()));
        g.fillRect (plot.withLeft (band.getRight()));

        // Grains drifting through it: each lives for a moment, then respawns.
        const auto sounding = processorRef.getActiveVoiceCount() > 0;
        const auto now = liveSeconds;
        const auto count = 6 + (int) (density * 22.0f);
        const auto grainWidth = juce::jlimit (3.0f, 26.0f, size / 500.0f * plot.getWidth() * 0.25f + 3.0f);

        for (int i = 0; i < count; ++i)
        {
            const auto speed = 0.6 + 0.9 * (double) ((i * 37) % 11) / 11.0;
            const auto life = now * speed + (double) i * 0.37;
            const auto cycle = (int) std::floor (life);
            const auto age = (float) (life - (double) cycle);
            const auto hash = (float) ((cycle * 7919 + i * 104729) % 1000) / 1000.0f;
            const auto hashY = (float) ((cycle * 3571 + i * 6007) % 1000) / 1000.0f;
            const auto x = positionX + (hash * 2.0f - 1.0f) * halfSpray + age * grainWidth * 0.5f;
            const auto y = centreY + (hashY * 2.0f - 1.0f) * halfHeight * 0.8f;
            const auto alpha = std::sin (age * juce::MathConstants<float>::pi) * (sounding ? 0.9f : 0.35f);

            g.setColour (traceColour.withAlpha (alpha * 0.5f));
            g.fillRoundedRectangle (juce::Rectangle<float> (grainWidth, 5.0f).withCentre ({ x, y }), 2.5f);
            g.setColour (juce::Colours::white.withAlpha (alpha * 0.8f));
            g.fillEllipse (juce::Rectangle<float> (3.0f, 3.0f).withCentre ({ x, y }));
        }

        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.fillRect (juce::Rectangle<float> (1.5f, plot.getHeight()).withCentre ({ positionX, centreY }));
        g.setColour (traceColour);
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ positionX, plot.getY() + 4.0f }));

        if (readPlain (grainFreezeId) > 0.5f)
        {
            g.setColour (IlanaTheme::Ui::text2);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body));
            g.drawText ("FROZEN", plot.toNearestInt().reduced (4), juce::Justification::topRight);
        }
    }

    void drawSample (juce::Graphics& g) const
    {
        const auto* sample = processorRef.getSampleForOsc (oscIndex);
        auto plot = wellArea().reduced (10.0f, compact ? 5.0f : 10.0f);

        // A multisample's zones under the wave: keys across, velocity up
        // (UI review 7, I7-24).
        // A plain sample shows its map too: one box, every key and velocity
        // (S13-1); granular mode reads a position, not zones.
        if (sample != nullptr && sample->getNumSamples() >= 2 && ! compact && ! isGranularMode() && plot.getHeight() > 80.0f)
            drawZones (g, *sample, plot.removeFromBottom (juce::jmin (64.0f, plot.getHeight() * 0.3f)));

        if (sample == nullptr || sample->getNumSamples() < 2)
        {
            if (compact)
            {
                g.setColour (IlanaTheme::Ui::text3);
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
                IlanaTheme::drawFitted (g, "Drop a sample", wellArea().toNearestInt().reduced (6), juce::Justification::centred, 2);
                return;
            }

            // A drop zone that looks like one (S13-1): a dashed edge, the
            // hint, and LOAD... drawn as the button a click on it acts as.
            const auto well = wellArea().reduced (6.0f);

            // A ghost of the wave a sample would draw, so the well is a
            // picture first and a prompt second (review 14, S14-3).
            {
                juce::Path ghost;
                const auto ghostArea = well.reduced (10.0f, 14.0f);
                const auto columns = juce::jmax (2, (int) ghostArea.getWidth() / 2);
                for (int i = 0; i < columns; ++i)
                {
                    const auto t = (float) i / (float) (columns - 1);
                    const auto envelope = std::exp (-3.2f * t) * (0.55f + 0.45f * std::sin (t * 23.0f)) + 0.04f;
                    const auto amplitude = envelope * std::abs (std::sin (t * 410.0f) * 0.7f + std::sin (t * 97.0f) * 0.3f);
                    const auto x = ghostArea.getX() + t * ghostArea.getWidth();
                    ghost.startNewSubPath (x, ghostArea.getCentreY() - amplitude * ghostArea.getHeight() * 0.45f);
                    ghost.lineTo (x, ghostArea.getCentreY() + amplitude * ghostArea.getHeight() * 0.45f);
                }
                g.setColour (traceColour.withAlpha (0.14f));
                g.strokePath (ghost, juce::PathStrokeType (1.2f));
            }

            juce::Path outline, dashed;
            outline.addRoundedRectangle (well, 8.0f);
            const float dashes[] { 5.0f, 4.0f };
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
            g.setColour (IlanaTheme::Ui::text3.withAlpha (0.8f));
            g.fillPath (dashed);

            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body));
            // (A hint, so a sentence: UI review 9, I9-22.)
            // (Hint and button as one group, centred in the zone: 40 + 8 + 28 high.)
            const auto group = well.withSizeKeepingCentre (well.getWidth(), 76.0f);
            const auto hint = group.withHeight (40.0f).reduced (10.0f, 0.0f);
            // A patch whose file moved says so, instead of looking like an empty slot.
            const auto lost = processorRef.getMissingSamples();
            const auto lostHere = std::find_if (lost.begin(), lost.end(), [this] (const auto& entry) { return entry.osc == oscIndex; });
            IlanaTheme::drawFitted (g, lostHere != lost.end() ? "Missing file: " + SamplePaths::fileNameOf (lostHere->path)
                                                              : juce::String ("Drop a .wav or .sfz here"),
                                    hint.toNearestInt(), juce::Justification::centred, 2);
            const auto pill = juce::Rectangle<float> (110.0f, 28.0f).withCentre ({ well.getCentreX(), group.getBottom() - 14.0f });
            g.setColour (IlanaTheme::Ui::raised);
            g.fillRoundedRectangle (pill, 6.0f);
            g.setColour (IlanaTheme::Ui::text);
            g.drawText ("LOAD...", pill, juce::Justification::centred);
            return;
        }

        // The time ruler under the wave (seconds, ticks where they are 70 px
        // apart or more), as a sample editor has it (S14-4).
        if (! compact && ! isGranularMode() && plot.getHeight() > 80.0f)
        {
            const auto ruler = plot.removeFromBottom (12.0f);
            const auto total = (double) sample->getNumSamples() / juce::jmax (1.0, sample->sampleRate);
            // (Zoomed in, the ruler covers the window only, down to 0.1 ms ticks.)
            const auto visible = total * sampleView.span();
            const auto first = total * sampleView.lo;
            auto step = 0.0001;
            for (const auto candidate : { 0.0001, 0.0002, 0.0005, 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 60.0 })
            {
                step = candidate;
                if (candidate / visible * (double) plot.getWidth() >= 70.0)
                    break;
            }
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            for (double t = std::ceil (first / step - 1.0e-9) * step; t <= first + visible + 1.0e-9; t += step)
            {
                const auto x = plot.getX() + (float) ((t - first) / visible) * plot.getWidth();
                g.setColour (IlanaTheme::Ui::text3.withAlpha (0.6f));
                g.fillRect (x, ruler.getY(), 1.0f, 4.0f);
                const auto text = step < 0.001 ? juce::String (t * 1000.0, 1) + " ms"
                                  : step < 1.0 ? juce::String (juce::roundToInt ((float) (t * 1000.0))) + " ms"
                                               : juce::String (t, step == std::floor (step) ? 0 : 1) + " s";
                if (x + 44.0f < plot.getRight())
                    g.drawText (text, juce::Rectangle<float> (x + 3.0f, ruler.getY(), 44.0f, ruler.getHeight()), juce::Justification::centredLeft, false);
            }
        }

        const auto start = juce::jlimit (0.0f, 1.0f, readPlain (startId));
        const auto end = juce::jlimit (0.0f, 1.0f, readPlain (endId));
        const auto fadeIn = juce::jlimit (0.0f, 1.0f, readPlain (fadeInId));
        const auto fadeOut = juce::jlimit (0.0f, 1.0f, readPlain (fadeOutId));
        const auto reverse = readPlain (reverseId) > 0.5f;
        const auto loop = readPlain (loopId) > 0.5f;

        const auto numSamples = sample->getNumSamples();
        const auto width = juce::jmax (2, (int) plot.getWidth());
        const auto centreY = plot.getCentreY();
        const auto halfHeight = plot.getHeight() * 0.42f;

        if (cachedSample != sample || cachedSampleEpoch != processorRef.getSampleEpoch() || (int) cachedPeaks.size() != width
            || cachedView.lo != sampleView.lo || cachedView.hi != sampleView.hi)
        {
            cachedSample = sample;
            cachedSampleEpoch = processorRef.getSampleEpoch();
            cachedView = sampleView;
            cachedPeaks.assign ((size_t) width, 0.0f);

            for (int x = 0; x < width; ++x)
            {
                const auto from = juce::jlimit (0, numSamples - 1, (int) (sampleView.fromView ((double) x / (double) width) * (double) numSamples));
                const auto to = juce::jmin (numSamples, juce::jmax (from + 1, (int) (sampleView.fromView ((double) (x + 1) / (double) width) * (double) numSamples) + 1));
                auto peak = 0.0f;

                for (int i = from; i < to; ++i)
                {
                    const auto value = sample->buffer.getSample (0, i)
                                       + (sample->getNumChannels() > 1 ? sample->buffer.getSample (1, i) : 0.0f);
                    peak = juce::jmax (peak, std::abs (value * 0.5f));
                }

                cachedPeaks[(size_t) x] = peak;
            }
        }

        juce::Path path;

        for (int x = 0; x < width; ++x)
        {
            const auto px = plot.getX() + (float) x;
            const auto py = centreY - cachedPeaks[(size_t) x] * halfHeight;

            if (x == 0)
                path.startNewSubPath (px, py);
            else
                path.lineTo (px, py);
        }

        g.setColour (traceColour.withAlpha (0.8f));
        g.strokePath (path, juce::PathStrokeType (1.2f));

        juce::Path mirrored;

        for (int x = 0; x < width; ++x)
        {
            const auto px = plot.getX() + (float) x;
            const auto py = centreY + cachedPeaks[(size_t) x] * halfHeight;

            if (x == 0)
                mirrored.startNewSubPath (px, py);
            else
                mirrored.lineTo (px, py);
        }

        g.setColour (traceColour.withAlpha (0.35f));
        g.strokePath (mirrored, juce::PathStrokeType (1.0f));

        if (isGranularMode())
        {
            drawGrainCloud (g, plot, centreY, halfHeight);

            if (! compact)
                drawHeaderText (g, sample->name, (reverse ? "REV " : "") + juce::String::fromUTF8 ("grains \xc2\xb7 drag to move"));

            return;
        }

        const auto startX = sampleFractionToX (plot, start);
        const auto endX = sampleFractionToX (plot, end);

        // (Zoomed in, a handle or marker can lie outside the window: everything
        // from here on is clipped to the plot.)
        g.saveState();
        g.reduceClipRegion (plot.getSmallestIntegerContainer());

        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getY(), juce::jmax (0.0f, startX - plot.getX()), plot.getHeight()));
        g.fillRect (juce::Rectangle<float> (endX, plot.getY(), juce::jmax (0.0f, plot.getRight() - endX), plot.getHeight()));

        // With LOOP PTS (roadmap step 27) the loop has its own span between
        // START and END: only that span is lit, the attack before it plays once.
        const auto ownLoop = loop && ownLoopShown();
        const auto ownSpan = shownLoop();
        const auto loopFromX = sampleFractionToX (plot, ownSpan.from);
        const auto loopToX = sampleFractionToX (plot, ownSpan.to);

        // While it loops, the loop's span is lit and the handles say LOOP.
        if (loop && ! compact)
        {
            g.setColour (traceColour.withAlpha (ownLoop ? 0.16f : 0.10f));
            if (ownLoop)
                g.fillRect (juce::Rectangle<float> (loopFromX, plot.getY(), juce::jmax (0.0f, loopToX - loopFromX), plot.getHeight()));
            else
                g.fillRect (juce::Rectangle<float> (startX, plot.getY(), juce::jmax (0.0f, endX - startX), plot.getHeight()));
        }

        // The crossfade at the loop seam: a ramp up to the loop end (its width is what the voice
        // blends, a half of CROSSFADE of the loop), lit stronger toward the seam.
        if (loop && ! compact)
        {
            const auto share = juce::jlimit (0.0f, 1.0f, readPlain (xfadeId));
            const auto from = ownLoop ? loopFromX : startX, to = ownLoop ? loopToX : endX;
            const auto width = share * 0.5f * (to - from);
            if (width > 1.0f)
            {
                const auto zone = reverse ? juce::Rectangle<float> (from, plot.getY(), width, plot.getHeight())
                                          : juce::Rectangle<float> (to - width, plot.getY(), width, plot.getHeight());
                g.setGradientFill (juce::ColourGradient (traceColour.withAlpha (reverse ? 0.55f : 0.0f), zone.getX(), 0.0f,
                                                         traceColour.withAlpha (reverse ? 0.0f : 0.55f), zone.getRight(), 0.0f, false));
                g.fillRect (zone);
            }
        }

        g.setColour (juce::Colours::white.withAlpha (0.55f));
        g.fillRect (juce::Rectangle<float> (1.5f, plot.getHeight()).withCentre ({ startX, centreY }));
        g.fillRect (juce::Rectangle<float> (1.5f, plot.getHeight()).withCentre ({ endX, centreY }));

        // Where a route has moved START or END now (the newest note's): a
        // dashed line in the trace colour beside the handle, which stays on
        // the knob for dragging (the region ignored its routes).
        for (const auto& [id, plain] : { std::pair<juce::String, float> { startId, start }, { endId, end } })
            if (const auto moved = juce::jlimit (0.0f, 1.0f, readModulated (id)); std::abs (moved - plain) > 0.002f)
            {
                const auto x = sampleFractionToX (plot, moved);
                const float dashes[] { 4.0f, 3.0f };
                g.setColour (traceColour.withAlpha (0.85f));
                g.drawDashedLine ({ x, plot.getY(), x, plot.getBottom() }, dashes, 2, 1.5f);
            }

        // The two handles, flags on the lines you can drag (S14-4).
        if (! compact && plot.getHeight() > 60.0f)
        {
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            const auto startName = loop && ! ownLoop ? juce::String ("LOOP START") : juce::String ("START");
            const auto endName = loop && ! ownLoop ? juce::String ("LOOP END") : juce::String ("END");
            const auto startWidth = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), startName) + 10.0f;
            const auto endWidth = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), endName) + 10.0f;
            const auto startFlag = juce::Rectangle<float> (startX, plot.getY(), startWidth, 13.0f);
            const auto endFlag = juce::Rectangle<float> (endX - endWidth, plot.getBottom() - 13.0f, endWidth, 13.0f);
            for (const auto& [flag, name] : { std::pair<juce::Rectangle<float>, juce::String> { startFlag, startName }, { endFlag, endName } })
            {
                g.setColour (juce::Colours::white.withAlpha (0.8f));
                g.fillRoundedRectangle (flag, 2.0f);
                g.setColour (juce::Colours::black.withAlpha (0.8f));
                g.drawText (name, flag, juce::Justification::centred, false);
            }
        }

        // A multisample region's own sustain loop (SF2 / SFZ loop points, the
        // ones the voice wraps at): dashed lines and flags while LOOP is on
        // (S15-4). Display only.
        if (ownLoop)
        {
            // The loop's own edges: solid lines in the trace colour, flags a
            // row inside START's and END's.
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            for (const auto& [x, name, leftOf] : { std::tuple<float, juce::String, bool> { loopFromX, "LOOP START", false }, { loopToX, "LOOP END", true } })
            {
                g.setColour (traceColour.withAlpha (0.95f));
                g.fillRect (juce::Rectangle<float> (1.5f, plot.getHeight()).withCentre ({ x, centreY }));
                if (plot.getHeight() > 60.0f)
                {
                    const auto width = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name) + 10.0f;
                    const auto top = leftOf ? plot.getBottom() - 29.0f : plot.getY() + 16.0f;
                    const auto flag = juce::Rectangle<float> (leftOf ? x - width : x, top, width, 13.0f);
                    g.fillRoundedRectangle (flag, 2.0f);
                    g.setColour (juce::Colours::black.withAlpha (0.8f));
                    g.drawText (name, flag, juce::Justification::centred, false);
                }
            }
        }
        else if (loop && ! compact && ! sample->zones.empty() && numSamples > 1)
            if (const auto* zone = sample->zoneFor (60, 100); zone != nullptr && zone->loop && zone->loopEnd > zone->loopStart)
            {
                const auto inX = sampleFractionToX (plot, juce::jlimit (0.0f, 1.0f, (float) zone->loopStart / (float) numSamples));
                const auto outX = sampleFractionToX (plot, juce::jlimit (0.0f, 1.0f, (float) zone->loopEnd / (float) numSamples));
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
                for (const auto& [x, name, leftOf] : { std::tuple<float, juce::String, bool> { inX, "LOOP IN", false }, { outX, "LOOP OUT", true } })
                {
                    const float dashes[] { 3.0f, 3.0f };
                    g.setColour (traceColour.withAlpha (0.95f));
                    g.drawDashedLine (juce::Line<float> (x, plot.getY(), x, plot.getBottom()), dashes, 2, 1.5f);
                    if (plot.getHeight() > 60.0f)
                    {
                        const auto width = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name) + 10.0f;
                        const auto flag = juce::Rectangle<float> (leftOf ? x - width : x, plot.getY() + 16.0f, width, 13.0f);
                        g.fillRoundedRectangle (flag, 2.0f);
                        g.setColour (juce::Colours::black.withAlpha (0.8f));
                        g.drawText (name, flag, juce::Justification::centred, false);
                    }
                }
            }

        // Step 32: the slices, a line at each cut with its number and key.
        if (sample->isSliced() && ! compact && sample->sliceStarts.size() > 2)
            drawSlices (g, *sample, plot);

        if (fadeIn > 0.001f)
        {
            juce::Path fadePath;
            fadePath.startNewSubPath (startX, centreY + halfHeight);
            fadePath.lineTo (startX + fadeIn * (endX - startX), centreY - halfHeight);
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            g.strokePath (fadePath, juce::PathStrokeType (1.0f));
        }

        if (fadeOut > 0.001f)
        {
            juce::Path fadePath;
            fadePath.startNewSubPath (endX - fadeOut * (endX - startX), centreY - halfHeight);
            fadePath.lineTo (endX, centreY + halfHeight);
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            g.strokePath (fadePath, juce::PathStrokeType (1.0f));
        }

        const auto playPosition = processorRef.getSamplePosition (oscIndex);

        if (playPosition >= 0.0f)
        {
            const auto cursorX = sampleFractionToX (plot, playPosition);
            const auto readIndex = juce::jlimit (0, numSamples - 1, (int) (playPosition * (float) numSamples));
            const auto readValue = sample->buffer.getSample (0, readIndex)
                                   + (sample->getNumChannels() > 1 ? sample->buffer.getSample (1, readIndex) : 0.0f);
            const auto cursorY = juce::jlimit (plot.getY(), plot.getBottom(),
                                               centreY - readValue * 0.5f * halfHeight);

            g.setColour (juce::Colours::white.withAlpha (0.3f));
            g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withCentre ({ cursorX, centreY }));

            const auto pulse = 0.6f + 0.4f * std::sin ((float) liveSeconds * 6.0f);
            g.setColour (traceColour.withAlpha (0.22f * pulse));
            g.fillEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre ({ cursorX, cursorY }));

            g.setColour (juce::Colours::white);
            g.fillEllipse (juce::Rectangle<float> (5.5f, 5.5f).withCentre ({ cursorX, cursorY }));
        }

        g.restoreState();

        if (! compact)
        {
            paintSampleChips (g);
            const auto allChips = sampleChips();
            const auto chipsWidth = getLocalBounds().toFloat().getRight() - (allChips.sliceLabel.isEmpty() ? allChips.zoomOut : allChips.sliceLabel).getX() + 4.0f;
            drawHeaderText (g, column ? juce::String() : sample->name, column ? juce::String() : (sample->zones.size() > 1 ? juce::String ((int) sample->zones.size())
                                                                               + juce::String::fromUTF8 (sample->isSliced() ? " slices \xc2\xb7 " : " zones \xc2\xb7 ")
                                                                           : juce::String())
                                                 + (reverse ? juce::String::fromUTF8 ("reversed \xc2\xb7 ") : juce::String()) + juce::String (loop ? "loop" : "1-shot"),
                            chipsWidth, sample->loadWarning.isNotEmpty() ? juce::String ("PARTLY LOADED") : juce::String(), true);
        }
    }

    // The zones as boxes on a keyboard strip: the used key range across
    // (octave lines, C notes named), velocity up; the zone middle C plays
    // lit.
    void drawZones (juce::Graphics& g, const SampleData& sample, juce::Rectangle<float> area) const
    {
        // A plain sample is one zone over every key and velocity.
        std::vector<SampleZone> plain;
        if (sample.zones.empty())
            plain.emplace_back();
        const auto& zones = sample.zones.empty() ? plain : sample.zones;

        auto low = 127, high = 0;
        for (const auto& zone : zones)
        {
            low = juce::jmin (low, zone.loKey);
            high = juce::jmax (high, zone.hiKey);
        }
        low = juce::jmax (0, low - low % 12);
        high = juce::jmin (127, high + (11 - high % 12));

        area.removeFromTop (6.0f);
        const auto labels = area.removeFromBottom (11.0f);
        g.setColour (juce::Colours::black.withAlpha (0.3f));
        g.fillRoundedRectangle (area, 3.0f);
        const auto keyWidth = area.getWidth() / (float) juce::jmax (1, high - low + 1);
        const auto xOf = [&] (int key) { return area.getX() + (float) (key - low) * keyWidth; };

        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
        // A name every octave when they fit, else every second or fourth, so none runs into the next.
        const auto nameWidth = (float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), "C-2") + 6.0f;
        const auto stride = juce::jmax (1, (int) std::ceil (nameWidth / juce::jmax (1.0f, 12.0f * keyWidth)));
        auto octave = 0;
        for (int key = low; key <= high; key += 12, ++octave)
        {
            g.setColour (juce::Colours::white.withAlpha (0.1f));
            g.fillRect (xOf (key), area.getY(), 1.0f, area.getHeight());
            if (octave % stride != 0)
                continue;
            g.setColour (IlanaTheme::Ui::text3);
            g.drawText (juce::MidiMessage::getMidiNoteName (key, true, true, 3), juce::Rectangle<float> (xOf (key) + 2.0f, labels.getY(), 40.0f, labels.getHeight()),
                        juce::Justification::centredLeft, false);
        }

        const auto* middle = sample.zones.empty() ? &zones.front() : sample.zoneFor (60, 100);
        for (const auto& zone : zones)
        {
            const auto box = juce::Rectangle<float> (xOf (zone.loKey), area.getBottom() - area.getHeight() * (float) zone.hiVel / 127.0f,
                                                     (float) (zone.hiKey - zone.loKey + 1) * keyWidth,
                                                     area.getHeight() * (float) (zone.hiVel - zone.loVel + 1) / 127.0f).reduced (0.5f);
            g.setColour (traceColour.withAlpha (&zone == middle ? 0.55f : 0.22f));
            g.fillRect (box);
            g.setColour (traceColour.withAlpha (0.8f));
            g.drawRect (box, 1.0f);

            // The root note: where the sample plays at its own pitch (review
            // 11, S11-10).
            const auto root = juce::roundToInt ((float) zone.rootNote);
            if (! sample.zones.empty() && root >= low && root <= high)
            {
                const auto x = xOf (root) + keyWidth * 0.5f;
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                g.fillEllipse (x - 2.0f, box.getBottom() - 5.0f, 4.0f, 4.0f);
            }
        }
    }

    int resolveTableIndex() const
    {
        const auto choice = readChoice (tableId);

        if (! subTableMapping)
            return choice;

        if (choice == 0)
        {
            const auto shape = (int) readPlain (shapeId);
            return shape == 0 ? 8 : (shape == 1 ? 6 : 10);
        }

        if (choice <= 3)
            return choice == 1 ? 8 : (choice == 2 ? 6 : 10);

        return choice - 4;
    }

    // Whether the frame playing is another than the knob's (modulated): only
    // then does the caption add "playing" (V12-28).
    bool frameIsMoving (int frames) const
    {
        return std::abs (displayedFrame - readValue (frameId)) * (float) juce::jmax (0, frames - 1) >= 0.5f;
    }

    static juce::String frameText (int frames, float position, bool playingNow = true)
    {
        // (The frame playing now, modulation included; the FRAME knob is the
        // set value: S9-12. One caption, "frame 6 of 64", with ", playing" only when modulation moves it off the knob: S10-6, V12-28.)
        return "frame " + juce::String (juce::roundToInt (position * (float) juce::jmax (0, frames - 1)) + 1)
               + " of " + juce::String (frames) + (playingNow ? ", playing" : "");
    }

    // Where the cycle sits in the table (after modulation, gliding): a slim
    // scrubber along the plot's foot (the readout is under the plot, in
    // paintChrome, so it never covers the trace: UI review 6, V21).
    void drawFramePosition (juce::Graphics& g, int frames, float position, juce::Rectangle<float> plot) const
    {
        if (frames <= 1)
            return;

        const auto track = juce::Rectangle<float> (plot.getX(), plot.getBottom() - 2.0f, plot.getWidth(), 2.0f);
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.fillRoundedRectangle (track, 1.0f);
        g.setColour (traceColour.withAlpha (0.45f));
        g.fillRoundedRectangle (track.withWidth (track.getWidth() * position), 1.0f);
        g.setColour (traceColour);
        g.fillRoundedRectangle (juce::Rectangle<float> (10.0f, 4.0f).withCentre ({ track.getX() + track.getWidth() * position, track.getCentreY() }), 2.0f);

        drawFrameRoutes (g, track);
    }

    // The routes into this oscillator's FRAME: each one a band on the scrubber in its source's colour, reaching as far as
    // the route's depth moves the frame, with a handle at the far end to drag (ilana, 2026-10-21).
    struct FrameRoute
    {
        int slot = -1;
        Mod::Slot data;
    };

    std::vector<FrameRoute> frameRoutes() const
    {
        std::vector<FrameRoute> routes;
        const auto destination = frameDestination();

        if (destination == Mod::Destination::None)
            return routes;

        for (int slot = 0; slot < Mod::maxSlots && routes.size() < 4; ++slot)
        {
            const auto data = processorRef.readModSlot (slot);
            if (data.source != Mod::Source::None && data.destination == (int) destination && ! data.bypass)
                routes.push_back ({ slot, data });
        }

        return routes;
    }

    // Where the route's far end sits on the frame axis (0..1): the set frame plus or minus its depth.
    static float routeReach (const Mod::Slot& data, float frame)
    {
        const auto reach = data.polarity == Mod::Polarity::Negative ? frame - data.depth
                           : Mod::isBipolarRoute (data)             ? frame + std::abs (data.depth)
                                                                    : frame + data.depth;
        return juce::jlimit (0.0f, 1.0f, reach);
    }

    juce::Rectangle<float> frameTrack() const
    {
        if (column)
            return getLocalBounds().toFloat().removeFromBottom (9.0f).withHeight (3.0f).reduced ((float) IlanaTheme::Space::s12, 0.0f); // off-grid
        const auto plot = wellArea().reduced (10.0f, compact ? 5.0f : 10.0f);
        return { plot.getX(), plot.getBottom() - 2.0f, plot.getWidth(), 2.0f };
    }

    bool frameTrackShown() const;

    void drawFrameRoutes (juce::Graphics& g, juce::Rectangle<float> track) const;

    // The slot whose handle is under the pointer, else -1.
    int routeHandleAt (juce::Point<float> position) const;

    void setRouteDepthFromX (float x)
    {
        const auto track = frameTrack();
        const auto frame = juce::jlimit (0.0f, 1.0f, readValue (frameId));
        const auto data = processorRef.readModSlot (routeDragSlot);
        const auto along = (x - track.getX()) / juce::jmax (1.0f, track.getWidth()) - frame;
        const auto depth = data.polarity == Mod::Polarity::Negative ? -along : Mod::isBipolarRoute (data) ? std::abs (along) : along;
        const ParameterEchoGuard::HandScope hand; // (a depth drag: the editor's own write, ParameterEchoGuard)
        processorRef.setModSlotValue (routeDragSlot, "amt", juce::jlimit (-1.0f, 1.0f, depth));
        repaint();
    }

    // The parameter with whatever modulates it right now (LFOs, envelopes,
    // macros), as the voices hear it: the picture of the warp follows a
    // modulated WARP amount (ilana, 2026-10-10: warp modulation didn't
    // animate the oscillator display).
    float readModulated (const juce::String& id) const
    {
        const auto plain = readPlain (id);

        if (const auto config = modRingConfigFor (id); config.destination != 0)
            if (const auto* parameter = processorRef.apvts.getParameter (id))
            {
                return config.modulated (parameter->getNormalisableRange(), plain, processorRef.getModDisplay (config.destination));
            }

        return plain;
    }

    // Changes whenever a modulated warp amount moves enough to redraw.
    juce::uint64 warpSignature() const
    {
        const auto stages = readWarp();
        auto signature = IlanaAnim::phaseSignature (stages.amount1, 11) ^ IlanaAnim::phaseSignature (stages.amount2, 12)
                         ^ IlanaAnim::phaseSignature (stages.fmAmount, 14) ^ IlanaAnim::phaseSignature (stages.noiseAmount, 15)
                         ^ IlanaAnim::phaseSignature (stages.ringAmount1, 16) ^ IlanaAnim::phaseSignature (stages.ringAmount2, 17);

        // The spectral warp redraws when its (modulated) amount moves a step
        // of the grid the oscillator builds a moving amount on.
        if (const auto spectral = readSpectral(); spectral.mode > 0)
            signature ^= IlanaAnim::phaseSignature ((float) spectral.step / (float) SpectralCache::fineSteps, 13)
                         ^ (juce::uint64) spectral.mode * 0x9e3779b97f4a7c15ull;

        // SYNC 2 TO 1 draws OSC 2 against OSC 1's cycle at their pitch ratio.
        signature ^= IlanaAnim::phaseSignature (stages.syncRatio * 0.125f, 18);

        // A sample's routed START / END, a grain cloud's routed knobs.
        if (startId.isNotEmpty())
            signature ^= IlanaAnim::phaseSignature (readModulated (startId), 19) ^ IlanaAnim::phaseSignature (readModulated (endId), 20);
        if (grainPositionId.isNotEmpty())
        {
            const juce::String prefix (oscPrefix());
            signature ^= IlanaAnim::phaseSignature (readModulated (grainPositionId), 23)
                         ^ IlanaAnim::phaseSignature (readModulated (prefix + "_grain_spray"), 24)
                         ^ IlanaAnim::phaseSignature (readModulated (prefix + "_grain_density"), 25);
        }
        return signature;
    }

    // ----- The shown cycle -----------------------------------------------
    // ilana 2026-11-20: "spectral warps in oscillator are not animated in the
    // illustration". The picture used to show the warped table the audio
    // thread's cache had last finished (built in the background from the knob
    // without its modulation, OSC 4-6 read OSC 3's), so a sweep froze, lagged
    // a step behind the knob or never showed an LFO. Now the display warps the
    // frames it shows itself, at the live amount, and caches them: one or two
    // frames (two FFTs each) when the amount moves, nothing while it holds.

    struct SpectralShown
    {
        int mode = 0, step = 0; // step on SpectralCache's 256-step grid
        bool operator== (const SpectralShown& other) const { return mode == other.mode && step == other.step; }
    };

    // The spectral warp the oscillator plays, with its modulation (mode 0: none).
    SpectralShown readSpectral() const
    {
        if (subTableMapping || (modeId.isNotEmpty() && ! OscMode::playsWavetable (readChoice (modeId))))
            return {};

        const auto prefix = oscPrefix();
        const auto mode = readChoice (prefix + "_spectral");

        if (mode <= SpectralWarp::Off || mode >= SpectralWarp::Count)
            return {};

        return { mode, juce::roundToInt (juce::jlimit (0.0f, 1.0f, readModulated (prefix + "_spectral_amt")) * (float) SpectralCache::fineSteps) };
    }

    juce::String oscPrefix() const
    {
        return OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, oscIndex)];
    }

    // A cycle of frameSize samples as a frame row (the cycle at [1..frameSize], wrapped guards around it).
    static void toRow (const float* cycle, std::vector<float>& row)
    {
        constexpr auto size = Wavetable::frameSize;
        row.resize ((size_t) size + 3);
        std::copy (cycle, cycle + size, row.begin() + 1);
        row[0] = row[(size_t) size];
        row[(size_t) size + 1] = row[1];
        row[(size_t) size + 2] = row[2];
    }

    juce::dsp::FFT& displayFft() const
    {
        if (fft == nullptr)
            fft = std::make_unique<juce::dsp::FFT> (11);

        return *fft;
    }

    // One frame of the table as the oscillator plays it (through the spectral
    // warp when one is on), as a frame row. Warped rows are owned copies, so
    // nothing here points into a table that may be replaced.
    const float* frameRow (const Wavetable* table, int frame) const
    {
        const auto numFrames = table->getNumFrames();
        frame = juce::jlimit (0, numFrames - 1, frame);
        const auto spectral = readSpectral();

        if (spectral.mode == 0)
            return table->getFrameData (0, frame);

        ++rowClock;
        WarpedRow* oldest = &warpedRows[0];

        for (auto& entry : warpedRows)
        {
            if (entry.table == table && entry.numFrames == numFrames && entry.frame == frame && entry.spectral == spectral)
            {
                entry.used = rowClock;
                return entry.row.data();
            }

            if (entry.used < oldest->used)
                oldest = &entry;
        }

        const auto cycle = SpectralWarp::warpOneFrame (*table, frame, spectral.mode,
                                                       (float) spectral.step / (float) SpectralCache::fineSteps, displayFft());
        toRow (cycle.data(), oldest->row);
        oldest->table = table;
        oldest->numFrames = numFrames;
        oldest->frame = frame;
        oldest->spectral = spectral;
        oldest->used = rowClock;
        return oldest->row.data();
    }

    // The cycle at a FRAME position as the oscillator reads it: FRAME BLEND
    // between the two frames around it (Crossfade mixes them, Spectral glides
    // their harmonics, Stepped holds the nearest), each through the spectral warp.
    const float* shownCycle (const Wavetable* table, float position) const
    {
        const auto numFrames = table->getNumFrames();
        const auto scaled = juce::jlimit (0.0f, 1.0f, position) * (float) (numFrames - 1);
        const auto blend = subTableMapping ? FrameBlend::stepped
                                           : juce::jlimit (0, FrameBlend::count - 1, readChoice (oscPrefix() + "_frame_blend"));

        if (blend == FrameBlend::stepped || numFrames < 2)
            return frameRow (table, juce::jmin ((int) (scaled + 0.5f), numFrames - 1));

        const auto frame0 = juce::jmin ((int) scaled, numFrames - 1);
        const auto frame1 = juce::jmin (frame0 + 1, numFrames - 1);
        // (Steps of 1/256 of a gap: finer than a pixel of the trace.)
        const auto frac = (float) juce::roundToInt ((scaled - (float) frame0) * 256.0f) / 256.0f;

        if (frame0 == frame1 || frac <= 0.0f)
            return frameRow (table, frame0);

        if (frac >= 1.0f)
            return frameRow (table, frame1);

        const auto spectral = readSpectral();

        if (blendedRow.table == table && blendedRow.numFrames == numFrames && blendedRow.frame == frame0 && blendedRow.frac == frac
            && blendedRow.blend == blend && blendedRow.spectral == spectral)
            return blendedRow.row.data();

        const auto* a = frameRow (table, frame0);
        const auto* b = frameRow (table, frame1);

        if (blend == FrameBlend::spectral)
        {
            const auto cycle = Wavetable::spectralBlendFrame (a, b, frac);
            toRow (cycle.data(), blendedRow.row);
        }
        else
        {
            blendedRow.row.resize ((size_t) Wavetable::frameSize + 3);

            for (size_t i = 0; i < blendedRow.row.size(); ++i)
                blendedRow.row[i] = a[i] + (b[i] - a[i]) * frac;
        }

        blendedRow.table = table;
        blendedRow.numFrames = numFrames;
        blendedRow.frame = frame0;
        blendedRow.frac = frac;
        blendedRow.blend = blend;
        blendedRow.spectral = spectral;
        return blendedRow.row.data();
    }

    // Every frame for the 3D stack. Under a spectral warp the stack is warped
    // as a whole (one warpTable's worth of FFTs), so while the amount moves it
    // catches up at most every 150 ms; the front frame is always live
    // (frameRow), and the timer redraws once more when the stack is behind.
    std::vector<const float*> waterfallRows (const Wavetable* table) const
    {
        const auto numFrames = table->getNumFrames();
        const auto spectral = readSpectral();
        std::vector<const float*> rows ((size_t) numFrames);

        if (spectral.mode == 0)
        {
            waterfall.table = nullptr;

            for (int frame = 0; frame < numFrames; ++frame)
                rows[(size_t) frame] = table->getFrameData (0, frame);

            return rows;
        }

        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto stale = waterfall.table != table || waterfall.numFrames != numFrames || waterfall.spectral.mode != spectral.mode;

        if (stale || (! (waterfall.spectral == spectral) && now - waterfall.builtAt >= 150.0))
        {
            // As SpectralWarp::warpTable: one random sequence through the frames in order.
            juce::Random random (1234);
            waterfall.rows.resize ((size_t) numFrames);

            for (int frame = 0; frame < numFrames; ++frame)
            {
                const auto cycle = SpectralWarp::warpFrame (table->getFrameData (0, frame), spectral.mode,
                                                            (float) spectral.step / (float) SpectralCache::fineSteps, displayFft(), random);
                toRow (cycle.data(), waterfall.rows[(size_t) frame]);
            }

            waterfall.table = table;
            waterfall.numFrames = numFrames;
            waterfall.spectral = spectral;
            waterfall.builtAt = now;
        }

        for (int frame = 0; frame < numFrames; ++frame)
            rows[(size_t) frame] = waterfall.rows[(size_t) frame].data();

        return rows;
    }

    // The 3D stack is drawn from an older amount than the knob's now.
    bool waterfallBehind() const
    {
        return waterfall.table != nullptr && shownViewMode() == 1 && ! (waterfall.spectral == readSpectral());
    }

    // (A held knob's value first, as FilterDisplay::readParam: the shapes follow the hand, not a host echo.)
    float readPlain (const juce::String& id) const
    {
        if (const auto* parameter = processorRef.apvts.getParameter (id))
            return HeldSliderAttachment::displayValue (*parameter);

        return 0.0f;
    }

    void setFrameFromX (float x)
    {
        const auto left = column ? frameTrack().getX() : 10.0f;
        const auto plotWidth = juce::jmax (1.0f, (float) getWidth() - 2.0f * left);
        const auto proportion = juce::jlimit (0.0f, 1.0f, (x - left) / plotWidth);

        if (auto* parameter = processorRef.apvts.getParameter (frameId))
            HandEdit::set (*parameter, parameter->convertTo0to1 (proportion));
    }

    // Over the table's name the tip carries all of it (a long, imported name
    // is cut in the header).
    juce::String getTooltip() override
    {
        const auto at = getMouseXYRelative();

        if (isTableMode() && ! subTableMapping && (slimAreas().name.contains (at) || tableNameArea.contains (at)))
            return getTableName() + "\nClick to pick another table.";

        if (isSampleMode() && ! warningTagArea.isEmpty() && at.y < headerHeight)
            if (const auto* sample = processorRef.getSampleForOsc (oscIndex); sample != nullptr && sample->loadWarning.isNotEmpty())
                return sample->loadWarning;

        return juce::SettableTooltipClient::getTooltip();
    }

    void lookAndFeelChanged() override
    {
        if (followsTheme)
        {
            traceColour = IlanaTheme::accent();

            for (auto& button : viewButtons)
                IlanaTheme::makePill (button, traceColour);
        }
    }

    void timerCallback() override
    {
        // The 3D waterfall only applies to tables. The mode is re-read only
        // when a parameter changes.
        if (const auto epoch = processorRef.getUiEpoch(); epoch != modeEpoch)
        {
            modeEpoch = epoch;
            updateViewButtons();
            setTooltip (isPhysicalString() ? "The string after a strike, from where it is struck (EXCITE POS)." : isElectricPiano() ? "The pickup's response across the swing: the shaded bands are a medium and a hard note. "
                                            "A swing that reaches over the bends barks (tine) or growls (reed). DISTANCE and OFFSET move them."
                        : isLiveInput() ? "The audio coming into ilanaSynth FX."
                        : isGranularMode() ? "Grains are read from around the white line: drag to move it. Right-click for factory samples, or drop a wav."
                        : isSampleMode() ? "Showing the loaded sample. Drag the START and END flags (double-click one to type a time: 120 ms, 0.5 s or 4410 smp). "
                                         "Ctrl + wheel, + / - or a pinch zooms; the wheel then slides the view and a double-click fits it. "
                                         "The play chip holds a note so you hear the range. Drop a new wav here to replace it."
                                       : tableTooltip);
        }

        const auto* sample = isSampleMode() ? processorRef.getSampleForOsc (oscIndex) : nullptr;

        if (sample != lastSample || processorRef.getSampleEpoch() != lastSampleEpoch)
        {
            lastSample = sample;
            lastSampleEpoch = processorRef.getSampleEpoch();
            loadFlash = sample != nullptr ? 1.0f : 0.0f;
            sampleView = {};
            positionEditor.reset();
        }

        loadFlash = IlanaAnim::decay (loadFlash, 0.93f, frameTicks());

        if (const auto view = shownViewMode(); view != lastShownView)
        {
            lastShownView = view;
            updateViewButtons();
            repaint();
        }

        // Follow the frame parameter including any modulation (LFO, envelope,
        // macros), smoothed so morphs glide rather than jump.
        const auto frame = resolvedFrame();
        const auto gliding = std::abs (frame - displayedFrame) > 1.0e-4f;
        displayedFrame = gliding ? IlanaAnim::approach (displayedFrame, frame, 0.25f, frameTicks()) : frame;

        // Grains drift and the play cursor pulses only while notes sound.
        if (processorRef.getActiveVoiceCount() > 0)
            liveSeconds += (double) frameSeconds();

        if (! IlanaAnim::showing (*this))
            return;

        if (gliding || loadFlash > 0.01f || waterfallBehind() || stackBehind
            || changeGate.check (processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this) ^ warpSignature()))
            repaint();
    }

    float resolvedFrame() const
    {
        auto frame = readValue (frameId);
        const auto destination = frameDestination();

        if (destination != Mod::Destination::None)
            frame = juce::jlimit (0.0f, 1.0f, frame + processorRef.getModDisplay (destination));

        return frame;
    }

    Mod::Destination frameDestination() const
    {
        if (frameId == "osc1_frame") return Mod::Destination::Osc1Frame;
        if (frameId == "osc2_frame") return Mod::Destination::Osc2Frame;
        if (frameId == "sub_frame") return Mod::Destination::SubFrame;
        if (frameId == "osc4_frame") return Mod::Destination::Osc4Frame;
        if (frameId == "osc5_frame") return Mod::Destination::Osc5Frame;
        if (frameId == "osc6_frame") return Mod::Destination::Osc6Frame;

        return Mod::Destination::None;
    }

    void drawWaterfall (juce::Graphics& g, const Wavetable* table, float frame, juce::Rectangle<float> plot) const
    {
        const auto numFrames = table->getNumFrames();
        const auto currentFrame = juce::jlimit (0, numFrames - 1,
                                                (int) std::round (frame * (float) (numFrames - 1)));

        const auto warped = hasWarp();
        const auto stages = readWarp();
        const auto rows = waterfallRows (table);

        for (int f = numFrames - 1; f >= 0; --f)
        {
            const auto depth = numFrames > 1 ? (float) f / (float) (numFrames - 1) : 0.0f;
            const auto inset = plot.getWidth() * 0.08f * depth;
            // The front frame's troughs stay inside the plot (on a tall
            // plot a fixed 6 px margin let them run under the frame readout).
            const auto baseline = plot.getBottom() - juce::jmax (6.0f, plot.getHeight() * 0.2f) - depth * plot.getHeight() * 0.66f;
            const auto amplitude = plot.getHeight() * 0.19f * (1.0f - depth * 0.35f);
            const auto highlight = f == currentFrame;
            // (The front frame at the live amount; the stack behind it catches up a few times a second.)
            const auto* data = highlight ? frameRow (table, f) : rows[(size_t) f];

            const auto width = juce::jmax (2, (int) (plot.getWidth() - inset * 2.0f));
            const auto step = juce::jmax (1, Wavetable::frameSize / width);
            juce::Path path;

            for (int x = 0; x < width; x += 2)
            {
                const auto sampleIndex = juce::jlimit (1, Wavetable::frameSize, x * step + 1);
                const auto sample = warped ? warpedSampleAt (stages, data, (double) x / (double) juce::jmax (1, width - 1))
                                           : data[sampleIndex];
                const auto px = plot.getX() + inset + (float) x;
                const auto py = baseline - sample * amplitude;

                if (x == 0)
                    path.startNewSubPath (px, py);
                else
                    path.lineTo (px, py);
            }

            if (highlight)
                g.setColour (traceColour.withAlpha (0.95f));
            else
                g.setColour (juce::Colours::white.withAlpha (0.14f));

            g.strokePath (path, juce::PathStrokeType (highlight ? 1.6f : 1.0f));
        }
    }

    int readChoice (const juce::String& id) const
    {
        if (auto* param = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (id)))
            return param->getIndex();

        return 0;
    }

    float readValue (const juce::String& id) const
    {
        if (auto* param = processorRef.apvts.getParameter (id))
            return param->convertTo0to1 (HeldSliderAttachment::displayValue (*param));

        return 0.0f;
    }

    // data: a frame row as Wavetable::getFrameData gives it (the cycle at [1..frameSize]).
    void drawFrame (juce::Graphics& g, const float* data, juce::Rectangle<float> plot,
                    float centreY, float halfHeight, juce::Colour colour, float thickness) const
    {
        const auto width = (int) plot.getWidth();

        if (width < 2)
            return;

        juce::Path path;

        for (int x = 0; x < width; ++x)
        {
            const auto index = (int) ((float) x / (float) (width - 1) * (float) Wavetable::frameSize);
            const auto sample = data[juce::jlimit (1, Wavetable::frameSize, index + 1)];
            const auto y = centreY - sample * halfHeight;

            if (x == 0)
                path.startNewSubPath ((float) plot.getX() + (float) x, y);
            else
                path.lineTo ((float) plot.getX() + (float) x, y);
        }

        // (The cycle's own trace gets the soft fill, the faint frame-0 and plain-frame copies under a warp do not.)
        if (thickness >= 2.0f)
            fillUnderTrace (g, path, plot, centreY, halfHeight, colour);
        IlanaTrace::paintTrace (g, path, colour, thickness);
    }

    // A soft fill between the cycle and the zero line, in the oscillator's colour (UI review 31, item 38): strongest
    // at the peaks, nothing at zero, mirrored below it. Flat, no depth: the trace stays a 2D line.
    static void fillUnderTrace (juce::Graphics& g, const juce::Path& trace, juce::Rectangle<float> plot, float centreY, float halfHeight,
                                juce::Colour colour)
    {
        if (trace.isEmpty() || halfHeight < 2.0f)
            return;

        auto filled = trace;
        filled.lineTo (plot.getX() + plot.getWidth() - 1.0f, centreY);
        filled.lineTo (plot.getX(), centreY);
        filled.closeSubPath();
        juce::ColourGradient fade (colour.withMultipliedAlpha (0.32f), plot.getX(), centreY - halfHeight,
                                   colour.withMultipliedAlpha (0.32f), plot.getX(), centreY + halfHeight, false);
        fade.addColour (0.5, colour.withAlpha (0.0f));
        const juce::Graphics::ScopedSaveState state (g);
        g.setGradientFill (fade);
        g.fillPath (filled);
    }

    // The warps on the card, for the preview: the phase warps the oscillator
    // applies itself, plus FM, Ring and FM Noise from either stage (those read
    // another oscillator, so the picture uses that oscillator's shown frame in
    // place of its live sound, one cycle per cycle).
    struct WarpStages
    {
        int mode1 = 0, mode2 = 0;
        float amount1 = 0.0f, amount2 = 0.0f;
        float fmAmount = 0.0f, noiseAmount = 0.0f, ringAmount1 = 0.0f, ringAmount2 = 0.0f;
        const float* source = nullptr; // the source oscillator's frame (null: a sine)
        // SYNC 2 TO 1 on OSC 2's picture: OSC 2 cycles per OSC 1 cycle (0: no sync). The x axis is then
        // one OSC 1 cycle, and OSC 2 restarts at its end.
        float syncRatio = 0.0f;

        bool any() const
        {
            return amount1 > 0.0f || amount2 > 0.0f || fmAmount > 0.0f || noiseAmount > 0.0f
                   || ringAmount1 > 0.0f || ringAmount2 > 0.0f || syncRatio > 0.0f;
        }
    };

    WarpStages readWarp() const
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, oscIndex)]);
        WarpStages stages;
        stages.mode1 = readChoice (prefix + "_warp");
        stages.amount1 = readModulated (prefix + "_warp_amt");
        stages.mode2 = Warp::modeForStageTwoChoice (readChoice (prefix + "_warp2"));
        stages.amount2 = readModulated (prefix + "_warp2_amt");

        // The WARP ENVELOPE (the CZ's DCW) opens both stages as the voice
        // does (Voice::updateSubBlock): a warp at 0 opened by its envelope
        // drew a plain wave.
        if (const auto envelope = readChoice (prefix + "_pd_env"); envelope > 0)
        {
            const auto opened = readModulated (prefix + "_pd_env_amt") * warpEnvelopeValue (envelope - 1);
            stages.amount1 = juce::jlimit (0.0f, 1.0f, stages.amount1 + opened);
            stages.amount2 = juce::jlimit (0.0f, 1.0f, stages.amount2 + opened);
        }

        const auto sourceWarp = [&stages] (int mode, float amount, float& ring)
        {
            if (mode == Warp::Fm) stages.fmAmount += amount;
            else if (mode == Warp::NoiseFm) stages.noiseAmount += amount;
            else if (mode == Warp::Ring) ring = amount;
        };

        sourceWarp (stages.mode1, stages.amount1, stages.ringAmount1);
        sourceWarp (stages.mode2, stages.amount2, stages.ringAmount2);

        if (! Warp::isOscillatorWarp (stages.mode1)) stages.amount1 = 0.0f;
        if (! Warp::isOscillatorWarp (stages.mode2)) stages.amount2 = 0.0f;

        if (stages.fmAmount > 0.0f || stages.ringAmount1 > 0.0f || stages.ringAmount2 > 0.0f)
        {
            // OSC 1 reads OSC 2, every other oscillator reads OSC 1 (the voice's warp source).
            const juce::String sourcePrefix (OscillatorIds::prefixes[oscIndex == 0 ? 1 : 0]);

            if (OscMode::playsWavetable (readChoice (sourcePrefix + "_mode")))
                if (const auto* table = processorRef.getWavetable (readChoice (sourcePrefix + "_table"));
                    table != nullptr && table->getNumFrames() > 0)
                {
                    const auto frame = (int) std::round (juce::jlimit (0.0f, 1.0f, readValue (sourcePrefix + "_frame"))
                                                         * (float) (table->getNumFrames() - 1));
                    stages.source = table->getFrameData (0, frame);
                }
        }

        stages.syncRatio = readSyncRatio();
        return stages;
    }

    // The newest note's level of envelope `index` in the voice's order
    // (AMP, FILT, FILT 2, MOD, ENV 5, ENV 6-16, MSEG).
    float warpEnvelopeValue (int index) const
    {
        switch (index)
        {
            case 0: return processorRef.getEnvMonitorAmp();
            case 1: return processorRef.getEnvMonitorFilter();
            case 2: return processorRef.getEnvMonitorFilter2();
            case 3: return processorRef.getEnvMonitorMod();
            case 4: return processorRef.getEnvMonitorEnv4();
            case 16: return juce::jlimit (0.0f, 1.0f, processorRef.getSourceDisplayValue ((int) Mod::Source::Mseg));
            default: break;
        }

        return index >= 5 && index <= 15 ? processorRef.getEnvMonitorExtra (index - 5) : 0.0f;
    }

    // OSC 2's cycles per OSC 1 cycle while SYNC 2 TO 1 (FM page) resets it,
    // from both oscillators' tuning with its pitch modulation; 0 when sync
    // doesn't apply (another display, sync off, OSC 1 off, a string or sample
    // on either side, or a Fixed Hz oscillator whose ratio depends on the note).
    float readSyncRatio() const
    {
        if (oscIndex != 1 || subTableMapping || readValue ("hard_sync") < 0.5f || readValue ("osc1_on") < 0.5f)
            return 0.0f;

        const auto semitones = [this] (const char* prefix, Mod::Destination pitch, bool& known)
        {
            const juce::String id (prefix);

            if (! OscMode::playsWavetable (readChoice (id + "_mode")))
                known = false;

            const auto tune = readChoice (id + "_tune");

            if (tune == OscTuning::Fixed)
                known = false;

            auto total = (double) readPlain (id + "_semi") + (double) readPlain (id + "_fine") / 100.0
                         + (double) processorRef.getModDisplay (pitch) * 48.0;

            if (tune == OscTuning::Ratio)
                total += 12.0 * std::log2 (juce::jmax (1.0e-3, (double) readPlain (id + "_ratio")));

            return total;
        };

        auto known = true;
        const auto difference = semitones ("osc2", Mod::Destination::Osc2Pitch, known) - semitones ("osc1", Mod::Destination::Osc1Pitch, known);

        if (! known)
            return 0.0f;

        return (float) juce::jlimit (1.0 / 16.0, 16.0, std::exp2 (difference / 12.0));
    }

    bool hasWarp() const
    {
        if (subTableMapping || (modeId.isNotEmpty() && ! OscMode::playsWavetable (readChoice (modeId))))
            return false;

        return readWarp().any();
    }

    // A frame's value at a cycle position with the card's warp stages on it (the picture of what the oscillator reads).
    static float warpedSampleAt (const WarpStages& stages, const float* data, double position)
    {
        const auto applyStage = [] (int mode, float amount, double phase, bool& silent, float& gain)
        {
            if (amount <= 0.0f)
                return phase;

            if (Warp::isPhaseDistortion (mode))
                return Warp::applyPhaseDistortion (mode, amount, phase, gain);

            return Warp::apply (mode, amount, phase, silent);
        };

        const auto sourceAt = [&stages] (double at)
        {
            if (stages.source == nullptr)
                return (float) std::sin (juce::MathConstants<double>::twoPi * at);

            const auto wrapped = at - std::floor (at);
            return stages.source[juce::jlimit (1, Wavetable::frameSize, (int) (wrapped * (double) Wavetable::frameSize) + 1)];
        };

        auto silent = false;
        auto gain = 1.0f, gain2 = 1.0f;

        // Hard sync: OSC 2 runs syncRatio cycles from the start of OSC 1's cycle, then restarts.
        if (stages.syncRatio > 0.0f)
        {
            position = juce::jlimit (0.0, 0.999999, position) * (double) stages.syncRatio;
            position -= std::floor (position);
        }

        auto phase = juce::jlimit (0.0, 0.999999, position);

        // FM and FM Noise move the phase before the warps, as in the voice.
        if (stages.fmAmount > 0.0f)
            phase += (double) stages.fmAmount * (double) sourceAt (position);

        if (stages.noiseAmount > 0.0f)
        {
            // A fixed scatter, so the picture holds still.
            const auto bucket = (juce::uint32) (position * 256.0) * 2654435761u;
            phase += (double) stages.noiseAmount * ((double) ((bucket >> 8) & 0xffff) / 32768.0 - 1.0);
        }

        phase -= std::floor (phase);
        phase = juce::jlimit (0.0, 0.999999, phase);
        phase = applyStage (stages.mode1, stages.amount1, phase, silent, gain);
        if (! silent)
            phase = applyStage (stages.mode2, stages.amount2, phase, silent, gain2);

        const auto index = (int) (phase * (double) Wavetable::frameSize);
        auto value = silent ? 0.0f : data[juce::jlimit (1, Wavetable::frameSize, index + 1)] * gain * gain2;

        if (stages.ringAmount1 > 0.0f) value *= 1.0f + (sourceAt (position) - 1.0f) * stages.ringAmount1;
        if (stages.ringAmount2 > 0.0f) value *= 1.0f + (sourceAt (position) - 1.0f) * stages.ringAmount2;
        return value;
    }

    void drawWarpedFrame (juce::Graphics& g, const float* data, juce::Rectangle<float> plot,
                          float centreY, float halfHeight) const
    {
        const auto width = (int) plot.getWidth();

        if (width < 2)
            return;

        const auto stages = readWarp();
        juce::Path path;

        for (int x = 0; x < width; ++x)
        {
            const auto sample = warpedSampleAt (stages, data, (double) x / (double) (width - 1));
            const auto y = centreY - sample * halfHeight;

            if (x == 0)
                path.startNewSubPath (plot.getX(), y);
            else
                path.lineTo (plot.getX() + (float) x, y);
        }

        fillUnderTrace (g, path, plot, centreY, halfHeight, traceColour);
        IlanaTrace::paintTrace (g, path, traceColour);
    }

    // The view switch and the table arrows show over a wavetable only, and
    // not in a compact strip.
    void updateViewButtons()
    {
        const auto table = ! compact && isTableMode() && ! subTableMapping;

        for (int view = 0; view < 3; ++view)
        {
            viewButtons[(size_t) view].setVisible (table && ! singleCycle);
            viewButtons[(size_t) view].setToggleState (view == shownViewMode(), juce::dontSendNotification);
        }

        previousTable.setVisible (table);
        nextTable.setVisible (table);
    }

    // The next or previous table that holds something (empty User slots are
    // skipped), as one undo step.
    void stepTable (int direction)
    {
        auto* param = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (tableId));

        if (param == nullptr)
            return;

        const auto count = param->choices.size();
        auto choice = param->getIndex();

        for (int tries = 0; tries < count; ++tries)
        {
            choice = (choice + direction + count) % count;

            if (const auto* table = processorRef.getWavetable (choice); table != nullptr && table->getNumFrames() > 0)
                break;
        }

        processorRef.performEdit ("OSC " + juce::String (oscIndex + 1) + " table", [param, choice]
        {
            param->beginChangeGesture();
            HandEdit::set (*param, param->convertTo0to1 ((float) choice));
            param->endChangeGesture();
        });
        repaint();
    }

    // The well the picture sits in: all of it in a compact strip; between
    // the header line and the readout line otherwise.
    juce::Rectangle<float> wellArea() const
    {
        auto bounds = getLocalBounds().toFloat();

        // (An empty sample has no name line or chips: its drop zone fills the whole picture.)
        const auto* shown = isSampleMode() && ! isGranularMode() && ! compact ? processorRef.getSampleForOsc (oscIndex) : nullptr;
        const auto emptySample = isSampleMode() && ! isGranularMode() && ! compact && (shown == nullptr || shown->getNumSamples() < 2);

        if (! compact && emptySample)
            return column ? bounds.withTrimmedTop ((float) headerHeight) : bounds; // (a column's name line stays)

        if (! compact)
        {
            bounds.removeFromTop ((float) headerHeight + 3.0f);
            // (A sample has no readout line: its picture takes that height, S14-3.)
            bounds.removeFromBottom (isSampleMode() && ! isGranularMode() ? 4.0f : (float) footerHeight + 2.0f);
        }

        return bounds;
    }

    juce::Rectangle<float> footerArea() const
    {
        return getLocalBounds().toFloat().removeFromBottom ((float) footerHeight);
    }

    // A title and a quieter caption in the header line; the caption only
    // where both fit (with a gap).
    void drawHeaderText (juce::Graphics& g, const juce::String& title, const juce::String& caption, float rightReserve = 0.0f,
                         const juce::String& warning = {}, bool largeCaption = false) const
    {
        auto header = getLocalBounds().toFloat().removeFromTop ((float) headerHeight).reduced (4.0f, 0.0f);
        header.removeFromRight (rightReserve);
        const juce::Font titleFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        const juce::Font captionFont (IlanaTheme::font (largeCaption ? IlanaTheme::TextSize::label : IlanaTheme::TextSize::tiny));
        auto titleWidth = juce::GlyphArrangement::getStringWidth (titleFont, title);
        const auto captionWidth = juce::GlyphArrangement::getStringWidth (captionFont, caption);

        // Step 43: a sample that came in only in part says so after its
        // name, in the accent; the tooltip has the whole sentence.
        warningTagArea = {};
        if (warning.isNotEmpty())
        {
            const auto warningWidth = juce::GlyphArrangement::getStringWidth (captionFont, warning) + 12.0f;
            const auto shownTitle = juce::jmin (titleWidth, header.getWidth() - warningWidth);
            if (shownTitle > 24.0f)
            {
                warningTagArea = juce::Rectangle<float> (header.getX() + shownTitle + 8.0f, header.getY(), warningWidth - 4.0f, header.getHeight());
                g.setColour (IlanaTheme::Ui::accent2);
                g.setFont (captionFont);
                g.drawText (warning, warningTagArea, juce::Justification::centredLeft, false);
                titleWidth = shownTitle + warningWidth;
                g.setColour (traceColour);
                g.setFont (titleFont);
                g.drawText (title, header.withWidth (shownTitle), juce::Justification::centredLeft, true);
            }
        }

        g.setColour (traceColour);
        g.setFont (titleFont);
        // (A name that would be cut to a stub is left out: the card's header box names the sample.)
        if (warningTagArea.isEmpty() && titleWidth <= header.getWidth())
            g.drawText (title, header, juce::Justification::centredLeft, true);

        if (caption.isNotEmpty() && titleWidth + captionWidth + 14.0f <= header.getWidth())
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (captionFont);
            g.drawText (caption, header, juce::Justification::centredRight);
        }
    }

    // Outside the well: the table's name (between its arrows) in the header
    // and the frame readout, or the drag readout, under the plot.
    void paintChrome (juce::Graphics& g) const
    {
        if (compact || ! isTableMode() || subTableMapping)
            return;

        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        g.drawText (getTableName(), tableNameArea, juce::Justification::centredLeft, true);

        const auto* table = processorRef.getWavetable (resolveTableIndex());
        juce::String readout;

        if (table != nullptr && table->getNumFrames() > 0)
        {
            if (dragging)
            {
                readout = frameText (table->getNumFrames(), readValue (frameId), false);

                if (canDragWarp())
                    readout << "   WARP " << juce::roundToInt (readPlain (warpAmountId()) * 100.0f) << "%";
            }
            else if (shownViewMode() == 2)
                readout = "HARMONICS 1-" + juce::String (juce::jlimit (8, 128, (int) ((wellArea().getWidth() - 20.0f) / 4.0f)));
            else if (! isStaticTable (table))
                readout = frameText (table->getNumFrames(), displayedFrame, frameIsMoving (table->getNumFrames()));
        }

        g.setColour (dragging ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
        g.drawText (readout, footerArea().reduced (4.0f, 0.0f), juce::Justification::centredLeft, true);

        // What a drag on the plot does, at the footer's right while there is
        // room (UI review 9, S9-18: the warp drag had no visible hint).
        if (const auto hint = getDragHint(); hint.isNotEmpty() && ! dragging)
        {
            const auto font = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            const auto footer = footerArea().reduced (4.0f, 0.0f);
            const auto used = juce::GlyphArrangement::getStringWidth (juce::Font (IlanaTheme::font (IlanaTheme::TextSize::tiny, true)), readout);
            // (The full hint, else its short form; a hint that fits neither
            // is left out rather than shrunk.)
            const auto shortHint = hint.contains ("frame") ? juce::String ("drag: frame") : juce::String ("drag: warp");
            // Both gestures keep a middle form before one is dropped (review
            // 11, S11-6).
            const auto bothHint = hint.contains ("frame") && hint.contains ("warp") ? juce::String::fromUTF8 ("drag: frame \xc2\xb7 warp") : shortHint;
            for (const auto& candidate : { hint, bothHint, shortHint })
                if (juce::GlyphArrangement::getStringWidth (font, candidate) + used + 16.0f <= footer.getWidth())
                {
                    g.setFont (font);
                    g.setColour (IlanaTheme::Ui::text3);
                    g.drawText (candidate, footer, juce::Justification::centredRight, false);
                    break;
                }
        }
    }

public:
    // The footer's drag hint: across moves the frame of a table with more
    // than one, up and down the first WARP's amount once a warp is chosen
    // (the UI test reads it).
    juce::String getDragHint() const
    {
        if (compact || ! isTableMode() || subTableMapping || shownViewMode() == 2)
            return {};
        const auto* table = processorRef.getWavetable (resolveTableIndex());
        const auto frames = table != nullptr && ! isStaticTable (table);
        if (frames && canDragWarp())
            return juce::String::fromUTF8 ("drag across: frame \xc2\xb7 up / down: warp");
        // (Both gestures are always told, so the second can be found: V12-16.)
        if (frames)
            return juce::String::fromUTF8 ("drag across: frame \xc2\xb7 up / down: warp (choose a warp first)");
        return canDragWarp() ? "drag up / down: warp" : juce::String();
    }

private:

    void mouseDownOnHeader (const juce::MouseEvent& event)
    {
        if (hasZoomableSample())
        {
            const auto chips = sampleChips();
            const auto at = event.position;
            const auto centre = 0.5;

            if (chips.play.contains (at))
                startPreview();
            else if (chips.zoomIn.contains (at))
                setSampleView (SampleRange::zoomed (sampleView, centre, 2.0, sampleLength()));
            else if (chips.zoomOut.contains (at))
                setSampleView (SampleRange::zoomed (sampleView, centre, 0.5, sampleLength()));
            else if (! chips.sliceLabel.isEmpty() && (chips.sliceLess.contains (at) || chips.sliceMore.contains (at)))
            {
                if (const auto item = sliceStepItem (chips.sliceLess.contains (at) ? -1 : 1); item != 0)
                    applySliceMenu (item);
            }

            return;
        }

        if (slim)
        {
            const auto areas = slimAreas();
            const auto at = event.getPosition();

            if (column && areas.view.contains (at))
                setColumnView (columnViewSegment (true).contains (at) ? 1 : 0);
            else if (areas.view.contains (at))
            {
                viewPicked = true;
                pickedTable = resolveTableIndex();
                setViewMode ((shownViewMode() + 1) % 3);
            }
            else if (areas.previous.contains (at))
                stepTable (-1);
            else if (areas.next.contains (at))
                stepTable (1);
            else if ((areas.name.contains (at) || areas.picker.contains (at)) && isTableMode() && ! subTableMapping)
                openTableBrowser();

            return;
        }

        if (tableNameArea.contains (event.getPosition()) && isTableMode() && ! subTableMapping)
            TableBrowser::show (processorRef, tableId, traceColour, *this);
    }

    // A plain wavetable oscillator (not sample, grains, physical or live).
    bool isTableMode() const
    {
        // (FM / DX7 plays the wavetable engine too.)
        return frameId.isNotEmpty() && (modeId.isEmpty() || OscMode::playsWavetable (readChoice (modeId)));
    }

    juce::String warpAmountId() const
    {
        return juce::String (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, oscIndex)]) + "_warp_amt";
    }

    // The vertical drag has a warp to move only when one is chosen.
    bool canDragWarp() const
    {
        if (subTableMapping || ! isTableMode())
            return false;

        const juce::String prefix (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, oscIndex)]);
        return Warp::isOscillatorWarp (readChoice (prefix + "_warp")) && processorRef.apvts.getParameter (warpAmountId()) != nullptr;
    }

    void beginGesture (const juce::String& id)
    {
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

    void setPlain (const juce::String& id, float plainValue)
    {
        if (auto* parameter = processorRef.apvts.getParameter (id))
            HandEdit::set (*parameter, parameter->convertTo0to1 (plainValue));
    }

    // One cycle as the oscillator plays it: the frame through the warps.
    void fillCycle (const float* data, std::vector<float>& out) const
    {
        const auto size = (int) out.size();
        const auto warped = hasWarp();
        const auto stages = readWarp();

        for (int i = 0; i < size; ++i)
        {
            const auto position = (double) i / (double) size;
            out[(size_t) i] = warped ? warpedSampleAt (stages, data, position)
                                     : data[juce::jlimit (1, Wavetable::frameSize, (int) (position * (double) Wavetable::frameSize) + 1)];
        }
    }

    // The cycle's harmonics as bars (level in dB against the loudest, 60 dB
    // shown), the fundamental at the left, the way Vital's spectrum view
    // reads. Warps are included, so a warp sweep shows its new partials.
    void drawSpectrum (juce::Graphics& g, const float* cycle, juce::Rectangle<float> plot) const
    {
        constexpr int order = 11;
        constexpr int size = 1 << order;
        static_assert (size == Wavetable::frameSize, "one cycle per FFT");
        cycleBuffer.assign ((size_t) size, 0.0f);
        fillCycle (cycle, cycleBuffer);

        spectrumBuffer.assign ((size_t) size * 2, 0.0f);
        std::copy (cycleBuffer.begin(), cycleBuffer.end(), spectrumBuffer.begin());
        if (fft == nullptr)
            fft = std::make_unique<juce::dsp::FFT> (order);
        fft->performFrequencyOnlyForwardTransform (spectrumBuffer.data(), true);

        const auto area = plot.withTrimmedTop (4.0f).withTrimmedBottom (4.0f);
        const auto bars = juce::jlimit (8, 128, (int) (area.getWidth() / 4.0f));
        auto loudest = 1.0e-9f;
        for (int h = 1; h <= bars; ++h)
            loudest = juce::jmax (loudest, spectrumBuffer[(size_t) h]);

        const auto barWidth = area.getWidth() / (float) bars;
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        for (int db = -20; db >= -40; db -= 20)
        {
            const auto y = area.getY() + area.getHeight() * (float) -db / 60.0f;
            g.fillRect (juce::Rectangle<float> (area.getX(), y, area.getWidth(), 1.0f));
        }

        for (int h = 1; h <= bars; ++h)
        {
            const auto level = juce::Decibels::gainToDecibels (spectrumBuffer[(size_t) h] / loudest, -60.0f);
            const auto height = area.getHeight() * (1.0f + level / 60.0f);

            if (height < 0.5f)
                continue;

            const auto bar = juce::Rectangle<float> (area.getX() + (float) (h - 1) * barWidth + 0.5f, area.getBottom() - height,
                                                     juce::jmax (1.0f, barWidth - 1.0f), height);
            g.setColour (traceColour.withAlpha (h % 2 == 1 ? 0.9f : 0.65f));
            g.fillRect (bar);
        }
    }

    IlanaSynthAudioProcessor& processorRef;
    IlanaAnim::ChangeGate changeGate;
    juce::uint64 modeEpoch = ~(juce::uint64) 0;
    double liveSeconds = 0.0;
    juce::String tableId, frameId, unisonId, spreadId, detuneId, shapeId, modeId;
    int routeDragSlot = -1; // the FRAME route whose handle is being dragged
    int oscIndex = 0;
    juce::String startId, grainPositionId, grainFreezeId, endId, fadeInId, fadeOutId, reverseId, loopId, loopOwnId, loopFromId, loopToId, xfadeId, snapId;
    int handleDrag = 0; // 1: START, 2: END while one is dragged on the wave
    int markerDrag = 0; // step 32: 1.. the slice marker being dragged
    float markerDragFraction = 0.0f;
    static constexpr int sliceItemBase = 30000, sliceOffItem = 30001, sliceMarkersItem = 30002, sliceFewerItem = 30011,
                         sliceMediumItem = 30012, sliceMoreItem = 30013, sliceEqualItem = 30100, sliceKeyItem = 30300,
                         reverseSliceItem = 30900;
    juce::Colour traceColour;
    bool followsTheme = false;
    mutable juce::Rectangle<float> warningTagArea; // step 43: PARTLY LOADED in the header, for its tooltip
    mutable const SampleData* cachedSample = nullptr;
    mutable unsigned cachedSampleEpoch = 0;
    mutable std::vector<float> cachedPeaks;
    mutable SampleRange::View cachedView;
    SampleRange::View sampleView; // the part of the sample on show (step 30: zoom)
    std::unique_ptr<juce::TextEditor> positionEditor; // a typed START / END
    bool previewing = false;
    static constexpr int previewNote = 60;
    const SampleData* lastSample = nullptr;
    unsigned lastSampleEpoch = 0;
    float loadFlash = 0.0f;
    float displayedFrame = 0.0f;
    bool sampleDragHover = false;
    juce::String loadingName; // a dropped or chosen file still decoding (loadSampleFile)
    int loadingRequest = 0; // (the latest loadSampleFile: only its answer clears loadingName)
    bool subTableMapping = false;
    std::array<juce::TextButton, 3> viewButtons;
    juce::TextButton previousTable, nextTable;
    juce::Rectangle<int> tableNameArea;
    void paintColumn (juce::Graphics& g) const;
    void drawColumnStack (juce::Graphics& g, const Wavetable* table, juce::Rectangle<float> plot) const;
    SlimAreas columnAreas() const;
    juce::Rectangle<int> columnViewSegment (bool threeD) const;
    juce::String columnViewKey() const { return "oscPicture" + juce::String (oscIndex + 1); }
    bool column = false;
    static constexpr int columnHeader = 24;
    mutable juce::Image stackImage;
    mutable juce::uint64 stackKey = 0;
    mutable double stackBuiltAt = 0.0;
    mutable bool stackBehind = false;
    bool compact = false, pressInHeader = false, singleCycle = false, slim = false;
    static constexpr int headerHeight = 20, footerHeight = 14, slimHeader = 17, pickerSize = 15;
    bool pickerHover = false;
    int viewMode = 0; // 0 the cycle, 1 the 3D waterfall, 2 the harmonics
    bool viewPicked = false; // a view chosen by hand, kept for that table even when static
    int pickedTable = -1;
    int lastShownView = -1;
    mutable const Wavetable* staticTable = nullptr;
    mutable bool staticFrames = false;
    bool dragging = false;
    float dragStartY = 0.0f, warpAtDragStart = 0.0f;
    std::vector<juce::RangedAudioParameter*> openGestures;
    mutable std::vector<float> cycleBuffer;
    mutable std::vector<float> spectrumBuffer;
    mutable std::unique_ptr<juce::dsp::FFT> fft;

    // The shown cycle's caches (frameRow, shownCycle, waterfallRows).
    struct WarpedRow
    {
        const Wavetable* table = nullptr;
        int numFrames = 0, frame = -1;
        SpectralShown spectral;
        juce::uint64 used = 0;
        std::vector<float> row;
    };
    mutable std::array<WarpedRow, 4> warpedRows;
    mutable juce::uint64 rowClock = 0;

    struct BlendedRow
    {
        const Wavetable* table = nullptr;
        int numFrames = 0, frame = -1, blend = -1;
        float frac = -1.0f;
        SpectralShown spectral;
        std::vector<float> row;
    };
    mutable BlendedRow blendedRow;

    struct WaterfallRows
    {
        const Wavetable* table = nullptr;
        int numFrames = 0;
        SpectralShown spectral;
        double builtAt = 0.0;
        std::vector<std::vector<float>> rows;
    };
    mutable WaterfallRows waterfall;

    static constexpr const char* tableTooltip =
        "Drag across to scrub the frame.\n"
        "With a WARP chosen, drag up or down for its amount (shift: fine, double-click: zero).\n"
        "Click it to turn between one cycle (2D) and every frame (3D); the arrows and the name pick the table.\n"
        "Drop a wav to switch this oscillator to Sample.";
    std::unique_ptr<juce::FileChooser> fileChooser;
};

#include "WaveDisplayColumn.h"
