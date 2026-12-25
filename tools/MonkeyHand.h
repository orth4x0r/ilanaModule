// A random hand for the UI tests: clicks, double-clicks, right-clicks, drags,
// wheel turns and keys on a window that is really on the desktop, so presses
// go through JUCE's own routing (hover, capture, double-click, menus). The
// same seed gives the same run. A crash prints the last actions; build with
// -DILANA_SANITIZE=address to see where it went wrong.
// Used by ilanaSnapshot --monkey and by ilanaModule's canvas test.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <csignal>
#if JUCE_LINUX
 #include <execinfo.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <functional>
#include <string>
#include <typeinfo>
#include <vector>

class MonkeyHand
{
public:
    MonkeyHand (juce::Component& windowOnDesktop, juce::int64 seed) : window (windowOnDesktop), random (seed)
    {
        lastActions().clear();
        for (int s : { SIGSEGV, SIGABRT, SIGFPE, SIGILL })
            if (std::getenv ("ILANA_MONKEY_NO_HANDLER") == nullptr)
                std::signal (s, onCrash);
    }

    juce::Random& rng() { return random; }
    int steps = 0;

    // One action, and what it set going gets a few milliseconds to run.
    void step()
    {
        ++steps;
        const auto roll = random.nextInt (100);
        const auto at = pickPoint();
        const auto left = juce::ModifierKeys::leftButtonModifier;
        if (roll < 32) click (at, left, 1, "click");
        else if (roll < 40) click (at, left, 2, "double-click");
        else if (roll < 49) click (at, juce::ModifierKeys::rightButtonModifier, 1, "right-click");
        else if (roll < 54)
        {
            static constexpr int held[] { juce::ModifierKeys::altModifier, juce::ModifierKeys::shiftModifier, juce::ModifierKeys::ctrlModifier };
            click (at, left | held[random.nextInt (3)], 1, "modifier-click");
        }
        else if (roll < 81) drag (at);
        else if (roll < 91) wheel (at);
        else key();
        tidy();
        settle (random.nextInt (12) == 0 ? 60 : 3);
    }

    static void note (const std::string& what)
    {
        auto& all = lastActions();
        all.push_back (what);
        if (all.size() > 25) all.pop_front();
        static const bool trace = std::getenv ("ILANA_MONKEY_TRACE") != nullptr;
        if (trace) { std::printf ("  %s\n", what.c_str()); std::fflush (stdout); }
    }
    static void printLast()
    {
        for (auto& a : lastActions()) std::printf ("    %s\n", a.c_str());
        std::fflush (stdout);
    }
    static void settle (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

private:
    static std::deque<std::string>& lastActions() { static std::deque<std::string> all; return all; }
    static void onCrash (int s)
    {
        std::printf ("CRASH (signal %d) after:\n", s);
        printLast();
        std::fflush (stdout);
#if JUCE_LINUX
        void* frames[40]; // (addr2line -Cfe <the test> <the numbers in brackets>)
        backtrace_symbols_fd (frames, backtrace (frames, 40), 1);
#endif
        std::signal (s, SIG_DFL);
        std::raise (s);
    }

    static std::string nameOf (juce::Component* c)
    {
        if (c == nullptr) return "nothing";
        std::string text = typeid (*c).name();
        if (c->getName().isNotEmpty()) text += " \"" + c->getName().toStdString() + "\"";
        return text;
    }

    void collect (juce::Component& c, std::vector<juce::Component*>& all) const
    {
        for (auto* child : c.getChildren())
            if (child->isVisible() && ! child->getBounds().isEmpty())
            {
                all.push_back (child);
                collect (*child, all);
            }
    }

    // Mostly somewhere on a component (small ones count as much as big ones), else anywhere.
    juce::Point<float> pickPoint()
    {
        const auto area = window.getLocalBounds();
        if (random.nextInt (4) != 0)
        {
            std::vector<juce::Component*> all;
            collect (window, all);
            for (int tries = 0; tries < 12 && ! all.empty(); ++tries)
            {
                auto* c = all[(size_t) random.nextInt ((int) all.size())];
                const auto inside = juce::Point<float> (random.nextFloat() * (float) c->getWidth(), random.nextFloat() * (float) c->getHeight());
                const auto p = window.getLocalPoint (c, inside);
                if (area.toFloat().contains (p) && window.getComponentAt (p) == c) return p;
            }
        }
        return { random.nextFloat() * (float) (area.getWidth() - 1), random.nextFloat() * (float) (area.getHeight() - 1) };
    }

    void send (juce::Point<float> at, int mods)
    {
        if (auto* peer = window.getPeer())
        {
            const juce::ModifierKeys keys (mods);
            juce::ModifierKeys::currentModifiers = keys;
            clock = juce::jmax (clock + 8, juce::Time::currentTimeMillis());
            peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, at, keys, 0.0f, 0.0f, clock);
        }
    }

    std::string describe (const char* what, juce::Point<float> at)
    {
        return std::to_string (steps) + " " + what + " " + std::to_string ((int) at.x) + "," + std::to_string ((int) at.y) + " on " + nameOf (window.getComponentAt (at));
    }

    void click (juce::Point<float> at, int mods, int times, const char* what)
    {
        note (describe (what, at));
        const int keysOnly = mods & ~juce::ModifierKeys::allMouseButtonModifiers;
        if (times == 1) clock += 1000; // (not the second half of a double-click)
        send (at, keysOnly);
        for (int i = 0; i < times; ++i)
        {
            send (at, mods);
            if (random.nextInt (4) == 0) settle (2);
            send (at, keysOnly);
        }
        juce::ModifierKeys::currentModifiers = {};
    }

    void drag (juce::Point<float> from)
    {
        const auto area = window.getLocalBounds().toFloat();
        const auto to = random.nextBool() ? pickPoint()
                                          : juce::Point<float> (juce::jlimit (0.0f, area.getWidth() - 1.0f, from.x + random.nextFloat() * 160.0f - 80.0f),
                                                                juce::jlimit (0.0f, area.getHeight() - 1.0f, from.y + random.nextFloat() * 160.0f - 80.0f));
        int mods = juce::ModifierKeys::leftButtonModifier;
        if (random.nextInt (8) == 0) mods |= juce::ModifierKeys::shiftModifier;
        if (random.nextInt (12) == 0) mods |= juce::ModifierKeys::altModifier;
        if (random.nextInt (12) == 0) mods |= juce::ModifierKeys::ctrlModifier;
        const int keysOnly = mods & ~juce::ModifierKeys::allMouseButtonModifiers;
        note (describe ("drag", from) + " to " + std::to_string ((int) to.x) + "," + std::to_string ((int) to.y) + (keysOnly != 0 ? " with keys " + std::to_string (keysOnly) : ""));
        clock += 1000;
        send (from, keysOnly);
        send (from, mods);
        const int moves = 3 + random.nextInt (8);
        for (int i = 1; i <= moves; ++i)
        {
            send (from + (to - from) * ((float) i / (float) moves), mods);
            if (random.nextInt (3) == 0) settle (2);
            if (random.nextInt (60) == 0) press (juce::KeyPress (juce::KeyPress::escapeKey)); // (given up halfway)
        }
        send (to, keysOnly);
        juce::ModifierKeys::currentModifiers = {};
    }

    void wheel (juce::Point<float> at)
    {
        note (describe ("wheel", at));
        const int mods = random.nextInt (5) == 0 ? (int) juce::ModifierKeys::ctrlModifier : 0;
        send (at, mods);
        if (auto* peer = window.getPeer())
        {
            juce::MouseWheelDetails d;
            d.deltaX = random.nextInt (6) == 0 ? random.nextFloat() - 0.5f : 0.0f;
            d.deltaY = random.nextFloat() - 0.5f;
            d.isReversed = false; d.isSmooth = random.nextBool(); d.isInertial = false;
            for (int i = 1 + random.nextInt (3); --i >= 0;)
                peer->handleMouseWheel (juce::MouseInputSource::InputSourceType::mouse, at, clock += 10, d);
        }
        juce::ModifierKeys::currentModifiers = {};
    }

    void press (juce::KeyPress k)
    {
        note (std::to_string (steps) + " key " + k.getTextDescription().toStdString());
        if (auto* peer = window.getPeer()) peer->handleKeyPress (k);
    }

    void key()
    {
        using K = juce::KeyPress;
        const int ctrl = juce::ModifierKeys::ctrlModifier, shift = juce::ModifierKeys::shiftModifier;
        const std::vector<K> keys { K (K::escapeKey), K (K::escapeKey), K (K::deleteKey), K (K::backspaceKey), K (K::returnKey), K (K::tabKey), K (K::upKey), K (K::downKey),
                                    K (K::leftKey), K (K::rightKey), K (K::spaceKey), K ('Z', ctrl, 0), K ('Z', ctrl, 0), K ('Z', ctrl | shift, 0), K ('Y', ctrl, 0),
                                    K ('C', ctrl, 0), K ('V', ctrl, 0), K ('D', ctrl, 0), K ('A', ctrl, 0), K ('G', ctrl, 0), K ('f', 0, 'f'), K ('5', 0, '5'), K ('a', 0, 'a'), K ('-', 0, '-') };
        press (keys[(size_t) random.nextInt ((int) keys.size())]);
    }

    // A window of its own (a file dialog, an alert on the desktop) is closed; the menus and pop-ups inside the window
    // stay for the next action, mostly.
    void tidy()
    {
        auto& desktop = juce::Desktop::getInstance();
        bool foreign = false;
        for (int i = 0; i < desktop.getNumComponents(); ++i)
            if (auto* c = desktop.getComponent (i); c != window.getTopLevelComponent() && c->isVisible() && c->isCurrentlyModal (false)) foreign = true;
        auto* modals = juce::ModalComponentManager::getInstance();
        if (foreign || (modals->getNumModalComponents() > 0 && ++modalFor > 6))
        {
            note (std::to_string (steps) + " (closed " + nameOf (modals->getModalComponent (0)) + ")");
            modals->cancelAllModalComponents();
            settle (5);
            modalFor = 0;
        }
        else if (modals->getNumModalComponents() == 0) modalFor = 0;
    }

    juce::Component& window;
    juce::Random random;
    juce::int64 clock = juce::Time::currentTimeMillis();
    int modalFor = 0;
};
