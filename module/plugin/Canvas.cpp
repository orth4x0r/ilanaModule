#include "Canvas.h"
#include "BoxView.h"

#include "gui/IlanaLookAndFeel.h"

#include <algorithm>
#include <cmath>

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
struct Canvas::World : public juce::Component
{
    explicit World (Canvas& c) : canvas (c)
    {
        setInterceptsMouseClicks (false, true);
        setSize (worldSize, worldSize);
    }
    // (Modulation cables land on their box's mod ports, so every cable runs
    // under the boxes now.)
    void paint (juce::Graphics& g) override { paintCables (g, false); paintCables (g, true); }
    void paintOverChildren (juce::Graphics& g) override
    {
        if (canvas.drag.active)
        {
            juce::Point<float> a, b;
            if (canvas.drag.fromOutput)
            {
                a = canvas.outputPoint (canvas.drag.boxId, canvas.findView (canvas.drag.boxId)->getKind().outputs[(size_t) canvas.drag.port].id);
                b = canvas.drag.end;
            }
            else
            {
                a = canvas.drag.end;
                b = canvas.inputPoint (canvas.drag.boxId, canvas.findView (canvas.drag.boxId)->getKind().inputs[(size_t) canvas.drag.port].id);
            }
            juce::Path p;
            const float dx = juce::jmax (40.0f, std::abs (b.x - a.x) * 0.5f);
            p.startNewSubPath (a);
            p.cubicTo (a.translated (dx, 0.0f), b.translated (-dx, 0.0f), b);
            g.setColour (accent().withAlpha (0.9f));
            g.strokePath (p, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }
    void paintCables (juce::Graphics& g, bool modLayer)
    {
        const auto& patch = canvas.host.currentPatch();
        for (size_t i = 0; i < patch.cables.size(); ++i)
        {
            const auto& c = patch.cables[i];
            if (c.toParam() != modLayer) continue;
            auto* from = canvas.findView (c.fromId);
            if (from == nullptr || canvas.findView (c.toId) == nullptr) continue;
            const auto path = canvas.cablePath (c);
            const auto type = outType (patch, c.fromId, c.fromPort);
            const auto colour = type == PortType::Notes ? notesColour : from->colour();
            const bool strands = canvas.runsPerNote (c.fromId) && type != PortType::Mod && ! c.toParam();
            if (c.toParam())
            {
                juce::Path dashed;
                const float dashes[] { 5.0f, 4.0f };
                juce::PathStrokeType (1.8f).createDashedStroke (dashed, path, dashes, 2);
                g.setColour (colour.withAlpha (0.85f));
                g.fillPath (dashed);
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
                    g.setColour (colour.withAlpha (0.75f));
                    g.strokePath (path, juce::PathStrokeType (1.3f), juce::AffineTransform::translation (0.0f, off));
                }
            }
            else
            {
                g.setColour (colour.withAlpha (0.25f));
                g.strokePath (path, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (colour);
                g.strokePath (path, juce::PathStrokeType (type == PortType::Notes ? 2.0f : 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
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
    views.clear();
}

juce::Component& Canvas::getWorld() { return *world; }

void Canvas::refresh()
{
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
    world->repaint();
}

void Canvas::updateTransform()
{
    world->setTransform (juce::AffineTransform::scale (zoom).translated (pan.x, pan.y));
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

void Canvas::fitAll()
{
    if (views.empty()) return;
    juce::Rectangle<int> all;
    bool first = true;
    for (auto& [id, v] : views)
    {
        all = first ? v->getBounds() : all.getUnion (v->getBounds());
        first = false;
    }
    const auto area = getLocalBounds().reduced (24).toFloat();
    zoom = juce::jlimit (minZoom, 1.0f, juce::jmin (area.getWidth() / (float) all.getWidth(), area.getHeight() / (float) all.getHeight()));
    pan = area.getCentre() - all.toFloat().getCentre() * zoom;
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
        if (auto* v = dynamic_cast<BoxView*> (world->getChildComponent (i)))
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
    const auto it = views.find (id);
    if (it == views.end()) return {};
    const int i = it->second->getKind().outputIndex (port);
    return it->second->getPosition().toFloat() + it->second->outputPos (juce::jmax (0, i));
}

juce::Point<float> Canvas::inputPoint (int id, const std::string& port) const
{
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
    juce::Path p;
    const float dx = juce::jmax (40.0f, std::abs (b.x - a.x) * 0.5f);
    p.startNewSubPath (a);
    p.cubicTo (a.translated (dx, 0.0f), b.translated (-dx, 0.0f), b);
    return p;
}

int Canvas::cableAt (juce::Point<float> w, float tolerance) const
{
    const auto& patch = host.currentPatch();
    for (int i = (int) patch.cables.size(); --i >= 0;)
    {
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
        if (! c.toParam()) continue;
        const auto path = cablePath (c);
        if (path.getPointAlongPath (path.getLength() * 0.5f).getDistanceFrom (w) < 10.0f) return i;
    }
    return -1;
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
    if (const int h = handleAt (w); h >= 0)
    {
        depthCable = h;
        depthStart = host.currentPatch().cables[(size_t) h].depth;
        if (e.getNumberOfClicks() > 1)
        {
            Patch next = host.currentPatch();
            next.cables[(size_t) h].depth = 0.5f;
            host.applyEdit (next, "depth");
            depthCable = -1;
            world->repaint();
        }
        return;
    }
    if (e.getNumberOfClicks() > 1) { showLibrary (w); return; }
    boxSelected (0);
    panning = true;
    panStart = pan;
}

void Canvas::mouseDrag (const juce::MouseEvent& e)
{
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
    if (panning)
    {
        pan = panStart + e.getOffsetFromDragStart().toFloat();
        updateTransform();
    }
}

void Canvas::mouseUp (const juce::MouseEvent&)
{
    if (depthCable >= 0) host.knobGestureEnded();
    depthCable = -1;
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
    return false;
}

void Canvas::boxSelected (int id)
{
    if (selected == id) return;
    selected = id;
    for (auto& [i, v] : views) v->repaint();
}

int Canvas::addBox (const std::string& kind, juce::Point<float> at)
{
    Patch next = host.currentPatch();
    const int id = next.add (kind, juce::jmax (0.0f, at.x - (float) BoxView::side), juce::jmax (0.0f, at.y - 16.0f));
    if (! host.applyEdit (next, "add " + juce::String (kind))) return 0;
    refresh();
    boxSelected (id);
    return id;
}

void Canvas::removeBox (int id)
{
    Patch next = host.currentPatch();
    next.remove (id);
    if (selected == id) selected = 0;
    host.applyEdit (next, "delete");
    refresh();
}

void Canvas::togglePerNote (int id)
{
    Patch next = host.currentPatch();
    if (auto* m = next.find (id)) m->perNote = ! m->perNote;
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
    m->x = juce::jmax (0.0f, to.x);
    m->y = juce::jmax (0.0f, to.y);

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
                                if (other.id != id && other.x > src->x + 1.0f) other.x += shift;
                    }
                }
            }
        }
    host.applyEdit (next, "move");
    refresh();
}

void Canvas::showLibrary (juce::Point<float> worldAt, std::function<void (const std::string&)> picked)
{
    juce::PopupMenu menu;
    std::vector<std::string> ids;
    std::vector<std::string> categories;
    for (auto& k : catalog())
        if (std::find (categories.begin(), categories.end(), k.category) == categories.end()) categories.push_back (k.category);
    for (auto& cat : categories)
    {
        menu.addSectionHeader (juce::String (cat).toUpperCase());
        std::vector<std::string> groups;
        for (auto& k : catalog())
            if (k.category == cat)
            {
                if (! k.group.empty())
                {
                    if (std::find (groups.begin(), groups.end(), k.group) == groups.end()) groups.push_back (k.group);
                    continue;
                }
                ids.push_back (k.id);
                menu.addItem ((int) ids.size(), k.name);
            }
        // Grouped kinds (the effects by job, as ilanaSynth's FX library) in submenus.
        for (auto& group : groups)
        {
            juce::PopupMenu sub;
            for (auto& k : catalog())
                if (k.category == cat && k.group == group)
                {
                    ids.push_back (k.id);
                    sub.addItem ((int) ids.size(), k.name);
                }
            menu.addSubMenu (group, sub);
        }
    }
    juce::Component::SafePointer<Canvas> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                        [safe, ids, worldAt, picked] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        const auto& kind = ids[(size_t) r - 1];
        if (picked) picked (kind);
        else safe->addBox (kind, worldAt);
    });
}

void Canvas::cableMenu (int index)
{
    const auto& patch = host.currentPatch();
    if (index < 0 || index >= (int) patch.cables.size()) return;
    const auto c = patch.cables[(size_t) index];
    juce::PopupMenu m;
    m.addItem (1, "Delete cable");
    if (runsPerNote (c.fromId) && outType (patch, c.fromId, c.fromPort) != PortType::Notes)
    {
        m.addSectionHeader ("INTO ONCE, FROM PER NOTE");
        m.addItem (10, "Newest note", true, c.reduce == Reduce::Newest);
        m.addItem (11, "Loudest note", true, c.reduce == Reduce::Loudest);
        m.addItem (12, "Average of notes", true, c.reduce == Reduce::Average);
    }
    juce::Component::SafePointer<Canvas> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [safe, c] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        Patch next = safe->host.currentPatch();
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
    world->repaint();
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
                    if ((in.type == PortType::Notes) == (type == PortType::Notes))
                    {
                        connect (fromId, fromPort, id, in.id);
                        return;
                    }
                if (type != PortType::Notes && ! k->params.empty())
                    connect (fromId, fromPort, id, "param:" + k->params[0].id);
            });
            return;
        }
        const auto local = w - target->getPosition().toFloat();
        if (const int in = target->inputAt (local); in >= 0)
            connect (drag.boxId, out.id, target->getId(), target->getKind().inputs[(size_t) in].id);
        else if (const int mp = target->modPortAt (local); mp >= 0 && out.type != PortType::Notes)
            connect (drag.boxId, out.id, target->getId(), "param:" + target->getKind().params[(size_t) mp].id);
        else if (const int knob = target->knobAt (local); knob >= 0 && out.type != PortType::Notes)
            connect (drag.boxId, out.id, target->getId(), "param:" + target->getKind().params[(size_t) knob].id);
        return;
    }

    if (target == nullptr) return;
    const auto local = w - target->getPosition().toFloat();
    if (const int o = target->outputAt (local); o >= 0)
        connect (target->getId(), target->getKind().outputs[(size_t) o].id, drag.boxId, source->getKind().inputs[(size_t) drag.port].id);
}
} // namespace ilm
