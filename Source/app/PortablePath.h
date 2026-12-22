#pragma once
// File names as sessions store them: relative to the session folder with forward slashes, so a session made on Windows, macOS or
// Linux opens on the other two. Sessions from before this, made on Windows, have backslashes; those are understood too.
#include <juce_core/juce_core.h>

namespace portable
{
    inline juce::String stored (const juce::File& f, const juce::File& sessionDir)
    {
       #if JUCE_WINDOWS
        return f.getRelativePathFrom (sessionDir).replaceCharacter ('\\', '/');
       #else
        return f.getRelativePathFrom (sessionDir);
       #endif
    }

    inline juce::File find (const juce::File& sessionDir, const juce::String& name)
    {
       #if ! JUCE_WINDOWS
        if (name.containsChar ('\\') && ! sessionDir.getChildFile (name).exists())
            return sessionDir.getChildFile (name.replaceCharacter ('\\', '/'));
       #endif
        return sessionDir.getChildFile (name);
    }
}
