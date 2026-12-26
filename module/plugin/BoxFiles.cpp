// ilanaModule: what a box's card draws and loads: its picture, the file it
// plays (samples, SF2, DX7 banks) and the CODE box's program.
#include "BoxView.h"
#include "BoxPictures.h"
#include "Capture.h"
#include "CodePanel.h"
#include "Dx7Bank.h"
#include "Module.h"
#include "SampleCache.h"
#include "Tables.h"
#include "compiler/Split.h"

#include "dsp/FmAlgorithms.h"
#include "dsp/LfoCurve.h"
#include "dsp/LfoShape.h"
#include "dsp/SamplePlayer.h"
#include "dsp/Wavetable.h"
#include "gui/IlanaLookAndFeel.h"
#include "gui/LfoSimView.h"
#include "gui/MenuLook.h"

#include <algorithm>
#include <cmath>

namespace ilm
{
using namespace IlanaTheme;

// The table as a landscape: some of its frames one behind the other, the
// one playing drawn over them in full colour.
void BoxView::paintTable (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto tint = colour();
    const auto* table = Tables::get ((int) value ("table"));
    if (table == nullptr || table->getNumFrames() <= 0) return;
    const int frames = table->getNumFrames();
    const int now = juce::jlimit (0, frames - 1, (int) std::lround (value ("pos") * (float) (frames - 1)));
    const int rows = juce::jmin (16, frames);
    const float slant = frames > 1 ? 26.0f : 0.0f, rise = frames > 1 ? r.getHeight() * 0.42f : 0.0f;
    const float waveH = r.getHeight() - rise, waveW = r.getWidth() - slant;
    auto wave = [&] (int frame, float depth) // depth: 0 = the front, 1 = the back
    {
        const float* data = table->getFrameData (0, frame);
        juce::Path p;
        constexpr int n = 110;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float) i / (float) n;
            const float v = juce::jlimit (-1.0f, 1.0f, data[juce::jlimit (0, Wavetable::frameSize - 1, (int) (t * (float) (Wavetable::frameSize - 1)))]);
            const juce::Point<float> pt (r.getX() + depth * slant + t * waveW, r.getBottom() - depth * rise - waveH * 0.5f - v * waveH * 0.46f);
            if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
        }
        return p;
    };
    for (int k = rows - 1; k >= 0; --k)
    {
        const float depth = rows > 1 ? (float) k / (float) (rows - 1) : 0.0f;
        g.setColour (tint.withAlpha (0.42f - 0.24f * depth));
        g.strokePath (wave (juce::roundToInt (depth * (float) (frames - 1)), depth), juce::PathStrokeType (1.0f));
    }
    g.setColour (tint);
    g.strokePath (wave (now, frames > 1 ? (float) now / (float) (frames - 1) : 0.0f), juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    if (frames > 1 && lod == 0)
    {
        const auto well = pictureArea();
        g.setColour (Ui::text2);
        g.setFont (font (TextSize::label, false, true));
        g.drawText (juce::String (now + 1) + " / " + juce::String (frames), well.withHeight (22.0f).withTrimmedRight (12.0f), juce::Justification::centredRight, false);
    }
}

void BoxView::paintPicture (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto tint = colour();
    if (kind->id == "dx7") { paintDx7 (g, r); return; }
    if (kind->takesFile) { paintSample (g, r); return; }
    if (kind->id == "code") { paintCode (g, r); return; }
    if (showsLevel())
    {
        // What comes out, left over right (48 dB from end to end).
        readLevels();
        for (int c = 0; c < 2; ++c)
        {
            const auto track = juce::Rectangle<float> (r.getX(), r.getCentreY() + (c == 0 ? -13.5f : 4.5f), r.getWidth(), 9.0f);
            g.setColour (juce::Colour (0xff1f232b));
            g.fillRoundedRectangle (track, 3.0f);
            if (levels[(size_t) c] <= 3) continue;
            g.setColour (tint);
            g.fillRoundedRectangle (track.withWidth (track.getWidth() * (float) levels[(size_t) c] / 200.0f), 3.0f);
        }
        return;
    }
    static const char* const ownPictures[] { "wavetable", "env", "lfo", "filter", "fm", "mseg", "notes_in" };
    if (std::find_if (std::begin (ownPictures), std::end (ownPictures), [this] (const char* k) { return kind->id == k; }) == std::end (ownPictures))
    {
        const int bank = value ("bank") > 0.5f ? 8 : 0;
        paintBoxPicture (g, r, *kind, [this, bank] (const std::string& pid)
        {
            if (kind->id == "macros" && pid.rfind ("macro", 0) == 0)
                if (auto* param = canvas.getHost().macroParam (bank + std::stoi (pid.substr (5)) - 1)) return param->getValue();
            return value (pid);
        }, tint);
        return;
    }
    juce::Path path;
    const int n = 96;
    float plotLo = 0.0f, plotHi = 1.0f;
    bool soft = false; // (a fading area under the curve)
    auto plot = [&] (const std::function<float (float)>& f, float lo, float hi)
    {
        plotLo = lo;
        plotHi = hi;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float) i / (float) n;
            const float v = juce::jlimit (lo, hi, f (t));
            const auto pt = juce::Point<float> (r.getX() + t * r.getWidth(), r.getBottom() - (v - lo) / (hi - lo) * r.getHeight());
            if (i == 0) path.startNewSubPath (pt); else path.lineTo (pt);
        }
    };

    if (kind->id == "wavetable")
    {
        paintTable (g, r);
        return;
    }
    else if (kind->id == "env")
    {
        const float a = value ("attack"), d = value ("decay"), s = value ("sustain"), rel = value ("release");
        auto shape = [] (float x) { return std::log1p (x * 20.0f); };
        // DELAY and HOLD (ilanaSynth's DAHDSR) as their own flat stretches.
        const float tdel = shape (value ("delay")), th = shape (value ("hold"));
        const float ta = shape (a), td = shape (d), tr = shape (rel), sustainHold = 0.6f;
        const float total = tdel + ta + th + td + sustainHold + tr;
        plot ([=] (float t)
        {
            float x = t * total;
            if (x < tdel) return 0.0f;
            x -= tdel;
            if (x < ta) return x / juce::jmax (1e-4f, ta);
            x -= ta;
            if (x < th) return 1.0f;
            x -= th;
            if (x < td) return 1.0f - (1.0f - s) * x / juce::jmax (1e-4f, td);
            x -= td;
            if (x < sustainHold) return s;
            return s * (1.0f - (x - sustainHold) / juce::jmax (1e-4f, tr));
        }, -0.05f, 1.08f);
        soft = true;
    }
    else if (kind->id == "lfo")
    {
        const int shape = (int) value ("shape");
        if (LfoSimShapes::isSim (shape))
        {
            // ilanaSynth's own picture of a simulated shape (it runs a copy of the simulation).
            LfoSimSettings sim;
            sim.shape = shape;
            for (int k = 0; k < LfoSimInfo::numParams; ++k) sim.p[(size_t) k] = value ("p" + std::to_string (k + 1));
            sim.axis = (int) value ("axis");
            sim.loop = value ("loop") > 0.5f;
            sim.seed = (int) value ("seed");
            sim.stereo = value ("stereo");
            const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
            simPreview.advance (sim, value ("rate"), simLastPaint > 0.0 ? juce::jlimit (0.0, 0.1, now - simLastPaint) : 0.5);
            simLastPaint = now;
            simPreview.paint (g, r, sim, tint);
            return;
        }
        float steps[16];
        for (int k = 0; k < 16; ++k) steps[k] = value ("step" + std::to_string (k + 1));
        std::vector<float> drawn;
        if (shape == LfoShapes::Draw || shape == LfoShapes::Curve)
        {
            const juce::String text (data);
            if (shape == LfoShapes::Curve && text.startsWith ("curve:"))
            {
                drawn.resize (LfoCurve::tableSize);
                LfoCurve::fromString (text.substring (6)).renderTable (drawn.data());
            }
            else if (shape == LfoShapes::Draw && text.startsWith ("draw:"))
            {
                juce::StringArray parts;
                parts.addTokens (text.substring (5), ",", "");
                for (auto& part : parts) drawn.push_back (part.getFloatValue());
            }
        }
        plot ([shape, &steps, &drawn] (float t)
        {
            const double ph = std::fmod ((double) t * 2.0, 1.0);
            if (shape == LfoShapes::SampleHold)
            {
                static const float holds[] { 0.3f, -0.7f, 0.9f, -0.2f, 0.5f, -0.9f, 0.1f, 0.7f };
                return holds[juce::jlimit (0, 7, (int) (t * 8.0f))];
            }
            if (shape == LfoShapes::Steps) return steps[juce::jlimit (0, 15, (int) (ph * 16.0))];
            if (shape == LfoShapes::Draw || shape == LfoShapes::Curve)
                return drawn.empty() ? lfoShapeValue (0, ph) : drawn[(size_t) juce::jlimit (0, (int) drawn.size() - 1, (int) (ph * (double) drawn.size()))];
            return lfoShapeValue (shape, ph);
        }, -1.15f, 1.15f);
    }
    else if (kind->id == "filter")
    {
        const auto& def = kind->params[(size_t) kind->paramIndex ("type")];
        const juce::String type = def.choices[(size_t) juce::jlimit (0, (int) def.choices.size() - 1, (int) value ("type"))];
        const float cutoff = value ("cutoff"), q = 0.7f + value ("reso") * 8.0f;
        const bool hp = type.contains ("HP") || type.contains ("High");
        const bool bp = type.contains ("BP") || type.contains ("Band");
        const bool notch = type.contains ("Notch");
        const bool comb = type.contains ("Comb");
        plot ([=] (float t)
        {
            const float f = 20.0f * std::pow (1000.0f, t);
            const float x = f / cutoff;
            float mag;
            if (comb) mag = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::twoPi * x) * (0.4f + 0.5f * (q - 0.7f) / 8.0f);
            else
            {
                const float re = 1.0f - x * x, im = x / q;
                const float den = std::sqrt (re * re + im * im);
                mag = bp ? (x / q) / den : notch ? std::abs (re) / den : hp ? x * x / den : 1.0f / den;
            }
            return juce::Decibels::gainToDecibels (juce::jmax (1e-4f, mag));
        }, -36.0f, 18.0f);
        // Frequency lines and their names, then the soft area under the curve.
        g.setFont (font (TextSize::tiny));
        for (auto& [hz, name] : { std::pair<float, const char*> { 100.0f, "100" }, { 1000.0f, "1k" }, { 10000.0f, "10k" } })
        {
            const float x = r.getX() + r.getWidth() * std::log10 (hz / 20.0f) / 3.0f;
            g.setColour (Ui::line.withAlpha (0.55f));
            g.fillRect (juce::Rectangle<float> (x, r.getY(), 1.0f, r.getHeight()));
            if (lod > 0) continue;
            g.setColour (Ui::text3);
            const bool room = x + 28.0f < r.getRight(); // (else on the line's other side)
            g.drawText (name, juce::Rectangle<float> (room ? x + 4.0f : x - 44.0f, r.getBottom() - 15.0f, 40.0f, 12.0f), room ? juce::Justification::centredLeft : juce::Justification::centredRight, false);
        }
        soft = true;
    }
    else if (kind->id == "fm")
    {
        // One cycle of the carrier's wave at these ratios and levels (feedback left out).
        const auto& algos = FmAlgorithms::all();
        const auto& algo = algos[(size_t) juce::jlimit (0, (int) algos.size() - 1, (int) value ("algorithm"))];
        const int ops = juce::jmin (algo.numOperators, 6);
        float ratio[6], level[6];
        for (int k = 0; k < 6; ++k)
        {
            ratio[k] = value ("ratio" + std::to_string (k + 1));
            level[k] = value ("level" + std::to_string (k + 1));
        }
        float norm = 0.0f;
        for (const int c : algo.carriers) norm += c < 6 ? level[c] : 0.0f;
        norm = juce::jmax (0.05f, norm);
        plot ([&] (float t)
        {
            double pm[6] {};
            float mix = 0.0f;
            for (int k = ops - 1; k >= 0; --k)
            {
                const float v = (float) std::sin (juce::MathConstants<double>::twoPi * ((double) t * ratio[k] + pm[k]));
                for (const auto& route : algo.routes)
                    if (route.first == k && route.second < 6) pm[route.second] += 2.0 * (double) (level[k] * v);
                if (std::find (algo.carriers.begin(), algo.carriers.end(), k) != algo.carriers.end()) mix += level[k] * v;
            }
            return mix / norm;
        }, -1.15f, 1.15f);
    }
    else if (kind->id == "mseg")
    {
        float levels[4], times[4], total = 0.0f;
        for (int k = 0; k < 4; ++k)
        {
            levels[k] = value ("level" + std::to_string (k + 1));
            times[k] = juce::jmax (0.01f, value ("time" + std::to_string (k + 1)));
            total += times[k];
        }
        const bool loop = value ("loop") > 0.5f;
        plot ([&] (float t)
        {
            float at = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                const float d = times[k] / total;
                if (t < at + d || k == 3)
                {
                    const float to = k < 3 ? levels[k + 1] : (loop ? levels[0] : levels[3]);
                    return levels[k] + (to - levels[k]) * juce::jlimit (0.0f, 1.0f, (t - at) / juce::jmax (1e-4f, d));
                }
                at += d;
            }
            return levels[3];
        }, -1.15f, 1.15f);
    }
    else if (kind->id == "notes_in")
    {
        // A small keyboard (two octaves) in the group's colour.
        const int whites = 14;
        const float w = r.getWidth() / (float) whites;
        // Held keys light in the box colour (every octave folds onto these two).
        auto lit = [this] (int pitchIn24)
        {
            for (int n = pitchIn24; n < 128; n += 24) if (canvas.getHost().keyHeld (n)) return true;
            return false;
        };
        static const int whitePitch[] { 0, 2, 4, 5, 7, 9, 11 };
        for (int i = 0; i < whites; ++i)
        {
            g.setColour (lit ((i / 7) * 12 + whitePitch[i % 7]) ? tint : Ui::text.withAlpha (0.85f));
            g.fillRect (juce::Rectangle<float> (r.getX() + w * (float) i + 0.5f, r.getY(), w - 1.0f, r.getHeight()));
        }
        static const int blackAfter[] { 0, 1, 3, 4, 5 };
        for (int oct = 0; oct < 2; ++oct)
            for (int b : blackAfter)
            {
                g.setColour (lit (oct * 12 + whitePitch[b] + 1) ? tint.darker (0.3f) : Ui::well);
                g.fillRect (juce::Rectangle<float> (r.getX() + w * (float) (oct * 7 + b + 1) - w * 0.3f, r.getY(), w * 0.6f, r.getHeight() * 0.6f));
            }
        return;
    }

    if (soft)
    {
        auto under = path;
        under.lineTo (r.getBottomRight());
        under.lineTo (r.getBottomLeft());
        under.closeSubPath();
        g.setGradientFill (juce::ColourGradient (tint.withAlpha (0.38f), 0.0f, r.getY(), tint.withAlpha (0.04f), 0.0f, r.getBottom(), false));
        g.fillPath (under);
    }
    g.setColour (tint);
    g.strokePath (path, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Where the modulator is now (the newest note's): a dot on the right edge.
    if (isTimerRunning())
    {
        modNow = canvas.getHost().boxMeter (id, Meter::value);
        modLive = std::abs (modNow) > 1.0e-4f;
    }
    if (modLive)
    {
        const float y = r.getBottom() - (juce::jlimit (plotLo, plotHi, modNow) - plotLo) / (plotHi - plotLo) * r.getHeight();
        g.setColour (tint.withAlpha (0.3f));
        g.fillEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre ({ r.getRight() - 5.0f, y }));
        g.setColour (juce::Colours::white);
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ r.getRight() - 5.0f, y }));
    }
}

// ---------------------------------------------------------- the CODE box
void BoxView::openCode()
{
    const int boxId = id;
    juce::Component::SafePointer<Canvas> c (&canvas); // (the panel may outlive the editor)
    auto panel = std::make_unique<CodePanel> (data.empty() ? defaultCode() : data,
                                              [c, boxId] (const std::string& text) { if (c != nullptr) c->setBoxData (boxId, text); },
                                              [c, boxId] { return c != nullptr ? c->getHost().boxStatus (boxId) : std::string(); });
    // (Inside the editor, as the menus: a window of its own opens at 1x and unscaled at 175 %.)
    auto* host = IlanaTheme::calloutParent (*this);
    juce::CallOutBox::launchAsynchronously (std::move (panel), host->getLocalArea (this, getLocalBounds()), host);
}

void BoxView::paintCode (juce::Graphics& g, juce::Rectangle<float> r)
{
    // Its status, then the program's first lines.
    const bool bad = juce::String (codeStatus).startsWith ("ERROR");
    g.setFont (font (TextSize::tiny, true));
    g.setColour (bad ? juce::Colour (0xffff6b6b) : Ui::text3);
    const juce::String shown = codeStatus.empty() ? juce::String ("CODE")
                             : bad ? juce::String (codeStatus).fromFirstOccurrenceOf ("ERROR: ", false, false)
                                   : juce::String ("COMPILED");
    g.drawText (shown, r.removeFromTop (13.0f), juce::Justification::topLeft, true);
    g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 11.0f, juce::Font::plain));
    g.setColour (Ui::text2);
    auto lines = juce::StringArray::fromLines (juce::String (data.empty() ? defaultCode() : data));
    lines.removeEmptyStrings();
    for (auto& l : lines)
    {
        if (l.trimStart().startsWith ("//")) continue;
        if (r.getHeight() < 12.0f) break;
        g.drawText (l, r.removeFromTop (12.0f), juce::Justification::topLeft, true);
    }
}

// ---------------------------------------------------------- a box's file
bool BoxView::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (! kind->takesFile || files.size() != 1) return false;
    return juce::File (files[0]).hasFileExtension (kind->id == "dx7" ? "syx" : "wav;aif;aiff;flac;ogg;mp3;sf2;sfz");
}

void BoxView::filesDropped (const juce::StringArray& files, int, int)
{
    if (isInterestedInFileDrag (files)) canvas.setBoxData (id, files[0].toStdString());
}

juce::String BoxView::fileName() const
{
    auto name = juce::String (kind->id == "dx7" ? dx7BankName (data) : boxSampleName (data));
    // One voice on its own (an imported patch): VOICE names it already.
    if (kind->id == "dx7")
        if (const auto bank = loadDx7Bank (data); bank != nullptr && bank->names.size() == 1) name = "LOAD A BANK";
    return name + juce::String (juce::CharPointer_UTF8 ("  \xe2\x96\xbe"));
}

// The VOICE menu names the bank's voices (a one-voice file: just that one).
void BoxView::fillVoiceNames()
{
    if (voiceMenu == nullptr) return;
    const auto bank = loadDx7Bank (data);
    const int selected = voiceMenu->getSelectedItemIndex();
    voiceMenu->clear (juce::dontSendNotification);
    for (int v = 0; v < 32; ++v)
    {
        const bool has = bank != nullptr && v < (int) bank->names.size();
        voiceMenu->addItem (juce::String (v + 1) + "  " + (has ? juce::String (bank->names[(size_t) v]) : juce::String ("-")), v + 1);
        voiceMenu->setItemEnabled (v + 1, has);
    }
    voiceMenu->setSelectedItemIndex (selected, juce::dontSendNotification);
}

void BoxView::dx7Menu()
{
    juce::PopupMenu m;
    for (int b = 0; b < numDx7FactoryBanks(); ++b)
    {
        const auto d = "factory:" + std::to_string (b);
        m.addItem (1 + b, dx7FactoryBankName (b), true, data == d || (data.empty() && b == 0));
    }
    m.addSeparator();
    m.addItem (100, "Load a .syx bank...");
    juce::Component::SafePointer<BoxView> safe (this);
    MenuLook::show (m, IlanaTheme::menuOptions (&fileButton), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r < 100) { safe->canvas.setBoxData (safe->id, "factory:" + std::to_string (r - 1)); return; }
        safe->chooser = std::make_unique<juce::FileChooser> ("Load a DX7 bank", juce::File(), "*.syx");
        safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile())
                safe->canvas.setBoxData (safe->id, fc.getResult().getFullPathName().toStdString());
        });
    });
}

void BoxView::fileMenu()
{
    if (kind->id == "dx7") { dx7Menu(); return; }
    juce::PopupMenu m;
    for (int f = 0; f < numFactorySamples(); ++f)
    {
        const auto d = "factory:" + std::to_string (f);
        m.addItem (1 + f, boxSampleName (d), true, data == d || (data.empty() && f == 0));
    }
    m.addSeparator();
    juce::PopupMenu captures;
    for (int c = 0; c < Capture::numSlots; ++c)
        captures.addItem (200 + c, "Capture " + juce::String (c + 1), true, data == Capture::dataForSlot (c));
    m.addSubMenu ("Play a capture", captures);
    m.addItem (100, "Load a sample, SF2 or SFZ...");
    juce::Component::SafePointer<BoxView> safe (this);
    MenuLook::show (m, IlanaTheme::menuOptions (&fileButton), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r >= 200) { safe->canvas.setBoxData (safe->id, Capture::dataForSlot (r - 200)); return; }
        if (r < 100) { safe->canvas.setBoxData (safe->id, "factory:" + std::to_string (r - 1)); return; }
        safe->chooser = std::make_unique<juce::FileChooser> ("Load a sample, SF2 or SFZ", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.sf2;*.sfz");
        safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile())
                safe->canvas.setBoxData (safe->id, fc.getResult().getFullPathName().toStdString());
        });
    });
}

// The sample as ilanaSynth draws it: min / max per column, the played range
// (START..END) bright and the rest dim; Granular marks its position and grain.
void BoxView::paintSample (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto tint = colour();
    std::string error;
    const auto sample = loadBoxSample (data, &error);
    auto plot = r.withTrimmedTop (12.0f);
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    if (sample == nullptr || sample->getNumSamples() < 2)
    {
        g.setColour (Ui::text3);
        g.drawText (error.empty() ? juce::String ("NO SAMPLE") : juce::String (error).toUpperCase(), plot, juce::Justification::centred, true);
        return;
    }
    const auto& buf = sample->buffer;
    const int cols = juce::jmax (1, (int) plot.getWidth());
    const int frames = buf.getNumSamples();
    const bool granular = kind->id == "granular";
    const float from = granular ? 0.0f : value ("sample_start"), to = granular ? 1.0f : value ("sample_end");
    const float mid = plot.getCentreY(), half = plot.getHeight() * 0.5f;
    for (int x = 0; x < cols; ++x)
    {
        const int a = (int) ((juce::int64) frames * x / cols), b = juce::jmax (a + 1, (int) ((juce::int64) frames * (x + 1) / cols));
        float lo = 0.0f, hi = 0.0f;
        for (int c = 0; c < juce::jmin (2, buf.getNumChannels()); ++c)
        {
            const auto range = juce::FloatVectorOperations::findMinAndMax (buf.getReadPointer (c, a), b - a);
            lo = juce::jmin (lo, range.getStart());
            hi = juce::jmax (hi, range.getEnd());
        }
        const float t = (float) x / (float) cols;
        g.setColour (t >= from && t <= to ? tint.withAlpha (0.85f) : Ui::text3.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (plot.getX() + (float) x, mid - hi * half, 1.0f, juce::jmax (1.0f, (hi - lo) * half)));
    }
    if (granular)
    {
        const float pos = value ("grain_pos");
        const float width = juce::jlimit (2.0f, plot.getWidth(), (float) (value ("grain_size") / 1000.0 * sample->sampleRate / frames) * plot.getWidth());
        const float x = plot.getX() + pos * plot.getWidth();
        g.setColour (tint.withAlpha (0.18f));
        g.fillRect (juce::Rectangle<float> (x, plot.getY(), width, plot.getHeight()));
        g.setColour (tint);
        g.fillRect (juce::Rectangle<float> (x - 1.0f, plot.getY(), 2.0f, plot.getHeight()));
    }
    g.setColour (Ui::text3);
    const auto zones = sample->zones.size();
    const juce::String right = zones > 0 ? juce::String ((int) zones) + " ZONES" : juce::String (frames / sample->sampleRate, 2) + " S";
    g.drawText (right, r.withHeight (11.0f), juce::Justification::topRight, false);
    g.drawText (juce::String (sample->name).toUpperCase(), r.withHeight (11.0f).withTrimmedRight (70.0f), juce::Justification::topLeft, true);
}
// The voice's algorithm as the DX7 draws it: operator stacks over the
// carriers' line, the feedback loop on its operator, each operator's level
// (OP 1-6 x its output level) as how full its square is.
void BoxView::paintDx7 (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto tint = colour();
    std::string error;
    const auto bank = loadDx7Bank (data, &error);
    g.setFont (font (TextSize::tiny, true).withKerningFactor (0.06f));
    if (bank == nullptr || bank->voices.empty())
    {
        g.setColour (Ui::text3);
        g.drawText (error.empty() ? juce::String ("NO VOICE") : juce::String (error).toUpperCase(), r, juce::Justification::centred, true);
        return;
    }
    const int v = juce::jlimit (0, (int) bank->voices.size() - 1, (int) std::lround (value ("voice")));
    const auto& voice = bank->voices[(size_t) v];
    const auto routes = Dx7::routing (voice[134]);
    g.setColour (Ui::text3);
    // (the voice's name is in the VOICE menu)
    g.drawText ("ALGORITHM " + juce::String ((int) voice[134] + 1), r.withHeight (11.0f), juce::Justification::topRight, false);

    // Rows: a carrier sits on the bottom row; each modulator one row above
    // the highest operator it drives. Columns: carriers left to right, each
    // stack above its carrier.
    std::array<int, 6> row {}, col {};
    for (int pass = 0; pass < 6; ++pass)
        for (int s = 0; s < 6; ++s)
            for (int t = 0; t < 6; ++t)
                if (routes.modulates[(size_t) s][(size_t) t] && s != t)
                    row[(size_t) s] = juce::jmax (row[(size_t) s], row[(size_t) t] + 1);
    int nextCol = 0;
    for (int k = 0; k < 6; ++k)
        if (routes.carrier[(size_t) k]) col[(size_t) k] = nextCol++;
    for (int pass = 0; pass < 6; ++pass)
        for (int s = 5; s >= 0; --s)
            if (! routes.carrier[(size_t) s])
            {
                int target = -1;
                for (int t = 0; t < 6; ++t)
                    if (routes.modulates[(size_t) s][(size_t) t] && s != t && (target < 0 || row[(size_t) t] > row[(size_t) target])) target = t;
                if (target >= 0) col[(size_t) s] = col[(size_t) target];
            }
    // Operators sharing a cell move right.
    for (int a = 0; a < 6; ++a)
        for (int b = a + 1; b < 6; ++b)
            if (row[(size_t) a] == row[(size_t) b] && col[(size_t) a] == col[(size_t) b])
            {
                col[(size_t) b] = nextCol++;
            }
    int rows = 1, cols = juce::jmax (1, nextCol);
    for (int k = 0; k < 6; ++k) rows = juce::jmax (rows, row[(size_t) k] + 1);
    auto area = r.withTrimmedTop (14.0f).reduced (4.0f, 2.0f);
    const float cell = juce::jmin (area.getWidth() / (float) cols, area.getHeight() / (float) rows);
    const float sq = juce::jmin (24.0f, cell * 0.8f);
    const float x0 = area.getCentreX() - cell * (float) cols * 0.5f;
    auto centre = [&] (int k)
    {
        return juce::Point<float> (x0 + cell * ((float) col[(size_t) k] + 0.5f), area.getBottom() - cell * ((float) row[(size_t) k] + 0.5f));
    };
    g.setColour (Ui::text3.withAlpha (0.6f));
    for (int s = 0; s < 6; ++s)
        for (int t = 0; t < 6; ++t)
            if (routes.modulates[(size_t) s][(size_t) t] && s != t)
                g.drawLine (juce::Line<float> (centre (s), centre (t)), 1.5f);
    for (int k = 0; k < 6; ++k)
    {
        const auto c = centre (k);
        const auto box = juce::Rectangle<float> (sq, sq).withCentre (c);
        const float level = juce::jlimit (0.0f, 1.0f, (float) Dx7::op (voice, k + 1)[16] / 99.0f * 2.0f * value ("op" + std::to_string (k + 1)));
        g.setColour (Ui::bg);
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (tint.withAlpha (routes.carrier[(size_t) k] ? 0.55f : 0.3f));
        g.fillRoundedRectangle (box.withTrimmedTop (box.getHeight() * (1.0f - juce::jmin (1.0f, level))), 3.0f);
        g.setColour (routes.carrier[(size_t) k] ? tint : Ui::text2);
        g.drawRoundedRectangle (box, 3.0f, 1.3f);
        g.drawText (juce::String (k + 1), box, juce::Justification::centred, false);
        if (k == routes.feedbackOp && voice[135] > 0)
        {
            juce::Path loop;
            loop.startNewSubPath (box.getRight(), c.y);
            loop.cubicTo (box.getRight() + sq * 0.6f, c.y, box.getRight() + sq * 0.6f, box.getY() - sq * 0.4f, c.x, box.getY());
            g.strokePath (loop, juce::PathStrokeType (1.3f));
        }
    }
    g.setColour (tint.withAlpha (0.5f));
    g.drawLine (area.getX(), area.getBottom() + 1.0f, area.getRight(), area.getBottom() + 1.0f, 1.0f);
}
} // namespace ilm
