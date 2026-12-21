#pragma once

// System Check, the measuring part: what the computer is, how much of the console it can run, whether something
// pauses programs now and then (the clicks-and-pops kind of trouble), and how fast the disk records.
// Nothing here changes the computer.
#include <juce_core/juce_core.h>
#include "../../bench/BenchCore.h"
#include <atomic>
#include <chrono>
#include <thread>

namespace check
{
    struct Results
    {
        // the computer
        juce::String os, cpu;
        int logical = 0, physical = 0, mhz = 0, ramMb = 0;
        bool is64 = true;
        juce::String driveName;
        juce::int64 driveFreeMb = 0;

        // the console test: the built-in console's channels (preamp, EQ, compressor, fader) at 48 kHz, 256 samples
        double loadPct = 0;          // 48 channels with all cores, average share of real time
        double worstPct = 0;         // the slowest block
        int channels48k = 0;         // how many such channels fit at about 70% load
        int channels96k = 0;         // the same at 96 kHz, 128 samples

        // timing: the longest pause a busy program saw, and how often it was paused for over half a millisecond
        double maxStallMs = 0;
        int stallsOverHalfMs = 0, stallsOver2Ms = 0;

        // the disk the sessions go on
        double writeMBs = 0;
        int recordTracks = 0;        // 96 kHz, 24-bit mono tracks it can record at once, with room to spare

        juce::StringArray asioDrivers;
        bool onBattery = false, hasBattery = false;
        juce::String documents;      // where sessions go by default
    };

    // a busy thread at high priority that notes every gap in its own running: on a computer fit for audio the gaps
    // stay well under a millisecond
    struct StallProbe final : juce::Thread
    {
        double seconds;
        double maxGap = 0; int over05 = 0, over2 = 0;
        explicit StallProbe (double s) : juce::Thread ("stall probe"), seconds (s) {}
        void run() override
        {
            using clk = std::chrono::steady_clock;
            const auto end = clk::now() + std::chrono::duration<double> (seconds);
            auto last = clk::now();
            while (! threadShouldExit())
            {
                const auto now = clk::now();
                const double gap = std::chrono::duration<double, std::milli> (now - last).count();
                last = now;
                if (gap > 0.5) ++over05;
                if (gap > 2.0) ++over2;
                maxGap = std::max (maxGap, gap);
                if (now >= end) break;
            }
        }
    };

    inline double diskWriteSpeed (const juce::File& folder, int megabytes)
    {
        const auto f = folder.getNonexistentChildFile ("mdaw-disk-test", ".tmp");
        std::vector<char> block ((size_t) 1 << 20);
        for (size_t i = 0; i < block.size(); ++i) block[i] = (char) (i * 7);
        double seconds = 0;
        {
            juce::FileOutputStream out (f);
            if (! out.openedOk()) return 0;
            const auto s = std::chrono::steady_clock::now();
            for (int m = 0; m < megabytes; ++m) if (! out.write (block.data(), block.size())) break;
            out.flush();
            seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - s).count();
        }
        f.deleteFile();
        return seconds > 0 ? megabytes / seconds : 0;
    }

    // progress: a line of text and how far along (0..1); called from the measuring thread
    inline Results measure (std::function<void (const juce::String&, double)> progress, bool quick)
    {
        Results r;
        using S = juce::SystemStats;
        r.os = S::getOperatingSystemName();
        r.cpu = S::getCpuModel().trim();
        if (r.cpu.isEmpty()) r.cpu = S::getCpuVendor();
        r.logical = S::getNumCpus(); r.physical = S::getNumPhysicalCpus(); r.mhz = S::getCpuSpeedInMegahertz();
        r.ramMb = S::getMemorySizeInMegabytes();
        r.is64 = S::isOperatingSystem64Bit();
        const auto docs = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        r.documents = docs.getFullPathName();
        r.driveName = docs.getFullPathName().upToFirstOccurrenceOf (juce::File::getSeparatorString(), true, false);
        r.driveFreeMb = docs.getBytesFreeOnVolume() / (1024 * 1024);

        progress ("Running the console on this computer", 0.05);
        const int threads = std::max (1, mdaw::Engine::suggestedThreads());
        const auto a = bench::runBench (threads, quick ? 1.0 : 4.0, 48000, 256, 48, 16);
        r.loadPct = a.avg; r.worstPct = a.worst;
        r.channels48k = (int) juce::jlimit (0.0, 2000.0, 48.0 * 70.0 / std::max (0.1, a.avg));
        progress ("Running the console at 96 kHz", 0.35);
        const auto b = bench::runBench (threads, quick ? 1.0 : 3.0, 96000, 128, 48, 16);
        r.channels96k = (int) juce::jlimit (0.0, 2000.0, 48.0 * 70.0 / std::max (0.1, b.avg));

        progress ("Watching for pauses (the cause of clicks and dropouts)", 0.6);
        {
            StallProbe p (quick ? 2.0 : 8.0);
            p.startThread (juce::Thread::Priority::highest);
            while (p.isThreadRunning()) juce::Thread::sleep (50);
            r.maxStallMs = p.maxGap; r.stallsOverHalfMs = p.over05; r.stallsOver2Ms = p.over2;
        }

        progress ("Testing how fast the disk records", 0.85);
        r.writeMBs = diskWriteSpeed (juce::File::getSpecialLocation (juce::File::tempDirectory), quick ? 64 : 512);
        r.recordTracks = (int) (r.writeMBs * 1024.0 / 288.0 / 4.0);   // 288 KB/s a track, a quarter of the speed used

        progress ("Done", 1.0);
        return r;
    }

    // the ASIO buffer to start with, from the pauses seen and the load
    inline int suggestedBuffer (const Results& r)
    {
        if (r.maxStallMs > 6.0) return 1024;
        if (r.maxStallMs > 3.0 || r.loadPct > 60) return 512;
        if (r.maxStallMs > 1.2 || r.loadPct > 35) return 256;
        return 128;
    }
}
