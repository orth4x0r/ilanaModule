#include "PerformView.h"

#include "gui/IlanaLookAndFeel.h"

#include <algorithm>
#include <cmath>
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

// What a pad does, from its Throw box's own settings.
juce::String padHint (const ModuleState& m, int pad)
{
    auto value = [&m] (const char* id, float def) { const auto it = m.params.find (id); return it != m.params.end() ? it->second : def; };
    static const char* const divs[] { "1/4", "1/8", "1/16", "1/32", "1/8T", "1/16T", "1/32T" };
    switch (pad)
    {
        case 0: return juce::String ("repeats ") + divs[juce::jlimit (0, 6, (int) value ("div", 2.0f))];
        case 1: return juce::String ("repeats ") + divs[juce::jlimit (0, 6, (int) value ("div2", 3.0f))];
        case 2: return "plays backwards";
        case 3: return "pitch falls over " + juce::String (value ("dive_time", 1.0f), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + (value ("dive_time", 1.0f) == 1.0f ? " beat" : " beats");
        case 4: return "holds the sound";
        default: return juce::String (juce::roundToInt (value ("bits", 5.0f))) + " bits";
    }
}

// A pad: held while the mouse is down on it. While held it fills from the
// bottom with a scan line running up; let go and the fill drains (F5).
struct Pad : juce::Component, private juce::Timer
{
    Pad (PerformView& v, int box, int index, juce::String what) : view (v), boxId (box), pad (index), hint (std::move (what)) {}
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (3.0f);
        g.setColour (Ui::raised);
        g.fillRoundedRectangle (r, 6.0f);
        if (level > 0.001f)
        {
            juce::Graphics::ScopedSaveState s (g);
            juce::Path clip;
            clip.addRoundedRectangle (r, 6.0f);
            g.reduceClipRegion (clip);
            const float top = r.getBottom() - r.getHeight() * level;
            g.setColour (accent().withAlpha (0.25f + 0.55f * level));
            g.fillRect (r.withTop (top));
            if (down)
            {
                const float scanY = r.getBottom() - r.getHeight() * std::fmod (phase, 1.0f) * level;
                g.setColour (Ui::text.withAlpha (0.55f));
                g.fillRect (r.getX(), scanY, r.getWidth(), 1.5f);
            }
        }
        g.setColour (down ? accent() : Ui::line);
        g.drawRoundedRectangle (r, 6.0f, down ? 2.0f : 1.0f);
        const bool lit = level > 0.5f;
        // What the pad does to a wave, drawn faint behind its name (G5).
        {
            const auto a = r.reduced (r.getWidth() * 0.16f, 0.0f).withTrimmedTop (r.getHeight() * 0.14f).withTrimmedBottom (r.getHeight() * 0.42f);
            juce::Path w;
            const int n = 48;
            for (int i = 0; i <= n; ++i)
            {
                // (held, the drawing plays: it runs along, except FREEZE, which stops)
                const float t0 = (float) i / (float) n;
                const float t = down && pad != 4 ? std::fmod (t0 + phase * 0.8f, 1.0f) : t0;
                float y = 0.0f;
                switch (pad)
                {
                    case 0: y = std::sin (std::fmod (t * 4.0f, 1.0f) * 6.2832f * 1.5f) * 0.8f; break;  // stutter: one slice again and again
                    case 1: y = std::sin (std::fmod (t * 8.0f, 1.0f) * 6.2832f) * 0.8f; break;         // stutter 2: shorter slices
                    case 2: y = (1.0f - t) * 2.0f - 1.0f; y *= 0.8f; break;                            // reverse: the ramp backwards
                    case 3: y = std::sin (t * 6.2832f * (6.0f - 4.5f * t) ) * 0.8f * (1.0f - 0.3f * t); break; // dive: slows and falls
                    case 4: y = std::sin (t * 6.2832f * 2.0f) * 0.8f * (t < 0.35f ? 1.0f : 0.0f) + (t < 0.35f ? 0.0f : std::sin (0.35f * 6.2832f * 2.0f) * 0.8f); break; // freeze: held
                    default: y = std::round (std::sin (t * 6.2832f * 2.0f) * 3.0f) / 3.0f * 0.8f; break; // crush: steps
                }
                const juce::Point<float> pt (a.getX() + t0 * a.getWidth(), a.getCentreY() - y * a.getHeight() * 0.5f);
                if (i == 0) w.startNewSubPath (pt); else w.lineTo (pt);
            }
            g.setColour ((lit ? Ui::bg : accent()).withAlpha (lit ? 0.45f : 0.45f + 0.55f * level));
            g.strokePath (w, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (lit ? Ui::bg : Ui::text);
        g.setFont (font (TextSize::large, true));
        auto t = r.reduced (8.0f).withTrimmedTop (r.getHeight() * 0.52f); // (under the wave)
        g.drawText (padNames[pad], t.withTrimmedBottom (t.getHeight() * 0.5f - 4.0f), juce::Justification::centredBottom, false);
        g.setColour (lit ? Ui::bg.withAlpha (0.8f) : Ui::text3);
        g.setFont (font (TextSize::label));
        g.drawText (hint, t.withTrimmedTop (t.getHeight() * 0.5f + 4.0f), juce::Justification::centredTop, false);
    }
    ~Pad() override { if (down) view.pressPad (boxId, pad, false); }
    void mouseDown (const juce::MouseEvent&) override { set (true); }
    void mouseUp (const juce::MouseEvent&) override { set (false); }
    void mouseExit (const juce::MouseEvent&) override { release(); }
    void visibilityChanged() override { if (! isVisible()) release(); }
    void release() { if (down) set (false); } // (never leave the engine's param held)
    void set (bool on)
    {
        down = on;
        view.pressPad (boxId, pad, on);
        if (on) phase = 0.0f;
        if (! isTimerRunning()) startTimerHz (60);
        repaint();
    }
    void timerCallback() override
    {
        // Fill rises in ~80 ms while held, drains in ~250 ms after.
        level = down ? juce::jmin (1.0f, level + 0.21f) : juce::jmax (0.0f, level - 0.067f);
        phase += 1.0f / 30.0f;
        if (! down && level <= 0.0f) stopTimer();
        repaint();
    }
    PerformView& view;
    int boxId, pad;
    juce::String hint;
    bool down = false;
    float level = 0.0f, phase = 0.0f;
};
} // namespace

PerformView::PerformView (ModuleProcessor& p, CanvasHost& h) : processor (p), host (h) { refresh(); startTimerHz (15); }
PerformView::~PerformView() { stopTimer(); attachments.clear(); }

void PerformView::visibilityChanged()
{
    if (isVisible()) return;
    for (auto* c : pads) if (auto* p = dynamic_cast<Pad*> (c)) p->release(); // (the page was hidden with a pad held)
}

void PerformView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& d)
{
    const int was = scrollY;
    scrollY = juce::jmax (0, scrollY - juce::roundToInt (d.deltaY * 400.0f));
    if (scrollY != was) resized();
}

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
        k->setAlpha (used.count (m) != 0 ? 1.0f : 0.4f);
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
            for (int pad = 0; pad < 6; ++pad) addAndMakeVisible (pads.add (new Pad (*this, m.id, pad, padHint (m, pad))));
        }
    resized();
    repaint();
}

void PerformView::resized()
{
    sections.clear();
    auto r = getLocalBounds().reduced (24, 18);
    if (r.getWidth() > 1400) r = r.withSizeKeepingCentre (1400, r.getHeight()); // (a wide window: the page stays together)
    r.translate (0, -scrollY); // (the page scrolls when its rows don't fit)
    const auto& p = host.currentPatch();
    auto take = [&] (const juce::String& title, int height)
    {
        auto area = r.removeFromTop (height + 26);
        r.removeFromTop (14);
        sections.push_back ({ title, area });
        return area.withTrimmedTop (26);
    };
    // MACROS: two rows of eight when all sixteen show.
    const int perRow = 8, rowsOfKnobs = (knobs.size() + perRow - 1) / perRow, rowH = 160;
    const bool someIdle = std::any_of (knobs.begin(), knobs.end(), [] (auto* k) { return k->getAlpha() < 0.9f; });
    auto km = take (someIdle ? juce::String (juce::CharPointer_UTF8 ("MACROS   \xc2\xb7   DIM ONES AREN'T CABLED TO ANYTHING YET")) : juce::String ("MACROS"), rowsOfKnobs * rowH);
    const int w = km.getWidth() / perRow;
    for (int i = 0; i < knobs.size(); ++i)
    {
        auto cell = juce::Rectangle<int> (km.getX() + (i % perRow) * w, km.getY() + (i / perRow) * rowH, w, rowH);
        cell.removeFromBottom (20); // (what it moves, painted)
        knobLabels[i]->setBounds (cell.removeFromBottom (22));
        knobs[i]->setBounds (cell.removeFromBottom (104).withSizeKeepingCentre (104, 104)); // (its name right under the ring)
    }
    if (! sceneButtons.isEmpty())
    {
        auto sr = take (p.sceneControl.source == SceneControl::byTimeline ? "SCENES (THE TIMELINE PLAYS THEM; A CLICK RECALLS)"
                        : p.sceneControl.source == SceneControl::byMacro ? "SCENES (MACRO " + juce::String (p.sceneControl.macro + 1) + ")" : "SCENES", 52);
        for (auto* b : sceneButtons) b->setBounds (sr.removeFromLeft (188).reduced (4, 0)); // (180 x 52 each, from the left)
    }
    // Throw pads: one firm row each (big enough to hit live, not a wall).
    const int padH = throwBoxes.empty() ? 96 : juce::jlimit (150, 360, r.getHeight() / (int) throwBoxes.size() - 40);
    for (size_t t = 0; t < throwBoxes.size(); ++t)
    {
        const auto* m = p.find (throwBoxes[t]);
        auto pr = take ("THROW" + (m != nullptr && ! m->label.empty() ? "  " + juce::String (m->label).toUpperCase() : juce::String()), padH);
        const int pw = pr.getWidth() / 6;
        for (int i = 0; i < 6; ++i) pads[(int) t * 6 + i]->setBounds (pr.removeFromLeft (pw).reduced (4, 0));
    }
    const int maxScroll = juce::jmax (0, r.getY() + scrollY - getHeight() + 18);
    if (scrollY > maxScroll) { scrollY = maxScroll; resized(); }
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
        g.setColour (knobs[i]->getAlpha() > 0.9f ? Ui::text : Ui::text2); // (an uncabled macro's value still reads)
        g.setFont (font (TextSize::large, true));
        g.drawText (juce::String (juce::roundToInt (knobs[i]->getValue() * 100.0)) + " %", b.withSizeKeepingCentre (b.getWidth(), 24), juce::Justification::centred, false);
        if (i < (int) macroTargets.size() && macroTargets[(size_t) i].isNotEmpty())
        {
            g.setColour (knobs[i]->getAlpha() > 0.9f ? accent() : Ui::text3.withAlpha (0.6f));
            g.setFont (font (TextSize::label));
            const auto lr = knobLabels[i]->getBounds().translated (0, 20);
            g.drawFittedText (macroTargets[(size_t) i], lr.withHeight (18), juce::Justification::centred, 1, 0.9f);
        }
    }
    // The scene the macro sits on, lit.
    if (const int s = activeScene(); s >= 0 && s < sceneButtons.size())
    {
        g.setColour (accent().withAlpha (0.12f));
        g.fillRoundedRectangle (sceneButtons[s]->getBounds().toFloat().reduced (0.5f), 6.0f);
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
