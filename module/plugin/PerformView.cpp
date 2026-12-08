#include "PerformView.h"

#include "gui/IlanaLookAndFeel.h"

#include <set>

namespace ilm
{
using namespace IlanaTheme;
namespace
{
const char* const padIds[] { "stutter", "stutter2", "reverse", "dive", "freeze", "crush" };
const char* const padNames[] { "STUTTER", "STUTTER 2", "REVERSE", "DIVE", "FREEZE", "CRUSH" };

std::set<int> macrosUsed (const Patch& p)
{
    std::set<int> used;
    for (auto& c : p.cables)
        if (const auto* m = p.find (c.fromId); m != nullptr && m->kind == "macros" && c.fromPort.size() > 1 && c.fromPort[0] == 'm')
            used.insert (std::atoi (c.fromPort.c_str() + 1) - 1);
    if (p.scenes.size() >= 2 && p.sceneControl.source == SceneControl::byMacro) used.insert (p.sceneControl.macro);
    return used;
}

// A pad: lit and held while the mouse is down on it.
struct Pad : juce::Component
{
    Pad (PerformView& v, int box, int index) : view (v), boxId (box), pad (index) {}
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (3.0f);
        g.setColour (down ? accent() : Ui::raised);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (down ? accent() : Ui::line);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
        g.setColour (down ? Ui::bg : Ui::text);
        g.setFont (font (TextSize::large, true));
        g.drawText (padNames[pad], r, juce::Justification::centred, false);
    }
    void mouseDown (const juce::MouseEvent&) override { set (true); }
    void mouseUp (const juce::MouseEvent&) override { set (false); }
    void set (bool on) { down = on; view.pressPad (boxId, pad, on); repaint(); }
    PerformView& view;
    int boxId, pad;
    bool down = false;
};
} // namespace

PerformView::PerformView (ModuleProcessor& p, CanvasHost& h) : processor (p), host (h) { refresh(); startTimerHz (15); }
PerformView::~PerformView() { stopTimer(); attachments.clear(); }

bool PerformView::hasSomething (const Patch& p)
{
    if (! macrosUsed (p).empty() || p.scenes.size() >= 2) return true;
    for (auto& m : p.modules) if (m.kind == "throw") return true;
    return false;
}

void PerformView::pressPad (int moduleId, int pad, bool down)
{
    if (pad < 0 || pad >= 6) return;
    processor.getEngine().setParam (moduleId, padIds[pad], down ? 1.0f : 0.0f);
}

void PerformView::jumpToScene (int scene)
{
    const auto& p = host.currentPatch();
    if (scene < 0 || scene >= (int) p.scenes.size()) return;
    if (p.sceneControl.source == SceneControl::byMacro && p.scenes.size() >= 2)
    {
        if (auto* m = processor.getMacro (p.sceneControl.macro))
            m->setValueNotifyingHost ((float) scene / (float) (p.scenes.size() - 1));
        return;
    }
    Patch next = p;
    next.applyScene (next.scenes[(size_t) scene]);
    host.applyEdit (next, "recall scene");
}

void PerformView::refresh()
{
    attachments.clear();
    knobs.clear();
    knobLabels.clear();
    macroTargets.clear();
    sceneButtons.clear();
    pads.clear();
    throwBoxes.clear();
    const auto& p = host.currentPatch();
    // Macros: 1-8 always (the host's first eight), 9-16 when the patch uses one.
    const auto used = macrosUsed (p);
    const int count = (! used.empty() && *used.rbegin() >= 8) ? Patch::numMacros : 8;
    for (int m = 0; m < count; ++m)
    {
        auto* k = knobs.add (new juce::Slider (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox));
        addAndMakeVisible (k);
        if (auto* param = processor.getMacro (m)) attachments.add (new juce::SliderParameterAttachment (*param, *k));
        k->setAlpha (used.count (m) != 0 ? 1.0f : 0.45f);
        auto* l = knobLabels.add (new juce::Label ({}, "MACRO " + juce::String (m + 1)));
        l->setJustificationType (juce::Justification::centred);
        l->setFont (font (TextSize::body, true));
        l->setColour (juce::Label::textColourId, used.count (m) != 0 ? Ui::text : Ui::text3);
        addAndMakeVisible (l);
        // What it moves, under its name (box + knob, first three).
        juce::StringArray what;
        for (auto& c : p.cables)
            if (const auto* src = p.find (c.fromId); src != nullptr && src->kind == "macros" && c.fromPort == "m" + std::to_string (m + 1) && c.toParam())
                if (const auto* dst = p.find (c.toId))
                    if (const auto* k = findKind (dst->kind))
                    {
                        const int pi = k->paramIndex (c.paramId());
                        what.add ((pi >= 0 ? juce::String (k->params[(size_t) pi].name) : juce::String (c.paramId())).toUpperCase());
                    }
        if (p.scenes.size() >= 2 && p.sceneControl.source == SceneControl::byMacro && p.sceneControl.macro == m) what.insert (0, "SCENES");
        what.removeDuplicates (false);
        macroTargets.push_back (what.size() > 3 ? what[0] + ", " + what[1] + ", " + what[2] + juce::String (" +") + juce::String (what.size() - 3) : what.joinIntoString (", "));
    }
    for (int s = 0; s < (int) p.scenes.size(); ++s)
    {
        auto* b = sceneButtons.add (new juce::TextButton (juce::String (p.scenes[(size_t) s].name).toUpperCase()));
        b->onClick = [this, s] { jumpToScene (s); };
        addAndMakeVisible (b);
    }
    for (auto& m : p.modules)
        if (m.kind == "throw")
        {
            throwBoxes.push_back (m.id);
            for (int pad = 0; pad < 6; ++pad) addAndMakeVisible (pads.add (new Pad (*this, m.id, pad)));
        }
    resized();
    repaint();
}

void PerformView::resized()
{
    sections.clear();
    auto r = getLocalBounds().reduced (24, 18);
    const auto& p = host.currentPatch();
    auto take = [&] (const juce::String& title, int height)
    {
        auto area = r.removeFromTop (height + 26);
        r.removeFromTop (14);
        sections.push_back ({ title, area });
        return area.withTrimmedTop (26);
    };
    // MACROS: two rows of eight when all sixteen show.
    const int perRow = 8, rowsOfKnobs = (knobs.size() + perRow - 1) / perRow, rowH = 150;
    auto km = take ("MACROS", rowsOfKnobs * rowH);
    const int w = km.getWidth() / perRow;
    for (int i = 0; i < knobs.size(); ++i)
    {
        auto cell = juce::Rectangle<int> (km.getX() + (i % perRow) * w, km.getY() + (i / perRow) * rowH, w, rowH);
        cell.removeFromBottom (20); // (what it moves, painted)
        knobLabels[i]->setBounds (cell.removeFromBottom (22));
        knobs[i]->setBounds (cell.withSizeKeepingCentre (100, 100));
    }
    if (! sceneButtons.isEmpty())
    {
        auto sr = take (p.sceneControl.source == SceneControl::byTimeline ? "SCENES (THE TIMELINE PLAYS THEM; A CLICK RECALLS)"
                        : p.sceneControl.source == SceneControl::byMacro ? "SCENES (MACRO " + juce::String (p.sceneControl.macro + 1) + ")" : "SCENES", 44);
        const int bw = juce::jmin (180, sr.getWidth() / juce::jmax (1, sceneButtons.size()));
        for (auto* b : sceneButtons) b->setBounds (sr.removeFromLeft (bw).reduced (4, 0));
    }
    // Throw pads share what's left of the page (big targets to hit live).
    const int padH = throwBoxes.empty() ? 96 : juce::jlimit (96, 360, r.getHeight() / (int) throwBoxes.size() - 40);
    for (size_t t = 0; t < throwBoxes.size(); ++t)
    {
        const auto* m = p.find (throwBoxes[t]);
        auto pr = take ("THROW" + (m != nullptr && ! m->label.empty() ? "  " + juce::String (m->label).toUpperCase() : juce::String()), padH);
        const int pw = pr.getWidth() / 6;
        for (int i = 0; i < 6; ++i) pads[(int) t * 6 + i]->setBounds (pr.removeFromLeft (pw).reduced (4, 0));
    }
}

int PerformView::activeScene() const
{
    const auto& p = host.currentPatch();
    if (p.scenes.size() < 2 || p.sceneControl.source != SceneControl::byMacro) return -1;
    if (auto* m = processor.getMacro (p.sceneControl.macro))
        return juce::roundToInt (m->get() * (float) (p.scenes.size() - 1));
    return -1;
}

void PerformView::paintOverChildren (juce::Graphics& g)
{
    // Each macro's value in its ring and what it moves under its name.
    for (int i = 0; i < knobs.size(); ++i)
    {
        const auto b = knobs[i]->getBounds();
        g.setColour (knobs[i]->getAlpha() > 0.9f ? Ui::text : Ui::text3);
        g.setFont (font (TextSize::large, true));
        g.drawText (juce::String (juce::roundToInt (knobs[i]->getValue() * 100.0)) + " %", b.withSizeKeepingCentre (b.getWidth(), 24), juce::Justification::centred, false);
        if (i < (int) macroTargets.size() && macroTargets[(size_t) i].isNotEmpty())
        {
            g.setColour (Ui::text3);
            g.setFont (font (TextSize::label));
            const auto lr = knobLabels[i]->getBounds().translated (0, 20);
            g.drawFittedText (macroTargets[(size_t) i], lr.withHeight (18), juce::Justification::centred, 1, 0.9f);
        }
    }
    // The scene the macro sits on, lit.
    if (const int s = activeScene(); s >= 0 && s < sceneButtons.size())
    {
        g.setColour (accent());
        g.drawRoundedRectangle (sceneButtons[s]->getBounds().toFloat().reduced (0.5f), 6.0f, 2.0f);
    }
}

void PerformView::paint (juce::Graphics& g)
{
    g.fillAll (Ui::bg);
    g.setFont (font (TextSize::label, true).withKerningFactor (0.08f));
    for (auto& s : sections)
    {
        g.setColour (Ui::panel);
        g.fillRoundedRectangle (s.area.toFloat().expanded (10.0f, 6.0f), 8.0f);
        g.setColour (Ui::text2);
        g.drawText (s.title, s.area.withHeight (20), juce::Justification::centredLeft, false);
    }
    if (! hasSomething (host.currentPatch()))
    {
        g.setColour (Ui::text3);
        g.setFont (font (TextSize::body));
        g.drawText ("Cable a Macros box to knobs, store two scenes or add a Throw box: they show up here to play.",
                    getLocalBounds().withTrimmedTop (getHeight() / 2), juce::Justification::centredTop, true);
    }
}
} // namespace ilm
