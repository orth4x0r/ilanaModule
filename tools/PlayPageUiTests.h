// The approved PLAY page (UI review 24): its cards' ink margins, the filter graphs' width and the
// two-line knob names. Included by Snapshot.cpp after OscTypeUiTests.h; runPlayPageTests runs from
// runUiTests, and alone with ILANA_UITEST_ONLY=PLAY.
#pragma once

// Where a card's content starts and ends, left and right, in pixels: the first and last column under the header
// that differs from the card's own fill (the most common colour inside it).
struct InkMargins { int left = -1, right = -1; };

inline InkMargins scanInkMargins (const juce::Image& image, juce::Rectangle<int> card, int header)
{
    const auto body = card.withTrimmedTop (header + 2).withTrimmedBottom (4).reduced (4, 0).getIntersection (image.getBounds());
    std::map<juce::uint32, int> counts;
    for (int y = body.getY(); y < body.getBottom(); y += 2)
        for (int x = body.getX(); x < body.getRight(); x += 2)
            ++counts[image.getPixelAt (x, y).getARGB()];
    juce::uint32 fill = 0;
    auto best = 0;
    for (const auto& [colour, count] : counts)
        if (count > best)
        {
            best = count;
            fill = colour;
        }
    const juce::Colour background (fill);
    const auto differs = [&] (int x)
    {
        for (int y = body.getY(); y < body.getBottom(); ++y)
        {
            const auto c = image.getPixelAt (x, y);
            if (std::abs ((int) c.getRed() - (int) background.getRed()) + std::abs ((int) c.getGreen() - (int) background.getGreen())
                    + std::abs ((int) c.getBlue() - (int) background.getBlue()) > 36)
                return true;
        }
        return false;
    };
    InkMargins margins;
    for (int x = body.getX(); x < body.getRight(); ++x)
        if (differs (x))
        {
            margins.left = x - card.getX();
            break;
        }
    for (int x = body.getRight() - 1; x >= body.getX(); --x)
        if (differs (x))
        {
            margins.right = card.getRight() - 1 - x;
            break;
        }
    return margins;
}

void runPlayPageTests (IlanaSynthAudioProcessor& processor, IlanaSynthAudioProcessorEditor& editor)
{
    processor.loadFactoryPreset (0);
    settle (400);
    editor.setSize (1060, 720);
    editor.showPage ("MAIN");
    settle (500);

    std::vector<KnobControl*> knobs;
    findAll<KnobControl> (editor, knobs);
    KnobControl* anchor = nullptr;
    for (auto* knob : knobs)
        if (knob->getParameterId() == "west_fold")
            anchor = knob;
    expect (anchor != nullptr && anchor->getParentComponent() != nullptr, "PLAY: the page is found by WEST's FOLD knob");
    if (anchor == nullptr || anchor->getParentComponent() == nullptr)
        return;

    auto* page = anchor->getParentComponent();
    const auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
    juce::String report, uneven;
    for (const auto& entry : juce::StringArray::fromTokens (page->getProperties()["playCards"].toString(), ";", ""))
    {
        const auto parts = juce::StringArray::fromTokens (entry, ",", "");
        if (parts.size() != 5)
            continue;
        auto card = juce::Rectangle<int> (parts[1].getIntValue(), parts[2].getIntValue(), parts[3].getIntValue(), parts[4].getIntValue());
        card = editor.getLocalArea (page, card);
        const auto margins = scanInkMargins (image, card, 31);
        report << parts[0] << " " << margins.left << "/" << margins.right << "  ";
        if (margins.left < 0 || margins.right < 0 || std::abs (margins.left - margins.right) > 2)
            uneven << parts[0] << " " << margins.left << "/" << margins.right << ", ";
    }
    std::cout << "  (PLAY ink margins left/right: " << report << ")" << std::endl;
    // Where the first filter's graph and dial block sit, for the vertical centring check.
    {
        std::vector<FilterDisplay*> graphs;
        findAll<FilterDisplay> (editor, graphs);
        KnobControl* cutoff = nullptr;
        for (auto* knob : knobs)
            if (knob->getParameterId() == "f1_cutoff")
                cutoff = knob;
        for (auto* graph : graphs)
            if (cutoff != nullptr && visibleInTree (graph))
            {
                const auto g = editor.getLocalArea (graph->getParentComponent(), graph->getBounds());
                const auto d = editor.getLocalArea (cutoff, cutoff->packedCell());
                std::cout << "  (PLAY F1 graph y " << g.getY() << ".." << g.getBottom() << ", cutoff cell y " << d.getY() << ".." << d.getBottom() << ")" << std::endl;
                break;
            }
    }
    // The number inside a dial keeps its share of the dial when the window zooms (it was a fixed size, so Live's
    // 200 % window, a second after it opened at design size, shrank it to a quarter of the dial).
    {
        const auto shareAt = [&] (int width, const char* id)
        {
            editor.setSize (width, width * 720 / 1060);
            settle (300);
            for (auto* knob : knobs)
                if (knob->getParameterId() == id && knob->isPacked())
                    return knob->packedNumberDevicePx() / knob->packedDialDevicePx();
            return -1.0f;
        };
        for (const auto* id : { "f1_cutoff", "west_fold" })
        {
            const auto small = shareAt (1060, id), big = shareAt (2120, id);
            expect (small > 0.2f && big > 0.2f && std::abs (big - small) < 0.06f,
                    juce::String ("PLAY: ") + id + "'s number keeps its share of the dial from 100 % to 200 % (" + juce::String (small, 3) + " vs " + juce::String (big, 3) + ")");
        }
        editor.setSize (1060, 720);
        settle (300);
    }
    expect (uneven.isEmpty(), "PLAY: every card's ink has equal left and right margins, within 2 px (" + uneven + ")");

    // UI review 26: a preset that loads with three oscillators squashed the module bands (band 2 at 89 px, not
    // 104), so ENVELOPE, LFO and BODY's second rows sat on their first rows' names. The bands are one height on
    // every patch, and no two of PLAY's knobs overlap.
    {
        const auto cardHeights = [page]
        {
            std::map<juce::String, int> heights;
            for (const auto& entry : juce::StringArray::fromTokens (page->getProperties()["playCards"].toString(), ";", ""))
                if (const auto parts = juce::StringArray::fromTokens (entry, ",", ""); parts.size() == 5)
                    heights[parts[0]] = parts[4].getIntValue();
            return heights;
        };
        const auto twoOscs = cardHeights();
        const auto threeIndex = processor.getFactoryPresetNames().indexOf ("Neuro Wobble");
        expect (threeIndex >= 0, "PLAY: Neuro Wobble (three oscillators) is a factory preset");
        if (threeIndex >= 0)
        {
            processor.loadFactoryPreset (threeIndex);
            settle (400);
            editor.setSize (1061, 721);
            settle (200);
            editor.setSize (1060, 720);
            settle (400);
            const auto threeOscs = cardHeights();
            juce::String changed;
            for (const auto& [name, height] : twoOscs)
                if (threeOscs.count (name) == 0 || threeOscs.at (name) != height)
                    changed << name << " " << height << " -> " << (threeOscs.count (name) != 0 ? threeOscs.at (name) : -1) << ", ";
            expect (changed.isEmpty(), "PLAY: the module bands keep their height with three oscillators (" + changed + ")");

            std::vector<KnobControl*> shown;
            for (auto* knob : knobs)
                if (knob->getParentComponent() == page && knob->isPacked() && visibleInTree (knob))
                    shown.push_back (knob);
            juce::String overlaps;
            for (size_t a = 0; a < shown.size(); ++a)
                for (size_t b = a + 1; b < shown.size(); ++b)
                    if (shown[a]->getBounds().reduced (KnobControl::packedPadX, 0).withTrimmedTop (KnobControl::packedPadTop)
                            .intersects (shown[b]->getBounds().reduced (KnobControl::packedPadX, 0).withTrimmedTop (KnobControl::packedPadTop)))
                        overlaps << shown[a]->getParameterId() << " / " << shown[b]->getParameterId() << ", ";
            expect (overlaps.isEmpty(), "PLAY: no two knobs overlap on a three-oscillator preset (" + overlaps + ")");
            processor.loadFactoryPreset (0);
            settle (400);
        }
    }

    // ilana on beta 1.4: with more envelopes than pills fit (AMP and FILT showed), the graph showed ENV 4 but no
    // pill did, so it couldn't be picked. The pill row now scrolls so the selected source is always among its pills.
    {
        for (int env = 1; env < 5; ++env)
            processor.setRevealed (IlanaSynthAudioProcessor::Module::Envelope, env, true);
        settle (600);
        juce::Component* card = nullptr;
        juce::Button* next = nullptr;
        juce::Button* previous = nullptr;
        std::vector<juce::Component*> all;
        findAll<juce::Component> (editor, all);
        for (auto* c : all)
            // (The arrows only show when the pills don't all fit; they step the envelopes either way.)
            if (visibleInTree (c) || c->getName().startsWith ("PLAY envelope card "))
            {
                if (c->getName() == "PLAY envelope card")
                    card = c;
                else if (c->getName() == "PLAY envelope card next")
                    next = dynamic_cast<juce::Button*> (c);
                else if (c->getName() == "PLAY envelope card previous")
                    previous = dynamic_cast<juce::Button*> (c);
            }
        expect (card != nullptr && next != nullptr && previous != nullptr, "PLAY: the ENVELOPE card and its arrows are found");
        if (card != nullptr && next != nullptr && previous != nullptr)
        {
            const auto shown = [card] { return juce::StringArray::fromTokens (card->getProperties()["shownSources"].toString(), ",", ""); };
            const auto selected = [card] { return card->getProperties()["selectedSource"].toString(); };
            // (Since ilana's arranger pass, 2026-10-29, the card is wide enough for all 5 pills; the stepping check
            // below still covers the narrow case if it comes back.)
            expect (shown().size() >= 2, "PLAY: the ENVELOPE card shows its pills (" + juce::String (shown().size()) + " pills)");
            juce::String missing;
            for (int i = 0; i < 10; ++i)
            {
                (i < 5 ? next : previous)->triggerClick();
                settle (30);
                if (! shown().contains (selected()))
                    missing << ModNames::source (selected().getIntValue()) << ", ";
            }
            expect (missing.isEmpty(), "PLAY: stepping through the 5 envelopes both ways, the selected one always has a pill on screen (" + missing + ")");
        }
        for (int env = 1; env < 5; ++env)
            processor.setRevealed (IlanaSynthAudioProcessor::Module::Envelope, env, false);
        settle (400);
    }

    // STRINGS, KEYS, BODY and BOARD share the panel their names open: each shows its own knobs and no other's, no control in
    // PLAY's headers touches another (Filter 2 in parallel is the fullest), and the cards line up (the approved
    // "Side by side", 2026-12-23).
    {
        auto* shell = dynamic_cast<IlanaSynthAudioProcessorEditor*> (&editor);
        const char* const owner[] { "sym_amount", "stretch", "res_amount", "sb_size" };
        const auto shownKnob = [&] (const char* id)
        {
            return std::any_of (knobs.begin(), knobs.end(), [&] (auto* knob) { return knob->getParameterId() == id && knob->getParentComponent()->getName() == "PLAY physical panel" && visibleInTree (knob); });
        };
        auto* parallel = processor.apvts.getParameter ("filters_parallel");
        expect (shell != nullptr && parallel != nullptr, "PLAY: the editor opens PLAY's tabs");
        if (shell != nullptr && parallel != nullptr)
        {
            juce::String wrong, touching;
            const auto wasParallel = parallel->getValue();
            for (const auto width : { 1060, 795 })
                for (const auto on : { 0.0f, 1.0f })
                {
                    editor.setSize (width, width * 720 / 1060);
                    parallel->setValueNotifyingHost (on);
                    for (int view = 0; view < 4; ++view)
                    {
                        shell->showPlayViews (juce::jmin (view, 2), view);
                        settle (350);
                        for (int other = 0; other < 4; ++other)
                            if (shownKnob (owner[other]) != (other == view))
                                wrong << owner[other] << " on tab " << view << ", ";
                        std::vector<juce::Component*> parts; // (a hovered dial's route dots lie over the header by design)
                        for (auto* child : page->getChildren())
                            if (child->isVisible() && dynamic_cast<KnobControl*> (child) == nullptr && dynamic_cast<ModDotStrip*> (child) == nullptr && child->getY() >= 0 && child->getHeight() <= 22)
                                parts.push_back (child);
                        for (size_t a = 0; a < parts.size(); ++a)
                            for (size_t b = a + 1; b < parts.size(); ++b)
                                if (parts[a]->getBounds().intersects (parts[b]->getBounds()))
                                    touching << width << " px, tab " << view << ": " << parts[a]->getName() << " " << parts[a]->getBounds().toString() << " / " << parts[b]->getName() << " " << parts[b]->getBounds().toString() << ", ";
                    }
                }
            expect (wrong.isEmpty(), "PLAY: STRINGS, KEYS, BODY and BOARD each show their own knobs only (" + wrong + ")");
            expect (touching.isEmpty(), "PLAY: no two header controls touch on any tab, serial or parallel (" + touching + ")");
            parallel->setValueNotifyingHost (wasParallel);
            shell->showPlayViews (0, 0);
            editor.setSize (1060, 720);
            settle (400);
        }
        std::map<juce::String, juce::Rectangle<int>> cards;
        for (const auto& entry : juce::StringArray::fromTokens (page->getProperties()["playCards"].toString(), ";", ""))
            if (const auto parts = juce::StringArray::fromTokens (entry, ",", ""); parts.size() == 5)
                cards[parts[0]] = { parts[1].getIntValue(), parts[2].getIntValue(), parts[3].getIntValue(), parts[4].getIntValue() };
        const auto sameColumn = [&] (const char* a, const char* b) { return cards[a].getX() == cards[b].getX() && cards[a].getRight() == cards[b].getRight(); };
        expect (cards.size() == 6 && sameColumn ("SUB", "NOISE") && sameColumn ("SUB", "PHYSICAL") && cards["SUB"].getHeight() == cards["NOISE"].getHeight(),
                "PLAY: SUB, NOISE and the body's list are one column");
        expect (cards["FILTER"].getY() == cards["ENVELOPE"].getY() && cards["FILTER"].getY() == cards["LFO"].getY()
                    && cards["FILTER"].getHeight() == cards["ENVELOPE"].getHeight() && cards["FILTER"].getHeight() == cards["LFO"].getHeight(),
                "PLAY: FILTER, ENVELOPE and LFO are one row");
        expect (cards["FILTER"].getX() == page->getWidth() - cards["LFO"].getRight() && cards["LFO"].getRight() == cards["SUB"].getRight(),
                "PLAY: the cards keep one margin at both sides");
    }

    // ilana 2026-12-23 ("2 with a slider in case theres more oscillators"): three oscillators stand side by side with no
    // slider; a fourth brings it, and dragging it brings the fourth column into view without moving anything else.
    {
        std::vector<OscColumnBar*> bars;
        findAll<OscColumnBar> (editor, bars);
        std::vector<OscPageViewport*> views;
        findAll<OscPageViewport> (editor, views);
        expect (bars.size() == 1 && ! views.empty(), "PLAY: the oscillators' slider is found");
        if (bars.size() == 1 && ! views.empty())
        {
            auto& bar = *bars.front();
            auto& view = *views.front();
            for (int osc = 1; osc < 3; ++osc)
                processor.addOscillator (osc);
            settle (500);
            const auto cardsBefore = page->getProperties()["playCards"].toString();
            const auto third = view.getPage()->getCardBounds (2);
            expect (! visibleInTree (&bar) && third.getRight() <= view.getWidth(), "PLAY: three oscillators fit side by side with no slider ("
                                                                                       + third.toString() + " in " + juce::String (view.getWidth()) + ")");
            processor.addOscillator (3);
            settle (500);
            expect (visibleInTree (&bar) && ! bar.getBounds().intersects (view.getBounds()), "PLAY: a fourth oscillator brings the slider under the columns");
            bar.setCurrentRangeStart (bar.getMaximumRangeLimit());
            settle (300);
            const auto fourth = view.getPage()->getCardBounds (3).translated (-view.getViewPositionX(), 0);
            expect (fourth.getX() >= 0 && fourth.getRight() <= view.getWidth() && page->getProperties()["playCards"].toString() == cardsBefore,
                    "PLAY: the slider brings the fourth oscillator into view, whole, and nothing else moves (" + fourth.toString() + ")");
            view.jumpTo (0);
            processor.loadFactoryPreset (0);
            settle (400);
        }
    }

    // The "+ n more" link counts what the column leaves out, and stands inside the column whatever the type.
    for (const auto type : { 1, 2, 3 }) // Physical, Sample, Granular
    {
        auto* mode = processor.apvts.getParameter ("osc1_mode");
        mode->setValueNotifyingHost (mode->convertTo0to1 ((float) type));
        settle (500);
        std::vector<QuietLink*> links;
        findAll<QuietLink> (*page, links);
        const QuietLink* more = nullptr;
        for (auto* link : links)
            if (visibleInTree (link) && link->getText().endsWith (" more"))
                more = link;
        const auto count = more != nullptr ? more->getText().getIntValue() : 0;
        expect (count > 0 && count < 40 && more->getRight() <= OscPage::columnWidth && more->getWidth() >= more->preferredWidth(),
                "PLAY: oscillator type " + juce::String (type) + " says how many controls wait on the wide card, inside its column (" + juce::String (count) + ")");
    }
    processor.loadFactoryPreset (0);
    settle (300);

    // "All controls": the oscillator's wide card over the page; Escape closes it.
    if (auto* play = dynamic_cast<PlayPage*> (page))
    {
        play->openFullView (0);
        settle (300);
        auto* full = play->getFullView();
        expect (full != nullptr && full->getPage().getFullOscillator() == 0 && full->getPage().getBottom() <= play->getHeight(),
                "PLAY: All controls opens the oscillator's wide card, whole");
        if (full != nullptr)
            full->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        settle (300);
        expect (play->getFullView() == nullptr, "PLAY: Escape closes All controls");
    }

    // Slow scrolling over the oscillator cards, one Linux notch (50/256) at a time with the wheel resting between
    // them: the cards' resting places never pull the view back the way it came (GitHub issue #233).
    {
        for (int osc = 2; osc < 6; ++osc)
            processor.addOscillator (osc);
        editor.showPage ("MAIN");
        settle (500);
        std::vector<OscPageViewport*> views;
        findAll<OscPageViewport> (editor, views);
        OscPageViewport* view = nullptr;
        for (auto* candidate : views)
            if (visibleInTree (candidate) && candidate->getPage() != nullptr && candidate->getPage()->getWidth() > candidate->getWidth() + 100)
                view = candidate;
        expect (view != nullptr, "PLAY: six oscillators overflow their area");
        if (view != nullptr)
            for (const auto up : { false, true })
            {
                const auto bottom = view->getPage()->getWidth() - view->getWidth();
                view->jumpTo (up ? bottom : 0);
                juce::MouseWheelDetails wheel {};
                wheel.deltaY = (up ? 50.0f : -50.0f) / 256.0f;
                auto last = view->getViewPositionX();
                auto backwards = 0;
                for (int notch = 0; notch < bottom / 29 + 3; ++notch)
                {
                    const juce::Point<float> at { 40.0f, 40.0f };
                    view->mouseWheelMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys {}, 1.0f, 0.0f, 0.0f,
                                                            0.0f, 0.0f, view, view, juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), 1, false),
                                          wheel);
                    for (int step = 0; step < 10; ++step)
                    {
                        settle (20);
                        const auto now = view->getViewPositionX();
                        if (up ? now > last : now < last)
                            ++backwards;
                        last = now;
                    }
                }
                settle (400);
                expect (backwards == 0, juce::String ("PLAY: slow scrolling ") + (up ? "up" : "down") + " never moves back (" + juce::String (backwards) + " steps did)");
                expect (view->getViewPositionX() == (up ? 0 : bottom), juce::String ("PLAY: slow scrolling ") + (up ? "back reaches the first" : "on reaches the last"));
            }
        processor.loadFactoryPreset (0);
        settle (300);
    }
}
