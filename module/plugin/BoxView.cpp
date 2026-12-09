#include "BoxView.h"
#include "Capture.h"
#include "Mutate.h"
#include "CodePanel.h"
#include "compiler/Split.h"
#include "SampleCache.h"
#include "Dx7Bank.h"
#include <algorithm>
#include <cctype>
#include <map>
#include "Module.h"
#include "gui/AnimationUtils.h"

#include "dsp/SamplePlayer.h"
#include "BoxPictures.h"
#include "PinStyle.h"
#include "Tables.h"

#include "dsp/FmAlgorithms.h"
#include "dsp/LfoCurve.h"
#include "dsp/LfoShape.h"
#include "gui/LfoSimView.h"
#include "dsp/Wavetable.h"
#include "gui/IlanaLookAndFeel.h"
#include "PressCombo.h"
#include "gui/HeldSliderAttachment.h"

#include <cmath>

namespace ilm
{
namespace
{
using namespace IlanaTheme;

const juce::Colour notesColour { 0xff9be15d };
const juce::Colour perNoteColour { 0xfff2b83d };
const juce::Colour onceColour { 0xff3fc7e8 };
const juce::Colour modColour { 0xff9aa7ff };

bool numericChoices (const ParamDef& p)
{
    if (p.choices.empty()) return false;
    for (auto& c : p.choices)
        if (! juce::String (c).containsOnly ("-+0123456789.")) return false;
    return true;
}

bool isKnob (const ParamDef& p)
{
    return p.kind == ParamKind::Continuous || (p.kind == ParamKind::Choice && numericChoices (p));
}

juce::String shortValue (const ParamDef& p, float v)
{
    if (p.kind == ParamKind::Choice && ! p.choices.empty())
    {
        const int i = juce::jlimit (0, (int) p.choices.size() - 1, (int) std::lround (v - p.min));
        return p.choices[(size_t) i];
    }
    if (p.unit == "Hz") return v >= 1000.0f ? juce::String (v / 1000.0f, v >= 10000.0f ? 0 : 1) + "k" : juce::String (v, v < 10.0f ? 2 : 0);
    if (p.unit == "s") return v < 1.0f ? juce::String (juce::roundToInt (v * 1000.0f)) : juce::String (v, 1);
    if (p.unit == "ct") return juce::String (juce::roundToInt (v));
    if (p.min >= 0.0f && p.max <= 1.0f) return juce::String (juce::roundToInt (v * 100.0f));
    return juce::String (v, std::abs (v) < 10.0f ? 1 : 0);
}

juce::String unitText (const ParamDef& p, float v)
{
    if (p.kind == ParamKind::Choice) return {};
    if (p.unit == "Hz") return "Hz";
    if (p.unit == "s") return v < 1.0f ? "ms" : "s";
    if (p.unit == "ct") return "ct";
    if (p.min >= 0.0f && p.max <= 1.0f) return "%";
    return {};
}

// A port name that fits its room at full size: the name, else a fixed short
// form, else nothing (never squeezed, never cut with an ellipsis).
juce::String fittingPortName (const juce::String& name, const juce::Font& f, float room)
{
    auto fits = [&f, room] (const juce::String& t) { return juce::GlyphArrangement::getStringWidth (f, t) + 6.0f <= room; };
    if (fits (name)) return name;
    static const std::pair<const char*, const char*> shorts[] {
        { "MOD WHEEL", "MOD WH" }, { "PRESSURE", "PRESS" }, { "EXPRESSION", "EXPR" }, { "VELOCITY", "VEL" },
        { "POSITION", "POS" }, { "RESTART", "RST" }, { "RESET", "RST" }, { "FREQUENCY", "FREQ" }, { "FEEDBACK", "FDBK" },
        { "CUTOFF", "CUT" }, { "RESONANCE", "RES" }, { "WARP IN", "WARP" }, { "CONTROL", "CTRL" }, { "LEVEL", "LVL" },
        { "RANDOM", "RND" }, { "TRIGGER", "TRIG" }, { "NOTES", "NTS" }, { "PHASE", "PH" }, { "CYCLE", "CYC" },
        { "DECAY", "DEC" }, { "ATTACK", "ATK" }, { "RELEASE", "REL" }, { "SUSTAIN", "SUS" }, { "AMOUNT", "AMT" },
        { "DEPTH", "DPT" }, { "SPREAD", "SPRD" }, { "STRIKE", "STRK" }, { "BEND", "BND" }, { "GATE", "GT" } };
    auto t = name;
    for (auto& [from, to] : shorts) t = t.replace (from, to);
    if (fits (t)) return t;
    // Last resort (a blank port is worse than a terse one): the words' initials, or three letters.
    const auto words = juce::StringArray::fromTokens (name, " ", "");
    juce::String tiny;
    if (words.size() > 1) for (auto& w : words) tiny << w.substring (0, 1);
    else tiny = name.substring (0, 3);
    return fits (tiny) ? tiny : juce::String();
}

// A switch row: its name on the labels' left edge (small caps, as menus'
// names) and a mini switch at the controls' column (switchX), the same
// switch as an effect's power. Pairs share a row, half each.
class SwitchRow : public juce::ToggleButton
{
public:
    using juce::ToggleButton::ToggleButton;
    int switchX = -1; // (-1: right after the name)
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto r = getLocalBounds().toFloat();
        const auto f = juce::Font (font (TextSize::tiny, true).withKerningFactor (0.06f));
        const auto text = getButtonText().toUpperCase();
        const float tw = juce::GlyphArrangement::getStringWidth (f, text);
        const float sx = switchX >= 0 ? (float) switchX : tw + 10.0f;
        g.setFont (f);
        g.setColour (over ? Ui::text2 : Ui::text3);
        g.drawText (text, r.withWidth (juce::jmax (0.0f, sx - 6.0f)), juce::Justification::centredLeft, false);
        const bool on = getToggleState();
        const auto sw = juce::Rectangle<float> (sx, r.getCentreY() - 7.0f, 24.0f, 14.0f);
        const auto tint = findColour (juce::ToggleButton::tickColourId);
        g.setColour (on ? tint.withAlpha (0.35f) : Ui::track);
        g.fillRoundedRectangle (sw, 7.0f);
        g.setColour (on ? tint.brighter (0.4f) : Ui::text3);
        g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ on ? sw.getRight() - 7.0f : sw.getX() + 7.0f, sw.getCentreY() }));
    }
};

// A knob from ilanaSynth's look, with the value written in its cap.
class Knob : public juce::Slider,
             private juce::Timer
{
public:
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
    explicit Knob (const ParamDef& d) : def (d)
    {
        setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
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
    // The mockups' ring: a track, the value arc in the box's colour with a
    // dot at its end, and the value written inside (no pointer line, so the
    // number stays readable).
    void paint (juce::Graphics& g) override
    {
        const auto v = (float) getValue();
        const auto bounds = getLocalBounds().toFloat();
        const auto c = bounds.getCentre();
        const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f - 4.0f;
        const auto params = getRotaryParameters();
        const float start = params.startAngleRadians, end = params.endAngleRadians;
        float pos = (float) valueToProportionOfLength (v);
        if (isTimerRunning()) // (sweeping: ease out from the old place)
        {
            const float t = juce::jlimit (0.0f, 1.0f, (float) ((juce::Time::getMillisecondCounterHiRes() - sweepStart) / 180.0));
            const float e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
            pos = sweepFrom + (pos - sweepFrom) * e;
        }
        const float origin = getMinimum() < 0.0 && getMaximum() > 0.0 ? (float) valueToProportionOfLength (0.0) : 0.0f;
        const float a0 = start + origin * (end - start), a1 = start + pos * (end - start);
        const auto colour = findColour (juce::Slider::rotarySliderFillColourId);
        const bool hover = isMouseOverOrDragging();

        juce::Path track;
        track.addCentredArc (c.x, c.y, radius, radius, 0.0f, start, end, true);
        // (a ring at its default still reads: the track a step brighter than the card)
        g.setColour (Ui::track.interpolatedWith (Ui::text, hover ? 0.2f : 0.14f));
        g.strokePath (track, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (std::abs (a1 - a0) > 0.01f)
        {
            juce::Path arc;
            arc.addCentredArc (c.x, c.y, radius, radius, 0.0f, juce::jmin (a0, a1), juce::jmax (a0, a1), true);
            const bool restingFar = (int) getProperties().getWithDefault ("lod", 0) >= 1 && std::abs (v - def.def) < 1.0e-4f * juce::jmax (1.0f, std::abs (def.max - def.min));
            g.setColour (restingFar ? colour.withMultipliedAlpha (0.35f) : colour);
            g.strokePath (arc, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        // A modulated knob: a thin outer arc from the value as far as the
        // cables can move it, in the mod colour.
        if ((bool) getProperties().getWithDefault ("modOn", false))
        {
            const float depth = (float) getProperties().getWithDefault ("modDepth", 0.0f);
            const float m1 = juce::jlimit (start, end, a1 + depth * (end - start));
            juce::Path mod;
            mod.addCentredArc (c.x, c.y, radius + 4.0f, radius + 4.0f, 0.0f, juce::jmin (a1, m1), juce::jmax (a1, m1) + 0.001f, true);
            g.setColour (modColour);
            g.strokePath (mod, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        const auto dot = c + juce::Point<float> (std::sin (a1), -std::cos (a1)) * radius;
        // Where it was before Mutate / a scene / undo moved it: a ghost dot, fading over 2 s.
        if (isTimerRunning())
        {
            const float age = (float) (juce::Time::getMillisecondCounterHiRes() - sweepStart);
            const float ag = start + sweepFrom * (end - start);
            g.setColour (Ui::text.withAlpha (0.5f * juce::jlimit (0.0f, 1.0f, 1.0f - age / 2000.0f)));
            g.drawEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (c + juce::Point<float> (std::sin (ag), -std::cos (ag)) * radius), 1.2f);
        }
        // Zoomed out, a knob left at its default steps back: what was set stands out.
        const bool far = (int) getProperties().getWithDefault ("lod", 0) >= 1;
        if (far && std::abs (v - def.def) < 1.0e-4f * juce::jmax (1.0f, std::abs (def.max - def.min))) return;
        g.setColour (Ui::text);
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre (dot));

        if ((int) getProperties().getWithDefault ("lod", 0) >= 1) return; // (zoomed out: the ring alone)
        g.setColour (Ui::text);
        g.setFont (font (TextSize::tiny, true, true));
        const auto unit = unitText (def, v);
        g.drawText (shortValue (def, v), juce::Rectangle<float> (radius * 2.0f, 12.0f).withCentre (c.translated (0.0f, unit.isEmpty() ? 0.0f : -3.0f)),
                    juce::Justification::centred, false);
        if (unit.isNotEmpty())
        {
            g.setColour (Ui::text3);
            g.setFont (font (9.0f)); // off-grid: the unit under a value inside a ring
            g.drawText (unit, juce::Rectangle<float> (30.0f, 9.0f).withCentre (c.translated (0.0f, 7.0f)), juce::Justification::centred, false);
        }
    }
    const ParamDef& def;
    float sweepFrom = 0.0f;
    double sweepStart = 0.0;
    void timerCallback() override
    {
        const double age = juce::Time::getMillisecondCounterHiRes() - sweepStart;
        if (age >= 2000.0) stopTimer(); // (the ghost of the old place fades by then)
        else if (age > 200.0 && getTimerInterval() < 50) startTimerHz (15); // (the sweep is over: the fade is slow)
        repaint();
    }
};
} // namespace

struct BoxView::Control
{
    int param = 0;          // -1: a plugin macro knob (not a box knob)
    bool knob = false;
    std::string label;      // macro knobs: their name
    std::unique_ptr<juce::Component> comp;
    std::unique_ptr<HeldSliderAttachment> attachment;
    juce::Rectangle<int> labelArea;
    std::vector<int> steps;  // a step row: its params in order (param = the first)
};

namespace
{
// "fx_gate_step12" -> ("fx_gate_step", 12); not a step -> ("", 0).
std::pair<std::string, int> stepOf (const std::string& id)
{
    size_t d = id.size();
    while (d > 0 && std::isdigit ((unsigned char) id[d - 1])) --d;
    // (any numbered run: "step3", "vel3", "gate3"; build() keeps runs of 8 or more)
    if (d == id.size() || d == 0) return { {}, 0 };
    return { id.substr (0, d), std::atoi (id.c_str() + d) };
}
} // namespace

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
            g.setColour (Ui::well);
            g.fillRoundedRectangle (r, 2.0f);
            const float norm = def.normalise (get ? get (params[i]) : def.def);
            const bool bipolar = def.min < 0.0f && def.max > 0.0f;
            const float zero = bipolar ? def.normalise (0.0f) : 0.0f;
            const float top = r.getBottom() - r.getHeight() * std::max (norm, zero), bottom = r.getBottom() - r.getHeight() * std::min (norm, zero);
            g.setColour (tint.withAlpha (i % 4 == 0 ? 0.95f : 0.7f));
            g.fillRect (juce::Rectangle<float> (r.getX(), top, r.getWidth(), std::max (1.5f, bottom - top)));
            g.setColour (Ui::text3);
            g.setFont (font (TextSize::tiny));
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

juce::Colour BoxView::colourFor (const KindDef& kind)
{
    if (kind.id == "notes_in") return notesColour;
    if (kind.id == "lfo") return juce::Colour (0xff9aa7ff);
    if (kind.id == "env") return juce::Colour (0xff5b8cff);
    if (kind.category == "Oscillators") return juce::Colour (0xfff2b83d);
    if (kind.category == "Filters") return juce::Colour (0xffa47bff);
    if (kind.category == "Effects") return juce::Colour (0xffe39a6b);
    if (kind.category == "Outputs") return onceColour;
    return juce::Colour (0xffc9ced8);
}

BoxView::BoxView (Canvas& c, const ModuleState& state) : canvas (c), id (state.id), kind (findKind (state.kind))
{
    jassert (kind != nullptr);
    addMouseListener (&hover, true);
    perNote = state.perNote;
    userLabel = state.label;
    data = state.data;
    if (kind->takesFile)
    {
        fileButton.setButtonText (fileName());
        fileButton.setTooltip (kind->id == "dx7" ? "The DX7 bank this box plays: click for the DX7's ROM banks or Load..., or drop a .syx bank on the box."
                                                 : "The file this box plays: click for the factory sounds or Load..., or drop a WAV, AIFF, FLAC, SF2 or SFZ on the box.");
        fileButton.onClick = [this] { fileMenu(); };
        addAndMakeVisible (fileButton);
    }
    if (kind->id == "code")
    {
        fileButton.setButtonText ("EDIT CODE");
        fileButton.setTooltip ("Write this box's DSP in Faust (double-click the box too)");
        fileButton.onClick = [this] { openCode(); };
        addAndMakeVisible (fileButton);
        startTimerHz (4); // its status (compiled, or Faust's error)
    }
    for (auto& p : kind->params)
    {
        const auto it = state.params.find (p.id);
        values[p.id] = it != state.params.end() ? it->second : p.def;
    }
    // Every box has a picture (ilana 2026-12-07), but a box with nothing to show.
    hasPicture = true;
    if (kind->id == "env" || kind->id == "lfo" || kind->id == "mseg") startTimerHz (30);
    if ((fxPicture = makeFxPicture (*kind, colourFor (*kind), [this] (int index) { return canvas.getHost().boxMeter (id, index); })) != nullptr)
    {
        for (auto& [pid, v] : values) fxPicture->set (pid, v);
        addAndMakeVisible (fxPicture->component());
    }
    build();
}

BoxView::~BoxView()
{
    removeMouseListener (&hover);
    if (canvas.getHoverBox() == id) canvas.setHoverBox (0);
}

void BoxView::glitch()
{
    if (lod >= 2 || ! hasPicture) return;
    glitchUntil = juce::Time::getMillisecondCounterHiRes() + 150.0;
    repaint();
}

void BoxView::paintOverChildren (juce::Graphics& g)
{
    if (juce::Time::getMillisecondCounterHiRes() >= glitchUntil) return;
    // The picture tears: a few bands slid sideways in the box colour and its opposite.
    const auto card = cardArea();
    const auto pic = juce::Rectangle<float> (card.getX() + 8.0f, card.getY() + (float) header, card.getWidth() - 16.0f, (float) pictureH());
    auto& rnd = juce::Random::getSystemRandom();
    const auto tint = colour();
    const auto other = juce::Colour::fromHSV (std::fmod (tint.getHue() + 0.5f, 1.0f), tint.getSaturation(), tint.getBrightness(), 1.0f);
    for (int i = 0; i < 4; ++i)
    {
        const float y = pic.getY() + rnd.nextFloat() * (pic.getHeight() - 6.0f), h = 1.0f + rnd.nextFloat() * 5.0f;
        const float dx = (rnd.nextFloat() - 0.5f) * 10.0f;
        g.setColour ((i % 2 == 0 ? tint : other).withAlpha (0.4f));
        g.fillRect (juce::Rectangle<float> (pic.getX() + juce::jmax (0.0f, dx), y, pic.getWidth() - std::abs (dx), h));
    }
    g.setColour (Ui::bg.withAlpha (0.35f));
    g.fillRect (pic.withY (pic.getY() + rnd.nextFloat() * pic.getHeight() * 0.8f).withHeight (1.0f));
}

void BoxView::hoverChanged()
{
    if (isMouseOver (true)) canvas.setHoverBox (id);
    else if (canvas.getHoverBox() == id) canvas.setHoverBox (0);
}

void BoxView::build()
{
    voiceMenu = nullptr;
    controls.clear();
    // Step rows (8 or more "...stepN" knobs with one prefix) draw as bars.
    std::map<std::string, std::vector<int>> stepRows;
    for (int p = 0; p < (int) kind->params.size(); ++p)
        if (const auto st = stepOf (kind->params[(size_t) p].id); st.second > 0 && kind->params[(size_t) p].kind == ParamKind::Continuous)
            stepRows[st.first].push_back (p);
    for (auto it = stepRows.begin(); it != stepRows.end();)
        it = it->second.size() >= 8 ? std::next (it) : stepRows.erase (it);
    for (int p = 0; p < (int) kind->params.size(); ++p)
    {
        const auto& def = kind->params[(size_t) p];
        if (const auto st = stepOf (def.id); stepRows.count (st.first) != 0)
        {
            auto& row = stepRows[st.first];
            if (row.front() != p) continue; // the row's first step makes it
            auto ctl = std::make_unique<Control>();
            ctl->param = p;
            ctl->steps = row;
            auto bars = std::make_unique<StepBars> (*kind, row, colour());
            bars->get = [this] (int param) { return value (kind->params[(size_t) param].id); };
            bars->set = [this] (int param, float v)
            {
                const auto& pid = kind->params[(size_t) param].id;
                values[pid] = v;
                if (fxPicture != nullptr) fxPicture->set (pid, v);
                canvas.getHost().knobMoved (id, pid, v);
                repaint();
            };
            bars->done = [this] { canvas.getHost().knobGestureEnded(); };
            ctl->comp = std::move (bars);
            addAndMakeVisible (*ctl->comp);
            controls.push_back (std::move (ctl));
            continue;
        }
        auto ctl = std::make_unique<Control>();
        ctl->param = p;
        ctl->knob = isKnob (def);
        const auto pid = def.id;
        if (ctl->knob)
        {
            auto k = std::make_unique<Knob> (def);
            k->setColour (juce::Slider::rotarySliderFillColourId, colour());
            k->setValue (values[pid], juce::dontSendNotification);
            auto* raw = k.get();
            k->onValueChange = [this, raw, pid]
            {
                values[pid] = (float) raw->getValue();
                if (fxPicture != nullptr) fxPicture->set (pid, values[pid]);
                canvas.getHost().knobMoved (id, pid, values[pid]);
                repaint();
            };
            k->onDragEnd = [this] { canvas.getHost().knobGestureEnded(); relayoutLater(); };
            ctl->comp = std::move (k);
        }
        else if (def.kind == ParamKind::Toggle)
        {
            auto b = std::make_unique<SwitchRow> (def.name);
            b->setColour (juce::ToggleButton::tickColourId, colour());
            b->setToggleState (values[pid] > 0.5f, juce::dontSendNotification);
            auto* raw = b.get();
            b->onClick = [this, raw, pid]
            {
                values[pid] = raw->getToggleState() ? 1.0f : 0.0f;
                if (fxPicture != nullptr) fxPicture->set (pid, values[pid]);
                canvas.getHost().knobMoved (id, pid, values[pid]);
                canvas.getHost().knobGestureEnded();
                relayoutLater();
                followBank();
            };
            ctl->comp = std::move (b);
        }
        else
        {
            auto m = std::make_unique<PressCombo>();
            // Long "Category / Name" lists (Airwindows, tables): a submenu per
            // category and only the name in the box, so it reads at full size.
            const bool grouped = std::any_of (def.choices.begin(), def.choices.end(), [] (const std::string& c) { return c.find (" / ") != std::string::npos; });
            if (grouped)
            {
                std::vector<std::string> cats;
                std::map<std::string, juce::PopupMenu> subs;
                for (size_t i = 0; i < def.choices.size(); ++i)
                {
                    const auto& c = def.choices[i];
                    const auto cut = c.find (" / ");
                    const auto cat = cut == std::string::npos ? std::string() : c.substr (0, cut);
                    const auto name = cut == std::string::npos ? c : c.substr (cut + 3);
                    if (! subs.count (cat)) cats.push_back (cat);
                    subs[cat].addItem ((int) i + 1, name);
                }
                for (auto& cat : cats)
                    if (cat.empty()) { for (juce::PopupMenu::MenuItemIterator it (subs[cat]); it.next();) m->getRootMenu()->addItem (it.getItem()); }
                    else m->getRootMenu()->addSubMenu (cat, subs[cat]);
            }
            else
                for (size_t i = 0; i < def.choices.size(); ++i) m->addItem (def.choices[i], (int) i + 1);
            m->setSelectedId ((int) std::lround (values[pid] - def.min) + 1, juce::dontSendNotification);
            if (kind->id == "dx7" && pid == "voice") voiceMenu = m.get();
            auto* raw = m.get();
            m->onChange = [this, raw, pid, &def]
            {
                values[pid] = def.min + (float) (raw->getSelectedId() - 1);
                if (fxPicture != nullptr) fxPicture->set (pid, values[pid]);
                canvas.getHost().knobMoved (id, pid, values[pid]);
                canvas.getHost().knobGestureEnded();
                relayoutLater();
                followBank();
            };
            ctl->comp = std::move (m);
        }
        addAndMakeVisible (*ctl->comp);
        controls.push_back (std::move (ctl));
    }

    // The Macros box: its bank's eight plugin macros as knobs (host parameters).
    if (kind->id == "macros")
    {
        static const std::vector<ParamDef> macroDefs = []
        {
            std::vector<ParamDef> d (Patch::numMacros);
            for (int m = 0; m < Patch::numMacros; ++m) { d[(size_t) m].id = "macro" + std::to_string (m + 1); d[(size_t) m].name = "Macro " + std::to_string (m + 1); }
            return d;
        }();
        const int bank = value ("bank") > 0.5f ? 8 : 0;
        builtBank = bank;
        for (int m = 0; m < 8; ++m)
        {
            auto ctl = std::make_unique<Control>();
            ctl->param = -1;
            ctl->knob = true;
            ctl->label = "Macro " + std::to_string (bank + m + 1);
            auto k = std::make_unique<Knob> (macroDefs[(size_t) (bank + m)]);
            k->setColour (juce::Slider::rotarySliderFillColourId, colour());
            if (auto* param = canvas.getHost().macroParam (bank + m))
                ctl->attachment = std::make_unique<HeldSliderAttachment> (*param, *k);
            k->onValueChange = [this] { repaint(); }; // (the picture's bars follow)
            ctl->comp = std::move (k);
            addAndMakeVisible (*ctl->comp);
            controls.push_back (std::move (ctl));
        }
    }

    layoutSections();
    measure();
    fillVoiceNames();
    updateSize();
    resized(); // (also when the size didn't change: the new sections need their places)
}

std::vector<std::vector<int>> BoxView::packLines (int cols, int innerW) const
{
    const auto f = font (TextSize::tiny, true).withKerningFactor (0.09f);
    const int cell = innerW / cols;
    auto knobsOnly = [this] (const Section& sec, int& n)
    {
        n = 0;
        for (int ci : sec.controls)
        {
            if (! controls[(size_t) ci]->knob) return false;
            ++n;
        }
        return n > 0;
    };
    std::vector<std::vector<int>> lines;
    int used = 0; // knob cells taken on the last line, -1 = it can't take more
    for (int si = 0; si < (int) sections.size(); ++si)
    {
        int n = 0;
        const bool small = knobsOnly (sections[(size_t) si], n) && n <= cols
            // (its title must fit over its own knobs: no clipped titles)
            && juce::GlyphArrangement::getStringWidth (f, sections[(size_t) si].title) + 8.0f <= (float) (n * cell);
        if (small && ! lines.empty() && used >= 0 && used + n <= cols && lines.back().size() < 4)
        {
            lines.back().push_back (si);
            used += n;
            continue;
        }
        lines.push_back ({ si });
        used = small ? n : -1;
    }
    return lines;
}

bool BoxView::pairsWith (const Control& c, int innerW) const
{
    auto* b = dynamic_cast<juce::ToggleButton*> (c.comp.get());
    if (b == nullptr) return false;
    // (the name, a gap and the switch must fit in half the card)
    const auto f = juce::Font (font (TextSize::tiny, true).withKerningFactor (0.06f));
    return 46 + juce::GlyphArrangement::getStringWidthInt (f, b->getButtonText().toUpperCase()) <= innerW / 2;
}

// A row of small sections keeps titles only when every section has one and
// none is a lone knob (a word over one knob, beside an untitled group, reads
// as misplaced); otherwise the row goes untitled and gives the room back.
bool BoxView::lineTitled (const std::vector<int>& line) const
{
    for (int si : line)
    {
        const auto& sec = sections[(size_t) si];
        if (sec.title.isEmpty() || sec.controls.size() < 2) return false;
    }
    return true;
}

int BoxView::linesHeight (const std::vector<std::vector<int>>& lines, int cols) const
{
    int h = 0;
    for (auto& line : lines)
    {
        if (line.size() > 1) { h += (lineTitled (line) ? sectionTitle : 0) + knobCell; continue; }
        const auto& sec = sections[(size_t) line[0]];
        int menus = 0, knobs = 0, stepRows = 0;
        bool waiting = false; // (switches pair up two to a row, as resized() lays them)
        for (int ci : sec.controls)
        {
            const auto& c = *controls[(size_t) ci];
            if (c.knob) { ++knobs; continue; }
            if (! c.steps.empty()) { ++stepRows; waiting = false; continue; }
            if (pairsWith (c, cols == 4 ? wideCardWidth - 16 : cardWidth - 16))
            {
                if (waiting) { waiting = false; continue; }
                waiting = true;
                ++menus;
                continue;
            }
            waiting = false;
            ++menus;
        }
        h += (sec.title.isEmpty() ? 0 : sectionTitle) + menus * menuRow + stepRows * stepRow + (knobs + cols - 1) / cols * knobCell;
    }
    return h;
}

void BoxView::measure()
{
    contentHeight = header + (hasPicture ? pictureH() + 8 : 0) + (hasButtonRow() ? menuRow : 0) + 10;
    // ilana: a section of 4 knobs should be one row, not 3 + 1, and small
    // sections share a row. The card goes a column wider when that makes it
    // shorter (a 4 knob section, two 2 knob sections, ...).
    const int h3 = linesHeight (packLines (3, cardWidth - 16), 3);
    const int h4 = linesHeight (packLines (4, wideCardWidth - 16), 4);
    knobCols = (! isCompact() && h4 < h3) ? 4 : 3;
    contentHeight += knobCols == 4 ? h4 : h3;
}

// A setting that shows or hides other knobs (an LFO's shape, a tuning mode)
// changed: lay the card out again when the shown set differs.
void BoxView::relayoutIfNeeded()
{
    std::vector<bool> before;
    for (auto& c : controls) before.push_back (c->comp->isVisible());
    const auto oldSections = sections.size();
    layoutSections();
    std::vector<bool> after;
    for (auto& c : controls) after.push_back (c->comp->isVisible());
    if (before == after && oldSections == sections.size()) { resized(); repaint(); return; } // (sections were rebuilt: titles placed again)
    measure();
    updateSize();
    resized();
    repaint();
    canvas.repaint(); // (its cables follow the moved ports)
}

void BoxView::layoutSections()
{
    sections.clear();
    powerControl = -1;
    std::vector<bool> placed (controls.size(), false);
    auto controlFor = [this] (int param)
    {
        for (size_t i = 0; i < controls.size(); ++i)
            if (controls[i]->param == param) return (int) i;
        return -1;
    };
    // Knobs that don't matter with the other settings are hidden (isParamShown).
    const auto valueOf = [this] (const std::string& pid) { return value (pid); };
    for (size_t i = 0; i < controls.size(); ++i)
    {
        auto& c = *controls[i];
        if (c.param < 0) continue;
        const bool shown = isParamShown (*kind, kind->params[(size_t) c.param].id, valueOf);
        c.comp->setVisible (shown);
        const auto& pd = kind->params[(size_t) c.param];
        if (shown && pd.kind == ParamKind::Toggle && pd.name == "On" && dynamic_cast<juce::ToggleButton*> (c.comp.get()) != nullptr)
        {
            // (not a row of its own: the title dot is its switch)
            powerControl = (int) i;
            c.comp->setVisible (false);
            placed[i] = true;
            c.labelArea = {};
            continue;
        }
        if (kind->id == "vector" && (pd.id.rfind ("px", 0) == 0 || pd.id.rfind ("py", 0) == 0))
        {
            // (dragged on the pad instead; still modulated by cable)
            c.comp->setVisible (false);
            placed[i] = true;
            c.labelArea = {};
            continue;
        }
        if (! shown) { placed[i] = true; c.labelArea = {}; }
        else if (c.steps.empty()) c.label = paramLabel (*kind, c.param, valueOf);
    }
    for (auto& def : kind->sections)
    {
        Section sec;
        sec.title = juce::String (def.title).toUpperCase();
        for (auto& pid : def.params)
            if (const int ci = controlFor (kind->paramIndex (pid)); ci >= 0 && ! placed[(size_t) ci])
            {
                sec.controls.push_back (ci);
                placed[(size_t) ci] = true;
            }
        if (! sec.controls.empty()) sections.push_back (std::move (sec));
    }
    // The rest (a kind with no sections, or knobs no section names; the
    // Macros box's macro knobs) in one more section.
    Section rest;
    rest.title = kind->id == "macros" ? "MACROS" : sections.empty() ? juce::String() : juce::String ("MORE");
    for (size_t i = 0; i < controls.size(); ++i)
        if (! placed[i]) rest.controls.push_back ((int) i);
    if (! rest.controls.empty()) sections.push_back (std::move (rest));
    // A section title that only repeats what's there goes: the box's own
    // name (DELAY in Delay), or the name of its one control (MIX over MIX).
    const auto boxTitle = juce::String (userLabel.empty() ? kind->name : userLabel).toUpperCase();
    for (auto& sec : sections)
    {
        if (sec.title == boxTitle) sec.title = {};
        else if (sec.controls.size() == 1)
        {
            const auto& c = *controls[(size_t) sec.controls[0]];
            const auto name = juce::String (c.label.empty() && c.param >= 0 ? kind->params[(size_t) c.param].name : c.label).toUpperCase();
            if (name == sec.title && c.steps.empty()) sec.title = {};
        }
    }
    // Untitled knobs right after a knobs-only section join it, so its rows
    // even out (TAPE's lone MIX: 3 + 2 + 1 becomes 3 + 3).
    auto knobsOnly = [this] (const Section& sec)
    {
        return std::all_of (sec.controls.begin(), sec.controls.end(), [this] (int ci) { return controls[(size_t) ci]->knob && controls[(size_t) ci]->steps.empty(); });
    };
    auto endsInKnobs = [this] (const Section& sec) // (its menus come first, then its knob grid)
    {
        return ! sec.controls.empty() && controls[(size_t) sec.controls.back()]->knob
            && std::none_of (sec.controls.begin(), sec.controls.end(), [this] (int ci) { return ! controls[(size_t) ci]->steps.empty(); });
    };
    for (size_t i = 1; i < sections.size();)
        if (sections[i].title.isEmpty() && knobsOnly (sections[i]) && endsInKnobs (sections[i - 1]))
        {
            auto& prev = sections[i - 1].controls;
            prev.insert (prev.end(), sections[i].controls.begin(), sections[i].controls.end());
            sections.erase (sections.begin() + (long) i);
        }
        else ++i;
    if (lod >= 2) applyDetail();
    // An effect switched off reads as off: the whole box at 65 %.
    if (powerControl >= 0)
        setAlpha (value (kind->params[(size_t) controls[(size_t) powerControl]->param].id) > 0.5f ? 1.0f : 0.65f);
}

void BoxView::updateSize()
{
    const int portRows = juce::jmax ((int) (kind->inputs.size() + modulated.size()) + (modulated.empty() ? 0 : 1), (int) kind->outputs.size());
    // (a compact part grows to fit its title: MODAL ENGINE ROOM never shrinks)
    const int compactW = juce::jmax (compactWidth, (int) std::ceil (juce::GlyphArrangement::getStringWidth (cardTitleFont(), juce::String (userLabel.empty() ? kind->name : userLabel).toUpperCase())) + 24 + 14 + 12 + (int) std::ceil (modeTextWidth()) + (powerControl >= 0 ? 34 : 0));
    // (compact parts in a row share edges: two widths, not one per title)
    const int compactSnapped = compactW <= compactWidth ? compactWidth : compactW <= 200 ? 200 : compactW;
    // A long title takes the wide card rather than giving up its PER NOTE / ONCE words.
    const float titleNeeds = juce::GlyphArrangement::getStringWidth (cardTitleFont(), juce::String (userLabel.empty() ? kind->name : userLabel).toUpperCase())
                           + 24.0f + modeTextWidth() + 8.0f + (powerControl >= 0 ? 32.0f : 0.0f) + 14.0f;
    const bool wide = knobCols == 4 || titleNeeds > (float) cardWidth;
    setSize ((isCompact() ? compactSnapped : wide ? wideCardWidth : cardWidth) + 2 * side, juce::jmax (contentHeight, header + 16 + portRows * 26));
}

void BoxView::setModulated (const std::vector<std::pair<int, float>>& paramDepths)
{
    modulated = paramDepths;
    for (auto& c : controls)
        if (c->knob)
        {
            float depth = 0.0f;
            bool on = false;
            for (auto& [p, d] : modulated)
                if (p == c->param) { depth += d; on = true; }
            c->comp->getProperties().set ("modDepth", on ? depth : 0.0f);
            c->comp->getProperties().set ("modOn", on);
            c->comp->repaint();
        }
    updateSize();
    repaint();
}

juce::Point<float> BoxView::modPortPos (int param) const
{
    for (size_t k = 0; k < modulated.size(); ++k)
        if (modulated[k].first == param)
        {
            // Under the inputs, after a small gap.
            const auto p = inputPos ((int) kind->inputs.size() + (int) k);
            return p.translated (0.0f, kind->inputs.empty() ? 0.0f : 10.0f);
        }
    return knobCentre (param);
}

int BoxView::modPortAt (juce::Point<float> p) const
{
    for (auto& [param, d] : modulated)
        if (p.getDistanceFrom (modPortPos (param)) < 11.0f) return param;
    return -1;
}

void BoxView::sync (const ModuleState& state)
{
    perNote = state.perNote;
    userLabel = state.label;
    if (state.data != data)
    {
        data = state.data;
        if (kind->takesFile) fileButton.setButtonText (fileName());
        else repaint(); // the CODE box's lines
        if (kind->id == "dx7") fillVoiceNames();
    }
    for (auto& c : controls)
    {
        if (c->param < 0) continue;
        if (! c->steps.empty())
        {
            for (int sp : c->steps)
            {
                const auto& sd = kind->params[(size_t) sp];
                const auto si = state.params.find (sd.id);
                values[sd.id] = si != state.params.end() ? si->second : sd.def;
                if (fxPicture != nullptr) fxPicture->set (sd.id, values[sd.id]);
            }
            c->comp->repaint();
            continue;
        }
        const auto& def = kind->params[(size_t) c->param];
        const auto it = state.params.find (def.id);
        const float v = it != state.params.end() ? it->second : def.def;
        values[def.id] = v;
        if (fxPicture != nullptr) fxPicture->set (def.id, v);
        if (auto* k = dynamic_cast<juce::Slider*> (c->comp.get()))
        {
            if (k->isMouseButtonDown()) {}
            else if (auto* knob = dynamic_cast<Knob*> (k)) knob->sweepTo (v);
            else k->setValue (v, juce::dontSendNotification);
        }
        else if (auto* b = dynamic_cast<juce::ToggleButton*> (c->comp.get())) b->setToggleState (v > 0.5f, juce::dontSendNotification);
        else if (auto* m = dynamic_cast<juce::ComboBox*> (c->comp.get())) m->setSelectedId ((int) std::lround (v - def.min) + 1, juce::dontSendNotification);
    }
    relayoutLater();
    followBank();
    repaint();
}

void BoxView::showKnob (const std::string& paramId, float v)
{
    for (auto& c : controls)
    {
        if (c->param < 0) continue;
        const bool here = c->steps.empty() ? kind->params[(size_t) c->param].id == paramId
                                           : std::any_of (c->steps.begin(), c->steps.end(), [&] (int sp) { return kind->params[(size_t) sp].id == paramId; });
        if (! here) continue;
        if (c->comp->isMouseButtonDown()) return;
        values[paramId] = v;
        if (fxPicture != nullptr) fxPicture->set (paramId, v);
        if (auto* k = dynamic_cast<juce::Slider*> (c->comp.get())) k->setValue (v, juce::dontSendNotification);
        c->comp->repaint();
        repaint();
        return;
    }
    // (A knob with no control of its own, the vector pad's points: the picture.)
    values[paramId] = v;
    repaint();
}

// The Macros box's bank changed: its eight knobs follow (later, not inside the control's own callback).
void BoxView::followBank()
{
    if (kind->id != "macros" || (value ("bank") > 0.5f ? 8 : 0) == builtBank) return;
    juce::Component::SafePointer<BoxView> safe (this);
    juce::MessageManager::callAsync ([safe]
    {
        if (safe == nullptr) return;
        // Not under a hand on a knob (build() would delete it mid-gesture): try again shortly.
        if (safe->isMouseButtonDownAnywhere() || safe->isMouseButtonDown (true)) { juce::Timer::callAfterDelay (120, [safe] { if (safe != nullptr) safe->followBank(); }); return; }
        safe->build(); safe->resized(); safe->repaint();
    });
}

float BoxView::value (const std::string& paramId) const
{
    const auto it = values.find (paramId);
    return it != values.end() ? it->second : 0.0f;
}

juce::Rectangle<float> BoxView::cardArea() const
{
    return getLocalBounds().toFloat().withTrimmedLeft ((float) side).withTrimmedRight ((float) side);
}

juce::Point<float> BoxView::inputPos (int port) const
{
    const auto c = cardArea();
    return { c.getX(), c.getY() + (float) header + 12.0f + 26.0f * (float) port };
}

juce::Point<float> BoxView::outputPos (int port) const
{
    const auto c = cardArea();
    return { c.getRight(), c.getY() + (float) header + 12.0f + 26.0f * (float) port };
}

int BoxView::inputAt (juce::Point<float> p) const
{
    for (int i = 0; i < (int) kind->inputs.size(); ++i)
        if (p.getDistanceFrom (inputPos (i)) < 11.0f) return i;
    return -1;
}

int BoxView::outputAt (juce::Point<float> p) const
{
    if (kind->id == "out") return -1;
    for (int i = 0; i < (int) kind->outputs.size(); ++i)
        if (p.getDistanceFrom (outputPos (i)) < 11.0f) return i;
    return -1;
}

int BoxView::knobAt (juce::Point<float> p) const
{
    for (auto& c : controls)
        if (c->param >= 0 && c->comp->isVisible() && (c->comp->getBounds().toFloat().expanded (4.0f).contains (p) || c->labelArea.toFloat().contains (p)))
        {
            if (auto* bars = dynamic_cast<StepBars*> (c->comp.get()))
                return bars->getParams()[(size_t) bars->barAt (p.x - (float) c->comp->getX())];
            return c->param;
        }
    return -1;
}

juce::Point<float> BoxView::knobCentre (int param) const
{
    for (auto& c : controls)
    {
        if (auto* bars = dynamic_cast<StepBars*> (c->comp.get()))
        {
            const auto& ps = bars->getParams();
            if (const auto it = std::find (ps.begin(), ps.end(), param); it != ps.end())
                return bars->barArea ((int) (it - ps.begin())).getCentre() + c->comp->getPosition().toFloat();
            continue;
        }
        if (c->param == param)
        {
            const auto b = c->comp->getBounds().toFloat();
            return c->knob ? b.getCentre() : juce::Point<float> (b.getX() + 10.0f, b.getCentreY());
        }
    }
    return cardArea().getCentre();
}

// A title that wouldn't fit beside the PER NOTE pill gets the small round tag
// instead, so it never shrinks (SYMPATHETIC STRINGS).
bool BoxView::smallPill() const
{
    const auto title = juce::String (userLabel.empty() ? kind->name : userLabel).toUpperCase();
    const float room = cardArea().getWidth() - 24.0f - modeTextWidth() - 8.0f - (powerControl >= 0 ? 32.0f : 0.0f) - 14.0f; // (the dot, or its hollow stand-in)
    return juce::GlyphArrangement::getStringWidth (cardTitleFont(), title) > room;
}

float BoxView::modeTextWidth() const
{
    const auto f = juce::Font (font (TextSize::tiny, true).withKerningFactor (0.06f));
    return juce::GlyphArrangement::getStringWidth (f, perNote ? "PER NOTE" : "ONCE") + 4.0f;
}

void BoxView::setDetail (int level)
{
    if (level == lod) return;
    lod = level;
    applyDetail();
    repaint();
}

void BoxView::applyDetail()
{
    // Level 1 only drops the small text (painted); level 2 hides every
    // control (layoutSections shows what the settings allow again).
    // (layoutSections rebuilds the sections: resized() places their titles again)
    // Level 1: knobs without their numbers, toggles without captions, menus
    // without text (all too small to read there; the shapes stay).
    for (auto& c : controls)
    {
        auto& comp = *c->comp;
        if ((int) comp.getProperties().getWithDefault ("lod", 0) == lod) continue;
        comp.getProperties().set ("lod", lod);
        if (auto* t = dynamic_cast<juce::ToggleButton*> (&comp))
        {
            if (! comp.getProperties().contains ("caption")) comp.getProperties().set ("caption", t->getButtonText());
            t->setButtonText (lod >= 1 ? juce::String() : comp.getProperties()["caption"].toString());
        }
        else if (auto* m = dynamic_cast<juce::ComboBox*> (&comp))
        {
            if (lod >= 1) m->setColour (juce::ComboBox::textColourId, juce::Colours::transparentBlack);
            else m->removeColour (juce::ComboBox::textColourId);
        }
        comp.repaint();
    }
    if (lod < 2) { layoutSections(); resized(); repaint(); return; }
    for (auto& c : controls)
        if (c->comp->isVisible()) c->comp->setVisible (false);
    if (fxPicture != nullptr) fxPicture->component().setVisible (true);
}

void BoxView::setRooms (int left, int right)
{
    if (left == leftRoom && right == rightRoom) return;
    leftRoom = left;
    rightRoom = right;
    repaint();
}

juce::Rectangle<float> BoxView::vectorPad() const
{
    // (the same square BoxPictures draws the pad in)
    const auto card = cardArea();
    const auto r = juce::Rectangle<float> (card.getX() + 8.0f, card.getY() + (float) header, card.getWidth() - 16.0f, (float) pictureH()).reduced (6.0f, 6.0f);
    const auto box = r.withTrimmedTop (12.0f).reduced (4.0f);
    const float side = juce::jmin (box.getWidth(), box.getHeight());
    return box.withSizeKeepingCentre (side, side);
}

juce::Rectangle<float> BoxView::powerArea() const
{
    // (just left of PER NOTE / ONCE)
    const auto p = pillArea();
    return juce::Rectangle<float> (28.0f, 20.0f).withCentre ({ p.getX() - 20.0f, p.getCentreY() });
}

juce::Rectangle<float> BoxView::pillArea() const
{
    const auto c = cardArea();
    // A compact part's PER NOTE / ONCE is a small round tag (its title needs the room).
    if (smallPill()) return { c.getRight() - 30.0f, c.getY() + 9.0f, 20.0f, 20.0f };
    const float w = modeTextWidth();
    return { c.getRight() - 10.0f - w, c.getY() + 9.0f, w, 20.0f };
}

void BoxView::resized()
{
    const auto card = cardArea().toNearestInt();
    if (fxPicture != nullptr)
        fxPicture->component().setBounds (card.getX() + 8, card.getY() + header, card.getWidth() - 16, pictureH());
    int y = card.getY() + header + (hasPicture ? pictureH() + 8 : 0);
    const int innerX = card.getX() + 8, innerW = card.getWidth() - 16;
    if (hasButtonRow())
    {
        fileButton.setBounds (innerX, y + 2, innerW, menuRow - 4);
        y += menuRow;
    }
    const int cols = knobCols, cell = innerW / cols;
    // Menu names in one column as wide as the box's longest name (they never shrink).
    int nameW = 58;
    {
        const auto f = font (TextSize::tiny, true).withKerningFactor (0.06f);
        for (auto& c : controls)
            if ((dynamic_cast<juce::ComboBox*> (c->comp.get()) != nullptr || (dynamic_cast<SwitchRow*> (c->comp.get()) != nullptr && ! pairsWith (*c, innerW)))
                && c->comp->isVisible() && c->param >= 0)
                nameW = juce::jmax (nameW, (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, juce::String (c->label.empty() ? kind->params[(size_t) c->param].name : c->label).toUpperCase())) + 10);
        nameW = juce::jmin (nameW, innerW * 45 / 100);
    }
    for (auto& sec : sections) sec.titleArea = {};
    for (auto& line : packLines (cols, innerW))
    {
        if (line.size() > 1)
        {
            // Small sections side by side: each title over its own knobs,
            // the line centred.
            int total = 0;
            for (int si : line)
                for (int ci : sections[(size_t) si].controls) total += controls[(size_t) ci]->knob ? 1 : 0;
            int x = innerX + (cols - total) * cell / 2;
            const int titleH = lineTitled (line) ? sectionTitle : 0;
            for (int si : line)
            {
                auto& sec = sections[(size_t) si];
                const int n = (int) sec.controls.size();
                sec.titleArea = titleH == 0 ? juce::Rectangle<int>() : juce::Rectangle<int> (x + 2, y, n * cell - 4, sectionTitle);
                for (int k = 0; k < n; ++k)
                {
                    auto& c = controls[(size_t) sec.controls[(size_t) k]];
                    const auto cellArea = juce::Rectangle<int> (x + k * cell, y + titleH, cell, knobCell);
                    c->comp->setBounds (cellArea.withHeight (46).reduced (4, 0));
                    c->labelArea = cellArea.withTrimmedTop (46).withHeight (16);
                }
                x += n * cell;
            }
            y += titleH + knobCell;
            continue;
        }
        auto& sec = sections[(size_t) line[0]];
        sec.titleArea = sec.title.isEmpty() ? juce::Rectangle<int>() : juce::Rectangle<int> (innerX, y, innerW, sectionTitle);
        y += sec.titleArea.getHeight();
        int pairX = -1; // a switch waiting for a partner on its row
        for (int ci : sec.controls)
        {
            auto& c = controls[(size_t) ci];
            if (c->knob) continue;
            if (! c->steps.empty())
            {
                pairX = -1;
                c->comp->setBounds (innerX, y + 4, innerW, stepRow - 8);
                c->labelArea = {};
                y += stepRow;
                continue;
            }
            // Switches two to a row when both names fit (ilanaSynth's pills).
            if (pairsWith (*c, innerW))
            {
                if (pairX >= 0)
                {
                    c->comp->setBounds (innerX + innerW / 2 + 6, y - menuRow + 2, innerW - innerW / 2 - 6, menuRow - 4);
                    if (auto* sw = dynamic_cast<SwitchRow*> (c->comp.get())) sw->switchX = c->comp->getWidth() - 26;
                    c->labelArea = {};
                    pairX = -1;
                    continue;
                }
                c->comp->setBounds (innerX, y + 2, innerW / 2 - 6, menuRow - 4);
                if (auto* sw = dynamic_cast<SwitchRow*> (c->comp.get())) sw->switchX = c->comp->getWidth() - 26;
                c->labelArea = {};
                pairX = innerX;
                y += menuRow;
                continue;
            }
            pairX = -1;
            // A lone switch: its name in the names' column, the switch where menus start.
            if (auto* sw = dynamic_cast<SwitchRow*> (c->comp.get()))
            {
                sw->setBounds (innerX, y + 2, innerW, menuRow - 4);
                sw->switchX = nameW + 4;
                c->labelArea = {};
                y += menuRow;
                continue;
            }
            // Menus carry their name at the left (two menus would read alike).
            const bool named = dynamic_cast<juce::ComboBox*> (c->comp.get()) != nullptr;
            c->comp->setBounds (innerX + (named ? nameW + 4 : 0), y + 2, innerW - (named ? nameW + 4 : 0), menuRow - 4);
            c->labelArea = named ? juce::Rectangle<int> (innerX, y + 2, nameW, menuRow - 4) : juce::Rectangle<int>();
            y += menuRow;
        }
        int k = 0, n = 0;
        for (int ci : sec.controls) n += controls[(size_t) ci]->knob ? 1 : 0;
        // Rows as even as they can be (5 knobs read 3 + 2, not 4 + 1), each centred.
        const int rows = juce::jmax (1, (n + cols - 1) / cols), perRow = juce::jmax (1, (n + rows - 1) / rows);
        for (int ci : sec.controls)
        {
            auto& c = controls[(size_t) ci];
            if (! c->knob) continue;
            const int col = k % perRow, row = k / perRow;
            const int inRow = juce::jmin (perRow, n - row * perRow);
            const int rowX = innerX + (cols - inRow) * cell / 2;
            const auto cellArea = juce::Rectangle<int> (rowX + col * cell, y + row * knobCell, cell, knobCell);
            c->comp->setBounds (cellArea.withHeight (46).reduced (4, 0));
            c->labelArea = cellArea.withTrimmedTop (46).withHeight (16);
            ++k;
        }
        y += (k + perRow - 1) / perRow * knobCell;
    }
}

void BoxView::paint (juce::Graphics& g)
{
    const auto card = cardArea();
    const auto tint = colour();
    const bool selected = canvas.getSelected() == id || canvas.isPicked (id);

    paintCard (g, card, 10.0f, tint);
    if (selected)
    {
        g.setColour (tint.withAlpha (0.8f));
        g.drawRoundedRectangle (card.reduced (0.5f), 10.0f, 1.5f);
    }

    // Header: tag, name, then (right) an effect's on switch and PER NOTE / ONCE
    // as quiet text in one form everywhere (the polish review: no loud pills).
    auto head = card.toNearestInt().withHeight (header).reduced (12, 0);
    const auto title = juce::String (userLabel.empty() ? kind->name : userLabel).toUpperCase();
    const int rightUse = (int) (card.getRight() - pillArea().getX()) - 12 + (powerControl >= 0 ? 34 : 0) + 6;
    if (lod >= 1)
    {
        // Zoomed out: the title big enough to read on screen (~13 px).
        const float z = juce::jmax (0.05f, canvas.getZoom());
        g.setColour (Ui::text);
        g.setFont (font (juce::jmin (15.0f / z, (float) header * 0.85f), true));
        g.drawFittedText (title, head.withTrimmedRight (lod >= 2 ? 0 : rightUse), juce::Justification::centredLeft, 1, 0.6f);
    }
    else if (hasFamilyColour (tint))
        paintCardTitle (g, head.withTrimmedRight (rightUse), title, tint);
    else
    {
        // (no family colour: a hollow dot keeps every title on the same left edge)
        g.setColour (Ui::text3);
        g.drawEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ (float) head.getX() + 3.0f, (float) head.getCentreY() }), 1.2f);
        paintCardTitle (g, head.withTrimmedRight (rightUse).withTrimmedLeft (14), title, tint);
    }
    if (flash > 0.0f && lod == 0) // (a note just started: the title dot rings out)
    {
        const auto at = juce::Point<float> ((float) head.getX() + 3.0f, (float) head.getCentreY());
        const float rad = 4.0f + 7.0f * (1.0f - flash);
        g.setColour (tint.withAlpha (0.75f * flash));
        g.drawEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (at), 1.5f);
    }
    if (powerControl >= 0 && lod < 2)
    {
        // A mini switch: knob right + box colour = on, knob left + grey = off.
        const bool on = values[kind->params[(size_t) controls[(size_t) powerControl]->param].id] > 0.5f;
        const auto r = powerArea().withSizeKeepingCentre (24.0f, 14.0f);
        g.setColour (on ? tint.withAlpha (0.35f) : Ui::track);
        g.fillRoundedRectangle (r, 7.0f);
        g.setColour (on ? tint : Ui::line);
        g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, 1.0f);
        g.setColour (on ? tint.brighter (0.4f) : Ui::text3);
        g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ on ? r.getRight() - 7.0f : r.getX() + 7.0f, r.getCentreY() }));
    }
    if (lod == 0) // (zoomed out it's too small to read: left out)
    {
        const auto pill = pillArea();
        const bool fixed = ! kind->canSwitch();
        g.setColour ((perNote ? perNoteColour : onceColour).withAlpha (fixed ? 0.45f : 0.85f));
        if (smallPill())
        {
            // No room for the words: three stacked dots = per note, one = once.
            const auto c = pill.getCentre();
            for (int i = 0; i < (perNote ? 3 : 1); ++i)
                g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ c.x, c.y + (perNote ? (float) (i - 1) * 5.5f : 0.0f) }));
        }
        else
        {
            g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
            g.drawText (perNote ? "PER NOTE" : "ONCE", pill, juce::Justification::centredRight, false);
        }
    }

    if (hasPicture && fxPicture == nullptr)
    {
        const auto well = juce::Rectangle<float> (card.getX() + 8.0f, card.getY() + (float) header, card.getWidth() - 16.0f, (float) pictureH());
        paintWell (g, well, 6.0f);
        paintPicture (g, well.reduced (6.0f, 6.0f));
    }

    if (lod >= 2)
    {
        // Far out: the box is a slab of its family colour under its picture.
        const float top = card.getY() + (float) header + (hasPicture ? (float) pictureH() + 8.0f : 0.0f);
        if (card.getBottom() - top > 12.0f)
        {
            // (a faint wash and a family-colour footer: quiet, still says which family)
            const auto slab = card.withTop (top).reduced (8.0f, 6.0f);
            g.setColour (tint.withAlpha (0.06f));
            g.fillRoundedRectangle (slab, 6.0f);
            g.setColour (tint.withAlpha (0.7f));
            g.fillRoundedRectangle (slab.withTop (slab.getBottom() - 6.0f), 3.0f);
        }
    }
    if (lod == 0)
    {
    // Section titles: the name between two rules (ilanaSynth's group label).
    for (auto& sec : sections)
    {
        if (sec.titleArea.isEmpty()) continue;
        const auto f = font (TextSize::tiny, true).withKerningFactor (0.09f);
        const auto r = sec.titleArea.toFloat();
        const auto textW = (float) juce::GlyphArrangement::getStringWidthInt (f, sec.title) + 2.0f;
        const auto ruleW = (r.getWidth() - textW) * 0.5f - 6.0f;
        g.setColour (Ui::line);
        if (ruleW > 2.0f)
        {
            g.fillRect (juce::Rectangle<float> (r.getX(), r.getCentreY(), ruleW, 1.0f));
            g.fillRect (juce::Rectangle<float> (r.getRight() - ruleW, r.getCentreY(), ruleW, 1.0f));
        }
        g.setColour (Ui::text3);
        g.setFont (f);
        g.drawText (sec.title, r, juce::Justification::centred, false);
    }

    // Knob names. Under a section titled with the name's first word, that
    // word goes ("EUCLID STEPS" under EUCLID reads STEPS: no clipped labels).
    std::map<int, juce::String> sectionOf;
    for (auto& sec : sections)
        for (int ci : sec.controls) sectionOf[ci] = sec.title;
    auto shown = [&] (int ci, const std::string& name)
    {
        auto text = juce::String (name).toUpperCase();
        const auto title = sectionOf[ci];
        // (Not when what's left is a letter or two: TIME R stays TIME R.)
        if (title.isNotEmpty() && text.startsWith (title + " ") && text.length() > title.length() + 3)
            text = text.substring (title.length() + 1);
        return text;
    };
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    for (size_t ci = 0; ci < controls.size(); ++ci)
    {
        auto& c = controls[ci];
        if (! c->knob && ! c->labelArea.isEmpty())
        {
            g.setColour (Ui::text3);
            g.drawFittedText (shown ((int) ci, c->label.empty() ? kind->params[(size_t) c->param].name : c->label), c->labelArea, juce::Justification::centredLeft, 1, 1.0f); // (never squeezed)
        }
    }
    for (size_t ci = 0; ci < controls.size(); ++ci)
    {
        auto& c = controls[ci];
        if (c->knob)
        {
            g.setColour (Ui::text2);
            const auto name = c->param >= 0 && c->label.empty() ? kind->params[(size_t) c->param].name : c->label;
            g.drawFittedText (shown ((int) ci, name), c->labelArea, juce::Justification::centredTop, 1, 1.0f);
        }
    }

    }

    // Ports (Blueprint style): coloured by type, filled when plugged in,
    // named outside the card.
    const auto& patch = canvas.getHost().currentPatch();
    auto plugged = [&patch, this] (bool input, const std::string& port)
    {
        for (auto& c : patch.cables)
            if (input ? (c.toId == id && c.toPort == port) : (c.fromId == id && c.fromPort == port)) return true;
        return false;
    };
    g.setFont (font (TextSize::tiny).withStyle ("Italic"));
    // A port's name on a page-colour pill (cables pass under it, never through
    // it), as wide as its room: half the gap to the next card, at most the side.
    auto portName = [&g, this] (const juce::String& text, juce::Rectangle<float> r, bool right)
    {
        if (r.getWidth() < 22.0f) return; // (no room between two cards: left out rather than run together)
        if (lod >= 1) return;             // (zoomed out: too small to read)
        const auto shown = fittingPortName (text, g.getCurrentFont(), r.getWidth());
        if (shown.isEmpty()) return;
        const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), shown) + 6.0f;
        const auto pill = right ? r.withLeft (r.getRight() - w) : r.withWidth (w);
        g.setColour (Ui::bg); // (solid: a cable's strands never show through the name)
        g.fillRoundedRectangle (pill.expanded (3.0f, 1.0f), 3.0f);
        g.setColour (Ui::text3);
        g.drawText (shown, pill.reduced (3.0f, 0.0f), right ? juce::Justification::centredRight : juce::Justification::centredLeft, false);
    };
    const float inRoom = juce::jmin ((float) side - 14.0f, (float) leftRoom * 0.5f - 12.0f);
    const float outRoom = juce::jmin ((float) side - 14.0f, (float) rightRoom * 0.5f - 12.0f);
    for (int i = 0; i < (int) kind->inputs.size(); ++i)
    {
        const auto p = inputPos (i);
        const auto& def = kind->inputs[(size_t) i];
        PinStyle::paint (g, p, def.type, plugged (true, def.id), Ui::bg);
        portName (juce::String (def.name).toUpperCase(), juce::Rectangle<float> (p.x - 10.0f - inRoom, p.y - 7.0f, inRoom, 14.0f), true);
    }
    // (Out's output is the plugin's own: not a port to wire.)
    for (int i = 0; kind->id != "out" && i < (int) kind->outputs.size(); ++i)
    {
        const auto p = outputPos (i);
        const auto& def = kind->outputs[(size_t) i];
        PinStyle::paint (g, p, def.type, plugged (false, def.id), Ui::bg);
        portName (juce::String (def.name).toUpperCase(), juce::Rectangle<float> (p.x + 10.0f, p.y - 7.0f, outRoom, 14.0f), false);
    }
    // Modulation ports: a small diamond-ish ring, named "> KNOB".
    for (auto& [param, depth] : modulated)
    {
        const auto p = modPortPos (param);
        g.setColour (Ui::bg);
        g.fillEllipse (juce::Rectangle<float> (13.0f, 13.0f).withCentre (p));
        g.setColour (modColour);
        g.drawEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre (p), 2.2f);
        g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (p));
        g.setFont (font (TextSize::tiny, true));
        {
            const auto r = juce::Rectangle<float> (p.x - 10.0f - inRoom, p.y - 7.0f, inRoom, 14.0f);
            const auto arrow = juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92 "));
            const auto name = fittingPortName (juce::String (kind->params[(size_t) param].name).toUpperCase(), g.getCurrentFont(),
                                               r.getWidth() - juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), arrow));
            const auto text = arrow + name;
            if (r.getWidth() >= 22.0f && lod == 0 && name.isNotEmpty())
            {
                const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 6.0f;
                const auto pill = r.withLeft (r.getRight() - w);
                g.setColour (Ui::bg.withAlpha (0.85f));
                g.fillRoundedRectangle (pill.expanded (1.0f, 0.0f), 3.0f);
                g.setColour (modColour);
                g.drawText (text, pill.reduced (3.0f, 0.0f), juce::Justification::centredRight, false);
            }
        }
    }
}

void BoxView::paintPicture (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto tint = colour();
    if (kind->id == "dx7") { paintDx7 (g, r); return; }
    if (kind->takesFile) { paintSample (g, r); return; }
    if (kind->id == "code") { paintCode (g, r); return; }
    static const char* const ownPictures[] { "wavetable", "env", "lfo", "filter", "fm", "mseg", "notes_in" };
    if (std::find_if (std::begin (ownPictures), std::end (ownPictures), [this] (const char* k) { return kind->id == k; }) == std::end (ownPictures))
    {
        const int bank = value ("bank") > 0.5f ? 8 : 0;
        paintBoxPicture (g, r, *kind, [this, bank] (const std::string& pid)
        {
            if (kind->id == "macros" && pid.rfind ("macro", 0) == 0)
                if (auto* param = canvas.getHost().macroParam (bank + std::stoi (pid.substr (5)) - 1)) return param->getValue();
            return value (pid);
        }, tint);
        return;
    }
    juce::Path path;
    const int n = 96;
    float plotLo = 0.0f, plotHi = 1.0f;
    auto plot = [&] (const std::function<float (float)>& f, float lo, float hi)
    {
        plotLo = lo;
        plotHi = hi;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float) i / (float) n;
            const float v = juce::jlimit (lo, hi, f (t));
            const auto pt = juce::Point<float> (r.getX() + t * r.getWidth(), r.getBottom() - (v - lo) / (hi - lo) * r.getHeight());
            if (i == 0) path.startNewSubPath (pt); else path.lineTo (pt);
        }
    };

    if (kind->id == "wavetable")
    {
        const auto* table = Tables::get ((int) value ("table"));
        if (table == nullptr || table->getNumFrames() <= 0) return;
        const int frame = juce::jlimit (0, table->getNumFrames() - 1, (int) std::lround (value ("pos") * (float) (table->getNumFrames() - 1)));
        const float* data = table->getFrameData (0, frame);
        plot ([data] (float t) { return data[juce::jlimit (0, Wavetable::frameSize - 1, (int) (t * (float) (Wavetable::frameSize - 1)))]; }, -1.1f, 1.1f);
        g.setColour (Ui::text3.withAlpha (0.4f));
        g.setFont (font (TextSize::tiny, true));
        const auto& names = cachedTableNames();
        const int ti = (int) value ("table");
        if (ti >= 0 && ti < (int) names.size())
            g.drawText (juce::String (names[(size_t) ti]).toUpperCase(), r.withHeight (12.0f), juce::Justification::topLeft, false);
    }
    else if (kind->id == "env")
    {
        const float a = value ("attack"), d = value ("decay"), s = value ("sustain"), rel = value ("release");
        auto shape = [] (float x) { return std::log1p (x * 20.0f); };
        // DELAY and HOLD (ilanaSynth's DAHDSR) as their own flat stretches.
        const float tdel = shape (value ("delay")), th = shape (value ("hold"));
        const float ta = shape (a), td = shape (d), tr = shape (rel), sustainHold = 0.6f;
        const float total = tdel + ta + th + td + sustainHold + tr;
        plot ([=] (float t)
        {
            float x = t * total;
            if (x < tdel) return 0.0f;
            x -= tdel;
            if (x < ta) return x / juce::jmax (1e-4f, ta);
            x -= ta;
            if (x < th) return 1.0f;
            x -= th;
            if (x < td) return 1.0f - (1.0f - s) * x / juce::jmax (1e-4f, td);
            x -= td;
            if (x < sustainHold) return s;
            return s * (1.0f - (x - sustainHold) / juce::jmax (1e-4f, tr));
        }, -0.05f, 1.08f);
    }
    else if (kind->id == "lfo")
    {
        const int shape = (int) value ("shape");
        if (LfoSimShapes::isSim (shape))
        {
            // ilanaSynth's own picture of a simulated shape (it runs a copy of the simulation).
            LfoSimSettings sim;
            sim.shape = shape;
            for (int k = 0; k < LfoSimInfo::numParams; ++k) sim.p[(size_t) k] = value ("p" + std::to_string (k + 1));
            sim.axis = (int) value ("axis");
            sim.loop = value ("loop") > 0.5f;
            sim.seed = (int) value ("seed");
            sim.stereo = value ("stereo");
            const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
            simPreview.advance (sim, value ("rate"), simLastPaint > 0.0 ? juce::jlimit (0.0, 0.1, now - simLastPaint) : 0.5);
            simLastPaint = now;
            simPreview.paint (g, r, sim, tint);
            return;
        }
        float steps[16];
        for (int k = 0; k < 16; ++k) steps[k] = value ("step" + std::to_string (k + 1));
        std::vector<float> drawn;
        if (shape == LfoShapes::Draw || shape == LfoShapes::Curve)
        {
            const juce::String text (data);
            if (shape == LfoShapes::Curve && text.startsWith ("curve:"))
            {
                drawn.resize (LfoCurve::tableSize);
                LfoCurve::fromString (text.substring (6)).renderTable (drawn.data());
            }
            else if (shape == LfoShapes::Draw && text.startsWith ("draw:"))
            {
                juce::StringArray parts;
                parts.addTokens (text.substring (5), ",", "");
                for (auto& part : parts) drawn.push_back (part.getFloatValue());
            }
        }
        plot ([shape, &steps, &drawn] (float t)
        {
            const double ph = std::fmod ((double) t * 2.0, 1.0);
            if (shape == LfoShapes::SampleHold)
            {
                static const float holds[] { 0.3f, -0.7f, 0.9f, -0.2f, 0.5f, -0.9f, 0.1f, 0.7f };
                return holds[juce::jlimit (0, 7, (int) (t * 8.0f))];
            }
            if (shape == LfoShapes::Steps) return steps[juce::jlimit (0, 15, (int) (ph * 16.0))];
            if (shape == LfoShapes::Draw || shape == LfoShapes::Curve)
                return drawn.empty() ? lfoShapeValue (0, ph) : drawn[(size_t) juce::jlimit (0, (int) drawn.size() - 1, (int) (ph * (double) drawn.size()))];
            return lfoShapeValue (shape, ph);
        }, -1.15f, 1.15f);
    }
    else if (kind->id == "filter")
    {
        const auto& def = kind->params[(size_t) kind->paramIndex ("type")];
        const juce::String type = def.choices[(size_t) juce::jlimit (0, (int) def.choices.size() - 1, (int) value ("type"))];
        const float cutoff = value ("cutoff"), q = 0.7f + value ("reso") * 8.0f;
        const bool hp = type.contains ("HP") || type.contains ("High");
        const bool bp = type.contains ("BP") || type.contains ("Band");
        const bool notch = type.contains ("Notch");
        const bool comb = type.contains ("Comb");
        plot ([=] (float t)
        {
            const float f = 20.0f * std::pow (1000.0f, t);
            const float x = f / cutoff;
            float mag;
            if (comb) mag = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::twoPi * x) * (0.4f + 0.5f * (q - 0.7f) / 8.0f);
            else
            {
                const float re = 1.0f - x * x, im = x / q;
                const float den = std::sqrt (re * re + im * im);
                mag = bp ? (x / q) / den : notch ? std::abs (re) / den : hp ? x * x / den : 1.0f / den;
            }
            return juce::Decibels::gainToDecibels (juce::jmax (1e-4f, mag));
        }, -36.0f, 18.0f);
        path.lineTo (r.getBottomRight());
        path.lineTo (r.getBottomLeft());
        path.closeSubPath();
        g.setColour (tint.withAlpha (0.16f));
        g.fillPath (path);
    }
    else if (kind->id == "fm")
    {
        // One cycle of the carrier's wave at these ratios and levels (feedback left out).
        const auto& algos = FmAlgorithms::all();
        const auto& algo = algos[(size_t) juce::jlimit (0, (int) algos.size() - 1, (int) value ("algorithm"))];
        const int ops = juce::jmin (algo.numOperators, 6);
        float ratio[6], level[6];
        for (int k = 0; k < 6; ++k)
        {
            ratio[k] = value ("ratio" + std::to_string (k + 1));
            level[k] = value ("level" + std::to_string (k + 1));
        }
        float norm = 0.0f;
        for (const int c : algo.carriers) norm += c < 6 ? level[c] : 0.0f;
        norm = juce::jmax (0.05f, norm);
        plot ([&] (float t)
        {
            double pm[6] {};
            float mix = 0.0f;
            for (int k = ops - 1; k >= 0; --k)
            {
                const float v = (float) std::sin (juce::MathConstants<double>::twoPi * ((double) t * ratio[k] + pm[k]));
                for (const auto& route : algo.routes)
                    if (route.first == k && route.second < 6) pm[route.second] += 2.0 * (double) (level[k] * v);
                if (std::find (algo.carriers.begin(), algo.carriers.end(), k) != algo.carriers.end()) mix += level[k] * v;
            }
            return mix / norm;
        }, -1.15f, 1.15f);
    }
    else if (kind->id == "mseg")
    {
        float levels[4], times[4], total = 0.0f;
        for (int k = 0; k < 4; ++k)
        {
            levels[k] = value ("level" + std::to_string (k + 1));
            times[k] = juce::jmax (0.01f, value ("time" + std::to_string (k + 1)));
            total += times[k];
        }
        const bool loop = value ("loop") > 0.5f;
        plot ([&] (float t)
        {
            float at = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                const float d = times[k] / total;
                if (t < at + d || k == 3)
                {
                    const float to = k < 3 ? levels[k + 1] : (loop ? levels[0] : levels[3]);
                    return levels[k] + (to - levels[k]) * juce::jlimit (0.0f, 1.0f, (t - at) / juce::jmax (1e-4f, d));
                }
                at += d;
            }
            return levels[3];
        }, -1.15f, 1.15f);
    }
    else if (kind->id == "notes_in")
    {
        // A small keyboard (two octaves) in the group's colour.
        const int whites = 14;
        const float w = r.getWidth() / (float) whites;
        // Held keys light in the box colour (every octave folds onto these two).
        auto lit = [this] (int pitchIn24)
        {
            for (int n = pitchIn24; n < 128; n += 24) if (canvas.getHost().keyHeld (n)) return true;
            return false;
        };
        static const int whitePitch[] { 0, 2, 4, 5, 7, 9, 11 };
        for (int i = 0; i < whites; ++i)
        {
            g.setColour (lit ((i / 7) * 12 + whitePitch[i % 7]) ? tint : Ui::text.withAlpha (0.85f));
            g.fillRect (juce::Rectangle<float> (r.getX() + w * (float) i + 0.5f, r.getY(), w - 1.0f, r.getHeight()));
        }
        static const int blackAfter[] { 0, 1, 3, 4, 5 };
        for (int oct = 0; oct < 2; ++oct)
            for (int b : blackAfter)
            {
                g.setColour (lit (oct * 12 + whitePitch[b] + 1) ? tint.darker (0.3f) : Ui::well);
                g.fillRect (juce::Rectangle<float> (r.getX() + w * (float) (oct * 7 + b + 1) - w * 0.3f, r.getY(), w * 0.6f, r.getHeight() * 0.6f));
            }
        return;
    }

    g.setColour (tint);
    g.strokePath (path, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Where the modulator is now (the newest note's): a dot on the right edge
    // and a faint line across.
    if (isTimerRunning())
    {
        modNow = canvas.getHost().boxMeter (id, Meter::value);
        modLive = std::abs (modNow) > 1.0e-4f;
    }
    if (modLive)
    {
        const float y = r.getBottom() - (juce::jlimit (plotLo, plotHi, modNow) - plotLo) / (plotHi - plotLo) * r.getHeight();
        g.setColour (Ui::text.withAlpha (0.18f));
        g.drawHorizontalLine (juce::roundToInt (y), r.getX(), r.getRight());
        g.setColour (tint.withAlpha (0.3f));
        g.fillEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre ({ r.getRight() - 5.0f, y }));
        g.setColour (juce::Colours::white);
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ r.getRight() - 5.0f, y }));
    }
}

bool BoxView::hasButtonRow() const { return kind->takesFile || kind->id == "code"; }

void BoxView::openCode()
{
    const int boxId = id;
    juce::Component::SafePointer<Canvas> c (&canvas); // (the panel may outlive the editor)
    auto panel = std::make_unique<CodePanel> (data.empty() ? defaultCode() : data,
                                              [c, boxId] (const std::string& text) { if (c != nullptr) c->setBoxData (boxId, text); },
                                              [c, boxId] { return c != nullptr ? c->getHost().boxStatus (boxId) : std::string(); });
    // (Inside the editor, as the menus: a window of its own opens at 1x and unscaled at 175 %.)
    auto* host = IlanaTheme::calloutParent (*this);
    juce::CallOutBox::launchAsynchronously (std::move (panel), host->getLocalArea (this, getLocalBounds()), host);
}

void BoxView::paintCode (juce::Graphics& g, juce::Rectangle<float> r)
{
    // Its status, then the program's first lines.
    const bool bad = juce::String (codeStatus).startsWith ("ERROR");
    g.setFont (font (TextSize::tiny, true));
    g.setColour (bad ? juce::Colour (0xffff6b6b) : Ui::text3);
    const juce::String shown = codeStatus.empty() ? juce::String ("CODE")
                             : bad ? juce::String (codeStatus).fromFirstOccurrenceOf ("ERROR: ", false, false)
                                   : juce::String ("COMPILED");
    g.drawText (shown, r.removeFromTop (13.0f), juce::Justification::topLeft, true);
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain));
    g.setColour (Ui::text2);
    auto lines = juce::StringArray::fromLines (juce::String (data.empty() ? defaultCode() : data));
    lines.removeEmptyStrings();
    for (auto& l : lines)
    {
        if (l.trimStart().startsWith ("//")) continue;
        if (r.getHeight() < 12.0f) break;
        g.drawText (l, r.removeFromTop (12.0f), juce::Justification::topLeft, true);
    }
}

void BoxView::timerCallback()
{
    if (! IlanaAnim::showing (*this)) return;
    if (kind->id == "code")
    {
        const auto now = canvas.getHost().boxStatus (id);
        if (now != codeStatus) { codeStatus = now; repaint(); }
        return;
    }
    const float v = canvas.getHost().boxMeter (id, Meter::value);
    const bool live = std::abs (v) > 1.0e-4f || modLive;
    if (std::abs (v - modNow) < 0.002f && live == modLive) return;
    modNow = v;
    modLive = std::abs (v) > 1.0e-4f;
    repaint();
}

bool BoxView::hitTest (int x, int y)
{
    const auto p = juce::Point<float> ((float) x, (float) y);
    return cardArea().contains (p) || inputAt (p) >= 0 || outputAt (p) >= 0 || modPortAt (p) >= 0;
}

void BoxView::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
    if (powerControl >= 0 && ! e.mods.isPopupMenu() && powerArea().expanded (3.0f).contains (p))
        if (auto* b = dynamic_cast<juce::ToggleButton*> (controls[(size_t) powerControl]->comp.get()))
        {
            b->setToggleState (! b->getToggleState(), juce::sendNotificationSync);
            setAlpha (b->getToggleState() ? 1.0f : 0.65f);
            repaint();
            return;
        }
    if (e.mods.isShiftDown() && ! e.mods.isPopupMenu())
    {
        canvas.togglePicked (id); // shift-click: pick several (to group them)
        return;
    }
    // Alt+click a port: cut its cables (Blueprint's break links).
    if (e.mods.isAltDown() && ! e.mods.isPopupMenu())
    {
        if (const int out = outputAt (p); out >= 0) { canvas.cutPort (id, kind->outputs[(size_t) out].id, true); return; }
        if (const int in = inputAt (p); in >= 0) { canvas.cutPort (id, kind->inputs[(size_t) in].id, false); return; }
        if (const int mp = modPortAt (p); mp >= 0) { canvas.cutPort (id, "param:" + kind->params[(size_t) mp].id, false); return; }
    }
    canvas.boxSelected (id);
    if (const int out = outputAt (p); out >= 0 && ! e.mods.isPopupMenu())
    {
        dragging = Drag::Port;
        canvas.portPressed (*this, out, true, e);
        return;
    }
    if (const int in = inputAt (p); in >= 0 && ! e.mods.isPopupMenu())
    {
        dragging = Drag::Port;
        canvas.portPressed (*this, in, false, e);
        return;
    }
    if (const int mp = modPortAt (p); mp >= 0 && ! e.mods.isPopupMenu())
    {
        dragging = Drag::Port;
        canvas.modPortPressed (*this, mp, e);
        return;
    }
    if (e.mods.isPopupMenu()) { boxMenu(); return; }
    if (pillArea().contains (p) && kind->canSwitch()) { canvas.askPerNote (id); return; }
    if (kind->id == "vector" && vectorPad().expanded (8.0f).contains (p))
    {
        const auto pad = vectorPad();
        auto at = [&] (float x, float y) { return juce::Point<float> (pad.getX() + x * pad.getWidth(), pad.getBottom() - y * pad.getHeight()); };
        dragPoint = 0;
        float best = 12.0f;
        if (value ("path") > 0.5f)
            for (int k = 1; k <= 8; ++k)
                if (const float d = p.getDistanceFrom (at (value ("px" + std::to_string (k)), value ("py" + std::to_string (k)))); d < best) { best = d; dragPoint = k; }
        dragging = Drag::Point;
        mouseDrag (e);
        return;
    }
    dragging = Drag::Move;
    grabOffset = e.getEventRelativeTo (getParentComponent()).getPosition() - getPosition();
    toFront (false);
}

void BoxView::mouseDoubleClick (const juce::MouseEvent&)
{
    if (kind->id == "code") openCode();
}

void BoxView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == Drag::Port) canvas.portDragged (e);
    else if (dragging == Drag::Point)
    {
        const auto pad = vectorPad();
        const float x = juce::jlimit (0.0f, 1.0f, (e.position.x - pad.getX()) / pad.getWidth());
        const float y = juce::jlimit (0.0f, 1.0f, (pad.getBottom() - e.position.y) / pad.getHeight());
        const std::string px = dragPoint == 0 ? "x" : "px" + std::to_string (dragPoint), py = dragPoint == 0 ? "y" : "py" + std::to_string (dragPoint);
        values[px] = x;
        values[py] = y;
        canvas.getHost().knobMoved (id, px, x);
        canvas.getHost().knobMoved (id, py, y);
        repaint();
    }
    else if (dragging == Drag::Move)
    {
        const auto at = e.getEventRelativeTo (getParentComponent()).getPosition() - grabOffset;
        const auto* world = getParentComponent();
        setTopLeftPosition (juce::jlimit (0, juce::jmax (0, world->getWidth() - getWidth()), at.x), juce::jlimit (0, juce::jmax (0, world->getHeight() - getHeight()), at.y));
        getParentComponent()->repaint();
    }
}

void BoxView::mouseUp (const juce::MouseEvent& e)
{
    if (dragging == Drag::Port) canvas.portReleased (e);
    else if (dragging == Drag::Point) canvas.getHost().knobGestureEnded();
    else if (dragging == Drag::Move && e.getDistanceFromDragStart() > 2)
        canvas.moveBox (id, getPosition().toFloat());
    dragging = Drag::None;
}

void BoxView::boxMenu()
{
    juce::PopupMenu m;
    if (kind->canSwitch()) m.addItem (1, perNote ? "Run once (summed)" : "Run per note");
    m.addItem (2, "Duplicate");
    if (canvas.canSplitBox (id)) m.addItem (6, "Split open (advanced)");
    if (kind->id == "wavetable")
    {
        // CAPTURE: play a slot's latest take as frames (or back to the TABLE knob).
        juce::PopupMenu captures;
        for (int c = 0; c < Capture::numSlots; ++c)
            captures.addItem (200 + c, "Capture " + juce::String (c + 1), true, data == Capture::dataForSlot (c));
        captures.addSeparator();
        captures.addItem (199, "Off (play the TABLE knob)", Capture::slotFromData (data) >= 0);
        m.addSubMenu ("Play a capture", captures);
    }
    {
        // MUTATE: lock this box's knobs (and the mod depths into them).
        const bool locked = mutateLocked (canvas.getHost().currentPatch(), id, "*");
        m.addItem (7, locked ? "Unlock for Mutate" : "Lock from Mutate");
    }
    m.addSeparator();
    auto pickedNow = canvas.getPicked();
    if (std::find (pickedNow.begin(), pickedNow.end(), id) == pickedNow.end()) pickedNow.push_back (id);
    m.addItem (4, pickedNow.size() > 1 ? "Group " + juce::String ((int) pickedNow.size()) + " boxes" : juce::String ("Put in a group"));
    const int inGroup = canvas.groupOf (id);
    if (inGroup != 0) m.addItem (5, "Ungroup");
    m.addSeparator();
    m.addItem (3, "Delete");
    juce::Component::SafePointer<BoxView> safe (this);
    juce::Component::SafePointer<Canvas> safeCanvas (&canvas); // (the menu may outlive the editor)
    const int boxId = id;
    m.showMenuAsync (IlanaTheme::menuOptions (this).withMousePosition(), [safeCanvas, boxId, safe, pickedNow, inGroup] (int r)
    {
        auto* cv = safeCanvas.getComponent();
        if (cv == nullptr) return;
        if (r == 7)
        {
            Patch next = cv->getHost().currentPatch();
            if (next.find (boxId) == nullptr) return; // (gone meanwhile)
            const auto key = std::to_string (boxId) + ".*";
            auto& locks = next.mutate.locks;
            if (auto it = std::find (locks.begin(), locks.end(), key); it != locks.end()) locks.erase (it);
            else locks.push_back (key);
            cv->getHost().applyEdit (next, "mutate lock");
            cv->refresh();
            return;
        }
        if (r == 199) { cv->setBoxData (boxId, ""); return; }
        if (r >= 200 && r < 200 + Capture::numSlots) { cv->setBoxData (boxId, Capture::dataForSlot (r - 200)); return; }
        if (r == 4) { cv->groupBoxes (pickedNow); return; }
        if (r == 6) { cv->splitBox (boxId); return; }
        if (r == 5) { cv->ungroup (inGroup); return; }
        if (r == 1) cv->askPerNote (boxId);
        if (r == 2 && safe != nullptr)
        {
            const auto* s = cv->getHost().currentPatch().find (boxId);
            if (s == nullptr) return;
            Patch next = cv->getHost().currentPatch();
            const int copy = next.add (s->kind, s->x + 40.0f, s->y + 40.0f);
            ModuleState dup = *s; // all of it: params, per-note, data (file, code), label
            dup.id = copy;
            dup.x = s->x + 40.0f;
            dup.y = s->y + 40.0f;
            *next.find (copy) = dup;
            cv->getHost().applyEdit (next, "duplicate");
            cv->refresh();
        }
        if (r == 3) cv->removeBox (boxId);
    });
}
} // namespace ilm

namespace ilm
{
// ---------------------------------------------------------- a box's file
bool BoxView::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (! kind->takesFile || files.size() != 1) return false;
    return juce::File (files[0]).hasFileExtension (kind->id == "dx7" ? "syx" : "wav;aif;aiff;flac;ogg;mp3;sf2;sfz");
}

void BoxView::filesDropped (const juce::StringArray& files, int, int)
{
    if (isInterestedInFileDrag (files)) canvas.setBoxData (id, files[0].toStdString());
}

juce::String BoxView::fileName() const
{
    const auto name = kind->id == "dx7" ? dx7BankName (data) : boxSampleName (data);
    return juce::String (name) + juce::String (juce::CharPointer_UTF8 ("  \xe2\x96\xbe"));
}

// The VOICE menu names the bank's voices (a one-voice file: just that one).
void BoxView::fillVoiceNames()
{
    if (voiceMenu == nullptr) return;
    const auto bank = loadDx7Bank (data);
    const int selected = voiceMenu->getSelectedItemIndex();
    voiceMenu->clear (juce::dontSendNotification);
    for (int v = 0; v < 32; ++v)
    {
        const bool has = bank != nullptr && v < (int) bank->names.size();
        voiceMenu->addItem (juce::String (v + 1) + "  " + (has ? juce::String (bank->names[(size_t) v]) : juce::String ("-")), v + 1);
        voiceMenu->setItemEnabled (v + 1, has);
    }
    voiceMenu->setSelectedItemIndex (selected, juce::dontSendNotification);
}

void BoxView::dx7Menu()
{
    juce::PopupMenu m;
    for (int b = 0; b < numDx7FactoryBanks(); ++b)
    {
        const auto d = "factory:" + std::to_string (b);
        m.addItem (1 + b, dx7FactoryBankName (b), true, data == d || (data.empty() && b == 0));
    }
    m.addSeparator();
    m.addItem (100, "Load a .syx bank...");
    juce::Component::SafePointer<BoxView> safe (this);
    m.showMenuAsync (IlanaTheme::menuOptions (&fileButton), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r < 100) { safe->canvas.setBoxData (safe->id, "factory:" + std::to_string (r - 1)); return; }
        safe->chooser = std::make_unique<juce::FileChooser> ("Load a DX7 bank", juce::File(), "*.syx");
        safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile())
                safe->canvas.setBoxData (safe->id, fc.getResult().getFullPathName().toStdString());
        });
    });
}

void BoxView::fileMenu()
{
    if (kind->id == "dx7") { dx7Menu(); return; }
    juce::PopupMenu m;
    for (int f = 0; f < numFactorySamples(); ++f)
    {
        const auto d = "factory:" + std::to_string (f);
        m.addItem (1 + f, boxSampleName (d), true, data == d || (data.empty() && f == 0));
    }
    m.addSeparator();
    juce::PopupMenu captures;
    for (int c = 0; c < Capture::numSlots; ++c)
        captures.addItem (200 + c, "Capture " + juce::String (c + 1), true, data == Capture::dataForSlot (c));
    m.addSubMenu ("Play a capture", captures);
    m.addItem (100, "Load a sample, SF2 or SFZ...");
    juce::Component::SafePointer<BoxView> safe (this);
    m.showMenuAsync (IlanaTheme::menuOptions (&fileButton), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r >= 200) { safe->canvas.setBoxData (safe->id, Capture::dataForSlot (r - 200)); return; }
        if (r < 100) { safe->canvas.setBoxData (safe->id, "factory:" + std::to_string (r - 1)); return; }
        safe->chooser = std::make_unique<juce::FileChooser> ("Load a sample, SF2 or SFZ", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.sf2;*.sfz");
        safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile())
                safe->canvas.setBoxData (safe->id, fc.getResult().getFullPathName().toStdString());
        });
    });
}

// The sample as ilanaSynth draws it: min / max per column, the played range
// (START..END) bright and the rest dim; Granular marks its position and grain.
void BoxView::paintSample (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto tint = colour();
    std::string error;
    const auto sample = loadBoxSample (data, &error);
    auto plot = r.withTrimmedTop (12.0f);
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    if (sample == nullptr || sample->getNumSamples() < 2)
    {
        g.setColour (Ui::text3);
        g.drawText (error.empty() ? juce::String ("NO SAMPLE") : juce::String (error).toUpperCase(), plot, juce::Justification::centred, true);
        return;
    }
    const auto& buf = sample->buffer;
    const int cols = juce::jmax (1, (int) plot.getWidth());
    const int frames = buf.getNumSamples();
    const bool granular = kind->id == "granular";
    const float from = granular ? 0.0f : value ("sample_start"), to = granular ? 1.0f : value ("sample_end");
    const float mid = plot.getCentreY(), half = plot.getHeight() * 0.5f;
    for (int x = 0; x < cols; ++x)
    {
        const int a = (int) ((juce::int64) frames * x / cols), b = juce::jmax (a + 1, (int) ((juce::int64) frames * (x + 1) / cols));
        float lo = 0.0f, hi = 0.0f;
        for (int c = 0; c < juce::jmin (2, buf.getNumChannels()); ++c)
        {
            const auto range = juce::FloatVectorOperations::findMinAndMax (buf.getReadPointer (c, a), b - a);
            lo = juce::jmin (lo, range.getStart());
            hi = juce::jmax (hi, range.getEnd());
        }
        const float t = (float) x / (float) cols;
        g.setColour (t >= from && t <= to ? tint.withAlpha (0.85f) : Ui::text3.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (plot.getX() + (float) x, mid - hi * half, 1.0f, juce::jmax (1.0f, (hi - lo) * half)));
    }
    if (granular)
    {
        const float pos = value ("grain_pos");
        const float width = juce::jlimit (2.0f, plot.getWidth(), (float) (value ("grain_size") / 1000.0 * sample->sampleRate / frames) * plot.getWidth());
        const float x = plot.getX() + pos * plot.getWidth();
        g.setColour (tint.withAlpha (0.18f));
        g.fillRect (juce::Rectangle<float> (x, plot.getY(), width, plot.getHeight()));
        g.setColour (tint);
        g.fillRect (juce::Rectangle<float> (x - 1.0f, plot.getY(), 2.0f, plot.getHeight()));
    }
    g.setColour (Ui::text3);
    const auto zones = sample->zones.size();
    const juce::String right = zones > 0 ? juce::String ((int) zones) + " ZONES" : juce::String (frames / sample->sampleRate, 2) + " S";
    g.drawText (right, r.withHeight (11.0f), juce::Justification::topRight, false);
    g.drawText (juce::String (sample->name).toUpperCase(), r.withHeight (11.0f).withTrimmedRight (70.0f), juce::Justification::topLeft, true);
}
// The voice's algorithm as the DX7 draws it: operator stacks over the
// carriers' line, the feedback loop on its operator, each operator's level
// (OP 1-6 x its output level) as how full its square is.
void BoxView::paintDx7 (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto tint = colour();
    std::string error;
    const auto bank = loadDx7Bank (data, &error);
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    if (bank == nullptr || bank->voices.empty())
    {
        g.setColour (Ui::text3);
        g.drawText (error.empty() ? juce::String ("NO VOICE") : juce::String (error).toUpperCase(), r, juce::Justification::centred, true);
        return;
    }
    const int v = juce::jlimit (0, (int) bank->voices.size() - 1, (int) std::lround (value ("voice")));
    const auto& voice = bank->voices[(size_t) v];
    const auto routes = Dx7::routing (voice[134]);
    g.setColour (Ui::text3);
    g.drawText (juce::String (bank->names[(size_t) v]), r.withHeight (11.0f).withTrimmedRight (90.0f), juce::Justification::topLeft, true);
    g.drawText ("ALGORITHM " + juce::String ((int) voice[134] + 1), r.withHeight (11.0f), juce::Justification::topRight, false);

    // Rows: a carrier sits on the bottom row; each modulator one row above
    // the highest operator it drives. Columns: carriers left to right, each
    // stack above its carrier.
    std::array<int, 6> row {}, col {};
    for (int pass = 0; pass < 6; ++pass)
        for (int s = 0; s < 6; ++s)
            for (int t = 0; t < 6; ++t)
                if (routes.modulates[(size_t) s][(size_t) t] && s != t)
                    row[(size_t) s] = juce::jmax (row[(size_t) s], row[(size_t) t] + 1);
    int nextCol = 0;
    for (int k = 0; k < 6; ++k)
        if (routes.carrier[(size_t) k]) col[(size_t) k] = nextCol++;
    for (int pass = 0; pass < 6; ++pass)
        for (int s = 5; s >= 0; --s)
            if (! routes.carrier[(size_t) s])
            {
                int target = -1;
                for (int t = 0; t < 6; ++t)
                    if (routes.modulates[(size_t) s][(size_t) t] && s != t && (target < 0 || row[(size_t) t] > row[(size_t) target])) target = t;
                if (target >= 0) col[(size_t) s] = col[(size_t) target];
            }
    // Operators sharing a cell move right.
    for (int a = 0; a < 6; ++a)
        for (int b = a + 1; b < 6; ++b)
            if (row[(size_t) a] == row[(size_t) b] && col[(size_t) a] == col[(size_t) b])
            {
                col[(size_t) b] = nextCol++;
            }
    int rows = 1, cols = juce::jmax (1, nextCol);
    for (int k = 0; k < 6; ++k) rows = juce::jmax (rows, row[(size_t) k] + 1);
    auto area = r.withTrimmedTop (14.0f).reduced (4.0f, 2.0f);
    const float cell = juce::jmin (area.getWidth() / (float) cols, area.getHeight() / (float) rows);
    const float sq = juce::jmin (24.0f, cell * 0.8f);
    const float x0 = area.getCentreX() - cell * (float) cols * 0.5f;
    auto centre = [&] (int k)
    {
        return juce::Point<float> (x0 + cell * ((float) col[(size_t) k] + 0.5f), area.getBottom() - cell * ((float) row[(size_t) k] + 0.5f));
    };
    g.setColour (Ui::text3.withAlpha (0.6f));
    for (int s = 0; s < 6; ++s)
        for (int t = 0; t < 6; ++t)
            if (routes.modulates[(size_t) s][(size_t) t] && s != t)
                g.drawLine (juce::Line<float> (centre (s), centre (t)), 1.5f);
    for (int k = 0; k < 6; ++k)
    {
        const auto c = centre (k);
        const auto box = juce::Rectangle<float> (sq, sq).withCentre (c);
        const float level = juce::jlimit (0.0f, 1.0f, (float) Dx7::op (voice, k + 1)[16] / 99.0f * 2.0f * value ("op" + std::to_string (k + 1)));
        g.setColour (Ui::bg);
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (tint.withAlpha (routes.carrier[(size_t) k] ? 0.55f : 0.3f));
        g.fillRoundedRectangle (box.withTrimmedTop (box.getHeight() * (1.0f - juce::jmin (1.0f, level))), 3.0f);
        g.setColour (routes.carrier[(size_t) k] ? tint : Ui::text2);
        g.drawRoundedRectangle (box, 3.0f, 1.3f);
        g.drawText (juce::String (k + 1), box, juce::Justification::centred, false);
        if (k == routes.feedbackOp && voice[135] > 0)
        {
            juce::Path loop;
            loop.startNewSubPath (box.getRight(), c.y);
            loop.cubicTo (box.getRight() + sq * 0.6f, c.y, box.getRight() + sq * 0.6f, box.getY() - sq * 0.4f, c.x, box.getY());
            g.strokePath (loop, juce::PathStrokeType (1.3f));
        }
    }
    g.setColour (tint.withAlpha (0.5f));
    g.drawLine (area.getX(), area.getBottom() + 1.0f, area.getRight(), area.getBottom() + 1.0f, 1.0f);
}
} // namespace ilm

void ilm::BoxView::relayoutLater()
{
    // (Not inside a menu's or button's own callback: the card may move it.)
    juce::Component::SafePointer<BoxView> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->relayoutIfNeeded(); });
}
