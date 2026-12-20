#pragma once

// When the app crashes, write what it was doing (the last plugin step) and a stack backtrace to crash.txt in the
// app's data folder, and say so at the next start. Most crashes in a host come from a plugin, and the backtrace names
// the module (the plugin's .vst3 or the app) that crashed.
#include <juce_core/juce_core.h>
#include <atomic>
#include <cstring>

namespace crashlog
{
    inline juce::File folder() { return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("uFx Audio/Modular DAW"); }
    inline juce::File file() { return folder().getChildFile ("crash.txt"); }

    inline char stepText[512] {};
    inline std::atomic<bool> firstBlockPending { false };

    // message thread: what is about to happen, e.g. "CR-78 CompuRhythm: opening its window"
    inline void step (const juce::String& s)
    {
        const auto utf = s.toRawUTF8();
        std::strncpy (stepText, utf, sizeof (stepText) - 1);
        stepText[sizeof (stepText) - 1] = 0;
    }

    inline void handler (void*)
    {
        juce::String text;
        text << "Modular DAW crashed at " << juce::Time::getCurrentTime().toString (true, true) << "\n"
             << "Last step: " << (stepText[0] != 0 ? stepText : "(none)") << "\n\n"
             << juce::SystemStats::getStackBacktrace();
        folder().createDirectory();
        file().replaceWithText (text);
    }

    inline void install() { juce::SystemStats::setApplicationCrashHandler (handler); }

    // the first lines of a crash report left by the last run, then the report is renamed so it is told only once
    inline juce::String takeLastReport()
    {
        auto f = file();
        if (! f.existsAsFile()) return {};
        juce::StringArray lines; lines.addLines (f.loadFileAsString());
        f.moveFileTo (folder().getChildFile ("crash-previous.txt"));
        juce::String head;
        for (int i = 0; i < juce::jmin (2, lines.size()); ++i) head << lines[i] << "\n";
        return head;
    }
}
