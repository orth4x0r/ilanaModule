#include "Catalog.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>

namespace ilm
{
float ParamDef::normalise (float value) const
{
    if (max <= min) return 0.0f;
    value = std::clamp (value, min, max);
    if (logScale && min > 0.0f)
        return (float) (std::log (value / min) / std::log (max / min));
    const auto linear = (value - min) / (max - min);
    return skew != 1.0f && skew > 0.0f ? std::pow (linear, skew) : linear;
}

float ParamDef::denormalise (float norm) const
{
    norm = std::clamp (norm, 0.0f, 1.0f);
    float v;
    if (logScale && min > 0.0f) v = min * std::pow (max / min, norm);
    else if (skew != 1.0f && skew > 0.0f) v = min + std::pow (norm, 1.0f / skew) * (max - min);
    else v = min + norm * (max - min);
    if (kind != ParamKind::Continuous) v = std::round (v);
    return std::clamp (v, min, max);
}

namespace
{
template <typename List>
int indexOf (const List& list, const std::string& id)
{
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].id == id) return (int) i;
    return -1;
}

const char* typeName (PortType t)
{
    switch (t)
    {
        case PortType::Audio: return "audio";
        case PortType::Notes: return "notes";
        case PortType::Mod:   return "mod";
        case PortType::Phase: return "phase";
        case PortType::Table: return "table";
    }
    return "audio";
}

const char* runModeName (RunMode m)
{
    switch (m)
    {
        case RunMode::PerNoteDefault: return "per_note";
        case RunMode::OnceDefault:    return "once";
        case RunMode::PerNoteOnly:    return "per_note_only";
        case RunMode::OnceOnly:       return "once_only";
    }
    return "per_note";
}

juce::var ports (const std::vector<PortDef>& list)
{
    juce::Array<juce::var> out;
    for (auto& p : list)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", juce::String (p.id));
        o->setProperty ("name", juce::String (p.name));
        o->setProperty ("type", typeName (p.type));
        out.add (juce::var (o));
    }
    return out;
}
} // namespace

int KindDef::inputIndex (const std::string& portId) const { return indexOf (inputs, portId); }
int KindDef::outputIndex (const std::string& portId) const { return indexOf (outputs, portId); }
int KindDef::paramIndex (const std::string& paramId) const { return indexOf (params, paramId); }

const KindDef* findKind (const std::string& id)
{
    for (auto& k : catalog())
        if (k.id == id) return &k;
    return nullptr;
}

std::string catalogJson()
{
    juce::Array<juce::var> kinds;
    for (auto& k : catalog())
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("id", juce::String (k.id));
        o->setProperty ("name", juce::String (k.name));
        o->setProperty ("category", juce::String (k.category));
        if (! k.group.empty()) o->setProperty ("group", juce::String (k.group));
        o->setProperty ("run", runModeName (k.runMode));
        if (k.noteSource) o->setProperty ("note_source", true);
        if (k.takesFile) o->setProperty ("takes_file", true);
        o->setProperty ("inputs", ports (k.inputs));
        o->setProperty ("outputs", ports (k.outputs));
        juce::Array<juce::var> params;
        for (auto& p : k.params)
        {
            auto* q = new juce::DynamicObject();
            q->setProperty ("id", juce::String (p.id));
            q->setProperty ("name", juce::String (p.name));
            q->setProperty ("min", p.min);
            q->setProperty ("max", p.max);
            q->setProperty ("default", p.def);
            q->setProperty ("kind", p.kind == ParamKind::Choice ? "choice" : p.kind == ParamKind::Toggle ? "toggle" : "continuous");
            if (p.logScale) q->setProperty ("log", true);
            if (p.skew != 1.0f) q->setProperty ("skew", p.skew);
            if (! p.unit.empty()) q->setProperty ("unit", juce::String (p.unit));
            if (! p.choices.empty())
            {
                juce::Array<juce::var> ch;
                for (auto& c : p.choices) ch.add (juce::String (c));
                q->setProperty ("choices", ch);
            }
            params.add (juce::var (q));
        }
        o->setProperty ("params", params);
        if (! k.sections.empty())
        {
            juce::Array<juce::var> secs;
            for (auto& sec : k.sections)
            {
                auto* so = new juce::DynamicObject();
                so->setProperty ("title", juce::String (sec.title));
                juce::Array<juce::var> ids;
                for (auto& id : sec.params) ids.add (juce::String (id));
                so->setProperty ("params", ids);
                secs.add (juce::var (so));
            }
            o->setProperty ("sections", secs);
        }
        kinds.add (juce::var (o));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", 1);
    root->setProperty ("kinds", kinds);
    return juce::JSON::toString (juce::var (root)).toStdString();
}
} // namespace ilm
