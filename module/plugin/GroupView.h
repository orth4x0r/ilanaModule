// ilanaModule: a foldable group of boxes on the canvas. Open, a frame around
// its boxes with a name tab (drag the tab to move them all, double-click to
// fold). Folded, one card in place of its boxes, with a port for each cable
// that crosses into or out of the group, named after the box and port.
#pragma once

#include "Canvas.h"

namespace ilm
{
class GroupView : public juce::Component, private juce::Timer
{
public:
    // Comment-box tints (Unreal Blueprint style): the group's frame and tab take one.
    struct Swatch { const char* name; uint32_t argb; };
    static const std::vector<Swatch>& palette();
    static juce::Colour tintOf (uint32_t argb);

    static constexpr int tab = 30;
    static constexpr int pad = 18;

    struct Port
    {
        int boxId = 0;
        std::string port;   // a port id, or "param:<knob>" for a mod cable into the group
        juce::String label;
    };

    GroupView (Canvas& canvas, int groupId);

    // Open: around the members (world bounds); folded: a card at the group's x, y.
    void sync (const BoxGroup& group, juce::Rectangle<int> membersBounds, std::vector<Port> inputs, std::vector<Port> outputs);

    int getId() const { return id; }
    bool isFolded() const { return folded; }
    // Folded: where a crossing cable lands (local), or {-1,-1} if not a port of this card.
    juce::Point<float> inputPos (int boxId, const std::string& port) const;
    juce::Point<float> outputPos (int boxId, const std::string& port) const;

    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    juce::Rectangle<float> cardArea() const;
    juce::Rectangle<float> tabArea() const;
    void menu();
    void timerCallback() override;

    Canvas& canvas;
    int id = 0;
    bool folded = false;
    bool split = false;      // a split block (step 2): compiled as one
    juce::String status;     // its build: INTERP, NATIVE, ERROR: ...
    juce::String name;
    juce::Colour tint;
    int count = 0;
    std::vector<Port> ins, outs;
    bool moving = false;
    juce::Point<int> grabOffset, startPos;
};
} // namespace ilm
