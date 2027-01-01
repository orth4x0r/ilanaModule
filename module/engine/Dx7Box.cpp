// ilanaModule step 1c: the DX7 box. Six sine operators on one of the DX7's
// 32 algorithms, each with the DX7's own envelope, keyboard and velocity
// scaling, pitch envelope and LFO: ilanaSynth's Operator Env engine
// (dsp/Dx7Engine.h, msfa's maths) playing a voice from a bank. The voice is
// the box's file (Dx7Bank.h); VOICE picks one of a bank's 32. OP 1-6 scale
// each operator's level as ilanaSynth's FM / DX7 oscillators' LEVEL does
// (0.5 = the voice's own, more pushes a modulator past it).
#include "Dx7Bank.h"
#include "Module.h"
#include "Tables.h"

#include "dsp/Wavetable.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>

namespace ilm
{
// ------------------------------------------------------------------ banks
namespace
{
const unsigned char romBanks[][4096] = {
#include "Dx7Banks.inc"
};
const char* const romNames[] { "ROM 1A", "ROM 1B", "ROM 2A", "ROM 2B", "ROM 3A", "ROM 3B", "ROM 4A", "ROM 4B" };
constexpr int numRoms = (int) (sizeof (romBanks) / sizeof (romBanks[0]));

std::mutex bankLock;
std::map<std::string, std::shared_ptr<const Dx7Bank>>& bankCache()
{
    static std::map<std::string, std::shared_ptr<const Dx7Bank>> c;
    return c;
}
// A failed load keeps its error and time: retried after a few seconds (paint calls this).
struct Failure { std::string why; std::uint32_t at; };
std::map<std::string, Failure>& bankFailures()
{
    static std::map<std::string, Failure> c;
    return c;
}

void addVoice (Dx7Bank& bank, const Dx7::Voice& v)
{
    bank.voices.push_back (v);
    auto name = juce::String (Dx7::name (v)).trim();
    if (name.containsChar ('(') && ! name.containsChar (')')) // (a bank's name after it, cut off at ten letters: "CLARINET (")
        name = name.upToFirstOccurrenceOf ("(", false, false).trim();
    bank.names.push_back (name.isEmpty() ? "Voice " + std::to_string (bank.voices.size()) : name.toStdString());
}

// A 32-voice bulk dump (format 9) or single voices (format 0), as ilanaSynth reads them.
void readSyx (Dx7Bank& bank, const std::uint8_t* bytes, int size)
{
    for (int start = 0; start + 6 < size; ++start)
    {
        if (bytes[start] != 0xF0 || bytes[start + 1] != 0x43) continue;
        const auto format = bytes[start + 3];
        if (format == 9 && start + 6 + 4096 <= size)
        {
            for (int i = 0; i < 32; ++i) addVoice (bank, Dx7::unpack (bytes + start + 6 + i * 128));
            start += 6 + 4096;
        }
        else if (format == 0 && start + 6 + 155 <= size)
        {
            Dx7::Voice v {};
            std::memcpy (v.data(), bytes + start + 6, 155);
            v[155] = 0x3f;
            Dx7::clampRanges (v);
            addVoice (bank, v);
            start += 6 + 155;
        }
    }
}

std::shared_ptr<const Dx7Bank> makeBank (const std::string& key, std::string& error)
{
    auto bank = std::make_shared<Dx7Bank>();
    if (key.rfind ("factory:", 0) == 0)
    {
        const int index = std::clamp (std::atoi (key.c_str() + 8), 0, numRoms - 1);
        for (int i = 0; i < 32; ++i) addVoice (*bank, Dx7::unpack (romBanks[index] + i * 128));
    }
    else if (key.rfind ("dx7:", 0) == 0)
    {
        juce::MemoryBlock raw;
        raw.loadFromHexString (juce::String (key.substr (4)));
        if (raw.getSize() != (size_t) Dx7::voiceBytes) { error = "not a DX7 voice"; return nullptr; }
        Dx7::Voice v {};
        std::memcpy (v.data(), raw.getData(), (size_t) Dx7::voiceBytes);
        Dx7::clampRanges (v);
        addVoice (*bank, v);
    }
    else
    {
        const juce::File file (juce::String::fromUTF8 (key.c_str()));
        juce::MemoryBlock raw;
        if (! file.existsAsFile() || ! file.loadFileAsData (raw)) { error = "can't read " + file.getFileName().toStdString(); return nullptr; }
        readSyx (*bank, static_cast<const std::uint8_t*> (raw.getData()), (int) raw.getSize());
        if (bank->voices.empty()) { error = file.getFileName().toStdString() + " holds no DX7 voices"; return nullptr; }
    }
    return bank;
}
} // namespace

std::shared_ptr<const Dx7Bank> loadDx7Bank (const std::string& data, std::string* error)
{
    const std::string key = data.empty() ? "factory:0" : data;
    {
        const std::lock_guard<std::mutex> hold (bankLock);
        if (auto it = bankCache().find (key); it != bankCache().end())
        {
            return it->second;
        }
        if (auto f = bankFailures().find (key); f != bankFailures().end())
        {
            if (juce::Time::getMillisecondCounter() - f->second.at < 3000)
            {
                if (error != nullptr) *error = f->second.why.empty() ? "can't load " + key : f->second.why;
                return nullptr;
            }
        }
    }
    std::string why;
    auto bank = makeBank (key, why);
    const std::lock_guard<std::mutex> hold (bankLock);
    if (bank != nullptr) { bankCache()[key] = bank; bankFailures().erase (key); }
    else bankFailures()[key] = { why, juce::Time::getMillisecondCounter() };
    if (error != nullptr) *error = why;
    return bank;
}

std::string dx7BankName (const std::string& data)
{
    if (data.empty() || data.rfind ("factory:", 0) == 0)
        return dx7FactoryBankName (data.empty() ? 0 : std::atoi (data.c_str() + 8));
    if (data.rfind ("dx7:", 0) == 0)
    {
        const auto bank = loadDx7Bank (data);
        return bank != nullptr && ! bank->names.empty() ? bank->names[0] : "DX7 voice";
    }
    return juce::File (juce::String::fromUTF8 (data.c_str())).getFileName().toStdString();
}

int numDx7FactoryBanks() { return numRoms; }
std::string dx7FactoryBankName (int index) { return romNames[std::clamp (index, 0, numRoms - 1)]; }

std::string dx7VoiceData (const Dx7::Voice& voice)
{
    return "dx7:" + juce::String::toHexString (voice.data(), (int) voice.size(), 0).toStdString();
}

// ------------------------------------------------------------------ the box
namespace
{
enum { pVoice, pLevel, pSemi, pFine, pOp1, pLfoRate = pOp1 + 6, pPmd, pAmd, pPitch, pTable1, pFrame1 = pTable1 + 6 };
constexpr int sineTable = 8; // ilanaSynth's factory "Sine": the DX7's own sine here

// Dexed's output is the carriers' sum / 16 (Voice::dx7CarrierScale); LEVEL
// 0.7 (the default) plays it at 1.4 times that.
constexpr float outScale = 2.0f / 16.0f;

class Dx7Module final : public Module
{
public:
    void setData (const std::string& data) override
    {
        holder = loadDx7Bank (data);
        bank.store (holder.get(), std::memory_order_release);
    }
    void prepare (double rate) override { sampleRate = rate; reset(); }
    void warm (const float* params) override
    {
        for (int k = 0; k < 6; ++k)
            if (const int t = (int) params[pTable1 + k]; t != sineTable) Tables::warm (t);
    }
    void reset() override
    {
        playing = false;
        wasGate = false;
        phase.fill (0.0);
        y.fill (0.0f);
        fb.fill (0.0f);
        count = 0;
    }
    bool holdsVoice() const override { return true; }
    bool voiceActive() const override { return playing && note.isActive(); }

    void process (const ProcessArgs& a) override
    {
        const auto* n = a.connected[0] && a.notesIn[0] != nullptr ? a.notesIn[0] : a.voiceNote;
        float* L = a.audioOut[0][0];
        float* R = a.audioOut[0][1];
        if (n != nullptr && n->started && n->note >= 0)
            start (*n, a);
        else if (playing)
            followLfoKnobs (a);
        // keyDown is set by start(), so a note-on+off inside one step still releases.
        if (playing && wasGate && (n == nullptr || ! n->gate))
        {
            note.keyUp();
            wasGate = false;
        }
        if (! playing || ! note.isActive())
        {
            std::fill (L, L + a.n, 0.0f);
            std::fill (R, R + a.n, 0.0f);
            playing = playing && note.isActive();
            return;
        }

        const double baseHz = n != nullptr && n->note >= 0 ? n->hz : 261.63;
        const double shift = std::exp2 ((a.param (pSemi) + a.param (pPitch) + transpose + a.param (pFine) / 100.0) / 12.0);
        std::array<double, 6> baseInc {};
        std::array<float, 6> scale {};
        for (int k = 0; k < 6; ++k)
        {
            const auto& t = tunings[(size_t) k];
            const double hz = (t.fixed ? t.fixedHz : baseHz * t.ratio * shift) * std::exp2 (t.detuneCents / 1200.0);
            baseInc[(size_t) k] = hz / sampleRate;
            scale[(size_t) k] = 2.0f * std::clamp (a.param (pOp1 + k), 0.0f, 1.0f);
        }
        // TABLE 1-6: an operator reading a wavetable (ilanaSynth's FM / DX7
        // oscillators play their table) at its FRAME; Sine is the DX7's sine.
        std::array<const Wavetable*, 6> tables {};
        std::array<int, 6> mip {};
        std::array<float, 6> frame {};
        for (int k = 0; k < 6; ++k)
        {
            const int t = (int) std::lround (a.param (pTable1 + k));
            if (t == sineTable) continue;
            tables[(size_t) k] = Tables::get (t);
            if (tables[(size_t) k] == nullptr || tables[(size_t) k]->getNumFrames() <= 0) { tables[(size_t) k] = nullptr; continue; }
            mip[(size_t) k] = tables[(size_t) k]->getLevelForFrequency (baseInc[(size_t) k] * sampleRate * pitchRate, sampleRate);
            frame[(size_t) k] = std::clamp (a.param (pFrame1 + k), 0.0f, 1.0f) * (float) (tables[(size_t) k]->getNumFrames() - 1);
        }
        const double fbScale = feedback > 0 ? std::exp2 ((double) feedback - 8.0) : 0.0;

        for (int i = 0; i < a.n; ++i)
        {
            if (count == 0)
            {
                previous = current;
                note.step();
                current = note.getGains();
                pitchRate = std::exp2 ((double) note.getPitchOctaves());
            }
            const float t = (float) (count + 1) / (float) Dx7::block;
            count = (count + 1) % Dx7::block;

            float mix = 0.0f;
            // The DX7 works its operators from 6 down to 1: a modulator is
            // always worked out before the operators it drives.
            for (int k = 5; k >= 0; --k)
            {
                double mod = 0.0;
                for (int s = 0; s < 6; ++s)
                    if (routes.modulates[(size_t) s][(size_t) k]) mod += (double) y[(size_t) s];
                if (k == routes.feedbackOp) mod += 0.5 * (double) (fb[0] + fb[1]) * fbScale;
                const float gain = (previous[(size_t) k] + (current[(size_t) k] - previous[(size_t) k]) * t)
                                   * (a.paramMoving (pOp1 + k) ? 2.0f * std::clamp (a.paramAt (pOp1 + k, i), 0.0f, 1.0f) : scale[(size_t) k]);
                const float out = gain * (tables[(size_t) k] != nullptr ? readTable (*tables[(size_t) k], mip[(size_t) k], frame[(size_t) k], phase[(size_t) k] + mod)
                                                                        : (float) std::sin (juce::MathConstants<double>::twoPi * (phase[(size_t) k] + mod)));
                y[(size_t) k] = out;
                if (k == routes.feedbackOp) { fb[1] = fb[0]; fb[0] = out; }
                if (routes.carrier[(size_t) k]) mix += out;
                phase[(size_t) k] += baseInc[(size_t) k] * pitchRate;
                phase[(size_t) k] -= std::floor (phase[(size_t) k]);
            }
            L[i] = R[i] = mix * outScale * a.paramAt (pLevel, i);
        }
    }

private:
    static float readTable (const Wavetable& t, int level, float frame, double ph)
    {
        ph -= std::floor (ph);
        const double x = ph * Wavetable::frameSize;
        const int i0 = (int) x & (Wavetable::frameSize - 1), i1 = (i0 + 1) & (Wavetable::frameSize - 1);
        const float fx = (float) (x - std::floor (x));
        const int f0 = (int) frame, f1 = std::min (f0 + 1, t.getNumFrames() - 1);
        const float ff = frame - (float) f0;
        const float* a = t.getFrameData (level, f0);
        const float sa = a[i0] + (a[i1] - a[i0]) * fx;
        if (ff <= 0.0f || f1 == f0) return sa;
        const float* b = t.getFrameData (level, f1);
        return sa + (b[i0] + (b[i1] - b[i0]) * fx - sa) * ff;
    }

    void start (const NoteInfo& n, const ProcessArgs& a)
    {
        const auto* b = bank.load (std::memory_order_acquire);
        if (b == nullptr || b->voices.empty()) { playing = false; wasGate = false; return; }
        voice = b->voices[(size_t) std::clamp ((int) std::lround (a.param (pVoice)), 0, (int) b->voices.size() - 1)];
        stored = voice;
        lfoOffsets = lfoKnobs (a);
        applyOffsets();
        routes = Dx7::routing (voice[134]);
        feedback = voice[135];
        transpose = (int) voice[144] - 24;
        // The voice's TRANSPOSE moves the key its scaling follows too, as a DX7's does.
        const int key = std::clamp (n.note + transpose, 0, 127);
        for (int k = 0; k < 6; ++k) tunings[(size_t) k] = Dx7::tuning (voice, k + 1, key);
        note.start (voice, key, std::clamp ((int) std::lround (n.velocity * 127.0f), 1, 127), sampleRate, routes.carrier);
        // Key sync: every operator starts at zero phase, as the DX7's do.
        phase.fill (0.0);
        y.fill (0.0f);
        fb.fill (0.0f);
        count = 0;
        current = previous = note.getGains();
        pitchRate = 1.0;
        playing = true;
        wasGate = true; // key is down until a block sees gate low
    }

    // LFO RATE, PITCH DEPTH and AMP DEPTH move the voice's own LFO settings
    // (0-99) by so many steps, as ilanaSynth's routes into the Operator
    // Env's LFO knobs do (the mod wheel's vibrato on every DX7 preset).
    std::array<int, 3> lfoKnobs (const ProcessArgs& a) const
    {
        return { (int) std::lround (a.param (pLfoRate)), (int) std::lround (a.param (pPmd)), (int) std::lround (a.param (pAmd)) };
    }
    void applyOffsets()
    {
        static constexpr int offsets[3] { 137, 139, 140 };
        for (int k = 0; k < 3; ++k)
            voice[(size_t) offsets[k]] = (std::uint8_t) std::clamp ((int) stored[(size_t) offsets[k]] + lfoOffsets[(size_t) k], 0, 99);
    }
    void followLfoKnobs (const ProcessArgs& a)
    {
        const auto knobs = lfoKnobs (a);
        if (knobs == lfoOffsets) return;
        lfoOffsets = knobs;
        applyOffsets();
        note.update (voice);
    }

    Dx7::Voice stored {};
    std::array<int, 3> lfoOffsets {};
    double sampleRate = 48000.0;
    std::shared_ptr<const Dx7Bank> holder;
    std::atomic<const Dx7Bank*> bank { nullptr };
    Dx7::Voice voice {};
    Dx7::Routing routes;
    std::array<Dx7::OpTuning, 6> tunings {};
    Dx7::Note note;
    bool playing = false, wasGate = false;
    int feedback = 0, transpose = 0, count = 0;
    double pitchRate = 1.0;
    std::array<double, 6> phase {};
    std::array<float, 6> y {}, current {}, previous {};
    std::array<float, 2> fb {};
};

ParamDef param (std::string id, std::string name, float mn, float mx, float def, std::string unit = {})
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit);
    return p;
}
} // namespace

void addDx7Kinds (std::vector<KindDef>& c)
{
    KindDef k; k.id = "dx7"; k.name = "DX7"; k.category = "Oscillators";
    k.takesFile = true;
    k.inputs = { { "notes", "Notes", PortType::Notes } };
    k.outputs = { { "out", "Out", PortType::Audio } };
    auto voice = param ("voice", "Voice", 0, 31, 10);
    voice.kind = ParamKind::Choice;
    for (int v = 1; v <= 32; ++v) voice.choices.push_back ("Voice " + std::to_string (v)); // (the card names them from the bank)
    auto semi = param ("semi", "Semi", -24, 24, 0, "st");
    semi.kind = ParamKind::Choice;
    for (int v = -24; v <= 24; ++v) semi.choices.push_back (std::to_string (v));
    k.params = { voice, param ("level", "Level", 0, 1, 0.7f), semi, param ("fine", "Fine", -100, 100, 0, "ct") };
    for (int op = 1; op <= 6; ++op)
        k.params.push_back (param ("op" + std::to_string (op), "Op " + std::to_string (op), 0, 1, 0.5f));
    k.params.push_back (param ("lfo_rate", "LFO Rate +", -99, 99, 0));
    k.params.push_back (param ("pmd", "Pitch +", -99, 99, 0));
    k.params.push_back (param ("amd", "Amp +", -99, 99, 0));
    // A smooth pitch offset for modulation (SEMI steps).
    k.params.push_back (param ("pitch", "Pitch", -48, 48, 0, "st"));
    for (int op = 1; op <= 6; ++op)
    {
        auto t = param ("table" + std::to_string (op), "Table " + std::to_string (op), 0, 0, (float) sineTable);
        t.kind = ParamKind::Choice;
        t.choices = Tables::names();
        t.max = (float) t.choices.size() - 1.0f;
        k.params.push_back (t);
    }
    for (int op = 1; op <= 6; ++op)
        k.params.push_back (param ("frame" + std::to_string (op), "Frame " + std::to_string (op), 0, 1, 0));
    k.sections = { { "VOICE", { "voice", "semi", "fine", "pitch", "level" } },
                   { "OPERATORS", { "op1", "op2", "op3", "op4", "op5", "op6" } },
                   { "LFO", { "lfo_rate", "pmd", "amd" } },
                   { "TABLES", { "table1", "table2", "table3", "table4", "table5", "table6",
                                 "frame1", "frame2", "frame3", "frame4", "frame5", "frame6" } } };
    k.runMode = RunMode::PerNoteOnly;
    k.create = [] { return std::make_unique<Dx7Module>(); };
    c.push_back (k);
}
} // namespace ilm
