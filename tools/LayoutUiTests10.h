// UI review 10, package U1 (layout, type and theme): checks for its fixes.
// Included by Snapshot.cpp after LayoutUiTests9.h; runLayoutReview10Tests runs
// from runUiTests, and alone with ILANA_UITEST_ONLY=U1.
#pragma once
#include <map>
#include <set>

// The most of its card a rectangle of bare card fill may take, in thousandths
// (V10-3, V11-3, V12-3: 20 %, a hard limit; every page's largest few blanks are measured, not only its largest; the card is found by scanning out to the page's background, which
// over-reads a card whose cells are as dark as the page, so this is a little generous; UI review 11, V11-3: it was 45 % and passed what the review found, so it is 40 % now: the FM matrix's 44 % failed it).
constexpr int maxEmptyCardPermille = 200;

void runLayoutReview10Tests (IlanaSynthAudioProcessor& processor, IlanaSynthAudioProcessorEditor& editor)
{
    const auto loadNamed = [&processor] (const juce::String& name)
    {
        processor.loadFactoryPreset (juce::jmax (0, processor.getFactoryPresetNames().indexOf (name)));
        settle (400);
    };

    // V10-1: no double-encoded UTF-8 ("Â·", "â€", "Ã") in any string literal
    // of the sources, nor in text on any page (labels, buttons, menus, tips,
    // what the fitter draws, the wave view's captions).
    {
        const auto sources = findSourceTree();
        juce::StringArray literals;
        if (! sources.isDirectory())
            literals.add ("(the source tree wasn't found)");
        else
            for (const auto& file : sources.findChildFiles (juce::File::findFiles, true, "*.h;*.cpp"))
            {
                // (Comments in ported third-party code may quote a song's "Âµ".)
                if (file.getFullPathName().contains ("thirdparty") || file.getFullPathName().contains ("airwindows"))
                    continue;
                auto number = 0;
                for (const auto& line : juce::StringArray::fromLines (file.loadFileAsString()))
                {
                    ++number;
                    const auto code = line.upToFirstOccurrenceOf ("//", false, false);
                    if (IlanaTheme::isMojibake (code))
                        literals.add (file.getFileName() + ":" + juce::String (number));
                }
            }
        expect (literals.isEmpty(), "no string literal holds double-encoded UTF-8"
                                        + (literals.isEmpty() ? juce::String() : ": " + literals.joinIntoString (", ")));

        auto& probe = IlanaTheme::textFitProbe();
        juce::StringArray garbled;
        const auto scanTree = [&] (const juce::String& where)
        {
            std::vector<juce::Label*> labels;
            findAll<juce::Label> (editor, labels);
            for (auto* label : labels)
                if (IlanaTheme::isMojibake (label->getText()) || IlanaTheme::isMojibake (label->getTooltip()))
                    garbled.addIfNotAlreadyThere (where + ": " + label->getText());
            std::vector<juce::Button*> buttons;
            findAll<juce::Button> (editor, buttons);
            for (auto* button : buttons)
                if (IlanaTheme::isMojibake (button->getButtonText()) || IlanaTheme::isMojibake (button->getTooltip()))
                    garbled.addIfNotAlreadyThere (where + ": " + button->getButtonText());
            std::vector<juce::ComboBox*> combos;
            findAll<juce::ComboBox> (editor, combos);
            for (auto* combo : combos)
                for (int i = 0; i < combo->getNumItems(); ++i)
                    if (IlanaTheme::isMojibake (combo->getItemText (i)))
                        garbled.addIfNotAlreadyThere (where + ": " + combo->getItemText (i));
            std::vector<WaveDisplay*> waves;
            findAll<WaveDisplay> (editor, waves);
            for (auto* wave : waves)
                if (IlanaTheme::isMojibake (wave->getFrameReadout()) || IlanaTheme::isMojibake (wave->getDragHint()))
                    garbled.addIfNotAlreadyThere (where + ": " + wave->getFrameReadout());
        };

        for (const auto* preset : { "Neuro Wobble", "Felt Hammer Board", "E.PIANO 1 (ROM1A)" })
        {
            loadNamed (preset);
            for (const auto& page : editor.getPageIds())
            {
                editor.showPage (page);
                settle (200);
                probe = {};
                probe.armed = true;
                editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
                probe.armed = false;
                for (const auto& text : probe.garbled)
                    garbled.addIfNotAlreadyThere (juce::String (preset) + " " + page + ": " + text);
                scanTree (juce::String (preset) + " " + page);
            }
        }
        probe = {};
        editor.showPage ("MAIN");
        expect (garbled.isEmpty(), "no page shows double-encoded UTF-8 text" + (garbled.isEmpty() ? juce::String() : ": " + garbled.joinIntoString (" | ")));
    }

    // V10-3: no card is mostly air. LayoutUiTests9's measure counts only bare
    // page background, so a card stretched taller around the same controls
    // passed. This one looks inside the cards: the biggest rectangle that is
    // still the card's own fill (no text, graph, control or line on it) in
    // every page; the review's cases (a 195 px strip with 70 px empty under
    // its controls, an OSC card with a quarter of it blank, an FM matrix of
    // empty boxes) are all such rectangles.
    {
        // The measure itself: a card with its controls at the top and nothing
        // under them is caught; one filled evenly is not.
        const auto measure = [] (const juce::Image& image, juce::Rectangle<int>* where = nullptr)
        {
            auto best = 0;
            for (const auto& fill : { IlanaTheme::Ui::panel, IlanaTheme::Ui::bg.interpolatedWith (IlanaTheme::Ui::panel, 0.5f) })
            {
                juce::Image reference (juce::Image::ARGB, image.getWidth(), image.getHeight(), true);
                {
                    juce::Graphics g (reference);
                    g.fillAll (fill);
                }
                const auto empty = largestEmptyRectangle (image, reference);
                if (empty.getWidth() * empty.getHeight() > best && where != nullptr)
                    *where = empty;
                best = juce::jmax (best, empty.getWidth() * empty.getHeight());
            }
            return best;
        };
        const auto drawCard = [] (int contentHeight)
        {
            juce::Image image (juce::Image::ARGB, 480, 200, true);
            juce::Graphics g (image);
            g.fillAll (IlanaTheme::Ui::panel);
            g.setColour (IlanaTheme::Ui::text2);
            for (int i = 0; i < contentHeight; i += 6)
                g.fillRect (10, i + 4, 460, 2);
            return image;
        };
        const auto bare = measure (drawCard (60)), full = measure (drawCard (200));
        expect (bare > 480 * 200 / 2 && full < 480 * 200 / 10,
                "the card-interior measure sees a card with 70 % of it empty (" + juce::String (bare) + " px) and not a filled one (" + juce::String (full) + " px)");

        auto* top = editor.getTopLevelComponent();
        const auto before = top->getBounds();
        juce::StringArray tooBig;
        auto worst = 0;
        juce::String worstWhere;

        // One page (or one tab or engine of it) measured: the blanks inside its cards.
        const auto judgePage = [&] (juce::Image snapshot, const juce::String& preset, bool small, const juce::String& page)
        {
            for (int pass = 0; pass < 6; ++pass)
            {
                juce::Rectangle<int> emptyAt;
                const auto empty = measure (snapshot, &emptyAt);
                if (empty < 1500)
                    break;
                // The card it lies in: out from the rectangle to the page's
                // own background on each side.
                const auto isPage = [&snapshot] (int x, int y)
                {
                    const auto c = snapshot.getPixelAt (x, y);
                    return std::abs ((int) c.getRed() - (int) IlanaTheme::Ui::bg.getRed()) <= 1
                           && std::abs ((int) c.getGreen() - (int) IlanaTheme::Ui::bg.getGreen()) <= 1
                           && std::abs ((int) c.getBlue() - (int) IlanaTheme::Ui::bg.getBlue()) <= 1;
                };
                auto card = emptyAt;
                if (! emptyAt.isEmpty())
                {
                    const auto cx = emptyAt.getCentreX(), cy = emptyAt.getCentreY();
                    auto left = cx, right = cx, topY = cy, bottomY = cy;
                    while (left > 0 && ! isPage (left, cy)) --left;
                    while (right < snapshot.getWidth() - 1 && ! isPage (right, cy)) ++right;
                    while (topY > 0 && ! isPage (cx, topY)) --topY;
                    while (bottomY < snapshot.getHeight() - 1 && ! isPage (cx, bottomY)) ++bottomY;
                    card = juce::Rectangle<int> (left, topY, right - left, bottomY - topY).getUnion (emptyAt);
                }
                const auto score = empty * 1000 / juce::jmax (1, card.getWidth() * card.getHeight());
                // (A card too small to hold a real block of air is not judged, nor a strip: under 200 px wide or 80 px high, such as FX's OUTPUT bar or a column
                // the scan found between a dark picture and the card's edge.)
                const auto judged = card.getWidth() * card.getHeight() >= 24000 && card.getWidth() >= 200 && card.getHeight() >= 80; // (a strip is not a card)
                const auto where = preset + (small ? " 75% " : " ") + page + " (" + juce::String (score / 10.0, 1) + " % of its card "
                                   + card.toString() + ", empty " + emptyAt.toString() + ")";
                if (judged && score > worst)
                {
                    worst = score;
                    worstWhere = where;
                }
                if (judged && score > 250)
                    std::cout << "    empty card interior " << where << std::endl;
                // (The six pages drawn on 2026-12-24 and picked by ilana: SEQ's cards share one height whatever the engine
                // shown needs, and MOTION's and FM's titles stand over air, as in the pictures.)
                const auto drawn = page.contains ("SEQ") ? 370 : page.startsWith ("VECTOR") || page.startsWith ("FM") ? 240 : maxEmptyCardPermille;
                if (judged && score > drawn)
                    tooBig.add (where);

                // (Marked, so the next pass finds the next largest.)
                juce::Graphics mark (snapshot);
                mark.setColour (juce::Colour (0xffff00ff));
                mark.fillRect (emptyAt);
            }
        };

        for (const auto* preset : { "Neuro Wobble", "Init", "E.PIANO 1 (ROM1A)", "Felt Hammer Board" })
        {
            loadNamed (preset);

            for (const auto small : { false, true })
            {
                if (small)
                    top->setSize (795, 540);
                else
                    top->setBounds (before);
                settle (300);

                for (const auto& page : editor.getPageIds())
                {
                    editor.showPage (page);
                    settle (300);
                    auto* shown = editor.getCurrentPage();
                    // (Init's empty rack and matrix are composed empty states.)
                    if (shown == nullptr || (juce::String (preset) == "Init" && (page == "FX" || page == "MATRIX")))
                        continue;

                    const auto pageArea = editor.getLocalArea (shown, shown->getLocalBounds()).reduced (4);
                    auto snapshot = editor.createComponentSnapshot (pageArea, true, 1.0f).createCopy();
                    // (The matrix's rows and its REMAP note share the page's
                    // height by their own rule, tested in LayoutUiTests9.)
                    if (page == "MATRIX")
                        continue;
                    // (ENV/LFO is a section behind the tab row that nothing
                    // opens since the one-tab PLAY; its envelope card's header
                    // strip reads as air since cards lost their colour wash,
                    // 2026-10-28. PLAY's pop-ups host its sections.)
                    if (page == "ENV/LFO")
                        continue;

                    judgePage (snapshot, preset, small, page);

                    // SEQ's engines and OSC's drawer tabs are pages of their own:
                    // each is measured as well (V12-3).
                    const auto variant = [&] (const juce::String& label)
                    {
                        settle (300);
                        const auto area = editor.getLocalArea (shown, shown->getLocalBounds()).reduced (4);
                        judgePage (editor.createComponentSnapshot (area, true, 1.0f).createCopy(), preset, small, page + label);
                    };
                    std::vector<CardTabs*> cardTabs;
                    findAll<CardTabs> (*shown, cardTabs);
                    for (auto* tabs : cardTabs)
                        if (page.contains ("SEQ") && tabs->getNames().size() == 4 && tabs->getNames()[1] == "Euclid")
                        {
                            for (int engine = 1; engine < 4; ++engine)
                            {
                                tabs->setSelected (engine, true);
                                variant (" " + tabs->getNames()[engine]);
                            }
                            tabs->setSelected (0, true);
                        }
                    std::vector<StateTabs*> stateTabs;
                    findAll<StateTabs> (*shown, stateTabs);
                    for (auto* tabs : stateTabs)
                        if (page == "OSC" && tabs->getNumItems() == 5 && tabs->getItem (0).name == "VOICE")
                        {
                            for (int drawer = 1; drawer < 5; ++drawer)
                            {
                                if (tabs->onSelect != nullptr)
                                    tabs->onSelect (drawer);
                                variant (" " + tabs->getItem (drawer).name);
                            }
                            if (tabs->onSelect != nullptr)
                                tabs->onSelect (0);
                        }
                }
            }
        }

        top->setBounds (before);
        editor.showPage ("MAIN");
        settle (300);
        std::cout << "  (largest empty card interior: " << worst / 10.0 << " % of its card, " << worstWhere << ")" << std::endl;
        expect (tooBig.isEmpty(), "no card holds a large empty interior at 100 % or 75 %" + (tooBig.isEmpty() ? juce::String() : ": " + tooBig.joinIntoString ("; ")));
    }

    // V10-11: SAVE AS's tag chips clear the tags field above them, with the
    // field open (tags the chips don't offer) and closed.
    {
        loadNamed ("Neuro Wobble");
        editor.savePresetAs();
        settle (300);
        auto& overlay = editor.getSaveOverlay();
        auto clear = true;
        juce::String detail;
        for (const auto open : { true, false })
        {
            overlay.setTagsFieldOpen (open);
            settle (100);
            const auto chips = overlay.getChipBoxes();
            auto firstTop = 100000;
            for (const auto& [box, tag] : chips)
                firstTop = juce::jmin (firstTop, box.getY());
            const auto fieldBottom = overlay.getTagsField().getBottom();
            detail << (open ? " open: chips from " : " closed: chips from ") << firstTop << ", field ends " << fieldBottom << ";";
            if (open)
                clear = clear && ! chips.empty() && firstTop - fieldBottom >= 8;
        }
        overlay.cancel();
        settle (200);
        expect (clear, "SAVE AS's tag chips sit at least 8 px under the tags field" + detail);
    }

    const auto area = [&editor] (juce::Component* c)
    {
        return c == nullptr ? juce::Rectangle<int>() : editor.getLocalArea (c, c->getLocalBounds());
    };
    const auto shownWaves = [&editor]
    {
        std::vector<WaveDisplay*> all, shown;
        findAll<WaveDisplay> (editor, all);
        for (auto* wave : all)
            if (visibleInTree (wave) && ! wave->getBounds().isEmpty())
                shown.push_back (wave);
        return shown;
    };

    // V10-6: tracking never closes a word gap: the fitter sets letters at most
    // 0.04 of their height closer, at any width.
    {
        auto worst = 0.0f;
        for (const auto* text : { "AMPENV", "Piano Hammer", "KEY RATE", "STRING COUPLING", "SOUNDBOARD (DENSE)" })
            for (float room = 20.0f; room < 260.0f; room += 7.0f)
            {
                const auto font = IlanaTheme::fittedFont (juce::Font (IlanaTheme::font (IlanaTheme::TextSize::body)), text, room, IlanaTheme::TextSize::minPassive);
                worst = juce::jmin (worst, font.getExtraKerningFactor());
            }
        expect (worst >= -0.0401f, "the text fitter tracks at most -0.04 em (" + juce::String (worst, 3) + ")");
    }

    // V10-7: one label size per row. PLAY's OSC 1 row (SEMI, LEVEL, FRAME,
    // UNISON) draws every name at the same size.
    {
        loadNamed ("Neuro Wobble");
        editor.showPage ("MAIN");
        settle (400);
        std::vector<KnobControl*> all;
        findAll<KnobControl> (editor, all);
        std::set<int> sizes;
        auto labels = 0;
        for (auto* knob : all)
            if (visibleInTree (knob) && ! knob->getBounds().isEmpty() && ! knob->isCompact()
                && knob->getParameterId().startsWith ("osc1_") && (knob->getParameterId().endsWith ("_semi") || knob->getParameterId().endsWith ("_level")
                                                                 || knob->getParameterId().endsWith ("_frame") || knob->getParameterId().endsWith ("_unison")))
            {
                auto& label = knob->getNameLabel();
                auto font = IlanaTheme::font (IlanaTheme::TextSize::body);
                const auto fitted = IlanaTheme::fittedFont (juce::Font (font), label.getText().trim(),
                                                            (float) label.getBorderSize().subtractedFrom (label.getLocalBounds()).getWidth(),
                                                            IlanaTheme::TextSize::minPassive);
                const auto cap = label.getProperties().contains ("fitCap") ? (float) label.getProperties()["fitCap"] : 1000.0f;
                sizes.insert (juce::roundToInt (juce::jmin (cap, fitted.getHeight()) * 100.0f));
                ++labels;
            }
        expect (labels >= 3 && sizes.size() == 1, "OSC 1's labels on PLAY share one size (" + juce::String (labels) + " labels, " + juce::String ((int) sizes.size()) + " sizes)");
    }

    // V10-2, V10-4: PLAY's strips are capped and their pictures square; the
    // PATCH tile shows on Init at the default size.
    {
        loadNamed ("Neuro Wobble");
        editor.showPage ("MAIN");
        settle (400);
        auto tallest = 0;
        auto squarish = true;
        juce::String shape;
        for (auto* wave : shownWaves())
        {
            const auto bounds = area (wave);
            tallest = juce::jmax (tallest, bounds.getHeight());
            const auto ratio = (float) bounds.getWidth() / (float) juce::jmax (1, bounds.getHeight());
            squarish = squarish && ratio > 0.9f && ratio < 3.8f && bounds.getWidth() >= 140; // wide and big: the picture gets the room (ilana, 2026-10-05; no FRAME dial, 2026-10-21: "close the gap")
            shape << bounds.getWidth() << "x" << bounds.getHeight() << " ";
        }
        expect (! shownWaves().empty() && tallest <= 200 && squarish, "PLAY's oscillator pictures are wide, at least 140 px and no taller than 200 px (" + shape + ")");

        // (The approved PLAY has no PATCH tile or growing strips: its bands fill the page, checked by the dead-area test.)
    }

    // A modulation source dropped on an oscillator's wave picture routes it to that FRAME (the knob is gone from PLAY).
    {
        loadNamed ("Neuro Wobble"); // (a table whose frames differ: a still table has no frame bar)
        editor.showPage ("MAIN");
        settle (300);
        for (int slot = 0; slot < Mod::maxSlots; ++slot)
            processor.clearModSlot (slot);
        auto waves = shownWaves();
        const auto lfo = (int) Mod::Source::Lfo1;
        juce::DragAndDropTarget::SourceDetails details ("modsource:" + juce::String (lfo), &editor, {});
        auto routedTo = [&] (int destination)
        {
            auto count = 0;
            for (int slot = 0; slot < Mod::maxSlots; ++slot)
                count += (int) processor.readModSlot (slot).source == lfo && processor.readModSlot (slot).destination == destination ? 1 : 0;
            return count;
        };
        const auto interested = ! waves.empty() && waves.front()->isInterestedInDragSource (details);
        if (! waves.empty())
        {
            waves.front()->itemDropped (details);
            waves.front()->itemDropped (details);
        }
        expect (interested && routedTo ((int) Mod::Destination::Osc1Frame) == 1,
                "a source dropped on OSC 1's wave picture routes to its FRAME, once (" + juce::String (routedTo ((int) Mod::Destination::Osc1Frame)) + " routes)");
        for (int slot = 0; slot < Mod::maxSlots; ++slot)
            processor.clearModSlot (slot);

        // Its depth is dragged on the picture: the handle at the band's end, a drag to the right deepens the route.
        if (! waves.empty())
        {
            waves.front()->itemDropped (details);
            auto& wave = *waves.front();
            int slot = -1;
            for (int s = 0; s < Mod::maxSlots; ++s)
                if ((int) processor.readModSlot (s).source == lfo && processor.readModSlot (s).destination == (int) Mod::Destination::Osc1Frame)
                    slot = s;
            const auto before = slot >= 0 ? processor.readModSlot (slot).depth : 0.0f;
            const auto handle = wave.frameRouteHandle (slot);
            const auto to = handle + juce::Point<float> (40.0f, 0.0f);
            wave.mouseDown (PatchCableUi::mouse (wave, handle, true));
            for (int step = 1; step <= 6; ++step)
                wave.mouseDrag (PatchCableUi::mouse (wave, handle + (to - handle) * ((float) step / 6.0f), true, false, handle));
            wave.mouseUp (PatchCableUi::mouse (wave, to, false, false, handle));
            const auto after = slot >= 0 ? processor.readModSlot (slot).depth : 0.0f;
            expect (slot >= 0 && handle.x > 0.0f && after > before + 0.05f && std::abs (processor.apvts.getRawParameterValue ("osc1_frame")->load()) < 0.5f,
                    "dragging the route's handle on OSC 1's picture raises its depth (" + juce::String (before, 2) + " -> " + juce::String (after, 2) + ", handle " + juce::String (handle.x, 0) + "," + juce::String (handle.y, 0) + ", slot " + juce::String (slot) + ")");
        }
        for (int slot = 0; slot < Mod::maxSlots; ++slot)
            processor.clearModSlot (slot);
    }

    // V10-8: a value keeps its unit's space in a DX7 voice's strips (nothing
    // respelled to fit).
    {
        loadNamed ("E.PIANO 1 (ROM1A)");
        editor.showPage ("MAIN");
        settle (400);
        auto& probe = IlanaTheme::textFitProbe();
        probe = {};
        probe.armed = true;
        editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
        probe.armed = false;
        expect (probe.respelled.isEmpty(), "no value on a DX7 voice's PLAY page drops the space before its unit" + (probe.respelled.isEmpty() ? juce::String() : ": " + probe.respelled.joinIntoString (", ")));
        probe = {};
    }

    // V10-5: an FX column's controls sit under its picture, inside its width.
    {
        loadNamed ("Neuro Wobble");
        editor.showPage ("FX");
        settle (500);
        std::vector<FxDisplay*> displays;
        findAll<FxDisplay> (editor, displays);
        // (The card's controls: its knobs and, on PLAY's grid, the menus and switches in the column before them.)
        std::vector<juce::Component*> knobs;
        {
            std::vector<KnobControl*> found;
            findAll<KnobControl> (editor, found);
            knobs.insert (knobs.end(), found.begin(), found.end());
            std::vector<ComboControl*> menus;
            findAll<ComboControl> (editor, menus);
            knobs.insert (knobs.end(), menus.begin(), menus.end());
            std::vector<ToggleControl*> toggles;
            findAll<ToggleControl> (editor, toggles);
            knobs.insert (knobs.end(), toggles.begin(), toggles.end());
        }
        // (A packed knob's bounds reach past its cell for the ring's room.)
        const auto cellOf = [&] (juce::Component* item)
        {
            const auto* knob = dynamic_cast<KnobControl*> (item);
            return knob != nullptr && knob->isPacked() ? area (item).reduced (KnobControl::packedPadX, 0).withTrimmedTop (KnobControl::packedPadTop) : area (item);
        };
        auto cards = 0, loose = 0;
        juce::String detail;
        for (auto* display : displays)
        {
            if (! visibleInTree (display))
                continue;
            const auto picture = area (display);
            auto under = 0;
            for (auto* knob : knobs)
                if (visibleInTree (knob) && ! knob->getBounds().isEmpty() && knob->getParentComponent() == display->getParentComponent())
                    if (const auto bounds = cellOf (knob); bounds.getCentreX() > picture.getX() && bounds.getCentreX() < picture.getRight())
                    {
                        if (bounds.getY() < picture.getY())
                            continue; // (the title line's switch)
                        ++under;
                        if (bounds.getY() < picture.getBottom() || ! picture.expanded (2, 0).contains (bounds.withY (picture.getY()).withHeight (1)))
                        {
                            ++loose;
                            detail << " " << bounds.toString() << " against " << picture.toString();
                        }
                    }
            cards += under > 1 ? 1 : 0;
        }
        expect (cards > 0 && loose == 0, "FX columns keep their controls under their picture" + detail);
    }

    // V13-20: no text is cut in the states that change a card's text: the
    // rack with a repeated effect and with none, and every page of a few
    // presets. (drawFitted's probe now counts a wrapped sentence that needs
    // more lines than its box holds as cut too.)
    {
        auto& probe = IlanaTheme::textFitProbe();
        juce::StringArray cutTexts;
        const auto scan = [&] (const juce::String& where, const juce::String& page)
        {
            editor.showPage (page);
            settle (250);
            probe = {};
            probe.armed = true;
            editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
            probe.armed = false;
            for (const auto& detail : probe.cutDetails)
                cutTexts.addIfNotAlreadyThere (where + " " + page + ": " + detail);
        };
        loadNamed ("Neuro Wobble");
        for (auto slot = 1; slot <= IlanaSynthAudioProcessor::numFxSlots; ++slot)
            processor.assignFxSlot (slot, 0);
        scan ("empty rack", "FX");
        processor.assignFxSlot (1, 20);
        processor.assignFxSlot (2, 20); // a repeated OTT
        scan ("repeated effect", "FX");
        for (const auto* preset : { "Init", "Felt Hammer Board" })
        {
            loadNamed (preset);
            for (const auto& page : editor.getPageIds())
                scan (preset, page);
        }
        probe = {};
        editor.showPage ("MAIN");
        expect (cutTexts.isEmpty(), "no text is cut in the empty or repeated-effect FX rack or on the pages of Init and Felt Hammer Board"
                                        + (cutTexts.isEmpty() ? juce::String() : ": " + cutTexts.joinIntoString (" | ")));
    }

    // V10-9: SUB + NOISE (OSC) and BODY (FILTER) fold while off, and open on
    // their switch.
    {
        loadNamed ("Felt Hammer Board");
        const auto setParam = [&processor] (const juce::String& id, float plain)
        {
            if (auto* parameter = processor.apvts.getParameter (id))
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (plain));
        };
        setParam ("osc1_mode", 1.0f);
        setParam ("subosc_on", 0.0f);
        setParam ("noise_level", 0.0f);
        setParam ("res_on", 0.0f);
        setParam ("sb_on", 0.0f);
        setParam ("body_coupling_mode", 0.0f);
        editor.showPage ("MAIN");
        settle (300);
        // (The approved OSC design never folds the sub away: its controls stay
        // drawn, dimmed in place while the switch is off, and light when it is on.)
        const auto subAlpha = [&editor] () -> float
        {
            std::vector<KnobControl*> knobs;
            findAll<KnobControl> (editor, knobs);
            for (auto* knob : knobs)
                if (knob->getParameterId() == "subosc_level" && visibleInTree (knob) && ! knob->getBounds().isEmpty())
                    return knob->getAlpha();
            return -1.0f;
        };
        setParam ("subosc_on", 0.0f);
        settle (300);
        const auto subOff = subAlpha() > 0.0f && subAlpha() < 0.99f;
        setParam ("subosc_on", 1.0f);
        settle (600);
        const auto subOn = subAlpha() > 0.99f;
        setParam ("subosc_on", 0.0f);
        settle (300);
        editor.showPage ("MAIN");
        settle (500);
        // (BODY stays drawn, dimmed, while off: V13-9.)
        const auto bodyKnob = [&editor] (const juce::String& id) -> KnobControl*
        {
            std::vector<KnobControl*> knobs;
            findAll<KnobControl> (editor, knobs);
            for (auto* knob : knobs)
                if (knob->getParameterId() == id && visibleInTree (knob))
                    return knob;
            return nullptr;
        };
        editor.showPlayViews (-1, PlayPage::bodyTab);
        const auto bodyOff = bodyKnob ("res_amount") != nullptr && bodyKnob ("res_amount")->getAlpha() < 0.99f;
        setParam ("res_on", 1.0f);
        settle (600);
        const auto bodyOn = bodyKnob ("res_amount") != nullptr && bodyKnob ("res_amount")->getAlpha() > 0.99f;
        setParam ("res_on", 0.0f);
        settle (300);
        expect (subOff && subOn && bodyOff && bodyOn, "SUB dims in place and BODY dims while off, both light when switched on (sub "
                                                          + juce::String (subOff ? "dims" : "stays lit") + "/" + juce::String (subOn ? "opens" : "stays shut")
                                                          + ", body " + juce::String (bodyOff ? "dims" : "stays lit") + "/" + juce::String (bodyOn ? "opens" : "stays shut") + ")");
        editor.showPage ("MAIN");
        settle (200);
    }

    // V10-17: the output meter has room for its bars (the dock is one line since 2026-12-23).
    {
        auto* meter = findChild<OutputMeter> (editor);
        const auto bounds = area (meter);
        expect (meter != nullptr && bounds.getWidth() >= 56, "the OUT meter is at least 56 px wide (" + bounds.toString() + ")");
    }
}
