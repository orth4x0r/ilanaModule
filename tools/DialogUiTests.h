#pragma once

// The save and confirmation sheets keep keyboard navigation inside their
// visible controls. These checks use a native peer so focus really moves.
inline void runDialogUiTests (IlanaSynthAudioProcessor& processor, IlanaSynthAudioProcessorEditor& editor)
{
    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ilanaDialogTest-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
    tempDir.createDirectory();
    const auto previousDirectory = IlanaSynthAudioProcessor::userPresetDirectoryOverride;
    IlanaSynthAudioProcessor::userPresetDirectoryOverride = tempDir;
    const auto wasOnDesktop = editor.isOnDesktop(), wasVisible = editor.isVisible();
   #if JUCE_LINUX
    // (a bare virtual display has no window manager, and the X error for its
    // missing atom would end the test run; the window works without it)
    if (auto* setHandler = (void* (*) (int (*) (void*, void*))) dlsym (RTLD_DEFAULT, "XSetErrorHandler"))
        setHandler ([] (void*, void*) { return 0; });
   #endif
    if (! wasOnDesktop)
        editor.addToDesktop (0);
    editor.setVisible (true);
    editor.toFront (true);
    settle (100);
    // Focus only moves once the display has made the window active.
    const auto active = settleUntil ([&] { editor.grabKeyboardFocus(); return editor.hasKeyboardFocus (true); });
    expect (active, "the test window takes keyboard focus");

    // Follow the normal key propagation from the focused control up to the
    // sheet, including TextEditor declining Tab and buttons taking Return.
    const auto press = [] (const juce::KeyPress& key)
    {
        for (auto* component = juce::Component::getCurrentlyFocusedComponent(); component != nullptr;
             component = component->getParentComponent())
            if (component->keyPressed (key))
                return true;
        return false;
    };
    const juce::KeyPress tab (juce::KeyPress::tabKey), backTab (juce::KeyPress::tabKey, juce::ModifierKeys::shiftModifier, '\t');
    const auto buttonNamed = [] (juce::Component& parent, const juce::String& name) -> juce::TextButton*
    {
        std::vector<juce::TextButton*> buttons;
        findAll<juce::TextButton> (parent, buttons);
        for (auto* button : buttons)
            if (button->getButtonText() == name)
                return button;
        return nullptr;
    };
    const auto shotsDir = juce::SystemStats::getEnvironmentVariable ("ILANA_UITEST_SHOTS", "");
    const auto shot = [&] (const char* name)
    {
        if (shotsDir.isNotEmpty())
        {
            juce::File (shotsDir).createDirectory();
            save (editor, juce::File (shotsDir).getChildFile (name));
        }
    };

    processor.loadFactoryPreset (juce::jmax (0, processor.getFactoryPresetNames().indexOf ("Init")));
    processor.setPresetMeta ("Keys", "dialog-custom-tag-29c8");
    auto& sheet = editor.getSaveOverlay();
    sheet.show();
    settleUntil ([&] { return sheet.getNameField().hasKeyboardFocus (true); });
    expect (sheet.getTagsField().isVisible() && sheet.getTagsField().getText() == "dialog-custom-tag-29c8",
            "SAVE AS exposes a patch's custom tags on its first open");
    expect (sheet.getNameField().hasKeyboardFocus (true), "SAVE AS starts with NAME focused");
    shot ("dialog-save-custom-tags.png");

    auto* category = findChild<juce::ComboBox> (sheet);
    auto* cancel = buttonNamed (sheet, "CANCEL");
    auto* saveButton = buttonNamed (sheet, "SAVE");
    const std::vector<juce::Component*> order { &sheet.getNameField(), category, &sheet.getAuthorField(),
                                             &sheet.getTagsField(), &sheet.getCommentField(), cancel, saveButton };
    auto forward = true;
    for (auto* expected : order)
    {
        forward = forward && expected != nullptr && expected->hasKeyboardFocus (true);
        forward = press (tab) && forward;
    }
    expect (forward && sheet.getNameField().hasKeyboardFocus (true),
            "Tab follows the save form's reading order and wraps to NAME");
    auto backward = true;
    for (auto it = order.rbegin(); it != order.rend(); ++it)
    {
        backward = press (backTab) && backward;
        backward = backward && *it != nullptr && (*it)->hasKeyboardFocus (true);
    }
    expect (backward, "Shift+Tab traverses and wraps inside SAVE AS");

    sheet.setTagsFieldOpen (false);
    sheet.getAuthorField().grabKeyboardFocus();
    press (tab);
    expect (sheet.getCommentField().hasKeyboardFocus (true), "Tab skips the closed custom-tag field");
    sheet.cancel();
    sheet.show();
    expect (sheet.getTagsField().isVisible(), "reopening SAVE AS restores the current patch's custom tags");

    const auto existing = tempDir.getChildFile ("Dialog Existing.ilanapreset");
    expect (processor.savePresetToFile (existing), "the overwrite test creates a temporary preset");
    sheet.getNameField().setText ("Dialog Existing", false);
    sheet.save();
    expect (sheet.isAskingOverwrite() && ! sheet.getTagsField().isVisible(), "overwrite hides the form fields");
    press (tab);
    const auto firstIsCancel = cancel != nullptr && cancel->hasKeyboardFocus (true);
    press (backTab);
    const auto reverseIsOverwrite = saveButton != nullptr && saveButton->hasKeyboardFocus (true);
    press (tab);
    expect (firstIsCancel && reverseIsOverwrite && cancel->hasKeyboardFocus (true),
            "overwrite Tab and Shift+Tab wrap between CANCEL and OVERWRITE only");
    shot ("dialog-overwrite.png");
    press (juce::KeyPress (juce::KeyPress::escapeKey));
    expect (sheet.isShowing() && ! sheet.isAskingOverwrite() && sheet.getTagsField().isVisible()
                && sheet.getTagsField().getText() == "dialog-custom-tag-29c8",
            "cancelling overwrite restores the custom-tag editor and its text");
    sheet.cancel();

    auto* confirm = findChild<ConfirmOverlay> (editor);
    expect (confirm != nullptr, "the editor has a confirmation sheet");
    if (confirm != nullptr)
    {
        auto answered = false, accepted = false, alternative = false;
        ConfirmOverlay::Choices choices;
        choices.confirmText = "LOAD ANYWAY";
        choices.alternativeText = "SAVE AND LOAD";
        choices.onAlternative = [&] { alternative = true; };
        confirm->ask ("Replace edited patch?", "Save the current patch before loading another preset.", choices,
                      [&] (bool yes, bool) { answered = true; accepted = yes; });
        auto* tick = findChild<juce::ToggleButton> (*confirm);
        auto* cancelConfirm = buttonNamed (*confirm, "CANCEL");
        auto* saveAndLoad = buttonNamed (*confirm, "SAVE AND LOAD");
        auto* loadAnyway = buttonNamed (*confirm, "LOAD ANYWAY");
        const std::vector<juce::Component*> confirmOrder { tick, cancelConfirm, saveAndLoad, loadAnyway };
        auto staysInside = true;
        for (auto* expected : confirmOrder)
        {
            staysInside = press (tab) && staysInside;
            staysInside = staysInside && expected != nullptr && expected->hasKeyboardFocus (true);
        }
        press (tab);
        const auto wraps = tick != nullptr && tick->hasKeyboardFocus (true);
        press (backTab);
        expect (staysInside && wraps && loadAnyway != nullptr && loadAnyway->hasKeyboardFocus (true),
                "confirmation Tab reaches all choices and wraps in both directions");
        shot ("dialog-confirm.png");
        confirm->grabKeyboardFocus();
        press (juce::KeyPress (juce::KeyPress::returnKey));
        expect (alternative && ! answered && ! confirm->isAsking(), "default Return keeps SAVE AND LOAD as the safe choice");

        choices.alternativeText.clear();
        choices.onAlternative = nullptr;
        choices.offerDontAsk = false;
        confirm->ask ("Replace edited patch?", "Load the selected preset?", choices,
                      [&] (bool yes, bool) { answered = true; accepted = yes; });
        press (tab);
        const auto skipsHidden = cancelConfirm != nullptr && cancelConfirm->hasKeyboardFocus (true);
        expect (skipsHidden, "Tab skips hidden confirmation choices and focuses CANCEL");
        press (juce::KeyPress (juce::KeyPress::returnKey));
        // JUCE posts a focused button's click to the native event loop.
        settleUntil ([&] { return answered; });
        expect (answered && ! accepted && ! confirm->isAsking(), "Return on focused CANCEL cancels the request");
        if (confirm->isAsking())
            confirm->finish (false); // Discard the callback before its captures leave scope.
    }

    processor.loadFactoryPreset (juce::jmax (0, processor.getFactoryPresetNames().indexOf ("Init")));
    IlanaSynthAudioProcessor::userPresetDirectoryOverride = previousDirectory;
    tempDir.deleteRecursively();

    // A lit switch shows its focus (its ring was drawn outside the button, so it was clipped away).
    editor.showPage ("MAIN");
    settle (300);
    {
        std::vector<juce::Button*> buttons;
        findAll<juce::Button> (editor, buttons);
        juce::Button* lit = nullptr;
        for (auto* button : buttons)
            if (visibleInTree (button) && button->isEnabled() && button->getToggleState() && button->getWantsKeyboardFocus()
                && button->getProperties().contains ("switch") && ! button->getProperties().contains ("groupName"))
            {
                lit = button;
                break;
            }
        expect (lit != nullptr, "MAIN has a lit switch that takes keyboard focus");
        if (lit != nullptr)
        {
            juce::Component::unfocusAllComponents(); // (it may hold focus already)
            settle (50);
            const auto area = editor.getLocalArea (lit, lit->getLocalBounds());
            const auto before = editor.createComponentSnapshot (area, true, 1.0f);
            // (a focus event still under way from the display can take it back once)
            settleUntil ([&] { lit->grabKeyboardFocus(); settle (50); return lit->hasKeyboardFocus (false); });
            const auto after = editor.createComponentSnapshot (area, true, 1.0f);
            auto changed = 0;
            for (int y = 0; y < before.getHeight(); ++y)
                for (int x = 0; x < before.getWidth(); ++x)
                {
                    const auto a = before.getPixelAt (x, y), b = after.getPixelAt (x, y);
                    if (std::abs ((int) a.getRed() - (int) b.getRed()) + std::abs ((int) a.getGreen() - (int) b.getGreen())
                            + std::abs ((int) a.getBlue() - (int) b.getBlue()) > 60)
                        ++changed;
                }
            expect (lit->hasKeyboardFocus (false), "the lit switch takes keyboard focus");
            expect (changed > 20, "a focused lit switch shows a ring (" + juce::String (changed) + " px changed)");
            shot ("focus-switch-on.png");
        }
    }

    if (shotsDir.isNotEmpty())
    {
        std::vector<juce::ComboBox*> menus;
        findAll<juce::ComboBox> (editor, menus);
        for (const auto bare : { false, true })
            for (auto* menu : menus)
                if (visibleInTree (menu) && menu->isEnabled() && menu->getWidth() > 30
                    && IlanaLookAndFeel::isBare (*menu) == bare)
                {
                    menu->grabKeyboardFocus();
                    shot (bare ? "focus-bare-menu.png" : "focus-menu.png");
                    break;
                }
        std::vector<IconButton*> icons;
        findAll<IconButton> (editor, icons);
        for (auto* icon : icons)
            if (visibleInTree (icon) && icon->isEnabled() && icon->getTooltip().containsIgnoreCase ("save"))
            {
                icon->grabKeyboardFocus();
                shot ("focus-header-save.png");
                break;
            }
    }
    if (! wasVisible)
        editor.setVisible (false);
    if (! wasOnDesktop)
        editor.removeFromDesktop();
}
