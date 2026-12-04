// K3: the Modal Engine's card (ModalEngineCard.h, OscPagePhysical.cpp): its sections show with the Modal Engine and
// only then, its menus set the parameters, ADVANCED shows the EDIT row (the card grows, the cards under it move
// down, the page scrolls), a drag or a double-click on the editor edits the part the engine plays (one undo step
// each), the handle knobs too, a part saves to a file and loads back, a bad file is refused, and the patch keeps
// the edited part.

namespace ModalUi
{
juce::MouseEvent mouseAt (juce::Component& target, juce::Point<float> at, int clicks = 1)
{
    return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f,
                             0.0f, 0.0f, 0.0f, 0.0f, &target, &target, juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), clicks, false);
}

OscPage* shownOscPage (juce::Component& editor)
{
    std::vector<OscPage*> found;
    findAll<OscPage> (editor, found);
    for (auto* page : found)
        if (visibleInTree (page) && ! page->getCardBounds (0).isEmpty())
            return page;
    return nullptr;
}

int choiceOf (IlanaSynthAudioProcessor& processor, const juce::String& id)
{
    return juce::roundToInt (processor.apvts.getRawParameterValue (id)->load());
}

std::shared_ptr<const ModalParts::Part> customOf (IlanaSynthAudioProcessor& processor, int slot)
{
    const auto state = processor.getModalState (0);
    return state != nullptr ? state->parts[(size_t) slot] : nullptr;
}
} // namespace ModalUi

// ILANA_SNAPSHOT_MODAL="2": oscillator 1's Modal Engine card with ADVANCED on and that EDIT tab (0 EXCITER,
// 1 STRING, 2 BODY A, 3 BODY B), saved as modal-card.png; "-": ADVANCED off. "all": oscillator 1 set to the
// mock's Modal Engine patch (Gut, Bow to Hammer, Cello and Bell) and the five pictures modal-simple.png,
// modal-exciter.png, modal-string.png, modal-body.png and modal-body-b.png, then nothing else (K3). Each prints
// its card's rectangle to crop it by.
bool modalSnapshots (IlanaSynthAudioProcessor& processor, IlanaSynthAudioProcessorEditor& editor, const juce::File& outDir, const juce::String& modal)
{
    std::vector<OscPage*> oscPages;
    findAll<OscPage> (editor, oscPages);
    const auto shoot = [&] (const juce::String& advanced, const juce::String& name)
    {
        processor.setModalAdvanced (0, advanced != "-");
        settle (200);
        for (auto* page : oscPages)
            if (auto* card = page->modalCard (0); card != nullptr && advanced != "-")
                card->setEditTab (advanced.getIntValue());
        settle (200);
        editor.showPage ("MAIN");
        settle (400);
        for (auto* page : oscPages)
            if (page->isVisible() && ! page->getCardBounds (0).isEmpty())
            {
                save (*page, outDir.getChildFile (name));
                std::cout << name << " card " << page->getCardBounds (0).toString() << std::endl;
                break;
            }
    };
    if (modal == "all")
    {
        for (const auto& [id, value] : { std::pair<const char*, float> { "osc1_mode", 1.0f }, { "osc1_excite", 14.0f }, { "osc1_me_exciter", 0.0f },
                                         { "osc1_me_string", 0.0f }, { "osc1_me_body", 2.0f }, { "osc1_me_body_b", 8.0f }, { "osc1_me_exciter_b", 2.0f } })
            if (auto* parameter = processor.apvts.getParameter (id))
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
        settle (400);
        shoot ("-", "modal-simple.png");
        shoot ("0", "modal-exciter.png");
        shoot ("1", "modal-string.png");
        shoot ("2", "modal-body.png");
        shoot ("3", "modal-body-b.png");
        return true;
    }
    shoot (modal, "modal-card.png");
    return false;
}

void uiGroup_MODAL_ENGINE (UiCtx& ctx)
{
    UI_GROUP_PRELUDE
    using namespace ModalUi;
    const auto oldFolder = ModalParts::folderOverride();
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ilana-modal-uitest-" + juce::String (juce::Random::getSystemRandom().nextInt (1 << 30)));
    ModalParts::folderOverride() = folder;

    processor.loadFactoryPreset (neuroWobble);
    pages->showPage ("MAIN");
    settle (300);
    setParam ("osc1_mode", 1.0f);
    setParam ("osc1_excite", 14.0f);
    settle (400);
    auto* page = shownOscPage (*editor);
    auto* card = page != nullptr ? page->modalCard (0) : nullptr;
    expect (card != nullptr, "MODAL ENGINE: oscillator 1's card has the Modal Engine's parts");
    if (card == nullptr)
    {
        ModalParts::folderOverride() = oldFolder;
        return;
    }

    // The sections show with the Modal Engine, and only then.
    {
        auto allShown = true;
        for (auto* component : card->rowComponents())
            allShown = allShown && visibleInTree (component) && ! component->getBounds().isEmpty();
        auto editHidden = true;
        for (auto* component : card->editComponents())
            editHidden = editHidden && ! component->isVisible();
        expect (allShown && editHidden, "MODAL ENGINE: STRING, EXCITER, MORPH TO, BODY and MODES show; the EDIT row stays hidden with ADVANCED off");
        expect (page->getCardBounds (0).getHeight() == 198, "MODAL ENGINE: the card is the mock's 198 px tall (" + juce::String (page->getCardBounds (0).getHeight()) + ")");
        setParam ("osc1_excite", 0.0f);
        settle (400);
        auto noneShown = true;
        for (auto* component : card->rowComponents())
            noneShown = noneShown && ! component->isVisible();
        expect (noneShown, "MODAL ENGINE: another exciter hides the Modal Engine's sections");
        setParam ("osc1_excite", 14.0f);
        settle (400);
    }

    // The menus and the tabs set the parameters (one undo step each).
    {
        clearHistory();
        card->pickBuiltIn (ModalParts::bodyA, 3);
        card->pickBuiltIn (ModalParts::bodyB, 8);
        card->pickBuiltIn (ModalParts::string, 2);
        card->pickBuiltIn (ModalParts::exciterB, 3);
        card->exciterTabs.onChoose (2);
        settle (100);
        expect (choiceOf (processor, "osc1_me_body") == 3 && choiceOf (processor, "osc1_me_body_b") == 8 && choiceOf (processor, "osc1_me_string") == 2
                    && choiceOf (processor, "osc1_me_exciter_b") == 3 && choiceOf (processor, "osc1_me_exciter") == 2,
                "MODAL ENGINE: the part menus and the exciter tabs set their parameters");
        expect (card->exciterTabs.getChosen() == 2, "MODAL ENGINE: the tabs show the exciter playing");
        processor.undoManager.undo();
        settle (100);
        expect (choiceOf (processor, "osc1_me_exciter") != 2, "MODAL ENGINE: undo takes the exciter tab back");
        std::vector<std::function<void()>> actions;
        const auto menu = card->partMenu (ModalParts::bodyA, false, actions);
        expect (actions.size() >= 11, "MODAL ENGINE: BODY's menu lists the built-in bodies (" + juce::String ((int) actions.size()) + ")");
    }

    // ADVANCED: the EDIT row, the card taller, the cards under it moved down whole, the page taller (it scrolls).
    {
        const auto before = page->getCardBounds (0), nextBefore = page->getCardBounds (1);
        const auto pageBefore = page->getHeight();
        clearHistory();
        card->toggleAdvanced();
        settle (400);
        const auto after = page->getCardBounds (0), nextAfter = page->getCardBounds (1);
        auto editShown = true;
        for (auto* component : card->editShown())
            editShown = editShown && visibleInTree (component) && ! component->getBounds().isEmpty();
        expect (processor.isModalAdvanced (0) && editShown, "MODAL ENGINE: ADVANCED shows the EDIT row");
        expect (after.getHeight() == before.getHeight() + 174, "MODAL ENGINE: ADVANCED grows the card by the EDIT row (" + juce::String (before.getHeight()) + " to " + juce::String (after.getHeight()) + ")");
        expect (nextAfter.getHeight() == nextBefore.getHeight() && nextAfter.getY() == nextBefore.getY() + 174,
                "MODAL ENGINE: the next card moves down whole, nothing folds or shrinks");
        expect (page->getHeight() >= pageBefore + 174 || page->getHeight() > page->getParentHeight(), "MODAL ENGINE: the page grows, so it scrolls");
        expect (card->editor.getRight() <= card->handleKnobs[0]->getX() && card->editor.getBottom() <= after.getBottom(),
                "MODAL ENGINE: the editor and the knob column sit side by side inside the card");
        processor.undoManager.undo();
        settle (400);
        expect (! processor.isModalAdvanced (0) && page->getCardBounds (0).getHeight() == before.getHeight(), "MODAL ENGINE: undo switches ADVANCED off again");
        processor.undoManager.redo();
        settle (400);
        expect (processor.isModalAdvanced (0), "MODAL ENGINE: redo switches it back on");
    }

    // No text is cut on the card, ADVANCED on, on any EDIT tab, drawn at 1x and at ilana's 1.75x.
    {
        juce::StringArray cut;
        auto& probe = IlanaTheme::textFitProbe();
        for (const auto tab : { ModalEngineCard::exciterTab, ModalEngineCard::stringTab, ModalEngineCard::bodyATab, ModalEngineCard::bodyBTab })
        {
            card->setEditTab (tab);
            settle (200);
            for (const auto pixelScale : { 1.0f, 1.75f })
            {
                probe = {};
                probe.armed = true;
                page->createComponentSnapshot (page->getCardBounds (0), true, pixelScale);
                probe.armed = false;
                for (const auto& text : probe.cutDetails)
                    cut.addIfNotAlreadyThere ("tab " + juce::String ((int) tab) + ": " + text);
            }
        }
        probe = {};
        expect (cut.isEmpty(), "MODAL ENGINE: no text is cut on the card with ADVANCED on, any EDIT tab, at 1x and 1.75x" + (cut.isEmpty() ? juce::String() : ": " + cut.joinIntoString (", ")));
    }

    // A drag on BODY A's editor edits the body the engine plays; undo puts the built-in back.
    {
        card->setEditTab (ModalEngineCard::bodyATab);
        settle (200);
        clearHistory();
        auto& editor = card->editor;
        const auto& built = processor.modalPartPlaying (0, ModalParts::bodyA);
        const auto count = (int) built.modes.size();
        auto index = count / 2;
        const auto mode = built.modes[(size_t) index];
        const juce::Point<float> start (editor.barX (mode), editor.barTop (mode) + 4.0f);
        const auto [hitIndex, onTail] = editor.hit (start);
        expect (hitIndex == index && ! onTail, "MODAL ENGINE: the editor finds a bar under the mouse");
        editor.mouseDown (mouseAt (editor, start));
        editor.mouseDrag (mouseAt (editor, start.translated (0.0f, -20.0f)));
        editor.mouseUp (mouseAt (editor, start.translated (0.0f, -20.0f)));
        settle (100);
        const auto edited = customOf (processor, ModalParts::bodyA);
        const auto& playing = processor.modalPartPlaying (0, ModalParts::bodyA);
        expect (edited != nullptr && edited->isCopy && (int) playing.modes.size() == count && playing.modes[(size_t) index].db > mode.db + 3.0f,
                "MODAL ENGINE: dragging a bar up raises that mode in the body the engine plays");
        expect (card->bodyMenu.getComboBox().getProperties()["valueText"].toString().endsWith ("(copy)"), "MODAL ENGINE: BODY's menu names the edited copy");
        expect (undoSteps().size() == 1, "MODAL ENGINE: the drag is one undo step (" + undoSteps().joinIntoString (", ") + ")");
        processor.undoManager.undo();
        settle (100);
        expect (customOf (processor, ModalParts::bodyA) == nullptr, "MODAL ENGINE: undo puts the built-in body back");

        // A double-click on empty space adds a mode there; on a bar, deletes it.
        const auto spot = juce::Point<float> (ModalViews::xOf (60.0, editor.plotArea()), editor.baseY() - 10.0f);
        if (editor.hit (spot).first < 0)
        {
            editor.mouseDoubleClick (mouseAt (editor, spot, 2));
            settle (50);
            expect ((int) processor.modalPartPlaying (0, ModalParts::bodyA).modes.size() == count + 1, "MODAL ENGINE: a double-click on empty space adds a mode");
        }
        else
            expect (false, "MODAL ENGINE: no bar sits at 60 Hz to keep the double-click spot empty");
        const auto& now = processor.modalPartPlaying (0, ModalParts::bodyA);
        const auto last = now.modes.back();
        editor.mouseDoubleClick (mouseAt (editor, { editor.barX (last), editor.baseY() - 2.0f }, 2));
        settle (50);
        expect ((int) processor.modalPartPlaying (0, ModalParts::bodyA).modes.size() == count, "MODAL ENGINE: a double-click on a bar deletes it");

        // A handle knob: STRETCH moves the modes; undo puts them back.
        clearHistory();
        const auto before = processor.modalPartPlaying (0, ModalParts::bodyA).modes.back().freq;
        auto& stretch = card->handleKnobs[ModalEngineCard::stretch]->getSlider();
        stretch.setValue (0.5, juce::sendNotificationSync);
        settle (100);
        const auto stretched = customOf (processor, ModalParts::bodyA);
        expect (stretched != nullptr && std::abs (stretched->handles.stretch - 0.5f) < 0.01f
                    && processor.modalPartPlaying (0, ModalParts::bodyA).modes.back().freq > before * 1.05f,
                "MODAL ENGINE: STRETCH widens the body's modes");
        processor.undoManager.undo();
        settle (100);
        const auto back = customOf (processor, ModalParts::bodyA);
        expect (back != nullptr && back->handles.stretch == 0.0f, "MODAL ENGINE: undo takes STRETCH back");
    }

    // SAVE... and LOAD... (the temp folder): the part comes back as it played; USER lists the file; a bad file is refused.
    {
        const auto file = ModalParts::folder (ModalPart::Kind::body).getChildFile ("Test Body.json");
        juce::String error;
        expect (card->savePartFile (ModalParts::bodyA, file, error) && file.existsAsFile(), "MODAL ENGINE: SAVE... writes the body's file " + error);
        const auto saved = processor.modalPartPlaying (0, ModalParts::bodyA);
        card->resetPart (ModalParts::bodyA);
        expect (customOf (processor, ModalParts::bodyA) == nullptr, "MODAL ENGINE: RESET drops the copy");
        expect (card->loadPartFile (ModalParts::bodyA, file, error), "MODAL ENGINE: LOAD... reads it back " + error);
        const auto& loaded = processor.modalPartPlaying (0, ModalParts::bodyA);
        auto same = loaded.modes.size() == saved.modes.size();
        for (size_t i = 0; same && i < saved.modes.size(); ++i)
            same = std::abs (loaded.modes[i].freq - saved.modes[i].freq) < 0.02f && std::abs (loaded.modes[i].db - saved.modes[i].db) < 0.02f;
        expect (same && juce::String (loaded.name) == "Test Body", "MODAL ENGINE: the loaded body plays as the saved one did");
        expect (card->bodyMenu.getComboBox().getProperties()["valueText"].toString() == "Test Body", "MODAL ENGINE: BODY's menu names the loaded file's part");
        std::vector<std::function<void()>> actions;
        const auto menu = card->partMenu (ModalParts::bodyA, false, actions);
        auto listed = false;
        for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
            listed = listed || item.getItem().text == "Test Body";
        expect (listed, "MODAL ENGINE: the saved file shows under USER in the body menu");

        const auto bad = folder.getChildFile ("bad.json");
        bad.replaceWithText ("{\"kind\": \"ilanaSynth string\", \"version\": 1, \"name\": \"x\", \"pitch\": \"ratio\", \"modes\": [{\"ratio\": 1, \"db\": 0, \"ring\": 1}]}");
        error = {};
        const auto keep = customOf (processor, ModalParts::bodyA);
        expect (! card->loadPartFile (ModalParts::bodyA, bad, error) && error.isNotEmpty() && customOf (processor, ModalParts::bodyA) == keep,
                "MODAL ENGINE: a string file is refused as a body, with a reason (" + error + "), and the body stays");
        bad.replaceWithText ("not json at all");
        error = {};
        expect (! card->loadPartFile (ModalParts::bodyA, bad, error) && error.isNotEmpty(), "MODAL ENGINE: a file that is not JSON is refused (" + error + ")");
    }

    // The patch keeps the edited part and ADVANCED.
    {
        const auto before = processor.modalPartPlaying (0, ModalParts::bodyA);
        juce::MemoryBlock state;
        processor.getStateInformation (state);
        processor.loadFactoryPreset (neuroWobble);
        settle (200);
        expect (customOf (processor, ModalParts::bodyA) == nullptr, "MODAL ENGINE: another patch has no edited body");
        processor.setStateInformation (state.getData(), (int) state.getSize());
        settle (300);
        const auto& after = processor.modalPartPlaying (0, ModalParts::bodyA);
        auto same = customOf (processor, ModalParts::bodyA) != nullptr && after.modes.size() == before.modes.size();
        for (size_t i = 0; same && i < before.modes.size(); ++i)
            same = after.modes[i].freq == before.modes[i].freq && after.modes[i].db == before.modes[i].db && after.modes[i].ring == before.modes[i].ring;
        expect (same && processor.isModalAdvanced (0), "MODAL ENGINE: the patch saves and loads the edited body exactly, and ADVANCED");
    }

    processor.loadFactoryPreset (neuroWobble);
    settle (200);
    folder.deleteRecursively();
    ModalParts::folderOverride() = oldFolder;
}
