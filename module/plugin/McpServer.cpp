#include "McpServer.h"

#include "Catalog.h"
#include "Engine.h"
#include "GroupLibrary.h"
#include "compiler/Jit.h"
#include "compiler/Split.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cmath>
#include <thread>

namespace ilm
{
namespace
{
juce::var obj (std::initializer_list<std::pair<const char*, juce::var>> items)
{
    auto* o = new juce::DynamicObject();
    for (auto& [k, v] : items) o->setProperty (k, v);
    return juce::var (o);
}

juce::var schema (std::initializer_list<std::pair<const char*, juce::var>> props, juce::StringArray required)
{
    auto* p = new juce::DynamicObject();
    for (auto& [k, v] : props) p->setProperty (k, v);
    juce::Array<juce::var> req;
    for (auto& r : required) req.add (r);
    return obj ({ { "type", "object" }, { "properties", juce::var (p) }, { "required", req } });
}
juce::var prop (const char* type, const char* description) { return obj ({ { "type", type }, { "description", description } }); }

juce::var tool (const char* name, const char* description, juce::var inputSchema)
{
    return obj ({ { "name", name }, { "description", description }, { "inputSchema", inputSchema } });
}

std::string str (const juce::var& v) { return v.toString().toStdString(); }

juce::var kindSummary (const KindDef& k)
{
    juce::Array<juce::var> ins, outs, knobs;
    for (auto& p : k.inputs) ins.add (juce::String (p.id) + ":" + (p.type == PortType::Audio ? "audio" : p.type == PortType::Notes ? "notes" : p.type == PortType::Mod ? "mod" : p.type == PortType::Phase ? "phase" : "table"));
    for (auto& p : k.outputs) outs.add (juce::String (p.id) + ":" + (p.type == PortType::Audio ? "audio" : p.type == PortType::Notes ? "notes" : p.type == PortType::Mod ? "mod" : p.type == PortType::Phase ? "phase" : "table"));
    for (auto& p : k.params) knobs.add (juce::String (p.id));
    return obj ({ { "id", juce::String (k.id) }, { "name", juce::String (k.name) }, { "category", juce::String (k.category) },
                  { "inputs", ins }, { "outputs", outs }, { "knobs", knobs }, { "compiled_part", (bool) k.part }, { "per_note_switch", k.canSwitch() } });
}

juce::var describeKind (const KindDef& k)
{
    auto v = kindSummary (k);
    juce::Array<juce::var> knobs;
    for (auto& p : k.params)
    {
        juce::Array<juce::var> choices;
        for (auto& c : p.choices) choices.add (juce::String (c));
        knobs.add (obj ({ { "id", juce::String (p.id) }, { "name", juce::String (p.name) }, { "min", p.min }, { "max", p.max }, { "default", p.def },
                          { "unit", juce::String (p.unit) }, { "log", p.logScale },
                          { "kind", p.kind == ParamKind::Choice ? "choice" : p.kind == ParamKind::Toggle ? "toggle" : "continuous" },
                          { "choices", choices } }));
    }
    v.getDynamicObject()->setProperty ("knobs", knobs);
    if (k.id == "code") v.getDynamicObject()->setProperty ("starting_code", juce::String (defaultCode()));
    return v;
}
} // namespace

juce::var mcpToolList()
{
    juce::Array<juce::var> t;
    t.add (tool ("list_kinds", "Every box kind ilanaModule has: id, name, category, ports (id:type) and knob ids. Port types: audio (stereo), notes, mod (one control signal), phase and table (wavetable parts, only between parts in one compiled block).",
                 schema ({ { "category", prop ("string", "Only this category (Oscillators, Filters, Effects, Toolbox, ...)") } }, {})));
    t.add (tool ("describe_kind", "One kind in full: its ports and every knob's range, unit, choices and default. The Code kind also gives its starting program.",
                 schema ({ { "kind", prop ("string", "The kind id, from list_kinds") } }, { "kind" })));
    t.add (tool ("get_patch", "The patch now, as ilanaModule's JSON: boxes (id, kind, params, perNote, x, y, label, data), cables (from, fromPort, to, toPort, depth) and groups.", schema ({}, {})));
    t.add (tool ("set_patch", "Replace the whole patch with this JSON (as get_patch gives it). One undo step.", schema ({ { "json", prop ("string", "The patch JSON") } }, { "json" })));
    t.add (tool ("add_box", "Place a box. Returns its id. Knob values are in the knob's own units (see describe_kind).",
                 schema ({ { "kind", prop ("string", "Kind id") }, { "x", prop ("number", "Canvas x (boxes are about 230 wide)") }, { "y", prop ("number", "Canvas y") },
                           { "label", prop ("string", "A name for the box") }, { "per_note", prop ("boolean", "PER NOTE (true) or ONCE (false); default: the kind's") },
                           { "knobs", prop ("object", "Knob id -> value") }, { "code", prop ("string", "For a Code box: its Faust program") } }, { "kind" })));
    t.add (tool ("remove_box", "Remove a box and its cables.", schema ({ { "id", prop ("integer", "Box id") } }, { "id" })));
    t.add (tool ("connect", "A cable from an output to an input, or to a knob (to_port \"param:<knob id>\", depth -1..1 of its range). Notes go only into notes inputs.",
                 schema ({ { "from", prop ("integer", "Box id") }, { "from_port", prop ("string", "Output port id") }, { "to", prop ("integer", "Box id") },
                           { "to_port", prop ("string", "Input port id, or param:<knob>") }, { "depth", prop ("number", "Audio: gain (default 1). Knob: -1..1 (default 0.5)") } },
                         { "from", "from_port", "to", "to_port" })));
    t.add (tool ("disconnect", "Remove a cable.", schema ({ { "from", prop ("integer", "") }, { "from_port", prop ("string", "") }, { "to", prop ("integer", "") }, { "to_port", prop ("string", "") } },
                                                         { "from", "from_port", "to", "to_port" })));
    t.add (tool ("cable_tools", "Shape a cable on the wire (CABLE TOOLS), no box needed. In order: polarity (0 normal, 1 invert, 2 to unipolar, 3 to bipolar, 4 rectify), curve -1..1 (power 4^curve), quantize (0 off, 1 semitones, 2: 2 steps, 3: 3, 4: 4, 5: 8, 6: 16), slew_ms 0..2000, delay_ms 0..500; depth sets the gain. Leave a field out to keep it.",
                 schema ({ { "from", prop ("integer", "") }, { "from_port", prop ("string", "") }, { "to", prop ("integer", "") }, { "to_port", prop ("string", "") },
                           { "polarity", prop ("integer", "") }, { "curve", prop ("number", "") }, { "quantize", prop ("integer", "") },
                           { "slew_ms", prop ("number", "") }, { "delay_ms", prop ("number", "") }, { "depth", prop ("number", "") } },
                         { "from", "from_port", "to", "to_port" })));
    t.add (tool ("set_knobs", "Turn a box's knobs (values in their own units).", schema ({ { "id", prop ("integer", "Box id") }, { "knobs", prop ("object", "Knob id -> value") } }, { "id", "knobs" })));
    t.add (tool ("set_code", "Write a Code box's Faust program. It compiles at once; returns the box's status (COMPILED, or Faust's error). The program sees freq, gate, vel, k1..k8, SR, PI, TWOPI, wrap(x); process takes up to 4 inputs (In L, In R, Mod A, Mod B) and gives up to 3 outputs (Out L, Out R, Mod Out). import(\"stdfaust.lib\") works when the libraries are installed.",
                 schema ({ { "id", prop ("integer", "A Code box's id") }, { "code", prop ("string", "Faust source defining process") } }, { "id", "code" })));
    t.add (tool ("make_group", "Group boxes (a titled frame). split: true compiles the group's parts as one block (all must be compiled parts: Operator, VCA, Mix, wavetable parts, Code ...). Returns the group id.",
                 schema ({ { "ids", prop ("array", "Box ids") }, { "name", prop ("string", "Group name") }, { "split", prop ("boolean", "Compile as one block") } }, { "ids", "name" })));
    t.add (tool ("save_group", "Save a group to the library (Documents/ilanaModule/Groups), so it shows under SAVED GROUPS.", schema ({ { "group", prop ("integer", "Group id") } }, { "group" })));
    t.add (tool ("box_status", "A compiled box's status: INTERP, NATIVE, or ERROR with the compiler's message (empty for ordinary boxes).", schema ({ { "id", prop ("integer", "Box id") } }, { "id" })));
    t.add (tool ("render_preview", "Play notes through the patch offline (not the host's audio) and report its level; writes a WAV ilana can listen to. Use it to check a patch makes sound and isn't clipping.",
                 schema ({ { "notes", prop ("array", "MIDI notes held together (default [60])") }, { "seconds", prop ("number", "Held for (default 1.5, max 10)") },
                           { "release", prop ("number", "Seconds rendered after the notes end (default 0.5)") }, { "velocity", prop ("number", "0..1 (default 0.8)") } }, {})));
    return t;
}

McpServer::McpServer (Host h) : juce::Thread ("ilanaModule MCP"), host (std::move (h)) {}

McpServer::~McpServer() { stop(); }

bool McpServer::start (int first)
{
    stop();
    for (int p = first; p < first + 10; ++p)
    {
        auto s = std::make_unique<juce::StreamingSocket>();
        if (s->createListener (p, "127.0.0.1"))
        {
            listener = std::move (s);
            port = p;
            listening = true;
            startThread();
            return true;
        }
    }
    return false;
}

void McpServer::stop()
{
    if (! listening && listener == nullptr) return;
    listening = false;
    signalThreadShouldExit();
    if (listener != nullptr) listener->close();
    stopThread (3000);
    listener.reset();
}

juce::File McpServer::previewFolder()
{
    return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilanaModule-previews");
}

void McpServer::run()
{
    while (! threadShouldExit() && listener != nullptr)
    {
        std::unique_ptr<juce::StreamingSocket> client (listener->waitForNextConnection());
        if (client == nullptr || threadShouldExit()) continue;
        serve (*client);
    }
}

void McpServer::serve (juce::StreamingSocket& client)
{
    // Read the head, then Content-Length bytes.
    std::string in;
    char buf[4096];
    size_t headEnd = std::string::npos;
    while (headEnd == std::string::npos && in.size() < 65536)
    {
        if (client.waitUntilReady (true, 5000) != 1) return;
        const int n = client.read (buf, sizeof (buf), false);
        if (n <= 0) return;
        in.append (buf, (size_t) n);
        headEnd = in.find ("\r\n\r\n");
    }
    if (headEnd == std::string::npos) return;
    const juce::String head (in.substr (0, headEnd));
    auto lines = juce::StringArray::fromLines (head);
    const auto requestLine = lines[0];
    juce::String origin;
    int length = 0;
    for (auto& l : lines)
    {
        const auto key = l.upToFirstOccurrenceOf (":", false, false).trim().toLowerCase();
        const auto value = l.fromFirstOccurrenceOf (":", false, false).trim();
        if (key == "content-length") length = value.getIntValue();
        if (key == "origin") origin = value;
    }
    std::string body = in.substr (headEnd + 4);
    while ((int) body.size() < length && length < (16 << 20))
    {
        if (client.waitUntilReady (true, 5000) != 1) break;
        const int n = client.read (buf, sizeof (buf), false);
        if (n <= 0) break;
        body.append (buf, (size_t) n);
    }

    auto reply = [&client] (const char* status, const std::string& type, const std::string& content)
    {
        std::string out = std::string ("HTTP/1.1 ") + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string (content.size())
                          + "\r\nConnection: close\r\n\r\n" + content;
        client.write (out.data(), (int) out.size());
    };
    // Only pages on this computer may call it (MCP's rule against DNS rebinding).
    if (origin.isNotEmpty() && ! (origin.startsWith ("http://127.0.0.1") || origin.startsWith ("http://localhost") || origin.startsWith ("https://127.0.0.1") || origin.startsWith ("https://localhost")))
    {
        reply ("403 Forbidden", "text/plain", "origin not allowed");
        return;
    }
    if (! requestLine.startsWith ("POST ") || ! requestLine.contains (" /mcp"))
    {
        if (requestLine.startsWith ("GET ")) reply ("405 Method Not Allowed", "text/plain", "POST JSON-RPC to /mcp");
        else reply ("404 Not Found", "text/plain", "POST JSON-RPC to /mcp");
        return;
    }
    const auto answer = handle (body);
    if (answer.empty()) reply ("202 Accepted", "text/plain", "");
    else reply ("200 OK", "application/json", answer);
}

juce::var McpServer::onMessageThread (std::function<juce::var()> fn)
{
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (mm == nullptr || mm->isThisTheMessageThread()) return fn();
    struct Job
    {
        std::function<juce::var()> fn;
        juce::var result;
        juce::WaitableEvent done;
    };
    auto job = std::make_shared<Job>();
    job->fn = std::move (fn);
    juce::MessageManager::callAsync ([job] { job->result = job->fn(); job->done.signal(); });
    if (! job->done.wait (20000)) return obj ({ { "error", "the plugin's window thread didn't answer" } });
    return job->result;
}

std::string McpServer::handle (const std::string& body)
{
    const auto msg = juce::JSON::parse (juce::String (body));
    auto answer = [&msg] (juce::var result)
    {
        return juce::JSON::toString (obj ({ { "jsonrpc", "2.0" }, { "id", msg["id"] }, { "result", result } }), true).toStdString();
    };
    auto fail = [&msg] (int code, const juce::String& text)
    {
        return juce::JSON::toString (obj ({ { "jsonrpc", "2.0" }, { "id", msg["id"] }, { "error", obj ({ { "code", code }, { "message", text } }) } }), true).toStdString();
    };
    if (! msg.isObject()) return juce::JSON::toString (obj ({ { "jsonrpc", "2.0" }, { "id", juce::var() }, { "error", obj ({ { "code", -32700 }, { "message", "parse error" } }) } }), true).toStdString();
    const auto method = msg["method"].toString();
    const bool notification = ! msg.getDynamicObject()->hasProperty ("id");
    if (notification) return {};

    if (method == "initialize")
    {
        const auto asked = msg["params"]["protocolVersion"].toString();
        return answer (obj ({ { "protocolVersion", asked.isNotEmpty() ? asked : juce::String ("2025-06-18") },
                              { "capabilities", obj ({ { "tools", obj ({ { "listChanged", false } }) } }) },
                              { "serverInfo", obj ({ { "name", "ilanaModule" }, { "version", "0.2" } }) },
                              { "instructions", "ilanaModule is a modular synth canvas. Start with list_kinds and get_patch; boxes need a notes source "
                                                "(notes_in) and an out box to sound. Check your work with render_preview." } }));
    }
    if (method == "ping") return answer (obj ({}));
    if (method == "tools/list") return answer (obj ({ { "tools", mcpToolList() } }));
    if (method == "tools/call")
    {
        bool isError = false;
        const auto result = callTool (msg["params"]["name"].toString(), msg["params"]["arguments"], isError);
        const auto text = result.isString() ? result.toString() : juce::JSON::toString (result, true);
        juce::Array<juce::var> content;
        content.add (obj ({ { "type", "text" }, { "text", text } }));
        return answer (obj ({ { "content", content }, { "isError", isError } }));
    }
    return fail (-32601, "no method " + method);
}

juce::var McpServer::callTool (const juce::String& name, const juce::var& args, bool& isError)
{
    auto error = [&isError] (const juce::String& text) { isError = true; return juce::var (text); };
    // An edit on the message thread: the patch now, changed by fn, applied.
    auto edit = [this] (const std::string& what, std::function<juce::String (Patch&)> fn) -> juce::var
    {
        return onMessageThread ([this, what, fn]
        {
            Patch p = host.patch();
            const auto made = fn (p);
            if (made.startsWith ("!")) return juce::var (made);
            std::string err;
            if (! host.apply (p, what, err)) return juce::var ("!" + juce::String (err.empty() ? "the plugin refused the edit" : err));
            return juce::var (made);
        });
    };
    auto result = [&error] (const juce::var& v) { return v.toString().startsWith ("!") ? error (v.toString().substring (1)) : v; };

    if (name == "list_kinds")
    {
        juce::Array<juce::var> out;
        const auto cat = args["category"].toString();
        for (auto& k : catalog())
            if (cat.isEmpty() || cat.equalsIgnoreCase (juce::String (k.category))) out.add (kindSummary (k));
        return out;
    }
    if (name == "describe_kind")
    {
        const auto* k = findKind (str (args["kind"]));
        return k != nullptr ? describeKind (*k) : error ("no kind '" + args["kind"].toString() + "'");
    }
    if (name == "get_patch")
        return onMessageThread ([this] { return juce::var (juce::String (host.patch().toJson())); });
    if (name == "set_patch")
    {
        const auto json = str (args["json"]);
        return result (edit ("mcp: set patch", [json] (Patch& p)
        {
            std::string err;
            Patch next;
            if (! Patch::fromJson (json, next, err)) return juce::String ("!bad patch JSON: " + err);
            p = next;
            return juce::String ("ok");
        }));
    }
    if (name == "add_box")
    {
        const auto kind = str (args["kind"]);
        if (findKind (kind) == nullptr) return error ("no kind '" + juce::String (kind) + "' (see list_kinds)");
        const auto a = args;
        return result (edit ("mcp: add box", [kind, a] (Patch& p)
        {
            const int id = p.add (kind, (float) (double) a.getProperty ("x", 0.0), (float) (double) a.getProperty ("y", 0.0));
            auto* m = p.find (id);
            if (a.hasProperty ("label")) m->label = str (a["label"]);
            if (a.hasProperty ("per_note") && findKind (kind)->canSwitch()) m->perNote = (bool) a["per_note"];
            if (a.hasProperty ("code")) m->data = str (a["code"]);
            if (auto* knobs = a["knobs"].getDynamicObject())
                for (auto& nv : knobs->getProperties())
                {
                    if (findKind (kind)->paramIndex (nv.name.toString().toStdString()) < 0) return "!" + juce::String (kind) + " has no knob '" + nv.name.toString() + "'";
                    p.set (id, nv.name.toString().toStdString(), (float) (double) nv.value);
                }
            return juce::String (juce::JSON::toString (obj ({ { "id", id } }), true));
        }));
    }
    if (name == "remove_box")
    {
        const int id = (int) args["id"];
        return result (edit ("mcp: remove box", [id] (Patch& p)
        {
            if (p.find (id) == nullptr) return juce::String ("!no box " + juce::String (id));
            p.remove (id);
            return juce::String ("ok");
        }));
    }
    if (name == "connect" || name == "disconnect")
    {
        const int from = (int) args["from"], to = (int) args["to"];
        const auto fromPort = str (args["from_port"]), toPort = str (args["to_port"]);
        const bool knob = toPort.rfind ("param:", 0) == 0;
        const float depth = args.hasProperty ("depth") ? (float) (double) args["depth"] : (knob ? 0.5f : 1.0f);
        const bool add = name == "connect";
        return result (edit (add ? "mcp: connect" : "mcp: disconnect", [=] (Patch& p)
        {
            if (p.find (from) == nullptr || p.find (to) == nullptr) return juce::String ("!no such box");
            if (! add) { p.disconnect (from, fromPort, to, toPort); return juce::String ("ok"); }
            const auto* fk = findKind (p.find (from)->kind);
            const auto* tk = findKind (p.find (to)->kind);
            const int op = fk->outputIndex (fromPort);
            if (op < 0) return juce::String ("!" + juce::String (fk->id) + " has no output '" + fromPort + "'");
            if (knob ? tk->paramIndex (toPort.substr (6)) < 0 : tk->inputIndex (toPort) < 0)
                return juce::String ("!" + juce::String (tk->id) + " has no " + (knob ? "knob '" + toPort.substr (6) : "input '" + toPort) + "'");
            if (! knob && ! cableFits (fk->outputs[(size_t) op].type, tk->inputs[(size_t) tk->inputIndex (toPort)].type))
                return juce::String ("!those ports don't fit (" + fromPort + " into " + toPort + ")");
            if (! p.connect (from, fromPort, to, toPort, depth)) return juce::String ("!that cable is already there");
            return juce::String ("ok");
        }));
    }
    if (name == "cable_tools")
    {
        const int from = (int) args["from"], to = (int) args["to"];
        const auto fromPort = str (args["from_port"]), toPort = str (args["to_port"]);
        return result (edit ("mcp: cable tools", [=] (Patch& p)
        {
            for (auto& c : p.cables)
                if (c.fromId == from && c.fromPort == fromPort && c.toId == to && c.toPort == toPort)
                {
                    auto& t = c.tools;
                    if (args.hasProperty ("polarity")) t.polarity = juce::jlimit (0, (int) CableTools::polarityNames().size() - 1, (int) args["polarity"]);
                    if (args.hasProperty ("curve")) t.curve = juce::jlimit (-1.0f, 1.0f, (float) (double) args["curve"]);
                    if (args.hasProperty ("quantize")) t.quantize = juce::jlimit (0, (int) CableTools::quantizeNames().size() - 1, (int) args["quantize"]);
                    if (args.hasProperty ("slew_ms")) t.slewMs = juce::jlimit (0.0f, CableTools::maxSlewMs, (float) (double) args["slew_ms"]);
                    if (args.hasProperty ("delay_ms")) t.delayMs = juce::jlimit (0.0f, CableTools::maxDelayMs, (float) (double) args["delay_ms"]);
                    if (args.hasProperty ("depth")) c.depth = (float) (double) args["depth"];
                    return juce::String ("ok: ") + (t.active() ? juce::String (t.badge()) : juce::String ("plain wire"));
                }
            return juce::String ("!no such cable");
        }));
    }
    if (name == "set_knobs")
    {
        const int id = (int) args["id"];
        const auto knobs = args["knobs"];
        return result (edit ("mcp: knobs", [id, knobs] (Patch& p)
        {
            auto* m = p.find (id);
            if (m == nullptr) return juce::String ("!no box " + juce::String (id));
            const auto* k = findKind (m->kind);
            if (auto* o = knobs.getDynamicObject())
                for (auto& nv : o->getProperties())
                {
                    if (k->paramIndex (nv.name.toString().toStdString()) < 0) return "!" + juce::String (k->id) + " has no knob '" + nv.name.toString() + "'";
                    p.set (id, nv.name.toString().toStdString(), (float) (double) nv.value);
                }
            return juce::String ("ok");
        }));
    }
    if (name == "set_code")
    {
        const int id = (int) args["id"];
        const auto code = str (args["code"]);
        const auto r = edit ("mcp: code", [id, code] (Patch& p)
        {
            auto* m = p.find (id);
            if (m == nullptr || m->kind != "code") return juce::String ("!box " + juce::String (id) + " is not a Code box");
            m->data = code;
            return juce::String ("ok");
        });
        if (r.toString().startsWith ("!")) return error (r.toString().substring (1));
        const auto status = onMessageThread ([this, id] { return juce::var (juce::String (host.status (id))); }).toString();
        if (status.startsWith ("ERROR")) return error (status);
        return juce::var (status == "NATIVE" || status == "INTERP" ? juce::String ("COMPILED") : status);
    }
    if (name == "box_status")
    {
        const int id = (int) args["id"];
        return onMessageThread ([this, id] { return juce::var (juce::String (host.status (id))); });
    }
    if (name == "make_group")
    {
        std::vector<int> ids;
        if (auto* a = args["ids"].getArray())
            for (auto& v : *a) ids.push_back ((int) v);
        const auto gname = str (args["name"]);
        const bool split = (bool) args.getProperty ("split", false);
        return result (edit ("mcp: group", [ids, gname, split] (Patch& p)
        {
            BoxGroup g;
            g.name = gname;
            g.split = split;
            for (int id : ids)
            {
                if (p.find (id) == nullptr) return juce::String ("!no box " + juce::String (id));
                for (auto& other : p.groups) other.members.erase (std::remove (other.members.begin(), other.members.end(), id), other.members.end());
                g.members.push_back (id);
            }
            if (g.members.empty()) return juce::String ("!no boxes");
            g.id = p.nextId++;
            g.x = p.find (g.members.front())->x;
            g.y = p.find (g.members.front())->y;
            p.groups.push_back (g);
            return juce::String (juce::JSON::toString (obj ({ { "group", g.id } }), true));
        }));
    }
    if (name == "save_group")
    {
        const int gid = (int) args["group"];
        return result (onMessageThread ([this, gid]
        {
            const auto part = host.patch().extractGroup (gid);
            if (part.modules.empty()) return juce::var ("!no group " + juce::String (gid));
            std::string saved;
            if (! GroupLibrary::save (part, saved)) return juce::var ("!couldn't save it to " + juce::String (GroupLibrary::folder()));
            return juce::var ("saved as '" + juce::String (saved) + "'");
        }));
    }
    if (name == "render_preview")
    {
        std::vector<int> notes;
        if (auto* a = args["notes"].getArray())
            for (auto& v : *a) notes.push_back (juce::jlimit (0, 127, (int) v));
        if (notes.empty()) notes.push_back (60);
        const double seconds = juce::jlimit (0.05, 10.0, (double) args.getProperty ("seconds", 1.5));
        const double release = juce::jlimit (0.0, 10.0, (double) args.getProperty ("release", 0.5));
        const float velocity = juce::jlimit (0.0f, 1.0f, (float) (double) args.getProperty ("velocity", 0.8));
        const double sr = host.sampleRate ? juce::jmax (8000.0, host.sampleRate()) : 48000.0;
        constexpr int block = 256;

        // An engine of its own, built on the message thread, played here.
        auto engine = std::make_shared<Engine>();
        const auto built = onMessageThread ([this, engine, sr]
        {
            engine->prepare (sr, block);
            std::string err;
            if (! engine->setPatch (host.patch(), &err)) return juce::var ("!" + juce::String (err));
            return juce::var ("ok");
        });
        if (built.toString().startsWith ("!")) return error (built.toString().substring (1));
        jit::waitIdle (20000);

        juce::AudioBuffer<float> out (2, (int) std::ceil ((seconds + release) * sr));
        out.clear();
        float* chans[2];
        std::vector<float> scratch ((size_t) block * 2);
        auto render = [&] (int start, int count, bool keep, const std::vector<MidiEvent>& firstEvents)
        {
            for (int pos = 0; pos < count; pos += block)
            {
                const int n = juce::jmin (block, count - pos);
                chans[0] = keep ? out.getWritePointer (0, start + pos) : scratch.data();
                chans[1] = keep ? out.getWritePointer (1, start + pos) : scratch.data() + block;
                const auto& ev = pos == 0 ? firstEvents : std::vector<MidiEvent> {};
                engine->process (chans, n, ev.data(), (int) ev.size());
            }
        };
        // A moment of silence first: tables and copies the patch asks for get built.
        render (0, block * 4, false, {});
        std::this_thread::sleep_for (std::chrono::milliseconds (400));
        std::vector<MidiEvent> on, off;
        for (int n : notes) { MidiEvent e; e.type = MidiEvent::NoteOn; e.note = n; e.value = velocity; on.push_back (e); e.type = MidiEvent::NoteOff; e.value = 0.0f; off.push_back (e); }
        const int held = (int) (seconds * sr);
        render (0, held, true, on);
        render (held, out.getNumSamples() - held, true, off);

        float peak = 0.0f;
        double sum = 0.0;
        bool finite = true;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < out.getNumSamples(); ++i)
            {
                const float v = out.getSample (c, i);
                finite = finite && std::isfinite (v);
                peak = juce::jmax (peak, std::abs (v));
                sum += (double) v * v;
            }
        const double rms = std::sqrt (sum / juce::jmax (1, out.getNumSamples() * 2));
        auto folder = previewFolder();
        folder.createDirectory();
        const auto file = folder.getChildFile ("preview-" + juce::Time::getCurrentTime().formatted ("%H%M%S") + ".wav");
        if (std::unique_ptr<juce::OutputStream> stream = file.createOutputStream())
        {
            juce::WavAudioFormat wav;
            if (auto w = std::unique_ptr<juce::AudioFormatWriter> (wav.createWriterFor (stream.get(), sr, 2, 24, {}, 0)))
            {
                stream.release();
                w->writeFromAudioSampleBuffer (out, 0, out.getNumSamples());
            }
        }
        auto db = [] (double v) { return v > 1.0e-9 ? 20.0 * std::log10 (v) : -180.0; };
        return obj ({ { "peak_db", juce::String (db (peak), 1) }, { "rms_db", juce::String (db (rms), 1) },
                      { "silent", peak < 1.0e-5f }, { "clipping", peak > 1.0f }, { "finite", finite },
                      { "seconds", seconds + release }, { "wav", file.getFullPathName() } });
    }
    return error ("no tool '" + name + "'");
}
} // namespace ilm
