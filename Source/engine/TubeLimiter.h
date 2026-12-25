#pragma once

// Modular DAW by uFx Audio: the tube desk's stereo bus limiter (JUCE-free). An original design in the style of the
// American tube limiting amplifiers that broadcasters and studios used in the 1950s. The bias of the input tubes sets the
// gain, and a rectifier on the OUTPUT sets the bias, so it corrects itself: soft into its work, and never abrupt.
//   INPUT      how hard the mix goes in. There is no threshold control: turning this up is what makes it work
//   OUTPUT     the level after it
//   LIMIT      off: 2 to 1, the way the studio ran them. On: a firm limiter
//   RECOVERY   Single: lets go in a third of a second. Dual: a second, slower circuit holds on for about two seconds after
//              sustained loud passages, and still lets go quickly after a single peak
//   MIX        parallel compression: the dry mix blended with the limited one (100% = all limited)
// The attack is fixed at 0.6 ms. The single-ended output tube adds a little second harmonic, more as the limiter works
// harder. Out, the mix passes through untouched, to the bit; switching it in or out fades over 10 ms.
#include "GraphiteE.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace mdaw
{
    class TubeLimiter final : public Processor
    {
    public:
        static constexpr float kThreshDb = -18.0f;      // 0 VU
        static constexpr float kKneeDb = 10.0f;
        static constexpr double kAttackMs = 0.6, kSingleMs = 330.0, kDualMs = 2000.0, kChargeMs = 1500.0;

        std::atomic<bool>  in { false };
        std::atomic<bool>  fitted { true };      // the console clears it on the other desks, which don't have this limiter
        bool running() const { return in.load() && fitted.load(); }
        std::atomic<float> inputDb { 0.0f };     // -10 .. +20
        std::atomic<float> outputDb { 0.0f };    // -20 .. +10
        std::atomic<bool>  limit { false };
        std::atomic<bool>  dual { true };
        std::atomic<float> mix { 1.0f };         // 0 .. 1
        std::atomic<float> grDb { 0.0f };        // meter

        template <typename V> void visit (V&& v)
        {
            v ("in", in); v ("input", inputDb); v ("output", outputDb); v ("limit", limit); v ("dual", dual); v ("mix", mix);
        }

        void setDefaults() { in = false; inputDb = 0; outputDb = 0; limit = false; dual = true; mix = 1; }

        void prepare (double sampleRate, int) override
        {
            sr = sampleRate;
            on = running() ? 1.0f : 0.0f; pull = limit.load() ? kLimit : kEasy;
            preG = dbToGain (inputDb.load()); postG = dbToGain (outputDb.load()); wet = std::clamp (mix.load(), 0.0f, 1.0f);
            clear();
        }

        void process (const StereoBuf* i, StereoBuf* o, int n) override
        {
            float* l = o[0].l; float* r = o[0].r;
            for (int k = 0; k < n; ++k) { l[k] = i[0].l[k]; r[k] = i[0].r[k]; }
            const float want = running() ? 1.0f : 0.0f;
            if (want == 0.0f && on == 0.0f) { if (! idle) clear(); grDb.store (0); return; }
            idle = false;

            const float pre1 = dbToGain (inputDb.load()), post1 = dbToGain (outputDb.load()), wet1 = std::clamp (mix.load(), 0.0f, 1.0f);
            const float dPre = (pre1 - preG) / (float) n, dPost = (post1 - postG) / (float) n, dWet = (wet1 - wet) / (float) n;
            const float fade = (float) (1.0 / (0.01 * sr));
            const float pullTo = limit.load() ? kLimit : kEasy, glide = (float) (1.0 - coeffFor (30.0, sr));
            const bool slowToo = dual.load();
            const float at = (float) (1.0 - coeffFor (kAttackMs, sr)), rel = (float) coeffFor (kSingleMs, sr);
            const float charge = (float) (1.0 - coeffFor (kChargeMs, sr)), relSlow = (float) coeffFor (kDualMs, sr);
            const float dc = (float) (1.0 - std::exp (-2.0 * kPi * 5.0 / sr));

            float most = 0;
            for (int k = 0; k < n; ++k)
            {
                preG += dPre; postG += dPost; wet += dWet;
                on = want > on ? std::min (want, on + fade) : std::max (want, on - fade);

                pull += (pullTo - pull) * glide;

                // the bias the rectifier asks for, from the last sample out of the gain tubes
                const float over = fastToDb (last) - kThreshDb;
                const float ask = pull * (over >= kKneeDb * 0.5f ? over : over <= -kKneeDb * 0.5f ? 0.0f
                                          : (over + kKneeDb * 0.5f) * (over + kKneeDb * 0.5f) / (2.0f * kKneeDb));
                const float hold = slowToo ? slow * 0.85f : 0.0f;      // Dual: it lets go only this far
                if (ask > env) env += (ask - env) * at;
                else if (env >= hold) env = std::max ({ ask, hold, env * rel });
                else env += (hold - env) * glide;                      // Dual just switched in: eased up to it
                slow = env > slow ? slow + (env - slow) * charge : slow * relSlow;

                const float g = fastFromDb (-env) * preG;
                const float vl = l[k] * g, vr = r[k] * g;
                last = std::max (std::abs (vl), std::abs (vr));

                // the output tube: a second harmonic that grows with the bias, its DC taken out, and rounded peaks
                const float a = 0.03f + 0.004f * std::min (env, 12.0f);
                const float sl = vl + (float) shapeL.process (vl), srr = vr + (float) shapeR.process (vr);
                const float yl = sl + a * sl * sl, yr = srr + a * srr * srr;
                dcL += (yl - dcL) * dc; dcR += (yr - dcR) * dc;

                const float w = wet * on;
                l[k] += ((yl - dcL) * postG - l[k]) * w;
                r[k] += ((yr - dcR) * postG - r[k]) * w;
                most = std::max (most, env * on);
            }
            preG = pre1; postG = post1; wet = wet1;
            grDb.store (most);
        }

    private:
        double sr = 48000.0;
        float env = 0, slow = 0, last = 0, on = 0, preG = 1, postG = 1, wet = 1, dcL = 0, dcR = 0;
        // how much bias each dB over the threshold (at the output) makes: 1 gives 2 to 1, 9 gives 10 to 1
        static constexpr float kEasy = 1.0f, kLimit = 9.0f;
        float pull = kEasy;
        bool idle = false;
        ufx::adaa::Shaper<DriveResidual> shapeL, shapeR;

        void clear()
        {
            env = slow = last = dcL = dcR = 0;
            for (auto* s : { &shapeL, &shapeR }) { s->curve.k = 0.12; s->curveChanged(); s->reset(); }
            idle = true;
        }
    };
}
