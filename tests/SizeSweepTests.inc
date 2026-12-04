// Mid-note SIZE sweeps (1.1 roadmap, item 3a): an LFO sweeps the modal
// exciters' SIZE while a note is held, on Modal Piano, Modal Guitar and Modal
// Bowed, and the sweep must not click or zipper. A zipper is a step at every
// block (the knob moves once a block): folded by its place in the block, the
// signal's second difference then piles up at the block's start. A sweep is
// heard as a smooth glide, so that fold stays flat. Included by
// TableTest.cpp; ILANA_TEST_ONLY=sizesweep runs only these.
// ILANA_SIZE_SWEEP_OUT=<folder> also writes each render as a WAV.

namespace SizeSweepLab
{
struct Render
{
    std::vector<float> left;
    double blockRatio = 0.0;   // the folded second difference: loudest place in the block / median place
    double spikeRatio = 0.0;   // the loudest 1 ms of second difference / the median 1 ms
    double ms = 0.0;           // time to render
};

inline void writeWav (const juce::File& file, const std::vector<float>& samples, double rate)
{
    juce::AudioBuffer<float> buffer (1, (int) samples.size());
    std::copy (samples.begin(), samples.end(), buffer.getWritePointer (0));
    file.deleteFile();
    juce::WavAudioFormat format;
    if (auto stream = file.createOutputStream())
        if (std::unique_ptr<juce::AudioFormatWriter> writer { format.createWriterFor (stream.get(), rate, 1, 24, {}, 0) })
        {
            stream.release();
            writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        }
}

// Loads `preset`, applies `set` (real values), holds `note` for `seconds` in
// blocks of `block` samples at 48 kHz and measures the render (skipping the
// first 0.3 s, the strike or the bow's start).
inline Render render (const juce::String& preset, const std::vector<std::pair<juce::String, float>>& set,
                      int note, double seconds, int block)
{
    constexpr double rate = 48000.0;
    IlanaSynthAudioProcessor processor;
    processor.setNonRealtime (true);
    if (const auto index = processor.getFactoryPresetNames().indexOf (preset); index >= 0)
        processor.loadFactoryPreset (index);
    for (const auto& [id, value] : set)
        setParam (processor, id, value);
    processor.prepareToPlay (rate, block);
    juce::AudioBuffer<float> buffer (2, block);
    Render out;
    const auto blocks = (int) (seconds * rate / block);
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer midi;
        if (b == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
        buffer.clear();
        processor.processBlock (buffer, midi);
        out.left.insert (out.left.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + block);
    }
    out.ms = juce::Time::getMillisecondCounterHiRes() - t0;

    const auto skip = (size_t) (0.3 * rate) / (size_t) block * (size_t) block;
    std::vector<double> fold ((size_t) block, 0.0);
    std::vector<double> windows;
    double window = 0.0;
    int inWindow = 0;
    for (auto n = skip + 2; n < out.left.size(); ++n)
    {
        const auto d2 = (double) out.left[n] - 2.0 * out.left[n - 1] + out.left[n - 2];
        fold[n % (size_t) block] += d2 * d2;
        window += d2 * d2;
        if (++inWindow == 48)
        {
            windows.push_back (window);
            window = 0.0;
            inWindow = 0;
        }
    }
    const auto ratio = [] (std::vector<double> v)
    {
        const auto peak = *std::max_element (v.begin(), v.end());
        std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end());
        return peak / juce::jmax (1.0e-30, v[v.size() / 2]);
    };
    out.blockRatio = ratio (fold);
    out.spikeRatio = ratio (windows);
    return out;
}

inline std::vector<std::pair<juce::String, float>> withSweep (std::vector<std::pair<juce::String, float>> set, float rate, float depth,
                                                              bool perVoice)
{
    set.push_back ({ "lfo1_shape", 0.0f });
    set.push_back ({ "lfo1_rate", rate });
    set.push_back ({ "lfo1_sync", 0.0f });
    set.push_back ({ "lfo1_retrig", perVoice ? 1.0f : 0.0f });
    set.push_back ({ "mod60_src", (float) (int) Mod::Source::Lfo1 });
    set.push_back ({ "mod60_dst", (float) Mod::destinationForParamId ("osc1_modal_size") });
    set.push_back ({ "mod60_amt", depth });
    return set;
}
} // namespace SizeSweepLab

void runSizeSweepTests()
{
    using namespace SizeSweepLab;
    std::cout << "--- mid-note SIZE sweeps (modal exciters) ---" << std::endl;
    const auto outFolder = juce::SystemStats::getEnvironmentVariable ("ILANA_SIZE_SWEEP_OUT", "");

    // fastLimit: the fast sweep's bound. Before the glide (main 5b85d0b, 512-sample
    // blocks) the block fold read: guitar fast 5.05, voice 3.54; violin fast 17.7;
    // cello slow 4.46, fast 291, voice 37.9 (piano 1.3-1.9, no zipper). The
    // cello's fast sweep (4 Hz, past the cello's size) keeps a little of the
    // engine's own 32-sample steps (5.5), at any host block size.
    struct Engine { const char* name; const char* preset; std::vector<std::pair<juce::String, float>> set; int note; double fastLimit; };
    // K3b's kit with a body on (its slots follow SIZE mid-note: ModalPiano::kitReshape).
    const auto cello = [] { const auto& b = ModalEngineParts::bodies(); for (size_t i = 0; i < b.size(); ++i) if (b[i].name == "Cello") return (float) i + 1.0f; return 0.0f; }();
    check (cello > 0.0f, "size sweep: the Cello body is a kit body choice");
    const std::vector<std::pair<juce::String, float>> kitBody { { "osc1_mp_body", cello }, { "osc1_mp_morph", 0.7f } };
    const std::vector<Engine> engines {
        { "piano", "Modal Grand", {}, 48, 3.0 },
        { "piano+kit body", "Modal Grand", kitBody, 48, 3.0 },
        { "guitar", "Nylon Classical", {}, 52, 3.0 },
        { "guitar+kit body", "Nylon Classical", kitBody, 52, 3.0 },
        { "violin", "Modal Violin", {}, 62, 3.0 },
        { "cello", "Modal Cello", {}, 43, 8.0 },
    };
    struct Sweep { const char* name; float rate, depth; bool perVoice; };
    const std::vector<Sweep> sweeps {
        { "static", 0.0f, 0.0f, false },
        { "slow", 0.4f, 0.5f, false },
        { "fast", 4.0f, 0.3f, false },
        { "voice", 1.0f, 0.5f, true },
    };
    const auto block = juce::SystemStats::getEnvironmentVariable ("ILANA_SIZE_SWEEP_BLOCK", "512").getIntValue();

    for (const auto& engine : engines)
    {
        double still = 0.0;
        for (const auto& sweep : sweeps)
        {
            const auto set = sweep.depth == 0.0f ? engine.set : withSweep (engine.set, sweep.rate, sweep.depth, sweep.perVoice);
            const auto r = render (engine.preset, set, engine.note, 3.0, block);
            if (sweep.depth == 0.0f)
                still = r.blockRatio;
            std::cout << "size sweep " << engine.name << " " << sweep.name << ": block " << juce::String (r.blockRatio, 2)
                      << " spike " << juce::String (r.spikeRatio, 1) << " (" << juce::String (r.ms, 0) << " ms)" << std::endl;
            if (outFolder.isNotEmpty())
                writeWav (juce::File (outFolder).getChildFile (juce::String (engine.name) + "-" + sweep.name + ".wav"), r.left, 48000.0);
            const auto limit = juce::jmax (juce::String (sweep.name) == "fast" ? engine.fastLimit : 3.0, 2.0 * still);
            if (sweep.depth != 0.0f)
                check (r.blockRatio < limit,
                       "size sweep: " + juce::String (engine.name) + " " + sweep.name + " glides without a zipper (block "
                           + juce::String (r.blockRatio, 2) + ", static " + juce::String (still, 2) + ")");
        }
    }
}
