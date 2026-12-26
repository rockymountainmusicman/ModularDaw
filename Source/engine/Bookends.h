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
// Push (Umberto, December 26: "That's something Rupert Neve would do"): drives both stages harder, by the same amount
// taken off again after each, and a slow loudness match holds each stage as loud out as in, so only the colour grows.
// At 0 dB of Push both stages run exactly as before Push was added.
// Where (Umberto, December 26: "the only way we could really test it is if we put both of them on the main output"):
// 0 = split as above; 1 = the booster moves from the tracks to the main output, right in front of the Fetzer, so the
// whole pair sits after the master fader as one stage.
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

    // Push: how much harder both stages are driven (dB), the steps the key goes through
    inline constexpr float kPushSteps[] = { 0.0f, 6.0f, 12.0f, 18.0f };
    inline constexpr float kMaxPush = 18.0f;

    // the drive Push asks for, gliding there over a block so a change does not click
    struct Drive
    {
        double now = 1.0, step = 0.0;
        // true while there is any push (or it is still gliding back to none)
        bool begin (const std::atomic<float>* db, int n)
        {
            const double target = db == nullptr ? 1.0 : std::pow (10.0, std::clamp ((double) db->load(), 0.0, (double) kMaxPush) / 20.0);
            step = (target - now) / std::max (1, n);
            return target != 1.0 || now != 1.0;
        }
        double next() { now += step; return now; }
        void end (const std::atomic<float>* db)   // land exactly on the target, so 0 dB is exactly 1
        {
            now = db == nullptr ? 1.0 : std::pow (10.0, std::clamp ((double) db->load(), 0.0, (double) kMaxPush) / 20.0);
        }
    };

    // the loudness match: a slow follower of how loud the stage is in and out (both channels together), and the gain
    // that evens them, within 6 dB either way
    struct Match
    {
        double inPow = 0.0, outPow = 0.0, gain = 1.0, a = 0.0, ga = 0.0;
        void prepare (double sr) { a = 1.0 - std::exp (-1.0 / (0.6 * sr)); ga = 1.0 - std::exp (-1.0 / (0.08 * sr)); reset(); }
        void reset() { inPow = outPow = 0.0; gain = 1.0; }
        double next (double in2, double out2)
        {
            inPow += (in2 - inPow) * a; outPow += (out2 - outPow) * a;
            const double t = (inPow > 1.0e-12 && outPow > 1.0e-12) ? std::clamp (std::sqrt (inPow / outPow), 0.5, 2.0) : gain;
            gain += (t - gain) * ga;
            return gain;
        }
    };

    // the booster at a track's input: l and r in place
    class TrackBoost
    {
    public:
        const std::atomic<float>* pushDb = nullptr;   // Push (dB); null or 0: as before

        void prepare (double rate) { fade.prepare (rate); match.prepare (rate); sr = rate; reset(); }
        bool fading() const { return fade.w > 0.0f; }   // still heard, coming in or going out

        void run (float* l, float* r, int n, bool on)
        {
            bool starting = false;
            if (! fade.advance (on, starting)) return;   // off: a plain wire
            if (starting)
            {
                reset();
                // the dry path starts where the signal is, not at zero, or switching on clicks
                dryMatch[0].reset (std::isfinite (l[0]) ? (double) l[0] : 0.0);
                dryMatch[1].reset (std::isfinite (r[0]) ? (double) r[0] : 0.0);
            }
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
            if (! drive.begin (pushDb, n))
            {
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
                match.reset();
                return;
            }
            for (int i = 0; i < n; ++i)   // pushed: harder in, as much less out, and the loudness held even
            {
                const float w = fade.next (on);
                const double g = drive.next();
                double wet[2], dry[2];
                for (int c = 0; c < 2; ++c)
                {
                    const double x = std::isfinite ((double) ch[c][i]) ? std::clamp ((double) ch[c][i], -16.0, 16.0) : 0.0;
                    wet[c] = booster[c].process (x * g, bp, swing) * unity / g;
                    dry[c] = dryMatch[c].process (x);
                }
                const double m = match.next (dry[0] * dry[0] + dry[1] * dry[1], wet[0] * wet[0] + wet[1] * wet[1]);
                for (int c = 0; c < 2; ++c) ch[c][i] = (float) (dry[c] + (wet[c] * m - dry[c]) * w);
            }
            drive.end (pushDb);
        }

    private:
        void reset()
        {
            const auto bp = fixedBooster();
            for (int c = 0; c < 2; ++c) { booster[c].restart(); booster[c].prepare (sr, bp); booster[c].setLevel (bp); dryMatch[c].reset(); }
            unity = 1.0 / std::max (1.0e-3, booster[0].gain());
            quiet = 0;
            match.reset();
        }

        Fade fade;
        Drive drive;
        Match match;
        double sr = 48000.0, unity = 1.0, quiet = 0;
        striker::Channel booster[2];
        ufx::adaa::LinearMatch dryMatch[2];   // the dry path gets the same tiny delay, so the crossfade does not comb
    };

    // the Fetzer Valve after the master fader
    class MasterFetzer final : public Processor
    {
    public:
        const std::atomic<bool>* on = nullptr;
        const std::atomic<float>* pushDb = nullptr;   // Push (dB); null or 0: as before
        const std::atomic<int>* where = nullptr;      // 1: the booster runs here too, in front of the Fetzer

        void prepare (double rate, int) override
        {
            fade.prepare (rate);
            match.prepare (rate);
            pre.pushDb = pushDb;
            pre.prepare (rate);
            dcPole = std::exp (-2.0 * 3.14159265358979323846 * 5.0 / rate);
            reset();
        }

        void process (const StereoBuf* in, StereoBuf* out, int n) override
        {
            const bool now = on != nullptr && on->load();
            bool starting = false;
            float* ch[2] = { out[0].l, out[0].r };
            const float* src[2] = { in[0].l, in[0].r };
            // the pair together: the booster first, in place on the output, and the Fetzer then reads it from there
            pre.pushDb = pushDb;
            const bool together = now && where != nullptr && where->load() == 1;
            if (together || preHeard)
            {
                for (int c = 0; c < 2; ++c) if (ch[c] != src[c]) std::copy (src[c], src[c] + n, ch[c]);
                pre.run (ch[0], ch[1], n, together);
                preHeard = together || pre.fading();
                src[0] = ch[0]; src[1] = ch[1];
            }
            if (! fade.advance (now, starting))
            {
                for (int c = 0; c < 2; ++c) if (ch[c] != src[c]) std::copy (src[c], src[c] + n, ch[c]);
                return;
            }
            if (starting)
            {
                reset();
                for (int c = 0; c < 2; ++c) dryMatch[c].reset (std::isfinite (src[c][0]) ? (double) src[c][0] : 0.0);   // no click
            }
            if (! drive.begin (pushDb, n))
            {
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
                match.reset();
                return;
            }
            for (int i = 0; i < n; ++i)   // pushed: the master fed harder into the JFET, as much less out, loudness held even
            {
                const float w = fade.next (now);
                const double g = drive.next();
                double wet[2], dry[2];
                for (int c = 0; c < 2; ++c)
                {
                    const double x = std::isfinite ((double) src[c][i]) ? std::clamp ((double) src[c][i], -16.0, 16.0) : 0.0;
                    const double drain = comp[c].process (jfet[c].process (-x * volume * g, magvibe::fetzer::drain)) - idle;
                    dcY[c] = dcPole * (dcY[c] + drain - dcX[c]); dcX[c] = drain;
                    wet[c] = dcY[c] / g;
                    dry[c] = dryMatch[c].process (x);
                }
                const double m = match.next (dry[0] * dry[0] + dry[1] * dry[1], wet[0] * wet[0] + wet[1] * wet[1]);
                for (int c = 0; c < 2; ++c) ch[c][i] = (float) (dry[c] + (wet[c] * m - dry[c]) * w);
            }
            drive.end (pushDb);
        }

    private:
        void reset()
        {
            idle = magvibe::fetzer::drain (0.0);
            const double jfetGain = (magvibe::fetzer::drain (-0.001) - magvibe::fetzer::drain (0.001)) / 0.002;
            volume = 1.0 / jfetGain;   // as loud out as in, for a signal small enough to stay clean
            for (int c = 0; c < 2; ++c) { jfet[c].reset (magvibe::fetzer::drain); comp[c].reset (idle); dryMatch[c].reset(); dcX[c] = dcY[c] = 0.0; }
            match.reset();
        }

        Fade fade;
        Drive drive;
        Match match;
        TrackBoost pre;            // the booster, when the pair sits together here
        bool preHeard = false;
        double idle = 0.0, volume = 1.0, dcPole = 0.999, dcX[2] {}, dcY[2] {};
        ufx::adaa::QuadAdaa2 jfet[2];
        ufx::adaa::Compensator comp[2];
        ufx::adaa::LinearMatch dryMatch[2];
    };
}
