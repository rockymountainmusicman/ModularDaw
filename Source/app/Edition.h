#pragma once
// Which app this build is. One source tree makes two standalone apps:
//   MDAW_EDITION 1  Modular DAW (E-Series): the Graphite consoles, no 500 lunchbox
//   MDAW_EDITION 2  Ridgeline 16: a 16-channel US-style desk with two 500-series slots in every channel
// CMake sets MDAW_EDITION for each app target; tests build as edition 1.
#include <juce_core/juce_core.h>

#ifndef MDAW_EDITION
 #define MDAW_EDITION 1
#endif

namespace edition
{
    inline constexpr bool ridgeline = MDAW_EDITION == 2;

    // the app's own name, as on its window, folders and messages
    inline const char* name()      { return ridgeline ? "Ridgeline 16" : "Modular DAW"; }
    inline juce::String title()    { return juce::String (name()) + " by Umberfield Audio"; }

    // settings, layout, crash logs and plugin lists: each app keeps its own, so the two can be installed side by side
    inline juce::File dataFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("uFx Audio").getChildFile (name());
    }
    // where sessions go by default. Both apps open each other's sessions.
    inline juce::File documents()
    {
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (name());
    }
}

// The 500 lunchbox and its modules: left out of the E-Series build (the code stays), the heart of Ridgeline 16.
inline constexpr bool kWith500 = edition::ridgeline;
