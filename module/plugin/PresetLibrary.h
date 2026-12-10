// ilanaModule's patches, in three lists:
//   FACTORY             ilanaSynth's factory presets, converted once by
//                       ilmPackFactory and carried in the plugin
//                       (module/presets/factory.zip): the index is read the
//                       first time a list is asked for, a patch when loaded.
//   MY PATCHES          Documents/ilanaModule Patches/*.ilmpatch (patch JSON,
//                       UTF-8; subfolders too). ILM_PATCH_DIR moves it (tests).
//   ILANASYNTH PRESETS  Documents/ilanaSynth Presets/*.ilanapreset (and its
//                       subfolders), read only, loaded through the import.
//                       ILM_ILANASYNTH_DIR moves it (tests).
// Message thread only.
#pragma once

#include "Patch.h"

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace ilm
{
struct PresetEntry
{
    enum class Source { none, factory, user, ilanaSynth };
    Source source = Source::none;
    int index = -1;            // factory: its place in the factory order
    juce::File file;           // user / ilanaSynth
    juce::String name;
    juce::String category;     // factory: its category; else the subfolder ("" at the top)
    juce::String tags;         // factory: "Bass, Gritty, ..."

    bool isNone() const { return source == Source::none; }
    bool sameAs (const PresetEntry& o) const
    {
        return source == o.source && source != Source::none && (source == Source::factory ? index == o.index : file == o.file);
    }
    // FACTORY, MY PATCHES, ILANASYNTH PRESETS.
    static juce::String sectionName (Source s);
};

namespace PresetLibrary
{
constexpr const char* userExtension = ".ilmpatch";

// The factory index, in ilanaSynth's factory order (empty if the zip is missing).
const std::vector<PresetEntry>& factory();
// The factory categories in the order they first appear.
juce::StringArray factoryCategories();
// A factory patch, converted already (no import at load time).
bool loadFactory (int index, Patch& out, std::string& error);

juce::File userFolder();
juce::File ilanaSynthFolder();
// Tests: folders in place of the environment's and Documents' (File() = none).
void setFolderOverrides (const juce::File& user, const juce::File& ilanaSynth);

// Read now from disk, sorted by subfolder then name.
std::vector<PresetEntry> userPatches();
std::vector<PresetEntry> ilanaSynthPresets();
// A source's list in the browser's order (FACTORY by category).
std::vector<PresetEntry> listOf (PresetEntry::Source source);

bool loadUser (const juce::File& file, Patch& out, std::string& error);
// The name as a file name can hold it ("" when nothing is left).
juce::String legalName (const juce::String& typed);
juce::File userFileFor (const juce::String& legal);
bool writeUser (const Patch& patch, const juce::File& file, std::string& error);

// A loaded session knows only its patch's name: the user patch of that
// name, else the factory one, else none.
PresetEntry findByName (const juce::String& name);
} // namespace PresetLibrary
} // namespace ilm
