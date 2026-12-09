// ilanaModule: the canvas. Boxes are ilanaSynth cards shrunk to the canvas
// (tinted card, tag, rings, wells), cables run between their ports, and the
// whole thing pans and zooms. Every edit goes through CanvasHost, which owns
// the patch (and the undo history).
#pragma once

#include "Patch.h"
#include "Catalog.h"

#include <juce_audio_processors/juce_audio_processors.h>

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
    // The plugin's macro knob (0..15), for the Macros box; nullptr = none.
    virtual juce::RangedAudioParameter* macroParam (int) { return nullptr; }
    // A box's live reading for its picture (Meter:: in Module.h); 0 = none.
    virtual float boxMeter (int /*moduleId*/, int /*index*/) { return 0.0f; }
    // A split block's state ("INTERP", "NATIVE", "ERROR: ..."), "" = not a block.
    virtual std::string blockStatus (int /*groupId*/) { return {}; }
    // The status of the compiled block a box runs in (a CODE box): "", "INTERP", "NATIVE" or "ERROR: ...".
    virtual std::string boxStatus (int /*moduleId*/) { return {}; }
    // Note activity: a key held now, and how many note-ons so far (a new one flashes per-note boxes).
    virtual bool keyHeld (int /*note*/) { return false; }
    virtual int noteOnCount() { return 0; }
};

class BoxView;
class GroupView;

class Canvas : public juce::Component
{
public:
    explicit Canvas (CanvasHost& host);
    ~Canvas() override;

    // Re-reads the patch: boxes added, removed, moved; knob values.
    void refresh();
    // One knob's new value (host automation): drawn at once, no sweep.
    void showKnobValue (int moduleId, const std::string& paramId, float value);

    float getZoom() const { return zoom; }
    void setZoom (float z, juce::Point<float> anchorInCanvas);
    // readable: never below the zoom card text stays legible at (opening a
    // patch); the view then starts at the patch's top left.
    void fitAll (bool readable = false);
    std::function<void()> onViewChanged;

    // Gestures, also used by tests (all in world coordinates).
    int addBox (const std::string& kind, juce::Point<float> at);
    void removeBox (int id);
    void togglePerNote (int id);
    // The pill or menu: an effect box asks before it goes PER NOTE (memory).
    void askPerNote (int id);
    bool connect (int fromId, const std::string& fromPort, int toId, const std::string& toPort);
    // CABLE TOOLS: opens the panel for patch.cables[index] (CableToolsPanel).
    void showCableTools (int cableIndex);
    void moveBox (int id, juce::Point<float> to); // and drop-on-cable insert
    void showLibrary (juce::Point<float> worldAt, std::function<void (const std::string&)> picked = {});

    // Foldable groups. Shift-click a box (or shift-drag over boxes) to pick
    // several; group them from a box's menu.
    void togglePicked (int id);
    void setPicked (std::vector<int> ids);
    const std::vector<int>& getPicked() const { return picked; }
    bool isPicked (int id) const;
    int groupBoxes (std::vector<int> ids, const std::string& name = {}); // the new group's id, 0 = refused
    void setFolded (int groupId, bool folded);
    void ungroup (int groupId);
    // Step 2: open a big block as parts (the FM box), or run a group of parts as one compiled block.
    void splitBox (int boxId);
    bool canSplitBox (int boxId) const; // its kind splits, and this box does (an LFO on a random shape doesn't)
    void setGroupSplit (int groupId, bool split);
    bool groupIsAllParts (int groupId) const;
    void renameGroup (int groupId, const std::string& name);
    void setGroupColour (int groupId, uint32_t colour);
    // A box's file (a sample, SF2, SFZ or "factory:N"): an undoable edit.
    void setBoxData (int boxId, const std::string& data);
    // Reroute dots (Blueprint): double-click a cable to add one, drag it,
    // double-click it away. rerouteAt = { cable index, dot index } or -1s.
    void addReroute (int cable, juce::Point<float> world);
    // Every cable on a port (Alt+click): output = from it, else into it.
    void cutPort (int boxId, const std::string& port, bool output);
    std::pair<int, int> rerouteAt (juce::Point<float> world) const;
    // The library: a group saved as a file; a saved group dropped in as a copy.
    bool saveGroupToLibrary (int groupId, std::string& savedAs);
    bool insertSavedGroup (const std::string& name, juce::Point<float> worldAt);
    void moveGroup (int groupId, juce::Point<float> delta);
    void previewGroupMove (int groupId, juce::Point<float> delta); // while dragging (no edit yet)
    int groupOf (int boxId) const; // 0 = none

    // For BoxView.
    CanvasHost& getHost() { return host; }
    // The card under the mouse (0 = none): its cables stay lit, the rest fade.
    void setHoverBox (int id);
    int getHoverBox() const { return hoverBox; }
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
    void paintOverChildren (juce::Graphics&) override;
    // One hint at a time, bottom left, for what's going on now.
    juce::String currentHint() const;
    juce::String shownHint;
    double hintSince = 0.0;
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
        int snapBox = 0;          // port magnet: the port the end snapped to (0 = none)
        std::string snapPort;
    };
    void snapDrag();

    void updateTransform();
    juce::Point<float> toWorld (juce::Point<float> canvasPoint) const;
    BoxView* boxAt (juce::Point<float> world);
    BoxView* findView (int id);
    int cableAt (juce::Point<float> world, float tolerance) const;
    int handleAt (juce::Point<float> world) const;
    void cableMenu (int cableIndex);
    // CABLE TOOLS: the badge a shaped wire wears, and the panel behind it.
    juce::Point<float> badgePoint (const Cable& c) const;
    int badgeAt (juce::Point<float> world) const;
    void finishConnection (juce::Point<float> world);
    juce::Path cablePath (const Cable& c) const;
    juce::Point<float> outputPoint (int id, const std::string& port) const;
    juce::Point<float> inputPoint (int id, const std::string& port) const;
    const BoxGroup* foldedGroupOf (int boxId) const;
    bool hiddenCable (const Cable& c) const; // both ends inside one folded group

    CanvasHost& host;
    std::unique_ptr<World> world;
    std::map<int, std::unique_ptr<BoxView>> views;
    std::map<int, std::unique_ptr<GroupView>> groupViews;
    std::vector<int> picked;
    bool lassoing = false;
    int hoverBox = 0;
    juce::Rectangle<float> lasso;
    float zoom = 0.8f;
    juce::Point<float> pan { 20.0f, 20.0f };
    juce::Point<float> panStart;
    bool panning = false;
    int depthCable = -1;
    int rerouteCable = -1, rerouteIndex = -1; // a reroute dot being dragged
    float depthStart = 0.0f;
    int clickCable = -1, clickStamp = 0; // a plain click on a cable opens its tools
    int selected = 0;
    DragCable drag;

    friend struct World;
    friend class BoxView;
    friend class GroupView;
};
} // namespace ilm
