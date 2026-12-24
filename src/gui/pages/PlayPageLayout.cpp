#include "PlayPage.h"

#include "PageHelpers.h"

// PLAY's layout since 2026-12-23 (ilana picking "Side by side"): the oscillators as columns with SUB, NOISE and the
// four switches of the instrument's body at their right; FILTER, ENVELOPE and LFO along the foot with their pictures
// edge to edge. No outlines: the cards are plain fills on the page. Split from PlayPage.cpp.

using namespace IlanaTheme;

namespace
{
    constexpr int pageMargin = 14, topGap = 8, gap = 11, bottomHeight = 199, footGap = 8;
    constexpr int sideWidth = 177, soundHeight = 127, filterWidth = 412, envelopeWidth = 320;
    constexpr int titleY = 17, graphTop = 31;
    constexpr float titleSize = 16.7f, menuSize = 15.0f, rowSize = 15.0f;
    constexpr float cardRadius = 11.0f;

    void placeDial (KnobControl& knob, int centreX, int centreY, int dial, int width)
    {
        knob.setBounds (KnobControl::packedBoundsFor ({ centreX - width / 2, centreY - dial / 2, width, dial + 21 }));
    }

    void styleDial (KnobControl& knob, int dial, float name, float value, int nameGap)
    {
        knob.setPackedDial ((float) dial);
        knob.setPackedNameSize (name);
        knob.setPackedValueSize (value);
        knob.setPackedValueRoom (Space::s12);
        knob.setCalmName (nameGap);
        knob.setPackedNameWrap (false);
    }
}

void PlayPage::styleControls()
{
    for (auto* knob : { subLevel.get(), subColourKnob.get(), noiseLevel.get(), noiseColour.get() })
        styleDial (*knob, 33, 12.9f, 14.6f, 4);
    for (auto& card : filters)
        for (auto& knob : card.knobs)
            styleDial (*knob, 45, 12.9f, 17.0f, 2);
    for (auto& card : filters)
        card.knobs[3]->setLabelText ("KEY");
    for (auto& knob : westKnobs)
        styleDial (*knob, 36, 12.6f, 15.6f, 3);
    for (auto* list : { &stringsKnobs, &keysKnobs, &bodyKnobs, &boardKnobs })
        for (auto& knob : *list)
            styleDial (*knob, 36, 12.6f, 15.6f, 3);
    bodyKnobs[6]->setLabelText ("KEY");

    for (auto* menu : { filters[0].type.get(), filters[1].type.get(), westMode.get(), westPosition.get(), westSource.get(), subShape.get(), noiseType.get(), bodyType.get(),
                        bodyCoupling.get(), boardModel.get() })
    {
        auto& properties = menu->getComboBox().getProperties();
        properties.set ("bare", true);
        properties.set ("calmName", true);
        properties.set ("packedMenuSize", menuSize);
        properties.set ("packedNameSize", 12.9f);
    }
    for (auto* menu : { subShape.get(), noiseType.get() })
        menu->setLabelText ({});
    for (auto* toggle : { subOn.get(), noiseOn.get(), stringsOn.get(), bodyOn.get(), boardOn.get(), westOn.get() })
        toggle->getButton().getProperties().set ("switchHeight", 12.0f);

    for (auto* display : std::initializer_list<juce::Component*> { &filterDisplay, westDisplay.get() })
        display->getProperties().set ("well", "flat");
    for (auto* picture : std::initializer_list<juce::Component*> { subWave.get(), noiseBand.get() })
        picture->getProperties().set ("well", "none");
}

void PlayPage::resized()
{
    const auto bottom = getHeight() - footGap - bottomHeight;
    const auto columnsHeight = bottom - gap - topGap;
    const auto columnsWidth = OscPage::columnsWidth (OscPage::columnsInView);

    oscView.setBounds (pageMargin, topGap, columnsWidth, columnsHeight);
    // (The slider stands in the gap under the columns: nothing moves when a fourth oscillator brings it.)
    oscBar.setBounds (pageMargin, topGap + columnsHeight, columnsWidth, gap);
    syncOscBar();

    const auto sideX = pageMargin + columnsWidth + gap;
    subBounds = { sideX, topGap, sideWidth, soundHeight };
    noiseBounds = subBounds.translated (0, soundHeight + gap);
    bodyListBounds = { sideX, noiseBounds.getBottom() + gap, sideWidth, topGap + columnsHeight - noiseBounds.getBottom() - gap };
    layoutSubNoise();
    layoutBodyList();

    filterBounds = { pageMargin, bottom, filterWidth, bottomHeight };
    layoutFilterCard();
    envelopeCard.setBounds (filterBounds.getRight() + gap, bottom, envelopeWidth, bottomHeight);
    lfoCard.setBounds (envelopeCard.getRight() + gap, bottom, getWidth() - pageMargin - envelopeCard.getRight() - gap, bottomHeight);

    layoutPhysicalPanel();
    if (tuningPopover.isVisible())
        tuningPopover.setBounds (tuningBounds());
    if (fullView != nullptr)
        fullView->setBounds (getLocalBounds());

    // The cards' rectangles, for the layout tests' margin scan (x, y, width, height; name).
    juce::String cards;
    const auto note = [&cards] (const char* name, juce::Rectangle<int> r) { cards << name << "," << r.getX() << "," << r.getY() << "," << r.getWidth() << "," << r.getHeight() << ";"; };
    note ("FILTER", filterBounds);
    note ("PHYSICAL", bodyListBounds);
    note ("ENVELOPE", envelopeCard.getBounds());
    note ("LFO", lfoCard.getBounds());
    note ("SUB", subBounds);
    note ("NOISE", noiseBounds);
    getProperties().set ("playCards", cards);
}

void PlayPage::paint (juce::Graphics& g)
{
    paintPageBackground (g, getLocalBounds());

    const auto card = [&g] (juce::Rectangle<int> area, const juce::String& title, juce::Colour colour)
    {
        g.setColour (Ui::panel);
        g.fillRoundedRectangle (area.toFloat(), cardRadius);
        if (title.isEmpty())
            return;
        g.setColour (colour);
        g.setFont (font (titleSize, true));
        drawFitted (g, title, juce::Rectangle<int> (area.getX() + Space::s12, area.getY() + titleY - 11, 62, 22), juce::Justification::centredLeft, 1);
    };
    card (subBounds, "SUB", Ui::text);
    card (noiseBounds, "NOISE", Ui::text);
    card (bodyListBounds, {}, {});
    card (filterBounds, "FILTER", filterCardColour());
}

juce::Rectangle<int> PlayPage::switchIn (juce::Rectangle<int> card)
{
    return juce::Rectangle<int> (26, 15).withCentre ({ card.getRight() - 22, card.getY() + titleY });
}

void PlayPage::layoutSubNoise()
{
    for (const auto isNoise : { false, true })
    {
        const auto card = isNoise ? noiseBounds : subBounds;
        (isNoise ? noiseOn : subOn)->setBounds (switchIn (card));
        const auto left = card.getX() + Space::s12, right = card.getRight() - Space::s12;
        const auto menuY = card.getY() + 25;
        if (isNoise)
            noiseType->setBounds ({ left, menuY, right - left, 20 });
        else
        {
            const auto octaveW = subOctave->idealWidth();
            subOctave->setBounds ({ right - octaveW + 5, menuY, octaveW, 20 });
            subShape->setBounds ({ left, menuY, subOctave->getX() - left - Space::s6, 20 });
        }
        (isNoise ? static_cast<juce::Component*> (noiseBand.get()) : subWave.get())->setBounds ({ left - 4, card.getY() + 44, right - left + 8, 28 });
        placeDial (isNoise ? *noiseLevel : *subLevel, card.getCentreX() - 37, card.getY() + 90, 33, 66);
        placeDial (isNoise ? *noiseColour : *subColourKnob, card.getCentreX() + 37, card.getY() + 90, 33, 66);
    }
}

// STRINGS, KEYS, BODY and BOARD: a name that opens its settings beside the list, and its switch (KEYS has none).
void PlayPage::layoutBodyList()
{
    bodyList.setBounds (bodyListBounds);
    const auto area = bodyList.getLocalBounds().reduced (0, 3); // off-grid
    const auto rowH = area.getHeight() / 4;
    ToggleControl* const switches[] { stringsOn.get(), nullptr, bodyOn.get(), boardOn.get() };
    for (int i = 0; i < 4; ++i)
    {
        const auto row = juce::Rectangle<int> (area.getX(), area.getY() + i * rowH, area.getWidth(), rowH);
        bodyRows[(size_t) i].setBounds (row);
        if (switches[i] != nullptr)
            switches[i]->setBounds (juce::Rectangle<int> (26, 15).withCentre ({ row.getRight() - 22, row.getCentreY() }));
    }
}

void BodyRow::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto lit = over || open || hasKeyboardFocus (false);
    if (open)
    {
        g.setColour (Ui::raised);
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced ((float) Space::s4, 0.0f), 6.0f);
    }
    g.setColour (lit ? Ui::text : Ui::text2);
    g.setFont (font (rowSize));
    const auto textW = juce::GlyphArrangement::getStringWidthInt (juce::Font (font (rowSize)), getButtonText()) + 2;
    drawFitted (g, getButtonText(), getLocalBounds().withTrimmedLeft (Space::s12).withWidth (juce::jmin (textW, getWidth() - 60)), juce::Justification::centredLeft, 1); // off-grid
    if (chevron)
    {
        const juce::Point<float> at ((float) getWidth() - 22.0f, (float) getHeight() * 0.5f);
        juce::Path mark;
        mark.startNewSubPath (at.x - 1.8f, at.y - 3.6f);
        mark.lineTo (at.x + 1.8f, at.y);
        mark.lineTo (at.x - 1.8f, at.y + 3.6f);
        g.strokePath (mark, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

void PlayPage::layoutFilterCard()
{
    const auto card = filterBounds;
    const auto y = card.getY() + titleY - 11;
    auto x = card.getX() + 72;
    filterTabs.setBounds ({ x, card.getY() + titleY - 10, filterTabs.idealWidth(), 20 });
    x = filterTabs.getRight() + Space::s12;

    // F1 / F2: the type, then SERIAL / PARALLEL and the slope at the right; Filter 2's switch in its picture's corner.
    const auto slopeW = filters[0].slope->idealWidth(), routeW = routing->idealWidth();
    const auto slopeX = card.getRight() - Space::s12 - slopeW + 5, routeX = slopeX - Space::s12 - routeW;
    routing->setBounds ({ routeX, y, routeW, 22 });
    for (auto& parts : filters)
    {
        parts.slope->setBounds ({ slopeX, y, slopeW, 22 });
        parts.type->setBounds ({ x, y, routeX - Space::s8 - x, 22 });
    }
    const juce::Rectangle<int> graph (card.getX(), card.getY() + graphTop, card.getWidth(), 92);
    filterDisplay.setBounds (graph);
    f2Switch.setBounds (juce::Rectangle<int> (26, 15).withPosition (graph.getRight() - 38, graph.getY() + Space::s8));

    // CUTOFF RESO DRIVE KEY and, on a type that morphs, MORPH; side by side the two filters' BALANCE at the row's end.
    const auto dialY = card.getY() + 155;
    const auto parallel = readInt ("filters_parallel") != 0;
    balance->setBounds ({ card.getRight() - Space::s12 - 96, dialY - 9, 96, 18 });
    const auto room = parallel ? card.getWidth() - 104 : card.getWidth();
    for (int f = 0; f < 2; ++f)
    {
        const auto count = FilterType::usesMorph (readInt (f == 0 ? "f1_type" : "f2_type")) ? 5 : 4;
        const auto pitch = (float) room / ((float) count + (parallel ? 0.0f : 0.08f));
        const auto first = (float) card.getX() + ((float) room - pitch * (float) (count - 1)) * 0.5f;
        auto& knobs = filters[(size_t) f].knobs;
        for (size_t k = 0; k < knobs.size(); ++k)
            placeDial (*knobs[k], juce::roundToInt (first + pitch * (float) juce::jmin ((int) k, count - 1)), dialY, 45, juce::jmin (90, (int) pitch - 2));
    }

    // WEST: GATE and PLACE in the header, its switch at the right, STRIKE BY over the curve, seven knobs.
    westOn->setBounds (switchIn (card));
    const auto natural = [] (ComboControl& menu) { return IlanaLookAndFeel::bareNaturalWidth (menu.getComboBox()); };
    westMode->setBounds ({ x, y, juce::jmax (natural (*westMode), 76), 22 });
    westPosition->setBounds ({ westMode->getRight() + Space::s8, y, juce::jmax (natural (*westPosition), 100), 22 });
    westDisplay->setBounds (graph);
    westSource->setBounds ({ graph.getX() + Space::s12, graph.getY() + 2, 200, 20 });
    for (size_t i = 0; i < westKnobs.size(); ++i)
        placeDial (*westKnobs[i], card.getX() + 37 + juce::roundToInt (56.3f * (float) i), dialY, 36, 56);
}

// The panel a name in the list opens, beside it: STRINGS, KEYS, BODY or BOARD (tabs step between them).
void PlayPage::layoutPhysicalPanel()
{
    constexpr int width = 470, height = 176, header = 34;
    physicalPanel.setBounds (bodyListBounds.getX() - gap - width, bodyListBounds.getBottom() - height, width, height);
    physicalTabs.setBounds ({ Space::s12, 7, physicalTabs.idealWidth(), 20 });
    physicalClose.setBounds (juce::Rectangle<int> (22, 22).withCentre ({ width - 20, 17 }));
    const auto right = physicalClose.getX() - Space::s8;

    const auto natural = [] (ComboControl& menu) { return IlanaLookAndFeel::bareNaturalWidth (menu.getComboBox()); };
    tuneButton.setBounds ({ right - 60, 8, 60, 18 });
    stringsManual->setBounds ({ tuneButton.getX() - Space::s8 - stringsManual->idealWidth(), 6, stringsManual->idealWidth(), 22 });
    const auto couplingW = juce::jmin (120, natural (*bodyCoupling)), typeW = natural (*bodyType);
    bodyCoupling->setBounds ({ right - couplingW, 6, couplingW, 22 });
    bodyType->setBounds ({ bodyCoupling->getX() - Space::s8 - typeW, 6, typeW, 22 });
    boardModel->setBounds ({ right - natural (*boardModel), 6, natural (*boardModel), 22 });

    const juce::Rectangle<int> picture (0, header, width, 64);
    for (auto* part : std::initializer_list<juce::Component*> { stringsPicture.get(), bodyPicture.get(), boardResponse.get() })
    {
        part->getProperties().set ("well", "flat");
        part->setBounds (picture.reduced (1, 0)); // off-grid
    }
    const auto row = [&] (std::vector<std::unique_ptr<KnobControl>>& knobs)
    {
        const auto pitch = juce::jmin (84.0f, (float) (width - 16) / (float) knobs.size());
        const auto first = (float) width * 0.5f - pitch * (float) (knobs.size() - 1) * 0.5f;
        for (size_t i = 0; i < knobs.size(); ++i)
            placeDial (*knobs[i], juce::roundToInt (first + pitch * (float) i), header + 64 + 31, 36, (int) pitch - 1);
    };
    for (auto* knobs : { &stringsKnobs, &keysKnobs, &bodyKnobs, &boardKnobs })
        row (*knobs);
}

void PhysicalPanel::paint (juce::Graphics& g)
{
    g.setColour (Ui::raised.interpolatedWith (Ui::panel, 0.4f));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), cardRadius);
}

void PhysicalPanel::paintOverChildren (juce::Graphics& g)
{
    g.setColour (Ui::line);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), cardRadius - 0.5f, 1.0f); // off-grid
}

void PhysicalPanel::visibilityChanged()
{
    if (isVisible())
        juce::Desktop::getInstance().addGlobalMouseListener (this);
    else
        juce::Desktop::getInstance().removeGlobalMouseListener (this);
}

void PhysicalPanel::mouseDown (const juce::MouseEvent& event)
{
    if (! isVisible() || event.eventComponent == nullptr || event.eventComponent == this || isParentOf (event.eventComponent)
        || (isOwnPart != nullptr && isOwnPart (event.eventComponent)))
        return;
    if (onClose != nullptr)
        onClose();
}

void PlayPage::openPhysical (int tab)
{
    const auto closing = physicalPanel.isVisible() && ! physicalGrow.isClosing() && physicalTabs.getSelected() == tab;
    if (closing)
    {
        closePhysical();
        return;
    }
    showPhysical (tab);
}

bool PlayPage::closePhysical()
{
    if (! physicalPanel.isVisible() || physicalGrow.isClosing())
        return false;
    showTuning (false);
    for (auto& row : bodyRows)
        row.setOpen (false);
    physicalGrow.close ([safe = juce::Component::SafePointer<juce::Component> (&physicalPanel)]
                        {
                            if (safe != nullptr)
                                safe->setVisible (false);
                        });
    return true;
}

// "All controls": the oscillator's wide card over the page.
void PlayPage::openFullView (int osc)
{
    closePhysical();
    fullView = std::make_unique<OscFullView> (processorRef, osc);
    fullView->onClose = [this] { closeFullView(); };
    addAndMakeVisible (*fullView);
    fullView->setBounds (getLocalBounds());
    fullView->toFront (true);
}

bool PlayPage::closeFullView()
{
    if (fullView == nullptr)
        return false;
    fullView.reset();
    return true;
}

juce::Rectangle<int> PlayPage::tuningBounds() const
{
    const auto width = TuningPopover::widthFor (6), height = TuningPopover::height;
    const auto panel = physicalPanel.getBounds();
    return { panel.getCentreX() - width / 2, panel.getY() - height - Space::s4, width, height };
}

// ENVELOPE and LFO: the pills and "+" on one line with the shape and Edit, the picture edge to edge, one row of dials.
void SourceCarouselCard::paint (juce::Graphics& g)
{
    g.setColour (Ui::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), cardRadius);

    if (! chipBounds.isEmpty())
    {
        g.setColour (drivesNothing ? Ui::text3 : sourceTabColour (selected));
        g.setFont (font (chipSize));
        drawFitted (g, chipText, chipBounds, juce::Justification::centredLeft, 1);
    }
}

void SourceCarouselCard::resized()
{
    const auto centre = titleY;
    edit.setBounds ({ getWidth() - Space::s8 - edit.idealWidth(), centre - 10, edit.idealWidth(), 20 });
    auto right = edit.getX() - Space::s4;
    const auto shapeRight = right, shapeW = shape != nullptr ? juce::jmin (110, IlanaLookAndFeel::bareNaturalWidth (shape->getComboBox())) : 0;
    if (shape != nullptr)
        right -= shapeW + Space::s4;

    // As many pills as fit before "+"; past that the row shows a window of them that always holds the selected one,
    // and the arrows step through the rest.
    const auto left = 10;
    const auto addRoom = add.isVisible() ? 20 : 0;
    const auto widthOf = [this] (size_t i) { return tabs[i]->compactWidth(); };
    const auto fitting = [&] (int from, int room)
    {
        auto count = 0;
        for (auto i = (size_t) from; i < tabs.size(); ++i)
        {
            room -= widthOf (i) + (count > 0 ? 2 : 0);
            if (room < 0)
                break;
            ++count;
        }
        return count;
    };
    const auto all = fitting (0, right - left - addRoom) == (int) tabs.size();
    previous.setVisible (! all);
    next.setVisible (! all);
    const auto room = right - left - addRoom - (all ? 0 : 36);
    const auto selectedIndex = (int) (std::find (sources.begin(), sources.end(), selected) - sources.begin());
    if (all)
        firstShown = 0;
    else if (selectedIndex < (int) sources.size())
    {
        firstShown = juce::jmin (firstShown, selectedIndex);
        while (firstShown < selectedIndex && firstShown + fitting (firstShown, room) <= selectedIndex)
            ++firstShown;
    }
    firstShown = juce::jlimit (0, juce::jmax (0, (int) tabs.size() - 1), firstShown);
    const auto capacity = juce::jmax (1, fitting (firstShown, room));

    auto x = left;
    if (! all)
    {
        previous.setBounds ({ x, centre - 8, 16, 16 });
        x += 18;
    }
    juce::String shownList;
    for (int i = 0; i < (int) tabs.size(); ++i)
    {
        auto& tab = tabs[(size_t) i];
        const auto shown = i >= firstShown && i < firstShown + capacity;
        tab->setVisible (shown);
        if (shown)
        {
            tab->setBounds ({ x, centre - 10, juce::jmin (widthOf ((size_t) i), room), 20 });
            x = tab->getRight() + 2;
            shownList << tab->getSource() << ",";
        }
    }
    // For the UI tests: the selected source and the sources with a pill on screen.
    getProperties().set ("selectedSource", selected);
    getProperties().set ("shownSources", shownList);
    if (! all)
    {
        next.setBounds ({ x, centre - 8, 16, 16 });
        x += 18;
    }
    x = juce::jmin (x + Space::s6, right - addRoom);
    add.setBounds ({ x, centre - 9, 18, 18 });
    // The shape follows the "+" (LFO 1, 2, 3, +, Triangle), or stands against Edit when the pills need the room.
    if (shape != nullptr)
        shape->setBounds ({ juce::jmin ((add.isVisible() ? add.getRight() : x) + Space::s12, shapeRight - shapeW), centre - 11, shapeW, 22 });
    layoutBody();
}

void SourceCarouselCard::layoutBody()
{
    if (graph == nullptr)
        return;

    graph->setBounds (0, graphTop, getWidth(), 100);
    constexpr int dialY = 158, dialCellW = 48;
    const auto centreOf = [] (int column) { return 28 + juce::roundToInt (52.8f * (float) column); };
    if (kind == Kind::envelope)
    {
        for (size_t i = 0; i < knobs.size(); ++i)
            placeDial (*knobs[i], centreOf ((int) i), dialY, (int) dialSize, dialCellW);
        return;
    }

    placeDial (rate->getRateKnob(), centreOf (0), dialY, (int) dialSize, dialCellW);
    rate->matchBounds();
    for (size_t i = 0; i < knobs.size(); ++i)
        placeDial (*knobs[i], centreOf ((int) i + 1), dialY, (int) dialSize, dialCellW);

    // SYNC and RETRIG over KEY and what this LFO drives.
    const auto left = 164, second = left + 51;
    if (toggles.size() == 3)
    {
        toggles[0]->setBounds ({ left, 143, toggles[0]->quietWidth(), 20 });
        toggles[1]->setBounds ({ second, 143, juce::jmin (toggles[1]->quietWidth(), getWidth() - second - 4), 20 });
        toggles[2]->setBounds ({ left, 168, toggles[2]->quietWidth(), 20 });
    }
    // (Under RETRIG's word; a longer name starts as far left as KEY lets it.)
    const auto chipRight = getWidth() - Space::s8;
    const auto chipW = juce::GlyphArrangement::getStringWidthInt (juce::Font (font (chipSize)), chipText) + 2;
    const auto chipX = juce::jlimit (toggles.size() == 3 ? toggles[2]->getRight() : left, second + 8, chipRight - chipW);
    chipBounds = { chipX, 168, chipRight - chipX, 20 };
}
