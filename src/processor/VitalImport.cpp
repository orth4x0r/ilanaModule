#include "ProcessorInternal.h"

#include "../Presets.h"
#include "../dsp/WavetableDoc.h"
#include "../vitalimport/VitalImport.h"
#include "../serumimport/SerumImport.h"

// Vital and Serum 2 preset import (1.1 roadmap): a .vital or .SerumPreset
// file becomes a patch on top of Init. The conversions themselves are
// src/vitalimport/VitalImport.cpp and src/serumimport/SerumImport.cpp; both
// fill the same Conversion, applied here.

// A parameter's value as its knob's travel, 0..1: what a mod route into it is a share of.
static std::function<float (const juce::String&, float)> knobTravel (juce::AudioProcessorValueTreeState& state)
{
    return [&state] (const juce::String& id, float value)
    {
        const auto* parameter = state.getParameter (id);
        return parameter != nullptr ? parameter->convertTo0to1 (value) : 0.0f;
    };
}

void IlanaSynthAudioProcessor::applyConversion (vitalimport::Conversion& conversion, const juce::String& from)
{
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

    for (int macro = 0; macro < (int) conversion.macroNames.size() && macro < Mod::numMacros; ++macro)
        if (conversion.macroNames[(size_t) macro].isNotEmpty())
            setMacroName (macro, conversion.macroNames[(size_t) macro]);

    setCurrentPresetName (conversion.name);
    // Vital's styles (Bass, Lead, Keys, Pad, Percussion, Sequence,
    // Experiment, SFX, Template) are mostly ilanaSynth categories too, and
    // Serum's are read from its preset codes (BA, LD, PD ...).
    auto category = conversion.category.isNotEmpty() ? conversion.category : from;
    category = category.substring (0, 1).toUpperCase() + category.substring (1);
    setPresetMeta (category, from);
    setPresetInfo (conversion.author, conversion.comment);
    ++dataEpoch;
}

bool IlanaSynthAudioProcessor::loadVitalPreset (const juce::File& file, juce::StringArray& notes)
{
    vitalimport::Conversion conversion;
    conversion.toNormalised = knobTravel (apvts);
    const bool ok = vitalimport::convertFile (file, conversion);
    if (ok)
        applyConversion (conversion, "Vital");
    notes = conversion.notes;
    return ok;
}

bool IlanaSynthAudioProcessor::loadSerumPreset (const juce::File& file, juce::StringArray& notes)
{
    serumimport::Conversion conversion;
    conversion.toNormalised = knobTravel (apvts);
    const bool ok = serumimport::convertFile (file, conversion);
    if (ok)
        applyConversion (conversion, "Serum");
    notes = conversion.notes;
    return ok;
}

int IlanaSynthAudioProcessor::importVitalFiles (const juce::Array<juce::File>& files, juce::String& message,
                                                 juce::File* firstSaved)
{
    return importPresetFiles (files, message, firstSaved);
}

// Any mix of .vital and .SerumPreset files: each one is saved as a user
// preset under Vital/ or Serum/.
int IlanaSynthAudioProcessor::importPresetFiles (const juce::Array<juce::File>& files, juce::String& message,
                                                  juce::File* firstSaved)
{
    constexpr int maxFiles = 2000;

    // Through a processor of its own, as the DX7 import does: the open patch,
    // its tables and undo history are not touched.
    auto scratch = std::make_unique<IlanaSynthAudioProcessor>();
    int count = 0, vital = 0, serum = 0;
    juce::StringArray report;
    for (int i = 0; i < files.size() && i < maxFiles; ++i)
    {
        juce::StringArray notes;
        const bool isSerum = files[i].hasFileExtension ("SerumPreset");
        const bool ok = isSerum ? scratch->loadSerumPreset (files[i], notes) : scratch->loadVitalPreset (files[i], notes);
        if (! ok)
        {
            report.add (files[i].getFileName() + ": " + notes.joinIntoString (" "));
            continue;
        }
        auto folder = getUserPresetDirectory().getChildFile (isSerum ? "Serum" : "Vital");
        folder.createDirectory();
        auto name = juce::File::createLegalFileName (scratch->getCurrentPresetName());
        if (name.isEmpty())
            name = files[i].getFileNameWithoutExtension();
        auto target = folder.getChildFile (name + ".ilanapreset");
        for (int n = 2; target.existsAsFile(); ++n)
            target = folder.getChildFile (name + " " + juce::String (n) + ".ilanapreset");
        if (scratch->savePresetToFile (target))
        {
            ++count;
            ++(isSerum ? serum : vital);
            if (firstSaved != nullptr && *firstSaved == juce::File())
                *firstSaved = target;
            if (! notes.isEmpty())
                report.add (target.getFileNameWithoutExtension() + ": " + notes.joinIntoString (" "));
            // The import report sits next to the preset (what was approximated).
            if (! notes.isEmpty())
                target.withFileExtension (isSerum ? "serum-import.txt" : "vital-import.txt").replaceWithText (notes.joinIntoString ("\n") + "\n");
        }
    }
    const auto kind = serum == 0 ? juce::String (" Vital preset") : vital == 0 ? juce::String (" Serum preset") : juce::String (" preset");
    message = "Imported " + juce::String (count) + kind + (count == 1 ? "" : "s") + " to "
              + getUserPresetDirectory().getChildFile (serum == 0 ? "Vital" : vital == 0 ? "Serum" : "").getFullPathName() + ".";
    if (files.size() > maxFiles)
        message << " Only the first " << maxFiles << " were read.";
    lastVitalReport = report;
    return count;
}
