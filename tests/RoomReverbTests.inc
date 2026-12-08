// The reverb's Natural type (2026-12-07, src/dsp/RoomReverb.h): a room with
// a decay per band, fitted to the Upright Piano's characters. Included by
// TableTest.cpp; ILANA_TEST_ONLY=room runs only these.
//  - An impulse's tail is finite and bounded at every SIZE, and dies away.
//  - The mid decay follows SIZE (the measured T60 within 35 % of the set one).
//  - BASS 1 rings the lows longer than BASS 0; DAMPING 1 cuts the highs sooner.
//  - PRE-DELAY holds the room back (nothing before it).

static void runRoomReverbTests()
{
    constexpr double rate = 48000.0;
    const auto run = [] (RoomReverb::Params p, int seconds, std::vector<float>& left)
    {
        RoomReverb room;
        room.prepare (rate);
        left.assign ((size_t) (rate * seconds), 0.0f);
        std::vector<float> right (left.size(), 0.0f);
        left[0] = right[0] = 1.0f;
        for (size_t at = 0; at < left.size(); at += 512)
        {
            const auto n = (int) std::min ((size_t) 512, left.size() - at);
            room.process (left.data() + at, right.data() + at, n, p);
        }
    };
    // Energy (dB) in a band (one-pole high-pass then low-pass) between two times.
    const auto bandDb = [] (const std::vector<float>& x, float lo, float hi, double from, double to)
    {
        const auto a = std::exp (-2.0 * 3.14159265358979 * hi / rate), b = std::exp (-2.0 * 3.14159265358979 * lo / rate);
        double lp1 = 0, lp2 = 0, hp = 0, sum = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            lp1 = a * lp1 + (1 - a) * x[i];
            lp2 = a * lp2 + (1 - a) * lp1;
            hp = b * hp + (1 - b) * lp2;
            const auto v = lp2 - hp;
            if ((double) i >= from * rate && (double) i < to * rate)
                sum += v * v;
        }
        return 10.0 * std::log10 (sum + 1e-30);
    };

    auto bounded = true;
    juce::String detail;
    for (const auto size : { 0.0f, 0.5f, 1.0f })
    {
        std::vector<float> x;
        run ({ size, 0.5f, 0.5f, 0.0f, 1.0f }, 14, x);
        auto peak = 0.0f, late = 0.0f;
        for (size_t i = 0; i < x.size(); ++i)
        {
            if (! std::isfinite (x[i]))
                peak = 1e9f;
            peak = std::max (peak, std::abs (x[i]));
            if (i > x.size() - 4800)
                late = std::max (late, std::abs (x[i]));
        }
        bounded = bounded && peak < 4.0f && late < 1.0e-3f * std::max (peak, 1e-9f);
        detail << " " << size << ": peak " << peak << " end " << late;
    }
    check (bounded, "Natural reverb: an impulse's tail is finite, bounded and dies away at SIZE 0, 0.5 and 1 (" + detail.trim() + ")");

    {
        std::vector<float> x;
        const RoomReverb::Params p { 0.5f, 0.0f, 0.5f, 0.0f, 1.0f };
        run (p, 6, x);
        // The mids' fall from 0.3 to 1.0 s, as a T60.
        const auto a = bandDb (x, 400.0f, 2000.0f, 0.3, 0.4), b = bandDb (x, 400.0f, 2000.0f, 0.9, 1.0);
        const auto t60 = 60.0 * 0.6 / std::max (1e-3, a - b);
        const auto set = RoomReverb::decaySeconds (0.5f);
        check (std::abs (t60 / set - 1.0) < 0.35, "Natural reverb: SIZE 0.5 rings its mids " + juce::String (set, 2)
                                                      + " s (measured T60 " + juce::String (t60, 2) + " s)");
    }

    {
        std::vector<float> longBass, shortBass, dark, bright;
        run ({ 0.6f, 0.3f, 1.0f, 0.0f, 1.0f }, 6, longBass);
        run ({ 0.6f, 0.3f, 0.0f, 0.0f, 1.0f }, 6, shortBass);
        run ({ 0.6f, 1.0f, 0.5f, 0.0f, 1.0f }, 6, dark);
        run ({ 0.6f, 0.0f, 0.5f, 0.0f, 1.0f }, 6, bright);
        const auto lowLong = bandDb (longBass, 40.0f, 200.0f, 1.0, 1.5), lowShort = bandDb (shortBass, 40.0f, 200.0f, 1.0, 1.5);
        const auto highDark = bandDb (dark, 4000.0f, 12000.0f, 0.4, 0.8), highBright = bandDb (bright, 4000.0f, 12000.0f, 0.4, 0.8);
        check (lowLong > lowShort + 6.0 && highBright > highDark + 6.0,
               "Natural reverb: BASS 1 rings the lows longer (" + juce::String (lowLong - lowShort, 1) + " dB at 1 s), DAMPING 1 cuts the highs ("
                   + juce::String (highBright - highDark, 1) + " dB at 0.5 s)");
    }

    {
        std::vector<float> x;
        run ({ 0.5f, 0.5f, 0.5f, 0.4f, 1.0f }, 1, x); // (100 ms)
        auto before = 0.0f, after = 0.0f;
        for (size_t i = 0; i < x.size(); ++i)
            (i < (size_t) (0.095 * rate) ? before : after) = std::max (i < (size_t) (0.095 * rate) ? before : after, std::abs (x[i]));
        check (before < 1e-6f && after > 1e-4f, "Natural reverb: PRE-DELAY 0.4 holds the room back 100 ms");
    }
}
