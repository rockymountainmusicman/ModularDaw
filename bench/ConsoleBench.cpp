// Modular DAW bench: how much of real time a full console takes on this computer.
#include "BenchCore.h"
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace bench;

int main (int argc, char** argv)
{
    const double seconds = argc > 1 ? std::atof (argv[1]) : 10.0;
    const int many = argc > 2 ? std::atoi (argv[2]) : Engine::suggestedThreads();

    std::printf ("Modular DAW bench: 48 channels x 4 sections, 16 buses x 3, mix x 2\n");
    std::printf ("96 kHz, 128-sample blocks (1.33 ms each), %.0f seconds of audio per run\n\n", seconds);
    std::fflush (stdout);
    const auto one = runBench (1, seconds);
    std::printf ("1 core:   average %5.1f%% of real time, worst block %5.1f%%\n", one.avg, one.worst);
    std::fflush (stdout);
    if (many > 1)
    {
        const auto m = runBench (many, seconds);
        std::printf ("%d cores:  average %5.1f%% of real time, worst block %5.1f%%\n", many, m.avg, m.worst);
    }
    std::printf ("\nUnder 100%% worst block = no dropouts at this setting. This PC has %u logical cores.\n", std::thread::hardware_concurrency());

    // double-clicked: keep the window open so the result can be read (on a build server stdin is empty, so this returns at once)
    if (argc < 2)
    {
        std::printf ("\nPress Enter to close.");
        std::fflush (stdout);
        std::getchar();
    }
    return 0;
}
