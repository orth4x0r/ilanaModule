#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "../PluginProcessor.h"
#include "IlanaLookAndFeel.h"
#include "AnimationUtils.h"
#include "FmOperatorInfo.h"
#include "ModRingConfig.h"
#include "VectorPad.h"

// The FM matrix as operators: the patch's oscillators, with an arrow for every
// route (thicker = deeper) and a loop for feedback. Drag from one oscillator
// to another to add that route (or remove it if it's already there); drag
// onto the same oscillator for feedback. Click an oscillator to switch its
// output on or off (off = a silent modulator). Operators stand in DX stacks
// (UI review 6): carriers along the bottom, each modulator one row above the
// deepest operator it drives, as a DX7's algorithm chart. Review 7: every
// patch is drawn this way (one node style: "OSC n" and its role inside, its
// tuning and level to the right). Review 8: a deep stack stands straight
// too, its nodes a little smaller.
class FmDiagram : public juce::Component,
                  public juce::SettableTooltipClient,
                  private IlanaAnim::FrameTimer
{
public:
    explicit FmDiagram (IlanaSynthAudioProcessor& p) : processorRef (p)
    {
        setTooltip (defaultTooltip());
        startTimerHz (30);
    }

    static juce::String defaultTooltip()
    {
        return "Drag from one oscillator to another to add or remove an FM route; onto itself for feedback. "
               "Click an oscillator to edit it in the card below; click its Heard / Silent word to switch whether it is heard (it still modulates).";
    }

    // (UI review 31, 34) A click on a node picks that operator for the card below (the page's picker follows); the
    // node then carries the picker's selected outline.
    std::function<void (int)> onSelectOperator;

    int getSelectedOperator() const { return selectedOsc; }

    void setSelectedOperator (int osc)
    {
        if (selectedOsc == osc)
            return;
        selectedOsc = osc;
        repaint();
    }

    // [source][target] parameter ids.
    static juce::String routeId (int source, int target)
    {
        static const char* ids[3][3] {
            { "fm_feedback", "fm_1to2", "fm_1to3" },
            { "fm_amount", "fm_fb2", "fm_2to3" },
            { "fm_3to1", "fm_3to2", "fm_fb3" }
        };

        if (source < 3 && target < 3)
            return ids[source][target];
        return source == target ? "fm_fb" + juce::String (source + 1)
                                : "fm_" + juce::String (source + 1) + "to" + juce::String (target + 1);
    }

    // Whether FM into an oscillator does anything: a wavetable always takes
    // it; a string only when its exciter is "Osc In" (the incoming signal
    // drives the string rather than bending its phase); sample and granular
    // oscillators never read it. Every mode can still modulate others.
    static bool receivesFm (const IlanaSynthAudioProcessor& p, int osc)
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, osc)]);
        const auto choice = [&p] (const juce::String& id)
        {
            const auto* value = p.apvts.getRawParameterValue (id);
            return value != nullptr ? juce::roundToInt (value->load()) : 0;
        };

        const auto mode = choice (prefix + "_mode");

        // (Live plays its input as it is: the voice never reads FM there.)
        if (mode == 2 || mode == 3 || mode == 4)
            return false;

        return mode != 1 || choice (prefix + "_excite") == 6;
    }

    // Why an oscillator ignores FM, for tooltips and labels.
    static juce::String fmInputNote (const IlanaSynthAudioProcessor& p, int osc)
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) juce::jlimit (0, OscillatorIds::count - 1, osc)]);
        const auto* value = p.apvts.getRawParameterValue (prefix + "_mode");
        const auto mode = value != nullptr ? juce::roundToInt (value->load()) : 0;

        if (mode == 1)
            return "A string only takes FM when its Excite is set to Osc In (the incoming signal then drives the string).";

        if (mode == 2)
            return "Sample oscillators don't take FM. They can still modulate other oscillators.";

        if (mode == 3)
            return "Granular oscillators don't take FM. They can still modulate other oscillators.";

        if (mode == 4)
            return "Live oscillators play their input as it is and don't take FM. They can still modulate other oscillators.";

        return {};
    }

    static juce::Colour oscColour (int osc) { return IlanaTheme::oscColour (osc); }

    void paint (juce::Graphics& g) override
    {
        {
            // (Edge to edge at the foot of its card: square at the top, the card's corners below.)
            const auto area = getLocalBounds().toFloat();
            juce::Path foot;
            foot.addRoundedRectangle (area.getX(), area.getY(), area.getWidth(), area.getHeight(), 11.0f, 11.0f, false, false, true, true);
            g.setColour (IlanaTheme::Ui::well);
            g.fillPath (foot);
        }
        if (isSideBySide())
        {
            paintSideBySide (g);
            return;
        }
        const auto centres = operatorCentres();
        const auto radius = operatorRadius();
        const auto shown = shownOscillators();

        const auto haloRoom = getHaloRoom();

        // Routes between different oscillators.
        for (const auto source : shown)
        {
            for (const auto target : shown)
            {
                const auto amount = read (routeId (source, target));

                if (amount < 0.001f)
                    continue;

                // A route into an oscillator that ignores FM stays in the
                // patch but is drawn faint, without the flowing energy.
                const auto live = receivesFm (processorRef, target);
                const auto colour = oscColour (source).withAlpha ((0.45f + 0.5f * amount) * (live ? 1.0f : 0.3f));
                const auto thickness = 2.2f;

                if (source == target)
                {
                    // Feedback: a loop with its arrowhead at the node's upper
                    // left, clear of it, as the matrix's glyph (I7-11).
                    const auto box = feedbackLoop (source, centres, radius);
                    const auto loopCentre = box.getCentre();
                    const auto loopRadius = box.getWidth() * 0.5f;
                    // Pushed out past a route knob (a tight stack): a thin cable back to its own box.
                    if (const auto nodeEdge = centres[(size_t) source].x - boxHalfWidth (radius);
                        loopCentre.x + handleDisc * 0.5f < nodeEdge - 4.0f)
                    {
                        g.setColour (colour.withAlpha (0.7f));
                        g.drawLine ({ loopCentre.translated (handleDisc * 0.5f, 0.0f), { nodeEdge, loopCentre.y } }, 1.6f);
                    }
                    juce::Path loop;
                    loop.addCentredArc (loopCentre.x, loopCentre.y, loopRadius, loopRadius, 0.0f, 0.6f,
                                        juce::MathConstants<float>::twoPi - 0.3f, true);
                    g.setColour (colour);
                    g.strokePath (loop, juce::PathStrokeType (juce::jmin (thickness, 3.0f), juce::PathStrokeType::curved,
                                                              juce::PathStrokeType::rounded));
                    const auto tip = loopCentre + juce::Point<float> (std::sin (-0.3f), -std::cos (-0.3f)) * loopRadius;
                    juce::Path head;
                    head.addTriangle (tip.x - 4.0f, tip.y - 3.4f, tip.x + 1.5f, tip.y, tip.x - 4.0f, tip.y + 3.4f);
                    g.fillPath (head);
                    continue;
                }

                // (ilana, 2026-10-29: PATCH's cables.) A thin cable from the source box's edge to the target's, a port
                // dot at each end; its depth is the knob on it (FmPage), so no arrowhead and no printed amount.
                const auto both = read (routeId (target, source)) > 0.001f;
                const auto cable = cablePath (source, target, centres, radius, both);
                g.setColour (colour);
                g.strokePath (cable, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                const auto from = cable.getPointAlongPath (0.0f), to = cable.getPointAlongPath (cable.getLength());
                for (const auto port : { from, to })
                {
                    const auto disc = juce::Rectangle<float> (8.0f, 8.0f).withCentre (port);
                    g.setColour (oscColour (source).withAlpha (live ? 1.0f : 0.4f));
                    g.fillEllipse (disc);
                }

                // Energy flowing along the cable: faster and brighter while notes play.
                if (live)
                {
                    const auto playing = processorRef.getActiveVoiceCount() > 0;
                    const auto speed = (playing ? 0.9 : 0.3) * (0.5 + amount);
                    const auto length = cable.getLength();
                    for (int dot = 0; dot < 3; ++dot)
                    {
                        const auto t = (float) std::fmod (liveSeconds * speed + dot / 3.0, 1.0);
                        const auto position = cable.getPointAlongPath (length * (0.06f + t * 0.88f));
                        const auto alpha = std::sin (t * juce::MathConstants<float>::pi) * (playing ? 0.95f : 0.5f);
                        g.setColour (juce::Colours::white.withAlpha (alpha));
                        g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (position));
                    }
                }
            }
        }

        // A dark disc under each depth knob (FmPage's), so its value reads over the cable.
        for (const auto source : shown)
            for (const auto target : shown)
                if (const auto handle = getRouteHandle (source, target))
                {
                    g.setColour (IlanaTheme::Ui::bg);
                    g.fillEllipse (juce::Rectangle<float> (handleDisc, handleDisc).withCentre (*handle));
                }

        // The OSC card's WARP FM and Ring: OSC 2 into OSC 1, OSC 1 into the
        // others. Dashed, labelled, so all the FM in the patch shows here
        // (UI review 6, I6-13).
        for (const auto& bow : warpBows (centres, radius))
        {
            const auto source = bow.source, target = bow.target, warp = bow.warp;
            const auto from = centres[(size_t) source], to = centres[(size_t) target];
            const auto control = bow.control;
            const auto startDirection = (control - from) / juce::jmax (1.0f, from.getDistanceFrom (control));
            const auto endDirection = (to - control) / juce::jmax (1.0f, to.getDistanceFrom (control));
            const auto start = from + startDirection * radius, end = to - endDirection * (radius + 4.0f);
            juce::Path shaft, dashed;
            shaft.startNewSubPath (start);
            shaft.quadraticTo (control, end - endDirection * 6.0f);
            const float dashes[] { 5.0f, 4.0f };
            juce::PathStrokeType (1.6f).createDashedStroke (dashed, shaft, dashes, 2);
            juce::Path head;
            head.addArrow ({ end - endDirection * 7.0f, end }, 0.0f, 9.0f, 8.0f);
            g.setColour (oscColour (source).withAlpha (0.75f));
            g.fillPath (dashed);
            g.fillPath (head);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            g.drawText (warp == Warp::Fm ? "Warp FM" : "Warp Ring", bow.label,
                        bow.sideways ? juce::Justification::centredRight : juce::Justification::centred);
        }

        // The noise operator: a small node in the corner, drawn only while it
        // modulates something.
        {
            const auto node = noiseNode();
            auto anyNoise = false;

            for (const auto target : shown)
            {
                const auto amount = read ("fm_noise" + juce::String (target + 1));

                if (amount < 0.001f)
                    continue;

                anyNoise = true;
                // Around the operators and captions in its way, as the routes.
                const auto to = centres[(size_t) target];
                const auto bend = bendBetween (node.getCentre(), to, -1, target, false, centres, radius);
                juce::Path arrow;
                addBentArrow (arrow, node.getCentre(), to, bend, node.getWidth() * 0.5f, radius + 6.0f, 1.2f + amount * 4.0f);
                g.setColour (IlanaTheme::Ui::text2.withAlpha (0.3f + 0.5f * amount));
                g.fillPath (arrow);
            }

            if (anyNoise)
            {
                g.setColour (IlanaTheme::Ui::panel);
                g.fillEllipse (node);
                g.setColour (IlanaTheme::Ui::text2);
                g.drawEllipse (node.reduced (1.0f), 1.6f);

                // A few speckles for noise.
                juce::Random speckle (7);
                for (int dot = 0; dot < 14; ++dot)
                    g.fillEllipse (juce::Rectangle<float> (1.6f, 1.6f).withCentre (
                        node.getCentre() + juce::Point<float> (speckle.nextFloat() - 0.5f, speckle.nextFloat() - 0.5f) * node.getWidth() * 0.55f));

                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
                // Beside the node: under it, the small node's width cut the
                // name short ("NOI...": UI review 4, S14).
                g.drawText ("NOISE", juce::Rectangle<float> (node.getRight() + 5.0f, node.getCentreY() - 7.0f, 48.0f, 14.0f).toNearestInt(),
                            juce::Justification::centredLeft);
            }
        }

        auto anyRoute = false;

        for (const auto source : shown)
            for (const auto target : shown)
                anyRoute = anyRoute || read (routeId (source, target)) > 0.001f;

        if (! anyRoute)
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body));
            g.drawText ("Drag from one oscillator to another to add FM, or pick an algorithm above",
                        getLocalBounds().removeFromBottom ((int) hintHeight + 4), juce::Justification::centred);
        }

        // Drag in progress.
        if (dragSource >= 0)
        {
            const auto blocked = hoverOsc >= 0 && ! receivesFm (processorRef, hoverOsc)
                                 && read (routeId (dragSource, hoverOsc)) < 0.001f;
            g.setColour (blocked ? juce::Colours::white.withAlpha (0.2f) : oscColour (dragSource).withAlpha (0.6f));
            g.drawLine ({ centres[(size_t) dragSource], dragPosition }, 2.0f);
        }

        // Operators.
        for (const auto osc : shown)
        {
            const auto centre = centres[(size_t) osc];
            const auto colour = oscColour (osc);
            const auto prefix = juce::String (OscillatorIds::prefixes[(size_t) osc]);
            const auto out = read (prefix + "_out") > 0.5f;
            const auto on = read (prefix + "_on") > 0.5f;
            const auto circle = nodeBox (centre, radius);

            // A soft halo that breathes while this operator sounds, never
            // reaching its neighbour's (V8-7).
            if (on && processorRef.getActiveVoiceCount() > 0)
            {
                const auto breath = 0.5f + 0.5f * std::sin ((float) liveSeconds * 4.0f + (float) osc);
                g.setColour (colour.withAlpha (0.10f + 0.12f * breath));
                g.fillRoundedRectangle (circle.expanded (haloRoom * (0.6f + 0.4f * breath)), 10.0f);
            }

            // A plain box, brighter under the mouse; the one the card below edits rimmed in its colour (2026-12-24).
            g.setColour ((hoverOsc == osc ? IlanaTheme::Ui::raised : IlanaTheme::Ui::panel).withMultipliedAlpha (on ? 1.0f : 0.5f));
            g.fillRoundedRectangle (circle, 8.0f);
            if (osc == selectedOsc)
            {
                g.setColour (colour);
                g.drawRoundedRectangle (circle.expanded (0.5f), 8.5f, 2.0f);
            }

            // One style for every node (V7-13, I7-11): its name, and under
            // it whether it is heard (OUT), modulates (MOD) or is off.
            const auto nameFont = IlanaTheme::font (radius < compactRadius ? IlanaTheme::TextSize::tiny
                                                    : radius < 26.0f ? IlanaTheme::TextSize::label
                                                    : radius < 40.0f ? IlanaTheme::TextSize::body : IlanaTheme::TextSize::large, true);
            auto text = circle.reduced (juce::jmin (10.0f, radius * 0.3f), 2.0f);
            const auto nameRow = text.removeFromTop (text.getHeight() * 0.55f);
            g.setColour (colour.withMultipliedAlpha (on ? 1.0f : 0.45f));
            g.setFont (nameFont);
            g.drawText ("OSC " + juce::String (osc + 1), nameRow, juce::Justification::bottomLeft, false);

            g.setColour (! on ? IlanaTheme::Ui::text3 : out ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            g.drawText (roleWord (on, out), text, juce::Justification::topLeft, false);
            if (hoverWord && hoverOsc == osc)
            {
                // (The word is the heard / not switch: underlined under the mouse, as a link.)
                const auto word = roleWordBounds (osc).reduced (5.0f, 3.0f);
                g.fillRect (juce::Rectangle<float> (word.getX(), word.getBottom() - 1.0f, word.getWidth(), 1.0f));
            }

            // Its tuning and level to its right, so the graph reads without
            // opening each operator (UI review 4, S14); an oscillator that is
            // off says only OFF (S8-36).
            g.setColour (IlanaTheme::Ui::text2);
            const auto caption = getCaptionBounds (osc, centres, radius);
            if (on)
                g.drawText (FmOperatorInfo::tuningText (processorRef, osc), caption.withTrimmedBottom (caption.getHeight() * 0.5f).toNearestInt(),
                        juce::Justification::bottomLeft);
            if (on)
                g.drawText (FmOperatorInfo::levelText (processorRef, osc), caption.withTrimmedTop (caption.getHeight() * 0.5f).toNearestInt(),
                            juce::Justification::topLeft);

            // Oscillators that ignore FM: a dashed ring and a tag under them.
            if (on && ! receivesFm (processorRef, osc))
            {
                juce::Path ring;
                ring.addEllipse (circle.expanded (2.5f));
                juce::Path dashed;
                const float dashes[] { 3.0f, 4.0f };
                juce::PathStrokeType (1.2f).createDashedStroke (dashed, ring, dashes, 2);
                g.setColour (juce::Colours::white.withAlpha (0.28f));
                g.fillPath (dashed);

                g.setColour (IlanaTheme::Ui::text2);
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
                g.drawText ("NO FM IN", caption.withY (caption.getBottom()).withHeight (12.0f).toNearestInt(),
                            juce::Justification::topLeft);
            }
        }
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto osc = oscAt (event.position);
        const auto onWord = osc >= 0 && roleWordBounds (osc).contains (event.position);
        setMouseCursor (onWord ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);

        if (osc != hoverOsc || onWord != hoverWord)
        {
            hoverOsc = osc;
            hoverWord = onWord;
            const auto note = osc >= 0 ? fmInputNote (processorRef, osc) : juce::String();
            setTooltip (onWord ? juce::String ("Heard or silent\nClick: whether OSC " + juce::String (osc + 1) + " is heard, or only modulates the others.")
                        : note.isNotEmpty() && ! receivesFm (processorRef, osc) ? note : defaultTooltip());
            repaint();
        }
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        dragSource = oscAt (event.position);
        dragPosition = event.position;
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        dragPosition = event.position;
        hoverOsc = oscAt (event.position);
        repaint();
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        const auto source = dragSource;
        dragSource = -1;

        if (source < 0)
            return;

        const auto target = oscAt (event.position);

        if (target >= 0)
            processorRef.getUndoManager().beginNewTransaction ("FM routing");

        if (target >= 0 && event.getDistanceFromDragStart() < 6)
        {
            // A click on the OUT / MOD word: toggle the operator's output; anywhere else on the node: edit it.
            if (roleWordBounds (source).contains (event.mouseDownPosition))
                toggle (juce::String (OscillatorIds::prefixes[(size_t) source]) + "_out");
            else if (onSelectOperator != nullptr)
                onSelectOperator (source);
        }
        else if (target >= 0)
        {
            // A drag: add the route, or remove it if it's already there.
            // A new route into an oscillator that ignores FM isn't added.
            auto* parameter = processorRef.apvts.getParameter (routeId (source, target));

            if (parameter != nullptr && (parameter->getValue() > 0.001f || receivesFm (processorRef, target)))
            {
                parameter->beginChangeGesture();
                HandEdit::set (*parameter, parameter->getValue() > 0.001f ? 0.0f : 0.5f);
                parameter->endChangeGesture();
            }
        }

        repaint();
    }

private:
    // Only the oscillators the patch has added take part.
    std::vector<int> shownOscillators() const
    {
        std::vector<int> shown;
        for (int osc = 0; osc < OscillatorIds::count; ++osc)
            if (processorRef.isOscillatorShown (osc))
                shown.push_back (osc);
        return shown;
    }

    static constexpr float hintHeight = 24.0f;

    // Up to three oscillators stand side by side as cards, each with its wave, tuning and level (ilana's picture of
    // 2026-12-24); more than three, or a low picture, stand in the DX7's stacks.
    static constexpr float sideWidth = 178.0f, sideHeight = 138.0f;
    static juce::String roleWord (bool on, bool out) { return ! on ? "Off" : out ? "Heard" : "Silent"; }

public:
    bool isSideBySide() const { return (float) getHeight() >= sideHeight + 60.0f && getWidth() >= 640 && shownOscillators().size() <= 3; }

private:
    juce::Rectangle<float> sideBox (int osc) const
    {
        const auto shown = shownOscillators();
        const auto count = (float) juce::jmax (1, (int) shown.size());
        const auto place = (float) std::distance (shown.begin(), std::find (shown.begin(), shown.end(), osc));
        const auto step = juce::jmin (sideWidth + 83.0f + (3.0f - count) * 40.0f, ((float) getWidth() - 40.0f - sideWidth) / juce::jmax (1.0f, count - 1.0f));
        const auto left = ((float) getWidth() - sideWidth - step * (count - 1.0f)) * 0.5f;
        return { std::round (left + step * place), std::round (((float) getHeight() - sideHeight) * 0.5f), sideWidth, sideHeight };
    }

    // A route between two of those cards: its line, and where its depth knob sits. Neighbours are joined straight
    // across (the two ways of a pair one over the other), the outer two under or over the middle one, a feedback over
    // its own card.
    struct SideRoute
    {
        juce::Path line;
        juce::Point<float> tip, handle;
        juce::Point<float> way; // (the direction it arrives in)
    };

    SideRoute sideRoute (int source, int target, float drop = 0.0f) const
    {
        const auto from = sideBox (source), to = sideBox (target);
        SideRoute route;
        if (source == target)
        {
            const auto y = from.getY() - 26.0f;
            const auto right = from.getCentreX() + 46.0f, left = from.getCentreX() - 46.0f;
            route.line.startNewSubPath (right, from.getY());
            route.line.quadraticTo (right, y, right - 14.0f, y);
            route.line.lineTo (left + 14.0f, y);
            route.line.quadraticTo (left, y, left, from.getY() - 3.0f);
            route.tip = { left, from.getY() - 2.0f };
            route.way = { 0.0f, 1.0f };
            route.handle = { from.getCentreX(), y };
            return route;
        }
        const auto rightward = to.getX() > from.getX();
        if (const auto gap = rightward ? to.getX() - from.getRight() : from.getX() - to.getRight(); gap < sideWidth)
        {
            const auto both = read (routeId (target, source)) > 0.001f;
            const auto y = from.getCentreY() + (both ? (source < target ? 27.0f : -27.0f) : 0.0f) + drop;
            const auto start = juce::Point<float> (rightward ? from.getRight() : from.getX(), y);
            route.tip = { rightward ? to.getX() - 4.0f : to.getRight() + 4.0f, y };
            route.line.startNewSubPath (start);
            route.line.lineTo (route.tip);
            route.way = { rightward ? 1.0f : -1.0f, 0.0f };
            route.handle = { (start.x + route.tip.x) * 0.5f, y };
            return route;
        }
        const auto side = rightward ? 1.0f : -1.0f; // (under the middle card going right, over it coming back)
        const auto startY = rightward ? from.getBottom() : from.getY(), y = startY + side * (26.0f - juce::jmin (10.0f, drop));
        const auto startX = from.getCentreX(), endX = to.getCentreX();
        route.line.startNewSubPath (startX, startY);
        route.line.quadraticTo (startX, y, startX + side * 16.0f, y);
        route.line.lineTo (endX - side * 16.0f, y);
        route.line.quadraticTo (endX, y, endX, startY + side * 3.0f);
        route.tip = { endX, startY + side * 2.0f };
        route.way = { 0.0f, -side };
        // (Between two cards, clear of a feedback over the middle one.)
        route.handle = { startX + (endX - startX) * 0.25f, y };
        return route;
    }

    juce::Rectangle<float> sideWarpLabel (int source, int target) const
    {
        const auto route = sideRoute (source, target, 50.0f);
        return juce::Rectangle<float> (72.0f, 13.0f).withCentre (route.handle.translated (0.0f, -9.0f));
    }

    void paintSideRoute (juce::Graphics& g, const SideRoute& route, juce::Colour colour, juce::Point<float> start) const
    {
        g.setColour (colour);
        g.strokePath (route.line, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        juce::Path head;
        const auto across = juce::Point<float> (-route.way.y, route.way.x);
        head.startNewSubPath (route.tip - route.way * 7.0f + across * 6.0f);
        head.lineTo (route.tip);
        head.lineTo (route.tip - route.way * 7.0f - across * 6.0f);
        g.strokePath (head, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (start));
    }

    void paintSideBySide (juce::Graphics& g)
    {
        const auto shown = shownOscillators();
        const auto playing = processorRef.getActiveVoiceCount() > 0;
        auto below = false;

        // The cards.
        for (const auto osc : shown)
        {
            const auto box = sideBox (osc);
            const auto prefix = juce::String (OscillatorIds::prefixes[(size_t) osc]);
            const auto on = read (prefix + "_on") > 0.5f, out = read (prefix + "_out") > 0.5f;
            const auto fade = on ? 1.0f : 0.45f;
            const auto colour = oscColour (osc);
            g.setColour ((hoverOsc == osc ? IlanaTheme::Ui::raised : IlanaTheme::Ui::panel.interpolatedWith (IlanaTheme::Ui::raised, 0.4f)).withMultipliedAlpha (on ? 1.0f : 0.6f));
            g.fillRoundedRectangle (box, 11.0f);
            if (osc == selectedOsc)
            {
                g.setColour (colour.withMultipliedAlpha (on ? 1.0f : 0.6f));
                g.drawRoundedRectangle (box, 11.0f, 2.0f);
            }

            const auto title = box.reduced (12.0f, 0.0f).withHeight (34.0f);
            g.setColour (colour.withMultipliedAlpha (fade));
            g.setFont (IlanaTheme::font (17.8f, true));
            g.drawText ("OSC " + juce::String (osc + 1), title, juce::Justification::centredLeft, false);
            const auto overWord = hoverWord && hoverOsc == osc;
            g.setColour ((overWord ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2).withMultipliedAlpha (fade));
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body));
            g.drawText (roleWord (on, out), title, juce::Justification::centredRight, false);

            // Its wave: a wavetable's own, a plain cycle for what has none to draw.
            std::array<float, 128> cycle {};
            if (! vectorCornerCycle (processorRef, osc, cycle))
                for (size_t i = 0; i < cycle.size(); ++i)
                    cycle[i] = 0.8f * std::sin (juce::MathConstants<float>::twoPi * (float) i / (float) (cycle.size() - 1));
            const auto plot = juce::Rectangle<float> (box.getX() + 12.0f, box.getY() + 34.0f, box.getWidth() - 24.0f, 64.0f);
            const auto wave = vectorCyclePath (cycle, plot, 0.46f);
            auto fill = wave;
            fill.lineTo (plot.getRight(), plot.getCentreY());
            fill.lineTo (plot.getX(), plot.getCentreY());
            fill.closeSubPath();
            g.setColour (colour.withAlpha (0.1f * fade));
            g.fillPath (fill);
            g.setColour (colour.withMultipliedAlpha (fade));
            g.strokePath (wave, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const auto foot = box.reduced (12.0f, 0.0f).removeFromBottom (34.0f);
            g.setFont (IlanaTheme::font (15.0f, true));
            g.setColour (IlanaTheme::Ui::text.withMultipliedAlpha (fade));
            g.drawText (FmOperatorInfo::tuningText (processorRef, osc), foot, juce::Justification::centredLeft, false);
            g.drawText (FmOperatorInfo::levelText (processorRef, osc), foot, juce::Justification::centredRight, false);
            if (on && ! receivesFm (processorRef, osc))
            {
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
                g.setColour (IlanaTheme::Ui::text3);
                g.drawText ("no FM in", foot, juce::Justification::centred, false);
            }
        }

        // The routes, their knobs' dark discs over them.
        for (const auto source : shown)
            for (const auto target : shown)
            {
                const auto amount = read (routeId (source, target));
                if (amount < 0.001f)
                    continue;
                const auto live = receivesFm (processorRef, target);
                const auto route = sideRoute (source, target);
                const auto colour = oscColour (source).withAlpha (live ? 1.0f : 0.35f);
                paintSideRoute (g, route, colour, route.line.getPointAlongPath (0.0f));
                below = below || std::abs (source - target) > 1;
                if (live && playing)
                {
                    const auto length = route.line.getLength();
                    for (int dot = 0; dot < 2; ++dot)
                    {
                        const auto t = (float) std::fmod (liveSeconds * 0.9 * (0.5 + amount) + dot * 0.5, 1.0);
                        g.setColour (juce::Colours::white.withAlpha (std::sin (t * juce::MathConstants<float>::pi) * 0.9f));
                        g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (route.line.getPointAlongPath (length * t)));
                    }
                }
                g.setColour (IlanaTheme::Ui::well);
                g.fillEllipse (juce::Rectangle<float> (50.0f, 50.0f).withCentre (route.handle));
            }

        // An oscillator's own WARP set to FM or Ring: dashed, named (I6-13).
        for (const auto& bow : warpBows (operatorCentres(), operatorRadius()))
        {
            const auto route = sideRoute (bow.source, bow.target, 50.0f);
            const float dashes[] { 4.0f, 4.0f };
            juce::Path dashed;
            juce::PathStrokeType (1.6f).createDashedStroke (dashed, route.line, dashes, 2);
            g.setColour (oscColour (bow.source).withAlpha (0.8f));
            g.fillPath (dashed);
            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (route.tip));
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            g.drawText (bow.warp == Warp::Fm ? "Warp FM" : "Warp Ring", sideWarpLabel (bow.source, bow.target), juce::Justification::centred, false);
        }

        // The noise into an oscillator: a line up into its foot.
        for (const auto target : shown)
            if (const auto amount = read ("fm_noise" + juce::String (target + 1)); amount >= 0.001f)
            {
                const auto box = sideBox (target);
                SideRoute route;
                const auto x = box.getX() + 34.0f;
                route.tip = { x, box.getBottom() + 3.0f };
                route.way = { 0.0f, -1.0f };
                route.line.startNewSubPath (x, box.getBottom() + 17.0f); // (short: a route from OSC 1 to OSC 3 passes under it)
                route.line.lineTo (route.tip);
                paintSideRoute (g, route, IlanaTheme::Ui::text2.withAlpha (0.5f + 0.5f * amount), route.line.getPointAlongPath (0.0f));
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
                g.drawText ("Noise " + juce::String (juce::roundToInt (amount * 100.0f)) + "%", juce::Rectangle<float> (x + 10.0f, box.getBottom() + 4.0f, 80.0f, 16.0f),
                            juce::Justification::centredLeft, false);
                below = true;
            }

        if (! below)
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::minInteractive));
            g.drawText (shown.size() > 1 ? "Drag from one oscillator to another to add a route" : "Add an oscillator on PLAY, or pick an algorithm above",
                        getLocalBounds().removeFromBottom (32), juce::Justification::centred, false);
        }

        if (dragSource >= 0)
        {
            const auto blocked = hoverOsc >= 0 && ! receivesFm (processorRef, hoverOsc) && read (routeId (dragSource, hoverOsc)) < 0.001f;
            g.setColour (blocked ? juce::Colours::white.withAlpha (0.2f) : oscColour (dragSource).withAlpha (0.8f));
            g.drawLine ({ sideBox (dragSource).getCentre(), dragPosition }, 2.4f);
        }
    }


public:
    // "×1.00  50%": an operator's tuning (ratio, fixed Hz or semitones) and
    // its level (on the Operator Env, its output in dB), as PLAY and OSC
    // read it too (FmOperatorInfo).
    juce::String getNodeCaption (int osc) const
    {
        return FmOperatorInfo::tuningText (processorRef, osc) + "  " + FmOperatorInfo::levelText (processorRef, osc);
    }

    // How many rows the stacks take.
    int getStackRows() const
    {
        const auto levels = stackLevels();
        auto rows = 1;
        for (const auto osc : shownOscillators())
            rows = juce::jmax (rows, levels[(size_t) osc] + 1);
        return rows;
    }

    // The height under which nodes, captions and arrows would crowd.
    int getMinimumHeight() const
    {
        const auto rows = getStackRows();
        return juce::roundToInt ((float) minimumRadius * 2.0f * (float) rows + stackGap * (float) (rows - 1)) + 12;
    }

    // (UI review 31, 17) The height that draws the rows at full size: one row at its grown size, a stack at the
    // largest node size with an arrow's length between rows, the margins and the hint's strip. The page gives the
    // diagram this much, and the operator card the rest.
    int getPreferredHeight() const
    {
        const auto rows = getStackRows();
        const auto nodes = rows > 1 ? 2.0f * maximumRadius * (float) rows + stackGap * (float) (rows - 1) : 2.0f * (singleRowRadius + 4.0f);
        return juce::roundToInt (nodes + 32.0f + (anyRouteShown() ? 0.0f : hintHeight));
    }

    // Where each shown operator is drawn, and how big (for the UI test).
    std::vector<juce::Rectangle<float>> getNodeBounds() const
    {
        std::vector<juce::Rectangle<float>> nodes;
        if (isSideBySide())
        {
            for (const auto osc : shownOscillators())
                nodes.push_back (sideBox (osc));
            return nodes;
        }
        const auto centres = operatorCentres();
        const auto radius = operatorRadius();
        for (const auto osc : shownOscillators())
            nodes.push_back (nodeBox (centres[(size_t) osc], radius));
        return nodes;
    }

    std::vector<juce::Rectangle<float>> getCaptionBoundsList() const
    {
        std::vector<juce::Rectangle<float>> captions;
        if (isSideBySide())
        {
            // (Its tuning and level stand inside the box.)
            for (const auto osc : shownOscillators())
                captions.push_back (sideBox (osc).removeFromBottom (24.0f).reduced (12.0f, 0.0f));
            return captions;
        }
        const auto centres = operatorCentres();
        const auto radius = operatorRadius();
        for (const auto osc : shownOscillators())
            captions.push_back (getCaptionBounds (osc, centres, radius));
        return captions;
    }

    // Each route's amount label (for the UI test: none sits on a node or a
    // caption).
    std::vector<juce::Rectangle<float>> getAmountLabelBoundsList() const
    {
        // (2026-10-29: the depth is a knob on the cable, FmPage's; no printed amount.)
        return {};
    }

    float getOperatorRadius() const { return operatorRadius(); }

    // The WARP FM / RING labels as drawn (for the UI test: no route knob covers one).
    std::vector<juce::Rectangle<float>> getWarpLabelBoundsList() const
    {
        std::vector<juce::Rectangle<float>> labels;
        if (isSideBySide())
        {
            for (const auto& bow : warpBows (operatorCentres(), operatorRadius()))
                labels.push_back (sideWarpLabel (bow.source, bow.target));
            return labels;
        }
        for (const auto& bow : warpBows (operatorCentres(), operatorRadius()))
            labels.push_back (bow.label);
        return labels;
    }
    // (The route knob's disc, as the page draws it.)
    static constexpr float getHandleDisc() { return handleDisc; }
    // Where a node's OUT / MOD word sits (for the UI test's clicks).
    juce::Rectangle<float> getRoleWordBounds (int osc) const { return roleWordBounds (osc); }

    // Where a route's depth knob sits: on its cable, at the middle (a long link nearer the node it drives); on a
    // feedback loop's top. Nothing for a route not drawn.
    std::optional<juce::Point<float>> getRouteHandle (int source, int target) const
    {
        const auto shown = shownOscillators();
        const auto isShown = [&shown] (int osc) { return std::find (shown.begin(), shown.end(), osc) != shown.end(); };
        if (! isShown (source) || ! isShown (target) || read (routeId (source, target)) < 0.001f)
            return std::nullopt;
        if (isSideBySide())
            return sideRoute (source, target).handle;
        const auto centres = operatorCentres();
        const auto radius = operatorRadius();
        if (source == target)
        {
            return feedbackLoop (source, centres, radius).getCentre();
        }
        return cableHandle (source, target, centres, radius);
    }

    // A route knob's centre: on its cable, or, where a stack's rows sit too
    // close for the knob between the boxes (a four-deep DX7 stack over the
    // OP ENV card, UI review 28), beside the cable on its left, clear of both boxes.
    // (UI review 31, 4: the knob also keeps off the WARP FM / RING label of the OSC card's warp, which is drawn
    // on the same left-hand side of a stacked pair: past the label's far end when the near spot is taken.)
    juce::Point<float> cableHandle (int source, int target, const std::array<juce::Point<float>, OscillatorIds::count>& centres, float radius) const
    {
        const auto cable = cablePath (source, target, centres, radius, read (routeId (target, source)) > 0.001f);
        const auto length = cable.getLength();
        const auto from = centres[(size_t) source], to = centres[(size_t) target];
        const auto boxGap = std::abs (to.y - from.y) - boxHalfHeight (radius) * 2.0f;
        const auto tight = std::abs (to.x - from.x) < boxHalfWidth (radius) && boxGap < handleDisc + 4.0f;
        const auto preferred = tight ? (from + to) * 0.5f - juce::Point<float> (boxHalfWidth (radius) * 0.5f + handleDisc * 0.5f + 6.0f, 0.0f)
                                     : cable.getPointAlongPath (length * (length > radius * 6.0f ? 0.62f : 0.5f));
        const auto bows = warpBows (centres, radius);
        const auto disc = [] (juce::Point<float> centre) { return juce::Rectangle<float> (handleDisc, handleDisc).withCentre (centre); };
        const auto onLabel = [&bows, &disc] (juce::Point<float> centre)
        {
            for (const auto& bow : bows)
                if (disc (centre).intersects (bow.label))
                    return true;
            return false;
        };
        if (! onLabel (preferred))
            return preferred;
        // Along the cable first, then beside the label's far end, clear of every node and caption.
        const auto shown = shownOscillators();
        const auto clearOfNodes = [&] (juce::Point<float> centre)
        {
            if (! getLocalBounds().toFloat().reduced (2.0f).contains (disc (centre)))
                return false;
            for (const auto osc : shown)
                if (disc (centre).intersects (nodeBox (centres[(size_t) osc], radius)) || disc (centre).intersects (getCaptionBounds (osc, centres, radius)))
                    return false;
            return true;
        };
        for (const auto along : { 0.5f, 0.35f, 0.65f, 0.25f, 0.75f })
            if (const auto point = cable.getPointAlongPath (length * along); ! onLabel (point) && clearOfNodes (point))
                return point;
        for (const auto& bow : bows)
            if (disc (preferred).intersects (bow.label))
            {
                for (const auto point : { juce::Point<float> (bow.label.getX() - handleDisc * 0.5f - 3.0f, preferred.y),
                                          juce::Point<float> (preferred.x, bow.label.getY() - handleDisc * 0.5f - 3.0f),
                                          juce::Point<float> (preferred.x, bow.label.getBottom() + handleDisc * 0.5f + 3.0f) })
                    if (! onLabel (point) && clearOfNodes (point))
                        return point;
            }
        return preferred;
    }

    // The OSC card's WARP FM and Ring drawn as a dashed bow: OSC 2 into OSC 1, OSC 1 into the others. The bow
    // is on the left of the pair (the captions are on the right), its label beside its apex.
    struct WarpBow
    {
        int source = 0, target = 0, warp = 0;
        juce::Point<float> control;
        juce::Rectangle<float> label;
        bool sideways = false; // (the label ends at the apex, right-aligned)
    };

    std::vector<WarpBow> warpBows (const std::array<juce::Point<float>, OscillatorIds::count>& centres, float radius) const
    {
        std::vector<WarpBow> bows;
        const auto shown = shownOscillators();
        for (const auto target : shown)
        {
            const auto prefix = juce::String (OscillatorIds::prefixes[(size_t) target]);
            const auto warp = juce::roundToInt (read (prefix + "_warp"));
            const auto source = target == 0 ? 1 : 0;
            if ((warp != Warp::Fm && warp != Warp::Ring) || read (prefix + "_warp_amt") < 0.001f
                || std::find (shown.begin(), shown.end(), source) == shown.end())
                continue;
            const auto from = centres[(size_t) source], to = centres[(size_t) target];
            const auto direction = (to - from) / juce::jmax (1.0f, from.getDistanceFrom (to));
            auto normal = juce::Point<float> (-direction.y, direction.x);
            // (Clear of any matrix route between them.)
            if (normal.x > 0.0f || (normal.x == 0.0f && normal.y > 0.0f))
                normal = -normal;
            WarpBow bow;
            bow.source = source;
            bow.target = target;
            bow.warp = warp;
            bow.control = (from + to) * 0.5f + normal * radius * 2.2f;
            const auto apex = (from + to) * 0.25f + bow.control * 0.5f;
            const auto labelBox = juce::Rectangle<float> (60.0f, 12.0f);
            bow.sideways = normal.x < -0.5f;
            bow.label = bow.sideways ? labelBox.withRightX (apex.x - 9.0f).withY (apex.y - 6.0f) : labelBox.withCentre (apex + normal * 10.0f);
            bows.push_back (bow);
        }
        return bows;
    }

    // How far a sounding node's halo reaches past its ring: up to 10 px,
    // and short of halfway to the nearest other node.
    float getHaloRoom() const
    {
        const auto centres = operatorCentres();
        const auto radius = operatorRadius();
        const auto shown = shownOscillators();
        auto room = 10.0f;
        for (const auto a : shown)
            for (const auto b : shown)
                if (a < b)
                    room = juce::jmin (room, (centres[(size_t) a].getDistanceFrom (centres[(size_t) b]) - radius * 2.0f) * 0.5f - 1.0f);
        return juce::jmax (1.0f, room);
    }

    // The caption beside each shown operator, as drawn (empty while off).
    juce::StringArray getCaptionTexts() const
    {
        juce::StringArray texts;
        for (const auto osc : shownOscillators())
            texts.add (read (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_on") > 0.5f ? getNodeCaption (osc) : juce::String());
        return texts;
    }

    // Each route's drawn path (for the UI test: no amount label covers one).
    std::vector<std::vector<juce::Point<float>>> getRoutePathsList() const
    {
        const auto centres = operatorCentres();
        const auto radius = operatorRadius();
        const auto shown = shownOscillators();
        std::vector<std::vector<juce::Point<float>>> paths;
        for (const auto source : shown)
            for (const auto target : shown)
                if (source != target && read (routeId (source, target)) >= 0.001f)
                    paths.push_back (routePoints (source, target, centres, radius));
        return paths;
    }

private:
    // Node sizes: never larger than maximumRadius (deep and shallow
    // algorithms look alike), and on a deep stack small enough that every
    // row stands straight over the one it drives with an arrow's length
    // (stackGap) between them, as a DX7 algorithm chart draws it (review 8,
    // V8-7: the staircase that climbed sideways read as a snake). Under
    // compactRadius the node's name takes the small font.
    static constexpr int minimumRadius = 16;
    static constexpr float maximumRadius = 36.0f, singleRowRadius = 58.0f, compactRadius = 20.0f, stackGap = 20.0f; // (grown: the canvas was three-quarters empty, UI review 28)
    // A sounding node's halo reaches up to 10 px past its box; tags and feedback loops start from that edge plus a 6 px gap.
    static constexpr float haloReach = 10.0f, haloGap = 6.0f;
    static constexpr float captionWidth = 58.0f, boxWidthScale = 1.25f, handleDisc = 34.0f;

    struct Geometry
    {
        float radius = 26.0f;
        float rise = 0.0f;    // centre to centre between rows
        float bottomY = 0.0f; // the carriers' row
    };

    Geometry geometry() const
    {
        const auto area = layoutArea();
        const auto rows = (float) getStackRows();
        const auto slot = area.getWidth() / (float) columns().count;
        const auto byWidth = (slot - captionWidth - 10.0f) * 0.5f / boxWidthScale;
        // The top and bottom nodes touch the area's edges at the most.
        const auto byHeight = rows > 1.0f ? (area.getHeight() - stackGap * (rows - 1.0f)) / (2.0f * rows)
                                          : area.getHeight() * 0.5f - 4.0f;
        Geometry geo;
        // (One row only, a 1- or 2-oscillator patch: the nodes grow into the canvas, N16 leftover.)
        geo.radius = juce::jmax ((float) minimumRadius, juce::jmin (rows > 1.0f ? maximumRadius : singleRowRadius, byWidth, byHeight));
        // Rows share the height evenly, but never further apart than the
        // area allows, nor closer than an arrow's length.
        geo.rise = rows > 1.0f ? juce::jmin (juce::jmax (area.getHeight() / rows, geo.radius * 2.0f + stackGap),
                                             (area.getHeight() - geo.radius * 2.0f) / (rows - 1.0f))
                               : 0.0f;
        geo.bottomY = area.getCentreY() + geo.rise * (rows - 1.0f) * 0.5f;
        return geo;
    }

    float operatorRadius() const { return geometry().radius; }

    // The stacks' rows: 0 for the operators heard (and modulators that
    // reach nothing shown), then each modulator one above the deepest it
    // drives. Loops stop at the number of operators.
    std::array<int, OscillatorIds::count> stackLevels() const
    {
        const auto shown = shownOscillators();
        std::array<int, OscillatorIds::count> level;
        level.fill (-1);
        const auto isShown = [&shown] (int osc) { return std::find (shown.begin(), shown.end(), osc) != shown.end(); };
        const auto routed = [&] (int source, int target)
        {
            return source != target && isShown (source) && isShown (target) && read (routeId (source, target)) > 0.001f;
        };

        for (const auto osc : shown)
        {
            auto drivesAny = false;
            for (const auto target : shown)
                drivesAny = drivesAny || routed (osc, target);
            if (read (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_out") > 0.5f || ! drivesAny)
                level[(size_t) osc] = 0;
        }

        for (size_t pass = 0; pass < shown.size(); ++pass)
            for (const auto source : shown)
                for (const auto target : shown)
                    if (routed (source, target) && level[(size_t) target] >= 0 && level[(size_t) source] != 0)
                        level[(size_t) source] = juce::jmin ((int) shown.size() - 1,
                                                             juce::jmax (level[(size_t) source], level[(size_t) target] + 1));

        for (const auto osc : shown)
            level[(size_t) osc] = juce::jmax (0, level[(size_t) osc]);
        return level;
    }

    // Each operator's column, as a DX7 algorithm chart: every modulator
    // belongs over the deepest operator it drives, its stack straight over
    // that one; operators side by side get columns left to right, and one
    // under several modulators is centred under them (V8-7). A modulator
    // driving several sits over their middle when that column is free in
    // its row.
    struct Columns
    {
        std::array<float, OscillatorIds::count> x {};
        int count = 1;
    };

    Columns columns() const
    {
        const auto shown = shownOscillators();
        const auto levels = stackLevels();
        const auto isShown = [&shown] (int osc) { return std::find (shown.begin(), shown.end(), osc) != shown.end(); };
        const auto routed = [&] (int source, int target)
        {
            return source != target && isShown (source) && isShown (target) && read (routeId (source, target)) > 0.001f;
        };

        std::array<int, OscillatorIds::count> parent;
        parent.fill (-1);
        for (const auto osc : shown)
            if (levels[(size_t) osc] > 0)
                for (const auto target : shown)
                    if (routed (osc, target) && levels[(size_t) target] < levels[(size_t) osc]
                        && (parent[(size_t) osc] < 0 || levels[(size_t) target] > levels[(size_t) parent[(size_t) osc]]))
                        parent[(size_t) osc] = target;

        Columns result;
        auto next = 0.0f;
        std::function<void (int)> place = [&] (int osc)
        {
            std::vector<int> children;
            for (const auto other : shown)
                if (parent[(size_t) other] == osc)
                    children.push_back (other);
            if (children.empty())
            {
                result.x[(size_t) osc] = next;
                next += 1.0f;
                return;
            }
            for (const auto child : children)
                place (child);
            result.x[(size_t) osc] = (result.x[(size_t) children.front()] + result.x[(size_t) children.back()]) * 0.5f;
        };
        for (const auto osc : shown)
            if (parent[(size_t) osc] < 0)
                place (osc);

        for (const auto osc : shown)
        {
            std::vector<int> targets;
            for (const auto target : shown)
                if (routed (osc, target) && levels[(size_t) target] < levels[(size_t) osc])
                    targets.push_back (target);
            if (targets.size() < 2)
                continue;
            auto middle = 0.0f;
            for (const auto target : targets)
                middle += result.x[(size_t) target];
            middle /= (float) targets.size();
            auto free = true;
            for (const auto other : shown)
                free = free && (other == osc || levels[(size_t) other] != levels[(size_t) osc] || std::abs (result.x[(size_t) other] - middle) >= 1.0f);
            if (free)
                result.x[(size_t) osc] = middle;
        }

        result.count = juce::jmax (1, (int) next);
        return result;
    }

    // The area operators are placed in: the hint's strip at the bottom goes
    // while there are no routes, and the noise node's corner while it plays.
    juce::Rectangle<float> layoutArea() const
    {
        // (16 px of air above and below: the top node's halo is not clipped.)
        auto area = getLocalBounds().toFloat().reduced (8.0f, 16.0f);
        if (! anyRouteShown())
            area.removeFromBottom (hintHeight);
        if (anyNoiseShown())
            area.removeFromLeft (60.0f);
        return area;
    }

    bool anyRouteShown() const
    {
        const auto shown = shownOscillators();
        for (const auto source : shown)
            for (const auto target : shown)
                if (read (routeId (source, target)) > 0.001f)
                    return true;
        return false;
    }

    bool anyNoiseShown() const
    {
        for (const auto target : shownOscillators())
            if (read ("fm_noise" + juce::String (target + 1)) > 0.001f)
                return true;
        return false;
    }

    std::array<juce::Point<float>, OscillatorIds::count> operatorCentres() const
    {
        const auto shown = shownOscillators();
        std::array<juce::Point<float>, OscillatorIds::count> centres {};
        if (shown.empty())
            return centres;

        // DX stacks on the columns' grid; a node sits left of its slot's
        // centre, its caption on the right.
        const auto geo = geometry();
        const auto radius = geo.radius;
        const auto levels = stackLevels();
        const auto area = layoutArea();
        const auto grid = columns();
        // Columns no further apart than a node, its caption and a gap, so
        // a two- or three-column chart reads as one picture, not separate
        // islands across the box.
        const auto slot = juce::jmin (area.getWidth() / (float) grid.count, radius * 2.0f + captionWidth + 100.0f);
        const auto captionShift = juce::jmin ((captionWidth + 6.0f) * 0.5f, slot * 0.25f);

        for (const auto osc : shown)
            centres[(size_t) osc] = { area.getX() + slot * (grid.x[(size_t) osc] + 0.5f) - captionShift,
                                      geo.bottomY - geo.rise * (float) levels[(size_t) osc] };

        // The whole picture (nodes, captions and feedback loops) centred
        // across the area, and pulled inside it.
        auto left = std::numeric_limits<float>::max(), right = std::numeric_limits<float>::lowest();
        for (const auto osc : shown)
        {
            left = juce::jmin (left, centres[(size_t) osc].x - juce::jmax (boxHalfWidth (radius) + haloReach + haloGap, // (the halo and a selection ring reach past the box)
                                                                    radius * (read (routeId (osc, osc)) > 0.001f ? 2.1f : 0.0f)));
            right = juce::jmax (right, centres[(size_t) osc].x + boxHalfWidth (radius) + haloReach + haloGap + captionWidth);
        }
        // Too wide (six columns in a narrow box): the columns close up a
        // little, so the last caption is not cut off.
        const auto overflow = right - left - area.getWidth();
        if (overflow > 0.0f)
        {
            auto first = std::numeric_limits<float>::max(), last = std::numeric_limits<float>::lowest();
            for (const auto osc : shown)
            {
                first = juce::jmin (first, centres[(size_t) osc].x);
                last = juce::jmax (last, centres[(size_t) osc].x);
            }
            if (last > first)
            {
                const auto factor = juce::jmax (0.7f, (last - first - overflow) / (last - first));
                for (const auto osc : shown)
                    centres[(size_t) osc].x = first + (centres[(size_t) osc].x - first) * factor;
                left = std::numeric_limits<float>::max();
                right = std::numeric_limits<float>::lowest();
                for (const auto osc : shown)
                {
                    left = juce::jmin (left, centres[(size_t) osc].x - juce::jmax (boxHalfWidth (radius) + haloReach + haloGap, // (the halo and a selection ring reach past the box)
                                                                    radius * (read (routeId (osc, osc)) > 0.001f ? 2.1f : 0.0f)));
                    right = juce::jmax (right, centres[(size_t) osc].x + boxHalfWidth (radius) + haloReach + haloGap + captionWidth);
                }
            }
        }
        auto shift = area.getCentreX() - (left + right) * 0.5f;
        if (right - left <= area.getWidth())
            shift = juce::jlimit (area.getX() - left, area.getRight() - right, shift);
        else
            shift = area.getX() - left;
        for (const auto osc : shown)
            centres[(size_t) osc].x += shift;

        return centres;
    }

    // Where a route from a row above ends: on the top of the node it drives,
    // straight over or leaning at most 35 degrees toward its source, so a
    // diagonal from a side branch lands clear of the caption on the node's
    // right (V8-7).
    std::optional<juce::Point<float>> landingPoint (int source, int target, const std::array<juce::Point<float>, OscillatorIds::count>& centres,
                                                    float radius) const
    {
        const auto delta = centres[(size_t) source] - centres[(size_t) target];
        if (delta.y >= -radius * 0.5f)
            return std::nullopt;
        const auto top = boxHalfHeight (radius);
        if (std::abs (delta.x) < radius * 1.5f)
            return centres[(size_t) target] - juce::Point<float> (0.0f, top);
        // (On the box's top edge, leaning toward the source by up to 35 degrees.)
        const auto angle = juce::jlimit (-0.61f, 0.61f, std::atan2 (delta.x, -delta.y));
        return centres[(size_t) target] + juce::Point<float> (juce::jlimit (-radius * 0.8f, radius * 0.8f, std::tan (angle) * top), -top);
    }

    // A route's sideways bend (0: straight) when the straight line would run
    // through another operator, or along its own row (it then arcs over the
    // top). Around an operator it bows over it where it can, by enough to
    // clear it.
    float bendFor (int source, int target, const std::array<juce::Point<float>, OscillatorIds::count>& centres, float radius) const
    {
        const auto start = centres[(size_t) source];
        const auto end = landingPoint (source, target, centres, radius).value_or (centres[(size_t) target]);
        return bendBetween (start, end, source, target, std::abs (start.y - centres[(size_t) target].y) < 1.0f, centres, radius);
    }

    float bendBetween (juce::Point<float> start, juce::Point<float> end, int source, int target, bool sameRow,
                       const std::array<juce::Point<float>, OscillatorIds::count>& centres, float radius) const
    {
        const juce::Line<float> line (start, end);
        const auto direction = (line.getEnd() - line.getStart()) / juce::jmax (1.0f, line.getLength());
        const juce::Point<float> normal (-direction.y, direction.x);
        const auto up = normal.y > 0.0f ? -1.0f : 1.0f;

        // The first bend, straight first, then over the top, then under,
        // each further out, whose curve misses every other node, every
        // caption (its own included, V7-3) and the diagram's edge.
        const auto shown = shownOscillators();
        const auto clear = [&] (float bend)
        {
            const auto control = (start + end) * 0.5f + normal * bend;
            for (int step = 1; step < 16; ++step)
            {
                const auto t = (float) step / 16.0f;
                const auto point = start * ((1.0f - t) * (1.0f - t)) + control * (2.0f * t * (1.0f - t)) + end * (t * t);
                if (! getLocalBounds().toFloat().reduced (3.0f).contains (point))
                    return false;
                for (const auto osc : shown)
                {
                    if (osc != source && osc != target && point.getDistanceFrom (centres[(size_t) osc]) < radius + 5.0f)
                        return false;
                    if (getCaptionBounds (osc, centres, radius).expanded (3.0f).contains (point))
                        return false;
                }
            }
            return true;
        };
        if (! sameRow && clear (0.0f))
            return 0.0f;
        for (const auto amount : { 1.0f, 1.7f, 2.4f, 3.2f, 4.0f })
            for (const auto side : { up, -up })
                if (clear (side * radius * amount))
                    return side * radius * amount;

        if (sameRow)
            return up * radius * 1.7f;
        for (const auto osc : shown)
        {
            if (osc == source || osc == target)
                continue;
            juce::Point<float> nearest;
            if (line.getDistanceFromPoint (centres[(size_t) osc], nearest) < radius + 5.0f)
            {
                // The curve's middle sits half the bend off the line.
                const auto offset = (centres[(size_t) osc] - nearest).getDotProduct (normal);
                return 2.0f * (offset + up * (radius + 10.0f));
            }
        }
        return 0.0f;
    }

    // A node's box (PATCH's): as wide as the old circle, a little lower.
    static float boxHalfHeight (float radius) { return juce::jmax (15.0f, radius * 0.72f); }
    // (At least wide enough for "OSC 6" in the small font: the name keeps its
    // 100 % size at every zoom while the node shrinks, UI review 28.)
    static float boxHalfWidth (float radius) { return juce::jmax (radius * boxWidthScale, 29.0f); }
    static juce::Rectangle<float> nodeBox (juce::Point<float> centre, float radius)
    {
        return juce::Rectangle<float> (boxHalfWidth (radius) * 2.0f, boxHalfHeight (radius) * 2.0f).withCentre (centre);
    }

    // Where a line from a box's centre toward a point leaves the box.
    static juce::Point<float> boxEdge (juce::Point<float> centre, juce::Point<float> toward, float radius)
    {
        const auto delta = toward - centre;
        const auto halfW = boxHalfWidth (radius), halfH = boxHalfHeight (radius);
        const auto scale = 1.0f / juce::jmax (std::abs (delta.x) / halfW, std::abs (delta.y) / halfH, 1.0e-4f);
        return centre + delta * juce::jmin (1.0f, scale);
    }

    // A route's cable: from the source box's edge to the target's (or its landing on the target's top), bent round
    // what is in the way as the old arrows were; the two directions of a pair side by side.
    juce::Path cablePath (int source, int target, const std::array<juce::Point<float>, OscillatorIds::count>& centres, float radius,
                          bool both) const
    {
        const auto centre = centres[(size_t) source];
        const auto landing = landingPoint (source, target, centres, radius);
        const auto aim = landing.value_or (centres[(size_t) target]);
        const auto direction = (aim - centre) / juce::jmax (1.0f, centre.getDistanceFrom (aim));
        const juce::Point<float> normal (-direction.y, direction.x);
        const auto offset = normal * (both ? 6.0f : 0.0f);
        const auto bend = bendFor (source, target, centres, radius);
        const auto control = (centre + aim) * 0.5f + normal * bend;
        const auto start = boxEdge (centre, bend != 0.0f ? control : aim, radius) + offset;
        const auto end = landing.has_value() ? *landing + offset : boxEdge (centres[(size_t) target], bend != 0.0f ? control : centre, radius) + offset;
        juce::Path cable;
        cable.startNewSubPath (start);
        if (bend == 0.0f)
            cable.lineTo (end);
        else
            cable.quadraticTo (control + offset, end);
        return cable;
    }

    // A route's path as a few straight pieces (for keeping labels off it).
    std::vector<juce::Point<float>> routePoints (int source, int target, const std::array<juce::Point<float>, OscillatorIds::count>& centres,
                                                 float radius) const
    {
        const auto from = centres[(size_t) source], to = centres[(size_t) target];
        const auto end = landingPoint (source, target, centres, radius).value_or (to);
        const auto direction = (end - from) / juce::jmax (1.0f, from.getDistanceFrom (end));
        const juce::Point<float> normal (-direction.y, direction.x);
        const auto control = (from + end) * 0.5f + normal * bendFor (source, target, centres, radius);
        std::vector<juce::Point<float>> points;
        for (int step = 0; step <= 8; ++step)
        {
            const auto t = (float) step / 8.0f;
            points.push_back (from * ((1.0f - t) * (1.0f - t)) + control * (2.0f * t * (1.0f - t)) + end * (t * t));
        }
        return points;
    }

    // The bent route is exactly the curve planned for it (so labels placed
    // beside that curve stay clear), cut where it leaves the source's node
    // and where its head meets the target.
    static void addBentArrow (juce::Path& arrow, juce::Point<float> from, juce::Point<float> to, float bend, float radius,
                              float endGap, float thickness)
    {
        const auto direction = (to - from) / juce::jmax (1.0f, from.getDistanceFrom (to));
        const juce::Point<float> normal (-direction.y, direction.x);
        const auto control = (from + to) * 0.5f + normal * bend;
        const auto at = [&] (float t) { return from * ((1.0f - t) * (1.0f - t)) + control * (2.0f * t * (1.0f - t)) + to * (t * t); };
        const auto head = 10.0f + thickness;

        auto t0 = 0.0f, tip = 1.0f, t1 = 1.0f;
        for (int step = 0; step <= 400; ++step)
        {
            const auto t = (float) step / 400.0f;
            if (t0 == 0.0f && at (t).getDistanceFrom (from) >= radius)
                t0 = t;
        }
        for (int step = 400; step >= 0; --step)
        {
            const auto t = (float) step / 400.0f;
            if (tip == 1.0f && at (t).getDistanceFrom (to) >= endGap)
                tip = t;
            if (at (t).getDistanceFrom (to) >= endGap + head * 0.8f)
            {
                t1 = t;
                break;
            }
        }
        t1 = juce::jmax (t0, t1);

        // The piece of the curve from t0 to t1 is itself a quadratic.
        const auto subControl = from * ((1.0f - t0) * (1.0f - t1)) + control * ((1.0f - t0) * t1 + t0 * (1.0f - t1)) + to * (t0 * t1);
        const auto shaftEnd = at (t1);
        const auto end = at (tip);
        const auto endDirection = (end - shaftEnd) / juce::jmax (0.5f, shaftEnd.getDistanceFrom (end));

        juce::Path shaft;
        shaft.startNewSubPath (at (t0));
        shaft.quadraticTo (subControl, shaftEnd);
        juce::PathStrokeType (thickness).createStrokedPath (arrow, shaft);
        arrow.addArrow ({ shaftEnd - endDirection * 0.5f, end }, 0.0f, head, head);
    }

    // The feedback loop's box: beside the node, clear of it, of every other
    // node and of the captions: its upper left first (free over a stack's
    // top), else its left, above it, or its lower left.
    juce::Rectangle<float> feedbackLoop (int osc, const std::array<juce::Point<float>, OscillatorIds::count>& centres, float radius) const
    {
        const auto size = juce::jmax (12.0f, radius * 0.7f);
        const auto centre = centres[(size_t) osc];
        // Clear of the box by the route knob's disc that sits on the loop, not only the loop.
        const auto knobHalf = juce::jmax (size * 0.5f, handleDisc * 0.5f);
        const auto sideX = boxHalfWidth (radius) + knobHalf + haloReach + haloGap, sideY = boxHalfHeight (radius) + knobHalf + haloReach + haloGap;
        const juce::Point<float> offsets[] { { -sideX, 0.0f }, { -sideX, -sideY * 0.6f }, { 0.0f, -sideY }, { -sideX, sideY * 0.6f },
                                            { -sideX - handleDisc - 4.0f, 0.0f } }; // (last: past a route knob beside a tight stack)
        const auto shown = shownOscillators();
        for (const auto offset : offsets)
        {
            const auto box = juce::Rectangle<float> (size, size).withCentre (centre + offset);
            const auto room = juce::Rectangle<float> (knobHalf * 2.0f, knobHalf * 2.0f).withCentre (box.getCentre());
            auto clear = getLocalBounds().toFloat().reduced (2.0f).contains (room);
            for (const auto other : shown)
                clear = clear && ! room.intersects (nodeBox (centres[(size_t) other], radius))
                        && ! room.intersects (getCaptionBounds (other, centres, radius));
            for (const auto from : shown)
                for (const auto to : shown)
                    if (from != to && read (routeId (from, to)) >= 0.001f)
                        clear = clear && ! room.intersects (juce::Rectangle<float> (handleDisc, handleDisc).withCentre (cableHandle (from, to, centres, radius)));
            if (clear)
                return box;
        }
        return juce::Rectangle<float> (size, size).withCentre (centre + offsets[0]);
    }

    juce::Rectangle<float> getCaptionBounds (int osc, const std::array<juce::Point<float>, OscillatorIds::count>& centres, float radius) const
    {
        const auto centre = centres[(size_t) osc];
        return { centre.x + boxHalfWidth (radius) + haloReach + haloGap, centre.y - 13.0f, captionWidth, 26.0f };
    }

    // The noise operator's node: in a corner clear of the operators and
    // their captions (with room for its name on its right).
    juce::Rectangle<float> noiseNode() const
    {
        const auto centres = operatorCentres();
        const auto radius = operatorRadius();
        const auto size = radius * 1.1f;
        const auto bounds = getLocalBounds().toFloat();
        const juce::Rectangle<float> corners[] {
            juce::Rectangle<float> (size, size).withPosition (14.0f, bounds.getBottom() - size - 22.0f),
            juce::Rectangle<float> (size, size).withPosition (14.0f, 12.0f),
            juce::Rectangle<float> (size, size).withPosition (bounds.getRight() - size - 62.0f, bounds.getBottom() - size - 22.0f),
            juce::Rectangle<float> (size, size).withPosition (bounds.getRight() - size - 62.0f, 12.0f),
        };
        for (const auto& node : corners)
        {
            const auto withName = node.withWidth (size + 52.0f).expanded (4.0f);
            auto clear = true;
            for (const auto osc : shownOscillators())
                clear = clear && ! withName.intersects (nodeBox (centres[(size_t) osc], radius).expanded (haloReach + haloGap))
                        && ! withName.intersects (getCaptionBounds (osc, centres, radius));
            if (clear)
                return node;
        }
        return corners[0];
    }

    // Where a node's OUT / MOD / OFF word is drawn, padded to a comfortable click target (paint's own sums).
    juce::Rectangle<float> roleWordBounds (int osc) const
    {
        if (isSideBySide())
        {
            const auto box = sideBox (osc);
            return juce::Rectangle<float> (58.0f, 22.0f).withPosition (box.getRight() - 64.0f, box.getY() + 6.0f);
        }
        const auto centres = operatorCentres();
        const auto radius = operatorRadius();
        const auto circle = nodeBox (centres[(size_t) juce::jlimit (0, OscillatorIds::count - 1, osc)], radius);
        auto text = circle.reduced (juce::jmin (10.0f, radius * 0.3f), 2.0f);
        text.removeFromTop (text.getHeight() * 0.55f);
        const auto font = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::tiny));
        const auto wordW = juce::GlyphArrangement::getStringWidth (font, "Heard");
        return juce::Rectangle<float> (text.getX(), text.getY(), wordW, font.getHeight()).expanded (5.0f, 3.0f).getIntersection (circle);
    }

    int oscAt (juce::Point<float> position) const
    {
        if (isSideBySide())
        {
            for (const auto osc : shownOscillators())
                if (sideBox (osc).contains (position))
                    return osc;
            return -1;
        }

        const auto centres = operatorCentres();

        for (const auto osc : shownOscillators())
            if (nodeBox (centres[(size_t) osc], operatorRadius()).expanded (4.0f).contains (position))
                return osc;

        return -1;
    }

    // With its routes (an LFO or envelope on an FM amount, a WARP FM
    // amount): a cable at 0 opened by a route is drawn, and thickness and flow
    // follow it (they read the bare knobs). The knob's link is cached.
    float read (const juce::String& id) const
    {
        const auto* value = processorRef.apvts.getRawParameterValue (id);
        if (value == nullptr)
            return 0.0f;

        auto cached = modConfigs.find (id);
        if (cached == modConfigs.end())
            cached = modConfigs.emplace (id, modRingConfigFor (id)).first;

        const auto& config = cached->second;
        if (config.destination == 0)
            return value->load();

        const auto* parameter = processorRef.apvts.getParameter (id);
        return parameter != nullptr ? config.modulated (parameter->getNormalisableRange(), value->load(), processorRef.getModDisplay (config.destination))
                                    : value->load();
    }

    // Changes when a routed FM amount moves enough to redraw.
    juce::uint64 modulationSignature() const
    {
        using D = Mod::Destination;
        static const D destinations[] { D::FmAmount, D::FmFeedback, D::Fm1to2, D::Fm1to3, D::Fm2to3, D::Fm3to1, D::Fm3to2,
                                        D::Fm2Feedback, D::Fm3Feedback, D::Osc1Warp, D::Osc2Warp, D::SubWarp, D::Osc4Warp, D::Osc5Warp, D::Osc6Warp };
        juce::uint64 signature = 0;
        auto salt = 60;
        for (const auto destination : destinations)
            signature ^= IlanaAnim::phaseSignature (processorRef.getModDisplay (destination), salt++);
        return signature;
    }

    mutable std::map<juce::String, ModRingConfig> modConfigs;

    void toggle (const juce::String& id)
    {
        if (auto* parameter = processorRef.apvts.getParameter (id))
        {
            parameter->beginChangeGesture();
            HandEdit::set (*parameter, parameter->getValue() > 0.5f ? 0.0f : 1.0f);
            parameter->endChangeGesture();
        }
    }

    void timerCallback() override
    {
        // The flow along the routes moves only while notes sound.
        if (processorRef.getActiveVoiceCount() > 0)
            liveSeconds += (double) frameSeconds();

        if (IlanaAnim::showing (*this) && (changeGate.check (processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this) ^ modulationSignature())))
            repaint();
    }

    IlanaAnim::ChangeGate changeGate;
    double liveSeconds = 0.0;

    IlanaSynthAudioProcessor& processorRef;
    int dragSource = -1;
    int hoverOsc = -1;
    int selectedOsc = -1;
    bool hoverWord = false;
    juce::Point<float> dragPosition;
};
