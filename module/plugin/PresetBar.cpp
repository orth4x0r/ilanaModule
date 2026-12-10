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
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
    const float radius = 8.0f;
    g.setColour (Ui::bg);
    g.fillRoundedRectangle (bounds, radius);
    // The part under the mouse lights a little.
    if (hover >= -1 && hover <= 1)
    {
        const auto zone = hover < 0 ? bounds.withWidth ((float) arrowWidth) : hover > 0 ? bounds.withLeft (bounds.getRight() - (float) arrowWidth)
                                                                               : bounds.reduced ((float) arrowWidth, 0.0f);
        g.setColour (Ui::raised.withAlpha (0.8f));
        g.saveState();
        g.reduceClipRegion (zone.toNearestInt());
        g.fillRoundedRectangle (bounds, radius);
        g.restoreState();
    }
    g.setColour (hover == 0 ? accent().withAlpha (0.6f) : Ui::line);
    g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);
    // The rules between the arrows and the name.
    g.setColour (Ui::line2);
    g.fillRect (juce::Rectangle<float> ((float) arrowWidth, 1.0f, 1.0f, bounds.getHeight() - 1.0f));
    g.fillRect (juce::Rectangle<float> ((float) (getWidth() - arrowWidth - 1), 1.0f, 1.0f, bounds.getHeight() - 1.0f));

    // The arrows: drawn chevrons, centred in their segments.
    for (int side : { -1, 1 })
    {
        const auto seg = side < 0 ? getLocalBounds().removeFromLeft (arrowWidth) : getLocalBounds().removeFromRight (arrowWidth);
        const auto c = seg.getCentre().toFloat();
        juce::Path chevron;
        const float w = 3.5f * (float) side, h = 6.0f;
        chevron.startNewSubPath (c.x - w, c.y - h);
        chevron.lineTo (c.x + w, c.y);
        chevron.lineTo (c.x - w, c.y + h);
        g.setColour (hover == side ? Ui::text : Ui::text2);
        g.strokePath (chevron, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Where it's from over the name, the two lines centred as a block.
    auto text = getLocalBounds().reduced (arrowWidth + 10, 0);
    const int rowA = 13, rowB = 19;
    text = text.withSizeKeepingCentre (text.getWidth(), rowA + rowB);
    const auto dot = juce::String (juce::CharPointer_UTF8 (" \xc2\xb7 "));
    const auto line = notice.isNotEmpty() ? notice : (where.isNotEmpty() ? where.toUpperCase() : juce::String ("PATCH")) + (edited ? dot + "EDITED" : juce::String());
    g.setColour (accent());
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.1f));
    g.drawFittedText (line, text.removeFromTop (rowA), juce::Justification::centredLeft, 1, 0.85f);
    g.setColour (Ui::text);
    g.setFont (font (TextSize::title, true));
    // (A long name shrinks a little before it is cut; the tooltip has all of it.)
    drawFitted (g, name.isNotEmpty() ? name : juce::String ("Init"), text, juce::Justification::centredLeft, 1, TextSize::label);
}
} // namespace ilm
