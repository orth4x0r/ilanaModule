#include "PresetLibrary.h"

#include "ModulePresetData.h"

#include <algorithm>
#include <memory>

namespace ilm
{
juce::String PresetEntry::sectionName (Source s)
{
    switch (s)
    {
        case Source::factory: return "FACTORY";
        case Source::user: return "MY PATCHES";
        case Source::ilanaSynth: return "ILANASYNTH PRESETS";
        case Source::none: break;
    }
    return {};
}

namespace PresetLibrary
{
namespace
{
// The embedded zip, opened on first use (the bytes stay in the binary).
struct Factory
{
    Factory()
        : stream (ModulePresetData::factory_zip, (size_t) ModulePresetData::factory_zipSize, false), zip (stream)
    {
        juce::var index;
        if (const auto* e = zip.getEntry ("index.json"))
            if (std::unique_ptr<juce::InputStream> in { zip.createStreamForEntry (*e) })
                index = juce::JSON::parse (in->readEntireStreamAsString());
        if (const auto* list = index.getArray())
            for (const auto& item : *list)
            {
                PresetEntry entry;
                entry.source = PresetEntry::Source::factory;
                entry.index = (int) entries.size();
                entry.name = item.getProperty ("name", "").toString();
                entry.category = item.getProperty ("category", "").toString();
                entry.tags = item.getProperty ("tags", "").toString();
                files.add (item.getProperty ("file", "").toString());
                entries.push_back (entry);
            }
    }
    juce::MemoryInputStream stream; // (before the zip that reads it)
    juce::ZipFile zip;
    std::vector<PresetEntry> entries;
    juce::StringArray files;
};

Factory& theFactory()
{
    static Factory f;
    return f;
}

juce::File userOverride, ilanaSynthOverride;

juce::File envOr (const char* variable, const juce::String& documentsChild)
{
    const auto env = juce::SystemStats::getEnvironmentVariable (variable, {});
    if (env.isNotEmpty() && juce::File::isAbsolutePath (env)) return juce::File (env);
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (documentsChild);
}

std::vector<PresetEntry> scan (const juce::File& folder, const juce::String& pattern, PresetEntry::Source source)
{
    std::vector<PresetEntry> out;
    if (! folder.isDirectory()) return out;
    for (const auto& item : juce::RangedDirectoryIterator (folder, true, pattern, juce::File::findFiles, juce::File::FollowSymlinks::noCycles))
    {
        const auto f = item.getFile();
        if (f.getFileName().startsWithChar ('.')) continue;
        PresetEntry e;
        e.source = source;
        e.file = f;
        e.name = f.getFileNameWithoutExtension();
        e.category = f.getParentDirectory() == folder ? juce::String() : f.getParentDirectory().getRelativePathFrom (folder).replaceCharacter ('\\', '/');
        out.push_back (e);
    }
    // The top folder first, then each subfolder; names in natural order.
    std::sort (out.begin(), out.end(), [] (const PresetEntry& a, const PresetEntry& b)
    {
        if (a.category != b.category) return a.category.isEmpty() || (b.category.isNotEmpty() && a.category.compareNatural (b.category) < 0);
        return a.name.compareNatural (b.name) < 0;
    });
    return out;
}
} // namespace

const std::vector<PresetEntry>& factory() { return theFactory().entries; }

juce::StringArray factoryCategories()
{
    juce::StringArray categories;
    for (const auto& e : factory()) categories.addIfNotAlreadyThere (e.category);
    return categories;
}

bool loadFactory (int index, Patch& out, std::string& error)
{
    auto& f = theFactory();
    if (index < 0 || index >= (int) f.entries.size()) { error = "no such factory patch"; return false; }
    const auto* e = f.zip.getEntry (f.files[index]);
    std::unique_ptr<juce::InputStream> in { e != nullptr ? f.zip.createStreamForEntry (*e) : nullptr };
    if (in == nullptr) { error = "the factory patch is missing from the plugin"; return false; }
    if (! Patch::fromJson (in->readEntireStreamAsString().toStdString(), out, error)) return false;
    out.name = f.entries[(size_t) index].name.toStdString();
    return true;
}

void setFolderOverrides (const juce::File& user, const juce::File& ilanaSynth)
{
    userOverride = user;
    ilanaSynthOverride = ilanaSynth;
}

juce::File userFolder() { return userOverride != juce::File() ? userOverride : envOr ("ILM_PATCH_DIR", "ilanaModule Patches"); }
juce::File ilanaSynthFolder() { return ilanaSynthOverride != juce::File() ? ilanaSynthOverride : envOr ("ILM_ILANASYNTH_DIR", "ilanaSynth Presets"); }

std::vector<PresetEntry> userPatches() { return scan (userFolder(), juce::String ("*") + userExtension, PresetEntry::Source::user); }
std::vector<PresetEntry> ilanaSynthPresets() { return scan (ilanaSynthFolder(), "*.ilanapreset", PresetEntry::Source::ilanaSynth); }

std::vector<PresetEntry> listOf (PresetEntry::Source source)
{
    if (source == PresetEntry::Source::user) return userPatches();
    if (source == PresetEntry::Source::ilanaSynth) return ilanaSynthPresets();
    if (source != PresetEntry::Source::factory) return {};
    std::vector<PresetEntry> out;
    out.reserve (factory().size());
    for (const auto& category : factoryCategories())
        for (const auto& e : factory())
            if (e.category == category) out.push_back (e);
    return out;
}

bool loadUser (const juce::File& file, Patch& out, std::string& error)
{
    juce::MemoryBlock bytes;
    if (! file.loadFileAsData (bytes)) { error = "can't read " + file.getFileName().toStdString(); return false; }
    if (! Patch::fromJson (bytes.toString().toStdString(), out, error)) return false;
    out.name = file.getFileNameWithoutExtension().toStdString(); // (the file's name is the patch's)
    return true;
}

juce::String legalName (const juce::String& typed)
{
    static const juce::String forbidden ("/\\:*?\"<>|");
    juce::String kept;
    for (auto p = typed.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        if (c >= 0x20 && c != 0x7f && ! forbidden.containsChar (c)) kept << juce::String::charToString (c);
    }
    auto name = kept.trim().substring (0, 120).trimCharactersAtEnd (". ").trimEnd();
    // Windows keeps CON, PRN, AUX, NUL, COM1-9 and LPT1-9 for devices.
    const auto stem = name.upToFirstOccurrenceOf (".", false, false).trimEnd().toUpperCase();
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL"
        || ((stem.startsWith ("COM") || stem.startsWith ("LPT")) && stem.length() == 4 && stem[3] >= '1' && stem[3] <= '9'))
        name = "_" + name;
    return name;
}

juce::File userFileFor (const juce::String& legal) { return userFolder().getChildFile (legal + userExtension); }

bool writeUser (const Patch& patch, const juce::File& file, std::string& error)
{
    if (! file.getParentDirectory().createDirectory()) { error = "can't make the folder " + file.getParentDirectory().getFullPathName().toStdString(); return false; }
    const auto json = patch.toJson();
    if (! file.replaceWithData (json.data(), json.size())) { error = "can't write " + file.getFullPathName().toStdString(); return false; }
    return true;
}

PresetEntry findByName (const juce::String& name)
{
    if (name.isEmpty()) return {};
    for (const auto& e : userPatches())
        if (e.name == name) return e;
    for (const auto& e : factory())
        if (e.name == name) return e;
    return {};
}
} // namespace PresetLibrary
} // namespace ilm
