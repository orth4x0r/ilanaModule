// ilanaModule step 1, slice 5: WEST and BODY as boxes, on ilanaSynth's own DSP.
//
// WEST (dsp/WestCoast.h): the wavefolder into the vactrol low-pass gate. The
// gate's LED is lit by a strike on each note (velocity), or, with a cable in
// CONTROL, by that signal; OPEN holds it partly lit. GATE OUT is the cell's
// level, for modulating anything else with the vactrol's own decay.
//
// BODY (dsp/ResonatorBank.h + dsp/MaterialBody.h): ilanaSynth's BODY, on
// anything: Classic (three tuned delay lines) or a material body (bar,
// plate, bell, shell, guitar). Tuned to the note (KEY TRACK, OFFSET). STRIKE
// knocks the body on each note, so it rings even from a quiet input.
#include "Module.h"

#include "dsp/AcousticKeys.h"
#include "dsp/MaterialBody.h"
#include "dsp/ModalEngineParts.h"
#include "dsp/ResonatorBank.h"
#include "dsp/SympatheticStrings.h"
#include "dsp/WestCoast.h"

#include <algorithm>
#include <array>
#include <utility>
#include <cmath>

namespace ilm
{
namespace
{
ParamDef sknob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {})
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit);
    return p;
}

ParamDef schoice (std::string id, std::string name, std::vector<std::string> choices, int def, float first = 0.0f)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = first; p.max = first + (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}

const NoteInfo* noteAt (const ProcessArgs& a, int port)
{
    if (port >= 0 && a.connected[port] && a.notesIn[port] != nullptr) return a.notesIn[port];
    return a.voiceNote;
}

class WestModule final : public Module
{
public:
    enum { inAudio, inNotes, inControl };
    enum { pFold, pSymmetry, pStages, pMode, pDecay, pResonance, pStrike, pOpen };

    void prepare (double rate) override
    {
        sampleRate = rate;
        gateL.prepare (rate);
        gateR.prepare (rate);
        reset();
    }
    void reset() override
    {
        folder.reset();
        gateL.reset();
        gateR.reset();
        strikeLeft = 0;
    }
    bool holdsVoice() const override { return false; }

    void process (const ProcessArgs& a) override
    {
        const auto* note = noteAt (a, inNotes);
        if (note != nullptr && note->started)
        {
            strikeLeft = std::max (1, (int) (WestCoastTuning::get().strikeSeconds * sampleRate));
            strikeVelocity = note->velocity;
        }
        folder.setParams (a.param (pFold), a.param (pSymmetry), std::clamp ((int) a.param (pStages), 1, 4));
        const auto mode = (LowPassGate::Mode) std::clamp ((int) a.param (pMode), 0, 2);
        const bool controlled = a.connected[inControl];
        for (int i = 0; i < a.n; ++i)
        {
            const float decay = a.paramAt (pDecay, i), reso = a.paramAt (pResonance, i), strike = a.paramAt (pStrike, i);
            gateL.setParams (mode, decay, reso);
            gateR.setParams (mode, decay, reso);
            float control = a.paramAt (pOpen, i);
            if (controlled)
                control += 2.0f * strike * a.modIn[inControl][i];
            else if (strikeLeft > 0)
            {
                control += 2.0f * strike * strikeVelocity; // the LED overdriven
                --strikeLeft;
            }
            float l = a.audioIn[inAudio][0][i], r = a.audioIn[inAudio][1][i];
            folder.process (l, r);
            gateL.processPair (l, r, control, gateR);
            a.audioOut[0][0][i] = l;
            a.audioOut[0][1][i] = r;
            a.modOut[1][i] = gateL.getConductance();
        }
    }

private:
    double sampleRate = 48000.0;
    StereoWavefolder folder;
    LowPassGate gateL, gateR;
    int strikeLeft = 0;
    float strikeVelocity = 0.0f;
};

class BodyModule final : public Module
{
public:
    enum { inAudio, inNotes };
    enum { pType, pAmount, pDecay, pMaterial, pSize, pOffset, pKeytrack, pQuality, pStrike, pLegacy };

    void prepare (double rate) override
    {
        for (auto* r : { &resL, &resR }) r->prepare (rate);
        for (auto* b : { &bodyL, &bodyR }) b->prepare (rate);
    }
    void reset() override
    {
        resL.reset(); resR.reset();
        bodyL.reset(); bodyR.reset();
    }

    void process (const ProcessArgs& a) override
    {
        const auto* note = noteAt (a, inNotes);
        const double hz = note != nullptr && note->note >= 0 ? note->hz : 220.0;
        const int type = std::clamp ((int) a.param (pType), 0, 5);
        const float amount = std::clamp (a.param (pAmount), 0.0f, 1.0f);
        const float decay = std::clamp (a.param (pDecay), 0.0f, 1.0f);
        const float offset = std::clamp (a.param (pOffset), -24.0f, 24.0f);
        const float keytrack = std::clamp (a.param (pKeytrack), 0.0f, 1.0f);
        // Classic and the bodies are two sets of filters: the one that was off starts
        // empty, not on what it held when it was left.
        if (type == 0 && lastType > 0) { resL.reset(); resR.reset(); }
        if (type > 0 && lastType == 0) { bodyL.reset(); bodyR.reset(); }
        lastType = type;
        if (type == 0)
        {
            resL.setParams (amount, decay, 0.35f);
            resR.setParams (amount, decay, 0.35f);
            resL.setTuning (hz, offset, keytrack);
            resR.setTuning (hz, offset, keytrack);
            for (int c = 0; c < 2; ++c)
            {
                auto& res = c == 0 ? resL : resR;
                for (int i = 0; i < a.n; ++i) a.audioOut[0][c][i] = res.process (a.audioIn[inAudio][c][i]);
            }
            return;
        }
        const auto& shape = BodyTuning::shapes[(size_t) (type - 1)];
        const double tracked = hz * (double) keytrack + 220.0 * (1.0 - (double) keytrack);
        const double bodyHz = shape.fixedPitch ? hz : tracked * std::exp2 ((double) offset / 12.0);
        const int quality = std::clamp ((int) a.param (pQuality), 0, 2);
        const bool legacy = a.param (pLegacy) > 0.5f; // an ilanaSynth patch saved before the body levels changed
        bodyL.configure (type - 1, a.param (pMaterial), a.param (pSize), decay, bodyHz, quality, -1.0f, legacy);
        bodyR.configure (type - 1, a.param (pMaterial), a.param (pSize), decay, bodyHz, quality, 1.0f, legacy);
        if (note != nullptr && note->started && a.param (pStrike) > 0.0f)
        {
            bodyL.strike (a.param (pStrike) * note->velocity);
            bodyR.strike (a.param (pStrike) * note->velocity);
        }
        for (int i = 0; i < a.n; ++i)
        {
            const float mix = std::clamp (a.paramAt (pAmount, i), 0.0f, 1.0f);
            const float l = a.audioIn[inAudio][0][i], r = a.audioIn[inAudio][1][i];
            a.audioOut[0][0][i] = l * (1.0f - mix) + bodyL.process (l) * mix;
            a.audioOut[0][1][i] = r * (1.0f - mix) + bodyR.process (r) * mix;
        }
    }

private:
    ResonatorBank resL, resR;
    MaterialBody bodyL, bodyR;
    int lastType = -1;
};

// ------------------------------------------------------------ Acoustic keys
// ilanaSynth's piano extras on the summed voices (processAcousticKeys): the
// sustain pedal's sympathetic ring (PEDAL RES, CC 64), the soundboard, and
// the action's own noises on each key-up, damper and pedal move.
class AcousticKeysModule final : public Module
{
public:
    enum { pBoard, pModel, pMix, pTone, pSize, pPedalRes, pStretch, pKey, pDamper, pPedal };
    void prepare (double rate) override
    {
        soundboard.prepare (rate);
        dense.prepare (rate);
        pedalRes.prepare (rate);
        mech.prepare (rate);
    }
    void reset() override
    {
        soundboard.reset(); dense.reset(); pedalRes.reset(); mech.reset();
        pedalDown = false; held.fill (false);
    }
    void process (const ProcessArgs& a) override
    {
        using Kind = MechanicalNoise::Kind;
        const float keyNoise = a.param (pKey), damperNoise = a.param (pDamper), pedalNoise = a.param (pPedal);
        const float pedalAmount = a.param (pPedalRes);
        for (int k = 0; k < a.numKeys; ++k)
        {
            const auto& e = a.keys[k];
            const int note = std::clamp (e.note, 0, 127);
            if (e.velocity <= 0.0f)
            {
                mech.trigger (Kind::KeyRelease, note, keyNoise, 0);
                if (pedalDown) held[(size_t) note] = true;
                else mech.trigger (Kind::Damper, note, damperNoise, 0);
            }
            else
                held[(size_t) note] = false;
        }
        const bool down = a.controls != nullptr && a.controls->cc[64] >= 0.5f;
        if (down && ! pedalDown)
        {
            pedalDown = true;
            mech.trigger (Kind::PedalDown, -1, pedalNoise, 0);
            pedalRes.setPedal (true, pedalAmount);
        }
        else if (! down && pedalDown)
        {
            pedalDown = false;
            mech.trigger (Kind::PedalUp, -1, pedalNoise, 0);
            pedalRes.setPedal (false, pedalAmount);
            int landed = 0;
            for (int note = 0; note < 128; ++note)
                if (std::exchange (held[(size_t) note], false) && landed < 6)
                    mech.trigger (Kind::Damper, note, damperNoise * 0.6f, landed++ * 24);
        }

        float* l = a.audioOut[0][0];
        float* r = a.audioOut[0][1];
        std::copy (a.audioIn[0][0], a.audioIn[0][0] + a.n, l);
        std::copy (a.audioIn[0][1], a.audioIn[0][1] + a.n, r);

        pedalRes.setStretch (a.param (pStretch));
        if (pedalAmount > 0.0f && pedalRes.isRinging())
            pedalRes.process (l, r, a.n, pedalAmount);

        const bool boardOn = a.param (pBoard) > 0.5f;
        if (boardOn)
        {
            if (! boardWasOn) { soundboard.reset(); dense.reset(); }
            if ((int) a.param (pModel) == 1) dense.process (l, r, a.n, a.param (pMix), a.param (pTone), a.param (pSize));
            else soundboard.process (l, r, a.n, a.param (pMix), a.param (pTone), a.param (pSize));
        }
        boardWasOn = boardOn;
        mech.process (l, r, a.n);
    }

private:
    Soundboard soundboard;
    DenseSoundboard dense;
    PedalResonance pedalRes;
    MechanicalNoise mech;
    bool pedalDown = false, boardWasOn = false;
    std::array<bool, 128> held {};
};

// ------------------------------------------------------ Sympathetic strings
// ilanaSynth's SYMPATHETIC: up to six undamped strings tuned to a scale (or
// to six notes), ringing with whatever plays into them.
class SympatheticModule final : public Module
{
public:
    enum { pAmount, pDecay, pCount, pScale, pRoot, pManual, pNote1 };
    void prepare (double rate) override { strings.prepare (rate); }
    void reset() override { strings.reset(); }
    void process (const ProcessArgs& a) override
    {
        std::array<int, SympatheticStrings::maxStrings> notes {};
        for (int s = 0; s < SympatheticStrings::maxStrings; ++s) notes[(size_t) s] = (int) a.param (pNote1 + s);
        strings.setTuning ((int) a.param (pScale), (int) a.param (pRoot), a.param (pManual) > 0.5f, notes);
        const int count = (int) a.param (pCount);
        for (int i = 0; i < a.n; ++i)
        {
            const float l = a.audioIn[0][0][i], r = a.audioIn[0][1][i];
            const float wet = strings.process (0.5f * (l + r), count, a.paramAt (pAmount, i), a.paramAt (pDecay, i));
            a.audioOut[0][0][i] = l + wet;
            a.audioOut[0][1][i] = r + wet;
        }
    }

private:
    SympatheticStrings strings;
};

// MODAL BODY (identity feature 5, "bodies on anything"): the Modal Engine's
// bodies (fitted violin, cello, guitar boxes, ...) as an insert. Each body is
// a parallel bank of two-pole resonators at its modes' Hz (ModalEngine's
// updateBody, SIZE divides the Hz), the input straight through under them
// at the part's direct level. BODY B and MORPH crossfade a second bank in
// equal power; MIX is dry/wet. Ratio bodies follow the newest note (220 Hz
// without one).
class ModalBodyModule final : public Module
{
public:
    enum { inAudio, inNotes };
    enum { pBody, pBodyB, pMorph, pSize, pMix, pDirect, pGain };
    static constexpr int maxModes = ModalPart::maxModes;

    void prepare (double rate) override { sampleRate = rate; reset(); }
    void reset() override
    {
        for (auto& b : banks) for (auto& ch : b.state) ch = {};
        for (auto& b : banks) b.index = -1;
        bLive = false;
    }
    void process (const ProcessArgs& a) override
    {
        const auto* note = noteAt (a, inNotes);
        const double hz = note != nullptr && note->note >= 0 ? note->hz : 220.0;
        const float size = std::clamp (a.param (pSize), 0.25f, 4.0f);
        const bool direct = a.param (pDirect) > 0.5f;
        const bool morphing = a.param (pMorph) > 0.0f || a.paramMoving (pMorph);
        configure (banks[0], (int) a.param (pBody), size, hz, direct);
        // Bank B is only kept (and run) while MORPH is up; it starts from silence.
        if (morphing)
        {
            configure (banks[1], (int) a.param (pBodyB), size, hz, direct);
            if (! bLive) for (auto& s : banks[1].state) s = {};
        }
        bLive = morphing;
        const float gain = std::pow (10.0f, a.param (pGain) / 20.0f);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < a.n; ++i)
            {
                const float x = a.audioIn[inAudio][c][i];
                const float m = std::clamp (a.paramAt (pMorph, i), 0.0f, 1.0f);
                const float ga = std::cos (m * 1.5707963f), gb = std::sin (m * 1.5707963f);
                // B runs only while MORPH is up (both keep ringing through a morph).
                float y = ga * run (banks[0], c, x);
                if (morphing) y += gb * run (banks[1], c, x);
                const float mix = std::clamp (a.paramAt (pMix, i), 0.0f, 1.0f);
                a.audioOut[0][c][i] = x * (1.0f - mix) + y * gain * mix;
            }
    }

private:
    struct Coef { float b0 = 0, a1 = 0, a2 = 0, g = 0; };
    struct State { std::array<float, maxModes> x1 {}, x2 {}, y1 {}, y2 {}; };
    struct Bank
    {
        // what it was built for
        int index = -1;
        float size = 0.0f;
        double hz = 0.0;
        bool withDirect = false;
        int count = 0;
        float direct = 1.0f;
        std::array<Coef, maxModes> c {};
        std::array<State, 2> state {};
    };
    void configure (Bank& b, int index, float size, double hz, bool withDirect)
    {
        const auto& part = ModalEngineParts::body (index);
        const double keyHz = part.fixedPitch ? 0.0 : hz;
        if (index == b.index && size == b.size && keyHz == b.hz && withDirect == b.withDirect) return;
        b.index = index; b.size = size; b.hz = keyHz; b.withDirect = withDirect;
        const int modes = std::min (maxModes, (int) part.modes.size());
        double loudest = -200.0;
        for (int j = 0; j < modes; ++j) loudest = std::max (loudest, (double) part.modes[(size_t) j].db);
        const double level = std::pow (10.0, (double) part.levelDb / 20.0);
        b.direct = ! withDirect ? 0.0f : modes == 0 ? 1.0f : (float) (level * std::pow (10.0, (loudest + (double) ModalEngineParts::directDb) / 20.0));
        int active = 0;
        for (int j = 0; j < modes; ++j)
        {
            const auto& m = part.modes[(size_t) j];
            const double f = (part.fixedPitch ? (double) m.freq : (double) m.freq * hz) / (double) size;
            if (f >= sampleRate * 0.45 || f < 10.0) continue;
            const double width = 2.1988 / ((double) m.ring * (double) size);
            const double r = std::exp (-3.14159265358979 * width / sampleRate);
            auto& c = b.c[(size_t) active];
            c.b0 = (float) ((1.0 - r * r) * 0.5);
            c.a1 = (float) (-2.0 * r * std::cos (6.28318530717959 * f / sampleRate));
            c.a2 = (float) (r * r);
            c.g = (float) (level * std::pow (10.0, (double) m.db / 20.0));
            ++active;
        }
        for (int j = b.count; j < active; ++j)
            for (auto& s : b.state) s.x1[(size_t) j] = s.x2[(size_t) j] = s.y1[(size_t) j] = s.y2[(size_t) j] = 0.0f;
        b.count = active;
    }
    static float run (Bank& b, int ch, float x)
    {
        auto& s = b.state[(size_t) ch];
        float sum = 0.0f;
        for (int j = 0; j < b.count; ++j)
        {
            const auto& c = b.c[(size_t) j];
            const float y = c.b0 * (x - s.x2[(size_t) j]) - c.a1 * s.y1[(size_t) j] - c.a2 * s.y2[(size_t) j];
            s.x2[(size_t) j] = s.x1[(size_t) j]; s.x1[(size_t) j] = x;
            s.y2[(size_t) j] = s.y1[(size_t) j]; s.y1[(size_t) j] = y;
            sum += c.g * y;
        }
        return sum + b.direct * x;
    }
    double sampleRate = 48000.0;
    std::array<Bank, 2> banks;
    bool bLive = false;
};
} // namespace

void addShapeKinds (std::vector<KindDef>& c)
{
    const PortDef audioIn { "in", "In", PortType::Audio }, audioOut { "out", "Out", PortType::Audio };
    const PortDef notesIn { "notes", "Notes", PortType::Notes };
    {
        KindDef k; k.id = "west"; k.name = "WEST"; k.category = "Shapers";
        k.inputs = { audioIn, notesIn, { "control", "Control", PortType::Mod } };
        k.outputs = { audioOut, { "gate", "Gate Out", PortType::Mod } };
        k.params = { sknob ("fold", "Fold", 0, 1, 0.3f), sknob ("symmetry", "Symmetry", -1, 1, 0),
                     schoice ("stages", "Stages", { "1", "2", "3", "4" }, 2, 1.0f),
                     schoice ("mode", "Gate", { "Combo", "Low-pass", "VCA" }, 0),
                     sknob ("decay", "Decay", 0.05f, 8.0f, 1.0f), sknob ("resonance", "Resonance", 0, 1, 0.2f),
                     sknob ("strike", "Strike", 0, 1, 1), sknob ("open", "Open", 0, 1, 0) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<WestModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "body"; k.name = "BODY"; k.category = "Shapers";
        k.inputs = { audioIn, notesIn };
        k.outputs = { audioOut };
        k.params = { schoice ("type", "Type", { "Classic", "Bar", "Plate", "Bell", "Shell", "Guitar" }, 1),
                     sknob ("amount", "Amount", 0, 1, 0.5f), sknob ("decay", "Decay", 0, 1, 0.5f),
                     sknob ("material", "Material", 0, 1, 0.3f), sknob ("size", "Size", 0, 1, 0.5f),
                     sknob ("offset", "Offset", -24, 24, 0, "st"), sknob ("keytrack", "Key Track", 0, 1, 1),
                     schoice ("quality", "Quality", { "Eco", "Normal", "High" }, 1),
                     sknob ("strike", "Strike", 0, 1, 0),
                     schoice ("legacy", "Level", { "Current", "Old (ilanaSynth)" }, 0) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<BodyModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "acoustic_keys"; k.name = "Acoustic Keys"; k.category = "Shapers";
        k.inputs = { audioIn };
        k.outputs = { audioOut };
        k.params = { schoice ("board", "Soundboard", { "Off", "On" }, 1),
                     schoice ("model", "Model", { "Classic", "Dense" }, 0),
                     sknob ("mix", "Mix", 0, 1, 0.5f), sknob ("tone", "Tone", 0, 1, 0.5f), sknob ("size", "Size", 0, 1, 0.5f),
                     sknob ("pedal_res", "Pedal Res", 0, 1, 0.3f), sknob ("stretch", "Stretch", 0, 1, 0),
                     sknob ("key", "Key Noise", 0, 1, 0), sknob ("damper", "Damper", 0, 1, 0), sknob ("pedal", "Pedal Noise", 0, 1, 0) };
        k.runMode = RunMode::OnceDefault;
        k.create = [] { return std::make_unique<AcousticKeysModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "modal_body"; k.name = "Modal Body"; k.category = "Shapers";
        k.inputs = { audioIn, notesIn };
        k.outputs = { audioOut };
        std::vector<std::string> names;
        for (const auto& b : ModalEngineParts::bodies()) names.push_back (b.name);
        k.params = { schoice ("body", "Body", names, std::min (2, (int) names.size() - 1)),
                     schoice ("body_b", "Morph To", names, std::min (3, (int) names.size() - 1)),
                     sknob ("morph", "Morph", 0, 1, 0), sknob ("size", "Size", 0.25f, 4.0f, 1.0f, "x"),
                     sknob ("mix", "Mix", 0, 1, 0.6f), schoice ("direct", "Direct", { "Off", "On" }, 1),
                     sknob ("gain", "Gain", -24, 24, 0, "dB") };
        k.runMode = RunMode::OnceDefault;
        k.create = [] { return std::make_unique<ModalBodyModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "sympathetic"; k.name = "Sympathetic Strings"; k.category = "Shapers";
        k.inputs = { audioIn };
        k.outputs = { audioOut };
        k.params = { sknob ("amount", "Amount", 0, 1, 0.5f), sknob ("decay", "Decay", 0, 1, 0.75f),
                     schoice ("count", "Strings", { "1", "2", "3", "4", "5", "6" }, 2, 1.0f),
                     schoice ("scale", "Scale", { "Chromatic", "Major", "Minor", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Locrian",
                                                  "Harm. Minor", "Mel. Minor", "Maj. Penta", "Min. Penta", "Blues", "Whole Tone", "Hirajoshi", "Phryg. Dom." }, 0),
                     schoice ("root", "Root", { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0),
                     schoice ("manual", "Tuning", { "Scale", "Notes" }, 0) };
        const int defs[] { 48, 55, 60, 64, 67, 72 };
        for (int s = 0; s < 6; ++s) k.params.push_back (sknob ("note" + std::to_string (s + 1), "Note " + std::to_string (s + 1), 36, 96, (float) defs[s]));
        k.runMode = RunMode::OnceDefault;
        k.create = [] { return std::make_unique<SympatheticModule>(); };
        c.push_back (k);
    }
}
} // namespace ilm
