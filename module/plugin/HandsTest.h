// ilanaModuleUiTest: what the mouse does to a group's tab and to a plugged
// port (bug hunt 5, 2026-12-25). Real mouse events on the real components.
#pragma once

#include "BoxView.h"
#include "GroupView.h"
#include "ModuleEditor.h"

#include <functional>

namespace ilm
{
inline juce::MouseEvent handEvent (juce::Component& on, juce::Component& world, juce::Point<float> at, juce::Point<float> downAt,
                                   juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
{
    const auto local = on.getLocalPoint (&world, at), localDown = on.getLocalPoint (&world, downAt);
    return { juce::Desktop::getInstance().getMainMouseSource(), local, mods, juce::MouseInputSource::defaultPressure,
             juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
             juce::MouseInputSource::defaultTiltY, &on, &on, juce::Time::getCurrentTime(), localDown, juce::Time::getCurrentTime(), 1, at != downAt };
}

inline void testHands (const std::function<void (bool, const std::string&)>& check)
{
    ModuleProcessor proc;
    proc.setPlayConfigDetails (0, 2, 48000.0, 512);
    proc.prepareToPlay (48000.0, 512);
    std::unique_ptr<ModuleEditor> ed (dynamic_cast<ModuleEditor*> (proc.createEditor()));
    ed->setSize (1060, 720);
    auto& canvas = ed->getCanvas();
    auto& world = canvas.getWorld();
    auto view = [&] (int id) -> BoxView*
    {
        for (auto* c : world.getChildren())
            if (auto* v = dynamic_cast<BoxView*> (c); v != nullptr && v->getId() == id) return v;
        return nullptr;
    };
    auto groupView = [&]() -> GroupView*
    {
        for (auto* c : world.getChildren())
            if (auto* v = dynamic_cast<GroupView*> (c)) return v;
        return nullptr;
    };
    auto places = [&]
    {
        std::map<int, juce::Point<int>> at;
        for (auto& m : proc.getPatch().modules) at[m.id] = view (m.id)->getPosition();
        return at;
    };
    auto movedBy = [&] (const std::map<int, juce::Point<int>>& from, const std::vector<int>& ids, juce::Point<int> by)
    {
        std::string wrong;
        for (int id : ids)
            if (const auto d = view (id)->getPosition() - from.at (id) - by; std::abs (d.x) > 1 || std::abs (d.y) > 1)
                wrong += " " + view (id)->getKind().id + " off by " + d.toString().toStdString();
        return wrong;
    };
    // The Init patch: boxes snapped together. Every box in one group, then only
    // one box that hangs on another.
    std::vector<int> all;
    for (auto& m : proc.getPatch().modules) all.push_back (m.id);
    int hanging = 0;
    for (auto& [id, l] : canvas.getSnaps()) hanging = id;
    check (hanging != 0, "HANDS: the Init patch has snapped boxes");
    for (const bool whole : { true, false })
    {
        const auto who = std::string (whole ? "a group of every box" : "a group of one snapped box");
        const int group = canvas.groupBoxes (whole ? all : std::vector<int> { hanging }, "Hands");
        const auto before = places();
        const auto saved = proc.getPatch().toJson();
        auto* gv = groupView();
        const auto frame = gv->getBounds();
        const auto down = gv->getPosition().toFloat() + juce::Point<float> (30.0f, 10.0f);
        const juce::Point<int> by (230, 340);
        std::vector<int> moving = all;
        if (! whole)
        {
            int root = hanging;
            while (canvas.getSnaps().count (root) != 0) root = canvas.getSnaps().at (root).parent;
            moving = Snap::withFollowers (canvas.getSnaps(), root);
        }
        gv->mouseDown (handEvent (*gv, world, down, down));
        std::string wrong;
        for (int step = 1; step <= 10; ++step)
        {
            const auto part = by * step / 10;
            gv->mouseDrag (handEvent (*gv, world, down + part.toFloat(), down));
            wrong = movedBy (before, moving, part);
            if (gv->getBounds() != frame + part) wrong += " frame " + gv->getBounds().toString().toStdString() + " not " + (frame + part).toString().toStdString();
            if (! wrong.empty()) break;
        }
        check (wrong.empty(), "HANDS: " + who + " follows the mouse" + wrong);
        gv->mouseUp (handEvent (*gv, world, down + by.toFloat(), down));
        wrong = movedBy (before, moving, by);
        check (wrong.empty(), "HANDS: " + who + " stays where it was let go" + wrong);
        ed->undo();
        check (proc.getPatch().toJson() == saved && movedBy (before, all, {}).empty(), "HANDS: moving " + who + " is one undo step");
        // Folded, the card stands where the boxes were.
        auto corner = view (all.front())->getPosition();
        for (int id : whole ? all : std::vector<int> { hanging })
        {
            const auto p = view (id)->getPosition();
            corner = id == (whole ? all.front() : hanging) ? p : juce::Point<int> (juce::jmin (corner.x, p.x), juce::jmin (corner.y, p.y));
        }
        canvas.setFolded (group, true);
        const auto off = groupView()->getPosition() - corner;
        check (std::abs (off.x) <= 1 && std::abs (off.y) <= 1, "HANDS: " + who + " folds where it stands (" + off.toString().toStdString() + ")");
        ed->undo();
        ed->undo();
        check (proc.getPatch().groups.empty(), "HANDS: and undo opens it and takes it apart");
    }

    // A plugged input: a click leaves its cable as it is, a drag takes the cable along with its settings.
    const int lfo = canvas.addBox ("lfo", { 200.0f, 2400.0f }), delay = canvas.addBox ("fx_delay", { 700.0f, 2400.0f }), chorus = canvas.addBox ("fx_chorus", { 1200.0f, 2400.0f });
    int source = 0;
    for (auto& m : proc.getPatch().modules) if (m.kind == "wavetable") source = m.id;
    check (source != 0 && canvas.connect (source, "out", delay, "in"), "HANDS: an oscillator into a delay");
    auto patch = proc.getPatch();
    auto cableInto = [] (const Patch& p, int to) -> const Cable*
    {
        const Cable* found = nullptr;
        for (auto& c : p.cables) if (c.toId == to) found = &c;
        return found;
    };
    for (auto& c : patch.cables)
        if (c.toId == delay) { c.depth = 0.3f; c.reduce = Reduce::Average; c.tools.polarity = CableTools::invert; }
    ed->applyEdit (patch, "shape");
    canvas.refresh();
    const auto shaped = proc.getPatch().toJson();
    auto portAt = [&] (int id) { return view (id)->getPosition().toFloat() + view (id)->inputPos (0); };
    auto press = [&] (int id) { canvas.portPressed (*view (id), 0, false, handEvent (*view (id), world, portAt (id), portAt (id))); };
    press (delay);
    canvas.portReleased (handEvent (*view (delay), world, portAt (delay), portAt (delay)));
    check (proc.getPatch().toJson() == shaped, "HANDS: a click on a plugged port changes nothing");
    const auto from = portAt (delay), to = portAt (chorus);
    press (delay);
    canvas.portDragged (handEvent (*view (delay), world, to, from));
    canvas.portReleased (handEvent (*view (delay), world, to, from));
    const auto* moved = cableInto (proc.getPatch(), chorus);
    check (moved != nullptr && cableInto (proc.getPatch(), delay) == nullptr && std::abs (moved->depth - 0.3f) < 1.0e-5f && moved->reduce == Reduce::Average && moved->tools.polarity == CableTools::invert,
           "HANDS: a cable dragged to another port keeps its depth and tools");
    ed->undo();
    check (proc.getPatch().toJson() == shaped, "HANDS: and that is one undo step");

    // Two cables from one output onto two knobs of a box: one moved onto the other's knob joins it.
    canvas.connect (lfo, "out", delay, "param:fx_delay_mix");
    canvas.connect (lfo, "out", delay, "param:fx_delay_feedback");
    int index = -1;
    for (size_t i = 0; i < proc.getPatch().cables.size(); ++i) if (proc.getPatch().cables[i].toPort == "param:fx_delay_feedback") index = (int) i;
    check (index >= 0, "HANDS: an LFO on two knobs");
    canvas.moveCableTo (index, "fx_delay_mix");
    int same = 0;
    for (auto& c : proc.getPatch().cables) same += c.fromId == lfo && c.toId == delay ? 1 : 0;
    check (same == 1, "HANDS: moved onto the same knob, two cables become one (" + std::to_string (same) + ")");
    proc.editorBeingDeleted (ed.get());
}
} // namespace ilm
