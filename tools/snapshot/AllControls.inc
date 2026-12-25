// Included by Snapshot.cpp: PLAY's "All controls" card for the UI tests and the pictures.

// PLAY with one oscillator's wide card open over the columns ("All controls" in its ... menu), as the editor's tests
// of the whole card use it; false (closed again) for the columns.
bool showAllControls (juce::Component& editor, int osc, bool open = true)
{
    auto* play = findChild<PlayPage> (editor);
    if (play == nullptr)
        return false;
    if (open)
        play->openFullView (osc);
    else
        play->closeFullView();
    settle (300);
    return (play->getFullView() != nullptr) == open;
}

// ILANA_SNAPSHOT_FULL="1": the picture shows PLAY with that oscillator's All controls open; "stereo": with the Stereo pop-up.
void openForPicture (juce::Component& editor, const juce::String& what)
{
    if (what.getIntValue() > 0)
        showAllControls (editor, what.getIntValue() - 1);
    if (what != "stereo")
        return;
    std::vector<juce::Button*> buttons;
    findAll<juce::Button> (editor, buttons);
    for (auto* button : buttons)
        if (button->getButtonText() == "Stereo" && visibleInTree (button))
            button->triggerClick();
}
