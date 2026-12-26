#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "AnimationUtils.h"
#include "IlanaLookAndFeel.h"
#include "ModNames.h"
#include "ParamControls.h"
#include "WindowParts.h"

// Hovering a modulated knob for a moment opens a small card beside it that
// lists every source routed into it: its colour, name and depth, and a live
// bar of what it is adding right now (the source's value, shaped by the
// slot's polarity and curve, times the depth). Vital shows the same on its
// knobs. One card for the whole editor: it lives in the editor's content so
// it is never clipped by a card. Its rows are live controls too: drag one
// sideways (or up and down) to set that routing's depth, shift for fine,
// double-click for zero; right-click to bypass or remove it.
//
// The same card opens for a source (a macro in the bottom strip, a source
// chip): then it lists where the source goes, and warns about targets whose
// module is off ("FX Reverb is switched off"), which such a routing can't be
// heard through (UI review 6, V6-26 / S6-15). A macro's card also holds
// its EVOLVE (the macro drifting on its own within a range, and how fast)
// and FREEZE: per-macro behaviour lives on the macro (review 8, I8-13).
class ModHoverPopup : public juce::Component,
                      private IlanaAnim::FrameTimer
{
public:
    explicit ModHoverPopup (IlanaSynthAudioProcessor& processor) : processorRef (processor)
    {
        freezeButton.setTooltip ("Freeze\nKeeps every evolving macro where it has drifted to, and stops the drift (all macros).");
        freezeButton.onClick = [this] { processorRef.performEdit ("Freeze Evolve", [this] { processorRef.freezeEvolve(); }); };
        addChildComponent (freezeButton);

        setAlwaysOnTop (true);
        setRepaintsOnMouseActivity (true);
        FloatShadow::attach (*this, WindowParts::radius);
        claim();
    }

    // The knobs' hover hooks are process-wide: the editor the mouse is in
    // takes them (each plugin instance's editor has its own popup).
    void claim()
    {
        if (instance() == this)
            return;
        instance() = this;
        modHoverHooks().show = [] (juce::Component& knob, int destination, const juce::String& text) { showFor (knob, destination, text); };
        modHoverHooks().hide = [] (const juce::Component& knob) { hideFor (knob); };
        modHoverHooks().engaged = [] (const juce::Component& knob)
        {
            auto* popup = instance();
            return popup != nullptr && popup->isShowingFor (knob) && popup->isEngaged();
        };
        modHoverHooks().showSource = [] (juce::Component& anchor, int source)
        {
            if (auto* popup = instance(); popup != nullptr && source > 0)
                popup->openForSource (anchor, source);
        };
    }

    ~ModHoverPopup() override
    {
        dismiss();

        if (instance() == this)
        {
            instance() = nullptr;
            modHoverHooks() = {};
        }
    }

    // Called by a knob as the mouse enters (after its hover delay) and leaves.
    static void showFor (juce::Component& knob, int destination, const juce::String& title)
    {
        if (auto* popup = instance(); popup != nullptr && destination != 0)
            popup->open (knob, destination, title);
    }

    static void hideFor (const juce::Component& knob)
    {
        if (auto* popup = instance(); popup != nullptr && popup->owner.getComponent() == &knob)
            popup->dismiss();
    }

    static ModHoverPopup*& instance()
    {
        static ModHoverPopup* popup = nullptr;
        return popup;
    }

    bool isShowingFor (const juce::Component& knob) const { return isVisible() && owner.getComponent() == &knob; }
    bool isShowingSource() const { return isVisible() && sourceMode; }
    int getNumRows() const { return (int) rows.size(); }
    int getRowSlot (int row) const { return juce::isPositiveAndBelow (row, getNumRows()) ? rows[(size_t) row].slot : -1; }
    // Why a row's target can't be heard now (empty when it can); the tests.
    juce::String getRowWarning (int row) const { return juce::isPositiveAndBelow (row, getNumRows()) ? rows[(size_t) row].idle : juce::String(); }
    bool isEngaged() const { return isMouseOver (true) || dragRow >= 0 || menuOpen; }
    // A macro's EVOLVE controls on its card (null on other cards); the tests.
    ValueSliderControl* getEvolveAmount() const { return evolveAmount.get(); }
    ValueSliderControl* getEvolveRate() const { return evolveRate.get(); }
    juce::Button& getFreezeButton() { return freezeButton; }
    void close() { dismiss(); }

    juce::Rectangle<int> getRowBounds (int row) const
    {
        return { Space::s6, padTop + headerHeight + row * rowHeight(), getWidth() - 2 * Space::s6, rowHeight() };
    }

    enum class RowAction { toggleBypass = 1, remove };

    // A row's right-click menu choice (public for the tests).
    void applyRowAction (int row, RowAction action)
    {
        const auto slot = getRowSlot (row);

        if (slot < 0)
            return;

        const auto bypassed = rows[(size_t) row].bypass;
        processorRef.performEdit (action == RowAction::remove ? "Remove modulation"
                                  : bypassed                  ? "Enable modulation"
                                                              : "Bypass modulation",
                                  [&]
                                  {
                                      if (action == RowAction::remove)
                                          processorRef.clearModSlot (slot);
                                      else
                                          withGesture (slot, "byp", [&] (juce::RangedAudioParameter& p)
                                                       { HandEdit::set (p, p.convertTo0to1 (bypassed ? 0.0f : 1.0f)); });
                                  });

        refresh();
    }

    void mouseMove (const juce::MouseEvent& event) override { setHoverRow (rowAt (event.position.toInt())); }
    void mouseExit (const juce::MouseEvent&) override { setHoverRow (-1); }

    void mouseDown (const juce::MouseEvent& event) override
    {
        const auto row = rowAt (event.position.toInt());

        if (row < 0)
            return;

        if (event.mods.isPopupMenu())
        {
            showRowMenu (row);
            return;
        }

        dragRow = row;
        dragSlot = rows[(size_t) row].slot;
        dragStartDepth = rows[(size_t) row].depth;
        dragParameter = processorRef.apvts.getParameter (processorRef.getModSlotParamId (dragSlot, "amt"));

        if (dragParameter != nullptr)
        {
            processorRef.beginEdit (ModNames::source (rows[(size_t) row].source) + " depth");
            dragParameter->beginChangeGesture();
        }
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (dragRow < 0 || dragParameter == nullptr)
            return;

        // Sideways along the bar, or up and down like the knob's rings.
        const auto fine = event.mods.isShiftDown() ? 0.2f : 1.0f;
        const auto travel = (float) (event.getDistanceFromDragStartX() - event.getDistanceFromDragStartY());
        setDragDepth (dragStartDepth + travel * 0.006f * fine);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragParameter != nullptr)
        {
            dragParameter->endChangeGesture();
            processorRef.endEdit();
        }

        dragParameter = nullptr;
        dragRow = -1;
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        if (dragParameter != nullptr)
        {
            dragParameter->endChangeGesture();
            processorRef.endEdit();
            dragParameter = nullptr;
            dragRow = -1;
        }

        const auto row = rowAt (event.position.toInt());

        if (row < 0 || event.mods.isPopupMenu())
            return;

        processorRef.performEdit ("Zero " + ModNames::source (rows[(size_t) row].source) + " depth", [&]
        {
            withGesture (rows[(size_t) row].slot, "amt", [] (juce::RangedAudioParameter& p)
                         { HandEdit::set (p, p.convertTo0to1 (0.0f)); });
        });
        refresh();
    }

    void paint (juce::Graphics& g) override
    {
        using WindowParts::words;
        const auto left = juce::Justification::centredLeft, right = juce::Justification::centredRight;
        WindowParts::paintCard (g, getLocalBounds().toFloat());

        auto area = getLocalBounds().reduced (padX, 0).withTrimmedTop (padTop);
        auto header = area.removeFromTop (headerHeight);
        const auto value = ! sourceMode                 ? knobValue()
                           : rows.empty()               ? juce::String ("no targets")
                                                        : juce::String ((int) rows.size()) + (rows.size() == 1 ? " target" : " targets");
        const auto valueSize = sourceMode ? 14.2f : 15.0f;
        words (g, value, header.removeFromRight (WindowParts::textWidth (value, valueSize, ! sourceMode)), valueSize,
               sourceMode ? IlanaTheme::Ui::text3 : IlanaTheme::Ui::text, ! sourceMode, right);
        words (g, title, header.withTrimmedRight (Space::s8), WindowParts::titleSize, sourceMode ? modSourceColour (cardSource) : knobColour, true, left);

        for (int index = 0; index < (int) rows.size(); ++index)
        {
            const auto& row = rows[(size_t) index];
            auto line = area.removeFromTop (rowHeight());

            if (index == dragRow || (index == hoverRow && dragRow < 0))
            {
                g.setColour (IlanaTheme::Ui::hover.withAlpha (index == dragRow ? 0.85f : 0.5f));
                g.fillRoundedRectangle (getRowBounds (index).toFloat(), 6.0f);
            }

            // A target that can't be heard goes grey; the line under the rows says why.
            const auto quiet = row.bypass || row.idle.isNotEmpty();
            const auto colour = quiet ? IlanaTheme::Ui::text3 : modSourceColour (row.source);
            const auto ink = quiet ? IlanaTheme::Ui::text3 : IlanaTheme::Ui::text;

            if (! sourceMode)
            {
                g.setColour (colour);
                g.fillEllipse (line.removeFromLeft (14).toFloat().withTrimmedRight (6.0f).withSizeKeepingCentre (7.2f, 7.2f));
            }

            const auto name = sourceMode ? ModNames::destination (row.destination, processorRef) : ModNames::sourceUpper (row.source, &processorRef);
            words (g, name, line.removeFromLeft (nameWidth()), 15.0f, ink);
            words (g, row.bypass ? juce::String ("Off") : MenuLook::amountText (Mod::shownPercent (row.depth, row.bipolar), row.bipolar),
                   line.removeFromRight (valueWidth), 14.8f, ink, true, right);

            // The depth from the centre (right is up, left down; both ways where it swings both), and a dot at what
            // it adds right now.
            const auto bar = line.toFloat().withSizeKeepingCentre ((float) line.getWidth(), 4.0f);
            const auto half = bar.getWidth() * 0.5f;
            const auto depth = juce::jlimit (-1.0f, 1.0f, row.depth) * half;
            g.setColour (IlanaTheme::Ui::track);
            g.fillRoundedRectangle (bar, 2.0f);
            g.setColour (colour);
            const auto from = row.bipolar ? -std::abs (depth) : juce::jmin (0.0f, depth);
            const auto to = row.bipolar ? std::abs (depth) : juce::jmax (0.0f, depth);
            g.fillRoundedRectangle (bar.withX (bar.getCentreX() + from).withWidth (juce::jmax (2.0f, to - from)), 2.0f);

            if (! quiet)
            {
                g.setColour (IlanaTheme::Ui::text);
                g.fillEllipse (juce::Rectangle<float> (6.8f, 6.8f).withCentre ({ bar.getCentreX() + juce::jlimit (-1.0f, 1.0f, row.live) * half, bar.getCentreY() }));
            }
        }

        // Why the grey rows do nothing, one line each.
        for (const auto& warning : warnings)
            words (g, warning.substring (0, 1).toUpperCase() + warning.substring (1) + ": no effect now", area.removeFromTop (warningHeight),
                   WindowParts::noteSize, warningColour());

        if (sourceMode && rows.empty())
            words (g, "Drag it onto any knob.", area.removeFromTop (rowHeight()), WindowParts::textSize, IlanaTheme::Ui::text2);

        if (evolveMacro >= 0)
            paintEvolve (g);
    }

    // A macro's EVOLVE: a hairline, its name, where the macro is set and
    // where it has drifted to, then its two sliders' labels.
    void paintEvolve (juce::Graphics& g)
    {
        const auto section = evolveArea();
        WindowParts::paintRule (g, section);

        const auto header = section.withTrimmedTop (evolveTop).withHeight (evolveRowHeight);
        WindowParts::words (g, "EVOLVE", header, 14.2f, IlanaTheme::Ui::text, true);

        if (readParam ("macro" + juce::String (evolveMacro + 1) + "_evolve") > 0.0005f)
        {
            // Set (a tick) and drifted to (a dot), left of Freeze.
            const auto bar = juce::Rectangle<float> ((float) section.getX() + (float) evolveLabelWidth, (float) header.getCentreY() - 2.0f, 80.0f, 4.0f);
            g.setColour (IlanaTheme::Ui::track);
            g.fillRoundedRectangle (bar, 2.0f);
            const auto set = readParam ("macro" + juce::String (evolveMacro + 1));
            const auto now = processorRef.macroValue (evolveMacro);
            g.setColour (IlanaTheme::Ui::text2);
            g.fillRect (bar.getX() + bar.getWidth() * set - 1.0f, bar.getY() - 3.0f, 2.0f, bar.getHeight() + 6.0f);
            g.setColour (modSourceColour (cardSource));
            g.fillEllipse (juce::Rectangle<float> (7.2f, 7.2f).withCentre ({ bar.getX() + bar.getWidth() * now, bar.getCentreY() }));
        }

        for (auto* slider : { evolveAmount.get(), evolveRate.get() })
            if (slider != nullptr)
                WindowParts::words (g, slider == evolveAmount.get() ? "Amount" : "Rate",
                                    { section.getX(), slider->getY(), evolveLabelWidth, slider->getHeight() }, WindowParts::noteSize, IlanaTheme::Ui::text3);
    }

    void resized() override
    {
        if (evolveMacro < 0)
            return;

        auto section = evolveArea().withTrimmedTop (evolveTop);
        freezeButton.setBounds (section.removeFromTop (evolveRowHeight).removeFromRight (freezeButton.preferredWidth()));
        for (auto* slider : { evolveAmount.get(), evolveRate.get() })
            if (slider != nullptr)
                slider->setBounds (section.removeFromTop (evolveRowHeight).withTrimmedLeft (evolveLabelWidth).reduced (0, 2));
    }

    static juce::Colour warningColour() { return juce::Colour (0xffffb35c); }

private:
    struct Row
    {
        int slot = -1;
        int source = 0;
        int destination = 0;
        float depth = 0.0f;
        float live = 0.0f;
        bool bypass = false;
        bool bipolar = false;
        bool negative = false;
        juce::String idle;
    };

    // (off-grid: the pictures' numbers)
    static constexpr int padTop = 5, padX = 14, headerHeight = 28, warningHeight = 17, valueWidth = 48, padBottom = 9;
    int rowHeight() const { return sourceMode ? 22 : 24; }
    static constexpr int maxRows = 12;

    // A knob's card is as wide as its title and its sources' names need,
    // so it covers no more of the page than it must (S8-35).
    int nameWidth() const { return sourceMode ? 134 : knobNameWidth; }
    int cardWidth() const { return sourceMode ? 266 : knobCardWidth; }

    void fitKnobCard()
    {
        auto widest = 0;
        for (const auto& row : rows)
            widest = juce::jmax (widest, WindowParts::textWidth (ModNames::sourceUpper (row.source, &processorRef), 15.0f));
        knobNameWidth = juce::jlimit (48, 120, widest + Space::s8);
        const auto titleWidth = WindowParts::textWidth (title, WindowParts::titleSize, true) + Space::s12 + WindowParts::textWidth (knobValue(), 15.0f, true);
        knobCardWidth = juce::jlimit (180, 280, 2 * padX + juce::jmax (titleWidth, 14 + knobNameWidth + 70 + valueWidth));
    }

    // The knob's own value, right of its name.
    juce::String knobValue() const
    {
        const auto* knob = dynamic_cast<const KnobControl*> (owner.getComponent());
        const auto* parameter = knob != nullptr ? processorRef.apvts.getParameter (knob->getParameterId()) : nullptr;
        return parameter != nullptr ? parameter->getCurrentValueAsText() : juce::String();
    }

    static constexpr int evolveTop = 6, evolveRowHeight = 22, evolveLabelWidth = 62;
    static constexpr int evolveHeight = evolveTop + 3 * evolveRowHeight;

    int cardHeight() const
    {
        const auto shownRows = juce::jmax (sourceMode ? 1 : 0, (int) rows.size());
        return padTop + headerHeight + shownRows * rowHeight() + warnings.size() * warningHeight + (evolveMacro >= 0 ? Space::s6 + evolveHeight : 0) + padBottom;
    }

    // The EVOLVE section: the bottom of a macro's card.
    juce::Rectangle<int> evolveArea() const
    {
        return getLocalBounds().reduced (padX, 0).withTrimmedBottom (padBottom).removeFromBottom (evolveHeight);
    }

    float readParam (const juce::String& id) const
    {
        const auto* value = processorRef.apvts.getRawParameterValue (id);
        return value != nullptr ? value->load() : 0.0f;
    }

    // A macro's card carries its EVOLVE sliders; other cards none.
    void setEvolveMacro (int macro)
    {
        if (macro == evolveMacro)
            return;

        evolveAmount.reset();
        evolveRate.reset();
        evolveMacro = macro;
        freezeButton.setVisible (macro >= 0);

        if (macro < 0)
            return;

        const auto prefix = "macro" + juce::String (macro + 1);
        evolveAmount = std::make_unique<ValueSliderControl> (processorRef.apvts, prefix + "_evolve");
        evolveRate = std::make_unique<ValueSliderControl> (processorRef.apvts, prefix + "_evolve_rate");
        for (auto* slider : { evolveAmount.get(), evolveRate.get() })
        {
            slider->getSlider().setColour (juce::Slider::rotarySliderFillColourId, modSourceColour (cardSource));
            addAndMakeVisible (*slider);
        }
    }

    void open (juce::Component& knob, int destinationIn, const juce::String& titleIn)
    {
        owner = &knob;
        sourceMode = false;
        setEvolveMacro (-1);
        destination = destinationIn;
        title = titleIn;
        if (const auto* control = dynamic_cast<const KnobControl*> (&knob))
            knobColour = control->getArcColour();
        readRows();
        fitKnobCard();

        if (rows.empty() || getParentComponent() == nullptr)
        {
            dismiss();
            return;
        }

        // Beside the knob, to the right unless that runs off the content.
        auto* parent = getParentComponent();
        const auto knobArea = parent->getLocalArea (&knob, knob.getLocalBounds());
        const auto height = cardHeight();
        auto x = knobArea.getRight() + 4;

        if (x + cardWidth() > parent->getWidth() - 6)
            x = knobArea.getX() - cardWidth() - 4;

        const auto y = juce::jlimit (6, juce::jmax (6, parent->getHeight() - height - 6), knobArea.getY());
        setBounds (juce::jmax (6, x), y, cardWidth(), height);
        setVisible (true);
        toFront (false);
        startTimerHz (30);
        repaint();
    }

    // A source's card: above its macro or chip (they sit at the bottom).
    void openForSource (juce::Component& anchor, int source)
    {
        if (getParentComponent() == nullptr)
            return;

        owner = &anchor;
        sourceMode = true;
        cardSource = source;
        title = ModNames::sourceUpper (source, &processorRef);
        leaveSeconds = 0.0f;
        setEvolveMacro (Mod::macroIndexFor ((Mod::Source) source));
        readRows();
        placeAboveAnchor();
        setVisible (true);
        toFront (false);
        startTimerHz (30);
        repaint();
    }

    void placeAboveAnchor()
    {
        auto* parent = getParentComponent();

        if (parent == nullptr || owner == nullptr)
            return;

        const auto anchorArea = parent->getLocalArea (owner.getComponent(), owner->getLocalBounds());
        const auto height = cardHeight();
        const auto x = juce::jlimit (6, juce::jmax (6, parent->getWidth() - cardWidth() - 6), anchorArea.getX());
        const auto y = juce::jmax (6, anchorArea.getY() - height - 4);
        setBounds (x, y, cardWidth(), height);
        resized(); // (the same size for another macro still moves its sliders)
    }

    void dismiss()
    {
        if (dragParameter != nullptr)
        {
            dragParameter->endChangeGesture();
            processorRef.endEdit();
        }

        dragParameter = nullptr;
        dragRow = -1;
        hoverRow = -1;
        owner = nullptr;
        sourceMode = false;
        setVisible (false);
        stopTimer();
        // (Not from inside a slider's own callback: the card is hidden and
        // its sliders go when it next opens for something else.)
    }

    void readRows()
    {
        rows.clear();
        warnings.clear();

        for (int i = 0; i < Mod::maxSlots && (int) rows.size() < maxRows; ++i)
        {
            const auto slot = processorRef.readModSlot (i);

            if (slot.source == Mod::Source::None || slot.destination == 0)
                continue;

            if (sourceMode ? (int) slot.source != cardSource : slot.destination != destination)
                continue;

            Row row;
            row.slot = i;
            row.source = (int) slot.source;
            row.destination = slot.destination;
            row.depth = Mod::visualDepth (slot);
            row.bipolar = Mod::isBipolarRoute (slot);
            row.negative = slot.polarity == Mod::Polarity::Negative;
            row.bypass = slot.bypass;
            row.live = Mod::shape (slot, processorRef.getSourceDisplayValue ((int) slot.source)) * slot.depth;

            // (A knob's card is about the knob: its module's state shows on
            // the page already.)
            if (sourceMode)
                row.idle = ModNames::whyDestinationIsIdle (processorRef, slot.destination);

            if (row.idle.isNotEmpty() && ! row.bypass && warnings.size() < 3)
                warnings.addIfNotAlreadyThere (row.idle);

            rows.push_back (row);
        }
    }

    void timerCallback() override { refresh(); }

    void refresh()
    {
        if (owner == nullptr || ! shownInTree (*owner))
        {
            dismiss();
            return;
        }

        // A source's card closes a moment after the mouse leaves both it and
        // its macro or chip (a knob closes its own). A held card (the tests,
        // snapshots) stays.
        if (sourceMode && ! menuOpen && dragRow < 0 && ! held)
        {
            // (A slider being dragged keeps it, wherever the mouse goes.)
            if (owner->isMouseOver (true) || isMouseOver (true) || isMouseButtonDown (true))
                leaveSeconds = 0.0f;
            else if ((leaveSeconds += frameSeconds()) > 0.3f)
            {
                dismiss();
                return;
            }
        }

        if (dragRow >= 0)
        {
            repaint();
            return;
        }

        const auto count = rows.size();
        const auto warningCount = warnings.size();
        readRows();

        if (rows.empty() && ! sourceMode)
            dismiss();
        else if ((rows.size() != count || warnings.size() != warningCount) && dragRow < 0)
        {
            if (sourceMode)
            {
                placeAboveAnchor();
                repaint();
            }
            else
                open (*owner, destination, title);
        }
        else
            repaint();
    }

    int rowAt (juce::Point<int> position) const
    {
        for (int row = 0; row < (int) rows.size(); ++row)
            if (getRowBounds (row).contains (position))
                return row;
        return -1;
    }

    void setHoverRow (int row)
    {
        if (row != hoverRow)
        {
            hoverRow = row;
            setMouseCursor (row >= 0 ? juce::MouseCursor::UpDownLeftRightResizeCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void setDragDepth (float depth)
    {
        depth = juce::jlimit (-1.0f, 1.0f, depth);
        const auto negative = juce::isPositiveAndBelow (dragRow, getNumRows()) && rows[(size_t) dragRow].negative;
        HandEdit::set (*dragParameter, dragParameter->convertTo0to1 (negative ? -depth : depth));

        if (juce::isPositiveAndBelow (dragRow, getNumRows()))
            rows[(size_t) dragRow].depth = depth;

        repaint();
    }

    template <typename Change>
    void withGesture (int slot, const char* field, Change&& change)
    {
        if (auto* parameter = processorRef.apvts.getParameter (processorRef.getModSlotParamId (slot, field)))
        {
            parameter->beginChangeGesture();
            change (*parameter);
            parameter->endChangeGesture();
        }
    }

    void showRowMenu (int row)
    {
        const auto slot = rows[(size_t) row].slot;
        const auto routing = processorRef.readModSlot (slot);
        const auto stereoAllowed = Mod::canBeStereoAnywhere (routing.destination);

        juce::PopupMenu menu;
        MenuLook::addTitle (menu, ModNames::source ((int) routing.source), modSourceColour ((int) routing.source),
                            MenuLook::amountText (Mod::shownPercent (routing.depth, Mod::isBipolarRoute (routing)), Mod::isBipolarRoute (routing)));
        menu.addItem (11, "Up only", true, routing.polarity == Mod::Polarity::Unipolar);
        menu.addItem (12, "Down only", true, routing.polarity == Mod::Polarity::Negative);
        menu.addItem (13, "Both ways", true, routing.polarity == Mod::Polarity::Bipolar);
        menu.addItem (14, "Auto", true, routing.polarity == Mod::Polarity::Natural);
        menu.addSeparator();
        menu.addItem (15, "Stereo", stereoAllowed, routing.stereo && stereoAllowed);
        menu.addSeparator();
        menu.addItem ((int) RowAction::toggleBypass, "Bypass", true, rows[(size_t) row].bypass);
        if (ModNames::openMatrixRow() != nullptr)
            menu.addItem (16, "Open in MATRIX");
        menu.addItem ((int) RowAction::remove, "Remove");
        menuOpen = true;
        MenuLook::show (menu, IlanaTheme::menuOptions (this).withTargetScreenArea (localAreaToGlobal (getRowBounds (row))),
                            [safeThis = juce::Component::SafePointer<ModHoverPopup> (this), slot, stereo = routing.stereo] (int result)
                            {
                                if (safeThis == nullptr)
                                    return;

                                safeThis->menuOpen = false;
                                if (result <= 0)
                                    return;

                                if (result >= 11 && result <= 14)
                                {
                                    const Mod::Polarity choices[] { Mod::Polarity::Unipolar, Mod::Polarity::Negative,
                                                                    Mod::Polarity::Bipolar, Mod::Polarity::Natural };
                                    const auto choice = (int) choices[result - 11];
                                    safeThis->processorRef.performEdit ("Modulation polarity", [&]
                                    { safeThis->processorRef.setModSlotValue (slot, "pol", (float) choice); });
                                    safeThis->refresh();
                                    return;
                                }
                                if (result == 15)
                                {
                                    safeThis->processorRef.performEdit ("Stereo modulation", [&]
                                    { safeThis->processorRef.setModSlotValue (slot, "stereo", stereo ? 0.0f : 1.0f); });
                                    safeThis->refresh();
                                    return;
                                }
                                if (result == 16 && ModNames::openMatrixRow() != nullptr)
                                {
                                    ModNames::openMatrixRow() (slot);
                                    safeThis->dismiss();
                                    return;
                                }

                                // The row may have moved while the menu was open.
                                for (int index = 0; index < safeThis->getNumRows(); ++index)
                                    if (safeThis->getRowSlot (index) == slot)
                                        return safeThis->applyRowAction (index, (RowAction) result);
                            });
    }

    // Visible up to the window (a page switch hides the knob's page; the
    // window itself is not asked). Not
    // IlanaAnim::showing (*this), which is false for an editor rendered off screen.
    static bool shownInTree (const juce::Component& component)
    {
        for (auto* c = &component; c != nullptr && c->getParentComponent() != nullptr; c = c->getParentComponent())
            if (! c->isVisible())
                return false;
        return true;
    }

public:
    // A source card that stays until closed (tests and snapshots).
    void holdOpen (bool shouldHold) { held = shouldHold; }

private:
    IlanaSynthAudioProcessor& processorRef;
    juce::Component::SafePointer<juce::Component> owner;
    int destination = 0;
    int cardSource = 0;
    bool sourceMode = false, held = false;
    float leaveSeconds = 0.0f;
    juce::String title;
    juce::Colour knobColour { IlanaTheme::Ui::text };
    std::vector<Row> rows;
    juce::StringArray warnings;
    int hoverRow = -1;
    int dragRow = -1;
    int dragSlot = -1;
    float dragStartDepth = 0.0f;
    juce::RangedAudioParameter* dragParameter = nullptr;
    bool menuOpen = false;
    int evolveMacro = -1;
    int knobNameWidth = 92, knobCardWidth = 230;
    std::unique_ptr<ValueSliderControl> evolveAmount, evolveRate;
    WindowParts::TextAction freezeButton { "Freeze", 14.2f };
};
