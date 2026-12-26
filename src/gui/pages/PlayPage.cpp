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
    if (glyph == juce::String::fromUTF8 ("\xc3\x97")) // (a panel's close: a plain cross)
    {
        const auto c = bounds.getCentre();
        g.setColour (hovered || down || hasKeyboardFocus (false) ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.drawLine (c.x - 3.5f, c.y - 3.5f, c.x + 3.5f, c.y + 3.5f, 1.6f);
        g.drawLine (c.x - 3.5f, c.y + 3.5f, c.x + 3.5f, c.y - 3.5f, 1.6f);
        return;
    }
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

// (PLAY's pills since 2026-12-23: the chosen one filled, the others just their names.)
static juce::Font pillFont() { return juce::Font (IlanaTheme::font (14.5f, true)); }

int ViewPills::wordWidth (const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidthInt (pillFont(), text) + 2;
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
        const auto cell = cellBounds (option).toFloat();
        const auto on = option == selected;
        const auto hovered = isMouseOver() && cell.contains (mouse);
        if (on || hovered)
        {
            g.setColour (on ? colour : IlanaTheme::Ui::raised);
            g.fillRoundedRectangle (cell, 6.0f);
        }
        g.setColour (on ? IlanaTheme::Ui::header : hovered ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.setFont (on ? pillFont() : juce::Font (IlanaTheme::font (14.5f)));
        const auto marked = ! on && isMarked != nullptr && isMarked (option);
        g.drawText (labels[option], marked ? cell.withTrimmedLeft (8.0f) : cell, juce::Justification::centred);
        if (marked)
        {
            g.setColour (markColour != nullptr ? markColour (option) : colour);
            g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ cell.getX() + 6.0f, cell.getCentreY() }));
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
    const auto lit = hovered || down || getToggleState();
    if (plain)
    {
        g.setColour (lit || chevron ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (plainSize));
        IlanaTheme::drawFitted (g, getButtonText(), getLocalBounds().withTrimmedRight (chevron ? Space::s12 : 0), juce::Justification::centred, 1);
        if (chevron)
        {
            const auto x = (float) getWidth() - 7.0f, y = (float) getHeight() * 0.5f;
            juce::Path mark;
            mark.startNewSubPath (x - 2.75f, y - 1.4f);
            mark.lineTo (x, y + 1.4f);
            mark.lineTo (x + 2.75f, y - 1.4f);
            g.setColour (lit ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
            g.strokePath (mark, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        return;
    }
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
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
    edit.setPlain (true);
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

void SourceCarouselCard::mouseDown (const juce::MouseEvent& event)
{
    if (! event.mods.isPopupMenu() || sources.empty())
        return;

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
    MenuLook::addTitle (menu, sourceTabName (source, processorRef), sourceTabColour (source));
    const auto lfo = Mod::lfoIndexFor ((Mod::Source) source);
    const auto env = SourceEditor::envelopeOf (source);
    juce::Component::SafePointer<SourceCarouselCard> safeThis (this);
    const auto changed = [safeThis] { if (safeThis != nullptr) safeThis->buildBody(); };

    if (kind == Kind::lfo && lfo >= 0)
        ModuleMenu::addItems (menu, processorRef, ModuleMenu::Kind::Lfo, lfo, changed);
    else if (kind == Kind::envelope && env >= 0)
        ModuleMenu::addItems (menu, processorRef, ModuleMenu::Kind::Envelope, env, changed);

    if (const auto key = SectionColours::keyForSource (source); key >= 0)
    {
        menu.addSeparator();
        menu.addItem ("Colour...", [safeThis, key, source]
        {
            if (safeThis != nullptr)
                SectionColourPicker::show (safeThis->processorRef, key, ModNames::source (source, &safeThis->processorRef), *safeThis, { 4, 0, 60, headerHeight });
        });
    }

    return menu;
}

void SourceCarouselCard::showModuleMenu (int source)
{
    MenuLook::show (buildModuleMenu (source), IlanaTheme::menuOptions (this).withMousePosition());
}

void SourceCarouselCard::mouseUp (const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
        return;

    // The "Assign" / "Cutoff +2" words do what they say (audit 8): empty, it arms this LFO for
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
        return sources.empty() || source == sources.front() ? name : name.fromLastOccurrenceOf (" ", false, false); // (LFO 1, 2, 3)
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
    MenuLook::show (menu, IlanaTheme::menuOptions (&add), [safeThis] (int result)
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
        auto text = armed ? juce::String ("Click a knob")
                  : slots.empty() ? juce::String ("Assign")
                  : slots.size() > 1 ? juce::String ((int) slots.size()) + " targets"
                                  : destinationShortName (processorRef.readModSlot (slots.front()).destination);
        if (text != chipText)
        {
            chipText = text;
            layoutBody();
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
    const auto dress = [] (KnobControl& knob)
    {
        knob.setPackedNameSize (12.6f);
        knob.setPackedValueSize (15.2f);
        knob.setCalmName (3);
        knob.setPackedNameWrap (false);
    };
    const auto dial = [&] (const juce::String& id, const juce::String& label)
    {
        auto knob = std::make_unique<KnobControl> (state, id, label, colour, false);
        knob->setPackedDial (dialSize);
        knob->setPackedValueRoom (12);
        dress (*knob);
        addAndMakeVisible (*knob);
        knobs.push_back (std::move (knob));
    };

    if (kind == Kind::envelope)
    {
        const auto env = SourceEditor::envelopeOf (selected);
        const auto prefix = SourceEditor::envelopePrefix (juce::jmax (0, env));
        auto display = std::make_unique<EnvelopeDisplay> (processorRef, prefix, colour, false);
        display->setSlim (true);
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
        dress (rate->getRateKnob());
        dress (rate->getDivisionKnob());
        rate->setShown (true);
        dial (prefix + "_smooth", "SMOOTH");
        dial (prefix + "_phase", "START");
        for (const auto& [suffix, label] : { std::pair<const char*, const char*> { "_sync", "Sync" }, { "_retrig", "Retrig" }, { "_key", "Key" } })
        {
            auto toggle = std::make_unique<PillToggle> (state, prefix + suffix, label, colour, juce::String (label) + "\nThis LFO's " + juce::String (label).toLowerCase() + " setting.");
            toggle->setQuiet (chipSize);
            addAndMakeVisible (*toggle);
            toggles.push_back (std::move (toggle));
        }
        shape = std::make_unique<ComboControl> (state, prefix + "_shape", juce::String());
        LfoShapeMenu::apply (*shape, processorRef);
        shape->setPackedMenu (true);
        shape->getComboBox().getProperties().set ("bare", true);
        shape->getComboBox().getProperties().set ("packedMenuSize", 15.0f);
        shape->getComboBox().onChange = [this] { resized(); }; // (as wide as its word)
        addAndMakeVisible (*shape);
    }
    graph->getProperties().set ("well", "flat");
    addAndMakeVisible (*graph);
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
    IlanaTheme::paintWell (g, *this, bounds, 6.0f);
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
    IlanaTheme::paintWell (g, *this, bounds, 4.0f);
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

    juce::Path path; // (short of the plot's foot: LEVEL's modulation arc comes up to it)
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
    IlanaTheme::paintWell (g, *this, bounds, 4.0f);
    const auto plot = bounds.reduced (4.0f, 2.0f);
    const auto shape = juce::roundToInt (read ("sub_shape"));
    const auto cycles = juce::roundToInt (read ("sub_octave")) == 1 ? 1.5 : 3.0; // (an octave lower is half as many)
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
        const auto point = juce::Point<float> (plot.getX() + (float) i / (float) steps * plot.getWidth(), plot.getCentreY() - (float) v * plot.getHeight() * 0.38f);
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
    IlanaTheme::paintWell (g, *this, bounds, 4.0f);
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

    // A moment of the noise as a wave, always the same one: 48 partials at fixed phases, each as loud as the generator and
    // COLOUR make it (white is busy, brown rolls). LEVEL lifts the picture from 60 percent to its full height.
    constexpr int partials = 48;
    std::array<double, partials> gains {}, phases {};
    juce::Random random (7);
    for (int k = 0; k < partials; ++k)
    {
        const auto hz = 400.0 * (double) (k + 1);
        auto gain = typeGainAt (type, hz);
        if (colour01 < 0.999)
        {
            const auto w = juce::MathConstants<double>::twoPi * hz / sampleRateShown;
            gain *= colourCoeff / std::abs (std::complex<double> (1.0) - (1.0 - colourCoeff) * std::polar (1.0, -w)) * colourGain;
        }
        gains[(size_t) k] = gain;
        phases[(size_t) k] = random.nextDouble() * juce::MathConstants<double>::twoPi;
    }
    const auto steps = juce::jmax (16, (int) plot.getWidth());
    std::vector<double> wave ((size_t) steps + 1);
    auto peak = 1.0e-9;
    for (int i = 0; i <= steps; ++i)
    {
        auto sum = 0.0;
        for (int k = 0; k < partials; ++k)
            sum += gains[(size_t) k] * std::sin (juce::MathConstants<double>::twoPi * (double) (k + 1) * (double) i / (double) steps + phases[(size_t) k]);
        wave[(size_t) i] = sum;
        peak = juce::jmax (peak, std::abs (sum));
    }
    juce::Path path;
    const auto reach = (double) plot.getHeight() * 0.5 * (0.85 + 0.15 * level) / peak;
    for (int i = 0; i <= steps; ++i)
    {
        const juce::Point<float> point (plot.getX() + plot.getWidth() * (float) i / (float) steps, plot.getCentreY() - (float) (wave[(size_t) i] * reach));
        if (i == 0)
            path.startNewSubPath (point);
        else
            path.lineTo (point);
    }
    const auto colour = IlanaTheme::subNoiseColour().withMultipliedAlpha (read ("noise_on") > 0.5f ? 1.0f : IlanaTheme::cardOffAlpha);
    IlanaTrace::paintTrace (g, path, colour, 1.5f);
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
    IlanaTheme::paintWell (g, *this, bounds, 4.0f);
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
    IlanaTheme::paintWell (g, *this, bounds, 4.0f);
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
    IlanaTheme::paintWell (g, *this, bounds, 4.0f);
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

StereoPopover::StereoPopover (IlanaSynthAudioProcessor& p)
    : looseBoth (p.apvts, "tune_loose_both", "SHARP+FLAT")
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
    looseBoth.setPackedName (ToggleControl::NamePlace::below);
    looseBoth.setBelowNameSize (knobs.back()->packedNameUnits());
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
    auto x = area.getX() + (area.getWidth() - (int) knobs.size() * cell - switchCell) / 2;
    const auto top = area.getY() + (area.getHeight() - (int) dialSize - 10) / 2;
    for (auto& knob : knobs)
    {
        knob->setBounds (KnobControl::packedBoundsFor ({ x, top, cell, (int) dialSize + 10 }));
        x += cell;
    }
    // Beside LOOSE, the knob it belongs to: the switch on the rings' middle line, its name on theirs.
    const auto& loose = *knobs.back();
    const auto middle = loose.getY() + juce::roundToInt (loose.getDialCentre().y);
    const auto nameTop = loose.getY() + loose.getPackedNameArea().getY();
    looseBoth.setBounds (juce::Rectangle<int> (x, middle - 7, switchCell, nameTop + 14 - middle + 7)); // off-grid
    looseBoth.setNameDrop (juce::jmax (0, nameTop - (middle - 7 + 15 + 1)));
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
        if (auto* page = oscView.getPage())
            page->onAllControls = [this] (int osc) { openFullView (osc); };

        physicalPanel.setName ("PLAY physical panel");
        physicalPanel.setVisible (false);
        physicalPanel.onClose = [this] { closePhysical(); };
        physicalPanel.isOwnPart = [this] (juce::Component* c)
        {
            return bodyList.isParentOf (c) || c == &bodyList || c == &tuningPopover || tuningPopover.isParentOf (c);
        };

        auto& state = p.apvts;
        const auto knob = [&] (const juce::String& id, const juce::String& label, juce::Colour colour)
        {
            auto control = std::make_unique<KnobControl> (state, id, label, colour, false);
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
            card.slope = std::make_unique<WordMenu> (state, prefix + "_slope", juce::StringArray { "12 dB", "24 dB" }, "SLOPE\n12 dB is gentler and brighter; 24 dB cuts harder.");
            addAndMakeVisible (*card.slope);
            for (const auto& spec : { std::pair<const char*, const char*> { "_cutoff", "CUTOFF" }, { "_reso", "RESO" }, { "_drive", "DRIVE" },
                                      { "_keytrack", "KEY TRACK" }, { "_morph", "MORPH" } })
            {
                card.knobs.push_back (knob (prefix + spec.first, spec.second, colour));
                // A DX7 voice has no filter until CUTOFF comes down: the rest dims (I14-3).
                if (juce::String (spec.first) != "_cutoff")
                    effectRules.add (*card.knobs.back(), [this] { return ! operatorFilterOff; },
                                     "a DX7 voice has no filter: turn CUTOFF down to bring one in");
            }
        }
        routing = std::make_unique<WordMenu> (state, "filters_parallel", juce::StringArray { "Serial", "Parallel" },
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
        // (ilana, 2026-12-22: "some sections are too big": the four views share one card; a dot marks each one that is on.)
        physicalTabs.onPick = [this] (int index) { showPhysical (index); };
        physicalTabs.isMarked = [this] (int tab) { return tab != keysTab && physicalOn (tab); };
        addAndMakeVisible (physicalTabs);
        stringsOn = bareSwitch ("sym_on", stringsColour(), "Sympathetic strings: shared drone strings that ring with everything you play");
        stringsManual = std::make_unique<WordMenu> (state, "sym_manual", juce::StringArray { "Auto tuning", "Manual tuning" },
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

        // WEST COAST: its switch, GATE and PLACE menus in the header, the fold's curve over STRIKE BY, and seven knobs.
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
        // own switch, so either, both or none play; the shown tab's is in the header.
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
        subOctave = std::make_unique<WordMenu> (state, "sub_octave", juce::StringArray { "-2 oct", "-1 oct" }, "SUB OCTAVE\n-1 or -2 octaves below the note.", std::vector<int> { 1, 0 });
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
        // Knobs: AMOUNT DECAY COUPLE / MATERIAL SIZE OFFSET KEY TRK. (Off, all seven dim alike; on, one with nothing to act on
        // takes the lighter dim of an idle control.)
        const auto bodyAlpha = [cardOff, this] { return readInt ("res_on") == 0 ? cardOff() : IlanaTheme::dimmedAlpha; };
        effectRules.add (*bodyKnobs[2], [this, stringsCoupling, modal]
                         { return stringsCoupling() || (readInt ("body_coupling_mode") != 0 && modal() && readInt ("res_on") != 0); },
                         "COUPLING is Off, or needs a modal BODY", bodyAlpha);
        for (const size_t i : std::initializer_list<size_t> { 3, 4 })
            effectRules.add (*bodyKnobs[i], [this, modal] { return readInt ("res_on") != 0 && modal(); }, "BODY is off, or Classic", bodyAlpha);
        for (const size_t i : std::initializer_list<size_t> { 1, 5, 6 })
            effectRules.add (*bodyKnobs[i], [this] { return readInt ("res_on") != 0; }, "BODY is off: switch it on", cardOff);
        effectRules.add (*balance, [this] { return readInt ("filters_parallel") != 0; }, "the filters are in SERIAL");

        // ENVELOPE and LFO: EDIT (or the title) opens the source's pop-up editor.
        envelopeCard.onEdit = [this] (int source, juce::Component& anchor) { if (onEditSource != nullptr) onEditSource (source, anchor); };
        lfoCard.onEdit = [this] (int source, juce::Component& anchor) { if (onEditSource != nullptr) onEditSource (source, anchor); };
        addAndMakeVisible (envelopeCard);
        addAndMakeVisible (lfoCard);

        static constexpr const char* rowNames[] { "STRINGS", "KEYS", "BODY", "BOARD" };
        bodyList.setInterceptsMouseClicks (false, true); // (its empty parts: the page's own right-click)
        addAndMakeVisible (bodyList);
        for (int tab = 0; tab < 4; ++tab)
        {
            auto& row = bodyRows[(size_t) tab];
            row.setButtonText (rowNames[tab]);
            row.setChevron (tab == keysTab);
            row.setTooltip (juce::String (rowNames[tab]) + "\nOpens its controls.");
            row.onClick = [this, tab] { openPhysical (tab); };
            bodyList.addAndMakeVisible (row);
        }
        for (auto* toggle : { stringsOn.get(), bodyOn.get(), boardOn.get() })
        {
            bodyList.addAndMakeVisible (*toggle);
            toggle->toFront (false);
        }
        // The physical controls live in the panel their names open.
        const auto intoPanel = [this] (juce::Component& part) { physicalPanel.addAndMakeVisible (part); };
        for (auto* part : std::initializer_list<juce::Component*> { &physicalTabs, stringsManual.get(), &tuneButton, bodyType.get(), bodyCoupling.get(), boardModel.get(),
                                                                    stringsPicture.get(), bodyPicture.get(), boardResponse.get(), &physicalClose })
            intoPanel (*part);
        for (auto* list : { &stringsKnobs, &keysKnobs, &bodyKnobs, &boardKnobs })
            for (auto& part : *list)
                intoPanel (*part);
        physicalClose.setName ("PLAY physical close");
        physicalClose.setTooltip ("Close (Escape)");
        physicalClose.onClick = [this] { closePhysical(); };
        addChildComponent (physicalPanel);

        styleControls();
        showFilter (0);
        showPhysicalParts (stringsTab);
        for (const auto* id : switchIds)
            processorRef.apvts.addParameterListener (id, this);
        startTimerHz (4);
    }

PlayPage::~PlayPage ()
{
    IlanaTheme::identityColourListeners (&processorRef).remove (this);
    for (const auto* id : switchIds)
        processorRef.apvts.removeParameterListener (id, this);
    cancelPendingUpdate();
    stopTimer();
}

void PlayPage::mouseDown (const juce::MouseEvent& event)
{
    if (! event.mods.isPopupMenu())
        return;

    const struct { juce::Rectangle<int> card; int key; const char* name; } tags[]
    {
        { bodyListBounds, SectionColours::physicalKey, "Strings and body" },
        { subBounds, SectionColours::subKey, "Sub and noise" },
        { noiseBounds, SectionColours::subKey, "Sub and noise" },
    };

    // (On SUB, NOISE or the body's list there is no menu to share it with: the colours open at once.)
    if (event.eventComponent == this)
        for (const auto& tag : tags)
            if (tag.card.contains (event.getPosition()))
            {
                SectionColourPicker::show (processorRef, tag.key, tag.name, *this, tag.card.withHeight (headerHeight)); // off-grid
                return;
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
        for (auto& knob : filters[(size_t) f].knobs)
            knob->setIdentityColour (colour);
    }
    filterTabs.setColour (filterCardColour());
    if (balance != nullptr && ! westShown())
        balance->setColour (filterColour (filterTabs.getSelected()));

    const auto physical = stringsColour();
    physicalTabs.setColour (physical);
    for (auto* toggle : { stringsOn.get(), bodyOn.get(), boardOn.get() })
        toggle->setSwitchColour (physical);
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

    MenuLook::show (buildFilterMenu (filter), IlanaTheme::menuOptions (&filterTabs).withMousePosition());
}

juce::PopupMenu PlayPage::buildFilterMenu (int filter)
{
    juce::PopupMenu menu;
    const auto name = filter == 2 ? juce::String ("West coast") : "Filter " + juce::String (filter + 1);
    MenuLook::addTitle (menu, name.toUpperCase(), filterColour (filter));
    if (filter < 2) // (WEST has no Copy / Paste / Init)
    {
        ModuleMenu::addItems (menu, processorRef, ModuleMenu::Kind::Filter, filter);
        menu.addSeparator();
    }
    menu.addItem ("Colour...", [safe = juce::Component::SafePointer<PlayPage> (this), filter, name]
    {
        if (safe != nullptr)
            SectionColourPicker::show (safe->processorRef, filter == 2 ? SectionColours::westKey : SectionColours::envKey (filter + 1), name, *safe,
                                       safe->filterBounds.withHeight (headerHeight)); // off-grid
    });
    return menu;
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

void PlayPage::showPhysicalParts (int tab)
{
    tab = juce::jlimit ((int) stringsTab, (int) boardTab, tab);
    physicalTabs.setSelected (tab, false);
    const auto show = [] (bool visible, std::initializer_list<juce::Component*> parts, std::initializer_list<const std::vector<std::unique_ptr<KnobControl>>*> knobLists)
    {
        for (auto* part : parts)
            part->setVisible (visible);
        for (const auto* knobs : knobLists)
            for (auto& knob : *knobs)
                knob->setVisible (visible);
    };
    show (tab == stringsTab, { stringsManual.get(), &tuneButton }, { &stringsKnobs });
    show (tab == keysTab, {}, { &keysKnobs });
    show (tab == bodyTab, { bodyType.get(), bodyCoupling.get(), bodyPicture.get() }, { &bodyKnobs });
    show (tab == boardTab, { boardModel.get(), boardResponse.get() }, { &boardKnobs });
    stringsPicture->setVisible (tab == stringsTab || tab == keysTab);
    stringsPicture->setKeys (tab == keysTab);
    if (tab != stringsTab)
        showTuning (false);
    for (int row = 0; row < 4; ++row)
        bodyRows[(size_t) row].setOpen (physicalPanel.isVisible() && row == tab);
}

void PlayPage::showPhysical (int tab)
{
    const auto opening = ! physicalPanel.isVisible() || physicalGrow.isClosing();
    physicalPanel.setVisible (true);
    showPhysicalParts (tab);
    layoutPhysicalPanel();
    if (! opening)
        return;
    physicalPanel.toFront (false);
    tuningPopover.toFront (false);
    const auto& row = bodyRows[(size_t) physicalTabs.getSelected()];
    physicalGrow.open (getLocalPoint (&row, juce::Point<int> (0, row.getHeight() / 2)).toFloat());
}

bool PlayPage::physicalOn (int tab) const
{
    switch (tab)
    {
        case stringsTab: return readInt ("sym_on") != 0;
        case bodyTab: return readInt ("res_on") != 0;
        case boardTab: return readInt ("sb_on") != 0;
        default: return true; // (KEYS has no switch)
    }
}

bool PlayPage::closeTuning ()
{
    if (! tuningPopover.isVisible() || tuningGrow.isClosing())
        return false;
    showTuning (false);
    return true;
}

void PlayPage::timerCallback ()
{
    if (! isVisible())
        return;

    operatorFilterOff = operatorVoiceFilterOff (processorRef);
    filterDisplay.setVoiceOff (operatorFilterOff);
    effectRules.apply();
    updateNoiseSilent();
    if (const auto switches = switchesSignature(); switches != lastSwitches)
    {
        lastSwitches = switches;
        filterTabs.repaint();
        physicalTabs.repaint();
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
        card.slope->setVisible (on && filterHasSlope (f));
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
    oscBar.setRangeLimits (0.0, (double) page->getWidth());
    oscBar.setCurrentRange ((double) oscView.getViewPositionX(), (double) oscView.getWidth());
    oscBar.setVisible (page->getWidth() > oscView.getWidth() + 1);
}

void PlayPage::scrollBarMoved (juce::ScrollBar*, double newStart)
{
    // (syncOscBar's own update comes back here a moment later: that one is where the view already is, and
    // jumping to it would stop a wheel glide after its first step, UI review 28.)
    if (juce::roundToInt (newStart) != oscView.getViewPositionX())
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
    MenuLook::show (menu, IlanaTheme::menuOptions (&combo),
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
