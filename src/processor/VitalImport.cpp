#include "ProcessorInternal.h"

#include "../Presets.h"
#include "../dsp/WavetableDoc.h"
#include "../vitalimport/VitalImport.h"

// Vital preset import (1.1 roadmap, item V): a .vital file becomes a patch
// on top of Init. The conversion itself is src/vitalimport/VitalImport.cpp.

bool IlanaSynthAudioProcessor::loadVitalPreset (const juce::File& file, juce::StringArray& notes)
{
    vitalimport::Conversion conversion;
    if (! vitalimport::convertFile (file, conversion))
    {
        notes = conversion.notes;
        return false;
    }

    loadFactoryPreset (0);

    // Wavetables first (their slots), then every parameter in order.
    std::vector<std::pair<juce::String, float>> values = conversion.values;
    int slot = 0;
    for (const auto& table : conversion.tables)
    {
        auto doc = WavetableDoc::fromFrames (table.name, table.frames);
        if (setUserTable (slot, doc))
        {
            const auto prefix = juce::String (OscillatorIds::prefixes[(size_t) table.osc]);
            values.push_back ({ prefix + "_table", (float) (TableFactory::getNumFactoryTables() + slot) });
        }
        else
            conversion.notes.add ("Oscillator " + juce::String (table.osc + 1) + "'s wavetable could not be installed.");
        ++slot;
    }

    for (const auto& [id, value] : values)
        if (auto* parameter = dynamic_cast<juce::RangedAudioParameter*> (apvts.getParameter (id)))
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));

    for (const auto& [lfo, curve] : conversion.lfoCurves)
        setLfoCurve (lfo, curve);
    for (const auto& [modSlot, curve] : conversion.remaps)
        setModRemap (modSlot, curve);

    if (conversion.sample != nullptr && conversion.sampleOsc >= 0)
    {
        auto data = std::make_shared<SampleData>();
        data->buffer = *conversion.sample;
        data->sampleRate = conversion.sampleRate;
        data->name = conversion.sampleName;
        setUserSample (conversion.sampleOsc, data, {});
    }

    for (int macro = 0; macro < (int) conversion.macroNames.size() && macro < 4; ++macro)
        if (conversion.macroNames[(size_t) macro].isNotEmpty())
            setMacroName (macro, conversion.macroNames[(size_t) macro]);

    setCurrentPresetName (conversion.name);
    // Vital's styles (Bass, Lead, Keys, Pad, Percussion, Sequence,
    // Experiment, SFX, Template) are mostly ilanaSynth categories too.
    auto category = conversion.category.isNotEmpty() ? conversion.category : juce::String ("Vital");
    category = category.substring (0, 1).toUpperCase() + category.substring (1);
    setPresetMeta (category, "Vital");
    setPresetInfo (conversion.author, conversion.comment);

    notes = conversion.notes;
    ++dataEpoch;
    return true;
}

int IlanaSynthAudioProcessor::importVitalFiles (const juce::Array<juce::File>& files, juce::String& message,
                                                 juce::File* firstSaved)
{
    constexpr int maxFiles = 2000;
    auto folder = getUserPresetDirectory().getChildFile ("Vital");
    folder.createDirectory();

    // Through a processor of its own, as the DX7 import does: the open patch,
    // its tables and undo history are not touched.
    auto scratch = std::make_unique<IlanaSynthAudioProcessor>();
    int count = 0;
    juce::StringArray report;
    for (int i = 0; i < files.size() && i < maxFiles; ++i)
    {
        juce::StringArray notes;
        if (! scratch->loadVitalPreset (files[i], notes))
        {
            report.add (files[i].getFileName() + ": " + notes.joinIntoString (" "));
            continue;
        }
        auto name = juce::File::createLegalFileName (scratch->getCurrentPresetName());
        if (name.isEmpty())
            name = files[i].getFileNameWithoutExtension();
        auto target = folder.getChildFile (name + ".ilanapreset");
        for (int n = 2; target.existsAsFile(); ++n)
            target = folder.getChildFile (name + " " + juce::String (n) + ".ilanapreset");
        if (scratch->savePresetToFile (target))
        {
            ++count;
            if (firstSaved != nullptr && *firstSaved == juce::File())
                *firstSaved = target;
            if (! notes.isEmpty())
                report.add (target.getFileNameWithoutExtension() + ": " + notes.joinIntoString (" "));
            // The import report sits next to the preset (what was approximated).
            if (! notes.isEmpty())
                target.withFileExtension ("vital-import.txt").replaceWithText (notes.joinIntoString ("\n") + "\n");
        }
    }
    message = "Imported " + juce::String (count) + (count == 1 ? " Vital preset to " : " Vital presets to ") + folder.getFullPathName() + ".";
    if (files.size() > maxFiles)
        message << " Only the first " << maxFiles << " were read.";
    lastVitalReport = report;
    return count;
}
