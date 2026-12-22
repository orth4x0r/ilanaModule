#pragma once

// For something that will happen, at the machine's own pace (a fixed wait is
// too short on a busy one): returns as soon as it has, false after 10 s.
inline bool settleUntil (const std::function<bool()>& happened)
{
    const auto start = juce::Time::getMillisecondCounter();
    while (! happened())
    {
        if (juce::Time::getMillisecondCounter() - start > 10000)
            return false;
        settle (10);
    }
    return true;
}

// Closing or hiding the browser must cancel both the sounding preview and a
// delayed AUTO-PLAY request, including a quick close/reopen on the same preset.
inline void runBrowserAuditionUiTests (IlanaSynthAudioProcessor& processor, IlanaSynthAudioProcessorEditor& editor)
{
    juce::Component host;
    host.setLookAndFeel (&editor.getLookAndFeel());
    host.setSize (1060, 720);
    PresetPanel panel (processor, nullptr); // No saved browser preferences are changed.
    host.addAndMakeVisible (panel);
    panel.setBounds (host.getLocalBounds());
    panel.onLoad = [&] (int index, std::function<void (bool)> done) { done (processor.loadPresetByIndex (index)); };
    panel.onDockedClose = [&] { panel.setVisible (false); };
    panel.setDocked (true);
    panel.open();

    std::vector<juce::TextButton*> buttons;
    findAll<juce::TextButton> (panel, buttons);
    juce::TextButton* autoPlay = nullptr;
    juce::TextButton* random = nullptr;
    juce::TextButton* close = nullptr;
    for (auto* button : buttons)
    {
        if (button->getButtonText() == "AUTO-PLAY") autoPlay = button;
        if (button->getButtonText() == "RANDOM PRESET") random = button;
        if (button->getTooltip() == "Close the browser") close = button;
    }
    expect (autoPlay != nullptr && random != nullptr && close != nullptr, "browser audition controls are available");
    if (autoPlay == nullptr || random == nullptr || close == nullptr)
        return;

    autoPlay->setToggleState (true, juce::dontSendNotification);
    panel.stepSelection (1);
    settleUntil ([&] { return panel.isAuditioning(); });
    expect (panel.isAuditioning() && panel.isPlayLit(), "AUTO-PLAY previews a selected preset while browsing");
    close->onClick();
    expect (! panel.isOpen() && ! panel.isAuditioning() && ! panel.isPlayLit(), "the docked close button releases its preview note and PLAY indicator");

    panel.open();
    panel.stepSelection (1);
    panel.close();
    settle (160);
    expect (! panel.isAuditioning(), "closing before AUTO-PLAY starts cancels the pending note");

    panel.open();
    panel.stepSelection (1);
    panel.close();
    panel.open();
    settle (160);
    expect (! panel.isAuditioning(), "quickly reopening the same preset does not revive a cancelled preview");

    panel.stepSelection (1);
    autoPlay->setToggleState (false, juce::dontSendNotification);
    autoPlay->onClick();
    autoPlay->setToggleState (true, juce::dontSendNotification);
    settle (160);
    expect (! panel.isAuditioning(), "switching AUTO-PLAY off and back on cancels the old request");

    random->onClick();
    panel.close();
    panel.open();
    settle (160);
    expect (! panel.isAuditioning(), "RANDOM PRESET also cancels its pending preview when the browser closes");

    random->onClick();
    settleUntil ([&] { return panel.isAuditioning(); });
    expect (panel.isAuditioning(), "RANDOM PRESET still previews while the browser remains open");
    panel.setVisible (false);
    expect (! panel.isAuditioning() && ! panel.isPlayLit(), "hiding the browser for a page change releases its preview");

    panel.open();
    panel.setDocked (false);
    panel.startAudition();
    panel.close();
    expect (! panel.isAuditioning() && ! panel.isPlayLit(), "floating browser close releases its note before the fade completes");
    panel.open();
    random->onClick();
    panel.close();
    panel.open();
    settle (160);
    expect (! panel.isAuditioning(), "floating close/reopen cancels pending AUTO-PLAY too");

    panel.stepSelection (-10); // RANDOM PRESET may have landed at the end, with nothing to step on to
    settle (50);
    std::function<void (bool)> answer;
    panel.onLoad = [&] (int index, std::function<void (bool)> done)
    {
        answer = [&, index, done = std::move (done)] (bool accepted) { done (accepted && processor.loadPresetByIndex (index)); };
    };
    panel.stepSelection (1);
    settle (160);
    expect (answer != nullptr && ! panel.isAuditioning(), "AUTO-PLAY waits while the load confirmation is open");
    if (answer != nullptr)
    {
        std::exchange (answer, {}) (true);
        settleUntil ([&] { return panel.isAuditioning(); });
        expect (panel.isAuditioning(), "confirming the preset after the preview delay still auditions it");
    }
    panel.stepSelection (1);
    expect (answer != nullptr, "a second selection asks for its own confirmation");
    if (answer != nullptr)
    {
        panel.close();
        panel.open();
        std::exchange (answer, {}) (true);
        settle (160);
        expect (! panel.isAuditioning(), "confirming after close and reopen leaves the old preview cancelled");
    }
    panel.stepSelection (1);
    expect (answer != nullptr, "a third selection can be cancelled");
    if (answer != nullptr)
    {
        std::exchange (answer, {}) (false);
        settle (160);
        expect (! panel.isAuditioning(), "cancelling the preset confirmation leaves the preview silent");
    }

    auto* search = findChild<juce::TextEditor> (panel);
    expect (search != nullptr && search->onReturnKey != nullptr, "the search field handles Return");
    if (search != nullptr && search->onReturnKey != nullptr)
    {
        search->onReturnKey();
        expect (answer != nullptr, "Return requests a load-and-close confirmation");
        if (answer != nullptr)
        {
            panel.close();
            panel.open();
            std::exchange (answer, {}) (true);
            expect (panel.isOpen(), "a late Return confirmation keeps the newly reopened browser open");
        }
    }

    panel.close();
    host.setLookAndFeel (nullptr);
}
