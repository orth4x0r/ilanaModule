#include "SeqPage.h"
#include "../ConfirmOverlay.h"

#include "PageHelpers.h"

void ClipDragButton::mouseDrag (const juce::MouseEvent& event)
{
    WordButton::mouseDrag (event);

    if (dragging || event.getDistanceFromDragStart() < 6 || makeFile == nullptr)
        return;

    dragging = true;
    justDragged = true;

    if (const auto file = makeFile(); file.existsAsFile())
        juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this);
}

void ClipDragButton::mouseDown (const juce::MouseEvent& event)
{
    dragging = justDragged = false;
    WordButton::mouseDown (event);
}

void ClipDragButton::mouseEnter (const juce::MouseEvent& event)
{
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    WordButton::mouseEnter (event);
}

namespace
{
constexpr std::array<const char*, 4> engineIds { "arp_on", "euc_on", "pseq_on", "clip_on" };
constexpr std::array<const char*, 4> engineNames { "ARP", "EUCLID", "PROB SEQ", "CLIP" };
constexpr int cardDial = 38;
} // namespace

SeqPage::SeqPage (IlanaSynthAudioProcessor& p, Part partIn)
    : part (partIn),
      step1 (p, 0, IlanaTheme::accent(), true),
      step2 (p, 1, juce::Colour (0xff35c8ff)),
      processorRef (p),
      arpLanes (p, arpColour()),
      arpMode (p.apvts, "arp_mode", "MODE"),
      arpDiv (p.apvts, "arp_div", "RATE"),
      arpOctaves (p.apvts, "arp_octaves", "OCTAVES", arpColour(), false),
      arpGate (p.apvts, "arp_gate", "GATE", arpColour(), false),
      arpChance (p.apvts, "arp_chance", "CHANCE", arpColour(), false),
      // GENERATE's scale is SNAP TO KEY's KEY (review 6, I6-30): not the
      // tuning's Scala scale.
      genScale (p.apvts, "gen_scale", "KEY"),
      genRoot (p.apvts, "gen_root", "ROOT"),
      genSnap (p.apvts, "gen_snap", "SNAP PLAYED"),
      sprayOn (p.apvts, "spray_on", "ON"),
      // Each in its own box (STRUM, SPRAY), so both are DIRECTION: the
      // strum's order, the spray's side of the played note.
      sprayDirection (p.apvts, "spray_direction", "DIRECTION"),
      sprayStrum (p.apvts, "spray_strum", "DIRECTION"),
      engineTabs ({ "Arp", "Euclid", "Prob seq", "Clip" }, { arpColour(), euclidColour(), pseqColour(), clipColour() }, false),
      euclidDisplay (p, euclidColour()),
      eucTarget (p.apvts, "euc_target", "TARGET"),
      eucDiv (p.apvts, "euc_div", "RATE"),
      eucSteps (p.apvts, "euc_steps", "STEPS", euclidColour(), false),
      eucHits (p.apvts, "euc_hits", "HITS", euclidColour(), false),
      eucRotate (p.apvts, "euc_rotate", "ROTATE", euclidColour(), false),
      eucGate (p.apvts, "euc_gate", "GATE", euclidColour(), false),
      pseqEditor (p, pseqColour()),
      pseqDiv (p.apvts, "pseq_div", "RATE"),
      // STEPS, as the arp's (review 7, I7-29).
      pseqLength (p.apvts, "pseq_length", "STEPS", pseqColour(), false),
      pseqGate (p.apvts, "pseq_gate", "GATE", pseqColour(), false),
      clipEditor (p, clipColour()),
      clipIndex (p.apvts, "clip_index", "SLOT"),
      clipMode (p.apvts, "clip_mode", "MODE"),
      clipBars (p, "LENGTH"),
      clipGrid (clipEditor, "GRID"),
      arpSteps (p.apvts, "arp_steps", "STEPS", arpColour(), false),
      noteChain (p, IlanaTheme::accent()),
      scaleSwitch (p, "gen_scale", 1, "SNAP TO KEY"),
      strumSwitch (p, "spray_strum", 1, "STRUM"),
      scaleKeys (p),
      clipZoom (clipEditor, "ZOOM")
{
    setOpaque (true); // paint() covers every pixel (paintPageBackground first); the editor skips its ground under it
    // (Each GENERATE box in its own colour: STRUM's and SPRAY's rings, UI review 31, item 40.)
    sprayCount = std::make_unique<KnobControl> (p.apvts, "spray_count", "NOTES", SeqColours::spray(), false);
    sprayRange = std::make_unique<KnobControl> (p.apvts, "spray_range", "RANGE", SeqColours::spray(), false);
    spraySpread = std::make_unique<KnobControl> (p.apvts, "spray_spread", "SPREAD", SeqColours::spray(), false);
    strumTime = std::make_unique<KnobControl> (p.apvts, "spray_strum_time", "TIME", SeqColours::strum(), false);
    // Not a second bare CHANCE on the page (the arp has one).
    sprayChance = std::make_unique<KnobControl> (p.apvts, "spray_chance", "CHANCE", SeqColours::spray(), false);
    sprayVelocity = std::make_unique<KnobControl> (p.apvts, "spray_velocity", "VELOCITY", SeqColours::spray(), false);
    // One look: rings with their names below, menus as words, small switches that light in the accent.
    for (auto* knob : { sprayCount.get(), sprayRange.get(), spraySpread.get(), sprayChance.get(), sprayVelocity.get(), strumTime.get(),
                        &arpSteps, &arpGate, &arpOctaves, &arpChance, &eucSteps, &eucGate, &eucHits, &eucRotate, &pseqLength, &pseqGate })
        PageLook::styleDial (*knob, cardDial);
    for (auto* menu : { &arpDiv, &arpMode, &eucDiv, &eucTarget, &pseqDiv, &genRoot, &genScale, &sprayStrum, &sprayDirection, &clipIndex, &clipMode })
        PageLook::styleMenu (*menu, true, 15.3f);
    sprayStrum.setLabelText ({}); // (its card's one menu)
    PageLook::styleSwitch (genSnap);
    PageLook::styleSwitch (sprayOn);
    scaleSwitch.setBare();
    strumSwitch.setBare();
    for (size_t engine = 0; engine < engineSwitches.size(); ++engine)
    {
        engineSwitches[engine] = std::make_unique<ChoiceSwitch> (p, engineIds[engine], 1, engineNames[engine]);
        engineSwitches[engine]->setBare();
        addAndMakeVisible (*engineSwitches[engine]);
    }
    addAndMakeVisible (scaleKeys);
    engineTabs.setFlat (PageLook::noteSize, true);
    for (auto* display : std::initializer_list<juce::Component*> { &arpLanes, &euclidDisplay, &pseqEditor, &clipEditor })
        display->getProperties().set ("well", "foot");
    clipBars.setBare();
    clipGrid.setBare();
    clipZoom.setBare();
    addAll (*this, arpChance, genScale, genRoot, genSnap, sprayOn, sprayDirection,
            *sprayCount, *sprayRange, *spraySpread, *sprayChance, *sprayVelocity, sprayStrum, *strumTime);

    // The Generative card: ARP, EUCLID and PROB SEQ share one card.
    addAll (*this, engineTabs, euclidDisplay, eucTarget, eucDiv, eucSteps, eucHits, eucRotate, eucGate,
            pseqEditor, pseqDiv, pseqLength, pseqGate, clipEditor, clipIndex, clipMode, clipBars,
            clipGrid, clipImport, clipExport, clipPrint, clipDraw);
    // One gate for SNAP TO KEY and STRUM: their switches do "off", so
    // the menus beside them list only what is on (review 9, S9-9).
    for (auto* control : { &genScale, &sprayStrum })
    {
        juce::Component::SafePointer<juce::ComboBox> box (&control->getComboBox());
        control->setPopupOverride ([box]
        {
            if (box == nullptr)
                return;

            juce::PopupMenu menu;
            for (int i = 1; i < box->getNumItems(); ++i)
                menu.addItem (box->getItemId (i), box->getItemText (i), true, box->getSelectedItemIndex() == i);
            MenuLook::show (menu, IlanaTheme::menuOptions (box.getComponent()).withMinimumWidth (box->getWidth()),
                                [box] (int id)
                                {
                                    if (id > 0 && box != nullptr)
                                        box->setSelectedId (id, juce::sendNotificationSync);
                                });
        });
    }
    clipImport.setButtonText ("Import MIDI");
    clipImport.setTooltip ("Import MIDI\nReads the first track with notes of a .mid file into the chosen clip, "
                           "replacing its notes. The clip's length becomes the file's, in whole bars.");
    clipImport.onClick = [this] { importMidiFile(); };
    clipExport.setButtonText ("Export MIDI");
    clipExport.setTooltip ("Export MIDI\nDrag this onto a MIDI track in your DAW to drop the chosen clip there, or click to save "
                           "it as a .mid file (the clip's own length and notes, 120 BPM). A .mid dropped on this page imports.");
    clipExport.onClick = [this]
    {
        if (! std::exchange (clipExport.justDragged, false))
            exportMidiFile();
    };
    clipExport.makeFile = [this] { return writeClipForDrag(); };
    clipPrint.setButtonText ("Print to clip");
    clipPrint.setTooltip (printTooltip (true));
    clipPrint.onClick = [this] { printToClip(); };
    clipQuantise.setButtonText ("Quantise");
    clipQuantise.setTooltip ("Quantise\nMoves the selected notes' starts (every note's, with none selected) to the nearest "
                             "GRID line, in one undo step. Q in the roll does the same.");
    clipQuantise.onClick = [this] { clipEditor.quantise(); };
    clipExpand.setButtonText ("Expand");
    clipExpand.setTooltip ("Expand\nGives the piano roll the page: the cards under it make way until you collapse it again.");
    clipExpand.onClick = [this] { setClipExpanded (! clipExpanded); };
    clipDraw.setButtonText ("Draw");
    clipDraw.setCentred();
    clipDraw.setTooltip ("Draw (D)\nA click on empty space places a note (at the last length used); a drag paints a run "
                         "of them along the GRID, at the pointer's pitch. Alt+drag stretches the placed note instead. "
                         "Off: double-click places a note and a drag selects.");
    clipDraw.setClickingTogglesState (true);
    clipDraw.onClick = [this] { clipEditor.setDrawMode (clipDraw.getToggleState()); };
    clipEditor.onDrawModeChanged = [this] (bool on) { clipDraw.setToggleState (on, juce::dontSendNotification); };
    clipDraw.setToggleState (clipEditor.isDrawMode(), juce::dontSendNotification);
    addAll (*this, arpSteps, noteChain, scaleSwitch, strumSwitch, clipZoom, clipQuantise, clipExpand);
    noteChain.onOpenEngine = [this] (int engine) { engineTabs.setSelected (engine, true); };
    engineTabs.onSelect = [this] (int) { showEngineTab(); };
    addAndMakeVisible (step1);
    addAndMakeVisible (step2);

    // Each step row can edit any of the four LFOs.
    for (int row = 0; row < 2; ++row)
    {
        for (int lfo = 0; lfo < IlanaSynthAudioProcessor::numLfos; ++lfo)
        {
            auto& button = lfoButtons[(size_t) row][(size_t) lfo];
            button.setButtonText ("LFO " + juce::String (lfo + 1));
            button.setClickingTogglesState (true);
            button.setRadioGroupId (100 + row);
            IlanaTheme::makePill (button, IlanaSynthAudioProcessor::lfoColour (lfo));
            button.setTooltip ("Edit the steps of LFO " + juce::String (lfo + 1) + " in this row");
            button.onClick = [this, row, lfo]
            {
                if (lfoButtons[(size_t) row][(size_t) lfo].getToggleState())
                    showLfo (row, lfo);
            };
            addAndMakeVisible (button);
        }
    }

    // A row whose LFO plays another shape offers to switch it to Steps
    // (UI review 4, S21): one click, one undo step.
    for (int row = 0; row < 2; ++row)
    {
        auto& button = useButtons[(size_t) row];
        button.onClick = [this, row] { useSteps (row); };
        addChildComponent (button);
    }

    showLfo (0, 0);
    showLfo (1, 1);

    addAll (*this, arpLanes, arpMode, arpDiv, arpOctaves, arpGate);

    // Open on whichever part of the card is switched on.
    engineTabs.setSelected (readOn ("pseq_on") ? 2 : readOn ("euc_on") ? 1 : readOn ("clip_on") ? 3 : 0, false);
    updateEngineSwitches();
    showEngineTab();

    if (part == Part::notes)
    {
        for (auto* control : std::initializer_list<juce::Component*> { &step1, &step2 })
            control->setVisible (false);

        for (auto& row : lfoButtons)
            for (auto& button : row)
                button.setVisible (false);
    }
    else
    {
        for (auto* control : std::initializer_list<juce::Component*> {
                 &engineTabs, &euclidDisplay, &eucTarget, &eucDiv, &eucSteps, &eucHits, &eucRotate, &eucGate,
                 &pseqEditor, &pseqDiv, &pseqLength, &pseqGate, &clipEditor, &clipIndex, &clipMode, &clipBars,
                 &clipGrid, &clipImport, &clipExport, &clipPrint, &clipDraw, &arpLanes, &arpMode, &arpDiv,
                 &arpOctaves, &arpGate, &arpChance, &genScale, &genRoot, &genSnap, &sprayOn, &sprayDirection, &sprayStrum,
                 sprayCount.get(), sprayRange.get(), spraySpread.get(), sprayChance.get(), sprayVelocity.get(), strumTime.get(),
                 &arpSteps, &noteChain, &scaleSwitch, &strumSwitch, &clipZoom, &clipQuantise, &clipExpand, &scaleKeys })
            control->setVisible (false);
        for (auto& engineSwitch : engineSwitches)
            engineSwitch->setVisible (false);
    }

    // What doesn't act right now dims (one rule for every page: UI review
    // 4, V26): the arp's settings while it is off or PROB SEQ plays
    // instead (its lanes step back by themselves); each engine's settings
    // while it is off; the spray's while SPRAY is off; ROOT and SNAP
    // PLAYED while there is no key (ROOT still tunes the sympathetic
    // strings). The clip's editing tools stay lit: they edit the clip
    // whether it plays or not.
    const auto arpPlays = [this] { return readOn ("arp_on") && ! readOn ("pseq_on"); };
    for (juce::Component* control : { static_cast<juce::Component*> (&arpMode), static_cast<juce::Component*> (&arpDiv),
                                      static_cast<juce::Component*> (&arpOctaves), static_cast<juce::Component*> (&arpGate),
                                      static_cast<juce::Component*> (&arpChance), static_cast<juce::Component*> (&arpSteps) })
        effectRules.add (*control, arpPlays, "the ARP isn't playing (it is off, or PROB SEQ plays instead)");
    for (juce::Component* control : { static_cast<juce::Component*> (&eucTarget), static_cast<juce::Component*> (&eucDiv),
                                      static_cast<juce::Component*> (&eucSteps), static_cast<juce::Component*> (&eucHits),
                                      static_cast<juce::Component*> (&eucRotate), static_cast<juce::Component*> (&eucGate) })
        effectRules.add (*control, effectRules.isOn ("euc_on"), "EUCLID is off");
    for (juce::Component* control : { static_cast<juce::Component*> (&pseqDiv), static_cast<juce::Component*> (&pseqLength),
                                      static_cast<juce::Component*> (&pseqGate) })
        effectRules.add (*control, effectRules.isOn ("pseq_on"), "the sequencer is off");
    effectRules.add (clipMode, effectRules.isOn ("clip_on"), "CLIP is off");
    effectRules.add (*strumTime, effectRules.choiceIsNot ("spray_strum", 0), "STRUM is off");
    for (juce::Component* control : { static_cast<juce::Component*> (&sprayDirection), static_cast<juce::Component*> (sprayCount.get()),
                                      static_cast<juce::Component*> (sprayRange.get()), static_cast<juce::Component*> (spraySpread.get()),
                                      static_cast<juce::Component*> (sprayChance.get()), static_cast<juce::Component*> (sprayVelocity.get()) })
        effectRules.add (*control, effectRules.isOn ("spray_on"), "SPRAY is off");
    const auto hasScale = effectRules.choiceIsNot ("gen_scale", 0);
    const auto tunesStrings = [this] { return readOn ("sym_on") && ! readOn ("sym_manual"); };
    effectRules.add (scaleKeys, hasScale, "SNAP TO KEY is off");
    effectRules.add (genSnap, hasScale, "SNAP TO KEY is off");
    effectRules.add (genScale, [hasScale, tunesStrings] { return hasScale() || tunesStrings(); }, "SNAP TO KEY is off");
    effectRules.add (sprayStrum, effectRules.choiceIsNot ("spray_strum", 0), "STRUM is off");
    effectRules.add (genRoot, [hasScale, tunesStrings] { return hasScale() || tunesStrings(); }, "SNAP TO KEY is off");

    startTimerHz (8);
}

void SeqPage::paint (juce::Graphics& g)
{
    IlanaTheme::paintPageBackground (g, getLocalBounds());

    if (part == Part::modulators)
    {
        // Two step rows, A and B, each tagged in the colour of the LFO it
        // edits; the subtitle says whether that LFO plays its steps.
        const auto stepNote = [this] (int lfo)
        {
            return playsSteps (lfo) ? juce::String ("LFO ") + juce::String (lfo + 1) + " plays these steps"
                                    : juce::String ("LFO ") + juce::String (lfo + 1) + " isn't playing these";
        };
        // The pills, and the Use button left of them while it shows.
        const auto pillsWidth = [this] (int rowIndex)
        {
            auto left = 100000;
            for (auto& button : lfoButtons[(size_t) rowIndex])
                if (button.isVisible())
                    left = juce::jmin (left, button.getX());
            if (useButtons[(size_t) rowIndex].isVisible())
                left = juce::jmin (left, useButtons[(size_t) rowIndex].getX());
            return left < 100000 ? stepTitle1.getRight() - left + 12 : 0;
        };
        IlanaTheme::paintCardHeader (g, stepTitle1, "STEPS A", stepNote (step1.getLfoIndex()),
                                     IlanaSynthAudioProcessor::lfoColour (step1.getLfoIndex()), pillsWidth (0));
        IlanaTheme::paintCardHeader (g, stepTitle2, "STEPS B", stepNote (step2.getLfoIndex()),
                                     IlanaSynthAudioProcessor::lfoColour (step2.getLfoIndex()), pillsWidth (1));
        return;
    }

    using namespace PageLook;
    paintPanel (g, patternCard, "PATTERN");
    if (engineCard.isEmpty())
        return;

    // Each card's name in its colour while its part is on.
    const auto tab = juce::jlimit (0, 3, engineTabs.getSelected());
    const auto name = [&g] (juce::Rectangle<int> card, const juce::String& title, juce::Colour colour, bool on)
    {
        paintPanel (g, card, title, on ? colour : IlanaTheme::Ui::text2);
    };
    name (engineCard, engineNames[(size_t) tab], tab == 1 ? euclidColour() : tab == 2 ? pseqColour() : tab == 3 ? clipColour() : arpColour(), readOn (engineIds[(size_t) tab]));
    name (snapCard, "SNAP TO KEY", SeqColours::snap(), scaleSwitch.isOn());
    name (strumCard, "STRUM", SeqColours::strum(), strumSwitch.isOn());
    name (sprayCard, "SPRAY", SeqColours::spray(), readOn ("spray_on"));
    paintNote (g, "Snap played keys", snapWords, juce::Justification::centredLeft, scaleSwitch.isOn() ? IlanaTheme::Ui::text2 : IlanaTheme::Ui::text3);
}

void SeqPage::resized ()
{
    if (part == Part::notes)
    {
        layoutNotes (PageLook::cards (getLocalBounds()));
        return;
    }

    auto area = getLocalBounds().reduced (12);

    // Each row's LFO buttons at the right of its header, like a card's tabs.
    const auto layoutPicker = [this] (int rowIndex, juce::Rectangle<int> header)
    {
        auto& buttons = lfoButtons[(size_t) rowIndex];
        auto count = 0;

        for (int lfo = 0; lfo < IlanaSynthAudioProcessor::numLfos; ++lfo)
            count += buttons[(size_t) lfo].isVisible() ? 1 : 0;

        const auto width = juce::jmin (60, header.getWidth() / 2 / juce::jmax (1, count));
        auto strip = header.removeFromRight (width * count).reduced (0, 3);

        for (auto& button : buttons)
            if (button.isVisible())
                button.setBounds (strip.removeFromLeft (width).reduced (2, 0));

        header.removeFromRight (8);
        auto& use = useButtons[(size_t) rowIndex];
        const auto useWidth = juce::GlyphArrangement::getStringWidthInt (IlanaTheme::font (IlanaTheme::TextSize::body, true),
                                                                          use.getButtonText()) + 24;
        use.setBounds (header.removeFromRight (useWidth).reduced (0, 3));
    };

    // (The patch's MSEG is edited with the LFOs, where it shows while used.)
    const auto stepHeight = (area.getHeight() - 8) / 2;

    auto row = area.removeFromTop (stepHeight);
    stepTitle1 = row.removeFromTop (26).withTrimmedLeft (12);
    layoutPicker (0, stepTitle1);
    step1.setBounds (row);

    area.removeFromTop (8);
    row = area;
    stepTitle2 = row.removeFromTop (26).withTrimmedLeft (12);
    layoutPicker (1, stepTitle2);
    step2.setBounds (row);
}

void SeqPage::layoutNotes (juce::Rectangle<int> area)
{
    using namespace PageLook;
    const auto tab = engineTabs.getSelected();
    const auto expanded = generateFolded();
    auto cardsRow = expanded ? juce::Rectangle<int>() : area.removeFromBottom (165);
    if (! expanded)
        area.removeFromBottom (gap);
    patternCard = area;

    // The title line: the engines, then the note path or the clip's tools.
    const auto line = titleLine (patternCard);
    engineTabs.setBounds (line.getX() + titleWidth ("PATTERN") + Space::s8, line.getCentreY() - 10, engineTabs.getIdealWidth(), 20);
    noteChain.setVisible (tab != 3 && part == Part::notes);
    noteChain.setBounds (line.withLeft (engineTabs.getRight() + Space::s16));
    auto right = line.getRight();
    const auto tool = [&] (juce::Component& control, int width, int space)
    {
        right -= width;
        control.setBounds (right, line.getY(), width, line.getHeight());
        right -= space;
    };
    tool (clipExpand, clipExpand.preferredWidth(), Space::s16);
    tool (clipQuantise, clipQuantise.preferredWidth(), Space::s12);
    tool (clipDraw, clipDraw.preferredWidth() + 14, Space::s12);
    tool (clipZoom, 76, Space::s16);
    tool (clipGrid, menuWidth (clipGrid.getComboBox()), 0);

    const auto picture = patternCard.withTrimmedTop (header);
    for (auto* display : std::initializer_list<juce::Component*> { &arpLanes, &euclidDisplay, &pseqEditor, &clipEditor })
        display->setBounds (picture);

    layoutCards (cardsRow);
}

void SeqPage::layoutCards (juce::Rectangle<int> row)
{
    using namespace PageLook;
    const auto shown = ! row.isEmpty() && part == Part::notes;
    const auto tab = juce::jlimit (0, 3, engineTabs.getSelected());
    for (auto* control : generateControls())
        control->setVisible (shown);
    for (int engine = 0; engine < 4; ++engine)
        engineSwitches[(size_t) engine]->setVisible (shown && engine == tab);
    for (auto* control : std::initializer_list<juce::Component*> { &clipIndex, &clipMode, &clipBars, &clipImport, &clipExport, &clipPrint })
        control->setVisible (shown && tab == 3);
    if (! shown)
    {
        engineCard = snapCard = strumCard = sprayCard = {};
        return;
    }

    // Four cards as wide as what they hold: 330, 196, 150 and 323 of the page's 999.
    const auto room = row.getWidth() - 3 * gap;
    const auto take = [&] (int width)
    {
        const auto card = row.removeFromLeft (width);
        row.removeFromLeft (gap);
        return card;
    };
    engineCard = take (room * 330 / 999);
    snapCard = take (room * 196 / 999);
    strumCard = take (room * 150 / 999);
    sprayCard = row;

    const auto dials = [] (juce::Rectangle<int> card, std::initializer_list<KnobControl*> knobs)
    {
        const auto pitch = (card.getWidth() - 8) / (int) knobs.size();
        auto x = card.getX() + 4 + pitch / 2; // off-grid
        for (auto* knob : knobs)
        {
            placeDial (*knob, x, card.getY() + 104, cardDial, juce::jmin (pitch, 90));
            x += pitch;
        }
    };
    const auto menus = [] (juce::Rectangle<int> card, std::initializer_list<ComboControl*> boxes)
    {
        auto x = card.getX() + inset;
        for (auto* box : boxes)
        {
            const auto width = juce::jmin (card.getRight() - Space::s8 - x, menuWidth (box->getComboBox()));
            box->setBounds (x, card.getY() + 33, width, 22);
            x += width + Space::s12;
        }
    };

    for (auto& engineSwitch : engineSwitches)
        engineSwitch->setBounds (switchIn (engineCard));
    menus (engineCard, { &arpDiv, &arpMode });
    dials (engineCard, { &arpSteps, &arpGate, &arpOctaves, &arpChance });
    menus (engineCard, { &eucDiv, &eucTarget });
    dials (engineCard, { &eucSteps, &eucGate, &eucHits, &eucRotate });
    menus (engineCard, { &pseqDiv });
    dials (engineCard, { &pseqLength, &pseqGate });
    // The clip: which one, how it plays and how long it is, then its files.
    menus (engineCard, { &clipIndex, &clipMode });
    clipBars.setBounds (engineCard.getX() + inset, engineCard.getY() + 69, menuWidth (clipBars.getComboBox()), 22);
    auto x = engineCard.getX() + inset;
    for (auto* button : std::initializer_list<WordButton*> { &clipImport, &clipExport, &clipPrint })
    {
        button->setBounds (x, engineCard.getY() + 121, button->preferredWidth(), 22);
        x = button->getRight() + Space::s16;
    }

    scaleSwitch.setBounds (switchIn (snapCard));
    menus (snapCard, { &genRoot, &genScale });
    scaleKeys.setBounds (snapCard.reduced (inset, 0).withY (snapCard.getY() + 63).withHeight (57)); // off-grid
    snapWords = snapCard.reduced (inset, 0).withY (snapCard.getY() + 134).withHeight (20);
    genSnap.setBounds (switchIn (snapCard).withY (snapWords.getCentreY() - 7));

    strumSwitch.setBounds (switchIn (strumCard));
    menus (strumCard, { &sprayStrum });
    dials (strumCard, { strumTime.get() });

    sprayOn.setBounds (switchIn (sprayCard));
    menus (sprayCard, { &sprayDirection });
    dials (sprayCard, { sprayCount.get(), sprayRange.get(), spraySpread.get(), sprayChance.get(), sprayVelocity.get() });
}

void SeqPage::visibilityChanged ()
{
    if (! isVisible())
        return;

    // Bring the LFOs that are actually set to Steps into the two rows.
    std::vector<int> stepLfos;

    for (int lfo = 0; lfo < IlanaSynthAudioProcessor::numLfos; ++lfo)
        if (const auto* shape = processorRef.apvts.getRawParameterValue ("lfo" + juce::String (lfo + 1) + "_shape"))
            if ((int) shape->load() == 7)
                stepLfos.push_back (lfo);

    const auto shown = [this] (int lfo) { return step1.getLfoIndex() == lfo || step2.getLfoIndex() == lfo; };

    for (const auto lfo : stepLfos)
    {
        if (shown (lfo))
            continue;

        // Replace a row that is not showing a Steps LFO, preferring the second.
        const auto rowIsSteps = [&stepLfos] (int index)
        {
            return std::find (stepLfos.begin(), stepLfos.end(), index) != stepLfos.end();
        };

        if (! rowIsSteps (step2.getLfoIndex()))
            showLfo (1, lfo);
        else if (! rowIsSteps (step1.getLfoIndex()))
            showLfo (0, lfo);
    }
}

void SeqPage::showLfo (int row, int lfo)
{
    auto& editor = row == 0 ? step1 : step2;
    auto& other = row == 0 ? step2 : step1;

    // Both rows showing the same LFO would just duplicate it; swap instead.
    if (other.getLfoIndex() == lfo && editor.getLfoIndex() != lfo)
    {
        const auto previous = editor.getLfoIndex();
        other.setLfoIndex (previous);
        lfoButtons[row == 0 ? 1 : 0][(size_t) previous].setToggleState (true, juce::dontSendNotification);
    }

    editor.setLfoIndex (lfo);
    lfoButtons[(size_t) row][(size_t) lfo].setToggleState (true, juce::dontSendNotification);
    updateUseButtons();
    repaint (stepTitle1.getUnion (stepTitle2)); // the titles name the LFOs
}

bool SeqPage::playsSteps (int lfo) const
{
    const auto* shape = processorRef.apvts.getRawParameterValue ("lfo" + juce::String (lfo + 1) + "_shape");
    return shape != nullptr && juce::roundToInt (shape->load()) == LfoShapes::Steps;
}

void SeqPage::useSteps (int row)
{
    const auto lfo = (row == 0 ? step1 : step2).getLfoIndex();

    if (auto* shape = processorRef.apvts.getParameter ("lfo" + juce::String (lfo + 1) + "_shape"))
        processorRef.performEdit ("LFO " + juce::String (lfo + 1) + " shape", [shape]
        {
            shape->beginChangeGesture();
            HandEdit::set (*shape, shape->convertTo0to1 ((float) LfoShapes::Steps));
            shape->endChangeGesture();
        });

    updateUseButtons();
}

void SeqPage::updateUseButtons ()
{
    if (part != Part::modulators)
        return;

    auto relayout = false;

    for (int row = 0; row < 2; ++row)
    {
        auto& editor = row == 0 ? step1 : step2;
        auto& button = useButtons[(size_t) row];
        const auto lfo = editor.getLfoIndex();
        const auto playing = playsSteps (lfo);
        const auto text = "Use on LFO " + juce::String (lfo + 1);

        if (button.getButtonText() != text)
        {
            button.setButtonText (text);
            button.setTooltip ("Set LFO " + juce::String (lfo + 1) + "'s SHAPE to Steps, so it plays this row");
            relayout = true;
        }

        if (button.isVisible() == playing)
        {
            button.setVisible (! playing);
            relayout = true;
        }

        const auto alpha = playing ? 1.0f : IlanaTheme::dimmedAlpha;

        if (editor.getAlpha() != alpha)
            editor.setAlpha (alpha);
    }

    if (relayout && ! getLocalBounds().isEmpty())
    {
        resized();
        repaint (stepTitle1.getUnion (stepTitle2));
    }
}

void SeqPage::timerCallback ()
{
    if (! isVisible())
        return;

    // The step-row pickers list the patch's LFOs (and whatever either row
    // shows), the same list in both rows.
    auto pickersChanged = false;
    for (int row = 0; row < (part == Part::modulators ? 2 : 0); ++row)
        for (int lfo = 0; lfo < IlanaSynthAudioProcessor::numLfos; ++lfo)
        {
            auto& button = lfoButtons[(size_t) row][(size_t) lfo];
            const auto shown = processorRef.isLfoShown (lfo) || step1.getLfoIndex() == lfo || step2.getLfoIndex() == lfo;
            if (button.isVisible() != shown)
            {
                button.setVisible (shown);
                pickersChanged = true;
            }
        }
    if (pickersChanged)
        resized();

    updateUseButtons();

    effectRules.apply();
    clipBars.refresh();

    if (const auto hasChord = ! processorRef.getPrintChord().empty(); hasChord != clipPrint.isEnabled())
    {
        clipPrint.setEnabled (hasChord);
        clipPrint.setTooltip (printTooltip (hasChord));
    }

    // The engine tabs light while their engine is on (review 6, I6-15).
    if (part == Part::notes)
    {
        updateEngineSwitches();

        // The switch is the only "off": while it is off the menu beside it
        // reads the choice it will bring back (dimmed), not "Off" (S10-2).
        for (auto [combo, toggle] : { std::pair<ComboControl*, ChoiceSwitch*> { &genScale, &scaleSwitch }, { &sprayStrum, &strumSwitch } })
        {
            auto& box = combo->getComboBox();
            const auto text = box.getItemText (juce::jlimit (1, juce::jmax (1, box.getNumItems() - 1), toggle->getRemembered()));
            if (box.getNumItems() > 1 && box.getItemText (0) != text)
            {
                const auto wasOff = box.getSelectedItemIndex() == 0;
                box.changeItemText (box.getItemId (0), text);
                if (wasOff)
                    box.setText (text, juce::dontSendNotification);
            }
        }

        // The boxes' titles and notes follow their switches.
        const auto signature = (readOn (engineIds[(size_t) juce::jlimit (0, 3, engineTabs.getSelected())]) ? 1 << 21 : 0) | (scaleSwitch.isOn() ? 1 : 0) | (strumSwitch.isOn() ? 2 : 0) | (readOn ("spray_on") ? 4 : 0)
                             | (readOn ("tuning_on") ? 8 : 0) | (readOn ("gen_snap") ? 1 << 20 : 0) | (juce::roundToInt (readValue ("gen_scale")) << 4)
                             | (juce::roundToInt (readValue ("gen_root")) << 9) | (juce::roundToInt (readValue ("spray_strum")) << 14);
        if (signature != boxSignature)
        {
            boxSignature = signature;
            repaint (engineCard.getUnion (sprayCard));
        }
    }

    if (part == Part::modulators)
    {
        repaint (stepTitle1); // their notes follow the LFOs' shapes
        repaint (stepTitle2);
    }
}

float SeqPage::readValue (const char* id) const
{
    const auto* value = processorRef.apvts.getRawParameterValue (id);
    return value != nullptr ? value->load() : 0.0f;
}

void SeqPage::showEngineTab ()
{
    if (part == Part::modulators)
        return;

    const auto tab = engineTabs.getSelected();
    noteChain.setShownEngine (tab);

    for (auto* control : std::initializer_list<juce::Component*> { &arpLanes, &arpMode, &arpDiv, &arpOctaves,
                                                                    &arpGate, &arpChance, &arpSteps })
        control->setVisible (tab == 0);

    for (auto* control : std::initializer_list<juce::Component*> { &euclidDisplay, &eucTarget, &eucDiv, &eucSteps,
                                                                    &eucHits, &eucRotate, &eucGate })
        control->setVisible (tab == 1);

    for (auto* control : std::initializer_list<juce::Component*> { &pseqEditor, &pseqDiv, &pseqLength, &pseqGate })
        control->setVisible (tab == 2);

    for (auto* control : std::initializer_list<juce::Component*> { &clipEditor, &clipIndex, &clipMode, &clipBars,
                                                                    &clipGrid, &clipImport, &clipExport, &clipPrint, &clipZoom, &clipDraw, &clipQuantise, &clipExpand })
        control->setVisible (tab == 3);

    // (An expanded roll takes the cards' place only while CLIP is shown.)
    if (! getLocalBounds().isEmpty())
        resized();

    repaint();
}

void SeqPage::setClipExpanded (bool expanded)
{
    clipExpanded = expanded;
    clipExpand.setButtonText (expanded ? "Collapse" : "Expand");
    resized();
    repaint();
}

void SeqPage::updateEngineSwitches ()
{
    for (int engine = 0; engine < 4; ++engine)
        engineTabs.setTabOn (engine, readOn (engineIds[(size_t) engine]));
}

std::vector<juce::Component*> SeqPage::generateControls ()
{
    return { &genScale, &genRoot, &genSnap, &sprayOn, &sprayDirection, &sprayStrum, sprayCount.get(), sprayRange.get(),
             spraySpread.get(), sprayChance.get(), sprayVelocity.get(), strumTime.get(), &scaleSwitch, &strumSwitch, &scaleKeys };
}

void SeqPage::importMidiFile ()
{
    clipChooser = std::make_unique<juce::FileChooser> ("Import MIDI into the clip",
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       "*.mid;*.midi");
    juce::Component::SafePointer<SeqPage> safeThis (this);

    clipChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safeThis] (const juce::FileChooser& chooser)
                              {
                                  if (safeThis != nullptr && chooser.getResult().existsAsFile())
                                      safeThis->importMidi (chooser.getResult());
                              });
}

bool SeqPage::importMidi (const juce::File& file)
{
    Clip imported;
    juce::String error;

    if (! ClipState::importMidi (file, imported, error))
    {
        ConfirmOverlay::tell (this, "Import MIDI", error);
        return false;
    }

    const auto index = juce::jlimit (0, ClipState::numClips - 1, (int) readValue ("clip_index"));
    processorRef.performEdit ("Import MIDI clip", [&]
    {
        processorRef.getClipState().setClip (index, std::move (imported));
        processorRef.clipsEdited();
    });
    clipEditor.reload (true);
    clipBars.refresh();
    return true;
}

juce::String SeqPage::printTooltip (bool hasChord)
{
    if (! hasChord)
        return "Print to clip\nPlay a chord first: this prints what the generators would play for the chord you hold (or played last).";

    return "Print to clip\nWrites what KEYS > STRUM > EUCLID > PROB SEQ > ARP play for the chord you hold (the last one you played, "
           "if none) into the chosen clip, over its length, replacing its notes, in one undo step. Then drag it out with Export MIDI.";
}

// PRINT TO CLIP: the generators' notes for the chord, offline, into the chosen clip.
void SeqPage::printToClip ()
{
    const auto chord = processorRef.getPrintChord();

    if (chord.empty())
        return;

    const auto index = juce::jlimit (0, ClipState::numClips - 1, (int) readValue ("clip_index"));
    auto printed = processorRef.printGeneratorChain (chord, processorRef.getClipState().getClip (index).bars);
    processorRef.performEdit ("Print to clip", [&]
    {
        processorRef.getClipState().setClip (index, std::move (printed));
        processorRef.clipsEdited();
    });
    clipEditor.reload (true);
    clipBars.refresh();
}

bool SeqPage::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (part != Part::notes)
        return false;

    for (const auto& path : files)
        if (path.endsWithIgnoreCase (".mid") || path.endsWithIgnoreCase (".midi"))
            return true;
    return false;
}

void SeqPage::filesDropped (const juce::StringArray& files, int, int)
{
    for (const auto& path : files)
        if (path.endsWithIgnoreCase (".mid") || path.endsWithIgnoreCase (".midi"))
        {
            importMidi (juce::File (path));
            return;
        }
}

juce::File SeqPage::writeClipForDrag ()
{
    const auto index = juce::jlimit (0, ClipState::numClips - 1, (int) readValue ("clip_index"));
    const auto clip = processorRef.getClipState().getClip (index);

    if (clip.notes.empty())
        return {};

    const auto name = processorRef.getCurrentPresetName().replaceCharacters ("\\/:*?\"<>|", "---------").trim();
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilanaSynth MIDI");
    folder.createDirectory();
    const auto file = folder.getChildFile ((name.isEmpty() ? juce::String ("ilanaSynth") : name) + " clip " + juce::String (index + 1) + ".mid");
    juce::String error;
    return ClipState::exportMidi (clip, file, error) ? file : juce::File();
}

void SeqPage::exportMidiFile ()
{
    const auto index = juce::jlimit (0, ClipState::numClips - 1, (int) readValue ("clip_index"));
    const auto clip = processorRef.getClipState().getClip (index);

    if (clip.notes.empty())
    {
        ConfirmOverlay::tell (this, "Export MIDI", "This clip has no notes yet.");
        return;
    }

    const auto name = processorRef.getCurrentPresetName().replaceCharacters ("\\/:*?\"<>|", "---------").trim();
    clipChooser = std::make_unique<juce::FileChooser> ("Export the clip as MIDI",
                                                       juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                                                           .getChildFile ((name.isEmpty() ? juce::String ("ilanaSynth") : name)
                                                                          + " clip " + juce::String (index + 1) + ".mid"),
                                                       "*.mid");
    juce::Component::SafePointer<SeqPage> safeThis (this);

    clipChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safeThis, clip] (const juce::FileChooser& chooser)
                              {
                                  auto file = chooser.getResult();

                                  if (safeThis == nullptr || file == juce::File())
                                      return;

                                  if (! file.hasFileExtension ("mid;midi"))
                                      file = file.withFileExtension ("mid");

                                  juce::String error;

                                  if (! ClipState::exportMidi (clip, file, error))
                                      ConfirmOverlay::tell (safeThis.getComponent(), "Export MIDI", error);
                              });
}
