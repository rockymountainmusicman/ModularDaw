// The graph engine: run order, summing, delay compensation, bypass, loops, hot swap, the patchbay and feedback.
#include "TestNodes.h"
#include "engine/Patchbay.h"
#include "engine/Feedback.h"
#include <cmath>

static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { ++failures; std::printf ("FAIL: "); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

using namespace mdaw;
using namespace mdawtest;

static std::vector<float> impulse (size_t len, size_t at = 0) { std::vector<float> v (len, 0.0f); v[at] = 1.0f; return v; }
static std::vector<float> sine (size_t len, double w) { std::vector<float> v (len); for (size_t i = 0; i < len; ++i) v[i] = (float) std::sin (w * (double) i); return v; }
static int peakAt (const std::vector<float>& v) { int k = 0; for (size_t i = 0; i < v.size(); ++i) if (std::abs (v[i]) > std::abs (v[(size_t) k])) k = (int) i; return k; }
static float maxDiff (const std::vector<float>& a, const std::vector<float>& b, float g = 1.0f, size_t from = 0)
{
    float e = 0; for (size_t i = from; i < a.size(); ++i) e = std::max (e, std::abs (a[i] - g * b[i])); return e;
}

int main()
{
    // an empty plan is silent; a cable from input 1 to output 1 is a wire (mono in on both sides)
    {
        Engine e (2, 1); e.prepare (48000, 64); e.commit();
        Runner r (e); std::vector<float> L, R; auto x = sine (1000, 0.03);
        r.run ({ x, x }, L, R);
        CHECK (maxDiff (L, x, 0.0f) == 0.0f, "nothing patched should be silent");
        e.graph().connect ({ { e.inputNode(), 0 }, { e.outputNode(), 0 } }); e.commit();
        r.run ({ x, x }, L, R);
        CHECK (maxDiff (L, x) < 1e-7f && maxDiff (R, x) < 1e-7f, "input to output should be a wire");
        std::printf ("wire: in 1 to out 1 passes unchanged on both sides\n");
    }

    // two cables into one input are summed; cable gain applies
    {
        Engine e (2, 1); e.prepare (48000, 64);
        e.graph().connect ({ { e.inputNode(), 0 }, { e.outputNode(), 0 } });
        e.graph().connect ({ { e.inputNode(), 1 }, { e.outputNode(), 0 }, 0.5f });
        e.commit();
        Runner r (e); std::vector<float> L, R; auto a = sine (1000, 0.03), b = sine (1000, 0.11);
        r.run ({ a, b }, L, R);
        std::vector<float> want (1000); for (size_t i = 0; i < 1000; ++i) want[i] = a[i] + 0.5f * b[i];
        CHECK (maxDiff (L, want) < 1e-6f, "summing (%g)", maxDiff (L, want));
    }

    // delay compensation: a 37-sample plugin on one path, a dry path beside it: both arrive together; latency 37
    {
        Engine e (1, 1); e.prepare (48000, 64);
        auto& g = e.graph();
        const int lat = e.add (std::make_shared<Latent> (37), "plugin");
        g.connect ({ { e.inputNode(), 0 }, { lat, 0 } });
        g.connect ({ { lat, 0 }, { e.outputNode(), 0 } });
        g.connect ({ { e.inputNode(), 0 }, { e.outputNode(), 0 } });
        e.commit();
        Runner r (e); std::vector<float> L, R;
        r.run ({ impulse (400, 5) }, L, R);
        std::printf ("delay compensation: wet + dry peak at %d (expect %d), height %.2f, latency %d\n", peakAt (L), 5 + 37, L[(size_t) peakAt (L)], e.latency());
        CHECK (peakAt (L) == 42 && std::abs (L[42] - 2.0f) < 1e-6f, "paths not lined up");
        CHECK (e.latency() == 37, "latency should be 37 (%d)", e.latency());

        // bypass the plugin: same place, same latency
        g.get (lat)->bypassed = true;
        r.run ({ impulse (400, 5) }, L, R);
        CHECK (peakAt (L) == 42 && std::abs (L[42] - 2.0f) < 1e-6f, "bypass changed the timing");
        std::printf ("bypass keeps the latency: peak still at %d\n", peakAt (L));
    }

    // series latencies add up; a parallel path is lined up with the whole series (A 10 > B 20, dry path)
    {
        Engine e (1, 1); e.prepare (48000, 64);
        auto& g = e.graph();
        const int a = e.add (std::make_shared<Latent> (10), "A"), b = e.add (std::make_shared<Latent> (20), "B");
        g.connect ({ { e.inputNode(), 0 }, { a, 0 } });
        g.connect ({ { a, 0 }, { b, 0 } });
        g.connect ({ { b, 0 }, { e.outputNode(), 0 } });
        g.connect ({ { a, 0 }, { e.outputNode(), 0 } });      // a tap after A
        g.connect ({ { e.inputNode(), 0 }, { e.outputNode(), 0 } });
        e.commit();
        Runner r (e); std::vector<float> L, R;
        r.run ({ impulse (400) }, L, R);
        CHECK (peakAt (L) == 30 && std::abs (L[30] - 3.0f) < 1e-6f, "series + taps not lined up (peak %d)", peakAt (L));
        CHECK (e.latency() == 30, "latency %d", e.latency());
    }

    // loops are refused
    {
        Engine e (1, 1);
        auto& g = e.graph();
        const int a = e.add (std::make_shared<Gain> (1.0f), "A"), b = e.add (std::make_shared<Gain> (1.0f), "B");
        CHECK (g.connect ({ { a, 0 }, { b, 0 } }), "A to B");
        CHECK (! g.connect ({ { b, 0 }, { a, 0 } }), "B to A closes a loop and must be refused");
        CHECK (! g.connect ({ { a, 0 }, { a, 0 } }), "A to itself must be refused");
        CHECK (! g.connect ({ { a, 3 }, { b, 0 } }), "a port that does not exist must be refused");
        CHECK (! g.setPatchCables ({ { { b, 0 }, { a, 0 } } }), "a patch set that closes a loop must be refused");
        CHECK (g.wireCables().size() == 1 && g.patchCables().empty(), "a refused cable must change nothing");
    }

    // blocks larger than the engine's block are split
    {
        Engine e (1, 1); e.prepare (48000, 4096);
        e.graph().connect ({ { e.inputNode(), 0 }, { e.outputNode(), 0 } }); e.commit();
        Runner r (e, 3000); std::vector<float> L, R; auto x = sine (9000, 0.01);
        r.run ({ x }, L, R);
        CHECK (maxDiff (L, x) < 1e-7f, "a 3000-sample device block");
    }

    // hot swap: plans change while audio runs; removed nodes are freed by collectGarbage, not on the audio thread
    {
        Counted::alive = 0;
        {
            Engine e (1, 1); e.prepare (48000, 64);
            auto& g = e.graph();
            const int c = e.add (std::make_shared<Counted>(), "c");
            g.connect ({ { e.inputNode(), 0 }, { c, 0 } }); g.connect ({ { c, 0 }, { e.outputNode(), 0 } });
            e.commit();
            Runner r (e); std::vector<float> L, R; auto x = sine (256, 0.05);
            r.run ({ x }, L, R);
            g.remove (c); e.commit();
            CHECK (Counted::alive == 1, "the node must live while the audio thread may still use it");
            r.run ({ x }, L, R);   // the audio thread picks the new plan up and hands the old one back
            CHECK (maxDiff (L, x, 0.0f) == 0.0f, "removed node: silence");
            e.collectGarbage();
            CHECK (Counted::alive == 0, "the removed node should be freed by collectGarbage (%d alive)", Counted::alive);
            for (int i = 0; i < 200; ++i) { g.connect ({ { e.inputNode(), 0 }, { e.outputNode(), 0 } }); e.commit(); r.run ({ x }, L, R); g.disconnect ({ e.inputNode(), 0 }, { e.outputNode(), 0 }); e.commit(); }
            e.collectGarbage();
        }
        CHECK (Counted::alive == 0, "leak");
        std::printf ("hot swap: 400 plan changes while running, removed nodes freed off the audio thread\n");
    }

    // patchbay: normalled, half-normal, open, mults
    {
        Engine e (2, 2); e.prepare (48000, 64);
        auto& g = e.graph();
        Patchbay bay (g);
        const int chan = e.add (std::make_shared<Gain> (1.0f), "channel");
        const int bus = e.add (std::make_shared<Gain> (1.0f), "bus");
        const int fx = e.add (std::make_shared<Gain> (-1.0f), "outboard");
        g.connect ({ { e.inputNode(), 0 }, { chan, 0 } });
        g.connect ({ { bus, 0 }, { e.outputNode(), 0 } });
        g.connect ({ { fx, 0 }, { e.outputNode(), 1 } });
        const int p0 = bay.addPair ({ "Channel 1 out > Bus in", { chan, 0 }, { bus, 0 }, Normal::normalled });
        const int p1 = bay.addPair ({ "Outboard in", { -1, 0 }, { fx, 0 }, Normal::open });
        bay.apply(); e.commit();

        Runner r (e); std::vector<float> L, R; auto x = sine (512, 0.07);
        auto outs = [&] (float& toBus, float& toFx)
        {
            std::vector<std::vector<float>> o (4, std::vector<float> (512));
            for (size_t s = 0; s < 512; s += 64)
            {
                const float* ip[2] = { x.data() + s, x.data() + s };
                float* op[4] = { o[0].data() + s, o[1].data() + s, o[2].data() + s, o[3].data() + s };
                e.process (ip, 2, op, 4, 64);
            }
            toBus = 1.0f - maxDiff (o[0], x);      // 1 = the bus hears the channel
            toFx = 1.0f - maxDiff (o[2], x, -1.0f); // 1 = the outboard hears the channel
        };
        float b, f;
        outs (b, f);
        CHECK (b > 0.999f && f < 0.5f, "normalled: channel reaches the bus, outboard silent (%g %g)", b, f);

        // patch the top jack to the outboard: a normalled pair breaks
        CHECK (bay.patch ({ { Jack::top, p0 }, { Jack::bottom, p1 } }), "patch channel out to outboard");
        e.commit(); outs (b, f);
        CHECK (b < 0.5f && f > 0.999f, "normalled pair should break when the top jack is patched (%g %g)", b, f);

        // half-normal: the top jack takes a copy, the bus keeps it
        bay.setNormal (p0, Normal::halfNormal); e.commit(); outs (b, f);
        CHECK (b > 0.999f && f > 0.999f, "half-normal: both the bus and the outboard hear it (%g %g)", b, f);
        std::printf ("patchbay: normalled breaks on patching, half-normal takes a copy\n");

        // patching into the bottom jack breaks a half-normal
        bay.clearJack ({ Jack::top, p0 });
        const int p2 = bay.addPair ({ "Input 2", { e.inputNode(), 1 }, { -1, 0 }, Normal::open });
        CHECK (bay.patch ({ { Jack::top, p2 }, { Jack::bottom, p0 } }), "patch input 2 into the bus");
        e.commit(); outs (b, f);
        CHECK (b > 0.999f, "the bus hears input 2 (same signal here)");
        CHECK (! bay.normalActive (p0), "bottom patched: half-normal broken");

        // a mult: one source into the mult, the mult into the outboard and the bus
        bay.clearJack ({ Jack::bottom, p0 });
        const int m = bay.addMult (std::make_shared<MultNode>());
        CHECK (bay.patch ({ { Jack::top, p0 }, { Jack::mult, m } }), "channel into mult");
        CHECK (bay.patch ({ { Jack::mult, m }, { Jack::bottom, p1 } }), "mult to outboard");
        CHECK (! bay.patch ({ { Jack::bottom, p1 }, { Jack::mult, m } }), "a cord from a bottom jack must be refused");
        e.commit(); outs (b, f);
        CHECK (b > 0.999f && f > 0.999f, "mult: half-normal bus and outboard both hear the channel (%g %g)", b, f);

        // a cord that closes a loop is refused and changes nothing
        const int p3 = bay.addPair ({ "Bus out > Channel in", { bus, 0 }, { chan, 0 }, Normal::open });
        CHECK (! bay.patch ({ { Jack::top, p3 }, { Jack::bottom, p3 } }), "bus back into the channel closes a loop");
        e.commit(); outs (b, f);
        CHECK (b > 0.999f && f > 0.999f, "a refused cord must change nothing");
        std::printf ("patchbay: mults sum and split, a looping cord is refused\n");
    }

    // removing a channel: its pairs and cords go, the rest of the bay keeps working
    {
        Engine e (2, 1); e.prepare (48000, 64);
        auto& g = e.graph();
        Patchbay bay (g);
        const int mix = e.add (std::make_shared<Gain> (1.0f), "mix");
        g.connect ({ { mix, 0 }, { e.outputNode(), 0 } });
        int ch[2], inP[2], outP[2];
        for (int c = 0; c < 2; ++c)
        {
            ch[c] = e.add (std::make_shared<Gain> (c == 0 ? 1.0f : 10.0f), "ch");
            inP[c] = bay.addPair ({ "in", { e.inputNode(), c }, { ch[c], 0 }, Normal::normalled });
            outP[c] = bay.addPair ({ "out", { ch[c], 0 }, { mix, 0 }, Normal::normalled });
        }
        const int m = bay.addMult (std::make_shared<MultNode>());
        CHECK (bay.patch ({ { Jack::top, outP[1] }, { Jack::mult, m } }), "channel 2 into a mult");
        bay.apply(); e.commit();
        Runner r (e); std::vector<float> L, R; auto x = sine (512, 0.05); std::vector<float> z (512, 0.0f);
        r.run ({ x, z }, L, R);
        CHECK (maxDiff (L, x) < 1e-6f, "channel 1 to the mix");

        // take channel 2 out
        bay.removePair (inP[1]); bay.removePair (outP[1]);
        g.remove (ch[1]); bay.dropDeadCords(); e.commit();
        CHECK (bay.cords().empty(), "the removed channel's cord should go");
        CHECK (! bay.patch ({ { Jack::top, outP[1] }, { Jack::mult, m } }), "a removed pair cannot be patched");
        r.run ({ x, x }, L, R);
        CHECK (maxDiff (L, x) < 1e-6f, "after removing channel 2, channel 1 still plays alone (%g)", maxDiff (L, x));

        // add a new channel later: it gets new pair numbers and works at once
        const int c3 = e.add (std::make_shared<Gain> (2.0f), "ch3");
        bay.addPair ({ "in", { e.inputNode(), 1 }, { c3, 0 }, Normal::normalled });
        bay.addPair ({ "out", { c3, 0 }, { mix, 0 }, Normal::normalled });
        bay.apply(); e.commit();
        r.run ({ x, x }, L, R);
        CHECK (maxDiff (L, x, 3.0f) < 1e-5f, "a channel added later plays (%g)", maxDiff (L, x, 3.0f));
        std::printf ("sections: channels removed and added while running, the bay follows\n");
    }

    // a deliberate loop through a feedback pair: an echo that decays by half each block
    {
        Engine e (1, 1); e.prepare (48000, 64);
        auto& g = e.graph();
        auto fb = addFeedback (e, "echo");
        const int mix = e.add (std::make_shared<Gain> (1.0f), "mix");
        const int half = e.add (std::make_shared<Gain> (0.5f), "half");
        g.connect ({ { e.inputNode(), 0 }, { mix, 0 } });
        g.connect ({ { fb.ret, 0 }, { half, 0 } });
        g.connect ({ { half, 0 }, { mix, 0 } });
        g.connect ({ { mix, 0 }, { fb.send, 0 } });
        g.connect ({ { mix, 0 }, { e.outputNode(), 0 } });
        e.commit();
        Runner r (e); std::vector<float> L, R;
        r.run ({ impulse (64 * 5, 3) }, L, R);
        CHECK (std::abs (L[3] - 1.0f) < 1e-6f && std::abs (L[67] - 0.5f) < 1e-6f && std::abs (L[131] - 0.25f) < 1e-6f,
               "feedback echo (%g %g %g)", L[3], L[67], L[131]);
        std::printf ("feedback pair: echo 1, 0.5, 0.25 one block apart\n");
    }

    // The Workshop's lane routings, built as graphs
    {
        // series A > B > C > D (gains 2, 3, 0.5, -1): only D is heard
        Engine e (1, 1); e.prepare (48000, 64);
        auto& g = e.graph();
        int lane[4]; const float gains[4] = { 2.0f, 3.0f, 0.5f, -1.0f };
        for (int i = 0; i < 4; ++i) lane[i] = e.add (std::make_shared<Gain> (gains[i]), "lane");
        g.connect ({ { e.inputNode(), 0 }, { lane[0], 0 } });
        for (int i = 1; i < 4; ++i) g.connect ({ { lane[i - 1], 0 }, { lane[i], 0 } });
        g.connect ({ { lane[3], 0 }, { e.outputNode(), 0 } });
        e.commit();
        Runner r (e); std::vector<float> L, R; auto x = sine (1000, 0.02);
        r.run ({ x }, L, R);
        CHECK (maxDiff (L, x, -3.0f) < 1e-5f, "series A > B > C > D");
    }
    {
        // L / R captures: A hears the left input (x2) and plays left, B hears the right (inverted) and plays right
        Engine e (2, 1); e.prepare (48000, 64);
        auto& g = e.graph();
        const int a = e.add (std::make_shared<Gain> (2.0f, 0.0f), "A"), b = e.add (std::make_shared<Gain> (0.0f, -1.0f), "B");
        g.connect ({ { e.inputNode(), 0 }, { a, 0 } }); g.connect ({ { e.inputNode(), 1 }, { b, 0 } });
        g.connect ({ { a, 0 }, { e.outputNode(), 0 } }); g.connect ({ { b, 0 }, { e.outputNode(), 0 } });
        e.commit();
        Runner r (e); std::vector<float> L, R; auto x = sine (1000, 0.02), y = sine (1000, 0.13);
        r.run ({ x, y }, L, R);
        CHECK (maxDiff (L, x, 2.0f) < 1e-6f && maxDiff (R, y, -1.0f) < 1e-6f, "L / R captures are not isolated");
        std::printf ("lane routings as graphs: series and L / R captures match The Workshop\n");
    }
    {
        // wet / dry with a latent reverb in the wet path: the dry path is lined up (split A > B + C > D shape)
        Engine e (1, 1); e.prepare (48000, 64);
        auto& g = e.graph();
        const int a = e.add (std::make_shared<Gain> (1.0f), "A");
        const int b = e.add (std::make_shared<Gain> (1.0f, 0.0f), "B L64");
        const int c = e.add (std::make_shared<Latent> (100), "C (latent)");
        const int d = e.add (std::make_shared<Gain> (1.0f), "D");
        g.connect ({ { e.inputNode(), 0 }, { a, 0 } });
        g.connect ({ { a, 0 }, { b, 0 } }); g.connect ({ { a, 0 }, { c, 0 } });
        g.connect ({ { b, 0 }, { d, 0 } }); g.connect ({ { c, 0 }, { d, 0 } });
        g.connect ({ { d, 0 }, { e.outputNode(), 0 } });
        e.commit();
        Runner r (e); std::vector<float> L, R;
        r.run ({ impulse (512, 1) }, L, R);
        CHECK (peakAt (L) == 101 && std::abs (L[101] - 2.0f) < 1e-6f && std::abs (R[101] - 1.0f) < 1e-6f,
               "split A > B + C > D not lined up (peak %d, L %g, R %g)", peakAt (L), L[(size_t) peakAt (L)], R[101]);
    }

    // several threads give exactly the same result as one (32 channels with latency into 8 buses into the mix)
    {
        auto build = [] (Engine& e)
        {
            auto& g = e.graph();
            const int mix = e.add (std::make_shared<Gain> (0.25f), "mix");
            int bus[8];
            for (int b = 0; b < 8; ++b) { bus[b] = e.add (std::make_shared<Latent> (b * 3), "bus"); g.connect ({ { bus[b], 0 }, { mix, 0 } }); }
            for (int c = 0; c < 32; ++c)
            {
                const int a = e.add (std::make_shared<Gain> (0.5f + 0.01f * (float) c, 1.0f - 0.01f * (float) c), "ch");
                const int l = e.add (std::make_shared<Latent> (c % 5), "fx");
                g.connect ({ { e.inputNode(), c % 4 }, { a, 0 } }); g.connect ({ { a, 0 }, { l, 0 } });
                g.connect ({ { l, 0 }, { bus[c % 8], 0 } }); g.connect ({ { l, 0 }, { mix, 0 }, 0.1f });
            }
            g.connect ({ { mix, 0 }, { e.outputNode(), 0 } });
        };
        std::vector<std::vector<float>> ins; for (int i = 0; i < 4; ++i) ins.push_back (sine (6000, 0.01 * (i + 1)));
        std::vector<float> L1, R1, L4, R4;
        { Engine e (4, 1); e.prepare (48000, 128); build (e); e.commit(); Runner r (e, 128); r.run (ins, L1, R1); }
        { Engine e (4, 1); e.prepare (48000, 128); e.setThreads (4); build (e); e.commit(); Runner r (e, 128);
          for (int k = 0; k < 20; ++k) r.run (ins, L4, R4);   // run it many times to shake out races
          Engine e2 (4, 1); e2.prepare (48000, 128); e2.setThreads (4); build (e2); e2.commit(); Runner r2 (e2, 128); r2.run (ins, L4, R4); }
        float d = 0; for (size_t i = 0; i < L1.size(); ++i) d = std::max (d, std::max (std::abs (L1[i] - L4[i]), std::abs (R1[i] - R4[i])));
        CHECK (d == 0.0f, "4 threads should match 1 thread exactly (%g)", d);
        CHECK (maxDiff (L1, L1, 0.0f) > 0.01f, "the test graph should make sound");
        std::printf ("threads: 4 threads match 1 thread sample for sample\n");
    }

    std::printf (failures == 0 ? "All graph tests passed\n" : "%d graph test(s) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
