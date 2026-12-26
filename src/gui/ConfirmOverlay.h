#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "WindowParts.h"

// A small confirm over the whole window, in the theme (UI review 4, S1):
// a title, one line of text, a "Stop asking" switch and two buttons, or
// three with an alternative ("Save and load", review 6). Return confirms,
// Esc or a click outside the panel cancels. The editor shows it before a
// preset load or a new random patch replaces an edited patch, and to report
// a DX7 bank import.
class ConfirmOverlay : public juce::Component
{
public:
    ConfirmOverlay()
    {
        confirmButton.onClick = [this] { finish (true); };
        cancelButton.onClick = [this] { finish (false); };
        alternativeButton.onClick = [this]
        {
            auto done = std::move (alternative);
            alternative = nullptr;
            callback = nullptr;
            setVisible (false);

            if (done != nullptr)
                done();
        };

        for (auto* component : std::initializer_list<juce::Component*> { &confirmButton, &cancelButton, &dontAskAgain })
            addAndMakeVisible (component);

        addChildComponent (alternativeButton);

        setWantsKeyboardFocus (true);
        setFocusContainerType (FocusContainerType::keyboardFocusContainer);
        setVisible (false);
    }

    // Called with whether the user went ahead, and the tick's state.
    using Callback = std::function<void (bool confirmed, bool dontAskAgain)>;

    // Asks; a question already showing is answered "no" first (a second
    // load request replaces it).
    void ask (const juce::String& titleText, const juce::String& messageText, const juce::String& confirmText,
              Callback callbackIn)
    {
        ask (titleText, messageText, { confirmText }, std::move (callbackIn));
    }

    // The buttons: what confirms, what cancels, and an optional third
    // choice (with what it does) between them; offerDontAsk shows the tick.
    struct Choices
    {
        juce::String confirmText, cancelText = "Cancel", alternativeText;
        std::function<void()> onAlternative;
        bool offerDontAsk = true;
    };

    void ask (const juce::String& titleText, const juce::String& messageText, const Choices& choices, Callback callbackIn)
    {
        if (callback != nullptr)
            finish (false);

        title = titleText;
        message = messageText;
        callback = std::move (callbackIn);
        alternative = choices.onAlternative;
        confirmButton.setButtonText (choices.confirmText);
        cancelButton.setButtonText (choices.cancelText);
        alternativeButton.setButtonText (choices.alternativeText);
        alternativeButton.setVisible (choices.alternativeText.isNotEmpty() && alternative != nullptr);
        dontAskAgain.setVisible (choices.offerDontAsk);
        dontAskAgain.setToggleState (false, juce::dontSendNotification);
        resized();

        // The way on is filled in the accent; with a safe alternative ("Save and load") that one is, and the
        // destructive way on is plain (UI review 9, V9-15).
        alternativeButton.setMain (true);
        confirmButton.setMain (! alternativeButton.isVisible());

        if (auto* parent = getParentComponent())
            setBounds (parent->getLocalBounds());

        setVisible (true);
        toFront (true);
        grabKeyboardFocus();
        repaint();
    }

    bool isAsking() const { return isVisible() && callback != nullptr; }

    // For the buttons, the keys and the tests.
    void finish (bool confirmed)
    {
        auto done = std::move (callback);
        callback = nullptr;
        alternative = nullptr;
        setVisible (false);

        if (done != nullptr)
            done (confirmed, dontAskAgain.getToggleState());
    }

    // The third choice, for the tests (does what its button does).
    bool hasAlternative() const { return alternativeButton.isVisible(); }
    juce::String getAlternativeText() const { return alternativeButton.getButtonText(); }
    void chooseAlternative() { alternativeButton.onClick(); }
    juce::String getTitle() const { return title; }

    // As tall as what it says (review 7: a fixed height left an empty band
    // under a one-line message), as wide as its buttons and its switch need.
    juce::Rectangle<int> panelBounds() const
    {
        auto keys = 2 * pad + (dontAskAgain.isVisible() ? switchRoom : 0);
        for (const auto* button : { &cancelButton, &confirmButton, &alternativeButton })
            keys += isOffered (*button) ? widthOf (*button) + Space::s8 : 0;
        const auto width = juce::jmin (juce::jmax (430, keys), getWidth() - 32); // off-grid
        return getLocalBounds().withSizeKeepingCentre (width, 14 + 26 + 4 + messageHeight (width - 2 * pad) + 20 + 28 + pad);
    }

    // As many lines as the message wraps to (up to 8; a report from tell() can be long).
    int messageHeight (int width) const
    {
        return 20 * messageLines (width);
    }

    int messageLines (int width) const
    {
        const juce::Font font (IlanaTheme::font (textSize));
        auto lines = 0;
        for (const auto& paragraph : juce::StringArray::fromLines (message))
            lines += juce::jmax (1, (int) std::ceil ((double) juce::GlyphArrangement::getStringWidthInt (font, paragraph) / juce::jmax (1.0, width * 0.95)));
        return juce::jlimit (1, 8, lines);
    }

    void resized() override
    {
        auto keys = panelBounds().reduced (pad).removeFromBottom (28); // off-grid
        dontAskAgain.setBounds (keys.withWidth (dontAskAgain.preferredWidth()));
        cancelButton.setVisible (isOffered (cancelButton));
        // (Cancel first, the way on last.)
        for (auto* button : { alternativeButton.isVisible() ? &alternativeButton : &confirmButton,
                              alternativeButton.isVisible() ? &confirmButton : &cancelButton,
                              alternativeButton.isVisible() ? &cancelButton : nullptr })
            if (button != nullptr && isOffered (*button))
            {
                button->setBounds (keys.removeFromRight (widthOf (*button)));
                keys.removeFromRight (Space::s8);
            }
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.55f));
        const auto panel = panelBounds().toFloat();
        FloatShadow::paintUnder (g, panel, WindowParts::radius);
        WindowParts::paintCard (g, panel);

        auto area = panel.toNearestInt().reduced (pad, 0).withTrimmedTop (14); // off-grid
        WindowParts::words (g, title, area.removeFromTop (26), 19.7f, IlanaTheme::Ui::text, true); // off-grid
        area.removeFromTop (Space::s4);
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (textSize));
        const auto lines = messageLines (area.getWidth());
        IlanaTheme::drawFitted (g, message, area.removeFromTop (20 * lines), juce::Justification::topLeft, lines);
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        if (! panelBounds().contains (event.getPosition()))
            finish (false);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() == juce::KeyPress::tabKey)
        {
            // Keep Tab inside the question, including when the sheet itself
            // holds focus for its default Return action.
            if (auto* focused = getCurrentlyFocusedComponent(); focused != nullptr && isParentOf (focused))
                focused->moveKeyboardFocusToSibling (! key.getModifiers().isShiftDown());
            else
            {
                const auto controls = createKeyboardFocusTraverser()->getAllComponents (this);
                if (! controls.empty())
                    (key.getModifiers().isShiftDown() ? controls.back() : controls.front())->grabKeyboardFocus();
            }
            return true;
        }

        if (key == juce::KeyPress::escapeKey)
            finish (false);
        else if (key == juce::KeyPress::returnKey)
        {
            // Return takes the solid button.
            if (alternativeButton.isVisible())
                alternativeButton.onClick();
            else
                finish (true);
        }

        return true; // nothing reaches the page underneath while asking
    }

    // A message (an error, a result) inside the editor instead of a desktop
    // alert box, which neither followed the Interface size nor the skin and
    // could open away from the plugin window (Fable U10). Shown on the overlay
    // of the editor `anchor` sits in, else the most recent editor's; with no
    // editor (a test tool) it falls back to the alert box.
    static void tell (juce::Component* anchor, const juce::String& titleText, const juce::String& messageText)
    {
        auto* overlay = over (anchor);
        if (overlay == nullptr || overlay->isAsking())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, titleText, messageText, {}, anchor);
            return;
        }
        Choices choices;
        choices.confirmText = "OK";
        choices.cancelText = {};
        choices.offerDontAsk = false;
        overlay->ask (titleText, messageText, choices, [] (bool, bool) {});
    }

    // The overlay of the editor `anchor` sits in, else the most recent editor's (none in a test tool).
    static ConfirmOverlay* over (juce::Component* anchor)
    {
        for (auto* c = anchor; c != nullptr; c = c->getParentComponent())
            for (auto* child : c->getChildren())
                if (auto* found = dynamic_cast<ConfirmOverlay*> (child))
                    return found;
        return latest().getComponent();
    }

    void parentHierarchyChanged() override
    {
        if (getParentComponent() != nullptr)
            latest() = this;
    }

private:
    static juce::Component::SafePointer<ConfirmOverlay>& latest()
    {
        static juce::Component::SafePointer<ConfirmOverlay> overlay;
        return overlay;
    }

    static constexpr int pad = Space::s16, switchRoom = 118; // off-grid
    static constexpr float textSize = 14.8f;
    static bool isOffered (const juce::Button& button) { return button.getButtonText().isNotEmpty(); }
    static int widthOf (const juce::Button& button) { return juce::jmax (76, WindowParts::textWidth (button.getButtonText(), 15.3f, true) + 28); } // off-grid

    WindowParts::ActionButton confirmButton { {}, true }, cancelButton, alternativeButton { {}, true };
    WindowParts::WordSwitch dontAskAgain { "Stop asking", true };
    juce::String title, message;
    Callback callback;
    std::function<void()> alternative;
};
