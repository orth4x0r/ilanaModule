// ilanaModule: one box on the canvas, drawn as an ilanaSynth card: tinted
// card, identity tag, title, the PER NOTE / ONCE pill, a picture of what the
// box does, then its knobs in titled sections (ilanaSynth's card sections),
// each a 3 column grid under its menus.
// Inputs sit on the left edge, outputs on the right, named outside the card.
#pragma once

#include "Canvas.h"
#include "FxPicture.h"
#include "gui/LfoSimView.h"

namespace ilm
{
class BoxView : public juce::Component,
                public juce::FileDragAndDropTarget,
                private juce::Timer
{
public:
    static constexpr int side = 70;      // room either side of the card for port names
    static constexpr int cardWidth = 216;     // 3 knob columns
    static constexpr int wideCardWidth = 284; // 4 knob columns (ilana: 4 knobs = one row, not two)
    static constexpr int compactWidth = 170; // a part with no knobs (Blueprint's small pure nodes)
    static constexpr int header = 38;
    static constexpr int stepRow = 78; // a row of step bars
    static constexpr int picture = 84; // big enough to read (ilana: big graphs)
    static constexpr int knobCell = 64;  // ring + name
    static constexpr int menuRow = 30;
    static constexpr int sectionTitle = 20; // a section's name between rules (ilanaSynth's group label)

    BoxView (Canvas& canvas, const ModuleState& state);
    ~BoxView() override;

    // New values from the patch (and layout, if the kind's look changed).
    void sync (const ModuleState& state);
    // One knob's value from outside (host automation): shown at once, no
    // sweep; a knob under the hand keeps the hand's.
    void showKnob (const std::string& paramId, float value);

    int getId() const { return id; }
    const KindDef& getKind() const { return *kind; }
    static juce::Colour colourFor (const KindDef& kind);
    juce::Colour colour() const { return colourFor (*kind); }

    juce::Rectangle<float> cardArea() const;
    juce::Point<float> inputPos (int port) const;   // local
    juce::Point<float> outputPos (int port) const;  // local
    int inputAt (juce::Point<float> local) const;
    int outputAt (juce::Point<float> local) const;
    // The knob under a point (a mod cable's target): its param index, or -1.
    int knobAt (juce::Point<float> local) const;
    juce::Point<float> knobCentre (int param) const; // local
    // Modulation ports (ilana: cables into knobs get messy): one per knob a
    // cable moves, on the left edge under the inputs, named after the knob.
    // depth = the summed depth of its cables (the knob draws it as an arc).
    void setModulated (const std::vector<std::pair<int, float>>& paramDepths);
    juce::Point<float> modPortPos (int param) const; // local; for a knob without a port, the knob
    int modPortAt (juce::Point<float> local) const;  // param index, or -1
    bool isPerNote() const { return perNote; }
    bool isCompact() const { return kind->params.empty(); }
    int knobColumns() const { return knobCols; }
    bool smallPill() const;
    float modeTextWidth() const; // PER NOTE / ONCE as text
    // Room to the nearest card on each side (the canvas sets it): port names
    // take at most half of it, so two boxes' names never run together.
    void setRooms (int left, int right);
    // Level of detail by zoom (the canvas sets it): 0 all, 1 no text but the
    // big title and knobs, 2 the title and the picture on a family slab.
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
    // Note flash (F4): a new note lights a PER NOTE card's title dot; it fades.
    void noteFlash() { if (perNote || kind->id == "notes_in") { flash = 1.0f; repaint(); } }
    void tickFlash() { if (flash > 0.0f) { flash = juce::jmax (0.0f, flash - 0.09f); repaint(); } }
    void keysChanged() { if (kind->id == "notes_in") repaint(); }
    float flash = 0.0f;
    // Broken-signal tell (G2): an effect whose output clips glitches its picture for 150 ms.
    bool showsFx() const { return fxPicture != nullptr; }
    void glitch();
    void paintOverChildren (juce::Graphics&) override;
    double glitchUntil = 0.0;
    void applyDetail();
    int leftRoom = 100000, rightRoom = 100000;
    // An effect's On switch lives on the card's title dot (accent = on, grey = off).
    int powerControl = -1;
    juce::Rectangle<float> powerArea() const;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool hitTest (int x, int y) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    // A box that plays a file (KindDef::takesFile): drop a sample, SF2 or SFZ on it.
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    const std::string& getData() const { return data; }

private:
    struct Control;
    void build();
    void paintPicture (juce::Graphics&, juce::Rectangle<float> well);
    void measure();
    void relayoutIfNeeded();
    void relayoutLater();
    void followBank();
    int builtBank = 0; // the Macros bank the knobs were built for
    juce::Rectangle<float> pillArea() const;
    float value (const std::string& paramId) const;
    void boxMenu();
    void fileMenu();
    void dx7Menu();
    juce::String fileName() const;
    void fillVoiceNames();
    void paintSample (juce::Graphics&, juce::Rectangle<float> well);
    void paintDx7 (juce::Graphics&, juce::Rectangle<float> well);
    void paintCode (juce::Graphics&, juce::Rectangle<float> well);
    bool hasButtonRow() const;              // a file (takesFile) or the CODE box's EDIT
public:
    void openCode();                        // the CODE box's editor
private:
    std::string codeStatus;
    juce::ComboBox* voiceMenu = nullptr;
    // Env, LFO, MSEG: the value now, a dot on the picture's right edge.
    void timerCallback() override;
    float modNow = 0.0f;
    bool modLive = false;    // the DX7 box's VOICE menu (named after the bank's voices)
    std::string data;                       // the box's file (ModuleState::data)
    LfoSimPreview simPreview;               // the LFO's simulated shapes (ilanaSynth's picture)
    double simLastPaint = 0.0;
    juce::TextButton fileButton;            // its name; click: factory sounds or Load
    std::unique_ptr<juce::FileChooser> chooser;

    Canvas& canvas;
    std::string userLabel; // the box's own name (a split part's: ATTACK, OP 1), else the kind's
    int id = 0;
    const KindDef* kind = nullptr;
    bool perNote = true;
    std::map<std::string, float> values;
    std::vector<std::unique_ptr<Control>> controls;
    std::vector<std::pair<int, float>> modulated;
    int contentHeight = 0;
    void updateSize();
    // The card's sections (KindDef::sections), each with its controls (indices
    // into `controls`), menus first, then knobs three to a row.
    struct Section
    {
        juce::String title;
        std::vector<int> controls;
        juce::Rectangle<int> titleArea;
    };
    std::vector<Section> sections;
    int knobCols = 3; // 4 when the card reads in fewer rows that way
    // Sections laid out in lines: small knob-only sections (up to 4) share a
    // line side by side (ilana: one knob shouldn't take a whole section row).
    std::vector<std::vector<int>> packLines (int cols, int innerW) const;
    struct Control;
    bool pairsWith (const Control& c, int innerW) const;
    int linesHeight (const std::vector<std::vector<int>>& lines, int cols) const;
    bool lineTitled (const std::vector<int>& line) const;
    std::unique_ptr<FxPicture> fxPicture; // an effect box: ilanaSynth's own FX picture
    void layoutSections();
    bool hasPicture = false;

    enum class Drag { None, Port, Move, Point } dragging = Drag::None;
    // Vector: its pad is drawn big and its PATH points (and the X/Y dot) are
    // dragged right on it (ilana's polish list 9: no 16 knobs for the path).
    int pictureH() const { return kind->id == "vector" ? 196 : picture; }
    juce::Rectangle<float> vectorPad() const;
    int dragPoint = -1; // 0 = the X/Y dot, 1..8 = a path point
    juce::Point<int> grabOffset;
};
} // namespace ilm
