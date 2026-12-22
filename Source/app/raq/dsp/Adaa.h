// Every uFx effect keeps an identical copy of this file beside its DSP (so each standalone plugin builds on its own);
// the guard below, not #pragma once, lets several copies meet in one build (TheWorkshop) without clashing.
#ifndef UFX_ADAA_H_INCLUDED
#define UFX_ADAA_H_INCLUDED
// ---------------------------------------------------------------------------
//  Adaa.h  -  alias suppression for waveshapers WITHOUT oversampling
//
//  JUCE-free, header-only, shared by every uFx effect.
//
//  A static curve y = f(x) applied sample by sample makes harmonics above Nyquist, and they fold back down as
//  inharmonic aliasing. Oversampling hides that by running the curve at 2x-8x and filtering, at 2x-8x the CPU and
//  with added latency.
//
//  Antiderivative anti-aliasing (ADAA) instead treats the input as a continuous signal between samples and outputs
//  the curve's average over the last two samples under a triangular window: the curve followed by a smooth low-pass
//  applied in CONTINUOUS time, before sampling, so most of what would have folded back never forms. This is
//  second-order ADAA (Parker, Zavalishin, Le Bivic 2016); it needs F1 and F2, the first and second antiderivatives
//  of the curve, and is written out in Adaa2 below.
//
//  Measured on tanh at 48 kHz this suppresses aliasing about as well as, or better than, 4x oversampling (see
//  tests/AdaaTest.cpp), for one evaluation of F1 and F2 per sample and no added latency. Near-equal inputs make the
//  quotients ill-conditioned; the exact limits are used there.
//
//  Side effect: in the linear region second-order ADAA is the FIR (1 + 4 z^-1 + z^-2) / 6: one sample of delay and
//  a roll-off (-3.5 dB at fs/4). Compensator undoes the roll-off exactly: that FIR has the zeros -a and -1/a with
//  a = 2 - sqrt 3, so its magnitude is |1 + a z^-1|^2 / (6 a), and 6 a / (1 + a z^-1)^2 is a stable, causal,
//  zero-latency filter with exactly the inverse magnitude. The pair is flat, with about 0.6 samples of delay at low
//  frequencies. Shaper applies both; LinearMatch puts a dry or parallel path through the same pair so dry/wet mixes
//  stay in phase.
//
//  Curves provide f (the curve), F1 (its antiderivative) and F2 (the antiderivative of F1). Closed forms are given
//  for the curves the uFx effects use; for curves without one (diode networks, tube curves), TableCurve integrates
//  f once and interpolates F1 and F2.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <vector>

namespace ufx::adaa
{
    constexpr double kLn2 = 0.69314718055994530942;
    constexpr double kPi2Over12 = 0.82246703342411321824;   // pi^2 / 12

    // ln cosh x (antiderivative of tanh), safe for large |x|
    inline double logCosh (double x)
    {
        const double a = std::abs (x);
        return a + std::log1p (std::exp (-2.0 * a)) - kLn2;
    }

    // dilogarithm Li2(z) for z in [-1, 0]
    inline double li2Neg (double z)
    {
        if (z > -0.5)
        {
            double s = 0.0, p = z;
            for (int k = 1; k < 64 && std::abs (p) > 1.0e-17; ++k) { s += p / ((double) k * k); p *= z; }
            return s;
        }
        const double w = z / (z - 1.0);          // in (0, 0.5]
        double s = 0.0, p = w;
        for (int k = 1; k < 64 && p > 1.0e-17; ++k) { s += p / ((double) k * k); p *= w; }
        const double l = std::log1p (-z);
        return -s - 0.5 * l * l;
    }

    // integral from 0 to x of ln cosh (second antiderivative of tanh); odd
    inline double logCoshIntegral (double x)
    {
        const double a = std::abs (x);
        const double e = std::exp (-2.0 * a);
        const double li = e < 1.0e-16 ? -e : li2Neg (-e);
        const double v = 0.5 * a * a - a * kLn2 + 0.5 * (li + kPi2Over12);
        return x < 0.0 ? -v : v;
    }

    // ------------------------------------------------------------------ the core
    // Second-order ADAA around a curve (curves provide f, F1, F2): the input is joined up by straight lines and the
    // curve is averaged along them under a triangular window two samples wide. Each segment from a to b contributes
    //     falling weight (1 - t):  (F2(b) - F2(a)) / d^2 - F1(a) / d
    //     rising  weight t:        F1(b) / d - (F2(b) - F2(a)) / d^2,          d = b - a,
    // and y[n] = rising (x[n-2] -> x[n-1]) + falling (x[n-1] -> x[n]). For a straight line f(x) = x this is the FIR
    // (1 + 4 z^-1 + z^-2) / 6. When d is tiny the quotients are ill-conditioned and the two-point limits
    // f (a + d/3) / 2 and f (a + 2d/3) / 2 (exact for any straight line) are used instead.
    struct Adaa2
    {
        double x1 = 0.0, F1x1 = 0.0, F2x1 = 0.0, rising1 = 0.0;

        // start (or restart) as if the input had been x0 for ever
        template <class Curve> void reset (const Curve& c, double x0 = 0.0)
        {
            x1 = x0; F1x1 = c.F1 (x0); F2x1 = c.F2 (x0); rising1 = 0.5 * c.f (x0);
        }

        // the curve's shape changed (a knob moved): recompute what was cached from the old curve
        template <class Curve> void reprime (const Curve& c)
        {
            F1x1 = c.F1 (x1); F2x1 = c.F2 (x1); rising1 = 0.5 * c.f (x1);
        }

        template <class Curve> double process (double x, const Curve& c)
        {
            const double F1x = c.F1 (x), F2x = c.F2 (x), d = x - x1;
            double falling, rising;
            if (std::abs (d) > 1.0e-3 * (1.0 + std::abs (x) + std::abs (x1)))
            {
                const double q = (F2x - F2x1) / (d * d);
                falling = q - F1x1 / d;
                rising  = F1x / d - q;
            }
            else
            {
                falling = 0.5 * c.f (x1 + d / 3.0);
                rising  = 0.5 * c.f (x1 + 2.0 * d / 3.0);
            }
            const double y = rising1 + falling;
            x1 = x; F1x1 = F1x; F2x1 = F2x; rising1 = rising;
            return y;
        }
    };

    // exact inverse of the roll-off ADAA2 leaves in the linear region: 6a / (1 + a z^-1)^2. Zero latency.
    struct Compensator
    {
        static constexpr double a = 0.26794919243112270647;     // 2 - sqrt 3
        double z1 = 0.0, z2 = 0.0;
        void reset (double v = 0.0) { z1 = z2 = v; }
        double process (double x)
        {
            const double y = 6.0 * a * x - 2.0 * a * z1 - a * a * z2;
            z2 = z1; z1 = y;
            return y;
        }
    };

    // A dry or parallel path through the same linear response as a compensated Shaper (flat magnitude, ~0.6 samples
    // of delay), so mixing the two does not comb.
    struct LinearMatch
    {
        double x1 = 0.0, x2 = 0.0;
        Compensator comp;
        void reset (double v = 0.0) { x1 = x2 = v; comp.reset (v); }
        double process (double x)
        {
            const double y = (x + 4.0 * x1 + x2) / 6.0;
            x2 = x1; x1 = x;
            return comp.process (y);
        }
    };

    // Drop-in for  y = curve.f (x),  alias-suppressed. With compensate = false the gentle ADAA roll-off stays (fine
    // inside a circuit that has its own low-pass afterwards); the linear response is then exactly one sample of delay.
    template <class Curve>
    struct Shaper
    {
        Curve curve {};
        Adaa2 adaa;
        Compensator comp;
        bool compensate = true;

        Shaper() = default;
        Shaper (const Curve& c) : curve (c) { reset(); }

        void reset (double x0 = 0.0) { adaa.reset (curve, x0); comp.reset (curve.f (x0)); }
        void curveChanged() { adaa.reprime (curve); }
        double process (double x)
        {
            const double y = adaa.process (x, curve);
            return compensate ? comp.process (y) : y;
        }
    };

    // ------------------------------------------------------------------ curves (closed form)
    // tanh x
    struct Tanh
    {
        double f  (double x) const { return std::tanh (x); }
        double F1 (double x) const { return logCosh (x); }
        double F2 (double x) const { return logCoshIntegral (x); }
    };

    // L tanh (x / L): a soft limit at +-L (supply rails, op-amp outputs)
    struct SoftLimit
    {
        double L = 1.0;
        double f  (double x) const { return L * std::tanh (x / L); }
        double F1 (double x) const { return L * L * logCosh (x / L); }
        double F2 (double x) const { return L * L * L * logCoshIntegral (x / L); }
    };

    // x >= 0 ? P tanh (x / P) : N tanh (x / N): different headroom each way (even harmonics)
    struct AsymSoftLimit
    {
        double P = 1.0, N = 1.0;
        double f  (double x) const { return x >= 0.0 ? P * std::tanh (x / P) : N * std::tanh (x / N); }
        double F1 (double x) const { return x >= 0.0 ? P * P * logCosh (x / P) : N * N * logCosh (x / N); }
        double F2 (double x) const { return x >= 0.0 ? P * P * P * logCoshIntegral (x / P) : N * N * N * logCoshIntegral (x / N); }
    };

    // clean up to knee * L, then a tanh knee towards the limit L (TheG7 op-amps, TheDarkOne output stage)
    struct KneeLimit
    {
        double L = 1.0, knee = 0.8;
        double f (double x) const
        {
            const double a = std::abs (x) / L;
            if (a <= knee) return x;
            return std::copysign ((knee + (1.0 - knee) * std::tanh ((a - knee) / (1.0 - knee))) * L, x);
        }
        double F1 (double x) const
        {
            const double ax = std::abs (x), k = knee * L;
            if (ax <= k) return 0.5 * x * x;
            const double w = (1.0 - knee) * L, d = ax - k;
            return 0.5 * k * k + k * d + w * w * logCosh (d / w);
        }
        double F2 (double x) const
        {
            const double ax = std::abs (x), k = knee * L;
            double v;
            if (ax <= k) v = ax * ax * ax / 6.0;
            else
            {
                const double w = (1.0 - knee) * L, d = ax - k;
                v = k * k * k / 6.0 + 0.5 * k * k * d + 0.5 * k * d * d + w * w * w * logCoshIntegral (d / w);
            }
            return x < 0.0 ? -v : v;
        }
    };

    // clamp (x, -1, 1): a hard clip at full scale (an A/D converter running out of range)
    struct HardClip
    {
        double f (double x) const { return std::clamp (x, -1.0, 1.0); }
        double F1 (double x) const { const double a = std::abs (x); return a <= 1.0 ? 0.5 * x * x : a - 0.5; }
        double F2 (double x) const
        {
            const double a = std::abs (x);
            const double v = a <= 1.0 ? a * a * a / 6.0 : 0.5 * a * a - 0.5 * a + 1.0 / 6.0;
            return x < 0.0 ? -v : v;
        }
    };

    // a c^2 - b c^3, c = clamp (x, -lim, lim): the 2nd + 3rd harmonic part of a gentle colour stage (TheCommander adds
    // k times this to the clean signal, so only the small distortion part goes through ADAA and the signal itself
    // keeps its exact phase for parallel mixing)
    struct PolyColour
    {
        double a = 0.12, b = 0.08, lim = 2.0;
        double f (double x) const { const double c = std::clamp (x, -lim, lim); return a * c * c - b * c * c * c; }
        double F1 (double x) const { return P1 (x); }
        double F2 (double x) const { return P2 (x); }
    private:
        double p1 (double c) const { return a * c * c * c / 3.0 - b * c * c * c * c / 4.0; }
        double p2 (double c) const { return a * c * c * c * c / 12.0 - b * c * c * c * c * c / 20.0; }
        double sp() const { return a * lim * lim - b * lim * lim * lim; }
        double sn() const { return a * lim * lim + b * lim * lim * lim; }
        double P1 (double x) const
        {
            if (x > lim)  return p1 (lim)  + sp() * (x - lim);
            if (x < -lim) return p1 (-lim) + sn() * (x + lim);
            return p1 (x);
        }
        double P2 (double x) const
        {
            if (x > lim)  { const double d = x - lim; return p2 (lim)  + p1 (lim)  * d + 0.5 * sp() * d * d; }
            if (x < -lim) { const double d = x + lim; return p2 (-lim) + p1 (-lim) * d + 0.5 * sn() * d * d; }
            return p2 (x);
        }
    };

    // x^2: the distortion part of a Class-A style even-harmonic bend  x + e x^2  (add e times this to the clean signal)
    struct Square
    {
        double f  (double x) const { return x * x; }
        double F1 (double x) const { return x * x * x / 3.0; }
        double F2 (double x) const { return x * x * x * x / 12.0; }
    };

    // tanh (d v) / d - v: the distortion part of a soft saturation of drive d (add this to the clean signal)
    struct TanhResidual
    {
        double d = 1.0;
        double f  (double v) const { return std::tanh (d * v) / d - v; }
        double F1 (double v) const { return logCosh (d * v) / (d * d) - 0.5 * v * v; }
        double F2 (double v) const { return logCoshIntegral (d * v) / (d * d * d) - v * v * v / 6.0; }
    };

    // ------------------------------------------------------------------ any curve, by table
    // F1 and F2 for a curve without closed forms. Nodes are uniform in t with x = s sinh (t): dense near zero (where
    // curves bend) and sparse far out (where they are flat), so one table spans +-xMax. F1 at the nodes is integrated
    // with 5-point Gauss-Legendre, F2 with the exact identity F2(b) = F2(a) + h F1(a) + integral (b - x) f(x) dx, and
    // F2 between nodes is the quintic Hermite through F2, F1 and f, whose derivative gives F1. Beyond xMax the curve is
    // taken as flat. Build it when the curve's settings change (well under a millisecond), not per sample.
    struct TableCurve
    {
        template <class Fn>
        void build (Fn&& fn, double xMax = 64.0, double scale = 0.5, int cells = 4096)
        {
            s = scale; T = std::asinh (xMax / s); n = cells + (cells & 1); dt = 2.0 * T / n;
            xs.resize ((size_t) n + 1); f0.resize ((size_t) n + 1); F1v.assign ((size_t) n + 1, 0.0); F2v.assign ((size_t) n + 1, 0.0);
            for (int i = 0; i <= n; ++i) { xs[(size_t) i] = s * std::sinh (-T + i * dt); f0[(size_t) i] = fn (xs[(size_t) i]); }
            const int mid = n / 2;
            xs[(size_t) mid] = 0.0; f0[(size_t) mid] = fn (0.0);
            static const double gx[5] = { -0.9061798459386640, -0.5384693101056831, 0.0, 0.5384693101056831, 0.9061798459386640 };
            static const double gw[5] = {  0.2369268850561891,  0.4786286704993665, 0.5688888888888889, 0.4786286704993665, 0.2369268850561891 };
            // over [a, b]: I0 = int f, Ia = int (x - a) f, Ib = int (b - x) f
            auto cell = [&] (double a, double b, double& I0, double& Ia, double& Ib)
            {
                I0 = Ia = Ib = 0.0;
                const double c = 0.5 * (a + b), r = 0.5 * (b - a);
                for (int k = 0; k < 5; ++k)
                {
                    const double x = c + r * gx[k], w = gw[k] * r * fn (x);
                    I0 += w; Ia += w * (x - a); Ib += w * (b - x);
                }
            };
            for (int i = mid; i < n; ++i)        // outwards from 0, upwards
            {
                const double a = xs[(size_t) i], b = xs[(size_t) i + 1];
                double I0, Ia, Ib; cell (a, b, I0, Ia, Ib);
                F1v[(size_t) i + 1] = F1v[(size_t) i] + I0;
                F2v[(size_t) i + 1] = F2v[(size_t) i] + (b - a) * F1v[(size_t) i] + Ib;
            }
            for (int i = mid; i > 0; --i)        // and downwards: F2(a) = F2(b) - h F1(b) + int (x - a) f
            {
                const double a = xs[(size_t) i - 1], b = xs[(size_t) i];
                double I0, Ia, Ib; cell (a, b, I0, Ia, Ib);
                F1v[(size_t) i - 1] = F1v[(size_t) i] - I0;
                F2v[(size_t) i - 1] = F2v[(size_t) i] - (b - a) * F1v[(size_t) i] + Ia;
            }
        }

        bool ready() const { return n > 0; }

        double f (double x) const
        {
            int i; double u, h;
            if (! locate (x, i, u, h)) return x < 0.0 ? f0.front() : f0.back();
            return f0[(size_t) i] + (f0[(size_t) i + 1] - f0[(size_t) i]) * u;
        }

        double F1 (double x) const
        {
            int i; double u, h;
            if (! locate (x, i, u, h))
            {
                const size_t e = x < 0.0 ? 0 : (size_t) n; const double d = x - xs[e];
                return F1v[e] + f0[e] * d;
            }
            const double u2 = u * u, u3 = u2 * u, u4 = u3 * u;
            const double h0 = -30 * u2 + 60 * u3 - 30 * u4,              h3 = -h0;
            const double h1 = 1 - 18 * u2 + 32 * u3 - 15 * u4,           h4 = -12 * u2 + 28 * u3 - 15 * u4;
            const double h2 = 0.5 * (2 * u - 9 * u2 + 12 * u3 - 5 * u4), h5 = 0.5 * (3 * u2 - 8 * u3 + 5 * u4);
            const size_t a = (size_t) i, b = a + 1;
            return (h0 * F2v[a] + h1 * h * F1v[a] + h2 * h * h * f0[a] + h3 * F2v[b] + h4 * h * F1v[b] + h5 * h * h * f0[b]) / h;
        }

        double F2 (double x) const
        {
            int i; double u, h;
            if (! locate (x, i, u, h))
            {
                const size_t e = x < 0.0 ? 0 : (size_t) n; const double d = x - xs[e];
                return F2v[e] + F1v[e] * d + 0.5 * f0[e] * d * d;
            }
            const double u2 = u * u, u3 = u2 * u, u4 = u3 * u, u5 = u4 * u;
            const double h0 = 1 - 10 * u3 + 15 * u4 - 6 * u5,        h3 = 10 * u3 - 15 * u4 + 6 * u5;
            const double h1 = u - 6 * u3 + 8 * u4 - 3 * u5,          h4 = -4 * u3 + 7 * u4 - 3 * u5;
            const double h2 = 0.5 * (u2 - 3 * u3 + 3 * u4 - u5),     h5 = 0.5 * (u3 - 2 * u4 + u5);
            const size_t a = (size_t) i, b = a + 1;
            return h0 * F2v[a] + h1 * h * F1v[a] + h2 * h * h * f0[a] + h3 * F2v[b] + h4 * h * F1v[b] + h5 * h * h * f0[b];
        }

    private:
        bool locate (double x, int& i, double& u, double& h) const
        {
            const double t = (std::asinh (x / s) + T) / dt;
            if (! (t >= 0.0 && t < (double) n)) return false;
            i = std::min ((int) t, n - 1);
            if (x < xs[(size_t) i] && i > 0) --i;                     // rounding at a node
            if (x >= xs[(size_t) i + 1] && i < n - 1) ++i;
            h = xs[(size_t) i + 1] - xs[(size_t) i];
            u = std::clamp ((x - xs[(size_t) i]) / h, 0.0, 1.0);
            return true;
        }

        double s = 1.0, T = 1.0, dt = 1.0;
        int n = 0;
        std::vector<double> xs, f0, F1v, F2v;
    };

    // a shared table, by pointer (several channels can use one table)
    struct TableRef
    {
        const TableCurve* table = nullptr;
        double f  (double x) const { return table->f (x); }
        double F1 (double x) const { return table->F1 (x); }
        double F2 (double x) const { return table->F2 (x); }
    };

    // ------------------------------------------------------------------ diode networks (for TableCurve)
    // A series resistor R into a pair of diodes to ground: y solves  (x - y) / R = Is (exp (y / vf) - exp (-y / vr)),
    // with vf / vr = n Vt times the number of diodes each way.
    struct DiodePairSolver
    {
        double R = 1.0e3, Is = 1.0e-6, vf = 0.026, vr = 0.026;
        double operator() (double x) const
        {
            double y = x;
            const double big = std::abs (x) / R / Is;
            if (big > 1.0) y = x > 0.0 ? vf * std::log (big) : -vr * std::log (big);   // the diode's own asymptote
            if (std::abs (y) > std::abs (x)) y = x;
            for (int it = 0; it < 80; ++it)
            {
                const double e1 = std::exp (std::clamp ( y / vf, -60.0, 60.0));
                const double e2 = std::exp (std::clamp (-y / vr, -60.0, 60.0));
                const double F  = (x - y) / R - Is * (e1 - e2);
                const double dF = -1.0 / R - Is * (e1 / vf + e2 / vr);
                const double dy = std::clamp (-F / dF, -0.25, 0.25);
                y += dy;
                if (std::abs (dy) < 1.0e-13) break;
            }
            return y;
        }
    };
}

#endif // UFX_ADAA_H_INCLUDED
