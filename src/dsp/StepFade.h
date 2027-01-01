#pragma once

#include <cmath>

// Hides the cut where a sound is swapped for another under a held note
// (another warp, wavetable, filter type, effect algorithm). The new one fades
// in over length samples from where the old one was heading, so neither the
// step nor the new filter's first few samples from rest are heard as a click.
// Nothing is rendered twice, and while nothing was swapped the samples pass
// untouched.
struct StepFade
{
    static constexpr int length = 128;

    float last = 0.0f, before = 0.0f; // the last two samples heard
    float held = 0.0f, slope = 0.0f;  // the old sound's way on, coming to rest
    int left = 0;
    bool heard = false;

    void reset() { *this = {}; }
    bool running() const { return left > 0; }

    // A swap takes effect at the next sample.
    void swapped()
    {
        if (! heard || ! std::isfinite (last) || ! std::isfinite (before))
            return;
        held = last;
        slope = last - before;
        left = length;
    }

    float process (float fresh)
    {
        if (left <= 0)
            return fresh;
        held += slope;
        slope *= 0.8f;
        const auto share = (float) left-- / (float) (length + 1);
        return fresh + (held - fresh) * share * share * (3.0f - 2.0f * share);
    }

    void remember (float secondToLast, float newest)
    {
        before = secondToLast;
        last = newest;
        heard = true;
    }
};
