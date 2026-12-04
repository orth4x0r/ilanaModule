#include "ModalEngineParts.h"

#include <algorithm>
#include <cmath>
#include <complex>

#include "ModalBowedBodies.h"
#include "ModalEngineFitted.h"

// The Modal Engine's built-in parts (ModalEngineParts.h). Every list is a
// copy: the fitted engines' data is read here once, when the lists are
// built, and nothing points back into it.

namespace
{
using Kind = ModalPart::Kind;
using Exciter = ModalPart::Exciter;

ModalPart exciterPart (const char* name, Exciter type, std::array<float, ModalPart::exciterValues> values, const char* from)
{
    ModalPart part;
    part.kind = Kind::exciter;
    part.name = name;
    part.from = from;
    part.type = type;
    part.values = values;
    return part;
}

// A string from its ratios; ring (n) gives each mode's T60 by its index, db (n) its gain.
template <typename Ring, typename Db>
ModalPart stringPart (const char* name, const char* from, const std::vector<double>& ratios, Ring ring, Db db)
{
    ModalPart part;
    part.kind = Kind::string;
    part.name = name;
    part.from = from;
    for (size_t n = 0; n < ratios.size() && (int) n < ModalPart::maxModes; ++n)
        part.modes.push_back ({ (float) ratios[n], (float) db ((int) n, ratios[n]), (float) ring ((int) n, ratios[n]), 0.0f });
    return part;
}

// Ratios of a stiff string: n sqrt (1 + B n^2), the first at 1.
std::vector<double> stretched (double b)
{
    std::vector<double> ratios;
    for (int n = 1; n <= ModalPart::maxModes; ++n)
        ratios.push_back ((double) n * std::sqrt ((1.0 + b * n * n) / (1.0 + b)));
    return ratios;
}

constexpr double piHalf = 1.5707963267948966;

// A free-free bar: (beta_n / beta_1)^2, beta_n the roots of cos b cosh b = 1
// (about (2n + 1) pi / 2 past the first few).
std::vector<double> barRatios()
{
    static constexpr double first[] { 4.730040745, 7.853204624, 10.99560784, 14.13716549 };
    std::vector<double> ratios;
    for (int n = 0; n < ModalPart::maxModes; ++n)
    {
        const auto beta = n < 4 ? first[n] : (2.0 * n + 3.0) * piHalf;
        ratios.push_back ((beta / first[0]) * (beta / first[0]));
    }
    return ratios;
}

// A simply supported rectangular plate, sides 1 and 0.8: m^2 + (n / 0.8)^2,
// over the (1, 1) mode, the lowest 64.
std::vector<double> plateRatios()
{
    std::vector<double> all;
    for (int m = 1; m <= 16; ++m)
        for (int n = 1; n <= 16; ++n)
            all.push_back ((double) (m * m) + (double) (n * n) / 0.64);
    std::sort (all.begin(), all.end());
    std::vector<double> ratios;
    for (int i = 0; i < ModalPart::maxModes; ++i)
        ratios.push_back (all[(size_t) i] / all[0]);
    return ratios;
}

ModalPart bodyPart (const char* name, const char* from, std::vector<ModalMode> modes)
{
    ModalPart part;
    part.kind = Kind::body;
    part.name = name;
    part.from = from;
    part.fixedPitch = true;
    std::sort (modes.begin(), modes.end(), [] (const ModalMode& a, const ModalMode& b) { return a.freq < b.freq; });
    if ((int) modes.size() > ModalPart::maxModes)
        modes.resize ((size_t) ModalPart::maxModes);
    part.modes = std::move (modes);
    ModalEngineParts::normaliseBody (part);
    return part;
}

// A violin-family body from Modal Bowed's grid (its Hz and bandwidth for a
// violin, divided by the instrument's size; T60 = 6.9078 / (pi bandwidth)).
ModalPart violinFamily (const char* name, const float* gains, double size)
{
    using B = ModalBowedBodies;
    std::vector<ModalMode> modes;
    for (int j = 0; j < B::count; ++j)
        modes.push_back ({ (float) (B::hz[j] / size), gains[j], (float) (2.1988 / (B::bandwidth[j] / size)), 0.0f });
    return bodyPart (name, "Modal Bowed's fitted bodies (ModalBowedBodies.h)", std::move (modes));
}

// The grand's soundboard: the board modes that ring on most notes of the
// Modal Piano's table (clustered on a twelfth-octave grid, the strongest
// velocity; ILANA_MODAL_ENGINE_DUMP prints them): Hz, dB under the
// loudest, T60 (held to 12 s).
const std::vector<ModalMode>& grandBoard()
{
    static const std::vector<ModalMode> modes {
        { 48.4f, -16.9f, 12.0f }, { 59.2f, -7.7f, 11.5f }, { 67.3f, -4.9f, 9.6f }, { 70.0f, 0.0f, 8.8f },
        { 75.4f, -0.8f, 8.8f }, { 80.7f, -1.4f, 9.2f }, { 88.8f, -2.7f, 9.2f }, { 99.6f, -3.3f, 10.0f },
        { 105.0f, -5.5f, 8.4f }, { 110.4f, -6.1f, 8.1f }, { 115.7f, -7.3f, 7.9f }, { 123.8f, -7.6f, 7.9f },
        { 145.3f, -12.4f, 8.3f }, { 166.9f, -10.0f, 7.9f }, { 175.0f, -7.5f, 7.8f }, { 188.4f, -10.0f, 8.1f },
        { 196.5f, -9.3f, 8.7f }, { 220.7f, -12.0f, 4.5f }, { 234.2f, -12.4f, 6.4f }, { 374.1f, -9.9f, 7.4f },
        { 393.0f, -11.2f, 6.8f }, { 436.0f, -10.4f, 7.5f }, { 584.1f, -14.3f, 7.5f }, { 888.2f, -13.8f, 6.0f },
    };
    return modes;
}

// A material shape of MaterialBody (BodyTuning.h's ratios, gains and
// lifetimes) as fixed modes from baseHz: dB = squeeze x 20 log10 (gain)
// (squeeze under 1 lifts the quiet upper modes), T60 = seconds x lifetime.
std::vector<ModalMode> materialModes (std::initializer_list<float> ratio, std::initializer_list<float> gain,
                                      std::initializer_list<float> lifetime, double baseHz, double seconds, double squeeze)
{
    std::vector<ModalMode> modes;
    auto r = ratio.begin();
    auto g = gain.begin();
    auto l = lifetime.begin();
    for (; r != ratio.end() && g != gain.end() && l != lifetime.end(); ++r, ++g, ++l)
        modes.push_back ({ (float) (baseHz * *r), (float) (squeeze * 20.0 * std::log10 (*g)), (float) (seconds * *l), 0.0f });
    return modes;
}

std::vector<ModalPart> makeExciters()
{
    // { force, contact ms, bounce, noise }
    return {
        exciterPart ("Bow", Exciter::bow, { 1.0f, 0.0f, 0.0f, 1.0f }, "Modal Bowed's bow (the STK bow table)"),
        exciterPart ("Pluck", Exciter::pluck, { 1.0f, 0.0f, 0.0f, 0.0f }, "Modal Bowed's PIZZ (a finger's triangle)"),
        exciterPart ("Hammer", Exciter::hammer, { 1.7f, 2.5f, 0.0f, 0.0f }, "a felt hammer's contact"),
        exciterPart ("Mallet", Exciter::mallet, { 0.95f, 0.7f, 0.3f, 0.0f }, "a hard mallet's contact and bounce"),
        exciterPart ("Breath", Exciter::breath, { 0.52f, 0.0f, 0.0f, 0.5f }, "band-limited noise with turbulence"),
        // K6 (appended): fitted to the tables (ModalEngineFitted.h).
        exciterPart ("Hammer (Grand)", Exciter::hammer, ModalEngineFitted::grandExciter,
                     "K6: the Modal Piano table's hammer (its contact and velocity range fitted)"),
        exciterPart ("Pluck (Nylon)", Exciter::pluck, ModalEngineFitted::nylonExciter,
                     "K6: the Modal Guitar table's pluck (its velocity range fitted)"),
    };
}

// K6: a fitted string: its modes and register anchors as the fit wrote them (ModalEngineFitted.h).
template <size_t modes, size_t registers>
ModalPart fittedString (const char* name, const char* from, const ModalMode (&modeList)[modes], const ModalRegister (&registerList)[registers])
{
    ModalPart part;
    part.kind = Kind::string;
    part.name = name;
    part.from = from;
    part.modes.assign (std::begin (modeList), std::end (modeList));
    part.registers.assign (std::begin (registerList), std::end (registerList));
    return part;
}

std::vector<ModalPart> makeStrings()
{
    std::vector<double> harmonic;
    for (int n = 1; n <= ModalPart::maxModes; ++n)
        harmonic.push_back ((double) n);
    const auto flat = [] (int, double) { return 0.0; };
    std::vector<double> bell { 0.5, 1.0, 1.183, 1.506, 2.0, 2.514, 2.662, 3.011, 4.166, 5.433, 6.796, 8.215, 9.68, 11.2, 12.8, 14.5 };
    static constexpr double bellDb[] { -4, 0, 1, -6, 2, -3, -4, -2, -5, -6, -8, -10, -12, -14, -16, -18 };
    return {
        stringPart ("Gut", "harmonic, a gentle loss tilt (the violin's)", harmonic,
                    [] (int n, double) { return 6.0 / (1.0 + 0.05 * n); }, flat),
        stringPart ("Stiff Steel", "stretched, B 1e-3", stretched (1.0e-3),
                    [] (int n, double) { return 10.0 / (1.0 + 0.03 * n); }, flat),
        stringPart ("Piano Wire", "the Modal Piano table's stretch at C4 (B 3.3e-4)", stretched (3.3e-4),
                    [] (int n, double) { return 12.0 / (1.0 + 0.06 * n); }, flat),
        stringPart ("Bar", "a free-free bar (1, 2.756, 5.404, 8.933 ...)", barRatios(),
                    [] (int n, double) { return 4.0 / (1.0 + 0.5 * n); }, flat),
        stringPart ("Plate", "a rectangular plate, sides 1 and 0.8", plateRatios(),
                    [] (int, double ratio) { return 5.0 / (1.0 + 0.15 * (ratio - 1.0)); }, flat),
        stringPart ("Bell", "a minor-third bell's partials (hum 0.5, prime, tierce 1.183 ...)", bell,
                    [] (int, double ratio) { return 8.0 * std::pow (1.0 / ratio, 0.7) / std::pow (2.0, 0.7); },
                    [] (int n, double) { return bellDb[n]; }),
        // K6 (appended): fitted to the tables, with register anchors (B, ring, DAMP, tilt and level along the keyboard).
        fittedString ("Grand String", "K6: the Modal Piano table's partials (B, ring and level by register), fitted in a closed loop",
                      ModalEngineFitted::grandString, ModalEngineFitted::grandRegisters),
        fittedString ("Nylon String", "K6: the Modal Guitar table's partials (B, ring and level by register), fitted in a closed loop",
                      ModalEngineFitted::nylonString, ModalEngineFitted::nylonRegisters),
    };
}

std::vector<ModalPart> makeBodies()
{
    using B = ModalBowedBodies;
    std::vector<ModalPart> list;
    list.push_back (violinFamily ("Violin", B::violin, 1.0));
    list.push_back (violinFamily ("Viola", B::violas, B::viola));
    list.push_back (violinFamily ("Cello", B::cellos, B::cello));
    // The guitar: the air mode (A0) and its neighbours and the top plate's
    // modes from the Modal Guitar's table (as the grand's), the quiet ones'
    // dB halved; their T60 held to 1.2 s (the table's late ring is the
    // strings'); over 450 Hz MaterialBody's guitar plate modes at Q 30.
    {
        std::vector<ModalMode> modes {
            { 93.8f, -16.0f, 1.2f }, { 99.6f, -10.6f, 1.2f }, { 102.5f, 0.0f, 1.2f }, { 108.4f, -1.5f, 1.2f },
            { 123.0f, -15.0f, 1.2f }, { 134.8f, -17.9f, 1.2f }, { 143.6f, -17.7f, 1.2f }, { 155.3f, -18.5f, 1.2f },
            { 172.9f, -20.4f, 1.2f }, { 219.7f, -19.9f, 1.2f }, { 240.2f, -16.0f, 1.2f }, { 254.9f, -15.5f, 1.2f },
            { 290.0f, -22.7f, 1.2f }, { 316.4f, -20.5f, 1.2f }, { 360.4f, -21.0f, 1.2f }, { 383.8f, -20.7f, 1.2f },
            { 448.2f, -21.5f, 1.2f },
        };
        for (const auto& [hz, gain] : { std::pair { 470.0, 0.3 }, { 560.0, 0.2 }, { 690.0, 0.15 }, { 850.0, 0.1 } })
            modes.push_back ({ (float) hz, (float) (20.0 * std::log10 (gain)), (float) (6.9078 * 30.0 / (3.14159265 * hz)), 0.0f });
        list.push_back (bodyPart ("Guitar Box", "the Modal Guitar's table and MaterialBody's guitar", std::move (modes)));
    }
    list.push_back (bodyPart ("Grand Board", "the Modal Piano's table", grandBoard()));
    {
        // (No upright table: the grand's board at 0.55 of its size.)
        auto modes = grandBoard();
        for (auto& mode : modes)
        {
            mode.freq /= 0.55f;
            mode.ring *= 0.55f;
        }
        list.push_back (bodyPart ("Upright Board", "the grand's board at 0.55 of its size", std::move (modes)));
    }
    list.push_back (bodyPart ("Bar", "MaterialBody's free bar from 196 Hz",
                              materialModes ({ 1.0f, 3.0f, 5.404f, 8.933f, 13.34f, 18.64f, 24.7f, 31.5f },
                                             { 1.0f, 0.1f, 0.012f, 0.008f, 0.005f, 0.003f, 0.002f, 0.001f },
                                             { 1.0f, 0.75f, 0.42f, 0.28f, 0.2f, 0.15f, 0.12f, 0.1f }, 196.0, 1.5, 0.5)));
    list.push_back (bodyPart ("Plate", "MaterialBody's plate from 110 Hz",
                              materialModes ({ 1.0f, 1.606f, 2.0f, 2.091f, 2.606f, 5.182f, 5.995f, 6.48f },
                                             { 1.0f, 0.11f, 0.57f, 0.094f, 0.107f, 0.35f, 0.339f, 0.473f },
                                             { 1.0f, 0.76f, 0.40f, 0.22f, 0.46f, 0.32f, 0.27f, 0.19f }, 110.0, 2.5, 1.0)));
    list.push_back (bodyPart ("Bell", "MaterialBody's tuned bell from 262 Hz",
                              materialModes ({ 1.0f, 3.289f, 7.223f, 11.309f, 11.974f, 16.407f, 18.1f, 20.5f },
                                             { 1.0f, 0.5f, 0.6f, 0.9f, 0.9f, 1.5f, 0.2f, 0.1f },
                                             { 1.0f, 0.43f, 0.21f, 0.32f, 0.20f, 0.18f, 0.12f, 0.1f }, 262.0, 3.0, 1.0)));
    {
        // A wine glass (n (n^2 - 1) / sqrt (n^2 + 1), n = 2...) from 660 Hz,
        // each mode a doublet a hair apart (the glass is never quite round: they beat).
        std::vector<ModalMode> modes;
        for (int n = 2; n <= 7; ++n)
        {
            const auto shape = [] (double k) { return k * (k * k - 1.0) / std::sqrt (k * k + 1.0); };
            const auto hz = 660.0 * shape (n) / shape (2);
            const auto db = -4.0 * (n - 2);
            const auto ring = 6.0 / (1.0 + 0.8 * (n - 2));
            modes.push_back ({ (float) hz, (float) db, (float) ring, 0.0f });
            modes.push_back ({ (float) (hz * 1.0015), (float) (db - 3.0), (float) ring, 0.0f });
        }
        list.push_back (bodyPart ("Glass", "a wine glass's modes (as MaterialBody's glass, its own shape)", std::move (modes)));
    }
    list.push_back (bodyPart ("Shell", "MaterialBody's curved shell from 150 Hz",
                              materialModes ({ 1.0f, 1.27f, 1.81f, 2.42f, 3.16f, 4.08f, 5.12f, 6.32f },
                                             { 1.0f, 0.1f, 0.06f, 0.04f, 0.03f, 0.02f, 0.01f, 0.01f },
                                             { 1.0f, 0.7f, 0.5f, 0.4f, 0.3f, 0.2f, 0.15f, 0.1f }, 150.0, 0.8, 0.5)));
    {
        ModalPart none;
        none.kind = Kind::body;
        none.name = "None";
        none.from = "the bridge straight through";
        none.fixedPitch = true;
        list.push_back (none);
    }
    // K6 (appended): the tables' board and box modes merged over their notes and fitted (ModalEngineFitted.h).
    list.push_back (bodyPart ("Grand Board (Fitted)", "K6: the Modal Piano table's board modes, clustered over its 88 notes, fitted",
                              { std::begin (ModalEngineFitted::grandBody), std::end (ModalEngineFitted::grandBody) }));
    list.push_back (bodyPart ("Guitar Box (Fitted)", "K6: the Modal Guitar table's box modes, clustered over its notes, fitted",
                              { std::begin (ModalEngineFitted::nylonBody), std::end (ModalEngineFitted::nylonBody) }));
    return list;
}

template <typename List>
const ModalPart& pick (const List& list, int index)
{
    return list[(size_t) std::clamp (index, 0, (int) list.size() - 1)];
}
} // namespace

namespace ModalEngineParts
{
const std::vector<ModalPart>& exciters()
{
    static const auto list = makeExciters();
    return list;
}

const std::vector<ModalPart>& strings()
{
    static const auto list = makeStrings();
    return list;
}

const std::vector<ModalPart>& bodies()
{
    static const auto list = makeBodies();
    return list;
}

const ModalPart& exciter (int index) { return pick (exciters(), index); }
const ModalPart& string (int index) { return pick (strings(), index); }
const ModalPart& body (int index) { return pick (bodies(), index); }

void normaliseBody (ModalPart& body)
{
    body.levelDb = 0.0f;
    if (body.modes.empty())
        return;
    constexpr double rate = 48000.0, pi = 3.14159265358979323846;
    auto loudest = -200.0;
    for (const auto& mode : body.modes)
        loudest = std::max (loudest, (double) mode.db);
    const auto direct = std::pow (10.0, (loudest + (double) directDb) / 20.0);
    constexpr int points = 480;
    auto power = 0.0;
    for (int i = 0; i < points; ++i)
    {
        const auto hz = 60.0 * std::pow (8000.0 / 60.0, (i + 0.5) / points);
        const auto z1 = std::polar (1.0, -2.0 * pi * hz / rate);
        const auto z2 = z1 * z1;
        std::complex<double> response (direct, 0.0);
        for (const auto& mode : body.modes)
        {
            if (mode.freq >= rate * 0.45)
                continue;
            const auto width = 2.1988 / (double) mode.ring;
            const auto r = std::exp (-pi * width / rate);
            const auto b0 = (1.0 - r * r) * 0.5;
            const auto a1 = -2.0 * r * std::cos (2.0 * pi * mode.freq / rate);
            const auto a2 = r * r;
            response += std::pow (10.0, mode.db / 20.0) * b0 * (1.0 - z2) / (1.0 + a1 * z1 + a2 * z2);
        }
        power += std::norm (response) / points;
    }
    body.levelDb = (float) (-10.0 * std::log10 (std::max (1.0e-12, power)));
}
} // namespace ModalEngineParts
