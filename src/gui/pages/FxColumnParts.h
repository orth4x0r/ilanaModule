// The small parts of the FX tab's columns (ilana 2026-12-24, "Build all six"): the chain drawn as one line in the top
// strip, a column's "..." button and the last column's "+ Add effect".
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../IlanaLookAndFeel.h"
#include "PageLook.h"

// Three small dots: a menu of the rest.
class DotsButton : public juce::TextButton
{
public:
    DotsButton() { setWantsKeyboardFocus (false); }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto c = getLocalBounds().toFloat().getCentre();
        g.setColour (over || down || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        for (int i = -1; i <= 1; ++i)
            g.fillEllipse (juce::Rectangle<float> (2.6f, 2.6f).withCentre (c.translated ((float) i * 5.0f, 0.0f)));
    }
};

// A menu's name with its chevron ("Chain"); a dot after it while something in it is on.
class MenuWord : public juce::TextButton
{
public:
    explicit MenuWord (const juce::String& name) : juce::TextButton (name) {}

    int preferredWidth() const { return PageLook::titleWidth (getButtonText(), PageLook::menuSize) + (marked ? 24 : 15); }
    void setMarked (bool shouldBeMarked)
    {
        if (marked == shouldBeMarked)
            return;
        marked = shouldBeMarked;
        if (auto* parent = getParentComponent())
            parent->resized();
        repaint();
    }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto width = (float) PageLook::titleWidth (getButtonText(), PageLook::menuSize);
        const auto left = (float) (getWidth() - preferredWidth()), y = (float) getHeight() * 0.5f;
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (PageLook::menuSize, true));
        g.drawText (getButtonText(), juce::Rectangle<float> (left, 0.0f, width + 2.0f, (float) getHeight()), juce::Justification::centredLeft, false);
        auto x = left + width + 5.0f;
        if (marked)
        {
            g.setColour (IlanaTheme::accent());
            g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ x + 2.5f, y }));
            x += 9.0f;
        }
        PageLook::paintChevron (g, { x + 4.0f, y }, over ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
    }

private:
    bool marked = false;
};

// The columns' view: it slides sideways and says so.
class FxColumnViewport : public juce::Viewport
{
public:
    std::function<void()> onViewMoved;
    void visibleAreaChanged (const juce::Rectangle<int>&) override
    {
        if (onViewMoved != nullptr)
            onViewMoved();
    }
};

// "+ Add effect": the last column's name, as a button.
class FxAddButton : public juce::Button
{
public:
    FxAddButton() : juce::Button ("Add effect")
    {
        setButtonText ("Add effect");
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    int preferredWidth() const { return plusRoom + PageLook::titleWidth (getButtonText()) + Space::s4; }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        g.setColour (over || down ? IlanaTheme::accent() : IlanaTheme::Ui::text);
        const auto c = juce::Point<float> (5.0f, (float) getHeight() * 0.5f); // off-grid
        g.fillRoundedRectangle (juce::Rectangle<float> (10.0f, 1.6f).withCentre (c), 0.8f);
        g.fillRoundedRectangle (juce::Rectangle<float> (1.6f, 10.0f).withCentre (c), 0.8f);
        g.setFont (IlanaTheme::font (PageLook::titleSize, true));
        g.drawText (getButtonText(), getLocalBounds().withTrimmedLeft (plusRoom), juce::Justification::centredLeft, false);
    }

private:
    static constexpr int plusRoom = 15;
};

// The rack as one line: IN, each effect's dot and name in order, OUT. A click on an effect shows its column. In
// parallel the effects stand between two bars; with the patcher on, the cables on PATCH decide, so the line is dashed.
class FxChainLine : public juce::Component,
                    public juce::SettableTooltipClient
{
public:
    struct Node
    {
        int slot = 0;
        juce::String name;
        juce::Colour colour;
        bool off = false;
        bool operator== (const Node& other) const { return slot == other.slot && name == other.name && colour == other.colour && off == other.off; }
    };
    enum class Routing { series, parallel, patcher };

    std::function<void (int)> onPick;

    void setChain (std::vector<Node> newNodes, Routing newRouting)
    {
        if (newNodes == nodes && newRouting == routing)
            return;
        nodes = std::move (newNodes);
        routing = newRouting;
        setTooltip (juce::String ("The chain\n")
                    + (routing == Routing::patcher ? "The effects are wired by the cables on PATCH."
                       : routing == Routing::parallel ? "Every effect hears the input; their outputs are summed."
                                                      : "Each effect feeds the next one, left to right.")
                    + " Click an effect to show it.");
        repaint();
    }

    Routing getRouting() const { return routing; }

    void paint (juce::Graphics& g) override
    {
        const auto y = (float) getHeight() * 0.5f;
        const auto text = [&] (float x, const juce::String& words, float size, juce::Colour colour)
        {
            g.setColour (colour);
            g.setFont (IlanaTheme::font (size, true));
            g.drawText (words, juce::Rectangle<float> (x, 0.0f, widthOf (words, size) + 2.0f, (float) getHeight()), juce::Justification::centredLeft, false);
        };
        const auto link = [&] (float from, float to)
        {
            g.setColour (IlanaTheme::Ui::text3.withAlpha (0.75f));
            if (routing != Routing::patcher)
            {
                g.fillRect (juce::Rectangle<float> (from, y - 0.75f, to - from, 1.5f));
                return;
            }
            const float dashes[] { 3.0f, 3.0f };
            g.drawDashedLine ({ from, y, to, y }, dashes, 2, 1.5f);
        };
        const auto bar = [&] (float x) { g.fillRect (juce::Rectangle<float> (x - 0.75f, y - 8.0f, 1.5f, 16.0f)); };

        const auto m = measure();
        text (0.0f, "IN", endSize, IlanaTheme::Ui::text2);
        link (m.inEnd + m.pad, m.inEnd + m.pad + m.line);
        if (routing == Routing::parallel)
            bar (m.inEnd + m.pad + m.line);
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const auto x = m.starts[i];
            const auto dot = juce::Rectangle<float> (7.2f, 7.2f).withCentre ({ x + 3.6f, y });
            g.setColour (nodes[i].off ? IlanaTheme::Ui::text3 : nodes[i].colour);
            if (nodes[i].off)
                g.drawEllipse (dot.reduced (0.6f), 1.2f);
            else
                g.fillEllipse (dot);
            if (m.named)
                text (x + dotRoom, nodes[i].name, nameSize, nodes[i].off ? IlanaTheme::Ui::text3 : (int) i == hovered ? nodes[i].colour : IlanaTheme::Ui::text);
            if (routing != Routing::parallel)
                link (m.ends[i] + m.pad, m.ends[i] + m.pad + m.line);
        }
        const auto last = nodes.empty() ? m.inEnd : m.ends.back();
        if (routing == Routing::parallel && ! nodes.empty())
        {
            link (last + m.pad, last + m.pad + m.line);
            bar (last + m.pad);
        }
        text (last + 2.0f * m.pad + m.line, "OUT", endSize, IlanaTheme::Ui::text2);
    }

    void mouseMove (const juce::MouseEvent& event) override { setHovered (nodeAt (event.position.x)); }
    void mouseExit (const juce::MouseEvent&) override { setHovered (-1); }
    void mouseUp (const juce::MouseEvent& event) override
    {
        if (const auto node = nodeAt (event.position.x); node >= 0 && onPick != nullptr && getLocalBounds().contains (event.getPosition()))
            onPick (nodes[(size_t) node].slot);
    }

private:
    static constexpr float endSize = 13.7f, nameSize = 14.3f, dotRoom = 12.0f;
    static float widthOf (const juce::String& words, float size) { return juce::GlyphArrangement::getStringWidth (juce::Font (IlanaTheme::font (size, true)), words); }

    struct Measure
    {
        std::vector<float> starts, ends;
        float inEnd = 0.0f, pad = 8.0f, line = 16.0f;
        bool named = true;
    };

    // The names while they fit, then shorter lines, then the dots alone.
    Measure measure() const
    {
        Measure m;
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            m = {};
            m.named = attempt < 2;
            m.pad = attempt == 0 ? 8.0f : attempt == 3 ? 3.0f : 5.0f;
            m.line = attempt == 0 ? 16.0f : attempt == 3 ? 5.0f : 8.0f;
            m.inEnd = widthOf ("IN", endSize);
            const auto step = routing == Routing::parallel ? m.pad + m.pad * 0.5f : 2.0f * m.pad + m.line;
            auto x = m.inEnd + 2.0f * m.pad + m.line;
            for (const auto& node : nodes)
            {
                m.starts.push_back (x);
                x += m.named ? dotRoom + widthOf (node.name, nameSize) : 7.2f;
                m.ends.push_back (x);
                x += step;
            }
            if (nodes.empty() || m.ends.back() + 2.0f * m.pad + m.line + widthOf ("OUT", endSize) <= (float) getWidth())
                break;
        }
        return m;
    }

    int nodeAt (float x) const
    {
        const auto m = measure();
        for (size_t i = 0; i < nodes.size(); ++i)
            if (x >= m.starts[i] - 4.0f && x <= m.ends[i] + 4.0f)
                return (int) i;
        return -1;
    }

    void setHovered (int node)
    {
        if (node == hovered)
            return;
        hovered = node;
        setMouseCursor (node >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }

    std::vector<Node> nodes;
    Routing routing = Routing::series;
    int hovered = -1;
};
