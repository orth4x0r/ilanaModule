#include "FmInputPages.h"

#include "PageHelpers.h"

FmPage::FmPage (IlanaSynthAudioProcessor& p)
    : processorRef (p),
      diagram (p),
      algorithms (p),
      outputView (p),
      envelope (p, OperatorEnvEditor::Place::fmCard),
      pageTabs ({ "Basic", "DX7 1-16", "DX7 17-32" }, { fmColour(), fmColour(), fmColour() }, false),
      mode (p.apvts, "fm_mode", "MODE"),
      hardSync (p.apvts, "hard_sync", "SYNC 2 TO 1"),
      effectRules (p)
{
    setOpaque (true); // paint() covers every pixel (paintPageBackground first); the editor skips its ground under it
        addAll (*this, diagram, algorithms, pageTabs, mode, hardSync);
        diagram.onSelectOperator = [this] (int op) { selectOperator (op); };
        outputView.setEdgeToEdge();
        addChildComponent (outputView);
        PageLook::styleSwitch (hardSync);
        PageLook::styleMenu (mode, true);
        ringMod = std::make_unique<KnobControl> (p.apvts, "ring_mod", "RING MOD", fmColour(), false);
        PageLook::styleDial (*ringMod, extrasDial, 15.0f);
        addAndMakeVisible (*ringMod);

        pageTabs.setFlat (PageLook::noteSize);
        // The algorithm pages, on the title heading's line; the heading
        // names the cell under the mouse.
        pageTabs.setTooltip ("Basic: simple routings for any oscillators. DX7: the DX7's 32 algorithms, under their own numbers.");
        pageTabs.setSelected (algorithms.getPage(), false);
        pageTabs.onSelect = [this] (int page) { algorithms.setPage (page); };
        algorithms.onPageChanged = [this] { pageTabs.setSelected (algorithms.getPage(), false); };
        algorithms.onHoverChanged = [this] (const juce::String& name)
        {
            hoverAlgorithm = name;
            repaint (algorithmsTitle);
        };

        for (int source = 0; source < OscillatorIds::count; ++source)
        {
            for (int target = 0; target < OscillatorIds::count; ++target)
            {
                auto knob = std::make_unique<KnobControl> (p.apvts, FmDiagram::routeId (source, target), "",
                                                           FmDiagram::oscColour (source), false);
                knob->setPackedDial (30.0f);
                addAndMakeVisible (*knob);
                knobs[(size_t) source][(size_t) target] = std::move (knob);
            }

            for (int target = 0; target < OscillatorIds::count; ++target)
            {
                // (ilana, 2026-10-29: the depth on the cable itself, PATCH's way; the same parameter as the ROUTES
                // list's knob, so both automate and take modulation.)
                auto handle = std::make_unique<KnobControl> (p.apvts, FmDiagram::routeId (source, target), "", FmDiagram::oscColour (source), false);
                handle->setPackedDial (30.0f);
                addChildComponent (*handle);
                cableKnobs[(size_t) source][(size_t) target] = std::move (handle);
            }

            outs[(size_t) source] = std::make_unique<ToggleControl> (
                p.apvts, juce::String (OscillatorIds::prefixes[(size_t) source]) + "_out", "HEARD");
            addAndMakeVisible (*outs[(size_t) source]);

            noiseKnobs[(size_t) source] = std::make_unique<KnobControl> (p.apvts, "fm_noise" + juce::String (source + 1), "",
                                                                          noiseColour(), false);
            noiseKnobs[(size_t) source]->setPackedDial (30.0f);
            addAndMakeVisible (*noiseKnobs[(size_t) source]);

            const juce::String prefix (OscillatorIds::prefixes[(size_t) source]);
            operators[(size_t) source] = std::make_unique<OperatorControls> (p.apvts, prefix, FmDiagram::oscColour (source), source);
            for (auto* control : operators[(size_t) source]->all())
                addChildComponent (control);

            {
                // The look of its card, once: menus as words, PLAY's rings.
                auto& controls = *operators[(size_t) source];
                for (auto* menu : { &controls.tune, &controls.snap, &controls.ampEnv, &controls.feedbackType })
                {
                    PageLook::styleMenu (*menu);
                    menu->setLabelText ({});
                }
            }
            // FB TYPE only acts with a feedback route (I6-10).
            effectRules.add (operators[(size_t) source]->feedbackType,
                             effectRules.isAbove (FmDiagram::routeId (source, source), 0.0005f));
        }

        // The noise operator's colour, at the head of its row (V6-14).
        noiseColourKnob = std::make_unique<KnobControl> (p.apvts, "fm_noise_color", "", noiseColour(), false);
        PageLook::styleDial (*noiseColourKnob, extrasDial, 15.0f);
        addAndMakeVisible (*noiseColourKnob);
        // Its noise type: the colour knob's own noise, or one of the NOISE card's colours.
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (p.apvts.getParameter ("fm_noise_type")))
            noiseTypeMenu.addItemList (choice->getAllValueStrings(), 1);
        noiseTypeMenu.setTooltip (describeParameter ("fm_noise_type"));
        PageLook::styleMenu (noiseTypeMenu);
        noiseTypeMenu.getProperties().set ("textPrefix", "NOISE");
        addAndMakeVisible (noiseTypeMenu);
        noiseTypeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (p.apvts, "fm_noise_type", noiseTypeMenu);

        addRouteLink.setText ("Add");
        addRouteLink.setBright();
        addRouteLink.setTooltip ("Add an FM route: pick the oscillator that modulates, then the one it modulates. Or drag from one box to another in the picture.");
        addRouteLink.onClick = [this] { showAddRouteMenu(); };
        addAndMakeVisible (addRouteLink);
        ringMod->setLabelText ("RING MOD");
        noiseColourKnob->setLabelText ("COLOUR");

        for (const auto* prefix : OscillatorIds::prefixes)
            for (const auto* suffix : { "_tune", "_amp_env", "_on", "_mode" })
                tuneValues.push_back (p.apvts.getRawParameterValue (juce::String (prefix) + suffix));

        // The operator picker (the one oscillator picker, I8-10) and, past
        // it, the link to the voice's OP PITCH and OP LFO on MOD: a link,
        // not a seventh operator tab (V8-21), there only while an oscillator
        // plays the Operator Env.
        picker.onPick = [this] (int op) { selectOperator (op); };
        addAndMakeVisible (picker);
        picker.setNumbersOnly();
        pitchLfoLink.setButtonText (juce::String::fromUTF8 ("OP PITCH \xc2\xb7 OP LFO"));
        pitchLfoLink.setTooltip ("The Operator Env's pitch envelope (OP PITCH) and LFO (OP LFO), for the whole voice: every "
                                 "oscillator on the Operator Env follows them. Click: their editors, by their chips in the dock.");
        pitchLfoLink.onClick = [] { FmOperatorInfo::openPitchAndLfo(); };
        addChildComponent (pitchLfoLink);
        // An oscillator of another type: one click makes it an FM / DX7
        // operator (the same sound, the operator's controls).
        makeOperator.setButtonText ("Switch to FM / DX7");
        makeOperator.setTooltip ("Make this oscillator an FM / DX7 operator: it sounds the same, and gets ratio and fixed tuning and the OP ENV");
        makeOperator.onClick = [this]
        {
            OscRole::chooseMode (processorRef, selectedOperator, OscMode::fmOperator);
            updateOperatorVisibility();
            resized();
            repaint();
        };
        addChildComponent (makeOperator);
        addChildComponent (envelope);

        refreshShown();
        refreshFmInputs (true);
        selectOperator (shown.empty() ? 0 : shown.front());
        startTimerHz (12);
        IlanaTheme::identityColourListeners (&p).add (this);
    }

void FmPage::identityColoursChanged ()
{
    for (int source = 0; source < OscillatorIds::count; ++source)
    {
        const auto colour = FmDiagram::oscColour (source);
        for (auto& knob : knobs[(size_t) source])
            knob->setIdentityColour (colour);
        for (auto& knob : cableKnobs[(size_t) source])
            knob->setIdentityColour (colour);
        auto& controls = *operators[(size_t) source];
        for (auto* knob : { &controls.ratio, &controls.fixedHz, &controls.semi, &controls.fine, &controls.level,
                            &controls.keyLevel, &controls.egOut, &controls.feedback })
            knob->setIdentityColour (colour);
    }
    envelope.refreshColours();
    ampGraphOperator = -1; // the graph is made again in the operator's colour
    updateOperatorVisibility();
    resized();
    repaint();
}

void FmPage::selectOperator (int op)
{
    selectedOperator = juce::jlimit (0, OscillatorIds::count - 1, op);
    picker.setSelectedOsc (selectedOperator);
    diagram.setSelectedOperator (selectedOperator);
    envelope.selectOperator (selectedOperator);
    updateOperatorVisibility();
    resized();
    repaint();
}

void FmPage::paint (juce::Graphics& g)
{
    using namespace PageLook;
    IlanaTheme::paintPageBackground (g, getLocalBounds());
    paintPanel (g, algorithmCard, "FM", IlanaTheme::Ui::text, hoverAlgorithm.isNotEmpty() ? hoverAlgorithm : getAlgorithmLabel(),
                algorithmsTitle.getRight() - pageTabs.getX() + 8);

    paintPanel (g, operatorCard, "OSC " + juce::String (selectedOperator + 1), FmDiagram::oscColour (selectedOperator), {}, 0, bigTitleSize);
    if (! usesOperatorEnv (selectedOperator) && ampGraph == nullptr)
    {
        // (An envelope with no stages to draw here, or none.)
        const auto well = operatorCard.withTrimmedTop (header).withHeight (envelopeHeight);
        g.setColour (IlanaTheme::Ui::well);
        g.fillRect (well);
        paintNote (g, "Edit this envelope on PLAY", well, juce::Justification::centred);
    }
    paintNote (g, "Feedback type", feedbackTypeName, juce::Justification::centredLeft, IlanaTheme::Ui::text3, nameSize);

    paintRoutes (g);
}

void FmPage::visibilityChanged ()
{
    if (isVisible())
        algorithms.refreshMatch();
}

void FmPage::timerCallback ()
{
    if (! isVisible())
        return;

    const auto tuneChanged = [this]
    {
        auto changed = false;
        for (size_t i = 0; i < tuneValues.size(); ++i)
        {
            const auto value = tuneValues[i] != nullptr ? juce::roundToInt (tuneValues[i]->load()) : 0;
            changed = changed || value != lastTune[i];
            lastTune[i] = value;
        }
        return changed;
    }();

    // (Visible, not showing: an offscreen editor, as in the UI test,
    // keeps its page current too.)
    if (isVisible())
    {
        algorithms.refreshMatch();
        effectRules.apply();

        if (const auto label = getAlgorithmLabel(); label != lastAlgorithmLabel)
        {
            lastAlgorithmLabel = label;
            repaint (algorithmsTitle);
        }
    }

    if (routesSignature() != lastRoutesSignature)
    {
        layoutRoutes();
        repaint (routesCard.getUnion (outputCard));
    }
    layoutCableKnobs();

    const auto inputsChanged = refreshFmInputs (false);
    if (inputsChanged)
    {
        repaint (routesCard);
        updateOperatorVisibility();
    }

    if (refreshShown() || tuneChanged)
    {
        updateOperatorVisibility();
        resized();
        repaint();
    }
}

bool FmPage::refreshFmInputs (bool force)
{
    std::array<bool, OscillatorIds::count> nowIn {}, nowOn {};

    for (int osc = 0; osc < OscillatorIds::count; ++osc)
    {
        nowIn[(size_t) osc] = FmDiagram::receivesFm (processorRef, osc);
        nowOn[(size_t) osc] = FmOperatorInfo::isPlaying (processorRef, osc);
    }

    if (nowIn == fmIn && nowOn == playing && ! force)
        return false;

    fmIn = nowIn;
    playing = nowOn;

    for (int target = 0; target < OscillatorIds::count; ++target)
    {
        for (int source = -1; source < OscillatorIds::count; ++source)
        {
            auto* knob = source < 0 ? noiseKnobs[(size_t) target].get() : knobs[(size_t) source][(size_t) target].get();
            const auto note = ! playing[(size_t) target] ? "OSC " + juce::String (target + 1) + " is off: switch it on on OSC"
                              : source >= 0 && ! playing[(size_t) source]
                                  ? "OSC " + juce::String (source + 1) + " is off: switch it on on OSC"
                                  : FmDiagram::fmInputNote (processorRef, target);
            const auto live = isLiveCell (source, target);
            knob->setEnabled (live);
            knob->setTooltip (live ? knob->getSlider().getTooltip() : note);
        }
    }

    return true;
}

bool FmPage::refreshShown ()
{
    std::vector<int> nowShown;
    for (int osc = 0; osc < OscillatorIds::count; ++osc)
        if (processorRef.isOscillatorShown (osc))
            nowShown.push_back (osc);

    if (nowShown == shown)
        return false;

    shown = nowShown;

    if (std::find (shown.begin(), shown.end(), selectedOperator) == shown.end() && ! shown.empty())
        selectedOperator = shown.front();

    return true;
}

void FmPage::resized ()
{
    using namespace PageLook;
    auto area = cards (getLocalBounds());
    if (area.getHeight() < 200)
        return;
    auto right = area.removeFromRight (area.getWidth() * 27 / 100);
    area.removeFromRight (gap);

    // The picture is one height on every patch, so nothing under it moves; its boxes size themselves to it (I7-10).
    algorithmCard = area.removeFromTop ((area.getHeight() - gap) * 58 / 100);
    area.removeFromTop (gap);
    operatorCard = area;

    algorithmsTitle = titleLine (algorithmCard);
    const auto tabsWidth = pageTabs.getIdealWidth();
    pageTabs.setBounds (algorithmsTitle.getRight() - tabsWidth, algorithmsTitle.getCentreY() - 10, tabsWidth, 20);
    algorithms.setBounds (algorithmCard.getX() + inset, algorithmCard.getY() + header + 4, algorithmCard.getWidth() - 2 * inset + 4, 44); // off-grid
    diagram.setBounds (algorithmCard.withTop (algorithms.getBottom() + 8));

    routesCard = right.withHeight (0);
    outputCard = right;
    layoutOperatorCard();
    layoutRoutes();
    layoutCableKnobs();
}

float FmPage::read (const juce::String& id) const
{
    if (const auto* value = processorRef.apvts.getRawParameterValue (id))
        return value->load();

    return 0.0f;
}

juce::String FmPage::getAlgorithmLabel () const
{
    if (const auto dx7 = processorRef.findMatchingDx7Algorithm(); dx7 > 0)
        return "DX7 algorithm " + juce::String (dx7);

    const auto matching = processorRef.findMatchingFmAlgorithm();
    if (matching >= 0 && matching < FmAlgorithms::numBasic)
        return FmAlgorithmStrip::basicName (matching);
    if (matching >= 0 && matching < (int) FmAlgorithms::all().size())
        return FmAlgorithms::all()[(size_t) matching].name;

    // One that no tile matches names the nearest (V7-14).
    if (const auto nearTile = FmAlgorithmStrip::nearestBasic (processorRef); nearTile >= 0)
        return FmAlgorithmStrip::basicName (nearTile) + ", edited"; // (review 12, I12-9)

    for (const auto source : shown)
        for (const auto target : shown)
            if (read (FmDiagram::routeId (source, target)) > 0.001f)
                return "Custom routing";

    return {};
}

bool FmPage::anyOperatorEnv () const
{
    for (const auto op : shown)
        if (usesOperatorEnv (op))
            return true;
    return false;
}

bool FmPage::isLiveCell (int source, int target) const
{
    return fmIn[(size_t) target] && playing[(size_t) target] && (source < 0 || playing[(size_t) source]);
}

juce::String FmPage::noRoutesText () const
{
    for (const auto target : shown)
        if (fmIn[(size_t) target] && playing[(size_t) target])
            return "Drag one oscillator onto another";
    return "First switch one to FM / DX7";
}

float FmPage::cellAmount (int source, int target) const
{
    return read (source < 0 ? "fm_noise" + juce::String (target + 1) : FmDiagram::routeId (source, target));
}

KnobControl& FmPage::cellKnob (int source, int target)
{
    return source < 0 ? *noiseKnobs[(size_t) target] : *knobs[(size_t) source][(size_t) target];
}

void FmPage::updateOperatorVisibility ()
{
    // The picker offers the shown oscillators, lit while they play; the
    // link to OP PITCH and OP LFO shows while any plays the Operator Env.
    picker.setOscillators (shown, [this] (int op) { return playing[(size_t) op]; },
                           [] (int op) { return "Edit OSC " + juce::String (op + 1) + " as an operator"; });
    picker.setSelectedOsc (selectedOperator);
    pitchLfoLink.setVisible (anyOperatorEnv());

    const auto opEnv = usesOperatorEnv (selectedOperator);
    makeOperator.setVisible (! isFmType (selectedOperator) && ! opEnv);
    for (int op = 0; op < OscillatorIds::count; ++op)
    {
        auto& controls = *operators[(size_t) op];
        const auto selected = op == selectedOperator;
        // Ratio, Fixed Hz and OP ENV are the FM / DX7 type's (a
        // Wavetable's ENVELOPE has no OP ENV).
        OscRole::showOperatorChoices (&controls.tune.getComboBox(), &controls.ampEnv.getComboBox(), isFmType (op),
                                      OscRole::mode (processorRef, op) != OscMode::wavetable,
                                      juce::roundToInt (read (FmOperatorInfo::prefixOf (op) + "_amp_env")));
        const auto tune = juce::roundToInt (read (juce::String (OscillatorIds::prefixes[(size_t) op]) + "_tune"));

        for (auto* control : controls.all())
            control->setVisible (selected);

        if (selected)
        {
            const auto tip = isFmType (op) ? juce::String ("Envelope\nEdit it on PLAY (ENVELOPE's EDIT), or pick OP ENV for a DX7 envelope here.")
                                           : juce::String ("Envelope\nEdit it on PLAY (ENVELOPE's EDIT). Ratio tuning and OP ENV are FM / DX7's: switch this oscillator to FM / DX7 to use them.");
            controls.ampEnv.setTooltip (tip);
            controls.ampEnv.getComboBox().setTooltip (tip);
        }
        controls.ratio.setVisible (selected && tune == OscTuning::Ratio);
        controls.snap.setVisible (selected && tune == OscTuning::Ratio);
        controls.fixedHz.setVisible (selected && tune == OscTuning::Fixed);
        // One level name (I6-8, I8-1; review 9, I9-7): LEVEL is the
        // oscillator's level (%) on every patch and page; on the
        // Operator Env its output level is OUTPUT (dB, the DX7's OUTPUT
        // LEVEL), as on PLAY and OSC; the envelope's own scaling
        // replaces KEY SCALE.
        controls.keyLevel.setVisible (selected && ! opEnv);
        controls.egOut.setVisible (selected && opEnv);
        if (const auto name = juce::String (OscRole::outputKnobName (processorRef, op)); controls.egOut.getLabelText() != name)
            controls.egOut.setLabelText (name);
        // One level on an operator (review 10, I10-1): OUTPUT. The
        // oscillator's own level (VOICE LEVEL) is on the OSC page.
        controls.level.setVisible (selected && ! opEnv);
    }

    envelope.setVisible (opEnv);

    // Another envelope's graph for an operator not on the Operator Env
    // (none for MSEG, which has no stages to draw).
    const auto ampEnvelope = opEnv ? -1 : juce::roundToInt (read (FmOperatorInfo::prefixOf (selectedOperator) + "_amp_env"));
    const auto graphed = ampEnvelope >= 0 && ampEnvelope < 16 ? ampEnvelope : -1;
    if (graphed != ampGraphEnvelope || selectedOperator != ampGraphOperator)
    {
        ampGraphEnvelope = graphed;
        ampGraphOperator = selectedOperator;
        ampGraph.reset();
        if (graphed >= 0)
        {
            static const char* const prefixes[] { "amp", "fe", "f2e", "me", "e4" };
            const auto prefix = graphed < 5 ? juce::String (prefixes[graphed]) : "env" + juce::String (graphed + 1);
            ampGraph = std::make_unique<EnvelopeDisplay> (processorRef, prefix, FmDiagram::oscColour (selectedOperator));
            ampGraph->setSlim (true);
            ampGraph->getProperties().set ("well", "flat");
            addAndMakeVisible (*ampGraph);
        }
    }
}

void FmPage::layoutOperatorCard ()
{
    using namespace PageLook;
    auto& controls = *operators[(size_t) selectedOperator];
    const auto opEnv = usesOperatorEnv (selectedOperator);
    const auto tune = juce::roundToInt (read (controls.prefix + "_tune"));

    // The title line: its name, the numbers of the others, its tuning and envelope, then a link.
    const auto line = titleLine (operatorCard);
    auto x = line.getX() + titleWidth ("OSC 0", bigTitleSize) + Space::s16;
    picker.setBounds (x, line.getCentreY() - 10, picker.getQuietWidth(), 20);
    x = picker.getRight() + Space::s16;
    for (auto* menu : { &controls.tune, &controls.snap, &controls.ampEnv })
    {
        if (menu == &controls.snap && tune != OscTuning::Ratio)
            continue;
        const auto width = menuWidth (menu->getComboBox());
        menu->setBounds (x, line.getY(), width, line.getHeight());
        x += width + Space::s16;
    }
    for (auto* link : { &pitchLfoLink, &makeOperator })
        link->setBounds (line.withLeft (line.getRight() - link->preferredWidth()));

    std::vector<KnobControl*> dials;
    if (tune == OscTuning::Ratio)
        dials.push_back (&controls.ratio);
    if (tune == OscTuning::Fixed)
        dials.push_back (&controls.fixedHz);
    for (auto* knob : { &controls.semi, &controls.fine })
        dials.push_back (knob);
    if (opEnv)
        dials.push_back (&controls.egOut);
    else
        for (auto* knob : { &controls.level, &controls.keyLevel })
            dials.push_back (knob);
    dials.push_back (&controls.feedback);

    if (opEnv)
    {
        layoutOperatorEnvCard (controls, dials);
        return;
    }

    // The envelope from edge to edge, the knobs on even columns under it, the feedback's type on the last.
    const auto graph = operatorCard.withTrimmedTop (header).withHeight (envelopeHeight);
    if (ampGraph != nullptr)
        ampGraph->setBounds (graph);
    const auto columns = (int) dials.size() + 1;
    const auto pitch = (operatorCard.getWidth() - 35) / columns; // off-grid
    const auto centreY = (graph.getBottom() + operatorCard.getBottom()) / 2 - 8;
    for (size_t i = 0; i < dials.size(); ++i)
    {
        styleDial (*dials[i], operatorDial, 17.0f);
        placeDial (*dials[i], operatorCard.getX() + 56 + (int) i * pitch, centreY, operatorDial, juce::jmin (pitch, 100));
    }
    const auto typeX = operatorCard.getX() + 56 - operatorDial / 2 + (columns - 1) * pitch;
    feedbackTypeName = { typeX, centreY - 17, 100, 16 };
    controls.feedbackType.setBounds (typeX, centreY, menuWidth (controls.feedbackType.getComboBox()), 22);
}

void FmPage::layoutOperatorEnvCard (OperatorControls& controls, const std::vector<KnobControl*>& dials)
{
    using namespace PageLook;
    auto inner = operatorCard.withTrimmedTop (header);
    auto left = inner.removeFromLeft (operatorCard.getWidth() * 33 / 100);
    envelope.setBounds (inner);
    left.removeFromBottom (Space::s8);

    // Two rows of three on even columns.
    constexpr int dial = OperatorEnvEditor::ringDial;
    const auto pitch = left.getWidth() / 3;
    const auto rowY = [&] (int row) { return left.getY() + left.getHeight() * (1 + 2 * row) / 4 - 9; };
    for (size_t i = 0; i < dials.size(); ++i)
    {
        styleDial (*dials[i], dial, 15.0f);
        placeDial (*dials[i], left.getX() + pitch / 2 + ((int) i % 3) * pitch, rowY ((int) i / 3), dial, pitch - 4);
    }
    // (With semitones there are four knobs, with a ratio five: the type takes the last place.)
    const auto width = juce::jmin (pitch, menuWidth (controls.feedbackType.getComboBox()));
    const auto typeX = left.getRight() - pitch / 2 - 40;
    feedbackTypeName = { typeX, rowY (1) - 17, 84, 16 };
    controls.feedbackType.setBounds (typeX, rowY (1), width, 22);
}

auto FmPage::activeRoutes () const
     -> std::vector<Route>
{
    std::vector<Route> routes;
    for (const auto target : shown)
    {
        for (const auto source : shown)
            if (cellAmount (source, target) > 0.0005f)
                routes.push_back ({ source, target });
        if (cellAmount (-1, target) > 0.0005f)
            routes.push_back ({ -1, target });
    }
    // Into OSC 1 first, then OSC 2, and so on; within a target, the modulators in order, feedback and noise last.
    return routes;
}

juce::String FmPage::routesSignature () const
{
    juce::String signature;
    for (const auto& route : activeRoutes())
        signature << route.source << ">" << route.target << (isLiveCell (route.source, route.target) ? "" : "x") << ",";
    return signature;
}

WordButton& FmPage::removeButtonFor (const Route& route)
{
    auto& button = removeButtons[{ route.source, route.target }];
    if (button == nullptr)
    {
        button = std::make_unique<WordButton> (true);
        button->setButtonText (juce::String::fromUTF8 ("\xc3\x97"));
        button->setName ("removeRoute");
        button->setTooltip ("Remove this route");
        button->onClick = [this, route]
        {
            const auto id = route.source < 0 ? "fm_noise" + juce::String (route.target + 1) : FmDiagram::routeId (route.source, route.target);
            if (auto* parameter = processorRef.apvts.getParameter (id))
            {
                processorRef.getUndoManager().beginNewTransaction ("Remove FM route");
                parameter->beginChangeGesture();
                HandEdit::set (*parameter, 0.0f);
                parameter->endChangeGesture();
            }
        };
        addChildComponent (*button);
    }
    return *button;
}

void FmPage::showAddRouteMenu ()
{
    juce::PopupMenu menu;
    juce::Component::SafePointer<FmPage> safeThis (this);
    const auto addInto = [safeThis] (int source, int target)
    {
        if (safeThis == nullptr)
            return;
        const auto id = source < 0 ? "fm_noise" + juce::String (target + 1) : FmDiagram::routeId (source, target);
        if (auto* parameter = safeThis->processorRef.apvts.getParameter (id))
        {
            safeThis->processorRef.getUndoManager().beginNewTransaction ("Add FM route");
            parameter->beginChangeGesture();
            HandEdit::set (*parameter, 0.5f);
            parameter->endChangeGesture();
        }
    };
    for (int source = -1; source < OscillatorIds::count; ++source)
    {
        if (source >= 0 && std::find (shown.begin(), shown.end(), source) == shown.end())
            continue;
        juce::PopupMenu into;
        for (const auto target : shown)
        {
            const auto name = source == target ? juce::String ("itself (feedback)") : "OSC " + juce::String (target + 1);
            const auto used = cellAmount (source, target) > 0.0005f;
            into.addItem (name, isLiveCell (source, target) && ! used, used, [addInto, source, target] { addInto (source, target); });
        }
        menu.addSubMenu (source < 0 ? juce::String ("NOISE into") : "OSC " + juce::String (source + 1) + " into", into);
    }
    MenuLook::show (menu, IlanaTheme::menuOptions (addRouteLink));
}

void FmPage::layoutRoutes ()
{
    using namespace PageLook;
    lastRoutesSignature = routesSignature();
    auto column = routesCard.getUnion (outputCard);

    for (int source = 0; source < OscillatorIds::count; ++source)
    {
        outs[(size_t) source]->setVisible (false);
        noiseKnobs[(size_t) source]->setVisible (false);
        for (auto& knob : knobs[(size_t) source])
            knob->setVisible (false);
    }
    for (auto& entry : removeButtons)
        entry.second->setVisible (false);

    // The list: a tall row each, shorter ones when there are many, and what still doesn't fit is in the picture.
    routeRows.clear();
    constexpr int extrasHeight = 126, routesFoot = 62, leastOutput = header + 90;
    const auto routes = activeRoutes();
    const auto rowHeight = routes.size() > 4 ? 30 : 40;
    const auto needed = header + 8 + juce::jmax (1, (int) routes.size()) * rowHeight + routesFoot;
    const auto room = column.getHeight() - extrasHeight - gap;
    const auto withOutput = needed + gap + leastOutput <= room;
    const auto fitting = juce::jmax (1, (room - header - 8 - routesFoot) / rowHeight);
    hiddenRoutes = juce::jmax (0, (int) routes.size() - fitting);
    routesCard = column.removeFromTop (withOutput ? needed : juce::jmin (needed, room));
    column.removeFromTop (gap);
    extrasCard = column.removeFromTop (extrasHeight);
    column.removeFromTop (gap);
    outputCard = withOutput ? column : juce::Rectangle<int> (routesCard.getX(), extrasCard.getBottom(), routesCard.getWidth(), column.getBottom() - extrasCard.getBottom());

    const auto title = titleLine (routesCard);
    addRouteLink.setBounds (title.withLeft (title.getRight() - addRouteLink.preferredWidth()));
    auto rows = routesCard.withTrimmedTop (header + 8);
    for (size_t i = 0; i < routes.size() && (int) i < fitting; ++i)
    {
        const auto& route = routes[i];
        const auto row = rows.removeFromTop (rowHeight);
        routeRows.push_back ({ route, row });
        auto& knob = cellKnob (route.source, route.target);
        const auto dial = rowHeight > 30 ? 30 : 26;
        knob.setVisible (true);
        knob.setPackedDial ((float) dial);
        knob.setBounds (KnobControl::packedBoundsFor (juce::Rectangle<int> (cell, dial + 8).withCentre ({ row.getRight() - 62, row.getCentreY() + 4 })));
        auto& button = removeButtonFor (route);
        button.setVisible (true);
        button.setBounds (juce::Rectangle<int> (24, 24).withCentre ({ row.getRight() - 20, row.getCentreY() }));
    }
    mode.setBounds (routesCard.getX() + inset, routesCard.getBottom() - 28 - 11, juce::jmin (routesCard.getWidth() - 2 * inset, menuWidth (mode.getComboBox())), 22); // off-grid

    // EXTRAS: the noise's type on the title line, then its colour, the sync and the ring mod on one line.
    const auto extras = titleLine (extrasCard);
    const auto noiseWidth = menuWidth (noiseTypeMenu);
    noiseTypeMenu.setBounds (extras.withLeft (extras.getRight() - noiseWidth));
    const auto dialY = extrasCard.getY() + 67;
    placeDial (*ringMod, extrasCard.getX() + 42, dialY, extrasDial, 80);
    placeDial (*noiseColourKnob, extrasCard.getRight() - 42, dialY, extrasDial, 80);
    for (auto* control : std::initializer_list<juce::Component*> { ringMod.get(), &hardSync, &noiseTypeMenu, noiseColourKnob.get() })
        control->setVisible (true);
    hardSync.setBounds (juce::Rectangle<int> (26, 15).withCentre ({ extrasCard.getCentreX(), extrasCard.getY() + 76 }));

    // OUTPUT, live, so a route's depth shows as sidebands while it turns.
    outputView.setVisible (withOutput);
    if (withOutput)
        outputView.setBounds (outputCard.withTrimmedTop (header));
}

void FmPage::layoutCableKnobs ()
{
    for (int source = 0; source < OscillatorIds::count; ++source)
        for (int target = 0; target < OscillatorIds::count; ++target)
        {
            auto& knob = *cableKnobs[(size_t) source][(size_t) target];
            const auto handle = diagram.getRouteHandle (source, target);
            knob.setVisible (handle.has_value() && isVisible());
            if (! handle.has_value())
                continue;
            knob.setEnabled (isLiveCell (source, target));
            const auto centre = diagram.getPosition().toFloat() + *handle;
            const auto dial = diagram.isSideBySide() ? 34 : 30;
            const auto bounds = KnobControl::packedBoundsFor (juce::Rectangle<int> (cell, dial + 8).withCentre (centre.toInt().translated (0, 4)));
            if (knob.getBounds() != bounds)
            {
                knob.setPackedDial ((float) dial);
                knob.setBounds (bounds);
            }
            knob.toFront (false);
        }
}

void FmPage::paintRoutes (juce::Graphics& g)
{
    using namespace PageLook;
    paintPanel (g, routesCard, "ROUTES", IlanaTheme::Ui::text, hiddenRoutes > 0 ? juce::String (hiddenRoutes) + " more in the picture" : juce::String(), 60);
    for (const auto& [route, row] : routeRows)
    {
        const auto live = isLiveCell (route.source, route.target);
        const auto y = (float) row.getCentreY();
        auto x = (float) row.getX() + 16.0f;
        g.setColour ((route.source < 0 ? noiseColour() : FmDiagram::oscColour (route.source)).withAlpha (live ? 1.0f : 0.35f));
        g.fillEllipse (juce::Rectangle<float> (7.2f, 7.2f).withCentre ({ x, y }));
        x += 11.0f;
        const auto words = [&] (const juce::String& text)
        {
            const auto f = juce::Font (IlanaTheme::font (15.3f, true));
            const auto width = juce::GlyphArrangement::getStringWidth (f, text);
            g.setColour (live ? IlanaTheme::Ui::text : IlanaTheme::Ui::text3);
            g.setFont (f);
            g.drawText (text, juce::Rectangle<float> (x, y - 10.0f, width + 2.0f, 20.0f), juce::Justification::centredLeft, false);
            x += width + 9.0f;
        };
        words (route.source < 0 ? juce::String ("Noise") : "OSC " + juce::String (route.source + 1));
        juce::Path arrow;
        arrow.startNewSubPath (x, y);
        arrow.lineTo (x + 14.0f, y);
        arrow.startNewSubPath (x + 10.0f, y - 4.0f);
        arrow.lineTo (x + 14.0f, y);
        arrow.lineTo (x + 10.0f, y + 4.0f);
        g.setColour (IlanaTheme::Ui::text3);
        g.strokePath (arrow, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        x += 23.0f;
        words (route.source == route.target ? juce::String ("itself") : "OSC " + juce::String (route.target + 1));
    }
    if (routeRows.empty())
        paintNote (g, noRoutesText(), routesCard.withTrimmedTop (header + 8).withHeight (40).reduced (inset, 0));
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRect (routesCard.getX() + inset, routesCard.getBottom() - 54, routesCard.getWidth() - 2 * inset, 1);

    paintPanel (g, extrasCard, "EXTRAS");
    paintNote (g, "Sync 2 to 1", juce::Rectangle<int> (100, 18).withCentre ({ extrasCard.getCentreX(), extrasCard.getY() + 56 }), juce::Justification::centred, IlanaTheme::Ui::text2);
    if (outputView.isVisible())
        paintPanel (g, outputCard, "OUTPUT", IlanaTheme::accent());
}

InputPage::InputPage (IlanaSynthAudioProcessor& p)
    : processorRef (p),
      gain (p.apvts, "in_gain", "GAIN", inputColour(), false),
      dry (p.apvts, "in_dry", "DRY", inputColour(), false),
      trigger (p.apvts, "in_trigger", "TRIGGER"),
      threshold (p.apvts, "in_threshold", "THRESHOLD", inputColour(), false),
      note (p.apvts, "in_note", "NOTE", inputColour(), false),
      attack (p.apvts, "in_attack", "ATTACK", inputColour(), false),
      release (p.apvts, "in_release", "RELEASE", inputColour(), false),
      toBody (p.apvts, "in_body", "TO BODY", routeColour(), false),
      toStrings (p.apvts, "in_strings", "TO STRINGS", routeColour(), false)
{
    setOpaque (true); // paint() covers every pixel (paintPageBackground first); the editor skips its ground under it
    addAll (*this, gain, dry, trigger, threshold, note, attack, release, toBody, toStrings);
    const char* names[] { "Live Body", "Live Wah", "Live Grains", "Live Strings" };
    const char* tips[] { "The input rings a metal body (BODY section)",
                         "A Live oscillator through a filter the input's envelope opens",
                         "A granular oscillator reading the last seconds of the input",
                         "The input keeps two strings ringing, E and B" };
    for (int i = 0; i < 4; ++i)
    {
        auto& button = quickStarts[(size_t) i];
        button.setButtonText (juce::String (names[i]).toUpperCase());
        button.setTooltip (tips[i]);
        button.onClick = [this, name = juce::String (names[i])]
        {
            const auto index = processorRef.getFactoryPresetNames().indexOf (name);
            if (index >= 0) // (one undo step, as a load from the header)
                processorRef.performEdit ("Load " + name, [this, index] { processorRef.loadFactoryPreset (index); });
        };
        addAndMakeVisible (button);
    }
    startTimerHz (30);
}

void InputPage::paint (juce::Graphics& g)
{
    IlanaTheme::paintPageBackground (g, getLocalBounds());
    const auto title = [&g] (juce::Rectangle<int> area, const juce::String& text, juce::Colour colour)
    {
        IlanaTheme::paintTag (g, { (float) area.getX() + 3.0f, (float) area.getCentreY() }, colour);
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body, true));
        g.drawText (text, area.withTrimmedLeft (14), juce::Justification::centredLeft);
    };
    IlanaTheme::paintCard (g, inputCard.toFloat(), 7.0f, inputColour().withAlpha (0.35f));
    IlanaTheme::paintCard (g, routeCard.toFloat(), 7.0f, routeColour().withAlpha (0.35f));
    IlanaTheme::paintCard (g, startCard.toFloat(), 7.0f, IlanaTheme::accent().withAlpha (0.35f));
    title (inputCard.reduced (12, 0).removeFromTop (26), "INPUT", inputColour());
    title (routeCard.reduced (12, 0).removeFromTop (26), "ROUTING", routeColour());
    title (startCard.reduced (12, 0).removeFromTop (26), "QUICK START", IlanaTheme::accent());

    // Level (peak) and envelope, with the gate threshold marked.
    IlanaTheme::paintWell (g, meter.toFloat(), 5.0f);
    const auto bar = [this, &g] (juce::Rectangle<float> area, float value, juce::Colour colour, const juce::String& label)
    {
        const auto db = value > 1.0e-5f ? juce::jlimit (0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels (value) / 60.0f) : 0.0f;
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.fillRoundedRectangle (area, 3.0f);
        g.setColour (colour);
        g.fillRoundedRectangle (area.withWidth (area.getWidth() * db), 3.0f);
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
        g.drawText (label, area.reduced (6.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft);
        juce::ignoreUnused (this);
    };
    auto area = meter.toFloat().reduced (10.0f, 8.0f);
    const auto rowHeight = (area.getHeight() - 6.0f) / 2.0f;
    const auto levelRow = area.removeFromTop (rowHeight);
    area.removeFromTop (6.0f);
    bar (levelRow, shownLevel, inputColour().withAlpha (0.8f), "LEVEL");
    bar (area, shownEnvelope, routeColour().withAlpha (0.8f), "ENVELOPE (Input Env in the matrix)");
    if (readChoice ("in_trigger") == 1)
    {
        const auto thresholdDb = processorRef.apvts.getRawParameterValue ("in_threshold")->load();
        const auto x = area.getX() + area.getWidth() * juce::jlimit (0.0f, 1.0f, 1.0f + thresholdDb / 60.0f);
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.fillRect (x - 1.0f, levelRow.getY(), 2.0f, area.getBottom() - levelRow.getY());
    }

    g.setColour (IlanaTheme::Ui::text2);
    g.setFont (IlanaTheme::font (IlanaTheme::TextSize::body));
    const juce::String help[] {
        "TRIGGER: Off plays only on MIDI notes; Gate plays NOTE while the input is over THRESHOLD; Drone holds NOTE down.",
        "OSC: set an oscillator's MODE to Live to play the input through the filters, FM and effects,",
        "or turn on LIVE in Granular mode to granulate its last three seconds (POSITION is how far back).",
        "BODY: TO BODY rings the BODY section (switch it on in FILTER). TO STRINGS drives Physical strings, tines and reeds.",
        "DRY adds the untouched input back at the end. Input Env modulates anything from the MATRIX."
    };
    auto text = helpArea;
    for (const auto& line : help)
        g.drawText (line, text.removeFromTop (20), juce::Justification::centredLeft);
}

void InputPage::resized ()
{
    auto area = getLocalBounds().reduced (12);
    auto top = area.removeFromTop (juce::jmin (230, area.getHeight() / 2));
    inputCard = top.removeFromLeft (top.getWidth() * 3 / 5).reduced (0, 0);
    top.removeFromLeft (10);
    routeCard = top;
    area.removeFromTop (10);
    startCard = area;

    auto inside = inputCard.reduced (12, 0);
    inside.removeFromTop (28);
    meter = inside.removeFromTop (58);
    inside.removeFromTop (8);
    auto knobs = inside.removeFromTop (juce::jmin (100, inside.getHeight() - 6));
    const auto width = knobs.getWidth() / 7;
    for (auto* control : std::initializer_list<juce::Component*> { &gain, &trigger, &threshold, &note, &attack, &release, &dry })
        control->setBounds (knobs.removeFromLeft (width).reduced (3, 0));

    auto routes = routeCard.reduced (12, 0);
    routes.removeFromTop (34);
    routes = routes.removeFromTop (juce::jmin (110, routes.getHeight()));
    toBody.setBounds (routes.removeFromLeft (routes.getWidth() / 2).reduced (6, 0));
    toStrings.setBounds (routes.reduced (6, 0));

    auto start = startCard.reduced (14, 0);
    start.removeFromTop (34);
    auto buttons = start.removeFromTop (34);
    const auto buttonWidth = buttons.getWidth() / 4;
    for (auto& button : quickStarts)
        button.setBounds (buttons.removeFromLeft (buttonWidth).reduced (4, 2));
    start.removeFromTop (14);
    helpArea = start;
}

void InputPage::timerCallback ()
{
    if (! isVisible())
        return;

    const auto level = processorRef.getInputLevel();
    const auto envelope = processorRef.getInputEnvelope();
    if (std::abs (level - shownLevel) > 1.0e-4f || std::abs (envelope - shownEnvelope) > 1.0e-4f)
    {
        shownLevel = level;
        shownEnvelope = envelope;
        repaint (meter);
    }
}

int InputPage::readChoice (const juce::String& id) const
{
    const auto* value = processorRef.apvts.getRawParameterValue (id);
    return value != nullptr ? juce::roundToInt (value->load()) : 0;
}
