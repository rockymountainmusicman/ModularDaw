// Headless check of the tape machine: record, stop, play back, punch in over part of a take.
#include <JuceHeader.h>
#include "app/TapeDeck.h"
#include <cmath>
#include <cstdio>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf ("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    TapeDeck deck;
    deck.transport.sampleRate = 48000.0;
    TapeTrack a (deck.transport), b (deck.transport);
    deck.setTracks ({ { &a, "Test A" }, { &b, "Test B" } });

    constexpr int N = 256;
    float il[N], ir[N], ol[N], orr[N];
    mdaw::StereoBuf in { il, ir }, out { ol, orr };
    auto input = [&] (int64_t pos, float v) { for (int i = 0; i < N; ++i) il[i] = ir[i] = v * (float) std::sin (0.01 * (double) (pos + i)); };
    auto block = [&] (TapeTrack& t) { t.process (&in, &out, N); };

    // record 100 blocks on A only
    a.armed = true;
    CHECK (deck.record());
    for (int k = 0; k < 100; ++k) { input (deck.transport.position, 1.0f); block (a); block (b); deck.transport.advance (N); }
    deck.stop();
    a.armed = false;
    CHECK (a.hasTakes());
    CHECK (! b.hasTakes());
    CHECK (a.takes->takes[0]->length == 100 * N);

    // punch in on A from block 40 to 60 at half level
    deck.returnToZero();
    deck.play();
    for (int k = 0; k < 40; ++k) { a.collect(); block (a); deck.transport.advance (N); }
    a.armed = true;
    CHECK (deck.record());
    for (int k = 0; k < 20; ++k) { input (deck.transport.position, 0.5f); block (a); deck.transport.advance (N); }
    deck.stop();
    a.armed = false;
    CHECK (a.takes->takes.size() == 2);
    CHECK (a.takes->takes[1]->start == 40 * N);

    // play back from zero and compare
    deck.returnToZero();
    for (int i = 0; i < 20; ++i) { deck.collect(); juce::Thread::sleep (20); }   // let the readers fill
    block (a);                                                                     // pick up the new take list
    deck.transport.position = 0;
    deck.play();
    double errFull = 0, errPunch = 0, errAfter = 0, errB = 0;
    for (int k = 0; k < 110; ++k)
    {
        const int64_t pos = deck.transport.position;
        input (pos, 9.0f);   // live input must not be heard on a playing track
        block (b);
        for (int i = 0; i < N; ++i) errB = std::max (errB, std::abs ((double) ol[i] - il[i]));   // B has nothing: passes input
        block (a);
        for (int i = 0; i < N; ++i)
        {
            const int64_t p = pos + i;
            const double want = p >= 100 * N ? 0.0 : (p >= 40 * N && p < 60 * N ? 0.5 : 1.0) * std::sin (0.01 * (double) p);
            const double e = std::abs ((double) ol[i] - want);
            if (p < 40 * N) errFull = std::max (errFull, e);
            else if (p < 60 * N) errPunch = std::max (errPunch, e);
            else errAfter = std::max (errAfter, e);
            CHECK (orr[i] == ol[i]);
            if (orr[i] != ol[i]) break;
        }
        deck.transport.advance (N);
    }
    deck.stop();
    std::printf ("max error: before punch %g, punch %g, after %g, empty track %g\n", errFull, errPunch, errAfter, errB);
    CHECK (errFull < 1e-6);
    CHECK (errPunch < 1e-6);
    CHECK (errAfter < 1e-6);
    CHECK (errB == 0.0);
    deck.reelFolder().getParentDirectory().deleteRecursively();
    std::printf (fails ? "TapeTest FAILED (%d)\n" : "TapeTest passed\n", fails);
    return fails ? 1 : 0;
}
