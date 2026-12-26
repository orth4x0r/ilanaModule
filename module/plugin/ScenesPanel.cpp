#include "ScenesPanel.h"

#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;
namespace
{
constexpr int rowH = 30, width = 420;
const float barChoices[] { 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f };

struct CrossButton : WindowParts::GlyphButton
{
    CrossButton() : GlyphButton (Glyph::cross, "Delete") { setTooltip ("Delete"); }
};
// One scene: its name, RECALL, STORE (overwrite), delete.
struct SceneRow : juce::Component
{
    SceneRow (ScenesPanel& p, int i, const std::string& n) : panel (p), index (i)
    {
        name.setText (n, juce::dontSendNotification);
        name.setEditable (false, true);
        name.onTextChange = [this] { renamed (name.getText()); };
        for (auto* b : std::initializer_list<juce::Component*> { &recall, &store, &del }) addAndMakeVisible (*b);
        addAndMakeVisible (name);
        name.setBorderSize ({}); // (names share the left edge with the words below)
        name.setFont (juce::Font (font (WindowParts::textSize)));
        // Store overwrites: quiet, and it says Saved when it did.
        recall.onClick = [this] { panel.recall (index); };
        store.onClick = [this]
        {
            juce::Component::SafePointer<SceneRow> safe (this);
            panel.store (index);
            if (safe == nullptr) return;
            store.setButtonText ("Saved");
            store.ink = accent();
            juce::Timer::callAfterDelay (900, [safe]
            {
                if (safe == nullptr) return;
                safe->store.ink = Ui::text2;
                safe->store.setButtonText ("Store");
            });
        };
        del.onClick = [this] { panel.remove (index); };
        recall.setTooltip ("Put this scene's knobs and cable depths into the patch");
        store.setTooltip ("Save the patch as it is now into this scene");
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (0, 2);
        del.setBounds (r.removeFromRight (24));
        r.removeFromRight (Space::s8);
        store.setBounds (r.removeFromRight (44));
        r.removeFromRight (Space::s12);
        recall.setBounds (r.removeFromRight (70));
        name.setBounds (r);
    }
    std::function<void (const juce::String&)> renamed = [] (const juce::String&) {};
    ScenesPanel& panel;
    int index;
    juce::Label name;
    WindowParts::ActionButton recall { "Recall" };
    WindowParts::TextAction store { "Store" };
    CrossButton del;
};

// One timeline step: scene, length in bars, glide, delete.
struct StepRow : juce::Component
{
    StepRow (int numScenes, const SceneStep& st) : stored (st.scene), storedBars (st.bars)
    {
        for (int s = 0; s < numScenes; ++s) scene.addItem ("Scene " + juce::String (s + 1), s + 1);
        scene.setSelectedId (st.scene + 1, juce::dontSendNotification);
        int pick = -1;
        for (int b = 0; b < 7; ++b) { bars.addItem (juce::String (barChoices[b], barChoices[b] < 1.0f ? 1 : 0) + (barChoices[b] == 1.0f ? " bar" : " bars"), b + 1); if (std::abs (barChoices[b] - st.bars) < 1.0e-3f) pick = b; }
        // (A length that isn't in the list, from a file or Claude, is shown and kept.)
        if (pick < 0) { bars.addItem (juce::String (storedBars) + " bars", ownLength); pick = ownLength - 1; }
        bars.setSelectedId (pick + 1, juce::dontSendNotification);
        glide.setToggleState (st.glide, juce::dontSendNotification);
        for (auto* c : { &scene, &bars }) PanelLook::menu (*c);
        for (auto* c : std::initializer_list<juce::Component*> { &scene, &bars, &glide, &del }) addAndMakeVisible (*c);
        glide.setTooltip ("Morph into the next step's scene over this step (a build)");
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (0, 2);
        del.setBounds (r.removeFromRight (24));
        r.removeFromRight (Space::s8);
        glide.setBounds (r.removeFromRight (glide.preferredWidth()));
        r.removeFromRight (Space::s16);
        bars.setBounds (r.removeFromRight (100));
        r.removeFromRight (Space::s8);
        scene.setBounds (r);
    }
    // (a stored scene that's out of range shows nothing and is kept, not rewritten to -1)
    SceneStep value() const { return { scene.getSelectedId() > 0 ? scene.getSelectedId() - 1 : stored, bars.getSelectedId() == ownLength ? storedBars : barChoices[juce::jlimit (0, 6, bars.getSelectedId() - 1)], glide.getToggleState() }; }
    static constexpr int ownLength = 8;
    int stored;
    float storedBars;
    PressCombo scene, bars;
    WindowParts::WordSwitch glide { "Glide" };
    CrossButton del;
};
} // namespace

ScenesPanel::ScenesPanel (CanvasHost& h) : host (h)
{
    PanelLook::title (title);
    for (auto* l : { &sourceLabel, &timelineLabel }) PanelLook::name (*l);
    PanelLook::menu (source);
    for (auto* c : std::initializer_list<juce::Component*> { &title, &storeButton, &addStepButton, &source, &loop, &sourceLabel, &timelineLabel })
        addAndMakeVisible (*c);
    source.addItem ("Off (the patch's own knobs)", 1);
    for (int m = 0; m < Patch::numMacros; ++m) source.addItem ("Macro " + juce::String (m + 1), 100 + m);
    source.addItem ("Timeline (bars)", 2);
    source.onChange = [this]
    {
        const int id = source.getSelectedId();
        setSource (id == 2 ? SceneControl::byTimeline : id >= 100 ? SceneControl::byMacro : SceneControl::off, id >= 100 ? id - 100 : 0);
    };
    storeButton.onClick = [this] { storeNew(); };
    addStepButton.onClick = [this] { addStep(); };
    loop.onClick = [this] { const bool on = loop.getToggleState(); edit ([on] (Patch& p) { p.sceneControl.loop = on; }, "scenes"); };
    refresh();
}

void ScenesPanel::edit (const std::function<void (Patch&)>& change, const juce::String& what)
{
    Patch next = host.currentPatch();
    change (next);
    host.applyEdit (next, what);
    if (onEdited) onEdited();
    juce::Component::SafePointer<ScenesPanel> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->refresh(); });
}

void ScenesPanel::storeNew()
{
    edit ([] (Patch& p) { p.scenes.push_back (p.captureScene ("Scene " + std::to_string (p.scenes.size() + 1))); }, "store scene");
}
void ScenesPanel::store (int i)
{
    edit ([i] (Patch& p) { if (i < (int) p.scenes.size()) { const auto name = p.scenes[(size_t) i].name; p.scenes[(size_t) i] = p.captureScene (name); } }, "store scene");
}
void ScenesPanel::recall (int i)
{
    edit ([i] (Patch& p) { if (i < (int) p.scenes.size()) p.applyScene (p.scenes[(size_t) i]); }, "recall scene");
}
void ScenesPanel::remove (int i)
{
    edit ([i] (Patch& p)
    {
        if (i >= (int) p.scenes.size()) return;
        p.scenes.erase (p.scenes.begin() + i);
        auto& steps = p.sceneControl.steps;
        steps.erase (std::remove_if (steps.begin(), steps.end(), [i] (auto& st) { return st.scene == i; }), steps.end());
        for (auto& st : steps) if (st.scene > i) --st.scene;
    }, "delete scene");
}
void ScenesPanel::setSource (int src, int macro)
{
    edit ([src, macro] (Patch& p) { p.sceneControl.source = src; p.sceneControl.macro = macro; }, "scenes");
}
void ScenesPanel::addStep()
{
    edit ([] (Patch& p)
    {
        const int next = p.sceneControl.steps.empty() ? 0 : (p.sceneControl.steps.back().scene + 1) % std::max (1, (int) p.scenes.size());
        p.sceneControl.steps.push_back ({ next, 4.0f, false });
    }, "scenes");
}

void ScenesPanel::refresh()
{
    const auto& p = host.currentPatch();
    rows.clear();
    for (int i = 0; i < (int) p.scenes.size(); ++i)
    {
        auto* r = new SceneRow (*this, i, p.scenes[(size_t) i].name);
        r->renamed = [this, i] (const juce::String& text)
        {
            const auto name = text.toStdString();
            edit ([i, name] (Patch& q) { if (i < (int) q.scenes.size()) q.scenes[(size_t) i].name = name; }, "rename scene");
        };
        rows.add (r);
        addAndMakeVisible (r);
    }
    for (int i = 0; i < (int) p.sceneControl.steps.size(); ++i)
    {
        auto* r = new StepRow ((int) p.scenes.size(), p.sceneControl.steps[(size_t) i]);
        auto changed = [this, i, r]
        {
            const auto st = r->value();
            edit ([i, st] (Patch& q) { if (i < (int) q.sceneControl.steps.size()) q.sceneControl.steps[(size_t) i] = st; }, "scenes");
        };
        r->scene.onChange = changed;
        r->bars.onChange = changed;
        r->glide.onClick = changed;
        r->del.onClick = [this, i] { edit ([i] (Patch& q) { if (i < (int) q.sceneControl.steps.size()) q.sceneControl.steps.erase (q.sceneControl.steps.begin() + i); }, "scenes"); };
        rows.add (r);
        addAndMakeVisible (r);
    }
    const auto& ctl = p.sceneControl;
    source.setSelectedId (ctl.source == SceneControl::byTimeline ? 2 : ctl.source == SceneControl::byMacro ? 100 + ctl.macro : 1, juce::dontSendNotification);
    loop.setToggleState (ctl.loop, juce::dontSendNotification);
    const bool timeline = ctl.source == SceneControl::byTimeline;
    for (auto* c : std::initializer_list<juce::Component*> { &timelineLabel, &addStepButton, &loop }) c->setVisible (timeline);
    for (int i = (int) p.scenes.size(); i < rows.size(); ++i) rows[i]->setVisible (timeline);
    const int stepRows = timeline ? (int) ctl.steps.size() + 2 : 0;
    // (resized()'s own sum: heading, scenes, + Store scene, what plays them, then the timeline)
    setSize (width, 2 * Space::s12 + 24 + 4 + Space::s12 + ((int) p.scenes.size() + 2) * rowH + (timeline ? 8 + stepRows * rowH : 0) + Space::s6);
    resized();
}

void ScenesPanel::paint (juce::Graphics& g)
{
    WindowParts::paintRule (g, { PanelLook::pad, source.getY() - Space::s6, getWidth() - 2 * PanelLook::pad, 1 }); // (the scenes, then what plays them)
}

void ScenesPanel::resized()
{
    auto r = getLocalBounds().reduced (PanelLook::pad, Space::s12);
    title.setBounds (r.removeFromTop (24));
    r.removeFromTop (4);
    const auto& p = host.currentPatch();
    for (int i = 0; i < (int) p.scenes.size() && i < rows.size(); ++i) rows[i]->setBounds (r.removeFromTop (rowH));
    storeButton.setBounds (r.removeFromTop (rowH).removeFromLeft (storeButton.preferredWidth()).reduced (0, 2));
    r.removeFromTop (Space::s12);
    auto srcRow = r.removeFromTop (rowH);
    sourceLabel.setBounds (srcRow.removeFromLeft (PanelLook::nameW));
    source.setBounds (srcRow.reduced (0, 2));
    if (! timelineLabel.isVisible()) return;
    r.removeFromTop (8);
    auto tl = r.removeFromTop (rowH);
    timelineLabel.setBounds (tl.removeFromLeft (PanelLook::nameW));
    for (int i = (int) p.scenes.size(); i < rows.size(); ++i) rows[i]->setBounds (r.removeFromTop (rowH));
    auto last = r.removeFromTop (rowH); // (+ STEP and Loop together: both shape the timeline's length)
    addStepButton.setBounds (last.removeFromLeft (addStepButton.preferredWidth()).reduced (0, 2));
    loop.setBounds (last.removeFromRight (loop.preferredWidth()));
}
} // namespace ilm
