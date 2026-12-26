// The built plugin, as a host sees it: ilanaModulePluginTest <ilanaModule.vst3>
// loads the file, gives it a patch whose only sound is a CODE box and plays a
// note. The engine and canvas tests compile their own copy of the engine, so
// they pass even when the plugin itself was built without the compiler; this
// one links none of ilanaModule's code.
#include <juce_audio_processors/juce_audio_processors.h>

#include <iostream>

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 480;

const char* const codePatch = R"({ "format": 1, "name": "CODE", "next_id": 4,
  "modules": [ { "id": 1, "kind": "notes_in" },
               { "id": 2, "kind": "code", "x": 300, "data": "phase = (+(freq / SR) : wrap) ~ _;\nprocess = (2.0 * phase - 1.0) * gate * 0.3;" },
               { "id": 3, "kind": "out", "x": 600 } ],
  "cables": [ { "from": 1, "from_port": "notes", "to": 2, "to_port": "notes" },
              { "from": 2, "from_port": "out", "to": 3, "to_port": "in" } ] })";

// JUCE's VST3 host keeps a plugin's state as XML, the component's own bytes
// (for ilanaModule the patch's JSON) in base64.
bool loadPatch (juce::AudioPluginInstance& plugin, const juce::String& json)
{
    juce::MemoryBlock state;
    plugin.getStateInformation (state);
    const auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    auto* component = xml != nullptr ? xml->getChildByName ("IComponent") : nullptr;
    if (component == nullptr) return false;
    component->deleteAllTextElements();
    component->addTextElement (juce::MemoryBlock (json.toRawUTF8(), json.getNumBytesAsUTF8()).toBase64Encoding());
    juce::AudioProcessor::copyXmlToBinary (*xml, state);
    plugin.setStateInformation (state.getData(), (int) state.getSize());
    return true;
}

// The loudest sample over some blocks, a note starting with the first.
float play (juce::AudioPluginInstance& plugin, int blocks, bool note)
{
    juce::AudioBuffer<float> buffer (juce::jmax (2, plugin.getTotalNumInputChannels(), plugin.getTotalNumOutputChannels()), blockSize);
    float peak = 0.0f;
    for (int i = 0; i < blocks; ++i)
    {
        buffer.clear();
        juce::MidiBuffer midi;
        if (note && i == 0) midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        plugin.processBlock (buffer, midi);
        peak = juce::jmax (peak, buffer.getMagnitude (0, blockSize));
    }
    return peak;
}
} // namespace

int main (int argc, char* argv[])
{
    if (argc < 2) { std::cout << "usage: ilanaModulePluginTest <ilanaModule.vst3>" << std::endl; return 2; }
    const juce::ScopedJuceInitialiser_GUI juceInit;
    const auto path = juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (argv[1])).getFullPathName();

    juce::VST3PluginFormat vst3;
    juce::OwnedArray<juce::PluginDescription> types;
    vst3.findAllTypesForFile (types, path);
    juce::AudioPluginFormatManager formats;
    formats.addFormat (new juce::VST3PluginFormat());
    juce::String error ("no plugin in it");
    const auto plugin = types.isEmpty() ? nullptr : formats.createPluginInstance (*types[0], sampleRate, blockSize, error);
    if (plugin == nullptr) { std::cout << "FAIL could not load " << path << ": " << error << std::endl; return 1; }

    plugin->setNonRealtime (true); // waits for the native build
    plugin->prepareToPlay (sampleRate, blockSize);
    const bool loaded = loadPatch (*plugin, codePatch);
    const auto before = play (*plugin, 20, false), sounding = play (*plugin, 50, true);
    plugin->releaseResources();

    // Quiet before the note: what sounds is the CODE box, not another patch.
    const bool ok = loaded && before == 0.0f && sounding > 0.01f;
    std::cout << (ok ? "ok   " : "FAIL ") << "the built plugin compiles and plays a CODE box (state "
              << (loaded ? "loaded" : "NOT loaded") << ", peak " << before << " before the note, " << sounding << " with it)" << std::endl;
    if (ok) std::cout << "THE BUILT PLUGIN PASSED" << std::endl;
    else if (loaded && sounding <= 0.01f) std::cout << "     Silent: was ilanaModule built without libfaust (ILM_FAUST)?" << std::endl;
    return ok ? 0 : 1;
}
