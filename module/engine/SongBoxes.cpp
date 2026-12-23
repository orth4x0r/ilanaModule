// ilanaModule step 1, slice 4: the boxes that make a patch a song.
//
// SEQUENCER: a step sequencer that is a note source of its own: a voice group
// like Notes In, its notes from its steps on the clock (the host's while it
// plays, else the engine's own at the host's tempo). Each step is a pitch
// (semitones from ROOT); DENSITY is the chance a step plays, SWING delays the
// odd steps. Several sequencers = several voice groups = a generative song in
// one plugin.
//
// MACROS: the plugin's macro knobs (1-8 or 9-16) as modulation outputs.
//
// MIDI OUT: the notes of the voice group cabled in, sent out of the plugin
// on a MIDI channel (to drive other instruments from a sequencer).
#include "Module.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include "dsp/Generative.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>

namespace ilm
{
namespace
{
ParamDef songKnob (std::string id, std::string name, float mn, float mx, float def, std::string unit = {})
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit);
    return p;
}

ParamDef songChoice (std::string id, std::string name, std::vector<std::string> choices, int def, float first = 0.0f)
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.kind = ParamKind::Choice;
    p.choices = std::move (choices);
    p.min = first; p.max = first + (float) p.choices.size() - 1.0f; p.def = (float) def;
    return p;
}

std::vector<std::string> numbers (int from, int to)
{
    std::vector<std::string> out;
    for (int v = from; v <= to; ++v) out.push_back (std::to_string (v));
    return out;
}

constexpr int numSteps = 16;
constexpr double rateBeats[] { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };

// The clock part of every step sequencer: steps on the beat grid (with
// swing), a note per playing step, held for GATE of a step. A subclass says
// which steps play and their pitch.
class StepSource : public Module
{
public:
    struct Layout { int steps, rate, gate, swing, velocity; };
    explicit StepSource (Layout l) : layout (l) {}

    // (Only prepare clears the clock: reset() may run per voice.)
    void prepare (double) override { lastStep = LLONG_MIN; held = -1; lastBeat = 0.0; offBeat = 0.0; }
    void reset() override {}

    // Per voice: the notes stream's gate, velocity and key, as Notes In.
    void process (const ProcessArgs& a) override
    {
        const auto* note = a.voiceNote;
        const float gate = note != nullptr && note->gate ? 1.0f : 0.0f;
        const float vel = note != nullptr ? note->velocity : 0.0f;
        const float key = note != nullptr && note->note >= 0 ? (float) (note->note - 60) / 60.0f : 0.0f;
        std::fill_n (a.modOut[1], a.n, gate);
        std::fill_n (a.modOut[2], a.n, vel);
        std::fill_n (a.modOut[3], a.n, key);
    }

    int generateNotes (const NoteGenArgs& a, NoteEvent* out, int max) override
    {
        int count = 0;
        auto emit = [&] (int note, float velocity)
        {
            if (count < max) out[count++] = { note, velocity };
        };
        const int rate = std::clamp ((int) a.params[layout.rate], 0, (int) std::size (rateBeats) - 1);
        const double stepBeats = rateBeats[rate];
        const double b0 = a.beat;
        const double b1 = b0 + (double) a.n * a.bpm / (60.0 * a.sampleRate);

        // A jump (the host moved its playhead, started, or the rate changed):
        // pick up at the next step from here.
        if (lastStep == LLONG_MIN || stepBeats != lastStepBeats || b0 < lastBeat - 1.0e-6 || b0 > lastBeat + 0.25)
            lastStep = (long long) std::floor (b0 / stepBeats + 1.0e-9) - 2;
        lastStepBeats = stepBeats;

        const int steps = std::clamp ((int) a.params[layout.steps], 1, numSteps);
        const double swing = std::clamp ((double) a.params[layout.swing], 0.0, 0.75);
        const double gate = std::clamp ((double) a.params[layout.gate], 0.02, 1.0);
        for (;;)
        {
            const long long next = lastStep + 1;
            const double at = (double) next * stepBeats + ((next & 1) != 0 ? swing * stepBeats : 0.0);
            if (held >= 0 && offBeat <= std::min (at, b1))
            {
                emit (held, 0.0f);
                held = -1;
            }
            if (at >= b1) break;
            lastStep = next;
            if (at < b0 - 1.0e-9) continue; // already past (before a jump's target)
            if (held >= 0)
            {
                emit (held, 0.0f);
                held = -1;
            }
            const int index = (int) (((next % steps) + steps) % steps);
            float velocity = std::clamp (a.params[layout.velocity], 0.01f, 1.0f);
            const int pitch = stepNote (index, steps, a.params, velocity);
            if (pitch < 0) continue;
            emit (std::clamp (pitch, 0, 127), velocity);
            held = std::clamp (pitch, 0, 127);
            offBeat = at + gate * stepBeats;
        }
        lastBeat = b1;
        return count;
    }

protected:
    // The note step `index` (of `steps`) plays, or -1 for a rest.
    virtual int stepNote (int index, int steps, const float* params, float& velocity) = 0;
    juce::Random random { 1 };

private:
    Layout layout;
    long long lastStep = LLONG_MIN;
    double lastStepBeats = 0.0, lastBeat = 0.0, offBeat = 0.0;
    int held = -1;
};

class SequencerModule final : public StepSource
{
public:
    enum { pVoices, pSteps, pRate, pGate, pSwing, pRoot, pDensity, pVelocity, pStep0 };
    SequencerModule() : StepSource ({ pSteps, pRate, pGate, pSwing, pVelocity }) {}
protected:
    int stepNote (int index, int, const float* p, float&) override
    {
        if (random.nextFloat() >= p[pDensity]) return -1;
        return (int) std::lround (p[pRoot] + std::round (p[pStep0 + index]));
    }
};

// EUCLID: PULSES hits spread as evenly as they go over STEPS (Bjorklund's
// pattern, by the bucket rule), turned by ROTATE. ACCENT raises the first hit.
class EuclidModule final : public StepSource
{
public:
    enum { pVoices, pSteps, pPulses, pRotate, pRate, pGate, pSwing, pNote, pVelocity, pAccent };
    EuclidModule() : StepSource ({ pSteps, pRate, pGate, pSwing, pVelocity }) {}

    static bool hit (int index, int steps, int pulses, int rotate)
    {
        pulses = std::clamp (pulses, 0, steps);
        if (pulses == 0) return false;
        const int i = ((index - rotate) % steps + steps) % steps;
        return (i * pulses) % steps < pulses;
    }
protected:
    int stepNote (int index, int steps, const float* p, float& velocity) override
    {
        if (! hit (index, steps, (int) p[pPulses], (int) p[pRotate])) return -1;
        if (((index - (int) p[pRotate]) % steps + steps) % steps == 0)
            velocity = std::clamp (velocity + p[pAccent], 0.01f, 1.0f);
        return (int) std::lround (p[pNote]);
    }
};

class MacrosModule final : public Module
{
public:
    void prepare (double sr) override { sampleRate = sr; }
    void process (const ProcessArgs& a) override
    {
        const int bank = (int) a.param (0) == 1 ? 8 : 0;
        const float k = 1.0f - std::exp (-1.0f / (0.01f * (float) sampleRate)); // 10 ms glide
        for (int m = 0; m < 8; ++m)
        {
            const float target = a.macros != nullptr ? a.macros[bank + m] : 0.0f;
            float now = smooth[(size_t) m];
            for (int i = 0; i < a.n; ++i)
            {
                now += (target - now) * k;
                a.modOut[m][i] = now;
            }
            smooth[(size_t) m] = now;
        }
    }
private:
    double sampleRate = 48000.0;
    std::array<float, 8> smooth {};
};


// ---------------------------------------------------------------- Arpeggiator
// ilanaSynth's ARP (processor/Sequencers.cpp) as a note source: it hears the
// host's keys (KEY LOW / HIGH, CHANNEL as Notes In) and plays its own notes
// from them in its voice group. The sustain pedal latches released keys.
// While the host plays, steps land on its beat grid; stopped, they count
// from the first key.
constexpr double arpDivBeats[] { 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 0.75, 0.375 };

// ------------------------------------------------------------------ Spray
// ilanaSynth's NOTE SPRAY and STRUM (dsp/Generative.h NoteSpray): every key
// throws extra notes around itself, snapped to the scale, spread in time,
// and chords can strum. A note source of its own that hears the host's keys.
class SprayModule final : public Module
{
public:
    enum { pVoices, pChannel, pLow, pHigh, pMode, pGlide, pGlideLegato, pBend,
           pSpray, pCount, pRange, pDirection, pSpread, pChance, pVelocity, pStrum, pStrumTime, pScale, pRoot, pSnap };

    void prepare (double rate) override { sampleRate = rate; in.ensureSize (2048); out.ensureSize (2048); spray.reset(); started.fill (0); numKeys = 0; }
    void reset() override {}
    void process (const ProcessArgs& a) override
    {
        const auto* note = a.voiceNote;
        std::fill_n (a.modOut[1], a.n, note != nullptr && note->gate ? 1.0f : 0.0f);
        std::fill_n (a.modOut[2], a.n, note != nullptr ? note->velocity : 0.0f);
        std::fill_n (a.modOut[3], a.n, note != nullptr && note->note >= 0 ? (float) (note->note - 60) / 60.0f : 0.0f);
        std::fill_n (a.modOut[4], a.n, note != nullptr ? note->random : 0.0f);
        const MidiControls none;
        const auto& c = a.controls != nullptr ? *a.controls : none;
        std::fill_n (a.modOut[5], a.n, c.wheel);
        std::fill_n (a.modOut[6], a.n, std::max (c.pressure, note != nullptr ? note->pressure : 0.0f));
        std::fill_n (a.modOut[7], a.n, c.expression);
        std::fill_n (a.modOut[8], a.n, c.bend);
    }
    void keyInput (int note, float velocity) override
    {
        if (numKeys >= (int) keys.size())
        {
            // Full: never lose a note-off; it takes the place of the newest note-on.
            if (note < 0 || velocity > 0.0f) return;
            for (int k = numKeys - 1; k >= 0; --k)
                if (keys[(size_t) k].note >= 0 && keys[(size_t) k].velocity > 0.0f) { keys[(size_t) k] = { note, velocity }; return; }
            return;
        }
        keys[(size_t) numKeys++] = { note, velocity };
    }
    int generateNotes (const NoteGenArgs& a, NoteEvent* events, int max) override
    {
        NoteSpray::Settings st;
        st.scale = (int) a.params[pScale];
        st.root = (int) a.params[pRoot];
        st.snapInput = a.params[pSnap] > 0.5f;
        st.sprayOn = a.params[pSpray] > 0.5f;
        st.count = std::clamp ((int) std::lround (a.params[pCount]), 1, 8);
        st.range = std::clamp ((int) std::lround (a.params[pRange]), 1, 24);
        st.direction = std::clamp ((int) a.params[pDirection], 0, 2);
        st.spreadSamples = (int) (a.params[pSpread] * 0.001 * sampleRate);
        st.chance = std::clamp (a.params[pChance], 0.0f, 1.0f);
        st.velocityRandom = std::clamp (a.params[pVelocity], 0.0f, 1.0f);
        st.strum = std::clamp ((int) a.params[pStrum], 0, 2);
        st.strumSamples = (int) (a.params[pStrumTime] * 0.001 * sampleRate);
        in.clear();
        for (int k = 0; k < numKeys; ++k)
        {
            const auto& key = keys[(size_t) k];
            if (key.note < 0) in.addEvent (juce::MidiMessage::allNotesOff (1), 0);
            else if (key.velocity > 0.0f) in.addEvent (juce::MidiMessage::noteOn (1, key.note, (juce::uint8) std::clamp ((int) std::lround (key.velocity * 127.0f), 1, 127)), 0);
            else in.addEvent (juce::MidiMessage::noteOff (1, key.note), 0);
        }
        numKeys = 0;
        spray.process (in, out, a.n, st);
        int count = 0;
        for (const auto m : out)
        {
            const auto msg = m.getMessage();
            if (msg.isAllNotesOff() || msg.isAllSoundOff()) { started.fill (0); continue; }
            // NoteSpray can start one pitch more than once (two keys' extra notes
            // landing on it, or a key's own pitch) and sends ONE note-off when the
            // last of them ends, while the engine frees one voice per note-off:
            // release every voice this pitch started, or the others hang.
            if (msg.isNoteOn())
            {
                if (count >= max) continue; // full: skip the start, never a note-off
                events[count++] = { msg.getNoteNumber(), (float) msg.getVelocity() / 127.0f };
                ++started[(size_t) (msg.getNoteNumber() & 127)];
            }
            else if (msg.isNoteOff())
            {
                auto& n = started[(size_t) (msg.getNoteNumber() & 127)];
                for (int k = 0; k < std::max (1, n) && count < max; ++k) events[count++] = { msg.getNoteNumber(), 0.0f };
                n = 0;
            }
        }
        return count;
    }
private:
    struct Key { int note = 0; float velocity = 0.0f; };
    std::array<Key, 256> keys {};
    std::array<int, 128> started {}; // voices started per pitch since its last note-off
    int numKeys = 0;
    double sampleRate = 48000.0;
    juce::MidiBuffer in, out;
    NoteSpray spray;
};

class ArpModule final : public Module
{
public:
    // (The params after the voice group's own: see addSongKinds.)
    enum { pVoices, pChannel, pLow, pHigh, pMode, pGlide, pGlideLegato, pBend,
           pPattern, pDiv, pOctaves, pGate, pChance, pScale, pRoot, pSteps, pVel1, pLen1 = pVel1 + 16, pPitch1 = pLen1 + 16,
           pRhythm = pPitch1 + 16, pEucSteps, pEucHits, pEucRotate,
           pProb1, pRange1 = pProb1 + 16, pRatchet1 = pRange1 + 16 };
    static constexpr int probability = 9; // PATTERN Probability: ilanaSynth's probability sequencer

    // (Audio is stopped: no key, sounding note or pattern place outlives it.)
    void prepare (double rate) override
    {
        sampleRate = rate;
        sustained.fill (false);
        pedalDown = wasPlaying = false;
        numHeld = numActive = numPending = 0;
        counter = gateRemaining = stepIndex = ratchetsLeft = ratchetCounter = 0;
        direction = 1;
        stepCount = 0;
        lastExactStep = 0.0;
    }
    void reset() override {}

    // Per voice: the note's gate, velocity and key and the controllers, as Notes In.
    void process (const ProcessArgs& a) override
    {
        const auto* note = a.voiceNote;
        std::fill_n (a.modOut[1], a.n, note != nullptr && note->gate ? 1.0f : 0.0f);
        std::fill_n (a.modOut[2], a.n, note != nullptr ? note->velocity : 0.0f);
        std::fill_n (a.modOut[3], a.n, note != nullptr && note->note >= 0 ? (float) (note->note - 60) / 60.0f : 0.0f);
        const MidiControls none;
        const auto& c = a.controls != nullptr ? *a.controls : none;
        std::fill_n (a.modOut[4], a.n, note != nullptr ? note->random : 0.0f);
        std::fill_n (a.modOut[5], a.n, c.wheel);
        std::fill_n (a.modOut[6], a.n, std::max (c.pressure, note != nullptr ? note->pressure : 0.0f));
        std::fill_n (a.modOut[7], a.n, c.expression);
        std::fill_n (a.modOut[8], a.n, c.bend);
    }

    void keyInput (int note, float velocity) override
    {
        const bool wasEmpty = numHeld == 0;
        if (note < 0)
        {
            numHeld = 0;
            sustained.fill (false);
        }
        else if (velocity > 0.0f)
        {
            sustained[(size_t) note] = false;
            if (! isHeld (note))
            {
                int k = numHeld++;
                while (k > 0 && held[(size_t) k - 1] > note) { held[(size_t) k] = held[(size_t) k - 1]; --k; }
                held[(size_t) k] = note;
            }
        }
        else if (pedalDown) { if (isHeld (note)) sustained[(size_t) note] = true; }
        else removeHeld (note);
        keysChanged (wasEmpty);
    }

    int generateNotes (const NoteGenArgs& a, NoteEvent* out, int max) override
    {
        count = 0; outBuf = out; outMax = max; inGenerate = true;
        // NoteOffs queued by key releases between steps go out first.
        {
            int kept = 0;
            for (int k = 0; k < numPending; ++k)
            {
                if (count < outMax) out[count++] = { pending[(size_t) k], 0.0f };
                else pending[(size_t) kept++] = pending[(size_t) k];
            }
            numPending = kept;
        }
        const bool wasEmpty = numHeld == 0;
        const bool pedal = a.controls != nullptr && a.controls->cc[64] >= 0.5f;
        if (pedalDown && ! pedal)
        {
            for (int k = numHeld; --k >= 0;)
                if (sustained[(size_t) held[(size_t) k]]) removeHeld (held[(size_t) k]);
            sustained.fill (false);
        }
        pedalDown = pedal;
        keysChanged (wasEmpty);
        // A host stop drops every key (a clip whose note-offs never come must not leave the arp running).
        if (wasPlaying && ! a.playing)
        {
            numHeld = 0;
            releaseSounding();
            counter = 0; stepIndex = 0; direction = 1;
        }
        wasPlaying = a.playing;

        const double bpm = std::max (20.0, a.bpm);
        beats = arpDivBeats[std::clamp ((int) a.params[pDiv], 0, (int) std::size (arpDivBeats) - 1)];
        exactStep = 60.0 / bpm * beats * sampleRate;
        const int samplesPerStep = std::max (16, (int) exactStep);
        const float gate = std::clamp (a.params[pGate], 0.05f, 1.0f);
        const int gateSamples = std::max (8, (int) ((float) samplesPerStep * gate));
        const auto beatAt = [&] (int pos) { return a.beat + (double) pos / sampleRate * (bpm / 60.0); };
        const auto toNextStep = [&] (int pos)
        {
            if (! a.playing || exactStep < 1.0) return samplesPerStep;
            const double stepPos = beatAt (pos) / beats;
            double toNext = (1.0 - (stepPos - std::floor (stepPos))) * exactStep;
            if (toNext < exactStep * 0.25) toNext += exactStep;
            return std::max (16, (int) std::lround (toNext));
        };
        // A DIV or tempo change: the old step's countdown must not outlast the new step.
        if (exactStep != lastExactStep)
        {
            if (lastExactStep > 0.0 && counter > 0) counter = std::min (counter, toNextStep (0));
            lastExactStep = exactStep;
        }

        int pos = 0;
        while (pos < a.n)
        {
            const bool sounding = numActive > 0;
            if (sounding && (gateRemaining <= 0 || numHeld == 0)) releaseSounding();
            if (numHeld == 0) break;
            if (counter <= 0)
            {
                // A step: its number from the host's grid while it plays, else counted.
                const long long number = a.playing ? (long long) std::llround (beatAt (pos) / beats) : stepCount;
                ++stepCount;
                releaseSounding();
                ratchetsLeft = 0;
                // EUCLID (ilanaSynth's Euclid in Notes mode): its off-beats rest.
                if (a.params[pRhythm] > 0.5f)
                {
                    const int eSteps = std::clamp ((int) std::lround (a.params[pEucSteps]), 2, 32);
                    if (! euclidHit ((int) (((number % eSteps) + eSteps) % eSteps), std::clamp ((int) std::lround (a.params[pEucHits]), 0, 32),
                                     eSteps, std::clamp ((int) std::lround (a.params[pEucRotate]), 0, 31)))
                    {
                        gateRemaining = gateSamples;
                        counter = toNextStep (pos);
                        continue;
                    }
                }
                if ((int) a.params[pPattern] == probability)
                {
                    // A held key, raised by up to RANGE and snapped to the scale,
                    // played RATCHET times in the step, at the step's CHANCE.
                    const int steps = std::clamp ((int) std::lround (a.params[pSteps]), 1, 16);
                    const int lane = (int) (((number % steps) + steps) % steps);
                    const int range = std::clamp ((int) std::lround (a.params[pRange1 + lane]), 0, 24);
                    const int ratchet = std::clamp ((int) std::lround (a.params[pRatchet1 + lane]), 1, 4);
                    if (random.nextFloat() < a.params[pProb1 + lane])
                    {
                        int note = held[(size_t) random.nextInt (numHeld)] + (range > 0 ? random.nextInt (range + 1) : 0);
                        if ((int) a.params[pScale] > 0) note = Scales::quantize (note, (int) a.params[pScale], (int) a.params[pRoot]);
                        note = std::clamp (note, 0, 127);
                        ratchetInterval = std::max (8, samplesPerStep / ratchet);
                        play (note, 100);
                        gateRemaining = std::max (4, (int) ((float) ratchetInterval * gate));
                        ratchetNote = note;
                        ratchetsLeft = ratchet - 1;
                        ratchetCounter = ratchetInterval;
                    }
                    else gateRemaining = gateSamples;
                    counter = toNextStep (pos);
                    continue;
                }
                const int mode = std::clamp ((int) a.params[pPattern], 0, 8);
                const int octaves = std::clamp ((int) a.params[pOctaves], 1, 4);
                const int note = selectNote (mode, octaves, a.params);
                const float chance = std::clamp (a.params[pChance], 0.0f, 1.0f);
                bool rest = note < 0 || (chance < 1.0f && random.nextFloat() >= chance);
                const int steps = std::clamp ((int) std::lround (a.params[pSteps]), 1, 16);
                const int lane = (int) (((number % steps) + steps) % steps);
                const float length = a.params[pLen1 + lane];
                const int velocity = std::clamp ((int) std::lround (a.params[pVel1 + lane]), 1, 127);
                const int transpose = std::clamp ((int) std::lround (a.params[pPitch1 + lane]), -12, 12);
                rest = rest || length < 0.005f;
                int stepGate = gateSamples;
                if (length != 1.0f) stepGate = std::max (8, (int) ((float) samplesPerStep * gate * length));
                if (! rest)
                {
                    if (mode == 7)
                        for (int k = 0; k < numChord; ++k) play (std::clamp (chord[(size_t) k] + transpose, 0, 127), velocity);
                    else play (std::clamp (note + transpose, 0, 127), velocity);
                }
                gateRemaining = stepGate;
                counter = toNextStep (pos);
            }
            else if (ratchetsLeft > 0 && ratchetCounter <= 0)
            {
                // The next repeat of a ratcheted step.
                releaseSounding();
                play (ratchetNote, 100);
                gateRemaining = std::max (4, (int) ((float) ratchetInterval * gate));
                ratchetCounter = ratchetInterval;
                --ratchetsLeft;
            }
            int advance = std::min (a.n - pos, counter);
            if (numActive > 0 && gateRemaining > 0) advance = std::min (advance, gateRemaining);
            if (ratchetsLeft > 0) advance = std::min (advance, ratchetCounter);
            advance = std::max (1, advance);
            counter -= advance;
            gateRemaining -= advance;
            ratchetCounter -= advance;
            pos += advance;
        }
        inGenerate = false;
        outBuf = nullptr; outMax = 0;
        const int produced = count;
        count = 0;
        return produced;
    }

private:
    bool isHeld (int note) const
    {
        for (int k = 0; k < numHeld; ++k) if (held[(size_t) k] == note) return true;
        return false;
    }
    void removeHeld (int note)
    {
        for (int k = 0; k < numHeld; ++k)
            if (held[(size_t) k] == note)
            {
                for (int j = k; j + 1 < numHeld; ++j) held[(size_t) j] = held[(size_t) j + 1];
                --numHeld;
                return;
            }
    }
    // The first key starts the pattern from its top; the last one let go stops it.
    void keysChanged (bool wasEmpty)
    {
        if (numHeld == 0 && ! wasEmpty) { releaseSounding(); counter = 0; }
        else if (wasEmpty && numHeld > 0) { counter = 0; stepCount = 0; stepIndex = 0; direction = 1; }
    }
    void emit (int note, float velocity)
    {
        if (inGenerate && outBuf != nullptr && count < outMax) outBuf[count++] = { note, velocity };
    }
    void play (int note, int velocity)
    {
        emit (note, (float) velocity / 127.0f);
        if (numActive < (int) active.size()) active[(size_t) numActive++] = note;
    }
    void releaseSounding()
    {
        for (int k = 0; k < numActive; ++k)
        {
            if (inGenerate) emit (active[(size_t) k], 0.0f);
            else if (numPending < (int) pending.size()) pending[(size_t) numPending++] = active[(size_t) k];
        }
        numActive = 0;
        gateRemaining = 0;
    }

    // ilanaSynth's selectArpNote.
    int selectNote (int mode, int octaves, const float* params)
    {
        const int n = numHeld;
        if (n == 0) return 60;
        const int total = n * octaves;
        const auto valid = [] (int note) { return note <= 127 ? note : -1; };
        if (mode == 7)
        {
            numChord = 0;
            for (int o = 0; o < octaves; ++o)
                for (int k = 0; k < n; ++k)
                    if (held[(size_t) k] + 12 * o <= 127 && numChord < (int) chord.size()) chord[(size_t) numChord++] = held[(size_t) k] + 12 * o;
            return numChord == 0 ? -1 : chord[0];
        }
        if (mode == 3) return valid (held[(size_t) random.nextInt (n)] + 12 * random.nextInt (octaves));
        if (mode == 8)
        {
            const int scale = (int) params[pScale];
            if (scale <= 0) return valid (held[(size_t) random.nextInt (n)] + 12 * random.nextInt (octaves));
            const int low = held[0];
            const int span = std::max (12 * octaves, held[(size_t) n - 1] - low + 1);
            return valid (Scales::quantize (std::min (127, low + random.nextInt (span)), scale, (int) params[pRoot]));
        }
        if (total <= 1) return held[0];
        int index = 0;
        switch (mode)
        {
            case 2: case 4:
                stepIndex = std::clamp (stepIndex, 0, total - 1);
                index = mode == 2 ? stepIndex : total - 1 - stepIndex;
                stepIndex += direction;
                if (stepIndex >= total - 1 || stepIndex <= 0) direction = -direction;
                stepIndex = std::clamp (stepIndex, 0, total - 1);
                break;
            case 5:
                index = (stepIndex % 2 == 0) ? (stepIndex / 2) : (total - 1 - stepIndex / 2);
                stepIndex = (stepIndex + 1) % total;
                break;
            case 6:
                stepIndex = (stepIndex + (random.nextBool() ? 1 : total - 1)) % total;
                index = stepIndex;
                break;
            default:
                index = mode == 1 ? total - 1 - (stepIndex % total) : (stepIndex % total);
                stepIndex = (stepIndex + 1) % total;
                break;
        }
        index = std::clamp (index, 0, total - 1);
        return valid (held[(size_t) (index % n)] + 12 * (index / n));
    }

    double sampleRate = 48000.0, beats = 0.5, exactStep = 12000.0;
    std::array<int, 128> held {};
    std::array<bool, 128> sustained {};
    int numHeld = 0;
    bool pedalDown = false, wasPlaying = false;
    std::array<int, 64> active {}, chord {};
    int numActive = 0, numChord = 0;
    int counter = 0, gateRemaining = 0, stepIndex = 0, direction = 1;
    int ratchetsLeft = 0, ratchetCounter = 0, ratchetInterval = 0, ratchetNote = 60;
    long long stepCount = 0;
    juce::Random random { 0xa49 };
    NoteEvent* outBuf = nullptr;
    int count = 0, outMax = 0;
    bool inGenerate = false;
    std::array<int, 64> pending {};
    int numPending = 0;
    double lastExactStep = 0.0;
};

// CV TO NOTES: a note source played by signals (the split Sequencer's
// parts, or any modulation): a note starts when GATE rises (or TRIG fires,
// or PITCH moves, while it is high) at ROOT + PITCH semitones, and ends when
// GATE falls. Its inputs are read at the end of each step, so notes land one
// step (1.3 ms) after the signal.
class CvNotesModule final : public StepSource
{
public:
    enum { pVoices, pRoot, pVelocity };
    enum { inGate, inPitch, inVelocity, inTrig };
    CvNotesModule() : StepSource ({ 0, 0, 0, 0, 0 }) {}
    void prepare (double rate) override { StepSource::prepare (rate); wasGate = false; held = -1; }

    int generateNotes (const NoteGenArgs& a, NoteEvent* out, int max) override
    {
        int count = 0;
        auto emit = [&] (int note, float velocity) { if (count < max) out[count++] = { note, velocity }; };
        auto in = [&] (int port) { return a.inputs != nullptr && a.connected != nullptr && a.connected[port] ? a.inputs[port] : 0.0f; };
        const bool gate = in (inGate) > 0.5f;
        const bool trig = a.peaks != nullptr && a.connected != nullptr && a.connected[inTrig] && a.peaks[inTrig] > 0.5f;
        const int pitch = std::clamp ((int) std::lround (a.params[pRoot] + std::round (in (inPitch))), 0, 127);
        float velocity = a.connected != nullptr && a.connected[inVelocity] ? in (inVelocity) : a.params[pVelocity];
        velocity = std::clamp (velocity, 0.01f, 1.0f);
        if (gate && (! wasGate || trig || pitch != held))
        {
            if (held >= 0) emit (held, 0.0f);
            emit (pitch, velocity);
            held = pitch;
        }
        else if (! gate && held >= 0)
        {
            emit (held, 0.0f);
            held = -1;
        }
        wasGate = gate;
        return count;
    }

protected:
    int stepNote (int, int, const float*, float&) override { return -1; }

private:
    bool wasGate = false;
    int held = -1;
};

class MidiOutModule final : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs&) override {} // the engine sends the notes (Engine::sendMidi)
};
} // namespace

void addSongKinds (std::vector<KindDef>& c)
{
    {
        KindDef k; k.id = "seq"; k.name = "Sequencer"; k.category = "Notes";
        k.outputs = { { "notes", "Notes", PortType::Notes }, { "gate", "Gate", PortType::Mod },
                      { "velocity", "Velocity", PortType::Mod }, { "key", "Key", PortType::Mod } };
        k.params = { songChoice ("voices", "Voices", numbers (1, maxVoices), 8, 1.0f),
                     songChoice ("steps", "Steps", numbers (1, numSteps), numSteps, 1.0f),
                     songChoice ("rate", "Rate", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3),
                     songKnob ("gate", "Gate", 0.02f, 1.0f, 0.5f), songKnob ("swing", "Swing", 0.0f, 0.75f, 0.0f),
                     songKnob ("root", "Root", 24, 96, 48), songKnob ("density", "Density", 0, 1, 1),
                     songKnob ("velocity", "Velocity", 0, 1, 0.8f) };
        static const int pattern[numSteps] { 0, 12, 7, 3, 0, 10, 7, 15, 0, 12, 7, 3, 5, 10, 7, 19 };
        for (int s = 0; s < numSteps; ++s)
            k.params.push_back (songKnob ("step" + std::to_string (s + 1), "Step " + std::to_string (s + 1), -24, 24, (float) pattern[s], "st"));
        k.runMode = RunMode::PerNoteOnly;
        k.noteSource = true;
        k.create = [] { return std::make_unique<SequencerModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "cv_notes"; k.name = "CV to Notes"; k.category = "Notes";
        k.inputs = { { "gate", "Gate", PortType::Mod }, { "pitch", "Pitch (st)", PortType::Mod },
                     { "velocity", "Velocity", PortType::Mod }, { "trig", "Trig", PortType::Mod } };
        k.outputs = { { "notes", "Notes", PortType::Notes }, { "gate", "Gate", PortType::Mod },
                      { "velocity", "Velocity", PortType::Mod }, { "key", "Key", PortType::Mod } };
        k.params = { songChoice ("voices", "Voices", numbers (1, maxVoices), 8, 1.0f), songKnob ("root", "Root", 24, 96, 48),
                     songKnob ("velocity", "Velocity", 0, 1, 0.8f) };
        k.runMode = RunMode::PerNoteOnly;
        k.noteSource = true;
        k.create = [] { return std::make_unique<CvNotesModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "euclid"; k.name = "Euclid"; k.category = "Notes";
        k.outputs = { { "notes", "Notes", PortType::Notes }, { "gate", "Gate", PortType::Mod },
                      { "velocity", "Velocity", PortType::Mod }, { "key", "Key", PortType::Mod } };
        k.params = { songChoice ("voices", "Voices", numbers (1, maxVoices), 3, 1.0f),
                     songChoice ("steps", "Steps", numbers (1, numSteps), numSteps, 1.0f),
                     songChoice ("pulses", "Pulses", numbers (0, numSteps), 5),
                     songChoice ("rotate", "Rotate", numbers (0, numSteps - 1), 0),
                     songChoice ("rate", "Rate", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3),
                     songKnob ("gate", "Gate", 0.02f, 1.0f, 0.5f), songKnob ("swing", "Swing", 0.0f, 0.75f, 0.0f),
                     songKnob ("note", "Note", 24, 96, 36), songKnob ("velocity", "Velocity", 0, 1, 0.7f),
                     songKnob ("accent", "Accent", 0, 1, 0.3f) };
        k.runMode = RunMode::PerNoteOnly;
        k.noteSource = true;
        k.create = [] { return std::make_unique<EuclidModule>(); };
        c.push_back (k);
    }
    {
        // The voice group's own knobs first (as Notes In: the engine reads them by name), then the arp's.
        KindDef k; k.id = "arp"; k.name = "Arpeggiator"; k.category = "Notes";
        k.outputs = { { "notes", "Notes", PortType::Notes }, { "gate", "Gate", PortType::Mod },
                      { "velocity", "Velocity", PortType::Mod }, { "key", "Key", PortType::Mod },
                      { "random", "Random", PortType::Mod }, { "wheel", "Mod Wheel", PortType::Mod },
                      { "pressure", "Pressure", PortType::Mod }, { "expression", "Expression", PortType::Mod },
                      { "bend", "Bend", PortType::Mod } };
        static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        std::vector<std::string> keys;
        for (int key = 0; key < 128; ++key) keys.push_back (std::string (names[key % 12]) + std::to_string (key / 12 - 2));
        std::vector<std::string> channels { "All" };
        for (int ch = 1; ch <= 16; ++ch) channels.push_back (std::to_string (ch));
        k.params = { songChoice ("voices", "Voices", numbers (1, maxVoices), 8, 1.0f), songChoice ("channel", "Channel", channels, 0),
                     songChoice ("low", "Key Low", keys, 0), songChoice ("high", "Key High", keys, 127),
                     songChoice ("mode", "Mode", { "Poly", "Mono", "Legato" }, 0), songKnob ("glide", "Glide", 0, 5, 0, "s"),
                     songChoice ("glide_legato", "Glide Legato Only", { "Off", "On" }, 0),
                     songChoice ("bend", "Bend Range", numbers (0, 24), 2),
                     songChoice ("pattern", "Pattern", { "Up", "Down", "UpDown", "Random", "DownUp", "Converge", "Walk", "Chord", "Scale Random", "Probability" }, 0),
                     songChoice ("div", "Rate", { "1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/4T", "1/8T", "1/16T", "1/8D", "1/16D" }, 3),
                     songChoice ("octaves", "Octaves", numbers (1, 4), 1, 1.0f), songKnob ("gate", "Gate", 0.05f, 1.0f, 0.5f),
                     songKnob ("chance", "Chance", 0, 1, 1),
                     songChoice ("scale", "Scale", { "Off", "Major", "Minor", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Locrian",
                                                     "Harm. Minor", "Mel. Minor", "Maj. Penta", "Min. Penta", "Blues", "Whole Tone", "Hirajoshi", "Phryg. Dom." }, 0),
                     songChoice ("root", "Root", { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0),
                     songChoice ("steps", "Steps", numbers (1, numSteps), numSteps, 1.0f) };
        k.params[5].skew = 0.35f;
        for (int s = 1; s <= numSteps; ++s) k.params.push_back (songKnob ("vel" + std::to_string (s), "Velocity " + std::to_string (s), 1, 127, 100));
        for (int s = 1; s <= numSteps; ++s) k.params.push_back (songKnob ("len" + std::to_string (s), "Gate " + std::to_string (s), 0, 2, 1));
        for (int s = 1; s <= numSteps; ++s) k.params.push_back (songKnob ("pitch" + std::to_string (s), "Transpose " + std::to_string (s), -12, 12, 0, "st"));
        // Appended: a Euclid rhythm over the steps (its off-beats rest).
        k.params.push_back (songChoice ("rhythm", "Rhythm", { "Every Step", "Euclid" }, 0));
        k.params.push_back (songChoice ("euc_steps", "Euclid Steps", numbers (2, 32), 16, 2.0f));
        k.params.push_back (songChoice ("euc_hits", "Euclid Hits", numbers (0, 32), 5));
        k.params.push_back (songChoice ("euc_rotate", "Euclid Rotate", numbers (0, 31), 0));
        // Appended: PATTERN Probability's lanes (ilanaSynth's probability sequencer).
        for (int s = 1; s <= numSteps; ++s) k.params.push_back (songKnob ("prob" + std::to_string (s), "Chance " + std::to_string (s), 0, 1, 1));
        for (int s = 1; s <= numSteps; ++s) k.params.push_back (songChoice ("range" + std::to_string (s), "Range " + std::to_string (s), numbers (0, 24), 0));
        for (int s = 1; s <= numSteps; ++s) k.params.push_back (songChoice ("ratchet" + std::to_string (s), "Ratchet " + std::to_string (s), numbers (1, 4), 1, 1.0f));
        k.runMode = RunMode::PerNoteOnly;
        k.noteSource = true;
        k.takesKeys = true;
        k.create = [] { return std::make_unique<ArpModule>(); };
        c.push_back (k);
    }
    {
        // The voice group's own knobs first (as Notes In), then the spray's.
        KindDef k; k.id = "spray"; k.name = "Spray"; k.category = "Notes";
        k.outputs = { { "notes", "Notes", PortType::Notes }, { "gate", "Gate", PortType::Mod },
                      { "velocity", "Velocity", PortType::Mod }, { "key", "Key", PortType::Mod },
                      { "random", "Random", PortType::Mod }, { "wheel", "Mod Wheel", PortType::Mod },
                      { "pressure", "Pressure", PortType::Mod }, { "expression", "Expression", PortType::Mod },
                      { "bend", "Bend", PortType::Mod } };
        static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        std::vector<std::string> keys;
        for (int key = 0; key < 128; ++key) keys.push_back (std::string (names[key % 12]) + std::to_string (key / 12 - 2));
        std::vector<std::string> channels { "All" };
        for (int ch = 1; ch <= 16; ++ch) channels.push_back (std::to_string (ch));
        k.params = { songChoice ("voices", "Voices", numbers (1, maxVoices), 8, 1.0f), songChoice ("channel", "Channel", channels, 0),
                     songChoice ("low", "Key Low", keys, 0), songChoice ("high", "Key High", keys, 127),
                     songChoice ("mode", "Mode", { "Poly", "Mono", "Legato" }, 0), songKnob ("glide", "Glide", 0, 5, 0, "s"),
                     songChoice ("glide_legato", "Glide Legato Only", { "Off", "On" }, 0),
                     songChoice ("bend", "Bend Range", numbers (0, 24), 2),
                     songChoice ("spray", "Spray", { "Off", "On" }, 1),
                     songChoice ("count", "Notes", numbers (1, 8), 2, 1.0f), songChoice ("range", "Range", numbers (1, 24), 11, 1.0f),
                     songChoice ("direction", "Direction", { "Up", "Down", "Both" }, 2),
                     songKnob ("spread", "Spread", 0, 2000, 0, "ms"), songKnob ("chance", "Chance", 0, 1, 1),
                     songKnob ("velocity", "Vel Random", 0, 1, 0.3f),
                     songChoice ("strum", "Strum", { "Off", "Up", "Down" }, 0), songKnob ("strum_time", "Strum Time", 2, 250, 30, "ms"),
                     songChoice ("scale", "Scale", { "Off", "Major", "Minor", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Locrian",
                                                     "Harm. Minor", "Mel. Minor", "Maj. Penta", "Min. Penta", "Blues", "Whole Tone", "Hirajoshi", "Phryg. Dom." }, 0),
                     songChoice ("root", "Root", { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0),
                     songChoice ("snap", "Snap Keys", { "Off", "On" }, 0) };
        k.params[5].skew = 0.35f;
        k.params[12].skew = 0.4f;
        k.params[16].skew = 0.5f;
        k.sections = { { "SPRAY", { "spray", "count", "range", "direction", "spread", "chance", "velocity" } },
                       { "STRUM", { "strum", "strum_time" } },
                       { "SCALE", { "scale", "root", "snap" } },
                       { "VOICES", { "voices", "channel", "low", "high", "mode", "glide", "glide_legato", "bend" } } };
        k.runMode = RunMode::PerNoteOnly;
        k.noteSource = true;
        k.takesKeys = true;
        k.create = [] { return std::make_unique<SprayModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "macros"; k.name = "Macros"; k.category = "Modulators";
        for (int m = 1; m <= 8; ++m)
            k.outputs.push_back ({ "m" + std::to_string (m), "Macro " + std::to_string (m), PortType::Mod });
        k.params = { songChoice ("bank", "Macros", { "1-8", "9-16" }, 0) };
        k.runMode = RunMode::OnceOnly;
        k.create = [] { return std::make_unique<MacrosModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "midi_out"; k.name = "MIDI Out"; k.category = "Outputs";
        k.inputs = { { "notes", "Notes", PortType::Notes } };
        k.params = { songChoice ("channel", "Channel", numbers (1, 16), 1, 1.0f) };
        k.runMode = RunMode::OnceOnly;
        k.create = [] { return std::make_unique<MidiOutModule>(); };
        c.push_back (k);
    }
}
} // namespace ilm
