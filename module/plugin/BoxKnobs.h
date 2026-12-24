// ilanaModule: the controls on a box's card, after ilanaSynth's new PLAY look:
// a knob as a ring with its value inside (or as a line, or as a row of text),
// a menu as plain text with a small arrow, a switch row, a row of step bars.
#pragma once

#include "Catalog.h"
#include "PressCombo.h"

#include "gui/IlanaLookAndFeel.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace ilm
{
namespace BoxLook
{
// The card (picked mockup "Snap together"): one neutral panel for every box,
// colour only where it says something.
inline const juce::Colour panel { 0xff191b21 };
inline const juce::Colour screen { 0xff0a0b0e };   // the picture
inline const juce::Colour track { 0xff2b303a };
inline const juce::Colour audio { 0xffe6d8bf };    // sound: cables and seams
constexpr float corner = 11.0f, cornerTouching = 2.0f;

// A small arrow, pointing down.
inline void paintArrow (juce::Graphics& g, juce::Point<float> c, float half, juce::Colour colour)
{
    juce::Path p;
    p.startNewSubPath (c.x - half, c.y - half * 0.5f);
    p.lineTo (c.x, c.y + half * 0.5f);
    p.lineTo (c.x + half, c.y - half * 0.5f);
    g.setColour (colour);
    g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

// The on / off switch: the accent when on, grey when off (ilana's call).
inline void paintSwitch (juce::Graphics& g, juce::Rectangle<float> r, bool on)
{
    g.setColour (on ? IlanaTheme::accent() : track.brighter (0.12f));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (on ? juce::Colours::white : IlanaTheme::Ui::text3);
    const float d = r.getHeight() - 4.0f;
    g.fillEllipse (juce::Rectangle<float> (d, d).withCentre ({ on ? r.getRight() - r.getHeight() * 0.5f : r.getX() + r.getHeight() * 0.5f, r.getCentreY() }));
}

inline juce::Font labelFont() { return juce::Font (IlanaTheme::font (IlanaTheme::TextSize::label)); }
inline juce::Font valueFont() { return juce::Font (IlanaTheme::font (IlanaTheme::TextSize::title, true, true)); }
} // namespace BoxLook

inline bool numericChoices (const ParamDef& p)
{
    if (p.choices.empty() || p.id == "bank") return false; // ("1-8" is a range, not a number)
    for (auto& c : p.choices)
        if (! juce::String (c).containsOnly ("-+0123456789.")) return false;
    return true;
}

inline bool isKnob (const ParamDef& p)
{
    // (a clock division turns like a rate: 1/16)
    return p.kind == ParamKind::Continuous || (p.kind == ParamKind::Choice && (numericChoices (p) || p.id == "div" || p.id.ends_with ("_div")));
}

inline juce::String shortValue (const ParamDef& p, float v)
{
    if (p.kind == ParamKind::Choice && ! p.choices.empty())
    {
        const int i = juce::jlimit (0, (int) p.choices.size() - 1, (int) std::lround (v - p.min));
        return p.choices[(size_t) i];
    }
    if (p.id == "pan" && p.min < 0.0f)
    {
        const int n = juce::roundToInt (100.0f * v / p.max);
        return n == 0 ? juce::String ("C") : (n < 0 ? "L" : "R") + juce::String (std::abs (n));
    }
    if (p.unit == "Hz") return v >= 1000.0f ? juce::String (v / 1000.0f, v >= 10000.0f ? 0 : 1) : juce::String (v, v < 10.0f ? 2 : 0);
    if (p.unit == "s") return v < 1.0f ? juce::String (juce::roundToInt (v * 1000.0f)) : juce::String (v, 1);
    if (p.unit == "ct") return juce::String (juce::roundToInt (v));
    if (p.min >= 0.0f && p.max <= 1.0f) return juce::String (juce::roundToInt (v * 100.0f));
    return juce::String (v, std::abs (v) < 10.0f ? 1 : 0);
}

inline juce::String unitText (const ParamDef& p, float v)
{
    if (p.kind == ParamKind::Choice) return {};
    if (p.unit == "Hz") return v >= 1000.0f ? "kHz" : "Hz";
    if (p.unit == "st") return "st";
    if (p.unit == "s") return v < 1.0f ? "ms" : "s";
    if (p.unit == "ct") return "ct";
    if (p.min >= 0.0f && p.max <= 1.0f) return "%";
    return {};
}

// A modulator on a knob: how far it moves it, in the modulator's colour.
struct ModArc { float depth = 0.0f; juce::Colour colour; };

class Knob : public juce::Slider,
             private juce::Timer
{
public:
    enum class Look { ring, line, row };

    explicit Knob (const ParamDef& d, Look l = Look::ring) : def (d), look (l)
    {
        setSliderStyle (l == Look::line ? juce::Slider::LinearHorizontal : juce::Slider::RotaryHorizontalVerticalDrag);
        setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        const auto* defp = &def;
        juce::NormalisableRange<double> range (def.min, def.max,
            [defp] (double, double, double n) { return (double) defp->denormalise ((float) n); },
            [defp] (double, double, double v) { return (double) defp->normalise ((float) v); },
            [defp] (double, double, double v) { return defp->kind == ParamKind::Continuous ? v : std::round (v); });
        setNormalisableRange (range);
        setDoubleClickReturnValue (true, def.def);
        setPopupDisplayEnabled (false, false, nullptr);
    }
    // A value set from outside (Mutate, a scene, undo) sweeps the arc from
    // where it was over 180 ms (F6); the value itself is already the new one.
    void sweepTo (double v)
    {
        const double was = getValue();
        setValue (v, juce::dontSendNotification);
        if (std::abs (valueToProportionOfLength (v) - valueToProportionOfLength (was)) < 0.01 || ! isShowing()) return;
        sweepFrom = (float) valueToProportionOfLength (was);
        sweepStart = juce::Time::getMillisecondCounterHiRes();
        startTimerHz (60);
    }
    void setMods (std::vector<ModArc> m)
    {
        mods = std::move (m);
        repaint();
    }
    void setFar (bool f) { if (f != zoomedOut) { zoomedOut = f; repaint(); } } // (zoomed out: no numbers)
    juce::String valueText() const { return shortValue (def, (float) getValue()); }

    void paint (juce::Graphics& g) override
    {
        if (look == Look::line) paintLine (g);
        else if (look == Look::row) paintRow (g);
        else paintRing (g);
    }

    static constexpr int room = 5; // round the ring, for the modulators' arcs

private:
    // The place shown now (sweeping: ease out from the old one).
    float shownPosition() const
    {
        const float pos = (float) const_cast<Knob*> (this)->valueToProportionOfLength (getValue());
        if (! isTimerRunning()) return pos;
        const float t = juce::jlimit (0.0f, 1.0f, (float) ((juce::Time::getMillisecondCounterHiRes() - sweepStart) / 180.0));
        return sweepFrom + (pos - sweepFrom) * (1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t));
    }
    float originPosition() { return getMinimum() < 0.0 && getMaximum() > 0.0 ? (float) valueToProportionOfLength (0.0) : 0.0f; }

    // A track, the value's arc with a dot where it rests at nothing, the value
    // inside; each modulator an arc outside it, from the value as far as it goes.
    void paintRing (juce::Graphics& g)
    {
        const auto v = (float) getValue();
        const auto c = getLocalBounds().toFloat().getCentre();
        const float radius = (float) juce::jmin (getWidth(), getHeight()) * 0.5f - (float) room;
        const auto params = getRotaryParameters();
        const float start = params.startAngleRadians, end = params.endAngleRadians;
        const float a0 = start + originPosition() * (end - start), a1 = start + shownPosition() * (end - start);
        const auto colour = findColour (juce::Slider::rotarySliderFillColourId);
        const bool atDefault = std::abs (v - def.def) < 1.0e-4f * juce::jmax (1.0f, std::abs (def.max - def.min));
        const juce::PathStrokeType stroke (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        auto arcTo = [&] (float from, float to, float r)
        {
            juce::Path p;
            p.addCentredArc (c.x, c.y, r, r, 0.0f, juce::jmin (from, to), juce::jmax (from, to) + 0.001f, true);
            return p;
        };
        g.setColour (isMouseOverOrDragging() ? BoxLook::track.brighter (0.15f) : BoxLook::track);
        g.strokePath (arcTo (start, end, radius), stroke);
        g.setColour (zoomedOut && atDefault ? colour.withMultipliedAlpha (0.35f) : colour);
        if (std::abs (a1 - a0) > 0.02f) g.strokePath (arcTo (a0, a1, radius), stroke);
        else g.fillEllipse (juce::Rectangle<float> (3.6f, 3.6f).withCentre (c + juce::Point<float> (std::sin (a1), -std::cos (a1)) * radius));
        float from = a1;
        for (auto& m : mods)
        {
            const float to = juce::jlimit (start, end, from + m.depth * (end - start));
            g.setColour (m.colour);
            g.strokePath (arcTo (from, to, radius + 3.6f), juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            from = std::abs (to - from) > 0.01f ? to : from; // (each from where the last one ends, so all can be seen)
        }
        // Where it was before Mutate / a scene / undo moved it: a ghost dot, fading over 2 s.
        if (isTimerRunning())
        {
            const float age = (float) (juce::Time::getMillisecondCounterHiRes() - sweepStart);
            const float ag = start + sweepFrom * (end - start);
            g.setColour (IlanaTheme::Ui::text.withAlpha (0.5f * juce::jlimit (0.0f, 1.0f, 1.0f - age / 2000.0f)));
            g.drawEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (c + juce::Point<float> (std::sin (ag), -std::cos (ag)) * radius), 1.2f);
        }
        if (zoomedOut) return;
        // (3 px clear of the ring on both sides: a long value takes the next size down)
        const auto unit = unitText (def, v);
        const auto text = shortValue (def, v);
        auto f = BoxLook::valueFont();
        const float inner = 2.0f * (radius - 1.5f - 3.0f);
        if (juce::GlyphArrangement::getStringWidth (f, text) > inner) f = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::body, true, true));
        if (juce::GlyphArrangement::getStringWidth (f, text) > inner) f = juce::Font (IlanaTheme::font (IlanaTheme::TextSize::tiny, true, true));
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (f);
        g.drawText (text, juce::Rectangle<float> (inner + 6.0f, 16.0f).withCentre (c.translated (0.0f, unit.isEmpty() ? 0.0f : -3.5f)), juce::Justification::centred, false);
        if (unit.isNotEmpty())
        {
            g.setColour (IlanaTheme::Ui::text2);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            g.drawText (unit, juce::Rectangle<float> (30.0f, 11.0f).withCentre (c.translated (0.0f, 8.0f)), juce::Justification::centred, false);
        }
    }

    // A thin line with a dot (POSITION under the wave, WARP's amount).
    void paintLine (juce::Graphics& g)
    {
        const auto r = getLocalBounds().toFloat().reduced (4.0f, 0.0f);
        const auto colour = findColour (juce::Slider::rotarySliderFillColourId);
        const float y = r.getCentreY(), x0 = r.getX() + originPosition() * r.getWidth(), x1 = r.getX() + shownPosition() * r.getWidth();
        g.setColour (BoxLook::track);
        g.fillRoundedRectangle (r.withSizeKeepingCentre (r.getWidth(), 3.0f), 1.5f);
        float from = x1;
        for (auto& m : mods)
        {
            const float to = juce::jlimit (r.getX(), r.getRight(), from + m.depth * r.getWidth());
            g.setColour (m.colour);
            g.fillRoundedRectangle (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (from, to), y - 1.5f, juce::jmax (from, to), y + 1.5f), 1.5f);
            from = to;
        }
        g.setColour (colour);
        if (std::abs (x1 - x0) > 0.5f) g.fillRoundedRectangle (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (x0, x1), y - 1.5f, juce::jmax (x0, x1), y + 1.5f), 1.5f);
        const float d = isMouseOverOrDragging() ? 11.0f : 10.0f;
        g.setColour (dotInColour ? colour : IlanaTheme::Ui::text);
        g.fillEllipse (juce::Rectangle<float> (d, d).withCentre ({ x1, y }));
    }

    // The value alone, at the right end of its row (Notes In: Voices 16).
    void paintRow (juce::Graphics& g)
    {
        if (zoomedOut) return;
        g.setColour (isMouseOverOrDragging() ? juce::Colours::white : IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body, true, true));
        const auto unit = unitText (def, (float) getValue());
        g.drawText (valueText() + (unit.isEmpty() ? juce::String() : " " + unit), getLocalBounds(), juce::Justification::centredRight, false);
    }

    void timerCallback() override
    {
        const double age = juce::Time::getMillisecondCounterHiRes() - sweepStart;
        if (age >= 2000.0) stopTimer(); // (the ghost of the old place fades by then)
        else if (age > 200.0 && getTimerInterval() < 50) startTimerHz (15); // (the sweep is over: the fade is slow)
        repaint();
    }

public:
    const ParamDef& def;
    const Look look;
    bool dotInColour = false;

private:
    std::vector<ModArc> mods;
    bool zoomedOut = false;
    float sweepFrom = 0.0f;
    double sweepStart = 0.0;
};

// A menu as plain text and a small arrow ("Low Pass v"): no box round it.
class TextMenu final : public PressCombo
{
public:
    TextMenu() { setColour (juce::ComboBox::textColourId, juce::Colours::transparentBlack); } // (paint() writes it)
    juce::Font face { juce::Font (IlanaTheme::font (IlanaTheme::TextSize::body, true)) };
    juce::Colour colour { IlanaTheme::Ui::text };
    bool alignRight = false, hideText = false;
    static constexpr float arrowRoom = 15.0f;

    float idealWidth() const { return juce::GlyphArrangement::getStringWidth (face, getText()) + arrowRoom + 2.0f; }
    void paint (juce::Graphics& g) override
    {
        if (hideText) return;
        auto r = getLocalBounds().toFloat();
        const float w = juce::jmin (r.getWidth(), idealWidth());
        r = alignRight ? r.removeFromRight (w) : r.removeFromLeft (w);
        const bool over = isMouseOver (true);
        const auto arrow = r.removeFromRight (arrowRoom);
        g.setColour (over ? juce::Colours::white : colour);
        g.setFont (face);
        g.drawText (getText(), r, juce::Justification::centredLeft, true);
        BoxLook::paintArrow (g, { arrow.getCentreX() + 1.0f, arrow.getCentreY() + 0.5f }, 3.2f, over ? juce::Colours::white : IlanaTheme::Ui::text3);
    }
    void paintOverChildren (juce::Graphics&) override {}
    void mouseEnter (const juce::MouseEvent& e) override { PressCombo::mouseEnter (e); repaint(); }
    void mouseExit (const juce::MouseEvent& e) override { PressCombo::mouseExit (e); repaint(); }
};

// A switch row: its name on the labels' left edge and the switch at its right end.
class SwitchRow final : public juce::ToggleButton
{
public:
    using juce::ToggleButton::ToggleButton;
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto r = getLocalBounds().toFloat();
        const auto sw = juce::Rectangle<float> (21.0f, 12.0f).withCentre ({ r.getRight() - 10.5f, r.getCentreY() });
        g.setFont (BoxLook::labelFont());
        g.setColour (over ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.drawText (getButtonText().toUpperCase(), r.withRight (sw.getX() - 4.0f), juce::Justification::centredLeft, true);
        BoxLook::paintSwitch (g, sw, getToggleState());
    }
};

// "fx_gate_step12" -> ("fx_gate_step", 12); not a step -> ("", 0).
inline std::pair<std::string, int> stepOf (const std::string& id)
{
    size_t d = id.size();
    while (d > 0 && std::isdigit ((unsigned char) id[d - 1])) --d;
    // (any numbered run: "step3", "vel3", "gate3"; build() keeps runs of 8 or more)
    if (d == id.size() || d == 0) return { {}, 0 };
    return { id.substr (0, d), std::atoi (id.c_str() + d) };
}

// A row of steps as bars (the Trance Gate's levels, the delay taps, the
// sequencer's notes): one card row instead of 16 knobs. Drag across to draw;
// double-click a bar for its default.
class StepBars final : public juce::Component
{
public:
    StepBars (const KindDef& k, std::vector<int> stepParams, juce::Colour c) : kind (k), params (std::move (stepParams)), tint (c) {}

    std::function<float (int param)> get;
    std::function<void (int param, float value)> set;
    std::function<void()> done;

    int barAt (float x) const
    {
        const float w = (float) getWidth() / (float) params.size();
        return juce::jlimit (0, (int) params.size() - 1, (int) (x / w));
    }
    juce::Rectangle<float> barArea (int i) const
    {
        const float w = (float) getWidth() / (float) params.size();
        return { w * (float) i, 0.0f, w, (float) getHeight() - 12.0f };
    }
    const std::vector<int>& getParams() const { return params; }

    void paint (juce::Graphics& g) override
    {
        for (size_t i = 0; i < params.size(); ++i)
        {
            const auto& def = kind.params[(size_t) params[i]];
            const auto r = barArea ((int) i).reduced (1.5f, 0.0f);
            g.setColour (IlanaTheme::Ui::well);
            g.fillRoundedRectangle (r, 2.0f);
            const float norm = def.normalise (get ? get (params[i]) : def.def);
            const bool bipolar = def.min < 0.0f && def.max > 0.0f;
            const float zero = bipolar ? def.normalise (0.0f) : 0.0f;
            const float top = r.getBottom() - r.getHeight() * std::max (norm, zero), bottom = r.getBottom() - r.getHeight() * std::min (norm, zero);
            g.setColour (tint.withAlpha (i % 4 == 0 ? 0.95f : 0.7f));
            g.fillRect (juce::Rectangle<float> (r.getX(), top, r.getWidth(), std::max (1.5f, bottom - top)));
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            if (i % 4 == 0)
                g.drawText (juce::String ((int) i + 1), juce::Rectangle<float> (r.getX(), r.getBottom() + 1.0f, r.getWidth() * 2.0f, 11.0f), juce::Justification::topLeft, false);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { draw (e); }
    void mouseDrag (const juce::MouseEvent& e) override { draw (e); }
    void mouseUp (const juce::MouseEvent&) override { if (done) done(); }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int i = barAt (e.position.x);
        const auto& def = kind.params[(size_t) params[(size_t) i]];
        if (set) set (params[(size_t) i], def.def);
        if (done) done();
        repaint();
    }

private:
    void draw (const juce::MouseEvent& e)
    {
        const int i = barAt (e.position.x);
        const auto r = barArea (i);
        const auto& def = kind.params[(size_t) params[(size_t) i]];
        const float norm = juce::jlimit (0.0f, 1.0f, (r.getBottom() - e.position.y) / r.getHeight());
        float v = def.denormalise (norm);
        if (def.unit == "st") v = std::round (v); // notes land on semitones
        if (set) set (params[(size_t) i], v);
        repaint();
    }

    const KindDef& kind;
    std::vector<int> params;
    juce::Colour tint;
};

} // namespace ilm
