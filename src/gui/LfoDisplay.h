#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cmath>
#include <deque>
#include <vector>

#include "../PluginProcessor.h"
#include "../dsp/LfoShape.h"
#include "IlanaLookAndFeel.h"
#include "LfoSimView.h"
#include "AnimationUtils.h"
#include "DisplayStyle.h"

class LfoDisplay : public juce::Component,
                   public juce::SettableTooltipClient,
                   public IlanaAnim::PageAnimated,
                   private IlanaAnim::FrameTimer
{
public:
    IlanaAnim::MorphSource shapeMorph { *this }; // (its old shape fades out over a new one: preset load, type change)

    LfoDisplay (IlanaSynthAudioProcessor& processor, int lfoIndex, juce::Colour traceColourIn = IlanaTheme::accent(),
                bool followsThemeIn = false)
        : processorRef (processor),
          index (lfoIndex),
          traceColour (traceColourIn),
          followsTheme (followsThemeIn)
    {
        setTooltip ("LFO shape\nDrag any wave (Sine, Triangle, Saw...) to turn it into an MSEG with the same points and edit it.\n"
                    "Draw: drag to draw.\nSteps: drag across the steps to set them.\n"
                    "MSEG: drag on empty space to add a point, drag a point to move it, drag the dot on a line to curve it, "
                    "double-click a point to delete it.\n"
                    "GRID (top right) sets the snap. Right-click for shapes. Esc cancels a drag.\n"
                    "The value shows while you drag; the ruler under the graph is one cycle.");
        setWantsKeyboardFocus (true);

        juce::Random random (lfoIndex * 1234 + 7);

        for (auto& value : sampleHoldPreview)
            value = random.nextFloat() * 2.0f - 1.0f;

        startTimerHz (30);
    }

    void visibilityChanged() override
    {
        if (isVisible())
            appear = 0.0f;
    }

    void replayAppear() override { appear = 0.0f; }

    void paint (juce::Graphics& g) override
    {
        IlanaAnim::countPaint ("lfo");
        const auto bounds = getLocalBounds().toFloat();

        g.setOpacity (juce::jlimit (0.0f, 1.0f, appear));
        g.addTransform (juce::AffineTransform::translation (0.0f, (1.0f - juce::jlimit (0.0f, 1.0f, appear)) * 10.0f));

        if (appear < 0.999f)
        {
            g.setColour (traceColour.withAlpha (0.12f * (1.0f - appear)));
            g.fillRoundedRectangle (bounds.expanded (4.0f), 8.0f);
        }

        IlanaTheme::paintWell (g, *this, wellArea(), 6.0f);

        if (const auto simShape = (int) readParam ("_shape"); LfoSimShapes::isSim (simShape))
        {
            simPreview.paint (g, bounds.reduced (10.0f, 8.0f), processorRef.readLfoSimSettings (index), traceColour);
            return;
        }

        if ((int) readParam ("_shape") == LfoShapes::Steps)
        {
            paintSteps (g, wellArea());
            return;
        }

        const auto plot = plotArea();
        if (! LfoShapes::isPhysics ((int) readParam ("_shape")))
            paintTimeRuler (g, plot);
        const auto centreY = plot.getCentreY();
        const auto halfHeight = plot.getHeight() * reach();
        const auto shape = (int) readParam ("_shape");

        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.fillRect (juce::Rectangle<float> (plot.getWidth(), 1.0f).withCentre ({ plot.getCentreX(), centreY }));

        juce::Path path;

        const auto isSampleHold = shape == 5;
        const auto isDraw = shape == 6;
        const auto isSteps = shape == 7;
        const auto cycles = 1.0;
        constexpr int stepsPerCycle = 8;

        std::array<float, IlanaSynthAudioProcessor::lfoDrawSteps> custom {};
        std::array<float, 16> steps {};

        if (isDraw)
            for (int i = 0; i < IlanaSynthAudioProcessor::lfoDrawSteps; ++i)
                custom[(size_t) i] = processorRef.getLfoCustomPoint (index, i);

        if (isSteps)
            for (int i = 0; i < 16; ++i)
                if (const auto* value = processorRef.apvts.getRawParameterValue (
                        "lfo" + juce::String (index + 1) + "_step" + juce::String (i + 1)))
                    steps[(size_t) i] = value->load();

        if (isSampleHold)
        {
            bool started = false;

            for (int x = 0; x < (int) plot.getWidth(); ++x)
            {
                const auto phase = (double) x / (double) plot.getWidth() * cycles;
                const auto step = juce::jlimit (0, stepsPerCycle - 1, (int) (phase * (double) stepsPerCycle));
                const auto value = sampleHoldPreview[(size_t) step];
                const auto y = centreY - value * halfHeight;
                const auto px = plot.getX() + (float) x;

                if (! started)
                {
                    path.startNewSubPath (px, y);
                    started = true;
                }
                else
                {
                    const auto previous = path.getCurrentPosition();

                    if (std::abs (previous.y - y) > 0.5f)
                    {
                        path.lineTo (px, previous.y);
                        path.lineTo (px, y);
                    }
                    else
                    {
                        path.lineTo (px, y);
                    }
                }
            }
        }
        else if (isSteps)
        {
            bool started = false;

            for (int x = 0; x < (int) plot.getWidth(); ++x)
            {
                const auto phase = (double) x / (double) plot.getWidth();
                const auto step = juce::jlimit (0, 15, (int) (phase * 16.0));
                const auto value = steps[(size_t) step];
                const auto y = centreY - value * halfHeight;
                const auto px = plot.getX() + (float) x;

                if (! started)
                {
                    path.startNewSubPath (px, y);
                    started = true;
                }
                else
                {
                    const auto previous = path.getCurrentPosition();
                    path.lineTo (px, previous.y);
                    path.lineTo (px, y);
                }
            }
        }
        else if (shape == IlanaSynthAudioProcessor::curveShape)
        {
            curve = processorRef.getLfoCurve (index);
            paintCurveGrid (g, plot, centreY, halfHeight);

            for (int x = 0; x <= (int) plot.getWidth(); ++x)
            {
                const auto phase = (double) x / (double) plot.getWidth();
                const auto y = centreY - curve.valueAt (juce::jmin (0.99999, phase)) * halfHeight;
                const auto px = plot.getX() + (float) x;

                if (x == 0)
                    path.startNewSubPath (px, y);
                else
                    path.lineTo (px, y);
            }
        }
        else if (LfoShapes::isPhysics (shape))
        {
            // The real motion for the current PHYSICS A / B, several cycles long
            // since it doesn't repeat each cycle.
            const auto& trace = physicsTrace (shape, (int) plot.getWidth());

            for (int x = 0; x < (int) trace.size(); ++x)
            {
                const auto y = centreY - trace[(size_t) x] * halfHeight;
                const auto px = plot.getX() + (float) x;

                if (x == 0)
                    path.startNewSubPath (px, y);
                else
                    path.lineTo (px, y);
            }
        }
        else
        {
            for (int x = 0; x <= (int) plot.getWidth(); ++x)
            {
                const auto phase = (double) x / (double) plot.getWidth() * cycles;
                const auto value = isDraw ? interpolateCustom (custom, phase) : lfoShapeValue (shape, phase);
                const auto y = centreY - value * halfHeight;
                const auto px = plot.getX() + (float) x;

                if (x == 0)
                    path.startNewSubPath (px, y);
                else
                    path.lineTo (px, y);
            }
        }

        paintGradientFill (g, path, plot, centreY, halfHeight);
        IlanaTrace::paintTrace (g, path, traceColour);

        auto phase = (double) phaseSmoother.get (processorRef.getLfoPhase (index), currentRate());
        auto value = 0.0f;

        // Count whole cycles so the physics dot can walk the longer trace.
        if (phase < lastPhase)
            cycleCount = (cycleCount + 1) % physicsCycles;
        lastPhase = phase;

        if (isSampleHold)
        {
            // The same eight steps the trace draws (it used to count sixteen,
            // so the dot read held values the graph never shows).
            const auto step = juce::jlimit (0, stepsPerCycle - 1, (int) (phase * (double) stepsPerCycle));
            value = sampleHoldPreview[(size_t) step];
        }
        else if (isSteps)
        {
            const auto step = juce::jlimit (0, 15, (int) (phase * 16.0));
            value = steps[(size_t) step];
        }
        else if (isDraw)
        {
            value = interpolateCustom (custom, phase);
        }
        else if (shape == IlanaSynthAudioProcessor::curveShape)
        {
            value = curve.valueAt (phase);
        }
        else if (LfoShapes::isPhysics (shape))
        {
            // The dot rides the trace; the shape doesn't follow the phase, so
            // the live value would wander off it.
            const auto& trace = physicsTrace (shape, (int) plot.getWidth());
            const auto position = ((double) cycleCount + phase) / (double) physicsCycles;
            const auto x = juce::jlimit (0, (int) trace.size() - 1, (int) (position * (double) (trace.size() - 1)));
            value = trace[(size_t) x];
            phase = position;
        }
        else if (LfoShapes::isStateful (shape))
        {
            // Random and chaos shapes show a representative picture; the dot
            // follows it (an unrouted LFO 5-16 has no live value to show).
            value = lfoShapeValue (shape, phase);
        }
        else
        {
            value = lfoShapeValue (shape, phase);
        }

        const auto dotX = plot.getX() + (float) phase * plot.getWidth() / (float) cycles;
        const auto dotY = centreY - value * halfHeight;

        // PLAY's: the wave's corners as rings and the dot, always; the longer pictures (random, physics) are the dot alone.
        if (minimal)
        {
            if (const auto drawnCurve = shape == IlanaSynthAudioProcessor::curveShape; ! drawnCurve && shape <= LfoShapes::Square)
                for (const auto& point : curveFromShape (shape).points)
                    IlanaTrace::paintHandle (g, pointToScreen (point), traceColour);
            IlanaTrace::paintPlace (g, { dotX, dotY }, traceColour);
        }
        else
        {
            // A short fading tail, about 120 ms of the dot's travel (as
            // Vital's): fresher points bigger and brighter. A wrap or a jump
            // starts it over; Motion: Less draws the dot alone.
            const auto now = juce::Time::getMillisecondCounterHiRes();
            if (! IlanaAnim::fullMotion() || (! trail.empty() && std::abs (trail.back().x - dotX) > plot.getWidth() * 0.4f))
                trail.clear();
            if (IlanaAnim::fullMotion())
                trail.push_back ({ dotX, dotY, now });
            while (! trail.empty() && now - trail.front().time > 120.0)
                trail.pop_front();
            for (size_t i = 0; i + 1 < trail.size(); ++i)
            {
                const auto age = (float) ((now - trail[i].time) / 120.0);
                const auto fresh = juce::jlimit (0.0f, 1.0f, 1.0f - age);
                g.setColour (juce::Colours::white.withAlpha (0.35f * fresh));
                g.drawLine (trail[i].x, trail[i].y, trail[i + 1].x, trail[i + 1].y, 1.5f + 4.0f * fresh);
            }

            g.setColour (juce::Colours::white.withAlpha (0.9f));
            g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ dotX, dotY }));
        }

        // The value scale and the live reading (N16-4: one line in a big well):
        // +1 / 0 / -1 against the centre line, and where the dot is now.
        std::vector<std::pair<juce::String, float>> scaleLabels;
        if (plot.getHeight() > 120.0f)
        {
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            for (const auto [level, name] : { std::pair<float, const char*> { 1.0f, "+1" }, { 0.0f, "0" }, { -1.0f, "-1" } })
            {
                const auto y = centreY - level * halfHeight;
                if (level != 0.0f)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.05f));
                    g.fillRect (juce::Rectangle<float> (plot.getWidth(), 1.0f).withCentre ({ plot.getCentreX(), y }));
                }
                scaleLabels.push_back ({ name, y });
            }
            const auto readout = juce::String ("PHASE ") + juce::String (phase - std::floor (phase), 2) + juce::String (juce::CharPointer_UTF8 ("  \xc2\xb7  VALUE "))
                                 + (value >= 0.0f ? "+" : "") + juce::String (value, 2);
            g.setColour (traceColour.interpolatedWith (juce::Colours::white, 0.35f));
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            IlanaTheme::drawFitted (g, readout, juce::Rectangle<float> (wellArea().getX() + 12.0f, wellArea().getY() + 4.0f, 190.0f, 12.0f).toNearestInt(),
                                    juce::Justification::centredLeft, 1);
        }

        if (shape == IlanaSynthAudioProcessor::curveShape)
        {
            paintCurveHandles (g, plot, centreY, halfHeight);

            // The dragged point's place, or the segment's curve, beside it;
            // with no button down, the hovered one's (Impeccable re-score toward 35).
            const auto down = isMouseButtonDown();
            const auto shownPoint = down ? dragPoint : hoverPoint;
            const auto shownTension = down ? dragTension : (shownPoint < 0 ? hoverTension : -1);

            if (shownPoint >= 0 && shownPoint < (int) curve.points.size())
                paintReadout (g, pointToScreen (curve.points[(size_t) shownPoint]), pointReadout (shownPoint), plot);
            else if (shownTension >= 0 && shownTension + 1 < (int) curve.points.size())
                paintReadout (g, tensionHandle (shownTension), tensionReadout (shownTension), plot);
        }

        // The value scale last, on small plates just inside the graph's left edge: a node
        // or a trace at the edge never covers it.
        if (! minimal)
        {
            const auto tiny = IlanaTheme::font (IlanaTheme::TextSize::tiny);
            g.setFont (tiny);
            for (const auto& [name, y] : scaleLabels)
            {
                const auto width = juce::GlyphArrangement::getStringWidth (tiny, name) + 1.0f;
                const juce::Rectangle<float> box (plot.getX() - 8.0f, y - 12.0f, 24.0f, 11.0f); // (in the well's margin: the "0" is clear of the trace's start, S4-05)
                g.setColour (IlanaTheme::Ui::well.withAlpha (0.82f));
                g.fillRoundedRectangle (box.withWidth (width + 4.0f).translated (-2.0f, 0.0f), 2.0f);
                g.setColour (IlanaTheme::Ui::text3.withAlpha (0.8f));
                g.drawText (name, box, juce::Justification::centredLeft);
            }
        }

        // The snap grid's own control, on the graph wherever a drag makes
        // (or will make) a curve.
        if (! minimal && (shape == IlanaSynthAudioProcessor::curveShape || convertsToCurve (shape)))
        {
            // A menu, not a label: the pill ends in a chevron (V10-20).
            const auto chip = gridChipBounds();
            const auto label = brush != brushOff ? "PAINT " + juce::String (paintCells())
                                                 : gridDivisions > 0 ? "GRID " + juce::String (gridDivisions) : juce::String ("GRID OFF");
            const auto hovered = chip.contains (getMouseXYRelative().toFloat());
            IlanaTheme::paintPill (g, chip, {}, traceColour, shape == IlanaSynthAudioProcessor::curveShape && gridDivisions > 0, hovered ? 1.0f : 0.0f);
            g.setColour (hovered ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedBody, true).withKerningFactor (0.06f));
            g.drawText (label, chip.withTrimmedLeft ((float) Space::s8).withTrimmedRight (15.0f), juce::Justification::centredLeft);
            juce::Path chevron;
            const auto at = juce::Point<float> (chip.getRight() - 11.0f, chip.getCentreY());
            chevron.startNewSubPath (at.x - 3.0f, at.y - 1.5f);
            chevron.lineTo (at.x, at.y + 1.5f);
            chevron.lineTo (at.x + 3.0f, at.y - 1.5f);
            g.setColour (IlanaTheme::Ui::text2);
            g.strokePath (chevron, juce::PathStrokeType (1.3f));
        }

        // What a drag does on a preset wave, and what just happened after one.
        juce::String hint;
        auto hintAlpha = 0.0f;

        if (convertHint > 0.0f)
        {
            hint = "now an MSEG with the same points (undo puts the " + convertedFrom + " back)";
            hintAlpha = juce::jmin (1.0f, convertHint * 2.0f);
        }
        else if (convertsToCurve (shape) && isMouseOver())
        {
            hint = "drag to edit: the wave becomes an MSEG";
            hintAlpha = 0.8f;
        }

        if (hint.isNotEmpty())
        {
            const auto font = IlanaTheme::font (IlanaTheme::TextSize::tiny, true);
            const auto width = (float) juce::GlyphArrangement::getStringWidthInt (font, hint) + 16.0f;
            const auto box = juce::Rectangle<float> (width, 16.0f).withCentre ({ bounds.getCentreX(), bounds.getY() + 12.0f });
            g.setColour (juce::Colours::black.withAlpha (0.55f * hintAlpha));
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (traceColour.interpolatedWith (juce::Colours::white, 0.3f).withAlpha (hintAlpha));
            g.setFont (font);
            g.drawText (hint, box, juce::Justification::centred);
        }
    }

    // Preset waves turn into a Curve on the first drag. Draw and Steps edit
    // in place already, and the simulated shapes aren't a drawable cycle.
    static bool convertsToCurve (int shape)
    {
        return shape >= 0 && shape < LfoShapes::Count && shape != LfoShapes::Draw && shape != LfoShapes::Steps
               && shape != LfoShapes::Curve;
    }

    // The points a preset wave becomes as a Curve: the matching curve
    // preset where there is one, otherwise the picture on screen sampled.
    LfoCurve curveFromShape (int shape)
    {
        switch (shape)
        {
            case LfoShapes::Sine:     return LfoCurve::preset (0);
            case LfoShapes::Triangle: return LfoCurve::preset (1);
            case LfoShapes::SawUp:    return LfoCurve::preset (2);
            case LfoShapes::SawDown:  return LfoCurve::preset (3);
            case LfoShapes::Square:   return LfoCurve::preset (4);
            default: break;
        }

        LfoCurve curve;
        curve.points.clear();

        if (shape == LfoShapes::SampleHold)
        {
            // The eight held values the graph shows, as flat stairs.
            for (int step = 0; step < 8; ++step)
            {
                const auto value = sampleHoldPreview[(size_t) step];
                curve.points.push_back ({ (float) step / 8.0f, value, 0.0f });
                curve.points.push_back ({ (float) (step + 1) / 8.0f - 0.001f, value, 0.0f });
            }
            curve.points.push_back ({ 1.0f, sampleHoldPreview[0], 0.0f });
        }
        else
        {
            // The random and physics pictures, 16 points across the cycle
            // (the physics trace's first cycle).
            constexpr int points = 16;
            const auto physics = LfoShapes::isPhysics (shape);
            const std::vector<float> trace = physics ? physicsTrace (shape, juce::jmax (48, (int) plotArea().getWidth()))
                                                     : std::vector<float> (1, 0.0f);

            for (int i = 0; i <= points; ++i)
            {
                const auto phase = (double) i / (double) points;
                const auto value = physics ? trace[(size_t) juce::jlimit (0, (int) trace.size() - 1,
                                                                          (int) (phase / (double) physicsCycles * (double) (trace.size() - 1)))]
                                           : lfoShapeValue (shape, juce::jmin (0.9999, phase));
                curve.points.push_back ({ (float) phase, juce::jlimit (-1.0f, 1.0f, value), 0.0f });
            }
        }

        curve.sanitise();
        return curve;
    }

    // Sets this LFO's SHAPE (inside whatever undo step is open).
    void setShape (int shape)
    {
        if (auto* parameter = processorRef.apvts.getParameter ("lfo" + juce::String (index + 1) + "_shape"))
        {
            parameter->beginChangeGesture();
            HandEdit::set (*parameter, parameter->convertTo0to1 ((float) shape));
            parameter->endChangeGesture();
        }
    }

    // A preset wave becomes a Curve seeded with `seed`, and the graph says so.
    void convertToCurve (const LfoCurve& seed)
    {
        const auto shape = (int) readParam ("_shape");
        const juce::StringArray names { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "S&H" };
        convertedFrom = juce::isPositiveAndBelow (shape, names.size()) ? names[shape] : juce::String ("shape");
        processorRef.setLfoCurve (index, seed);
        setShape (IlanaSynthAudioProcessor::curveShape);
        curve = processorRef.getLfoCurve (index);
        convertHint = 1.6f;
        repaint();
    }

    juce::Rectangle<float> gridChipBounds() const
    {
        return getLocalBounds().toFloat().removeFromTop (22.0f).removeFromRight (84.0f).reduced (6.0f, 3.0f);
    }

    void showGridMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Snap to grid");

        for (const auto divisions : { 0, 4, 8, 16, 32 })
            menu.addItem (200 + divisions, divisions == 0 ? juce::String ("Off") : juce::String (divisions) + " columns",
                          true, gridDivisions == divisions);

        addBrushItems (menu);

        juce::Component::SafePointer<LfoDisplay> safeThis (this);
        MenuLook::show (menu, IlanaTheme::menuOptions (this), [safeThis] (int result)
        {
            if (safeThis != nullptr && result >= 200 && result < 300)
            {
                safeThis->gridDivisions = result - 200;
                safeThis->repaint();
            }
        });
    }

public:
    // For the UI test: the snap grid's column count (0 = off).
    int getGridDivisions() const { return gridDivisions; }
    void setGridDivisions (int divisions) { gridDivisions = divisions; repaint(); }

    // A small picture (PLAY's LFO card): no value scale, no GRID chip.
    void setMinimal (bool shouldBeMinimal) { minimal = shouldBeMinimal; setRepaintsOnMouseActivity (shouldBeMinimal); repaint(); }
    // The pop-up's graph: the ruler inside the frame, along its foot, so the frame takes the whole area (ilana 2026-10-29).
    void setRulerInside (bool inside) { rulerInside = inside; repaint(); }

private:
    void mouseDown (const juce::MouseEvent& event) override
    {
        const auto shape = (int) readParam ("_shape");
        pendingConvert = false;
        pendingOutputDrag = -1;
        cancelled = false;

        // A simulated shape's output tags drag its outputs onto knobs.
        if (LfoSimShapes::isSim (shape))
        {
            pendingOutputDrag = outputTagAt (event.position);
            return;
        }

        if (! minimal && (shape == IlanaSynthAudioProcessor::curveShape || convertsToCurve (shape)) && gridChipBounds().contains (event.position))
        {
            showGridMenu();
            return;
        }

        if (convertsToCurve (shape))
        {
            if (event.mods.isPopupMenu())
            {
                showCurveMenu (true);
                return;
            }

            // The first drag converts; a plain click changes nothing.
            processorRef.beginEdit (editName (IlanaSynthAudioProcessor::curveShape));
            pendingConvert = true;
            downPosition = event.position;
            return;
        }

        // One undo step per stroke (the curve's right-click menu makes its own).
        if (shape == 6 || shape == 7 || (shape == IlanaSynthAudioProcessor::curveShape && ! event.mods.isPopupMenu()))
            processorRef.beginEdit (editName (shape));

        cancelled = false;
        lastDrawStep = -1;
        rememberDrawing (shape);

        if (shape == IlanaSynthAudioProcessor::curveShape)
            curveMouseDown (event);
        else if (shape == 6)
            setCustomPoint (event.position);
        else if (shape == 7)
            setStepPoint (event.position);
    }

    // The values a stroke on the Draw or Steps shape starts from, for Esc.
    void rememberDrawing (int shape)
    {
        drawBackup.clear();

        if (shape == 6)
            for (int i = 0; i < IlanaSynthAudioProcessor::lfoDrawSteps; ++i)
                drawBackup.push_back (processorRef.getLfoCustomPoint (index, i));
        else if (shape == 7)
            for (int i = 0; i < 16; ++i)
                drawBackup.push_back (readParam (("_step" + juce::String (i + 1)).toRawUTF8()));
    }

    // Esc during a drag puts back what the stroke changed.
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() != juce::KeyPress::escapeKey || ! isMouseButtonDown() || cancelled)
            return false;

        const auto shape = (int) readParam ("_shape");

        if (pendingConvert)
        {
            pendingConvert = false;
        }
        else if (shape == IlanaSynthAudioProcessor::curveShape && (dragPoint >= 0 || dragTension >= 0))
        {
            dragPoint = dragTension = -1;
            curve = curveAtDown;
            commitCurve();
        }
        else if (shape == 6 && ! drawBackup.empty())
        {
            for (int i = 0; i < (int) drawBackup.size(); ++i)
                processorRef.setLfoCustomPoint (index, i, drawBackup[(size_t) i]);
            repaint();
        }
        else if (shape == 7 && ! drawBackup.empty())
        {
            for (int i = 0; i < (int) drawBackup.size(); ++i)
                if (auto* parameter = processorRef.apvts.getParameter ("lfo" + juce::String (index + 1) + "_step" + juce::String (i + 1)))
                    HandEdit::set (*parameter, parameter->convertTo0to1 (drawBackup[(size_t) i]));
            repaint();
        }
        else
        {
            return false;
        }

        cancelled = true;
        return true;
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto shape = (int) readParam ("_shape");
        auto cursor = juce::MouseCursor::CrosshairCursor;

        if (LfoSimShapes::isSim (shape))
        {
            cursor = outputTagAt (event.position) >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor;
        }
        else if (shape == IlanaSynthAudioProcessor::curveShape)
        {
            curve = processorRef.getLfoCurve (index);

            const auto point = hitPoint (event.position);
            const auto tension = point < 0 ? hitTension (event.position) : -1;

            if ((! minimal && gridChipBounds().contains (event.position)) || point >= 0 || tension >= 0)
                cursor = juce::MouseCursor::PointingHandCursor;

            setHovered (point, tension);
        }

        setMouseCursor (cursor);
    }

    void mouseExit (const juce::MouseEvent&) override { setHovered (-1, -1); }

    // The point or curve dot under the pointer, whose value shows beside it.
    void setHovered (int point, int tension)
    {
        if (point == hoverPoint && tension == hoverTension)
            return;

        hoverPoint = point;
        hoverTension = tension;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (cancelled)
            return;

        if (pendingOutputDrag >= 0)
        {
            if (event.getDistanceFromDragStart() >= 4)
                if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this); container != nullptr && ! container->isDragAndDropActive())
                {
                    const auto source = pendingOutputDrag == 1 ? Mod::lfoBSourceFor (index) : Mod::lfoSourceFor (index);
                    pendingOutputDrag = -1;
                    container->startDragging ("modsource:" + juce::String ((int) source), this);
                }
            return;
        }

        if (pendingConvert)
        {
            // Seeded with the wave's points, then this drag edits the curve
            // from where it started: grabbing a corner moves it.
            pendingConvert = false;
            convertToCurve (curveFromShape ((int) readParam ("_shape")));
            curvePress (downPosition);
        }

        const auto shape = (int) readParam ("_shape");

        if (shape == IlanaSynthAudioProcessor::curveShape)
            curveMouseDrag (event);
        else if (shape == 6)
            setCustomPoint (event.position);
        else if (shape == 7)
            setStepPoint (event.position);
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        if ((int) readParam ("_shape") != IlanaSynthAudioProcessor::curveShape)
            return;

        processorRef.performEdit (editName (IlanaSynthAudioProcessor::curveShape), [this, &event]
        {
            curve = processorRef.getLfoCurve (index);
            const auto hit = hitPoint (event.position);

            // Double-click removes a point (the ends stay) or straightens a segment.
            if (hit > 0 && hit < (int) curve.points.size() - 1)
            {
                curve.points.erase (curve.points.begin() + hit);
                commitCurve();
            }
            else if (const auto segment = hitTension (event.position); segment >= 0)
            {
                curve.points[(size_t) segment].tension = 0.0f;
                commitCurve();
            }
        });
    }

    // The undo step's name for an edit of this LFO's shape.
    juce::String editName (int shape) const
    {
        return "LFO " + juce::String (index + 1) + (shape == IlanaSynthAudioProcessor::curveShape ? " curve"
                                                    : shape == 6 ? " drawing" : " steps");
    }

    void lookAndFeelChanged() override
    {
        if (followsTheme)
            traceColour = IlanaTheme::accent();
    }

private:
    // ---- Curve shape editing --------------------------------------------

    // The well frames the graph; the ruler (one cycle's time, or the step
    // numbers) sits under it, outside the frame, as on the envelope graphs
    // (UI review 7, S7-26 / I7-29). A simulated shape draws its own scope
    // in the whole area.
    static constexpr float rulerHeight = 14.0f;

    juce::Rectangle<float> wellArea() const
    {
        const auto bounds = getLocalBounds().toFloat();
        if (minimal)
            return bounds;
        return LfoSimShapes::isSim ((int) readParam ("_shape")) || rulerInside ? bounds : bounds.withTrimmedBottom (rulerHeight + 2.0f);
    }

    // How far a full swing goes from the centre line, of the plot's height (PLAY's small graph uses all it has).
    float reach() const { return minimal ? 0.46f : 0.42f; }

    juce::Rectangle<float> plotArea() const
    {
        if (minimal)
            return wellArea().reduced (8.0f, 7.0f);
        if (rulerInside && ! LfoSimShapes::isSim ((int) readParam ("_shape")))
            return wellArea().reduced (10.0f, 0.0f).withTrimmedTop (12.0f).withTrimmedBottom (rulerHeight + 8.0f);
        return wellArea().reduced (10.0f, 14.0f);
    }

    // The ruler's top: under the frame, or inside it along its foot.
    float rulerTop() const { return (float) getHeight() - rulerHeight - (rulerInside ? 3.0f : 0.0f); }

    // One cycle's ruler under the graph: its time at RATE in Hz, or note
    // values while SYNC is on, at the quarters.
    // (UI review 31, 38) A soft gradient under the line in the LFO's colour: strongest at the wave's peaks, gone at
    // the zero line, mirrored below it, so the shape reads as a body of light and not a bare 2 px line.
    void paintGradientFill (juce::Graphics& g, const juce::Path& path, juce::Rectangle<float> plot, float centreY, float halfHeight) const
    {
        if (path.isEmpty())
            return;
        // (PLAY's: one body of light down to the graph's foot.)
        if (minimal)
        {
            IlanaTrace::paintArea (g, path, traceColour, centreY + halfHeight, plot.getX(), path.getCurrentPosition().x);
            return;
        }
        auto filled = path;
        const auto end = path.getCurrentPosition();
        filled.lineTo (end.x, centreY);
        filled.lineTo (plot.getX(), centreY);
        filled.closeSubPath();
        for (const auto above : { true, false })
        {
            const juce::Graphics::ScopedSaveState state (g);
            const auto whole = getLocalBounds().toFloat();
            g.reduceClipRegion ((above ? whole.withBottom (centreY) : whole.withTop (centreY)).toNearestIntEdges());
            const auto peakY = above ? centreY - halfHeight : centreY + halfHeight;
            g.setGradientFill (juce::ColourGradient (traceColour.withAlpha (0.24f), plot.getX(), peakY,
                                                     traceColour.withAlpha (0.0f), plot.getX(), centreY, false));
            g.fillPath (filled);
        }
    }

    void paintTimeRuler (juce::Graphics& g, juce::Rectangle<float> plot) const
    {
        if (minimal)
            return;
        const auto rulerY = rulerTop();
        // A modulated rate no longer lasts its division: times label it then.
        const auto synced = readParam ("_sync") > 0.5f && std::abs (rateModulation()) < 0.002f;
        juce::StringArray labels;

        if (synced)
        {
            const auto* division = processorRef.apvts.getParameter ("lfo" + juce::String (index + 1) + "_div");
            const auto name = division != nullptr ? division->getCurrentValueAsText() : juce::String ("1/4");
            const auto denominator = name.fromFirstOccurrenceOf ("/", false, false).getIntValue();
            const auto plain = name.startsWith ("1/") && denominator > 0 && name.containsOnly ("0123456789/");
            for (int quarter = 0; quarter <= 4; ++quarter)
            {
                if (quarter == 0)
                    labels.add ("0");
                else if (quarter == 4)
                    labels.add (name);
                else if (plain)
                {
                    // quarter / (4 * denominator), reduced.
                    auto top = quarter, bottom = 4 * denominator;
                    while (top % 2 == 0 && bottom % 2 == 0)
                        top /= 2, bottom /= 2;
                    labels.add (juce::String (top) + "/" + juce::String (bottom));
                }
                else
                    labels.add (quarter == 2 ? juce::String (juce::CharPointer_UTF8 ("\xc2\xbd")) : juce::String());
            }
        }
        else
        {
            const auto rate = (float) currentRate();
            for (int quarter = 0; quarter <= 4; ++quarter)
            {
                const auto seconds = (double) quarter * 0.25 / (double) rate;
                labels.add (quarter == 0 ? juce::String ("0 ms")
                                         : seconds < 1.0 ? juce::String (juce::roundToInt (seconds * 1000.0)) + " ms"
                                                         : juce::String (seconds, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " s");
            }
        }

        const auto font = IlanaTheme::font (IlanaTheme::TextSize::tiny);
        g.setFont (font);
        auto lastRight = -1.0e9f;
        for (int quarter = 0; quarter <= 4; ++quarter)
        {
            const auto x = plot.getX() + plot.getWidth() * (float) quarter / 4.0f;
            g.setColour (juce::Colours::white.withAlpha (quarter == 0 || quarter == 4 ? 0.0f : 0.04f));
            g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withPosition (x, plot.getY()));
            const auto& text = labels[quarter];
            if (text.isEmpty())
                continue;
            const auto width = (float) juce::GlyphArrangement::getStringWidthInt (font, text) + 4.0f;
            const auto left = juce::jlimit (0.0f, (float) getWidth() - width, x - width * 0.5f);
            if (left < lastRight + 6.0f)
                continue;
            lastRight = left + width;
            g.setColour (juce::Colours::white.withAlpha (0.18f));
            g.fillRect (juce::Rectangle<float> (1.0f, 3.0f).withPosition (x, rulerY - 1.0f));
            g.setColour (IlanaTheme::Ui::text3);
            g.drawText (text, juce::Rectangle<float> (left, rulerY + 2.0f, width, 12.0f), juce::Justification::centred);
        }
    }

    juce::Point<float> pointToScreen (const LfoCurve::Point& point) const
    {
        const auto plot = plotArea();
        return { plot.getX() + point.x * plot.getWidth(), plot.getCentreY() - point.y * plot.getHeight() * reach() };
    }

    // The little dot halfway along a segment that bends it.
    juce::Point<float> tensionHandle (int segment) const
    {
        const auto& a = curve.points[(size_t) segment];
        const auto& b = curve.points[(size_t) segment + 1];
        const auto plot = plotArea();
        const auto midX = 0.5f * (a.x + b.x);
        const auto y = a.y + (b.y - a.y) * LfoCurve::bend (0.5f, a.tension);
        return { plot.getX() + midX * plot.getWidth(), plot.getCentreY() - y * plot.getHeight() * reach() };
    }

    juce::String pointReadout (int point) const
    {
        const auto& p = curve.points[(size_t) point];
        return "POINT  " + juce::String (juce::roundToInt (p.x * 100.0f)) + "%  " + (p.y >= 0.0f ? "+" : "") + juce::String (p.y, 2);
    }

    juce::String tensionReadout (int segment) const
    {
        const auto tension = curve.points[(size_t) segment].tension;
        return "CURVE  " + juce::String (tension >= 0.0f ? "+" : "") + juce::String (tension, 2);
    }

    int hitPoint (juce::Point<float> position) const
    {
        for (int i = 0; i < (int) curve.points.size(); ++i)
            if (pointToScreen (curve.points[(size_t) i]).getDistanceFrom (position) < 8.0f)
                return i;

        return -1;
    }

    int hitTension (juce::Point<float> position) const
    {
        for (int i = 0; i + 1 < (int) curve.points.size(); ++i)
            if (curve.points[(size_t) i + 1].x - curve.points[(size_t) i].x > 0.02f
                && tensionHandle (i).getDistanceFrom (position) < 7.0f)
                return i;

        return -1;
    }

    float snapX (float x) const
    {
        return gridDivisions > 0 ? std::round (x * (float) gridDivisions) / (float) gridDivisions : x;
    }

    float snapY (float y) const
    {
        return gridDivisions > 0 ? std::round (y * 4.0f) / 4.0f : y;
    }

    void curveMouseDown (const juce::MouseEvent& event)
    {
        curve = processorRef.getLfoCurve (index);
        curveAtDown = curve;
        dragPoint = -1;
        dragTension = -1;

        if (event.mods.isPopupMenu())
        {
            showCurveMenu (false);
            return;
        }

        curvePress (event.position);
    }

public:
    // The paint brush (ilana 2026-10-28, as Vital's LFO paint): with one on,
    // a press or drag on the curve stamps the brush into each grid cell it
    // crosses (16 cells while the grid is off), as tall as the pointer is
    // high. It writes ordinary curve points, so patches keep their format.
    enum Brush { brushOff = 0, brushStep, brushRampUp, brushRampDown, brushTriangle, brushBump, brushCount };
    static juce::StringArray brushNames() { return { "Off", "Step", "Ramp up", "Ramp down", "Triangle", "Bump" }; }
    void setBrush (int newBrush) { brush = juce::jlimit (0, brushCount - 1, newBrush); repaint(); }
    int paintCells() const { return gridDivisions > 0 ? gridDivisions : 16; }

    // Stamps the brush into the cell under `position` (and the ones a fast
    // stroke skipped since the last), then commits the curve.
    void paintAt (juce::Point<float> position)
    {
        const auto plot = plotArea();
        const auto cells = paintCells();
        const auto cell = juce::jlimit (0, cells - 1, (int) std::floor ((position.x - plot.getX()) / plot.getWidth() * (float) cells));
        const auto level = valueFromY (position.y, plot);
        curve = processorRef.getLfoCurve (index);
        const auto from = lastPaintCell < 0 ? cell : lastPaintCell;

        for (int c = juce::jmin (from, cell); c <= juce::jmax (from, cell); ++c)
            if (c == cell || c != lastPaintCell)
                stampCell (curve, c, cells, level);

        lastPaintCell = cell;
        commitCurve();
    }

    void stampCell (LfoCurve& target, int cell, int cells, float level) const
    {
        const auto x0 = (float) cell / (float) cells, x1 = (float) (cell + 1) / (float) cells;
        const auto end = x1 - 0.0005f, mid = 0.5f * (x0 + x1);
        auto& points = target.points;
        points.erase (std::remove_if (points.begin(), points.end(), [x0, x1] (const LfoCurve::Point& p) { return p.x >= x0 && p.x < x1; }),
                      points.end());
        std::vector<LfoCurve::Point> stamp;

        switch (brush)
        {
            case brushStep:     stamp = { { x0, level, 0.0f }, { end, level, 0.0f } }; break;
            case brushRampUp:   stamp = { { x0, 0.0f, 0.0f }, { end, level, 0.0f } }; break;
            case brushRampDown: stamp = { { x0, level, 0.0f }, { end, 0.0f, 0.0f } }; break;
            case brushTriangle: stamp = { { x0, 0.0f, 0.0f }, { mid, level, 0.0f }, { end, 0.0f, 0.0f } }; break;
            case brushBump:     stamp = { { x0, 0.0f, -0.5f }, { mid, level, 0.5f }, { end, 0.0f, 0.0f } }; break;
            default: return;
        }

        points.insert (points.end(), stamp.begin(), stamp.end());
        std::stable_sort (points.begin(), points.end(), [] (const LfoCurve::Point& a, const LfoCurve::Point& b) { return a.x < b.x; });

        // The end point stays at 1 (the curve's shape is a cycle): the last cell's stamp ends on it.
        if (points.back().x < 1.0f)
            points.push_back ({ 1.0f, cell == cells - 1 ? stamp.back().y : points.front().y, 0.0f });
    }

private:
    // Grabs the point or bend handle under `position`, or adds a point there.
    void curvePress (juce::Point<float> position)
    {
        if (brush != brushOff)
        {
            lastPaintCell = -1;
            dragPoint = dragTension = -1;
            paintAt (position);
            return;
        }

        curve = processorRef.getLfoCurve (index);
        curveAtDown = curve;
        dragPoint = hitPoint (position);
        dragTension = dragPoint < 0 ? hitTension (position) : -1;

        if (dragPoint < 0 && dragTension < 0)
        {
            // Empty space: add a point there and start dragging it.
            const auto plot = plotArea();
            LfoCurve::Point point;
            point.x = snapX (juce::jlimit (0.001f, 0.999f, (position.x - plot.getX()) / plot.getWidth()));
            point.y = snapY (valueFromY (position.y, plot));

            auto insertAt = curve.points.begin();

            while (insertAt != curve.points.end() && insertAt->x <= point.x)
                ++insertAt;

            dragPoint = (int) std::distance (curve.points.begin(), curve.points.insert (insertAt, point));
            commitCurve();
        }

        if (dragTension >= 0)
            dragStartTension = curve.points[(size_t) dragTension].tension;
    }

    void curveMouseDrag (const juce::MouseEvent& event)
    {
        if (brush != brushOff)
        {
            paintAt (event.position);
            return;
        }

        const auto plot = plotArea();

        if (dragPoint >= 0 && dragPoint < (int) curve.points.size())
        {
            auto& point = curve.points[(size_t) dragPoint];
            const auto last = (int) curve.points.size() - 1;

            if (dragPoint > 0 && dragPoint < last)
            {
                const auto low = curve.points[(size_t) dragPoint - 1].x;
                const auto high = curve.points[(size_t) dragPoint + 1].x;
                point.x = juce::jlimit (low, high, snapX ((event.position.x - plot.getX()) / plot.getWidth()));
            }

            point.y = snapY (valueFromY (event.position.y, plot));
            commitCurve();
        }
        else if (dragTension >= 0)
        {
            // Dragging towards the segment's end makes it arrive late.
            const auto& a = curve.points[(size_t) dragTension];
            const auto& b = curve.points[(size_t) dragTension + 1];
            const auto direction = b.y >= a.y ? 1.0f : -1.0f;
            const auto delta = (float) event.getDistanceFromDragStartY() * 0.012f * direction;
            curve.points[(size_t) dragTension].tension = juce::jlimit (-1.0f, 1.0f, dragStartTension + delta);
            commitCurve();
        }
    }

    void commitCurve()
    {
        processorRef.setLfoCurve (index, curve);
        curve = processorRef.getLfoCurve (index);
        repaint();
    }

    void addBrushItems (juce::PopupMenu& menu, bool header = true)
    {
        if (header)
            menu.addSectionHeader ("Paint brush");

        juce::Component::SafePointer<LfoDisplay> safeThis (this);
        const auto names = brushNames();
        for (int b = 0; b < brushCount; ++b)
            menu.addItem (names[b], true, brush == b, [safeThis, b] { if (safeThis != nullptr) safeThis->setBrush (b); });
    }

    // Your own shapes (ilana 2026-10-28, as Vital's and Serum's LFO shape
    // libraries): .ilanalfo files (the curve's points as text) in an
    // "LFO Shapes" folder beside your presets, listed in the curve's menu.
    juce::File shapesFolder() const { return processorRef.getUserPresetDirectory().getChildFile ("LFO Shapes"); }

    juce::Array<juce::File> savedShapes() const
    {
        auto files = shapesFolder().findChildFiles (juce::File::findFiles, false, "*.ilanalfo");
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b)
                   { return a.getFileNameWithoutExtension().compareNatural (b.getFileNameWithoutExtension(), false) < 0; });
        return files;
    }

public:
    bool saveShapeTo (const juce::File& file) const
    {
        file.getParentDirectory().createDirectory();
        return file.replaceWithText (processorRef.getLfoCurve (index).toString());
    }

    void loadShapeFrom (const juce::File& file)
    {
        const auto text = file.loadFileAsString().trim();

        if (text.isEmpty())
            return;

        processorRef.performEdit ("LFO " + juce::String (index + 1) + " shape " + file.getFileNameWithoutExtension(), [this, &text]
        {
            if ((int) readParam ("_shape") != IlanaSynthAudioProcessor::curveShape)
                setShape (IlanaSynthAudioProcessor::curveShape);
            curve = LfoCurve::fromString (text);
            commitCurve();
        });
    }

private:
    void addShapeLibraryItems (juce::PopupMenu& menu)
    {
        juce::Component::SafePointer<LfoDisplay> safeThis (this);
        juce::PopupMenu mine;

        for (const auto& file : savedShapes())
            mine.addItem (file.getFileNameWithoutExtension(), true, false, [safeThis, file] { if (safeThis != nullptr) safeThis->loadShapeFrom (file); });

        if (mine.getNumItems() == 0)
            mine.addItem ("None saved yet", false, false, nullptr);

        mine.addSeparator();
        mine.addItem (juce::String (juce::CharPointer_UTF8 ("Load a shape file\xe2\x80\xa6")), true, false, [safeThis]
        {
            if (safeThis == nullptr)
                return;
            safeThis->shapeChooser = std::make_unique<juce::FileChooser> ("Load LFO shape", safeThis->shapesFolder(), "*.ilanalfo");
            safeThis->shapeChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                                 [safeThis] (const juce::FileChooser& chooser)
                                                 {
                                                     if (safeThis != nullptr && chooser.getResult().existsAsFile())
                                                         safeThis->loadShapeFrom (chooser.getResult());
                                                 });
        });
        mine.addItem ("Open the shapes folder", true, false, [safeThis]
        {
            if (safeThis == nullptr)
                return;
            safeThis->shapesFolder().createDirectory();
            safeThis->shapesFolder().revealToUser();
        });
        menu.addSubMenu ("My shapes", mine);

        menu.addItem (juce::String (juce::CharPointer_UTF8 ("Save shape\xe2\x80\xa6")), true, false, [safeThis]
        {
            if (safeThis == nullptr)
                return;
            safeThis->shapesFolder().createDirectory();
            safeThis->shapeChooser = std::make_unique<juce::FileChooser> ("Save LFO shape", safeThis->shapesFolder().getChildFile ("My Shape.ilanalfo"), "*.ilanalfo");
            safeThis->shapeChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                                     | juce::FileBrowserComponent::warnAboutOverwriting,
                                                 [safeThis] (const juce::FileChooser& chooser)
                                                 {
                                                     if (safeThis != nullptr && chooser.getResult() != juce::File())
                                                         safeThis->saveShapeTo (chooser.getResult().withFileExtension ("ilanalfo"));
                                                 });
        });
    }

    // The shape menu. On a preset wave (`converting`) every edit first
    // turns it into a Curve with the wave's points, in the same undo step.
    void showCurveMenu (bool converting)
    {
        juce::PopupMenu shapes;
        const auto names = LfoCurve::getPresetNames();

        for (int i = 0; i < names.size(); ++i)
            shapes.addItem (100 + i, names[i]);

        juce::PopupMenu grid;

        for (const auto divisions : { 0, 4, 8, 16, 32 })
            grid.addItem (200 + divisions, divisions == 0 ? juce::String ("Off") : juce::String (divisions),
                          true, gridDivisions == divisions);

        juce::PopupMenu menu;

        if (converting)
            menu.addItem (400, "Edit as an MSEG (same points)");

        menu.addSubMenu ("Load shape", shapes);
        addShapeLibraryItems (menu);
        menu.addSubMenu ("Snap to grid", grid);
        {
            juce::PopupMenu brushes;
            addBrushItems (brushes, false);
            menu.addSubMenu ("Paint brush", brushes, true, nullptr, brush != brushOff);
        }
        menu.addSeparator();
        menu.addItem (300, "Flip vertically");
        menu.addItem (301, "Reverse");
        menu.addSeparator();
        menu.addItem (401, "Use 16 steps (Steps shape)");

        juce::Component::SafePointer<LfoDisplay> safeThis (this);
        MenuLook::show (menu, IlanaTheme::menuOptions (this),
                            [safeThis, converting] (int result)
                            {
                                if (safeThis == nullptr || result == 0)
                                    return;

                                auto& self = *safeThis;

                                if (result >= 200 && result < 300)
                                {
                                    self.gridDivisions = result - 200;
                                    self.repaint();
                                    return;
                                }

                                if (result == 401)
                                {
                                    self.processorRef.performEdit ("LFO " + juce::String (self.index + 1) + " shape",
                                                                   [&self] { self.setShape (LfoShapes::Steps); });
                                    self.repaint();
                                    return;
                                }

                                self.processorRef.beginEdit (self.editName (IlanaSynthAudioProcessor::curveShape));

                                if (converting)
                                    self.convertToCurve (self.curveFromShape ((int) self.readParam ("_shape")));

                                self.curve = self.processorRef.getLfoCurve (self.index);

                                if (result >= 100 && result < 200)
                                    self.curve = LfoCurve::preset (result - 100);
                                else if (result == 300)
                                    for (auto& point : self.curve.points)
                                        point.y = -point.y;
                                else if (result == 301)
                                {
                                    for (auto& point : self.curve.points)
                                    {
                                        point.x = 1.0f - point.x;
                                        point.tension = -point.tension;
                                    }

                                    std::reverse (self.curve.points.begin(), self.curve.points.end());

                                    // Tension belongs to the segment's start point,
                                    // which moved one place along.
                                    for (size_t i = 0; i + 1 < self.curve.points.size(); ++i)
                                        self.curve.points[i].tension = self.curve.points[i + 1].tension;
                                }

                                self.commitCurve();
                                self.processorRef.endEdit();
                            });
    }

    void paintCurveGrid (juce::Graphics& g, juce::Rectangle<float> plot, float centreY, float halfHeight) const
    {
        if (gridDivisions <= 0)
            return;

        g.setColour (juce::Colours::white.withAlpha (0.05f));

        for (int i = 1; i < gridDivisions; ++i)
            g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withPosition (plot.getX() + plot.getWidth() * (float) i / (float) gridDivisions,
                                                                                     plot.getY()));

        for (const auto level : { -1.0f, -0.5f, 0.5f, 1.0f })
            g.fillRect (juce::Rectangle<float> (plot.getWidth(), 1.0f).withPosition (plot.getX(), centreY - level * halfHeight));
    }

    void paintCurveHandles (juce::Graphics& g, juce::Rectangle<float>, float, float) const
    {
        for (int i = 0; i + 1 < (int) curve.points.size(); ++i)
        {
            if (curve.points[(size_t) i + 1].x - curve.points[(size_t) i].x <= 0.02f || (minimal && ! isMouseOver()))
                continue;

            g.setColour (traceColour.withAlpha (0.8f));
            g.drawEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (tensionHandle (i)), 1.2f);
        }

        if (minimal)
        {
            for (const auto& point : curve.points)
                IlanaTrace::paintHandle (g, pointToScreen (point), traceColour);
            return;
        }

        for (const auto& point : curve.points)
        {
            const auto centre = pointToScreen (point);
            g.setColour (traceColour.withAlpha (0.35f));
            g.fillEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre (centre));
            g.setColour (juce::Colours::white);
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (centre));
        }

        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
        // The whole hint at any width: the longest wording that fits (nothing cut).
        // (The ruler inside the well, as in the EDIT pop-up, owns the foot: the hint then sits in the top
        // margin, left of the GRID chip, instead of on top of the times. UI review 30.)
        const auto hintBox = rulerInside ? wellArea().toNearestInt().reduced (10, 2).removeFromTop (12).withRight ((int) gridChipBounds().getX() - 8)
                                         : wellArea().toNearestInt().reduced (10, 2).removeFromBottom (12);
        const auto hintFont = IlanaTheme::font (IlanaTheme::TextSize::tiny);
        juce::String hint;
        auto hintFits = false;
        for (const auto* wording : { "click: add   drag: move   dot on a line: curve   double-click: delete   right-click: shapes",
                                     "click: add   drag: move   dot: curve   double-click: delete   right-click: shapes",
                                     "click: add   drag: move   dot: curve   double-click: delete",
                                     "click: add   drag: move   double-click: delete",
                                     "click: add   drag: move" })
        {
            hint = wording;
            hintFits = juce::GlyphArrangement::getStringWidth (hintFont, hint) <= (float) hintBox.getWidth();
            if (hintFits)
                break;
        }
        // No room even for the shortest: say nothing rather than cut it (the tooltip and the right-click menu say it).
        // Nor over the curve's own points: they are what the hint is about.
        for (const auto& point : curve.points)
            if (hintBox.toFloat().expanded ((float) Space::s6).contains (pointToScreen (point)))
                hintFits = false;
        if (hintFits)
            IlanaTheme::drawFitted (g, hint, hintBox, juce::Justification::centredLeft, 1);
    }

    // Simulated physics output across physicsCycles cycles, one value per
    // pixel, for the current shape and PHYSICS A / B. Rebuilt on change.
    const std::vector<float>& physicsTrace (int shape, int width)
    {
        const auto a = readParam ("_phys_a");
        const auto b = readParam ("_phys_b");
        width = juce::jmax (2, width);

        if (shape != traceShape || a != traceA || b != traceB || width != (int) physicsValues.size())
        {
            traceShape = shape;
            traceA = a;
            traceB = b;
            physicsValues.assign ((size_t) width, 0.0f);

            // The physics run in cycles, so any rate gives the same picture.
            constexpr int stepsPerCycle = 2048;
            const auto totalSteps = stepsPerCycle * physicsCycles;
            LfoChaos state;
            state.resetPhysics (shape, a);
            state.physicsOut = juce::jlimit (-1.0f, 1.0f, state.physicsOut);

            for (int step = 0, x = 0; step <= totalSteps && x < width; ++step)
            {
                if (step * (width - 1) >= x * totalSteps)
                    physicsValues[(size_t) x++] = state.physicsOut;

                state.advancePhysics (shape, 1.0 / stepsPerCycle, a, b);
            }
        }

        return physicsValues;
    }

    static float interpolateCustom (const std::array<float, IlanaSynthAudioProcessor::lfoDrawSteps>& table, double phase)
    {
        const auto position = phase * (double) IlanaSynthAudioProcessor::lfoDrawSteps;
        const auto index = (int) position % IlanaSynthAudioProcessor::lfoDrawSteps;
        const auto next = (index + 1) % IlanaSynthAudioProcessor::lfoDrawSteps;
        const auto frac = (float) (position - std::floor (position));

        return table[(size_t) index] + (table[(size_t) next] - table[(size_t) index]) * frac;
    }

    void setCustomPoint (juce::Point<float> position)
    {
        const auto plot = plotArea();

        if (plot.getWidth() <= 1.0f)
            return;

        const auto step = juce::jlimit (0, IlanaSynthAudioProcessor::lfoDrawSteps - 1,
                                        (int) ((position.x - plot.getX()) / plot.getWidth()
                                               * (float) IlanaSynthAudioProcessor::lfoDrawSteps));
        const auto value = valueFromY (position.y, plot);

        // A fast stroke skips columns between mouse events: fill them in.
        IlanaDrag::paintRun (lastDrawStep, lastDrawValue, step, value,
                             [this] (int s, float v) { processorRef.setLfoCustomPoint (index, s, v); });
        lastDrawStep = step;
        lastDrawValue = value;
        repaint();
    }

    void setStepPoint (juce::Point<float> position)
    {
        const auto plot = plotArea();

        if (plot.getWidth() <= 1.0f)
            return;

        const auto step = juce::jlimit (0, 15, (int) ((position.x - plot.getX()) / plot.getWidth() * 16.0f));
        const auto value = valueFromY (position.y, plot);
        draggedStep = step;

        // A fast stroke skips bars between mouse events: fill them in.
        IlanaDrag::paintRun (lastDrawStep, lastDrawValue, step, value, [this] (int s, float v)
        {
            if (auto* parameter = processorRef.apvts.getParameter ("lfo" + juce::String (index + 1)
                                                                  + "_step" + juce::String (s + 1)))
            {
                if (gestureParameter != parameter)
                {
                    if (gestureParameter != nullptr)
                        gestureParameter->endChangeGesture();

                    gestureParameter = parameter;
                    gestureParameter->beginChangeGesture();
                }

                HandEdit::set (*parameter, parameter->convertTo0to1 (v));
            }
        });
        lastDrawStep = step;
        lastDrawValue = value;
        repaint();
    }

    // Steps (UI review 6, V6-20 / I6-20: the LFO's own step editor, no
    // second copy on another page): sixteen bars from the centre line, the
    // one playing lit, numbered every four, the dragged one's value beside it.
    void paintSteps (juce::Graphics& g, juce::Rectangle<float> bounds)
    {
        const auto plot = bounds.reduced (10.0f, 14.0f);
        const auto centreY = plot.getCentreY();
        const auto halfHeight = plot.getHeight() * reach();
        const auto stepWidth = plot.getWidth() / 16.0f;
        const auto playing = juce::jlimit (0, 15, (int) (phaseSmoother.get (processorRef.getLfoPhase (index), currentRate()) * 16.0f));
        // The step under the mouse lights as well, as an arp lane's does.
        const auto mouse = getMouseXYRelative().toFloat();
        const auto hovered = isMouseOver() && plot.getWidth() > 1.0f
                                 ? juce::jlimit (0, 15, (int) ((mouse.x - plot.getX()) / plot.getWidth() * 16.0f)) : -1;

        g.setColour (juce::Colours::white.withAlpha (0.04f));
        for (const auto level : { -1.0f, -0.5f, 0.5f, 1.0f })
            g.fillRect (juce::Rectangle<float> (plot.getWidth(), 1.0f).withPosition (plot.getX(), centreY - level * halfHeight));
        g.setColour (juce::Colours::white.withAlpha (0.1f));
        g.fillRect (juce::Rectangle<float> (plot.getWidth(), 1.0f).withCentre ({ plot.getCentreX(), centreY }));

        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));

        for (int step = 0; step < 16; ++step)
        {
            const auto value = readParam (("_step" + juce::String (step + 1)).toRawUTF8());
            const auto x = plot.getX() + (float) step * stepWidth;
            const auto y = centreY - value * halfHeight;
            const auto lit = step == playing || step == draggedStep || step == hovered;

            g.setColour (traceColour.withAlpha (lit ? 0.95f : 0.6f));
            g.fillRect (juce::Rectangle<float> (x + 1.5f, juce::jmin (y, centreY), juce::jmax (1.0f, stepWidth - 3.0f),
                                                juce::jmax (1.5f, std::abs (y - centreY))));

            if (step > 0)
            {
                g.setColour (juce::Colours::white.withAlpha (step % 4 == 0 ? 0.14f : 0.05f));
                g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withPosition (x, plot.getY()));
            }

            // Every step numbered on the ruler under the graph, as the arp's
            // lanes are (UI review 7, I7-29); every fourth where they crowd.
            if (stepWidth >= 16.0f || step % 4 == 0)
            {
                g.setColour (step % 4 == 0 || lit ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3);
                g.drawText (juce::String (step + 1), juce::Rectangle<float> (x, rulerTop() + 2.0f, stepWidth, 12.0f),
                            juce::Justification::centred);
            }
        }

        if (draggedStep >= 0)
        {
            const auto value = readParam (("_step" + juce::String (draggedStep + 1)).toRawUTF8());
            paintReadout (g, { plot.getX() + ((float) draggedStep + 0.5f) * stepWidth, centreY - value * halfHeight },
                          "STEP " + juce::String (draggedStep + 1) + "  " + (value >= 0.0f ? "+" : "") + juce::String (value, 2), plot);
        }
    }

    // A value shown beside what is being dragged (every curve editor does
    // this the same way).
    void paintReadout (juce::Graphics& g, juce::Point<float> anchor, const juce::String& text, juce::Rectangle<float> area) const
    {
        const auto font = IlanaTheme::font (IlanaTheme::TextSize::label, true);
        const auto width = (float) juce::GlyphArrangement::getStringWidthInt (font, text) + 14.0f;
        auto box = juce::Rectangle<float> (width, 17.0f).withCentre ({ anchor.x, anchor.y - 18.0f });
        if (box.getY() < area.getY())
            box.setY (anchor.y + 10.0f);
        box.setX (juce::jlimit (area.getX(), juce::jmax (area.getX(), area.getRight() - width), box.getX()));
        g.setColour (juce::Colours::black.withAlpha (0.7f));
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (traceColour.interpolatedWith (juce::Colours::white, 0.3f));
        g.setFont (font);
        g.drawText (text, box, juce::Justification::centred);
    }

    // Which output tag (0 A, 1 B) of a simulated shape's scope is under
    // `position`, or -1.
    int outputTagAt (juce::Point<float> position) const
    {
        const auto settings = processorRef.readLfoSimSettings (index);
        const auto& info = LfoSimInfo::get (settings.shape);
        const auto scope = LfoSimPreview::scopeArea (getLocalBounds().toFloat().reduced (10.0f, 8.0f), settings.shape);

        for (const auto outputB : { false, true })
            if (LfoSimPreview::outputTagBounds (scope, LfoSimPreview::outputTagText (info, settings.axis, outputB, scope.getWidth()), outputB).contains (position))
                return outputB ? 1 : 0;

        return -1;
    }

public:
    // For the UI test: where a simulated shape's output tag sits (0 A, 1 B).
    juce::Rectangle<float> getOutputTagBounds (int output) const
    {
        const auto settings = processorRef.readLfoSimSettings (index);
        const auto scope = LfoSimPreview::scopeArea (getLocalBounds().toFloat().reduced (10.0f, 8.0f), settings.shape);
        return LfoSimPreview::outputTagBounds (scope, LfoSimPreview::outputTagText (LfoSimInfo::get (settings.shape), settings.axis, output == 1, scope.getWidth()),
                                               output == 1);
    }

private:
    float valueFromY (float y, juce::Rectangle<float> plot) const
    {
        const auto halfHeight = juce::jmax (1.0f, plot.getHeight() * reach());
        return juce::jlimit (-1.0f, 1.0f, (plot.getCentreY() - y) / halfHeight);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        pendingConvert = false;
        pendingOutputDrag = -1;
        draggedStep = -1;
        drawBackup.clear();
        lastDrawStep = -1;

        if (gestureParameter != nullptr)
        {
            gestureParameter->endChangeGesture();
            gestureParameter = nullptr;
        }

        processorRef.endEdit();
    }

    void timerCallback() override
    {
        appear = juce::jmin (1.0f, appear + 0.12f * frameTicks());
        const auto hinting = convertHint > 0.0f;
        convertHint = juce::jmax (0.0f, convertHint - 0.033f * frameTicks());

        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto elapsed = juce::jlimit (0.0, 0.2, (now - lastTimerMs) / 1000.0);
        lastTimerMs = now;
        const auto simulating = isVisible() && LfoSimShapes::isSim ((int) readParam ("_shape"));
        if (simulating)
            simPreview.advance (processorRef.readLfoSimSettings (index), currentRate(), elapsed);

        if (IlanaAnim::showing (*this) && (simulating || hinting || appear < 1.0f || changeGate.check (processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this) ^ IlanaAnim::phaseSignature (phaseSmoother.get (processorRef.getLfoPhase (index), currentRate()), index))))
            repaint();
    }

    IlanaAnim::ChangeGate changeGate;

    // RATE in Hz, following SYNC at the host tempo, with its rate routes as
    // the LFO runs (processor makeRate): the ruler and the sim preview ran at
    // the bare knob while an LFO or macro sped the real one up.
    double currentRate() const
    {
        auto rate = (double) readParam ("_rate");

        if (readParam ("_sync") > 0.5f)
        {
            static const double beats[] = { 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 0.75, 0.375 };
            rate = (processorRef.getCurrentBpm() / 60.0) / beats[juce::jlimit (0, 10, (int) readParam ("_div"))];
        }

        return juce::jlimit (0.001, 200.0, rate * std::exp2 ((double) rateModulation() * Mod::Range::lfoRateOctaves));
    }

    // The synth-wide amount on this LFO's RATE (0: unmodulated).
    float rateModulation() const { return processorRef.getModDisplay (Mod::lfoRateDestinationFor (index)); }

public:
    void triggerPreview() { simPreview.trigger (processorRef.readLfoSimSettings (index)); }

private:
    float readParam (const char* suffix) const
    {
        if (const auto* value = processorRef.apvts.getRawParameterValue ("lfo" + juce::String (index + 1) + suffix))
            return value->load();

        return 0.0f;
    }

    IlanaSynthAudioProcessor& processorRef;
    int index = 0;
    juce::Colour traceColour;
    bool followsTheme = false;
    juce::RangedAudioParameter* gestureParameter = nullptr;
    float appear = 1.0f;
    LfoCurve curve, curveAtDown;
    std::vector<float> drawBackup;     // the Draw / Steps values at the press, for Esc
    int lastDrawStep = -1;             // the column the stroke last set, to fill the ones a fast stroke skips
    float lastDrawValue = 0.0f;
    bool cancelled = false;            // Esc: the rest of the drag does nothing
    int dragPoint = -1;
    int dragTension = -1;
    int hoverPoint = -1, hoverTension = -1;
    float dragStartTension = 0.0f;
    int gridDivisions = 8;
    int brush = 0;                     // the paint brush (Brush), 0: off
    int lastPaintCell = -1;            // the cell the stroke last stamped
    std::unique_ptr<juce::FileChooser> shapeChooser;
    bool minimal = false, rulerInside = false;
    bool pendingConvert = false;       // a press on a preset wave, converted on the first drag
    int pendingOutputDrag = -1;        // a press on a simulated shape's output tag (0 A, 1 B)
    int draggedStep = -1;              // the step being set, for its readout
    juce::Point<float> downPosition;
    float convertHint = 0.0f;          // the "now a Curve" note, fading
    juce::String convertedFrom;
    std::array<float, 16> sampleHoldPreview {};
    static constexpr int physicsCycles = 3;
    std::vector<float> physicsValues;
    int traceShape = -1;
    float traceA = -1.0f, traceB = -1.0f;
    double lastPhase = 0.0;
    int cycleCount = 0;
    LfoSimPreview simPreview;
    IlanaAnim::PhaseTracker phaseSmoother; // the published phase, run on between audio blocks
    struct TrailPoint { float x, y; double time; };
    std::deque<TrailPoint> trail; // the dot's last 120 ms
    double lastTimerMs = juce::Time::getMillisecondCounterHiRes();
};
