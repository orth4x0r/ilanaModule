#include "Patch.h"
#include "Catalog.h"

#include <juce_core/juce_core.h>

#include <algorithm>

namespace ilm
{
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
    return juce::JSON::toString (juce::var (root)).toStdString();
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
            if (auto* obj = v.getProperty ("params", {}).getDynamicObject())
                for (auto& prop : obj->getProperties())
                    m.params[prop.name.toString().toStdString()] = (float) prop.value;
            if (m.id <= 0) { error = "module without an id"; return false; }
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
            c.reduce = reduceFrom (v.getProperty ("reduce", "newest").toString());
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
            g.x = (float) (double) v.getProperty ("x", 0.0);
            g.y = (float) (double) v.getProperty ("y", 0.0);
            maxId = std::max (maxId, g.id);
            p.groups.push_back (std::move (g));
        }
    if (auto* ms = root.getProperty ("macros", {}).getArray())
        for (int i = 0; i < std::min (ms->size(), numMacros); ++i)
            p.macros[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) (double) (*ms)[i]);
    p.nextId = std::max ((int) root.getProperty ("next_id", 1), maxId + 1);
    out = std::move (p);
    return true;
}
} // namespace ilm
