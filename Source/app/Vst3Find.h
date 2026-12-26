#pragma once
// Finds a VST3 that a session or rig names by a file that is not there: it was moved (for example into the uFx Audio folder),
// or the session was saved on another computer or another system (a Windows path means nothing on a Mac).
// A plugin's unique id is the same on Windows, macOS and Linux, so the right one is recognised wherever it is installed.
#include <juce_audio_processors/juce_audio_processors.h>

namespace vst3find
{
    inline bool isThere (const juce::PluginDescription& d)
    {
        return juce::File::isAbsolutePath (d.fileOrIdentifier) && juce::File (d.fileOrIdentifier).exists();
    }

    inline bool samePlugin (const juce::PluginDescription& a, const juce::PluginDescription& b)
    {
        if (a.uniqueId != 0 && a.uniqueId == b.uniqueId) return true;
        return a.name.equalsIgnoreCase (b.name) && a.manufacturerName.equalsIgnoreCase (b.manufacturerName);
    }

    // "TheG7.vst3" from a path of any system
    inline juce::String fileNameOf (const juce::String& path)
    {
        return path.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);
    }

    // The same plugin's file name. Six of ours were renamed: Windows and the Mac keep the first file name, on Linux the file has the newest one.
    inline bool sameFileName (const juce::String& a, const juce::String& b)
    {
        if (a.equalsIgnoreCase (b)) return true;
        static const char* const renamed[][2] = { { "uFEQ", "LevelTheField" }, { "The Scalpel", "LevelTheField" }, { "uFEQ", "The Scalpel" }, { "uF76", "The Black and Blue" }, { "uFx Tuner", "The U-Tuner" },
                                                  { "The King", "The Unicycle" }, { "The Horseman", "The Unicorn" }, { "TheDarkOne", "The Dual" } };
        for (auto& r : renamed)
        {
            const auto was = juce::String (r[0]) + ".vst3", now = juce::String (r[1]) + ".vst3";
            if ((a.equalsIgnoreCase (was) && b.equalsIgnoreCase (now)) || (a.equalsIgnoreCase (now) && b.equalsIgnoreCase (was))) return true;
        }
        return false;
    }

    // The description to load: d itself when its file is there, else the same plugin where it is installed on this computer, else d
    // (loading it then reports that the file is missing). 'installed' gives the VST3 files of this computer; it is only asked when needed.
    inline juce::PluginDescription resolve (const juce::PluginDescription& d, const juce::Array<juce::PluginDescription>& known,
                                            juce::AudioPluginFormat& vst3, const std::function<juce::StringArray()>& installed)
    {
        if (isThere (d)) return d;
        for (auto& k : known)
            if (samePlugin (d, k) && isThere (k)) return k;

        const auto wanted = fileNameOf (d.fileOrIdentifier);
        if (wanted.isEmpty()) return d;
        for (auto& path : installed())
            if (sameFileName (fileNameOf (path), wanted))
            {
                juce::OwnedArray<juce::PluginDescription> found;
                vst3.findAllTypesForFile (found, path);
                for (auto* f : found) if (samePlugin (d, *f)) return *f;
            }
        return d;
    }

    // where a file chooser for VST3s starts: the folder installers use, or the user's own on Linux
    inline juce::File usualFolder()
    {
        const auto paths = juce::VST3PluginFormat().getDefaultLocationsToSearch();
       #if JUCE_WINDOWS || JUCE_MAC
        return paths[paths.getNumPaths() - 1];
       #else
        return paths[0];
       #endif
    }
}
