#include "CableToolsPanel.h"

#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;

CableToolsPanel::CableToolsPanel (CanvasHost& h, const Cable& cable) : host (h), ends (cable)
{
    const auto& patch = host.currentPatch();
    const auto* fromBox = patch.find (cable.fromId);
    const auto* toBox = patch.find (cable.toId);
    const auto* fromKind = fromBox != nullptr ? findKind (fromBox->kind) : nullptr;
    const auto* toKind = toBox != nullptr ? findKind (toBox->kind) : nullptr;
    if (fromKind != nullptr)
        if (const int o = fromKind->outputIndex (cable.fromPort); o >= 0)
            audio = fromKind->outputs[(size_t) o].type == PortType::Audio && ! cable.toParam();
    auto name = [] (const KindDef* k, const ModuleState* b) { return b == nullptr ? juce::String() : juce::String (b->label.empty() ? (k != nullptr ? k->name : b->kind) : b->label); };
    title.setText ("CABLE  " + name (fromKind, fromBox) + " > " + name (toKind, toBox), juce::dontSendNotification);
    title.setFont (juce::FontOptions (15.0f, juce::Font::bold));

    for (auto* s : { &gain, &curve, &slew, &delay })
    {
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 72, 22);
        // Values end on the menus' right edge (one right edge for the panel).
        for (auto* child : s->getChildren())
            if (auto* l = dynamic_cast<juce::Label*> (child)) { l->setJustificationType (juce::Justification::centredRight); l->setBorderSize ({ 1, 0, 1, 2 }); }
        s->onValueChange = [this, s] { if (s == &gain) depthTouched = true; s->updateText(); if (! s->isMouseButtonDown()) apply(); }; // (typed values; a drag applies at its end)
        s->onDragEnd = [this] { apply(); };
        addAndMakeVisible (*s);
    }
    if (audio)
    {
        gain.setRange (0.0, 2.0, 0.01);
        gain.textFromValueFunction = [] (double v) { return v <= 0.0 ? juce::String ("-inf dB") : juce::String (juce::Decibels::gainToDecibels (v), 1) + " dB"; };
    }
    else
    {
        gain.setRange (-1.0, 1.0, 0.01);
        gain.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; };
    }
    curve.setRange (-1.0, 1.0, 0.01);
    curve.textFromValueFunction = [] (double v) { return std::abs (v) < 1e-4 ? juce::String ("straight") : (v > 0 ? "exp " : "log ") + juce::String (std::abs (v), 2); };
    slew.setRange (0.0, CableTools::maxSlewMs, 0.1);
    slew.setSkewFactorFromMidPoint (60.0);
    slew.textFromValueFunction = [] (double v) { return v <= 0.0 ? juce::String ("off") : juce::String (v, v < 10 ? 1 : 0) + " ms"; };
    delay.setRange (0.0, CableTools::maxDelayMs, 0.1);
    delay.setSkewFactorFromMidPoint (40.0);
    delay.textFromValueFunction = [] (double v) { return v <= 0.0 ? juce::String ("off") : juce::String (v, v < 10 ? 1 : 0) + " ms"; };

    int id = 1;
    for (auto& n : CableTools::polarityNames()) polarity.addItem (n, id++);
    id = 1;
    for (auto& n : CableTools::quantizeNames()) quantize.addItem (n, id++);
    polarity.onChange = [this] { apply(); };
    quantize.onChange = [this] { apply(); };
    reset.onClick = [this]
    {
        Cable plain = ends;
        plain.tools = {};
        const double depth = gain.getValue(); // (the panel's live depth, not the one at open)
        readFrom (plain);
        gain.setValue (audio ? 1.0 : depth, juce::dontSendNotification);
        gain.updateText();
        depthTouched = true;
        apply();
    };
    info.setText (audio ? "On audio, SLEW is a gentle low-pass and QUANTIZE a crusher." : "QUANTIZE Semitones snaps a KEY or pitch signal to notes.", juce::dontSendNotification);
    info.setColour (juce::Label::textColourId, Ui::text3);
    for (auto* c : std::initializer_list<juce::Component*> { &title, &gainLabel, &polarityLabel, &curveLabel, &quantizeLabel, &slewLabel,
                                                            &delayLabel, &info, &polarity, &quantize, &reset })
        addAndMakeVisible (*c);
    for (auto& c : patch.cables)
        if (c.sameEnds (cable)) { readFrom (c); break; }
    setSize (440, 300);
}

void CableToolsPanel::readFrom (const Cable& c)
{
    gain.setValue (c.depth, juce::dontSendNotification);
    curve.setValue (c.tools.curve, juce::dontSendNotification);
    slew.setValue (c.tools.slewMs, juce::dontSendNotification);
    delay.setValue (c.tools.delayMs, juce::dontSendNotification);
    polarity.setSelectedId (c.tools.polarity + 1, juce::dontSendNotification);
    quantize.setSelectedId (c.tools.quantize + 1, juce::dontSendNotification);
    for (auto* s : { &gain, &curve, &slew, &delay }) s->updateText();
}

void CableToolsPanel::apply()
{
    Patch next = host.currentPatch();
    for (auto& c : next.cables)
        if (c.sameEnds (ends))
        {
            // On ARM64, JUCE's NormalisableRange::snapToLegalValue computes
            // (-1.0 + 0.01 * 100.0) with FMA as ~2.08e-17 instead of 0.0.
            auto zeroNear = [] (double v) { return std::abs (v) < 1e-6 ? 0.0f : (float) v; };
            CableTools t;
            t.curve = zeroNear (curve.getValue());
            t.slewMs = zeroNear (slew.getValue());
            t.delayMs = zeroNear (delay.getValue());
            t.polarity = juce::jmax (0, polarity.getSelectedId() - 1);
            t.quantize = juce::jmax (0, quantize.getSelectedId() - 1);
            const float depth = depthTouched ? zeroNear (gain.getValue()) : c.depth; // (never rewrite a depth the panel's range can't show)
            if (t == c.tools && depth == c.depth) return; // wheel ticks call this twice
            c.tools = t;
            c.depth = depth;
            host.applyEdit (next, "cable tools");
            if (onEdited) onEdited();
            return;
        }
}

void CableToolsPanel::setTools (const CableTools& t, float depth)
{
    Cable c = ends;
    c.tools = t;
    c.depth = depth;
    readFrom (c);
    depthTouched = true;
    apply();
}

void CableToolsPanel::paint (juce::Graphics& g)
{
    g.fillAll (Ui::panel);
}

void CableToolsPanel::resized()
{
    auto r = getLocalBounds().reduced (14, 12);
    title.setBounds (r.removeFromTop (24));
    r.removeFromTop (6);
    auto row = [&r] (juce::Label& l, juce::Component& c)
    {
        auto line = r.removeFromTop (28);
        l.setBounds (line.removeFromLeft (92));
        // (a slider's track starts a thumb's radius in: pulled left so tracks and menus share one edge)
        c.setBounds (dynamic_cast<juce::Slider*> (&c) != nullptr ? line.withTrimmedLeft (-11) : line);
        r.removeFromTop (6);
    };
    row (gainLabel, gain);
    row (polarityLabel, polarity);
    row (curveLabel, curve);
    row (quantizeLabel, quantize);
    row (slewLabel, slew);
    row (delayLabel, delay);
    auto bottom = r.removeFromBottom (28);
    reset.setBounds (bottom.removeFromRight (80));
    info.setBounds (bottom);
}
} // namespace ilm
