// ilanaModule: one box on the canvas (ilana's pick "Snap together"): a
// neutral card with its name in the box's own colour, a picture from edge to
// edge, then only the controls that are used; the rest waits behind "+ ...".
// Cards that are snapped together touch, and their touching corners are square
// (Canvas::placeBoxes says which). Sound goes in at the left edge and out at
// the right; the ports show when the mouse is on the card or a cable is dragged.
#pragma once

#include "Canvas.h"
#include "CardPlan.h"
#include "FxPicture.h"
#include "gui/LfoSimView.h"

#include <array>
#include <set>

namespace ilm
{
struct ModArc;
class TextMenu;

class BoxView : public juce::Component,
                public juce::FileDragAndDropTarget,
                private juce::Timer
{
public:
    static constexpr int side = 70;           // room either side of the card for cable ends and port names
    static constexpr int cardWidth = 214;
    static constexpr int wideCardWidth = 232; // 4 knobs in a row (ilana: 4 knobs = one row, not two)
    static constexpr int widestCard = 276;    // ... with long names
    static constexpr int compactWidth = 170;  // a part with no knobs (Blueprint's small pure nodes)
    static constexpr int header = 32;
    static constexpr int pad = 12;            // the text's left edge

    BoxView (Canvas& canvas, const ModuleState& state);
    ~BoxView() override;

    // New values from the patch (and layout, if the kind's look changed).
    void sync (const ModuleState& state);
    // One knob's value from outside (host automation): shown at once, no
    // sweep; a knob under the hand keeps the hand's.
    void showKnob (const std::string& paramId, float value);

    int getId() const { return id; }
    const KindDef& getKind() const { return *kind; }
    // The box's name and colour among the others (OSC 2, FILT ENV): the canvas knows.
    void setIdentity (const juce::String& title, juce::Colour colour);
    const juce::String& getTitle() const { return title; }
    juce::Colour colour() const { return tint; }
    static juce::Colour colourFor (const KindDef& kind); // its kind's colour (the library's dot; one box can have its own)

    juce::Rectangle<float> cardArea() const;
    juce::Rectangle<float> pictureArea() const;
    juce::Point<float> inputPos (int port) const;   // local
    juce::Point<float> outputPos (int port) const;  // local
    int inputAt (juce::Point<float> local) const;
    int outputAt (juce::Point<float> local) const;
    // The knob under a point (a mod cable's target): its param index, or -1.
    int knobAt (juce::Point<float> local) const;
    juce::Point<float> knobCentre (int param) const; // local
    // What moves this box's knobs: each cable's depth in its source's colour
    // (the knob draws it as an arc). A moved knob is always on the card.
    struct Mod { int param = 0; float depth = 0.0f; juce::Colour colour; };
    void setModulated (std::vector<Mod> mods);
    // Where a cable into a knob meets the card: its edge, level with the knob.
    juce::Point<float> modPortPos (int param) const;
    int modPortAt (juce::Point<float> local) const; // param index, or -1
    bool isPerNote() const { return perNote; }
    bool isCompact() const { return kind->params.empty(); }

    // The canvas's layout: how wide the card would be on its own, the width
    // of its stack, extra height for its picture (snapped cards in a row line
    // up), and which edges touch another card.
    int naturalWidth() const { return ownWidth; }
    void setCardWidth (int width);
    int naturalHeight() const { return contentHeight; }
    void setExtraHeight (int extra);
    struct Edges { bool left = false, right = false, above = false, below = false; bool operator== (const Edges&) const = default; };
    void setTouching (Edges now);
    const Edges& getTouching() const { return touching; }
    // Room the labels of its snapped cables take in the header (Canvas paints them).
    void setLabelRoom (float width);

    // The controls asked for with "+ ..."; empty = back to what is used.
    void showSection (const std::string& section);
    void showEverything();
    void hideUnused();
    int numHidden() const { return (int) hiddenParams.size(); }
    std::vector<int> visibleParams() const; // (tests)

    // Level of detail by zoom (the canvas sets it): 0 all, 1 no small text,
    // 2 the title and the picture.
    void setDetail (int level);
    static int detailFor (float zoom) { return zoom < 0.36f ? 2 : zoom < 0.46f ? 1 : 0; }
    int lod = 0;
    // Hover trace: tells the canvas when the mouse is over this card or any of its controls.
    struct Hover : juce::MouseListener
    {
        explicit Hover (BoxView& v) : view (v) {}
        void mouseEnter (const juce::MouseEvent&) override { view.hoverChanged(); }
        void mouseExit (const juce::MouseEvent&) override { view.hoverChanged(); }
        BoxView& view;
    } hover { *this };
    void hoverChanged();
    // Note flash (F4): a new note brightens a PER NOTE card's title; it fades.
    void noteFlash() { if (perNote || kind->id == "notes_in") { flash = 1.0f; repaintHeader(); } }
    void tickFlash() { if (flash > 0.0f) { flash = juce::jmax (0.0f, flash - 0.09f); repaintHeader(); } }
    void keysChanged() { if (kind->id == "notes_in") repaint(); }
    float flash = 0.0f;
    // Broken-signal tell (G2): an effect whose output clips glitches its picture for 150 ms.
    bool showsFx() const { return fxPicture != nullptr; }
    void glitch();
    void paintOverChildren (juce::Graphics&) override;
    double glitchUntil = 0.0;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool hitTest (int x, int y) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    // A box that plays a file (KindDef::takesFile): drop a sample, SF2 or SFZ on it.
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    const std::string& getData() const { return data; }
    void openCode(); // the CODE box's editor

private:
    struct Control;
    // A line of the card: a menu and its amount, one menu, switches, text
    // rows, the knobs' grid, a row of step bars, or the "+ ..." words.
    struct Row
    {
        enum class Kind { pair, menu, switches, text, knobs, steps, words };
        Kind kind = Kind::menu;
        std::vector<int> items; // into controls
        int height = 0;
    };
    struct Word { juce::String text; std::string section; juce::Rectangle<float> area; }; // section "" = the menu of the rest

    void build();
    void makeKnob (Control& c, const ParamDef& def);
    void makeMenu (Control& c, const ParamDef& def);
    void makeSwapMenu();
    void changed (const std::string& paramId, float value); // by hand
    float value (const std::string& paramId) const;
    // Layout: which controls show, their rows, the card's own size.
    void chooseShown();
    bool opInUse (const std::string& paramId) const;
    void layoutCard();
    void updateSize();
    void placeRows();
    void placeWords();
    int gridColumns (int knobs) const;
    int controlFor (const std::string& paramId) const;
    bool isOn() const; // its On switch, if it has one
    void relayoutLater();
    void relayoutIfNeeded();
    void applyDetail();
    void followBank();
    float titleWidth() const;
    juce::Rectangle<float> powerArea() const;
    void repaintHeader() { repaint (cardArea().withHeight ((float) header).getSmallestIntegerContainer()); }
    void hiddenMenu();
    void boxMenu();

    // BoxFiles.cpp
    void paintPicture (juce::Graphics&, juce::Rectangle<float> r);
    void paintTable (juce::Graphics&, juce::Rectangle<float> r);
    void paintSample (juce::Graphics&, juce::Rectangle<float> r);
    void paintDx7 (juce::Graphics&, juce::Rectangle<float> r);
    void paintCode (juce::Graphics&, juce::Rectangle<float> r);
    void fileMenu();
    void dx7Menu();
    juce::String fileName() const;
    void fillVoiceNames();
    juce::Rectangle<float> vectorPad() const;

    bool hasButtonRow() const { return kind->takesFile || kind->id == "code"; }
    std::string codeStatus;
    juce::ComboBox* voiceMenu = nullptr; // the DX7 box's VOICE menu (named after the bank's voices)
    // Env, LFO, MSEG: the value now, a dot on the picture's right edge.
    void timerCallback() override;
    float modNow = 0.0f;
    bool modLive = false;
    bool showsLevel() const { return kind->id == "vca" || kind->id == "out"; } // what comes out, left over right
    bool readLevels(); // true = they moved
    std::array<int, 2> levels {};           // ... 0..200
    std::string data;                       // the box's file (ModuleState::data)
    LfoSimPreview simPreview;               // the LFO's simulated shapes (ilanaSynth's picture)
    double simLastPaint = 0.0;
    juce::TextButton fileButton;            // its name; click: factory sounds or Load
    std::unique_ptr<juce::FileChooser> chooser;

    Canvas& canvas;
    int id = 0;
    const KindDef* kind = nullptr;
    const CardPlan& plan;
    juce::String title;
    juce::Colour tint;
    bool perNote = true;
    std::map<std::string, float> values;
    std::vector<std::unique_ptr<Control>> controls;
    std::unique_ptr<TextMenu> swapMenu;     // an oscillator's kind, beside its title
    int powerControl = -1;                  // an effect's On switch lives in the header
    std::vector<Mod> modulated;
    std::vector<Row> rows;
    std::vector<Word> words;
    int hoverWord = -1;
    std::set<std::string> asked;            // shown because asked for (or once used here)
    std::vector<std::string> hiddenParams;  // waiting behind "+ ..."
    juce::Component fxClip;                 // holds ...
    std::unique_ptr<FxPicture> fxPicture;   // an effect box: ilanaSynth's own FX picture
    int builtBank = 0;                      // the Macros bank the knobs were built for
    int contentHeight = 0, extraHeight = 0, ownWidth = cardWidth, givenWidth = 0;
    int knobCell = 62;                      // a knob and its name
    float labelRoom = 0.0f;
    Edges touching;

    enum class Drag { None, Port, Move, Point, Canvas } dragging = Drag::None;
    int dragPoint = -1; // Vector's pad: 0 = the X/Y dot, 1..8 = a path point
    juce::Point<int> grabOffset;
};
} // namespace ilm
