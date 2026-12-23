#include "PresetBar.h"

#include "gui/IlanaLookAndFeel.h"

namespace ilm
{
using namespace IlanaTheme;

PresetBar::PresetBar()
{
    setRepaintsOnMouseActivity (false);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void PresetBar::setPreset (const juce::String& newName, const juce::String& newWhere, bool newEdited)
{
    if (newName == name && newWhere == where && newEdited == edited) return;
    if (newName != name || newWhere != where) notice.clear(); // (another patch: "SAVED" was the last one's)
    name = newName;
    where = newWhere;
    edited = newEdited;
    setTooltip ((name.isNotEmpty() ? name : juce::String ("Patch")) + "\nClick: browse and save patches.  < >: the previous / next one in this list.");
    repaint();
}

void PresetBar::showNotice (const juce::String& text)
{
    notice = text;
    repaint();
    const int shown = ++noticeCount;
    juce::Timer::callAfterDelay (1600, [safe = juce::Component::SafePointer<PresetBar> (this), shown]
    {
        if (safe == nullptr || safe->noticeCount != shown) return;
        safe->notice.clear();
        safe->repaint();
    });
}

int PresetBar::zoneAt (juce::Point<int> p) const
{
    if (p.x < arrowWidth) return -1;
    if (p.x >= getWidth() - arrowWidth) return 1;
    return 0;
}

void PresetBar::mouseMove (const juce::MouseEvent& e)
{
    const int z = zoneAt (e.getPosition());
    if (z != hover) { hover = z; repaint(); }
}

void PresetBar::mouseExit (const juce::MouseEvent&)
{
    hover = 2;
    repaint();
}

void PresetBar::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) return;
    const int z = zoneAt (e.getPosition());
    if (z < 0 && onPrev) onPrev();
    else if (z > 0 && onNext) onNext();
    else if (z == 0 && onOpen) onOpen();
}

void PresetBar::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (hover == 0 ? Ui::raised : juce::Colour (0xff1a1d24));
    g.fillRoundedRectangle (bounds, 8.0f);
    for (int s : { -1, 1 })
    {
        const auto c = (s < 0 ? getLocalBounds().removeFromLeft (arrowWidth) : getLocalBounds().removeFromRight (arrowWidth)).getCentre().toFloat();
        juce::Path chevron;
        const float w = 2.0f * (float) s;
        chevron.startNewSubPath (c.x - w, c.y - 4.0f);
        chevron.lineTo (c.x + w, c.y);
        chevron.lineTo (c.x - w, c.y + 4.0f);
        g.setColour (hover == s ? Ui::text : Ui::text2);
        g.strokePath (chevron, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    // The name, and in grey beside it what it is ("Bass", "edited").
    auto text = getLocalBounds().withTrimmedLeft (arrowWidth).withTrimmedRight (arrowWidth + 4);
    const auto dot = juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 "));
    auto kind = notice.isNotEmpty() ? notice.toLowerCase() : where.contains (dot) ? where.fromFirstOccurrenceOf (dot, false, false) : where.toLowerCase();
    if (kind.isNotEmpty()) kind = kind.substring (0, 1).toUpperCase() + kind.substring (1);
    if (notice.isEmpty() && edited) kind << dot << "edited";
    const auto shown = name.isNotEmpty() ? name : juce::String ("Init");
    const auto big = juce::Font (font (TextSize::title, true)), little = juce::Font (font (TextSize::label));
    const float nameWidth = juce::GlyphArrangement::getStringWidth (big, shown);
    const float kindWidth = juce::GlyphArrangement::getStringWidth (little, kind) + 2.0f;
    const bool both = nameWidth + 10.0f + kindWidth <= (float) text.getWidth();
    g.setColour (Ui::text);
    g.setFont (big);
    // (A long name shrinks a little before it is cut; the tooltip has all of it.)
    drawFitted (g, shown, both ? text.withWidth ((int) std::ceil (nameWidth) + 1) : text, juce::Justification::centredLeft, 1, TextSize::label);
    if (! both)
    {
        if (edited) { g.setColour (accent()); g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ (float) text.getRight() + 2.0f, 9.0f })); }
        return;
    }
    g.setColour (notice.isNotEmpty() ? accent() : Ui::text3);
    g.setFont (little);
    g.drawText (kind, text.withTrimmedLeft ((int) std::ceil (nameWidth) + 10).translated (0, 1), juce::Justification::centredLeft, true);
}
} // namespace ilm
