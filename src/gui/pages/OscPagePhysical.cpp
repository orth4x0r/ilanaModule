#include "OscPage.h"

// A Physical card's panels (review 23), split from OscPage.cpp: layoutPhysicalPanels for the
// waveguide and modal exciters, and layoutModalEnginePanels for the Modal Engine (K3).
//
// K3, the Modal Engine: a Physical card playing it, laid out as the approved mock
// (ilana 2026-12-04, "Approve as drawn"): STRING in TONE's place with the
// string's part menu and its MODES count; EXCITER with its five tabs over the
// type icons and POSITION, GRIP, SPEED, HAMMER; PITCH, MIX and UNISON as on
// every Physical card. Under them MORPH TO (exciter B and EXC MORPH), BODY
// (its two parts, MORPH, SIZE, HOWL, SCALE, DAMPER) and the MODES picture.
// ADVANCED adds the EDIT row across the card: the card grows and the page
// scrolls, nothing else moves or shrinks.

void OscPage::layoutPhysicalPanels (CardGeometry& card)
{
        const auto index = card.osc;
        auto& osc = *controls[(size_t) index];
        auto& phys = *physical[(size_t) index];
        auto& pieces = *aux[(size_t) index];
        const juce::String prefix (OscillatorIds::prefixes[(size_t) index]);
        const auto excite = juce::roundToInt (readFloat (prefix + "_excite"));
        if (excite == 14)
        {
            layoutModalEnginePanels (card);
            return;
        }
        const auto electric = isElectric (index);
        const auto tint = oscColour (index);
        const auto resonance = juce::Colour (0xffe9724c), grey = juce::Colour (0xff8b8f99);
        const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
        const auto right = cols.x[3] + cols.w[3];
        const auto top = card.bounds.getY() + 28 - v2Top, lowY = top + physTopH + panelGap;

        card.rows = 0;
        card.well = {};

        const juce::Rectangle<int> tonePanel (cols.x[0], top, 156, physTopH);
        const juce::Rectangle<int> exciterPanel (cols.x[0] + 160, top, cols.w[0] - 160, physTopH);
        const auto pitchPanel = juce::Rectangle<int> (cols.x[1], top, cols.w[1], physTopH);
        const auto mixPanel = juce::Rectangle<int> (cols.x[2], top, cols.w[2], physTopH);
        const auto unisonPanel = juce::Rectangle<int> (cols.x[3], top, cols.w[3], physTopH);
        const juce::Rectangle<int> resPanel (cols.x[0], lowY, 156, physBottomH);
        // Which control goes where, from the exciter in use.
        const auto specs = physicalControlRows (excite);
        const auto& lookup = physicalLookup[(size_t) index];
        const auto find = [&] (const juce::String& suffix) -> juce::Component*
        {
            const auto found = lookup.find (suffix);
            return found != lookup.end() && processorRef.apvts.getParameter (prefix + suffix) != nullptr ? found->second : nullptr;
        };
        std::vector<KnobControl*> toneKnobs, exciterKnobs, moreKnobs;
        ToggleControl* slap = nullptr;
        const juce::StringArray toneSuffixes { "_string_decay", "_string_damp", "_string_stiffness" };
        for (const auto& spec : specs[0].second)
            if (auto* knob = dynamic_cast<KnobControl*> (find (spec.suffix)))
                (toneSuffixes.contains (spec.suffix) ? toneKnobs : moreKnobs).push_back (knob);
        for (const auto& spec : specs[1].second)
        {
            if (juce::String (spec.suffix) == "_string_slap")
                slap = dynamic_cast<ToggleControl*> (find (spec.suffix));
            else if (auto* knob = dynamic_cast<KnobControl*> (find (spec.suffix)))
                exciterKnobs.push_back (knob);
        }
        // (The mockup reads PICKUP right after the exciter's own knobs, before the amp's.)
        if (auto pickup = std::find (exciterKnobs.begin(), exciterKnobs.end(), &phys.pickup); pickup != exciterKnobs.end())
        {
            exciterKnobs.erase (pickup);
            const auto amp = std::find (exciterKnobs.begin(), exciterKnobs.end(), &phys.fbGain);
            exciterKnobs.insert (amp, &phys.pickup);
        }
        // (CLICK is the pickup's: it reads right after it.)
        if (auto click = std::find (exciterKnobs.begin(), exciterKnobs.end(), &phys.click); click != exciterKnobs.end())
        {
            exciterKnobs.erase (click);
            const auto pickup = std::find (exciterKnobs.begin(), exciterKnobs.end(), &phys.pickup);
            exciterKnobs.insert (pickup == exciterKnobs.end() ? pickup : pickup + 1, &phys.click);
        }

        // (A tine or reed, or Modal Piano, keeps only DAMPER under MORE, so MORE is one knob wide
        // and the picture takes the rest of the row: UI review 27 found DAMPER alone in a 270 px panel.)
        const auto narrowMore = electric || moreKnobs.size() <= 1;
        const auto moreX = cols.x[0] + 160;
        const juce::Rectangle<int> morePanel (moreX, lowY, narrowMore ? 62 : cols.w[0] - 160, physBottomH);
        // (MORE ends with EXCITER above it and STRING starts with PITCH: one line down the card, UI pass 2026-12-22.)
        const auto stringX = morePanel.getRight() + panelGap;
        const juce::Rectangle<int> stringPanel (stringX, lowY, right - stringX, physBottomH);

        card.panels.push_back ({ tonePanel, "TONE", {}, tint });
        card.panels.push_back ({ exciterPanel, "EXCITER", {}, tint });
        card.panels.push_back ({ pitchPanel, "PITCH", {}, tint });
        card.panels.push_back ({ mixPanel, "MIX", {}, tint });
        card.panels.push_back ({ unisonPanel, "UNISON", {}, tint });
        card.panels.push_back ({ resPanel, "RESONANCE", {}, resonance });
        card.panels.push_back ({ morePanel, "MORE", {}, grey });
        card.panels.push_back ({ stringPanel, "STRING", {}, tint });

        // TONE: RING TIME, DARKEN, STIFF in 46 px cells; the partials' strip under them, named at its left.
        {
            auto x = tonePanel.getX() + 7;
            for (auto* knob : toneKnobs)
            {
                // (19, not 17: a modulated RING TIME's ring and live dot touched the TONE title, UI review 26.)
                placeKnob (*knob, x, tonePanel.getY() + physDialY, 46, mainDial);
                x += 46;
            }
            if (! electric)
            {
                pieces.partials.setCompact (true);
                pieces.partials.setBounds (inPanel (tonePanel, 55, 67, 93, 13));
                card.labels.push_back ({ inPanel (tonePanel, 7, 67, 46, 13), "PARTIALS" });
            }
            else
            {
                pieces.partials.setBounds ({});
            }
        }

        // EXCITER: the chosen exciter's name by the title, SLAP at the title's right, the icons, then the knobs centred.
        {
            // (2026-11-11, ilana: "pack em tighter", "integrate the picker in the exciter section", then "the off center of
            // it all is bad": the engine switch centred in the title row between EXCITER and SLAP, the six type icons packed
            // 3 px apart and centred under it, the knobs centred below: one centre line. The lit icon names the type.)
            syncExciterSwitch (index);
            const auto switchW = pieces.exciterSwitch.size() > 1 ? pieces.exciterSwitch.idealWidth() : 0;
            // (Centred, but never over the EXCITER title: the four piano names are nearly as wide as the panel.)
            const auto titleRight = exciterPanel.getX() + 6 + juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::innerTitleFont()), "EXCITER") + IlanaTheme::Space::s4;
            const auto switchX = juce::jmax (titleRight, exciterPanel.getCentreX() - switchW / 2);
            // (Pushed right by the title, the switch takes the icons and the knobs with it: still one centre line.)
            const auto centreX = switchW > 0 ? switchX + switchW / 2 : exciterPanel.getCentreX();
            pieces.exciterSwitch.setBounds (switchW > 0 ? juce::Rectangle<int> (switchX, exciterPanel.getY() + 3, juce::jmin (switchW, exciterPanel.getRight() - IlanaTheme::Space::s4 - switchX), 16)
                                                        : juce::Rectangle<int>());
            // (A wide engine switch, NYLON STEEL BURST NOISE, reaches SLAP's place in the title row and covered it: SLAP
            // then takes a cell at the end of the knobs' row.)
            const juce::Rectangle<int> slapInTitle (exciterPanel.getRight() - 55, exciterPanel.getY() + 5, 48, 12);
            const auto slapInRow = slap != nullptr && pieces.exciterSwitch.getRight() > slapInTitle.getX() - IlanaTheme::Space::s4 && ! exciterKnobs.empty();
            if (slap != nullptr)
            {
                slap->setPackedName (slapInRow ? ToggleControl::NamePlace::below : ToggleControl::NamePlace::leftFlush);
                slap->setBounds (slapInTitle);
            }
            const auto iconsW = pieces.exciterPills.size() * 22 + (pieces.exciterPills.size() - 1) * 3;
            pieces.exciterPills.setBounds ({ centreX - iconsW / 2, exciterPanel.getY() + 21, iconsW, 18 });
            const auto n = (int) exciterKnobs.size() + (slapInRow ? 1 : 0);
            const auto cell = n > 0 ? juce::jmin (52, (exciterPanel.getWidth() - 14) / n) : 52;
            auto x = juce::jlimit (exciterPanel.getX() + 7, juce::jmax (exciterPanel.getX() + 7, exciterPanel.getRight() - 7 - n * cell), centreX - n * cell / 2);
            for (auto* knob : exciterKnobs)
            {
                placeKnob (*knob, x, exciterPanel.getY() + 42, cell, mainDial); // (42: clear of the icon row)
                x += cell;
            }
            if (slapInRow)
            {
                // The switch on the rings' middle line, its name on theirs.
                const auto& last = *exciterKnobs.back();
                const auto top = last.getY() + juce::roundToInt (last.getDialCentre().y) - 7, nameTop = last.getY() + last.getPackedNameArea().getY();
                slap->setBelowNameSize (last.packedNameUnits());
                slap->setNameDrop (juce::jmax (0, nameTop - (top + 15 + 1)));
                slap->setBounds (x, top, cell, nameTop + 14 - top);
            }
        }

        // PITCH: SEMI and FINE centred, CHORD under them on MIX's FILTER line (2026-11-17, ilana: "some stuff is off
        // center": the dials sat 2 px under MIX's and the menu 3 px under the FILTER row, 2 px off the panel's foot).
        placeKnob (osc.semi, pitchPanel.getCentreX() - 46, pitchPanel.getY() + physDialY, 46, mainDial);
        placeKnob (osc.fine, pitchPanel.getCentreX(), pitchPanel.getY() + physDialY, 46, mainDial);
        osc.chord.setBounds (inPanel (pitchPanel, 8, physMenuY, pitchPanel.getWidth() - 16, menuH));

        // MIX: LEVEL, PAN and the OUT meter in one row of three cells, the FILTER route under them as on the wavetable
        // card (UI reviews 27 and 28).
        {
            const auto x0 = mixPanel.getX() + (mixPanel.getWidth() - 3 * 48) / 2, y = mixPanel.getY() + physDialY;
            placeKnob (osc.level, x0, y, 48, mainDial);
            placeKnob (osc.pan, x0 + 48, y, 48, mainDial);
            pieces.outBar.setBounds ({ x0 + 96, y, 48, mainDial + nameLine + 4 });
            pieces.outBar.setCellLines ((float) (osc.level.getY() + juce::roundToInt (osc.level.getDialCentre().y) - y),
                                        (float) (osc.level.getY() + osc.level.getPackedNameArea().getY() - y));
        }
        {
            const auto labelW = filterLabelWidth(), filterY = mixPanel.getY() + physMenuY + menuH - filterH; // (bottoms on one line with CHORD and the unison mode)
            card.labels.push_back ({ { mixPanel.getX() + 6, filterY, labelW, filterH }, "FILTER" });
            pieces.routeBar.setBounds ({ mixPanel.getX() + 6 + labelW, filterY, mixPanel.getWidth() - 12 - labelW + 3, filterH });
        }

        // UNISON: VOICES, DETUNE, BLEND and SPREAD in 44 px cells centred in the panel, the mode menu under them across the
        // panel's width (as CHORD sits under PITCH's dials and FILTER under MIX's).
        {
            auto x = unisonPanel.getX() + (unisonPanel.getWidth() - 4 * 44) / 2;
            for (auto* knob : { &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread })
            {
                placeKnob (*knob, x, unisonPanel.getY() + physDialY, 44, mainDial);
                x += 44;
            }
            osc.uniMode.setBounds (inPanel (unisonPanel, 8, physMenuY, unisonPanel.getWidth() - 16, menuH));
            pieces.spreadView.setBounds ({});
        }

        // RESONANCE: AMOUNT, the SYMPATHETIC switch over the BOARD menu.
        placeKnob (phys.resAmount, resPanel.getX() + 5, resPanel.getY() + 16, 42, mainDial);
        phys.resOn.setBounds (inPanel (resPanel, 53, 17, 95, 12));
        phys.resBoard.setBounds (inPanel (resPanel, 53, 37, 95, menuH));

        // MORE: the string's other knobs, spread over the panel and centred in it as EXCITER's are above.
        {
            const auto n = (int) moreKnobs.size();
            const auto cell = n > 0 ? juce::jmin (60, (morePanel.getWidth() - 12) / n) : 46;
            auto x = morePanel.getX() + (morePanel.getWidth() - n * cell) / 2;
            for (auto* knob : moreKnobs)
            {
                placeKnob (*knob, x, morePanel.getY() + 16, cell, mainDial);
                x += cell;
            }
        }

        // STRING: the string (or, on a tine or reed, the table's picture) across the rest of the row.
        {
            const auto picture = inPanel (stringPanel, 8, 18, stringPanel.getWidth() - 16, physBottomH - 24);
            pieces.stringView.setBounds (picture);
            waveDisplay (index).setBounds (picture);
            pieces.opEnvGraph.setBounds ({});
        }

        // K3b: the Modal Piano's and Guitar's EDIT row under the card (ADVANCED on).
        if (isModalKit (index) && processorRef.isModalAdvanced (index))
            layoutModalKitEdit (card, lowY + physBottomH + panelGap);

        pieces.status.setBounds (card.statusArea);
    }

void OscPage::layoutModalEnginePanels (CardGeometry& card)
{
    const auto index = card.osc;
    auto& osc = *controls[(size_t) index];
    auto& phys = *physical[(size_t) index];
    auto& pieces = *aux[(size_t) index];
    auto& modal = *pieces.modal;
    const auto tint = oscColour (index);
    const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
    const auto left = cols.x[0], right = cols.x[3] + cols.w[3];
    const auto top = card.bounds.getY() + 28 - v2Top, lowY = top + meTopH + panelGap, editY = lowY + meBottomH + panelGap;

    card.rows = 0;
    card.well = {};

    const juce::Rectangle<int> stringPanel (left, top, 156, meTopH);
    const juce::Rectangle<int> exciterPanel (left + 160, top, cols.w[0] - 160, meTopH);
    const juce::Rectangle<int> pitchPanel (cols.x[1], top, cols.w[1], meTopH);
    const juce::Rectangle<int> mixPanel (cols.x[2], top, cols.w[2], meTopH);
    const juce::Rectangle<int> unisonPanel (cols.x[3], top, cols.w[3], meTopH);
    const juce::Rectangle<int> morphPanel (left, lowY, 156, meBottomH);
    const juce::Rectangle<int> bodyPanel (left + 160, lowY, cols.w[0] - 160, meBottomH);
    const juce::Rectangle<int> modesPanel (cols.x[1], lowY, right - cols.x[1], meBottomH);
    card.panels.push_back ({ stringPanel, "STRING", {}, tint });
    card.panels.push_back ({ exciterPanel, "EXCITER", {}, tint });
    card.panels.push_back ({ pitchPanel, "PITCH", {}, tint });
    card.panels.push_back ({ mixPanel, "MIX", {}, tint });
    card.panels.push_back ({ unisonPanel, "UNISON", {}, tint });
    card.panels.push_back ({ morphPanel, "MORPH TO", {}, tint });
    card.panels.push_back ({ bodyPanel, "BODY", {}, tint });
    card.panels.push_back ({ modesPanel, "MODES", {}, tint });

    // A part's menu right after its section's title, as wide as its words.
    const auto titleEnd = [] (juce::Rectangle<int> panel, const juce::String& title)
    { return panel.getX() + 6 + juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::innerTitleFont()), title) + 8; };
    const auto placeMenu = [] (ComboControl& menu, int x, int y, int maxWidth)
    {
        const auto natural = IlanaLookAndFeel::bareNaturalWidth (menu.getComboBox());
        menu.setBounds ({ x, y, juce::jlimit (0, maxWidth, natural), menuH });
        return menu.getRight();
    };
    constexpr int dialY = 24, sideDialY = 26, menuY = meTopH - menuH - 6, lowDialY = 23;

    // STRING: the part, RING TIME, DARKEN, STIFF, and the MODES count under them.
    placeMenu (modal.stringMenu, titleEnd (stringPanel, "STRING"), stringPanel.getY() + 3, stringPanel.getRight() - 6 - titleEnd (stringPanel, "STRING"));
    {
        auto x = stringPanel.getX() + 8;
        for (auto* knob : { &osc.stringDecay, &osc.stringDamp, &phys.stiffness })
        {
            placeKnob (*knob, x, stringPanel.getY() + dialY, 46, mainDial);
            x += 46;
        }
        modal.countBar.setBounds (inPanel (stringPanel, 7, 69, stringPanel.getWidth() - 14, 11));
    }

    // EXCITER: the five types as tabs by the title, the type icons (ENGINE lit) centred under them, then the knobs.
    {
        const auto tabsX = titleEnd (exciterPanel, "EXCITER");
        modal.exciterTabs.setBounds ({ tabsX, exciterPanel.getY() + 4, juce::jmin (modal.exciterTabs.preferredWidth(), exciterPanel.getRight() - 6 - tabsX), 17 });
        const auto centreX = exciterPanel.getCentreX();
        const auto iconsW = pieces.exciterPills.size() * 22 + (pieces.exciterPills.size() - 1) * 3;
        pieces.exciterPills.setBounds ({ centreX - iconsW / 2, exciterPanel.getY() + 26, iconsW, 18 });
        pieces.exciterSwitch.setBounds ({});
        const auto cell = juce::jmin (56, (exciterPanel.getWidth() - 12) / 4);
        auto x = exciterPanel.getX() + (exciterPanel.getWidth() - 4 * cell) / 2;
        for (auto* knob : { &phys.excitePos, &phys.bowPressure, &phys.bowSpeed, &phys.hammer })
        {
            placeKnob (*knob, x, exciterPanel.getY() + 48, cell, mainDial);
            x += cell;
        }
        pieces.partials.setBounds ({});
        pieces.stringView.setBounds ({});
    }

    // PITCH, MIX, UNISON: the controls of every Physical card (layoutPhysicalPanels), in the taller row; PITCH's
    // and UNISON's knobs spread evenly across their section as the mock draws them (its "space-evenly").
    const auto spreadEvenly = [] (juce::Rectangle<int> panel, int count, int cell)
    {
        const auto inner = panel.getWidth() - 12;
        const auto gap = (inner - count * cell) / (count + 1);
        return [panel, cell, gap] (int i) { return panel.getX() + 6 + gap + i * (cell + gap); };
    };
    const auto pitchX = spreadEvenly (pitchPanel, 2, 46);
    placeKnob (osc.semi, pitchX (0), pitchPanel.getY() + sideDialY, 46, mainDial);
    placeKnob (osc.fine, pitchX (1), pitchPanel.getY() + sideDialY, 46, mainDial);
    osc.chord.setBounds (inPanel (pitchPanel, 8, menuY, pitchPanel.getWidth() - 16, menuH));
    {
        const auto x0 = mixPanel.getX() + (mixPanel.getWidth() - 3 * 48) / 2, y = mixPanel.getY() + sideDialY;
        placeKnob (osc.level, x0, y, 48, mainDial);
        placeKnob (osc.pan, x0 + 48, y, 48, mainDial);
        pieces.outBar.setBounds ({ x0 + 96, y, 48, mainDial + nameLine + 4 });
        pieces.outBar.setCellLines ((float) (osc.level.getY() + juce::roundToInt (osc.level.getDialCentre().y) - y),
                                    (float) (osc.level.getY() + osc.level.getPackedNameArea().getY() - y));
        const auto labelW = filterLabelWidth(), filterY = mixPanel.getY() + menuY + menuH - filterH;
        card.labels.push_back ({ { mixPanel.getX() + 6, filterY, labelW, filterH }, "FILTER" });
        pieces.routeBar.setBounds ({ mixPanel.getX() + 6 + labelW, filterY, mixPanel.getWidth() - 12 - labelW + 3, filterH });
    }
    {
        const auto unisonX = spreadEvenly (unisonPanel, 4, 44);
        auto i = 0;
        for (auto* knob : { &osc.unison, &osc.detune, &osc.uniBlend, &osc.spread })
            placeKnob (*knob, unisonX (i++), unisonPanel.getY() + sideDialY, 44, mainDial);
        osc.uniMode.setBounds (inPanel (unisonPanel, 8, menuY, unisonPanel.getWidth() - 16, menuH));
        pieces.spreadView.setBounds ({});
    }

    // MORPH TO: exciter B, EXC MORPH, and in BLEND's place the two exciters' force and their mix (no BLEND
    // parameter: EXC MORPH is the blend).
    placeMenu (modal.exciterBMenu, titleEnd (morphPanel, "MORPH TO"), morphPanel.getY() + 3, morphPanel.getRight() - 6 - titleEnd (morphPanel, "MORPH TO"));
    placeKnob (modal.excMorph, morphPanel.getX() + 21, morphPanel.getY() + lowDialY, 50, mainDial);
    modal.morphPicture.setBounds (inPanel (morphPanel, 82, lowDialY + 1, 62, mainDial - 2));
    {
        // (Its name on the knobs' name line: EXC MORPH's.)
        const auto name = modal.excMorph.getPackedNameArea().translated (0, modal.excMorph.getY());
        card.labels.push_back ({ { modal.morphPicture.getX(), name.getY(), modal.morphPicture.getWidth(), name.getHeight() }, juce::String::fromUTF8 ("FORCE A \xe2\x86\x92 B") });
    }

    // BODY: body A and body B, then MORPH, SIZE, HOWL, SCALE, DAMPER.
    {
        const auto x = placeMenu (modal.bodyMenu, titleEnd (bodyPanel, "BODY"), bodyPanel.getY() + 3, 96);
        placeMenu (modal.bodyBMenu, x + 6, bodyPanel.getY() + 3, bodyPanel.getRight() - 6 - (x + 6));
        const auto cell = juce::jmin (50, (bodyPanel.getWidth() - 12) / 5);
        auto kx = bodyPanel.getX() + (bodyPanel.getWidth() - 5 * cell) / 2;
        for (auto* knob : { &modal.bodyMorph, &phys.modalSize, &phys.bridgeBuzz, &phys.modalScale, &phys.damper })
        {
            placeKnob (*knob, kx, bodyPanel.getY() + lowDialY, cell, mainDial);
            kx += cell;
        }
    }

    // MODES: the picture, its key at the title's right.
    {
        const auto keyW = modal.legend.idealWidth();
        modal.legend.setBounds ({ modesPanel.getRight() - 8 - keyW, modesPanel.getY() + 4, keyW, 12 });
        modal.modesPicture.setBounds (inPanel (modesPanel, 6, 20, modesPanel.getWidth() - 12, meBottomH - 22));
    }

    // EDIT (ADVANCED on): the part's tabs, its name and note, COPY FROM, LOAD..., SAVE..., RESET; the editor (or the
    // exciter's force picture) with the handle knobs in a column at its right.
    if (processorRef.isModalAdvanced (index))
    {
        const juce::Rectangle<int> editPanel (left, editY, right - left, meEditH);
        card.panels.push_back ({ editPanel, "EDIT", {}, tint });
        const auto tabsX = titleEnd (editPanel, "EDIT");
        modal.editTabs.setBounds ({ tabsX, editPanel.getY() + 4, juce::jmax (151, modal.editTabs.preferredWidth()), 17 });
        auto buttons = juce::Rectangle<int> (editPanel.getX(), editPanel.getY() + 4, editPanel.getWidth() - 7, 17);
        for (auto* button : { &modal.resetButton, &modal.saveButton, &modal.loadButton })
        {
            const auto width = juce::jmax (43, packedButtonWidth (button->getButtonText()));
            button->setBounds (buttons.removeFromRight (width));
            buttons.removeFromRight (5); // off-grid (the mock's 5 px between the buttons)
        }
        modal.copyFrom.setBounds (buttons.removeFromRight (juce::jmax (95, IlanaLookAndFeel::bareNaturalWidth (modal.copyFrom) + 12)));
        const auto titleX = modal.editTabs.getRight() + 8;
        modal.editTitle.setBounds ({ titleX, editPanel.getY() + 4, juce::jmax (0, modal.copyFrom.getX() - 8 - titleX), 17 });

        const auto column = juce::Rectangle<int> (editPanel.getRight() - 6 - 150, editPanel.getY() + 24, 150, editPanel.getHeight() - 28);
        const auto picture = juce::Rectangle<int> (editPanel.getX() + 6, editPanel.getY() + 24, column.getX() - 6 - (editPanel.getX() + 6), editPanel.getHeight() - 28);
        modal.editor.setBounds (picture);
        modal.exciterPicture.setBounds (picture);
        const auto knobs = modal.knobsShown();
        const auto perRow = modal.getEditTab() == ModalEngineCard::exciterTab ? 2 : 3;
        const auto cell = 48;
        for (int k = 0; k < (int) knobs.size(); ++k)
        {
            const auto row = k / perRow, colIndex = k % perRow;
            const auto x0 = column.getX() + (column.getWidth() - perRow * cell) / 2;
            placeKnob (*knobs[(size_t) k], x0 + colIndex * cell, column.getY() + 18 + row * 73, cell, mainDial); // (the mock's rows)
        }
    }

    pieces.status.setBounds (card.statusArea);
}

// K3b: the Modal Piano's and Modal Guitar's EDIT row, the Modal Engine's EDIT row's look: EDIT, the title words, BODY's
// menu, SAVE BODY..., RESET along the top; the recording's partials and board (read-only) with the knobs in a column at
// its right, here four to a row (STRETCH, RING, TILT, ODD/EVEN over HARDNESS, ATTACK, MORPH, SIZE) on the same rows.
void OscPage::layoutModalKitEdit (CardGeometry& card, int y)
{
    auto& modal = *aux[(size_t) card.osc]->modal;
    const auto cols = columnsFor (card.bounds.getX(), card.bounds.getWidth());
    const auto left = cols.x[0], right = cols.x[3] + cols.w[3];
    const juce::Rectangle<int> editPanel (left, y, right - left, meEditH);
    card.panels.push_back ({ editPanel, "EDIT", {}, oscColour (card.osc) });
    const auto titleX = editPanel.getX() + 6 + juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::innerTitleFont()), "EDIT") + 8;
    auto buttons = juce::Rectangle<int> (editPanel.getX(), editPanel.getY() + 4, editPanel.getWidth() - 7, 17);
    for (auto* button : { &modal.kitResetButton, &modal.kitSaveButton })
    {
        const auto width = juce::jmax (43, packedButtonWidth (button->getButtonText()));
        button->setBounds (buttons.removeFromRight (width));
        buttons.removeFromRight (5); // off-grid (the mock's 5 px between the buttons)
    }
    const auto menuW = IlanaLookAndFeel::bareNaturalWidth (modal.kitBodyMenu.getComboBox());
    modal.kitBodyMenu.setBounds ({ buttons.getRight() - menuW, editPanel.getY() + 3, menuW, menuH });
    modal.editTitle.setBounds ({ titleX, editPanel.getY() + 4, juce::jmax (0, modal.kitBodyMenu.getX() - 8 - titleX), 17 });

    constexpr int cell = 48, perRow = 4;
    const auto column = juce::Rectangle<int> (editPanel.getRight() - 6 - (perRow * cell + 6), editPanel.getY() + 24, perRow * cell + 6, editPanel.getHeight() - 28);
    modal.editor.setBounds ({ editPanel.getX() + 6, editPanel.getY() + 24, column.getX() - 6 - (editPanel.getX() + 6), editPanel.getHeight() - 28 });
    for (int k = 0; k < ModalEngineCard::numKitKnobs; ++k)
        placeKnob (*modal.kitKnobs[(size_t) k], column.getX() + 3 + (k % perRow) * cell, column.getY() + 18 + (k / perRow) * 73, cell, mainDial); // (the mock's rows)
}
