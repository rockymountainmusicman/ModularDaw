// Graphite E strip and bus compressor: measured responses against what the controls promise.
#include "engine/GraphiteE.h"
#include "engine/RidgeBusComp.h"
#include "engine/TubeLimiter.h"
#include "engine/Resampler.h"
#include <cstdio>
#include <vector>
#include <memory>

using namespace mdaw;
static int failures = 0;
#define CHECK(cond, ...) do { if (! (cond)) { ++failures; std::printf ("FAIL: "); std::printf (__VA_ARGS__); std::printf ("\n"); } } while (0)

constexpr double SR = 48000.0;

// runs a sine through p and returns the output level (dB, peak over the last half second) relative to amplitude 1
static double run (Processor& p, double hz, float amp, double seconds = 1.5)
{
    p.prepare (SR, 256);
    std::vector<float> il (256), ir (256), ol (256), orr (256);
    StereoBuf in { il.data(), ir.data() }, out { ol.data(), orr.data() };
    const int total = (int) (seconds * SR);
    float peak = 0;
    for (int done = 0; done < total; done += 256)
    {
        for (int i = 0; i < 256; ++i) il[(size_t) i] = ir[(size_t) i] = amp * (float) std::sin (2 * kPi * hz * (done + i) / SR);
        p.process (&in, &out, 256);
        if (done > total - (int) (0.5 * SR))
            for (int i = 0; i < 256; ++i) { peak = std::max (peak, std::abs (ol[(size_t) i])); if (! std::isfinite (ol[(size_t) i])) return 999; }
    }
    return 20 * std::log10 (std::max (peak, 1e-9f));
}

// the level (dB, relative to amplitude 1) of one harmonic at p's output
static double harmonic (Processor& p, double hz, int which, float amp)
{
    p.prepare (SR, 256);
    std::vector<float> il (256), ir (256), ol (256), orr (256);
    StereoBuf in { il.data(), ir.data() }, out { ol.data(), orr.data() };
    double c = 0, s = 0; int count = 0;
    for (int done = 0; done < 2 * (int) SR; done += 256)
    {
        for (int i = 0; i < 256; ++i) il[(size_t) i] = ir[(size_t) i] = amp * (float) std::sin (2 * kPi * hz * (done + i) / SR);
        p.process (&in, &out, 256);
        for (int i = 0; i < 256; ++i)
            if (done + i >= (int) SR && count < (int) SR / 2)
            { const double w = 2 * kPi * hz * which * (done + i) / SR; c += ol[(size_t) i] * std::cos (w); s += ol[(size_t) i] * std::sin (w); ++count; }
    }
    return 20 * std::log10 (std::max (1e-9, 2.0 * std::sqrt (c * c + s * s) / count));
}

int main()
{
    {   // Cumberland 57: two shelves of 8 dB at most in 2 dB steps, no filters, second harmonic over third, Push
        auto make = [] { auto s = std::make_unique<GraphiteStrip>(); s->model = GraphiteStrip::cumberland57; return s; };
        auto rel = [&] (GraphiteStrip& s, double hz) { return run (s, hz, 0.05f) - run (*make(), hz, 0.05f); };
        for (double hz : { 40.0, 100.0, 1000.0, 10000.0 })
        {
            const double f = run (*make(), hz, 0.05f) - 20 * std::log10 (0.05);
            CHECK (std::abs (f) < 1.0, "Cumberland flat at %.0f Hz (%.2f)", hz, f);
        }
        auto s = make(); s->lfDb = 16; s->hfDb = 16;            // more than it has: stops at 8
        const double lo = rel (*s, 50), midF = rel (*s, 800), hi = rel (*s, 11900);
        CHECK (lo > 7.2 && lo < 8.3, "Cumberland Low +8 at 50 Hz (%.2f)", lo);
        CHECK (hi > 7.2 && hi < 8.3, "Cumberland High +8 at 12 kHz (%.2f)", hi);
        CHECK (std::abs (midF) < 0.7, "both shelves leave 800 Hz alone (%.2f)", midF);
        s = make(); s->lfDb = -4.9f;
        const double cut = rel (*s, 40);
        CHECK (std::abs (cut + 4.0) < 0.4, "Cumberland Low clicks to -4 (%.2f)", cut);
        s = make(); s->hpfHz = 300; s->lpfHz = 3000; s->lmfDb = 12; s->hmfDb = 12;
        for (double hz : { 60.0, 600.0, 3000.0, 9000.0 }) CHECK (std::abs (rel (*s, hz)) < 0.01, "filters and mids set on another desk are not heard at %.0f Hz (%.2f)", hz, rel (*s, hz));
        s = make();
        const double h1 = harmonic (*s, 500, 1, 0.5f), h2 = harmonic (*s, 500, 2, 0.5f) - h1, h3 = harmonic (*s, 500, 3, 0.5f) - h1;
        CHECK (h2 > -40 && h2 < -28 && h3 < h2 - 8, "tubes: the second harmonic leads (2nd %.1f, 3rd %.1f dB)", h2, h3);
        s = make(); s->weight = true;
        const double p1 = harmonic (*s, 500, 1, 0.25f), p2 = harmonic (*s, 500, 2, 0.25f) - p1;
        s = make(); const double q1 = harmonic (*s, 500, 1, 0.25f), q2 = harmonic (*s, 500, 2, 0.25f) - q1;
        CHECK (p2 - q2 > 4.5 && p2 - q2 < 7.5 && std::abs (p1 - q1) < 0.5, "Push: more harmonics (+%.1f dB), the same loudness (%.2f dB)", p2 - q2, p1 - q1);
        std::printf ("Cumberland 57: Low %.2f dB at 50 Hz, High %.2f dB at 12 kHz, %.2f at 800 Hz; 2nd %.1f, 3rd %.1f dB; Push +%.1f dB of 2nd\n", lo, hi, midF, h2, h3, p2 - q2);
    }
    {   // the tube limiter: untouched when out, 2 to 1, firm on Limit, Single and Dual recovery, no jump at the switch
        auto make = [] { auto c = std::make_unique<TubeLimiter>(); c->in = true; c->dual = false; return c; };
        TubeLimiter off;
        for (float a : { 0.01f, 0.9f }) CHECK (std::abs (run (off, 1000, a) - 20 * std::log10 (a)) < 0.01, "limiter out = untouched");
        auto elsewhere = make(); elsewhere->fitted = false;
        CHECK (std::abs (run (*elsewhere, 1000, 0.9f) - 20 * std::log10 (0.9)) < 0.01, "not fitted on this desk = untouched");
        const double a20 = run (*make(), 1000, 0.25f), a0 = run (*make(), 1000, 1.0f);
        CHECK (std::abs ((a0 - a20) - 6.0) < 1.2, "2 to 1: 12 dB more in, %.2f dB more out", a0 - a20);
        auto firm = [&] (float a) { auto c = make(); c->limit = true; return run (*c, 1000, a); };
        const double f20 = firm (0.25f), f0 = firm (1.0f);
        CHECK (f0 - f20 > 0.3 && f0 - f20 < 2.5, "Limit: 12 dB more in, %.2f dB more out", f0 - f20);
        const double low = run (*make(), 1000, 0.03f) - 20 * std::log10 (0.03);
        CHECK (std::abs (low) < 0.15, "quiet passages pass at unity (%.2f)", low);
        auto dry = make(); dry->mix = 0.0f; dry->inputDb = 12;
        CHECK (std::abs (run (*dry, 1000, 0.5f) - 20 * std::log10 (0.5)) < 0.02, "Mix 0 = dry");

        // how much it still holds a second after a loud passage of so many seconds
        auto held = [] (bool dual, double loud)
        {
            TubeLimiter c; c.in = true; c.dual = dual; c.prepare (SR, 256);
            std::vector<float> l (256), r (256), ol (256), orr (256);
            StereoBuf in { l.data(), r.data() }, o { ol.data(), orr.data() };
            const int total = (int) ((loud + 1.0) * SR);
            for (int d = 0; d < total; d += 256)
            {
                for (int i = 0; i < 256; ++i) l[(size_t) i] = r[(size_t) i] = (d + i < loud * SR ? 1.0f : 0.001f) * (float) std::sin (2 * kPi * 440 * (d + i) / SR);
                c.process (&in, &o, 256);
            }
            return (double) c.grDb.load();
        };
        const double single = held (false, 2.0), dual = held (true, 2.0), blip = held (true, 0.02);
        CHECK (single < 1.0 && dual > 2.5 && blip < 1.0, "recovery a second later: Single %.2f, Dual %.2f, Dual after a short peak %.2f dB", single, dual, blip);

        // switching it in and out, Limit and Dual while a tone plays: no step larger than the tone's own
        TubeLimiter c; c.inputDb = 6; c.prepare (SR, 256);
        std::vector<float> l (256), r (256), ol (256), orr (256);
        StereoBuf in { l.data(), r.data() }, o { ol.data(), orr.data() };
        float before = 0, step = 0;
        for (int b = 0; b < 600; ++b)
        {
            if (b % 40 == 20) c.in = ! c.in.load();
            if (b % 50 == 0) c.limit = ! c.limit.load();
            if (b % 70 == 0) c.dual = ! c.dual.load();
            for (int i = 0; i < 256; ++i) l[(size_t) i] = r[(size_t) i] = 0.3f * (float) std::sin (2 * kPi * 100 * (b * 256 + i) / SR);
            c.process (&in, &o, 256);
            for (float v : ol) { step = std::max (step, std::abs (v - before)); before = v; }
        }
        CHECK (step < 0.012f, "no click when its switches move (largest step %.4f)", step);
        std::printf ("tube limiter: 12 dB more in gives %.2f dB (2 to 1), %.2f dB (Limit); a second later Single %.2f, Dual %.2f, short peak %.2f dB; step %.4f\n",
                     a0 - a20, f0 - f20, single, dual, blip, step);
    }
    {   // Ridgeline bus comp: ratio and threshold, Thrust, New / Old, Link
        auto make = [] { auto c = std::make_unique<RidgeBusComp>(); c->in = true; c->threshDb = -20; c->ratio = 3; c->knee = 0; return c; };
        auto c = make();
        const double out = run (*c, 1000, 0.316f);          // -10 dBFS in: 10 dB over at 4:1 -> 7.5 dB down
        CHECK (std::abs (out - -17.5) < 1.0, "Ridgeline comp 4:1, 10 dB over: %.2f dB (want -17.5)", out);
        auto n = make(); const double lowNorm = run (*n, 50, 0.316f);
        auto t = make(); t->thrust = 2; const double lowLoud = run (*t, 50, 0.316f);
        CHECK (lowLoud - lowNorm > 2.0, "Thrust Loud compresses 50 Hz less (%.2f vs %.2f)", lowLoud, lowNorm);
        auto f = make(); f->feedback = true; const double old = run (*f, 1000, 0.316f);
        CHECK (old > out + 0.3 && old < -10.0, "Old (feedback) is gentler but still compresses (%.2f vs %.2f)", old, out);
        auto off = std::make_unique<RidgeBusComp>(); const double thru = run (*off, 1000, 0.316f);
        CHECK (std::abs (thru - -10.0) < 0.05, "out = untouched (%.2f)", thru);
        // Link 0: a loud left doesn't pull the quiet right down
        RidgeBusComp lc; lc.in = true; lc.threshDb = -20; lc.ratio = 3; lc.knee = 0; lc.link = 0.0f; lc.prepare (SR, 256);
        std::vector<float> il (256), ir (256), ol (256), orr (256);
        StereoBuf in { il.data(), ir.data() }, o { ol.data(), orr.data() };
        float pr = 0;
        for (int d = 0; d < (int) SR; d += 256)
        {
            for (int i = 0; i < 256; ++i) { const float x = (float) std::sin (2 * kPi * 1000 * (d + i) / SR); il[(size_t) i] = 0.316f * x; ir[(size_t) i] = 0.03f * x; }
            lc.process (&in, &o, 256);
            if (d > (int) SR / 2) for (float v : orr) pr = std::max (pr, std::abs (v));
        }
        CHECK (std::abs (20 * std::log10 (pr) - 20 * std::log10 (0.03)) < 0.3, "Link 0: the quiet side is untouched (%.2f dB)", 20 * std::log10 (pr));
        auto dry = make(); dry->mix = 0.0f; const double dryOut = run (*dry, 1000, 0.316f);
        auto half = make(); half->mix = 0.5f; const double halfOut = run (*half, 1000, 0.316f);
        CHECK (std::abs (dryOut - -10.0) < 0.05, "Ridgeline Mix 0 = dry (%.2f)", dryOut);
        CHECK (halfOut > out + 1.0 && halfOut < dryOut - 1.0, "Ridgeline Mix 50%% sits between (%.2f)", halfOut);
        {
            GraphiteBusComp gc; gc.in = true; gc.threshDb = -20; gc.ratio = 2; gc.mix = 0.0f;
            const double gDry = run (gc, 1000, 0.316f);
            gc.mix = 1.0f; const double gWet = run (gc, 1000, 0.316f);
            gc.mix = 0.5f; const double gHalf = run (gc, 1000, 0.316f);
            CHECK (std::abs (gDry - -10.0) < 0.05 && gWet < -14.0 && gHalf > gWet + 1.0 && gHalf < gDry - 1.0,
                   "Graphite bus comp Mix: dry %.2f, half %.2f, wet %.2f", gDry, gHalf, gWet);
        }
        std::printf ("Ridgeline comp: 4:1 %.2f dB, Old %.2f dB, 50 Hz normal %.2f / Thrust Loud %.2f dB\n", out, old, lowNorm, lowLoud);
    }
    {   // Ridgeline 16: stepped 3-band EQ with proportional Q, stepped HPF, the Weight switch
        auto make = [] { auto s = std::make_unique<GraphiteStrip>(); s->model = GraphiteStrip::ridgeline16; return s; };
        auto s = make();
        const double flat = run (*s, 1000, 0.1f) + 20;
        CHECK (std::abs (flat) < 0.3, "Ridgeline flat at 1 kHz (%.2f)", flat);
        s = make(); s->lmfDb = 5.4f; s->lmfHz = 900;   // clicks to +6 dB at 800 Hz
        const double mid = run (*s, 800, 0.1f) + 20, farEq = run (*s, 8000, 0.1f);
        const double far = farEq - run (*make(), 8000, 0.1f);   // against the flat strip (8 kHz's sampled peak reads low)
        CHECK (std::abs (mid - 6) < 0.5, "Ridgeline mid steps to +6 dB at 800 Hz (%.2f)", mid);
        CHECK (std::abs (far) < 0.6, "Ridgeline mid leaves 8 kHz alone (%.2f)", far);
        s = make(); s->lmfDb = 2; s->lmfHz = 800;
        const double small = run (*s, 800, 0.1f) + 20, smallNear = run (*s, 1600, 0.1f) + 20;
        s = make(); s->lmfDb = 12; s->lmfHz = 800;
        const double big = run (*s, 800, 0.1f) + 20, bigNear = run (*s, 1600, 0.1f) + 20;
        // proportional Q: at +12 the octave above keeps a smaller share of the boost than at +2
        CHECK (bigNear / big < smallNear / small - 0.05, "proportional Q tightens (%.2f/%.2f vs %.2f/%.2f)", bigNear, big, smallNear, small);
        s = make(); s->hpfHz = 90;   // steps to 80 Hz, 12 dB/oct
        const double hp = run (*s, 20, 0.1f) + 20, hpPass = run (*s, 1000, 0.1f) + 20;
        CHECK (hp < -18 && hp > -30, "Ridgeline HPF 80 Hz, 12 dB/oct, at 20 Hz (%.2f)", hp);
        CHECK (std::abs (hpPass) < 0.3, "Ridgeline HPF passes 1 kHz (%.2f)", hpPass);
        s = make();
        const double lowPlain = run (*s, 40, 0.1f) + 20;
        s = make(); s->weight = true;
        const double lowWeight = run (*s, 40, 0.1f) + 20;
        CHECK (lowWeight - lowPlain > 0.8 && lowWeight - lowPlain < 2.5, "Weight firms up 40 Hz (%.2f vs %.2f)", lowWeight, lowPlain);
        std::printf ("Ridgeline 16: mid +6 at 800 Hz %.2f dB, Q +2 %.2f/%.2f, +12 %.2f/%.2f, HPF %.1f dB at 20 Hz, Weight +%.2f dB at 40 Hz\n",
                     mid, small, smallNear, big, bigNear, hp, lowWeight - lowPlain);
    }
    {
        GraphiteStrip s;
        const double flat = run (s, 1000, 0.1f);
        CHECK (std::abs (flat - -20.0) < 0.05, "flat strip should pass 1 kHz unchanged (%.2f dB)", flat);
        std::printf ("flat: %.3f dB at -20 dB in\n", flat);
    }
    for (int v : { 0, 1 })
    {
        GraphiteStrip s; s.voicing = v; s.hmfDb = 12; s.hmfHz = 3000;
        const double at = run (s, 3000, 0.1f) + 20, off = run (s, 300, 0.1f) + 20;
        CHECK (std::abs (at - 12) < 0.5, "HMF +12 at 3 kHz (%s): %.2f dB", v ? "hard" : "soft", at);
        CHECK (std::abs (off) < 1.0, "HMF should leave 300 Hz alone (%.2f dB)", off);
        std::printf ("HMF +12 dB, %s voicing: %.2f dB at 3 kHz, %.2f dB at 300 Hz\n", v ? "hard" : "soft", at, off);
    }
    {
        GraphiteStrip s; s.lfDb = -10; s.lfHz = 100;
        const double low = run (s, 30, 0.1f) + 20, mid = run (s, 2000, 0.1f) + 20;
        CHECK (low < -8.5 && low > -11, "LF shelf -10 at 30 Hz (%.2f)", low);
        CHECK (std::abs (mid) < 0.3, "LF shelf should leave 2 kHz alone (%.2f)", mid);
        std::printf ("LF shelf -10 dB: %.2f dB at 30 Hz, %.2f dB at 2 kHz\n", low, mid);
    }
    {
        GraphiteStrip s; s.hpfHz = 100;
        const double low = run (s, 30, 0.1f) + 20, mid = run (s, 1000, 0.1f) + 20;
        CHECK (low < -25, "HPF 100 Hz should take 30 Hz down more than 25 dB (%.2f)", low);
        CHECK (std::abs (mid) < 0.3, "HPF should pass 1 kHz (%.2f)", mid);
        std::printf ("HPF 100 Hz: %.1f dB at 30 Hz, %.2f dB at 1 kHz\n", low, mid);
    }
    {
        GraphiteStrip s; s.lpfHz = 5000;
        const double hi = run (s, 15000, 0.1f) + 20;
        CHECK (hi < -15, "LPF 5 kHz should take 15 kHz down more than 15 dB (%.2f)", hi);
        std::printf ("LPF 5 kHz: %.1f dB at 15 kHz\n", hi);
    }
    {
        GraphiteStrip s; s.dynIn = true; s.compRatio = 4; s.compThreshDb = -20;
        const double out = run (s, 1000, 0.5f);   // -6 dB in: 14 dB over, 10.5 dB down, 7.5 dB auto makeup
        CHECK (std::abs (out - -9.0) < 1.5, "compressor 4:1 at -20: expected about -9 dB, got %.2f", out);
        CHECK (s.compGrDb.load() > 9 && s.compGrDb.load() < 12, "compressor GR meter (%.2f)", (double) s.compGrDb.load());
        std::printf ("compressor 4:1 at -20 dB: -6 dB in, %.2f dB out, %.1f dB GR\n", out, (double) s.compGrDb.load());
    }
    {
        GraphiteStrip s; s.dynIn = true; s.gateThreshDb = -40; s.gateRangeDb = 20;
        const double quiet = run (s, 1000, 0.001f), loud = run (s, 1000, 0.1f);
        CHECK (std::abs (quiet - -80) < 1.0, "gate should take -60 dB down by its 20 dB range (%.2f)", quiet);
        CHECK (std::abs (loud - -20) < 0.1, "gate should open above threshold (%.2f)", loud);
        std::printf ("gate at -40 dB, 20 dB range: -60 in > %.1f out, -20 in > %.2f out\n", quiet, loud);
    }
    {
        GraphiteBusComp c; c.in = true; c.threshDb = -10; c.ratio = 1; c.attack = 3; c.release = 4;
        const double out = run (c, 1000, 0.5f);   // -6 dB in: 4 dB over at 4:1 = 3 dB down
        CHECK (std::abs (c.grDb.load() - 3.0f) < 0.6f, "bus comp should reduce about 3 dB (%.2f)", (double) c.grDb.load());
        CHECK (std::abs (out - -9.0) < 0.8, "bus comp output (%.2f)", out);
        std::printf ("bus comp 4:1 at -10 dB: -6 dB in, %.2f dB out, %.2f dB GR\n", out, (double) c.grDb.load());
    }
    {
        GraphiteStrip s; s.dynIn = true; s.compRatio = 20; s.compThreshDb = -30; s.gateThreshDb = -50; s.hpfHz = 200; s.lpfHz = 3000;
        s.voicing = 1; s.hfBell = true; s.lfBell = true; s.hfDb = 16; s.lfDb = 16; s.hmfDb = -16; s.lmfDb = 16;
        const double v = run (s, 0.0, 0.0f);
        CHECK (v < 0 && v > -1000, "silence through every section should stay finite and quiet (%g)", v);
        const double hot = run (s, 200, 1.0f);
        CHECK (hot < 20, "hot input should not blow up (%g)", hot);
    }
    // the NAM rate bridge: session > 48 kHz > session must give back the input, delayed by exactly latency()
    for (double session : { 44100.0, 88200.0, 96000.0, 32000.0 })
    {
        RateBridge br; br.init (session, 48000.0, 256);
        const int L = br.latency(), total = (int) session;   // one second
        std::vector<float> x ((size_t) total), y ((size_t) total);
        for (int i = 0; i < total; ++i) x[(size_t) i] = 0.5f * (float) std::sin (2 * kPi * 1000.0 * i / session);
        auto identity = [] (float* in, float* out, int n) { std::copy (in, in + n, out); };
        for (int done = 0; done < total; done += 256)
        {
            const int n = std::min (256, total - done);
            std::copy (x.begin() + done, x.begin() + done + n, y.begin() + done);
            br.process (y.data() + done, n, identity);
        }
        double err = 0;
        for (int i = 2000; i < total; ++i) err = std::max (err, (double) std::abs (y[(size_t) i] - x[(size_t) (i - L)]));
        CHECK (err < 2e-3, "rate bridge at %.1f kHz: output should be the input delayed by %d (error %g)", session / 1000, L, err);
        std::printf ("rate bridge %.1f kHz > 48 kHz > back: latency %d samples, max error %.1e\n", session / 1000, L, err);
    }
    std::printf (failures == 0 ? "All strip tests passed\n" : "%d strip test(s) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
