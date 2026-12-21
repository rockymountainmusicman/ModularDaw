#pragma once

// Modular DAW by uFx Audio: Ridgeline 16's stereo bus compressor (JUCE-free). An original design in the style of the
// classic US stereo bus compressors that sit across a discrete console's mix bus:
//   threshold, stepped ratio / attack / release, makeup
//   KNEE     hard, medium or soft
//   THRUST   a sidechain tilt: Normal hears the full range; Medium and Loud hear less low end (and a little more top),
//            so the kick and bass stop pumping the whole mix
//   TYPE     New: feed-forward, tight and exact. Old: feedback (it listens to its own output), smoother and rounder
//   LINK     how much the two sides share their detection: 100% one gain for both, 0% each side on its own
//   MIX      parallel compression: the dry mix blended with the compressed one (100% = all compressed)
#include "GraphiteE.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace mdaw
{
    class RidgeBusComp final : public Processor
    {
    public:
        static constexpr float kRatios[]   = { 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 10.0f };
        static constexpr float kAttackMs[] = { 0.03f, 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f };
        static constexpr float kReleaseS[] = { 0.05f, 0.1f, 0.2f, 0.5f, 1.0f, 2.0f };
        static constexpr float kKneeDb[]   = { 0.0f, 6.0f, 14.0f };       // hard, medium, soft
        static constexpr float kThrust[]   = { 0.0f, 0.45f, 0.7f };       // how much low end the detector loses
        static constexpr int kNumRatios = 6, kNumAttacks = 7, kNumReleases = 6;

        std::atomic<bool>  in { false };
        std::atomic<float> threshDb { 0.0f };   // -20 .. +10
        std::atomic<int>   ratio { 3 };         // 4:1
        std::atomic<int>   attack { 3 };        // 1 ms
        std::atomic<int>   release { 3 };       // 0.5 s
        std::atomic<float> makeupDb { 0.0f };   // 0 .. +20
        std::atomic<int>   knee { 1 };          // medium
        std::atomic<int>   thrust { 0 };        // normal
        std::atomic<bool>  feedback { false };  // false = New (feed-forward), true = Old (feedback)
        std::atomic<float> link { 1.0f };       // 0 .. 1
        std::atomic<float> mix { 1.0f };        // 0 (dry) .. 1 (all compressed): parallel compression
        std::atomic<float> grDb { 0.0f };       // meter

        template <typename V> void visit (V&& v)
        {
            v ("in", in); v ("thresh", threshDb); v ("ratio", ratio); v ("attack", attack); v ("release", release);
            v ("makeup", makeupDb); v ("knee", knee); v ("thrust", thrust); v ("feedback", feedback); v ("link", link); v ("mix", mix);
        }

        void prepare (double sampleRate, int) override
        {
            sr = sampleRate;
            envL = envR = 0; lpL = lpR = 0; fbL = fbR = 0;
            lpCoef = 1.0 - std::exp (-2.0 * kPi * 250.0 / sr);
        }

        // the reduction (dB, positive) the gain computer wants for a level over threshold, with the knee
        static double reduction (double levelDb, double th, double ratioV, double kneeW)
        {
            const double over = levelDb - th, slope = 1.0 - 1.0 / ratioV;
            if (kneeW <= 0.0) return over > 0 ? over * slope : 0.0;
            if (2.0 * over < -kneeW) return 0.0;
            if (2.0 * std::abs (over) <= kneeW) { const double t = over + kneeW * 0.5; return slope * t * t / (2.0 * kneeW); }
            return over * slope;
        }

        void process (const StereoBuf* i, StereoBuf* o, int n) override
        {
            float* l = o[0].l; float* r = o[0].r;
            for (int k = 0; k < n; ++k) { l[k] = i[0].l[k]; r[k] = i[0].r[k]; }
            if (! in.load()) { grDb.store (0); envL = envR = 0; fbL = fbR = 0; return; }

            const double th = threshDb.load();
            const double ra = kRatios[std::clamp (ratio.load(), 0, kNumRatios - 1)];
            const double at = coeffFor (kAttackMs[std::clamp (attack.load(), 0, kNumAttacks - 1)], sr);
            const double rel = coeffFor (1000.0 * kReleaseS[std::clamp (release.load(), 0, kNumReleases - 1)], sr);
            const double kw = kKneeDb[std::clamp (knee.load(), 0, 2)];
            const double tilt = kThrust[std::clamp (thrust.load(), 0, 2)];
            const bool fb = feedback.load();
            const double lk = std::clamp ((double) link.load(), 0.0, 1.0);
            const float mk = dbToGain (makeupDb.load());
            const float wetMix = std::clamp (mix.load(), 0.0f, 1.0f);

            float peak = 0;
            for (int k = 0; k < n; ++k)
            {
                // what the detector hears: the input (New) or its own output (Old), tilted by Thrust
                const double sl = fb ? fbL : l[k], sR = fb ? fbR : r[k];
                lpL += (sl - lpL) * lpCoef; lpR += (sR - lpR) * lpCoef;
                const double dl = std::abs (sl - tilt * lpL), dr = std::abs (sR - tilt * lpR);
                const double m = std::max (dl, dr);
                const double al = lk * m + (1.0 - lk) * dl, ar = lk * m + (1.0 - lk) * dr;

                // Old (feedback) works on the output, so it needs more reduction for the same result: it is gentler
                const double effRatio = fb ? 1.0 + (ra - 1.0) * 1.6 : ra;
                const double wl = reduction (fastToDb ((float) al), th, effRatio, kw);
                const double wr = reduction (fastToDb ((float) ar), th, effRatio, kw);
                envL = wl > envL ? wl + (envL - wl) * at : wl + (envL - wl) * rel;
                envR = wr > envR ? wr + (envR - wr) * at : wr + (envR - wr) * rel;

                const float gl = fastFromDb ((float) -envL), gr = fastFromDb ((float) -envR);
                const float dl0 = l[k], dr0 = r[k];
                l[k] *= gl; r[k] *= gr;
                fbL = l[k]; fbR = r[k];
                l[k] = dl0 + (l[k] * mk - dl0) * wetMix;   // the dry signal blended with the compressed one
                r[k] = dr0 + (r[k] * mk - dr0) * wetMix;
                peak = std::max (peak, (float) std::max (envL, envR));
            }
            grDb.store (peak);
        }

    private:
        double sr = 48000.0, envL = 0, envR = 0, lpL = 0, lpR = 0, lpCoef = 0.03, fbL = 0, fbR = 0;
    };
}
