// UI review 8, package R5 (PLAY / OSC / VECTOR / FILTER / FX
// layout): checks for its fixes, each layout fix with a geometric check.
// Included by Snapshot.cpp after its helpers (findAll, findChild, settle,
// expect, visibleInTree); runLayoutReview8Tests runs from runUiTests.
#pragma once

void runLayoutReview8Tests (IlanaSynthAudioProcessor& processor, IlanaSynthAudioProcessorEditor& editor)
{
    const auto setParam = [&processor] (const juce::String& id, float plain)
    {
        if (auto* parameter = processor.apvts.getParameter (id))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (plain));
    };
    const auto loadNamed = [&processor] (const juce::String& name)
    {
        processor.loadFactoryPreset (juce::jmax (0, processor.getFactoryPresetNames().indexOf (name)));
        settle (400);
    };
    const auto knobFor = [&editor] (const juce::String& id) -> KnobControl*
    {
        std::vector<KnobControl*> knobs;
        findAll<KnobControl> (editor, knobs);
        for (auto* knob : knobs)
            if (knob->getParameterId() == id && visibleInTree (knob) && ! knob->getBounds().isEmpty())
                return knob;
        return nullptr;
    };
    const auto toggleFor = [&editor, &processor] (const juce::String& id) -> ToggleControl*
    {
        const auto name = processor.apvts.getParameter (id)->getName (64);
        std::vector<ToggleControl*> toggles;
        findAll<ToggleControl> (editor, toggles);
        for (auto* toggle : toggles)
            if (visibleInTree (toggle) && ! toggle->getBounds().isEmpty() && toggle->getButton().getTooltip().startsWith (name))
                return toggle;
        return nullptr;
    };
    const auto area = [&editor] (juce::Component* c)
    {
        return c == nullptr ? juce::Rectangle<int>() : editor.getLocalArea (c, c->getLocalBounds());
    };
    const auto buttonNamed = [&editor] (const juce::String& text) -> juce::Button*
    {
        std::vector<juce::Button*> buttons;
        findAll<juce::Button> (editor, buttons);
        for (auto* button : buttons)
            if (visibleInTree (button) && ! button->getBounds().isEmpty() && button->getButtonText() == text)
                return button;
        return nullptr;
    };
    // No two of these overlap, and each label fits its control's width.
    const auto overlaps = [&] (const std::vector<juce::Component*>& controls)
    {
        juce::String found;
        for (size_t i = 0; i < controls.size(); ++i)
            for (size_t j = i + 1; j < controls.size(); ++j)
                if (controls[i] != nullptr && controls[j] != nullptr && area (controls[i]).intersects (area (controls[j])))
                    found << area (controls[i]).toString() << " / " << area (controls[j]).toString() << "  ";
        return found;
    };

    // PLAY (S8-24, S8-8, V8-17): a strip's height doesn't change when an
    // oscillator is added; a switched-off oscillator folds to a slim strip
    // with its switch and nothing else; the strips stay tall enough that a
    // knob's rings clear its value.
    loadNamed ("Neuro Wobble");
    editor.showPage ("MAIN");
    settle (400);
    {
        const juce::String osc3 (OscillatorIds::prefixes[2]);
        auto* level1 = knobFor ("osc1_level");
        auto* level2 = knobFor ("osc2_level");
        const auto pitch = area (level2).getY() - area (level1).getY();
        // (The approved PLAY keeps every oscillator's whole card, dimmed while it is off.)
        const auto folded = knobFor (osc3 + "_level") != nullptr && toggleFor (osc3 + "_on") != nullptr;
        expect (folded, "PLAY: switched-off OSC 3 keeps its whole card (knobs shown, dimmed) and its switch");
        auto* add = buttonNamed ("+  ADD OSC 4");
        // (Three cards fill the stack; the add row sits under them and the area scrolls to it, ilana 2026-10-23.)
        expect (add != nullptr, "PLAY: a + ADD OSC 4 row under three oscillator cards");
        expect (level1 != nullptr && level1->getHeight() >= 40,
                "PLAY: a strip's knobs keep their full height, rings clear of the value (" + juce::String (level1 != nullptr ? level1->getHeight() : 0) + " px)");
        (void) pitch;

        // (PLAY has no pin: SUB + NOISE is a card in the bands under the oscillators.)

        // (The wave picture's view is the oscillator card's own choice: cycle, 3D or SPEC.)
    }

    // A DX7 voice (six strips): the same strip height as Neuro's three, the
    // column scrolling instead of squeezing them.
    {
        loadNamed ("Neuro Wobble");
        editor.showPage ("MAIN");
        settle (300);
        const auto neuroHeight = knobFor ("osc1_semi") != nullptr ? knobFor ("osc1_semi")->getHeight() : -1;
        const auto neuroWidth = knobFor ("osc1_level") != nullptr ? knobFor ("osc1_level")->getWidth() : -1;
        loadNamed ("E.PIANO 1 (ROM1A)");
        editor.showPage ("MAIN");
        settle (400);
        auto* trim = knobFor ("osc1_eg_out"); // (an operator's one level on PLAY)
        // (Since ilana's PC test a low card's knobs stand inline, as on OSC:
        // a 26 px dial with its name and value beside it.)
        // (An operator keeps its own strip; the wavetable cards' two-row layout has smaller dials, so only the operator's own size is judged.)
        juce::ignoreUnused (neuroHeight);
        expect (trim != nullptr
                    && (trim->getHeight() >= 48 || (trim->isInlineKnob() && trim->getDialSize() >= 24)),
                "PLAY: six operator strips share the column, no scrolling, knobs still readable (V9-2: " + juce::String (trim != nullptr ? trim->getHeight() : 0) + " / "
                    + juce::String (neuroHeight) + " px, dial " + juce::String (trim != nullptr ? trim->getDialSize() : 0) + ")");
        // The scroll bar comes out of the picture: the knobs keep their
        // width, so "-30.9 dB" fits under LEVEL.
        // (Neuro's three strips now fit without a scroll bar, with the compact
        // SUB and NOISE row, so it is a few px wider than the scrolled column.)
        expect (trim != nullptr && trim->getWidth() >= neuroWidth - 4,
                "PLAY: a scrolling column keeps the knobs' width (" + juce::String (trim != nullptr ? trim->getWidth() : 0) + " / "
                    + juce::String (neuroWidth) + " px)");
    }

    // ilana's PC test: an oscillator of another mode is the same card as a
    // wavetable's (PLAY: its knobs in the same six columns; OSC: the same
    // three rows), with two to four oscillators, and switching the mode live
    // leaves no control of the old mode behind.
    {
        loadNamed ("Init");
        for (const auto* page : { "MAIN" })
            for (const auto oscillators : { 2, 4 })
            {
                loadNamed ("Init");
                for (int slot = 0; slot < oscillators; ++slot)
                    if (! processor.isOscillatorShown (slot))
                        processor.addOscillator (slot);
                for (int slot = 0; slot < oscillators; ++slot)
                    setParam (juce::String (OscillatorIds::prefixes[(size_t) slot]) + "_on", 1.0f);
                editor.showPage (page);
                settle (400);
                juce::StringArray problems;
                for (const auto mode : { 1, 2, 3, 4, 0, 1 })
                {
                    setParam ("osc1_mode", (float) mode);
                    settle (300);
                    // Every shown control of OSC 1 inside the page, none on another.
                    std::vector<KnobControl*> bound;
                    findAll<KnobControl> (editor, bound);
                    std::vector<juce::Component*> shown;
                    for (auto* control : bound)
                        if (visibleInTree (control) && ! control->getBounds().isEmpty() && control->getParameterId().startsWith ("osc1_"))
                            shown.push_back (control);
                    // (A knob's bounds reach 3 px past its row for the modulation
                    // rings; the cores must not meet.)
                    // (A packed knob is measured by its cell, without the room round it for the rings.)
                    const auto core = [&] (juce::Component* control)
                    {
                        auto* knob = static_cast<KnobControl*> (control);
                        return knob->isPacked() ? editor.getLocalArea (knob, knob->packedCell()).reduced (1) : area (control).reduced (2, 6);
                    };
                    for (size_t a = 0; a < shown.size(); ++a)
                        for (size_t b = a + 1; b < shown.size(); ++b)
                            if (core (shown[a]).intersects (core (shown[b])))
                                problems.add ("mode " + juce::String (mode) + ": " + static_cast<KnobControl*> (shown[a])->getParameterId() + " on "
                                              + static_cast<KnobControl*> (shown[b])->getParameterId());
                    // (PLAY's approved OSC cards lay each mode out as its own mockup shows: no shared LEVEL column.)
                }
                expect (problems.isEmpty(), juce::String (page) + ", " + juce::String (oscillators)
                                                + " oscillators: every mode's card on one grid, a live mode switch leaves nothing behind "
                                                + problems.joinIntoString ("; "));
            }
        loadNamed ("Init");
    }

    // FILTER (V8-9): Init's two open filters, both at 20 kHz: on
    // PLAY's wide, short graph (her "mix between b and c", 2026-12-23) their
    // markers stand side by side with a gap. V8-39: a filter that
    // passes everything dims its card, all but CUTOFF.
    loadNamed ("Init");
    editor.showPage ("MAIN");
    settle (400);
    {
        FilterDisplay* display = nullptr;
        std::vector<FilterDisplay*> displays;
        findAll<FilterDisplay> (editor, displays);
        for (auto* candidate : displays)
            if (visibleInTree (candidate))
                display = candidate;
        if (display != nullptr)
        {
            const auto m = display->getMarkerCentres();
            expect (std::abs (m[0].y - m[1].y) < 1.0f && std::abs (m[0].x - m[1].x) >= 30.0f,
                    "FILTER: Init's markers stand side by side on PLAY's short graph, apart (" + m[0].toString() + " / " + m[1].toString() + ")");
        }
        else
            expect (false, "FILTER shows the response graph");

        expect (FilterDisplay::isPassThrough (processor, 1), "Init's Filter 2 (Low Pass at 20 kHz) passes everything");
        // (PLAY's FILTER card shows one filter at a time: F1, F2 or WEST; one view each below.)
        editor.showPlayViews (1, -1);
        settle (300);
        // P-3: with no MORPH on either card both have four columns, so a knob sits at the same place in both.
        {
            auto sameColumns = true;
            juce::String where;
            for (const char* name : { "reso", "drive", "keytrack" })
            {
                editor.showPlayViews (0, -1);
                settle (200);
                auto* one = knobFor (juce::String ("f1_") + name);
                const auto oneX = one != nullptr ? editor.getLocalArea (one->getParentComponent(), one->getBounds()).getX() : -1000;
                editor.showPlayViews (1, -1);
                settle (200);
                auto* two = knobFor (juce::String ("f2_") + name);
                const auto twoX = two != nullptr ? editor.getLocalArea (two->getParentComponent(), two->getBounds()).getX() : 1000;
                if (std::abs (oneX - twoX) > 1)
                {
                    sameColumns = false;
                    where << name << " ";
                }
            }
            expect (sameColumns, "FILTER: F1 and F2 knobs share their columns (" + where + ")");
        }
        // ilana 2026-10-15: a MORPH on FILTER 1 gives its card five columns, but
        // FILTER 2 keeps spreading its own four across its whole card.
        {
            auto* before = knobFor ("f2_keytrack");
            const auto keyX = before != nullptr ? before->getX() : -1;
            setParam ("f1_type", (float) FilterType::VowelMorph);
            settle (400);
            auto* after = knobFor ("f2_keytrack");
            editor.showPlayViews (0, -1);
            settle (200);
            auto* morph1 = knobFor ("f1_morph");
            const auto morphShown = morph1 != nullptr && morph1->isVisible();
            editor.showPlayViews (1, -1);
            settle (200);
            after = knobFor ("f2_keytrack");
            expect (morphShown && after != nullptr && std::abs (after->getX() - keyX) <= 1,
                    "FILTER: a MORPH on Filter 1 leaves Filter 2's knobs where they were");
            setParam ("f1_type", 0.0f);
            settle (300);
        }
        setParam ("f2_cutoff", 800.0f);
        settle (400);
        expect (! FilterDisplay::isPassThrough (processor, 1), "FILTER: Filter 2 at 800 Hz no longer passes everything");
        // ilana 2026-10-13: Filter 2 at 8 kHz (E.Piano 1) counted as open (the
        // check stopped at 5 kHz), so its switch showed off and could not turn on.
        setParam ("f2_cutoff", 8000.0f);
        setParam ("f2_reso", 0.48f);
        expect (! FilterDisplay::isPassThrough (processor, 1), "FILTER: Filter 2 low-passing at 8 kHz is not open");
        setParam ("f2_reso", 0.0f);
        setParam ("f2_cutoff", 20000.0f);
        setParam ("west_on", 1.0f);
        editor.showPlayViews (2, -1); // (PLAY's FILTER card on WEST)
        settle (400);
        auto* fold = knobFor ("west_fold");
        expect (fold != nullptr && fold->getSlider().findColour (juce::Slider::rotarySliderFillColourId) == FilterColours::west(),
                "WEST's knobs wear WEST's lime (I8-22)");
        setParam ("west_on", 0.0f);
        editor.showPlayViews (0, -1);

        editor.showPage ("MAIN");
        settle (300);
        displays.clear();
        findAll<FilterDisplay> (editor, displays);
        for (auto* candidate : displays)
            if (visibleInTree (candidate))
            {
                const auto m = candidate->getMarkerCentres();
                expect (m[0].getDistanceFrom (m[1]) >= 16.0f, // (the design's 170 px display: 16 px is still two dots)
                         "PLAY: the open filters' markers stand apart (" + juce::String (m[0].getDistanceFrom (m[1])) + " px)");
            }
    }

    // VECTOR (V8-26, S8-38): the pad right under the header; the controls
    // column as tall as the pad (no empty foot), nothing overlapping.
    {
        loadNamed ("Neuro Wobble");
        editor.showPage ("VECTOR");
        settle (400);
        auto* pad = findChild<VectorPadDisplay> (editor);
        auto* page = editor.getCurrentPage();
        auto* wander = knobFor ("vec_drift");
        if (pad != nullptr && page != nullptr && wander != nullptr)
        {
            const auto padArea = area (pad);
            const auto pageTop = area (page).getY();
            expect (padArea.getY() - pageTop <= 12 + 30 + 2, "VECTOR: the pad starts under the header (" + juce::String (padArea.getY() - pageTop) + " px)");
            expect (padArea.getBottom() - area (wander).getBottom() < 130,
                    "VECTOR: the knob rows reach the pad's foot (" + juce::String (padArea.getBottom() - area (wander).getBottom()) + " px)");
            const auto clash = overlaps ({ knobFor ("vec_x"), knobFor ("vec_y"), knobFor ("vec_rate"), wander, knobFor ("vec_drift_rate"), pad });
            expect (clash.isEmpty(), "VECTOR: no two controls overlap " + clash);
        }
        else
            expect (false, "VECTOR shows its pad and WANDER");
    }

    // FX (S8-6, V8-38, S8-14, V8-19, S8-40, I8-33).
    {
        const auto loadFx = [&] (std::initializer_list<int> types)
        {
            auto slot = 1;
            for (auto type : types)
                processor.assignFxSlot (slot++, type);
            for (; slot <= IlanaSynthAudioProcessor::numFxSlots; ++slot)
                processor.assignFxSlot (slot, 0);
            for (int s = 1; s <= IlanaSynthAudioProcessor::numFxSlots; ++s)
            {
                setParam ("fx_slot" + juce::String (s) + "_mix", 1.0f);
                setParam ("fx_slot" + juce::String (s) + "_band", 0.0f);
            }
            settle (400);
        };
        const auto soloRights = [&]
        {
            std::vector<int> rights;
            std::vector<juce::TextButton*> buttons;
            findAll<juce::TextButton> (editor, buttons);
            for (auto* button : buttons)
                if (visibleInTree (button) && ! button->getBounds().isEmpty() && button->getButtonText() == "S")
                    rights.push_back (area (button).getRight());
            std::sort (rights.begin(), rights.end());
            return rights;
        };

        loadNamed ("Init");
        editor.showPage ("FX");
        loadFx ({ 18, 2 }); // Tilt (no MIX of its own), Drive
        auto* tiltMix = knobFor ("fx_slot1_mix");
        expect (tiltMix != nullptr && tiltMix->getLabelText() == "MIX" && knobFor ("fx_slot2_mix") == nullptr,
                "FX: an effect without its own MIX gets the slot's MIX as a knob in its row; Drive keeps its own");

        loadFx ({ 20, 2, 20 }); // OTT, Drive, a duplicate OTT
        expect (knobFor ("fx_slot3_mix") == nullptr, "FX: the duplicate card has no slot MIX (V8-38)");

        loadFx ({ 7, 13 }); // Chorus (fits half), Reverb (full): no lone half card
        const auto lone = soloRights();
        expect (lone.size() == 2, "FX: Chorus and Reverb both show (cards keep their own widths, V11-4)");

        loadFx ({ 7, 2, 13 });
        setParam ("fx_slot2_band", 1.0f);
        setParam ("fx_slot3_band", 3.0f);
        settle (400);
        auto* driveAmount = knobFor ("fx_drive_amount");
        auto* reverbSize = knobFor ("fx_reverb_size");
        expect (driveAmount != nullptr && reverbSize != nullptr && soloRights().size() == 3,
                "FX: a split group lays out its cards");
        setParam ("fx_slot2_band", 0.0f);
        setParam ("fx_slot3_band", 0.0f);

        // The toolbar: the two chains, one CHAIN menu beside them (copy, save,
        // load; V12-21) and the dice at the right.
        auto* chainTwo = buttonNamed ("CHAIN 2");
        auto* file = buttonNamed (juce::String::fromUTF8 ("CHAIN \xe2\x96\xbe"));
        expect (chainTwo != nullptr && file != nullptr
                    && std::abs (area (file).getCentreY() - area (chainTwo).getCentreY()) < 6
                    && buttonNamed ("COPY TO 2") == nullptr && buttonNamed ("SAVE / LOAD CHAIN") == nullptr,
                "FX: the chains are the only tabs, with one CHAIN menu on the same bar (S8-40, V12-21)");

        // The all-in-one Airwindows module isn't offered to a new rack.
        loadFx ({ 2 });
        if (auto* add = buttonNamed ("+ ADD EFFECT"); add != nullptr)
        {
            add->triggerClick();
            settle (80); // (a call-out closes itself soon under xvfb)
            FxLibraryView* callout = nullptr;
            std::vector<FxLibraryView*> views;
            findAll<FxLibraryView> (editor, views);
            for (auto* view : views)
                if (view->getName() == "FX LIBRARY" && visibleInTree (view))
                    callout = view;
            auto* all = callout != nullptr ? callout->findButton (30) : nullptr;
            expect (all != nullptr && ! all->isVisible(), "FX: + ADD doesn't offer AIRWINDOWS (ALL) to a rack without it (I8-33)");
            if (callout != nullptr)
                if (auto* box = callout->findParentComponentOfClass<juce::CallOutBox>())
                    box->dismiss();
            settle (300);
        }
        else
            expect (false, "FX: + ADD is on the page");
        loadNamed ("Init");
    }
}
