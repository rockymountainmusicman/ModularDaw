#pragma once

// The safety limiter (JUCE-free): the very last thing on the main output, after the master fader, in every desk
// (Umberto, December 23). A brick wall: it looks 64 samples ahead, so it has turned the mix down by the time a peak
// arrives, and nothing leaves it above the CEILING (-0.3 dBFS unless chosen otherwise). Below the ceiling it does
// nothing at all: the mix comes out exactly as it went in, 63 samples later (about 1.3 ms at 48 kHz; the console
// counts that in its latency, so bounces still start on the sample). The gain comes back over RELEASE_MS.
//
// It keeps count of how hard it works, for the warning beside the master (MainComponent): grDb is the deepest it
// pulled in the last block, and hotMs how long, of the last few seconds, it was pulling more than kHotDb.
//
// The gain is worked out in three steps (a known way to make a lookahead limiter that can't overshoot):
//   1. each sample's own need: ceiling / peak of L and R, at most 1; recovering towards 1 at the release rate
//   2. the lowest need of the last L samples (a sliding minimum)
//   3. the average of the last L of those (a moving average): it starts to fall L samples before the peak, and it is
//      at or below the peak's need when the peak, delayed by L - 1 samples, goes through.
#include "Graph.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace mdaw
{
    class SafetyLimiter final : public Processor
    {
    public:
        static constexpr int kLook = 64;                 // samples
        static constexpr double kReleaseMs = 80.0;
        static constexpr float kHotDb = 3.0f;            // pulling more than this for a while: the mix is too hot
        static constexpr float kCeilings[] = { -0.1f, -0.3f, -1.0f };

        std::atomic<bool> on { true };
        std::atomic<int> ceiling { 1 };                  // index into kCeilings
        std::atomic<float> grDb { 0.0f };                // meter: the most it took off in the last block, dB (>= 0)
        std::atomic<float> hotMs { 0.0f };               // of the last 4 s, how long it took off more than kHotDb

        template <typename V> void visit (V&& v) { v ("on", on); v ("ceiling", ceiling); }
        void setDefaults() { on = true; ceiling = 1; }

        int latencySamples() const override { return kLook - 1; }

        void prepare (double sampleRate, int) override
        {
            sr = sampleRate > 0 ? sampleRate : 48000.0;
            rel = 1.0 - std::exp (-1.0 / (kReleaseMs * 0.001 * sr));
            clear();
        }

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            const bool active = on.load();
            const double ceil = std::pow (10.0, (double) kCeilings[(size_t) std::clamp (ceiling.load(), 0, 2)] / 20.0);
            double deepest = 1.0;
            for (int i = 0; i < n; ++i)
            {
                const float xl = in[0].l[i], xr = in[0].r[i];
                // 1. this sample's need, with the release
                const double peak = std::max (std::abs ((double) xl), std::abs ((double) xr));
                const double need = active && peak > ceil ? ceil / peak : 1.0;
                env = std::min (need, env + (1.0 - env) * rel);
                if (env > 1.0 - 1e-4) env = 1.0;   // back to within 0.001 dB: exactly 1
                // 2. the lowest of the last kLook (a queue of falling values, oldest first)
                const int64_t t = count++;
                while (qn > 0 && minQ[(size_t) qh].t <= t - kLook) { qh = (qh + 1) % kQ; --qn; }   // gone out of the window
                while (qn > 0 && minQ[(size_t) ((qh + qn - 1) % kQ)].v >= env) --qn;
                minQ[(size_t) ((qh + qn) % kQ)] = { t, env }; ++qn;
                const double held = minQ[(size_t) qh].v;
                // 3. their average over the last kLook; all at 1 means exactly 1, so the mix passes to the bit
                const double gone = avg[(size_t) pos];
                notOne += (held != 1.0 ? 1 : 0) - (gone != 1.0 ? 1 : 0);
                avg[(size_t) pos] = held;
                double g = 1.0;
                if (notOne == 0) sum = (double) kLook;
                else { sum += held - gone; g = std::min (1.0, sum / (double) kLook); }
                // the audio, kLook - 1 samples late
                delayL[(size_t) pos] = xl; delayR[(size_t) pos] = xr;
                const size_t old = (size_t) ((pos + 1) % kLook);
                pos = (int) old;
                out[0].l[i] = g == 1.0 ? delayL[old] : (float) (delayL[old] * g);
                out[0].r[i] = g == 1.0 ? delayR[old] : (float) (delayR[old] * g);
                deepest = std::min (deepest, g);
            }
            const float gr = deepest < 1.0 ? (float) (-20.0 * std::log10 (deepest)) : 0.0f;
            grDb.store (gr);
            const float blockMs = (float) (1000.0 * n / sr);
            hot = gr > kHotDb ? std::min (4000.0f, hot + blockMs) : std::max (0.0f, hot - blockMs * 0.25f);
            hotMs.store (hot);
        }

    private:
        struct Entry { int64_t t = 0; double v = 1.0; };
        double sr = 48000.0, rel = 0.0, env = 1.0, sum = kLook;
        static constexpr int kQ = kLook + 1;
        std::array<Entry, kQ> minQ {};
        int qh = 0, qn = 0, pos = 0, notOne = 0;
        int64_t count = 0;
        std::array<double, kLook> avg {};
        std::array<float, kLook> delayL {}, delayR {};
        float hot = 0.0f;


        void clear()
        {
            env = 1.0; qh = 0; qn = 0; pos = 0; count = 0; hot = 0; notOne = 0;
            avg.fill (1.0); sum = kLook;
            delayL.fill (0.0f); delayR.fill (0.0f);
        }
    };
}
