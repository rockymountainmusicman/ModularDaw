#pragma once

// Modular DAW by Umberfield Audio: Albion A's FET bus limiter (JUCE-free). An original design in the manner of the
// British FET limiter modules some '70s desks of Albion A's kind carried for their stereo bus: a field-effect
// transistor does the gain reduction, so it can grab and let go very quickly.
//   THRESHOLD, a stepped RATIO (2, 4, 8 and a near-limiting 20), stepped ATTACK (very fast to medium) and RELEASE,
//   GAIN (makeup), COUPLE (the two sides share one gain, or each works on its own) and MIX (parallel compression).
// The FET adds a little odd colour as it works. Out (or on another desk) the mix passes untouched.
#include "GraphiteE.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace mdaw
{
    class FetBusComp final : public Processor
    {
    public:
        static constexpr float kRatios[]    = { 2.0f, 4.0f, 8.0f, 20.0f };
        static constexpr float kAttackMs[]  = { 0.05f, 0.2f, 0.8f, 2.5f, 8.0f };
        static constexpr float kReleaseMs[] = { 50.0f, 120.0f, 300.0f, 700.0f, 1500.0f };
        static constexpr int kNumRatios = 4, kNumAttacks = 5, kNumReleases = 5;

        std::atomic<bool>  in { false };
        std::atomic<float> threshDb { 0.0f };   // -20 .. +10
        std::atomic<int>   ratio { 1 };         // 4:1
        std::atomic<int>   attack { 2 };        // 0.8 ms
        std::atomic<int>   release { 2 };       // 300 ms
        std::atomic<float> makeupDb { 0.0f };   // 0 .. +20
        std::atomic<bool>  couple { true };     // one gain for both sides
        std::atomic<float> mix { 1.0f };        // 0 (dry) .. 1 (all compressed)
        std::atomic<float> grDb { 0.0f };       // meter
        std::atomic<bool>  fitted { false };    // set by the console: only Albion A runs it

        template <typename V> void visit (V&& v)
        {
            v ("in", in); v ("thresh", threshDb); v ("ratio", ratio); v ("attack", attack); v ("release", release);
            v ("makeup", makeupDb); v ("couple", couple); v ("mix", mix);
        }

        bool running() const { return in.load() && fitted.load(); }

        void prepare (double sampleRate, int) override { sr = sampleRate; env[0] = env[1] = 0; }

        void process (const StereoBuf* i, StereoBuf* o, int n) override
        {
            float* l = o[0].l; float* r = o[0].r;
            for (int k = 0; k < n; ++k) { l[k] = i[0].l[k]; r[k] = i[0].r[k]; }
            if (! running()) { env[0] = env[1] = 0; grDb.store (0); return; }

            const float th = std::clamp (threshDb.load(), -20.0f, 10.0f);
            const float slope = 1.0f - 1.0f / kRatios[std::clamp (ratio.load(), 0, kNumRatios - 1)];
            const double at = coeffFor (kAttackMs[std::clamp (attack.load(), 0, kNumAttacks - 1)], sr);
            const double rel = coeffFor (kReleaseMs[std::clamp (release.load(), 0, kNumReleases - 1)], sr);
            const float mk = dbToGain (makeupDb.load());
            const float wet = std::clamp (mix.load(), 0.0f, 1.0f);
            const bool linked = couple.load();
            constexpr float knee = 3.0f;   // a FET's quick, fairly firm knee
            auto wanted = [&] (float lvl)
            {
                const float over = lvl - th;
                if (over >= knee * 0.5f) return over * slope;
                if (over <= -knee * 0.5f) return 0.0f;
                const float x = over + knee * 0.5f;
                return slope * x * x / (2.0f * knee);
            };
            float peak = 0;
            for (int k = 0; k < n; ++k)
            {
                const float al = std::abs (l[k]), ar = std::abs (r[k]);
                float w[2];
                if (linked) w[0] = w[1] = wanted (fastToDb (std::max (al, ar)));
                else { w[0] = wanted (fastToDb (al)); w[1] = wanted (fastToDb (ar)); }
                for (int ch = 0; ch < 2; ++ch)
                {
                    double& e = env[ch];
                    e = w[ch] > e ? w[ch] + (e - w[ch]) * at : w[ch] + (e - w[ch]) * rel;
                    float& s = ch == 0 ? l[k] : r[k];
                    const double x = (double) s * fastFromDb ((float) -e);
                    // the FET's colour: a touch of odd harmonic as it works, softly bounded
                    const double c = 0.04 * std::min (1.0, e / 10.0);
                    const double y = x - c * x * x * x / (1.0 + x * x);
                    const double g = y * mk;
                    s = (float) ((double) s + (g - (double) s) * wet);
                    peak = std::max (peak, (float) e);
                }
            }
            grDb.store (peak);
        }

    private:
        double sr = 48000.0, env[2] {};
    };
}
