// ilanaModule: the pictures of the boxes that had none (ilana 2026-12-07:
// "all ilanamodules need visualizations, similar to the og synth"). Each is
// drawn from the box's knobs, in ilanaSynth's display style (DisplayStyle.h:
// the trace, its soft area, quiet grid lines, a caption). The effect boxes
// use ilanaSynth's own FX pictures instead (BoxView, FxDisplay).
#include "BoxPictures.h"
#include "Capture.h"
#include "dsp/SamplePlayer.h"

#include "Tables.h"

#include "dsp/BodyTuning.h"
#include "dsp/Wavetable.h"
#include "dsp/WavetableOscillator.h"
#include "dsp/ModalEngineParts.h"
#include "dsp/LfoShape.h"
#include "dsp/VectorShape.h"
#include "gui/DisplayStyle.h"
#include "gui/IlanaLookAndFeel.h"

#include <cmath>

namespace ilm
{
const std::vector<std::string>& cachedTableNames()
{
    static std::vector<std::string> names;
    static int builtFor = -1;
    if (const int c = Tables::count(); c != builtFor || names.empty()) { names = Tables::names(); builtFor = c; }
    return names;
}

using namespace IlanaTheme;

namespace
{
constexpr float twoPi = juce::MathConstants<float>::twoPi;

struct Plot
{
    juce::Graphics& g;
    juce::Rectangle<float> r;
    juce::Colour tint;

    // A curve y = f(t), t in 0..1 across, y from lo (bottom) to hi (top).
    juce::Path curve (const std::function<float (float)>& f, float lo, float hi, int n = 120) const
    {
        juce::Path p;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float) i / (float) n;
            const auto pt = at (t, juce::jlimit (lo, hi, f (t)), lo, hi);
            if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
        }
        return p;
    }
    juce::Point<float> at (float t, float v, float lo, float hi) const
    {
        return { r.getX() + t * r.getWidth(), r.getBottom() - (v - lo) / (hi - lo) * r.getHeight() };
    }
    void trace (const juce::Path& p, float baseY, juce::Colour c) const
    {
        IlanaTrace::paintArea (g, p, c, baseY, r.getX(), r.getRight());
        IlanaTrace::paintTrace (g, p, c);
    }
    void line (const juce::Path& p, juce::Colour c, float w = 1.5f) const
    {
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (w, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    void hline (float v, float lo, float hi) const
    {
        g.setColour (Ui::line);
        const float y = at (0, v, lo, hi).y;
        g.fillRect (juce::Rectangle<float> (r.getX(), y, r.getWidth(), 1.0f));
    }
    void caption (const juce::String& left, const juce::String& right = {}) const
    {
        // Above the plot (the picture's top 12 px are the caption's).
        const auto f = font (TextSize::tiny, true).withKerningFactor (0.06f);
        g.setFont (f);
        g.setColour (Ui::text3);
        auto row = juce::Rectangle<float> (r.getX(), r.getY() - 12.0f, r.getWidth(), 11.0f);
        if (right.isNotEmpty())
        {
            const auto w = (float) juce::GlyphArrangement::getStringWidthInt (f, right) + 2.0f;
            g.drawText (right, row.removeFromRight (w), juce::Justification::topRight, false);
            row.removeFromRight (6.0f);
        }
        g.drawText (left, row, juce::Justification::topLeft, true);
    }
    void bar (float t0, float t1, float v, float lo, float hi, juce::Colour c) const
    {
        const auto top = at (t0, v, lo, hi), base = at (t1, juce::jlimit (lo, hi, 0.0f), lo, hi);
        g.setColour (c);
        auto box = juce::Rectangle<float> (top, base);
        if (box.getWidth() > 4.0f) box = box.reduced (1.0f, 0.0f);
        else box = box.withSizeKeepingCentre (juce::jmax (2.5f, box.getWidth()), box.getHeight());
        g.fillRoundedRectangle (box, 1.0f);
    }
};

juce::String noteName (int key)
{
    static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::String (names[((key % 12) + 12) % 12]) + juce::String (key / 12 - 2);
}

// The folder's transfer (dsp/WestCoast.h: cascaded sine folds) for the picture.
float fold (float x, float amount, float symmetry, int stages)
{
    float y = x + symmetry * 0.5f;
    const float g = 1.0f + amount * 6.0f;
    for (int s = 0; s < stages; ++s) y = std::sin (juce::MathConstants<float>::halfPi * g * y / (float) (s + 1) * (s == 0 ? 1.0f : 1.6f));
    return y;
}
} // namespace

bool paintBoxPicture (juce::Graphics& g, juce::Rectangle<float> r, const KindDef& kind,
                      const std::function<float (const std::string&)>& value, juce::Colour tint)
{
    const Plot p { g, r.withTrimmedTop (12.0f), tint };
    const Plot full { g, r, tint };
    const auto& id = kind.id;
    auto choiceName = [&] (const char* param)
    {
        const int i = kind.paramIndex (param);
        if (i < 0) return juce::String();
        const auto& def = kind.params[(size_t) i];
        const int c = juce::jlimit (0, (int) def.choices.size() - 1, (int) std::lround (value (param) - def.min));
        return def.choices.empty() ? juce::String() : juce::String (def.choices[(size_t) c]).toUpperCase();
    };

    if (id == "sub")
    {
        // Two cycles of the wave (an octave or two under the note), COLOUR's tanh drive on it.
        const int shape = (int) value ("shape");
        const float colour = value ("colour"), level = value ("level");
        const float drive = 1.0f + 6.0f * colour;
        p.hline (0.0f, -1.1f, 1.1f);
        p.trace (p.curve ([=] (float t)
        {
            const float ph = std::fmod (t * 2.0f, 1.0f);
            const float w = shape == 0 ? std::sin (juce::MathConstants<float>::twoPi * ph) : shape == 1 ? (ph < 0.5f ? 1.0f : -1.0f) : 1.0f - 2.0f * ph;
            return (colour > 0.0005f ? std::tanh (w * drive) / std::tanh (drive) : w) * juce::jmax (0.15f, level);
        }, -1.1f, 1.1f), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption (choiceName ("shape") + " " + choiceName ("octave") + " OCT", juce::String (juce::roundToInt (level * 100.0f)) + " %");
        return true;
    }
    if (id == "noise")
    {
        // The colour's spectrum: white flat, pink -3 dB / oct, brown -6, blue +3, violet +6, grey a dip; TONE a low-pass.
        const int type = (int) value ("type");
        static const float slopes[] { 0.0f, -3.0f, -6.0f, 3.0f, 6.0f, 0.0f };
        const float slope = slopes[juce::jlimit (0, 5, type)];
        const float cutoff = 200.0f * std::pow (100.0f, juce::jlimit (0.0f, 1.0f, value ("colour")));
        p.trace (p.curve ([=] (float t)
        {
            const float f = 20.0f * std::pow (1000.0f, t);
            float db = slope * std::log2 (f / 1000.0f);
            if (type == 5) db -= 9.0f * std::exp (-std::pow (std::log2 (f / 3000.0f), 2.0f));
            if (value ("colour") < 0.999f) db -= 10.0f * std::log10 (1.0f + (f / cutoff) * (f / cutoff));
            return juce::jlimit (-36.0f, 18.0f, db);
        }, -36.0f, 18.0f), p.at (0, -36.0f, -36.0f, 18.0f).y, tint);
        p.caption (choiceName ("type") + " NOISE", juce::String (juce::roundToInt (value ("level") * 100.0f)) + " %");
        return true;
    }
    if (id == "ring")
    {
        // The carrier (a sine) times 1 - amount + amount * a slower sine: ring at 100 %.
        const float amount = juce::jlimit (0.0f, 1.0f, value ("amount"));
        p.hline (0.0f, -1.1f, 1.1f);
        p.trace (p.curve ([amount] (float t)
        {
            const float carrier = std::sin (juce::MathConstants<float>::twoPi * 8.0f * t);
            const float mod = std::sin (juce::MathConstants<float>::twoPi * 1.0f * t);
            return carrier * (1.0f - amount + amount * mod);
        }, -1.1f, 1.1f), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption ("RING", juce::String (juce::roundToInt (amount * 100.0f)) + " %");
        return true;
    }
    if (id == "mod_shaper")
    {
        // In (x) to out (y) after polarity and curve; the drawn remap shows in the curve editor.
        const int polarity = (int) value ("polarity");
        const bool bipolarSource = (int) value ("source") == 1;
        const float curve = value ("curve");
        const float exponent = std::exp2 (curve * 3.0f);
        p.hline (0.0f, -1.1f, 1.1f);
        p.trace (p.curve ([=] (float t)
        {
            float v = bipolarSource ? t * 2.0f - 1.0f : t;
            if ((polarity == 1 || polarity == 3) && bipolarSource) v = 0.5f * (v + 1.0f);
            else if (polarity == 2 && ! bipolarSource) v = 2.0f * v - 1.0f;
            if (curve != 0.0f) v = v >= 0.0f ? std::pow (v, exponent) : -std::pow (-v, exponent);
            return polarity == 3 ? -v : v;
        }, -1.1f, 1.1f), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption (choiceName ("polarity"), choiceName ("source"));
        return true;
    }
    if (id == "fm_op")
    {
        // One cycle of the operator, bent by its own feedback (the DX7 look).
        const float level = value ("level"), fb = value ("feedback");
        p.trace (p.curve ([=] (float t)
        {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) s = std::sin (juce::MathConstants<float>::twoPi * t + 1.5f * fb * s); // settle the feedback
            return s * juce::jmax (0.05f, level);
        }, -1.1f, 1.1f), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption ("x" + juce::String (value ("ratio"), 2), fb > 0.0f ? "FB " + juce::String (juce::roundToInt (fb * 100.0f)) + "%" : juce::String());
        return true;
    }
    if (id == "wt_table")
    {
        // The table's first frame, as the Wavetable box draws it.
        const int ti = (int) value ("table");
        const auto& names = cachedTableNames();
        p.hline (0.0f, -1.1f, 1.1f);
        if (const auto* table = Tables::get (ti); table != nullptr && table->getNumFrames() > 0)
        {
            const float* data = table->getFrameData (0, 0);
            p.trace (p.curve ([data] (float t) { return data[juce::jlimit (0, Wavetable::frameSize - 1, (int) (t * (float) (Wavetable::frameSize - 1)))]; }, -1.1f, 1.1f),
                     p.at (0, 0, -1.1f, 1.1f).y, tint);
        }
        // (Left captions only: the output's port label sits on the right.)
        p.caption ((ti >= 0 && ti < (int) names.size() ? juce::String (names[(size_t) ti]).toUpperCase() : juce::String ("TABLE"))
                   + "  " + juce::String (Tables::get (ti) != nullptr ? Tables::get (ti)->getNumFrames() : 0) + " FR");
        return true;
    }
    if (id == "wt_spectral")
    {
        // The harmonics, leaning as the amount turns (a sketch of a spectral warp).
        const float amount = value ("amount");
        const int bars = 16;
        for (int h = 0; h < bars; ++h)
        {
            const float t0 = (float) h / (float) bars, t1 = (float) (h + 1) / (float) bars;
            const float plain = 1.0f / (float) (h + 1);
            const float bent = std::pow (plain, 1.0f - 0.8f * amount) * (0.6f + 0.4f * std::sin ((float) h * (1.0f + 3.0f * amount)));
            p.bar (t0, t1, juce::jlimit (0.02f, 1.0f, std::abs (bent)), 0.0f, 1.0f, tint.withAlpha (0.85f));
        }
        p.caption (choiceName ("mode") + "  " + juce::String (juce::roundToInt (amount * 100.0f)) + " %" + (value ("blend") > 0.5f ? "  BLEND" : ""));
        return true;
    }
    if (id == "wt_phase")
    {
        // Two cycles of the phase ramp.
        p.trace (p.curve ([] (float t) { return std::fmod (t * 2.0f, 1.0f); }, -0.05f, 1.05f), p.at (0, 0, -0.05f, 1.05f).y, tint);
        const float semis = value ("oct") * 12.0f + value ("semi");
        p.caption ("x" + juce::String (value ("ratio"), 2) + "  " + (semis >= 0.0f ? "+" : "") + juce::String (juce::roundToInt (semis)) + " ST");
        return true;
    }
    if (id == "wt_warp")
    {
        // The warp's phase in -> phase out, ilanaSynth's own maths (and its gain as the area).
        const int choice = (int) value ("mode");
        const int mode = Warp::modeForStageTwoChoice (choice);
        const float amount = value ("amount");
        p.line (p.curve ([] (float t) { return t; }, -0.05f, 1.05f), Ui::line, 1.0f);
        p.trace (p.curve ([=] (float t)
        {
            if (mode == Warp::Off || amount <= 0.0f) return t;
            bool silent = false;
            float gain = 1.0f;
            const auto out = WavetableOscillator::applyStage (mode, amount, (double) t, silent, gain);
            return silent ? 0.0f : (float) out;
        }, -0.05f, 1.05f, 240), p.at (0, 0, -0.05f, 1.05f).y, tint);
        p.caption (choiceName ("mode") + "  " + juce::String (juce::roundToInt (amount * 100.0f)) + " %");
        return true;
    }
    if (id == "wt_read")
    {
        // Where the read sits in the table, and its level.
        const float pos = value ("pos"), level = value ("level");
        p.bar (0.0f, 1.0f, 1.0f, 0.0f, 1.0f, Ui::line);
        g.setColour (tint.withAlpha (0.85f));
        const float x = p.r.getX() + pos * p.r.getWidth();
        g.fillRoundedRectangle (juce::Rectangle<float> (x - 2.0f, p.r.getY(), 4.0f, p.r.getHeight()), 2.0f);
        g.setColour (tint.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (p.r.getX(), p.r.getBottom() - 4.0f, p.r.getWidth() * level, 4.0f));
        p.caption ("FRAME " + juce::String (juce::roundToInt (pos * 100.0f)) + " %  LEVEL " + juce::String (juce::roundToInt (level * 100.0f)) + " %");
        return true;
    }
    // ---- the parts of a split Envelope, LFO, MSEG, WEST and Sequencer
    // (left captions only: the output ports' labels sit on the right).
    if (id == "env_stage")
    {
        // The stage: a ramp from where it starts to its LEVEL (curved), or a hold.
        const bool hold = value ("mode") > 0.5f;
        const float level = value ("level"), k = -juce::jlimit (-1.0f, 1.0f, value ("curve")) * 5.0f;
        const float from = level >= 0.5f ? 0.0f : 1.0f;
        auto shape = [k] (float q) { return std::abs (k) < 1.0e-6f ? q : std::expm1 (k * q) / std::expm1 (k); };
        p.hline (0.0f, -1.1f, 1.1f);
        p.trace (p.curve ([=] (float t)
        {
            if (hold) return level;
            const float q = juce::jlimit (0.0f, 1.0f, t * 1.25f);
            return level >= from ? from + (level - from) * shape (q) : level + (from - level) * shape (1.0f - q);
        }, -1.1f, 1.1f), p.at (0, 0, -1.1f, 1.1f).y, tint);
        const float time = value ("time");
        p.caption ((hold ? "HOLD " : "RAMP ") + (time < 1.0f ? juce::String (juce::roundToInt (time * 1000.0f)) + " MS" : juce::String (time, 2) + " S") + "  ON " + choiceName ("start"));
        return true;
    }
    if (id == "env_vel")
    {
        // Velocity in, how loud out.
        const float a = value ("amount");
        p.trace (p.curve ([a] (float t) { return 1.0f - a + a * t; }, -0.05f, 1.05f), p.at (0, 0, -0.05f, 1.05f).y, tint);
        p.caption ("VELOCITY " + juce::String (juce::roundToInt (a * 100.0f)) + " %");
        return true;
    }
    if (id == "clock")
    {
        // Its phase over two cycles (one cycle and a stop in ONE SHOT).
        const bool once = value ("oneshot") > 0.5f;
        const float start = value ("phase");
        p.trace (p.curve ([=] (float t)
        {
            const float ph = start + t * 2.0f;
            return once ? juce::jmin (1.0f, ph) : ph - std::floor (ph);
        }, -0.05f, 1.05f, 240), p.at (0, 0, -0.05f, 1.05f).y, tint);
        p.caption ((value ("sync") > 0.5f ? choiceName ("div") : juce::String (value ("rate"), 2) + " HZ") + (once ? "  ONE SHOT" : ""));
        return true;
    }
    if (id == "lfo_shape")
    {
        // One cycle of the shape (a Table shows as a sine here: its drawing lives in the part's data).
        const int shape = (int) value ("shape");
        p.hline (0.0f, -1.1f, 1.1f);
        if (shape == 6)
            for (int s = 0; s < 16; ++s)
                p.bar ((float) s / 16.0f + 0.006f, (float) (s + 1) / 16.0f - 0.006f, value ("step" + std::to_string (s + 1)), -1.1f, 1.1f, tint.withAlpha (0.85f));
        else
            p.trace (p.curve ([=] (float t)
            {
                if (shape == 5) return std::sin (std::floor (t * 6.0f) * 2.3f) * 0.8f; // S&H: random levels
                return lfoShapeValue (shape <= 4 ? shape : 0, (double) t);
            }, -1.1f, 1.1f, 240), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption (choiceName ("shape") + (value ("smooth") > 0.0f ? "  SMOOTH" : ""));
        return true;
    }
    if (id == "mseg_points")
    {
        // The four breakpoints joined by lines, each segment its share of the cycle.
        float levels[4], times[4], total = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            levels[i] = juce::jlimit (-1.0f, 1.0f, value ("level" + std::to_string (i + 1)));
            times[i] = juce::jmax (0.01f, value ("time" + std::to_string (i + 1)));
            total += times[i];
        }
        const bool hold = value ("hold") > 0.5f;
        p.hline (0.0f, -1.1f, 1.1f);
        p.trace (p.curve ([=] (float t)
        {
            float cum = 0.0f;
            for (int i = 0; i < 4; ++i)
            {
                const float d = times[i] / total;
                if (t < cum + d || i == 3)
                {
                    const float to = i < 3 ? levels[i + 1] : (hold ? levels[3] : levels[0]);
                    return levels[i] + (to - levels[i]) * juce::jlimit (0.0f, 1.0f, d > 0.0001f ? (t - cum) / d : 0.0f);
                }
                cum += d;
            }
            return levels[3];
        }, -1.1f, 1.1f, 240), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption (hold ? "BREAKPOINTS  HOLD LAST" : "BREAKPOINTS  LOOP");
        return true;
    }
    if (id == "west_fold")
    {
        const float amt = value ("fold"), sym = value ("symmetry");
        const int stages = (int) value ("stages");
        p.hline (0.0f, -1.1f, 1.1f);
        p.trace (p.curve ([=] (float t) { return fold (t * 2.0f - 1.0f, amt, sym, stages); }, -1.1f, 1.1f), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption ("FOLD " + juce::String (juce::roundToInt (amt * 100.0f)) + " %  " + juce::String (stages) + " STAGES");
        return true;
    }
    if (id == "west_vactrol")
    {
        // The cell's light after a strike: a quick rise, a fall that slows as it darkens.
        const float decay = value ("decay"), open = value ("open"), strike = value ("strike");
        p.trace (p.curve ([=] (float t)
        {
            const float sec = t * 1.2f;
            const float lit = strike * (sec < 0.012f ? sec / 0.012f : std::exp (-(sec - 0.012f) / (0.2f * decay) * (1.0f + 0.5f * sec)));
            return juce::jmax (open, lit);
        }, -0.05f, 1.05f), p.at (0, 0, -0.05f, 1.05f).y, tint);
        p.caption ("DECAY x" + juce::String (decay, 2) + (open > 0.0f ? "  OPEN " + juce::String (juce::roundToInt (open * 100.0f)) + " %" : juce::String()));
        return true;
    }
    if (id == "west_lpg")
    {
        // Level in -> cutoff (log, 30 Hz..18 kHz) and gain (level^2.8, dimmer).
        const int mode = (int) value ("mode");
        if (mode != 2)
            p.trace (p.curve ([] (float t) { return std::sqrt (t); }, -0.05f, 1.05f), p.at (0, 0, -0.05f, 1.05f).y, tint);
        if (mode != 1)
            p.line (p.curve ([] (float t) { return std::pow (t, 2.8f); }, -0.05f, 1.05f), tint.withAlpha (mode == 2 ? 1.0f : 0.5f), mode == 2 ? 2.0f : 1.5f);
        p.caption (choiceName ("mode") + "  RES " + juce::String (juce::roundToInt (value ("resonance") * 100.0f)) + " %");
        return true;
    }
    if (id == "step_clock")
    {
        // The steps' gates over one bar of eight, odd steps swung late.
        const float gate = value ("gate"), swing = value ("swing");
        for (int s = 0; s < 8; ++s)
        {
            const float start = (float) s + ((s & 1) != 0 ? swing : 0.0f);
            p.bar (start / 8.0f, juce::jmin (1.0f, (start + gate) / 8.0f), 1.0f, 0.0f, 1.2f, tint.withAlpha (0.85f));
        }
        p.caption (choiceName ("rate") + "  " + juce::String ((int) value ("steps")) + " STEPS");
        return true;
    }
    if (id == "seq_steps")
    {
        for (int s = 0; s < 16; ++s)
        {
            const float v = value ("step" + std::to_string (s + 1));
            p.bar ((float) s / 16.0f + 0.006f, (float) (s + 1) / 16.0f - 0.006f, v == 0.0f ? 0.8f : v, -24.0f, 24.0f, tint.withAlpha (0.85f));
        }
        p.caption ("PITCH PER STEP");
        return true;
    }
    if (id == "seq_chance")
    {
        // Sixteen steps, each kept at CHANCE (a fixed draw, for the look).
        const float chance = value ("chance");
        for (int s = 0; s < 16; ++s)
        {
            const float draw = 0.5f + 0.5f * std::sin ((float) s * 12.9898f) * 0.999f;
            const bool kept = std::abs (draw) < chance;
            p.bar ((float) s / 16.0f + 0.01f, (float) (s + 1) / 16.0f - 0.01f, 1.0f, 0.0f, 1.2f, kept ? tint.withAlpha (0.85f) : Ui::line);
        }
        p.caption ("CHANCE " + juce::String (juce::roundToInt (chance * 100.0f)) + " %");
        return true;
    }
    if (id == "cv_notes")
    {
        g.setColour (tint);
        g.setFont (font (TextSize::large, true));
        g.drawText ("ROOT " + noteName ((int) value ("root")), p.r, juce::Justification::centred, false);
        p.caption ("GATE + PITCH -> NOTES");
        return true;
    }
    if (id == "vca")
    {
        // In to out: a line whose slope is the gain.
        const float gain = value ("gain");
        p.hline (0.0f, -1.1f, 1.1f);
        p.trace (p.curve ([gain] (float t) { return (t * 2.0f - 1.0f) * gain; }, -1.1f, 1.1f), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption ("IN / OUT", juce::String (juce::roundToInt (gain * 100.0f)) + " %");
        return true;
    }
    if (id == "mix" || id == "macros")
    {
        const bool macros = id == "macros";
        const int n = macros ? 8 : 4;
        for (int i = 0; i < n; ++i)
        {
            const float v = value ((macros ? "macro" : "level") + std::to_string (i + 1));
            const float t0 = (float) i / (float) n, t1 = (float) (i + 1) / (float) n;
            p.bar (t0 + 0.02f, t1 - 0.02f, 1.0f, 0.0f, 1.0f, Ui::line);
            p.bar (t0 + 0.02f, t1 - 0.02f, juce::jmax (0.02f, v), 0.0f, 1.0f, tint.withAlpha (0.85f));
        }
        p.caption (macros ? "MACROS " + choiceName ("bank") : juce::String ("LEVELS"));
        return true;
    }
    if (id == "out")
    {
        const float level = value ("level");
        p.bar (0.0f, 1.0f, 1.0f, 0.0f, 1.0f, Ui::line);
        g.setColour (tint.withAlpha (0.85f));
        const auto meter = juce::Rectangle<float> (p.r.getX(), p.r.getCentreY() - 6.0f, p.r.getWidth() * level, 12.0f);
        g.fillRoundedRectangle (meter, 3.0f);
        p.caption ("TO " + choiceName ("bus"), juce::String (juce::Decibels::toString (juce::Decibels::gainToDecibels (level), 1)));
        return true;
    }
    if (id == "midi_out")
    {
        g.setColour (tint);
        g.setFont (font (TextSize::large, true));
        g.drawText ("CH " + juce::String ((int) value ("channel")), r, juce::Justification::centred, false);
        p.caption ("MIDI OUT");
        return true;
    }
    if (id == "seq")
    {
        // The steps as bars around ROOT; past STEPS dimmed.
        const int steps = (int) value ("steps");
        for (int s = 0; s < 16; ++s)
        {
            const float v = value ("step" + std::to_string (s + 1));
            const float t0 = (float) s / 16.0f, t1 = (float) (s + 1) / 16.0f;
            p.bar (t0 + 0.006f, t1 - 0.006f, v == 0.0f ? 0.8f : v, -24.0f, 24.0f, tint.withAlpha (s < steps ? 0.85f : 0.2f));
        }
        p.caption ("STEPS", "ROOT " + noteName ((int) value ("root")));
        return true;
    }
    if (id == "arp")
    {
        // The step velocities as bars; past STEPS dimmed (ilanaSynth's ARP lanes).
        const int steps = (int) value ("steps");
        for (int s = 0; s < 16; ++s)
        {
            const float v = value ("vel" + std::to_string (s + 1));
            const float t0 = (float) s / 16.0f, t1 = (float) (s + 1) / 16.0f;
            p.bar (t0 + 0.006f, t1 - 0.006f, v, 0.0f, 127.0f, tint.withAlpha (s < steps ? 0.85f : 0.2f));
        }
        p.caption (choiceName ("pattern").toUpperCase(), choiceName ("div") + " x" + juce::String ((int) value ("octaves")));
        return true;
    }
    if (id == "drift")
    {
        // A slow random walk (a fixed seed), scaled by AMOUNT.
        const float amount = value ("amount");
        p.hline (0.0f, -1.1f, 1.1f);
        p.trace (p.curve ([=] (float t)
        {
            const float w = 0.55f * std::sin (t * 7.1f + 0.4f) + 0.3f * std::sin (t * 17.3f + 1.9f) + 0.15f * std::sin (t * 41.0f);
            return w * juce::jmax (0.08f, amount);
        }, -1.1f, 1.1f, 160), p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption ("DRIFT", juce::String (juce::roundToInt (amount * 100.0f)) + " %");
        return true;
    }
    if (id == "vector")
    {
        // The pad: the shape's corners joined, the PATH points, the X/Y dot.
        const int shape = juce::jlimit (0, VectorShape::numShapes - 1, (int) value ("shape"));
        const auto box = full.r.withTrimmedTop (12.0f).reduced (4.0f);
        const float side = juce::jmin (box.getWidth(), box.getHeight());
        const auto pad = box.withSizeKeepingCentre (side, side);
        auto at = [&] (float x, float y) { return juce::Point<float> (pad.getX() + x * side, pad.getBottom() - y * side); };
        const auto corners = VectorShape::corners (shape);
        const auto ring = VectorShape::ring (shape);
        const int n = VectorShape::cornerCount (shape);
        juce::Path edge;
        for (int k = 0; k < n; ++k)
        {
            const auto c = corners[(size_t) ring[(size_t) k]];
            if (k == 0) edge.startNewSubPath (at (c.x, c.y)); else edge.lineTo (at (c.x, c.y));
        }
        if (n > 2) edge.closeSubPath();
        p.line (edge, Ui::line, 1.2f);
        if (value ("path") > 0.5f)
        {
            juce::Path route;
            for (int k = 1; k <= 8; ++k)
            {
                const auto pt = at (value ("px" + std::to_string (k)), value ("py" + std::to_string (k)));
                if (k == 1) route.startNewSubPath (pt); else route.lineTo (pt);
            }
            route.closeSubPath();
            p.line (route, tint.withAlpha (0.45f), 1.0f);
            // The 8 points: handles to drag, numbered.
            g.setFont (font (TextSize::tiny, true));
            for (int k = 1; k <= 8; ++k)
            {
                const auto pt = at (value ("px" + std::to_string (k)), value ("py" + std::to_string (k)));
                g.setColour (Ui::well);
                g.fillEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre (pt));
                g.setColour (tint.withAlpha (0.8f));
                g.drawEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (pt), 1.2f);
                g.drawText (juce::String (k), juce::Rectangle<float> (14.0f, 14.0f).withCentre (pt), juce::Justification::centred, false);
            }
        }
        for (int k = 0; k < n; ++k)
        {
            g.setColour (tint.withAlpha (0.6f));
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (at (corners[(size_t) k].x, corners[(size_t) k].y)));
        }
        g.setColour (tint);
        g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (at (value ("x"), value ("y"))));
        p.caption (choiceName ("shape"), value ("path") > 0.5f ? "PATH" : juce::String());
        return true;
    }
    if (id == "spray")
    {
        // The played key and its sprayed notes fanned out over RANGE (fixed pattern).
        const int count = juce::jmax (1, (int) value ("count")), range = juce::jmax (1, (int) value ("range"));
        const int dir = (int) value ("direction");
        const bool on = value ("spray") > 0.5f;
        p.hline (0.0f, -1.1f, 1.1f);
        g.setColour (tint);
        g.fillRoundedRectangle (juce::Rectangle<float> (10.0f, 4.0f).withCentre (p.at (0.08f, 0.0f, -1.1f, 1.1f)), 1.5f);
        for (int k = 0; k < (on ? count : 0); ++k)
        {
            const float u = std::fmod (0.37f + (float) k * 0.618f, 1.0f);
            const float off = dir == 0 ? u : dir == 1 ? -u : 2.0f * u - 1.0f;
            const float t = 0.2f + 0.75f * ((float) k + 0.5f) / (float) count;
            g.setColour (tint.withAlpha (0.75f));
            g.fillRoundedRectangle (juce::Rectangle<float> (8.0f, 4.0f).withCentre (p.at (t, off, -1.1f, 1.1f)), 1.5f);
        }
        p.caption (on ? juce::String (count) + " NOTES" : juce::String ("OFF"), "+/-" + juce::String (range) + " ST");
        return true;
    }
    if (id == "euclid")
    {
        // The ring of steps, hits lit (as the trance gate's EUCLID).
        const int steps = juce::jmax (1, (int) value ("steps")), pulses = (int) value ("pulses"), rotate = (int) value ("rotate");
        const auto c = r.getCentre().translated (0.0f, 4.0f);
        const float radius = juce::jmin (r.getWidth(), r.getHeight() - 8.0f) * 0.42f;
        for (int s = 0; s < steps; ++s)
        {
            const int i = ((s - rotate) % steps + steps) % steps;
            const bool hit = pulses > 0 && (i * juce::jmin (pulses, steps)) % steps < juce::jmin (pulses, steps);
            const float a = twoPi * (float) s / (float) steps - juce::MathConstants<float>::halfPi;
            const auto pt = c.translated (std::cos (a) * radius, std::sin (a) * radius);
            g.setColour (hit ? tint : Ui::line);
            g.fillEllipse (juce::Rectangle<float> (hit ? 7.0f : 5.0f, hit ? 7.0f : 5.0f).withCentre (pt));
        }
        p.caption (juce::String (pulses) + " IN " + juce::String (steps), noteName ((int) value ("note")));
        return true;
    }
    if (id == "string" || id == "epiano" || id == "modal")
    {
        // ilanaSynth's Physical picture, still: the string from nut to bridge,
        // its first modes ghosted behind it (fewer and duller with DAMP), its
        // shape plucked at the strike point, its sway shorter with DECAY.
        const float decay = value ("string_decay"), damp = value ("string_damp");
        const float strike = kind.paramIndex ("string_excite_pos") >= 0 ? juce::jlimit (0.04f, 0.96f, 0.08f + 0.84f * value ("string_excite_pos")) : 0.12f;
        const float lo = -1.15f, hi = 1.15f;
        for (int m = 1; m <= 3; ++m)
            p.line (p.curve ([=] (float t) { return std::sin (juce::MathConstants<float>::pi * (float) m * t) * (0.95f - 0.22f * (float) m); }, lo, hi),
                    tint.withAlpha (0.16f), 1.0f);
        const int modes = juce::jlimit (2, 14, (int) (14.0f * (1.0f - 0.8f * damp)));
        const float sway = 0.35f + 0.6f * decay;
        auto shape = [=] (float t)
        {
            float y = 0.0f;
            for (int m = 1; m <= modes; ++m)
            {
                const float k = (float) m;
                y += std::sin (juce::MathConstants<float>::pi * k * strike) * std::sin (juce::MathConstants<float>::pi * k * t) / (k * k);
            }
            const float peak = 4.9348f * strike * (1.0f - strike); // the sum at the strike point, all modes (pi^2/2 s(1-s))
            return y / juce::jmax (0.05f, peak) * sway * 0.9f;
        };
        p.hline (0.0f, lo, hi);
        p.trace (p.curve (shape, lo, hi), p.at (0, 0, lo, hi).y, tint);
        const auto dot = p.at (strike, shape (strike), lo, hi);
        g.setColour (tint);
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (dot));
        g.setColour (Ui::text3);
        g.fillRect (juce::Rectangle<float> (p.r.getX(), p.at (0, 0, lo, hi).y - 5.0f, 2.0f, 10.0f));
        g.fillRect (juce::Rectangle<float> (p.r.getRight() - 2.0f, p.at (0, 0, lo, hi).y - 5.0f, 2.0f, 10.0f));
        p.caption (choiceName ("excite"), "DECAY " + juce::String (juce::roundToInt (decay * 100.0f)) + " %");
        return true;
    }
    if (id == "me_room")
    {
        // The split Modal Engine's room: its four lines' decay (38.9 dB/s low,
        // 159.5 dB/s at 4 kHz), low and high.
        const float lo = -1.0f, hi = 1.0f;
        auto decay = [] (float dbPerSecond) { return [dbPerSecond] (float x) { return std::pow (10.0f, -dbPerSecond * x * 0.6f / 20.0f) * 1.8f - 0.9f; }; };
        p.hline (-0.9f, lo, hi);
        p.trace (p.curve (decay (159.5f), lo, hi), p.at (0, -0.9f, lo, hi).y, tint.withAlpha (0.45f));
        p.trace (p.curve (decay (38.9f), lo, hi), p.at (0, -0.9f, lo, hi).y, tint);
        p.caption ("ROOM", "1.5 s / 0.4 s");
        return true;
    }
    if (id == "modal_engine" || id == "me_body")
    {
        // The body's modes on a log frequency axis, bars by gain (body B
        // dimmer behind), as the Modal Engine card's MODES picture.
        const float lo = std::log (40.0f), hi = std::log (12000.0f);
        auto xFor = [&] (float hz) { return juce::jlimit (0.0f, 1.0f, (std::log (hz) - lo) / (hi - lo)); };
        const float morph = value ("me_morph");
        auto bars = [&] (int index, juce::Colour c)
        {
            const auto& body = ModalEngineParts::body (index);
            for (auto& m : body.modes)
            {
                const float hz = body.fixedPitch ? m.freq : 220.0f * m.freq;
                const float h = juce::jlimit (0.04f, 1.0f, 1.0f + m.db / 40.0f);
                const float x = xFor (hz);
                p.bar (x - 0.004f, x + 0.004f, h, 0.0f, 1.05f, c);
            }
        };
        const int a = (int) std::lround (value ("me_body")), b = (int) std::lround (value ("me_body_b"));
        if (morph > 0.0f) bars (b, tint.withAlpha (0.2f + 0.5f * morph));
        bars (a, tint.withAlpha (0.9f - 0.5f * morph));
        if (id == "me_body") p.caption ("BODY", choiceName ("me_body"));
        else p.caption (choiceName ("me_exciter") + "  >  " + choiceName ("me_string"), choiceName ("me_body"));
        return true;
    }
    if (id == "audio_in")
    {
        // The input's gain as a level bar, 0 dB marked.
        const float gain = value ("gain");
        p.hline (0.5f, 0.0f, 1.0f);
        const auto bar = juce::Rectangle<float> (p.r.getX(), p.r.getCentreY() - 7.0f, p.r.getWidth() * juce::jlimit (0.0f, 1.0f, gain / 2.0f), 14.0f);
        g.setColour (tint.withAlpha (0.85f));
        g.fillRoundedRectangle (bar, 3.0f);
        g.setColour (Ui::text3);
        g.fillRect (juce::Rectangle<float> (p.r.getCentreX() - 0.5f, p.r.getY() + 6.0f, 1.0f, p.r.getHeight() - 12.0f));
        const float db = gain > 0.0f ? 20.0f * std::log10 (gain) : -100.0f;
        p.caption ("PLUGIN INPUT", gain > 0.0f ? juce::String (db, 1) + " DB" : juce::String ("OFF"));
        return true;
    }
    if (id == "west")
    {
        // Left: the folder's transfer. Right: the gate's strike and fall.
        const auto left = p.r.withWidth (p.r.getWidth() * 0.5f - 4.0f), right = p.r.withTrimmedLeft (p.r.getWidth() * 0.5f + 4.0f);
        const Plot pl { g, left, tint }, pr { g, right, tint };
        const float amt = value ("fold"), sym = value ("symmetry");
        const int stages = (int) value ("stages");
        pl.hline (0.0f, -1.1f, 1.1f);
        pl.trace (pl.curve ([=] (float t) { return fold (t * 2.0f - 1.0f, amt, sym, stages); }, -1.1f, 1.1f), pl.at (0, 0, -1.1f, 1.1f).y, tint);
        const float decay = value ("decay"), open = value ("open");
        pr.trace (pr.curve ([=] (float t)
        {
            const float sec = t * 1.2f;
            const float lit = sec < 0.012f ? sec / 0.012f : std::exp (-(sec - 0.012f) / (0.2f * decay) * (1.0f + 0.5f * sec));
            return juce::jmax (open, lit);
        }, 0.0f, 1.05f), right.getBottom(), tint.brighter (0.25f));
        p.caption ("FOLD", "GATE " + choiceName ("mode"));
        return true;
    }
    if (id == "throw")
    {
        // The six pads in a row, lit while held.
        static const char* const pads[] { "stutter", "stutter2", "reverse", "dive", "freeze", "crush" };
        static const char* const labels[] { "STUT", "ST 2", "REV", "DIVE", "FRZ", "CRSH" };
        const auto area = p.r.reduced (2.0f, 4.0f);
        const float w = area.getWidth() / 6.0f;
        g.setFont (font (TextSize::tiny, true));
        for (int i = 0; i < 6; ++i)
        {
            const auto pad = juce::Rectangle<float> (area.getX() + w * (float) i, area.getY(), w, area.getHeight()).reduced (2.0f, 0.0f);
            const bool on = value (pads[i]) > 0.5f;
            g.setColour (on ? tint : tint.withAlpha (0.18f));
            g.fillRoundedRectangle (pad, 3.0f);
            g.setColour (on ? Ui::bg : Ui::text2);
            g.drawText (labels[i], pad, juce::Justification::centred, false);
        }
        p.caption (choiceName ("div") + " / " + choiceName ("div2"), value ("quantize") > 0.5f ? "QUANT 1/16" : "FREE");
        return true;
    }
    if (id == "capture")
    {
        // The slot's latest take as a min/max outline (empty until something is captured).
        const int slot = juce::jlimit (0, Capture::numSlots - 1, (int) value ("slot"));
        p.hline (0.0f, -1.05f, 1.05f);
        juce::String right = choiceName ("length");
        if (const auto* take = Capture::current (slot); take != nullptr && take->buffer.getNumSamples() > 0)
        {
            const int n = take->buffer.getNumSamples(), columns = juce::jmax (1, (int) p.r.getWidth());
            // The outline is scanned once per take (and width), not on every paint.
            struct Outline { const void* take = nullptr; std::uint32_t version = 0; int columns = 0, n = 0; std::vector<float> lo, hi; };
            static Outline cache[Capture::numSlots];
            auto& o = cache[slot];
            if (o.take != take || o.version != Capture::version (slot) || o.columns != columns || o.n != n)
            {
                float peak = 1.0e-6f;
                for (int c = 0; c < take->buffer.getNumChannels(); ++c) peak = juce::jmax (peak, take->buffer.getMagnitude (c, 0, n));
                o.take = take; o.version = Capture::version (slot); o.columns = columns; o.n = n;
                o.lo.assign ((size_t) columns, 0.0f);
                o.hi.assign ((size_t) columns, 0.0f);
                const float* src = take->buffer.getReadPointer (0);
                for (int x = 0; x < columns; ++x)
                {
                    const int a = (int) ((int64_t) x * n / columns), b = juce::jmax (a + 1, (int) ((int64_t) (x + 1) * n / columns));
                    float lo = 0.0f, hi = 0.0f;
                    for (int i = a; i < b && i < n; ++i) { const float v = src[i] / peak; lo = juce::jmin (lo, v); hi = juce::jmax (hi, v); }
                    o.lo[(size_t) x] = lo; o.hi[(size_t) x] = hi;
                }
            }
            g.setColour (tint.withAlpha (0.8f));
            for (int x = 0; x < columns; ++x)
            {
                const auto top = p.at ((float) x / (float) columns, o.hi[(size_t) x], -1.05f, 1.05f), bottom = p.at ((float) x / (float) columns, o.lo[(size_t) x], -1.05f, 1.05f);
                g.fillRect (juce::Rectangle<float> (top.x, top.y, 1.0f, juce::jmax (1.0f, bottom.y - top.y)));
            }
            right = juce::String ((double) n / take->sampleRate, 2) + " S";
        }
        p.caption ("CAPTURE " + juce::String (slot + 1) + (value ("record") > 0.5f ? "  REC" : ""), right);
        return true;
    }
    if (id == "modal_body")
    {
        // Body A's modes on a log frequency axis (B's dimmed behind it), bar height by gain.
        const float lo = std::log (40.0f), hi = std::log (12000.0f);
        const float size = juce::jmax (0.25f, value ("size")), morph = value ("morph");
        auto draw = [&] (int index, juce::Colour c)
        {
            const auto& part = ModalEngineParts::body (index);
            float loud = -200.0f;
            for (auto& m : part.modes) loud = juce::jmax (loud, m.db);
            for (auto& m : part.modes)
            {
                const float hz = (part.fixedPitch ? m.freq : m.freq * 220.0f) / size;
                if (hz < 40.0f || hz > 12000.0f) continue;
                const float x = (std::log (hz) - lo) / (hi - lo);
                p.bar (x - 0.004f, x + 0.004f, juce::jlimit (0.04f, 1.0f, 1.0f + (m.db - loud) / 48.0f), 0.0f, 1.05f, c);
            }
        };
        if (morph > 0.0f) draw ((int) value ("body_b"), tint.withAlpha (0.25f + 0.5f * morph));
        draw ((int) value ("body"), tint.withAlpha (0.85f - 0.5f * morph));
        p.caption (choiceName ("body") + (morph > 0.0f ? " > " + choiceName ("body_b") : juce::String()),
                   juce::String (juce::roundToInt (value ("mix") * 100.0f)) + " % WET");
        return true;
    }
    if (id == "body")
    {
        // The modes on a log frequency axis: bars by strength (Classic: the
        // three tuned lines and their harmonics).
        const int type = (int) value ("type");
        const float lo = std::log (40.0f), hi = std::log (12000.0f);
        auto xFor = [&] (float hz) { return juce::jlimit (0.0f, 1.0f, (std::log (hz) - lo) / (hi - lo)); };
        const float base = 220.0f * std::exp2 (value ("offset") / 12.0f) * std::exp2 (std::round ((0.5f - value ("size")) * 24.0f) / 12.0f);
        if (type == 0)
        {
            static const float ratios[] { 1.0f, 1.5f, 2.0f };
            for (float ratio : ratios)
                for (int h = 1; h <= 8; ++h)
                {
                    const float x = xFor (base * ratio * (float) h);
                    p.bar (x - 0.004f, x + 0.004f, (0.4f + 0.6f * value ("decay")) / std::sqrt ((float) h), 0.0f, 1.05f, tint.withAlpha (0.8f));
                }
        }
        else
        {
            const auto& shape = BodyTuning::shapes[(size_t) juce::jlimit (0, 4, type - 1)];
            const float root = shape.fixedPitch ? shape.ratio[0] * std::exp2 (std::round ((0.5f - value ("size")) * 24.0f) / 12.0f) : base;
            const int modes = (int) value ("quality") <= 0 ? 4 : (int) value ("quality") == 1 ? 6 : 8;
            for (int m = 0; m < modes; ++m)
            {
                const float hz = shape.fixedPitch ? root * shape.ratio[(size_t) m] / shape.ratio[0] : root * shape.ratio[(size_t) m];
                const float x = xFor (hz);
                const float h = juce::jlimit (0.06f, 1.0f, std::pow (shape.gain[(size_t) m], 0.35f) * (0.5f + 0.5f * value ("decay")));
                p.bar (x - 0.01f, x + 0.01f, h, 0.0f, 1.05f, tint.withAlpha (0.85f));
            }
        }
        p.caption (choiceName ("type"), juce::String (juce::roundToInt (value ("amount") * 100.0f)) + " % WET");
        return true;
    }
    if (id == "acoustic_keys")
    {
        // Left: the board's ring (TONE tilts it, SIZE stretches it). Right:
        // the action noises as ticks, the pedal's sympathetic swell behind.
        const auto left = p.r.withWidth (p.r.getWidth() * 0.5f - 4.0f), right = p.r.withTrimmedLeft (p.r.getWidth() * 0.5f + 4.0f);
        const Plot pl { g, left, tint }, pr { g, right, tint };
        const bool on = value ("board") > 0.5f;
        const float mix = on ? value ("mix") : 0.0f, tone = value ("tone"), size = value ("size");
        pl.trace (pl.curve ([=] (float t)
        {
            const float tilt = 1.0f - (1.0f - tone) * t;
            return mix * tilt * std::exp (-t * (4.0f - 3.0f * size)) * (0.75f + 0.25f * std::sin (t * 40.0f));
        }, 0.0f, 1.05f), left.getBottom(), tint);
        const float res = value ("pedal_res");
        pr.trace (pr.curve ([=] (float t) { return res * (1.0f - std::exp (-t * 6.0f)) * std::exp (-t * 1.2f); }, 0.0f, 1.05f),
                  right.getBottom(), tint.withAlpha (0.5f));
        const float ticks[] { value ("key"), value ("damper"), value ("pedal") };
        for (int i = 0; i < 3; ++i)
        {
            const float x = 0.2f + 0.3f * (float) i;
            pr.bar (x - 0.02f, x + 0.02f, ticks[i], 0.0f, 1.05f, tint.brighter (0.3f));
        }
        p.caption (on ? choiceName ("model") + " BOARD" : juce::String ("NO BOARD"), "KEY DAMP PEDAL");
        return true;
    }
    if (id == "sympathetic")
    {
        // The strings as lines across a keyboard span, longer for more decay.
        const int count = (int) value ("count");
        const bool manual = value ("manual") > 0.5f;
        static const int open[] { 0, 7, 12, 16, 19, 24 };
        for (int s = 0; s < count; ++s)
        {
            const float note = manual ? value ("note" + std::to_string (s + 1)) : 48.0f + value ("root") + (float) open[s];
            const float x = juce::jlimit (0.0f, 1.0f, (note - 36.0f) / 60.0f);
            p.bar (x - 0.006f, x + 0.006f, (0.3f + 0.7f * value ("decay")) * (0.5f + 0.5f * value ("amount")), 0.0f, 1.05f, tint.withAlpha (0.85f));
        }
        p.caption (juce::String (count) + " STRINGS", manual ? juce::String ("NOTES") : choiceName ("scale"));
        return true;
    }
    if (id == "math")
    {
        const int op = (int) value ("op");
        const float b = value ("b"), gain = value ("gain"), offset = value ("offset");
        p.hline (0.0f, -2.2f, 2.2f);
        p.trace (p.curve ([=] (float t)
        {
            const float x = t * 2.0f - 1.0f;
            float y = 0.0f;
            switch (op) { case 0: y = x + b; break; case 1: y = x - b; break; case 2: y = x * b; break; case 3: y = juce::jmin (x, b); break;
                          case 4: y = juce::jmax (x, b); break; case 5: y = std::abs (x); break; case 6: y = -x; break; default: y = (x + 1.0f) * 0.5f; }
            return y * gain + offset;
        }, -2.2f, 2.2f), p.at (0, 0, -2.2f, 2.2f).y, tint);
        p.caption ("A " + choiceName ("op").fromFirstOccurrenceOf ("A", false, false).trim());
        return true;
    }
    if (id == "xfade")
    {
        const float mix = value ("mix");
        const bool power = (int) value ("law") == 1;
        auto ga = [power] (float m) { return power ? std::cos (m * juce::MathConstants<float>::halfPi) : 1.0f - m; };
        auto gb = [power] (float m) { return power ? std::sin (m * juce::MathConstants<float>::halfPi) : m; };
        p.line (p.curve (ga, 0.0f, 1.05f), tint.withAlpha (0.6f));
        p.line (p.curve (gb, 0.0f, 1.05f), tint.brighter (0.3f));
        g.setColour (Ui::text2);
        g.fillRect (juce::Rectangle<float> (p.r.getX() + mix * p.r.getWidth() - 0.5f, p.r.getY(), 1.5f, p.r.getHeight()));
        p.caption ("A", "B");
        return true;
    }
    if (id == "quantize")
    {
        // A slow ramp in, the scale's steps out.
        static const bool scales[8][12] {
            { 1,1,1,1,1,1,1,1,1,1,1,1 }, { 1,0,1,0,1,1,0,1,0,1,0,1 }, { 1,0,1,1,0,1,0,1,1,0,1,0 }, { 1,0,1,1,0,1,0,1,0,1,1,0 },
            { 1,1,0,1,0,1,0,1,1,0,1,0 }, { 1,0,1,0,1,0,0,1,0,1,0,0 }, { 1,0,0,1,0,1,0,1,0,0,1,0 }, { 1,0,1,1,0,1,0,1,1,0,0,1 } };
        const int sc = juce::jlimit (0, 7, (int) value ("scale")), root = (int) value ("root");
        p.line (p.curve ([] (float t) { return t * 12.0f; }, 0.0f, 12.5f), Ui::line, 1.0f);
        p.trace (p.curve ([=] (float t)
        {
            const float st = t * 12.0f;
            int best = 0; float dist = 99.0f;
            for (int k = -1; k <= 13; ++k)
                if (scales[sc][((k - root) % 12 + 12) % 12] && std::abs ((float) k - st) < dist) { dist = std::abs ((float) k - st); best = k; }
            return (float) best;
        }, 0.0f, 12.5f, 240), p.r.getBottom(), tint);
        p.caption (choiceName ("root") + " " + choiceName ("scale"));
        return true;
    }
    if (id == "sh" || id == "slew")
    {
        static const float steps[] { 0.2f, -0.6f, 0.8f, -0.1f, 0.5f, -0.8f, 0.3f, 0.65f };
        auto stepped = [] (float t) { return steps[juce::jlimit (0, 7, (int) (t * 8.0f))]; };
        if (id == "sh")
        {
            p.line (p.curve ([] (float t) { return std::sin (t * twoPi * 1.3f) * 0.9f; }, -1.1f, 1.1f), Ui::line, 1.0f);
            p.trace (p.curve (stepped, -1.1f, 1.1f, 400), p.at (0, 0, -1.1f, 1.1f).y, tint);
            p.caption ("HOLD", "ON TRIGGER");
            return true;
        }
        const float rise = value ("rise"), fall = value ("fall"), span = 2.0f; // seconds across
        p.line (p.curve (stepped, -1.1f, 1.1f, 400), Ui::line, 1.0f);
        juce::Path out;
        float y = steps[0];
        const int n = 400;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float) i / (float) n, x = stepped (t);
            const float tau = x > y ? rise : fall;
            y += (x - y) * (1.0f - std::exp (-(span / (float) n) / juce::jmax (1.0e-4f, tau)));
            const auto pt = p.at (t, y, -1.1f, 1.1f);
            if (i == 0) out.startNewSubPath (pt); else out.lineTo (pt);
        }
        p.trace (out, p.at (0, 0, -1.1f, 1.1f).y, tint);
        p.caption ("RISE / FALL");
        return true;
    }
    if (id == "delay_line" || id == "z1")
    {
        // The impulse and its echoes on a time line.
        const bool z1 = id == "z1";
        const float ms = z1 ? 0.0f : value ("time"), fb = z1 ? 0.0f : value ("feedback");
        const float span = z1 ? 1.0f : juce::jmax (ms * 6.0f, 20.0f);
        p.hline (0.0f, -1.05f, 1.05f);
        p.bar (0.0f, 0.012f, 1.0f, -1.05f, 1.05f, Ui::text2);
        if (z1) p.bar (0.5f, 0.512f, 1.0f, -1.05f, 1.05f, tint);
        else
        {
            float amp = value ("mix");
            for (int k = 1; k <= 8 && amp > 0.02f; ++k)
            {
                const float t = ms * (float) k / span;
                if (t > 1.0f) break;
                p.bar (t, t + 0.012f, amp, -1.05f, 1.05f, tint.withAlpha (0.9f));
                amp *= fb;
            }
        }
        p.caption (z1 ? juce::String ("ONE SAMPLE LATER") : juce::String ("ECHOES"), z1 ? juce::String() : juce::String (ms, ms < 10.0f ? 1 : 0) + " ms");
        return true;
    }
    if (id == "logic")
    {
        // The truth table: A across, B down, lit where the output is 1.
        const int op = (int) value ("op");
        const auto grid = p.r.withSizeKeepingCentre (juce::jmin (p.r.getWidth(), p.r.getHeight() * 2.2f), p.r.getHeight());
        g.setFont (font (TextSize::tiny, true));
        for (int a = 0; a < 2; ++a)
            for (int b = 0; b < 2; ++b)
            {
                bool out = false;
                switch (op) { case 0: out = a && b; break; case 1: out = a || b; break; case 2: out = a != b; break; case 3: out = ! (a && b); break; default: out = ! a; }
                const auto cell = juce::Rectangle<float> (grid.getX() + grid.getWidth() * 0.5f * (float) a, grid.getY() + grid.getHeight() * 0.5f * (float) b,
                                                          grid.getWidth() * 0.5f, grid.getHeight() * 0.5f).reduced (2.0f);
                g.setColour (out ? tint.withAlpha (0.8f) : Ui::line);
                g.fillRoundedRectangle (cell, 3.0f);
                g.setColour (out ? Ui::bg : Ui::text3);
                g.drawText (juce::String (a) + " " + juce::String (b), cell, juce::Justification::centred, false);
            }
        p.caption (choiceName ("op"));
        return true;
    }
    if (id == "compare")
    {
        const float b = value ("b"), h = value ("hysteresis");
        p.line (p.curve ([] (float t) { return std::sin (t * twoPi) * 0.9f; }, -1.1f, 1.1f), Ui::line, 1.0f);
        g.setColour (tint.withAlpha (0.12f));
        g.fillRect (juce::Rectangle<float> (p.at (0, b + h, -1.1f, 1.1f), p.at (1, b - h, -1.1f, 1.1f)));
        bool high = false;
        p.trace (p.curve ([&] (float t)
        {
            const float x = std::sin (t * twoPi) * 0.9f;
            high = high ? x > b - h : x > b + h;
            return high ? 1.0f : -1.0f;
        }, -1.1f, 1.1f, 300), p.at (0, -1.0f, -1.1f, 1.1f).y, tint);
        p.caption ("A > B", juce::String (b, 2));
        return true;
    }
    if (id == "dc_block")
    {
        // The 5 Hz high-pass response over 1-1000 Hz.
        auto db = [] (float m) { return juce::Decibels::gainToDecibels (juce::jmax (1.0e-4f, m)); };
        p.trace (p.curve ([=] (float t) { const float x = std::pow (1000.0f, t) / 5.0f; return db (x / std::sqrt (1.0f + x * x)); }, -36.0f, 6.0f),
                 p.r.getBottom(), tint);
        p.caption ("DC BLOCK", "5 Hz");
        return true;
    }
    if (id == "loop_guard")
    {
        // The limiter's transfer: straight up to the ceiling, flat after.
        const float ceiling = juce::Decibels::decibelsToGain (value ("ceiling"));
        p.trace (p.curve ([=] (float t) { return juce::jmin (t * 2.0f, ceiling); }, 0.0f, 2.0f), p.r.getBottom(), tint);
        p.caption ("LIMIT", juce::String (value ("ceiling"), 1) + " dB");
        return true;
    }
    if (id == "onepole" || id == "svf")
    {
        // The magnitude responses (dB over a log frequency axis).
        const float fc = value ("cutoff");
        const float q = id == "svf" ? 0.5f / juce::jmax (0.02f, 1.0f - 0.99f * value ("reso")) : 0.0f;
        auto freq = [] (float t) { return 20.0f * std::pow (1000.0f, t); };
        auto db = [] (float m) { return juce::Decibels::gainToDecibels (juce::jmax (1.0e-4f, m)); };
        const float lo = -36.0f, hi = 18.0f;
        if (id == "onepole")
        {
            const bool high = (int) value ("mode") == 1;
            p.trace (p.curve ([=] (float t) { const float x = freq (t) / fc; return db (high ? x / std::sqrt (1.0f + x * x) : 1.0f / std::sqrt (1.0f + x * x)); }, lo, hi),
                     p.r.getBottom(), tint);
            p.caption (choiceName ("mode") + " PASS", juce::String (juce::roundToInt (fc)) + " Hz");
            return true;
        }
        const juce::Colour shades[] { tint, tint.withRotatedHue (0.08f), tint.withRotatedHue (0.16f), Ui::text3 };
        for (int k = 3; k >= 0; --k)
        {
            const auto path = p.curve ([=] (float t)
            {
                const float x = freq (t) / fc, re = 1.0f - x * x, im = x / q, den = std::sqrt (re * re + im * im);
                const float m = k == 0 ? 1.0f / den : k == 1 ? (x / q) / den : k == 2 ? x * x / den : std::abs (re) / den;
                return db (m);
            }, lo, hi);
            if (k == 0) p.trace (path, p.r.getBottom(), shades[0]); else p.line (path, shades[k].withAlpha (0.8f));
        }
        p.caption ("LOW BAND HIGH NOTCH", juce::String (juce::roundToInt (fc)) + " Hz");
        return true;
    }
    if (id == "aw_fx")
    {
        // Its five knobs as bars, the algorithm's name over them.
        for (int k = 0; k < 5; ++k)
        {
            const float t0 = (float) k / 5.0f, t1 = (float) (k + 1) / 5.0f;
            p.bar (t0 + 0.03f, t1 - 0.03f, 1.0f, 0.0f, 1.0f, Ui::line);
            p.bar (t0 + 0.03f, t1 - 0.03f, juce::jmax (0.02f, value ("k" + std::to_string (k + 1))), 0.0f, 1.0f, tint.withAlpha (0.85f));
        }
        p.caption (choiceName ("algorithm"), juce::String (juce::roundToInt (value ("mix") * 100.0f)) + " % WET");
        return true;
    }
    if (id == "fx_trance_gate")
    {
        // The gate's steps (as ilanaSynth's GATE card's bars).
        const int steps = (int) value ("fx_gate_steps");
        for (int k = 0; k < 16; ++k)
        {
            const float t0 = (float) k / 16.0f, t1 = (float) (k + 1) / 16.0f;
            p.bar (t0 + 0.005f, t1 - 0.005f, 1.0f, 0.0f, 1.0f, Ui::line);
            p.bar (t0 + 0.005f, t1 - 0.005f, juce::jmax (0.02f, value ("fx_gate_step" + std::to_string (k + 1))), 0.0f, 1.0f,
                   tint.withAlpha (k < steps ? 0.85f : 0.2f));
        }
        p.caption ("STEPS", juce::String (juce::roundToInt (value ("fx_gate_mix") * 100.0f)) + " % WET");
        return true;
    }
    if (id == "fx_eq")
    {
        // The three bands' curve (low shelf, mid bell, high shelf), +-18 dB.
        const float lf = value ("fx_eq_low_freq"), lg = value ("fx_eq_low_gain"), mf = value ("fx_eq_mid_freq"), mg = value ("fx_eq_mid_gain");
        const float mq = value ("fx_eq_mid_q"), hf = value ("fx_eq_high_freq"), hg = value ("fx_eq_high_gain");
        p.hline (0.0f, -20.0f, 20.0f);
        p.trace (p.curve ([=] (float t)
        {
            const float f = 20.0f * std::pow (1000.0f, t);
            const float low = lg / (1.0f + (f / lf) * (f / lf));
            const float high = hg * (f / hf) * (f / hf) / (1.0f + (f / hf) * (f / hf));
            const float oct = std::log2 (f / mf);
            const float mid = mg * std::exp (-oct * oct * mq * 1.4f);
            return low + mid + high;
        }, -20.0f, 20.0f), p.at (0, 0, -20.0f, 20.0f).y, tint);
        p.caption ("EQ", "+-18 dB");
        return true;
    }
    juce::ignoreUnused (full);
    return false;
}
} // namespace ilm
