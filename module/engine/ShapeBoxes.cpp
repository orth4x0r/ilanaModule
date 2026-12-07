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

#include "dsp/MaterialBody.h"
#include "dsp/ResonatorBank.h"
#include "dsp/WestCoast.h"

#include <algorithm>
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
    enum { pType, pAmount, pDecay, pMaterial, pSize, pOffset, pKeytrack, pQuality, pStrike };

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
        bodyL.configure (type - 1, a.param (pMaterial), a.param (pSize), decay, bodyHz, quality, -1.0f);
        bodyR.configure (type - 1, a.param (pMaterial), a.param (pSize), decay, bodyHz, quality, 1.0f);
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
                     sknob ("strike", "Strike", 0, 1, 0) };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<BodyModule>(); };
        c.push_back (k);
    }
}
} // namespace ilm
