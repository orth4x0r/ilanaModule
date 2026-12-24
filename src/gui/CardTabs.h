#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "IlanaLookAndFeel.h"

// A row of small pill tabs for a card header (F1 / F2, AMP / MOD ...), with an
// optional "open" button that jumps to the full page for that section.
class CardTabs : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    CardTabs (juce::StringArray namesIn, std::vector<juce::Colour> coloursIn, bool withOpenButton)
        : names (std::move (namesIn)), colours (std::move (coloursIn)), hasOpen (withOpenButton)
    {
        setRepaintsOnMouseActivity (true);
    }

    std::function<void (int)> onSelect;
    std::function<void()> onOpen;
    // Set for tabs that are engines with their own power (SEQ's PATTERN,
    // review 7, V7-11): each tab's state is drawn as a small switch inside
    // the pill, and a click on it calls this instead of selecting the tab.
    // One place for "on" (the switch) and one for "shown" (the fill).
    std::function<void (int)> onToggle;

    int getSelected() const { return selected; }
    const juce::StringArray& getNames() const { return names; }

    // Replaces the pills (a pool that grows and shrinks: PLAY's envelope
    // tabs); the selection is kept in range, without notifying.
    void setNames (juce::StringArray newNames, std::vector<juce::Colour> newColours)
    {
        if (newNames == names && newColours == colours)
            return;

        names = std::move (newNames);
        colours = std::move (newColours);
        selected = names.isEmpty() ? selected : juce::jlimit (0, names.size() - 1, selected);
        repaint();
    }

    void setSelected (int index, bool notify)
    {
        // With no pills (open button only) the index is just remembered.
        index = names.isEmpty() ? index : juce::jlimit (0, names.size() - 1, index);

        if (index == selected)
            return;

        selected = index;
        repaint();

        if (notify && onSelect != nullptr)
            onSelect (selected);
    }

    // A lit dot in a tab whose part is switched on (review 6, I6-15): cards
    // whose tabs are separate engines (SEQ's PATTERN) show which are on, not
    // only which is shown. Tabs that never get a state draw no dot.
    void setTabOn (int index, bool on)
    {
        if (! juce::isPositiveAndBelow (index, names.size()))
            return;

        if (tabOn.empty())
            tabOn.assign ((size_t) names.size(), -1);

        const auto state = on ? 1 : 0;

        if (tabOn[(size_t) index] == state)
            return;

        tabOn[(size_t) index] = state;
        repaint();
    }

    bool isTabOn (int index) const
    {
        return juce::isPositiveAndBelow (index, (int) tabOn.size()) && tabOn[(size_t) index] == 1;
    }

    // The pop-ups' small text, as their other buttons (0: the pages' pill size).
    void setTextSize (float size)
    {
        textSize = size;
        repaint();
    }

    // The pages' choice of words (ilana's pictures of 2026-12-24): bare words, the chosen one on a light fill.
    // `filled`: the chosen one stands on its own colour instead (SEQ's engines).
    void setFlat (float size, bool shouldFill = false)
    {
        flat = true;
        filled = shouldFill;
        textSize = size;
        repaint();
    }

    // Width the pills need, so a card can right-align them.
    int getIdealWidth() const
    {
        return widthWith (idealPadding);
    }

    void paint (juce::Graphics& g) override
    {
        const auto mouse = getMouseXYRelative().toFloat();

        // The chosen pill's fill glides to a new choice (about 160 ms, review
        // 26 flair) instead of one pill fading out while another fades in.
        const auto glide = names.isEmpty() ? 0.0f : glidePosition();
        const auto chosenAt = [glide] (int i) { return juce::jmax (0.0f, 1.0f - std::abs (glide - (float) i)); };

        if (flat)
        {
            for (int i = 0; i < names.size(); ++i)
            {
                const auto pill = pillBounds (i);
                const auto chosen = i == selected;
                const auto hovered = isMouseOver() && pill.contains (mouse);
                if (chosen)
                {
                    g.setColour (filled ? colourFor (i) : IlanaTheme::Ui::hover);
                    g.fillRoundedRectangle (pill, pill.getHeight() * 0.3f);
                }
                g.setColour (chosen && filled ? IlanaTheme::Ui::header : chosen || hovered ? IlanaTheme::Ui::text : IlanaTheme::Ui::text2);
                g.setFont (IlanaTheme::font (textSize, chosen));
                g.drawText (names[i], hasDots() && onToggle != nullptr ? pill.withTrimmedLeft ((float) dotSpace() - 5.0f) : pill, juce::Justification::centred, false); // off-grid
                if (hasDots() && onToggle != nullptr)
                    IlanaTheme::paintSwitch (g, switchBounds (i), IlanaTheme::fade (*this, 2000 + i, isTabOn (i) ? 1.0f : 0.0f), IlanaTheme::accent(),
                                             isMouseOver() && switchBounds (i).expanded (2.0f).contains (mouse) ? 1.0f : 0.0f);
                else if (hasDots() && isTabOn (i) && ! chosen)
                {
                    // (Its part is on: a dot at the word's shoulder, as the page tabs have; the chosen one's card shows its switch.)
                    g.setColour (colourFor (i));
                    g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ pill.getRight() - 4.0f, pill.getY() + 6.0f }));
                }
            }
            return;
        }

        for (int i = 0; i < names.size(); ++i)
            IlanaTheme::paintPill (g, pillBounds (i), {}, colourFor (i), 0.0f,
                                   IlanaTheme::fade (*this, 1000 + i, isMouseOver() && pillBounds (i).contains (mouse) ? 1.0f : 0.0f, IlanaTheme::FadeRate::hover));

        if (! names.isEmpty())
        {
            const auto from = juce::jlimit (0, names.size() - 1, (int) std::floor (glide));
            const auto to = juce::jmin (names.size() - 1, from + 1);
            const auto t = glide - (float) from;
            const auto a = pillBounds (from), b = pillBounds (to);
            const auto slider = juce::Rectangle<float> (a.getX() + (b.getX() - a.getX()) * t, a.getY(),
                                                        a.getWidth() + (b.getWidth() - a.getWidth()) * t, a.getHeight());
            const auto colour = colourFor (from).interpolatedWith (colourFor (to), t);
            const auto radius = slider.getHeight() * 0.5f;
            g.setColour (IlanaTheme::Ui::raised.interpolatedWith (colour, 0.22f));
            g.fillRoundedRectangle (slider, radius);
            g.setColour (colour.withAlpha (0.75f));
            g.drawRoundedRectangle (slider.reduced (0.5f), radius - 0.5f, 1.0f);
        }

        for (int i = 0; i < names.size(); ++i)
        {
            const auto pill = pillBounds (i);
            const auto colour = colourFor (i);
            const auto hovered = isMouseOver() && pill.contains (mouse);
            const auto chosen = chosenAt (i);
            const auto hover = IlanaTheme::fade (*this, 1000 + i, hovered ? 1.0f : 0.0f, IlanaTheme::FadeRate::hover);

            if (! hasDots())
            {
                g.setColour (IlanaTheme::Ui::text2.interpolatedWith (IlanaTheme::Ui::text, juce::jmax (chosen, 0.5f * hover)));
                g.setFont (textFont());
                g.drawText (names[i], pill, juce::Justification::centred);
                continue;
            }

            // The name shifts right of its dot: lit while on, a quiet ring
            // while off.
            g.setColour (IlanaTheme::Ui::text2.interpolatedWith (IlanaTheme::Ui::text, juce::jmax (chosen, 0.5f * hover)));
            g.setFont (textFont());
            g.drawText (names[i], pill.withTrimmedLeft ((float) dotSpace()), juce::Justification::centred);

            if (onToggle != nullptr)
            {
                // A switch, not a light: it is the engine's power.
                const auto overSwitch = isMouseOver() && switchBounds (i).expanded (2.0f).contains (mouse);
                IlanaTheme::paintSwitch (g, switchBounds (i), IlanaTheme::fade (*this, 2000 + i, isTabOn (i) ? 1.0f : 0.0f), IlanaTheme::accent(), // (every switch lit in the accent)
                                         IlanaTheme::fade (*this, 3000 + i, overSwitch ? 1.0f : 0.0f, IlanaTheme::FadeRate::hover));
                continue;
            }

            IlanaTheme::paintOnDot (g, { pill.getX() + (float) padding() * 0.5f + 3.0f, pill.getCentreY() }, colour, IlanaTheme::fade (*this, 4000 + i, isTabOn (i) ? 1.0f : 0.0f));
        }

        if (hasOpen)
        {
            const auto open = openBounds();
            const auto hovered = isMouseOver() && open.contains (mouse);
            // The one "go to its full editor" idiom, "EDIT ›" (review 10,
            // I10-2): the same words as the header links, not a glyph. Set
            // apart from the pills by a gap and drawn as a link, text only in
            // the accent colour, so it does not read as one more tab (V11-19).
            const auto linkColour = names.isEmpty() ? IlanaTheme::accent() : colourFor (selected); // (the card's colour: the sheet's .lk)
            g.setColour (hovered ? linkColour.brighter (0.25f) : linkColour);
            g.setFont (IlanaTheme::linkFont());
            g.drawText (juce::String ("EDIT ") + juce::String::fromUTF8 ("\xe2\x80\xba"), open.withTrimmedLeft (12.0f), juce::Justification::centredRight);
        }
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        for (int i = 0; i < names.size(); ++i)
        {
            if (onToggle != nullptr && hasDots() && switchBounds (i).expanded (3.0f, 4.0f).contains (event.position))
            {
                onToggle (i);
                return;
            }

            if (pillBounds (i).contains (event.position))
            {
                setSelected (i, true);
                return;
            }
        }

        if (hasOpen && openBounds().contains (event.position) && onOpen != nullptr)
            onOpen();
    }

    void mouseMove (const juce::MouseEvent& event) override
    {
        juce::String tip;

        for (int i = 0; i < names.size() && onToggle != nullptr && hasDots(); ++i)
            if (switchBounds (i).expanded (3.0f, 4.0f).contains (event.position))
                tip = names[i] + " is " + (isTabOn (i) ? "on" : "off") + "\nClick the switch to turn " + names[i]
                    + (isTabOn (i) ? " off." : " on.");
            else if (pillBounds (i).contains (event.position))
                tip = "Show " + names[i] + "'s settings (the switch in the tab turns it on or off)";

        setTooltip (hasOpen && openBounds().contains (event.position) ? juce::String ("Edit\nOpen the full page for this section") : tip);
        repaint(); // the switch under the pointer
    }

    // Where tab `index`'s switch sits (the UI test clicks it).
    juce::Rectangle<float> switchBounds (int index) const
    {
        const auto pill = pillBounds (index);
        const auto height = juce::jlimit (6.0f, 10.0f, pill.getHeight() - 8.0f);
        return juce::Rectangle<float> (height * 1.8f, height).withPosition (pill.getX() + (float) padding() * 0.5f, pill.getCentreY() - height * 0.5f);
    }

private:
    static constexpr int gap = 4;
    static constexpr int openWidth = 72;

    static constexpr int idealPadding = 16;

    // The dot, or the wider switch, left of the name.
    int dotSpace() const { return onToggle != nullptr ? 22 : flat ? 0 : 10; }

    bool hasDots() const { return ! tabOn.empty(); }

    juce::FontOptions textFont() const { return flat ? IlanaTheme::font (textSize, true) : textSize > 0.0f ? IlanaTheme::font (textSize, true).withKerningFactor (0.06f) : IlanaTheme::pillFont(); }

    int textWidth (int index) const
    {
        return juce::GlyphArrangement::getStringWidthInt (juce::Font (textFont()), names[index])
             + (hasDots() ? dotSpace() : 0);
    }

    int widthWith (int padding) const
    {
        auto width = 0;

        for (int i = 0; i < names.size(); ++i)
            width += textWidth (i) + padding + gap;

        return width + (hasOpen ? openWidth : 0);
    }

    // A row given less than its ideal width tightens the pills' padding
    // (down to 6 px) rather than running off the left.
    int padding() const
    {
        if (names.isEmpty() || getWidth() >= widthWith (idealPadding))
            return idealPadding;

        return juce::jlimit (6, idealPadding, (getWidth() - widthWith (0)) / names.size());
    }

    int pillWidth (int index) const { return textWidth (index) + padding(); }

    juce::Rectangle<float> pillBounds (int index) const
    {
        auto x = (float) juce::jmax (0, getWidth() - widthWith (padding()));

        for (int i = 0; i < index; ++i)
            x += (float) (pillWidth (i) + gap);

        return { x, 1.0f, (float) pillWidth (index), (float) getHeight() - 2.0f };
    }

    juce::Rectangle<float> openBounds() const
    {
        return { (float) (getWidth() - openWidth), 0.0f, (float) openWidth, (float) getHeight() };
    }

    juce::Colour colourFor (int index) const
    {
        return juce::isPositiveAndBelow (index, (int) colours.size()) ? colours[(size_t) index] : IlanaTheme::accent();
    }

    juce::StringArray names;
    std::vector<juce::Colour> colours;
    bool hasOpen = false, flat = false, filled = false;
    float textSize = 0.0f;
    int selected = 0;
    // Where the chosen pill's fill is drawn while it glides (160 ms, eased).
    float glideFrom = 0.0f, glideShown = -1.0f;
    int glideTarget = -1;
    IlanaAnim::Tween glideTween;
    float glidePosition()
    {
        if (glideTarget != selected)
        {
            glideFrom = glideTarget < 0 || ! IlanaAnim::showing (*this) ? (float) selected : glideShown;
            glideTarget = selected;
            glideTween.start (160.0f);
        }
        const auto t = IlanaAnim::easeOutCubic (glideTween.linear());
        glideShown = glideFrom + ((float) selected - glideFrom) * t;
        if (glideTween.running())
            repaint();
        return glideShown;
    }
    std::vector<int> tabOn; // per tab: -1 no dot, 0 off, 1 on
};
