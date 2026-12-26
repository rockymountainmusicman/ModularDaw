#pragma once
// Training a capture on this computer, without the internet: NAM's own trainer, as a program beside TheUmbrella
// (trainer/umbrella_trainer.py in the TheUmbrella repository). It says how far it is in lines of JSON.
#include <juce_core/juce_core.h>

namespace umbrella
{
    class Trainer
    {
    public:
        // where the installer puts it
        static juce::File program()
        {
            if (const auto own = juce::SystemStats::getEnvironmentVariable ("UMBRELLA_TRAINER", {}); own.isNotEmpty()) return juce::File (own);
            using F = juce::File;
           #if JUCE_WINDOWS
            return F::getSpecialLocation (F::globalApplicationsDirectory).getChildFile ("Umberfield Audio/TheUmbrella Trainer/TheUmbrellaTrainer.exe");
           #elif JUCE_MAC
            return F ("/Applications/Umberfield Audio/TheUmbrella Trainer/TheUmbrellaTrainer");
           #else
            return F::getSpecialLocation (F::userHomeDirectory).getChildFile (".local/share/Umberfield Audio/TheUmbrella Trainer/TheUmbrellaTrainer");
           #endif
        }
        static bool installed() { return program().existsAsFile(); }

        // background thread: runs until it is through, or stopped. `heard` gets every line it says. Returns the problem, if there is one.
        juce::String run (const juce::StringArray& what, const std::function<void (const juce::var&)>& heard)
        {
            juce::StringArray all { program().getFullPathName() }; all.addArray (what);
            {
                const juce::ScopedLock l (lock);
                if (stopped) return "Stopped.";
                child = std::make_unique<juce::ChildProcess>();
                if (! child->start (all)) { child = nullptr; return "The trainer didn't start."; }
            }
            juce::String problem, line;
            bool finished = false;
            juce::MemoryOutputStream bytes;
            char c[512];
            for (int n; (n = child->readProcessOutput (c, 1)) > 0;)   // a line at a time: more would wait until that much has come
            {
                if (c[0] != '\n') { bytes.write (c, (size_t) n); continue; }
                line = bytes.toUTF8(); bytes.reset();
                if (! line.startsWith ("{\"at\"")) continue;
                const auto v = juce::JSON::parse (line);
                const auto at = v["at"].toString();
                if (at == "failed") problem = v["why"].toString();
                finished = finished || at == "done" || at == "speed";
                heard (v);
            }
            const juce::ScopedLock l (lock);
            child = nullptr;
            if (stopped) return "Stopped.";
            return problem.isNotEmpty() ? problem : finished ? juce::String() : juce::String ("The trainer ended by itself.");
        }
        // any thread
        void stop() { const juce::ScopedLock l (lock); stopped = true; if (child != nullptr) child->kill(); }

        // "about 1 h 40 min"
        static juce::String words (double seconds)
        {
            const int m = juce::jmax (1, juce::roundToInt (seconds / 60.0));
            if (m < 60) return "about " + juce::String (m) + " min";
            const int near = juce::roundToInt (m / 10.0) * 10;
            return "about " + juce::String (near / 60) + " h" + (near % 60 == 0 ? juce::String() : " " + juce::String (near % 60) + " min");
        }

    private:
        juce::CriticalSection lock;
        std::unique_ptr<juce::ChildProcess> child;
        bool stopped = false;
    };
}
