#pragma once

// M8.5: the vector pad. An XY field whose corners are oscillators: four on
// the square (equal-power bilinear), or one per corner of the SHAPE's slider,
// triangle, pentagon or hexagon (dsp/VectorShape.h, UI review 29); the puck
// sets how much of each you hear. Drag the puck, or switch on PATH and drag its eight points: the
// puck then travels the path at RATE. The live position (after the path,
// Evolve's drift and any modulation) is drawn as a ring.

#include <algorithm>

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>

#include "../PluginProcessor.h"
#include "IlanaLookAndFeel.h"
#include "AnimationUtils.h"
#include "DisplayStyle.h"
#include "../dsp/VectorShape.h"

// One cycle (128 points) of the wavetable frame an oscillator plays, for the
// pictures on the VECTOR page; false while the oscillator isn't a plain
// wavetable one (a sample, an operator or a physical string has no table).
inline bool vectorCornerCycle (IlanaSynthAudioProcessor& processor, int osc, std::array<float, 128>& out)
{
    if (osc < 0 || osc >= OscillatorIds::count || ! processor.isOscillatorShown (osc))
        return false;

    const juce::String prefix (OscillatorIds::prefixes[(size_t) osc]);
    const auto choice = [&] (const juce::String& id)
    {
        if (auto* param = dynamic_cast<juce::AudioParameterChoice*> (processor.apvts.getParameter (id)))
            return param->getIndex();
        return 0;
    };

    if (! OscMode::playsWavetable (choice (prefix + "_mode")))
        return false;

    const auto* table = processor.getWavetable (choice (prefix + "_table"));

    if (table == nullptr || table->getNumFrames() == 0)
        return false;

    const auto* frameParam = processor.apvts.getParameter (prefix + "_frame");
    const auto frame = juce::jlimit (0, table->getNumFrames() - 1,
                                     juce::roundToInt ((frameParam != nullptr ? frameParam->getValue() : 0.0f) * (float) (table->getNumFrames() - 1)));
    const auto* data = table->getFrameData (0, frame);

    for (int i = 0; i < (int) out.size(); ++i)
        out[(size_t) i] = data[juce::jlimit (1, Wavetable::frameSize, i * Wavetable::frameSize / (int) out.size() + 1)];

    return true;
}

// A cycle as a line across `plot`, `reach` of its height each way.
inline juce::Path vectorCyclePath (const std::array<float, 128>& cycle, juce::Rectangle<float> plot, float reach)
{
    juce::Path path;
    for (int i = 0; i < (int) cycle.size(); ++i)
    {
        const juce::Point<float> point (plot.getX() + plot.getWidth() * (float) i / (float) (cycle.size() - 1),
                                        plot.getCentreY() - juce::jlimit (-1.0f, 1.0f, cycle[(size_t) i]) * plot.getHeight() * reach);
        if (i == 0) path.startNewSubPath (point); else path.lineTo (point);
    }
    return path;
}

// The picture of one corner's oscillator in its own colour, for the corner's
// card under its menu (V14-2: the page shows what it mixes).
class VectorCornerWave : public juce::Component,
                         private IlanaAnim::FrameTimer
{
public:
    VectorCornerWave (IlanaSynthAudioProcessor& p, int cornerIn)
        : processorRef (p), corner (cornerIn)
    {
        startTimerHz (20);
    }

    // A corner with no oscillator is a "+ add OSC n" button over its dimmed empty picture (as the pad's pill).
    bool hitTest (int, int) override { return isMissing(); }

    void mouseDown (const juce::MouseEvent&) override
    {
        const auto osc = processorRef.getVectorCorner (corner);
        if (isMissing() && osc >= 0 && osc < OscillatorIds::count)
            processorRef.performEdit ("Add OSC " + juce::String (osc + 1), [this, osc] { processorRef.addOscillator (osc); });
    }

    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        g.setColour (IlanaTheme::Ui::well);
        if (getProperties().contains ("foot")) // (an empty corner's picture is the whole of its card: the card's corners at the foot)
        {
            juce::Path foot;
            foot.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight(), 11.0f, 11.0f, false, false, true, true);
            g.fillPath (foot);
        }
        else
            g.fillRect (area);
        const auto osc = processorRef.getVectorCorner (corner);
        std::array<float, 128> cycle {};
        const auto plot = area.reduced (12.0f, juce::jmin (10.0f, area.getHeight() * 0.12f));
        if (isMissing())
        {
            const auto text = "Add OSC " + juce::String (osc + 1);
            const auto font = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::body));
            const auto width = juce::GlyphArrangement::getStringWidth (font, text);
            const auto x = area.getCentreX() - (width + 14.0f) * 0.5f, y = area.getCentreY();
            g.setColour (hover ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
            g.fillRect (juce::Rectangle<float> (8.0f, 1.4f).withCentre ({ x + 4.0f, y }));
            g.fillRect (juce::Rectangle<float> (1.4f, 8.0f).withCentre ({ x + 4.0f, y }));
            g.setFont (font);
            g.drawText (text, juce::Rectangle<float> (x + 14.0f, area.getY(), width + 4.0f, area.getHeight()), juce::Justification::centredLeft, false);
            return;
        }
        const auto on = processorRef.apvts.getRawParameterValue (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_on")->load() > 0.5f;
        const auto colour = IlanaTheme::oscColour (osc).withAlpha (on ? 1.0f : 0.4f);
        if (! vectorCornerCycle (processorRef, osc, cycle))
        {
            // (No single cycle to draw for a string, a sample or an operator: a plain sine stands for its tone.)
            for (size_t i = 0; i < cycle.size(); ++i)
                cycle[i] = 0.8f * std::sin (juce::MathConstants<float>::twoPi * (float) i / (float) (cycle.size() - 1));
        }
        IlanaTrace::paintTrace (g, vectorCyclePath (cycle, plot, 0.5f), colour);
    }

private:
    bool isMissing() const
    {
        const auto osc = processorRef.getVectorCorner (corner);
        return ! (osc >= 0 && osc < OscillatorIds::count && processorRef.isOscillatorShown (osc));
    }

    void timerCallback() override
    {
        if (const auto missing = isMissing(); missing != wasMissing)
        {
            wasMissing = missing;
            setMouseCursor (missing ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
        if (IlanaAnim::showing (*this) && changeGate.check (processorRef.getUiEpoch()))
            repaint();
    }

    IlanaAnim::ChangeGate changeGate;
    IlanaSynthAudioProcessor& processorRef;
    int corner;
    bool hover = false, wasMissing = false;
};

class VectorPadDisplay : public juce::Component,
                         public juce::SettableTooltipClient,
                         private IlanaAnim::FrameTimer
{
public:
    std::function<void()> onSwitchedOn;

    explicit VectorPadDisplay (IlanaSynthAudioProcessor& p)
        : processorRef (p)
    {
        setTooltip ("Vector pad\nDrag the dot to mix the corner oscillators (SHAPE sets how many corners).\n"
                    "With PATH on, drag the numbered points: the dot then travels the path.\n"
                    "Double-click to centre the dot. Esc cancels a drag.");
        setWantsKeyboardFocus (true);
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        const auto area = square();
        juce::Path foot; // (edge to edge in its card, the card's corners at the foot)
        foot.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight(), 11.0f, 11.0f, false, false, true, true);
        g.setColour (IlanaTheme::Ui::well);
        g.fillPath (foot);
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (foot);
        const auto accent = IlanaTheme::accent();

        const auto live = processorRef.getVectorPosition();
        const auto shape = processorRef.getVectorShape();
        const auto count = VectorShape::cornerCount (shape);
        const auto weights = VectorShape::gains (shape, { live.x, live.y });
        const auto squarePad = shape == VectorShape::square;
        const auto vectorOn = read ("vec_on") > 0.5f;

        // Where each corner sits.
        std::array<juce::Point<float>, VectorShape::maxCorners> corners {};
        const auto shapeCorners = VectorShape::corners (shape);
        const auto order = VectorShape::ring (shape);
        juce::Path outline;
        if (squarePad)
        {
            const juce::Point<float> square4[4] { area.getTopLeft(), area.getTopRight(), area.getBottomLeft(), area.getBottomRight() };
            for (int c = 0; c < 4; ++c)
                corners[(size_t) c] = square4[c];
            g.setColour (juce::Colours::white.withAlpha (0.07f));
            g.fillRect (area.withSizeKeepingCentre (1.0f, area.getHeight()));
            g.fillRect (area.withSizeKeepingCentre (area.getWidth(), 1.0f));
        }
        else
        {
            for (int c = 0; c < count; ++c)
                corners[(size_t) c] = toScreen ({ shapeCorners[(size_t) c].x, shapeCorners[(size_t) c].y });
            for (int i = 0; i < count; ++i)
            {
                const auto here = corners[(size_t) (shape == VectorShape::slider ? i : order[(size_t) i])];
                if (i == 0) outline.startNewSubPath (here); else outline.lineTo (here);
            }
            if (shape != VectorShape::slider)
                outline.closeSubPath();
        }

        // Each corner's light in its oscillator's colour, brighter the more of it you hear (A16-5, V15-6); one that is
        // switched off steps well back (S1-13).
        const auto oscAt = [this] (int c)
        {
            const auto osc = processorRef.getVectorCorner (c);
            return osc >= 0 && osc < OscillatorIds::count && processorRef.isOscillatorShown (osc) ? osc : -1;
        };
        for (int c = 0; c < count; ++c)
            if (const auto osc = oscAt (c); osc >= 0)
            {
                const auto tint = IlanaTheme::oscColour (osc);
                const auto presence = isCornerSounding (c) ? 1.0f : 0.3f;
                const auto reach = area.getWidth() * (squarePad ? 0.66f : 0.45f);
                juce::ColourGradient wash (tint.withAlpha ((0.22f + 0.24f * weights[(size_t) c]) * presence), corners[(size_t) c],
                                           tint.withAlpha (0.0f), corners[(size_t) c].translated (reach, 0.0f), true);
                g.setGradientFill (wash);
                g.fillRect (area.getIntersection (juce::Rectangle<float> (reach * 2.0f, reach * 2.0f).withCentre (corners[(size_t) c])));
            }

        // The shape's edge (the slider's track): where the dot can go.
        if (! squarePad)
        {
            g.setColour (juce::Colours::white.withAlpha (0.22f));
            g.strokePath (outline, juce::PathStrokeType (shape == VectorShape::slider ? 2.0f : 1.4f));
        }

        for (int c = 0; c < count; ++c)
        {
            // A corner whose oscillator is off (or not on the page) adds nothing: it is greyed and says so (UI review 4,
            // S27). One on an oscillator the patch doesn't have offers to add it (UI review 30): "+ Add OSC 4", a button.
            const auto sounding = isCornerSounding (c);
            const auto corner = corners[(size_t) c];
            const auto osc = processorRef.getVectorCorner (c);
            const auto missing = osc >= 0 && osc < OscillatorIds::count && ! processorRef.isOscillatorShown (osc);
            const auto tint = osc >= 0 && osc < OscillatorIds::count ? IlanaTheme::oscColour (osc) : IlanaTheme::Ui::text3;
            const auto name = missing ? "+ Add OSC " + juce::String (osc + 1) : "OSC " + juce::String (osc + 1);
            const auto share = missing ? juce::String() : ! sounding ? juce::String ("off")
                                         : vectorOn ? juce::String (juce::roundToInt (weights[(size_t) c] * weights[(size_t) c] * 100.0f)) + "%" : juce::String();
            const auto nameFont = juce::Font (IlanaTheme::font (missing ? IlanaTheme::TextSize::body : 17.8f, ! missing));
            const auto shareFont = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::body));
            const auto nameW = juce::GlyphArrangement::getStringWidth (nameFont, name) + 2.0f;
            const auto shareW = share.isEmpty() ? 0.0f : juce::GlyphArrangement::getStringWidth (shareFont, share) + 10.0f;

            // The name with its share, the oscillator's cycle under it (over it at the foot): in the corner on the square,
            // beside the node on the other shapes, always inside the pad.
            constexpr auto lineH = 22.0f;
            const auto waveW = squarePad ? area.getWidth() * 0.3f : area.getWidth() * 0.19f;
            const auto waveH = squarePad ? area.getHeight() * 0.15f : area.getHeight() * 0.09f;
            const auto drawWave = ! missing && oscAt (c) >= 0;
            const auto rightSide = squarePad ? c % 2 == 1 : corner.x > area.getCentreX() + 1.0f;
            const auto below = squarePad ? c >= 2 : corner.y > area.getCentreY() + 1.0f;
            auto line = juce::Rectangle<float> (nameW + shareW, lineH);
            const auto inside = area.reduced (20.0f, 14.0f);
            if (squarePad)
                line.setPosition (rightSide ? inside.getRight() - line.getWidth() : inside.getX(), below ? inside.getBottom() - lineH : inside.getY());
            else
            {
                line = line.withCentre (corner);
                line.setY (below ? corner.y - 14.0f - lineH : corner.y + 14.0f);
                line.setPosition (juce::jlimit (inside.getX(), inside.getRight() - line.getWidth(), line.getX()),
                                  juce::jlimit (inside.getY(), inside.getBottom() - lineH, line.getY()));
            }
            addPills[(size_t) c] = missing ? line.expanded (6.0f, 3.0f) : juce::Rectangle<float>();
            const auto hot = missing && hoverAdd == c;
            const auto nameArea = rightSide && shareW > 0.0f ? line.withTrimmedLeft (shareW) : line.withWidth (nameW);
            const auto shareArea = rightSide ? line.withWidth (shareW - 8.0f) : line.withTrimmedLeft (nameW + 8.0f);
            g.setColour (missing ? (hot ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2) : tint.withAlpha (sounding ? 1.0f : 0.45f));
            g.setFont (nameFont);
            g.drawText (name, nameArea.expanded (2.0f, 0.0f), rightSide ? juce::Justification::centredRight : juce::Justification::centredLeft, false);
            g.setColour (sounding ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3);
            g.setFont (shareFont);
            g.drawText (share, shareArea.expanded (2.0f, 0.0f), rightSide ? juce::Justification::centredRight : juce::Justification::centredLeft, false);

            std::array<float, 128> cycle {};
            if (drawWave && vectorCornerCycle (processorRef, osc, cycle))
            {
                auto plot = juce::Rectangle<float> (waveW, waveH);
                plot.setX (squarePad ? (rightSide ? inside.getRight() - waveW : inside.getX())
                                     : juce::jlimit (inside.getX(), inside.getRight() - waveW, line.getCentreX() - waveW * 0.5f));
                plot.setY (below ? line.getY() - waveH - 6.0f : line.getBottom() + 6.0f);
                g.setColour (tint.withAlpha (sounding ? 0.75f : 0.3f));
                g.strokePath (vectorCyclePath (cycle, plot, 0.5f), juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        }

        // The mix itself: the corners' cycles at the puck's weights,
        // one trace across the pad, so the pad is a picture of what it
        // makes (V14-2).
        {
            std::array<float, 128> mix {}, one {};
            auto any = false;
            for (int c = 0; c < count; ++c)
                if (isCornerSounding (c) && vectorCornerCycle (processorRef, processorRef.getVectorCorner (c), one))
                {
                    any = true;
                    for (size_t i = 0; i < mix.size(); ++i)
                        mix[i] += one[i] * weights[(size_t) c];
                }

            if (any)
            {
                // (Kept inside the pad, its shape whole: a loud mix is drawn smaller, not cut flat.)
                const auto loudest = std::abs (*std::max_element (mix.begin(), mix.end(), [] (float a, float b) { return std::abs (a) < std::abs (b); }));
                if (loudest > 1.0f)
                    for (auto& value : mix)
                        value /= loudest;
                const auto plot = area.withSizeKeepingCentre (area.getWidth() * 0.62f, area.getHeight());
                g.setColour (accent.withAlpha (vectorOn ? 1.0f : 0.4f));
                g.strokePath (vectorCyclePath (mix, plot, 0.24f), juce::PathStrokeType (2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        }

        // The path.
        if (processorRef.isVectorPathOn())
        {
            juce::Path path;
            for (int i = 0; i < IlanaSynthAudioProcessor::numVectorPoints; ++i)
            {
                const auto p = toScreen (processorRef.getVectorPathPoint (i));
                if (i == 0) path.startNewSubPath (p); else path.lineTo (p);
            }
            path.closeSubPath();
            // (A thin line and quiet points; the number shows on the one under the mouse.)
            g.setColour (juce::Colours::white.withAlpha (0.35f));
            g.strokePath (path, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved));
            for (int i = 0; i < IlanaSynthAudioProcessor::numVectorPoints; ++i)
            {
                const auto p = toScreen (processorRef.getVectorPathPoint (i));
                const auto hot = i == dragPoint || (dragPoint < 0 && i == hoverPoint);
                g.setColour (juce::Colours::white.withAlpha (hot ? 1.0f : 0.55f));
                g.fillEllipse (juce::Rectangle<float> (hot ? 13.0f : 5.0f, hot ? 13.0f : 5.0f).withCentre (p));
                if (! hot)
                    continue;
                g.setColour (IlanaTheme::Ui::well);
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
                g.drawText (juce::String (i + 1), juce::Rectangle<float> (13.0f, 13.0f).withCentre (p), juce::Justification::centred);
            }
        }

        // The knob position (set by hand) and the live one (after the path, drift and modulation).
        const auto set = toScreen ({ read ("vec_x"), read ("vec_y") });
        const auto now = toScreen ({ live.x, live.y });
        if (set.getDistanceFrom (now) > 2.0f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.35f));
            g.drawEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre (set), 1.2f);
        }
        g.setColour (juce::Colours::white.withAlpha (0.14f));
        g.fillEllipse (juce::Rectangle<float> (30.0f, 30.0f).withCentre (now));
        g.setColour (juce::Colours::white);
        g.fillEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (now));

        if (! vectorOn)
        {
            // The pad is the switch while VECTOR is off: one button-sized pill at its centre; a click anywhere on the pad
            // turns VECTOR on (mouseDown).
            const auto text = juce::String ("SWITCH VECTOR ON");
            const auto width = (float) juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::pillFont()), text) + (float) Space::s24 * 2.0f;
            IlanaTheme::paintPill (g, juce::Rectangle<float> (width, (float) (Space::s24 + Space::s8)).withCentre (area.getCentre()), text,
                                   accent, 0.0f, hoverOn ? 1.0f : 0.0f);
        }
    }

    // The path point under `position`, or -1 (also -1 while PATH is off).
    int pointAt (juce::Point<float> position) const
    {
        auto found = -1;

        if (processorRef.isVectorPathOn())
            for (int i = 0; i < IlanaSynthAudioProcessor::numVectorPoints; ++i)
                if (toScreen (processorRef.getVectorPathPoint (i)).getDistanceFrom (position) < 9.0f)
                    found = i;

        return found;
    }

    // An empty corner's "+ ADD OSC n" pill as last painted (empty: the corner has its oscillator).
    juce::Rectangle<float> addPillBounds (int corner) const
    {
        return corner >= 0 && corner < VectorShape::maxCorners ? addPills[(size_t) corner] : juce::Rectangle<float>();
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto point = pointAt (event.position);
        const auto add = addPillAt (event.position);
        const auto off = read ("vec_on") < 0.5f;

        if (point != hoverPoint || add != hoverAdd || off != hoverOn)
        {
            hoverPoint = point;
            hoverAdd = add;
            hoverOn = off;
            repaint();
        }

        setMouseCursor (point >= 0 || add >= 0 || off ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        hoverPoint = hoverAdd = -1;
        hoverOn = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        repaint();
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        // "+ ADD OSC n" on an empty corner: the oscillator, in one undo step; no drag follows.
        if (const auto add = addPillAt (event.position); add >= 0)
        {
            const auto osc = processorRef.getVectorCorner (add);
            addClick = true;
            processorRef.performEdit ("Add OSC " + juce::String (osc + 1), [this, osc] { processorRef.addOscillator (osc); });
            hoverAdd = -1;
            repaint();
            return;
        }

        // VECTOR off: the click switches it on (the same parameter as the page's switch, one undo step); no drag follows.
        if (read ("vec_on") < 0.5f)
        {
            if (auto* parameter = processorRef.apvts.getParameter ("vec_on"))
            {
                addClick = true;
                processorRef.performEdit ("Vector on", [parameter]
                {
                    parameter->beginChangeGesture();
                    HandEdit::set (*parameter, 1.0f);
                    parameter->endChangeGesture();
                });
                hoverOn = false;
                repaint();
                if (onSwitchedOn)
                    onSwitchedOn(); // (what the page's own ON switch does after it)
                return;
            }
        }

        dragPoint = pointAt (event.position);
        processorRef.beginEdit (dragPoint >= 0 ? "Vector path point " + juce::String (dragPoint + 1) : juce::String ("Vector position"));
        beginGesture();
        mouseDrag (event);
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (addClick || gestures.cancelled())
            return;

        auto p = fromScreen (event.position);
        // (The dot stays on the shape: off it, it would sound like the nearest edge point anyway.)
        if (dragPoint < 0)
        {
            const auto inside = VectorShape::clamp (processorRef.getVectorShape(), { p.x, p.y });
            p = { inside.x, inside.y };
        }
        if (dragPoint >= 0)
        {
            setParam ("vec_px" + juce::String (dragPoint + 1), p.x);
            setParam ("vec_py" + juce::String (dragPoint + 1), p.y);
        }
        else
        {
            setParam ("vec_x", p.x);
            setParam ("vec_y", p.y);
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (addClick)
        {
            addClick = false;
            return;
        }

        endGesture();
        processorRef.endEdit();
        dragPoint = -1;
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        // On a path point a double-click leaves the dot where it is.
        if (pointAt (event.position) >= 0)
            return;

        processorRef.performEdit ("Centre vector position", [this]
        {
            // (The shape's balance: the middle of the square or the slider, a triangle's lower third.)
            const auto centre = VectorShape::balance (processorRef.getVectorShape());
            setParam ("vec_x", centre.x);
            setParam ("vec_y", centre.y);
            gestures.end();
        });
    }

    // Esc during a drag puts the dot or the path point back.
    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() != juce::KeyPress::escapeKey || ! gestures.isOpen() || gestures.cancelled())
            return false;

        gestures.cancel();
        repaint();
        return true;
    }

    // A corner's oscillator is on the page and switched on.
    bool isCornerSounding (int corner) const
    {
        const auto osc = processorRef.getVectorCorner (corner);

        if (osc < 0 || osc >= OscillatorIds::count || ! processorRef.isOscillatorShown (osc))
            return false;

        return read (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_on") > 0.5f;
    }

    // "OSC 1  25%" while the vector plays; "OSC 4: none" for an
    // oscillator the patch doesn't have, ": off" for one switched off; no
    // share while the vector is off (UI review 6, V29).
    juce::String getCornerLabel (int corner, float weight) const
    {
        const auto osc = processorRef.getVectorCorner (corner);
        const auto name = "OSC " + juce::String (osc + 1);

        if (osc < 0 || osc >= OscillatorIds::count || ! processorRef.isOscillatorShown (osc))
            return name + ": none";

        if (! isCornerSounding (corner))
            return name + ": off";

        return read ("vec_on") > 0.5f ? name + "  " + juce::String (juce::roundToInt (weight * weight * 100.0f)) + "%" : name;
    }

private:
    juce::Rectangle<float> square() const
    {
        return getLocalBounds().toFloat(); // (edge to edge in its card, near enough a square)
    }

    juce::Point<float> toScreen (juce::Point<float> p) const
    {
        const auto area = square().reduced (10.0f);
        return { area.getX() + p.x * area.getWidth(), area.getBottom() - p.y * area.getHeight() };
    }

    juce::Point<float> fromScreen (juce::Point<float> p) const
    {
        const auto area = square().reduced (10.0f);
        return { juce::jlimit (0.0f, 1.0f, (p.x - area.getX()) / area.getWidth()),
                 juce::jlimit (0.0f, 1.0f, (area.getBottom() - p.y) / area.getHeight()) };
    }

    float read (const juce::String& id) const
    {
        if (const auto* value = processorRef.apvts.getRawParameterValue (id))
            return value->load();
        return 0.0f;
    }

    void setParam (const juce::String& id, float value)
    {
        if (auto* parameter = processorRef.apvts.getParameter (id))
            gestures.set (parameter, parameter->convertTo0to1 (value));
    }

    // The host gesture covers the parameters this drag writes: the dot's
    // X and Y, or the dragged path point's (G-05).
    void beginGesture()
    {
        gestures.begin();
        const auto suffix = dragPoint >= 0 ? juce::String (dragPoint + 1) : juce::String();

        for (const auto* prefix : dragPoint >= 0 ? std::array<const char*, 2> { "vec_px", "vec_py" }
                                                 : std::array<const char*, 2> { "vec_x", "vec_y" })
            gestures.open (processorRef.apvts.getParameter (juce::String (prefix) + suffix));
    }

    void endGesture() { gestures.end(); }

    void timerCallback() override
    {
        if (IlanaAnim::showing (*this) && (changeGate.check (processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this))))
            repaint();
    }

    IlanaAnim::ChangeGate changeGate;

    IlanaSynthAudioProcessor& processorRef;
    // The empty corners' "+ ADD OSC n" pills as last painted (empty: the corner has its oscillator).
    int addPillAt (juce::Point<float> position) const
    {
        for (int c = 0; c < VectorShape::maxCorners; ++c)
            if (c < processorRef.getVectorCornerCount() && addPills[(size_t) c].contains (position))
                return c;
        return -1;
    }

    mutable std::array<juce::Rectangle<float>, VectorShape::maxCorners> addPills {};
    int hoverAdd = -1;
    bool addClick = false, hoverOn = false;
    IlanaDrag::Gestures gestures;
    int dragPoint = -1, hoverPoint = -1;
};
