#pragma once

// Modular DAW by Umberfield Audio: Northgate 12's Zener bus limiter (JUCE-free). An original design in the manner of
// the late-'60s British studio limiters where Zener diodes set the gain: there is no threshold knob, you drive the
// mix into it and set the level coming out, so it breathes and pumps as it is pushed.
//   MODE      Compress (a gentle 3:1 with a soft knee) or Limit (a fast, firm 20:1)
//   DRIVE     how hard the mix goes in (0 to +20 dB)
//   RECOVERY  five steps, 0.1 to 2 s
//   OUTPUT    the level coming out (-20 to +10 dB)
// It adds a little odd colour as it works. Out (or on another desk) the mix passes untouched.
#include "GraphiteE.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace mdaw
{
    class ZenerBusComp final : public Processor
    {
    public:
        static constexpr float kRecoveryMs[] = { 100.0f, 250.0f, 500.0f, 1000.0f, 2000.0f };
        static constexpr int kNumRecoveries = 5;
        static constexpr float kThresholdDb = -10.0f;   // where the diodes start to work, before the drive

        std::atomic<bool>  in { false };
        std::atomic<bool>  limit { false };      // false = Compress, true = Limit
        std::atomic<float> driveDb { 0.0f };     // 0 .. +20
        std::atomic<int>   recovery { 2 };       // 0.5 s
        std::atomic<float> outputDb { 0.0f };    // -20 .. +10
        std::atomic<float> grDb { 0.0f };        // meter
        std::atomic<bool>  fitted { false };     // set by the console: only Northgate 12 runs it

        template <typename V> void visit (V&& v)
        {
            v ("in", in); v ("limit", limit); v ("drive", driveDb); v ("recovery", recovery); v ("output", outputDb);
        }

        bool running() const { return in.load() && fitted.load(); }

        void prepare (double sampleRate, int) override { sr = sampleRate; env = 0; }

        void process (const StereoBuf* i, StereoBuf* o, int n) override
        {
            float* l = o[0].l; float* r = o[0].r;
            for (int k = 0; k < n; ++k) { l[k] = i[0].l[k]; r[k] = i[0].r[k]; }
            if (! running()) { env = 0; grDb.store (0); return; }

            const bool lim = limit.load();
            const float slope = 1.0f - 1.0f / (lim ? 20.0f : 3.0f);
            const float knee = lim ? 2.0f : 8.0f;
            const double at = coeffFor (lim ? 0.4 : 3.0, sr);
            const double rel = coeffFor (kRecoveryMs[std::clamp (recovery.load(), 0, kNumRecoveries - 1)], sr);
            const float drive = dbToGain (std::clamp (driveDb.load(), 0.0f, 20.0f));
            const float out = dbToGain (std::clamp (outputDb.load(), -20.0f, 10.0f));
            float peak = 0;
            for (int k = 0; k < n; ++k)
            {
                const float xl = l[k] * drive, xr = r[k] * drive;
                const float over = fastToDb (std::max (std::abs (xl), std::abs (xr))) - kThresholdDb;
                float want = 0;
                if (over >= knee * 0.5f) want = over * slope;
                else if (over > -knee * 0.5f) { const float x = over + knee * 0.5f; want = slope * x * x / (2.0f * knee); }
                env = want > env ? want + (env - want) * at : want + (env - want) * rel;
                const float g = fastFromDb ((float) -env);
                // the diodes' colour: a touch of odd harmonic, more in Limit, growing as it works
                const double c = (lim ? 0.06 : 0.035) * std::min (1.0, env / 10.0);
                auto shade = [c] (double x) { return x - c * x * x * x / (1.0 + x * x); };
                l[k] = (float) (shade ((double) xl * g) * out);
                r[k] = (float) (shade ((double) xr * g) * out);
                peak = std::max (peak, (float) env);
            }
            grDb.store (peak);
        }

    private:
        double sr = 48000.0, env = 0;
    };
}
