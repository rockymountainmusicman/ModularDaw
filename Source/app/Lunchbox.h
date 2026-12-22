#pragma once

// The 500-series lunchbox: ten slots for small modules, each with its own jacks on the patchbay ("500 1" to "500 10",
// top = its output, bottom = its input), so they patch like outboard. Three original module designs, voiced after the
// classic discrete 500-format circuits but copying none:
//   Ironline Pre   a discrete preamp: gain, a transformer you can lean on (Iron), a high-pass and a polarity switch
//   Quad EQ        four bands, shelves at each end and two peaks, with proportional Q (the more you boost or cut,
//                  the narrower the band), the punchy, forward kind of EQ
//   Cascade Comp   a VCA compressor with a New / Old switch (feed-forward, or feedback for a softer, older grip) and
//                  Thrust, a filter in the detector that lets the low end through so the kick does not pump the mix
// They are ordinary units, so they also fit a channel insert or a rack slot, save with sessions and undo with Ctrl Z.
#include "InsertRack.h"

namespace five
{
    // a biquad, stereo (RBJ cookbook)
    struct Bq
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z[2][2] {};
        void set (double nb0, double nb1, double nb2, double a0, double na1, double na2)
        {
            b0 = nb0 / a0; b1 = nb1 / a0; b2 = nb2 / a0; a1 = na1 / a0; a2 = na2 / a0;
        }
        void peak (double sr, double f, double db, double q)
        {
            const double A = std::pow (10.0, db / 40.0), w = juce::MathConstants<double>::twoPi * f / sr, al = std::sin (w) / (2 * q), c = std::cos (w);
            set (1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
        }
        void shelf (double sr, double f, double db, bool high)
        {
            const double A = std::pow (10.0, db / 40.0), w = juce::MathConstants<double>::twoPi * f / sr, c = std::cos (w);
            const double al = std::sin (w) / 2 * std::sqrt (2.0), s = 2 * std::sqrt (A) * al;
            if (high) set (A * ((A + 1) + (A - 1) * c + s), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - s),
                           (A + 1) - (A - 1) * c + s, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - s);
            else      set (A * ((A + 1) - (A - 1) * c + s), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - s),
                           (A + 1) + (A - 1) * c + s, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - s);
        }
        void highpass (double sr, double f)
        {
            const double w = juce::MathConstants<double>::twoPi * f / sr, al = std::sin (w) / (2 * 0.707), c = std::cos (w);
            set ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al);
        }
        float run (int ch, float x)
        {
            auto& s = z[ch];
            const double y = b0 * x + s[0];
            s[0] = b1 * x - a1 * y + s[1];
            s[1] = b2 * x - a2 * y;
            return (float) y;
        }
        void reset() { z[0][0] = z[0][1] = z[1][0] = z[1][1] = 0; }
    };

    inline juce::String onOff (double v) { return v > 0.5 ? "On" : "Off"; }
}

struct IronlinePre final : InsertUnit
{
    std::atomic<float> gain { 0.0f }, iron { 0.3f }, hpf { 20.0f }, polarity { 0.0f };

    juce::String kind() const override { return "IronlinePre"; }
    juce::String name() const override { return "Ironline Pre"; }
    std::vector<UnitParam> params() override
    {
        return { { "gain", "Gain", &gain, -12, 24, 0, 0, unittext::db },
                 { "iron", "Iron", &iron, 0, 1, 0.3f, 0, [] (double v) { return juce::String ((int) std::round (v * 100)) + "%"; } },
                 { "hpf", "HPF", &hpf, 20, 400, 20, 80, [] (double v) { return v < 21 ? juce::String ("Off") : unittext::hz (v); } },
                 { "pol", "Phase", &polarity, 0, 1, 0, 0, {}, true } };
    }
    void prepare (double sampleRate, int) override { sr = sampleRate; hp.reset(); lastHpf = -1; }
    void process (float* l, float* r, int n) override
    {
        const float f = hpf.load();
        if (f != lastHpf) { lastHpf = f; hp.highpass (sr, std::max (20.0f, f)); }
        const float g = mdaw::dbToGain (gain.load()) * (polarity.load() > 0.5f ? -1.0f : 1.0f);
        const float k = 0.2f + 2.8f * iron.load();   // how hard the transformer is pushed
        for (int i = 0; i < n; ++i)
            for (int ch = 0; ch < 2; ++ch)
            {
                float& x = ch == 0 ? l[i] : r[i];
                float v = x * g;
                if (f >= 21) v = hp.run (ch, v);
                // the transformer: soft, mostly odd-order rounding with a little even, and a low-end fattening as it saturates
                v = (std::tanh (k * (v + 0.06f * v * std::abs (v))) / k);
                x = v;
            }
    }
private:
    double sr = 48000;
    five::Bq hp;
    float lastHpf = -1;
};

struct QuadEq final : InsertUnit
{
    std::atomic<float> lf { 0 }, lfHz { 100 }, lmf { 0 }, lmfHz { 400 }, hmf { 0 }, hmfHz { 3000 }, hf { 0 }, hfHz { 10000 };

    juce::String kind() const override { return "QuadEQ"; }
    juce::String name() const override { return "Quad EQ"; }
    std::vector<UnitParam> params() override
    {
        return { { "lf", "LF", &lf, -12, 12, 0, 0, unittext::db },     { "lfHz", "LF freq", &lfHz, 30, 400, 100, 100, unittext::hz },
                 { "lmf", "LMF", &lmf, -12, 12, 0, 0, unittext::db },   { "lmfHz", "LMF freq", &lmfHz, 200, 2000, 400, 600, unittext::hz },
                 { "hmf", "HMF", &hmf, -12, 12, 0, 0, unittext::db },   { "hmfHz", "HMF freq", &hmfHz, 1500, 8000, 3000, 3500, unittext::hz },
                 { "hf", "HF", &hf, -12, 12, 0, 0, unittext::db },     { "hfHz", "HF freq", &hfHz, 3000, 16000, 10000, 8000, unittext::hz } };
    }
    void prepare (double sampleRate, int) override { sr = sampleRate; for (auto& b : bands) b.reset(); last.fill (-1000); }
    void process (float* l, float* r, int n) override
    {
        const std::array<float, 8> now { lf.load(), lfHz.load(), lmf.load(), lmfHz.load(), hmf.load(), hmfHz.load(), hf.load(), hfHz.load() };
        if (now != last)
        {
            last = now;
            auto q = [] (float g) { return 0.5 + 1.5 * std::min (1.0, std::abs (g) / 12.0); };   // proportional Q
            bands[0].shelf (sr, now[1], now[0], false);
            bands[1].peak (sr, now[3], now[2], q (now[2]));
            bands[2].peak (sr, now[5], now[4], q (now[4]));
            bands[3].shelf (sr, std::min ((double) now[7], sr * 0.45), now[6], true);
        }
        for (int b = 0; b < 4; ++b)
        {
            if (std::abs (now[(size_t) (b * 2)]) < 0.01f) continue;
            for (int i = 0; i < n; ++i) { l[i] = bands[(size_t) b].run (0, l[i]); r[i] = bands[(size_t) b].run (1, r[i]); }
        }
    }
private:
    double sr = 48000;
    std::array<five::Bq, 4> bands;
    std::array<float, 8> last {};
};

struct CascadeComp final : InsertUnit
{
    std::atomic<float> thresh { -12 }, ratio { 4 }, attackMs { 10 }, releaseMs { 200 }, makeup { 0 }, old { 0 }, thrust { 0 };

    juce::String kind() const override { return "CascadeComp"; }
    juce::String name() const override { return "Cascade Comp"; }
    std::vector<UnitParam> params() override
    {
        return { { "thresh", "Thr", &thresh, -40, 0, -12, 0, unittext::db },
                 { "ratio", "Ratio", &ratio, 1.2f, 20, 4, 4, [] (double v) { return juce::String (v, 1) + ":1"; } },
                 { "attack", "Atk", &attackMs, 0.1f, 50, 10, 5, unittext::ms },
                 { "release", "Rel", &releaseMs, 30, 1500, 200, 250, [] (double v) { return juce::String ((int) std::round (v)) + " ms"; } },
                 { "makeup", "Gain", &makeup, 0, 18, 0, 0, unittext::db },
                 { "old", "Old", &old, 0, 1, 0, 0, {}, true },
                 { "thrust", "Thrust", &thrust, 0, 1, 0, 0, {}, true } };
    }
    void prepare (double sampleRate, int) override { sr = sampleRate; env = 0; lastOut = 0; sc.highpass (sr, 90); }
    bool takesKey() const override { return true; }
    std::atomic<float> grDb { 0 };   // for a meter
    void process (float* l, float* r, int n) override
    {
        const float t = thresh.load(), rt = std::max (1.01f, ratio.load());
        const float att = (float) std::exp (-1.0 / (std::max (0.05f, attackMs.load()) * 0.001 * sr));
        const float rel = (float) std::exp (-1.0 / (std::max (5.0f, releaseMs.load()) * 0.001 * sr));
        const bool feedback = old.load() > 0.5f, tr = thrust.load() > 0.5f;
        const float mk = mdaw::dbToGain (makeup.load());
        float gr = 0;
        for (int i = 0; i < n; ++i)
        {
            // the detector hears the input (New) or the output (Old); Thrust lets the lows through it more quietly
            float d = keyL != nullptr ? std::max (std::abs (keyL[i]), std::abs (keyR[i]))   // keyed: the detector hears the key
                     : feedback ? lastOut : std::max (std::abs (l[i]), std::abs (r[i]));
            if (tr) d = 0.5f * std::abs (sc.run (0, d)) + 0.5f * d;
            const float level = mdaw::gainToDb (std::max (d, 1e-6f));
            const float over = std::max (0.0f, level - t);
            const float target = over * (1.0f - 1.0f / rt);
            env = target > env ? att * env + (1 - att) * target : rel * env + (1 - rel) * target;
            const float g = mdaw::dbToGain (-env) * mk;
            l[i] *= g; r[i] *= g;
            lastOut = std::max (std::abs (l[i]), std::abs (r[i])) / std::max (mk, 1e-6f);
            gr = std::max (gr, env);
        }
        grDb = gr;
    }
private:
    double sr = 48000;
    float env = 0, lastOut = 0;
    five::Bq sc;
};

inline std::shared_ptr<InsertUnit> makeFiveHundred (const juce::String& kind)
{
    if (kind == "IronlinePre") return std::make_shared<IronlinePre>();
    if (kind == "QuadEQ") return std::make_shared<QuadEq>();
    if (kind == "CascadeComp") return std::make_shared<CascadeComp>();
    return nullptr;
}
