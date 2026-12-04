#pragma once

// K3: the Modal Engine's parts on its Physical card (the approved mock,
// ilana 2026-12-04: "Approve as drawn"): the part menus, the exciter's
// tabs, the MORPH TO picture, the MODES picture and, with ADVANCED on, the
// EDIT row (the part's modes drawn and dragged, its handle knobs, COPY FROM,
// LOAD..., SAVE..., RESET). OscPage owns one per oscillator and places its
// controls (OscPagePhysical.cpp); everything here reads and edits the
// processor's Modal Engine state (ModalParts.h) as one undo step per gesture.

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>

#include "../PluginProcessor.h"
#include "ModalEngineViews.h"
#include "OwnMenuBox.h"
#include "ParamControls.h"

class ModalEngineCard : private juce::AudioProcessorParameter::Listener
{
public:
    ModalEngineCard (IlanaSynthAudioProcessor& p, int oscIndex, juce::Component& parent, std::function<void (juce::TextButton&)> styleButton);
    ~ModalEngineCard() override;

    // The note the pictures draw a string's ratios at (C3).
    static constexpr double referenceHz = 130.8128;
    // The EDIT row's tabs and the part slot each edits.
    enum Tab { exciterTab = 0, stringTab, bodyATab, bodyBTab };
    static int slotOf (int tab);

    // The header's ADVANCED: its name and a switch, one control.
    struct AdvancedSwitch : juce::Component, juce::SettableTooltipClient
    {
        AdvancedSwitch();
        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseUp (const juce::MouseEvent&) override;
        int idealWidth() const;
        void setOn (bool on);
        std::function<void()> onClick;
        juce::TextButton button; // (drawn as the look-and-feel's switch)
    };

    // The EDIT row's title words: the part's name and its note.
    struct EditTitle : juce::Component
    {
        void set (const juce::String& nameIn, const juce::String& noteIn);
        void paint (juce::Graphics&) override;
        juce::String name, note;
    };

    // Row 1 and 2 (always shown on a Modal Engine card).
    ComboControl stringMenu, exciterBMenu, bodyMenu, bodyBMenu;
    SegmentBar exciterTabs;
    ModalCountBar countBar;
    ModalForceView morphPicture;
    ModalModesView modesPicture;
    ModalLegend legend;
    AdvancedSwitch advanced;
    KnobControl excMorph, bodyMorph; // MORPH TO's EXC MORPH, BODY's MORPH
    // The EDIT row (ADVANCED on).
    SegmentBar editTabs;
    EditTitle editTitle;
    OwnMenuBox copyFrom;
    juce::TextButton loadButton { "LOAD..." }, saveButton { "SAVE..." }, resetButton { "RESET" };
    ModalModesView editor;
    ModalForceView exciterPicture;
    enum Handle { stretch = 0, tilt, spread, ring, pan, oddEven, modes, numHandles };
    std::array<std::unique_ptr<KnobControl>, numHandles> handleKnobs;
    std::array<std::unique_ptr<KnobControl>, 4> exciterKnobs; // FORCE, CONTACT, BOUNCE, NOISE

    // K3b: the EDIT row of a card playing the Modal Piano or Modal Guitar (ADVANCED on): the title, BODY's menu,
    // SAVE BODY..., RESET, the recording's partials and board (read-only, in the editor) and eight knobs on the
    // oscillator's own parameters (the _mp_ kit edits, RING = DECAY, HARDNESS = HAMMER, SIZE).
    ComboControl kitBodyMenu;
    enum KitKnob { kitStretch = 0, kitRing, kitTilt, kitOddEven, kitHardness, kitAttack, kitMorph, kitSize, numKitKnobs };
    std::array<std::unique_ptr<KnobControl>, numKitKnobs> kitKnobs;
    juce::TextButton kitSaveButton { "SAVE BODY..." }, kitResetButton { "RESET" };
    bool isKit() const; // (the oscillator plays the Modal Piano or Modal Guitar)
    std::vector<juce::Component*> kitShown();
    void resetKit();   // every kit knob and BODY back to the recording (one undo step)
    bool saveRecordedBody (const juce::File& file, juce::String& error) const;
    ModalPart recordedPart (bool board) const; // the table's at kitNote
    int kitNote() const { return isGuitar() ? 52 : 60; }
    bool isGuitar() const;

    // Every control the card has (the page hides them all, then shows what the card needs).
    std::vector<juce::Component*> rowComponents();
    std::vector<juce::Component*> editComponents();
    // What the EDIT row shows on its tab (the rest of editComponents stays hidden).
    std::vector<juce::Component*> editShown();
    // The handle knobs the tab shows, in their two rows (the EXCITER tab: its four knobs, two by two).
    std::vector<KnobControl*> knobsShown();

    void setColour (juce::Colour colour);
    // Read the processor again (a part, a menu, a knob changed): the menus' words, the pictures, the knobs.
    void refresh();
    // A key of everything refresh reads, so the page calls it only when something moved.
    juce::String stateKey() const;
    void refreshIfChanged() { if (auto key = stateKey(); key != shownKey) { shownKey = key; refresh(); } }

    int getEditTab() const { return editTab; }
    void setEditTab (int tab);

    // The edits (each one undo step), public for the UI tests.
    void pickBuiltIn (int slot, int choice);
    bool loadPartFile (int slot, const juce::File& file, juce::String& error);
    bool savePartFile (int slot, const juce::File& file, juce::String& error);
    void copyFromPart (int slot, const ModalPart& source);
    void resetPart (int slot);
    void toggleAdvanced();
    // K4: a body from a sound file (ModalFromSound): into the body tab the EDIT row shows (else BODY), ADVANCED on,
    // the editor on it. Now: here and at once (the UI tests); the drop and the menu read and measure the file off the
    // window's thread first.
    bool bodyFromSoundNow (const juce::File& file, juce::String& error);
    void bodyFromSound (const juce::File& file);
    // The menus' entries for a slot: its built-in parts, then the USER files (ids from 1; 0: none).
    juce::PopupMenu partMenu (int slot, bool forCopy, std::vector<std::function<void()>>& actions);

    // Shown in the editor's units: a string's ratios at referenceHz (its fixed Hz as they are).
    std::vector<ModalMode> shownModes (const ModalPart& part) const;

    std::function<void()> onLayoutChange; // ADVANCED switched: the card changes height

private:
    void parameterValueChanged (int index, float value) override;
    void parameterGestureChanged (int index, bool starting) override;

    const ModalPart& playing (int slot) const { return processorRef.modalPartPlaying (osc, slot); }
    std::shared_ptr<const ModalParts::Part> customOf (int slot) const;
    // The slot's copy to edit: its own, or a new one of what it plays now.
    std::shared_ptr<const ModalParts::Part> editable (int slot) const;
    void commit (int slot, ModalPart edited, const ModalParts::Handles& handles, bool isCopy);
    float readParam (const juce::String& suffix) const;
    void setChoice (const juce::String& suffix, int choice);
    void setupPartMenu (ComboControl& menu, int slot);
    void showCopyMenu();
    void chooseLoad();
    void chooseSave();
    void chooseSound();
    int soundSlot() const { return editTab == bodyBTab ? (int) ModalParts::bodyB : (int) ModalParts::bodyA; }
    void applySoundBody (int slot, const ModalPart& part);
    juce::String editName (int slot) const;
    juce::String editNameShort (int slot) const; // (the legend's: an edited copy marked *)
    void syncKnobs();
    void refreshKit();

    IlanaSynthAudioProcessor& processorRef;
    const int osc;
    const juce::String prefix;
    juce::Component& owner;
    juce::Colour colour;
    int editTab = bodyATab;
    bool syncing = false, gestureOpen = false;
    std::array<std::unique_ptr<juce::AudioParameterFloat>, numHandles> handleParams;
    std::array<std::unique_ptr<juce::AudioParameterFloat>, 4> exciterParams;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String shownKey;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true); // (a sound measured off-thread lands only while the card lives)
};
