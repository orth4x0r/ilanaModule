// ilanaModule step 2b: the MCP server (ilana's idea, 2026-12-03). Off until
// the header's MCP button turns it on; it listens on 127.0.0.1 only (port
// 7737, or the next free one) and speaks MCP's Streamable HTTP (POST /mcp,
// JSON-RPC, plain JSON answers). Claude Code connects with
//     claude mcp add --transport http ilanamodule http://127.0.0.1:7737/mcp
// and can then list the boxes, place and wire them, turn knobs, write CODE
// boxes, group and save groups, and render a preview to check its work.
//
// Requests arrive on the server's thread; every patch read and edit runs on
// the message thread (as the canvas's own edits do, with an undo step), and a
// preview renders on the server's thread with an engine of its own.
#pragma once

#include "Patch.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <string>

namespace ilm
{
class McpServer : private juce::Thread
{
public:
    struct Host
    {
        std::function<Patch()> patch;                                                       // message thread
        std::function<bool (const Patch&, const std::string& what, std::string& error)> apply; // message thread
        std::function<std::string (int moduleId)> status;                                    // message thread
        std::function<double()> sampleRate;
    };

    explicit McpServer (Host host);
    ~McpServer() override;

    // Listens on 127.0.0.1 from this port up (the first free of ten). False if none.
    bool start (int port = defaultPort);
    void stop();
    bool isRunning() const { return listening; }
    int getPort() const { return port; }
    static constexpr int defaultPort = 7737;

    // One JSON-RPC message in, its answer out ("" for a notification). Any
    // thread; the work runs on the message thread (directly if called there).
    std::string handle (const std::string& body);

    // Where previews go (tests point it somewhere else).
    static juce::File previewFolder();

private:
    void run() override;
    void serve (juce::StreamingSocket& client);
    juce::var callTool (const juce::String& name, const juce::var& args, bool& isError);
    juce::var onMessageThread (std::function<juce::var()> fn);

    struct Job;  // one message-thread call in flight
    struct Jobs; // the ones pending (stop() cancels them); also the "server is alive" token

    Host host;
    std::shared_ptr<Jobs> jobs;
    std::unique_ptr<juce::StreamingSocket> listener;
    std::atomic<bool> listening { false };
    int port = 0;
};

// The tools as MCP lists them (name, description, input schema).
juce::var mcpToolList();
} // namespace ilm
