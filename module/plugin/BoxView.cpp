#include "BoxView.h"
#include "BoxPictures.h"
#include "PinStyle.h"
#include "Tables.h"

#include "dsp/FmAlgorithms.h"
#include "dsp/LfoShape.h"
#include "dsp/Wavetable.h"
#include "gui/IlanaLookAndFeel.h"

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

// A knob from ilanaSynth's look, with the value written in its cap.
class Knob : public juce::Slider
{
public:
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
        const float pos = (float) valueToProportionOfLength (v);
        const float origin = getMinimum() < 0.0 && getMaximum() > 0.0 ? (float) valueToProportionOfLength (0.0) : 0.0f;
        const float a0 = start + origin * (end - start), a1 = start + pos * (end - start);
        const auto colour = findColour (juce::Slider::rotarySliderFillColourId);
        const bool hover = isMouseOverOrDragging();

        juce::Path track;
        track.addCentredArc (c.x, c.y, radius, radius, 0.0f, start, end, true);
        g.setColour (Ui::track.interpolatedWith (juce::Colours::white, hover ? 0.05f : 0.0f));
        g.strokePath (track, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (std::abs (a1 - a0) > 0.01f)
        {
            juce::Path arc;
            arc.addCentredArc (c.x, c.y, radius, radius, 0.0f, juce::jmin (a0, a1), juce::jmax (a0, a1), true);
            g.setColour (colour);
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
        g.setColour (Ui::text);
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre (dot));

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
};
} // namespace

struct BoxView::Control
{
    int param = 0;          // -1: a plugin macro knob (not a box knob)
    bool knob = false;
    std::string label;      // macro knobs: their name
    std::unique_ptr<juce::Component> comp;
    std::unique_ptr<juce::SliderParameterAttachment> attachment;
    juce::Rectangle<int> labelArea;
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
    perNote = state.perNote;
    for (auto& p : kind->params)
    {
        const auto it = state.params.find (p.id);
        values[p.id] = it != state.params.end() ? it->second : p.def;
    }
    // Every box has a picture (ilana 2026-12-07), but a box with nothing to show.
    hasPicture = true;
    if ((fxPicture = makeFxPicture (*kind, colourFor (*kind))) != nullptr)
    {
        for (auto& [pid, v] : values) fxPicture->set (pid, v);
        addAndMakeVisible (fxPicture->component());
    }
    build();
}

BoxView::~BoxView() = default;

void BoxView::build()
{
    controls.clear();
    for (int p = 0; p < (int) kind->params.size(); ++p)
    {
        const auto& def = kind->params[(size_t) p];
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
            k->onDragEnd = [this] { canvas.getHost().knobGestureEnded(); };
            ctl->comp = std::move (k);
        }
        else if (def.kind == ParamKind::Toggle)
        {
            auto b = std::make_unique<juce::ToggleButton> (def.name);
            b->setToggleState (values[pid] > 0.5f, juce::dontSendNotification);
            auto* raw = b.get();
            b->onClick = [this, raw, pid]
            {
                values[pid] = raw->getToggleState() ? 1.0f : 0.0f;
                if (fxPicture != nullptr) fxPicture->set (pid, values[pid]);
                canvas.getHost().knobMoved (id, pid, values[pid]);
                canvas.getHost().knobGestureEnded();
            };
            ctl->comp = std::move (b);
        }
        else
        {
            auto m = std::make_unique<juce::ComboBox>();
            for (size_t i = 0; i < def.choices.size(); ++i) m->addItem (def.choices[i], (int) i + 1);
            m->setSelectedItemIndex ((int) std::lround (values[pid] - def.min), juce::dontSendNotification);
            auto* raw = m.get();
            m->onChange = [this, raw, pid, &def]
            {
                values[pid] = def.min + (float) raw->getSelectedItemIndex();
                if (fxPicture != nullptr) fxPicture->set (pid, values[pid]);
                canvas.getHost().knobMoved (id, pid, values[pid]);
                canvas.getHost().knobGestureEnded();
                repaint();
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
        for (int m = 0; m < 8; ++m)
        {
            auto ctl = std::make_unique<Control>();
            ctl->param = -1;
            ctl->knob = true;
            ctl->label = "Macro " + std::to_string (bank + m + 1);
            auto k = std::make_unique<Knob> (macroDefs[(size_t) (bank + m)]);
            k->setColour (juce::Slider::rotarySliderFillColourId, colour());
            if (auto* param = canvas.getHost().macroParam (bank + m))
                ctl->attachment = std::make_unique<juce::SliderParameterAttachment> (*param, *k);
            k->onValueChange = [this] { repaint(); }; // (the picture's bars follow)
            ctl->comp = std::move (k);
            addAndMakeVisible (*ctl->comp);
            controls.push_back (std::move (ctl));
        }
    }

    layoutSections();
    contentHeight = header + (hasPicture ? picture + 8 : 0) + 10;
    for (auto& sec : sections)
    {
        int menus = 0, knobs = 0;
        for (int ci : sec.controls) (controls[(size_t) ci]->knob ? knobs : menus)++;
        contentHeight += (sec.title.isEmpty() ? 0 : sectionTitle) + menus * menuRow + (knobs + 2) / 3 * knobCell;
    }
    updateSize();
}

void BoxView::layoutSections()
{
    sections.clear();
    std::vector<bool> placed (controls.size(), false);
    auto controlFor = [this] (int param)
    {
        for (size_t i = 0; i < controls.size(); ++i)
            if (controls[i]->param == param) return (int) i;
        return -1;
    };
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
}

void BoxView::updateSize()
{
    const int portRows = juce::jmax ((int) (kind->inputs.size() + modulated.size()) + (modulated.empty() ? 0 : 1), (int) kind->outputs.size());
    setSize ((isCompact() ? compactWidth : cardWidth) + 2 * side, juce::jmax (contentHeight, header + 16 + portRows * 26));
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
    const float bankBefore = value ("bank");
    for (auto& c : controls)
    {
        if (c->param < 0) continue;
        const auto& def = kind->params[(size_t) c->param];
        const auto it = state.params.find (def.id);
        const float v = it != state.params.end() ? it->second : def.def;
        values[def.id] = v;
        if (fxPicture != nullptr) fxPicture->set (def.id, v);
        if (auto* k = dynamic_cast<juce::Slider*> (c->comp.get()))
        {
            if (! k->isMouseButtonDown()) k->setValue (v, juce::dontSendNotification);
        }
        else if (auto* b = dynamic_cast<juce::ToggleButton*> (c->comp.get())) b->setToggleState (v > 0.5f, juce::dontSendNotification);
        else if (auto* m = dynamic_cast<juce::ComboBox*> (c->comp.get())) m->setSelectedItemIndex ((int) std::lround (v - def.min), juce::dontSendNotification);
    }
    // The Macros box's bank changed: its eight knobs follow (later, not inside the menu's own callback).
    if (kind->id == "macros" && value ("bank") != bankBefore)
    {
        juce::Component::SafePointer<BoxView> safe (this);
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) { safe->build(); safe->resized(); safe->repaint(); } });
    }
    repaint();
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
        if (c->param >= 0 && (c->comp->getBounds().toFloat().expanded (4.0f).contains (p) || c->labelArea.toFloat().contains (p)))
            return c->param;
    return -1;
}

juce::Point<float> BoxView::knobCentre (int param) const
{
    for (auto& c : controls)
        if (c->param == param)
        {
            const auto b = c->comp->getBounds().toFloat();
            return c->knob ? b.getCentre() : juce::Point<float> (b.getX() + 10.0f, b.getCentreY());
        }
    return cardArea().getCentre();
}

juce::Rectangle<float> BoxView::pillArea() const
{
    const auto c = cardArea();
    // A compact part's PER NOTE / ONCE is a small round tag (its title needs the room).
    if (isCompact()) return { c.getRight() - 30.0f, c.getY() + 9.0f, 20.0f, 20.0f };
    return { c.getRight() - 84.0f, c.getY() + 9.0f, 74.0f, 20.0f };
}

void BoxView::resized()
{
    const auto card = cardArea().toNearestInt();
    if (fxPicture != nullptr)
        fxPicture->component().setBounds (card.getX() + 8, card.getY() + header, card.getWidth() - 16, picture);
    int y = card.getY() + header + (hasPicture ? picture + 8 : 0);
    const int innerX = card.getX() + 8, innerW = card.getWidth() - 16;
    const int cell = innerW / 3;
    for (auto& sec : sections)
    {
        sec.titleArea = sec.title.isEmpty() ? juce::Rectangle<int>() : juce::Rectangle<int> (innerX, y, innerW, sectionTitle);
        y += sec.titleArea.getHeight();
        for (int ci : sec.controls)
        {
            auto& c = controls[(size_t) ci];
            if (c->knob) continue;
            // Menus carry their name at the left (two menus would read alike).
            const bool named = dynamic_cast<juce::ComboBox*> (c->comp.get()) != nullptr;
            c->comp->setBounds (innerX + (named ? 62 : 0), y + 2, innerW - (named ? 62 : 0), menuRow - 4);
            c->labelArea = named ? juce::Rectangle<int> (innerX, y + 2, 58, menuRow - 4) : juce::Rectangle<int>();
            y += menuRow;
        }
        int k = 0;
        for (int ci : sec.controls)
        {
            auto& c = controls[(size_t) ci];
            if (! c->knob) continue;
            const int col = k % 3, row = k / 3;
            const auto cellArea = juce::Rectangle<int> (innerX + col * cell, y + row * knobCell, cell, knobCell);
            c->comp->setBounds (cellArea.withHeight (46).reduced (4, 0));
            c->labelArea = cellArea.withTrimmedTop (46).withHeight (16);
            ++k;
        }
        y += (k + 2) / 3 * knobCell;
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

    // Header: tag, name, PER NOTE / ONCE.
    auto head = card.toNearestInt().withHeight (header).reduced (12, 0);
    paintCardTitle (g, head.withTrimmedRight (isCompact() ? 26 : 90), juce::String (kind->name).toUpperCase(), tint);
    const auto pill = pillArea();
    const auto pc = perNote ? perNoteColour : onceColour;
    const bool fixed = ! kind->canSwitch();
    g.setColour (pc.withAlpha (fixed ? 0.08f : 0.14f));
    g.fillRoundedRectangle (pill, 10.0f);
    g.setColour (pc.withAlpha (fixed ? 0.35f : 0.8f));
    g.drawRoundedRectangle (pill.reduced (0.5f), 10.0f, 1.0f);
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    g.drawText (isCompact() ? (perNote ? "N" : "1") : (perNote ? "PER NOTE" : "ONCE"), pill, juce::Justification::centred, false);

    if (hasPicture && fxPicture == nullptr)
    {
        const auto well = juce::Rectangle<float> (card.getX() + 8.0f, card.getY() + (float) header, card.getWidth() - 16.0f, (float) picture);
        paintWell (g, well, 6.0f);
        paintPicture (g, well.reduced (6.0f, 6.0f));
    }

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

    // Knob names.
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    for (auto& c : controls)
        if (! c->knob && ! c->labelArea.isEmpty())
        {
            g.setColour (Ui::text3);
            g.drawText (juce::String (kind->params[(size_t) c->param].name).toUpperCase(), c->labelArea, juce::Justification::centredLeft, false);
        }
    for (auto& c : controls)
        if (c->knob)
        {
            g.setColour (Ui::text2);
            const auto name = c->param >= 0 ? kind->params[(size_t) c->param].name : c->label;
            g.drawText (juce::String (name).toUpperCase(), c->labelArea, juce::Justification::centredTop, false);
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
    for (int i = 0; i < (int) kind->inputs.size(); ++i)
    {
        const auto p = inputPos (i);
        const auto& def = kind->inputs[(size_t) i];
        PinStyle::paint (g, p, def.type, plugged (true, def.id), Ui::bg);
        g.setColour (Ui::text3);
        g.drawText (juce::String (def.name).toUpperCase(), juce::Rectangle<float> (p.x - side, p.y - 7.0f, side - 10.0f, 14.0f), juce::Justification::centredRight, false);
    }
    // (Out's output is the plugin's own: not a port to wire.)
    for (int i = 0; kind->id != "out" && i < (int) kind->outputs.size(); ++i)
    {
        const auto p = outputPos (i);
        const auto& def = kind->outputs[(size_t) i];
        PinStyle::paint (g, p, def.type, plugged (false, def.id), Ui::bg);
        g.setColour (Ui::text3);
        g.drawText (juce::String (def.name).toUpperCase(), juce::Rectangle<float> (p.x + 10.0f, p.y - 7.0f, side - 10.0f, 14.0f), juce::Justification::centredLeft, false);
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
        g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92 ")) + juce::String (kind->params[(size_t) param].name).toUpperCase(),
                    juce::Rectangle<float> (p.x - side - 4.0f, p.y - 7.0f, side - 6.0f, 14.0f), juce::Justification::centredRight, false);
    }
}

void BoxView::paintPicture (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto tint = colour();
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
    auto plot = [&] (const std::function<float (float)>& f, float lo, float hi)
    {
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
        const auto names = Tables::names();
        const int ti = (int) value ("table");
        if (ti >= 0 && ti < (int) names.size())
            g.drawText (juce::String (names[(size_t) ti]).toUpperCase(), r.withHeight (12.0f), juce::Justification::topLeft, false);
    }
    else if (kind->id == "env")
    {
        const float a = value ("attack"), d = value ("decay"), s = value ("sustain"), rel = value ("release");
        auto shape = [] (float x) { return std::log1p (x * 20.0f); };
        const float ta = shape (a), td = shape (d), tr = shape (rel), hold = 0.6f;
        const float total = ta + td + hold + tr;
        plot ([=] (float t)
        {
            const float x = t * total;
            if (x < ta) return x / juce::jmax (1e-4f, ta);
            if (x < ta + td) return 1.0f - (1.0f - s) * (x - ta) / juce::jmax (1e-4f, td);
            if (x < ta + td + hold) return s;
            return s * (1.0f - (x - ta - td - hold) / juce::jmax (1e-4f, tr));
        }, -0.05f, 1.08f);
    }
    else if (kind->id == "lfo")
    {
        const int shape = (int) value ("shape");
        plot ([shape] (float t)
        {
            if (shape == LfoShapes::SampleHold)
            {
                static const float steps[] { 0.3f, -0.7f, 0.9f, -0.2f, 0.5f, -0.9f, 0.1f, 0.7f };
                return steps[juce::jlimit (0, 7, (int) (t * 8.0f))];
            }
            return lfoShapeValue (shape, std::fmod ((double) t * 2.0, 1.0));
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
        for (int i = 0; i < whites; ++i)
        {
            g.setColour (Ui::text.withAlpha (0.85f));
            g.fillRect (juce::Rectangle<float> (r.getX() + w * (float) i + 0.5f, r.getY(), w - 1.0f, r.getHeight()));
        }
        static const int blackAfter[] { 0, 1, 3, 4, 5 };
        for (int oct = 0; oct < 2; ++oct)
            for (int b : blackAfter)
            {
                g.setColour (Ui::well);
                g.fillRect (juce::Rectangle<float> (r.getX() + w * (float) (oct * 7 + b + 1) - w * 0.3f, r.getY(), w * 0.6f, r.getHeight() * 0.6f));
            }
        return;
    }

    g.setColour (tint);
    g.strokePath (path, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

bool BoxView::hitTest (int x, int y)
{
    const auto p = juce::Point<float> ((float) x, (float) y);
    return cardArea().contains (p) || inputAt (p) >= 0 || outputAt (p) >= 0 || modPortAt (p) >= 0;
}

void BoxView::mouseDown (const juce::MouseEvent& e)
{
    const auto p = e.position;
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
    if (pillArea().contains (p) && kind->canSwitch()) { canvas.togglePerNote (id); return; }
    dragging = Drag::Move;
    grabOffset = e.getEventRelativeTo (getParentComponent()).getPosition() - getPosition();
    toFront (false);
}

void BoxView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == Drag::Port) canvas.portDragged (e);
    else if (dragging == Drag::Move)
    {
        const auto at = e.getEventRelativeTo (getParentComponent()).getPosition() - grabOffset;
        setTopLeftPosition (juce::jmax (0, at.x), juce::jmax (0, at.y));
        getParentComponent()->repaint();
    }
}

void BoxView::mouseUp (const juce::MouseEvent& e)
{
    if (dragging == Drag::Port) canvas.portReleased (e);
    else if (dragging == Drag::Move && e.getDistanceFromDragStart() > 2)
        canvas.moveBox (id, getPosition().toFloat());
    dragging = Drag::None;
}

void BoxView::boxMenu()
{
    juce::PopupMenu m;
    if (kind->canSwitch()) m.addItem (1, perNote ? "Run once (summed)" : "Run per note");
    m.addItem (2, "Duplicate");
    m.addSeparator();
    auto pickedNow = canvas.getPicked();
    if (std::find (pickedNow.begin(), pickedNow.end(), id) == pickedNow.end()) pickedNow.push_back (id);
    m.addItem (4, pickedNow.size() > 1 ? "Group " + juce::String ((int) pickedNow.size()) + " boxes" : juce::String ("Put in a group"));
    const int inGroup = canvas.groupOf (id);
    if (inGroup != 0) m.addItem (5, "Ungroup");
    m.addSeparator();
    m.addItem (3, "Delete");
    juce::Component::SafePointer<BoxView> safe (this);
    Canvas* cv = &canvas;
    const int boxId = id;
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [cv, boxId, safe, pickedNow, inGroup] (int r)
    {
        if (r == 4) { cv->groupBoxes (pickedNow); return; }
        if (r == 5) { cv->ungroup (inGroup); return; }
        if (r == 1) cv->togglePerNote (boxId);
        if (r == 2 && safe != nullptr)
        {
            const auto* s = cv->getHost().currentPatch().find (boxId);
            if (s == nullptr) return;
            Patch next = cv->getHost().currentPatch();
            const int copy = next.add (s->kind, s->x + 40.0f, s->y + 40.0f);
            next.find (copy)->params = s->params;
            next.find (copy)->perNote = s->perNote;
            cv->getHost().applyEdit (next, "duplicate");
            cv->refresh();
        }
        if (r == 3) cv->removeBox (boxId);
    });
}
} // namespace ilm
