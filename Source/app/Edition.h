#pragma once
// Which app this build is. One source tree makes the standalone apps:
//   MDAW_EDITION 1  Modular DAW (E-Series): every desk, no 500 lunchbox
//   MDAW_EDITION 2  Ridgeline 16: a 16-channel US-style desk with two 500-series slots in every channel
//   MDAW_EDITION 3  Graphite E, 4  Albion A, 5  Northgate 12, 6  Marlow 73: one desk each, as its own program
//                   (Umberto, December 24). The same DAW as Modular DAW, opening on and keeping to its own desk.
//   MDAW_EDITION 7  TheUmbrella: the capture tool on its own, without a console. Its program lives in the TheUmbrella
//                   repository, which takes these files from here.
// CMake sets MDAW_EDITION for each app target; tests build as edition 1.
#include <juce_core/juce_core.h>

#ifndef MDAW_EDITION
 #define MDAW_EDITION 1
#endif

namespace edition
{
    inline constexpr bool ridgeline = MDAW_EDITION == 2;
    inline constexpr bool umbrella = MDAW_EDITION == 7;
    // TheUmbrella loaded in a DAW, where the interface belongs to the DAW
   #ifdef MDAW_PLUGIN
    inline constexpr bool plugin = true;
   #else
    inline constexpr bool plugin = false;
   #endif
    // one of the desks as a program of its own: it opens on that desk, and its projects stay on it
    // (Ridgeline 16 too, since December 25: every desk's own program is that desk alone, so all five work alike)
    inline constexpr bool singleDesk = MDAW_EDITION >= 2 && MDAW_EDITION <= 6;
    // the console model (GraphiteStrip::Model) the app starts on: Graphite E 0, Albion A 1, Northgate 12 2,
    // Marlow 73 3, Ridgeline 16 4
    inline constexpr int deskModel = MDAW_EDITION == 2 ? 4 : singleDesk ? MDAW_EDITION - 3 : 0;   // Ridgeline 16 first, as 2 - 3 would be wrong

    // the app's own name, as on its window, folders and messages
    inline const char* name()
    {
        switch (MDAW_EDITION)
        {
            case 2: return "Ridgeline 16";
            case 3: return "Graphite E";
            case 4: return "Albion A";
            case 5: return "Northgate 12";
            case 6: return "Marlow 73";
            case 7: return "TheUmbrella";
            default: return "Modular DAW";
        }
    }
    inline juce::String title()    { return juce::String (name()) + " by Umberfield Audio"; }

    // settings, layout, crash logs and plugin lists: each app keeps its own, so the two can be installed side by side
    inline juce::File dataFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("uFx Audio").getChildFile (name());
    }
    // where sessions go by default. Both apps open each other's sessions.
    // Every DAW lives in Documents\Modular DAW (Umberto, December 25): Modular DAW's own sessions, reports and bounces
    // there, and each desk's in its own folder inside it (Documents\Modular DAW\Marlow 73\Sessions and so on).
    // TheUmbrella, not a DAW, keeps its own folder. Sessions saved before stay where they are and open as ever.
    inline juce::File documents()
    {
        const auto docs = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        if (MDAW_EDITION <= 1 || MDAW_EDITION == 7) return docs.getChildFile (name());
        return docs.getChildFile ("Modular DAW").getChildFile (name());
    }
    // where a desk kept its things before (Documents\<desk>): its TheUmbrella captures, IRs and templates are still
    // found there until the new folder has its own
    inline juce::File documentsFor (const juce::String& sub)
    {
        const auto now = documents().getChildFile (sub);
        const auto before = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (name()).getChildFile (sub);
        return ! now.isDirectory() && before.isDirectory() ? before : now;
    }
}

// The 500 lunchbox and its modules: left out of the E-Series build (the code stays), the heart of Ridgeline 16.
inline constexpr bool kWith500 = edition::ridgeline;
