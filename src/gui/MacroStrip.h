#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "IlanaLookAndFeel.h"
#include "ModNames.h"
#include "ParamControls.h"
#include "AnimationUtils.h"

// A compact knob with its name and value beside it, for the bottom strip.
// Macro units also carry an editable name and act as drag sources.
class StripKnob : public juce::Component,
                  public juce::SettableTooltipClient,
                  private IlanaAnim::FrameTimer
{
public:
    // A card rebuilt under the mouse never gets its mouseExit; don't leave
    // knobs lit for a source nobody is hovering.
    ~StripKnob() override
    {
        if (isMouseOver (true))
            highlightedModSource() = 0;
    }

    StripKnob (IlanaSynthAudioProcessor& p, const juce::String& parameterID, const juce::String& title,
               int macroIndexIn = -1, juce::Colour accent = IlanaTheme::accent(), bool followsTheme = true)
        : processorRef (p),
          knob (p.apvts, parameterID, title, accent, followsTheme),
          defaultTitle (title),
          macroIndex (macroIndexIn)
    {
        knob.setCompact (true);
        knob.getSlider().getProperties().set ("openDial", true);
        addAndMakeVisible (knob);
        parameter = p.apvts.getParameter (parameterID);
        if (macroIndex >= 0)
            knob.setIsSourceKnob(); // a macro is a source, not a target

        if (macroIndex >= 0)
        {
            nameEditor.setJustificationType (juce::Justification::centredLeft);
            nameEditor.setFont (IlanaTheme::font (IlanaTheme::TextSize::body, true));
            nameEditor.setColour (juce::Label::textColourId, IlanaTheme::Ui::text);
            nameEditor.setColour (juce::Label::textWhenEditingColourId, juce::Colours::white);
            nameEditor.setColour (juce::Label::backgroundWhenEditingColourId, IlanaTheme::Ui::well);
            nameEditor.setColour (juce::Label::outlineWhenEditingColourId, IlanaTheme::accent());
            nameEditor.setEditable (false, true, false);
            nameEditor.setInterceptsMouseClicks (false, false);
            nameEditor.onTextChange = [this]
            {
                auto text = nameEditor.getText().trim().substring (0, 16);
                processorRef.setMacroName (macroIndex, text);
                refreshName();
            };
            addChildComponent (nameEditor);

            setTooltip ("Turn to sweep everything this macro is routed to; rest on it to see where it goes.  "
                        "Drag its name onto any knob to route it there.  Double-click the name to rename it.");
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }

        if (macroIndex >= 0)
            refreshTargets();

        startPollingHz (60); // follows its value, no animation of its own
    }

    void refreshName()
    {
        if (macroIndex >= 0)
            nameEditor.setText (processorRef.getMacroName (macroIndex), juce::dontSendNotification);

        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto text = textArea();
        const auto title = macroIndex >= 0 ? processorRef.getMacroName (macroIndex) : defaultTitle;

        // Drag handle: a little grip, shown on hover, so the name reads as
        // grabbable without crowding it the rest of the time.
        if (macroIndex >= 0 && hover)
        {
            const auto grip = text.removeFromRight (10).toFloat();

            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 2; ++col)
                {
                    g.setColour (juce::Colours::white.withAlpha (hover ? 0.45f : 0.2f));
                    g.fillEllipse (grip.getX() + 2.0f + (float) col * 4.0f,
                                   grip.getCentreY() - 6.0f + (float) row * 5.0f, 2.0f, 2.0f);
                }
        }

        if (! nameEditor.isBeingEdited())
        {
            auto nameArea = text.removeFromTop (text.getHeight() / 2);

            // A target whose module is off (a reverb mix with the reverb
            // switched off) can't be heard: a small amber warning sign after
            // the name says so, its tooltip which (V7-28), and the macro's
            // card (rest on it) the same.
            const auto font = IlanaTheme::font (nameSize);
            const auto name = title.toUpperCase();
            const auto nameWidth = juce::jmin (nameArea.getWidth(), // (the drift wave rides on the value line: it must not cut the name)
                                               juce::GlyphArrangement::getStringWidthInt (font, name) + 1);
            // A macro routed nowhere reads quietly, so the preset's own
            // macros stand out (V8-37).
            const auto quiet = macroIndex >= 0 && ! isAssigned();
            g.setColour (hover || ! quiet ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
            g.setFont (font);
            IlanaTheme::drawFitted (g, name, nameArea.removeFromLeft (nameWidth), juce::Justification::bottomLeft, 1);

            // An evolving macro carries a small drift wave after its name
            // (its EVOLVE is on its card).
            if (evolving)
            {
                const auto capHeight = juce::Font (font).getAscent() * 0.72f;
                const auto wave = juce::Rectangle<float> ((float) text.getRight() - 12.0f,
                                                          (float) text.getY() + juce::Font (font).getAscent() * 0.5f - capHeight * 0.5f + 1.0f,
                                                          11.0f, capHeight);
                juce::Path path;
                for (int i = 0; i <= 12; ++i)
                {
                    const auto t = (float) i / 12.0f;
                    const auto point = juce::Point<float> (wave.getX() + t * wave.getWidth(),
                                                           wave.getCentreY() - std::sin (t * juce::MathConstants<float>::twoPi) * wave.getHeight() * 0.4f);
                    if (i == 0)
                        path.startNewSubPath (point);
                    else
                        path.lineTo (point);
                }
                g.setColour (modSourceColour ((int) Mod::macroSourceFor (macroIndex)));
                g.strokePath (path, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            markBounds = {};
        }
        else
        {
            text.removeFromTop (text.getHeight() / 2);
        }

        assignBounds = {};

        // Armed (+ ASSIGN pressed, or "Assign by clicking a knob"): the tile
        // is outlined in the macro's colour until a knob is clicked or Esc.
        const auto armed = macroIndex >= 0 && armedModSource() == (int) Mod::macroSourceFor (macroIndex);
        if (armed)
        {
            g.setColour (modSourceColour ((int) Mod::macroSourceFor (macroIndex)));
            g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 6.0f, 1.5f);
        }

        if (macroIndex >= 0 && ! isAssigned())
        {
            // Nothing to move yet: "+ ASSIGN" in the second line, where the
            // other states put their text, so every tile has one shape
            // (V15-17). It arms the macro: the next knob clicked gets the
            // route (UI review 31, item 26), so macros 5-8 need no drag.
            // With several idle, only the first shows it until hovered
            // (review 11, S11-9; read since UI review 31, item 7).
            const juce::String label (armed ? "PICK KNOB" : "+ ASSIGN");
            const auto font = IlanaTheme::font (IlanaTheme::TextSize::label, true);
            const auto width = juce::jmin (text.getWidth(), juce::GlyphArrangement::getStringWidthInt (font, label) + 2);
            assignBounds = text.withWidth (width).expanded (3, 1).getIntersection (getLocalBounds());
            if (quietAssign && ! hover && ! armed)
                return;
            const auto over = hover && assignBounds.contains (getMouseXYRelative());
            g.setColour (armed ? modSourceColour ((int) Mod::macroSourceFor (macroIndex)) : over ? IlanaTheme::accent() : hover ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
            g.setFont (font);
            IlanaTheme::drawFitted (g, label, text, juce::Justification::topLeft, 1);
            return;
        }

        // The second line: "2 targets" (how many things the
        // macro moves) while it rests, its value while the mouse is on it;
        // MASTER shows its level. A macro with targets that can't be heard
        // says so there in the warning colour, "1 OFF" (its tooltip which, V7-28;
        // I14-8: the count, not a bare "OFF").
        if (macroIndex >= 0 && idleTargets > 0)
        {
            g.setColour (juce::Colour (0xffffb020));
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
            const auto warning = juce::String (idleTargets) + " OFF";
            const auto warningWidth = juce::jmin (text.getWidth(), juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (IlanaTheme::TextSize::label, true)), warning));
            markBounds = text.withWidth (juce::jmin (text.getWidth(), warningWidth + 2))
                             .expanded (3).getIntersection (getLocalBounds());
            IlanaTheme::drawFitted (g, warning, text, juce::Justification::topLeft, 1);
            if (hover && markBounds.contains (getMouseXYRelative()))
                g.fillRect (text.getX(), text.getY() + 12, warningWidth, 1);
            return;
        }

        const auto routed = macroIndex >= 0 && routedTargets > 0 && ! hover;
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, false, ! routed));
        IlanaTheme::drawFitted (g, routed ? juce::String (routedTargets) + (routedTargets == 1 ? " target" : " targets") : valueText(), text, juce::Justification::topLeft, 1);
    }

    // Whether the macro moves anything: a routing, or its own EVOLVE.
    // EVOLVE's drift on top of the knob now (0 unless evolving).
    float shownDrift() const { return macroIndex >= 0 && evolving ? processorRef.getMacroDrift (macroIndex) : 0.0f; }

    // Where an evolving macro's value has drifted to: a dot on the knob's
    // rim, in the macro's colour (the knob showed only the bare value; the
    // targets hear value + drift, Modulation.cpp macroValue).
    void paintOverChildren (juce::Graphics& g) override
    {
        const auto drift = shownDrift();
        if (std::abs (drift) < 0.002f || parameter == nullptr)
            return;
        const auto at = knob.pointOnDial (juce::jlimit (0.0f, 1.0f, parameter->getValue() + drift), 2.5f) + knob.getPosition().toFloat();
        g.setColour (modSourceColour ((int) Mod::macroSourceFor (macroIndex)));
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre (at));
    }

    bool isAssigned() const { return routedTargets > 0 || evolving; }
    bool isEvolving() const { return evolving; }

    // With every macro idle, only the first keeps its + ASSIGN showing; the
    // others show it on hover, so four identical pills read as one
    // (review 11, S11-9).
    void setQuietAssign (bool quiet)
    {
        if (quiet != quietAssign)
        {
            quietAssign = quiet;
            repaint();
        }
    }

    void resized() override
    {
        auto area = getLocalBounds();
        knob.setBounds (area.removeFromLeft (knobBox));

        auto text = textArea();
        nameEditor.setBounds (text.removeFromTop (text.getHeight() / 2).withTrimmedRight (10));
    }

    void mouseEnter (const juce::MouseEvent&) override
    {
        hover = true;

        if (macroIndex >= 0)
            highlightedModSource() = (int) Mod::macroSourceFor (macroIndex);

        repaint();
    }

    void mouseExit (const juce::MouseEvent& event) override
    {
        // (Moving onto the knob inside isn't leaving.)
        if (getLocalBounds().contains (event.getEventRelativeTo (this).getPosition()))
            return;

        hover = false;
        overAssign = false;
        hoverRest = 0.0f;

        if (macroIndex >= 0 && highlightedModSource() == (int) Mod::macroSourceFor (macroIndex))
            highlightedModSource() = 0;

        repaint();
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto over = (! assignBounds.isEmpty() && assignBounds.contains (event.getPosition()))
                          || (! markBounds.isEmpty() && markBounds.contains (event.getPosition()));

        if (over != overAssign)
        {
            overAssign = over;
            setMouseCursor (over ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::DraggingHandCursor);
            repaint();
        }
    }

    // + ASSIGN: arm this macro (the next knob clicked gets its route).
    void mouseUp (const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
            return;

        if (macroIndex >= 0 && ! assignBounds.isEmpty() && ! event.mouseWasDraggedSinceMouseDown()
            && assignBounds.contains (event.getPosition()) && onAssign != nullptr)
            onAssign (macroIndex);
        // "1 OFF": opens that route in the matrix (I15-9).
        else if (macroIndex >= 0 && idleTargets > 0 && firstIdleSlot >= 0 && ! markBounds.isEmpty()
                 && ! event.mouseWasDraggedSinceMouseDown() && markBounds.contains (event.getPosition())
                 && ModNames::openMatrixRow() != nullptr)
            ModNames::openMatrixRow() (firstIdleSlot);
    }

    // Whether + ASSIGN is drawn now (an idle macro after the first shows it on hover only).
    bool showsAssignLabel() const
    {
        return macroIndex >= 0 && ! isAssigned() && (! quietAssign || hover || armedModSource() == (int) Mod::macroSourceFor (macroIndex));
    }
    // The + ASSIGN button's bounds (empty while the macro moves something).
    juce::Rectangle<int> getAssignBounds() const { return assignBounds; }
    std::function<void (int macro)> onAssign;

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (macroIndex >= 0)
        {
            nameEditor.setVisible (true);
            nameEditor.showEditor();

            if (auto* editor = nameEditor.getCurrentTextEditor())
            {
                juce::Component::SafePointer<StripKnob> safeThis (this);
                editor->onFocusLost = [safeThis]
                {
                    juce::MessageManager::callAsync ([safeThis]
                    {
                        if (safeThis != nullptr)
                        {
                            safeThis->nameEditor.hideEditor (false);
                            safeThis->nameEditor.setVisible (false);
                        }
                    });
                };
            }
        }
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (macroIndex < 0 || event.getDistanceFromDragStart() < 4)
            return;

        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            if (! container->isDragAndDropActive())
            {
                container->startDragging ("modsource:" + juce::String ((int) Mod::macroSourceFor (macroIndex)), this,
                                          IlanaTheme::dragGhost (*this, textArea(), 0.8f), true);
            }
        }
    }

    KnobControl& getKnob() { return knob; }
    int getMacroIndex() const { return macroIndex; }
    // How many of the macro's targets can't be heard now (their module is
    // off); the tests.
    int getNumIdleTargets() const { return idleTargets; }
    // The warning sign's bounds (empty while every target can be heard).
    juce::Rectangle<int> getIdleMarkBounds() const { return markBounds; }

    // A macro with targets that can't be heard says which first (its
    // warning sign means this).
    juce::String getTooltip() override
    {
        const auto base = juce::SettableTooltipClient::getTooltip();
        if (macroIndex < 0 || idleTargets == 0 || idleText.isEmpty())
            return base;
        // The title says what is wrong in words, the next line which targets
        // and why (review 9, I9-12: the sign alone was a bare triangle).
        const auto name = processorRef.getMacroName (macroIndex).toUpperCase();
        const auto title = idleTargets >= routedTargets ? name + ": no effect now"
                                                         : name + ": " + juce::String (idleTargets) + " of " + juce::String (routedTargets)
                                                               + " targets have no effect now";
        return title + "\n" + idleText + ". Click the count to open the route." + (base.isNotEmpty() ? "  " + base : juce::String());
    }

    // Opens the macro's card: where it goes, with warnings (hover does it
    // after a short rest).
    void openCard()
    {
        if (macroIndex >= 0 && modHoverHooks().showSource != nullptr)
            modHoverHooks().showSource (*this, (int) Mod::macroSourceFor (macroIndex));
    }

private:
    // The knob's cell (the ring inside is 8 px smaller: a 30 px dial).
    static constexpr int knobBox = 38;

public:
    // The second line's words when they are not just the value (VOICES: "3 of 32").
    std::function<juce::String()> valueWords;

    static constexpr float nameSize = 14.5f;

private:
    juce::Rectangle<int> textArea() const
    {
        auto area = getLocalBounds();
        area.removeFromLeft (knobBox + 2);
        return area.reduced (0, 3);
    }

public:
    // Reads the macro's routings and EVOLVE again (the timer does it a few
    // times a second; the tests call it).
    void refreshTargets()
    {
        juce::String text;
        const auto idle = countIdleTargets (text);
        idleText = text;
        auto routed = 0;
        for (int i = 0; i < Mod::maxSlots; ++i)
        {
            const auto slot = processorRef.readModSlot (i);
            routed += slot.source == Mod::macroSourceFor (macroIndex) && slot.destination != 0 ? 1 : 0;
        }
        const auto* evolve = processorRef.apvts.getRawParameterValue ("macro" + juce::String (macroIndex + 1) + "_evolve");
        const auto nowEvolving = evolve != nullptr && evolve->load() > 0.0005f;
        if (idle != idleTargets || routed != routedTargets || nowEvolving != evolving)
        {
            idleTargets = idle;
            routedTargets = routed;
            evolving = nowEvolving;
            knob.setAlpha (isAssigned() ? 1.0f : 0.55f);
            repaint();
        }
    }

private:
    int countIdleTargets (juce::String& text)
    {
        const auto source = Mod::macroSourceFor (macroIndex);
        auto count = 0;
        text.clear();
        firstIdleSlot = -1;

        for (int i = 0; i < Mod::maxSlots; ++i)
        {
            const auto slot = processorRef.readModSlot (i);

            if (slot.source == source && slot.isActive())
                if (const auto why = ModNames::whyDestinationIsIdle (processorRef, slot.destination); why.isNotEmpty())
                {
                    if (firstIdleSlot < 0)
                        firstIdleSlot = i;
                    text << (count > 0 ? "; " : "") << ModNames::destination (slot.destination, processorRef) << " (" << why << ")";
                    ++count;
                }
        }

        return count;
    }

    juce::String valueText() const
    {
        if (parameter == nullptr)
            return {};

        return valueWords != nullptr ? valueWords() : parameter->getCurrentValueAsText();
    }

    void timerCallback() override
    {
        if (! isVisible())
            return;

        if (nameEditor.isVisible() && ! nameEditor.isBeingEdited())
            nameEditor.setVisible (false);

        if (macroIndex >= 0)
        {
            // Resting on the macro (not turning it) opens its card.
            const auto resting = isMouseOver (true) && ! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown();
            if (resting && hoverRest < 0.35f && (hoverRest += frameSeconds()) >= 0.35f)
                openCard();
            else if (! resting)
                hoverRest = 0.0f;

            // Its targets and idle targets, a few times a second.
            if ((idleCheck += frameSeconds()) > 0.4f)
            {
                idleCheck = 0.0f;
                refreshTargets();
            }
        }

        // An evolving macro drifts round its knob: the sound hears both.
        const auto value = (parameter != nullptr ? parameter->getValue() : 0.0f) + 4.0f * shownDrift();

        const auto words = valueWords != nullptr ? valueWords() : juce::String();
        if (std::abs (value - lastValue) > 1.0e-5f || words != lastWords)
        {
            lastValue = value;
            lastWords = words;
            repaint();
        }
    }

    IlanaSynthAudioProcessor& processorRef;
    KnobControl knob;
    juce::Label nameEditor;
    juce::RangedAudioParameter* parameter = nullptr;
    juce::String defaultTitle;
    int macroIndex = -1;
    float lastValue = -1.0f;
    juce::String lastWords;
    float hoverRest = 0.0f, idleCheck = 1.0f;
    int idleTargets = 0, routedTargets = -1, firstIdleSlot = -1;
    bool evolving = false;
    juce::String idleText;
    juce::Rectangle<int> markBounds;
    bool hover = false, overAssign = false, quietAssign = false;
    juce::Rectangle<int> assignBounds;
};

// GLIDE as a row in the VOICES menu (it left the bottom strip to make room
// for all eight macros): its name, a slider and the time. Turning it leaves
// the menu open.
// The macros in pages of four (ilana 2026-10-22): a window one page wide;
// the eight macros stand on a track two pages wide, which slides to the page
// asked for (an ease in and out over 260 ms).
class MacroPager : public juce::Component
{
public:
    static constexpr int perPage = 4, pages = 2, slideMs = 260;

    MacroPager()
    {
        setInterceptsMouseClicks (false, true);
        track.setInterceptsMouseClicks (false, true);
        addAndMakeVisible (track);
    }

    void setMacros (const std::vector<StripKnob*>& knobs)
    {
        macros = knobs;
        for (auto* knob : macros)
            track.addAndMakeVisible (knob);
        resized();
    }

    int getPage() const { return page; }
    // Which page a macro stands on, and whether it is on the one shown.
    static int pageOf (int macro) { return macro / perPage; }
    bool isShown (int macro) const { return pageOf (macro) == page; }

    void setPage (int newPage, bool animate)
    {
        newPage = juce::jlimit (0, pages - 1, newPage);
        if (newPage == page)
            return;
        page = newPage;
        layoutTrack (animate);
        if (onPageChanged != nullptr)
            onPageChanged (page);
    }

    std::function<void (int)> onPageChanged;

    // The width each macro takes (its slot, less the 4 px between them).
    int slotWidth() const { return getWidth() / perPage; }

    void resized() override { layoutTrack (false); }

private:
    void layoutTrack (bool animate)
    {
        const auto width = getWidth(), height = getHeight(), slot = slotWidth();
        for (size_t i = 0; i < macros.size(); ++i)
            macros[i]->setBounds (pageOf ((int) i) * width + ((int) i % perPage) * slot, 0, slot - 4, height);

        const juce::Rectangle<int> target (-page * width, 0, width * pages, height);
        auto& animator = juce::Desktop::getInstance().getAnimator();
        if (animate && isShowing())
        {
            // Both pages show while the track slides; the page left behind hides after.
            for (auto* knob : macros)
                knob->setVisible (true);
            animator.animateComponent (&track, target, 1.0f, slideMs, false, 0.0, 0.0);
            juce::Timer::callAfterDelay (slideMs + 40, [safe = juce::Component::SafePointer<MacroPager> (this), shown = page]
            {
                if (safe != nullptr && safe->page == shown)
                    safe->showPageOnly();
            });
        }
        else
        {
            animator.cancelAnimation (&track, false);
            track.setBounds (target);
            showPageOnly();
        }
    }

    // Only the page shown is visible (no sliver of the next page at a zoom that rounds the window's edge).
    void showPageOnly()
    {
        for (size_t i = 0; i < macros.size(); ++i)
            macros[i]->setVisible (isShown ((int) i));
    }

    juce::Component track;
    std::vector<StripKnob*> macros;
    int page = 0;
};

// The macros' page switch: "1" over "2", the page shown lit; a page with a
// macro in use carries a dot when it is not the one shown.
class MacroPageSwitch : public juce::Component, public juce::SettableTooltipClient
{
public:
    MacroPageSwitch()
    {
        setTooltip ("Macro pages: 1 shows macros 1 to 4, 2 shows macros 5 to 8");
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    std::function<void (int)> onPick;

    void setPage (int newPage) { if (newPage != page) { page = newPage; repaint(); } }
    void setUsed (int index, bool isUsed)
    {
        if (used[(size_t) index] != isUsed)
        {
            used[(size_t) index] = isUsed;
            repaint();
        }
    }

    juce::Rectangle<int> cellBounds (int index) const
    {
        const auto cell = juce::jmin (getWidth(), (getHeight() - 2) / 2);
        return { (getWidth() - cell) / 2, getHeight() / 2 - cell - 1 + index * (cell + 2), cell, cell };
    }

    void paint (juce::Graphics& g) override
    {
        for (int index = 0; index < 2; ++index)
        {
            const auto area = cellBounds (index).toFloat();
            const auto lit = index == page;
            const auto over = hoverCell == index && ! lit;
            g.setColour (lit || over ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (StripKnob::nameSize, lit));
            g.drawText (juce::String (index + 1), area, juce::Justification::centred, false);
            if (used[(size_t) index] && ! lit)
            {
                g.setColour (IlanaTheme::accent());
                g.fillEllipse (area.getRight() - 2.5f, area.getY() + 2.0f, 3.0f, 3.0f);
            }
        }
    }

    void mouseMove (const juce::MouseEvent& event) override { setHover (cellAt (event.getPosition())); }
    void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
    void mouseDown (const juce::MouseEvent& event) override
    {
        auto index = cellAt (event.getPosition());
        if (index < 0)
            index = 1 - page; // (a click between the two flips)
        if (onPick != nullptr)
            onPick (index);
    }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        const auto delta = wheel.isReversed ? -wheel.deltaY : wheel.deltaY;
        if (onPick != nullptr && std::abs (delta) > 0.0f)
            onPick (delta < 0.0f ? 1 : 0);
    }

private:
    int cellAt (juce::Point<int> point) const
    {
        for (int index = 0; index < 2; ++index)
            if (cellBounds (index).expanded (2).contains (point))
                return index;
        return -1;
    }

    void setHover (int index)
    {
        if (index != hoverCell)
        {
            hoverCell = index;
            repaint();
        }
    }

    int page = 0, hoverCell = -1;
    std::array<bool, 2> used {};
};

class GlideMenuItem : public juce::PopupMenu::CustomComponent
{
public:
    explicit GlideMenuItem (IlanaSynthAudioProcessor& p)
        : juce::PopupMenu::CustomComponent (false),
          slider (p.apvts, "glide")
    {
        addAndMakeVisible (slider);
    }

    void getIdealSize (int& idealWidth, int& idealHeight) override
    {
        idealWidth = 280;
        idealHeight = 30;
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body));
        g.drawText ("Glide", getLocalBounds().withTrimmedLeft (12).withWidth (60), juce::Justification::centredLeft);
    }

    void resized() override { slider.setBounds (getLocalBounds().withTrimmedLeft (72).reduced (4, 4)); }

private:
    ValueSliderControl slider;
};
