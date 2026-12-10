// ilmPackFactory <exported folder> <out zip>: ilanaSynth's factory presets as
// ilanaModule patches, packed into the one file the plugin carries
// (module/presets/factory.zip, embedded by module/plugin/CMakeLists.txt).
// The zip holds index.json ([{ name, category, tags, file }] in the factory
// order) and one compact patch JSON per preset (patches/NNN.json), each
// converted once here by the import (ImportIlana), so the plugin converts
// nothing when it opens.
//
// Regenerate after ilanaSynth's factory presets or the import change:
//   ninja -C build ilanaExportFactory
//   build/ilanaExportFactory_artefacts/Release/ilanaExportFactory /tmp/ilsfactory
//   ninja -C build-proof ilmPackFactory
//   build-proof/module/engine/test/ilmPackFactory_artefacts/Release/ilmPackFactory /tmp/ilsfactory module/presets/factory.zip
// then rebuild the plugin (the zip is binary data: CMake picks it up) and
// commit the zip. The entries carry a fixed date, so the same presets pack
// to the same bytes.
#include "ImportIlana.h"

#include <iostream>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    if (argc < 3)
    {
        std::cerr << "usage: ilmPackFactory <exported folder> <out zip>" << std::endl;
        return 1;
    }
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    const auto folder = cwd.getChildFile (argv[1]);
    const auto out = cwd.getChildFile (argv[2]);
    const auto index = juce::JSON::parse (folder.getChildFile ("index.json"));
    const auto* entries = index.getArray();
    if (entries == nullptr || entries->isEmpty())
    {
        std::cerr << "no index.json in " << folder.getFullPathName() << " (run ilanaExportFactory first)" << std::endl;
        return 1;
    }
    const juce::Time fixedDate (2026, 11, 10, 0, 0, 0, 0, false);
    juce::ZipFile::Builder zip;
    juce::Array<juce::var> packed;
    int failed = 0;
    for (const auto& e : *entries)
    {
        const auto name = e.getProperty ("name", "").toString();
        const auto source = folder.getChildFile (e.getProperty ("file", "").toString());
        auto result = ilm::importIlanaPreset (source);
        if (! result.ok)
        {
            std::cerr << "can't import " << name << ": " << result.error << std::endl;
            ++failed;
            continue;
        }
        result.patch.name = name.toStdString();
        // Compact: one line, no indents (Patch::fromJson reads it the same).
        const auto json = juce::JSON::toString (juce::JSON::parse (juce::String (result.patch.toJson())), true);
        const auto file = "patches/" + juce::String (packed.size()).paddedLeft ('0', 3) + ".json";
        zip.addEntry (new juce::MemoryInputStream (json.toRawUTF8(), json.getNumBytesAsUTF8(), true), 9, file, fixedDate);
        auto* item = new juce::DynamicObject();
        item->setProperty ("name", name);
        item->setProperty ("category", e.getProperty ("category", ""));
        item->setProperty ("tags", e.getProperty ("tags", ""));
        item->setProperty ("file", file);
        packed.add (juce::var (item));
    }
    const auto indexJson = juce::JSON::toString (juce::var (packed), true);
    zip.addEntry (new juce::MemoryInputStream (indexJson.toRawUTF8(), indexJson.getNumBytesAsUTF8(), true), 9, "index.json", fixedDate);
    out.deleteFile();
    out.getParentDirectory().createDirectory();
    {
        juce::FileOutputStream stream (out);
        if (! stream.openedOk() || ! zip.writeToStream (stream, nullptr))
        {
            std::cerr << "can't write " << out.getFullPathName() << std::endl;
            return 1;
        }
    }
    std::cout << packed.size() << " of " << entries->size() << " presets packed, " << out.getSize() << " bytes" << std::endl;
    return failed == 0 ? 0 : 1;
}
