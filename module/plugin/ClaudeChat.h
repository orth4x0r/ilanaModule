// The CLAUDE side tab (ilana 2026-12-10: "a connect claude here button" + "a
// little messagebox", "no api", "closed by default, as a side tab"). No API
// key: the box hands each message to Claude Code on this computer (her own
// Claude sign-in, the same as a terminal), headless:
//     claude -p <message> --output-format stream-json --verbose
//            --mcp-config <ilanaModule only> --strict-mcp-config
//            --allowedTools mcp__ilanamodule --permission-mode dontAsk
//            [--resume <session>]
// Claude edits the patch through the plugin's own MCP server (McpServer.h),
// which the box turns on; every edit is an undo step as from the MCP button.
// Claude Code may use only ilanaModule's tools (dontAsk refuses the rest).
// When Claude Code isn't installed the tab shows the install line instead.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace ilm
{
// One piece of Claude Code's stream-json output, as the box shows it.
struct ChatEvent
{
    enum Kind { sessionId, reply, toolCall, done, failed };
    Kind kind;
    juce::String text;
};

// Runs Claude Code, one message at a time, on its own thread; events arrive on
// the message thread through onEvent.
class ClaudeCode : private juce::Thread
{
public:
    ClaudeCode();
    ~ClaudeCode() override;

    // Where Claude Code is (the PATH, then the installers' usual folders: a
    // DAW's PATH often lacks them). Empty when it isn't installed. On Windows
    // an npm install's claude.cmd is run as node + cli.js (never through cmd,
    // which would read the message's % ^ & as commands).
    static juce::StringArray findCommand();
    static juce::String installCommand();
    static juce::String systemPrompt();
    // The command line for one message (the program first).
    static juce::StringArray arguments (const juce::StringArray& program, const juce::String& message,
                                        const juce::String& session, const juce::File& mcpConfig);
    // One stream-json line -> what the box shows (nothing for lines it skips).
    static std::vector<ChatEvent> parseLine (const juce::String& line);

    // Starts a reply; false (and an error event) when busy or not installed.
    bool send (const juce::String& message, int mcpPort);
    void stop();
    bool isBusy() const { return isThreadRunning(); }
    void newChat() { session.clear(); }
    juce::String getSession() const { return session; }

    std::function<void (const ChatEvent&)> onEvent;
    juce::StringArray commandOverride; // tests: a fake claude
    juce::StringArray lastArguments;   // tests

    static juce::File workFolder();

private:
    void run() override;
    void post (ChatEvent e);
    struct Sink;
    std::shared_ptr<Sink> sink;
    juce::StringArray pending;
    juce::String session;
    std::unique_ptr<juce::ChildProcess> process;
    juce::CriticalSection processLock;
};

// The closed tab: a slim strip on the window's right edge, "CLAUDE" upright.
class ChatTab : public juce::Button
{
public:
    ChatTab() : juce::Button ("CLAUDE") { setTooltip ("Claude: ask it to build or change the patch (uses Claude Code on this computer, no API key)"); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

// The panel inside the side tab: the conversation, a message box, SEND/STOP.
class ChatPanel : public juce::Component, private juce::Timer
{
public:
    // ensureMcp turns the MCP server on and returns its port (0 if it can't).
    explicit ChatPanel (std::function<int()> ensureMcp);
    ~ChatPanel() override;
    void paint (juce::Graphics&) override;
    void resized() override;

    void sendMessage (const juce::String& message);
    void recheckInstall();
    bool showsSetup() const { return setup.isVisible(); }
    int numLines() const { return (int) lines.size(); }
    juce::String lineText (int i) const { return lines[(size_t) i].text; }
    ClaudeCode& getClaude() { return claude; }
    juce::TextEditor& getInput() { return input; }
    std::function<void()> onClose;

private:
    struct Line
    {
        enum Who { you, claudeText, toolUse, problem } who;
        juce::String text;
    };
    struct Conversation;
    void timerCallback() override;
    void add (Line::Who who, const juce::String& text);
    void received (const ChatEvent& e);
    void updateButtons();

    std::function<int()> ensureMcp;
    ClaudeCode claude;
    std::vector<Line> lines;
    std::unique_ptr<Conversation> conversation;
    juce::Viewport view;
    juce::TextEditor input, setup;
    juce::TextButton sendButton { "SEND" }, newButton { "NEW" }, closeButton { "X" }, copyButton { "COPY" }, checkButton { "CHECK AGAIN" };
    int dots = 0;
};
} // namespace ilm
