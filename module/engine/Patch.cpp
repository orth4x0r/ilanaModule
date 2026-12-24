#include "Patch.h"

#include <cmath>
#include <limits>
#include "Catalog.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <map>
#include <set>

namespace ilm
{
const std::vector<std::string>& CableTools::polarityNames()
{
    static const std::vector<std::string> n { "Normal", "Invert", "To unipolar (0..1)", "To bipolar (-1..1)", "Rectify (|x|)" };
    return n;
}

const std::vector<std::string>& CableTools::quantizeNames()
{
    static const std::vector<std::string> n { "Off", "Semitones", "2 steps", "3 steps", "4 steps", "8 steps", "16 steps" };
    return n;
}

float CableTools::quantizeStep() const
{
    static const float steps[] { 0.0f, 1.0f / 60.0f, 0.5f, 1.0f / 3.0f, 0.25f, 0.125f, 0.0625f };
    return quantize >= 0 && quantize < 7 ? steps[quantize] : 0.0f;
}

std::string CableTools::badge() const
{
    std::string b;
    auto add = [&b] (const std::string& s) { if (! b.empty()) b += " "; b += s; };
    static const char* pol[] { "", "INV", "UNI", "BI", "ABS" };
    if (polarity > 0 && polarity < 5) add (pol[polarity]);
    if (curve != 0.0f) add (curve > 0.0f ? "EXP" : "LOG");
    if (quantize == 1) add ("SEMI");
    else if (quantize > 1) add ("Q" + quantizeNames()[(size_t) quantize].substr (0, quantizeNames()[(size_t) quantize].find (' ')));
    if (slewMs > 0.0f) add ("SLEW " + std::to_string ((int) std::lround (slewMs)) + "ms");
    if (delayMs > 0.0f) add ("DLY " + std::to_string ((int) std::lround (delayMs)) + "ms");
    return b;
}

int Patch::add (const std::string& kind, float x, float y)
{
    ModuleState m;
    m.id = nextId++;
    m.kind = kind;
    if (const auto* k = findKind (kind)) m.perNote = k->defaultPerNote();
    m.x = x; m.y = y;
    modules.push_back (m);
    return m.id;
}

ModuleState* Patch::find (int id)
{
    for (auto& m : modules)
        if (m.id == id) return &m;
    return nullptr;
}

const ModuleState* Patch::find (int id) const
{
    for (auto& m : modules)
        if (m.id == id) return &m;
    return nullptr;
}

void Patch::remove (int id)
{
    modules.erase (std::remove_if (modules.begin(), modules.end(), [id] (auto& m) { return m.id == id; }), modules.end());
    cables.erase (std::remove_if (cables.begin(), cables.end(),
                                  [id] (auto& c) { return c.fromId == id || c.toId == id; }), cables.end());
    for (auto& g : groups)
        g.members.erase (std::remove (g.members.begin(), g.members.end(), id), g.members.end());
    groups.erase (std::remove_if (groups.begin(), groups.end(), [] (auto& g) { return g.members.empty(); }), groups.end());
    for (auto& m : modules)
        if (m.snapTo == id) m.snapTo = 0;
    for (auto& sc : scenes) sc.params.erase (id);
    hostSlots.erase (std::remove_if (hostSlots.begin(), hostSlots.end(), [id] (auto& h) { return h.box == id; }), hostSlots.end());
    // A lock is "<id>.<knob>" or "<id>.*": drop the removed box's.
    const auto prefix = std::to_string (id) + ".";
    mutate.locks.erase (std::remove_if (mutate.locks.begin(), mutate.locks.end(),
                                        [&] (auto& l) { return l.compare (0, prefix.size(), prefix) == 0; }), mutate.locks.end());
}

Patch Patch::extractGroup (int groupId) const
{
    Patch part;
    const BoxGroup* group = nullptr;
    for (auto& g : groups)
        if (g.id == groupId) group = &g;
    if (group == nullptr) return part;
    part.name = group->name;
    for (int id : group->members)
        if (const auto* m = find (id)) part.modules.push_back (*m);
    auto inside = [group] (int id) { return std::find (group->members.begin(), group->members.end(), id) != group->members.end(); };
    for (auto& c : cables)
        if (inside (c.fromId) && inside (c.toId)) part.cables.push_back (c);
    part.groups.push_back (*group);
    for (auto& m : part.modules) part.nextId = std::max (part.nextId, m.id + 1);
    part.nextId = std::max (part.nextId, group->id + 1);
    return part;
}

int Patch::insert (const Patch& part, float x, float y)
{
    if (part.modules.empty()) return 0;
    float left = part.modules.front().x, top = part.modules.front().y;
    for (auto& m : part.modules) { left = std::min (left, m.x); top = std::min (top, m.y); }
    std::map<int, int> newId;
    for (auto m : part.modules)
    {
        newId[m.id] = nextId;
        m.id = nextId++;
        m.x += x - left;
        m.y += y - top;
        modules.push_back (std::move (m));
    }
    for (auto& [was, now] : newId) // (snapped to a box that came along: to its copy)
        if (auto* m = find (now); m->snapTo > 0)
        {
            const auto it = newId.find (m->snapTo);
            m->snapTo = it != newId.end() ? it->second : 0;
        }
    for (auto c : part.cables)
    {
        if (newId.count (c.fromId) == 0 || newId.count (c.toId) == 0) continue;
        c.fromId = newId[c.fromId];
        c.toId = newId[c.toId];
        for (auto& v : c.via) { v[0] += x - left; v[1] += y - top; }
        cables.push_back (std::move (c));
    }
    int firstGroup = 0;
    for (auto g : part.groups)
    {
        int gid = nextId++;
        for (auto& other : groups) gid = std::max (gid, other.id + 1);
        nextId = std::max (nextId, gid + 1);
        g.id = gid;
        std::vector<int> members;
        for (int id : g.members)
            if (newId.count (id) != 0) members.push_back (newId[id]);
        g.members = std::move (members);
        g.x += x - left;
        g.y += y - top;
        if (g.members.empty()) continue;
        if (firstGroup == 0) firstGroup = g.id;
        groups.push_back (std::move (g));
    }
    return firstGroup;
}

bool Patch::connect (int fromId, const std::string& fromPort, int toId, const std::string& toPort, float depth, Reduce reduce)
{
    if (find (fromId) == nullptr || find (toId) == nullptr) return false;
    Cable c { fromId, fromPort, toId, toPort, depth, reduce };
    for (auto& existing : cables)
        if (existing.sameEnds (c)) { existing.depth = depth; existing.reduce = reduce; return true; }
    cables.push_back (c);
    return true;
}

void Patch::disconnect (int fromId, const std::string& fromPort, int toId, const std::string& toPort)
{
    const Cable probe { fromId, fromPort, toId, toPort };
    cables.erase (std::remove_if (cables.begin(), cables.end(), [&] (auto& c) { return c.sameEnds (probe); }), cables.end());
}

void Patch::set (int id, const std::string& param, float value)
{
    if (auto* m = find (id)) m->params[param] = value;
}

namespace
{
const char* reduceName (Reduce r)
{
    switch (r)
    {
        case Reduce::Newest:  return "newest";
        case Reduce::Loudest: return "loudest";
        case Reduce::Average: return "average";
    }
    return "newest";
}

Reduce reduceFrom (const juce::String& s)
{
    if (s == "loudest") return Reduce::Loudest;
    if (s == "average") return Reduce::Average;
    return Reduce::Newest;
}
} // namespace

std::string Patch::toJson() const
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", formatVersion);
    root->setProperty ("name", juce::String (name));
    root->setProperty ("next_id", nextId);

    juce::Array<juce::var> mods;
    for (auto& m : modules)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", m.id);
        o->setProperty ("kind", juce::String (m.kind));
        o->setProperty ("run", m.perNote ? "per_note" : "once");
        o->setProperty ("x", m.x);
        o->setProperty ("y", m.y);
        if (! m.label.empty()) o->setProperty ("label", juce::String (m.label));
        if (! m.data.empty()) o->setProperty ("data", juce::String (m.data));
        if (m.snapTo != ModuleState::undecided)
        {
            o->setProperty ("snap_to", m.snapTo);
            if (m.snapTo > 0) o->setProperty ("snap_side", m.snapBelow ? "below" : "right");
        }
        auto* p = new juce::DynamicObject();
        for (auto& [k, v] : m.params) p->setProperty (juce::Identifier (k), v);
        o->setProperty ("params", juce::var (p));
        mods.add (juce::var (o));
    }
    root->setProperty ("modules", mods);

    juce::Array<juce::var> cs;
    for (auto& c : cables)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("from", c.fromId);
        o->setProperty ("from_port", juce::String (c.fromPort));
        o->setProperty ("to", c.toId);
        o->setProperty ("to_port", juce::String (c.toPort));
        o->setProperty ("depth", c.depth);
        o->setProperty ("reduce", reduceName (c.reduce));
        if (! c.via.empty())
        {
            juce::Array<juce::var> pts;
            for (auto& v : c.via) pts.add (juce::Array<juce::var> { v[0], v[1] });
            o->setProperty ("via", pts);
        }
        if (c.tools.active())
        {
            auto* t = new juce::DynamicObject();
            t->setProperty ("polarity", c.tools.polarity);
            t->setProperty ("curve", c.tools.curve);
            t->setProperty ("quantize", c.tools.quantize);
            t->setProperty ("slew_ms", c.tools.slewMs);
            t->setProperty ("delay_ms", c.tools.delayMs);
            o->setProperty ("tools", juce::var (t));
        }
        cs.add (juce::var (o));
    }
    root->setProperty ("cables", cs);

    if (! groups.empty())
    {
        juce::Array<juce::var> gs;
        for (auto& g : groups)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", g.id);
            o->setProperty ("name", juce::String (g.name));
            juce::Array<juce::var> members;
            for (int id : g.members) members.add (id);
            o->setProperty ("members", members);
            o->setProperty ("folded", g.folded);
            if (g.colour != 0) o->setProperty ("colour", juce::String::toHexString ((juce::int64) g.colour));
            if (g.split) o->setProperty ("split", true);
            o->setProperty ("x", g.x);
            o->setProperty ("y", g.y);
            gs.add (juce::var (o));
        }
        root->setProperty ("groups", gs);
    }
    bool anyMacro = false;
    for (float m : macros) anyMacro = anyMacro || m != 0.0f;
    if (anyMacro)
    {
        juce::Array<juce::var> ms;
        for (float m : macros) ms.add (m);
        root->setProperty ("macros", ms);
    }
    if (! scenes.empty())
    {
        juce::Array<juce::var> sc;
        for (auto& scene : scenes)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", juce::String (scene.name));
            auto* boxes = new juce::DynamicObject();
            for (auto& [id, knobs] : scene.params)
            {
                auto* k = new juce::DynamicObject();
                for (auto& [knob, v] : knobs) k->setProperty (juce::Identifier (knob), v);
                boxes->setProperty (juce::Identifier (juce::String (id)), juce::var (k));
            }
            o->setProperty ("params", juce::var (boxes));
            auto* ds = new juce::DynamicObject();
            for (auto& [k, d] : scene.depths) ds->setProperty (juce::Identifier (juce::String (k)), d);
            o->setProperty ("depths", juce::var (ds));
            sc.add (juce::var (o));
        }
        root->setProperty ("scenes", sc);
        auto* ctl = new juce::DynamicObject();
        ctl->setProperty ("source", sceneControl.source == SceneControl::byMacro ? "macro" : sceneControl.source == SceneControl::byTimeline ? "timeline" : "off");
        ctl->setProperty ("macro", sceneControl.macro);
        ctl->setProperty ("loop", sceneControl.loop);
        juce::Array<juce::var> steps;
        for (auto& st : sceneControl.steps)
        {
            auto* so = new juce::DynamicObject();
            so->setProperty ("scene", st.scene);
            so->setProperty ("bars", st.bars);
            if (st.glide) so->setProperty ("glide", true);
            steps.add (juce::var (so));
        }
        ctl->setProperty ("steps", steps);
        root->setProperty ("scene_control", juce::var (ctl));
    }
    if (! hostSlots.empty())
    {
        juce::Array<juce::var> hs;
        for (auto& h : hostSlots)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("slot", h.slot);
            o->setProperty ("box", h.box);
            o->setProperty ("knob", juce::String (h.knob));
            hs.add (juce::var (o));
        }
        root->setProperty ("host_slots", hs);
    }
    {
        const MutateSettings fresh;
        if (mutate.amount != fresh.amount || mutate.drift || mutate.driftAmount != fresh.driftAmount || mutate.driftRate != fresh.driftRate || ! mutate.locks.empty())
        {
            auto* mo = new juce::DynamicObject();
            mo->setProperty ("amount", mutate.amount);
            mo->setProperty ("drift", mutate.drift);
            mo->setProperty ("drift_amount", mutate.driftAmount);
            mo->setProperty ("drift_rate", mutate.driftRate);
            juce::Array<juce::var> locks;
            for (auto& l : mutate.locks) locks.add (juce::String (l));
            mo->setProperty ("locks", locks);
            root->setProperty ("mutate", juce::var (mo));
        }
    }
    return juce::JSON::toString (juce::var (root)).toStdString();
}

Scene Patch::captureScene (const std::string& sceneName) const
{
    Scene s;
    s.name = sceneName;
    for (auto& m : modules) s.params[m.id] = m.params;
    for (auto& c : cables) s.depths[c.key()] = c.depth;
    return s;
}

void Patch::applyScene (const Scene& scene)
{
    // (Only moved knobs are stored: one the scene doesn't name goes back to its default.)
    for (auto& [id, knobs] : scene.params)
        if (auto* m = find (id)) m->params = knobs;
    for (auto& c : cables)
        if (auto it = scene.depths.find (c.key()); it != scene.depths.end()) c.depth = it->second;
}

bool Patch::fromJson (const std::string& json, Patch& out, std::string& error)
{
    juce::var root;
    const auto result = juce::JSON::parse (juce::String (json), root);
    if (result.failed() || ! root.isObject()) { error = "not a patch: " + result.getErrorMessage().toStdString(); return false; }
    const int format = (int) root.getProperty ("format", 0);
    if (format < 1 || format > formatVersion) { error = "unknown patch format " + std::to_string (format); return false; }

    Patch p;
    p.name = root.getProperty ("name", "").toString().toStdString();
    int maxId = 0;
    std::set<int> oldWavetables; // format-1 wavetable boxes (DETUNE changed unit)
    if (auto* mods = root.getProperty ("modules", {}).getArray())
        for (auto& v : *mods)
        {
            ModuleState m;
            m.id = (int) v.getProperty ("id", 0);
            m.kind = v.getProperty ("kind", "").toString().toStdString();
            m.perNote = v.getProperty ("run", "per_note").toString() != "once";
            m.x = (float) v.getProperty ("x", 0.0);
            m.y = (float) v.getProperty ("y", 0.0);
            m.label = v.getProperty ("label", "").toString().toStdString();
            m.data = v.getProperty ("data", "").toString().toStdString();
            m.snapTo = juce::jmax (ModuleState::undecided, (int) v.getProperty ("snap_to", ModuleState::undecided));
            m.snapBelow = v.getProperty ("snap_side", "right").toString() == "below";
            if (auto* obj = v.getProperty ("params", {}).getDynamicObject())
                for (auto& prop : obj->getProperties())
                    m.params[prop.name.toString().toStdString()] = (float) prop.value;
            if (format < 2 && m.kind == "wavetable")
            {
                // Format 1: DETUNE 0..1 spread the outer voices +-50 cents.
                const auto it = m.params.find ("detune");
                m.params["detune"] = (it != m.params.end() ? it->second : 0.2f) * 50.0f;
                oldWavetables.insert (m.id);
            }
            if (m.id <= 0) { error = "module without an id"; return false; }
            for (auto& other : p.modules)
                if (other.id == m.id) { error = "two modules with id " + std::to_string (m.id); return false; }
            maxId = std::max (maxId, m.id);
            p.modules.push_back (std::move (m));
        }
    if (auto* cs = root.getProperty ("cables", {}).getArray())
        for (auto& v : *cs)
        {
            Cable c;
            c.fromId = (int) v.getProperty ("from", 0);
            c.fromPort = v.getProperty ("from_port", "").toString().toStdString();
            c.toId = (int) v.getProperty ("to", 0);
            c.toPort = v.getProperty ("to_port", "").toString().toStdString();
            c.depth = (float) v.getProperty ("depth", 1.0);
            // Format 1 DETUNE was 0..1 (50 ct); now 0..200 ct: keep the sweep the same.
            if (c.toPort == "param:detune" && oldWavetables.count (c.toId) > 0) c.depth *= 0.25f;
            c.reduce = reduceFrom (v.getProperty ("reduce", "newest").toString());
            if (auto* pts = v.getProperty ("via", {}).getArray())
                for (auto& pt : *pts)
                    if (pt.isArray() && pt.size() == 2) c.via.push_back ({ (float) pt[0], (float) pt[1] });
            if (const auto t = v.getProperty ("tools", {}); t.isObject())
            {
                auto& k = c.tools;
                k.polarity = std::clamp ((int) t.getProperty ("polarity", 0), 0, (int) CableTools::polarityNames().size() - 1);
                k.curve = std::clamp ((float) t.getProperty ("curve", 0.0), -1.0f, 1.0f);
                k.quantize = std::clamp ((int) t.getProperty ("quantize", 0), 0, (int) CableTools::quantizeNames().size() - 1);
                k.slewMs = std::clamp ((float) t.getProperty ("slew_ms", 0.0), 0.0f, CableTools::maxSlewMs);
                k.delayMs = std::clamp ((float) t.getProperty ("delay_ms", 0.0), 0.0f, CableTools::maxDelayMs);
            }
            p.cables.push_back (std::move (c));
        }
    if (auto* gs = root.getProperty ("groups", {}).getArray())
        for (auto& v : *gs)
        {
            BoxGroup g;
            g.id = (int) v.getProperty ("id", 0);
            g.name = v.getProperty ("name", "").toString().toStdString();
            if (auto* members = v.getProperty ("members", {}).getArray())
                for (auto& id : *members) g.members.push_back ((int) id);
            g.folded = (bool) v.getProperty ("folded", false);
            g.colour = (uint32_t) v.getProperty ("colour", "0").toString().getHexValue64();
            g.split = (bool) v.getProperty ("split", false);
            g.x = (float) (double) v.getProperty ("x", 0.0);
            g.y = (float) (double) v.getProperty ("y", 0.0);
            maxId = std::max (maxId, g.id);
            p.groups.push_back (std::move (g));
        }
    if (auto* ms = root.getProperty ("macros", {}).getArray())
        for (int i = 0; i < std::min (ms->size(), numMacros); ++i)
            p.macros[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) (double) (*ms)[i]);
    if (auto* sc = root.getProperty ("scenes", {}).getArray())
        for (auto& v : *sc)
        {
            Scene scene;
            scene.name = v.getProperty ("name", "").toString().toStdString();
            if (auto* boxes = v.getProperty ("params", {}).getDynamicObject())
                for (auto& b : boxes->getProperties())
                    if (auto* knobs = b.value.getDynamicObject())
                    {
                        auto& into = scene.params[b.name.toString().getIntValue()];
                        for (auto& k : knobs->getProperties()) into[k.name.toString().toStdString()] = (float) (double) k.value;
                        if (oldWavetables.count (b.name.toString().getIntValue()) > 0)
                            if (auto d = into.find ("detune"); d != into.end()) d->second *= 50.0f;
                    }
            if (auto* ds = v.getProperty ("depths", {}).getDynamicObject())
                for (auto& d : ds->getProperties())
                {
                    float depth = (float) (double) d.value;
                    const auto key = d.name.toString().toStdString();
                    const auto gt = key.find ('>');
                    if (gt != std::string::npos && key.compare (gt + 1 + key.substr (gt + 1).find (':') + 1, std::string::npos, "param:detune") == 0
                        && oldWavetables.count (std::atoi (key.c_str() + gt + 1)) > 0)
                        depth *= 0.25f;
                    scene.depths[key] = depth;
                }
            p.scenes.push_back (std::move (scene));
        }
    if (auto ctl = root.getProperty ("scene_control", {}); ctl.isObject())
    {
        const auto src = ctl.getProperty ("source", "off").toString();
        p.sceneControl.source = src == "macro" ? SceneControl::byMacro : src == "timeline" ? SceneControl::byTimeline : SceneControl::off;
        p.sceneControl.macro = juce::jlimit (0, numMacros - 1, (int) ctl.getProperty ("macro", 0));
        p.sceneControl.loop = (bool) ctl.getProperty ("loop", true);
        if (auto* steps = ctl.getProperty ("steps", {}).getArray())
            for (auto& st : *steps)
                p.sceneControl.steps.push_back ({ (int) st.getProperty ("scene", 0), (float) (double) st.getProperty ("bars", 4.0),
                                                  (bool) st.getProperty ("glide", false) });
    }
    if (auto mo = root.getProperty ("mutate", {}); mo.isObject())
    {
        p.mutate.amount = juce::jlimit (0.0f, 1.0f, (float) (double) mo.getProperty ("amount", 0.15));
        p.mutate.drift = (bool) mo.getProperty ("drift", false);
        p.mutate.driftAmount = juce::jlimit (0.0f, 1.0f, (float) (double) mo.getProperty ("drift_amount", 0.1));
        p.mutate.driftRate = juce::jlimit (0.001f, 10.0f, (float) (double) mo.getProperty ("drift_rate", 0.05));
        if (auto* locks = mo.getProperty ("locks", {}).getArray())
            for (auto& l : *locks) p.mutate.locks.push_back (l.toString().toStdString());
    }
    if (auto* hs = root.getProperty ("host_slots", {}).getArray())
        for (auto& v : *hs)
        {
            HostSlot h;
            h.slot = (int) v.getProperty ("slot", -1);
            h.box = (int) v.getProperty ("box", 0);
            h.knob = v.getProperty ("knob", "").toString().toStdString();
            const bool taken = std::any_of (p.hostSlots.begin(), p.hostSlots.end(), [&] (auto& o)
                                            { return o.slot == h.slot || (o.box == h.box && o.knob == h.knob); });
            if (h.slot >= 0 && h.slot < numHostSlots && h.box > 0 && ! h.knob.empty() && ! taken) p.hostSlots.push_back (std::move (h));
        }
    // Drop what points at nothing, so the engine isn't handed a broken patch.
    {
        std::set<int> ids;
        for (auto& m : p.modules) ids.insert (m.id);
        p.cables.erase (std::remove_if (p.cables.begin(), p.cables.end(),
                                        [&] (auto& c) { return ids.count (c.fromId) == 0 || ids.count (c.toId) == 0; }), p.cables.end());
        p.hostSlots.erase (std::remove_if (p.hostSlots.begin(), p.hostSlots.end(), [&] (auto& h) { return ids.count (h.box) == 0; }), p.hostSlots.end());
        std::set<int> groupIds;
        for (auto& g : p.groups)
            g.members.erase (std::remove_if (g.members.begin(), g.members.end(), [&] (int id) { return ids.count (id) == 0; }), g.members.end());
        p.groups.erase (std::remove_if (p.groups.begin(), p.groups.end(),
                                        [&] (auto& g) { return g.members.empty() || g.id <= 0 || ids.count (g.id) > 0 || ! groupIds.insert (g.id).second; }),
                        p.groups.end());
    }
    p.nextId = std::max ((int) root.getProperty ("next_id", 1), maxId + 1);
    out = std::move (p);
    return true;
}
} // namespace ilm
