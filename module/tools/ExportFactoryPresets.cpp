// ilanaExportFactory <out folder>: saves every ilanaSynth factory preset as
// an .ilanapreset file, so the ilanaModule import can be measured on all of
// them (ILM_IMPORT_DIR=<out folder> ilanaModuleEngineTest).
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
    int saved = 0;
    for (int i = 0; i < names.size(); ++i)
    {
        processor.loadFactoryPreset (i);
        const auto safe = juce::File::createLegalFileName (juce::String (i).paddedLeft ('0', 3) + " " + names[i]);
        if (processor.savePresetToFile (folder.getChildFile (safe + ".ilanapreset")))
            ++saved;
    }
    std::cout << saved << " of " << names.size() << " factory presets saved" << std::endl;
    return saved == names.size() ? 0 : 1;
}
