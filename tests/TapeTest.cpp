// Headless check of the tape machine: record, stop, play back, punch in over part of a take.
#include <JuceHeader.h>
#include "app/TapeDeck.h"
#include <cmath>
#include <cstdio>

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf ("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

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
        for (int i = 0; i < N; ++i) errB = std::max (errB, std::abs ((double) ol[i]));   // B has nothing and isn't armed: silent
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
    // editing on track B: record 10240 samples of DC, then split, move, fade, trim and mute
    {
        deck.returnToZero();
        b.armed = true;
        CHECK (deck.record());
        for (int k = 0; k < 40; ++k) { for (int i = 0; i < N; ++i) il[i] = ir[i] = 0.5f; block (b); deck.transport.advance (N); }
        deck.stop();
        b.armed = false;
        CHECK (b.takes->takes.size() == 1);
        auto* t0 = b.takes->takes[0].get();
        deck.split (b, t0, 5120);
        CHECK (b.takes->takes.size() == 2);
        deck.move (b, b.takes->takes[1].get(), 20000, b);
        deck.setFades (b, b.takes->takes[0].get(), 1000, 0);
        deck.trim (b, b.takes->takes[0].get(), 0, 4000);
        CHECK (b.takes->takes[0]->length == 4000 && b.takes->takes[0]->fadeIn == 1000);
        CHECK (b.takes->takes[1]->start == 20000 && b.takes->takes[1]->offset == 5120);

        auto playTrackB = [&] (std::vector<float>& outv, int blocks)
        {
            for (int i = 0; i < 20; ++i) { deck.collect(); block (b); juce::Thread::sleep (15); }   // hand the edits over
            deck.transport.position = 0;
            deck.play();
            outv.clear();
            for (int k = 0; k < blocks; ++k) { for (int i = 0; i < N; ++i) il[i] = ir[i] = 7.0f; block (b); outv.insert (outv.end(), ol, ol + N); deck.transport.advance (N); }
            deck.stop();
            deck.returnToZero();
        };
        std::vector<float> o;
        playTrackB (o, 110);
        // reading ahead takes a moment after a jump, so sample points are checked after the readers have filled
        const float fadeHalf = 0.5f * std::sin (1.5707963f * 0.5f);
        std::printf ("edits: fade mid %.4f (want %.4f), 3000 %.3f, 4500 %.3f, 12000 %.3f, 20100 %.3f, 25200 %.3f\n",
                     o[500], fadeHalf, o[3000], o[4500], o[12000], o[20100], o[25200]);
        CHECK (std::abs (o[500] - fadeHalf) < 1e-3f, "fade-in should be half way at 500 samples");
        CHECK (std::abs (o[3000] - 0.5f) < 1e-5f, "left half plays");
        CHECK (o[4500] == 0.0f, "trimmed end is silent");
        CHECK (o[12000] == 0.0f, "the gap left by the move is silent");
        CHECK (std::abs (o[20300] - 0.5f) < 1e-5f, "moved half plays at its new place");
        // it starts inside the recording with no fade, so it gets 3 ms (144 samples) of declick, and so does the
        // trimmed end of the left half; no jump at either edge
        CHECK (std::abs (o[20072] - 0.25f) < 1e-3f, "declick half way at the moved half's start");
        CHECK (std::abs (o[4000 - 72] - 0.25f) < 1e-3f, "declick half way at the trimmed end");
        CHECK (o[20000] < 0.01f && o[3999] < 0.01f, "no jump at the edges");
        CHECK (o[25200] == 0.0f, "nothing after the moved half");

        deck.toggleMute (*b.takes->takes[1]);
        playTrackB (o, 110);
        CHECK (o[20300] == 0.0f, "muted take is silent");
        // a split where both pieces stay put carries straight on: no declick dip at the join
        deck.split (b, b.takes->takes[0].get(), 2000);
        playTrackB (o, 110);
        float dip = 1.0f;
        for (int i = 1900; i < 2100; ++i) dip = std::min (dip, o[(size_t) i]);
        CHECK (std::abs (dip - 0.5f) < 1e-5f, "no dip at a split");
    }

    deck.reelFolder().getParentDirectory().deleteRecursively();
    std::printf (fails ? "TapeTest FAILED (%d)\n" : "TapeTest passed\n", fails);

    // ---- auto punch: set points, the old part plays up to them, the punch waits for approval, smart crossfades ----
    {
        TapeDeck pd;
        pd.transport.sampleRate = 48000.0;
        TapeTrack p (pd.transport), q (pd.transport);
        pd.setTracks ({ { &p, "Punch P" }, { &q, "Punch Q" } });
        auto sine = [&] (int64_t pos, float v) { for (int i = 0; i < N; ++i) il[i] = ir[i] = v * (float) std::sin (0.01 * (double) (pos + i)); };
        auto settle = [&] (TapeTrack& t) { pd.setReadTimeouts (2000); for (int i = 0; i < 5; ++i) { pd.collect(); juce::Thread::sleep (10); } t.process (&in, &out, N); };

        // the old part: 300 blocks of a sine at full level
        p.armed = true;
        CHECK (pd.record());
        for (int k = 0; k < 300; ++k) { sine (pd.transport.position, 1.0f); p.process (&in, &out, N); pd.transport.advance (N); }
        pd.stop();
        p.armed = false;
        CHECK (! pd.punchWaiting());

        pd.transport.punchIn = 100 * N; pd.transport.punchOut = 200 * N; pd.transport.punchOn = true;
        auto pass = [&] (TapeTrack& t, int64_t from, int64_t to, std::function<void (int64_t)> feed, double* errBefore = nullptr, double* errInside = nullptr)
        {
            settle (t);
            pd.transport.position = from;
            t.armed = true;
            CHECK (pd.record());
            while (pd.transport.position.load() < to)
            {
                const int64_t pos = pd.transport.position.load();
                feed (pos);
                std::vector<float> fed (il, il + N);
                t.process (&in, &out, N);
                for (int i = 0; i < N; ++i)
                {
                    const int64_t at = pos + i;
                    const double old = std::sin (0.01 * (double) at);
                    if (errBefore != nullptr && at < 100 * N - 2000) *errBefore = std::max (*errBefore, std::abs ((double) ol[i] - old));
                    if (errInside != nullptr && at >= 100 * N && at < 200 * N) *errInside = std::max (*errInside, std::abs ((double) ol[i] - fed[(size_t) i]));
                }
                pd.transport.advance (N);
            }
            pd.stop();
            t.armed = false;   // an armed track plays its input, not the tape
        };
        auto playAt = [&] (TapeTrack& t, int64_t at)
        {
            settle (t);
            pd.transport.position = at;
            pd.play();
            t.process (&in, &out, N);
            pd.transport.state = Transport::stopped;
            double e = 0, ref = 0;   // the level, as a fraction of the full-level sine over the same block
            for (int i = 0; i < N; ++i) { e = std::max (e, (double) std::abs (ol[i])); ref = std::max (ref, std::abs (std::sin (0.01 * (double) (at + i)))); }
            return e / ref;
        };

        // a pass from 50 blocks before the punch: the old part is heard before it, the input inside it
        double before = 0, inside = 0;
        pass (p, 50 * N, 250 * N, [&] (int64_t pos) { sine (pos, 0.5f); }, &before, &inside);
        CHECK (before < 1e-3);          // pre-roll: the old part plays on the armed track
        CHECK (inside < 1e-6);          // inside the punch: you hear the input
        CHECK (pd.punchWaiting());
        CHECK (p.takes->takes.size() == 2);
        const auto* pt = p.takes->takes.back().get();
        CHECK (std::abs (pt->start - 100 * N) < 48 * 30);   // within 15 ms and half a fade of the point
        CHECK (std::abs (pt->end() - 200 * N) < 48 * 30);
        CHECK (pd.lastIn.curve == 1 && pd.lastIn.length < 48 * 15 && ! pd.lastIn.intoSilence);   // alike: short linear
        CHECK (pd.lastIn.match > 0.9f);
        CHECK (std::abs (playAt (p, 150 * N) - 0.5) < 0.02);   // the punch plays
        CHECK (std::abs (playAt (p, 60 * N) - 1.0) < 0.02);    // the old part before it
        CHECK (std::abs (playAt (p, 240 * N) - 1.0) < 0.02);   // and after it
        // the crossfade: no jump anywhere across the punch-in edge
        double worstEdge = 0;
        {
            settle (p);
            pd.transport.position = 90 * N; pd.play();
            float last = 0; double worst = 0; bool first = true;
            for (int k = 0; k < 20; ++k) { p.process (&in, &out, N); for (int i = 0; i < N; ++i) { if (! first) worst = std::max (worst, (double) std::abs (ol[i] - last)); first = false; last = ol[i]; } pd.transport.advance (N); }
            pd.transport.state = Transport::stopped;
            CHECK (worst < 0.02); worstEdge = worst;   // a 0.01 rad/sample sine moves at most 0.01 per sample
        }

        // compare: the old part plays where the punch is; then back to the punch
        pd.comparePunch (true);
        CHECK (std::abs (playAt (p, 150 * N) - 1.0) < 0.02);
        pd.comparePunch (false);
        CHECK (std::abs (playAt (p, 150 * N) - 0.5) < 0.02);

        // discard: the track is as it was
        pd.discardPunch();
        CHECK (! pd.punchWaiting() && p.takes->takes.size() == 1);
        CHECK (std::abs (playAt (p, 150 * N) - 1.0) < 0.02);

        // unlike material (noise): a longer equal-power fade; then keep it
        juce::Random rnd (3);
        pass (p, 80 * N, 230 * N, [&] (int64_t) { for (int i = 0; i < N; ++i) il[i] = ir[i] = 0.5f * (rnd.nextFloat() * 2 - 1); });
        CHECK (pd.punchWaiting() && pd.lastIn.curve == 0 && pd.lastIn.length > 48 * 20);
        pd.keepPunch();
        CHECK (! pd.punchWaiting() && p.takes->takes.size() == 2);

        // a retake while one waits replaces it; stopping inside the range ends the punch there
        pass (p, 80 * N, 230 * N, [&] (int64_t pos) { sine (pos, 0.25f); });
        CHECK (p.takes->takes.size() == 3);
        pass (p, 80 * N, 150 * N, [&] (int64_t pos) { sine (pos, 0.25f); });
        CHECK (p.takes->takes.size() == 3);   // the waiting one went
        CHECK (std::abs (p.takes->takes.back()->end() - 150 * N) < N + 48 * 10);

        // into silence (Q has nothing on it): only a short guard fade
        pass (q, 80 * N, 230 * N, [&] (int64_t pos) { sine (pos, 0.5f); });
        CHECK (pd.lastIn.intoSilence && pd.lastIn.length < 48 * 3);
        CHECK (q.takes->takes.size() == 1);

        // undo takes the punch away and it stops waiting
        pd.endEdit();
        CHECK (pd.undo());
        pd.prunePunch();
        CHECK (! pd.punchWaiting() && ! q.hasTakes());
        std::printf ("punch: in edge %lld samples, %s, match %.2f\n", (long long) pd.lastIn.length, pd.lastIn.curve == 1 ? "linear" : "equal power", pd.lastIn.match);
    }

    return fails ? 1 : 0;
}
