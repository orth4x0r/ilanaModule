// ilanaModule identity feature 3, THROW: performance pads on a cable. Hold a
// pad (its knob, or a gate cable so a sequencer can press it) and the audio
// passing through stutters, reverses, dives, freezes or crushes, locked to the
// beat; let go and it snaps back (5 ms crossfades both ways). The newest pad
// held wins. A 4 s stereo history feeds every throw.
//
//   STUTTER / STUTTER 2  the slice from the press repeats every DIV (beats)
//   REVERSE              the audio from the press, played backwards
//   DIVE                 tape stop: the read slows to a halt over DIVE TIME
//   FREEZE               two Hann grains of the last 90 ms loop, overlapped
//   CRUSH                CRUSH BITS and a sample hold of 8, on the live input
//
// QUANTIZE On: a press starts at the next 1/16 (beat-locked), not at once.
#include "Module.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ilm
{
namespace
{
constexpr int numPads = 6;
enum Pad { stutter, stutter2, reverse, dive, freeze, crush };
const char* const padIds[numPads] { "stutter", "stutter2", "reverse", "dive", "freeze", "crush" };
const char* const padNames[numPads] { "Stutter", "Stutter 2", "Reverse", "Dive", "Freeze", "Crush" };
const float divBeats[] { 1.0f, 0.5f, 0.25f, 0.125f, 1.0f / 3.0f, 1.0f / 6.0f, 1.0f / 12.0f };
const std::vector<std::string> divNames { "1/4", "1/8", "1/16", "1/32", "1/8T", "1/16T", "1/32T" };

class ThrowModule final : public Module
{
public:
    enum { pPad0, pDiv = numPads, pDiv2, pDiveBeats, pBits, pQuantize };

    void prepare (double rate) override
    {
        sampleRate = rate;
        size = (int) (rate * 4.0) + 1;
        for (auto& h : history) h.assign ((size_t) size, 0.0f);
        reset();
    }
    void reset() override
    {
        for (auto& h : history) std::fill (h.begin(), h.end(), 0.0f);
        write = 0; active = -1; pending = -1; wet = 0.0f; xf = 0.0f;
        held.fill (false);
    }

    void process (const ProcessArgs& a) override
    {
        const double bpm = a.bpm > 1.0 ? a.bpm : 120.0;
        const double beatPerSample = bpm / 60.0 / sampleRate;
        const bool quantize = a.param (pQuantize) > 0.5f;
        const float fade = 1.0f / (0.005f * (float) sampleRate);
        for (int i = 0; i < a.n; ++i)
        {
            const float inL = a.audioIn[0][0][i], inR = a.audioIn[0][1][i];
            // Reverse, freeze and a stutter's slice read what was captured at the press:
            // stop recording while they need it (else live audio overwrites it).
            const bool keep = active == reverse || active == freeze || ((active == stutter || active == stutter2) && t >= sliceLen);
            if (! keep)
            {
                history[0][(size_t) write] = inL;
                history[1][(size_t) write] = inR;
            }

            // Pads: the newest press wins; letting go of it falls back to another still held.
            const double beat = a.beat + (double) i * beatPerSample;
            for (int p = 0; p < numPads; ++p)
            {
                const bool down = a.param (pPad0 + p) > 0.5f || (a.connected[1 + p] && a.modIn[1 + p][i] > 0.5f);
                if (down && ! held[(size_t) p]) pending = p;
                if (! down && held[(size_t) p])
                {
                    if (pending == p) pending = -1;
                    if (active == p) active = -1;
                }
                held[(size_t) p] = down;
            }
            if (active < 0 && pending < 0)
                for (int p = numPads - 1; p >= 0; --p) if (held[(size_t) p] && p != active) { pending = p; break; }
            if (pending >= 0)
            {
                const double sixteenth = 0.25;
                const bool onGrid = ! quantize || std::floor (beat / sixteenth) != std::floor ((beat - beatPerSample) / sixteenth);
                if (onGrid) { start (pending, a, beatPerSample); pending = -1; }
            }

            float wl = inL, wr = inR;
            if (active >= 0) render (a, wl, wr, inL, inR);
            if (xf > 0.0f) // pad swap: short crossfade from the old throw's last sample
            {
                wl += (fromL - wl) * xf; wr += (fromR - wr) * xf;
                xf = std::max (0.0f, xf - fade);
            }
            wet = active >= 0 ? std::min (1.0f, wet + fade) : std::max (0.0f, wet - fade);
            if (active < 0 && wet > 0.0f) { wl = lastL; wr = lastR; } // fade out from the throw's last sample
            else { lastL = wl; lastR = wr; }
            a.audioOut[0][0][i] = inL + (wl - inL) * wet;
            a.audioOut[0][1][i] = inR + (wr - inR) * wet;
            if (! keep) write = (write + 1) % size; // no hole in the history while input isn't recorded
            ++t;
        }
    }

private:
    void start (int pad, const ProcessArgs& a, double beatPerSample)
    {
        if (active >= 0) { fromL = lastL; fromR = lastR; xf = 1.0f; }
        active = pad;
        t = 0;
        pressAt = write;
        const float beats = pad == stutter2 ? divBeats[std::clamp ((int) a.param (pDiv2), 0, 6)] : divBeats[std::clamp ((int) a.param (pDiv), 0, 6)];
        sliceLen = std::clamp ((int) (beats / beatPerSample), 32, size - 1);
        diveLen = std::max (1.0, (double) std::clamp (a.param (pDiveBeats), 0.0625f, 8.0f) / beatPerSample);
        readPos = 0.0; rate = 1.0;
        bits = std::clamp (a.param (pBits), 1.0f, 16.0f);
        holdCount = 0;
    }
    float at (int c, double back) const // the history 'back' samples before the press (fractional)
    {
        double pos = (double) pressAt - back;
        while (pos < 0.0) pos += size;
        const int i0 = (int) pos % size, i1 = (i0 + 1) % size;
        const float f = (float) (pos - std::floor (pos));
        return history[(size_t) c][(size_t) i0] * (1.0f - f) + history[(size_t) c][(size_t) i1] * f;
    }
    float ahead (int c, int fwd) const { return history[(size_t) c][(size_t) ((pressAt + fwd) % size)]; }

    void render (const ProcessArgs& a, float& l, float& r, float inL, float inR)
    {
        switch (active)
        {
            case stutter: case stutter2:
            {
                // The slice that followed the press, repeated; 2 ms fades at its seams.
                const int pos = (int) (t % sliceLen);
                const float ramp = 0.002f * (float) sampleRate;
                if (t < sliceLen) // the first pass is the live audio, faded out like the others where it ends
                {
                    const float g = std::min (1.0f, (float) (sliceLen - pos) / ramp);
                    l = inL * g; r = inR * g;
                    return;
                }
                const int edge = std::min (pos, sliceLen - pos);
                const float g = std::min (1.0f, (float) edge / ramp);
                l = ahead (0, pos) * g; r = ahead (1, pos) * g;
                return;
            }
            case reverse:
            {
                const double back = (double) (t % (size - 2)); // pre-press audio only, looped
                l = at (0, back); r = at (1, back);
                return;
            }
            case dive:
            {
                // Tape stop: the read falls behind the press as it slows.
                rate = std::max (0.0, 1.0 - (double) t / diveLen);
                const float g = (float) std::min (1.0, rate * 8.0);
                l = at (0, -readPos) * g; r = at (1, -readPos) * g;
                readPos += rate; // (after the read: the sample ahead isn't recorded yet)
                return;
            }
            case freeze:
            {
                const int grain = std::max (64, (int) (0.09 * sampleRate));
                auto grainAt = [&] (int offset, int c)
                {
                    const int p = (int) ((t + offset) % grain);
                    const float w = 0.5f - 0.5f * std::cos (6.2831853f * (float) p / (float) grain);
                    return history[(size_t) c][(size_t) (((pressAt - grain + p) % size + size) % size)] * w;
                };
                l = grainAt (0, 0) + grainAt (grain / 2, 0);
                r = grainAt (0, 1) + grainAt (grain / 2, 1);
                return;
            }
            case crush:
            {
                if (holdCount++ % 8 == 0) { heldL = inL; heldR = inR; }
                const float steps = std::exp2 (bits - 1.0f);
                l = std::round (heldL * steps) / steps; r = std::round (heldR * steps) / steps;
                return;
            }
            default: l = inL; r = inR;
        }
        (void) a;
    }

    double sampleRate = 48000.0;
    int size = 1, write = 0, pressAt = 0, sliceLen = 4800, holdCount = 0;
    long long t = 0;
    double diveLen = 24000.0, readPos = 0.0, rate = 1.0;
    float bits = 6.0f, heldL = 0.0f, heldR = 0.0f, lastL = 0.0f, lastR = 0.0f, wet = 0.0f, fromL = 0.0f, fromR = 0.0f, xf = 0.0f;
    int active = -1, pending = -1;
    std::array<bool, numPads> held {};
    std::array<std::vector<float>, 2> history;
};

ParamDef tchoice (std::string id, std::string name, std::vector<std::string> choices, int def)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = 0.0f; p.max = (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}
} // namespace

void addThrowKind (std::vector<KindDef>& c)
{
    KindDef k; k.id = "throw"; k.name = "Throw"; k.category = "Shapers";
    k.inputs = { { "in", "In", PortType::Audio } };
    for (int p = 0; p < numPads; ++p) k.inputs.push_back ({ std::string (padIds[p]) + "_gate", padNames[p], PortType::Mod });
    k.outputs = { { "out", "Out", PortType::Audio } };
    for (int p = 0; p < numPads; ++p) k.params.push_back (tchoice (padIds[p], padNames[p], { "Off", "On" }, 0));
    k.params.push_back (tchoice ("div", "Stutter Div", divNames, 2));
    k.params.push_back (tchoice ("div2", "Stutter 2 Div", divNames, 3));
    ParamDef dt; dt.id = "dive_time"; dt.name = "Dive Time"; dt.min = 0.0625f; dt.max = 8.0f; dt.def = 1.0f; dt.unit = "beats"; dt.skew = 0.5f;
    ParamDef bits; bits.id = "bits"; bits.name = "Crush Bits"; bits.min = 1.0f; bits.max = 16.0f; bits.def = 5.0f;
    k.params.push_back (dt);
    k.params.push_back (bits);
    k.params.push_back (tchoice ("quantize", "Quantize", { "Off", "1/16" }, 1));
    k.sections = { { "PADS", { "stutter", "stutter2", "reverse", "dive", "freeze", "crush" } },
                   { "SETTINGS", { "div", "div2", "dive_time", "bits", "quantize" } } };
    k.runMode = RunMode::OnceOnly;
    k.create = [] { return std::make_unique<ThrowModule>(); };
    c.push_back (k);
}
} // namespace ilm
