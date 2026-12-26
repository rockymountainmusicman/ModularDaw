#pragma once
// Bookends (Umberto, December 26: "Perhaps this configuration could be the secret to our sound"): the two stages of the
// full pedal in TremGem and MagVibe, as they are there, put around the whole mix.
//   - at the input of every track (channels and instruments, not buses): the MOSFET booster with its fixed 5k resistor
//     (StrikerDsp.h), brought back to the track's own level, so it adds only its colour;
//   - at the end of the master, after the master fader, which works as the volume knob in front of it: the Fetzer Valve
//     JFET stage (VibeStage.h), fed the same small signal as in the pedal at 0 dB, so it stays clean until pushed.
// One switch turns both on or off, with a short crossfade. It is off unless switched on, and off it is a plain wire,
// so a song saved before sounds the same. Both stages are alias-suppressed without oversampling (second-order ADAA),
// which leaves about one sample of delay; every track gets the same, so tracks stay lined up with each other.
// A track that has been silent for a while skips the booster, so a big empty session costs nothing extra.
#include "Graph.h"
#include "Adaa.h"
#include "StrikerDsp.h"
#include "VibeStage.h"
#include <atomic>
#include <cmath>

namespace mdaw::bookends
{
    inline striker::Params fixedBooster() { striker::Params p; p.boost = 0.0; p.match = false; return p; }   // 0 = the 5k resistor

    // the switch and the crossfade both kinds share
    struct Fade
    {
        double sr = 48000.0;
        float w = 0.0f, step = 0.0f;
        void prepare (double rate) { sr = rate; step = (float) (1.0 / (0.03 * rate)); }
        // true while any of the stage is heard; starting says it has just begun to come in
        bool advance (bool on, bool& starting)
        {
            starting = on && w <= 0.0f;
            return on || w > 0.0f;
        }
        float next (bool on) { w = on ? std::min (1.0f, w + step) : std::max (0.0f, w - step); return w; }
    };

    // the booster at a track's input: l and r in place
    class TrackBoost
    {
    public:
        void prepare (double rate) { fade.prepare (rate); sr = rate; reset(); }

        void run (float* l, float* r, int n, bool on)
        {
            bool starting = false;
            if (! fade.advance (on, starting)) return;   // off: a plain wire
            if (starting) reset();
            float peak = 0.0f;
            for (int i = 0; i < n; ++i) peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
            if (peak < 1.0e-7f && fade.w >= 1.0f && on)
            {
                if (quiet > sr * 0.5) return;            // silent for half a second: nothing to colour, and the stage has rung out
                quiet += n;
            }
            else quiet = 0;
            const auto bp = fixedBooster();
            double swing = 0.0;
            float* ch[2] = { l, r };
            for (int i = 0; i < n; ++i)
            {
                const float w = fade.next (on);
                for (int c = 0; c < 2; ++c)
                {
                    const double x = std::isfinite ((double) ch[c][i]) ? std::clamp ((double) ch[c][i], -16.0, 16.0) : 0.0;
                    const double wet = booster[c].process (x, bp, swing) * unity;
                    const double dry = dryMatch[c].process (x);
                    ch[c][i] = (float) (dry + (wet - dry) * w);
                }
            }
        }

    private:
        void reset()
        {
            const auto bp = fixedBooster();
            for (int c = 0; c < 2; ++c) { booster[c].restart(); booster[c].prepare (sr, bp); booster[c].setLevel (bp); dryMatch[c].reset(); }
            unity = 1.0 / std::max (1.0e-3, booster[0].gain());
            quiet = 0;
        }

        Fade fade;
        double sr = 48000.0, unity = 1.0, quiet = 0;
        striker::Channel booster[2];
        ufx::adaa::LinearMatch dryMatch[2];   // the dry path gets the same tiny delay, so the crossfade does not comb
    };

    // the Fetzer Valve after the master fader
    class MasterFetzer final : public Processor
    {
    public:
        const std::atomic<bool>* on = nullptr;

        void prepare (double rate, int) override
        {
            fade.prepare (rate);
            dcPole = std::exp (-2.0 * 3.14159265358979323846 * 5.0 / rate);
            reset();
        }

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            const bool now = on != nullptr && on->load();
            bool starting = false;
            float* ch[2] = { out[0].l, out[0].r };
            const float* src[2] = { in[0].l, in[0].r };
            if (! fade.advance (now, starting))
            {
                for (int c = 0; c < 2; ++c) if (ch[c] != src[c]) std::copy (src[c], src[c] + n, ch[c]);
                return;
            }
            if (starting) reset();
            for (int i = 0; i < n; ++i)
            {
                const float w = fade.next (now);
                for (int c = 0; c < 2; ++c)
                {
                    const double x = std::isfinite ((double) src[c][i]) ? std::clamp ((double) src[c][i], -16.0, 16.0) : 0.0;
                    // the JFET turns the signal over, so it is fed upside down and comes out upright
                    const double drain = comp[c].process (jfet[c].process (-x * volume, magvibe::fetzer::drain)) - idle;
                    dcY[c] = dcPole * (dcY[c] + drain - dcX[c]); dcX[c] = drain;   // the output capacitor
                    const double dry = dryMatch[c].process (x);
                    ch[c][i] = (float) (dry + (dcY[c] - dry) * w);
                }
            }
        }

    private:
        void reset()
        {
            idle = magvibe::fetzer::drain (0.0);
            const double jfetGain = (magvibe::fetzer::drain (-0.001) - magvibe::fetzer::drain (0.001)) / 0.002;
            volume = 1.0 / jfetGain;   // as loud out as in, for a signal small enough to stay clean
            for (int c = 0; c < 2; ++c) { jfet[c].reset (magvibe::fetzer::drain); comp[c].reset (idle); dryMatch[c].reset(); dcX[c] = dcY[c] = 0.0; }
        }

        Fade fade;
        double idle = 0.0, volume = 1.0, dcPole = 0.999, dcX[2] {}, dcY[2] {};
        ufx::adaa::QuadAdaa2 jfet[2];
        ufx::adaa::Compensator comp[2];
        ufx::adaa::LinearMatch dryMatch[2];
    };
}
