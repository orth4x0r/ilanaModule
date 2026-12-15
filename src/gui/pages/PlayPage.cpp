#include "PlayPage.h"

#include "PageHelpers.h"

GlyphButton::GlyphButton (const juce::String& glyphIn)
    : juce::Button (glyphIn), glyph (glyphIn)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void GlyphButton::paintButton (juce::Graphics& g, bool hovered, bool down)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (IlanaTheme::Ui::raised.interpolatedWith (IlanaTheme::Ui::text, down ? 0.2f : hovered ? 0.1f : 0.0f));
    g.fillEllipse (bounds);
    g.setColour (IlanaTheme::Ui::line);
    g.drawEllipse (bounds.reduced (0.5f), 1.0f);
    g.setColour (IlanaTheme::Ui::text2);
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedTitle, true));
    g.drawText (glyph, bounds.translated (0.0f, -0.5f), juce::Justification::centred);
}

ViewPills::ViewPills (juce::StringArray labelsIn, juce::Colour colourIn, const juce::String& tip)
    : labels (std::move (labelsIn)), colour (colourIn)
{
    setTooltip (tip);
    setRepaintsOnMouseActivity (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void ViewPills::setSelected (int index, bool notify)
{
    if (index == selected)
        return;
    selected = index;
    repaint();
    if (notify && onPick != nullptr)
        onPick (selected);
}

void ViewPills::setColour (juce::Colour newColour)
{
    colour = newColour;
    repaint();
}

int ViewPills::wordWidth (const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (IlanaTheme::TextSize::packedBody, true)), text) + 2;
}

int ViewPills::idealWidth () const
{
    auto width = 0;
    for (const auto& label : labels)
        width += wordWidth (label) + 2 * pad;
    return width + pillGap * juce::jmax (0, labels.size() - 1) + (isMarked != nullptr ? 6 : 0);
}

void ViewPills::paint (juce::Graphics& g)
{
    const auto mouse = getMouseXYRelative().toFloat();
    for (int option = 0; option < labels.size(); ++option)
    {
        const auto cell = cellBounds (option).toFloat().reduced (0.5f, 0.0f);
        const auto on = option == selected;
        const auto hovered = isMouseOver() && cell.contains (mouse);
        g.setColour (on ? colour : IlanaTheme::Ui::raised.interpolatedWith (colour, hovered ? 0.12f : 0.0f));
        g.fillRoundedRectangle (cell, 4.0f);
        if (! on)
        {
            g.setColour (IlanaTheme::Ui::line);
            g.drawRoundedRectangle (cell.reduced (0.5f), 4.0f, 1.0f);
        }
        g.setColour (on ? IlanaTheme::Ui::header : IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedBody, true));
        const auto marked = ! on && isMarked != nullptr && isMarked (option);
        g.drawText (labels[option], marked ? cell.withTrimmedLeft (6.0f) : cell, juce::Justification::centred);
        if (marked)
        {
            g.setColour (markColour != nullptr ? markColour (option) : colour);
            g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ cell.getX() + 7.0f, cell.getCentreY() }));
        }
    }
}

int ViewPills::optionAt (juce::Point<int> point) const
{
    for (int option = 0; option < labels.size(); ++option)
        if (cellBounds (option).contains (point))
            return option;
    return -1;
}

void ViewPills::mouseDown (const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
        return;

    if (const auto option = optionAt (event.getPosition()); option >= 0)
        setSelected (option, true);
}

juce::Rectangle<int> ViewPills::cellBounds (int option) const
{
    const auto spare = labels.isEmpty() ? 0 : (getWidth() - idealWidth()) / labels.size();
    auto x = 0;
    for (int i = 0; i < option; ++i)
        x += wordWidth (labels[i]) + 2 * pad + spare + pillGap;
    return { x, 0, wordWidth (labels[option]) + 2 * pad + spare, getHeight() };
}

PopButton::PopButton (const juce::String& text, juce::Colour colourIn)
    : juce::Button (text), colour (colourIn)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void PopButton::setColour (juce::Colour newColour)
{
    colour = newColour;
    repaint();
}

void PopButton::paintButton (juce::Graphics& g, bool hovered, bool down)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const auto lit = hovered || down || getToggleState();
    const auto edge = tagStyle ? colour : lit ? colour : IlanaTheme::Ui::line.brighter (0.2f);
    g.setColour (tagStyle ? colour.withAlpha (lit ? 0.3f : 0.14f) : IlanaTheme::Ui::raised.interpolatedWith (colour, lit ? 0.12f : 0.0f));
    g.fillRoundedRectangle (bounds, 4.0f);
    g.setColour (edge);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 4.0f, 1.0f);
    const auto ink = tagStyle ? colour.brighter (0.2f) : IlanaTheme::Ui::text;
    g.setColour (ink);
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedBody, true));
    auto text = bounds.reduced (6.0f, 0.0f);
    const auto arrow = text.removeFromRight (7.0f).withSizeKeepingCentre (6.0f, 6.0f);
    g.drawText (getButtonText(), text, juce::Justification::centred);
    // (Manrope has no arrow glyph: a short stroke and its two-line head.)
    juce::Path path;
    path.startNewSubPath (arrow.getBottomLeft());
    path.lineTo (arrow.getTopRight());
    path.startNewSubPath (arrow.getX() + 1.5f, arrow.getY());
    path.lineTo (arrow.getTopRight());
    path.lineTo (arrow.getRight(), arrow.getBottom() - 1.5f);
    g.setColour (tagStyle ? ink : colour.brighter (0.15f));
    g.strokePath (path, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void NoteButton::paintButton (juce::Graphics& g, bool hovered, bool down)
{
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const auto lit = getToggleState() || down;
    g.setColour (IlanaTheme::Ui::raised.interpolatedWith (IlanaTheme::Ui::text, lit ? 0.2f : hovered ? 0.1f : 0.0f));
    g.fillRoundedRectangle (bounds, 4.0f);
    g.setColour (IlanaTheme::Ui::line);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 4.0f, 1.0f);
    auto c = bounds.getCentre();
    g.setColour (isEnabled() ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3);
    // Wide enough, the note says NOTES after it.
    if (bounds.getWidth() > 40.0f)
    {
        const auto font = IlanaTheme::font (IlanaTheme::TextSize::packedBody, true);
        const auto textW = juce::GlyphArrangement::getStringWidth (font, "NOTES");
        const auto left = c.x - (textW + 10.0f) * 0.5f;
        g.setFont (font);
        g.drawText ("NOTES", juce::Rectangle<float> (left + 10.0f, bounds.getY(), textW + 2.0f, bounds.getHeight()), juce::Justification::centredLeft, false);
        c.x = left + 2.5f;
    }
    g.fillEllipse (juce::Rectangle<float> (4.6f, 3.6f).withCentre ({ c.x - 1.6f, c.y + 3.0f }));
    g.fillRect (juce::Rectangle<float> (c.x + 0.3f, c.y - 4.5f, 1.1f, 7.6f));
    juce::Path flag;
    flag.startNewSubPath (c.x + 0.9f, c.y - 4.5f);
    flag.quadraticTo (c.x + 2.0f, c.y - 1.8f, c.x + 3.8f, c.y - 1.2f);
    g.strokePath (flag, juce::PathStrokeType (1.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

SourceCarouselCard::SourceCarouselCard (IlanaSynthAudioProcessor& p, Kind kindIn)
    : processorRef (p), kind (kindIn)
{
    for (auto* arrow : { &previous, &next })
        addAndMakeVisible (*arrow);
    previous.setTooltip ("The previous one");
    next.setTooltip ("The next one");
    previous.onClick = [this] { step (-1); };
    next.onClick = [this] { step (1); };
    add.setTooltip (kind == Kind::envelope ? "Add an envelope to the patch" : "Add an LFO to the patch");
    add.onClick = [this] { showAddMenu(); };
    addAndMakeVisible (add);
    edit.setTooltip (kind == Kind::envelope ? "Edit\nThis envelope's pop-up editor, with its rarer settings a click away"
                                            : "Edit\nThis LFO's pop-up editor, with its rarer settings a click away");
    edit.setName (kind == Kind::envelope ? "PLAY envelope EDIT" : "PLAY LFO EDIT");
    setName (kind == Kind::envelope ? "PLAY envelope card" : "PLAY LFO card");
    previous.setName (getName() + " previous");
    next.setName (getName() + " next");
    edit.onClick = [this] { if (onEdit != nullptr && ! sources.empty()) onEdit (selected, edit); };
    addAndMakeVisible (edit);
    refreshSources();
    startTimerHz (6);
}

void SourceCarouselCard::refreshColours ()
{
    edit.setColour (sourceTabColour (selected));
    buildBody();
    resized();
    repaint();
    for (auto& tab : tabs)
        tab->repaint();
}

void SourceCarouselCard::select (int source)
{
    selected = source;
    for (auto& tab : tabs)
        tab->setSelected (tab->getSource() == selected);
    edit.setColour (sourceTabColour (selected));
    buildBody();
    resized();
    repaint();
}

void SourceCarouselCard::paint (juce::Graphics& g)
{
    const auto colour = sourceTabColour (selected);
    IlanaTheme::paintCard (g, getLocalBounds().toFloat(), 10.0f, colour);
    g.setColour (IlanaTheme::Ui::line.withAlpha (0.6f));
    g.fillRect (juce::Rectangle<int> (1, headerHeight - 1, getWidth() - 2, 1));
    const auto centre = headerHeight / 2;
    // (No title: the pills say which envelope or LFO shows, ilana's layout 2026-10-29.)
    IlanaTheme::paintTag (g, { 14.0f, (float) centre }, colour);

    if (! chipBounds.isEmpty())
    {
        const auto chip = chipBounds.toFloat().reduced (0.5f);
        // (An LFO that drives nothing reads grey, idle; in its colour it looked like a warning, UI review 27.)
        const auto chipColour = drivesNothing ? IlanaTheme::Ui::text3 : colour;
        g.setColour (chipColour.withAlpha (0.12f));
        g.fillRoundedRectangle (chip, chip.getHeight() * 0.5f);
        g.setColour (chipColour.withAlpha (0.8f));
        g.drawRoundedRectangle (chip, chip.getHeight() * 0.5f, 1.0f);
        g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ chip.getX() + 8.0f, chip.getCentreY() }));
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedBody, true));
        IlanaTheme::drawFitted (g, chipText, chipBounds.withTrimmedLeft (14).withTrimmedRight (Space::s4), juce::Justification::centredLeft, 1); // off-grid
    }
}

void SourceCarouselCard::resized ()
{
    const auto centre = headerHeight / 2;
    auto x = 23;
    previous.setBounds ({ x, centre - 7, 14, 14 });
    x += 17;
    const auto tabWidth = kind == Kind::envelope ? 42 : 20;
    // As many pills as fit before "+", ">" and EDIT; when there are more, the row shows a window of them
    // that always holds the selected one (the arrows scroll it), so every source can be seen and picked.
    const auto room = getWidth() - 14 - edit.idealWidth() - 17 - 17 - 8 - x;
    const auto capacity = juce::jlimit (1, juce::jmax (1, (int) tabs.size()), (room + 3) / (tabWidth + 3));
    const auto selectedIndex = (int) (std::find (sources.begin(), sources.end(), selected) - sources.begin());
    if (selectedIndex < (int) sources.size())
    {
        if (selectedIndex < firstShown)
            firstShown = selectedIndex;
        else if (selectedIndex >= firstShown + capacity)
            firstShown = selectedIndex - capacity + 1;
    }
    firstShown = juce::jlimit (0, juce::jmax (0, (int) tabs.size() - capacity), firstShown);
    juce::String shownList;
    for (int i = 0; i < (int) tabs.size(); ++i)
    {
        auto& tab = tabs[(size_t) i];
        const auto shown = i >= firstShown && i < firstShown + capacity;
        tab->setVisible (shown);
        if (shown)
        {
            tab->setBounds ({ x, centre - 8, tabWidth, 16 });
            x += tabWidth + 3;
            shownList << tab->getSource() << ",";
        }
    }
    // For the UI tests: the selected source and the sources with a pill on screen.
    getProperties().set ("selectedSource", selected);
    getProperties().set ("shownSources", shownList);
    add.setBounds ({ x, centre - 7, 14, 14 });
    next.setBounds ({ x + 17, centre - 7, 14, 14 });
    edit.setBounds ({ getWidth() - 7 - edit.idealWidth(), centre - 8, edit.idealWidth(), 16 });
    layoutBody();
}

void SourceCarouselCard::mouseDown (const juce::MouseEvent& event)
{
    if (! event.mods.isPopupMenu() || sources.empty())
        return;

    // Colour coding: on the card's dot, the source's colour instead.
    if (event.eventComponent == this && event.y < headerHeight && event.x < 28)
        if (const auto key = SectionColours::keyForSource (selected); key >= 0)
        {
            SectionColourPicker::show (processorRef, key, ModNames::source (selected, &processorRef), *this, { 4, 0, 20, headerHeight });
            return;
        }

    auto source = selected;
    for (auto& tab : tabs)
        if (event.eventComponent == tab.get())
            source = tab->getSource();

    if (event.eventComponent == this && event.y >= headerHeight)
        return;

    showModuleMenu (source);
}

juce::PopupMenu SourceCarouselCard::buildModuleMenu (int source)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (sourceTabName (source, processorRef));
    const auto lfo = Mod::lfoIndexFor ((Mod::Source) source);
    const auto env = SourceEditor::envelopeOf (source);
    juce::Component::SafePointer<SourceCarouselCard> safeThis (this);
    const auto changed = [safeThis] { if (safeThis != nullptr) safeThis->buildBody(); };

    if (kind == Kind::lfo && lfo >= 0)
        ModuleMenu::addItems (menu, processorRef, ModuleMenu::Kind::Lfo, lfo, changed);
    else if (kind == Kind::envelope && env >= 0)
        ModuleMenu::addItems (menu, processorRef, ModuleMenu::Kind::Envelope, env, changed);

    return menu;
}

void SourceCarouselCard::showModuleMenu (int source)
{
    buildModuleMenu (source).showMenuAsync (IlanaTheme::menuOptions (this).withMousePosition());
}

void SourceCarouselCard::mouseUp (const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
        return;

    if (event.mouseWasClicked() && event.y < headerHeight && event.x < previous.getX() && onEdit != nullptr && ! sources.empty())
        onEdit (selected, edit);

    // The "Drives nothing" / "Cutoff +2" pill does what it says (audit 8): empty, it arms this LFO for
    // click-to-assign (on mouse-up, so the same press does not disarm it); with routes, it opens the
    // source's hover card with every target, its depth and remove.
    if (event.mouseWasClicked() && event.eventComponent == this && kind == Kind::lfo && ! sources.empty() && chipBounds.contains (event.getPosition()))
    {
        if (drivesNothing)
            setArmedModSource (armedModSource() == selected ? 0 : selected);
        else if (modHoverHooks().showSource != nullptr)
            modHoverHooks().showSource (*this, selected);
        refreshSources();
    }
}

juce::MouseCursor SourceCarouselCard::getMouseCursor()
{
    if (kind == Kind::lfo && ! sources.empty() && chipBounds.contains (getMouseXYRelative()))
        return juce::MouseCursor::PointingHandCursor;
    return juce::Component::getMouseCursor();
}

std::vector<int> SourceCarouselCard::wantedSources () const
{
    std::vector<int> wanted;
    if (kind == Kind::envelope)
    {
        for (int env = 0; env < 16; ++env)
            if (envelopeShown (processorRef, env))
                wanted.push_back ((int) envelopeSource (env));
    }
    else
    {
        for (int lfo = 0; lfo < IlanaSynthAudioProcessor::numLfos; ++lfo)
            if (processorRef.isLfoShown (lfo))
                wanted.push_back ((int) Mod::lfoSourceFor (lfo));
    }
    return wanted;
}

juce::String SourceCarouselCard::compactName (int source) const
{
    auto name = sourceTabName (source, processorRef);
    if (kind == Kind::lfo)
        return name.fromLastOccurrenceOf (" ", false, false);
    return name.endsWith (" ENV") ? name.dropLastCharacters (4) : name;
}

void SourceCarouselCard::step (int direction)
{
    if (sources.empty())
        return;
    auto index = (int) (std::find (sources.begin(), sources.end(), selected) - sources.begin());
    index = (index + direction + (int) sources.size()) % (int) sources.size();
    select (sources[(size_t) index]);
}

bool SourceCarouselCard::anyToAdd () const
{
    if (kind == Kind::envelope)
    {
        for (int env = 0; env < 16; ++env)
            if (! envelopeShown (processorRef, env))
                return true;
        return false;
    }
    for (int lfo = 0; lfo < IlanaSynthAudioProcessor::numLfos; ++lfo)
        if (! processorRef.isLfoShown (lfo))
            return true;
    return false;
}

void SourceCarouselCard::showAddMenu ()
{
    juce::PopupMenu menu;
    menu.addSectionHeader (kind == Kind::envelope ? "Add an envelope" : "Add an LFO");
    if (kind == Kind::envelope)
    {
        for (int env = 0; env < 16; ++env)
            if (! envelopeShown (processorRef, env))
                menu.addItem (100 + env, ModNames::source ((int) envelopeSource (env)));
    }
    else
    {
        for (int lfo = 0; lfo < IlanaSynthAudioProcessor::numLfos; ++lfo)
            if (! processorRef.isLfoShown (lfo))
                menu.addItem (1 + lfo, "LFO " + juce::String (lfo + 1));
    }
    juce::Component::SafePointer<SourceCarouselCard> safeThis (this);
    menu.showMenuAsync (IlanaTheme::menuOptions (&add), [safeThis] (int result)
    {
        if (safeThis == nullptr || result <= 0)
            return;
        auto& p = safeThis->processorRef;
        const auto isLfo = safeThis->kind == Kind::lfo;
        const auto index = isLfo ? result - 1 : result - 100;
        p.setRevealed (isLfo ? IlanaSynthAudioProcessor::Module::Lfo : IlanaSynthAudioProcessor::Module::Envelope, index, true);
        safeThis->refreshSources();
        safeThis->select (isLfo ? (int) Mod::lfoSourceFor (index) : (int) envelopeSource (index));
    });
}

juce::String SourceCarouselCard::destinationShortName (int destination)
{
    const auto parts = ModNames::destinationParts (destination);
    return parts.control.isEmpty() ? parts.module : parts.control;
}

void SourceCarouselCard::refreshSources ()
{
    auto wanted = wantedSources();
    if (wanted != sources)
    {
        sources = std::move (wanted);
        tabs.clear();
        for (const auto source : sources)
        {
            auto tab = std::make_unique<SourceTab> (processorRef, source);
            tab->setCompactLabel (compactName (source));
            tab->onSelect = [this] (int picked) { select (picked); };
            tab->addMouseListener (this, false); // (its right-click: the module menu)
            addAndMakeVisible (*tab);
            tabs.push_back (std::move (tab));
        }
        if (std::find (sources.begin(), sources.end(), selected) == sources.end())
            selected = sources.empty() ? 0 : sources.front();
        select (selected);
    }

    for (auto& tab : tabs)
        tab->setRouteCount (modRouteCount (processorRef, tab->getSource()));
    add.setVisible (anyToAdd());

    if (kind == Kind::lfo && ! sources.empty())
    {
        const auto slots = modSlotsDrivenBy (processorRef, selected);
        const auto armed = armedModSource() == selected;
        auto text = armed ? juce::String ("Click a knob...")
                  : slots.empty() ? juce::String ("Drives nothing")
                                  : destinationShortName (processorRef.readModSlot (slots.front()).destination)
                                        + (slots.size() > 1 ? " +" + juce::String ((int) slots.size() - 1) : juce::String());
        if (text != chipText)
        {
            chipText = text;
            repaint();
        }
        if (drivesNothing != slots.empty())
        {
            drivesNothing = slots.empty();
            repaint();
        }
    }
}

void SourceCarouselCard::buildBody ()
{
    graph.reset();
    knobs.clear();
    toggles.clear();
    shape.reset();
    rate.reset();
    if (sources.empty())
        return;

    const auto colour = sourceTabColour (selected);
    auto& state = processorRef.apvts;
    const auto dial = [&] (const juce::String& id, const juce::String& label)
    {
        auto knob = std::make_unique<KnobControl> (state, id, label, colour, false);
        knob->setPackedDial (dialSize);
        knob->setPackedValueRoom (12);
        addAndMakeVisible (*knob);
        knobs.push_back (std::move (knob));
    };

    if (kind == Kind::envelope)
    {
        const auto env = SourceEditor::envelopeOf (selected);
        const auto prefix = SourceEditor::envelopePrefix (juce::jmax (0, env));
        auto display = std::make_unique<EnvelopeDisplay> (processorRef, prefix, colour, false);
        display->setSlim (true);
        display->setHandlesOnHover (true);
        graph = std::move (display);
        for (const auto& [suffix, label] : { std::pair<const char*, const char*> { "_delay", "DELAY" }, { "_attack", "ATTACK" }, { "_hold", "HOLD" },
                                             { "_decay", "DECAY" }, { "_sustain", "SUSTAIN" }, { "_release", "RELEASE" } })
            dial (prefix + suffix, label);
    }
    else
    {
        const auto lfo = juce::jmax (0, Mod::lfoIndexFor ((Mod::Source) selected));
        const auto prefix = "lfo" + juce::String (lfo + 1);
        auto display = std::make_unique<LfoDisplay> (processorRef, lfo, colour);
        display->setMinimal (true);
        graph = std::move (display);
        rate = std::make_unique<LfoRateControl> (processorRef, lfo, colour, false);
        rate->addTo (*this);
        rate->getRateKnob().setPackedDial (dialSize);
        rate->getRateKnob().setPackedValueRoom (12);
        rate->getDivisionKnob().setPackedDial (dialSize);
        rate->setShown (true);
        dial (prefix + "_smooth", "SMOOTH");
        dial (prefix + "_phase", "START");
        for (const auto& [suffix, label] : { std::pair<const char*, const char*> { "_sync", "SYNC" }, { "_retrig", "RETRIG" }, { "_key", "KEY" } })
        {
            auto toggle = std::make_unique<PillToggle> (state, prefix + suffix, label, colour, juce::String (label) + "\nThis LFO's " + juce::String (label).toLowerCase() + " setting.");
            addAndMakeVisible (*toggle);
            toggles.push_back (std::move (toggle));
        }
        shape = std::make_unique<ComboControl> (state, prefix + "_shape", "SHAPE");
        LfoShapeMenu::apply (*shape, processorRef);
        shape->setPackedMenu (true);
        addAndMakeVisible (*shape);
    }
    addAndMakeVisible (*graph);
}

void SourceCarouselCard::layoutBody ()
{
    if (graph == nullptr)
        return;

    // (UI review 25: the graphs grow, the knobs go in a grid at its right.) The body keeps 7 px at the sides, 3 above and below.
    auto body = getLocalBounds().withTrimmedTop (headerHeight).reduced (7, 3); // off-grid
    const auto place = [&] (KnobControl& knob, int x, int y)
    {
        knob.setBounds (KnobControl::packedBoundsFor ({ x, y, cell, (int) dialSize + 10 }));
    };

    if (kind == Kind::envelope)
    {
        // DELAY ATTACK HOLD over DECAY SUSTAIN RELEASE at 45 px, so no two names touch; the graph takes the rest.
        const auto grid = body.removeFromRight (2 * envPitch + cell);
        body.removeFromRight (gapToKnobs);
        graph->setBounds (body);
        for (size_t i = 0; i < knobs.size(); ++i)
            place (*knobs[i], grid.getX() + (int) (i % 3) * envPitch, i < 3 ? grid.getY() : grid.getBottom() - (int) dialSize - 10);
        return;
    }

    // RATE, SMOOTH and START on top at 43 px, SHAPE and SYNC / RETRIG / KEY under them; the graph at the left with
    // what the LFO drives under it.
    auto column = body.removeFromRight (2 * lfoPitch + cell);
    body.removeFromRight (gapToKnobs);
    chipBounds = body.removeFromBottom (rowHeight);
    body.removeFromBottom (Space::s4);
    graph->setBounds (body);
    // (ilana, 2026-10-29: "down a lil": the knobs centred between the header and SHAPE.)
    const auto knobsY = column.getY() + juce::jmax (0, (column.getHeight() - 2 * rowHeight - 3 - (int) dialSize - 10) / 2);
    place (rate->getRateKnob(), column.getX(), knobsY);
    rate->matchBounds();
    for (size_t i = 0; i < knobs.size(); ++i)
        place (*knobs[i], column.getX() + (int) (i + 1) * lfoPitch, knobsY);
    const auto switches = column.removeFromBottom (rowHeight);
    column.removeFromBottom (3); // off-grid
    shape->setBounds (column.removeFromBottom (rowHeight));
    // Three pills at one gap, as wide as the column, the padding round each word the same.
    auto textTotal = 0.0f;
    for (auto& toggle : toggles)
        textTotal += toggle->textWidth();
    const auto count = juce::jmax (1, (int) toggles.size());
    const auto pillGap = 2.0f;
    const auto pad = ((float) switches.getWidth() - pillGap * (float) (count - 1) - textTotal) / (float) (2 * count);
    auto edge = (float) switches.getX();
    for (auto& toggle : toggles)
    {
        const auto right = edge + toggle->textWidth() + 2.0f * pad;
        toggle->setBounds (switches.withLeft (juce::roundToInt (edge)).withRight (juce::roundToInt (right)));
        edge = right + pillGap;
    }
}

void SourceCarouselCard::timerCallback ()
{
    // (Visible up the tree: an offscreen card, as in the UI tests, follows the pool too.)
    for (auto* c = static_cast<juce::Component*> (this); c->getParentComponent() != nullptr; c = c->getParentComponent())
        if (! c->isVisible())
            return;
    refreshSources();
}

WestDisplay::WestDisplay (IlanaSynthAudioProcessor& p)
    : processorRef (p)
{
    setInterceptsMouseClicks (false, false);
    setTooltip ("The wavefolder's curve: input level across, output level up. FOLD bends it, BIAS tilts it, STAGES fold it again.");
    startPollingHz (60); // (each frame: a FOLD drag or its modulation redraws at the display's refresh, not 10 a second)
}

void WestDisplay::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    IlanaTheme::paintWell (g, bounds, 6.0f);
    const auto plot = bounds.reduced (6.0f, 6.0f);
    const auto colour = FilterColours::west();
    const auto on = read ("west_on") > 0.5f ? 1.0f : 0.4f;

    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillRect (juce::Rectangle<float> (plot.getWidth(), 1.0f).withCentre (plot.getCentre()));
    g.fillRect (juce::Rectangle<float> (1.0f, plot.getHeight()).withCentre (plot.getCentre()));

    const auto fold = read ("west_fold"), symmetry = read ("west_sym");
    const auto stages = juce::jlimit (1, 4, juce::roundToInt (read ("west_stages")));
    const auto gain = 0.35 + 11.65 * (double) (fold * fold);
    const auto bias = 0.5 * (double) symmetry;
    const auto stretch = 1.0 + 0.35 * gain / (double) stages;

    juce::Path path;
    const auto steps = juce::jmax (8, (int) plot.getWidth() * 2);
    for (int i = 0; i <= steps; ++i)
    {
        const auto input = -1.0 + 2.0 * (double) i / (double) steps;
        auto v = input * gain + bias;
        for (int stage = 0; stage < stages; ++stage)
        {
            const auto y = std::sin (juce::MathConstants<double>::halfPi * v);
            v = stage + 1 < stages ? y * stretch : y;
        }
        const auto point = juce::Point<float> (plot.getX() + (float) (i) / (float) steps * plot.getWidth(),
                                               plot.getCentreY() - (float) juce::jlimit (-1.0, 1.0, v) * plot.getHeight() * 0.5f);
        if (i == 0)
            path.startNewSubPath (point);
        else
            path.lineTo (point);
    }
    // (Off, the whole curve dims as the card's knobs do: the trace sets its own colours, so through a layer.)
    g.beginTransparencyLayer (on);
    IlanaTrace::paintTrace (g, path, colour);
    g.endTransparencyLayer();
}

// With its routes, as the voices hear it: a route into FOLD or SYMMETRY
// moves the curve (it was drawn at the bare knob).
float WestDisplay::read (const char* id) const
{
    return modulatedParamValue (processorRef, id);
}

void WestDisplay::timerCallback ()
{
    if (! isShowing())
        return;
    const auto signature = read ("west_fold") * 7.0f + read ("west_sym") * 13.0f + read ("west_stages") * 31.0f + read ("west_on");
    if (juce::approximatelyEqual (signature, lastSignature))
        return;
    lastSignature = signature;
    repaint();
}

ParamPicture::ParamPicture (IlanaSynthAudioProcessor& p, std::vector<juce::String> idsIn, const juce::String& tip)
    : processorRef (p), ids (std::move (idsIn))
{
    setInterceptsMouseClicks (false, false);
    setTooltip (tip);
    startPollingHz (60); // (each frame, as WestDisplay)
}

void ParamPicture::setDragParameters (const juce::String& acrossId, const juce::String& upId)
{
    acrossParameter = processorRef.apvts.getParameter (acrossId);
    upParameter = processorRef.apvts.getParameter (upId);
    const auto live = acrossParameter != nullptr || upParameter != nullptr;
    setInterceptsMouseClicks (live, false);
    setMouseCursor (live ? juce::MouseCursor::UpDownLeftRightResizeCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void ParamPicture::mouseDown (const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
        return;
    beginDrag();
    dragStart = { acrossParameter != nullptr ? acrossParameter->getValue() : 0.0f, upParameter != nullptr ? upParameter->getValue() : 0.0f };
}

void ParamPicture::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    // (A full sweep is the picture's size, at least 140 px: the small SUB and NOISE wells stay steady.)
    const auto fine = e.mods.isShiftDown() ? 0.25f : 1.0f;
    const auto offset = e.getOffsetFromDragStart().toFloat();
    set (acrossParameter, dragStart.x + fine * offset.x / juce::jmax (140.0f, (float) getWidth()));
    set (upParameter, dragStart.y - fine * offset.y / juce::jmax (140.0f, (float) getHeight()));
}

void ParamPicture::mouseDoubleClick (const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
        return;
    endDrag();
    beginDrag();
    for (auto* parameter : { acrossParameter, upParameter })
        set (parameter, parameter != nullptr ? parameter->getDefaultValue() : 0.0f);
    endDrag();
}

void ParamPicture::paintOverChildren (juce::Graphics& g)
{
    if ((acrossParameter == nullptr && upParameter == nullptr) || ! (isMouseOverOrDragging() || dragging))
        return;
    const auto plot = getLocalBounds().toFloat().reduced (5.0f);
    const auto x = acrossParameter != nullptr ? plot.getX() + acrossParameter->getValue() * plot.getWidth() : plot.getCentreX();
    const auto y = upParameter != nullptr ? plot.getBottom() - upParameter->getValue() * plot.getHeight() : plot.getCentreY();
    const auto ring = juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ x, y });
    g.setColour (IlanaTheme::Ui::well.withAlpha (0.8f));
    g.fillEllipse (ring);
    g.setColour (IlanaTheme::Ui::text);
    g.drawEllipse (ring.reduced (1.0f), 1.5f);
}

// With its routes (ilana 2026-11-21, "check for blindspots like this"): the
// body, board, strings and resonance pictures moved only with the bare knob.
float ParamPicture::read (const char* id) const
{
    return modulatedParamValue (processorRef, id);
}

void ParamPicture::beginDrag ()
{
    endDrag();
    for (auto* parameter : { acrossParameter, upParameter })
        if (parameter != nullptr)
            parameter->beginChangeGesture();
    dragging = acrossParameter != nullptr || upParameter != nullptr;
}

void ParamPicture::endDrag ()
{
    if (! dragging)
        return;
    dragging = false;
    for (auto* parameter : { acrossParameter, upParameter })
        if (parameter != nullptr)
            parameter->endChangeGesture();
    repaint();
}

void ParamPicture::set (juce::RangedAudioParameter* parameter, float normalised)
{
    if (parameter == nullptr)
        return;
    // (Snapped to the parameter's own steps, as its knob is.)
    const auto snapped = parameter->convertTo0to1 (parameter->convertFrom0to1 (juce::jlimit (0.0f, 1.0f, normalised)));
    if (! juce::approximatelyEqual (snapped, parameter->getValue()))
        HandEdit::set (*parameter, snapped);
    repaint();
}

void ParamPicture::timerCallback ()
{
    if (! IlanaAnim::showing (*this))
        return;
    auto signature = 0.0;
    auto weight = 1.0;
    for (const auto& id : ids)
    {
        signature += (double) read (id.toRawUTF8()) * weight;
        weight *= 1.7;
    }
    if (signature != lastSignature)
    {
        lastSignature = signature;
        repaint();
    }
}

BodyDisplay::BodyDisplay (IlanaSynthAudioProcessor& p)
    : ParamPicture (p, { "body_type", "body_material", "body_size", "res_on" },
                    "The body's resonance: its modes across the pitch range. TYPE picks their spacing, MATERIAL how long they ring, SIZE slides them.")
{}

void BodyDisplay::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    IlanaTheme::paintWell (g, bounds, 4.0f);
    const auto plot = bounds.reduced (4.0f, 2.0f);
    const auto type = juce::jlimit (0, 4, juce::roundToInt (read ("body_type")));
    const auto material = juce::jlimit (0.0f, 1.0f, read ("body_material"));
    const auto size = juce::jlimit (0.0f, 1.0f, read ("body_size"));
    const auto on = read ("res_on") > 0.5f ? 1.0f : 0.45f;
    const auto metal = juce::jlimit (0.0f, 1.0f, (material - 0.15f) / 0.55f);
    const auto glass = juce::jlimit (0.0f, 1.0f, (material - 0.8f) / 0.2f);
    const auto lifeScale = 0.9f + 0.6f * metal - 0.75f * glass;

    // The first mode sits at 160 Hz at the middle SIZE, an octave per half turn; the axis is 40 Hz to 8 kHz.
    const auto root = 160.0 * std::pow (2.0, (0.5 - (double) size) * 2.0);
    constexpr auto lowHz = 40.0, highHz = 8000.0;
    std::array<double, BodyTuning::modes> hz {}, height {}, width {};
    for (int mode = 0; mode < BodyTuning::modes; ++mode)
    {
        const auto m = (size_t) mode;
        const auto ratio = type == 0 ? (double) (mode + 1) : (double) BodyTuning::shapes[type - 1].ratio[m];
        const auto gain = type == 0 ? 1.0 / (double) (mode + 1) : (double) BodyTuning::shapes[type - 1].gain[m];
        const auto life = type == 0 ? 1.0 / (double) (mode + 1) : (double) BodyTuning::shapes[type - 1].lifetime[m];
        hz[m] = root * ratio;
        height[m] = gain * (1.0 - 0.5 * (1.0 - (double) material) * mode / 7.0);
        width[m] = hz[m] * (0.012 + 0.07 / (1.0 + 5.0 * life * (double) lifeScale));
    }

    juce::Path path;
    const auto steps = juce::jmax (16, (int) plot.getWidth() * 2);
    for (int i = 0; i <= steps; ++i)
    {
        const auto f = lowHz * std::pow (highHz / lowHz, (double) i / (double) steps);
        auto level = 0.0;
        for (size_t m = 0; m < hz.size(); ++m)
        {
            const auto d = (f - hz[m]) / width[m];
            level += height[m] / (1.0 + d * d);
        }
        const auto point = juce::Point<float> (plot.getX() + (float) i / (float) steps * plot.getWidth(),
                                               plot.getBottom() - (float) juce::jlimit (0.0, 1.0, std::sqrt (level)) * plot.getHeight());
        if (i == 0)
            path.startNewSubPath (point);
        else
            path.lineTo (point);
    }
    // (The colour carries the dimming: setColour after setOpacity drops the opacity, UI review 27.)
    const auto colour = IlanaTheme::subNoiseColour().withMultipliedAlpha (on);
    IlanaTrace::paintArea (g, path, colour, plot.getBottom(), plot.getX(), plot.getRight());
    IlanaTrace::paintTrace (g, path, colour);
}

SubWaveDisplay::SubWaveDisplay (IlanaSynthAudioProcessor& p)
    : ParamPicture (p, { "sub_shape", "sub_octave", "subosc_on", "subosc_level", "sub_colour" },
                    "The sub oscillator's wave: sine, square or saw, an octave or two below the note.\nDrag: across for COLOUR, up or down for LEVEL. Double-click resets them.")
{
    setDragParameters ("sub_colour", "subosc_level");
}

void SubWaveDisplay::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    IlanaTheme::paintWell (g, bounds, 4.0f);
    const auto plot = bounds.reduced (4.0f, 2.0f);
    const auto shape = juce::roundToInt (read ("sub_shape"));
    const auto cycles = juce::roundToInt (read ("sub_octave")) == 1 ? 1.0 : 2.0;
    const auto colour = (double) juce::jlimit (0.0f, 1.0f, read ("sub_colour"));
    juce::Path path;
    const auto steps = juce::jmax (16, (int) plot.getWidth() * 2);
    for (int i = 0; i <= steps; ++i)
    {
        const auto phase = std::fmod ((double) i / (double) steps * cycles, 1.0);
        auto v = shape == 1 ? (phase < 0.5 ? 1.0 : -1.0)
                 : shape == 2 ? 1.0 - 2.0 * phase
                              : std::sin (juce::MathConstants<double>::twoPi * phase);
        // COLOUR's tanh drive, as the voice applies it (colourSub): it
        // rounds the square and saw and fattens the sine (the picture didn't change).
        if (colour > 0.0005)
            v = std::tanh (v * (1.0 + 6.0 * colour)) / std::tanh (1.0 + 6.0 * colour);
        const auto point = juce::Point<float> (plot.getX() + (float) i / (float) steps * plot.getWidth(), plot.getCentreY() - (float) v * plot.getHeight() * 0.5f);
        if (i == 0)
            path.startNewSubPath (point);
        else
            path.lineTo (point);
    }
    // (The colour carries the dimming: setColour after setOpacity dropped it, so an off SUB stayed lit, UI review 27.)
    IlanaTrace::paintTrace (g, path, IlanaTheme::subNoiseColour().withMultipliedAlpha (read ("subosc_on") > 0.5f ? 1.0f : IlanaTheme::cardOffAlpha));
}

NoiseColourDisplay::NoiseColourDisplay (IlanaSynthAudioProcessor& p)
    : ParamPicture (p, { "noise_type", "noise_on", "noise_level", "noise_color" },
                    "The noise's spectrum: low pitches left, high right. TYPE sets its slope, COLOUR darkens the top.\nDrag: across for COLOUR, up or down for LEVEL. Double-click resets them.")
{
    setDragParameters ("noise_color", "noise_level");
    generator.prepare (sampleRateShown);
}

double NoiseColourDisplay::typeGainAt (int type, double hz) const
{
    using C = std::complex<double>;
    const auto w = juce::MathConstants<double>::twoPi * hz / sampleRateShown;
    const C z1 = std::polar (1.0, -w); // z^-1
    const auto pole = [&] (double a, double b) { return C (a) / (C (1.0) - b * z1); };
    switch (type)
    {
        case NoiseColours::pink:
        {
            C sum = pole (0.0555179, 0.99886) + pole (0.0750759, 0.99332) + pole (0.1538520, 0.96900)
                    + pole (0.3104856, 0.86650) + pole (0.5329522, 0.55000) + pole (-0.0168980, -0.7616)
                    + 0.5362 + 0.115926 * z1;
            return std::abs (sum) * generator.pinkTrim;
        }
        case NoiseColours::brown:
        {
            const auto leak = (double) generator.brownLeak;
            const auto blocker = (double) generator.blockerCoeff;
            return std::abs (pole ((double) generator.brownGain, leak) * (C (1.0) - z1) / (C (1.0) - blocker * z1));
        }
        case NoiseColours::blue:   return std::abs (C (1.0) - z1) * generator.blueTrim;
        case NoiseColours::violet: return std::abs ((C (1.0) - z1) * (C (1.0) - z1)) * generator.violetTrim;
        case NoiseColours::grey:
        {
            const auto low = pole ((double) generator.greyLowCoeff, 1.0 - generator.greyLowCoeff);
            const auto high = pole ((double) generator.greyHighCoeff, 1.0 - generator.greyHighCoeff);
            return std::abs (0.35 + 2.6 * low + 0.9 * (C (1.0) - high)) * generator.greyTrim;
        }
        default: return 1.0;
    }
}

void NoiseColourDisplay::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    IlanaTheme::paintWell (g, bounds, 4.0f);
    const auto plot = bounds.reduced (4.0f, 2.0f);
    const auto type = juce::jlimit (0, NoiseColours::count - 1, juce::roundToInt (read ("noise_type")));
    const auto level = (double) juce::jlimit (0.0f, 1.0f, read ("noise_level"));
    const auto colour01 = (double) juce::jlimit (0.0f, 1.0f, read ("noise_color"));

    // COLOUR's low-pass as the voice builds it (untouched at 1).
    auto colourCoeff = 1.0, colourGain = 1.0;
    if (colour01 < 0.999)
    {
        const auto cutoff = juce::jmin (0.45 * sampleRateShown, 200.0 * std::pow (100.0, colour01));
        colourCoeff = 1.0 - std::exp (-juce::MathConstants<double>::twoPi * cutoff / sampleRateShown);
        colourGain = std::pow (colourCoeff / (2.0 - colourCoeff), -0.25);
    }

    constexpr auto lowHz = 20.0, highHz = 20000.0, floorDb = -54.0, topDb = 24.0;
    // (LEVEL lifts the picture from 60 percent to its full height, so a quiet noise still shows its shape.)
    const auto height = plot.getHeight() * (float) (0.6 + 0.4 * level);
    juce::Path path;
    const auto steps = juce::jmax (16, (int) plot.getWidth());
    for (int i = 0; i <= steps; ++i)
    {
        const auto x = (double) i / (double) steps;
        const auto hz = lowHz * std::pow (highHz / lowHz, x);
        auto gain = typeGainAt (type, hz);
        if (colour01 < 0.999)
        {
            const auto w = juce::MathConstants<double>::twoPi * hz / sampleRateShown;
            gain *= colourCoeff / std::abs (std::complex<double> (1.0) - (1.0 - colourCoeff) * std::polar (1.0, -w)) * colourGain;
        }
        const auto db = juce::jlimit (floorDb, topDb, 20.0 * std::log10 (juce::jmax (1.0e-6, gain)));
        const auto y = plot.getBottom() - (float) ((db - floorDb) / (topDb - floorDb)) * height;
        const auto point = juce::Point<float> (plot.getX() + (float) x * plot.getWidth(), y);
        if (i == 0)
            path.startNewSubPath (point);
        else
            path.lineTo (point);
    }
    const auto colour = IlanaTheme::subNoiseColour().withMultipliedAlpha (read ("noise_on") > 0.5f ? 1.0f : IlanaTheme::cardOffAlpha);
    IlanaTrace::paintArea (g, path, colour, plot.getBottom(), plot.getX(), plot.getRight());
    IlanaTrace::paintTrace (g, path, colour);
}

BoardResponseDisplay::BoardResponseDisplay (IlanaSynthAudioProcessor& p)
    : ParamPicture (p, { "sb_model", "sb_size", "sb_tone", "sb_on" },
                    "The board's modes: low pitches left, each bar as tall as that mode rings. SIZE slides them, TONE darkens the top, MODEL Dense packs them closer.\nDrag: across for SIZE, up or down for TONE. Double-click resets them.")
{
    setDragParameters ("sb_size", "sb_tone");
}

void BoardResponseDisplay::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    IlanaTheme::paintWell (g, bounds, 4.0f);
    const auto on = read ("sb_on") > 0.5f ? 1.0f : 0.45f;
    g.setColour (IlanaTheme::Ui::text3.withMultipliedAlpha (on));
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true).withKerningFactor (0.09f));
    // (UI review 31, 1: the tab above already says BOARD; "BOARD RESPONSE" lost its last letter in the well.)
    IlanaTheme::drawFitted (g, "RESPONSE", bounds.reduced (6.0f, 3.0f).toNearestInt(), juce::Justification::topLeft);

    const auto plot = bounds.reduced (6.0f, 3.0f).withTrimmedTop (12.0f);
    const auto size = (double) juce::jlimit (0.0f, 1.0f, read ("sb_size"));
    const auto tone = (double) juce::jlimit (0.0f, 1.0f, read ("sb_tone"));
    const auto dense = juce::roundToInt (read ("sb_model")) == 1;
    constexpr double frequencies[] { 92.0, 118.0, 147.0, 181.0, 223.0, 270.0, 330.0, 402.0, 488.0,
                                     590.0, 712.0, 860.0, 1040.0, 1260.0, 1530.0, 1850.0, 2250.0, 2750.0 };
    const auto count = dense ? 36 : (int) std::size (frequencies);
    const auto scale = std::exp2 (0.6 - 1.2 * size);
    const auto corner = 450.0 + 6000.0 * tone * tone;
    constexpr auto lowHz = 70.0, highHz = 3600.0;
    const auto colour = IlanaTheme::subNoiseColour();
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getBottom() - 1.0f, plot.getWidth(), 1.0f));
    for (int m = 0; m < count; ++m)
    {
        // (Dense: the classic set's span with twice the modes, spaced evenly in pitch.)
        const auto base = dense ? 92.0 * std::pow (2750.0 / 92.0, (double) m / (double) (count - 1)) : frequencies[m];
        const auto hz = base * scale;
        if (hz < lowHz || hz > highHz)
            continue;
        const auto t60 = (0.28 - 0.2 * (double) m / (double) count) * (0.6 + 0.9 * size);
        const auto lid = 1.0 / std::sqrt (1.0 + std::pow (hz / corner, 4.0));
        const auto level = juce::jlimit (0.06, 1.0, t60 / 0.42 * (0.35 + 0.65 * lid));
        const auto x = plot.getX() + (float) (std::log (hz / lowHz) / std::log (highHz / lowHz)) * plot.getWidth();
        const auto h = (float) level * plot.getHeight();
        g.setColour (colour.withAlpha ((0.4f + 0.55f * (float) lid) * on));
        g.fillRoundedRectangle (juce::Rectangle<float> (x - 1.2f, plot.getBottom() - h, 2.4f, h), 1.0f);
    }
}

StringsPicture::StringsPicture (IlanaSynthAudioProcessor& p)
    : ParamPicture (p, { "sym_on", "sym_amount", "sym_count", "sym_decay", "stretch", "pedal_res" },
                    stringsTip)
{
    setDragParameters ("sym_decay", "sym_amount");
}

void StringsPicture::setKeys (bool shouldShowKeys)
{
    if (keys == shouldShowKeys)
        return;
    keys = shouldShowKeys;
    setTooltip (keys ? "The piano string's partials: STRETCH pulls the upper ones sharp of the harmonic marks.\nDrag: across for STRETCH, up or down for RING. Double-click resets them."
                     : stringsTip);
    setDragParameters (keys ? "stretch" : "sym_decay", keys ? "pedal_res" : "sym_amount");
    repaint();
}

void StringsPicture::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    IlanaTheme::paintWell (g, bounds, 4.0f);
    const auto plot = bounds.reduced (8.0f, 8.0f);
    const auto colour = IlanaTheme::physicalColour();
    if (keys)
    {
        const auto stretch = (double) juce::jlimit (0.0f, 1.0f, read ("stretch"));
        const auto ring = juce::jlimit (0.0f, 1.0f, read ("pedal_res"));
        constexpr auto partials = 14;
        const auto xFor = [&plot] (double ratio) { return plot.getX() + (float) (std::log (ratio) / std::log (18.0)) * plot.getWidth(); };
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRect (juce::Rectangle<float> (plot.getX(), plot.getBottom() - 1.0f, plot.getWidth(), 1.0f));
        for (int n = 1; n <= partials; ++n)
        {
            const auto harmonic = (double) n;
            const auto stretched = harmonic * std::sqrt (1.0 + 0.004 * stretch * harmonic * harmonic);
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.fillRect (juce::Rectangle<float> (1.0f, 5.0f).withX (xFor (harmonic)).withBottom (plot.getBottom()));
            const auto h = plot.getHeight() * (0.25f + 0.75f * (float) std::pow (harmonic, -0.6)) * (0.85f + 0.15f * ring);
            g.setColour (colour.withAlpha (0.45f + 0.5f * (float) std::pow (harmonic, -0.5)));
            g.fillRoundedRectangle (juce::Rectangle<float> (xFor (stretched) - 1.2f, plot.getBottom() - h, 2.4f, h), 1.0f);
        }
        return;
    }

    const auto on = read ("sym_on") > 0.5f;
    const auto amount = juce::jlimit (0.0f, 1.0f, read ("sym_amount"));
    const auto decay = juce::jlimit (0.0f, 1.0f, read ("sym_decay"));
    const auto count = juce::jlimit (1, 6, juce::roundToInt (read ("sym_count")));
    const auto lane = plot.getHeight() / (float) count;
    for (int i = 0; i < count; ++i)
    {
        const auto base = plot.getY() + lane * ((float) i + 0.5f);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRect (juce::Rectangle<float> (plot.getX(), base - 0.5f, plot.getWidth(), 1.0f));
        juce::Path string;
        const auto width = juce::jmax (2.0f, plot.getWidth());
        const auto mode = (float) (i % 3 + 1);
        for (int x = 0; x <= (int) width; x += 2)
        {
            const auto t = (float) x / width;
            const auto fade = std::exp (-t * (4.5f - 4.0f * decay));
            const auto y = base - std::sin (juce::MathConstants<float>::pi * t * mode * 2.0f) * lane * 0.42f * amount * fade;
            if (x == 0)
                string.startNewSubPath (plot.getX(), y);
            else
                string.lineTo (plot.getX() + (float) x, y);
        }
        IlanaTrace::paintTrace (g, string, colour.withAlpha (on ? 0.9f : 0.25f));
        g.setColour (colour.withAlpha (on ? 0.9f : 0.3f));
        g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ plot.getX(), base }));
    }
}

BodyPicture::BodyPicture (IlanaSynthAudioProcessor& p)
    : ParamPicture (p, { "res_on", "res_amount", "res_decay", "res_offset" },
                    "The body's resonances: OFFSET tunes the peaks, DECAY sharpens them, AMOUNT raises them.\nDrag: across for DECAY, up or down for AMOUNT. Double-click resets them.")
{
    setDragParameters ("res_decay", "res_amount");
}

void BodyPicture::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    IlanaTheme::paintWell (g, bounds, 4.0f);
    const auto plot = bounds.reduced (6.0f, 8.0f);
    const auto on = read ("res_on") > 0.5f;
    const auto amount = juce::jlimit (0.0f, 1.0f, read ("res_amount"));
    const auto decay = (double) juce::jlimit (0.0f, 1.0f, read ("res_decay"));
    const auto f0 = 220.0 * std::pow (2.0, (double) read ("res_offset") / 12.0);
    const auto colour = IlanaTheme::physicalColour();
    juce::Path response;
    const auto width = juce::jmax (2.0f, plot.getWidth());
    for (int x = 0; x <= (int) width; ++x)
    {
        const auto frequency = 60.0 * std::pow (8000.0 / 60.0, (double) x / (double) width);
        auto magnitude = 0.0;
        for (int harmonic = 1; harmonic <= 24; ++harmonic)
        {
            const auto distance = std::log2 (frequency / (f0 * (double) harmonic));
            magnitude += std::exp (-std::pow (distance / juce::jmax (0.03, 0.35 - decay * 0.28), 2.0)) / (double) harmonic;
        }
        magnitude = juce::jlimit (0.0, 1.0, magnitude * (0.25 + amount * 0.75));
        const auto y = plot.getBottom() - (float) magnitude * plot.getHeight() * (on ? 0.95f : 0.2f);
        if (x == 0)
            response.startNewSubPath (plot.getX(), y);
        else
            response.lineTo (plot.getX() + (float) x, y);
    }
    if (on)
        IlanaTrace::paintArea (g, response, colour, plot.getBottom(), plot.getX(), plot.getRight());
    IlanaTrace::paintTrace (g, response, colour.withAlpha (on ? 0.95f : 0.25f));
}

BalanceSlider::BalanceSlider (juce::AudioProcessorValueTreeState& state, const juce::String& id)
    : parameter (*state.getParameter (id)),
      attachment (parameter, [this] (float) { repaint(); }, nullptr)
{
    setTooltip ("BALANCE\nThe mix of Filter 1 and Filter 2 while they run in parallel. Double-click: the middle.");
    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
    attachment.sendInitialUpdate();
}

void BalanceSlider::setColour (juce::Colour newColour)
{
    colour = newColour;
    repaint();
}

void BalanceSlider::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto font = IlanaTheme::font (IlanaTheme::TextSize::packedBody, true);
    g.setFont (font);
    g.setColour (IlanaTheme::Ui::text2);
    g.drawText ("F1", bounds.withWidth (labelWidth), juce::Justification::centredLeft, false);
    g.drawText ("F2", bounds.withTrimmedLeft (bounds.getWidth() - labelWidth), juce::Justification::centredRight, false);
    const auto track = trackArea();
    g.setColour (IlanaTheme::Ui::track);
    g.fillRoundedRectangle (track.withSizeKeepingCentre (track.getWidth(), 3.0f), 1.5f);
    g.setColour (IlanaTheme::Ui::text3);
    g.fillRect (juce::Rectangle<float> (1.0f, 9.0f).withCentre (track.getCentre()));
    const auto x = track.getX() + parameter.getValue() * track.getWidth();
    const auto thumb = juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ x, track.getCentreY() });
    g.setColour (colour);
    g.fillEllipse (thumb.expanded (2.0f));
    g.setColour (IlanaTheme::Ui::text);
    g.fillEllipse (thumb);
}

void BalanceSlider::mouseDown (const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
        return;
    dragging = true;
    attachment.beginGesture();
    dragTo (event.position.x);
}

void BalanceSlider::dragTo (float x)
{
    const auto track = trackArea();
    const ParameterEchoGuard::HandScope hand; // (the editor's own write: ParameterEchoGuard)
    attachment.setValueAsPartOfGesture (parameter.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, (x - track.getX()) / track.getWidth())));
}

void OscScrollBar::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (IlanaTheme::Ui::line.withAlpha (0.9f));
    g.fillRoundedRectangle (bounds, 2.5f);

    const auto total = getMaximumRangeLimit() - getMinimumRangeLimit();
    if (total <= 0.0)
        return;
    const auto top = (float) ((getCurrentRangeStart() - getMinimumRangeLimit()) / total) * bounds.getHeight();
    const auto height = juce::jmax (16.0f, (float) (getCurrentRangeSize() / total) * bounds.getHeight());
    g.setColour (IlanaTheme::Ui::text2);
    g.fillRoundedRectangle (bounds.getX(), bounds.getY() + top, bounds.getWidth(), juce::jmin (height, bounds.getHeight() - top), 2.5f);
}

StereoPopover::StereoPopover (IlanaSynthAudioProcessor& p)
    : looseBoth (p.apvts, "tune_loose_both", "Sharp and flat")
{
    for (const auto& [id, label] : { std::pair<const char*, const char*> { "voice_spread", "SPREAD" }, { "unison_random", "PHASE" },
                                     { "drift", "DRIFT" }, { "tune_loose", "LOOSE" } })
    {
        auto knob = std::make_unique<KnobControl> (p.apvts, id, label, colour(), false);
        knob->setPackedDial (dialSize);
        knob->setPackedValueRoom (12);
        addAndMakeVisible (*knob);
        knobs.push_back (std::move (knob));
    }
    looseBoth.setPackedName (ToggleControl::NamePlace::right);
    looseBoth.setRightNameSize (8.5f);
    looseBoth.setSwitchColour (colour());
    addAndMakeVisible (looseBoth);
    closeButton.setTooltip ("Close (Escape)");
    closeButton.onClick = [this] { if (onClose != nullptr) onClose(); };
    addAndMakeVisible (closeButton);
    setWantsKeyboardFocus (true);
}

void StereoPopover::visibilityChanged ()
{
    if (isVisible())
        juce::Desktop::getInstance().addGlobalMouseListener (this);
    else
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
}

void StereoPopover::mouseDown (const juce::MouseEvent& event)
{
    if (! isVisible() || event.eventComponent == nullptr || event.eventComponent == this || isParentOf (event.eventComponent))
        return;
    if (isOwnButton != nullptr && isOwnButton (event.eventComponent))
        return;
    // (A menu or a value box the pop-up opened is not "elsewhere".)
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
        return;
    if (onClose != nullptr)
        onClose();
}

void StereoPopover::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced (3.0f);
    for (int ring = 4; ring >= 1; --ring)
    {
        g.setColour (juce::Colours::black.withAlpha (0.14f));
        g.fillRoundedRectangle (bounds.expanded ((float) ring).translated (0.0f, 2.0f), 9.0f + (float) ring);
    }
    IlanaTheme::paintCard (g, bounds, 9.0f, colour());
    const auto header = bounds.toNearestInt().removeFromTop (headerHeight);
    g.setColour (IlanaTheme::Ui::line.withAlpha (0.6f));
    g.fillRect (header.getX() + 1, header.getBottom() - 1, header.getWidth() - 2, 1);
    IlanaTheme::paintTag (g, { (float) header.getX() + 12.0f, (float) header.getCentreY() }, colour());
    g.setColour (IlanaTheme::Ui::text);
    g.setFont (IlanaTheme::font (13.0f, true));
    const auto title = juce::String ("VOICE");
    g.drawText (title, header.withTrimmedLeft (21), juce::Justification::centredLeft, false); // off-grid
    g.setColour (IlanaTheme::Ui::text2);
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::packedBody, true));
    g.drawText ("STEREO SETTINGS", header.withTrimmedLeft (21 + juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (13.0f, true)), title) + 8),
                juce::Justification::centredLeft, false);
}

void StereoPopover::resized ()
{
    auto area = getLocalBounds().reduced (3); // off-grid
    closeButton.setBounds (juce::Rectangle<int> (16, 16).withCentre ({ area.getRight() - 13, area.getY() + headerHeight / 2 }));
    area.removeFromTop (headerHeight);
    auto foot = area.removeFromBottom (19).reduced (10, Space::s2); // off-grid
    auto x = area.getX() + (area.getWidth() - (int) knobs.size() * cell) / 2;
    for (auto& knob : knobs)
    {
        knob->setBounds (KnobControl::packedBoundsFor ({ x, area.getY() + 3, cell, (int) dialSize + 10 }));
        x += cell;
    }
    // (Under LOOSE, the knob it belongs to, its right edge on the knobs'.)
    looseBoth.setBounds (foot.withLeft (juce::jmax (foot.getX(), x - 100)).withRight (x));
}

bool StereoPopover::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && onClose != nullptr)
    {
        onClose();
        return true;
    }
    return false;
}

BandsFoldRail::BandsFoldRail (bool isBar)
    : juce::Button (isBar ? "Unfold modules" : "Fold modules")
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setFolded (isBar);
}

void BandsFoldRail::setFolded (bool shouldBeFolded)
{
    folded = shouldBeFolded;
    setTooltip (folded ? "Unfold SUB, NOISE, FILTER, ENVELOPE, LFO, STRINGS and BODY"
                       : "Fold this section down to see the whole oscillator section");
    repaint();
}

juce::String BandsFoldRail::foldedText ()
{
        const auto dot = "  " + juce::String::charToString ((juce::juce_wchar) 0x00b7) + "  ";
        return juce::StringArray { "SUB", "NOISE", "FILTER", "ENVELOPE", "LFO", "STRINGS", "BODY" }.joinIntoString (dot);
    }

void BandsFoldRail::paintButton (juce::Graphics& g, bool hovered, bool down)
{
    const auto r = getLocalBounds().toFloat();
    const auto font = IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true).withKerningFactor (0.09f);
    const auto ink = (hovered || down ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
    const auto chevron = [&g] (juce::Point<float> centre, bool up, juce::Colour colour)
    {
        juce::Path path;
        const auto w = 3.5f, h = up ? -2.0f : 2.0f;
        path.startNewSubPath (centre.x - w, centre.y - h);
        path.lineTo (centre.x, centre.y + h);
        path.lineTo (centre.x + w, centre.y - h);
        g.setColour (colour);
        g.strokePath (path, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };

    if (! folded)
    {
        // (Open: a small tab over the cards' edge, no row of its own, so no card loses height.)
        const auto pill = r.reduced (0.5f);
        g.setColour (hovered || down ? IlanaTheme::Ui::hover : IlanaTheme::Ui::raised);
        g.fillRoundedRectangle (pill, pill.getHeight() * 0.5f);
        g.setColour (IlanaTheme::Ui::line);
        g.drawRoundedRectangle (pill.reduced (0.5f), pill.getHeight() * 0.5f, 1.0f);
        g.setColour (ink);
        g.setFont (font);
        chevron (pill.getCentre().translated (0.0f, 0.5f), false, ink);
        return;
    }

    const auto card = r.reduced (0.5f);
    g.setColour (hovered || down ? IlanaTheme::Ui::raised : IlanaTheme::Ui::panel);
    g.fillRoundedRectangle (card, 6.0f);
    g.setColour (IlanaTheme::Ui::line);
    g.drawRoundedRectangle (card, 6.0f, 1.0f);
    g.setColour (ink);
    g.setFont (font);
    g.drawText (foldedText(), r, juce::Justification::centred, false);
    chevron ({ r.getX() + 14.0f, r.getCentreY() }, true, ink);
    chevron ({ r.getRight() - 14.0f, r.getCentreY() }, true, ink);
}

PlayPage::PlayPage (IlanaSynthAudioProcessor& p)
    : processorRef (p), oscView (p), envelopeCard (p, SourceCarouselCard::Kind::envelope), lfoCard (p, SourceCarouselCard::Kind::lfo),
      filterDisplay (p)
{
    setOpaque (true); // paint() covers every pixel (paintPageBackground first); the editor skips its ground under it
        IlanaTheme::identityColourListeners (&p).add (this);
        if (auto* page = oscView.getPage())
            page->setEmbedded (true);
        oscView.setMaximumScale (1.0f);
        oscView.setOverlayScroll (true);
        oscView.onViewMoved = [this] { syncOscBar(); };
        addAndMakeVisible (oscView);
        oscBar.setAutoHide (false);
        oscBar.addListener (this);
        addChildComponent (oscBar);
        addAndMakeVisible (foldTab);
        addChildComponent (foldBar);
        foldTab.onClick = [this] { setBandsFolded (true, true); };
        foldBar.onClick = [this] { setBandsFolded (false, true); };
        addChildComponent (foldPicture);
        foldSlide.tick = [this]
        {
            // (0.3 s end to end, by the clock, so a slow frame never slows the slide down.)
            const auto target = bandsFolded ? 1.0f : 0.0f;
            const auto step = foldSlide.frameSeconds() * (float) IlanaAnim::motionClockRate() / 0.30f;
            foldShown = target > foldShown ? juce::jmin (target, foldShown + step) : juce::jmax (target, foldShown - step);
            if (foldShown == target)
            {
                foldSlide.stopTimer();
                foldPicture.setVisible (false);
                foldPicture.image = {};
                resized();
                // (The cards' frames and headers are this page's own painting: moving the controls repaints only
                // them, so the page repaints too, ilana 2026-11-05.)
                repaint();
                return;
            }
            // (Only the picture, the tab and the bar move: JUCE repaints where they were and are.)
            placeFoldParts();
        };

        auto& state = p.apvts;
        const auto knob = [&] (const juce::String& id, const juce::String& label, juce::Colour colour)
        {
            auto control = std::make_unique<KnobControl> (state, id, label, colour, false);
            control->setPackedDial (dialSize);
            control->setPackedValueRoom (12);
            addAndMakeVisible (*control);
            return control;
        };
        const auto bareSwitch = [&] (const juce::String& id, juce::Colour colour, const juce::String& tip)
        {
            auto toggle = std::make_unique<ToggleControl> (state, id, "ON");
            toggle->setBareSwitch (true);
            toggle->setSwitchColour (colour);
            toggle->getButton().setTooltip (tip);
            addAndMakeVisible (*toggle);
            return toggle;
        };
        const auto menuFor = [&] (const juce::String& id, const juce::String& prefix, const juce::String& tip)
        {
            auto menu = std::make_unique<ComboControl> (state, id, prefix);
            menu->setTooltip (tip);
            menu->getComboBox().setTooltip (tip);
            menu->setPackedMenu (true);
            addAndMakeVisible (*menu);
            return menu;
        };

        // FILTER (mockup v3): Filter 1 and 2 in one card. F1 / F2 pick whose type, slope and knobs show; the
        // response draws both and the spectrum. SERIAL / PARALLEL in the header, BALANCE while parallel,
        // MORPH on the types that morph, Filter 2's switch in its view.
        addAndMakeVisible (filterDisplay);
        filterTabs.onPick = [this] (int index) { showFilter (index); };
        // (WEST COAST is FILTER's third view, ilana's layout 2026-10-29: its pill carries a dot while it plays.)
        filterTabs.isMarked = [this] (int index) { return index == 2 && readInt ("west_on") != 0; };
        filterTabs.markColour = [] (int) { return westColour(); };
        filterTabs.addMouseListener (this, false); // (its right-click: the filter's module menu)
        addAndMakeVisible (filterTabs);
        for (int f = 0; f < 2; ++f)
        {
            const juce::String prefix (f == 0 ? "f1" : "f2");
            const auto colour = filterColour (f);
            auto& card = filters[(size_t) f];
            card.type = std::make_unique<ComboControl> (state, prefix + "_type", "");
            {
                // (Same item ids, so the attachment still matches them.)
                auto& box = card.type->getComboBox();
                const auto shortNames = FilterTypeGrid::shortNames();
                const auto names = FilterType::getNames();
                box.clear (juce::dontSendNotification);
                for (int index = 0; index < names.size(); ++index)
                    box.addItem (index < shortNames.size() ? shortNames[index] : names[index], index + 1);
                box.setSelectedId (readInt (prefix + "_type") + 1, juce::dontSendNotification);
            }
            const juce::String typeTip ("FILTER " + juce::String (f + 1) + " TYPE\nThe filter model, grouped by family.");
            card.type->setTooltip (typeTip);
            card.type->getComboBox().setTooltip (typeTip);
            card.type->setPopupOverride ([this, combo = &card.type->getComboBox(), id = prefix + "_type", f] { showFilterTypeMenu (*combo, id, f); });
            card.type->setPackedMenu (true);
            card.type->getComboBox().getProperties().set ("bare", true); // (a header line's menu: UI polish 2026-11-25)
            addAndMakeVisible (*card.type);
            card.slope = std::make_unique<PillChoice> (state, prefix + "_slope", juce::StringArray { "12 dB", "24 dB" }, colour, "SLOPE\n12 dB is gentler and brighter; 24 dB cuts harder.");
            card.slope->setStacked ("SLOPE");
            addAndMakeVisible (*card.slope);
            for (const auto& spec : { std::pair<const char*, const char*> { "_cutoff", "CUTOFF" }, { "_reso", "RESO" }, { "_drive", "DRIVE" },
                                      { "_keytrack", "KEY TRACK" }, { "_morph", "MORPH" } })
            {
                card.knobs.push_back (knob (prefix + spec.first, spec.second, colour));
                card.knobs.back()->setPackedNameWrap (true);
                // A DX7 voice has no filter until CUTOFF comes down: the rest dims (I14-3).
                if (juce::String (spec.first) != "_cutoff")
                    effectRules.add (*card.knobs.back(), [this] { return ! operatorFilterOff; },
                                     "a DX7 voice has no filter: turn CUTOFF down to bring one in");
            }
        }
        routing = std::make_unique<PillChoice> (state, "filters_parallel", juce::StringArray { "SERIAL", "PARALLEL" }, IlanaTheme::Ui::text2,
                                                "Filter routing\nSERIAL runs Filter 1 into Filter 2; PARALLEL runs them side by side and BALANCE mixes them.");
        addAndMakeVisible (*routing);
        balance = std::make_unique<BalanceSlider> (state, "filter_balance");
        addChildComponent (*balance);
        // Filter 2 has no on parameter: OFF parks its CUTOFF wide open (as the FILTER page's switch did).
        f2Switch.setClickingTogglesState (false);
        f2Switch.getProperties().set ("switch", true);
        f2Switch.setTooltip ("Filter 2 on or off. Off is wide open (CUTOFF at the top), so it passes everything; ON brings its CUTOFF back.");
        f2Switch.onClick = [this] { toggleFilter2(); };
        addChildComponent (f2Switch);

        // STRINGS · KEYS: the sympathetic strings (their switch, Manual tuning and its six notes, three knobs)
        // or the piano KEYS knobs.
        stringsTabs.onPick = [this] (int index) { showStrings (index); };
        addAndMakeVisible (stringsTabs);
        stringsOn = bareSwitch ("sym_on", stringsColour(), "Sympathetic strings: shared drone strings that ring with everything you play");
        stringsManual = std::make_unique<PillChoice> (state, "sym_manual", juce::StringArray { "AUTO", "MANUAL" }, stringsColour(),
                                                      "TUNING\nAUTO tunes the strings to what you play; MANUAL to the six NOTES you pick.");
        addAndMakeVisible (*stringsManual);
        tuneButton.setTooltip ("NOTES\nThe sympathetic strings' six notes (MANUAL tuning)");
        tuneButton.onClick = [this] { showTuning (! tuningPopover.isVisible() || tuningGrow.isClosing()); };
        addAndMakeVisible (tuneButton);
        for (const auto& [id, label] : { std::pair<const char*, const char*> { "sym_amount", "AMOUNT" }, { "sym_count", "COUNT" }, { "sym_decay", "DECAY" } })
            stringsKnobs.push_back (knob (id, label, stringsColour()));
        // (One line each: KEY, DAMPER and PEDAL sit under one NOISE label; RING is the pedal's resonance, a word that fits 43 px.)
        for (const auto& [id, label] : { std::pair<const char*, const char*> { "stretch", "STRETCH" }, { "pedal_res", "RING" }, { "mech_key", "KEY" },
                                         { "mech_damper", "DAMPER" }, { "mech_pedal", "PEDAL" } })
            keysKnobs.push_back (knob (id, label, stringsColour()));
        for (int i = 0; i < 6; ++i)
        {
            auto note = std::make_unique<KnobControl> (state, "sym_note" + juce::String (i + 1), "NOTE " + juce::String (i + 1), stringsColour(), false);
            note->setPackedDial (36.0f);
            tuningPopover.addAndMakeVisible (*note);
            tuningNotes.push_back (std::move (note));
        }
        tuningPopover.isOwnButton = [this] (juce::Component* c) { return c == &tuneButton || c == stringsManual.get(); };
        tuningPopover.onClose = [this] { showTuning (false); };
        addChildComponent (tuningPopover);

        // WEST COAST: its switch, GATE, PLACE and STRIKE BY menus in the header, the fold's curve and seven knobs.
        westDisplay = std::make_unique<WestDisplay> (p);
        addAndMakeVisible (*westDisplay);
        westOn = bareSwitch ("west_on", westColour(), "WEST COAST on or off: a wavefolder into a low-pass gate");
        westMode = menuFor ("west_mode", "", "GATE\nHow the low-pass gate opens: Combo, Low Pass or VCA.");
        westPosition = menuFor ("west_pos", "", "PLACE\nWhere WEST sits: after the filters, or in Filter 2's place.");
        {
            // (Full words, UI review 25; the saved choice strings stay.)
            auto& box = westPosition->getComboBox();
            const auto selectedId = box.getSelectedId();
            box.changeItemText (2, "As Filter 2");
            box.setSelectedId (selectedId, juce::dontSendNotification);
        }
        westSource = menuFor ("west_src", "STRIKE BY", "STRIKE BY\nWhat strikes the gate: each note, or a modulation source.");
        {
            auto& box = westSource->getComboBox();
            const auto selectedId = box.getSelectedId();
            box.changeItemText (1, "Note"); // ("Note Strike": STRIKE BY says the rest)
            box.setSelectedId (selectedId, juce::dontSendNotification);
        }
        for (const auto& spec : { std::pair<const char*, const char*> { "west_fold", "FOLD" }, { "west_sym", "SYMMETRY" }, { "west_stages", "STAGES" },
                                  { "west_decay", "DECAY" }, { "west_res", "RESO" }, { "west_strike", "STRIKE" }, { "west_open", "OPEN" } })
            westKnobs.push_back (knob (spec.first, spec.second, westColour()));

        // BODY · BOARD: the physical body (the FILTER tab's) and the soundboard (the OSC tab's), each with its
        // own switch in the header, so either, both or none play; the tabs pick whose controls show.
        bodyTab.onPick = [this] (int) { showBody (0); };
        boardTab.onPick = [this] (int) { showBody (1); };
        addAndMakeVisible (bodyTab);
        addAndMakeVisible (boardTab);
        bodyOn = bareSwitch ("res_on", bodyColour(), "BODY on or off: the oscillator mix excites a resonant body");
        boardOn = bareSwitch ("sb_on", bodyColour(), "SOUNDBOARD on or off: a wooden board under the whole voice");
        // (UI review 31, 20: in the header beside the two switches, where only the values fit: the coupling's
        // say what they are, and the tooltips name both menus.)
        bodyType = menuFor ("body_type", {}, "BODY TYPE\nClassic, bar, plate, bell, shell or guitar.");
        bodyCoupling = menuFor ("body_coupling_mode", {}, "COUPLING\nWhich way the strings and the body push on each other.");
        {
            auto& box = bodyCoupling->getComboBox();
            const auto selectedId = box.getSelectedId();
            const auto arrow = juce::String::fromUTF8 (" \xe2\x86\x92 ");
            box.changeItemText (1, "No coupling");
            box.changeItemText (2, "String" + arrow + "body");
            box.changeItemText (3, "Body" + arrow + "string");
            box.changeItemText (4, juce::String::fromUTF8 ("String \xe2\x86\x94 string"));
            box.setSelectedId (selectedId, juce::dontSendNotification);
        }
        for (const auto& spec : { std::pair<const char*, const char*> { "res_amount", "AMOUNT" }, { "res_decay", "DECAY" }, { "body_coupling", "COUPLE" },
                                  { "body_material", "MATERIAL" }, { "body_size", "SIZE" }, { "res_offset", "OFFSET" }, { "res_keytrack", "KEY TRACK" } })
            bodyKnobs.push_back (knob (spec.first, spec.second, bodyColour()));
        boardModel = menuFor ("sb_model", "MODEL", "SOUNDBOARD MODEL\nClassic, or Dense for a thicker board.");
        for (const auto& spec : { std::pair<const char*, const char*> { "sb_size", "SIZE" }, { "sb_tone", "TONE" }, { "sb_mix", "MIX" } })
            boardKnobs.push_back (knob (spec.first, spec.second, bodyColour()));
        boardResponse = std::make_unique<BoardResponseDisplay> (p);
        addAndMakeVisible (*boardResponse);
        stringsPicture = std::make_unique<StringsPicture> (p);
        addAndMakeVisible (*stringsPicture);
        bodyPicture = std::make_unique<BodyPicture> (p);
        addAndMakeVisible (*bodyPicture);

        // SUB and NOISE: each its own card, switch, menu, picture and two knobs.
        subOn = bareSwitch ("subosc_on", subColour(), "SUB on or off: a sine, square or saw an octave or two down");
        noiseOn = bareSwitch ("noise_on", subColour(), "NOISE on or off");
        updateNoiseSilent();
        subShape = menuFor ("sub_shape", "WAVE", "SUB WAVE\nSine for clean weight, Square or Saw for grit.");
        noiseType = menuFor ("noise_type", "TYPE", "NOISE TYPE\nWhite, pink, brown, blue, violet or grey.");
        subOctave = std::make_unique<PillChoice> (state, "sub_octave", juce::StringArray { "-2", "-1" }, subColour(), "SUB OCTAVE\n-1 or -2 octaves below the note.", std::vector<int> { 1, 0 });
        addAndMakeVisible (*subOctave);
        subLevel = knob ("subosc_level", "LEVEL", subColour());
        subColourKnob = knob ("sub_colour", "COLOUR", subColour());
        noiseLevel = knob ("noise_level", "LEVEL", subColour());
        noiseColour = knob ("noise_color", "COLOUR", subColour());
        subWave = std::make_unique<SubWaveDisplay> (p);
        addAndMakeVisible (*subWave);
        noiseBand = std::make_unique<NoiseColourDisplay> (p);
        addAndMakeVisible (*noiseBand);

        // What doesn't act dims in place; the cards keep their size. A card switched off dims as an off oscillator does.
        const auto cardOff = [] { return IlanaTheme::cardOffAlpha; };
        for (auto* part : std::initializer_list<juce::Component*> { subShape.get(), subOctave.get(), subLevel.get(), subColourKnob.get() })
            effectRules.add (*part, [this] { return readInt ("subosc_on") != 0; }, "SUB is off: switch it on", cardOff);
        for (auto* part : std::initializer_list<juce::Component*> { noiseType.get(), noiseLevel.get(), noiseColour.get() })
            effectRules.add (*part, [this] { return readInt ("noise_on") != 0; }, "NOISE is off: switch it on", cardOff);
        for (auto& part : stringsKnobs)
            effectRules.add (*part, [this] { return readInt ("sym_on") != 0; }, "STRINGS is off: switch it on", cardOff);
        effectRules.add (*stringsManual, [this] { return readInt ("sym_on") != 0; }, "STRINGS is off: switch it on", cardOff);
        // WEST off: its menus and knobs dim like every other card's (UI review 25).
        for (auto* part : std::initializer_list<juce::Component*> { westMode.get(), westPosition.get(), westSource.get() })
            effectRules.add (*part, [this] { return readInt ("west_on") != 0; }, "WEST COAST is off: switch it on", cardOff);
        for (auto& part : westKnobs)
            effectRules.add (*part, [this] { return readInt ("west_on") != 0; }, "WEST COAST is off: switch it on", cardOff);
        for (auto* part : std::initializer_list<juce::Component*> { boardModel.get(), boardKnobs[0].get(), boardKnobs[1].get(), boardKnobs[2].get() })
            effectRules.add (*part, [this] { return readInt ("sb_on") != 0; }, "SOUNDBOARD is off: switch it on", cardOff);
        // (As on the FILTER tab: off, the body's controls dim, but the coupling while it couples the strings, which works without it.)
        const auto stringsCoupling = [this] { return readInt ("body_coupling_mode") == 3; };
        const auto modal = [this] { return readInt ("body_type") > 0; };
        effectRules.add (*bodyType, [this] { return readInt ("res_on") != 0; }, "BODY is off: switch it on", cardOff);
        effectRules.add (*bodyKnobs[0], [this] { return readInt ("res_on") != 0; }, "BODY is off: switch it on", cardOff);
        effectRules.add (*bodyCoupling, [this, stringsCoupling] { return readInt ("res_on") != 0 || stringsCoupling(); }, "BODY is off: switch it on", cardOff);
        // Knobs: AMOUNT DECAY COUPLE / MATERIAL SIZE OFFSET KEY TRK.
        effectRules.add (*bodyKnobs[2], [this, stringsCoupling, modal]
                         { return stringsCoupling() || (readInt ("body_coupling_mode") != 0 && modal() && readInt ("res_on") != 0); },
                         "COUPLING is Off, or needs a modal BODY");
        for (const size_t i : std::initializer_list<size_t> { 3, 4 })
            effectRules.add (*bodyKnobs[i], [this, modal] { return readInt ("res_on") != 0 && modal(); }, "BODY is off, or Classic");
        for (const size_t i : std::initializer_list<size_t> { 1, 5, 6 })
            effectRules.add (*bodyKnobs[i], [this] { return readInt ("res_on") != 0; }, "BODY is off: switch it on", cardOff);
        effectRules.add (*balance, [this] { return readInt ("filters_parallel") != 0; }, "the filters are in SERIAL");

        // ENVELOPE and LFO: EDIT (or the title) opens the source's pop-up editor.
        envelopeCard.onEdit = [this] (int source, juce::Component& anchor) { if (onEditSource != nullptr) onEditSource (source, anchor); };
        lfoCard.onEdit = [this] (int source, juce::Component& anchor) { if (onEditSource != nullptr) onEditSource (source, anchor); };
        addAndMakeVisible (envelopeCard);
        addAndMakeVisible (lfoCard);

        showFilter (0);
        showStrings (0);
        showBody (0);
        dotClock.tick = [this] { tickDots(); };
        for (const auto* id : dotSwitchIds)
            processorRef.apvts.addParameterListener (id, this);
        startTimerHz (4);
    }

PlayPage::~PlayPage ()
{
    IlanaTheme::identityColourListeners (&processorRef).remove (this);
    for (const auto* id : dotSwitchIds)
        processorRef.apvts.removeParameterListener (id, this);
    cancelPendingUpdate();
    stopTimer();
    dotClock.stopTimer();
}

void PlayPage::mouseDown (const juce::MouseEvent& event)
{
    if (! event.mods.isPopupMenu())
        return;

    const struct { juce::Rectangle<int> card; int key; const char* name; } tags[]
    {
        { filterBounds, westShown() ? SectionColours::westKey : SectionColours::envKey (filterTabs.getSelected() == 0 ? 1 : 2),
          westShown() ? "West coast" : filterTabs.getSelected() == 0 ? "Filter 1" : "Filter 2" },
        { stringsBounds, SectionColours::physicalKey, "Strings and body" },
        { bodyBounds, SectionColours::physicalKey, "Strings and body" },
        { westBounds, SectionColours::westKey, "West coast" },
        { subBounds, SectionColours::subKey, "Sub and noise" },
        { noiseBounds, SectionColours::subKey, "Sub and noise" },
    };

    for (const auto& tag : tags)
    {
        const auto dot = juce::Rectangle<int> (tag.card.getX() + 4, tag.card.getY(), 22, headerHeight);
        if (event.eventComponent == this && ! tag.card.isEmpty() && dot.contains (event.getPosition()))
        {
            SectionColourPicker::show (processorRef, tag.key, tag.name, *this, dot);
            return;
        }
    }

    showFilterMenuFor (event);
}

void PlayPage::identityColoursChanged ()
{
    envelopeCard.refreshColours();
    lfoCard.refreshColours();

    for (int f = 0; f < 2; ++f)
    {
        const auto colour = filterColour (f);
        filters[(size_t) f].slope->setColour (colour);
        for (auto& knob : filters[(size_t) f].knobs)
            knob->setIdentityColour (colour);
    }
    filterTabs.setColour (filterCardColour());
    if (balance != nullptr && ! westShown())
        balance->setColour (filterColour (filterTabs.getSelected()));

    const auto physical = stringsColour();
    stringsTabs.setColour (physical);
    bodyTab.setColour (physical);
    boardTab.setColour (physical);
    for (auto* toggle : { stringsOn.get(), bodyOn.get(), boardOn.get() })
        toggle->setSwitchColour (physical);
    stringsManual->setColour (physical);
    for (auto* list : { &stringsKnobs, &keysKnobs, &tuningNotes, &bodyKnobs, &boardKnobs })
        for (auto& knob : *list)
            knob->setIdentityColour (physical);

    westOn->setSwitchColour (westColour());
    filterTabs.repaint();
    for (auto& knob : westKnobs)
        knob->setIdentityColour (westColour());

    const auto sub = subColour();
    for (auto* toggle : { subOn.get(), noiseOn.get() })
        toggle->setSwitchColour (sub);
    subOctave->setColour (sub);
    for (auto* knob : { subLevel.get(), subColourKnob.get(), noiseLevel.get(), noiseColour.get() })
        knob->setIdentityColour (sub);

    repaint();
}

void PlayPage::showFilterMenuFor (const juce::MouseEvent& event)
{
    auto filter = filterTabs.getSelected();

    if (event.eventComponent == &filterTabs)
    {
        filter = filterTabs.optionAt (event.getPosition());
        if (filter < 0)
            return;
    }
    else if (event.eventComponent != this || ! filterBounds.withHeight (headerHeight).contains (event.getPosition()))
        return;

    if (filter == 2)
        return; // (WEST has no Copy / Paste / Init)

    buildFilterMenu (filter).showMenuAsync (IlanaTheme::menuOptions (&filterTabs).withMousePosition());
}

juce::PopupMenu PlayPage::buildFilterMenu (int filter)
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("FILTER " + juce::String (filter + 1));
    ModuleMenu::addItems (menu, processorRef, ModuleMenu::Kind::Filter, filter);
    return menu;
}

void PlayPage::paint (juce::Graphics& g)
{
        IlanaTheme::paintPageBackground (g, getLocalBounds());

        for (size_t i = 0; i < dots.size(); ++i)
        {
            if (dots[i].lit < 0.0f)
            {
                dots[i].target = dotTarget (i);
                dots[i].lit = dots[i].target ? 1.0f : 0.0f;
            }
        }

        // (A switched-off card's dot dims as an off oscillator's does: UI review 26.)
        paintCardWithHeader (g, filterBounds, "FILTER", filterCardColour(), dots[0]);
        paintCardWithHeader (g, stringsBounds, {}, stringsColour(), dots[1]);
        paintCardWithHeader (g, bodyBounds, {}, bodyColour(), dots[3]);
        paintCardWithHeader (g, subBounds, "SUB", subColour(), dots[4]);
        paintCardWithHeader (g, noiseBounds, "NOISE", subColour(), dots[5]);

        // STRINGS' TUNING over AUTO / MANUAL and NOTES; KEYS' NOISE over KEY, DAMPER and PEDAL.
        const auto strings = stringsTabs.getSelected() == 0;
        paintGroupLabel (g, strings ? tuningGroup : noiseGroup, strings ? "TUNING" : "NOISE", ! strings || readInt ("sym_on") != 0);
    }

void PlayPage::paintGroupLabel (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text, bool lit)
{
    if (area.isEmpty())
        return;
    const auto font = IlanaTheme::font (IlanaTheme::TextSize::packedLabel, true).withKerningFactor (0.09f);
    const auto textW = (float) juce::GlyphArrangement::getStringWidthInt (font, text) + 2.0f;
    const auto r = area.toFloat();
    const auto alpha = lit ? 1.0f : IlanaTheme::dimmedAlpha;
    g.setColour (IlanaTheme::Ui::line.withMultipliedAlpha (alpha));
    const auto ruleW = (r.getWidth() - textW) * 0.5f - 5.0f;
    if (ruleW > 2.0f)
    {
        g.fillRect (juce::Rectangle<float> (r.getX(), r.getCentreY(), ruleW, 1.0f));
        g.fillRect (juce::Rectangle<float> (r.getRight() - ruleW, r.getCentreY(), ruleW, 1.0f));
    }
    g.setColour (IlanaTheme::Ui::text3.withMultipliedAlpha (alpha));
    g.setFont (font);
    g.drawText (text, r, juce::Justification::centred, false);
}

void PlayPage::resized ()
{
        auto area = getLocalBounds().reduced (sideMargin, 0);
        // The oscillator cards take what they need (all three of them, or the page scrolls them);
        // the two module bands sit under them at one height.
        const auto bottom = area.getBottom() - bottomMargin;
        // (ilana's layout, 2026-10-29: two rows of 108, so the oscillator area is a little shorter and scrolls.)
        // (ilana's layout, 2026-10-29: two rows, one height on every patch. 119 rather than her 108, so two wavetable
        // cards and their add row end right above them, no empty strip; a third card scrolls.)
        const auto bandsHeight = juce::jmin (2 * rowHeight + vGap, juce::jmax (2 * minBand + vGap, area.getHeight() / 2));
        // (ilana 2026-11-04/05: the module block folds down to one line at the foot and slides there; open, the
        // chevron tab sits on its top edge.)
        // (Three full oscillator cards: the bands sit right under them, the little slack goes to the foot.)
        const auto oscMin = oscView.getPage() != nullptr ? oscView.getPage()->getReferenceHeight() : 0;
        const auto openTop = oscMin > bottom - bandsHeight - 14 ? juce::jmin (bottom - bandsHeight, oscMin) : bottom - bandsHeight;
        const auto foldedTop = bottom - foldedRailHeight;
        const auto slide = IlanaAnim::easeInOutCubic (foldShown);
        const auto lerp = [slide] (int from, int to) { return juce::roundToInt ((float) from + (float) (to - from) * slide); };
        foldOpenTop = openTop;
        foldFoldedTop = foldedTop;
        // (While the block slides, a picture of it moves over the oscillators, which already have their folded room,
        // and the cards wait folded: each frame draws one image and lays nothing out.)
        const auto sliding = foldPicture.isVisible();
        oscView.setBounds (getLocalBounds().withHeight (juce::jmax (0, sliding ? foldedTop - vGap : lerp (openTop, foldedTop - vGap))));
        oscBar.setBounds (getWidth() - sideMargin + 1, 4, sideMargin - 2, juce::jmax (0, oscView.getHeight() - 8));
        syncOscBar();

        // (Folded, the cards are laid out under the page's foot: clipped, out of reach, but every show / hide rule
        // inside them keeps working, so they come back exactly as they were.)
        const auto bandsTop = sliding || foldShown >= 1.0f ? getHeight() + 40 : lerp (openTop, getHeight() + 8);
        layoutBands ({ area.getX(), bandsTop, area.getWidth(), bandsHeight });
        placeFoldParts();
        if (tuningPopover.isVisible())
            tuningPopover.setBounds (tuningBounds());

        // The cards' rectangles, for the layout tests' margin scan (x, y, width, height; name).
        juce::String cards;
        const auto note = [&cards] (const char* name, juce::Rectangle<int> r) { cards << name << "," << r.getX() << "," << r.getY() << "," << r.getWidth() << "," << r.getHeight() << ";"; };
        note ("FILTER", filterBounds);
        note ("STRINGS", stringsBounds);
        note ("ENVELOPE", envelopeCard.getBounds());
        note ("LFO", lfoCard.getBounds());
        note ("BODY", bodyBounds);
        note ("SUB", subBounds);
        note ("NOISE", noiseBounds);
        getProperties().set ("playCards", cards);
        getProperties().set ("bandsFolded", bandsFolded);
    }

void PlayPage::showFilter (int index)
{
    index = juce::jlimit (0, 2, index);
    filterTabs.setSelected (index, false);
    filterTabs.setColour (filterCardColour());
    refreshFilterParts();
    resized();
    repaint();
}

void PlayPage::showStrings (int index)
{
    stringsTabs.setSelected (juce::jlimit (0, 1, index), false);
    const auto strings = stringsTabs.getSelected() == 0;
    for (auto* part : std::initializer_list<juce::Component*> { stringsOn.get(), stringsManual.get(), &tuneButton })
        part->setVisible (strings);
    for (auto& knob : stringsKnobs)
        knob->setVisible (strings);
    for (auto& knob : keysKnobs)
        knob->setVisible (! strings);
    if (! strings)
        showTuning (false);
    stringsPicture->setKeys (! strings);
    repaint();
}

void PlayPage::showBody (int index)
{
    bodyTab.setSelected (index == 0 ? 0 : -1, false);
    boardTab.setSelected (index == 1 ? 0 : -1, false);
    bodyType->setVisible (index == 0);
    bodyCoupling->setVisible (index == 0);
    for (auto& knob : bodyKnobs)
        knob->setVisible (index == 0);
    boardModel->setVisible (index == 1);
    boardResponse->setVisible (index == 1);
    bodyPicture->setVisible (index == 0);
    for (auto& knob : boardKnobs)
        knob->setVisible (index == 1);
}

bool PlayPage::closeTuning ()
{
    if (! tuningPopover.isVisible() || tuningGrow.isClosing())
        return false;
    showTuning (false);
    return true;
}

void PlayPage::placeFoldParts ()
{
    const auto area = getLocalBounds().reduced (sideMargin, 0);
    const auto slide = IlanaAnim::easeInOutCubic (foldShown);
    const auto blockTop = juce::roundToInt ((float) foldOpenTop + (float) (getHeight() + 8 - foldOpenTop) * slide);
    // (The tab rides the block's top edge, in the middle, a few px low: half over the oscillators, half over the
    // block, ilana's mock C2 2026-11-05.)
    foldTab.setBounds (juce::Rectangle<int> (BandsFoldRail::tabWidth, BandsFoldRail::tabHeight).withCentre ({ area.getCentreX(), blockTop + tabDrop }));
    foldTab.setVisible (foldShown < 1.0f);
    foldTab.setAlpha (1.0f - slide);
    foldBar.setBounds (area.getX(), foldFoldedTop, area.getWidth(), foldedRailHeight);
    foldBar.setVisible (foldShown > 0.0f);
    foldBar.setAlpha (slide);
    if (foldPicture.isVisible())
        foldPicture.setBounds (0, blockTop, getWidth(), foldPicture.height);
    for (auto* control : { static_cast<juce::Component*> (&foldPicture), static_cast<juce::Component*> (&foldBar), static_cast<juce::Component*> (&foldTab) })
        if (control->isVisible())
            control->toFront (false);
}

void PlayPage::pictureFoldBlock ()
{
    const auto was = foldShown;
    foldShown = 0.0f;
    foldPicture.setVisible (false);
    resized();
    foldTab.setVisible (false);
    const juce::Rectangle<int> block (0, foldOpenTop, getWidth(), juce::jmax (1, getHeight() - foldOpenTop));
    foldPicture.image = createComponentSnapshot (block, true, juce::Component::getApproximateScaleFactorForComponent (this));
    foldPicture.height = block.getHeight();
    foldShown = was;
    foldPicture.setVisible (foldPicture.image.isValid());
    resized();
}

void PlayPage::setBandsFolded (bool shouldFold, bool notify)
{
    if (shouldFold == bandsFolded)
        return;
    bandsFolded = shouldFold;
    if (bandsFolded)
        showTuning (false);
    if (IlanaAnim::fullMotion() && isShowing())
    {
        if (! foldSlide.isTimerRunning())
            pictureFoldBlock();
        foldSlide.startTimerHz (60);
    }
    else
    {
        foldSlide.stopTimer();
        foldPicture.setVisible (false);
        foldPicture.image = {};
        foldShown = bandsFolded ? 1.0f : 0.0f;
        resized();
    }
    repaint();
    if (notify && onBandsFoldChanged)
        onBandsFoldChanged (bandsFolded);
}

void PlayPage::timerCallback ()
{
    if (! isVisible())
        return;

    wakeDots();
    operatorFilterOff = operatorVoiceFilterOff (processorRef);
    filterDisplay.setVoiceOff (operatorFilterOff);
    effectRules.apply();
    updateNoiseSilent();
    if (const auto switches = switchesSignature(); switches != lastSwitches)
    {
        lastSwitches = switches;
        filterTabs.repaint();
        repaint();
    }
    // A type or the routing changed: the filter card's knobs follow (MORPH, BALANCE, the slope).
    const auto signature = readInt ("f1_type") * 7 + readInt ("f2_type") * 131 + readInt ("filters_parallel") * 30011;
    if (signature != filterSignature)
    {
        filterSignature = signature;
        refreshFilterParts();
        resized();
    }
    const auto f2Open = FilterDisplay::isPassThrough (processorRef, 1, operatorFilterOff);
    if (f2Switch.getToggleState() == f2Open)
        f2Switch.setToggleState (! f2Open, juce::dontSendNotification);
    tuneButton.setEnabled (readInt ("sym_manual") != 0);
    if (readInt ("sym_manual") == 0 && tuningPopover.isVisible())
        showTuning (false);
    if (readInt ("sym_on") != stringsSignature)
    {
        stringsSignature = readInt ("sym_on");
        repaint (tuningGroup);
    }
}

void PlayPage::refreshFilterParts ()
{
    const auto shown = filterTabs.getSelected();
    const auto west = shown == 2;
    filterDisplay.setVisible (! west);
    routing->setVisible (! west);
    westDisplay->setVisible (west);
    for (auto* part : std::initializer_list<juce::Component*> { westOn.get(), westMode.get(), westPosition.get(), westSource.get() })
        part->setVisible (west);
    for (auto& knob : westKnobs)
        knob->setVisible (west);
    for (int f = 0; f < 2; ++f)
    {
        auto& card = filters[(size_t) f];
        const auto on = f == shown;
        card.type->setVisible (on);
        card.slope->setVisible (on && filterHasSlope (f) && ! FilterType::usesMorph (readInt (f == 0 ? "f1_type" : "f2_type")));
        // (Slot 5 holds SLOPE on a classic type, MORPH on one that morphs.)
        for (size_t k = 0; k < card.knobs.size(); ++k)
            card.knobs[k]->setVisible (on && (k < 4 || FilterType::usesMorph (readInt (f == 0 ? "f1_type" : "f2_type"))));
    }
    if (! west)
        balance->setColour (filterColour (shown));
    balance->setVisible (! west && readInt ("filters_parallel") != 0);
    f2Switch.setVisible (shown == 1);
}

void PlayPage::toggleFilter2 ()
{
    // OFF switches Filter 2 off (f2_on), so it passes the signal whatever its
    // type; it used to push CUTOFF to the top, which muted a High Pass. ON
    // switches it back on, and a Low Pass left wide open (every new patch's
    // Filter 2) gets its CUTOFF back, as before.
    auto* onParameter = processorRef.apvts.getParameter ("f2_on");
    auto* cutoff = processorRef.apvts.getParameter ("f2_cutoff");
    if (onParameter == nullptr || cutoff == nullptr)
        return;

    const auto set = [] (juce::RangedAudioParameter* parameter, float value)
    {
        parameter->beginChangeGesture();
        HandEdit::set (*parameter, parameter->convertTo0to1 (value));
        parameter->endChangeGesture();
    };
    const auto shownOn = ! FilterDisplay::isPassThrough (processorRef, 1, operatorFilterOff);
    processorRef.performEdit (shownOn ? "Filter 2 off" : "Filter 2 on", [&]
    {
        if (shownOn)
        {
            set (onParameter, 0.0f);
            return;
        }
        set (onParameter, 1.0f);
        if (FilterDisplay::isPassThrough (processorRef, 1, operatorFilterOff))
            set (cutoff, juce::jmin (rememberedCutoff, 19000.0f));
    });
}

void PlayPage::syncOscBar ()
{
    auto* page = oscView.getViewedComponent();
    if (page == nullptr)
        return;
    oscBar.setRangeLimits (0.0, (double) page->getHeight());
    oscBar.setCurrentRange ((double) oscView.getViewPositionY(), (double) oscView.getHeight());
    oscBar.setVisible (page->getHeight() > oscView.getHeight() + 1);

    // The fades at the oscillator area's edges follow the scroll (UI review 29, B3).
    const auto fadeAbove = oscView.getViewPositionY() > 0;
    const auto fadeBelow = oscView.getViewPositionY() + oscView.getHeight() < page->getHeight() - 1;
    if (fadeAbove != oscFadeAbove || fadeBelow != oscFadeBelow)
    {
        oscFadeAbove = fadeAbove;
        oscFadeBelow = fadeBelow;
        repaint (oscView.getBounds());
    }
}

void PlayPage::paintOverChildren (juce::Graphics& g)
{
    if (foldPicture.isVisible() || oscView.getHeight() <= 0)
        return;
    constexpr float fade = 22.0f;
    const auto view = oscView.getBounds().toFloat();
    // (The fold tab and the scroll bar stay on top of the fade.)
    if (foldTab.isVisible())
        g.excludeClipRegion (foldTab.getBounds());
    if (oscBar.isVisible())
        g.excludeClipRegion (oscBar.getBounds());
    if (oscFadeBelow)
    {
        const auto band = view.withTop (view.getBottom() - fade);
        g.setGradientFill (juce::ColourGradient (IlanaTheme::Ui::bg.withAlpha (0.0f), 0.0f, band.getY(),
                                                 IlanaTheme::Ui::bg, 0.0f, band.getBottom(), false));
        g.fillRect (band);
    }
    if (oscFadeAbove)
    {
        const auto band = view.withHeight (fade);
        g.setGradientFill (juce::ColourGradient (IlanaTheme::Ui::bg, 0.0f, band.getY(),
                                                 IlanaTheme::Ui::bg.withAlpha (0.0f), 0.0f, band.getBottom(), false));
        g.fillRect (band);
    }
}

void PlayPage::scrollBarMoved (juce::ScrollBar*, double newStart)
{
    // (syncOscBar's own update comes back here a moment later: that one is where the view already is, and
    // jumping to it would stop a wheel glide after its first step, UI review 28.)
    if (juce::roundToInt (newStart) != oscView.getViewPositionY())
        oscView.jumpTo (juce::roundToInt (newStart));
}

int PlayPage::readInt (const juce::String& id) const
{
    const auto* value = processorRef.apvts.getRawParameterValue (id);
    return value != nullptr ? (int) value->load() : 0;
}

// NOISE on at level 0 mixes nothing in: its switch draws in the dim "on but silent" state (display only; audit 26).
void PlayPage::updateNoiseSilent ()
{
    if (auto& properties = noiseOn->getButton().getProperties(); (bool) properties.getWithDefault ("silentOn", false) == noiseAudible())
    {
        properties.set ("silentOn", ! noiseAudible());
        noiseOn->getButton().repaint();
    }
}

bool PlayPage::noiseAudible () const
{
    const auto* level = processorRef.apvts.getRawParameterValue ("noise_level");
    return level != nullptr && level->load() > 0.0f;
}

int PlayPage::switchesSignature () const
{
    return readInt ("sym_on") + 2 * readInt ("west_on") + 4 * readInt ("res_on") + 8 * readInt ("sb_on")
           + 16 * readInt ("subosc_on") + 32 * readInt ("noise_on") + 64 * (noiseAudible() ? 1 : 0);
}

bool PlayPage::dotTarget (size_t index) const
{
    switch (index)
    {
        case 0: return ! westShown() || readInt ("west_on") != 0;
        case 1: return stringsTabs.getSelected() != 0 || readInt ("sym_on") != 0;
        case 2: return readInt ("west_on") != 0;
        case 3: return readInt (boardTab.getSelected() == 0 ? "sb_on" : "res_on") != 0;
        case 4: return readInt ("subosc_on") != 0;
        case 5: return readInt ("noise_on") != 0 && noiseAudible();
        default: return true;
    }
}

juce::Rectangle<int> PlayPage::dotArea (size_t index) const
{
    const std::array<juce::Rectangle<int>, 6> cards { filterBounds, stringsBounds, westBounds, bodyBounds, subBounds, noiseBounds };
    const auto& card = cards[index];
    return juce::Rectangle<int> (28, 28).withCentre ({ card.getX() + 14, card.getY() + headerHeight / 2 });
}

void PlayPage::wakeDots ()
{
    auto changed = false;
    for (size_t i = 0; i < dots.size(); ++i)
        changed = changed || dots[i].lit < 0.0f || dotTarget (i) != dots[i].target;

    if (changed || (IlanaAnim::fullMotion() && processorRef.getActiveVoiceCount() > 0))
        if (! dotClock.isTimerRunning())
            dotClock.startTimerHz (60);
}

void PlayPage::tickDots ()
{
    const auto seconds = dotClock.frameSeconds();
    const auto full = IlanaAnim::fullMotion() && IlanaAnim::showing (*this);
    const auto level = full && processorRef.getActiveVoiceCount() > 0 ? juce::jlimit (0.0f, 1.0f, processorRef.getOutputPeak() * 1.5f) : 0.0f;
    auto busy = level > 0.0f;

    for (size_t i = 0; i < dots.size(); ++i)
    {
        auto& dot = dots[i];
        const auto target = dotTarget (i);
        const auto before = dot;

        if (dot.lit < 0.0f || ! full)
        {
            dot.lit = target ? 1.0f : 0.0f;
            dot.glow = 0.0f;
        }
        else
        {
            if (target && ! dot.target)
                dot.glow = 1.0f;
            dot.lit += ((target ? 1.0f : 0.0f) - dot.lit) * (1.0f - std::exp (-seconds / 0.05f)); // ~180 ms to settle
            dot.glow *= std::exp (-seconds / 0.18f);
            if (dot.glow < 0.01f)
                dot.glow = 0.0f;
        }

        dot.target = target;
        const auto breathTarget = target ? level : 0.0f;
        dot.breath += (breathTarget - dot.breath) * (1.0f - std::exp (-seconds / (breathTarget > dot.breath ? 0.03f : 0.25f)));
        if (dot.breath < 0.01f && breathTarget == 0.0f)
            dot.breath = 0.0f;

        const auto moving = std::abs (dot.lit - (target ? 1.0f : 0.0f)) > 0.004f || dot.glow > 0.0f || dot.breath > 0.0f;
        if (! moving)
            dot.lit = target ? 1.0f : 0.0f;
        busy = busy || moving;

        if (std::abs (dot.lit - before.lit) > 0.002f || std::abs (dot.glow - before.glow) > 0.002f || std::abs (dot.breath - before.breath) > 0.004f)
            repaint (dotArea (i));
    }

    if (! busy)
        dotClock.stopTimer();
}

void PlayPage::paintCardWithHeader (juce::Graphics& g, juce::Rectangle<int> card, const juce::String& title, juce::Colour tint, const HeaderDot& dot) const
{
    if (card.isEmpty())
        return;

    IlanaTheme::paintCard (g, card.toFloat(), 10.0f, tint);
    g.setColour (IlanaTheme::Ui::line.withAlpha (0.6f));
    g.fillRect (juce::Rectangle<int> (card.getX() + 1, card.getY() + headerHeight - 1, card.getWidth() - 2, 1));
    const auto centre = card.getY() + headerHeight / 2;
    const auto lit = dot.lit < 0.0f ? 1.0f : dot.lit;
    const auto dotCentre = juce::Point<float> ((float) card.getX() + 14.0f, (float) centre);
    const auto colour = tint.withMultipliedSaturation (0.6f).withMultipliedBrightness (0.5f).interpolatedWith (tint, lit);
    // (paintTag's dot, its halo bigger and brighter while it glows or breathes.)
    const auto swell = juce::jmax (dot.glow, dot.breath * 0.8f);
    g.setColour (colour.withAlpha (0.2f + 0.3f * swell));
    g.fillEllipse (juce::Rectangle<float> (14.0f + 8.0f * swell, 14.0f + 8.0f * swell).withCentre (dotCentre));
    g.setColour (colour.interpolatedWith (juce::Colours::white, 0.35f * dot.glow));
    g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (dotCentre));
    if (title.isEmpty())
        return;
    g.setColour (IlanaTheme::Ui::text);
    g.setFont (IlanaTheme::font (13.0f, true));
    IlanaTheme::drawFitted (g, title, juce::Rectangle<int> (card.getX() + Space::titleInsetX, centre - 9, titleWidth (title), 18), juce::Justification::centredLeft, 1);
}

int PlayPage::titleWidth (const juce::String& title)
{
    return juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (13.0f, true)), title) + 4;
}

void PlayPage::placeKnobRow (juce::Rectangle<int> area, const std::vector<KnobControl*>& row, int pitch, int extraBelow, int x)
{
    const auto width = (int) row.size() * pitch;
    if (x < 0)
        x = area.getX() + (area.getWidth() - width) / 2;
    for (auto* knob : row)
    {
        knob->setBounds (KnobControl::packedBoundsFor ({ x, area.getY() + (area.getHeight() - (int) dialSize - 10 - extraBelow) / 2, pitch, (int) dialSize + 10 + extraBelow }));
        x += pitch;
    }
}

std::vector<KnobControl*> PlayPage::pointers (const std::vector<std::unique_ptr<KnobControl>>& knobs)
{
    std::vector<KnobControl*> row;
    for (auto& knob : knobs)
        row.push_back (knob.get());
    return row;
}

juce::Rectangle<int> PlayPage::switchIn (juce::Rectangle<int> card)
{
    return juce::Rectangle<int> (30, 17).withCentre ({ card.getRight() - Space::s6 - 15, card.getY() + headerHeight / 2 }); // off-grid
}

int PlayPage::packedMenuWidth (const juce::String& prefix, const juce::StringArray& values)
{
    auto valueW = 0;
    for (const auto& value : values)
        valueW = juce::jmax (valueW, juce::GlyphArrangement::getStringWidthInt (IlanaTheme::font (IlanaLookAndFeel::packedMenuText), value) + Space::s2);
    const auto prefixW = prefix.isEmpty() ? 0 : juce::GlyphArrangement::getStringWidthInt (IlanaTheme::font (IlanaLookAndFeel::packedNameText, true).withKerningFactor (0.09f), prefix) + 5; // off-grid
    return 5 + prefixW + valueW + 15; // off-grid
}

void PlayPage::layoutBands (juce::Rectangle<int> bands)
{
    const auto total = bands.getWidth() - 2 * hGap; // off-grid
    const auto leftW = juce::roundToInt ((float) total * 124.0f / 1034.0f);
    const auto rightW = juce::roundToInt ((float) total * 310.0f / 1034.0f);
    const auto middleW = total - leftW - rightW;
    const auto rowH = (bands.getHeight() - vGap) / 2;
    const auto row1 = bands.withHeight (rowH);
    const auto row2 = bands.withTrimmedTop (rowH + vGap).withHeight (rowH);
    const auto x1 = bands.getX() + leftW + hGap, x2 = x1 + middleW + hGap;

    subBounds = row1.withWidth (leftW);
    noiseBounds = row2.withWidth (leftW);
    filterBounds = row1.withX (x1).withWidth (middleW);
    stringsBounds = row1.withX (x2).withWidth (rightW);
    bodyBounds = row2.withX (x2).withWidth (rightW);
    westBounds = {};
    const auto envW = juce::roundToInt ((float) (middleW - hGap) * 324.0f / 595.0f);
    envelopeCard.setBounds (row2.withX (x1).withWidth (envW));
    lfoCard.setBounds (row2.withX (x1 + envW + hGap).withWidth (middleW - envW - hGap));

    layoutFilterCard();
    layoutStringsCard();
    layoutBodyCard();
    layoutSubNoise();
}

void PlayPage::layoutFilterCard ()
{
        const auto card = filterBounds;
        const auto centre = card.getY() + headerHeight / 2;
        auto x = card.getX() + Space::titleInsetX + titleWidth ("FILTER") + Space::s4;
        filterTabs.setBounds ({ x, centre - Space::headerControlHeight / 2, filterTabs.idealWidth(), Space::headerControlHeight });
        x += filterTabs.getWidth() + Space::s6;
        const auto headerX = x;
        auto body = card.withTrimmedTop (headerHeight).reduced (0, 3); // off-grid

        // F1 / F2. Header: TYPE, SERIAL / PARALLEL, BALANCE while parallel, Filter 2's switch.
        for (auto& parts : filters)
            parts.type->setBounds ({ x, centre - Space::headerControlHeight / 2, 84, Space::headerControlHeight });
        x += 84 + Space::s4;
        routing->setBounds ({ x, centre - Space::headerControlHeight / 2, 104, Space::headerControlHeight });
        x += 104 + Space::s6;
        f2Switch.setBounds (switchIn (card));
        balance->setBounds ({ x, centre - Space::headerControlHeight / 2, juce::jmax (40, f2Switch.getX() - Space::s6 - x), Space::headerControlHeight });

        // Body: the graph at the left, the knobs in two rows at the right like the ENVELOPE card's (ilana, 2026-10-29:
        // "arranged in two rows like amp"): CUTOFF RESO DRIVE over KEY TRACK and a fifth slot (SLOPE on a classic
        // type, MORPH on one that morphs), centred under them.
        // (Cells a knob wide, the last one at the card's edge: its ring's ink then sits 6 px in, as the picture's does.)
        // (ilana, 2026-10-29: "f1/2 looks cramped vs west": three columns as wide as WEST's four, so the graph keeps one
        // width on every tab.)
        // (UI review 31, 8: the columns centred between the graph and the border, the dials' rings 4 px from either,
        // so DRIVE's modulation ring no longer ends on the border and the card's ink keeps even margins.)
        const auto knobsX = card.getRight() - Space::s4 - 2 * filterPitch - cell + (cell - (int) dialSize) / 2; // off-grid
        const auto graphRight = knobsX + (cell - (int) dialSize) / 2 - Space::s4;
        filterDisplay.setBounds (juce::Rectangle<int> (card.getX() + Space::s6, body.getY() + 1, graphRight - card.getX() - Space::s6, body.getHeight() - Space::s2));
        // (The rows at the body's top and bottom, as WEST's: ilana liked its spacing, F1 / F2's rows stood too close.)
        const auto filterRow1 = body.getY() + 1, filterRow2 = body.getBottom() - 1 - (int) dialSize - 10; // off-grid
        // (Audit 25: the second row stands on the first row's columns: KEY TRACK under CUTOFF, MORPH under RESO, and
        // SLOPE's two buttons span the RESO and DRIVE columns.)
        const auto filterCell = [&] (int slot)
        {
            // (A pitch wide, centred on the column, so KEY TRACK reads on one line under the same dial.)
            // (Its caption's ink stays a gap clear of the graph: the cell may sit a few px right of CUTOFF's centre.)
            const auto x = knobsX + (slot < 3 ? slot : slot - 3) * filterPitch - (slot < 3 ? 0 : (filterPitch - cell) / 2);
            if (slot < 3)
                return juce::Rectangle<int> (x, filterRow1, cell, (int) dialSize + 10); // off-grid
            // (Its right edge stays where it was, clear of SLOPE; only its left edge moves in off the graph.)
            const auto left = juce::jmax (x, graphRight + Space::s6 + KnobControl::packedPadX);
            return juce::Rectangle<int> (left, filterRow2, x + filterPitch - left, (int) dialSize + 10); // off-grid
        };
        for (size_t k = 0; k < filters[0].knobs.size(); ++k)
            for (auto& other : filters)
                other.knobs[k]->setBounds (KnobControl::packedBoundsFor (filterCell (juce::jmin (4, (int) k))));
        for (auto& other : filters)
        {
            // (SLOPE starts a gap after KEY TRACK's cell and ends at the DRIVE column's right edge.)
            const auto slopeLeft = juce::jmax (knobsX + filterPitch, filterCell (3).getRight() + 2 * KnobControl::packedPadX + Space::s4);
            other.slope->setBounds (KnobControl::packedBoundsFor (juce::Rectangle<int> (slopeLeft, filterRow2, knobsX + 2 * filterPitch + cell - slopeLeft, (int) dialSize + 10))); // off-grid
        }

        // WEST. Header: GATE, PLACE and STRIKE BY as wide as their words, its switch at the right; body: the fold's
        // curve, then seven knobs.
        westOn->setBounds (switchIn (card));
        x = headerX;
        // (+4: at 75 % the text floor makes the words a little wider than at the design size.)
        const auto modeW = packedMenuWidth ({}, { "Combo", "Low Pass", "VCA" }) + Space::s4;
        const auto placeW = packedMenuWidth ({}, { "After Filters", "As Filter 2" }) + Space::s4;
        westMode->setBounds ({ x, centre - Space::headerControlHeight / 2, modeW, Space::headerControlHeight });
        x += modeW + Space::s4;
        westPosition->setBounds ({ x, centre - Space::headerControlHeight / 2, placeW, Space::headerControlHeight });
        x += placeW + Space::s4;
        westSource->setBounds ({ x, centre - Space::headerControlHeight / 2, juce::jmin (packedMenuWidth ("STRIKE BY", { "Note", "LFO 16 B" }) + Space::s4, westOn->getX() - Space::s6 - x), Space::headerControlHeight });
        // Body: the fold's curve, then the seven knobs in two rows, FOLD SYMMETRY STAGES DECAY over RESO STRIKE OPEN
        // (centred under them), like the ENVELOPE card's grid.
        const auto westX = card.getRight() - 3 * westPitch - cell; // off-grid
        westDisplay->setBounds ({ card.getX() + Space::s6, body.getY() + 1, westX - gapToKnobs - card.getX() - Space::s6, body.getHeight() - Space::s2 });
        const auto westRow1 = body.getY() + 1, westRow2 = body.getBottom() - 1 - (int) dialSize - 10; // off-grid
        for (size_t i = 0; i < westKnobs.size(); ++i)
        {
            const auto x = i < 4 ? westX + (int) i * westPitch : westX + westPitch / 2 + (int) (i - 4) * westPitch; // off-grid
            westKnobs[i]->setBounds (KnobControl::packedBoundsFor ({ x, i < 4 ? westRow1 : westRow2, cell, (int) dialSize + 10 })); // off-grid
        }
    }

void PlayPage::layoutStringsCard ()
{
    const auto card = stringsBounds;
    const auto centre = card.getY() + headerHeight / 2;
    stringsTabs.setBounds ({ card.getX() + 22, centre - Space::headerControlHeight / 2, stringsTabs.idealWidth(), Space::headerControlHeight }); // off-grid
    stringsOn->setBounds (switchIn (card));
    const auto notesW = 58, manualW = 84;
    tuneButton.setBounds ({ stringsOn->getX() - Space::s8 - notesW, centre - Space::headerControlHeight / 2, notesW, Space::headerControlHeight });
    stringsManual->setBounds ({ tuneButton.getX() - Space::s4 - manualW, centre - Space::headerControlHeight / 2, manualW, Space::headerControlHeight });
    // (No room for a TUNING word beside the tabs: the pills' tooltips name it.)
    tuningGroup = {};

    const auto body = card.withTrimmedTop (headerHeight).reduced (0, 3); // off-grid
    const auto pictureRight = card.getRight() - rightColumnWidth;
    stringsPicture->setBounds ({ card.getX() + Space::s6, body.getY() + 1, pictureRight - card.getX() - Space::s6, body.getHeight() - Space::s2 });
    placeBigRow (stringsKnobs, pictureRight, card.getRight(), body);

    const auto knobH = (int) dialSize + 10; // off-grid
    const auto left = centredColumnsX (pictureRight, card.getRight(), 3, stringsPitch);
    const auto column = [left] (float i) { return left + juce::roundToInt (i * (float) stringsPitch); };
    const auto place = [knobH] (KnobControl& knob, int x, int y) { knob.setBounds (KnobControl::packedBoundsFor ({ x, y, cell, knobH })); };
    const auto row1 = body.getY() + 1, row2 = body.getBottom() - 1 - knobH;
    place (*keysKnobs[0], column (0.5f), row1);
    place (*keysKnobs[1], column (1.5f), row1);
    for (size_t i = 2; i < keysKnobs.size(); ++i)
        place (*keysKnobs[i], column ((float) i - 2.0f), row2);
    // (NOISE centred between the knob names and the lower row.)
    const auto groupW = 2 * stringsPitch + cell;
    noiseGroup = juce::Rectangle<int> (left, row1 + knobH + (row2 - (row1 + knobH) - 10) / 2, groupW, 10).reduced (3, 0); // off-grid
}

void PlayPage::placeBigRow (std::vector<std::unique_ptr<KnobControl>>& knobs, int fromX, int toX, juce::Rectangle<int> body)
{
    const auto bigCell = bigPitch, knobH = bigDial + 10; // (cells side by side, the dial centred in each) (off-grid)
    const auto first = (fromX + toX) / 2 - ((int) knobs.size() - 1) * bigPitch / 2 - bigCell / 2;
    const auto y = body.getCentreY() - (knobH - KnobControl::packedPadTop) / 2;
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        knobs[i]->setPackedDial ((float) bigDial);
        knobs[i]->setBounds (KnobControl::packedBoundsFor ({ first + (int) i * bigPitch, y, bigCell, knobH }));
    }
}

int PlayPage::centredColumnsX (int fromX, int toX, int count, int pitch)
{
    return (fromX + toX) / 2 - ((count - 1) * pitch + cell) / 2;
}

void PlayPage::layoutBodyCard ()
{
    const auto card = bodyBounds;
    const auto centre = card.getY() + headerHeight / 2;
    auto x = card.getX() + 22; // off-grid
    bodyTab.setBounds ({ x, centre - Space::headerControlHeight / 2, bodyTab.idealWidth(), Space::headerControlHeight });
    x += bodyTab.getWidth() + Space::s4;
    bodyOn->setBounds ({ x, centre - Space::headerControlHeight / 2, 28, Space::headerControlHeight });
    x += 28 + Space::s6;
    boardTab.setBounds ({ x, centre - Space::headerControlHeight / 2, boardTab.idealWidth(), Space::headerControlHeight });
    x += boardTab.getWidth() + Space::s4;
    boardOn->setBounds ({ x, centre - Space::headerControlHeight / 2, 28, Space::headerControlHeight });
    x += 28 + Space::s4;

    const auto right = card.getRight() - Space::s4;
    const auto couplingW = juce::jmin (couplingMenuWidth(), right - x);
    bodyCoupling->setBounds ({ right - couplingW, centre - Space::headerControlHeight / 2, couplingW, Space::headerControlHeight });
    // (+10: at 75 % the text floor makes the words wider than at the design size.)
    const auto typeW = packedMenuWidth ({}, { "Classic", "Bar", "Plate", "Bell", "Shell", "Guitar" }) + 10; // off-grid
    bodyType->setBounds ({ juce::jmax (x, bodyCoupling->getX() - 3 - typeW), centre - Space::headerControlHeight / 2, juce::jmin (typeW, bodyCoupling->getX() - 3 - x), Space::headerControlHeight }); // off-grid
    const auto modelW = juce::jmin (packedMenuWidth ("MODEL", { "Classic", "Dense" }) + Space::s4, right - x);
    boardModel->setBounds ({ right - modelW, centre - Space::headerControlHeight / 2, modelW, Space::headerControlHeight });

    const auto top = card.getY() + headerHeight;
    const auto body = card.withTrimmedTop (headerHeight).reduced (0, 3); // off-grid
    // BODY: the knobs at the foot, their names 3 px above the card's edge; the response fills the rest.
    const auto rowY = card.getBottom() - 3 - (int) dialSize - 10; // off-grid
    const auto first = centredColumnsX (card.getX(), card.getRight(), (int) bodyKnobs.size(), bodyPitch);
    // (AMOUNT DECAY, then MATERIAL SIZE COUPLE OFFSET KEY TRACK, the old two rows' reading order.)
    const std::array<size_t, 7> order { 0, 1, 3, 4, 2, 5, 6 };
    for (size_t i = 0; i < order.size(); ++i)
        bodyKnobs[order[i]]->setBounds (KnobControl::packedBoundsFor ({ first + (int) i * bodyPitch, rowY, cell, (int) dialSize + 10 })); // off-grid
    bodyPicture->setBounds ({ card.getX() + Space::s6, top + Space::s4, card.getWidth() - Space::s12, rowY - KnobControl::packedPadTop - 3 - (top + Space::s4) }); // off-grid

    // BOARD
    const auto pictureRight = card.getRight() - rightColumnWidth;
    boardResponse->setBounds ({ card.getX() + Space::s6, top + Space::s4, pictureRight - card.getX() - Space::s6, card.getBottom() - Space::s4 - top - Space::s4 });
    placeBigRow (boardKnobs, pictureRight, card.getRight(), body);
}

int PlayPage::couplingMenuWidth () const
{
    juce::StringArray values;
    const auto& box = bodyCoupling->getComboBox();
    for (int i = 0; i < box.getNumItems(); ++i)
        values.add (box.getItemText (i));
    return packedMenuWidth ({}, values) + Space::s4;
}

void PlayPage::layoutSubNoise ()
{
    for (const auto isNoise : { false, true })
    {
        const auto card = isNoise ? noiseBounds : subBounds;
        (isNoise ? noiseOn : subOn)->setBounds (switchIn (card));
        const auto top = card.getY() + headerHeight + 5; // off-grid
        const auto inner = card.reduced (5, 0); // off-grid
        if (isNoise)
        {
            noiseType->setBounds ({ inner.getX(), top, inner.getWidth(), Space::headerControlHeight });
        }
        else
        {
            subShape->setBounds ({ inner.getX(), top, inner.getWidth() - 46, Space::headerControlHeight }); // off-grid
            subOctave->setBounds ({ inner.getRight() - 42, top, 42, Space::headerControlHeight }); // off-grid
        }
        const auto graphTop = top + Space::headerControlHeight + Space::s4;
        const auto graph = juce::Rectangle<int> (inner.getX(), graphTop, 44, card.getBottom() - Space::s4 - graphTop);
        (isNoise ? static_cast<juce::Component*> (noiseBand.get()) : subWave.get())->setBounds (graph);
        const auto knobArea = juce::Rectangle<int> (graph.getRight(), graphTop, inner.getRight() - graph.getRight(), graph.getHeight());
        placeKnobRow (knobArea, isNoise ? std::vector<KnobControl*> { noiseLevel.get(), noiseColour.get() }
                                        : std::vector<KnobControl*> { subLevel.get(), subColourKnob.get() }, cell);
    }
}

juce::Rectangle<int> PlayPage::tuningBounds () const
{
    const auto width = TuningPopover::widthFor (6), height = TuningPopover::height;
    const auto left = juce::jlimit (sideMargin, getWidth() - sideMargin - width, stringsBounds.getCentreX() - width / 2);
    return { left, stringsBounds.getY() - height - 4, width, height };
}

void PlayPage::showTuning (bool show)
{
    show = show && readInt ("sym_manual") != 0;
    if (show == (tuningPopover.isVisible() && ! tuningGrow.isClosing()))
        return;
    if (show)
    {
        tuningPopover.setBounds (tuningBounds());
        tuningPopover.setVisible (true);
        tuningPopover.toFront (false);
        tuningGrow.open (getLocalPoint (&tuneButton, tuneButton.getLocalBounds().getCentre()).toFloat());
    }
    else
    {
        tuningGrow.close ([safe = juce::Component::SafePointer<juce::Component> (&tuningPopover)]
                          {
                              if (safe != nullptr)
                                  safe->setVisible (false);
                          });
    }
    tuneButton.setToggleState (show, juce::dontSendNotification);
}

void PlayPage::showFilterTypeMenu (juce::ComboBox& combo, const juce::String& id, int filterIndex)
{
    auto* parameter = processorRef.apvts.getParameter (id);

    if (parameter == nullptr)
        return;

    const auto current = juce::roundToInt (parameter->convertFrom0to1 (parameter->getValue()));
    const auto names = FilterTypeGrid::shortNames();
    juce::PopupMenu menu;

    for (int page = 0; page < FilterTypeGrid::getNumPages(); ++page)
    {
        juce::PopupMenu pageMenu;
        auto holdsCurrent = false;

        for (const auto& family : FilterTypeGrid::getFamilies (page))
        {
            pageMenu.addSectionHeader (family.first);

            for (const auto type : family.second)
            {
                pageMenu.addItem (type + 1, names[type], true, type == current);
                holdsCurrent = holdsCurrent || type == current;
            }
        }

        menu.addSubMenu (FilterTypeGrid::getPageName (page), pageMenu, true, nullptr, holdsCurrent);
    }

    juce::Component::SafePointer<PlayPage> safe (this);
    menu.showMenuAsync (IlanaTheme::menuOptions (&combo),
                        [safe, parameter, filterIndex] (int result)
                        {
                            if (safe == nullptr || result <= 0)
                                return;

                            safe->processorRef.performEdit ("Filter " + juce::String (filterIndex + 1) + " type", [parameter, result]
                            {
                                parameter->beginChangeGesture();
                                HandEdit::set (*parameter, parameter->convertTo0to1 ((float) (result - 1)));
                                parameter->endChangeGesture();
                            });
                        });
}

bool PlayPage::filterHasSlope (int filterIndex) const
{
    const auto type = juce::jlimit (0, FilterType::Count - 1, readInt (filterIndex == 0 ? "f1_type" : "f2_type"));
    return type != FilterType::CombPlus && type != FilterType::CombMinus && type != FilterType::Formant
           && FilterType::usesSlope (type);
}
