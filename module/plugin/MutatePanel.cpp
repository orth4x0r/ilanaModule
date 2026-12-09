#include "MutatePanel.h"

#include "Mutate.h"
#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;

MutatePanel::MutatePanel (CanvasHost& h) : host (h)
{
    title.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    const auto& m = host.currentPatch().mutate;
    for (auto* s : { &amount, &driftAmount, &driftRate })
    {
        s->setSliderStyle (juce::Slider::LinearHorizontal);
        s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
        for (auto* child : s->getChildren()) // (values end on the buttons' right edge)
            if (auto* l = dynamic_cast<juce::Label*> (child)) { l->setJustificationType (juce::Justification::centredRight); l->setBorderSize ({ 1, 0, 1, 2 }); }
        addAndMakeVisible (*s);
    }
    // (typed values apply on change; a drag applies when it ends)
    amount.onValueChange = [this] { amount.updateText(); if (! amount.isMouseButtonDown()) commit (amount, &MutateSettings::amount); };
    driftAmount.onValueChange = [this] { driftAmount.updateText(); if (! driftAmount.isMouseButtonDown()) commit (driftAmount, &MutateSettings::driftAmount); };
    driftRate.onValueChange = [this] { driftRate.updateText(); if (! driftRate.isMouseButtonDown()) commit (driftRate, &MutateSettings::driftRate); };
    amount.setRange (0.01, 1.0, 0.01);
    amount.setValue (m.amount, juce::dontSendNotification);
    amount.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; };
    amount.onDragEnd = [this] { commit (amount, &MutateSettings::amount); };
    driftAmount.setRange (0.01, 1.0, 0.01);
    driftAmount.setValue (m.driftAmount, juce::dontSendNotification);
    driftAmount.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + " %"; };
    driftAmount.onDragEnd = [this] { commit (driftAmount, &MutateSettings::driftAmount); };
    driftRate.setRange (0.005, 2.0, 0.005);
    driftRate.setSkewFactorFromMidPoint (0.1);
    driftRate.setValue (m.driftRate, juce::dontSendNotification);
    driftRate.textFromValueFunction = [] (double v) { return juce::String (v, 3) + " Hz"; };
    driftRate.onDragEnd = [this] { commit (driftRate, &MutateSettings::driftRate); };
    for (auto* s : { &amount, &driftAmount, &driftRate }) s->updateText();
    drift.setToggleState (m.drift, juce::dontSendNotification);
    drift.onClick = [this] { const bool on = drift.getToggleState(); settings ([on] (MutateSettings& s) { s.drift = on; }); };
    make.onClick = [this] { makeVariations(); };
    backButton.onClick = [this] { back(); };
    backButton.setEnabled (false);
    updateInfo();
    for (auto* l : { &title, &amountLabel, &driftLabel, &driftAmountLabel, &driftRateLabel, &info }) l->setBorderSize ({}); // (one left edge)
    info.setColour (juce::Label::textColourId, Ui::text3);
    for (auto* c : std::initializer_list<juce::Component*> { &title, &amountLabel, &driftLabel, &info, &make, &backButton, &drift, &driftAmountLabel, &driftRateLabel })
        addAndMakeVisible (*c);
    for (int i = 0; i < 8; ++i)
    {
        auto* b = picks.add (new juce::TextButton (juce::String (i + 1)));
        b->setClickingTogglesState (false);
        b->setColour (juce::TextButton::buttonOnColourId, accent());
        b->setEnabled (false);
        b->onClick = [this, i] { audition (i); };
        addAndMakeVisible (b);
    }
    setSize (440, 300);
}

void MutatePanel::updateInfo()
{
    const int locks = (int) host.currentPatch().mutate.locks.size();
    const juce::String lockText = juce::String (locks) + " locked (a box's right-click menu: Lock from Mutate). Cables never move.";
    info.setText (current >= 0 ? "Playing variation " + juce::String (current + 1) + " of 8. BACK returns to the patch you had. " + lockText
                  : variations.empty() ? "MAKE 8 rolls eight variations to audition. " + lockText : "Pick 1-8 to hear one. " + lockText,
                  juce::dontSendNotification);
}

void MutatePanel::edit (const Patch& next, const juce::String& what)
{
    host.applyEdit (next, what);
    if (onEdited) onEdited();
}

void MutatePanel::settings (const std::function<void (MutateSettings&)>& change)
{
    Patch next = host.currentPatch();
    change (next.mutate);
    // (Keep the audition's source in step: BACK returns to it with these settings.)
    if (! original.empty())
    {
        Patch o;
        std::string err;
        if (Patch::fromJson (original, o, err)) { o.mutate = next.mutate; original = o.toJson(); }
    }
    edit (next, "mutate settings");
}

void MutatePanel::commit (juce::Slider& s, float MutateSettings::* field)
{
    const float v = (float) s.getValue();
    if (host.currentPatch().mutate.*field == v) return; // (already in the patch)
    settings ([v, field] (MutateSettings& m) { m.*field = v; });
}

void MutatePanel::makeVariations()
{
    if (original.empty()) original = host.currentPatch().toJson();
    Patch base;
    std::string err;
    Patch::fromJson (original, base, err);
    variations.clear();
    const auto seed = (std::uint32_t) juce::Random::getSystemRandom().nextInt();
    for (int i = 0; i < 8; ++i) variations.push_back (mutatePatch (base, base.mutate.amount, seed + (std::uint32_t) i * 7919u));
    for (auto* b : picks) { b->setEnabled (true); b->setToggleState (false, juce::dontSendNotification); }
    current = -1;
    updateInfo();
}

void MutatePanel::audition (int index)
{
    if (index < 0 || index >= (int) variations.size()) return;
    current = index;
    for (int i = 0; i < picks.size(); ++i) picks[i]->setToggleState (i == index, juce::dontSendNotification);
    backButton.setEnabled (true);
    Patch v = variations[(size_t) index];
    v.mutate = host.currentPatch().mutate; // (the settings now, not those at MAKE)
    edit (v, "mutate"); // (the editor folds a run of these into one undo step)
    updateInfo();
}

void MutatePanel::back()
{
    Patch o;
    std::string err;
    if (original.empty() || ! Patch::fromJson (original, o, err)) return;
    edit (o, "mutate back");
    current = -1;
    for (auto* b : picks) b->setToggleState (false, juce::dontSendNotification);
    updateInfo();
}

void MutatePanel::paint (juce::Graphics& g)
{
    g.fillAll (Ui::panel);
    g.setColour (Ui::line);
    g.drawRect (getLocalBounds());
}

void MutatePanel::resized()
{
    auto r = getLocalBounds().reduced (14, 12);
    title.setBounds (r.removeFromTop (24));
    r.removeFromTop (4);
    // (Every slider the same length: names in one column, sliders to the edge.)
    auto a = r.removeFromTop (30);
    amountLabel.setBounds (a.removeFromLeft (92));
    amount.setBounds (a.withTrimmedLeft (-11)); // (track on the same edge as the switch below)
    r.removeFromTop (6);
    auto row = r.removeFromTop (34);
    backButton.setBounds (row.removeFromRight (70).reduced (0, 3));
    row.removeFromRight (6);
    make.setBounds (row.removeFromRight (90).reduced (0, 3));
    row.removeFromRight (8);
    const int w = row.getWidth() / 8;
    for (int i = 0; i < picks.size(); ++i) // (first pick on the labels' left edge)
        picks[i]->setBounds (row.removeFromLeft (w).withTrimmedLeft (i == 0 ? 0 : 4).reduced (0, 3));
    r.removeFromTop (12);
    auto d = r.removeFromTop (28);
    driftLabel.setBounds (d.removeFromLeft (92));
    drift.setBounds (d.withTrimmedLeft (-4));
    auto da = r.removeFromTop (30);
    driftAmountLabel.setBounds (da.removeFromLeft (92).withTrimmedLeft (12)); // (DRIFT's own rows, set in under it)
    driftAmount.setBounds (da.withTrimmedLeft (-11));
    auto dr = r.removeFromTop (30);
    driftRateLabel.setBounds (dr.removeFromLeft (92).withTrimmedLeft (12));
    driftRate.setBounds (dr.withTrimmedLeft (-11));
    r.removeFromTop (8);
    info.setBounds (r.removeFromTop (40));
}
} // namespace ilm
