#pragma once
// Impy: a one-transistor MOSFET booster, solved from its circuit. JUCE-free.
//
//   +9 V --- Rd 5.1k ---+--- drain --- output (AC coupled)
//                       |
//                      10M
//                       |
//   guitar --- 0.1u ----+--- gate          source --- 5k reverse-log knob --- ground
//                       |
//                      10M --- ground
//
// The knob is the source resistance. More of it means less gain (Rd / (Rs + 1/gm)) and a drain that idles nearer the supply.
// Because the upper 10M goes to the drain, which moves opposite to the gate, it looks like 10M / (1 + gain) from the guitar:
// about 3.3M with the knob down and about 125k at full gain. "Hardwired" ties the source straight to ground, with no knob.
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace striker
{
constexpr double Vcc = 9.0, Rd = 5100.0, Rg = 10.0e6, Cin = 0.1e-6, Pot = 5000.0, Wiper = 8.0;
constexpr double Vt = 1.824, K = 0.1233;                    // BS170: threshold and transconductance factor
constexpr double pi = 3.14159265358979323846;

inline double knobOhms (double pos) { return Wiper + Pot * (std::pow (81.0, 1.0 - std::clamp (pos, 0.0, 1.0)) - 1.0) / 80.0; }

// drain voltage for a gate voltage: square law, exact in all three regions
inline double drain (double vg, double Rs)
{
    const double u = vg - Vt;
    if (u <= 0.0) return Vcc;
    const double Rt = Rd + Rs, ov = 2.0 * u / (1.0 + std::sqrt (1.0 + 2.0 * K * Rs * u));   // written so it holds down to Rs = 0
    double I = 0.5 * K * ov * ov;
    if (Vcc - I * Rt < ov)                                  // the drain has come down to meet the source: it can go no further
    {
        const double A = K * (0.5 * Rt * Rt - Rs * Rt), B = K * (u * Rt + Vcc * Rs - Vcc * Rt) + 1.0, C = K * (0.5 * Vcc * Vcc - Vcc * u);
        I = (-B + std::sqrt (std::max (0.0, B * B - 4.0 * A * C))) / (2.0 * A);
    }
    return Vcc - I * Rd;
}

struct Bias { double vg, vd, gain, inputOhms; };
inline Bias bias (double Rs)                                // where the circuit idles, and its gain there
{
    double lo = Vt, hi = 5.0;
    for (int i = 0; i < 48; ++i) { const double m = 0.5 * (lo + hi); (0.5 * drain (m, Rs) > m ? lo : hi) = m; }
    const double vg = 0.5 * (lo + hi), h = 1.0e-5, a = (drain (vg - h, Rs) - drain (vg + h, Rs)) / (2.0 * h);
    const double up = Rg / (1.0 + a);
    return { vg, drain (vg, Rs), a, up * Rg / (up + Rg) };
}

struct Params { double boost = 0.4; bool hardwired = false; int pickup = 0; bool match = true; double output = 1.0; };

class Channel
{
public:
    void prepare (double rate, const Params& p) { sr = rate; rs = target (p); settle(); reset(); }
    void reset()
    {
        const auto b = bias (rs); shift = b.vg; idle = b.vd; vgIdle = b.vg;
        x1 = shift; rising = 0.5 * drain (x1, rs); c1 = c2 = drain (x1, rs); hx = 0.0; hy = 0.0; z1 = z2 = 0.0;
    }

    // one sample; meter gets the highest swing (1 = the stage has run out of voltage)
    double process (double x, const Params& p, double& swing)
    {
        const double t = target (p);
        if (--count <= 0 || p.pickup != pickup)
        {
            count = 32; pickup = p.pickup;
            if (std::abs (t - rs) > 1.0e-3 * (t + 1.0))      // glide in proportion, so the sweep sounds even
            {
                const double k = 1.0 - std::exp (-32.0 / (0.012 * sr));
                rs = std::exp (std::log (rs + 1.0) + k * (std::log (t + 1.0) - std::log (rs + 1.0))) - 1.0;
                if (std::abs (t - rs) <= 1.0e-3 * (t + 1.0)) rs = t;
            }
            settle();
        }
        const double ramp = 1.0 / 32.0;
        rsNow += (rs - rsNow) * ramp * 4.0; vgIdle2 += (vgIdle - vgIdle2) * ramp * 4.0; levelNow += (level - levelNow) * ramp * 4.0;
        const double moved = vgIdle2 - vgPrev; vgPrev = vgIdle2; shift += moved;

        if (pickup > 0) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; x = y; }

        // the curve averaged between samples (second-order ADAA by quadrature), so clipping does not fold back as aliasing
        static constexpr double gt[6] = { 0.0337652428984240, 0.1693953067668678, 0.3806904069584015, 0.6193095930415985, 0.8306046932331322, 0.9662347571015760 };
        static constexpr double gw[6] = { 0.0856622461895852, 0.1803807865240693, 0.2339569672863455, 0.2339569672863455, 0.1803807865240693, 0.0856622461895852 };
        const double vg = x + shift, d = vg - x1; double fall = 0.0, rise = 0.0;
        const double wide = std::abs (d) * gainNow; const int parts = wide < 3.0 ? 1 : std::min (12, 1 + (int) (wide / 6.0));
        for (int s = 0; s < parts; ++s)
            for (int k = 0; k < 6; ++k)
            {
                const double at = (s + gt[k]) / parts, v = gw[k] / parts * drain (x1 + at * d, rsNow);
                fall += (1.0 - at) * v; rise += at * v;
            }
        const double raw = rising + fall; x1 = vg; rising = rise;
        constexpr double a = 0.26794919243112270647;         // undo that average's gentle top-end loss
        const double vd = 6.0 * a * raw - 2.0 * a * c1 - a * a * c2; c2 = c1; c1 = vd;

        // the 0.1u charges through the two 10M: slow, and pulled about when the stage clips one side harder than the other
        shift += ((raw - vg) - vg) / (Rg * Cin * sr);

        const double up = Vcc - idle, down = idle;
        swing = std::max (swing, raw > idle ? (raw - idle) / up : (idle - raw) / down);
        const double y = drain (vgIdle2, rsNow) - vd; hy = hpf * (hy + y + hx); hx = -y;                       // output capacitor; upright polarity
        return hy * levelNow * p.output;
    }

    double gain() const { return gainNow; }
    double inputOhms() const { return ohms; }

private:
    static double target (const Params& p) { return p.hardwired ? 0.0 : knobOhms (p.boost); }

    void settle()
    {
        if (rs < solvedRs || rs > solvedRs)
        {
            const auto b = bias (rs); vgIdle = b.vg; idle = b.vd; gainNow = b.gain; ohms = b.inputOhms; solvedRs = rs; solvedPickup = -1;
            double e = 0.0, m = 0.0, v[48];                                            // loudness of a picked note through the curve
            for (int i = 0; i < 48; ++i) { v[i] = drain (b.vg + 0.2 * std::sin (2.0 * pi * (i + 0.5) / 48.0), rs); m += v[i] / 48.0; }
            for (double q : v) e += (q - m) * (q - m) / 48.0;
            matched = 0.2 * std::sqrt (0.5) / std::sqrt (e);
        }
        if (first) { rsNow = rs; vgIdle2 = vgPrev = vgIdle; }
        if (pickup > 0 && pickup != solvedPickup) loading();
        solvedPickup = pickup;
    }

    // What this input does to a pickup, compared with the 1M interface input the guitar was recorded through.
    void loading()
    {
        const bool hb = pickup == 2;
        const double L = hb ? 4.5 : 2.5, R = hb ? 8500.0 : 6000.0, pots = hb ? 250.0e3 : 125.0e3, cable = 600.0e-12;
        const double cg = 24.0e-12 + 7.0e-12 * (1.0 + gainNow);                        // the transistor's own capacitance grows with gain too
        auto poly = [&] (double load, double C, std::array<double, 3>& q) { const double G = 1.0 / pots + 1.0 / load; q = { L * C, R * C + L * G, 1.0 + R * G }; };
        std::array<double, 3> n, d; poly (1.0e6, cable, n); poly (ohms, cable + cg, d);
        const double f0 = std::min (1.0 / (2.0 * pi * std::sqrt (d[0])), sr * 0.4), c = 2.0 * pi * f0 / std::tan (pi * f0 / sr);
        auto z = [c] (const std::array<double, 3>& q) { return std::array<double, 3> { q[0] * c * c + q[1] * c + q[2], 2.0 * (q[2] - q[0] * c * c), q[0] * c * c - q[1] * c + q[2] }; };
        const auto N = z (n), D = z (d);
        b0 = N[0] / D[0]; b1 = N[1] / D[0]; b2 = N[2] / D[0]; a1 = D[1] / D[0]; a2 = D[2] / D[0];
    }

public:
    void setLevel (const Params& p) { level = p.match ? matched : 1.0; if (first) { levelNow = level; first = false; } hpf = std::exp (-2.0 * pi * 3.0 / sr); }
    void restart() { first = true; }

private:
    double sr = 48000, rs = 500, rsNow = 500, solvedRs = -1, vgIdle = 2, vgIdle2 = 2, vgPrev = 2, idle = 5, gainNow = 1, ohms = 1.0e6, matched = 1, level = 1, levelNow = 1, hpf = 0.9996;
    double shift = 2, x1 = 0, rising = 0, c1 = 0, c2 = 0, hx = 0, hy = 0, z1 = 0, z2 = 0, b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    int count = 0, pickup = 0, solvedPickup = -1; bool first = true;
};

class Engine
{
public:
    void prepare (double rate, const Params& p) { for (auto& c : ch) { c.restart(); c.prepare (rate, p); c.setLevel (p); } }
    void reset() { for (auto& c : ch) c.reset(); }
    template <class T> void process (T* const* x, int channels, int n, const Params& p)
    {
        swing = 0.0;
        for (int c = 0; c < std::min (channels, 2); ++c)
            for (int i = 0; i < n; ++i)
            {
                ch[(size_t) c].setLevel (p);
                const double in = std::isfinite ((double) x[c][i]) ? std::clamp ((double) x[c][i], -16.0, 16.0) : 0.0;
                x[c][i] = (T) ch[(size_t) c].process (in, p, swing);
            }
    }
    double lastSwing() const { return swing; }
    double gain() const { return ch[0].gain(); }
    double inputOhms() const { return ch[0].inputOhms(); }
private:
    std::array<Channel, 2> ch; double swing = 0.0;
};
}
