#pragma once
// The radio amplifier (Umberto, December 26: "just like an amplifier circuit, not a booster... what it was originally
// designed for. To be in a radio or for speakers"): the push-pull output stage of an old Telefunken portable, for the
// main output, after the Fetzer Valve. The Fetzer stands where the radio's driver transistor stood.
//
// Known, from Radiomuseum's page on the Telefunken Kavalier L 3291: two AC105, 9 volts, half a watt.
// Estimated, because no schematic or data sheet could be read: every part value below. They are worked out from those
// three figures and from ordinary practice of the time (5 to 10 mA of idle current for the pair, 1 to 10 ohms at the
// emitters). The AC105's own numbers are the ones The Strongman uses.
//
// What is solved, at four times the sample rate: both transistors (saturation, falling gain at high current, the charge
// in the base), the shared emitter resistor, the bias that sinks when the bases draw current, the battery that sags, the
// output transformer's iron, and the feedback from its output to the driver. The real ones are PNP; every sign is
// turned round here, which is the same circuit. The loudspeaker is a plain resistor, so this has no small-speaker tone.
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace mdaw::radioamp
{
    struct Iron { double corner, flux, top; };                       // Hz where the bass falls, volt-seconds where the iron fills up, Hz where the treble falls
    inline Iron fullRange() { return { 5.0, 0.085, 60000.0 }; }      // a transformer a console could carry
    inline Iron pocket()    { return { 150.0, 0.012, 6500.0 }; }     // about the size that fits in a portable

    struct Parts
    {
        double supply = 9.0, Rbattery = 2.0, Cbattery = 470.0e-6;
        double Rload = 56.0, Rwinding = 3.0;                         // half the primary: 0.5 W from 9 V; 224 ohms collector to collector
        double Rbase = 100.0, Remitter = 2.2;                        // each base's share of the driver, its winding and the base itself; the shared emitter resistor
        double Rbias = 47.0, Cbias = 100.0e-6, idle = 3.5e-3;        // the bias divider, and what each transistor idles at
        double Is[2] { 22.0e-6, 22.0e-6 }, beta[2] { 72.0, 64.0 };   // a pair sorted by hand is never quite equal
        double betaR = 12.0, knee = 0.25, tF = 180.0e-9;             // the current at which gain has halved; the time charge takes to cross
        double feedback = 0.09;                                      // about 6 dB
    };

    class Amp
    {
    public:
        Parts part;

        void prepare (double r, Iron iron)
        {
            rate = r; L = part.Rload / (2.0 * pi * iron.corner); sat = iron.flux; C = 1.0 / (2.0 * pi * part.Rload * iron.top);
            const double vbe = Vt * std::log (part.idle / part.Is[0] + 1.0);
            // the bias divider's own voltage: what the bases need, and what their idle current drops on the way
            bias0 = vbe + 2.0 * part.Remitter * part.idle * (1.0 + 1.0 / part.beta[0]) + part.idle / part.beta[0] * (part.Rbase + 2.0 * part.Rbias);
            reset();
            const double up = still (0.25), down = still (-0.25);    // its gain, from a quarter of a volt either way
            gain = (up - down) / 0.5;
            reset();
        }

        void reset()
        {
            bias = bias0 - 2.0 * part.Rbias * part.idle / part.beta[0]; volts = part.supply;
            v = { bias - part.idle / part.beta[0] * part.Rbase, bias - part.idle / part.beta[0] * part.Rbase, 2.0 * part.Remitter * part.idle, 0.0 };
            before = v; lambda = iC = 0.0; vpWas = 0.0;
            for (int k = 0; k < 2; ++k) was[k] = part.Is[k] * std::exp ((v[(size_t) k] - v[2]) / Vt);
            for (int k = 0; k < 4000; ++k) step (0.0);
        }

        // volts at the driver in, volts across half the primary out
        double step (double x)
        {
            solve (x, 1.0);
            const double h = 0.5 / rate, vp = v[3];
            lambda += h * (vp + vpWas); iC = 2.0 * rate * C * (vp - vpWas) - iC; vpWas = vp;
            bias += (bias0 - bias - part.Rbias * (Ib[0] + Ib[1])) / (part.Rbias * part.Cbias * rate);
            volts += ((part.supply - volts) / part.Rbattery - std::max (0.0, Ic[0] + Ic[1])) / (part.Cbattery * rate);
            for (int k = 0; k < 2; ++k) was[k] = forward[k];
            return vp;
        }

        double smallGain() const { return gain; }
        double collector (int k) const { return Ic[k]; }
        double battery() const { return volts; }
        int worst = 0;                                               // the most rounds any sample has needed

    private:
        // the same circuit standing still, without the iron and the capacitors
        double still (double x) { reset(); for (int k = 0; k < 60; ++k) solve (x, 0.0); return v[3]; }

        void solve (double x, double moving)
        {
            const double h = 0.5 / rate, gb = 1.0 / part.Rbase, ge = 1.0 / part.Remitter, gl = 1.0 / part.Rload, gc = 2.0 * rate * C * moving, qt = part.tF * rate * moving;
            // start from where the last two samples were heading. Close to the answer a round squares the error, so the last step need not be tiny
            if (moving > 0.0) { const auto now = v; for (size_t k = 0; k < 4; ++k) v[k] += std::clamp (v[k] - before[k], -0.02, 0.02); before = now; }
            const double drop = 1.0 + part.Rwinding * gl;
            int it = 0;
            for (; it < 24; ++it)
            {
                double A[4][5] {};
                const double e = x - part.feedback * v[3];
                for (int k = 0; k < 2; ++k)
                {
                    const double s = k == 0 ? 1.0 : -1.0, vb = v[(size_t) k], vc = volts - s * v[3] * drop;
                    const double f = part.Is[k] * std::exp (std::min (0.6, vb - v[2]) / Vt), r = vb - vc < -0.45 ? 0.0 : part.Is[k] * std::exp (std::min (0.6, vb - vc) / Vt);   // the collector junction only matters when the transistor is nearly full on
                    const double b = 1.0 / part.beta[k], br = 1.0 / part.betaR;
                    forward[k] = f; Ic[k] = f - r - (r - part.Is[k]) * br;
                    Ib[k] = (f - part.Is[k]) * b * (1.0 + f / part.knee) + (r - part.Is[k]) * br + qt * (f - was[k]);
                    const double df = f / Vt, dr = r / Vt;            // against the base; vc moves r the other way
                    const double ibf = df * (b * (1.0 + (2.0 * f - part.Is[k]) / part.knee) + qt), ibr = dr * br, icr = -dr * (1.0 + br);
                    // base node
                    A[k][k] = gb + ibf + ibr; A[k][2] = -ibf; A[k][3] = s * part.feedback * gb + ibr * s * drop;
                    A[k][4] = (vb - bias - s * e) * gb + Ib[k];
                    // emitter node
                    A[2][k] = ibf + ibr + df + icr; A[2][2] -= ibf + df; A[2][3] += (ibr + icr) * s * drop; A[2][4] += Ib[k] + Ic[k];
                    // the transformer
                    A[3][k] = -s * (df + icr); A[3][2] += s * df; A[3][3] -= icr * drop; A[3][4] -= s * Ic[k];
                }
                A[2][2] -= ge; A[2][4] -= ge * v[2];
                const double la = lambda + h * (v[3] + vpWas), q = la / sat, q2 = q * q, q4 = q2 * q2;
                A[3][3] += gl + gc + moving * h * (1.0 + 5.0 * q4) / L;
                A[3][4] += v[3] * gl + moving * (la * (1.0 + q4) / L + gc * (v[3] - vpWas) - iC);

                // the two bases first, each from its own row, then the emitter and the transformer together
                double s[4];
                const double p0 = 1.0 / A[0][0], p1 = 1.0 / A[1][1];
                const double m0 = A[2][0] * p0, m1 = A[2][1] * p1, n0 = A[3][0] * p0, n1 = A[3][1] * p1;
                const double a = A[2][2] - m0 * A[0][2] - m1 * A[1][2], b = A[2][3] - m0 * A[0][3] - m1 * A[1][3], y = A[2][4] - m0 * A[0][4] - m1 * A[1][4];
                const double c = A[3][2] - n0 * A[0][2] - n1 * A[1][2], d = A[3][3] - n0 * A[0][3] - n1 * A[1][3], z = A[3][4] - n0 * A[0][4] - n1 * A[1][4];
                const double det = 1.0 / (a * d - b * c);
                s[2] = (y * d - b * z) * det; s[3] = (a * z - c * y) * det;
                s[0] = (A[0][4] - A[0][2] * s[2] - A[0][3] * s[3]) * p0; s[1] = (A[1][4] - A[1][2] * s[2] - A[1][3] * s[3]) * p1;
                // no junction may run away upwards in one round
                double most = 1.0;
                for (int k = 0; k < 2; ++k)
                {
                    const double sg = k == 0 ? 1.0 : -1.0, be = -(s[k] - s[2]), bc = -(s[k] + sg * drop * s[3]);
                    const double nowBe = v[(size_t) k] - v[2], nowBc = v[(size_t) k] - volts + sg * drop * v[3];
                    if (nowBe + be > 0.1 && be > 0.06) most = std::min (most, std::max (0.06, 0.1 - nowBe) / be);
                    if (nowBc + bc > 0.1 && bc > 0.06) most = std::min (most, std::max (0.06, 0.1 - nowBc) / bc);
                }
                double far = 0.0;
                for (size_t r = 0; r < 4; ++r) { v[r] -= most * s[r]; far = std::max (far, std::abs (s[r]) * (r == 3 ? 0.05 : 1.0)); }
                if (most == 1.0 && far < 1.0e-4) break;
            }
            worst = std::max (worst, it + 1);
        }

        static constexpr double pi = 3.14159265358979323846, Vt = 8.617e-5 * 296.0;
        double rate = 192000.0, L = 1.0, sat = 0.1, C = 0.0, bias0 = 0.2, bias = 0.2, volts = 9.0, gain = 1.0;
        double lambda = 0.0, iC = 0.0, vpWas = 0.0, Ic[2] {}, Ib[2] {}, forward[2] {}, was[2] {};
        std::array<double, 4> v {}, before {};
    };

    // four times the sample rate and back; both ways together take 64 samples
    class FourTimes
    {
    public:
        static constexpr int taps = 257, delay = (taps - 1) / 4;
        FourTimes()
        {
            const double pi = 3.14159265358979323846; auto i0 = [] (double x) { double s = 1, t = 1; for (int k = 1; k < 40; ++k) { t *= x * x / (4.0 * k * k); s += t; } return s; };
            double sum = 0;
            for (int i = 0; i < taps; ++i)
            {
                const double m = i - (taps - 1) / 2, a = 2.0 * m / (taps - 1), x = pi * m * 0.24;
                h[(size_t) i] = (m == 0 ? 1.0 : std::sin (x) / x) * i0 (8.0 * std::sqrt (std::max (0.0, 1.0 - a * a))) / i0 (8.0); sum += h[(size_t) i];
            }
            for (auto& c : h) c /= sum;
            for (int i = 0; i < taps; ++i) phase[(size_t) (i % 4)][(size_t) (i / 4)] = h[(size_t) i];
            reset();
        }
        void reset() { in.fill (0); out.fill (0); pi_ = po = 0; }
        template <typename F> double process (double x, F&& f)
        {
            pi_ = (pi_ + inLen - 1) % inLen; in[(size_t) pi_] = in[(size_t) (pi_ + inLen)] = x;
            for (int p = 0; p < 4; ++p)
            {
                const double s = dot (phase[(size_t) p].data(), in.data() + pi_, inLen);
                po = (po + taps - 1) % taps; out[(size_t) po] = out[(size_t) (po + taps)] = f (4.0 * s);
                if (p == 0) result = dot (h.data(), out.data() + po, taps);
            }
            return result;
        }
    private:
        static constexpr int inLen = taps / 4 + 1;
        static double dot (const double* a, const double* b, int n)
        {
            double s[4] {}; int i = 0;
            for (; i + 4 <= n; i += 4) for (int k = 0; k < 4; ++k) s[k] += a[i + k] * b[i + k];
            for (; i < n; ++i) s[0] += a[i] * b[i];
            return s[0] + s[1] + s[2] + s[3];
        }
        std::array<std::array<double, inLen>, 4> phase {}; std::array<double, taps> h {}; std::array<double, 2 * inLen> in {}; std::array<double, 2 * taps> out {}; int pi_ = 0, po = 0; double result = 0;
    };

    // the pair of them on a stereo bus. Off is a plain wire; on, the sound comes 64 samples later
    class StereoRadioAmp
    {
    public:
        static constexpr int latency = FourTimes::delay;
        void prepare (double r, bool pocketIron = false) { rate = r; iron = pocketIron ? pocket() : fullRange(); for (auto& a : amp) a.prepare (4.0 * r, iron); w = 0.0; push = 1.0; for (auto& o : over) o.reset(); }
        void reset() { w = 0.0; for (int c = 0; c < 2; ++c) { amp[c].reset(); over[c].reset(); } }

        // driveDb: 0 to 18, how hard the amplifier is pushed. The loudness is brought back
        void run (float* l, float* r, int n, bool on, double driveDb)
        {
            if (! on && w <= 0.0) return;
            const double want = std::pow (10.0, std::clamp (std::isfinite (driveDb) ? driveDb : 0.0, 0.0, 18.0) / 20.0);
            if (w <= 0.0) { reset(); push = want; }
            const double fade = 1.0 / (0.03 * rate), glide = 1.0 - std::exp (-1.0 / (0.02 * rate)), g = amp[0].smallGain();
            float* ch[2] = { l, r };
            double level = makeup (push);
            for (int i = 0; i < n; ++i)
            {
                if (i % 32 == 0) level = makeup (push);
                w = on ? std::min (1.0, w + fade) : std::max (0.0, w - fade);
                push += (want - push) * glide;
                const double in = full / g * push, back = level / (full * push);
                for (int c = 0; c < 2; ++c)
                {
                    const double x = std::isfinite ((double) ch[c][i]) ? std::clamp ((double) ch[c][i], -4.0, 4.0) : 0.0;
                    const double wet = over[c].process (x * in, [&] (double s) { return amp[c].step (s); }) * back;
                    ch[c][i] = (float) (x + (wet - x) * w);
                }
            }
        }
        const Amp& side (int c) const { return amp[c]; }

    private:
        static constexpr double full = 5.0;                          // volts across half the primary for a full-scale peak, about 60% of what 9 V allows
        // what a finished mix loses in loudness at 0, 6, 12 and 18 dB, given back. Measured in LUFS on a mix at -15; fixed, so it never pumps
        static double makeup (double push)
        {
            static constexpr double lost[] { 0.2, 0.4, 0.6, 2.1, 2.1 };
            const double at = std::clamp (20.0 * std::log10 (push) / 6.0, 0.0, 3.0); const int k = (int) at;
            return std::pow (10.0, (lost[k] + (lost[k + 1] - lost[k]) * (at - k)) / 20.0);
        }
        Amp amp[2]; FourTimes over[2]; Iron iron = fullRange(); double rate = 48000.0, w = 0.0, push = 1.0;
    };
}
