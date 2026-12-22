#pragma once

// Utility units for the outboard rack (they also fit a channel insert slot):
//   Tone   a test generator: sine at any frequency, pink or white noise, at a set level (it replaces its input)
//   Align  polarity per side and a short delay (up to 20 ms), to line up two mics on one source
#include "InsertRack.h"

struct ToneUnit final : InsertUnit
{
    std::atomic<float> freq { 1000.0f }, level { -18.0f }, shape { 0.0f };   // shape: 0 sine, 1 pink noise, 2 white noise

    juce::String kind() const override { return "Tone"; }
    juce::String name() const override { return "Tone generator"; }
    std::vector<UnitParam> params() override
    {
        return { { "freq", "Freq", &freq, 20, 20000, 1000, 1000, unittext::hz },
                 { "level", "Level", &level, -60, 0, -18, 0, unittext::db },
                 { "shape", "Shape", &shape, 0, 2, 0, 0, [] (double v) { const int k = (int) std::round (v); return juce::String (k == 0 ? "Sine" : k == 1 ? "Pink noise" : "White noise"); } } };
    }

    void prepare (double sampleRate, int) override { sr = sampleRate; }

    void process (float* l, float* r, int n) override
    {
        const float g = mdaw::dbToGain (level.load());
        const int k = (int) std::round (shape.load());
        if (k == 0)
        {
            const double step = juce::MathConstants<double>::twoPi * std::clamp ((double) freq.load(), 1.0, sr * 0.49) / sr;
            for (int i = 0; i < n; ++i)
            {
                l[i] = r[i] = g * (float) std::sin (phase);
                phase += step;
                if (phase > juce::MathConstants<double>::twoPi) phase -= juce::MathConstants<double>::twoPi;
            }
            return;
        }
        for (int i = 0; i < n; ++i)
        {
            const float w = white();
            float v = w;
            if (k == 1)   // Paul Kellet's pink filter, scaled to about the same level as white noise
            {
                b0 = 0.99886f * b0 + w * 0.0555179f; b1 = 0.99332f * b1 + w * 0.0750759f; b2 = 0.96900f * b2 + w * 0.1538520f;
                b3 = 0.86650f * b3 + w * 0.3104856f; b4 = 0.55000f * b4 + w * 0.5329522f; b5 = -0.7616f * b5 - w * 0.0168980f;
                v = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f) * 0.11f;
                b6 = w * 0.115926f;
            }
            l[i] = r[i] = g * v;
        }
    }

private:
    double sr = 48000.0, phase = 0.0;
    uint32_t seed = 0x9e3779b9u;
    float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    float white() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return (float) seed * (2.0f / 4294967296.0f) - 1.0f; }
};

struct AlignUnit final : InsertUnit
{
    std::atomic<float> invertL { 0.0f }, invertR { 0.0f }, delayMs { 0.0f };

    juce::String kind() const override { return "Align"; }
    juce::String name() const override { return "Phase / align"; }
    std::vector<UnitParam> params() override
    {
        return { { "invL", "Phase L", &invertL, 0, 1, 0, 0, {}, true },
                 { "invR", "Phase R", &invertR, 0, 1, 0, 0, {}, true },
                 { "delay", "Delay", &delayMs, 0, 20, 0, 0, unittext::ms } };
    }

    void prepare (double sampleRate, int) override
    {
        sr = sampleRate;
        const size_t len = (size_t) std::ceil (sr * 0.021) + 2;
        bufL.assign (len, 0.0f); bufR.assign (len, 0.0f); w = 0;
    }

    void process (float* l, float* r, int n) override
    {
        if (bufL.empty()) return;
        const size_t len = bufL.size();
        const size_t d = std::min (len - 1, (size_t) std::lround (std::clamp (delayMs.load(), 0.0f, 20.0f) * 0.001 * sr));
        const float gl = invertL.load() > 0.5f ? -1.0f : 1.0f, gr = invertR.load() > 0.5f ? -1.0f : 1.0f;
        for (int i = 0; i < n; ++i)
        {
            bufL[w] = l[i]; bufR[w] = r[i];
            const size_t rd = (w + len - d) % len;
            l[i] = gl * bufL[rd]; r[i] = gr * bufR[rd];
            w = (w + 1) % len;
        }
    }

private:
    double sr = 48000.0;
    std::vector<float> bufL, bufR;
    size_t w = 0;
};

#include "Lunchbox.h"
#include "DynamoUnit.h"
#include "RaqUnit.h"
#include "UltimateUnit.h"
#include "WorkshopUnit.h"

inline std::shared_ptr<InsertUnit> makeUtility (const juce::String& kind)
{
    if (kind == "Tone") return std::make_shared<ToneUnit>();
    if (kind == "Align") return std::make_shared<AlignUnit>();
    if (kind == "Dynamo") return std::make_shared<DynamoUnit>();
    if (kind == "RaQ") return std::make_shared<RaqUnit>();
    if (kind == "UltimateFX") return std::make_shared<UltimateUnit>();
    if (kind == "Workshop") return std::make_shared<WorkshopUnit>();
    return makeFiveHundred (kind);   // the 500-series modules (Lunchbox.h)
}
