#include "VectorPage.h"

#include "PageHelpers.h"
#include "PageLook.h"

VectorPage::VectorPage (IlanaSynthAudioProcessor& p)
    : processorRef (p),
      pad (p),
      on (p.apvts, "vec_on", "ON"),
      path (p.apvts, "vec_path", "PATH"),
      sync (p.apvts, "vec_sync", "Sync", motionColour(), "Path sync\nThe path's rate as a note value at the host tempo."),
      shape (p.apvts, "vec_shape", "SHAPE"),
      x (p.apvts, "vec_x", "X", IlanaTheme::Ui::text, false),
      y (p.apvts, "vec_y", "Y", IlanaTheme::Ui::text, false),
      // (The motion's own colour, not the accent again: UI review 31, item 40.)
      rate (p.apvts, "vec_rate", "RATE", motionColour(), false),
      // PATH RATE as a note value while SYNC is on, in the same place (as an LFO's RATE: UI review 31, item 36).
      division (p.apvts, "vec_div", "RATE", motionColour(), false),
      // The pad's own wander, apart from the oscillators' analog drift
      // (UI review 6, I6-25).
      drift (p.apvts, "vec_drift", "WANDER", motionColour(), false),
      driftRate (p.apvts, "vec_drift_rate", "WANDER RATE", motionColour(), false)
{
    setOpaque (true); // paint() covers every pixel (paintPageBackground first); the editor skips its ground under it
    const char* ids[] { "vec_a", "vec_b", "vec_c", "vec_d", "vec_e", "vec_f" };
    for (int c = 0; c < VectorShape::maxCorners; ++c)
    {
        cornerMenus[(size_t) c] = std::make_unique<ComboControl> (p.apvts, ids[c], cornerName (VectorShape::square, c));
        cornerWaves[(size_t) c] = std::make_unique<VectorCornerWave> (p, c);
        addAndMakeVisible (*cornerMenus[(size_t) c]);
        addAndMakeVisible (*cornerWaves[(size_t) c]);
    }
    addAll (*this, pad, on, path, shape, x, y, rate, drift, driftRate, sync, pathShapes);
    for (auto& link : openLinks)
    {
        link.setText ("Open on PLAY");
        link.setPlain();
        link.setTooltip ("Open on PLAY\nThis oscillator's column, with everything else it has.");
        link.onClick = [this] { if (onOpenPlay) onOpenPlay(); };
        addChildComponent (link);
    }
    addChildComponent (division);
    PageLook::styleSwitch (on);
    PageLook::styleSwitch (path);
    path.setTooltip (path.getTooltip().isEmpty() ? juce::String ("Motion path\nOn, the dot travels the path on the pad.") : path.getTooltip());
    sync.setQuiet (PageLook::noteSize);
    division.setTooltip ("Path rate (synced)\nSYNC is on, so PATH RATE is a note value at the host tempo: one trip round the path "
                         "per note. Turn SYNC off for Hz.");

    // PATH's shapes (UI review 31, item 36): a pick writes the path's eight points in one undo step; the
    // menu reads the shape the points make, or Custom after a drag on the pad.
    pathShapes.addItemList (pathShapeNames(), 1);
    pathShapes.setTextWhenNothingSelected ("Custom");
    PageLook::styleMenu (pathShapes);
    pathShapes.getProperties().set ("menuName", "PATH");
    pathShapes.setTooltip ("Path shape\nWrites the path's eight points as a Circle, a Figure 8, a Square (every corner), "
                           "or a line across (X) or up and down (Y), in one undo step. Drag the points on the pad for your own.");
    pathShapes.onChange = [this]
    {
        if (const auto id = pathShapes.getSelectedId(); id > 0 && id != matchedPathShape())
            writePathShape (id - 1);
    };
    PageLook::styleMenu (shape);
    shape.setLabelText ({});
    for (auto& menu : cornerMenus)
    {
        PageLook::styleMenu (*menu, true, PageLook::bigTitleSize);
        menu->setLabelText ({});
    }

    // The corners name the oscillators as the pad does ("OSC 1").
    for (auto& corner : cornerMenus)
    {
        auto& box = corner->getComboBox();
        // (Read first: it only matches while the shown text is the item's.)
        const auto selectedId = box.getSelectedId();
        for (int item = 0; item < box.getNumItems(); ++item)
            box.changeItemText (box.getItemId (item), box.getItemText (item).toUpperCase());
        box.setSelectedId (0, juce::dontSendNotification);
        box.setSelectedId (selectedId, juce::dontSendNotification);
    }

    // Switched on with the pad still as it comes (a square on OSC 1-4), the shape follows the patch: one corner
    // for each oscillator it has, those oscillators at the corners (ilana's idea, UI review 29).
    on.getButton().onClick = [this] { if (on.getButton().getToggleState()) fitShapeToPatch(); };
    pad.onSwitchedOn = [this] { fitShapeToPatch(); };

    // Off, the whole block dims and says why, as every card's controls
    // do (one rule, EffectRules: UI review 7, V7-21).
    for (juce::Component* control : { (juce::Component*) &path, (juce::Component*) &shape, (juce::Component*) &x,
                                      (juce::Component*) &drift, (juce::Component*) &driftRate })
        effectRules.add (*control, effectRules.isOn ("vec_on"), "VECTOR is off", [] { return FilterColours::offAlpha; });
    // Y too, and on a slider (X only, Y held at the centre) it takes the lighter dim of an idle control: it
    // looked live there and did nothing (UI review 30).
    effectRules.add (y, [this] { return readParam ("vec_on") > 0.5f && processorRef.getVectorShape() != VectorShape::slider; },
                     "The Slider shape uses X only",
                     [this] { return readParam ("vec_on") > 0.5f ? IlanaTheme::dimmedAlpha : FilterColours::offAlpha; });
    for (auto& corner : cornerMenus)
        effectRules.add (*corner, effectRules.isOn ("vec_on"), "VECTOR is off", [] { return FilterColours::offAlpha; });
    // (The corners' pictures too, as the pad: off, nothing in the card stays lit, UI review 26.)
    for (auto& wave : cornerWaves)
        effectRules.add (*wave, effectRules.isOn ("vec_on"), "VECTOR is off", [] { return FilterColours::offAlpha; });
    // At the module-off alpha while VECTOR is off, the lighter dim of one
    // idle control while only its PATH is (V7-34 with V7-21).
    for (juce::Component* control : { (juce::Component*) &rate, (juce::Component*) &division, (juce::Component*) &sync,
                                      (juce::Component*) &pathShapes })
        effectRules.add (*control, [this] { return readParam ("vec_on") > 0.5f && readParam ("vec_path") > 0.5f; },
                         "VECTOR or its PATH is off",
                         [this] { return readParam ("vec_on") > 0.5f ? IlanaTheme::dimmedAlpha : FilterColours::offAlpha; });

    updateCornerControls();

    startTimerHz (20);
}

std::array<juce::Point<float>, 8> VectorPage::pathShapePoints (int shapeIndex)
{
    std::array<juce::Point<float>, 8> points;
    for (int i = 0; i < 8; ++i)
    {
        const auto angle = juce::MathConstants<double>::twoPi * i / 8.0;
        const auto s = (float) std::sin (angle), c = (float) std::cos (angle), s2 = (float) std::sin (2.0 * angle);
        const float square[8][2] { { 0, 0 }, { 0.5f, 0 }, { 1, 0 }, { 1, 0.5f }, { 1, 1 }, { 0.5f, 1 }, { 0, 1 }, { 0, 0.5f } };
        const float line[8] { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f, 0.75f, 0.5f, 0.25f };
        switch (shapeIndex)
        {
            // (The circle is the path every patch starts with: ParameterLayout's vec_px / vec_py defaults.)
            case 0:  points[(size_t) i] = { 0.5f + 0.35f * c, 0.5f + 0.35f * s }; break;
            case 1:  points[(size_t) i] = { 0.5f + 0.4f * s, 0.5f + 0.3f * s2 }; break;
            case 2:  points[(size_t) i] = { square[i][0], square[i][1] }; break;
            case 3:  points[(size_t) i] = { line[i], 0.5f }; break;
            default: points[(size_t) i] = { 0.5f, line[i] }; break;
        }
    }
    return points;
}

int VectorPage::matchedPathShape () const
{
    for (int shapeIndex = 0; shapeIndex < pathShapeNames().size(); ++shapeIndex)
    {
        const auto points = pathShapePoints (shapeIndex);
        auto same = true;
        for (int i = 0; i < 8 && same; ++i)
            same = std::abs (readParam ("vec_px" + juce::String (i + 1)) - points[(size_t) i].x) < 0.004f
                && std::abs (readParam ("vec_py" + juce::String (i + 1)) - points[(size_t) i].y) < 0.004f;
        if (same)
            return shapeIndex + 1;
    }
    return 0;
}

void VectorPage::writePathShape (int shapeIndex)
{
    const auto index = juce::jlimit (0, pathShapeNames().size() - 1, shapeIndex);
    const auto points = pathShapePoints (index);
    processorRef.performEdit ("Vector path: " + pathShapeNames()[index], [this, &points]
    {
        for (int i = 0; i < 8; ++i)
            for (const auto& [id, value] : { std::pair<juce::String, float> { "vec_px" + juce::String (i + 1), points[(size_t) i].x },
                                             { "vec_py" + juce::String (i + 1), points[(size_t) i].y } })
                if (auto* parameter = processorRef.apvts.getParameter (id))
                {
                    parameter->beginChangeGesture();
                    HandEdit::set (*parameter, parameter->convertTo0to1 (value));
                    parameter->endChangeGesture();
                }
    });
    pathShapes.setSelectedId (matchedPathShape(), juce::dontSendNotification);
}

juce::String VectorPage::cornerName (int shapeIndex, int corner)
{
    switch (shapeIndex)
    {
        case VectorShape::slider:   { const char* n[] { "LEFT", "RIGHT" }; return n[juce::jlimit (0, 1, corner)]; }
        case VectorShape::triangle: { const char* n[] { "TOP", "BOTTOM RIGHT", "BOTTOM LEFT" }; return n[juce::jlimit (0, 2, corner)]; }
        case VectorShape::pentagon: { const char* n[] { "TOP", "RIGHT", "BOTTOM RIGHT", "BOTTOM LEFT", "LEFT" }; return n[juce::jlimit (0, 4, corner)]; }
        case VectorShape::hexagon:  { const char* n[] { "TOP", "UPPER RIGHT", "LOWER RIGHT", "BOTTOM", "LOWER LEFT", "UPPER LEFT" }; return n[juce::jlimit (0, 5, corner)]; }
        default:                    { const char* n[] { "TOP LEFT", "TOP RIGHT", "BOTTOM LEFT", "BOTTOM RIGHT" }; return n[juce::jlimit (0, 3, corner)]; }
    }
}

void VectorPage::paint (juce::Graphics& g)
{
    IlanaTheme::paintPageBackground (g, getLocalBounds());
    const auto active = readParam ("vec_on") > 0.5f;
    PageLook::paintPanel (g, vectorCard, "VECTOR");
    const auto live = processorRef.getVectorPosition();
    const auto percent = [] (float value) { return juce::String (juce::roundToInt (value * 100.0f)) + "%"; };
    PageLook::paintNote (g, processorRef.getVectorShape() == VectorShape::slider ? "X " + percent (live.x) : "X " + percent (live.x) + "   Y " + percent (live.y),
                         readoutArea(), juce::Justification::centredRight, IlanaTheme::Ui::text2.withMultipliedAlpha (active ? 1.0f : FilterColours::offAlpha));

    for (const auto& corner : cornerCards)
    {
        PageLook::paintPanel (g, corner.card);
        if (corner.words.isEmpty() || corner.osc < 0)
            continue;
        // What the oscillator is and what it plays.
        const auto fade = active ? 1.0f : FilterColours::offAlpha;
        const auto lines = oscWords (corner.osc);
        auto area = corner.words;
        PageLook::paintNote (g, lines.first, area.removeFromTop (18), juce::Justification::centredLeft, IlanaTheme::Ui::text2.withMultipliedAlpha (fade), IlanaTheme::TextSize::body);
        g.setColour (IlanaTheme::Ui::text.withMultipliedAlpha (fade));
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body, true));
        IlanaTheme::drawFitted (g, lines.second, area.removeFromTop (18), juce::Justification::centredLeft, 1);
    }

    PageLook::paintPanel (g, motionCard, "MOTION", motionColour());
}

juce::Rectangle<int> VectorPage::readoutArea() const
{
    return juce::Rectangle<int> (140, 22).withPosition (on.getX() - Space::s12 - 140, vectorCard.getY() + PageLook::titleY - 11);
}

std::pair<juce::String, juce::String> VectorPage::oscWords (int osc) const
{
    const juce::String prefix (OscillatorIds::prefixes[(size_t) osc]);
    const auto choice = [this] (const juce::String& id)
    {
        auto* parameter = dynamic_cast<juce::AudioParameterChoice*> (processorRef.apvts.getParameter (id));
        return parameter != nullptr ? parameter->getCurrentChoiceName() : juce::String();
    };
    const auto* mode = processorRef.apvts.getRawParameterValue (prefix + "_mode");
    return { choice (prefix + "_mode"), mode != nullptr && OscMode::playsWavetable ((int) mode->load()) ? choice (prefix + "_table") : juce::String() };
}

void VectorPage::resized ()
{
    using namespace PageLook;
    const auto area = cards (getLocalBounds());
    // The pad's card is a square the page's height; the corners' cards and MOTION take the width left.
    vectorCard = area.withWidth (area.getHeight());
    pad.setBounds (vectorCard.withTrimmedTop (header));
    on.setBounds (switchIn (vectorCard));
    shape.setBounds (vectorCard.getX() + inset + titleWidth ("VECTOR") + Space::s16, vectorCard.getY() + titleY - 11, menuWidth (shape.getComboBox()), 22);

    auto side = area.withTrimmedLeft (vectorCard.getWidth() + gap);
    constexpr int motionHeight = 154;
    motionCard = side.removeFromBottom (motionHeight);
    side.removeFromBottom (gap);

    // A card per corner, two in a row (a last odd one takes the row), sharing the height that MOTION leaves.
    const auto shapeIndex = processorRef.getVectorShape();
    const auto count = VectorShape::cornerCount (shapeIndex);
    const auto rows = (count + 1) / 2;
    const auto cardHeight = (side.getHeight() - gap * (rows - 1)) / rows;
    const auto half = (side.getWidth() - gap) / 2;
    cornerCards.clear();
    for (int c = 0; c < VectorShape::maxCorners; ++c)
    {
        auto& menu = *cornerMenus[(size_t) c];
        auto& wave = *cornerWaves[(size_t) c];
        auto& link = openLinks[(size_t) c];
        auto* level = cornerLevels[(size_t) c].get();
        auto* power = cornerSwitches[(size_t) c].get();
        const auto used = c < count;
        const auto osc = processorRef.getVectorCorner (c);
        const auto missing = ! (osc >= 0 && osc < OscillatorIds::count && processorRef.isOscillatorShown (osc));
        menu.setVisible (used);
        wave.setVisible (used);
        link.setVisible (false);
        for (auto* control : { (juce::Component*) level, (juce::Component*) power })
            if (control != nullptr)
                control->setVisible (used && ! missing);
        if (! used)
            continue;

        const auto row = c / 2;
        const auto alone = count % 2 == 1 && c == count - 1;
        const auto card = juce::Rectangle<int> (side.getX() + (c % 2) * (half + gap), side.getY() + row * (cardHeight + gap),
                                                alone ? side.getWidth() : half, row == rows - 1 ? side.getBottom() - (side.getY() + row * (cardHeight + gap)) : cardHeight);
        menu.setTooltip (cornerName (shapeIndex, c) + " corner\nThe oscillator that sits there.");
        menu.setBounds (card.getX() + inset, card.getY() + titleY - 11, juce::jmin (card.getWidth() - 60, 120), 22);
        auto body = card.withTrimmedTop (header);
        CornerCard info { card, osc, {} };
        if (missing)
        {
            wave.getProperties().set ("foot", true);
            wave.setBounds (body);
            cornerCards.push_back (info);
            continue;
        }
        wave.getProperties().remove ("foot");
        if (power != nullptr)
            power->setBounds (switchIn (card));
        // A tall card: the picture over the words and LEVEL; a short one (five or six corners): LEVEL beside the picture.
        constexpr int dial = 41, levelRow = 78;
        const auto tall = body.getHeight() >= levelRow + 60;
        if (tall)
        {
            auto foot = body.removeFromBottom (levelRow + 2);
            wave.setBounds (body);
            if (level != nullptr)
            {
                styleDial (*level, dial, 16.7f, nameSize, 3);
                placeDial (*level, foot.getRight() - 38, foot.getY() + 33, dial, 50);
            }
            info.words = juce::Rectangle<int> (foot.getX() + inset, foot.getY() + 12, foot.getWidth() - 84, 32); // off-grid
            link.setVisible (true);
            link.setBounds (info.words.getX(), info.words.getBottom() + 2, link.preferredWidth(), QuietLink::height);
        }
        else
        {
            auto beside = body.removeFromRight (74); // off-grid
            wave.setBounds (body.withTrimmedBottom (Space::s12));
            if (level != nullptr)
            {
                styleDial (*level, dial, 16.7f, nameSize, 3);
                placeDial (*level, beside.getCentreX(), beside.getY() + 34, dial, 50);
            }
        }
        cornerCards.push_back (info);
    }

    path.setBounds (switchIn (motionCard));
    const auto line = motionCard.getY() + titleY - 11;
    pathShapes.setBounds (motionCard.getX() + inset + titleWidth ("MOTION") + Space::s16, line, menuWidth (pathShapes), 22);
    sync.setBounds (pathShapes.getRight() + Space::s8, line + 1, sync.quietWidth(), 20);
    constexpr int motionDial = 47;
    const auto step = (float) (motionCard.getWidth() - 2 * 44) / 4.0f; // off-grid
    KnobControl* const knobs[] { &x, &y, &rate, &drift, &driftRate };
    for (int i = 0; i < 5; ++i)
    {
        styleDial (*knobs[i], motionDial, 17.8f, nameSize, 4);
        placeDial (*knobs[i], motionCard.getX() + 44 + juce::roundToInt (step * (float) i), motionCard.getY() + 85, motionDial, 78);
    }
    styleDial (division, motionDial, 16.0f, nameSize, 4);
    division.setBounds (rate.getBounds());
}

void VectorPage::updateCornerControls ()
{
    for (int c = 0; c < VectorShape::maxCorners; ++c)
    {
        const auto osc = juce::jlimit (0, OscillatorIds::count - 1, processorRef.getVectorCorner (c));
        if (cornerOsc[(size_t) c] == osc && cornerLevels[(size_t) c] != nullptr)
            continue;

        cornerOsc[(size_t) c] = osc;
        const auto prefix = juce::String (OscillatorIds::prefixes[(size_t) osc]);
        const auto oscColour = IlanaTheme::oscColour (osc);
        cornerLevels[(size_t) c] = std::make_unique<KnobControl> (processorRef.apvts, prefix + "_level", "LEVEL", oscColour, false);
        cornerSwitches[(size_t) c] = std::make_unique<ToggleControl> (processorRef.apvts, prefix + "_on", "ON");
        PageLook::styleSwitch (*cornerSwitches[(size_t) c]);
        const auto tip = "OSC " + juce::String (osc + 1) + " level and on switch\nThe same controls as its card on PLAY.";
        cornerLevels[(size_t) c]->setTooltip (tip);
        addChildComponent (*cornerLevels[(size_t) c]);
        addChildComponent (*cornerSwitches[(size_t) c]);
    }
}

void VectorPage::fitShapeToPatch ()
{
    if (processorRef.getVectorShape() != VectorShape::square)
        return;
    for (int c = 0; c < 4; ++c)
        if (processorRef.getVectorCorner (c) != c)
            return;

    std::vector<int> shown;
    for (int osc = 0; osc < OscillatorIds::count; ++osc)
        if (processorRef.isOscillatorShown (osc))
            shown.push_back (osc);
    if (shown.size() < 2 || shown.size() == 4)
        return;

    const auto fitted = shown.size() == 2 ? VectorShape::slider : shown.size() == 3 ? VectorShape::triangle
                      : shown.size() == 5 ? VectorShape::pentagon : VectorShape::hexagon;
    processorRef.performEdit ("Vector shape", [this, fitted, shown]
    {
        const auto write = [this] (const juce::String& id, float value)
        {
            if (auto* parameter = processorRef.apvts.getParameter (id))
            {
                parameter->beginChangeGesture();
                HandEdit::set (*parameter, parameter->convertTo0to1 (value));
                parameter->endChangeGesture();
            }
        };
        write ("vec_shape", (float) fitted);
        const char* ids[] { "vec_a", "vec_b", "vec_c", "vec_d", "vec_e", "vec_f" };
        for (size_t c = 0; c < shown.size(); ++c)
            write (ids[c], (float) shown[c]);
        // The point at the shape's balance, where every corner sounds.
        const auto centre = VectorShape::balance (fitted);
        write ("vec_x", centre.x);
        write ("vec_y", centre.y);
    });
}

float VectorPage::readParam (const juce::String& id) const
{
    const auto* value = processorRef.apvts.getRawParameterValue (id);
    return value != nullptr ? value->load() : 0.0f;
}

void VectorPage::timerCallback ()
{
    if (! isVisible())
        return;

    // A corner menu names an oscillator the patch hasn't added as such
    // (the pad's caption says "none"; UI review 9, I9-17).
    auto shown = 0;
    for (int osc = 0; osc < OscillatorIds::count; ++osc)
    {
        shown |= processorRef.isOscillatorShown (osc) ? 1 << osc : 0;
        // (A switched-off oscillator is a different menu text: bit 8 up.)
        shown |= processorRef.isOscillatorShown (osc) && readParam (juce::String (OscillatorIds::prefixes[(size_t) osc]) + "_on") < 0.5f ? 1 << (osc + 8) : 0;
    }

    // (The shape and the corners' picks: a change relayouts the corner rows.)
    auto corners = (juce::int64) processorRef.getVectorShape();
    for (int corner = 0; corner < VectorShape::maxCorners; ++corner)
        corners = corners * 16 + processorRef.getVectorCorner (corner) + 1;
    if (corners != cornerKey)
    {
        cornerKey = corners;
        updateCornerControls();
        resized();
    }

    if (shown != shownOscillators)
    {
        shownOscillators = shown;
        resized(); // (a corner row with no oscillator folds to its menus)
        for (auto& corner : cornerMenus)
        {
            auto& box = corner->getComboBox();
            const auto selected = box.getSelectedId();
            for (int osc = 0; osc < OscillatorIds::count; ++osc)
            {
                // Worded as the pad's corners and every label: "OSC 4: none", "OSC 3: off" (V12-8).
                box.changeItemText (osc + 1, "OSC " + juce::String (osc + 1) + ((shown >> osc) & 1 ? ((shown >> (osc + 8)) & 1 ? ": off" : "") : ": none"));
                // A corner can't sound an oscillator that isn't there: the
                // choice is greyed unless it is already the corner's (V11-25).
                box.setItemEnabled (osc + 1, ((shown >> osc) & 1) != 0 || osc + 1 == selected);
            }
            box.setSelectedId (selected, juce::dontSendNotification);
        }
    }

    for (auto& corner : cornerMenus)
    {
        const auto id = corner->getComboBox().getSelectedId();
        if (id >= 1 && id <= OscillatorIds::count)
            PageLook::setMenuColour (corner->getComboBox(), IlanaTheme::oscColour (id - 1));
    }

    const auto active = readParam ("vec_on") > 0.5f;
    if (const auto alpha = active ? 1.0f : FilterColours::offAlpha; pad.getAlpha() != alpha)
        pad.setAlpha (alpha);
    effectRules.apply();

    // The corners' LEVEL rings and switches dim with the card; a LEVEL also while its oscillator is off.
    for (int c = 0; c < VectorShape::maxCorners; ++c)
        if (auto* level = cornerLevels[(size_t) c].get(); level != nullptr && cornerSwitches[(size_t) c] != nullptr)
        {
            const auto oscOn = readParam (juce::String (OscillatorIds::prefixes[(size_t) cornerOsc[(size_t) c]]) + "_on") > 0.5f;
            const auto alpha = ! active ? FilterColours::offAlpha : oscOn ? 1.0f : IlanaTheme::dimmedAlpha;
            if (level->getAlpha() != alpha)
                level->setAlpha (alpha);
            if (const auto switchAlpha = active ? 1.0f : FilterColours::offAlpha; cornerSwitches[(size_t) c]->getAlpha() != switchAlpha)
                cornerSwitches[(size_t) c]->setAlpha (switchAlpha);
        }

    // PATH RATE in Hz, or as a note value while SYNC is on; the shape menu names the path's shape.
    const auto synced = readParam ("vec_sync") > 0.5f;
    if (rate.isVisible() == synced)
    {
        rate.setVisible (! synced);
        division.setVisible (synced);
    }
    if (const auto matched = matchedPathShape(); pathShapes.getSelectedId() != matched)
        pathShapes.setSelectedId (matched, juce::dontSendNotification);

    if (shownActive != active)
    {
        shownActive = active;
        repaint();
    }
    // The readout and the corners' words follow what they say.
    const auto live = processorRef.getVectorPosition();
    if (const auto spot = juce::roundToInt (live.x * 100.0f) * 1000 + juce::roundToInt (live.y * 100.0f); spot != shownSpot)
    {
        shownSpot = spot;
        repaint (readoutArea());
    }
    juce::String words;
    for (const auto& corner : cornerCards)
        if (corner.osc >= 0 && ! corner.words.isEmpty())
        {
            const auto lines = oscWords (corner.osc);
            words << lines.first << lines.second << ";";
        }
    if (words != shownWords)
    {
        shownWords = words;
        for (const auto& corner : cornerCards)
            repaint (corner.words);
    }
    for (auto& link : openLinks)
        if (const auto alpha = active ? 1.0f : FilterColours::offAlpha; link.getAlpha() != alpha)
            link.setAlpha (alpha);
}
