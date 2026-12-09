#include "GroupLibrary.h"

#include <juce_core/juce_core.h>

#include <algorithm>

namespace ilm::GroupLibrary
{
namespace
{
juce::File& override()
{
    static juce::File f;
    return f;
}

juce::File dir()
{
    if (override() != juce::File()) return override();
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("ilanaModule").getChildFile ("Groups");
}

const char* extension = ".ilmgroup";
} // namespace

std::string folder() { return dir().getFullPathName().toStdString(); }
void setFolder (const std::string& path) { override() = juce::File (juce::String (path)); }

std::vector<std::string> names()
{
    std::vector<std::string> out;
    for (auto& f : dir().findChildFiles (juce::File::findFiles, false, juce::String ("*") + extension))
        out.push_back (f.getFileNameWithoutExtension().toStdString());
    std::sort (out.begin(), out.end());
    return out;
}

bool save (const Patch& part, std::string& savedAs)
{
    if (part.modules.empty()) return false;
    auto base = juce::File::createLegalFileName (juce::String (part.name).trim());
    if (base.isEmpty()) base = "Group";
    const auto folder = dir();
    if (! folder.createDirectory()) return false;
    auto file = folder.getChildFile (base + extension);
    for (int n = 2; file.exists(); ++n) file = folder.getChildFile (base + " " + juce::String (n) + extension);
    Patch named = part;
    named.name = file.getFileNameWithoutExtension().toStdString();
    if (! named.groups.empty()) named.groups.front().name = named.name;
    if (! file.replaceWithText (juce::String (named.toJson()))) return false;
    savedAs = named.name;
    return true;
}

bool load (const std::string& name, Patch& out)
{
    // A name from the list, never a path.
    if (name.empty() || name.find_first_of ("/\\") != std::string::npos || name.find ("..") != std::string::npos) return false;
    const auto file = dir().getChildFile (juce::String (name) + extension);
    if (! file.existsAsFile()) return false;
    std::string error;
    return Patch::fromJson (file.loadFileAsString().toStdString(), out, error);
}
} // namespace ilm::GroupLibrary
