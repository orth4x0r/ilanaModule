#include "OscPage.h"

// The oscillator page's scrolling view: down on the wide cards, sideways on PLAY's columns.

OscPageViewport::OscPageViewport (IlanaSynthAudioProcessor& processor)
{
    setScrollBarsShown (true, false);
    auto* page = new OscPage (processor);
    page->onModeChanged = [this] { resized(); };
    setViewedComponent (page, true);
}

void OscPageViewport::setOverlayScroll (bool overlay)
{
    overlayScroll = overlay;
    setScrollBarsShown (! overlay, false);
}

void OscPageViewport::resized ()
{
    juce::Viewport::resized();
    if (auto* page = getPage(); page != nullptr && page->isColumns())
    {
        chosenScale = 1.0f;
        stopTimer();
        setOvershoot (0.0f);
        page->setSize (page->getColumnsWidth(), juce::jmax (1, getHeight()));
        if (onViewMoved != nullptr)
            onViewMoved(); // (a fourth column changes the page's width, not what is in view)
        return;
    }
    if (auto* page = getPage())
    {
        const auto width = (float) getWidth(), height = (float) getHeight();
        const auto widest = juce::jlimit (1.0f, maxScale, width / minimumVirtualWidth);

        auto chosen = 1.0f;
        for (auto scale = widest; scale > 1.005f; scale -= 0.02f)
        {
            page->setSize (juce::jmax (1, juce::roundToInt (width / scale)), juce::jmax (1, juce::roundToInt (height / scale)));
            if (page->getMinimumHeight() <= juce::roundToInt (height / scale))
            {
                chosen = scale;
                break;
            }
        }

        chosenScale = chosen;
        stopTimer();
        setOvershoot (0.0f);

        if (chosen > 1.0f)
        {
            page->setSize (juce::roundToInt (width / chosen), juce::roundToInt (height / chosen));
            return;
        }

        const auto needed = page->getMinimumHeight();
        const auto scrolls = needed > getHeight();
        page->setSize (juce::jmax (1, getWidth() - (scrolls && ! overlayScroll ? getScrollBarThickness() : 0)),
                       juce::jmax (getHeight(), needed));
    }
}

void OscPageViewport::mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    auto* page = getPage();
    const auto maxY = (float) maxScroll();
    // (Sideways, a trackpad's own sideways swipe scrolls too, whichever way it goes further.)
    const auto delta = sideways() && std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    if (page == nullptr || maxY <= 0.0f || juce::exactlyEqual (delta, 0.0f))
    {
        juce::Viewport::mouseWheelMove (event, wheel);
        return;
    }

    if (! isTimerRunning())
        current = target = (float) position();

    const auto direction = delta > 0.0f ? -1.0f : 1.0f;
    // (A new scroll: the view stands still, the wheel had rested, or it turned back.)
    if (! isTimerRunning() || juce::Time::getMillisecondCounter() - lastWheel > wheelRestMs || ! juce::exactlyEqual (direction, scrollDirection))
        scrollStart = juce::jlimit (0.0f, maxY, target);
    scrollDirection = direction;
    scrollNotch = std::abs (delta) * wheelPixels;

    target -= delta * wheelPixels;
    // (Past an end the target goes on at a third of the pace, and never more than overshootMax over.)
    if (target < 0.0f)
        target = juce::jmax (-overshootMax, target * 0.35f);
    else if (target > maxY)
        target = juce::jmin (maxY + overshootMax, maxY + (target - maxY) * 0.35f);
    lastWheel = juce::Time::getMillisecondCounter();
    startTimerHz (60);
}

bool OscPageViewport::sideways () const
{
    const auto* page = getPage();
    return page != nullptr && page->isColumns();
}

void OscPageViewport::moveTo (int place)
{
    setViewPosition (sideways() ? juce::Point<int> (place, 0) : juce::Point<int> (0, place));
}

void OscPageViewport::jumpTo (int y)
{
    stopTimer();
    setOvershoot (0.0f);
    current = target = (float) juce::jlimit (0, maxScroll(), y);
    moveTo ((int) current);
}

void OscPageViewport::visibleAreaChanged (const juce::Rectangle<int>& area)
{
    juce::Viewport::visibleAreaChanged (area);
    // (Moved by something else, its own scroll bar or a card brought into view: the glide starts from there.)
    if (! gliding && ! isTimerRunning())
        current = target = (float) (sideways() ? area.getX() : area.getY());
    if (onViewMoved)
        onViewMoved();
}

int OscPageViewport::maxScroll () const
{
    const auto* page = getPage();
    if (sideways())
        return juce::jmax (0, page->getWidth() - getWidth());
    return page == nullptr ? 0 : juce::jmax (0, juce::roundToInt ((float) page->getHeight() * chosenScale) - getHeight());
}

float OscPageViewport::nearestStop (float y, float maxY) const
{
    const auto* page = getPage();
    if (page == nullptr || maxY <= 0.0f)
        return y;
    auto best = y;
    auto bestDistance = snapRange;
    const auto consider = [&] (float stop)
    {
        stop = juce::jlimit (0.0f, maxY, stop);
        if (! juce::exactlyEqual (scrollDirection, 0.0f) && (stop - scrollStart) * scrollDirection <= scrollNotch + 0.5f)
            return;
        if (std::abs (stop - y) < bestDistance)
        {
            best = stop;
            bestDistance = std::abs (stop - y);
        }
    };
    consider (0.0f);
    consider (maxY);
    for (const auto stop : page->scrollStops())
        consider (stop * chosenScale);
    return best;
}

void OscPageViewport::setOvershoot (float pixels)
{
    overshoot = pixels;
    if (auto* page = getPage())
        page->setTransform (juce::AffineTransform::scale (chosenScale).translated (sideways() ? -overshoot : 0.0f, sideways() ? 0.0f : -overshoot));
}

void OscPageViewport::timerCallback ()
{
    const auto maxY = (float) maxScroll();
    // (Once the wheel rests, a target past an end springs back to it.)
    if (juce::Time::getMillisecondCounter() - lastWheel > wheelRestMs)
        target = nearestStop (juce::jlimit (0.0f, maxY, target), maxY);

    current = IlanaAnim::approach (current, target, 0.22f, frameTicks()); // (0.22 a 60 Hz tick, at any frame rate)
    if (std::abs (target - current) < 0.5f)
    {
        current = target;
        stopTimer();
    }

    const auto inside = juce::jlimit (0.0f, maxY, current);
    const juce::ScopedValueSetter<bool> moving (gliding, true);
    setOvershoot (current - inside);
    moveTo (juce::roundToInt (inside));
}
