#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "IlanaLookAndFeel.h"

// Small vector icons for the header, drawn as paths so they stay crisp at
// every zoom level (the Jost font has no arrow or gear glyphs).
namespace IlanaIcons
{
enum class Icon
{
    Undo,
    Redo,
    History,
    Gear,
    Dice,
    ChevronLeft,
    ChevronRight,
    Star,
    StarOutline,
    More,
    Save,
    Scope,
    Keys
};

// The mockup's icons (lib.js ICON), as its SVG paths on a 14 px grid (15
// for the dice and the gear): strokes 1.6 px (the save arrow 1.8), round
// ends, scaled to the box they are drawn in.
inline juce::Path make (Icon icon, juce::Rectangle<float> r)
{
    juce::Path stroked, filled;
    auto grid = 14.0f;

    const auto stroke = [&stroked] (const juce::Path& outline, float width)
    {
        juce::Path p;
        juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath (p, outline);
        stroked.addPath (p);
    };
    const auto svg = [] (const char* d) { return juce::Drawable::parseSVGPath (d); };
    const auto circle = [] (float cx, float cy, float radius)
    {
        juce::Path p;
        p.addEllipse (cx - radius, cy - radius, radius * 2.0f, radius * 2.0f);
        return p;
    };

    switch (icon)
    {
        case Icon::Undo:
            stroke (svg ("M4 5H9a3.5 3.5 0 010 7H4M4 5l2.5-2.5M4 5l2.5 2.5"), 1.6f);
            break;

        case Icon::Redo:
            stroke (svg ("M10 5H5a3.5 3.5 0 000 7h5M10 5L7.5 2.5M10 5L7.5 7.5"), 1.6f);
            break;

        case Icon::History:
            stroke (circle (7.0f, 7.0f, 5.5f), 1.6f);
            stroke (svg ("M7 4v3.4l2.2 1.3"), 1.6f);
            break;

        case Icon::Gear:
            grid = 15.0f;
            stroke (circle (7.5f, 7.5f, 2.2f), 1.6f);
            stroke (svg ("M7.5 1v2M7.5 12v2M1 7.5h2M12 7.5h2M3 3l1.4 1.4M10.6 10.6L12 12M3 12l1.4-1.4M10.6 4.4L12 3"), 1.6f);
            break;

        case Icon::Dice:
        {
            grid = 15.0f;
            juce::Path box;
            box.addRoundedRectangle (1.5f, 1.5f, 12.0f, 12.0f, 3.0f);
            stroke (box, 1.6f);
            for (const auto pip : { juce::Point<float> (5.0f, 5.0f), juce::Point<float> (10.0f, 10.0f), juce::Point<float> (7.5f, 7.5f) })
                filled.addPath (circle (pip.x, pip.y, 1.1f));
            break;
        }

        case Icon::ChevronLeft:
            stroke (svg ("M8.8 3L4.8 7l4 4"), 1.6f);
            break;

        case Icon::ChevronRight:
            stroke (svg ("M5.2 3l4 4-4 4"), 1.6f);
            break;

        case Icon::Star:
            filled = svg ("M7 1l1.8 3.9 4.2.5-3.1 2.9.8 4.2L7 10.4 3.3 12.5l.8-4.2L1 5.4l4.2-.5z");
            break;

        case Icon::StarOutline:
            stroke (svg ("M7 1.4l1.7 3.7 3.9.5-2.9 2.7.8 3.9L7 10.2 3.5 12.2l.8-3.9L1.4 5.6l3.9-.5z"), 1.4f);
            break;

        case Icon::More:
            for (const auto x : { 2.5f, 7.0f, 11.5f })
                filled.addPath (circle (x, 7.0f, 1.3f));
            break;

        case Icon::Save:
            stroke (svg ("M7 1v8M3.5 6L7 9.5 10.5 6M1.5 12.5h11"), 1.8f);
            break;

        case Icon::Scope:
            stroke (svg ("M0.8 7h2.4l2 -4.5 3.2 9 2 -4.5h2.8"), 1.6f);
            break;

        case Icon::Keys:
        {
            juce::Path box;
            box.addRoundedRectangle (1.0f, 2.5f, 12.0f, 9.0f, 1.8f);
            stroke (box, 1.5f);
            stroke (svg ("M5 3v4.2M9 3v4.2"), 2.0f);
            break;
        }
    }

    stroked.addPath (filled);
    const auto side = juce::jmin (r.getWidth(), r.getHeight());
    const auto scale = side / grid;
    stroked.applyTransform (juce::AffineTransform::scale (scale).translated (r.getCentreX() - side * 0.5f, r.getCentreY() - side * 0.5f));
    return stroked;
}
} // namespace IlanaIcons

// A header key with an icon (and optional short text) instead of a word.
class IconButton : public juce::Button
{
public:
    IconButton (const juce::String& name, IlanaIcons::Icon iconIn, const juce::String& tooltip)
        : juce::Button (name), icon (iconIn)
    {
        setTooltip (tooltip);
    }

    void setText (const juce::String& newText)
    {
        text = newText;
        repaint();
    }

    // SAVE: a filled neutral key with just its word (the header holds no accent but the shown tab's, 2026-12-23).
    void setPlainKey (bool shouldBePlain)
    {
        plainKey = shouldBePlain;
        repaint();
    }

    // No key background: the button sits inside another display (the
    // preset display's prev / next segments).
    void setFlat (bool shouldBeFlat)
    {
        flat = shouldBeFlat;
        repaint();
    }

    void setIcon (IlanaIcons::Icon newIcon)
    {
        icon = newIcon;
        repaint();
    }

    void setIconColour (std::optional<juce::Colour> colour)
    {
        iconColour = colour;
        repaint();
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        using namespace IlanaTheme;

        const auto on = getToggleState();
        const auto enabled = isEnabled();
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

        // A disabled key fades as a whole, as the sheet's redo (.ib at 45 %).
        const auto fade = enabled ? 1.0f : 0.45f;
        // Lit and hovered fade in and out (the shared animator), the icon's
        // colour and the solid and flat keys' hover with them.
        const auto lit = IlanaTheme::fade (*this, 0, on ? 1.0f : 0.0f);
        const auto over = IlanaTheme::fade (*this, 1, isDown ? 0.8f : isHighlighted ? 0.5f : 0.0f, FadeRate::hover);
        const auto hovered = IlanaTheme::fade (*this, 5, isHighlighted && ! isDown ? 1.0f : 0.0f, FadeRate::hover);

        if (plainKey)
        {
            g.setColour (Ui::track.interpolatedWith (Ui::hover.brighter (0.15f), over).withMultipliedAlpha (fade));
            g.fillRoundedRectangle (bounds, 8.0f);
        }
        else if (! flat)
        {
            // The sheet's header key (.ib): 30 px, ink 2, a hairline, 8 px
            // corners; lit (.ib.on) the accent at 15 % with a half-accent rim.
            auto fill = Ui::panel.interpolatedWith (accent(), 0.15f * lit);
            fill = fill.interpolatedWith (Ui::hover, over);
            g.setColour (fill.withMultipliedAlpha (fade));
            g.fillRoundedRectangle (bounds, 8.0f);
            g.setColour (Ui::line.interpolatedWith (Ui::text3, 0.8f * over).interpolatedWith (accent().withAlpha (0.5f), lit).withMultipliedAlpha (fade));
            g.drawRoundedRectangle (bounds.reduced (0.5f), 7.5f, 1.0f);
        }
        else if (over > 0.01f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.1f * over));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 6.0f);
        }

        auto colour = iconColour.value_or (plainKey ? Ui::text : Ui::text2.interpolatedWith (IlanaTheme::accentText(), lit));

        if (! enabled)
            colour = colour.withMultipliedAlpha (fade);
        else
            colour = colour.interpolatedWith (Ui::text, 0.7f * hovered);

        g.setColour (colour);

        if (text.isNotEmpty())
        {
            g.setFont (font (15.3f, true));
            drawFitted (g, text, getLocalBounds(), juce::Justification::centred, 1);
        }
        else
        {
            // The sheet's 14 px icon (15 for the dice and gear) in a 30 px key;
            // the flat prev / next arrows take 14 in their 28 px segments.
            const auto side = juce::jmin (bounds.getWidth(), bounds.getHeight(), (icon == IlanaIcons::Icon::Dice || icon == IlanaIcons::Icon::Gear) ? 15.5f : 14.5f);
            g.fillPath (IlanaIcons::make (icon, bounds.withSizeKeepingCentre (side, side)));
        }
        paintKeyboardFocus (g, *this, 6.0f, accent());
    }

private:
    IlanaIcons::Icon icon;
    juce::String text;
    bool plainKey = false, flat = false;
    std::optional<juce::Colour> iconColour;
};

// A small ghost button (clear fill,
// a thin rim, 6 px corners); lit with the accent while it is switched on.
class GhostButton : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        // Lit and hovered fade in and out (the shared animator), as the header keys' do.
        const auto lit = IlanaTheme::fade (*this, 0, getToggleState() ? 1.0f : 0.0f);
        const auto over = IlanaTheme::fade (*this, 1, isDown ? 0.8f : isHighlighted ? 0.5f : 0.0f, IlanaTheme::FadeRate::hover);

        g.setColour (IlanaTheme::accent().withAlpha (0.16f * lit));
        g.fillRoundedRectangle (bounds, 6.0f);

        if (over > 0.01f)
        {
            g.setColour (juce::Colours::white.withAlpha (0.1f * over * (1.0f - lit)));
            g.fillRoundedRectangle (bounds, 6.0f);
        }

        g.setColour (IlanaTheme::Ui::line.brighter (0.6f * over).interpolatedWith (IlanaTheme::accent().withAlpha (0.8f), lit));
        g.drawRoundedRectangle (bounds, 6.0f, 1.0f);
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (IlanaTheme::font (IlanaTheme::TextSize::minInteractive, true).withKerningFactor (0.04f));
        g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred);
        IlanaTheme::paintKeyboardFocus (g, *this, 4.0f);
    }

    // The width its text needs.
    int getIdealWidth() const
    {
        return juce::GlyphArrangement::getStringWidthInt (juce::Font (IlanaTheme::font (IlanaTheme::TextSize::minInteractive, true).withKerningFactor (0.04f)), getButtonText()) + 20;
    }
};

// The preset name as the centrepiece of the header: an inset display with
// the category above the name. Clicking it opens the browser.
class PresetDisplay : public juce::Component,
                      public juce::SettableTooltipClient,
                      private IlanaAnim::FrameTimer
{
public:
    PresetDisplay() { setTooltip (tipFor ({})); }

    std::function<void()> onClick;

    void setPreset (const juce::String& newName, const juce::String& newCategory, bool favourite, bool modified)
    {
        if (newName == name && newCategory == category && favourite == isFavourite && modified == isModified)
            return;

        // A new name decodes in: the letters run through glyphs for 200 ms
        // and settle left to right (not the first name, and not with Motion: Less).
        if (newName != name && IlanaAnim::fullMotion() && IlanaAnim::showing (*this))
        {
            decode.start (200.0f);
            startTimerHz (60);
        }

        name = newName;
        setTooltip (tipFor (newName)); // a long name is cut in the display, so the tip carries all of it
        category = newCategory;
        isFavourite = favourite;
        isModified = modified;
        repaint();
    }

    // A word in place of the category for a moment ("SAVED").
    void showNotice (const juce::String& text)
    {
        notice = text;
        repaint();
        const auto shown = ++noticeCount;
        juce::Timer::callAfterDelay (1800, [safeThis = juce::Component::SafePointer<PresetDisplay> (this), shown]
        {
            if (safeThis != nullptr && safeThis->noticeCount == shown)
            {
                safeThis->notice.clear();
                safeThis->repaint();
            }
        });
    }

    // The tuning's name while a scale (or MTS-ESP) retunes the notes, shown
    // after the category ("BASS · 19-TET"); empty in 12-TET. A click on it
    // opens the tuning menu, its tooltip says what it is.
    std::function<void()> onTuningClick;

    void setTuning (const juce::String& newTuning, const juce::String& newTip)
    {
        if (newTuning == tuning && newTip == tuningTip)
            return;
        tuning = newTuning;
        tuningTip = newTip;
        repaint();
    }

    juce::String getTuning() const { return tuning; }

    juce::String getTooltip() override
    {
        if (tuning.isNotEmpty() && ! tuningBounds.isEmpty() && tuningBounds.contains (getMouseXYRelative()))
            return tuningTip;
        return juce::SettableTooltipClient::getTooltip() + (isModified ? "  The dot: edited since it was loaded." : "");
    }

    juce::String getNotice() const { return notice; }
    bool isShowingModified() const { return isModified; }

    void setFlash (float amount)
    {
        if (std::abs (amount - flash) > 0.005f)
        {
            flash = amount;
            repaint();
        }
    }

    // The two 28 px segments at the ends hold the prev / next buttons, with
    // the star before the right one (the editor lays them over this display).
    static constexpr int arrowWidth = 28, starWidth = 22;

private:
    void timerCallback() override
    {
        repaint();
        if (! decode.running())
            stopTimer();
    }

    IlanaAnim::Tween decode;

public:

    // One line (2026-12-23): the name, a dot in the accent while it has unsaved edits, then its category (or, for a
    // moment, a notice) and the tuning in the hint colour as far as they fit; the star and the arrows are the editor's.
    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (hover ? IlanaTheme::Ui::raised.brighter (0.06f) : IlanaTheme::Ui::raised.interpolatedWith (IlanaTheme::Ui::panel, 0.5f));
        g.fillRoundedRectangle (bounds, 8.0f);

        // A preset load flashes the field with a glow that fades out.
        if (flash > 0.01f)
        {
            g.setColour (IlanaTheme::accent().withAlpha (0.16f * flash));
            g.fillRoundedRectangle (bounds, 8.0f);
            g.setColour (IlanaTheme::accent().withAlpha (0.7f * flash));
            g.drawRoundedRectangle (bounds.reduced (0.5f), 7.5f, 1.2f);
        }

        auto row = getLocalBounds().withTrimmedLeft (arrowWidth + IlanaTheme::Space::s2).withTrimmedRight (arrowWidth + starWidth);
        const auto nameFont = juce::Font (IlanaTheme::font (nameSize, true));
        const auto nameText = decoding() ? decodedName() : (name.isNotEmpty() ? name : juce::String ("Init"));
        const auto editedRoom = isModified ? 11 : 0;
        const auto nameWidth = juce::jmin (row.getWidth() - editedRoom, juce::GlyphArrangement::getStringWidthInt (nameFont, nameText) + 2);
        g.setColour (IlanaTheme::Ui::text);
        g.setFont (nameFont);
        g.drawText (nameText, row.removeFromLeft (nameWidth), juce::Justification::centredLeft, true);

        if (isModified)
        {
            const auto dot = row.removeFromLeft (editedRoom).toFloat();
            g.setColour (IlanaTheme::accent());
            g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ dot.getCentreX(), dot.getCentreY() + 1.0f }));
        }

        row.removeFromLeft (IlanaTheme::Space::s8);
        const auto smallFont = juce::Font (IlanaTheme::font (14.0f));
        g.setFont (smallFont);
        tuningBounds = {};
        const auto widthOf = [&smallFont] (const juce::String& text) { return juce::GlyphArrangement::getStringWidthInt (smallFont, text) + 2; };

        // (The tuning first: it changes every note, the category only files the preset.)
        if (tuning.isNotEmpty() && notice.isEmpty() && row.getWidth() > 24)
        {
            tuningBounds = row.removeFromLeft (juce::jmin (row.getWidth(), widthOf (tuning)));
            g.setColour (tuningHover ? IlanaTheme::Ui::text : IlanaTheme::accentText());
            IlanaTheme::drawFitted (g, tuning, tuningBounds, juce::Justification::centredLeft, 1, IlanaTheme::TextSize::tiny);
            row.removeFromLeft (IlanaTheme::Space::s8);
        }

        const auto file = notice.isNotEmpty() ? notice : category.equalsIgnoreCase ("Init") ? juce::String() : category;
        const auto lead = file.upToFirstOccurrenceOf ("  ", false, false); // ("KEYS" of "KEYS  ·  DX7 ROM1A" when that is too long)
        for (const auto& text : { file, lead })
            if (text.isNotEmpty() && widthOf (text) <= row.getWidth())
            {
                g.setColour (notice.isNotEmpty() ? IlanaTheme::accentText() : IlanaTheme::Ui::text3);
                g.drawText (text, row, juce::Justification::centredLeft, false);
                break;
            }
    }

    // The name as it shows part way through the decode: settled letters,
    // then glyphs that change about every 30 ms. Spaces stay put.
    juce::String decodedName() const
    {
        static const juce::String glyphs ("#$%&@/\\*+=<>?!0123456789");
        const auto full = name.isNotEmpty() ? name : juce::String ("Init");
        const auto progress = decode.linear();
        const auto length = full.length();
        const auto step = (int) (juce::Time::getMillisecondCounterHiRes() * IlanaAnim::motionClockRate() / 30.0);
        juce::String shown;

        for (int i = 0; i < length; ++i)
        {
            const auto c = full[i];
            // Letter i settles at 30 % + 70 % of the way along by its place.
            const auto settles = 0.3f + 0.7f * (float) (i + 1) / (float) length;

            if (c == ' ' || progress >= settles)
                shown << juce::String::charToString (c);
            else
                shown << juce::String::charToString (glyphs[(int) (scramble ((juce::uint32) i, (juce::uint32) step) % (juce::uint32) glyphs.length())]);
        }

        return shown;
    }

    bool decoding() const { return decode.running(); }

    // A cheap integer hash, so the glyphs jump about instead of counting.
    static juce::uint32 scramble (juce::uint32 a, juce::uint32 b)
    {
        auto h = a * 0x9e3779b1u ^ (b + 0x7f4a7c15u) * 0x85ebca6bu;
        h ^= h >> 15;
        h *= 0x2c1b3c6du;
        h ^= h >> 12;
        return h;
    }

    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; tuningHover = false; repaint(); }

    void mouseMove (const juce::MouseEvent& event) override
    {
        const auto over = tuning.isNotEmpty() && tuningBounds.contains (event.getPosition());
        if (over != tuningHover)
        {
            tuningHover = over;
            setMouseCursor (over ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    // The wheel over the name steps through the presets (UI review 31, item
    // 25: the one place the wheel does neither scroll a page nor need Ctrl
    // for a knob). Down is the next preset. A trackpad's small steps add up
    // to one notch, and a fling steps at most one preset per 150 ms; the
    // editor's step asks first over an edited patch, as the arrows do.
    std::function<void (int delta)> onWheelStep;

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        if (onWheelStep == nullptr)
            return;

        const auto now = juce::Time::getMillisecondCounter();
        if (now - lastWheel > 400)
            wheelSum = 0.0f;
        lastWheel = now;
        wheelSum += wheel.isReversed ? -wheel.deltaY : wheel.deltaY;

        // (A mouse's notch is one step whatever its size; a trackpad's glide adds up.)
        if (wheelSum == 0.0f || (wheel.isSmooth && std::abs (wheelSum) < 0.15f) || now - lastWheelStep < 150)
            return;

        const auto delta = wheelSum > 0.0f ? -1 : 1;
        wheelSum = 0.0f;
        lastWheelStep = now;
        onWheelStep (delta);
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (! event.mouseWasClicked())
            return;
        if (tuning.isNotEmpty() && tuningBounds.contains (event.getPosition()) && onTuningClick != nullptr)
            onTuningClick();
        else if (onClick != nullptr)
            onClick();
    }

private:
    static juce::String tipFor (const juce::String& presetName)
    {
        return (presetName.isNotEmpty() ? presetName : juce::String ("Preset"))
               + "\nClick to browse presets (Ctrl+F). Use the arrows or the mouse wheel to step through them.";
    }

    static constexpr float nameSize = 19.7f;
    juce::String name, category;
    bool isFavourite = false;
    bool isModified = false;
    juce::String notice;
    int noticeCount = 0;
    bool hover = false;
    float flash = 0.0f;
    float wheelSum = 0.0f;
    juce::String tuning, tuningTip;
    juce::Rectangle<int> tuningBounds; // (where paint put it, for the click and the tip)
    bool tuningHover = false;
    juce::uint32 lastWheel = 0, lastWheelStep = 0;
};

// The header's compare switch (A/B stays in the header, a settled
// decision), drawn compact as "A | B" with the version playing lit. The
// button's text is the side shown ("A" or "B"); a click flips it.
class ABButton : public juce::TextButton
{
public:
    ABButton() : juce::TextButton ("A") {}

    // Right-click: the copy menu (UI review 31, item 24), not a flip.
    std::function<void()> onMenu;

    void mouseDown (const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu())
        {
            if (onMenu != nullptr)
                onMenu();
            return;
        }
        juce::TextButton::mouseDown (event);
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (! event.mods.isPopupMenu())
            juce::TextButton::mouseUp (event);
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        // The side playing on a lit tile, the other a quiet letter.
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        const auto radius = 6.0f;
        const auto onB = getButtonText() == "B";
        auto left = bounds;
        const auto right = left.removeFromRight (bounds.getWidth() * 0.5f);
        // The lit side slides across (the segmented switches' tile does the
        // same) and the letters' colours follow it; the hover fades.
        const auto side = IlanaTheme::fade (*this, 0, onB ? 1.0f : 0.0f);
        const auto over = IlanaTheme::fade (*this, 1, isDown ? 0.8f : isHighlighted ? 0.5f : 0.0f, IlanaTheme::FadeRate::hover);

        {
            juce::Graphics::ScopedSaveState state (g);
            juce::Path clip;
            clip.addRoundedRectangle (bounds, radius);
            g.reduceClipRegion (clip);
            g.setColour (IlanaTheme::Ui::raised);
            g.fillRect (bounds);

            if (over > 0.01f)
            {
                g.setColour (juce::Colours::white.withAlpha (0.08f * over));
                g.fillRect (onB ? left : right);
            }

            g.setColour (IlanaTheme::Ui::hover);
            g.fillRect (left.withX (left.getX() + side * left.getWidth()));
        }

        g.setFont (IlanaTheme::font (15.0f, true));
        const auto bright = IlanaTheme::Ui::text;
        const auto idle = IlanaTheme::Ui::text3.interpolatedWith (IlanaTheme::Ui::text, over);
        g.setColour (idle.interpolatedWith (bright, 1.0f - side));
        g.drawText ("A", left.toNearestInt(), juce::Justification::centred);
        g.setColour (idle.interpolatedWith (bright, side));
        g.drawText ("B", right.toNearestInt(), juce::Justification::centred);
    }
};

