// ilanaExportFactory <out folder>: saves every ilanaSynth factory preset as
// an .ilanapreset file, so the ilanaModule import can be measured on all of
// them (ILM_IMPORT_DIR=<out folder> ilanaModuleEngineTest), and index.json
// beside them: each file's preset name, browse category and tags, in the
// factory order (ilmPackFactory reads it to build module/presets/factory.zip).
#include "../../src/PluginProcessor.h"
#include <iostream>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    if (argc < 2)
    {
        std::cerr << "usage: ilanaExportFactory <out folder>" << std::endl;
        return 1;
    }
    const juce::File folder (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
    folder.createDirectory();
    IlanaSynthAudioProcessor processor;
    processor.setNonRealtime (true);
    processor.prepareToPlay (48000.0, 256);
    const auto names = processor.getFactoryPresetNames();
    // (The factory presets come first in these lists; user presets follow.)
    const auto categories = processor.getAllPresetCategories();
    const auto tags = processor.getAllPresetTags();
    juce::Array<juce::var> index;
    int saved = 0;
    for (int i = 0; i < names.size(); ++i)
    {
        processor.loadFactoryPreset (i);
        const auto safe = juce::File::createLegalFileName (juce::String (i).paddedLeft ('0', 3) + " " + names[i]);
        if (! processor.savePresetToFile (folder.getChildFile (safe + ".ilanapreset")))
            continue;
        ++saved;
        auto* entry = new juce::DynamicObject();
        entry->setProperty ("name", names[i]);
        entry->setProperty ("category", categories[i]);
        entry->setProperty ("tags", tags[i]);
        entry->setProperty ("file", safe + ".ilanapreset");
        index.add (juce::var (entry));
    }
    if (! folder.getChildFile ("index.json").replaceWithText (juce::JSON::toString (juce::var (index))))
    {
        std::cerr << "could not write index.json" << std::endl;
        return 1;
    }
    std::cout << saved << " of " << names.size() << " factory presets saved" << std::endl;
    return saved == names.size() ? 0 : 1;
}
