// The one bar over the window (ilana's pick, 2026-12-23), as ilanaSynth's: the
// logo, PATCH and PERFORM as words with a line under the open one, the preset,
// SAVE, undo and redo as icons, words for the panels, "..." for the rest.
#pragma once

#include "gui/IlanaLookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace ilm
{
constexpr int topBarHeight = 56;

class BarButton final : public juce::Button
{
public:
    enum class Look { tab, word, menu, filled, undo, redo, dots };
    BarButton (const juce::String& text, Look l) : juce::Button (text), look (l) { setButtonText (text); setWantsKeyboardFocus (false); }

    int idealWidth() const
    {
        switch (look)
        {
            case Look::undo: case Look::redo: return 26;
            case Look::dots: return 34;
            case Look::filled: return 52;
            default: return (int) std::ceil (juce::GlyphArrangement::getStringWidth (textFont (true), getButtonText())) + (look == Look::menu ? 26 : 16);
        }
    }
    // A small light (the MCP server is on).
    void setLit (bool on) { if (on != lit) { lit = on; repaint(); } }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        using namespace IlanaTheme;
        const auto r = getLocalBounds().toFloat();
        const bool on = getToggleState();
        auto ink = on ? Ui::text : over ? Ui::text : Ui::text2;
        if (! isEnabled()) ink = Ui::text3.withAlpha (0.7f);
        g.setColour (ink);
        const auto c = r.getCentre();
        const juce::PathStrokeType line (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        if (look == Look::undo || look == Look::redo)
        {
            juce::Path p;
            p.startNewSubPath (3.0f, 5.0f);
            p.lineTo (9.0f, 5.0f);
            p.cubicTo (13.5f, 5.0f, 13.5f, 12.0f, 9.0f, 12.0f);
            p.lineTo (5.0f, 12.0f);
            p.startNewSubPath (6.0f, 2.0f);
            p.lineTo (3.0f, 5.0f);
            p.lineTo (6.0f, 8.0f);
            if (look == Look::redo) p.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f).translated (15.4f, 0.0f));
            g.strokePath (p, line, juce::AffineTransform::translation (c.x - 7.7f, c.y - 7.0f));
            return;
        }
        if (look == Look::dots)
        {
            for (int i = -1; i <= 1; ++i) g.fillEllipse (juce::Rectangle<float> (3.0f, 3.0f).withCentre ({ c.x + 5.0f * (float) i, c.y }));
            if (lit)
            {
                g.setColour (juce::Colour (0xff57c278));
                g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ c.x + 10.0f, c.y - 7.0f }));
            }
            return;
        }
        if (look == Look::filled)
        {
            g.setColour (Ui::hover.brighter (down ? 0.16f : over ? 0.1f : 0.0f));
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (Ui::text);
        }
        const auto f = juce::Font (textFont (look == Look::filled || (look == Look::tab && on)));
        g.setFont (f);
        const auto text = getButtonText();
        const auto area = look == Look::menu ? r.withTrimmedRight (12.0f) : r;
        g.drawText (text, area, juce::Justification::centred, false);
        const float w = juce::GlyphArrangement::getStringWidth (f, text);
        if (look == Look::menu)
        {
            juce::Path p;
            const float x = area.getCentreX() + w * 0.5f + 8.0f;
            p.startNewSubPath (x - 3.0f, c.y - 1.5f);
            p.lineTo (x, c.y + 1.7f);
            p.lineTo (x + 3.0f, c.y - 1.5f);
            g.strokePath (p, line);
        }
        if (look == Look::tab && on)
        {
            g.setColour (accent());
            g.fillRoundedRectangle (juce::Rectangle<float> (w - 1.0f, 2.2f).withCentre ({ c.x, c.y + 12.0f }), 1.0f);
        }
    }

private:
    static juce::Font textFont (bool bold) { return IlanaTheme::font (IlanaTheme::TextSize::body, bold).withKerningFactor (0.04f); }
    Look look;
    bool lit = false;
};
} // namespace ilm
