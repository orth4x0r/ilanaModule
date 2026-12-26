#include "ModalEngineCard.h"

#include "ConfirmOverlay.h"
#include "../processor/ModalFromSound.h"
#include "../dsp/ModalPiano.h"

// K3: the Modal Engine card's parts (ModalEngineCard.h).

namespace
{
const char* const slotSuffix[] { "_me_exciter", "_me_string", "_me_body", "_me_body_b", "_me_exciter_b" };

const juce::String dot = juce::String::fromUTF8 (" \xc2\xb7 ");
const juce::String minus = juce::String::fromUTF8 ("\xe2\x88\x92");

juce::String signedText (float value, int decimals)
{
    const auto words = juce::String (std::abs (value), decimals);
    return (value < -0.5f * std::pow (10.0f, (float) -decimals) ? minus : juce::String()) + words;
}

std::unique_ptr<juce::AudioParameterFloat> makeLocal (const juce::String& id, const juce::String& name, juce::NormalisableRange<float> range,
                                                      float initial, std::function<juce::String (float)> text)
{
    auto attributes = juce::AudioParameterFloatAttributes()
                          .withStringFromValueFunction ([text] (float value, int) { return text (value); })
                          .withValueFromStringFunction ([] (const juce::String& words) { return words.retainCharacters ("-0123456789.").getFloatValue(); });
    return std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, range, initial, attributes);
}
// A knob over one of the card's own values: no mod source lands on it, and its track and tooltip say so (I7-5).
void markLocal (KnobControl& knob, const juce::String& tip)
{
    const auto words = tip + "\nNot modulatable.";
    knob.getSlider().getProperties().set ("notModulatable", true);
    knob.getSlider().setTooltip (words);
    knob.setTooltip (words);
}
} // namespace

// ---- ADVANCED -----------------------------------------------------------------

ModalEngineCard::AdvancedSwitch::AdvancedSwitch()
{
    button.getProperties().set ("switch", true);
    button.setClickingTogglesState (false);
    button.onClick = [this] { if (onClick != nullptr) onClick(); };
    button.setTitle ("Advanced");
    addAndMakeVisible (button);
    setTooltip ("ADVANCED: the EDIT row under the card, to draw this oscillator's own copies of its parts (saved with the patch)");
}

static juce::Font advancedFont() { return IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true).withKerningFactor (0.09f); }

int ModalEngineCard::AdvancedSwitch::idealWidth() const { return juce::GlyphArrangement::getStringWidthInt (advancedFont(), "ADVANCED") + 8 + 28; }

void ModalEngineCard::AdvancedSwitch::paint (juce::Graphics& g)
{
    g.setColour (IlanaTheme::Ui::text3);
    g.setFont (advancedFont());
    g.drawText ("ADVANCED", getLocalBounds().withTrimmedRight (28 + 8), juce::Justification::centredLeft, false);
}

void ModalEngineCard::AdvancedSwitch::resized() { button.setBounds (getLocalBounds().removeFromRight (28).withSizeKeepingCentre (28, 15)); } // off-grid (the mock's switch)

void ModalEngineCard::AdvancedSwitch::mouseUp (const juce::MouseEvent& event)
{
    if (! event.mods.isPopupMenu() && getLocalBounds().contains (event.getPosition()) && onClick != nullptr)
        onClick();
}

void ModalEngineCard::AdvancedSwitch::setOn (bool on)
{
    if (button.getToggleState() != on)
        button.setToggleState (on, juce::dontSendNotification);
}

// ---- The EDIT row's title -------------------------------------------------------

void ModalEngineCard::EditTitle::set (const juce::String& nameIn, const juce::String& noteIn)
{
    if (nameIn != name || noteIn != note)
    {
        name = nameIn, note = noteIn;
        repaint();
    }
}

void ModalEngineCard::EditTitle::paint (juce::Graphics& g)
{
    const auto nameFont = IlanaTheme::font (11.0f, true).withKerningFactor (0.04f);
    const auto noteFont = IlanaTheme::font (ModalViews::noteText).withKerningFactor (0.06f);
    auto area = getLocalBounds();
    const auto nameW = juce::jmin (area.getWidth(), juce::GlyphArrangement::getStringWidthInt (nameFont, name) + 2);
    g.setColour (IlanaTheme::Ui::text);
    g.setFont (nameFont);
    g.drawText (name, area.removeFromLeft (nameW), juce::Justification::centredLeft, true);
    area.removeFromLeft (9); // off-grid (the mock's gap)
    g.setColour (IlanaTheme::Ui::text3);
    g.setFont (noteFont);
    g.drawText (note, area, juce::Justification::centredLeft, true);
}

// ---- The card -------------------------------------------------------------------

int ModalEngineCard::slotOf (int tab)
{
    switch (tab)
    {
        case exciterTab: return ModalParts::exciterA;
        case stringTab: return ModalParts::string;
        case bodyBTab: return ModalParts::bodyB;
        default: return ModalParts::bodyA;
    }
}

ModalEngineCard::ModalEngineCard (IlanaSynthAudioProcessor& p, int oscIndex, juce::Component& parent, std::function<void (juce::TextButton&)> styleButton)
    : stringMenu (p.apvts, juce::String (OscillatorIds::prefixes[(size_t) oscIndex]) + "_me_string", ""),
      exciterBMenu (p.apvts, juce::String (OscillatorIds::prefixes[(size_t) oscIndex]) + "_me_exciter_b", ""),
      bodyMenu (p.apvts, juce::String (OscillatorIds::prefixes[(size_t) oscIndex]) + "_me_body", ""),
      bodyBMenu (p.apvts, juce::String (OscillatorIds::prefixes[(size_t) oscIndex]) + "_me_body_b", "B"),
      excMorph (p.apvts, juce::String (OscillatorIds::prefixes[(size_t) oscIndex]) + "_me_exc_morph", "EXC MORPH"),
      bodyMorph (p.apvts, juce::String (OscillatorIds::prefixes[(size_t) oscIndex]) + "_me_morph", "MORPH"),
      kitBodyMenu (p.apvts, juce::String (OscillatorIds::prefixes[(size_t) oscIndex]) + "_mp_body", "BODY"),
      processorRef (p),
      osc (oscIndex),
      prefix (OscillatorIds::prefixes[(size_t) oscIndex]),
      owner (parent)
{
    setupPartMenu (stringMenu, ModalParts::string);
    setupPartMenu (exciterBMenu, ModalParts::exciterB);
    setupPartMenu (bodyMenu, ModalParts::bodyA);
    setupPartMenu (bodyBMenu, ModalParts::bodyB);
    for (auto* menu : { &stringMenu, &exciterBMenu, &bodyMenu, &bodyBMenu })
    {
        menu->setPackedMenu (true);
        menu->getComboBox().getProperties().set ("bare", true);
    }

    exciterTabs.setItems ({ "BOW", "PLUCK", "HAMMER", "MALLET", "BREATH" },
                          { "Bow: a steady push, GRIP its pressure, SPEED its speed", "Pluck: the string pulled and let go",
                            "Hammer: one hard strike (HAMMER its hardness)", "Mallet: a soft strike that bounces", "Breath: a steady push with turbulence" });
    exciterTabs.getChosen = [this] { return (int) playing (ModalParts::exciterA).type; };
    exciterTabs.onChoose = [this] (int type)
    {
        processorRef.performEdit ("Modal exciter", [this, type]
        {
            setChoice (slotSuffix[ModalParts::exciterA], type);
            processorRef.setModalPart (osc, ModalParts::exciterA, nullptr);
        });
        refresh();
    };
    exciterTabs.setTooltip ("The exciter: what sets the string moving");

    countBar.setTooltip ("How many modes the string plays (its part's, up to 64; ADVANCED's MODES knob keeps fewer)");
    morphPicture.setCompact (true);
    morphPicture.setTooltip ("The two exciters' force over time, and EXC MORPH's mix of them (white)");
    modesPicture.setTooltip ("The modes: the string's (at C3, as STIFF stretches them) and the body's (as SIZE moves them), on a log Hz axis");

    advanced.onClick = [this] { toggleAdvanced(); };

    editTabs.setItems ({ "EXCITER", "STRING", "BODY A", "BODY B" });
    editTabs.getChosen = [this] { return editTab; };
    editTabs.onChoose = [this] (int tab) { setEditTab (tab); };
    editTabs.setTooltip ("The part the EDIT row draws");

    copyFrom.getProperties().set ("packedMenu", true);
    copyFrom.getProperties().set ("textPrefix", "COPY FROM");
    copyFrom.addItem ("-", 1);
    copyFrom.setSelectedId (1, juce::dontSendNotification);
    copyFrom.ownMenu = [this] { showCopyMenu(); };
    copyFrom.setTooltip ("Start this part again from another: a built-in one or a saved file (a body: or the modes ringing in a sound file)");
    // K4: a sound dropped on the MODES picture or the editor becomes a body.
    for (auto* view : { &modesPicture, &editor })
        view->onSoundDropped = [this] (const juce::File& file) { bodyFromSound (file); };
    loadButton.onClick = [this] { chooseLoad(); };
    saveButton.onClick = [this] { chooseSave(); };
    resetButton.onClick = [this] { resetPart (slotOf (editTab)); };
    loadButton.setTooltip ("Load a part file (Documents/ilanaSynth Modal) into this part");
    saveButton.setTooltip ("Save this part as it plays to a file (Documents/ilanaSynth Modal): it then shows under USER in the menus");
    resetButton.setTooltip ("Drop this oscillator's copy: the part plays the menu's built-in one again");
    for (auto* button : { &loadButton, &saveButton, &resetButton })
    {
        if (styleButton != nullptr)
            styleButton (*button);
        button->getProperties().set ("packedButton", true);
    }

    editor.setBig (true);
    editor.describe = [this] (int index, const ModalMode& mode)
    {
        const auto& edited = playing (slotOf (editTab));
        auto words = "MODE " + juce::String (index + 1) + dot;
        if (edited.fixedPitch || editTab != stringTab)
            words << juce::String (juce::roundToInt (mode.freq)) << " Hz";
        else
            words << juce::String::fromUTF8 ("\xc3\x97") << juce::String (mode.freq / referenceHz, 2);
        return words + dot + signedText (mode.db, 1) + " dB" + dot + ModalViews::ringText (mode.ring);
    };
    editor.onGestureStart = [this]
    {
        processorRef.beginEdit ("Edit modes");
        gestureOpen = true;
    };
    editor.onGestureEnd = [this]
    {
        gestureOpen = false;
        processorRef.endEdit();
    };
    editor.onMove = [this] (int index, ModalMode shown)
    {
        const auto slot = slotOf (editTab);
        const auto part = editable (slot);
        auto edited = part->edited;
        if (! juce::isPositiveAndBelow (index, (int) edited.modes.size()))
            return;
        if (! edited.fixedPitch)
            shown.freq /= (float) referenceHz;
        const auto mode = ModalParts::unrenderMode (edited, part->handles, index, shown);
        edited.modes[(size_t) index] = mode;
        commit (slot, edited, part->handles, true);
        // (A bar dragged past its neighbour sorts to a new place: the editor follows it there.)
        if (const auto now = customOf (slot))
            for (int i = 0; i < (int) now->edited.modes.size(); ++i)
                if (now->edited.modes[(size_t) i].freq == mode.freq && now->edited.modes[(size_t) i].db == mode.db)
                {
                    editor.setSelected (i);
                    break;
                }
    };
    editor.onAdd = [this] (ModalMode shown)
    {
        const auto slot = slotOf (editTab);
        const auto part = editable (slot);
        auto edited = part->edited;
        auto handles = part->handles;
        if (! edited.fixedPitch)
            shown.freq /= (float) referenceHz;
        const auto mode = ModalParts::unrenderMode (edited, handles, (int) edited.modes.size(), shown);
        if (handles.modes >= (int) edited.modes.size())
            handles.modes = juce::jmax (handles.modes, (int) edited.modes.size() + 1);
        edited.modes.push_back (mode);
        processorRef.performEdit ("Add a mode", [&] { commit (slot, edited, handles, true); });
        if (const auto now = customOf (slot))
            for (int i = 0; i < (int) now->edited.modes.size(); ++i)
                if (now->edited.modes[(size_t) i].freq == mode.freq)
                    editor.setSelected (i);
    };
    editor.onDelete = [this] (int index)
    {
        const auto slot = slotOf (editTab);
        const auto part = editable (slot);
        auto edited = part->edited;
        if (! juce::isPositiveAndBelow (index, (int) edited.modes.size()) || edited.modes.size() < 2)
            return;
        edited.modes.erase (edited.modes.begin() + index);
        processorRef.performEdit ("Delete a mode", [&] { commit (slot, edited, part->handles, true); });
    };
    exciterPicture.setTooltip ("The exciter's force over time, as its values shape it");

    // The handle knobs (values of the card's own: ModalParts::Handles) and the exciter's values.
    const auto percent = [] (float v) { return signedText (v * 100.0f, 0) + " %"; };
    handleParams[stretch] = makeLocal ("modalHandleStretch", "Stretch", { -1.0f, 1.0f }, 0.0f, percent);
    handleParams[tilt] = makeLocal ("modalHandleTilt", "Tilt", { -6.0f, 6.0f }, 0.0f, [] (float v) { return signedText (v, 1) + " dB"; });
    handleParams[spread] = makeLocal ("modalHandleSpread", "Spread", { 0.0f, 1.0f }, 0.0f, percent);
    handleParams[ring] = makeLocal ("modalHandleRing", "Ring", { 0.25f, 4.0f, 0.0f, 0.5f }, 1.0f,
                                    [] (float v) { return juce::String (v, v < 1.0f ? 2 : 1) + juce::String::fromUTF8 (" \xc3\x97"); });
    handleParams[pan] = makeLocal ("modalHandlePan", "Pan", { -1.0f, 1.0f }, 0.0f, percent);
    handleParams[oddEven] = makeLocal ("modalHandleOddEven", "Odd/Even", { -1.0f, 1.0f }, 0.0f, percent);
    handleParams[modes] = makeLocal ("modalHandleModes", "Modes", { 1.0f, (float) ModalPart::maxModes, 1.0f }, (float) ModalPart::maxModes,
                                     [] (float v) { return juce::String (juce::roundToInt (v)); });
    exciterParams[0] = makeLocal ("modalExciterForce", "Force", { 0.0f, 4.0f }, 1.0f, [] (float v) { return juce::String (v, 2) + juce::String::fromUTF8 (" \xc3\x97"); });
    exciterParams[1] = makeLocal ("modalExciterContact", "Contact", { 0.0f, 20.0f, 0.0f, 0.5f }, 1.0f, [] (float v) { return (v < 10.0f ? juce::String (v, 1) : juce::String (juce::roundToInt (v))) + " ms"; });
    exciterParams[2] = makeLocal ("modalExciterBounce", "Bounce", { 0.0f, 1.0f }, 0.0f, percent);
    exciterParams[3] = makeLocal ("modalExciterNoise", "Noise", { 0.0f, 1.0f }, 0.0f, percent);
    static const char* const handleNames[] { "STRETCH", "TILT", "SPREAD", "RING", "PAN", "ODD/EVEN", "MODES" };
    static const char* const handleTips[] {
        "STRETCH: the modes' spacing from the lowest, closer (left) or wider (right)",
        "TILT: the high modes louder or quieter, dB per octave over the lowest",
        "SPREAD: each mode off its place by its own small amount (up to 40 cents): less perfect, more real",
        "RING: every mode's ring time, shorter or longer",
        "PAN: every other mode toward the left, the rest toward the right (kept in the part; the engine plays mono)",
        "ODD/EVEN: the string's odd modes up and its even ones down (or the other way round), 6 dB at the ends",
        "MODES: how many of the lowest modes play" };
    static const char* const exciterNames[] { "FORCE", "CONTACT", "BOUNCE", "NOISE" };
    static const char* const exciterTips[] {
        "FORCE: how hard the exciter pushes", "CONTACT: how long a hammer or mallet touches the string (HAMMER shortens it)",
        "BOUNCE: the mallet's second touch", "NOISE: the bow's rosin jitter, the breath's turbulence" };
    for (int h = 0; h < numHandles; ++h)
    {
        handleParams[(size_t) h]->setParameterIndex (h);
        handleParams[(size_t) h]->addListener (this);
        handleKnobs[(size_t) h] = std::make_unique<KnobControl> (*handleParams[(size_t) h], handleNames[h]);
        markLocal (*handleKnobs[(size_t) h], handleTips[h]);
    }
    for (int e = 0; e < 4; ++e)
    {
        exciterParams[(size_t) e]->setParameterIndex (100 + e);
        exciterParams[(size_t) e]->addListener (this);
        exciterKnobs[(size_t) e] = std::make_unique<KnobControl> (*exciterParams[(size_t) e], exciterNames[e]);
        markLocal (*exciterKnobs[(size_t) e], exciterTips[e]);
    }

    // K3b: the Modal Piano's and Guitar's EDIT row: the kit's knobs on the oscillator's own parameters.
    static const std::pair<const char*, const char*> kitSpecs[] { { "_mp_stretch", "STRETCH" }, { "_string_decay", "RING" }, { "_mp_tilt", "TILT" },
                                                                  { "_mp_odd_even", "ODD/EVEN" }, { "_hammer_hard", "HARDNESS" }, { "_mp_attack", "ATTACK" },
                                                                  { "_mp_morph", "MORPH" }, { "_modal_size", "SIZE" } };
    for (int k = 0; k < numKitKnobs; ++k)
        kitKnobs[(size_t) k] = std::make_unique<KnobControl> (p.apvts, prefix + kitSpecs[k].first, kitSpecs[k].second);
    kitBodyMenu.setPackedMenu (true);
    kitBodyMenu.getComboBox().getProperties().set ("bare", true);
    kitBodyMenu.getComboBox().onChange = [this] { refresh(); };
    kitSaveButton.onClick = [this]
    {
        const auto folder = ModalParts::folder (ModalPart::Kind::body);
        folder.createDirectory();
        const auto name = juce::File::createLegalFileName (recordedPart (true).name);
        chooser = std::make_unique<juce::FileChooser> ("Save the recorded body as a part", folder.getChildFile (name + ".json"), "*.json");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, safe = juce::Component::SafePointer<juce::Component> (&owner)] (const juce::FileChooser& chosen)
        {
            if (safe == nullptr || chosen.getResult() == juce::File())
                return;
            juce::String error;
            if (! saveRecordedBody (chosen.getResult().withFileExtension ("json"), error))
                ConfirmOverlay::tell (&owner, "Save body", error);
        });
    };
    kitResetButton.onClick = [this] { resetKit(); };
    kitSaveButton.setTooltip ("Save the recording's board (or box) modes, as drawn, to a body part file (Documents/ilanaSynth Modal): the Modal Engine can then play it");
    kitResetButton.setTooltip ("BODY back to Recorded and every kit knob to the recording (STRETCH, TILT, ODD/EVEN, ATTACK, MORPH)");
    for (auto* button : { &kitSaveButton, &kitResetButton })
    {
        if (styleButton != nullptr)
            styleButton (*button);
        button->getProperties().set ("packedButton", true);
    }

    for (auto* component : rowComponents())
        owner.addChildComponent (component);
    for (auto* component : editComponents())
        owner.addChildComponent (component);
}

ModalEngineCard::~ModalEngineCard()
{
    *alive = false;
    for (auto& parameter : handleParams)
        parameter->removeListener (this);
    for (auto& parameter : exciterParams)
        parameter->removeListener (this);
    // (The knobs go before the parameters they watch.)
    for (auto& knob : handleKnobs)
        knob.reset();
    for (auto& knob : exciterKnobs)
        knob.reset();
}

std::vector<juce::Component*> ModalEngineCard::rowComponents()
{
    return { &stringMenu, &exciterBMenu, &bodyMenu, &bodyBMenu, &exciterTabs, &countBar, &morphPicture, &modesPicture, &legend, &advanced, &excMorph, &bodyMorph };
}

std::vector<juce::Component*> ModalEngineCard::editComponents()
{
    std::vector<juce::Component*> list { &editTabs, &editTitle, &copyFrom, &loadButton, &saveButton, &resetButton, &editor, &exciterPicture };
    for (auto& knob : handleKnobs)
        list.push_back (knob.get());
    for (auto& knob : exciterKnobs)
        list.push_back (knob.get());
    for (auto* component : std::initializer_list<juce::Component*> { &kitBodyMenu, &kitSaveButton, &kitResetButton })
        list.push_back (component);
    for (auto& knob : kitKnobs)
        list.push_back (knob.get());
    return list;
}

// ---- K3b: the Modal Piano's and Guitar's EDIT row ---------------------------------------

bool ModalEngineCard::isKit() const
{
    const auto excite = juce::roundToInt (readParam ("_excite"));
    return juce::roundToInt (readParam ("_mode")) == 1 && (excite == 11 || excite == 12 || excite == 15 || excite == 16);
}

bool ModalEngineCard::isGuitar() const { return juce::roundToInt (readParam ("_excite")) == 12; }

std::vector<juce::Component*> ModalEngineCard::kitShown()
{
    std::vector<juce::Component*> list { &editTitle, &kitBodyMenu, &kitSaveButton, &kitResetButton, &editor };
    for (auto& knob : kitKnobs)
        list.push_back (knob.get());
    return list;
}

ModalPart ModalEngineCard::recordedPart (bool board) const
{
    return ModalPianoKitParts::recorded (isGuitar() ? ModalPianoTable::guitar() : ModalPianoTable::get(), kitNote(), board);
}

bool ModalEngineCard::saveRecordedBody (const juce::File& file, juce::String& error) const
{
    auto part = recordedPart (true);
    part.name = file.getFileNameWithoutExtension().toStdString();
    return ModalParts::save (part, file, error);
}

void ModalEngineCard::resetKit()
{
    processorRef.performEdit ("Reset kit", [this]
    {
        for (const auto* suffix : { "_mp_body", "_mp_morph", "_mp_stretch", "_mp_tilt", "_mp_odd_even", "_mp_attack" })
            if (auto* parameter = processorRef.apvts.getParameter (prefix + suffix))
            {
                parameter->beginChangeGesture();
                parameter->setValueNotifyingHost (parameter->getDefaultValue());
                parameter->endChangeGesture();
            }
    });
    refresh();
}

// The picture: the recording's partials at kitNote (as STIFF, STRETCH, ODD/EVEN, RING and TILT play them) in the
// oscillator's colour, its board or box (as SIZE moves it) warm, and BODY's part dashed over them. Read-only.
void ModalEngineCard::refreshKit()
{
    const auto guitar = isGuitar();
    const auto& table = guitar ? ModalPianoTable::guitar() : ModalPianoTable::get();
    auto strings = recordedPart (false);
    const auto board = recordedPart (true);
    const auto noteHz = 440.0 * std::exp2 ((kitNote() - 69) / 12.0);
    const auto stiff = 2.0f * juce::jlimit (0.0f, 1.0f, readParam ("_string_stiffness")), scale = juce::jmax (0.1f, readParam ("_modal_scale"));
    const auto stretch = readParam ("_mp_stretch"), tilt = readParam ("_mp_tilt"), oddEven = readParam ("_mp_odd_even");
    const auto timeScale = std::exp2 ((juce::jlimit (0.0f, 1.0f, readParam ("_string_decay")) - 0.5f) * 3.0f);
    const auto size = juce::jmax (0.1f, readParam ("_modal_size"));
    const auto b = 1.0e-3f * stretch * std::abs (stretch);
    std::vector<ModalMode> partials;
    for (size_t i = 0; i < strings.modes.size(); ++i)
    {
        auto mode = strings.modes[i];
        const auto n = (float) (i + 1);
        auto ratio = (float) (mode.freq / noteHz);
        ratio = n + (ratio - n) * stiff / (scale * scale * scale);
        ratio *= b >= 0.0f ? std::sqrt ((1.0f + b * n * n) / (1.0f + b)) : std::sqrt ((1.0f - b) / (1.0f - b * n * n));
        mode.freq = (float) (ratio * noteHz);
        mode.db += ((i & 1) == 0 ? 6.0f : -6.0f) * oddEven;
        mode.ring *= timeScale * scale * std::exp2 (0.8f * tilt * juce::jmin (std::log2 (n), 5.0f));
        partials.push_back (mode);
    }
    std::vector<ModalMode> body;
    for (auto mode : board.modes)
    {
        mode.freq /= size;
        mode.ring *= timeScale * size;
        body.push_back (mode);
    }
    std::vector<ModalModesView::Layer> layers;
    const auto choice = ModalEngineParts::kitBody (juce::roundToInt (readParam ("_mp_body")));
    juce::String target;
    if (choice.kind != ModalEngineParts::KitBody::recorded)
    {
        const auto& part = choice.kind == ModalEngineParts::KitBody::builtIn ? ModalEngineParts::body (choice.body)
                                                                             : playing (choice.kind == ModalEngineParts::KitBody::engineA ? ModalParts::bodyA : ModalParts::bodyB);
        target = part.name;
        auto loudest = -200.0f;
        for (const auto& mode : part.modes)
            loudest = juce::jmax (loudest, mode.db);
        auto boardLoudest = -200.0f;
        for (const auto& mode : body)
            boardLoudest = juce::jmax (boardLoudest, mode.db);
        std::vector<ModalMode> ghost;
        for (auto mode : part.modes)
        {
            mode.freq = (part.fixedPitch ? mode.freq : mode.freq * (float) noteHz) / size;
            mode.db += juce::jmax (boardLoudest, -24.0f) - loudest;
            ghost.push_back (mode);
        }
        layers.push_back ({ ghost, ModalViews::ghostColour, true });
    }
    layers.push_back ({ body, ModalViews::bodyColour, false });
    layers.push_back ({ partials, colour, false });
    editor.setLayers (std::move (layers), -1);
    const auto noteName = juce::MidiMessage::getMidiNoteName (kitNote(), true, true, 4);
    editTitle.set (guitar ? "Recorded nylon guitar" : "Recorded grand",
                   juce::String ((int) partials.size()) + " partials" + dot + juce::String ((int) body.size()) + (guitar ? " box modes" : " board modes") + dot + "at " + noteName
                       + dot + "read-only");
    juce::String hint = "the recording as the knobs play it" + dot + "warm: its " + (guitar ? "box" : "board");
    if (target.isNotEmpty())
        hint << dot << "dashed: BODY " << target << " (MORPH " << juce::roundToInt (readParam ("_mp_morph") * 100.0f) << "%)";
    editor.setHint (hint);
}

std::vector<KnobControl*> ModalEngineCard::knobsShown()
{
    if (editTab == exciterTab)
        return { exciterKnobs[0].get(), exciterKnobs[1].get(), exciterKnobs[2].get(), exciterKnobs[3].get() };
    return { handleKnobs[stretch].get(), handleKnobs[tilt].get(), handleKnobs[spread].get(), handleKnobs[ring].get(),
             handleKnobs[editTab == stringTab ? oddEven : pan].get(), handleKnobs[modes].get() };
}

std::vector<juce::Component*> ModalEngineCard::editShown()
{
    std::vector<juce::Component*> list { &editTabs, &editTitle, &copyFrom, &loadButton, &saveButton, &resetButton };
    list.push_back (editTab == exciterTab ? (juce::Component*) &exciterPicture : (juce::Component*) &editor);
    for (auto* knob : knobsShown())
        list.push_back (knob);
    return list;
}

void ModalEngineCard::setColour (juce::Colour newColour)
{
    colour = newColour;
    exciterTabs.setColour (colour);
    editTabs.setColour (colour);
    advanced.button.setColour (juce::TextButton::buttonOnColourId, colour);
    for (auto* menu : { &stringMenu, &exciterBMenu, &bodyMenu, &bodyBMenu })
        juce::ignoreUnused (menu);
    for (auto* knob : { &excMorph, &bodyMorph })
        knob->setIdentityColour (colour);
    for (auto& knob : handleKnobs)
        knob->setIdentityColour (colour);
    for (auto& knob : exciterKnobs)
        knob->setIdentityColour (colour);
    for (auto& knob : kitKnobs)
        knob->setIdentityColour (colour);
    refresh();
}

void ModalEngineCard::setEditTab (int tab)
{
    tab = juce::jlimit ((int) exciterTab, (int) bodyBTab, tab);
    if (tab == editTab)
        return;
    editTab = tab;
    editor.setSelected (-1);
    refresh();
    if (onLayoutChange != nullptr)
        onLayoutChange();
}

float ModalEngineCard::readParam (const juce::String& suffix) const
{
    if (auto* parameter = processorRef.apvts.getParameter (prefix + suffix))
        return parameter->convertFrom0to1 (parameter->getValue());
    return 0.0f;
}

void ModalEngineCard::setChoice (const juce::String& suffix, int choice)
{
    if (auto* parameter = processorRef.apvts.getParameter (prefix + suffix))
    {
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost (parameter->convertTo0to1 ((float) choice));
        parameter->endChangeGesture();
    }
}

std::shared_ptr<const ModalParts::Part> ModalEngineCard::customOf (int slot) const
{
    if (const auto state = processorRef.getModalState (osc); state != nullptr && juce::isPositiveAndBelow (slot, (int) ModalParts::numSlots))
        return state->parts[(size_t) slot];
    return nullptr;
}

std::shared_ptr<const ModalParts::Part> ModalEngineCard::editable (int slot) const
{
    if (auto own = customOf (slot))
        return own;
    auto part = playing (slot);
    part.revision = 0;
    return ModalParts::makePart (std::move (part), {}, true);
}

void ModalEngineCard::commit (int slot, ModalPart edited, const ModalParts::Handles& handles, bool isCopy)
{
    processorRef.setModalPart (osc, slot, ModalParts::makePart (std::move (edited), handles, isCopy));
    refresh();
}

std::vector<ModalMode> ModalEngineCard::shownModes (const ModalPart& part) const
{
    std::vector<ModalMode> shown;
    shown.reserve (part.modes.size());
    for (auto mode : part.modes)
    {
        if (! part.fixedPitch)
            mode.freq *= (float) referenceHz;
        shown.push_back (mode);
    }
    return shown;
}

juce::String ModalEngineCard::editName (int slot) const
{
    if (const auto own = customOf (slot))
        return own->displayName();
    return juce::String (playing (slot).name);
}

// ---- Edits ------------------------------------------------------------------------

void ModalEngineCard::pickBuiltIn (int slot, int choice)
{
    if (! juce::isPositiveAndBelow (slot, (int) ModalParts::numSlots))
        return;
    processorRef.performEdit ("Modal part", [this, slot, choice]
    {
        setChoice (slotSuffix[slot], choice);
        processorRef.setModalPart (osc, slot, nullptr);
    });
    refresh();
}

bool ModalEngineCard::loadPartFile (int slot, const juce::File& file, juce::String& error)
{
    const auto part = ModalParts::load (file, ModalParts::kindOf (slot), error);
    if (! part.has_value())
        return false;
    processorRef.performEdit ("Load part", [&] { processorRef.setModalPart (osc, slot, ModalParts::makePart (*part, {}, false)); });
    refresh();
    return true;
}

bool ModalEngineCard::savePartFile (int slot, const juce::File& file, juce::String& error)
{
    // (What plays: the drawn modes with the handles worked in, under the file's name.)
    auto part = playing (slot);
    part.name = file.getFileNameWithoutExtension().toStdString();
    if (part.from.empty())
        part.from = editName (slot).toStdString();
    return ModalParts::save (part, file, error);
}

void ModalEngineCard::copyFromPart (int slot, const ModalPart& source)
{
    auto part = source;
    part.revision = 0;
    processorRef.performEdit ("Copy part", [&] { processorRef.setModalPart (osc, slot, ModalParts::makePart (std::move (part), {}, true)); });
    refresh();
}

void ModalEngineCard::resetPart (int slot)
{
    processorRef.performEdit ("Reset part", [&] { processorRef.setModalPart (osc, slot, nullptr); });
    refresh();
}

void ModalEngineCard::toggleAdvanced()
{
    const auto on = ! processorRef.isModalAdvanced (osc);
    processorRef.performEdit ("Advanced", [&] { processorRef.setModalAdvanced (osc, on); });
    refresh();
    if (onLayoutChange != nullptr)
        onLayoutChange();
}

// ---- Menus -----------------------------------------------------------------------

juce::PopupMenu ModalEngineCard::partMenu (int slot, bool forCopy, std::vector<std::function<void()>>& actions)
{
    juce::PopupMenu menu;
    const auto kind = ModalParts::kindOf (slot);
    const auto own = customOf (slot);
    juce::StringArray names;
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (prefix + slotSuffix[slot])))
        names = choice->choices;
    const auto current = juce::roundToInt (readParam (slotSuffix[slot]));
    if (forCopy)
        menu.addSectionHeader ("BUILT-IN");
    for (int i = 0; i < names.size(); ++i)
    {
        const auto& source = ModalParts::builtIn (slot, i);
        if (forCopy && source.modes.empty() && kind != ModalPart::Kind::exciter)
            continue; // (no copying "None")
        actions.push_back (forCopy ? std::function<void()> ([this, slot, i] { copyFromPart (slot, ModalParts::builtIn (slot, i)); })
                                   : std::function<void()> ([this, slot, i] { pickBuiltIn (slot, i); }));
        menu.addItem ((int) actions.size(), names[i], true, ! forCopy && own == nullptr && i == current);
    }
    if (! forCopy && own != nullptr)
    {
        menu.addSeparator();
        menu.addItem (-1, own->displayName(), false, true);
    }
    menu.addSectionHeader ("USER");
    const auto files = ModalParts::userFiles (kind);
    for (const auto& file : files)
    {
        actions.push_back ([this, slot, file, forCopy]
        {
            juce::String error;
            if (forCopy)
            {
                if (const auto part = ModalParts::load (file, ModalParts::kindOf (slot), error))
                    copyFromPart (slot, *part);
            }
            else
                loadPartFile (slot, file, error);
            if (error.isNotEmpty())
                ConfirmOverlay::tell (&owner, "Load part", error);
        });
        menu.addItem ((int) actions.size(), file.getFileNameWithoutExtension());
    }
    if (files.isEmpty())
        menu.addItem (-2, "No saved " + ModalParts::kindWord (kind) + " parts yet (ADVANCED, SAVE...)", false, false);
    if (forCopy && kind == ModalPart::Kind::body)
    {
        menu.addSectionHeader ("FROM A SOUND");
        actions.push_back ([this] { chooseSound(); });
        menu.addItem ((int) actions.size(), "Sound file... (or drop one on the modes)");
    }
    return menu;
}

void ModalEngineCard::setupPartMenu (ComboControl& menu, int slot)
{
    menu.setPopupOverride ([this, slot, box = &menu.getComboBox()]
    {
        auto actions = std::make_shared<std::vector<std::function<void()>>>();
        auto popup = partMenu (slot, false, *actions);
        MenuLook::show (popup, IlanaTheme::menuOptions (box), [actions] (int result)
        {
            if (juce::isPositiveAndBelow (result - 1, (int) actions->size()))
                (*actions)[(size_t) (result - 1)]();
        });
    });
}

void ModalEngineCard::showCopyMenu()
{
    auto actions = std::make_shared<std::vector<std::function<void()>>>();
    auto popup = partMenu (slotOf (editTab), true, *actions);
    MenuLook::show (popup, IlanaTheme::menuOptions (&copyFrom), [actions] (int result)
    {
        if (juce::isPositiveAndBelow (result - 1, (int) actions->size()))
            (*actions)[(size_t) (result - 1)]();
    });
}

void ModalEngineCard::chooseLoad()
{
    const auto slot = slotOf (editTab);
    const auto kind = ModalParts::kindOf (slot);
    const auto folder = ModalParts::folder (kind);
    folder.createDirectory();
    chooser = std::make_unique<juce::FileChooser> ("Load a " + ModalParts::kindWord (kind) + " part", folder, "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, slot, safe = juce::Component::SafePointer<juce::Component> (&owner)] (const juce::FileChooser& chosen)
    {
        if (safe == nullptr || chosen.getResult() == juce::File())
            return;
        juce::String error;
        if (! loadPartFile (slot, chosen.getResult(), error))
            ConfirmOverlay::tell (&owner, "Load part", error);
    });
}

void ModalEngineCard::chooseSave()
{
    const auto slot = slotOf (editTab);
    const auto kind = ModalParts::kindOf (slot);
    const auto folder = ModalParts::folder (kind);
    folder.createDirectory();
    const auto name = juce::File::createLegalFileName (juce::String (playing (slot).name).isNotEmpty() ? juce::String (playing (slot).name) : ModalParts::kindWord (kind));
    chooser = std::make_unique<juce::FileChooser> ("Save the " + ModalParts::kindWord (kind) + " part", folder.getChildFile (name + ".json"), "*.json");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, slot, safe = juce::Component::SafePointer<juce::Component> (&owner)] (const juce::FileChooser& chosen)
    {
        if (safe == nullptr || chosen.getResult() == juce::File())
            return;
        juce::String error;
        if (! savePartFile (slot, chosen.getResult().withFileExtension ("json"), error))
            ConfirmOverlay::tell (&owner, "Save part", error);
    });
}

// ---- K4: a body from a sound ----------------------------------------------------------

void ModalEngineCard::applySoundBody (int slot, const ModalPart& part)
{
    const auto wasAdvanced = processorRef.isModalAdvanced (osc);
    processorRef.performEdit ("Body from sound", [&]
    {
        processorRef.setModalPart (osc, slot, ModalParts::makePart (part, {}, false));
        if (! wasAdvanced)
            processorRef.setModalAdvanced (osc, true);
    });
    setEditTab (slot == ModalParts::bodyB ? bodyBTab : bodyATab);
    refresh();
    if (! wasAdvanced && onLayoutChange != nullptr)
        onLayoutChange(); // (the EDIT row opens: the card grows)
}

bool ModalEngineCard::bodyFromSoundNow (const juce::File& file, juce::String& error)
{
    const auto part = ModalFromSound::fromFile (file, error);
    if (! part.has_value())
        return false;
    applySoundBody (soundSlot(), *part);
    return true;
}

void ModalEngineCard::bodyFromSound (const juce::File& file)
{
    // (read and measured on its own thread: a long file takes a moment)
    const auto slot = soundSlot();
    juce::Thread::launch ([this, file, slot, alive = alive]
    {
        auto error = std::make_shared<juce::String>();
        auto part = std::make_shared<std::optional<ModalPart>> (ModalFromSound::fromFile (file, *error));
        juce::MessageManager::callAsync ([this, slot, alive, error, part]
        {
            if (! *alive)
                return;
            if (part->has_value())
                applySoundBody (slot, **part);
            else
                ConfirmOverlay::tell (&owner, "Body from sound", *error);
        });
    });
}

void ModalEngineCard::chooseSound()
{
    chooser = std::make_unique<juce::FileChooser> ("A body from the modes ringing in a sound", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this, safe = juce::Component::SafePointer<juce::Component> (&owner)] (const juce::FileChooser& chosen)
    {
        if (safe != nullptr && chosen.getResult() != juce::File())
            bodyFromSound (chosen.getResult());
    });
}

// ---- Reading the processor ----------------------------------------------------------

juce::String ModalEngineCard::stateKey() const
{
    juce::String key;
    key << (int) processorRef.getModalVersion() << ":" << editTab << ":" << (int) colour.getARGB();
    for (const auto* suffix : { "_me_exciter", "_me_string", "_me_body", "_me_body_b", "_me_exciter_b", "_me_exc_morph", "_modal_size",
                                "_string_stiffness", "_modal_scale", "_hammer_hard", "_excite", "_mp_body", "_mp_morph", "_mp_stretch", "_mp_tilt",
                                "_mp_odd_even", "_string_decay" })
        key << ":" << juce::roundToInt (readParam (suffix) * 1000.0f);
    return key;
}

void ModalEngineCard::refresh()
{
    // The menus: an edited copy's name in place of the built-in's.
    const std::pair<ComboControl*, int> menus[] { { &stringMenu, ModalParts::string }, { &exciterBMenu, ModalParts::exciterB },
                                                  { &bodyMenu, ModalParts::bodyA }, { &bodyBMenu, ModalParts::bodyB } };
    for (const auto& [menu, slot] : menus)
    {
        auto& properties = menu->getComboBox().getProperties();
        const auto own = customOf (slot);
        const auto words = own != nullptr ? own->displayName() : juce::String();
        if (properties["valueText"].toString() != words)
        {
            properties.set ("valueText", words);
            menu->getComboBox().repaint();
        }
    }
    exciterTabs.repaint();
    advanced.setOn (processorRef.isModalAdvanced (osc));

    const auto& string = playing (ModalParts::string);
    const auto& bodyA = playing (ModalParts::bodyA);
    const auto& bodyB = playing (ModalParts::bodyB);
    countBar.setCount ((int) string.modes.size(), colour);

    // MORPH TO: both exciters' force and their mix.
    const auto hardness = readParam ("_hammer_hard");
    const auto driveOf = [this] (int slot) { const auto& part = playing (slot); return ModalForceView::Drive { part.type, part.values }; };
    morphPicture.setDrives (driveOf (ModalParts::exciterA), colour, hardness, driveOf (ModalParts::exciterB), readParam ("_me_exc_morph"));

    // MODES: the string at C3 as STIFF stretches it (ModalEngine's inharmonicity), the body as SIZE moves it.
    {
        const auto stiff = juce::jlimit (0.0f, 1.0f, readParam ("_string_stiffness"));
        const auto scale = juce::jmax (0.1f, readParam ("_modal_scale"));
        const auto b = 1.0e-3 * stiff * stiff / (double) (scale * scale * scale);
        std::vector<ModalMode> strings;
        for (auto mode : string.modes)
        {
            const auto r = (double) mode.freq;
            mode.freq = (float) (r * referenceHz * std::sqrt (1.0 + b * r * r));
            strings.push_back (mode);
        }
        const auto size = juce::jmax (0.1f, readParam ("_modal_size"));
        std::vector<ModalMode> body;
        for (auto mode : bodyA.modes)
        {
            mode.freq /= size;
            body.push_back (mode);
        }
        modesPicture.setLayers ({ { body, ModalViews::bodyColour, false }, { strings, colour, false } });
        legend.setEntries ({ { colour, "STRING " + editNameShort (ModalParts::string) }, { ModalViews::bodyColour, "BODY " + editNameShort (ModalParts::bodyA) } });
    }

    // The EDIT row.
    const auto slot = slotOf (editTab);
    const auto& part = playing (slot);
    const auto own = customOf (slot);
    {
        // (COPY FROM names what the part was made from: its menu's built-in part.)
        const auto source = juce::String (ModalParts::builtIn (slot, juce::roundToInt (readParam (slotSuffix[slot]))).name);
        if (copyFrom.getProperties()["valueText"].toString() != source)
        {
            copyFrom.getProperties().set ("valueText", source);
            copyFrom.repaint();
        }
    }
    if (editTab == exciterTab)
    {
        editTitle.set (editName (slot), ModalParts::exciterName (part.type).toLowerCase() + dot + "force, contact, bounce, noise");
        exciterPicture.setDrives ({ part.type, part.values }, colour, hardness);
        editor.setLayers ({});
    }
    else
    {
        const auto& edited = own != nullptr ? own->edited : part;
        const auto handles = own != nullptr ? own->handles : ModalParts::Handles {};
        const auto count = (int) part.modes.size();
        editTitle.set (editName (slot), juce::String (count) + (count == 1 ? " mode" : " modes") + dot + (edited.fixedPitch ? "fixed Hz" : "ratios to the note (drawn at C3)"));
        std::vector<ModalMode> shown;
        const auto kept = juce::jmin ((int) edited.modes.size(), handles.modes);
        for (int i = 0; i < kept; ++i)
            shown.push_back (ModalParts::renderMode (edited, handles, i));
        if (! edited.fixedPitch)
            for (auto& mode : shown)
                mode.freq *= (float) referenceHz;
        std::vector<ModalModesView::Layer> layers;
        const auto ghostSlot = editTab == bodyATab ? (int) ModalParts::bodyB : editTab == bodyBTab ? (int) ModalParts::bodyA : -1;
        if (ghostSlot >= 0 && ! playing (ghostSlot).modes.empty())
            layers.push_back ({ shownModes (playing (ghostSlot)), ModalViews::ghostColour, true });
        layers.push_back ({ shown, editTab == stringTab ? colour : ModalViews::bodyColour, false });
        editor.setLayers (std::move (layers), ghostSlot >= 0 && ! playing (ghostSlot).modes.empty() ? 1 : 0);
        juce::String hint = juce::String::fromUTF8 ("drag a bar: pitch \xe2\x86\x90 \xe2\x86\x92, level \xe2\x86\x91 \xe2\x86\x93") + dot + "drag its tail: ring time"
                            + dot + "double-click: add or delete";
        if (ghostSlot >= 0 && ! playing (ghostSlot).modes.empty())
            hint << dot << "dashed: " << (editTab == bodyATab ? "BODY B" : "BODY A");
        editor.setHint (hint);
    }
    syncKnobs();
    if (isKit())
        refreshKit();
}

juce::String ModalEngineCard::editNameShort (int slot) const
{
    return juce::String (playing (slot).name) + (customOf (slot) != nullptr && customOf (slot)->isCopy ? "*" : "");
}

void ModalEngineCard::syncKnobs()
{
    const juce::ScopedValueSetter<bool> guard (syncing, true);
    const auto set = [] (juce::AudioParameterFloat& parameter, float value)
    {
        if (std::abs (parameter.get() - value) > 1.0e-6f)
            parameter.setValueNotifyingHost (parameter.convertTo0to1 (value));
    };
    const auto slot = slotOf (editTab);
    if (editTab == exciterTab)
    {
        const auto& part = playing (slot);
        for (int e = 0; e < 4; ++e)
            set (*exciterParams[(size_t) e], part.values[(size_t) e]);
        return;
    }
    const auto own = customOf (slot);
    const auto handles = own != nullptr ? own->handles : ModalParts::Handles {};
    const auto count = (int) (own != nullptr ? own->edited.modes.size() : playing (slot).modes.size());
    set (*handleParams[stretch], handles.stretch);
    set (*handleParams[tilt], handles.tilt);
    set (*handleParams[spread], handles.spread);
    set (*handleParams[ring], handles.ring);
    set (*handleParams[pan], handles.pan);
    set (*handleParams[oddEven], handles.oddEven);
    set (*handleParams[modes], (float) juce::jlimit (1, ModalPart::maxModes, juce::jmin (handles.modes, juce::jmax (1, count))));
}

void ModalEngineCard::parameterValueChanged (int index, float)
{
    if (syncing)
        return;
    const auto apply = [this, index]
    {
        if (index >= 100)
        {
            const auto part = editable (ModalParts::exciterA);
            auto edited = part->edited;
            for (int e = 0; e < 4; ++e)
                edited.values[(size_t) e] = exciterParams[(size_t) e]->get();
            juce::ignoreUnused (index);
            commit (ModalParts::exciterA, edited, part->handles, true);
            return;
        }
        const auto slot = slotOf (editTab);
        const auto part = editable (slot);
        auto handles = part->handles;
        handles.stretch = handleParams[stretch]->get();
        handles.tilt = handleParams[tilt]->get();
        handles.spread = handleParams[spread]->get();
        handles.ring = handleParams[ring]->get();
        handles.pan = handleParams[pan]->get();
        handles.oddEven = handleParams[oddEven]->get();
        const auto count = juce::roundToInt (handleParams[modes]->get());
        // (MODES at the part's count or more keeps all of them: it stays at "all" as modes are added.)
        handles.modes = count >= (int) part->edited.modes.size() ? ModalPart::maxModes : count;
        if (handles == part->handles)
            return;
        commit (slot, part->edited, handles, true);
    };
    if (gestureOpen)
        apply();
    else
        processorRef.performEdit ("Modal knob", apply);
}

void ModalEngineCard::parameterGestureChanged (int, bool starting)
{
    if (starting && ! gestureOpen)
    {
        processorRef.beginEdit ("Modal knob");
        gestureOpen = true;
    }
    else if (! starting && gestureOpen)
    {
        gestureOpen = false;
        processorRef.endEdit();
    }
}
