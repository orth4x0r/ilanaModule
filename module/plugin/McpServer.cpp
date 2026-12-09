#include "McpServer.h"

#include "Catalog.h"
#include "Engine.h"
#include "GroupLibrary.h"
#include "compiler/Jit.h"
#include "compiler/Split.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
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

// A whole number argument; false if it is missing or not a number.
bool intArg (const juce::var& args, const char* key, int& out)
{
    const auto v = args[key];
    if (! (v.isInt() || v.isInt64() || v.isDouble())) return false;
    const double d = (double) v;
    if (! std::isfinite (d) || d != std::floor (d) || std::abs (d) > 2.0e9) return false;
    out = (int) d;
    return true;
}
bool numberArg (const juce::var& v, float& out)
{
    if (! (v.isInt() || v.isInt64() || v.isDouble())) return false;
    const double d = (double) v;
    if (! std::isfinite (d)) return false;
    out = (float) d;
    return true;
}
// An optional number argument: true if absent or a finite number (out keeps its default when absent).
bool optNumber (const juce::var& args, const char* key, double& out)
{
    if (! args.hasProperty (key)) return true;
    float f = 0.0f;
    if (! numberArg (args[key], f)) return false;
    out = (double) args[key];
    return true;
}
// Keep a box inside the 8000 world (room for the box itself).
float worldX (double x) { return (float) juce::jlimit (0.0, 7400.0, std::isfinite (x) ? x : 0.0); }
float worldY (double y) { return (float) juce::jlimit (0.0, 7600.0, std::isfinite (y) ? y : 0.0); }
// "host" or "host:port" -> host (lower case); [::1] keeps its brackets. Empty if malformed.
juce::String hostOf (juce::String authority)
{
    authority = authority.trim().toLowerCase();
    juce::String host, rest;
    if (authority.startsWithChar ('['))
    {
        const int close = authority.indexOfChar (']');
        if (close < 0) return {};
        host = authority.substring (0, close + 1);
        rest = authority.substring (close + 1);
    }
    else
    {
        const int colon = authority.indexOfChar (':');
        host = colon < 0 ? authority : authority.substring (0, colon);
        rest = colon < 0 ? juce::String() : authority.substring (colon);
    }
    if (rest.isNotEmpty() && ! (rest.startsWithChar (':') && rest.length() > 1 && rest.substring (1).containsOnly ("0123456789"))) return {};
    return host;
}
bool localHost (const juce::String& h) { return h == "localhost" || h == "127.0.0.1" || h == "[::1]"; }
// An Origin header: http(s)://<local host>[:port], nothing after.
bool localOrigin (const juce::String& origin)
{
    juce::String rest;
    if (origin.startsWithIgnoreCase ("http://")) rest = origin.substring (7);
    else if (origin.startsWithIgnoreCase ("https://")) rest = origin.substring (8);
    else return false;
    return localHost (hostOf (rest));
}

// Puts a knob value into the patch, clamped to the knob's range. Returns an error text ("" = ok).
juce::String setKnob (Patch& p, int id, const KindDef& k, const juce::String& knob, const juce::var& v)
{
    const int idx = k.paramIndex (knob.toStdString());
    if (idx < 0) return "!" + juce::String (k.id) + " has no knob '" + knob + "'";
    float x = 0.0f;
    if (! numberArg (v, x)) return "!knob '" + knob + "' needs a number";
    const auto& d = k.params[(size_t) idx];
    p.set (id, knob.toStdString(), d.max > d.min ? juce::jlimit (d.min, d.max, x) : x);
    return {};
}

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

struct McpServer::Job
{
    std::function<juce::var()> fn;
    juce::var result;
    juce::WaitableEvent done;
    std::atomic<int> state { 0 }; // 0 waiting, 1 running on the message thread, 2 cancelled
    bool claim() { int e = 0; return state.compare_exchange_strong (e, 1); }
    bool cancel() { int e = 0; return state.compare_exchange_strong (e, 2); }
};
struct McpServer::Jobs
{
    std::mutex lock;
    std::vector<std::shared_ptr<Job>> pending;
    bool closed = false;
    void forget (const std::shared_ptr<Job>& j)
    {
        const std::lock_guard<std::mutex> l (lock);
        pending.erase (std::remove (pending.begin(), pending.end(), j), pending.end());
    }
};

McpServer::McpServer (Host h) : juce::Thread ("ilanaModule MCP"), host (std::move (h)), jobs (std::make_shared<Jobs>()) {}

McpServer::~McpServer()
{
    stop();
    jobs.reset(); // queued jobs hold a weak_ptr to this: they find it gone and skip
}

bool McpServer::start (int first)
{
    stop();
    {
        const std::lock_guard<std::mutex> l (jobs->lock);
        jobs->closed = false;
    }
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
    // The server thread may be waiting on the message thread (this one): cancel
    // what it waits for first, so the join below can't deadlock.
    {
        const std::lock_guard<std::mutex> l (jobs->lock);
        jobs->closed = true;
        for (auto& j : jobs->pending)
            if (j->cancel()) j->done.signal();
        jobs->pending.clear();
    }
    if (listener != nullptr) listener->close();
    stopThread (5000);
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
    // The whole request (head and body) must arrive within 10 s.
    const auto deadline = juce::Time::getMillisecondCounter() + 10000u;
    auto readSome = [&] (char* buf, int size) -> int // bytes, or <= 0 (closed, timed out, shutting down)
    {
        for (;;)
        {
            if (threadShouldExit() || (int) (deadline - juce::Time::getMillisecondCounter()) <= 0) return -1;
            const int ready = client.waitUntilReady (true, 200);
            if (ready < 0) return -1;
            if (ready == 1) return client.read (buf, size, false);
        }
    };
    auto reply = [&client] (const char* status, const std::string& type, const std::string& content)
    {
        std::string out = std::string ("HTTP/1.1 ") + status + "\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string (content.size())
                          + "\r\nConnection: close\r\n\r\n" + content;
        client.write (out.data(), (int) out.size());
    };

    // Read the head, then Content-Length bytes.
    std::string in;
    char buf[4096];
    size_t headEnd = std::string::npos;
    while (headEnd == std::string::npos && in.size() < 65536)
    {
        const int n = readSome (buf, sizeof (buf));
        if (n <= 0) return;
        in.append (buf, (size_t) n);
        headEnd = in.find ("\r\n\r\n");
    }
    if (headEnd == std::string::npos) return;
    const juce::String head (in.substr (0, headEnd));
    auto lines = juce::StringArray::fromLines (head);
    const auto requestLine = lines[0];
    juce::String origin, hostHeader, contentType;
    bool hasOrigin = false, hasHost = false;
    juce::int64 length = 0;
    for (auto& l : lines)
    {
        const auto key = l.upToFirstOccurrenceOf (":", false, false).trim().toLowerCase();
        const auto value = l.fromFirstOccurrenceOf (":", false, false).trim();
        if (key == "content-length") length = value.getLargeIntValue();
        if (key == "origin") { origin = value; hasOrigin = true; }
        if (key == "host") { hostHeader = value; hasHost = true; }
        if (key == "content-type") contentType = value;
    }
    // Only pages on this computer may call it (MCP's rule against DNS rebinding):
    // an Origin that is exactly a local host, and a Host that is one too.
    if ((hasOrigin && ! localOrigin (origin)) || (hasHost && ! localHost (hostOf (hostHeader))))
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
    // application/json can't be sent cross-site without a preflight we never grant.
    if (! contentType.trim().toLowerCase().startsWith ("application/json"))
    {
        reply ("415 Unsupported Media Type", "text/plain", "Content-Type must be application/json");
        return;
    }
    if (length < 0 || length >= (16 << 20))
    {
        reply ("413 Payload Too Large", "text/plain", "body too large");
        return;
    }
    std::string body = in.substr (headEnd + 4);
    while ((juce::int64) body.size() < length)
    {
        const int n = readSome (buf, sizeof (buf));
        if (n <= 0) return; // timed out or closed: no answer to half a request
        body.append (buf, (size_t) n);
    }
    body.resize ((size_t) std::min<juce::int64> ((juce::int64) body.size(), length));

    const auto answer = handle (body);
    if (answer.empty()) reply ("202 Accepted", "text/plain", "");
    else reply ("200 OK", "application/json", answer);
}

juce::var McpServer::onMessageThread (std::function<juce::var()> fn)
{
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (mm == nullptr || mm->isThisTheMessageThread()) return fn();
    auto job = std::make_shared<Job>();
    job->fn = std::move (fn);
    const auto token = jobs; // alive while the server is
    {
        const std::lock_guard<std::mutex> l (token->lock);
        if (token->closed)
        {
            // Not run; but let whatever fn holds go on the message thread.
            juce::MessageManager::callAsync ([f = std::move (job->fn)] {});
            return obj ({ { "error", "the server is shutting down" } });
        }
        token->pending.push_back (job);
    }
    std::weak_ptr<Jobs> alive = token;
    juce::MessageManager::callAsync ([job, alive]
    {
        // Runs only if the server still exists and nobody gave up on it.
        const auto j = alive.lock();
        if (j != nullptr && job->claim())
        {
            job->result = job->fn();
            j->forget (job);
            job->done.signal();
        }
        else job->cancel();
        job->fn = nullptr; // whatever it captured dies here, on the message thread
    });
    if (! job->done.wait (20000))
    {
        if (job->cancel()) // never started: it won't run now
        {
            token->forget (job);
            return obj ({ { "error", "the plugin's window thread didn't answer" } });
        }
        job->done.wait (30000); // already running: let it finish
    }
    if (job->state.load() == 2) return obj ({ { "error", "the server is shutting down" } });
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
            for (auto& m : next.modules) { m.x = worldX (m.x); m.y = worldY (m.y); }
            p = next;
            return juce::String ("ok");
        }));
    }
    if (name == "add_box")
    {
        const auto kind = str (args["kind"]);
        if (findKind (kind) == nullptr) return error ("no kind '" + juce::String (kind) + "' (see list_kinds)");
        const auto a = args;
        double bx = 0.0, by = 0.0;
        if (! optNumber (a, "x", bx) || ! optNumber (a, "y", by)) return error ("x and y must be numbers");
        return result (edit ("mcp: add box", [kind, a, bx, by] (Patch& p)
        {
            const int id = p.add (kind, worldX (bx), worldY (by));
            auto* m = p.find (id);
            if (a.hasProperty ("label")) m->label = str (a["label"]);
            if (a.hasProperty ("per_note") && findKind (kind)->canSwitch()) m->perNote = (bool) a["per_note"];
            if (a.hasProperty ("code")) m->data = str (a["code"]);
            if (auto* knobs = a["knobs"].getDynamicObject())
                for (auto& nv : knobs->getProperties())
                    if (const auto e = setKnob (p, id, *findKind (kind), nv.name.toString(), nv.value); e.isNotEmpty()) return e;
            return juce::String (juce::JSON::toString (obj ({ { "id", id } }), true));
        }));
    }
    if (name == "remove_box")
    {
        int id = 0;
        if (! intArg (args, "id", id)) return error ("id must be a box id (a whole number)");
        return result (edit ("mcp: remove box", [id] (Patch& p)
        {
            if (p.find (id) == nullptr) return juce::String ("!no box " + juce::String (id));
            p.remove (id);
            return juce::String ("ok");
        }));
    }
    if (name == "connect" || name == "disconnect")
    {
        int from = 0, to = 0;
        if (! intArg (args, "from", from) || ! intArg (args, "to", to)) return error ("from and to must be box ids (whole numbers)");
        const auto fromPort = str (args["from_port"]), toPort = str (args["to_port"]);
        const bool knob = toPort.rfind ("param:", 0) == 0;
        float depth = knob ? 0.5f : 1.0f;
        if (args.hasProperty ("depth") && ! numberArg (args["depth"], depth)) return error ("depth must be a number");
        depth = juce::jlimit (-16.0f, 16.0f, depth); // the range of a cable's depth knob
        const bool add = name == "connect";
        return result (edit (add ? "mcp: connect" : "mcp: disconnect", [=] (Patch& p)
        {
            if (p.find (from) == nullptr || p.find (to) == nullptr) return juce::String ("!no such box");
            if (! add)
            {
                const Cable probe { from, fromPort, to, toPort };
                if (std::none_of (p.cables.begin(), p.cables.end(), [&] (const Cable& c) { return c.sameEnds (probe); })) return juce::String ("!no such cable");
                p.disconnect (from, fromPort, to, toPort);
                return juce::String ("ok");
            }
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
        int from = 0, to = 0;
        if (! intArg (args, "from", from) || ! intArg (args, "to", to)) return error ("from and to must be box ids (whole numbers)");
        const auto fromPort = str (args["from_port"]), toPort = str (args["to_port"]);
        double polarityV = 0, curveV = 0, quantizeV = 0, slewV = 0, delayV = 0, depthV = 0;
        for (auto [key, out] : { std::pair<const char*, double*> { "polarity", &polarityV }, { "curve", &curveV }, { "quantize", &quantizeV },
                                 { "slew_ms", &slewV }, { "delay_ms", &delayV }, { "depth", &depthV } })
            if (! optNumber (args, key, *out)) return error (juce::String (key) + " must be a number");
        const bool hasPolarity = args.hasProperty ("polarity"), hasCurve = args.hasProperty ("curve"), hasQuantize = args.hasProperty ("quantize"),
                   hasSlew = args.hasProperty ("slew_ms"), hasDelay = args.hasProperty ("delay_ms"), hasDepth = args.hasProperty ("depth");
        return result (edit ("mcp: cable tools", [=] (Patch& p)
        {
            for (auto& c : p.cables)
                if (c.fromId == from && c.fromPort == fromPort && c.toId == to && c.toPort == toPort)
                {
                    auto& t = c.tools;
                    if (hasPolarity) t.polarity = (int) juce::jlimit (0.0, (double) CableTools::polarityNames().size() - 1, polarityV);
                    if (hasCurve) t.curve = (float) juce::jlimit (-1.0, 1.0, curveV);
                    if (hasQuantize) t.quantize = (int) juce::jlimit (0.0, (double) CableTools::quantizeNames().size() - 1, quantizeV);
                    if (hasSlew) t.slewMs = (float) juce::jlimit (0.0, (double) CableTools::maxSlewMs, slewV);
                    if (hasDelay) t.delayMs = (float) juce::jlimit (0.0, (double) CableTools::maxDelayMs, delayV);
                    if (hasDepth) c.depth = (float) juce::jlimit (-16.0, 16.0, depthV);
                    return juce::String ("ok: ") + (t.active() ? juce::String (t.badge()) : juce::String ("plain wire"));
                }
            return juce::String ("!no such cable");
        }));
    }
    if (name == "set_knobs")
    {
        int id = 0;
        if (! intArg (args, "id", id)) return error ("id must be a box id (a whole number)");
        const auto knobs = args["knobs"];
        return result (edit ("mcp: knobs", [id, knobs] (Patch& p)
        {
            auto* m = p.find (id);
            if (m == nullptr) return juce::String ("!no box " + juce::String (id));
            const auto* k = findKind (m->kind);
            if (auto* o = knobs.getDynamicObject())
                for (auto& nv : o->getProperties())
                    if (const auto e = setKnob (p, id, *k, nv.name.toString(), nv.value); e.isNotEmpty()) return e;
            return juce::String ("ok");
        }));
    }
    if (name == "set_code")
    {
        int id = 0;
        if (! intArg (args, "id", id)) return error ("id must be a box id (a whole number)");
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
        int id = 0;
        if (! intArg (args, "id", id)) return error ("id must be a box id (a whole number)");
        return result (onMessageThread ([this, id]
        {
            if (host.patch().find (id) == nullptr) return juce::var ("!no box " + juce::String (id));
            return juce::var (juce::String (host.status (id)));
        }));
    }
    if (name == "make_group")
    {
        std::vector<int> ids;
        if (auto* a = args["ids"].getArray())
            for (auto& v : *a)
            {
                int id = 0;
                if (! intArg (juce::var (obj ({ { "v", v } })), "v", id)) return error ("ids must be box ids (whole numbers)");
                if (std::find (ids.begin(), ids.end(), id) != ids.end()) return error ("box " + juce::String (id) + " is listed twice");
                ids.push_back (id);
            }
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
            p.groups.erase (std::remove_if (p.groups.begin(), p.groups.end(), [] (const BoxGroup& o) { return o.members.empty(); }), p.groups.end()); // left empty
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
        int gid = 0;
        if (! intArg (args, "group", gid)) return error ("group must be a group id (a whole number)");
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
            for (auto& v : *a)
            {
                float f = 0.0f;
                if (! numberArg (v, f)) return error ("notes must be numbers");
                notes.push_back (juce::jlimit (0, 127, (int) juce::jlimit (-1000.0f, 1000.0f, f)));
            }
        if (notes.empty()) notes.push_back (60);
        double secondsV = 1.5, releaseV = 0.5, velocityV = 0.8;
        if (! optNumber (args, "seconds", secondsV) || ! optNumber (args, "release", releaseV) || ! optNumber (args, "velocity", velocityV))
            return error ("seconds, release and velocity must be numbers");
        const double seconds = juce::jlimit (0.05, 10.0, secondsV);
        const double release = juce::jlimit (0.0, 10.0, releaseV);
        const float velocity = (float) juce::jlimit (0.0, 1.0, velocityV);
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
        // The engine goes back to the message thread to be destroyed (its teardown is message-thread work).
        struct Release
        {
            McpServer& server;
            std::shared_ptr<Engine> e;
            ~Release() { server.onMessageThread ([e = std::move (e)]() mutable { e.reset(); return juce::var(); }); }
        } engineRelease { *this, std::move (engine) };
        auto& eng = *engineRelease.e;
        if (built.toString().startsWith ("!")) return error (built.toString().substring (1));
        for (int waited = 0; waited < 20000 && ! jit::waitIdle (200) && ! threadShouldExit(); waited += 200) {}
        if (threadShouldExit()) return error ("the server is shutting down");

        juce::AudioBuffer<float> out (2, (int) std::ceil ((seconds + release) * sr));
        out.clear();
        float* chans[2];
        std::vector<float> scratch ((size_t) block * 2);
        auto render = [&] (int start, int count, bool keep, const std::vector<MidiEvent>& firstEvents)
        {
            for (int pos = 0; pos < count && ! threadShouldExit(); pos += block)
            {
                const int n = juce::jmin (block, count - pos);
                chans[0] = keep ? out.getWritePointer (0, start + pos) : scratch.data();
                chans[1] = keep ? out.getWritePointer (1, start + pos) : scratch.data() + block;
                const auto& ev = pos == 0 ? firstEvents : std::vector<MidiEvent> {};
                eng.process (chans, n, ev.data(), (int) ev.size());
            }
        };
        // A moment of silence first: tables and copies the patch asks for get built.
        render (0, block * 4, false, {});
        for (int i = 0; i < 4 && ! threadShouldExit(); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (100));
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
        // Keep the newest few previews; a name of its own so calls in one second don't clash.
        {
            auto old = folder.findChildFiles (juce::File::findFiles, false, "preview-*.wav");
            std::sort (old.begin(), old.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
            for (int i = 9; i < old.size(); ++i) old.getReference (i).deleteFile(); // 9 left + the new one
        }
        const auto file = folder.getChildFile ("preview-" + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S") + "-"
                                               + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()) + ".wav");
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
