#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "ConfirmOverlay.h"
#include "../dsp/WavetableDoc.h"
#include "IlanaLookAndFeel.h"
#include "WindowParts.h"
#include "pages/PageLook.h"

// M7.4: the wavetable editor. It edits one of the patch's tables: a frame
// list (add, duplicate, delete, reorder), three ways to shape the selected
// frame (DRAW with the mouse, SPECTRUM bars for each harmonic's level and
// phase, a FORMULA), generators (shapes, morphs between frames) and import,
// export and the user library. Edits reach the sound as you make them.
class WavetableEditor : public juce::Component,
                        private juce::Timer
{
public:
    enum class Mode { Draw = 0, Spectrum, Formula };

    WavetableEditor (IlanaSynthAudioProcessor& p, int slotIn, juce::Colour colourIn)
        : processorRef (p), slot (slotIn), colour (colourIn)
    {
        bind();

        nameEditor.setText (doc.name, false);
        WindowParts::styleField (nameEditor);
        nameEditor.onTextChange = [this] { doc.name = nameEditor.getText(); commitSoon(); };
        nameEditor.onEscapeKey = [this] { close(); }; // the field would keep the key
        addAndMakeVisible (nameEditor);

        for (auto* button : std::initializer_list<juce::Component*> { &closeButton, &undoButton, &importButton, &exportButton, &libraryButton,
                              &addButton, &duplicateButton, &deleteButton, &upButton, &downButton,
                              &drawButton, &spectrumButton, &formulaButton, &shapesButton, &morphButton,
                              &applyFrameButton, &applyAllButton })
            addAndMakeVisible (*button);

        closeButton.onClick = [this] { close(); };
        undoButton.onClick = [this] { stepHistory (false); };
        importButton.onClick = [this] { showImportMenu(); };
        exportButton.onClick = [this] { exportTable(); };
        libraryButton.onClick = [this] { showLibraryMenu(); };
        addButton.onClick = [this] { edit ([this] { doc.insertFrame (selected + 1, WavetableDoc::sine().frames[0], WavetableDoc::sine().recipes[0]); ++selected; }); };
        duplicateButton.onClick = [this] { edit ([this] { doc.insertFrame (selected + 1, doc.frames[(size_t) selected], doc.recipes[(size_t) selected]); ++selected; }); };
        deleteButton.onClick = [this] { edit ([this] { doc.removeFrame (selected); selected = juce::jmin (selected, doc.getNumFrames() - 1); }); };
        upButton.onClick = [this] { if (selected > 0) edit ([this] { doc.moveFrame (selected, selected - 1); --selected; }); };
        downButton.onClick = [this] { if (selected < doc.getNumFrames() - 1) edit ([this] { doc.moveFrame (selected, selected + 1); ++selected; }); };
        drawButton.onClick = [this] { setMode (Mode::Draw); };
        spectrumButton.onClick = [this] { setMode (Mode::Spectrum); };
        formulaButton.onClick = [this] { setMode (Mode::Formula); };
        shapesButton.onClick = [this] { showShapesMenu(); };
        morphButton.onClick = [this] { showMorphMenu(); };
        applyFrameButton.onClick = [this] { applyFormula (false); };
        applyAllButton.onClick = [this] { applyFormula (true); };

        addButton.setTooltip ("Add a sine frame after the selected one (up to 256)");
        duplicateButton.setTooltip ("Duplicate the selected frame");
        deleteButton.setTooltip ("Delete the selected frame");
        upButton.setTooltip ("Move the selected frame earlier");
        downButton.setTooltip ("Move the selected frame later");
        shapesButton.setTooltip ("Replace the selected frame with a basic shape (as harmonics, so Harmonics can edit it)");
        morphButton.setTooltip ("Fill frames between two frames with a crossfade or a spectral morph");
        importButton.setTooltip ("Open a wavetable file, or make one from any recording (the pitch is detected)");
        exportButton.setTooltip ("Save as a .wav that Serum and Vital read (2048-sample frames)");
        libraryButton.setTooltip ("Your wavetable library: Documents/ilanaSynth Wavetables");

        smoothing.setSliderStyle (juce::Slider::LinearHorizontal);
        smoothing.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        smoothing.setRange (0.0, 1.0, 0.01);
        smoothing.setValue (0.0, juce::dontSendNotification);
        smoothing.setTooltip ("Smoothing for drawn frames");
        smoothing.onDragStart = [this] { beginDrag(); };
        smoothing.onDragEnd = [this]
        {
            dragging = false;
            commitSoon (1);
        };
        smoothing.onValueChange = [this]
        {
            if (doc.recipes[(size_t) selected].kind == FrameRecipe::Kind::Draw)
                // The frame is looked up inside the change: edit() reads the
                // table again first when a load or an undo replaced it, which
                // would leave a reference taken out here pointing at freed memory.
                edit ([this]
                {
                    auto& recipe = doc.recipes[(size_t) selected];
                    if (recipe.kind == FrameRecipe::Kind::Draw)
                    {
                        recipe.smoothing = (float) smoothing.getValue();
                        doc.renderFrame (selected);
                    }
                }, false);
        };
        addAndMakeVisible (smoothing);
        smoothLabel.setText ("Smooth", juce::dontSendNotification);
        smoothLabel.setFont (IlanaTheme::font (WindowParts::textSize));
        smoothLabel.setColour (juce::Label::textColourId, IlanaTheme::Ui::text2);
        smoothLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (smoothLabel);

        snap.addItemList ({ "Snap off", "Snap 8", "Snap 16", "Snap 32", "Snap 64" }, 1);
        snap.setSelectedId (1, juce::dontSendNotification);
        PageLook::styleMenu (snap);
        snap.setTooltip ("Draw in steps across the cycle");
        addAndMakeVisible (snap);

        formulaEditor.setMultiLine (false);
        WindowParts::styleField (formulaEditor);
        formulaEditor.setText ("sin(2*pi*x) * (1 - f) + saw(x) * f", false);
        formulaEditor.setTooltip ("x: phase 0..1, f: position through the table 0..1, n: frame index.\n"
                                  "sin cos tan tanh abs sqrt exp log floor fract sign min max pow clamp mix, "
                                  "saw square tri pulse(x, width), pi, ^ for powers");
        formulaEditor.onReturnKey = [this] { applyFormula (false); };
        formulaEditor.onEscapeKey = [this] { close(); };
        addAndMakeVisible (formulaEditor);
        addAndMakeVisible (formulaMessage);
        formulaMessage.setFont (IlanaTheme::font (IlanaTheme::TextSize::body));
        formulaMessage.setColour (juce::Label::textColourId, IlanaTheme::Ui::text2);

        frameStrip.owner = this;
        frameView.setViewedComponent (&frameStrip, false);
        frameView.setScrollBarsShown (true, false);
        frameView.setScrollBarThickness (6);
        addAndMakeVisible (frameView);

        canvas.owner = this;
        addAndMakeVisible (canvas);
        filmStrip.owner = this;
        filmStrip.setTooltip ("Every frame of the table: click one, or drag across, to edit it");
        addChildComponent (filmStrip);

        setMode (Mode::Draw);
        setWantsKeyboardFocus (true);
        refresh();
        startTimerHz (20); // commits what was edited, and notices a load or undo that changes the table
    }

    ~WavetableEditor() override
    {
        stopTimer();
        if (commitPending || gestureOpen)
            commitNow();
    }

    std::function<void()> onClose;

    int getSlot() const { return slot; }
    void selectFrame (int index) { selected = juce::jlimit (0, doc.getNumFrames() - 1, index); refresh(); }
    Mode getMode() const { return mode; }

    // Draws a straight line from (x0, y0) to (x1, y1) into the selected
    // frame, as a mouse drag would (x 0..1, y -1..1). Used by the UI test.
    void drawLine (float x0, float y0, float x1, float y1)
    {
        beginDraw();
        drawSegment (x0, y0, x1, y1);
        commitNow();
    }

    // Sets harmonic k's level (0..1), as dragging its bar would.
    void setHarmonic (int harmonic, float level)
    {
        edit ([this, harmonic, level]
        {
            auto& recipe = asHarmonics();
            if ((int) recipe.magnitudes.size() < harmonic)
            {
                recipe.magnitudes.resize ((size_t) harmonic, 0.0f);
                recipe.phases.resize ((size_t) harmonic, 0.0f);
            }
            recipe.magnitudes[(size_t) harmonic - 1] = juce::jlimit (0.0f, 1.0f, level);
            doc.renderFrame (selected);
        });
        commitNow();
    }

    // The drawing area, for the UI test's mouse gestures.
    juce::Component& getCanvas() { return canvas; }

    bool applyFormulaText (const juce::String& text, bool allFrames)
    {
        formulaEditor.setText (text, false);
        return applyFormula (allFrames);
    }

    // Sends the doc to the sound. The edit is a step of the global undo:
    // one drag is one step (opened at the mouse-down, closed here), any
    // other change is a step of its own. endsStep is false for a commit in the
    // middle of a drag. A load or an undo that changed the slot since the
    // editor last looked wins over the editor's pending edit.
    void commitNow (bool endsStep = true)
    {
        commitPending = false;

        if (changedElsewhere())
        {
            if (gestureOpen)
                processorRef.endEdit();
            bind();
            refresh();
            return;
        }

        doc.recipes.resize (doc.frames.size());

        if (! gestureOpen && endsStep)
            processorRef.beginEdit ("Edit wavetable");

        if (processorRef.setUserTable (slot, doc))
            boundDoc = processorRef.getUserTableDocPtr (slot);

        if (endsStep)
        {
            gestureOpen = false;
            processorRef.endEdit();
        }
    }

    void paint (juce::Graphics& g) override
    {
        using namespace WindowParts;
        paintCard (g, getLocalBounds().toFloat(), false);
        words (g, "WAVETABLE", { Space::s12, 0, side, 36 }, titleSize, colour, true);

        const auto dot = juce::String::fromUTF8 ("  \xc2\xb7  ");
        auto status = "User " + juce::String (slot + 1) + dot + juce::String (doc.getNumFrames()) + (doc.getNumFrames() == 1 ? " frame" : " frames");
        if (doc.getNumFrames() >= WavetableDoc::largeTableFrames)
            status << dot << "256 frames is about 1 MB in the patch";
        words (g, status, statusArea, noteSize, IlanaTheme::Ui::text3);

        const char* kinds[] { "imported or morphed", "drawn", "harmonics", "a formula" };
        words (g, "Frame " + juce::String (selected + 1) + ": " + kinds[(int) doc.recipes[(size_t) selected].kind], kindArea, noteSize, IlanaTheme::Ui::text3);
        paintRule (g, { Space::s12, getHeight() - footHeight, getWidth() - 2 * Space::s12, 1 });
    }

    void resized() override
    {
        // (off-grid: the wavetable browser's numbers)
        closeButton.setBounds (getWidth() - 32, 5, 24, 24);
        nameEditor.setBounds (side + Space::s24, 6, 320, 24);
        statusArea = { nameEditor.getRight() + Space::s12, 0, closeButton.getX() - nameEditor.getRight() - Space::s24, 36 };

        // The foot: the table's files, and one step back.
        const auto foot = getHeight() - footHeight;
        auto x = Space::s12;
        for (auto* button : { &importButton, &exportButton, &libraryButton })
        {
            button->setBounds (x, foot + 1, button->preferredWidth(), footHeight - 1);
            x = button->getRight() + 20;
        }
        undoButton.setBounds (getWidth() - Space::s12 - undoButton.preferredWidth(), foot + 1, undoButton.preferredWidth(), footHeight - 1);

        auto area = juce::Rectangle<int> (Space::s12, 40, getWidth() - 2 * Space::s12, foot - 40 - Space::s8);
        auto left = area.removeFromLeft (side);
        area.removeFromLeft (Space::s12);

        // The frames down the left side, and what to do with the one picked.
        for (const auto& pair : { std::vector<juce::Component*> { &upButton, &downButton }, std::vector<juce::Component*> { &addButton, &duplicateButton, &deleteButton } })
        {
            auto row = left.removeFromBottom (26);
            const auto step = (row.getWidth() + Space::s4) / (int) pair.size();
            for (auto* button : pair)
                button->setBounds (row.removeFromLeft (step).withTrimmedRight (Space::s4));
            left.removeFromBottom (Space::s4);
        }
        frameView.setBounds (left.withTrimmedBottom (Space::s4));
        frameStrip.setSize (frameView.getWidth() - 8, juce::jmax (frameView.getHeight(), doc.getNumFrames() * FrameStrip::rowHeight));

        auto modes = area.removeFromTop (26);
        for (auto* tab : { &drawButton, &spectrumButton, &formulaButton })
        {
            tab->setBounds (modes.removeFromLeft (tab->preferredWidth()));
            modes.removeFromLeft (Space::s4);
        }
        for (auto* button : { &morphButton, &shapesButton })
        {
            button->setBounds (modes.removeFromRight (button->preferredWidth()));
            modes.removeFromRight (Space::s16);
        }
        kindArea = modes.withTrimmedLeft (Space::s12);
        area.removeFromTop (Space::s6);

        // The spectrum has no tools: its canvas takes the row. The message row
        // (a formula's result, a library save) is there only while it says
        // something.
        auto tools = mode == Mode::Spectrum ? juce::Rectangle<int>() : area.removeFromBottom (28);
        if (mode != Mode::Spectrum)
            area.removeFromBottom (Space::s8);
        formulaMessage.setVisible (formulaMessage.getText().isNotEmpty());
        formulaMessage.setBounds (formulaMessage.isVisible() ? area.removeFromBottom (24) : juce::Rectangle<int>());
        if (mode == Mode::Formula)
        {
            applyAllButton.setBounds (tools.removeFromRight (100));
            tools.removeFromRight (Space::s8);
            applyFrameButton.setBounds (tools.removeFromRight (100));
            tools.removeFromRight (Space::s8);
            formulaEditor.setBounds (tools);
        }
        else if (mode == Mode::Draw)
        {
            const auto snapWidth = PageLook::menuWidth (snap);
            snap.setBounds (tools.removeFromLeft (snapWidth).withSizeKeepingCentre (snapWidth, 22));
            tools.removeFromLeft (Space::s16);
            smoothLabel.setBounds (tools.removeFromLeft (64));
            smoothing.setBounds (tools.removeFromLeft (150));
            tools.removeFromLeft (Space::s16);
            filmStrip.setBounds (tools);
        }
        else
            filmStrip.setBounds ({});
        canvas.setBounds (area);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        const auto modifiers = key.getModifiers();
        if (modifiers.isCommandDown() || modifiers.isCtrlDown())
        {
            const auto code = juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) key.getKeyCode());
            if (code == 'Z' || code == 'Y')
            {
                stepHistory (code == 'Y' || modifiers.isShiftDown());
                return true;
            }
        }
        if (key == juce::KeyPress::escapeKey)
        {
            close();
            return true;
        }
        if ((key == juce::KeyPress::upKey || key == juce::KeyPress::downKey) && ! dragging)
        {
            selectFrame (selected + (key == juce::KeyPress::upKey ? -1 : 1));
            return true;
        }
        return false;
    }

private:
    // The frame list: every frame's waveform, the selected one highlighted.
    struct FrameStrip : juce::Component
    {
        static constexpr int rowHeight = 46;
        WavetableEditor* owner = nullptr;

        void paint (juce::Graphics& g) override
        {
            const auto& frames = owner->doc.frames;
            const auto clip = g.getClipBounds();
            for (int i = juce::jmax (0, clip.getY() / rowHeight);
                 i < juce::jmin ((int) frames.size(), clip.getBottom() / rowHeight + 1); ++i)
            {
                auto row = juce::Rectangle<float> (0.0f, (float) (i * rowHeight), (float) getWidth(), (float) rowHeight).reduced (2.0f);
                const auto isSelected = i == owner->selected;
                g.setColour (isSelected ? IlanaTheme::Ui::hover : IlanaTheme::Ui::well);
                g.fillRoundedRectangle (row, 6.0f);
                g.setColour (IlanaTheme::Ui::text2);
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, isSelected));
                g.drawText (juce::String (i + 1), row.removeFromLeft (26.0f).toNearestInt(), juce::Justification::centred);
                owner->paintWave (g, frames[(size_t) i], row.reduced (2.0f, 4.0f),
                                  isSelected ? owner->colour : owner->colour.withAlpha (0.7f), 1.2f, 64);
            }
        }

        void mouseDown (const juce::MouseEvent& event) override
        {
            owner->grabKeyboardFocus(); // Esc and undo work from here on
            owner->selectFrame (event.y / rowHeight);
        }
    };

    // The whole table at a glance under DRAW's tools (UI review 31, item 22): every frame a small cycle in its own
    // column, the selected one lit; a click or a drag across picks the frame under the mouse.
    struct FilmStrip : juce::Component, juce::SettableTooltipClient
    {
        WavetableEditor* owner = nullptr;

        int frameAt (float x) const
        {
            const auto count = juce::jmax (1, (int) owner->doc.frames.size());
            return juce::jlimit (0, count - 1, (int) (x / juce::jmax (1.0f, (float) getWidth() / (float) count)));
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds().toFloat();
            WindowParts::paintWell (g, bounds, 6.0f);
            const auto& frames = owner->doc.frames;
            const auto count = (int) frames.size();
            if (count == 0)
                return;
            const auto inner = bounds.reduced (3.0f, 3.0f);
            const auto cellW = inner.getWidth() / (float) count;
            for (int i = 0; i < count; ++i)
            {
                const auto cell = juce::Rectangle<float> (inner.getX() + cellW * (float) i, inner.getY(), cellW, inner.getHeight());
                const auto isSelected = i == owner->selected;
                if (isSelected)
                {
                    g.setColour (owner->colour.withAlpha (0.25f));
                    g.fillRoundedRectangle (cell.expanded (1.0f, 2.0f), 2.0f);
                    g.setColour (owner->colour);
                    g.drawRoundedRectangle (cell.expanded (1.0f, 2.0f), 2.0f, 1.0f);
                }
                owner->paintWave (g, frames[(size_t) i], cell.reduced (juce::jmin (1.0f, cellW * 0.1f), 2.0f),
                                  isSelected ? owner->colour : owner->colour.withAlpha (0.55f), 1.0f, juce::jlimit (4, 24, (int) cellW));
            }
        }

        void mouseDown (const juce::MouseEvent& event) override
        {
            owner->grabKeyboardFocus();
            owner->selectFrame (frameAt (event.position.x));
        }
        void mouseDrag (const juce::MouseEvent& event) override
        {
            if (const auto frame = frameAt (event.position.x); frame != owner->selected)
                owner->selectFrame (frame);
        }
    };

    // The selected frame, drawn over its neighbours; the mouse draws into it
    // (DRAW) or sets its harmonics (SPECTRUM).
    struct Canvas : juce::Component
    {
        WavetableEditor* owner = nullptr;

        void paint (juce::Graphics& g) override
        {
            owner->paintCanvas (g, getLocalBounds().toFloat());
        }

        void mouseDown (const juce::MouseEvent& event) override { owner->grabKeyboardFocus(); owner->canvasMouse (event, true); }
        void mouseDrag (const juce::MouseEvent& event) override { owner->canvasMouse (event, false); }
        void mouseUp (const juce::MouseEvent&) override
        {
            owner->spectrumDragScale = 0.0f;
            if (owner->dragging)
            {
                owner->dragging = false;
                owner->commitSoon (1);
            }
        }
    };

    static constexpr int drawPoints = 256;
    static constexpr int shownHarmonics = 64;

    void paintWave (juce::Graphics& g, const std::vector<float>& frame, juce::Rectangle<float> area,
                    juce::Colour lineColour, float thickness, int resolution) const
    {
        auto peak = 1.0f;
        for (auto value : frame)
            peak = juce::jmax (peak, std::abs (value));
        juce::Path path;
        for (int i = 0; i <= resolution; ++i)
        {
            const auto index = juce::jmin ((int) frame.size() - 1, i * (int) frame.size() / resolution);
            const auto x = area.getX() + area.getWidth() * (float) i / (float) resolution;
            const auto y = area.getCentreY() - frame[(size_t) index] / peak * area.getHeight() * 0.47f;
            if (i == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
        }
        g.setColour (lineColour);
        g.strokePath (path, juce::PathStrokeType (thickness));
    }

    void paintCanvas (juce::Graphics& g, juce::Rectangle<float> bounds)
    {
        WindowParts::paintWell (g, bounds);
        auto area = bounds.reduced (10.0f);

        if (mode == Mode::Spectrum)
        {
            paintSpectrum (g, area);
            return;
        }

        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.drawHorizontalLine ((int) area.getCentreY(), area.getX(), area.getRight());
        const auto steps = snapSteps();
        for (int i = 1; i < (steps > 0 ? steps : 8); ++i)
            g.drawVerticalLine ((int) (area.getX() + area.getWidth() * (float) i / (float) (steps > 0 ? steps : 8)),
                                area.getY(), area.getBottom());

        if (selected > 0)
            paintWave (g, doc.frames[(size_t) selected - 1], area, colour.withAlpha (0.15f), 1.0f, 256);
        if (selected + 1 < doc.getNumFrames())
            paintWave (g, doc.frames[(size_t) selected + 1], area, colour.withAlpha (0.15f), 1.0f, 256);
        paintWave (g, doc.frames[(size_t) selected], area, colour, 2.0f, 512);

        if (mode == Mode::Draw)
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
            g.drawText ("Drag to draw the cycle", area.removeFromBottom (18.0f).toNearestInt(), juce::Justification::centredRight);
        }
    }

    void paintSpectrum (juce::Graphics& g, juce::Rectangle<float> area)
    {
        std::vector<float> magnitudes, phases;
        const auto& recipe = doc.recipes[(size_t) selected];
        if (recipe.kind == FrameRecipe::Kind::Harmonics)
        {
            magnitudes = recipe.magnitudes;
            phases = recipe.phases;
        }
        else
            WavetableDoc::analyse (doc.frames[(size_t) selected], magnitudes, phases, shownHarmonics);

        // Full scale is a full-level sine (or the loudest harmonic, if one is
        // louder); a drag keeps the scale it started with.
        const auto peak = spectrumDragScale > 0.0f ? spectrumDragScale : spectrumScale (magnitudes);

        juce::Rectangle<float> phaseArea, numbers;
        spectrumLayout (area, phaseArea, numbers);
        const auto width = area.getWidth() / (float) shownHarmonics;

        // dB lines behind the bars (60 dB tall, full scale at the top).
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
        for (int db = 12; db < 60; db += 12)
        {
            const auto y = area.getY() + area.getHeight() * (float) db / 60.0f;
            g.setColour (juce::Colours::white.withAlpha (0.08f));
            g.drawHorizontalLine (juce::roundToInt (y), area.getX(), area.getRight());
        }
        for (int k = 0; k < shownHarmonics; ++k)
        {
            const auto level = k < (int) magnitudes.size() ? magnitudes[(size_t) k] / peak : 0.0f;
            const auto db = level > 1.0e-4f ? juce::jlimit (0.0f, 1.0f, 1.0f + juce::Decibels::gainToDecibels (level) / 60.0f) : 0.0f;
            auto bar = juce::Rectangle<float> (area.getX() + (float) k * width, area.getY(), width, area.getHeight()).reduced (1.0f, 0.0f);
            g.setColour (juce::Colours::white.withAlpha (0.04f));
            g.fillRect (bar);
            g.setColour (colour.withAlpha (0.85f));
            g.fillRect (bar.removeFromBottom (bar.getHeight() * db));

            const auto phase = k < (int) phases.size() ? phases[(size_t) k] : 0.0f;
            auto phaseBar = juce::Rectangle<float> (phaseArea.getX() + (float) k * width, phaseArea.getY(), width, phaseArea.getHeight()).reduced (1.0f, 0.0f);
            g.setColour (juce::Colours::white.withAlpha (0.04f));
            g.fillRect (phaseBar);
            const auto wrapped = std::remainder (phase, juce::MathConstants<float>::twoPi) / juce::MathConstants<float>::twoPi + 0.5f;
            g.setColour (colour.withAlpha (level > 1.0e-4f ? 0.7f : 0.2f));
            g.fillRect (phaseBar.withY (phaseBar.getBottom() - phaseBar.getHeight() * wrapped).withHeight (2.0f));
        }
        // The dB values over the bars' left edge, the harmonic numbers
        // between bars and phase, and the phase strip's name.
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label));
        for (int db = 12; db < 60; db += 12)
        {
            const auto y = area.getY() + area.getHeight() * (float) db / 60.0f;
            g.drawText ("-" + juce::String (db) + " dB", juce::Rectangle<float> (area.getRight() - 64.0f, y - 16.0f, 60.0f, 15.0f).toNearestInt(),
                        juce::Justification::centredRight);
        }
        for (const auto harmonic : { 1, 8, 16, 24, 32, 40, 48, 56, 64 })
        {
            const auto centre = area.getX() + ((float) harmonic - 0.5f) * width;
            g.drawText (juce::String (harmonic), juce::Rectangle<float> (centre - 20.0f, numbers.getY(), 40.0f, numbers.getHeight()).toNearestInt(),
                        juce::Justification::centred);
        }
        g.setColour (IlanaTheme::Ui::text3);
        g.drawText ("Drag the bars for each harmonic's level", area.removeFromTop (18.0f).reduced (4.0f, 0.0f).toNearestInt(),
                    juce::Justification::centredRight);
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true));
        g.drawText ("Phase", phaseArea.withHeight (18.0f).translated (4.0f, 2.0f).toNearestInt(), juce::Justification::centredLeft);
    }

    int snapSteps() const
    {
        switch (snap.getSelectedId())
        {
            case 2: return 8;
            case 3: return 16;
            case 4: return 32;
            case 5: return 64;
            default: return 0;
        }
    }

    // The selected frame as a Draw recipe (a drawn copy of whatever it was).
    void beginDraw()
    {
        auto& recipe = doc.recipes[(size_t) selected];
        if (recipe.kind != FrameRecipe::Kind::Draw || (int) recipe.points.size() != drawPoints * 2)
        {
            const auto& frame = doc.frames[(size_t) selected];
            auto peak = 1.0f;
            for (auto value : frame)
                peak = juce::jmax (peak, std::abs (value));
            FrameRecipe drawn;
            drawn.kind = FrameRecipe::Kind::Draw;
            drawn.smoothing = (float) smoothing.getValue();
            for (int i = 0; i < drawPoints; ++i)
            {
                drawn.points.push_back ((float) i / (float) drawPoints);
                drawn.points.push_back (frame[(size_t) (i * WavetableDoc::frameSize / drawPoints)] / peak);
            }
            recipe = std::move (drawn);
        }
        doc.factoryIndex = -1;
    }

    void drawSegment (float x0, float y0, float x1, float y1)
    {
        auto& points = doc.recipes[(size_t) selected].points;
        if ((int) points.size() < drawPoints * 2)
            return;
        const auto steps = snapSteps();
        if (x1 < x0)
        {
            std::swap (x0, x1);
            std::swap (y0, y1);
        }
        const auto first = juce::jlimit (0, drawPoints - 1, (int) std::floor (x0 * drawPoints));
        const auto last = juce::jlimit (0, drawPoints - 1, (int) std::ceil (x1 * drawPoints));
        for (int i = first; i <= last; ++i)
        {
            const auto x = (float) i / (float) drawPoints;
            const auto t = x1 > x0 ? juce::jlimit (0.0f, 1.0f, (x - x0) / (x1 - x0)) : 1.0f;
            points[(size_t) i * 2 + 1] = juce::jlimit (-1.0f, 1.0f, y0 + (y1 - y0) * t);
        }
        if (steps > 0)
        {
            // Stairs: every point in a touched step takes the drawn value inside that step.
            const auto perStep = drawPoints / steps;
            for (int step = first / perStep; step <= last / perStep && step < steps; ++step)
            {
                const auto sample = juce::jlimit (first, last, step * perStep);
                const auto value = points[(size_t) sample * 2 + 1];
                for (int i = 0; i < perStep; ++i)
                    points[(size_t) (step * perStep + i) * 2 + 1] = value;
            }
        }
        doc.renderFrame (selected);
        commitSoon();
        canvas.repaint();
        frameStrip.repaint();
        filmStrip.repaint();
    }

    void canvasMouse (const juce::MouseEvent& event, bool down)
    {
        const auto area = canvas.getLocalBounds().toFloat().reduced (10.0f);
        const auto x = juce::jlimit (0.0f, 1.0f, (event.position.x - area.getX()) / area.getWidth());

        if (mode == Mode::Draw)
        {
            const auto y = juce::jlimit (-1.0f, 1.0f, (area.getCentreY() - event.position.y) / (area.getHeight() * 0.47f));
            if (down)
            {
                beginDrag();
                beginDraw();
                lastDraw = { x, y };
            }
            drawSegment (lastDraw.x, lastDraw.y, x, y);
            lastDraw = { x, y };
            return;
        }

        if (mode == Mode::Spectrum)
        {
            auto bars = area;
            juce::Rectangle<float> phaseArea, numbers;
            spectrumLayout (bars, phaseArea, numbers);
            const auto harmonic = juce::jlimit (1, shownHarmonics, 1 + (int) (x * (float) shownHarmonics));
            if (down)
            {
                beginDrag();
                spectrumDragPhase = phaseArea.contains (event.position);
            }
            auto& recipe = asHarmonics();
            if ((int) recipe.magnitudes.size() < shownHarmonics)
            {
                recipe.magnitudes.resize ((size_t) shownHarmonics, 0.0f);
                recipe.phases.resize ((size_t) shownHarmonics, 0.0f);
            }
            // The scale is taken once at the mouse-down and kept for the whole
            // drag: measured again on every move, dragging the loudest bar
            // lowered the scale with it and the bar ran down to silence.
            if (down)
                spectrumDragScale = spectrumScale (recipe.magnitudes);
            const auto t = spectrumDragPhase
                               ? juce::jlimit (0.0f, 1.0f, (phaseArea.getBottom() - event.position.y) / phaseArea.getHeight())
                               : juce::jlimit (0.0f, 1.0f, (bars.getBottom() - event.position.y) / bars.getHeight());
            // A fast sweep sets every bar it passed over, as DRAW fills the
            // points along its line.
            const auto from = down ? harmonic : spectrumLastHarmonic;
            const auto fromT = down ? t : spectrumLastT;
            const auto steps = std::abs (harmonic - from);
            for (int i = 0; i <= steps; ++i)
            {
                const auto h = from + (harmonic > from ? i : -i);
                const auto level = steps == 0 ? t : fromT + (t - fromT) * (float) i / (float) steps;
                if (spectrumDragPhase)
                    recipe.phases[(size_t) h - 1] = (level - 0.5f) * juce::MathConstants<float>::twoPi;
                else // dB below full scale, 60 dB tall
                    recipe.magnitudes[(size_t) h - 1] = level <= 0.01f ? 0.0f
                                                                       : spectrumDragScale * juce::Decibels::decibelsToGain ((level - 1.0f) * 60.0f);
            }
            spectrumLastHarmonic = harmonic;
            spectrumLastT = t;
            doc.renderFrame (selected);
            canvas.repaint();
            frameStrip.repaint();
            filmStrip.repaint();
        }
    }

    // SPECTRUM's parts: the bars (what is left of area), the harmonic
    // numbers under them, the phase strip at the foot.
    static void spectrumLayout (juce::Rectangle<float>& area, juce::Rectangle<float>& phaseArea, juce::Rectangle<float>& numbers)
    {
        phaseArea = area.removeFromBottom (area.getHeight() * 0.22f);
        numbers = area.removeFromBottom (22.0f);
    }

    // The level drawn as a full bar: a full-scale sine, or the loudest
    // harmonic when one is louder.
    static float spectrumScale (const std::vector<float>& magnitudes)
    {
        auto peak = 1.0f;
        for (auto value : magnitudes)
            peak = juce::jmax (peak, value);
        return peak;
    }

    FrameRecipe& asHarmonics()
    {
        auto& recipe = doc.recipes[(size_t) selected];
        if (recipe.kind != FrameRecipe::Kind::Harmonics)
        {
            FrameRecipe harmonics;
            harmonics.kind = FrameRecipe::Kind::Harmonics;
            WavetableDoc::analyse (doc.frames[(size_t) selected], harmonics.magnitudes, harmonics.phases);
            recipe = std::move (harmonics);
        }
        doc.factoryIndex = -1;
        return recipe;
    }

    bool applyFormula (bool allFrames)
    {
        const auto text = formulaEditor.getText().trim();
        juce::String error;
        WavetableDoc::renderFormula (text, 0.0, 0, &error);
        if (error.isNotEmpty() || text.isEmpty())
        {
            showMessage (text.isEmpty() ? "Type a formula first" : "Formula: " + error);
            return false;
        }
        showMessage (allFrames ? "Applied to every frame (f runs 0..1 through the table)" : "Applied to frame "
                                                + juce::String (selected + 1));
        edit ([this, text, allFrames]
        {
            for (int i = allFrames ? 0 : selected; i <= (allFrames ? doc.getNumFrames() - 1 : selected); ++i)
            {
                FrameRecipe recipe;
                recipe.kind = FrameRecipe::Kind::Formula;
                recipe.formula = text;
                doc.recipes[(size_t) i] = recipe;
                doc.renderFrame (i);
            }
        });
        commitNow();
        return true;
    }

    void showShapesMenu()
    {
        juce::PopupMenu menu;
        const char* names[] { "Sine", "Saw", "Square", "Triangle", "Pulse 25%", "Organ", "Hollow", "Formant ah" };
        for (int i = 0; i < 8; ++i)
            menu.addItem (i + 1, names[i]);
        juce::Component::SafePointer<WavetableEditor> safe (this);
        MenuLook::show (menu, IlanaTheme::menuOptions (&shapesButton), [safe] (int result)
        {
            if (safe != nullptr && result > 0)
                safe->applyShape (result - 1);
        });
    }

public:
    // One of the basic shapes, as harmonics (index as in the SHAPES menu).
    void applyShape (int shape)
    {
        FrameRecipe recipe;
        recipe.kind = FrameRecipe::Kind::Harmonics;
        const auto count = 256;
        recipe.magnitudes.assign ((size_t) count, 0.0f);
        recipe.phases.assign ((size_t) count, 0.0f);
        for (int k = 1; k <= count; ++k)
        {
            auto& level = recipe.magnitudes[(size_t) k - 1];
            switch (shape)
            {
                case 0: level = k == 1 ? 1.0f : 0.0f; break;
                case 1: level = 1.0f / (float) k; break;
                case 2: level = (k % 2 == 1) ? 1.0f / (float) k : 0.0f; break;
                case 3:
                    level = (k % 2 == 1) ? 1.0f / (float) (k * k) : 0.0f;
                    recipe.phases[(size_t) k - 1] = ((k / 2) % 2 == 1) ? juce::MathConstants<float>::pi : 0.0f;
                    break;
                case 4: level = std::abs (std::sin (juce::MathConstants<float>::pi * (float) k * 0.25f)) / (float) k; break;
                case 5: level = (k == 1 || k == 2 || k == 3 || k == 4 || k == 6 || k == 8) ? 1.0f / std::sqrt ((float) k) : 0.0f; break;
                case 6: level = (k % 2 == 1) ? 1.0f / std::sqrt ((float) k) * std::exp (-(float) k / 24.0f) : 0.0f; break;
                case 7:
                {
                    // Vowel "ah": formants near 700 and 1200 Hz on a 110 Hz voice.
                    const auto hz = (float) k * 110.0f;
                    const auto f1 = std::exp (-std::pow ((hz - 700.0f) / 160.0f, 2.0f));
                    const auto f2 = 0.6f * std::exp (-std::pow ((hz - 1200.0f) / 200.0f, 2.0f));
                    level = (f1 + f2 + 0.03f) / std::sqrt ((float) k);
                    break;
                }
                default: break;
            }
        }
        auto last = count;
        while (last > 1 && recipe.magnitudes[(size_t) last - 1] == 0.0f)
            --last;
        recipe.magnitudes.resize ((size_t) last);
        recipe.phases.resize ((size_t) last);
        edit ([this, recipe] { doc.recipes[(size_t) selected] = recipe; doc.renderFrame (selected); });
        commitNow();
    }

    // Grows or shrinks the table to count frames, keeping the first and
    // last, and morphs everything between them.
    void morphTable (int count, bool spectral)
    {
        count = juce::jlimit (3, WavetableDoc::maxFrames, count);
        edit ([this, count, spectral]
        {
            auto first = doc.frames.front();
            auto last = doc.frames.back();
            auto firstRecipe = doc.recipes.front();
            auto lastRecipe = doc.recipes.back();
            doc.frames.assign ((size_t) count, first);
            doc.recipes.assign ((size_t) count, {});
            doc.recipes.front() = firstRecipe;
            doc.frames.back() = last;
            doc.recipes.back() = lastRecipe;
            doc.morph (0, count - 1, spectral);
            selected = juce::jmin (selected, count - 1);
        });
        commitNow();
    }

private:
    void showMorphMenu()
    {
        juce::PopupMenu menu;
        const auto next = nextKeyframe();
        menu.addItem (1, "Crossfade frame " + juce::String (selected + 1) + " to " + juce::String (next + 1), next - selected >= 2);
        menu.addItem (2, "Spectral morph frame " + juce::String (selected + 1) + " to " + juce::String (next + 1), next - selected >= 2);
        menu.addSeparator();
        juce::PopupMenu crossfade, spectral;
        for (int count : { 8, 16, 32, 64, 128, 256 })
        {
            crossfade.addItem (100 + count, juce::String (count) + " frames");
            spectral.addItem (1000 + count, juce::String (count) + " frames");
        }
        menu.addSubMenu ("Whole table: crossfade first to last", crossfade);
        menu.addSubMenu ("Whole table: spectral morph first to last", spectral);
        juce::Component::SafePointer<WavetableEditor> safe (this);
        MenuLook::show (menu, IlanaTheme::menuOptions (&morphButton), [safe, next] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            if (result == 1 || result == 2)
            {
                const auto endFrame = juce::jmin (next, safe->doc.getNumFrames() - 1);
                if (endFrame - safe->selected >= 2)
                {
                    safe->edit ([safe, endFrame, result] { safe->doc.morph (safe->selected, endFrame, result == 2); });
                    safe->commitNow();
                }
            }
            else if (result >= 1000)
                safe->morphTable (result - 1000, true);
            else if (result >= 100)
                safe->morphTable (result - 100, false);
        });
    }

    // The next frame after the selected one that isn't a morph result (the
    // other end of a morph), or the last frame.
    int nextKeyframe() const
    {
        for (int i = selected + 2; i < doc.getNumFrames(); ++i)
            if (doc.recipes[(size_t) i].kind != FrameRecipe::Kind::Raw)
                return i;
        return doc.getNumFrames() - 1;
    }

    void showImportMenu()
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Open wavetable file (Serum, Vital, ilanaSynth...)");
        menu.addItem (2, "Make a wavetable from any audio (resynthesis)...");
        menu.addItem (3, "Vocode: harmonics follow the audio's spectrum over time...");
        menu.addItem (4, "Time slice: cut the audio into equal slices, one cycle each...");
        juce::Component::SafePointer<WavetableEditor> safe (this);
        MenuLook::show (menu, IlanaTheme::menuOptions (&importButton), [safe] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            safe->chooser = std::make_unique<juce::FileChooser> ("Import a wavetable",
                                                                 juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                                 "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
            const auto mode = result == 2 ? Wavetable::LoadMode::Resynthesize
                              : result == 3 ? Wavetable::LoadMode::Vocode
                              : result == 4 ? Wavetable::LoadMode::TimeSlice
                                            : Wavetable::LoadMode::Automatic;
            safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                        [safe, mode] (const juce::FileChooser& chooser)
            {
                if (safe != nullptr && chooser.getResult().existsAsFile())
                    safe->importFile (chooser.getResult(), mode);
            });
        });
    }

public:
    bool importFile (const juce::File& file, Wavetable::LoadMode loadMode)
    {
        WavetableDoc loaded;
        if (! WavetableDoc::loadFromFile (file, loaded, loadMode))
        {
            ConfirmOverlay::tell (this, "Import", "Could not read " + file.getFileName() + ".");
            return false;
        }
        edit ([this, &loaded] { doc = std::move (loaded); selected = 0; });
        nameEditor.setText (doc.name, false);
        commitNow();
        return true;
    }

private:
    void exportTable()
    {
        chooser = std::make_unique<juce::FileChooser> ("Export wavetable",
                                                       WavetableDoc::getLibraryFolder().getChildFile (
                                                           juce::File::createLegalFileName (doc.name.isNotEmpty() ? doc.name : juce::String ("Wavetable")) + ".wav"),
                                                       "*.wav");
        juce::Component::SafePointer<WavetableEditor> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe] (const juce::FileChooser& fileChooser)
        {
            auto file = fileChooser.getResult();
            if (safe == nullptr || file == juce::File())
                return;
            file = file.withFileExtension ("wav");
            if (! safe->doc.exportWav (file))
                ConfirmOverlay::tell (safe.getComponent(), "Export", "Could not write " + file.getFullPathName() + ".");
        });
    }

    void showLibraryMenu()
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Save to library");
        menu.addItem (2, "Open the library folder");
        const auto files = WavetableDoc::getLibraryFolder().findChildFiles (juce::File::findFiles, false, "*.wav");
        juce::Array<juce::File> sorted (files);
        sorted.sort();
        if (! sorted.isEmpty())
        {
            menu.addSeparator();
            menu.addSectionHeader ("Load from library");
            for (int i = 0; i < juce::jmin (200, sorted.size()); ++i)
                menu.addItem (100 + i, sorted[i].getFileNameWithoutExtension()
                                           + (sorted[i].withFileExtension ("ilwt").existsAsFile() ? "  (editable)" : ""));
        }
        juce::Component::SafePointer<WavetableEditor> safe (this);
        MenuLook::show (menu, IlanaTheme::menuOptions (&libraryButton), [safe, sorted] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;
            if (result == 1)
                safe->saveToLibrary();
            else if (result == 2)
            {
                WavetableDoc::getLibraryFolder().createDirectory();
                WavetableDoc::getLibraryFolder().startAsProcess();
            }
            else if (result - 100 < sorted.size())
                safe->importFile (sorted[result - 100], Wavetable::LoadMode::Frames);
        });
    }

    // A table of the same name in the library is replaced only when asked;
    // "Keep both" saves this one as "<name> 2".
    void saveToLibrary()
    {
        const auto save = [this] (const juce::String& fileName)
        {
            juce::File written;
            if (doc.saveToLibrary (fileName, &written))
                showMessage ("Saved " + written.getFileName());
            else
                ConfirmOverlay::tell (this, "Library", "Could not save to " + WavetableDoc::getLibraryFolder().getFullPathName() + ".");
        };

        const auto existing = WavetableDoc::getLibraryFile (doc.name);
        if (! existing.existsAsFile())
        {
            save (doc.name);
            return;
        }

        juce::Component::SafePointer<WavetableEditor> safe (this);
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Library",
                                               "Replace " + existing.getFileNameWithoutExtension() + "?",
                                               "REPLACE", "KEEP BOTH", "CANCEL", this,
                                               juce::ModalCallbackFunction::create ([safe, save] (int choice)
                                               {
                                                   if (safe == nullptr || choice == 0)
                                                       return;
                                                   save (choice == 1 ? safe->doc.name : WavetableDoc::getUnusedLibraryName (safe->doc.name));
                                               }));
    }

    void showMessage (const juce::String& text)
    {
        formulaMessage.setText (text, juce::dontSendNotification);
        resized();
    }

    void setMode (Mode newMode)
    {
        mode = newMode;
        formulaMessage.setText ({}, juce::dontSendNotification);
        for (auto* button : { &drawButton, &spectrumButton, &formulaButton })
            button->setToggleState (false, juce::dontSendNotification);
        (mode == Mode::Draw ? drawButton : mode == Mode::Spectrum ? spectrumButton : formulaButton)
            .setToggleState (true, juce::dontSendNotification);
        const auto formula = mode == Mode::Formula;
        formulaEditor.setVisible (formula);
        applyFrameButton.setVisible (formula);
        applyAllButton.setVisible (formula);
        snap.setVisible (mode == Mode::Draw);
        smoothing.setVisible (mode == Mode::Draw);
        smoothLabel.setVisible (mode == Mode::Draw);
        filmStrip.setVisible (mode == Mode::Draw);
        resized();
        repaint();
    }

    // Runs a change to the doc, then refreshes the view and sends the table
    // to the sound shortly. (Undo is the patch's: see commitNow.)
    template <typename Change>
    void edit (Change&& change, bool /*withUndo*/ = true)
    {
        // The table is read again first: a patch loaded since the last edit
        // has its own, which the change must start from.
        if (! commitPending && ! dragging && changedElsewhere())
        {
            bind();
            refresh();
        }

        change();
        doc.factoryIndex = -1; // edited: no longer the factory table
        doc.recipes.resize (doc.frames.size());
        selected = juce::jlimit (0, juce::jmax (0, doc.getNumFrames() - 1), selected);
        refresh();
        commitSoon();
    }

    // Takes the slot's table from the patch (a new editor, or a load or an
    // undo changed it).
    void bind()
    {
        boundDoc = processorRef.getUserTableDocPtr (slot);
        boundGeneration = processorRef.getPatchGeneration();
        doc = processorRef.getUserTableDoc (slot);
        if (doc.frames.empty())
            doc = WavetableDoc::sine();
        doc.recipes.resize (doc.frames.size());
        selected = juce::jlimit (0, doc.getNumFrames() - 1, selected);
        nameEditor.setText (doc.name, false);
        gestureOpen = false;
        dragging = false;
        commitPending = false;
    }

    bool changedElsewhere() const
    {
        return processorRef.getUserTableDocPtr (slot) != boundDoc || processorRef.getPatchGeneration() != boundGeneration;
    }

    // A drag is one undo step: the patch's state is taken at the mouse-down.
    void beginDrag()
    {
        if (! commitPending && changedElsewhere())
        {
            bind();
            refresh();
        }

        dragging = true;
        if (! gestureOpen)
        {
            processorRef.beginEdit ("Edit wavetable");
            gestureOpen = true;
        }
    }

    // UNDO and Ctrl+Z are the patch's undo (the table edits are in it).
    void stepHistory (bool redo)
    {
        if (commitPending || gestureOpen)
            commitNow();
        else
            processorRef.endEdit();

        processorRef.apvts.copyState();

        if (redo)
            processorRef.getUndoManager().redo();
        else
            processorRef.getUndoManager().undo();

        if (changedElsewhere())
            bind();

        refresh();
    }

    void refresh()
    {
        selected = juce::jlimit (0, juce::jmax (0, doc.getNumFrames() - 1), selected);
        const auto& recipe = doc.recipes[(size_t) selected];
        if (recipe.kind == FrameRecipe::Kind::Draw)
            smoothing.setValue (recipe.smoothing, juce::dontSendNotification);
        // SMOOTH shapes drawn frames only; a frame that isn't drawn yet takes
        // it at the first stroke, so it stays movable but dimmed.
        smoothing.setAlpha (recipe.kind == FrameRecipe::Kind::Draw ? 1.0f : 0.5f);
        smoothLabel.setAlpha (recipe.kind == FrameRecipe::Kind::Draw ? 1.0f : 0.5f);
        if (recipe.kind == FrameRecipe::Kind::Formula)
            formulaEditor.setText (recipe.formula, false);
        addButton.setEnabled (doc.getNumFrames() < WavetableDoc::maxFrames);
        duplicateButton.setEnabled (doc.getNumFrames() < WavetableDoc::maxFrames);
        deleteButton.setEnabled (doc.getNumFrames() > 1);
        upButton.setEnabled (selected > 0);
        downButton.setEnabled (selected < doc.getNumFrames() - 1);
        undoButton.setEnabled (processorRef.getUndoManager().canUndo());
        frameStrip.setSize (juce::jmax (10, frameView.getWidth() - 8),
                            juce::jmax (frameView.getHeight(), doc.getNumFrames() * FrameStrip::rowHeight));
        const auto rowTop = selected * FrameStrip::rowHeight;
        if (rowTop < frameView.getViewPositionY() || rowTop + FrameStrip::rowHeight > frameView.getViewPositionY() + frameView.getHeight())
            frameView.setViewPosition (0, juce::jmax (0, rowTop - frameView.getHeight() / 2));
        frameStrip.repaint();
        filmStrip.repaint();
        canvas.repaint();
        repaint();
    }

    void commitSoon (int milliseconds = 120)
    {
        commitPending = true;
        commitDue = juce::Time::getMillisecondCounter() + (juce::uint32) milliseconds;
    }

    void timerCallback() override
    {
        if (commitPending)
        {
            if ((juce::int32) (juce::Time::getMillisecondCounter() - commitDue) >= 0)
                commitNow (! dragging);
        }
        else if (! dragging && changedElsewhere())
        {
            bind();
            refresh();
        }

        undoButton.setEnabled (processorRef.getUndoManager().canUndo());
    }

    void close()
    {
        if (commitPending || gestureOpen)
            commitNow();
        if (onClose != nullptr)
        {
            auto callback = onClose;
            juce::MessageManager::callAsync (callback);
        }
    }

    IlanaSynthAudioProcessor& processorRef;
    int slot = 0;
    juce::Colour colour;
    WavetableDoc doc;
    int selected = 0;
    Mode mode = Mode::Draw;
    bool spectrumDragPhase = false;
    float spectrumDragScale = 0.0f; // the bars' scale while a drag is on (0: none)
    int spectrumLastHarmonic = 1;
    float spectrumLastT = 0.0f;
    juce::Point<float> lastDraw;
    // What the patch held in the slot when the editor last read or wrote it
    // (by identity), and the patch load it belongs to.
    std::shared_ptr<const WavetableDoc> boundDoc;
    unsigned boundGeneration = 0;
    bool commitPending = false, gestureOpen = false, dragging = false;
    juce::uint32 commitDue = 0;
    std::unique_ptr<juce::FileChooser> chooser;

    static constexpr int side = 168, footHeight = 28; // off-grid
    juce::Rectangle<int> statusArea, kindArea;
    juce::TextEditor nameEditor;
    WindowParts::GlyphButton closeButton { WindowParts::GlyphButton::Glyph::cross, "Close" };
    WindowParts::TextAction undoButton { "Undo" }, importButton { "Load a sound or a table..." }, exportButton { "Save as .wav..." }, libraryButton { "Your library..." };
    WindowParts::ActionButton addButton { "Add" }, duplicateButton { "Copy" }, deleteButton { "Delete" }, upButton { "Earlier" }, downButton { "Later" };
    WindowParts::WordTab drawButton { "Draw" }, spectrumButton { "Harmonics" }, formulaButton { "Formula" };
    WindowParts::TextAction shapesButton { "Start from a shape..." }, morphButton { "Morph frames..." };
    WindowParts::ActionButton applyFrameButton { "This frame" }, applyAllButton { "All frames" };
    juce::Slider smoothing;
    juce::Label smoothLabel;
    juce::ComboBox snap;
    juce::TextEditor formulaEditor;
    juce::Label formulaMessage;
    FrameStrip frameStrip;
    FilmStrip filmStrip;
    juce::Viewport frameView;
    Canvas canvas;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WavetableEditor)
};
