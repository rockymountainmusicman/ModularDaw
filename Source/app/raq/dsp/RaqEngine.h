#pragma once

// RaQ by uFx Audio: a four-slot rack of outboard equalizers. Twelve units, each an original design in the spirit of a
// kind of hardware EQ. The names are uFx Audio's own; no maker's name, logo or faceplate is used.
//
// Plain C++ with no framework, shared by the RaQ VST3, The Workshop and the Modular DAW.
// Message thread: set() values (atomics) and prepare(). Audio thread: process().
//
// Every unit exists once and keeps its settings whether or not it is in the rack; the four slots say which units run
// and in what order. A unit is a bank of second-order sections (its bands) followed by its colour stage and trim.
//
// The bands are designed as analogue responses and then fitted to the sample rate so that the magnitude matches at DC,
// at the band's own frequency and at Nyquist (poles by impulse invariance, zeros by magnitude: the approach of
// Vicanek's "Matched Second Order Digital Filters"). So a 16 kHz bell or a 40 kHz air shelf keeps its shape at
// 44.1 kHz instead of being squeezed, with no oversampling and no latency.
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>
#include "Adaa.h"

namespace raq
{
constexpr double kPi = 3.14159265358979323846;
inline double dbToGain (double db) { return std::pow (10.0, db * 0.05); }
inline double gainToDb (double g)  { return g <= 1.0e-9 ? -180.0 : 20.0 * std::log10 (g); }

// ---------------------------------------------------------------- the units and their controls
enum Unit { uMarlow, uBluebell, uIvory, uSnapDual31, uSnapDual15, uRoadcase, uRidgeline, uSkylark, uVoltaic, uSnapParam,
            uHalden, uAtelier, kUnits };
constexpr int kSlots = 4;

enum class Kind { knob, step, toggle, fader };
struct Control
{
    std::string id, name, label;     // host id, host name, what the faceplate says
    Kind kind = Kind::knob;
    float lo = 0, hi = 1, def = 0;
    bool log = false;                // frequencies: the travel and the smoothing are logarithmic
    std::string unit;
    std::vector<std::string> steps;  // Kind::step: the value is an index into these
};

struct UnitInfo { const char* id; const char* name; const char* type; const char* tribute; };
inline const std::array<UnitInfo, kUnits>& units()
{
    static const std::array<UnitInfo, kUnits> u { {
        { "marlow",   "Marlow Inductor", "3-band inductor EQ",        "a British class A console EQ with inductors and transformers" },
        { "bluebell", "Bluebell Tube",   "Passive tube EQ",           "a 50s passive program EQ with a tube make-up amp" },
        { "ivory",    "Ivory Passive",   "Passive tube EQ, wide cut", "a budget remake of the 50s passive program EQ" },
        { "snap31",   "Snapline Dual 31","Dual 31-band graphic",      "a two-channel third-octave graphic" },
        { "snap15",   "Snapline Dual 15","Dual 15-band graphic",      "a two-channel 15-band constant-Q graphic" },
        { "road31",   "Roadcase 31",     "31-band graphic",           "a single-rack-space live sound graphic" },
        { "ridge",    "Ridgeline Step",  "3-band stepped EQ",         "a US discrete console EQ with stepped, reciprocal bands" },
        { "skylark",  "Skylark Air",     "6-band air EQ",             "a transparent fixed-band EQ with an air shelf" },
        { "voltaic",  "Voltaic Four",    "4-band sweep EQ",           "a modern class A EQ with proportional bells" },
        { "snapp3",   "Snapline Notch",  "3-band parametric",         "a clean parametric EQ with a notch mode" },
        { "halden",   "Halden Desk",     "4-band console parametric", "a British live-console parametric EQ" },
        { "atelier",  "Atelier Colour",  "3-band semi-parametric",    "a discrete op-amp EQ with a tube-colour switch" },
    } };
    return u;
}

// the rack's own values, then every unit's controls in one flat list
enum Global { pSlot1, pSlot2, pSlot3, pSlot4, pInput, pOutput, kGlobals };
enum Local { cIn, cDrive, cTrim, cOwn };           // every unit starts with these three; its own controls follow at cOwn

inline const std::vector<double>& freqs31()
{
    static const std::vector<double> f { 20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160, 200, 250, 315, 400, 500, 630, 800, 1000, 1250,
                                         1600, 2000, 2500, 3150, 4000, 5000, 6300, 8000, 10000, 12500, 16000, 20000 };
    return f;
}
inline const std::vector<double>& freqs15()
{
    static const std::vector<double> f { 25, 40, 63, 100, 160, 250, 400, 630, 1000, 1600, 2500, 4000, 6300, 10000, 16000 };
    return f;
}
inline std::string hzText (double f)
{
    char b[24];
    if (f >= 1000) std::snprintf (b, sizeof b, "%gk", std::round (f / 10.0) / 100.0); else std::snprintf (b, sizeof b, "%g", f < 100 ? std::round (f * 10) / 10 : std::round (f));
    return b;
}

struct Table
{
    std::vector<Control> c;
    std::array<int, kUnits + 1> first {};
    int count (int u) const { return first[(size_t) u + 1] - first[(size_t) u]; }

    Table()
    {
        std::vector<std::string> names { "Empty" };
        for (auto& u : units()) names.push_back (u.name);
        const int startRack[kSlots] = { uRidgeline + 1, uMarlow + 1, uBluebell + 1, uSkylark + 1 };
        for (int s = 0; s < kSlots; ++s)
        {
            Control k; k.id = "slot" + std::to_string (s + 1); k.name = "Slot " + std::to_string (s + 1); k.kind = Kind::step;
            k.steps = names; k.hi = (float) kUnits; k.def = (float) startRack[s];
            c.push_back (k);
        }
        c.push_back (knob ("input", "Input", "INPUT", -24, 24, 0, "dB"));
        c.push_back (knob ("output", "Output", "OUTPUT", -24, 24, 0, "dB"));

        begin (uMarlow, 25);
        tog ("hpf", "HPF 80"); step ("lf", "LOW FREQ", { "35", "60", "100", "220" }, 2); gain ("lg", "LOW", 15); tog ("lpk", "LO PEAK");
        step ("mf", "MID FREQ", { "200", "350", "700", "1.5k", "3k", "6k" }, 3); gain ("mg", "MID", 15); tog ("mq", "MID HI Q");
        tog ("hf", "16K"); gain ("hg", "HIGH", 15); tog ("hpk", "HI PEAK");

        begin (uBluebell, 30); passive();
        begin (uIvory, 15);    passive();

        begin (uSnapDual31, 0); graphic (freqs31(), true);
        begin (uSnapDual15, 0); graphic (freqs15(), true);
        begin (uRoadcase, 0);   graphic (freqs31(), false);

        begin (uRidgeline, 20);
        const std::vector<std::string> g { "-12", "-9", "-6", "-4", "-2", "0", "+2", "+4", "+6", "+9", "+12" };
        step ("lf", "LOW HZ", { "30", "40", "50", "100", "200", "300", "400" }, 3); step ("lg", "LOW", g, 5); tog ("lsh", "LO SHELF");
        step ("mf", "MID HZ", { "200", "400", "600", "800", "1.5k", "3k", "5k" }, 4); step ("mg", "MID", g, 5);
        step ("hf", "HIGH HZ", { "2.5k", "5k", "7k", "10k", "12.5k", "15k", "20k" }, 3); step ("hg", "HIGH", g, 5); tog ("hsh", "HI SHELF");
        tog ("fltr", "FILTER");

        begin (uSkylark, 0);
        for (auto* b : { "sub", "40", "160", "650", "2k5" })
            add (knob (std::string ("b") + b, b, std::string (b) == "sub" ? "SUB" : std::string (b) == "2k5" ? "2.5k" : b, -4.5f, 15, 0, "dB"));
        step ("airf", "AIR BAND", { "Off", "2.5k", "5k", "10k", "15k", "20k", "40k" }, 5); add (knob ("airg", "Air Gain", "AIR GAIN", 0, 15, 0, "dB"));

        begin (uVoltaic, 25);
        freq ("hpf", "HPF", 25, 400, 25); gain ("lg", "LOW 90", 12);
        freq ("lmf", "LO MID FREQ", 30, 730, 200); gain ("lmg", "LO MID", 12);
        freq ("hmf", "HI MID FREQ", 250, 5400, 1500); gain ("hmg", "HI MID", 12);
        freq ("hf", "HIGH FREQ", 3800, 20000, 10000); gain ("hg", "HIGH", 12);

        begin (uSnapParam, 0);
        band3 ("l", "LOW", 20, 500, 100, true); band3 ("m", "MID", 200, 5000, 1000, false); band3 ("h", "HIGH", 1500, 20000, 8000, true);

        begin (uHalden, 10);
        band4 ("b", "BASS", 20, 400, 80, true); band4 ("lm", "LO MID", 100, 2000, 400, false);
        band4 ("hm", "HI MID", 400, 8000, 2000, false); band4 ("t", "TREBLE", 1000, 20000, 8000, true);

        begin (uAtelier, 40);
        freq ("lf", "LOW FREQ", 30, 300, 100); gain ("lg", "LOW", 14); tog ("lbell", "LO BELL");
        freq ("mf", "MID FREQ", 300, 3000, 1000); gain ("mg", "MID", 14);
        freq ("hf", "HIGH FREQ", 2000, 20000, 8000); gain ("hg", "HIGH", 14); tog ("hbell", "HI BELL");
        tog ("col", "COLOUR");
        first[kUnits] = (int) c.size();
    }

private:
    int cur = 0;
    static Control knob (std::string id, std::string name, std::string label, float lo, float hi, float def, std::string unit, bool log = false)
    {
        Control k; k.id = std::move (id); k.name = std::move (name); k.label = std::move (label); k.lo = lo; k.hi = hi; k.def = def; k.unit = std::move (unit); k.log = log;
        return k;
    }
    void add (Control k)
    {
        const auto& u = units()[(size_t) cur];
        k.id = std::string (u.id) + "_" + k.id;
        k.name = std::string (u.name) + " " + k.name;
        c.push_back (std::move (k));
    }
    void begin (int u, float drive)
    {
        cur = u; first[(size_t) u] = (int) c.size();
        tog ("in", "IN", true);
        add (knob ("drive", "DRIVE", "DRIVE", 0, 100, drive, "%"));
        add (knob ("trim", "TRIM", "TRIM", -12, 12, 0, "dB"));
    }
    void gain (const char* id, const char* n, float range)                          { add (knob (id, n, n, -range, range, 0, "dB")); }
    void freq (const char* id, const char* n, float lo, float hi, float def)        { add (knob (id, n, n, lo, hi, def, "Hz", true)); }
    void tog  (const char* id, const char* n, bool on = false) { auto k = knob (id, n, n, 0, 1, on ? 1.0f : 0.0f, ""); k.kind = Kind::toggle; add (k); }
    void step (const char* id, const char* n, std::vector<std::string> s, int def)
    {
        auto k = knob (id, n, n, 0, (float) s.size() - 1, (float) def, ""); k.kind = Kind::step; k.steps = std::move (s); add (k);
    }
    void passive()
    {
        step ("lf", "LOW FREQ", { "20", "30", "60", "100", "200", "400", "800" }, 2);
        add (knob ("lb", "LOW BOOST", "BOOST", 0, 10, 0, "")); add (knob ("la", "LOW ATTEN", "ATTEN", 0, 10, 0, ""));
        step ("hf", "HIGH FREQ", { "3k", "4k", "5k", "8k", "10k", "12k", "16k" }, 4);
        add (knob ("hb", "HIGH BOOST", "BOOST", 0, 10, 0, "")); add (knob ("bw", "BANDWIDTH", "BANDWIDTH", 0, 10, 5, ""));
        add (knob ("ha", "HIGH ATTEN", "ATTEN", 0, 10, 0, "")); step ("haf", "ATTEN SEL", { "3k", "4k", "5k", "10k", "20k" }, 3);
    }
    void graphic (const std::vector<double>& f, bool dual)
    {
        tog ("rng", "6 dB"); tog ("lc", "LOW CUT"); if (dual) tog ("link", "LINK", true);
        for (int ch = 0; ch < (dual ? 2 : 1); ++ch)
            for (size_t i = 0; i < f.size(); ++i)
            {
                const std::string side = dual ? (ch == 0 ? "a" : "b") : "g";
                auto k = knob (side + std::to_string (i), (dual ? (ch == 0 ? "A " : "B ") : "") + hzText (f[i]) + " Hz", hzText (f[i]), -12, 12, 0, "dB");
                k.kind = Kind::fader; add (k);
            }
    }
    void band3 (std::string p, std::string n, float lo, float hi, float def, bool shelf)
    {
        freq ((p + "f").c_str(), (n + " FREQ").c_str(), lo, hi, def); gain ((p + "g").c_str(), n.c_str(), 15);
        add (knob (p + "q", n + " Q", "Q", 0.3f, 6, 1, "Q", true)); tog ((p + "n").c_str(), "NOTCH");
        c.back().name = std::string (units()[(size_t) cur].name) + " " + n + " NOTCH";
        if (shelf) { tog ((p + "s").c_str(), "SHELF"); c.back().name = std::string (units()[(size_t) cur].name) + " " + n + " SHELF"; }
    }
    void band4 (std::string p, std::string n, float lo, float hi, float def, bool shelf)
    {
        freq ((p + "f").c_str(), (n + " FREQ").c_str(), lo, hi, def); gain ((p + "g").c_str(), n.c_str(), 15);
        add (knob (p + "w", n + " WIDTH", "WIDTH", 0.1f, 2, 1, "oct", true));
        if (shelf) { tog ((p + "b").c_str(), "BELL"); c.back().name = std::string (units()[(size_t) cur].name) + " " + n + " BELL"; }
    }
};
inline const Table& table() { static const Table t; return t; }
inline int kParamsTotal() { return (int) table().c.size(); }
inline int param (int unit, int local) { return table().first[(size_t) unit] + local; }
inline int findParam (const std::string& id)
{
    const auto& c = table().c;
    for (size_t i = 0; i < c.size(); ++i) if (c[i].id == id) return (int) i;
    return -1;
}

// ---------------------------------------------------------------- filters
// an analogue section with s normalised to its own frequency:  (n2 s^2 + n1 s + n0) / (d2 s^2 + d1 s + d0)
struct Proto { double n2, n1, n0, d2, d1, d0, hz; bool operator== (const Proto&) const = default; };

inline double protoMag2 (const Proto& p, double hz)
{
    const double w = hz / p.hz, w2 = w * w;
    const double nr = p.n0 - p.n2 * w2, ni = p.n1 * w, dr = p.d0 - p.d2 * w2, di = p.d1 * w;
    return (nr * nr + ni * ni) / (dr * dr + di * di);
}

struct Coef
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    bool active = false;
    double mag2 (double w) const
    {
        const std::complex<double> z = std::polar (1.0, -w);
        return std::norm ((b0 + z * (b1 + z * b2)) / (1.0 + z * (a1 + z * a2)));
    }
};

// Bands in the top two octaves, where three matched points are not enough: a least-squares fit of the whole magnitude
// (relative error, 16 frequencies up to Nyquist, reweighted a few times), kept only if it beats the starting one.
inline Coef refine (const Proto& p, double sr, const Coef& start)
{
    constexpr int kPts = 16;
    std::array<double, kPts> f0, f1, f2, h, ws, q;
    for (int i = 0; i < kPts; ++i)
    {
        const double wc = 2 * kPi * p.hz / sr, grid = kPi * (i + 1) / kPts;
        const double w = std::abs (wc - grid) <= 0.5 * kPi / kPts && wc < 0.97 * kPi ? wc : grid, s2 = std::sin (w * 0.5) * std::sin (w * 0.5);
        const auto k = (size_t) i;
        ws[k] = w; f0[k] = 1 - s2; f1[k] = s2; f2[k] = 4 * f0[k] * f1[k];
        h[k] = std::max (1e-6, protoMag2 (p, w / (2 * kPi) * sr));
    }
    auto error = [&] (const Coef& c)
    {
        double e = 0;
        for (size_t i = 0; i + 1 < kPts; ++i) e = std::max (e, std::abs (std::log (std::max (c.mag2 (ws[i]), 1e-12) / h[i])));
        return e;
    };
    Coef best = start; double bestErr = error (start);
    // |N|^2 = P0 f0 + P1 f1 + P2 f2 and |D|^2 likewise with Q; Q0 = 1 and P0 = |H(0)|^2 hold DC exactly
    const double P0 = protoMag2 (p, 0);
    for (size_t i = 0; i < kPts; ++i)                                      // the first weights: the analogue denominator
    {
        const double w = ws[i] / (2 * kPi) * sr / p.hz, re = p.d0 - p.d2 * w * w, im = p.d1 * w;
        q[i] = (re * re + im * im) / (p.d0 * p.d0);
    }
    for (int it = 0; it < 8; ++it)
    {
        double M[4][5] = {};
        for (size_t i = 0; i < kPts; ++i)
        {
            const double w = 1 / (h[i] * q[i]);
            const double row[5] = { f1[i] * w, f2[i] * w, -h[i] * f1[i] * w, -h[i] * f2[i] * w, (h[i] - P0) * f0[i] * w };
            for (int a = 0; a < 4; ++a) for (int b = 0; b < 5; ++b) M[a][b] += row[a] * row[b];
        }
        for (int a = 0; a < 4; ++a) M[a][a] *= 1 + 1e-12;
        for (int a = 0; a < 4; ++a)                                        // Gauss-Jordan with row pivots
        {
            int piv = a; for (int r = a + 1; r < 4; ++r) if (std::abs (M[r][a]) > std::abs (M[piv][a])) piv = r;
            if (std::abs (M[piv][a]) < 1e-14) return best;
            for (int b = 0; b < 5; ++b) std::swap (M[a][b], M[piv][b]);
            for (int r = 0; r < 4; ++r) if (r != a) { const double k = M[r][a] / M[a][a]; for (int b = a; b < 5; ++b) M[r][b] -= k * M[a][b]; }
        }
        const double P1 = M[0][4] / M[0][0], P2 = M[1][4] / M[1][1];
        const double Q1 = M[2][4] / M[2][2], Q2 = M[3][4] / M[3][3];
        for (size_t i = 0; i < kPts; ++i) q[i] = std::max (1e-3 * q[i], f0[i] + Q1 * f1[i] + Q2 * f2[i]);
        if (! (P1 > 0 && Q1 > 0)) continue;
        // back to coefficients (minimum phase, stable)
        const double wp = 0.5 * (std::sqrt (P0) + std::sqrt (P1)), wq = 0.5 * (1 + std::sqrt (Q1));
        if (wp * wp + P2 < 0 || wq * wq + Q2 < 0) continue;
        const double b0 = 0.5 * (wp + std::sqrt (wp * wp + P2)), a0 = 0.5 * (wq + std::sqrt (wq * wq + Q2));
        if (b0 < 1e-9 || a0 < 1e-9) continue;
        Coef c { b0 / a0, 0.5 * (std::sqrt (P0) - std::sqrt (P1)) / a0, -P2 / (4 * b0) / a0, 0.5 * (1 - std::sqrt (Q1)) / a0, -Q2 / (4 * a0) / a0, true };
        if (! (std::abs (c.a2) < 0.9999 && std::abs (c.a1) < 0.9999 * (1 + c.a2))) continue;
        if (const double e = error (c); e < bestErr) { bestErr = e; best = c; }
    }
    return best;
}

inline Coef fit (const Proto& p, double sr)
{
    Coef c; c.active = true;
    double w = 2.0 * kPi * p.hz / sr;
    const double w0 = w;
    // the poles, by impulse invariance (held just inside Nyquist when the band is above it)
    if (p.d2 == 0.0) { c.a1 = -std::exp (-w * p.d0 / p.d1); c.a2 = 0; }
    else
    {
        const double h = 0.5 * p.d1 / p.d2, disc = h * h - p.d0 / p.d2;
        if (disc >= 0)
        {
            const double r = std::sqrt (disc), z1 = std::exp (-w * (h - r)), z2 = std::exp (-w * (h + r));
            c.a1 = -(z1 + z2); c.a2 = z1 * z2;
        }
        else
        {
            const double im = std::sqrt (-disc);
            if (im * w > 0.93 * kPi) w = 0.93 * kPi / im;
            c.a1 = -2.0 * std::exp (-w * h) * std::cos (w * im); c.a2 = std::exp (-2.0 * w * h);
        }
    }
    // the zeros, so that the magnitude is right at DC, at Nyquist and at the band's own frequency
    const double sp = 1 + c.a1 + c.a2, sm = 1 - c.a1 + c.a2;
    const double A0 = sp * sp, A1 = sm * sm, A2 = -4.0 * c.a2;
    const double wr = w0 < 0.9 * kPi ? w0 : 0.6 * kPi, s2 = std::sin (wr * 0.5) * std::sin (wr * 0.5);
    const double f0 = 1 - s2, f1 = s2, f2 = 4 * f0 * f1;
    const double B0 = A0 * protoMag2 (p, 0), B1 = A1 * protoMag2 (p, sr * 0.5);
    const double target = protoMag2 (p, wr / (2 * kPi) * sr) * (A0 * f0 + A1 * f1 + A2 * f2);
    const double B2 = (target - B0 * f0 - B1 * f1) / f2;
    const double r0 = std::sqrt (B0), r1 = std::sqrt (B1), W = 0.5 * (r0 + r1);
    c.b0 = 0.5 * (W + std::sqrt (std::max (0.0, W * W + B2)));
    c.b1 = 0.5 * (r0 - r1);
    c.b2 = c.b0 > 1e-12 ? -B2 / (4 * c.b0) : 0;
    return w0 > 0.2 * kPi && p.n0 > 0 && p.n1 > 0 && protoMag2 (p, p.hz) < 1000 ? refine (p, sr, c) : c;
}

// A cut is fitted as the boost it mirrors and turned upside down (the sections are minimum phase, so the inverse is
// stable): the sharp part of the curve is then always made by poles, where the fit is close.
inline Coef match (const Proto& p, double sr)
{
    const bool invertible = p.n0 > 0 && p.n1 > 0 && (p.n2 > 0) == (p.d2 > 0);
    if (! invertible || protoMag2 (p, p.hz) >= 1.0 || (protoMag2 (p, p.hz) < 1.0e-5 && p.hz < 0.02 * sr)) return fit (p, sr);
    const Coef c = fit ({ p.d2, p.d1, p.d0, p.n2, p.n1, p.n0, p.hz }, sr);
    return { 1 / c.b0, c.a1 / c.b0, c.a2 / c.b0, c.b1 / c.b0, c.b2 / c.b0, true };
}

inline Proto bell (double hz, double db, double q)      { const double A = std::pow (10.0, db / 40.0); return { 1, A / q, 1, 1, 1 / (A * q), 1, hz }; }
// the graphics' constant-Q bell: the same width at every setting, and a cut that mirrors the boost
inline Proto bellConstQ (double hz, double db, double q)
{
    const double g = dbToGain (std::abs (db));
    return db >= 0 ? Proto { 1, g / q, 1, 1, 1 / q, 1, hz } : Proto { 1, 1 / q, 1, 1, g / q, 1, hz };
}
inline Proto lowShelf (double hz, double db, double q)  { const double A = std::pow (10.0, db / 40.0), k = std::sqrt (A) / q; return { A, A * k, A * A, A, k, 1, hz }; }
inline Proto highShelf (double hz, double db, double q) { const double A = std::pow (10.0, db / 40.0), k = std::sqrt (A) / q; return { A * A, A * k, A, 1, k, A, hz }; }
// one-pole shelves, half the gain (dB) at hz
inline Proto lowShelf1 (double hz, double db)           { const double r = std::sqrt (dbToGain (db)); return { 0, 1, r, 0, 1, 1 / r, hz }; }
inline Proto highShelf1 (double hz, double db)          { const double r = std::sqrt (dbToGain (db)); return { 0, r, 1, 0, 1 / r, 1, hz }; }
inline Proto highPass (double hz, double q = 0.70710678){ return { 1, 0, 0, 1, 1 / q, 1, hz }; }
inline Proto lowPass (double hz, double q = 0.70710678) { return { 0, 0, 1, 1, 1 / q, 1, hz }; }
inline Proto notch (double hz, double q)                { return { 1, 0.0003 / q, 1, 1, 1 / q, 1, hz }; }   // 70 dB deep
inline double octavesToQ (double o)                     { return 1.0 / (2.0 * std::sinh (0.34657359 * o)); }

constexpr int kMaxSections = 32;
using Protos = std::array<Proto, kMaxSections>;

// ---------------------------------------------------------------- every unit's bands
// v[] holds the unit's controls (local index). Writes the analogue sections of one channel; hz = 0 marks an unused one.
// Each band always lands in the same place, so its filter state carries on while a knob turns.
inline int bands (int unit, const float* v, int ch, Protos& out)
{
    int n = 0;
    auto put = [&] (bool on, const Proto& p) { out[(size_t) n] = p; if (! on) out[(size_t) n].hz = 0; ++n; };
    auto o = [&] (int i) { return (double) v[cOwn + i]; };
    auto on = [&] (int i) { return v[cOwn + i] > 0.5f; };
    auto pick = [&] (int i, std::initializer_list<double> l) { return *(l.begin() + std::clamp ((int) std::lround (o (i)), 0, (int) l.size() - 1)); };

    switch (unit)
    {
        case uMarlow:
        {
            const double lf = pick (1, { 35, 60, 100, 220 }), lg = o (2), mf = pick (4, { 200, 350, 700, 1500, 3000, 6000 }), mg = o (5);
            const double hf = on (7) ? 16000 : 8000, hg = o (8);
            put (on (0), highPass (80));
            put (lg != 0, on (3) ? bell (lf, lg, 0.9) : lowShelf (lf, lg, 0.6));
            // proportional: wide for small moves, Q 2 at full boost, 3.5 with HI Q
            put (mg != 0, bell (mf, mg, (on (6) ? 1.4 : 0.7) + (on (6) ? 2.1 : 1.3) * std::abs (mg) / 15));
            put (hg != 0, on (9) ? bell (hf, hg, 0.9) : highShelf (hf, hg, 0.6));
            break;
        }
        case uBluebell: case uIvory:
        {
            // Boost and atten share one frequency switch but not one corner: turning up both lifts the bottom and
            // scoops the low mids above it.
            const bool iv = unit == uIvory;
            const double lf = pick (0, { 20, 30, 60, 100, 200, 400, 800 }), lb = o (1) / 10, la = o (2) / 10;
            const double hf = pick (3, { 3000, 4000, 5000, 8000, 10000, 12000, 16000 }), hb = o (4) / 10, bw = o (5) / 10, ha = o (6) / 10;
            const double haf = pick (7, { 3000, 4000, 5000, 10000, 20000 });
            const double boost = dbToGain ((iv ? 12.0 : 13.5) * lb), cut = dbToGain ((iv ? 24.0 : 17.5) * std::pow (la, iv ? 2.1 : 1.6));
            put (lb > 0, { 0, 1, boost, 0, 1, 1, lf });
            put (la > 0, { 0, 1, 1, 0, 1, cut, lf * 4 });
            const double top = iv ? 12.0 - 2.0 * bw : 18.0 - 6.0 * bw;               // a broad bell peaks lower
            put (hb > 0, bell (hf, top * hb, (iv ? 2.6 : 2.2) * std::pow (0.17, bw)));
            const double hc = dbToGain ((iv ? 20.0 : 16.0) * ha);
            put (ha > 0, { 0, 1 / hc, 1, 0, 1, 1, haf * 0.7 });
            break;
        }
        case uSnapDual31: case uSnapDual15: case uRoadcase:
        {
            const bool dual = unit != uRoadcase;
            const auto& f = unit == uSnapDual15 ? freqs15() : freqs31();
            const double scale = on (0) ? 0.5 : 1.0, q = unit == uSnapDual15 ? 2.145 : 4.318;   // 2/3 and 1/3 octave
            const int base = dual ? 3 : 2, side = (dual && ch == 1 && ! on (2)) ? (int) f.size() : 0;
            put (on (1), highPass (40));
            for (size_t i = 0; i < f.size(); ++i) { const double g = o (base + side + (int) i) * scale; put (g != 0, bellConstQ (f[i], g, q)); }
            break;
        }
        case uRidgeline:
        {
            auto gain = [&] (int i) { return pick (i, { -12, -9, -6, -4, -2, 0, 2, 4, 6, 9, 12 }); };
            auto q = [] (double g) { return 0.55 + 1.25 * std::abs (g) / 12; };       // narrows as it is pushed
            const double lf = pick (0, { 30, 40, 50, 100, 200, 300, 400 }), lg = gain (1), mf = pick (3, { 200, 400, 600, 800, 1500, 3000, 5000 }), mg = gain (4);
            const double hf = pick (5, { 2500, 5000, 7000, 10000, 12500, 15000, 20000 }), hg = gain (6);
            put (lg != 0, on (2) ? lowShelf (lf, lg, 0.7) : bell (lf, lg, q (lg)));
            put (mg != 0, bell (mf, mg, q (mg)));
            put (hg != 0, on (7) ? highShelf (hf, hg, 0.7) : bell (hf, hg, q (hg)));
            put (on (8), highPass (50)); put (on (8), lowPass (15000));
            break;
        }
        case uSkylark:
        {
            put (o (0) != 0, bell (10, o (0), 0.45)); put (o (1) != 0, bell (40, o (1), 0.6));
            put (o (2) != 0, bell (160, o (2), 0.6)); put (o (3) != 0, bell (650, o (3), 0.6));
            put (o (4) != 0, highShelf1 (2500, o (4)));
            const double af = pick (5, { 0, 2500, 5000, 10000, 15000, 20000, 40000 });
            put (af > 0 && o (6) > 0, highShelf (std::max (af, 1.0), o (6), 0.55));
            break;
        }
        case uVoltaic:
        {
            auto q = [] (double g) { return 0.45 + 1.35 * std::abs (g) / 12; };
            put (o (0) > 25.5, highPass (o (0)));                                     // fully left is off
            put (o (1) != 0, lowShelf1 (90, o (1)));
            put (o (3) != 0, bell (o (2), o (3), q (o (3)))); put (o (5) != 0, bell (o (4), o (5), q (o (5))));
            put (o (7) != 0, highShelf (o (6), o (7), 0.6));
            break;
        }
        case uSnapParam:
        {
            auto band = [&] (int at, int shelfAt, bool low)
            {
                const double f = o (at), g = o (at + 1), q = o (at + 2);
                if (on (at + 3)) put (true, notch (f, 3 * q));              // a notch is narrower than a bell at the same Q
                else if (shelfAt >= 0 && on (shelfAt)) put (g != 0, low ? lowShelf (f, g, 0.7) : highShelf (f, g, 0.7));
                else put (g != 0, bell (f, g, q));
            };
            band (0, 4, true); band (5, -1, false); band (9, 13, false);
            break;
        }
        case uHalden:
        {
            auto band = [&] (int at, int bellAt, bool low)
            {
                const double f = o (at), g = o (at + 1);
                if (bellAt < 0 || on (bellAt)) put (g != 0, bell (f, g, octavesToQ (o (at + 2))));
                else put (g != 0, low ? lowShelf1 (f, g) : highShelf1 (f, g));        // about 4 dB per octave
            };
            band (0, 3, true); band (4, -1, false); band (7, -1, false); band (10, 13, false);
            break;
        }
        case uAtelier:
            put (o (1) != 0, on (2) ? bell (o (0), o (1), 0.8) : lowShelf (o (0), o (1), 0.65));
            put (o (4) != 0, bell (o (3), o (4), 0.9));
            put (o (6) != 0, on (7) ? bell (o (5), o (6), 0.8) : highShelf (o (5), o (6), 0.65));
            break;
        default: break;
    }
    return n;
}

// which circuit colours a unit: the distortion part only, added to the clean signal by DRIVE
enum class Colour { tube, iron, discrete, clean };
inline Colour colourOf (int unit)
{
    switch (unit)
    {
        case uBluebell: case uIvory: case uAtelier: case uVoltaic: return Colour::tube;
        case uMarlow: case uHalden: return Colour::iron;
        case uRidgeline: return Colour::discrete;
        default: return Colour::clean;
    }
}
inline double driveOf (int unit, const float* v)
{
    const double d = v[cDrive] / 100.0;
    return unit == uAtelier && v[cOwn + 8] < 0.5f ? 0.0 : d;          // the Atelier's tube is behind its COLOUR switch
}

// ---------------------------------------------------------------- the rack
class Processor
{
public:
    Processor() : value ((size_t) kParamsTotal())
    {
        for (size_t i = 0; i < value.size(); ++i) value[i].store (table().c[i].def, std::memory_order_relaxed);
        for (int u = 0; u < kUnits; ++u) unit[(size_t) u].init (u);
        prepare (48000);
    }

    float get (int i) const { return value[(size_t) i].load (std::memory_order_relaxed); }
    void set (int i, float v)
    {
        const auto& c = table().c[(size_t) i];
        if (! std::isfinite (v)) v = c.def;
        v = std::clamp (v, c.lo, c.hi);
        if (c.kind == Kind::step || c.kind == Kind::toggle) v = std::round (v);
        value[(size_t) i].store (v, std::memory_order_relaxed);
    }
    double sampleRate() const { return sr.load(); }

    void prepare (double rate)
    {
        sr = rate > 0 ? rate : 48000;
        const double block = kBlock / sr.load();
        glide = 1.0 - std::exp (-block / 0.012);
        for (auto& u : unit) { u.snap (*this); }
        for (int s = 0; s < kSlots; ++s) order[(size_t) s] = slotUnit (s);
        inG = dbToGain (get (pInput)); outG = dbToGain (get (pOutput));
        gate = 1; phase = 0;
        inPeak = outPeak = 0;
    }

    void process (float* l, float* r, int n)
    {
        float* io[2] = { l, r };
        float pi = 0, po = 0;
        for (int at = 0; at < n;)
        {
            if (phase == 0) tick();
            const int m = std::min (n - at, kBlock - phase);
            for (int ch = 0; ch < 2; ++ch)
            {
                auto& b = buf[(size_t) ch];
                for (int i = 0; i < m; ++i)
                {
                    float x = io[ch][at + i];
                    if (! std::isfinite (x)) x = 0;
                    const double g = inFrom + (inG - inFrom) * (phase + i + 1) / kBlock;
                    b[(size_t) i] = x * g;
                    pi = std::max (pi, std::abs ((float) b[(size_t) i]));
                }
            }
            tapIn.push (buf[0].data(), buf[1].data(), m);
            for (int s = 0; s < kSlots; ++s)
                if (order[(size_t) s] >= 0) unit[(size_t) order[(size_t) s]].process (buf, m, phase, sr);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < m; ++i)
                {
                    const double t = (double) (phase + i + 1) / kBlock;
                    const double y = buf[(size_t) ch][(size_t) i] * (outFrom + (outG - outFrom) * t) * (gateFrom + (gate - gateFrom) * t);
                    io[ch][at + i] = (float) y; buf[(size_t) ch][(size_t) i] = y;
                    po = std::max (po, std::abs ((float) y));
                }
            tapOut.push (buf[0].data(), buf[1].data(), m);
            at += m; phase = (phase + m) % kBlock;
        }
        if (pi > inPeak.load()) inPeak = pi;
        if (po > outPeak.load()) outPeak = po;
    }

    // peaks since the last look (the face's meters)
    std::atomic<float> inPeak { 0 }, outPeak { 0 };

    // the last samples in and out of the rack, both channels, for the face's spectrum
    struct Tap
    {
        static constexpr int size = 262144;
        std::vector<std::atomic<float>> l = std::vector<std::atomic<float>> ((size_t) size), r = std::vector<std::atomic<float>> ((size_t) size);
        std::atomic<unsigned> at { 0 };
        void push (const double* a, const double* b, int n)
        {
            unsigned w = at.load (std::memory_order_relaxed);
            for (int i = 0; i < n; ++i, ++w) { l[w % size].store ((float) a[i], std::memory_order_relaxed); r[w % size].store ((float) b[i], std::memory_order_relaxed); }
            at.store (w, std::memory_order_release);
        }
    };
    Tap tapIn, tapOut;

    // The magnitude (dB) of one unit, or of the whole rack, at hz with the current settings: the real filters, so what
    // the face draws is what the signal gets. Any thread but the audio one.
    double unitDb (int u, double hz) const
    {
        const auto& t = table();
        const int f = t.first[(size_t) u], n = t.count (u);
        std::array<float, 80> v {};
        for (int i = 0; i < n; ++i) v[(size_t) i] = get (f + i);
        return unitDb (u, v.data(), hz, sr);
    }
    static double unitDb (int u, const float* v, double hz, double rate, int ch = 0)
    {
        if (v[cIn] < 0.5f) return 0;
        Protos p; const int n = bands (u, v, ch, p);
        double m = 1;
        for (int i = 0; i < n; ++i) if (p[(size_t) i].hz > 0) m *= match (p[(size_t) i], rate).mag2 (2 * kPi * hz / rate);
        return 10 * std::log10 (std::max (m, 1e-18)) + v[cTrim];
    }
    // the same for a whole row of frequencies (the bands are fitted once): adds into db
    void addCurve (int u, const std::vector<double>& hz, std::vector<double>& db, int ch = 0) const
    {
        std::array<float, 80> v {};
        for (int i = 0; i < table().count (u); ++i) v[(size_t) i] = get (param (u, i));
        if (v[cIn] < 0.5f) return;
        const double rate = sr;
        Protos p; const int n = bands (u, v.data(), ch, p);
        for (auto& d : db) d += v[cTrim];
        for (int i = 0; i < n; ++i) if (p[(size_t) i].hz > 0)
        {
            const auto c = match (p[(size_t) i], rate);
            for (size_t k = 0; k < hz.size(); ++k) db[k] += 10 * std::log10 (std::max (1e-9, c.mag2 (2 * kPi * hz[k] / rate)));
        }
    }
    // where a unit's bands sit (Hz), only those doing something
    std::vector<double> bandCentres (int u) const
    {
        std::array<float, 80> v {};
        for (int i = 0; i < table().count (u); ++i) v[(size_t) i] = get (param (u, i));
        std::vector<double> c; if (v[cIn] < 0.5f) return c;
        Protos p; const int n = bands (u, v.data(), 0, p);
        for (int i = 0; i < n; ++i) if (p[(size_t) i].hz > 0) c.push_back (p[(size_t) i].hz);
        return c;
    }
    double rackDb (double hz) const
    {
        double d = get (pInput) + get (pOutput);
        for (int s = 0; s < kSlots; ++s) if (const int u = slotUnit (s); u >= 0) d += unitDb (u, hz);
        return d;
    }
    // the unit in slot s, or -1. A unit exists once: if two slots ask for it, the first has it.
    int slotUnit (int s) const
    {
        const int u = (int) std::lround (get (pSlot1 + s)) - 1;
        for (int k = 0; k < s; ++k) if ((int) std::lround (get (pSlot1 + k)) - 1 == u) return -1;
        return u;
    }

    static constexpr int kBlock = 32;     // controls move every 32 samples

private:
    using Buf = std::array<std::array<double, kBlock>, 2>;

    struct Bank
    {
        struct Sec { Coef c; double z1 = 0, z2 = 0; Proto p {}; };
        std::array<std::array<Sec, kMaxSections>, 2> s;
        int n = 0;
        void clear() { for (auto& ch : s) for (auto& x : ch) x.z1 = x.z2 = 0; }
        void run (int ch, double* x, int m)
        {
            for (int k = 0; k < n; ++k)
            {
                auto& q = s[(size_t) ch][(size_t) k];
                if (! q.c.active) continue;
                const Coef c = q.c; double z1 = q.z1, z2 = q.z2;
                for (int i = 0; i < m; ++i)
                {
                    const double in = x[i], y = c.b0 * in + z1;
                    z1 = c.b1 * in - c.a1 * y + z2; z2 = c.b2 * in - c.a2 * y;
                    x[i] = y;
                }
                q.z1 = std::abs (z1) < 1e-30 ? 0 : z1; q.z2 = std::abs (z2) < 1e-30 ? 0 : z2;
            }
        }
    };

    struct UnitState
    {
        int id = 0, first = 0, n = 0;
        std::array<float, 80> now {};        // smoothed values
        Bank bank, old;
        double fade = 1, wet = 1, wetFrom = 1, drive = 0, driveFrom = 0, trim = 1, trimFrom = 1;   // fade: old bank to new
        std::array<ufx::adaa::Shaper<ufx::adaa::PolyColour>, 2> even;
        std::array<ufx::adaa::Shaper<ufx::adaa::TanhResidual>, 2> odd;
        std::array<double, 2> low { 0, 0 }, dc { 0, 0 };

        void init (int u)
        {
            id = u; first = table().first[(size_t) u]; n = table().count (u);
            for (auto& e : even) { e.curve.a = 0.25; e.curve.b = 0.08; e.curve.lim = 1.5; e.reset(); }
            for (auto& x : odd) { x.curve.d = colourOf (u) == Colour::iron ? 2.2 : 1.4; x.reset(); }
        }
        double builtAt = 0;
        void build (double rate)
        {
            const bool all = rate != builtAt; builtAt = rate;
            Protos p;
            for (int ch = 0; ch < 2; ++ch)
            {
                bank.n = bands (id, now.data(), ch, p);
                for (int k = 0; k < bank.n; ++k)
                {
                    auto& s = bank.s[(size_t) ch][(size_t) k];
                    if (! all && p[(size_t) k] == s.p) continue;       // only the bands that moved
                    s.p = p[(size_t) k];
                    if (p[(size_t) k].hz > 0) s.c = match (p[(size_t) k], rate);
                    else { s.c = {}; s.z1 = s.z2 = 0; }
                }
            }
        }
        void snap (const Processor& e)
        {
            for (int i = 0; i < n; ++i) now[(size_t) i] = e.get (first + i);
            bank.clear(); old.clear(); fade = 1;
            build (e.sr);
            wet = wetFrom = now[cIn] > 0.5f ? 1 : 0; drive = driveFrom = driveOf (id, now.data()); trim = trimFrom = dbToGain (now[cTrim]);
            low = {}; dc = {};
            for (auto& x : even) x.reset();
            for (auto& x : odd) x.reset();
        }
        // moves the smoothed values one block on
        void tick (const Processor& e)
        {
            const auto& t = table();
            bool moved = false, jumped = false;
            for (int i = cOwn; i < n; ++i)
            {
                const auto& c = t.c[(size_t) (first + i)];
                const float to = e.get (first + i); float& x = now[(size_t) i];
                if (x == to) continue;
                if (c.kind == Kind::step || c.kind == Kind::toggle) { if (fade >= 1) jumped = true; continue; }
                if (c.log) { x *= (float) std::pow ((double) to / x, e.glide); if (std::abs (x / to - 1) < 5e-4f) x = to; }
                else { x += (to - x) * (float) e.glide; if (std::abs (x - to) < 2e-3f) x = to; }
                moved = true;
            }
            if (jumped)
            {
                // a switch: run the old settings beside the new ones and cross-fade over about 10 ms
                old = bank; fade = 0;
                for (int i = cOwn; i < n; ++i)
                {
                    const auto k = t.c[(size_t) (first + i)].kind;
                    if (k == Kind::step || k == Kind::toggle) now[(size_t) i] = e.get (first + i);
                }
            }
            if (moved || jumped) build (e.sr);
            now[cIn] = e.get (first + cIn); now[cDrive] = e.get (first + cDrive); now[cTrim] = e.get (first + cTrim);
            auto go = [&e] (double& from, double& x, double to) { from = x; x += (to - x) * e.glide; if (std::abs (x - to) < 1e-5) x = to; };
            go (wetFrom, wet, now[cIn] > 0.5f ? 1.0 : 0.0); go (driveFrom, drive, driveOf (id, now.data())); go (trimFrom, trim, dbToGain (now[cTrim]));
        }
        void process (Buf& b, int m, int phase, double rate)
        {
            if (wet == 0 && wetFrom == 0) return;
            const double step = 1.0 / (0.010 * rate), lowK = 1 - std::exp (-2 * kPi * 180 / rate), dcK = 1 - std::exp (-2 * kPi * 6 / rate);
            const auto col = colourOf (id);
            for (int ch = 0; ch < 2; ++ch)
            {
                std::array<double, kBlock> y, o;
                const auto c = (size_t) ch;
                for (int i = 0; i < m; ++i) y[(size_t) i] = o[(size_t) i] = b[c][(size_t) i];
                bank.run (ch, y.data(), m);
                if (fade < 1)
                {
                    old.run (ch, o.data(), m);
                    for (int i = 0; i < m; ++i) { const double f = std::min (1.0, fade + step * (i + 1)); y[(size_t) i] = o[(size_t) i] + (y[(size_t) i] - o[(size_t) i]) * f; }
                }
                for (int i = 0; i < m; ++i)
                {
                    const double t = (double) (phase + i + 1) / kBlock;
                    double x = y[(size_t) i];
                    if (drive > 0 || driveFrom > 0)
                    {
                        low[c] += (x - low[c]) * lowK;
                        double d = 0;
                        switch (col)
                        {
                            case Colour::tube:     d = even[c].process (x); break;
                            case Colour::iron:     d = 0.35 * even[c].process (x) + odd[c].process (low[c]); break;   // iron works hardest in the lows
                            case Colour::discrete: d = 0.8 * odd[c].process (x) + 0.2 * even[c].process (x); break;
                            case Colour::clean:    d = 0.5 * odd[c].process (x); break;
                        }
                        dc[c] += (d - dc[c]) * dcK;
                        x += (d - dc[c]) * (driveFrom + (drive - driveFrom) * t);
                    }
                    x *= trimFrom + (trim - trimFrom) * t;
                    double& io = b[c][(size_t) i];
                    io += (x - io) * (wetFrom + (wet - wetFrom) * t);
                }
            }
            if (fade < 1) fade = std::min (1.0, fade + step * m);
        }
    };

    void tick()
    {
        auto go = [this] (double& from, double& x, double to) { from = x; x += (to - x) * glide; if (std::abs (x - to) < 1e-5) x = to; };
        go (inFrom, inG, dbToGain (get (pInput))); go (outFrom, outG, dbToGain (get (pOutput)));
        // a rack change: dip to silence for a few milliseconds, swap the units, come back
        std::array<int, kSlots> want;
        for (int s = 0; s < kSlots; ++s) want[(size_t) s] = slotUnit (s);
        const bool change = want != order;
        const double ramp = kBlock / (0.004 * sr.load());
        gateFrom = gate;
        if (change && gate <= 0)
        {
            for (int u : want) if (u >= 0 && std::find (order.begin(), order.end(), u) == order.end()) unit[(size_t) u].snap (*this);
            order = want;
        }
        gate = change && gateFrom > 0 ? std::max (0.0, gate - ramp) : std::min (1.0, gate + ramp);
        for (int u : order) if (u >= 0) unit[(size_t) u].tick (*this);
    }

    std::vector<std::atomic<float>> value;
    std::array<UnitState, kUnits> unit;
    std::array<int, kSlots> order {};
    Buf buf {};
    std::atomic<double> sr { 48000 };
    double glide = 0.1, inG = 1, inFrom = 1, outG = 1, outFrom = 1, gate = 1, gateFrom = 1;
    int phase = 0;
};

// by index, for hosts (id, name, lo, hi and def are in paramInfo())
inline const std::vector<Control>& paramInfo() { return table().c; }
inline float getParam (const Processor& p, int i) { return p.get (i); }
inline void setParam (Processor& p, int i, float v) { p.set (i, v); }

// ---------------------------------------------------------------- starting racks
struct Preset { const char* name; std::vector<std::pair<const char*, float>> set; };
inline const std::vector<Preset>& presets()
{
    // slot numbers count from 1 in units() order; everything not named here goes to its default
    static const std::vector<Preset> p {
        { "Flat strip", {} },
        { "Vocal, clear and airy", { { "slot1", 9 }, { "slot2", 1 }, { "slot3", 8 }, { "slot4", 0 }, { "voltaic_hpf", 95 }, { "voltaic_lmf", 280 }, { "voltaic_lmg", -3 },
            { "marlow_mf", 4 }, { "marlow_mg", 2.5f }, { "skylark_airf", 5 }, { "skylark_airg", 5 } } },
        { "Kick, boost and scoop", { { "slot1", 2 }, { "slot2", 7 }, { "slot3", 0 }, { "slot4", 0 }, { "bluebell_lf", 2 }, { "bluebell_lb", 8 }, { "bluebell_la", 5 },
            { "ridge_mf", 5 }, { "ridge_mg", 7 } } },
        { "Snare crack", { { "slot1", 7 }, { "slot2", 1 }, { "slot3", 0 }, { "slot4", 0 }, { "ridge_lf", 4 }, { "ridge_lg", 7 }, { "ridge_hf", 1 }, { "ridge_hg", 8 }, { "marlow_hpf", 1 }, { "marlow_drive", 45 } } },
        { "Guitar, sit in the mix", { { "slot1", 7 }, { "slot2", 11 }, { "slot3", 0 }, { "slot4", 0 }, { "ridge_mf", 5 }, { "ridge_mg", 6 }, { "ridge_fltr", 1 },
            { "halden_lmf", 320 }, { "halden_lmg", -2.5f }, { "halden_lmw", 1.2f } } },
        { "Bass, round and solid", { { "slot1", 3 }, { "slot2", 1 }, { "slot3", 0 }, { "slot4", 0 }, { "ivory_lf", 2 }, { "ivory_lb", 4 }, { "ivory_la", 3 }, { "marlow_mf", 2 }, { "marlow_mg", 3 }, { "marlow_drive", 50 } } },
        { "Mix bus, gentle smile", { { "slot1", 2 }, { "slot2", 8 }, { "slot3", 0 }, { "slot4", 0 }, { "bluebell_lf", 1 }, { "bluebell_lb", 2 }, { "bluebell_hf", 6 }, { "bluebell_hb", 1.5f }, { "bluebell_bw", 8 },
            { "skylark_airf", 6 }, { "skylark_airg", 2.5f } } },
        { "Tube colour", { { "slot1", 12 }, { "slot2", 2 }, { "slot3", 0 }, { "slot4", 0 }, { "atelier_col", 1 }, { "atelier_drive", 60 }, { "atelier_lg", 1.5f }, { "bluebell_drive", 50 } } },
        { "Room and monitor graphic", { { "slot1", 4 }, { "slot2", 10 }, { "slot3", 0 }, { "slot4", 0 }, { "snap31_rng", 1 } } },
        { "Live feedback hunter", { { "slot1", 6 }, { "slot2", 10 }, { "slot3", 0 }, { "slot4", 0 }, { "road31_lc", 1 }, { "snapp3_mn", 1 }, { "snapp3_mf", 2500 }, { "snapp3_mq", 6 } } },
    };
    return p;
}

// ---------------------------------------------------------------- presets for one unit
// Named by the unit's own control ids; a graphic gives its faders in one row (both channels of a dual get the same).
// They come from tests/CharacterSweep.cpp, which measures the units and matches them to mixing jobs (docs/CHARACTER.md);
// each unit's list starts with what it is best at. Switches count from 0. Loading one sets every control of that unit except IN, the ones not named here to their defaults.
struct UnitPreset { int unit; const char* name; std::vector<std::pair<const char*, float>> set; std::vector<float> faders = {}; };
inline const std::vector<UnitPreset>& unitPresets()
{
    static const std::vector<UnitPreset> p {
        { uMarlow, "Desk glue", { { "drive", 55 }, { "trim", -0.5f }, { "lg", 1.5f }, { "mf", 5 }, { "mg", 0.5f }, { "hg", 1.5f } } },
        { uMarlow, "Snare, body and crack", { { "drive", 55 }, { "trim", -1.5f }, { "hpf", 1 }, { "lf", 3 }, { "lg", 2 }, { "lpk", 1 }, { "mf", 4 }, { "mg", 3 }, { "hg", 2.5f }, { "hpk", 1 } } },
        { uMarlow, "Mix bus smile", { { "drive", 20 }, { "trim", -0.5f }, { "lg", 2 }, { "mf", 5 }, { "mg", 0.5f }, { "hg", 2 } } },
        { uMarlow, "Lead vocal, warm", { { "drive", 20 }, { "trim", -1 }, { "hpf", 1 }, { "lf", 3 }, { "lg", 1 }, { "lpk", 1 }, { "mf", 4 }, { "mg", 2.5f }, { "hg", 2.5f } } },
        { uMarlow, "Low end trick", { { "drive", 20 }, { "trim", 0.5f }, { "lf", 1 }, { "lg", 3.5f }, { "mf", 1 }, { "mg", -2.5f } } },
        { uMarlow, "Lead vocal, open and clear", { { "drive", 20 }, { "trim", 0.5f }, { "hpf", 1 }, { "lf", 3 }, { "lg", -3.5f }, { "lpk", 1 }, { "mf", 4 }, { "mg", 2 }, { "hg", 4 } } },
        { uBluebell, "Dark and vintage", { { "drive", 65 }, { "trim", 0.5f }, { "lf", 5 }, { "lb", 1 }, { "hf", 3 }, { "hb", 0.5f }, { "ha", 5 }, { "haf", 2 } } },
        { uBluebell, "Bass, round", { { "drive", 25 }, { "lf", 3 }, { "lb", 3.5f }, { "hf", 2 }, { "hb", 0.5f }, { "ha", 3.5f }, { "haf", 1 } } },
        { uBluebell, "Tube vocal, silky top", { { "drive", 25 }, { "trim", -1 }, { "lf", 6 }, { "lb", 0.5f }, { "la", 0.5f }, { "hb", 3 }, { "bw", 10 } } },
        { uBluebell, "Strings, warm and wide", { { "drive", 25 }, { "trim", -0.5f }, { "lf", 6 }, { "lb", 3 }, { "la", 3 }, { "hf", 6 }, { "hb", 1.5f } } },
        { uBluebell, "Mix bus smile", { { "drive", 10 }, { "trim", -0.5f }, { "lf", 3 }, { "lb", 1.5f }, { "hf", 6 }, { "hb", 1.5f }, { "bw", 10 } } },
        { uBluebell, "Sub lift", { { "drive", 0 }, { "lf", 1 }, { "lb", 5 }, { "la", 1 } } },
        { uIvory, "Dark and vintage", { { "drive", 65 }, { "trim", 0.5f }, { "lf", 6 }, { "lb", 1 }, { "hf", 3 }, { "hb", 0.5f }, { "ha", 4 }, { "haf", 2 } } },
        { uIvory, "Desk glue", { { "drive", 25 }, { "trim", -0.5f }, { "lf", 3 }, { "lb", 1.5f }, { "hf", 5 }, { "hb", 1.5f }, { "bw", 10 } } },
        { uIvory, "Bass, round", { { "drive", 25 }, { "trim", 0.5f }, { "lf", 3 }, { "lb", 4 }, { "ha", 2.5f }, { "haf", 1 } } },
        { uIvory, "Tube vocal, silky top", { { "drive", 25 }, { "trim", -1 }, { "lf", 6 }, { "lb", 0.5f }, { "hb", 3.5f }, { "bw", 10 } } },
        { uIvory, "Kick, deep and scooped", { { "drive", 25 }, { "trim", 0.5f }, { "lf", 3 }, { "lb", 8 }, { "la", 5 } } },
        { uIvory, "Quiet listening", { { "drive", 0 }, { "trim", -1 }, { "lb", 5.5f }, { "la", 1 }, { "hf", 6 }, { "hb", 4 }, { "bw", 8.5f } } },
        { uSnapDual31, "Telephone", { { "trim", 4 }, { "lc", 1 } }, { -3.5f, -4, -5, -5.5f, -6.5f, -7, -7.5f, -7, -6, -6, -4.5f, -5, -1.5f, 0.5f, 1, 2, 3, 2.5f, 3, 3.5f, 2.5f, 3, -0.5f, -3, -4.5f, -3.5f, -6.5f, -10, -12, -12, -12 } },
        { uSnapDual31, "Acoustic guitar sparkle", { { "trim", 1 }, { "lc", 1 } }, { 1.5f, -2, -4, -6, -4.5f, -3, -1, -1.5f, -2, -2, -2, -1.5f, -1, -1, -0.5f, -0.5f, -0.5f, 0, -0.5f, 0, 0, 0, 0.5f, 0.5f, 1, 1, 1.5f, 1.5f, 2, 2, 3 } },
        { uSnapDual31, "Acoustic guitar DI fix", { { "trim", 1 } }, { -3, -2.5f, -2.5f, -2.5f, -2, -1, -0.5f, 0, 0.5f, 1, 0, 0, -1, -1.5f, -1, -1, 0, -1, -1.5f, -2, -2, -3, -2, -1.5f, 0, 0.5f, 1.5f, 1.5f, 2, 2, 2.5f } },
        { uSnapDual31, "Boxy room", { { "trim", 1 } }, { -1.5f, -1.5f, -1.5f, -1.5f, 0, 1.5f, -0.5f, -2.5f, -1, 0.5f, -0.5f, -2, -3.5f, -1.5f, -0.5f, 0, 0, 0, 0, 0, -0.5f, -0.5f, -1, 0, 0, 0, 0.5f, 0.5f, 1, 0.5f, 1 } },
        { uSnapDual31, "Boomy hall", { { "trim", 1 } }, { -4, -3, -3, -3.5f, -1.5f, 0, -1.5f, -3.5f, -3, -3, -1, -0.5f, -0.5f, -1.5f, -1, -0.5f, 0, 0, 0, 0.5f, 0, 1, 0.5f, 0.5f, 0.5f, 0, 0.5f, 0, 0.5f, 0.5f, 0 } },
        { uSnapDual31, "Piano, less mud", {}, { 0.5f, 0, 0.5f, 0, 0.5f, 0, 0.5f, 0, 0, -0.5f, -1.5f, -2.5f, -2, -1.5f, -1, -0.5f, -0.5f, 0, 0, 0.5f, 0.5f, 1, 1, 1, 1, 1, 1, 1, 1.5f, 1, 2 } },
        { uSnapDual15, "Wedge, before feedback", { { "trim", 1.5f }, { "lc", 1 } }, { -1, -7, -4.5f, -2, -1, -2, -2, 0, 0.5f, 1.5f, -2.5f, 0.5f, -2, 0.5f, -3 } },
        { uSnapDual15, "PA, warm start", { { "trim", 0.5f } }, { -0.5f, 1.5f, 2.5f, 1.5f, 0, -1.5f, -0.5f, 0, 0, -0.5f, -1.5f, -1.5f, -0.5f, 0.5f, 1 } },
        { uSnapDual15, "Acoustic guitar DI fix", { { "trim", 1 } }, { -4, -3, -1, 0, 1, 0, -2, -0.5f, -1, -2, -3, -1.5f, 1, 2, 3 } },
        { uSnapDual15, "Acoustic guitar sparkle", { { "trim", 1 }, { "lc", 1 } }, { 0, -8, -2, -0.5f, -2.5f, -1.5f, -1, 0, -0.5f, 0, 0, 0.5f, 1, 1.5f, 3.5f } },
        { uSnapDual15, "Piano, less mud", {}, { 0.5f, 0.5f, 0, 0.5f, -0.5f, -3, -1.5f, -0.5f, 0, 0.5f, 1, 1, 1, 1, 2 } },
        { uSnapDual15, "De-mud", { { "trim", 1 } }, { 0, 0, 0, -0.5f, -0.5f, -3.5f, -2, -0.5f, 0, 0, 0, 0, 0, 0, 0 } },
        { uRoadcase, "Telephone", { { "trim", 4 }, { "lc", 1 } }, { -3.5f, -4, -5, -5.5f, -6.5f, -7, -7.5f, -7, -6, -6, -4.5f, -5, -1.5f, 0.5f, 1, 2, 3, 2.5f, 3, 3.5f, 2.5f, 3, -0.5f, -3, -4.5f, -3.5f, -6.5f, -10, -12, -12, -12 } },
        { uRoadcase, "Wedge, before feedback", { { "trim", 1.5f }, { "lc", 1 } }, { 1.5f, -1.5f, -4, -6, -5, -4, -3.5f, -1.5f, -2, -1.5f, -0.5f, -2, -2.5f, -1.5f, -0.5f, 0, 0, 0.5f, 0.5f, 1, -0.5f, -2, -1, 0.5f, -1, -2, -0.5f, 0.5f, -1, -2, -3 } },
        { uRoadcase, "Boomy hall", { { "trim", 1 } }, { -4, -3, -3, -3.5f, -1.5f, 0, -1.5f, -3.5f, -3, -3, -1, -0.5f, -0.5f, -1.5f, -1, -0.5f, 0, 0, 0, 0.5f, 0, 1, 0.5f, 0.5f, 0.5f, 0, 0.5f, 0, 0.5f, 0.5f, 0 } },
        { uRoadcase, "PA, warm start", { { "trim", 0.5f } }, { 0, 0, 0.5f, 1.5f, 1.5f, 2, 2, 1, 1, 0, -0.5f, -1, -1, -0.5f, 0, 0, 0, 0, 0, -0.5f, -1, -1.5f, -1.5f, -1.5f, -1, 0, 0, 0, 0.5f, 1, 0.5f } },
        { uRoadcase, "Boxy room", { { "trim", 1 } }, { -1.5f, -1.5f, -1.5f, -1.5f, 0, 1.5f, -0.5f, -2.5f, -1, 0.5f, -0.5f, -2, -3.5f, -1.5f, -0.5f, 0, 0, 0, 0, 0, -0.5f, -0.5f, -1, 0, 0, 0, 0.5f, 0.5f, 1, 0.5f, 1 } },
        { uRoadcase, "Podcast voice", { { "drive", 60 }, { "lc", 1 } }, { 1.5f, -1.5f, -4, -6.5f, -4.5f, -3, -2, 0, 2.5f, 1, 0, -1, -2, -1.5f, -1, -1, 0, 0, 0, 1, 1, 2, 2, 1.5f, 0.5f, 0, 0, 0, 0, 0.5f, 0 } },
        { uRidgeline, "Electric guitar bite", { { "drive", 75 }, { "trim", -1 }, { "lf", 2 }, { "lg", 2 }, { "mf", 5 }, { "mg", 7 }, { "hf", 6 }, { "hg", 7 }, { "fltr", 1 } } },
        { uRidgeline, "Kick, deep and scooped", { { "drive", 75 }, { "trim", 0.5f }, { "lg", 7 }, { "lsh", 1 }, { "mf", 1 }, { "mg", 3 } } },
        { uRidgeline, "Heavy guitar, band-limited", { { "drive", 75 }, { "trim", -0.5f }, { "lf", 1 }, { "lg", 0 }, { "lsh", 1 }, { "mg", 6 }, { "hf", 6 }, { "hg", 2 } } },
        { uRidgeline, "Toms, less box", { { "drive", 30 }, { "trim", -0.5f }, { "lg", 7 }, { "mf", 1 }, { "mg", 2 }, { "hf", 1 }, { "hg", 7 } } },
        { uRidgeline, "Backing vocals, tucked in", { { "drive", 30 }, { "trim", 1.5f }, { "lg", 0 }, { "lsh", 1 }, { "mf", 5 }, { "mg", 4 }, { "hf", 6 }, { "hg", 8 }, { "hsh", 1 } } },
        { uRidgeline, "Lead vocal, warm", { { "drive", 30 }, { "trim", -0.5f }, { "lf", 2 }, { "lg", 2 }, { "mf", 5 }, { "mg", 6 }, { "hf", 4 }, { "hg", 9 }, { "hsh", 1 }, { "fltr", 1 } } },
        { uSkylark, "Vocal air", { { "b160", -1 }, { "b2k5", 0.5f }, { "airf", 3 }, { "airg", 5.5f } } },
        { uSkylark, "Sub lift", { { "bsub", 6.5f }, { "b40", 1.5f } } },
        { uSkylark, "Overheads, clean air", { { "trim", 0.5f }, { "bsub", -0.5f }, { "b40", 0.5f }, { "b160", -1.5f }, { "b650", -1.5f }, { "b2k5", 0.5f }, { "airf", 3 }, { "airg", 4.5f } } },
        { uSkylark, "Mastering polish", { { "bsub", 0.5f }, { "b40", 0.5f }, { "b650", -0.5f }, { "airf", 3 }, { "airg", 2 } } },
        { uSkylark, "Tame harsh top", { { "trim", 1 }, { "b2k5", -4.5f }, { "airf", 3 }, { "airg", 4 } } },
        { uSkylark, "Quiet listening", { { "trim", -1 }, { "bsub", 5 }, { "b40", 4 }, { "b160", 1 }, { "b650", -0.5f }, { "b2k5", -0.5f }, { "airf", 2 }, { "airg", 4 } } },
        { uVoltaic, "Parallel drum dirt", { { "drive", 65 }, { "trim", -0.5f }, { "lg", 1.5f }, { "lmf", 94 }, { "lmg", 4 }, { "hmf", 520 }, { "hmg", -4 }, { "hf", 3800 }, { "hg", 4.5f } } },
        { uVoltaic, "Bass, growl and definition", { { "drive", 65 }, { "trim", -0.5f }, { "lg", 1.5f }, { "lmf", 280 }, { "lmg", -3 }, { "hmf", 880 }, { "hmg", 3.5f } } },
        { uVoltaic, "Heavy guitar, band-limited", { { "trim", -0.5f }, { "hpf", 27 }, { "lg", -0.5f }, { "lmf", 32 }, { "lmg", -6 }, { "hmf", 2100 }, { "hmg", 3 }, { "hf", 15000 }, { "hg", -7.5f } } },
        { uVoltaic, "Strings, warm and wide", { { "lg", 1 }, { "lmf", 180 }, { "lmg", 2 }, { "hmf", 2400 }, { "hmg", -2 }, { "hf", 8600 }, { "hg", 2.5f } } },
        { uVoltaic, "Synth lead edge", { { "drive", 65 }, { "trim", -0.5f }, { "hpf", 92 }, { "lmf", 90 }, { "lmg", -2.5f }, { "hmf", 2100 }, { "hmg", 3.5f }, { "hf", 3800 }, { "hg", 3 } } },
        { uVoltaic, "Low end trick", { { "drive", 10 }, { "trim", 1 }, { "lg", 3.5f }, { "lmf", 160 }, { "lmg", -2 }, { "hmf", 460 }, { "hmg", -1.5f } } },
        { uSnapParam, "Feedback at 2.5 kHz", { { "hf", 2500 }, { "hq", 4.7f }, { "hn", 1 } } },
        { uSnapParam, "Mains hum, 50 Hz", { { "lf", 50 }, { "lq", 1.5f }, { "ln", 1 } } },
        { uSnapParam, "Mains hum, 60 Hz", { { "lf", 60 }, { "lq", 1.5f }, { "ln", 1 } } },
        { uSnapParam, "Vocal, less honk", { { "trim", 1 }, { "lf", 490 }, { "lg", -0.5f }, { "mf", 870 }, { "mg", -4.5f }, { "mq", 1.1f } } },
        { uSnapParam, "De-mud", { { "trim", 1 }, { "lf", 280 }, { "lg", -2.5f }, { "lq", 0.8f }, { "mf", 290 }, { "mg", -1.5f } } },
        { uSnapParam, "Vocal air", { { "lf", 160 }, { "lg", -1 }, { "lq", 0.8f }, { "mf", 4300 }, { "mg", 0.5f }, { "mq", 0.6f }, { "hf", 8800 }, { "hg", 5 }, { "hs", 1 } } },
        { uHalden, "Kick, weight and click", { { "drive", 55 }, { "bf", 58 }, { "bg", 4.5f }, { "bw", 2 }, { "bb", 1 }, { "lmf", 360 }, { "lmg", -5 }, { "lmw", 1.8f }, { "hmf", 3700 }, { "hmg", 3.5f }, { "hmw", 2 } } },
        { uHalden, "Bass, growl and definition", { { "drive", 100 }, { "trim", -0.5f }, { "bf", 65 }, { "bg", 2 }, { "bw", 2 }, { "bb", 1 }, { "lmf", 250 }, { "lmg", -3 }, { "lmw", 1.5f }, { "hmf", 940 }, { "hmg", 3.5f }, { "hmw", 1.5f } } },
        { uHalden, "Snare, body and crack", { { "drive", 55 }, { "trim", -1.5f }, { "bg", -14 }, { "lmf", 150 }, { "lmg", 5.5f }, { "lmw", 1.8f }, { "tf", 4800 }, { "tg", 4 }, { "tw", 2 }, { "tb", 1 } } },
        { uHalden, "Podcast voice", { { "drive", 20 }, { "bf", 180 }, { "bg", -13 }, { "lmf", 120 }, { "lmg", 10 }, { "lmw", 1.5f }, { "hmf", 2800 }, { "hmg", 2.5f }, { "hmw", 1.5f } } },
        { uHalden, "Drum bus punch", { { "drive", 55 }, { "trim", -0.5f }, { "bf", 62 }, { "bg", 2 }, { "bw", 2 }, { "bb", 1 }, { "lmf", 360 }, { "lmg", -2 }, { "lmw", 1.4f }, { "hmf", 2900 }, { "hmg", 0.5f }, { "hmw", 2 }, { "tf", 6900 }, { "tg", 3.5f } } },
        { uHalden, "Toms, less box", { { "drive", 20 }, { "trim", -0.5f }, { "bf", 100 }, { "bg", 3.5f }, { "bw", 1.7f }, { "bb", 1 }, { "lmf", 420 }, { "lmg", -5 }, { "lmw", 1.5f }, { "hmf", 4300 }, { "hmg", 3 }, { "hmw", 1.9f }, { "tf", 3000 }, { "tg", 0.5f } } },
        { uAtelier, "Synth lead edge", { { "drive", 65 }, { "trim", -0.5f }, { "lf", 90 }, { "lg", -12.5f }, { "mf", 1700 }, { "mg", 2.5f }, { "hf", 2100 }, { "hg", 3 }, { "col", 1 } } },
        { uAtelier, "Electric guitar bite", { { "drive", 25 }, { "trim", -0.5f }, { "lf", 63 }, { "lg", -13 }, { "mf", 340 }, { "mg", -0.5f }, { "hf", 2700 }, { "hg", 3.5f }, { "hbell", 1 }, { "col", 1 } } },
        { uAtelier, "Kick, weight and click", { { "drive", 25 }, { "lf", 57 }, { "lg", 4.5f }, { "lbell", 1 }, { "mf", 360 }, { "mg", -5 }, { "hf", 3800 }, { "hg", 3.5f }, { "hbell", 1 }, { "col", 1 } } },
        { uAtelier, "Parallel drum dirt", { { "drive", 65 }, { "trim", -0.5f }, { "lf", 84 }, { "lg", 5 }, { "lbell", 1 }, { "mf", 520 }, { "mg", -4 }, { "hf", 3100 }, { "hg", 4 }, { "col", 1 } } },
        { uAtelier, "Drum bus punch", { { "drive", 25 }, { "lf", 64 }, { "lg", 2 }, { "lbell", 1 }, { "mf", 360 }, { "mg", -2 }, { "hf", 3500 }, { "hg", 2.5f }, { "col", 1 } } },
        { uAtelier, "Backing vocals, tucked in", { { "drive", 10 }, { "trim", 1.5f }, { "lf", 86 }, { "lg", -12.5f }, { "mf", 3000 }, { "mg", -3 }, { "hf", 15000 }, { "hg", 2 }, { "hbell", 1 }, { "col", 1 } } },
    };
    return p;
}
// the preset's value for every control of its unit, in local order (IN is not part of a preset)
inline std::vector<float> presetValues (const UnitPreset& p)
{
    const auto& t = table(); const int f = t.first[(size_t) p.unit], n = t.count (p.unit);
    std::vector<float> v; for (int i = 0; i < n; ++i) v.push_back (t.c[(size_t) (f + i)].def);
    for (auto& [id, x] : p.set) if (const int k = findParam (std::string (units()[(size_t) p.unit].id) + "_" + id); k >= 0) v[(size_t) (k - f)] = x;
    const int m = (int) p.faders.size();
    if (m > 0) for (int i = 0; i < m; ++i) for (int at = n - m + i; at >= cOwn + 2; at -= m) if (t.c[(size_t) (f + at)].kind == Kind::fader) v[(size_t) at] = p.faders[(size_t) i];
    return v;
}
}
