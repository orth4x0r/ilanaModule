#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../PluginProcessor.h"
#include "IlanaLookAndFeel.h"
#include "AnimationUtils.h"
#include "GenerativeWidgets.h"
#include "pages/OscColumnParts.h"
#include "pages/PageLook.h"

// The clip sequencer's piano roll (review 6, after Serum 2's): a keyboard
// column (black and white keys, every C named; click a key to hear it, drag
// it to scroll), a bar / beat ruler with the playhead (drag it to scroll,
// double-click to fit the clip), the note grid, and a velocity lane under
// it. Double-click empty space to add a note (on the GRID, at the last
// velocity set), click a note to select it (shift-click adds), drag on empty
// space to select a group, drag notes to move them and a note's right edge
// to resize, right-click to delete. DRAW (D) makes a click place a note and a
// drag paint a run of them (review 7, S7-18). Keys: Ctrl+A, Delete,
// Ctrl+C / V / D, Q quantises, arrows nudge (shift: an octave or a bar). The
// wheel scrolls the pitches, Alt+wheel zooms them, Ctrl+wheel zooms in time,
// shift+wheel scrolls it; the bar at the right edge scrolls the pitches too.
// The roll opens fitted to the clip's notes, and notes out of view are
// counted at the top and bottom edges (S7-17). Edits go straight to the
// patch's clips (ClipState), one undo step per click, drag or key; a note
// placed or picked plays briefly.
class ClipEditor : public juce::Component,
                   public juce::SettableTooltipClient,
                   private IlanaAnim::FrameTimer
{
public:
    // GRID's choices, straight then triplet; a view setting, not saved.
    static constexpr int numGrids = 8;
    static constexpr int defaultGrid = 2; // 1/16

    static const char* gridName (int index)
    {
        static const char* const names[] = { "1/4", "1/8", "1/16", "1/32", "1/4 T", "1/8 T", "1/16 T", "1/32 T" };
        return names[juce::jlimit (0, numGrids - 1, index)];
    }

    // In beats (quarter notes).
    static float gridBeats (int index)
    {
        index = juce::jlimit (0, numGrids - 1, index);
        return std::ldexp (1.0f, -(index % 4)) * (index >= 4 ? 2.0f / 3.0f : 1.0f);
    }

    ClipEditor (IlanaSynthAudioProcessor& processor, juce::Colour colourIn)
        : processorRef (processor), colour (colourIn)
    {
        setTooltip ("Clip piano roll\n"
                    "Double-click to add a note, then drag to lengthen it. In DRAW (or D) a click adds one and a drag paints a run.\n"
                    "Click to select (shift adds); drag empty space to select several.\n"
                    "Drag to move, drag the right edge to resize, right-click to delete.\n"
                    "Delete, Ctrl+C / V / D, Q quantises, arrows nudge (shift: octave / bar).\n"
                    "Drag the lane below for velocity.\n"
                    "Wheel: pitch. Alt+wheel: row height. Ctrl+wheel: zoom. Drag the ruler to scroll.\n"
                    "Click a key to hear it.");
        setWantsKeyboardFocus (true);
        reload (true);
        startTimerHz (30);
    }

    ~ClipEditor() override
    {
        stopAudition();
        if (editOpen)
        {
            processorRef.endEdit();
            editOpen = false;
        }
    }

    void setGrid (int index)
    {
        gridIndex = juce::jlimit (0, numGrids - 1, index);
        repaint();
    }

    int getGrid() const { return gridIndex; }

    // DRAW: a click on empty space places a note, a drag paints a run.
    void setDrawMode (bool shouldDraw)
    {
        if (drawMode == shouldDraw)
            return;

        drawMode = shouldDraw;

        if (onDrawModeChanged != nullptr)
            onDrawModeChanged (drawMode);

        repaint();
    }

    bool isDrawMode() const { return drawMode; }
    std::function<void (bool)> onDrawModeChanged;

    // Notes of the clip above and below the rows shown (the edge markers).
    std::pair<int, int> notesOutOfView() const
    {
        auto above = 0, below = 0;
        const auto highest = lowNote + visibleRows() - 1;

        for (const auto& n : clip.notes)
        {
            above += n.note > highest ? 1 : 0;
            below += n.note < lowNote ? 1 : 0;
        }

        return { above, below };
    }

    // Selects the notes starting in [from, to) beats (the snapshot tool).
    void selectStartingIn (float from, float to)
    {
        selected.assign (clip.notes.size(), false);

        for (size_t i = 0; i < clip.notes.size(); ++i)
            selected[i] = clip.notes[i].start >= from && clip.notes[i].start < to;

        repaint();
    }
    float getZoom() const { return zoom; }
    int getLowNote() const { return lowNote; }

    int getNumSelected() const { return (int) std::count (selected.begin(), selected.end(), true); }

    void selectAll()
    {
        selected.assign (clip.notes.size(), true);
        repaint();
    }

    // Zoom in time around the view's centre (the zoom buttons); 1 shows the
    // whole clip.
    void zoomBy (float factor)
    {
        const auto centre = viewStart + viewBeats() * 0.5f;
        zoom *= factor;
        clampView();
        viewStart = centre - viewBeats() * 0.5f;
        clampView();
        repaint();
    }

    void resized() override
    {
        // The roll opens on its notes once it has a size (S7-17), and keeps
        // them in view through a resize until the pitches are scrolled.
        if (! pitchViewTouched)
            fitPitchToNotes();
        else
            lowNote = juce::jlimit (0, 128 - visibleRows(), lowNote);
    }

    void zoomToFit()
    {
        zoom = 1.0f;
        viewStart = 0.0f;
        repaint();
    }

    // Geometry for the UI test: a beat's x, a note row's centre y, a
    // velocity's y in the lane, and the areas.
    float xForBeat (float beat) const { return beatToX (beat); }
    float yForNote (int note) const { return noteBounds ({ 0.0f, 1.0f, note, 100 }).getCentreY(); }
    float yForVelocity (int velocity) const
    {
        const auto lane = laneBounds();
        return lane.getBottom() - (lane.getHeight() - headSize) * (float) velocity / 127.0f;
    }
    juce::Rectangle<float> getGridArea() const { return gridBounds(); }
    juce::Rectangle<float> getKeysArea() const { return keysBounds(); }
    juce::Rectangle<float> getRulerArea() const { return rulerBounds(); }
    int getLowestShownNote() const { return lowNote; }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        IlanaTheme::paintWell (g, *this, bounds, 6.0f);

        const auto on = GenerativeWidgets::read (processorRef, "clip_on") > 0.5f;
        const auto grid = gridBounds();
        const auto lane = laneBounds();
        const auto keys = keysBounds();
        const auto ruler = rulerBounds();
        const auto rows = visibleRows();
        const auto rowHeight = grid.getHeight() / (float) rows;
        const auto viewEnd = viewStart + viewBeats();
        const auto playhead = processorRef.getClipPlayhead();
        const auto playing = on && playhead >= 0.0f;
        const auto mouse = getMouseXYRelative().toFloat();
        const auto hoverNote = isMouseOver() && (grid.contains (mouse) || keys.contains (mouse)) && dragMode == Drag::none
                                   ? yToNote (mouse.y) : -1;

        // The notes sounding under the playhead light their keys.
        std::array<bool, 128> sounding {};
        if (playing)
            for (const auto& n : clip.notes)
                if (playhead >= n.start && playhead < n.start + n.length)
                    sounding[(size_t) juce::jlimit (0, 127, n.note)] = true;

        // Rows: black keys' rows darker, every C a line; the row under the
        // pointer faintly lit.
        for (int row = 0; row < rows; ++row)
        {
            const auto note = lowNote + row;
            const auto y = grid.getBottom() - (float) (row + 1) * rowHeight;
            const auto black = juce::MidiMessage::isMidiNoteBlack (note);
            g.setColour (juce::Colours::white.withAlpha (note == hoverNote ? 0.07f : black ? 0.0f : 0.035f));
            g.fillRect (juce::Rectangle<float> (grid.getX(), y, grid.getWidth(), rowHeight));

            if (note % 12 == 0)
            {
                g.setColour (juce::Colours::white.withAlpha (0.1f));
                g.fillRect (grid.getX(), y + rowHeight - 0.5f, grid.getWidth(), 1.0f);
            }
            else if (note % 12 == 5)
            {
                g.setColour (juce::Colours::white.withAlpha (0.04f)); // E | F
                g.fillRect (grid.getX(), y + rowHeight - 0.5f, grid.getWidth(), 1.0f);
            }
        }

        paintKeys (g, keys, rows, rowHeight, hoverNote, sounding);

        // The velocity lane's floor and label.
        g.setColour (juce::Colours::black.withAlpha (0.18f));
        g.fillRect (lane);
        g.setColour (IlanaTheme::Ui::text3);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
        g.drawText ("VEL", juce::Rectangle<float> (bounds.getX() + 6.0f, lane.getY(), keys.getWidth() - 6.0f, lane.getHeight()).toNearestInt(),
                    juce::Justification::centredLeft);

        // Its scale, as the arp's VEL lane has (review 9, S9-11): 127 at the
        // top, 1 at the foot, 64 between when there is room.
        if (lane.getHeight() >= 28.0f)
        {
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny));
            const auto tick = [&] (int velocity)
            {
                const auto y = lane.getBottom() - (lane.getHeight() - headSize) * (float) velocity / 127.0f;
                g.drawText (juce::String (velocity), juce::Rectangle<float> (keys.getRight() - 30.0f, y - 6.0f, 26.0f, 12.0f).toNearestInt(),
                            juce::Justification::centredRight, false);
            };
            tick (127);
            tick (1);

            if (lane.getHeight() >= 52.0f)
                tick (64);
        }

        // Grid lines (when they are far enough apart), beats, the bars stronger.
        const auto step = gridStep();

        if (beatToX (step) - beatToX (0.0f) >= 5.0f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.03f));

            for (auto k = std::ceil (viewStart / step - 1.0e-4f); k * step <= viewEnd + 1.0e-4f; k += 1.0f)
                g.fillRect (beatToX (k * step), grid.getY(), 1.0f, grid.getHeight());
        }

        for (auto beat = (int) std::ceil (viewStart - 1.0e-4f); (float) beat <= viewEnd + 1.0e-4f; ++beat)
        {
            const auto x = juce::jmin (grid.getRight() - 1.0f, beatToX ((float) beat));
            const auto bar = beat % ClipState::beatsPerBar == 0;
            g.setColour (juce::Colours::white.withAlpha (bar ? 0.18f : 0.07f));
            g.fillRect (x, grid.getY(), bar ? 1.5f : 1.0f, grid.getHeight());
            g.fillRect (x, lane.getY(), 1.0f, lane.getHeight());
        }

        paintRuler (g, ruler, playing ? playhead : -1.0f);

        // The root note (C3) plays the clip as written.
        if (ClipState::rootNote >= lowNote && ClipState::rootNote < lowNote + rows)
        {
            g.setColour (colour.withAlpha (0.35f));
            g.fillRect (grid.getX(), grid.getBottom() - (float) (ClipState::rootNote - lowNote) * rowHeight - 0.5f, grid.getWidth(), 1.0f);
        }

        const auto anySelected = getNumSelected() > 0;

        {
            juce::Graphics::ScopedSaveState clipToGrid (g);
            juce::RectangleList<int> region (grid.toNearestInt());
            region.add (lane.expanded (3.0f, 3.0f).withRight (lane.getRight()).toNearestInt()); // a velocity head on beat 0 or at 127
            g.reduceClipRegion (region);

            // Unselected notes first, the selection over them.
            for (const auto drawSelected : { false, true })
                for (size_t i = 0; i < clip.notes.size(); ++i)
                {
                    const auto isSelected = i < selected.size() && selected[i];

                    if (isSelected == drawSelected)
                        paintNote (g, clip.notes[i], isSelected, anySelected, on, grid, lane, rowHeight);
                }
        }

        // A stem's value, on hover and while its bar is dragged.
        {
            auto shownNote = -1;

            if (dragMode == Drag::none && isMouseOver() && lane.expanded (0.0f, 2.0f).contains (mouse))
                for (size_t i = 0; i < clip.notes.size(); ++i)
                    if (std::abs (beatToX (clip.notes[i].start) - mouse.x) <= 4.0f)
                        shownNote = (int) i;

            if (shownNote >= 0 || dragMode == Drag::velocity)
            {
                const auto value = shownNote >= 0 ? clip.notes[(size_t) shownNote].velocity : lastVelocity;
                const auto x = shownNote >= 0 ? beatToX (clip.notes[(size_t) shownNote].start) : mouse.x;
                const auto text = juce::String (value);
                const auto font = IlanaTheme::font (IlanaTheme::TextSize::tiny, true);
                const auto width = (float) juce::GlyphArrangement::getStringWidthInt (font, text) + 8.0f;
                const auto flag = juce::Rectangle<float> (width, 13.0f)
                                      .withPosition (juce::jlimit (grid.getX(), grid.getRight() - width, x + 6.0f), lane.getY() + 1.0f);
                g.setColour (IlanaTheme::Ui::bg.withAlpha (0.9f));
                g.fillRoundedRectangle (flag, 3.0f);
                g.setColour (IlanaTheme::Ui::text);
                g.setFont (font);
                g.drawText (text, flag.toNearestInt(), juce::Justification::centred, false);
            }
        }

        if (playing && playhead >= viewStart && playhead <= viewEnd)
        {
            const auto x = beatToX (playhead);
            g.setColour (colour.withAlpha (0.12f));
            g.fillRect (x - 5.0f, grid.getY(), 5.0f, lane.getBottom() - grid.getY());
            g.setColour (juce::Colours::white.withAlpha (0.9f));
            g.fillRect (x - 0.75f, grid.getY(), 1.5f, grid.getHeight());
            g.fillRect (x - 0.75f, lane.getY(), 1.5f, lane.getHeight());
        }

        if (dragMode == Drag::select)
        {
            const auto band = juce::Rectangle<float> (bandStart, bandEnd).getIntersection (grid);
            g.setColour (colour.withAlpha (0.12f));
            g.fillRect (band);
            g.setColour (colour.withAlpha (0.7f));
            g.drawRect (band, 1.0f);
        }

        // The keyboard's and the ruler's edges.
        g.setColour (IlanaTheme::Ui::line);
        g.fillRect (grid.getX() - 1.0f, ruler.getY(), 1.0f, lane.getBottom() - ruler.getY());
        g.fillRect (keys.getX(), grid.getY() - 1.0f, grid.getRight() - keys.getX(), 1.0f);

        paintPitchScroll (g, grid, rows);

        // What the roll is waiting for, on a plate in the grid (CLIP off only
        // dims the notes: the PATTERN header says it is off).
        const auto message = clip.notes.empty() ? juce::String (drawMode ? "EMPTY: click to place a note, drag to paint a run, or IMPORT MIDI"
                                                                         : "EMPTY: double-click to add a note (or DRAW), or IMPORT MIDI")
                                                : juce::String();

        if (message.isNotEmpty() && dragMode == Drag::none)
        {
            const auto font = IlanaTheme::font (IlanaTheme::TextSize::label, true);
            const auto plate = juce::Rectangle<float> ((float) juce::GlyphArrangement::getStringWidthInt (font, message) + 24.0f, 22.0f)
                                   .withPosition (grid.getRight() - 8.0f - ((float) juce::GlyphArrangement::getStringWidthInt (font, message) + 24.0f),
                                                  grid.getY() + 6.0f);
            g.setColour (IlanaTheme::Ui::well.withAlpha (0.9f));
            g.fillRoundedRectangle (plate, 11.0f);
            g.setColour (IlanaTheme::Ui::line);
            g.drawRoundedRectangle (plate.reduced (0.5f), 11.0f, 1.0f);
            g.setColour (IlanaTheme::Ui::text2);
            g.setFont (font);
            g.drawText (message, plate.toNearestInt(), juce::Justification::centred);
        }
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto hit = noteAt (event.position);
        setMouseCursor (laneBounds().contains (event.position)            ? juce::MouseCursor::UpDownResizeCursor
                        : rulerBounds().contains (event.position)         ? juce::MouseCursor::LeftRightResizeCursor
                        : keysBounds().contains (event.position)          ? juce::MouseCursor::PointingHandCursor
                        : pitchScrollBounds().contains (event.position)
                              || markerAt (event.position) != 0          ? juce::MouseCursor::PointingHandCursor
                        : hit >= 0 && onResizeEdge (hit, event.position) ? juce::MouseCursor::LeftRightResizeCursor
                        : hit < 0 && drawMode && gridBounds().contains (event.position) ? juce::MouseCursor::CrosshairCursor
                                                                           : juce::MouseCursor::NormalCursor);
        repaint(); // the row under the pointer
    }

    void mouseExit (const juce::MouseEvent&) override { repaint(); }

    void mouseDown (const juce::MouseEvent& event) override
    {
        reload (false);
        endGesture();
        cancelled = false;

        if (IlanaAnim::showing (*this))
            grabKeyboardFocus();

        const auto position = event.position;
        const auto grid = gridBounds();

        // An edge marker brings its notes into view; the bar at the right
        // edge scrolls the pitches.
        if (const auto marker = markerAt (position); marker != 0)
        {
            showOutOfView (marker > 0);
            return;
        }

        if (pitchScrollBounds().expanded (2.0f, 0.0f).contains (position))
        {
            dragMode = Drag::pitchScroll;
            scrollOrigin = (float) lowNote;
            pitchViewTouched = true;
            const auto rows = visibleRows();
            const auto thumb = pitchThumb();

            // A click off the thumb jumps it there first.
            if (! thumb.contains (position))
            {
                lowNote = juce::jlimit (0, 128 - rows, juce::roundToInt ((grid.getBottom() - position.y) / grid.getHeight() * 128.0f
                                                                         - (float) rows * 0.5f));
                scrollOrigin = (float) lowNote;
                repaint();
            }

            return;
        }

        // The ruler: drag to scroll in time, double-click to fit the clip.
        if (rulerBounds().contains (position))
        {
            if (event.getNumberOfClicks() >= 2)
            {
                zoomToFit();
                return;
            }

            dragMode = Drag::scroll;
            scrollOrigin = viewStart;
            return;
        }

        // A key: plays its note; dragging scrolls the pitches.
        if (keysBounds().contains (position))
        {
            dragMode = Drag::keys;
            pitchViewTouched = true;
            scrollOrigin = (float) lowNote;
            audition (yToNote (position.y), lastVelocity);
            return;
        }

        // The velocity lane: drag across the bars to set them (only the
        // selected notes when the bar grabbed is one of them).
        if (laneBounds().expanded (0.0f, 2.0f).contains (position) && position.x >= grid.getX())
        {
            onlySelected = false;

            for (size_t i = 0; i < clip.notes.size(); ++i)
                onlySelected = onlySelected || (selected[i] && std::abs (beatToX (clip.notes[i].start) - position.x) <= 4.0f);

            startGesture (Drag::velocity, "Clip velocity");
            lastVelocityX = position.x;
            paintVelocity (position.x, position.x, position.y);
            return;
        }

        const auto hit = noteAt (position);

        if (event.mods.isPopupMenu())
        {
            if (hit >= 0)
            {
                if (! selected[(size_t) hit])
                    selectOnly (hit);

                deleteSelected();
            }

            return;
        }

        if (hit >= 0)
        {
            if (event.mods.isShiftDown())
            {
                selected[(size_t) hit] = ! selected[(size_t) hit];

                if (! selected[(size_t) hit])
                {
                    repaint();
                    return;
                }
            }
            else if (! selected[(size_t) hit])
            {
                selectOnly (hit);
            }

            const auto& n = clip.notes[(size_t) hit];
            const auto resizing = onResizeEdge (hit, position);
            startGesture (resizing ? Drag::resize : Drag::move,
                          getNumSelected() > 1 ? (resizing ? "Resize clip notes" : "Move clip notes")
                                               : (resizing ? "Resize clip note" : "Move clip note"));
            dragHit = hit;
            dragOrigin = clip;
            grabBeat = xToBeat (position.x) - n.start;
            dragNote = n.note;
            audition (n.note, n.velocity);
            repaint();
            return;
        }

        if (! grid.contains (position))
            return;

        // DRAW: a click places a note in the cell under it, dragging on
        // paints a run along the grid at the pointer's pitch (Alt: stretches
        // the placed note instead).
        if (drawMode)
        {
            if ((int) clip.notes.size() >= ClipState::maxNotes)
                return;

            const auto stretch = event.mods.isAltDown();
            startGesture (stretch ? Drag::resize : Drag::paint, stretch ? "Add clip note" : "Draw clip notes");
            ClipNote n;
            n.start = floorToGrid (xToBeat (position.x));
            n.length = lastLength;
            n.note = yToNote (position.y);
            n.velocity = lastVelocity;
            constrain (n);
            clip.notes.push_back (n);
            selectOnly ((int) clip.notes.size() - 1);
            dragHit = (int) clip.notes.size() - 1;
            dragOrigin = clip;
            dragNote = n.note;
            paintOrigin = n.start;
            paintLast = position;
            paintCells.clear();
            paintCells.push_back (0);
            commit();
            audition (n.note, n.velocity);
            return;
        }

        // A double-click on empty space adds a note in the grid cell under
        // it; holding the second click and dragging lengthens it, as in
        // Ableton (a plain double-click keeps the default length).
        if (event.getNumberOfClicks() >= 2)
        {
            if ((int) clip.notes.size() >= ClipState::maxNotes)
                return;

            startGesture (Drag::resize, "Add clip note");
            extendingNew = true;
            lengthGrab = xToBeat (position.x);
            ClipNote n;
            n.start = floorToGrid (xToBeat (position.x));
            n.length = lastLength;
            n.note = yToNote (position.y);
            n.velocity = lastVelocity;
            constrain (n);
            clip.notes.push_back (n);
            selectOnly ((int) clip.notes.size() - 1);
            dragHit = (int) clip.notes.size() - 1;
            dragOrigin = clip;
            dragNote = n.note;
            commit();
            audition (n.note, n.velocity);
            return;
        }

        // A drag on empty space selects what it covers (shift adds to the
        // selection); a plain click clears it.
        dragMode = Drag::select;
        bandStart = bandEnd = position;
        bandBase = event.mods.isShiftDown() ? selected : std::vector<bool> (clip.notes.size(), false);
        selected = bandBase;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (cancelled)
            return;

        const auto position = event.position;

        if (dragMode == Drag::scroll)
        {
            viewStart = scrollOrigin - (float) event.getDistanceFromDragStartX() / gridBounds().getWidth() * viewBeats();
            clampView();
            repaint();
            return;
        }

        if (dragMode == Drag::pitchScroll)
        {
            const auto rows = visibleRows();
            lowNote = juce::jlimit (0, 128 - rows, juce::roundToInt (scrollOrigin - (float) event.getDistanceFromDragStartY()
                                                                                     / gridBounds().getHeight() * 128.0f));
            repaint();
            return;
        }

        if (dragMode == Drag::paint)
        {
            paintRun (position);
            return;
        }

        if (dragMode == Drag::keys)
        {
            const auto rowHeight = gridBounds().getHeight() / (float) visibleRows();
            lowNote = juce::jlimit (0, 128 - visibleRows(),
                                    juce::roundToInt (scrollOrigin + (float) event.getDistanceFromDragStartY() / rowHeight));
            repaint();
            return;
        }

        if (dragMode == Drag::velocity)
        {
            paintVelocity (lastVelocityX, position.x, position.y);
            lastVelocityX = position.x;
            return;
        }

        if (dragMode == Drag::select)
        {
            bandEnd = position;
            const auto band = juce::Rectangle<float> (bandStart, bandEnd);

            for (size_t i = 0; i < clip.notes.size(); ++i)
                selected[i] = bandBase[i] || band.intersects (noteBounds (clip.notes[i]));

            repaint();
            return;
        }

        if ((dragMode != Drag::move && dragMode != Drag::resize) || dragHit < 0 || dragHit >= (int) dragOrigin.notes.size())
            return;

        const auto& origin = dragOrigin.notes[(size_t) dragHit];
        const auto step = gridStep();
        clip = dragOrigin;

        if (dragMode == Drag::resize)
        {
            // A note from a double-click lengthens by how far the pointer
            // moved from the second click, so a plain double-click keeps
            // its length; an edge drag sets the end at the pointer.
            const auto length = juce::jmax (step, extendingNew
                                                      ? snap (origin.length + xToBeat (position.x) - lengthGrab)
                                                      : snap (xToBeat (position.x) - origin.start + step * 0.5f));
            const auto delta = length - origin.length;

            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (selected[i])
                {
                    clip.notes[i].length = juce::jmax (step, dragOrigin.notes[i].length + delta);
                    constrain (clip.notes[i]);
                }

            lastLength = clip.notes[(size_t) dragHit].length;
        }
        else
        {
            // The grabbed note lands on the grid; the others keep their
            // distance from it. Less than half a step from where it was
            // leaves it there (an imported note may sit off the grid).
            const auto raw = xToBeat (position.x) - grabBeat;
            auto beats = std::abs (raw - origin.start) < step * 0.5f ? 0.0f : snap (raw) - origin.start;
            auto notes = yToNote (position.y) - origin.note;
            limitShift (dragOrigin, beats, notes);

            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (selected[i])
                {
                    clip.notes[i].start += beats;
                    clip.notes[i].note += notes;
                    constrain (clip.notes[i]);
                }

            if (origin.note + notes != dragNote)
            {
                dragNote = origin.note + notes;
                audition (dragNote, origin.velocity);
            }
        }

        commit();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        endGesture();
        repaint();
    }

    // A mouse notch (about 0.5) and a touchpad's stream of tiny deltas move
    // the view by the same total: time and zoom follow the delta directly,
    // whole pitch rows come out of an accumulator.
    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        const auto horizontal = std::abs (wheel.deltaX) > std::abs (wheel.deltaY);
        const auto delta = horizontal ? wheel.deltaX : wheel.deltaY;

        if (event.mods.isAltDown() || ! (event.mods.isCommandDown() || event.mods.isCtrlDown() || event.mods.isShiftDown()
                                         || std::abs (wheel.deltaX) > std::abs (wheel.deltaY)))
            pitchViewTouched = true;

        if (event.mods.isAltDown())
        {
            // Zoom the pitches (taller or shorter rows) around the pointer's note.
            const auto anchor = yToNote (event.position.y);
            const auto fromBottom = anchor - lowNote;
            const auto before = visibleRows();
            rowScale = juce::jlimit (0.6f, 2.5f, rowScale * std::exp (juce::jlimit (-1.0f, 1.0f, delta) * 0.4f));
            const auto rows = visibleRows();
            lowNote = juce::jlimit (0, 128 - rows, anchor - juce::roundToInt ((float) fromBottom * (float) rows / (float) before));
        }
        else if (event.mods.isCommandDown() || event.mods.isCtrlDown())
        {
            // Zoom in time around the pointer.
            const auto anchor = xToBeat (event.position.x);
            const auto fraction = (event.position.x - gridBounds().getX()) / gridBounds().getWidth();
            zoom *= std::exp (juce::jlimit (-1.0f, 1.0f, delta) * 0.45f);
            clampView();
            viewStart = anchor - fraction * viewBeats();
            clampView();
        }
        else if (event.mods.isShiftDown() || horizontal)
        {
            viewStart -= juce::jlimit (-1.0f, 1.0f, delta) * viewBeats() * 0.25f;
            clampView();
        }
        else
        {
            const auto rows = visibleRows();
            rowScroll += juce::jlimit (-1.0f, 1.0f, delta) * 6.0f;
            const auto whole = (int) rowScroll;
            rowScroll -= (float) whole;
            lowNote = juce::jlimit (0, 128 - rows, lowNote + whole);
        }

        repaint();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        reload (false);
        const auto modifiers = key.getModifiers();
        const auto code = key.getKeyCode();
        const auto letter = juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) code);
        const auto any = getNumSelected() > 0;

        // Esc during a note, velocity or draw drag puts the clip back as it
        // was at mouse-down; the step it opened ends unchanged, so none is made.
        if (code == juce::KeyPress::escapeKey && editOpen && ! cancelled)
        {
            cancelled = true;
            clip = clipAtDown;
            paintCells.clear();

            if (selected.size() != clip.notes.size())
                selected.assign (clip.notes.size(), false);

            stopAudition();
            commit();
            return true;
        }

        if (code == juce::KeyPress::escapeKey && dragMode == Drag::select)
        {
            dragMode = Drag::none;
            repaint();
            return true;
        }

        // Ignore destructive edits while a mouse drag is in progress so
        // `selected` and `clip` never desync against `dragOrigin`.
        if (dragMode != Drag::none)
            return false;

        if (modifiers.isCommandDown() || modifiers.isCtrlDown())
        {
            if (letter == 'A')
                selectAll();
            else if (letter == 'C')
                copySelection();
            else if (letter == 'V')
                paste();
            else if (letter == 'D')
                duplicateSelection();
            else
                return false; // Ctrl+Z and the rest belong to the editor

            return true;
        }

        if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
        {
            deleteSelected();
            return any;
        }

        if (code == juce::KeyPress::escapeKey && any)
        {
            selected.assign (clip.notes.size(), false);
            repaint();
            return true;
        }

        if (letter == 'Q' && ! modifiers.isAltDown())
            return quantise();

        if (letter == 'D' && ! modifiers.isAltDown())
        {
            setDrawMode (! drawMode);
            return true;
        }

        const auto shift = modifiers.isShiftDown();

        if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
            return nudge (0.0f, (code == juce::KeyPress::upKey ? 1 : -1) * (shift ? 12 : 1));

        if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
            return nudge ((code == juce::KeyPress::rightKey ? 1.0f : -1.0f) * (shift ? (float) ClipState::beatsPerBar : gridStep()), 0);

        return false;
    }

    // The clip shown follows the CLIP choice; a new clip centres on its notes.
    void reload (bool force)
    {
        if (dragMode != Drag::none && ! force)
            return;

        const auto index = juce::jlimit (0, ClipState::numClips - 1, juce::roundToInt (GenerativeWidgets::read (processorRef, "clip_index")));
        const auto epoch = processorRef.getDataEpoch();

        if (! force && index == shownIndex && epoch == shownEpoch)
            return;

        const auto changedClip = index != shownIndex;
        shownIndex = index;
        shownEpoch = epoch;
        clip = processorRef.getClipState().getClip (index);
        selected.assign (clip.notes.size(), false); // the order may have changed
        clampView();

        // A clip opened (or replaced from outside: a preset, an import, an
        // undo) fits its notes, unless the pitches were scrolled by hand and
        // some of its notes are still in view.
        const auto [above, below] = notesOutOfView();
        const auto noneInView = ! clip.notes.empty() && above + below == (int) clip.notes.size();

        if (changedClip || force)
            pitchViewTouched = false;

        if (changedClip || force || ! pitchViewTouched || noneInView)
            fitPitchToNotes();

        repaint();
    }

    // Edits of the selection, one undo step each (the keys call them).
    void deleteSelected()
    {
        if (getNumSelected() == 0)
            return;

        processorRef.performEdit (getNumSelected() > 1 ? "Delete clip notes" : "Delete clip note", [this]
        {
            Clip kept = clip;
            kept.notes.clear();

            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (! selected[i])
                    kept.notes.push_back (clip.notes[i]);

            clip = std::move (kept);
            selected.assign (clip.notes.size(), false);
            commit();
        });
    }

    void copySelection()
    {
        if (getNumSelected() == 0)
            return;

        const auto range = selectionRange();
        clipboard().notes.clear();

        for (size_t i = 0; i < clip.notes.size(); ++i)
            if (selected[i])
            {
                auto n = clip.notes[i];
                n.start -= range.first;
                clipboard().notes.push_back (n);
            }

        clipboard().end = range.second;
    }

    // At the playhead while the clip plays, else just after the selection
    // (or after where the notes were copied from).
    void paste()
    {
        if (clipboard().notes.empty())
            return;

        const auto playhead = processorRef.getClipPlayhead();
        const auto on = GenerativeWidgets::read (processorRef, "clip_on") > 0.5f;
        const auto at = on && playhead >= 0.0f ? floorToGrid (playhead)
                      : getNumSelected() > 0  ? selectionRange().second
                                              : clipboard().end;
        insert (clipboard().notes, at, "Paste clip notes");
    }

    // A copy of the selection right after it.
    void duplicateSelection()
    {
        if (getNumSelected() == 0)
            return;

        const auto range = selectionRange();
        std::vector<ClipNote> notes;

        for (size_t i = 0; i < clip.notes.size(); ++i)
            if (selected[i])
            {
                auto n = clip.notes[i];
                n.start -= range.first;
                notes.push_back (n);
            }

        insert (notes, range.second, "Duplicate clip notes");
    }

    // QUANTISE: moves the selected notes' starts (every note's, with none
    // selected) to the nearest GRID line, as one undo step. False when
    // nothing moved.
    bool quantise()
    {
        reload (false);
        const auto all = getNumSelected() == 0;
        auto changed = false;

        for (size_t i = 0; i < clip.notes.size(); ++i)
            changed = changed || ((all || selected[i]) && std::abs (snap (clip.notes[i].start) - clip.notes[i].start) > 1.0e-4f);

        if (! changed)
            return false;

        processorRef.performEdit ("Quantise clip notes", [this, all]
        {
            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (all || selected[i])
                {
                    clip.notes[i].start = snap (clip.notes[i].start);
                    constrain (clip.notes[i]);
                }

            commit();
        });

        return true;
    }

    // Moves the selection by beats and semitones, as far as it fits.
    bool nudge (float beats, int notes)
    {
        if (getNumSelected() == 0)
            return false;

        limitShift (clip, beats, notes);

        if (beats == 0.0f && notes == 0)
            return true;

        processorRef.performEdit ("Nudge clip notes", [&]
        {
            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (selected[i])
                {
                    clip.notes[i].start += beats;
                    clip.notes[i].note += notes;
                    constrain (clip.notes[i]);
                }

            commit();
        });

        if (notes != 0)
            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (selected[i])
                {
                    audition (clip.notes[i].note, clip.notes[i].velocity);
                    break;
                }

        return true;
    }

private:
    static constexpr float keyWidth = 46.0f;
    static constexpr float rulerHeight = 18.0f;
    static constexpr float headSize = 5.0f; // a velocity stem's head
    static constexpr int auditionMs = 250;
    enum class Drag { none, move, resize, velocity, select, scroll, keys, pitchScroll, paint };

    struct Clipboard
    {
        std::vector<ClipNote> notes; // starts from the copied range's start
        float end = 0.0f;            // where the copied range ended
    };

    // Shared by every piano roll, so notes copy between clips.
    static Clipboard& clipboard()
    {
        static Clipboard shared;
        return shared;
    }

    // The keyboard: white keys light, black keys dark and shorter, each C
    // named on its key; the key under the pointer and the keys the playhead
    // is sounding lit.
    void paintKeys (juce::Graphics& g, juce::Rectangle<float> keys, int rows, float rowHeight, int hoverNote,
                    const std::array<bool, 128>& sounding) const
    {
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (keys.toNearestInt());

        const auto whiteKey = juce::Colour (0xffb9bec6);
        const auto blackKey = juce::Colour (0xff1c1e22);
        const auto lit = [this, hoverNote, &sounding] (int note, juce::Colour base)
        {
            return sounding[(size_t) juce::jlimit (0, 127, note)] ? colour.interpolatedWith (base, 0.15f)
                 : note == hoverNote                               ? base.interpolatedWith (colour, 0.45f)
                                                                   : base;
        };

        g.setColour (whiteKey);
        g.fillRect (keys);

        for (int row = 0; row < rows; ++row)
        {
            const auto note = lowNote + row;
            const auto y = keys.getBottom() - (float) (row + 1) * rowHeight;
            const auto key = juce::Rectangle<float> (keys.getX(), y, keys.getWidth(), rowHeight);

            if (juce::MidiMessage::isMidiNoteBlack (note))
                continue;

            g.setColour (lit (note, whiteKey));
            g.fillRect (key);

            // The line under a white key that has a white key below it
            // (C over B, F over E); the others sit on a black key.
            if (note % 12 == 0 || note % 12 == 5)
            {
                g.setColour (juce::Colours::black.withAlpha (0.35f));
                g.fillRect (key.getX(), key.getBottom() - 0.5f, key.getWidth(), 1.0f);
            }

            if ((note % 12 == 0 || note == hoverNote) && rowHeight >= 9.0f)
            {
                g.setColour (juce::Colour (0xff2a2d33));
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
                g.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, 3),
                            key.withTrimmedRight (4.0f).toNearestInt(), juce::Justification::centredRight, false);
            }
        }

        // Black keys over the white ones, short of the column's right edge,
        // with a faint line through their middle where the white keys meet.
        for (int row = 0; row < rows; ++row)
        {
            const auto note = lowNote + row;

            if (! juce::MidiMessage::isMidiNoteBlack (note))
                continue;

            const auto y = keys.getBottom() - (float) (row + 1) * rowHeight;
            g.setColour (juce::Colours::black.withAlpha (0.3f));
            g.fillRect (keys.getX(), y + rowHeight * 0.5f - 0.5f, keys.getWidth(), 1.0f);
            const auto key = juce::Rectangle<float> (keys.getX(), y, keys.getWidth() * 0.62f, rowHeight).reduced (0.0f, 0.5f);
            g.setColour (lit (note, blackKey));
            g.fillRoundedRectangle (key, 1.5f);

            // The key under the pointer names itself (white keys do above).
            if (note == hoverNote && rowHeight >= 9.0f)
            {
                g.setColour (juce::Colour (0xff2a2d33));
                g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
                g.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, 3),
                            juce::Rectangle<float> (keys.getX(), y, keys.getWidth(), rowHeight).withTrimmedRight (4.0f).toNearestInt(),
                            juce::Justification::centredRight, false);
            }
        }
    }

    // The ruler: bar numbers, beat ticks (and beat numbers when there is
    // room), where the view sits in the clip while zoomed, and the playhead.
    void paintRuler (juce::Graphics& g, juce::Rectangle<float> ruler, float playhead) const
    {
        const auto grid = gridBounds();
        const auto strip = ruler.withLeft (grid.getX()).withRight (grid.getRight());
        g.setColour (juce::Colours::white.withAlpha (0.04f));
        g.fillRect (strip);

        const auto beatWidth = beatToX (1.0f) - beatToX (0.0f);
        const auto viewEnd = viewStart + viewBeats();
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));

        for (auto beat = (int) std::ceil (viewStart - 1.0e-4f); (float) beat <= viewEnd + 1.0e-4f; ++beat)
        {
            const auto x = beatToX ((float) beat);
            const auto bar = beat % ClipState::beatsPerBar == 0;
            const auto barNumber = beat / ClipState::beatsPerBar + 1;
            g.setColour (juce::Colours::white.withAlpha (bar ? 0.4f : 0.18f));
            g.fillRect (x, bar ? strip.getY() + 3.0f : strip.getBottom() - 5.0f, 1.0f, bar ? strip.getHeight() - 3.0f : 5.0f);

            if (bar && beat < (int) lengthBeats())
            {
                g.setColour (IlanaTheme::Ui::text2);
                g.drawText (juce::String (barNumber), juce::Rectangle<float> (x + 4.0f, strip.getY(), 30.0f, strip.getHeight() - 2.0f).toNearestInt(),
                            juce::Justification::centredLeft, false);
            }
            else if (! bar && beatWidth >= 34.0f)
            {
                g.setColour (IlanaTheme::Ui::text3);
                g.drawText (juce::String (barNumber) + "." + juce::String (beat % ClipState::beatsPerBar + 1),
                            juce::Rectangle<float> (x + 3.0f, strip.getY(), 30.0f, strip.getHeight() - 2.0f).toNearestInt(),
                            juce::Justification::centredLeft, false);
            }
        }

        // Zoomed in: where the view sits in the clip, along the ruler's foot.
        if (zoom > 1.001f)
        {
            const auto length = (float) lengthBeats();
            g.setColour (juce::Colours::white.withAlpha (0.08f));
            g.fillRect (strip.getX(), strip.getBottom() - 2.0f, strip.getWidth(), 2.0f);
            g.setColour (colour.withAlpha (0.8f));
            g.fillRect (strip.getX() + strip.getWidth() * viewStart / length, strip.getBottom() - 2.0f,
                        strip.getWidth() * viewBeats() / length, 2.0f);
        }

        // The playhead: a marker on the ruler.
        if (playhead >= viewStart && playhead <= viewEnd)
        {
            const auto x = beatToX (playhead);
            juce::Path marker;
            marker.addTriangle (x - 5.0f, strip.getY() + 2.0f, x + 5.0f, strip.getY() + 2.0f, x, strip.getBottom() - 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.95f));
            g.fillPath (marker);
        }

        // (The corner over the keys stays empty: GRID is the menu below the
        // roll, review 7, S7-38.)
    }

    // One note: a block in its row (velocity sets its strength), a stem in
    // the velocity lane, and its name when it is wide enough. The selection
    // is drawn bright with a white outline; with a selection made, the other
    // notes step back.
    void paintNote (juce::Graphics& g, const ClipNote& n, bool isSelected, bool anySelected, bool on,
                    juce::Rectangle<float> grid, juce::Rectangle<float> lane, float rowHeight) const
    {
        // With a selection made the others go grey and faint, so the picked
        // notes read at a glance (review 7, V7-38).
        const auto shade = 0.5f + 0.5f * (float) n.velocity / 127.0f;
        const auto stepsBack = anySelected && ! isSelected;
        const auto strength = (on ? 1.0f : 0.6f) * (stepsBack ? 0.4f : 1.0f);
        const auto fill = isSelected ? colour.interpolatedWith (juce::Colours::white, 0.45f)
                                     : (stepsBack ? colour.withMultipliedSaturation (0.35f) : colour).withAlpha (shade * strength);

        // Its velocity: a stem with a head at the level.
        const auto x = beatToX (n.start);

        if (x >= grid.getX() - 4.0f && x <= grid.getRight())
        {
            const auto top = lane.getBottom() - (lane.getHeight() - headSize) * (float) n.velocity / 127.0f;
            g.setColour (fill);
            g.fillRect (x, top, 1.5f, lane.getBottom() - top);
            g.fillEllipse (x + 0.75f - headSize * 0.5f, top - headSize * 0.5f, headSize, headSize);

            if (isSelected)
            {
                g.setColour (juce::Colours::white);
                g.drawEllipse (x + 0.75f - headSize * 0.5f, top - headSize * 0.5f, headSize, headSize, 1.2f);
            }
        }

        const auto r = noteBounds (n).reduced (0.0f, rowHeight >= 8.0f ? 1.0f : 0.5f);

        if (! r.intersects (grid))
            return;

        if (isSelected)
        {
            g.setColour (colour.withAlpha (0.45f));
            g.fillRoundedRectangle (r.expanded (2.5f), 4.0f);
        }

        g.setColour (fill);
        g.fillRoundedRectangle (r, 2.0f);
        g.setColour (isSelected ? juce::Colours::white : juce::Colours::black.withAlpha (stepsBack ? 0.25f : 0.45f));
        g.drawRoundedRectangle (r.reduced (isSelected ? 0.75f : 0.5f), 2.0f, isSelected ? 1.5f : 1.0f);

        // A wide enough note names itself.
        if (r.getWidth() >= 32.0f && r.getHeight() >= 9.0f)
        {
            g.setColour (juce::Colours::black.withAlpha (isSelected ? 0.85f : 0.7f * strength));
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            g.drawText (juce::MidiMessage::getMidiNoteName (n.note, true, true, 3), r.withTrimmedLeft (4.0f).toNearestInt(),
                        juce::Justification::centredLeft, false);
        }
    }

    void timerCallback() override
    {
        if (auditionNote >= 0 && juce::Time::getMillisecondCounter() >= auditionEnd)
            stopAudition();

        if (! IlanaAnim::showing (*this))
            return;

        reload (false);
        const auto playhead = processorRef.getClipPlayhead();
        const auto signature = processorRef.getUiEpoch() ^ IlanaAnim::mouseSignature (*this)
                             ^ ((juce::uint64) (playhead * 64.0f + 64.0f) << 40) ^ ((juce::uint64) lowNote << 52);

        if (changeGate.check (signature))
            repaint();
    }

    double lengthBeats() const { return (double) (clip.bars * ClipState::beatsPerBar); }
    float gridStep() const { return gridBeats (gridIndex); }
    float viewBeats() const { return (float) lengthBeats() / zoom; }

    // Zoom stops at one beat across; the view stays inside the clip.
    void clampView()
    {
        const auto length = (float) lengthBeats();
        zoom = juce::jlimit (1.0f, juce::jmax (1.0f, length), zoom);
        viewStart = juce::jlimit (0.0f, length - viewBeats(), viewStart);
    }

    float laneHeight() const { return juce::jlimit (18.0f, 48.0f, ((float) getHeight() - 8.0f) * 0.18f); }

    juce::Rectangle<float> rulerBounds() const
    {
        return getLocalBounds().toFloat().reduced (0.0f, 3.0f).removeFromTop (rulerHeight).withTrimmedRight (6.0f);
    }

    juce::Rectangle<float> gridBounds() const
    {
        auto area = getLocalBounds().toFloat().reduced (0.0f, 3.0f);
        area.removeFromTop (rulerHeight + 1.0f);
        return area.withTrimmedLeft (keyWidth).withTrimmedRight (6.0f).withTrimmedBottom (laneHeight() + 5.0f);
    }

    juce::Rectangle<float> keysBounds() const
    {
        const auto grid = gridBounds();
        return { 1.0f, grid.getY(), keyWidth - 2.0f, grid.getHeight() };
    }

    juce::Rectangle<float> laneBounds() const
    {
        const auto grid = gridBounds();
        return { grid.getX(), grid.getBottom() + 5.0f, grid.getWidth(), laneHeight() };
    }

    // Rows of about 12 px (Alt+wheel makes them taller or shorter), 8 to 72
    // of them.
    int visibleRows() const { return juce::jlimit (8, 72, juce::roundToInt (gridBounds().getHeight() / (12.0f * rowScale))); }

    // The bar at the grid's right edge: the rows shown out of the 128, the
    // clip's pitch span marked on its track.
    juce::Rectangle<float> pitchScrollBounds() const
    {
        const auto grid = gridBounds();
        return { grid.getRight() + 1.5f, grid.getY(), 4.0f, grid.getHeight() };
    }

    juce::Rectangle<float> pitchThumb() const
    {
        const auto track = pitchScrollBounds();
        const auto rows = (float) visibleRows();
        const auto top = track.getBottom() - track.getHeight() * ((float) lowNote + rows) / 128.0f;
        return { track.getX(), top, track.getWidth(), juce::jmax (8.0f, track.getHeight() * rows / 128.0f) };
    }

    void paintPitchScroll (juce::Graphics& g, juce::Rectangle<float> grid, int rows) const
    {
        const auto track = pitchScrollBounds();
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRoundedRectangle (track, 2.0f);

        if (! clip.notes.empty())
        {
            auto lowest = 127, highest = 0;

            for (const auto& n : clip.notes)
            {
                lowest = juce::jmin (lowest, n.note);
                highest = juce::jmax (highest, n.note);
            }

            const auto y = [&track] (float note) { return track.getBottom() - track.getHeight() * note / 128.0f; };
            g.setColour (colour.withAlpha (0.55f));
            g.fillRect (juce::Rectangle<float> (track.getX() + 1.0f, y ((float) highest + 1.0f), 2.0f,
                                                juce::jmax (2.0f, y ((float) lowest) - y ((float) highest + 1.0f))));
        }

        const auto hovered = isMouseOver() && pitchScrollBounds().expanded (2.0f, 0.0f).contains (getMouseXYRelative().toFloat());
        g.setColour (juce::Colours::white.withAlpha (dragMode == Drag::pitchScroll || hovered ? 0.6f : 0.35f));
        g.drawRoundedRectangle (pitchThumb().reduced (0.5f), 2.0f, 1.0f);

        // Notes above or below the rows shown: "▲ 3" / "▼ 2" at the edges.
        const auto [above, below] = notesOutOfView();

        for (const auto up : { true, false })
        {
            const auto count = up ? above : below;

            if (count == 0)
                continue;

            const auto plate = markerBounds (up);
            g.setColour (IlanaTheme::Ui::well.withAlpha (0.92f));
            g.fillRoundedRectangle (plate, 8.0f);
            g.setColour (colour.withAlpha (0.8f));
            g.drawRoundedRectangle (plate.reduced (0.5f), 8.0f, 1.0f);
            g.setColour (IlanaTheme::Ui::text);
            g.setFont (IlanaTheme::font (IlanaTheme::TextSize::tiny, true));
            g.drawText (juce::String (juce::CharPointer_UTF8 (up ? "\xe2\x96\xb2 " : "\xe2\x96\xbc ")) + juce::String (count),
                        plate.toNearestInt(), juce::Justification::centred, false);
        }

        juce::ignoreUnused (grid, rows);
    }

    juce::Rectangle<float> markerBounds (bool up) const
    {
        const auto grid = gridBounds();
        const auto plate = juce::Rectangle<float> (40.0f, 16.0f);
        return up ? plate.withPosition (grid.getRight() - 46.0f, grid.getY() + 4.0f)
                  : plate.withPosition (grid.getRight() - 46.0f, grid.getBottom() - 20.0f);
    }

    // +1 over the "above" marker, -1 over the "below" one, else 0.
    int markerAt (juce::Point<float> position) const
    {
        const auto [above, below] = notesOutOfView();

        if (above > 0 && markerBounds (true).contains (position))
            return 1;

        return below > 0 && markerBounds (false).contains (position) ? -1 : 0;
    }

    // Scrolls just far enough to bring the nearest notes out of view above
    // (or below) to the edge.
    void showOutOfView (bool up)
    {
        const auto rows = visibleRows();
        const auto highest = lowNote + rows - 1;
        auto target = up ? 128 : -1;

        for (const auto& n : clip.notes)
            target = up ? (n.note > highest ? juce::jmin (target, n.note) : target)
                        : (n.note < lowNote ? juce::jmax (target, n.note) : target);

        if (target < 0 || target > 127)
            return;

        // Up: the nearest note above lands a row under the top; down: the
        // nearest below a row over the foot.
        lowNote = juce::jlimit (0, 128 - rows, up ? target - rows + 2 : target - 1);
        pitchViewTouched = true;
        repaint();
    }

    // DRAW's run: a note in every grid cell the pointer crosses (cells of the
    // last length, on the grid), never two in one cell. A cell takes the
    // pitch the pointer had where it crossed it, along the line from where
    // the last event was to this one (a fast sweep makes few events, and
    // none of its cells should take the last pitch). The pointer above or
    // below the roll keeps the top or bottom row, and a spot that already
    // holds a note of that pitch is left alone.
    void paintRun (juce::Point<float> position)
    {
        const auto grid = gridBounds();
        position.y = juce::jlimit (grid.getY() + 0.01f, grid.getBottom() - 0.01f, position.y);
        const auto from = paintLast;
        paintLast = position;
        const auto spacing = juce::jmax (gridStep(), ceilToGrid (lastLength));
        const auto cell = (int) std::floor ((xToBeat (position.x) - paintOrigin) / spacing + 1.0e-4f);
        const auto last = paintCells.empty() ? 0 : paintCells.back();
        const auto direction = cell >= last ? 1 : -1;
        const auto fromBeat = xToBeat (from.x), toBeat = xToBeat (position.x);
        auto added = false;

        for (auto c = last; c != cell + direction; c += direction)
        {
            const auto start = paintOrigin + (float) c * spacing;

            if (std::find (paintCells.begin(), paintCells.end(), c) != paintCells.end()
                || start < -1.0e-4f || start > (float) lengthBeats() - shortestNote() + 1.0e-4f
                || (int) clip.notes.size() >= ClipState::maxNotes)
                continue;

            const auto across = std::abs (toBeat - fromBeat) < 1.0e-4f
                                    ? 1.0f
                                    : juce::jlimit (0.0f, 1.0f, (start + spacing * 0.5f - fromBeat) / (toBeat - fromBeat));
            ClipNote n;
            n.start = start;
            n.length = lastLength;
            n.note = yToNote (from.y + (position.y - from.y) * across);
            n.velocity = lastVelocity;
            constrain (n);

            if (std::any_of (clip.notes.begin(), clip.notes.end(), [&n] (const ClipNote& other)
                             { return other.note == n.note && std::abs (other.start - n.start) < 1.0e-3f; }))
            {
                paintCells.push_back (c);
                continue;
            }

            clip.notes.push_back (n);
            selected.push_back (true);
            paintCells.push_back (c);
            added = true;
        }

        if (added)
        {
            commit();
            const auto note = clip.notes.back().note;

            if (note != dragNote)
            {
                dragNote = note;
                audition (note, lastVelocity);
            }
        }
    }

    // Rows tall enough to show every note of the clip, down to 9 px (the
    // notes keep their names), then the view that shows the most of them.
    void fitPitchToNotes()
    {
        rowScale = 1.0f;

        if (! clip.notes.empty() && getHeight() > 0)
        {
            auto lowest = 127, highest = 0;

            for (const auto& n : clip.notes)
            {
                lowest = juce::jmin (lowest, n.note);
                highest = juce::jmax (highest, n.note);
            }

            const auto span = highest - lowest + 3; // a row spare at each side

            if (span > visibleRows())
                rowScale = juce::jlimit (0.75f, 1.0f, gridBounds().getHeight() / (12.0f * (float) span));
        }

        centreOnNotes();
    }

    void centreOnNotes()
    {
        auto centre = 60;

        if (! clip.notes.empty())
        {
            auto lowest = 127, highest = 0;

            for (const auto& n : clip.notes)
            {
                lowest = juce::jmin (lowest, n.note);
                highest = juce::jmax (highest, n.note);
            }

            centre = (lowest + highest) / 2;
        }

        const auto rows = visibleRows();
        lowNote = juce::jlimit (0, 128 - rows, centre - rows / 2);

        // A clip wider than the rows: the window holding the most notes,
        // the one nearest the centre among equals (the edge markers count
        // the rest).
        auto best = -1;

        for (auto low = juce::jmax (0, lowNote - rows); low <= juce::jmin (128 - rows, lowNote + rows); ++low)
        {
            auto inView = 0;

            for (const auto& n : clip.notes)
                inView += n.note >= low && n.note < low + rows ? 1 : 0;

            if (inView > best || (inView == best && std::abs (low - (centre - rows / 2)) < std::abs (lowNote - (centre - rows / 2))))
            {
                best = inView;
                lowNote = low;
            }
        }
    }

    float beatToX (float beat) const { return gridBounds().getX() + gridBounds().getWidth() * (beat - viewStart) / viewBeats(); }
    float xToBeat (float x) const { return viewStart + (x - gridBounds().getX()) / gridBounds().getWidth() * viewBeats(); }
    float snap (float beat) const { return std::floor (beat / gridStep() + 0.5f) * gridStep(); }
    float floorToGrid (float beat) const { return std::floor (beat / gridStep() + 1.0e-3f) * gridStep(); }
    float ceilToGrid (float beat) const { return std::ceil (beat / gridStep() - 1.0e-3f) * gridStep(); }

    int yToNote (float y) const
    {
        const auto grid = gridBounds();
        const auto rowHeight = grid.getHeight() / (float) visibleRows();
        return juce::jlimit (0, 127, lowNote + (int) std::floor ((grid.getBottom() - y) / rowHeight));
    }

    juce::Rectangle<float> noteBounds (const ClipNote& n) const
    {
        const auto grid = gridBounds();
        const auto rowHeight = grid.getHeight() / (float) visibleRows();
        const auto y = grid.getBottom() - (float) (n.note - lowNote + 1) * rowHeight;
        return { beatToX (n.start), y, juce::jmax (3.0f, beatToX (n.start + n.length) - beatToX (n.start)), rowHeight };
    }

    int noteAt (juce::Point<float> position) const
    {
        if (! gridBounds().contains (position))
            return -1;

        for (int i = (int) clip.notes.size() - 1; i >= 0; --i)
            if (noteBounds (clip.notes[(size_t) i]).expanded (0.0f, 0.5f).contains (position))
                return i;

        return -1;
    }

    bool onResizeEdge (int index, juce::Point<float> position) const
    {
        const auto r = noteBounds (clip.notes[(size_t) index]);
        return position.x > r.getRight() - juce::jmin (6.0f, r.getWidth() * 0.4f);
    }

    // The shortest note: a grid step, at most a sixteenth.
    float shortestNote() const { return juce::jmin (gridStep(), 0.25f); }

    void constrain (ClipNote& n) const
    {
        const auto length = (float) lengthBeats();
        n.note = juce::jlimit (0, 127, n.note);
        n.velocity = juce::jlimit (1, 127, n.velocity);
        n.start = juce::jlimit (0.0f, length - shortestNote(), n.start);
        n.length = juce::jlimit (shortestNote(), length - n.start, n.length);
    }

    void selectOnly (int index)
    {
        selected.assign (clip.notes.size(), false);
        selected[(size_t) index] = true;
        repaint();
    }

    // The selected notes' span, out to the grid on both sides.
    std::pair<float, float> selectionRange() const
    {
        auto from = (float) lengthBeats(), to = 0.0f;

        for (size_t i = 0; i < clip.notes.size(); ++i)
            if (selected[i])
            {
                from = juce::jmin (from, clip.notes[i].start);
                to = juce::jmax (to, clip.notes[i].start + clip.notes[i].length);
            }

        from = floorToGrid (from);
        return { from, juce::jmax (from + gridStep(), ceilToGrid (to)) };
    }

    // Shrinks a shift of the selected notes so none leaves the clip or the keyboard.
    void limitShift (const Clip& from, float& beats, int& notes) const
    {
        const auto latest = (float) lengthBeats() - shortestNote();

        for (size_t i = 0; i < from.notes.size(); ++i)
            if (selected[i])
            {
                const auto& n = from.notes[i];
                beats = juce::jlimit (-n.start, juce::jmax (0.0f, latest - n.start), beats);
                notes = juce::jlimit (-n.note, 127 - n.note, notes);
            }
    }

    // Adds notes (starts relative to `at`) as one step and selects them;
    // those past the clip's end are left out.
    void insert (const std::vector<ClipNote>& notes, float at, const juce::String& name)
    {
        processorRef.performEdit (name, [&]
        {
            selected.assign (clip.notes.size(), false);

            for (auto n : notes)
            {
                n.start += at;

                if (n.start >= (float) lengthBeats() - 1.0e-3f || (int) clip.notes.size() >= ClipState::maxNotes)
                    continue;

                constrain (n);
                clip.notes.push_back (n);
                selected.push_back (true);
            }

            commit();
        });
    }

    // Sets the velocity of the bars between two x positions from a y in the lane.
    void paintVelocity (float x0, float x1, float y)
    {
        const auto lane = laneBounds();
        const auto velocity = juce::jlimit (1, 127, juce::roundToInt ((lane.getBottom() - y) / (lane.getHeight() - headSize) * 127.0f));
        const auto low = juce::jmin (x0, x1) - 4.0f, high = juce::jmax (x0, x1) + 4.0f;
        auto changed = false;

        for (size_t i = 0; i < clip.notes.size(); ++i)
        {
            const auto x = beatToX (clip.notes[i].start);

            if (x < low || x > high || (onlySelected && ! selected[i]))
                continue;

            clip.notes[i].velocity = velocity;
            changed = true;
        }

        lastVelocity = velocity;

        if (changed)
            commit();
    }

    void startGesture (Drag mode, const juce::String& name)
    {
        dragMode = mode;
        processorRef.beginEdit (name); // closed on mouse-up: one undo step
        editOpen = true;
        clipAtDown = clip; // what Esc puts back
    }

    void endGesture()
    {
        dragMode = Drag::none;
        dragHit = -1;
        extendingNew = false;

        if (editOpen)
        {
            editOpen = false;
            processorRef.endEdit();
        }
    }

    // A short preview through the on-screen keyboard's queue. Not in Key
    // transpose while the clip is on: there a held key starts the clip.
    void audition (int note, int velocity)
    {
        stopAudition();

        if (GenerativeWidgets::read (processorRef, "clip_on") > 0.5f
            && juce::roundToInt (GenerativeWidgets::read (processorRef, "clip_mode")) == 0)
            return;

        processorRef.triggerPreviewNote (note, true, (float) velocity / 127.0f);
        auditionNote = note;
        auditionEnd = juce::Time::getMillisecondCounter() + (juce::uint32) auditionMs;
    }

    void stopAudition()
    {
        if (auditionNote < 0)
            return;

        processorRef.triggerPreviewNote (auditionNote, false);
        auditionNote = -1;
    }

    // Publishes the edit; the notes stay in the order they were made while
    // the editor shows them (ClipState sorts its own copy).
    void commit()
    {
        processorRef.getClipState().setClip (shownIndex, clip);
        processorRef.clipsEdited();
        shownEpoch = processorRef.getDataEpoch();
        repaint();
    }

    IlanaAnim::ChangeGate changeGate;
    IlanaSynthAudioProcessor& processorRef;
    juce::Colour colour;
    Clip clip, dragOrigin, clipAtDown;
    bool cancelled = false; // Esc was pressed in this drag: the rest of it is ignored
    std::vector<bool> selected, bandBase; // one per note of `clip`
    int shownIndex = -1;
    unsigned shownEpoch = 0;
    int lowNote = 48;
    float rowScroll = 0.0f;
    int gridIndex = defaultGrid;
    float zoom = 1.0f, viewStart = 0.0f, rowScale = 1.0f;
    // On by default (review 8, the Serum 2 speed table): the first click
    // in an empty roll writes a note. D, or the DRAW button, turns it off.
    bool drawMode = true;
    bool pitchViewTouched = false; // the pitches scrolled or zoomed by hand
    float paintOrigin = 0.0f;      // DRAW: the first note's start
    juce::Point<float> paintLast;  // DRAW: where the pointer was at the last event
    std::vector<int> paintCells;   // DRAW: the cells painted, in order
    Drag dragMode = Drag::none;
    bool editOpen = false, onlySelected = false;
    int dragHit = -1, dragNote = -1;
    float grabBeat = 0.0f, lengthGrab = 0.0f, lastLength = 1.0f, lastVelocityX = 0.0f, scrollOrigin = 0.0f;
    bool extendingNew = false;
    int lastVelocity = 100;
    juce::Point<float> bandStart, bandEnd;
    int auditionNote = -1;
    juce::uint32 auditionEnd = 0;
};


// The clip toolbar's names (GRID, LENGTH, ZOOM) in the style of SLOT and MODE
// beside them: the parameter menus' bold tracked caps in text3.
inline void styleToolbarLabel (juce::Label& label)
{
    label.setJustificationType (juce::Justification::centredLeft);
    label.setBorderSize ({ 0, 4, 0, 1 });
    label.setFont (IlanaTheme::font (IlanaTheme::TextSize::label, true).withKerningFactor (0.07f));
    label.setColour (juce::Label::textColourId, IlanaTheme::Ui::text3);
}

// GRID: the piano roll's snap, a menu like the parameter combos (a view
// setting of the roll, not part of the patch).
class ClipGridControl : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    ClipGridControl (ClipEditor& editorIn, const juce::String& labelText)
        : editor (editorIn)
    {
        label.setText (labelText, juce::dontSendNotification);
        styleToolbarLabel (label);
        addAndMakeVisible (label);

        for (int i = 0; i < ClipEditor::numGrids; ++i)
        {
            if (i == 4)
                combo.addSeparator();

            combo.addItem (ClipEditor::gridName (i), i + 1);
        }

        combo.setSelectedId (editor.getGrid() + 1, juce::dontSendNotification);
        combo.onChange = [this] { editor.setGrid (combo.getSelectedId() - 1); };
        addAndMakeVisible (combo);
        setTooltip ("Grid\nWhere the piano roll's notes snap, and how far the left / right arrows nudge them (T: triplets).");
        combo.setTooltip (getTooltip());
    }

    // Bare words and a chevron, its name before the value (SEQ's cards).
    void setBare()
    {
        bare = true;
        PageLook::styleMenu (combo);
        combo.getProperties().set ("textPrefix", label.getText());
        label.setVisible (false);
        resized();
    }
    juce::ComboBox& getComboBox() { return combo; }

    void resized() override
    {
        auto area = getLocalBounds();
        if (bare)
        {
            combo.setBounds (area);
            return;
        }
        label.setBounds (area.removeFromTop (13));
        combo.setBounds (area.removeFromTop (24));
    }

private:
    ClipEditor& editor;
    juce::ComboBox combo;
    juce::Label label;
    bool bare = false;
};

// LENGTH: the clip's length in bars, a menu like the parameter combos (it is
// part of the clip, so it is saved with the clips, not a parameter).
class ClipBarsControl : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    ClipBarsControl (IlanaSynthAudioProcessor& processor, const juce::String& labelText)
        : processorRef (processor)
    {
        label.setText (labelText, juce::dontSendNotification);
        styleToolbarLabel (label);
        addAndMakeVisible (label);

        for (int bars = 1; bars <= ClipState::maxBars; ++bars)
            combo.addItem (juce::String (bars) + (bars == 1 ? " bar" : " bars"), bars);

        addAndMakeVisible (combo);
        combo.onChange = [this]
        {
            if (updating)
                return;

            processorRef.performEdit ("Clip length", [this]
            {
                auto clip = processorRef.getClipState().getClip (currentIndex());
                clip.bars = combo.getSelectedId();
                processorRef.getClipState().setClip (currentIndex(), clip);
                processorRef.clipsEdited();
            });
        };
        setTooltip ("Length\nHow many bars (of four beats) the clip lasts before it loops.");
        combo.setTooltip (getTooltip());
        refresh();
    }

    // Shows the chosen clip's length (called on a timer by the page).
    void refresh()
    {
        const auto bars = processorRef.getClipState().getClip (currentIndex()).bars;

        if (combo.getSelectedId() != bars)
        {
            updating = true;
            combo.setSelectedId (bars, juce::dontSendNotification);
            updating = false;
        }
    }

    // Bare words and a chevron, its name before the value (SEQ's cards).
    void setBare()
    {
        bare = true;
        PageLook::styleMenu (combo);
        combo.getProperties().set ("textPrefix", label.getText());
        label.setVisible (false);
        resized();
    }
    juce::ComboBox& getComboBox() { return combo; }

    void resized() override
    {
        auto area = getLocalBounds();
        if (bare)
        {
            combo.setBounds (area);
            return;
        }
        label.setBounds (area.removeFromTop (13));
        combo.setBounds (area.removeFromTop (24));
    }

private:
    int currentIndex() const
    {
        return juce::jlimit (0, ClipState::numClips - 1, juce::roundToInt (GenerativeWidgets::read (processorRef, "clip_index")));
    }

    IlanaSynthAudioProcessor& processorRef;
    juce::ComboBox combo;
    juce::Label label;
    bool updating = false, bare = false;
};

// ZOOM: the piano roll's zoom in time, out / fit / in, under a label like the
// menus beside it (the wheel with Ctrl does the same around the pointer).
class ClipZoomControl : public juce::Component,
                        private juce::Timer
{
public:
    ClipZoomControl (ClipEditor& editorIn, const juce::String& labelText)
        : editor (editorIn)
    {
        label.setText (labelText, juce::dontSendNotification);
        styleToolbarLabel (label);
        addAndMakeVisible (label);

        out.setButtonText (juce::CharPointer_UTF8 ("\xe2\x88\x92"));
        in.setButtonText ("+");
        fit.setButtonText ("FIT");
        out.setTooltip ("Zoom out in time (Ctrl+wheel over the roll zooms around the pointer)");
        in.setTooltip ("Zoom in in time (Ctrl+wheel over the roll zooms around the pointer)");
        out.onClick = [this] { editor.zoomBy (0.5f); refresh(); };
        in.onClick = [this] { editor.zoomBy (2.0f); refresh(); };
        fit.onClick = [this] { editor.zoomToFit(); refresh(); };

        for (auto* button : { &out, &fit, &in })
            addAndMakeVisible (button);

        refresh();
        startTimerHz (8);
    }

    // Without its name, on a card's title line.
    void setBare()
    {
        bare = true;
        label.setVisible (false);
        fit.setButtonText ("Fit");
        for (auto* button : { &out, &fit, &in })
            button->setCentred();
        resized();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        if (bare)
        {
            out.setBounds (area.removeFromLeft (22));
            in.setBounds (area.removeFromRight (22));
            fit.setBounds (area);
            return;
        }
        label.setBounds (area.removeFromTop (13));
        auto row = area.removeFromTop (24);
        const auto sideWidth = juce::jmin (28, row.getWidth() / 4);
        out.setBounds (row.removeFromLeft (sideWidth));
        in.setBounds (row.removeFromRight (sideWidth));
        fit.setBounds (row.reduced (3, 0));
    }

private:
    // A greyed FIT says why (review 8, S8-39).
    void refresh()
    {
        const auto zoomed = editor.getZoom() > 1.001f;
        fit.setEnabled (zoomed);
        out.setEnabled (zoomed);
        fit.setTooltip (zoomed ? "Fit\nShow the whole clip (or double-click the roll's ruler)."
                               : "Fit\nThe whole clip is shown already: zoom in with + (or Ctrl+wheel over the roll) first.");
    }

    void timerCallback() override { refresh(); }

    ClipEditor& editor;
    juce::Label label;
    WordButton out, fit, in;
    bool bare = false;
};
