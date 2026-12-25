#pragma once

// K3: the Modal Engine card's pictures (the approved mock, 2026-12-04):
//   ModalModesView   the modes as bars on a log Hz axis, 50 Hz to 10 kHz: the
//                    MODES picture (the string's modes in the oscillator's
//                    colour, the body's warm) and, big, the EDIT row's editor
//                    (drag a bar: pitch across, level up and down; drag its
//                    tail: ring time; double-click: add or delete a mode).
//                    K4: with onSoundDropped set, a sound file dropped on it
//                    makes a body of the modes ringing in it.
//   ModalForceView   an exciter's force over time.
//   ModalCountBar    the STRING section's MODES count and its bar.
//   ModalLegend      the MODES picture's key, top right.
// Sizes are the mock's, in its logical px (its text at Manrope's height, 1.37
// times the mock's CSS size, held to the 10 unit floor by IlanaTheme::font).

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <optional>
#include <vector>

#include "../dsp/ModalEngineParts.h"
#include "../processor/ModalFromSound.h"
#include "IlanaLookAndFeel.h"

namespace ModalViews
{
inline const juce::Colour bodyColour { 0xffff8a63 };  // the body's modes (the mock's warm orange)
inline const juce::Colour ghostColour { 0xff8fd4ff }; // the other body's outlines on the editor
inline constexpr double lowHz = 40.0, highHz = 10000.0;
inline constexpr float valueText = 10.4f, noteText = 10.0f; // the mock's .val 7.6 px and .note 6.8 px

// The axis: 8 px in from each side, log Hz from lowHz to highHz.
inline float xOf (double hz, juce::Rectangle<float> area)
{
    const auto inner = area.reduced ((float) IlanaTheme::Space::s8, 0.0f);
    return inner.getX() + (float) (std::log (juce::jmax (1.0, hz) / lowHz) / std::log (highHz / lowHz)) * inner.getWidth();
}

inline double hzAt (float x, juce::Rectangle<float> area)
{
    const auto inner = area.reduced ((float) IlanaTheme::Space::s8, 0.0f);
    return lowHz * std::pow (highHz / lowHz, (double) ((x - inner.getX()) / juce::jmax (1.0f, inner.getWidth())));
}

inline juce::String hzText (double hz)
{
    if (hz >= 10000.0)
        return juce::String (juce::roundToInt (hz / 1000.0)) + "k";
    return hz >= 1000.0 ? juce::String (hz / 1000.0, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + "k" : juce::String (juce::roundToInt (hz));
}
inline juce::String ringText (float seconds) { return juce::String (seconds, seconds < 1.0f ? 2 : 1) + " s"; }
} // namespace ModalViews

class ModalModesView : public juce::Component,
                       public juce::SettableTooltipClient,
                       public juce::FileDragAndDropTarget
{
public:
    // K4: a sound file dropped here (null: drops pass by).
    std::function<void (const juce::File&)> onSoundDropped;

    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        return onSoundDropped != nullptr && files.size() == 1 && ModalFromSound::isSoundFile (juce::File (files[0]));
    }
    void fileDragEnter (const juce::StringArray&, int, int) override { setDropping (true); }
    void fileDragExit (const juce::StringArray&) override { setDropping (false); }
    void filesDropped (const juce::StringArray& files, int, int) override
    {
        setDropping (false);
        if (onSoundDropped != nullptr && ! files.isEmpty())
            onSoundDropped (juce::File (files[0]));
    }
    bool isDropping() const { return dropping; }

    // One set of bars: the modes in Hz; ghost draws dashed outlines (the other body).
    struct Layer
    {
        std::vector<ModalMode> modes;
        juce::Colour colour;
        bool ghost = false;
    };

    // The editor's callbacks (the page turns them into edits of the part: modes in Hz).
    std::function<void()> onGestureStart, onGestureEnd;
    std::function<void (int index, ModalMode mode)> onMove;
    std::function<void (ModalMode mode)> onAdd;
    std::function<void (int index)> onDelete;
    // The readout box's words for a mode ("MODE 17 · 804 Hz · -11.1 dB · 0.42 s").
    std::function<juce::String (int index, const ModalMode& mode)> describe;

    // Big: the EDIT row's editor (wide bars with tails, the hint, the readout, the level trend).
    void setBig (bool shouldBeBig) { big = shouldBeBig; repaint(); }
    void setHint (const juce::String& text) { hint = text; repaint(); }
    // The layers bottom to top; `editable` is the one the mouse edits (-1: none).
    void setLayers (std::vector<Layer> newLayers, int editableLayer = -1)
    {
        layers = std::move (newLayers);
        editable = editableLayer;
        if (const auto* edited = editedLayer(); edited != nullptr && selected >= (int) edited->modes.size())
            selected = -1;
        if (selected < 0)
            selected = loudest();
        repaint();
    }
    int getSelected() const { return selected; }
    void setSelected (int index) { selected = index; repaint(); }
    bool isDragging() const { return drag != Drag::none; }

    // Where things are, for the page and the UI test.
    juce::Rectangle<float> plotArea() const { return getLocalBounds().toFloat(); }
    float baseY() const { return (float) getHeight() - 12.0f; }
    float barTop (const ModalMode& mode) const
    {
        // (The mock's: 0 dB 10 px under the top (the editor's 26, under its hint), -52 dB on the base line; a louder
        // mode stops 2 px under the top.)
        const auto h = juce::jmax (2.0f, (1.0f + mode.db / 52.0f) * (baseY() - zeroDbY()));
        return juce::jmax (2.0f, baseY() - h);
    }
    float zeroDbY() const { return big ? 26.0f : 10.0f; }
    float dbAt (float y) const { return juce::jlimit (-80.0f, 24.0f, ((baseY() - y) / juce::jmax (1.0f, baseY() - zeroDbY()) - 1.0f) * 52.0f); }
    float barX (const ModalMode& mode) const { return ModalViews::xOf (mode.freq, plotArea()); }
    // A tail's run across, from the ring time: 5 px plus 8 per doubling of (1 + 2 x seconds).
    static float tailLength (float ring) { return 5.0f + 8.0f * std::log2 (1.0f + 2.0f * juce::jmax (0.0f, ring)); }
    static float ringFor (float length) { return juce::jlimit (0.005f, 60.0f, (std::exp2 ((juce::jmax (5.0f, length) - 5.0f) / 8.0f) - 1.0f) * 0.5f); }
    juce::Point<float> tailEnd (const ModalMode& mode) const { return { barX (mode) + barWidth() * 0.5f + tailLength (mode.ring), baseY() }; }

    void paint (juce::Graphics& g) override
    {
        const auto area = plotArea();
        IlanaTheme::paintWell (g, *this, area, 4.0f);
        const auto base = baseY();
        g.setFont (IlanaTheme::font (ModalViews::noteText));
        for (const auto hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            const auto x = ModalViews::xOf (hz, area);
            g.setColour (juce::Colour (0xff1b1e25));
            g.drawVerticalLine (juce::roundToInt (x), 6.0f, base);
            g.setColour (IlanaTheme::Ui::text3);
            g.drawText (ModalViews::hzText (hz), juce::Rectangle<float> (x - 18.0f, base + 1.0f, 36.0f, (float) getHeight() - base - 1.0f).toNearestInt(),
                        juce::Justification::centred, false);
        }
        g.setColour (IlanaTheme::Ui::line);
        g.drawHorizontalLine (juce::roundToInt (base), 8.0f, area.getRight() - 8.0f);

        {
            const juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (area.withTrimmedLeft ((float) IlanaTheme::Space::s8).withTrimmedRight ((float) IlanaTheme::Space::s8).withBottom (base + 1.0f).toNearestInt());
            for (int l = 0; l < (int) layers.size(); ++l)
                paintLayer (g, layers[(size_t) l], l == editable);
            if (big)
                paintTrend (g);
        }

        if (dropping)
        {
            g.setColour (ModalViews::bodyColour.withAlpha (0.14f));
            g.fillRoundedRectangle (area.reduced (1.0f), 4.0f); // off-grid (inside the well's hairline)
            g.setColour (ModalViews::bodyColour);
            g.drawRoundedRectangle (area.reduced (1.0f), 4.0f, 2.0f); // off-grid (the drop outline, inside the hairline)
            g.setFont (IlanaTheme::font (ModalViews::valueText));
            IlanaTheme::drawFitted (g, "DROP: A BODY FROM THIS SOUND'S MODES", area.toNearestInt().reduced (IlanaTheme::Space::s8, 0), juce::Justification::centred, 1);
        }

        if (big)
        {
            g.setColour (IlanaTheme::Ui::text3);
            g.setFont (IlanaTheme::font (ModalViews::noteText));
            IlanaTheme::drawFitted (g, hint, juce::Rectangle<int> (9, 3, getWidth() - 18, 14), juce::Justification::centredLeft, 1);
            if (const auto* edited = editedLayer(); edited != nullptr && juce::isPositiveAndBelow (selected, (int) edited->modes.size()) && describe != nullptr)
            {
                const auto words = describe (selected, edited->modes[(size_t) selected]);
                const auto font = IlanaTheme::font (ModalViews::valueText);
                const auto w = (float) juce::GlyphArrangement::getStringWidthInt (font, words) + 14.0f;
                const juce::Rectangle<float> box (9.0f, 22.0f, w, 17.0f);
                g.setColour (IlanaTheme::Ui::raised);
                g.fillRoundedRectangle (box, 4.0f);
                g.setColour (IlanaTheme::Ui::line);
                g.drawRoundedRectangle (box.reduced (0.5f), 3.5f, 1.0f); // off-grid (the hairline's half pixel)
                g.setColour (IlanaTheme::Ui::text);
                g.setFont (font);
                g.drawText (words, box.toNearestInt(), juce::Justification::centred, false);
            }
        }
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        drag = Drag::none;
        const auto* edited = editedLayer();
        if (edited == nullptr || event.mods.isPopupMenu())
            return;
        const auto [index, onTail] = hit (event.position);
        if (index < 0)
            return;
        selected = index;
        drag = onTail ? Drag::tail : Drag::bar;
        dragStart = edited->modes[(size_t) index];
        dragFrom = event.position;
        if (onGestureStart != nullptr)
            onGestureStart();
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        const auto* edited = editedLayer();
        if (drag == Drag::none || edited == nullptr || ! juce::isPositiveAndBelow (selected, (int) edited->modes.size()) || onMove == nullptr)
            return;
        auto mode = dragStart;
        const auto fine = event.mods.isShiftDown() ? 0.2f : 1.0f;
        if (drag == Drag::bar)
        {
            const auto area = plotArea();
            const auto x = barX (dragStart) + (event.position.x - dragFrom.x) * fine;
            mode.freq = (float) juce::jlimit (20.0, 20000.0, ModalViews::hzAt (x, area));
            mode.db = juce::jlimit (-80.0f, 24.0f, dragStart.db + (dbAt (event.position.y) - dbAt (dragFrom.y)) * fine);
        }
        else
        {
            const auto length = tailLength (dragStart.ring) + (event.position.x - dragFrom.x) * fine;
            mode.ring = ringFor (length);
        }
        onMove (selected, mode);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (drag != Drag::none && onGestureEnd != nullptr)
            onGestureEnd();
        drag = Drag::none;
    }

    void mouseDoubleClick (const juce::MouseEvent& event) override
    {
        const auto* edited = editedLayer();
        if (edited == nullptr)
            return;
        if (const auto [index, onTail] = hit (event.position); index >= 0)
        {
            juce::ignoreUnused (onTail);
            if (onDelete != nullptr && edited->modes.size() > 1)
            {
                selected = -1;
                onDelete (index);
            }
            return;
        }
        if (onAdd != nullptr && edited->modes.size() < (size_t) ModalPart::maxModes && event.position.y < baseY())
        {
            ModalMode mode;
            mode.freq = (float) juce::jlimit (20.0, 20000.0, ModalViews::hzAt (event.position.x, plotArea()));
            mode.db = dbAt (event.position.y);
            mode.ring = 1.0f;
            // (The ring time of its nearest neighbour.)
            auto nearest = 1.0e9;
            for (const auto& other : edited->modes)
                if (const auto d = std::abs (std::log ((double) other.freq / (double) mode.freq)); d < nearest)
                {
                    nearest = d;
                    mode.ring = other.ring;
                }
            onAdd (mode);
        }
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        if (editedLayer() == nullptr)
            return;
        const auto [index, onTail] = hit (event.position);
        setMouseCursor (index < 0 ? juce::MouseCursor::NormalCursor : onTail ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor);
    }

    // The bar (or its tail) under a point: (index, on the tail), or (-1, false).
    std::pair<int, bool> hit (juce::Point<float> point) const
    {
        const auto* edited = editedLayer();
        if (edited == nullptr)
            return { -1, false };
        auto best = -1;
        auto bestDistance = 1.0e9f;
        auto bestTail = false;
        const auto base = baseY();
        for (int i = 0; i < (int) edited->modes.size(); ++i)
        {
            const auto& mode = edited->modes[(size_t) i];
            const auto x = barX (mode);
            const auto top = barTop (mode);
            if (point.y >= top - 5.0f && point.y <= base + 2.0f)
            {
                const auto d = std::abs (point.x - x);
                if (d <= juce::jmax (4.0f, barWidth()) && d < bestDistance)
                {
                    best = i;
                    bestDistance = d;
                    bestTail = false;
                }
            }
            // (The tail: a line from the bar's top to its end on the base line.)
            const juce::Line<float> tail ({ x + barWidth() * 0.5f, top }, tailEnd (mode));
            juce::Point<float> onLine;
            const auto d = tail.getDistanceFromPoint (point, onLine);
            if (d <= 3.5f && std::abs (point.x - x) > barWidth() * 0.5f + 1.0f && d < bestDistance)
            {
                best = i;
                bestDistance = d;
                bestTail = true;
            }
        }
        return { best, bestTail };
    }

    float barWidth() const { return big ? 3.2f : 2.4f; }

private:
    enum class Drag { none, bar, tail };

    void setDropping (bool on)
    {
        if (dropping != on)
        {
            dropping = on;
            repaint();
        }
    }
    bool dropping = false;

    const Layer* editedLayer() const { return juce::isPositiveAndBelow (editable, (int) layers.size()) ? &layers[(size_t) editable] : nullptr; }

    int loudest() const
    {
        const auto* edited = editedLayer();
        if (edited == nullptr || edited->modes.empty())
            return -1;
        auto best = 0;
        for (int i = 1; i < (int) edited->modes.size(); ++i)
            if (edited->modes[(size_t) i].db > edited->modes[(size_t) best].db)
                best = i;
        return best;
    }

    void paintLayer (juce::Graphics& g, const Layer& layer, bool isEdited) const
    {
        const auto base = baseY();
        // (The small picture's string bars are thinner than its body's: the mock's 1.6 and 2.4.)
        const auto width = big ? 3.2f : (layer.colour == ModalViews::bodyColour ? 2.4f : 1.6f);
        const auto alpha = big ? 1.0f : 0.9f;
        for (int i = 0; i < (int) layer.modes.size(); ++i)
        {
            const auto& mode = layer.modes[(size_t) i];
            const auto x = barX (mode);
            const auto top = barTop (mode);
            const juce::Rectangle<float> bar (x - width * 0.5f, top, width, base - top);
            if (layer.ghost)
            {
                juce::Path outline, dashed;
                outline.addRectangle (bar);
                const float dashes[] { 2.0f, 1.5f };
                juce::PathStrokeType (0.8f).createDashedStroke (dashed, outline, dashes, 2);
                g.setColour (layer.colour);
                g.fillPath (dashed);
                continue;
            }
            if (big)
            {
                // The tail: the ring time, a line from the bar's top across to the base line.
                g.setColour (layer.colour.withAlpha (0.55f));
                g.drawLine ({ { x + width * 0.5f, top }, tailEnd (mode) }, 0.8f);
            }
            g.setColour (layer.colour.withAlpha (alpha));
            g.fillRoundedRectangle (bar, 0.6f);
            if (isEdited && big && i == selected)
            {
                const auto dot = juce::Rectangle<float> (7.2f, 7.2f).withCentre ({ x, top });
                g.setColour (IlanaTheme::Ui::panel);
                g.fillEllipse (dot);
                g.setColour (juce::Colours::white);
                g.drawEllipse (dot, 1.4f);
            }
        }
    }

    // The edited part's level trend (a dashed line: its modes' levels fitted by a straight line in log Hz).
    void paintTrend (juce::Graphics& g) const
    {
        const auto* edited = editedLayer();
        if (edited == nullptr || edited->modes.size() < 3)
            return;
        double n = 0.0, sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
        for (const auto& mode : edited->modes)
        {
            const auto x = std::log2 ((double) mode.freq / 1000.0);
            n += 1.0, sx += x, sy += (double) mode.db, sxx += x * x, sxy += x * (double) mode.db;
        }
        const auto det = n * sxx - sx * sx;
        if (std::abs (det) < 1.0e-9)
            return;
        const auto c1 = (n * sxy - sx * sy) / det, c0 = (sy - c1 * sx) / n;
        const auto area = plotArea();
        juce::Path curve;
        for (int step = 0; step <= 64; ++step)
        {
            const auto x = area.getX() + 8.0f + (area.getWidth() - 16.0f) * (float) step / 64.0f;
            const auto lx = std::log2 (ModalViews::hzAt (x, area) / 1000.0);
            ModalMode mode;
            mode.db = (float) (c0 + c1 * lx);
            const auto y = barTop (mode);
            if (step == 0)
                curve.startNewSubPath (x, y);
            else
                curve.lineTo (x, y);
        }
        juce::Path dashed;
        // (Under the hint's line: a steep trend ran through its words at the picture's left.)
        constexpr int underHint = 20; // (the hint's line is 3..17)
        g.reduceClipRegion (getLocalBounds().withTrimmedTop (underHint));
        const float dashes[] { 3.0f, 3.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, curve, dashes, 2);
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.fillPath (dashed);
    }

    std::vector<Layer> layers;
    int editable = -1, selected = -1;
    bool big = false;
    juce::String hint;
    Drag drag = Drag::none;
    ModalMode dragStart;
    juce::Point<float> dragFrom;
};

// An exciter's force over time: a strike's pulse (its contact and sharpness as the engine works them out
// from HAMMER and a velocity of 0.8, a mallet's bounce after three contacts), the pluck's release, the bow's
// and the breath's steady push with their noise. With a second exciter, both and their EXC MORPH mix.
class ModalForceView : public juce::Component,
                       public juce::SettableTooltipClient
{
public:
    struct Drive
    {
        ModalPart::Exciter type = ModalPart::Exciter::bow;
        std::array<float, ModalPart::exciterValues> values {};
    };

    void setDrives (Drive a, juce::Colour colourA, float hardnessIn, std::optional<Drive> b = std::nullopt, float mixIn = 0.0f)
    {
        driveA = a, colour = colourA, hardness = hardnessIn, driveB = b, mix = mixIn;
        repaint();
    }
    void setCompact (bool shouldBeCompact) { compact = shouldBeCompact; repaint(); }

    // The window shown: a strike's few milliseconds, a sustained exciter's first 300.
    double windowMs() const
    {
        const auto one = [this] (const Drive& d)
        {
            if (d.type == ModalPart::Exciter::hammer || d.type == ModalPart::Exciter::mallet)
                return juce::jmax (4.0, contactMs (d) * (d.type == ModalPart::Exciter::mallet && d.values[2] > 0.0f ? 5.0 : 2.5));
            return d.type == ModalPart::Exciter::pluck ? 8.0 : 300.0;
        };
        return driveB.has_value() ? juce::jmax (one (driveA), one (*driveB)) : one (driveA);
    }

    void paint (juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        IlanaTheme::paintWell (g, *this, area, 4.0f);
        const auto plot = area.reduced ((float) IlanaTheme::Space::s8, 0.0f).withTrimmedTop (compact ? 5.0f : 22.0f).withTrimmedBottom (compact ? 5.0f : 13.0f);
        const auto window = windowMs();
        if (! compact)
        {
            g.setColour (IlanaTheme::Ui::line);
            g.drawHorizontalLine (juce::roundToInt (plot.getBottom()), plot.getX(), plot.getRight());
            g.setFont (IlanaTheme::font (ModalViews::noteText));
            g.setColour (IlanaTheme::Ui::text3);
            for (int tick = 0; tick <= 4; ++tick)
            {
                const auto x = plot.getX() + plot.getWidth() * (float) tick / 4.0f;
                const auto ms = window * tick / 4.0;
                const auto cell = tick == 0 ? juce::Rectangle<float> (x, plot.getBottom() + 1.0f, 60.0f, 12.0f)
                                  : tick == 4 ? juce::Rectangle<float> (x - 60.0f, plot.getBottom() + 1.0f, 60.0f, 12.0f)
                                              : juce::Rectangle<float> (x - 30.0f, plot.getBottom() + 1.0f, 60.0f, 12.0f);
                g.drawText ((ms < 10.0 && tick > 0 ? juce::String (ms, 1) : juce::String (juce::roundToInt (ms))) + (tick == 4 ? " ms" : ""), cell.toNearestInt(),
                            tick == 0 ? juce::Justification::centredLeft : tick == 4 ? juce::Justification::centredRight : juce::Justification::centred, false);
            }
            IlanaTheme::drawFitted (g, "force over time" + juce::String (driveA.type == ModalPart::Exciter::pluck ? " (a pluck lets the string go: the finger's push, then nothing)" : ""),
                                    juce::Rectangle<int> (9, 3, getWidth() - 18, 14), juce::Justification::centredLeft, 1);
        }
        const auto peak = juce::jmax (0.05, juce::jmax (peakOf (driveA), driveB.has_value() ? peakOf (*driveB) : 0.0));
        const auto trace = [&] (const std::function<double (double)>& force, juce::Colour ink, float alpha, float stroke)
        {
            juce::Path path;
            for (int step = 0; step <= 200; ++step)
            {
                const auto t = window * step / 200.0;
                const auto x = plot.getX() + plot.getWidth() * (float) step / 200.0f;
                const auto y = plot.getBottom() - plot.getHeight() * (float) juce::jlimit (0.0, 1.0, force (t) / peak);
                if (step == 0)
                    path.startNewSubPath (x, y);
                else
                    path.lineTo (x, y);
            }
            g.setColour (ink.withAlpha (alpha));
            g.strokePath (path, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        };
        if (driveB.has_value())
        {
            trace ([this] (double t) { return forceAt (driveA, t); }, colour, 0.45f, 1.0f);
            trace ([this] (double t) { return forceAt (*driveB, t); }, ModalViews::bodyColour, 0.45f, 1.0f);
            trace ([this] (double t) { return (1.0 - mix) * forceAt (driveA, t) + mix * forceAt (*driveB, t); }, IlanaTheme::Ui::text, 1.0f, 1.4f);
        }
        else
            trace ([this] (double t) { return forceAt (driveA, t); }, colour, 1.0f, 1.6f);
    }

    // The force at t ms (relative: the part's FORCE scales it).
    double forceAt (const Drive& d, double t) const
    {
        const auto force = (double) d.values[ModalEngineParts::force];
        switch (d.type)
        {
            case ModalPart::Exciter::hammer:
            case ModalPart::Exciter::mallet:
            {
                const auto contact = contactMs (d);
                const auto sharp = (d.type == ModalPart::Exciter::mallet ? 2.0 : 1.0) + 2.0 * hardness + 1.5 * velocity;
                const auto pulse = [contact, sharp] (double at) { return at >= 0.0 && at < contact ? std::pow (std::sin (juce::MathConstants<double>::pi * at / contact), sharp) : 0.0; };
                auto value = pulse (t);
                if (d.type == ModalPart::Exciter::mallet && d.values[ModalEngineParts::bounce] > 0.0f)
                    value += (double) d.values[ModalEngineParts::bounce] * pulse (t - 3.0 * contact);
                return force * value;
            }
            case ModalPart::Exciter::pluck:
                return t < 2.0 ? force * t / 2.0 : 0.0;
            case ModalPart::Exciter::bow:
            case ModalPart::Exciter::breath:
            {
                const auto rise = d.type == ModalPart::Exciter::bow ? 40.0 : 80.0;
                const auto noise = (double) d.values[ModalEngineParts::noise] * (d.type == ModalPart::Exciter::bow ? 0.12 : 0.3);
                const auto wobble = std::sin (t * 1.7) * 0.5 + std::sin (t * 4.3 + 1.0) * 0.3 + std::sin (t * 11.1 + 2.0) * 0.2;
                return force * (1.0 - std::exp (-t / rise)) * (1.0 + noise * wobble);
            }
        }
        return 0.0;
    }

private:
    double contactMs (const Drive& d) const
    {
        return juce::jmax (0.05, (double) d.values[ModalEngineParts::contactMs] * (1.3 - 0.6 * velocity) * (1.6 - 1.2 * hardness));
    }

    double peakOf (const Drive& d) const
    {
        auto peak = 0.0;
        const auto window = windowMs();
        for (int step = 0; step <= 200; ++step)
            peak = juce::jmax (peak, forceAt (d, window * step / 200.0));
        return peak;
    }

    Drive driveA;
    std::optional<Drive> driveB;
    juce::Colour colour = IlanaTheme::Ui::text;
    float hardness = 0.5f, mix = 0.0f;
    static constexpr double velocity = 0.8;
    bool compact = false;
};

// The STRING section's foot: MODES, the count, a bar of the count out of 64.
class ModalCountBar : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    void setCount (int newCount, juce::Colour newColour)
    {
        if (newCount != count || newColour != colour)
        {
            count = newCount, colour = newColour;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const auto labelFont = IlanaTheme::font (10.0f, true).withKerningFactor (0.08f);
        const auto valueFont = IlanaTheme::font (ModalViews::valueText, false, true);
        auto area = getLocalBounds();
        g.setColour (IlanaTheme::Ui::text2);
        g.setFont (labelFont);
        const auto labelW = juce::GlyphArrangement::getStringWidthInt (labelFont, "MODES");
        g.drawText ("MODES", area.removeFromLeft (labelW), juce::Justification::centredLeft, false);
        area.removeFromLeft (IlanaTheme::Space::s6);
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (valueFont);
        const auto words = juce::String (count);
        const auto valueW = juce::GlyphArrangement::getStringWidthInt (valueFont, "64");
        g.drawText (words, area.removeFromLeft (valueW), juce::Justification::centredLeft, false);
        area.removeFromLeft (IlanaTheme::Space::s6);
        const auto bar = area.toFloat().withSizeKeepingCentre ((float) area.getWidth(), 5.0f);
        g.setColour (IlanaTheme::Ui::track);
        g.fillRoundedRectangle (bar, 2.5f);
        g.setColour (colour);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, (float) count / (float) ModalPart::maxModes)), 2.5f);
    }

private:
    int count = 0;
    juce::Colour colour = IlanaTheme::Ui::text;
};

// The MODES picture's key: a swatch and its words for each layer, at the right.
class ModalLegend : public juce::Component
{
public:
    void setEntries (std::vector<std::pair<juce::Colour, juce::String>> newEntries)
    {
        if (newEntries != entries)
        {
            entries = std::move (newEntries);
            repaint();
        }
    }

    int idealWidth() const
    {
        auto width = 0;
        for (const auto& [colour, words] : entries)
            width += 7 + 4 + juce::GlyphArrangement::getStringWidthInt (IlanaTheme::font (ModalViews::noteText), words) + 10;
        return juce::jmax (0, width - 10);
    }

    void paint (juce::Graphics& g) override
    {
        const auto font = IlanaTheme::font (ModalViews::noteText);
        g.setFont (font);
        auto x = (float) (getWidth() - idealWidth());
        const auto centre = (float) getHeight() * 0.5f;
        for (const auto& [colour, words] : entries)
        {
            g.setColour (colour);
            g.fillRoundedRectangle (juce::Rectangle<float> (x, centre - 3.5f, 7.0f, 7.0f), 1.0f);
            x += 11.0f;
            const auto w = (float) juce::GlyphArrangement::getStringWidthInt (font, words);
            g.setColour (IlanaTheme::Ui::text3);
            g.drawText (words, juce::Rectangle<float> (x, 0.0f, w + 2.0f, (float) getHeight()).toNearestInt(), juce::Justification::centredLeft, false);
            x += w + 10.0f;
        }
    }

private:
    std::vector<std::pair<juce::Colour, juce::String>> entries;
};
