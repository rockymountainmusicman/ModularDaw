#pragma once

// Modular DAW by Umberfield Audio: the British desks' diode-bridge bus compressor (JUCE-free). An original design in
// the manner of the British console limiter-compressors of the late '60s and '70s, where a diode bridge does the gain
// reduction. Marlow 73 and Hartwell 80 have it across the mix bus; the other desks keep their own.
//   TYPE      '69: the earlier one. Slower attack, a soft knee and more of the bridge's warm, even colour as it works.
//             '78: the later one. Quicker and firmer, a harder knee and a cleaner sound.
//   COMPRESS  threshold, a stepped ratio and a stepped recovery (two auto settings that recover slowly after long,
//             heavy passages and quickly after short peaks)
//   LIMIT     a fast limiter after the compressor, with its own level; off at the top of its travel
//   GAIN      makeup
// Out (or on a desk without it) the mix passes untouched, so a song mixed on another desk sounds the same.
#include "GraphiteE.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace mdaw
{
    class DiodeBusComp final : public Processor
    {
    public:
        static constexpr float kRatios[]     = { 1.5f, 2.0f, 3.0f, 4.0f, 6.0f };
        static constexpr float kRecoveryMs[] = { 100.0f, 400.0f, 800.0f, 1500.0f, -1.0f, -2.0f };   // -1 A1, -2 A2
        static constexpr int kNumRatios = 5, kNumRecoveries = 6;
        static constexpr float kLimitOff = 16.0f;   // the limit level at the top of its travel: the limiter is out

        std::atomic<bool>  in { false };
        std::atomic<int>   type { 0 };            // 0 = '69, 1 = '78
        std::atomic<float> threshDb { 0.0f };     // -20 .. +10
        std::atomic<int>   ratio { 2 };           // 3:1
        std::atomic<int>   recovery { 1 };        // 400 ms
        std::atomic<float> limitDb { kLimitOff }; // +4 .. +16 (16 = off)
        std::atomic<float> makeupDb { 0.0f };     // 0 .. +20
        std::atomic<float> grDb { 0.0f };         // meter
        // set by the console: only the desks that have it fitted (Marlow 73, Hartwell 80) run it
        std::atomic<bool>  fitted { false };

        template <typename V> void visit (V&& v)
        {
            v ("in", in); v ("type", type); v ("thresh", threshDb); v ("ratio", ratio); v ("recovery", recovery);
            v ("limit", limitDb); v ("makeup", makeupDb);
        }

        bool running() const { return in.load() && fitted.load(); }

        void prepare (double sampleRate, int) override { sr = sampleRate; reset(); }

        void process (const StereoBuf* i, StereoBuf* o, int n) override
        {
            float* l = o[0].l; float* r = o[0].r;
            for (int k = 0; k < n; ++k) { l[k] = i[0].l[k]; r[k] = i[0].r[k]; }
            if (! running()) { if (env != 0 || lim != 0) reset(); grDb.store (0); return; }

            const bool late = type.load() == 1;
            const float th = std::clamp (threshDb.load(), -20.0f, 10.0f);
            const float ra = kRatios[std::clamp (ratio.load(), 0, kNumRatios - 1)];
            const float knee = late ? 5.0f : 10.0f;
            const float recMs = kRecoveryMs[std::clamp (recovery.load(), 0, kNumRecoveries - 1)];
            const int autoRec = recMs < 0 ? (int) -recMs : 0;
            const double at = coeffFor (late ? 2.0 : 5.0, sr);
            const double rel = coeffFor (autoRec == 1 ? 100.0 : autoRec == 2 ? 200.0 : recMs, sr);
            const double relSlow = coeffFor (autoRec == 1 ? 1500.0 : 5000.0, sr);
            const float limTh = limitDb.load();
            const bool limOn = limTh < kLimitOff - 0.05f;
            const double limAt = coeffFor (late ? 0.3 : 1.0, sr), limRel = coeffFor (60.0, sr);
            const float mk = dbToGain (makeupDb.load());
            const double colour = late ? 0.012 : 0.03;       // the bridge's even colour, growing as it works
            const double dcCoef = std::exp (-2.0 * 3.14159265358979 * 8.0 / sr);
            const float slope = 1.0f - 1.0f / ra;
            float peak = 0;
            for (int k = 0; k < n; ++k)
            {
                const float lvl = fastToDb (std::max (std::abs (l[k]), std::abs (r[k])));
                // a soft knee around the threshold, then the ratio
                const float over = lvl - th;
                float want = 0;
                if (over >= knee * 0.5f) want = over * slope;
                else if (over > -knee * 0.5f) { const float x = over + knee * 0.5f; want = slope * x * x / (2.0f * knee); }
                if (want > env) env = want + (env - want) * at;
                else env = want + (env - want) * rel;
                if (autoRec)   // after a long, heavy passage it lets go slowly; after a short peak quickly
                {
                    slow = want > slow ? want + (slow - want) * coeffFor (300.0, sr) : want + (slow - want) * relSlow;
                    env = std::max (env, slow * 0.7);
                }
                // the limiter hears what the compressor left
                double limWant = 0;
                if (limOn) limWant = std::max (0.0, (double) lvl - env - limTh) * 0.95;
                lim = limWant > lim ? limWant + (lim - limWant) * limAt : limWant + (lim - limWant) * limRel;
                const double red = env + lim;
                const float g = fastFromDb ((float) -red);
                // the diode bridge: a little second harmonic that grows with the reduction (its DC taken off again)
                const double c = colour * std::min (1.0, red / 8.0);
                for (int ch = 0; ch < 2; ++ch)
                {
                    float& s = ch == 0 ? l[k] : r[k];
                    const double x = (double) s * g;
                    const double e = c * x * x;
                    double& d = dc[ch];
                    d = e + (d - e) * dcCoef;   // the added part's average, taken off so no DC builds up
                    s = (float) ((x + e - d) * mk);
                }
                peak = std::max (peak, (float) red);
            }
            grDb.store (peak);
        }

    private:
        void reset() { env = slow = lim = 0; dc[0] = dc[1] = 0; }
        double sr = 48000.0, env = 0, slow = 0, lim = 0, dc[2] {};
    };
}
