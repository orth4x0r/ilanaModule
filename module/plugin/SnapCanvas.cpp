// ilanaModule: snapping on the canvas (ilana's pick "Snap together"). Where
// the cards sit (Snap.h holds the rules), the seams and labels that stand for
// the cables between snapped cards, where the other cables meet a card, and
// dragging a card into place.
#include "BoxKnobs.h"
#include "BoxView.h"
#include "Canvas.h"
#include "GroupView.h"
#include "LibraryPopup.h"
#include "PinStyle.h"

#include "gui/IlanaLookAndFeel.h"
#include "gui/MenuLook.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace ilm
{
using namespace IlanaTheme;

namespace
{
constexpr float worldEdge = 8000.0f;
constexpr float labelHeight = 14.0f;

bool isEffect (const KindDef& k) { return k.fxType != 0 || k.category == "Effects"; }

// A box's card with a little air: what a group's frame goes round.
juce::Rectangle<int> memberArea (const BoxView& v)
{
    return v.getBounds().reduced (BoxView::side - 28, 0);
}

int portOf (const std::vector<PortDef>& ports, PortType t)
{
    for (size_t i = 0; i < ports.size(); ++i)
        if (ports[i].type == t) return (int) i;
    return -1;
}

// The first pair of ports a cable from a to b could join (sound first).
std::pair<int, int> portsBetween (const KindDef& a, const KindDef& b)
{
    if (a.id == "out") return { -1, -1 };
    for (auto t : { PortType::Audio, PortType::Notes, PortType::Mod })
        if (const int out = portOf (a.outputs, t), in = portOf (b.inputs, t); out >= 0 && in >= 0) return { out, in };
    return { -1, -1 };
}

// The knob a modulator most likely wants: the one a box is known for.
std::string mainKnob (const KindDef& k)
{
    static const std::map<std::string, std::string> known { { "filter", "cutoff" }, { "vca", "gain" }, { "wavetable", "pos" }, { "fx_filter", "fx_filter_cutoff" }, { "out", "level" } };
    if (const auto it = known.find (k.id); it != known.end()) return it->second;
    for (auto& pid : cardPlan (k).core)
        if (const int p = k.paramIndex (pid); p >= 0 && k.params[(size_t) p].kind == ParamKind::Continuous) return pid;
    for (auto& p : k.params)
        if (p.kind == ParamKind::Continuous) return p.id;
    return {};
}

// "+ Add a box" under the last box.
class AddSlot final : public juce::Button
{
public:
    AddSlot() : juce::Button ("Add a box") { setTooltip ("Pick a box: an effect goes in at the end of the sound, just before Out."); }
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.75f);
        g.setColour (over ? Ui::text3 : juce::Colour (0xff343943));
        g.drawRoundedRectangle (r, BoxLook::corner, 1.2f);
        const auto f = juce::Font (font (TextSize::body));
        const juce::String text ("Add a box");
        const float w = juce::GlyphArrangement::getStringWidth (f, text);
        const float x = r.getCentreX() - (w + 14.0f) * 0.5f;
        g.setColour (over ? Ui::text : Ui::text2);
        g.fillRect (juce::Rectangle<float> (8.0f, 1.4f).withCentre ({ x + 4.0f, r.getCentreY() }));
        g.fillRect (juce::Rectangle<float> (1.4f, 8.0f).withCentre ({ x + 4.0f, r.getCentreY() }));
        g.setFont (f);
        g.drawText (text, juce::Rectangle<float> (x + 14.0f, r.getY(), w + 2.0f, r.getHeight()), juce::Justification::centredLeft, false);
    }
};
} // namespace

// ------------------------------------------------------- names and colours
// OSC 1, OSC 2: an oscillator is counted, an envelope is called after what it
// sits under (FILT ENV, AMP ENV), the rest by their kind; each modulator and
// oscillator in a colour of its own, so a cable or a ring says where it is from.
std::map<int, Canvas::Identity> Canvas::identities() const
{
    static const juce::uint32 oscs[] { 0xfff2b83d, 0xff5b8cff, 0xff3ecf9a, 0xffff7fb0, 0xff58c9e8, 0xffd7a0ff };
    static const juce::uint32 lfos[] { 0xffff5fa2, 0xff35c8ff, 0xff5fe0b8, 0xffffb35c };
    static const juce::uint32 envs[] { 0xffffa64d, 0xff4fd0c0, 0xffc78bff, 0xff8fb4ff };
    const auto& patch = host.currentPatch();
    std::map<int, Identity> out;
    std::map<juce::String, int> count;
    int osc = 0, lfo = 0, env = 0;
    for (auto& m : patch.modules)
    {
        const auto* k = findKind (m.kind);
        if (k == nullptr) continue;
        Identity who { juce::String (k->name).toUpperCase(), BoxView::colourFor (*k) };
        if (k->category == "Oscillators" && k->id != "sub" && k->id != "noise")
        {
            who.colour = juce::Colour (oscs[osc % 6]);
            who.title = "OSC " + juce::String (++osc);
        }
        else if (k->id == "lfo")
        {
            who.colour = juce::Colour (lfos[lfo % 4]);
            who.title = "LFO " + juce::String (++lfo);
        }
        else if (k->id == "env")
        {
            const auto it = snaps.find (m.id);
            const auto* owner = it != snaps.end() && it->second.mod ? patch.find (it->second.owner) : nullptr;
            if (owner != nullptr && owner->kind == "vca") who = { "AMP ENV", juce::Colour (0xffff5a4a) };
            else if (owner != nullptr && owner->kind == "filter") who = { "FILT ENV", juce::Colour (0xff7d86ff) };
            else who = { "ENV", juce::Colour (envs[env++ % 4]) };
        }
        else if (k->id == "vca") who.title = "AMP";
        if (const int n = ++count[who.title]; n > 1) who.title << " " << n;
        if (! m.label.empty() && m.label != k->name) who.title = juce::String (m.label).toUpperCase();
        out[m.id] = who;
    }
    return out;
}

// ------------------------------------------------------- where the cards sit
juce::Rectangle<float> Canvas::cardOf (int id) const
{
    const auto it = views.find (id);
    return it != views.end() ? it->second->cardArea() + it->second->getPosition().toFloat() : juce::Rectangle<float>();
}

std::map<int, Snap::Size> Canvas::cardSizes() const
{
    std::map<int, Snap::Size> out;
    for (auto& [id, v] : views) out[id] = { v->cardArea().getWidth(), v->cardArea().getHeight() };
    return out;
}

// A stack is as wide as its widest card; snapped neighbours that both carry a
// modulator are made equally tall, so the modulators start on one line.
void Canvas::fitCards (const Snap::Links& ls)
{
    const auto& patch = host.currentPatch();
    // Room for the labels of a modulator's cables, in its header.
    const auto f = juce::Font (font (TextSize::tiny, true, true));
    for (auto& [id, v] : views)
    {
        float room = 0.0f;
        for (auto& c : patch.cables)
            if (c.fromId == id && c.toParam() && Snap::shownBySnap (ls, c))
                room += juce::GlyphArrangement::getStringWidth (f, cableLabel (c)) + 14.0f + (room > 0.0f ? 4.0f : 0.0f);
        v->setLabelRoom (room);
    }
    for (auto& [id, v] : views)
    {
        const auto it = ls.find (id);
        if (it != ls.end() && it->second.below) continue; // (not the top of its stack)
        std::vector<int> stack { id };
        for (int next = Snap::childOf (ls, id, true); next != 0; next = Snap::childOf (ls, next, true)) stack.push_back (next);
        int width = 0;
        for (int m : stack) if (auto* s = findView (m)) width = juce::jmax (width, s->naturalWidth());
        for (int m : stack) if (auto* s = findView (m)) s->setCardWidth (stack.size() > 1 ? width : 0);
    }
    auto carries = [&ls] (int id)
    {
        const int child = Snap::childOf (ls, id, true);
        return child != 0 && ls.at (child).mod;
    };
    std::set<int> done;
    for (auto& [id, v] : views)
    {
        if (done.count (id) != 0) continue;
        const auto it = ls.find (id);
        if (carries (id) && it != ls.end() && ! it->second.below && carries (it->second.parent)) continue; // (its row starts further left)
        std::vector<int> row { id };
        if (carries (id))
            for (int next = Snap::childOf (ls, id, false); next != 0 && carries (next); next = Snap::childOf (ls, next, false)) row.push_back (next);
        int tallest = 0;
        for (int m : row) if (auto* s = findView (m)) tallest = juce::jmax (tallest, s->naturalHeight());
        for (int m : row)
            if (auto* s = findView (m))
            {
                const int extra = tallest - s->naturalHeight();
                s->setExtraHeight (extra <= 140 ? extra : 0);
                done.insert (m);
            }
    }
}

// A patch no hand has placed (made before snapping, imported, or built by
// Claude): the boxes snap where there is one obvious place, the rest in columns.
void Canvas::arrangeIfNew()
{
    Patch next = host.currentPatch();
    Snap::autoSnap (next, [this] (int id) { const auto it = views.find (id); return it != views.end() ? (float) it->second->naturalHeight() : 200.0f; });
    const auto ls = Snap::links (next);
    // (a modulator's label needs its room before the stacks' widths are known)
    fitCards (ls);
    Snap::arrange (next, ls, cardSizes(), (float) BoxView::side);
    for (auto& c : next.cables) c.via.clear(); // (dots drawn for where the boxes were)
    host.storeLayout (next);
}

void Canvas::placeBoxes()
{
    const auto& patch = host.currentPatch();
    snaps = Snap::links (patch);
    fitCards (snaps);
    const auto sizes = cardSizes();
    for (auto& m : patch.modules)
    {
        if (snaps.count (m.id) != 0) continue;
        for (auto& [id, p] : Snap::place (snaps, m.id, sizes))
            if (auto* v = findView (id)) v->setTopLeftPosition (juce::roundToInt (m.x + p.x), juce::roundToInt (m.y + p.y));
    }
    separateFamilies();
    separateGroups();
    placeGroups();

    // Which edges touch another card (square corners, no port on the edge).
    for (auto& [id, v] : views)
    {
        BoxView::Edges e;
        const auto me = cardOf (id);
        for (auto& [other, l] : snaps)
            if (other == id || l.parent == id)
            {
                const auto r = cardOf (other == id ? l.parent : other);
                if (l.below) (r.getY() < me.getY() ? e.above : e.below) = true;
                else (r.getX() < me.getX() ? e.left : e.right) = true;
            }
        // (a neighbour of the neighbour can touch too: the box under the next one)
        for (auto& [other, ov] : views)
        {
            if (other == id || ! ov->isVisible() || ! v->isVisible()) continue;
            const auto r = cardOf (other);
            if (r.getBottom() < me.getY() + 8.0f || r.getY() > me.getBottom() - 8.0f) continue;
            if (std::abs (me.getX() - r.getRight()) < Snap::seam + 1.5f) e.left = true;
            if (std::abs (r.getX() - me.getRight()) < Snap::seam + 1.5f) e.right = true;
        }
        v->setTouching (e);
    }

    // The slot for one more box, under the stack that ends in Out.
    int outBox = 0;
    for (auto& m : patch.modules) if (m.kind == "out" && outBox == 0 && foldedGroupOf (m.id) == nullptr) outBox = m.id;
    if (addSlot == nullptr)
    {
        addSlot = std::make_unique<AddSlot>();
        addSlot->onClick = [this]
        {
            juce::Component::SafePointer<Canvas> safe (this);
            showLibrary (addSlot->getPosition().toFloat(), [safe] (const std::string& kind) { if (safe != nullptr) safe->addAtEnd (kind); });
        };
        getWorld().addAndMakeVisible (*addSlot);
        addSlot->toBack();
    }
    int last = outBox;
    while (last != 0 && Snap::childOf (snaps, last, true) != 0) last = Snap::childOf (snaps, last, true);
    const auto under = cardOf (last);
    const auto slot = juce::Rectangle<float> (under.getX(), under.getBottom() + 16.0f, under.getWidth(), 44.0f);
    const bool clear = last != 0 && std::none_of (views.begin(), views.end(), [&] (auto& e) { return e.second->isVisible() && cardOf (e.first).expanded (0.0f, 8.0f).intersects (slot); });
    addSlot->setVisible (clear);
    addSlot->setBounds (slot.toNearestInt());
    updateOverlay();
}

void Canvas::boxSizeChanged()
{
    if (boxDrag.moved) return; // (a card in the hand stays there)
    placeBoxes();
    getWorld().repaint();
}

// A family of snapped cards that would sit on another is drawn just under it
// instead, so nothing hides. Display only: dragging saves where it shows.
void Canvas::separateFamilies()
{
    const auto& patch = host.currentPatch();
    std::set<int> folded;
    for (auto& g : patch.groups)
        if (g.folded) folded.insert (g.members.begin(), g.members.end());
    std::vector<std::vector<int>> families;
    for (auto& [id, v] : views)
        if (snaps.count (id) == 0 && folded.count (id) == 0) families.push_back (Snap::withFollowers (snaps, id));
    auto topOf = [this] (const std::vector<int>& f) { return cardOf (f.front()).getTopLeft(); };
    std::stable_sort (families.begin(), families.end(), [&] (auto& a, auto& b)
    {
        const auto pa = topOf (a), pb = topOf (b);
        return pa.y != pb.y ? pa.y < pb.y : pa.x < pb.x;
    });
    constexpr float gap = 12.0f;
    for (size_t i = 1; i < families.size(); ++i)
        for (int pass = 0; pass < 12; ++pass)
        {
            float down = 0.0f;
            for (size_t j = 0; j < i; ++j)
                for (int a : families[j])
                    for (int b : families[i])
                    {
                        const auto above = cardOf (a).expanded (4.0f, gap), me = cardOf (b);
                        if (above.intersects (me)) down = juce::jmax (down, above.getBottom() - me.getY());
                    }
            if (down <= 0.0f) break;
            for (int b : families[i])
                if (auto* v = findView (b)) v->setTopLeftPosition (v->getX(), v->getY() + (int) std::ceil (down));
        }
}

void Canvas::separateGroups()
{
    const auto& patch = host.currentPatch();
    std::map<int, bool> foldedMember;
    for (auto& g : patch.groups)
        if (g.folded) for (int mid : g.members) foldedMember[mid] = true;
    auto card = [] (BoxView* v) { return v->cardArea().toNearestInt() + v->getPosition(); };
    // Open groups (split blocks) move as one: a frame that would sit on
    // another frame, or on a card above its tab, slides right or down
    // (whichever is less) with all its boxes. Display only, like above.
    struct Frame { const BoxGroup* g; juce::Rectangle<int> r; };
    auto frameOf = [this] (const BoxGroup& g)
    {
        juce::Rectangle<int> r;
        bool first = true;
        for (int m : g.members)
            if (auto* v = findView (m)) { r = first ? memberArea (*v) : r.getUnion (memberArea (*v)); first = false; }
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
    // A loose card a frame grew over moves out at the frame's right, and what
    // stands to its right moves along, so the chain keeps its order.
    std::set<int> grouped;
    for (auto& g : patch.groups) grouped.insert (g.members.begin(), g.members.end());
    std::vector<std::vector<int>> families;
    for (auto& [id, v] : views)
    {
        if (snaps.count (id) != 0) continue;
        auto f = Snap::withFollowers (snaps, id);
        if (std::none_of (f.begin(), f.end(), [&] (int b) { return grouped.count (b) != 0; })) families.push_back (std::move (f));
    }
    for (auto& frame : placed)
    {
        int shift = 0, from = std::numeric_limits<int>::max();
        for (auto& f : families)
            for (int b : f)
            {
                const auto c = card (findView (b));
                if (c.getX() < frame.getX() || ! c.intersects (frame)) continue;
                const int left = card (findView (f.front())).getX();
                shift = juce::jmax (shift, frame.getRight() + 40 - left);
                from = juce::jmin (from, left);
            }
        if (shift <= 0) continue;
        for (auto& f : families)
        {
            const auto head = card (findView (f.front()));
            if (head.getX() < from || head.getY() > frame.getBottom()) continue;
            for (int b : f)
                if (auto* v = findView (b)) v->setTopLeftPosition (v->getX() + shift, v->getY());
        }
    }
}

void Canvas::placeGroups()
{
    const auto& patch = host.currentPatch();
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
            getWorld().addAndMakeVisible (*gv);
        }
        juce::Rectangle<int> bounds;
        bool first = true;
        for (int m : g.members)
            if (auto* v = findView (m))
            {
                bounds = first ? memberArea (*v) : bounds.getUnion (memberArea (*v));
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
}

Patch Canvas::patchAsShown() const
{
    Patch p = host.currentPatch();
    for (auto& m : p.modules)
        if (const auto it = views.find (m.id); it != views.end() && snaps.count (m.id) != 0) { m.x = (float) it->second->getX(); m.y = (float) it->second->getY(); }
    return p;
}

// ------------------------------------------------------- seams and labels
juce::String Canvas::cableLabel (const Cable& c) const
{
    const auto* m = host.currentPatch().find (c.toId);
    const auto* k = m != nullptr ? findKind (m->kind) : nullptr;
    const int p = k != nullptr ? k->paramIndex (c.paramId()) : -1;
    if (p < 0) return "?";
    const auto valueOf = [m, k] (const std::string& pid)
    {
        const auto it = m->params.find (pid);
        const int i = k->paramIndex (pid);
        return it != m->params.end() ? it->second : i >= 0 ? k->params[(size_t) i].def : 0.0f;
    };
    // ("Pitch +" and "Amp +" add to the patch's own: the amount brings its own sign)
    auto name = juce::String (paramLabel (*k, p, valueOf)).toUpperCase();
    if (name.endsWith (" +")) name = name.dropLastCharacters (2);
    const int percent = juce::roundToInt (c.depth * 100.0f);
    return percent == 100 ? name : name + (percent >= 0 ? " +" : " ") + juce::String (percent) + "%"; // (all the way needs no number)
}

void Canvas::updateOverlay()
{
    labels.clear();
    seams.clear();
    const auto& patch = host.currentPatch();
    const auto f = juce::Font (font (TextSize::tiny, true, true));
    std::map<int, float> used; // what a modulator's header already holds
    for (size_t i = 0; i < patch.cables.size(); ++i)
    {
        const auto& c = patch.cables[i];
        auto* from = findView (c.fromId);
        auto* to = findView (c.toId);
        if (from == nullptr || to == nullptr || hiddenCable (c)) continue;
        const bool shown = Snap::shownBySnap (snaps, c);
        if (! shown && ! c.toParam()) continue;
        if (shown && ! from->isVisible()) continue;
        if (! c.toParam())
        {
            const auto l = snaps.at (c.toId);
            const auto child = cardOf (c.toId), parent = cardOf (c.fromId);
            if (std::any_of (seams.begin(), seams.end(), [&] (auto& s) { return ! s.mod && patch.cables[(size_t) s.cable].toId == c.toId; })) continue; // (one arrow for a pair)
            const auto type = from->getKind().outputs[(size_t) juce::jmax (0, from->getKind().outputIndex (c.fromPort))].type;
            seams.push_back ({ (int) i, l.below ? juce::Point<float> (child.getCentreX(), child.getY() - Snap::seam * 0.5f)
                                                : juce::Point<float> (child.getX() - Snap::seam * 0.5f, juce::jmax (child.getY(), parent.getY()) + (float) BoxView::header * 0.5f),
                               l.below, false, type == PortType::Audio ? BoxLook::audio : type == PortType::Mod ? from->colour() : PinStyle::colour (type) });
            continue;
        }
        Label l;
        l.cable = (int) i;
        l.text = cableLabel (c);
        l.colour = from->colour();
        const float w = juce::GlyphArrangement::getStringWidth (f, l.text) + 14.0f;
        if (shown)
        {
            // In the modulator's own header, and one arrow up at the seam.
            const auto card = cardOf (c.fromId);
            float& taken = used[c.fromId];
            if (taken == 0.0f) seams.push_back ({ (int) i, { card.getCentreX(), card.getY() - Snap::seam }, true, true, l.colour });
            l.area = juce::Rectangle<float> (card.getRight() - (float) BoxView::pad + 2.0f - taken - w, card.getY() + ((float) BoxView::header - labelHeight) * 0.5f, w, labelHeight);
            taken += w + 4.0f;
        }
        else
        {
            // At the end of the line, beside the card (its knobs stay clear); kept off the next card.
            const auto end = cableEnd (c.toId, c.toPort, false, cardOf (c.fromId).getCentre());
            const bool right = end.out.x > 0.0f, left = end.out.x < 0.0f;
            float x = right ? end.at.x + 3.0f : left ? end.at.x - 3.0f - w : end.at.x - w * 0.5f;
            const auto area = juce::Rectangle<float> (x, end.at.y - labelHeight * 0.5f, w, labelHeight);
            for (auto& [id, v] : views)
            {
                if (id == c.toId || ! v->isVisible()) continue;
                const auto o = cardOf (id);
                if (! o.expanded (3.0f).intersects (area)) continue;
                if (right) x = juce::jmin (x, o.getX() - 3.0f - w);
                if (left) x = juce::jmax (x, o.getRight() + 3.0f);
            }
            l.area = area.withX (x);
            // (two cables into one knob, or into knobs side by side: one under the other)
            for (int pass = 0; pass < 6; ++pass)
                for (auto& other : labels)
                    if (other.area.expanded (0.0f, 1.0f).intersects (l.area)) l.area.setY (other.area.getBottom() + 2.0f);
        }
        labels.push_back (std::move (l));
    }
}

std::vector<std::pair<juce::String, juce::Rectangle<float>>> Canvas::cableWords() const
{
    std::vector<std::pair<juce::String, juce::Rectangle<float>>> out;
    for (auto& l : labels) out.push_back ({ l.text, l.area });
    return out;
}

int Canvas::seamNear (juce::Point<float> w, float reach) const
{
    int best = -1;
    for (auto& s : seams)
    {
        if (s.mod || s.cable < 0) continue;
        // (anywhere along the seam, not only at its arrow)
        const auto child = cardOf (host.currentPatch().cables[(size_t) s.cable].toId);
        const auto line = s.below ? juce::Rectangle<float> (child.getX(), child.getY() - 1.0f, child.getWidth(), 1.0f) : juce::Rectangle<float> (child.getX() - 1.0f, child.getY(), 1.0f, child.getHeight());
        const float d = line.getConstrainedPoint (w).getDistanceFrom (w);
        if (d < reach) { reach = d; best = s.cable; }
    }
    return best;
}

// ------------------------------------------------------- the drawn cables
bool Canvas::cableShown (const Cable& c) const
{
    const auto a = views.find (c.fromId), b = views.find (c.toId);
    if (a == views.end() || b == views.end() || hiddenCable (c) || Snap::shownBySnap (snaps, c)) return false;
    if (drag.lifted.has_value() && drag.lifted->sameEnds (c)) return false; // (it hangs on the mouse)
    // Which notes an envelope or LFO follows is seldom a question: shown when
    // the mouse is on either box.
    if (! c.toParam() && hoverBox != c.fromId && hoverBox != c.toId && ! drag.active && Snap::isModulator (b->second->getKind()) && a->second->getKind().noteSource) return false;
    return true;
}

bool Canvas::edgeBlocked (int id, bool right, float y) const
{
    const auto me = cardOf (id);
    for (auto& [other, v] : views)
    {
        if (other == id || ! v->isVisible()) continue;
        const auto r = cardOf (other);
        if (y < r.getY() - 2.0f || y > r.getBottom() + 2.0f) continue;
        const float room = right ? r.getX() - me.getRight() : me.getX() - r.getRight();
        if (room > -10.0f && room < 14.0f) return true;
    }
    return false;
}

// Where a cable meets a card: its port's side, unless another card covers it
// or (for a modulator, in or out) the other side is nearer.
Canvas::CableEnd Canvas::cableEnd (int id, const std::string& port, bool output, juce::Point<float> toward) const
{
    const auto it = views.find (id);
    const bool folded = foldedGroupOf (id) != nullptr;
    if (it == views.end() || folded)
        return { output ? outputPoint (id, port) : inputPoint (id, port), { output ? 1.0f : -1.0f, 0.0f } };
    const auto& v = *it->second;
    const auto at = v.getPosition().toFloat();
    const auto card = cardOf (id);
    const bool knob = port.rfind ("param:", 0) == 0;
    const bool eitherSide = knob || (output && (Snap::isModulator (v.getKind()) || v.getKind().id == "macros"));
    const float y = at.y + (knob ? v.knobCentre (v.getKind().paramIndex (port.substr (6))).y
                                 : output ? v.outputPos (juce::jmax (0, v.getKind().outputIndex (port))).y : v.inputPos (juce::jmax (0, v.getKind().inputIndex (port))).y);
    auto cost = [&] (bool right)
    {
        float c = std::abs (toward.x - (right ? card.getRight() : card.getX()));
        if (edgeBlocked (id, right, y)) c += 50000.0f;
        if (! eitherSide && right != output) c += 20000.0f;
        return c;
    };
    const float l = cost (false), r = cost (true);
    if (eitherSide ? juce::jmin (l, r) >= 50000.0f : (output ? r : l) >= 50000.0f)
    {
        // Cards on both sides: over the top, or under.
        const auto& t = v.getTouching();
        const bool up = ! t.above && (t.below || toward.y < card.getCentreY());
        if (up || ! t.below) return { { output ? card.getRight() - 28.0f : card.getX() + 28.0f, up ? card.getY() : card.getBottom() }, { 0.0f, up ? -1.0f : 1.0f } };
    }
    const bool right = r < l;
    return { { right ? card.getRight() : card.getX(), y }, { right ? 1.0f : -1.0f, 0.0f } };
}

juce::Path Canvas::cablePath (const Cable& c) const
{
    auto centreOf = [this] (int id)
    {
        if (const auto* g = foldedGroupOf (id))
            if (const auto gv = groupViews.find (g->id); gv != groupViews.end()) return gv->second->getBounds().getCentre().toFloat();
        return cardOf (id).getCentre();
    };
    const auto first = c.via.empty() ? centreOf (c.toId) : juce::Point<float> (c.via.front()[0], c.via.front()[1]);
    const auto last = c.via.empty() ? centreOf (c.fromId) : juce::Point<float> (c.via.back()[0], c.via.back()[1]);
    const auto a = cableEnd (c.fromId, c.fromPort, true, first), b = cableEnd (c.toId, c.toPort, false, last);
    // A card in the way: over or under it, so a cable that passes a box by
    // doesn't read as going through it.
    if (c.via.empty() && b.at.x > a.at.x + 40.0f && a.out.x >= 0.0f && b.out.x <= 0.0f)
    {
        const auto straight = juce::Line<float> (a.at, b.at);
        float x0 = 1.0e9f, x1 = -1.0e9f, above = 1.0e9f, below = -1.0e9f;
        std::vector<juce::Rectangle<float>> between;
        for (auto& [id, v] : views)
        {
            if (! v->isVisible() || id == c.fromId || id == c.toId) continue;
            const auto r = cardOf (id);
            if (r.getX() < a.at.x - 4.0f || r.getRight() > b.at.x + 4.0f) continue;
            between.push_back (r);
            const float y0 = straight.getPointAlongLineProportionally ((r.getX() - a.at.x) / (b.at.x - a.at.x)).y, y1 = straight.getPointAlongLineProportionally ((r.getRight() - a.at.x) / (b.at.x - a.at.x)).y;
            if (juce::jmax (y0, y1) < r.getY() || juce::jmin (y0, y1) > r.getBottom()) continue;
            x0 = juce::jmin (x0, r.getX()); x1 = juce::jmax (x1, r.getRight());
            above = juce::jmin (above, r.getY()); below = juce::jmax (below, r.getBottom());
        }
        if (x1 > x0)
        {
            // (cables side by side keep a little apart)
            const float gap = 10.0f + 8.0f * (float) ((c.toId + c.fromId) % 3);
            auto lane = [&] (float y, bool up)
            {
                for (bool again = true; again;)
                {
                    again = false;
                    for (auto& r : between)
                        if (r.getRight() > x0 && r.getX() < x1 && y > r.getY() - 4.0f && y < r.getBottom() + 4.0f) { y = up ? r.getY() - gap : r.getBottom() + gap; again = true; }
                }
                return y;
            };
            const float over = lane (above - gap, true), under = lane (below + gap, false);
            auto farOff = [&] (float y) { return std::abs (y - a.at.y) + std::abs (y - b.at.y); };
            // (an end on a card's top or bottom takes that side)
            const float lean = a.out.y + b.out.y;
            const bool fits = over > 6.0f; // (the world starts at 0)
            const float y = fits && (lean < 0.0f || (lean == 0.0f && farOff (over) <= farOff (under))) ? over : under;
            const float in = juce::jmax (a.at.x + 14.0f, x0 - 6.0f), out = juce::jmin (b.at.x - 14.0f, x1 + 6.0f);
            const float k0 = (in - a.at.x) * 0.55f, k1 = (b.at.x - out) * 0.55f;
            juce::Path p;
            p.startNewSubPath (a.at);
            p.cubicTo (a.at + a.out * juce::jmax (14.0f, k0), { in - k0, y }, { in, y });
            p.lineTo (out, y);
            p.cubicTo ({ out + k1, y }, b.at + b.out * juce::jmax (14.0f, k1), b.at);
            return p;
        }
    }
    // Through its reroute dots, each leg leaving and arriving level (Blueprint).
    std::vector<CableEnd> stops { a };
    for (auto& v : c.via) stops.push_back ({ { v[0], v[1] }, { 1.0f, 0.0f } });
    stops.push_back (b);
    juce::Path p;
    p.startNewSubPath (a.at);
    for (size_t i = 1; i < stops.size(); ++i)
    {
        const auto from = stops[i - 1].at, to = stops[i].at;
        const auto out = stops[i - 1].out, in = i + 1 == stops.size() ? stops[i].out : juce::Point<float> (-1.0f, 0.0f);
        // (facing each other: half the gap each; turned away: a loop's worth)
        const float across = (to.x - from.x) * out.x + (to.y - from.y) * out.y;
        const float bend = across > 0.0f ? juce::jmax (16.0f, across * 0.5f) : juce::jlimit (30.0f, 110.0f, 30.0f + from.getDistanceFrom (to) * 0.15f);
        p.cubicTo (from + out * bend, to + in * bend, to);
    }
    return p;
}

bool Canvas::portsShownOn (const BoxView& box) const
{
    if (BoxView::detailFor (zoom) > 0) return false;
    const int id = box.getId();
    if (id == hoverBox || drag.active) return true;
    // A loose box, and the parts of a split block, show theirs all the time.
    const auto& patch = host.currentPatch();
    for (auto& g : patch.groups)
        if (g.split && std::find (g.members.begin(), g.members.end(), id) != g.members.end()) return true;
    return std::none_of (patch.cables.begin(), patch.cables.end(), [id] (auto& c) { return c.fromId == id || c.toId == id; });
}

// ------------------------------------------------------- the mouse on seams and labels
bool Canvas::pressOverlay (juce::Point<float> w, const juce::MouseEvent& e)
{
    int cable = handleAt (w);
    const bool label = cable >= 0;
    if (cable < 0) cable = badgeAt (w);
    if (cable < 0)
        for (auto& s : seams)
            if (! s.mod && s.at.getDistanceFrom (w) < 9.0f) cable = s.cable;
    if (cable < 0 || cable >= (int) host.currentPatch().cables.size()) return false;
    ++clickStamp;
    clickCable = -1;
    if (e.mods.isAltDown() && ! e.mods.isPopupMenu())
    {
        // Alt+click: cut it (as on a port).
        const auto c = host.currentPatch().cables[(size_t) cable];
        Patch next = patchAsShown();
        next.disconnect (c.fromId, c.fromPort, c.toId, c.toPort);
        host.applyEdit (next, "delete cable");
        refresh();
        return true;
    }
    if (e.mods.isPopupMenu() || ! label) { cableMenu (cable); return true; }
    // A label: up and down is its depth; a click asks what else it could move.
    depthCable = cable;
    depthStart = host.currentPatch().cables[(size_t) cable].depth;
    return true;
}

bool Canvas::overlayPressed (const juce::MouseEvent& e)
{
    const auto here = e.getEventRelativeTo (this);
    return pressOverlay (toWorld (here.position), here);
}
void Canvas::overlayDragged (const juce::MouseEvent& e) { mouseDrag (e.getEventRelativeTo (this)); }
void Canvas::overlayReleased (const juce::MouseEvent& e) { mouseUp (e.getEventRelativeTo (this)); }

void Canvas::showKnobMenu (int fromId, const std::string& fromPort, int toId, std::optional<Cable> lifted)
{
    const auto* v = findView (toId);
    if (v == nullptr) return;
    const auto& k = v->getKind();
    juce::PopupMenu m;
    m.addSectionHeader ("Moves which knob?");
    // The ones on the card first, the rest in a menu of their own.
    const auto shown = v->visibleParams();
    juce::PopupMenu rest;
    for (int p = 0; p < (int) k.params.size(); ++p)
    {
        if (k.params[(size_t) p].kind != ParamKind::Continuous) continue;
        const bool here = std::find (shown.begin(), shown.end(), p) != shown.end();
        (here ? m : rest).addItem (1 + p, k.params[(size_t) p].name);
    }
    if (rest.getNumItems() > 0) m.addSubMenu ("More", rest);
    juce::Component::SafePointer<Canvas> safe (this);
    MenuLook::show (m, menuOptions (this).withMousePosition(), [safe, fromId, fromPort, toId, lifted, kind = &k] (int r)
    {
        if (safe != nullptr && r > 0) safe->plugHeld (lifted, fromId, fromPort, toId, "param:" + kind->params[(size_t) (r - 1)].id);
    });
}

// ------------------------------------------------------- dragging a card
bool Canvas::canJoin (const Patch& p, int parent, int child, bool below) const
{
    const auto a = views.find (parent), b = views.find (child);
    if (a == views.end() || b == views.end() || parent == child || groupOf (parent) != groupOf (child)) return false;
    if (Snap::childOf (snaps, parent, below) != 0) return false; // (something is there)
    const auto& ka = a->second->getKind();
    const auto& kb = b->second->getKind();
    if (below && Snap::isModulator (kb))
    {
        // Under a box with a knob to move, or under another modulator there.
        int owner = parent;
        for (auto it = snaps.find (owner); it != snaps.end() && it->second.mod; it = snaps.find (owner)) owner = it->second.parent;
        const auto o = views.find (owner);
        return o != views.end() && owner != child && ! mainKnob (o->second->getKind()).empty();
    }
    for (auto& c : p.cables)
        if (c.fromId == parent && c.toId == child && ! c.toParam()) return true;
    return portsBetween (ka, kb).first >= 0;
}

Canvas::SnapSpot Canvas::findSnap (int id, juce::Rectangle<float> me, const std::vector<int>& moving) const
{
    constexpr float reach = 26.0f, slide = 60.0f;
    SnapSpot best;
    const auto& patch = host.currentPatch();
    for (auto& [other, v] : views)
    {
        if (! v->isVisible() || std::find (moving.begin(), moving.end(), other) != moving.end()) continue;
        const auto r = cardOf (other);
        const bool head = snaps.count (other) == 0;
        auto offer = [&] (int parent, int child, bool below, float edge, float along)
        {
            const float d = std::abs (edge) + 0.4f * std::abs (along);
            if (std::abs (edge) > reach || std::abs (along) > slide || d >= best.distance || ! canJoin (patch, parent, child, below)) return;
            best = { parent, child, below, d };
        };
        offer (other, id, false, me.getX() - r.getRight(), me.getY() - r.getY());
        offer (other, id, true, me.getY() - r.getBottom(), me.getX() - r.getX());
        if (! head) continue; // (it already hangs on another)
        offer (id, other, false, r.getX() - me.getRight(), me.getY() - r.getY());
        offer (id, other, true, r.getY() - me.getBottom(), me.getX() - r.getX());
    }
    return best;
}

// Snapping connects: the wire is made if there is none, and a box let in at
// the end of a chain takes over the wire that went on from there.
void Canvas::join (Patch& next, const SnapSpot& s) const
{
    auto* child = next.find (s.child);
    auto* parent = next.find (s.parent);
    if (child == nullptr || parent == nullptr) return;
    const auto* ka = findKind (parent->kind);
    const auto* kb = findKind (child->kind);
    child->snapTo = s.parent;
    child->snapBelow = s.below;
    if (s.below && Snap::isModulator (*kb))
    {
        int owner = s.parent;
        bool wired = false;
        for (;;)
        {
            for (auto& c : next.cables) wired = wired || (c.fromId == s.child && c.toId == owner && c.toParam());
            const auto it = snaps.find (owner);
            if (it == snaps.end() || ! it->second.mod) break;
            owner = it->second.parent;
        }
        const auto* o = next.find (owner);
        const auto* ko = o != nullptr ? findKind (o->kind) : nullptr;
        if (! wired && ko != nullptr)
            next.connect (s.child, kb->outputs[(size_t) juce::jmax (0, portOf (kb->outputs, PortType::Mod))].id, owner, "param:" + mainKnob (*ko), ko->id == "vca" ? 1.0f : 0.5f);
        return;
    }
    for (auto& c : next.cables)
        if (c.fromId == s.parent && c.toId == s.child && ! c.toParam()) return;
    const auto [out, in] = portsBetween (*ka, *kb);
    if (out < 0) return;
    const auto& outId = ka->outputs[(size_t) out].id;
    if (ka->outputs[(size_t) out].type == PortType::Audio)
    {
        const int on = portOf (kb->outputs, PortType::Audio);
        const bool endsHere = kb->id != "out" && on >= 0 && std::none_of (next.cables.begin(), next.cables.end(), [&] (auto& c) { return c.fromId == s.child && ! c.toParam(); });
        if (endsHere)
            for (auto& c : next.cables)
                if (c.fromId == s.parent && c.fromPort == outId && ! c.toParam()) { c.fromId = s.child; c.fromPort = kb->outputs[(size_t) on].id; }
    }
    next.connect (s.parent, outId, s.child, kb->inputs[(size_t) in].id);
}

void Canvas::boxDragStarted (int id)
{
    boxDrag = {};
    boxDrag.ids = Snap::withFollowers (snaps, id);
    for (int b : boxDrag.ids)
        if (auto* v = findView (b)) { boxDrag.from[b] = v->getPosition(); v->toFront (false); }
    if (auto* v = findView (id)) v->toFront (false);
}

void Canvas::boxDragged (int id, juce::Point<float> to)
{
    if (boxDrag.from.count (id) == 0) return;
    boxDrag.moved = true;
    auto by = to.toInt() - boxDrag.from[id];
    for (auto& [b, at] : boxDrag.from) // (none of them leaves the world)
        if (auto* v = findView (b))
        {
            by.x = juce::jlimit (-at.x, juce::jmax (-at.x, (int) worldEdge - v->getWidth() - at.x), by.x);
            by.y = juce::jlimit (-at.y, juce::jmax (-at.y, (int) worldEdge - v->getHeight() - at.y), by.y);
        }
    for (auto& [b, at] : boxDrag.from)
        if (auto* v = findView (b)) v->setTopLeftPosition (at + by);
    boxDrag.spot = findSnap (id, cardOf (id), boxDrag.ids);
    updateOverlay();
    getWorld().repaint();
}

void Canvas::boxDropped (int id)
{
    const bool moved = boxDrag.moved;
    auto* v = findView (id);
    boxDrag = {};
    if (moved && v != nullptr) moveBox (id, v->getPosition().toFloat());
}

// Puts a loose box into a sound cable: from > box > to, snapped where the two
// were snapped, else at the source's side if that is free.
int Canvas::insertOnCable (Patch& next, int id, int cable) const
{
    const auto* m = next.find (id);
    const auto* kind = m != nullptr ? findKind (m->kind) : nullptr;
    if (kind == nullptr || cable < 0 || cable >= (int) next.cables.size()) return 0;
    const auto c = next.cables[(size_t) cable];
    const auto* from = next.find (c.fromId);
    const auto* fk = from != nullptr ? findKind (from->kind) : nullptr;
    const int in = portOf (kind->inputs, PortType::Audio), out = portOf (kind->outputs, PortType::Audio);
    if (fk == nullptr || in < 0 || out < 0 || c.toParam() || c.fromId == id || c.toId == id) return 0;
    if (fk->outputs[(size_t) juce::jmax (0, fk->outputIndex (c.fromPort))].type != PortType::Audio) return 0;
    const auto links = Snap::links (next);
    const bool snapped = Snap::shownBySnap (links, c);
    next.cables.erase (next.cables.begin() + cable);
    next.connect (c.fromId, c.fromPort, id, kind->inputs[(size_t) in].id, c.depth, c.reduce);
    for (auto& made : next.cables)
        if (made.fromId == c.fromId && made.toId == id && ! made.toParam()) made.tools = c.tools;
    next.connect (id, kind->outputs[(size_t) out].id, c.toId, c.toPort);
    auto* box = next.find (id);
    const bool down = isEffect (*fk) && isEffect (*kind);
    if (snapped)
    {
        auto* after = next.find (c.toId);
        const auto* ak = findKind (after->kind);
        box->snapTo = c.fromId;
        box->snapBelow = links.at (c.toId).below;
        after->snapTo = id;
        after->snapBelow = box->snapBelow || (isEffect (*kind) && ak != nullptr && (isEffect (*ak) || ak->id == "out"));
    }
    else if (const bool below = down && Snap::childOf (links, c.fromId, true) == 0; below || Snap::childOf (links, c.fromId, false) == 0)
    {
        box->snapTo = c.fromId;
        box->snapBelow = below;
    }
    return id;
}

void Canvas::moveBox (int id, juce::Point<float> to)
{
    Patch next = patchAsShown();
    auto* m = next.find (id);
    auto* v = findView (id);
    if (m == nullptr || v == nullptr) return;
    m->x = juce::jlimit (0.0f, worldEdge - (float) v->getWidth(), to.x);
    m->y = juce::jlimit (0.0f, worldEdge - (float) v->getHeight(), to.y);
    m->snapTo = 0;
    m->snapBelow = false;

    // Dropped on a sound cable, or where two snapped boxes meet, a box with no
    // cables yet goes in between (drop-on-cable insert).
    const auto moving = Snap::withFollowers (snaps, id);
    const auto card = v->cardArea() + juce::Point<float> (m->x, m->y);
    const bool loose = std::none_of (next.cables.begin(), next.cables.end(), [id] (auto& c) { return c.fromId == id || c.toId == id; });
    bool placed = false;
    if (loose)
    {
        int cable = seamNear (card.getCentre(), 44.0f);
        if (cable < 0) cable = seamNear (card.getTopLeft() + juce::Point<float> (0.0f, 16.0f), 24.0f);
        if (cable < 0) cable = cableAt (card.getCentre(), 28.0f);
        placed = cable >= 0 && insertOnCable (next, id, cable) != 0;
    }
    if (! placed)
        if (const auto spot = findSnap (id, card, moving); spot.parent != 0)
        {
            // (it takes the place of the other's corner when the other hangs on it)
            if (spot.parent == id)
            {
                const auto other = cardOf (spot.child);
                m->x = juce::jmax (0.0f, (spot.below ? other.getX() : other.getX() - card.getWidth() - Snap::seam) - (float) BoxView::side);
                m->y = juce::jmax (0.0f, spot.below ? other.getY() - card.getHeight() - Snap::seam : other.getY());
            }
            join (next, spot);
        }
    host.applyEdit (next, "move");
    refresh();
}

bool Canvas::isSnapped (int id) const { return snaps.count (id) != 0; }

void Canvas::pullApart (int id)
{
    Patch next = patchAsShown();
    auto* m = next.find (id);
    if (m == nullptr || snaps.count (id) == 0) return;
    const bool below = snaps.at (id).below;
    m->snapTo = 0;
    m->x += below ? 0.0f : 50.0f;
    m->y += below ? 40.0f : 0.0f;
    host.applyEdit (next, "pull apart");
    refresh();
}

void Canvas::duplicateBox (int id)
{
    Patch next = patchAsShown();
    const auto* s = next.find (id);
    if (s == nullptr) return;
    ModuleState dup = *s; // all of it: params, per-note, data (file, code), label
    dup.x += 40.0f;
    dup.y += 40.0f;
    dup.snapTo = 0;
    dup.id = next.add (dup.kind, dup.x, dup.y);
    *next.find (dup.id) = dup;
    host.applyEdit (next, "duplicate");
    refresh();
}

void Canvas::swapKind (int id, const std::string& kindId)
{
    Patch next = patchAsShown();
    auto* m = next.find (id);
    const auto* was = m != nullptr ? findKind (m->kind) : nullptr;
    const auto* now = findKind (kindId);
    if (was == nullptr || now == nullptr || was == now) return;
    m->kind = kindId;
    m->data.clear();
    if (! now->canSwitch()) m->perNote = now->defaultPerNote();
    // Knobs both kinds have keep their place (LEVEL, PAN, SEMI).
    std::map<std::string, float> kept;
    for (auto& [pid, v] : m->params)
        if (const int p = now->paramIndex (pid); p >= 0) kept[pid] = juce::jlimit (now->params[(size_t) p].min, now->params[(size_t) p].max, v);
    m->params = std::move (kept);
    std::vector<Cable> cables;
    for (auto c : next.cables)
    {
        bool fits = true;
        auto port = [&fits] (const std::vector<PortDef>& before, const std::vector<PortDef>& after, std::string& name)
        {
            if (std::any_of (after.begin(), after.end(), [&name] (auto& p) { return p.id == name; })) return;
            const auto old = std::find_if (before.begin(), before.end(), [&name] (auto& p) { return p.id == name; });
            const int same = old != before.end() ? portOf (after, old->type) : -1;
            fits = same >= 0;
            if (fits) name = after[(size_t) same].id;
        };
        if (c.fromId == id) port (was->outputs, now->outputs, c.fromPort);
        if (c.toId == id && ! c.toParam()) port (was->inputs, now->inputs, c.toPort);
        if (c.toId == id && c.toParam()) fits = fits && now->paramIndex (c.paramId()) >= 0;
        if (fits) cables.push_back (std::move (c));
    }
    next.cables = std::move (cables);
    host.applyEdit (next, "change to " + juce::String (now->name));
    refresh();
}

void Canvas::addAtEnd (const std::string& kindId)
{
    const auto at = addSlot != nullptr ? addSlot->getPosition().toFloat() + juce::Point<float> (0.0f, 6.0f) : juce::Point<float> (200.0f, 200.0f);
    Patch next = patchAsShown();
    int outBox = 0;
    for (auto& m : next.modules) if (m.kind == "out" && outBox == 0) outBox = m.id;
    const int id = next.add (kindId, juce::jlimit (0.0f, worldEdge - 500.0f, at.x - (float) BoxView::side), juce::jlimit (0.0f, worldEdge - 400.0f, at.y));
    next.find (id)->snapTo = 0;
    // Into the one sound cable that ends in Out.
    std::vector<int> into;
    for (size_t i = 0; i < next.cables.size(); ++i)
        if (next.cables[i].toId == outBox && ! next.cables[i].toParam()) into.push_back ((int) i);
    if (into.size() == 1) insertOnCable (next, id, into.front());
    if (! host.applyEdit (next, "add " + juce::String (kindId))) return;
    refresh();
    boxSelected (id);
}

void Canvas::forgetLooks()
{
    for (auto& [id, v] : views) v->hideUnused();
}
} // namespace ilm
