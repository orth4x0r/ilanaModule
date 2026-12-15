#include "ClaudeChat.h"

#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;

namespace
{
constexpr const char* toolPrefix = "mcp__ilanamodule__";

juce::String env (const char* name) { return juce::SystemStats::getEnvironmentVariable (name, {}); }

// A tool call as one short line: "add_box  filter".
juce::String describeTool (const juce::var& block)
{
    auto name = block["name"].toString();
    if (name.startsWith (toolPrefix)) name = name.fromFirstOccurrenceOf (toolPrefix, false, false);
    const auto& in = block["input"];
    juce::String detail;
    for (auto* key : { "kind", "name", "id" })
        if (in.hasProperty (key) && detail.isEmpty()) detail = in[key].toString();
    if (auto* knobs = in["knobs"].getDynamicObject()) detail = juce::String (knobs->getProperties().size()) + " knobs";
    return detail.isEmpty() ? name : name + "  " + detail;
}
} // namespace

// ------------------------------------------------------------------ ClaudeCode
struct ClaudeCode::Sink
{
    ClaudeCode* owner = nullptr; // message thread only
};

ClaudeCode::ClaudeCode() : juce::Thread ("ilanaModule Claude"), sink (std::make_shared<Sink>()) { sink->owner = this; }

ClaudeCode::~ClaudeCode()
{
    sink->owner = nullptr;
    stop();
    stopThread (8000);
    if (signInProcess != nullptr && signInProcess->isRunning()) signInProcess->kill();
}

juce::File ClaudeCode::workFolder() { return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilanaModule-chat"); }

juce::StringArray ClaudeCode::findCommand()
{
    juce::Array<juce::File> dirs;
   #if JUCE_WINDOWS
    const juce::String separator (";");
   #else
    const juce::String separator (":");
   #endif
    for (auto d : juce::StringArray::fromTokens (env ("PATH"), separator, ""))
    {
        d = d.trim().unquoted();
        if (juce::File::isAbsolutePath (d)) dirs.add (juce::File (d));
    }
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
   #if JUCE_WINDOWS
    dirs.add (home.getChildFile (".local").getChildFile ("bin")); // the native installer (it may not touch PATH)
    if (juce::File::isAbsolutePath (env ("APPDATA"))) dirs.add (juce::File (env ("APPDATA")).getChildFile ("npm"));
    for (auto& d : dirs)
        if (d.getChildFile ("claude.exe").existsAsFile()) return { d.getChildFile ("claude.exe").getFullPathName() };
    for (auto& d : dirs)
    {
        const auto cli = d.getChildFile ("node_modules\\@anthropic-ai\\claude-code\\cli.js");
        if (! d.getChildFile ("claude.cmd").existsAsFile() || ! cli.existsAsFile()) continue;
        juce::Array<juce::File> nodes { d.getChildFile ("node.exe") };
        for (auto& p : dirs) nodes.add (p.getChildFile ("node.exe"));
        if (juce::File::isAbsolutePath (env ("ProgramFiles"))) nodes.add (juce::File (env ("ProgramFiles")).getChildFile ("nodejs\\node.exe"));
        for (auto& n : nodes)
            if (n.existsAsFile()) return { n.getFullPathName(), cli.getFullPathName() };
    }
   #else
    for (auto* extra : { ".local/bin", ".claude/local", ".npm-global/bin" }) dirs.add (home.getChildFile (extra));
    dirs.add (juce::File ("/usr/local/bin"));
    dirs.add (juce::File ("/opt/homebrew/bin"));
    for (auto& d : dirs)
        if (d.getChildFile ("claude").existsAsFile()) return { d.getChildFile ("claude").getFullPathName() };
   #endif
    return {};
}

juce::String ClaudeCode::installCommand()
{
   #if JUCE_WINDOWS
    return "irm https://claude.ai/install.ps1 | iex";
   #else
    return "curl -fsSL https://claude.ai/install.sh | bash";
   #endif
}

juce::String ClaudeCode::systemPrompt()
{
    return "You are inside ilanaModule, ilana's modular synth plugin (boxes on a canvas joined by cables), "
           "talking through a small chat box in the plugin window. Change the patch only with the ilanamodule "
           "tools: get_patch first, list_kinds and describe_kind before you add a box, render_preview to check "
           "what you built (not silent, not clipping). Every change is one undo step for her. Keep replies short "
           "and plain, and answer in the language she writes in (often Spanish).";
}

juce::StringArray ClaudeCode::arguments (const juce::StringArray& program, const juce::String& message,
                                         const juce::String& session, const juce::File& mcpConfig)
{
    juce::StringArray a (program);
    a.add ("-p");
   #if JUCE_WINDOWS
    // (JUCE quotes an argument and escapes its quotes; a backslash just before
    // a quote, or at the end, would break Windows' reading of the line.)
    auto safe = message.replace ("\\\"", "\\ \"");
    if (safe.endsWithChar ('\\')) safe << ' ';
    a.add (safe);
   #else
    a.add (message);
   #endif
    for (auto* s : { "--output-format", "stream-json", "--verbose", "--mcp-config" }) a.add (s);
    a.add (mcpConfig.getFullPathName());
    for (auto* s : { "--strict-mcp-config", "--permission-mode", "dontAsk", "--allowedTools", "mcp__ilanamodule", "--append-system-prompt" }) a.add (s);
    a.add (systemPrompt());
    if (session.isNotEmpty()) { a.add ("--resume"); a.add (session); }
    return a;
}

std::vector<ChatEvent> ClaudeCode::parseLine (const juce::String& line)
{
    std::vector<ChatEvent> out;
    if (! line.trimStart().startsWith ("{")) return out;
    const auto v = juce::JSON::parse (line);
    const auto type = v["type"].toString();
    if (type == "system" && v["subtype"].toString() == "init")
    {
        if (v["session_id"].toString().isNotEmpty()) out.push_back ({ ChatEvent::sessionId, v["session_id"].toString() });
    }
    else if (type == "assistant")
    {
        if (auto* blocks = v["message"]["content"].getArray())
            for (auto& b : *blocks)
            {
                if (b["type"].toString() == "text" && b["text"].toString().trim().isNotEmpty()) out.push_back ({ ChatEvent::reply, b["text"].toString().trim() });
                else if (b["type"].toString() == "tool_use") out.push_back ({ ChatEvent::toolCall, describeTool (b) });
            }
    }
    else if (type == "result")
    {
        if (v["session_id"].toString().isNotEmpty()) out.push_back ({ ChatEvent::sessionId, v["session_id"].toString() });
        if ((bool) v["is_error"] || v["subtype"].toString().startsWith ("error"))
        {
            auto why = v["result"].toString();
            if (why.isEmpty()) why = "Claude stopped (" + v["subtype"].toString() + ")";
            out.push_back ({ ChatEvent::failed, why });
        }
        else out.push_back ({ ChatEvent::done, {} });
    }
    return out;
}

bool ClaudeCode::isSignInError (const juce::String& text)
{
    const auto low = text.toLowerCase();
    for (auto* key : { "auth login", "/login", "not logged in", "not signed in", "log in", "sign in", "failed to authenticate", "authentication", "invalid api key", "oauth" })
        if (low.contains (key)) return true;
    return false;
}

bool ClaudeCode::startSignIn()
{
    const auto prog = program();
    if (prog.isEmpty()) return false;
   #if JUCE_WINDOWS
    // Its own console window (ChildProcess hides consoles): the sign-in
    // shows its link there and opens the browser.
    juce::StringArray rest (prog);
    rest.remove (0);
    rest.add ("auth");
    rest.add ("login");
    juce::String params;
    for (auto& r : rest) params << (r.containsChar (' ') ? r.quoted() : r) << ' ';
    return juce::File (prog[0]).startAsProcess (params.trim());
   #elif JUCE_MAC
    juce::String line;
    for (auto& r : prog) line << r.replace ("'", "'\\''").quoted ('\'') << ' ';
    line << "auth login";
    const auto script = "tell application \"Terminal\"\nactivate\ndo script \"" + line.replace ("\\", "\\\\").replace ("\"", "\\\"") + "\"\nend tell";
    juce::ChildProcess osa;
    return osa.start (juce::StringArray { "osascript", "-e", script }) && osa.waitForProcessToFinish (10000);
   #else
    juce::StringArray args (prog);
    args.add ("auth");
    args.add ("login");
    signInProcess = std::make_unique<juce::ChildProcess>(); // (no console here: it opens the browser itself)
    return signInProcess->start (args, 0);
   #endif
}

juce::String ClaudeCode::readAuthStatus() const
{
    auto args = program();
    if (args.isEmpty()) return {};
    for (auto* a : { "auth", "status", "--json" }) args.add (a);
    juce::ChildProcess status;
    if (! status.start (args, juce::ChildProcess::wantStdOut)) return {};
    auto out = status.readAllProcessOutput();
    status.waitForProcessToFinish (20000);
    return out.trim();
}

bool ClaudeCode::signedIn (const juce::String& statusJson)
{
    const auto v = juce::JSON::parse (statusJson);
    if (! (bool) v["loggedIn"]) return false;
    const auto expires = v["loginExpiresAt"];
    if (expires.isVoid() || expires.isUndefined() || expires.toString().isEmpty()) return true;
    const auto when = expires.isString() ? juce::Time::fromISO8601 (expires.toString()) : juce::Time ((juce::int64) expires);
    return when.toMilliseconds() <= 0 || when > juce::Time::getCurrentTime();
}

bool ClaudeCode::send (const juce::String& message, int mcpPort)
{
    if (isThreadRunning()) return false;
    const auto prog = program();
    if (prog.isEmpty())
    {
        post ({ ChatEvent::failed, "Claude Code isn't installed on this computer." });
        return false;
    }
    auto folder = workFolder();
    folder.createDirectory();
    const auto config = folder.getChildFile ("mcp.json");
    config.replaceWithText ("{\"mcpServers\":{\"ilanamodule\":{\"type\":\"http\",\"url\":\"http://127.0.0.1:" + juce::String (mcpPort) + "/mcp\"}}}");
    pending = arguments (prog, message, session, config);
    lastArguments = pending;
    startThread();
    return true;
}

void ClaudeCode::stop()
{
    signalThreadShouldExit();
    const juce::ScopedLock sl (processLock);
    if (process != nullptr) process->kill();
}

void ClaudeCode::post (ChatEvent e)
{
    juce::MessageManager::callAsync ([s = sink, e]
    {
        auto* owner = s->owner;
        if (owner == nullptr) return;
        if (e.kind == ChatEvent::sessionId) owner->session = e.text;
        if (owner->onEvent) owner->onEvent (e);
    });
}

void ClaudeCode::run()
{
    // (Claude Code runs in the host's folder: changing the folder here would
    // change it for the whole DAW. It may use only ilanaModule's tools.)
    auto child = std::make_unique<juce::ChildProcess>();
    const bool started = child->start (pending, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr);
    if (! started)
    {
        post ({ ChatEvent::failed, "Couldn't start Claude Code (" + pending[0] + ")." });
        return;
    }
    juce::ChildProcess* running = nullptr;
    {
        const juce::ScopedLock sl (processLock);
        process = std::move (child);
        running = process.get();
        if (threadShouldExit()) process->kill();
    }
    std::string bytes;
    juce::StringArray other; // lines that aren't JSON (errors print plain text)
    bool finished = false;
    char chunk[4096];
    for (;;)
    {
        const int n = running->readProcessOutput (chunk, (int) sizeof (chunk));
        if (n <= 0) break;
        bytes.append (chunk, (size_t) n);
        for (auto nl = bytes.find ('\n'); nl != std::string::npos; nl = bytes.find ('\n'))
        {
            const auto line = juce::String::fromUTF8 (bytes.data(), (int) nl).trim();
            bytes.erase (0, nl + 1);
            const auto events = parseLine (line);
            if (events.empty() && line.isNotEmpty() && ! line.startsWith ("{"))
            {
                other.add (line);
                if (other.size() > 6) other.remove (0);
            }
            for (auto& e : events)
            {
                if (finished) continue;
                finished = e.kind == ChatEvent::done || e.kind == ChatEvent::failed;
                post (e);
            }
        }
    }
    const auto code = running->getExitCode();
    {
        const juce::ScopedLock sl (processLock);
        process.reset();
    }
    if (finished) return;
    if (threadShouldExit()) post ({ ChatEvent::done, "Stopped." });
    else post ({ ChatEvent::failed, "Claude Code stopped without an answer (exit " + juce::String ((int) code) + ")"
                                   + (other.isEmpty() ? juce::String() : ":\n" + other.joinIntoString ("\n")) });
}

void ChatTab::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat();
    juce::Path shape;
    shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth() + 8.0f, r.getHeight(), 8.0f); // (square on the window's edge)
    g.setColour (down ? Ui::hover : over ? Ui::raised : Ui::panel);
    g.fillPath (shape);
    g.setColour (over ? accent() : Ui::line);
    g.strokePath (shape, juce::PathStrokeType (1.0f));
    g.setColour (over ? Ui::text : accent());
    g.setFont (font (TextSize::label, true).withKerningFactor (0.12f));
    g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi, r.getCentreX(), r.getCentreY()));
    g.drawText (getButtonText(), juce::Rectangle<float> (r.getHeight(), r.getWidth()).withCentre (r.getCentre()), juce::Justification::centred, false);
}

// ------------------------------------------------------------------ ChatPanel
namespace
{
constexpr int pad = 12, gap = 8;

juce::AttributedString styled (const juce::String& text, bool small, juce::Colour colour)
{
    juce::AttributedString s;
    s.setWordWrap (juce::AttributedString::byWord);
    s.append (text, juce::Font (font (small ? TextSize::label : TextSize::body)), colour);
    return s;
}
} // namespace

struct ChatPanel::Conversation : public juce::Component
{
    explicit Conversation (ChatPanel& p) : panel (p) {}

    struct Placed { juce::Rectangle<float> box; juce::TextLayout layout; Line::Who who; };

    juce::AttributedString textFor (const Line& l) const
    {
        switch (l.who)
        {
            case Line::you:        return styled (l.text, false, Ui::text);
            case Line::claudeText: return styled (l.text, false, Ui::text);
            case Line::toolUse:    return styled (juce::String (juce::CharPointer_UTF8 ("\xc2\xb7 ")) + l.text, true, Ui::text3);
            case Line::problem:    return styled (l.text, false, Ui::accent2);
        }
        return {};
    }

    // Lays the lines out for this width; returns the height they take.
    int layOut (int width)
    {
        placed.clear();
        float y = (float) pad;
        const float full = (float) (width - 2 * pad);
        auto place = [&] (const juce::AttributedString& s, Line::Who who)
        {
            Placed p;
            p.who = who;
            const bool bubble = who == Line::you;
            const float inner = bubble ? full * 0.82f - 16.0f : full;
            p.layout.createLayout (s, inner);
            const float w = bubble ? juce::jmin (inner, p.layout.getWidth() + 1.0f) + 16.0f : full;
            const float h = p.layout.getHeight() + (bubble ? 12.0f : 0.0f);
            const float x = bubble ? (float) pad + full - w : (float) pad;
            if (bubble) p.layout.createLayout (s, w - 16.0f);
            p.box = { x, y, w, h };
            y += h + (who == Line::toolUse ? 3.0f : (float) gap);
            placed.push_back (std::move (p));
        };
        if (panel.lines.empty())
            place (styled ("Ask Claude to build or change this patch: \"a dark pad with slow movement\", "
                           "\"make the bass dirtier\", \"add a reverb after the filter\". It works on the canvas; "
                           "each change is one undo step.", false, Ui::text3), Line::claudeText);
        for (auto& l : panel.lines) place (textFor (l), l.who);
        if (panel.claude.isBusy())
            place (styled ("Claude is working" + juce::String ("...").substring (0, panel.dots + 1), true, accent()), Line::toolUse);
        return (int) std::ceil (y) + pad;
    }

    void paint (juce::Graphics& g) override
    {
        for (auto& p : placed)
        {
            if (p.who == Line::you)
            {
                g.setColour (Ui::raised);
                g.fillRoundedRectangle (p.box, 8.0f);
                p.layout.draw (g, p.box.reduced (8.0f, 6.0f));
            }
            else p.layout.draw (g, p.box);
        }
    }

    ChatPanel& panel;
    std::vector<Placed> placed;
};

ChatPanel::ChatPanel (std::function<int()> mcp) : ensureMcp (std::move (mcp)), conversation (std::make_unique<Conversation> (*this))
{
    view.setViewedComponent (conversation.get(), false);
    view.setScrollBarsShown (true, false);
    view.setScrollBarThickness (8);
    addAndMakeVisible (view);

    input.setMultiLine (true, true);
    input.setReturnKeyStartsNewLine (false);
    input.setTextToShowWhenEmpty ("Message Claude... (Enter sends)", Ui::text3);
    input.setFont (font (TextSize::body));
    input.onReturnKey = [this] { sendMessage (input.getText()); };
    addAndMakeVisible (input);

    setup.setMultiLine (true, true);
    setup.setReadOnly (true);
    setup.setCaretVisible (false);
    setup.setFont (font (TextSize::body));
    setup.setColour (juce::TextEditor::backgroundColourId, Ui::panel);
    setup.setColour (juce::TextEditor::outlineColourId, Ui::line);
   #if JUCE_WINDOWS
    const juce::String shell ("PowerShell");
   #else
    const juce::String shell ("a terminal");
   #endif
    setup.setText ("Claude Code isn't on this computer yet. It uses your Claude plan (no API key).\n\n"
                   "1. Open " + shell + " and paste (COPY puts it on the clipboard):\n\n    " + ClaudeCode::installCommand() + "\n\n"
                   "2. Type  claude  there once and sign in with your Claude account.\n\n"
                   "3. Click CHECK AGAIN.", false);
    addChildComponent (setup);

    for (auto* b : { &sendButton, &newButton, &closeButton, &copyButton, &checkButton }) addAndMakeVisible (*b);
    sendButton.setColour (juce::TextButton::buttonColourId, accent());
    sendButton.setColour (juce::TextButton::textColourOffId, Ui::header);
    sendButton.onClick = [this]
    {
        if (claude.isBusy()) claude.stop();
        else sendMessage (input.getText());
    };
    newButton.setTooltip ("Start a new conversation (Claude forgets this one; the patch stays)");
    newButton.onClick = [this]
    {
        if (claude.isBusy()) return;
        claude.newChat();
        lines.clear();
        resized();
    };
    closeButton.setTooltip ("Close the CLAUDE tab (the conversation stays)");
    closeButton.onClick = [this] { if (onClose) onClose(); };
    copyButton.onClick = [] { juce::SystemClipboard::copyTextToClipboard (ClaudeCode::installCommand()); };
    checkButton.onClick = [this] { recheckInstall(); };

    signInButton.setColour (juce::TextButton::buttonColourId, accent());
    signInButton.setColour (juce::TextButton::textColourOffId, Ui::header);
    signInButton.setTooltip ("Opens Claude's sign-in (a window and your browser); your message goes again once you're in");
    signInButton.onClick = [this] { signIn(); };
    retryButton.setTooltip ("Send the last message again");
    retryButton.onClick = [this] { retry(); };
    addChildComponent (signInButton);
    addChildComponent (retryButton);

    claude.onEvent = [this] (const ChatEvent& e) { received (e); };
    recheckInstall();
}

ChatPanel::~ChatPanel()
{
    *alive = false;
    claude.onEvent = nullptr;
    view.setViewedComponent (nullptr, false);
}

void ChatPanel::recheckInstall()
{
    const bool installed = claude.commandOverride.size() > 0 || ! ClaudeCode::findCommand().isEmpty();
    setup.setVisible (! installed);
    view.setVisible (installed);
    input.setVisible (installed);
    sendButton.setVisible (installed);
    copyButton.setVisible (! installed);
    checkButton.setVisible (! installed);
    resized();
}

void ChatPanel::paint (juce::Graphics& g)
{
    g.fillAll (Ui::header);
    g.setColour (Ui::line);
    g.fillRect (0, 0, 1, getHeight());
    g.setColour (accent());
    g.setFont (font (TextSize::title, true).withKerningFactor (0.04f));
    g.drawText ("CLAUDE", pad, 0, 120, 44, juce::Justification::centredLeft, false);
    g.setColour (Ui::line);
    g.fillRect (0, 43, getWidth(), 1);
}

void ChatPanel::resized()
{
    auto area = getLocalBounds().withTrimmedLeft (1);
    auto head = area.removeFromTop (44).reduced (pad, 8);
    closeButton.setBounds (head.removeFromRight (32));
    head.removeFromRight (6);
    newButton.setBounds (head.removeFromRight (56));
    area.removeFromTop (1);
    if (setup.isVisible())
    {
        auto body = area.reduced (pad);
        auto buttons = body.removeFromBottom (32);
        copyButton.setBounds (buttons.removeFromLeft (80));
        buttons.removeFromLeft (gap);
        checkButton.setBounds (buttons.removeFromLeft (130));
        body.removeFromBottom (gap);
        setup.setBounds (body);
        return;
    }
    auto bottom = area.removeFromBottom (92).reduced (pad, pad);
    if (signInButton.isVisible())
    {
        auto strip = area.removeFromBottom (44).reduced (pad, 6);
        signInButton.setBounds (strip.removeFromLeft (100));
        strip.removeFromLeft (gap);
        retryButton.setBounds (strip.removeFromLeft (110));
    }
    sendButton.setBounds (bottom.removeFromRight (70).withHeight (32).withY (bottom.getBottom() - 32));
    bottom.removeFromRight (gap);
    input.setBounds (bottom);
    view.setBounds (area);
    const int w = juce::jmax (100, view.getWidth() - view.getScrollBarThickness());
    const bool atEnd = view.getViewPositionY() + view.getHeight() >= conversation->getHeight() - 4;
    conversation->setSize (w, juce::jmax (view.getHeight(), conversation->layOut (w)));
    if (atEnd) view.setViewPosition (0, conversation->getHeight());
    conversation->repaint();
}

void ChatPanel::add (Line::Who who, const juce::String& text)
{
    lines.push_back ({ who, text });
    resized();
    view.setViewPosition (0, conversation->getHeight());
}

void ChatPanel::sendMessage (const juce::String& message)
{
    const auto text = message.trim();
    if (text.isEmpty() || claude.isBusy()) return;
    const int port = ensureMcp != nullptr ? ensureMcp() : 0;
    if (port == 0)
    {
        add (Line::problem, "The plugin's MCP server couldn't start (no free port from 7737 up).");
        return;
    }
    add (Line::you, text);
    input.clear();
    lastMessage = text;
    setSignInShown (false);
    if (claude.send (text, port))
    {
        dots = 0;
        startTimer (400);
    }
    updateButtons();
}

void ChatPanel::received (const ChatEvent& e)
{
    switch (e.kind)
    {
        case ChatEvent::sessionId: return;
        case ChatEvent::reply: add (Line::claudeText, e.text); break;
        case ChatEvent::toolCall: add (Line::toolUse, e.text); break;
        case ChatEvent::done: if (e.text.isNotEmpty()) add (Line::toolUse, e.text); break;
        case ChatEvent::failed:
        {
            auto why = e.text;
            if (ClaudeCode::isSignInError (why))
            {
                why << "\nClick SIGN IN below: Claude's sign-in opens (a window and your browser), and your message goes again once you're in. "
                       "(By hand: type  claude auth login  in a terminal.)";
                setSignInShown (true);
            }
            add (Line::problem, why);
            if (! claude.isBusy() && ClaudeCode::findCommand().isEmpty() && claude.commandOverride.isEmpty()) recheckInstall();
            break;
        }
    }
    if (e.kind == ChatEvent::done || e.kind == ChatEvent::failed)
    {
        stopTimer();
        // (the thread posts its last event just before it ends)
        juce::Component::SafePointer<ChatPanel> safe (this);
        juce::Timer::callAfterDelay (150, [safe] { if (safe != nullptr) { safe->updateButtons(); safe->resized(); } });
    }
    updateButtons();
}

void ChatPanel::setSignInShown (bool shown)
{
    if (! shown) waitingForSignIn = false;
    signInButton.setVisible (shown);
    retryButton.setVisible (shown);
    resized();
}

void ChatPanel::signIn()
{
    if (claude.isBusy()) return;
    // What `auth status` says now: an expired login can still read "logged in",
    // so a new sign-in shows as a change.
    statusBefore = claude.readAuthStatus();
    if (! claude.startSignIn())
    {
        add (Line::problem, "Couldn't open Claude's sign-in. Type  claude auth login  in a terminal, then click TRY AGAIN.");
        return;
    }
    add (Line::toolUse, "Sign-in opened: finish it in the browser. Your message goes again once you're in.");
    waitingForSignIn = true;
    signInStarted = juce::Time::getMillisecondCounterHiRes();
    dots = 0;
    startTimer (400);
    updateButtons();
}

void ChatPanel::retry()
{
    if (claude.isBusy() || lastMessage.isEmpty()) return;
    const int port = ensureMcp != nullptr ? ensureMcp() : 0;
    if (port == 0) return;
    setSignInShown (false);
    add (Line::toolUse, "Sending again...");
    if (claude.send (lastMessage, port))
    {
        dots = 0;
        startTimer (400);
    }
    updateButtons();
}

// Every few seconds while the sign-in is open: `auth status` on a worker
// (it starts Claude Code: about a second), back here with the answer.
void ChatPanel::checkSignIn()
{
    if (statusCheckRunning) return;
    if (juce::Time::getMillisecondCounterHiRes() - signInStarted > 10.0 * 60.0 * 1000.0)
    {
        waitingForSignIn = false;
        add (Line::problem, "Still not signed in after 10 minutes. Finish the sign-in, then click TRY AGAIN.");
        return;
    }
    statusCheckRunning = true;
    juce::Component::SafePointer<ChatPanel> safe (this);
    auto program = claude.program();
    auto token = alive;
    juce::Thread::launch ([safe, program, token]
    {
        ClaudeCode probe;
        probe.commandOverride = program;
        const auto status = probe.readAuthStatus();
        juce::MessageManager::callAsync ([safe, token, status]
        {
            if (! *token || safe == nullptr) return;
            safe->statusCheckRunning = false;
            if (! safe->waitingForSignIn) return;
            if (ClaudeCode::signedIn (status) && status != safe->statusBefore)
            {
                safe->waitingForSignIn = false;
                safe->add (Line::toolUse, "Signed in.");
                safe->retry();
            }
        });
    });
}

void ChatPanel::updateButtons()
{
    const bool busy = claude.isBusy();
    sendButton.setButtonText (busy ? "STOP" : "SEND");
    newButton.setEnabled (! busy);
}

void ChatPanel::timerCallback()
{
    dots = (dots + 1) % 3;
    if (waitingForSignIn && dots == 0) checkSignIn(); // (about every 1.2 s)
    if (! claude.isBusy() && ! waitingForSignIn) stopTimer();
    updateButtons();
    resized();
}
} // namespace ilm
