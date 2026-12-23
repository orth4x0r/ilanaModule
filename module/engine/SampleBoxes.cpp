// ilanaModule step 1c, slice B: ilanaSynth's Sample and Granular oscillators
// as boxes, and the plugin's audio input.
//
// SAMPLER (dsp/SamplePlayer.h): a sample, an SF2 or an SFZ (dsp/MultiSample.h:
// the note and velocity pick the zone, with its root, gain and loop), or one
// of ilanaSynth's five factory sounds. The file is the box's (ModuleState::
// data), loaded on the message thread into a cache every box shares; the
// knobs are ilanaSynth's (OscKinds.inc). Not yet: SYNC / TIME stretch, round
// robin and velocity blend.
//
// GRANULAR (dsp/GranularOsc.h): grains from the same kind of file.
//
// AUDIO IN: the plugin's input (ONCE), for anything to process it.
#include "Module.h"
#include "OscKnobs.h"
#include "SampleCache.h"
#include "Capture.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include "dsp/GranularOsc.h"
#include "dsp/MultiSample.h"
#include "dsp/SampleFactory.h"
#include "dsp/SamplePlayer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>

namespace ilm
{
// ------------------------------------------------------------------ cache
namespace
{
std::mutex cacheLock;
std::map<std::string, std::uint32_t>& failedAt() // failed loads: retried after a few seconds
{
    static std::map<std::string, std::uint32_t> c;
    return c;
}
std::map<std::string, std::shared_ptr<SampleData>>& cache()
{
    static std::map<std::string, std::shared_ptr<SampleData>> c;
    return c;
}
std::map<std::string, std::string>& errors()
{
    static std::map<std::string, std::string> e;
    return e;
}

std::shared_ptr<SampleData> decodeAudio (const juce::File& file, juce::String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples <= 1 || reader->sampleRate <= 0.0)
    {
        error = file.existsAsFile() ? "can't read this file as audio" : "the file is not there";
        return nullptr;
    }
    // As ilanaSynth: at most two minutes, at most two channels.
    const auto frames = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 120.0));
    auto data = std::make_shared<SampleData>();
    data->sampleRate = reader->sampleRate;
    data->name = file.getFileNameWithoutExtension();
    data->buffer.setSize ((int) std::min<unsigned int> (2u, reader->numChannels), frames);
    reader->read (&data->buffer, 0, frames, 0, true, data->buffer.getNumChannels() > 1);
    if (frames < reader->lengthInSamples) data->loadWarning = "cut at 2 minutes";
    data->findOnsets();
    return data;
}
} // namespace

std::shared_ptr<SampleData> loadBoxSample (const std::string& data, std::string* error)
{
    const std::string key = data.empty() ? "factory:0" : data;
    // A Capture slot's latest take (not cached: it changes; owned by the slot).
    if (const int slot = Capture::slotFromData (key); slot >= 0)
    {
        if (error != nullptr) *error = Capture::current (slot) == nullptr ? "nothing captured yet" : "";
        return std::shared_ptr<SampleData> (std::shared_ptr<SampleData>(), const_cast<SampleData*> (Capture::current (slot)));
    }
    {
        const std::lock_guard<std::mutex> hold (cacheLock);
        if (auto it = cache().find (key); it != cache().end())
        {
            const auto f = failedAt().find (key);
            if (it->second != nullptr || f == failedAt().end() || juce::Time::getMillisecondCounter() - f->second < 3000)
            {
                if (error != nullptr) *error = errors()[key];
                return it->second;
            }
        }
    }
    std::shared_ptr<SampleData> loaded;
    juce::String why;
    if (key.rfind ("factory:", 0) == 0)
    {
        const int index = std::clamp (std::atoi (key.c_str() + 8), 0, SampleFactory::getNumFactorySamples() - 1);
        loaded = SampleFactory::generate (index);
    }
    else
    {
        const juce::File file (juce::String::fromUTF8 (key.c_str()));
        loaded = MultiSample::isMultiSampleFile (file) ? MultiSample::load (file, why) : decodeAudio (file, why);
    }
    const std::lock_guard<std::mutex> hold (cacheLock);
    // (A failed load is kept as nullptr for a few seconds, then retried.)
    cache()[key] = loaded;
    if (loaded == nullptr) failedAt()[key] = juce::Time::getMillisecondCounter();
    else failedAt().erase (key);
    errors()[key] = why.toStdString();
    if (error != nullptr) *error = why.toStdString();
    return loaded;
}

std::string boxSampleName (const std::string& data)
{
    if (const int slot = Capture::slotFromData (data); slot >= 0) return "Capture " + std::to_string (slot + 1);
    if (data.empty() || data.rfind ("factory:", 0) == 0)
        return SampleFactory::getFactorySampleName (data.empty() ? 0 : std::atoi (data.c_str() + 8)).toStdString();
    return juce::File (juce::String::fromUTF8 (data.c_str())).getFileName().toStdString();
}

int numFactorySamples() { return SampleFactory::getNumFactorySamples(); }

namespace
{
ParamDef plain (std::string id, std::string name, float mn, float mx, float def, std::string unit = {})
{
    ParamDef p;
    p.id = std::move (id); p.name = std::move (name);
    p.min = mn; p.max = mx; p.def = def; p.unit = std::move (unit);
    return p;
}

// The box's file for the audio thread: the cache keeps every load alive, so
// a plain pointer handed over atomically is safe.
class HasSample : public Module
{
public:
    void setData (const std::string& data) override
    {
        // "capture:N": the latest take of Capture slot N (read each block).
        captureSlot.store (Capture::slotFromData (data), std::memory_order_release);
        if (captureSlot.load() >= 0) return;
        holder = loadBoxSample (data);
        sample.store (holder.get(), std::memory_order_release);
    }

protected:
    const SampleData* currentSample() const
    {
        const int slot = captureSlot.load (std::memory_order_acquire);
        return slot >= 0 ? Capture::current (slot) : sample.load (std::memory_order_acquire);
    }
    std::atomic<int> captureSlot { -1 };
    std::shared_ptr<SampleData> holder;
    std::atomic<const SampleData*> sample { nullptr };
};

enum SamplerParam
{
    pTuned, pRoot, pStart, pEnd, pLoop, pLoopOwn, pLoopStart, pLoopEnd, pXfade, pReverse, pPingPong, pPlayback,
    pFadeIn, pFadeOut, pStartRand, pStartSafe, pQuality, pUnmapped, pSemi, pFine, pLevel, pPan
};

class SamplerModule final : public HasSample
{
public:
    enum { inNotes };
    void prepare (double rate) override
    {
        sampleRate = rate;
        player.prepare (rate);
        reset();
    }
    void reset() override { player.reset(); zone = nullptr; }
    bool holdsVoice() const override { return true; }
    bool voiceActive() const override { return player.isActive(); }

    void process (const ProcessArgs& a) override
    {
        const auto* note = a.connected[inNotes] && a.notesIn[inNotes] != nullptr ? a.notesIn[inNotes] : a.voiceNote;
        const auto* whole = currentSample();
        const bool start = note != nullptr && note->started && note->note >= 0;
        if (start)
        {
            zone = whole != nullptr && ! whole->zones.empty()
                       ? whole->zoneFor (note->note, std::clamp ((int) std::lround (note->velocity * 127.0f), 1, 127), a.param (pUnmapped) > 0.5f)
                       : nullptr;
            noteZoneOf = whole;
        }
        if (whole != noteZoneOf) zone = nullptr; // the file changed under the note
        const SampleData* played = zone != nullptr ? zone->data.get()
                                   : whole != nullptr && ! whole->zones.empty() ? nullptr : whole;

        SamplePlayer::Params sp;
        sp.sample = played;
        const float st = std::clamp (a.param (pStart), 0.0f, 0.98f);
        sp.start = st;
        sp.end = std::clamp (a.param (pEnd), st + 0.01f, 1.0f);
        if (zone != nullptr)
        {
            sp.gain = zone->gain;
            if (zone->loop) { sp.loopStart = zone->loopStart; sp.loopEnd = zone->loopEnd; }
        }
        sp.loop = a.param (pLoop) > 0.5f;
        sp.ownLoop = a.param (pLoopOwn) > 0.5f;
        sp.loopFrom = a.param (pLoopStart);
        sp.loopTo = a.param (pLoopEnd);
        sp.loopCrossfade = a.param (pXfade);
        sp.playback = (int) std::lround (a.param (pPlayback));
        sp.pingPong = a.param (pPingPong) > 0.5f;
        sp.startRandom = a.param (pStartRand);
        sp.startSafe = a.param (pStartSafe) > 0.5f;
        sp.quality = (int) std::lround (a.param (pQuality));
        sp.reverse = (a.param (pReverse) > 0.5f) != (zone != nullptr && zone->reverse);
        sp.fadeIn = a.param (pFadeIn);
        sp.fadeOut = a.param (pFadeOut);
        if (! player.setParamsIsNoOp (sp)) player.setParams (sp);

        if (note != nullptr && note->note >= 0 && played != nullptr)
        {
            const double hz = note->hz * std::exp2 (((double) a.param (pSemi) + (double) a.param (pFine) / 100.0) / 12.0);
            const double root = zone != nullptr ? zone->rootHz() : plainRootHz (a.param (pRoot));
            const double pitch = a.param (pTuned) > 0.5f ? hz / root : std::exp2 (((double) a.param (pSemi) + (double) a.param (pFine) / 100.0) / 12.0);
            player.setPlaybackRatio (played->sampleRate / sampleRate * pitch);
        }
        if (start) { player.trigger (random.nextFloat()); wasGate = true; } // key down, even if released within this step
        if (note != nullptr && ! note->gate && wasGate) player.release();
        wasGate = note != nullptr && note->gate;

        float* outL = a.audioOut[0][0];
        float* outR = a.audioOut[0][1];
        for (int i = 0; i < a.n; ++i)
        {
            float l = 0.0f, r = 0.0f;
            if (player.isActive()) player.process (l, r);
            const float g = a.paramAt (pLevel, i), pan = a.paramAt (pPan, i);
            const float angle = (std::clamp (pan, -1.0f, 1.0f) * 0.5f + 0.5f) * 1.5707963f; // ilanaSynth's constant-power pan
            outL[i] = l * g * std::cos (angle);
            outR[i] = r * g * std::sin (angle);
        }
    }

private:
    SamplePlayer player;
    const SampleZone* zone = nullptr;
    const SampleData* noteZoneOf = nullptr;
    juce::Random random;
    double sampleRate = 48000.0;
    bool wasGate = false;
};

enum GrainParam { gPos, gScan, gFreeze, gSize, gDensity, gSpray, gPitch, gSpread, gReverse, gTuned, gRoot, gSemi, gFine, gLevel, gPan };

class GranularModule final : public HasSample
{
public:
    enum { inNotes };
    void prepare (double rate) override
    {
        sampleRate = rate;
        cloud.prepare (rate);
        reset();
    }
    void reset() override { cloud.reset (seed++); playing = false; }
    bool holdsVoice() const override { return true; }
    bool voiceActive() const override { return playing && (gate || tail > 0); }

    void process (const ProcessArgs& a) override
    {
        const auto* note = a.connected[inNotes] && a.notesIn[inNotes] != nullptr ? a.notesIn[inNotes] : a.voiceNote;
        const auto* whole = currentSample();
        if (note != nullptr && note->started && note->note >= 0)
        {
            cloud.reset (seed++);
            playing = true;
            zone = whole != nullptr && ! whole->zones.empty() ? whole->zoneFor (note->note, std::clamp ((int) std::lround (note->velocity * 127.0f), 1, 127)) : nullptr;
            zoneOf = whole;
            started = true;
        }
        if (whole != zoneOf) zone = nullptr;
        const SampleData* played = zone != nullptr ? zone->data.get() : whole;
        gate = note != nullptr && note->gate;
        // A note started and released inside one step still gets its grains (full tail).
        tail = gate || started ? (int) (sampleRate * (a.param (gSize) / 1000.0f + 0.05f)) : std::max (0, tail - a.n);
        started = false;

        GranularOsc::Params gp;
        gp.sample = played;
        gp.position = a.param (gPos);
        gp.scan = a.param (gScan);
        gp.freeze = a.param (gFreeze) > 0.5f;
        gp.sizeMs = a.param (gSize);
        gp.density = a.param (gDensity);
        gp.spray = a.param (gSpray);
        gp.pitchSpray = a.param (gPitch);
        gp.spread = a.param (gSpread);
        gp.reverse = a.param (gReverse) > 0.5f;
        cloud.setParams (gp);
        if (note != nullptr && note->note >= 0 && played != nullptr)
        {
            const double hz = note->hz * std::exp2 (((double) a.param (gSemi) + (double) a.param (gFine) / 100.0) / 12.0);
            const double root = zone != nullptr ? zone->rootHz() : plainRootHz (a.param (gRoot));
            cloud.setPlaybackRatio (a.param (gTuned) > 0.5f ? hz / root : std::exp2 (((double) a.param (gSemi) + (double) a.param (gFine) / 100.0) / 12.0));
        }

        float* outL = a.audioOut[0][0];
        float* outR = a.audioOut[0][1];
        // Grains stop starting once the key is up; the ones playing finish.
        const bool run = playing && (gate || tail > 0);
        for (int i = 0; i < a.n; ++i)
        {
            float l = 0.0f, r = 0.0f;
            if (run) cloud.process (l, r);
            const float g = a.paramAt (gLevel, i), pan = a.paramAt (gPan, i);
            const float angle = (std::clamp (pan, -1.0f, 1.0f) * 0.5f + 0.5f) * 1.5707963f; // ilanaSynth's constant-power pan
            outL[i] = l * g * std::cos (angle);
            outR[i] = r * g * std::sin (angle);
        }
        if (! run) playing = false;
    }

private:
    GranularOsc cloud;
    const SampleZone* zone = nullptr;
    const SampleData* zoneOf = nullptr;
    double sampleRate = 48000.0;
    juce::uint32 seed = 1;
    int tail = 0;
    bool playing = false, gate = false, started = false;
};


// CAPTURE (identity feature 2): records its input into a Capture slot while
// RECORD is on or the REC cable is high, for LENGTH (Free: until it stops,
// at most 16 s); the take goes live at once for Sampler / Granular /
// Wavetable boxes set to that slot. The input passes straight through.
class CaptureModule final : public Module
{
public:
    enum { pSlot, pRecord, pLength };
    ~CaptureModule() override { stop(); }
    void prepare (double rate) override
    {
        sampleRate = rate;
        for (int s = 0; s < Capture::numSlots; ++s) Capture::prepareSlot (s, rate);
    }
    void reset() override { stop(); wanted = false; }
    void process (const ProcessArgs& a) override
    {
        const int slot = std::clamp ((int) a.param (pSlot), 0, Capture::numSlots - 1);
        const int lengthChoice = std::clamp ((int) a.param (pLength), 0, 6);
        static const double beats[] { 0.0, 1.0, 2.0, 4.0, 8.0, 16.0, 32.0 };
        const double bpm = a.bpm > 1.0 ? a.bpm : 120.0;
        float* recOut = a.modOut[1];
        for (int c = 0; c < 2; ++c) std::copy_n (a.audioIn[0][c], a.n, a.audioOut[0][c]);
        for (int i = 0; i < a.n; ++i)
        {
            const bool want = a.param (pRecord) > 0.5f || (a.connected[1] && a.modIn[1][i] > 0.5f);
            if (want && ! wanted && ! recording)
            {
                take = Capture::beginTake (slot);
                if (take != nullptr)
                {
                    recording = true;
                    takeSlot = slot;
                    pos = 0;
                    const int cap = take->buffer.getNumSamples();
                    target = lengthChoice == 0 ? cap : std::min (cap, (int) (beats[lengthChoice] * 60.0 / bpm * sampleRate));
                }
            }
            wanted = want;
            if (recording)
            {
                take->buffer.setSample (0, pos, a.audioIn[0][0][i]);
                take->buffer.setSample (1, pos, a.audioIn[0][1][i]);
                ++pos;
                if (pos >= target || (lengthChoice == 0 && ! want))
                {
                    Capture::publish (takeSlot, take, pos, sampleRate);
                    take = nullptr;
                    recording = false;
                }
            }
            recOut[i] = recording ? 1.0f : 0.0f;
        }
    }
    float meter (int index) const override { return index == Meter::value ? (recording ? 1.0f : 0.0f) : 0.0f; }

private:
    // A take that never finished goes back to its slot.
    void stop()
    {
        if (recording) Capture::cancel (take);
        take = nullptr;
        recording = false;
    }
    double sampleRate = 48000.0;
    SampleData* take = nullptr;
    bool recording = false, wanted = false;
    int pos = 0, target = 0, takeSlot = 0;
};

class AudioInModule final : public Module
{
public:
    void prepare (double) override {}
    void process (const ProcessArgs& a) override
    {
        for (int c = 0; c < 2; ++c)
        {
            float* out = a.audioOut[0][c];
            if (a.hostIn[c] == nullptr) { std::fill (out, out + a.n, 0.0f); continue; }
            for (int i = 0; i < a.n; ++i) out[i] = a.hostIn[c][i] * a.paramAt (0, i);
        }
    }
};
} // namespace

void addSampleKinds (std::vector<KindDef>& c)
{
    const PortDef notesIn { "notes", "Notes", PortType::Notes };
    const PortDef audioOut { "out", "Out", PortType::Audio };
    {
        KindDef k; k.id = "capture"; k.name = "Capture"; k.category = "Shapers";
        k.inputs = { { "in", "In", PortType::Audio }, { "rec", "Rec", PortType::Mod } };
        k.outputs = { audioOut, { "recording", "Recording", PortType::Mod } };
        std::vector<std::string> slots;
        for (int s = 1; s <= Capture::numSlots; ++s) slots.push_back ("Capture " + std::to_string (s));
        ParamDef slot = plain ("slot", "Slot", 0, (float) Capture::numSlots - 1, 0);
        slot.kind = ParamKind::Choice; slot.choices = slots;
        ParamDef record = plain ("record", "Record", 0, 1, 0);
        record.kind = ParamKind::Choice; record.choices = { "Off", "On" };
        ParamDef length = plain ("length", "Length", 0, 6, 3);
        length.kind = ParamKind::Choice; length.choices = { "Free", "1 Beat", "2 Beats", "1 Bar", "2 Bars", "4 Bars", "8 Bars" };
        k.params = { slot, record, length };
        k.sections = { { "CAPTURE", { "slot", "record", "length" } } };
        k.runMode = RunMode::OnceOnly;
        k.create = [] { return std::make_unique<CaptureModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "sampler"; k.name = "Sampler"; k.category = "Oscillators"; k.group = "SAMPLE";
        k.takesFile = true;
        k.inputs = { notesIn };
        k.outputs = { audioOut };
        k.params = { oscKnob ("sample_tuned", "Tuned"), oscKnob ("sample_root", "Root"), oscKnob ("sample_start", "Start"),
                     oscKnob ("sample_end", "End"), oscKnob ("sample_loop", "Loop"), oscKnob ("sample_loop_own", "Loop Points"),
                     oscKnob ("sample_loop_start", "Loop Start"), oscKnob ("sample_loop_end", "Loop End"),
                     oscKnob ("sample_loop_xfade", "Xfade"), oscKnob ("sample_reverse", "Reverse"),
                     oscKnob ("sample_pingpong", "Ping-Pong"), oscKnob ("sample_playback", "Playback"),
                     oscKnob ("sample_fade_in", "Fade In"), oscKnob ("sample_fade_out", "Fade Out"),
                     oscKnob ("sample_start_rand", "Rand Start"), oscKnob ("sample_start_safe", "Transient Safe"),
                     oscKnob ("sample_quality", "Quality"), oscKnob ("sample_unmapped", "Outside"),
                     plain ("semi", "Semi", -24, 24, 0, "st"), plain ("fine", "Fine", -100, 100, 0, "ct"),
                     plain ("level", "Level", 0, 1, 0.8f), plain ("pan", "Pan", -1, 1, 0) };
        k.sections = { { "PLAY", { "sample_playback", "sample_tuned", "sample_root", "sample_reverse", "sample_quality", "sample_unmapped" } },
                       { "RANGE", { "sample_start", "sample_end", "sample_fade_in", "sample_fade_out", "sample_start_rand", "sample_start_safe" } },
                       { "LOOP", { "sample_loop", "sample_pingpong", "sample_loop_own", "sample_loop_start", "sample_loop_end", "sample_loop_xfade" } },
                       { "OUTPUT", { "semi", "fine", "level", "pan" } } };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<SamplerModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "granular"; k.name = "Granular"; k.category = "Oscillators"; k.group = "SAMPLE";
        k.takesFile = true;
        k.inputs = { notesIn };
        k.outputs = { audioOut };
        k.params = { oscKnob ("grain_pos", "Position"), oscKnob ("grain_scan", "Scan"), oscKnob ("grain_freeze", "Freeze"),
                     oscKnob ("grain_size", "Size"), oscKnob ("grain_density", "Density"), oscKnob ("grain_spray", "Spray"),
                     oscKnob ("grain_pitch", "Pitch Spray"), oscKnob ("grain_spread", "Spread"), oscKnob ("sample_reverse", "Reverse"),
                     oscKnob ("sample_tuned", "Tuned"), oscKnob ("sample_root", "Root"),
                     plain ("semi", "Semi", -24, 24, 0, "st"), plain ("fine", "Fine", -100, 100, 0, "ct"),
                     plain ("level", "Level", 0, 1, 0.8f), plain ("pan", "Pan", -1, 1, 0) };
        k.sections = { { "WHERE", { "grain_pos", "grain_scan", "grain_freeze", "sample_reverse" } },
                       { "GRAINS", { "grain_size", "grain_density", "grain_spray", "grain_pitch", "grain_spread" } },
                       { "PITCH", { "sample_tuned", "sample_root" } },
                       { "OUTPUT", { "semi", "fine", "level", "pan" } } };
        k.runMode = RunMode::PerNoteDefault;
        k.create = [] { return std::make_unique<GranularModule>(); };
        c.push_back (k);
    }
    {
        KindDef k; k.id = "audio_in"; k.name = "Audio In"; k.category = "Utility";
        k.outputs = { audioOut };
        k.params = { plain ("gain", "Gain", 0, 2, 1) };
        k.sections = { { "INPUT", { "gain" } } };
        k.runMode = RunMode::OnceOnly;
        k.create = [] { return std::make_unique<AudioInModule>(); };
        c.push_back (k);
    }
}
} // namespace ilm
