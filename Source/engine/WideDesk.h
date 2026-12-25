#pragma once

// The parts that the wide-band desk has to itself (JUCE-free). GraphiteStrip uses them for that model only.
//
//   wide::bell, lowShelf, highShelf   EQ curves that keep their natural shape right up to the top of the band. The usual
//                                     digital curves are squeezed as they near half the sample rate; these match the
//                                     analog curve at DC, at the band's own frequency and at half the sample rate
//                                     (after M. Vicanek, "Matched Second Order Digital Filters", 2016). They cost the
//                                     same to run, and are only rebuilt when a control moves.
//   wide::Dynamics                    compressor and gate on one gain. The compressor listens to the average (RMS) level
//                                     with a soft knee and an attack that quickens as the sound jumps further over, or to
//                                     peaks with a hard knee. The gate opens in decibels per millisecond, holds, and
//                                     closes a little below where it opened, so it does not chatter. The gain is worked
//                                     out every fourth sample and drawn as a straight line between, which keeps it light.
#include <algorithm>
#include <array>
#include <cmath>

namespace mdaw::wide
{
    using Coefs = std::array<double, 5>;     // b0 b1 b2 a1 a2

    // the digital twin of (n2 s2 + n1 s + n0) / (d2 s2 + d1 s + d0), with s in units of w0 (radians per sample)
    inline Coefs matched (double w0, double n2, double n1, double n0, double d2, double d1, double d0)
    {
        const double pi = 3.14159265358979323846;
        auto gain2 = [&] (double w)
        {
            const double x = (w / w0) * (w / w0), n = n0 - n2 * x, d = d0 - d2 * x;
            return (n * n + n1 * n1 * x) / (d * d + d1 * d1 * x);
        };
        const double p = d1 / (2 * d2), q = d0 / d2, disc = p * p - q, rr = std::exp (-p * w0);
        const double a1 = disc < 0 ? -2 * rr * std::cos (std::min (w0 * std::sqrt (-disc), pi * 0.98))
                                   : -(std::exp ((-p + std::sqrt (disc)) * w0) + std::exp ((-p - std::sqrt (disc)) * w0));
        const double a2 = rr * rr;
        const double s0 = 1 + a1 + a2, s1 = 1 - a1 + a2, A0 = s0 * s0, A1 = s1 * s1, A2 = -4 * a2;
        const double f1 = std::pow (std::sin (w0 / 2), 2), f0 = 1 - f1, f2 = 4 * f0 * f1;
        const double B0 = A0 * gain2 (0), B1 = A1 * gain2 (pi), B2 = (gain2 (w0) * (A0 * f0 + A1 * f1 + A2 * f2) - B0 * f0 - B1 * f1) / f2;
        const double r0 = std::sqrt (B0), r1 = std::sqrt (B1), W = 0.5 * (r0 + r1);
        const double b0 = 0.5 * (W + std::sqrt (std::max (0.0, W * W + B2)));
        return { b0, 0.5 * (r0 - r1), -B2 / (4 * b0), a1, a2 };
    }
    // the exact opposite curve. A cut bell and a lifted high shelf are fitted as the opposite of their mirror image, whose
    // poles stay well inside the band, so the fit holds up to the highest settings
    inline Coefs opposite (const Coefs& c) { return { 1 / c[0], c[3] / c[0], c[4] / c[0], c[1] / c[0], c[2] / c[0] }; }
    inline double radians (double sr, double hz) { return 2 * 3.14159265358979323846 * hz / sr; }
    inline double slope (double A, double s) { return std::sqrt (A) * std::sqrt (std::max (0.05, (A + 1 / A) * (1 / s - 1) + 2)); }
    inline Coefs bell (double sr, double hz, double q, double db)
    {
        if (db < 0) return opposite (bell (sr, hz, q, -db));
        const double A = std::pow (10.0, db / 40.0);
        return matched (radians (sr, hz), 1, A / q, 1, 1, 1 / (A * q), 1);
    }
    // s over 1 gives the shelf a small dip before its lift (and a bump before its cut)
    inline Coefs lowShelf (double sr, double hz, double s, double db)
    {
        const double A = std::pow (10.0, db / 40.0), k = slope (A, s);
        return matched (radians (sr, hz), A, A * k, A * A, A, k, 1);
    }
    inline Coefs highShelf (double sr, double hz, double s, double db)
    {
        if (db > 0) return opposite (highShelf (sr, hz, s, -db));
        const double A = std::pow (10.0, db / 40.0), k = slope (A, s);
        return matched (radians (sr, hz), A * A, A * k, A, 1, k, A);
    }

    class Dynamics
    {
    public:
        struct Settings
        {
            float ratio = 1, threshDb = 0, releaseS = 0.3f;
            bool peak = false, fast = false;
            float gateDb = -80, rangeDb = 20, holdS = 0.02f, gateReleaseS = 0.2f;    // gateDb below -79.5 = no gate
            bool expander = false;
        };
        float compDb = 0, gateDb = 0;        // the most each took off in the last block, for the meters

        void reset() { mean = top = 0; env = shut = 0; g = 1; step = 0; count = 0; held = 0; open = false; gateEnv = 0; }

        void process (float* l, float* r, int n, double sr, const Settings& s)
        {
            const float ms = (float) (4000.0 / sr);                                   // one control step, in milliseconds
            const float kMean = (float) (1.0 - std::exp (-1000.0 / (8.0 * sr)));
            const float amount = s.ratio > 1.0f ? 1.0f - 1.0f / s.ratio : 0.0f, knee = s.peak ? 0.0f : 10.0f;
            const float makeup = std::max (0.0f, -s.threshDb) * amount * 0.5f;        // follows the threshold and ratio
            const float letGo = std::exp (-ms / (1000.0f * std::max (0.05f, s.releaseS)));
            const bool gate = s.gateDb > -79.5f;
            const float under = 2.0f + std::clamp (-s.gateDb, 0.0f, 60.0f) * 0.07f;   // it closes this far below where it opens
            const float opening = 40.0f * ms / (s.fast ? 0.1f : 1.5f), closing = 40.0f * ms / (1000.0f * std::max (0.05f, s.gateReleaseS));
            const float gateFall = std::exp (-ms / 12.0f);
            const int hold = (int) (s.holdS * 1000.0f / ms);
            compDb = gateDb = 0;

            for (int i = 0; i < n; ++i)
            {
                const float x = std::max (l[i] * l[i], r[i] * r[i]);
                mean += (x - mean) * kMean;
                top = std::max (top, x);
                if (++count == 4)
                {
                    count = 0;
                    float total = makeup;
                    if (amount > 0)
                    {
                        const float over = dB (s.peak ? top : 2.0f * mean) - s.threshDb;    // a steady tone reads the same either way
                        const float want = over >= knee * 0.5f ? amount * over
                                         : over <= -knee * 0.5f ? 0.0f : amount * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);
                        if (want > env)
                        {
                            const float tau = s.fast ? 1.0f : std::max (1.0f, 10.0f / (1.0f + 0.35f * (want - env)));
                            env += (want - env) * ms / (tau + ms);
                        }
                        else env = want + (env - want) * letGo;
                        total -= env;
                    }
                    else env = 0;
                    if (gate)
                    {
                        gateEnv = std::max (top, gateEnv * gateFall);
                        const float e = dB (gateEnv);
                        if (e >= s.gateDb) { open = true; held = hold; }
                        else if (e < s.gateDb - under) { if (held > 0) --held; else open = false; }
                        const float want = open ? 0.0f : s.expander ? std::min (s.rangeDb, s.gateDb - e) : s.rangeDb;
                        shut = want < shut ? std::max (want, shut - opening) : std::min (want, shut + closing);
                    }
                    else { shut = 0; open = false; }
                    total -= shut;
                    step = (std::exp (0.115129255f * total) - g) * 0.25f;
                    top = 0;
                    compDb = std::max (compDb, env); gateDb = std::max (gateDb, shut);
                }
                g += step;
                l[i] *= g; r[i] *= g;
            }
        }

    private:
        static float dB (float squared) { return squared > 1e-18f ? 4.34294482f * std::log (squared) : -180.0f; }
        float mean = 0, top = 0, env = 0, shut = 0, g = 1, step = 0, gateEnv = 0;
        int count = 0, held = 0;
        bool open = false;
    };
}
