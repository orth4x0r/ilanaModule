// ilanaModule: the canvas. Boxes are ilanaSynth cards shrunk to the canvas
// (tinted card, tag, rings, wells), cables run between their ports, and the
// whole thing pans and zooms. Every edit goes through CanvasHost, which owns
// the patch (and the undo history).
#pragma once

#include "Patch.h"
#include "Catalog.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <map>
#include <memory>

namespace ilm
{
struct CanvasHost
{
    virtual ~CanvasHost() = default;
    virtual const Patch& currentPatch() const = 0;
    // A structural edit (undoable). False = refused, the patch stays.
    virtual bool applyEdit (const Patch& next, const juce::String& what) = 0;
    // A knob moving (no rebuild); endKnobGesture makes it one undo step.
    virtual void knobMoved (int moduleId, const std::string& paramId, float value) = 0;
    virtual void knobGestureEnded() = 0;
};

class BoxView;

class Canvas : public juce::Component
{
public:
    explicit Canvas (CanvasHost& host);
    ~Canvas() override;

    // Re-reads the patch: boxes added, removed, moved; knob values.
    void refresh();

    float getZoom() const { return zoom; }
    void setZoom (float z, juce::Point<float> anchorInCanvas);
    void fitAll();
    std::function<void()> onViewChanged;

    // Gestures, also used by tests (all in world coordinates).
    int addBox (const std::string& kind, juce::Point<float> at);
    void removeBox (int id);
    void togglePerNote (int id);
    bool connect (int fromId, const std::string& fromPort, int toId, const std::string& toPort);
    void moveBox (int id, juce::Point<float> to); // and drop-on-cable insert
    void showLibrary (juce::Point<float> worldAt, std::function<void (const std::string&)> picked = {});

    // For BoxView.
    CanvasHost& getHost() { return host; }
    juce::Component& getWorld();
    void portPressed (BoxView& box, int port, bool output, const juce::MouseEvent& e);
    void modPortPressed (BoxView& box, int param, const juce::MouseEvent& e);
    void portDragged (const juce::MouseEvent& e);
    void portReleased (const juce::MouseEvent& e);
    void boxSelected (int id);
    int getSelected() const { return selected; }
    // Where a cable from this output goes: is it per note (strands)?
    bool runsPerNote (int moduleId) const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;
    bool keyPressed (const juce::KeyPress&) override;

    struct World;
private:
    struct DragCable
    {
        bool active = false;
        int boxId = 0, port = 0;
        bool fromOutput = true;
        juce::Point<float> end;
    };

    void updateTransform();
    juce::Point<float> toWorld (juce::Point<float> canvasPoint) const;
    BoxView* boxAt (juce::Point<float> world);
    BoxView* findView (int id);
    int cableAt (juce::Point<float> world, float tolerance) const;
    int handleAt (juce::Point<float> world) const;
    void cableMenu (int cableIndex);
    void finishConnection (juce::Point<float> world);
    juce::Path cablePath (const Cable& c) const;
    juce::Point<float> outputPoint (int id, const std::string& port) const;
    juce::Point<float> inputPoint (int id, const std::string& port) const;

    CanvasHost& host;
    std::unique_ptr<World> world;
    std::map<int, std::unique_ptr<BoxView>> views;
    float zoom = 0.8f;
    juce::Point<float> pan { 20.0f, 20.0f };
    juce::Point<float> panStart;
    bool panning = false;
    int depthCable = -1;
    float depthStart = 0.0f;
    int selected = 0;
    DragCable drag;

    friend struct World;
    friend class BoxView;
};
} // namespace ilm
