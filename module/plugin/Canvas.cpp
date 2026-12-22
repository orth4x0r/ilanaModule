#include "Canvas.h"
#include "CableToolsPanel.h"
#include "compiler/Split.h"
#include "BoxView.h"
#include "GroupView.h"
#include "GroupLibrary.h"
#include "LibraryPopup.h"
#include "Module.h"
#include "PinStyle.h"

#include "gui/IlanaLookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ilm
{
namespace
{
using namespace IlanaTheme;
const juce::Colour notesColour { 0xff9be15d };
constexpr float minZoom = 0.3f, maxZoom = 2.0f;
constexpr int worldSize = 8000;

PortType outType (const Patch& p, int id, const std::string& port)
{
    const auto* m = p.find (id);
    const auto* k = m != nullptr ? findKind (m->kind) : nullptr;
    const int i = k != nullptr ? k->outputIndex (port) : -1;
    return i >= 0 ? k->outputs[(size_t) i].type : PortType::Audio;
}
} // namespace

// The world: boxes as children, cables painted under them (audio, notes)
// and over them (modulation into knobs, the cable being dragged).
struct Canvas::World : public juce::Component,
                       private juce::Timer
{
    explicit World (Canvas& c) : canvas (c)
    {
        setInterceptsMouseClicks (false, true);
        setSize (worldSize, worldSize);
        startTimerHz (30);
    }
    // Signal on cables (F1): a cable whose source is moving shows it. Only
    // what changed is redrawn: a pulse where it was and is, a cable when its
    // glow moves a step. (Repainting the world drew every card 30 times a
    // second, even at rest: an LFO never stops.)
    void timerCallback() override
    {
        if (! isShowing()) return;
        phase += 1.0f / 30.0f;
        moveSignals();
        {
            const float age = (float) ((juce::Time::getMillisecondCounterHiRes() - canvas.hintSince) / 1000.0);
            if (canvas.currentHint() != canvas.shownHint || (age > 4.9f && age < 5.5f))
                canvas.repaint (0, canvas.getHeight() - 44, canvas.getWidth(), 44);
        }
        // Notes (F4): a new note-on flashes the per-note cards; held keys light Notes In.
        const int ons = canvas.host.noteOnCount();
        std::uint64_t keys[2] {};
        for (int n = 0; n < 128; ++n) if (canvas.host.keyHeld (n)) keys[n >> 6] |= std::uint64_t (1) << (n & 63);
        const bool keysMoved = keys[0] != lastKeys[0] || keys[1] != lastKeys[1];
        lastKeys[0] = keys[0]; lastKeys[1] = keys[1];
        for (auto& [vid, v] : canvas.views)
        {
            if (ons != lastOns) v->noteFlash();
            else v->tickFlash();
            if (keysMoved) v->keysChanged();
            if (v->showsFx() && canvas.host.boxMeter (vid, Meter::output) > 1.0f) v->glitch();
            else if (v->glitchUntil > 0.0 && juce::Time::getMillisecondCounterHiRes() >= v->glitchUntil) { v->glitchUntil = 0.0; v->repaint(); }
        }
        lastOns = ons;
    }
    float liveOf (const Cable& c) const
    {
        return canvas.host.boxMeter (c.fromId, c.toParam() ? Meter::value : Meter::output);
    }
    // What each cable shows now, by its place in the patch (emptied by refresh()).
    struct Signal
    {
        float level = 0.0f; // the source, 0..1: the pulse
        float peak = 0.0f;  // held, falling slowly: the line, which would flicker with an LFO
        int step = 0;       // the line's brightness as drawn
        float line() const { const float x = (float) step / (float) glowSteps; return x * x; }
    };
    static constexpr int glowSteps = 8;
    std::vector<Signal> signals;
    static float readLevel (float live) { return juce::jlimit (0.0f, 1.0f, std::abs (live)); }
    static int stepFor (float level, int now)
    {
        if (level <= 1.0e-3f) return 0;
        const float x = std::sqrt (level) * (float) glowSteps;
        return now > 0 && std::abs (x - (float) now) < 0.7f ? now : juce::jlimit (1, glowSteps, juce::roundToInt (x)); // (no flicker between two steps)
    }
    Signal signalOf (size_t i, const Cable& c) const
    {
        if (i < signals.size()) return signals[i];
        Signal s;
        s.level = s.peak = readLevel (liveOf (c));
        s.step = stepFor (s.level, 0);
        return s;
    }
    juce::Rectangle<int> pulseArea (const juce::Path& path, float length, float at) const
    {
        const auto dot = path.getPointAlongPath (std::fmod (juce::jmax (0.0f, at) * pulseSpeed, juce::jmax (1.0f, length)));
        return juce::Rectangle<float> (12.0f, 12.0f).withCentre (dot).getSmallestIntegerContainer();
    }
    void moveSignals()
    {
        const auto& cables = canvas.host.currentPatch().cables;
        if (signals.size() != cables.size()) // the patch changed: start again from what is there
        {
            signals.clear();
            std::vector<Signal> fresh;
            for (size_t i = 0; i < cables.size(); ++i) fresh.push_back (signalOf (i, cables[i]));
            signals = std::move (fresh);
            repaint();
            return;
        }
        for (size_t i = 0; i < cables.size(); ++i)
        {
            const auto& c = cables[i];
            auto& s = signals[i];
            const float before = s.level;
            s.level = readLevel (liveOf (c));
            s.peak = juce::jmax (s.level, s.peak * (s.level > 1.0e-3f ? 0.97f : 0.8f));
            const int step = stepFor (c.toParam() ? s.peak : s.level, s.step);
            const bool pulse = c.toParam() && (s.level > 1.0e-3f || before > 1.0e-3f);
            if (step == s.step && ! pulse) continue;
            const bool lineMoved = step != s.step;
            s.step = step;
            if (canvas.hiddenCable (c) || canvas.findView (c.fromId) == nullptr || canvas.findView (c.toId) == nullptr) continue;
            const auto path = canvas.cablePath (c);
            if (lineMoved) repaint (cableArea (path));
            if (pulse)
            {
                const float length = path.getLength();
                repaint (pulseArea (path, length, phase - 1.0f / 30.0f));
                repaint (pulseArea (path, length, phase));
            }
        }
    }
    // All a cable draws: its glow, strands, reroute dots and depth handle.
    static juce::Rectangle<int> cableArea (const juce::Path& path) { return path.getBounds().expanded (12.0f).getSmallestIntegerContainer(); }
    static constexpr float pulseSpeed = 140.0f; // px a second

    // Hover trace (F3): a hovered card's own cables stay lit, the rest step back.
    float fadeOf (const Cable& c) const
    {
        const int h = canvas.hoverBox;
        return h == 0 || c.fromId == h || c.toId == h ? 1.0f : 0.3f;
    }
    float phase = 0.0f;
    int lastOns = 0;
    std::uint64_t lastKeys[2] {};
    // (Modulation cables land on their box's mod ports, so every cable runs
    // under the boxes now.)
    void paint (juce::Graphics& g) override { paintCables (g, false); paintCables (g, true); }
    void paintOverChildren (juce::Graphics& g) override
    {
        paintBadges (g);
        if (canvas.lassoing)
        {
            g.setColour (accent().withAlpha (0.08f));
            g.fillRect (canvas.lasso);
            g.setColour (accent().withAlpha (0.7f));
            g.drawRect (canvas.lasso, 1.5f);
        }
        auto* dragView = canvas.drag.active ? canvas.findView (canvas.drag.boxId) : nullptr;
        const size_t dragPorts = dragView == nullptr ? 0 : (canvas.drag.fromOutput ? dragView->getKind().outputs.size() : dragView->getKind().inputs.size());
        if (dragView != nullptr && canvas.drag.port >= 0 && (size_t) canvas.drag.port < dragPorts)
        {
            juce::Point<float> a, b;
            if (canvas.drag.fromOutput)
            {
                a = canvas.outputPoint (canvas.drag.boxId, dragView->getKind().outputs[(size_t) canvas.drag.port].id);
                b = canvas.drag.end;
            }
            else
            {
                a = canvas.drag.end;
                b = canvas.inputPoint (canvas.drag.boxId, dragView->getKind().inputs[(size_t) canvas.drag.port].id);
            }
            juce::Path p;
            const float dx = juce::jmax (40.0f, std::abs (b.x - a.x) * 0.5f);
            p.startNewSubPath (a);
            p.cubicTo (a.translated (dx, 0.0f), b.translated (-dx, 0.0f), b);
            const auto& kind = dragView->getKind();
            const auto type = canvas.drag.fromOutput ? kind.outputs[(size_t) canvas.drag.port].type : kind.inputs[(size_t) canvas.drag.port].type;
            g.setColour (PinStyle::colour (type).withAlpha (0.9f));
            g.strokePath (p, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (canvas.drag.snapBox != 0) // (the magnet caught a port)
            {
                g.setColour (PinStyle::colour (type));
                g.drawEllipse (juce::Rectangle<float> (20.0f, 20.0f).withCentre (canvas.drag.end), 2.0f);
            }
        }
    }
    // CABLE TOOLS badges, over the boxes (under them the port names cut them).
    void paintBadges (juce::Graphics& g)
    {
        const auto& patch = canvas.host.currentPatch();
        for (auto& c : patch.cables)
        {
            if (! c.tools.active() || canvas.hiddenCable (c)) continue;
            if (canvas.findView (c.fromId) == nullptr || canvas.findView (c.toId) == nullptr) continue;
            const auto colour = PinStyle::colour (outType (patch, c.fromId, c.fromPort));
            const auto text = juce::String (c.tools.badge());
            const auto f = juce::Font (font (TextSize::tiny, true).withKerningFactor (0.04f));
            const float w = juce::GlyphArrangement::getStringWidth (f, text) + 14.0f;
            const auto at = canvas.badgePoint (c);
            const auto pill = juce::Rectangle<float> (w, 18.0f).withCentre (at);
            g.setColour (Ui::bg);
            g.fillRoundedRectangle (pill.expanded (1.5f), 9.0f);
            g.setColour (colour.withAlpha (0.22f));
            g.fillRoundedRectangle (pill, 9.0f);
            g.setColour (colour);
            g.drawRoundedRectangle (pill, 9.0f, 1.2f);
            g.setColour (Ui::text);
            g.setFont (f);
            g.drawText (text, pill, juce::Justification::centred, false);
        }
    }
    void paintCables (juce::Graphics& g, bool modLayer)
    {
        const auto& patch = canvas.host.currentPatch();
        for (size_t i = 0; i < patch.cables.size(); ++i)
        {
            const auto& c = patch.cables[i];
            if (c.toParam() != modLayer || canvas.hiddenCable (c)) continue;
            auto* from = canvas.findView (c.fromId);
            if (from == nullptr || canvas.findView (c.toId) == nullptr) continue;
            const auto path = canvas.cablePath (c);
            if (! g.clipRegionIntersects (cableArea (path))) continue;
            const auto type = outType (patch, c.fromId, c.fromPort);
            const auto signal = signalOf (i, c);
            const float fade = fadeOf (c), live = signal.level, glow = signal.line();
            const auto colour = PinStyle::colour (type).withMultipliedAlpha (fade); // (by what it carries, as Blueprint's wires)
            // Per note: a bundle of strands, shown when its box is hovered (at rest
            // one line, so the busiest signal doesn't outweigh the audio).
            const bool strands = canvas.runsPerNote (c.fromId) && type != PortType::Mod && ! c.toParam()
                              && (type != PortType::Notes || (canvas.hoverBox != 0 && (c.fromId == canvas.hoverBox || c.toId == canvas.hoverBox)));
            if (c.toParam())
            {
                juce::Path dashed;
                const float dashes[] { 5.0f, 4.0f };
                // (quiet until its box is hovered or it carries something: many of them hatch the canvas otherwise)
                const bool lit = canvas.hoverBox != 0 && fade > 0.99f;
                juce::PathStrokeType (lit ? 2.0f : 1.3f).createDashedStroke (dashed, path, dashes, 2);
                g.setColour (colour.withMultipliedAlpha (lit ? 1.0f : 0.45f + 0.55f * glow));
                g.fillPath (dashed);
                // A pulse riding toward the knob while the modulator moves.
                if (live > 1.0e-3f)
                {
                    const float len = path.getLength();
                    const float at = std::fmod (phase * pulseSpeed, juce::jmax (1.0f, len));
                    const auto dot = path.getPointAlongPath (at);
                    g.setColour (colour.withMultipliedAlpha (0.35f + 0.65f * live));
                    g.fillEllipse (juce::Rectangle<float> (5.0f + 3.0f * live, 5.0f + 3.0f * live).withCentre (dot));
                }
                // The depth handle: a dot at the middle, its ring showing depth.
                const auto mid = path.getPointAlongPath (path.getLength() * 0.5f);
                g.setColour (Ui::bg);
                g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (mid));
                juce::Path arc;
                const float d = juce::jlimit (-1.0f, 1.0f, c.depth);
                arc.addCentredArc (mid.x, mid.y, 6.0f, 6.0f, 0.0f, 0.0f, d * juce::MathConstants<float>::pi, true);
                g.setColour (colour);
                g.strokePath (arc, juce::PathStrokeType (2.0f));
                g.setColour (Ui::line);
                g.drawEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (mid), 1.0f);
            }
            else if (strands)
            {
                // Per note: a bundle of thin strands (it merges where it lands ONCE).
                for (float off : { -3.0f, 0.0f, 3.0f })
                {
                    g.setColour (colour.withMultipliedAlpha (0.75f));
                    g.strokePath (path, juce::PathStrokeType (1.3f), juce::AffineTransform::translation (0.0f, off));
                }
            }
            else
            {
                // (the glow brightens with the level running through it)
                g.setColour (colour.withMultipliedAlpha (0.25f + 0.35f * glow));
                g.strokePath (path, juce::PathStrokeType (6.0f + 3.0f * glow, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (colour);
                g.strokePath (path, juce::PathStrokeType (type == PortType::Notes ? 2.0f : 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            // Reroute dots.
            for (auto& v : c.via)
            {
                const auto dot = juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ v[0], v[1] });
                g.setColour (Ui::bg);
                g.fillEllipse (dot.expanded (1.5f));
                g.setColour (colour);
                g.fillEllipse (dot.reduced (1.5f));
            }
        }
    }
    Canvas& canvas;
};

Canvas::Canvas (CanvasHost& h) : host (h), world (std::make_unique<World> (*this))
{
    addAndMakeVisible (*world);
    setWantsKeyboardFocus (true);
    updateTransform();
    refresh();
}

Canvas::~Canvas()
{
    groupViews.clear();
    views.clear();
}

juce::Component& Canvas::getWorld() { return *world; }

juce::String Canvas::currentHint() const
{
    const auto dot = juce::String (juce::CharPointer_UTF8 ("  \xc2\xb7  "));
    if (drag.active) return "drop on a port" + dot + "on empty canvas: pick a box to add";
    if (lassoing) return "let go to pick the boxes inside";
    if (! picked.empty()) return "ctrl+G: group" + dot + "drag: move them together" + dot + "click the canvas: let go";
    if (host.currentPatch().modules.size() <= 1) return "right-click: add a box";
    return "right-click: add a box" + dot + "drag from a port: cable" + dot + "ctrl+wheel: zoom" + dot + "shift-drag: pick";
}

void Canvas::paintOverChildren (juce::Graphics& g)
{
    const auto text = currentHint();
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (text != shownHint) { shownHint = text; hintSince = now; }
    // Shown for 5 s after it changes, then it fades (it would sit on cards otherwise).
    const float age = (float) ((now - hintSince) / 1000.0);
    const float alpha = age < 5.0f ? 1.0f : juce::jmax (0.0f, 1.0f - (age - 5.0f) / 0.3f);
    if (alpha <= 0.0f) return;
    const auto f = juce::Font (font (TextSize::label));
    const float w = juce::GlyphArrangement::getStringWidth (f, text) + 24.0f;
    if (w > (float) getWidth() - 24.0f) return;
    const auto pill = juce::Rectangle<float> (12.0f, (float) getHeight() - 36.0f, w, 24.0f);
    // Never over a card: then it waits.
    for (auto& [vid, v] : views)
        if (v->isVisible() && getLocalArea (v.get(), v->cardArea()).intersects (pill)) return;
    g.setColour (Ui::bg.withAlpha (0.85f * alpha));
    g.fillRoundedRectangle (pill, 12.0f);
    g.setColour (Ui::line.withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (pill, 12.0f, 1.0f);
    g.setColour (Ui::text3.withMultipliedAlpha (alpha));
    g.setFont (f);
    g.drawText (text, pill, juce::Justification::centred, false);
}

void Canvas::setHoverBox (int id)
{
    if (id == hoverBox) return;
    hoverBox = id;
    world->repaint();
}

void Canvas::showKnobValue (int moduleId, const std::string& paramId, float value)
{
    if (auto* v = findView (moduleId)) v->showKnob (paramId, value);
}

void Canvas::refresh()
{
    world->signals.clear(); // (kept by the cables' places in the patch)
    const auto& patch = host.currentPatch();
    std::map<int, bool> seen;
    for (auto& m : patch.modules)
    {
        seen[m.id] = true;
        auto it = views.find (m.id);
        if (it == views.end() || it->second->getKind().id != m.kind)
        {
            auto view = std::make_unique<BoxView> (*this, m);
            world->addAndMakeVisible (*view);
            it = views.insert_or_assign (m.id, std::move (view)).first;
        }
        auto& v = *it->second;
        v.sync (m);
        v.setDetail (BoxView::detailFor (zoom));
        std::vector<std::pair<int, float>> mods;
        for (auto& c : patch.cables)
            if (c.toId == m.id && c.toParam())
            {
                const int pi = v.getKind().paramIndex (c.paramId());
                if (pi < 0) continue;
                auto found = std::find_if (mods.begin(), mods.end(), [pi] (auto& e) { return e.first == pi; });
                if (found == mods.end()) mods.push_back ({ pi, c.depth });
                else found->second += c.depth;
            }
        v.setModulated (mods);
        v.setTopLeftPosition ((int) m.x, (int) m.y);
    }
    for (auto it = views.begin(); it != views.end();)
        if (! seen.count (it->first)) it = views.erase (it);
        else ++it;

    // State that points at a box or port that's gone (an outside edit, undo) is dropped.
    {
        auto* dv = drag.active ? findView (drag.boxId) : nullptr;
        const int dn = dv == nullptr ? 0 : (int) (drag.fromOutput ? dv->getKind().outputs.size() : dv->getKind().inputs.size());
        if (drag.active && (dv == nullptr || drag.port < 0 || drag.port >= dn)) { drag = {}; lassoing = false; }
        if (selected != 0 && findView (selected) == nullptr) selected = 0;
        if (hoverBox != 0 && findView (hoverBox) == nullptr) hoverBox = 0;
        const int nc = (int) patch.cables.size();
        if (depthCable >= nc) depthCable = -1;
        if (rerouteCable >= nc) { rerouteCable = -1; rerouteIndex = -1; }
        if (clickCable >= nc) clickCable = -1;
    }

    // Boxes grow (parity added knobs; a menu shows more): a card that would
    // sit on top of the card above it is drawn just under it instead, so
    // nothing hides. Display only: dragging the box saves where it shows.
    {
        std::vector<BoxView*> order;
        std::map<int, bool> foldedMember;
        for (auto& g : patch.groups)
            if (g.folded) for (int mid : g.members) foldedMember[mid] = true;
        for (auto& [vid, v] : views) if (! foldedMember.count (vid)) order.push_back (v.get());
        std::sort (order.begin(), order.end(), [] (auto* a, auto* b) { return a->getY() != b->getY() ? a->getY() < b->getY() : a->getX() < b->getX(); });
        auto card = [] (BoxView* v) { return v->cardArea().toNearestInt() + v->getPosition(); };
        for (size_t i = 1; i < order.size(); ++i)
            for (int pass = 0, moved = 1; moved && pass < 8; ++pass)
            {
                moved = 0;
                for (size_t j = 0; j < i; ++j)
                {
                    const auto above = card (order[j]).expanded (0, 12), me = card (order[i]);
                    if (! above.intersects (me)) continue;
                    order[i]->setTopLeftPosition (order[i]->getX(), above.getBottom() - (me.getY() - order[i]->getY()));
                    moved = 1;
                }
            }

        // Open groups (split blocks) move as one: a frame that would sit on
        // another frame, or on a card above its tab, slides right or down
        // (whichever is less) with all its boxes. Display only, like above.
        struct Frame { const BoxGroup* g; juce::Rectangle<int> r; };
        auto frameOf = [this] (const BoxGroup& g)
        {
            juce::Rectangle<int> r;
            bool first = true;
            for (int m : g.members)
                if (auto* v = findView (m)) { r = first ? v->getBounds() : r.getUnion (v->getBounds()); first = false; }
            return first ? r : r.expanded (GroupView::pad).withTrimmedTop (-GroupView::tab);
        };
        std::vector<const BoxGroup*> open;
        for (auto& g : patch.groups) if (! g.folded && ! g.members.empty()) open.push_back (&g);
        // Inside a split block, parts side by side keep room for both port
        // names between them (their chain is what the view is for).
        for (auto* g : open)
        {
            if (! g->split) continue;
            std::vector<BoxView*> parts;
            for (int m : g->members) if (auto* v = findView (m)) parts.push_back (v);
            std::sort (parts.begin(), parts.end(), [] (auto* a, auto* b) { return a->getX() < b->getX(); });
            constexpr int minGap = 96;
            for (size_t i = 1; i < parts.size(); ++i)
            {
                int shift = 0;
                for (size_t j = 0; j < i; ++j)
                {
                    const auto a = card (parts[j]), b = card (parts[i]);
                    if (a.getBottom() < b.getY() || b.getBottom() < a.getY()) continue; // (not side by side)
                    if (a.getX() >= b.getX()) continue;
                    shift = juce::jmax (shift, a.getRight() + minGap - b.getX());
                }
                if (shift > 0)
                    for (size_t k = i; k < parts.size(); ++k) parts[k]->setTopLeftPosition (parts[k]->getX() + shift, parts[k]->getY());
            }
        }
        std::sort (open.begin(), open.end(), [&] (auto* a, auto* b)
        {
            const auto ra = frameOf (*a), rb = frameOf (*b);
            return ra.getY() != rb.getY() ? ra.getY() < rb.getY() : ra.getX() < rb.getX();
        });
        auto member = [] (const BoxGroup& g, int id) { return std::find (g.members.begin(), g.members.end(), id) != g.members.end(); };
        std::vector<juce::Rectangle<int>> placed;
        for (auto* g : open)
        {
            for (int pass = 0; pass < 8; ++pass)
            {
                const auto me = frameOf (*g);
                int dx = 0, dy = 0;
                for (auto& o : placed)
                    if (o.expanded (8).intersects (me))
                    {
                        const int right = o.getRight() + 8 - me.getX(), down = o.getBottom() + 8 - me.getY();
                        if (right < down) dx = juce::jmax (dx, right); else dy = juce::jmax (dy, down);
                    }
                for (auto& [vid, v] : views)
                {
                    if (member (*g, vid) || foldedMember.count (vid)) continue;
                    const auto c = card (v.get());
                    if (c.getY() < me.getY() && c.expanded (0, 8).intersects (me)) dy = juce::jmax (dy, c.getBottom() + 8 - me.getY());
                }
                if (dx == 0 && dy == 0) break;
                for (int m : g->members)
                    if (auto* v = findView (m)) v->setTopLeftPosition (v->getX() + dx, v->getY() + dy);
            }
            placed.push_back (frameOf (*g));
        }
    }

    // Port names get half the gap to the nearest card on their side.
    for (auto& [vid, v] : views)
    {
        const auto me = v->cardArea().toNearestInt() + v->getPosition();
        int left = 100000, right = 100000;
        for (auto& [oid, o] : views)
        {
            if (oid == vid || ! o->isVisible()) continue;
            const auto other = o->cardArea().toNearestInt() + o->getPosition();
            if (other.getBottom() < me.getY() || other.getY() > me.getBottom()) continue;
            if (other.getRight() <= me.getX()) left = juce::jmin (left, me.getX() - other.getRight());
            if (other.getX() >= me.getRight()) right = juce::jmin (right, other.getX() - me.getRight());
        }
        v->setRooms (left, right);
    }

    // Groups: a frame behind its boxes, or (folded) one card in their place.
    for (auto& [vid, v] : views) v->setVisible (true);
    std::map<int, bool> seenGroups;
    for (auto& g : patch.groups)
    {
        seenGroups[g.id] = true;
        auto& gv = groupViews[g.id];
        if (gv == nullptr)
        {
            gv = std::make_unique<GroupView> (*this, g.id);
            world->addAndMakeVisible (*gv);
        }
        juce::Rectangle<int> bounds;
        bool first = true;
        for (int m : g.members)
            if (auto* v = findView (m))
            {
                bounds = first ? v->getBounds() : bounds.getUnion (v->getBounds());
                first = false;
                if (g.folded) v->setVisible (false);
            }
        std::vector<GroupView::Port> ins, outs;
        if (g.folded)
        {
            auto inside = [&g] (int id) { return std::find (g.members.begin(), g.members.end(), id) != g.members.end(); };
            auto labelFor = [&patch] (int id, const std::string& port, bool input)
            {
                const auto* m = patch.find (id);
                const auto* k = m != nullptr ? findKind (m->kind) : nullptr;
                if (k == nullptr) return juce::String (port);
                juce::String what = port;
                if (port.rfind ("param:", 0) == 0)
                {
                    const int pi = k->paramIndex (port.substr (6));
                    what = juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92 ")) + (pi >= 0 ? juce::String (k->params[(size_t) pi].name) : juce::String (port.substr (6)));
                }
                else if (const int i = input ? k->inputIndex (port) : k->outputIndex (port); i >= 0)
                    what = input ? k->inputs[(size_t) i].name : k->outputs[(size_t) i].name;
                return juce::String (k->name) + " " + what;
            };
            for (auto& c : patch.cables)
            {
                if (inside (c.toId) && ! inside (c.fromId)
                    && std::none_of (ins.begin(), ins.end(), [&c] (auto& p) { return p.boxId == c.toId && p.port == c.toPort; }))
                    ins.push_back ({ c.toId, c.toPort, labelFor (c.toId, c.toPort, true) });
                if (inside (c.fromId) && ! inside (c.toId)
                    && std::none_of (outs.begin(), outs.end(), [&c] (auto& p) { return p.boxId == c.fromId && p.port == c.fromPort; }))
                    outs.push_back ({ c.fromId, c.fromPort, labelFor (c.fromId, c.fromPort, false) });
            }
        }
        gv->sync (g, bounds, std::move (ins), std::move (outs));
        if (g.folded) gv->toFront (false);
        else gv->toBack();
    }
    for (auto it = groupViews.begin(); it != groupViews.end();)
        if (! seenGroups.count (it->first)) it = groupViews.erase (it);
        else ++it;
    picked.erase (std::remove_if (picked.begin(), picked.end(), [this] (int id) { return findView (id) == nullptr; }), picked.end());
    world->repaint();
}

const BoxGroup* Canvas::foldedGroupOf (int boxId) const
{
    for (auto& g : host.currentPatch().groups)
        if (g.folded && std::find (g.members.begin(), g.members.end(), boxId) != g.members.end()) return &g;
    return nullptr;
}

int Canvas::groupOf (int boxId) const
{
    for (auto& g : host.currentPatch().groups)
        if (std::find (g.members.begin(), g.members.end(), boxId) != g.members.end()) return g.id;
    return 0;
}

bool Canvas::hiddenCable (const Cable& c) const
{
    const auto* a = foldedGroupOf (c.fromId);
    return a != nullptr && a == foldedGroupOf (c.toId);
}

void Canvas::togglePicked (int id)
{
    const auto it = std::find (picked.begin(), picked.end(), id);
    if (it != picked.end()) picked.erase (it);
    else picked.push_back (id);
    for (auto& [i, v] : views) v->repaint();
}

void Canvas::setPicked (std::vector<int> ids)
{
    picked = std::move (ids);
    for (auto& [i, v] : views) v->repaint();
}

bool Canvas::isPicked (int id) const { return std::find (picked.begin(), picked.end(), id) != picked.end(); }

int Canvas::groupBoxes (std::vector<int> ids, const std::string& name)
{
    Patch next = host.currentPatch();
    ids.erase (std::remove_if (ids.begin(), ids.end(), [&next] (int id) { return next.find (id) == nullptr; }), ids.end());
    if (ids.empty()) return 0;
    // A box is in one group: it leaves the one it was in.
    for (auto& g : next.groups)
        g.members.erase (std::remove_if (g.members.begin(), g.members.end(),
                                         [&ids] (int m) { return std::find (ids.begin(), ids.end(), m) != ids.end(); }), g.members.end());
    next.groups.erase (std::remove_if (next.groups.begin(), next.groups.end(), [] (auto& g) { return g.members.empty(); }), next.groups.end());
    BoxGroup g;
    g.id = next.nextId++;
    g.name = name.empty() ? "Group " + std::to_string (next.groups.size() + 1) : name;
    g.members = ids;
    g.x = std::numeric_limits<float>::max();
    g.y = std::numeric_limits<float>::max();
    for (int id : ids)
    {
        const auto* m = next.find (id);
        g.x = std::min (g.x, m->x);
        g.y = std::min (g.y, m->y);
    }
    next.groups.push_back (g);
    if (! host.applyEdit (next, "group")) return 0;
    picked.clear();
    refresh();
    return g.id;
}

void Canvas::setFolded (int groupId, bool folded)
{
    Patch next = host.currentPatch();
    if (std::none_of (next.groups.begin(), next.groups.end(), [groupId] (auto& g) { return g.id == groupId; })) return; // (gone meanwhile: no empty undo step)
    for (auto& g : next.groups)
        if (g.id == groupId)
        {
            g.folded = folded;
            if (folded) // the card sits where its boxes are now
            {
                bool first = true;
                for (int id : g.members)
                    if (const auto* m = next.find (id)) { g.x = first ? m->x : std::min (g.x, m->x); g.y = first ? m->y : std::min (g.y, m->y); first = false; }
            }
        }
    host.applyEdit (next, folded ? "fold" : "open");
    refresh();
}

void Canvas::splitBox (int boxId)
{
    Patch next = host.currentPatch();
    if (ilm::splitBox (next, boxId) == 0) return;
    host.applyEdit (next, "split open");
    refresh();
}

bool Canvas::canSplitBox (int boxId) const
{
    const auto* m = host.currentPatch().find (boxId);
    return m != nullptr && ilm::canSplit (m->kind, m);
}

void Canvas::setGroupSplit (int groupId, bool split)
{
    Patch next = host.currentPatch();
    if (std::none_of (next.groups.begin(), next.groups.end(), [groupId] (auto& g) { return g.id == groupId; })) return; // (gone meanwhile: no empty undo step)
    for (auto& g : next.groups)
        if (g.id == groupId) g.split = split;
    host.applyEdit (next, split ? "compile as one block" : "run as boxes");
    refresh();
}

bool Canvas::groupIsAllParts (int groupId) const
{
    const auto& patch = host.currentPatch();
    for (auto& g : patch.groups)
    {
        if (g.id != groupId) continue;
        for (int id : g.members)
        {
            const auto* m = patch.find (id);
            const auto* k = m != nullptr ? findKind (m->kind) : nullptr;
            if (k == nullptr || ! k->part) return false;
        }
        return ! g.members.empty();
    }
    return false;
}

void Canvas::ungroup (int groupId)
{
    Patch next = host.currentPatch();
    if (std::none_of (next.groups.begin(), next.groups.end(), [groupId] (auto& g) { return g.id == groupId; })) return; // (gone meanwhile: no empty undo step)
    next.groups.erase (std::remove_if (next.groups.begin(), next.groups.end(), [groupId] (auto& g) { return g.id == groupId; }), next.groups.end());
    host.applyEdit (next, "ungroup");
    refresh();
}

void Canvas::renameGroup (int groupId, const std::string& name)
{
    Patch next = host.currentPatch();
    if (std::none_of (next.groups.begin(), next.groups.end(), [groupId] (auto& g) { return g.id == groupId; })) return; // (gone meanwhile: no empty undo step)
    for (auto& g : next.groups)
        if (g.id == groupId) g.name = name;
    host.applyEdit (next, "rename group");
    refresh();
}

void Canvas::setBoxData (int boxId, const std::string& data)
{
    Patch next = host.currentPatch();
    auto* box = next.find (boxId);
    if (box == nullptr) return; // (the box is gone: no empty undo step)
    box->data = data;
    host.applyEdit (next, "load file");
    refresh();
}

void Canvas::setGroupColour (int groupId, uint32_t colour)
{
    Patch next = host.currentPatch();
    if (std::none_of (next.groups.begin(), next.groups.end(), [groupId] (auto& g) { return g.id == groupId; })) return; // (gone meanwhile: no empty undo step)
    for (auto& g : next.groups)
        if (g.id == groupId) g.colour = colour;
    host.applyEdit (next, "group colour");
    refresh();
}

bool Canvas::saveGroupToLibrary (int groupId, std::string& savedAs)
{
    return GroupLibrary::save (host.currentPatch().extractGroup (groupId), savedAs);
}

bool Canvas::insertSavedGroup (const std::string& name, juce::Point<float> worldAt)
{
    Patch part;
    if (! GroupLibrary::load (name, part)) return false;
    Patch next = host.currentPatch();
    next.insert (part, juce::jlimit (0.0f, (float) worldSize - 600.0f, worldAt.x), juce::jlimit (0.0f, (float) worldSize - 400.0f, worldAt.y));
    const bool ok = host.applyEdit (next, "add saved group");
    refresh();
    return ok;
}

void Canvas::moveGroup (int groupId, juce::Point<float> delta)
{
    Patch next = host.currentPatch();
    for (auto& g : next.groups)
        if (g.id == groupId)
        {
            // Clamp the delta once, so the members keep their layout at the edge.
            float lowX = 1.0e9f, lowY = 1.0e9f, roomX = 1.0e9f, roomY = 1.0e9f;
            for (int id : g.members)
                if (auto* m = next.find (id))
                {
                    lowX = std::min (lowX, m->x); lowY = std::min (lowY, m->y);
                    const auto* v = findView (id);
                    roomX = std::min (roomX, (float) worldSize - (m->x + (float) (v != nullptr ? v->getWidth() : 2 * BoxView::side)));
                    roomY = std::min (roomY, (float) worldSize - (m->y + (float) (v != nullptr ? v->getHeight() : 200)));
                }
            if (lowX > 1.0e8f) { lowX = g.x; lowY = g.y; roomX = roomY = 1.0e9f; } // no members left
            const float dx = juce::jlimit (-lowX, std::max (-lowX, roomX), delta.x), dy = juce::jlimit (-lowY, std::max (-lowY, roomY), delta.y);
            for (int id : g.members)
                if (auto* m = next.find (id)) { m->x += dx; m->y += dy; }
            if (g.folded || g.members.empty()) { g.x += dx; g.y += dy; }
            else { g.x = lowX + dx; g.y = lowY + dy; } // recomputed from the members
        }
    host.applyEdit (next, "move group");
    refresh();
}

void Canvas::previewGroupMove (int groupId, juce::Point<float> delta)
{
    const auto& patch = host.currentPatch();
    for (auto& g : patch.groups)
    {
        if (g.id != groupId) continue;
        juce::Rectangle<int> bounds;
        bool first = true;
        for (int id : g.members)
            if (auto* v = findView (id))
                if (const auto* m = patch.find (id))
                {
                    v->setTopLeftPosition ((int) (m->x + delta.x), (int) (m->y + delta.y));
                    bounds = first ? v->getBounds() : bounds.getUnion (v->getBounds());
                    first = false;
                }
        if (auto it = groupViews.find (groupId); it != groupViews.end())
        {
            if (g.folded) it->second->setTopLeftPosition ((int) (g.x + delta.x), (int) (g.y + delta.y));
            else it->second->setBounds (bounds.expanded (GroupView::pad).withTrimmedTop (-GroupView::tab));
        }
    }
    world->repaint();
}

void Canvas::updateTransform()
{
    // Some of the world stays in view, so the canvas can't be panned away.
    pan.x = juce::jlimit (100.0f - (float) worldSize * zoom, juce::jmax (100.0f, (float) getWidth() - 100.0f), pan.x);
    pan.y = juce::jlimit (100.0f - (float) worldSize * zoom, juce::jmax (100.0f, (float) getHeight() - 100.0f), pan.y);
    world->setTransform (juce::AffineTransform::scale (zoom).translated (pan.x, pan.y));
    // Level of detail: text that would be too small to read on screen goes.
    const int lod = BoxView::detailFor (zoom);
    for (auto& [vid, v] : views) v->setDetail (lod);
    repaint();
    if (onViewChanged) onViewChanged();
}

void Canvas::setZoom (float z, juce::Point<float> anchor)
{
    z = juce::jlimit (minZoom, maxZoom, z);
    const auto w = toWorld (anchor);
    zoom = z;
    pan = anchor - w * zoom;
    updateTransform();
}

void Canvas::fitAll (bool readable)
{
    if (views.empty()) return;
    juce::Rectangle<int> all;
    bool first = true;
    auto add = [&] (juce::Component& c)
    {
        if (! c.isVisible()) return;
        all = first ? c.getBounds() : all.getUnion (c.getBounds());
        first = false;
    };
    for (auto& [id, v] : views) add (*v);
    for (auto& [id, g] : groupViews) add (*g);
    if (first) return;
    const auto area = getLocalBounds().reduced (24).toFloat();
    const float wanted = juce::jmin (area.getWidth() / (float) all.getWidth(), area.getHeight() / (float) all.getHeight());
    constexpr float readableZoom = 0.75f; // (card labels 12.1 px -> ~9 px: still read at 175 %)
    zoom = juce::jlimit (readable ? readableZoom : minZoom, 1.0f, wanted);
    pan = area.getCentre() - all.toFloat().getCentre() * zoom;
    // Too big to fit: show it from the top (and, opening, from the left).
    if (wanted < zoom) pan.y = area.getY() - (float) all.getY() * zoom;
    if (readable && wanted < zoom) pan.x = area.getX() - (float) all.getX() * zoom;
    updateTransform();
}

juce::Point<float> Canvas::toWorld (juce::Point<float> p) const { return (p - pan) / zoom; }

BoxView* Canvas::findView (int id)
{
    const auto it = views.find (id);
    return it != views.end() ? it->second.get() : nullptr;
}

BoxView* Canvas::boxAt (juce::Point<float> w)
{
    for (int i = world->getNumChildComponents(); --i >= 0;)
        if (auto* v = dynamic_cast<BoxView*> (world->getChildComponent (i)); v != nullptr && v->isVisible())
        {
            const auto local = w - v->getPosition().toFloat();
            if (v->hitTest ((int) local.x, (int) local.y)) return v;
        }
    return nullptr;
}

bool Canvas::runsPerNote (int id) const
{
    const auto* m = host.currentPatch().find (id);
    return m != nullptr && m->perNote;
}

juce::Point<float> Canvas::outputPoint (int id, const std::string& port) const
{
    if (const auto* g = foldedGroupOf (id))
        if (auto gv = groupViews.find (g->id); gv != groupViews.end())
            return gv->second->getPosition().toFloat() + gv->second->outputPos (id, port);
    const auto it = views.find (id);
    if (it == views.end()) return {};
    const int i = it->second->getKind().outputIndex (port);
    return it->second->getPosition().toFloat() + it->second->outputPos (juce::jmax (0, i));
}

juce::Point<float> Canvas::inputPoint (int id, const std::string& port) const
{
    if (const auto* g = foldedGroupOf (id))
        if (auto gv = groupViews.find (g->id); gv != groupViews.end())
            return gv->second->getPosition().toFloat() + gv->second->inputPos (id, port);
    const auto it = views.find (id);
    if (it == views.end()) return {};
    const auto& v = *it->second;
    if (port.rfind ("param:", 0) == 0)
        return v.getPosition().toFloat() + v.modPortPos (v.getKind().paramIndex (port.substr (6)));
    return v.getPosition().toFloat() + v.inputPos (juce::jmax (0, v.getKind().inputIndex (port)));
}

juce::Path Canvas::cablePath (const Cable& c) const
{
    const auto a = outputPoint (c.fromId, c.fromPort);
    const auto b = inputPoint (c.toId, c.toPort);
    // Through its reroute dots, each leg leaving and arriving level (Blueprint).
    std::vector<juce::Point<float>> pts { a };
    for (auto& v : c.via) pts.push_back ({ v[0], v[1] });
    pts.push_back (b);
    // A short straight stub out of and into each port, so the curve starts
    // clear of the port names.
    pts.front() = a.translated (8.0f, 0.0f);
    pts.back() = b.translated (-8.0f, 0.0f);
    juce::Path p;
    p.startNewSubPath (a);
    p.lineTo (pts.front());
    for (size_t i = 1; i < pts.size(); ++i)
    {
        const auto from = pts[i - 1], to = pts[i];
        const float dx = juce::jmax (c.via.empty() ? 40.0f : 20.0f, std::abs (to.x - from.x) * 0.5f);
        p.cubicTo (from.translated (dx, 0.0f), to.translated (-dx, 0.0f), to);
    }
    p.lineTo (b);
    return p;
}

void Canvas::cutPort (int boxId, const std::string& port, bool output)
{
    Patch next = host.currentPatch();
    const auto before = next.cables.size();
    next.cables.erase (std::remove_if (next.cables.begin(), next.cables.end(), [&] (const Cable& c)
    {
        return output ? (c.fromId == boxId && c.fromPort == port) : (c.toId == boxId && c.toPort == port);
    }), next.cables.end());
    if (next.cables.size() == before) return;
    host.applyEdit (next, "cut cables");
    refresh();
}

std::pair<int, int> Canvas::rerouteAt (juce::Point<float> w) const
{
    const auto& patch = host.currentPatch();
    for (int i = (int) patch.cables.size(); --i >= 0;)
    {
        const auto& c = patch.cables[(size_t) i];
        if (hiddenCable (c)) continue;
        for (int k = 0; k < (int) c.via.size(); ++k)
            if (juce::Point<float> (c.via[(size_t) k][0], c.via[(size_t) k][1]).getDistanceFrom (w) < 9.0f) return { i, k };
    }
    return { -1, -1 };
}

void Canvas::addReroute (int cable, juce::Point<float> w)
{
    Patch next = host.currentPatch();
    if (cable < 0 || cable >= (int) next.cables.size()) return;
    auto& c = next.cables[(size_t) cable];
    // In order along the cable: after every dot that comes before the click.
    const auto path = cablePath (c);
    juce::Point<float> nearest;
    const float at = path.getNearestPoint (w, nearest);
    size_t index = 0;
    for (; index < c.via.size(); ++index)
    {
        juce::Point<float> np;
        if (path.getNearestPoint ({ c.via[index][0], c.via[index][1] }, np) > at) break;
    }
    c.via.insert (c.via.begin() + (long) index, { w.x, w.y });
    host.applyEdit (next, "add reroute");
    refresh();
}

int Canvas::cableAt (juce::Point<float> w, float tolerance) const
{
    const auto& patch = host.currentPatch();
    for (int i = (int) patch.cables.size(); --i >= 0;)
    {
        if (hiddenCable (patch.cables[(size_t) i])) continue;
        const auto path = cablePath (patch.cables[(size_t) i]);
        juce::Point<float> nearest;
        path.getNearestPoint (w, nearest);
        if (nearest.getDistanceFrom (w) <= tolerance) return i;
    }
    return -1;
}

int Canvas::handleAt (juce::Point<float> w) const
{
    const auto& patch = host.currentPatch();
    for (int i = (int) patch.cables.size(); --i >= 0;)
    {
        const auto& c = patch.cables[(size_t) i];
        if (! c.toParam() || hiddenCable (c)) continue;
        const auto path = cablePath (c);
        if (path.getPointAlongPath (path.getLength() * 0.5f).getDistanceFrom (w) < 10.0f) return i;
    }
    return -1;
}

juce::Point<float> Canvas::badgePoint (const Cable& c) const
{
    // The middle; a knob cable's depth dot sits there, so a third of the way along.
    // (floats a little above the wire so it never sits on the ports)
    const auto path = cablePath (c);
    auto p = path.getPointAlongPath (path.getLength() * (c.toParam() ? 0.33f : 0.5f)).translated (0.0f, -14.0f);
    // A short cable between close cards: the badge goes above both cards, never on a port or title.
    const auto pill = juce::Rectangle<float> (110.0f, 20.0f).withCentre (p);
    float top = p.y;
    bool hits = false;
    for (int id : { c.fromId, c.toId })
        if (auto* v = const_cast<Canvas*> (this)->findView (id))
        {
            const auto card = v->cardArea() + v->getPosition().toFloat();
            if (card.intersects (pill)) { hits = true; top = juce::jmin (top, card.getY() - 14.0f); }
        }
    if (hits) p.y = top;
    return p;
}

int Canvas::badgeAt (juce::Point<float> w) const
{
    const auto& patch = host.currentPatch();
    for (int i = (int) patch.cables.size(); --i >= 0;)
    {
        const auto& c = patch.cables[(size_t) i];
        if (! c.tools.active() || hiddenCable (c)) continue;
        const auto at = badgePoint (c);
        if (std::abs (at.x - w.x) < 30.0f && std::abs (at.y - w.y) < 10.0f) return i;
    }
    return -1;
}

void Canvas::showCableTools (int index)
{
    const auto& patch = host.currentPatch();
    if (index < 0 || index >= (int) patch.cables.size()) return;
    auto panel = std::make_unique<CableToolsPanel> (host, patch.cables[(size_t) index]);
    juce::Component::SafePointer<Canvas> safe (this);
    panel->onEdited = [safe] { if (safe != nullptr) safe->world->repaint(); };
    const auto at = getMouseXYRelative();
    juce::CallOutBox::launchAsynchronously (std::move (panel), juce::Rectangle<int> (at.x, at.y, 1, 1), this);
}

void Canvas::paint (juce::Graphics& g)
{
    g.fillAll (Ui::bg);
    // The dot grid, moving and scaling with the world.
    const float step = 24.0f * zoom;
    if (step < 6.0f) return;
    g.setColour (Ui::line.withAlpha (0.9f));
    const float ox = std::fmod (pan.x, step), oy = std::fmod (pan.y, step);
    for (float y = oy; y < (float) getHeight(); y += step)
        for (float x = ox; x < (float) getWidth(); x += step)
            g.fillRect (x, y, 1.5f, 1.5f);
}

void Canvas::resized() { world->setBounds (0, 0, worldSize, worldSize); updateTransform(); }

void Canvas::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto w = toWorld (e.position);
    if (e.mods.isPopupMenu())
    {
        if (const int c = cableAt (w, 6.0f / juce::jmin (1.0f, zoom)); c >= 0) { cableMenu (c); return; }
        showLibrary (w);
        return;
    }
    if (const auto [rc, rk] = rerouteAt (w); rc >= 0)
    {
        // A reroute dot: drag it, double-click it away.
        if (e.getNumberOfClicks() > 1)
        {
            Patch next = host.currentPatch();
            auto& via = next.cables[(size_t) rc].via;
            via.erase (via.begin() + rk);
            host.applyEdit (next, "remove reroute");
            refresh();
            return;
        }
        rerouteCable = rc;
        rerouteIndex = rk;
        return;
    }
    ++clickStamp;
    clickCable = -1;
    if (const int b = badgeAt (w); b >= 0 && e.getNumberOfClicks() == 1) { showCableTools (b); return; }
    if (const int h = handleAt (w); h >= 0)
    {
        depthCable = h;
        depthStart = host.currentPatch().cables[(size_t) h].depth;
        if (e.getNumberOfClicks() > 1)
        {
            Patch next = host.currentPatch();
            next.cables[(size_t) h].depth = 0.5f;
            host.applyEdit (next, "depth");
            host.knobGestureEnded(); // (a later drag is its own step)
            depthCable = -1;
            world->repaint();
        }
        return;
    }
    if (e.getNumberOfClicks() > 1)
    {
        // On a cable: a reroute dot there (Blueprint); on the canvas: the library.
        if (const int c = cableAt (w, 6.0f / juce::jmin (1.0f, zoom)); c >= 0) { addReroute (c, w); return; }
        showLibrary (w);
        return;
    }
    boxSelected (0);
    if (! e.mods.isShiftDown()) clickCable = cableAt (w, 6.0f / juce::jmin (1.0f, zoom));
    if (e.mods.isShiftDown())
    {
        // Shift-drag on the empty canvas: pick every box the rectangle touches.
        lassoing = true;
        lasso = juce::Rectangle<float> (w, w);
        return;
    }
    if (! picked.empty()) setPicked ({});
    panning = true;
    panStart = pan;
}

void Canvas::mouseDrag (const juce::MouseEvent& e)
{
    if (rerouteCable >= 0)
    {
        auto next = host.currentPatch();
        if (rerouteCable >= (int) next.cables.size() || rerouteIndex >= (int) next.cables[(size_t) rerouteCable].via.size()) return;
        const auto w = toWorld (e.position);
        next.cables[(size_t) rerouteCable].via[(size_t) rerouteIndex] = { w.x, w.y };
        host.applyEdit (next, "move reroute");
        world->repaint();
        return;
    }
    if (depthCable >= 0)
    {
        auto next = host.currentPatch();
        if (depthCable >= (int) next.cables.size()) return;
        next.cables[(size_t) depthCable].depth = juce::jlimit (-1.0f, 1.0f, depthStart - (float) e.getDistanceFromDragStartY() / 120.0f);
        // The cable keeps its state and glides to the new depth.
        host.applyEdit (next, "depth");
        refresh();
        return;
    }
    if (lassoing)
    {
        lasso = juce::Rectangle<float> (toWorld (e.mouseDownPosition), toWorld (e.position));
        world->repaint();
        return;
    }
    if (panning)
    {
        pan = panStart + e.getOffsetFromDragStart().toFloat();
        updateTransform();
    }
}

void Canvas::mouseUp (const juce::MouseEvent& e)
{
    if (clickCable >= 0 && e.getDistanceFromDragStart() < 4)
    {
        // A plain click on a cable: its tools, unless a second click makes
        // it a double-click (a reroute dot).
        const int stamp = clickStamp;
        const auto& cs = host.currentPatch().cables;
        if (clickCable < (int) cs.size())
        {
            const Cable clicked = cs[(size_t) clickCable];
            juce::Component::SafePointer<Canvas> safe (this);
            juce::Timer::callAfterDelay (juce::MouseEvent::getDoubleClickTimeout() + 30, [safe, stamp, clicked]
            {
                if (safe == nullptr || safe->clickStamp != stamp) return;
                // (the cable is found by its ends: the patch may have changed meanwhile)
                const auto& now = safe->host.currentPatch().cables;
                for (size_t i = 0; i < now.size(); ++i)
                    if (now[i].sameEnds (clicked)) { safe->showCableTools ((int) i); break; }
            });
        }
    }
    clickCable = -1;
    if (lassoing)
    {
        std::vector<int> ids;
        for (auto& [id, v] : views)
            if (v->isVisible() && (v->cardArea() + v->getPosition().toFloat()).intersects (lasso)) ids.push_back (id);
        lassoing = false;
        setPicked (std::move (ids));
        world->repaint();
    }
    if (depthCable >= 0 || rerouteCable >= 0) host.knobGestureEnded();
    depthCable = -1;
    rerouteCable = rerouteIndex = -1;
    panning = false;
}

void Canvas::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& d)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        setZoom (zoom * std::pow (2.0f, d.deltaY * 1.5f), e.position);
    else
    {
        pan += juce::Point<float> (d.deltaX, d.deltaY) * 400.0f;
        updateTransform();
    }
}

void Canvas::mouseMagnify (const juce::MouseEvent& e, float scale) { setZoom (zoom * scale, e.position); }

bool Canvas::keyPressed (const juce::KeyPress& key)
{
    if ((key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) && selected != 0)
    {
        removeBox (selected);
        return true;
    }
    if (key.getTextCharacter() == 'f' || key.getTextCharacter() == 'F') { fitAll(); return true; }
    if (key == juce::KeyPress ('g', juce::ModifierKeys::commandModifier, 0) && picked.size() > 1) { groupBoxes (picked); return true; }
    return false;
}

void Canvas::boxSelected (int id)
{
    ++clickStamp; // (a pending cable click is over)
    if (selected == id) return;
    selected = id;
    for (auto& [i, v] : views) v->repaint();
}

int Canvas::addBox (const std::string& kind, juce::Point<float> at)
{
    Patch next = host.currentPatch();
    const int id = next.add (kind, juce::jlimit (0.0f, (float) (worldSize - 2 * BoxView::side), at.x - (float) BoxView::side),
                             juce::jlimit (0.0f, (float) worldSize - 400.0f, at.y - 16.0f));
    if (! host.applyEdit (next, "add " + juce::String (kind))) return 0;
    refresh();
    boxSelected (id);
    return id;
}

void Canvas::removeBox (int id)
{
    Patch next = host.currentPatch();
    if (next.find (id) == nullptr) return;
    next.remove (id);
    if (selected == id) selected = 0;
    host.applyEdit (next, "delete");
    refresh();
}

void Canvas::askPerNote (int id)
{
    const auto* m = host.currentPatch().find (id);
    const auto* kind = m != nullptr ? findKind (m->kind) : nullptr;
    // An effect box PER NOTE keeps a whole effect engine per voice (32 of
    // them): ask first (plan: heavy modules warn before they're added).
    if (kind == nullptr || kind->fxType == 0 || m->perNote) { togglePerNote (id); return; }
    juce::Component::SafePointer<Canvas> safe (this);
    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::NoIcon)
                                      .withTitle ("Run " + juce::String (kind->name) + " PER NOTE?")
                                      .withMessage ("Each note gets its own " + juce::String (kind->name)
                                                    + ". That keeps 32 copies of the effect: about 190 MB of memory, and the CPU of one effect per playing note.")
                                      .withButton ("PER NOTE")
                                      .withButton ("Keep ONCE")
                                      .withAssociatedComponent (this),
                                  [safe, id] (int result)
                                  {
                                      if (safe != nullptr && result == 1) safe->togglePerNote (id);
                                  });
}

void Canvas::togglePerNote (int id)
{
    Patch next = host.currentPatch();
    auto* m = next.find (id);
    if (m == nullptr) return;
    m->perNote = ! m->perNote;
    host.applyEdit (next, "per note / once");
    refresh();
}

bool Canvas::connect (int fromId, const std::string& fromPort, int toId, const std::string& toPort)
{
    Patch next = host.currentPatch();
    // An input takes one cable from a given output once; knobs take many.
    float depth = 1.0f;
    if (toPort.rfind ("param:", 0) == 0) depth = 0.5f;
    if (! next.connect (fromId, fromPort, toId, toPort, depth)) return false;
    const bool ok = host.applyEdit (next, "connect");
    refresh();
    return ok;
}

void Canvas::moveBox (int id, juce::Point<float> to)
{
    Patch next = host.currentPatch();
    auto* m = next.find (id);
    if (m == nullptr) return;
    const auto* shown = findView (id);
    m->x = juce::jlimit (0.0f, (float) (worldSize - (shown != nullptr ? shown->getWidth() : 2 * BoxView::side)), to.x);
    m->y = juce::jlimit (0.0f, (float) (worldSize - (shown != nullptr ? shown->getHeight() : 200)), to.y);

    // Dropped on an audio cable, a box with an audio in and out and no cables
    // yet goes into it (drop-on-cable insert).
    const auto* kind = findKind (m->kind);
    bool loose = true;
    for (auto& c : next.cables) loose = loose && c.fromId != id && c.toId != id;
    int in = -1, out = -1;
    for (int i = 0; kind != nullptr && i < (int) kind->inputs.size() && in < 0; ++i)
        if (kind->inputs[(size_t) i].type == PortType::Audio) in = i;
    for (int i = 0; kind != nullptr && i < (int) kind->outputs.size() && out < 0; ++i)
        if (kind->outputs[(size_t) i].type == PortType::Audio) out = i;
    if (loose && in >= 0 && out >= 0)
        if (auto* v = findView (id))
        {
            const auto centre = to + v->cardArea().getCentre();
            if (const int ci = cableAt (centre, 28.0f); ci >= 0)
            {
                const auto c = next.cables[(size_t) ci];
                if (! c.toParam() && outType (next, c.fromId, c.fromPort) == PortType::Audio && c.fromId != id && c.toId != id)
                {
                    next.cables.erase (next.cables.begin() + ci);
                    next.connect (c.fromId, c.fromPort, id, kind->inputs[(size_t) in].id, c.depth, c.reduce);
                    next.connect (id, kind->outputs[(size_t) out].id, c.toId, c.toPort);
                    // Tidy: the box lines up just after the cable's source, and
                    // the boxes after it move right to make room.
                    const auto* src = next.find (c.fromId);
                    auto* sv = findView (c.fromId);
                    if (src != nullptr && sv != nullptr)
                    {
                        const float gap = 100.0f, side = (float) BoxView::side;
                        m->x = src->x + (float) sv->getWidth() - 2.0f * side + gap;
                        m->y = src->y;
                        m->x = juce::jlimit (0.0f, (float) worldSize - (float) v->getWidth(), m->x);
                        const float myRight = m->x + (float) v->getWidth() - side; // card right
                        float shift = 0.0f;
                        for (auto& other : next.modules)
                            if (other.id != id && other.id != c.fromId && other.x > src->x)
                                if (auto* ov = findView (other.id))
                                {
                                    const auto r = juce::Rectangle<float> (other.x, other.y, (float) ov->getWidth(), (float) ov->getHeight());
                                    const auto mine = juce::Rectangle<float> (m->x, m->y, (float) v->getWidth(), (float) v->getHeight());
                                    if (r.intersects (mine.withWidth (mine.getWidth() + gap)))
                                        shift = juce::jmax (shift, myRight + gap - (other.x + side));
                                }
                        if (shift > 0.0f)
                            for (auto& other : next.modules)
                                if (other.id != id && other.x > src->x + 1.0f)
                                {
                                    const auto* ov = findView (other.id);
                                    const float w = ov != nullptr ? (float) ov->getWidth() : (float) (2 * BoxView::side);
                                    other.x = std::max (other.x, std::min (other.x + shift, (float) worldSize - w));
                                }
                    }
                }
            }
        }
    host.applyEdit (next, "move");
    refresh();
}

void Canvas::showLibrary (juce::Point<float> worldAt, std::function<void (const std::string&)> picked)
{
    // Saved groups only when the pick lands a box on the canvas, not when it
    // finishes a cable or an insert, which need one box.
    const auto saved = picked ? std::vector<std::string>() : GroupLibrary::names();
    juce::Component::SafePointer<Canvas> safe (this);
    auto popup = std::make_unique<LibraryPopup> (saved, [safe, worldAt, picked] (const LibraryPopup::Entry& e)
    {
        if (safe == nullptr) return;
        if (! e.savedGroup.empty()) { safe->insertSavedGroup (e.savedGroup, worldAt); return; }
        if (picked) picked (e.kindId);
        else safe->addBox (e.kindId, worldAt);
    });
    auto* raw = popup.get();
    const auto at = getMouseXYRelative();
    juce::CallOutBox::launchAsynchronously (std::move (popup), juce::Rectangle<int> (at.x, at.y, 1, 1), this);
    raw->getSearch().grabKeyboardFocus();
}

void Canvas::cableMenu (int index)
{
    const auto& patch = host.currentPatch();
    if (index < 0 || index >= (int) patch.cables.size()) return;
    const auto c = patch.cables[(size_t) index];
    juce::PopupMenu m;
    m.addItem (2, "Cable tools...");
    if (c.tools.active()) m.addItem (3, "Plain wire (no tools)");
    m.addItem (1, "Delete cable");
    if (runsPerNote (c.fromId) && outType (patch, c.fromId, c.fromPort) != PortType::Notes)
    {
        m.addSectionHeader ("INTO ONCE, FROM PER NOTE");
        m.addItem (10, "Newest note", true, c.reduce == Reduce::Newest);
        m.addItem (11, "Loudest note", true, c.reduce == Reduce::Loudest);
        m.addItem (12, "Average of notes", true, c.reduce == Reduce::Average);
    }
    juce::Component::SafePointer<Canvas> safe (this);
    m.showMenuAsync (IlanaTheme::menuOptions (this).withMousePosition(), [safe, c] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        if (r == 2)
        {
            const auto& cs = safe->host.currentPatch().cables;
            for (size_t i = 0; i < cs.size(); ++i)
                if (cs[i].sameEnds (c)) { safe->showCableTools ((int) i); break; }
            return;
        }
        Patch next = safe->host.currentPatch();
        if (r == 3)
        {
            for (auto& cc : next.cables)
                if (cc.sameEnds (c)) cc.tools = {};
            safe->host.applyEdit (next, "plain wire");
            safe->refresh();
            return;
        }
        if (r == 1) next.disconnect (c.fromId, c.fromPort, c.toId, c.toPort);
        else
            for (auto& cc : next.cables)
                if (cc.sameEnds (c)) cc.reduce = (Reduce) (r - 10);
        safe->host.applyEdit (next, r == 1 ? "delete cable" : "reduce");
        safe->refresh();
    });
}

void Canvas::portPressed (BoxView& box, int port, bool output, const juce::MouseEvent& e)
{
    drag = {};
    drag.active = true;
    drag.boxId = box.getId();
    drag.port = port;
    drag.fromOutput = output;
    drag.end = e.getEventRelativeTo (world.get()).position;

    // Grabbing an input that has a cable picks that cable up from its source.
    if (! output)
    {
        const auto& patch = host.currentPatch();
        const auto& inId = box.getKind().inputs[(size_t) port].id;
        for (auto& c : patch.cables)
            if (c.toId == box.getId() && c.toPort == inId)
            {
                Patch next = patch;
                next.disconnect (c.fromId, c.fromPort, c.toId, c.toPort);
                const int fromId = c.fromId;
                const auto fromPort = c.fromPort;
                host.applyEdit (next, "unplug");
                if (auto* src = findView (fromId))
                {
                    drag.boxId = fromId;
                    drag.port = src->getKind().outputIndex (fromPort);
                    drag.fromOutput = true;
                }
                break;
            }
    }
    world->repaint();
}

void Canvas::modPortPressed (BoxView& box, int param, const juce::MouseEvent& e)
{
    // Grabbing a mod port picks up its newest cable from the source.
    const auto& patch = host.currentPatch();
    const auto target = "param:" + box.getKind().params[(size_t) param].id;
    for (int i = (int) patch.cables.size(); --i >= 0;)
    {
        const auto c = patch.cables[(size_t) i];
        if (c.toId != box.getId() || c.toPort != target) continue;
        auto* src = findView (c.fromId);
        if (src == nullptr) break;
        Patch next = patch;
        next.disconnect (c.fromId, c.fromPort, c.toId, c.toPort);
        host.applyEdit (next, "unplug");
        drag = {};
        drag.active = true;
        drag.boxId = c.fromId;
        drag.port = src->getKind().outputIndex (c.fromPort);
        drag.fromOutput = true;
        drag.end = e.getEventRelativeTo (world.get()).position;
        refresh();
        return;
    }
}

void Canvas::portDragged (const juce::MouseEvent& e)
{
    if (! drag.active) return;
    drag.end = e.getEventRelativeTo (world.get()).position;
    snapDrag();
    world->repaint();
}

// Port magnet (F2): within 26 px of a port that takes this cable, the end
// snaps onto it (a ring says so) and letting go there connects.
void Canvas::snapDrag()
{
    drag.snapBox = 0;
    drag.snapPort.clear();
    auto* source = findView (drag.boxId);
    if (source == nullptr) return;
    const auto& sk = source->getKind();
    const auto type = drag.fromOutput ? sk.outputs[(size_t) drag.port].type : sk.inputs[(size_t) drag.port].type;
    float best = 22.0f;
    juce::Point<float> at;
    for (auto& [vid, v] : views)
    {
        if (vid == drag.boxId || ! v->isVisible()) continue;
        const auto& k = v->getKind();
        if (drag.fromOutput)
        {
            for (auto& in : k.inputs)
                if (cableFits (type, in.type))
                    if (const auto p = inputPoint (vid, in.id); p.getDistanceFrom (drag.end) < best) { best = p.getDistanceFrom (drag.end); at = p; drag.snapBox = vid; drag.snapPort = in.id; }
        }
        else
            for (auto& out : k.outputs)
                if (cableFits (out.type, type))
                    if (const auto p = outputPoint (vid, out.id); p.getDistanceFrom (drag.end) < best) { best = p.getDistanceFrom (drag.end); at = p; drag.snapBox = vid; drag.snapPort = out.id; }
    }
    if (drag.snapBox != 0) drag.end = at;
}

void Canvas::portReleased (const juce::MouseEvent& e)
{
    if (! drag.active) return;
    finishConnection (e.getEventRelativeTo (world.get()).position);
    drag.active = false;
    world->repaint();
}

void Canvas::finishConnection (juce::Point<float> w)
{
    auto* source = findView (drag.boxId);
    if (source == nullptr) return;
    if (drag.snapBox != 0 && findView (drag.snapBox) != nullptr)
    {
        if (drag.fromOutput) connect (drag.boxId, source->getKind().outputs[(size_t) drag.port].id, drag.snapBox, drag.snapPort);
        else connect (drag.snapBox, drag.snapPort, drag.boxId, source->getKind().inputs[(size_t) drag.port].id);
        return;
    }
    auto* target = boxAt (w);
    if (target == source) return;

    if (drag.fromOutput)
    {
        const auto& out = source->getKind().outputs[(size_t) drag.port];
        if (target == nullptr)
        {
            // Released on empty canvas: pick a box, it lands there, wired.
            const int fromId = drag.boxId;
            const auto fromPort = out.id;
            const auto type = out.type;
            showLibrary (w, [this, w, fromId, fromPort, type] (const std::string& kind)
            {
                const int id = addBox (kind, w);
                const auto* k = findKind (kind);
                if (id == 0 || k == nullptr) return;
                for (auto& in : k->inputs)
                    if (cableFits (type, in.type))
                    {
                        connect (fromId, fromPort, id, in.id);
                        return;
                    }
                if (type != PortType::Notes && ! insideBlockOnly (type) && ! k->params.empty())
                    connect (fromId, fromPort, id, "param:" + k->params[0].id);
            });
            return;
        }
        const auto local = w - target->getPosition().toFloat();
        if (const int in = target->inputAt (local); in >= 0)
            connect (drag.boxId, out.id, target->getId(), target->getKind().inputs[(size_t) in].id);
        else if (const int mp = target->modPortAt (local); mp >= 0 && out.type != PortType::Notes && ! insideBlockOnly (out.type))
            connect (drag.boxId, out.id, target->getId(), "param:" + target->getKind().params[(size_t) mp].id);
        else if (const int knob = target->knobAt (local); knob >= 0 && out.type != PortType::Notes && ! insideBlockOnly (out.type))
            connect (drag.boxId, out.id, target->getId(), "param:" + target->getKind().params[(size_t) knob].id);
        return;
    }

    if (target == nullptr) return;
    const auto local = w - target->getPosition().toFloat();
    if (const int o = target->outputAt (local); o >= 0)
        connect (target->getId(), target->getKind().outputs[(size_t) o].id, drag.boxId, source->getKind().inputs[(size_t) drag.port].id);
}
} // namespace ilm
