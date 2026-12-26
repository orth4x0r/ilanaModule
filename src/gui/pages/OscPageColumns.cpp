#include <set>
#include "OscPage.h"

// PLAY's oscillators side by side (ilana 2026-12-23, picking the "Side by side" picture): one column each, its name and
// type on top, the picture edge to edge, what shapes this type of sound under it, then the same two rows of knobs on
// every column. What is off is a quiet "+ Warp 2"; everything a column leaves out is in its "..." menu, and "All
// controls" opens the oscillator's wide card over the page (OscFullView). Three columns fit; more scroll sideways.

using namespace IlanaTheme;

namespace
{
    // Every column's measures, in design pixels from its top (the picture's own numbers).
    constexpr int pictureY = 32, pictureH = 118, stripH = 24, zoneY = 160, zoneH = 82, rowH = 24, zoneRows = 3, linkRowY = 214;
    constexpr int knobRow1 = 260, knobRow2 = 324, smallKnobY = 177;
    constexpr float firstCentre = 36.0f, centreStep = 67.3f, smallFirst = 32.0f, smallStep = 52.6f;
    constexpr int bigDial = 39, smallDial = 33, bigCell = 66, smallCell = 52, noteW = 110;
    constexpr float nameText = 12.9f, smallNameText = 12.6f, valueText = 16.7f, smallValueText = 15.0f, menuText = 15.3f, titleMenuText = 15.8f;

    void styleKnob (KnobControl& knob, bool small)
    {
        knob.setPackedDial ((float) (small ? smallDial : bigDial));
        knob.setPackedNameSize (small ? smallNameText : nameText);
        knob.setPackedValueSize (small ? smallValueText : valueText);
        knob.setPackedValueRoom (Space::s12);
        knob.setCalmName (small ? 3 : 4);
    }

    void styleMenu (ComboControl& menu, const juce::String& name, float size, bool bold)
    {
        menu.setPackedMenu (true);
        menu.setLabelText (name);
        auto& box = menu.getComboBox();
        auto& properties = box.getProperties();
        properties.set ("textPrefix", name);
        properties.set ("bare", true);
        properties.set ("calmName", true);
        properties.set ("boldValue", bold);
        properties.set ("packedMenuSize", size);
        properties.set ("packedNameSize", nameText);
        box.repaint();
    }

    // The knob's own box for a dial centred on (cx, cy).
    juce::Rectangle<int> dialCell (float cx, int cy, bool small)
    {
        const auto width = small ? smallCell : bigCell, dial = small ? smallDial : bigDial;
        return KnobControl::packedBoundsFor ({ juce::roundToInt (cx) - width / 2, cy - dial / 2, width, dial + (small ? 20 : 22) });
    }
}

// The controls in the columns' style. Runs after applyCardStyle and the type's own names (updateModeVisibility).
void OscPage::applyColumnStyle (int index)
{
    auto& osc = *controls[(size_t) index];
    auto& phys = *physical[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const auto kind = kindOf (index);
    const auto tint = oscColour (index);

    for (auto* knob : { &osc.level, &osc.egOut, &osc.pan, &osc.semi, &osc.fine, &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread, &osc.grainSpread })
        styleKnob (*knob, false);
    for (auto* knob : { &osc.ratio, &osc.fixedHz, &osc.feedback })
        styleKnob (*knob, false);
    for (auto* knob : { &osc.sampleStart, &osc.sampleEnd, &osc.sampleFadeIn, &osc.sampleFadeOut, &osc.sampleRoot,
                        &osc.grainPosition, &osc.grainScan, &osc.grainSize, &osc.grainDensity, &osc.grainSpray })
        styleKnob (*knob, true);
    for (const auto& [suffix, component] : physicalLookup[(size_t) index])
        if (auto* knob = dynamic_cast<KnobControl*> (component))
            styleKnob (*knob, true);
    osc.egOut.setLabelText ("LEVEL");
    osc.stringDecay.setLabelText ("RING");
    phys.hardness.setLabelText ("HARD");
    phys.excitePos.setLabelText ("POSITION");

    osc.on.getButton().getProperties().set ("switchHeight", 12.0f);
    for (auto* amount : { &osc.warpAmt, &osc.spectralAmt, &osc.warp2Amt })
        amount->setLabelText ({});

    styleMenu (osc.mode, {}, menuText, false);
    styleMenu (osc.warp, "WARP", menuText, true);
    styleMenu (osc.spectral, "SPECTRAL", menuText, true);
    styleMenu (osc.warp2, "WARP 2", menuText, true);
    styleMenu (osc.scale, "SCALE", menuText, true);
    styleMenu (osc.scaleRoot, {}, menuText, true);
    styleMenu (osc.chord, "CHORD", menuText, true);
    styleMenu (osc.tune, "TUNING", menuText, true);
    styleMenu (osc.feedbackType, "TYPE", menuText, true);
    styleMenu (osc.excite, {}, titleMenuText, true);
    styleMenu (osc.table, {}, titleMenuText, true);

    auto& sampleName = pieces.sampleNameButton.getProperties();
    sampleName.set ("bare", true);
    sampleName.set ("calmName", true);
    sampleName.set ("boldValue", true);
    sampleName.set ("packedMenuSize", titleMenuText);

    for (auto* toggle : { &osc.sampleLoop, &osc.sampleReverse, &osc.grainFreeze, &osc.grainLive, &phys.slap })
    {
        auto& properties = toggle->getButton().getProperties();
        properties.set ("switch", true);
        properties.remove ("pill");
        toggle->setBareSwitch (false);
        toggle->setPackedName (ToggleControl::NamePlace::right);
        toggle->setRightNameSize (nameText);
        toggle->setSwitchColour (tint);
    }

    // The picture runs edge to edge; a sample keeps its handles, ruler and zoom (not compact).
    auto& wave = waveDisplay (index);
    wave.setSlim (kind == Kind::wavetable || kind == Kind::fm);
    wave.setColumn (true);

    for (auto* picture : std::initializer_list<juce::Component*> { &pieces.stringView, &pieces.opEnvGraph, &pieces.modal->modesPicture })
        picture->getProperties().set ("well", "flat");
}

// The columns, and what adds one: the free places while there are fewer than three, a "+" in the last header after.
void OscPage::layoutColumns()
{
    cards.clear();
    const auto shown = shownList();
    // Every column a wavetable with nothing added: two lines of links are enough, and the third is the pictures'.
    pictureGrow = ! shown.empty() && std::all_of (shown.begin(), shown.end(), [this] (int osc)
    {
        const juce::String prefix (OscillatorIds::prefixes[(size_t) osc]);
        const auto off = [&] (const char* suffix) { return readChoice (prefix + suffix) == 0; };
        return kindOf (osc) == Kind::wavetable && off ("_warp") && off ("_spectral") && off ("_warp2") && off ("_scale") && off ("_chord");
    }) ? rowH : 0;
    for (size_t i = 0; i < shown.size(); ++i)
    {
        CardGeometry card;
        card.osc = shown[i];
        card.kind = kindOf (shown[i]);
        card.bounds = { (int) i * columnPitch, 0, columnWidth, getHeight() };
        layoutColumn (card);
        cards.push_back (card);
    }
    for (auto& item : scrubbers)
        item.setBounds ({});

    const auto free = canAdd() && (int) shown.size() < columnsInView;
    dropTile.setVisible (free);
    addButton.setVisible (free);
    addFmButton.setVisible (free);
    addArea = {};
    if (free)
    {
        for (int i = 0; i < OscillatorIds::count; ++i)
            if (! processorRef.isOscillatorShown (i))
            {
                addButton.setLabel ("+  ADD OSC " + juce::String (i + 1));
                break;
            }
        for (auto* button : { &addButton, &addFmButton })
        {
            if (button->getParentComponent() != &dropTile)
                dropTile.addAndMakeVisible (button);
            button->setSolid (true);
        }
        addArea = { (int) shown.size() * columnPitch, 0, columnWidth, getHeight() };
        dropTile.setBounds (addArea);
        constexpr int buttonW = 150, buttonH = 32;
        const auto top = getHeight() / 2 - buttonH - Space::s12;
        addButton.setBounds ((columnWidth - buttonW) / 2, top, buttonW, buttonH);
        addFmButton.setBounds ((columnWidth - buttonW) / 2, top + buttonH + Space::s8, buttonW, buttonH);
        dropTile.setCaptionTop (top + 2 * buttonH + Space::s16);
    }

    const auto plus = canAdd() && ! free && ! cards.empty();
    plusButton.setVisible (plus);
    if (plus)
        plusButton.setBounds (juce::Rectangle<int> (20, 20).withCentre ({ cards.back().bounds.getRight() - 72, cards.back().bounds.getY() + 17 }));

    stripArea = {};
    stripPanels.clear();
}

void OscPage::layoutColumn (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& phys = *physical[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
    const auto x = card.bounds.getX(), y = card.bounds.getY(), w = card.bounds.getWidth();
    const auto left = x + Space::s12, right = x + w - Space::s12;

    std::vector<juce::Component*> placed;
    const auto place = [&placed] (juce::Component& item, juce::Rectangle<int> area)
    {
        item.setBounds (area);
        placed.push_back (&item);
    };
    const auto natural = [] (ComboControl& menu) { return IlanaLookAndFeel::bareNaturalWidth (menu.getComboBox()); };
    const auto big = [&] (KnobControl& knob, int column, int centreY) { place (knob, dialCell ((float) x + firstCentre + centreStep * (float) column, centreY, false)); };

    // The header: OSC n, its type, "..." and the switch.
    card.header = card.bounds.withHeight (pictureY);
    const auto headY = y + 17;
    const auto nameW = juce::GlyphArrangement::getStringWidthInt (juce::Font (columnTitleFont()), "OSC " + juce::String (index + 1));
    const auto typeX = left + nameW + Space::s16;
    place (osc.on, juce::Rectangle<int> (26, 15).withCentre ({ x + w - 22, headY }));
    place (pieces.moreButton, juce::Rectangle<int> (22, 20).withCentre ({ x + w - 49, headY }));
    place (osc.mode, { typeX, headY - 11, juce::jmin (natural (osc.mode), x + w - 84 - typeX), 22 });
    card.statusArea = {}; // (its FM routes: the "..." menu, the type's tooltip and the FM page)

    // The picture, edge to edge; a type whose picture has no name of its own gets a line for it on top.
    // (An operator on its Operator Env has no unison: its picture takes that row's height and the rest stands lower.)
    const auto opEnv = card.kind == Kind::fm && OscRole::usesOperatorEg (processorRef, index);
    const auto lower = opEnv && ! unisonShown (index) ? knobRow2 - knobRow1 : 0;
    const auto taller = pictureGrow; // (what no column in the row needs under its picture is the pictures')
    card.well = { x, y + pictureY, w, pictureH + lower + taller };
    const auto strip = card.well.withHeight (stripH);
    const auto under = card.well.withTrimmedTop (stripH);
    const auto titleMenu = [&] (juce::Component& menu, int width) { place (menu, { left, strip.getY() + 1, juce::jmin (width, right - left), 22 }); };

    std::vector<QuietLink*> links;
    const auto link = [&] (int slot, const juce::String& text, const juce::String& tip, std::function<void()> action)
    {
        auto& item = pieces.links[(size_t) slot];
        item.setText (text);
        item.setTooltip (tip);
        item.onClick = std::move (action);
        links.push_back (&item);
    };
    // A link to a menu that is Off: picking from it turns it on, and the link becomes the menu.
    const auto menuLink = [&] (int slot, ComboControl& menu, const juce::String& text, const juce::String& tip)
    {
        link (slot, text, tip, [&menu] { menu.getComboBox().showPopup(); });
    };
    // Counts what the wide card holds and the column doesn't: call it with what the type's own knobs have been placed;
    // later is what still comes on this line. (The shared rows come last. A grain has no SPREAD: STEREO stands there.)
    const auto moreLink = [&] (std::initializer_list<juce::Component*> later)
    {
        std::set<juce::Component*> shown (placed.begin(), placed.end());
        shown.insert ({ &osc.semi, &osc.fine, &osc.pan, &osc.level, &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread, &osc.grainSpread });
        shown.insert (later.begin(), later.end());
        std::set<juce::Component*> hidden;
        for (const auto& slot : slotsFor (index))
            if (shown.count (slot.item) == 0)
                hidden.insert (slot.item);
        const auto count = (int) hidden.size();
        link (5, juce::String (count) + " more", "The rest of this oscillator's controls, all on one card", [this, index] { openAllControls (index); });
    };
    // Lays links along a line; returns where the next thing goes. (A menu that is off waits under its link, so its list opens there.)
    const std::array<ComboControl*, 5> linkMenus { &osc.warp, &osc.spectral, &osc.warp2, &osc.scale, &osc.chord };
    const auto linkSlot = [&] (QuietLink* item) { return (int) (item - pieces.links.data()); };
    const auto lay = [&] (const std::vector<QuietLink*>& items, int fromX, int centreY)
    {
        for (auto* item : items)
        {
            const juce::Rectangle<int> area (fromX, centreY - QuietLink::height / 2, item->preferredWidth(), QuietLink::height);
            place (*item, area);
            if (const auto slot = linkSlot (item); slot < (int) linkMenus.size())
                linkMenus[(size_t) slot]->setBounds (area);
            fromX = area.getRight() + Space::s12;
        }
        return fromX;
    };
    const auto widthOf = [] (const std::vector<QuietLink*>& items)
    {
        auto total = -Space::s12;
        for (const auto* item : items)
            total += item->preferredWidth() + Space::s12;
        return total;
    };
    const auto scaleOn = readChoice (prefix + "_scale") != 0, chordOn = readChoice (prefix + "_chord") != 0;
    // SCALE (with its root) and CHORD on one line, whichever is on; the other is its link.
    const auto scaleChordLine = [&] (int fromX, int centreY, bool scale)
    {
        auto at = fromX;
        const auto menu = [&] (ComboControl& control, int most)
        {
            const auto width = juce::jmin (natural (control), most);
            place (control, { at, centreY - 11, width, 22 });
            at += width + Space::s8;
        };
        links.clear();
        if (scale && scaleOn)
        {
            menu (osc.scale, 108);
            menu (osc.scaleRoot, 34);
        }
        else if (scale)
            menuLink (3, osc.scale, "Scale", "SCALE: keep this oscillator's notes in a scale");
        if (chordOn)
            menu (osc.chord, juce::jmax (40, right - at));
        else
            menuLink (4, osc.chord, "Chord", "CHORD: play a chord from every key");
        at = lay (links, at, centreY);
        links.clear();
        return at;
    };

    const auto zone = y + zoneY + lower + taller;
    switch (card.kind)
    {
        case Kind::wavetable:
        {
            place (waveDisplay (index), card.well);

            struct Stage { ComboControl* menu; KnobControl* amount; const char* suffix; const char* text; const char* tip; };
            const Stage stages[] { { &osc.warp, &osc.warpAmt, "_warp", "Warp", "WARP: bend, sync or fold the cycle" },
                                   { &osc.spectral, &osc.spectralAmt, "_spectral", "Spectral", "SPECTRAL: reshape the harmonics" },
                                   { &osc.warp2, &osc.warp2Amt, "_warp2", "Warp 2", "WARP 2: a second warp after the first" } };
            std::vector<const Stage*> active;
            for (int s = 0; s < 3; ++s)
                if (readChoice (prefix + stages[s].suffix) != 0)
                    active.push_back (&stages[s]);
                else
                    menuLink (s, *stages[s].menu, stages[s].text, stages[s].tip);

            const auto stageLinks = links;
            links.clear();
            auto lastLinks = links;
            if (! scaleOn && ! chordOn)
            {
                menuLink (3, osc.scale, "Scale", "SCALE: keep this oscillator's notes in a scale");
                menuLink (4, osc.chord, "Chord", "CHORD: play a chord from every key");
                lastLinks = links;
            }
            auto oneLine = stageLinks;
            oneLine.insert (oneLine.end(), lastLinks.begin(), lastLinks.end());
            // One line where it fits; two while there is room for them, so WARP stands level with the next column's.
            const auto used = (int) active.size() + (scaleOn || chordOn ? 1 : 0), room = zoneRows - taller / rowH;
            const auto fits = widthOf (oneLine) <= right - left && (used + 2 > room || stageLinks.empty() || lastLinks.empty());
            const auto rows = used + (oneLine.empty() ? 0 : fits || stageLinks.empty() || lastLinks.empty() ? 1 : 2);
            const auto pitch = juce::jmin (rowH, zoneH / juce::jmax (1, rows));
            auto centreY = zone + 7;

            // (The bars share one left edge: past the longest menu, and never before the picture's 150.)
            auto barX = 150;
            for (const auto* stage : active)
                barX = juce::jmax (barX, juce::jmin (178, Space::s12 + natural (*stage->menu) + Space::s8));
            for (const auto* stage : active)
            {
                place (*stage->menu, { left, centreY - 11, barX - Space::s8 - Space::s12, 22 });
                const auto from = x + barX - KnobControl::barInset;
                place (*stage->amount, { from, centreY - 11, right - from, 22 });
                stage->amount->setBar ((float) (226 - barX));
                centreY += pitch;
            }
            if (scaleOn || chordOn)
            {
                scaleChordLine (left, centreY, true);
                centreY += pitch;
            }
            if (fits)
                lay (oneLine, left, centreY);
            else
            {
                lay (stageLinks, left, centreY);
                lay (lastLinks, left, centreY + (stageLinks.empty() ? 0 : pitch));
            }
            break;
        }

        case Kind::fm:
        {
            if (opEnv)
            {
                titleMenu (osc.table, natural (osc.table));
                place (pieces.opEnvGraph, under);
            }
            else
                place (waveDisplay (index), card.well);

            const auto tuning = OscRole::tuning (processorRef, index);
            auto column = 0;
            if (tuning != OscTuning::Semitones)
                big (tuning == OscTuning::Ratio ? osc.ratio : osc.fixedHz, column++, y + smallKnobY + lower + 4);
            big (osc.feedback, column++, y + smallKnobY + lower + 4);
            const auto menuX = x + juce::roundToInt (firstCentre + centreStep * (float) column) - 26;
            place (osc.tune, { menuX, zone, right - menuX, 22 });
            place (osc.feedbackType, { menuX, zone + rowH, right - menuX, 22 });
            scaleChordLine (menuX, zone + 2 * rowH + 11, column < 2);
            break;
        }

        case Kind::physical:
        {
            if (isModalEngine (index))
                place (pieces.modal->modesPicture, under);
            else if (isElectric (index))
                place (waveDisplay (index), under);
            else
                place (pieces.stringView, under);
            titleMenu (osc.excite, natural (osc.excite));

            // The five that change this instrument most, in the order they are reached for.
            const auto excite = readChoice (prefix + "_excite");
            const auto unison = juce::roundToInt (readFloat (prefix + "_unison"));
            juce::StringArray offered;
            for (const auto& row : physicalControlRows (excite))
                for (const auto& spec : row.second)
                    if (juce::String (spec.suffix) != "_excite" && physicalLookup[(size_t) index].count (spec.suffix) > 0)
                        offered.addIfNotAlreadyThere (spec.suffix);
            auto shownKnobs = 0;
            for (const auto* suffix : { "_bow_pressure", "_bow_speed", "_fb_gain", "_fb_distance", "_ep_distance", "_ep_position", "_string_excite_pos", "_string_pick_hardness",
                                        "_hammer_hard", "_string_decay", "_string_damp", "_modal_size", "_modal_scale", "_damper", "_string_stiffness", "_string_sustain", "_register" })
                if (shownKnobs < 5 && offered.contains (suffix) && physicalKnobApplies (excite, suffix, unison))
                    if (auto* knob = dynamic_cast<KnobControl*> (physicalLookup[(size_t) index][suffix]))
                        place (*knob, dialCell ((float) x + smallFirst + smallStep * (float) shownKnobs++, y + smallKnobY, true));

            links.clear();
            moreLink ({ &osc.chord });
            const auto at = lay (links, left, y + linkRowY + 10);
            scaleChordLine (at, y + linkRowY + 10, false);
            break;
        }

        case Kind::sample:
        case Kind::grain:
        {
            // (A sample's zoom and PLAY stand on the name's line, so its picture is the whole well.)
            const auto grain = card.kind == Kind::grain;
            place (waveDisplay (index), grain ? under : card.well);
            titleMenu (pieces.sampleNameButton, juce::jmin (grain ? w : w - 130, IlanaLookAndFeel::bareNaturalWidth (pieces.sampleNameButton)));
            pieces.sampleNameButton.toFront (false);
            const std::array<KnobControl*, 5> knobs = grain ? std::array<KnobControl*, 5> { &osc.grainPosition, &osc.grainScan, &osc.grainSize, &osc.grainDensity, &osc.grainSpray }
                                                            : std::array<KnobControl*, 5> { &osc.sampleStart, &osc.sampleEnd, &osc.sampleFadeIn, &osc.sampleFadeOut, &osc.sampleRoot };
            for (int i = 0; i < 5; ++i)
                place (*knobs[(size_t) i], dialCell ((float) x + smallFirst + smallStep * (float) i, y + smallKnobY, true));

            auto at = left - 2;
            const auto toggle = [&] (ToggleControl& item, const juce::String& name)
            {
                const auto width = 28 + 5 + juce::GlyphArrangement::getStringWidthInt (juce::Font (font (nameText)), name) + 3;
                place (item, { at, y + linkRowY, width, 20 });
                at += width + Space::s8;
            };
            if (grain)
            {
                toggle (osc.grainFreeze, "FREEZE");
                if (IlanaSynthAudioProcessor::isEffectBuild)
                    toggle (osc.grainLive, "LIVE");
                links.clear();
                const auto scaleToo = ! IlanaSynthAudioProcessor::isEffectBuild && ! chordOn && ! scaleOn;
                moreLink ({ &osc.chord, scaleToo ? &osc.scale : &osc.chord });
                at = lay (links, at, y + linkRowY + 10);
                scaleChordLine (at, y + linkRowY + 10, scaleToo);
            }
            else
            {
                toggle (osc.sampleLoop, "LOOP");
                toggle (osc.sampleReverse, "REVERSE");
                links.clear();
                moreLink ({});
                lay (links, at, y + linkRowY + 10);
            }
            break;
        }

        case Kind::live:
            place (waveDisplay (index), card.well.withBottom (y + linkRowY + QuietLink::height));
            card.well = waveDisplay (index).getBounds();
            break;
    }

    // The two rows every column shares.
    auto& level = opEnv ? osc.egOut : osc.level;
    if (card.kind == Kind::live)
    {
        big (osc.pan, 2, y + knobRow1);
        big (level, 3, y + knobRow1);
    }
    else
    {
        // (A wavetable tuned as a ratio or in Hz has no SEMI: what tunes it stands there. An operator's is under its picture.)
        const auto tuning = card.kind == Kind::wavetable ? OscRole::tuning (processorRef, index) : OscTuning::Semitones;
        big (tuning == OscTuning::Ratio ? osc.ratio : tuning == OscTuning::Fixed ? osc.fixedHz : osc.semi, 0, y + knobRow1 + lower);
        big (osc.fine, 1, y + knobRow1 + lower);
        big (osc.pan, 2, y + knobRow1 + lower);
        big (level, 3, y + knobRow1 + lower);
        if (lower == 0)
        {
            big (osc.unison, 0, y + knobRow2);
            big (osc.detune, 1, y + knobRow2);
            big (osc.uniBlend, 2, y + knobRow2);
            big (card.kind == Kind::grain ? osc.grainSpread : osc.spread, 3, y + knobRow2);
        }
    }
    juce::ignoreUnused (phys);

    // (Out of sight, but their lists open where they stand: the "..." menu's.)
    for (auto* button : { static_cast<juce::Component*> (&pieces.sampleExportButton), static_cast<juce::Component*> (bounceButtons[(size_t) index].get()), static_cast<juce::Component*> (&loadButton (index)) })
        button->setBounds (pieces.moreButton.getBounds());

    for (auto* component : componentsOf (index))
        component->setVisible (std::find (placed.begin(), placed.end(), component) != placed.end());
}

void OscPage::paintColumn (juce::Graphics& g, const CardGeometry& card) const
{
    const auto index = card.osc;
    if (! g.clipRegionIntersects (card.bounds))
        return;
    // (Off: each colour part of the way to the ground, instead of a see-through layer on every frame.)
    const auto shade = [strength = isOff (index) ? 0.55f : 1.0f] (juce::Colour colour) { return Ui::bg.interpolatedWith (colour, strength); };
    g.setColour (shade (Ui::panel));
    g.fillRoundedRectangle (card.bounds.toFloat(), 11.0f);
    g.setColour (shade (Ui::well));
    g.fillRect (card.well);
    if (const auto& note = aux[(size_t) index]->bodyNote; note.isNotEmpty())
    {
        g.setColour (shade (Ui::text2));
        g.setFont (font (TextSize::label));
        drawFitted (g, note, bodyNoteArea (card), juce::Justification::centredRight, 1);
    }
    g.setColour (shade (oscColour (index)));
    g.setFont (columnTitleFont());
    drawFitted (g, "OSC " + juce::String (index + 1), juce::Rectangle<int> (card.bounds.getX() + Space::s12, card.bounds.getY() + 5, 60, 24), juce::Justification::centredLeft, 1);
}

// The body a Physical column's string rings in, at the right of the instrument's line.
juce::Rectangle<int> OscPage::bodyNoteArea (const CardGeometry& card)
{
    return juce::Rectangle<int> (card.well.getX(), card.well.getY(), card.well.getWidth() - Space::s12, stripH).removeFromRight (noteW);
}

void OscPage::updateBodyNote (int index)
{
    auto& pieces = *aux[(size_t) index];
    const auto string = isColumns() && kindOf (index) == Kind::physical && ! isModalEngine (index) && ! isElectric (index);
    const auto note = string ? pieces.stringView.instrumentNote() : juce::String();
    if (note == pieces.bodyNote)
        return;
    pieces.bodyNote = note;
    for (const auto& card : cards)
        if (card.osc == index)
            repaint (bodyNoteArea (card));
}

juce::FontOptions OscPage::columnTitleFont() { return font (19.1f, true); }

// "All controls": the oscillator's wide card over the page (PLAY shows it).
void OscPage::openAllControls (int osc)
{
    if (onAllControls != nullptr)
        onAllControls (osc);
}

QuietLink* OscPage::findLink (int osc, const juce::String& text)
{
    for (auto& link : aux[(size_t) osc]->links)
        if (link.isVisible() && link.getText().contains (text))
            return &link;
    return nullptr;
}

// The "+" of the last column (three oscillators or more): which type to add.
void OscPage::showAddMenu()
{
    juce::PopupMenu menu;
    menu.addSectionHeader ("ADD OSCILLATOR");
    for (const auto mode : OscRole::modeMenuOrder())
        menu.addItem (mode + 1, OscRole::modeName (mode));
    juce::Component::SafePointer<OscPage> safe (this);
    MenuLook::show (menu, menuOptions (&plusButton), [safe] (int result)
    {
        if (safe != nullptr && result > 0)
            safe->addOscillatorOfType (result - 1);
    });
}

// The "..." menu's entries for what a column leaves out: the table's or sample's tools, and the choices that have no
// room there (ENVELOPE, FILTER, UNISON MODE, FRAME BLEND), each with its list.
void OscPage::addColumnItems (juce::PopupMenu& menu, int index)
{
    const auto kind = kindOf (index);
    const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
    juce::Component::SafePointer<OscPage> safe (this);
    const auto item = [&menu, safe] (const juce::String& text, std::function<void (OscPage&)> action)
    {
        menu.addItem (text, [safe, action = std::move (action)] { if (safe != nullptr) action (*safe); });
    };

    item ("All controls...", [index] (OscPage& page) { page.openAllControls (index); });
    // (What the FM routes make of it: an operator's OUT or MOD, or who bends whom. It opens the FM page.)
    if (const auto role = OscRole::describeLong (processorRef, index); role.isNotEmpty() && FmOperatorInfo::hooks().openOperator != nullptr)
        item (role, [index] (OscPage&) { FmOperatorInfo::hooks().openOperator (index); });
    menu.addSeparator();

    const auto choices = [&] (const juce::String& title, const juce::String& id, const juce::StringArray& names, const std::vector<int>& values)
    {
        juce::PopupMenu list;
        const auto now = readChoice (id);
        auto current = juce::String();
        for (int i = 0; i < names.size(); ++i)
        {
            const auto value = values.empty() ? i : values[(size_t) i];
            if (value == now)
                current = names[i];
            list.addItem (names[i], true, value == now, [safe, id, value, title]
            {
                if (safe == nullptr)
                    return;
                if (auto* parameter = safe->processorRef.apvts.getParameter (id))
                    safe->processorRef.performEdit (title, [parameter, value]
                    {
                        parameter->beginChangeGesture();
                        HandEdit::set (*parameter, parameter->convertTo0to1 ((float) value));
                        parameter->endChangeGesture();
                    });
            });
        }
        MenuLook::addSubMenu (menu, title, list, current);
    };
    const auto namesOf = [] (ComboControl& control)
    {
        juce::StringArray names;
        for (int i = 0; i < control.getComboBox().getNumItems(); ++i)
            names.add (control.getComboBox().getItemText (i));
        return names;
    };
    const auto idsOf = [] (ComboControl& control)
    {
        std::vector<int> ids;
        for (int i = 0; i < control.getComboBox().getNumItems(); ++i)
            ids.push_back (control.getComboBox().getItemId (i) - 1);
        return ids;
    };
    auto& osc = *controls[(size_t) index];
    choices ("Envelope", prefix + "_amp_env", namesOf (osc.ampEnv), idsOf (osc.ampEnv));
    choices ("Filter", prefix + "_route", { "Auto", "Filter 1", "Filter 2", "Both", "None" },
             { FilterRoute::Default, FilterRoute::Filter1, FilterRoute::Filter2, FilterRoute::Both, FilterRoute::Direct });
    if (kind != Kind::live)
        choices ("Unison mode", prefix + "_uni_mode", namesOf (osc.uniMode), idsOf (osc.uniMode));
    if (kind == Kind::wavetable)
    {
        choices ("Between frames", prefix + "_frame_blend", namesOf (osc.frameBlend), idsOf (osc.frameBlend));
        choices ("Tuning", prefix + "_tune", namesOf (osc.tune), idsOf (osc.tune));
        // (The picture's own views: 2D and 3D are on it too.)
        const auto& wave = waveDisplay (index);
        static const char* const names[] { "2D", "3D", "Spectrum" };
        juce::PopupMenu views;
        for (int view = 0; view < 3; ++view)
            views.addItem (names[view], view != 1 || wave.canShowFrames(), wave.getColumnView() == view,
                           [safe, index, view] { if (safe != nullptr) safe->waveDisplay (index).setColumnView (view); });
        MenuLook::addSubMenu (menu, "Picture", views, names[juce::jlimit (0, 2, wave.getColumnView())]);
    }
    menu.addSeparator();

    if (kind == Kind::wavetable)
    {
        item ("Edit table...", [index] (OscPage& page) { page.openTableEditor (index); });
        item ("Load a sound as a table...", [index] (OscPage& page) { page.loadButton (index).triggerClick(); });
    }
    if (kind == Kind::sample || kind == Kind::grain)
        item ("Load a sample...", [index] (OscPage& page) { page.waveDisplay (index).showSampleMenu (page.aux[(size_t) index]->moreButton); });
    if (kind == Kind::sample && aux[(size_t) index]->sampleExportButton.isEnabled())
    {
        item ("Slice...", [index] (OscPage& page) { page.waveDisplay (index).showSliceMenu (page.aux[(size_t) index]->moreButton); });
        item ("Zones...", [index] (OscPage& page) { page.aux[(size_t) index]->sampleZonesButton.onClick(); });
        item ("Detect the root note", [index] (OscPage& page) { page.aux[(size_t) index]->sampleDetectButton.onClick(); });
        item ("Export as WAV...", [index] (OscPage& page) { page.showExportMenu (index); });
    }
    if (kind != Kind::live && ! (kind == Kind::fm && OscRole::usesOperatorEg (processorRef, index)))
        item ("Resample...", [index] (OscPage& page) { page.showBounceMenu (index); });
    if (canStepOctave (index, -1))
        item ("Octave down", [index] (OscPage& page) { page.stepOctave (index, -1); });
    if (canStepOctave (index, 1))
        item ("Octave up", [index] (OscPage& page) { page.stepOctave (index, 1); });
}
