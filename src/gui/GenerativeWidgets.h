#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "../dsp/Generative.h"
#include "IlanaLookAndFeel.h"
#include "AnimationUtils.h"

// M7.1: the Generative card's displays.

namespace GenerativeWidgets
{
inline float read (const IlanaSynthAudioProcessor& processor, const juce::String& id)
{
    if (const auto* value = processor.apvts.getRawParameterValue (id))
        return value->load();

    return 0.0f;
}

// Drawing in a pattern engine that is off switches it on, in the same undo
// step as the first stroke (review 9, S9-3: one click on the tab, not a
// tab and a switch).
inline void switchOnIfOff (IlanaSynthAudioProcessor& processor, const juce::String& id);

// Sets a parameter from the editor as one undoable gesture.
inline void write (IlanaSynthAudioProcessor& processor, const juce::String& id, float value)
{
    if (auto* parameter = processor.apvts.getParameter (id))
    {
        const auto normalised = parameter->convertTo0to1 (value);

        if (std::abs (normalised - parameter->getValue()) < 1.0e-6f)
            return;

        parameter->beginChangeGesture();
        HandEdit::set (*parameter, normalised);
        parameter->endChangeGesture();
    }
}

inline void switchOnIfOff (IlanaSynthAudioProcessor& processor, const juce::String& id)
{
    if (read (processor, id) < 0.5f)
        write (processor, id, 1.0f);
}

// The tools on a step lane's right-click (UI review 31, item 32): what one
// does to a 16-step lane every time, in one undo step each. They work on the
// loop's steps (Reset on all 16), in the parameter's own 0..1, so a lane
// copied from VEL pastes onto PITCH or CHANCE by shape.
enum class LaneTool { reset = 1, randomise, shiftLeft, shiftRight, rampUp, rampDown, copy, paste };

struct LaneClipboard
{
    std::array<float, 16> units {};
    bool full = false;
};

// Process-wide on purpose (a clipboard carries between instances).
inline LaneClipboard& laneClipboard()
{
    static LaneClipboard clipboard;
    return clipboard;
}

// Its own generator: a lane's dice never move a patch's random sequences.
inline juce::Random& laneRandom()
{
    static juce::Random random;
    return random;
}

inline void applyLaneTool (IlanaSynthAudioProcessor& processor, const std::function<juce::String (int)>& idFor, int loopLength,
                           LaneTool tool, const juce::String& laneName)
{
    std::array<juce::RangedAudioParameter*, 16> parameters {};
    for (int step = 0; step < 16; ++step)
        parameters[(size_t) step] = processor.apvts.getParameter (idFor (step));

    const auto length = juce::jlimit (1, 16, loopLength);
    std::array<float, 16> units {};
    for (int step = 0; step < 16; ++step)
        units[(size_t) step] = parameters[(size_t) step] != nullptr ? parameters[(size_t) step]->getValue() : 0.0f;

    if (tool == LaneTool::copy)
    {
        laneClipboard().units = units;
        laneClipboard().full = true;
        return;
    }

    auto next = units;
    switch (tool)
    {
        case LaneTool::reset:
            for (int step = 0; step < 16; ++step)
                if (parameters[(size_t) step] != nullptr)
                    next[(size_t) step] = parameters[(size_t) step]->getDefaultValue();
            break;
        case LaneTool::randomise:
            for (int step = 0; step < length; ++step)
                next[(size_t) step] = laneRandom().nextFloat();
            break;
        case LaneTool::shiftLeft:
            for (int step = 0; step < length; ++step)
                next[(size_t) step] = units[(size_t) ((step + 1) % length)];
            break;
        case LaneTool::shiftRight:
            for (int step = 0; step < length; ++step)
                next[(size_t) step] = units[(size_t) ((step + length - 1) % length)];
            break;
        case LaneTool::rampUp:
        case LaneTool::rampDown:
            for (int step = 0; step < length; ++step)
            {
                const auto t = length > 1 ? (float) step / (float) (length - 1) : 1.0f;
                next[(size_t) step] = tool == LaneTool::rampUp ? t : 1.0f - t;
            }
            break;
        case LaneTool::paste:
            if (! laneClipboard().full)
                return;
            next = laneClipboard().units;
            break;
        case LaneTool::copy:
            break;
    }

    const char* const names[] { "", "Reset", "Randomise", "Shift left", "Shift right", "Ramp up", "Ramp down", "Copy", "Paste" };
    processor.performEdit (juce::String (names[(int) tool]) + " " + laneName + " lane", [&parameters, &next, &units]
    {
        for (size_t step = 0; step < 16; ++step)
            if (auto* parameter = parameters[step]; parameter != nullptr && std::abs (next[step] - units[step]) > 1.0e-6f)
            {
                parameter->beginChangeGesture();
                HandEdit::set (*parameter, juce::jlimit (0.0f, 1.0f, next[step]));
                parameter->endChangeGesture();
            }
    });
}

// The UI test's hook: while set, a lane's menu is only noted (its name), not shown.
inline juce::String*& laneMenuProbe()
{
    static juce::String* probe = nullptr;
    return probe;
}

// The lane's menu, at the pointer.
inline void showLaneMenu (IlanaSynthAudioProcessor& processor, juce::Component& lanes, std::function<juce::String (int)> idFor,
                          int loopLength, const juce::String& laneName)
{
    if (auto* probe = laneMenuProbe())
    {
        *probe = laneName;
        return;
    }

    juce::PopupMenu menu;
    menu.addSectionHeader (laneName);
    menu.addItem ((int) LaneTool::reset, "Reset");
    menu.addItem ((int) LaneTool::randomise, "Randomise");
    menu.addItem ((int) LaneTool::shiftLeft, "Shift left");
    menu.addItem ((int) LaneTool::shiftRight, "Shift right");
    menu.addItem ((int) LaneTool::rampUp, "Ramp up");
    menu.addItem ((int) LaneTool::rampDown, "Ramp down");
    menu.addSeparator();
    menu.addItem ((int) LaneTool::copy, "Copy");
    menu.addItem ((int) LaneTool::paste, "Paste", laneClipboard().full);
    juce::Component::SafePointer<juce::Component> safe (&lanes);
    MenuLook::show (menu, IlanaTheme::menuOptions (&lanes).withMousePosition(),
                        [&processor, safe, idFor, loopLength, laneName] (int result)
                        {
                            if (result <= 0 || safe == nullptr)
                                return;
                            applyLaneTool (processor, idFor, loopLength, (LaneTool) result, laneName);
                            safe->repaint();
                        });
}
} // namespace GenerativeWidgets

// SEQ's fixed colours (UI review 31, item 40): each lane its own, used for
// its name, bars and the knobs that belong to it, and each GENERATE box its
// own, as the FX rows have theirs. Taken from the section colour swatches
// (SectionColours::swatches), not a new palette; the skin's accent stays for
// what is lit or playing.
namespace SeqColours
{
inline juce::Colour swatch (int index) { return juce::Colour (SectionColours::swatches[(size_t) index]); }
inline juce::Colour velocity()   { return swatch (10); } // copper
inline juce::Colour stepLength() { return swatch (1); }  // gold
inline juce::Colour pitch()      { return swatch (4); }  // ice
inline juce::Colour euclid()     { return swatch (3); }  // green
inline juce::Colour chance()     { return swatch (2); }  // lime
inline juce::Colour range()      { return swatch (6); }  // periwinkle
inline juce::Colour ratchet()    { return swatch (8); }  // violet
inline juce::Colour snap()       { return swatch (5); }  // blue
inline juce::Colour strum()      { return swatch (7); }  // purple
inline juce::Colour spray()      { return swatch (9); }  // rose
} // namespace SeqColours

// The step lanes' one look (ilana's picture of 2026-12-24): lanes from edge to edge of their card, filled bars under a
// bright cap, the step that plays capped in white on a lit column, a quiet number over each step.
namespace StepLook
{
inline constexpr float side = 8.0f, gutter = 50.0f, rulerTop = 4.0f, rulerHeight = 15.0f, lanesTop = 24.0f, lanesFoot = 10.0f, laneGap = 14.0f, barGap = 4.0f;

inline juce::Rectangle<float> ruler (const juce::Component& c) { return { side, rulerTop, (float) c.getWidth() - 2.0f * side, rulerHeight }; }

// The lanes' area shared out by height.
template <size_t count>
std::array<juce::Rectangle<float>, count> lanes (const juce::Component& c, const std::array<float, count>& shares)
{
    std::array<juce::Rectangle<float>, count> result;
    const auto width = (float) c.getWidth() - 2.0f * side;
    const auto room = juce::jmax (10.0f, (float) c.getHeight() - lanesTop - lanesFoot - laneGap * (float) (count - 1));
    auto y = lanesTop;
    for (size_t i = 0; i < count; ++i)
    {
        result[i] = { side, y, width, room * shares[i] };
        y += result[i].getHeight() + laneGap;
    }
    return result;
}

inline juce::Rectangle<float> column (int step, juce::Rectangle<float> lane, int steps = 16)
{
    const auto width = (lane.getWidth() - gutter) / (float) steps;
    return { lane.getX() + gutter + (float) step * width, lane.getY(), width, lane.getHeight() };
}

inline void paintNumber (juce::Graphics& g, int step, juce::Rectangle<float> cell, juce::Colour playingColour, bool playing, float alpha)
{
    const auto strong = playing || step % 4 == 0;
    g.setColour ((playing ? playingColour : step % 4 == 0 ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3).withMultipliedAlpha (alpha));
    g.setFont (IlanaTheme::font (13.4f, strong));
    g.drawText (juce::String (step + 1), cell, juce::Justification::centred, false);
}

// The lit column under the step that plays, and a line at every fourth step.
inline void paintColumn (juce::Graphics& g, juce::Rectangle<float> full)
{
    g.setColour (juce::Colours::white.withAlpha (0.05f));
    g.fillRect (full);
}

inline void paintName (juce::Graphics& g, juce::Rectangle<float> lane, const juce::String& name, juce::Colour colour, const juce::String& top, const juce::String& foot)
{
    g.setColour (colour);
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::minInteractive, true));
    g.drawText (name, lane.withWidth (gutter + 8.0f), juce::Justification::centredLeft, false);
    g.setColour (IlanaTheme::Ui::text3);
    g.setFont (IlanaTheme::font (12.4f));
    const auto marks = lane.withWidth (gutter - 8.0f);
    g.drawText (top, marks.withHeight (10.0f), juce::Justification::centredRight, false);
    g.drawText (foot, marks.withTop (lane.getBottom() - 9.0f), juce::Justification::centredRight, false);
}

// A bar from the foot of its cell, `unit` of its height.
inline void paintBar (juce::Graphics& g, juce::Rectangle<float> cell, float unit, juce::Colour colour, bool playing, float alpha)
{
    const auto bar = cell.withTop (cell.getBottom() - juce::jmax (3.0f, cell.getHeight() * unit));
    g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.5f * alpha), 0.0f, bar.getY(), colour.withAlpha (0.14f * alpha), 0.0f, bar.getBottom(), false));
    g.fillRoundedRectangle (bar, 4.0f);
    g.setColour ((playing ? juce::Colours::white : colour).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (bar.withHeight (3.0f), 1.5f);
}

// What a step holds, read over its bar while the pointer is on it.
inline void paintReadout (juce::Graphics& g, juce::Rectangle<float> cell, float barTop, const juce::String& text)
{
    const auto y = barTop - 16.0f >= cell.getY() - 4.0f ? barTop - 16.0f : barTop + 5.0f;
    g.setColour (IlanaTheme::Ui::text);
    g.setFont (IlanaTheme::font (13.4f, true));
    g.drawText (text, juce::Rectangle<float> (cell.getX() - 6.0f, y, cell.getWidth() + 12.0f, 14.0f), juce::Justification::centred, false);
}
} // namespace StepLook

// The octave SNAP TO KEY keeps: the notes in the key lit. A click makes that note the root.
class ScaleKeysView : public juce::Component,
                      public juce::SettableTooltipClient,
                      private IlanaAnim::FrameTimer
{
public:
    explicit ScaleKeysView (IlanaSynthAudioProcessor& processor) : processorRef (processor)
    {
        setTooltip ("Key\nThe notes in the key are lit. Click a note to make it the root.");
        startTimerHz (8);
    }

    void paint (juce::Graphics& g) override
    {
        const auto scale = juce::roundToInt (GenerativeWidgets::read (processorRef, "gen_scale"));
        const auto root = juce::roundToInt (GenerativeWidgets::read (processorRef, "gen_root"));
        const auto on = scale > 0;
        for (const auto black : { false, true })
            for (int note = 0; note < 12; ++note)
            {
                if (juce::MidiMessage::isMidiNoteBlack (note) != black)
                    continue;
                const auto lit = on && Scales::contains (note, scale, root);
                const auto key = keyBounds (note);
                if (black)
                {
                    g.setColour (IlanaTheme::Ui::panel);
                    g.fillRoundedRectangle (key.expanded (1.5f), 3.5f);
                }
                g.setColour (lit ? (black ? SeqColours::snap().brighter (0.45f) : SeqColours::snap()) : black ? IlanaTheme::Ui::well : IlanaTheme::Ui::raised.brighter (0.06f));
                g.fillRoundedRectangle (key, black ? 2.5f : 3.0f);
                if (note == hovered)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.18f));
                    g.fillRoundedRectangle (key, 3.0f);
                }
            }
    }

    void mouseMove (const juce::MouseEvent& event) override { setHovered (noteAt (event.position)); }
    void mouseExit (const juce::MouseEvent&) override { setHovered (-1); }
    void mouseUp (const juce::MouseEvent& event) override
    {
        if (const auto note = noteAt (event.position); note >= 0 && ! event.mods.isPopupMenu())
            processorRef.performEdit ("Snap to key root", [this, note] { GenerativeWidgets::write (processorRef, "gen_root", (float) note); });
    }

    juce::Rectangle<float> keyBounds (int note) const
    {
        static constexpr int whiteBefore[] { 0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6 };
        const auto width = (float) getWidth() / 7.0f, height = (float) getHeight();
        if (juce::MidiMessage::isMidiNoteBlack (note))
            return juce::Rectangle<float> (width * 0.52f, height * 0.59f).withPosition ((float) whiteBefore[note] * width - width * 0.26f, 0.0f);
        return juce::Rectangle<float> ((float) whiteBefore[note] * width, 0.0f, width, height).reduced (1.0f, 0.0f);
    }

private:
    int noteAt (juce::Point<float> position) const
    {
        for (const auto black : { true, false })
            for (int note = 0; note < 12; ++note)
                if (juce::MidiMessage::isMidiNoteBlack (note) == black && keyBounds (note).contains (position))
                    return note;
        return -1;
    }
    void setHovered (int note)
    {
        if (std::exchange (hovered, note) != note)
            repaint();
    }
    void timerCallback() override
    {
        const auto now = juce::roundToInt (GenerativeWidgets::read (processorRef, "gen_scale")) * 12 + juce::roundToInt (GenerativeWidgets::read (processorRef, "gen_root"));
        if (std::exchange (shown, now) != now)
            repaint();
    }

    IlanaSynthAudioProcessor& processorRef;
    int hovered = -1, shown = -1;
};

// An on switch for a part whose off is a choice (review 6, I6-30):
// GENERATE's SNAP TO KEY (SCALE Off) and STRUM (DIRECTION Off). Off sets
// the choice to its first entry; on brings back the last other entry (or
// `firstOn`). One undo step per click; the menu stays the way to pick.
class ChoiceSwitch : public juce::Component,
                     public juce::SettableTooltipClient,
                     private juce::Timer
{
public:
    ChoiceSwitch (IlanaSynthAudioProcessor& processor, const juce::String& parameterId, int firstOn, const juce::String& what)
        : processorRef (processor), id (parameterId), remembered (firstOn), name (what)
    {
        button.getProperties().set ("switch", true);
        button.onClick = [this] { toggle(); };
        button.setTooltip (what + " on / off");
        setTooltip (button.getTooltip());
        addAndMakeVisible (button);
        sync();
        startTimerHz (10);
    }

    bool isOn() const { return current() > 0; }
    // The choice a click on the switch brings back (the last one that was on).
    int getRemembered() const { return remembered; }

    juce::TextButton& getButton() { return button; }

    void toggle()
    {
        const auto now = current();

        if (now > 0)
            remembered = now;

        processorRef.performEdit (name + (now > 0 ? " off" : " on"),
                                  [this, now] { GenerativeWidgets::write (processorRef, id, now > 0 ? 0.0f : (float) remembered); });
        sync();
    }

    // Just the pill, filling its bounds (a card's own switch: PageLook::switchIn).
    void setBare()
    {
        bare = true;
        button.getProperties().set ("switchHeight", 12.0f);
        resized();
    }

    // Laid out like a ToggleControl's bare switch: 13 px of label space,
    // then the pill.
    void resized() override
    {
        auto area = getLocalBounds();
        if (bare)
        {
            button.setBounds (area);
            return;
        }
        area.removeFromTop (13);
        button.setBounds (area.removeFromTop (juce::jmin (24, juce::jmax (16, area.getHeight()))));
    }

private:
    int current() const { return juce::roundToInt (GenerativeWidgets::read (processorRef, id)); }

    void sync()
    {
        const auto now = current();

        if (now > 0)
            remembered = now;

        // The button's own state: the look-and-feel's shared animator
        // slides the switch to it (it used to jump).
        if (button.getToggleState() != (now > 0))
        {
            button.setToggleState (now > 0, juce::dontSendNotification);
            button.repaint();
        }
    }

    void timerCallback() override { sync(); }

    IlanaSynthAudioProcessor& processorRef;
    juce::String id;
    int remembered = 1;
    juce::String name;
    juce::TextButton button;
    bool bare = false;
};

// The Euclidean rhythm as a ring: one dot per step, hits lit, the step
// playing now ringed, and E(hits, steps) in the middle. Drag up or down on
// the ring to change the hits; drag sideways to rotate.
class EuclidDisplay : public juce::Component,
                      public juce::SettableTooltipClient,
                      private IlanaAnim::FrameTimer
{
public:
    EuclidDisplay (IlanaSynthAudioProcessor& processor, juce::Colour colourIn)
        : processorRef (processor), colour (colourIn)
    {
        setTooltip ("Euclidean rhythm. Drag up or down to change the hits, sideways to rotate.");
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        using GenerativeWidgets::read;
        const auto bounds = getLocalBounds().toFloat();
        IlanaTheme::paintWell (g, *this, bounds, 6.0f);

        const auto on = read (processorRef, "euc_on") > 0.5f;
        const auto steps = juce::jlimit (2, 32, juce::roundToInt (read (processorRef, "euc_steps")));
        const auto hits = juce::jlimit (0, 32, juce::roundToInt (read (processorRef, "euc_hits")));
        const auto rotate = juce::jlimit (0, 31, juce::roundToInt (read (processorRef, "euc_rotate")));
        const auto current = processorRef.getEuclidDisplayStep();

        // The ring on the left, a flat strip of the same steps on the right.
        auto area = bounds.reduced (18.0f, 12.0f);
        const auto ringArea = area.removeFromLeft (juce::jmin (area.getHeight(), area.getWidth() * 0.42f));
        area.removeFromLeft (28.0f);

        const auto centre = ringArea.getCentre();
        const auto radius = ringArea.getHeight() * 0.5f - 7.0f;
        const auto dot = juce::jlimit (3.0f, 7.0f, radius * 6.0f / (float) steps);

        // A short tick inside every step.
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        for (int step = 0; step < steps; ++step)
            g.drawLine (juce::Line<float> (pointOnRing (centre, radius * 0.8f, step, steps), pointOnRing (centre, radius, step, steps)), 0.8f);

        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.drawEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre), 1.0f);

        // The polygon joining the hits.
        juce::Path polygon;
        auto first = true;

        for (int step = 0; step < steps; ++step)
        {
            if (! euclidHit (step, hits, steps, rotate))
                continue;

            const auto point = pointOnRing (centre, radius, step, steps);

            if (first)
                polygon.startNewSubPath (point);
            else
                polygon.lineTo (point);

            first = false;
        }

        if (! first)
        {
            polygon.closeSubPath();
            g.setColour (colour.withAlpha (on ? 0.12f : 0.05f));
            g.fillPath (polygon);
            g.setColour (colour.withAlpha (on ? 0.5f : 0.2f));
            g.strokePath (polygon, juce::PathStrokeType (1.2f));
        }

        for (int step = 0; step < steps; ++step)
        {
            const auto point = pointOnRing (centre, radius, step, steps);
            const auto hit = euclidHit (step, hits, steps, rotate);
            const auto playing = on && step == current;
            const auto circle = juce::Rectangle<float> (dot * 2.0f, dot * 2.0f).withCentre (point);

            if (playing)
            {
                g.setColour (colour.withAlpha (hit ? 0.4f : 0.2f));
                g.fillEllipse (circle.expanded (dot * 0.9f));
            }

            g.setColour (hit ? colour.withAlpha (on ? 1.0f : 0.45f) : juce::Colours::white.withAlpha (0.12f));
            g.fillEllipse (circle);

            if (step == 0)
            {
                g.setColour (juce::Colours::white.withAlpha (0.6f));
                g.drawEllipse (circle.expanded (2.0f), 1.0f);
            }
        }

        g.setColour (juce::Colours::white.withAlpha (on ? 0.85f : 0.4f));
        g.setFont (IlanaTheme::font (juce::jlimit (IlanaTheme::TextSize::tiny, 16.5f, radius * 0.35f), true));
        g.drawText ("E(" + juce::String (hits) + "," + juce::String (steps) + ")",
                    juce::Rectangle<float> (radius * 1.6f, 18.0f).withCentre (centre.translated (0.0f, -4.0f)),
                    juce::Justification::centred);

        if (rotate != 0)
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            g.drawText ("+" + juce::String (rotate), juce::Rectangle<float> (radius, 14.0f).withCentre (centre.translated (0.0f, 11.0f)),
                        juce::Justification::centred);
        }

        // The strip: every step in a row, hits tall, under the same step
        // ruler as the arp's and PROB SEQ's (review 8, I8-23): numbers over
        // their steps, every fourth stronger (every fourth only when the
        // steps are narrow), the step playing in the colour.
        // (The gap row below it (N16-8) is part of the block, so the block stands in the well's middle.)
        // (In a tall pane the bars take its height: the step numbers above them at the pane's top, the gaps under
        // them at its foot, no empty band above or below; they used half of it, UI review 31, item 22.)
        constexpr float numbersAbove = 17.0f, gapsBelow = 62.0f;
        const auto strip = area.getHeight() >= 200.0f
                               ? area.withTrimmedTop (numbersAbove).withTrimmedBottom (gapsBelow)
                               : area.withSizeKeepingCentre (area.getWidth(), juce::jlimit (juce::jmin (area.getHeight(), 46.0f),
                                                                                            juce::jmax (0.0f, area.getHeight() - 22.0f),
                                                                                            area.getHeight() * 0.5f));
        const auto width = strip.getWidth() / (float) steps;

        if (strip.getY() - 17.0f >= area.getY())
        {
            const auto every = width >= 16.0f ? 1 : 4;

            for (int step = 0; step < steps; step += every)
            {
                StepLook::paintNumber (g, step, juce::Rectangle<float> (strip.getX() + (float) step * width, strip.getY() - 19.0f, juce::jmax (width, 16.0f), 15.0f),
                                       colour, on && step == current, on ? 1.0f : 0.6f);
            }
        }

        for (int step = 0; step < steps; ++step)
        {
            const auto cell = juce::Rectangle<float> (strip.getX() + (float) step * width, strip.getY(), width, strip.getHeight())
                                  .reduced (juce::jmin (StepLook::barGap, width * 0.12f), 0.0f);
            const auto hit = euclidHit (step, hits, steps, rotate);
            const auto playing = on && step == current;
            if (playing)
                StepLook::paintColumn (g, juce::Rectangle<float> (strip.getX() + (float) step * width, 0.0f, width, (float) getHeight()));
            if (hit)
                StepLook::paintBar (g, cell, 1.0f, colour, playing, on ? 1.0f : 0.5f);
            else
            {
                g.setColour (juce::Colours::white.withAlpha (playing ? 0.5f : 0.12f));
                g.fillRoundedRectangle (cell.withTop (cell.getBottom() - 3.0f), 1.5f);
            }
        }

        // The rhythm as its gaps (N16-8): under the strip, a bracket from each
        // hit to the next, wrapping round at the end, with the distance in
        // steps: 7 hits in 16 reads 2 3 2 2 3 2 2.
        if (hits > 0 && hits <= steps)
        {
            std::vector<int> hitSteps;

            for (int step = 0; step < steps; ++step)
                if (euclidHit (step, hits, steps, rotate))
                    hitSteps.push_back (step);

            const auto top = strip.getBottom() + 14.0f;

            if (! hitSteps.empty() && top + 30.0f <= area.getBottom() + 40.0f)
            {
                const auto labelFont = IlanaTheme::font (IlanaTheme::TextSize::tiny, true);
                g.setFont (labelFont);
                g.setColour (IlanaTheme::Ui::text3);
                g.drawText ("Steps between hits", juce::Rectangle<float> (strip.getX(), top - 2.0f, strip.getWidth(), 14.0f).toNearestInt(),
                            juce::Justification::centredLeft, false);
                const auto y = top + 28.0f;

                for (size_t k = 0; k < hitSteps.size(); ++k)
                {
                    const auto from = hitSteps[k];
                    const auto next = k + 1 < hitSteps.size() ? hitSteps[k + 1] : hitSteps.front() + steps;
                    const auto gap = next - from;
                    const auto x0 = strip.getX() + ((float) from + 0.5f) * width;
                    // (The last gap runs on past the strip's end, round to the first hit: it stops at the edge.)
                    const auto x1 = juce::jmin (strip.getRight() - width * 0.5f, strip.getX() + ((float) next + 0.5f) * width);
                    const auto wraps = next >= steps;

                    g.setColour (colour.withAlpha (on ? 0.7f : 0.3f));
                    g.fillRect (x0 - 1.0f, y - 5.0f, 2.0f, 10.0f);
                    g.setColour (colour.withAlpha (on ? 0.4f : 0.18f));
                    g.fillRect (x0, y - 0.5f, x1 - x0, 1.0f);

                    if (! wraps)
                    {
                        g.setColour (colour.withAlpha (on ? 0.7f : 0.3f));
                        g.fillRect (x1 - 1.0f, y - 5.0f, 2.0f, 10.0f);
                    }

                    if (x1 - x0 >= 14.0f)
                    {
                        g.setColour (juce::Colours::white.withAlpha (on ? 0.85f : 0.45f));
                        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
                        g.drawText (juce::String (gap), juce::Rectangle<float> (x0, y + 4.0f, x1 - x0, 16.0f).toNearestInt(),
                                    juce::Justification::centred, false);
                    }
                }
            }
        }
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        processorRef.getUndoManager().beginNewTransaction ("Euclid");
        GenerativeWidgets::switchOnIfOff (processorRef, "euc_on");
        dragHits = juce::roundToInt (GenerativeWidgets::read (processorRef, "euc_hits"));
        dragRotate = juce::roundToInt (GenerativeWidgets::read (processorRef, "euc_rotate"));
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        const auto steps = juce::jlimit (2, 32, juce::roundToInt (GenerativeWidgets::read (processorRef, "euc_steps")));
        const auto hits = juce::jlimit (0, steps, dragHits - event.getDistanceFromDragStartY() / 8);
        const auto rotate = ((dragRotate + event.getDistanceFromDragStartX() / 12) % steps + steps) % steps;
        GenerativeWidgets::write (processorRef, "euc_hits", (float) hits);
        GenerativeWidgets::write (processorRef, "euc_rotate", (float) juce::jmin (31, rotate));
    }

private:
    static juce::Point<float> pointOnRing (juce::Point<float> centre, float radius, int step, int steps)
    {
        const auto angle = juce::MathConstants<float>::twoPi * (float) step / (float) steps - juce::MathConstants<float>::halfPi;
        return centre + juce::Point<float> (std::cos (angle), std::sin (angle)) * radius;
    }

    void timerCallback() override
    {
        if (IlanaAnim::showing (*this) && (changeGate.check (processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this))))
            repaint();
    }

    IlanaAnim::ChangeGate changeGate;

    IlanaSynthAudioProcessor& processorRef;
    juce::Colour colour;
    int dragHits = 0, dragRotate = 0;
};

// The probability sequencer's 16 steps in three lanes: CHANCE (bars),
// RANGE (how far above the key a step may land) and RATCHET (1-4 dots).
// Drag in a lane to draw values across steps (Shift-drag draws a straight
// line); double-click resets a step; right-click a lane for its tools.
class ProbSeqEditor : public juce::Component,
                      public juce::SettableTooltipClient,
                      private IlanaAnim::FrameTimer
{
public:
    ProbSeqEditor (IlanaSynthAudioProcessor& processor, juce::Colour colourIn)
        : processorRef (processor), colour (colourIn)
    {
        setTooltip ("Probability sequencer. Drag in CHANCE and RANGE to draw (Shift-drag for a straight line); click RATCHET to "
                    "cycle 1-4 repeats. Double-click a step to reset it. Click a step number to set how many steps loop. "
                    "Right-click a lane for Reset, Randomise, Shift, Ramp, Copy and Paste.");
        startTimerHz (30);
    }

    enum Lane { chance, range, ratchet, numLanes };

    static juce::String idFor (int lane, int step)
    {
        const auto n = juce::String (step + 1);
        return lane == chance ? "pseq_chance" + n : lane == range ? "pseq_range" + n : "pseq_ratchet" + n;
    }

    // Each lane its own colour (UI review 31, item 40).
    static juce::Colour laneColour (int lane)
    {
        return lane == chance ? SeqColours::chance() : lane == range ? SeqColours::range() : SeqColours::ratchet();
    }

    void paint (juce::Graphics& g) override
    {
        using GenerativeWidgets::read;
        const auto bounds = getLocalBounds().toFloat();
        IlanaTheme::paintWell (g, *this, bounds, 6.0f);

        const auto on = read (processorRef, "pseq_on") > 0.5f;
        const auto length = loopLength();
        const auto current = on ? processorRef.getEngineDisplayStep() : -1;
        const auto playingStep = current >= 0 ? current % length : -1;
        const auto mouse = getMouseXYRelative().toFloat();
        const auto hoverLane = isMouseOver() && dragLane < 0 ? laneAt (mouse) : -1;
        const auto hoverStep = hoverLane >= 0 ? stepAt (mouse.x) : -1;

        const auto lanes = laneBounds();
        // (RANGE's numbers are semitones above the held note.)
        const struct { const char *name, *top, *foot; } labels[] { { "CHANCE", "100", "0" }, { "RANGE", "+24", "0" }, { "RATCHET", "", "" } };
        for (int lane = 0; lane < numLanes; ++lane)
            StepLook::paintName (g, lanes[(size_t) lane], labels[lane].name, laneColour (lane).withAlpha (on ? 1.0f : 0.6f), labels[lane].top, labels[lane].foot);

        for (int step = 0; step < 16; ++step)
        {
            const auto active = step < length;
            const auto alpha = (active ? 1.0f : 0.25f) * (on ? 1.0f : 0.5f);
            const auto playing = step == playingStep;
            const auto whole = columnFor (step, rulerBounds()).withY (0.0f).withHeight ((float) getHeight());

            if (playing)
                StepLook::paintColumn (g, whole);
            StepLook::paintNumber (g, step, columnFor (step, rulerBounds()), colour, playing, active ? 1.0f : 0.45f);

            for (int lane = 0; lane < numLanes; ++lane)
            {
                const auto cell = columnFor (step, lanes[(size_t) lane]).reduced (StepLook::barGap, 0.0f);
                const auto value = read (processorRef, idFor (lane, step));
                const auto held = (hoverLane == lane && hoverStep == step) || (dragLane == lane && dragStep == step);
                if (held)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.05f));
                    g.fillRoundedRectangle (cell, 4.0f);
                }

                if (lane == ratchet)
                {
                    // 1-4 blocks stacked from the lane's foot (more blocks, more repeats).
                    const auto repeats = juce::jlimit (1, 4, juce::roundToInt (value));
                    const auto height = (cell.getHeight() - 9.0f) / 4.0f;
                    for (int r = 0; r < repeats; ++r)
                    {
                        g.setColour ((playing ? juce::Colours::white : laneColour (ratchet)).withMultipliedAlpha ((repeats > 1 ? 0.8f : 0.4f) * alpha));
                        g.fillRoundedRectangle (cell.withTop (cell.getBottom() - (float) (r + 1) * height - (float) r * 3.0f).withHeight (height), 2.0f);
                    }
                    continue;
                }

                const auto unit = lane == chance ? juce::jlimit (0.0f, 1.0f, value) : juce::jlimit (0.0f, 1.0f, value / 24.0f);
                StepLook::paintBar (g, cell, unit, laneColour (lane), playing, alpha);
                if (held)
                    StepLook::paintReadout (g, cell, cell.getBottom() - cell.getHeight() * unit,
                                            lane == chance ? juce::String (juce::roundToInt (value * 100.0f)) + "%" : "+" + juce::String (juce::roundToInt (value)) + " st");
            }

            if (step == length - 1 && step < 15)
            {
                // (Where the loop ends.)
                g.setColour (colour.withAlpha (on ? 0.8f : 0.4f));
                g.fillRect (whole.withLeft (whole.getRight() - 1.0f).withTrimmedTop (StepLook::rulerTop).withTrimmedBottom (StepLook::lanesFoot));
            }
            else if (step % 4 == 0 && step > 0)
            {
                g.setColour (juce::Colours::white.withAlpha (0.07f));
                g.fillRect (whole.withWidth (1.0f).withTrimmedTop (22.0f).withTrimmedBottom (6.0f));
            }
        }
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        // Right-click: the lane's tools, never a stroke (UI review 31, item 32).
        if (event.mods.isPopupMenu())
        {
            if (const auto lane = laneAt (event.position); lane >= 0)
                showLaneMenu (lane);
            return;
        }

        processorRef.getUndoManager().beginNewTransaction ("Probability sequencer");
        dragLane = laneAt (event.position);
        dragStep = -1;

        // (A click on a lane's name draws nothing.)
        if (dragLane >= 0 && stepAt (event.position.x) < 0)
        {
            dragLane = -1;
            return;
        }

        if (dragLane >= 0)
            GenerativeWidgets::switchOnIfOff (processorRef, "pseq_on");

        // A step number sets how many steps loop, as on the arp's ruler.
        if (dragLane < 0)
        {
            if (const auto step = stepAt (event.position.x); step >= 0)
                GenerativeWidgets::write (processorRef, "pseq_length", (float) (step + 1));

            return;
        }

        if (dragLane == ratchet)
        {
            if (const auto step = stepAt (event.position.x); step >= 0)
            {
                const auto id = idFor (ratchet, step);
                const auto value = juce::roundToInt (GenerativeWidgets::read (processorRef, id));
                GenerativeWidgets::write (processorRef, id, (float) (value % 4 + 1));
            }

            dragLane = -1;
            return;
        }

        // Shift-drag draws a straight line from here (the steps it leaves go back as they were).
        lineMode = event.mods.isShiftDown();
        lineStart = event.position;
        for (int step = 0; step < 16; ++step)
            before[(size_t) step] = GenerativeWidgets::read (processorRef, idFor (dragLane, step));
        drawBetween (event.position, event.position);
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (dragLane != chance && dragLane != range)
            return;

        if (lineMode)
        {
            restoreOutside (lineStart.x, event.position.x);
            drawBetween (lineStart, event.position);
        }
        else
        {
            drawBetween (lastPosition, event.position);
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        dragLane = dragStep = -1;
        lineMode = false;
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        if (laneAt (event.position) < 0)
            return;

        if (const auto step = stepAt (event.position.x); step >= 0)
        {
            processorRef.performEdit ("Reset prob step", [this, step]
            {
                GenerativeWidgets::write (processorRef, idFor (chance, step), 1.0f);
                GenerativeWidgets::write (processorRef, idFor (range, step), 0.0f);
                GenerativeWidgets::write (processorRef, idFor (ratchet, step), 1.0f);
            });
        }
    }

    // A lane's tool, as its right-click menu runs it (the UI test calls it too).
    void applyLaneTool (int lane, GenerativeWidgets::LaneTool tool)
    {
        const auto which = juce::jlimit (0, (int) numLanes - 1, lane);
        GenerativeWidgets::applyLaneTool (processorRef, [which] (int step) { return idFor (which, step); }, loopLength(), tool, laneName (which));
        repaint();
    }

    // The UI test reaches the lanes through these.
    juce::Point<float> cellCentre (int lane, int step) const
    {
        return columnFor (step, lane < 0 ? rulerBounds() : laneBounds()[(size_t) juce::jlimit (0, 2, lane)]).getCentre();
    }
    juce::Rectangle<float> laneArea (int lane) const { return laneBounds()[(size_t) juce::jlimit (0, 2, lane)]; }
    juce::Rectangle<float> barsArea (int lane) const { return barsOf (laneArea (lane)); }

private:
    static constexpr float labelWidth = StepLook::gutter;

    static juce::String laneName (int lane) { return lane == chance ? "CHANCE" : lane == range ? "RANGE" : "RATCHET"; }

    int loopLength() const { return juce::jlimit (1, 16, juce::roundToInt (GenerativeWidgets::read (processorRef, "pseq_length"))); }

    void showLaneMenu (int lane)
    {
        GenerativeWidgets::showLaneMenu (processorRef, *this, [lane] (int step) { return idFor (lane, step); }, loopLength(), laneName (lane));
    }

    juce::Rectangle<float> rulerBounds() const { return StepLook::ruler (*this); }

    std::array<juce::Rectangle<float>, 3> laneBounds() const { return StepLook::lanes<3> (*this, { 0.5f, 0.32f, 0.18f }); }

    static juce::Rectangle<float> barsOf (juce::Rectangle<float> lane) { return lane; }

    juce::Rectangle<float> columnFor (int step, juce::Rectangle<float> lane) const { return StepLook::column (step, lane); }

    int stepAt (float x) const
    {
        const auto grid = laneBounds()[0].withTrimmedLeft (labelWidth);

        if (x < grid.getX() || x > grid.getRight())
            return -1;

        return juce::jlimit (0, 15, (int) ((x - grid.getX()) / (grid.getWidth() / 16.0f)));
    }

    int laneAt (juce::Point<float> position) const
    {
        const auto lanes = laneBounds();

        if (position.y < rulerBounds().getBottom())
            return -1; // the ruler only reads

        for (int lane = 0; lane < 3; ++lane)
            if (position.y <= lanes[(size_t) lane].getBottom() + StepLook::laneGap * 0.5f)
                return lane;

        return 2;
    }

    // The value at `y` in the dragged lane.
    float valueAt (float y) const
    {
        const auto bars = barsOf (laneBounds()[(size_t) dragLane]);
        const auto unit = juce::jlimit (0.0f, 1.0f, (bars.getBottom() - y) / juce::jmax (1.0f, bars.getHeight()));
        return dragLane == chance ? unit : (float) juce::roundToInt (unit * 24.0f);
    }

    // Draws the dragged lane between two points, so a fast stroke leaves no step out.
    void drawBetween (juce::Point<float> from, juce::Point<float> to)
    {
        if (dragLane != chance && dragLane != range)
            return;

        const auto grid = laneBounds()[0].withTrimmedLeft (labelWidth);
        const auto first = stepAt (juce::jlimit (grid.getX(), grid.getRight(), juce::jmin (from.x, to.x)));
        const auto last = stepAt (juce::jlimit (grid.getX(), grid.getRight(), juce::jmax (from.x, to.x)));

        for (auto step = first; step >= 0 && step <= last; ++step)
        {
            const auto centreX = columnFor (step, laneBounds()[0]).getCentreX();
            const auto t = std::abs (to.x - from.x) < 1.0f ? 1.0f : juce::jlimit (0.0f, 1.0f, (centreX - from.x) / (to.x - from.x));
            GenerativeWidgets::write (processorRef, idFor (dragLane, step), valueAt (from.y + (to.y - from.y) * t));
        }

        dragStep = stepAt (juce::jlimit (grid.getX(), grid.getRight(), to.x));
        lastPosition = to;
        repaint();
    }

    // A straight line's steps outside [a, b] go back to what they were.
    void restoreOutside (float a, float b)
    {
        const auto grid = laneBounds()[0].withTrimmedLeft (labelWidth);
        const auto first = stepAt (juce::jlimit (grid.getX(), grid.getRight(), juce::jmin (a, b)));
        const auto last = stepAt (juce::jlimit (grid.getX(), grid.getRight(), juce::jmax (a, b)));
        for (int step = 0; step < 16; ++step)
            if (step < first || step > last)
                GenerativeWidgets::write (processorRef, idFor (dragLane, step), before[(size_t) step]);
    }

    void timerCallback() override
    {
        if (IlanaAnim::showing (*this) && (changeGate.check (processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this))))
            repaint();
    }

    IlanaAnim::ChangeGate changeGate;

    IlanaSynthAudioProcessor& processorRef;
    juce::Colour colour;
    int dragLane = -1, dragStep = -1;
    bool lineMode = false;
    juce::Point<float> lineStart, lastPosition;
    std::array<float, 16> before {};
};

// The arp's step lanes (review 6, S6-23): VELOCITY, GATE (a share of the
// GATE knob; 0 rests the step, 200 % ties it into the next) and PITCH
// (semitones) for up to 16 steps, over a numbered step ruler. Click a step
// number to set how many steps loop; drag in a lane to draw across steps;
// double-click a step to reset it. The held notes' order (MODE, OCTAVES)
// runs on by itself; the lanes shape each step it lands on. While the arp
// is off the lanes stay editable but step back.
class ArpLanesEditor : public juce::Component,
                       public juce::SettableTooltipClient,
                       private IlanaAnim::FrameTimer
{
public:
    enum Lane { velocity, gate, pitch, numLanes };

    ArpLanesEditor (IlanaSynthAudioProcessor& processor, juce::Colour colourIn)
        : processorRef (processor), colour (colourIn)
    {
        setTooltip (juce::String::fromUTF8 ("Arp step lanes. Drag in VEL (velocity), LENGTH (times the GATE knob's length; 0 rests the step) and PITCH to draw "
                                            "(Shift-drag for a straight line); drawing switches the arp on. Double-click a step to reset it. Click a step number "
                                            "to set how many steps loop. Right-click a lane for Reset, Randomise, Shift, Ramp, Copy and Paste."));
        startTimerHz (30);
    }

    static juce::String idFor (int lane, int step)
    {
        const auto n = juce::String (step + 1);
        return lane == velocity ? "arp_vel" + n : lane == gate ? "arp_len" + n : "arp_pitch" + n;
    }

    // Each lane's value as 0..1 of its height, and back (PITCH is
    // bipolar: 0.5 is no transpose).
    static float toUnit (int lane, float value)
    {
        return lane == velocity ? (value - 1.0f) / 126.0f : lane == gate ? value / 2.0f : (value + 12.0f) / 24.0f;
    }

    static float fromUnit (int lane, float unit)
    {
        unit = juce::jlimit (0.0f, 1.0f, unit);
        return lane == velocity ? (float) juce::roundToInt (1.0f + unit * 126.0f)
             : lane == gate     ? std::round (unit * 40.0f) / 20.0f // 5 % steps
                                : (float) juce::roundToInt (unit * 24.0f - 12.0f);
    }

    static float defaultFor (int lane) { return lane == velocity ? 100.0f : lane == gate ? 1.0f : 0.0f; }

    static juce::String textFor (int lane, float value)
    {
        if (lane == velocity)
            return juce::String (juce::roundToInt (value));

        // LENGTH scales the GATE knob's length (review 9, I9-13: the lane is
        // not a second GATE), in the ratio style.
        if (lane == gate)
            return value < 0.005f ? juce::String ("rest") : juce::String (juce::CharPointer_UTF8 ("\xc3\x97")) + juce::String (value, 2);

        const auto semitones = juce::roundToInt (value);
        return semitones > 0 ? "+" + juce::String (semitones) : juce::String (semitones);
    }

    void paint (juce::Graphics& g) override
    {
        using GenerativeWidgets::read;
        const auto bounds = getLocalBounds().toFloat();
        IlanaTheme::paintWell (g, *this, bounds, 6.0f);

        const auto on = read (processorRef, "arp_on") > 0.5f;
        const auto replaced = read (processorRef, "pseq_on") > 0.5f;
        const auto steps = numSteps();
        const auto engineStep = processorRef.getEngineDisplayStep();
        const auto playingStep = on && ! replaced && engineStep >= 0 ? engineStep % steps : -1;
        // Off (or played over by PROB SEQ) the lanes step back, and off they lose their colour, so a stored pattern
        // never reads as a playing one (S7-19, S10-13).
        const auto alpha = on && ! replaced ? 1.0f : 0.45f;
        const auto ruler = rulerBounds();
        const auto lanes = laneBounds();
        const auto mouse = getMouseXYRelative().toFloat();
        const auto hoverLane = isMouseOver() && dragLane < 0 ? laneAt (mouse) : -1;
        const auto hoverStep = hoverLane >= 0 ? stepAt (mouse.x) : -1;

        const auto times = juce::String (juce::CharPointer_UTF8 ("\xc3\x97")), minus = juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"));
        StepLook::paintName (g, lanes[velocity], "VEL", laneColour (velocity).withAlpha (0.55f + 0.45f * alpha), "127", "1");
        StepLook::paintName (g, lanes[gate], "LENGTH", laneColour (gate).withAlpha (0.55f + 0.45f * alpha), times + "2", "0");
        StepLook::paintName (g, lanes[pitch], "PITCH", laneColour (pitch).withAlpha (0.55f + 0.45f * alpha), "+12", minus + "12");

        for (int step = 0; step < 16; ++step)
        {
            const auto active = step < steps;
            const auto cellAlpha = alpha * (active ? 1.0f : 0.3f);
            const auto playing = step == playingStep;
            const auto whole = columnFor (step, ruler).withY (0.0f).withHeight ((float) getHeight());

            if (playing)
                StepLook::paintColumn (g, whole);
            StepLook::paintNumber (g, step, columnFor (step, ruler), colour, playing, active ? 1.0f : 0.45f);

            for (int lane = 0; lane < numLanes; ++lane)
            {
                const auto cell = columnFor (step, lanes[(size_t) lane]).reduced (StepLook::barGap, 0.0f);
                const auto value = read (processorRef, idFor (lane, step));
                const auto unit = juce::jlimit (0.0f, 1.0f, toUnit (lane, value));
                const auto held = (lane == hoverLane && step == hoverStep) || (lane == dragLane && step == dragStep);
                const auto fill = on ? laneColour (lane) : IlanaTheme::Ui::text2;
                auto top = cell.getBottom() - unit * cell.getHeight();

                if (held)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.05f));
                    g.fillRoundedRectangle (cell, 4.0f);
                }

                if (lane == pitch)
                {
                    // From the middle line, up or down, to a cap at its semitone.
                    const auto middle = cell.getCentreY();
                    const auto moved = std::abs (value) > 0.5f;
                    if (moved)
                    {
                        g.setColour (fill.withMultipliedAlpha (0.2f * cellAlpha));
                        g.fillRoundedRectangle (cell.withTop (juce::jmin (middle, top)).withBottom (juce::jmax (middle, top)), 2.0f);
                    }
                    g.setColour ((playing ? juce::Colours::white : fill).withMultipliedAlpha ((moved ? 1.0f : 0.55f) * cellAlpha));
                    g.fillRoundedRectangle (cell.withTop (top - 2.5f).withHeight (5.0f), 2.5f);
                    top -= 3.0f;
                }
                else if (lane == gate && value < 0.005f)
                {
                    // A rest: a small cross where the bar would be.
                    const auto mark = juce::Rectangle<float> (7.0f, 7.0f).withCentre (cell.getCentre());
                    g.setColour (juce::Colours::white.withAlpha (0.45f * cellAlpha));
                    g.drawLine ({ mark.getTopLeft(), mark.getBottomRight() }, 1.3f);
                    g.drawLine ({ mark.getBottomLeft(), mark.getTopRight() }, 1.3f);
                }
                else
                {
                    StepLook::paintBar (g, cell, unit, fill, playing, cellAlpha);
                }

                if (held)
                    StepLook::paintReadout (g, cell, top, textFor (lane, value));
            }

            if (step == steps - 1 && step < 15)
            {
                // (Where the loop ends.)
                g.setColour (colour.withAlpha (0.8f * alpha));
                g.fillRect (whole.withLeft (whole.getRight() - 1.0f).withTrimmedTop (StepLook::rulerTop).withTrimmedBottom (StepLook::lanesFoot));
            }
            else if (step % 4 == 0 && step > 0)
            {
                g.setColour (juce::Colours::white.withAlpha (0.07f));
                g.fillRect (whole.withWidth (1.0f).withTrimmedTop (22.0f).withTrimmedBottom (6.0f));
            }
        }

        // LENGTH's x1 (the GATE knob's own length) and PITCH's 0, over the bars.
        for (const auto lane : { gate, pitch })
        {
            const auto grid = lanes[(size_t) lane].withTrimmedLeft (labelWidth);
            g.setColour (juce::Colours::white.withAlpha (lane == gate ? 0.08f : 0.12f));
            g.fillRect (grid.getX(), grid.getCentreY() - 0.5f, grid.getWidth(), 1.0f);
        }

        if (! on)
        {
            // The way on, where the eye is: drawing a step switches the ARP on (S13-11).
            const auto font = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::body));
            const juce::String text ("Draw a step to turn the arp on");
            const auto width = juce::GlyphArrangement::getStringWidth (font, text) + 28.0f;
            const auto pill = juce::Rectangle<float> (width, 28.0f).withCentre ({ bounds.getCentreX(), lanes[gate].getY() - StepLook::laneGap * 0.5f });
            g.setColour (IlanaTheme::Ui::raised);
            g.fillRoundedRectangle (pill, 8.0f);
            g.setColour (IlanaTheme::Ui::text);
            g.setFont (font);
            g.drawText (text, pill, juce::Justification::centred, false);
        }
    }

    void mouseMove (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

    // Each lane its own fixed colour for its name, bars and knobs (UI review 31,
    // item 40; they were three shades of the accent).
    juce::Colour laneColour (int lane) const
    {
        return lane == velocity ? SeqColours::velocity() : lane == gate ? SeqColours::stepLength() : SeqColours::pitch();
    }

    // A lane's tool, as its right-click menu runs it (the UI test calls it too).
    void applyLaneTool (int lane, GenerativeWidgets::LaneTool tool)
    {
        const auto which = juce::jlimit (0, (int) numLanes - 1, lane);
        GenerativeWidgets::applyLaneTool (processorRef, [which] (int step) { return idFor (which, step); }, numSteps(), tool, laneName (which));
        repaint();
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        // Right-click on a lane (its name or its bars): the lane's tools, never a
        // stroke (UI review 31, item 32).
        if (event.mods.isPopupMenu())
        {
            if (const auto lane = laneAtY (event.position.y); lane >= 0)
                GenerativeWidgets::showLaneMenu (processorRef, *this, [lane] (int step) { return idFor (lane, step); }, numSteps(), laneName (lane));
            return;
        }

        dragLane = laneAt (event.position);
        dragStep = -1;

        // A step number sets the loop's length.
        if (dragLane < 0)
        {
            if (const auto step = stepAt (event.position.x); step >= 0)
                processorRef.performEdit ("Arp steps", [this, step] { GenerativeWidgets::write (processorRef, "arp_steps", (float) (step + 1)); });

            return;
        }

        processorRef.beginEdit (juce::String ("Arp ") + (dragLane == velocity ? "velocity" : dragLane == gate ? "step length" : "transpose"));
        editOpen = true;
        GenerativeWidgets::switchOnIfOff (processorRef, "arp_on");
        lastPosition = lineStart = event.position;
        // Shift-drag draws a straight line from here; the steps it leaves go back as they were.
        lineMode = event.mods.isShiftDown();
        for (int step = 0; step < 16; ++step)
            before[(size_t) step] = GenerativeWidgets::read (processorRef, idFor (dragLane, step));
        drawAt (event.position, event.position);
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (! editOpen)
            return;

        if (lineMode)
        {
            const auto lane = laneBounds()[(size_t) dragLane];
            const auto first = stepAt (juce::jlimit (lane.getX() + labelWidth, lane.getRight(), juce::jmin (lineStart.x, event.position.x)));
            const auto last = stepAt (juce::jlimit (lane.getX() + labelWidth, lane.getRight(), juce::jmax (lineStart.x, event.position.x)));
            for (int step = 0; step < 16; ++step)
                if (step < first || step > last)
                    GenerativeWidgets::write (processorRef, idFor (dragLane, step), before[(size_t) step]);
            drawAt (lineStart, event.position);
        }
        else
        {
            drawAt (lastPosition, event.position);
        }
        lastPosition = event.position;
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (editOpen)
            processorRef.endEdit();

        editOpen = false;
        lineMode = false;
        dragLane = dragStep = -1;
        repaint();
    }

    ~ArpLanesEditor() override
    {
        if (editOpen)
        {
            processorRef.endEdit();
            editOpen = false;
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        const auto step = stepAt (event.position.x);

        if (step < 0 || laneAt (event.position) < 0)
            return;

        processorRef.performEdit ("Reset arp step", [this, step]
        {
            for (int lane = 0; lane < numLanes; ++lane)
                GenerativeWidgets::write (processorRef, idFor (lane, step), defaultFor (lane));
        });
    }

    // The UI test reaches the cells through these.
    juce::Point<float> cellCentre (int lane, int step) const
    {
        return columnFor (step, lane < 0 ? rulerBounds() : laneBounds()[(size_t) lane]).getCentre();
    }

    juce::Rectangle<float> laneArea (int lane) const { return laneBounds()[(size_t) juce::jlimit (0, 2, lane)]; }

private:
    static constexpr float labelWidth = StepLook::gutter;

    int numSteps() const { return juce::jlimit (1, 16, juce::roundToInt (GenerativeWidgets::read (processorRef, "arp_steps"))); }

    static juce::String laneName (int lane) { return lane == velocity ? "VEL" : lane == gate ? "LENGTH" : "PITCH"; }

    // The lane at `y`, its name column included (-1 on the ruler).
    int laneAtY (float y) const
    {
        if (y < rulerBounds().getBottom() + 1.0f)
            return -1;

        const auto lanes = laneBounds();
        for (int lane = 0; lane < numLanes; ++lane)
            if (y <= lanes[(size_t) lane].getBottom() + StepLook::laneGap * 0.5f)
                return lane;

        return pitch;
    }

    juce::Rectangle<float> rulerBounds() const { return StepLook::ruler (*this); }

    std::array<juce::Rectangle<float>, numLanes> laneBounds() const { return StepLook::lanes<numLanes> (*this, { 0.465f, 0.242f, 0.293f }); }

    static juce::Rectangle<float> columnFor (int step, juce::Rectangle<float> lane) { return StepLook::column (step, lane); }

    int stepAt (float x) const
    {
        const auto grid = rulerBounds().withTrimmedLeft (labelWidth);

        if (x < grid.getX() || x > grid.getRight())
            return -1;

        return juce::jlimit (0, 15, (int) ((x - grid.getX()) / (grid.getWidth() / 16.0f)));
    }

    // -1 for the ruler (and the label column), else the lane under y.
    int laneAt (juce::Point<float> position) const
    {
        if (position.y < rulerBounds().getBottom() + 1.0f || position.x < rulerBounds().getX() + labelWidth)
            return -1;

        const auto lanes = laneBounds();

        for (int lane = 0; lane < numLanes; ++lane)
            if (position.y <= lanes[(size_t) lane].getBottom() + StepLook::laneGap * 0.5f)
                return lane;

        return pitch;
    }

    // Draws the dragged lane between two points, so a fast stroke leaves
    // no step out.
    void drawAt (juce::Point<float> from, juce::Point<float> to)
    {
        if (dragLane < 0)
            return;

        const auto lane = laneBounds()[(size_t) dragLane];
        const auto first = stepAt (juce::jlimit (lane.getX() + labelWidth, lane.getRight(), juce::jmin (from.x, to.x)));
        const auto last = stepAt (juce::jlimit (lane.getX() + labelWidth, lane.getRight(), juce::jmax (from.x, to.x)));

        for (auto step = first; step >= 0 && step <= last; ++step)
        {
            const auto centreX = columnFor (step, lane).getCentreX();
            const auto t = std::abs (to.x - from.x) < 1.0f ? 1.0f : juce::jlimit (0.0f, 1.0f, (centreX - from.x) / (to.x - from.x));
            const auto y = from.y + (to.y - from.y) * t;
            const auto unit = (lane.getBottom() - y) / juce::jmax (1.0f, lane.getHeight());
            GenerativeWidgets::write (processorRef, idFor (dragLane, step), fromUnit (dragLane, unit));
        }

        dragStep = stepAt (juce::jlimit (lane.getX() + labelWidth, lane.getRight(), to.x));
        repaint();
    }

    void timerCallback() override
    {
        const auto signature = processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this)
                             ^ ((juce::uint64) (processorRef.getEngineDisplayStep() + 1) << 44);

        if (IlanaAnim::showing (*this) && changeGate.check (signature))
            repaint();
    }

    IlanaAnim::ChangeGate changeGate;
    IlanaSynthAudioProcessor& processorRef;
    juce::Colour colour;
    int dragLane = -1, dragStep = -1;
    bool editOpen = false, lineMode = false;
    juce::Point<float> lastPosition, lineStart;
    std::array<float, 16> before {};
};

// The note path at a glance (review 6, I6-15): which note stages are on and
// in what order the played keys pass through them, KEYS > SNAP > STRUM >
// SPRAY > the pattern engine > CLIP > VOICES, with how they combine (PROB
// SEQ playing instead of the ARP, EUCLID resting its steps, the pattern
// transposing the clip). A stage of the PATTERN card is a chip that opens
// its tab.
class NoteChainView : public juce::Component,
                      public juce::SettableTooltipClient,
                      private IlanaAnim::FrameTimer
{
public:
    explicit NoteChainView (IlanaSynthAudioProcessor& processor, juce::Colour colourIn)
        : processorRef (processor), colour (colourIn)
    {
        startTimerHz (8);
    }

    // The engine tab a chip opens (0 ARP, 1 EUCLID, 2 PROB SEQ, 3 CLIP).
    std::function<void (int)> onOpenEngine;

    // The tab shown below: while its engine is off, the note says so (the
    // displays only dim: review 7, S7-19, no plate over their data).
    void setShownEngine (int engine)
    {
        if (engine != shownEngine)
        {
            shownEngine = engine;
            repaint();
        }
    }

    struct Stage
    {
        juce::String name;
        int engine = -1;        // the PATTERN tab it opens, or -1
        bool waiting = false;   // on, but another stage plays instead
        bool quiet = false;     // KEYS and VOICES: the ends, not stages
    };

    // The stages that act now, in order, and one line on how they combine.
    std::vector<Stage> stages (juce::String& note) const
    {
        const auto read = [this] (const char* id) { return GenerativeWidgets::read (processorRef, id); };
        const auto arpOn = read ("arp_on") > 0.5f, seqOn = read ("pseq_on") > 0.5f, clipOn = read ("clip_on") > 0.5f;
        const auto euclidOn = read ("euc_on") > 0.5f;
        const auto euclidTarget = juce::roundToInt (read ("euc_target"));
        const auto euclidNotes = euclidOn && euclidTarget == 0;
        const auto scaleOn = juce::roundToInt (read ("gen_scale")) > 0;
        const auto clipHost = juce::roundToInt (read ("clip_mode")) == 1;

        std::vector<Stage> list;
        list.push_back ({ "KEYS", -1, false, true });

        if (scaleOn && read ("gen_snap") > 0.5f)
            list.push_back ({ "SNAP TO KEY" });
        if (juce::roundToInt (read ("spray_strum")) > 0)
            list.push_back ({ "STRUM" });
        if (read ("spray_on") > 0.5f)
            list.push_back ({ "SPRAY" });

        // The engines in their tab order, ARP, EUCLID, PROB SEQ, CLIP, each
        // opening its tab (review 12, S12-4).
        if (arpOn)
            list.push_back ({ "ARP", 0, seqOn });
        if (euclidNotes)
            list.push_back ({ "EUCLID", 1 });
        if (seqOn)
            list.push_back ({ "PROB SEQ", 2 });
        if (clipOn)
            list.push_back ({ clipHost ? "CLIP + HOST" : "CLIP", 3 });

        list.push_back ({ "VOICES", -1, false, true });

        if (euclidOn && euclidTarget != 0)
            list.push_back ({ euclidTarget == 1 ? "EUCLID: STRINGS" : "EUCLID: GATE", 1 });

        const auto engine = seqOn ? juce::String ("PROB SEQ") : arpOn ? juce::String ("ARP") : juce::String();
        const bool engineOn[] { arpOn, euclidOn, seqOn, clipOn };
        const char* const offNotes[] { "",
                                       "EUCLID is off: drag to switch it on.",
                                       "PROB SEQ is off: draw to switch it on.",
                                       "CLIP is off: switch it on in its tab." };

        // The order follows the chain: how the stages combine, the last
        // stage's part last (review 7, S7-37).
        if (juce::isPositiveAndBelow (shownEngine, 4) && ! engineOn[shownEngine])
            note = offNotes[shownEngine];
        else if (seqOn && arpOn)
            note = "PROB SEQ replaces the ARP.";
        else if (euclidNotes && engine.isNotEmpty() && clipOn && ! clipHost)
            note = "EUCLID gates; steps transpose CLIP.";
        else if (euclidNotes && clipOn && ! clipHost)
            note = "EUCLID's hits trigger the clip.";
        else if (euclidNotes && engine.isNotEmpty())
            note = "EUCLID rests " + engine + "'s steps.";
        else if (euclidNotes)
            note = "EUCLID plays the held chord.";
        else if (clipOn && ! clipHost && engine.isNotEmpty())
            note = engine + " transposes the clip.";
        else if (clipOn && ! clipHost)
            note = "A held key plays the clip.";
        else if (clipOn)
            note = "The clip plays with the host.";
        else if (euclidOn && euclidTarget == 1)
            note = "EUCLID re-strikes the strings.";
        else if (euclidOn)
            note = "EUCLID drives the Trance Gate.";
        else if (engine.isEmpty())
            note = "No pattern engine is on.";
        else if (seqOn)
            note = "Each step rolls its chance.";
        else
            note = "The ARP plays held keys.";

        return list;
    }

    void paint (juce::Graphics& g) override
    {
        juce::String note;
        const auto list = stages (note);
        chips.clear();
        // The path as a quiet sentence at the right of its line ("Keys to arp to voices"); an engine's word opens its
        // tab, one that waits for another is struck through. What to do comes first while the shown engine is off.
        const auto f = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::minInteractive));
        g.setFont (f);
        struct Word { juce::String text; int engine; bool waiting; };
        std::vector<Word> words;
        if (note.contains (" is off"))
            words.push_back ({ note, -1, false });
        else
            for (size_t i = 0; i < list.size(); ++i)
            {
                if (i > 0)
                    words.push_back ({ list[i].name.startsWith ("EUCLID:") ? " and " : " to ", -1, false });
                words.push_back ({ i == 0 ? "Keys" : list[i].name.toLowerCase(), list[i].engine, list[i].waiting });
            }
        auto total = 0.0f;
        for (const auto& word : words)
            total += juce::GlyphArrangement::getStringWidth (f, word.text);
        const auto mouse = getMouseXYRelative().toFloat();
        auto x = juce::jmax (0.0f, (float) getWidth() - total);
        for (const auto& word : words)
        {
            const auto width = juce::GlyphArrangement::getStringWidth (f, word.text);
            const auto area = juce::Rectangle<float> (x, 0.0f, width, (float) getHeight());
            const auto hovered = word.engine >= 0 && isMouseOver() && area.contains (mouse);
            g.setColour (hovered ? IlanaTheme::Ui::text : word.engine >= 0 && ! word.waiting ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3);
            g.drawText (word.text, area.withWidth (width + 2.0f), juce::Justification::centredLeft, false);
            if (word.waiting)
                g.fillRect (area.withHeight (1.0f).withY (area.getCentreY()));
            if (word.engine >= 0)
                chips.push_back ({ area, word.engine });
            x += width;
        }

        // The whole path in words, for the tooltip.
        juce::StringArray names;
        for (const auto& stage : list)
            names.add (stage.waiting ? "(" + stage.name + ", waiting)" : stage.name);
        setTooltip ("The note path: " + names.joinIntoString (" > ") + (note.isNotEmpty() ? ".\n" + note + "." : ".")
                    + "\nClick a pattern engine to open its tab.");
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        for (const auto& [chip, engine] : chips)
            if (engine >= 0 && chip.contains (event.position) && onOpenEngine != nullptr)
            {
                onOpenEngine (engine);
                return;
            }
    }

    void mouseMove (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

private:
    void timerCallback() override
    {
        if (IlanaAnim::showing (*this) && changeGate.check (processorRef.getUiEpoch()))
            repaint();
    }

    IlanaAnim::ChangeGate changeGate;
    IlanaSynthAudioProcessor& processorRef;
    juce::Colour colour;
    int shownEngine = -1;
    std::vector<std::pair<juce::Rectangle<float>, int>> chips;
};
