#pragma once

// Modular DAW by Umberfield Audio: the wide-band desk's stereo bus compressor (JUCE-free). It has the stepped controls
// of the classic British console bus compressor, on a cleaner path than the Graphite one:
//   THRESHOLD, MAKEUP       makeup goes from -5 to +15 dB
//   RATIO                   2, 4 or 10 to 1. The knee narrows as the ratio goes up: 8, 4 and 1 dB
//   ATTACK                  0.1, 0.3, 1, 3, 10 or 30 ms
//   RELEASE                 0.1, 0.3, 0.6 or 1.2 s, or Auto: quick after a single peak, slow after a long loud passage
//   MIX                     parallel compression (100% = all compressed)
//   LOW CUT                 off, 60, 90 or 150 Hz: takes the lows out of what it listens to, never out of the mix, so
//                           the kick and bass don't pull everything down (an addition of ours)
// It holds for 12 ms before it lets go, so the gain does not ripple along with a bass note: that keeps the lows clean.
// Out, or on a desk that doesn't have it, the mix passes through untouched, to the bit. Switching it fades over 10 ms.
#include "GraphiteE.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace mdaw
{
    class NineBusComp final : public Processor
    {
    public:
        static constexpr float kRatios[]   = { 2.0f, 4.0f, 10.0f };
        static constexpr float kKneeDb[]   = { 8.0f, 4.0f, 1.0f };
        static constexpr float kAttackMs[] = { 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f };
        static constexpr float kReleaseS[] = { 0.1f, 0.3f, 0.6f, 1.2f, -1.0f };   // -1 = Auto
        static constexpr float kLowCutHz[] = { 0.0f, 60.0f, 90.0f, 150.0f };

        std::atomic<bool>  in { false };
        std::atomic<bool>  fitted { true };      // the console clears it on the desks that don't have this compressor
        bool running() const { return in.load() && fitted.load(); }
        std::atomic<float> threshDb { 0.0f };    // -20 .. +10
        std::atomic<int>   ratio { 1 }, attack { 4 }, release { 4 }, lowCut { 0 };   // indexes into the tables above
        std::atomic<float> makeupDb { 0.0f };    // -5 .. +15
        std::atomic<float> mix { 1.0f };         // 0 .. 1
        std::atomic<float> grDb { 0.0f };        // meter

        template <typename V> void visit (V&& v)
        {
            v ("in", in); v ("thresh", threshDb); v ("ratio", ratio); v ("attack", attack); v ("release", release);
            v ("makeup", makeupDb); v ("mix", mix); v ("lowCut", lowCut);
        }
        void setDefaults() { in = false; threshDb = 0; ratio = 1; attack = 4; release = 4; lowCut = 0; makeupDb = 0; mix = 1; }

        void prepare (double sampleRate, int) override
        {
            sr = sampleRate;
            on = running() ? 1.0f : 0.0f; mk = dbToGain (makeupDb.load()); wet = std::clamp (mix.load(), 0.0f, 1.0f);
            clear();
        }

        void process (const StereoBuf* i, StereoBuf* o, int n) override
        {
            float* l = o[0].l; float* r = o[0].r;
            for (int k = 0; k < n; ++k) { l[k] = i[0].l[k]; r[k] = i[0].r[k]; }
            const float want = running() ? 1.0f : 0.0f;
            if (want == 0.0f && on == 0.0f) { if (! idle) clear(); grDb.store (0); return; }
            idle = false;

            const int rt = std::clamp (ratio.load(), 0, 2), cut = std::clamp (lowCut.load(), 0, 3);
            const float th = threshDb.load(), amount = 1.0f - 1.0f / kRatios[rt], knee = kKneeDb[rt];
            const float at = (float) (1.0 - coeffFor (kAttackMs[std::clamp (attack.load(), 0, 5)], sr));
            const float relS = kReleaseS[std::clamp (release.load(), 0, 4)];
            const bool automatic = relS < 0;
            const float rel = (float) coeffFor (automatic ? 90.0 : 1000.0 * relS, sr);
            const float charge = (float) (1.0 - coeffFor (900.0, sr)), relSlow = (float) coeffFor (1800.0, sr);
            const int hold = (int) (0.012 * sr);
            if (cut != lastCut) { lastCut = cut; if (cut > 0) ear.highPass (sr, kLowCutHz[cut], 0.707); else ear.setIdentity(); }
            const float mk1 = dbToGain (makeupDb.load()), wet1 = std::clamp (mix.load(), 0.0f, 1.0f);
            const float dMk = (mk1 - mk) / (float) n, dWet = (wet1 - wet) / (float) n, fade = (float) (1.0 / (0.01 * sr));

            float most = 0;
            for (int k = 0; k < n; ++k)
            {
                mk += dMk; wet += dWet;
                on = want > on ? std::min (want, on + fade) : std::max (want, on - fade);
                const float hl = cut > 0 ? ear.tickL (l[k]) : l[k], hr = cut > 0 ? ear.tickR (r[k]) : r[k];
                const float over = fastToDb (std::max (std::abs (hl), std::abs (hr))) - th;
                const float ask = over >= knee * 0.5f ? amount * over
                                : over <= -knee * 0.5f ? 0.0f : amount * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);
                if (ask > env) { env += (ask - env) * at; left = hold; }
                else if (left > 0) --left;
                else
                {
                    const float rest = automatic ? std::max (ask, slow * 0.8f) : ask;   // Auto lets go quickly only this far
                    if (env > rest) env = rest + (env - rest) * rel;
                }
                slow = env > slow ? slow + (env - slow) * charge : slow * relSlow;
                const float g = 1.0f + (fastFromDb (-env) * mk - 1.0f) * wet * on;
                l[k] *= g; r[k] *= g;
                most = std::max (most, env * on);
            }
            mk = mk1; wet = wet1;
            grDb.store (most);
        }

    private:
        double sr = 48000.0;
        float env = 0, slow = 0, on = 0, mk = 1, wet = 1;
        int left = 0, lastCut = -1;
        bool idle = false;
        Biquad ear;     // the low cut on what it listens to

        void clear() { env = slow = 0; left = 0; lastCut = -1; ear.reset(); idle = true; }
    };
}
