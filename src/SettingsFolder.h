#pragma once

#include <juce_core/juce_core.h>

// Where the editor's settings file (ilanaSynth.settings) lives. JUCE puts a
// PropertiesFile's folder under the application data folder on Windows and
// under Library on the Mac, but straight into the home folder on Linux
// (~/ilanaSynth/). There it belongs in the config folder, ~/.config
// (GitHub issue #233).
namespace SettingsFolder
{
// Moves the settings an older build left at `older` to `current`, once: a
// file already at `current` is never replaced. The old folder goes only if
// nothing else is in it (it may be a clone of the source in the home folder).
inline void adoptOlderFile (const juce::File& older, const juce::File& current)
{
    if (current.exists() || ! older.existsAsFile())
        return;
    if (current.getParentDirectory().createDirectory().wasOk() && older.moveFileTo (current)
        && older.getParentDirectory().getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
        older.getParentDirectory().deleteFile();
}

// For juce::PropertiesFile::Options::folderName.
inline juce::String name()
{
   #if JUCE_LINUX || JUCE_BSD
    const auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ilanaSynth");
    adoptOlderFile (juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("ilanaSynth/ilanaSynth.settings"),
                    folder.getChildFile ("ilanaSynth.settings"));
    return folder.getFullPathName();
   #else
    return "ilanaSynth";
   #endif
}
} // namespace SettingsFolder
