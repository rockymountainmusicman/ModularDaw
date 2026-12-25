#pragma once
// The performance report: what the interface and the audio cost on this PC, desk by desk, and every command with the
// desk it went to. It is always running, cheaply (a few atomics per timer tick and audio block), so a slow moment can
// be written up after it happened: File > Save performance report. Built to find the lag with a second desk open on a
// machine we can't sit at.
//
//   UI response   a helper thread asks the message thread to run a tiny job every 20 ms and times how long it waits.
//                 Waits over 50 ms are felt as lag, over 200 ms as a freeze.
//   per desk      its timer tick and the gaps between ticks on the message thread, and its audio render against the block's time.
//   events        the last 600 commands, keys, window switches and desk changes, with the desk that took each one.
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <atomic>
#include <mutex>
#include <deque>

namespace perf
{
    struct Stat
    {
        std::atomic<double> sumMs { 0 }, maxMs { 0 };
        std::atomic<uint64_t> count { 0 }, over { 0 };   // over: past the limit given to add()
        void add (double ms, double limitMs)
        {
            sumMs.fetch_add (ms);
            count.fetch_add (1);
            for (double m = maxMs.load(); ms > m && ! maxMs.compare_exchange_weak (m, ms);) {}
            if (limitMs > 0 && ms > limitMs) over.fetch_add (1);
        }
        void reset() { sumMs = 0; maxMs = 0; count = 0; over = 0; }
        juce::String line (const juce::String& what, const juce::String& overText) const
        {
            const auto n = count.load();
            if (n == 0) return what + ": none yet\n";
            return what + ": " + juce::String ((juce::int64) n) + " times, average " + juce::String (sumMs.load() / (double) n, 3)
                 + " ms, worst " + juce::String (maxMs.load(), 2) + " ms" + (overText.isNotEmpty() ? ", " + juce::String ((juce::int64) over.load()) + " " + overText : juce::String()) + "\n";
        }
    };

    // slot 0 is the main desk, 1 to 6 the desks opened from Desks
    constexpr int kSlots = 8;
    struct Desk
    {
        Stat timer, gap, audio;
        std::atomic<bool> used { false };
        juce::String name;   // message thread
        void reset() { timer.reset(); gap.reset(); audio.reset(); }
    };

    struct Monitor final : private juce::Thread
    {
        static Monitor& get() { static Monitor m; return m; }

        std::array<Desk, kSlots> desks;
        Stat uiWait;                                 // message thread: how long a job waited to run
        Stat block;                                  // audio thread: the whole block, every desk and the main one
        std::atomic<uint64_t> lag50 { 0 }, freeze200 { 0 }, freeze1000 { 0 };
        std::atomic<double> worstStall { 0 };
        juce::Time since = juce::Time::getCurrentTime();
        // set once by the app: where this thread writes a report by itself while the screen is frozen for 3 s or more,
        // since a frozen app can't write one (an audio driver that hangs when its interface is unplugged, say)
        juce::File frozenFolder;

        Desk& desk (int slot) { return desks[(size_t) juce::jlimit (0, kSlots - 1, slot)]; }

        void named (int slot, const juce::String& name) { auto& d = desk (slot); d.name = name; d.used = true; }

        void event (int slot, const juce::String& what)
        {
            const std::lock_guard<std::mutex> g (lock);
            events.push_back ({ juce::Time::getMillisecondCounterHiRes(), slot, what });
            while (events.size() > 600) events.pop_front();
        }

        void reset()
        {
            for (auto& d : desks) d.reset();
            block.reset(); uiWait.reset(); lag50 = 0; freeze200 = 0; freeze1000 = 0; worstStall = 0;
            since = juce::Time::getCurrentTime();
            const std::lock_guard<std::mutex> g (lock);
            events.clear();
        }

        // the report as text; `extra` is what the app adds (audio device, CPU, desks open)
        juce::String report (const juce::String& extra) const
        {
            juce::String s;
            s << "Modular DAW performance report\n" << juce::Time::getCurrentTime().toString (true, true) << "\n"
              << "Measuring since " << since.toString (true, true) << "\n\n";
            s << "Computer: " << juce::SystemStats::getOperatingSystemName() << ", " << juce::SystemStats::getCpuModel()
              << ", " << juce::SystemStats::getNumPhysicalCpus() << " cores (" << juce::SystemStats::getNumCpus() << " threads), "
              << juce::SystemStats::getMemorySizeInMegabytes() << " MB memory\n" << extra << "\n";
            s << "Interface response (the message thread)\n";
            s << "  " << uiWait.line ("waits", "");
            s << "  felt as lag (over 50 ms): " << (juce::int64) lag50.load() << ", freezes over 200 ms: " << (juce::int64) freeze200.load()
              << ", over 1 s: " << (juce::int64) freeze1000.load() << ", longest " << juce::String (worstStall.load(), 0) << " ms\n\n";
            s << "Audio (the interface's thread)\n  " << block.line ("whole blocks, every desk", "over 80% of the block's time") << "\n";
            for (int k = 0; k < kSlots; ++k)
            {
                const auto& d = desks[(size_t) k];
                if (! d.used.load()) continue;
                s << (k == 0 ? juce::String ("Main desk") : "Desk " + juce::String (k + 1)) << (d.name.isNotEmpty() ? " (" + d.name + ")" : juce::String()) << "\n";
                s << "  " << d.timer.line ("timer ticks", "over 10 ms");
                s << "  " << d.gap.line ("time between ticks (33 ms when all is well)", "over 100 ms");
                s << "  " << d.audio.line ("audio blocks", "over 80% of the block's time");
            }
            s << "\nLast events (seconds before this report, desk, what)\n";
            const double now = juce::Time::getMillisecondCounterHiRes();
            const std::lock_guard<std::mutex> g (lock);
            for (auto& e : events)
                s << juce::String ((now - e.at) / 1000.0, 2).paddedLeft (' ', 9) << "  " << (e.slot == 0 ? juce::String ("main  ") : "desk " + juce::String (e.slot + 1))
                  << "  " << e.what << "\n";
            return s;
        }

        // on the message thread, from a timer: time spent in a block of code, for one desk
        struct Timed
        {
            Timed (Stat& st, double limit) : s (st), lim (limit), t0 (juce::Time::getHighResolutionTicks()) {}
            ~Timed() { s.add (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1000.0, lim); }
            Stat& s; double lim; juce::int64 t0;
        };

    private:
        struct Event { double at; int slot; juce::String what; };
        mutable std::mutex lock;
        std::deque<Event> events;
        std::atomic<bool> waiting { false };
        std::atomic<double> sentAt { 0 };
        std::atomic<bool> wroteFrozen { false };

        Monitor() : juce::Thread ("Performance watch") { startThread (juce::Thread::Priority::low); }
        ~Monitor() override { stopThread (500); }

        void run() override
        {
            while (! threadShouldExit())
            {
                wait (20);
                const double now = juce::Time::getMillisecondCounterHiRes();
                if (waiting.load())
                {   // still not answered: note how long it has been stuck so far (shows a freeze even if it never ends)
                    const double stuck = now - sentAt.load();
                    for (double m = worstStall.load(); stuck > m && ! worstStall.compare_exchange_weak (m, stuck);) {}
                    if (stuck > 3000.0 && ! wroteFrozen && frozenFolder != juce::File())
                    {
                        wroteFrozen = true;
                        const auto f = frozenFolder.getChildFile ("Frozen " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + ".txt");
                        f.getParentDirectory().createDirectory();
                        f.replaceWithText (report ("The screen had been frozen for " + juce::String (stuck / 1000.0, 1)
                                                   + " s when this was written. The last events below show what came just before.\n"));
                    }
                    continue;
                }
                if (juce::MessageManager::getInstanceWithoutCreating() == nullptr) continue;
                waiting = true;
                sentAt = now;
                juce::MessageManager::callAsync ([this, now]
                {
                    const double ms = juce::Time::getMillisecondCounterHiRes() - now;
                    uiWait.add (ms, 50.0);
                    if (ms > 50) lag50.fetch_add (1);
                    if (ms > 200) freeze200.fetch_add (1);
                    if (ms > 1000) freeze1000.fetch_add (1);
                    for (double m = worstStall.load(); ms > m && ! worstStall.compare_exchange_weak (m, ms);) {}
                    waiting = false;
                    wroteFrozen = false;
                });
            }
        }
    };

    inline Monitor& monitor() { return Monitor::get(); }
}
