#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "../dsp/airwindows/Categories.h"
#include "../dsp/airwindows/DelaySync.h"
#include "FxGlyphs.h"
#include "IlanaLookAndFeel.h"
#include "FxDisplays.h"
#include "HeaderWidgets.h"

// The FX page's shared pieces (UI review 6), outside the editor's anonymous
// namespace so the UI test can find them: the family colours, the library
// (its names, buttons and view), a card's type menu title, the slot blend
// bar and a split group's crossover strip.

// Each effect family has its own colour: drive/distortion warm, modulation
// blue-violet, time and space green-cyan, dynamics teal, filters/EQ pink.
inline juce::Colour fxColour (int type)
{
    // One colour per category, as the library groups them (it read as
    // confetti when colours followed the individual effects).
    switch (type)
    {
        // (The Airwindows category modules, 32-41, wear their function's.)
        case 13: case 9: case 15: case 11: case 12: case 8: case 22: case 34: case 35: case 41:
            return juce::Colour (0xff5cc4e8); // space: reverb, delay, dimension, smear, freeze, haas, widener, AW reverb/delay/stereo
        case 2: case 1: case 3: case 26: case 28: case 30: case 32: case 33: case 39: case 40:
            return juce::Colour (0xffff8a5c); // drive: drive, amp, crush, octaver, feedback, airwindows, AW tape/saturation/console/lo-fi
        case 7: case 6: case 14: case 23: case 24: case 25: case 27: case 5: case 31: case 36:
            return juce::Colour (0xff9a8cff); // motion: chorus .. comb, vocoder, AW modulation
        case 16: case 10: case 17:
            return juce::Colour (0xff7ad98e); // rhythm: trance gate, stutter, tape stop
        case 29: case 18: case 4: case 20: case 21: case 19: case 37: case 38: case 42:
            return juce::Colour (0xffe0c35c); // tone & level: eq, tilt, comp, ott, limiter, utility, AW dynamics/EQ
        default:
            return IlanaTheme::Ui::text3;
    }
}

// An FX card's title as its type menu: the name in the effect's colour and a chevron;
// a click opens the list of effects to swap this slot's module for.
class FxTypeButton : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    FxTypeButton()
    {
        setTooltip ("Change this slot's effect");
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    std::function<void()> onClick;

    void setTitle (const juce::String& newTitle, juce::Colour newColour)
    {
        if (newTitle == title && newColour == colour)
            return;
        title = newTitle;
        colour = newColour;
        repaint();
    }

    // Wide enough for the name and the chevron.
    int preferredWidth() const { return juce::GlyphArrangement::getStringWidthInt (juce::Font (nameFont()), title) + 18; }
    static juce::FontOptions nameFont() { return IlanaTheme::font (17.8f, true); }

    void paint (juce::Graphics& g) override
    {
        const auto ink = isMouseOver() ? colour.brighter (0.35f) : colour;
        g.setColour (ink);
        g.setFont (nameFont());
        IlanaTheme::drawFitted (g, title, getLocalBounds().withTrimmedRight (14), juce::Justification::centredLeft, 1);
        const auto x = juce::jmin ((float) getWidth() - 10.0f, juce::GlyphArrangement::getStringWidth (juce::Font (nameFont()), title) + 6.0f), y = (float) getHeight() * 0.5f;
        juce::Path chevron;
        chevron.startNewSubPath (x, y - 1.3f);
        chevron.lineTo (x + 3.4f, y + 2.0f);
        chevron.lineTo (x + 6.8f, y - 1.3f);
        g.strokePath (chevron, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (onClick != nullptr && getLocalBounds().contains (event.getPosition()))
            onClick();
    }

private:
    juce::String title;
    juce::Colour colour;
};

// ---- The effect library (UI review 6) ----
// Every type once, under what it does, named by its job (S5-19, S6-27,
// I6-26). UI review 7 (I7-28, S7-36): an Airwindows module that does a
// family effect's job is that effect's Airwindows model, not a shelf of its
// own: the library offers it as an AW button beside the effect, and the card
// switches between the two models in place. Airwindows modules with no twin
// (Tape, Console) are entries with an AW tag; the all-in-one module is the
// last row, "More Airwindows". Display only: the saved choice strings and
// indices stay the same.
struct FxLibraryEntry
{
    int type;
    const char* name;
    int twin = -1;               // its Airwindows model's type, or -1
    const char* twinName = nullptr;
};

struct FxLibraryGroup
{
    const char* title;
    int column; // of five; -1 is the row under the columns
    std::vector<FxLibraryEntry> entries;
};

inline const std::vector<FxLibraryGroup>& fxLibraryGroups()
{
    static const std::vector<FxLibraryGroup> groups {
        { "SPACE", 0, { { 13, "Reverb", 34, "Spaces" }, { 9, "Delay", 35, "Echoes" }, { 15, "Dimension" }, { 11, "Smear" }, { 12, "Freeze" },
                        { 8, "Haas" }, { 22, "Widener", 41, "Stereo" } } },
        { "DRIVE", 1, { { 2, "Drive", 33, "Saturation" }, { 1, "Amp" }, { 3, "Crush", 40, "Lo-Fi" }, { 26, "Octaver" }, { 28, "Feedback" },
                        { 32, "Tape" }, { 39, "Console" } } },
        { "MOTION", 2, { { 7, "Chorus", 36, "Ensemble" }, { 6, "Phaser" }, { 14, "Flanger" }, { 23, "Tremolo" }, { 24, "Freq Shift" },
                         { 25, "Ring Mod" }, { 5, "Comb" } } },
        { "RHYTHM", 3, { { 16, "Trance Gate" }, { 10, "Stutter" }, { 17, "Tape Stop" } } },
        { "VOICE", 3, { { 27, "Vowel" }, { 31, "Vocoder" } } },
        { "TONE & LEVEL", 4, { { 42, "Filter" }, { 29, "EQ", 38, "Tone" }, { 18, "Tilt" }, { 4, "Comp", 37, "Glue" }, { 20, "OTT" }, { 21, "Limiter" },
                               { 19, "Utility" } } },
        { "MORE AIRWINDOWS", -1, { { 30, "Airwindows (all)" } } } };
    return groups;
}

// An effect's name, as the library, the card titles and the menus show it.
inline juce::String fxTypeName (int type)
{
    for (const auto& group : fxLibraryGroups())
        for (const auto& entry : group.entries)
        {
            if (entry.type == type)
                return entry.name;
            if (entry.twin == type)
                return entry.twinName;
        }
    return "-";
}

// Airwindows' effects: the all-in-one module and the ten category modules.
inline bool isAirwindowsFxType (int type) { return type == 30 || airwindows::categoryForFxType (type) >= 0; }

// The other model of the same effect (Reverb and its Airwindows model,
// Spaces, each way round), or -1.
inline int fxTwinOf (int type)
{
    for (const auto& group : fxLibraryGroups())
        for (const auto& entry : group.entries)
        {
            if (entry.twin >= 0 && entry.type == type)
                return entry.twin;
            if (entry.twin >= 0 && entry.twin == type)
                return entry.type;
        }
    return -1;
}

// What the AIRWINDOWS badge's tooltip says.
inline juce::String airwindowsBadgeTip (int type)
{
    juce::String text ("Airwindows: Chris Johnson's open-source effects, here as ");
    if (type == 30)
        return text + "one module with every algorithm, grouped by family.";
    const auto category = airwindows::categoryForFxType (type);
    if (category < 0)
        return text + "a module.";
    juce::StringArray names;
    for (const auto algorithm : airwindows::categoryModules()[(size_t) category].algorithms)
        names.add (airwindows::registry()[(size_t) algorithm].name);
    return text + "a choice of " + names.joinIntoString (", ") + ".";
}

// A library entry, as the approved picker draws it (mockup "fxadd"): the
// effect's name on a plain tile with its family's dot (2026-12-24), and the slot number in a small badge once the rack holds it
// (V6-25: a click on it shows its card, as the rack takes each effect once;
// V7-42: its name dims, so it doesn't read as a second one to add). An
// Airwindows model beside its effect is a small "AIRWINDOWS" tag; an
// Airwindows module without a twin draws the same tag inside its own button.
class FxLibraryButton : public juce::TextButton
{
public:
    enum class Kind { effect, airwindowsModel, airwindowsOnly, more };

    // The AIRWINDOWS tag's width and its gap to the effect.
    static constexpr int tagWidth = 70, tagGap = 4;

    FxLibraryButton (int typeIn, const juce::String& name, Kind kindIn = Kind::effect)
        : juce::TextButton (kindIn == Kind::airwindowsModel ? juce::String ("AIRWINDOWS") : name.toUpperCase()), type (typeIn), kind (kindIn) {}

    int getType() const { return type; }
    Kind getKind() const { return kind; }
    int getInRackSlot() const { return inRackSlot; }

    void setInRackSlot (int slot)
    {
        if (slot == inRackSlot)
            return;
        inRackSlot = slot;
        repaint();
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        const auto colour = kind == Kind::more ? IlanaTheme::Ui::text3 : fxColour (type);
        const auto inRack = inRackSlot >= 0;
        auto bounds = getLocalBounds().toFloat();

        if (kind == Kind::airwindowsModel)
        {
            paintTag (g, bounds, colour, inRack, highlighted, down);
            return;
        }

        if (kind == Kind::airwindowsOnly)
        {
            paintTag (g, bounds.removeFromRight ((float) tagWidth), colour, inRack, highlighted, down);
            bounds.removeFromRight ((float) tagGap);
        }

        g.setColour (down ? IlanaTheme::Ui::hover.brighter (0.05f) : highlighted ? IlanaTheme::Ui::hover : IlanaTheme::Ui::raised);
        g.fillRoundedRectangle (bounds, radius);
        g.setColour (inRack ? colour.withAlpha (0.5f) : colour);
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ bounds.getX() + 13.0f, bounds.getCentreY() }));

        auto text = bounds.toNearestInt().withTrimmedLeft (24).withTrimmedRight (6);
        if (inRack)
        {
            const auto badge = text.removeFromRight (16).withSizeKeepingCentre (16, 16).toFloat();
            g.setColour (colour);
            g.fillRoundedRectangle (badge, 5.0f);
            g.setColour (juce::Colour (0xff12080a));
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            g.drawText (juce::String (inRackSlot + 1), badge.toNearestInt(), juce::Justification::centred, false);
            text.removeFromRight (6);
            // Greyed, and says why (N16-5): the rack takes each effect once.
            if (kind != Kind::more && text.getWidth() > 120)
            {
                g.setColour (IlanaTheme::Ui::text3);
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
                g.drawText ("already in chain", text.removeFromRight (78), juce::Justification::centredRight, false);
            }
        }

        if (kind == Kind::more)
        {
            // MORE AIRWINDOWS, then what it is in the hint colour.
            const auto font = juce::Font (IlanaTheme::pillFont());
            const juce::String name ("MORE AIRWINDOWS");
            g.setColour (IlanaTheme::Ui::text);
            g.setFont (font);
            g.drawText (name, text, juce::Justification::centredLeft, false);
            text.removeFromLeft (juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, name)) + 8);
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
            IlanaTheme::drawFitted (g, "every algorithm in one module", text, juce::Justification::centredLeft, 1);
            return;
        }

        g.setColour (inRack ? IlanaTheme::Ui::text3 : IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::minInteractive, true));
        IlanaTheme::drawFitted (g, getButtonText(), text, juce::Justification::centredLeft, 1);
    }

private:
    static constexpr float radius = 6.0f;

    // The small AIRWINDOWS words beside an effect (its family's colour once in the rack).
    void paintTag (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour, bool inRack, bool highlighted, bool down) const
    {
        if (highlighted || down)
        {
            g.setColour (IlanaTheme::Ui::hover);
            g.fillRoundedRectangle (area, radius);
        }
        g.setColour (inRack ? colour : highlighted ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true).withKerningFactor (0.04f));
        IlanaTheme::drawFitted (g, "AIRWINDOWS", area.toNearestInt().reduced (3, 0), juce::Justification::centred, 1);
    }

    int type;
    Kind kind;
    int inRackSlot = -1;
};

// The whole library in five columns (the approved "fxadd" picker): each
// group under a small heading in its family's colour, its Airwindows models
// beside their effects, and a row under the columns with "More Airwindows"
// and what the AIRWINDOWS tags are. The page shows it while the rack is
// empty; + ADD EFFECT opens a copy in a call-out, and a card's type button
// opens one that swaps that slot's effect.
class FxLibraryView : public juce::Component
{
public:
    // slotOf: the slot holding a type, or -1. onPick: a type was clicked.
    FxLibraryView (std::function<int (int)> slotOfIn, std::function<void (int)> onPickIn)
        : slotOf (std::move (slotOfIn)), onPick (std::move (onPickIn))
    {
        const auto add = [this] (int type, const juce::String& name, FxLibraryButton::Kind kind)
        {
            auto button = std::make_unique<FxLibraryButton> (type, name, kind);
            button->onClick = [this, type]
            {
                // (The pick can close the call-out: keep this alive until the end.)
                juce::Component::SafePointer<FxLibraryView> safeThis (this);
                if (onPick != nullptr)
                    onPick (type);
                if (safeThis != nullptr && afterPick != nullptr)
                    afterPick();
            };
            addAndMakeVisible (*button);
            buttons.push_back (std::move (button));
        };

        for (const auto& group : fxLibraryGroups())
            for (const auto& entry : group.entries)
            {
                if (group.column < 0)
                    add (entry.type, "More Airwindows: every algorithm in one module", FxLibraryButton::Kind::more);
                else
                    add (entry.type, entry.name, isAirwindowsFxType (entry.type) ? FxLibraryButton::Kind::airwindowsOnly : FxLibraryButton::Kind::effect);
                if (entry.twin >= 0)
                    add (entry.twin, entry.twinName, FxLibraryButton::Kind::airwindowsModel);
            }

        removeButton.setTooltip ("Take this effect out of the rack");
        removeButton.onClick = [this]
        {
            juce::Component::SafePointer<FxLibraryView> safeThis (this);
            if (onRemove != nullptr)
                onRemove();
            if (safeThis != nullptr && afterPick != nullptr)
                afterPick();
        };
        addChildComponent (removeButton);
        refresh();
    }

    ~FxLibraryView() override
    {
        if (onGone != nullptr)
            onGone();
    }

    // Called after a pick (the call-out closes itself with it).
    std::function<void()> afterPick;
    // The REMOVE EFFECT button's action (shown while replacing a slot's effect).
    std::function<void()> onRemove;
    // Called as the view goes (its call-out closed).
    std::function<void()> onGone;

    // The mockup's measures: five columns 14 apart, 28 px entries 4 apart,
    // a group's heading, 14 between groups, the row under the columns 10 below.
    static constexpr int columns = 5, columnGap = 14, buttonHeight = 28, rowGap = 4, headingHeight = 18,
                         groupGap = 14, footerGap = 10;
    // Its width in a call-out, and the padding there (the call-out's bubble
    // adds 4.5 px around it: 14 / 16 / 12 as drawn).
    static constexpr int calloutWidth = 1012;
    static inline const juce::BorderSize<int> calloutPadding { 10, 12, 8, 12 };

    // The tallest column, headings and entries, and the row under them.
    static int preferredHeight (int rowStep = buttonHeight + rowGap)
    {
        std::array<int, columns> heights {};
        for (const auto& group : fxLibraryGroups())
        {
            if (group.column < 0)
                continue;
            auto& height = heights[(size_t) group.column];
            if (height > 0)
                height += groupGap;
            height += headingHeight + (int) group.entries.size() * rowStep - rowGap;
        }
        return *std::max_element (heights.begin(), heights.end()) + footerGap + rowStep - rowGap;
    }

    // In a call-out: padded, the size the mockup draws it.
    void setPadding (juce::BorderSize<int> newPadding)
    {
        padding = newPadding;
        resized();
    }

    // Replacing a slot's effect (its type button) rather than adding one:
    // slot -1 is adding. The slot's own effect shows its badge; REMOVE EFFECT
    // joins the row under the columns.
    void setReplacing (int slot, int type)
    {
        replacingSlot = slot;
        replacedType = type;
        removeButton.setVisible (slot >= 0 && type > 0);
        refresh();
        resized();
    }

    int getReplacingSlot() const { return replacingSlot; }
    juce::Button& getRemoveButton() { return removeButton; }

    // Marks what is in the rack, and says so in the tooltips.
    void refresh()
    {
        for (auto& button : buttons)
        {
            const auto type = button->getType();
            const auto slot = slotOf != nullptr ? slotOf (type) : -1;
            button->setInRackSlot (slot);
            const auto twin = fxTwinOf (type);
            const auto name = button->getKind() == FxLibraryButton::Kind::airwindowsModel
                                  ? fxTypeName (twin) + ", Airwindows model (" + fxTypeName (type) + ")"
                                  : fxTypeName (type);
            juce::String tip;
            if (replacingSlot >= 0 && slot == replacingSlot)
                tip = name + " is this slot's effect.";
            else if (slot >= 0)
                tip = name + ": already in slot " + juce::String (slot + 1) + ". Click to add another independent copy.";
            else if (replacingSlot >= 0)
                tip = "Put " + name + " in slot " + juce::String (replacingSlot + 1)
                      + (replacedType > 0 ? " in place of " + fxTypeName (replacedType) : juce::String()) + ".";
            else
                tip = "Add " + name + " to the first empty slot.";
            if (button->getKind() == FxLibraryButton::Kind::effect && twin >= 0)
                tip << "\nAIRWINDOWS beside it is its Airwindows model; a card switches between the two.";
            else if (button->getKind() == FxLibraryButton::Kind::airwindowsModel)
                tip << "\nAIRWINDOWS beside an effect is its Airwindows version; a card switches between the two.";
            if (isAirwindowsFxType (type))
                tip << "\n" << airwindowsBadgeTip (type);
            button->setTooltip (tip);
            // The all-in-one module only while a patch already uses it: the
            // family cards' AIRWINDOWS models are the one way in (I8-33).
            if (button->getKind() == FxLibraryButton::Kind::more)
                button->setVisible (slot >= 0);
        }
        resized();
        repaint();
    }

    // The button that adds a type (an Airwindows model's AW button too).
    FxLibraryButton* findButton (int type) const
    {
        for (const auto& button : buttons)
            if (button->getType() == type)
                return button.get();
        return nullptr;
    }

    void paint (juce::Graphics& g) override
    {
        for (const auto& heading : headings)
        {
            g.setColour (heading.colour);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true).withKerningFactor (0.08f));
            g.drawText (heading.text, heading.bounds.withTrimmedLeft (1), juce::Justification::topLeft, false);
        }

        // (What the AIRWINDOWS tags are: their tooltip, in refresh().)
    }

    void resized() override
    {
        headings.clear();
        auto area = padding.subtractedFrom (getLocalBounds());
        // On the page (an empty rack) the rows take the spare height, up to a
        // roomy entry: the library fills its page rather than its top half.
        // (The tallest step that still fits, up to 66, so an empty rack at 1060 x 720
        // has no bare band under the legend: Impeccable audit and re-score.)
        auto rowStep = buttonHeight + rowGap;
        // (The row under the columns only counts while something stands in it.)
        auto footerShown = removeButton.isVisible();
        {
            size_t i = 0;
            for (const auto& group : fxLibraryGroups())
                if (group.column >= 0)
                    for (const auto& entry : group.entries)
                        i += entry.twin >= 0 ? 2 : 1;
            for (; i < buttons.size(); ++i)
                footerShown = footerShown || buttons[i]->isVisible();
        }
        const auto heightAt = [footerShown] (int step) { return preferredHeight (step) - (footerShown ? 0 : footerGap + step - rowGap); };
        while (rowStep < 66 && heightAt (rowStep + 1) <= area.getHeight())
            ++rowStep;
        const auto entryHeight = rowStep - rowGap;
        const auto columnWidth = (area.getWidth() - columnGap * (columns - 1)) / columns;
        std::array<int, columns> y {};
        y.fill (area.getY());
        size_t index = 0;

        const auto placeEntry = [&] (const FxLibraryEntry& entry, int x, int top, int width)
        {
            const auto mainWidth = entry.twin >= 0 ? width - FxLibraryButton::tagWidth - FxLibraryButton::tagGap : width;
            buttons[index++]->setBounds (x, top, mainWidth, entryHeight);
            if (entry.twin >= 0)
                buttons[index++]->setBounds (x + mainWidth + FxLibraryButton::tagGap, top, FxLibraryButton::tagWidth, entryHeight);
        };

        for (const auto& group : fxLibraryGroups())
        {
            if (group.column < 0)
                continue;
            const auto x = area.getX() + group.column * (columnWidth + columnGap);
            auto& top = y[(size_t) group.column];
            if (top > area.getY())
                top += groupGap;
            headings.push_back ({ { x, top, columnWidth, headingHeight - 4 }, group.title,
                                  group.entries.empty() ? IlanaTheme::Ui::text2 : fxColour (group.entries.front().type) });
            top += headingHeight;

            for (const auto& entry : group.entries)
            {
                placeEntry (entry, x, top, columnWidth);
                top += rowStep;
            }
        }

        // The row under the columns: More Airwindows (while a patch uses it),
        // the AIRWINDOWS legend and, replacing a slot's effect, REMOVE EFFECT.
        auto footer = juce::Rectangle<int> (area.getX(), *std::max_element (y.begin(), y.end()) - rowGap + footerGap,
                                            area.getWidth(), entryHeight);
        if (removeButton.isVisible())
        {
            removeButton.setBounds (footer.removeFromRight (136));
            footer.removeFromRight (12);
        }

        for (const auto& group : fxLibraryGroups())
            if (group.column < 0)
                for (const auto& entry : group.entries)
                {
                    auto& more = *buttons[index];
                    placeEntry (entry, footer.getX(), footer.getY(), juce::jmin (columnWidth * 3 + columnGap * 2 - 30, footer.getWidth() / 2));
                    if (more.isVisible())
                        footer.setLeft (more.getRight() + 12);
                }
    }

private:
    struct Heading
    {
        juce::Rectangle<int> bounds;
        juce::String text;
        juce::Colour colour;
    };

    std::function<int (int)> slotOf;
    std::function<void (int)> onPick;
    std::vector<std::unique_ptr<FxLibraryButton>> buttons;
    juce::TextButton removeButton { "REMOVE EFFECT" };
    std::vector<Heading> headings;
    juce::BorderSize<int> padding;
    int replacingSlot = -1, replacedType = 0;
};

// The picker's call-out, drawn as the mockup's: ink 3 with an ink 5 edge,
// 12 px corners and a soft shadow (the editor's own look otherwise, so the
// tooltips and the REMOVE button inside match the page).
class FxPickerLook : public IlanaLookAndFeel
{
public:
    int getCallOutBoxBorderSize (const juce::CallOutBox&) override { return 14; }
    float getCallOutBoxCornerSize (const juce::CallOutBox&) override { return 12.0f; }

    void drawCallOutBoxBackground (juce::CallOutBox&, juce::Graphics& g, const juce::Path& path, juce::Image&) override
    {
        juce::DropShadow (juce::Colours::black.withAlpha (0.6f), 24, { 0, 10 }).drawForPath (g, path);
        g.setColour (IlanaTheme::Ui::raised);
        g.fillPath (path);
        g.setColour (IlanaTheme::Ui::hover);
        g.strokePath (path, juce::PathStrokeType (1.0f));
    }
};

// The page behind the picker, dimmed (the mockup's #05060a at 60 %), so the
// rack shows where the new card lands.
class FxPickerDimmer : public juce::Component
{
public:
    FxPickerDimmer() { setInterceptsMouseClicks (false, false); }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0x9905060a)); }
};

// A splitter group's two crossovers on a frequency axis (I6-27, S5-18):
// LOW | MID | HIGH, the bands the group's slots use lit, each divider
// dragged sideways (double-click resets it). The same two parameters as
// every banded slot uses (fx_split_low, fx_split_high).
class CrossoverStrip : public juce::Component,
                       public juce::SettableTooltipClient,
                       private juce::Timer
{
public:
    explicit CrossoverStrip (IlanaSynthAudioProcessor& p)
        : low (p.apvts.getParameter ("fx_split_low")), high (p.apvts.getParameter ("fx_split_high"))
    {
        setTooltip ("The crossovers: drag a divider to move where the low band ends or the high band starts. "
                    "Every banded slot splits at these two. Double-click a divider to reset it.");
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        startTimerHz (15);
    }

    ~CrossoverStrip() override { endDrag(); }

    // The bands the group's slots work on (LOW, MID, HIGH), lit.
    void setBandsUsed (std::array<bool, 3> used)
    {
        if (used != bandsUsed)
        {
            bandsUsed = used;
            repaint();
        }
    }

    float frequencyOf (bool upper) const
    {
        auto* parameter = upper ? high : low;
        return parameter != nullptr ? parameter->convertFrom0to1 (parameter->getValue()) : (upper ? 2500.0f : 250.0f);
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        IlanaTheme::paintWell (g, bounds, 5.0f);
        const auto lowX = xOf (frequencyOf (false)), highX = xOf (frequencyOf (true));
        const juce::Rectangle<float> regions[] { bounds.withRight (lowX), bounds.withLeft (lowX).withRight (highX), bounds.withLeft (highX) };
        static const char* const names[] { "LOW", "MID", "HIGH" };

        for (int b = 0; b < 3; ++b)
        {
            const auto region = regions[b].reduced (0.0f, 2.0f);
            if (bandsUsed[(size_t) b])
            {
                g.setColour (IlanaTheme::accent().withAlpha (0.16f));
                g.fillRect (region);
            }
            // A band no slot works on passes through dry, and says so (S7-15).
            g.setColour (bandsUsed[(size_t) b] ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            g.drawText (juce::String (names[b]) + (bandsUsed[(size_t) b] ? "" : ": DRY"), region.toNearestInt(), juce::Justification::centred, false);
        }

        for (const auto upper : { false, true })
        {
            const auto x = upper ? highX : lowX;
            const auto active = dragging == (upper ? 2 : 1) || hovered == (upper ? 2 : 1);
            g.setColour (active ? IlanaTheme::accent() : IlanaTheme::Ui::text2);
            g.fillRect (juce::Rectangle<float> (active ? 2.0f : 1.5f, bounds.getHeight() - 4.0f).withCentre ({ x, bounds.getCentreY() }));
            g.fillRoundedRectangle (juce::Rectangle<float> (7.0f, 10.0f).withCentre ({ x, bounds.getCentreY() }), 2.0f);

            // The frequency, on the side with room.
            const auto text = hzText (frequencyOf (upper));
            const auto width = 56.0f;
            const auto label = upper ? juce::Rectangle<float> (x + 7.0f, bounds.getY(), width, bounds.getHeight())
                                     : juce::Rectangle<float> (x - 7.0f - width, bounds.getY(), width, bounds.getHeight());
            g.setColour (IlanaTheme::Ui::text2);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, false, true));
            g.drawText (text, label.toNearestInt(), upper ? juce::Justification::centredLeft : juce::Justification::centredRight, false);
        }
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto nearest = nearestDivider ((float) event.x);
        if (nearest != hovered)
        {
            hovered = nearest;
            repaint();
        }
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        hovered = 0;
        repaint();
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        dragging = nearestDivider ((float) event.x);
        if (auto* parameter = draggedParameter())
            parameter->beginChangeGesture();
        mouseDrag (event);
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        auto* parameter = draggedParameter();
        if (parameter == nullptr)
            return;
        auto frequency = frequencyAt ((float) event.x);
        // The low crossover stays under the high one (and the other way).
        frequency = dragging == 1 ? juce::jmin (frequency, frequencyOf (true) / 1.25f) : juce::jmax (frequency, frequencyOf (false) * 1.25f);
        HandEdit::set (*parameter, parameter->convertTo0to1 (frequency));
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { endDrag(); }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        dragging = nearestDivider ((float) event.x);
        if (auto* parameter = draggedParameter())
        {
            parameter->beginChangeGesture();
            HandEdit::set (*parameter, parameter->getDefaultValue());
        }
        endDrag();
    }

    static juce::String hzText (float hz)
    {
        return hz >= 1000.0f ? juce::String (hz / 1000.0f, hz >= 10000.0f ? 0 : 1) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz";
    }

private:
    static constexpr float lowest = 20.0f, highest = 20000.0f;

    float xOf (float hz) const
    {
        return (float) getWidth() * std::log (juce::jlimit (lowest, highest, hz) / lowest) / std::log (highest / lowest);
    }

    float frequencyAt (float x) const
    {
        return lowest * std::pow (highest / lowest, juce::jlimit (0.0f, 1.0f, x / juce::jmax (1.0f, (float) getWidth())));
    }

    // 1 the low divider, 2 the high one.
    int nearestDivider (float x) const
    {
        return std::abs (x - xOf (frequencyOf (false))) <= std::abs (x - xOf (frequencyOf (true))) ? 1 : 2;
    }

    juce::RangedAudioParameter* draggedParameter() const { return dragging == 1 ? low : (dragging == 2 ? high : nullptr); }

    void endDrag()
    {
        if (auto* parameter = draggedParameter())
            parameter->endChangeGesture();
        dragging = 0;
        repaint();
    }

    void timerCallback() override
    {
        if (! isVisible())
            return;

        const auto now = std::make_pair (frequencyOf (false), frequencyOf (true));
        if (now != shown)
        {
            shown = now;
            repaint();
        }
    }

    juce::RangedAudioParameter* low = nullptr;
    juce::RangedAudioParameter* high = nullptr;
    std::array<bool, 3> bandsUsed {};
    int dragging = 0, hovered = 0;
    std::pair<float, float> shown;
};

// One likely next effect in the rack's last column: a small picture of what it does, its name, a few words on its job
// and a "+". One click adds it (N16-1).
class FxSuggestTile : public juce::Button
{
public:
    explicit FxSuggestTile (int typeIn) : juce::Button (fxTypeName (typeIn)), type (typeIn)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip ("Add " + fxTypeName (type) + " after the selected card: " + hint (type) + ".");
    }

    int getType() const { return type; }

    static juce::String hint (int type)
    {
        switch (type)
        {
            case 13: return "a room around it";
            case 9:  return "echoes in time";
            case 7:  return "wide and soft";
            case 29: return "shape the tone";
            case 4:  return "even it out";
            case 14: return "sweeping comb";
            case 6:  return "moving notches";
            case 2:  return "warmth and grit";
            case 42: return "a moving filter";
            case 21: return "cap the peaks";
            case 20: return "loud and dense";
            case 22: return "more left and right";
            case 3:  return "fewer bits";
            case 23: return "level that pulses";
            case 16: return "chop it in steps";
            case 27: return "make it talk";
            case 15: return "still and wide";
            case 1:  return "a cabinet's bite";
            case 18: return "darker or brighter";
            case 5:  return "a tuned ring";
            case 10: return "repeat a slice";
            default: return {};
        }
    }

    // The effects offered, in the order of how often a sound wants them...
    static std::vector<int> candidates() { return { 13, 9, 7, 29, 4, 14, 6, 2, 42, 21, 20, 22, 3, 23, 16, 27, 15, 1, 18, 5, 10 }; }

    // ...after an effect of this type: tone and level come first after a space, a space after the rest.
    static std::vector<int> candidatesAfter (int type)
    {
        auto list = candidates();
        const auto family = fxColour (type);
        if (type > 0 && family == fxColour (13))
            std::stable_partition (list.begin(), list.end(), [] (int offered) { return fxColour (offered) == fxColour (29); });
        return list;
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        // Not in the rack yet, so grey until the pointer is on it.
        const auto colour = highlighted ? fxColour (type) : IlanaTheme::Ui::text2;
        g.setColour (down ? IlanaTheme::Ui::raised : highlighted ? IlanaTheme::Ui::hover : IlanaTheme::Ui::panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 8.0f);

        const auto middle = (float) getHeight() * 0.5f;
        const auto picture = juce::Rectangle<float> (50.0f, 36.0f).withPosition (8.0f, middle - 18.0f);
        g.setColour (IlanaTheme::Ui::well);
        g.fillRoundedRectangle (picture, 5.0f);
        FxGlyphs::paint (g, type, picture.reduced (5.0f, 6.0f), colour);

        const auto words = getLocalBounds().withTrimmedLeft (70).withTrimmedRight (36);
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (15.9f, true));
        IlanaTheme::drawFitted (g, getButtonText().toUpperCase(), words.withHeight (18).withBottomY (getHeight() / 2 + 2), juce::Justification::centredLeft, 1);
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (13.7f));
        IlanaTheme::drawFitted (g, hint (type), words.withHeight (16).withY (getHeight() / 2 + 1), juce::Justification::centredLeft, 1);

        const auto plus = juce::Point<float> ((float) getWidth() - 18.0f, middle);
        g.setColour (highlighted ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.fillRect (juce::Rectangle<float> (9.0f, 1.4f).withCentre (plus));
        g.fillRect (juce::Rectangle<float> (1.4f, 9.0f).withCentre (plus));
    }

private:
    int type;
};
